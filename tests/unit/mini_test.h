// A tiny, dependency-free unit-test harness (avoids needing GoogleTest to be
// downloaded at build time). Usage:
//   TEST(Suite, Name) { EXPECT_EQ(1, 1); ASSERT_TRUE(ok); }
// Run: unit_tests [suite-prefix]
#pragma once

#include <functional>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

namespace minitest {

struct TestCase {
  std::string suite;
  std::string name;
  std::function<void()> fn;
};

inline std::vector<TestCase>& Registry() {
  static std::vector<TestCase> r;
  return r;
}

inline int& Failures() {
  static int f = 0;
  return f;
}

struct Registrar {
  Registrar(const char* suite, const char* name, std::function<void()> fn) {
    Registry().push_back({suite, name, std::move(fn)});
  }
};

struct AssertionAbort {};

template <typename A, typename B>
std::string Describe(const A& a, const B& b) {
  std::ostringstream o;
  o << "  left:  " << a << "\n  right: " << b;
  return o.str();
}

inline void Fail(const char* file, int line, const std::string& what) {
  ++Failures();
  std::cerr << file << ":" << line << ": FAILED " << what << "\n";
}

}  // namespace minitest

#define MT_CONCAT2(a, b) a##b
#define MT_CONCAT(a, b) MT_CONCAT2(a, b)

#define TEST(suite, name)                                                         \
  static void MT_CONCAT(test_##suite##_, name)();                                 \
  static ::minitest::Registrar MT_CONCAT(reg_##suite##_, name)(#suite, #name,     \
                                                               &MT_CONCAT(test_##suite##_, name)); \
  static void MT_CONCAT(test_##suite##_, name)()

#define EXPECT_TRUE(c) \
  do { if (!(c)) ::minitest::Fail(__FILE__, __LINE__, "EXPECT_TRUE(" #c ")"); } while (0)
#define EXPECT_FALSE(c) \
  do { if ((c)) ::minitest::Fail(__FILE__, __LINE__, "EXPECT_FALSE(" #c ")"); } while (0)
#define EXPECT_EQ(a, b)                                                                        \
  do {                                                                                         \
    auto&& mt_a = (a); auto&& mt_b = (b);                                                      \
    if (!(mt_a == mt_b))                                                                       \
      ::minitest::Fail(__FILE__, __LINE__, "EXPECT_EQ(" #a ", " #b ")\n" + ::minitest::Describe(mt_a, mt_b)); \
  } while (0)
#define EXPECT_NE(a, b) \
  do { if ((a) == (b)) ::minitest::Fail(__FILE__, __LINE__, "EXPECT_NE(" #a ", " #b ")"); } while (0)
#define ASSERT_TRUE(c)                                                          \
  do {                                                                          \
    if (!(c)) {                                                                 \
      ::minitest::Fail(__FILE__, __LINE__, "ASSERT_TRUE(" #c ")");             \
      throw ::minitest::AssertionAbort();                                       \
    }                                                                           \
  } while (0)
#define ASSERT_OK(expr)                                                                      \
  do {                                                                                       \
    ::dfs::Status mt_s = (expr);                                                             \
    if (!mt_s.ok()) {                                                                        \
      ::minitest::Fail(__FILE__, __LINE__, "ASSERT_OK(" #expr "): " + mt_s.ToString());     \
      throw ::minitest::AssertionAbort();                                                    \
    }                                                                                        \
  } while (0)
#define EXPECT_CODE(expr, expected_code)                                                              \
  do {                                                                                       \
    ::dfs::Status mt_s = (expr);                                                             \
    if (mt_s.code() != (expected_code))                                                               \
      ::minitest::Fail(__FILE__, __LINE__, "EXPECT_CODE(" #expr ", " #expected_code "): got " + mt_s.ToString()); \
  } while (0)
