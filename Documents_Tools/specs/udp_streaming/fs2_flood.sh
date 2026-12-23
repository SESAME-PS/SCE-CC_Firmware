#!/bin/bash
# fs2_flood.sh LABEL [stream] : finding F-S2 of the spec udp_streaming. netstress.py 300 30 --usb (UDP flood from
# 30 s), with or without a 16-channel stream (PICK 1). Records ANA_I2C_ERRORS (register 66) before and after,
# the stream summary and the netstress result. Run it from this folder; appends to logs/fs2_flood_<date>.log.
cd "$(dirname "$0")" || exit 1
L=logs/fs2_flood_$(date +%F).log
R=../../scripts/dsreg.py
T=../../../CM4/Middlewares/Third_Party/datastream/tools/test_stream.py
echo "## $1 ($(date -Is)), stream: ${2:-none}" >> "$L"
echo "before: $(python3 $R r:66 r:11 | tr '\n' ' ')" >> "$L"
if [ "$2" = stream ]; then python3 $T 10.1.22.208 stream 1 --seconds 310 > "${TMPDIR:-/tmp}/fs2_stream.out" 2>&1 & P=$!; sleep 3; fi
python3 ../../test_scripts/netstress.py 300 30 --usb 2>&1 | tail -2 >> "$L"
[ "$2" = stream ] && { wait $P; tail -1 "${TMPDIR:-/tmp}/fs2_stream.out" >> "$L"; }
sleep 3
echo "after: $(python3 $R r:66 r:11 | tr '\n' ' ')" >> "$L"
tail -6 "$L"
