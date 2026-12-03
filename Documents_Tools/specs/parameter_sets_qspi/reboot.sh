#!/bin/bash
# Reset firmware (command 255), wait for the USB console, silence the info page.
S=$(dirname "$0"); P=/dev/serial/by-id/usb-STMicroelectronics_SCE2-bCC_235689BC5566-if00
python3 $S/con.py -t 0.5 "CONTROL" "SYS:COM 255" > /dev/null
sleep 8; for i in $(seq 1 10); do [ -e $P ] && break; sleep 1; done; sleep 4
$S/quiet.sh
