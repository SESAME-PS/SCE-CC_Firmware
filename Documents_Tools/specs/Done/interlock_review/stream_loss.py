"""stream_loss.py FILE.bin [OUT.csv] : the loop at 48 kHz around an ANA board loss. FILE.bin comes from
ds_stream.py stream 1 --mask 0xC300 --out (VIN, VOUT, DUTY, FLAGS). It finds the last frame with the loop on
and prints the frames around it; OUT.csv gets 20 ms before and 5 ms after it."""
import struct, sys
d = open(sys.argv[1], 'rb').read(); p, rows, idx = 0, [], []
while p + 2 <= len(d):
    n, = struct.unpack_from('<H', d, p); b = d[p + 2:p + 2 + n]; p += 2 + n
    if len(b) < n: break
    nf, = struct.unpack_from('<H', b, 16); i0, = struct.unpack_from('<Q', b, 22 - 0) if False else (struct.unpack_from('<BBHIHHIQI', b, 8)[7],)
    nf = struct.unpack_from('<BBHIHHIQI', b, 8)[5]
    for k in range(nf):
        rows.append(struct.unpack_from('<fffI', b, 36 + 16 * k)); idx.append(i0 + k)
base = rows[0][1]
print(len(rows), 'frames; first', rows[0], 'flags seen', sorted({r[3] for r in rows})[:20])
# the last frame of the regulated state (1.0 V within 5 mV, the loop on), then the change
on = [i for i, r in enumerate(rows) if abs(r[1] - 1.0) < 0.005 and abs(r[0] - 6.0) < 0.05 and r[2] > 0.1]
s = on[-1] + 1 if on else None
if s is None: sys.exit('no change found')
end = next((i for i in range(s, len(rows) - 480) if all(rows[j][2] == rows[i][2] for j in range(i, i + 480))), len(rows) - 1)
print('first change at frame', s, '; duty constant from', end, '= %.3f ms later' % ((idx[end] - idx[s]) / 48.0))
print('largest VOUT %.3f V, largest duty %.4f, lowest VIN %.3f V in this time'
      % (max(r[1] for r in rows[s:end + 1]), max(r[2] for r in rows[s:end + 1]), min(r[0] for r in rows[s:end + 1])))
step = max(1, (end - s) // 40)
for i in list(range(max(0, s - 3), min(s + 12, end))) + list(range(s + 12, end + 3, step)):
    if i < len(rows): print('%9.3f ms  VIN %8.4f  VOUT %8.4f  DUTY %.4f  FLAGS 0x%X' % ((idx[i] - idx[s]) / 48.0, *rows[i]))
gaps = [(i, idx[i] - idx[i - 1]) for i in range(1, len(idx)) if idx[i] - idx[i - 1] != 1]
print('index gaps:', gaps[:5])
if len(sys.argv) > 2:
    with open(sys.argv[2], 'w') as f:
        f.write('ms,VIN,VOUT,DUTY,FLAGS\n')
        for i in range(max(0, s - 960), min(len(rows), end + 240)):
            f.write('%.4f,%.5f,%.5f,%.5f,%d\n' % ((idx[i] - idx[s]) / 48.0, *rows[i]))
