#!/usr/bin/env python3
"""Generate section 5 "CM4 FreeRTOS heap" of Documents_Tools/memory_map.html.

Keep this diagram current (rule "CM4 heap diagram" in CLAUDE.md):
- Each CM4 task is one line in TASKS. Add a line for each new task, remove the
  line of a removed task, and change the size when a stack size changes.
- Each value has a source: "m" (measured with sys-stats / task-stats) or
  "c" (calculated from the configuration and the compiled sizes). The page
  shows calculated values in italics.
- Values are given at boot (48 s after the start) and under the highest load
  (REGRESSION N5, 30-minute netstress.py).

Run:  python3 Documents_Tools/heap_diagram/heap_section.py
The script replaces section 5 of memory_map.html. Then refresh the published copy.
"""
import os
import re

HERE = os.path.dirname(os.path.abspath(__file__))
PAGE = os.path.join(HERE, "..", "memory_map.html")

# ---- Build and date of the values -------------------------------------------
BUILD = "version 0.33 with the change of the spec usb_console (the lowest value of all builds of version 0.3 and later stays where the task did not change)"
DATE = "2027-01-01"

# ---- Heap and object sizes (bytes) ------------------------------------------
HEAP = 204800            # configTOTAL_HEAP_SIZE = 64 * 4 * 800, heap_4
HEAP_ADDR = "0x3000_0E04"
HDR = 8                  # heap_4 block header
TCB = 112                # sizeof(StaticTask_t), arm-none-eabi-gcc 14.3
QUEUE = 84               # sizeof(StaticQueue_t)
SOCKET = 480             # sizeof(FreeRTOS_Socket_t)
EVENT_GROUP = 40         # estimate with its header
RX_BUFFERS = 16          # ETH_RX_DESC_CNT: the driver keeps one buffer in each RX descriptor
RX_BUFFER = 1536 + HDR   # ETH_RX_BUF_SIZE (BufferAllocation_2 adds ipBUFFER_PADDING inside it)
IP_EVENTS = 69           # ipconfigEVENT_QUEUE_LENGTH
IP_EVENT = 8             # sizeof(IPStackEvent_t)
LISTEN_SOCKETS = 8       # TCP CLI, Log Dump, TCP DEBUG, [DS] TCP, [DS] UDP, FW Update, [DS] Stream (UDP 22012), Panel (TCP 22030)

# ---- Measured heap values (sys-stats) ---------------------------------------
# (value, source)
FREE_AT_BOOT = (143456, "m")       # usb_console: measured on the final build, 2027-01-01. Minus 672 B: USB CLI stack 320 -> 352 words (+128 B), the USB input buffer (512 B and its control data) and one mutex. Before that: task_messages: 144128 task_messages: measured on the final build, 2027-01-01 (calculated 144304). Minus 1192 B: Machine stack 128 -> 192 words (+256 B), a second notification for each task (+176 B), 6 message queues (+1008 B), Flash store stack 192 -> 224 words (+128 B), ADC Cal and ANA Board in one task (-376 B). Before that: misc_issues M35: minus 256 B for the IP-task stack (224 -> 288 words). ps_task: the PS task takes 632 B; measured after the first client left: 137432, master 138064. tcp_control_panel 7.9: before the first TCP client. Measured 138064 after the first client left, plus the TCP segment pool (8264 + 56 B); P2 measured 146512 minus the larger Machine stack (128 B)
MIN_FREE_UNDER_LOAD = (113592, "c")  # usb_console: 114264 minus 672 B, N5 with an open panel (N5 with no panel measured 113856, 2027-01-01). Before that: 114264, task_messages: N5 with an open panel, final build, 2027-01-01 (calculated 111040). Minus 1192 B: Machine stack 128 -> 192 words (+256 B), a second notification for each task (+176 B), 6 message queues (+1008 B), Flash store stack 192 -> 224 words (+128 B), ADC Cal and ANA Board in one task (-376 B). Before that: misc_issues M35: minus 256 B (N5 with no panel measured 122152, 2026-12-29). ps_task: minus 632 B for the PS task (N5 with no panel measured 117728, 2026-12-29). tcp_control_panel: N5 with an open panel, USB console, 2026-12-27 (no stream subscriber)

# ---- Tasks ------------------------------------------------------------------
# (task-stats name, group, stack words, min free words at boot, min free words
#  under the highest load, source of the two min free values)
# group: "net" = FreeRTOS+TCP, driver, datastream; "app" = application; "rtos" = kernel
TASKS = [
    ("IP-task",           "net",   288, 165,  88, "m"),   # misc_issues M35: 1001 name answers of other computers, then N5, 2026-12-29
    ("EMAC-task",         "net",   128,  59,  57, "m"),
    ("[DS] TCP",          "net",   192, 105,  66, "m"),   # task_messages S6: 200 ADC setups, 2026-12-30
    ("[DS] UDP",          "net",   192, 107,  55, "m"),
    ("[DS] Stream",       "net",   320, 257, 119, "m"),   # udp_streaming
    ("[A] SDCard Logger", "app",   608, 168, 168, "m"),   # rtc_timestamps F4: 576 -> 608; boot 168 measured (stackrun.py, USB console, 2026-12-24), N5 measured 2027-01-01 (no SD card)
    ("[A] USB CLI",       "app",   352, 153, 101, "m"),   # usb_console: 320 -> 352 (71 free of 320 after N5); stackrun.py and N5, 2027-01-01
    ("[A] Flash store",   "app",   224, 136,  59, "m"),   # task_messages: 192 -> 224 (27 free of 192 at a long history flush, S4); lowest of the S6 tests, 2026-12-30
    ("[A] TCP DEBUG CLI", "app",   128,  35,  35, "m"),
    ("[A] TCP CLI",       "app",   352, 257, 103, "m"),   # usb_console: console tests, then stackrun.py, 2027-01-01. Before that: 111, task_messages S5: a history of 2000 events, 2026-12-30. Before that: interlock_print: STATE:GENERAL:S; stackrun.py and N5, 2026-12-24
    ("[A] Panel",         "app",   384, 305, 118, "m"),   # tcp_control_panel: ON and OFF from the panel, two cable pulls and 2-minute floods, 2026-12-29
    ("[A] FW Update",     "app",   128,  51,  35, "m"),   # ps_task: download of a bad and a good image, stackrun.py T3g, 2026-12-29
    ("[A] USB Info",      "app",   384, 361, 129, "m"),   # interlock_print: the info page with names; stackrun.py and N5, 2026-12-24
    ("[A] Log Dump",      "app",   224, 123,  73, "m"),
    ("[A] ANA18b",        "app",   288, 204,  84, "m"),   # task_messages S6: ADC Cal and ANA Board in one task; both calibrations and 200 ADC setups, 2026-12-30
    ("[A] Machine",       "app",   192, 152,  92, "m"),   # task_messages S8: 128 -> 192, it checks the ADC settings (200 B of local data). Lowest after ADC setups, 2027-01-01. Before that: tcp_control_panel 7.12: 96 -> 128, because the first ON adds 34 words (FPU)
    ("[A] Supervisor",    "app",   128,  53,  43, "m"),   # task_messages: messages, 2026-12-30. Before that: interlock_review: limits and heartbeat; stackrun.py and N5, 2026-12-25
    ("[A] PS",            "app",   128,  55,  45, "m"),   # task_messages: messages, 2026-12-30. Before that: ps_task: stackrun.py with the first ON, and N5, 2026-12-29
    ("[A] LED1",          "app",    64,  41,  41, "m"),
    ("[A] LED2",          "app",    64,  41,  41, "m"),
    ("Tmr Svc",           "rtos",   96,  40,  35, "m"),   # rtc_timestamps: the 100 Hz RTC update with the ADC anchor (integers only, F2); boot 78 s and N5, TCP console, 2026-12-24
    ("IDLE",              "rtos",   64,  51,  51, "m"),
]
STACK_LIMIT = 0.25       # REGRESSION B3: each stack has at least 25 % free


def task_bytes(group):
    """Heap bytes of the tasks of one group: stack + TCB, two heap blocks each."""
    return sum(w * 4 + TCB + 2 * HDR for _, g, w, *_ in TASKS if g == group)


def kb(b):
    return f"{b / 1024:.1f} KB"


def num(n):
    return f"{n:,}".replace(",", " ")


# ---- Heap parts --------------------------------------------------------------
used_boot = HEAP - FREE_AT_BOOT[0]
used_peak = HEAP - MIN_FREE_UNDER_LOAD[0]
app = task_bytes("app")
net_tasks = task_bytes("net")
rtos_tasks = task_bytes("rtos")
rx = RX_BUFFERS * RX_BUFFER
q_sock = (IP_EVENTS * IP_EVENT + QUEUE + HDR) + LISTEN_SOCKETS * (SOCKET + HDR + EVENT_GROUP)
other = used_boot - (app + net_tasks + rtos_tasks + rx + q_sock)   # the rest of the boot use
peak = used_peak - used_boot
assert other > 0, "the calculated parts are larger than the measured boot use"
net_boot = net_tasks + rx + q_sock
rtos = rtos_tasks + other

# (label, bytes, css class, short label shown in a wide segment)
SEGS = [
    ("Application tasks", app, "b-cm4", "App tasks"),
    ("Network tasks", net_tasks, "b-dma", "Net tasks"),
    ("Ethernet RX buffers", rx, "b-dma", "RX buffers"),
    ("IP event queue + sockets", q_sock, "b-dma", "Q+sock"),
    ("Kernel tasks", rtos_tasks, "b-shared", "Kernel tasks"),
    ("Other kernel objects", other, "b-shared", "Kernel objects"),
    ("Network traffic peak", peak, "b-peak", "Traffic peak"),
    ("Free at worst", MIN_FREE_UNDER_LOAD[0], "b-free", "Free at worst"),
]
assert sum(s[1] for s in SEGS) == HEAP

# ---- Figure 1: the heap bar --------------------------------------------------
X0, W, BY, BH = 20, 960, 76, 56
out = []
o = out.append
o(f'<svg viewBox="0 0 1000 262" role="img" aria-label="CM4 FreeRTOS heap of {num(HEAP)} bytes: '
  f'application tasks {kb(app)}, network {kb(net_boot)} at boot, RTOS services {kb(rtos)}, '
  f'up to {kb(peak)} more for network traffic, and at least {kb(MIN_FREE_UNDER_LOAD[0])} always free.">')
o(f'<text class="band-label" x="980" y="22" text-anchor="end">ucHeap · heap_4 · {HEAP_ADDR} · {num(HEAP)} B</text>')
x = X0
pos = []
for lab, b, cls, short in SEGS:
    w = W * b / HEAP
    o(f'<rect class="box {cls}" x="{x:.1f}" y="{BY}" width="{w:.1f}" height="{BH}" />')
    pos.append((x, w, lab, b, short))
    x += w
# Labels inside the wide segments.
for x, w, lab, b, short in pos:
    if w > 60:
        cx = x + w / 2
        o(f'<text class="t-b" x="{cx:.1f}" y="{BY + 25}" text-anchor="middle">{short}</text>')
        o(f'<text class="t-m" x="{cx:.1f}" y="{BY + 43}" text-anchor="middle">{kb(b)}</text>')
# Small segments: elbow leaders to a label column. The leftmost segment gets
# the top row, so that no leader crosses another one.
small = [q for q in pos if q[1] <= 60]
extra = {"Other kernel objects": f" (RTOS total {kb(rtos)})"}
for i, (x, w, lab, b, short) in enumerate(small):
    cx = x + w / 2
    y = 24 + 12 * i
    o(f'<path class="a" d="M{cx:.1f} {BY} V{y} H372" />')
    o(f'<text class="t-s" x="376" y="{y + 4}">{lab} {kb(b)}{extra.get(lab, "")}</text>')


def span(a, b_idx, y, text):
    """Bracket under the bar from segment a to segment b_idx."""
    xa = pos[a][0]
    xb = pos[b_idx][0] + pos[b_idx][1]
    o(f'<path class="a" d="M{xa:.1f} {y - 6} V{y} H{xb:.1f} V{y - 6}" />')
    o(f'<text class="t" x="{(xa + xb) / 2:.1f}" y="{y + 16}" text-anchor="middle">{text}</text>')


def src(s):
    return "measured" if s == "m" else "calculated"


span(1, 3, BY + BH + 14, f"Network at boot: {kb(net_boot)}")
span(0, 5, BY + BH + 52, f"Used at boot: {num(used_boot)} B ({100 * used_boot / HEAP:.0f} %) · {src(FREE_AT_BOOT[1])}")
span(0, 6, BY + BH + 90, f"Used under the highest load: {num(used_peak)} B ({100 * used_peak / HEAP:.0f} %) · {src(MIN_FREE_UNDER_LOAD[1])}")
o('</svg>')
bar = "\n".join(out)

# ---- Figure 2: the stack of each task ---------------------------------------
CLS = {"net": "b-dma", "app": "b-cm4", "rtos": "b-shared"}
RH, Y0, NX, BX, BW = 24, 44, 20, 190, 480
scale = BW / max(t[2] for t in TASKS)
h = Y0 + RH * len(TASKS) + 20
low = [t for t in TASKS if t[4] / t[2] < STACK_LIMIT]
s = []
p = s.append
p(f'<svg viewBox="0 0 1000 {h}" role="img" aria-label="Stack of each CM4 task: the full bar is the stack size '
  f'from the heap, the dark part is the highest use, the light part is the minimum free stack under the highest load. '
  f'Below the 25 % limit: {", ".join(t[0] for t in low) or "none"}.">')
p(f'<text class="band-label" x="{NX}" y="18">TASK</text>')
p(f'<text class="band-label" x="{BX}" y="18">STACK FROM THE HEAP (WORDS) · USED · FREE</text>')
p('<text class="band-label" x="740" y="18">MIN FREE (WORDS)</text>')
p('<text class="t-m" x="740" y="34">boot → highest load</text>')
p('<text class="t-m" x="900" y="34">free</text>')
for i, (n, g, a, fb, fs, sr) in enumerate(TASKS):
    y = Y0 + i * RH
    wa, wu = a * scale, (a - fs) * scale
    pct = 100 * fs / a
    warn = fs / a < STACK_LIMIT
    it = ' font-style="italic"' if sr == "c" else ""
    p(f'<text class="t" x="{NX}" y="{y + 15}">{n}</text>')
    p(f'<rect class="box b-free" x="{BX}" y="{y + 3}" width="{wa:.1f}" height="16" />')
    p(f'<rect class="box {CLS[g]}" x="{BX}" y="{y + 3}" width="{wu:.1f}" height="16" />')
    lim = BX + (1 - STACK_LIMIT) * wa
    p(f'<line class="lim" x1="{lim:.1f}" y1="{y + 1}" x2="{lim:.1f}" y2="{y + 21}" />')
    p(f'<text class="t-m" x="{BX + wa + 6:.1f}" y="{y + 15}">{a}</text>')
    p(f'<text class="t-m" x="740" y="{y + 15}"{it}>{fb} → {fs}{" (c)" if sr == "c" else ""}</text>')
    c = "t-warn" if warn else "t-fr"
    p(f'<text class="{c}" x="900" y="{y + 15}"{it}>{pct:.0f} %{" ⚠" if warn else ""}</text>')
p('</svg>')
stk = "\n".join(s)

words = sum(t[2] for t in TASKS)
low_txt = ", ".join(f"<code>{t[0]}</code> ({100 * t[4] / t[2]:.0f} %)" for t in low) or "none"

html = f'''
<section>
  <h2>5 · CM4 FreeRTOS heap</h2>
  <p>CM4 uses <code>heap_4</code> with one array, <code>ucHeap</code> ({HEAP // 1024} KB, <code>configTOTAL_HEAP_SIZE</code>), in the CM4 <code>.bss</code> at {HEAP_ADDR} (D2 SRAM). All task stacks, task control blocks, queues, semaphores, timers and sockets come from this heap. FreeRTOS+TCP uses <code>BufferAllocation_2</code>, so each network buffer also comes from this heap, at the time when the stack needs it. CM7 has no RTOS and no heap. Keep this section current: <code>Documents_Tools/heap_diagram/heap_section.py</code> generates it (rule "CM4 heap diagram" in <code>CLAUDE.md</code>).</p>
  <figure>
    <div class="scroll">
{bar}
    </div>
    <figcaption>Heap use with build {BUILD} ({DATE}). <b>Measured</b> (<code>sys-stats</code>): the free heap 48 s after boot, and the minimum free heap under the highest load (REGRESSION N5, 30-minute stress test). <b>Calculated</b> from the configuration and the compiled sizes (heap_4 block header {HDR} B): task stacks and control blocks ({TCB} B each), {RX_BUFFERS} Ethernet RX buffers of {num(RX_BUFFER)} B (<code>ETH_RX_DESC_CNT</code>; the driver keeps one buffer in each RX descriptor), the IP event queue ({IP_EVENTS} events × {IP_EVENT} B). <b>Estimated</b>: {LISTEN_SOCKETS} listening sockets ({SOCKET} B each, with an event group). <b>Kernel objects</b> is the remainder of the boot use: queues, mutexes, semaphores, event groups, software timers and the CLI command list. <b>Traffic peak</b> is the extra use under the highest load: network buffers for frames in flight, TCP stream buffers and child sockets of connected clients. The heap never had less than {num(MIN_FREE_UNDER_LOAD[0])} B ({kb(MIN_FREE_UNDER_LOAD[0])}) free.</figcaption>
  </figure>
  <div class="legend">
    <span><i class="sw cm4"></i>application tasks</span>
    <span><i class="sw dma"></i>network (FreeRTOS+TCP, driver, datastream)</span>
    <span><i class="sw peak"></i>network, only under traffic</span>
    <span><i class="sw shared"></i>RTOS services (kernel tasks and objects)</span>
    <span><i class="sw free"></i>free</span>
  </div>
  <figure>
    <div class="scroll">
{stk}
    </div>
    <figcaption>Stack of each task ({len(TASKS)} tasks, {num(words)} words = {kb(words * 4)} from the heap). The dark part is the highest use, the light part is the minimum free stack (<code>task-stats</code>, high-water mark in 32-bit words), at boot and under the highest load. The thin line in each bar is the 25 % limit of REGRESSION B3. Values in italics with "(c)" are calculated, not measured. Below the limit: {low_txt}.</figcaption>
  </figure>
</section>
'''

page = open(PAGE).read()
m = re.search(r"\n<section>\n  <h2>5 · CM4 FreeRTOS heap</h2>.*?</section>\n", page, re.S)
if m:
    page = page[:m.start()] + html + page[m.end():]
else:
    i = page.rindex("</section>\n") + len("</section>\n")
    page = page[:i] + html + page[i:]
open(PAGE, "w").write(page)
print(f"used at boot {used_boot} B, under load {used_peak} B; tasks {len(TASKS)}; below the limit: {[t[0] for t in low]}")
