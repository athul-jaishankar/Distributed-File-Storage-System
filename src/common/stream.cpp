#include "common/stream.h"

#include "common/key.h"

namespace dfs {

Status ValidateMeta(const FileMetaInfo& meta, const Limits& limits) {
  Status s = ValidateKey(meta.key, limits.max_key_bytes);
  if (!s.ok()) return s;
  if (!IsValidSha256Hex(meta.sha256)) {
    return InvalidArgument("sha256 must be 64 lowercase hexadecimal characters");
  }
  if (meta.ring_version.size() > 64) return InvalidArgument("ring_version too long");
  if (meta.size > limits.max_file_bytes) {
    return ResourceExhausted("declared size " + std::to_string(meta.size) + " exceeds limit " +
                             std::to_string(limits.max_file_bytes));
  }
  return Status::Ok();
}

StreamReceiver::StreamReceiver(Options opts, Sink sink) : opts_(std::move(opts)), sink_(std::move(sink)) {}

Status StreamReceiver::OnMeta(const FileMetaInfo& meta) {
  if (finished_) return InvalidArgument("message after end of stream");
  if (has_meta_) return InvalidArgument("second metadata message in stream");
  Status s = ValidateMeta(meta, opts_.limits);
  if (!s.ok()) return s;
  if (!opts_.expected_ring_version.empty() && meta.ring_version != opts_.expected_ring_version) {
    return FailedPrecondition("ring version mismatch: got '" + meta.ring_version + "', expected '" +
                              opts_.expected_ring_version + "'");
  }
  if (!opts_.expected_key.empty() && meta.key != opts_.expected_key) {
    return InvalidArgument("stream is for a different key");
  }
  meta_ = meta;
  has_meta_ = true;
  return Status::Ok();
}

Status StreamReceiver::OnData(const char* data, size_t len) {
  if (finished_) return InvalidArgument("message after end of stream");
  if (!has_meta_) return InvalidArgument("data chunk before metadata");
  if (len == 0) return InvalidArgument("empty data chunk");
  if (len > opts_.limits.max_chunk_bytes) {
    return ResourceExhausted("chunk of " + std::to_string(len) + " bytes exceeds limit " +
                             std::to_string(opts_.limits.max_chunk_bytes));
  }
  if (len > meta_.size - received_) {
    return InvalidArgument("stream carries more bytes than the declared size " + std::to_string(meta_.size));
  }
  hasher_.Update(data, len);
  received_ += len;
  if (sink_) {
    Status s = sink_(data, len);
    if (!s.ok()) return s;
  }
  return Status::Ok();
}

Status StreamReceiver::Finish() {
  if (finished_) return InvalidArgument("stream finished twice");
  if (!has_meta_) return InvalidArgument("stream ended without metadata");
  finished_ = true;
  if (received_ != meta_.size) {
    return InvalidArgument("stream ended after " + std::to_string(received_) + " of " +
                           std::to_string(meta_.size) + " declared bytes");
  }
  std::string digest = hasher_.FinalHex();
  if (digest != meta_.sha256) {
    return DataLoss("checksum mismatch: declared " + meta_.sha256 + ", computed " + digest);
  }
  return Status::Ok();
}

}  // namespace dfs
