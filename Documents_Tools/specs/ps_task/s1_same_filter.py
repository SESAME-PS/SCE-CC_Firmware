#!/usr/bin/env python3
"""s1_same_filter.py FOLDER : the planned check of ps_task (PT5) on the raw records s1_*.bin of s1_measure.py.
duty x V_DC_LINK goes through the filter of V_PS (2nd order, 1500 Hz: it reproduces VOUT from the raw channel). The check
compares the 1 ms means, and needs two means in sequence with the same sign. The 1 ms periods start at 8 phases.
Normal records: the largest difference. Wire records: the time and the output when the check finds the fault."""
import glob, json, os, struct, sys
import numpy as np
FS, FC, N = 48000.0, 1500.0, 48
w = 2 * np.pi * FC / FS
al, c = np.sin(w) / 2 ** 0.5, np.cos(w)
B, A = np.array([(1 - c) / 2, 1 - c, (1 - c) / 2]) / (1 + al), np.array([1, -2 * c / (1 + al), (1 - al) / (1 + al)])
NAMES = ("ADC0", "ADC1", "VIN", "VOUT", "VOUT_REF", "DUTY", "FLAGS")


def lfilter(b, a, x):
    """The same as scipy.signal.lfilter() for a filter of 2nd order, from rest."""
    (b0, b1, b2), (_, a1, a2), y, s1, s2 = b.tolist(), a.tolist(), [], 0.0, 0.0
    for u in x.tolist():
        o = b0 * u + s1
        s1, s2 = b1 * u - a1 * o + s2, b2 * u - a2 * o
        y.append(o)
    return np.array(y)


def load(path):
    data, pos, rows = open(path, "rb").read(), 0, []
    row = np.dtype([(n, "<i4" if n[:3] == "ADC" else "<u4" if n == "FLAGS" else "<f4") for n in NAMES])
    while pos + 2 <= len(data):
        size, p = struct.unpack_from("<H", data, pos)[0], pos + 2
        rows.append(np.frombuffer(data, row, struct.unpack_from("<H", data, p + 18)[0], p + 36))
        pos = p + size
    a, scale = np.concatenate(rows), json.loads(open(path + ".scale").read())
    return {n: a[n] * float(scale.get(n, 1)) for n in NAMES}


for f in sorted(glob.glob(sys.argv[1] + "/s1_*.bin")):
    r = load(f)
    on = (r["FLAGS"].astype(int) & 2) != 0
    if not on.any():
        continue
    first, last = np.flatnonzero(on)[[0, -1]]
    s = slice(first, last + 1)
    out, v, raw = (r["DUTY"] * r["VIN"])[s], r["VOUT"][s], r["ADC1"][s]
    fit = np.sqrt(np.mean((lfilter(B, A, raw - raw[0]) + raw[0] - v)[500:] ** 2))
    model, line, wire = lfilter(B, A, out - v[0]) + v[0], [], "wire" in f
    worst, found = 0.0, {}
    for phase in range(0, N, 6):
        m = (len(v) - phase) // N
        e = (model - v)[phase:phase + m * N].reshape(m, N).mean(1)
        two = np.where(np.sign(e[1:]) == np.sign(e[:-1]), np.minimum(abs(e[1:]), abs(e[:-1])), 0)
        start = 5                       # 5 ms after the ON: the filter of the model starts at V_PS
        if not wire:
            worst = max(worst, two[start:].max())
        for tol in (0.2, 0.3, 0.5):
            k = np.flatnonzero(two[start:] > tol)
            if len(k):
                end = phase + (start + k[0] + 2) * N
                found.setdefault(tol, []).append((end / N, raw[:end].max(), out[end - N:end].max()))
    if not wire:
        print(f"{os.path.basename(f)}: filter fit {fit:.4f} V, largest normal difference {worst:.4f} V")
        continue
    # The fault starts at the first sample far from the normal value: V_PS or V_DC_LINK leaves its mean by 0.1 V.
    q = len(v) // 4
    lost = min((np.flatnonzero(abs(x[q // 2:] - x[q // 2:q].mean()) > 0.1)[0] + q // 2 for x in (raw, r["ADC0"][s]) if (abs(x[q // 2:] - x[q // 2:q].mean()) > 0.1).any()))
    print(f"{os.path.basename(f)}: first loss of contact {lost / N:.1f} ms after the ON")
    for tol, x in found.items():
        x = np.array(x)
        print(f"   tolerance {tol} V: found {x[:, 0].min() - lost / N:.1f} to {x[:, 0].max() - lost / N:.1f} ms after it, duty x DC link then {x[:, 2].min():.2f} to {x[:, 2].max():.2f} V")
