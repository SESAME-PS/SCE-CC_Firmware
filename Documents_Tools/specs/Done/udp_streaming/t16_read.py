#!/usr/bin/env python3
"""t16_read.py [ELF] : read the T16 experiment counters of CM7 over SWD (ST-LINK, AP 0, hot plug, no halt).

Needs the experiment build (t16_pwm_experiment.patch applied to CM7/application/source/pwm.c).
Prints one JSON line: deficit, surplus, checks, expected, elapsed, net_lost (expected - elapsed),
cnt_min, cnt_max, hist (16 bins of 125 timer counts; the PWM period is 2000 counts).
With T16_CM4_ELF set: also the CM4 rows read from the AXI ping-pong and from the SDRAM ring
(adc_stream_rows_pingpong, adc_stream_rows_sdram).
Take the difference of two lines for one test case. Environment: STM32_PROG, T16_CM4_ELF.
"""
import glob
import json
import os
import re
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "../../../.."))
ELF = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "CM7/Release_Combined/SCE-CC_Firmware_CM7.elf")


def tool(name):
    return glob.glob("/opt/st/stm32cubeide_*/plugins/com.st.stm32cube.ide.mcu.externaltools."
                     "gnu-tools-for-stm32.14.3*/tools/bin/" + name)[0]


def prog_cli():
    p = os.environ.get("STM32_PROG")
    if p:
        return p
    return (glob.glob("/opt/stm32cubeprog/bin/STM32_Programmer_CLI") +
            glob.glob("/opt/st/stm32cubeide_*/plugins/*cubeprogrammer.linux64*/tools/bin/STM32_Programmer_CLI"))[0]


def symbols(elf=ELF, prefix="t16_"):
    out = subprocess.run([tool("arm-none-eabi-nm"), elf], capture_output=True, text=True).stdout
    return {p[2]: int(p[0], 16) for p in (l.split() for l in out.splitlines()) if len(p) == 3 and p[2].startswith(prefix)}


def read_words(addr, n):
    r = subprocess.run([prog_cli(), "-c", "port=SWD", "mode=HOTPLUG", "ap=0", "-r32", hex(addr), str(n * 4)],
                       capture_output=True, text=True, timeout=60)
    words = []
    for line in re.sub(r"\x1b\[[0-9;]*m", "", r.stdout).splitlines():
        if line.startswith("0x"):
            words += [int(w, 16) for w in line.split(":", 1)[1].split()]
    return words[:n]


def main():
    s = symbols()
    if "t16_deficit" not in s:
        print("no t16_ symbols in", ELF, "- is this the experiment build?")
        return 1
    v = {}
    for name, n in (("t16_deficit", 1), ("t16_surplus", 1), ("t16_checks", 1), ("t16_cnt_min", 1),
                    ("t16_cnt_max", 1), ("t16_expected", 2), ("t16_elapsed", 2), ("t16_hist", 16)):
        w = read_words(s[name], n)
        v[name[4:]] = (w[0] | (w[1] << 32)) if n == 2 else (w if n == 16 else w[0])
    v["net_lost"] = v["expected"] - v["elapsed"]
    cm4 = os.environ.get("T16_CM4_ELF")
    if cm4:
        c = symbols(cm4, "adc_stream_rows_")
        for name in ("adc_stream_rows_pingpong", "adc_stream_rows_sdram"):
            v[name[11:]] = read_words(c[name], 1)[0]
    print(json.dumps(v))
    return 0


if __name__ == "__main__":
    sys.exit(main())
