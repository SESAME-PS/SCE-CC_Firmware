# Scratch tool of S3 (build_and_checks). It runs in the folder .scratch of the worktree, which Git ignores.
# compare the compile lines: present build log and new build log, per source: the set and the sequence of the options
import re,shlex,sys
def load(logs,core_from_path):
    out={}
    for core,l in logs:
        for line in open(l,errors='replace'):
            if 'arm-none-eabi-gcc' not in line or ' -c ' not in line: continue
            a=shlex.split(line); src=[x for x in a if re.search(r'\.[cs]$',x) and not x.startswith('-')][0]
            def norm(p):
                for r in ('CM4/','CM7/','Common/','Drivers/','Middlewares/'):
                    pass
                p=re.sub(r'^.*/\.scratch/ref/','',p); p=re.sub(r'^.*/SCE-CC_Firmware/(?=CM|Common|Drivers|Middle)','',p)
                if p.startswith('../../'): return p[6:]
                if p.startswith('../'): return core+'/'+p[3:]
                return p
            o=[];i=1
            while i<len(a):
                x=a[i]
                if x=='-o': i+=2; continue
                if x.startswith(('-MF','-MT')) or x==src: i+=1; continue
                o.append('-I'+norm(x[2:]) if x.startswith('-I') else x); i+=1
            out[core,norm(src)]=o
    return out
import subprocess
A=load([('CM7','.scratch/out1/build_CM7.log'),('CM4','.scratch/out1/build_CM4.log')],0)
t=open('.scratch/new.log').read(); k=t.index('-mcpu=cortex-m4'); k=t.rindex('\n',0,k)
open('.scratch/new7','w').write(t[:k]); open('.scratch/new4','w').write(t[k:])
B=load([('CM7','.scratch/new7'),('CM4','.scratch/new4')],0)
print(len(A),len(B),'same sources:',A.keys()==B.keys())
ds=set()
for k in A:
    if k not in B: continue
    a,b=A[k],B[k]; inc=lambda v:[x for x in v if x.startswith('-I')]
    if sorted(set(a))!=sorted(set(b)): print('options differ',k,set(a)^set(b) if k[1][-1]!='s' else 'asm '+str({x for x in set(a)^set(b) if x[:2]!='-I'}))
    if inc(a)!=inc(b) and k[1][-1]!='s': print('include sequence',k)
