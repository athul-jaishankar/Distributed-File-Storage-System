#include "client/cli_args.h"

#include <set>

namespace dfs {

std::string UsageText() {
  return
      "Usage:\n"
      "  file-client upload <file> --key <key> --config <cluster.json>\n"
      "  file-client download <key> --output <path> --config <cluster.json> [--force]\n"
      "  file-client locate <key> --config <cluster.json>\n"
      "  file-client stat <key> --config <cluster.json>\n"
      "  file-client health --config <cluster.json>\n"
      "  file-client --help\n"
      "\n"
      "Exit codes: 0 ok, 2 usage/config, 3 local I/O, 4 RPC/replication,\n"
      "            5 integrity, 6 missing key, 7 conflicting contents\n";
}

Status ParseCli(const std::vector<std::string>& args, CliOptions* out) {
  CliOptions o;
  if (args.empty()) return InvalidArgument("missing command");
  for (const auto& a : args) {
    if (a == "--help" || a == "-h") { o.command = "help"; *out = o; return Status::Ok(); }
  }
  static const std::set<std::string> kCommands = {"upload", "download", "locate", "stat", "health"};
  o.command = args[0];
  if (!kCommands.count(o.command)) return InvalidArgument("unknown command '" + o.command + "'");

  std::vector<std::string> positional;
  bool have_key = false, have_output = false, have_config = false;
  for (size_t i = 1; i < args.size(); ++i) {
    const std::string& a = args[i];
    auto value = [&](std::string* dst, bool* seen) -> Status {
      if (*seen) return InvalidArgument(a + " given more than once");
      if (i + 1 >= args.size()) return InvalidArgument(a + " requires a value");
      *dst = args[++i];
      *seen = true;
      return Status::Ok();
    };
    Status s;
    if (a == "--key") s = value(&o.key, &have_key);
    else if (a == "--output") s = value(&o.output_path, &have_output);
    else if (a == "--config") s = value(&o.config_path, &have_config);
    else if (a == "--force") o.force = true;
    else if (a.size() > 1 && a[0] == '-') return InvalidArgument("unknown option '" + a + "'");
    else positional.push_back(a);
    if (!s.ok()) return s;
  }

  if (!have_config || o.config_path.empty()) return InvalidArgument("--config is required");

  auto want_positional = [&](size_t n, const char* what) -> Status {
    if (positional.size() < n) return InvalidArgument(std::string("missing ") + what);
    if (positional.size() > n) return InvalidArgument("unexpected argument '" + positional[n] + "'");
    return Status::Ok();
  };

  Status s;
  if (o.command == "upload") {
    if (!(s = want_positional(1, "<file>")).ok()) return s;
    o.input_path = positional[0];
    if (!have_key) return InvalidArgument("--key is required for upload");
    if (have_output || o.force) return InvalidArgument("--output/--force are not valid for upload");
  } else if (o.command == "download") {
    if (!(s = want_positional(1, "<key>")).ok()) return s;
    o.key = positional[0];
    if (have_key) return InvalidArgument("give the key positionally, not with --key");
    if (!have_output || o.output_path.empty()) return InvalidArgument("--output is required for download");
  } else if (o.command == "locate" || o.command == "stat") {
    if (!(s = want_positional(1, "<key>")).ok()) return s;
    o.key = positional[0];
    if (have_key || have_output || o.force) return InvalidArgument("unexpected option for " + o.command);
  } else if (o.command == "health") {
    if (!(s = want_positional(0, "")).ok()) return s;
    if (have_key || have_output || o.force) return InvalidArgument("unexpected option for health");
  }
  *out = o;
  return Status::Ok();
}

int ExitCodeForStatus(Code code) {
  switch (code) {
    case Code::kOk: return kExitOk;
    case Code::kNotFound: return kExitMissingKey;
    case Code::kAlreadyExists: return kExitConflict;
    case Code::kDataLoss: return kExitIntegrity;
    case Code::kFailedPrecondition: return kExitUsage;  // ring/config mismatch
    default: return kExitRpc;
  }
}

}  // namespace dfs
