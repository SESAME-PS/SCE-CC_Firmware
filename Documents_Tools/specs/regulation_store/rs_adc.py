#!/usr/bin/env python3
"""rs_adc.py [COUNT] : REGRESSION A1, mean and standard deviation of REGS.ADC (volts) over COUNT reads."""
import sys
sys.argv, n = ['rs_live.py', 'none'], int(sys.argv[1]) if len(sys.argv) > 1 else 200
import os, statistics
exec(open(os.path.join(os.path.dirname(os.path.abspath(__file__)), 'rs_live.py')).read().split('cmd = sys.argv')[0])
rows = []
for _ in range(n):                      # REGS.ADC is refreshed at 100 Hz
    rows.append([rdf(f"ADC{k}") for k in range(8)]); time.sleep(0.02)
for k, col in enumerate(zip(*rows)):
    print(f'ADC{k} {statistics.mean(col):10.6f} V  sd {statistics.pstdev(col)*1e6:7.1f} uV')
