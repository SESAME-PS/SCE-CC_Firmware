#!/usr/bin/env python3
"""check_ide.py : check that STM32CubeIDE and the Makefile make the same firmware.

It builds the working tree with the Makefile. Then it copies the source files to a temporary folder
and builds the copy with STM32CubeIDE, without a window. It compares the source files, the options,
the link sequence and the images of both cores. check_all.sh --ide starts it.

The IDE gets its own workspace, configuration and home folder, so the workspace of the user does
not change. The temporary folder is in .scratch/, which Git ignores. It stays only after a failure.
Exit 0: equal. 1: a difference, or a build failed. Time: about 2 minutes.
"""
import glob
import os
import re
import shlex
import shutil
import subprocess
import sys
import tempfile

ROOT = os.path.realpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", ".."))
# CubeIDE 2.3.0 adds these options to the .cproject options. They change no byte of the images.
IDE_ONLY = {"-ftls-model=local-exec", "-z", "noexecstack"}


def run(cmd, log, **kw):
    """Run a command, write its output to a file, and return the text. Stop the check if it fails."""
    with open(log, "w") as f:
        rc = subprocess.run(cmd, stdout=f, stderr=subprocess.STDOUT, stdin=subprocess.DEVNULL, **kw).returncode
    text = open(log, errors="replace").read()
    if rc:
        errors = [l for l in text.splitlines() if re.search(r"error[: ]|undefined reference", l, re.I)]
        print("\n".join(errors[:5]))
        sys.exit(f"ERROR: {os.path.basename(cmd[0])} gives exit {rc}. Log: {log}")
    return text


def copy_sources(dst):
    """Copy the files of the working tree that Git has or does not ignore, without the documents."""
    sub = "CM4/Middlewares/Third_Party/datastream"
    for top in (ROOT, os.path.join(ROOT, sub)):
        names = subprocess.run(["git", "-C", top, "ls-files", "-z", "-c", "-o", "--exclude-standard"],
                               capture_output=True, text=True, check=True).stdout.split("\0")
        for n in set(names):
            src = os.path.join(top, n)
            if not n or n.startswith(("Documents_Tools/", "docs/")) or not os.path.isfile(src):
                continue
            to = os.path.join(dst, os.path.relpath(src, ROOT))
            os.makedirs(os.path.dirname(to), exist_ok=True)
            shutil.copy2(src, to)


def commands(text, root):
    """Return {core: {source: options}} and {core: link options} from the command lines of a build.
    All paths become relative to the top of the repository."""
    comp, link = {"CM7": {}, "CM4": {}}, {}
    for line in text.splitlines():
        if not re.match(r'\s*"?[^\s"]*arm-none-eabi-gcc"? ', line):
            continue
        args = shlex.split(line)[1:]
        core = "CM7" if "-mcpu=cortex-m7" in args else "CM4"

        def norm(path):     # the working folder is CM?/Build or CM?/Release_Combined
            return os.path.relpath(os.path.join(root, core, "Build", path), root)

        opts, src = [], None
        it = iter(args)
        for a in it:
            if a == "-o":
                next(it)
            elif a.startswith("-I"):
                opts.append("-I" + norm(a[2:]))
            elif a.startswith("-T"):
                opts.append("-T" + norm(a[2:]))
            elif re.search(r"\.[cs]$", a) and a[0] != "-":
                src = norm(a)
            elif not a.startswith(("-MF", "-MT", "@")):
                opts.append(a)
        if src is None:
            link[core] = opts
        else:
            # The Makefile gives no -I to the startup files, because they include no header.
            comp[core][src] = [o for o in opts if not (src.endswith(".s") and o.startswith("-I"))]
    return comp, link


def main():
    ide = sorted(glob.glob("/opt/st/stm32cubeide_*/headless-build.sh"))
    if not ide:
        sys.exit("ERROR: STM32CubeIDE is not in /opt/st")
    os.makedirs(os.path.join(ROOT, ".scratch"), exist_ok=True)
    tmp = tempfile.mkdtemp(prefix="check_ide.", dir=os.path.join(ROOT, ".scratch"))
    tree = os.path.join(tmp, "tree")
    bad = []

    # The Makefile: the build, then a dry run of a full build, which shows all command lines.
    run(["make", "-C", ROOT, "-j8"], os.path.join(tmp, "make.log"))
    dry = run(["make", "-C", ROOT, "-n", "-B"], os.path.join(tmp, "make_lines.log"))
    copy_sources(tree)

    # STM32CubeIDE. The sequence of the two projects is not fixed, and CM4 reads the CM7 image.
    # So CM4 starts when CM7 is complete.
    env = {k: v for k, v in os.environ.items() if k not in ("DISPLAY", "WAYLAND_DISPLAY", "MAKEFLAGS", "MAKELEVEL")}
    env["HOME"] = os.path.join(tmp, "home")
    os.makedirs(env["HOME"])
    text = ""
    for core in "CM7", "CM4":
        cmd = [ide[-1], "-data", os.path.join(tmp, "ws"), "-configuration", os.path.join(tmp, "conf")]
        if core == "CM7":
            cmd += ["-import", os.path.join(tree, "CM7"), "-import", os.path.join(tree, "CM4")]
        cmd += ["-build", f"SCE-CC_Firmware_{core}/Release_Combined", "--launcher.appendVmargs",
                "-vmargs", "-Duser.home=" + env["HOME"], "-Xmx1024m"]
        text += run(cmd, os.path.join(tmp, f"ide_{core}.log"), env=env)

    (mk_comp, mk_link), (ide_comp, ide_link) = commands(dry, ROOT), commands(text, tree)
    for core in "CM7", "CM4":
        m, i = mk_comp[core], ide_comp[core]
        if not m or not i:
            bad.append(f"{core}: no compile lines found (Makefile {len(m)}, CubeIDE {len(i)})")
        for s in sorted(i.keys() - m.keys()):
            bad.append(f"{core}: only CubeIDE compiles {s} (add it to {core}/sources.list, or exclude it in .cproject)")
        for s in sorted(m.keys() - i.keys()):
            bad.append(f"{core}: only the Makefile compiles {s}")
        # One message for each different set of options, not one for each file.
        diffs = {}
        for s in m.keys() & i.keys():
            a, b = m[s], [o for o in i[s] if o not in IDE_ONLY]
            if sorted(set(a)) != sorted(set(b)):
                d = f"only Makefile {sorted(set(a) - set(b))}, only CubeIDE {sorted(set(b) - set(a))}"
                diffs.setdefault(d, []).append(s)
            elif [o for o in a if o[:2] in ("-I", "-O")] != [o for o in b if o[:2] in ("-I", "-O")]:
                diffs.setdefault("the sequence of the -I or -O options", []).append(s)
        bad += [f"{core}: different options for {len(s)} files ({sorted(s)[0]} ...): {d}" for d, s in diffs.items()]
        a, b = mk_link.get(core, []), [o for o in ide_link.get(core, []) if o not in IDE_ONLY]
        if sorted(a) != sorted(b):
            bad.append(f"{core}: different link options: only Makefile {sorted(set(a) - set(b))}, "
                       f"only CubeIDE {sorted(set(b) - set(a))}")
        # The names of the object folders are different, so compare the file names.
        ide_list = open(os.path.join(tree, core, "Release_Combined", "objects.list")).read().split()
        seq_i = [os.path.basename(o.strip('"'))[:-2] for o in ide_list]
        seq_m = [os.path.splitext(os.path.basename(s))[0] for s in open(os.path.join(ROOT, core, "sources.list")).read().split()]
        if seq_i != seq_m and sorted(seq_i) == sorted(seq_m):
            k = next(k for k in range(len(seq_i)) if seq_i[k] != seq_m[k])
            bad.append(f"{core}: different link sequence: line {k + 1} of {core}/sources.list is {seq_m[k]}, CubeIDE has {seq_i[k]}")
        for e in "bin", "hex":
            f = os.path.join(core, "Release_Combined", f"SCE-CC_Firmware_{core}.{e}")
            if open(os.path.join(ROOT, f), "rb").read() != open(os.path.join(tree, f), "rb").read():
                bad.append(f"{core}: the .{e} images are different")
        print(f"{core}: {len(m)} source files with the Makefile, {len(i)} with CubeIDE")

    if bad:
        print("\n".join("DIFFERENCE  " + b for b in bad))
        print("RESULT: FAIL. Files:", tmp)
        return 1
    shutil.rmtree(tmp)
    print("RESULT: PASS. The Makefile and STM32CubeIDE make the same images.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
