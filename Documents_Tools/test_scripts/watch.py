#!/usr/bin/env python3
"""watch.py SECONDS [test] : the independent stop for tests that switch the output ON.
It uses the UDP datastream (port 22011), because the TCP datastream permits only one client. In ON, a difference of
V_PS_MEAS of more than 0.2 V from START for 1 s (or 0.5 V above it for 3 reads) -> take the control, send OFF.
A setpoint or a waveform that is not the start value -> OFF at once. At its end it sends OFF if the machine is in ON.
test: do this one time first. It goes to STANDBY and back to OFF, to check that the stop works."""
import signal, socket, os
import sys,struct,time; from pathlib import Path; sys.path.insert(0,str(Path(__file__).resolve().parent)); import panel_test as t
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "scripts"))
import board_ports  # noqa: E402
class A: ip=os.environ.get("DS_BOARD_IP","10.1.22.208"); port=board_ports.PANEL; ds_port=board_ports.DS_TCP
fl=lambda v: struct.unpack('<f',struct.pack('<I',v))[0]
class UBoard(t.Board):
    """The same requests over the UDP datastream (port 22011); 5 tries of 0.1 s."""
    lost=0
    def __init__(self,a):
        self.s=socket.socket(socket.AF_INET,socket.SOCK_DGRAM); self.s.connect((a.ip,board_ports.DS_UDP)); self.s.settimeout(0.1)
        self.reg,self.par=t.words("registers"),t.words("parameters"); self.check_map()
    def raw(self,kind,address,value=0):
        for _ in range(5):
            self.s.setblocking(False)
            try:
                while True: self.s.recv(64)
            except BlockingIOError: pass
            self.s.settimeout(0.1); self.s.send(struct.pack("<HHI",kind,address,value))
            try: d=self.s.recv(64)
            except TimeoutError: self.lost+=1; continue
            st,ad,v=struct.unpack("<hHI",d[:8]); return st,v
        raise SystemExit("WATCH: the UDP datastream does not answer")
    def ask(self,kind,address,value=0):
        st,v=self.raw(kind,address,value)
        if st<(0 if kind==0 else 1): raise SystemExit("WATCH: request %d %d status %d"%(kind,address,st))
        return v
TOP=float(sys.argv[sys.argv.index("top")+1]) if "top" in sys.argv else None   # "SECONDS top V": the setpoint may move and a waveform may run, but not above V
START=float(os.environ.get("WATCH_V","2.0"))   # the setpoint of the test [V]; WATCH_V changes it
stop=False
def end(*_):
    global stop; stop=True
signal.signal(signal.SIGTERM,end)
b=UBoard(A)
def cmd(c):
    # Take the control for each command: another interface can have it.
    b.ask(5,0,1); return b.raw(0,c)[0]
def free():
    # Release the control after the stop, so that no old owner stays.
    b.raw(5,0,0)
def off(why):
    t0=time.time(); print(time.strftime("%H:%M:%S"),"WATCH OFF:",why,flush=True)
    while b.u("MACHINE_STATE")==4 and time.time()-t0<3: print("  reply",cmd(1)); time.sleep(0.02)
    free()
    print("  state",b.u("MACHINE_STATE"),"after %.0f ms"%((time.time()-t0)*1e3),flush=True)
if "test" in sys.argv:
    print("STANDBY reply",cmd(2)); time.sleep(.2); print("state",b.u("MACHINE_STATE")); print("OFF reply",cmd(1)); time.sleep(.2); free(); print("state",b.u("MACHINE_STATE"),"owner",b.ask(6,t.OWNER_INDEX)); sys.exit()
T0=time.time(); bad=high=0; on_since=None; ons=0; vmin=9;vmax=-9;ontime=0;last=time.time();gap=0;trips=0;ioff=0
while not stop and time.time()-T0<float(sys.argv[1]):
    now=time.time(); gap=max(gap,now-last); last=now
    st=b.u("MACHINE_STATE")
    if st==4:
        if on_since is None: on_since=now; ons+=1; bad=now
        v=b.f("V_PS_MEAS"); sp=b.f("V_PS_SETPOINT"); w=b.u("WAVEFORM_MODE")
        if not TOP and abs(v-START)<=0.2: bad=now
        high=high if TOP else high+1 if v>START+0.5 or v!=v else 0
        if TOP:                                    # stop above TOP + 0.2 V or below 0.5 V (a lost V_PS signal) for 1 s
            top=max(sp,b.f("WAVEFORM_OFFSET")+b.f("WAVEFORM_AMPLITUDE") if w else 0)
            if (0.5<=v<=TOP+0.2) if w else abs(v-sp)<=0.2: bad=now
            high=high+1 if v>TOP+0.5 or v!=v else 0
            if top>TOP+1e-4: off("the setpoint or the waveform goes to %.3f V"%top); trips+=1; continue
        if now-on_since>1.0: vmin=min(vmin,v); vmax=max(vmax,v)
        why="setpoint %s waveform %s"%(sp,w) if not TOP and (sp!=START or w) else "V_PS_MEAS %.3f"%v if now-bad>1 or high>=3 else None
        if why: trips+=1; off(why)
    elif on_since is not None: ontime+=now-on_since; on_since=None
    time.sleep(0.01)
if b.u("MACHINE_STATE")==4: off("end of the watch")
print("WATCH: %d times ON, %.0f s in ON, V_PS_MEAS %.3f to %.3f V (after 1 s in ON), %d trips, longest poll gap %.0f ms, %d UDP retries, state %d"%(ons,ontime,vmin,vmax,trips,gap*1e3,b.lost,b.u("MACHINE_STATE")))
