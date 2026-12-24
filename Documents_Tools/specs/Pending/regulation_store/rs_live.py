#!/usr/bin/env python3
"""rs_live.py CMD [ARG] : regulation_store tests T1 and T2 over datastream UDP (port 2011).

  on          take control, V_PS_SETPOINT = 1.0 (live, not saved), system command 2, then 3
  set VOLTS   V_PS_SETPOINT = VOLTS (live, not saved), waveform generator off
  sine        setpoint 1.0 V +/- 0.1 V, 10 Hz, from the waveform generator (live, not saved)
  off         take control, system command 2, then 1
  state       print MACHINE_STATE, REGULATOR_STATE, INTERLOCKS, V_PS_MEAS, V_DC_LINK, ERROR, PWM_DUTY
  t1 SECONDS  read ERROR as fast as possible: reads/s, value changes/s, loop iterations/s
  a5 [SECONDS] [RATE]  REGRESSION A5: sample the loop registers, then mean, sd, min, max
  t2 COUNT    COUNT times: read ERROR, ACTIVE_SETPOINT, V_PS_MEAS (three requests, one after
              the other); count the sets where ERROR != ACTIVE_SETPOINT - V_PS_MEAS (float32)

Register numbers come from ds_sce2_cc_registers.h by name. Board IP: DS_BOARD_IP (default 10.1.22.208)."""
import os, re, socket, struct, subprocess, sys, time

TOP = subprocess.run(['git', '-C', os.path.dirname(os.path.abspath(__file__)), 'rev-parse', '--show-toplevel'],
                     capture_output=True, text=True).stdout.strip()
HDR = os.path.join(TOP, 'CM4/application/header/ds_sce2_cc_registers.h')
IP = os.environ.get('DS_BOARD_IP', '10.1.22.208')

# Register index of each name, in the order of the register struct (arrays get one index for each element).
t = open(HDR).read(); body = t[t.index('{'):t.index('}ds_register_names_t')]
IDX, TYP, i = {}, {}, 0
for m in re.finditer(r'^\s*(float|uint32_t|int32_t)\s+(\w+)(\[(\d+)\])?;', body, re.M):
    n = int(m.group(4) or 1)
    for k in range(n):
        name = m.group(2) + (f'{k}' if m.group(3) else '')
        IDX[name] = i + k; TYP[name] = m.group(1)
    i += n

# UDP (port 2011): the TCP server takes one client, and DSHub can hold it.
s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM); s.settimeout(0.5)


def tx(typ, addr, val):
    """One datastream request over UDP; returns (status, address, value). Tries 3 times."""
    for _ in range(3):
        s.sendto(struct.pack('<HHI', typ, addr, val), (IP, 2011))
        try:
            return struct.unpack('<hHI', s.recv(2048)[:8])
        except socket.timeout:
            continue
    raise TimeoutError(f'no reply for request {typ} {addr}')


def f32(w):
    return struct.unpack('<f', struct.pack('<I', w))[0]


def rd(name):
    """Raw 32-bit word of a register."""
    return tx(1, IDX[name], 0)[2]


def rdf(name):
    return f32(rd(name))


def sub32(a, b):
    """a - b rounded to float32: the same result as the float32 subtraction on CM7."""
    return struct.unpack('<f', struct.pack('<f', a - b))[0]


cmd = sys.argv[1] if len(sys.argv) > 1 else 'state'
if cmd == 'on':
    print('ctl', tx(5, 0, 0))
    print('V_PS_SETPOINT=1.0', tx(2, IDX['V_PS_SETPOINT'], struct.unpack('<I', struct.pack('<f', 1.0))[0]))
    print('sys:2', tx(0, 2, 0)); time.sleep(0.5)
    print('sys:3', tx(0, 3, 0)); time.sleep(1.0)
    cmd = 'state'
elif cmd == 'off':
    print('ctl', tx(5, 0, 0))
    print('sys:2', tx(0, 2, 0)); time.sleep(0.5)
    print('sys:1', tx(0, 1, 0)); time.sleep(0.5)
    cmd = 'state'

def wr(name, value):
    w = value if isinstance(value, int) else struct.unpack('<I', struct.pack('<f', value))[0]
    print(f'{name} = {value}', tx(2, IDX[name], w))


if cmd == 'set':
    tx(5, 0, 0); wr('WAVEFORM_MODE', 0); wr('V_PS_SETPOINT', float(sys.argv[2])); time.sleep(0.5)
    cmd = 'state'
elif cmd == 'sine':
    tx(5, 0, 0)
    for n, v in (('WAVEFORM_AMPLITUDE', 0.1), ('WAVEFORM_OFFSET', 1.0), ('WAVEFORM_FREQUENCY', 10.0),
                 ('WAVEFORM_PHASE', 0.0), ('WAVEFORM_MODE', 1)):
        wr(n, v)
    time.sleep(0.5); cmd = 'state'

if cmd == 'state':
    for n in ('MACHINE_STATE', 'REGULATOR_STATE', 'INTERLOCKS', 'V_PS_MEAS', 'V_DC_LINK', 'ERROR', 'PWM_DUTY',
              'REGULATION_FREQUENCY', 'MODULATOR_UNDERRUNS'):
        w = rd(n)
        print(f'{n:22} {f32(w):.6g}' if TYP[n] == 'float' else f'{n:22} {w}')
elif cmd == 't1':
    secs = float(sys.argv[2]) if len(sys.argv) > 2 else 10
    loop_hz = rdf('REGULATION_FREQUENCY')
    reads = changes = 0; last = None; t0 = time.time()
    while time.time() - t0 < secs:
        w = rd('ERROR'); reads += 1
        if w != last:
            changes += 1; last = w
    dt = time.time() - t0
    print(f'T1 {dt:.1f} s: {reads} reads ({reads/dt:.0f}/s), {changes} different values ({changes/dt:.1f}/s); '
          f'loop {loop_hz:.0f} iterations/s; seen 1 in {loop_hz*dt/max(changes,1):.0f} iterations')
elif cmd == 't2':
    count = int(sys.argv[2]) if len(sys.argv) > 2 else 1000
    bad = 0; worst = 0.0
    for _ in range(count):
        e, sp, v = rdf('ERROR'), rdf('ACTIVE_SETPOINT'), rdf('V_PS_MEAS')
        d = abs(e - sub32(sp, v))
        if d != 0.0:
            bad += 1; worst = max(worst, d)
    print(f'T2 {count} sets: {bad} with ERROR != ACTIVE_SETPOINT - V_PS_MEAS ({100*bad/count:.1f} %), '
          f'largest difference {worst*1e3:.3f} mV')
elif cmd == 'a5':
    # REGRESSION A5: sample the loop registers for SECONDS at about RATE sets/s; CSV lines, then the statistics.
    secs = float(sys.argv[2]) if len(sys.argv) > 2 else 600
    rate = float(sys.argv[3]) if len(sys.argv) > 3 else 5
    names = ['MACHINE_STATE', 'REGULATOR_STATE', 'INTERLOCKS', 'MODULATOR_UNDERRUNS',
             'V_PS_MEAS', 'ERROR', 'PWM_DUTY', 'V_DC_LINK']
    rows = []; t0 = time.time()
    print('t,' + ','.join(names), flush=True)
    while time.time() - t0 < secs:
        vals = [rdf(n) if TYP[n] == 'float' else rd(n) for n in names]
        rows.append(vals)
        print(f'{time.time()-t0:.2f},' + ','.join(f'{v:.6g}' if isinstance(v, float) else str(v) for v in vals), flush=True)
        time.sleep(1 / rate)
    print(f'# {len(rows)} sets in {time.time()-t0:.0f} s')
    for k, n in enumerate(names):
        col = [r[k] for r in rows]
        if TYP[n] == 'float':
            m = sum(col) / len(col); sd = (sum((x - m) ** 2 for x in col) / len(col)) ** 0.5
            print(f'# {n:20} mean {m:.6g} sd {sd:.3g} min {min(col):.6g} max {max(col):.6g}')
        else:
            print(f'# {n:20} values {sorted(set(col))}')
else:
    print(__doc__)
