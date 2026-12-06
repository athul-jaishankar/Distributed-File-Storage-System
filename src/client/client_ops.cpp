#include "client/client_ops.h"

#include <chrono>
#include <cstdio>
#include <iostream>
#include <set>
#include <sstream>

#include "common/fsutil.h"
#include "common/hashing.h"
#include "common/key.h"
#include "common/rpc_util.h"
#include "common/stream.h"

namespace dfs {

namespace {

using Clock = std::chrono::steady_clock;

std::string Join(const std::vector<std::string>& v, const std::string& sep) {
  std::string out;
  for (size_t i = 0; i < v.size(); ++i) out += (i ? sep : "") + v[i];
  return out;
}

std::string OwnersLine(const std::vector<std::string>& owners) {
  std::string s;
  for (size_t i = 0; i < owners.size(); ++i) {
    s += (i ? ", " : "") + owners[i] + (i == 0 ? " (primary)" : "");
  }
  return s;
}

double Seconds(Clock::time_point start) {
  return std::chrono::duration<double>(Clock::now() - start).count();
}

std::string Throughput(uint64_t bytes, double secs) {
  char buf[64];
  std::snprintf(buf, sizeof(buf), "%.3f s, %.2f MiB/s", secs, secs > 0 ? bytes / 1048576.0 / secs : 0.0);
  return buf;
}

std::unique_ptr<FileStorage::Stub> StubFor(const ClusterConfig& cfg, const std::string& id) {
  const NodeInfo* n = cfg.FindNode(id);
  return FileStorage::NewStub(MakeChannel(n->endpoint));
}

int Fail(int code, const std::string& msg) {
  std::cout << "result: FAILED (" << msg << ")\n";
  return code;
}

}  // namespace

// ------------------------------------------------------------------- upload

int RunUpload(const CliOptions& o, const ClusterConfig& cfg, const HashRing& ring) {
  Status s = ValidateKey(o.key, cfg.limits.max_key_bytes);
  if (!s.ok()) return Fail(kExitUsage, s.message());
  if (!fsutil::IsReadableRegularFile(o.input_path)) {
    return Fail(kExitLocalIo, "input is not a readable regular file: " + o.input_path);
  }

  // 1. Size and SHA-256 of the input (streamed, bounded memory).
  FileMetaInfo meta;
  meta.key = o.key;
  meta.ring_version = cfg.ring_version;
  s = HashFile(o.input_path, &meta.size, &meta.sha256);
  if (!s.ok()) return Fail(kExitLocalIo, s.message());
  if (meta.size > cfg.limits.max_file_bytes) {
    return Fail(kExitUsage, "file is " + std::to_string(meta.size) + " bytes; limit is " +
                                std::to_string(cfg.limits.max_file_bytes));
  }

  const std::vector<std::string> owners = ring.Owners(o.key);
  std::cout << "key: " << o.key << "\n"
            << "owners: " << OwnersLine(owners) << "\n"
            << "size: " << meta.size << "\n"
            << "sha256: " << meta.sha256 << "\n";

  // 2. Stream metadata + chunks to the primary.
  const auto start = Clock::now();
  auto stub = StubFor(cfg, owners[0]);
  grpc::ClientContext ctx;
  SetDeadlineMs(&ctx, cfg.limits.transfer_deadline_ms);
  WriteReply reply;
  std::unique_ptr<grpc::ClientWriter<FileChunk>> writer(stub->Upload(&ctx, &reply));
  Status local;
  bool sent_all = SendFile(writer.get(), meta, o.input_path, cfg.limits.max_chunk_bytes, &local);
  if (!local.ok()) {
    ctx.TryCancel();
    writer->Finish();
    return Fail(kExitLocalIo, local.message());
  }
  if (sent_all) writer->WritesDone();
  // If the server stopped reading early, Finish() carries its real status.
  Status rpc = FromGrpc(writer->Finish());
  const double secs = Seconds(start);

  if (!rpc.ok()) {
    std::cout << "primary: " << owners[0] << " -> " << CodeName(rpc.code()) << ": " << rpc.message() << "\n";
    if (rpc.code() == Code::kDeadlineExceeded) {
      std::cout << "note: outcome unknown (copies may exist); retry the same key with the same bytes\n";
    } else if (rpc.code() == Code::kUnavailable) {
      std::cout << "note: upload not confirmed; retrying the same key and bytes completes missing copies\n";
    }
    return Fail(ExitCodeForStatus(rpc.code()), CodeName(rpc.code()));
  }

  // 3. Success only with three distinct expected node IDs and matching checksum.
  std::vector<std::string> acked(reply.stored_node_ids().begin(), reply.stored_node_ids().end());
  std::set<std::string> acked_set(acked.begin(), acked.end());
  std::set<std::string> expected(owners.begin(), owners.end());
  if (acked.size() != owners.size() || acked_set != expected) {
    return Fail(kExitRpc, "unexpected acknowledgement set: " + Join(acked, ","));
  }
  if (reply.sha256() != meta.sha256) return Fail(kExitIntegrity, "server acknowledged a different checksum");
  std::cout << "acknowledged replicas: " << acked.size() << " (" << Join(acked, ",") << ")\n"
            << "transfer: " << Throughput(meta.size, secs) << "\n"
            << "result: OK\n";
  return kExitOk;
}

// ------------------------------------------------------------------- download

int RunDownload(const CliOptions& o, const ClusterConfig& cfg, const HashRing& ring) {
  Status s = ValidateKey(o.key, cfg.limits.max_key_bytes);
  if (!s.ok()) return Fail(kExitUsage, s.message());

  const std::string out = o.output_path;
  const std::string dir = fsutil::DirName(out);
  if (fsutil::Exists(out) && !fsutil::IsRegularFile(out)) {
    return Fail(kExitLocalIo, "output exists and is not a regular file: " + out);
  }
  if (fsutil::Exists(out) && !o.force) {
    return Fail(kExitLocalIo, "refusing to overwrite existing " + out + " (use --force)");
  }
  if (!fsutil::Exists(dir)) return Fail(kExitLocalIo, "output directory does not exist: " + dir);

  const std::vector<std::string> owners = ring.Owners(o.key);
  std::cout << "key: " << o.key << "\n"
            << "owners: " << OwnersLine(owners) << "\n";

  std::vector<std::pair<std::string, Status>> attempts;
  for (const auto& id : owners) {
    const auto start = Clock::now();
    const std::string tmp = dir + "/." + fsutil::BaseName(out) + ".dfs-" + fsutil::UniqueId() + ".part";
    fsutil::FileWriter file;
    s = file.Open(tmp);
    if (!s.ok()) return Fail(kExitLocalIo, s.message());

    StreamReceiver::Options opts;
    opts.limits = cfg.limits;
    opts.expected_key = o.key;
    opts.expected_ring_version = cfg.ring_version;
    bool local_write_failed = false;
    StreamReceiver receiver(opts, [&file, &local_write_failed](const char* d, size_t n) {
      Status ws = file.Write(d, n);
      if (!ws.ok()) local_write_failed = true;
      return ws;
    });

    // Fresh context, fresh deadline, and a different endpoint per attempt.
    auto stub = StubFor(cfg, id);
    grpc::ClientContext ctx;
    SetDeadlineMs(&ctx, cfg.limits.transfer_deadline_ms);
    KeyRequest req;
    req.set_key(o.key);
    req.set_ring_version(cfg.ring_version);
    std::unique_ptr<grpc::ClientReader<FileChunk>> reader(stub->Download(&ctx, req));

    Status attempt = Status::Ok();
    FileChunk chunk;
    while (attempt.ok() && reader->Read(&chunk)) {
      if (chunk.payload_case() == FileChunk::kMeta) attempt = receiver.OnMeta(FromProto(chunk.meta()));
      else if (chunk.payload_case() == FileChunk::kData) attempt = receiver.OnData(chunk.data().data(), chunk.data().size());
      else attempt = InvalidArgument("empty chunk from server");
    }
    if (!attempt.ok()) ctx.TryCancel();
    Status rpc = FromGrpc(reader->Finish());
    if (attempt.ok() && !rpc.ok()) attempt = rpc;
    if (attempt.ok()) attempt = receiver.Finish();  // size + checksum
    if (local_write_failed) {
      file.Abort();
      return Fail(kExitLocalIo, "writing " + tmp + ": " + attempt.message());
    }

    if (!attempt.ok()) {
      file.Abort();  // never append one replica onto another
      std::cout << "attempt " << id << ": " << CodeName(attempt.code()) << ": " << attempt.message() << "\n";
      attempts.push_back({id, attempt});
      continue;
    }
    s = file.Close();
    if (!s.ok()) { file.Abort(); return Fail(kExitLocalIo, s.message()); }
    s = fsutil::PublishFile(tmp, out, o.force);
    if (!s.ok()) { ::remove(tmp.c_str()); return Fail(kExitLocalIo, s.message()); }
    const FileMetaInfo& m = receiver.meta();
    std::cout << "attempt " << id << ": OK\n"
              << "served by: " << id << "\n"
              << "size: " << m.size << "\n"
              << "sha256: " << m.sha256 << "\n"
              << "transfer: " << Throughput(m.size, Seconds(start)) << "\n"
              << "output: " << out << "\n"
              << "result: OK\n";
    return kExitOk;
  }

  bool any_data_loss = false, all_missing = true;
  for (const auto& a : attempts) {
    if (a.second.code() == Code::kDataLoss) any_data_loss = true;
    if (a.second.code() != Code::kNotFound) all_missing = false;
  }
  if (any_data_loss) return Fail(kExitIntegrity, "no owner returned a valid copy");
  if (all_missing) return Fail(kExitMissingKey, "key not found on any owner");
  return Fail(kExitRpc, "no owner could serve the key");
}

// ------------------------------------------------------------------- locate

int RunLocate(const CliOptions& o, const ClusterConfig& cfg, const HashRing& ring) {
  Status s = ValidateKey(o.key, cfg.limits.max_key_bytes);
  if (!s.ok()) return Fail(kExitUsage, s.message());
  const std::vector<std::string> owners = ring.Owners(o.key);
  char pos[32];
  std::snprintf(pos, sizeof(pos), "0x%016llx", static_cast<unsigned long long>(HashRing::KeyPosition(o.key)));
  std::cout << "key: " << o.key << "\n"
            << "ring_version: " << cfg.ring_version << "\n"
            << "position: " << pos << "\n"
            << "object_id: " << KeyDigest(o.key) << "\n"
            << "owners: " << OwnersLine(owners) << "\n"
            << "primary: " << owners[0] << "\n";
  for (size_t i = 0; i < owners.size(); ++i) {
    std::cout << "  " << (i == 0 ? "primary " : "replica ") << owners[i] << " " << cfg.FindNode(owners[i])->endpoint
              << "\n";
  }
  std::cout << "result: OK\n";
  return kExitOk;
}

// ------------------------------------------------------------------- stat

int RunStat(const CliOptions& o, const ClusterConfig& cfg, const HashRing& ring) {
  Status s = ValidateKey(o.key, cfg.limits.max_key_bytes);
  if (!s.ok()) return Fail(kExitUsage, s.message());
  const std::vector<std::string> owners = ring.Owners(o.key);
  std::cout << "key: " << o.key << "\n" << "owners: " << OwnersLine(owners) << "\n";
  int ok = 0, missing = 0, corrupt = 0;
  std::set<std::string> digests;
  for (const auto& id : owners) {
    auto stub = StubFor(cfg, id);
    grpc::ClientContext ctx;
    SetDeadlineMs(&ctx, cfg.limits.transfer_deadline_ms);
    KeyRequest req;
    req.set_key(o.key);
    req.set_ring_version(cfg.ring_version);
    FileMeta reply;
    Status r = FromGrpc(stub->Stat(&ctx, req, &reply));
    if (r.ok() && reply.key() != o.key) r = DataLoss("node returned metadata for another key");
    if (r.ok()) {
      ++ok;
      digests.insert(reply.sha256() + "/" + std::to_string(reply.size()));
      std::cout << "node " << id << ": OK size=" << reply.size() << " sha256=" << reply.sha256() << "\n";
    } else {
      if (r.code() == Code::kNotFound) ++missing;
      if (r.code() == Code::kDataLoss) ++corrupt;
      std::cout << "node " << id << ": " << CodeName(r.code()) << ": " << r.message() << "\n";
    }
  }
  if (ok == static_cast<int>(owners.size()) && digests.size() == 1) {
    std::cout << "replicas: " << ok << "/" << owners.size() << " consistent\nresult: OK\n";
    return kExitOk;
  }
  if (digests.size() > 1) return Fail(kExitIntegrity, "owners disagree on contents");
  std::cout << "replicas: " << ok << "/" << owners.size() << "\n";
  if (corrupt > 0) return Fail(kExitIntegrity, std::to_string(corrupt) + " corrupt copies");
  if (missing == static_cast<int>(owners.size())) return Fail(kExitMissingKey, "key not found on any owner");
  return Fail(kExitRpc, "not all owners hold a verified copy");
}

// ------------------------------------------------------------------- health

int RunHealth(const CliOptions&, const ClusterConfig& cfg) {
  int healthy = 0;
  for (const auto& n : cfg.nodes) {
    auto stub = FileStorage::NewStub(MakeChannel(n.endpoint));
    grpc::ClientContext ctx;
    SetDeadlineMs(&ctx, cfg.limits.health_deadline_ms);
    HealthRequest req;
    HealthReply reply;
    const auto start = Clock::now();
    Status r = FromGrpc(stub->Health(&ctx, req, &reply));
    char ms[32];
    std::snprintf(ms, sizeof(ms), "%.1f ms", Seconds(start) * 1000);
    if (r.ok() && (reply.node_id() != n.id || reply.ring_version() != cfg.ring_version)) {
      std::cout << "node " << n.id << " " << n.endpoint << ": MISMATCH (reports id=" << reply.node_id()
                << " ring_version=" << reply.ring_version() << ")\n";
    } else if (r.ok()) {
      ++healthy;
      std::cout << "node " << n.id << " " << n.endpoint << ": OK ring_version=" << reply.ring_version() << " (" << ms
                << ")\n";
    } else {
      std::cout << "node " << n.id << " " << n.endpoint << ": " << CodeName(r.code()) << ": " << r.message() << "\n";
    }
  }
  std::cout << "healthy: " << healthy << "/" << cfg.nodes.size() << "\n";
  if (healthy == static_cast<int>(cfg.nodes.size())) {
    std::cout << "result: OK\n";
    return kExitOk;
  }
  return Fail(kExitRpc, "not all nodes reachable");
}

}  // namespace dfs
