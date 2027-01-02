# Scratch tool of S4 (build_and_checks). It runs in the folder .scratch of the worktree, which Git ignores.
# cmp_compile_list.py OLD_CLONE NEW_CLONE : compare two compile_commands.json files: sources, options, sequence of -I
import json,os,sys
def load(r):
    r=os.path.realpath(r); o={}
    for e in json.load(open(r+'/compile_commands.json')):
        n=lambda p:os.path.relpath(os.path.join(e['directory'],p),r)
        k=[];it=iter(e['arguments'][1:])
        for x in it:
            if x=='-o': next(it);continue
            if x.startswith('-I'): x='-I'+n(x[2:])
            elif x.endswith('.c'): continue
            k.append(x)
        o[e['directory'].split('/')[-2],n(e['file'])]=([x for x in k if x[:2]=='-I'],sorted(k))
    return o
a,b=load(sys.argv[1]),load(sys.argv[2]); print('entries',len(a),len(b),'equal to the old list:',a==b)
