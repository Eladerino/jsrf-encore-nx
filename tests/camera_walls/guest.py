"""The camera walls against a stand-in for the game's memory, and against the
Switch build's pinned guest registers.

guest_main.c takes port/camera_walls_guest.h and port/camera_walls.c as they
are. open: nothing near, five lines asked and the camera untouched. frame: a
wall along the view, moved across from, with the guest's registers and the
world's hit counts as they were after. turned: an eye the right stick put
through a wall, brought in to it. full: a hit table nearly full, so nothing
asked. rooms: 60000 frames through made-up rooms, the table never past its
end and never more than CAMWALL_LINES_MOST lines a frame.

With aarch64-linux-gnu-gcc and qemu-aarch64 on PATH the same cases run as the
Switch build compiles them, the guest registers pinned in w19-w25. That is
the RECOMP_CAM_WALLS=1 crash: camera_walls.c built without the pinned
registers dies in view_corner in the first frame. Its place in
port/CMakeLists.txt's list is checked on every machine.
CC, when set, is the compiler instead of gcc.
"""
import os
import pathlib
import re
import shlex
import shutil
import subprocess
import tempfile

root = pathlib.Path(__file__).resolve().parents[2]
cases = ["open", "frame", "turned", "full", "rooms"]
flags = ["-std=gnu11", "-O2", "-Wall", "-Wextra", "-Iport"]
pinned = ["-include", "templates/runtime/recomp_guest_regs.h", "-DJSRF_GUEST_REGS"]


def run(command, name):
    done = subprocess.run(command + [name], capture_output=True, text=True, timeout=60)
    if done.returncode != 0:
        raise SystemExit(f"{name}: exit {done.returncode}\n{done.stdout}{done.stderr}")
    print(done.stdout.strip(), done.stderr.strip())


block = re.search(r"\nif\(JSRF_GUEST_REGS\)\n(.*?)\nendif\(\)",
                  (root / "port/CMakeLists.txt").read_text(encoding="utf-8"), re.S)
if not block or "/camera_walls.c" not in block.group(1):
    raise SystemExit("port/CMakeLists.txt: camera_walls.c is not compiled with the pinned guest registers")

with tempfile.TemporaryDirectory(prefix="camera_walls_guest-") as directory:
    out = pathlib.Path(directory)
    exe = str(out / "test.exe")
    cc = shlex.split(os.environ.get("CC", "gcc"))
    subprocess.run(cc + flags + ["tests/camera_walls/guest_main.c", "port/camera_walls.c",
                                 "-o", exe, "-lm"], cwd=root, check=True)
    for name in cases:
        run([exe], name)

    cross, qemu = shutil.which("aarch64-linux-gnu-gcc"), shutil.which("qemu-aarch64")
    if not (cross and qemu):
        print("camera_walls guest: pinned registers NOT RUN (needs aarch64-linux-gnu-gcc and qemu-aarch64)")
    else:
        exe = str(out / "pinned")
        subprocess.run([cross, "-static"] + flags + pinned
                       + ["tests/camera_walls/guest_main.c", "port/camera_walls.c", "-o", exe, "-lm"],
                       cwd=root, check=True)
        print("pinned registers:")
        for name in cases:
            run([qemu, exe], name)
print("camera_walls guest: all cases pass")
