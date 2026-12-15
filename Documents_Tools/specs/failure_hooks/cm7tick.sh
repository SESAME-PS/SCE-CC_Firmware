#!/bin/bash
# cm7tick.sh [ELF] : read the CM7 DHCSR and HAL tick (uwTick) over SWD, twice with
# 2 s between them, with no halt. Shows if CM7 runs, and how long since its last reset.
ROOT=$(git -C "$(dirname "$0")" rev-parse --show-toplevel)
ELF=${1:-$ROOT/CM7/Release_Combined/SCE-CC_Firmware_CM7.elf}
T=$(ls -d /opt/st/stm32cubeide_*/plugins/com.st.stm32cube.ide.mcu.externaltools.gnu-tools-for-stm32.14.3*/tools/bin | head -1)
CLI=/opt/stm32cubeprog/bin/STM32_Programmer_CLI
TICK=0x$("$T/arm-none-eabi-nm" "$ELF" | awk '$3=="uwTick"{print $1}')
read7() {
  timeout 60 "$CLI" -c port=SWD mode=HOTPLUG ap=0 -r32 "$1" 1 2>&1 | sed 's/\x1b\[[0-9;]*m//g' | grep "^0x" | awk '{print $3}'
}
echo "CM7 DHCSR=0x$(read7 0xE000EDF0)"
echo "CM7 uwTick=$((16#$(read7 "$TICK"))) ms"
sleep 2
echo "CM7 uwTick 2 s later=$((16#$(read7 "$TICK"))) ms"
