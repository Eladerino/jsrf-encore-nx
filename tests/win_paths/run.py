"""The Windows launcher's settings path, turned round before anything cuts it
at a '/' (port/win_paths.h, called from port/main.c on Windows): the files
beside the settings are found there, and what a player already has in the
game's folder stays in use. Plain C, so it runs on any host with GCC.
"""
import pathlib
import subprocess
import sys
import tempfile

root = pathlib.Path(__file__).resolve().parents[2]
main = (root / "port/main.c").read_text(encoding="utf-8")
body = main[main.index("\nint main("):]
if body.find("win_paths_settle(") < 0 or body.find("win_paths_settle(") > body.find("win_read_options("):
    sys.exit("win_paths: port/main.c does not settle the paths before it reads options.txt")
with tempfile.TemporaryDirectory(prefix="win_paths-") as d:
    exe = f"{d}/test.exe"
    subprocess.run(["gcc", "-std=gnu11", "-O2", "-Wall", "-Wextra", "-Iport",
                    "tests/win_paths/test_main.c", "-o", exe], cwd=root, check=True)
    subprocess.run([exe], cwd=d, check=True, timeout=30)
