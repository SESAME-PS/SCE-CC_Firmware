#!/bin/bash
# build_compare.sh ROOT TAG (OUT=dir for the logs, default .) : clean Release_Combined build of CM7 then CM4 in ROOT.
# Writes TAG_cm7.txt, TAG_cm4.txt (output grouped per file, make -O) and
# TAG_warn.txt (sorted unique warnings, paths cut to the file name).
export PATH=/opt/stm32cubeide/plugins/com.st.stm32cube.ide.mcu.externaltools.gnu-tools-for-stm32.14.3.rel1.linux64_1.0.100.202602081740/tools/bin:$PATH
S=${OUT:-.}
for c in CM7 CM4; do
  (cd "$1/$c/Release_Combined" && make clean >/dev/null 2>&1; find . \( -name "*.o" -o -name "*.d" -o -name "*.su" -o -name "*.cyclo" \) -delete; make -j16 -O all > "$S/$2_${c,,}.txt" 2>&1; echo "$2 $c exit $?")
done
cat "$S/$2_cm7.txt" "$S/$2_cm4.txt" | grep "warning:" | sed 's#.*/##' | sort -u > "$S/$2_warn.txt"
echo "$2 warnings: $(wc -l < "$S/$2_warn.txt")"
for c in cm7 cm4; do grep -A1 "^\s*text" "$S/$2_$c.txt" | tail -1; done
