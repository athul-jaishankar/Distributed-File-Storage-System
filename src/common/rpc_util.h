// Glue between the transport-independent core and gRPC/Protobuf types.
#pragma once

#include <grpcpp/grpcpp.h>

#include <chrono>
#include <memory>
#include <string>

#include "common/status.h"
#include "common/stream.h"
#include "storage.grpc.pb.h"
#include "storage.pb.h"

namespace dfs {

grpc::Status ToGrpc(const Status& s);
Status FromGrpc(const grpc::Status& s);

void ToProto(const FileMetaInfo& in, FileMeta* out);
FileMetaInfo FromProto(const FileMeta& in);

// Plaintext channel (acceptable only inside an isolated teaching network).
std::shared_ptr<grpc::Channel> MakeChannel(const std::string& endpoint);

void SetDeadlineMs(grpc::ClientContext* ctx, uint32_t ms);

// Streams a local file as metadata + chunks into any writer that has
// Write(const FileChunk&). Returns false if the peer stopped reading.
// On a read error sets *local_error.
template <typename Writer>
bool SendFile(Writer* writer, const FileMetaInfo& meta, const std::string& path, uint32_t chunk_bytes,
              Status* local_error);

}  // namespace dfs

#include "common/rpc_util_inl.h"
