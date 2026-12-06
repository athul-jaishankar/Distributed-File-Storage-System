#include "common/log.h"

#include <chrono>
#include <cstdio>
#include <ctime>
#include <iostream>
#include <mutex>

namespace dfs {

namespace {
std::mutex g_log_mu;

std::string Quote(const std::string& v) {
  bool needs = v.empty();
  for (char c : v) {
    if (c == ' ' || c == '"' || c == '=' || static_cast<unsigned char>(c) < 0x20) { needs = true; break; }
  }
  if (!needs) return v;
  std::string out = "\"";
  for (char c : v) {
    if (c == '"' || c == '\\') { out.push_back('\\'); out.push_back(c); }
    else if (static_cast<unsigned char>(c) < 0x20) out.push_back('?');
    else out.push_back(c);
  }
  out.push_back('"');
  return out;
}
}  // namespace

std::string IsoTimestampNow() {
  using namespace std::chrono;
  auto now = system_clock::now();
  std::time_t t = system_clock::to_time_t(now);
  auto ms = duration_cast<milliseconds>(now.time_since_epoch()).count() % 1000;
  std::tm tm{};
  gmtime_r(&t, &tm);
  char buf[64];
  std::snprintf(buf, sizeof(buf), "%04d-%02d-%02dT%02d:%02d:%02d.%03dZ", tm.tm_year + 1900, tm.tm_mon + 1,
                tm.tm_mday, tm.tm_hour, tm.tm_min, tm.tm_sec, static_cast<int>(ms));
  return buf;
}

void LogEvent(const std::string& level, std::initializer_list<LogField> fields) {
  std::string line = "ts=" + IsoTimestampNow() + " level=" + level;
  for (const auto& f : fields) {
    line += " " + f.first + "=" + Quote(f.second);
  }
  std::lock_guard<std::mutex> lk(g_log_mu);
  std::cerr << line << std::endl;
}

}  // namespace dfs
