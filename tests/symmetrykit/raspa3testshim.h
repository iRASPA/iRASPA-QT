#pragma once

// A small bridge that lets the regression tests of raspa3 (written against GoogleTest) run under Qt Test with
// their bodies unchanged: TEST(suite, name) registers a function, the EXPECT_/ASSERT_ macros report through
// QTest::qFail, and the class Raspa3Regressions (tst_raspa3regressions.h) runs every registered function as one
// data row of its test slot.

#include <QTest>
#include <QString>
#include <cmath>
#include <limits>
#include <algorithm>
#include <functional>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

namespace raspa3shim
{
struct RegisteredTest
{
  std::string suite;
  std::string name;
  void (*function)();
};

inline std::vector<RegisteredTest>& registeredTests()
{
  static std::vector<RegisteredTest> tests;
  return tests;
}

struct Registrar
{
  Registrar(const char* suite, const char* name, void (*function)())
  {
    registeredTests().push_back(RegisteredTest{suite, name, function});
  }
};

// collects the message streamed after a failed check and reports it when the statement ends
class Failure
{
 public:
  Failure(const char* file, int line, const std::string& what) : _file(file), _line(line) { _message << what; }
  Failure(const Failure&) = delete;
  ~Failure() { QTest::qFail(_message.str().c_str(), _file, _line); }
  template <typename T>
  Failure& operator<<(const T& value)
  {
    _message << ' ' << value;
    return *this;
  }
  Failure& operator<<(const QString& value)
  {
    _message << ' ' << value.toStdString();
    return *this;
  }

 private:
  const char* _file;
  int _line;
  std::ostringstream _message;
};

struct Voidify
{
  void operator&(const Failure&) const {}
};

#if defined(__clang__)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wsign-compare"
#elif defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wsign-compare"
#endif
template <typename A, typename B> bool eq(const A& a, const B& b) { return a == b; }
template <typename A, typename B> bool lt(const A& a, const B& b) { return a < b; }
template <typename A, typename B> bool le(const A& a, const B& b) { return a <= b; }
#if defined(__clang__)
#pragma clang diagnostic pop
#elif defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

inline bool isNear(double a, double b, double tolerance) { return std::fabs(a - b) <= tolerance; }

// EXPECT_DOUBLE_EQ: equal within four units in the last place
inline bool doubleEq(double a, double b)
{
  if (a == b) return true;
  const double scale = std::max(std::fabs(a), std::fabs(b));
  return std::fabs(a - b) <= 4.0 * std::numeric_limits<double>::epsilon() * scale;
}
}  // namespace raspa3shim

#define RASPA3_CHECK(condition, text) \
  if (condition)                      \
    ;                                 \
  else                                \
    raspa3shim::Voidify() & raspa3shim::Failure(__FILE__, __LINE__, text)

#define RASPA3_REQUIRE(condition, text) \
  if (condition)                        \
    ;                                   \
  else                                  \
    return raspa3shim::Voidify() & raspa3shim::Failure(__FILE__, __LINE__, text)

#define EXPECT_TRUE(c) RASPA3_CHECK(static_cast<bool>(c), "expected true: " #c)
#define EXPECT_FALSE(c) RASPA3_CHECK(!static_cast<bool>(c), "expected false: " #c)
#define EXPECT_EQ(a, b) RASPA3_CHECK(raspa3shim::eq((a), (b)), "expected equal: " #a " and " #b)
#define EXPECT_NE(a, b) RASPA3_CHECK(!raspa3shim::eq((a), (b)), "expected different: " #a " and " #b)
#define EXPECT_LT(a, b) RASPA3_CHECK(raspa3shim::lt((a), (b)), "expected: " #a " < " #b)
#define EXPECT_LE(a, b) RASPA3_CHECK(raspa3shim::le((a), (b)), "expected: " #a " <= " #b)
#define EXPECT_GT(a, b) RASPA3_CHECK(raspa3shim::lt((b), (a)), "expected: " #a " > " #b)
#define EXPECT_GE(a, b) RASPA3_CHECK(raspa3shim::le((b), (a)), "expected: " #a " >= " #b)
#define EXPECT_NEAR(a, b, t) RASPA3_CHECK(raspa3shim::isNear((a), (b), (t)), "expected near: " #a " and " #b)
#define EXPECT_DOUBLE_EQ(a, b) RASPA3_CHECK(raspa3shim::doubleEq((a), (b)), "expected equal: " #a " and " #b)

#define ASSERT_TRUE(c) RASPA3_REQUIRE(static_cast<bool>(c), "required true: " #c)
#define ASSERT_FALSE(c) RASPA3_REQUIRE(!static_cast<bool>(c), "required false: " #c)
#define ASSERT_EQ(a, b) RASPA3_REQUIRE(raspa3shim::eq((a), (b)), "required equal: " #a " and " #b)
#define ASSERT_NE(a, b) RASPA3_REQUIRE(!raspa3shim::eq((a), (b)), "required different: " #a " and " #b)
#define ASSERT_GE(a, b) RASPA3_REQUIRE(raspa3shim::le((b), (a)), "required: " #a " >= " #b)
#define ASSERT_GT(a, b) RASPA3_REQUIRE(raspa3shim::lt((b), (a)), "required: " #a " > " #b)

#define RASPA3_THROWS(statement, exception, result) \
  bool result = false;                              \
  try                                               \
  {                                                 \
    statement;                                      \
  }                                                 \
  catch (const exception&)                          \
  {                                                 \
    result = true;                                  \
  }                                                 \
  catch (...)                                       \
  {                                                 \
  }

#define RASPA3_CONCAT_(a, b) a##b
#define RASPA3_CONCAT(a, b) RASPA3_CONCAT_(a, b)

#define EXPECT_THROW(statement, exception)                                        \
  {                                                                               \
    RASPA3_THROWS(statement, exception, raspa3Thrown)                             \
    RASPA3_CHECK(raspa3Thrown, "expected " #exception " from: " #statement);      \
  }                                                                               \
  static_cast<void>(0)

#define EXPECT_NO_THROW(statement)                                 \
  {                                                                \
    bool raspa3Thrown = false;                                     \
    try                                                            \
    {                                                              \
      statement;                                                   \
    }                                                              \
    catch (...)                                                    \
    {                                                              \
      raspa3Thrown = true;                                         \
    }                                                              \
    RASPA3_CHECK(!raspa3Thrown, "expected no throw: " #statement); \
  }                                                                \
  raspa3shim::Sink()

namespace raspa3shim
{
// swallows a message streamed after EXPECT_NO_THROW
struct Sink
{
  template <typename T>
  const Sink& operator<<(const T&) const
  {
    return *this;
  }
};
}  // namespace raspa3shim

#define TEST(suite, name)                                                                     \
  static void suite##_##name();                                                               \
  static raspa3shim::Registrar raspa3Registrar_##suite##_##name(#suite, #name, &suite##_##name); \
  static void suite##_##name()
