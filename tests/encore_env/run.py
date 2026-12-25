"""Compile and drive the environment overlay race test
(tests/encore_env/test_main.c): one writer flipping 10 overlay keys
100,000 times while four readers read them, under ThreadSanitizer
when the host GCC has it (a plain build otherwise, and the output
says which ran). The real widescreen reader
(src/nv2a_dk/nv2a_dk_compat.c) is linked in as well, and the test's
counting getenv proves it reads the overlay and never the real
environment (Review 3).

Requires GCC on PATH. POSIX hosts only.
"""
import pathlib
import subprocess
import sys
import tempfile

if sys.platform == "win32":
    print("encore_env: POSIX only, skipped on Windows")
    sys.exit(0)

root = pathlib.Path(__file__).resolve().parents[2]
with tempfile.TemporaryDirectory(prefix="encore-env-") as directory:
    work = pathlib.Path(directory)
    exe = str(work / "test.exe")
    base = ["gcc", "-std=gnu11", "-Wall", "-Wextra", "-pthread",
            "-Isrc", "-Isrc/nv2a_dk", "tests/encore_env/test_main.c",
            "src/platform/encore_env.c",
            "src/nv2a_dk/nv2a_dk_compat.c", "-o", exe]
    tsan = True
    try:
        subprocess.run(base[:1] + ["-fsanitize=thread"] + base[1:],
                       cwd=root, check=True, capture_output=True)
    except subprocess.CalledProcessError:
        tsan = False
        subprocess.run(base, cwd=root, check=True)
    print("encore_env: built with ThreadSanitizer" if tsan
          else "encore_env: ThreadSanitizer unavailable, plain build")
    subprocess.run([exe], cwd=root, check=True, timeout=120)
