#!/usr/bin/env python3
"""tasks_test.py port|store|load|adc|silent|one|loss|i2c [SAVE] [IMAGE.fwu] [CM4.elf] : the ANA18b (analog board and ADC calibration), flash store and firmware update tasks (spec
task_messages, T8 and T10). Output off: the script never sends ON.

  port   the update port 22025: 30 clients one after the other, and a second client of the same host during a session.
         With IMAGE.fwu also downloads that stop or get a second client. It stages the image and installs nothing
  store  SAVE and LOAD of the active set mixed with firmware requests (crash log, history) and new history events (soft
         interlock and Reset) from other clients at the same time. The SAVE runs only with the word SAVE: ask the user
  load   a Load of the active set together with STANDBY and ADC configure in one TCP segment, in both sequences, 50 times each: only
         one of them occurs. Then the reason of each refused command, in the reply of the datastream and in the text of the console
  adc    command 18 (ADC configure) 50 times with its reply time, 10, 11 and 18 together with STANDBY in one TCP segment and in
         each state without ON, both calibrations (10 and 11), then a Load of the active
         set and command 18, which put the stored values back
  loss CM4.elf   the ADC setup after a power loss of the ANA board, with no person at the board: the ST-LINK sets the mark
         "ADC setup needed" in the ANA18b task (no halt). In OFF, in STANDBY, during a calibration (misc_issues M36) and mixed with command 18,
         then a Load of the active set. It does not test the I2C part: this needs a real power cut. CM4.elf is the build on the board
  i2c    an I2C fault during a calibration, with no person at the board: the ST-LINK stops the clock of I2C1 (no halt) for 4 s.
         The fault must show during the calibration, the calibration fails, and all is good again after the clock and a Reset
  silent IMAGE.fwu   INSTALLS the image (bank swap and restart). A client on the update port sends nothing. Then the script gives
         command 20 (apply): the time until the install starts. Pass: less than 2 s
  one IMAGE.fwu      INSTALLS the image. Only one work at a time: an installation during a calibration and during a Load is refused,
         and STANDBY during the installation. The status of a work shows it when the reply comes (T25, T26)
Run it from the spec folder: logs/mb_test_tasks_<part>_<date>.txt. Exit 1 when a check fails."""
import re, socket, statistics, struct, sys, threading, time
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parent))
if len(sys.argv) < 2 or sys.argv[1] not in ("port", "store", "load", "adc", "silent", "one", "loss", "i2c"):
    sys.exit(__doc__)
PART, SAVE = sys.argv[1], "SAVE" in sys.argv[2:]
ELF = next((a for a in sys.argv[2:] if a.endswith(".elf")), None)
IMAGE = next((a for a in sys.argv[2:] if a.endswith(".fwu")), None)
sys.argv = ["mb_test.py", "tasks_" + PART]
import mb_test as mb                  # noqa: E402
from swd_probe import SIM, swd        # noqa: E402  (mb_test put scripts/ in the path)
# Set 7 of the board with the ANA board is a test copy: no Load of it. SIM: another board, set 7 is its normal set.
ports = mb.board_ports
BUSY, SAVED, UNCHANGED, LOADED = 1, 2, 3, 4
# refusal_t in Common/header/apptypes.h
R_STATE, R_ADC_WORK, R_LOAD, R_UPDATE, R_NO_IMAGE, R_CLOCK, R_NOT_AVAILABLE = 1, 4, 6, 7, 11, 12, 14


def client(port, udp=False):
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM if udp else socket.SOCK_STREAM)
    s.settimeout(3)
    s.connect((mb.HOST, port))
    return s


def ask(s, line, seconds=3.0, silence=0.15):
    """One console command; returns the text up to `silence` seconds with no data."""
    s.sendall(line.encode() + b"\r\n")
    text, s_end = b"", time.time() + seconds
    s.settimeout(silence)
    while time.time() < s_end:
        try:
            text += s.recv(8192)
        except TimeoutError:
            if text:
                break
    return text.decode(errors="replace")


def wait_for(what, seconds):
    end = time.time() + seconds
    while time.time() < end:
        if what():
            return True
        time.sleep(0.002)
    return what()


def parameters():
    return [mb.tx(3, i)[2] for i in range(max(mb.PAR.values()) + 1)]


def counters(con):
    m = re.search(r"Task Messages:\s+refused ([^\r\n]*)", ask(con, "sys-stats"))
    return [int(x) for x in re.findall(r"\d+", m[1])] if m else None


def port():
    bad_header = bytes(64)
    times = []
    for _ in range(30):
        s = client(ports.FW_UPDATE)
        t0 = time.time()
        s.sendall(bad_header)
        reply = s.recv(8)
        times.append((time.time() - t0) * 1000)
        s.close()
        if len(reply) != 8 or struct.unpack("<HHI", reply)[1] == 0:
            times.append(9999)
    mb.check(f"30 clients one after the other: each got the refusal of its header, median {statistics.median(times):.1f}, max {max(times):.1f} ms", max(times) < 1500)
    first = client(ports.FW_UPDATE)
    time.sleep(0.3)
    second = client(ports.FW_UPDATE)
    second.sendall(bad_header)
    reply = second.recv(8)
    first.settimeout(2)
    try:
        closed = first.recv(8) == b""
    except (TimeoutError, OSError) as e:
        closed = isinstance(e, ConnectionError)
    mb.check(f"a second client of the same host takes the session: it got a reply, the first one is closed: {closed}", len(reply) == 8 and closed)
    first.close(), second.close()
    for wait in (1.5, 0.0):                 # two clients before the task can serve the first one
        time.sleep(wait)
        try:
            pair = [client(ports.FW_UPDATE) for _ in range(2)]
            pair[1].sendall(bad_header)
            result = "the second one got a reply" if len(pair[1].recv(8)) == 8 else "the second one is closed"
            [s.close() for s in pair]
        except OSError as e:
            result = f"{type(e).__name__}"
        text = f"two clients at the same time, {wait} s after the last session: {result}"
        if wait:
            mb.check(text, "reply" in result)
        else:
            print(text + " (information: the last session can still close)")
    time.sleep(1.5)
    if IMAGE:
        # A client that connects and leaves again during a download, and a client that leaves in its own download
        import fw_update as fu
        data = Path(IMAGE).read_bytes()
        s = client(ports.FW_UPDATE)
        other = threading.Thread(target=lambda: (time.sleep(0.5), client(ports.FW_UPDATE).close()))
        other.start()
        r = fu.send_image(mb.HOST, data, sock=s, timeout=5)
        other.join()
        s.close()
        print(f"download, with a client of the same host that connects and leaves: {r}")
        time.sleep(1.5)
        r = fu.send_image(mb.HOST, data, stop_after=100000)
        time.sleep(0.5)
        r = fu.send_image(mb.HOST, data)
        mb.check(f"after a download that stopped at 100000 bytes, the next complete download: {r}, state {mb.reg('FW_UPDATE_STATE')}", r.ok and mb.reg("FW_UPDATE_STATE") == 1)
    s = client(ports.FW_UPDATE)
    s.sendall(bad_header)
    mb.check("the port still serves a client after that", len(s.recv(8)) == 8)
    s.close()


def loss():
    import glob, os, subprocess
    gdb = glob.glob("/opt/st/stm32cubeide_*/plugins/*gnu-tools-for-stm32*/tools/bin/arm-none-eabi-gdb")[0]
    names = ("&'ana18b.c'::m_task.adc_setup_pending", "&'ana18b.c'::m_task.lost_in_setup")
    text = subprocess.run([gdb, "-batch", *[x for n in names for x in ("-ex", f"print {n}")], ELF], capture_output=True, text=True).stdout
    pending, lost = re.findall(r"0x[0-9a-f]{8}", text)
    count = lambda: mb.reg("ADC_CONFIG_COUNT")

    def cut():
        """As ana18b_expander_restore() after a power loss."""
        swd("-w8", lost, "0x01", "-w8", pending, "0x01")

    if mb.state() != 0 or mb.reg("INTERLOCKS") or mb.reg("PARAMS_SET_ACTIVE") == 7:
        sys.exit("loss needs the state OFF, and not set 7")
    old = parameters()
    mb.tx(5, 0, 1)
    ANA = 0x10000

    def reset():
        mb.tx(0, 5)
        return wait_for(lambda: mb.state() == 0 and mb.reg("INTERLOCKS") == 0, 1)

    # The interlock comes if a poll of the Supervisor finds the mark: a real power loss also has a count, which always gives it
    a = count()
    cut()
    good = wait_for(lambda: count() == a + 1 and mb.reg("ANA_I2C_STATUS") == 0, 1)
    time.sleep(0.5)
    locks = mb.reg("INTERLOCKS")
    mb.check(f"OFF: one ADC setup ({count() - a}), INTERLOCKS {locks:#x}, Reset {reset()}", good and count() == a + 1 and locks in (0, ANA))
    mb.tx(0, 2)
    wait_for(lambda: mb.state() == 3, 1)
    a = count()
    cut()
    good = wait_for(lambda: count() == a + 1 and mb.reg("ANA_I2C_STATUS") == 0, 1)
    state, locks = mb.state(), mb.reg("INTERLOCKS")
    time.sleep(0.5)
    mb.check(f"STANDBY: INTERLOCKS {locks:#x}, state {state} (20 = INTERLOCK), then one setup ({count() - a}); Reset {reset()}",
             good and count() == a + 1 and locks == ANA and mb.state() == 0)
    a = count()
    ok = mb.tx(0, 11)[0] == 0
    time.sleep(0.2)
    cut()
    time.sleep(0.3)
    during, running, status, locks, standby = count() - a, mb.reg("ADC_CAL_STATUS"), mb.reg("ANA_I2C_STATUS"), mb.reg("INTERLOCKS"), mb.tx(0, 2)[0]
    wait_for(lambda: mb.reg("ADC_CAL_STATUS") != 1, 60)
    good = wait_for(lambda: count() == a + 1 and mb.reg("ANA_I2C_STATUS") == 0, 2)
    time.sleep(0.5)
    mb.check(f"during a calibration ({ok}, status {running}): no setup ({during}), ANA_I2C_STATUS {status} (4 = it waits), INTERLOCKS {locks:#x}, STANDBY refused {standby}; "
             f"result {mb.reg('ADC_CAL_STATUS')}, then one setup ({count() - a}); Reset {reset()}",
             ok and running == 1 and during == 0 and status == 4 and locks == ANA and standby != 0 and mb.reg("ADC_CAL_STATUS") in (2, 3) and good and count() == a + 1)
    stop = threading.Event()

    def cuts():
        for _ in range(8):
            cut()
        stop.set()

    a, n, worker = count(), 0, threading.Thread(target=cuts)
    worker.start()
    while not stop.is_set():
        n += mb.tx(0, 18)[0] == 0
    worker.join()
    good = wait_for(lambda: mb.reg("ANA_I2C_STATUS") == 0, 1)
    mb.check(f"8 power losses while command 18 comes without a pause ({n} accepted, {count() - a} setups): ANA_I2C_STATUS {mb.reg('ANA_I2C_STATUS')}, Reset {reset()}", good and mb.state() == 0)
    mb.tx(0, 8)
    mb.check("Load: all parameters have the old value", wait_for(lambda: mb.reg("PARAMS_STORE_STATUS") == LOADED and parameters() == old, 5))


def i2c():
    import glob, os, subprocess
    C1, C2, I2C1EN = "0x58024548", "0x580245A8", 1 << 21       # RCC_C1_APB1LENR, RCC_C2_APB1LENR
    read = lambda a: swd("-r32", a, "4")[0]
    if mb.state() != 0 or mb.reg("INTERLOCKS") or mb.reg("ANA_I2C_STATUS"):
        sys.exit("i2c needs the state OFF with no interlock, and a good ANA board")
    old, c1, c2, limit = parameters(), read(C1), read(C2), mb.par_f("ANA_FAULT_TIME")
    print(f"clock enables {c1:#x} {c2:#x}, ANA_FAULT_TIME {limit} s")
    mb.tx(5, 0, 1)
    ok = mb.tx(0, 11)[0] == 0
    time.sleep(0.3)
    swd("-w32", C1, hex(c1 & ~I2C1EN), "-w32", C2, hex(c2 & ~I2C1EN))
    try:
        t0, seen, lock, end = time.time(), {}, None, None
        while time.time() - t0 < 4:
            status, cal = mb.reg("ANA_I2C_STATUS"), mb.reg("ADC_CAL_STATUS")
            if status:
                seen.setdefault(status, (round(time.time() - t0, 2), cal))
            if lock is None and mb.reg("INTERLOCKS"):
                lock = round(time.time() - t0, 2), hex(mb.reg("INTERLOCKS"))
            if end is None and cal != 1:
                end = round(time.time() - t0, 2), cal
        applied = mb.reg("ANA_GPIO_APPLIED")
    finally:
        swd("-w32", C1, hex(c1), "-w32", C2, hex(c2))
    good = wait_for(lambda: mb.reg("ANA_I2C_STATUS") == 0, 3)
    mb.check(f"calibration accepted {ok}; fault seen {seen} (status: time, ADC_CAL_STATUS; 1 = it ran); interlock {lock}; calibration end {end}", ok and bool(seen) and lock is not None and end is not None)
    mb.check("the calibration still ran when the fault came to the registers", any(cal == 1 for _, cal in seen.values()))
    mb.check(f"with the clock: ANA_I2C_STATUS 0 {good}, ANA_GPIO_APPLIED {applied:#x} -> {mb.reg('ANA_GPIO_APPLIED'):#x}", good)
    mb.tx(0, 5)
    mb.check(f"after a Reset: no interlock, all parameters have the old value", wait_for(lambda: mb.reg("INTERLOCKS") == 0 and mb.state() == 0, 1) and parameters() == old)


def one():
    """T25 and T26 of the spec task_messages."""
    import subprocess
    if mb.state() != 0 or mb.reg("INTERLOCKS"):
        sys.exit("not in OFF")
    tool = Path(__file__).resolve().parent.parent / "scripts" / "fw_update.py"
    sent = subprocess.run([sys.executable, str(tool), mb.HOST, IMAGE], capture_output=True, text=True, timeout=60)
    mb.check(f"the image is staged: {sent.stdout.strip().splitlines()[-1][:80]}", sent.returncode == 0 and mb.reg("FW_UPDATE_STATE") == 1)
    if mb.fails:
        return
    mb.tx(5, 0, 1)
    before = parameters()

    def segment(*requests):                 # requests in one TCP segment: (function, number)
        mb.s.sendall(b"".join(struct.pack("<HHI", f, n, 0) for f, n in requests))
        data = b""
        while len(data) < 8 * len(requests):
            part = mb.s.recv(8 * len(requests) - len(data))
            if not part:
                raise OSError("the board closed the connection")
            data += part
        return [struct.unpack_from("<hHI", data, 8 * i)[::2] for i in range(len(requests))]

    # A failed check can start the installation: then stop, and wait for the restart.
    for command, status, running, reason in ((11, "ADC_CAL_STATUS", 1, R_ADC_WORK), (10, "ADC_CAL_STATUS", 1, R_ADC_WORK), (8, "PARAMS_STORE_STATUS", BUSY, R_LOAD)):
        got = segment((0, command), (1, mb.REG[status]), (0, 20))
        mb.check(f"commands {command} and 20: (status, value) {got}, right is {status} = {running} at once, then the reason {reason}",
                 got[0] == (0, 0) and got[1][1] == running and got[2] == (-1, reason))
        if got[2][0] == 0:
            print("the installation was accepted: the board installs the image and restarts")
            return
        wait_for(lambda: mb.reg("ADC_CAL_STATUS") != 1 and mb.reg("PARAMS_STORE_STATUS") != BUSY, 60)
        wait_for(lambda: mb.reg("ADC_INPUT_SETTLING") == 0, 10)
    mb.tx(0, 8)                             # the calibration changed two parameters: put the stored values back
    wait_for(lambda: mb.reg("PARAMS_STORE_STATUS") != BUSY, 5)
    mb.check("all parameters have the old value", parameters() == before)

    got = segment((0, 20), (0, 2), (0, 20), (0, 8))
    mb.check(f"commands 20, 2, 20, 8: {got}", got == [(0, 0)] + 3 * [(-1, R_UPDATE)])
    states, t0 = set(), time.time()
    try:
        while time.time() - t0 < 30:
            mb.tx(0, 2)
            states.add(mb.state())
            time.sleep(0.05)
    except (OSError, struct.error):
        pass
    mb.check(f"STANDBY during the installation, for {time.time() - t0:.1f} s until the restart: states {states}", states == {0})
    restart = time.time() + 40
    while time.time() < restart:
        try:
            mb.s = client(ports.DS_TCP)
            if mb.reg("FW_UPDATE_STATE") == 4:
                break
        except (OSError, struct.error):
            pass
        time.sleep(1)
    mb.check(f"the new image runs: FW_UPDATE_STATE {mb.reg('FW_UPDATE_STATE')}, error {mb.reg('FW_UPDATE_ERROR')}", mb.reg("FW_UPDATE_STATE") == 4 and mb.reg("FW_UPDATE_ERROR") == 0)
    time.sleep(3)


def silent():
    import subprocess
    tool = Path(__file__).resolve().parent.parent / "scripts" / "fw_update.py"
    sent = subprocess.run([sys.executable, str(tool), mb.HOST, IMAGE], capture_output=True, text=True, timeout=60)
    mb.check(f"the image is staged: {sent.stdout.strip().splitlines()[-1][:80]}", sent.returncode == 0 and mb.reg("FW_UPDATE_STATE") == 1)
    if mb.fails:
        return
    s = client(ports.FW_UPDATE)
    time.sleep(1)
    mb.tx(5, 0, 1)
    ok, t0 = mb.tx(0, 20)[0] == 0, time.time()
    started = wait_for(lambda: mb.reg("FW_UPDATE_STATE") == 7, 15)
    t = time.time() - t0
    s.settimeout(1)
    try:
        reply = s.recv(8)
    except OSError as e:
        reply = repr(e).encode()
    mb.check(f"apply accepted {ok}, the install starts after {t * 1000:.0f} ms, the silent client got {reply!r}", ok and started and t < 2)
    print("the board installs the image and restarts")
    time.sleep(10)
    restart = time.time() + 40
    while time.time() < restart:
        try:
            mb.s = client(ports.DS_TCP)
            if mb.reg("FW_UPDATE_STATE") == 4:
                break
        except (OSError, struct.error):
            pass
        time.sleep(1)
    mb.check(f"the new image runs: FW_UPDATE_STATE {mb.reg('FW_UPDATE_STATE')}, error {mb.reg('FW_UPDATE_ERROR')}", mb.reg("FW_UPDATE_STATE") == 4 and mb.reg("FW_UPDATE_ERROR") == 0)
    time.sleep(3)


def store():
    before, active = parameters(), mb.reg("PARAMS_SET_ACTIVE")
    con = client(ports.CONSOLE)
    first, seq = counters(con), mb.reg("CRASH_COUNT")
    print(f"active set {active}, PARAMS_SET {mb.reg('PARAMS_SET')}, status {mb.reg('PARAMS_STORE_STATUS')}")
    if (active == 7 and not SIM) or mb.reg("PARAMS_SET") != active or mb.state() != 0:
        sys.exit("set 7, another set selected, or not in OFF")
    stop, reads, wrong = threading.Event(), {"crash log": 0, "history": 0}, []

    def reader():
        while not stop.is_set():
            for what, line, need in (("crash log", "FW:CRASH", "records"), ("history", "STATE:HISTORY", "")):
                text = ask(con, line, silence=0.03)
                if need not in text or not text.strip():
                    wrong.append((line, text[:80]))
                reads[what] += 1

    def act(n, good):
        mb.tx(5, 0, 1)
        st = mb.tx(0, n)[0]
        done = wait_for(lambda: mb.reg("PARAMS_STORE_STATUS") != BUSY, 5)
        return st == 0 and done and mb.reg("PARAMS_STORE_STATUS") in good

    t = threading.Thread(target=reader, daemon=True)
    t.start()
    loads = events = 0
    if SAVE:
        mb.check("Save of the active set, with its present values", act(9, (SAVED, UNCHANGED)))
    for _ in range(100):
        time.sleep(0.05)
        mb.tx(5, 0, 1)
        mb.tx(0, 4)                                # soft interlock: a new event for the history, then at once a LOAD
        loads += act(8, (LOADED,))
        events += wait_for(lambda: mb.state() == 20, 1)
        mb.tx(0, 5)
        wait_for(lambda: mb.state() == 0, 1)
    stop.set()
    t.join(5)
    mb.check(f"100 soft interlocks, each one with a Load at the same time: {events} interlocks, {loads} loads", loads == 100 and events == 100)
    mb.check(f"firmware requests at the same time: {reads}, wrong: {wrong[:3]}", not wrong and min(reads.values()) > 5)
    mb.check("all parameters have the old value", parameters() == before)
    last = counters(con)
    mb.check(f"refused messages: {first} -> {last}", first == last and first is not None)
    mb.check("no new crash record", mb.reg("CRASH_COUNT") == seq)


def segment(*commands):
    """System commands in one TCP segment; returns the replies (0 = accepted)."""
    return [status for status, _ in segment_reasons(*commands)]


def segment_reasons(*commands):
    """The same, with the reason of each reply: (status, value)."""
    mb.s.sendall(b"".join(struct.pack("<HHI", 0, n, 0) for n in commands))
    data = b""
    while len(data) < 8 * len(commands):
        data += mb.s.recv(8 * len(commands) - len(data))
    return [struct.unpack_from("<hHI", data, 8 * i)[::2] for i in range(len(commands))]


def off():
    mb.tx(0, 5 if mb.state() == 20 else 1)
    return wait_for(lambda: mb.state() == 0, 1)


def load():
    """T21 and T22 of the spec task_messages. No ON, no Save, no rollback."""
    before, active = parameters(), mb.reg("PARAMS_SET_ACTIVE")
    con = client(ports.CONSOLE)
    first = counters(con)
    time.sleep(1)
    if (active == 7 and not SIM) or mb.reg("PARAMS_SET") != active or mb.state() != 0 or mb.reg("INTERLOCKS"):
        sys.exit("set 7, another set selected, or not in OFF")
    mb.tx(5, 0, 1)
    good_setup = mb.reg("ADC_CONFIG_STATUS")    # 1; 3 on a board without the ANA board (simulated)
    free = lambda: wait_for(lambda: mb.reg("PARAMS_STORE_STATUS") != BUSY and mb.reg("ADC_CONFIG_STATUS") == good_setup and mb.reg("ADC_INPUT_SETTLING") == 0, 5)
    # (commands, state at the end, the Load is done, ADC setups, reason of the second reply)
    for commands, right, reason in (((8, 2), (0, True, 0), R_LOAD), ((2, 8), (3, False, 0), R_STATE),
                                    ((8, 18), (0, True, 0), R_LOAD), ((18, 8), (0, False, 1), R_ADC_WORK), ((8, 8), (0, True, 0), R_LOAD)):
        ends, replies = {}, {}
        time.sleep(1.1 if SIM else 0)
        adc = 18 in commands                # no chip answers on a board without the ANA board: a setup ends after 0.5 s, and does not count
        right = right[:2] + (0,) if SIM else right
        n = 15 if SIM and adc else 50
        for _ in range(n):
            time.sleep(1.1 if SIM and adc else 0)
            free()
            a = mb.reg("ADC_CONFIG_COUNT")
            r = tuple(segment_reasons(*commands))
            time.sleep(0.05)
            free()
            end = (mb.state(), mb.reg("PARAMS_STORE_STATUS") == LOADED, mb.reg("ADC_CONFIG_COUNT") - a)
            ends[end], replies[r] = ends.get(end, 0) + 1, replies.get(r, 0) + 1
            off()
        good = {((0, 0), (0, 0) if reason == 0 else (-1, reason)): n}
        mb.check(f"commands {commands} in OFF, {n} times: (state, loaded, ADC setups) {ends}, right is {right}; replies {replies}, right is {good}",
                 ends == {right: n} and replies == good)
    time.sleep(1.1 if SIM else 0)
    reasons(con)
    mb.check("all parameters have the old value", parameters() == before)
    last = counters(con)
    mb.check(f"refused messages: {first} -> {last}", first == last and first is not None)


def reasons(con):
    """The number in the reply of a refused command, and its text on the console."""
    def refused(where, numbers, reason):
        got = {n: mb.tx(0, n)[::2] for n in numbers}
        mb.check(f"{where}: replies (status, reason) {got}, right is (-1, {reason})", all(g == (-1, reason) for g in got.values()))

    off()
    mb.check(f"an accepted command has the reason 0: {mb.tx(0, 5)[::2]}", mb.tx(0, 5)[::2] == (0, 0))
    time.sleep(0.1)
    refused("OFF, OFF and ON", (1, 3), R_STATE)
    refused("OFF, commands that are not available", (6, 7, 12, 13, 14, 15, 16, 17), R_NOT_AVAILABLE)
    old = mb.reg("RTC_SET_TIME")
    mb.tx(2, mb.REG["RTC_SET_TIME"], 0)
    refused("OFF, a time that is not valid", (22,), R_CLOCK)
    mb.tx(2, mb.REG["RTC_SET_TIME"], old)
    # Command 20 installs a staged image: send it only when there is none.
    if mb.reg("FW_UPDATE_STATE") not in (mb.FW_STATE_STAGED, mb.FW_STATE_INSTALL_READY):
        refused("OFF, install with no image", (20,), R_NO_IMAGE)
    else:
        print(f"SKIP install with no image: FW_UPDATE_STATE is {mb.reg('FW_UPDATE_STATE')}")
    mb.tx(0, 2)
    mb.check("STANDBY", wait_for(lambda: mb.state() == 3, 1))
    refused("STANDBY", (2, 8, 10, 11, 18, 20, 21), R_STATE)
    off()
    mb.tx(0, 4)
    mb.check("INTERLOCK", wait_for(lambda: mb.state() == 20, 1))
    refused("INTERLOCK", (1, 2, 3, 10, 11), R_STATE)
    off()
    ok = mb.tx(0, 11)[0] == 0
    time.sleep(0.05)
    refused(f"a calibration runs (accepted: {ok})", (2, 8, 10, 11, 18), R_ADC_WORK)
    wait_for(lambda: mb.reg("ADC_CAL_STATUS") != 1, 60)
    wait_for(lambda: mb.reg("ADC_INPUT_SETTLING") == 0, 10)
    mb.tx(0, 8)                             # the calibration changed two parameters: put the stored values back
    wait_for(lambda: mb.reg("PARAMS_STORE_STATUS") != BUSY, 5)

    ask(con, "CONTROL TAKE")
    for line, text in (("SYS:COM 3", "not permitted in this machine state"), ("SYS:COM 6", "not available")):
        got = ask(con, line).strip()
        mb.check(f"console, {line}: {got!r}", "Command error: " + text in got)
    mb.tx(5, 0, 1)


def machine_and_adc():
    """No STANDBY during ADC work, and no ADC work after STANDBY: the commands come in one TCP segment."""
    count = lambda: mb.reg("ADC_CONFIG_COUNT")
    idle = lambda: wait_for(lambda: mb.reg("ADC_CAL_STATUS") != 1 and mb.reg("ADC_CONFIG_STATUS") == 1 and mb.reg("ADC_INPUT_SETTLING") == 0, 60)
    for commands, right in (((18, 2), (0, 1)), ((2, 18), (3, 0)), ((18, 18), (0, 1))):
        ends, replies = {}, set()
        for _ in range(50):
            mb.tx(5, 0, 1)
            a = count()
            replies.add(tuple(segment(*commands)))
            time.sleep(0.05)
            end = (mb.state(), count() - a)
            ends[end] = ends.get(end, 0) + 1
            mb.tx(0, 1)
            wait_for(lambda: mb.state() == 0, 1)
            time.sleep(0.03)
        mb.check(f"commands {commands} in OFF, 50 times: replies {sorted(replies)}, (state, ADC setups) at the end {ends}, right is {right}", ends == {right: 50})
    for n in (11, 10):
        first = segment(n, 2)
        time.sleep(0.1)
        state, status = mb.state(), mb.reg("ADC_CAL_STATUS")
        idle()
        mb.check(f"commands ({n}, 2) in OFF: replies {first}, state {state}, ADC_CAL_STATUS {status}, then {mb.reg('ADC_CAL_STATUS')}", state == 0 and status == 1 and mb.reg("ADC_CAL_STATUS") in (2, 3))
        first = segment(2, n)
        time.sleep(0.1)
        state, status = mb.state(), mb.reg("ADC_CAL_STATUS")
        idle()
        mb.check(f"commands (2, {n}) in OFF: replies {first}, state {state}, ADC_CAL_STATUS {status}: STANDBY and no calibration", state == 3 and status != 1)
        refused = [mb.tx(0, k)[0] for k in (10, 11, 18)]
        mb.check(f"STANDBY: commands 10, 11, 18 are refused {refused}", mb.state() == 3 and 0 not in refused)
        mb.tx(0, 1)
        wait_for(lambda: mb.state() == 0, 1)
    mb.tx(0, 4)
    wait_for(lambda: mb.state() == 20, 1)
    a = count()
    replies = [mb.tx(0, k)[0] for k in (10, 11, 18)]
    time.sleep(0.1)
    mb.check(f"INTERLOCK: commands 10 and 11 refused, 18 accepted {replies}, ADC setups {count() - a}", replies[0] != 0 and replies[1] != 0 and replies[2] == 0 and count() == a + 1)
    mb.tx(0, 5)
    wait_for(lambda: mb.state() == 0, 1)


def adc():
    before, active = parameters(), mb.reg("PARAMS_SET_ACTIVE")
    con = client(ports.CONSOLE)
    first = counters(con)
    if (active == 7 and not SIM) or mb.reg("PARAMS_SET") != active or mb.state() != 0 or mb.reg("INTERLOCKS"):
        sys.exit("set 7, another set selected, or not in OFF")
    mb.tx(5, 0, 1)
    applied = lambda: mb.reg("ADC_CONFIG_STATUS")
    status, times = applied(), []
    for _ in range(50):
        t0 = time.time()
        ok = mb.tx(0, 18)[0] == 0
        times.append((time.time() - t0) * 1000 if ok else 9999)
        time.sleep(0.05)                    # CM7 does it at 100 Hz, and refuses nothing after that
    mb.check(f"ADC configure, 50 times: reply after median {statistics.median(times):.1f}, max {max(times):.1f} ms, status {applied()}", max(times) < 1000 and applied() == status)
    try:
        machine_and_adc()
        for n, name in ((11, "firmware"), (10, "chip")):
            t0 = time.time()
            ok = mb.tx(0, n)[0] == 0
            time.sleep(0.1)
            refused = mb.tx(0, 21 - n)[0] != 0
            done = wait_for(lambda: mb.reg("ADC_CAL_STATUS") != 1, 60)
            mb.check(f"{name} calibration (command {n}): accepted {ok}, a second one refused {refused}, status {mb.reg('ADC_CAL_STATUS')} after {time.time() - t0:.1f} s",
                     ok and refused and done and mb.reg("ADC_CAL_STATUS") in (2, 3))
            wait_for(lambda: mb.reg("ADC_INPUT_SETTLING") == 0, 10)
    finally:
        ok = mb.tx(0, 8)[0] == 0 and wait_for(lambda: mb.reg("PARAMS_STORE_STATUS") == LOADED and parameters() == before, 5)
        ok = mb.tx(0, 18)[0] == 0 and ok
        time.sleep(0.2)
    mb.check(f"Load of set {active} and ADC configure: all parameters have the old value, status {applied()}", ok and parameters() == before and applied() == status)
    last = counters(con)
    mb.check(f"refused messages: {first} -> {last}", first == last and first is not None)


print(f"# tasks_test {PART} {time.strftime('%Y-%m-%d %H:%M:%S')}: {mb.line()}")
{"port": port, "store": store, "load": load, "adc": adc, "silent": silent, "one": one, "loss": loss, "i2c": i2c}[PART]()
time.sleep(0.2)
mb.check(f"the end: {mb.line()}", mb.state() == 0 and mb.reg("INTERLOCKS") == 0)
print(f"{mb.fails} failure(s)")
sys.exit(bool(mb.fails))
