"""Compile the pure ADD GRAFFITI header and run its checks.

port/graffiti_import.h is self-contained (the container, the save
layout, the DXT3 decoder, the SHA-256 and the ledger), so the test
builds test_main.c alone against it. All fixtures are synthetic.
Requires GCC on PATH. POSIX hosts only.
"""
import os
import pathlib
import subprocess
import sys
import tempfile

if sys.platform == "win32":
    print("graffiti import: POSIX only, skipped on Windows")
    sys.exit(0)

root = pathlib.Path(__file__).resolve().parents[2]
with tempfile.TemporaryDirectory(prefix="graffiti-import-") as directory:
    work = pathlib.Path(directory)
    exe = str(work / "test.exe")
    command = ["gcc", "-std=gnu11", "-Wall", "-Wextra", "-Iport",
               "tests/graffiti_import/test_main.c",
               "-o", exe]
    subprocess.run(command, cwd=root, check=True)
    tree = work / "tree"
    tree.mkdir()
    env = dict(os.environ, GRFI_TEST_ROOT=str(tree))
    subprocess.run([exe], check=True, timeout=30, env=env)

    # The guest-buffer contract (the 0.2.19 allocator fix) against
    # the header's own acquire/release logic, mock allocator.
    exe2 = str(work / "test_alloc.exe")
    command2 = ["gcc", "-std=gnu11", "-Wall", "-Wextra", "-Iport",
                "tests/graffiti_import/test_alloc.c",
                "-o", exe2]
    subprocess.run(command2, cwd=root, check=True)
    subprocess.run([exe2], check=True, timeout=30, env=env)
