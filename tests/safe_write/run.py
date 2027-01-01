"""Compile D6's safe-write helper (port/safe_write.h) and drive it
without the game.

steps: the writer is killed (a child process whose fault hook
_exit()s) at each step of safe_write_bytes -- after the temp
write, after the flush, after the .bak rotation, after the rename
-- and the reader (safe_fopen_read_text, the text stores' reader)
must always find a whole old or whole new file, never a torn one.
bak: a deleted path with a .bak present loads the .bak; a present
file with no final newline is read as itself (row 900 (a)).
restore: safe_restore_missing copies a missing store back from
its .bak at boot and keeps the .bak.
kernel: the save-name rule -- save guest paths map to a temp name
in the same folder, a never-closed write leaves the old save
intact, and the close rename lands the whole new save.
Requires GCC on PATH. POSIX hosts only.
"""
import os
import pathlib
import shlex
import subprocess
import sys
import tempfile

if sys.platform == "win32":
    print("safe_write: POSIX only, skipped on Windows")
    sys.exit(0)

root = pathlib.Path(__file__).resolve().parents[2]
cc = shlex.split(os.environ.get("CC", "gcc"))

cases = {
    "steps": ["steps: clean write lands NEW whole, .bak keeps OLD",
              "steps: killed at step 1, reader finds whole OLD",
              "steps: killed at step 2, reader finds whole OLD",
              "steps: killed at step 3, reader finds whole OLD",
              "steps: killed at step 4, reader finds whole NEW"],
    "bak": ["bak: path deleted, reader loads .bak and logs it",
            "bak: path without a final newline is read as itself, not torn"],
    "restore": ["restore: missing path copied back from its .bak, .bak kept",
                "restore: present path untouched, no .bak no restore"],
    "kernel": ["kernel: save guest paths recognised, disc/cache paths not",
               "kernel: never-closed write leaves the old save intact",
               "kernel: close renames the temp over the save, whole NEW"],
    "aside": ["aside: an unreadable store is kept aside whole, and the change saved"],
    "append": ["append: key appended after a newline-less last line lands on its own line",
               "append: newline-terminated store gains no blank line",
               "append: empty store takes the appended line as it is",
               "append: present-but-unreadable store reported, missing store not"],
}

with tempfile.TemporaryDirectory(prefix="safe_write-") as directory:
    work = pathlib.Path(directory)
    exe = str(work / "test.exe")
    subprocess.run(cc + ["-std=gnu11", "-Wall", "-Wextra", "-Iport",
                         "tests/safe_write/test_main.c", "-o", exe],
                   cwd=root, check=True)
    tree = work / "tree"
    tree.mkdir()
    env = dict(os.environ, SAFE_WRITE_TEST_ROOT=str(tree))
    for name, logs in cases.items():
        run = subprocess.run([exe, name], capture_output=True, text=True,
                             timeout=30, env=env)
        if run.returncode != 0:
            raise SystemExit(f"{name}: exit {run.returncode}\n{run.stdout}{run.stderr}")
        for line in logs:
            if line not in run.stdout:
                raise SystemExit(f"{name}: no '{line}' in the output:\n{run.stdout}")
        print(run.stdout.strip())
print("safe_write: all", len(cases), "cases pass")
