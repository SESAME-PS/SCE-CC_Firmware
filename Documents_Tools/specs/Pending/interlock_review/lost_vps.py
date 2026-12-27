"""lost_vps.py MODE : interlock_review N5 (finding) / IR13, and the duty-maximum flag of regulation_store T12.
  dmax   ON at 1.0 V, then V_PS_SETPOINT 5.9 V for 3 s: the duty limit 0.95, about 5.7 V at the output. Then 1.0 V, OFF.
  hand   ON at 1.0 V. The user disconnects the V_PS signal. 5 s after the duty limit is reached the output goes OFF.
CAUTION: the output goes up to about 5.7 V. The load must accept it. OFF in any case at the end, and after 4 minutes.
Records: logs/mb_test_lost_vps_MODE_<date>.txt."""
import struct, sys, time
from pathlib import Path
mode = sys.argv[1]
sys.path.insert(0, str(Path(__file__).resolve().parents[3] / 'test_scripts'))
sys.argv = ['mb_test.py', 'lost_vps_' + mode]
import mb_test as mb                  # noqa: E402
rf = lambda n: struct.unpack('<f', struct.pack('<I', mb.tx(1, mb.REG[n])[2]))[0]
word = lambda v: struct.unpack('<I', struct.pack('<f', v))[0]
sp = mb.tx(1, mb.REG['V_PS_SETPOINT'])[2]


def show(tag):
    print('%-26s V_PS_MEAS %.4f, duty %.4f, ERROR %.4f, V_DC_LINK %.3f, I_PS_MEAS %.3f, %s'
          % (tag, rf('V_PS_MEAS'), rf('PWM_DUTY'), rf('ERROR'), rf('V_DC_LINK'), mb.reg('I_PS_MEAS'), mb.line()), flush=True)


def setpoint(v):
    mb.tx(5, 0); mb.tx(2, mb.REG['V_PS_SETPOINT'], word(v))


try:
    setpoint(1.0)
    if not mb.go(4): sys.exit('not in ON: ' + mb.line())
    time.sleep(0.5); show('ON, 1.0 V')
    if mode == 'dmax':
        setpoint(5.9)
        t0, top = time.time(), 0.0
        while time.time() - t0 < 3 and mb.state() == 4: top = max(top, rf('PWM_DUTY'))
        show('setpoint 5.9 V, 3 s')
        mb.check('duty at its limit 0.95 (largest %.4f), still ON, no interlock' % top,
                 abs(top - 0.95) < 1e-3 and mb.state() == 4 and mb.reg('INTERLOCKS') == 0)
        setpoint(1.0); time.sleep(0.5); show('setpoint back to 1.0 V')
        mb.check('regulates again', abs(rf('V_PS_MEAS') - 1.0) < 0.01)
    else:
        print('>>> DISCONNECT the V_PS signal', flush=True)
        t0, hit, last = time.time(), None, 0
        while time.time() - t0 < 240 and mb.state() == 4:
            d, t = rf('PWM_DUTY'), time.time() - t0
            if hit is None and d > 0.9: hit = t; show('%.2f s duty limit' % t)
            if hit is not None and t - last > 0.5: last = t; show('%.2f s' % t)
            if hit is not None and t - hit > 5: break
        show('end of the wait'); print('interlock from the firmware: ' + ('yes' if mb.reg('INTERLOCKS') else 'no'))
finally:
    if mb.state() == 4: mb.cmd(2)
    if mb.state() not in (0, 20): mb.cmd(1)
    mb.tx(5, 0); mb.tx(2, mb.REG['V_PS_SETPOINT'], sp); time.sleep(0.3); show('end, output off')
sys.exit(1 if mb.fails else 0)
