#!/bin/sh
#
# Builds and runs the feedback anti-alias filter host test harness.
#
# Compiles the REAL firmware module - CM7/application/source/biquad.c - against
# the REAL configuration header (Common/header/timebase_config.h). No copy, no
# reimplementation: what is measured is what runs on the target.
#
# One binary per table entry, so the module's compile-time parameter - which
# entry is the default - is itself under test rather than only its shipped
# value. Most families sweep the whole table regardless; what the variants
# exercise is each default's own reachability, the biquad_init() fallback and
# the assertions.
#
#   ff          the shipped default, BIQUAD_CORNER_FS_DIV_32 - the entry that
#               pairs with the default regulation divider of 4
#   ff_fsN      BIQUAD_CORNER_FS_DIV_N for every other N in the table
#
# Usage:  ./build.sh          build and run everything
#         ./build.sh clean    remove binaries and generated output

set -e
cd "$(dirname "$0")"

# Every divisor in the table. Kept here rather than derived so that adding a row
# to biquad.h without adding it here is visible as a missing variant line.
DIVISORS="4 6 8 12 16 24 32 48 64 96 128 192 256 384 512"

VARIANTS=""
for d in $DIVISORS; do
    VARIANTS="$VARIANTS ff_fs$d"
done

if [ "$1" = "clean" ]; then
    rm -f ff $VARIANTS *.exe filter_response.csv chain_foldin.csv
    echo "cleaned"
    exit 0
fi

CC=${CC:-gcc}
APP_SRC=../../CM7/application/source
APP_INC=../../CM7/application/header
COMMON_INC=../../Common/header

# C11 rather than C99: the module uses _Static_assert to reject a filter order
# or stage count it does not implement, and to catch a table row added to the
# enum without coefficients. The firmware itself builds -std=gnu11.
CFLAGS="-std=c11 -Wall -Wextra -O2 -I. -I$APP_INC -I$COMMON_INC"
SRC="main.c harness.c model.c test_biquad.c test_antialias.c $APP_SRC/biquad.c"
LIBS="-lm"

echo "== building with $($CC --version | head -1) =="
$CC $CFLAGS -o ff $SRC $LIBS
for d in $DIVISORS; do
    $CC $CFLAGS -o "ff_fs$d" $SRC $LIBS \
        "-DBIQUAD_CORNER_DEFAULT=BIQUAD_CORNER_FS_DIV_$d"
done
echo "== build OK =="

rc=0
./ff || rc=$?

echo ""
echo "==========================================================================="
echo " Compile-time variants: every selectable default under test"
echo "==========================================================================="
echo ""
line=""
for d in $DIVISORS; do
    if ./"ff_fs$d" >/dev/null 2>&1; then
        line="$line fs/$d"
    else
        line="$line fs/$d:FAILED"
        rc=1
    fi
done
echo "  $line"

echo ""
if [ $rc -eq 0 ]; then
    echo "OVERALL: PASS"
else
    echo "OVERALL: FAIL (exit $rc)"
fi
exit $rc
