#!/bin/bash
# build_flash_jlink.sh : build CM7, then CM4 (Release_Combined), flash the CM4 hex with the
# J-Link (the CM7 image is in it), then reset the board.
cd "$(git -C "$(dirname "$0")" rev-parse --show-toplevel)" || exit 1
export PATH=$(ls -d /opt/st/stm32cubeide_*/plugins/com.st.stm32cube.ide.mcu.externaltools.gnu-tools-for-stm32.14.3*/tools/bin | head -1):$PATH
S=${TMPDIR:-/tmp}
J=$(ls -d /opt/st/stm32cubeide_*/plugins/com.st.stm32cube.ide.mcu.externaltools.jlink.linux64_*/tools/bin | head -1)
for c in CM7 CM4; do make -C $c/Release_Combined -j8 all > $S/bf_$c.log 2>&1 || { grep -E " error |Error " $S/bf_$c.log; exit 1; }; echo "$c built"; done
printf 'connect\nh\nloadfile %s/CM4/Release_Combined/SCE-CC_Firmware_CM4.hex\nexit\n' "$PWD" > $S/flash.jlink
timeout 300 $J/JLinkExe -NoGui 1 -device STM32H747XI_M7 -if SWD -speed 4000 -autoconnect 1 -CommandFile $S/flash.jlink > $S/flash.log 2>&1
grep -E -i "O\.K\.|fail|error|Skipped" $S/flash.log | head -5
printf 'connect\nr\ng\nexit\n' > $S/reset.jlink
timeout 60 $J/JLinkExe -NoGui 1 -device STM32H747XI_M4 -if SWD -speed 4000 -autoconnect 1 -CommandFile $S/reset.jlink 2>&1 | grep -E -i "fail|error" | head -3
echo "flash done"
