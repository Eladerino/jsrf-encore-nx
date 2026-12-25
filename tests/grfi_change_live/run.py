"""CHANGE GRAFFITI's own steps (port/recomp_manual.c), cut out as they stand
and driven against a stand-in game: the saved designs are read a few slots a
step and by themselves once play is reached, a list never shifts under a
pick, and every request ends in an answer the caller can read.
Requires GCC on PATH. CC, when set, is the compiler instead of gcc.
"""
import os
import pathlib
import shlex
import subprocess
import tempfile

root = pathlib.Path(__file__).resolve().parents[2]
src = (root / "port/recomp_manual.c").read_text(encoding="utf-8")


def cut(a, b):
    i = src.index(a)
    return src[i:src.index(b, i)]


lists = cut("/* ---- the snapshot the menu's lists are built from", "/* The scene the gates read, in skater_swap.c's terms")
step = cut("static void grfi_change_step(uint32_t flow, double now, int pad_down)\n{", "/* The graffiti list's start functions are NOT hooked")
cc = shlex.split(os.environ.get("CC", "gcc"))
with tempfile.TemporaryDirectory(prefix="grfi_change_live-") as d:
    d = pathlib.Path(d)
    (d / "lists.inc").write_text(lists, encoding="utf-8")
    (d / "step.inc").write_text(step, encoding="utf-8")
    exe = str(d / "test.exe")
    san = [] if os.name == "nt" else ["-fsanitize=address,undefined", "-fno-sanitize-recover=all"]
    subprocess.run(cc + ["-std=gnu11", "-O1", "-g", "-w", *san, "-Iport", "-Isrc/nv2a_dk", f"-I{d}", "tests/grfi_change_live/test_main.c",
                         "-o", exe, "-lpthread", "-lm"], cwd=root, check=True)
    raise SystemExit(subprocess.run([exe], timeout=60, env=dict(os.environ, GRFI_LIVE_DIR=str(d))).returncode)
