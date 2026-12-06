#include "common/config.h"

#include <fstream>
#include <set>
#include <sstream>

#include "common/json.h"

namespace dfs {

const NodeInfo* ClusterConfig::FindNode(const std::string& id) const {
  for (const auto& n : nodes) {
    if (n.id == id) return &n;
  }
  return nullptr;
}

namespace {

Status Bad(const std::string& m) { return InvalidArgument("config: " + m); }

bool ValidNodeId(const std::string& id) {
  if (id.empty() || id.size() > 64) return false;
  for (char c : id) {
    bool ok = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
              c == '-' || c == '_' || c == '.';
    if (!ok) return false;
  }
  return true;
}

bool ValidEndpoint(const std::string& ep) {
  size_t colon = ep.rfind(':');
  if (colon == std::string::npos || colon == 0 || colon + 1 >= ep.size()) return false;
  std::string port = ep.substr(colon + 1);
  if (port.size() > 5) return false;
  for (char c : port) if (c < '0' || c > '9') return false;
  long p = std::stol(port);
  return p > 0 && p <= 65535;
}

Status ReadUint(const json::Value& obj, const char* name, uint64_t min, uint64_t max, uint64_t* out) {
  const json::Value* v = obj.get(name);
  if (v == nullptr) return Status::Ok();  // optional: keep default
  if (!v->is_uint()) return Bad(std::string(name) + " must be a non-negative integer");
  uint64_t x = static_cast<uint64_t>(v->as_number());
  if (x < min || x > max) {
    return Bad(std::string(name) + " out of range [" + std::to_string(min) + ", " + std::to_string(max) + "]");
  }
  *out = x;
  return Status::Ok();
}

template <typename T>
Status ReadField(const json::Value& obj, const char* name, uint64_t min, uint64_t max, T* field) {
  uint64_t tmp = *field;
  Status s = ReadUint(obj, name, min, max, &tmp);
  if (!s.ok()) return s;
  *field = static_cast<T>(tmp);
  return Status::Ok();
}

}  // namespace

Status ParseConfig(const std::string& text, ClusterConfig* out) {
  json::Value root;
  std::string err;
  if (!json::Parse(text, &root, &err)) return Bad("invalid JSON: " + err);
  if (!root.is_object()) return Bad("top level must be an object");

  static const std::set<std::string> kAllowed = {"ring_version", "replication_factor", "virtual_nodes",
                                                 "nodes", "limits"};
  for (const auto& kv : root.as_object()) {
    if (!kAllowed.count(kv.first)) return Bad("unknown field '" + kv.first + "'");
  }

  ClusterConfig cfg;
  const json::Value* rv = root.get("ring_version");
  if (rv == nullptr || !rv->is_string() || rv->as_string().empty() || rv->as_string().size() > 64) {
    return Bad("ring_version must be a non-empty string (max 64 bytes)");
  }
  cfg.ring_version = rv->as_string();

  if (!root.has("replication_factor")) return Bad("replication_factor is required");
  Status s = ReadField(root, "replication_factor", 1, 100, &cfg.replication_factor);
  if (!s.ok()) return s;
  if (cfg.replication_factor != kSupportedReplicationFactor) {
    return Bad("unsupported replication_factor " + std::to_string(cfg.replication_factor) +
               " (core supports exactly 3)");
  }
  s = ReadField(root, "virtual_nodes", 1, kMaxVirtualNodes, &cfg.virtual_nodes);
  if (!s.ok()) return s;

  const json::Value* nodes = root.get("nodes");
  if (nodes == nullptr || !nodes->is_array()) return Bad("nodes must be an array");
  std::set<std::string> ids, endpoints;
  for (const auto& n : nodes->as_array()) {
    if (!n.is_object()) return Bad("each node must be an object");
    for (const auto& kv : n.as_object()) {
      if (kv.first != "id" && kv.first != "endpoint") return Bad("unknown node field '" + kv.first + "'");
    }
    const json::Value* id = n.get("id");
    const json::Value* ep = n.get("endpoint");
    if (id == nullptr || !id->is_string() || !ValidNodeId(id->as_string())) {
      return Bad("node id must be 1-64 chars of [A-Za-z0-9._-]");
    }
    if (ep == nullptr || !ep->is_string() || !ValidEndpoint(ep->as_string())) {
      return Bad("node " + id->as_string() + " endpoint must look like host:port");
    }
    if (!ids.insert(id->as_string()).second) return Bad("duplicate node id '" + id->as_string() + "'");
    if (!endpoints.insert(ep->as_string()).second) return Bad("duplicate endpoint '" + ep->as_string() + "'");
    cfg.nodes.push_back({id->as_string(), ep->as_string()});
  }
  if (cfg.nodes.size() < cfg.replication_factor) {
    return Bad("need at least " + std::to_string(cfg.replication_factor) + " unique nodes, found " +
               std::to_string(cfg.nodes.size()));
  }

  if (const json::Value* lim = root.get("limits")) {
    if (!lim->is_object()) return Bad("limits must be an object");
    static const std::set<std::string> kLimitFields = {
        "max_chunk_bytes", "max_file_bytes", "transfer_deadline_ms", "health_deadline_ms",
        "health_interval_ms", "suspect_after_failures", "max_key_bytes", "max_concurrent_transfers",
        "max_metadata_bytes"};
    for (const auto& kv : lim->as_object()) {
      if (!kLimitFields.count(kv.first)) return Bad("unknown limits field '" + kv.first + "'");
    }
    Limits& L = cfg.limits;
    if (!(s = ReadField(*lim, "max_chunk_bytes", 1, kAbsoluteMaxChunkBytes, &L.max_chunk_bytes)).ok()) return s;
    if (!(s = ReadField(*lim, "max_file_bytes", 0, 1ull << 40, &L.max_file_bytes)).ok()) return s;
    if (!(s = ReadField(*lim, "transfer_deadline_ms", 100, 3600000, &L.transfer_deadline_ms)).ok()) return s;
    if (!(s = ReadField(*lim, "health_deadline_ms", 50, 60000, &L.health_deadline_ms)).ok()) return s;
    if (!(s = ReadField(*lim, "health_interval_ms", 100, 600000, &L.health_interval_ms)).ok()) return s;
    if (!(s = ReadField(*lim, "suspect_after_failures", 1, 100, &L.suspect_after_failures)).ok()) return s;
    if (!(s = ReadField(*lim, "max_key_bytes", 1, kAbsoluteMaxKeyBytes, &L.max_key_bytes)).ok()) return s;
    if (!(s = ReadField(*lim, "max_concurrent_transfers", 1, 1024, &L.max_concurrent_transfers)).ok()) return s;
    if (!(s = ReadField(*lim, "max_metadata_bytes", 256, 65536, &L.max_metadata_bytes)).ok()) return s;
  }

  *out = std::move(cfg);
  return Status::Ok();
}

Status LoadConfig(const std::string& path, ClusterConfig* out) {
  std::ifstream in(path, std::ios::binary);
  if (!in) return Bad("cannot read " + path);
  std::ostringstream ss;
  ss << in.rdbuf();
  if (ss.str().size() > 1024 * 1024) return Bad("file too large");
  return ParseConfig(ss.str(), out);
}

}  // namespace dfs
