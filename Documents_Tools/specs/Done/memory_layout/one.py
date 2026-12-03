import socket, struct, time, sys, subprocess
IP = "10.1.22.208"; mode = sys.argv[1]; end = time.time() + 20; n = 0; rx = 0
REQ = b"".join(struct.pack("<HHI", 1, a, 0) for a in range(96))
if mode == "tcp":
    s = socket.create_connection((IP, 2009), timeout=3)
    while time.time() < end:
        s.sendall(REQ); got = 0
        while got < len(REQ): got += len(s.recv(len(REQ) - got))
        n += 96
    print("tcp reads", n, "per s", n / 20)
elif mode == "tcp1":   # one request, wait for the reply
    s = socket.create_connection((IP, 2009), timeout=3)
    while time.time() < end:
        s.sendall(REQ[:8]); s.recv(8); n += 1
    print("tcp single reads", n, "per s", n / 20)
elif mode == "udp":
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM); s.settimeout(0.05)
    while time.time() < end:
        for a in range(96): s.sendto(struct.pack("<HHI", 1, a, 0), (IP, 2011)); n += 1
        try:
            while True: s.recv(64); rx += 1
        except socket.timeout: pass
        time.sleep(0.1)
    print("udp tx", n, "rx", rx)
elif mode == "ping":
    print(subprocess.run(["ping", "-q", "-i", "0.005", "-s", "1400", "-w", "20", IP], capture_output=True, text=True).stdout.splitlines()[-2])
