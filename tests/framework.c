/*
 * tests/framework.c - minimal test harness, see tests/framework.h.
 */
#include "framework.h"

#include "../core/format.h"

#include <stdio.h>
#include <string.h>

#define MAX_CASES 256

struct test_case {
    const char *name;
    void (*fn)(void);
    bool used;
};

static struct test_case g_cases[MAX_CASES];
static size_t g_case_count;
static int g_failures;
static int g_assertions;
static const char *g_suite = "(none)";

void test_suite_begin(const char *name)
{
    g_suite = name;
    printf("[suite] %s\n", name);
}

void test_suite_end(void)
{
    printf("[suite] %s done\n", g_suite);
}

void test_register_case(const char *name, void (*fn)(void))
{
    if (g_case_count >= MAX_CASES) {
        fprintf(stderr, "too many test cases (max %d)\n", MAX_CASES);
        return;
    }
    g_cases[g_case_count].name = name;
    g_cases[g_case_count].fn = fn;
    g_cases[g_case_count].used = true;
    g_case_count++;
}

void test_failure(const char *file, int line, const char *message)
{
    g_failures++;
    printf("  FAIL %s:%d: %s\n", file, line, message);
}

void test_check_impl(bool condition, const char *file, int line,
                     const char *expression)
{
    g_assertions++;
    if (!condition) {
        char buffer[512];
        gma900_snprintf(buffer, sizeof(buffer), "check failed: %s", expression);
        test_failure(file, line, buffer);
    }
}

void test_check_u32_impl(uint32_t actual, uint32_t expected, const char *file,
                         int line, const char *expression)
{
    g_assertions++;
    if (actual != expected) {
        char buffer[512];
        gma900_snprintf(buffer, sizeof(buffer),
                        "check failed: %s (actual 0x%08x, expected 0x%08x)",
                        expression, actual, expected);
        test_failure(file, line, buffer);
    }
}

int test_failure_count(void)
{
    return g_failures;
}

int test_assertion_count(void)
{
    return g_assertions;
}

void test_run_all(void)
{
    for (size_t i = 0; i < g_case_count; i++) {
        int failures_before = g_failures;
        printf("[case] %s\n", g_cases[i].name);
        g_cases[i].fn();
        if (g_failures == failures_before) {
            printf("[case] %s ok\n", g_cases[i].name);
        }
    }
}
