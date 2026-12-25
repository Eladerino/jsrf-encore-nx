"""Delete a save through the real kernel bridge and see what else goes.

Builds src/kernel's file, path, link and bridge code as they are, with
tests/save_delete_scope/test_main.c standing in for the title, then runs each
case on a fresh temporary tree of dummy files laid out like a real install:
the game folder (which is also the working folder), the save folder beside it,
and Encore's own files above both. The tree is compared before and after, so a
case passes only when exactly the named files went and nothing else changed.

POSIX only: xbox_memory_layout.c, which holds the guest registers, does not
build with MinGW. Requires GCC on PATH. To run the cases against another
checkout's kernel:
    python tests/save_delete_scope/run.py --kernel ../other-checkout
"""
import hashlib
import os
import pathlib
import subprocess
import sys
import tempfile

if os.name == "nt":
    print("save_delete_scope: skipped, POSIX only")
    sys.exit(0)

here = pathlib.Path(__file__).resolve()
root = here.parents[2]
if len(sys.argv) == 3 and sys.argv[1] == "--kernel":
    root = pathlib.Path(sys.argv[2]).resolve()

OK, DENIED = "00000000", "C0000022"
NO_NAME, NO_PATH = "C0000034", "C000003A"
TITLE = "game/UDATA/5345000a"
U = ["-l", r"\??\U:", r"\Device\Harddisk0\Partition1\UDATA\5345000a"]
Z = ["-l", r"\??\Z:", r"\Device\Harddisk0\Partition5"]

FILES = [
    "options.txt", "graffiti_ledger.txt",
    "game/default.xbe", "game/notes.txt", "game/Media/Mark/a.bin",
    f"{TITLE}/TitleMeta.xbx",
    f"{TITLE}/AAAA/save.dat", f"{TITLE}/AAAA/SaveMeta.xbx",
    f"{TITLE}/TARGET/save.dat", f"{TITLE}/TARGET/SaveMeta.xbx",
    f"{TITLE}/TARGET/extra/more.dat",
    "game/TDATA/5345000a/title.dat",
    "save/UserData/BBBB/save.dat",
    "save/UserData/TARGET/save.dat", "save/UserData/TARGET/SaveMeta.xbx",
    "save/Cache/Media/Cache/a.tbl",
    "elsewhere/keep.txt",
]
TARGET = {f"{TITLE}/TARGET", f"{TITLE}/TARGET/save.dat", f"{TITLE}/TARGET/SaveMeta.xbx",
          f"{TITLE}/TARGET/extra", f"{TITLE}/TARGET/extra/more.dat"}
TARGET_B = {"save/UserData/TARGET", "save/UserData/TARGET/save.dat",
            "save/UserData/TARGET/SaveMeta.xbx"}
CLASH = ["game/save.dat", "game/SaveMeta.xbx", "game/more.dat"]


def snapshot(tree):
    seen = {}
    for folder, dirs, files in os.walk(tree):
        for name in dirs + files:
            path = pathlib.Path(folder, name)
            rel = path.relative_to(tree).as_posix()
            if path.is_symlink():
                seen[rel] = "link " + os.readlink(path)
            elif path.is_dir():
                seen[rel] = "folder"
            elif not rel.startswith("save/Partition"):    # rewritten at every start
                seen[rel] = hashlib.sha256(path.read_bytes()).hexdigest()
    return seen


failed = []


def case(title, args, gone=(), status=OK, made=(), extra=(), links=(), out=None, log=(), before=None):
    with tempfile.TemporaryDirectory(prefix="save-delete-") as directory:
        tree = pathlib.Path(directory).resolve() / "files"
        for rel in [*FILES, *extra]:
            (tree / rel).parent.mkdir(parents=True, exist_ok=True)
            (tree / rel).write_text("dummy " + rel)
        for sub in ("TitleData", "SystemData"):
            (tree / "save" / sub).mkdir(parents=True, exist_ok=True)
        if before:
            before(tree)
        for link, to in links:
            (tree / link).symlink_to(tree / to)
        was = snapshot(tree)
        run = subprocess.run([exe, str(tree / "game"), str(tree / "save"), *args],
                             capture_output=True, text=True, errors="replace", timeout=60)
        now = snapshot(tree)
        wrong = []
        lines = run.stdout.split("\n")
        if run.returncode:
            wrong.append(f"exit {run.returncode}: {run.stderr[-300:]}")
        elif f"status {status}" not in lines:
            wrong.append(f"answered {lines[-2]}, wanted status {status}")
        lost = set(was) - set(now)
        for rel in sorted(lost - set(gone)):
            wrong.append(f"LOST {rel}")
        for rel in sorted(set(gone) - lost):
            wrong.append(f"still there: {rel}")
        for rel in sorted(set(now) - set(was) - set(made)):
            wrong.append(f"appeared: {rel}")
        for rel in sorted(set(made) - set(now)):
            wrong.append(f"not made: {rel}")
        for rel in sorted(set(was) & set(now)):
            if was[rel] != now[rel]:
                wrong.append(f"changed: {rel}")
        if out is not None and sorted(lines[:-2]) != sorted(out):
            wrong.append(f"listed {sorted(lines[:-2])}")
        for text in log:
            if text.replace("@", str(tree)) not in run.stderr:
                wrong.append(f"not in the log: {text}")
    print(("PASS " if not wrong else "FAIL ") + title)
    for line in wrong:
        print("     " + line)
    if wrong:
        failed.append(title)


def move_udata(tree):
    (tree / "game/UDATA").rename(tree / "card")


with tempfile.TemporaryDirectory(prefix="save-delete-build-") as build:
    exe = str(pathlib.Path(build) / "test")
    kernel = [f"src/kernel/kernel_{n}.c" for n in
              ("bridge", "crypto", "file", "hal", "io", "memory", "mods", "ob", "path",
               "pool", "rtl", "sync", "thread", "xbox")]
    # The GPU and video calls the bridge also makes are left unresolved: no
    # file call reaches them. -w: those files print DWORD with %lu throughout.
    subprocess.run(["gcc", "-std=gnu11", "-O1", "-w", "-no-pie", "-Isrc", "-Isrc/platform",
                    str(here.parent / "test_main.c"), *kernel,
                    "src/kernel/xbox_memory_layout.c", "src/kernel/recomp_guest_regs.c",
                    "src/platform/win32_compat.c", "src/platform/encore_env.c", "-o", exe,
                    "-Wl,--unresolved-symbols=ignore-all", "-lm", "-lpthread"],
                   cwd=root, check=True)

    # The title's recursive delete of one save, where saves live today and
    # where the static U: rule would put them. "on" keeps going past a name
    # that will not open, so the result does not depend on listing order.
    for how in ("stop", "on"):
        case(f"delete a save, saves in the game folder ({how})",
             [*U, "tree", "\\??\\U:\\TARGET\\", how], TARGET,
             log=[f"delete @/{TITLE}/TARGET/save.dat", f"delete @/{TITLE}/TARGET\n"])
        case(f"delete a save, saves in the save folder ({how})",
             ["tree", "U:\\TARGET\\", how], TARGET_B)
        case(f"the working folder has files of the same names ({how})",
             [*U, "tree", "\\??\\U:\\TARGET\\", how], TARGET, extra=CLASH)
    inside = [(f"{TITLE}/TARGET/out", "game/Media"), (f"{TITLE}/TARGET/exe", "game/default.xbe")]
    case("links inside the save go, what they point at stays",
         [*U, "tree", "\\??\\U:\\TARGET\\", "on"], TARGET | {l for l, _ in inside}, links=inside,
         log=["REFUSED: outside the save folders"])
    case("the save tree itself moved behind a link",
         [*U, "tree", "\\??\\U:\\TARGET\\", "on"],
         {t.replace("game/UDATA", "card") for t in TARGET},
         links=[("game/UDATA", "card")], before=move_udata)

    # Single deletes, by path and through a handle.
    case("game file by path", ["delete-path", "none", r"D:\default.xbe"], status=DENIED,
         log=["delete @/game/default.xbe REFUSED"])
    case("game file through a handle", ["delete-file", "dos", r"D:\default.xbe"], status=DENIED,
         log=["delete @/game/default.xbe REFUSED"])
    case("game file reached from a save path",
         [*U, "delete-path", "none", r"\??\U:\..\..\default.xbe"], status=DENIED)
    case("a save tree's own top folder",
         ["delete-folder", "none", r"\Device\Harddisk0\Partition1\UDATA"], status=DENIED)
    case("one file of a save", [*U, "delete-file", "dos", r"U:\AAAA\save.dat"],
         {f"{TITLE}/AAAA/save.dat"})
    case("one file of a save, by path", [*U, "delete-path", "dos", r"U:\AAAA\save.dat"],
         {f"{TITLE}/AAAA/save.dat"})
    case("one file of a save, relative", [*U, "delete-path", "U:\\AAAA\\", "save.dat"],
         {f"{TITLE}/AAAA/save.dat"})
    case("a cache file", [*Z, "delete-file", "dos", r"Z:\Media\Cache\a.tbl"],
         {"save/Cache/Media/Cache/a.tbl"})
    case("a title data file",
         ["delete-file", "none", r"\Device\Harddisk0\Partition1\TDATA\5345000a\title.dat"],
         {"game/TDATA/5345000a/title.dat"})
    case("a file that is not there", [*U, "delete-path", "dos", r"U:\AAAA\none.dat"], status=NO_NAME)

    # Names relative to an open folder, and names relative to nothing.
    case("open relative", [*U, "open", "U:\\AAAA\\", "save.dat"])
    case("open relative, deeper, other case", [*U, "open", "U:\\TARGET\\", r"EXTRA\More.dat"])
    case("create relative", [*U, "create", "U:\\AAAA\\", "new.dat"], made={f"{TITLE}/AAAA/new.dat"})
    case("attributes relative", [*U, "attributes", "U:\\AAAA\\", "save.dat"])
    case("a drive path with a folder handle beside it", [*U, "open", "U:\\AAAA\\", r"D:\default.xbe"])
    for name in (".", "..", r"..\..\..\default.xbe"):
        case(f"relative {name}", [*U, "open", "U:\\AAAA\\", name], status=NO_PATH)
    for where in ("none", "dos", "stale"):
        case(f"bare name, root {where}", ["open", where, "default.xbe"], status=NO_PATH,
             log=["default.xbe: names no drive"])
        case(f"create by bare name, root {where}", ["create", where, "new.dat"], status=NO_PATH)
    case("a drive nothing maps", ["create", "dos", r"Q:\new.dat"], status=NO_PATH)

    # Listings.
    case("a folder lists its own names only", [*U, "list", "U:\\TARGET\\"],
         out=["SaveMeta.xbx", "extra", "save.dat"])
    case("an empty folder lists nothing", ["list", "T:\\"], out=[])

print(f"save_delete_scope: {len(failed)} failed" if failed else "save_delete_scope: ok")
sys.exit(1 if failed else 0)
