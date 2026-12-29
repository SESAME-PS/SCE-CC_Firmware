#!/bin/bash
# history_host_test.sh : host test of event_history.c with a simulated flash and power cuts (no board).
# It takes the area and the sizes from application_config.h.
set -e
ROOT=$(git -C "$(dirname "$0")" rev-parse --show-toplevel)
D=$ROOT/Documents_Tools/test_scripts
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
# The module, with empty files for the firmware headers that host_stubs.h replaces.
cp "$ROOT/CM4/application/source/event_history.c" "$ROOT/CM4/application/header/event_history.h" "$T/"
for h in FreeRTOS task apptypes dsParameters dsRegisters flash_store machine ps shared_data; do echo '#include "host_stubs.h"' > "$T/$h.h"; done
echo '#include "event_history.h"' >> "$T/flash_store.h"
echo 'fw_store_result_t flash_store_history_read(uint32_t seq, event_t *event);' >> "$T/flash_store.h"
grep -E '#define (HISTORY_|FLASH_STORE_QSPI)' "$ROOT/Common/header/application_config.h" > "$T/application_config.h"
gcc -Wall -Wextra -Wno-format -g -O1 -fsanitize=address,undefined -I"$T" -I"$D/history_host" -I"$ROOT/CM4/Core/Inc" -I"$ROOT/CM4/application/header" -I"$ROOT/Common/header" \
  -o "$T/test" "$D/history_host_test.c"
"$T/test"
