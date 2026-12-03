#!/bin/bash
# Store snapshot: status, active, valid, selected, warnings, machine state, KP parameter
S=$(dirname "$0")
python3 $S/con.py -t 2 "REG:R 62 i" "REG:R 63 i" "REG:R 64 i" "REG:R 95 i" "REG:R 11 i" "REG:R 1 i" "PAR:R 9 f" | awk '
/^REG:R 62/{k="status"} /^REG:R 63/{k="active"} /^REG:R 64/{k="valid"} /^REG:R 95/{k="PARAMS_SET"} /^REG:R 11/{k="warnings"} /^REG:R 1 /{k="machine"} /^PAR:R 9/{k="KP"}
/^-?[0-9.]+\r?$/{ if(k!=""){printf "%s=%s  ", k, $0; k=""} }
END{print ""}' | tr -d '\r'
