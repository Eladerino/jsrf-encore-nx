#!/usr/bin/env python3
"""Host tests for the trick name's resolver and skip decisions
(port/hud_name.h): synthetic guest memory, synthetic strings only.

Cases:
  resolve   a name resolves whole from the main table
  routing   kind 3 / negative kind tables, the main table's stride
  lang      the language picks its own string
  japanese  language 0 falls back
  glyph     a byte outside the kit falls back, named
  bounds    every broken shape fails closed
  fold      small letters fold up
  identity  the node's parent is the core's session, or not
  matrix    deck and identity and whole-glyph only
  visible   the guest draw's own bit and alpha
"""
import subprocess, sys, tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]

CASES = {
    "resolve":  ["resolve:"],
    "routing":  ["routing:"],
    "lang":     ["lang:"],
    "japanese": ["japanese:"],
    "glyph":    ["glyph:"],
    "bounds":   ["bounds:"],
    "fold":     ["fold:"],
    "identity": ["identity:"],
    "matrix":   ["matrix:"],
    "visible":  ["visible:"],
}


def main():
    only = sys.argv[1:] or list(CASES)
    with tempfile.TemporaryDirectory() as td:
        exe = str(Path(td) / "hud_name_test")
        subprocess.run(
            ["gcc", "-std=c11", "-Wall", "-Wextra", "-I", str(ROOT / "port"),
             str(ROOT / "tests" / "hud_name" / "test_main.c"), "-o", exe],
            check=True)
        for name in only:
            out = subprocess.run([exe, name], capture_output=True, text=True)
            if out.returncode != 0:
                print(f"FAIL {name}: exit {out.returncode}\n{out.stdout}{out.stderr}")
                return 1
            for want in CASES[name]:
                if want not in out.stdout:
                    print(f"FAIL {name}: missing {want!r} in {out.stdout!r}")
                    return 1
            print(f"ok {name}: {out.stdout.strip()}")
    print("hud_name: all cases pass")
    return 0


if __name__ == "__main__":
    sys.exit(main())
