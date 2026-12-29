#!/usr/bin/env python3
"""testdash.py LOGDIR [PORT] : the local test dashboard for all specs (http://127.0.0.1:PORT, default 8765).

Start it from the spec folder, before the tests, with the same TMPDIR as the test scripts:
    TMPDIR=$TMPDIR setsid nohup python3 ../../scripts/testdash.py logs 8765 >/dev/null 2>&1 &
It shows:
  - the current step: the last line of LOGDIR/dash_status.txt (the session writes one line for each step);
  - the board uptime (from sys-stats; after a flash or a ping loss of 3 s or more it counts from that time);
  - the System and Tasks tables: sys-stats and task-stats from the USB console log of con.py
    ($TMPDIR/sce_console.log) and from a poll of the TCP console (port 22008) every 10 s;
  - charts: ping, heap, network buffers, and the stream rows and gaps of a running ds_stream.py;
  - the newest logs of LOGDIR and the live output of $TMPDIR/*.out (changed in the last 60 s).
CAUTION: the rig is shared. The TCP poll runs only while the step line contains "[rig]": write it
when the orchestrator gives you the rig, and remove it (or stop the dashboard) when you release the rig.
The poll also pauses while a flash, netstress.py, stackrun.py or pset.py runs, while the ping fails,
and while the step line contains "[nopoll]": add it for measurements that must be quiet (ISR profile,
heap baseline). The stack sizes come from ../heap_diagram/heap_section.py. Board IP: DS_BOARD_IP."""
import socket, html, json, os, re, subprocess, sys, time, glob, threading
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
LOG = os.path.abspath(sys.argv[1]); PORT = int(sys.argv[2]) if len(sys.argv) > 2 else 8765
TMP = os.environ.get("TMPDIR", "/tmp")
# Stack sizes in words from the heap diagram script (TASKS), for the free-stack percentage
def _stacks():
    try:
        t = open(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "heap_diagram", "heap_section.py")).read()
        return {m.group(1): int(m.group(2)) for m in re.finditer(r'^\s*\("([^"]+)",\s*"[^"]*",\s*(\d+)', t, re.M)}
    except OSError:
        return {}
BOARD = os.environ.get("DS_BOARD_IP", "10.1.22.208")
STACKS = _stacks()
import re, collections
import board_ports  # noqa: E402
state = {"ping": "?", "rtt": "", "rtts": collections.deque(maxlen=120)}
RS = re.compile(r"t=\s*(\d+) s\s+pkts/s\s+(\d+)\s+frames/s\s+(\d+)\s+lost pkts (\d+)\s+gap frames (\d+)")
RN = re.compile(r"(\d+)s heap (\d+) min (\d+) netbuf (\d+) min (\d+) fail (\d+)")
CON = os.path.join(TMP, "sce_console.log")
SYSK = {"Free Heap": "heap", "Minimum Free Heap": "heap_min", "Free Network Buffers": "netbuf",
        "Minimum Free Network Buffers": "netbuf_min", "Network Buffer Failures": "netbuf_fail",
        "Time since startup [s]": "uptime"}
def console_stats(path=None):
    """Newest sys-stats and task-stats from the console log of con.py (no board traffic)."""
    out = {"sys": {}, "sys_t": None, "tasks": [], "tasks_t": None, "hist": []}
    lines = tail(path or CON, 3000)
    cur = {}
    for l in lines:
        if len(l) < 14 or l[9:12] != "<<<": continue
        t, txt = l[:8], l[13:]
        if txt.startswith("--- "):
            k, _, v = txt[4:].partition(":")
            k = k.strip(); v = v.strip()
            if k in SYSK:
                try: cur[SYSK[k]] = float(v.split()[0])
                except ValueError: pass
                if SYSK[k] == "uptime":
                    out["sys"], out["sys_t"] = dict(cur), t
                    out["hist"].append([t, cur.get("heap"), cur.get("heap_min"), cur.get("netbuf_min")])
                    cur = {}
            elif k.startswith("Malloc Failures"): cur["malloc_fail"] = v.split()[0]
            elif k.startswith("Network RX"): cur["rx"] = v
            elif k.startswith("Network TX"): cur["tx"] = v
            elif k.startswith("Network errors"): cur["neterr"] = v
        elif txt.startswith("Tasks Name"):
            out["_tasks_new"] = []; out["tasks_t"] = t
        elif "_tasks_new" in out and "\t" in txt:
            f = [x.strip() for x in txt.split("\t")]
            if len(f) >= 6 and f[2].isdigit():
                out["_tasks_new"].append({"name": f[0], "state": f[1], "pri": int(f[2]), "free": int(f[3]), "cpu": f[5].split()[-1] if f[5] else ""})
                out["tasks"] = out["_tasks_new"]
    out.pop("_tasks_new", None)
    out["hist"] = out["hist"][-120:]
    return out
POLL = os.path.join(TMP, "dash_poll.log")
STATUS = os.path.join(LOG, "dash_status.txt")
BUSY = (b"STM32_Programmer_CLI", b"netstress.py", b"stackrun.py", b"pset.py")
def busy():
    """Name of a program that needs the TCP console or a quiet board, else None."""
    for d in os.listdir("/proc"):
        if d.isdigit():
            try: c = open("/proc/%s/cmdline" % d, "rb").read()
            except OSError: continue
            for b in BUSY:
                if b in c: return b.decode()
    return None
def tcp_cmd(sock, cmd):
    sock.sendall(cmd.encode() + b"\r\n"); out, t0 = b"", time.time()
    sock.settimeout(0.6)
    while time.time() - t0 < 4:
        try:
            d = sock.recv(8192)
            if not d: break
            out += d
        except socket.timeout:
            if out: break
    return out.decode(errors="replace")
def poller():
    """sys-stats and task-stats every 10 s over the TCP console (22008), one short connection each time."""
    while True:
        time.sleep(10)
        step = open(STATUS).read() if os.path.exists(STATUS) else ""
        # Poll only while the session holds the rig ("[rig]" in the step line), never for a quiet measurement
        b = "no [rig] flag" if "[rig]" not in step else "[nopoll]" if "[nopoll]" in step else busy()
        if b or state["ping"] != "up": state["poll"] = "paused (%s)" % (b or "no ping"); continue
        try:
            k = socket.create_connection((BOARD, board_ports.CONSOLE), timeout=3); time.sleep(0.3)
            k.settimeout(0.5)
            try: k.recv(4096)
            except socket.timeout: pass
            txt = tcp_cmd(k, "sys-stats") + "\n" + tcp_cmd(k, "task-stats")
            k.sendall(b"quit\r\n"); k.close()
            t = time.strftime("%H:%M:%S")
            with open(POLL, "a") as f:
                for l in txt.replace("\r", "").split("\n"):
                    if l.strip(): f.write("%s <<< %s\n" % (t, l))
            state["poll"] = "every 10 s, last %s" % t
        except Exception as e:
            state["poll"] = "error: %s" % e
def merged_stats():
    a, b = console_stats(CON), console_stats(POLL)
    out = dict(a)
    if b["sys_t"] and (not a["sys_t"] or b["sys_t"] > a["sys_t"]): out["sys"], out["sys_t"] = b["sys"], b["sys_t"]
    if b["tasks_t"] and (not a["tasks_t"] or b["tasks_t"] > a["tasks_t"]): out["tasks"], out["tasks_t"] = b["tasks"], b["tasks_t"]
    out["hist"] = sorted(a["hist"] + b["hist"])[-120:]
    return out
def series():
    out = {"stream": [], "net": [], "summary": None, "hist": None}
    st = [p for p in sorted(glob.glob(os.path.join(TMP, "*.out")), key=os.path.getmtime, reverse=True)
          if "netstress" not in p and time.time() - os.path.getmtime(p) < 60]   # only a stream that runs now
    if st:
        for l in tail(st[0], 400):
            m = RS.search(l)
            if m: out["stream"].append([int(x) for x in m.groups()])
            elif l.startswith("SUMMARY:"):
                try: out["summary"] = json.loads(l[8:].split("}")[0] + "}")
                except ValueError: pass
    ns = os.path.join(TMP, "netstress.out")
    for l in (tail(ns, 200) if os.path.exists(ns) and time.time() - os.path.getmtime(ns) < 60 else []):
        m = RN.search(l)
        if m: out["net"].append([int(x) for x in m.groups()])
    logs = sorted(glob.glob(os.path.join(LOG, "*.log")), key=os.path.getmtime, reverse=True)[:1]
    for l in (tail(logs[0], 60) if logs else []):
        if l.startswith("t17_delay[ms 0..15]:"): out["hist"] = [int(x) for x in l.split(":")[1].split()]
    return out
def flashing():
    """True while the flash tool runs on this PC (a board restart follows)."""
    for d in os.listdir("/proc"):
        if d.isdigit():
            try:
                if b"STM32_Programmer_CLI" in open("/proc/%s/cmdline" % d, "rb").read(): return True
            except OSError: pass
    return False
def pinger():
    fails, was_flashing = 0, False
    while True:
        r = subprocess.run(["ping", "-c", "1", "-W", "1", BOARD], capture_output=True, text=True)
        state["ping"] = "up" if r.returncode == 0 else "DOWN"
        state["rtt"] = next((w.split("=")[1] for w in r.stdout.split() if w.startswith("time=")), "")
        state["rtts"].append(float(state["rtt"]) if state["rtt"] else None)
        f = flashing()
        if was_flashing and not f:          # the flash ended: the board starts now
            state["restart"], state["why"] = time.time(), "flash"
        was_flashing = f
        if r.returncode == 0:
            # no answer for 3 s or more, not from a flash: the board restarted (approximately at the first loss)
            if fails >= 3 and not f and time.time() - state.get("restart", 0) > fails + 5:
                state["restart"], state["why"] = time.time() - fails - 1, "no ping for %d s" % fails
            fails = 0
        else:
            fails += 1
        time.sleep(1)
def tail(path, n=60):
    try:
        with open(path, "rb") as f:
            f.seek(0, 2); f.seek(max(0, f.tell() - 12000)); lines = f.read().decode(errors="replace").splitlines()
        return lines[-n:]
    except OSError: return []
def files():
    logs = sorted(glob.glob(os.path.join(LOG, "*.log")), key=os.path.getmtime, reverse=True)[:3]
    outs = sorted(glob.glob(os.path.join(TMP, "*.out")), key=os.path.getmtime, reverse=True)[:2]
    now = time.time()
    return [(p, int(now - os.path.getmtime(p))) for p in outs + logs]
PAGE = """<!doctype html><meta charset=utf-8><title>Test dashboard</title>
<style>body{font:14px system-ui;margin:12px;background:#16181b;color:#e6e8ea}h1{font-size:18px;margin:0 0 8px}
.top{display:flex;gap:16px;align-items:center;margin-bottom:10px}.pill{padding:3px 10px;border-radius:12px;background:#2a2e33}
.up{background:#1f6f3f}.DOWN{background:#8a1f1f}.box{background:#202327;border:1px solid #33373d;border-radius:8px;margin:8px 0;padding:8px}
.box b{color:#ffb36b}pre{margin:6px 0 0;font:12px ui-monospace,monospace;white-space:pre-wrap;max-height:300px;overflow:auto}
.dim{color:#8d929a;font-size:12px}</style>
<h1>Test dashboard</h1><div class=top><span id=step class=pill>…</span><span id=up class=pill>uptime …</span><span id=ping class=dim>ping …</span><span id=t class=dim></span></div>
<div id=tiles class=top style="flex-wrap:wrap"></div>
<div style="display:grid;grid-template-columns:minmax(260px,1fr) 2fr;gap:8px;align-items:start">
<div class=box id=sysbox style="display:none"><b>System</b> <span class=dim id=sysage></span><table id=systab style="width:100%;font:12px ui-monospace,monospace;border-collapse:collapse;margin-top:4px"></table></div>
<details class=box id=taskbox style="display:none"><summary style="cursor:pointer"><b>Tasks</b> <span class=dim id=taskage></span></summary><table id=tasks style="width:100%;font:12px ui-monospace,monospace;border-collapse:collapse;margin-top:4px"></table></details></div><div id=charts style="display:grid;grid-template-columns:repeat(auto-fill,minmax(330px,1fr));gap:8px"></div>
<div id=files></div><script>
{const tb=document.getElementById('taskbox');tb.open=localStorage.getItem('tasksOpen')!=='0';tb.addEventListener('toggle',()=>localStorage.setItem('tasksOpen',tb.open?'1':'0'));}
function chart(title,ys,color,unit){ys=ys.filter(v=>v!=null);if(!ys.length)return'';const W=320,H=90,mx=Math.max(...ys),mn=Math.min(0,...ys),r=(mx-mn)||1;
const pts=ys.map((v,i)=>(i*(W/Math.max(1,ys.length-1))).toFixed(1)+','+(H-4-(v-mn)/r*(H-12)).toFixed(1)).join(' ');
return '<div class=box><b>'+title+'</b> <span class=dim>now '+ys[ys.length-1]+(unit||'')+' · max '+mx+(unit||'')+'</span><svg width='+W+' height='+H+' style="display:block;margin-top:4px"><polyline fill=none stroke='+color+' stroke-width=2 points="'+pts+'"/></svg></div>';}
function bars(title,v){if(!v)return'';const W=320,H=90,mx=Math.max(1,...v),bw=W/v.length;
return '<div class=box><b>'+title+'</b><svg width='+W+' height='+(H+14)+' style="display:block;margin-top:4px">'+v.map((x,i)=>'<rect x='+(i*bw+1)+' y='+(H-x/mx*H)+' width='+(bw-2)+' height='+(x/mx*H)+' fill="#ff8a3d"><title>'+i+' ms: '+x+'</title></rect><text x='+(i*bw+bw/2)+' y='+(H+12)+' font-size=9 fill="#8d929a" text-anchor=middle>'+i+'</text>').join('')+'</svg></div>';}
function tile(k,v,bad){return '<span class="pill'+(bad?' DOWN':'')+'">'+k+': <b>'+v+'</b></span>';}
async function upd(){try{const s=await (await fetch('status')).json();
document.getElementById('step').textContent=s.step||'(no step)';
const p=document.getElementById('ping');p.textContent='ping '+(s.ping=='up'?s.rtt+' ms':'no answer');
const c=s.con,sy=c.sys,u=document.getElementById('up');
function secs(t){const a=t.split(':');return (+a[0])*3600+(+a[1])*60+(+a[2]);}
let age=c.sys_t?((secs(s.now)-secs(c.sys_t))+86400)%86400:null;
const sysE=c.sys_t?s.now_e-age:null;
const fmt=(e)=>new Date(e*1000).toLocaleTimeString([], {hour12:false});
if(s.restart&&(sysE==null||sysE<s.restart)){const up=s.now_e-s.restart,h=Math.floor(up/3600),m=Math.floor(up%3600/60),sec=Math.floor(up%60);
 u.textContent='board up '+(h?h+' h ':'')+m+' min '+sec+' s (since '+(s.why=='flash'?'the flash':'a restart: '+s.why)+' at '+fmt(s.restart)+')';u.className='pill '+(s.ping=='up'?'up':'DOWN');}
else if(sy.uptime!=null){const up=sy.uptime+age,h=Math.floor(up/3600),m=Math.floor(up%3600/60),sec=Math.floor(up%60);
 u.textContent='board up '+(h?h+' h ':'')+m+' min '+sec+' s';u.className='pill '+(s.ping=='up'?'up':'DOWN');} else {u.textContent='uptime: no sys-stats yet';u.className='pill';}
const bad=(v)=>v!=null&&+v>0;
const sb=document.getElementById('sysbox');
function row(k,v,b){return '<tr><td class=dim style="padding:2px 8px 2px 0;vertical-align:top;white-space:nowrap">'+k+'</td><td style="padding:2px 0;color:'+(b?'#ff6b6b':'inherit')+'">'+(v==null?'':v)+'</td></tr>';}
if(c.sys_t){sb.style.display='';document.getElementById('sysage').textContent='sys-stats at '+c.sys_t+' ('+age+' s ago) · poll '+s.poll;
 document.getElementById('systab').innerHTML=row('heap free',sy.heap+' B')+row('heap min',sy.heap_min+' B',sy.heap_min<32768)+row('net buffers free',sy.netbuf)
 +row('net buffers min',sy.netbuf_min,sy.netbuf_min<16)+row('buffer failures',sy.netbuf_fail,bad(sy.netbuf_fail))+row('malloc failures',sy.malloc_fail,bad(sy.malloc_fail))
 +(sy.rx?row('network RX',sy.rx,/lost [1-9]/.test(sy.rx)):'')+(sy.tx?row('network TX',sy.tx,/failures [1-9]/.test(sy.tx)):'')
 +(sy.neterr?row('network errors',sy.neterr,/(DMA|MAC|restarts) [1-9]/.test(sy.neterr)):'');}
const tb=document.getElementById('taskbox');
if(c.tasks.length){tb.style.display='';document.getElementById('taskage').textContent='task-stats at '+c.tasks_t+' (free stack in words; red: below 25 %)';
 document.getElementById('tasks').innerHTML='<tr class=dim><td>task</td><td>state</td><td>pri</td><td>free stack</td><td>CPU</td></tr>'+c.tasks.sort((a,b)=>b.pri-a.pri).map(t=>{const z=s.sizes[t.name],pc=z?Math.round(100*t.free/z):null;
  return '<tr><td>'+t.name+'</td><td>'+t.state+'</td><td>'+t.pri+'</td><td style="color:'+(pc!=null&&pc<25?'#ff6b6b':'inherit')+'">'+t.free+(z?' / '+z+' ('+pc+' %)':'')+'</td><td>'+t.cpu+'</td></tr>';}).join('');}
document.getElementById('t').textContent=new Date().toLocaleTimeString();
const se=s.series,sm=se.summary,st=se.stream,last=st.length?st[st.length-1]:null;
document.getElementById('tiles').innerHTML=(sm?tile('packets',sm.packets)+tile('rows',sm.frames)+tile('lost pkts',sm.seq_lost,sm.seq_lost>0)+tile('gap rows',sm.gap_frames,sm.gap_frames>0)+tile('index err',sm.index_errors,sm.index_errors>0):'')
 +(last?tile('stream t',last[0]+' s')+tile('rows/s',last[2])+tile('gap rows',last[4],last[4]>0):'');
document.getElementById('charts').innerHTML=chart('Stream rows/s',st.map(r=>r[2]),'#5fb3ff')+chart('Stream gap rows (total)',st.map(r=>r[4]),'#ff5f5f')
 +chart('Free heap (B), sys-stats',c.hist.map(r=>r[1]),'#7bd88f')+chart('Minimum free heap (B)',c.hist.map(r=>r[2]),'#3fbf7f')+chart('Minimum free network buffers',c.hist.map(r=>r[3]),'#c792ea')+chart('Ping (ms)',s.rtts,'#ffd166',' ms')
 +bars('Read delay after HSEM (ms), T17',se.hist);
const fe=document.getElementById('files'),keep={};
fe.querySelectorAll('pre').forEach(p=>{keep[p.dataset.n]={bottom:p.scrollTop+p.clientHeight>=p.scrollHeight-4,top:p.scrollTop};});
fe.innerHTML=s.files.map(f=>'<div class=box><b>'+f.name+'</b> <span class=dim>updated '+f.age+' s ago</span><pre data-n="'+f.name+'">'+f.lines+'</pre></div>').join('');
fe.querySelectorAll('pre').forEach(p=>{const k=keep[p.dataset.n];p.scrollTop=(!k||k.bottom)?p.scrollHeight:k.top;});}catch(e){}}
upd();setInterval(upd,2000);</script>"""
class H(BaseHTTPRequestHandler):
    def log_message(self, *a): pass
    def do_GET(self):
        if self.path.startswith("/status"):
            step = (tail(os.path.join(LOG, "dash_status.txt"), 1) or [""])[0]
            body = json.dumps({"step": step, "ping": state["ping"], "rtt": state["rtt"], "rtts": list(state["rtts"]), "series": series(),
                "con": merged_stats(), "poll": state.get("poll", "starting"), "now": time.strftime("%H:%M:%S"), "now_e": time.time(),
                "restart": state.get("restart"), "why": state.get("why", ""), "sizes": STACKS,
                "files": [{"name": os.path.basename(p), "age": a, "lines": html.escape("\n".join(tail(p)))} for p, a in files()]}).encode()
            ctype = "application/json"
        else:
            body, ctype = PAGE.encode(), "text/html; charset=utf-8"
        self.send_response(200); self.send_header("Content-Type", ctype); self.send_header("Content-Length", str(len(body))); self.end_headers(); self.wfile.write(body)
threading.Thread(target=pinger, daemon=True).start()
threading.Thread(target=poller, daemon=True).start()
ThreadingHTTPServer(("127.0.0.1", PORT), H).serve_forever()
