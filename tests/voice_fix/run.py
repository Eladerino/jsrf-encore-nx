"""Compile D3's pure routing and joining (port/voice_fix.h) and
drive it without the game.

route: id 57 with the fix live is built by the wrap; every other
id, and id 57 with the fix off or pv_yoyob.dat missing, calls
through. join: the SE directory joined with pv_yoyob.dat in the
original's "%s%s" shape, bounded to the buffer. map: the boot
write of 57 into entry 7 of the player sound map happens only
with the row on and the file present. Requires GCC on PATH. CC,
when set, is the compiler.
"""
import os
import pathlib
import shlex
import subprocess
import tempfile

root = pathlib.Path(__file__).resolve().parents[2]
cc = shlex.split(os.environ.get("CC", "gcc"))

cases = {
    "route": ["route: id 57 live intercepts, every other call goes through"],
    "join": ["join: SE directory + pv_yoyob.dat, the original's join, bounded"],
    "map": ["map: write 57 to entry 7 only when on and the file is there"],
}

with tempfile.TemporaryDirectory(prefix="voice_fix-") as directory:
    exe = str(pathlib.Path(directory) / "test.exe")
    subprocess.run(cc + ["-std=c11", "-Wall", "-Wextra", "-Iport",
                         "tests/voice_fix/test_main.c", "-o", exe],
                   cwd=root, check=True)
    for name, logs in cases.items():
        run = subprocess.run([exe, name], capture_output=True, text=True, timeout=10)
        if run.returncode != 0:
            raise SystemExit(f"{name}: exit {run.returncode}\n{run.stdout}{run.stderr}")
        for line in logs:
            if line not in run.stdout:
                raise SystemExit(f"{name}: no '{line}' in the output:\n{run.stdout}")
        print(run.stdout.strip())
print("voice_fix: all", len(cases), "cases pass")
