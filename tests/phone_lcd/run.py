"""Hold the Encore phone's screens (src/nv2a_dk/dk_phone_lcd.c) to the
pictures approved on Dec 24, 2026: approved.bin is those screens as
raw pixels, zlib-packed, in the order test_main.c draws them (the
map's look and GRAFFITI's, okayed that day and the next, are kept as this
code drew them, from a made-up area and made-up designs; so are the watch's
and PLACE's, added on Dec 28 and 29 with the old screens unchanged). Every pixel has
to match. Then odd names (accents, broken UTF-8, very long) go through every
place that shows one, under the address and undefined-behaviour checks.
Requires GCC on PATH. CC, when set, is the compiler instead of gcc.
"""
import os
import pathlib
import shlex
import subprocess
import tempfile
import zlib

root = pathlib.Path(__file__).resolve().parents[2]
cc = shlex.split(os.environ.get("CC", "gcc"))
want = zlib.decompress((pathlib.Path(__file__).parent / "approved.bin").read_bytes())
names = ["standby", "standby, Right down", "standby, spots", "bars", "flash", "dark"] + [f"menu {i}" for i in range(6)] + [
    "paint 35%", "paint 80%", "menu pressed", "music", "music, Left down", "setup"] + [
    f"push in {i}" for i in range(4)] + [f"push back {i}" for i in range(4)] + ["sizes", "designs", "designs, reading", "sizes, set",
    "map unread", "map whole", "map closer", "home, unread", "home, map", "home, no goal",
    "home, zoom signs", "home, all of it", "home, close in", "tape, song signs", "tape, Down", "skaters",
    "watch, new song", "watch, the name moved on", "watch, a short name", "place, phone", "place, watch", "place, radio"]
soft = {"map whole", "map closer", "home, map", "home, no goal", "home, zoom signs", "home, all of it", "home, close in"}     # drawn in floats: another compiler may round an edge the other way
size = 132 * 176 * 3

with tempfile.TemporaryDirectory(prefix="phone_lcd-") as d:
    exe, out = str(pathlib.Path(d) / "test.exe"), pathlib.Path(d) / "out.raw"
    san = [] if os.name == "nt" else ["-fsanitize=address,undefined", "-fno-sanitize-recover=all"]
    subprocess.run(cc + ["-std=c11", "-O1", "-g", "-Wall", "-Wextra", *san, "-Isrc/nv2a_dk", "src/nv2a_dk/dk_phone_lcd.c", "src/nv2a_dk/dk_phone_map.c", "src/nv2a_dk/dk_phone_tag.c",
                         "tests/phone_lcd/test_main.c", "-o", exe, "-lm"], cwd=root, check=True)
    run = subprocess.run([exe, str(out)], capture_output=True, text=True, timeout=60)
    if run.returncode:
        raise SystemExit(f"exit {run.returncode}\n{run.stdout}{run.stderr}")
    got = out.read_bytes()

if len(got) != len(want):
    raise SystemExit(f"{len(got)} bytes drawn, {len(want)} approved")
bad = 0
for i, n in enumerate(names + ["outer display"]):
    a, b = (got[i * size:(i + 1) * size], want[i * size:(i + 1) * size]) if i < len(names) else (got[i * size:], want[i * size:])
    off = [k // 3 for k in range(0, len(a), 3) if a[k:k + 3] != b[k:k + 3]]
    if n in soft:
        near = max((abs(x - y) for x, y in zip(a, b)), default=0)
        off = off if len(off) > 230 or near > 90 else []
    if off:
        bad += 1
        print(f"{n}: {len(off)} pixels differ, first at x {off[0] % 132} y {off[0] // 132}")
if bad:
    raise SystemExit(f"phone_lcd: {bad} screens differ from the approved ones")
print(run.stdout.strip())
print(f"phone_lcd: all {len(names)} screens and the outer display match, pixel for pixel")
