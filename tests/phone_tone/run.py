"""The Encore phone's own sounds (port/phone_tone.h): each is heard, stays
quiet, ends, and mixes without wrapping. PHONE_TONES, when set, is a folder to
write them into (48 kHz stereo s16, raw).
Requires GCC on PATH. CC, when set, is the compiler instead of gcc.
"""
import os
import pathlib
import shlex
import subprocess
import tempfile

root = pathlib.Path(__file__).resolve().parents[2]
cc = shlex.split(os.environ.get("CC", "gcc"))
with tempfile.TemporaryDirectory(prefix="phone_tone-") as d:
    exe = str(pathlib.Path(d) / "test.exe")
    san = [] if os.name == "nt" else ["-fsanitize=address,undefined", "-fno-sanitize-recover=all"]
    subprocess.run(cc + ["-std=c11", "-O1", "-g", "-Wall", "-Wextra", *san, "-Iport", "-Isrc/nv2a_dk", "tests/phone_tone/test_main.c", "-o", exe, "-lm"], cwd=root, check=True)
    raise SystemExit(subprocess.run([exe, *([os.environ["PHONE_TONES"]] if os.environ.get("PHONE_TONES") else [])], timeout=60).returncode)
