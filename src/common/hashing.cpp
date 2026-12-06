#include "common/hashing.h"

#include <openssl/evp.h>

#include <cerrno>
#include <cstring>
#include <fstream>
#include <stdexcept>
#include <vector>

namespace dfs {

struct Sha256::Impl {
  EVP_MD_CTX* ctx = nullptr;
  bool finalized = false;
};

Sha256::Sha256() : impl_(new Impl) {
  impl_->ctx = EVP_MD_CTX_new();
  if (impl_->ctx == nullptr || EVP_DigestInit_ex(impl_->ctx, EVP_sha256(), nullptr) != 1) {
    throw std::runtime_error("OpenSSL SHA-256 initialisation failed");
  }
}

Sha256::~Sha256() {
  if (impl_ && impl_->ctx) EVP_MD_CTX_free(impl_->ctx);
}

void Sha256::Update(const void* data, size_t len) {
  if (impl_->finalized) throw std::logic_error("Sha256::Update after Final");
  if (len == 0) return;
  if (EVP_DigestUpdate(impl_->ctx, data, len) != 1) {
    throw std::runtime_error("OpenSSL SHA-256 update failed");
  }
}

std::string Sha256::FinalRaw() {
  if (impl_->finalized) throw std::logic_error("Sha256::Final called twice");
  unsigned char out[EVP_MAX_MD_SIZE];
  unsigned int len = 0;
  if (EVP_DigestFinal_ex(impl_->ctx, out, &len) != 1 || len != 32) {
    throw std::runtime_error("OpenSSL SHA-256 final failed");
  }
  impl_->finalized = true;
  return std::string(reinterpret_cast<char*>(out), len);
}

std::string Sha256::FinalHex() { return ToHex(FinalRaw()); }

std::string ToHex(const std::string& raw) {
  static const char* kDigits = "0123456789abcdef";
  std::string out;
  out.reserve(raw.size() * 2);
  for (unsigned char c : raw) {
    out.push_back(kDigits[c >> 4]);
    out.push_back(kDigits[c & 0x0f]);
  }
  return out;
}

std::string Sha256Hex(const std::string& data) {
  Sha256 h;
  h.Update(data);
  return h.FinalHex();
}

uint64_t PlacementHash(const std::string& text) {
  Sha256 h;
  h.Update(text);
  std::string raw = h.FinalRaw();
  uint64_t v = 0;
  for (int i = 0; i < 8; ++i) {
    v = (v << 8) | static_cast<unsigned char>(raw[i]);
  }
  return v;
}

bool IsValidSha256Hex(const std::string& s) {
  if (s.size() != 64) return false;
  for (char c : s) {
    bool ok = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
    if (!ok) return false;
  }
  return true;
}

Status HashFile(const std::string& path, uint64_t* size, std::string* hex) {
  std::ifstream in(path, std::ios::binary);
  if (!in) return Status(Code::kNotFound, "cannot open " + path + ": " + std::strerror(errno));
  Sha256 h;
  std::vector<char> buf(64 * 1024);
  uint64_t total = 0;
  while (in) {
    in.read(buf.data(), static_cast<std::streamsize>(buf.size()));
    std::streamsize n = in.gcount();
    if (n > 0) {
      h.Update(buf.data(), static_cast<size_t>(n));
      total += static_cast<uint64_t>(n);
    }
  }
  if (in.bad()) return Internal("read error on " + path);
  *size = total;
  *hex = h.FinalHex();
  return Status::Ok();
}

}  // namespace dfs
