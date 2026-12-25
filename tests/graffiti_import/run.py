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

    # REMOVE IMPORTED TAG (S3): the pure sequence and the verified
    # backup, against synthetic trees only.
    exe_r = str(work / "test_remove.exe")
    command_r = ["gcc", "-std=gnu11", "-Wall", "-Wextra", "-Iport",
                 "tests/graffiti_import/test_remove.c",
                 "-o", exe_r]
    subprocess.run(command_r, cwd=root, check=True)
    subprocess.run([exe_r], check=True, timeout=30)

    # The guest-buffer contract (the 0.2.19 allocator fix) against
    # the header's own acquire/release logic, mock allocator.
    exe2 = str(work / "test_alloc.exe")
    command2 = ["gcc", "-std=gnu11", "-Wall", "-Wextra", "-Iport",
                "tests/graffiti_import/test_alloc.c",
                "-o", exe2]
    subprocess.run(command2, cwd=root, check=True)
    subprocess.run([exe2], check=True, timeout=30, env=env)

    # A failed import takes its own half-made save away and nothing else.
    game = work / "files" / "game"
    save = work / "files" / "save"
    game.mkdir(parents=True)
    save.mkdir()
    exe3 = str(work / "test_partial.exe")
    command3 = ["gcc", "-std=gnu11", "-Isrc", "-Isrc/platform", "-Iport",
                "tests/graffiti_import/test_partial.c",
                "src/kernel/kernel_path.c", "src/kernel/kernel_mods.c",
                "src/kernel/kernel_file.c", "src/platform/win32_compat.c",
               "src/platform/encore_env.c",
                "-o", exe3, "-lm", "-lpthread"]
    subprocess.run(command3, cwd=root, check=True)
    subprocess.run([exe3, str(game), str(save)], check=True, timeout=30,
                   stderr=subprocess.DEVNULL)
