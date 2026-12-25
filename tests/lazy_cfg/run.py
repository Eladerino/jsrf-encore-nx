"""Compile the first-use setting resolution (port/lazy_cfg.h) and
drive it without the game, and without opening any menu.

saved: a settings file holding non-default values is found by the
exact calls the engine getters make (volume and brightness among
them) on first use alone. defaults: no file, the defaults come
back. env: a RECOMP_ variable still wins over the file. The file
is read by a stand-in encore_cfg_get running the menu core's own
scan (stub_cfg.c). Requires GCC on PATH. CC, when set, is the
compiler.
"""
import os
import pathlib
import shlex
import subprocess
import tempfile

root = pathlib.Path(__file__).resolve().parents[2]
cc = shlex.split(os.environ.get("CC", "gcc"))

cases = {
    "saved": ["saved: first use finds the file's values, no menu open"],
    "defaults": ["defaults: no file, the defaults the engine always used"],
    "env": ["env: the RECOMP_ variable still wins over the file"],
}

with tempfile.TemporaryDirectory(prefix="lazy_cfg-") as directory:
    exe = str(pathlib.Path(directory) / "test.exe")
    subprocess.run(cc + ["-std=c11", "-Wall", "-Wextra", "-Iport",
                         "tests/lazy_cfg/test_main.c",
                         "tests/lazy_cfg/stub_cfg.c",
                         "src/platform/encore_env.c", "-o", exe],
                   cwd=root, check=True)
    for name, logs in cases.items():
        run = subprocess.run([exe, name], capture_output=True, text=True, timeout=10)
        if run.returncode != 0:
            raise SystemExit(f"{name}: exit {run.returncode}\n{run.stdout}{run.stderr}")
        for line in logs:
            if line not in run.stdout:
                raise SystemExit(f"{name}: no '{line}' in the output:\n{run.stdout}")
        print(run.stdout.strip())
print("lazy_cfg: all", len(cases), "cases pass")

# Review 2 (on 4de9697): the reader used to sit inside the Android
# block of the menu core, so the Switch flavour -- this same core
# built without XBOXRECOMP_ENCORE_MENU -- linked no reader at all
# and every saved D value waited for the first menu open. Compile
# the real TU the Switch way and require the symbol, defined.
with tempfile.TemporaryDirectory(prefix="lazy_cfg-menu-") as directory:
    obj = str(pathlib.Path(directory) / "menu.o")
    cmd = cc + ["-std=c11", "-D_GNU_SOURCE", "-DNV2A_DK_MENU",
                "-Isrc/nv2a_dk", "-Isrc", "-Iport"]
    if pathlib.Path("/usr/include/SDL2/SDL.h").exists():
        cmd += ["-I/usr/include/SDL2"]
    cmd += ["-c", "src/nv2a_dk/nv2a_dk_menu.c", "-o", obj]
    subprocess.run(cmd, cwd=root, check=True)
    syms = subprocess.run(["nm", obj], capture_output=True, text=True,
                          check=True).stdout
    if " T encore_cfg_get\n" not in syms:
        raise SystemExit("menu core without the Android define does "
                         "not define encore_cfg_get:\n" + syms)
    print("menu core, Switch flavour: encore_cfg_get is defined")
