#!/usr/bin/env python3
"""REGRESSION P2 for this branch: bad values over datastream TCP (port 2009).
Copy of Done/parameter_sets_qspi/ds.py with the register index changed:
V_PS_INTERLOCK_VAL is register 83 here (79 on master; the read/write
registers moved up by 4). Also writes to the new read-only registers 65
(ANA_I2C_STATUS) and 68 (ANA_GPIO_APPLIED): both must be refused. Reads the original values first and writes them
back at the end. Reply = (status, address, value); status 0 = OK."""
import socket, struct, math
s = socket.create_connection(('10.1.22.208', 2009), 3)
def tx(t, a, v, f=False):
    raw = struct.unpack('<I', struct.pack('<f', v))[0] if f else v
    s.sendall(struct.pack('<HHI', t, a, raw)); st, ad, val = struct.unpack('<hHI', s.recv(8))
    return st, ad, (round(struct.unpack('<f', struct.pack('<I', val))[0], 4) if f else val)
REG = 83
print('control     ', tx(5, 0, 0))
p17 = tx(3, 17, 0)[2]; p12 = tx(3, 12, 0, True)[2]; r = tx(1, REG, 0, True)[2]
print(f'originals    par17={p17} par12={p12} reg{REG}={r}')
for name, args in [('W par17=9', (4, 17, 9)), ('R par17', (3, 17, 0)), ('W par12=nan', (4, 12, math.nan, True)),
                   ('R par12', (3, 12, 0, True)), (f'W reg{REG}=inf', (2, REG, math.inf, True)), (f'R reg{REG}', (1, REG, 0, True)),
                   (f'W reg{REG}=6.0', (2, REG, 6.0, True)), (f'R reg{REG}', (1, REG, 0, True)), ('W reg31 RO', (2, 31, 0)),
                   ('W reg65 RO', (2, 65, 3)), ('R reg65', (1, 65, 0)), ('W reg68 RO', (2, 68, 0)), ('R reg68', (1, 68, 0))]:
    print(f'{name:12s}', tx(*args))
print('restore     ', tx(4, 17, p17), tx(4, 12, p12, True), tx(2, REG, r, True))
