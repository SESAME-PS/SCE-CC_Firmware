#!/usr/bin/env python3
"""mb_test.py TEST : machine_task tests of section 6 that need no operator action
(datastream TCP 2009, board 10.1.22.208). Register and parameter numbers come
from the headers.

TEST:
  mb3   FW apply (20) and rollback (21) in STANDBY and ON: refused with
        FW_UPDATE_ERROR STATE (19). In INTERLOCK: apply (20) only, and only
        when no image is staged; the state gate passes when the error is not
        STATE (NOT_STAGED, 16). Rollback (21) is not sent in INTERLOCK: it
        could swap the banks.
  mb4   OFF -> STANDBY -> ON; V_PS_INTERLOCK_VAL (live, not saved) below the
        measured V_PS_MEAS: the V_PS interlock bit (2) is set, the machine
        goes to INTERLOCK, the CM7 loop stops. The old limit is written back,
        then Reset.
  mb6   ON (the loop runs): ADC configure (18) and Load Parameters (8) are
        refused; ADC_RANGE_APPLIED and ADC_CONFIG_COUNT do not change.
Exit 1 when a check fails."""
import os, re, socket, struct, sys, time

HOST = '10.1.22.208'
ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', '..', '..')
HDR = os.path.join(ROOT, 'CM4', 'application', 'header')


def layout(name):
    idx, n = {}, 0
    for m in re.finditer(r'^\s*(?:uint32_t|int32_t|float)\s+(\w+)(?:\[(\d+)\])?\s*;',
                         open(os.path.join(HDR, name)).read(), re.M):
        idx[m.group(1)] = n
        n += int(m.group(2) or 1)
    return idx


REG = layout('ds_sce2_cc_registers.h')
PAR = layout('ds_sce2_cc_parameters.h')
FLOAT_REGS = {'V_PS_MEAS'}
STATES = {0: 'OFF', 3: 'STANDBY', 4: 'ON', 20: 'INTERLOCK'}
FW_STATE_STAGED, FW_STATE_INSTALL_READY = 1, 3
FW_ERROR_NOT_STAGED, FW_ERROR_STATE = 16, 19

s = socket.create_connection((HOST, 2009), 3)


def tx(t, a, v=0):
    s.sendall(struct.pack('<HHI', t, a, v))
    return struct.unpack('<hHI', s.recv(8))


def reg(name, i=0):
    st, _, v = tx(1, REG[name] + i)
    if name in FLOAT_REGS:
        return struct.unpack('<f', struct.pack('<I', v))[0]
    return v


def par_f(name):
    return struct.unpack('<f', struct.pack('<I', tx(3, PAR[name])[2]))[0]


def set_par_f(name, value):
    return tx(4, PAR[name], struct.unpack('<I', struct.pack('<f', value))[0])[0]


def cmd(n):
    tx(5, 0)
    st = tx(0, n)[0]
    time.sleep(0.3)
    return st


def state():
    return reg('MACHINE_STATE')


fails = 0


def check(what, ok):
    global fails
    print(('PASS ' if ok else 'FAIL ') + what)
    if not ok:
        fails += 1


def go(target):
    """Bring the machine to OFF, then to STANDBY or ON."""
    if state() == 20:
        cmd(5)
    if state() != 0:
        cmd(1)
    if target in (3, 4):
        cmd(2)
    if target == 4:
        cmd(3)
    return state() == target


def line():
    return ('machine %s, regulator %d, INTERLOCKS 0x%X, WARNINGS 0x%X, CRASH_COUNT %d' %
            (STATES.get(state(), state()), reg('REGULATOR_STATE'), reg('INTERLOCKS'),
             reg('WARNINGS'), reg('CRASH_COUNT')))


test = sys.argv[1] if len(sys.argv) > 1 else ''
print(test + ': ' + line())

if test == 'mb3':
    for st, name in ((3, 'STANDBY'), (4, 'ON')):
        check('in %s' % name, go(st))
        for c in (20, 21):
            r = cmd(c)
            e = reg('FW_UPDATE_ERROR')
            check('%s: command %d -> status %d, FW_UPDATE_ERROR %d (STATE = 19)' % (name, c, r, e),
                  r < 0 and e == FW_ERROR_STATE)
    go(0)
    cmd(4)
    check('in INTERLOCK', state() == 20)
    fw = reg('FW_UPDATE_STATE')
    if fw in (FW_STATE_STAGED, FW_STATE_INSTALL_READY):
        print('SKIP INTERLOCK apply: an image is staged (FW_UPDATE_STATE %d); it would install' % fw)
    else:
        r = cmd(20)
        e = reg('FW_UPDATE_ERROR')
        check('INTERLOCK: command 20 -> status %d, FW_UPDATE_ERROR %d: the state gate passes (not STATE; NOT_STAGED = 16)'
              % (r, e), e != FW_ERROR_STATE and e == FW_ERROR_NOT_STAGED)
    cmd(5)
    print('end: ' + line())

elif test == 'mb4':
    old = par_f('V_PS_INTERLOCK_VAL')
    check('in ON', go(4))
    time.sleep(0.3)
    check('the CM7 loop runs (REGULATOR_STATE 3)', reg('REGULATOR_STATE') == 3)
    v = reg('V_PS_MEAS')
    limit = v - 1.0
    print('V_PS_MEAS %.3f V, V_PS_INTERLOCK_VAL %.3f V -> %.3f V (live, not saved)' % (v, old, limit))
    tx(5, 0)
    t0 = time.time()
    r = set_par_f('V_PS_INTERLOCK_VAL', limit)
    while time.time() - t0 < 1.0 and state() != 20:
        pass
    dt = time.time() - t0
    il = reg('INTERLOCKS')
    check('parameter write status %d; INTERLOCKS 0x%X has V_PS (bit 2); FIRST_INTERLOCK 0x%X'
          % (r, il, reg('FIRST_INTERLOCK')), (il & 4) != 0 and reg('FIRST_INTERLOCK') == 4)
    check('machine INTERLOCK after %.0f ms (with the read time)' % (dt * 1000), state() == 20)
    time.sleep(0.1)
    check('the CM7 loop stopped (REGULATOR_STATE 0)', reg('REGULATOR_STATE') == 0)
    check('ON refused in INTERLOCK', cmd(3) < 0 and state() == 20)
    tx(5, 0)
    set_par_f('V_PS_INTERLOCK_VAL', old)
    check('old limit written back: %.3f V' % par_f('V_PS_INTERLOCK_VAL'), abs(par_f('V_PS_INTERLOCK_VAL') - old) < 1e-6)
    cmd(5)
    time.sleep(0.3)
    check('Reset -> OFF, INTERLOCKS 0', state() == 0 and reg('INTERLOCKS') == 0)
    print('end: ' + line())

elif test == 'mb6':
    before = [reg('ADC_RANGE_APPLIED', i) for i in range(8)]
    count = reg('ADC_CONFIG_COUNT')
    check('in ON', go(4))
    time.sleep(0.3)
    check('the CM7 loop runs (REGULATOR_STATE 3)', reg('REGULATOR_STATE') == 3)
    r = cmd(18)
    check('ADC configure (18) refused: status %d' % r, r < 0)
    r = cmd(8)
    check('Load Parameters (8) refused: status %d' % r, r < 0)
    time.sleep(0.5)
    after = [reg('ADC_RANGE_APPLIED', i) for i in range(8)]
    check('ADC_RANGE_APPLIED unchanged %s' % after, after == before)
    check('ADC_CONFIG_COUNT unchanged (%d)' % reg('ADC_CONFIG_COUNT'), reg('ADC_CONFIG_COUNT') == count)
    check('still ON, loop runs', state() == 4 and reg('REGULATOR_STATE') == 3)
    cmd(1)
    print('end: ' + line())

else:
    print(__doc__)
    sys.exit(2)

sys.exit(1 if fails else 0)
