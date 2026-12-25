"""Compile the actual path, mods and file layers, and drive the
Encore Studio track-titles reader (titles.txt beside the custom
tracks) through xbox_now_playing_notify_custom, one process per
case because the reader loads its table once per session by
design. Only logging, the symbolic-link table and the now-playing
banner are stubbed (test_main.c); the banner stub records what
would have been published.
Requires GCC on PATH. POSIX hosts only: the Windows build has no
mods folder.
"""
import pathlib
import subprocess
import sys
import tempfile

if sys.platform == "win32":
    print("track titles: POSIX only, skipped on Windows")
    sys.exit(0)

root = pathlib.Path(__file__).resolve().parents[2]

cases = [
    "hit", "fold_dup", "miss", "missing", "badversion", "garbage",
    "key_first", "badentry", "longtitle", "bigfile", "cap",
    "orphan", "baseguard", "sidecar_order", "folder_files", "crlf",
]

with tempfile.TemporaryDirectory(prefix="track-titles-") as directory:
    work = pathlib.Path(directory)
    exe = str(work / "test.exe")
    command = ["gcc", "-std=gnu11", "-Wall", "-Isrc", "-Isrc/platform",
               "tests/track_titles/test_main.c",
               "src/kernel/kernel_path.c", "src/kernel/kernel_mods.c",
               "src/kernel/kernel_file.c", "src/platform/win32_compat.c",
               "src/platform/encore_env.c",
               "-o", exe, "-lm", "-lpthread"]
    subprocess.run(command, cwd=root, check=True)
    for case in cases:
        case_dir = work / case
        case_dir.mkdir()
        run = subprocess.run([exe, case, str(case_dir)],
                             capture_output=True, text=True, timeout=30)
        if run.returncode != 0 or f"track_titles {case}: ok" not in run.stdout:
            raise SystemExit(f"{case}: exit {run.returncode}\n{run.stdout}{run.stderr}")
        print(run.stdout.strip())
print("track_titles: all", len(cases), "cases pass")
