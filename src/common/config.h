// Cluster configuration: static membership, ring settings and limits.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "common/status.h"

namespace dfs {

struct NodeInfo {
  std::string id;        // stable identity; this is what gets hashed
  std::string endpoint;  // host:port; differs between host and container configs
};

struct Limits {
  uint32_t max_chunk_bytes = 64 * 1024;           // 64 KiB
  uint64_t max_file_bytes = 100ull * 1024 * 1024;  // 100 MiB
  uint32_t transfer_deadline_ms = 60000;
  uint32_t health_deadline_ms = 2000;
  uint32_t health_interval_ms = 2000;
  uint32_t suspect_after_failures = 3;
  uint32_t max_key_bytes = 512;
  uint32_t max_concurrent_transfers = 16;
  uint32_t max_metadata_bytes = 4096;
};

struct ClusterConfig {
  std::string ring_version;
  uint32_t replication_factor = 3;
  uint32_t virtual_nodes = 64;
  std::vector<NodeInfo> nodes;
  Limits limits;

  const NodeInfo* FindNode(const std::string& id) const;
};

// Hard caps that a configuration file may not exceed.
constexpr uint32_t kAbsoluteMaxKeyBytes = 512;
constexpr uint32_t kAbsoluteMaxChunkBytes = 4 * 1024 * 1024;
constexpr uint32_t kSupportedReplicationFactor = 3;
constexpr uint32_t kMaxVirtualNodes = 1024;

Status ParseConfig(const std::string& text, ClusterConfig* out);
Status LoadConfig(const std::string& path, ClusterConfig* out);

}  // namespace dfs
