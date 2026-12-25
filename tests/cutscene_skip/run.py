"""Compile hold Start to skip a cutscene (port/cutscene_skip.c) and the
prompt's drawing (src/nv2a_dk/dk_hudkit.c, hk_draw_skip) and drive them
without the game, one case to a run.

hold: a skip on the update the hold reaches 36, none before, one per hold.
tap: short holds let go in between never skip. held_before: Start already
down as a cutscene begins never skips it until let go. bits: where each of
the 512 seen bits is, none past them. number: the cutscene's number must be
under 512 and hold still through the hold, one change allowed for a task
that sets it in its first update. scenes: several cutscenes at once, the
oldest giving way, a task after a gap begun afresh. fired: every hold
latched by a skip; a bit this set put back once if the cutscene still runs
180 updates on, never one that was set already or one whose task moved on.
alpha: the prompt fades in, stays three seconds, fades out, comes back while
Start is held, goes when the update stops. session: two cutscenes back to
back, two skips, the second only after Start was let go. draw: the prompt
inside the frame's bottom right at 640x480, 1280x720 and 1920x1080, nothing
at alpha 0, the fade on every vertex, the bar's paint reaching further as
the hold fills and none without a hold or for a tap's prompt.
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

# case: log lines it must print
cases = {
    "hold": ["hold: a skip at 36 updates, one per hold"],
    "tap": ["tap: no skip from 50 half holds"],
    "held_before": ["held_before: let go first"],
    "bits": ["bits: 512, little end first"],
    "number": ["number: still, in range, one change allowed"],
    "scenes": ["scenes: 4 at once, the oldest gives way, a gap starts afresh"],
    "fired": ["fired: latched all, put back once after 180 updates"],
    "alpha": ["alpha: in, three seconds, out; up while held"],
    "session": ["session: skip at update 55 of cutscene 230",
                "session: skip at update 345 of cutscene 231", "session: 2 skips"],
    "draw": ["draw 640x480:", "draw 1280x720:", "draw 1920x1080:", "draw: the bar's paint reaches"],
}

with tempfile.TemporaryDirectory(prefix="cutscene_skip-") as directory:
    exe = str(pathlib.Path(directory) / "test.exe")
    subprocess.run(cc + ["-std=c11", "-Wall", "-Wextra", "-Iport", "-Isrc/nv2a_dk",
                         "port/cutscene_skip.c", "src/nv2a_dk/dk_hudkit.c",
                         "tests/cutscene_skip/test_main.c", "-o", exe, "-lm"],
                   cwd=root, check=True)
    for name, logs in cases.items():
        run = subprocess.run([exe, name], capture_output=True, text=True, timeout=10)
        if run.returncode != 0:
            raise SystemExit(f"{name}: exit {run.returncode}\n{run.stdout}{run.stderr}")
        for line in logs:
            if line not in run.stderr:
                raise SystemExit(f"{name}: no '{line}' in the log:\n{run.stderr}")

print("cutscene_skip: all", len(cases), "cases pass")
