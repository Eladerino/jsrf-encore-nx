#!/usr/bin/env python3
"""Compile port/hud_talk.h and run its rules: the words out of the game's
marked text, what is left to the game, who joined, and the caller's picture
out of a pushbuffer and a texture (made up here; nothing of the game's)."""
import os
import pathlib
import shlex
import subprocess
import tempfile

root = pathlib.Path(__file__).resolve().parents[2]
cc = shlex.split(os.environ.get("CC", "gcc"))
with tempfile.TemporaryDirectory(prefix="hud_talk-") as d:
    exe = str(pathlib.Path(d) / "test.exe")
    subprocess.run(cc + ["-std=gnu11", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined", "-Iport",
                         "tests/hud_talk/test_main.c", "-o", exe], cwd=root, check=True)
    run = subprocess.run([exe], capture_output=True, text=True, timeout=60)
    print((run.stdout + run.stderr).strip())
    if run.returncode or "all hold" not in run.stdout:
        raise SystemExit("hud_talk: FAIL")
