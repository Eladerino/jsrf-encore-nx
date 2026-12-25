"""WIDE MENUS off means off: the menus' wrappers, cut from
port/recomp_manual.c as they stand, are driven in a wide scene with
RECOMP_WIDE_MENUS unset, 0 and 1. Off, nothing may be marked, however wide
the scene is: True Wide is wide in ordinary play too. On, the street pause
menu's part and its map are. Requires GCC on PATH; CC, when set, is the
compiler instead of gcc.
"""
import os
import pathlib
import re
import shlex
import subprocess
import sys
import tempfile

root = pathlib.Path(__file__).resolve().parents[2]
cc = shlex.split(os.environ.get("CC", "gcc"))
source = (root / "port/recomp_manual.c").read_text(encoding="utf-8")


def cut(start, end, keep_end=False):
    if source.count(start) != 1:
        sys.exit(f"wide_off: recomp_manual.c no longer has one {start!r}")
    i = source.index(start)
    j = source.index(end, i)
    return source[i:j + (len(end) if keep_end else 0)]


pieces = [
    cut("static uint32_t guest_call_cdecl(void (*fn)", "\n}\n", True),
    cut("int ws_inject_mark(unsigned piece, int side, unsigned flags)\n{", "\n}\n", True),
    cut("static int wide_menus_on(void)\n{", "\n}\n", True),
    cut("static int wm_menus_active(void)\n{", "\n}\n", True),
    cut("static int s_wm_model_open;", "/* The node functions, one for each way"),
    cut("#define WM_BEGIN_WRAP(va, kind)", "extern void sub_001133A0_gen(void);"),
    cut("#define WM_MAP_WRAP(va, mode, piece)", "extern void sub_001137B0_gen(void);"),
]
# No other wrapper may ask for the scene alone.
menus = cut("#define WM_FILL_WRAP(va, plain)", "/* Minimal HUD counters")
if "nv2a_wide_scene()" in re.sub(r"/\*.*?\*/", "", menus, flags=re.S):
    sys.exit("wide_off: a menu wrapper asks nv2a_wide_scene(), not wm_menus_active()")

with tempfile.TemporaryDirectory(prefix="wide-off-") as directory:
    tmp = pathlib.Path(directory)
    (tmp / "wrappers.h").write_text('#include "platform/encore_env.h"   /* wide_menus_on reads through the overlay (Review 3) */\n'
                                    + "\n".join(pieces), encoding="utf-8")
    exe = str(tmp / "wide_off.exe")
    subprocess.run(cc + ["-O1", "-std=gnu11", "-Isrc/nv2a_gl", "-Iport", "-Isrc", "-I" + directory,
                         "tests/wide_off/test_main.c", "port/widescreen_menus.c",
                         "src/nv2a_gl/nv2a_wide.c", "src/platform/encore_env.c", "-o", exe, "-lm"], cwd=root, check=True)
    for value, want in ((None, 0), ("0", 0), ("1", 4)):
        env = {k: v for k, v in os.environ.items() if k != "RECOMP_WIDE_MENUS"}
        if value is not None:
            env["RECOMP_WIDE_MENUS"] = value
        run = subprocess.run([exe], capture_output=True, text=True, timeout=30, env=env)
        got = run.stdout.strip()
        if run.returncode != 0 or got != f"marks {want}":
            sys.exit(f"wide_off: RECOMP_WIDE_MENUS={value}: wanted {want} marks, got {got!r}")
print("wide_off: all cases pass")
