#!/bin/bash
# regs.sh : read the ANA board I2C state and the ADC state on the console.
# Read-only register indices: WARNINGS 11, ANA_TEMPERATURE 29,
# ADC_CONFIG_STATUS 44, ADC_ID 46, ADC_CONFIG_COUNT 60, ADC_CAL_STATUS 61.
# New in this spec: ANA_I2C_STATUS 65, ANA_I2C_ERRORS 66,
# ANA_I2C_RECOVERIES 67, ANA_GPIO_APPLIED 68 (absent on master).
cd "$(dirname "$0")"
python3 con.py -t 6 "REG:R 11 i" "REG:R 29 f" "REG:R 44 i" "REG:R 46 i" "REG:R 60 i" "REG:R 61 i" \
  "REG:R 65 i" "REG:R 66 i" "REG:R 67 i" "REG:R 68 i"
