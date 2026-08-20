#!/bin/sh
#
# Builds and runs the duty-resolution host test harness.
#
# Compiles the REAL firmware modules - CM7/application/source/timebase.c and
# duty_modulator.c - against the REAL configuration header
# (Common/header/timebase_config.h). No copy, no reimplementation: what is
# measured is what runs on the target.
#
# Six binaries are built so the modules' compile-time parameters are themselves
# under test, not just their default values:
#
#   dr             defaults: clock divider power 0, 2000 period counts,
#                  second-order modulator with dither
#   dr_div2        clock divider power 1 - half the count clock
#   dr_p1000       1000 period counts - half the duty steps
#   dr_o1          first-order modulator, dither on
#   dr_nodither    second-order modulator, dither off
#   dr_o1_nodither first order, no dither - the baseline the other three are
#                  measured against, and what this work would have been without
#                  the order and the dither
#
# The modulator variants gate on the STRUCTURAL families only (excursion bound,
# residues, duty limits, determinism), which must hold for every configuration.
# Their spectral numbers are reported side by side rather than gated - they are
# built to be worse, and that is the measurement.
#
# Usage:  ./build.sh          build and run everything
#         ./build.sh clean    remove binaries and generated output

set -e
cd "$(dirname "$0")"

BINARIES="dr dr_div2 dr_p1000 dr_o1 dr_nodither dr_o1_nodither"

if [ "$1" = "clean" ]; then
    rm -f $BINARIES *.exe modulator_sequence.csv
    echo "cleaned"
    exit 0
fi

CC=${CC:-gcc}
APP_SRC=../../CM7/application/source
APP_INC=../../CM7/application/header
COMMON_INC=../../Common/header

CFLAGS="-std=c99 -Wall -Wextra -O2 -I. -I$APP_INC -I$COMMON_INC"
SRC="main.c harness.c test_timebase.c test_modulator.c $APP_SRC/timebase.c $APP_SRC/duty_modulator.c"
LIBS="-lm"

echo "== building with $($CC --version | head -1) =="
$CC $CFLAGS -o dr             $SRC $LIBS
$CC $CFLAGS -o dr_div2        $SRC $LIBS -DPWM_CLOCK_DIVIDER_POWER_DEFAULT=1u
$CC $CFLAGS -o dr_p1000       $SRC $LIBS -DPWM_PERIOD_COUNTS_DEFAULT=1000u
$CC $CFLAGS -o dr_o1          $SRC $LIBS -DDUTY_MODULATOR_ORDER=1u
$CC $CFLAGS -o dr_nodither    $SRC $LIBS -DDUTY_MODULATOR_DITHER=0u
$CC $CFLAGS -o dr_o1_nodither $SRC $LIBS -DDUTY_MODULATOR_ORDER=1u -DDUTY_MODULATOR_DITHER=0u
echo "== build OK =="

rc=0
./dr || rc=$?

echo ""
echo "==========================================================================="
echo " Compile-time parameter variants"
echo "==========================================================================="
echo ""
echo " Time base:"
./dr_div2  --timebase-only >/dev/null || rc=$?
echo "   clock divider power 1 (count clock halved) ... ok"
./dr_p1000 --timebase-only >/dev/null || rc=$?
echo "   period counts 1000 (duty steps halved) ...... ok"

echo ""
echo " Modulator order and dither. The structural families gate; the spectral"
echo " columns are measurements - lower is better, and one tick squared is 1.0."
echo ""
printf "   %-7s %-8s %-17s %-19s %s\n" \
       "order" "dither" "worst in-band tone" "worst amplified" "seen by loop"
echo "   ---------------------------------------------------------------------------------"
./dr_o1_nodither --spectrum-only || rc=$?
./dr_o1          --spectrum-only || rc=$?
./dr_nodither    --spectrum-only || rc=$?
./dr             --spectrum-only || rc=$?

echo ""
if [ $rc -eq 0 ]; then
    echo "OVERALL: PASS"
else
    echo "OVERALL: FAIL (exit $rc)"
fi
exit $rc
