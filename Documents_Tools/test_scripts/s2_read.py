#!/usr/bin/env python3
"""s2_read.py [SECONDS] [RATE] [NAME,NAME,...] : read the S2 regulation registers (or the named registers) over datastream TCP and print one CSV line for each sample.
Register numbers come from ds_sce2_cc_registers.h by name. Shared test for REGRESSION A5
(moved from specs/Done/adc_sdram_storage on 2026-12-23)."""
import re, socket, struct, sys, time, os, subprocess
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "scripts"))
import board_ports  # noqa: E402
TOP = subprocess.run(['git', '-C', os.path.dirname(os.path.abspath(__file__)), 'rev-parse', '--show-toplevel'], capture_output=True, text=True).stdout.strip()
HDR = os.path.join(TOP, 'CM4/application/header/ds_sce2_cc_registers.h')
t = open(HDR).read(); body = t[t.index('{'):t.index('}ds_register_names_t')]
idx, typ, i = {}, {}, 0
for m in re.finditer(r'^\s*(float|uint32_t|int32_t)\s+(\w+)(\[(\d+)\])?;', body, re.M):
    n = int(m.group(4) or 1)
    for k in range(n):
        name = m.group(2) + (f'{k}' if m.group(3) else '')
        idx[name] = i + k; typ[name] = m.group(1)
    i += n
NAMES = ['MACHINE_STATE', 'PS_STATE', 'PS_STATUS', 'INTERLOCKS', 'V_PS_MEAS', 'I_PS_MEAS', 'V_DC_LINK', 'ERROR',
         'PWM_DUTY', 'ACTIVE_SETPOINT', 'MODULATOR_UNDERRUNS'] + [f'ADC{k}' for k in range(8)]
secs = float(sys.argv[1]) if len(sys.argv) > 1 else 0; rate = float(sys.argv[2]) if len(sys.argv) > 2 else 5
if len(sys.argv) > 3: NAMES = sys.argv[3].split(',')
s = socket.create_connection((os.environ.get('DS_BOARD_IP', '10.1.22.208'), board_ports.DS_TCP), 3)
def recv_n(s, n):
    """Read exactly n bytes: one recv() can return less (TCP)."""
    b = b''
    while len(b) < n:
        d = s.recv(n - len(b))
        if not d: raise ConnectionError('connection closed')
        b += d
    return b
def rd(a):
    s.sendall(struct.pack('<HHI', 1, a, 0)); st, ad, v = struct.unpack('<hHI', recv_n(s, 8)); return v
print('t,' + ','.join(NAMES)); t0 = time.time()
while True:
    vals = []
    for n in NAMES:
        v = rd(idx[n]); vals.append(f'{struct.unpack("<f", struct.pack("<I", v))[0]:.5g}' if typ[n] == 'float' else str(v))
    print(f'{time.time()-t0:.2f},' + ','.join(vals), flush=True)
    if time.time() - t0 >= secs: break
    time.sleep(1 / rate)
