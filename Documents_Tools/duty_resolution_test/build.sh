#!/bin/sh
#
# Builds and runs the duty-resolution host test harness.
#
# Compiles the REAL firmware modules - CM7/application/source/timebase.c - and
# the REAL configuration header (Common/header/timebase_config.h) natively. No
# copy, no reimplementation: what is measured is what runs on the target.
#
# Several binaries are built so the modules' compile-time parameters are
# themselves under test, not just their default values:
#   dr            default configuration
#   dr_div2       clock divider power 1 - half the count clock, same duty steps
#   dr_p1000      1000 period counts, which halves the number of duty steps
#
# Usage:  ./build.sh          build and run everything
#         ./build.sh clean    remove binaries and generated output

set -e
cd "$(dirname "$0")"

if [ "$1" = "clean" ]; then
    rm -f dr dr_div2 dr_p1000 *.exe modulator_sequence.csv
    echo "cleaned"
    exit 0
fi

CC=${CC:-gcc}
APP_SRC=../../CM7/application/source
APP_INC=../../CM7/application/header
COMMON_INC=../../Common/header

CFLAGS="-std=c99 -Wall -Wextra -O2 -I. -I$APP_INC -I$COMMON_INC"
SRC="main.c harness.c test_timebase.c $APP_SRC/timebase.c"
LIBS="-lm"

echo "== building with $($CC --version | head -1) =="
$CC $CFLAGS -o dr       $SRC $LIBS
$CC $CFLAGS -o dr_div2  $SRC $LIBS -DPWM_CLOCK_DIVIDER_POWER_DEFAULT=1u
$CC $CFLAGS -o dr_p1000 $SRC $LIBS -DPWM_PERIOD_COUNTS_DEFAULT=1000u
echo "== build OK =="

rc=0
./dr || rc=$?

echo ""
echo "==========================================================================="
echo " Compile-time parameter variants"
echo "==========================================================================="
echo " Clock divider power 1 by default (count clock halved):"
./dr_div2 --timebase-only >/dev/null || rc=$?
echo "   $( [ $rc -eq 0 ] && echo PASS || echo FAIL )"
echo " Period counts 1000 by default (duty steps halved):"
./dr_p1000 --timebase-only >/dev/null || rc=$?
echo "   $( [ $rc -eq 0 ] && echo PASS || echo FAIL )"

echo ""
if [ $rc -eq 0 ]; then
    echo "OVERALL: PASS"
else
    echo "OVERALL: FAIL (exit $rc)"
fi
exit $rc
