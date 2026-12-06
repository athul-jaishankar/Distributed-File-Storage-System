// Consistent-hash ring with virtual nodes. Shared by client and servers.
//
// Placement rule (identical everywhere):
//   H(text)   = first 8 bytes of SHA-256(text) as big-endian uint64
//   token     = H("node:" + id + ":" + decimal_index), index in [0, virtual_nodes)
//   position  = H("file:" + key)
//   start     = first token >= position (lower_bound), wrapping to index 0
//   owners    = walk clockwise, collecting distinct physical node IDs
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "common/config.h"
#include "common/status.h"

namespace dfs {

struct RingToken {
  uint64_t position;
  std::string node_id;
  uint32_t index;
};

class HashRing {
 public:
  // Builds the ring. Fails on fewer nodes than the replication factor.
  static Status Build(const ClusterConfig& cfg, HashRing* out);

  // Returns `replication_factor` distinct node IDs; [0] is the primary.
  std::vector<std::string> Owners(const std::string& key) const;
  // Same walk, starting from an explicit ring position (exposed for tests).
  std::vector<std::string> OwnersAt(uint64_t position) const;

  static uint64_t KeyPosition(const std::string& key);
  static uint64_t TokenPosition(const std::string& node_id, uint32_t index);

  const std::vector<RingToken>& tokens() const { return tokens_; }
  const std::string& ring_version() const { return ring_version_; }

 private:
  std::vector<RingToken> tokens_;
  std::string ring_version_;
  size_t replication_factor_ = 3;
  size_t distinct_nodes_ = 0;
};

}  // namespace dfs
