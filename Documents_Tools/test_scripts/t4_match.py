#!/usr/bin/env python3
"""T4 and T11 of the spec udp_streaming: the stream against the SDRAM ring, and a freeze.

Steps:
  1. Subscribe to source 1 (all 16 channels: ADC and loop values, PICK 1) and record each data packet.
  2. After RUN seconds, send ADC:STORE FREEZE on the USB console (con.py).
  3. Read STATUS (the source state must be FROZEN), then read the 7.5 MB ring over
     SWD (ST-LINK, hot plug, no halt) with STM32_Programmer_CLI.
  4. Send ADC:STORE REARM, record for 3 s more, then unsubscribe.
  5. T4: each streamed frame that is in the ring dump must be equal bit for bit.
     T11 (D16, live ring): the stream continues while the store is frozen: no
     gap at all, and rows arrive during the freeze. (Before D16: exactly one gap.)

Usage: t4_match.py [RUN_SECONDS]   (run it from the spec folder; the log and the dump go to logs/ there)
Environment: DS_BOARD_IP (10.1.22.208), STM32_PROG, DS_CONSOLE (for con.py).
"""
import datetime
import glob
import os
import struct
import subprocess
import sys
import threading
import time

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "../.."))
sys.path.insert(0, os.path.join(ROOT, "CM4/Middlewares/Third_Party/datastream/tools"))
import test_stream as ts  # noqa: E402
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "scripts"))
import board_ports  # noqa: E402

BOARD = os.environ.get("DS_BOARD_IP", "10.1.22.208")
RING_BASE, SLOTS, SLOT, READINGS = 0xC0080000, 480, 16384, 250   # adc_store.h (one store, 64 B rows)
ROW = 64                                                          # 8 ADC counts + 8 loop words = one frame
BLOCK_MAGIC = 0x32434441                                          # "ADC2"
SLOT_HDR = struct.Struct("<IIQfII36s")                            # magic, sequence, first_sample, rate, config, dropped
os.makedirs("logs", exist_ok=True)
LOG = os.path.join(os.getcwd(), "logs", "t4_t11_%s.log" % datetime.datetime.now().strftime("%Y-%m-%d_%H%M%S"))
out = open(LOG, "w")


def say(*a):
    s = " ".join(str(x) for x in a)
    print(s, flush=True)
    out.write(s + "\n")
    out.flush()


def console(line):
    r = subprocess.run([sys.executable, os.path.join(ROOT, "Documents_Tools/scripts/con.py"), "-t", "1.5", line],
                       capture_output=True, text=True)
    return r.stdout.strip()


def prog_cli():
    p = os.environ.get("STM32_PROG")
    if p:
        return p
    c = glob.glob("/opt/stm32cubeprog/bin/STM32_Programmer_CLI") + \
        glob.glob("/opt/st/stm32cubeide_*/plugins/*cubeprogrammer.linux64*/tools/bin/STM32_Programmer_CLI")
    return c[0]


class Recorder(threading.Thread):
    """Receive the data packets and renew the lease."""

    def __init__(self, c, lease_ms):
        super().__init__(daemon=True)
        self.c, self.lease, self.stop, self.pkts = c, lease_ms, False, []

    def run(self):
        self.c.sock.settimeout(0.05)
        next_renew = time.monotonic()
        while not self.stop:
            if time.monotonic() >= next_renew:
                self.c.renew()
                next_renew = time.monotonic() + self.lease / 3000.0
            try:
                d, _ = self.c.sock.recvfrom(2048)
            except OSError:
                continue
            if len(d) >= 36 and ts.HDR.unpack_from(d)[2] == ts.K_DATA:
                self.pkts.append((time.monotonic(), d))


def main():
    run = float(sys.argv[1]) if len(sys.argv) > 1 else 5.0
    say("# t4_match.py", datetime.datetime.now().isoformat(timespec="seconds"), "board", BOARD)
    c = ts.StreamClient(BOARD, board_ports.STREAM)            # the subscriber
    q = ts.StreamClient(BOARD, board_ports.STREAM)            # a second socket for STATUS (any address may ask)
    say("DESCRIBE:", c.describe(1))
    sub = c.subscribe(1, 0xFFFF, 1, 0, 2000)
    say("SUBSCRIBE:", sub)
    if sub["status"] != "OK":
        return 2

    # One recorder for the whole test: it renews the lease all the time.
    rec = Recorder(c, sub["lease_ms"])
    rec.start()
    time.sleep(run)

    # Freeze the store; 1 s more to receive the last frames; STATUS.
    t_freeze = time.monotonic()
    say("console:", console("ADC:STORE FREEZE").replace("\n", " | ")[:200])
    time.sleep(1.0)
    say("STATUS while frozen:", q.status())

    # The ring over SWD while the store is frozen.
    dump = os.path.join(os.getcwd(), "logs", "ring_dump.bin")
    t0 = time.monotonic()
    r = subprocess.run([prog_cli(), "-c", "port=SWD", "mode=HOTPLUG", "ap=0", "-u", hex(RING_BASE),
                        hex(SLOTS * SLOT), dump], capture_output=True, text=True, timeout=600)
    say("SWD read: exit %d, %.1f s" % (r.returncode, time.monotonic() - t0))

    # Rearm, record 3 s, stop.
    t_rearm = time.monotonic()                  # before the command: con.py returns about 1.5 s later
    say("console:", console("ADC:STORE REARM").replace("\n", " | ")[:200])
    time.sleep(3.0)
    rec.stop = True
    rec.join()
    say("STATUS after:", q.status())
    c.sock.settimeout(None)
    say("UNSUBSCRIBE:", c.unsubscribe())
    if r.returncode != 0:
        return 3
    return analyse(sorted(rec.pkts, key=lambda x: x[0]), dump, t_freeze, t_rearm)


def analyse(pkts_all, dump, t_freeze, t_rearm):
    # Decode the packets.
    frames = {}
    seqs, rows = [], []
    for t, d in pkts_all:
        _, _, _, flags = ts.HDR.unpack_from(d)
        src, dver, _, mask, dec, nf, seq, fidx, gap = ts.DATA_HDR.unpack_from(d, 8)
        rows.append((t, seq, fidx, nf, gap, flags))
        for k in range(nf):
            frames[fidx + k] = d[36 + k * ROW: 36 + (k + 1) * ROW]
    say("packets %d, frames %d" % (len(rows), len(frames)))

    # Sequence and continuity, and the gap of the freeze.
    seq_lost = idx_err = 0
    gaps = []
    for (t0, s0, f0, n0, g0, fl0), (t1, s1, f1, n1, g1, fl1) in zip(rows, rows[1:]):
        if s1 != s0 + 1:
            seq_lost += s1 - s0 - 1
            continue
        if f1 != f0 + n0 + g1:
            idx_err += 1
        if g1:
            gaps.append((t1, g1, fl1))
    frozen_flag = sum(1 for r in rows if r[5] & ts.FLAG_FROZEN)
    say("T11: sequence lost %d, index errors %d, gaps %s, packets with FROZEN flag %d" %
        (seq_lost, idx_err, [(round(t - t_freeze, 2), g) for t, g, _ in gaps], frozen_flag))
    during = sum(r[3] for r in rows if t_freeze + 2.0 < r[0] < t_rearm)
    say("T11: rows received while the store was frozen: %d" % during)
    t11 = seq_lost == 0 and idx_err == 0 and len(gaps) == 0 and during > 0
    if gaps:
        say("T11: gap of %d frames = %d blocks (%.3f s at 48 kHz)" % (gaps[0][1], gaps[0][1] // READINGS, gaps[0][1] / 48000.0))

    # The ring dump: the data of each valid slot, by its first sample.
    ring = open(dump, "rb").read()
    compared = bad = 0
    slots = 0
    for s in range(SLOTS):
        h = SLOT_HDR.unpack_from(ring, s * SLOT)
        if h[0] != BLOCK_MAGIC:
            continue
        slots += 1
        first = h[2]
        base = s * SLOT + 64
        for k in range(READINGS):
            f = frames.get(first + k)
            if f is not None:
                compared += 1
                if f != ring[base + k * ROW: base + (k + 1) * ROW]:
                    bad += 1
    say("T4: valid slots in the dump %d, frames compared %d, not equal %d" % (slots, compared, bad))
    t4 = compared > 0 and bad == 0
    say("RESULT: T4 %s, T11 %s" % ("PASS" if t4 else "FAIL", "PASS" if t11 else "FAIL"))
    say("log:", LOG)
    return 0 if (t4 and t11) else 1


if __name__ == "__main__":
    sys.exit(main())
