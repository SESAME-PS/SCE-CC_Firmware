#!/usr/bin/env python3
"""swd_probe.py : read and write the memory of the board with no halt, over the J-Link or the ST-LINK.

As a module:   swd("-r32", ADDRESS, BYTES) returns the words; swd("-w32", ADDRESS, WORD), swd("-w8", ADDRESS, BYTE).
               One call can have more than one of these. The J-Link has priority if it is on the USB.
As a command:  swd_probe.py sim on|off|VOLT     the simulated ANA board of a test build with ilk_test.patch: V_PS is the active
                                                setpoint with the outputs on, the DC link is 6 V (or VOLT). A power cycle switches it off. Then Reset
               swd_probe.py r ADDRESS [BYTES]   read words
SIM_BOARD=1 in the environment tells the test scripts that the simulated board is on: they accept only the UID of SIM_UID and
do not look at the ADC range codes. CAUTION: never use the simulation on a board with a power stage or a supply."""
import glob, os, re, subprocess, sys, tempfile

SIM = os.environ.get("SIM_BOARD") == "1"
REAL_UID = [0x00310017, 0x3033510B, 0x34323437]         # the board with the ANA board
SIM_UID = [0x002E0025, 0x3033510B, 0x34323437]          # a board without the ANA board and without a power stage
UID = SIM_UID if SIM else REAL_UID
RUN, NAN, VIN, BLOCK, BOARD = 0x2405FFF8, 0x2405FFF0, 0x2405FFEC, 0x2405FFE8, 0x2405FFE4


def _jlink():
    if any(open(f).read().strip() == "1366" for f in glob.glob("/sys/bus/usb/devices/*/idVendor")):
        found = sorted(glob.glob("/opt/st/stm32cubeide_*/plugins/*jlink.linux64_*/tools/bin/JLinkExe"))
        return found[-1] if found else None
    return None


JLINK = _jlink()


def _stlink():
    return os.environ.get("STM32_PROG") or (glob.glob("/opt/stm32cubeprog/bin/STM32_Programmer_CLI")
        + glob.glob("/opt/st/stm32cubeide_*/plugins/*cubeprogrammer.linux64*/tools/bin/STM32_Programmer_CLI"))[0]


def swd(*args):
    if not JLINK:
        out = subprocess.run([_stlink(), "-c", "port=SWD", "mode=HOTPLUG", "ap=0", "freq=4000", *args], capture_output=True, text=True).stdout
        return [int(x, 16) for m in re.findall(r"0x[0-9A-Fa-f]{8} :((?: [0-9A-Fa-f]{8})+)", re.sub(r"\x1b\[[0-9;]*m", "", out)) for x in m.split()]
    lines, n = [], 0
    for what, address, value in zip(args[0::3], args[1::3], args[2::3]):
        value = int(value, 0)
        n += value // 4 if what == "-r32" else 0
        lines.append(f"mem32 {address} {value // 4:X}" if what == "-r32" else f"{'w4' if what == '-w32' else 'w1'} {address} 0x{value:X}")
    with tempfile.NamedTemporaryFile("w", suffix=".jlink") as f:
        f.write("\n".join([*lines, "exit"]) + "\n")
        f.flush()
        out = subprocess.run([JLINK, "-NoGui", "1", "-device", "STM32H747XI_M7", "-if", "SWD", "-speed", "4000", "-autoconnect", "1",
                              "-CommandFile", f.name], capture_output=True, text=True, timeout=40).stdout
    words = [int(x, 16) for m in re.findall(r"^[0-9A-F]{8} = ((?:[0-9A-F]{8} ?)+)", out, re.M) for x in m.split()]
    if len(words) != n:
        sys.exit(f"the J-Link gave {len(words)} of {n} words")
    return words


def simulate(volts):
    """volts: the simulated DC link; None: no simulation."""
    if swd("-r32", "0x1FF1E800", "12") != SIM_UID:
        sys.exit("no simulation: this is not the board without the ANA board")
    on = volts is not None
    raw = round((volts or 0.0) * 262144 / 20) & 0x3FFFF
    swd("-w32", hex(VIN), hex(raw), "-w32", hex(BLOCK), "0", "-w32", hex(NAN), "0", "-w32", hex(BOARD), "0x17E57004" if on else "0",
        "-w32", hex(RUN), "0x17E57001" if on else "0")


if __name__ == "__main__":
    a = sys.argv[1:]
    if len(a) == 2 and a[0] == "sim":
        simulate({"on": 6.0, "off": None}[a[1]] if a[1] in ("on", "off") else float(a[1]))
    elif len(a) in (2, 3) and a[0] == "r":
        print(" ".join(f"{x:08X}" for x in swd("-r32", a[1], a[2] if len(a) == 3 else "4")))
    else:
        sys.exit(__doc__)
