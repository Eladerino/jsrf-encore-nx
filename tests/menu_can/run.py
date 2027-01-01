#!/usr/bin/env python3
"""The menu skin's spray can: pack_can, as it stands in nv2a_dk_menu_skin.cpp,
over made-up sheets. Its flood stays inside its stack whatever the sheet has
(all white is the worst of them), and keys out the white that reaches the
crop's edge and none that doesn't."""
import os
import pathlib
import shlex
import subprocess
import tempfile

root = pathlib.Path(__file__).resolve().parents[2]
cxx = shlex.split(os.environ.get("CXX", "g++"))
src = (root / "src/nv2a_dk/nv2a_dk_menu_skin.cpp").read_text()
at = src.index("bool pack_can(")
body = src[at:src.index("\n}\n", at) + 3]
test = r'''
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
struct Rect { int x, y, w, h; };
constexpr int kAtlasW = 64;
static uint8_t g_atlas[64 * 64 * 4], sheet[256 * 256 * 4];
''' + body + r'''
static int bad;
#define CHECK(x) do { if (!(x)) { printf("FAIL line %d: %s\n", __LINE__, #x); bad++; } } while (0)
static void px(int x, int y, int v) { uint8_t *p = sheet + ((176 + y) * 256 + 172 + x) * 4; p[0] = p[1] = p[2] = (uint8_t)v; p[3] = 255; }
static int alpha(int x, int y) { return g_atlas[(y * 64 + x) * 4 + 3]; }
int main()
{
    Rect r = { 0, 0, 0, 0 };
    int x, y, n;
    for (y = 0; y < 58; y++) for (x = 0; x < 34; x++) px(x, y, 255);
    CHECK(!pack_can(sheet, r));                                 /* nothing but ground */
    for (y = 8; y < 50; y++) for (x = 10; x < 24; x++) px(x, y, 40);
    for (y = 20; y < 25; y++) for (x = 14; x < 18; x++) px(x, y, 255);      /* a highlight inside it */
    CHECK(pack_can(sheet, r) && r.w == 14 && r.h == 42 && alpha(0, 0) == 255 && alpha(5, 14) == 255);
    for (y = 20; y < 25; y++) px(13, y, 255), px(12, y, 255), px(11, y, 255), px(10, y, 255);       /* and one open to the ground */
    memset(g_atlas, 0, sizeof g_atlas);
    CHECK(pack_can(sheet, r) && r.w == 14 && !alpha(0, 14) && !alpha(5, 14) && alpha(9, 14) == 255);
    srand(7);
    for (n = 0; n < 3000; n++) {
        const int most = n % 100;
        for (y = 0; y < 58; y++) for (x = 0; x < 34; x++) px(x, y, rand() % 100 < most ? 0 : 255);
        pack_can(sheet, r);
    }
    if (!bad) printf("menu_can: the can's ground is keyed out within its stack\n");
    return bad != 0;
}
'''
with tempfile.TemporaryDirectory(prefix="menu_can-") as d:
    c, exe = pathlib.Path(d) / "test.cpp", str(pathlib.Path(d) / "test.exe")
    c.write_text(test)
    subprocess.run(cxx + ["-std=gnu++17", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined", str(c), "-o", exe], check=True)
    run = subprocess.run([exe], capture_output=True, text=True, timeout=60)
    print((run.stdout + run.stderr).strip()[:2000])
    if run.returncode:
        raise SystemExit("menu_can: FAIL")
