#!/usr/bin/env python3
"""rs_mset.py show | save M [SET] | load SET : regulation_store test T13 (other M values).

  show        print the parameter set registers and REGULATION_FREQ_DIVIDER (live)
  save M SET  select SET (default TEST_SET 4), write REGULATION_FREQ_DIVIDER = M (live), save
              (system command 9). It refuses a set that holds data, unless it is TEST_SET and
              --again is given (a second M in the test set). Reboot after it: M is read only
              at boot. Set 4 was the only empty set on 2026-12-20 (user decision: use set 4).
  load SET    select SET and load it (system command 8). A load makes SET the boot set.

The machine must be in OFF. Register numbers come from ds_sce2_cc_registers.h, parameter
numbers from ds_sce2_cc_parameters.h, by name. Datastream over UDP (port 2011)."""
import os, re, socket, struct, subprocess, sys, time

TOP = subprocess.run(['git', '-C', os.path.dirname(os.path.abspath(__file__)), 'rev-parse', '--show-toplevel'],
                     capture_output=True, text=True).stdout.strip()
IP = os.environ.get('DS_BOARD_IP', '10.1.22.208')
TEST_SET = 4                               # the test set of T13 (user decision 2026-12-20)


def names(header):
    """Field names of the first struct in a ds_*.h header, one entry for each 32-bit word."""
    t = open(os.path.join(TOP, 'CM4/application/header', header)).read()
    body = t[t.index('{', t.index('typedef struct')):]
    body = re.sub(r'/\*.*?\*/', '', body[:body.index('}')], flags=re.S)
    out = []
    for _, f, n in re.findall(r'\b(uint32_t|int32_t|float)\s+(\w+)\s*(?:\[(\d+)\])?\s*;', body):
        out += [f] * int(n or 1)
    return out


REG = names('ds_sce2_cc_registers.h')
PAR = names('ds_sce2_cc_parameters.h')
s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM); s.settimeout(1.0)


def tx(t, a, v=0):
    """One datastream request; tries 3 times."""
    for _ in range(3):
        s.sendto(struct.pack('<HHI', t, a, v), (IP, 2011))
        try:
            return struct.unpack('<hHI', s.recv(2048)[:8])
        except socket.timeout:
            pass
    raise TimeoutError('no reply')


def reg(n): return tx(1, REG.index(n))[2]
def par(n): return tx(3, PAR.index(n))[2]


def show(tag):
    print(f"{tag}: MACHINE_STATE {reg('MACHINE_STATE')}, PARAMS_SET_ACTIVE {reg('PARAMS_SET_ACTIVE')}, "
          f"PARAMS_SET {reg('PARAMS_SET')}, PARAMS_SETS_VALID 0x{reg('PARAMS_SETS_VALID'):X}, "
          f"PARAMS_STORE_STATUS {reg('PARAMS_STORE_STATUS')}, REGULATION_FREQ_DIVIDER {par('REGULATION_FREQ_DIVIDER')}, "
          f"REGULATION_FREQUENCY {struct.unpack('<f', struct.pack('<I', reg('REGULATION_FREQUENCY')))[0]:.0f}")


cmd = sys.argv[1] if len(sys.argv) > 1 else 'show'
tx(5, 0)                                   # control interface
show('start')
if cmd == 'save':
    m = int(sys.argv[2]); sset = int(sys.argv[3]) if len(sys.argv) > 3 and sys.argv[3].isdigit() else TEST_SET
    if reg('MACHINE_STATE') != 0:
        sys.exit('the machine is not in OFF')
    # Caution: a save replaces the set. Only the test set can be saved again (--again).
    if reg('PARAMS_SETS_VALID') & (1 << sset) and not (sset == TEST_SET and '--again' in sys.argv):
        sys.exit(f'set {sset} holds saved data')
    print('select set:', tx(2, REG.index('PARAMS_SET'), sset))
    print('write M:', tx(4, PAR.index('REGULATION_FREQ_DIVIDER'), m))
    print('save (9):', tx(0, 9)); time.sleep(2)
    show('after save (reboot now)')
elif cmd == 'load':
    lset = int(sys.argv[2])
    if reg('MACHINE_STATE') != 0:
        sys.exit('the machine is not in OFF')
    print('select set:', tx(2, REG.index('PARAMS_SET'), lset))
    print('load (8):', tx(0, 8)); time.sleep(2)
    show('after load')
