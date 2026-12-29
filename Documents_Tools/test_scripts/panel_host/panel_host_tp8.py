#!/usr/bin/env python3
"""panel_host_tp8.py HARNESS : the lost session (TP8) and the control dialog (TP5) on the PC harness.
HARNESS is the output of panel_host.sh. The board is not necessary."""
import subprocess,sys,time
from pathlib import Path
HERE=Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent))
import panel_test
from panel_test import check, connect, take
class A: ip="127.0.0.1"; port=2105; count=0; control=True
h=subprocess.Popen([sys.argv[1],"2105"],stdin=subprocess.PIPE,stdout=subprocess.PIPE,text=True)
def fw(c="get"):
    h.stdin.write(c+"\n"); h.stdin.flush(); return h.stdout.readline().split()
time.sleep(.5)
def case(name,state,control,end,warn,msg):
    fw("warn 0"); fw("owner 0"); fw("state %d"%state); p=connect(A)
    if control: assert take(p)
    if end=="other": fw("owner 1"); p.read(.6); check("took the control. This panel is view only" in p.text(),"  the loss of the control is shown"); p.close()
    elif end=="q": p.send(b"q"); p.read(.5); d="Leave the panel?" in p.text(); check(d==(control and state==4),"  dialog before leaving: %s"%d); (d and p.send(b"\x1b[C\r")); p.read(1); check(p.closed,"  session ended")
    elif end=="replace": q=connect(A); q.read(.5); p.close(); p=q
    else: p.close(reset=end=="reset")
    time.sleep(1.4); r=fw()
    want=["%d"%state,"1" if end=="other" else "0",warn]
    check(r==want,"%s -> state, owner, warnings %s"%(name,r))
    if end!="replace": p=connect(A)
    check(("last session was lost" in p.text())==msg,"  next operator sees the message: %s"%msg);
    if msg: print(p.text().split("\n")[21:23])
    p.close(); time.sleep(1.2)
S,O=3,4
case("ON, control, close",O,True,"close","0x40000",True)
case("ON, control, reset",O,True,"reset","0x40000",True)
case("ON, control, replaced",O,True,"replace","0x40000",True)
case("ON, view only, close",O,False,"close","0x0",False)
case("STANDBY, control, close",S,True,"close","0x0",False)
case("ON, control, Q",O,True,"q","0x0",False)
case("STANDBY, control, Q",S,True,"q","0x0",False)
case("ON, control lost to DSHub, close",O,True,"other","0x0",False)
fw("state 4"); fw("warn 0"); fw("owner 0"); p=connect(A); assert take(p); fw("owner 0"); p.read(.6)
check("Another interface released the control. This panel is view only now." in p.text() and fw()[2]=="0x0","a release by another interface is shown, no warning"); p.close(); time.sleep(1.2)
fw("state 4"); fw("owner 2"); p=connect(A); p.send(b"\r"); p.read(.5); check("The UDP datastream has the control now." in p.text() and p.focus()=="No","take from another owner asks, default No"); print(p.text())
p.send(b"\r"); p.read(.5); check(fw()[1]=="2","No changes nothing"); p.send(b"\r"); p.read(.5); p.send(b"\x1b[C"); p.read(.5); p.send(b"\r"); p.read(.5); check(fw()[1]=="103","Yes takes the control")
h.kill()
sys.exit(1 if panel_test.bad else 0)
