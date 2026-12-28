"""Compile the real input layer (src/input/xinput_device.c) the way the
Windows GL build compiles it -- _WIN32 + XBOXRECOMP_WIN_GL, over a fake
<windows.h> (tests/win_keys/fake) and the pad_remap suite's fake SDL --
and drive its keyboard through a fake nv_window_keys:

plain:   with the default map, every key reads as it did before the
         route, and the phone never sees the keyboard's d-pad.
remap:   a BUTTONS remap moves the keys with the pad seats they stand
         for, Start included.
layout:  the Nintendo layout trades the keys' face seats too.
capture: a key answers a BUTTONS prompt with its seat; while the
         prompt is up, neither source's keys reach the menu.

Also compiles the menu core with _WIN32 (object only, no link) so its
key-name table, prompt and BUTTONS rows are checked the way the
desktop build sees them; _putenv_s is the one call the host cannot
declare (the real CRT declares it), so that one warning is muted.
Needs GCC on PATH. POSIX hosts only.
"""
import pathlib
import shlex
import subprocess
import sys
import tempfile

if sys.platform == "win32":
    print("win_keys: POSIX only, skipped on Windows")
    sys.exit(0)

root = pathlib.Path(__file__).resolve().parents[2]
cc = shlex.split(__import__("os").environ.get("CC", "gcc"))
defs = ["-DXBOXRECOMP_MENU=1", "-DXBOXRECOMP_DK_MENU=1", "-DXBOXRECOMP_ENCORE_MENU=1"]
incs = ["-Itests/win_keys/fake", "-Itests/pad_remap/fake",
        "-Isrc", "-Isrc/input", "-Isrc/nv2a_dk", "-Isrc/platform"]

with tempfile.TemporaryDirectory(prefix="win_keys-") as directory:
    work = pathlib.Path(directory)
    objects = []
    for source, extra in [("src/input/xinput_device.c",
                           ["-D_WIN32", "-DXBOXRECOMP_WIN_GL=1"]),
                          ("src/platform/encore_env.c", []),
                          ("tests/win_keys/test_main.c", ["-Wextra"])]:
        out = str(work / (pathlib.Path(source).stem + ".o"))
        subprocess.run(cc + ["-std=gnu11", "-O1", "-Wall", "-Wno-unused-function"] + defs + extra
                       + incs + ["-c", source, "-o", out], cwd=root, check=True)
        objects.append(out)
    exe = str(work / "test")
    subprocess.run(cc + objects + ["-o", exe, "-lm", "-lpthread"], cwd=root, check=True)
    run = subprocess.run([exe], capture_output=True, text=True, timeout=60)
    sys.stderr.write(run.stderr)
    if run.returncode != 0:
        raise SystemExit(f"win_keys: exit {run.returncode}")

    # The menu core as the desktop build compiles it: object only.
    out = str(work / "nv2a_dk_menu_win.o")
    subprocess.run(cc + ["-std=gnu11", "-O1", "-Wall", "-Wno-unused-function",
                         "-Wno-implicit-function-declaration", "-D_WIN32"]
                   + defs + incs + ["-c", "src/nv2a_dk/nv2a_dk_menu.c", "-o", out],
                   cwd=root, check=True)
    print("win_keys: the menu core compiles as the Windows build sees it")
print("win_keys: all cases pass")
