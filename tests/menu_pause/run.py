"""Compile D1's pure decisions (port/menu_pause.h) and drive them
without the game.

hold: the hold needs the menu open and the row on; a build with no
menu (-1) never holds. guest: a fake guest loop that presents while
the flag toggles -- while held its frame counter does not move, the
host's redraw counter does, and no vblank is delivered. clock (in
guest): after release the grid is re-anchored, so the first delivery
lands within one period and the guest clock steps once, never in a
burst. late: the shipped advance rule the release reuses.
freeze: row 991's APU freeze as reworked, as a fake pipeline -- a
moving wave gated by menu_pause_apu_freeze, the D5 stage fed by
audio_gain_target's held input: no freeze until the fade lands, no
click at the edge, the retire pass while frozen, resume on
release.
Requires GCC on PATH. CC, when set, is the compiler instead of gcc.
"""
import os
import pathlib
import shlex
import subprocess
import tempfile

root = pathlib.Path(__file__).resolve().parents[2]
cc = shlex.split(os.environ.get("CC", "gcc"))

cases = {
    "hold": ["hold: menu open and row on only, no-menu never holds"],
    "guest": ["guest: held guest presents nothing, host redraws, no vblank while held",
              "clock: first delivery after release within one period, single step"],
    "late": ["late: catch up under four periods, re-anchor beyond"],
    "freeze": ["freeze: no freeze until the fade lands, no click at the edge, stops retire, resume on release"],
}

with tempfile.TemporaryDirectory(prefix="menu_pause-") as directory:
    exe = str(pathlib.Path(directory) / "test.exe")
    subprocess.run(cc + ["-std=c11", "-Wall", "-Wextra", "-Iport",
                         "tests/menu_pause/test_main.c", "-o", exe],
                   cwd=root, check=True)
    for name, logs in cases.items():
        run = subprocess.run([exe, name], capture_output=True, text=True, timeout=10)
        if run.returncode != 0:
            raise SystemExit(f"{name}: exit {run.returncode}\n{run.stdout}{run.stderr}")
        for line in logs:
            if line not in run.stdout:
                raise SystemExit(f"{name}: no '{line}' in the output:\n{run.stdout}")
        print(run.stdout.strip())
print("menu_pause: all", len(cases), "cases pass")
