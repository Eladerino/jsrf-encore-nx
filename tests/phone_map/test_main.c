/* The phone's map (src/nv2a_dk/dk_phone_map.c) and what goes on it
 * (port/phone_map.c), for tests/phone_map/run.py: a made-up area in the
 * game's layout, and a block of guest memory laid out as the game's. */
#include <pthread.h>
#include <stdio.h>
#include <unistd.h>
#include "phone_map.h"
#include "stage.h"

#define RAM (8u << 20)
ptrdiff_t g_xbox_mem_offset;
size_t g_xbox_total_ram = RAM;
static uint8_t *m;
static int checks;
#define CHECK(c) do { checks++; if (!(c)) { printf("line %d: %s\n", __LINE__, #c); exit(1); } } while (0)

enum { FLOW = 0x310000, CHR = 0x332000, TAG = 0x340000, DATA = 0x350000, SOUL = 0x360000 };
static void wr(uint32_t a, uint32_t v) { memcpy(m + a, &v, 4); }
static void wf(uint32_t a, float v) { memcpy(m + a, &v, 4); }
static void put3(uint32_t a, float x, float y, float z) { wf(a, x); wf(a + 4, y); wf(a + 8, z); }

static const PhMapCam cam = { { 0, 0, -18.4f }, { -1.22f, -.8f, 12.461f }, { -68.714f, 0, 0 } };
static uint8_t *dat, *bin;
static uint32_t dat_n, bin_n;
static Buf city_dat, city_bin;

uint32_t skater_swap_object(const uint8_t *mem, uint32_t flow) { (void)mem; return flow == FLOW ? CHR : 0; }

static int reads, missing, slow;
static char last[64];
uint8_t *phone_map_file(const char *path, size_t *n)
{
    const int b = strstr(path, ".bin") != NULL;
    uint8_t *p;
    if (!b) { __atomic_add_fetch(&reads, 1, __ATOMIC_SEQ_CST); snprintf(last, sizeof last, "%s", path); }
    if (slow) usleep(30000);
    if (missing) return NULL;
    if (strstr(path, "SprNorm1")) { *n = b ? city_bin.n : city_dat.n; p = malloc(*n); memcpy(p, b ? city_bin.p : city_dat.p, *n); return p; }
    *n = b ? bin_n : dat_n;
    p = malloc(*n);
    memcpy(p, b ? bin : dat, *n);
    return p;
}

static void t_picture(void)
{
    const char *why = NULL;
    static const float o[3] = { 0, 0, 0 }, e[3] = { 400, 0, 0 }, up[3] = { 0, 500, 0 };
    float x, y, x2, y2;
    int i, j;
    PhMap *p = ph_map_make(dat, dat_n, bin, bin_n, 2, &cam, &why);
    CHECK(p && p->tris > 10 && p->textures == 1 && p->names == 2);
    CHECK(p->pic[PH_MAP_HOME].w > 60 && p->pic[PH_MAP_HOME].w <= 160 && p->pic[PH_MAP_HOME].h > 40 && p->pic[PH_MAP_HOME].h <= 103);
    CHECK(p->pic[PH_MAP_WHOLE].w == PH_MAP_PAGE_W && p->pic[PH_MAP_WHOLE].h == PH_MAP_PAGE_H);
    CHECK(p->pic[PH_MAP_FAR].w > 40 && p->pic[PH_MAP_FAR].w <= 109 && p->pic[PH_MAP_FAR].h > 27 && p->pic[PH_MAP_FAR].h <= 71);     /* the whole of it, in the home screen's window */
    for (i = 0; i < PH_MAP_PICS; i++) {
        const PhMapPic *q = &p->pic[i];
        int full = 0, clear = 0;
        for (j = 0; j < q->w * q->h; j++) {
            const uint8_t *c = q->px + 4 * j;
            CHECK(c[0] <= c[3] && c[1] <= c[3] && c[2] <= c[3]);
            full += c[3] == 255; clear += c[3] == 0;
        }
        CHECK(full > q->w * q->h / (i == PH_MAP_WALL ? 8 : 5) && (i == PH_MAP_CLOSE || clear > q->w));
        CHECK(ph_map_at(p, i, o, &x, &y) && x > 0 && y > 0 && x < q->w && y < q->h);
        CHECK(ph_map_at(p, i, e, &x2, &y2) && x2 > x + 5 && fabsf(y2 - y) < 3);     /* east is right */
        CHECK(ph_map_at(p, i, up, &x2, &y2) && y2 < y);                             /* up is up */
        CHECK(ph_map_on(p, i, p->off, &x2, &y2) && x2 == x && y2 == y);             /* the model's own units */
    }
    {   /* the wall's, made in two halves, is the one picture: its middle rows run on, and all of it is on it */
        const PhMapPic *q = &p->pic[PH_MAP_WALL];
        const int row = q->w * 4;
        int far = 0;
        CHECK(q->w == PH_MAP_WALL_W && q->h == PH_MAP_WALL_H);
        for (j = 0; j < q->w; j++) {
            const uint8_t *c = q->px + (size_t)row * (q->h / 2 - 1) + 4 * j, *d = c + row;
            CHECK(!q->px[4 * j + 3] && !q->px[(size_t)row * (q->h - 1) + 4 * j + 3]);
            far += abs(c[3] - d[3]) > 128;
        }
        for (j = 0; j < q->h; j++) CHECK(!q->px[(size_t)row * j + 3] && !q->px[(size_t)row * j + row - 1]);
        CHECK(far < 12);
    }
    /* the Garage's file: forty pictures of its menus' before the map's own */
    {
        Buf d, b;
        PhMap *g;
        stage_of(&d, &b, 1);
        g = ph_map_make(d.p, d.n, b.p, b.n, 2, &cam, &why);
        CHECK(g && g->textures == 1 && g->names == 2 && g->tex_records == 42);
        for (i = 0; i < PH_MAP_PICS; i++) CHECK(g->pic[i].w == p->pic[i].w && !memcmp(g->pic[i].px, p->pic[i].px, (size_t)4 * p->pic[i].w * p->pic[i].h));
        ph_map_free(g); free(d.p); free(b.p);
    }
    ph_map_free(p);
    ph_map_free(NULL);
}

/* Files cut short, scribbled on, or for another area: no map, or a wrong one, but nothing read past them. */
static void t_broken(void)
{
    uint32_t i, k, seed = 1, made = 0;
    const char *why;
    PhMap *p;
    CHECK(!ph_map_make(dat, dat_n, bin, bin_n, 99, &cam, &why) && why);
    CHECK(!ph_map_make(NULL, 0, NULL, 0, 2, &cam, NULL));
    for (i = 0; i < 400; i++) {
        const uint32_t n = i < 200 ? i * 4 : dat_n / 200 * (i - 200), bn = i & 1 ? bin_n : bin_n / 400 * i;
        uint8_t *d = malloc(n ? n : 1), *b = malloc(bn ? bn : 1);
        memcpy(d, dat, n); memcpy(b, bin, bn);
        ph_map_free(ph_map_make(d, n, b, bn, 2, &cam, &why));
        free(d); free(b);
    }
    for (i = 0; i < 300; i++) {
        uint8_t *d = malloc(dat_n), *b = malloc(bin_n);
        memcpy(d, dat, dat_n); memcpy(b, bin, bin_n);
        for (k = 0; k < 1 + i % 6; k++) {
            static const uint32_t odd[6] = { 0xFFFFFFFFu, 0x7FFFFFFFu, 0x80000000u, 0x7FC00000u, 0x00FFFFF0u, 3 };
            uint32_t at;
            seed = seed * 1664525u + 1013904223u;
            at = (seed >> 8) % (i % 3 ? 0x800u : dat_n - 4) & ~3u;
            if (at + 4 <= dat_n) memcpy(d + at, &odd[(seed >> 4) % 6], 4);
            at = (seed >> 5) % 0x100u & ~3u;
            if (i % 4 == 0 && at + 4 <= bin_n) memcpy(b + at, &odd[seed % 6], 4);
        }
        p = ph_map_make(d, dat_n, b, bin_n, 2, &cam, &why);
        made += p != NULL;
        ph_map_free(p);
        free(d); free(b);
    }
    CHECK(made > 10 && made < 300);
}

static const PhMapCam city_cam = { { 0, 0, -18.5f }, { -2.6f, -2.1f, 43 }, { 14, -11, 0 } };
static void t_city(void)
{
    static uint8_t rgba[PH_MAP_PAUSE_W * PH_MAP_PAUSE_H * 4];
    const uint32_t seen = 0x7FFFFF, there = 0x403FFF;       /* only the first fourteen and the Garage are ever on it */
    const char *why = NULL;
    Buf d, b;
    PhCity *c;
    int i, j, n[24] = { 0 };
    city_of(&d, &b, seen);
    c = ph_city_make(d.p, d.n, b.p, b.n, &city_cam, &why);
    CHECK(c && c->have == there && c->tris > 100 && !why[0]);
    for (i = 0; i < PH_MAP_PAUSE_W * PH_MAP_PAUSE_H; i++) {
        const uint8_t *q = c->px + 4 * i;
        CHECK(c->who[i] <= 23 && q[0] <= q[3] && q[1] <= q[3] && q[2] <= q[3]);
        n[c->who[i]]++;
        if (i % PH_MAP_PAUSE_W == 0 || i < PH_MAP_PAUSE_W) CHECK(!q[3]);        /* all of it on the picture */
    }
    for (i = 0; i < 23; i++) {
        const int on = there >> i & 1;
        CHECK(on ? n[i + 1] > 200 : !n[i + 1]);
        if (!on) continue;
        CHECK(c->at[i][0] > .02f && c->at[i][0] < .98f && c->at[i][1] > .02f && c->at[i][1] < .98f);
        if (i % 6 && i < 14) CHECK(c->at[i][0] > c->at[i - 1][0] + .05f);       /* east is right, */
        if (i > 5 && i < 14) CHECK(c->at[i][1] > c->at[i - 6][1] + .05f);       /* and up is up */
    }
    for (i = 0; i < PH_CITY_FACES; i++) {
        int full = 0;
        CHECK(c->face[i] != NULL);
        for (j = 0; j < PH_CITY_FACE * PH_CITY_FACE; j++) full += c->face[i][4 * j + 3] > 200;
        CHECK(full > 500);
    }
    /* painted: you in yellow, where you haven't been dim, and nothing see-through */
    ph_city_paint(c, 7, 1, rgba);
    for (i = 0; i < PH_MAP_PAUSE_W * PH_MAP_PAUSE_H; i++) {
        const uint8_t *q = rgba + 4 * i, *was = c->px + 4 * i;
        CHECK(q[3] == 255);
        if (was[3] < 255) continue;
        if (c->who[i] == 2) CHECK(q[0] >= q[1] && q[1] > q[2]);
        else if (c->who[i] == 1 || c->who[i] == 3) CHECK(!memcmp(q, was, 3));
        else if (c->who[i]) CHECK(q[0] < q[1] && q[1] < 120);
    }
    ph_city_paint(c, 0, -1, rgba);
    ph_city_free(c);
    /* without its list of textures, and cut or scribbled on */
    c = ph_city_make(d.p, d.n, NULL, 0, &city_cam, NULL); CHECK(c != NULL); ph_city_free(c);
    for (i = 0; i < 24; i++) {
        Buf q = { (uint8_t *)malloc(d.n), d.n, d.n };
        static const uint32_t odd[4] = { 0xFFFFFFFFu, 0x80000000u, 0x7FC00000u, 3 };
        size_t len = i % 4 ? d.n : (size_t)i * d.n / 24;
        memcpy(q.p, d.p, d.n);
        if (i % 4) for (j = 0; j < 200; j++) { uint32_t at = (uint32_t)(rand() % (int)(d.n / 4)) * 4; memcpy(q.p + at, &odd[(i + j) % 4], 4); }
        ph_city_free(ph_city_make(q.p, len, b.p, i % 3 ? b.n : b.n / 2, &city_cam, NULL));
        free(q.p);
        checks++;
    }
    CHECK(!ph_city_make(NULL, 0, NULL, 0, &city_cam, &why) && why[0]);
    free(d.p); free(b.p);
    ph_city_free(NULL);
}

static void t_area(void)
{
    PhoneMapArea a;
    PhMapCam c;
    CHECK(phone_map_area(0x00010000u, &a) && a.file == 1 && a.model == 2 && a.row == 0);
    CHECK(phone_map_area(0x00020001u, &a) && a.file == 2 && a.model == 3 && a.row == 5);
    CHECK(phone_map_area(0x00040003u, &a) && a.file == 4 && a.model == 4 && a.row == 16);
    CHECK(phone_map_area(0x00050000u, &a) && a.file == 5 && a.row == 17);
    CHECK(phone_map_area(0, &a) && a.file == 0 && a.model == 2 && a.row == 22);                             /* the Garage */
    CHECK(!phone_map_area(1, &a) && !phone_map_area(5, &a) && !phone_map_area(0x00060000u, &a) && !phone_map_area(0x0001FFFFu, &a) && !phone_map_area(0xFFFFFFFFu, &a));
    CHECK(phone_map_camera(m, 5, &c) && c.angle[0] == cam.angle[0] && !phone_map_camera(m, 23, &c));
    wf(0x21BD98 + 12 * 6, 1.f / 0.f); CHECK(!phone_map_camera(m, 6, &c));
}

static void world(void)
{
    uint32_t i, k;
    memset(m, 0, RAM);
    for (i = 0; i < 23; i++) for (k = 0; k < 3; k++) {
        wf(0x21BC78 + 12 * i + 4 * k, cam.target[k]); wf(0x21BD98 + 12 * i + 4 * k, cam.pos[k]); wf(0x21BEB8 + 12 * i + 4 * k, cam.angle[k]);
    }
    put3(0x21BD8C, 0, 0, -18.5f); put3(0x21BEAC, -2.6f, -2.1f, 43); put3(0x21BFCC, 14, -11, 0);
    wr(FLOW + 0x104C, 0x00020000u);
    put3(CHR + 0xCA4, 100, 2, -300); wr(CHR + 0xCC0, 0x4000);
    /* six tags: bare; half done; done; not out; not counted; a corner still bare */
    for (i = 0; i < 6; i++) {
        const uint32_t t = TAG + 0x200 * i;
        wr(t, DATA + 0x100 * i); put3(DATA + 0x100 * i + 0x90, 10.f * i, 0, 5);
        wr(t + 0x98, 3); wr(t + 0xA0, i != 3); wr(t + 0xC4, i == 4); wr(t + 0x10C, i < 5 ? t + 0x200 : 0);
    }
    wr(TAG + 0xA4, 0777); wr(TAG + 0x2A4, 0717); wr(TAG + 0x4A4, 0123 | 0777u << 9); wr(TAG + 0x6A4, 0777); wr(TAG + 0x8A4, 0777); wr(TAG + 0xAA4, 0700);
    wr(0x2314B0 + 0x808, TAG);
    /* four souls: out; out and had; not out; out, past the first word */
    for (i = 0; i < 4; i++) {
        const uint32_t s = SOUL + 0x40 * i;
        put3(s, 0, 0, 7.f * i); wr(s + 0xC, i == 3 ? 70 : i); wr(s + 0x38, i < 3 ? s + 0x40 : 0);
    }
    wr(0x1F9138, SOUL);
    wr(0x1EFFB0 + 0xD8, 3); wr(0x1EFFB0 + 0xD8 + 8, 1u << 6); wr(0x1EFFB0 + 0xF8, 2);
}

static void t_marks(void)
{
    static PhMarks k;
    uint32_t i;
    world();
    phone_map_marks(m, CHR, &k);
    CHECK(k.here && k.you[0] == 100 && k.you[2] == -300 && fabsf(k.yaw - 1.570796f) < 1e-4f);
    CHECK(k.spots == 3 && k.spot[0][0] == 0 && k.spot[1][0] == 10 && k.spot[2][0] == 50);
    CHECK(k.souls == 2 && k.soul[0][2] == 0 && k.soul[1][2] == 21);
    wr(TAG + 0xA4, 0); phone_map_marks(m, CHR, &k); CHECK(k.spots == 2);                    /* sprayed */
    wr(0x1EFFB0 + 0xF8, 3); phone_map_marks(m, 0, &k); CHECK(k.souls == 1 && !k.here);      /* picked up */
    /* lists that go round, lead nowhere, or hold nonsense */
    wr(TAG + 0x20C + 0x200, TAG); phone_map_marks(m, CHR, &k); CHECK(k.spots <= PH_MAP_SPOTS);
    wr(SOUL + 0xF8, SOUL); phone_map_marks(m, CHR, &k); CHECK(k.souls == PH_MAP_SOULS);
    wr(TAG, RAM - 8); wr(TAG + 0x200, 0xFFFFFFF0u); wr(TAG + 0x20C + 0x100, 0xFFFFFF00u); wr(0x1F9138, RAM - 4);
    wr(TAG + 0x98, 0xFFFFFFFFu); wf(CHR + 0xCA4, 0.f / 0.f);
    phone_map_marks(m, CHR, &k); CHECK(!k.here && !k.souls);
    for (i = 0; i < 4; i++) { wr(0x2314B0 + 0x808, (uint32_t[]){ 1, 0x80000000u, RAM, RAM - 0x10F }[i]); phone_map_marks(m, 0xFFFFF000u, &k); CHECK(!k.spots && !k.here); }
}

static void pins(uint32_t size)
{
    static const uint32_t kind[6] = { 13, 1, 12, 34, 4, 28 };
    uint32_t i;
    wr(FLOW + 0x105C, 6); wr(FLOW + 0x1060, 0x370000);
    memset(m + 0x370000, 0, 0x200);
    for (i = 0; i < 6; i++) { wr(0x370000 + size * i, kind[i]); put3(0x370004 + size * i, 100.f * i, 1, -7); }
}
static void t_names(void)
{
    static PhMarks k;
    uint32_t size;
    world();
    k.spots = 9;
    phone_map_names(m, FLOW, &k); CHECK(!k.names);
    for (size = 0x10; size <= 0x14; size += 4) {
        pins(size); phone_map_names(m, FLOW, &k);
        CHECK(k.names == 3 && k.spots == 9 && k.name[0] == 1 && k.name[1] == 0 && k.name[2] == 22);     /* 28 names nowhere */
        CHECK(k.name_at[0][0] == 0 && k.name_at[1][0] == 200 && k.name_at[2][0] == 300 && k.name_at[2][2] == -7);
    }
    CHECK(!strcmp(ph_map_name(22), "Garage") && !ph_map_name(-1) && !ph_map_name(23) && !ph_map_name(16));
    /* nothing that doesn't read as a list of things */
    pins(0x10); wr(0x370020, 0x23); phone_map_names(m, FLOW, &k); CHECK(!k.names);
    pins(0x10); wf(0x370024, 0.f / 0.f); phone_map_names(m, FLOW, &k); CHECK(!k.names);
    pins(0x10); wr(FLOW + 0x105C, 0x10000000); phone_map_names(m, FLOW, &k); CHECK(!k.names);
    pins(0x10); wr(FLOW + 0x1060, RAM - 0x5F); phone_map_names(m, FLOW, &k); CHECK(!k.names);
    phone_map_names(m, 0xFFFFFF00u, &k); CHECK(!k.names);
    pins(0x10); wr(FLOW + 0x105C, 40); for (size = 0; size < 40; size++) { wr(0x370000 + 16 * size, 12); put3(0x370004 + 16 * size, 0, 0, 0); }
    phone_map_names(m, FLOW, &k); CHECK(k.names == PH_MAP_NAMES);
}

static void t_brief(void)
{
    enum { TALK = 0x371000, FACES = 0x372000, OBJ = 0x373000, SET = 0x37B000, LST = 0x37C000 };
    static float at[PH_MAP_SPOTS][3];
    static unsigned char what[PH_MAP_SPOTS];
    uint32_t i;
    world();
    memset(m + 0x371000, 0, 0xC000);
    wr(0x20C754, 0); wr(0x1EB938 + 8, 2); wr(0x22FCE0, 0);
    CHECK(phone_map_brief(m, 0, what, at, 96) == 4 && !what[3] && at[3][0] == 50 && at[2][0] == 40);   /* one that isn't counted is on this map */
    CHECK(phone_map_brief(m, 6, what, at, 96) == 0);
    /* two to talk to, one after the other */
    for (i = 0; i < 2; i++) { wr(TALK + 0x200 * i, FACES + 0x100 * i); wr(TALK + 0x200 * i + 4, 1 + i); wr(TALK + 0x200 * i + 0x18C, i ? 0 : TALK + 0x200); }
    for (i = 0; i < 3; i++) put3(FACES + (i ? 0x100 + 0x48 * (i - 1) : 0) + 0x38, 5.f * i, 1, 2);
    wr(0x20C754, TALK);
    CHECK(phone_map_brief(m, 6, what, at, 96) == 3 && what[0] == BRIEF_PERSON && at[2][0] == 10);
    CHECK(phone_map_brief(m, 0, what, at, 96) == 7 && phone_map_brief(m, 0, what, at, 5) == 5 && phone_map_brief(m, 0, what, at, 0) == 0);
    /* the ball while nobody has it, and the flag to take, each in its own game */
    put3(0x1EB938 + 0xC, 9, 9, 9);
    CHECK(phone_map_brief(m, 7, what, at, 96) == 7); wr(0x1EB938 + 8, 0);
    CHECK(phone_map_brief(m, 7, what, at, 96) == 8 && what[7] == BRIEF_BALL && at[7][1] == 9);
    wr(0x22FCE0, OBJ); wr(OBJ + 0x98 + 4 * 0x19B5, SET); wr(SET + 0x48, 5); wr(SET + 0x50, LST); put3(LST, 3, 2, 1);
    CHECK(phone_map_brief(m, 12, what, at, 96) == 8 && what[7] == BRIEF_FLAG && at[7][0] == 3 && phone_map_brief(m, 4, what, at, 96) == 8);
    wr(SET + 0x44, 1); CHECK(phone_map_brief(m, 4, what, at, 96) == 7); wr(SET + 0x44, 0);
    wr(SET + 0x50, 0xFFFFFFF0u); CHECK(phone_map_brief(m, 4, what, at, 96) == 7);
    wr(0x22FCE0, RAM - 0x100); CHECK(phone_map_brief(m, 4, what, at, 96) == 7);
    /* lists that go round, lead nowhere, or say too many */
    wr(TALK + 0x18C, TALK); CHECK(phone_map_brief(m, 6, what, at, 96) == 64);
    wr(TALK + 4, 17); CHECK(phone_map_brief(m, 6, what, at, 96) == 0);
    wr(TALK + 4, 1); wr(TALK, RAM - 0x47); CHECK(phone_map_brief(m, 6, what, at, 96) == 0);
    wr(0x20C754, RAM - 0x18F); wr(0x2314B0 + 0x808, 0xFFFFFF00u); CHECK(phone_map_brief(m, 0, what, at, 96) == 0);
}

static double now = 5;
static void steps(int n) { while (n-- > 0) { phone_map_step(m, FLOW, 1, now += 1. / 60); usleep(500); } }
static int comes(void) { int i; for (i = 0; i < 4000 && phone_map_state() == PHONE_MAP_READING; i++) { phone_map_get(); steps(1); } return phone_map_state(); }

static void t_thread(void)
{
    static PhMarks k;
    const PhMap *p;
    int i;
    world();
    CHECK(phone_map_state() == PHONE_MAP_NONE && !phone_map_garage() && !phone_map_get() && !phone_map_marks_get(&k));
    phone_map_step(m, FLOW, 0, now); CHECK(phone_map_state() == PHONE_MAP_NONE);
    now += 5; steps(30); CHECK(phone_map_state() == PHONE_MAP_READING && !reads);           /* not until the phone wants it */
    CHECK(comes() == PHONE_MAP_READY && reads == 1 && !strcmp(last, "D:\\Media\\Disp\\map\\stage02.dat"));
    /* the city: only when wanted, once, and with its own cameras */
    CHECK(phone_city_state() == PHONE_MAP_READING); steps(50); CHECK(reads == 1 && !phone_city_get());
    for (i = 0; i < 4000 && phone_city_state() == PHONE_MAP_READING; i++) { phone_city_get(); steps(1); }
    CHECK(phone_city_state() == PHONE_MAP_READY && phone_city_get() && phone_city_get()->have == 0x5u && reads == 2 && !strcmp(last, "D:\\Media\\Disp\\SprNorm1.dat"));
    steps(200); phone_city_get(); steps(200); CHECK(reads == 2); reads = 1;
    p = phone_map_get(); CHECK(p && p == phone_map_get() && phone_map_marks_get(&k) && k.spots == 3 && k.here);
    steps(300); CHECK(reads == 1);
    now += 5; steps(10); wr(TAG + 0xA4, 0); steps(10); phone_map_marks_get(&k); CHECK(k.spots == 3);    /* put away: nothing is worked out */
    phone_map_get(); steps(10); phone_map_marks_get(&k); CHECK(k.spots == 2);
    /* not in play: what was there stays */
    phone_map_step(m, FLOW, 0, now); CHECK(phone_map_state() == PHONE_MAP_READY && phone_map_get() == p);
    /* on to the next area while the old one's still being read */
    slow = 1;
    wr(FLOW + 0x104C, 0x00030000u); steps(2); CHECK(phone_map_state() == PHONE_MAP_READING && !phone_map_get() && !phone_map_marks_get(&k));
    steps(3); wr(FLOW + 0x104C, 0x00040000u);
    CHECK(comes() == PHONE_MAP_READY && phone_map_get() && !strcmp(last, "D:\\Media\\Disp\\map\\stage04.dat"));
    slow = 0;
    /* the Garage, whose id is 0 */
    CHECK(!phone_map_garage());
    wr(FLOW + 0x104C, 0); steps(2); CHECK(phone_map_garage() && phone_map_state() == PHONE_MAP_READING && !phone_map_get());
    CHECK(comes() == PHONE_MAP_READY && phone_map_get() && !strcmp(last, "D:\\Media\\Disp\\map\\stage00.dat"));
    steps(10); CHECK(phone_map_marks_get(&k) && k.spots == 2 && k.here);
    wr(FLOW + 0x104C, 0x00040000u); steps(2); CHECK(!phone_map_garage() && comes() == PHONE_MAP_READY);
    /* a place with no map, and back */
    wr(FLOW + 0x104C, 0x00090000u); steps(2); CHECK(phone_map_state() == PHONE_MAP_NONE && !phone_map_get() && !phone_map_garage());
    wr(FLOW + 0x104C, 0x00040000u); steps(2); CHECK(phone_map_state() == PHONE_MAP_READY && phone_map_get());
    /* a file that isn't there: said once, not asked for again */
    missing = 1; reads = 0;
    wr(FLOW + 0x104C, 0x00050000u); steps(1); CHECK(comes() == PHONE_MAP_NONE && !phone_map_get());
    phone_map_get(); steps(100); phone_map_get(); steps(100); CHECK(reads == 1);
    missing = 0;
    /* a briefing asks by itself, with the game held and nothing in play; nor is one that isn't there asked for twice */
    for (i = 0; i < 50; i++) { phone_map_want(m, 0x00050000u, now += 1. / 60); usleep(200); }
    CHECK(reads == 1 && phone_map_state() == PHONE_MAP_NONE);
    phone_map_want(m, 0x00020000u, now); CHECK(phone_map_state() == PHONE_MAP_READING);
    for (i = 0; i < 4000 && phone_map_state() == PHONE_MAP_READING; i++) { phone_map_want(m, 0x00020000u, now += 1. / 60); phone_map_get(); usleep(500); }
    CHECK(phone_map_state() == PHONE_MAP_READY && phone_map_get() && reads == 2 && !strcmp(last, "D:\\Media\\Disp\\map\\stage02.dat"));
    for (i = 0; i < 50; i++) phone_map_want(m, 0x00020000u, now += 1. / 60);
    CHECK(reads == 2); phone_map_want(m, 0x00090000u, now); CHECK(phone_map_state() == PHONE_MAP_NONE);
    phone_map_step(m, 0xFFFFFFF0u, 1, now += 1); CHECK(phone_map_state() == PHONE_MAP_NONE && !phone_map_garage());
}

/* The two sides on threads of their own, through many areas. */
static int stop;
static void *game(void *a)
{
    int i;
    (void)a;
    for (i = 0; i < 3000; i++) {
        if (i % 60 == 0) wr(FLOW + 0x104C, (uint32_t)(i / 60 % 5) << 16);
        phone_map_step(m, FLOW, i % 50 != 0, now += 1. / 60);
        usleep(200);
    }
    __atomic_store_n(&stop, 1, __ATOMIC_RELEASE);
    return NULL;
}
static void t_race(void)
{
    static PhMarks k;
    pthread_t t;
    unsigned sum = 0, got = 0;
    world();
    pthread_create(&t, NULL, game, NULL);
    while (!__atomic_load_n(&stop, __ATOMIC_ACQUIRE)) {
        const PhMap *p = phone_map_get();
        if (p) { got++; sum += p->pic[got % 3].px[4 * (got % 5000)]; }
        if (phone_map_marks_get(&k)) CHECK(k.spots <= 3);
        phone_map_state();
        usleep(100);
    }
    pthread_join(t, NULL);
    for (sum = 0; sum < 200; sum++) usleep(1000);        /* the last reader finishes */
    CHECK(got > 100);
}

int main(void)
{
    Buf d, b;
    m = calloc(1, RAM);
    g_xbox_mem_offset = (ptrdiff_t)m;
    stage(&d, &b);
    dat = d.p; dat_n = d.n; bin = b.p; bin_n = b.n;
    city_of(&city_dat, &city_bin, 5);
    world();
    t_picture(); t_broken(); t_city(); t_area(); t_marks(); t_brief(); t_names(); t_thread(); t_race();
    printf("phone_map: %d checks pass\n", checks);
    free(dat); free(bin); free(m); free(city_dat.p); free(city_bin.p);
    return 0;
}
