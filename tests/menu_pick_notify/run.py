"""Compile the real path, mods and file layers and drive the seam the
Music page's menu-pick consumer calls to publish a picked song's name.

Only logging, the symbolic-link table and the banner publish are
stubbed (test_main.c). Requires GCC on PATH. POSIX hosts only.
"""
import pathlib
import subprocess
import sys
import tempfile

if sys.platform == "win32":
    print("menu pick notify: POSIX only, skipped on Windows")
    sys.exit(0)

root = pathlib.Path(__file__).resolve().parents[2]
with tempfile.TemporaryDirectory(prefix="menu-pick-notify-") as directory:
    work = pathlib.Path(directory)
    exe = str(work / "test.exe")
    command = ["gcc", "-std=gnu11", "-Wall", "-Isrc", "-Isrc/platform",
               "tests/menu_pick_notify/test_main.c",
               "src/kernel/kernel_path.c", "src/kernel/kernel_mods.c",
               "src/kernel/kernel_file.c", "src/platform/win32_compat.c",
               "src/platform/encore_env.c",
               "-o", exe, "-lm", "-lpthread"]
    subprocess.run(command, cwd=root, check=True)
    (work / "tree").mkdir()
    subprocess.run([exe, str(work / "tree")], check=True, timeout=30)
