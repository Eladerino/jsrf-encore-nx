"""The Encore phone on the overlay (src/nv2a_dk/dk_phone_imgui.cpp), drawn by
the real Dear ImGui into a picture on this computer: every pixel of its screen
is one sharp block at each size, nothing lands outside it, its textures come
and go inside the renderer's few places, and it does no work while shut. The
phone, the watch and the radio each get a run of their own, at the same time.
PHONE_SHOTS, when set, is a folder to write what it drew into (.ppm).
IMGUI=switch uses the Switch build's copy of ImGui instead of Android's.
Requires GCC on PATH. CC and CXX, when set, are the compilers instead.
"""
import concurrent.futures
import os
import pathlib
import shlex
import subprocess
import tempfile

root = pathlib.Path(__file__).resolve().parents[2]
cc, cxx = shlex.split(os.environ.get("CC", "gcc")), shlex.split(os.environ.get("CXX", "g++"))
imgui = root / ("src/nv2a_dk/imgui" if os.environ.get("IMGUI") == "switch" else "third_party/imgui")
# The Switch build turns the obsolete calls off (src/nv2a_dk/CMakeLists.txt): so does this, or one slips by.
defs = ["-DIMGUI_DISABLE_OBSOLETE_FUNCTIONS", "-DIMGUI_DISABLE_DEMO_WINDOWS", "-DIMGUI_DISABLE_DEBUG_TOOLS", "-DIMGUI_DISABLE_DEFAULT_SHELL_FUNCTIONS"]
inc = ["-Isrc/nv2a_dk", f"-I{imgui}"]
own = ["-O2", "-g", "-Wall", "-Wextra", "-fsanitize=address,undefined", "-fno-sanitize-recover=all"]

with tempfile.TemporaryDirectory(prefix="phone_draw-") as d:
    jobs = [cxx + ["-std=c++17", "-O1", "-w", *defs, *inc, "-c", str(imgui / f"{n}.cpp"), "-o", f"{d}/{n}.o"]
            for n in ("imgui", "imgui_draw", "imgui_tables", "imgui_widgets")]
    jobs += [cc + ["-std=c11", *own, *inc, "-c", f"src/nv2a_dk/{n}.c", "-o", f"{d}/{n}.o"] for n in ("dk_phone", "dk_phone_lcd", "dk_phone_map", "dk_phone_tag")]
    jobs += [cc + ["-O2", *inc, f'-DPHONE_ART_DIR="{root}/src/nv2a_dk/phone"', "-c", "src/nv2a_dk/dk_phone_packs.c", "-o", f"{d}/packs.o"]]
    jobs += [cxx + ["-std=c++17", *own, "-fno-exceptions", "-fno-rtti", *defs, *inc, "-c", s, "-o", f"{d}/{o}.o"]
             for s, o in (("src/nv2a_dk/dk_phone_imgui.cpp", "draw"), ("tests/phone_draw/test_main.cpp", "main"))]
    with concurrent.futures.ThreadPoolExecutor(os.cpu_count()) as pool:
        for r in pool.map(lambda c: subprocess.run(c, cwd=root), jobs):
            if r.returncode:
                raise SystemExit(r.returncode)
    exe = f"{d}/test.exe"
    subprocess.run(cxx + ["-fsanitize=address,undefined", *sorted(str(p) for p in pathlib.Path(d).glob("*.o")), "-o", exe, "-lpthread", "-lm",
                          "-Wl,--wrap=clock_gettime,--wrap=time,--wrap=localtime"], check=True)
    shots = [os.environ["PHONE_SHOTS"]] if os.environ.get("PHONE_SHOTS") else []
    runs = [subprocess.Popen([exe, shell, *shots]) for shell in ("phone", "watch", "radio")]
    raise SystemExit(max(abs(r.wait(timeout=300)) for r in runs))
