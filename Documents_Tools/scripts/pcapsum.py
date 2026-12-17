#!/usr/bin/env python3
"""pcapsum.py FILE [FROM] [TO] : list the packets of a tcpdump capture (Ethernet, IPv4, TCP/ICMP/ARP).
FROM and TO are HH:MM:SS (local time) to limit the list."""
import struct, sys, time
f = open(sys.argv[1], "rb"); g = f.read(24)
le = g[:4] == b"\xd4\xc3\xb2\xa1"; E = "<" if le else ">"
t_from = sys.argv[2] if len(sys.argv) > 2 else "00:00:00"; t_to = sys.argv[3] if len(sys.argv) > 3 else "99"
FL = "FSRPAU"
while True:
    h = f.read(16)
    if len(h) < 16: break
    ts, us, incl, orig = struct.unpack(E + "IIII", h); d = f.read(incl)
    tl = time.strftime("%H:%M:%S", time.localtime(ts))
    if not (t_from <= tl <= t_to): continue
    et = struct.unpack(">H", d[12:14])[0]; src_mac = d[6:12].hex(":"); dst_mac = d[0:6].hex(":")
    line = f"{tl}.{us//1000:03d} "
    if et == 0x0806:
        op = struct.unpack(">H", d[20:22])[0]
        line += f"ARP {'req' if op == 1 else 'rep'} {'.'.join(map(str, d[28:32]))} -> {'.'.join(map(str, d[38:42]))} (eth {src_mac}->{dst_mac})"
    elif et == 0x0800:
        ihl = (d[14] & 15) * 4; proto = d[23]; s = '.'.join(map(str, d[26:30])); t = '.'.join(map(str, d[30:34]))
        totlen = struct.unpack(">H", d[16:18])[0]; p = 14 + ihl
        if proto == 6:
            sp, dp, seq, ack = struct.unpack(">HHII", d[p:p+12]); off = (d[p+12] >> 4) * 4; fl = d[p+13]
            win = struct.unpack(">H", d[p+14:p+16])[0]; ln = totlen - ihl - off
            flags = "".join(c for i, c in enumerate(FL) if fl & (1 << i))
            line += f"TCP {s}:{sp} -> {t}:{dp} [{flags}] seq {seq} ack {ack} win {win} len {ln} (eth dst {dst_mac})"
        elif proto == 1:
            line += f"ICMP type {d[p]} {s} -> {t}"
        else:
            line += f"IP proto {proto} {s} -> {t}"
    else:
        line += f"ethertype {et:04x}"
    print(line)
