/*
 * harness.c
 *
 * The single copy of the check tally. See harness.h.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "harness.h"

#define HARNESS_MAX_FAMILIES  40

static harness_family_t g_families[HARNESS_MAX_FAMILIES];
static int              g_family_count = 0;

harness_family_t *harness_family(const char *id, const char *title)
{
    for (int i = 0; i < g_family_count; i++)
    {
        if (strcmp(g_families[i].id, id) == 0)
        {
            return &g_families[i];
        }
    }

    if (g_family_count >= HARNESS_MAX_FAMILIES)
    {
        /* Better to fail loudly than to silently stop counting a family. */
        printf("harness: more than %d check families\n", HARNESS_MAX_FAMILIES);
        exit(2);
    }

    harness_family_t *f = &g_families[g_family_count++];
    f->id     = id;
    f->title  = title;
    f->ran    = 0;
    f->failed = 0;
    return f;
}

int harness_verdict(void)
{
    for (int i = 0; i < g_family_count; i++)
    {
        if (g_families[i].failed != 0)
        {
            return 1;
        }
    }
    return 0;
}

int harness_report(void)
{
    long total_ran = 0, total_failed = 0;

    printf("\n");
    printf("---------------------------------------------------------------------------\n");
    printf(" %-5s %-52s %8s %7s\n", "", "check family", "cases", "failed");
    printf("---------------------------------------------------------------------------\n");
    for (int i = 0; i < g_family_count; i++)
    {
        printf(" %-5s %-52s %8ld %7ld%s\n",
               g_families[i].id, g_families[i].title,
               g_families[i].ran, g_families[i].failed,
               g_families[i].failed ? "  <<<" : "");
        total_ran    += g_families[i].ran;
        total_failed += g_families[i].failed;
    }
    printf("---------------------------------------------------------------------------\n");
    printf(" %-58s %8ld %7ld\n", "TOTAL", total_ran, total_failed);
    printf("---------------------------------------------------------------------------\n");

    return (total_failed == 0) ? 0 : 1;
}
