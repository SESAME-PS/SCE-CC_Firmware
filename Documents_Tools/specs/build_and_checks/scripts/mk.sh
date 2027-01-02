#!/bin/bash
# Scratch tool of S0 (build_and_checks). It runs in the folder .scratch of the worktree, which Git ignores.
# mk.sh NAME : scratch clone with the submodule
M=$(dirname "$(git -C "$(dirname "$0")" rev-parse --path-format=absolute --git-common-dir)")   # the main checkout
set -e
cd "$(dirname "$0")"; git clone -q --no-hardlinks "$M" "$1"; cd "$1"; git checkout -q ee48636
git submodule update --init -q; git submodule status
