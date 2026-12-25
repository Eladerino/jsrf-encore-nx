"""Compile the real path, mods and file layers with the now-playing
watch (port/npw_watch.h) and play the guest's side of a start: the
stream open through xbox_NtCreateFile, then the sound manager's
current id settling. What must hold is in test_main.c.
Requires GCC on PATH. POSIX hosts only.
"""
import pathlib
import subprocess
import sys
import tempfile

if sys.platform == "win32":
    print("carrier names: POSIX only, skipped on Windows")
    sys.exit(0)

root = pathlib.Path(__file__).resolve().parents[2]
with tempfile.TemporaryDirectory(prefix="carrier-names-") as directory:
    work = pathlib.Path(directory)
    exe = str(work / "test.exe")
    command = ["gcc", "-std=gnu11", "-Wall", "-Iport", "-Isrc", "-Isrc/platform",
               "tests/carrier_names/test_main.c",
               "src/kernel/kernel_path.c", "src/kernel/kernel_mods.c",
               "src/kernel/kernel_file.c", "src/platform/win32_compat.c",
               "src/platform/encore_env.c",
               "-o", exe, "-lm", "-lpthread"]
    subprocess.run(command, cwd=root, check=True)
    (work / "tree").mkdir()
    subprocess.run([exe, str(work / "tree")], check=True, timeout=30)
