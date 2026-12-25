"""Compile D10's GET publish unit (port/nv2a_get_publish.h) and drive
it without the game.

old: a model of the ordering the ack thread had -- check, then a
store and a signal in separate steps under no shared lock -- loses a
publish that lands between the check and the wait, and the waiter
sleeps out its full timeout with GET already published. new: the
real unit (copy completes, then the commit stores GET and broadcasts
under the publish lock, the waiter's check and wait under that same
lock) wakes the waiter at once. refused: a commit whose copy did not
complete does not move GET; the completed copy after it does.
forced: the count alone releases nothing, however many refusals;
250 ms of refusals of one target releases GET anyway and it is
logged (row 967 fix 7); the window restarts per target.
Requires GCC on PATH. CC, when set, is the compiler.
"""
import os
import pathlib
import shlex
import subprocess
import tempfile

root = pathlib.Path(__file__).resolve().parents[2]
cc = shlex.split(os.environ.get("CC", "gcc"))

cases = {
    "old": ["old: waiter slept"],
    "new": ["new: waiter woke in"],
    "refused": ["refused: a failed copy leaves GET unmoved"],
    "forced": ["forced: the count alone releases nothing, however many refusals; the window restarts per target; 250 ms of refusals of one target releases GET"],
}

with tempfile.TemporaryDirectory(prefix="nv2a_ack_order-") as directory:
    exe = str(pathlib.Path(directory) / "test.exe")
    subprocess.run(cc + ["-std=c11", "-Wall", "-Wextra", "-Iport",
                         "tests/nv2a_ack_order/test_main.c", "-o", exe, "-pthread"],
                   cwd=root, check=True)
    for name, logs in cases.items():
        run = subprocess.run([exe, name], capture_output=True, text=True, timeout=10)
        if run.returncode != 0:
            raise SystemExit(f"{name}: exit {run.returncode}\n{run.stdout}{run.stderr}")
        for line in logs:
            if line not in run.stdout:
                raise SystemExit(f"{name}: no '{line}' in the output:\n{run.stdout}")
        print(run.stdout.strip())
print("nv2a_ack_order: all", len(cases), "cases pass")
