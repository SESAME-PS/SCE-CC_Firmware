#!/bin/bash
# oi1_stream.sh [IF] : link_loss_detection OI1, the stream data after a cable pull by hand.
# A stream runs before and during the pull. After the link returns, a new stream runs for 30 s and must be clean.
# Run it from the folder link_loss_detection. Records: logs/oi1_stream.txt. The output of the board stays off.
IF=${1:-enp0s31f6}; IP=${DS_BOARD_IP:-10.1.22.208}; P=../../../scripts; L=logs/oi1_stream.txt
car() { cat /sys/class/net/$IF/carrier 2>/dev/null || echo 0; }
say() { echo "$(date +%T.%N | cut -c1-12) $*" | tee -a $L; }
[ "$(car)" = 1 ] || { say "no link at the start"; exit 2; }
date > $L; timeout 15 python3 $P/stats.py sys-stats | grep -E 'link down|Time since|Failures' >> $L
timeout 1500 python3 $P/ds_stream.py $IP stream 1 --seconds 1500 > logs/oi1_during.txt 2>&1 & S=$!
say "ready: pull the cable"
for i in $(seq 1 14400); do [ "$(car)" = 0 ] && break; sleep 0.1; done
[ "$(car)" = 0 ] || { say "no pull in 24 minutes"; kill $S; exit 3; }
say "link down"
for i in $(seq 1 3000); do [ "$(car)" = 1 ] && break; sleep 0.1; done
say "link up: carrier $(car)"
for i in $(seq 1 60); do ping -c1 -W1 $IP >/dev/null && { say "ping answers"; break; }; sleep 0.2; done
kill $S 2>/dev/null; wait $S 2>/dev/null; echo "old client, last lines:" >> $L; tail -3 logs/oi1_during.txt >> $L
timeout 60 python3 $P/ds_stream.py $IP stream 1 --seconds 30 --require-clean > logs/oi1_after.txt 2>&1; R=$?
tail -1 logs/oi1_after.txt | tee -a $L
timeout 15 python3 $P/stats.py sys-stats | grep -E 'link down|Time since|Failures' | tee -a $L
say "result: exit $R (0 = clean stream after the pull)"; exit $R
