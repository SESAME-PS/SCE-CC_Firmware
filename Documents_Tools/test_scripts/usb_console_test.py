#!/usr/bin/env python3
"""usb_console_test.py PART [ARG ...] : tests of the USB console and the TCP console (spec usb_console).

    lines              T7   lines of 59, 60, 61 and 200 characters on both consoles
    packets [N]        T8   N different commands on the USB console, each line in one write (default 200); then the same with CR LF and with LF
    both [SECONDS]     T5   `help` and other commands on both consoles at the same time, each answer compared (default 300)
    lost [N]           T6   the TCP client leaves in the middle of `help`, N times (default 50); USB commands between
    empty [SECONDS]    T1   empty lines at random times, with a check that the console answers (default 600)
    stall [SECONDS]    T9   the host has the USB port open and does not read (default 60); the TCP console is examined
    stalltcp           T9   a TCP client sends 60 times `help` and does not read; the USB console is examined
    hold               T2   test build with USB_CONSOLE_TEST 1: one console holds the locks for 10 s, and the other one sends a command
    busy               T11  the same test build: lines with CR, LF and CR LF arrive while the TCP console holds the locks; no line is lost
    reset [N]          T3   N times FW:RESET (default 20): the time from the USB enumeration to the first answer
    flash N HEX [BIN]  T3   N flashes with the J-Link. With BIN (the image of 0x08100000) the flashes alternate BIN and HEX; HEX is the last
    power [N]          T3   N power cycles by a person (default 10)
    resume [N]         T10  N times USB suspend and resume by the host. It prints the command that a person must run as root

Only commands that read, and CONTROL with FW:RESET (reset). No Save, no output. Records in logs/ of the current folder.
Close each other program on the USB port and on TCP 22008 (also the poll of the dashboard: [nopoll])."""
import glob, os, random, re, select, socket, statistics, subprocess, sys, termios, threading, time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "scripts"))
import board_ports  # noqa: E402

IP = os.environ.get("DS_BOARD_IP", "10.1.22.208")
BYID = "/dev/serial/by-id/usb-STMicroelectronics_SCE2-CC_*-if00"
BAD, LONG, BUSY = "not recognised", "too long", "console busy"
if len(sys.argv) < 2 or sys.argv[1] not in ("lines", "packets", "both", "lost", "empty", "stall", "stalltcp", "hold", "busy", "reset", "flash", "power", "resume"):
    sys.exit(__doc__)
PART, ARGS = sys.argv[1], sys.argv[2:]
os.makedirs("logs", exist_ok=True)
LOG = open(f"logs/usb_{PART}_{time.strftime('%Y%m%d_%H%M%S')}.txt", "w")
fails = 0


def say(*a):
    line = time.strftime("%H:%M:%S ") + " ".join(str(x) for x in a)
    print(line, flush=True)
    LOG.write(line + "\n")
    LOG.flush()


def check(ok, text):
    global fails
    fails += not ok
    say("PASS" if ok else "FAIL", text)


def clean(b):
    return re.sub(r"\x1b\[[0-9;]*[A-Za-z]", "", b.decode(errors="replace")).replace("\r", "")


def port_name():
    return os.environ.get("DS_CONSOLE") or next(iter(glob.glob(BYID)), None)


class Usb:
    def __init__(self):
        self.fd = os.open(port_name() or "no-usb-port", os.O_RDWR | os.O_NOCTTY | os.O_NONBLOCK)
        a = termios.tcgetattr(self.fd)
        a[0] = a[1] = a[3] = 0
        a[2] = termios.CS8 | termios.CREAD | termios.CLOCAL
        a[4] = a[5] = termios.B115200
        termios.tcsetattr(self.fd, termios.TCSANOW, a)

    def close(self):
        os.close(self.fd)

    def read(self, quiet=0.25, longest=5.0):
        """All bytes until the port is quiet."""
        out, end = b"", time.time() + longest
        while time.time() < end and select.select([self.fd], [], [], quiet)[0]:
            try:
                out += os.read(self.fd, 65536)
            except BlockingIOError:
                pass
        return out

    def keys(self, data):
        """One character in each packet, as a person or con.py."""
        for c in data:
            os.write(self.fd, bytes([c]))
            time.sleep(0.01)

    def ask(self, line, packet=False, end=b"\r", quiet=0.25, longest=5.0):
        data = line.encode() + end
        os.write(self.fd, data) if packet else self.keys(data)
        return clean(self.read(quiet, longest))

    def page_on(self):
        return b"Number of tasks" in self.read(quiet=1.6, longest=2.5)

    def page_off(self):
        for _ in range(4):
            if not self.page_on():
                return True
            self.keys(b"\r")
            self.read(quiet=0.2, longest=0.5)     # the end of a page that the board sent before the empty line
        return not self.page_on()


class Tcp:
    def __init__(self):
        self.s = socket.create_connection((IP, board_ports.CONSOLE), timeout=5)
        self.read(0.4)

    def read(self, quiet=0.25, longest=5.0):
        out, end = b"", time.time() + longest
        while time.time() < end and select.select([self.s], [], [], quiet)[0]:
            d = self.s.recv(65536)
            if not d:
                break
            out += d
        return out

    def ask(self, line, quiet=0.25, longest=5.0):
        self.s.sendall(line.encode() + b"\r\n")
        return clean(self.read(quiet, longest))

    def close(self):
        self.s.close()


def body(reply, line):
    """The reply of the USB console without the echo of the line."""
    return reply[len(line):].strip("\n") if reply.startswith(line) else reply.strip("\n")


def crashes():
    t = Tcp()
    m = re.search(r"crash log: (\d+)", t.ask("FW:CRASH", longest=3))
    t.close()
    return int(m[1]) if m else None


def lines():
    u, t = Usb(), Tcp()
    check(u.page_off(), "the live page is off")
    for n in (59, 60, 61, 200):
        for kind, line in (("one word", "x" * n), ("REG:R and spaces", "REG:R" + " " * (n - 8) + "0 i")):
            for name, r in (("USB", body(u.ask(line), line[:n])), ("TCP", t.ask(line).strip("\n"))):
                say(f"  {name} {n:3d} {kind}: {r[-110:]!r}")
                want = (LONG in r) if n > 59 else ((BAD in r) if kind == "one word" else r.strip().isdigit())
                check(want, f"{name} {n} characters, {kind}: " + ("refused with a message" if n > 59 else "correct answer"))
    check(body(u.ask("REG:R 0 i"), "REG:R 0 i").isdigit(), "USB: the next line is correct")
    u.close(), t.close()


def packets():
    n = int(ARGS[0]) if ARGS else 200
    u, t = Usb(), Tcp()
    check(u.page_off(), "the live page is off")
    first = {i: t.ask(f"REG:R {i} i", quiet=0.05).strip() for i in range(200)}
    time.sleep(3)
    regs = [(i, v) for i, v in first.items()      # registers that do not change, for example no time register
            if v.lstrip("-").isdigit() and v == t.ask(f"REG:R {i} i", quiet=0.05).strip()][:n]
    while len(regs) < n:
        regs.append(regs[len(regs) % 50])
    say(f"{len(set(regs))} different registers")
    for name, end in (("CR", b"\r"), ("CR LF", b"\r\n"), ("LF", b"\n")):
        good, first = 0, None
        for i, v in regs:
            line = f"REG:R {i} i"
            r = u.ask(line, packet=True, end=end, quiet=0.1, longest=1.0)
            if body(r, line) == v:
                good += 1
            elif first is None:
                first = (line, v, r[:80])
        check(good == n, f"{good} of {n} correct answers, each line with {name} in one write" + (f"; first bad: {first}" if first else ""))
        u.keys(b"\x7f" * 70)                      # remove a part of a line
        u.read()
        check(not u.page_on(), f"{name}: the live page is still off")
        check(u.page_off(), "the live page is off")
    for keys, on in ((b"\n", True), (b"\n", False), (b"\n\n", False)):
        u.keys(keys)
        u.read(quiet=0.2, longest=0.5)
        check(u.page_on() == on, f"{len(keys)} empty line(s) with LF: the live page is {'on' if on else 'off'}")
    paste = "".join(f"REG:R {i} i\r\n" for i, _ in regs).encode()
    left, got = paste, b""                        # all lines in one paste: more than the input buffer of the board
    while left:
        if select.select([], [u.fd], [], 5)[1]:
            left = left[os.write(u.fd, left):]
        got += u.read(quiet=0.0)
    got = clean(got + u.read(quiet=0.5, longest=20))
    answers = re.findall(r"^-?\d+$", got, re.M)
    check(answers == [v for _, v in regs], f"one paste of {len(paste)} bytes: {len(answers)} of {n} answers, all correct and in sequence")
    u.close(), t.close()


def both():
    seconds = float(ARGS[0]) if ARGS else 300.0
    u, t = Usb(), Tcp()
    check(u.page_off(), "the live page is off")
    words = ["help", "PARS:LIST", "REG:R 0 i", "no-such-command"]
    ref = {}
    for w in words:
        a, b = body(u.ask(w), w), t.ask(w).strip("\n")
        ref["USB", w], ref["TCP", w] = a, b
        say(f"  reference {w}: USB {len(a)}, TCP {len(b)} characters, equal: {a == b}")
    count = {k: [0, 0, 0] for k in ("USB", "TCP")}   # good, busy, wrong
    end, before = time.time() + seconds, crashes_on(t)

    def run(name, ask):
        rnd = random.Random(name)
        while time.time() < end:
            w = rnd.choice(["help", "help"] + words)
            try:
                r = ask(w)
            except OSError as e:
                say(f"  {name}: {e}")
                count[name][2] += 1
                return
            kind = 0 if r == ref[name, w] else 1 if BUSY in r.lower() and len(r) < 200 else 2
            count[name][kind] += 1
            if kind == 2 and count[name][2] <= 5:
                k = next((i for i, (x, y) in enumerate(zip(r, ref[name, w])) if x != y), min(len(r), len(ref[name, w])))
                say(f"  {name} `{w}`: {len(r)} characters for {len(ref[name, w])}, first difference at {k}: {r[max(0, k - 30):k + 60]!r}")

    th = [threading.Thread(target=run, args=("USB", lambda w: body(u.ask(w), w))),
          threading.Thread(target=run, args=("TCP", lambda w: t.ask(w).strip("\n")))]
    [x.start() for x in th], [x.join() for x in th]
    for name, (good, busy, wrong) in count.items():
        check(wrong == 0 and good > 0, f"{name}: {good} correct, {busy} busy, {wrong} wrong answers in {seconds:.0f} s")
    u.close(), t.close()
    check(crashes() == before, f"no new crash record ({before})")


def crashes_on(t):
    m = re.search(r"crash log: (\d+)", t.ask("FW:CRASH", longest=3))
    return int(m[1]) if m else None


def lost():
    n = int(ARGS[0]) if ARGS else 50
    u = Usb()
    check(u.page_off(), "the live page is off")
    good = {"USB": 0, "TCP": 0}
    shown = 0
    for i in range(n):
        t = Tcp()
        t.s.sendall(b"help\r\n")
        time.sleep(random.uniform(0, 0.02))
        t.s.setsockopt(socket.SOL_SOCKET, socket.SO_LINGER, b"\x01\0\0\0\0\0\0\0")   # a reset of the connection
        t.close()
        time.sleep(0.3)
        for name in ("USB", "TCP") if i % 2 else ("TCP", "USB"):
            if name == "USB":
                r = body(u.ask("REG:R 0 i"), "REG:R 0 i")
            else:
                t = Tcp()
                r = t.ask("REG:R 0 i").strip("\n")
                t.close()
            good[name] += r.isdigit()
            if not r.isdigit() and shown < 5:
                shown += 1
                say(f"  {i} {name}: {len(r)} characters: {r[:100]!r}")
    for name in good:
        check(good[name] == n, f"{name}: {good[name]} of {n} correct answers after a lost TCP client")
    u.close()


def empty():
    seconds = float(ARGS[0]) if ARGS else 600.0
    rnd, u = random.Random(1), Usb()
    end, sent, asked, again, longest = time.time() + seconds, 0, 0, 0, 0.0
    while time.time() < end:
        for _ in range(rnd.randint(1, 8)):
            # many of them while the page prints: directly after its first bytes, or at a random time
            if rnd.random() < 0.5 and select.select([u.fd], [], [], 1.2)[0]:
                time.sleep(rnd.uniform(0, 0.05))
            else:
                time.sleep(rnd.uniform(0, 0.4))
            os.write(u.fd, b"\r")
            sent += 1
        t0, tries, answer = time.time(), 0, False
        while not answer and time.time() - t0 < 20:       # characters can get lost (F-J): "not recognised" is an answer too
            tries += 1
            r = u.ask("REG:R 0 i", quiet=0.3, longest=1.5)
            answer = BAD in r or "Incorrect" in r or re.search(r"^-?\d{6,}$", r, re.M) is not None
        asked, again = asked + 1, again + tries - 1
        longest = max(longest, time.time() - t0)
        if not answer:
            check(False, f"the USB console stopped after {sent} empty lines")
            t = Tcp()
            say(t.ask("task-stats"))
            break
    else:
        check(True, f"{sent} empty lines, {asked} checks with an answer ({again} more tries), longest {longest:.1f} s")
    check(u.page_off(), "the live page stops with an empty line")
    check(body(u.ask("REG:R 0 i"), "REG:R 0 i").isdigit(), "a correct answer at the end")
    u.close()


def stall():
    seconds = float(ARGS[0]) if ARGS else 60.0
    u, t = Usb(), Tcp()
    check(u.page_off(), "the live page is off")
    u.keys(b"\r")                                         # page on: its time line shows a stop of the output
    u.read(quiet=0.2, longest=0.5)
    say(f"no read for {seconds:.0f} s")
    end, good, asked = time.time() + seconds, 0, 0
    while time.time() < end:
        asked += 1
        r = t.ask("REG:R 0 i", longest=3).strip("\n")
        good += r.isdigit()
        time.sleep(4)
    check(good == asked, f"TCP console during this time: {good} of {asked} correct answers")
    pages = [float(x) for x in re.findall(r"startup \[s\]: \s*([\d.]+)", clean(u.read(quiet=1.5, longest=8)))]
    gap = max((b - a for a, b in zip(pages, pages[1:])), default=0)
    say(f"  {len(pages)} pages, the longest time between two pages is {gap:.1f} s (the output waited)")
    check(u.page_off(), "the live page stops with an empty line")
    for i in range(30):                                   # `help` with no read: the CLI task itself waits
        u.keys(b"help\r")
    t0 = time.time()
    time.sleep(5)
    r = t.ask("REG:R 0 i", longest=3).strip("\n")
    say(f"  30 times help with no read; TCP answer {r[:60]!r}")
    check(r.isdigit(), "TCP console correct while the USB CLI waits for its host")
    n = clean(u.read(quiet=1.0, longest=20)).count("Lists all the registered commands")
    say(f"  {n} of 30 help texts arrived")
    check(u.page_off(), "the live page is off")
    check(body(u.ask("REG:R 0 i"), "REG:R 0 i").isdigit(), f"USB console: a correct answer {time.time() - t0:.0f} s later")
    u.close(), t.close()


def stalltcp():
    u = Usb()
    check(u.page_off(), "the live page is off")
    s = socket.socket()
    s.setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, 2048)        # a small window: the board must wait soon
    s.settimeout(5)
    s.connect((IP, board_ports.CONSOLE))
    s.sendall(b"help\r\n" * 60)
    end, asked, good, busy, longest = time.time() + 20, 0, 0, 0, 0.0
    while time.time() < end:
        t0, r = time.time(), ""
        u.keys(b"REG:R 0 i\r")
        while time.time() - t0 < 10 and not re.search(r"^\d{6,}$", r, re.M) and BUSY not in r.lower():
            r += clean(u.read(quiet=0.05, longest=0.2))
        asked += 1
        good += re.search(r"^\d{6,}$", r, re.M) is not None
        busy += BUSY in r.lower()
        longest = max(longest, time.time() - t0)
    say(f"  USB console: {asked} commands, {good} correct, {busy} busy, longest time {longest:.2f} s")
    check(good >= asked - 2 and longest < 3, "a TCP client that does not read does not stop the USB console")
    s.close()
    time.sleep(1)
    t = Tcp()
    check(t.ask("REG:R 0 i").strip().isdigit(), "a new TCP client gets a correct answer")
    t.close(), u.close()


def busy_count(t):
    m = re.search(r"Console: .*busy (\d+)", t.ask("sys-stats"))
    return int(m[1]) if m else None


def hold():
    u, t = Usb(), Tcp()
    check(u.page_off(), "the live page is off")
    for name in ("USB", "TCP"):
        n0 = busy_count(t)
        if name == "USB":                                 # the TCP console holds, the USB console asks
            t.s.sendall(b"CON:HOLD 10000\r\n")
        else:
            u.keys(b"CON:HOLD 10000\r")
            u.read(quiet=0.3, longest=0.5)
        time.sleep(0.3)
        t0 = time.time()
        if name == "USB":
            u.keys(b"REG:R 0 i\r")
            r = b""
            while time.time() - t0 < 15 and b"usy" not in r and not re.search(rb"\d{6,}", r):
                r += u.read(quiet=0.1, longest=0.5)
        else:
            t.s.sendall(b"REG:R 0 i\r\n")
            r = t.read(quiet=15, longest=0.1)
        took = time.time() - t0
        say(f"  {name}: {clean(r)!r} after {took:.1f} s")
        check(BUSY in clean(r).lower() and took < 3.5, f"{name}: busy within the limit of 2 s while the other console holds the locks")
        time.sleep(max(0, 11 - took))
        u.read(), t.read()
        check(body(u.ask("REG:R 0 i"), "REG:R 0 i").isdigit() and t.ask("REG:R 0 i").strip().isdigit(), "both consoles answer after it")
        n1 = busy_count(t)
        check(n1 is not None and n0 is not None and n1 > n0, f"the counter in sys-stats goes up: {n0} -> {n1}")
    u.close(), t.close()


def busy():
    """Each line that arrives while the TCP console holds the locks gets one answer or one "busy"."""
    u, t = Usb(), Tcp()
    check(u.page_off(), "the live page is off")
    line = b"REG:R 0 i"

    def case(name, ms, keys, want_busy, want_answers, end, before=b"", rest=None):
        u.keys(before)                                    # before the hold
        u.read()
        t.s.sendall(b"CON:HOLD %d\r\n" % ms)
        time.sleep(0.3)
        os.write(u.fd, keys)                              # one USB packet
        got = clean(u.read(quiet=ms / 1000 + 2, longest=ms / 1000 + 2))
        t.read()
        n_busy, n_ans = got.lower().count(BUSY), len(re.findall(r"^\d{6,}$", got, re.M))
        nxt = rest if rest and not n_busy else line       # after "busy", a person sends the full line again
        os.write(u.fd, nxt + end)
        after = clean(u.read(quiet=1.0))
        say(f"  {name}: {got!r}, next line {after!r}")
        check(n_busy == want_busy and n_ans == want_answers, f"{name}: {n_busy} busy, {n_ans} answers (wanted {want_busy} and {want_answers})")
        check(len(re.findall(r"^\d{6,}$", after, re.M)) == 1, f"{name}: the next line has one answer")
        check(u.page_off(), f"{name}: the console answers, the live page is off")

    for name, end in (("CR", b"\r"), ("LF", b"\n"), ("CR LF", b"\r\n")):
        case(f"a line with {name} in one packet", 5000, line + end, 1, 0, end)
        case(f"an empty line with {name}", 5000, end, 1, 0, end)
        case(f"three lines with {name} in one packet", 3000, (line + end) * 3, 1, 2, end)
    case("the LF of CR LF comes alone", 4000, b"\n", 0, 0, b"\r\n", before=line + b"\r")
    case("a part of a line", 4000, b"REG:R", 0, 0, b"\r", rest=b" 0 i")
    u.close(), t.close()


def devnum():
    """The USB device number: it changes at each enumeration."""
    for d in glob.glob("/sys/bus/usb/devices/*"):
        try:
            if open(d + "/idVendor").read().strip() == "0483" and open(d + "/product").read().startswith("SCE2"):
                return open(d + "/devnum").read().strip()
        except OSError:
            pass
    return None


def first_answer(old, longest=40.0):
    """(enumeration - now, first answer - enumeration, version) after a reset. None: no answer."""
    t0 = time.time()
    while devnum() in (None, old) or not port_name():
        if time.time() - t0 > longest:
            return None, None, None
        time.sleep(0.02)
    te, u = time.time(), None
    while time.time() - te < 40:
        try:
            u = u or Usb()
            r = u.ask("FW:STATUS", quiet=0.1, longest=0.6)
        except OSError:                                   # udev is not ready, or a new enumeration
            u = None
            time.sleep(0.05)
            continue
        m = re.search(r"running version ([\d.]+)", r)
        if m:
            ta = time.time() - te
            h = u.ask("help")
            u.close()
            return te - t0, ta, m[1] + ("" if "Lists all" in h and "FW:STATUS" in h else " (help not complete)")
    u and u.close()
    return te - t0, None, None


def series(n, action, what, limit=5.0, wait=40.0):
    times, silent = [], 0
    for i in range(n):
        old = devnum()
        want = action(i)
        enum, ta, version = first_answer(old, wait)
        good = ta is not None and (want is None or version == want)
        say(f"  {what} {i + 1}: " + (f"enumeration after {enum:.1f} s, " if enum is not None else "no enumeration, ")
            + (f"first answer {ta:.2f} s later, version {version}" if ta is not None else "NO ANSWER") + ("" if good else f" <- expected {want}"))
        silent += not good
        if ta is not None:
            times.append(ta)
        time.sleep(2)
    check(silent == 0, f"{what}: {n - silent} of {n}, the console answered" + (" with the correct version" if what == "flash" else ""))
    if times:
        check(max(times) <= limit, f"first answer after the enumeration: min {min(times):.2f}, median {statistics.median(times):.2f}, max {max(times):.2f} s (limit {limit:.0f} s)")


def reset_board(_):
    u = Usb()
    u.page_off()
    u.ask("CONTROL 1")
    u.keys(b"FW:RESET\r")
    u.close()


def jlink(core, *commands):
    exe = sorted(glob.glob("/opt/st/stm32cubeide_*/plugins/*jlink.linux64_*/tools/bin/JLinkExe"))[-1]
    name = os.path.join(os.environ.get("TMPDIR", "/tmp"), "usb_console.jlink")
    with open(name, "w") as f:
        f.write("\n".join([*commands, "exit"]) + "\n")
    out = subprocess.run([exe, "-NoGui", "1", "-device", "STM32H747XI_" + core, "-if", "SWD", "-speed", "4000", "-autoconnect", "1",
                          "-CommandFile", name], capture_output=True, text=True, timeout=200)
    return out.stdout


def flash():
    n, images = int(ARGS[0]), ARGS[1:]
    version = {}
    for f in images:
        m = re.search(rb"SCE2-CC (\d+\.\d+)", open(f, "rb").read() if f.endswith(".bin") else from_hex(f))
        version[f] = m[1].decode()

    def one(i):
        f = images[(n - 1 - i) % len(images)]
        for _ in range(3):
            out = jlink("M7", "connect", "h", f"loadfile {os.path.abspath(f)}" + (" 0x08100000" if f.endswith(".bin") else ""))
            if "Flash download" in out:
                break
            say("  the J-Link did not connect to the core: the image is not loaded, one more try")
            LOG.write(out[-1500:] + "\n")
            time.sleep(2)
        LOG.write("\n".join(x for x in out.split("\n") if re.search(r"O\.K\.|fail|error|Skipped|Total", x, re.I)) + "\n")
        time.sleep(2)                                     # the next J-Link session needs this pause (misc_issues M13)
        jlink("M4", "connect", "r", "g")
        return version[f]
    series(n, one, "flash")


def from_hex(name):
    data = bytearray()
    for x in open(name):
        if x[7:9] == "00":
            data += bytes.fromhex(x[9:9 + 2 * int(x[1:3], 16)])
    return bytes(data)


def power():
    series(int(ARGS[0]) if ARGS else 10, lambda i: say(f"  >>> power cycle {i + 1}: switch OFF, wait 3 s, switch ON"), "power cycle", wait=14400.0)


def resume():
    n = int(ARGS[0]) if ARGS else 10
    dev = next(d for d in glob.glob("/sys/bus/usb/devices/*") if os.path.exists(d + "/product") and open(d + "/product").read().startswith("SCE2"))

    def status():
        try:
            return open(dev + "/power/runtime_status").read().strip() if port_name() else "no port"
        except OSError:
            return "no device"
    say("Linux suspends the port only before its first use after a connection. Run this loop as root now:")
    say(f"  sudo sh -c 'cd {dev}; for i in $(seq {n}); do echo 0 > authorized; sleep 1; echo 1 > authorized; echo auto > power/control; sleep 10; done'")
    good = samples = 0
    for i in range(n):
        t0 = time.time()
        while status() != "suspended" and time.time() - t0 < (60 if samples else 14400):
            time.sleep(0.1)
        if status() != "suspended":
            break
        time.sleep(1)
        samples += 1
        try:
            u = Usb()
            r = body(u.ask("REG:R 0 i", longest=3), "REG:R 0 i")
            u.close()
        except OSError as e:
            r = str(e)
        good += r.isdigit()
        say(f"  {i + 1}: suspended, then answer {r[:60]!r}, now {status()}")
    check(samples == n and good == n, f"{good} answers after {samples} USB suspends ({n} wanted)")


say(f"{PART} {' '.join(os.path.basename(a) for a in ARGS)}; board {IP}")
{"lines": lines, "packets": packets, "both": both, "lost": lost, "empty": empty, "stall": stall, "stalltcp": stalltcp, "hold": hold, "busy": busy, "flash": flash, "power": power,
 "resume": resume, "reset": lambda: series(int(ARGS[0]) if ARGS else 20, reset_board, "reset")}[PART]()
say(f"{fails} checks failed")
sys.exit(fails > 0)
