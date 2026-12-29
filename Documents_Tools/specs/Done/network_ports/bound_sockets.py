#!/usr/bin/env python3
"""bound_sockets.py ELF : T1 of the spec network_ports. List the bound sockets of the running firmware.

Reads the FreeRTOS heap and the lists xBoundTCPSocketsList and xBoundUDPSocketsList over SWD (ST-LINK, AP0,
hot plug, no halt, one connection), and walks the lists. ELF must be the build on the board.
The offsets are from the DWARF data of the build v0.2 (ptype /o struct xSOCKET, List_t, ListItem_t).
"""
import glob, os, struct, subprocess, sys, time
ELF = sys.argv[1]
T = glob.glob("/opt/st/stm32cubeide_*/plugins/*gnu-tools-for-stm32.14.3*linux64*/tools/bin/arm-none-eabi-nm")[0]
CLI = os.environ.get("STM32_PROG") or (glob.glob("/opt/stm32cubeprog/bin/STM32_Programmer_CLI") + glob.glob("/opt/st/stm32cubeide_*/plugins/*cubeprogrammer.linux64*/tools/bin/STM32_Programmer_CLI"))[0]
SYM = {l.split()[2]: int(l.split()[0], 16) for l in subprocess.check_output([T, ELF], text=True).splitlines() if len(l.split()) == 3}
A, END = 0x30000000, SYM["xBoundUDPSocketsList"] + 20
BIN = os.path.join(os.environ.get("TMPDIR", "/tmp"), "d2ram.bin")
if os.path.exists(BIN): os.remove(BIN)
r = subprocess.run([CLI, "-c", "port=SWD", "mode=HOTPLUG", "ap=0", "-u", hex(A), hex(END - A), BIN], capture_output=True, text=True, timeout=90)
if not os.path.exists(BIN): sys.exit(r.stdout[-1500:])
M = open(BIN, "rb").read()
w = lambda a: struct.unpack_from("<I", M, a - A)[0]
os.makedirs("logs", exist_ok=True)
F = open(time.strftime("logs/T1_sockets_%Y%m%d_%H%M%S.txt"), "w")
def out(t): print(t); F.write(t + "\n")
out(f"# bound_sockets.py {time.strftime('%Y-%m-%d %H:%M:%S')}, {len(M)} bytes from {A:#x}")
for name, proto in (("xBoundTCPSocketsList", 6), ("xBoundUDPSocketsList", 17)):
    lst = SYM[name]; n = w(lst); end = lst + 8; it = w(end + 4); ports = []
    while it != end and len(ports) < 50:
        s = w(it + 12); p, = struct.unpack_from("<H", M, s + 56 - A)
        be = struct.unpack(">H", struct.pack("<H", w(it) & 0xFFFF))[0]
        ports.append((p, be, M[s + 59 - A])); it = w(it + 4)
    out(f"{name}: {n} sockets; port (usLocalPort, list value, protocol): {sorted(ports)}")
    out(f"  {'OK' if len(ports) == n and all(a == b and c == proto for a, b, c in ports) else 'CHECK: the values do not agree'}")
