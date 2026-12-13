#!/usr/bin/env python3
"""Tests T5 and T7 of the spec register_parameter_duplicates (no rig).

    t_static.py

T5  the firmware (CM4, CM7, Common) has no register field that copies a
    parameter: no `REGS.byName.X` / `regList->byName.X` for a name that is
    also a parameter, except V_PS_SETPOINT (kept by decision Q4).
T7  the register names and indices agree in ds_sce2_cc_registers.h, the
    description CSV and each register binding of the DSHub profile. The same
    for the parameter bindings and ds_sce2_cc_parameters.h.
Each case prints PASS or FAIL.
"""

import csv
import json
import re
import sys
from pathlib import Path

ROOT = next(p for p in Path(__file__).resolve().parents if p.name == "Documents_Tools").parent
HDR = ROOT / "CM4/application/header"
KEEP = {"V_PS_SETPOINT"}


def words(path):
    """Field name of each 32-bit word of the struct in a generated header."""
    text = path.read_text()
    body = text[text.index("{", text.index("typedef struct")):]
    body = re.sub(r"/\*.*?\*/", "", body[:body.index("}")], flags=re.S)
    body = re.sub(r"//.*", "", body)
    out = []
    for _, field, count in re.findall(r"\b(uint32_t|int32_t|float)\s+(\w+)\s*(?:\[(\d+)\])?\s*;", body):
        out += [field] * int(count or 1)
    return out


def bindings(node, found):
    """Every {address, snapshot.name, space} binding in the profile."""
    if isinstance(node, dict):
        b = node.get("binding")
        if isinstance(b, dict) and "address" in b and "snapshot" in b:
            found.append((b["space"], b["address"], b["snapshot"]["name"]))
        for v in node.values():
            bindings(v, found)
    elif isinstance(node, list):
        for v in node:
            bindings(v, found)
    return found


def main():
    results = []

    def check(name, ok, detail):
        results.append(ok)
        print(f"{'PASS' if ok else 'FAIL'}  {name:40s} {detail}", flush=True)

    regs = words(HDR / "ds_sce2_cc_registers.h")
    pars = words(HDR / "ds_sce2_cc_parameters.h")
    dups = sorted((set(regs) & set(pars)) - KEEP)
    print(f"# t_static: {len(regs)} register words, {len(pars)} parameter words")
    check("T5 no duplicate register in the header", not dups, f"duplicates: {dups or 'none'}")

    uses = []
    for src in list((ROOT / "CM4/application").rglob("*.c")) + list((ROOT / "CM7/application").rglob("*.c")):
        for n, line in enumerate(src.read_text(errors="replace").splitlines(), 1):
            for m in re.finditer(r"(?:REGS|regList->|regs)\S*byName\.(\w+)", line):
                if m.group(1) in pars and m.group(1) not in KEEP:
                    uses.append(f"{src.relative_to(ROOT)}:{n} {m.group(1)}")
    check("T5 no firmware use of a duplicate register", not uses, "; ".join(uses) or "none")

    rows = [r["register"] for r in csv.DictReader(open(HDR / "ds_sce2_cc_register_descriptions.csv", encoding="utf-8"))]
    names = list(dict.fromkeys(regs))
    check("T7 CSV rows = header registers", rows == names,
          f"{len(rows)} rows, {len(names)} names; only CSV {sorted(set(rows) - set(names))}, only header {sorted(set(names) - set(rows))}")

    prof = json.loads((ROOT / "Documents_Tools/SCE2-CC_1.dshub-profile").read_text())
    bad = []
    for space, addr, name in bindings(prof, []):
        table = regs if space == "register" else pars if space == "parameter" else None
        base = re.sub(r"\[\d+\]$", "", name)
        if table is not None and (addr >= len(table) or table[addr] != base):
            bad.append(f"{space} {name}@{addr}")
    check("T7 profile bindings = header indices", not bad, "; ".join(sorted(set(bad))) or "all agree")

    print(f"{results.count(False)} failure(s)")
    return results.count(False)


if __name__ == "__main__":
    sys.exit(main())
