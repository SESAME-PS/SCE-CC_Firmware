#!/bin/sh
#
# Builds and runs the waveform generator host test harness.
#
# Compiles the REAL firmware module (CM7/application/source/waveform.c) natively
# - no copy, no reimplementation - so what is measured is what runs on the target.
#
# Four binaries are built so the module's compile-time parameters are themselves
# under test, not just their default values:
#   tw          default configuration (512-entry table, trapezoid ramp 0.25)
#   tw_ramp50   trapezoid ramp 0.5, which must collapse onto the triangle
#   tw_tbl256   256-entry table   } to confirm the LUT error really scales as
#   tw_tbl1024  1024-entry table  } 1/N^2 rather than just meeting one bound
#
# Usage:  ./build.sh          build and run everything
#         ./build.sh clean    remove binaries and generated CSV

set -e
cd "$(dirname "$0")"

if [ "$1" = "clean" ]; then
    rm -f tw tw_ramp50 tw_tbl256 tw_tbl1024 waveform_cycle.csv
    echo "cleaned"
    exit 0
fi

CC=${CC:-gcc}
WAVEFORM_SRC=../../CM7/application/source/waveform.c
WAVEFORM_INC=../../CM7/application/header

CFLAGS="-std=c99 -Wall -Wextra -O2 -I$WAVEFORM_INC"
SRC="test_waveform.c $WAVEFORM_SRC"
LIBS="-lm"

echo "== building with $($CC --version | head -1) =="
$CC $CFLAGS -o tw         $SRC $LIBS
$CC $CFLAGS -o tw_ramp50  $SRC $LIBS -DWAVEFORM_TRAPEZOID_RAMP_FRACTION=0.5f
$CC $CFLAGS -o tw_tbl256  $SRC $LIBS -DWAVEFORM_SIN_TABLE_SIZE=256u  -DWAVEFORM_SIN_TABLE_BITS=8u
$CC $CFLAGS -o tw_tbl1024 $SRC $LIBS -DWAVEFORM_SIN_TABLE_SIZE=1024u -DWAVEFORM_SIN_TABLE_BITS=10u
echo "== build OK =="

rc=0
./tw || rc=$?

echo ""
echo "==========================================================================="
echo " Compile-time parameter variants"
echo "==========================================================================="
./tw_ramp50 --ramp-equiv || rc=$?
echo " Sine LUT error vs table size (expect the error to fall as 1/N^2):"
./tw_tbl256  --lut-only || rc=$?
./tw         --lut-only || rc=$?
./tw_tbl1024 --lut-only || rc=$?

echo ""
if [ $rc -eq 0 ]; then
    echo "OVERALL: PASS"
else
    echo "OVERALL: FAIL (exit $rc)"
fi
exit $rc
