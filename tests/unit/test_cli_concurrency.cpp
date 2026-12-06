#include <algorithm>
#include <chrono>
#include <mutex>
#include <thread>

#include "client/cli_args.h"
#include "common/concurrency.h"
#include "mini_test.h"

using namespace dfs;

namespace {
Status P(std::vector<std::string> a, CliOptions* o) { return ParseCli(a, o); }
}  // namespace

TEST(Cli, ParsesAllCommands) {  // T01 (argument part)
  CliOptions o;
  ASSERT_OK(P({"upload", "./report.pdf", "--key", "reports/report.pdf", "--config", "cluster.json"}, &o));
  EXPECT_EQ(o.command, std::string("upload"));
  EXPECT_EQ(o.input_path, std::string("./report.pdf"));
  EXPECT_EQ(o.key, std::string("reports/report.pdf"));
  ASSERT_OK(P({"download", "reports/report.pdf", "--output", "./copy.pdf", "--config", "c.json", "--force"}, &o));
  EXPECT_EQ(o.key, std::string("reports/report.pdf"));
  EXPECT_EQ(o.output_path, std::string("./copy.pdf"));
  EXPECT_TRUE(o.force);
  ASSERT_OK(P({"locate", "k", "--config", "c.json"}, &o));
  ASSERT_OK(P({"stat", "k", "--config", "c.json"}, &o));
  ASSERT_OK(P({"health", "--config", "c.json"}, &o));
  ASSERT_OK(P({"--help"}, &o));
  EXPECT_EQ(o.command, std::string("help"));
  ASSERT_OK(P({"upload", "-h"}, &o));
  EXPECT_EQ(o.command, std::string("help"));
}

TEST(Cli, RejectsBadArguments) {
  CliOptions o;
  EXPECT_CODE(P({}, &o), Code::kInvalidArgument);
  EXPECT_CODE(P({"frobnicate", "--config", "c"}, &o), Code::kInvalidArgument);
  EXPECT_CODE(P({"upload", "f", "--config", "c"}, &o), Code::kInvalidArgument);           // no --key
  EXPECT_CODE(P({"upload", "--key", "k", "--config", "c"}, &o), Code::kInvalidArgument);  // no file
  EXPECT_CODE(P({"upload", "f", "--key", "k"}, &o), Code::kInvalidArgument);              // no config
  EXPECT_CODE(P({"upload", "f", "g", "--key", "k", "--config", "c"}, &o), Code::kInvalidArgument);
  EXPECT_CODE(P({"upload", "f", "--key"}, &o), Code::kInvalidArgument);                   // missing value
  EXPECT_CODE(P({"upload", "f", "--key", "k", "--key", "j", "--config", "c"}, &o), Code::kInvalidArgument);
  EXPECT_CODE(P({"download", "k", "--config", "c"}, &o), Code::kInvalidArgument);         // no output
  EXPECT_CODE(P({"locate", "--config", "c"}, &o), Code::kInvalidArgument);
  EXPECT_CODE(P({"health", "extra", "--config", "c"}, &o), Code::kInvalidArgument);
  EXPECT_CODE(P({"health", "--config", "c", "--bogus"}, &o), Code::kInvalidArgument);
}

TEST(Cli, ExitCodeMapping) {
  EXPECT_EQ(ExitCodeForStatus(Code::kOk), 0);
  EXPECT_EQ(ExitCodeForStatus(Code::kUnavailable), 4);
  EXPECT_EQ(ExitCodeForStatus(Code::kDeadlineExceeded), 4);
  EXPECT_EQ(ExitCodeForStatus(Code::kDataLoss), 5);
  EXPECT_EQ(ExitCodeForStatus(Code::kNotFound), 6);
  EXPECT_EQ(ExitCodeForStatus(Code::kAlreadyExists), 7);
}

TEST(Concurrency, SuspicionAfterThreeFailures) {
  SuspicionTracker t(3);
  EXPECT_FALSE(t.RecordFailure("A"));
  EXPECT_FALSE(t.RecordFailure("A"));
  EXPECT_FALSE(t.IsSuspect("A"));
  EXPECT_TRUE(t.RecordFailure("A"));   // transition to suspect
  EXPECT_TRUE(t.IsSuspect("A"));
  EXPECT_FALSE(t.RecordFailure("A"));  // already suspect
  EXPECT_TRUE(t.RecordSuccess("A"));   // cleared
  EXPECT_FALSE(t.IsSuspect("A"));
  EXPECT_EQ(t.ConsecutiveFailures("A"), 0u);
  EXPECT_FALSE(t.RecordFailure("A"));  // counter restarted
}

TEST(Concurrency, TransferLimiterBounds) {
  TransferLimiter l(2);
  auto a = l.TryAcquire();
  auto b = l.TryAcquire();
  auto c = l.TryAcquire();
  EXPECT_TRUE(a.valid());
  EXPECT_TRUE(b.valid());
  EXPECT_FALSE(c.valid());
  a.Reset();
  auto d = l.TryAcquire();
  EXPECT_TRUE(d.valid());
  EXPECT_EQ(l.in_use(), 2u);
}

TEST(Concurrency, KeyLockSerializesSameKey) {
  KeyLockTable locks;
  int counter = 0;
  int max_seen = 0;
  std::mutex m;
  std::vector<std::thread> ts;
  for (int i = 0; i < 8; ++i) {
    ts.emplace_back([&] {
      KeyLockTable::Guard g(&locks, "same");
      { std::lock_guard<std::mutex> lk(m); ++counter; max_seen = std::max(max_seen, counter); }
      std::this_thread::sleep_for(std::chrono::milliseconds(5));
      { std::lock_guard<std::mutex> lk(m); --counter; }
    });
  }
  for (auto& t : ts) t.join();
  EXPECT_EQ(max_seen, 1);
}
