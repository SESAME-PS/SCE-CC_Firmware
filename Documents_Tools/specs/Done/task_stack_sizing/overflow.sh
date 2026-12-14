#!/bin/bash
# overflow.sh [ELF] : test T4 (spec task_stack_sizing). Halt CM4 over SWD (ST-LINK, ap=3),
# print the PC and its function, and the task name that the stack overflow hook stored
# in g_stack_overflow_task (empty: no overflow found). CM4 stays halted.
ELF=${1:-$(dirname "$0")/../../../../CM4/Release_Combined/SCE-CC_Firmware_CM4.elf}
T=$(ls -d /opt/st/stm32cubeide_*/plugins/com.st.stm32cube.ide.mcu.externaltools.gnu-tools-for-stm32.14.3*/tools/bin | head -1)
CLI=/opt/stm32cubeprog/bin/STM32_Programmer_CLI
C="-c port=SWD mode=HOTPLUG ap=3"
A=$($T/arm-none-eabi-nm "$ELF" | awk '$3=="g_stack_overflow_task"{print $1}')
pc=$(timeout 60 $CLI $C -halt -coreReg 2>&1 | sed 's/\x1b\[[0-9;]*m//g' | awk '$1=="PC"{print $3}')
echo "PC=$pc $($T/arm-none-eabi-addr2line -f -e "$ELF" $pc | head -1)"
hex=$(timeout 60 $CLI $C -r8 0x$A 16 2>&1 | sed 's/\x1b\[[0-9;]*m//g' | grep "^0x" | cut -d: -f2 | tr -d ' \n')
echo "g_stack_overflow_task=\"$(echo $hex | xxd -r -p | tr -d '\0')\""
