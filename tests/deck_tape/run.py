"""Compile the Deck HUD's tape label ticker (src/nv2a_dk/dk_hudkit.c) and
drive it without the game: a short name shown as it is, a long one held
on its start then moved a letter at a time and wrapped, never wider than
the label, and a full deck drawn with a track and with SIDE B.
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

with tempfile.TemporaryDirectory() as tmp:
    exe = pathlib.Path(tmp) / "deck_tape"
    subprocess.run(cc + ["-std=gnu11", "-O1", "-Wall", "-Werror",
                         "-I" + str(root / "src" / "nv2a_dk"),
                         str(root / "tests" / "deck_tape" / "test_main.c"),
                         "-lm", "-o", str(exe)], check=True)
    out = subprocess.run([str(exe)], check=True, capture_output=True, text=True).stdout
    print(out, end="")
    if "deck_tape: ok" not in out:
        raise SystemExit("deck_tape: did not finish")
