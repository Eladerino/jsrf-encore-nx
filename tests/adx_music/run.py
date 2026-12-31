"""The music library's real lock under a model of the library, on real threads.

port/adx_lock.c is built as it is, with the guest lock and the dispatcher's
lock lines cut from kernel_bridge.c (tests/adx_turn/cuts.py). The generated
functions it wraps are stand-ins written from ReJet's description of the
library: a lock that only counts, a turn that takes sound out of a stream's
buffer, a stop that empties the buffer before it takes any lock, a start that
waits for a read the turn has to finish, and the place the library goes when a
buffer doesn't add up. The game's code itself is not here, so this shows that
the wiring does what it says, not that the real library is as described.

  old      JSRF_ADX_LOCK=0 and nothing else, so neither lock nor turn rule, as before: the buffer must be found
           inconsistent, or the model shows nothing (not judged on one core,
           where the threads hardly ever meet)
  rules    its own lock and the turn rule, what the Switch gets for now:
           the count is printed, not judged
  real     the real lock: never inconsistent, and nothing deadlocks
  alone    the real lock without the turn rule: the same
  stress1  JSRF_ADX_STRESS=1: the same, with restarts
  stress2  JSRF_ADX_STRESS=2: inconsistent again, or stress1 proves nothing
  stress3  JSRF_ADX_STRESS=3: the music thread stops; the game goes on

All of it twice: with the library's buffer lock as functions, and with it
copied into its callers, which is how the release builds' generated code is.
POSIX only; requires GCC on PATH.
"""
import os
import pathlib
import re
import shutil
import subprocess
import sys
import tempfile

if os.name == "nt":
    print("adx_music: skipped, POSIX only")
    sys.exit(0)

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[1] / "adx_turn"))
import cuts  # noqa: E402

#        name       JSRF_ADX_LOCK  RECOMP_ADX_TURN_KEEP  JSRF_ADX_STRESS  inconsistent?
cases = (("old",     "0", None, None, True),
         ("rules",   "0", "1", None, None),
         ("real",    "1", "1", None, False),
         ("alone",   "1", "0", None, False),
         ("stress1", "1", "1", "1", False),
         ("stress2", "1", "1", "2", True),
         ("stress3", "1", "1", "3", False))

try:
    cores = len(os.sched_getaffinity(0))
except AttributeError:
    cores = os.cpu_count() or 1
if cores < 2:
    cases = tuple(c[:4] + (None,) if c[0] == "old" else c for c in cases)

failed = 0
with tempfile.TemporaryDirectory(prefix="adx_music-") as directory:
    gen = pathlib.Path(directory) / "recomp/gen"
    gen.mkdir(parents=True)
    for header in (cuts.root / "templates/runtime").glob("*.h"):
        shutil.copy(header, gen)
    for inlined in ((), ("-DJSRF_ADX_BUFFER_INLINED=1",)):
        print("adx_music: the buffer lock", "copied into its callers" if inlined else "as functions")
        exe = cuts.build(directory, cuts.root / "tests/adx_music/test_main.c",
                         cuts.root / "port/adx_lock.c",
                         defines=("-DJSRF_ADX_LOCK=1", "-DADX_WAIT_MS=60",
                                  "-DADX_STRESS_STOP_US=300000", *inlined))
        for name, lock, keep, stress, inconsistent in cases:
            env = {k: v for k, v in os.environ.items() if not k.startswith(("RECOMP_", "JSRF_"))}
            env.update(JSRF_ADX_LOCK=lock, RECOMP_LOCK_IDLE="1")
            if keep:
                env["RECOMP_ADX_TURN_KEEP"] = keep
            if stress:
                env["JSRF_ADX_STRESS"] = stress
            run = subprocess.run([exe, name], capture_output=True, text=True, timeout=120, env=env)
            print(run.stdout, end="")
            n = [int(x) for x in re.findall(r"buffer inconsistent.*?, (\d+) time\(s\)", run.stderr)]
            n = max(n, default=0)
            if name == "real" and "took" not in run.stderr:
                print("  FAIL a slow file call inside the lock was not logged")
                failed = 1
            ok = run.returncode == 0 and (inconsistent is None or bool(n) == inconsistent)
            print(f"  {'ok  ' if ok else 'FAIL'} {name}: buffer found inconsistent "
                  + (f"at least {n} time(s)" if n else "never"))
            if not ok:
                failed = 1
                print(run.stderr[-6000:])
print("adx_music:", "FAILED" if failed else "all passed")
sys.exit(failed)
