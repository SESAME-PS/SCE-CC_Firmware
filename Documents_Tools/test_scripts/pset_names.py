#!/usr/bin/env python3
"""pset_names.py STEP ... : names of the parameter sets (REGRESSION P4; spec parameter_set_names).
Console set numbers are 1-8 (register PARAMS_SET = number - 1). Records in logs/ of the current folder.

  list             PARS:LIST on the TCP CLI and on the USB console: the same 8 sets (no write)
  names:SET        writes the name of a STORED set: refusals (no control, 32 characters, bad
                   syntax, set 0 and 9), a name of 31 characters, "", the same name again; each
                   time PARS:LIST must agree. The old name comes back at the end.
  empty:SET        PARS:NAME on an EMPTY set: refused (no write)

Steps for a test build with FLASH_STORE_CUT_TEST and FW_STAGE_TEST (application_config.h):
  dump             read all stored copies raw (no write), decode them, write logs/pset_dump.json
  compare          dump again, compare the sets with logs/pset_dump.json (values, name, time)
  cut:SET:rename   rename a STORED set with a reset at many times: old or new name, same values
  cut:SET:save     Save a STORED set with a reset at many times: old or new values, same name

CAUTION: names, cut write to the set SET. A cut:SET:save run ends with a Save of the present
parameters of the board. Use a set that holds no necessary data."""
import json, os, re, socket, struct, subprocess, sys, time, zlib
from pathlib import Path
TOOLS = next(p for p in Path(__file__).resolve().parents if p.name == "Documents_Tools")
sys.path.insert(0, str(TOOLS / "scripts"))
import fw_update as fu  # noqa: E402
import board_ports  # noqa: E402

IP = os.environ.get("DS_BOARD_IP", "10.1.22.208")
BASE, SECTOR, SETS, KD = 0x00E00000, 0x1000, 8, 11
OUT = Path("logs"); DUMP = OUT / "pset_dump.json"
failed = 0
log = None


def say(*a):
    print(*a, flush=True)
    print(*a, file=log, flush=True)


def check(ok, what):
    global failed
    failed += not ok
    say("PASS " if ok else "FAIL ", what)


class Cli:
    """One session of the TCP CLI (port 22008)."""
    def __init__(self):
        self.s = socket.create_connection((IP, board_ports.CONSOLE), 3)
        self.s.settimeout(0.35); self._read()

    def _read(self, done=None):
        """Read until the regular expression `done` matches, or until 0.35 s with no data."""
        out = b""
        try:
            while True:
                d = self.s.recv(8192)
                if not d: break
                out += d
                if done and re.search(done, out): break
        except socket.timeout: pass
        return out.decode(errors="replace")

    def __call__(self, cmd, done=None):
        self.s.sendall(cmd.encode() + b"\r\n")
        return self._read(done)

    def close(self):
        try: self.s.sendall(b"quit\r\n")
        except OSError: pass
        self.s.close()


def parse(text):
    """PARS:LIST -> {number: (stored, name, active, selected)}"""
    r = {}
    for m in re.finditer(r"^ +(\d)  (yes|empty) +(.*?)(  \[active\])?(  \[selected\])?\r?$", text, re.M):
        r[int(m[1])] = (m[2] == "yes", "" if m[3] in ("(no name)", "-") else m[3], bool(m[4]), bool(m[5]))
    return r


def wait_board(t=40):
    """Wait until the TCP CLI answers after a reset."""
    end = time.time() + t
    while time.time() < end:
        try: return Cli()
        except OSError: time.sleep(0.3)
    sys.exit("the board does not answer")


def step_list():
    c = Cli(); text = c("PARS:LIST"); c.close(); say(text)
    tcp = parse(text)
    usb = parse(subprocess.run([sys.executable, str(TOOLS / "scripts/con.py"), "PARS:LIST"], capture_output=True, text=True).stdout)
    check(sorted(tcp) == list(range(1, SETS + 1)), "8 sets in the list")
    check(sum(v[2] for v in tcp.values()) == 1, "one active set")
    check(tcp == usb, "USB console and TCP CLI give the same list")


def step_names(n):
    c = Cli()
    start = parse(c("PARS:LIST"))
    if not start[n][0]: sys.exit(f"set {n} is empty")
    old = start[n][1]
    def tryname(cmd, want, name, what):
        r = c(cmd).strip(); now = parse(c("PARS:LIST"))
        others = all(now[k] == start[k] for k in start if k != n)
        check(re.search(want, r) is not None and now[n][1] == name and others, f"{what}: '{r}'")
    # Another interface takes the control, so the TCP CLI must be refused.
    s = socket.create_connection((IP, board_ports.DS_TCP), 3); s.sendall(struct.pack("<HHI", 5, 0, 1)); s.recv(8)
    tryname(f'PARS:NAME {n} "No control"', "(?i)control", old, "not in control")
    s.close(); c("CONTROL")
    tryname(f'PARS:NAME {n} "{"x" * 32}"', "at most 31", old, "32 characters")
    tryname(f'PARS:NAME {n} NoQuotes', "Error: use", old, "no quotes")
    tryname(f'PARS:NAME {n} "one quote', "Error: use", old, "one quote")
    tryname(f'PARS:NAME {n}', "Error: use", old, "no text")
    tryname('PARS:NAME 0 "x"', "Error: use", old, "set 0")
    tryname('PARS:NAME 9 "x"', "Error: use", old, "set 9")
    full = "Ripple test 2026-12, KP=9 #31ch"
    assert len(full) == 31
    tryname(f'PARS:NAME {n} "{full}"', "name stored", full, "31 characters")
    tryname(f'PARS:NAME {n} ""', "name stored", "", "empty text removes the name")
    tryname(f'PARS:NAME {n} "Test"', "name stored", "Test", "short name")
    tryname(f'PARS:NAME {n} "Test"', "nothing is written", "Test", "the same name again")
    tryname(f'PARS:NAME {n} "{old}"', "name stored|nothing is written", old, "old name back")
    c.close()


def step_empty(n):
    c = Cli(); c("CONTROL"); before = parse(c("PARS:LIST"))
    if before[n][0]: sys.exit(f"set {n} is not empty")
    r = c(f'PARS:NAME {n} "x"').strip()
    check("empty" in r and parse(c("PARS:LIST")) == before, f"empty set {n}: '{r}'"); c.close()


def raw(c, addr, n):
    """Read n bytes of the chip (test build)."""
    out = b""
    while len(out) < n:
        k = min(128, n - len(out)); want = addr + len(out)
        for _ in range(3):
            t = c(f"FWT:HEX 0x{want:X} {k}", rb"\(0\):(\s*[0-9A-F]){%d}\r\n" % (2 * k))
            m = re.search(r"0x%08X \(0\):((?:\r\n[0-9A-F]+)+)" % want, t)
            if m and len(b := bytes.fromhex(re.sub(r"\s", "", m[1]))) == k: break
        else: sys.exit(f"FWT:HEX failed at 0x{want:X}: {t!r}")
        out += b
    return out


def read_set(c, n):
    """Decode the newest valid copy of set n (1-8) as ab_record.c does. None: empty."""
    best = None
    for copy in (0, 1):
        a = BASE + 2 * SECTOR * n + SECTOR * copy     # set number 1 = index 0 = second pair
        head, end = raw(c, a, 32), raw(c, a + 0xFC0, 64)
        magic, fmt, kind, layout, seq, length, index, wtime, _ = struct.unpack("<IHHIIIIII", head)
        cm, cseq, crc, inv = struct.unpack("<4I", end[48:])
        if magic != 0x52454353 or cm != 0x54494D43 or cseq != seq or crc ^ inv != 0xFFFFFFFF or length > 4048: continue
        body = raw(c, a + 32, length)
        if zlib.crc32(head + body) != crc: continue
        name = ""
        tm, text, tc, ti = struct.unpack("<I32sII", end[:44])
        if tm == 0x47415453 and tc ^ ti == 0xFFFFFFFF and zlib.crc32(end[:36]) == tc: name = text.split(b"\0")[0].decode()
        if best is None or seq > best["seq"]:
            best = dict(seq=seq, layout=layout, index=index, time=wtime, name=name, values=body.hex())
    return best


def step_dump(write=True):
    c = Cli(); d = {str(n): read_set(c, n) for n in range(1, SETS + 1)}; c.close()
    for n, s in d.items():
        say(f"set {n}:", "empty" if s is None else f"seq {s['seq']} layout 0x{s['layout']:X} time {s['time']} name '{s['name']}' crc 0x{zlib.crc32(bytes.fromhex(s['values'])):08X}")
    if write:
        if DUMP.exists(): sys.exit(f"{DUMP} exists: move it first")
        DUMP.write_text(json.dumps(d, indent=1))
    return d


def step_compare():
    was, now = json.loads(DUMP.read_text()), step_dump(False)
    for n in was:
        same = [k for k in ("values", "name", "time") if (was[n] or {}).get(k) == (now[n] or {}).get(k)]
        check(len(same) == 3, f"set {n}: the same {', '.join(same)}")


def step_cut(n, mode):
    """The values and the name come from the raw copies, so no Load is necessary."""
    c = Cli(); base = read_set(c, n)
    if base is None: sys.exit(f"set {n} is empty")
    took, seen = None, {"old": 0, "new": 0}
    times = [1, 4, 8, 12, 16, 20, 23, 26, 28, 30, 32, 40]     # a write takes about 29 ms
    for i, ms in enumerate(times):
        c("CONTROL")
        if mode == "rename":
            c(f"CUT:ARM {ms}"); new_name = f"Cut {i} at {ms} ms"
            try: c(f'PARS:NAME {n} "{new_name}"')
            except OSError: pass
        else:
            c(f"REG:W {fu.register_index('PARAMS_SET')} {n - 1} i")
            c(f"PAR:W {KD} {1e-6 * (i + 1):.7f} f"); c(f"CUT:ARM {ms}")
            try: c("SYS:COM 9")
            except OSError: pass
        c.close(); time.sleep(2.5); c = wait_board()
        now = read_set(c, n)
        same_v = now is not None and now["values"] == base["values"]
        same_n = now is not None and now["name"] == base["name"]
        if mode == "rename":
            ok = same_v and now["time"] == base["time"] and (same_n or now["name"] == new_name); new = not same_n
        else:
            kd = struct.unpack_from("<f", bytes.fromhex(now["values"]), 4 * KD)[0] if now else None
            ok = same_n and (same_v or abs(kd - 1e-6 * (i + 1)) < 1e-9); new = not same_v
        check(ok, f"{mode}, reset at {ms} ms: the {'new' if new else 'old'} set, name '{now and now['name']}'")
        seen["new" if new else "old"] += 1
        base = now or base
    say("results:", seen, "|", c("CUT:ARM").strip()); c.close()
    check(seen["old"] > 0 and seen["new"] > 0, "the reset times cover the write (old and new sets seen)")


if __name__ == "__main__":
    if len(sys.argv) < 2: sys.exit(__doc__)
    OUT.mkdir(exist_ok=True)
    log = open(OUT / f"pset_names_{time.strftime('%Y%m%d_%H%M%S')}.txt", "w")
    for arg in sys.argv[1:]:
        say(f"## {arg}"); p = arg.split(":")
        if p[0] in ("list", "dump", "compare") and len(p) == 1: globals()["step_" + p[0]]()
        elif p[0] in ("names", "empty") and len(p) == 2: globals()["step_" + p[0]](int(p[1]))
        elif p[0] == "cut" and len(p) == 3 and p[2] in ("rename", "save"): step_cut(int(p[1]), p[2])
        else: sys.exit(__doc__)
    say(f"{failed} checks failed"); sys.exit(1 if failed else 0)
