#!/usr/bin/env python3
"""REGRESSION N6 (interactive; run it in a terminal): one Ethernet cable pull of
more than 15 s during netstress.py.

    t11_n6_cable.py [LOG]

1. netstress.py 150 --usb starts (150 s of network load).
2. At 30 s the terminal says PULL THE ETHERNET CABLE NOW.
3. At 55 s (25 s later) it says PLUG THE CABLE IN AGAIN.
4. After netstress.py: sys-stats on the USB console. Pass: the link went down
   and up ("link down" counter up by at least 1), all network buffers came back
   (Free Network Buffers 48), and ping works.
"""

import os
import re
import subprocess
import sys
import tempfile
import threading
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
NETSTRESS = HERE.parent / "Done" / "network_interface" / "netstress.py"
CON = HERE.parent / "Done" / "network_interface" / "con.py"
ENV = dict(os.environ, TMPDIR=os.environ.get("TMPDIR", tempfile.mkdtemp()))
LOG = open(sys.argv[1] if len(sys.argv) > 1 else HERE / "logs" / "t11_n6_cable.log", "a")


def say(text):
    print(text, flush=True)
    LOG.write(text + "\n")
    LOG.flush()


def stats():
    out = subprocess.run([sys.executable, str(CON), "-t", "3", "sys-stats"], capture_output=True, text=True, env=ENV).stdout
    return out


def number(pattern, text):
    m = re.search(pattern, text)
    return int(m.group(1)) if m else None


def main():
    say(f"# t11_n6_cable {time.strftime('%Y-%m-%d %H:%M:%S')}")
    before = stats()
    down0 = number(r"link down (\d+)", before)
    say(f"      before: link down {down0}, free network buffers {number(r'Free Network Buffers:\s+(\d+)', before)}")
    input(">>> Press ENTER to start netstress.py (150 s). Keep the Ethernet cable at hand. ")
    p = subprocess.Popen([sys.executable, str(NETSTRESS), "150", "--usb"], cwd=NETSTRESS.parent,
                         stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, env=ENV)
    lines = []
    threading.Thread(target=lambda: lines.extend(p.stdout), daemon=True).start()
    t0 = time.time()
    while time.time() - t0 < 30:
        time.sleep(0.5)
    say("\n" + "=" * 50 + "\n   PULL THE ETHERNET CABLE NOW (keep it out until told)\n" + "=" * 50)
    while time.time() - t0 < 55:
        print(f"      cable out for {time.time() - t0 - 30:4.0f} s", end="\r", flush=True)
        time.sleep(1)
    say("\n" + "=" * 50 + "\n   PLUG THE CABLE IN AGAIN\n" + "=" * 50)
    p.wait()
    for line in lines[-6:]:
        say("      | " + line.rstrip())
    time.sleep(3)
    after = stats()
    down1 = number(r"link down (\d+)", after)
    free1 = number(r"Free Network Buffers:\s+(\d+)", after)
    failures = number(r"Network Buffer Failures:\s+(\d+)", after)
    ping = subprocess.run(["ping", "-c", "5", "-W", "1", "10.1.22.208"], capture_output=True, text=True).stdout
    ok_ping = " 0% packet loss" in ping
    say(f"      after: link down {down1}, free network buffers {free1}, buffer failures {failures}; ping 0 % loss: {ok_ping}")
    ok = down0 is not None and down1 is not None and down1 >= down0 + 1 and free1 == 48 and ok_ping
    say(f"{'PASS' if ok else 'FAIL'}  N6 cable pull during netstress")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
