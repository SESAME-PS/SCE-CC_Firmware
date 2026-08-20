/*
 * main.c
 *
 * Host test harness for the pure modules behind the buck's duty resolution:
 * the time base (timebase.c) and the duty modulator (duty_modulator.c). It
 * compiles the REAL firmware modules - not copies and not reimplementations -
 * so what is measured here is what runs on the target.
 *
 * Exit status is 0 only if every check passes.
 */

#include <stdio.h>
#include <string.h>

#include "harness.h"

void test_timebase_run(void);
void test_modulator_run(void);
void test_modulator_run_spectrum_only(void);

int main(int argc, char **argv)
{
    int timebase = 1, modulator = 1, spectrum_only = 0;

    for (int i = 1; i < argc; i++)
    {
        if (strcmp(argv[i], "--timebase-only") == 0)
        {
            modulator = 0;
        }
        else if (strcmp(argv[i], "--modulator-only") == 0)
        {
            timebase = 0;
        }
        else if (strcmp(argv[i], "--spectrum-only") == 0)
        {
            timebase = 0;
            spectrum_only = 1;
        }
        else
        {
            printf("usage: %s [--timebase-only | --modulator-only | --spectrum-only]\n",
                   argv[0]);
            return 2;
        }
    }

    if (timebase)       { test_timebase_run(); }
    if (spectrum_only)  { test_modulator_run_spectrum_only(); }
    else if (modulator) { test_modulator_run(); }

    /* A variant run contributes one line to a comparison table, so it reports
     * its verdict through the exit status only - printing the full family table
     * four times over would bury the thing being compared. */
    return spectrum_only ? harness_verdict() : harness_report();
}
