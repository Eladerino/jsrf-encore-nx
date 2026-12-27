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

# The slotless-switch class, pinned as text so it cannot regress
# silently (Dec 26): every switch the menu core can flip must have
# an overlay slot -- a slotless key's flip is dropped after the
# freeze, its row's display freezes at the default and options.txt
# takes the opposite value, which is exactly how RANDOM GRAFFITI
# and KEEP TAGS broke. Pin the whole pair of menu tables, not just
# the two keys that broke.
import re

env_src = (root / "src" / "platform" / "encore_env.c").read_text(encoding="utf-8")
slots = set(re.findall(r'\{\s*"([A-Z0-9_]+)",\s*0,\s*0\s*\}', env_src))
menu_src = (root / "src" / "nv2a_dk" / "nv2a_dk_menu.c").read_text(encoding="utf-8")
for table in ("k_sw[SW_COUNT]", "k_dk_sw[DK_SW_COUNT]"):
    body = menu_src[menu_src.index(table):]
    body = body[:body.index("};")]
    for var in re.findall(r'\{\s*"([A-Z0-9_]+)",\s*"', body):
        if var not in slots:
            raise SystemExit("slots: menu switch %s has no overlay slot" % var)

# And the boot leg: both launchers that read options.txt must
# export the friendly names (RANDOM GRAFFITI, ALLOW TAG REMOVAL,
# the debug server) and carry the one-shot reseed for the value
# the broken wiring wrote. Either leg alone leaves a row frozen
# in-session or a stored value unread at the next start. (The
# reseed covered KEEP TAGS too, until the per-spot keep was
# removed on Dec 27; its stored lines are simply no longer read.)
for rel in ("port/android/jsrf_android.c", "port/switch/jsrf_switch.c"):
    src = (root / rel).read_text(encoding="utf-8")
    for name, var in (("grfi_random", "RECOMP_GRFI_RANDOM"),
                      ("grfi_remove", "RECOMP_GRFI_REMOVE"),
                      ("dkserver", "JSRF_DKSERVER")):
        if not re.search(r'\{\s*"%s",\s*"%s",' % (name, var), src):
            raise SystemExit("k_opts: %s does not export %s in %s" % (name, var, rel))
    if "# grfi-reseed:" not in src or "[ENV] grfi_random:" not in src:
        raise SystemExit("reseed: %s lacks the one-shot grfi reseed" % rel)
print("encore_env: every menu switch has a slot; both launchers export "
      "the friendly names and carry the reseed")
