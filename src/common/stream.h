// Validation of the chunk stream grammar shared by Upload, Replicate and
// Download:  exactly one metadata message, then zero or more non-empty data
// chunks (each <= max_chunk_bytes) whose total equals the declared size and
// whose SHA-256 equals the declared digest.
#pragma once

#include <cstdint>
#include <functional>
#include <string>

#include "common/config.h"
#include "common/hashing.h"
#include "common/status.h"

namespace dfs {

struct FileMetaInfo {
  std::string key;
  uint64_t size = 0;
  std::string sha256;
  std::string ring_version;
};

class StreamReceiver {
 public:
  using Sink = std::function<Status(const char* data, size_t len)>;

  struct Options {
    Limits limits;
    // When non-empty, metadata must carry exactly this ring version.
    std::string expected_ring_version;
    // When non-empty, metadata must carry exactly this key (client downloads).
    std::string expected_key;
  };

  StreamReceiver(Options opts, Sink sink);

  // Each call validates one message in order. The first non-OK status is
  // terminal: the caller must abandon the transfer and clean up.
  Status OnMeta(const FileMetaInfo& meta);
  Status OnData(const char* data, size_t len);
  // Call when the sender half-closes. Verifies size and digest.
  Status Finish();

  bool has_meta() const { return has_meta_; }
  const FileMetaInfo& meta() const { return meta_; }
  uint64_t received() const { return received_; }

 private:
  Options opts_;
  Sink sink_;
  bool has_meta_ = false;
  bool finished_ = false;
  FileMetaInfo meta_;
  uint64_t received_ = 0;
  Sha256 hasher_;
};

// Validates metadata fields on their own (used by Stat replies, etc.).
Status ValidateMeta(const FileMetaInfo& meta, const Limits& limits);

}  // namespace dfs
