#!/usr/bin/env python3
"""mb_test.py TEST : machine_task tests of section 6 that need no operator action
(datastream TCP 22009, board DS_BOARD_IP, default 10.1.22.208). Register and parameter numbers come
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
  lim   Machine in OFF, loop off: V_PS_INTERLOCK_VAL, then I_PS_INTERLOCK_VAL
        (live, not saved) 1 below the measured value. Each must set its bit
        (2, 1) and give INTERLOCK. Each limit is written back and read back,
        then Reset. The output stays off.
  ana   A board without the ANA board: the "ANA board" interlock (bit 16) is
        set, commands 2 and 3 are refused, and a Reset gives the interlock
        again. Then with bits 16-18 of INTERLOCKS_MASK off (live, not saved):
        a Reset gives OFF, and STANDBY is accepted. ON is refused if the
        firmware has the check of the ADC readings (bit 17 was set). The
        output stays off. The mask is written back and read back. The PS task
        must not show READY or ON.
        `ana supply-off` is for a board WITH the ANA board, whose power the
        person disconnected: it restarts the board first (command 255). CAUTION:
        before it, the output and the supply of the power stage must be off.
  ana_end off|on  After `ana supply-off` and with the ANA power on again: the board
        recovers, one Reset gives OFF with no interlock and no warning, the ADC
        ranges are the set ones (code 9), and V_PS is near 0 V. `off`: the supply
        is still off, the DC link reads near 0 V. `on`: the supply is on, the DC
        link is between its two limits. No ON before `ana_end on` passed.
Records: logs/mb_test_<TEST>_<date>.txt in the current folder.
Set DS_UDP=1 to use datastream UDP 22011, for example while DSHub uses TCP 22009.
Exit 1 when a check fails."""
import os, re, socket, struct, sys, time
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "scripts"))
import board_ports  # noqa: E402

HOST = os.environ.get('DS_BOARD_IP', '10.1.22.208')
ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..')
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
FLOAT_REGS = {'V_PS_MEAS', 'I_PS_MEAS'}
STATES = {0: 'OFF', 3: 'STANDBY', 4: 'ON', 20: 'INTERLOCK'}
FW_STATE_STAGED, FW_STATE_INSTALL_READY = 1, 3
FW_ERROR_NOT_STAGED, FW_ERROR_STATE = 16, 19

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


if os.environ.get('DS_UDP') == '1':       # UDP 22011: another client can keep the TCP connection
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    s.connect((HOST, board_ports.DS_UDP))
    s.settimeout(3)
else:
    s = socket.create_connection((HOST, board_ports.DS_TCP), 3)


def tx(t, a, v=0):
    s.sendall(struct.pack('<HHI', t, a, v))
    return struct.unpack('<hHI', s.recv(8))


def check_map():
    """A firmware with a different number of registers has other numbers: a write goes to a wrong register."""
    end = max(REG.values())                         # the last register has one word
    if tx(1, end)[0] <= 0 or tx(1, end + 1)[0] > 0:
        sys.exit('the register map of the board does not agree with the headers of this checkout: nothing was written')


check_map()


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
    tx(5, 0, 1)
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


def loop_on():
    """The CM7 loop runs (PS_STATUS bit 0)."""
    return reg('PS_STATUS') & 1


def line():
    return ('machine %s, loop %d, INTERLOCKS 0x%X, WARNINGS 0x%X, CRASH_COUNT %d' %
            (STATES.get(state(), state()), loop_on(), reg('INTERLOCKS'),
             reg('WARNINGS'), reg('CRASH_COUNT')))


test = sys.argv[1] if len(sys.argv) > 1 else ''
sys.stdout = Tee('logs/mb_test_%s_%s.txt' % (test, time.strftime('%Y%m%d_%H%M%S')))
print(test + ': ' + line())

if __name__ != '__main__':
    pass        # imported for the helper functions only

elif test == 'mb3':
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
    check('the CM7 loop runs (PS_STATUS bit 0)', loop_on())
    v = reg('V_PS_MEAS')
    limit = v - 1.0
    print('V_PS_MEAS %.3f V, V_PS_INTERLOCK_VAL %.3f V -> %.3f V (live, not saved)' % (v, old, limit))
    tx(5, 0, 1)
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
    check('the CM7 loop stopped (PS_STATUS bit 0)', not loop_on())
    check('ON refused in INTERLOCK', cmd(3) < 0 and state() == 20)
    tx(5, 0, 1)
    set_par_f('V_PS_INTERLOCK_VAL', old)
    check('old limit written back: %.3f V' % par_f('V_PS_INTERLOCK_VAL'), abs(par_f('V_PS_INTERLOCK_VAL') - old) < 1e-6)
    cmd(5)
    time.sleep(0.3)
    check('Reset -> OFF, INTERLOCKS 0', state() == 0 and reg('INTERLOCKS') == 0)
    print('end: ' + line())

elif test == 'lim':
    if state() != 0:
        sys.exit('The machine is not in OFF: nothing done')
    for meas, par, bit in (('V_PS_MEAS', 'V_PS_INTERLOCK_VAL', 2), ('I_PS_MEAS', 'I_PS_INTERLOCK_VAL', 1)):
        old = par_f(par)
        v = reg(meas)
        tx(5, 0, 1)
        try:
            r = set_par_f(par, v - 1.0)
            time.sleep(0.3)
            il, first, st, loop = reg('INTERLOCKS'), reg('FIRST_INTERLOCK'), state(), loop_on()
        finally:
            # Always write the limit back, also after an error.
            tx(5, 0, 1)
            set_par_f(par, old)
        check('%s %.3f, %s %.3f -> %.3f (status %d): INTERLOCKS 0x%X, FIRST 0x%X, machine %s, loop %d'
              % (meas, v, par, old, v - 1.0, r, il, first, STATES.get(st, st), loop),
              il == 1 << bit and first == 1 << bit and st == 20 and loop == 0)
        check('%s written back: %.3f' % (par, par_f(par)), par_f(par) == old)
        cmd(5)
        time.sleep(0.3)
        check('Reset -> OFF, INTERLOCKS 0', state() == 0 and reg('INTERLOCKS') == 0)
    print('end: ' + line())

elif test == 'ana':
    ANA, NO_ANA = 1 << 16, 7 << 16      # NO_ANA: also ADC readings stopped, ADC setup
    if sys.argv[2:3] == ['supply-off']:
        time.sleep(1)
        check('ANA power off, before the restart: ' + line(), reg('INTERLOCKS') & ANA != 0 and not loop_on())
        tx(5, 0, 1)
        try:
            tx(0, 255)
        except (OSError, struct.error):
            pass                        # the board restarts before it answers
        time.sleep(3)
        for _ in range(40):
            try:
                s = socket.create_connection((HOST, board_ports.DS_TCP), 1)
                state()
                break
            except (OSError, struct.error):
                time.sleep(0.5)
        else:
            sys.exit('the board does not answer after the restart')
        time.sleep(4)                   # longer than ANA_FAULT_TIME (3 s)
    mask = tx(3, PAR['INTERLOCKS_MASK'])[2]
    if 'PS_STATE' in REG:
        check('PS_STATE %d, PS_STATUS 0x%X: not READY (1) and not ON (2)' % (reg('PS_STATE'), reg('PS_STATUS')), reg('PS_STATE') in (0, 3))
    check('ANA_I2C_STATUS %d: the board does not answer (1) or the bus is stuck (3)'
          % reg('ANA_I2C_STATUS'), reg('ANA_I2C_STATUS') in (1, 3))
    check('INTERLOCK with bit 16: INTERLOCKS 0x%X, FIRST 0x%X' % (reg('INTERLOCKS'), reg('FIRST_INTERLOCK')),
          state() == 20 and reg('INTERLOCKS') & ANA != 0)
    check('command 2 refused', cmd(2) < 0 and state() == 20)
    check('command 3 refused', cmd(3) < 0 and state() == 20)
    cmd(5)
    check('after the Reset the interlock is set again: ' + line(),
          state() == 20 and reg('INTERLOCKS') & ANA != 0 and reg('FIRST_INTERLOCK') != 0)
    has_adc_check = reg('INTERLOCKS') & (1 << 17) != 0
    try:
        tx(4, PAR['INTERLOCKS_MASK'], mask & ~NO_ANA)
        cmd(5)
        check('interlock disabled in the mask, Reset -> OFF: ' + line(), state() == 0 and reg('INTERLOCKS') == 0)
        check('interlock disabled: STANDBY accepted', cmd(2) == 0 and state() == 3 and not loop_on())
        if has_adc_check:
            check('no ADC readings: ON refused', cmd(3) < 0 and state() == 3 and not loop_on())
        cmd(1)
    finally:
        # Always write the mask back, also after an error.
        tx(5, 0, 1)
        tx(4, PAR['INTERLOCKS_MASK'], mask)
    time.sleep(0.3)
    now = tx(3, PAR['INTERLOCKS_MASK'])[2]
    check('mask written back: 0x%08X' % now, now == mask)
    check('the interlock is active again: ' + line(), state() == 20 and reg('INTERLOCKS') & ANA != 0)

elif test == 'ana_end' and sys.argv[2:3] in (['off'], ['on']):
    def volts(name):
        return struct.unpack('<f', struct.pack('<I', tx(1, REG[name])[2]))[0]

    end = time.time() + 15
    while time.time() < end and reg('ANA_I2C_STATUS') != 0:
        time.sleep(0.2)
    time.sleep(2)                       # the ADC setup after the power is back
    check('ANA_I2C_STATUS %d' % reg('ANA_I2C_STATUS'), reg('ANA_I2C_STATUS') == 0)
    cmd(5)
    time.sleep(0.5)
    check('one Reset: ' + line(), state() == 0 and reg('INTERLOCKS') == 0 and reg('WARNINGS') == 0)
    ranges = [reg('ADC_RANGE_APPLIED', i) for i in range(2)]
    check('ADC range codes %s' % ranges, ranges == [9, 9])
    end = time.time() + 90              # the capacitors of the DC link lose their charge slowly
    while sys.argv[2] == 'off' and volts('V_DC_LINK') > 0.5 and time.time() < end:
        time.sleep(1)
    v, dc = volts('V_PS_MEAS'), volts('V_DC_LINK')
    low, high = (-0.1, 0.5) if sys.argv[2] == 'off' else (par_f('DC_LINK_LOW_INTERLOCK_VAL'), par_f('DC_LINK_HIGH_INTERLOCK_VAL'))
    check('V_PS %.4f V in OFF' % v, abs(v) < 0.05)
    check('DC link %.3f V, supply %s' % (dc, sys.argv[2]), low < dc < high)

elif test == 'mb6':
    before = [reg('ADC_RANGE_APPLIED', i) for i in range(8)]
    count = reg('ADC_CONFIG_COUNT')
    check('in ON', go(4))
    time.sleep(0.3)
    check('the CM7 loop runs (PS_STATUS bit 0)', loop_on())
    r = cmd(18)
    check('ADC configure (18) refused: status %d' % r, r < 0)
    r = cmd(8)
    check('Load Parameters (8) refused: status %d' % r, r < 0)
    time.sleep(0.5)
    after = [reg('ADC_RANGE_APPLIED', i) for i in range(8)]
    check('ADC_RANGE_APPLIED unchanged %s' % after, after == before)
    check('ADC_CONFIG_COUNT unchanged (%d)' % reg('ADC_CONFIG_COUNT'), reg('ADC_CONFIG_COUNT') == count)
    check('still ON, loop runs', state() == 4 and loop_on())
    cmd(1)
    print('end: ' + line())

else:
    print(__doc__)
    sys.exit(2)

if __name__ == '__main__':
    sys.exit(1 if fails else 0)
