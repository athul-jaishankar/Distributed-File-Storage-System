// Background heartbeat: probes peers' Health RPC every interval and marks a
// peer suspect after N consecutive failures. Diagnostic only — placement and
// read attempts never depend on it (RPC outcomes are the final authority).
#pragma once

#include <atomic>
#include <condition_variable>
#include <mutex>
#include <thread>

#include "common/concurrency.h"
#include "common/config.h"

namespace dfs {

class HealthMonitor {
 public:
  HealthMonitor(ClusterConfig cfg, std::string self_id);
  ~HealthMonitor();
  void Start();
  void Stop();
  const SuspicionTracker& tracker() const { return tracker_; }

 private:
  void Run();

  ClusterConfig cfg_;
  std::string self_;
  SuspicionTracker tracker_;
  std::thread thread_;
  std::mutex mu_;
  std::condition_variable cv_;
  bool stop_ = false;
};

}  // namespace dfs
