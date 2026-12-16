#!/bin/bash
# stack18.sh LABEL [N] : the [DS] TCP stack from a fresh boot (command 255),
# before and after N rounds (default 3) of range changes on ADC7 over the
# datastream: for each code 0-11 a parameter write and a command 18
# (ADC_CONFIGURE). At the end ADC7 is at its old code again.
# Appends to logs/stack18.txt.
cd "$(dirname "$0")"
CON=../Done/task_stack_sizing/con.py
L=logs/stack18.txt
N=${2:-3}
python3 -c "import t_range as t; d=t.Ds('10.1.22.208'); d.command(255)" 2>/dev/null
sleep 15
ds() { python3 $CON -t 3 task-stats | grep "DS\] TCP"; }
echo "=== $(date '+%F %T') $1, $N rounds" >> $L
echo "boot:          $(ds)" | tee -a $L
python3 - "$N" <<'PY' | tee -a $L
import sys, t_range as t
d = t.Ds('10.1.22.208'); old = d.par('AD7606_RANGE', 6); bad = 0
for r in range(int(sys.argv[1])):
    for code in list(range(12)) + [old]:
        d.set_par('AD7606_RANGE', 6, code)
        reply, status = d.configure()
        bad += (reply != 0) or (status != 1)
print('commands 18: %d, not OK: %d' % (int(sys.argv[1]) * 13, bad))
PY
echo "after rounds:  $(ds)" | tee -a $L
