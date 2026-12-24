#!/bin/bash
# cm7tick.sh [SECONDS] : REGRESSION B6 (first test T1 of the spec cm7_hal_tick).
# Reads the HAL tick (uwTick) of CM7 (AP0) and of CM4 (AP3) over SWD (ST-LINK,
# hot plug, no halt), with the host time, at the start and after SECONDS
# (default 120). Prints the rate of each core against the host clock and the
# CM7/CM4 ratio. A correct CM7 tick gives a ratio of 1.000 +/- 0.001.
# The time of one SWD read (about 0.3 s) adds a jitter: keep SECONDS >= 100.
# PROBE=jlink uses the J-Link (JLinkExe, devices STM32H747XI_M7 / _M4) instead of the ST-LINK.
ROOT=$(git -C "$(dirname "$0")" rev-parse --show-toplevel)
SECS=${1:-120}
E7=${ELF7:-$ROOT/CM7/Release_Combined/SCE-CC_Firmware_CM7.elf}
E4=${ELF4:-$ROOT/CM4/Release_Combined/SCE-CC_Firmware_CM4.elf}
T=$(ls -d /opt/st/stm32cubeide_*/plugins/com.st.stm32cube.ide.mcu.externaltools.gnu-tools-for-stm32.14.3*/tools/bin | head -1)
CLI=${STM32_PROG:-$(ls /opt/stm32cubeprog/bin/STM32_Programmer_CLI /opt/st/stm32cubeide_*/plugins/*cubeprogrammer.linux64*/tools/bin/STM32_Programmer_CLI 2>/dev/null | head -1)}
J=$(ls -d /opt/st/stm32cubeide_*/plugins/com.st.stm32cube.ide.mcu.externaltools.jlink.linux64_*/tools/bin 2>/dev/null | head -1)
sym() { echo 0x$("$T/arm-none-eabi-nm" "$1" | awk '$3=="uwTick"{print $1}'); }
# rd32 AP ADDR : print one 32-bit word in hex (AP 0 = CM7, AP 3 = CM4)
rd32() {
  if [ "${PROBE:-stlink}" = jlink ]; then
    local dev=STM32H747XI_M7; [ "$1" = 3 ] && dev=STM32H747XI_M4
    printf 'connect\nmem32 %s 1\nexit\n' "$2" | timeout 60 "$J/JLinkExe" -NoGui 1 -device $dev -if SWD -speed 4000 \
      -autoconnect 1 2>&1 | grep -E "^[0-9A-F]{8} = " | head -1 | awk '{print $3}'
  else
    timeout 60 "$CLI" -c port=SWD mode=HOTPLUG ap=$1 -r32 "$2" 1 2>&1 | sed 's/\x1b\[[0-9;]*m//g' | grep "^0x" | awk '{print $3}'
  fi
}
A7=$(sym "$E7"); A4=$(sym "$E4")
# rd AP ADDR : print "<host time in s> <value in decimal>"; the host time is the middle of the read
rd() {
  local t0 v t1
  t0=$(date +%s.%N)
  v=$(rd32 "$1" "$2")
  t1=$(date +%s.%N)
  [ -z "$v" ] && { echo "read error: ap=$1 $2" >&2; exit 1; }
  echo "$(echo "($t0+$t1)/2" | bc -l) $((16#$v))"
}
echo "# cm7tick.sh $(date -Iseconds) interval ${SECS} s, uwTick CM7 $A7, CM4 $A4"
echo "CM7 DHCSR=0x$(rd32 0 0xE000EDF0)"
read h7a c7a < <(rd 0 "$A7"); read h4a c4a < <(rd 3 "$A4")
echo "start: CM7 uwTick=$c7a ms, CM4 uwTick=$c4a ms"
sleep "$SECS"
read h7b c7b < <(rd 0 "$A7"); read h4b c4b < <(rd 3 "$A4")
echo "end:   CM7 uwTick=$c7b ms, CM4 uwTick=$c4b ms"
python3 - "$h7a" "$c7a" "$h7b" "$c7b" "$h4a" "$c4a" "$h4b" "$c4b" <<'EOF'
import sys
h7a, c7a, h7b, c7b, h4a, c4a, h4b, c4b = map(float, sys.argv[1:])
d7, d4 = c7b - c7a, c4b - c4a
print(f"CM7 uwTick: +{d7:.0f} ms in {h7b-h7a:.2f} s of host time: rate {d7/1000/(h7b-h7a):.4f}")
print(f"CM4 uwTick: +{d4:.0f} ms in {h4b-h4a:.2f} s of host time: rate {d4/1000/(h4b-h4a):.4f}")
# Both deltas use the same read order, so the read time cancels in the ratio.
r = d7 / d4
print(f"T1 ratio CM7/CM4 = {r:.4f} -> {'PASS' if abs(r - 1) <= 0.001 else 'FAIL'} (1.000 +/- 0.001)")
EOF
