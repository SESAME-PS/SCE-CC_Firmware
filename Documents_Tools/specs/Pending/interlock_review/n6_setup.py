"""n6_setup.py : interlock_review N6, the ADC setup fails after a power loss of the ANA board. Machine in OFF, output off.
The SPI2 MISO pin PC2 is set to input over SWD (GPIOC MODER, no halt), so CM7 cannot read the ADC chip. The user then
removes the ANA board power and returns it. Expected: interlock 18 "ADC setup" that a Reset does not clear.
Then MODER is written back, command 18 runs and the Reset gives OFF. Records: logs/mb_test_n6_<date>.txt."""
import re, subprocess, sys, time
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parents[3] / 'test_scripts'))
sys.argv = ['mb_test.py', 'n6']
import mb_test as mb                  # noqa: E402
SWD, MODER = ['/opt/stm32cubeprog/bin/STM32_Programmer_CLI', '-c', 'port=SWD', 'mode=HOTPLUG', 'ap=0'], 0x58020800
WATCH = ('MACHINE_STATE', 'INTERLOCKS', 'WARNINGS', 'ANA_I2C_STATUS', 'ADC_CONFIG_STATUS', 'ADC_CONFIG_COUNT', 'ADC_ID')


def rd():
    t = subprocess.run(SWD + ['-r32', hex(MODER), '4'], capture_output=True, text=True, timeout=20).stdout
    return int(re.search(r'0x58020800 : ([0-9A-F]{8})', t).group(1), 16)


def poke(v):
    subprocess.run(SWD + ['-w32', hex(MODER), hex(v)], capture_output=True, timeout=20)


def line2():
    return mb.line() + ''.join(', %s %d' % (n, mb.reg(n)) for n in WATCH[3:])


if mb.state() != 0:
    sys.exit('not in OFF: nothing done')
good = rd()
if (good >> 4) & 3 != 2:
    sys.exit('PC2 is not in the alternate function: 0x%08X' % good)
try:
    poke(good & ~(3 << 4)); time.sleep(0.5)
    print('PC2 blocked (MODER 0x%08X -> 0x%08X): %s' % (good, rd(), line2()), flush=True)
    c0, old, t0, last = mb.reg('ADC_CONFIG_COUNT'), None, time.time(), None
    print('>>> REMOVE the ANA board power, wait 5 s, RETURN it', flush=True)
    while time.time() - t0 < 280:
        v, t = tuple(mb.reg(n) for n in WATCH), time.time() - t0
        if v != old:
            print('%8.3f s  %s' % (t, ', '.join('%s 0x%X' % (n, a) for n, a, b in zip(WATCH, v, old or [None] * 9) if a != b)), flush=True)
            old, last = v, t
        if v[5] != c0 and t - last > 12: break      # a setup ran and nothing changed for 12 s
        time.sleep(0.005)
    mb.check('a setup ran after the loss: ADC_CONFIG_COUNT %d -> %d' % (c0, mb.reg('ADC_CONFIG_COUNT')), mb.reg('ADC_CONFIG_COUNT') != c0)
    mb.check('interlock 18 set: ' + line2(), mb.reg('INTERLOCKS') & (1 << 18) != 0)
    mb.cmd(5); time.sleep(1)
    mb.check('Reset does not clear it while the setup is bad: ' + line2(), mb.state() == 20 and mb.reg('INTERLOCKS') & (1 << 18) != 0)
finally:
    poke(good)
    print('MODER written back: 0x%08X' % rd())
mb.cmd(18); time.sleep(1.5); mb.cmd(5); time.sleep(1)
mb.check('after command 18 and the Reset: ' + line2(), mb.state() == 0 and mb.reg('INTERLOCKS') == 0 and mb.reg('ADC_CONFIG_STATUS') == 1)
sys.exit(1 if mb.fails else 0)
