#!/bin/bash
# Scratch tool of S3 (build_and_checks). It runs in the folder .scratch of the worktree, which Git ignores.
# overlay.sh NAME : put the uncommitted files of this worktree into the scratch clone NAME
R=$(git -C "$(dirname "$0")/.." rev-parse --show-toplevel); cd "$R" || exit 1
{ git diff HEAD --name-only -z; git ls-files -z -o --exclude-standard; } | tar c --null -T - | tar x -C .scratch/"$1"
