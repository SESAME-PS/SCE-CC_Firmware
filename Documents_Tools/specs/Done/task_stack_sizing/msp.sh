#!/bin/bash
# msp.sh cm4|cm7 : test T6 (spec task_stack_sizing). Read the main stack area of one core
# over SWD (ST-LINK; CM7 ap=0, CM4 ap=3) without a halt, and count the 0xA5A5A5A5 fill
# words from the bottom: that is the lowest free MSP since the boot (msp_fill.h).
W=$(dirname "$0")/../../../..
case "$1" in cm4) ELF=$W/CM4/Release_Combined/SCE-CC_Firmware_CM4.elf; AP=3;;
             cm7) ELF=$W/CM7/Release_Combined/SCE-CC_Firmware_CM7.elf; AP=0;;
             *) echo "msp.sh cm4|cm7"; exit 1;; esac
T=$(ls -d /opt/st/stm32cubeide_*/plugins/com.st.stm32cube.ide.mcu.externaltools.gnu-tools-for-stm32.14.3*/tools/bin | head -1)
TOP=0x$($T/arm-none-eabi-nm "$ELF" | awk '$3=="_estack"{print $1}')
SIZE=0x$($T/arm-none-eabi-nm "$ELF" | awk '$3=="_Min_Stack_Size"{print $1}')
BOT=$(printf "0x%08X" $((TOP - SIZE)))
words=$(timeout 60 /opt/stm32cubeprog/bin/STM32_Programmer_CLI -c port=SWD mode=HOTPLUG ap=$AP -r32 $BOT $((SIZE)) 2>&1 \
  | sed 's/\x1b\[[0-9;]*m//g' | grep "^0x" | cut -d: -f2 | tr -s ' ' '\n' | grep -v '^$')
free=0; for w in $words; do [ "$w" = A5A5A5A5 ] || break; free=$((free + 1)); done
echo "$1 MSP $BOT..$TOP: $((free * 4)) of $((SIZE)) bytes free ($((100 * free * 4 / SIZE)) %)"
