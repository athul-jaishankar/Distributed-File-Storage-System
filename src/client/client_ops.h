// file-client commands. Each returns a CLI-03 exit code.
#pragma once

#include "client/cli_args.h"
#include "common/config.h"
#include "common/ring.h"

namespace dfs {

int RunUpload(const CliOptions& o, const ClusterConfig& cfg, const HashRing& ring);
int RunDownload(const CliOptions& o, const ClusterConfig& cfg, const HashRing& ring);
int RunLocate(const CliOptions& o, const ClusterConfig& cfg, const HashRing& ring);
int RunStat(const CliOptions& o, const ClusterConfig& cfg, const HashRing& ring);
int RunHealth(const CliOptions& o, const ClusterConfig& cfg);

}  // namespace dfs
