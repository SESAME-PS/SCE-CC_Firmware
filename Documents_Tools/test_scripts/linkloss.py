#!/usr/bin/env python3
"""linkloss.py MODE ... : does the board see each loss of the Ethernet link, and only the real ones?
(spec link_loss_detection). The Ethernet cable must go directly from the board to this host.

    pulls [--times 3,6,10,14] [--reps 5] [--traffic on|off] [--settle S] [--hand]
        Link losses of the given times [s]. Without --hand the script makes them: it switches the
        Ethernet PHY of the board off and on (power-down bit of BMCR) through the J-Link or the ST-LINK, with no halt.
        The link needs 2 to 5 s to return, so the real time (column "out") is not exactly the given time.
        With --hand, the user pulls the cable (--reps pulls; the time is measured).
        --traffic on: one UDP register read every 5 ms and one TCP connection (port 22009) that stays open.
        Pass: each loss gives exactly one "link down" event, while the link is out.
    quiet SECONDS       No traffic from this script. Pass: no "link down" event.
    boots N [SECONDS]   N resets (J-Link), then SECONDS (default 25) with no traffic. Pass: no event.
    state               Print the counters and the LED1 periods.

Options for all modes: --elf FILE (the CM4 ELF of the build that is on the board; default: this repository).
The times come from the host carrier (/sys/class/net/IF/carrier) and from the driver counters in RAM (SWD,
every 10-20 ms), so the measurement puts no traffic on the network. Records: logs/linkloss_<mode>_<date>.log
in the current folder.
CAUTION: the debugger adds some milliseconds to the RTC. Do not run it during an RTC rate test.
"""
import argparse, atexit, glob, os, re, socket, struct, subprocess, sys, threading, time
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "scripts"))
import board_ports  # noqa: E402

HERE = os.path.dirname(os.path.abspath(__file__))
IP = os.environ.get("DS_BOARD_IP", "10.1.22.208")
ROOT = os.path.join(HERE, "..", "..")
MDIOAR, MDIODR = 0x40028200, 0x40028204      # ETH MACMDIOAR, MACMDIODR
BMCR_POWER_DOWN = 0x0800
READ = struct.pack("<HHI", 1, 0, 0)          # datastream: read register 0
T0 = time.monotonic()
now = time.monotonic


def tool(pattern):
    found = sorted(glob.glob("/opt/st/stm32cubeide_*/plugins/" + pattern))
    if not found:
        sys.exit("not found: " + pattern)
    return found[-1]


class Jlink:
    """One JLinkExe session on the M4 access port, no halt. One command at a time."""
    LINE = re.compile(r"^(?:J-Link>)?([0-9A-F]{8}) = ((?:[0-9A-F]{8} ?)+)")

    def __init__(self):
        exe = tool("com.st.stm32cube.ide.mcu.externaltools.jlink.linux64_*/tools/bin/JLinkExe")
        self.p = subprocess.Popen([exe, "-NoGui", "1", "-device", "STM32H747XI_M4", "-if", "SWD", "-speed", "4000",
                                   "-autoconnect", "1"], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                                  stderr=subprocess.STDOUT, text=True, bufsize=1)
        self.lock = threading.RLock()
        atexit.register(self.close)

    def send(self, text):
        self.p.stdin.write(text + "\n")
        self.p.stdin.flush()

    def read(self, addr, n=1):
        with self.lock:
            self.send(f"mem32 0x{addr:08X} {n}")
            words = []
            while len(words) < n:
                line = self.p.stdout.readline()
                if not line:
                    sys.exit("JLinkExe stopped")
                m = self.LINE.match(line.strip())
                if m and addr <= int(m.group(1), 16) < addr + 4 * n:
                    words += [int(w, 16) for w in m.group(2).split()]
            return words

    def write(self, addr, value):
        with self.lock:
            self.send(f"w4 0x{addr:08X} 0x{value:08X}")

    def mdio(self, reg, value=None):
        """Read or write one PHY register. The PHY address is the one that the firmware used last."""
        with self.lock:
            ar = self.read(MDIOAR)[0]
            while ar & 1:                                       # the firmware uses the bus
                ar = self.read(MDIOAR)[0]
            ar = (ar & ~((0x1F << 16) | 0xC)) | (reg << 16)
            if value is not None:
                self.write(MDIODR, value)
            self.write(MDIOAR, ar | (0xC if value is None else 0x4) | 1)
            while self.read(MDIOAR)[0] & 1:
                pass
            return self.read(MDIODR)[0] & 0xFFFF

    def close(self):
        # End the session with "exit": JLinkExe leaves the core halted when it only loses its input.
        # Do not wait for the lock without a limit: a thread that stopped at the end of Python can hold it.
        self.lock.acquire(timeout=3)
        self.send("exit")
        self.p.wait(10)

    def uid(self):
        return "not read"                       # this session uses the CM4 access port, which cannot read it

    def reset(self):
        with self.lock:
            self.send("r")
            self.send("g")


class Stlink(Jlink):
    """The same access through an ST-LINK: OpenOCD on the M4 access port as plain memory, so no core stops."""
    CONFIG = ("transport select dapdirect_swd; adapter speed 4000; source [find target/swj-dp.tcl]; "
              "swj_newdap h7 cpu -expected-id 0x6ba02477; dap create h7.dap -chain-position h7.cpu; "
              "target create h7.m4 mem_ap -dap h7.dap -ap-num 3; "
              "target create h7.axi mem_ap -dap h7.dap -ap-num 0; reset_config none; "
              "gdb_port disabled; telnet_port disabled; tcl_port 6672; init")

    def __init__(self):
        exe = tool("com.st.stm32cube.ide.mcu.externaltools.openocd.linux64_*/tools/bin/openocd")
        scripts = tool("com.st.stm32cube.ide.mcu.debug.openocd_*/resources/openocd/st_scripts")
        self.p = subprocess.Popen([exe, "-s", scripts, "-f", "interface/stlink-dap.cfg", "-c", self.CONFIG],
                                  stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        self.lock = threading.RLock()
        atexit.register(self.close)
        for _ in range(50):
            try:
                self.s = socket.create_connection(("127.0.0.1", 6672), 5)
                return
            except OSError:
                if self.p.poll() is not None:
                    break
                time.sleep(0.1)
        sys.exit("OpenOCD does not start: is the ST-LINK connected and free?")

    def send(self, text):
        """One command, and its reply."""
        with self.lock:
            self.s.sendall(text.encode() + b"\x1a")
            d = b""
            while not d.endswith(b"\x1a"):
                part = self.s.recv(4096)
                if not part:
                    sys.exit("OpenOCD stopped")
                d += part
            return d[:-1].decode()

    def read(self, addr, n=1):
        return [int(w, 0) for w in self.send(f"h7.m4 read_memory 0x{addr:08X} 32 {n}").split()]

    def write(self, addr, value):
        self.send(f"h7.m4 write_memory 0x{addr:08X} 32 0x{value:08X}")

    def uid(self):
        """The MCU UID. Only the CM7 access port can read it."""
        return " ".join(f"{int(w, 0):08X}" for w in self.send("h7.axi read_memory 0x1FF1E800 32 3").split())

    def close(self):
        if self.p.poll() is None:
            self.p.terminate()
            self.p.wait(10)

    def reset(self):
        sys.exit("the reset (boots) needs the J-Link")


def swd():
    """The connected probe: the J-Link when there is one (USB vendor 1366), else the ST-LINK."""
    vendors = [open(f).read().strip() for f in glob.glob("/sys/bus/usb/devices/*/idVendor")]
    return Jlink() if "1366" in vendors else Stlink()


class Board:
    """The driver counters and the LED1 periods, read from RAM."""

    def __init__(self, elf):
        nm = tool("com.st.stm32cube.ide.mcu.externaltools.gnu-tools-for-stm32.14.3*/tools/bin/arm-none-eabi-nm")
        sym = {}
        for line in subprocess.run([nm, elf], capture_output=True, text=True, check=True).stdout.splitlines():
            f = line.split()
            if len(f) == 3:
                sym[f[2]] = int(f[0], 16)
        # The field order comes from the header, so a new counter does not break this script.
        text = open(os.path.join(ROOT, "CM4", "application", "header", "eth_counters.h")).read()
        self.names = re.findall(r"^\s+uint32_t (\w+);", text, re.M)
        self.cnt, self.led, self.tick = sym["xEthCnt"], sym["LED_delay"], sym["uwTick"]
        self.j = swd()

    def counters(self):
        return dict(zip(self.names, self.j.read(self.cnt, len(self.names))))

    def led1(self):
        return self.j.read(self.led, 2)


class Watch(threading.Thread):
    """Record each change of the host carrier and of the board counters link_down and link_up."""

    def __init__(self, board, carrier_file):
        super().__init__(daemon=True)
        self.b, self.f, self.events, self.stop = board, carrier_file, [], False
        self.carrier = self.read_carrier()
        self.last = board.counters()
        self.rx_time, self.rx_gap = now(), 0.0
        threading.Thread(target=self.poll_carrier, daemon=True).start()

    def read_carrier(self):
        try:
            return int(open(self.f).read())
        except OSError:
            return 0

    def poll_carrier(self):
        while not self.stop:
            c = self.read_carrier()
            if c != self.carrier:
                self.carrier = c
                self.events.append((now(), "carrier up" if c else "carrier down"))
            time.sleep(0.005)

    def run(self):
        while not self.stop:
            c = self.b.counters()
            t = now()
            for k, name in (("link_down", "board link down"), ("link_up", "board link up")):
                for _ in range((c[k] - self.last[k]) if c[k] >= self.last[k] else 0):
                    self.events.append((t, name))
            if c["rx_frames"] != self.last["rx_frames"]:
                self.rx_time = t
            self.rx_gap = max(self.rx_gap, t - self.rx_time)    # longest time with no received frame
            self.last = c
            time.sleep(0.01)

    def wait(self, name, since, limit):
        end = now() + limit
        while now() < end:
            for t, n in list(self.events):
                if n == name and t >= since:
                    return t
            time.sleep(0.005)
        return None


class Traffic(threading.Thread):
    """UDP register reads every 5 ms, and one TCP connection on port 22009 with one read every 0.5 s."""

    def __init__(self):
        super().__init__(daemon=True)
        self.stop, self.udp, self.tcp, self.tcp_error = False, [], [], None
        self.s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.s.settimeout(0.2)
        self.c = socket.create_connection((IP, board_ports.DS_TCP), 3)
        self.c.settimeout(40)
        for f in (self.udp_rx, self.tcp_run):
            threading.Thread(target=f, daemon=True).start()

    def run(self):
        while not self.stop:
            try:
                self.s.sendto(READ, (IP, board_ports.DS_UDP))
            except OSError:
                pass                                            # the link is down: go on
            time.sleep(0.005)

    def udp_rx(self):
        while not self.stop:
            try:
                self.s.recv(64)
                self.udp.append(now())
            except OSError:
                pass

    def tcp_run(self):
        try:
            while not self.stop:
                self.c.sendall(READ)
                if len(self.c.recv(8)) == 0:
                    raise OSError("closed by the board")
                self.tcp.append(now())
                time.sleep(0.5)
        except OSError as e:
            if not self.stop:
                self.tcp_error = str(e)

    @staticmethod
    def after(times, t):
        return next((x for x in list(times) if x >= t), None)

    def close(self):
        self.stop = True
        time.sleep(0.05)
        self.c.close()


class Log:
    def __init__(self, mode, args):
        os.makedirs("logs", exist_ok=True)
        self.name = f"logs/linkloss_{mode}_{time.strftime('%Y-%m-%d_%H%M%S')}.log"
        self.f = open(self.name, "w")
        self(f"# linkloss.py {' '.join(sys.argv[1:])}  {time.strftime('%Y-%m-%dT%H:%M:%S%z')}")
        self(f"# ELF {os.path.abspath(args.elf)}")

    def __call__(self, text):
        print(text, flush=True)
        self.f.write(text + "\n")
        self.f.flush()


def rel(t, t0):
    return "-" if t is None else f"{t - t0:.2f}"


def pulls(a, b, w, log):
    times = [None] * a.reps if a.hand else [float(x) for x in a.times.split(",") for _ in range(a.reps)]
    settle = a.settle if a.settle is not None else (3.0 if a.traffic == "on" else 17.0)
    bmcr = None
    if not a.hand:
        bmcr = b.j.mdio(0) & ~(BMCR_POWER_DOWN | 0x0200)
        log(f"# PHY BMCR 0x{bmcr:04X}")
        if bmcr in (0, 0xFFFF & ~(BMCR_POWER_DOWN | 0x0200)):
            sys.exit("the PHY register read is not valid")
    log("  n  out[s]  seen[s]  events  late  back: board up  UDP    TCP   (seen from the loss, back from the link return)")
    ok = seen_n = 0
    back = 3.0                                                  # time that the link needs to return [s], measured
    recover = []
    for i, hold in enumerate(times, 1):
        tr = Traffic() if a.traffic == "on" else None
        if tr:
            tr.start()
            time.sleep(1.0)
        else:
            time.sleep((i * 0.37) % 1.0)                        # another phase of the check timer for each loss
        start = now()
        try:
            if a.hand:
                print(f">>> {i}/{a.reps}: PULL the cable, wait, then CONNECT it again", flush=True)
            else:
                b.j.mdio(0, bmcr | BMCR_POWER_DOWN)
            t_out = w.wait("carrier down", start, 3600 if a.hand else 5)
            if t_out is None:
                sys.exit("the host did not see a link loss")
            if not a.hand:
                time.sleep(max(0.3, t_out + hold - back - now()))
                t_on = now()
        finally:
            if not a.hand:
                b.j.mdio(0, bmcr)
        t_in = w.wait("carrier up", t_out, 300 if a.hand else 15)
        if t_in is None:
            sys.exit("the host did not see the link return")
        if not a.hand:
            back = 0.5 * back + 0.5 * (t_in - t_on)
        # The board can negotiate again, so wait until the link has been stable for the settle time.
        while True:
            last = max(t for t, _ in w.events)
            # Host TCP waits longer after each retry: give the open connection up to 20 s to continue.
            tcp_done = tr is None or tr.tcp_error or tr.after(tr.tcp, t_in) or now() - t_in > 20
            if now() - last >= settle and w.carrier and tcp_done:
                break
            time.sleep(0.05)
        ev = [(t, n) for t, n in w.events if t >= t_out]
        downs = [t for t, n in ev if n == "board link down"]
        during = [t for t in downs if t < t_in]
        up = next((t for t, n in ev if n == "board link up"), None)
        u = c = None
        if tr:
            u, c = tr.after(tr.udp, t_in), tr.after(tr.tcp, t_in)
        good = len(downs) == 1 and len(during) == 1
        ok += good
        seen_n += bool(during)
        if u:
            recover.append(u - t_in)
        log(f"{i:3d} {t_in - t_out:7.2f} {rel(during[0], t_out) if during else '  not':>8} {len(downs):7d} {len(downs) - len(during):5d}"
            f" {rel(up, t_in):>15} {rel(u, t_in):>6} {(rel(c, t_in) if tr and not tr.tcp_error else (tr.tcp_error if tr else '-')):>6}"
            f"  {'ok' if good else 'NOT OK'}")
        log("      " + ", ".join(f"{n} {t - t_out:+.2f}" for t, n in ev))
        if tr:
            tr.close()
    if recover:
        log(f"UDP replies after the link return: mean {sum(recover) / len(recover):.2f} s, max {max(recover):.2f} s")
    log(f"LED1 periods {b.led1()} ms")
    log(f"seen during the loss: {seen_n} of {len(times)}; exactly one event: {ok} of {len(times)}")
    return ok == len(times)


def quiet(seconds, w, log, start=None):
    start = start or now()
    w.rx_time, w.rx_gap = now(), 0.0
    time.sleep(max(0.0, start + seconds - now()))
    ev = [(t, n) for t, n in w.events if t >= start]
    downs = sum(n == "board link down" for _, n in ev)
    log(f"{seconds:.0f} s: {downs} link down events; longest time with no received frame {w.rx_gap:.1f} s; "
        + (", ".join(f"{n} {t - start:+.2f}" for t, n in ev) or "no change of the link"))
    return downs == 0


def boots(a, b, w, log):
    good = 0
    for i in range(1, a.n + 1):
        b.j.reset()
        # The start of the new run: the tick is small again.
        end = now() + 10
        while b.j.read(b.tick)[0] > 5000 and now() < end:
            time.sleep(0.05)
        w.last = dict.fromkeys(w.last, 0)
        start = now() - b.j.read(b.tick)[0] / 1000
        time.sleep(max(0.0, start + a.seconds - now()))
        c = b.counters()
        ev = ", ".join(f"{n} {t - start:+.2f}" for t, n in w.events if t >= start)
        good += c["link_down"] == 0
        log(f"boot {i}: link down {c['link_down']}, link up {c['link_up']}, LED1 {b.led1()} ms | {ev}")
    log(f"boots with no false event: {good} of {a.n}")
    return good == a.n


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--elf", default=os.path.join(ROOT, "CM4", "Release_Combined", "SCE-CC_Firmware_CM4.elf"))
    sub = ap.add_subparsers(dest="mode", required=True)
    p = sub.add_parser("pulls")
    p.add_argument("--times", default="3,6,10,14")
    p.add_argument("--reps", type=int, default=5)
    p.add_argument("--traffic", choices=("on", "off"), default="on")
    p.add_argument("--settle", type=float)
    p.add_argument("--hand", action="store_true")
    p = sub.add_parser("quiet")
    p.add_argument("seconds", type=float)
    p = sub.add_parser("boots")
    p.add_argument("n", type=int)
    p.add_argument("seconds", type=float, nargs="?", default=25.0)
    sub.add_parser("state")
    a = ap.parse_args()

    route = subprocess.run(["ip", "route", "get", IP], capture_output=True, text=True).stdout
    dev = re.search(r" dev (\S+)", route)
    b = Board(a.elf)
    t1 = b.j.read(b.tick)[0]
    time.sleep(0.1)
    if b.j.read(b.tick)[0] == t1:
        sys.exit(f"the CM4 does not run (uwTick stays {t1} ms)")
    if a.mode == "state":
        print(b.counters(), "LED1", b.led1())
        return 0
    log = Log(a.mode, a)
    w = Watch(b, f"/sys/class/net/{dev.group(1)}/carrier")
    w.start()
    log(f"# start: link down {w.last['link_down']}, link up {w.last['link_up']}, carrier {w.carrier}, uptime {b.j.read(b.tick)[0] / 1000:.1f} s")
    if a.mode == "pulls":
        ok = pulls(a, b, w, log)
    elif a.mode == "quiet":
        ok = quiet(a.seconds, w, log)
    else:
        ok = boots(a, b, w, log)
    w.stop = True
    w.join(3)                                                   # it must not hold the J-Link lock at the exit
    log("RESULT " + ("PASS" if ok else "FAIL"))
    print("record:", log.name)
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
