// protocol-probe: sends deliberately malformed streams to a live node and
// checks that each is rejected with the specified gRPC status and that no
// object becomes visible (acceptance test T11).
//
//   protocol-probe --config config/cluster.host.json --node A
#include <algorithm>
#include <chrono>
#include <functional>
#include <iostream>
#include <string>
#include <vector>

#include "common/config.h"
#include "common/fsutil.h"
#include "common/hashing.h"
#include "common/ring.h"
#include "common/rpc_util.h"

using namespace dfs;

namespace {

struct Ctx {
  ClusterConfig cfg;
  HashRing ring;
  std::string node;
  std::unique_ptr<FileStorage::Stub> stub;
};

// A fresh key for which `node` holds the wanted role.
std::string KeyWhere(const Ctx& c, const std::string& tag, int role /*0 primary, 1 replica, -1 non-owner*/) {
  const std::string run = fsutil::UniqueId().substr(0, 8);
  for (int i = 0; i < 100000; ++i) {
    std::string k = "probe/" + run + "/" + tag + "/" + std::to_string(i);
    auto o = c.ring.Owners(k);
    bool match = false;
    if (role == 0) match = o[0] == c.node;
    if (role == 1) match = o[1] == c.node || o[2] == c.node;
    if (role == -1) match = std::find(o.begin(), o.end(), c.node) == o.end();
    if (match) return k;
  }
  return "";
}

FileChunk Meta(const std::string& key, uint64_t size, const std::string& sha, const std::string& rv) {
  FileChunk ch;
  ch.mutable_meta()->set_key(key);
  ch.mutable_meta()->set_size(size);
  ch.mutable_meta()->set_sha256(sha);
  ch.mutable_meta()->set_ring_version(rv);
  return ch;
}

FileChunk Data(const std::string& bytes) {
  FileChunk ch;
  ch.set_data(bytes);
  return ch;
}

enum class Rpc { kUpload, kReplicate };

grpc::StatusCode SendStream(Ctx& c, Rpc rpc, const std::vector<FileChunk>& msgs) {
  grpc::ClientContext ctx;
  SetDeadlineMs(&ctx, 10000);
  WriteReply reply;
  std::unique_ptr<grpc::ClientWriter<FileChunk>> w(rpc == Rpc::kUpload ? c.stub->Upload(&ctx, &reply)
                                                                       : c.stub->Replicate(&ctx, &reply));
  for (const auto& m : msgs) {
    if (!w->Write(m)) break;
  }
  w->WritesDone();
  return w->Finish().error_code();
}

grpc::StatusCode StatCode(Ctx& c, const std::string& key) {
  grpc::ClientContext ctx;
  SetDeadlineMs(&ctx, 10000);
  KeyRequest req;
  req.set_key(key);
  req.set_ring_version(c.cfg.ring_version);
  FileMeta m;
  return c.stub->Stat(&ctx, req, &m).error_code();
}

const char* Name(grpc::StatusCode code) { return CodeName(static_cast<Code>(static_cast<int>(code))); }

}  // namespace

int main(int argc, char** argv) {
  std::string config_path, node;
  for (int i = 1; i + 1 < argc; i += 2) {
    std::string a = argv[i];
    if (a == "--config") config_path = argv[i + 1];
    else if (a == "--node") node = argv[i + 1];
  }
  if (config_path.empty() || node.empty()) {
    std::cerr << "usage: protocol-probe --config <cluster.json> --node <ID>\n";
    return 2;
  }
  Ctx c;
  Status s = LoadConfig(config_path, &c.cfg);
  if (s.ok()) s = HashRing::Build(c.cfg, &c.ring);
  if (!s.ok() || !c.cfg.FindNode(node)) {
    std::cerr << "bad config or node: " << s.ToString() << "\n";
    return 2;
  }
  c.node = node;
  c.stub = FileStorage::NewStub(MakeChannel(c.cfg.FindNode(node)->endpoint));
  const std::string rv = c.cfg.ring_version;
  const std::string body = "probe body";
  const std::string sha = Sha256Hex(body);
  const uint32_t max_chunk = c.cfg.limits.max_chunk_bytes;

  struct Case {
    std::string name;
    grpc::StatusCode expect;
    std::function<grpc::StatusCode(const std::string& key)> run;
    int role;
    Rpc rpc;
  };
  std::vector<Case> cases = {
      {"data before metadata", grpc::StatusCode::INVALID_ARGUMENT,
       [&](const std::string& k) { return SendStream(c, Rpc::kUpload, {Data(body), Meta(k, body.size(), sha, rv)}); }, 0, Rpc::kUpload},
      {"repeated metadata", grpc::StatusCode::INVALID_ARGUMENT,
       [&](const std::string& k) { return SendStream(c, Rpc::kUpload, {Meta(k, body.size(), sha, rv), Meta(k, body.size(), sha, rv), Data(body)}); }, 0, Rpc::kUpload},
      {"empty data chunk", grpc::StatusCode::INVALID_ARGUMENT,
       [&](const std::string& k) { return SendStream(c, Rpc::kUpload, {Meta(k, body.size(), sha, rv), Data(""), Data(body)}); }, 0, Rpc::kUpload},
      {"oversize chunk", grpc::StatusCode::RESOURCE_EXHAUSTED,
       [&](const std::string& k) {
         std::string big(max_chunk + 1, 'x');
         return SendStream(c, Rpc::kUpload, {Meta(k, big.size(), Sha256Hex(big), rv), Data(big)});
       }, 0, Rpc::kUpload},
      {"oversize file (declared)", grpc::StatusCode::RESOURCE_EXHAUSTED,
       [&](const std::string& k) { return SendStream(c, Rpc::kUpload, {Meta(k, c.cfg.limits.max_file_bytes + 1, sha, rv)}); }, 0, Rpc::kUpload},
      {"wrong checksum", grpc::StatusCode::DATA_LOSS,
       [&](const std::string& k) { return SendStream(c, Rpc::kUpload, {Meta(k, body.size(), Sha256Hex("other"), rv), Data(body)}); }, 0, Rpc::kUpload},
      {"malformed checksum text", grpc::StatusCode::INVALID_ARGUMENT,
       [&](const std::string& k) { return SendStream(c, Rpc::kUpload, {Meta(k, body.size(), "NOT-HEX", rv), Data(body)}); }, 0, Rpc::kUpload},
      {"short stream", grpc::StatusCode::INVALID_ARGUMENT,
       [&](const std::string& k) { return SendStream(c, Rpc::kUpload, {Meta(k, body.size() + 5, sha, rv), Data(body)}); }, 0, Rpc::kUpload},
      {"long stream", grpc::StatusCode::INVALID_ARGUMENT,
       [&](const std::string& k) { return SendStream(c, Rpc::kUpload, {Meta(k, 3, sha, rv), Data(body)}); }, 0, Rpc::kUpload},
      {"no metadata at all", grpc::StatusCode::INVALID_ARGUMENT,
       [&](const std::string&) { return SendStream(c, Rpc::kUpload, {}); }, 0, Rpc::kUpload},
      {"wrong ring version", grpc::StatusCode::FAILED_PRECONDITION,
       [&](const std::string& k) { return SendStream(c, Rpc::kUpload, {Meta(k, body.size(), sha, rv + "-old"), Data(body)}); }, 0, Rpc::kUpload},
      {"upload to non-primary", grpc::StatusCode::FAILED_PRECONDITION,
       [&](const std::string& k) { return SendStream(c, Rpc::kUpload, {Meta(k, body.size(), sha, rv), Data(body)}); }, 1, Rpc::kUpload},
      {"replicate to non-owner", grpc::StatusCode::FAILED_PRECONDITION,
       [&](const std::string& k) { return SendStream(c, Rpc::kReplicate, {Meta(k, body.size(), sha, rv), Data(body)}); }, -1, Rpc::kReplicate},
      {"invalid key", grpc::StatusCode::INVALID_ARGUMENT,
       [&](const std::string&) { return SendStream(c, Rpc::kUpload, {Meta("../escape", body.size(), sha, rv), Data(body)}); }, 0, Rpc::kUpload},
      {"download wrong ring version", grpc::StatusCode::FAILED_PRECONDITION,
       [&](const std::string& k) {
         grpc::ClientContext ctx;
         SetDeadlineMs(&ctx, 5000);
         KeyRequest req;
         req.set_key(k);
         req.set_ring_version(rv + "-old");
         auto r = c.stub->Download(&ctx, req);
         FileChunk ch;
         while (r->Read(&ch)) {}
         return r->Finish().error_code();
       }, 0, Rpc::kUpload},
      {"download missing key", grpc::StatusCode::NOT_FOUND,
       [&](const std::string& k) {
         grpc::ClientContext ctx;
         SetDeadlineMs(&ctx, 5000);
         KeyRequest req;
         req.set_key(k);
         req.set_ring_version(rv);
         auto r = c.stub->Download(&ctx, req);
         FileChunk ch;
         while (r->Read(&ch)) {}
         return r->Finish().error_code();
       }, 0, Rpc::kUpload},
  };

  int failed = 0;
  for (const auto& tc : cases) {
    std::string key = KeyWhere(c, "case", tc.role);
    grpc::StatusCode got = tc.run(key);
    grpc::StatusCode visible = StatCode(c, key);
    bool ok = got == tc.expect && visible == grpc::StatusCode::NOT_FOUND;
    if (!ok) ++failed;
    std::cout << (ok ? "PASS " : "FAIL ") << tc.name << ": expected " << Name(tc.expect) << ", got " << Name(got)
              << "; object visible afterwards: " << (visible == grpc::StatusCode::NOT_FOUND ? "no" : Name(visible))
              << "\n";
  }
  std::cout << cases.size() - failed << "/" << cases.size() << " protocol checks passed\n";
  return failed == 0 ? 0 : 1;
}
