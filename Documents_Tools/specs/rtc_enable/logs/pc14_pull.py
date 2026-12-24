#!/usr/bin/env python3
# F2 test: PC14 level with the internal pull-up and pull-down (GPIOC over SWD, no halt).
import subprocess, re, time
CLI = "/opt/stm32cubeprog/bin/STM32_Programmer_CLI"
PUPDR, IDR = 0x5802080C, 0x58020810

def rd(addr):
    out = subprocess.run([CLI, "-c", "port=SWD", "mode=HOTPLUG", "ap=0", "-r32", hex(addr), "4"],
                         capture_output=True, text=True).stdout
    out = re.sub(r"\x1b\[[0-9;]*m", "", out)
    m = re.search(r"^0x[0-9A-Fa-f]+ : ([0-9A-Fa-f]+)", out, re.M)
    return int(m.group(1), 16)

def wr(addr, val):
    subprocess.run([CLI, "-c", "port=SWD", "mode=HOTPLUG", "ap=0", "-w32", hex(addr), "0x%08X" % val],
                   capture_output=True, text=True)

print("# F2: PC14 as GPIO input (LSE off): level with the internal pull-up and pull-down")
p0 = rd(PUPDR)
print("PUPDR before 0x%08X" % p0)
base = p0 & ~(3 << 28)
for m in (1, 2, 1, 2):
    wr(PUPDR, base | (m << 28))
    time.sleep(1)
    i = rd(IDR)
    print("pull %s: IDR=0x%08X PC14=%d" % ("up" if m == 1 else "down", i, (i >> 14) & 1))
wr(PUPDR, p0)
print("PUPDR restored 0x%08X" % rd(PUPDR))
