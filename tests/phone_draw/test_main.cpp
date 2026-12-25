/* The Encore phone as the overlay draws it (src/nv2a_dk/dk_phone_imgui.cpp),
 * on a computer: real Dear ImGui, a stand-in game, and a small rasteriser in
 * place of the GPU that fills triangles with the linear sampler and the blend
 * the two backends use. */
#include "dk_phone_imgui.h"
#include "dk_phone.h"
#include "dk_phone_geom.h"
#include "imgui.h"
#include "imgui_internal.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <initializer_list>
#include <time.h>
#include <vector>

static int fails, checks;
#define CHECK(x) do { checks++; if (!(x)) { fails++; printf("%s:%d: %s\n", __func__, __LINE__, #x); } } while (0)

/* ---- the game ---- */
static int g_on = 1, g_cover, g_charm, g_play = 1, g_sounds = 1;
static unsigned g_tones;
static std::vector<unsigned char> g_keys;
static unsigned g_serial = 1;
static const char *track(int) { return "Fly Like a Butterfly"; }
static int n47(void) { return 47; }
static int minus1(void) { return -1; }
static void nop(void) {}
static void nopi(int) {}
static int one(void) { return 1; }
static const char *sw(int s) { return s == PH_SW_COVER ? "PEARL" : s == PH_SW_VOLUME ? "80" : "ON"; }
static void swn(int s) { if (s == PH_SW_COVER) g_cover = (g_cover + 1) & 3; }
static const PhHost host = { n47, track, minus1, nopi, nop, nop, n47, track, nopi, 0, 0, 0, 0, 0, 0, one, n47, track, minus1, nopi, sw, swn, nop, "0.2.34" };
extern "C" {
const PhHost *dk_menu_phone_host(void) { return &host; }
int dk_menu_phone_on(void) { return g_on; }
int dk_menu_phone_cover(void) { return g_cover; }
int dk_menu_phone_charm(void) { return g_charm; }
int dk_menu_phone_sounds(void) { return g_sounds; }
void encore_phone_tone(int k) { g_tones |= 1u << k; }
int xbox_phone_goal(char *o, size_t n) { snprintf(o, n, "Find Combo by the bus station."); return 1; }
unsigned xbox_now_playing_last(char *t, size_t tn) { snprintf(t, tn, "Fly Like a Butterfly"); return g_serial; }
int xbox_phone_in_play(void) { return g_play; }
static int g_out = 1, g_spray;
int xbox_phone_out_why(void) { return g_out; }
int xbox_phone_pad_poll(unsigned *held, unsigned char *press, int cap, int *spray)
{
    int n = 0;
    while (n < cap && !g_keys.empty()) { press[n++] = g_keys.front(); g_keys.erase(g_keys.begin()); }
    *held = 0; *spray = g_spray; g_spray = 0;
    return n;
}
}
/* The clock the phone goes by: a sixtieth a frame. */
static double g_now = 100;
extern "C" int __wrap_clock_gettime(clockid_t, struct timespec *ts)
{ ts->tv_sec = time_t(g_now); ts->tv_nsec = long((g_now - double(ts->tv_sec)) * 1e9); return 0; }
extern "C" time_t __wrap_time(time_t *) { return 1798148820; }
extern "C" struct tm *__wrap_localtime(const time_t *)
{ static struct tm t; t.tm_hour = 21; t.tm_min = 47; t.tm_wday = 4; t.tm_mday = 24; return &t; }

/* ---- the renderer ---- */
struct Img { int w, h; std::vector<uint8_t> px; };
static std::vector<Img *> g_gpu(1, nullptr);
static int g_up_bytes, g_live, g_live_max;
static void textures()
{
    for (ImTextureData *t : ImGui::GetPlatformIO().Textures) {
        if (t->Status == ImTextureStatus_WantDestroy && t->UnusedFrames > 0) {
            delete g_gpu[size_t(t->TexID)]; g_gpu[size_t(t->TexID)] = nullptr; g_live--;
            t->SetTexID(ImTextureID_Invalid); t->SetStatus(ImTextureStatus_Destroyed);
        } else if (t->Status == ImTextureStatus_WantCreate) {
            g_gpu.push_back(new Img{ t->Width, t->Height, std::vector<uint8_t>((uint8_t *)t->Pixels, (uint8_t *)t->Pixels + t->Width * t->Height * 4) });
            t->SetTexID(ImTextureID(g_gpu.size() - 1)); t->SetStatus(ImTextureStatus_OK);
            if (++g_live > g_live_max) g_live_max = g_live;
        } else if (t->Status == ImTextureStatus_WantUpdates) {
            /* only the boxes asked for, as the GL backend does */
            Img *g = g_gpu[size_t(t->TexID)];
            for (ImTextureRect &r : t->Updates) {
                CHECK(r.x + r.w <= t->Width && r.y + r.h <= t->Height);
                for (int y = r.y; y < r.y + r.h; y++) memcpy(&g->px[size_t(y * g->w + r.x) * 4], (uint8_t *)t->GetPixelsAt(r.x, y), size_t(r.w) * 4);
                g_up_bytes += r.w * r.h * 4;
            }
            t->SetStatus(ImTextureStatus_OK);
        }
    }
}
static void sample(const Img *g, float u, float v, float *o)
{
    const float x = u * g->w - .5f, y = v * g->h - .5f, fx = x - floorf(x), fy = y - floorf(y);
    const int x0 = int(floorf(x)), y0 = int(floorf(y));
    for (int k = 0; k < 4; k++) o[k] = 0;
    for (int j = 0; j < 2; j++) for (int i = 0; i < 2; i++) {
        const int X = ImClamp(x0 + i, 0, g->w - 1), Y = ImClamp(y0 + j, 0, g->h - 1);
        const float w = (i ? fx : 1 - fx) * (j ? fy : 1 - fy);
        for (int k = 0; k < 4; k++) o[k] += w * g->px[size_t(Y * g->w + X) * 4 + size_t(k)];
    }
}
static int W, H;
static std::vector<float> g_fb;
static int g_box[4];                               /* only this part of the picture is worked out, when set */
static void raster(ImDrawData *dd)
{
    for (ImDrawList *l : dd->CmdLists) for (ImDrawCmd &c : l->CmdBuffer) {
        const Img *g = g_gpu[size_t(c.GetTexID())];
        for (unsigned e = 0; e < c.ElemCount; e += 3) {
            const ImDrawVert *v[3];
            for (int k = 0; k < 3; k++) v[k] = &l->VtxBuffer[int(c.VtxOffset + l->IdxBuffer[int(c.IdxOffset + e) + k])];
            const float ax = v[0]->pos.x, ay = v[0]->pos.y, bx = v[1]->pos.x, by = v[1]->pos.y, cx = v[2]->pos.x, cy = v[2]->pos.y;
            const float ar = (bx - ax) * (cy - ay) - (cx - ax) * (by - ay);
            if (fabsf(ar) < 1e-6f) continue;
            const int x0 = ImMax(int(floorf(ImMin(ax, ImMin(bx, cx)))), ImMax(g_box[0], int(c.ClipRect.x))), x1 = ImMin(int(ceilf(ImMax(ax, ImMax(bx, cx)))), g_box[2] ? g_box[2] : int(c.ClipRect.z));
            const int y0 = ImMax(int(floorf(ImMin(ay, ImMin(by, cy)))), ImMax(g_box[1], int(c.ClipRect.y))), y1 = ImMin(int(ceilf(ImMax(ay, ImMax(by, cy)))), g_box[3] ? g_box[3] : int(c.ClipRect.w));
            const float *P[3][2] = { { &ax, &ay }, { &bx, &by }, { &cx, &cy } };
            for (int y = y0; y < y1; y++) for (int x = x0; x < x1; x++) {
                float w[3]; bool in = true;
                for (int k = 0; k < 3 && in; k++) {
                    const float *p = P[(k + 1) % 3][0], *q = P[(k + 1) % 3][1], *r = P[(k + 2) % 3][0], *s = P[(k + 2) % 3][1];
                    float d = ((*p - (x + .5f)) * (*s - (y + .5f)) - (*r - (x + .5f)) * (*q - (y + .5f))) / ar;
                    const float dy = (*s - *q) * (ar > 0 ? 1 : -1), dx = (*r - *p) * (ar > 0 ? 1 : -1);
                    if (d < 0 || (d == 0 && !(dy < 0 || (dy == 0 && dx > 0)))) in = false;   /* top left rule */
                    w[k] = d;
                }
                if (!in) continue;
                float t[4], u = 0, vv = 0, col[4] = { 0, 0, 0, 0 };
                for (int k = 0; k < 3; k++) {
                    u += w[k] * v[k]->uv.x; vv += w[k] * v[k]->uv.y;
                    for (int i = 0; i < 4; i++) col[i] += w[k] * float(v[k]->col >> (i * 8) & 255) / 255;
                }
                sample(g, u, vv, t);
                const float a = t[3] / 255 * col[3];
                float *d = &g_fb[size_t(y * W + x) * 3];
                for (int i = 0; i < 3; i++) d[i] = d[i] * (1 - a) + t[i] * col[i] * a;
            }
        }
    }
}
static float g_ctl;
static void frame(bool see = false)
{
    g_now += 1 / 60.0;
    ImGuiIO &io = ImGui::GetIO();
    io.DisplaySize = ImVec2(float(W), float(H));
    if (!dk_phone_tick()) { if (see) for (size_t i = 0; i < g_fb.size(); i++) g_fb[i] = i % 3 == 0 ? 100.f : i % 3 == 1 ? 120.f : 110.f; return; }
    ImGui::NewFrame();
    dk_phone_draw(ImGui::GetBackgroundDrawList(), DkPhonePlace{ 0, 0, float(W), float(H), g_ctl }, W, H);
    ImGui::Render();
    textures();
    if (see) {
        g_fb.resize(size_t(W * H) * 3);
        for (size_t i = size_t(g_box[1] * W) * 3; i < g_fb.size(); i++) g_fb[i] = i % 3 == 0 ? 100.f : i % 3 == 1 ? 120.f : 110.f;
        raster(ImGui::GetDrawData());
    }
}
static void key(int k) { g_keys.push_back((unsigned char)k); }
static void frames(int n) { while (n-- > 0) frame(); }
static void shot(const char *dir, const char *name)
{
    char p[512];
    if (!dir) return;
    snprintf(p, sizeof p, "%s/%s.ppm", dir, name);
    FILE *f = fopen(p, "wb");
    if (!f) return;
    fprintf(f, "P6 %d %d 255\n", W, H);
    for (float v : g_fb) fputc(int(v + .5f), f);
    fclose(f);
}
static const float *at(int x, int y) { return &g_fb[size_t(y * W + x) * 3]; }

/* Every phone pixel of the display is one flat block, in the right place. */
static void screen_sharp(int ax, int u)
{
    int bad = 0;
    for (int y = 0; y < PH_LCD_H; y++) for (int x = 0; x < PH_LCD_W; x++) {
        const int X = ax + (x - 66) * u, Y = H - (360 - 298 + 198 - y) * u;
        const float *a = at(X, Y);
        for (int j = 0; j < u; j++) for (int i = 0; i < u; i++) for (int k = 0; k < 3; k++) bad += fabsf(at(X + i, Y + j)[k] - a[k]) > .6f;
    }
    CHECK(bad == 0);
}

int main(int argc, char **argv)
{
    const char *dir = argc > 1 ? argv[1] : nullptr;
    static const int sizes[][2] = { { 1280, 720 }, { 1920, 1080 }, { 2560, 1440 }, { 2340, 1080 }, { 960, 540 } };
    ImGui::CreateContext();
    ImGui::GetIO().IniFilename = nullptr;
    ImGui::GetIO().BackendFlags |= ImGuiBackendFlags_RendererHasTextures | ImGuiBackendFlags_RendererHasVtxOffset;
    char n[64];
    for (const auto &z : sizes) {
        W = z[0]; H = z[1];
        const int u = H / 330, ax = 99 * u;
        frames(20);                                 /* the old size's textures go */
        CHECK(!dk_phone_on_label());
        key(PH_UP);
        for (int i = 0; i < 30; i++) {
            const bool see = i == 3 || i == 5 || i == 9 || i == 29;
            frame(see);
            if (see && H == 1080 && W == 1920) { snprintf(n, sizeof n, "open%02d", i); shot(dir, n); }
        }
        CHECK(dk_phone_on_label());
        frame(true);
        screen_sharp(ax, u);
        snprintf(n, sizeof n, "rest-%dx%d", W, H); shot(dir, n);
        /* nothing past the phone's own ground */
        { int out = 0; for (int y = 0; y < H; y++) for (int x = 230 * u; x < W; x++) out += fabsf(at(x, y)[0] - 100) > .5f; CHECK(!out); }
        key(PH_RIGHT); frame(); frame(true); snprintf(n, sizeof n, "press-%dx%d", W, H); shot(dir, n);
        frames(40); frame(true); snprintf(n, sizeof n, "menu-%dx%d", W, H); shot(dir, n);
        screen_sharp(ax, u);
        for (int c = 1; c <= 4; c++) { g_cover = c & 3; frames(12); frame(true); if (H == 1080 && W == 1920) { snprintf(n, sizeof n, "cover%d", g_cover); shot(dir, n); } }
        g_charm = PH_CHARM_NONE; frame(true);
        const std::vector<float> bare = g_fb;
        g_box[0] = ax + 78 * u; g_box[1] = H - 62 * u; g_box[2] = ax + 130 * u; g_box[3] = H;
        for (int c = 0; c < PH_CHARM_NONE; c++) {
            int far = 0, some = 0;
            g_charm = c;
            for (int i = 0; i < 24; i++) {          /* swinging, from a press of Down and one of Up */
                if (i == 0) key(PH_DOWN);
                if (i == 12) key(PH_UP);
                frame(true);
                for (int y = H - 62 * u; y < H; y++) for (int x = ax + 78 * u; x < ax + 130 * u; x++)
                    if (fabsf(at(x, y)[0] - bare[size_t(y * W + x) * 3]) > 3) { some++; far = ImMax(far, x - ax); }
            }
            CHECK(some > 0);
            CHECK(far < 116 * u);                   /* it keeps to itself: the skater's side is clear */
            if (H == 1080 && W == 1920) { printf("charm %d reaches %.1f past the hinge's middle\n", c, far / float(u)); }
        }
        memset(g_box, 0, sizeof g_box);
        g_charm = PH_CHARM_CASSETTE;
        g_ctl = .45f * H; frames(30); frame(true); snprintf(n, sizeof n, "touch-%dx%d", W, H); shot(dir, n);
        CHECK(!dk_phone_on_label());
        {   /* past the controls, clear of the skater, and as large as fits */
            float b[4];
            CHECK(dk_phone_where(b) == 2 && b[1] >= 0 && b[3] == 1);
            CHECK(b[0] * W >= g_ctl + u && b[0] * W < g_ctl + 6 * u + 1);
            CHECK(b[2] * W <= W / 2.f - .107f * H || u <= 2);
        }
        g_ctl = 0; frames(30);
        {   /* a finger: the MUSIC row is under the pick, so a tap goes in */
            const float X = float(ax) / W, Y = float(H - (360 - 298 + 198 - 50) * u) / H;
            const int was = g_up_bytes;
            dk_phone_finger(X, Y, PH_TOUCH_DOWN); frame(); dk_phone_finger(X, Y, PH_TOUCH_UP); frames(30); frame(true);
            snprintf(n, sizeof n, "music-%dx%d", W, H); shot(dir, n);
            CHECK(g_up_bytes > was);
        }
        g_play = 0; frames(1); frames(12); CHECK(!dk_phone_on_label()); g_play = 1;
        g_serial++;
        frames(40); frame(true); snprintf(n, sizeof n, "peek-%dx%d", W, H); shot(dir, n); CHECK(dk_phone_on_label());
        frames(120); CHECK(!dk_phone_on_label());
        { const int was = g_up_bytes; frames(60); CHECK(g_up_bytes == was); }   /* shut: no work */
        g_tones = 0; dk_phone_button(); frames(30); CHECK(dk_phone_on_label() && g_tones == 1u << PH_TONE_OPEN);
        g_sounds = 0; g_tones = 0; dk_phone_button(); frames(20); CHECK(!dk_phone_on_label() && !g_tones); g_sounds = 1;
    }
    {   /* the log says when it opened, and what shut it */
        FILE *log = tmpfile();
        fflush(stderr);
        const int was = dup(2);
        dup2(fileno(log), 2);
        for (int why = 0; why < 6; why++) {
            key(PH_UP); frames(60);
            if (why == 0) g_spray = 1;
            if (why == 1 || why == 2) { g_out = why + 1; g_play = 0; }
            if (why == 3) key(PH_LEFT);
            if (why == 4) dk_phone_button();
            if (why == 5) g_now += 5;
            frames(why == 3 ? 40 : 20); g_play = 1; frames(60);
        }
        fflush(stderr);
        dup2(was, 2); close(was);
        static char all[4096];
        rewind(log);
        all[fread(all, 1, sizeof all - 1, log)] = 0;
        fclose(log);
        const char *at = all;
        for (const char *w : { "a spray", "a cutscene", "one of the game's menus", "the player", "the PHONE button", "the overlay stopped" }) {
            const char *o = strstr(at, "[PHONE] opened: cover "), *c = o ? strstr(o, "[PHONE] shut after ") : nullptr;
            const char *e = c ? strchr(c, '\n') : nullptr, *f = c ? strstr(c, w) : nullptr;
            CHECK(f && e && f < e);
            if (!e) break;
            at = e;
        }
    }
    CHECK(g_live_max <= 4);                         /* the font and the phone's three */
    g_on = 0; frames(20);
    CHECK(!dk_phone_tick());
    CHECK(g_live == 1);
    ImGui::DestroyContext();
    for (Img *g : g_gpu) delete g;
    printf("phone_draw: %d checks, %d failed\n", checks, fails);
    return fails != 0;
}
