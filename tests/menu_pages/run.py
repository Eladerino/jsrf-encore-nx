"""The menu's pages: what the MUSIC page's status and help rows say, that
nothing on a page points at a row that is not there, and that every value
fits the front end's buffer. Builds the real nv2a_dk_menu.c into the test,
once as the Switch has it and once as Android does, with the rest of the
game left out (what these rows never call is unresolved).
Requires GCC on PATH, on Linux. CC, when set, is the compiler instead of gcc.
"""
import os
import pathlib
import shlex
import subprocess
import sys
import tempfile

if not sys.platform.startswith("linux"):
    print("menu_pages: SKIP (needs GNU ld)")
    raise SystemExit(0)
root = pathlib.Path(__file__).resolve().parents[2]
cc = shlex.split(os.environ.get("CC", "gcc"))
with tempfile.TemporaryDirectory(prefix="menu_pages-") as d:
    for name, defs in (("switch", []), ("android", ["-DXBOXRECOMP_ENCORE_MENU=1"])):
        exe = f"{d}/{name}"
        subprocess.run(cc + ["-std=gnu11", "-O1", "-w", "-no-pie", "-DNV2A_DK_MENU", *defs,
                             "-Isrc/nv2a_dk", "-Isrc", "-Iport", "tests/menu_pages/test_main.c",
                             "-o", exe, "-lpthread", "-lm", "-Wl,--unresolved-symbols=ignore-all"],
                       cwd=root, check=True)
        subprocess.run([exe, name], env=dict(os.environ, JSRF_SETTINGS_FILE=f"{d}/{name}.txt"),
                       cwd=d, check=True, timeout=30)
