#!/bin/bash
# monitor.sh N [new] : read the I2C state N times on the console (about 1 s each).
# Columns: time, WARNINGS, ANA_TEMPERATURE, and with "new" also ANA_I2C_STATUS,
# ANA_I2C_ERRORS, ANA_I2C_RECOVERIES, ANA_GPIO_APPLIED (registers 65-68).
cd "$(dirname "$0")"
R=("REG:R 11 i" "REG:R 29 f"); [ "$2" = new ] && R+=("REG:R 65 i" "REG:R 66 i" "REG:R 67 i" "REG:R 68 i")
for i in $(seq 1 $1); do
  v=$(python3 con.py -t 0.8 "${R[@]}" | grep -v "REG:R" | grep -v '^$' | tr '\n' ' ')
  echo "$(date +%H:%M:%S.%N | cut -c1-12) $v"
done
