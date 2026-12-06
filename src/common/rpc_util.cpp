#include "common/rpc_util.h"

namespace dfs {

grpc::Status ToGrpc(const Status& s) {
  if (s.ok()) return grpc::Status::OK;
  return grpc::Status(static_cast<grpc::StatusCode>(static_cast<int>(s.code())), s.message());
}

Status FromGrpc(const grpc::Status& s) {
  if (s.ok()) return Status::Ok();
  int c = static_cast<int>(s.error_code());
  if (c < 0 || c > 16) c = static_cast<int>(Code::kUnknown);
  if (c == 16) c = static_cast<int>(Code::kPermissionDenied);  // UNAUTHENTICATED
  return Status(static_cast<Code>(c), s.error_message());
}

void ToProto(const FileMetaInfo& in, FileMeta* out) {
  out->set_key(in.key);
  out->set_size(in.size);
  out->set_sha256(in.sha256);
  out->set_ring_version(in.ring_version);
}

FileMetaInfo FromProto(const FileMeta& in) {
  FileMetaInfo m;
  m.key = in.key();
  m.size = in.size();
  m.sha256 = in.sha256();
  m.ring_version = in.ring_version();
  return m;
}

std::shared_ptr<grpc::Channel> MakeChannel(const std::string& endpoint) {
  grpc::ChannelArguments args;
  // Messages are bounded by the 64 KiB chunk limit; leave headroom for framing.
  args.SetMaxReceiveMessageSize(8 * 1024 * 1024);
  args.SetMaxSendMessageSize(8 * 1024 * 1024);
  return grpc::CreateCustomChannel(endpoint, grpc::InsecureChannelCredentials(), args);
}

void SetDeadlineMs(grpc::ClientContext* ctx, uint32_t ms) {
  ctx->set_deadline(std::chrono::system_clock::now() + std::chrono::milliseconds(ms));
}

}  // namespace dfs
