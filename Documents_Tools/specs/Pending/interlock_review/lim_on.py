"""lim_on.py : interlock_review, the DC link low limits with a real signal. The machine must be in ON already
(this script does not switch the output on). DC_LINK_LOW_WARNING_VAL, then DC_LINK_LOW_INTERLOCK_VAL, are
written live above V_DC_LINK, then written back. The output must stop. Records: logs/mb_test_lim_on_<date>.txt."""
import struct, sys, time
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parents[3] / 'test_scripts'))
sys.argv = ['mb_test.py', 'lim_on']
import mb_test as mb                  # noqa: E402
rf = lambda n: struct.unpack('<f', struct.pack('<I', mb.tx(1, mb.REG[n])[2]))[0]
if mb.state() != 4:
    sys.exit('not in ON: nothing done')
for par, r, bit in (('DC_LINK_LOW_WARNING_VAL', 'WARNINGS', 15), ('DC_LINK_LOW_INTERLOCK_VAL', 'INTERLOCKS', 20)):
    old, v, t = mb.par_f(par), rf('V_DC_LINK'), None
    mb.tx(5, 0)
    try:
        st, t0 = mb.set_par_f(par, v + 0.3), time.time()
        while time.time() - t0 < 2.0:
            if mb.reg(r) & (1 << bit):
                t = time.time() - t0
                break
        time.sleep(0.1)
        out, m, loop = rf('V_PS_MEAS'), mb.state(), mb.reg('REGULATOR_STATE')
    finally:
        mb.tx(5, 0)
        mb.set_par_f(par, old)
    trip = r == 'INTERLOCKS'
    mb.check('V_DC_LINK %.3f, %s %.2f -> %.2f (status %d): bit %d of %s after %s; machine %s, loop %d, V_PS_MEAS %.4f V'
             % (v, par, old, v + 0.3, st, bit, r, 'no trip' if t is None else '%.0f ms' % (t * 1000),
                mb.STATES.get(m, m), loop, out),
             t is not None and ((m == 20 and loop == 0 and abs(out) < 0.05) if trip else (m == 4 and loop == 3)))
    mb.check('%s written back: %.2f' % (par, mb.par_f(par)), mb.par_f(par) == old)
mb.cmd(5); time.sleep(0.4)
mb.check('Reset: ' + mb.line(), mb.state() == 0 and mb.reg('INTERLOCKS') == 0 and mb.reg('WARNINGS') == 0)
sys.exit(1 if mb.fails else 0)
