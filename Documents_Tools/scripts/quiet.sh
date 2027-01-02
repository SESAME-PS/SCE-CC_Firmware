#!/bin/bash
# quiet.sh : stop the USB console's 1 s info page: toggle it with an empty line until
# 2.5 s pass with no output.
S=$(dirname "$0")
for i in 1 2 3; do
  [ "$(python3 $S/con.py -t 2.5 | grep -c 'Number of tasks')" = "0" ] && exit 0
  python3 $S/con.py -t 0.3 "" > /dev/null
done
