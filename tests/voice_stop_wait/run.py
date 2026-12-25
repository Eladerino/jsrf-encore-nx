"""Compile the DirectSound stop-pending wait (port/voice_stop_wait.h)
and drive it without the game.

deliver: a fake APU whose stop-pending bit clears only when its
interrupt handler runs, and a fake timer thread that never gets the
lock -- the yield only advances the clock. The wait takes the
interrupt itself and finishes well under 5 ms. That is the Garage
stall's shape (Handoffs row 988, G1): on the shipped code the same
wait lasted 22 seconds.

kick: no interrupt to take -- the one-shot frame kick (G2) fires
once at 2 ms. warn: the 500 ms warning is measured on the clock,
not the poll count, and fires once. ratelimit: a handler that keeps
declining is attempted at most once a millisecond.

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
    "deliver": ["deliver: finished under 5 ms with the timer thread locked out"],
    "kick": ["kick: one kick at 2 ms, no warning"],
    "warn": ["warn: one warning at 500 ms of clock, not of poll count"],
    "ratelimit": ["ratelimit: at most one delivery attempt a millisecond"],
}

with tempfile.TemporaryDirectory(prefix="voice_stop_wait-") as directory:
    exe = str(pathlib.Path(directory) / "test.exe")
    subprocess.run(cc + ["-std=c11", "-Wall", "-Wextra", "-Iport",
                         "tests/voice_stop_wait/test_main.c", "-o", exe],
                   cwd=root, check=True)
    for name, logs in cases.items():
        run = subprocess.run([exe, name], capture_output=True, text=True, timeout=10)
        if run.returncode != 0:
            raise SystemExit(f"{name}: exit {run.returncode}\n{run.stdout}{run.stderr}")
        for line in logs:
            if line not in run.stdout:
                raise SystemExit(f"{name}: no '{line}' in the output:\n{run.stdout}")

print("voice_stop_wait: all cases passed")
