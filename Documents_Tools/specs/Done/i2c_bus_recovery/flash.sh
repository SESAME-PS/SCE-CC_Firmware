#!/bin/bash
# flash.sh HEX : flash a combined CM4 hex (it holds the CM7 image too) with
# the ST-LINK, verify it, and reset the board. The option bytes do not change.
CLI=/opt/stm32cubeprog/bin/STM32_Programmer_CLI
timeout 180 $CLI -c port=SWD mode=UR ap=3 freq=4000 -w "$1" -v -rst 2>&1 \
  | sed 's/\x1b\[[0-9;]*m//g' | grep -E "verified successfully|Error|failed" | head -3
