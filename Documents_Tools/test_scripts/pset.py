#!/usr/bin/env python3
"""pset.py save|load [SET] : REGRESSION P1 and P3 with an empty parameter set (default 7).
  save : select set 7 (PARAMS_SET), write float parameter 12 = original + 0.25,
         save (system command 9), then write the original value back (live only).
         Reboot the board after it.
  load : select set 7, load it with "CONTROL" and "SYS:COM 8" on the TCP CLI (P3), read
         parameter 12 (must be original + 0.25), then select the boot set again,
         load it, and read parameter 12 (must be the original).
Register numbers come from ds_sce2_cc_registers.h (fw_update.register_index)."""
import os, socket, struct, sys, time
from pathlib import Path
TOOLS = next(p for p in Path(__file__).resolve().parents if p.name == "Documents_Tools")
sys.path.insert(0, str(TOOLS / "scripts"))
import fw_update as fu  # noqa: E402
import board_ports  # noqa: E402

IP, PAR = os.environ.get("DS_BOARD_IP", "10.1.22.208"), 12
# Check the arguments before the script connects to the board.
if len(sys.argv) < 2 or sys.argv[1] not in ("save", "load"):
    sys.exit(__doc__)
SET = int(sys.argv[2]) if len(sys.argv) > 2 else 7   # use a set that holds no saved data
R = {n: fu.register_index(n) for n in ("PARAMS_STORE_STATUS", "PARAMS_SET_ACTIVE", "PARAMS_SETS_VALID", "PARAMS_SET")}
s = socket.create_connection((IP, board_ports.DS_TCP), 3)
def tx(t, a, v=0):
    s.sendall(struct.pack('<HHI', t, a, v)); return struct.unpack('<hHI', s.recv(8))
f2u = lambda f: struct.unpack('<I', struct.pack('<f', f))[0]
u2f = lambda u: round(struct.unpack('<f', struct.pack('<I', u))[0], 4)
def reg(n): return tx(1, R[n])[2]
def show(tag): print(f"{tag}: par12 {u2f(tx(3, PAR)[2])}, status {reg('PARAMS_STORE_STATUS')}, active {reg('PARAMS_SET_ACTIVE')}, valid 0x{reg('PARAMS_SETS_VALID'):X}, set {reg('PARAMS_SET')}")
def cli(*cmds):
    """Run the commands in one TCP CLI session; return the replies."""
    c = socket.create_connection((IP, board_ports.CONSOLE), 3); time.sleep(0.5); c.settimeout(1.5)
    try: c.recv(500)
    except Exception: pass
    out = []
    for cmd in cmds:
        c.sendall((cmd + "\r\n").encode()); time.sleep(1.5)
        try: out.append(c.recv(2000).decode(errors="replace").strip())
        except Exception as e: out.append(str(e))
    c.close(); return " | ".join(out)

tx(5, 0, 1)                      # control interface
show("start")
if sys.argv[1] == "save":
    # Caution: a save replaces the set. Refuse a set that already holds data.
    if reg("PARAMS_SETS_VALID") & (1 << SET):
        sys.exit(f"set {SET} holds saved data: give an empty set (pset.py save N)")
    p0 = u2f(tx(3, PAR)[2])
    print("select set 7:", tx(2, R["PARAMS_SET"], SET))
    print("write par12:", tx(4, PAR, f2u(p0 + 0.25)))
    print("save (9):", tx(0, 9)); time.sleep(2)
    show("after save")
    print("restore live par12:", tx(4, PAR, f2u(p0)))
    show("end (reboot now)")
else:
    boot = reg("PARAMS_SET_ACTIVE")
    print("select set 7:", tx(2, R["PARAMS_SET"], SET))
    print("TCP CLI SYS:COM 8:", cli("CONTROL", "SYS:COM 8")); time.sleep(2)
    show("after load of set 7")
    # The TCP CLI holds the control now: take it back before the select.
    tx(5, 0, 1)
    print("select boot set:", tx(2, R["PARAMS_SET"], boot))
    print("load (8):", tx(0, 8)); time.sleep(2)
    show("after load of the boot set")
