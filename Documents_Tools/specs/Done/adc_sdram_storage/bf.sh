#!/bin/bash
# Build CM7 then CM4 (Release_Combined) and flash the CM4 hex (CM7 is embedded in it) with the ST-LINK.
# bf.sh        normal build (ADC_STORE_TEST_OVERRUN 0)
# bf.sh test   test build: sets ADC_STORE_TEST_OVERRUN to 1 for this build, then sets it back to 0
cd "$(git -C "$(dirname "$0")" rev-parse --show-toplevel)" || exit 1
export PATH=$(ls -d /opt/st/stm32cubeide_*/plugins/com.st.stm32cube.ide.mcu.externaltools.gnu-tools-for-stm32.14.3*/tools/bin | head -1):$PATH
L=${TMPDIR:-/tmp}
CFG=Common/header/application_config.h
[ "$1" = test ] && sed -i 's/#define ADC_STORE_TEST_OVERRUN      0/#define ADC_STORE_TEST_OVERRUN      1/' $CFG
for c in CM7 CM4; do make -C $c/Release_Combined -j8 all > $L/bf_$c.log 2>&1 || { grep -E " error |Error " $L/bf_$c.log; F=1; break; }; echo "$c built"; done
sed -i 's/#define ADC_STORE_TEST_OVERRUN      1/#define ADC_STORE_TEST_OVERRUN      0/' $CFG
[ -n "$F" ] && exit 1
P=$(ls /opt/st/stm32cubeide_*/plugins/*cubeprogrammer.linux64*/tools/bin/STM32_Programmer_CLI | head -1)
timeout 120 $P -c port=SWD mode=UR ap=3 freq=4000 -w CM4/Release_Combined/SCE-CC_Firmware_CM4.hex -v -rst 2>&1 | sed 's/\x1b\[[0-9;]*m//g' | grep -E "verified successfully|Error|failed" | head -3
