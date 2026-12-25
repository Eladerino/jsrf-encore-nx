"""The song's name for the flip phone (port/recomp_manual.c, cut out as it
stands): kept whether NOW PLAYING is on or off, and with nothing in it asking
which HUD is drawn, so the classic HUD's players get it too.
Requires GCC on PATH. CC, when set, is the compiler instead of gcc.
"""
import os
import pathlib
import shlex
import subprocess
import tempfile

root = pathlib.Path(__file__).resolve().parents[2]
src = (root / "port/recomp_manual.c").read_text(encoding="utf-8")
i = src.index("static char s_np_artist[96];")
part = src[i:src.index("/* ---- area names: the Deck location strip's stage", i)]
phone = (root / "src/nv2a_dk/dk_phone_imgui.cpp").read_text(encoding="utf-8")
if "hud_style" in part or "hud_style" in phone:
    raise SystemExit("phone_song: the phone asks which HUD is drawn")
with tempfile.TemporaryDirectory(prefix="phone_song-") as d:
    d = pathlib.Path(d)
    (d / "np.inc").write_text(part, encoding="utf-8")
    subprocess.run(shlex.split(os.environ.get("CC", "gcc")) + ["-std=gnu11", "-Wall", "-Wextra", f"-I{d}", "tests/phone_song/test_main.c",
                   "-o", str(d / "test.exe")], cwd=root, check=True)
    for on in "01":
        (d / "settings.txt").write_text(f"now_playing={on}\n")
        subprocess.run([str(d / "test.exe"), on], env=dict(os.environ, JSRF_SETTINGS_FILE=str(d / "settings.txt")), check=True, timeout=30)
