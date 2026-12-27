"""i2c_fault.py : interlock_review T4, a short and a long I2C fault of the ANA board with a controlled time (IR2).
Machine in OFF, output off. The pins PB6/PB7 lose the I2C1 function (GPIOB AFRL, written over SWD with no halt),
so each transfer fails while both lines stay high. Then AFRL is written back.
Run it from the spec folder. Records: logs/mb_test_i2c_fault_<date>.txt."""
import subprocess, sys, threading, time
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parents[3] / 'test_scripts'))
sys.argv = ['mb_test.py', 'i2c_fault']
import mb_test as mb                  # noqa: E402
CLI, AFRL = '/opt/stm32cubeprog/bin/STM32_Programmer_CLI', 0x58020420
SWD = [CLI, '-c', 'port=SWD', 'mode=HOTPLUG', 'ap=0']


def afrl():
    out = subprocess.run(SWD + ['-r32', hex(AFRL), '4'], capture_output=True, text=True, timeout=20).stdout
    return int([x for x in out.splitlines() if '0x%08X :' % AFRL in x][0].split()[-1], 16)


def poke(v):
    subprocess.run(SWD + ['-w32', hex(AFRL), hex(v)], capture_output=True, timeout=20)


if mb.state() != 0:
    sys.exit('not in OFF: nothing done')
good = afrl()
if good >> 24 != 0x44:
    sys.exit('PB6/PB7 are not on I2C1: 0x%08X' % good)
mb.cmd(5); time.sleep(1.5)
print('start: %s, AFRL 0x%08X, ANA_FAULT_TIME %.1f s' % (mb.line(), good, mb.par_f('ANA_FAULT_TIME')))
for name, hold, trip in (('short', 1.5, False), ('long', 5.0, True)):
    e0, c0 = mb.reg('ANA_I2C_ERRORS'), mb.reg('ADC_CONFIG_COUNT')

    def fault():
        try:
            poke(good & 0x00FFFFFF)
            time.sleep(hold)
        finally:
            poke(good)
    th = threading.Thread(target=fault); th.start()
    t0, bad, back, warn, ilk, seen = time.time(), None, None, None, None, set()
    while time.time() - t0 < hold + 6:
        st, w, il, now = mb.reg('ANA_I2C_STATUS'), mb.reg('WARNINGS'), mb.reg('INTERLOCKS'), time.time() - t0
        seen.add(st)
        if st in (1, 3) and bad is None: bad = now
        if bad is not None and back is None and st == 0: back = now
        if w & 0x100 and warn is None: warn = now
        if il and ilk is None: ilk = now
        time.sleep(0.005)
    th.join()
    rel = lambda t: 'never' if t is None or bad is None else '%+.2f s' % (t - bad)
    print('%s fault: ANA_I2C_STATUS seen %s, OK again %s, warning 8 %s, interlock %s, errors +%d, ADC_CONFIG_COUNT +%d'
          % (name, sorted(seen), rel(back), rel(warn), rel(ilk), mb.reg('ANA_I2C_ERRORS') - e0,
             mb.reg('ADC_CONFIG_COUNT') - c0))
    print('  ' + mb.line() + ', FIRST_INTERLOCK 0x%X' % mb.reg('FIRST_INTERLOCK'))
    ok = bad is not None and back is not None and warn is not None
    if trip:
        mb.check('long fault: warning, then interlock 16 at 3 s',
                 ok and ilk is not None and 2.9 <= ilk - bad <= 3.3 and mb.reg('INTERLOCKS') == 1 << 16)
    else:
        mb.check('short fault (%s): warning only, machine OFF' % rel(back),
                 ok and back - bad < 3 and ilk is None and mb.state() == 0)
    mb.cmd(5); time.sleep(1.5)
    mb.check('Reset: ' + mb.line(), mb.state() == 0 and mb.reg('INTERLOCKS') == 0 and mb.reg('WARNINGS') == 0)
mb.check('AFRL written back: 0x%08X' % afrl(), afrl() == good)
sys.exit(1 if mb.fails else 0)
