#include <chrono>
#include <exception>

#include "mini_test.h"

int main(int argc, char** argv) {
  std::string filter = argc > 1 ? argv[1] : "";
  int run = 0, failed_tests = 0;
  for (const auto& t : minitest::Registry()) {
    std::string full = t.suite + "." + t.name;
    if (!filter.empty() && full.rfind(filter, 0) != 0) continue;
    ++run;
    int before = minitest::Failures();
    auto start = std::chrono::steady_clock::now();
    try {
      t.fn();
    } catch (const minitest::AssertionAbort&) {
    } catch (const std::exception& e) {
      minitest::Fail(__FILE__, __LINE__, full + " threw: " + e.what());
    }
    auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();
    bool ok = minitest::Failures() == before;
    if (!ok) ++failed_tests;
    std::cout << (ok ? "[  OK  ] " : "[ FAIL ] ") << full << " (" << ms << " ms)\n";
  }
  std::cout << run << " tests, " << failed_tests << " failed\n";
  if (run == 0) {
    std::cerr << "no tests matched filter '" << filter << "'\n";
    return 1;
  }
  return failed_tests == 0 ? 0 : 1;
}
