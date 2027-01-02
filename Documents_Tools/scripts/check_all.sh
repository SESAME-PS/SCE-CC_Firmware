#!/bin/bash
# check_all.sh [--slow] [--ide] [NAME ...] : run the checks that need no board, and show one line for each.
#   (no option)  the quick checks
#   --slow       also the waveform, duty and control panel tests
#   --ide        also build with STM32CubeIDE, and compare it with the Makefile (about 2 minutes)
#   NAME ...     only these checks, quick or slow (see the lists below)
# Exit 0: all passed. 1: a check failed (the end of its output is shown, and the logs stay).
# 2: the checks could not start.
# The checks run at the same time. They need gcc, python3 and the datastream submodule, and change no file in Git.
ROOT=$(git -C "$(dirname "$0")" rev-parse --show-toplevel) || exit 2
T=$ROOT/Documents_Tools/test_scripts
QUICK="ab_host history_host machine_rules_host task_message_host
       bit_names control machine_states notify ownership ports make_image"
SLOW="waveform duty_resolution panel_tp8 panel_t2 panel_t3 panel_p3c panel_history"
IDE=ide
LIMIT=300   # seconds for one check
export PYTHONDONTWRITEBYTECODE=1

names=$QUICK; slow=; ide=; only=
for a in "$@"; do
  case $a in
    --slow) slow=$SLOW ;;
    --ide)  ide=$IDE ;;
    -*) sed -n '2,9s/^# \{0,1\}//p' "$0"; exit 2 ;;
    *) grep -qw -- "$a" <<< "$QUICK $SLOW $IDE" || { echo "unknown check: $a. The checks are:" $QUICK $SLOW $IDE; exit 2; }
       only="$only $a" ;;
  esac
done
names=${only:-$names $slow $ide}
# Without the submodule, check_control.py reads fewer files and gives no error.
[ -f "$ROOT/CM4/Middlewares/Third_Party/datastream/include/ds_default_config.h" ] ||
  { echo "The datastream submodule is missing. Run: git submodule update --init"; exit 2; }
LOGS=$(mktemp -d "${TMPDIR:-/tmp}/check_all.XXXXXX") || exit 2

# A control panel test: panel NAME PORT. Each test uses PORT and PORT + 1 of this computer.
panel() {
  bash "$T/panel_host/panel_host.sh" "$LOGS/harness_$1" && exec python3 "$T/panel_host/panel_host_$1.py" "$LOGS/harness_$1" $2
}
# The check of the update image uses the image of the build. Without a build, it uses a small file with a correct vector table.
make_image() {
  local bin=$ROOT/CM4/Release_Combined/SCE-CC_Firmware_CM4.bin
  [ -f "$bin" ] || { bin=$LOGS/no_build.bin; python3 - "$T/../scripts" "$bin" <<'E' || exit 1
import struct, sys
sys.path.insert(0, sys.argv[1])
import make_image as mi
c = mi.constants()
open(sys.argv[2], "wb").write(struct.pack("<II", c["RAM_END"], c["LOAD_ADDRESS"] + 9) + bytes(4096))
E
  }
  exec python3 "$T/test_make_image.py" "$bin"
}
check() {
  case $1 in
    *_host)          exec bash "$T/$1_test.sh" ;;
    make_image)      make_image ;;
    waveform|duty_resolution) exec sh "$ROOT/Documents_Tools/$1_test/build.sh" ;;
    panel_tp8)       panel tp8 ;;      # its port is fixed: 2105
    panel_t2)        panel t2 2111 ;;
    panel_t3)        panel t3 2121 ;;
    panel_p3c)       panel p3c 2141 ;;
    panel_history)   panel history 2131 ;;
    ide)             exec python3 "$T/../scripts/check_ide.py" ;;
    *)               exec python3 "$T/check_$1.py" ;;
  esac
}
export -f check panel make_image; export ROOT T LOGS

# Each check has its own process group, so that no test harness stays and keeps its port.
run() {
  local start=$SECONDS pid rc
  setsid timeout $LIMIT bash -c 'check "$1"' _ "$1" > "$LOGS/$1.txt" 2>&1 < /dev/null & pid=$!
  trap 'kill -- -$pid 2>/dev/null; exit 1' TERM INT
  wait $pid; rc=$?
  kill -- -$pid 2>/dev/null
  echo "$rc $((SECONDS - start))" > "$LOGS/$1.result"
}
trap 'kill $(jobs -p) 2>/dev/null; wait; exit 1' INT TERM
declare -A job
for n in $names; do [ $n = ide ] || { run $n & job[$n]=$!; }; done

bad=0; count=0
for n in $names; do
  # The IDE build uses all cores, so it starts after the other checks.
  [ $n = ide ] && { wait; run ide & job[ide]=$!; }
  wait ${job[$n]}
  rc=; read -r rc s < "$LOGS/$n.result"; count=$((count + 1))
  case $rc in
    0)   printf 'PASS  %-20s %3s s\n' $n $s; continue ;;
    124) printf 'FAIL  %-20s %3s s  stopped after %s s\n' $n $s $LIMIT ;;
    *)   printf 'FAIL  %-20s %3s s  exit %s\n' $n "$s" "$rc" ;;
  esac
  bad=$((bad + 1)); { grep -vE '^ *PASS' "$LOGS/$n.txt" | grep -E 'FAIL|DIFFERENCE|[Ee]rror' || tail -5 "$LOGS/$n.txt"; } | head -5 | cut -c1-200 | sed 's/^/        /'
done
if [ $bad = 0 ]; then rm -rf "$LOGS"; echo "RESULT: PASS ($count checks)"; exit 0; fi
echo "RESULT: FAIL ($bad of $count checks). Logs: $LOGS"; exit 1
