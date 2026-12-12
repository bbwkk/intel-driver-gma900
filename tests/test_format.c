/*
 * tests/test_format.c - unit tests for the core formatter.
 */
#include "framework.h"

#include "../core/format.h"

#include <string.h>

TEST_CASE(test_format_plain_string)
{
    char buffer[32];

    CHECK_EQ_U32(gma900_snprintf(buffer, sizeof(buffer), "abc"), 3u);
    CHECK(strcmp(buffer, "abc") == 0);
}

TEST_CASE(test_format_hex_zero_padded)
{
    char buffer[32];

    CHECK_EQ_U32(gma900_snprintf(buffer, sizeof(buffer), "%08x", 0x12u), 8u);
    CHECK(strcmp(buffer, "00000012") == 0);
}

TEST_CASE(test_format_uppercase_and_width)
{
    char buffer[32];

    CHECK_EQ_U32(gma900_snprintf(buffer, sizeof(buffer), "%X", 0xbeefu), 4u);
    CHECK(strcmp(buffer, "BEEF") == 0);

    CHECK_EQ_U32(gma900_snprintf(buffer, sizeof(buffer), "%5u", 42u), 5u);
    CHECK(strcmp(buffer, "   42") == 0);
}

TEST_CASE(test_format_signed)
{
    char buffer[32];

    CHECK_EQ_U32(gma900_snprintf(buffer, sizeof(buffer), "%d", -42), 3u);
    CHECK(strcmp(buffer, "-42") == 0);

    CHECK_EQ_U32(gma900_snprintf(buffer, sizeof(buffer), "%05d", -42), 5u);
    CHECK(strcmp(buffer, "-0042") == 0);

    CHECK_EQ_U32(gma900_snprintf(buffer, sizeof(buffer), "%ld", (long)7), 1u);
    CHECK(strcmp(buffer, "7") == 0);
}

TEST_CASE(test_format_strings_and_chars)
{
    char buffer[32];

    CHECK_EQ_U32(gma900_snprintf(buffer, sizeof(buffer), "%s-%c", "ab", 'c'),
                 4u);
    CHECK(strcmp(buffer, "ab-c") == 0);

    CHECK_EQ_U32(gma900_snprintf(buffer, sizeof(buffer), "%s", (char *)0), 6u);
    CHECK(strcmp(buffer, "(null)") == 0);

    CHECK_EQ_U32(gma900_snprintf(buffer, sizeof(buffer), "100%%"), 4u);
    CHECK(strcmp(buffer, "100%") == 0);
}

TEST_CASE(test_format_pointer)
{
    char buffer[32];

    CHECK_EQ_U32(gma900_snprintf(buffer, sizeof(buffer), "%p", (void *)0x1234u),
                 10u);
    CHECK(strcmp(buffer, "0x00001234") == 0);
}

TEST_CASE(test_format_truncation)
{
    char buffer[4];

    memset(buffer, 'X', sizeof(buffer));
    /* snprintf semantics: returns the untruncated length, NUL terminates. */
    CHECK_EQ_U32(gma900_snprintf(buffer, sizeof(buffer), "abcdef"), 6u);
    CHECK(strcmp(buffer, "abc") == 0);

    CHECK_EQ_U32(gma900_snprintf(buffer, 0, "abcdef"), 6u);
}

TEST_CASE(test_format_unknown_conversion)
{
    char buffer[16];

    CHECK_EQ_U32(gma900_snprintf(buffer, sizeof(buffer), "%q", 1), 2u);
    CHECK(strcmp(buffer, "%q") == 0);
}
