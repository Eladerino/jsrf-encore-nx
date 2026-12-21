"""Compile the SDL audio output (src/apu/apu_sdl.c) as it is and overfill its
ring from one thread while its fake sink drains it from another.

Linux with SDL2's headers (libsdl2-dev); no audio device is opened
(RECOMP_APU_FAKE_SINK). Requires GCC on PATH; CC overrides it. Built with
ThreadSanitizer where GCC has it.
"""
import os
import pathlib
import shlex
import subprocess
import sys
import tempfile

if not sys.platform.startswith("linux"):
    print("audio_ring: skipped, Linux only")
    sys.exit(0)

root = pathlib.Path(__file__).resolve().parents[2]
sdl = subprocess.run(["pkg-config", "--cflags", "sdl2"], capture_output=True, text=True)
if sdl.returncode != 0:
    print("audio_ring: skipped, no SDL2 headers")
    sys.exit(0)
cc = shlex.split(os.environ.get("CC", "gcc"))
with tempfile.TemporaryDirectory(prefix="audio-ring-") as directory:
    exe = str(pathlib.Path(directory) / "test.exe")
    # Only SDL's headers: the fake sink never calls into SDL, and the few SDL
    # calls left in the file are not reached, so they are left unresolved.
    base = cc + ["-std=gnu11", "-g", "-O1", "-Wall", "-Isrc/apu"] + shlex.split(sdl.stdout) + [
        "tests/audio_ring/test_main.c", "src/apu/apu_sdl.c", "-o", exe,
        "-Wl,--unresolved-symbols=ignore-all", "-lpthread"]
    tsan = ["-fsanitize=thread"]
    if "-fsanitize" in " ".join(cc) or subprocess.run(
            base + tsan, cwd=root, capture_output=True).returncode != 0:
        subprocess.run(base, cwd=root, check=True)
    env = dict(os.environ)
    env.setdefault("TSAN_OPTIONS", "halt_on_error=1")
    run = subprocess.run([exe], env=env, capture_output=True, text=True, timeout=60)
    print(run.stdout + run.stderr, end="")
    if run.returncode != 0:
        raise SystemExit(f"audio_ring: exit {run.returncode}")
    print("audio_ring: all cases pass")
