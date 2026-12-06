// gRPC handlers for one storage node.
#pragma once

#include <map>
#include <memory>
#include <string>

#include "common/concurrency.h"
#include "common/config.h"
#include "common/object_store.h"
#include "common/ring.h"
#include "common/rpc_util.h"

namespace dfs {

class StorageServiceImpl final : public FileStorage::Service {
 public:
  StorageServiceImpl(ClusterConfig cfg, HashRing ring, std::string node_id, ObjectStore* store);

  grpc::Status Upload(grpc::ServerContext* ctx, grpc::ServerReader<FileChunk>* reader,
                      WriteReply* reply) override;
  grpc::Status Replicate(grpc::ServerContext* ctx, grpc::ServerReader<FileChunk>* reader,
                         WriteReply* reply) override;
  grpc::Status Download(grpc::ServerContext* ctx, const KeyRequest* req,
                        grpc::ServerWriter<FileChunk>* writer) override;
  grpc::Status Stat(grpc::ServerContext* ctx, const KeyRequest* req, FileMeta* reply) override;
  grpc::Status Health(grpc::ServerContext* ctx, const HealthRequest* req, HealthReply* reply) override;

 private:
  enum class Role { kPrimary, kReplica };

  // Receives one stream, validates it and publishes the object locally.
  Status ReceiveAndStore(grpc::ServerContext* ctx, grpc::ServerReader<FileChunk>* reader, Role role,
                         FileMetaInfo* meta, ObjectStore::CommitResult* result, uint64_t* bytes);
  // Streams the locally stored object to one replica via Replicate.
  Status SendReplica(const std::string& replica_id, const FileMetaInfo& meta);
  Status CheckKeyRequest(const KeyRequest& req) const;

  const ClusterConfig cfg_;
  const HashRing ring_;
  const std::string node_id_;
  ObjectStore* store_;
  TransferLimiter limiter_;
  std::map<std::string, std::unique_ptr<FileStorage::Stub>> peers_;  // immutable after construction
};

}  // namespace dfs
