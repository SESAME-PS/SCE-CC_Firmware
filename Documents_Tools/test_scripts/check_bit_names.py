#!/usr/bin/env python3
"""check_bit_names.py : the interlock and warning names are the same in all places (no rig).

Compares the name table of the firmware (CM4/application/source/interlock_text.c) with
  - the bits of Common/header/apptypes.h (each *_INTERLOCK_BIT and *_WARNING_BIT is in the table), and
  - the names of the DSHub profile builder (Documents_Tools/dshub/sce2_profile.rs).
Run it when a bit or a name changes. Exit 1 when a check fails."""
import re, sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]


def header_bits():
    """{'INTERLOCK': {macro: bit}, 'WARNING': {macro: bit}} from the first two sections of apptypes.h."""
    text = (ROOT / "Common/header/apptypes.h").read_text()
    # The digital input bits below have similar names (VAC_INTERLOCK_BIT): stop before them.
    text = text[text.index("#define NO_INTERLOCKS"):text.index("// Power supply status bits")]
    res = {"INTERLOCK": {}, "WARNING": {}}
    for macro, kind, bit in re.findall(r"#define\s+(\w+_(INTERLOCK|WARNING)_BIT)\s+\(uint32_t\)\(1 << (\d+)\)", text):
        res[kind][macro] = int(bit)
    return res


def profile_names(which):
    """{bit: name} of INTERLOCK_BITS or WARNING_BITS in sce2_profile.rs."""
    text = (ROOT / "Documents_Tools/dshub/sce2_profile.rs").read_text()
    body = text[text.index(f"const {which}_BITS"):]
    return {int(b): n for b, n in re.findall(r'\((\d+), "([^"]+)"\)', body[:body.index("];")])}


def table_rows(which):
    """[(macro, name)] of the firmware table m_interlock_names or m_warning_names."""
    text = (ROOT / "CM4/application/source/interlock_text.c").read_text()
    body = text[text.index(f"m_{which.lower()}_names[]"):]
    return re.findall(r'\{\s*(\w+),\s*"([^"]+)"\s*\}', body[:body.index("};")])


def main():
    bad = 0
    header = header_bits()
    for which in ("INTERLOCK", "WARNING"):
        rows, bits, names = table_rows(which), header[which], profile_names(which)
        for macro, name in rows:
            if macro not in bits:
                print(f"FAIL {which}: {macro} is not in apptypes.h"); bad += 1
            elif names.get(bits[macro]) != name:
                print(f"FAIL {which}: bit {bits[macro]} is '{name}', DSHub has '{names.get(bits[macro])}'"); bad += 1
        in_table = [m for m, _ in rows]
        for macro in bits:
            if in_table.count(macro) != 1:
                print(f"FAIL {which}: {macro} is {in_table.count(macro)} times in the table"); bad += 1
        for bit in set(names) - set(bits.values()):
            print(f"FAIL {which}: DSHub has bit {bit} '{names[bit]}', apptypes.h does not"); bad += 1
        print(f"{which}: {len(rows)} names in the table, {len(bits)} bits in apptypes.h, {len(names)} names in DSHub")
    print("FAIL" if bad else "PASS")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
