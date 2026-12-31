"""The Encore phone's behaviour (src/nv2a_dk/dk_phone.c): opening, paging,
picking, letting go when the game needs the pad, the look-in for a new song,
and a long run of random buttons under the address checks.
Requires GCC on PATH. CC, when set, is the compiler instead of gcc.
"""
import os
import pathlib
import shlex
import subprocess
import tempfile

root = pathlib.Path(__file__).resolve().parents[2]
cc = shlex.split(os.environ.get("CC", "gcc"))
with tempfile.TemporaryDirectory(prefix="phone_state-") as d:
    exe = str(pathlib.Path(d) / "test.exe")
    san = [] if os.name == "nt" else ["-fsanitize=address,undefined", "-fno-sanitize-recover=all"]
    subprocess.run(cc + ["-std=c11", "-O1", "-g", "-Wall", "-Wextra", *san, "-Isrc/nv2a_dk", "src/nv2a_dk/dk_phone.c",
                         "src/nv2a_dk/dk_phone_lcd.c", "src/nv2a_dk/dk_phone_map.c", "src/nv2a_dk/dk_phone_tag.c", "tests/phone_state/test_main.c", "-o", exe, "-lm"], cwd=root, check=True)
    runs = [subprocess.Popen([exe, shell]) for shell in ("phone", "watch", "radio")]     # a run for each shell, at the same time
    raise SystemExit(max(abs(r.wait(timeout=240)) for r in runs))
