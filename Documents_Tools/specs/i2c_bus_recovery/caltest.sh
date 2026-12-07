#!/bin/bash
# caltest.sh CMD : run system command CMD (10 chip calibration, 11 fine
# calibration) and follow ADC_CAL_STATUS (register 61) until it is no longer
# 1 (RUNNING). Prints the offset trims (parameters 96-103) before and after.
cd "$(dirname "$0")"
trims() { local a=(); for p in $(seq 96 103); do a+=("PAR:R $p i"); done
          python3 con.py -t 4 "${a[@]}" 2>/dev/null | grep -v PAR | grep -v '^$' | tr '\n' ' '; }
echo "trims before: $(trims)"
t0=$(date +%s.%N)
python3 con.py -t 1 "CONTROL" "SYS:COM $1" | grep -v "SYS:COM" | grep -v '^$' | tr '\n' ' '; echo
while :; do
  st=$(python3 con.py -t 0.4 "REG:R 61 i" | grep -v REG | grep -v '^$' | head -1)
  printf "t=%5.1f s ADC_CAL_STATUS=%s\n" $(echo "$(date +%s.%N) - $t0" | bc) "$st"
  [ "$st" != 1 ] && [ -n "$st" ] && break
done
echo "trims after:  $(trims)"
