#!/usr/bin/env python3
"""compare.py BEFORE.log AFTER.log : before -> after table of the losscheck/segcount runs.
For each K (requests in one write) it prints the reply segments, the rate, the reply
errors and the loss check result of the two logs."""
import re, sys

def parse(path):
    runs = {}; cur = None
    for line in open(path):
        m = re.search(r"summary K=(\d+): reply segments for each write min (\d+), max (\d+); "
                      r"rate min (\d+), max (\d+) reads/s; reply errors (\d+)", line)
        if m:
            cur = int(m.group(1))
            runs[cur] = {"segs": f"{m.group(2)}-{m.group(3)}" if m.group(2) != m.group(3) else m.group(2),
                         "rate": f"{m.group(4)}-{m.group(5)}", "err": m.group(6), "loss": "?"}
        m = re.search(r"LOSSCHECK (PASS|FAIL)", line)
        if m and cur is not None: runs[cur]["loss"] = m.group(1); cur = None
    return runs

b, a = parse(sys.argv[1]), parse(sys.argv[2])
print("| K | reply segments | reads/s | reply errors | loss check |")
print("|---|---|---|---|---|")
for k in sorted(set(b) | set(a)):
    x = b.get(k, {}); y = a.get(k, {})
    f = lambda key: f"{x.get(key, '-')} → {y.get(key, '-')}"
    print(f"| {k} | {f('segs')} | {f('rate')} | {f('err')} | {f('loss')} |")
