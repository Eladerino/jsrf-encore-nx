"""Compile the custom track's hand-back machine
(port/custom_handback.h) and drive it without the game.

refire: a non-looping custom that plays through re-fires the id
that was current before it.
gamechange: the game making its own change cancels the hand-back.
looping: a looping custom (the carrier sounding, id current,
forever) never triggers it.
supersede: a second pick re-arms the machine; the chained target
is what fires at its end.
stop: the game stopping its music itself is not an end.
stopother: the same with the other channel at its own end, left by an
old fade or a line of speech.
notarget: an end over prior silence resumes nothing.
naturalend: only the fire and the no-target drop read as a natural end.
nevercurrent: a fire that never lands is given up after its
grace window.
mission: a mission change hands the music back to the game.
fading: the old channel's own end, and an end under a sounding
fade, do not fire; the settled end does.
staged: a carrier staged by the fast path waits for promotion,
then its end fires.
stagedother: an end with another id already staged does not fire.
jingleduck: a jingle ducks the custom's channel; if the game's
restore never lands, the machine answers with the gain restore,
and the arm (mission re-based) still fires at the custom's end.
jingleduckhealed: a restore already landing is left alone.
jingletheft: a jingle on the carrier's own channel replaces its
stream; the settled, stranded end fires the hand-back.
jingletheftnotarget: the same over prior silence is the no-target
drop (the draw answers over it, as at a natural end).
jinglegamefires: the game's own fire inside an episode still
stands and drops the arm.
jinglecarriertaken: the game re-firing its own set stream under
a jingle is the carrier-taken drop, judged after the grace.
jinglelost: an episode that never settles is given up at its
timeout, and is not a natural end.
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
    "refire": ["refire: end of the custom re-fires the id before it"],
    "gamechange": ["gamechange: the game's own change cancels the hand-back"],
    "looping": ["looping: a looping custom never triggers the hand-back"],
    "supersede": ["supersede: a second pick supersedes, target kept"],
    "stop": ["stop: the game stopping its music is not an end"],
    "stopother": ["stopother: a stop beside the other channel's end is a stop"],
    "notarget": ["notarget: an end over prior silence resumes nothing"],
    "naturalend": ["naturalend: only the fire and the no-target drop read as a natural end"],
    "nevercurrent": ["nevercurrent: a fire that never lands is given up"],
    "mission": ["mission: a mission change hands the music to the game"],
    "fading": ["fading: only the carrier's own settled end fires"],
    "staged": ["staged: a staged carrier waits for promotion, then fires"],
    "stagedother": ["stagedother: another id staged at the end does not fire"],
    "jingleduck": ["jingleduck: a ducked custom whose restore never lands gets its gain back"],
    "jingleduckhealed": ["jingleduckhealed: a restore already landing is left alone"],
    "jingletheft": ["jingletheft: a stolen carrier's stranded end fires the hand-back"],
    "jingletheftnotarget": ["jingletheftnotarget: a stolen end over prior silence resumes nothing"],
    "jinglegamefires": ["jinglegamefires: the game's own fire inside an episode still stands"],
    "jinglecarriertaken": ["jinglecarriertaken: the game's own set stream under a jingle is its business"],
    "jinglelost": ["jinglelost: an episode that never settles is given up"],
}

with tempfile.TemporaryDirectory(prefix="custom_handback-") as directory:
    exe = str(pathlib.Path(directory) / "test.exe")
    subprocess.run(cc + ["-std=c11", "-Wall", "-Wextra", "-Iport",
                         "tests/custom_handback/test_main.c", "-o", exe],
                   cwd=root, check=True)
    for name, logs in cases.items():
        run = subprocess.run([exe, name], capture_output=True, text=True, timeout=10)
        if run.returncode != 0:
            raise SystemExit(f"{name}: exit {run.returncode}\n{run.stdout}{run.stderr}")
        for line in logs:
            if line not in run.stdout:
                raise SystemExit(f"{name}: no '{line}' in the output:\n{run.stdout}")
        print(run.stdout.strip())
# The same-step guard in the port's wiring (review 4): a pick or an area
# assignment that fires in a flow step makes the hand-back stand down.
src = (root / "port" / "recomp_manual.c").read_text(encoding="utf-8")
order = ["s_flow_music_fired = 0;", "music_track_step(flow, map_state_at, now);",
         "music_district_step(flow, map_state_at, now);",
         "music_handback_step(flow, map_state_at, now);"]
at = [src.find(x) for x in order]
if -1 in at or at != sorted(at):
    raise SystemExit(f"wiring: the flow step's music order is not as expected: {at}")
hb = src[src.find("static void music_handback_step"):]
hb = hb[:hb.find("\n}\n")]
if "if (s_flow_music_fired)" not in hb or "custom_handback_drop" not in hb:
    raise SystemExit("wiring: music_handback_step does not stand down after a same-step fire")
if "f.cur_ch = (int)*(uint32_t *)(m + sm + 0x78u);" not in hb:
    raise SystemExit("wiring: music_handback_step does not read the current channel")
for who in ("[TRACK] PlayBGM", "[DISTRICT] PlayBGM(%u) returned"):
    i = src.find(who)
    if i < 0 or "s_flow_music_fired = 1;" not in src[max(0, i - 200):i]:
        raise SystemExit(f"wiring: the {who} fire does not set s_flow_music_fired")
print("wiring: a same-step pick or assignment makes the hand-back stand down")
print("custom_handback: all", len(cases), "cases pass")
