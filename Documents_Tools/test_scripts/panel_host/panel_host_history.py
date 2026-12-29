#!/usr/bin/env python3
"""panel_host_history.py HARNESS [PORT] : the history page (key H) on the PC harness, with the real event_history.c.
HARNESS is the output of panel_host.sh. The board is not necessary."""
import subprocess, sys, time
from pathlib import Path
HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent))
import panel_test as t
from panel_test import check, connect
class A: ip = "127.0.0.1"; port = int(sys.argv[2]) if len(sys.argv) > 2 else 2131
h = subprocess.Popen([sys.argv[1], str(A.port)], stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True)
def fw(*lines):
    for l in lines: h.stdin.write(l + "\n"); h.stdin.flush(); h.stdout.readline()
UP, DOWN, ESC = b"\x1b[A", b"\x1b[B", b"\x1b"
rows = lambda p: ["".join(p.grid[k][3:78]).rstrip() for k in range(3, 19) if "".join(p.grid[k][3:9]).strip()]
numbers = lambda p: [int(r[:5]) for r in rows(p)]
try:
    time.sleep(0.5)
    p = connect(A)
    check("H history" in p.text(), "the key line shows the key H")
    p.key(b"h"); r = rows(p)
    check("HISTORY" in p.text() and len(r) == 1 and "START" in r[0] and "version" in r[0], "after a start: one event, %s" % r[0])
    fw("clock 0", "alarm 1 4", "clock 1", "alarm 1 1000", "alarm 2 2"); p.read(1.5); r = rows(p)
    print(p.text())
    check(numbers(p) == [4, 3, 2, 1], "new events show with no key: %s" % numbers(p))
    check("up " in r[2] and "Z" in r[0], "an event with no clock shows the time since the start")
    check("33" in p.look[3 + 0][30] and "31" in p.look[3 + 1][30], "WARNING is yellow, INTERLOCK is red (%s, %s)" % (p.look[3][30], p.look[4][30]))
    check(all(x[5] == "*" for x in r[:3]), "the new events have the mark *")
    fw(*["alarm 2 %x" % (1 << (i % 16)) for i in range(2, 16)], *["alarm 1 %x" % (1 << i) for i in range(0, 20) if i not in (2, 12)])
    p.read(1.5); a = numbers(p)
    check(len(a) == 16 and a == list(range(a[0], a[0] - 16, -1)), "a full page: 16 events, %d to %d" % (a[0], a[-1]))
    p.key(DOWN, 1.2); b = numbers(p)
    check(b[0] == a[-1] - 1, "Down shows the older events: %d to %d" % (b[0], b[-1]))
    for _ in range(5): p.key(DOWN, 0.6)
    c = numbers(p); check(c[-1] == 1, "the last page ends at event 1")
    for _ in range(6): p.key(UP, 0.6)
    check(numbers(p) == a, "Up goes back to the newest events")
    p.key(ESC, 0.8); check("H history" in p.text() and "HISTORY" not in p.text(), "Esc goes back to the main page")
    p.key(b"i", 0.8); p.key(b"H", 1.0); check(numbers(p) == a, "H opens the page from another page")
    fw("flash 0", "alarm 2 0"); fw("alarm 1 80000000"); p.read(1.5)
    check("FLASH FAULT" in p.text() and numbers(p)[0] >= a[0], "a flash fault shows on the page, the events stay")
    check(not p.unknown and not p.closed, "no unknown bytes, nothing outside the screen: %s" % p.unknown[:3])
finally:
    h.kill()
print("RESULT:", "FAIL" if t.bad else "PASS")
sys.exit(1 if t.bad else 0)
