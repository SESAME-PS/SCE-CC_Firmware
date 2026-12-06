#!/bin/bash
# stflash.sh HEX : flash a combined CM4 hex (it holds the CM7 image too) with the ST-LINK
# (work rig), verify it, and reset the board. The option bytes are not changed.
P=$(ls /opt/st/stm32cubeide_*/plugins/*cubeprogrammer.linux64*/tools/bin/STM32_Programmer_CLI | head -1)
timeout 180 $P -c port=SWD mode=UR ap=3 freq=4000 -w "$1" -v -rst 2>&1 | sed 's/\x1b\[[0-9;]*m//g' | grep -E "verified successfully|Error|failed" | head -3
