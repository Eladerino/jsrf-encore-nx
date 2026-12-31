/* dk_phone_imgui.cpp -- the Encore phone, drawn on the menu's overlay.
 *
 * dk_phone.c says which drawing to show and draws its two displays;
 * dk_phone_geom.h says where they sit on it. This file turns that into
 * pictures for Dear ImGui, on either of its backends here (deko3d and
 * OpenGL ES), with three textures:
 *   BODY    the drawing up now, copied in when it changes
 *   SMALL   the pressed keys and the charm
 *   SCREEN  the display, each of its pixels made whole output pixels, so
 *           the renderer's linear sampler can't blur them
 * One phone pixel is whole output pixels: as many as the picture's height
 * has room for (place_it). The art comes at 2 and 3 (dk_phone_packs.c), unpacked
 * ahead of time on a thread of its own; a drawing not unpacked yet, or no
 * memory to keep them in, is unpacked on the spot instead. */
#include "dk_phone_imgui.h"
#include "dk_phone.h"
#include "dk_phone_art.h"
#include "dk_phone_geom.h"
#include "dk_phone_packs.h"
#include "nv2a_dk_menu_state.h"

#include "imgui.h"
#include "imgui_internal.h"

#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#if defined(__SWITCH__)
#include <switch.h>
#endif

extern "C" {
/* port/recomp_manual.c; a build without the game has none of them. */
__attribute__((weak)) int xbox_phone_in_play(void);
__attribute__((weak)) int xbox_phone_out_why(void);   /* 1 not in play, 2 a cutscene, 3 a list menu */
__attribute__((weak)) int xbox_phone_goal(char *out, size_t n);
__attribute__((weak)) void encore_phone_tone(int kind);
__attribute__((weak)) unsigned xbox_now_playing_last(char *title, size_t tn);
__attribute__((weak)) int xbox_phone_pad_poll(unsigned *held, unsigned char *press, int cap, int *spray);
__attribute__((weak)) int xbox_hud_area(char *out, size_t n);
__attribute__((weak)) void xbox_hud_read(int *show, float *health, int *cans, int *cap, float *speed, int *boosting);
__attribute__((weak)) void xbox_hud_read_race(int *show_timer, float *timer_s, int *show_race, int *place, int *lap, int *laps);
__attribute__((weak)) void xbox_hud_read_tags(int *show, int *done, int *total, int *left, float *pulse);
}

namespace {

constexpr int kHome = 99;                       /* the hinge axis, from the picture's left edge, and no nearer the right one */
constexpr int kSide = 86;                       /* and from the touch controls: half the lid, and a gap */
constexpr int kTall = 330;                      /* what it needs of the picture's height, with room over it */
constexpr int kWide = 182;                      /* and what it needs between the controls and the skater, charm and all */
constexpr double kGlide = .2;                   /* seconds back to where it starts */
constexpr int kButtons = kWide - kSide;          /* right of the axis: the charm's room, and the watch's and the radio's side buttons */
constexpr float kSkater = .107f;                /* half the skater's width, as a part of the picture's height */
constexpr int kBodyW = 248, kBodyH = 360, kAxis = 124;   /* BODY, and the axis in it */
constexpr int kSmall = 4 + PH_CHARM_NONE;                 /* the keys and the charms */
constexpr int kPics = PH_D_COUNT + kSmall;
enum { P_KEY_L = PH_D_COUNT, P_KEY_R, P_KEY_U, P_KEY_D, P_CHARM };

Phone g_phone;
bool g_begun;
const PhFrame *g_frame;
PhInfo g_in;
unsigned char g_press[16];
char g_area[64], g_title[192], g_goal[200];

/* Between Android's touch thread and this one. */
struct Finger { float x, y; int what; };
pthread_mutex_t g_mu = PTHREAD_MUTEX_INITIALIZER;
Finger g_finger[32];
int g_fingers, g_where, g_button, g_up;
float g_box[4], g_controls;
float g_span[2];                                /* dk_phone_span's, 0 and 0 with none of it showing */
double g_now;                                   /* the last tick's time */
bool g_fresh = true, g_glide;                   /* it has been out of sight; it was put back where it starts */
float g_run[2], g_at = -1;                      /* place_it's run, and where on it the phone stood when last drawn */
int g_u;
float g_axis_x, g_axis_y, g_px;                 /* the open phone's hinge axis and one phone pixel, in parts of
                                                 * the screen (g_px across); down is g_px * g_aspect */
float g_aspect = 1;

void where_put(int s, float x0, float y0, float x1, float y1)
{
    pthread_mutex_lock(&g_mu);
    g_where = s;
    g_box[0] = x0; g_box[1] = y0; g_box[2] = x1; g_box[3] = y1;
    pthread_mutex_unlock(&g_mu);
}

/* ---- the art -------------------------------------------------------------------- */

/* A shell in a cover, as one number. */
int look_now() { return dk_menu_phone_shell() * PH_COVERS + dk_menu_phone_cover(); }

struct Art {
    int cover = -1, z = 0;                      /* cover: look_now's */
    const uint8_t *pack = nullptr;
    size_t size = 0;
    PhonePic pic[kPics];
    unsigned char first[PH_D_COUNT];            /* the first drawing with the same picture: the watch's and the radio's share a few */
    uint8_t *px[PH_D_COUNT] = {};               /* unpacked, by first; stored with release by the thread */
    pthread_t thread;
    bool running = false;
    int stop = 0;
};
Art g_art;

void *unpack_main(void *)
{
#if defined(__SWITCH__)
    svcSetThreadPriority(CUR_THREAD_HANDLE, 0x3B);
#endif
    /* What opening and shutting need first. */
    static const unsigned char order[] = {
        PH_D_FLIP0, PH_D_FLIP1, PH_D_FLIP2, PH_D_FLIP3, PH_D_FLIP4, PH_D_FLIP5, PH_D_FLIP6, PH_D_REST,
        PH_D_SHUT1, PH_D_SHUT5, PH_D_SHUT0, PH_D_SHUT2, PH_D_SHUT3, PH_D_SHUT4,
        PH_D_RISE0, PH_D_RISE1, PH_D_RISE2, PH_D_RISE3, PH_D_PEEK };
    for (unsigned i = 0; i < sizeof order && !__atomic_load_n(&g_art.stop, __ATOMIC_ACQUIRE); i++) {
        const int d = g_art.first[order[i]];
        const PhonePic &p = g_art.pic[d];
        if (g_art.px[d]) continue;
        uint8_t *b = (uint8_t *)malloc(size_t(p.w) * p.h * 4);
        if (!b) break;
        if (!phone_pic_decode(&p, b, size_t(p.w) * 4)) { free(b); continue; }
        __atomic_store_n(&g_art.px[d], b, __ATOMIC_RELEASE);
    }
    return nullptr;
}

void art_drop()
{
    if (g_art.cover >= 0) fprintf(stderr, "[PHONE] pictures freed\n");
    if (g_art.running) {
        __atomic_store_n(&g_art.stop, 1, __ATOMIC_RELEASE);
        pthread_join(g_art.thread, nullptr);
        g_art.running = false;
    }
    for (auto &p : g_art.px) { free(p); p = nullptr; }
    g_art.cover = -1;
}

/* The pack for a look and size, its pictures found by name. The charms are in the phone's packs. */
bool art_take(int cover, int z)
{
    static const char *const extra[kSmall] = { "key_left", "key_right", "key_up", "key_down", "charm0", "charm1", "charm2", "charm3" };
    if (g_art.cover == cover && g_art.z == z) return g_art.pack != nullptr;
    art_drop();
    g_art.cover = cover;
    g_art.z = z;
    const int shell = cover / PH_COVERS;
    const PhGeom *geom = ph_geom(shell);
    g_art.pack = dk_phone_pack(shell, cover % PH_COVERS, z, &g_art.size);
    int scale = 0, found = 0;
    auto look_in = [&](const uint8_t *pack, size_t size, int from, int to) {
        const int n = pack ? phone_pack_count(pack, size, &scale) : 0;
        for (int i = 0; i < n; i++) {
            PhonePic p;
            if (!phone_pack_get(pack, size, i, &p)) continue;
            for (int k = from; k < to; k++)
                if (!strcmp(p.name, k < PH_D_COUNT ? geom[k].name : extra[k - PH_D_COUNT])) {
                    g_art.pic[k] = p;
                    found++;
                }
        }
    };
    if (shell == PH_SHELL_PHONE) look_in(g_art.pack, g_art.size, 0, kPics);
    else {
        size_t size;
        const uint8_t *phone = dk_phone_pack(PH_SHELL_PHONE, 0, z, &size);
        look_in(phone, size, P_CHARM, kPics);
        look_in(g_art.pack, g_art.size, 0, P_CHARM);
    }
    if (found != kPics || scale != z) {
        fprintf(stderr, "[PHONE] cover %d at %d is not whole (%d of %d pictures)\n", cover, z, found, kPics);
        g_art.pack = nullptr;
        return false;
    }
    for (int k = 0; k < PH_D_COUNT; k++) {
        int j = 0;
        while (g_art.pic[j].data != g_art.pic[k].data) j++;
        g_art.first[k] = (unsigned char)j;
    }
    g_art.stop = 0;
    g_art.running = pthread_create(&g_art.thread, nullptr, unpack_main, nullptr) == 0;
    {
        size_t bytes = 0;
        for (int k = 0; k < PH_D_COUNT; k++) if (g_art.first[k] == k) bytes += size_t(g_art.pic[k].w) * g_art.pic[k].h * 4;
        fprintf(stderr, "[PHONE] pictures for cover %d at %dx: unpacking %.1f MB%s\n", cover, z,
                double(bytes) / (1024.0 * 1024.0), g_art.running ? "" : " (no thread: not unpacked)");
    }
    return true;
}

/* ---- the textures ------------------------------------------------------------------ */

struct Tex {
    ImTextureData *td = nullptr;
    int idle = 0;                               /* frames since it was last wanted */
};
Tex g_body, g_small, g_screen;
int g_tex_z, g_tex_m;                           /* what they were made for */
int g_body_pic = -1, g_body_cover = -1, g_small_cover = -1;
unsigned g_shown_serial;
bool g_shown_outer;
int g_small_y[kSmall];                               /* where each small picture starts */

void tex_make(Tex &t, int w, int h)
{
    t.td = IM_NEW(ImTextureData)();
    t.td->Create(ImTextureFormat_RGBA32, w, h);
    memset(t.td->Pixels, 0, size_t(w) * h * 4);
    t.td->SetStatus(ImTextureStatus_WantCreate);
    ImGui::RegisterUserTexture(t.td);
}

/* The renderer has let go of it. */
bool tex_drop(Tex &t)
{
    if (!t.td) return true;
    /* One the renderer never made can go at once; it is asked for the rest,
     * and waits a few frames, so nothing still queued draws with them. */
    if (t.td->TexID != ImTextureID_Invalid) {
        if (t.td->Status != ImTextureStatus_WantDestroy) {
            if (++t.idle < 4) return false;
            t.td->WantDestroyNextFrame = true;  /* else ImGui takes Destroyed for a wish to be made again */
            t.td->UnusedFrames = 1;
            t.td->SetStatus(ImTextureStatus_WantDestroy);
        }
        return false;
    }
    t.idle = 0;
    ImGui::UnregisterUserTexture(t.td);
    IM_DELETE(t.td);
    t.td = nullptr;
    return true;
}

/* Ask for the box to go up again. */
void tex_changed(Tex &t, int x, int y, int w, int h)
{
    ImTextureData *td = t.td;
    if (td->Status == ImTextureStatus_WantCreate) return;   /* all of it goes up anyway */
    ImTextureRect r = { (unsigned short)x, (unsigned short)y, (unsigned short)w, (unsigned short)h };
    if (td->Status != ImTextureStatus_WantUpdates) { td->Updates.resize(0); td->UpdateRect = r; }
    else {
        const int x1 = ImMax(td->UpdateRect.x + td->UpdateRect.w, x + w), y1 = ImMax(td->UpdateRect.y + td->UpdateRect.h, y + h);
        td->UpdateRect.x = (unsigned short)ImMin(int(td->UpdateRect.x), x);
        td->UpdateRect.y = (unsigned short)ImMin(int(td->UpdateRect.y), y);
        td->UpdateRect.w = (unsigned short)(x1 - td->UpdateRect.x);
        td->UpdateRect.h = (unsigned short)(y1 - td->UpdateRect.y);
    }
    td->Updates.push_back(r);
    td->SetStatus(ImTextureStatus_WantUpdates);
}

struct Box { int x, y, w, h; };

/* Where a drawing lies in BODY, down to the picture's bottom edge: the others' go on past it. */
Box body_box(int d)
{
    const PhonePic &p = g_art.pic[d];
    Box b = { kAxis * g_art.z + p.x, int(ph_geom(g_art.cover / PH_COVERS)[d].hinge * g_art.z + .5f) + p.y, p.w, p.h };
    b.h = ImMin(b.h, kBodyH * g_art.z - b.y);
    return b;
}
bool inside(const Box &b, int w, int h) { return b.x >= 0 && b.y >= 0 && b.h > 0 && b.x + b.w <= w && b.y + b.h <= h; }

void body_put(int d)
{
    static Box last;
    if (g_body_pic == d && g_body_cover == g_art.cover) return;
    const int W = g_body.td->Width, H = g_body.td->Height;
    uint8_t *px = (uint8_t *)g_body.td->Pixels;
    const Box b = body_box(d);
    if (!inside(b, W, H)) return;
    if (g_body_pic >= 0) {
        for (int y = 0; y < last.h; y++) memset(px + (size_t(last.y + y) * W + last.x) * 4, 0, size_t(last.w) * 4);
        tex_changed(g_body, last.x, last.y, last.w, last.h);
    }
    const uint8_t *src = __atomic_load_n(&g_art.px[g_art.first[d]], __ATOMIC_ACQUIRE);
    uint8_t *dst = px + (size_t(b.y) * W + b.x) * 4;
    if (src)
        for (int y = 0; y < b.h; y++) memcpy(dst + size_t(y) * W * 4, src + size_t(y) * b.w * 4, size_t(b.w) * 4);
    else {
        PhonePic p = g_art.pic[d];
        p.h = b.h;                              /* no further than it shows */
        phone_pic_decode(&p, dst, size_t(W) * 4);
    }
    tex_changed(g_body, b.x, b.y, b.w, b.h);
    last = b;
    g_body_pic = d;
    g_body_cover = g_art.cover;
}

/* How large SMALL is made: room for any shell's keys, so a change of shell
 * keeps it. The tallest is the watch's at 2: its drawings are rounded up to
 * whole rows there, and take 262 to its 256 and a bit at 3. */
constexpr int kSmallW = 56, kSmallH = 270;

void small_size(int *w, int *h)
{
    *w = 1; *h = 0;
    for (int k = 0; k < kSmall; k++) {
        const PhonePic &p = g_art.pic[P_KEY_L + k];
        g_small_y[k] = *h;
        *w = ImMax(*w, p.w);
        *h += p.h + 1;
    }
}

void small_put()
{
    if (g_small_cover == g_art.cover) return;
    int w, h;
    small_size(&w, &h);
    if (w > g_small.td->Width || h > g_small.td->Height) {
        fprintf(stderr, "[PHONE] cover %d at %dx: its keys and charms take %dx%d, the texture has %dx%d: not drawn right\n",
                g_art.cover, g_art.z, w, h, g_small.td->Width, g_small.td->Height);
        g_small_cover = g_art.cover;                /* once is enough */
        return;
    }
    memset(g_small.td->Pixels, 0, size_t(g_small.td->Width) * g_small.td->Height * 4);
    for (int k = 0; k < kSmall; k++)
        phone_pic_decode(&g_art.pic[P_KEY_L + k], (uint8_t *)g_small.td->Pixels + size_t(g_small_y[k]) * g_small.td->Width * 4,
                         size_t(g_small.td->Width) * 4);
    tex_changed(g_small, 0, 0, g_small.td->Width, g_small.td->Height);
    g_small_cover = g_art.cover;
}

/* A display's picture, each pixel m by m, its last row and column run on
 * by one so the sampler has the same colour to lean on past the edge. */
void screen_put(const uint8_t *rgb, int w, int h, int m)
{
    const int W = g_screen.td->Width, H = g_screen.td->Height;
    uint8_t *px = (uint8_t *)g_screen.td->Pixels;
    const int ow = ImMin(w * m + 1, W), oh = ImMin(h * m + 1, H);
    for (int y = 0; y < oh; y++) {
        uint8_t *d = px + size_t(y) * W * 4;
        if (y % m && y < h * m) { memcpy(d, d - size_t(W) * 4, size_t(ow) * 4); continue; }
        const uint8_t *s = rgb + size_t(ImMin(y / m, h - 1)) * w * 3;
        for (int x = 0; x < ow; x++, d += 4) {
            const uint8_t *c = s + ImMin(x / m, w - 1) * 3;
            d[0] = c[0]; d[1] = c[1]; d[2] = c[2]; d[3] = 255;
        }
    }
    tex_changed(g_screen, 0, 0, ow, oh);
}

/* ---- drawing ---------------------------------------------------------------------------- */

void quad(ImDrawList *dl, ImTextureRef tex, const Box &b, float sx, float sy, int tw, int th, float x, float y, float k, ImU32 col)
{
    dl->AddImage(tex, ImVec2(x, y), ImVec2(x + b.w * k, y + b.h * k), ImVec2((b.x + sx) / tw, (b.y + sy) / th),
                 ImVec2((b.x + sx + b.w) / tw, (b.y + sy + b.h) / th), col);
}

/* A display on a leaning lid: in eighths, set out by the corners' weights,
 * since ImGui's quads have no perspective of their own. */
void display(ImDrawList *dl, const float c[4][3], float ax, float hy, float u, int w, int h, int m)
{
    const ImTextureRef tex = g_screen.td->GetTexRef();
    const float tu = float(w * m) / g_screen.td->Width, tv = float(h * m) / g_screen.td->Height;
    if (c[0][2] == c[1][2] && c[0][2] == c[2][2] && c[0][1] == c[1][1] && c[0][0] == c[3][0]) {
        dl->AddImage(tex, ImVec2(ax + c[0][0] * u, hy + c[0][1] * u), ImVec2(ax + c[2][0] * u, hy + c[2][1] * u),
                     ImVec2(0, 0), ImVec2(tu, tv));
        return;
    }
    constexpr int N = 8;
    ImVec2 p[N + 1][N + 1];
    /* The picture's place at a corner's share is even in uv/w, not in uv. */
    for (int j = 0; j <= N; j++)
        for (int i = 0; i <= N; i++) {
            const float s = float(i) / N, t = float(j) / N;
            const float b[4] = { (1 - s) * (1 - t) / c[0][2], s * (1 - t) / c[1][2], s * t / c[2][2], (1 - s) * t / c[3][2] };
            const float q = b[0] + b[1] + b[2] + b[3];
            float x = 0, y = 0;
            for (int k = 0; k < 4; k++) { x += b[k] * c[k][0]; y += b[k] * c[k][1]; }
            p[j][i] = ImVec2(ax + x / q * u, hy + y / q * u);
        }
    dl->PushTexture(tex);
    for (int j = 0; j < N; j++)
        for (int i = 0; i < N; i++) {
            const float u0 = tu * i / N, u1 = tu * (i + 1) / N, v0 = tv * j / N, v1 = tv * (j + 1) / N;
            dl->PrimReserve(6, 4);
            dl->PrimQuadUV(p[j][i], p[j][i + 1], p[j + 1][i + 1], p[j + 1][i],
                           ImVec2(u0, v0), ImVec2(u1, v0), ImVec2(u1, v1), ImVec2(u0, v1), IM_COL32_WHITE);
        }
    dl->PopTexture();
}

/* The charm on its cord: four links leaning from one swing to the
 * other, out of the ring on the phone's corner (which is in the drawings,
 * and stays with no charm on), and the charm turned about its top bead. */
constexpr float kLink = 2.3f;
void charm(ImDrawList *dl, const PhGeom &g, const PhFrame &f, float ax, float hy, float u)
{
    static const float pivot[2][PH_CHARM_NONE][2] = {
        { { 24.7f, 4.5f }, { 21.7f, 4.5f }, { 29.7f, 4.5f }, { 29.7f, 4.5f } },
        { { 35.1f, 5.7f }, { 30.1f, 5.7f }, { 43.1f, 5.7f }, { 43.1f, 5.7f } } };
    const int which = dk_menu_phone_charm();
    if (which < 0 || which >= PH_CHARM_NONE) return;
    const PhonePic &p = g_art.pic[P_CHARM + which];
    const float k = u / g_art.z, rad = float(IM_PI) / 180, a1 = f.cord * rad, a2 = f.charm * rad, s = g.cord[2];
    ImVec2 c[5];
    c[0] = ImVec2(ax + g.cord[0] * u, hy + g.cord[1] * u);
    for (int i = 0; i < 4; i++) {
        const float a = a1 + (a2 - a1) * i / 3;
        c[i + 1] = ImVec2(c[i].x + sinf(a) * kLink * s * u, c[i].y + cosf(a) * kLink * s * u);
    }
    /* (points, count, colour, thickness): the order both ImGui copies in
     * the tree take. The old (colour, flags, thickness) order is deleted in
     * the Switch's copy, and in Android's it read 0 as the thickness. */
    dl->AddPolyline(c, 5, IM_COL32(12, 12, 18, 255), 3.4f * u);
    dl->AddPolyline(c, 5, IM_COL32(34, 35, 44, 255), 1.6f * u);
    const float *pv = pivot[g_art.z > 2][which], sn = sinf(a2), cs = cosf(a2);
    ImVec2 q[4];
    for (int i = 0; i < 4; i++) {
        const float dx = ((i == 1 || i == 2 ? p.w : 0) - pv[0]) * k, dy = ((i >= 2 ? p.h : 0) - pv[1]) * k;
        q[i] = ImVec2(c[4].x + dx * cs + dy * sn, c[4].y - dx * sn + dy * cs);
    }
    const float W = float(g_small.td->Width), H = float(g_small.td->Height), y = float(g_small_y[4 + which]);
    dl->AddImageQuad(g_small.td->GetTexRef(), q[0], q[1], q[2], q[3], ImVec2(0, y / H), ImVec2(p.w / W, y / H),
                     ImVec2(p.w / W, (y + p.h) / H), ImVec2(0, (y + p.h) / H));
}

}  // namespace

/* How large it is and where it stands: the one place to change either.
 * u is output pixels to a phone pixel, ax the hinge axis across the screen,
 * run the furthest left and right that can be. It stands on the bottom edge,
 * where its drawings are cut, so where it stands is a place across: the one
 * the player gave it, part of the way along the run and always full size, or
 * below 0 the corner, or what is free beside the touch controls. */
static void place_it(const DkPhonePlace &at, float part, int *u, float *ax, float run[2])
{
    *u = ImMax(1, int(at.h + .5f) / kTall);
    if (part < 0 && at.controls > 0) {
        const float gap = at.x + at.w / 2 - kSkater * at.h - at.controls;
        while (*u > 2 && kWide * *u > gap) --*u;
    }
    run[0] = at.x + float(kHome * *u);
    run[1] = ImMax(run[0], at.x + at.w - float(kHome * *u));
    *ax = floorf((part >= 0 ? run[0] + part * (run[1] - run[0]) : at.controls > 0 ? at.controls + float(kSide * *u) : run[0]) + .5f);
}

/* Put back where it starts, it slides there, on whole pixels. Whatever else
 * moves it (a finger, the keys, another size) is at once. */
static float glide(float ax, int u)
{
    static float from, now;
    static double t0 = -1;
    static int last_u;
    if (g_fresh || u != last_u) t0 = -1;
    else if (g_glide) { from = now; t0 = g_now; }
    g_fresh = g_glide = false;
    last_u = u;
    if (t0 >= 0) {
        const float t = float((g_now - t0) / kGlide);
        if (t >= 0 && t < 1) return now = floorf(from + (ax - from) * t * t * (3 - 2 * t) + .5f);
        t0 = -1;
    }
    return now = ax;
}

/* What PLACE's page asked for this frame. */
static void place_step(const PhFrame *f)
{
    const int touch = dk_phone_controls() > 0;
    if (f->slide != 0 && g_run[1] > g_run[0]) {
        const float was = dk_menu_phone_place(touch);
        dk_menu_phone_place_set(touch, ImClamp((was >= 0 ? was : dk_phone_place_now()) + f->slide * float(g_u) / (g_run[1] - g_run[0]), 0.f, 1.f));
    }
    if (f->settle & PH_PLACE_RESET) { dk_menu_phone_place_set(touch, -1); g_glide = true; }
    if (f->settle & PH_PLACE_KEEP) dk_menu_phone_place_keep();
}

/* ---- a frame ------------------------------------------------------------------------------ */

/* ---- the log: a player's log should answer for the phone too ------------------------ */

double g_open_at;
int g_keys, g_touches;                          /* while it was up */

void log_open(double now)
{
    g_open_at = now;
    g_keys = g_touches = 0;
    const PhHost *h = dk_menu_phone_host();
    const char *c = h && h->sw_text ? h->sw_text(PH_SW_COVER) : nullptr, *k = h && h->sw_text ? h->sw_text(PH_SW_CHARM) : nullptr;
    const int touch = dk_phone_controls() > 0;
    const float part = dk_menu_phone_place(touch);
    char where[48];
    snprintf(where, sizeof where, "moved to %.1f%% across%s", double(part) * 100, touch ? ", touch controls up" : "");
    fprintf(stderr, "[PHONE] opened: cover %s, charm %s, %s%s\n", c ? c : "?", k ? k : "?",
            dk_menu_phone_shell() == PH_SHELL_RADIO ? "the radio, " : dk_menu_phone_shell() == PH_SHELL_WATCH ? "the watch, " : "",
            part >= 0 ? where : touch ? "beside the touch controls" : "in the corner");
}

void log_shut(double now, const char *why)
{
    fprintf(stderr, "[PHONE] shut after %.1f s by %s (%d keys, %d touches)\n", now - g_open_at, why, g_keys, g_touches);
}

/* What it holds, once everything it keeps for a cover and size is there. */
void log_memory()
{
    static const void *said;
    static int said_m;
    if (said == g_art.pack && said_m == g_tex_m) return;
    size_t px = 0, tex = 0;
    int n = 0;
    for (int i = 0; i < PH_D_COUNT; i++)
        if (g_art.first[i] != i) n++;
        else if (__atomic_load_n(&g_art.px[i], __ATOMIC_ACQUIRE)) { px += size_t(g_art.pic[i].w) * g_art.pic[i].h * 4; n++; }
    if (n < PH_D_COUNT) return;                 /* still unpacking */
    const Tex *const all[] = { &g_body, &g_small, &g_screen };
    for (const Tex *t : all) if (t->td) tex += size_t(t->td->Width) * t->td->Height * 4;
    said = g_art.pack;
    said_m = g_tex_m;
    fprintf(stderr, "[PHONE] cover %d at %dx: %.1f MB of drawings unpacked, %.1f MB of textures, here and again on the GPU\n",
            g_art.cover, g_art.z, double(px) / 1048576., double(tex) / 1048576.);
}

int dk_phone_tick(void)
{
    static double last_t;
    static float last_hp;
    static int last_race;
    static time_t last_s = -1;
    const PhHost *h = dk_menu_phone_host();
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    const double now = double(ts.tv_sec) + double(ts.tv_nsec) / 1e9, dt = now - last_t;
    last_t = g_now = now;
    int was_up = ph_is_up(&g_phone);
    const char *why = nullptr;                 /* what shut it, for the log */
    /* The Encore menu, or anything else that stopped the overlay, was in
     * between: come back shut. */
    if (!g_begun || dt > .25 || dt < 0) {
        if (was_up) { log_shut(now, "the overlay stopped, as for the Encore menu"); was_up = 0; }
        ph_init(&g_phone, g_begun ? ph_last_app(&g_phone) : -1);
        dk_menu_phone_place_keep();             /* PLACE's page may have been open */
        g_begun = true;
    }

    int spray = 0;
    g_in.on = dk_menu_phone_on();
    g_in.shell = dk_menu_phone_shell();
    if (!g_in.on && !g_frame) return 0;
    g_in.in_play = xbox_phone_in_play && xbox_phone_in_play();
    g_in.press = g_press;
    g_in.presses = xbox_phone_pad_poll ? xbox_phone_pad_poll(&g_in.held, g_press, int(sizeof g_press), &spray) : 0;
    g_in.hit = spray;
    if (spray) why = "a spray";
    g_keys += g_in.presses;
    if (__atomic_exchange_n(&g_button, 0, __ATOMIC_ACQ_REL)) {
        if (ph_is_up(&g_phone)) { ph_shut(&g_phone); if (!why) why = "the PHONE button"; }
        else if (g_in.presses < int(sizeof g_press)) g_press[g_in.presses++] = PH_UP;
    }
    {
        Finger fs[32];
        pthread_mutex_lock(&g_mu);
        const int n = g_fingers;
        memcpy(fs, g_finger, sizeof(Finger) * size_t(n));
        g_fingers = 0;
        pthread_mutex_unlock(&g_mu);
        for (int i = 0; i < n; i++) g_touches += fs[i].what == PH_TOUCH_DOWN;
        for (int i = 0; i < n && g_px > 0; i++)
            ph_touch(&g_phone, h, (fs[i].x - g_axis_x) / g_px, (fs[i].y - g_axis_y) / (g_px * g_aspect), fs[i].what);
    }
    if (xbox_hud_read) {
        int show[3] = { 0, 0, 0 }, cans, cap, boost;
        float hp = 0, speed;
        xbox_hud_read(show, &hp, &cans, &cap, &speed, &boost);
        if (show[0] && hp < last_hp - .001f) { g_in.hit = 1; why = "a hit"; }
        last_hp = show[0] ? hp : 0;
    }
    if (xbox_hud_read_race) {
        int st = 0, sr = 0, pl, lp, lps;
        float t;
        xbox_hud_read_race(&st, &t, &sr, &pl, &lp, &lps);
        if ((st || sr) && !last_race) { g_in.hit = 1; why = "a race or a clock"; }   /* one begins */
        last_race = st || sr;
    }
    g_in.area = xbox_hud_area && xbox_hud_area(g_area, sizeof g_area) ? g_area : "";
    {
        char title[192];
        const unsigned s = xbox_now_playing_last ? xbox_now_playing_last(title, sizeof title) : 0;
        if (s) { g_in.track_serial = s; snprintf(g_title, sizeof g_title, "%s", title); }
        g_in.track = g_title;
    }
    const time_t wall = time(nullptr);
    if (wall != last_s) {
        last_s = wall;
        if (const struct tm *t = localtime(&wall)) {
            g_in.hour = t->tm_hour; g_in.minute = t->tm_min; g_in.wday = t->tm_wday; g_in.mday = t->tm_mday;
        }
    }
    g_in.goal = xbox_phone_goal && xbox_phone_goal(g_goal, sizeof g_goal) ? g_goal : "";
    if (xbox_hud_read_tags) {           /* standby's spots count: the HUD tile's own read, so the two never disagree */
        int show = 0, done = 0, total = 0, left = 0;
        float pulse = -1.0f;
        xbox_hud_read_tags(&show, &done, &total, &left, &pulse);
        g_in.tags_show = show; g_in.tags_done = done; g_in.tags_total = total;
    }
    g_frame = ph_step(&g_phone, h, &g_in, float(dt));
    if (g_frame->drawing < 0) g_fresh = true;
    place_step(g_frame);
    if (ph_is_up(&g_phone) != was_up) {
        if (!was_up) log_open(now);
        else {
            static const char *const out[] = { "play stopped", "play stopped", "a cutscene", "one of the game's menus" };
            const int o = !g_in.in_play && xbox_phone_out_why ? xbox_phone_out_why() & 3 : 0;
            log_shut(now, !g_in.on ? "switched off" : !g_in.in_play ? out[o] : why ? why : "the player");
        }
    }
    if (g_frame->tones && encore_phone_tone && dk_menu_phone_sounds())
        for (int i = 0; i < 32; i++) if (g_frame->tones >> i & 1) encore_phone_tone(i);
    __atomic_store_n(&g_up, ph_is_up(&g_phone), __ATOMIC_RELEASE);
    if (!ph_is_up(&g_phone)) where_put(g_in.on && g_in.in_play ? 1 : 0, 0, 0, 0, 0);
    if (!g_in.on && g_frame->drawing < 0) {
        /* Turned off: nothing kept. */
        art_drop();
        const bool a = tex_drop(g_body), b = tex_drop(g_small), c = tex_drop(g_screen);
        if (!(a && b && c)) return 1;
        g_body_pic = g_small_cover = -1;
        g_frame = nullptr;
        return 0;
    }
    /* Unpack ahead of the first opening. */
    if (g_tex_z) art_take(look_now(), g_tex_z);
    return !g_tex_z || g_frame->drawing >= 0;
}

extern "C" int dk_phone_is_up(void) { return __atomic_load_n(&g_up, __ATOMIC_ACQUIRE); }

int dk_phone_span(float *x0, float *x1)
{
    const bool up = g_frame && g_frame->drawing >= 0 && g_span[1] > g_span[0];
    *x0 = up ? g_span[0] : 0;
    *x1 = up ? g_span[1] : 0;
    return up;
}

void dk_phone_finger(float fx, float fy, int what)
{
    pthread_mutex_lock(&g_mu);
    if (what == PH_TOUCH_MOVE && g_fingers && g_finger[g_fingers - 1].what == PH_TOUCH_MOVE)
        g_finger[g_fingers - 1] = { fx, fy, what };      /* only the newest place matters */
    else if (g_fingers < int(sizeof g_finger / sizeof g_finger[0])) g_finger[g_fingers++] = { fx, fy, what };
    pthread_mutex_unlock(&g_mu);
}

void dk_phone_set_controls(float fx) { __atomic_store(&g_controls, &fx, __ATOMIC_RELEASE); }
float dk_phone_controls(void) { float v; __atomic_load(&g_controls, &v, __ATOMIC_ACQUIRE); return v; }
float dk_phone_place_now(void) { return g_at; }
void dk_phone_button(void) { __atomic_store_n(&g_button, 1, __ATOMIC_RELEASE); }

int dk_phone_where(float box[4])
{
    pthread_mutex_lock(&g_mu);
    memcpy(box, g_box, sizeof g_box);
    const int s = g_where;
    pthread_mutex_unlock(&g_mu);
    return s;
}

void dk_phone_draw(ImDrawList *dl, const DkPhonePlace &at, int fb_w, int fb_h)
{
    if (!g_frame || !(at.h > 0) || !(at.w > 0)) return;
    int u;
    float ax;
    place_it(at, dk_menu_phone_place(at.controls > 0), &u, &ax, g_run);
    g_u = u;
    g_at = g_run[1] > g_run[0] ? ImClamp((ax - g_run[0]) / (g_run[1] - g_run[0]), 0.f, 1.f) : -1;
    const bool sided = dk_menu_phone_shell() != PH_SHELL_PHONE;     /* it has buttons on its side */
    /* Where it is going, not where it is on the way: the HUD's pieces move once. */
    g_span[0] = ax - float(kSide * u);
    g_span[1] = ax + float((sided || dk_menu_phone_charm() < PH_CHARM_NONE ? kButtons : kSide) * u);
    ax = glide(ax, u);
    const int z = u > 2 ? 3 : 2, m = ImMin(u, 4);
    if (z != g_tex_z || m != g_tex_m) {
        /* A new size (docked, undocked): out with the old ones first, as
         * the renderer has few places for textures. */
        const bool a = tex_drop(g_body), b = tex_drop(g_small), c = tex_drop(g_screen);
        if (!(a && b && c)) return;
        g_tex_z = z;
        g_tex_m = m;
        g_body_pic = g_small_cover = -1;
        g_shown_serial = 0;
    }
    const PhFrame &f = *g_frame;
    if (!art_take(look_now(), z) || f.drawing < 0) return;
    if (!g_body.td) {
        tex_make(g_body, kBodyW * z, kBodyH * z);
        tex_make(g_small, kSmallW * z, kSmallH * z);
        tex_make(g_screen, PH_LCD_W * m, PH_LCD_H * m);
        g_body_pic = g_small_cover = -1;
        g_shown_serial = 0;
    }
    body_put(f.drawing);
    if (g_body_pic != f.drawing) return;
    small_put();
    log_memory();
    if ((f.screen || f.outer)) {
        const unsigned s = f.screen ? f.screen_serial : f.outer_serial;
        if (s != g_shown_serial || g_shown_outer != (f.outer != 0)) {
            if (f.screen) screen_put(&g_phone.lcd.px[0][0][0], PH_LCD_W, PH_LCD_H, m);
            else screen_put(&g_phone.out.px[0][0][0], PH_OUT_W, PH_OUT_H, m);
            g_shown_serial = s;
            g_shown_outer = f.outer != 0;
        }
    }

    const PhGeom &g = ph_geom(g_art.cover / PH_COVERS)[f.drawing];
    const float U = float(u), k = U / z, bottom = floorf(at.y + at.h + .5f);
    const float top = bottom - 360 * U, hy = top + g.hinge * U;
    const Box b = body_box(f.drawing);
    const int W = g_body.td->Width, H = g_body.td->Height;
    const float bx = ax - kAxis * U + b.x * k, by = top + b.y * k;
    g_axis_x = ax / fb_w;
    g_axis_y = (top + 298 * U) / fb_h;
    g_px = U / fb_w;
    g_aspect = float(fb_w) / fb_h;
    if (ph_is_up(&g_phone)) where_put(2, (ax - 82 * U) / fb_w, (top + 74 * U) / fb_h, (ax + float(sided ? kButtons : 82) * U) / fb_w, bottom / fb_h);
    dl->PushClipRect(ImVec2(at.x, at.y), ImVec2(at.x + at.w, at.y + at.h));
    quad(dl, g_body.td->GetTexRef(), b, 0, 0, W, H, bx - 5 * U, by + 4 * U, k, IM_COL32(0, 0, 0, 115));
    if (g.charm_behind) charm(dl, g, f, ax, hy, U);
    quad(dl, g_body.td->GetTexRef(), b, 0, 0, W, H, bx, by, k, IM_COL32_WHITE);
    if (f.key && f.drawing == PH_D_REST) {
        const int i = f.key == PH_LEFT ? 0 : f.key == PH_RIGHT ? 1 : f.key == PH_UP ? 2 : 3;
        const PhonePic &p = g_art.pic[P_KEY_L + i];
        const Box q = { 0, g_small_y[i], p.w, p.h };
        quad(dl, g_small.td->GetTexRef(), q, 0, 0, g_small.td->Width, g_small.td->Height, ax + p.x * k, hy + p.y * k, k, IM_COL32_WHITE);
    }
    if (f.outer) display(dl, g.oc, ax, hy, U, PH_OUT_W, PH_OUT_H, m);
    if (f.screen) display(dl, g.sc, ax, hy, U, PH_LCD_W, PH_LCD_H, m);
    if (!g.charm_behind) charm(dl, g, f, ax, hy, U);
    dl->PopClipRect();
}
