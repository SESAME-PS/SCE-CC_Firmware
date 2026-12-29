#!/bin/bash
# panel_host.sh OUT : build the PC harness (panel_host.c) with the real control_panel.c and tcp_server.c.
cd "$(dirname "$0")" && R=$(git rev-parse --show-toplevel) || exit 1
exec gcc -std=gnu11 -Wall -Wextra -g -fsanitize=address,undefined -fshort-enums -Istub -I"$R/Common/header" -I"$R/CM4/application/header" -I"$R/CM4/Core/Inc" \
  panel_host.c "$R/CM4/application/source/control_panel.c" "$R/CM4/application/source/tcp_server.c" "$R/CM4/application/source/interlock_text.c" "$R/CM4/application/source/machine.c" "$R/CM4/application/source/event_history.c" -lpthread -lm -o "${1:?output file}"
