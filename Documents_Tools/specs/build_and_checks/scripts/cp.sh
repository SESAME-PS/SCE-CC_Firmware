#!/bin/bash
# Scratch tool of S0 (build_and_checks). It runs in the folder .scratch of the worktree, which Git ignores.
# cp.sh NAME [nofix] : copy the present makefiles into the clone
M=$(dirname "$(git -C "$(dirname "$0")" rev-parse --path-format=absolute --git-common-dir)")   # the main checkout
set -e
R="$(cd "$(dirname "$0")" && pwd)/$1"
for c in CM7 CM4; do cp -r $M/$c/Release_Combined $R/$c/
 find $R/$c/Release_Combined -type f ! -name '*.mk' ! -name makefile ! -name objects.list -delete
 [ "$2" = nofix ] || grep -rlF "$M" $R/$c/Release_Combined | xargs sed -i "s#$M#$R#g"; done
echo "main paths left: $(grep -rhF "$M" $R/CM?/Release_Combined | grep -vF "$R" | wc -l)"
