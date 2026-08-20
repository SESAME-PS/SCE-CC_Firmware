/*
 * harness.h
 *
 * Check bookkeeping shared by the time-base and duty-modulator test families.
 *
 * A check is one property, evaluated once, belonging to a numbered family. The
 * harness records how many ran and how many failed per family, prints the first
 * few failures of each family in full, and exits non-zero if anything failed -
 * so it works as a regression gate rather than as something to read.
 *
 * The state lives in harness.c, not here. It was `static` in this header once,
 * which gave every translation unit its own private copy of the tally: the
 * families accumulated in test_timebase.c's copy and main.c reported from its
 * own empty one, so failures printed while the summary said zero.
 */

#ifndef HARNESS_H_
#define HARNESS_H_

#include <stdio.h>

#define HARNESS_FAILURES_SHOWN   6

typedef struct
{
    const char *id;
    const char *title;
    long        ran;
    long        failed;
} harness_family_t;

/* Finds or creates the family with this id. */
harness_family_t *harness_family(const char *id, const char *title);

/* Prints the per-family table. Returns 0 if every check passed. */
int harness_report(void);

/* The same verdict without the table, for the variant runs whose output is one
 * summary line inside a comparison the table would bury. */
int harness_verdict(void);

/* Records one check. Prints nothing while it passes; prints the caller's
 * description for the first HARNESS_FAILURES_SHOWN failures in the family, then
 * only counts, so an exhaustive sweep that goes wrong does not bury the others. */
#define CHECK(fam_id, fam_title, cond, ...)                                       \
    do {                                                                          \
        harness_family_t *f_ = harness_family((fam_id), (fam_title));             \
        f_->ran++;                                                                \
        if (!(cond))                                                              \
        {                                                                         \
            f_->failed++;                                                         \
            if (f_->failed <= HARNESS_FAILURES_SHOWN)                             \
            {                                                                     \
                printf("  FAIL %s: ", f_->id);                                    \
                printf(__VA_ARGS__);                                              \
                printf("\n");                                                     \
            }                                                                     \
            else if (f_->failed == HARNESS_FAILURES_SHOWN + 1)                    \
            {                                                                     \
                printf("  FAIL %s: ... further failures counted only\n", f_->id); \
            }                                                                     \
        }                                                                         \
    } while (0)

#endif /* HARNESS_H_ */
