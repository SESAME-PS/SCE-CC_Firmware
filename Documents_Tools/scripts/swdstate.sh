#!/bin/bash
# swdstate.sh CM4|CM7 [ELF] : read the state of one core over SWD (ST-LINK, hot plug).
# Prints DHCSR (S_LOCKUP = bit 19, S_HALT = bit 17) before the halt, then halts
# the core and prints PC, LR, xPSR with the function of the PC, the fault status
# registers (CFSR, HFSR, MMFAR, BFAR) and the HRTIM output enable (OENR: bit 0
# TA1, bit 1 TA2, bit 3 TB2). The core stays halted: reset the board after.
CORE=${1:-CM4}
if [ "$CORE" = CM7 ]; then AP=0; DEF=CM7/Release_Combined/SCE-CC_Firmware_CM7.elf
else AP=3; DEF=CM4/Release_Combined/SCE-CC_Firmware_CM4.elf; fi
ROOT=$(git -C "$(dirname "$0")" rev-parse --show-toplevel)
ELF=${2:-$ROOT/$DEF}
T=$(ls -d /opt/st/stm32cubeide_*/plugins/com.st.stm32cube.ide.mcu.externaltools.gnu-tools-for-stm32.14.3*/tools/bin | head -1)
CLI=${STM32_PROG:-$(ls /opt/stm32cubeprog/bin/STM32_Programmer_CLI /opt/st/stm32cubeide_*/plugins/*cubeprogrammer.linux64*/tools/bin/STM32_Programmer_CLI 2>/dev/null | head -1)}
C="-c port=SWD mode=HOTPLUG ap=$AP"
clean() { sed 's/\x1b\[[0-9;]*m//g'; }
rd() { timeout 60 $CLI $C -r32 $1 1 2>&1 | clean | grep "^0x" | awk '{print $3}'; }
dhcsr=$(rd 0xE000EDF0)
echo "$CORE DHCSR=0x$dhcsr (before halt)"
regs=$(timeout 60 $CLI $C -halt -coreReg 2>&1 | clean)
for r in PC LR XPSR; do
  v=$(echo "$regs" | awk -v r=$r '$1==r{print $3}')
  f=""; [ "$r" != XPSR ] && f=$($T/arm-none-eabi-addr2line -f -e "$ELF" $v | head -1)
  echo "$r=$v $f"
done
echo "CFSR=0x$(rd 0xE000ED28) HFSR=0x$(rd 0xE000ED2C) MMFAR=0x$(rd 0xE000ED34) BFAR=0x$(rd 0xE000ED38)"
echo "HRTIM OENR=0x$(rd 0x40017794)"
