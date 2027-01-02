#!/bin/bash
# flash_stlink.sh [HEX] : flash a combined CM4 hex (it holds the CM7 image too) with the
# ST-LINK, verify it, and reset the board. The option bytes do not change.
# Default HEX: CM4/Release_Combined/SCE-CC_Firmware_CM4.hex of this repository.
# Set STM32_PROG to use another STM32_Programmer_CLI.
ROOT=$(git -C "$(dirname "$0")" rev-parse --show-toplevel)
HEX=${1:-$ROOT/CM4/Release_Combined/SCE-CC_Firmware_CM4.hex}
# Find the programmer: STM32_PROG, then the stand-alone install, then the CubeIDE plugin.
P=${STM32_PROG:-$(ls /opt/stm32cubeprog/bin/STM32_Programmer_CLI /opt/st/stm32cubeide_*/plugins/*cubeprogrammer.linux64*/tools/bin/STM32_Programmer_CLI 2>/dev/null | head -1)}
[ -x "$P" ] || { echo "STM32_Programmer_CLI not found (set STM32_PROG)"; exit 1; }
timeout 180 "$P" -c port=SWD mode=UR ap=3 freq=4000 -w "$HEX" -v -rst 2>&1 \
  | sed 's/\x1b\[[0-9;]*m//g' | grep -E "verified successfully|Error|failed" | head -3
