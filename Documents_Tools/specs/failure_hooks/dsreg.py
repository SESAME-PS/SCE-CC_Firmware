#!/usr/bin/env python3
"""dsreg.py INDEX [VALUE] [INDEX [VALUE] ...] : read (no VALUE) or write registers
over datastream TCP (port 2009). A first argument "udp" sends over UDP (port 2011). Use "r:INDEX" to read, "w:INDEX=VALUE" to write and "ctl" to take the
control interface (a write needs it) and "sys:N" to send system command N
(5 = the operator Reset).
Take the indices from ds_sce2_cc_registers.h: they move when a register is added.
Prints (status, address, value) for each request; status > 0 = OK, < 0 = error."""
import socket, struct, sys
args = sys.argv[1:]
if args[:1] == ['udp']:
    args = args[1:]
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM); s.settimeout(1.0)
    def tx(t, a, v):
        s.sendto(struct.pack('<HHI', t, a, v), ('10.1.22.208', 2011))
        try: return struct.unpack('<hHI', s.recv(2048)[:8])
        except socket.timeout: return 'no reply'
else:
    s = socket.create_connection(('10.1.22.208', 2009), 3)
    def tx(t, a, v):
        s.sendall(struct.pack('<HHI', t, a, v))
        return struct.unpack('<hHI', s.recv(8))
for arg in args:
    if arg.startswith('sys:'):
        print(arg, tx(0, int(arg[4:], 0), 0))
    elif arg == 'ctl':
        print(arg, tx(5, 0, 0))
    elif arg.startswith('w:'):
        a, v = arg[2:].split('=')
        print(arg, tx(2, int(a, 0), int(v, 0)))
    else:
        print(arg, tx(1, int(arg.lstrip('r:'), 0), 0))
