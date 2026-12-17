#!/bin/bash
# S3 forced-overrun check. Needs the test build (bf.sh test) on the board.
# Before: ADC:STORE with no drop. Then: ADC:STORE OVERRUN forces one long copy.
# After: ADC:STORE 2 s later (the flagged header is in the ring), and 5 s later
# (the ring holds 4 s, so the flagged header has left it; the counters stay).
# Output goes to logs/s3_overrun_<date>.log.
cd "$(dirname "$0")" || exit 1
mkdir -p logs; OUT=logs/s3_overrun_$(date +%Y%m%d_%H%M%S).log
{
  echo "=== before"; python3 con.py -t 2 "ADC:STORE"
  echo "=== force";  python3 con.py -t 2 "ADC:STORE OVERRUN"
  sleep 2
  echo "=== after 2 s"; python3 con.py -t 2 "ADC:STORE"
  sleep 3
  echo "=== after 5 s (flagged header has left the ring)"; python3 con.py -t 2 "ADC:STORE"
  echo "=== force 3 more"; for i in 1 2 3; do python3 con.py -t 1 "ADC:STORE OVERRUN"; done
  echo "=== after"; python3 con.py -t 2 "ADC:STORE"
} 2>&1 | tee $OUT
