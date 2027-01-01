#!/usr/bin/env python3
"""The menu skin's spray can: pack_can, as it stands in nv2a_dk_menu_skin.cpp,
over made-up sheets. Its flood stays inside its stack whatever the sheet has
(all white is the worst of them), and keys out the white that reaches the
crop's edge and none that doesn't. And walk_rec, the walk of the skin's containers,
on a stack of 64 KB, the least an Android game thread has."""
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
at = src.index("struct Leaf {")
at2 = src.index("void walk_rec(")
walk = src[at:src.index("\n}\n", at2) + 3]
test = r'''
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <pthread.h>
struct Rect { int x, y, w, h; };
constexpr int kAtlasW = 64;
static uint8_t g_atlas[64 * 64 * 4], sheet[256 * 256 * 4];
''' + body + walk + r'''
static int bad;
#define CHECK(x) do { if (!(x)) { printf("FAIL line %d: %s\n", __LINE__, #x); bad++; } } while (0)
static void px(int x, int y, int v) { uint8_t *p = sheet + ((176 + y) * 256 + 172 + x) * 4; p[0] = p[1] = p[2] = (uint8_t)v; p[3] = 255; }
static uint8_t box[32 * 400 + 64];
static Leaf leaves[8];
static void put32(uint32_t at, uint32_t v) { for (int i = 0; i < 4; i++) box[at + i] = (uint8_t)(v >> (8 * i)); }
static uint32_t nest(int deep)          /* containers of one child each, an empty one innermost */
{
    const uint32_t size = 32u * (uint32_t)deep + 16;
    memset(box, 0, sizeof box);
    for (int i = 0; i <= deep; i++) {
        memcpy(box + 32 * i, "MULT", 4);
        put32(32u * i + 4, i < deep);
        if (i < deep) put32(32u * i + 24, size - 32u * (i + 1));
    }
    return size;
}
static void *walked(void *p) { int n = 0; walk_rec(box, *(uint32_t *)p, 0, *(uint32_t *)p, "root", leaves, n, 8); return (void *)(intptr_t)n; }
static int walk_small(uint32_t size)
{
    pthread_attr_t a; pthread_t t; void *r = nullptr;
    pthread_attr_init(&a); pthread_attr_setstacksize(&a, 64 * 1024);
    if (pthread_create(&t, &a, walked, &size)) return -1;
    pthread_join(t, &r);
    return (int)(intptr_t)r;
}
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
    CHECK(walk_small(nest(3)) == 0);                            /* three deep, and nothing in it */
    CHECK(walk_small(nest(12)) == 0 && walk_small(nest(400)) == 1);     /* past the end of it, one leaf */
    memset(box, 0, sizeof box); memcpy(box, "NORM", 4); put32(4, 2);    /* two pictures, 8 and 24 bytes */
    put32(24, 8); put32(48, 24);
    CHECK(walk_small(80) == 2 && !strcmp(leaves[0].path, "root/0") && leaves[0].off == 32 && leaves[0].size == 8
          && !strcmp(leaves[1].path, "root/1") && leaves[1].off == 56 && leaves[1].size == 24);
    put32(48, 400);                                                     /* the second runs past it: one leaf, the whole */
    CHECK(walk_small(80) == 1 && !strcmp(leaves[0].path, "root") && leaves[0].size == 80);
    if (!bad) printf("menu_can: the can's ground is keyed out within its stack, and the walk is\n");
    return bad != 0;
}
'''
with tempfile.TemporaryDirectory(prefix="menu_can-") as d:
    c, exe = pathlib.Path(d) / "test.cpp", str(pathlib.Path(d) / "test.exe")
    c.write_text(test)
    subprocess.run(cxx + ["-std=gnu++17", "-pthread", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined", str(c), "-o", exe], check=True)
    run = subprocess.run([exe], capture_output=True, text=True, timeout=60)
    print((run.stdout + run.stderr).strip()[:2000])
    if run.returncode:
        raise SystemExit("menu_can: FAIL")
