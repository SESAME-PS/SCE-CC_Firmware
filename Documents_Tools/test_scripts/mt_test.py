#!/usr/bin/env python3
"""mt_test.py TEST [tcp|udp] : machine_task rig tests over the datastream
(TCP 22009 or UDP 22011, board DS_BOARD_IP, default 10.1.22.208). The register numbers come from
CM4/application/header/ds_sce2_cc_registers.h, so they follow the header.

TEST:
  state       print the state registers
  fault_a     send command 1 only (the test before the fix: on master the board
              crashes; read CRASH_COUNT and FW:CRASH after the reboot)
  t1          commands 1-7 and 12-17, one at a time; after each, check that the
              board answers and CRASH_COUNT does not change
  t3          the state sequence: OFF -> STANDBY -> ON -> STANDBY -> ON -> OFF,
              the refusals, soft interlock (4) and Reset (5)
  sys N       send system command N, then print the state

Status >= 0 = OK (a system command answers 0), < 0 = error (SYS_COMMAND_ERROR -1). The script exits with 1 when
a check fails. Records: logs/mt_test_<TEST>_<date>.txt in the current folder."""
import os, re, socket, struct, sys, time
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "scripts"))
import board_ports  # noqa: E402

HOST = os.environ.get('DS_BOARD_IP', '10.1.22.208')
ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..')
HDR = os.path.join(ROOT, 'CM4', 'application', 'header', 'ds_sce2_cc_registers.h')

# Register numbers: count the 32-bit words of the struct.
REG = {}
n = 0
for m in re.finditer(r'^\s*(?:uint32_t|int32_t|float)\s+(\w+)(?:\[(\d+)\])?\s*;', open(HDR).read(), re.M):
    REG[m.group(1)] = n
    n += int(m.group(2) or 1)

STATES = {0: 'OFF', 3: 'STANDBY', 4: 'ON', 20: 'INTERLOCK'}
SUP = {1: 'ON', 20: 'INTERLOCK', 999: 'UNDEFINED'}

args = sys.argv[1:]
proto = 'tcp'
if len(args) > 1 and args[1] in ('tcp', 'udp'):
    proto = args.pop(1)


class Tee:
    """Print to the terminal and into logs/ of the current folder."""
    def __init__(self, path):
        os.makedirs('logs', exist_ok=True)
        self.f, self.out = open(path, 'w'), sys.stdout

    def write(self, text):
        self.out.write(text)
        self.f.write(text)

    def flush(self):
        self.out.flush()
        self.f.flush()


class Link:
    def __init__(self):
        if proto == 'udp':
            self.s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
            self.s.settimeout(1.0)
        else:
            self.s = socket.create_connection((HOST, board_ports.DS_TCP), 3)

    def tx(self, t, a, v=0):
        pkt = struct.pack('<HHI', t, a, v)
        if proto == 'udp':
            self.s.sendto(pkt, (HOST, board_ports.DS_UDP))
            return struct.unpack('<hHI', self.s.recv(2048)[:8])
        self.s.sendall(pkt)
        return struct.unpack('<hHI', self.s.recv(8))

    def ctl(self):
        return self.tx(5, 0, 1)[0] >= 0

    def sys(self, cmd):
        return self.tx(0, cmd)[0]

    def reg(self, name):
        st, _, v = self.tx(1, REG[name])
        return v if st >= 0 else None


def state(l):
    d = {k: l.reg(k) for k in ('MACHINE_STATE', 'PS_STATUS',
                               'SUPERVISOR_STATE', 'INTERLOCKS', 'WARNINGS', 'CRASH_COUNT')}
    return d


def show(d):
    return ('machine %s, loop %s, supervisor %s, INTERLOCKS 0x%X, WARNINGS 0x%X, CRASH_COUNT %s' %
            (STATES.get(d['MACHINE_STATE'], d['MACHINE_STATE']), (d['PS_STATUS'] or 0) & 1,
             SUP.get(d['SUPERVISOR_STATE'], d['SUPERVISOR_STATE']), d['INTERLOCKS'] or 0, d['WARNINGS'] or 0,
             d['CRASH_COUNT']))


fails = 0


def check(what, ok):
    global fails
    print(('PASS ' if ok else 'FAIL ') + what)
    if not ok:
        fails += 1


test = args[0] if args else 'state'
sys.stdout = Tee('logs/mt_test_%s_%s_%s.txt' % (test, proto, time.strftime('%Y%m%d_%H%M%S')))
l = Link()
print('%s, %s' % (test, proto))

if test == 'state':
    print(show(state(l)))

elif test == 'sys':
    l.ctl()
    print('command %s: status %d' % (args[1], l.sys(int(args[1]))))
    time.sleep(0.3)
    print(show(state(l)))

elif test == 'fault_a':
    print('before: ' + show(state(l)))
    l.ctl()
    try:
        print('command 1: status %d' % l.sys(1))
    except Exception as e:
        print('command 1: no reply (%s)' % e)
    print('Wait for the reboot, then run "mt_test.py state" and FW:CRASH on the console.')

elif test == 't1':
    # Every command that notified a task that does not exist (fault A).
    first = state(l)['CRASH_COUNT']
    print('before: ' + show(state(l)))
    for cmd in (1, 2, 3, 4, 5, 6, 7, 12, 13, 14, 15, 16, 17):
        l.ctl()
        try:
            st = l.sys(cmd)
        except Exception as e:
            st = 'no reply (%s)' % e
        time.sleep(0.5)
        try:
            l = Link()
            d = state(l)
            alive = d['CRASH_COUNT'] is not None
        except Exception:
            d, alive = None, False
        check('command %2d: status %s, board answers, CRASH_COUNT %s' %
              (cmd, st, d['CRASH_COUNT'] if d else '?'), alive and d['CRASH_COUNT'] == first)
        # Command 4 sets the soft interlock: Reset it, so the next command
        # starts from OFF.
        if cmd == 4:
            l.ctl(); l.sys(5); time.sleep(0.5)
    print('after: ' + show(state(l)))

elif test == 't3':
    def step(cmd, want_status_ok, want_state, want_loop):
        # want_loop: PS_STATUS bit 0, what CM7 does (1 = the loop runs, 0 = off).
        l.ctl()
        st = l.sys(cmd)
        time.sleep(0.3)   # the Machine acts; the Supervisor and CM7 follow in 10 ms each
        d = state(l)
        ok = ((st >= 0) == want_status_ok and d['MACHINE_STATE'] == want_state and
              (d['PS_STATUS'] or 0) & 1 == want_loop)
        check('command %d -> status %d, %s' % (cmd, st, show(d)), ok)
        return d

    d = state(l)
    print('start: ' + show(d))
    if d['MACHINE_STATE'] != 0:
        l.ctl(); l.sys(5); time.sleep(0.5)
        if state(l)['MACHINE_STATE'] != 0:
            l.ctl(); l.sys(1); time.sleep(0.3)
    step(3, False, 0, 0)       # ON refused from OFF
    step(1, False, 0, 0)       # OFF refused from OFF
    step(2, True, 3, 0)        # OFF -> STANDBY, loop off
    step(2, False, 3, 0)       # STANDBY refused from STANDBY
    step(3, True, 4, 1)        # STANDBY -> ON, loop on
    step(2, True, 3, 0)        # ON -> STANDBY, loop off
    step(3, True, 4, 1)        # STANDBY -> ON
    step(1, True, 0, 0)        # ON -> OFF
    step(2, True, 3, 0)        # OFF -> STANDBY
    step(3, True, 4, 1)        # -> ON
    d = step(4, True, 20, 0)   # soft interlock: INTERLOCK, loop off
    check('INTERLOCKS has SOFT_INTERLOCK (bit 15)', (d['INTERLOCKS'] or 0) & (1 << 15))
    step(2, False, 20, 0)      # STANDBY refused in INTERLOCK
    step(3, False, 20, 0)      # ON refused in INTERLOCK
    d = step(5, True, 0, 0)    # Reset: OFF, INTERLOCKS clear
    # Warnings with a cause that is still there set again at once: ANA board I2C (8),
    # ANA temp sensor (12), timing refused (13), interlock disabled (14).
    check('Reset cleared INTERLOCKS and WARNINGS (not the bits 8, 12, 13, 14)',
          d['INTERLOCKS'] == 0 and (d['WARNINGS'] or 0) & ~0x7100 == 0)
    step(12, False, 0, 0)      # Remote: refused (no PS pins)
    step(13, False, 0, 0)      # Local: refused

else:
    print(__doc__)
    sys.exit(2)

sys.exit(1 if fails else 0)
