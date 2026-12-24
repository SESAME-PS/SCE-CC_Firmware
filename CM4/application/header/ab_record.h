/*
 * ab_record.h
 *
 * One record kept as two copies (A, B) in two 4 KB QSPI sectors, so a power
 * cut during a write never loses the previous good copy. Spec sections 3.4-3.5.
 *
 * Sector layout:
 *   0x000  header   (ab_header_t, ab_record.c)
 *   0x020  payload
 *   0xFC0  tag      optional short text with its own CRC (the set name)
 *   0xFF0  commit   written last; holds the CRC of header + payload
 *
 * The tag has a fixed place, apart from the payload. Firmware that does not
 * know it reads the payload as before, so a rollback keeps the records (spec
 * parameter_set_names, SN1). The commit follows the tag, so one write gives
 * the payload and its tag together. No tag: the area stays erased.
 *
 * A write erases and rewrites the copy that is not the newest valid one; a
 * read takes the valid copy with the higher sequence number. The payload's
 * meaning is the caller's. Not thread-safe (single user, like mx25l.c).
 */

#ifndef AB_RECORD_H_
#define AB_RECORD_H_

#include <stdbool.h>
#include <stdint.h>

#define AB_MAX_PAYLOAD  (0xFC0u - 0x20u)    /* tag offset minus header size */
#define AB_TAG_BYTES    32u                 /* tag text with its end byte */
#define AB_NONE         (-1)                /* no copy */

/* Where a record lives and what it must be. */
typedef struct
{
    uint32_t addr[2];       /* sector address of copy A, copy B */
    uint16_t kind;          /* record type, the caller's numbering */
    uint32_t layout_id;     /* payload layout version */
    uint32_t index;         /* slot of that kind, e.g. the set number */
    bool     layout_grows;  /* layout_id is (version << 16) | payload bytes, and new
                             * fields go only at the end: a shorter record of the
                             * same version is ours too (spec parameter_set_names, SN6) */
} ab_pair_t;

/* What one copy holds. */
typedef enum
{
    AB_COPY_EMPTY = 0,      /* header and commit erased: nothing written */
    AB_COPY_VALID,          /* complete, CRC good, ours */
    AB_COPY_FOREIGN,        /* complete, but other kind/layout/index: treated as empty */
    AB_COPY_TORN            /* written but not a valid record (cut, decayed) */
} ab_copy_state_t;

/* Both copies, as ab_scan() found them. */
typedef struct
{
    ab_copy_state_t state[2];       /* per copy */
    uint32_t        sequence[2];    /* per copy, VALID only: higher = newer */
    uint32_t        length[2];      /* per copy, VALID only: payload bytes */
    uint32_t        layout_id[2];   /* per copy, VALID only: differs from the pair's for a shorter record */
    uint32_t        write_time[2];  /* per copy, VALID only: UTC time of the write (UNIX s), 0 = not known */
    int32_t         newest;         /* newest VALID copy (0/1), or AB_NONE */
} ab_scan_t;

typedef enum
{
    AB_OK = 0,
    AB_UNCHANGED,           /* write skipped: both copies valid, newest already holds the payload */
    AB_ERR_FLASH,           /* the QSPI driver failed */
    AB_ERR_VERIFY,          /* read-back differs from what was erased or written */
    AB_ERR_ARG              /* payload too long, or not a VALID copy */
} ab_result_t;

/* Classify both copies (reads headers, commits and payload CRCs). */
ab_result_t ab_scan(const ab_pair_t *pair, ab_scan_t *scan);

/* The other copy: 0 <-> 1. */
static inline int32_t ab_other(int32_t copy) { return 1 - copy; }

/* Read the payload of a VALID copy into `dst` (at most `max` bytes). A shorter
 * record (layout_grows) leaves the rest of `dst` as it is. */
ab_result_t ab_read(const ab_pair_t *pair, const ab_scan_t *scan, int32_t copy, void *dst, uint32_t max);

/* Read the tag of a VALID copy into `tag`; "" if it has none or it is damaged. */
ab_result_t ab_read_tag(const ab_pair_t *pair, const ab_scan_t *scan, int32_t copy, char tag[AB_TAG_BYTES]);

/* Write `payload` as the new newest copy, verifying every step. On any error
 * the previous newest copy is untouched. The new copy has no tag. */
ab_result_t ab_write(const ab_pair_t *pair, const void *payload, uint32_t length);

/* The same, with a tag of at most AB_TAG_BYTES - 1 characters ("" = none). */
ab_result_t ab_write_tag(const ab_pair_t *pair, const void *payload, uint32_t length, const char *tag);

/* Change only the tag: write the newest copy again with `tag`. The payload,
 * its layout and its write time stay. `buf` (`max` bytes) is work space for
 * the payload. AB_ERR_ARG: no valid copy, or the tag is too long. */
ab_result_t ab_retag(const ab_pair_t *pair, void *buf, uint32_t max, const char *tag);

#ifdef AB_SELFTEST
/* Exercises the pair at sectors `a` and `b`, destroying them. Returns (and
 * stores in ab_selftest_result) 0 on pass, else the failing step. */
uint32_t ab_selftest(uint32_t a, uint32_t b);
extern volatile uint32_t ab_selftest_result;
#endif

#endif /* AB_RECORD_H_ */
