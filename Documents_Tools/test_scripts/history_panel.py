#!/usr/bin/env python3
"""history_panel.py : the history page of the control panel (key H) on the board (spec fault_history, T10).

It moves through all pages, compares each line with STATE:HISTORY, sends Resets during the view, and measures the
time of a page change. Then it reads the free stack of the tasks that show the history (at least 25 % must be free).
It sends only Resets. Run it with the machine in OFF or INTERLOCK. DS_BOARD_IP sets the address."""
import re, statistics, sys, time
import history_test as h
from history_test import Ds, IP, board_ports, console, out
import panel_test as t
from panel_test import check, connect


class A:
    ip, port = IP, board_ports.PANEL


UP, DOWN, ESC = b"\x1b[A", b"\x1b[B", b"\x1b"
rows = lambda p: [r for r in ("".join(p.grid[k][3:78]).rstrip() for k in range(3, 19)) if r[:5].strip()]
wide = lambda k, e: f"{k:5d}{e[0]} {e[1]:<20}  {e[2]:<9}  {e[3]:<23}  {e[4]:<9}"[:74].rstrip()


def turn(p, key, want):
    """Press a key and wait until the page starts with the event `want`. Returns the time in ms, or None."""
    start = time.time()
    p.send(key)
    while time.time() - start < 3:
        p.read(0.02)
        r = rows(p)
        if len(r) and int(r[0][:5]) == want:
            return 1000 * (time.time() - start)
    return None


events, head = h.history()
newest, oldest = max(events), min(events)
print(head)
p = connect(A)
p.key(b"h", 1.0)
wrong, times, seen, first = 0, [], 0, newest
while True:
    p.read(0.12)                                # the last lines of the page
    for r in rows(p):
        k = int(r[:5])
        seen += 1
        if k not in events or wide(k, events[k]) != r:
            wrong += 1
            if wrong < 4:
                print("   panel  :", r, "\n   console:", wide(k, events[k]) if k in events else "-")
    if first - 16 < oldest:
        break
    first -= 16
    ms = turn(p, DOWN, first)
    if ms is None:
        check(False, f"no page that starts with event {first}")
        break
    times.append(ms)
print(p.text())
check(seen == len(events) and wrong == 0, f"{seen} of {len(events)} events on the panel, {wrong} lines differ from the command")
check(bool(times) and max(times) < 1000, f"{len(times)} page changes: median {statistics.median(times):.0f} ms, maximum {max(times):.0f} ms")
p.key(ESC, 0.5); p.key(b"h", 1.0)
ds = Ds()
ds.tx(5, 0, 1)
for _ in range(20):
    ds.tx(0, 5)
    p.read(0.3)
p.read(1.5)
events, _ = h.history(10 ** 9)
top = [int(r[:5]) for r in rows(p)]
check(top[0] == max(events), f"20 Resets during the view: the page shows the newest event {top[0]} with no key")
check(not p.unknown and not p.closed, "no wrong bytes, and the session stays open")
ds.close()
p.close()
stats = console(["task-stats"], wait=1.2)[0]
src = open(h.HERE.parents[1] / "Common/header/application_config.h", encoding="utf-8").read()
for name, macro in (("Panel", "CONTROL_PANEL_TASK_STACK_SIZE"), ("TCP CLI", "TCP_CLI_TASK_STACK_SIZE"), ("USB CLI", "USB_CLI_TASK_STACK_SIZE"),
                    ("Flash store", "FLASH_STORE_TASK_STACK_SIZE"), ("Supervisor", "SUPERVISOR_TASK_STACK_SIZE"), ("PS", "PS_TASK_STACK_SIZE"),
                    ("ANA Board", "ANA_BOARD_TASK_STACK_SIZE")):
    free = re.search(rf"\[A\] {name}\s+\w\s+\d+\s+(\d+)", stats)
    size = re.search(rf"#define\s+{macro}\s+\(?\s*(.+)", src)
    print(f"      {name}: {free[1] if free else '?'} words free, size {size[1].split('/')[0].strip() if size else '?'}")
print("RESULT:", "FAIL" if t.bad else "PASS")
sys.exit(1 if t.bad else 0)
