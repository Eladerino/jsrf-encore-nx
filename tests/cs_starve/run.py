"""Compile the starved-section yield policy (src/kernel/cs_starve.h)
and drive it without the game.

policy: the bounds on a fake clock -- nothing before 250 ms of hold,
nothing without a waiter, at most one 1 ms yield per 20 ms after
that, so a whole 265 s freeze's worth of raises yields at most
13,250 times.

starve: the freeze's shape with real threads and the policy never
consulted -- the kernel thread cannot get the guest lock to set the
completion the holder waits for, and the waiter stays outside the
section. yield: the same threads with the holder's raises consulting
the policy; the completion lands during a yield, the holder
finishes, the waiter gets in.

Mutation: the yield case is then built again against a copy of the
header whose bound is a day instead of 250 ms, and must starve --
with the bound out of reach the policy never fires and the waiter
is back where the shipped code leaves it.

Requires GCC on PATH. CC, when set, is the compiler instead of gcc.
"""
import os
import pathlib
import shlex
import subprocess
import tempfile

root = pathlib.Path(__file__).resolve().parents[2]
cc = shlex.split(os.environ.get("CC", "gcc"))

cases = {
    "policy": ["policy: a 265 s hold yields at most 13250 times"],
    "starve": ["starve: waiter still outside after 400 ms"],
    "yield": ["yield: waiter completed after the holder yielded"],
}

with tempfile.TemporaryDirectory(prefix="cs_starve-") as directory:
    directory = pathlib.Path(directory)
    exe = str(directory / "test")
    subprocess.run(cc + ["-std=gnu11", "-Wall", "-Wextra", "-Isrc/kernel",
                         "tests/cs_starve/test_main.c", "-o", exe,
                         "-pthread"],
                   cwd=root, check=True)
    for name, logs in cases.items():
        run = subprocess.run([exe, name], capture_output=True, text=True,
                             timeout=30)
        if run.returncode != 0:
            raise SystemExit(f"{name}: exit {run.returncode}\n"
                             f"{run.stdout}{run.stderr}")
        for line in logs:
            if line not in run.stdout:
                raise SystemExit(f"{name}: no '{line}' in the output:\n"
                                 f"{run.stdout}")

    # Mutation: the same test, a header whose bound can never be
    # reached. The yield case must starve.
    mutated = directory / "mutant"
    mutated.mkdir()
    header = (root / "src/kernel/cs_starve.h").read_text()
    header = header.replace("#define CS_STARVE_AFTER_MS   250u",
                            "#define CS_STARVE_AFTER_MS   86400000u")
    assert "86400000u" in header
    (mutated / "cs_starve.h").write_text(header)
    mexe = str(directory / "test_mutant")
    subprocess.run(cc + ["-std=gnu11", "-Wall", "-Wextra",
                         f"-I{mutated}", "-Isrc/kernel",
                         "tests/cs_starve/test_main.c", "-o", mexe,
                         "-pthread"],
                   cwd=root, check=True)
    run = subprocess.run([mexe, "yield"], capture_output=True, text=True,
                         timeout=30)
    if run.returncode == 0 or "waiter completed after the holder yielded" \
            in run.stdout:
        raise SystemExit("mutation: the yield case passed with the bound "
                         "a day away -- the policy is not what saves the "
                         f"waiter:\n{run.stdout}{run.stderr}")
    print("mutation: bound moved out of reach, the waiter starves again")

print("cs_starve: all cases passed")
