#!/usr/bin/env python3
"""T7 test: write the inactive flash bank at run time (test build FW_FLASH_TEST,
with ENABLE_ISR_PROFILING = 1 for the CM7 timing).

    t7_bank.py IP FILE.fwu CM7.elf [--before]

--before   only check that the board does not know FWT:CRC / FWT:COPY

Steps:
 1. Download FILE.fwu (fw_update.py): the slot holds a staged image.
 2. FWT:CRC: the CRC of both banks before the copy.
 3. CM7 ISR profile over SWD (g_prof_*), and MODULATOR_UNDERRUNS.
 4. FWT:COPY (erase sectors 0-6 of the inactive bank, program the image,
    check it), with datastream reads during it.
 5. FWT:CRC again: the active bank is unchanged; the inactive bank has the
    CRC of the image.
 6. The CM7 profile again: no maximum went up by more than 2 %, and the
    underrun counter did not change.
 7. ST-LINK read of the inactive bank (0x08000000, SWAP_BANK = 0): the bytes
    are the bytes of the image payload.
"""

import argparse
import re
import socket
import struct
import subprocess
import sys
import tempfile
import threading
import time
import zlib
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parents[2] / "fw_update"))
sys.path.insert(0, str(HERE))
import fw_update as fu  # noqa: E402
import make_image as mi  # noqa: E402
from t5_stage import reg_index  # noqa: E402

CLI_TOOL = "/opt/stm32cubeprog/bin/STM32_Programmer_CLI"
NM = ("/opt/stm32cubeide/plugins/com.st.stm32cube.ide.mcu.externaltools.gnu-tools-for-stm32."
      "14.3.rel1.linux64_1.0.100.202602081740/tools/bin/arm-none-eabi-nm")
SITES = ["modulator", "mod_latency", "dma1_s0", "sample_publish", "adc_filter", "regulator", "exti1", "dma1_s1"]


def cli(ip, line, wait=90.0, expect="result"):
    """One TCP CLI command; wait for a reply that has `expect`."""
    s = socket.create_connection((ip, 2008), 5)
    s.settimeout(0.5)
    out, end = "", time.time() + 2
    while time.time() < end:                      # the welcome text
        try:
            if not s.recv(4096):
                break
        except socket.timeout:
            break
    s.sendall((line + "\r\n").encode())
    end = time.time() + wait
    while time.time() < end and expect not in out and "not recognised" not in out.lower():
        try:
            d = s.recv(4096)
            if not d:
                break
            out += d.decode(errors="replace")
        except socket.timeout:
            pass
    s.close()
    return out.replace("\r", "").strip()


def profile(elf):
    """max and elapsed_max of each CM7 profile site, read over SWD (AP 0)."""
    syms = {}
    for line in subprocess.run([NM, elf], capture_output=True, text=True).stdout.splitlines():
        parts = line.split()
        if len(parts) >= 3 and parts[2].startswith("g_prof_"):
            syms[parts[2][7:]] = int(parts[0], 16)
    result = {}
    for site in SITES:
        if site not in syms:
            continue
        out = subprocess.run([CLI_TOOL, "-c", "port=SWD", "mode=HOTPLUG", "ap=0", "freq=4000", "-r32",
                              hex(syms[site]), "48"], capture_output=True, text=True).stdout
        vals = []
        for m in re.finditer(r"0x[0-9A-Fa-f]{8} :((?: [0-9A-Fa-f]{8})+)", re.sub(r"\x1b\[[0-9;]*m", "", out)):
            vals += [int(v, 16) for v in m.group(1).split()]
        count, mx, emax = vals[0], vals[2], vals[7]   # count,last,max,pad,sum_lo,sum_hi,elapsed_last,elapsed_max
        result[site] = (count, mx, emax)
    return result


def read_bank(addr, length, path):
    subprocess.run([CLI_TOOL, "-c", "port=SWD", "mode=HOTPLUG", "ap=0", "freq=4000", "-u", hex(addr), str(length), path],
                   capture_output=True, text=True, check=True)
    return Path(path).read_bytes()


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("ip")
    ap.add_argument("image")
    ap.add_argument("cm7_elf")
    ap.add_argument("--before", action="store_true")
    a = ap.parse_args()
    image = Path(a.image).read_bytes()
    info = mi.parse_image(image)
    payload, crc = image[64:], info["payload_crc32"]
    results = []

    def check(name, ok, detail):
        results.append(ok)
        print(f"{'PASS' if ok else 'FAIL'}  {name:30s} {detail}", flush=True)

    print(f"# t7_bank {time.strftime('%Y-%m-%d %H:%M:%S')} ip {a.ip} image {Path(a.image).name} "
          f"({info['length']} bytes, CRC 0x{crc:08X})")
    if a.before:
        for line in ["FWT:CRC", "FWT:COPY"]:
            out = cli(a.ip, line, wait=5)
            check(line, "result" not in out and "CRC 0x" not in out, f"reply: {out.splitlines()[-1] if out else ''!r}")
        # Bank 1 still holds what T2 saw (the Portenta bootloader): the last state before the first write.
        t2 = (HERE / "logs" / "t2_bank1_0x08000000_1MB.bin").read_bytes()
        now = read_bank(0x08000000, len(t2), str(Path(tempfile.mkdtemp()) / "bank1.bin"))
        check("bank 1 = T2 copy", now == t2, f"{len(now)} bytes, CRC 0x{zlib.crc32(now) & 0xFFFFFFFF:08X}")
        return results.count(False)

    # 1. Staged image
    res = fu.send_image(a.ip, image)
    check("download", res.ok and res.value == crc, str(res))

    # 2. + 3. Before the copy
    before = cli(a.ip, "FWT:CRC", wait=10, expect="staged")
    print("      before:", before.splitlines()[-1])
    active0 = int(re.search(r"active bank \d+: CRC (0x[0-9A-F]+)", before).group(1), 16)
    ds = socket.create_connection((a.ip, 2009), 5)
    lock = threading.Lock()

    def reg(name):
        with lock:
            ds.sendall(struct.pack("<HHI", 1, reg_index(name), 0))
            return struct.unpack("<hHI", ds.recv(8))[2]

    under0 = reg("MODULATOR_UNDERRUNS")
    time.sleep(30)                                  # a quiet window for the profile
    prof0 = profile(a.cm7_elf)
    print("      profile before:", prof0)

    # 4. Copy, with datastream reads during it
    lat, stop = [], threading.Event()

    def watch():
        while not stop.is_set():
            t = time.time()
            reg("FW_UPDATE_PROGRESS")
            lat.append(time.time() - t)
            time.sleep(0.1)

    th = threading.Thread(target=watch)
    th.start()
    out = cli(a.ip, "FWT:COPY", wait=120)
    stop.set()
    th.join()
    line = out.splitlines()[-1] if out else ""
    m = re.search(r"copy result (\d+), (\d+) bytes, (\d+) ms", line)
    check("copy", m is not None and m.group(1) == "0" and int(m.group(2)) == info["length"], line)
    check("datastream answers", lat and max(lat) < 0.5, f"{len(lat)} reads during the copy, longest {1000 * max(lat):.0f} ms")

    # 5. Both banks after the copy
    after = cli(a.ip, "FWT:CRC", wait=10, expect="staged")
    print("      after: ", after.splitlines()[-1])
    active1 = int(re.search(r"active bank \d+: CRC (0x[0-9A-F]+)", after).group(1), 16)
    inactive = int(re.search(r"inactive CRC over them (0x[0-9A-F]+)", after).group(1), 16)
    check("active bank unchanged", active1 == active0, f"0x{active0:08X} -> 0x{active1:08X}")
    check("inactive bank = image", inactive == crc, f"0x{inactive:08X}, image 0x{crc:08X}")

    # 6. CM7 timing
    prof1 = profile(a.cm7_elf)
    print("      profile after: ", prof1)
    worse = [s for s in prof0 if prof1[s][1] > prof0[s][1] * 1.02 + 2 or prof1[s][2] > prof0[s][2] * 1.02 + 2]
    counting = [s for s in prof0 if prof1[s][0] > prof0[s][0]]
    check("CM7 ISR maxima", not worse and counting, f"sites that run: {counting}; maxima up by more than 2 %: {worse}")
    under1 = reg("MODULATOR_UNDERRUNS")
    check("CM7 underruns", under1 == under0, f"MODULATOR_UNDERRUNS {under0} -> {under1}")

    # 7. Independent read-back over SWD
    data = read_bank(0x08000000, info["length"], str(Path(tempfile.mkdtemp()) / "bank1.bin"))
    first_diff = next((i for i in range(len(payload)) if data[i] != payload[i]), None)
    check("ST-LINK read-back", data == payload, f"{len(data)} bytes, CRC 0x{zlib.crc32(data) & 0xFFFFFFFF:08X}, first difference {first_diff}")

    print(f"{results.count(False)} failure(s)")
    return results.count(False)


if __name__ == "__main__":
    sys.exit(main())
