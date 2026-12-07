#!/bin/bash
# swdregs.sh [ELF] : read the ANA board I2C state over SWD (no console needed).
# Prints IDR (bit 6 SCL, bit 7 SDA), WARNINGS, ANA_TEMPERATURE (hex float),
# ADC_CONFIG_STATUS, ADC_ID, ADC_CONFIG_COUNT, ADC_CAL_STATUS and registers 65-68.
ELF=${1:-$(dirname "$0")/../../../CM4/Release_Combined/SCE-CC_Firmware_CM4.elf}
NM=$(ls /opt/st/stm32cubeide_*/plugins/com.st.stm32cube.ide.mcu.externaltools.gnu-tools-for-stm32.14.3*/tools/bin/arm-none-eabi-nm | head -1)
REGS=0x$($NM "$ELF" | awk '$3=="REGS"{print $1}')
OCD=$(ls /opt/st/stm32cubeide_*/plugins/com.st.stm32cube.ide.mcu.externaltools.openocd.linux64_*/tools/bin/openocd | head -1)
SCR=$(ls -d /opt/st/stm32cubeide_*/plugins/com.st.stm32cube.ide.mcu.debug.openocd_*/resources/openocd/st_scripts | head -1)
a() { printf "0x%08X" $(( REGS + 4*$1 )); }
out=$(timeout 30 $OCD -s $SCR -f interface/stlink-dap.cfg -c "transport select dapdirect_swd" \
  -c "set CONNECT_UNDER_RESET 0" -c "set ENABLE_LOW_POWER 0" -c "set STOP_WATCHDOG 0" \
  -c "set AP_NUM 0" -c "set GDB_PORT 3333" -c "gdb_port disabled" -c "tcl_port disabled" -c "telnet_port disabled" \
  -f target/stm32h7x.cfg -c init -c "mdw 0x58020410" -c "mdw $(a 11)" -c "mdw $(a 29)" -c "mdw $(a 44)" \
  -c "mdw $(a 46)" -c "mdw $(a 60)" -c "mdw $(a 61)" -c "mdw $(a 65) 4" -c shutdown 2>&1 | grep "^0x" | cut -d: -f2 | tr '\n' ' ')
set -- $out
temp=$(python3 -c "import struct;print(round(struct.unpack('<f',struct.pack('<I',0x$3))[0],2))")
echo "IDR=$1 WARNINGS=$((0x$2)) TEMP=$temp CFG_STATUS=$((0x$4)) ADC_ID=$((0x$5)) CFG_COUNT=$((0x$6)) CAL_STATUS=$((0x$7)) I2C_STATUS=$((0x$8)) ERRORS=$((0x$9)) RECOVERIES=$((0x${10})) APPLIED=0x${11}"
