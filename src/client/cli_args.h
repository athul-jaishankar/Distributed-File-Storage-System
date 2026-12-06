// Command-line parsing for file-client (no gRPC dependency; unit tested).
#pragma once

#include <string>
#include <vector>

#include "common/status.h"

namespace dfs {

// CLI-03 exit codes.
enum ExitCode : int {
  kExitOk = 0,
  kExitUsage = 2,       // usage or configuration error
  kExitLocalIo = 3,     // local file I/O
  kExitRpc = 4,         // RPC / replication failure
  kExitIntegrity = 5,   // checksum / corruption
  kExitMissingKey = 6,  // key not found
  kExitConflict = 7,    // same key, different contents
};

struct CliOptions {
  std::string command;  // upload | download | locate | stat | health | help
  std::string input_path;
  std::string key;
  std::string output_path;
  std::string config_path;
  bool force = false;
};

// Parses argv (excluding argv[0]). On failure returns INVALID_ARGUMENT with a
// human-readable reason; the caller prints usage and exits with kExitUsage.
Status ParseCli(const std::vector<std::string>& args, CliOptions* out);

std::string UsageText();

// Maps a final RPC status to a CLI exit code.
int ExitCodeForStatus(Code code);

}  // namespace dfs
