// Small concurrency primitives used by the storage service.
#pragma once

#include <condition_variable>
#include <cstdint>
#include <map>
#include <mutex>
#include <set>
#include <string>

namespace dfs {

// Per-key mutual exclusion without a global lock held across I/O.
class KeyLockTable {
 public:
  class Guard {
   public:
    Guard(KeyLockTable* t, std::string key) : t_(t), key_(std::move(key)) { t_->Lock(key_); }
    ~Guard() { t_->Unlock(key_); }
    Guard(const Guard&) = delete;
    Guard& operator=(const Guard&) = delete;

   private:
    KeyLockTable* t_;
    std::string key_;
  };

  void Lock(const std::string& key);
  void Unlock(const std::string& key);

 private:
  std::mutex mu_;
  std::condition_variable cv_;
  std::set<std::string> held_;
};

// Bounded number of simultaneous transfers; TryAcquire never blocks.
class TransferLimiter {
 public:
  explicit TransferLimiter(uint32_t max) : max_(max) {}

  class Permit {
   public:
    Permit() = default;
    explicit Permit(TransferLimiter* l) : l_(l) {}
    Permit(Permit&& o) noexcept : l_(o.l_) { o.l_ = nullptr; }
    Permit& operator=(Permit&& o) noexcept { Reset(); l_ = o.l_; o.l_ = nullptr; return *this; }
    ~Permit() { Reset(); }
    bool valid() const { return l_ != nullptr; }
    void Reset() { if (l_) { l_->Release(); l_ = nullptr; } }

   private:
    TransferLimiter* l_ = nullptr;
  };

  Permit TryAcquire();
  uint32_t in_use() const;

 private:
  void Release();
  mutable std::mutex mu_;
  uint32_t max_;
  uint32_t in_use_ = 0;
};

// Heartbeat bookkeeping: a node becomes suspect after N consecutive failed
// probes and is cleared by any success. Diagnostic only; never changes placement.
class SuspicionTracker {
 public:
  explicit SuspicionTracker(uint32_t threshold) : threshold_(threshold) {}

  // Each returns true when the node's suspect state changed.
  bool RecordSuccess(const std::string& node);
  bool RecordFailure(const std::string& node);
  bool IsSuspect(const std::string& node) const;
  uint32_t ConsecutiveFailures(const std::string& node) const;

 private:
  mutable std::mutex mu_;
  uint32_t threshold_;
  std::map<std::string, uint32_t> failures_;
  std::set<std::string> suspect_;
};

}  // namespace dfs
