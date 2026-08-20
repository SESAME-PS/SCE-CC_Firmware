/*
 * main.c
 *
 * Host test harness for the pure timing modules behind the buck's duty
 * resolution. It compiles the REAL firmware modules - not copies and not
 * reimplementations - so what is measured here is what runs on the target.
 *
 * Exit status is 0 only if every check passes.
 */

#include <stdio.h>
#include <string.h>

#include "harness.h"

void test_timebase_run(void);

int main(int argc, char **argv)
{
    for (int i = 1; i < argc; i++)
    {
        if (strcmp(argv[i], "--timebase-only") == 0)
        {
            continue;
        }
        printf("usage: %s [--timebase-only]\n", argv[0]);
        return 2;
    }

    test_timebase_run();

    return harness_report();
}
