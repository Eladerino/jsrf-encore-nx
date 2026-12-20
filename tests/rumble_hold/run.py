"""The rumble hold decision, on the real code, without SDL.

Cuts RumbleHold, rumble_due and rumble_request from
src/input/xinput_device.c verbatim (from the struct to the "end of
rumble_due" marker) and builds them with tests/rumble_hold/test_main.c,
which plays the game's requests, the menu and the RUMBLE row against a
clock it sets by hand and checks what the motors are told. SDL itself, and
how a pad honours a duration, are not exercised. Requires GCC on PATH.
"""
import pathlib
import subprocess
import sys
import tempfile

root = pathlib.Path(__file__).resolve().parents[2]
src_text = (root / "src/input/xinput_device.c").read_text(encoding="utf-8")
start = "typedef struct {\n    uint16_t want_lo, want_hi;"
block = src_text[src_text.index(start):src_text.index("/* ---- end of rumble_due ---- */")]

with tempfile.TemporaryDirectory(prefix="rumble_hold-") as directory:
    src = pathlib.Path(directory) / "rumble_cut.c"
    src.write_text("#include <stdint.h>\n#include <stdio.h>\n" + block
                   + (root / "tests/rumble_hold/test_main.c").read_text(encoding="utf-8"),
                   encoding="utf-8")
    exe = str(pathlib.Path(directory) / "test")
    subprocess.run(["gcc", "-std=c11", "-O2", "-Wall", "-Wno-unused-function",
                    str(src), "-o", exe], check=True)
    sys.exit(subprocess.run([exe], timeout=30).returncode)
