#!/bin/bash
# Scratch tool of S3 (build_and_checks). It runs in the folder .scratch of the worktree, which Git ignores.
# t_build.sh CLONE : T1, T2, T3, T5, T6 with the new build in a scratch clone (the clone is changed)
S=$(cd "$(dirname "$0")" && pwd); cd "$S/$1" || exit 1
export TMPDIR=$S/tmp/$1; mkdir -p "$TMPDIR"
b(){ bash Documents_Tools/scripts/build.sh "$@"; echo "  exit $?"; }
nobj(){ find CM4 CM7 -name '*.o' | wc -l; }
comp(){ grep -c ' -MMD ' "$TMPDIR/build_$1.log"; }
sha(){ sha256sum CM7/Release_Combined/*.bin CM4/Release_Combined/*.bin | cut -c1-16 | tr '\n' ' '; echo; }
inc(){ python3 - <<'P'
a=open('CM7/Release_Combined/SCE-CC_Firmware_CM7.bin','rb').read(); b=open('CM4/Release_Combined/SCE-CC_Firmware_CM4.bin','rb').read()
print('  CM7 image in the CM4 image:', a in b)
P
}
echo "== T1 new clone: folders before: $(ls -d CM?/Build CM?/Release_Combined 2>/dev/null | wc -l)"; b; sha; echo "  objects $(nobj)"
echo "== second build, no change"; b; echo "  compiled: CM7 $(comp CM7), CM4 $(comp CM4)"
echo "== T2 absolute paths of a repository in the log: $(grep -hE ' -MMD ' $TMPDIR/build_CM?.log | grep -cE 'UserWorkspace')"
cp Common/header/shared_data.h $TMPDIR/sd.h; echo '#error T2_FAULT' >> Common/header/shared_data.h; b | head -3; cp $TMPDIR/sd.h Common/header/shared_data.h
echo "== T3 new file in CM4"; echo 'int t3_function(void) { return 3; }' > CM4/application/source/t3_file.c
cp CM4/Core/Src/main.c $TMPDIR/main.c
python3 - <<'P'
import re
p='CM4/Core/Src/main.c'; t=open(p,newline='').read()
t=t.replace('/* USER CODE BEGIN 1 */','/* USER CODE BEGIN 1 */\n  extern int t3_function(void); volatile int t3 = t3_function(); (void)t3;',1); open(p,'w',newline='').write(t)
P
b; echo "  add one line to CM4/sources.list"; echo CM4/application/source/t3_file.c >> CM4/sources.list; b
sed -i '$d' CM4/sources.list; cp $TMPDIR/main.c CM4/Core/Src/main.c; command rm CM4/application/source/t3_file.c; b; sha
echo "== T6 one line in CM7"
python3 - <<'P'
p='CM7/Core/Src/main.c'; t=open(p,newline='').read()
t=t.replace('/* USER CODE BEGIN 1 */','/* USER CODE BEGIN 1 */\n  __asm volatile("nop");',1); open(p,'w',newline='').write(t)
P
b; echo "  compiled: CM7 $(comp CM7), CM4 $(comp CM4)"; sha; inc; git checkout -q CM7/Core/Src/main.c
echo "== an IDE-made CM7 image is replaced"; echo x > CM7/Release_Combined/SCE-CC_Firmware_CM7.bin; b; sha; inc
echo "== T5 change shared_data.h"; echo '/* T5 */' >> Common/header/shared_data.h; b; echo "  compiled: CM7 $(comp CM7), CM4 $(comp CM4)"
make clean >/dev/null; echo "  objects after the clean: $(nobj), products: $(ls CM?/Release_Combined | grep -c SCE)"
git checkout -q Common/header/shared_data.h
echo "== other faults"; make GCC_BIN=/usr/bin 2>&1 | tail -2
git status --short | grep -v Documents_Tools
