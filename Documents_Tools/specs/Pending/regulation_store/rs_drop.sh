#!/bin/bash
# rs_drop.sh CM7.elf : regulation_store test T8, the drop path of the ADC store.
# Writes 1 into m_copy_busy over SWD (no halt), so CM7 finds each next block "still
# copying" and drops it; then writes 0. Pass: blocks_dropped goes up while it is 1 and
# stays the same after it; blocks_written goes up again; ADC:STORE then shows 0 bad
# headers and 1 gap.
cd "$(dirname "$0")" || exit 1
P=${STM32_PROG:-$(ls /opt/stm32cubeprog/bin/STM32_Programmer_CLI /opt/st/stm32cubeide_*/plugins/*cubeprogrammer.linux64*/tools/bin/STM32_Programmer_CLI 2>/dev/null | head -1)}
NM=$(ls /opt/st/stm32cubeide_*/plugins/*gnu-tools-for-stm32.14.3*/tools/bin/arm-none-eabi-nm | head -1)
BUSY=0x$("$NM" "$1" | awk '$3=="m_copy_busy"{print $1}')
STORE=0x$("$NM" "$1" | awk '$3=="ADC_STORE"{print $1}')
WRITTEN=$(printf '0x%08X' $((STORE + 2 * (64 + 250 * 64) + 12)))   # ctrl.blocks_written, then blocks_dropped
swd() { "$P" -c port=SWD mode=HOTPLUG ap=0 freq=4000 "$@" 2>&1 | sed 's/\x1b\[[0-9;]*m//g'; }
counts() { swd -r32 "$WRITTEN" 8 | awk -v t="$1" -v a="$WRITTEN" 'toupper($1)==toupper(a){print t": written 0x"$3" dropped 0x"$4}'; }
[ "$BUSY" = 0x ] && { echo "m_copy_busy not found in $1"; exit 1; }
counts "before      "
swd -w8 "$BUSY" 0x01 > /dev/null; sleep 1; counts "busy forced "
swd -w8 "$BUSY" 0x00 > /dev/null; sleep 1; counts "released    "
sleep 1; counts "1 s later   "
python3 ../../../scripts/con.py -t 4 "ADC:STORE"
