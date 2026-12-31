"""The build's rules for the music library's real lock, on made-up generated code.

Cuts the wrap section out of port/CMakeLists.txt and configures it on its own,
with a folder of stand-in generated files. Checks that the lock's functions
are found and renamed; that a missing one stops the build, except the jump to
itself; that an inlined buffer lock turns both halves of the pair off and the
functions with a copy in them hold the lock instead, while any other inlined
copy stops the build; and that the Switch gets none of it, so
the generated files keep the names its speed profile was recorded under.
Requires CMake on PATH.
"""
import pathlib
import re
import shutil
import subprocess
import sys
import tempfile

if not shutil.which("cmake"):
    print("adx_wraps: skipped, no cmake")
    sys.exit(0)

root = pathlib.Path(__file__).resolve().parents[2]
text = (root / "port/CMakeLists.txt").read_text(encoding="utf-8")
start = "file(GLOB JSRF_GEN_SOURCES CONFIGURE_DEPENDS"
section = text[text.index(start):text.index("# The release builds' generated code carries two tables")]
wraps = re.findall(r"^extern void (sub_[0-9A-F]{8})_gen\(void\);",
                   (root / "port/adx_lock.c").read_text(encoding="utf-8"), re.M)
failures = 0


def check(what, ok):
    global failures
    print("  ok  " if ok else "  FAIL", what)
    failures += not ok


def configure(files, *options):
    """(return code, output, compile definitions, {copied file: text}, sources)"""
    with tempfile.TemporaryDirectory(prefix="adx_wraps-") as directory:
        port = pathlib.Path(directory) / "port"
        gen = port / "recomp/gen"
        gen.mkdir(parents=True)
        (port / "recomp/gen_wrapped").mkdir()
        for name in ("recomp_manual.c", "adx_lock.c"):
            shutil.copy(root / "port" / name, port)
        for name, body in files.items():
            (gen / name).write_text(body, encoding="utf-8")
        (port / "CMakeLists.txt").write_text(
            "cmake_minimum_required(VERSION 3.16)\nproject(t LANGUAGES NONE)\n"
            'set(JSRF_GEN_DIR "${CMAKE_CURRENT_SOURCE_DIR}/recomp/gen")\n' + section
            + 'get_source_file_property(_d "${CMAKE_CURRENT_SOURCE_DIR}/adx_lock.c" COMPILE_DEFINITIONS)\n'
              'message(STATUS "DEFS=${_d}")\nmessage(STATUS "SOURCES=${JSRF_GEN_SOURCES}")\n',
            encoding="utf-8")
        run = subprocess.run(["cmake", "-S", str(port), "-B", directory + "/b", *options],
                             capture_output=True, text=True)
        out = run.stdout + run.stderr
        copies = {p.name: p.read_text(encoding="utf-8")
                  for p in [*(port / "recomp/gen_wrapped").iterdir(),
                            *pathlib.Path(directory + "/b").glob("adx_*.c")]}
        defs = re.search(r"DEFS=(.*)", out)
        sources = re.search(r"SOURCES=(.*)", out)
        return run.returncode, " ".join(out.split()), defs and defs.group(1), copies, \
            sources and sources.group(1)


def body(names, extra=""):
    return '#include "recomp_types.h"\n' + "".join(
        f"\nvoid {n}(void)\n{{\n    esp += 4;\n}}\n" for n in names) + extra


half = len(wraps) // 2
whole = {"recomp_0001.c": body(wraps[:half]), "recomp_0004.c": body(wraps[half:]),
         "recomp_0005.c": body(["sub_00011220"], "/* sub_00011220 calls sub_0013B0A0(); */\n")}
print(f"adx_wraps: {len(wraps)} functions wrapped in port/adx_lock.c")
check("the thirteen the lock is made of, pause being recomp_manual.c's", sorted(wraps) == sorted(
    "sub_00" + a for a in ("13B0A0 13B0E0 1437B0 13C460 13C480 1434D0 1434F0 13F900 141F10 "
                           "13A6B0 13AB80 13AC80 13AEB0").split()))

rc, out, defs, copies, sources = configure(whole)
check("all there: configures, with the lock built in", rc == 0 and defs == "JSRF_ADX_LOCK=1")
joined = "".join(copies.values())
check("each body is renamed once", all(joined.count(f"\nvoid {w}_gen(void)\n") == 1 for w in wraps)
      and not any(f"\nvoid {w}(void)\n" in joined for w in wraps))
check("only the files that hold one are copied",
      sorted(copies) == ["recomp_0001_wrapped.c", "recomp_0004_wrapped.c"]
      and "gen/recomp_0005.c" in sources and "gen/recomp_0001.c" not in sources)

rc, out, defs, copies, sources = configure(
    {"recomp_0001.c": body(w + "_gen" for w in wraps)})
check("code generated with the names already changed is left as it is", rc == 0 and not copies)

for gone in ("sub_0013B0E0", "sub_001434F0", "sub_00141F10"):
    files = {"recomp_0001.c": body(w for w in wraps if w != gone)}
    rc, out, defs, copies, sources = configure(files)
    check(f"without {gone} the build stops and names it", rc != 0 and f"has no {gone}" in out)

rc, out, defs, copies, sources = configure(
    {"recomp_0001.c": body(w for w in wraps if w != "sub_0013F900")})
check("without the jump to itself it goes on, and says so",
      rc == 0 and "JSRF_ADX_NO_ERROR_STOP=1" in defs and "no sub_0013F900" in out)

D0 = "{ /* sub_001434D0 inlined */ RECOMP_PREEMPT(); MEM32(0x261784u) = eax; }"
F0 = "{ /* sub_001434F0 inlined */ RECOMP_PREEMPT(); a[0] = 1; b = c[eax]; }"


def with_copies(name, *copies):
    lines = "".join(f"    {c}\n" for c in copies)
    return f"\nvoid {name}(void)\n{{\n    esp += 4;\n{lines}}}\n"


buffers = (body(["sub_00143500"]) + with_copies("sub_00143510", D0, F0, D0)
           + with_copies("sub_00143560", D0) + with_copies("sub_001435A0", F0)
           + body(["sub_00143600"]))
files = dict(whole, **{"recomp_0006.c": buffers})
rc, out, defs, copies, sources = configure(files)
made = copies.get("adx_buffer_wraps.c", "")
check("an inlined buffer lock turns the pair off", rc == 0 and "JSRF_ADX_BUFFER_INLINED=3" in defs
      and "BUFFER_LEFT" not in defs)
check("and just the functions with a copy in them are wrapped, once each",
      sorted(re.findall(r"^void (sub_\w+)\(void\)$", made, re.M))
      == ["sub_00143510", "sub_00143560", "sub_001435A0"]
      and all(f"\nvoid {n}_gen(void)\n" in copies["recomp_0006_wrapped.c"]
              for n in ("sub_00143510", "sub_00143560", "sub_001435A0"))
      and "\nvoid sub_00143500(void)\n" in copies["recomp_0006_wrapped.c"])
if shutil.which("gcc"):
    run = subprocess.run(["gcc", "-Wall", "-Wextra", "-Werror", "-fsyntax-only", "-xc", "-"],
                         input=made, text=True, capture_output=True)
    check("in C that compiles", run.returncode == 0)
rc, out, defs, copies, sources = configure(
    dict(whole, **{"recomp_0006.c": '#include "recomp_types.h"\n' + with_copies("sub_00012770", D0)}))
check("one that is wrapped by hand already is left alone, and named",
      rc == 0 and "sub_00012770 has a copy" in out and "JSRF_ADX_BUFFER_LEFT=1" in defs and "adx_buffer_wraps.c" not in copies)

# The same with copies made by the tool that makes them in a real regen, in the
# thirteen functions that hold one in the release builds' generated code (Sudo,
# on that code). It copies the pair and leaves the calls of everything else.
HOLDERS = ["sub_00" + a for a in ("13F950 13F9E0 13FAD0 13FBC0 13FCA0 13FD60 13FF10 13FF90 "
                                  "13FFE0 140090 142210 142320 142400").split()]


def leaf(name, *lines):
    return (f"\nvoid {name}(void)\n{{\n    RECOMP_PREEMPT();\n"
            "    uint32_t g_eax = recomp_leaf_ld_eax(), g_esp = recomp_leaf_ld_esp(); /* registers in locals */\n"
            f"\nloc_{name[4:]}: ;\n" + "".join(f"    {x}\n" for x in lines)
            + "    esp += 4; { RECOMP_RL_SPILL return; } /* ret */\n}\n")


def call(name):
    return (f"PUSH32(esp, 0x00013FA0u); {{ RECOMP_RL_SPILL RECOMP_ABI_CALL(0x{name[4:]}u, {name}); "
            "RECOMP_RL_RELOAD }")


PAIR = ("sub_001434D0", "sub_001434F0")
others = [w for w in wraps if w not in PAIR]
text = '#include "recomp_types.h"\n' + "".join(leaf(n, "eax = MEM32(0x2617C8u); eax++;") for n in PAIR)
text += "".join(leaf(h, call(PAIR[0]), call("sub_0013B0A0"), *([call(PAIR[1])] * (i % 3 == 0)))
                for i, h in enumerate(HOLDERS)) + leaf("sub_00142500", call("sub_00142400"))
with tempfile.TemporaryDirectory(prefix="adx_wraps-") as directory:
    path = pathlib.Path(directory) / "recomp_0005.c"
    path.write_text(text, encoding="utf-8")
    subprocess.run([sys.executable, str(root / "tools/regen/jsrf_inline_leaves.py"), directory, "--apply"],
                   check=True, capture_output=True)
    text = path.read_text(encoding="utf-8")
check("the inliner itself copies the pair", all(f"/* {n} inlined */" in text for n in PAIR))
rc, out, defs, copies, sources = configure({"recomp_0001.c": body(others), "recomp_0005.c": text})
made = copies.get("adx_buffer_wraps.c", "")
check("and the build finds the thirteen functions it copied it into",
      rc == 0 and "JSRF_ADX_BUFFER_INLINED=13" in defs and "BUFFER_LEFT" not in defs
      and re.findall(r"^void (sub_\w+)\(void\)$", made, re.M) == HOLDERS
      and all(f"\nvoid {h}_gen(void)\n" in copies["recomp_0005_wrapped.c"] for h in HOLDERS))
files = dict(whole, **{"recomp_0006.c": body(["sub_00014000"], "/* sub_0013C480 inlined */\n")})
rc, out, defs, copies, sources = configure(files)
check("any other inlined copy stops the build", rc != 0 and "inlined copies of sub_0013C480" in out)

rc, out, defs, copies, sources = configure({"recomp_0000.c": '#include "recomp_types.h"\n'})
check("no generated code at all (the compile checks) configures", rc == 0 and defs == "JSRF_ADX_LOCK=1")

for options in (["-DSWITCH=1"], ["-DJSRF_ADX_LOCK=OFF"]):
    rc, out, defs, copies, sources = configure(whole, *options)
    check(f"{options[0]}: no lock, and every generated file under its own name",
          rc == 0 and not copies and "JSRF_ADX_LOCK" not in (defs or "") and "_wrapped" not in sources)

print("adx_wraps:", "FAILED" if failures else "all passed")
sys.exit(1 if failures else 0)
