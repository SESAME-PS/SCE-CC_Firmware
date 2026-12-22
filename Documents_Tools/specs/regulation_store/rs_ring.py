#!/usr/bin/env python3
"""rs_ring.py CM7.elf [DIR] [--offline] : check a frozen capture of the ADC store (T2, T4, T5).

Freeze the store first (ADC:STORE FREEZE). The script reads over SWD (ST-LINK, AP 0, hot
plug, no halt) the ring at 0xC0080000 and the control area, and from the CM7 RAM the filter
coefficients, volts per LSB, gain and offset (symbols from the ELF). It saves them in DIR
(default logs/ring_<time>); --offline checks saved files again. It prints:
  T4  headers: no gap; one M between the regulation samples
  T2  each regulation sample: duty = clamp(feedforward + proportional + integrator), one kp,
      and flags that agree with the values; loop off: loop terms and flags are 0
  T5  vout and vin of each row against the biquad computed again from the ADC counts,
      at the same row (must be the same bits) and at +-1 row (must differ)
Exit code 0 = all checks pass. Set STM32_PROG to use another STM32_Programmer_CLI."""
import glob, os, subprocess, sys, time
from multiprocessing import Pool
import numpy as np

OFFLINE = '--offline' in sys.argv
args = [a for a in sys.argv[1:] if not a.startswith('--')]
ELF = args[0]
HERE = os.path.dirname(os.path.abspath(__file__))
DIR = args[1] if len(args) > 1 else os.path.join(HERE, 'logs', time.strftime('ring_%Y-%m-%d_%H%M%S'))

# Layout (Common/header/adc_store.h)
RING, SLOTS, SLOT, ROWS = 0xC0080000, 480, 0x4000, 250
CTRL = 0x24078000 + 2 * (64 + ROWS * 64)
CTRL_T = np.dtype([(n, '<u4') for n in ('live_count', 'live_pos', 'write_slot', 'blocks_written', 'blocks_dropped',
                                        'mdma_errors', 'copy_last', 'copy_max', 'state', 'freeze')])
ROW_T = np.dtype([('ch', '<i4', 8), ('vin', '<f4'), ('vout', '<f4'), ('ref', '<f4'), ('p', '<f4'), ('i', '<f4'),
                  ('ff', '<f4'), ('duty', '<f4'), ('flags', '<u4')])
SLOT_T = np.dtype([('magic', '<u4'), ('sequence', '<u4'), ('first_sample', '<u8'), ('rate', '<f4'),
                   ('config', '<u4'), ('dropped', '<u4'), ('res', 'V36'), ('row', ROW_T, ROWS), ('pad', 'V320')])
assert SLOT_T.itemsize == SLOT
SETTLE = 5000                               # rows for the zero start state of the filter to die away
f32, f64 = np.float32, np.float64


def upload(name, addr, size):
    """Read size bytes at addr over SWD into DIR/name, or use the saved file."""
    path = os.path.join(DIR, name)
    if not OFFLINE:
        prog = os.environ.get('STM32_PROG') or (glob.glob('/opt/stm32cubeprog/bin/STM32_Programmer_CLI')
            + glob.glob('/opt/st/stm32cubeide_*/plugins/*cubeprogrammer.linux64*/tools/bin/STM32_Programmer_CLI'))[0]
        out = subprocess.run([prog, '-c', 'port=SWD', 'mode=HOTPLUG', 'ap=0', 'freq=8000', '-u', hex(addr), hex(size), path],
                             capture_output=True, text=True).stdout
        if not os.path.exists(path) or os.path.getsize(path) != size:
            sys.exit(f'upload of {name} failed:\n{out[-600:]}')
    return open(path, 'rb').read()


def replay(job):
    """The CM7 biquad over the counts x, then volts, offset and gain, all in float32.
    The same operations as the CM7 build (objdump): y = fma(b0, x, d1);
    d1 = fma(b1, x, a1*y) + d2; d2 = fma(b2, x, a2*y)."""
    x, (b0, b1, b2, a1, a2), vpl, gain, offset = job
    y = np.empty(len(x), f32); d1 = d2 = f32(0); b0, b1, b2 = f64(b0), f64(b1), f64(b2)
    for n, xn in enumerate(x.astype(f32).astype(f64)):
        yn = f32(b0 * xn + f64(d1))
        d1 = f32(f32(b1 * xn + f64(f32(a1 * yn))) + d2)
        d2 = f32(b2 * xn + f64(f32(a2 * yn)))
        y[n] = yn
    v = y * vpl
    return (v - offset) * gain if gain > 0 else v


def main():
    os.makedirs(DIR, exist_ok=True)
    nm = glob.glob('/opt/st/stm32cubeide_*/plugins/*gnu-tools-for-stm32.14.3*/tools/bin/arm-none-eabi-nm')[0]
    syms = {f[2]: int(f[0], 16) for f in (l.split() for l in subprocess.run([nm, ELF], capture_output=True,
                                                                          text=True).stdout.splitlines()) if len(f) == 3}
    t0 = time.time()
    ctrl = np.frombuffer(upload('ctrl.bin', CTRL, CTRL_T.itemsize), CTRL_T)[0]
    if ctrl['state'] != 2:
        sys.exit('the store is not frozen: send ADC:STORE FREEZE first')
    coeffs = np.frombuffer(upload('m_filter.bin', syms['m_filter'], 8 * 28), '<f4').reshape(8, 7)[:, :5]
    vpl, gain, offset = (np.frombuffer(upload(n + '.bin', syms[n], 32), '<f4')
                         for n in ('m_volts_per_lsb', 'm_adc_gain', 'm_adc_offset'))
    ring = np.frombuffer(upload('ring.bin', RING, SLOTS * SLOT), SLOT_T)
    print(f'read in {time.time()-t0:.0f} s; files in {DIR}')
    print('ctrl:', {n: int(ctrl[n]) for n in CTRL_T.names})
    ok = True

    def check(text, good):
        nonlocal ok
        ok &= bool(good)
        print(f"  {'pass' if good else 'FAIL'}  {text}")

    slots = [s for s in range(SLOTS) if s != ctrl['write_slot'] and ring[s]['magic'] == 0x32434441]
    b = ring[slots]; b = b[np.argsort(b['sequence'])]
    r = b['row'].reshape(-1)
    rate = float(b[-1]['rate'])
    print(f'T4: {len(b)} headers of {SLOTS-1}, {len(r)} rows, {len(r)/rate:.3f} s')
    check('sequence has no gap', np.all(np.diff(b['sequence'].astype(np.int64)) == 1))
    check('first_sample = sequence x 250', np.all(b['first_sample'] == b['sequence'].astype(np.uint64) * ROWS))
    run, on = (r['flags'] & 1) != 0, (r['flags'] & 2) != 0
    new = np.flatnonzero(run)               # regulation samples
    # M between two samples of the same run (not across a stop and a start)
    same = np.array([on[a:b].all() for a, b in zip(new[:-1], new[1:])], bool)
    spacing = np.unique(np.diff(new)[same])
    check(f'one M in the capture: {spacing}', len(spacing) <= 1)
    still = ~run[1:] & (on[1:] == on[:-1])
    check('the loop terms change only at a regulation sample or a stop',
          all(np.all(r[n][1:][still] == r[n][:-1][still]) for n in ('ref', 'p', 'i', 'ff', 'duty')))

    o = r[new]
    print(f'T2: {len(o)} regulation samples, {np.sum(~on)} rows with the loop off, '
          f'{np.count_nonzero(np.diff(on.astype(int)))} changes')
    if len(o):
        duty = np.clip((o['ff'] + o['p']) + o['i'], f32(0.05), f32(0.95))
        check(f"duty = clamp(ff + p + i), exact in {np.sum(duty == o['duty'])}", np.all(duty == o['duty']))
        err = o['ref'] - o['vout']; big = np.abs(err) > 1e-4
        if big.any():
            kp = o['p'][big] / err[big]
            check(f'one kp: {kp.min():.6g} to {kp.max():.6g}', kp.max() - kp.min() < 1e-6 * kp.max())
        low, high = (o['flags'] & 4) != 0, (o['flags'] & 8) != 0
        check(f'duty limit flags: {low.sum()} at the minimum, {high.sum()} at the maximum',
              np.all(low == (o['duty'] == f32(0.05))) and np.all(high == (o['duty'] == f32(0.95))))
        source, n = np.unique((o['flags'] >> 8) & 15, return_counts=True)
        print(f'        source of the setpoint: {dict(zip(source.tolist(), n.tolist()))} (0 = V_PS_SETPOINT, 1..6 = waveform); '
              f"setpoint {o['ref'].min():.4f} to {o['ref'].max():.4f} V")
    check('a regulation sample only while the loop is on', not np.any(run & ~on))
    check('loop terms and flags are 0 while the loop is off',
          all(np.all(r[n][~on] == 0) for n in ('ref', 'p', 'i', 'ff', 'duty', 'flags')))

    print('T5: the filter computed again from the ADC counts')
    with Pool(2) as pool:
        again = pool.map(replay, [(r['ch'][:, c], coeffs[c], vpl[c], gain[c], offset[c]) for c in (1, 0)])
    at = np.arange(SETTLE, len(r) - 1)      # every row
    for name, v in zip(('vout', 'vin'), again):
        d = {k: np.abs(v[at + k] - r[name][at]) * 1e6 for k in (-1, 0, 1)}
        check(f'{name}: same row max {d[0].max():.3f} uV ({len(at)} rows); '
              f'-1 row median {np.median(d[-1]):.3f} uV, +1 row median {np.median(d[1]):.3f} uV',
              d[0].max() == 0 and np.median(d[-1]) > 0 and np.median(d[1]) > 0)
    print('ALL PASS' if ok else 'FAILED')
    return 0 if ok else 1


if __name__ == '__main__':
    sys.exit(main())
