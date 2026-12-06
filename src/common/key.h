// Logical key validation. Keys are identifiers, never disk paths.
#pragma once

#include <string>

#include "common/status.h"

namespace dfs {

// Rules: valid UTF-8, case-sensitive, 1..max_bytes bytes, no control
// characters (C0, DEL, C1), not absolute, no "." or ".." path segments.
Status ValidateKey(const std::string& key, size_t max_bytes = 512);

bool IsValidUtf8(const std::string& s);

// Object ID used for on-disk directory names: full SHA-256 hex of the key.
std::string KeyDigest(const std::string& key);

}  // namespace dfs
