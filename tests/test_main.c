/*
 * tests/test_main.c - entry point of the native unit test binary.
 */
#include "framework.h"

#include <stdio.h>

int main(void)
{
    setvbuf(stdout, NULL, _IONBF, 0);

    test_suite_begin("gma900 core");
    test_run_all();
    test_suite_end();

    printf("\n%d assertions, %d failures\n", test_assertion_count(),
           test_failure_count());

    if (test_failure_count() != 0) {
        printf("RESULT: FAIL\n");
        return 1;
    }
    printf("RESULT: PASS\n");
    return 0;
}
