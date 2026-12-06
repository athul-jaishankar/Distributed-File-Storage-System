#include "common/fsutil.h"

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cerrno>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <random>
#include <sstream>

#include "common/hashing.h"

namespace dfs {
namespace fsutil {

namespace stdfs = std::filesystem;

Status ErrnoStatus(int err, const std::string& context) {
  std::string m = context + ": " + std::strerror(err);
  switch (err) {
    case ENOSPC:
#ifdef EDQUOT
    case EDQUOT:
#endif
      return ResourceExhausted(m);
    case ENOENT: return NotFound(m);
    case EEXIST: return AlreadyExists(m);
    default: return Internal(m);
  }
}

Status MakeDirs(const std::string& path) {
  std::error_code ec;
  stdfs::create_directories(path, ec);
  if (ec) return ErrnoStatus(ec.value(), "mkdir " + path);
  return Status::Ok();
}

Status FsyncDir(const std::string& path) {
  int fd = ::open(path.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
  if (fd < 0) return ErrnoStatus(errno, "open dir " + path);
  int rc = ::fsync(fd);
  int saved = errno;
  ::close(fd);
  if (rc != 0) return ErrnoStatus(saved, "fsync dir " + path);
  return Status::Ok();
}

void RemoveTreeQuiet(const std::string& path) {
  std::error_code ec;
  stdfs::remove_all(path, ec);
}

bool Exists(const std::string& path) {
  struct stat st;
  return ::lstat(path.c_str(), &st) == 0;
}

bool IsRegularFile(const std::string& path) {
  struct stat st;
  return ::stat(path.c_str(), &st) == 0 && S_ISREG(st.st_mode);
}

bool IsReadableRegularFile(const std::string& path) {
  return IsRegularFile(path) && ::access(path.c_str(), R_OK) == 0;
}

std::string DirName(const std::string& path) {
  stdfs::path p(path);
  std::string d = p.parent_path().string();
  return d.empty() ? "." : d;
}

std::string BaseName(const std::string& path) { return stdfs::path(path).filename().string(); }

std::string UniqueId() {
  static thread_local std::mt19937_64 rng([] {
    std::random_device rd;
    std::seed_seq seq{rd(), rd(), rd(), rd(), static_cast<unsigned>(::getpid())};
    return std::mt19937_64(seq);
  }());
  std::ostringstream o;
  o << std::hex;
  for (int i = 0; i < 2; ++i) {
    uint64_t v = rng();
    char buf[17];
    std::snprintf(buf, sizeof(buf), "%016llx", static_cast<unsigned long long>(v));
    o << buf;
  }
  return o.str();
}

Status WriteFileDurable(const std::string& path, const std::string& content) {
  FileWriter w;
  Status s = w.Open(path);
  if (!s.ok()) return s;
  s = w.Write(content.data(), content.size());
  if (!s.ok()) { w.Abort(); return s; }
  return w.Close();
}

Status ReadSmallFile(const std::string& path, size_t max_bytes, std::string* out) {
  std::ifstream in(path, std::ios::binary);
  if (!in) return ErrnoStatus(errno ? errno : ENOENT, "open " + path);
  std::string data;
  char buf[4096];
  while (in) {
    in.read(buf, sizeof(buf));
    data.append(buf, static_cast<size_t>(in.gcount()));
    if (data.size() > max_bytes) return DataLoss(path + " exceeds " + std::to_string(max_bytes) + " bytes");
  }
  if (in.bad()) return Internal("read error " + path);
  *out = std::move(data);
  return Status::Ok();
}

Status PublishFile(const std::string& tmp_path, const std::string& final_path, bool overwrite) {
  if (overwrite) {
    if (::rename(tmp_path.c_str(), final_path.c_str()) != 0) {
      return ErrnoStatus(errno, "rename " + tmp_path + " -> " + final_path);
    }
  } else {
    if (::link(tmp_path.c_str(), final_path.c_str()) != 0) {
      int e = errno;
      if (e == EEXIST) return AlreadyExists(final_path + " already exists (use --force)");
      return ErrnoStatus(e, "link " + tmp_path + " -> " + final_path);
    }
    ::unlink(tmp_path.c_str());
  }
  return FsyncDir(DirName(final_path));
}

FileWriter::~FileWriter() {
  if (fd_ >= 0) Abort();
}

Status FileWriter::Open(const std::string& path) {
  path_ = path;
  fd_ = ::open(path.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0640);
  if (fd_ < 0) return ErrnoStatus(errno, "create " + path);
  return Status::Ok();
}

Status FileWriter::Write(const void* data, size_t len) {
  const char* p = static_cast<const char*>(data);
  while (len > 0) {
    ssize_t n = ::write(fd_, p, len);
    if (n < 0) {
      if (errno == EINTR) continue;
      return ErrnoStatus(errno, "write " + path_);
    }
    p += n;
    len -= static_cast<size_t>(n);
  }
  return Status::Ok();
}

Status FileWriter::Close() {
  if (fd_ < 0) return Internal("FileWriter::Close on closed file");
  int rc = ::fsync(fd_);
  int e = errno;
  int rc2 = ::close(fd_);
  int e2 = errno;
  fd_ = -1;
  if (rc != 0) return ErrnoStatus(e, "fsync " + path_);
  if (rc2 != 0) return ErrnoStatus(e2, "close " + path_);
  return Status::Ok();
}

void FileWriter::Abort() {
  if (fd_ >= 0) {
    ::close(fd_);
    fd_ = -1;
  }
  if (!path_.empty()) ::unlink(path_.c_str());
}

}  // namespace fsutil
}  // namespace dfs
