#include "server/health_monitor.h"

#include <map>
#include <memory>

#include "common/log.h"
#include "common/rpc_util.h"

namespace dfs {

HealthMonitor::HealthMonitor(ClusterConfig cfg, std::string self_id)
    : cfg_(std::move(cfg)), self_(std::move(self_id)), tracker_(cfg_.limits.suspect_after_failures) {}

HealthMonitor::~HealthMonitor() { Stop(); }

void HealthMonitor::Start() { thread_ = std::thread([this] { Run(); }); }

void HealthMonitor::Stop() {
  {
    std::lock_guard<std::mutex> lk(mu_);
    stop_ = true;
  }
  cv_.notify_all();
  if (thread_.joinable()) thread_.join();
}

void HealthMonitor::Run() {
  std::map<std::string, std::unique_ptr<FileStorage::Stub>> stubs;
  for (const auto& n : cfg_.nodes) {
    if (n.id != self_) stubs[n.id] = FileStorage::NewStub(MakeChannel(n.endpoint));
  }
  while (true) {
    for (auto& kv : stubs) {
      grpc::ClientContext ctx;
      SetDeadlineMs(&ctx, cfg_.limits.health_deadline_ms);
      HealthRequest req;
      HealthReply reply;
      grpc::Status st = kv.second->Health(&ctx, req, &reply);
      bool ok = st.ok() && reply.node_id() == kv.first && reply.ring_version() == cfg_.ring_version;
      if (ok) {
        if (tracker_.RecordSuccess(kv.first)) {
          LogInfo({{"op", "heartbeat"}, {"node", self_}, {"peer", kv.first}, {"state", "healthy"}});
        }
      } else {
        std::string why = st.ok() ? "identity/ring_version mismatch" : st.error_message();
        if (tracker_.RecordFailure(kv.first)) {
          LogWarn({{"op", "heartbeat"}, {"node", self_}, {"peer", kv.first}, {"state", "suspect"},
                   {"consecutive_failures", std::to_string(tracker_.ConsecutiveFailures(kv.first))},
                   {"error", why}});
        }
      }
    }
    std::unique_lock<std::mutex> lk(mu_);
    if (cv_.wait_for(lk, std::chrono::milliseconds(cfg_.limits.health_interval_ms), [this] { return stop_; })) {
      return;
    }
  }
}

}  // namespace dfs
