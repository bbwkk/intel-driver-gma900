/*
 * tests/framework.h - minimal test harness (no external dependencies).
 *
 * Every test file exposes `void test_<suite>(void)` and registers cases with
 * TEST_CASE().  Failures are printed with file/line and make the process exit
 * non-zero, which is what scripts/build_and_test.sh checks.
 */
#ifndef GMA900_TESTS_FRAMEWORK_H
#define GMA900_TESTS_FRAMEWORK_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

void test_suite_begin(const char *name);
void test_suite_end(void);

void test_failure(const char *file, int line, const char *message);

int test_failure_count(void);
int test_assertion_count(void);

/* Implementation helpers used by the macros below. */
void test_register_case(const char *name, void (*fn)(void));
void test_run_all(void);
void test_check_impl(bool condition, const char *file, int line,
                     const char *expression);
void test_check_u32_impl(uint32_t actual, uint32_t expected, const char *file,
                         int line, const char *expression);

#define TEST_CASE(fn)                                                          \
    static void fn(void);                                                      \
    static void fn##_register(void) __attribute__((constructor));              \
    static void fn##_register(void) { test_register_case(#fn, fn); }           \
    static void fn(void)

#define CHECK(condition) test_check_impl((condition) != 0, __FILE__, __LINE__, #condition)

#define CHECK_EQ_U32(actual, expected)                                         \
    test_check_u32_impl((uint32_t)(actual), (uint32_t)(expected), __FILE__,    \
                        __LINE__, #actual " == " #expected)

#endif /* GMA900_TESTS_FRAMEWORK_H */
