#include "common/object_store.h"

#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cerrno>

#include <chrono>
#include <cstdio>
#include <fstream>
#include <vector>

#include "common/hashing.h"
#include "common/json.h"
#include "common/key.h"

namespace dfs {

namespace {
constexpr const char* kData = "/data.bin";
constexpr const char* kMeta = "/metadata.json";
constexpr int kMetaFormat = 1;
}  // namespace

std::string SerializeMeta(const FileMetaInfo& meta) {
  json::Value v = json::Value::Object();
  v.set("format", json::Value::Number(kMetaFormat));
  v.set("key", json::Value::String(meta.key));
  v.set("size", json::Value::Number(static_cast<double>(meta.size)));
  v.set("sha256", json::Value::String(meta.sha256));
  v.set("ring_version", json::Value::String(meta.ring_version));
  auto now = std::chrono::duration_cast<std::chrono::milliseconds>(
                 std::chrono::system_clock::now().time_since_epoch()).count();
  v.set("stored_at_unix_ms", json::Value::Number(static_cast<double>(now)));
  return json::Serialize(v);
}

Status ParseMeta(const std::string& text, FileMetaInfo* meta) {
  json::Value v;
  std::string err;
  if (!json::Parse(text, &v, &err) || !v.is_object()) return DataLoss("metadata.json unreadable: " + err);
  const json::Value* key = v.get("key");
  const json::Value* size = v.get("size");
  const json::Value* sha = v.get("sha256");
  const json::Value* rv = v.get("ring_version");
  if (!key || !key->is_string() || !size || !size->is_uint() || !sha || !sha->is_string() || !rv ||
      !rv->is_string()) {
    return DataLoss("metadata.json missing fields");
  }
  if (!IsValidSha256Hex(sha->as_string())) return DataLoss("metadata.json has bad sha256");
  meta->key = key->as_string();
  meta->size = static_cast<uint64_t>(size->as_number());
  meta->sha256 = sha->as_string();
  meta->ring_version = rv->as_string();
  return Status::Ok();
}

ObjectStore::PendingWrite::~PendingWrite() {
  if (!done_) {
    writer_.Abort();
    fsutil::RemoveTreeQuiet(tmp_dir_);
  }
}

ObjectStore::ObjectStore(std::string root, Limits limits) : root_(std::move(root)), limits_(limits) {}

std::string ObjectStore::ObjectDir(const std::string& key) const {
  return ObjectsRoot() + "/" + KeyDigest(key);
}

Status ObjectStore::Init(int* cleaned) {
  Status s = fsutil::MakeDirs(ObjectsRoot());
  if (!s.ok()) return s;
  s = fsutil::MakeDirs(TmpRoot());
  if (!s.ok()) return s;
  int removed = 0;
  if (DIR* d = ::opendir(TmpRoot().c_str())) {
    std::vector<std::string> names;
    while (dirent* e = ::readdir(d)) {
      std::string n = e->d_name;
      if (n != "." && n != "..") names.push_back(n);
    }
    ::closedir(d);
    for (const auto& n : names) {
      fsutil::RemoveTreeQuiet(TmpRoot() + "/" + n);
      ++removed;
    }
  }
  if (cleaned) *cleaned = removed;
  s = fsutil::FsyncDir(TmpRoot());
  if (!s.ok()) return s;
  return fsutil::FsyncDir(root_);
}

Status ObjectStore::ReadMetaFile(const std::string& dir, FileMetaInfo* meta) {
  std::string text;
  Status s = fsutil::ReadSmallFile(dir + kMeta, limits_.max_metadata_bytes, &text);
  if (s.code() == Code::kNotFound) return DataLoss("object directory without metadata: " + dir);
  if (!s.ok()) return s;
  return ParseMeta(text, meta);
}

Status ObjectStore::Lookup(const std::string& key, FileMetaInfo* meta, std::string* data_path) {
  const std::string dir = ObjectDir(key);
  if (!fsutil::Exists(dir)) return NotFound("key not stored on this node");
  FileMetaInfo m;
  Status s = ReadMetaFile(dir, &m);
  if (!s.ok()) return s;
  if (m.key != key) return DataLoss("object id belongs to a different key");
  if (!fsutil::IsRegularFile(dir + kData)) return DataLoss("object data file missing");
  *meta = m;
  if (data_path) *data_path = dir + kData;
  return Status::Ok();
}

Status ObjectStore::VerifyDir(const std::string& dir, const FileMetaInfo& meta) {
  uint64_t size = 0;
  std::string hex;
  Status s = HashFile(dir + kData, &size, &hex);
  if (s.code() == Code::kNotFound) return DataLoss("object data file missing");
  if (!s.ok()) return s;
  if (size != meta.size) {
    return DataLoss("stored size " + std::to_string(size) + " != metadata size " + std::to_string(meta.size));
  }
  if (hex != meta.sha256) return DataLoss("stored data checksum mismatch");
  return Status::Ok();
}

Status ObjectStore::Verify(const std::string& key, FileMetaInfo* meta) {
  FileMetaInfo m;
  Status s = Lookup(key, &m, nullptr);
  if (!s.ok()) return s;
  s = VerifyDir(ObjectDir(key), m);
  if (!s.ok()) return s;
  *meta = m;
  return Status::Ok();
}

Status ObjectStore::CheckConflict(const FileMetaInfo& meta) {
  FileMetaInfo existing;
  Status s = Lookup(meta.key, &existing, nullptr);
  if (s.code() == Code::kNotFound) return Status::Ok();
  if (!s.ok()) return Status::Ok();  // corrupt existing object: let Commit decide/repair
  if (existing.size != meta.size || existing.sha256 != meta.sha256) {
    return AlreadyExists("key already stored with different content (sha256 " + existing.sha256 + ")");
  }
  return Status::Ok();
}

Status ObjectStore::BeginWrite(std::unique_ptr<PendingWrite>* out) {
  std::unique_ptr<PendingWrite> p(new PendingWrite());
  p->tmp_dir_ = TmpRoot() + "/" + fsutil::UniqueId();
  if (::mkdir(p->tmp_dir_.c_str(), 0750) != 0) {
    p->done_ = true;  // nothing to clean
    return fsutil::ErrnoStatus(errno, "mkdir " + p->tmp_dir_);
  }
  Status s = p->writer_.Open(p->tmp_dir_ + kData);
  if (!s.ok()) return s;  // destructor removes tmp dir
  *out = std::move(p);
  return Status::Ok();
}

Status ObjectStore::Commit(PendingWrite* p, const FileMetaInfo& meta, CommitResult* result) {
  // 1. Make the temporary object durable.
  Status s = p->writer_.Close();
  if (!s.ok()) return s;
  s = fsutil::WriteFileDurable(p->tmp_dir_ + kMeta, SerializeMeta(meta));
  if (!s.ok()) return s;
  s = fsutil::FsyncDir(p->tmp_dir_);
  if (!s.ok()) return s;

  // 2. Publish under the per-key lock (no network I/O happens here).
  KeyLockTable::Guard guard(&locks_, meta.key);
  const std::string final_dir = ObjectDir(meta.key);

  if (fsutil::Exists(final_dir)) {
    FileMetaInfo existing;
    Status ms = ReadMetaFile(final_dir, &existing);
    bool replace = false;
    if (ms.ok()) {
      if (existing.key != meta.key) return AlreadyExists("object id already belongs to a different key");
      if (existing.size != meta.size || existing.sha256 != meta.sha256) {
        return AlreadyExists("key already stored with different content (sha256 " + existing.sha256 + ")");
      }
      // Same declared content: keep the existing copy if it is intact.
      if (VerifyDir(final_dir, existing).ok()) {
        fsutil::RemoveTreeQuiet(p->tmp_dir_);
        p->done_ = true;
        *result = CommitResult::kAlreadyIdentical;
        return Status::Ok();
      }
      replace = true;  // existing data corrupt; the new copy is verified
    } else if (ms.code() == Code::kDataLoss) {
      replace = true;  // metadata corrupt; replace with verified copy
    } else {
      return ms;
    }
    if (replace) {
      const std::string graveyard = TmpRoot() + "/" + fsutil::UniqueId() + ".corrupt";
      if (::rename(final_dir.c_str(), graveyard.c_str()) != 0) {
        return fsutil::ErrnoStatus(errno, "move corrupt object aside");
      }
      if (::rename(p->tmp_dir_.c_str(), final_dir.c_str()) != 0) {
        int e = errno;
        ::rename(graveyard.c_str(), final_dir.c_str());  // best-effort restore
        return fsutil::ErrnoStatus(e, "publish repaired object");
      }
      p->done_ = true;
      fsutil::RemoveTreeQuiet(graveyard);
      s = fsutil::FsyncDir(ObjectsRoot());
      if (!s.ok()) return s;
      *result = CommitResult::kRepaired;
      return Status::Ok();
    }
  }

  if (::rename(p->tmp_dir_.c_str(), final_dir.c_str()) != 0) {
    return fsutil::ErrnoStatus(errno, "publish object");
  }
  p->done_ = true;
  s = fsutil::FsyncDir(ObjectsRoot());
  if (!s.ok()) return s;
  *result = CommitResult::kCreated;
  return Status::Ok();
}

}  // namespace dfs
