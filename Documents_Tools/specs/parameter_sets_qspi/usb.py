import os, sys, time, termios, select
fd=os.open('/dev/ttyACM0', os.O_RDWR|os.O_NOCTTY); a=termios.tcgetattr(fd); a[0]=0;a[1]=0;a[3]=0; termios.tcsetattr(fd,termios.TCSANOW,a)
def rd(t=0.8):
    out=b''; end=time.time()+t
    while time.time()<end:
        r,_,_=select.select([fd],[],[],0.05)
        if r: out+=os.read(fd,4096)
    return out.decode(errors='replace').replace('\r','')
rd(0.3)
for c in sys.argv[1:]:
    os.write(fd,(c+'\r\n').encode()); print(f'{c:16s} -> {rd().strip()[:300]!r}')
