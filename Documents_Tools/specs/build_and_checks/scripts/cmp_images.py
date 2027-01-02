# Scratch tool of S3 (build_and_checks). It runs in the folder .scratch of the worktree, which Git ignores.
# cmp_images.py DIR : compare the products in DIR/SCE-CC_Firmware_CM?.* with this build (names of objects normalised)
import re,sys,pathlib
a=pathlib.Path(sys.argv[1])
def lst(p):
    # code and symbols only: drop the debug section rows (size and offset hold path lengths) and the File off column
    out=[]
    for l in open(p,errors='replace'):
        m=re.match(r'\s*\d+ (\.\S+)\s+(\S+)\s+(\S+)\s+(\S+)\s+(\S+)\s+(\S+)$',l)
        if m:
            if m[1].startswith('.debug'): continue
            l=' '.join(m.groups()[:4])
        out.append(l)
    return out
def mp(p):
    # keep name of the object, address and size
    t=open(p).read(); t=re.sub(r'[^\s()]*/(?=[^/\s]+\.o\b)','',t); t=re.sub(r'(?m)^ \.(debug|stabs)[^\n]*(\n {10,}0x[^\n]*)*','',t)
    i=t.index('Linker script and memory map'); return re.sub(r'[ \n]+',' ',re.sub(r'(?m)^\.debug.*$','',t[i:])).split(' ')
for c in 'CM7','CM4':
    n=f'SCE-CC_Firmware_{c}'; b=pathlib.Path(f'{c}/Release_Combined')
    for e in '.bin','.hex': print(c,e,(a/(n+e)).read_bytes()==(b/(n+e)).read_bytes())
    for e,f in ('.list',lst),('.map',mp):
        x,y=f(a/(n+e)),f(b/(n+e)); d=[(i,p,q) for i,(p,q) in enumerate(zip(x,y)) if p!=q]
        print(c,e,'equal' if x==y else ('DIFF',len(x),len(y),len(d),d[:8]))
