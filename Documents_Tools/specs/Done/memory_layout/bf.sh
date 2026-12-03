#!/bin/bash
# Build CM7 then CM4 (Release_Combined) and flash the CM4 hex (CM7 is embedded in it).
cd /home/sofian/UserWorkspace/STM32CubeIDE/workspace_SCE-CC_Firmware/SCE-CC_Firmware || exit 1
export PATH=$(ls -d /opt/st/stm32cubeide_*/plugins/com.st.stm32cube.ide.mcu.externaltools.gnu-tools-for-stm32.14.3*/tools/bin | head -1):$PATH
L=${TMPDIR:-/tmp}
for c in CM7 CM4; do make -C $c/Release_Combined -j8 all > $L/bf_$c.log 2>&1 || { grep -E " error |Error " $L/bf_$c.log; exit 1; }; echo "$c built"; done
P=$(ls /opt/st/stm32cubeide_*/plugins/*cubeprogrammer.linux64*/tools/bin/STM32_Programmer_CLI | head -1)
timeout 120 $P -c port=SWD mode=UR ap=3 freq=4000 -w CM4/Release_Combined/SCE-CC_Firmware_CM4.hex -v -rst 2>&1 | sed 's/\x1b\[[0-9;]*m//g' | grep -E "verified successfully|Error|failed" | head -3
