/*
 * main.c
 *
 * Host test harness for the feedback anti-alias filter: the biquad module
 * (biquad.c / biquad.h) and the measurement chain it sits in.
 *
 * It compiles THE REAL firmware module - not a copy and not a
 * reimplementation - against the REAL configuration header, so what is measured
 * here is what runs on the target.
 *
 * Exit status is 0 only if every check passes.
 */

#include <stdio.h>
#include <string.h>

#include "harness.h"

void test_biquad_run(void);
void test_antialias_run(void);

int main(int argc, char **argv)
{
    int biquad = 1, antialias = 1;

    for (int i = 1; i < argc; i++)
    {
        if (strcmp(argv[i], "--biquad-only") == 0)
        {
            antialias = 0;
        }
        else if (strcmp(argv[i], "--antialias-only") == 0)
        {
            biquad = 0;
        }
        else
        {
            printf("usage: %s [--biquad-only | --antialias-only]\n", argv[0]);
            return 2;
        }
    }

    if (biquad)    { test_biquad_run(); }
    if (antialias) { test_antialias_run(); }

    return harness_report();
}
