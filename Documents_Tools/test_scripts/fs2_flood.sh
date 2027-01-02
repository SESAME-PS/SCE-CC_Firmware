#!/bin/bash
# fs2_flood.sh LABEL [stream] : finding F-S2 of the spec udp_streaming. netstress.py 300 30 --usb (UDP flood from
# 30 s), with or without a 16-channel stream (PICK 1). Records ANA_I2C_ERRORS before and after,
# the stream summary and the netstress result. Run it from the spec folder; appends to logs/fs2_flood_<date>.log there.
H=$(cd "$(dirname "$0")" && pwd)
mkdir -p logs
L=logs/fs2_flood_$(date +%F).log
R=$H/../scripts/dsreg.py
T=$H/../../CM4/Middlewares/Third_Party/datastream/tools/test_stream.py
echo "## $1 ($(date -Is)), stream: ${2:-none}" >> "$L"
echo "before: $(python3 $R r:ANA_I2C_ERRORS r:WARNINGS | tr '\n' ' ')" >> "$L"
if [ "$2" = stream ]; then python3 $T 10.1.22.208 stream 1 --seconds 310 > "${TMPDIR:-/tmp}/fs2_stream.out" 2>&1 & P=$!; sleep 3; fi
python3 $H/netstress.py 300 30 --usb 2>&1 | tail -2 >> "$L"
[ "$2" = stream ] && { wait $P; tail -1 "${TMPDIR:-/tmp}/fs2_stream.out" >> "$L"; }
sleep 3
echo "after: $(python3 $R r:ANA_I2C_ERRORS r:WARNINGS | tr '\n' ' ')" >> "$L"
tail -6 "$L"
