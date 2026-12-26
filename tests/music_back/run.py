"""The songs heard lately, for the flip phone's Down key (port/music_back.h):
what is listed and what is not, going back through them, custom tracks and DJ
mixes under another song's id, an area's own song before its assigned one,
and when a pick is already playing. Then live.c: the steps themselves, cut
out of port/recomp_manual.c, with a stand-in for the game. Requires GCC on PATH; CC, when set, is
the compiler instead.
"""
import os
import pathlib
import shlex
import subprocess
import tempfile

root = pathlib.Path(__file__).resolve().parents[2]
cc = shlex.split(os.environ.get("CC", "gcc"))
san = [] if os.name == "nt" else ["-fsanitize=address,undefined", "-fno-sanitize-recover=all"]
src = (root / "port/recomp_manual.c").read_text(encoding="utf-8")


def cut(a, b):
    i = src.index(a)
    return src[i:src.index(b, i)]


pieces = {
    "requests": cut("static volatile uint32_t s_menu_track_request;", "/* The ADD GRAFFITI import folder and its ledger")
    + cut("void recomp_custom_track_request(const char *leaf)", "const char *recomp_custom_track_name(void)"),
    "district": cut("#define DISTRICT_MAX", "/* ---- now playing: the banner's state"),
    "steps": cut('#include "music_back.h"', "/* ---- the shuffle reseed"),
    "entry": cut("static void music_district_step(", "static void cheats_restart_step("),
    "order": cut("        s_flow_music_fired = 0;\n", "        /* A confirmed REMOVE CUSTOM TRACK"),
}
with tempfile.TemporaryDirectory(prefix="music_back-") as d:
    for name, text in pieces.items():
        (pathlib.Path(d) / f"{name}.inc").write_text(text, encoding="utf-8")
    for name in ("test_main", "live"):
        exe = str(pathlib.Path(d) / f"{name}.exe")
        warn = ["-w"] if name == "live" else ["-Wall", "-Wextra"]
        subprocess.run(cc + ["-std=gnu11", "-O1", "-g", *warn, *san, "-Iport", f"-I{d}", f"tests/music_back/{name}.c", "-o", exe], cwd=root, check=True)
        run = subprocess.run([exe], capture_output=True, text=True, timeout=30, env=dict(os.environ, JSRF_CUSTOM_TRACKS=d))
        print(run.stdout.strip())
        if run.returncode:
            raise SystemExit(f"{name}: exit {run.returncode}\n{run.stderr[-3000:]}")
