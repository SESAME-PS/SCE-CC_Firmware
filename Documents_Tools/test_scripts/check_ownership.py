#!/usr/bin/env python3
"""check_ownership.py [REF] : which CM4 task writes and reads each shared value (spec task_messages, T1 and T2). No rig.

It follows each function up to the tasks, timers and interrupts that call it. Then it lists:
  T1  each write to the start, the stop and the settings of the regulation (SHARED) and to the HRTIM outputs, with
      the task. Pass: only the PS task, and the places in PERMITTED.
  TM6 each write of a register or a parameter that write_cm7_settings() copies: the writer must send SETTINGS after it.
  T2  each flag of FLAGS that one task writes as a command and another task polls. Pass: none is left.
  --  all file variables that one task writes and a different task reads (information only, to find new flags).
Without REF it reads the working tree; with REF a git version, for example master. Exit 1 when T1 or T2 fails.
Limit: it reads names, not the preprocessor. Code in "#if 0" counts too."""
import re, subprocess, sys
from collections import defaultdict
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
REF = sys.argv[1] if len(sys.argv) > 1 else None
DIRS = ("CM4/application/source", "CM4/Core/Src", "Common/Src")
SETTINGS = r"regulator_enable|vout_\w+|kp|ki|feedforward_gain|duty_m\w+|waveform_\w+|signal_tolerance|feedback_filter_divisor|adc_offset|adc_gain"
# T1: writes that are not in the PS task and are permitted: (function, reason)
PERMITTED = {"main": "seed at the boot, before CM7 starts", "outputs_off": "crash path",
             "check_outputs_obey": "direct stop of the Supervisor (TM2)"}
# T2: a command that goes as a flag or as a register: name -> (fact of the spec, what it asks for)
FLAGS = {"MACHINE_STATE": ("F1", "start and stop of the loop"), "m_reset_request": ("F5", "Reset of the PS faults"),
         "SUPERVISOR_STATE": ("F6", "end of the Reset"), "m_faults": ("F7", "a new fault of the PS task"),
         "outputs_applied": ("F9", "the switches are set"), "adc_config_handled": ("F9", "the ADC is configured")}
COMMAND_READER = {"MACHINE_STATE": "command_loop", "SUPERVISOR_STATE": "machine_reset", "m_faults": "checkInterlocks",
                  "m_reset_request": "ps_poll", "outputs_applied": "ana18b_apply_switches",
                  "adc_config_handled": "ad7606c_wait_configured"}
T2_PERMITTED = {"m_faults": "a state, not a command: the PS task stopped the loop, and its poll comes directly before this one (S8)",
                "adc_config_handled": "CM7 has no RTOS and no interrupt to CM4 for it; the user permits this check each 5 ms (S4)"}


def git(*a):
    return subprocess.run(["git", "-C", str(ROOT), *a], capture_output=True, text=True, check=True).stdout


def clean(t):
    keep = lambda m: re.sub(r"[^\n]", " ", m[0])
    return re.sub(r"/\*.*?\*/|//[^\n]*|\"(?:\\.|[^\"\\\n])*\"", keep, t, flags=re.S)


code = {}
for d in DIRS:
    names = git("ls-tree", "--name-only", REF, d + "/").split() if REF else [f"{d}/{p.name}" for p in (ROOT / d).iterdir()]
    for f in sorted(names):
        if f.endswith(".c") and "dualcore" not in f:
            code[f] = clean(git("show", f"{REF}:{f}") if REF else (ROOT / f).read_text(errors="replace"))

# (file, name) -> (first line, text); the rest of each file is its file scope
funcs, scope = {}, {}
for f, t in code.items():
    rest = t
    for m in re.finditer(r"^[A-Za-z_][\w \t*]*?\b(\w+)\s*\([^;{}]*\)\s*\{", t, re.M):
        depth, i = 1, m.end()
        while depth and i < len(t):
            depth += {"{": 1, "}": -1}.get(t[i], 0)
            i += 1
        funcs[f, m[1]] = (t.count("\n", 0, m.start()) + 1, t[m.start():i])
        rest = rest.replace(t[m.start():i], "")
    scope[f] = rest

roots = {}
for (f, n), (_, t) in funcs.items():
    for m in re.finditer(r"xTaskCreate\w*\s*\(\s*(\w+)", t):
        roots[m[1]] = m[1].removeprefix("prv")
    if "tcp_server_on_client(" in t and not n.startswith("tcp_server"):
        roots.update({c: "IP task" for c in re.findall(r"tcp_server_on_client\([^,]*,\s*(\w+)\)", t)})
    if re.search(r"TimerCallback$|IRQHandler$", n) or n == "main":
        roots[n] = n.removeprefix("prv")
# a table in the file scope (for example m_rules): a function that uses the table uses its functions
tables = {f: {m[1]: m[2] for m in re.finditer(r"\b(\w+)\s*(?:\[\s*\])?\s*=\s*\{(.*?)\n?\};", s, re.S)} for f, s in scope.items()}
words = {k: set(re.findall(r"\w+", t)) for k, (_, t) in funcs.items()}
for k in words:
    for name, body in tables[k[0]].items():
        if name in words[k]:
            words[k] |= set(re.findall(r"\w+", body))
callers = defaultdict(set)
where = defaultdict(list)
for k in funcs:
    where[k[1]].append(k)
for k, w in words.items():
    for n in w & set(where):
        for target in where[n]:
            if target != k and (len(where[n]) == 1 or target[0] == k[0]):
                callers[target].add(k)


def tasks(key):
    out, seen, todo = set(), set(), [key]
    while todo:
        k = todo.pop()
        if k in seen:
            continue
        seen.add(k)
        if k[1] in roots:
            out.add(roots[k[1]])
            continue            # a create function names the task: do not go up from there
        up = callers[k]
        if not up:              # a console command, or a callback of the datastream library
            out.add("Command tasks")
        todo += up
    return out


WRITE = r"(?:\[[^\]]*\])?\s*(?:=(?!=)|\+\+|\|=|&=|\+=)"
bad = []
print(f"# check_ownership {REF or 'working tree'}\n\nT1: writes to the regulation")
for (f, n), (first, t) in sorted(funcs.items()):
    for i, line in enumerate(t.split("\n")):
        for m in re.finditer(rf"SHARED\.({SETTINGS}){WRITE}|\b(ODISR|OENR)\s*=(?!=)", line):
            what, who = m[1] or m[2], tasks((f, n))
            ok = who == {"PSTask"} or n in PERMITTED
            if not ok:
                bad.append("T1")
            print(f"  {'ok  ' if ok else 'FAIL'} {what:24} {f}:{first + i} {n}()  <- {PERMITTED.get(n) or ', '.join(sorted(who))}")

print("\nT2: commands that a task finds by a poll")
for name, (fact, why) in FLAGS.items():
    reader = COMMAND_READER[name]
    hits = [k for k in where.get(reader, []) if re.search(rf"\b{name}\b", funcs[k][1]) or
            any(re.search(rf"\b{name}\b", funcs[c][1]) for w in words[k] & set(where) for c in where[w] if c != k)]
    writers = sorted({x for k, (_, t) in funcs.items() if re.search(rf"\b{name}{WRITE}", t) for x in tasks(k)}) or ["CM7"]
    if name in T2_PERMITTED and hits:
        print(f"  ok   {fact:4} {name:20} {why}: {T2_PERMITTED[name]}")
    elif hits and writers == sorted(tasks(hits[0])):
        print(f"  ok   {fact:4} {name:20} {why}: only {', '.join(writers)} writes and reads it")
    elif hits:
        bad.append("T2")
        print(f"  FAIL {fact:4} {name:20} {why}: written by {', '.join(writers)}; polled in {reader}() by {', '.join(sorted(tasks(hits[0])))}")
sup = "\n".join(t for (f, n), (_, t) in funcs.items() if f.endswith("supervisor.c"))
if re.search(r"case supervisor_message_SET_SOFT_INTERLOCK:\s*setAlarm\([^;]*;\s*break;", sup):
    bad.append("T2"); print("  FAIL F4   INTERLOCKS           soft interlock: its message only sets the bit, the stop waits for the next poll")
fw = "\n".join(t for (f, n), (_, t) in funcs.items() if f.endswith("fw_update.c"))
if re.search(r"xTaskNotifyWait\([^;]*,\s*0u?\s*\)", fw):
    bad.append("T2"); print("  FAIL F8   message              firmware apply and rollback: the task looks for the message with no wait, after its TCP wait")

print("\nTM6: writers of a setting that CM7 uses. After the write, each must call ps_settings_changed()")
copy = funcs.get(("CM4/application/source/ps.c", "write_cm7_settings"), (0, ""))[1]
names = set(re.findall(r"(?:PARS|REGS)\.byName\.(\w+)", copy))
print(f"  settings: {', '.join(sorted(names))}")
SETTERS = re.compile(rf"\b(?:PARS|REGS)\.byName\.(?:{'|'.join(sorted(names)) or 'x^'}){WRITE}|memcpy\(\s*m_load_target")
for (f, n), (first, t) in sorted(funcs.items()):
    found = [m for m in SETTERS.finditer(t)]
    if not found or not copy:
        continue
    after = t[found[-1].end():]
    sends = "ps_settings_changed" in after or any("ps_settings_changed" in funcs[k][1] for w in set(re.findall(r"\w+", after)) & set(where) for k in where[w])
    bad += [] if sends else ["TM6"]
    print(f"  {'ok  ' if sends else 'FAIL'} {f}:{first + t.count(chr(10), 0, found[0].start())} {n}()  <- {', '.join(sorted(tasks((f, n))))}")
for hook in ("dsRegisterSetCallback", "dsParameterSetCallback"):      # all writes of the datastream library, the console and the panel
    sends = any("ps_settings_changed" in funcs[k][1] for k in where.get(hook, []))
    bad += [] if sends or "ps_settings_changed" not in "".join(code.values()) else ["TM6"]
    print(f"  {'ok  ' if sends else 'none'} {hook}(): datastream TCP and UDP, console, panel")

print("\nFile variables with a writer and a reader in different tasks (information)")
for f, s in scope.items():
    for m in re.finditer(r"^static\s+(?!const)(?:volatile\s+)?[\w ]+?\**\s*(m_\w+)\s*(?:\[[^\]]*\])?\s*(?:=|;)", s, re.M):
        v = m[1]
        w = {x for (g, n), (_, t) in funcs.items() if g == f and re.search(rf"\b{v}(?:\.\w+)*{WRITE}", t) for x in tasks((g, n))}
        r = {x for (g, n), (_, t) in funcs.items() if g == f and re.search(rf"\b{v}\b(?!(?:\.\w+)*{WRITE})", t) for x in tasks((g, n))}
        if w and r - w:
            print(f"  {f.split('/')[-1]:20} {v:22} {', '.join(sorted(w))}  ->  {', '.join(sorted(r - w))}")
print(f"\nT1: {bad.count('T1')} write(s) outside the PS task. T2: {bad.count('T2')} polled command(s). TM6: {bad.count('TM6')} writer(s) with no message.")
sys.exit(bool(bad))
