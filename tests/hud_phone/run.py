"""The Deck HUD and the flip phone (src/nv2a_dk/dk_hudkit.c, hk_deck_aside):
with the phone at four places across, in five picture shapes, the area's name
and the mission's line are drawn whole or not at all, the tags and the speed
band step beside it where there is room short of the middle, and the Deck
itself never moves.
Requires GCC on PATH, including MinGW on Windows.
CC, when set, is the compiler instead of gcc.
"""
import os
import pathlib
import shlex
import subprocess
import tempfile

root = pathlib.Path(__file__).resolve().parents[2]
cc = shlex.split(os.environ.get("CC", "gcc"))
with tempfile.TemporaryDirectory(prefix="hud_phone-") as d:
    exe = str(pathlib.Path(d) / "test.exe")
    subprocess.run(cc + ["-std=c11", "-Wall", "-Wextra", "-Isrc/nv2a_dk", "src/nv2a_dk/dk_hudkit.c",
                         "tests/hud_phone/test_main.c", "-o", exe, "-lm"], cwd=root, check=True)
    raise SystemExit(subprocess.run([exe], timeout=60).returncode)
