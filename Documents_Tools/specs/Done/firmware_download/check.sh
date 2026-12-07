#!/usr/bin/env bash
# Test of target T1 (spec firmware_download.md): is the firmware download code removed?
# Run it from the repository root, after a CM7 and CM4 build.
#   check.sh            static test only (source, map file)
#   check.sh <board-ip> also try a TCP connection to port 2025 on the board
# Exit status 0 = PASS (no firmware download code), 1 = FAIL (code found).
set -u
fail=0

echo "== 1. Source references (CM4, Common; not Middlewares, not the *.bak backup files)"
refs=$(git grep -n -e 'firmware\.h' -e 'FIRMWARE_DL_' -e 'task_app_firmware_create' \
        -e 'prvOpenTCPServerSocket' -e 'prvGracefulShutdown' -- CM4 Common ':!CM4/Middlewares' ':!*.bak')
if [ -n "$refs" ]; then echo "$refs"; echo "FAIL: $(echo "$refs" | wc -l) references"; fail=1
else echo "PASS: 0 references"; fi

echo "== 2. Files"
for f in CM4/application/source/firmware.c CM4/application/header/firmware.h; do
    if [ -e "$f" ]; then echo "FAIL: $f is there"; fail=1; else echo "PASS: $f is not there"; fi
done

echo "== 3. CM4 map file (firmware.o, old socket helpers of the application)"
# TCPCommandConsole.o (FreeRTOS Middlewares) has its own static helpers with the
# same names; count only the input sections of application objects.
map=CM4/Release_Combined/SCE-CC_Firmware_CM4.map
if [ -f "$map" ]; then
    n=$(grep -A1 -e 'firmware\.o' -e 'prvOpenTCPServerSocket' -e 'prvGracefulShutdown' "$map" \
        | grep -c -e 'application/source/')
    if [ "$n" -gt 0 ]; then echo "FAIL: $n lines in $map"; fail=1; else echo "PASS: 0 lines in $map"; fi
else
    echo "SKIP: no $map (build CM4 first)"
fi

if [ $# -ge 1 ]; then
    echo "== 4. TCP port 2025 on $1 (must refuse)"
    if timeout 3 bash -c "exec 3<>/dev/tcp/$1/2025" 2>/dev/null; then
        echo "FAIL: port 2025 accepts a connection"; fail=1
    else
        echo "PASS: port 2025 does not accept a connection"
    fi
fi

[ $fail -eq 0 ] && echo "RESULT: PASS" || echo "RESULT: FAIL"
exit $fail
