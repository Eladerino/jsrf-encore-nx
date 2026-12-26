"""Compile the Android Settings store (launcher/android Settings.java)
against a stub Context and drive its safe-write behaviour off-device.

Proves the D6 rework's Java half: writes land through a unique temp
with the previous file kept as .bak, a killed write's torn temp is
ignored, and a lost settings file reads and rebuilds from its .bak.
Also the swipe's old camera values moving into the shared ones, once.
Requires javac/java on PATH.
"""
import pathlib
import subprocess
import sys
import tempfile

root = pathlib.Path(__file__).resolve().parents[2]
srcs = [
    root / "tests/settings_atomic/stub/android/content/Context.java",
    root / "launcher/android/java/io/github/eladerino/jsrfencore/Settings.java",
    root / "tests/settings_atomic/SettingsTest.java",
]

with tempfile.TemporaryDirectory(prefix="settings_atomic-") as directory:
    out = pathlib.Path(directory) / "classes"
    out.mkdir()
    subprocess.run(["javac", "-d", str(out)] + [str(s) for s in srcs],
                   cwd=root, check=True)
    run = subprocess.run(
        ["java", "-cp", str(out), "io.github.eladerino.jsrfencore.SettingsTest"],
        capture_output=True, text=True, timeout=60)
    print(run.stdout + run.stderr, end="")
    sys.exit(run.returncode)
