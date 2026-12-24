/*
 * ab_record.c
 *
 * Two-copy power-safe records. Format and rules: ab_record.h; power-cut cases:
 * spec section 3.5.
 */

#include "ab_record.h"

#include <stddef.h>
#include <string.h>

#include "mx25l.h"
#include "rtc_time.h"

#define AB_MAGIC_HEADER     0x52454353u     /* "SCER" in memory order */
#define AB_MAGIC_COMMIT     0x54494D43u     /* "CMIT" in memory order */
#define AB_FORMAT           1u
#define AB_PAYLOAD_OFFSET   0x020u
#define AB_MAGIC_TAG        0x47415453u     /* "STAG" in memory order */
#define AB_TAG_OFFSET       0xFC0u
#define AB_COMMIT_OFFSET    0xFF0u

/* Start of a copy. */
typedef struct
{
    uint32_t magic;         /* AB_MAGIC_HEADER */
    uint16_t format;        /* AB_FORMAT: this header/commit layout */
    uint16_t kind;          /* ab_pair_t.kind */
    uint32_t layout_id;     /* ab_pair_t.layout_id */
    uint32_t sequence;      /* write counter of the pair; higher = newer */
    uint32_t length;        /* payload bytes */
    uint32_t index;         /* ab_pair_t.index */
    uint32_t write_time;    /* UTC time of the write, UNIX s; 0 = not known (earlier firmware, RTC not set) */
    uint32_t reserved;      /* 0; pads the header to 32 bytes */
} ab_header_t;

/* End of a copy, written last: the copy counts only once this is in place. */
typedef struct
{
    uint32_t magic;         /* AB_MAGIC_COMMIT */
    uint32_t sequence;      /* must equal the header's */
    uint32_t crc;           /* CRC-32 of header + payload */
    uint32_t crc_inv;       /* ~crc, so all-0 or all-1 bits never pass */
} ab_commit_t;

/* The tag area, written before the commit. */
typedef struct
{
    uint32_t magic;                 /* AB_MAGIC_TAG */
    char     text[AB_TAG_BYTES];    /* ends with a NUL; the rest is 0 */
    uint32_t crc;                   /* CRC-32 of magic + text */
    uint32_t crc_inv;               /* ~crc */
    uint32_t reserved;              /* 0; fills the space before the commit */
} ab_tag_t;

_Static_assert(sizeof(ab_tag_t) == AB_COMMIT_OFFSET - AB_TAG_OFFSET, "the tag must fill the space before the commit");
_Static_assert(AB_PAYLOAD_OFFSET + AB_MAX_PAYLOAD == AB_TAG_OFFSET, "the payload must end before the tag");
_Static_assert(sizeof(ab_header_t) == AB_PAYLOAD_OFFSET, "header must fill the space before the payload");
_Static_assert(sizeof(ab_commit_t) == MX25L_SECTOR_SIZE - AB_COMMIT_OFFSET, "commit must end the sector");
_Static_assert((AB_COMMIT_OFFSET % MX25L_PAGE_SIZE) + sizeof(ab_commit_t) <= MX25L_PAGE_SIZE, "commit must be one page program");

static uint8_t  m_chunk[MX25L_PAGE_SIZE];  /* scratch for streamed reads */
/* Work records of a write. They are static to keep them off the small stack of the
 * Flash store task. Only one task at a time uses this file (m_chunk has the same rule). */
static ab_tag_t    m_tag;                  /* the tag */
static char        m_old_tag[AB_TAG_BYTES]; /* the text in the newest copy */
static ab_scan_t   m_scan;                 /* the state of the pair before the write */
static ab_header_t m_head;                 /* the header of the new copy */
static ab_commit_t m_commit;               /* the commit record of the new copy */

/* ------------------------------------------------------------------------ */

/* CRC-32 (IEEE 802.3, reflected). Start at 0xFFFFFFFF, invert the result. */
static uint32_t crc_update(uint32_t crc, const uint8_t *p, uint32_t n)
{
    while (n--)
    {
        crc ^= *p++;
        for (uint32_t k = 0u; k < 8u; k++)
        {
            crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
        }
    }
    return crc;
}

static bool all_ff(const void *data, uint32_t n)
{
    const uint8_t *p = (const uint8_t *)data;
    for (uint32_t i = 0u; i < n; i++)
    {
        if (p[i] != 0xFFu)
        {
            return false;
        }
    }
    return true;
}

/* Compare flash with `data` (NULL = expect erased), a page at a time. */
static ab_result_t compare_flash(uint32_t addr, const void *data, uint32_t len)
{
    const uint8_t *expect = (const uint8_t *)data;

    for (uint32_t off = 0u; off < len; off += sizeof(m_chunk))
    {
        const uint32_t n = (len - off < sizeof(m_chunk)) ? len - off : sizeof(m_chunk);
        if (mx25l_read(addr + off, m_chunk, n) != MX25L_OK)
        {
            return AB_ERR_FLASH;
        }
        const bool same = (expect == NULL) ? all_ff(m_chunk, n) : (memcmp(m_chunk, &expect[off], n) == 0);
        if (!same)
        {
            return AB_ERR_VERIFY;
        }
    }
    return AB_OK;
}

/* True if a record with this layout and length belongs to the pair: the same
 * layout, or a shorter one of the same version if the pair permits it. */
static bool layout_ours(const ab_pair_t *pair, uint32_t layout_id, uint32_t length)
{
    if (layout_id == pair->layout_id)
    {
        return true;
    }
    return pair->layout_grows && ((layout_id >> 16) == (pair->layout_id >> 16)) &&
           ((layout_id & 0xFFFFu) == length) && (length < (pair->layout_id & 0xFFFFu));
}

/* Classify one copy. Integrity is checked before identity, so only an intact
 * record can be FOREIGN. */
static ab_result_t scan_copy(const ab_pair_t *pair, uint32_t addr, ab_copy_state_t *state,
                             uint32_t *sequence, uint32_t *length, uint32_t *layout_id, uint32_t *write_time)
{
    ab_header_t h;
    ab_commit_t c;

    if ((mx25l_read(addr, &h, sizeof(h)) != MX25L_OK) ||
        (mx25l_read(addr + AB_COMMIT_OFFSET, &c, sizeof(c)) != MX25L_OK))
    {
        return AB_ERR_FLASH;
    }

    // Nothing written (or erased and cut before any program).
    if (all_ff(&h, sizeof(h)) && all_ff(&c, sizeof(c)))
    {
        *state = AB_COPY_EMPTY;
        return AB_OK;
    }

    *state = AB_COPY_TORN;

    // Both ends present and consistent.
    if ((h.magic != AB_MAGIC_HEADER) || (h.format != AB_FORMAT) || (h.length > AB_MAX_PAYLOAD) ||
        (c.magic != AB_MAGIC_COMMIT) || (c.sequence != h.sequence) || (c.crc_inv != ~c.crc))
    {
        return AB_OK;
    }

    // CRC over header + payload.
    uint32_t crc = crc_update(0xFFFFFFFFu, (const uint8_t *)&h, sizeof(h));
    for (uint32_t off = 0u; off < h.length; off += sizeof(m_chunk))
    {
        const uint32_t n = (h.length - off < sizeof(m_chunk)) ? h.length - off : sizeof(m_chunk);
        if (mx25l_read(addr + AB_PAYLOAD_OFFSET + off, m_chunk, n) != MX25L_OK)
        {
            return AB_ERR_FLASH;
        }
        crc = crc_update(crc, m_chunk, n);
    }
    if (~crc != c.crc)
    {
        return AB_OK;
    }

    // Intact; ours only if kind, layout and index match.
    if ((h.kind != pair->kind) || !layout_ours(pair, h.layout_id, h.length) || (h.index != pair->index))
    {
        *state = AB_COPY_FOREIGN;
        return AB_OK;
    }

    *state    = AB_COPY_VALID;
    *sequence   = h.sequence;
    *length     = h.length;
    *layout_id  = h.layout_id;
    *write_time = h.write_time;
    return AB_OK;
}

ab_result_t ab_scan(const ab_pair_t *pair, ab_scan_t *scan)
{
    memset(scan, 0, sizeof(*scan));
    scan->newest = AB_NONE;

    for (int32_t i = 0; i < 2; i++)
    {
        const ab_result_t r = scan_copy(pair, pair->addr[i], &scan->state[i], &scan->sequence[i], &scan->length[i],
                                        &scan->layout_id[i], &scan->write_time[i]);
        if (r != AB_OK)
        {
            return r;
        }
    }

    // Newest valid copy; a tie (never written) goes to copy A.
    for (int32_t i = 0; i < 2; i++)
    {
        if ((scan->state[i] == AB_COPY_VALID) &&
            ((scan->newest == AB_NONE) || (scan->sequence[i] > scan->sequence[scan->newest])))
        {
            scan->newest = i;
        }
    }
    return AB_OK;
}

ab_result_t ab_read(const ab_pair_t *pair, const ab_scan_t *scan, int32_t copy, void *dst, uint32_t max)
{
    if ((copy != 0 && copy != 1) || (scan->state[copy] != AB_COPY_VALID) || (scan->length[copy] > max))
    {
        return AB_ERR_ARG;
    }
    return (mx25l_read(pair->addr[copy] + AB_PAYLOAD_OFFSET, dst, scan->length[copy]) == MX25L_OK)
         ? AB_OK : AB_ERR_FLASH;
}

static uint32_t tag_crc(void)
{
    return ~crc_update(0xFFFFFFFFu, (const uint8_t *)&m_tag, offsetof(ab_tag_t, crc));
}

ab_result_t ab_read_tag(const ab_pair_t *pair, const ab_scan_t *scan, int32_t copy, char tag[AB_TAG_BYTES])
{
    tag[0] = '\0';
    if ((copy != 0 && copy != 1) || (scan->state[copy] != AB_COPY_VALID))
    {
        return AB_ERR_ARG;
    }
    if (mx25l_read(pair->addr[copy] + AB_TAG_OFFSET, &m_tag, sizeof(m_tag)) != MX25L_OK)
    {
        return AB_ERR_FLASH;
    }
    // Erased (no tag, or written by firmware without tags) or damaged: "".
    if ((m_tag.magic == AB_MAGIC_TAG) && (m_tag.crc_inv == ~m_tag.crc) && (m_tag.crc == tag_crc()))
    {
        memcpy(tag, m_tag.text, AB_TAG_BYTES);
        tag[AB_TAG_BYTES - 1u] = '\0';
    }
    return AB_OK;
}

/* Write a new newest copy. `scan` is the present state of the pair. */
static ab_result_t write_copy(const ab_pair_t *pair, const ab_scan_t *scan, const void *payload, uint32_t length,
                              uint32_t layout_id, uint32_t write_time, const char *tag)
{
    const int32_t newest = scan->newest;
    ab_result_t r;
    m_old_tag[0] = '\0';

    if ((newest != AB_NONE) && ((r = ab_read_tag(pair, scan, newest, m_old_tag)) != AB_OK))
    {
        return r;
    }

    // Skip only if the newest copy already holds the payload and the tag, and the other
    // copy is a valid fallback; a damaged pair is always rewritten.
    if ((newest != AB_NONE) && (scan->state[ab_other(newest)] == AB_COPY_VALID) &&
        (scan->length[newest] == length) && (scan->layout_id[newest] == layout_id) && (strcmp(m_old_tag, tag) == 0) &&
        (compare_flash(pair->addr[newest] + AB_PAYLOAD_OFFSET, payload, length) == AB_OK))
    {
        return AB_UNCHANGED;
    }

    // Write the copy that is not the newest valid one.
    const int32_t  target = (newest == AB_NONE) ? 0 : ab_other(newest);
    const uint32_t addr   = pair->addr[target];

    memset(&m_head, 0, sizeof(m_head));
    m_head.magic     = AB_MAGIC_HEADER;
    m_head.format    = AB_FORMAT;
    m_head.kind      = pair->kind;
    m_head.layout_id = layout_id;
    m_head.sequence  = (newest == AB_NONE) ? 1u : scan->sequence[newest] + 1u;
    m_head.length    = length;
    m_head.index     = pair->index;
    // The write time (spec rtc_timestamps): the CRC covers it. Old copies have
    // 0 here (the field was reserved), so they read as "not known".
    m_head.write_time = write_time;

    m_commit.magic    = AB_MAGIC_COMMIT;
    m_commit.sequence = m_head.sequence;
    m_commit.crc      = ~crc_update(crc_update(0xFFFFFFFFu, (const uint8_t *)&m_head, sizeof(m_head)), (const uint8_t *)payload, length);
    m_commit.crc_inv  = ~m_commit.crc;

    // 1. Erase and verify: a sector cut mid-erase may be only partly erased.
    if (mx25l_erase_sector(addr) != MX25L_OK)
    {
        return AB_ERR_FLASH;
    }
    if ((r = compare_flash(addr, NULL, MX25L_SECTOR_SIZE)) != AB_OK)
    {
        return r;
    }

    // 2. Header and payload, verified.
    if ((mx25l_program(addr, &m_head, sizeof(m_head)) != MX25L_OK) ||
        (mx25l_program(addr + AB_PAYLOAD_OFFSET, payload, length) != MX25L_OK))
    {
        return AB_ERR_FLASH;
    }
    if (((r = compare_flash(addr, &m_head, sizeof(m_head))) != AB_OK) ||
        ((r = compare_flash(addr + AB_PAYLOAD_OFFSET, payload, length)) != AB_OK))
    {
        return r;
    }

    // 3. The tag, if there is one, verified.
    if (tag[0] != '\0')
    {
        memset(&m_tag, 0, sizeof(m_tag));
        m_tag.magic = AB_MAGIC_TAG;
        strncpy(m_tag.text, tag, AB_TAG_BYTES - 1u);
        m_tag.crc     = tag_crc();
        m_tag.crc_inv = ~m_tag.crc;
        if (mx25l_program(addr + AB_TAG_OFFSET, &m_tag, sizeof(m_tag)) != MX25L_OK)
        {
            return AB_ERR_FLASH;
        }
        if ((r = compare_flash(addr + AB_TAG_OFFSET, &m_tag, sizeof(m_tag))) != AB_OK)
        {
            return r;
        }
    }

    // 4. Commit last; until then this copy is TORN and the other one is used.
    if (mx25l_program(addr + AB_COMMIT_OFFSET, &m_commit, sizeof(m_commit)) != MX25L_OK)
    {
        return AB_ERR_FLASH;
    }
    return compare_flash(addr + AB_COMMIT_OFFSET, &m_commit, sizeof(m_commit));
}

ab_result_t ab_write_tag(const ab_pair_t *pair, const void *payload, uint32_t length, const char *tag)
{
    if ((length > AB_MAX_PAYLOAD) || (strlen(tag) >= AB_TAG_BYTES))
    {
        return AB_ERR_ARG;
    }
    const ab_result_t r = ab_scan(pair, &m_scan);
    return (r != AB_OK) ? r : write_copy(pair, &m_scan, payload, length, pair->layout_id, rtc_time_now_s(), tag);
}

ab_result_t ab_write(const ab_pair_t *pair, const void *payload, uint32_t length)
{
    return ab_write_tag(pair, payload, length, "");
}

ab_result_t ab_retag(const ab_pair_t *pair, void *buf, uint32_t max, const char *tag)
{
    ab_result_t r;

    if (strlen(tag) >= AB_TAG_BYTES)
    {
        return AB_ERR_ARG;
    }
    if ((r = ab_scan(pair, &m_scan)) != AB_OK)
    {
        return r;
    }
    // No valid copy: ab_read() refuses AB_NONE with AB_ERR_ARG.
    const int32_t n = m_scan.newest;
    if ((r = ab_read(pair, &m_scan, n, buf, max)) != AB_OK)
    {
        return r;
    }
    return write_copy(pair, &m_scan, buf, m_scan.length[n], m_scan.layout_id[n], m_scan.write_time[n], tag);
}

/* ------------------------------------------------------------------------ */

#ifdef AB_SELFTEST
volatile uint32_t ab_selftest_result = 0xFFFFFFFFu;

static uint8_t m_test[700];
static uint8_t m_back[700];

/* Pattern without zero bytes, so clearing any byte is detectable. */
static const uint8_t *pattern(uint8_t seed, uint32_t len)
{
    for (uint32_t i = 0u; i < len; i++)
    {
        m_test[i] = (uint8_t)((seed + i * 13u) | 1u);
    }
    return m_test;
}

/* Scan, then check copy states, the newest copy and that its payload matches
 * pattern(seed, len). */
static bool expect(const ab_pair_t *p, ab_copy_state_t a, ab_copy_state_t b, int32_t newest,
                   uint8_t seed, uint32_t len)
{
    ab_scan_t s;
    if ((ab_scan(p, &s) != AB_OK) || (s.state[0] != a) || (s.state[1] != b) || (s.newest != newest))
    {
        return false;
    }
    if (newest == AB_NONE)
    {
        return true;
    }
    return (s.length[newest] == len) && (ab_read(p, &s, newest, m_back, sizeof(m_back)) == AB_OK) &&
           (memcmp(m_back, pattern(seed, len), len) == 0);
}

static uint32_t selftest(uint32_t a, uint32_t b)
{
    const ab_pair_t p       = { { a, b }, 0x7E57u, 1u, 0u };
    const ab_pair_t foreign = { { a, b }, 0x7E57u, 2u, 0u };   /* same slot, other layout */
    const uint8_t   zeros[4] = { 0u, 0u, 0u, 0u };

    if ((mx25l_erase_sector(a) != MX25L_OK) || (mx25l_erase_sector(b) != MX25L_OK))                 return 1u;
    if (!expect(&p, AB_COPY_EMPTY, AB_COPY_EMPTY, AB_NONE, 0u, 0u))                                 return 2u;

    // First write lands in A; second in B; the same payload again is skipped.
    if (ab_write(&p, pattern(1u, 600u), 600u) != AB_OK)                                             return 3u;
    if (!expect(&p, AB_COPY_VALID, AB_COPY_EMPTY, 0, 1u, 600u))                                     return 4u;
    if (ab_write(&p, pattern(2u, 500u), 500u) != AB_OK)                                             return 5u;
    if (!expect(&p, AB_COPY_VALID, AB_COPY_VALID, 1, 2u, 500u))                                     return 6u;
    if (ab_write(&p, pattern(2u, 500u), 500u) != AB_UNCHANGED)                                      return 7u;

    // Third write replaces the older copy (A), never the newest (B).
    if (ab_write(&p, pattern(3u, 700u), 700u) != AB_OK)                                             return 8u;
    if (!expect(&p, AB_COPY_VALID, AB_COPY_VALID, 0, 3u, 700u))                                     return 9u;

    // Torn commit on the newest (A): B takes over.
    if (mx25l_program(a + AB_COMMIT_OFFSET, zeros, sizeof(zeros)) != MX25L_OK)                       return 10u;
    if (!expect(&p, AB_COPY_TORN, AB_COPY_VALID, 1, 2u, 500u))                                      return 11u;

    // The next write repairs the torn copy, with a sequence above B's.
    if (ab_write(&p, pattern(4u, 700u), 700u) != AB_OK)                                             return 12u;
    if (!expect(&p, AB_COPY_VALID, AB_COPY_VALID, 0, 4u, 700u))                                     return 13u;

    // Torn payload on the newest (A): the CRC catches it, B takes over.
    if (mx25l_program(a + AB_PAYLOAD_OFFSET + 1u, zeros, 1u) != MX25L_OK)                            return 14u;
    if (!expect(&p, AB_COPY_TORN, AB_COPY_VALID, 1, 2u, 500u))                                      return 15u;

    // Another layout sees B as foreign and A as torn: nothing usable.
    if (!expect(&foreign, AB_COPY_TORN, AB_COPY_FOREIGN, AB_NONE, 0u, 0u))                          return 16u;
    if (ab_write(&foreign, pattern(5u, 300u), 300u) != AB_OK)                                       return 17u;
    if (!expect(&foreign, AB_COPY_VALID, AB_COPY_FOREIGN, 0, 5u, 300u))                             return 18u;
    if (!expect(&p, AB_COPY_FOREIGN, AB_COPY_VALID, 1, 2u, 500u))                                   return 19u;

    // Leave both sectors erased.
    if ((mx25l_erase_sector(a) != MX25L_OK) || (mx25l_erase_sector(b) != MX25L_OK))                 return 20u;
    return 0u;
}

uint32_t ab_selftest(uint32_t a, uint32_t b)
{
    return (ab_selftest_result = selftest(a, b));
}
#endif
