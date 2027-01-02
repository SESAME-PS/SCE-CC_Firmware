#!/usr/bin/env python3
"""Board console: con.py [-t SECONDS] [LINE ...]
Sends each LINE one character at a time (firmware 0.33 and older drops the
rest of a USB packet), prints the board's reply, and appends the whole exchange to $TMPDIR/sce_console.log:
  >>> what was sent      <<< what the board answered (raw)
Set DS_CONSOLE to use another serial port."""
import os, sys, termios, time, select, re
# The USB name is SCE2-CC from version 0.2 on, and SCE2-bCC before it.
NAMES = ["/dev/serial/by-id/usb-STMicroelectronics_%s_235689BC5566-if00" % n for n in ("SCE2-CC", "SCE2-bCC")]
PORT = os.environ.get("DS_CONSOLE") or next((n for n in NAMES if os.path.exists(n)), NAMES[0])
LOG  = os.path.join(os.environ.get("TMPDIR", "/tmp"), "sce_console.log")
args = sys.argv[1:]; wait = 2.0
if args[:1] == ["-t"]: wait = float(args[1]); args = args[2:]
fd = os.open(PORT, os.O_RDWR | os.O_NOCTTY | os.O_NONBLOCK)
a = termios.tcgetattr(fd)
a[0] = 0; a[1] = 0; a[2] = termios.CS8 | termios.CREAD | termios.CLOCAL; a[3] = 0
a[4] = a[5] = termios.B115200
termios.tcsetattr(fd, termios.TCSANOW, a)
log = open(LOG, "a")
def clean(b): return re.sub(r"\x1b\[[0-9;]*[A-Za-z]", "", b.decode(errors="replace")).replace("\r", "")
def note(prefix, text):
    for line in text.split("\n"):
        if line.strip(): log.write(f"{time.strftime('%H:%M:%S')} {prefix} {line}\n")
    log.flush()
def drain(t):
    out = b""; end = time.time() + t
    while time.time() < end:
        r, _, _ = select.select([fd], [], [], 0.1)
        if r:
            try: out += os.read(fd, 4096)
            except BlockingIOError: pass
    return out
drain(0.3)
allout = ""
for line in args:
    note(">>>", line if line else "<Enter>")
    for ch in line.encode() + b"\r":
        os.write(fd, bytes([ch])); time.sleep(0.01)
    reply = clean(drain(max(0.8, wait / max(1, len(args)))))
    note("<<<", reply); allout += reply
if not args:
    reply = clean(drain(wait)); note("<<<", reply); allout = reply
print(allout)
os.close(fd)
