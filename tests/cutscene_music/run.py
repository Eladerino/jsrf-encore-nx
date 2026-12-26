"""Compile the cutscene music watcher (port/cutscene_music.h) and
drive it without the game.

resume: a cutscene that stops the player's track hands it back
when the scene ends into a silence that lasts the grace.
customresume: a custom pick on the carrier is re-fired as a
custom, not as the carrier's own set.
gameresumes: the game asking for a track of its own after the
scene ends the watch, and becomes the pick the next one keeps.
scenemusic: a cutscene's own music is waited out -- it is
neither the game resuming nor the silence.
mission: a mission change hands the music to the game.
nopick: silence before a cutscene stays silence after it.
late: play that does not come back inside the window ends the
watch without a fire.
fading: a channel still finishing its decode is not silence.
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

cases = {
    "resume": ["resume: a cutscene's silence hands the pick back"],
    "customresume": ["customresume: a stopped custom pick is re-fired as a custom"],
    "gameresumes": ["gameresumes: the game's own next track ends the watch"],
    "scenemusic": ["scenemusic: a cutscene's own music is waited out"],
    "mission": ["mission: a mission change hands the music to the game"],
    "nopick": ["nopick: silence before a cutscene stays silence after it"],
    "late": ["late: play that does not come back ends the watch"],
    "fading": ["fading: a channel still finishing is not silence"],
}

with tempfile.TemporaryDirectory(prefix="cutscene_music-") as directory:
    exe = str(pathlib.Path(directory) / "test.exe")
    subprocess.run(cc + ["-std=c11", "-Wall", "-Wextra", "-Iport",
                         "tests/cutscene_music/test_main.c", "-o", exe],
                   cwd=root, check=True)
    for name, logs in cases.items():
        run = subprocess.run([exe, name], capture_output=True, text=True, timeout=10)
        if run.returncode != 0:
            raise SystemExit(f"{name}: exit {run.returncode}\n{run.stdout}{run.stderr}")
        for line in logs:
            if line not in run.stdout:
                raise SystemExit(f"{name}: no '{line}' in the output:\n{run.stdout}")
        print(run.stdout.strip())
# The wiring in the port: the watcher steps after the hand-back in
# the flow step's music block, and a pick fired in the same step
# stands it down, as it does the hand-back.
src = (root / "port" / "recomp_manual.c").read_text(encoding="utf-8")
order = ["music_handback_step(flow, map_state_at, now);",
         "music_cutscene_step(flow, map_state_at, now);"]
at = [src.find(x) for x in order]
if -1 in at or at != sorted(at):
    raise SystemExit(f"wiring: the cutscene watcher does not step after the hand-back: {at}")
glue = src[src.find("static void music_cutscene_step"):]
glue = glue[:glue.find("\n}\n")]
if "if (s_flow_music_fired" not in glue or "CUTSCENE_MUSIC_DROP_PICK_FIRED" not in glue:
    raise SystemExit("wiring: music_cutscene_step does not stand down after a same-step fire")
print("wiring: the watcher steps after the hand-back and stands down after a same-step fire")
print("cutscene_music: all", len(cases), "cases pass")
