"""ana_loss.py NAME [on] : interlock_review T2, T3, N6 and i2c_bus_recovery R8. The user removes the ANA board
(cable or power), waits, and returns it. With "on", the script first switches the output ON at V_PS_SETPOINT 1.0 V;
without it, the machine stays in OFF. Output off in any case at the end, and after 5 minutes with no loss.
Records: logs/mb_test_ana_loss_NAME_<date>.txt."""
import math, re, struct, subprocess, sys, time
from pathlib import Path
name, use_on = sys.argv[1], 'on' in sys.argv[2:]
sys.path.insert(0, str(Path(__file__).resolve().parents[3] / 'test_scripts'))
sys.argv = ['mb_test.py', 'ana_loss_' + name]
import mb_test as mb                  # noqa: E402
rf = lambda n: struct.unpack('<f', struct.pack('<I', mb.tx(1, mb.REG[n])[2]))[0]
WATCH = ('MACHINE_STATE', 'REGULATOR_STATE', 'INTERLOCKS', 'WARNINGS', 'ANA_I2C_STATUS', 'ADC_CONFIG_STATUS',
         'ADC_CONFIG_COUNT', 'ADC_ID')


def oenr():
    """HRTIM output enable register over SWD, with no halt."""
    t = subprocess.run(['/opt/stm32cubeprog/bin/STM32_Programmer_CLI', '-c', 'port=SWD', 'mode=HOTPLUG', 'ap=0',
                        '-r32', '0x40017794', '4'], capture_output=True, text=True, timeout=20).stdout
    m = re.search(r'0x40017794 : ([0-9A-F]{8})', t)
    return int(m.group(1), 16) if m else None


def snap():
    return tuple(mb.reg(n) for n in WATCH)


def show(t, v, old):
    d = [('%s 0x%X' if n in ('INTERLOCKS', 'WARNINGS') else '%s %d') % (n, a)
         for n, a, b in zip(WATCH, v, old or [None] * 9) if a != b]
    print('%8.3f s  V_PS_MEAS %.4f  %s' % (t, rf('V_PS_MEAS'), ', '.join(d)), flush=True)


mb.cmd(5); time.sleep(1.5)
sp = mb.tx(1, mb.REG['V_PS_SETPOINT'])[2]
want = 4 if use_on else 0
try:
    if use_on:
        mb.tx(5, 0); mb.tx(2, mb.REG['V_PS_SETPOINT'], struct.unpack('<I', struct.pack('<f', 1.0))[0])
    if mb.reg('INTERLOCKS') or not mb.go(want):
        sys.exit('not in the start state: ' + mb.line())
    time.sleep(0.5)
    print('start: %s, V_PS_MEAS %.4f V, OENR 0x%02X' % (mb.line(), rf('V_PS_MEAS'), oenr()), flush=True)
    print('>>> REMOVE now, wait 5 s, then RETURN', flush=True)
    t0, old, loss, trip, back, read_oenr = time.time(), snap(), None, None, None, None
    show(0, old, None)
    while time.time() - t0 < 300:
        v, t = snap(), time.time() - t0
        if v != old:
            loss = t if loss is None else loss
            show(t, v, old)
            if v[2] and trip is None: trip = t
            old = v
        if trip is not None and read_oenr is None and use_on:
            read_oenr = oenr()
            print('   OENR 0x%02X after the interlock' % read_oenr, flush=True)
        if trip is not None and v[4] == 0 and v[5] != 0:
            back = t if back is None else back
            if t - back > 10: break        # the contact can open more than once
        else:
            back = None
        time.sleep(0.002)
    mb.check('the loss gives INTERLOCK (first change %s, interlock %s), FIRST_INTERLOCK 0x%X'
             % (loss, trip, mb.reg('FIRST_INTERLOCK')), trip is not None and mb.state() == 20)
    if use_on:
        mb.check('outputs off', read_oenr is not None and read_oenr & 0x03 == 0)
    print('board back: ' + mb.line() + ', ANA_I2C_STATUS %d, ADC_CONFIG_STATUS %d, ADC_CONFIG_COUNT %d'
          % (mb.reg('ANA_I2C_STATUS'), mb.reg('ADC_CONFIG_STATUS'), mb.reg('ADC_CONFIG_COUNT')))
    mb.check('still not in ON before the Reset', mb.state() == 20 and mb.reg('REGULATOR_STATE') == 0)
    mb.cmd(5); time.sleep(1.0)
    mb.check('Reset -> OFF: %s, V_DC_LINK %.3f V' % (mb.line(), rf('V_DC_LINK')),
             mb.state() == 0 and mb.reg('INTERLOCKS') == 0)
finally:
    mb.cmd(1); mb.tx(5, 0); mb.tx(2, mb.REG['V_PS_SETPOINT'], sp)
    print('end: ' + mb.line())
sys.exit(1 if mb.fails else 0)
