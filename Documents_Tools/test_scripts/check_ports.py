#!/usr/bin/env python3
"""check_ports.py [ROOT] : the port numbers in the headers, scripts and documents agree (no rig).

The firmware headers are the reference. The checks:
  1. headers    no two services have the same number, also not with TCP and UDP; the datastream ports are the
                same as the defaults of the library
  2. documents  Interfaces.txt, the port table of FEATURES.md and the port map of the datasheet have each
                service, with no other number; each "TCP 2009", "UDP port 2012" or "port 2025" in the text exists
  3. scripts    no script has a port number of the board in its code (requirement R4 of the spec network_ports)
Exit code 0 if there is no difference, 1 if there is one.
"""
import ast, glob, os, re, sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "scripts"))
import board_ports  # noqa: E402
ROOT = sys.argv[1] if len(sys.argv) > 1 else os.path.join(HERE, "..", "..")
LIB = "CM4/Middlewares/Third_Party/datastream/include/ds_default_config.h"
read = lambda p: open(os.path.join(ROOT, p), encoding="utf-8", errors="replace").read()
bad = 0
def fail(t):
    global bad
    bad += 1; print("  DIFFERENCE:", t)

print("1. Headers")
ports = {}
for proto, name, macro, path, old in board_ports.SERVICES.values():
    n = board_ports.header_port(macro, path, ROOT)
    if n is None: fail(f"{macro} not found in {path}"); continue
    if (proto, n) in ports: fail(f"{proto} {n} has two services: {ports[proto, n]} and {name}")
    ports[proto, n] = name
    print(f"  {proto} {n:<6} {name:<25} {macro}")
    if macro.startswith("DS_"):
        d = board_ports.header_port(macro, LIB, ROOT)
        if d != n: fail(f"{macro} is {n} in {path}, and {d} in the library defaults")
numbers = {n for _, n in ports}
for n in sorted(numbers):
    if ("TCP", n) in ports and ("UDP", n) in ports:
        fail(f"TCP {n} is {ports['TCP', n]}, and UDP {n} is {ports['UDP', n]}")

print("2. Documents")
# Lines with these words are about services that are not in the build, or about a port of the host.
OLD = {v[4] for v in board_ports.SERVICES.values()}
SKIP = re.compile(r"LLMNR|not used|not enabled|UDP Logging|port 2403|ncat|127\.0\.0\.1", re.I)
def table(path, found):
    for k in sorted(set(ports) - found): fail(f"{path}: {k[0]} {k[1]} ({ports[k]}) is missing")
    for k in sorted(found - set(ports)): fail(f"{path}: {k[0]} {k[1]} is not a port of the firmware")
P = "Documents_Tools/Interfaces.txt"
table(P, {(m[1], int(m[2])) for l in read(P).splitlines() if not SKIP.search(l) for m in [re.search(r"\s(TCP|UDP)\s+(\d+)\s*$", l)] if m})
P = "Documents_Tools/features/FEATURES.md"
rows = re.findall(r"^\| ([^|]+) \| (\d{4,5}) \|", read(P), re.M)
table(P, {("UDP" if "UDP" in n else "TCP", int(p)) for n, p in rows})
P = "Documents_Tools/datasheet/SCE-CC_datasheet.html"
pmap = {int(n) for n in re.findall(r'<b class="mono">(\d{4,5})</b>', read(P))}
if pmap != numbers: fail(f"{P}: the port map is {sorted(pmap)}, the firmware has {sorted(numbers)}")
for P in ["Documents_Tools/Interfaces.txt", "Documents_Tools/features/FEATURES.md", "Documents_Tools/datasheet/SCE-CC_datasheet.html",
          "Documents_Tools/specs/REGRESSION.md", "Documents_Tools/scripts/README.md", "Documents_Tools/test_scripts/README.md",
          "Documents_Tools/dshub/sce2_profile.rs"]:
    for k, l in enumerate(read(P).splitlines(), 1):
        if SKIP.search(l): continue
        for proto, n in re.findall(r"\b(?:(TCP|UDP)(?: port)?|[Pp]ort) (\d{4,5})\b", l):
            if (proto and (proto, int(n)) not in ports) or int(n) not in numbers:
                fail(f"{P}:{k}: {proto or 'port'} {n} is not a port of the firmware")

print("3. Port numbers in the code of the scripts")
total = files = 0
for d in ("scripts", "test_scripts"):
    for f in sorted(glob.glob(os.path.join(ROOT, "Documents_Tools", d, "**", "*.py"), recursive=True)):
        if os.path.samefile(f, __file__) or os.path.basename(f) == "board_ports.py": continue
        lines = sorted({n.lineno for n in ast.walk(ast.parse(open(f, encoding="utf-8").read())) if isinstance(n, ast.Constant) and type(n.value) is int and n.value in numbers | OLD})
        if lines:
            files += 1; total += len(lines)
            print(f"  {d}/{os.path.basename(f)}: lines {', '.join(map(str, lines))}")
if files: fail(f"{files} scripts have a port number in their code ({total} lines)")
print(f"-> {'PASS' if not bad else f'FAIL: {bad} differences'}")
sys.exit(bool(bad))
