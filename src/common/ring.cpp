#include "common/ring.h"

#include <algorithm>
#include <set>

#include "common/hashing.h"

namespace dfs {

uint64_t HashRing::KeyPosition(const std::string& key) { return PlacementHash("file:" + key); }

uint64_t HashRing::TokenPosition(const std::string& node_id, uint32_t index) {
  return PlacementHash("node:" + node_id + ":" + std::to_string(index));
}

Status HashRing::Build(const ClusterConfig& cfg, HashRing* out) {
  std::set<std::string> ids;
  for (const auto& n : cfg.nodes) {
    if (!ids.insert(n.id).second) return InvalidArgument("duplicate node id " + n.id);
  }
  if (cfg.replication_factor == 0 || ids.size() < cfg.replication_factor) {
    return InvalidArgument("ring needs at least replication_factor unique nodes");
  }
  if (cfg.virtual_nodes == 0) return InvalidArgument("virtual_nodes must be positive");

  HashRing ring;
  ring.ring_version_ = cfg.ring_version;
  ring.replication_factor_ = cfg.replication_factor;
  ring.distinct_nodes_ = ids.size();
  ring.tokens_.reserve(cfg.nodes.size() * cfg.virtual_nodes);
  for (const auto& n : cfg.nodes) {
    for (uint32_t i = 0; i < cfg.virtual_nodes; ++i) {
      ring.tokens_.push_back({TokenPosition(n.id, i), n.id, i});
    }
  }
  // Sort numerically; break ties by node ID, then index (deterministic).
  std::sort(ring.tokens_.begin(), ring.tokens_.end(), [](const RingToken& a, const RingToken& b) {
    if (a.position != b.position) return a.position < b.position;
    if (a.node_id != b.node_id) return a.node_id < b.node_id;
    return a.index < b.index;
  });
  *out = std::move(ring);
  return Status::Ok();
}

std::vector<std::string> HashRing::Owners(const std::string& key) const {
  return OwnersAt(KeyPosition(key));
}

std::vector<std::string> HashRing::OwnersAt(uint64_t pos) const {
  std::vector<std::string> owners;
  if (tokens_.empty()) return owners;
  auto it = std::lower_bound(tokens_.begin(), tokens_.end(), pos,
                             [](const RingToken& t, uint64_t p) { return t.position < p; });
  size_t start = static_cast<size_t>(it - tokens_.begin());
  if (start == tokens_.size()) start = 0;  // wrap around
  const size_t want = std::min(replication_factor_, distinct_nodes_);
  for (size_t step = 0; step < tokens_.size() && owners.size() < want; ++step) {
    const RingToken& t = tokens_[(start + step) % tokens_.size()];
    if (std::find(owners.begin(), owners.end(), t.node_id) == owners.end()) {
      owners.push_back(t.node_id);
    }
  }
  return owners;
}

}  // namespace dfs
