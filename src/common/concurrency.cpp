#include "common/concurrency.h"

namespace dfs {

void KeyLockTable::Lock(const std::string& key) {
  std::unique_lock<std::mutex> lk(mu_);
  cv_.wait(lk, [&] { return held_.count(key) == 0; });
  held_.insert(key);
}

void KeyLockTable::Unlock(const std::string& key) {
  {
    std::lock_guard<std::mutex> lk(mu_);
    held_.erase(key);
  }
  cv_.notify_all();
}

TransferLimiter::Permit TransferLimiter::TryAcquire() {
  std::lock_guard<std::mutex> lk(mu_);
  if (in_use_ >= max_) return Permit();
  ++in_use_;
  return Permit(this);
}

uint32_t TransferLimiter::in_use() const {
  std::lock_guard<std::mutex> lk(mu_);
  return in_use_;
}

void TransferLimiter::Release() {
  std::lock_guard<std::mutex> lk(mu_);
  if (in_use_ > 0) --in_use_;
}

bool SuspicionTracker::RecordSuccess(const std::string& node) {
  std::lock_guard<std::mutex> lk(mu_);
  failures_[node] = 0;
  return suspect_.erase(node) > 0;
}

bool SuspicionTracker::RecordFailure(const std::string& node) {
  std::lock_guard<std::mutex> lk(mu_);
  uint32_t& f = failures_[node];
  ++f;
  if (f >= threshold_ && !suspect_.count(node)) {
    suspect_.insert(node);
    return true;
  }
  return false;
}

bool SuspicionTracker::IsSuspect(const std::string& node) const {
  std::lock_guard<std::mutex> lk(mu_);
  return suspect_.count(node) != 0;
}

uint32_t SuspicionTracker::ConsecutiveFailures(const std::string& node) const {
  std::lock_guard<std::mutex> lk(mu_);
  auto it = failures_.find(node);
  return it == failures_.end() ? 0 : it->second;
}

}  // namespace dfs
