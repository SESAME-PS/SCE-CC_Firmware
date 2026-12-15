#!/bin/bash
# dbghold.sh CM4|CM7 SECONDS : keep OpenOCD connected to one core (C_DEBUGEN set)
# for SECONDS, then print DHCSR, the HRTIM OENR and the PC, and halt that core.
# Use: start it, make the fault within SECONDS, read the result (test T3, FH2 c).
# Reset the board after it.
CORE=${1:-CM4}; S=${2:-8}
if [ "$CORE" = CM7 ]; then OFF=DBG_CM4; T=cm7; AP=0; else OFF=DBG_CM7; T=cm4; AP=3; fi
OCD=$(ls /opt/st/stm32cubeide_*/plugins/com.st.stm32cube.ide.mcu.externaltools.openocd.linux64_*/tools/bin/openocd | head -1)
SCR=$(ls -d /opt/st/stm32cubeide_*/plugins/com.st.stm32cube.ide.mcu.debug.openocd_*/resources/openocd/st_scripts | head -1)
args=(-s "$SCR" -f interface/stlink-dap.cfg -c "transport select dapdirect_swd"
      -c "set CONNECT_UNDER_RESET 0" -c "set ENABLE_LOW_POWER 0" -c "set STOP_WATCHDOG 0"
      -c "set DUAL_CORE 1" -c "set $OFF 0" -c "set AP_NUM $AP"
      -c "gdb_port disabled" -c "tcl_port disabled" -c "telnet_port disabled"
      -f target/stm32h7x.cfg -c init -c "targets stm32h7x.$T" -c "sleep $((S * 1000))"
      -c "echo DHCSR" -c "mdw 0xE000EDF0" -c "echo OENR" -c "mdw 0x40017794"
      -c halt -c "reg pc" -c shutdown)
timeout $((S + 30)) "$OCD" "${args[@]}" 2>&1 | grep -E "^0x|DHCSR|OENR|pc \(|Error|halted"
