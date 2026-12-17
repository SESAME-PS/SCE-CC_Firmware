#!/usr/bin/env python3
"""check_notify.py : R4 check of spec machine_task (REGRESSION S1).

Finds each xTaskNotify() / xTaskNotifyFromISR() in the CM4 application code
that is not guarded by app_notify(), and checks that its task is created: the
create function that fills the handle must be called somewhere. A raw notify
to a task that is never created can stop CM4 (fault A).

Code that runs only inside a task that is not created cannot send, so
the files of those tasks are listed, not failed (DEAD below).
Exit 1 when a raw notify goes to a task that is not created from live code."""
import os, re, sys

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', '..', '..')
DIRS = [os.path.join(ROOT, 'CM4', 'application', 'source'), os.path.join(ROOT, 'CM4', 'Core', 'Src')]

src = {}
for d in DIRS:
    for f in sorted(os.listdir(d)):
        if f.endswith('.c'):
            text = open(os.path.join(d, f), errors='replace').read()
            # Remove the comments, so commented-out calls do not count.
            text = re.sub(r'/\*.*?\*/', lambda m: '\n' * m.group(0).count('\n'), text, flags=re.S)
            text = re.sub(r'//[^\n]*', '', text)
            src[f] = text

# Handle -> create function, from "xTaskCreate(..., &handle)" in a function.
creator = {}
for f, text in src.items():
    for m in re.finditer(r'void\s+(\w+)\s*\([^)]*\)\s*\{(?:(?!\n\}).)*?xTaskCreate\w*\s*\((?:(?!\n\}).)*?&\s*(\w+)\s*\)',
                         text, re.S):
        creator[m.group(2)] = (m.group(1), f)


def created(handle):
    if handle not in creator:
        return None
    fn = creator[handle][0]
    return any(re.search(r'\b%s\s*\(\s*\)\s*;' % fn, t) for t in src.values())


# Files whose code runs only in a task that is not created.
DEAD = {f for h, (fn, f) in creator.items() if created(h) is False}

bad = 0
for f, text in src.items():
    for m in re.finditer(r'\bxTaskNotify(?:FromISR)?\s*\(\s*(\w+)', text):
        h = m.group(1)
        line = text[:m.start()].count('\n') + 1
        c = created(h)
        if c:
            continue
        if f in DEAD:
            print('dead   %s:%d -> %s (runs only in a task that is not created)' % (f, line, h))
            continue
        print('FAIL   %s:%d -> %s (%s)' % (f, line, h, 'not created' if c is False else 'unknown handle'))
        bad += 1

print('created: ' + ', '.join(sorted(h for h in creator if created(h))))
print('not created: ' + ', '.join(sorted(h for h in creator if created(h) is False)))
print('%d raw notify to a task that is not created' % bad)
sys.exit(1 if bad else 0)
