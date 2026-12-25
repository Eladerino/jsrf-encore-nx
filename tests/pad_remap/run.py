"""Compile the real input layer (src/input/xinput_device.c), its button map
(src/input/pad_remap.h) and the real menu core (src/nv2a_dk/nv2a_dk_menu.c)
over a fake SDL pad, and drive them one case to a run.

plain: with nothing remapped, every pad state reads as it did before the
map existed, with the Nintendo layout off and on. rules: random binds and
random settings lines never leave a job without a button or a button with
two jobs. menu: a press-to-bind prompt ignores the press that opened it,
keeps its answer from the menu, trades a busy button, and ends on Minus or
after ten seconds. restart: the saved line is read back by a new process,
follows the layout, and both resets drop it. escape: 400 random maps, and
Encore's menu and the game's own can still be moved through.

Also checks that src/nv2a_dk/dk_button_icons.h is what its SVGs make.
Needs GCC on PATH. POSIX hosts only.
CC, when set, is the compiler instead of gcc.
"""
import os
import pathlib
import shlex
import subprocess
import sys
import tempfile

if sys.platform == "win32":
    print("pad_remap: POSIX only, skipped on Windows")
    sys.exit(0)

root = pathlib.Path(__file__).resolve().parents[2]
cc = shlex.split(os.environ.get("CC", "gcc"))
defs = ["-DXBOXRECOMP_MENU=1", "-DXBOXRECOMP_DK_MENU=1"]
incs = ["-Itests/pad_remap/fake", "-Isrc", "-Isrc/input", "-Isrc/nv2a_dk", "-Isrc/platform"]

# The Switch's paths in the input layer alone: the menu core needs no
# platform define, and the C library's headers should not see one. The
# phone's menu flag goes to all of it: rows and hand-overs hang on it.
for target, everywhere, layer in [("switch", [], ["-D__SWITCH__"]),
                                  ("android", ["-DXBOXRECOMP_ENCORE_MENU=1"], [])]:
    with tempfile.TemporaryDirectory(prefix="pad_remap-") as directory:
        work = pathlib.Path(directory)
        objects = []
        for source, extra in [("src/input/xinput_device.c", layer),
                              ("src/nv2a_dk/nv2a_dk_menu.c", []),
                              ("src/platform/encore_env.c", []),
                              ("tests/pad_remap/stubs.c", []),
                              ("tests/pad_remap/test_main.c", ["-Wextra"])]:
            out = str(work / (pathlib.Path(source).stem + ".o"))
            subprocess.run(cc + ["-std=gnu11", "-O1", "-Wall", "-Wno-unused-function"] + defs + everywhere + extra
                           + incs + ["-c", source, "-o", out], cwd=root, check=True)
            objects.append(out)
        exe = str(work / "test")
        subprocess.run(cc + objects + ["-o", exe, "-lm"], cwd=root, check=True)

        # case: the settings file it starts from
        for case, file in [("plain", "plain"), ("rules", "rules"), ("menu", "played"),
                           ("restart", "played"), ("escape", "escape")]:
            env = {**os.environ, "JSRF_SETTINGS_FILE": str(work / file)}
            env.pop("RECOMP_NINTENDO_LAYOUT", None)
            run = subprocess.run([exe, case], env=env, capture_output=True, text=True, timeout=60)
            lines = run.stderr.strip().splitlines() or ["(no output)"]
            if run.returncode != 0:
                raise SystemExit(f"{target} {case}: exit {run.returncode}\n" + "\n".join(lines[-12:]))
            print(f"{target} {lines[-1]}")

subprocess.run([sys.executable, "tools/button_icons/make_header.py", "--check"], cwd=root, check=True)
print("pad_remap: all 5 cases pass, as the Switch and as the phone")
