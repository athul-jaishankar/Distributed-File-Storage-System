// Local, crash-safe object storage for one node.
//
//   <root>/objects/<sha256(key)>/data.bin
//   <root>/objects/<sha256(key)>/metadata.json
//   <root>/tmp/<transfer-id>/{data.bin,metadata.json}
//
// Writes go into tmp/, are fsynced, then the directory is atomically renamed
// into objects/. A reader therefore sees a complete object or none at all.
#pragma once

#include <memory>
#include <string>

#include "common/concurrency.h"
#include "common/config.h"
#include "common/fsutil.h"
#include "common/status.h"
#include "common/stream.h"

namespace dfs {

class ObjectStore {
 public:
  // An in-progress write living in tmp/. Destroying it without Commit()
  // removes the temporary directory.
  class PendingWrite {
   public:
    ~PendingWrite();
    Status Write(const char* data, size_t len) { return writer_.Write(data, len); }
    const std::string& tmp_dir() const { return tmp_dir_; }

   private:
    friend class ObjectStore;
    PendingWrite() = default;
    std::string tmp_dir_;
    fsutil::FileWriter writer_;
    bool done_ = false;
  };

  enum class CommitResult { kCreated, kAlreadyIdentical, kRepaired };

  ObjectStore(std::string root, Limits limits);

  // Creates directories and removes abandoned temporary transfers.
  // Returns the number of abandoned transfers removed via *cleaned.
  Status Init(int* cleaned = nullptr);

  // Fast pre-check on metadata: ALREADY_EXISTS when the key is stored with
  // different content. OK when absent or identical.
  Status CheckConflict(const FileMetaInfo& meta);

  // Starts a new temporary object.
  Status BeginWrite(std::unique_ptr<PendingWrite>* out);

  // Publishes a fully received and VERIFIED temporary object for `meta`.
  Status Commit(PendingWrite* pending, const FileMetaInfo& meta, CommitResult* result);

  // Reads metadata for a stored key (no data verification).
  // NOT_FOUND if absent; DATA_LOSS if metadata is unreadable or for another key.
  Status Lookup(const std::string& key, FileMetaInfo* meta, std::string* data_path);

  // Lookup + full re-hash of data.bin. DATA_LOSS on any mismatch.
  Status Verify(const std::string& key, FileMetaInfo* meta);

  const std::string& root() const { return root_; }
  std::string ObjectDir(const std::string& key) const;
  std::string TmpRoot() const { return root_ + "/tmp"; }
  std::string ObjectsRoot() const { return root_ + "/objects"; }

 private:
  Status ReadMetaFile(const std::string& dir, FileMetaInfo* meta);
  Status VerifyDir(const std::string& dir, const FileMetaInfo& meta);

  std::string root_;
  Limits limits_;
  KeyLockTable locks_;
};

std::string SerializeMeta(const FileMetaInfo& meta);
Status ParseMeta(const std::string& text, FileMetaInfo* meta);

}  // namespace dfs
