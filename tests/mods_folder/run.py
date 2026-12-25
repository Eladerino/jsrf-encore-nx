"""Compile the actual path, mods and file layers, and drive the mods folder.

Takes src/kernel/kernel_path.c, kernel_mods.c and kernel_file.c as they are;
only logging, the symbolic-link table and the now-playing banner are stubbed
(test_main.c). The game, save and mods folders are fresh temporary ones.
Requires GCC on PATH. POSIX hosts only: the Windows build has no mods folder.
"""
import pathlib
import subprocess
import sys
import tempfile

if sys.platform == "win32":
    print("mods folder: POSIX only, skipped on Windows")
    sys.exit(0)

root = pathlib.Path(__file__).resolve().parents[2]
with tempfile.TemporaryDirectory(prefix="mods-folder-") as directory:
    work = pathlib.Path(directory)
    exe = str(work / "test.exe")
    command = ["gcc", "-std=gnu11", "-Wall", "-Isrc", "-Isrc/platform",
               "tests/mods_folder/test_main.c",
               "src/kernel/kernel_path.c", "src/kernel/kernel_mods.c",
               "src/kernel/kernel_file.c", "src/platform/win32_compat.c",
               "src/platform/encore_env.c",
               "-o", exe, "-lm", "-lpthread"]
    subprocess.run(command, cwd=root, check=True)
    (work / "tree").mkdir()
    subprocess.run([exe, str(work / "tree")], check=True, timeout=30)
