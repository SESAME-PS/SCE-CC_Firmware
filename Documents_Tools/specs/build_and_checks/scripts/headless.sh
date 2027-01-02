#!/bin/bash
# Scratch tool of S0 (build_and_checks). It runs in the folder .scratch of the worktree, which Git ignores.
# headless.sh CLONE ARGS... : CubeIDE headless build, scratch workspace, configuration and home, no display
S="$(cd "$(dirname "$0")" && pwd)"; C=$1; shift; mkdir -p $S/$C-home
unset DISPLAY WAYLAND_DISPLAY; export HOME=$S/$C-home
exec timeout 400 /opt/st/stm32cubeide_2.3.0/headless-build.sh -data $S/$C-ws -configuration $S/$C-conf "$@" --launcher.appendVmargs -vmargs -Duser.home=$S/$C-home -Xmx1024m
