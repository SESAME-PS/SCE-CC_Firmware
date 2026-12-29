#!/usr/bin/env python3
"""check_control.py [FILE ...] : find a datastream control request (type 5) with value 0 in the shared scripts.

Value 0 releases the write control since the spec control_release. An old script sends 0, or no value, to
take it. An intended release has "rel" (release) on its line or in the two lines before it. Without FILE, the test
first checks itself with known lines, then reads scripts/, test_scripts/ and the tools of the datastream
library. No rig. Exit 1 when a request is found."""
import re, sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
DIRS = ["Documents_Tools/scripts", "Documents_Tools/test_scripts", "CM4/Middlewares/Third_Party/datastream/tools"]
KIND = r"(?:5|CTRL)"
# tx(5, 0), ask(5, 0, 0), rec(CTRL, 0), pack("<HHI", 5, 0, 0): the value is 0 or is not there.
# cmd(5) and sys(5) are the system command 5 (the operator Reset), not a control request.
CALL = re.compile(r"\b(?:tx|ask|rec|req|send|packet)\(\s*" + KIND + r"\s*(?:\)|,\s*0\s*(?:\)|,\s*(?:value\s*=\s*)?0(?:x0+)?\s*\)))")
PACK = re.compile(r"[\"']<[HhIi]+[\"']\s*,\s*" + KIND + r"\s*,\s*0\s*,\s*0\s*[,)]")

OLD = ['ds.tx(5, 0)', 'tx(5, 0, 0)', 'b.ask(5, 0)', 'ds.tx(CTRL, 0)[0]', 'rec(CTRL, 0)', 'struct.pack("<HHI", 5, 0, 0)', 'tx(5)']
NEW = ['ds.tx(5, 0, 1)', 'b.ask(5, 0, 1)', 'rec(CTRL, 0, 1)', 'struct.pack("<HHI", 5, 0, 1)', 'mb.cmd(5)', 'tx(0, 5)', 'tx(5, 0, 2)']


def hit(line):
    return bool(CALL.search(line) or PACK.search(line))


def main():
    wrong = [x for x in OLD if not hit(x)] + [x for x in NEW if hit(x)]
    if wrong:
        sys.exit(f"FAIL  the search does not work for: {wrong}")
    files = [Path(f) for f in sys.argv[1:]] or [p for d in DIRS for p in sorted((ROOT / d).rglob("*.py"))]
    bad = releases = 0
    for p in files:
        if p.resolve() == Path(__file__).resolve():
            continue
        lines = p.read_text(errors="replace").splitlines()
        for i, line in enumerate(lines):
            if not hit(line):
                continue
            if "rel" in " ".join(lines[max(0, i - 2):i + 1]).lower():
                releases += 1
            else:
                bad += 1
                print(f"FAIL  {p}:{i + 1}: {line.strip()}")
    print(f"{len(files)} files, {releases} intended releases, {bad} old take requests")
    print("RESULT:", "FAIL" if bad else "PASS")
    sys.exit(bool(bad))


if __name__ == "__main__":
    main()
