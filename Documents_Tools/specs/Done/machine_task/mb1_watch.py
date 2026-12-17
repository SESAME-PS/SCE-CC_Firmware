#!/usr/bin/env python3
"""mb1_watch.py SECONDS : MB1 of spec machine_task. Prints WARNINGS and the ANA
I2C status twice a second while the user holds SDA on GND, then sends the
operator Reset (system command 5) and prints the result. Pass: bit 8 is set
during the fault, stays set after the release, and only the Reset clears it.
Register numbers come from the header (fw_update.register_index)."""
import sys, os, time, socket, struct
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', '..', 'fw_update'))
import fw_update as fu
R = fu.register_index
dur = float(sys.argv[1]) if len(sys.argv) > 1 else 120
s = socket.create_connection(('10.1.22.208', 2009), 3)
def tx(t, a, v=0):
    s.sendall(struct.pack('<HHI', t, a, v)); return struct.unpack('<hHI', s.recv(8))
def r(n): return tx(1, R(n))[2]
t0 = time.time(); last = None
while time.time() - t0 < dur:
    now = (r('WARNINGS') & 0x100 != 0, r('ANA_I2C_STATUS'), r('MACHINE_STATE'))
    if now != last:
        print('%6.1f s  WARNINGS bit 8 %d  ANA_I2C_STATUS %d  MACHINE_STATE %d  CRASH_COUNT %d'
              % (time.time() - t0, now[0], now[1], now[2], r('CRASH_COUNT')), flush=True)
        last = now
    time.sleep(0.5)
print('before Reset: WARNINGS 0x%X, ANA_I2C_STATUS %d' % (r('WARNINGS'), r('ANA_I2C_STATUS')))
tx(5, 0); print('command 5 (Reset): status', tx(0, 5)[0]); time.sleep(0.5)
print('after Reset: WARNINGS 0x%X, ANA_I2C_STATUS %d, MACHINE_STATE %d, CRASH_COUNT %d'
      % (r('WARNINGS'), r('ANA_I2C_STATUS'), r('MACHINE_STATE'), r('CRASH_COUNT')))
