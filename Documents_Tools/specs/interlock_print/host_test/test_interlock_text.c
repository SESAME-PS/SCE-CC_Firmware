/* Host test of interlock_text.c: the cases that the rig cannot cause (all bits
 * set, bits with no name, a small buffer). Run: bash run.sh */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "interlock_text.h"
#include "dsRegisters.h"
#include "dsParameters.h"
#include "rtc_time.h"

regs_stub_t REGS;
pars_stub_t PARS;

/* The same texts as rtc_time.c; the date is fixed. */
int rtc_time_format_iso(char *out, size_t max, uint32_t unix_s)
{
    return snprintf(out, max, "%s", (unix_s == 0u) ? "time not known" : "2026-12-24T14:03:11Z");
}
void _putchar(char c) { (void)c; }

static int fails;
static void check(int ok, const char *text) { printf("%s  %s\n", ok ? "PASS" : "FAIL", text); fails += !ok; }

int main(void)
{
    static char full[4096], cut[4096];

    PARS.byName.INTERLOCKS_MASK = 0xFFFFFDFFu;
    size_t n = interlock_text_write(full, sizeof(full));
    check(strcmp(full, "Interlocks: 0x00000000\r\nFirst:      none\r\nSecond:     none\r\n"
                       "Disabled:   Resistance\r\nWarnings:   0x00000000\r\n") == 0, "no bit set");

    REGS.byName.INTERLOCKS = 0x8010u;
    REGS.byName.FIRST_INTERLOCK = 0x8000u;
    REGS.byName.FIRST_INTERLOCK_TIME = 1u;
    REGS.byName.SECOND_INTERLOCK = 0x10u;
    PARS.byName.INTERLOCKS_MASK = 0xFFFFFFFFu;
    n = interlock_text_write(full, sizeof(full));
    check(strstr(full, "  bit  4  (unknown)\r\n  bit 15  Soft interlock\r\n") != NULL, "IP5: a bit with no name is shown");
    check(strstr(full, "First:      Soft interlock, 2026-12-24T14:03:11Z\r\n") != NULL, "first interlock with its time");
    check(strstr(full, "Second:     (unknown), time not known\r\n") != NULL, "second interlock, time not known");
    check(strstr(full, "Disabled:   none\r\n") != NULL, "no disabled interlock");

    /* All named bits: the longest text that the firmware can make now. */
    REGS.byName.INTERLOCKS = 0xABE7u;
    REGS.byName.WARNINGS = 0xFFFu;
    PARS.byName.INTERLOCKS_MASK = 0u;
    n = interlock_text_write(full, sizeof(full));
    printf("      all named bits: %zu characters\n", n);
    check(n == strlen(full) && n + 200u < 2048u && strstr(full, "(unknown)\r\n") == NULL, "all named bits fit in one reply");

    /* All 32 bits in each word: more than the firmware can make. */
    REGS.byName.INTERLOCKS = REGS.byName.WARNINGS = 0xFFFFFFFFu;
    REGS.byName.FIRST_INTERLOCK = REGS.byName.SECOND_INTERLOCK = 0xFFFFFFFFu;
    n = interlock_text_write(full, sizeof(full));
    printf("      all 32 bits everywhere: %zu characters\n", n);

    /* Each buffer size: a clean cut, no write after the end (also with ASan). */
    int ok = 1;
    for (size_t max = 1; max <= n + 2u; max++)
    {
        memset(cut, 0x55, sizeof(cut));
        const size_t c = interlock_text_write(cut, max);
        const size_t want = (n < max) ? n : (max - 1u);
        ok &= (c == want) && (cut[c] == '\0') && (memcmp(cut, full, c) == 0) && (cut[max] == 0x55);
        char *heap = malloc(max);                       /* ASan finds a write after the end */
        (void)interlock_text_write(heap, max);
        free(heap);
    }
    check(ok, "each buffer size from 1: the text is cut, nothing is written after the end");
    check(interlock_text_write(cut, 0) == 0 && interlock_text_write(NULL, 10) == 0, "size 0 and NULL");

    printf("%d checks failed\n", fails);
    return fails != 0;
}
