import os, sys, time, termios, select
fd = os.open('/dev/ttyACM1', os.O_RDWR | os.O_NOCTTY)
a = termios.tcgetattr(fd); a[0]=0; a[1]=0; a[3]=0; a[2] |= termios.CLOCAL|termios.CREAD
termios.tcsetattr(fd, termios.TCSANOW, a)
def rd(t=0.6):
    out=b''; end=time.time()+t
    while time.time()<end:
        r,_,_=select.select([fd],[],[],0.05)
        if r: out+=os.read(fd,4096)
    return out.decode(errors='replace')
rd(0.3)
for cmd in sys.argv[1:]:
    os.write(fd,(cmd+'\r\n').encode())
    print('>', cmd, '\n', rd().strip().replace('\r',''))
