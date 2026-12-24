#!/bin/bash
# t17_run.sh LABEL HEX ELF STREAM : investigation of the gaps and the ANA I2C errors (spec udp_streaming, T17).
#   Flashes HEX, then 180 s of netstress.py (UDP flood from 30 s) with STREAM = none | mean | full
#   (full: 16 ch PICK 1; mean: 16 ch MEAN 48 = the same reads, 16 packets/s). Loop OFF. Records the stream
#   summary, ANA_I2C_ERRORS (register 66) and, for a T17 test build, the t17_* counters (read over SWD).
cd "$(dirname "$0")" || exit 1
LABEL=$1; HEX=$2; ELF=$3; ST=$4
export TMPDIR=${TMPDIR:-/tmp}
L=logs/t17_$(date +%F).log
R=../../../scripts/dsreg.py
CLI=${STM32_PROG:-$(ls /opt/stm32cubeprog/bin/STM32_Programmer_CLI /opt/st/stm32cubeide_*/plugins/*cubeprogrammer.linux64*/tools/bin/STM32_Programmer_CLI 2>/dev/null | head -1)}
NM=$(ls /opt/st/stm32cubeide_*/plugins/com.st.stm32cube.ide.mcu.externaltools.gnu-tools-for-stm32.14.3*/tools/bin/arm-none-eabi-nm | head -1)
counters() {
  for s in t17_blocks t17_late t17_gaps t17_gap_rows t17_delay_max t17_reads_max; do
    a=$($NM "$ELF" | awk -v s=$s '$3==s{print $1}'); [ -z "$a" ] && continue
    v=$(timeout 30 "$CLI" -c port=SWD mode=HOTPLUG ap=0 -r32 0x$a 4 2>&1 | sed 's/\x1b\[[0-9;]*m//g' | grep "^0x" | awk '{print $3}')
    printf "%s=%d " $s $((16#$v))
  done
  a=$($NM "$ELF" | awk '$3=="t17_delay"{print $1}')
  [ -n "$a" ] && echo && echo "t17_delay[ms 0..15]: $(timeout 30 "$CLI" -c port=SWD mode=HOTPLUG ap=0 -r32 0x$a 64 2>&1 | sed 's/\x1b\[[0-9;]*m//g' | grep '^0x' | cut -d: -f2 | tr '\n' ' ' | awk '{for(i=1;i<=NF;i++) printf "%d ", strtonum("0x"$i)}')"
  echo
}
{ echo "## $LABEL: $(basename "$HEX"), stream $ST, $(date -Is)"
  bash ../../../scripts/flash_stlink.sh "$HEX" 2>&1 | tail -1; sleep 45
  echo "before: $(python3 $R r:1 r:11 r:66 | tr '\n' ' ')"
  case $ST in
    full) python3 ../../../scripts/ds_stream.py 10.1.22.208 stream 1 --seconds 185 > $TMPDIR/t17s.out 2>&1 & ;;
    mean) python3 ../../../scripts/ds_stream.py 10.1.22.208 stream 1 --decimation 48 --mode mean --seconds 185 > $TMPDIR/t17s.out 2>&1 & ;;
  esac
  sleep 2; python3 ../../../test_scripts/netstress.py 180 30 --usb 2>&1 | tee $TMPDIR/netstress.out | tail -2; wait
  [ "$ST" != none ] && tail -1 $TMPDIR/t17s.out | cut -c1-220
  echo "after: $(python3 $R r:1 r:11 r:66 | tr '\n' ' ')"
  counters
} >> "$L" 2>&1
tail -8 "$L"
