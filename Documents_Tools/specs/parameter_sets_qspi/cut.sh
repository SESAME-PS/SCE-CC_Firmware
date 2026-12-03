#!/bin/bash
# cut.sh A|B CMD [KP]: start Save (9) or Load (8), hard-reset through the ST-LINK
# inside pause window A (after erase) or B (data written, before commit), then
# report what boot did.  Needs the AB_CUT_TEST build (3 s pauses).
S=$(dirname "$0"); POINT=$1; CMD=$2; KP=$3
P=/opt/st/stm32cubeide_2.2.0/plugins/com.st.stm32cube.ide.mcu.externaltools.cubeprogrammer.linux64_2.2.500.202603051304/tools/bin/STM32_Programmer_CLI
L=${TMPDIR:-/tmp}/sce_console.log
[ -n "$KP" ] && python3 $S/con.py -t 1 "CONTROL" "PAR:W 9 $KP f" > /dev/null
python3 $S/con.py -t 0.8 "CONTROL" > /dev/null
echo "$(date +%T) === CUT TEST: SYS:COM $CMD, hard reset in window $POINT ===" >> $L
python3 $S/con.py -t 0.8 "SYS:COM $CMD" > /dev/null          # save/load now running
[ "$POINT" = "A" ] && sleep 0.4 || sleep 3.2
$P -c port=SWD mode=HOTPLUG ap=3 -hardRst > /dev/null 2>&1
echo "$(date +%T) === hard reset sent through ST-LINK ===" >> $L
sleep 8; for i in $(seq 1 10); do [ -e /dev/serial/by-id/usb-STMicroelectronics_SCE2-bCC_235689BC5566-if00 ] && break; sleep 1; done; sleep 4
$S/quiet.sh
python3 $S/con.py -t 3 "REG:R 62 i" "REG:R 63 i" "REG:R 64 i" "REG:R 11 i" "PAR:R 9 f" | tr -d '\r' | paste - - | awk '{printf "%s %s = %s\n", $1, $2, $NF}'
