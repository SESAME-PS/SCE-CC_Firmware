#!/bin/bash
# rig_test.sh NAME HEX : rig tests T1 and T2 of the spec task_stats_overflow.
# Flashes HEX (combined CM4 hex) with the ST-LINK and resets the board. Then:
#   T1 (USB console): wait 48 s; one con.py call with sys-stats and task-stats;
#      30 s later, con.py sys-stats. A dead console gives no answer to the second call.
#   A ping after the boot and after T1 shows the network state.
#   T2 (TCP CLI, port 2008): task-stats and sys-stats on one connection; print the reply lengths.
# The log goes to logs/NAME.log.
HERE=$(cd "$(dirname "$0")" && pwd)
LOG=$HERE/logs/$1.log; mkdir -p "$HERE/logs"
CON=$HERE/../Done/network_interface/con.py
export TMPDIR=${TMPDIR:-/tmp}
{
echo "# $1: $(basename "$2"), $(date '+%Y-%m-%d %H:%M:%S')"
timeout 180 /opt/stm32cubeprog/bin/STM32_Programmer_CLI -c port=SWD mode=UR ap=3 freq=4000 -w "$2" -v -rst 2>&1 \
    | sed 's/\x1b\[[0-9;]*m//g' | grep -E "verified successfully|Error|failed" | head -3
sleep 48
echo "## ping after the boot"; ping -c 3 -W 1 10.1.22.208 | tail -2
echo "## T1 call 1: sys-stats + task-stats"
R1=$(python3 "$CON" -t 4 sys-stats task-stats); echo "$R1"; echo "(reply characters: ${#R1})"
sleep 30
echo "## T1 call 2: sys-stats, 30 s later"
R2=$(python3 "$CON" -t 3 sys-stats); echo "$R2"; echo "(reply characters: ${#R2})"
echo "## ping after T1"; ping -c 3 -W 1 10.1.22.208 | tail -2
echo "## T2: TCP CLI task-stats, sys-stats"
python3 - <<'PY'
import socket, time
s = socket.create_connection(("10.1.22.208", 2008), timeout=3); time.sleep(0.3); s.recv(4096)
for c in ["task-stats", "sys-stats"]:
    s.sendall(c.encode() + b"\r\n"); time.sleep(1.0); out = b""; s.settimeout(0.5)
    try:
        while True:
            d = s.recv(8192)
            if not d: break
            out += d
    except socket.timeout: pass
    print(out.decode(errors="replace")); print(f"(TCP reply bytes for {c}: {len(out)})")
s.sendall(b"quit\r\n"); s.close()
PY
} 2>&1 | tee "$LOG"
