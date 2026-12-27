"""lim_real.py : interlock_review T8, T7 (over-voltage), DC link high and ANA temperature limits, with real signals.
Machine in OFF, output off. Each limit is written live (not saved) below the measured value, then written back.
Run it from the spec folder. Records: logs/mb_test_lim_real_<date>.txt."""
import math, struct, sys, time
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parents[3] / 'test_scripts'))
sys.argv = ['mb_test.py', 'lim_real']
import mb_test as mb                  # noqa: E402


def rf(name):
    return struct.unpack('<f', struct.pack('<I', mb.reg(name) if name not in mb.FLOAT_REGS else 0))[0] \
        if name not in mb.FLOAT_REGS else mb.reg(name)


if mb.state() != 0:
    sys.exit('not in OFF: nothing done')
mb.cmd(5)
time.sleep(1.5)
print('after the Reset: ' + mb.line())
# measured value, limit, distance below the value, register, expected bit
CASES = (('V_PS_MEAS', 'V_PS_INTERLOCK_VAL', 1.0, 'INTERLOCKS', 2),
         ('I_PS_MEAS', 'I_PS_INTERLOCK_VAL', 1.0, 'INTERLOCKS', 1),
         ('V_DC_LINK', 'DC_LINK_HIGH_WARNING_VAL', 0.5, 'WARNINGS', 16),
         ('V_DC_LINK', 'DC_LINK_HIGH_INTERLOCK_VAL', 0.5, 'INTERLOCKS', 21),
         ('ANA_TEMPERATURE', 'ANA_TEMP_WARNING_VAL', 5.0, 'WARNINGS', 17),
         ('ANA_TEMPERATURE', 'ANA_TEMP_INTERLOCK_VAL', 5.0, 'INTERLOCKS', 22))
for meas, par, d, r, bit in CASES:
    old, v, t = mb.par_f(par), rf(meas), None
    mb.tx(5, 0)
    try:
        st, t0 = mb.set_par_f(par, v - d), time.time()
        while time.time() - t0 < 2.0:
            if mb.reg(r) & (1 << bit):
                t = time.time() - t0
                break
        time.sleep(0.2)
        il, w, m = mb.reg('INTERLOCKS'), mb.reg('WARNINGS'), mb.state()
    finally:
        mb.tx(5, 0)                   # always write the limit back
        mb.set_par_f(par, old)
    want = 20 if r == 'INTERLOCKS' else 0
    mb.check('%s %.4f, %s %.3f -> %.3f (status %d): bit %d of %s after %s; INTERLOCKS 0x%X, WARNINGS 0x%X, machine %s'
             % (meas, v, par, old, v - d, st, bit, r, 'no trip' if t is None else '%.0f ms' % (t * 1000),
                il, w, mb.STATES.get(m, m)), t is not None and m == want and (r == 'WARNINGS' or il == 1 << bit))
    mb.check('%s written back: %.3f' % (par, mb.par_f(par)), mb.par_f(par) == old)
    mb.cmd(5)
    time.sleep(0.4)
    mb.check('Reset: ' + mb.line(), mb.state() == 0 and mb.reg('INTERLOCKS') == 0 and mb.reg('WARNINGS') == 0)
print('end: ' + mb.line())
sys.exit(1 if mb.fails else 0)
