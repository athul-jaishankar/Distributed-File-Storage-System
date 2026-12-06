#include "server/storage_service.h"

#include <algorithm>
#include <chrono>
#include <fstream>
#include <future>
#include <vector>

#include "common/hashing.h"
#include "common/key.h"
#include "common/log.h"

namespace dfs {

namespace {

using Clock = std::chrono::steady_clock;

std::string ShortDigest(const std::string& key) { return KeyDigest(key).substr(0, 16); }

std::string Ms(Clock::time_point start) {
  return std::to_string(std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - start).count());
}

const char* CommitName(ObjectStore::CommitResult r) {
  switch (r) {
    case ObjectStore::CommitResult::kCreated: return "created";
    case ObjectStore::CommitResult::kAlreadyIdentical: return "already_identical";
    case ObjectStore::CommitResult::kRepaired: return "repaired";
  }
  return "?";
}

}  // namespace

StorageServiceImpl::StorageServiceImpl(ClusterConfig cfg, HashRing ring, std::string node_id, ObjectStore* store)
    : cfg_(std::move(cfg)),
      ring_(std::move(ring)),
      node_id_(std::move(node_id)),
      store_(store),
      limiter_(cfg_.limits.max_concurrent_transfers) {
  for (const auto& n : cfg_.nodes) {
    if (n.id == node_id_) continue;
    peers_[n.id] = FileStorage::NewStub(MakeChannel(n.endpoint));
  }
}

Status StorageServiceImpl::ReceiveAndStore(grpc::ServerContext* ctx, grpc::ServerReader<FileChunk>* reader,
                                           Role role, FileMetaInfo* meta_out,
                                           ObjectStore::CommitResult* result, uint64_t* bytes) {
  TransferLimiter::Permit permit = limiter_.TryAcquire();
  if (!permit.valid()) return ResourceExhausted("too many concurrent transfers on node " + node_id_);

  std::unique_ptr<ObjectStore::PendingWrite> pending;
  Status s = store_->BeginWrite(&pending);
  if (!s.ok()) return s;

  StreamReceiver::Options opts;
  opts.limits = cfg_.limits;
  opts.expected_ring_version = cfg_.ring_version;
  ObjectStore::PendingWrite* pw = pending.get();
  StreamReceiver receiver(opts, [pw](const char* d, size_t n) { return pw->Write(d, n); });

  FileChunk chunk;
  while (reader->Read(&chunk)) {
    if (ctx->IsCancelled()) return Cancelled("client cancelled the transfer");
    switch (chunk.payload_case()) {
      case FileChunk::kMeta: {
        s = receiver.OnMeta(FromProto(chunk.meta()));
        if (!s.ok()) return s;
        const FileMetaInfo& m = receiver.meta();
        std::vector<std::string> owners = ring_.Owners(m.key);
        if (role == Role::kPrimary && owners[0] != node_id_) {
          return FailedPrecondition("node " + node_id_ + " is not the primary for this key (primary is " +
                                    owners[0] + ")");
        }
        if (role == Role::kReplica &&
            std::find(owners.begin() + 1, owners.end(), node_id_) == owners.end()) {
          return FailedPrecondition("node " + node_id_ + " is not a replica owner for this key");
        }
        // Fail fast on immutable-key conflicts before accepting any bytes.
        s = store_->CheckConflict(m);
        if (!s.ok()) return s;
        break;
      }
      case FileChunk::kData:
        s = receiver.OnData(chunk.data().data(), chunk.data().size());
        if (!s.ok()) return s;
        break;
      default:
        return InvalidArgument("chunk has neither metadata nor data");
    }
  }
  // Read() returned false: the sender half-closed, or the call was cancelled.
  if (ctx->IsCancelled()) return Cancelled("transfer cancelled or deadline exceeded");
  s = receiver.Finish();
  if (!s.ok()) return s;

  s = store_->Commit(pending.get(), receiver.meta(), result);
  if (!s.ok()) return s;
  *meta_out = receiver.meta();
  *bytes = receiver.received();
  return Status::Ok();
}

Status StorageServiceImpl::SendReplica(const std::string& replica_id, const FileMetaInfo& meta) {
  auto it = peers_.find(replica_id);
  if (it == peers_.end()) return Internal("no endpoint for replica " + replica_id);

  FileMetaInfo stored;
  std::string data_path;
  Status s = store_->Lookup(meta.key, &stored, &data_path);
  if (!s.ok()) return s;

  grpc::ClientContext ctx;
  SetDeadlineMs(&ctx, cfg_.limits.transfer_deadline_ms);
  WriteReply reply;
  std::unique_ptr<grpc::ClientWriter<FileChunk>> writer(it->second->Replicate(&ctx, &reply));
  Status local;
  SendFile(writer.get(), stored, data_path, cfg_.limits.max_chunk_bytes, &local);
  if (!local.ok()) {
    ctx.TryCancel();
    writer->Finish();
    return local;
  }
  writer->WritesDone();
  s = FromGrpc(writer->Finish());
  if (!s.ok()) return s;
  if (reply.stored_node_ids_size() != 1 || reply.stored_node_ids(0) != replica_id) {
    return Internal("replica " + replica_id + " acknowledged with unexpected node id");
  }
  if (reply.sha256() != meta.sha256) return DataLoss("replica " + replica_id + " acknowledged a different checksum");
  return Status::Ok();
}

grpc::Status StorageServiceImpl::Upload(grpc::ServerContext* ctx, grpc::ServerReader<FileChunk>* reader,
                                        WriteReply* reply) {
  const auto start = Clock::now();
  FileMetaInfo meta;
  ObjectStore::CommitResult result = ObjectStore::CommitResult::kCreated;
  uint64_t bytes = 0;
  Status s = ReceiveAndStore(ctx, reader, Role::kPrimary, &meta, &result, &bytes);
  if (!s.ok()) {
    LogWarn({{"op", "upload"}, {"node", node_id_}, {"key_digest", meta.key.empty() ? "-" : ShortDigest(meta.key)},
             {"bytes", std::to_string(bytes)}, {"duration_ms", Ms(start)}, {"status", CodeName(s.code())},
             {"error", s.message()}});
    return ToGrpc(s);
  }

  // Replicate the published local copy to both replicas in parallel.
  // (Also re-sent when the object already existed: idempotent retry repairs
  // replicas that a previous failed upload missed.)
  std::vector<std::string> owners = ring_.Owners(meta.key);
  std::vector<std::future<Status>> futures;
  for (size_t i = 1; i < owners.size(); ++i) {
    futures.push_back(std::async(std::launch::async, [this, id = owners[i], meta] { return SendReplica(id, meta); }));
  }
  std::string outcomes;
  bool all_ok = true, conflict = false;
  for (size_t i = 0; i < futures.size(); ++i) {
    Status rs = futures[i].get();
    outcomes += (outcomes.empty() ? "" : ",") + owners[i + 1] + "=" + CodeName(rs.code());
    if (!rs.ok()) {
      all_ok = false;
      if (rs.code() == Code::kAlreadyExists) conflict = true;
      LogWarn({{"op", "replicate_send"}, {"node", node_id_}, {"replica", owners[i + 1]},
               {"key_digest", ShortDigest(meta.key)}, {"status", CodeName(rs.code())}, {"error", rs.message()}});
    }
  }

  Status final_status = Status::Ok();
  if (conflict) {
    final_status = AlreadyExists("a replica holds different content for this key (" + outcomes + ")");
  } else if (!all_ok) {
    final_status = Unavailable("insufficient replicas acknowledged (" + outcomes + "); retry the same upload");
  }
  LogInfo({{"op", "upload"}, {"node", node_id_}, {"key_digest", ShortDigest(meta.key)}, {"bytes", std::to_string(bytes)},
           {"duration_ms", Ms(start)}, {"local", CommitName(result)}, {"replicas", outcomes},
           {"status", CodeName(final_status.code())}});
  if (!final_status.ok()) return ToGrpc(final_status);

  reply->set_sha256(meta.sha256);
  for (const auto& id : owners) reply->add_stored_node_ids(id);
  return grpc::Status::OK;
}

grpc::Status StorageServiceImpl::Replicate(grpc::ServerContext* ctx, grpc::ServerReader<FileChunk>* reader,
                                           WriteReply* reply) {
  const auto start = Clock::now();
  FileMetaInfo meta;
  ObjectStore::CommitResult result = ObjectStore::CommitResult::kCreated;
  uint64_t bytes = 0;
  // Persist locally ONLY. A replica never forwards (that would loop).
  Status s = ReceiveAndStore(ctx, reader, Role::kReplica, &meta, &result, &bytes);
  LogInfo({{"op", "replicate"}, {"node", node_id_}, {"key_digest", meta.key.empty() ? "-" : ShortDigest(meta.key)},
           {"bytes", std::to_string(bytes)}, {"duration_ms", Ms(start)},
           {"local", s.ok() ? CommitName(result) : "-"}, {"status", CodeName(s.code())},
           {"error", s.ok() ? "" : s.message()}});
  if (!s.ok()) return ToGrpc(s);
  reply->set_sha256(meta.sha256);
  reply->add_stored_node_ids(node_id_);
  return grpc::Status::OK;
}

Status StorageServiceImpl::CheckKeyRequest(const KeyRequest& req) const {
  Status s = ValidateKey(req.key(), cfg_.limits.max_key_bytes);
  if (!s.ok()) return s;
  if (req.ring_version() != cfg_.ring_version) {
    return FailedPrecondition("ring version mismatch: got '" + req.ring_version() + "', expected '" +
                              cfg_.ring_version + "'");
  }
  return Status::Ok();
}

grpc::Status StorageServiceImpl::Download(grpc::ServerContext* ctx, const KeyRequest* req,
                                          grpc::ServerWriter<FileChunk>* writer) {
  const auto start = Clock::now();
  uint64_t sent = 0;
  auto finish = [&](const Status& s) {
    LogInfo({{"op", "download"}, {"node", node_id_},
             {"key_digest", req->key().empty() ? "-" : ShortDigest(req->key())}, {"bytes", std::to_string(sent)},
             {"duration_ms", Ms(start)}, {"status", CodeName(s.code())}, {"error", s.ok() ? "" : s.message()}});
    return ToGrpc(s);
  };

  Status s = CheckKeyRequest(*req);
  if (!s.ok()) return finish(s);
  TransferLimiter::Permit permit = limiter_.TryAcquire();
  if (!permit.valid()) return finish(ResourceExhausted("too many concurrent transfers on node " + node_id_));

  FileMetaInfo meta;
  std::string path;
  s = store_->Lookup(req->key(), &meta, &path);
  if (!s.ok()) return finish(s);
  std::ifstream in(path, std::ios::binary);
  if (!in) return finish(Internal("cannot open stored object"));

  FileChunk chunk;
  ToProto(meta, chunk.mutable_meta());
  if (!writer->Write(chunk)) return finish(Cancelled("client went away"));

  // Re-hash while streaming: a corrupted replica ends with DATA_LOSS, and the
  // client (which verifies independently) moves on to the next owner.
  Sha256 hasher;
  std::vector<char> buf(cfg_.limits.max_chunk_bytes);
  while (sent < meta.size) {
    if (ctx->IsCancelled()) return finish(Cancelled("download cancelled"));
    uint64_t want = std::min<uint64_t>(buf.size(), meta.size - sent);
    in.read(buf.data(), static_cast<std::streamsize>(want));
    std::streamsize n = in.gcount();
    if (n <= 0) return finish(DataLoss("stored object shorter than its metadata"));
    hasher.Update(buf.data(), static_cast<size_t>(n));
    chunk.mutable_data()->assign(buf.data(), static_cast<size_t>(n));
    if (!writer->Write(chunk)) return finish(Cancelled("client went away"));
    sent += static_cast<uint64_t>(n);
  }
  char extra;
  if (in.read(&extra, 1).gcount() != 0) return finish(DataLoss("stored object longer than its metadata"));
  if (hasher.FinalHex() != meta.sha256) return finish(DataLoss("stored object failed checksum verification"));
  return finish(Status::Ok());
}

grpc::Status StorageServiceImpl::Stat(grpc::ServerContext*, const KeyRequest* req, FileMeta* reply) {
  const auto start = Clock::now();
  Status s = CheckKeyRequest(*req);
  FileMetaInfo meta;
  if (s.ok()) s = store_->Verify(req->key(), &meta);  // full re-hash: "verified" metadata
  LogInfo({{"op", "stat"}, {"node", node_id_}, {"key_digest", req->key().empty() ? "-" : ShortDigest(req->key())},
           {"duration_ms", Ms(start)}, {"status", CodeName(s.code())}});
  if (!s.ok()) return ToGrpc(s);
  ToProto(meta, reply);
  return grpc::Status::OK;
}

grpc::Status StorageServiceImpl::Health(grpc::ServerContext*, const HealthRequest*, HealthReply* reply) {
  reply->set_node_id(node_id_);
  reply->set_ring_version(cfg_.ring_version);
  return grpc::Status::OK;
}

}  // namespace dfs
