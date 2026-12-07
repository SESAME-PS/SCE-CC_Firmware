#!/bin/bash
# stuck.sh [reset|run|none] : make a real slave-held SDA on the ANA board I2C1 bus.
#
# 1. STM32_Programmer_CLI halts CM4, so the firmware does not use the bus.
# 2. openocd (fast memory writes over the ST-LINK) sets PB6 (SCL) and PB7 (SDA)
#    as open-drain GPIO and sends to the TCA9555 (0x20):
#      START, 0x40 (write), command 0x06 (config port 0), repeated START,
#      0x41 (read), one SCL low/high.
#    The expander now drives bit 7 of config port 0 (0x00 after the firmware
#    configured it), so it holds SDA low with SCL high. This is the state after
#    an MCU reset in the middle of a read (spec section 1.1).
#    The TCA9555 has no bus timeout. (The TMP117 has one: it releases SDA
#    after about 30 ms of SCL low, so it cannot be used with slow SWD writes.)
# 3. "reset" (default) resets the MCU: the boot test.
#    "run" sets the pins back to I2C1 and lets CM4 continue: the run-time test.
#    "none" leaves CM4 halted.
CLI=/opt/stm32cubeprog/bin/STM32_Programmer_CLI
C="-c port=SWD mode=HOTPLUG ap=3 freq=4000"
OCD=$(ls /opt/st/stm32cubeide_*/plugins/com.st.stm32cube.ide.mcu.externaltools.openocd.linux64_*/tools/bin/openocd | head -1)
SCR=$(ls -d /opt/st/stm32cubeide_*/plugins/com.st.stm32cube.ide.mcu.debug.openocd_*/resources/openocd/st_scripts | head -1)
MODER=0x58020400; OTYPER=0x58020404; IDR=0x58020410; ODR=0x58020414

$CLI $C -halt >/dev/null 2>&1

ocd() {
  timeout 30 $OCD -s $SCR -f interface/stlink-dap.cfg -c "transport select dapdirect_swd" \
    -c "set CONNECT_UNDER_RESET 0" -c "set ENABLE_LOW_POWER 0" -c "set STOP_WATCHDOG 0" \
    -c "set AP_NUM 0" -c "set GDB_PORT 3333" -c "gdb_port disabled" -c "tcl_port disabled" \
    -c "telnet_port disabled" -f target/stm32h7x.cfg -c "init" "$@" -c "shutdown" 2>&1
}
rd() { ocd -c "mdw $1" | grep -i "^$1" | awk '{print $2}'; }

moder=0x$(rd $MODER); otyper=0x$(rd $OTYPER); odr=$(( 0x$(rd $ODR) | 0xC0 ))
gpio=$(printf "0x%08X" $(( (moder & ~0xF000) | 0x5000 )))
af=$(printf "0x%08X" $(( (moder & ~0xF000) | 0xA000 )))
od=$(printf "0x%08X" $(( otyper | 0xC0 )))

# Build the write list. w PIN LEVEL: PIN 6 (SCL) or 7 (SDA), 1 released, 0 low.
CMDS=(-c "mww $ODR $(printf 0x%08X $odr)" -c "mww $OTYPER $od" -c "mww $MODER $gpio")
w() { if [ $2 = 1 ]; then odr=$(( odr | (1<<$1) )); else odr=$(( odr & ~(1<<$1) )); fi
      CMDS+=(-c "mww $ODR $(printf 0x%08X $odr)"); }
byte() {   # send 8 bits MSB first, then clock the ACK (SDA released)
  for i in 7 6 5 4 3 2 1 0; do
    w 7 $(( ($1 >> i) & 1 )); w 6 1; w 6 0
  done
  w 7 1; w 6 1; w 6 0
}
w 7 0; w 6 0            # START
byte 0x40               # TCA9555 write
byte 0x06               # command: config port 0
w 7 1; w 6 1; w 7 0; w 6 0   # repeated START
byte 0x41               # TCA9555 read
w 6 1                   # data bit 7: the expander drives 0; SCL stays high
CMDS+=(-c "mdw $IDR")

idr=0x$(ocd "${CMDS[@]}" | grep -i "^$IDR" | awk '{print $2}')
printf "after bit-bang: IDR=%s SCL(PB6)=%d SDA(PB7)=%d\n" $idr $(( (idr>>6)&1 )) $(( (idr>>7)&1 ))

case "$1" in
  run)  ocd -c "mww $MODER $af" >/dev/null; $CLI $C -run >/dev/null 2>&1; echo "pins back to I2C1, CM4 runs" ;;
  none) echo "CM4 halted" ;;
  *)    $CLI $C -rst >/dev/null 2>&1; echo "MCU reset" ;;
esac
