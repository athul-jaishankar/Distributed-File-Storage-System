// POSIX filesystem helpers: durable writes, fsync, atomic publication.
#pragma once

#include <cstdint>
#include <string>

#include "common/status.h"

namespace dfs {
namespace fsutil {

// Maps errno to a Status (ENOSPC/EDQUOT -> RESOURCE_EXHAUSTED, ENOENT -> NOT_FOUND).
Status ErrnoStatus(int err, const std::string& context);

Status MakeDirs(const std::string& path);
Status FsyncDir(const std::string& path);
void RemoveTreeQuiet(const std::string& path);
bool Exists(const std::string& path);
bool IsRegularFile(const std::string& path);
bool IsReadableRegularFile(const std::string& path);
std::string DirName(const std::string& path);
std::string BaseName(const std::string& path);

// Random 128-bit identifier in hex, used for temporary transfer directories.
std::string UniqueId();

// Writes `content` to `path` (O_EXCL), fsyncs and closes it.
Status WriteFileDurable(const std::string& path, const std::string& content);
// Reads a file of at most max_bytes.
Status ReadSmallFile(const std::string& path, size_t max_bytes, std::string* out);

// Moves a fully written temp file to `final_path`.
// overwrite=false: fails with ALREADY_EXISTS if final_path exists (no race:
// uses link()+unlink()). overwrite=true: atomic rename(). Fsyncs the directory.
Status PublishFile(const std::string& tmp_path, const std::string& final_path, bool overwrite);

// Sequential file writer with bounded memory.
class FileWriter {
 public:
  FileWriter() = default;
  ~FileWriter();
  FileWriter(const FileWriter&) = delete;
  FileWriter& operator=(const FileWriter&) = delete;

  // Creates a new file; fails if it exists.
  Status Open(const std::string& path);
  Status Write(const void* data, size_t len);
  // fsync + close. After this the writer is closed.
  Status Close();
  // Close without fsync and unlink the file.
  void Abort();
  const std::string& path() const { return path_; }

 private:
  int fd_ = -1;
  std::string path_;
};

}  // namespace fsutil
}  // namespace dfs
