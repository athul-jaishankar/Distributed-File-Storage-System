// Structured, single-line logging: "ts=... level=... op=... key=value ...".
#pragma once

#include <initializer_list>
#include <string>
#include <utility>

namespace dfs {

using LogField = std::pair<std::string, std::string>;

// Writes one line to stderr. Values containing spaces or quotes are quoted.
void LogEvent(const std::string& level, std::initializer_list<LogField> fields);

inline void LogInfo(std::initializer_list<LogField> f) { LogEvent("info", f); }
inline void LogWarn(std::initializer_list<LogField> f) { LogEvent("warn", f); }
inline void LogError(std::initializer_list<LogField> f) { LogEvent("error", f); }

std::string IsoTimestampNow();

}  // namespace dfs
