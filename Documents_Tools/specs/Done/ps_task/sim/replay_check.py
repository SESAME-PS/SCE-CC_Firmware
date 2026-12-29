#!/usr/bin/env python3
"""replay_check.py FOLDER [TOLERANCE ...] : builds replay_check.c and runs the check of CM7 (signal_check.h) on the
records s1_*.bin of s1_measure.py, and on the short records logs/s1_*.csv. Pass: no trip in a normal record, and a trip
in each phase of each wire record. A record of the new build ends when the board stops the output, so only some phases
have a trip there: at least one is necessary. Each record also runs with no held sample: the results must agree within
one sample. For the wire records the times are from the first loss of contact."""
import glob, json, os, struct, subprocess, sys, tempfile
import numpy as np
HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.join(HERE, "..", "..", "..", "..", "..")
NOT_OPENED = ("103702", "104625")          # wire tests with no opened wire: no trip is correct
NAMES = ("ADC0", "ADC1", "VIN", "VOUT", "VOUT_REF", "DUTY", "FLAGS")


def load(path):
    if path.endswith(".csv"):
        a = np.loadtxt(path, delimiter=",", skiprows=1)
        return {n: a[:, i + 1] for i, n in enumerate(NAMES)}
    data, pos, rows = open(path, "rb").read(), 0, []
    row = np.dtype([(n, "<i4" if n[:3] == "ADC" else "<u4" if n == "FLAGS" else "<f4") for n in NAMES])
    while pos + 2 <= len(data):
        size, p = struct.unpack_from("<H", data, pos)[0], pos + 2
        rows.append(np.frombuffer(data, row, struct.unpack_from("<H", data, p + 18)[0], p + 36))
        pos = p + size
    a, scale = np.concatenate(rows), json.loads(open(path + ".scale").read())
    return {n: a[n] * float(scale.get(n, 1)) for n in NAMES}


exe, bad = os.path.join(tempfile.mkdtemp(), "replay_check"), 0
for hold in "01":
    subprocess.run(["gcc", "-DHOLD=" + hold, "-O2", "-Wall", "-Wextra", "-I", f"{ROOT}/CM7/application/header", f"{HERE}/replay_check.c",
                f"{ROOT}/CM7/application/source/biquad.c", "-lm", "-o", exe + hold], check=True)
files = sorted(glob.glob(sys.argv[1] + "/s1_*.bin")) + sorted(f for f in glob.glob(f"{HERE}/../logs/s1_*.csv") if "wire" not in f)
for tol in sys.argv[2:] or ["0.3"]:
    print(f"tolerance {tol} V")
    for f in files:
        r = load(f)
        on = (r["FLAGS"].astype(int) & 2) != 0
        if not on.any():
            continue
        x = np.column_stack((r["DUTY"], r["VIN"], r["VOUT"], r["ADC1"], on)).astype("<f4")
        trips, phases, first, last, v, out = (both := [[float(y) for y in subprocess.run(
            [exe + hold, tol, "48"], input=x.tobytes(), capture_output=True).stdout.split()] for hold in "01"])[1]
        wire = "wire" in f and not any(t in f for t in NOT_OPENED) or "reon" in f
        # The board stopped it itself: from the time 10:47 of 2026-12-29 the records are from the new build.
        own = wire and f.rsplit("_", 1)[1][:6] >= "104700"
        ok = (1 <= trips if own else trips == (phases if wire else 0)) and all(
            abs(p - q) < t for p, q, t in zip(both[0], both[1], (4, 1, 0.05, 0.05, 1e-3, 1e-3)))
        bad += not ok
        text = f"{'PASS' if ok else 'FAIL'} {os.path.basename(f)}: trip in {trips:.0f} of {phases:.0f} phases"
        if trips and wire and "reon" not in f:
            a = int(np.argmax(on))
            q = slice(a + 48000, a + 96000)             # 1 s to 2 s after the ON: normal
            lost = min(i for i in (next(iter(np.flatnonzero((abs(r[n] - r[n][q].mean()) > 0.1) & on & (np.arange(len(on)) > q.stop))), 1 << 60)
                                   for n in ("ADC0", "ADC1"))) / 48
            text += f", {first - lost:.1f} to {last - lost:.1f} ms after the loss; until then duty x DC link up to {out:.2f} V (with the start)"
            w = slice(int(lost * 48), int(last * 48) + 1)
            text += f", after the loss up to {(r['DUTY'] * r['VIN'])[w].max():.2f} V, raw V_PS up to {r['ADC1'][w].max():.2f} V"
        print(text)
print(f"{bad} failure(s)")
sys.exit(bad != 0)
