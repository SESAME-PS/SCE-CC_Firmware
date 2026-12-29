# Mocks: command and panel page (C0)

All values are examples. The mocks assume the recommended options HI1 (a), HI4 (a), HI5 (a), HI7 (a), HI8 (a) and HI10 (a).

## Command `STATE:HISTORY [n]`

With no number: the newest events. `n`: the events from number n back to older ones. The reply is one part and fits in the reply buffer.

```
> STATE:HISTORY
History: 214 events, flash OK, newest first. * = after the last Reset
 214 * 2026-12-29 14:07:32  INTERLOCK  I_PS over-current       INTERLOCK  FAULT
 213 * 2026-12-29 14:07:32  INTERLOCK  V_PS over-voltage       ON         FAULT
 212 * 2026-12-29 14:02:10  WARNING    DC link low             ON         ON
 211   2026-12-29 13:58:41  RESET      operator                INTERLOCK  FAULT
 210   2026-12-29 13:58:02  INTERLOCK  Soft interlock          ON         ON
 209   up     0.412 s       WARNING    Params restored         OFF        NOT_READY
 208   up     0.401 s       START      version 0.2             OFF        NOT_READY
 207   up     0.401 s       WARNING    Crash at last run       OFF        NOT_READY
Older: STATE:HISTORY 206
```

The last two columns are the machine state and the PS state when the event came. `up` is the time since the start: the clock was not set (R4).

With a flash fault, the first line shows it, and the list has only the events in RAM:

```
History: 9 events, FLASH FAULT: the events are only in RAM. Newest first. * = after the last Reset
```

## Panel page, key H

80 columns, rows 1 to 20 as the other pages. 16 events for each page.

```
+- HISTORY --------------------------------------------------------------------+
|                                                                              |
|   No.   Time (UTC)            Event                             Machine      |
|   214 * 2026-12-29 14:07:32   INTERLOCK  I_PS over-current      INTERLOCK    |
|   213 * 2026-12-29 14:07:32   INTERLOCK  V_PS over-voltage      ON           |
|   212 * 2026-12-29 14:02:10   WARNING    DC link low            ON           |
|   211   2026-12-29 13:58:41   RESET      operator               INTERLOCK    |
|   210   2026-12-29 13:58:02   INTERLOCK  Soft interlock         ON           |
|   209   up      0.412 s       WARNING    Params restored        OFF          |
|   208   up      0.401 s       START      version 0.2            OFF          |
|   207   up      0.401 s       WARNING    Crash at last run      OFF          |
|                                                                              |
|   * = after the last Reset             events 214 to 199 of 214, flash OK    |
+------------------------------------------------------------------------------+
 Up newer   Down older   Esc back   Q leave
```

INTERLOCK is red, WARNING is yellow, and the other events have the normal colour.
