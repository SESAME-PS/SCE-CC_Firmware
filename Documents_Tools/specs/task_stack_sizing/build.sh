#!/bin/bash
# build.sh [clean] : build CM7, then CM4 (Release_Combined), and print the number of warnings.
# The CM4 .hex holds the CM7 image too: flash it with Done/i2c_bus_recovery/flash.sh.
cd "$(git -C "$(dirname "$0")" rev-parse --show-toplevel)" || exit 1
export PATH=$(ls -d /opt/st/stm32cubeide_*/plugins/com.st.stm32cube.ide.mcu.externaltools.gnu-tools-for-stm32.14.3*/tools/bin | head -1):$PATH
L=${TMPDIR:-/tmp}
for c in CM7 CM4; do
  [ "$1" = clean ] && make -C $c/Release_Combined clean > /dev/null 2>&1
  make -C $c/Release_Combined -j8 all > $L/build_$c.log 2>&1 || { grep -E " error |Error " $L/build_$c.log | head; exit 1; }
  echo "$c built, warnings: $(grep -c 'warning:' $L/build_$c.log) (log $L/build_$c.log)"
done
