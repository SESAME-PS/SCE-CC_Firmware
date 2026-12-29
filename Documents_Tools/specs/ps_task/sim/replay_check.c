/* replay_check.c : runs signal_check.h of CM7 on recorded loop values (spec ps_task, S3).
 * stdin: rows of 5 floats at 48 kHz: duty, V_DC_LINK, filtered V_PS, raw V_PS, loop on (0 or 1).
 * arguments: tolerance in V, samples for each tick (48 = 1 ms). Each phase of the tick runs separately.
 * Prints: the number of phases with a trip, and the first and last trip (ms), with the highest raw V_PS and the highest
 * duty * V_DC_LINK until the trip. Build and use: replay_check.py. */
#include <stdio.h>
#include <stdlib.h>
#include "signal_check.h"

#ifndef HOLD
#define HOLD 1      /* 0: each sample at once, for a comparison */
#endif

typedef struct { float duty, vin, vout, raw, on; } row_t;

int main(int argc, char **argv)
{
    const float tolerance = (float)atof(argv[1]);
    const int   per_tick  = atoi(argv[2]);
    static row_t row[4000000];
    const size_t n = fread(row, sizeof(row_t), 4000000, stdin);
    int    trips = 0;
    double first = 1e9, last = -1, v_max = 0, out_max = 0;

    (void)argc;
    for (int phase = 0; phase < per_tick; phase++)
    {
        signal_check_t check = {0};
        float v = 0, out = 0;
        for (size_t i = 0; i < n; i++)
        {
            const bool on = row[i].on != 0.0f;
            if (HOLD && on && ((i % 2u) == 0u))         /* as regulator.c with M = 2: each second sample waits */
            {
                signal_check_hold(&check, row[i].duty * row[i].vin, row[i].vout);
            }
            else
            {
                signal_check_sample(&check, on, BIQUAD_CORNER_FS_DIV_32, row[i].duty * row[i].vin, row[i].vout);
            }
            if (on && row[i].raw > v)                       { v = row[i].raw; }
            if (on && row[i].duty * row[i].vin > out)       { out = row[i].duty * row[i].vin; }
            if (((int)(i % (size_t)per_tick) == phase) && signal_check_tick(&check, on, tolerance))
            {
                const double ms = (double)i / 48.0;
                trips++;
                if (ms < first) { first = ms; }
                if (ms > last)  { last = ms; }
                if (v > v_max)  { v_max = v; }
                if (out > out_max) { out_max = out; }
                break;
            }
        }
    }
    printf("%d %d %.3f %.3f %.3f %.3f\n", trips, per_tick, first, last, v_max, out_max);
    return 0;
}
