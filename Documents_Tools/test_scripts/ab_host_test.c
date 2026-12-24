/*
 * ab_host_test.c
 *
 * Host test of ab_record.c (the two-copy QSPI records) with a simulated flash.
 * No board is necessary. Run it with ab_host_test.sh. Spec: parameter_set_names.
 *
 * The simulated flash can cut the power after each step of an erase or a
 * program (16 bytes for each step). For each cut point the test starts the
 * records again, as a boot does, and checks what the firmware can read.
 *
 * With AB_BEFORE defined, only the layout test runs. It uses the functions of
 * the earlier ab_record.c, so it shows the fault before the change.
 */

#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#include "ab_record.h"
#include "mx25l.h"

#define A       0x0000u
#define B       0x1000u
#define STEP    16u
#define OLD_LEN 500u            /* the parameters of master: 125 words */
#define NEW_LEN 508u            /* two parameters more */
#define LAYOUT(len) ((1u << 16) | (len))

/* ------------------------------ simulated flash -------------------------- */

static uint8_t  m_flash[2u * MX25L_SECTOR_SIZE];
static long     m_steps_left = -1;      /* steps until the cut; -1 = no cut */
static bool     m_dead;                 /* the power is off */
static uint32_t m_now = 1000u;          /* the simulated UTC time */

uint32_t rtc_time_now_s(void) { return m_now; }

/* Use one step. False: the power is off now. */
static bool step(void)
{
    if (m_steps_left == 0)
    {
        m_dead = true;
    }
    if (m_dead)
    {
        return false;
    }
    if (m_steps_left > 0)
    {
        m_steps_left--;
    }
    return true;
}

mx25l_result_t mx25l_read(uint32_t addr, void *dst, uint32_t len)
{
    if (m_dead)
    {
        return MX25L_ERR_TIMEOUT;
    }
    memcpy(dst, &m_flash[addr], len);
    return MX25L_OK;
}

mx25l_result_t mx25l_erase_sector(uint32_t addr)
{
    for (uint32_t i = 0u; i < MX25L_SECTOR_SIZE; i += STEP * 16u)
    {
        if (!step())
        {
            return MX25L_ERR_TIMEOUT;
        }
        memset(&m_flash[addr + i], 0xFF, STEP * 16u);
    }
    return MX25L_OK;
}

mx25l_result_t mx25l_program(uint32_t addr, const void *src, uint32_t len)
{
    const uint8_t *p = (const uint8_t *)src;
    for (uint32_t i = 0u; i < len; i++)
    {
        if (((i % STEP) == 0u) && !step())
        {
            return MX25L_ERR_TIMEOUT;
        }
        m_flash[addr + i] &= p[i];      /* a program only clears bits */
    }
    return MX25L_OK;
}

static void power_on(void) { m_dead = false; m_steps_left = -1; }

/* ------------------------------ helpers ---------------------------------- */

static unsigned m_failed;
static void check(bool ok, const char *what)
{
    printf("%s  %s\n", ok ? "PASS" : "FAIL", what);
    m_failed += ok ? 0u : 1u;
}

/* A payload in which each byte depends on `seed`. */
static const uint8_t *payload(uint8_t seed)
{
    static uint8_t p[NEW_LEN];
    for (uint32_t i = 0u; i < sizeof(p); i++)
    {
        p[i] = (uint8_t)(seed + i * 13u);
    }
    return p;
}

static ab_pair_t pair_of(uint32_t len)
{
    ab_pair_t p = { .addr = { A, B }, .kind = 2u, .layout_id = LAYOUT(len) };
#ifndef AB_BEFORE
    p.layout_grows = true;
#endif
    return p;
}

/* True if the newest copy that `p` can read holds payload(seed). */
static bool holds(const ab_pair_t *p, uint8_t seed)
{
    static uint8_t buf[NEW_LEN];
    ab_scan_t s;
    return (ab_scan(p, &s) == AB_OK) && (s.newest != AB_NONE) &&
           (ab_read(p, &s, s.newest, buf, sizeof(buf)) == AB_OK) &&
           (memcmp(buf, payload(seed), s.length[s.newest]) == 0);
}

static void start(uint32_t len, unsigned saves)
{
    const ab_pair_t p = pair_of(len);
    memset(m_flash, 0xFF, sizeof(m_flash));
    power_on();
    // Save 1 goes to copy A, save 2 to B, save 3 to A.
    for (unsigned i = 1u; i <= saves; i++)
    {
        (void)ab_write(&p, payload((uint8_t)i), len);
    }
}

/* ------------------------------ tests ------------------------------------ */

/* The first save of a firmware with a longer layout, cut at each step. The
 * newest old set must stay readable until the new set is complete. */
static void test_layout(unsigned saves)
{
    const ab_pair_t old = pair_of(OLD_LEN), new = pair_of(NEW_LEN);
    unsigned cuts = 0u, lost = 0u;
    char text[128];

    for (long cut = 0; ; cut++)
    {
        start(OLD_LEN, saves);
        m_steps_left = cut;
        (void)ab_write(&new, payload(99u), NEW_LEN);
        const bool complete = !m_dead;
        power_on();
        if (complete)
        {
            break;
        }
        cuts++;
        // The new set, or the newest old set with either layout.
        if (!holds(&new, 99u) && !holds(&new, (uint8_t)saves) && !holds(&old, (uint8_t)saves))
        {
            lost++;
        }
    }
    snprintf(text, sizeof(text), "layout change after %u saves: newest set lost at %u of %u cut points", saves, lost, cuts);
    check(lost == 0u, text);
}

#ifndef AB_BEFORE
static const char *tag_now(const ab_pair_t *p)
{
    static char t[AB_TAG_BYTES];
    ab_scan_t s;
    t[0] = '\0';
    if ((ab_scan(p, &s) != AB_OK) || (s.newest == AB_NONE) || (ab_read_tag(p, &s, s.newest, t) != AB_OK))
    {
        return "?";
    }
    return t;
}

/* A shorter set of an earlier firmware loads: the rest of the buffer stays. */
static void test_grow(void)
{
    const ab_pair_t new = pair_of(NEW_LEN);
    uint8_t buf[NEW_LEN];
    ab_scan_t s;

    start(OLD_LEN, 1u);
    memset(buf, 0xAA, sizeof(buf));     /* the defaults */
    bool ok = (ab_scan(&new, &s) == AB_OK) && (s.newest == 0) && (ab_read(&new, &s, 0, buf, sizeof(buf)) == AB_OK);
    ok = ok && (memcmp(buf, payload(1u), OLD_LEN) == 0);
    for (uint32_t i = OLD_LEN; i < NEW_LEN; i++)
    {
        ok = ok && (buf[i] == 0xAAu);
    }
    check(ok, "a shorter set loads; the new parameters keep the defaults");

    // Not accepted: a longer set, another version, a pair with a fixed layout.
    const ab_pair_t old = pair_of(OLD_LEN);
    (void)ab_write(&new, payload(2u), NEW_LEN);
    ok = (ab_scan(&old, &s) == AB_OK) && (s.state[1] == AB_COPY_FOREIGN) && (s.newest == 0);
    check(ok, "a longer set is not ours");
    ab_pair_t v2 = new;
    v2.layout_id += 1u << 16;
    check((ab_scan(&v2, &s) == AB_OK) && (s.newest == AB_NONE), "another layout version is not ours");
    ab_pair_t fixed = new;
    fixed.layout_grows = false;
    start(OLD_LEN, 1u);
    check((ab_scan(&fixed, &s) == AB_OK) && (s.newest == AB_NONE), "a fixed layout does not take a shorter record");
}

static void test_tag(void)
{
    const ab_pair_t p = pair_of(OLD_LEN);
    uint8_t buf[NEW_LEN];
    ab_scan_t s;
    const char *full = "1234567890123456789012345678901";   /* 31 characters */

    // A set of the earlier firmware has no name.
    start(OLD_LEN, 2u);
    check(strcmp(tag_now(&p), "") == 0, "an old set has no name");

    // An unnamed write leaves the sector as the earlier firmware writes it.
    check((m_flash[A + 0xFC0u] == 0xFFu) && (m_flash[B + 0xFC0u] == 0xFFu), "no name: the name block stays erased");

    check(ab_write_tag(&p, payload(3u), OLD_LEN, full) == AB_OK, "save with a name of 31 characters");
    check((strcmp(tag_now(&p), full) == 0) && holds(&p, 3u), "name and values read back");
    check(ab_write_tag(&p, payload(3u), OLD_LEN, full) == AB_UNCHANGED, "same values and name: nothing written");
    check(ab_write_tag(&p, payload(3u), OLD_LEN, "12345678901234567890123456789012") == AB_ERR_ARG, "32 characters: refused");
    check((strcmp(tag_now(&p), full) == 0) && holds(&p, 3u), "the set did not change");

    // Rename: the values and the write time stay.
    m_now = 5000u;
    check(ab_retag(&p, buf, sizeof(buf), "Low ripple") == AB_OK, "rename");
    (void)ab_scan(&p, &s);
    check((strcmp(tag_now(&p), "Low ripple") == 0) && holds(&p, 3u), "new name, same values");
    check(s.write_time[s.newest] == 1000u, "a rename keeps the save time");
    check(ab_retag(&p, buf, sizeof(buf), "Low ripple") == AB_UNCHANGED, "same name again: nothing written");
    check((ab_retag(&p, buf, sizeof(buf), "") == AB_OK) && (strcmp(tag_now(&p), "") == 0) && holds(&p, 3u), "an empty name removes the name");
    m_now = 1000u;

    // Rename of a shorter set: its length and layout stay.
    const ab_pair_t new = pair_of(NEW_LEN);
    start(OLD_LEN, 1u);
    check((ab_retag(&new, buf, sizeof(buf), "X") == AB_OK) && holds(&p, 1u) && (strcmp(tag_now(&p), "X") == 0),
          "rename of a shorter set: the earlier firmware still reads it");

    // An empty pair has nothing to rename.
    start(OLD_LEN, 0u);
    check(ab_retag(&p, buf, sizeof(buf), "X") == AB_ERR_ARG, "rename of an empty set: refused");

    // A damaged name block: the values stay valid, the name reads as empty.
    start(OLD_LEN, 0u);
    (void)ab_write_tag(&p, payload(1u), OLD_LEN, "Good");
    m_flash[A + 0xFC0u + 6u] = 0u;
    check(holds(&p, 1u) && (strcmp(tag_now(&p), "") == 0), "damaged name block: values valid, no name");
}

/* A save (or a rename) with a new name, cut at each step: the old set with the
 * old name, or the new set with the new name, never a mix. */
static void test_cut(bool rename, unsigned saves)
{
    const ab_pair_t p = pair_of(OLD_LEN);
    const uint8_t old_seed = (uint8_t)saves, new_seed = rename ? old_seed : 99u;
    unsigned cuts = 0u, bad = 0u, old_ok = 0u;
    uint8_t buf[NEW_LEN];
    char text[128];

    for (long cut = 0; ; cut++)
    {
        start(OLD_LEN, saves - 1u);
        (void)ab_write_tag(&p, payload(old_seed), OLD_LEN, "Old name");
        m_steps_left = cut;
        (void)(rename ? ab_retag(&p, buf, sizeof(buf), "New name") : ab_write_tag(&p, payload(new_seed), OLD_LEN, "New name"));
        const bool complete = !m_dead;
        power_on();
        const bool is_old = holds(&p, old_seed) && (strcmp(tag_now(&p), "Old name") == 0);
        const bool is_new = holds(&p, new_seed) && (strcmp(tag_now(&p), "New name") == 0);
        if (complete)
        {
            bad += is_new ? 0u : 1u;
            break;
        }
        cuts++;
        old_ok += is_old ? 1u : 0u;
        bad += (is_old || is_new) ? 0u : 1u;
    }
    snprintf(text, sizeof(text), "%s after %u saves: %u cut points, %u old set with old name, %u mixed or lost",
             rename ? "rename" : "save with a name", saves, cuts, old_ok, bad);
    check(bad == 0u, text);
}
#endif

int main(void)
{
    for (unsigned saves = 1u; saves <= 3u; saves++)
    {
        test_layout(saves);
    }
#ifndef AB_BEFORE
    test_grow();
    test_tag();
    for (unsigned saves = 1u; saves <= 3u; saves++)
    {
        test_cut(false, saves);
        test_cut(true, saves);
    }
#endif
    printf("%u checks failed\n", m_failed);
    return (m_failed == 0u) ? 0 : 1;
}
