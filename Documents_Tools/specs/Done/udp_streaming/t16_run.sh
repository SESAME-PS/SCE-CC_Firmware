#!/bin/bash
# t16_run.sh [SECONDS] : T16 of the spec udp_streaming (target S1b), with the experiment build on the board
# (t16_pwm_experiment.patch). Run it from this folder; the log goes to logs/t16_<date>.log.
#   Loop start: V_PS_SETPOINT 1.0 (register 79, live, not saved), command 2, then 3.
#   Cases, SECONDS each (default 120): a no subscriber; b MEAN 48 all channels; c PICK 1 all channels;
#   d no stream, netstress (no flood); e as c with M = 4 (parameter 75, live), then M = 2 again.
#   Before and after each case: t16_read.py (deficit, surplus, net lost, timer count at the check),
#   MODULATOR_UNDERRUNS (register 42), ANA_I2C_ERRORS (register 66).
#   Loop stop: command 2, then 1; V_PS_SETPOINT 2.0 again.
# Environment: T16_ELF = the CM7 ELF of the experiment build (default: CM7/Release_Combined).
cd "$(dirname "$0")" || exit 1
S=${1:-120}
ELF=${T16_ELF:-../../../../CM7/Release_Combined/SCE-CC_Firmware_CM7.elf}
T=../../../../CM4/Middlewares/Third_Party/datastream/tools/test_stream.py
R=../../../scripts/dsreg.py
L=logs/t16_$(date +%F_%H%M).log
say() { echo "$*" | tee -a "$L"; }
snap() { say "$1 t16 $(python3 t16_read.py "$ELF")"; say "$1 regs $(python3 $R r:42 r:66 r:1 r:3 r:8 | tr '\n' ' ')"; }

say "# t16_run.sh $(date -Is), $S s for each case, ELF $ELF"
say "## loop start"
say "$(python3 $R r:1 r:3 r:8 p:75 rf:79 | tr '\n' ' ')"
python3 $R ctl w:79=1.0 sys:2 | tee -a "$L"; sleep 3
python3 $R ctl sys:3 | tee -a "$L"; sleep 3
say "$(python3 $R r:1 r:3 r:8 rf:30 | tr '\n' ' ')"
sleep 5

snap "a-before"; sleep "$S"; snap "a-after"

snap "b-before"; python3 $T 10.1.22.208 stream 1 --decimation 48 --mode mean --seconds "$S" | tail -1 | tee -a "$L"; snap "b-after"

snap "c-before"; python3 $T 10.1.22.208 stream 1 --seconds "$S" | tail -1 | tee -a "$L"; snap "c-after"

# Loop values against the registers: VIN, VOUT (channels 8, 9) and the duty (14), 2 s mean.
python3 $T 10.1.22.208 stream 1 --mask 0x4300 --seconds 2 --csv ${TMPDIR:-/tmp}/t16_loop.csv | tail -1 | tee -a "$L"
say "loop values: stream mean VIN VOUT DUTY $(python3 -c "
import csv,statistics as s
r=list(csv.reader(open('${TMPDIR:-/tmp}/t16_loop.csv')))[1:]
print(' '.join('%.5f'%s.mean(float(x[c]) for x in r) for c in (1,2,3)))")"
say "loop values: registers V_DC_LINK V_PS_MEAS PWM_DUTY $(python3 $R rf:32 rf:30 rf:37 | awk '{print $NF}' | tr '\n' ' ')"

snap "d-before"; python3 ../../../test_scripts/netstress.py "$S" 100000 2>&1 | tail -2 | tee -a "$L"; snap "d-after"

say "## case e: M = 4 (live)"
python3 $R ctl wp:75=4 p:75 | tee -a "$L"; sleep 2
snap "e-before"; python3 $T 10.1.22.208 stream 1 --seconds "$S" | tail -1 | tee -a "$L"; snap "e-after"
python3 $R ctl wp:75=2 p:75 | tee -a "$L"; sleep 2

say "## loop stop"
python3 $R ctl sys:2 | tee -a "$L"; sleep 3
python3 $R ctl sys:1 | tee -a "$L"; sleep 3
python3 $R ctl w:79=2.0 | tee -a "$L"
say "$(python3 $R r:1 r:3 r:8 r:11 p:75 rf:79 r:42 | tr '\n' ' ')"
say "log: $L"
