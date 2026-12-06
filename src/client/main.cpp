// file-client: command-line front end. See `file-client --help`.
#include <iostream>
#include <string>
#include <vector>

#include "client/cli_args.h"
#include "client/client_ops.h"
#include "common/config.h"
#include "common/ring.h"

int main(int argc, char** argv) {
  std::vector<std::string> args(argv + 1, argv + argc);
  dfs::CliOptions opts;
  dfs::Status s = dfs::ParseCli(args, &opts);
  if (!s.ok()) {
    std::cerr << "error: " << s.message() << "\n\n" << dfs::UsageText();
    return dfs::kExitUsage;
  }
  if (opts.command == "help") {
    std::cout << dfs::UsageText();
    return dfs::kExitOk;
  }

  dfs::ClusterConfig cfg;
  s = dfs::LoadConfig(opts.config_path, &cfg);
  if (!s.ok()) {
    std::cerr << "error: " << s.message() << "\n";
    return dfs::kExitUsage;
  }
  dfs::HashRing ring;
  s = dfs::HashRing::Build(cfg, &ring);
  if (!s.ok()) {
    std::cerr << "error: " << s.message() << "\n";
    return dfs::kExitUsage;
  }

  if (opts.command == "upload") return dfs::RunUpload(opts, cfg, ring);
  if (opts.command == "download") return dfs::RunDownload(opts, cfg, ring);
  if (opts.command == "locate") return dfs::RunLocate(opts, cfg, ring);
  if (opts.command == "stat") return dfs::RunStat(opts, cfg, ring);
  if (opts.command == "health") return dfs::RunHealth(opts, cfg);
  std::cerr << dfs::UsageText();
  return dfs::kExitUsage;
}
