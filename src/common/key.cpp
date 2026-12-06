#include "common/key.h"

#include "common/hashing.h"

namespace dfs {

bool IsValidUtf8(const std::string& s) {
  size_t i = 0;
  const size_t n = s.size();
  while (i < n) {
    unsigned char c = static_cast<unsigned char>(s[i]);
    if (c < 0x80) { ++i; continue; }
    size_t len;
    uint32_t cp;
    if ((c & 0xE0) == 0xC0) { len = 2; cp = c & 0x1F; }
    else if ((c & 0xF0) == 0xE0) { len = 3; cp = c & 0x0F; }
    else if ((c & 0xF8) == 0xF0) { len = 4; cp = c & 0x07; }
    else return false;
    if (i + len > n) return false;
    for (size_t k = 1; k < len; ++k) {
      unsigned char cc = static_cast<unsigned char>(s[i + k]);
      if ((cc & 0xC0) != 0x80) return false;
      cp = (cp << 6) | (cc & 0x3F);
    }
    // Reject overlong encodings, surrogates and out-of-range code points.
    if ((len == 2 && cp < 0x80) || (len == 3 && cp < 0x800) || (len == 4 && cp < 0x10000)) return false;
    if (cp >= 0xD800 && cp <= 0xDFFF) return false;
    if (cp > 0x10FFFF) return false;
    i += len;
  }
  return true;
}

namespace {

bool HasControlCharacters(const std::string& s) {
  for (size_t i = 0; i < s.size(); ++i) {
    unsigned char c = static_cast<unsigned char>(s[i]);
    if (c < 0x20 || c == 0x7F) return true;
    // C1 controls U+0080..U+009F are encoded as C2 80..C2 9F.
    if (c == 0xC2 && i + 1 < s.size()) {
      unsigned char d = static_cast<unsigned char>(s[i + 1]);
      if (d >= 0x80 && d <= 0x9F) return true;
    }
  }
  return false;
}

}  // namespace

Status ValidateKey(const std::string& key, size_t max_bytes) {
  if (key.empty()) return InvalidArgument("key must not be empty");
  if (key.size() > max_bytes) {
    return InvalidArgument("key is " + std::to_string(key.size()) + " bytes; maximum is " +
                           std::to_string(max_bytes));
  }
  if (!IsValidUtf8(key)) return InvalidArgument("key is not valid UTF-8");
  if (HasControlCharacters(key)) return InvalidArgument("key contains control characters");
  if (key[0] == '/' || key[0] == '\\') return InvalidArgument("key must not be an absolute path");
  // Check every segment separated by '/' or '\'.
  size_t start = 0;
  for (size_t i = 0; i <= key.size(); ++i) {
    if (i == key.size() || key[i] == '/' || key[i] == '\\') {
      std::string seg = key.substr(start, i - start);
      if (seg == "." || seg == "..") return InvalidArgument("key must not contain '.' or '..' segments");
      start = i + 1;
    }
  }
  return Status::Ok();
}

std::string KeyDigest(const std::string& key) { return Sha256Hex(key); }

}  // namespace dfs
