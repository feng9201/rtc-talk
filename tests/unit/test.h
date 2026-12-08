// Copyright (c) 2026 rtc-rk-win contributors.
/**
 * @file test.h
 * @brief Release-enabled test checks and dependency-exception reporting.
 */

#ifndef RTC_RK_CLIENT_TESTS_UNIT_TEST_H_
#define RTC_RK_CLIENT_TESTS_UNIT_TEST_H_

#include <cstdlib>
#include <exception>
#include <iostream>
#include <string>

// Unlike assert(), these checks also run in Release/NDEBUG builds.
/** Abort the test process on failure, including in Release/NDEBUG builds. */
[[noreturn]] inline void FailCheck(const char* file, int line,
                                   const char* condition) {
  std::cerr << "FAIL: " << file << ':' << line << ": " << condition << '\n';
  std::abort();
}

#define CHECK(condition)                         \
  do {                                           \
    if (!(condition)) {                          \
      FailCheck(__FILE__, __LINE__, #condition); \
    }                                            \
  } while (false)

template <typename F>
int TestMain(F run) {
  try {
    run();
    std::cout << "PASS\n";
    return 0;
  } catch (const std::exception& e) {
    std::cerr << "FAIL: " << e.what() << '\n';
    return 1;
  } catch (...) {
    std::cerr << "FAIL: non-standard exception\n";
    return 1;
  }
}

#endif  // RTC_RK_CLIENT_TESTS_UNIT_TEST_H_
