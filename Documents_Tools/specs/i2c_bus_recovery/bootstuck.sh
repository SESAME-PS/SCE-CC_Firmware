#!/bin/bash
# bootstuck.sh : boot test with a stuck bus that stays stuck through the reset.
# 1. stuck.sh none: the TCA9555 holds SDA low, CM4 halted.
# 2. openocd: NRST reset with CM4 halted at the reset vector; read SCL/SDA
#    (GPIOB clock on, PB6/PB7 as inputs, because the reset state is analog).
# 3. CM4 runs; it boots with the stuck bus.
# Then swdregs.sh shows the result.
cd "$(dirname "$0")"
./stuck.sh none
OCD=$(ls /opt/st/stm32cubeide_*/plugins/com.st.stm32cube.ide.mcu.externaltools.openocd.linux64_*/tools/bin/openocd | head -1)
SCR=$(ls -d /opt/st/stm32cubeide_*/plugins/com.st.stm32cube.ide.mcu.debug.openocd_*/resources/openocd/st_scripts | head -1)
timeout 60 $OCD -s $SCR -f interface/stlink-dap.cfg -c "transport select dapdirect_swd" -c "set DUAL_CORE 1" \
  -c "set CONNECT_UNDER_RESET 0" -c "set ENABLE_LOW_POWER 0" -c "set STOP_WATCHDOG 0" -c "set AP_NUM 3" \
  -c "set GDB_PORT 3333" -c "gdb_port disabled" -c "tcl_port disabled" -c "telnet_port disabled" \
  -f target/stm32h7x.cfg -c "reset_config srst_only srst_nogate" -c init -c "targets stm32h7x.cm4" \
  -c "reset halt" -c "mmw 0x580244E0 0x2 0" -c "mmw 0x58020400 0 0xF000" -c "echo IDR_AT_RESET" -c "mdw 0x58020410" \
  -c "mmw 0x58020400 0xF000 0" -c "mmw 0x580244E0 0 0x2" -c "resume" -c shutdown 2>&1 | grep -A1 IDR_AT_RESET
echo "(IDR bit 6 = SCL, bit 7 = SDA; 0x50 = SCL high, SDA low)"
