"""A folder listing keeps the name it found (Sheet row 1608).

Links the real src/kernel/kernel_file.c with tests/dir_entry/test_main.c,
which wraps readdir and LeaveCriticalSection: the entry readdir hands out is
the stream's own storage, and here it is taken back the moment the lock is
let go, as another thread's query or close may do. The names the title is
given must still be the folder's. Requires GCC on PATH, on Linux.
"""
import pathlib
import subprocess
import sys
import tempfile

if not sys.platform.startswith("linux"):
    print("dir_entry: SKIP (needs GNU ld)")
    raise SystemExit(0)
root = pathlib.Path(__file__).resolve().parents[2]
with tempfile.TemporaryDirectory(prefix="dir_entry-") as d:
    exe = f"{d}/test"
    subprocess.run(["gcc", "-std=gnu11", "-Wall", "-Isrc", "-Isrc/platform", "tests/dir_entry/test_main.c",
                    "src/kernel/kernel_path.c", "src/kernel/kernel_mods.c", "src/kernel/kernel_file.c",
                    "src/platform/win32_compat.c", "src/platform/encore_env.c", "-o", exe, "-lm", "-lpthread",
                    "-Wl,--wrap=readdir,--wrap=LeaveCriticalSection"], cwd=root, check=True)
    (pathlib.Path(d) / "tree").mkdir()
    subprocess.run([exe, f"{d}/tree"], check=True, timeout=30)
