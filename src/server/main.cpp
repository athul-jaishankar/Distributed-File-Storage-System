// file-server: one storage node.
//
//   file-server --config /etc/dfs/cluster.json --node-id A [--data /data] [--listen 0.0.0.0:50051]
//
// DFS_NODE_ID / DFS_CONFIG / DFS_DATA_DIR / DFS_LISTEN environment variables
// are used when the corresponding flag is absent (handy in Compose).
#include <atomic>
#include <csignal>
#include <cstdlib>
#include <iostream>
#include <thread>

#include "common/config.h"
#include "common/log.h"
#include "common/object_store.h"
#include "common/ring.h"
#include "server/health_monitor.h"
#include "server/storage_service.h"

namespace {

std::atomic<bool> g_stop{false};
void OnSignal(int) { g_stop = true; }

std::string EnvOr(const char* name, const std::string& fallback) {
  const char* v = std::getenv(name);
  return (v && *v) ? v : fallback;
}

int Usage(const std::string& why) {
  std::cerr << "file-server: " << why << "\n"
            << "usage: file-server --config <cluster.json> --node-id <ID> [--data <dir>] [--listen <addr:port>]\n";
  return 2;
}

}  // namespace

int main(int argc, char** argv) {
  std::string config_path = EnvOr("DFS_CONFIG", "");
  std::string node_id = EnvOr("DFS_NODE_ID", "");
  std::string data_dir = EnvOr("DFS_DATA_DIR", "/data");
  std::string listen = EnvOr("DFS_LISTEN", "0.0.0.0:50051");
  for (int i = 1; i < argc; ++i) {
    std::string a = argv[i];
    auto next = [&](std::string* dst) {
      if (i + 1 >= argc) return false;
      *dst = argv[++i];
      return true;
    };
    bool ok = true;
    if (a == "--config") ok = next(&config_path);
    else if (a == "--node-id") ok = next(&node_id);
    else if (a == "--data") ok = next(&data_dir);
    else if (a == "--listen") ok = next(&listen);
    else if (a == "--help" || a == "-h") {
      std::cout << "usage: file-server --config <cluster.json> --node-id <ID> [--data <dir>] [--listen <addr:port>]\n";
      return 0;
    }
    else return Usage("unknown argument " + a);
    if (!ok) return Usage(a + " needs a value");
  }
  if (config_path.empty()) return Usage("--config is required");
  if (node_id.empty()) return Usage("--node-id is required");

  dfs::ClusterConfig cfg;
  dfs::Status s = dfs::LoadConfig(config_path, &cfg);
  if (!s.ok()) { std::cerr << s.ToString() << "\n"; return 2; }
  if (cfg.FindNode(node_id) == nullptr) return Usage("node id " + node_id + " is not in the configuration");
  dfs::HashRing ring;
  s = dfs::HashRing::Build(cfg, &ring);
  if (!s.ok()) { std::cerr << s.ToString() << "\n"; return 2; }

  dfs::ObjectStore store(data_dir, cfg.limits);
  int cleaned = 0;
  s = store.Init(&cleaned);
  if (!s.ok()) {
    dfs::LogError({{"op", "startup"}, {"node", node_id}, {"error", s.ToString()}});
    return 3;
  }

  dfs::StorageServiceImpl service(cfg, ring, node_id, &store);
  grpc::ServerBuilder builder;
  builder.AddListeningPort(listen, grpc::InsecureServerCredentials());
  builder.RegisterService(&service);
  builder.SetMaxReceiveMessageSize(8 * 1024 * 1024);
  builder.SetMaxSendMessageSize(8 * 1024 * 1024);
  std::unique_ptr<grpc::Server> server = builder.BuildAndStart();
  if (!server) {
    dfs::LogError({{"op", "startup"}, {"node", node_id}, {"error", "cannot listen on " + listen}});
    return 4;
  }
  dfs::LogInfo({{"op", "startup"}, {"node", node_id}, {"listen", listen}, {"data", data_dir},
                {"ring_version", cfg.ring_version}, {"abandoned_tmp_removed", std::to_string(cleaned)},
                {"status", "OK"}});

  dfs::HealthMonitor monitor(cfg, node_id);
  monitor.Start();

  std::signal(SIGINT, OnSignal);
  std::signal(SIGTERM, OnSignal);
  std::thread watcher([&] {
    while (!g_stop) std::this_thread::sleep_for(std::chrono::milliseconds(100));
    dfs::LogInfo({{"op", "shutdown"}, {"node", node_id}});
    monitor.Stop();
    server->Shutdown(std::chrono::system_clock::now() + std::chrono::seconds(5));
  });
  server->Wait();
  g_stop = true;
  watcher.join();
  return 0;
}
