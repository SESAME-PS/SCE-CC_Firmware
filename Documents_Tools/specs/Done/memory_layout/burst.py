import socket, struct, time, sys
IP = "10.1.22.208"; B = int(sys.argv[1]); gap = float(sys.argv[2]); end = time.time() + 20; n = rx = 0
s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM); s.settimeout(0.05)
while time.time() < end:
    for a in range(B): s.sendto(struct.pack("<HHI", 1, a % 96, 0), (IP, 2011)); n += 1
    try:
        while True: s.recv(64); rx += 1
    except socket.timeout: pass
    time.sleep(gap)
print(f"burst {B}: tx {n} rx {rx} ({n/20:.0f} pkt/s)")
