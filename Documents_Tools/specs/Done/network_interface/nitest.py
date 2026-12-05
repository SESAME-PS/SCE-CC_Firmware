#!/usr/bin/env python3
"""nitest.py MODE [ARGS] : tests of the network_interface spec (section 6).

Needs the NI_TEST firmware (CLI NET:STAT and NET:FAULT). The counters are read
over the USB console (con.py in this folder), so the reads add no network traffic.
Board 10.1.22.208, host 10.1.22.101 on IFACE (default enp0s31f6).

Modes (R = raw packets: run with sudo, or give python CAP_NET_RAW):
  stat [CLR]          print NET:STAT (CLR clears the counters after the read).
  csum         R  T2  datastream UDP request (2011) with a bad UDP checksum, the same with a
                      bad IP header checksum, and a TCP SYN (2009) with a bad TCP checksum.
                      Then the same three with good checksums, as a control.
  frag         R  T3  (a) a datastream UDP request in two IP fragments; (b) a request to the
                      board MAC address, but for IP 10.1.22.250.
  mcast           T4  N UDP packets to 239.1.2.3; compare the RX multicast count, and read MACPFR.
  fault NAME      T5  NET:FAULT NAME (FBE or MAC); then ping, datastream UDP and TCP for 30 s.
  txwait [MS]     T12 ping every 10 ms; NET:FAULT TXHOLD MS (default 1000); max wait and lost pings.
  burst [N]       T13 bursts of 20 back-to-back UDP requests, N times; NET:FAULT RBU 3000; read
                      the RBU and missed-frame counts.
  txfail [N]      T21 NET:FAULT TXFAIL N (default 20): the next N sends act as failed while the host
                      pings; the free buffer count must not fall.
  mutex [MS]      T22 ping every 10 ms; NET:FAULT MUTEX MS (default 500) holds the TX mutex; then
                      read the free TX descriptor count when idle (16 if nothing leaked).
  pull [N]        T1/T7 N cable pulls under traffic (one UDP request each ms, and a 1400 B ping
                      every 5 ms until each pull). "pull N hold": NET:FAULT TXHOLD 30000 before
                      each pull (the stronger T1). The script says when
                      to pull and connect the cable, and records the driver state after each return.
"""
import os, re, socket, struct, subprocess, sys, threading, time

HERE = os.path.dirname(os.path.abspath(__file__))
BOARD_IP, HOST_IP = "10.1.22.208", "10.1.22.101"
IFACE = os.environ.get("IFACE", "enp0s31f6")
OTHER_IP = "10.1.22.250"
DS_UDP, DS_TCP = 2011, 2009


def ts():
    return time.strftime("%H:%M:%S")


def log(*a):
    print(ts(), *a, flush=True)


# ---- board console -------------------------------------------------------------------------
def console(*lines, wait=2.0):
    """Run CLI lines on the USB console; return the text."""
    r = subprocess.run([sys.executable, os.path.join(HERE, "con.py"), "-t", str(wait), *lines],
                       capture_output=True, text=True, timeout=60)
    return r.stdout


def stat(clear=False):
    """NET:STAT as a dict of ints."""
    out = console("NET:STAT CLR" if clear else "NET:STAT")
    d = {}
    for k, v in re.findall(r"(\w+)=(0x[0-9A-Fa-f]+|\d+)", out):
        d[k] = int(v, 0)
    if not d:
        log("NET:STAT gave no values (is this the NI_TEST build?):", out.strip()[:200])
    return d


def diff(a, b, keys):
    return {k: b.get(k, 0) - a.get(k, 0) for k in keys}


# ---- packet helpers ------------------------------------------------------------------------
def csum16(data):
    if len(data) % 2:
        data += b"\0"
    s = sum(struct.unpack(f"!{len(data)//2}H", data))
    while s >> 16:
        s = (s & 0xFFFF) + (s >> 16)
    return (~s) & 0xFFFF


def mac_bytes(m):
    return bytes(int(x, 16) for x in m.split(":"))


def board_mac():
    subprocess.run(["ping", "-c", "1", "-W", "1", BOARD_IP], capture_output=True)
    out = subprocess.run(["ip", "neigh", "show", BOARD_IP], capture_output=True, text=True).stdout
    m = re.search(r"lladdr ([0-9a-f:]{17})", out)
    if not m:
        sys.exit("no ARP entry for the board")
    return mac_bytes(m.group(1))


def host_mac():
    return mac_bytes(open(f"/sys/class/net/{IFACE}/address").read().strip())


def ip_header(src, dst, proto, payload_len, ident=0x1234, flags_frag=0, bad=False):
    h = struct.pack("!BBHHHBBH4s4s", 0x45, 0, 20 + payload_len, ident, flags_frag, 64, proto, 0,
                    socket.inet_aton(src), socket.inet_aton(dst))
    c = csum16(h)
    if bad:
        c ^= 0x5555
    return h[:10] + struct.pack("!H", c) + h[12:]


def udp_segment(src, dst, sport, dport, data, bad=False):
    u = struct.pack("!HHHH", sport, dport, 8 + len(data), 0) + data
    pseudo = socket.inet_aton(src) + socket.inet_aton(dst) + struct.pack("!BBH", 0, 17, len(u))
    c = csum16(pseudo + u) or 0xFFFF
    if bad:
        c ^= 0x5555
    return u[:6] + struct.pack("!H", c) + u[8:]


def tcp_syn(src, dst, sport, dport, bad=False):
    t = struct.pack("!HHIIBBHHH", sport, dport, 0x01020304, 0, 5 << 4, 0x02, 8192, 0, 0)
    pseudo = socket.inet_aton(src) + socket.inet_aton(dst) + struct.pack("!BBH", 0, 6, len(t))
    c = csum16(pseudo + t)
    if bad:
        c ^= 0x5555
    return t[:16] + struct.pack("!H", c) + t[18:]


def ds_request(addr=0):
    return struct.pack("<HHI", 1, addr, 0)


class Raw:
    """Send Ethernet frames and capture the frames that the board sends."""

    def __init__(self):
        try:
            self.s = socket.socket(socket.AF_PACKET, socket.SOCK_RAW, socket.htons(0x0003))
        except PermissionError:
            sys.exit("raw packets need root: run this mode with sudo")
        self.s.bind((IFACE, 0))
        self.dmac, self.smac = board_mac(), host_mac()
        self.frames, self.run = [], True
        threading.Thread(target=self._rx, daemon=True).start()

    def _rx(self):
        self.s.settimeout(0.2)
        while self.run:
            try:
                f = self.s.recv(2048)
            except socket.timeout:
                continue
            if f[6:12] == self.dmac:                    # sent by the board
                self.frames.append((time.time(), f))

    def send_ip(self, ip_packet, dmac=None):
        self.s.send((dmac or self.dmac) + self.smac + b"\x08\x00" + ip_packet)

    def replies(self, since, proto, sport=None, dport=None):
        """Board frames after time since, IPv4 with this protocol and ports."""
        out = []
        for t, f in self.frames:
            if t < since or f[12:14] != b"\x08\x00" or f[23] != proto:
                continue
            ihl = (f[14] & 0x0F) * 4
            sp, dp = struct.unpack("!HH", f[14 + ihl:18 + ihl])
            if (sport is None or sp == sport) and (dport is None or dp == dport):
                out.append(f)
        return out


# ---- modes ---------------------------------------------------------------------------------
KEYS_RX = ["rx", "csum", "csum_pass", "frag_pass", "other_ip_pass"]


def mode_csum():
    raw = Raw()
    a = stat()
    cases = [("UDP bad UDP checksum", "udp", dict(bad_l4=True)),
             ("UDP bad IP header checksum", "udp", dict(bad_ip=True)),
             ("TCP SYN bad TCP checksum", "tcp", dict(bad_l4=True)),
             ("UDP good (control)", "udp", {}),
             ("TCP SYN good (control)", "tcp", {})]
    for i, (name, kind, o) in enumerate(cases):
        sport = 40000 + i
        t0 = time.time()
        if kind == "udp":
            seg = udp_segment(HOST_IP, BOARD_IP, sport, DS_UDP, ds_request(i), o.get("bad_l4", False))
            raw.send_ip(ip_header(HOST_IP, BOARD_IP, 17, len(seg), bad=o.get("bad_ip", False)) + seg)
            time.sleep(0.5)
            got = raw.replies(t0, 17, DS_UDP, sport)
        else:
            seg = tcp_syn(HOST_IP, BOARD_IP, sport, DS_TCP, o.get("bad_l4", False))
            raw.send_ip(ip_header(HOST_IP, BOARD_IP, 6, len(seg)) + seg)
            time.sleep(0.5)
            got = raw.replies(t0, 6, DS_TCP, sport)
        log(f"{name}: board answered {len(got)} frame(s)")
    b = stat()
    log("NET:STAT change:", diff(a, b, KEYS_RX))
    raw.run = False


def mode_frag():
    raw = Raw()
    a = stat()
    # (a) a datastream request in two fragments: 8 bytes of UDP header first, then the data.
    sport = 41000
    seg = udp_segment(HOST_IP, BOARD_IP, sport, DS_UDP, ds_request(5))
    t0 = time.time()
    raw.send_ip(ip_header(HOST_IP, BOARD_IP, 17, 8, ident=0x4242, flags_frag=0x2000) + seg[:8])
    raw.send_ip(ip_header(HOST_IP, BOARD_IP, 17, len(seg) - 8, ident=0x4242, flags_frag=1) + seg[8:])
    time.sleep(0.5)
    log(f"(a) fragments: board answered {len(raw.replies(t0, 17, DS_UDP, sport))} frame(s)")
    m = stat()
    log("(a) NET:STAT change:", diff(a, m, KEYS_RX))
    # (b) a request to the board MAC address, but for another IP address.
    sport = 41001
    seg = udp_segment(HOST_IP, OTHER_IP, sport, DS_UDP, ds_request(6))
    t0 = time.time()
    raw.send_ip(ip_header(HOST_IP, OTHER_IP, 17, len(seg)) + seg)
    time.sleep(0.5)
    log(f"(b) IP {OTHER_IP} to board MAC: board answered {len(raw.replies(t0, 17, DS_UDP, sport))} frame(s)")
    b = stat()
    log("(b) NET:STAT change:", diff(m, b, KEYS_RX))
    raw.run = False


def mode_mcast(n=200):
    a = stat()
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    s.setsockopt(socket.IPPROTO_IP, socket.IP_MULTICAST_TTL, 1)
    s.setsockopt(socket.IPPROTO_IP, socket.IP_MULTICAST_IF, socket.inet_aton(HOST_IP))
    for i in range(n):
        s.sendto(b"nitest multicast %d" % i, ("239.1.2.3", 5000))
        time.sleep(0.002)
    time.sleep(0.5)
    b = stat()
    log(f"sent {n} UDP packets to 239.1.2.3; RX multicast count change {b.get('mc', 0) - a.get('mc', 0)}")
    log(f"MACPFR = 0x{b.get('macpfr', 0):08X}, PM (bit 4) = {(b.get('macpfr', 0) >> 4) & 1}")


def probe_all():
    """Ping, datastream UDP and datastream TCP once; return the three results."""
    p = subprocess.run(["ping", "-c", "1", "-W", "1", BOARD_IP], capture_output=True).returncode == 0
    u = False
    try:
        s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        s.settimeout(0.5)
        s.sendto(ds_request(1), (BOARD_IP, DS_UDP))
        u = len(s.recv(2048)) > 0
    except OSError:
        pass
    t = False
    try:
        c = socket.create_connection((BOARD_IP, DS_TCP), timeout=1)
        c.sendall(ds_request(1))
        c.settimeout(1)
        t = len(c.recv(2048)) > 0
        c.close()
    except OSError:
        pass
    return p, u, t


def mode_fault(name):
    a = stat()
    log("before:", probe_all())
    log(console(f"NET:FAULT {name}").strip())
    end = time.time() + 30
    while time.time() < end:
        log("after:", "ping/udp/tcp =", probe_all())
        time.sleep(3)
    b = stat()
    log("NET:STAT change:", diff(a, b, ["dma_err", "fbe", "mac_err", "hal_fail", "sem_to", "tx"]))
    log("state after:", {k: b.get(k) for k in ["gstate", "dmacsr", "tx_sem", "netbuf", "rx_owned"]})


def mode_txwait(ms=1000):
    stat(clear=True)
    pg = subprocess.Popen(["ping", "-i", "0.01", "-w", "8", BOARD_IP], stdout=subprocess.PIPE, text=True)
    time.sleep(2)
    log(console(f"NET:FAULT TXHOLD {ms}").strip())
    out = pg.communicate()[0]
    b = stat()
    log("ping:", " | ".join(l for l in out.splitlines() if "packets" in l or "rtt" in l))
    log("wait_max_ms =", b.get("wait_max_ms"), " sem_to =", b.get("sem_to"), " mutex_to =", b.get("mutex_to"),
        " tx_sem =", b.get("tx_sem"))


def mode_txfail(n=20):
    a = stat()
    log(console(f"NET:FAULT TXFAIL {n}", wait=0.3).strip())
    r = subprocess.run(["ping", "-c", "100", "-i", "0.02", "-q", BOARD_IP], capture_output=True, text=True).stdout
    time.sleep(1)
    b = stat()
    log("ping:", " | ".join(l for l in r.splitlines() if "packets" in l))
    log("NET:STAT change:", diff(a, b, ["tx", "hal_fail"]), " netbuf", a.get("netbuf"), "->", b.get("netbuf"),
        " tx_sem", a.get("tx_sem"), "->", b.get("tx_sem"))


def mode_mutex(ms=500):
    a = stat()
    pg = subprocess.Popen(["ping", "-i", "0.01", "-w", "6", BOARD_IP], stdout=subprocess.PIPE, text=True)
    time.sleep(1)
    log(console(f"NET:FAULT MUTEX {ms}", wait=ms / 1000 + 0.5).strip())
    out = pg.communicate()[0]
    time.sleep(2)                                      # idle: all sends complete
    b = stat()
    log("ping:", " | ".join(l for l in out.splitlines() if "packets" in l))
    log("NET:STAT change:", diff(a, b, ["tx", "sem_to", "mutex_to"]), " tx_sem when idle =", b.get("tx_sem"),
        " (start", a.get("tx_sem"), ")")


def mode_burst(n=50):
    a = stat()
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    s.settimeout(0.01)
    for _ in range(n):
        for k in range(20):
            s.sendto(ds_request(k), (BOARD_IP, DS_UDP))
        time.sleep(0.05)
        try:
            while True:
                s.recv(2048)
        except OSError:
            pass
    m = stat()
    log(f"{n} bursts of 20: NET:STAT change:", diff(a, m, ["rx", "rbu", "missed", "lost_nobuf", "lost_queue"]),
        "netbuf_min", m.get("netbuf_min"))
    # The console command takes about 0.8 s, so the hold is 3 s and the traffic starts at once.
    log(console("NET:FAULT RBU 3000", wait=0.3).strip())
    for _ in range(100):                               # traffic during the hold
        s.sendto(ds_request(1), (BOARD_IP, DS_UDP))
        time.sleep(0.01)
    time.sleep(3)
    b = stat()
    log("RBU 3000 ms hold: NET:STAT change:", diff(m, b, ["rx", "rbu", "missed", "lost_nobuf"]))
    log("after the hold: ping/udp/tcp =", probe_all())


def mode_pull(n=20, hold=False):
    KEYS = ["netbuf", "tx_sem", "tx_owned", "tx_desc0", "cur_tx", "tail_tx", "dma_tx", "link_down", "link_up",
            "sem_to", "hal_fail"]
    a = stat()
    log("start:", {k: a.get(k) for k in KEYS})
    # Traffic: one datastream UDP request each ms; the board answers each one, so TX is busy.
    # (A background ping stops getting answers after the first pull.) Send errors during a
    # pull are ignored.
    run = [True]
    sent = [0]

    def udp_load():
        u = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        u.setblocking(False)
        while run[0]:
            try:
                u.sendto(ds_request(sent[0] % 96), (BOARD_IP, DS_UDP))
                sent[0] += 1
            except OSError:
                pass
            try:
                while True:
                    u.recv(2048)
            except OSError:
                pass
            time.sleep(0.001)

    th = threading.Thread(target=udp_load, daemon=True)
    th.start()
    try:
        for i in range(1, n + 1):
            # A new 1400 B ping every 5 ms for each pull: with the UDP stream it keeps TX busy.
            pg = subprocess.Popen(["ping", "-q", "-i", "0.005", "-s", "1400", BOARD_IP],
                                  stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
            if hold:
                # Stronger T1: hold the TX-complete processing for 30 s, so that sent frames are
                # still on the TX ring when the link-down code runs.
                log(console("NET:FAULT TXHOLD 30000", wait=0.3).strip())
            log(f"pull {i}/{n}: PULL the cable now" + (" (within 30 s)" if hold else ""))
            down = stat().get("link_down", 0)
            while stat().get("link_down", 0) == down:
                time.sleep(0.5)
            pg.terminate()
            log(f"pull {i}/{n}: link down seen; wait 5 s, then CONNECT the cable")
            time.sleep(5)
            up = stat().get("link_up", 0)
            while stat().get("link_up", 0) == up:
                time.sleep(0.5)
            t_up = time.time()
            # Wait until the board answers ping again (the stack is up), then let TX run 5 s,
            # so that the next pull comes while TX is busy.
            while subprocess.run(["ping", "-c", "1", "-W", "1", BOARD_IP], capture_output=True).returncode != 0:
                if time.time() - t_up > 180:
                    log(f"pull {i}/{n}: no ping 180 s after the link return")
                    break
            log(f"pull {i}/{n}: ping works {time.time() - t_up:.1f} s after the link return")
            time.sleep(5)
            s = stat()
            log(f"pull {i}/{n}: after return:", {k: s.get(k) for k in KEYS}, "tx", s.get("tx"))
    finally:
        run[0] = False
        th.join(1)
    time.sleep(2)
    b = stat()
    log("end (idle):", {k: b.get(k) for k in KEYS}, "tx", b.get("tx"))
    log(f"UDP requests sent during the test: {sent[0]}")
    r = subprocess.run(["ping", "-c", "1000", "-i", "0.01", "-q", BOARD_IP], capture_output=True, text=True).stdout
    log("1000 pings after the test:", " | ".join(l for l in r.splitlines() if "packets" in l))


if __name__ == "__main__":
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    m, args = sys.argv[1], sys.argv[2:]
    if m == "stat":
        print(console("NET:STAT CLR" if args[:1] == ["CLR"] else "NET:STAT"))
    elif m == "csum":
        mode_csum()
    elif m == "frag":
        mode_frag()
    elif m == "mcast":
        mode_mcast(int(args[0]) if args else 200)
    elif m == "fault":
        mode_fault(args[0])
    elif m == "txwait":
        mode_txwait(int(args[0]) if args else 1000)
    elif m == "burst":
        mode_burst(int(args[0]) if args else 50)
    elif m == "txfail":
        mode_txfail(int(args[0]) if args else 20)
    elif m == "mutex":
        mode_mutex(int(args[0]) if args else 500)
    elif m == "pull":
        mode_pull(int(args[0]) if args and args[0].isdigit() else 20, "hold" in args)
    else:
        sys.exit(__doc__)
