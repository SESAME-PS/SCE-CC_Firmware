#!/usr/bin/env python3
"""check_machine_states.py [REF] : the Machine task uses only states of tasks (spec ps_task, T1; user rule 2026-12-28).

Looks for measured values, limits and INTERLOCKS_MASK in machine.c, and in each function of the CM4 application that
machine.c calls or has in its rule table. Permitted registers: MACHINE_STATE, CONTROL_MODE and names that end in _STATE. Without REF it reads
the working tree; with REF a git version, for example master. No rig. Exit 1 when one is found."""
import re, subprocess, sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
SRC = "CM4/application/source"
REF = sys.argv[1] if len(sys.argv) > 1 else None
BAD = re.compile(r"\bPARS\b|\bSHARED\b|\bADC_STORE\b|\bread_\w+\s*\(|\bREGS\s*\.\s*by(?:Name\s*\.\s*(?!MACHINE_STATE\b|CONTROL_MODE\b|\w+_STATE\b)\w+|Address\b)")
# Functions with a job of their own, not a condition of a rule: they start the work of a task and check the
# parameters of that task, or show the result.
SKIP = {"print_debug", "app_notify", "ana18b_start_work", "flash_store_start_load", "flash_store_load_refused", "fw_update_start",
        "fw_update_install_refused", "fw_update_rollback_refused"}


def git(*a):
    return subprocess.run(["git", "-C", str(ROOT), *a], capture_output=True, text=True, check=True).stdout


def clean(text):
    """No comments and no strings; the line numbers stay."""
    keep = lambda m: re.sub(r"[^\n]", " ", m[0])
    return re.sub(r"/\*.*?\*/|//[^\n]*|\"(?:\\.|[^\"\\\n])*\"", keep, text, flags=re.S)


def functions(text):
    """name -> (first line, body)"""
    out = {}
    for m in re.finditer(r"^[A-Za-z_][\w \t*]*?\b(\w+)\s*\([^;{}]*\)\s*\{", text, re.M):
        depth, i = 1, m.end()
        while depth and i < len(text):
            depth += {"{": 1, "}": -1}.get(text[i], 0)
            i += 1
        out[m[1]] = (text.count("\n", 0, m.start()) + 1, text[m.start():i])
    return out


files = git("ls-tree", "--name-only", REF, SRC + "/").split() if REF else [f"{SRC}/{p.name}" for p in (ROOT / SRC).iterdir()]
code = {f: clean(git("show", f"{REF}:{f}") if REF else (ROOT / f).read_text(errors="replace")) for f in files if f.endswith(".c")}
machine = f"{SRC}/machine.c"
where = {name: (f, *fn) for f, t in code.items() if f != machine for name, fn in functions(t).items()}
found, called = [], []


def look(f, first, text):
    for i, line in enumerate(text.split("\n")):
        found.extend(f"{f}:{first + i}: {m[0]}" for m in BAD.finditer(line))


look(machine, 1, code[machine])
for name in sorted(set(re.findall(r"\b\w+\b", code[machine])) & set(where) - SKIP - set(functions(code[machine]))):
    called.append(name)
    look(*where[name])
if "get_supervisor_state" not in called:
    sys.exit("FAIL the script does not find the functions that machine.c calls")
print("functions of other files that machine.c calls:", ", ".join(called))
print("\n".join("FAIL " + x for x in found) or "PASS 0 measured values, limits or masks")
sys.exit(bool(found))
