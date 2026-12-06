// SHA-256 helpers built on the OpenSSL EVP interface.
#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>

#include "common/status.h"

namespace dfs {

// Incremental SHA-256. Feed bytes with Update(), then call FinalHex() once.
class Sha256 {
 public:
  Sha256();
  ~Sha256();
  Sha256(const Sha256&) = delete;
  Sha256& operator=(const Sha256&) = delete;

  void Update(const void* data, size_t len);
  void Update(const std::string& s) { Update(s.data(), s.size()); }
  // Returns the 32 raw digest bytes. May only be called once.
  std::string FinalRaw();
  // Returns 64 lowercase hex characters. May only be called once.
  std::string FinalHex();

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

std::string Sha256Hex(const std::string& data);
std::string ToHex(const std::string& raw);

// H(text): first 8 bytes of SHA-256(text), as an unsigned big-endian integer.
// This is THE placement hash; every participant must use exactly this.
uint64_t PlacementHash(const std::string& text);

// True when s is exactly 64 lowercase hexadecimal characters.
bool IsValidSha256Hex(const std::string& s);

// Hashes a whole file by streaming it in bounded chunks.
// On success fills size and hex digest.
Status HashFile(const std::string& path, uint64_t* size, std::string* hex);

}  // namespace dfs
