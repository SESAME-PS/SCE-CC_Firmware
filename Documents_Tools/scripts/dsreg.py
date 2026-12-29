#!/usr/bin/env python3
"""dsreg.py [udp] ARG [ARG ...] : read or write registers over datastream TCP
(port 2009). A first argument "udp" sends over UDP (port 2011).

Arguments, done in sequence:
  ctl            take the write control (a write needs it)
  rel            release the write control, also when another interface has it
  sys:N          send system command N (5 = the operator Reset)
  r:INDEX        read register INDEX; print the raw 32-bit word
  rf:INDEX       read register INDEX; also print the word as a float
  w:INDEX=VALUE  write register INDEX
  p:INDEX        read parameter INDEX; print the raw word and the word as a float
  wp:INDEX=VALUE write parameter INDEX (live only: a parameter set changes only with a Save)
  INDEX          the same as r:INDEX

VALUE can be:
  an integer     5, -3           sent as a 32-bit integer
  a hex word     0x3F800000      sent as it is (raw bits)
  a float        1.0, 2.5e-1     sent as a 32-bit IEEE float (it has "." or an exponent)

The firmware releases the control when the TCP connection closes. So put ctl and the writes
in one command: a separate "dsreg.py ctl" has no effect on the next command. In ON, end the
command with rel: a connection that closes with the control sets warning 18.
The board IP is DS_BOARD_IP (default 10.1.22.208).
Take the indices from ds_sce2_cc_registers.h and ds_sce2_cc_parameters.h: they move when a field is added.
Prints (status, address, value) for each request; status > 0 = OK, < 0 = error."""
import socket, struct, sys

import os
IP = os.environ.get('DS_BOARD_IP', '10.1.22.208')


def word(text):
    """Return the 32-bit word to send for a VALUE string (see the docstring)."""
    t = text.strip()
    # Hex first: a hex word can contain "e" (0x1e) but is never a float.
    if t.lower().lstrip('+-').startswith('0x'):
        return int(t, 16) & 0xFFFFFFFF
    # A decimal point, an exponent or inf/nan means a float.
    if any(c in t.lower() for c in '.e') or t.lower().lstrip('+-') in ('inf', 'nan'):
        return struct.unpack('<I', struct.pack('<f', float(t)))[0]
    # Otherwise an integer; a negative one goes as two's complement.
    return int(t, 0) & 0xFFFFFFFF


def as_float(w):
    """The 32-bit word w read as an IEEE float."""
    return struct.unpack('<f', struct.pack('<I', w))[0]


def main(args):
    # Open the link only when the script runs, not when it is imported.
    if args[:1] == ['udp']:
        args = args[1:]
        s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM); s.settimeout(1.0)
        def tx(t, a, v):
            s.sendto(struct.pack('<HHI', t, a, v), (IP, 2011))
            try: return struct.unpack('<hHI', s.recv(2048)[:8])
            except socket.timeout: return 'no reply'
    else:
        s = socket.create_connection((IP, 2009), 3)
        def tx(t, a, v):
            s.sendall(struct.pack('<HHI', t, a, v))
            return struct.unpack('<hHI', s.recv(8))
    for arg in args:
        if arg.startswith('sys:'):
            print(arg, tx(0, int(arg[4:], 0), 0))
        elif arg == 'ctl':
            print(arg, tx(5, 0, 1))
        elif arg == 'rel':
            print(arg, tx(5, 0, 0))     # CAUTION: a firmware before control_release takes the control here
        elif arg.startswith('wp:'):
            a, v = arg[3:].split('=')
            print(arg, tx(4, int(a, 0), word(v)))
        elif arg.startswith('p:'):
            r = tx(3, int(arg[2:], 0), 0)
            print(arg, r, as_float(r[2]) if isinstance(r, tuple) and r[0] > 0 else '')
        elif arg.startswith('w:'):
            a, v = arg[2:].split('=')
            print(arg, tx(2, int(a, 0), word(v)))
        elif arg.startswith('rf:'):
            r = tx(1, int(arg[3:], 0), 0)
            # Show the float only for a valid reply.
            print(arg, r, as_float(r[2]) if isinstance(r, tuple) and r[0] > 0 else '')
        else:
            idx = arg[2:] if arg.startswith('r:') else arg
            print(arg, tx(1, int(idx, 0), 0))


if __name__ == '__main__':
    main(sys.argv[1:])
