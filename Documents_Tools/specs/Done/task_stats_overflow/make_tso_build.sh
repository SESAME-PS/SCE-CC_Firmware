#!/bin/bash
# make_tso_build.sh : make the 19-task test build (spec task_stats_overflow, T1 and T2).
# Copies CM4/Release_Combined to CM4/Release_TSO (not in git), compiles tso_dummy.c with
# the same options as taskstats.c, and links it with -Wl,--wrap=vRegisterTaskStats_CLICommands.
# Build CM7 and CM4 Release_Combined first. The result is CM4/Release_TSO/SCE-CC_Firmware_CM4.hex.
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "$HERE/../../../.." && pwd)
B=$ROOT/CM4/Release_TSO
rsync -a --delete "$ROOT/CM4/Release_Combined/" "$B/"
cd "$B"
# The compile command of taskstats.c, with tso_dummy.c in its place.
CMD=$(make -n -B application/source/taskstats.o | grep "arm-none-eabi-gcc")
CMD=${CMD/..\/application\/source\/taskstats.c/$HERE\/tso_dummy.c}
CMD=${CMD//application\/source\/taskstats./tso_dummy.}
eval "$CMD"
grep -q tso_dummy.o objects.list || echo '"./tso_dummy.o"' >> objects.list
sed -i 's#-o "SCE-CC_Firmware_CM4.elf" @"objects.list"#-o "SCE-CC_Firmware_CM4.elf" @"objects.list" -Wl,--wrap=vRegisterTaskStats_CLICommands#' makefile
rm -f SCE-CC_Firmware_CM4.elf
make -j16 all 2>&1 | grep -E "warning|error|bss|filename" || true
arm-none-eabi-nm SCE-CC_Firmware_CM4.elf | grep -E "__wrap_vRegister|prvTsoDummyTask"
