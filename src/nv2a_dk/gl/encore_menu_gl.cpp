/*
 * encore_menu_gl.cpp -- hosts JSRF Encore's settings menu on Android
 * and on Windows.
 *
 * The menu itself is the Switch's: its core (nv2a_dk_menu.c: the
 * pages, rows, settings files and the music, map and cheat state
 * machines) and its Dear ImGui front-end (nv2a_dk_menu_imgui.cpp: the
 * Graffiti look and the Deck and Classic HUDs).
 * Both talk to their renderer through nv2a_dk_ui.h; on the Switch that
 * is nv2a_dk.c, here it is this file, over nv2a_gl's GL context
 * (GL ES on Android, desktop GL on Windows).
 *
 *   - Rendering: Dear ImGui's own OpenGL 3 backend (third_party/imgui),
 *     drawn into the window's framebuffer just before the swap.
 *   - Placement: on Android, docked to the right side, the game
 *     visible beside it (dk_ui_menu_panel), the way Phantom Tracks'
 *     Android menu sits; on Windows the panel sits as it does on the
 *     Switch (centred, 86% of the frame), the big screen's layout.
 *   - Input: the pad reaches the core through xinput_device.c, as on the
 *     Switch; the finger comes from the activity (encore_menu_touch) and
 *     is queued, every down, move and up, for the front-end (dk_ui_pointer_events).
 *   - Renderer settings the GL renderer has no counterpart for (the
 *     Switch's dynamic scale and its GPU diagnostics) answer "off" and
 *     ignore requests; Android leaves their rows out by name
 *     (nv2a_dk_menu.c, pages_for_android).
 */
#include <atomic>
#include "../../platform/encore_env.h" /* item 15: readers go through the overlay (Review 3) */
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

#include <SDL.h>
#if !defined(_WIN32)
/* Android's GL ES headers; on Windows the ImGui backend below carries
 * its own desktop GL loader, and nothing in this file calls GL itself. */
#include <GLES3/gl3.h>
#endif

#include "imgui.h"
#include "imgui_impl_opengl3.h"

#include "encore_menu_gl.h"
#include "../nv2a_dk_imgui_dk.h"
extern "C" {
#include "nv2a_dk_ui.h"
#include "nv2a_dk_menu.h"
#include "nv2a_dk_menu_state.h"
}

extern "C" {
void nv2a_dk_menu_draw(void);
void dk_imgui_menu_back(void);
void xbox_music_mix_select(int mix) __attribute__((weak));
int  nv_window_pref_show_fps(void) __attribute__((weak));
/* The GL renderer's own state for the rows that share it (nv2a_gl.c). */
void nv2a_gl_set_fps_cap(int fps) __attribute__((weak));
void nv2a_gl_set_show_fps(int on) __attribute__((weak));
unsigned nv2a_gl_draws(void) __attribute__((weak));
void nv2a_set_smaa(int on) __attribute__((weak));
/* The picture treatments' steps (src/nv2a_gl/nv2a_post.c). */
int  nv2a_post_crt(void) __attribute__((weak));
int  nv2a_post_vig(void) __attribute__((weak));
int  nv2a_post_aa(void) __attribute__((weak));
int  nv2a_post_sharp(void) __attribute__((weak));
void nv2a_post_set_crt(int step) __attribute__((weak));
void nv2a_post_set_vig(int step) __attribute__((weak));
void nv2a_post_set_aa(int step) __attribute__((weak));
void nv2a_post_set_sharp(int step) __attribute__((weak));
}

namespace {

SDL_Window *g_win;
std::atomic<int> g_fb_w{0}, g_fb_h{0};
std::atomic<unsigned> g_frames{0};
int g_pic[4];
std::atomic<int> g_fps_on{-1};
char g_dir[1024];

/* The finger: fractions of the screen, packed so a reader sees one
 * consistent sample. */
/* The finger, as a queue of every down, move and up the activity saw,
 * in order and timed, drained by the menu at the top of each frame. A
 * single "where is it now" sample lost any tap that went down and up
 * between two frames. Moves next to each other are merged (only the
 * last matters between a down and an up); 256 is far more than a frame
 * ever gathers. */
struct TouchEv { float x, y; int down; double t; };
std::mutex g_tmu;
std::vector<TouchEv> g_tq;

}  // namespace

/* ── The front-end's backend (nv2a_dk_imgui_dk.h on the Switch) ─────── */

/* The shader dialect the ImGui backend is started with: GL ES on
 * Android, desktop core on Windows, whose renderer context is GL 3.3
 * core (src/menu's OV_GLSL makes the same choice for the GL menu). */
#if defined(_WIN32)
#define DK_GL_GLSL "#version 330 core"
#else
#define DK_GL_GLSL "#version 300 es"
#endif

static bool g_gl_ready = false;  // the backend's shader and buffers exist

bool dk_imgui_backend_init(void)
{
    if (!ImGui_ImplOpenGL3_Init(DK_GL_GLSL)) {
        fprintf(stderr, "[MENU] Encore menu: the GL backend did not start\n");
        return false;
    }
    /* The backend makes its shader and its vertex and index buffers
     * in ImGui_ImplOpenGL3_NewFrame, which this menu never calls (the
     * shared front-end has no backend NewFrame hook, deko3d needs
     * none). Without them every draw ran with buffer 0 bound, so the
     * GLES driver read ImGui's index offsets as client pointers and
     * crashed on the first menu frame. Make them here, on the thread
     * and context that draws the menu, and keep the menu shut if they
     * cannot be made. */
    if (!ImGui_ImplOpenGL3_CreateDeviceObjects()) {
        fprintf(stderr, "[MENU] Encore menu: the GL shader or buffers could not be made; menu off\n");
        ImGui_ImplOpenGL3_Shutdown();
        return false;
    }
    g_gl_ready = true;
#if defined(_WIN32)
    ImGui::GetIO().BackendPlatformName = "jsrf_windows";
#else
    ImGui::GetIO().BackendPlatformName = "jsrf_android";
#endif
    ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_IsTouchScreen;
    return true;
}

void dk_imgui_render(ImDrawData *d, int, int)
{
    if (!g_gl_ready) return;
    ImGui_ImplOpenGL3_RenderDrawData(d);
}


/* ── A piece that fades as one picture (nv2a_dk_imgui_dk.h, DkKeep) ────
 * What the picture holds, copied into a texture of its own size. The copy
 * reads whatever the menu is being drawn into, and the texture is made from
 * it too, so it has the picture's own format. The functions come through SDL:
 * on Windows nothing else in this file has any. */
namespace {
constexpr unsigned K_TEXTURE_2D = 0x0DE1, K_RGB = 0x1907, K_NEAREST = 0x2600, K_MAG = 0x2800, K_MIN = 0x2801,
                   K_WRAP_S = 0x2802, K_WRAP_T = 0x2803, K_CLAMP = 0x812F, K_READ_FB = 0x8CA8,
                   K_READ_BOUND = 0x8CAA, K_DRAW_BOUND = 0x8CA6, K_TEX_BOUND = 0x8069;
#if defined(_WIN32)
#define KEEP_CALL __stdcall
#else
#define KEEP_CALL
#endif
struct KeepGL {
    void (KEEP_CALL *GenTextures)(int, unsigned *);
    void (KEEP_CALL *BindTexture)(unsigned, unsigned);
    void (KEEP_CALL *TexParameteri)(unsigned, unsigned, int);
    void (KEEP_CALL *CopyTexImage2D)(unsigned, int, unsigned, int, int, int, int, int);
    void (KEEP_CALL *CopyTexSubImage2D)(unsigned, int, int, int, int, int, int, int);
    void (KEEP_CALL *GetIntegerv)(unsigned, int *);
    unsigned (KEEP_CALL *GetError)(void);
    void (KEEP_CALL *BindFramebuffer)(unsigned, unsigned);
} k_gl;
unsigned g_keep[DK_KEEP_LEVELS];
int g_keep_w[DK_KEEP_LEVELS], g_keep_h[DK_KEEP_LEVELS], g_keep_state;     /* 1 there, -1 can't */

template <class F> bool keep_get(F &f, const char *name)
{
    f = reinterpret_cast<F>(SDL_GL_GetProcAddress(name));
    return f != nullptr;
}

/* Copies read from where the menu is drawn to, whatever the game's renderer
 * last read from. */
struct KeepRead {
    int was = 0, to = 0;
    KeepRead()
    {
        k_gl.GetIntegerv(K_READ_BOUND, &was);
        k_gl.GetIntegerv(K_DRAW_BOUND, &to);
        if (was != to) k_gl.BindFramebuffer(K_READ_FB, unsigned(to));
    }
    ~KeepRead() { if (was != to) k_gl.BindFramebuffer(K_READ_FB, unsigned(was)); }
};
}  // namespace

int dk_imgui_keep_room(int levels, int w, int h)
{
    int i;
    if (!g_gl_ready || g_keep_state < 0 || w <= 0 || h <= 0) return 0;
    if (!g_keep_state) {
        g_keep_state = keep_get(k_gl.GenTextures, "glGenTextures") && keep_get(k_gl.BindTexture, "glBindTexture")
                && keep_get(k_gl.TexParameteri, "glTexParameteri") && keep_get(k_gl.CopyTexImage2D, "glCopyTexImage2D")
                && keep_get(k_gl.CopyTexSubImage2D, "glCopyTexSubImage2D") && keep_get(k_gl.GetIntegerv, "glGetIntegerv")
                && keep_get(k_gl.GetError, "glGetError") && keep_get(k_gl.BindFramebuffer, "glBindFramebuffer") ? 1 : -1;
        if (g_keep_state < 0) {
            fprintf(stderr, "[MENU] no way to copy the picture here: the HUD's pieces fade shape by shape\n");
            return 0;
        }
    }
    for (i = 0; i < levels && i < DK_KEEP_LEVELS; i++) {
        unsigned e = 0;
        int had = 0, n;
        if (g_keep[i] && g_keep_w[i] == w && g_keep_h[i] == h) continue;
        KeepRead from;
        k_gl.GetIntegerv(K_TEX_BOUND, &had);
        for (n = 0; n < 16 && k_gl.GetError(); n++) {}
        if (!g_keep[i]) k_gl.GenTextures(1, &g_keep[i]);
        k_gl.BindTexture(K_TEXTURE_2D, g_keep[i]);
        k_gl.TexParameteri(K_TEXTURE_2D, K_MIN, int(K_NEAREST));
        k_gl.TexParameteri(K_TEXTURE_2D, K_MAG, int(K_NEAREST));
        k_gl.TexParameteri(K_TEXTURE_2D, K_WRAP_S, int(K_CLAMP));
        k_gl.TexParameteri(K_TEXTURE_2D, K_WRAP_T, int(K_CLAMP));
        k_gl.CopyTexImage2D(K_TEXTURE_2D, 0, K_RGB, 0, 0, w, h, 0);
        e = k_gl.GetError();
        k_gl.BindTexture(K_TEXTURE_2D, unsigned(had));
        if (e) {
            fprintf(stderr, "[MENU] the picture can't be copied (%dx%d, GL error 0x%x): the HUD's pieces fade shape by shape\n", w, h, e);
            g_keep_state = -1;
            return 0;
        }
        g_keep_w[i] = w;
        g_keep_h[i] = h;
    }
    return i;
}

/* The backend puts the texture each command wants in place itself, in unit 0,
 * the one it leaves active. */
void dk_imgui_keep(const ImDrawList *, const ImDrawCmd *cmd)
{
    const DkKeep *k = static_cast<const DkKeep *>(cmd->UserCallbackData);
    const int i = k->level, h = g_keep_h[i];
    int x0 = k->x0 > 0 ? k->x0 : 0, y0 = k->y0 > 0 ? k->y0 : 0;
    int x1 = k->x1 < g_keep_w[i] ? k->x1 : g_keep_w[i], y1 = k->y1 < h ? k->y1 : h;
    if (x1 <= x0 || y1 <= y0) return;
    KeepRead from;
    k_gl.BindTexture(K_TEXTURE_2D, g_keep[i]);
    k_gl.CopyTexSubImage2D(K_TEXTURE_2D, 0, x0, h - y1, x0, h - y1, x1 - x0, y1 - y0);
}

unsigned long long dk_imgui_keep_tex(int level, bool *bottom_up)
{
    *bottom_up = true;
    return g_keep[level];
}

/* ── Host hooks for the front-end (weak there) ─────────────────────── */

static std::atomic<int> g_want_back{0};  // the phone's Back, for the draw thread

extern "C" void dk_ui_menu_panel(int fb_w, int fb_h, float *x, float *y, float *w, float *h)
{
#if defined(__ANDROID__)
    /* Phantom Tracks' side panel: flush to the right edge, the full
     * height, a little over half the width (62% since Dec 21, 2026:
     * the owner asked for the menu out a bit further, so its bottom
     * panes sit clear of the frame's cut corner; never narrower
     * than the menu's own layout needs), the game left of it under
     * a scrim. Upright, the panel takes the whole screen. */
    if (fb_w <= fb_h) {
        *x = 0.0f; *y = 0.0f; *w = float(fb_w); *h = float(fb_h);
        return;
    }
    float pw = fb_w * 0.62f;
    if (pw < fb_h * 0.95f) pw = fb_h * 0.95f;
    if (pw > float(fb_w)) pw = float(fb_w);
    *w = pw;
    *h = float(fb_h);
    *x = float(fb_w) - pw;
    *y = 0.0f;
#else
    /* Every non-Android host gets the Switch's arrangement: the
     * front-end's own default when no host places the panel (the
     * Switch provides no hook) -- centred, 86% of the frame each
     * way. The side dock above is the phone's answer to a small
     * screen; a desktop has the big screen, as the Switch does. */
    *w = fb_w * 0.86f;
    *h = fb_h * 0.86f;
    *x = (fb_w - *w) * 0.5f;
    *y = (fb_h - *h) * 0.5f;
#endif
}

/* The touch panel's manners (Phantom Tracks' GameMenu): a scrim over
 * the game, tabs and a close button that answer a tap, a footer that
 * talks to a finger, not a pad, while no controller is connected. */
/* 1 only where the menu really is a touch screen's side panel:
 * Android. On Windows the front-end takes its pad-screen path, as
 * on the Switch (which has no such hook): the standard scale step,
 * the thin scrollbar, no tap-outside-to-close and a footer that
 * talks to a pad. The hook steers layout only; the phone has its
 * own front-end and is untouched by it. */
extern "C" int dk_ui_touch_overlay(void)
{
#if defined(__ANDROID__)
    return 1;
#else
    return 0;
#endif
}

/* The touch panel's scale step, sized for a finger: the menu's 17 px
 * body type lands near 15 dp on the phone's own screen (Android's
 * reading size), so a row is a thumb's height. The display's density
 * comes from SDL (Android's densityDpi / 160), corrected for a drawable
 * that is smaller than the screen. Never under the old 1.5 step, and
 * never so big that the panel's header, tabs, rows and footer stop
 * fitting the height (about 470 menu pixels at u = 1). */
extern "C" float dk_ui_touch_scale(int fb_w, int fb_h)
{
#if !defined(__ANDROID__)
    (void)fb_w;
    return fb_h >= 1000 ? 1.5f : 1.0f;  /* the front-end's standard step */
#else
    static float density = -1.0f;
    static int screen_short = 0;
    if (density < 0.0f) {
        float ddpi = 0.0f;
        density = 0.0f;
        if (SDL_GetDisplayDPI(0, &ddpi, nullptr, nullptr) == 0 && ddpi > 0.0f) density = ddpi / 160.0f;
        SDL_DisplayMode m;
        if (SDL_GetDesktopDisplayMode(0, &m) == 0) screen_short = m.w < m.h ? m.w : m.h;
    }
    const int fb_short = fb_w < fb_h ? fb_w : fb_h;
    float u = fb_short >= 1000 ? 1.5f : 1.0f;
    if (density > 0.0f) {
        float d = density;
        if (screen_short > 0 && fb_short > 0) d *= float(fb_short) / float(screen_short);
        /* The type at 18 dp (it is 17 design pixels), so a row with
         * its touch padding is about 40 dp and a row and its gap
         * about 48 dp, a finger's width (0.2.8: 15 dp before was too
         * small to hit). */
        const float want = d * 18.0f / 17.0f;
        if (want > u) u = want;
    }
    /* Never so large that the short side holds less than 370 design
     * pixels (about five rows under the tabs on a phone held flat). */
    const float fit = float(fb_short) / 370.0f;
    if (u > fit) u = fit;
    if (u < 1.0f) u = 1.0f;
    return u;
#endif
}

static std::atomic<int> g_pad_seen{0};
extern "C" int dk_ui_pad_connected(void) { return g_pad_seen.load(std::memory_order_relaxed); }

#if defined(_WIN32) && defined(XBOXRECOMP_WIN_GL)
/* A key pressed this run, watched in xbox_MenuEvent below: on the
 * desktop the keyboard is the other half of the input, and the menu
 * core asks after it the way it asks after the pad (the BUTTONS rows
 * stay live for a keyboard-only player). This front end also serves
 * Android, where there is no keyboard to speak of, so the answer
 * exists only on the Windows build and the core's weak question goes
 * unanswered there. */
static std::atomic<int> g_key_seen{0};
extern "C" int dk_ui_keyboard_present(void) { return g_key_seen.load(std::memory_order_relaxed); }
#endif

/* The menu's side of the queue: up to max events, oldest first, in
 * framebuffer pixels with their time in seconds; how many were taken. */
extern "C" int dk_ui_pointer_events(float *x, float *y, int *down, double *t, int max)
{
    std::lock_guard<std::mutex> lk(g_tmu);
    const int n = int(g_tq.size()) < max ? int(g_tq.size()) : max;
    const float w = float(g_fb_w.load()), h = float(g_fb_h.load());
    for (int i = 0; i < n; i++) {
        x[i] = g_tq[i].x * w;
        y[i] = g_tq[i].y * h;
        down[i] = g_tq[i].down;
        t[i] = g_tq[i].t;
    }
    g_tq.erase(g_tq.begin(), g_tq.begin() + n);
    return n;
}

extern "C" void encore_menu_touch(float fx, float fy, int down)
{
    const double t = double(SDL_GetPerformanceCounter()) / double(SDL_GetPerformanceFrequency());
    std::lock_guard<std::mutex> lk(g_tmu);
    /* A move after a move: keep only the newer one. */
    if (down && g_tq.size() >= 2 && g_tq.back().down && g_tq[g_tq.size() - 2].down) {
        g_tq.back() = TouchEv{fx, fy, 1, t};
        return;
    }
    if (g_tq.size() >= 256) g_tq.erase(g_tq.begin());
    g_tq.push_back(TouchEv{fx, fy, down ? 1 : 0, t});
}

#if defined(_WIN32) && defined(XBOXRECOMP_WIN_GL)
/* The desktop mouse, for the menu: xbox_MenuEvent queues every move,
 * press and wheel step while the menu is open, and the front-end
 * drains the queue at the top of each menu frame (dk_ui_mouse_events
 * below) -- the finger's arrangement over again, so the thread that
 * pumps SDL's events and the thread that draws the menu never share
 * ImGui's state. Positions are framebuffer pixels; a wheel event's x
 * and y are the wheel's own steps, across and up. The kinds are the
 * front-end's (nv2a_dk_menu_imgui.cpp, feed_mouse), mirrored here. */
enum {
    DK_MOUSE_MOVE = 0,
    DK_MOUSE_LEFT_DOWN,
    DK_MOUSE_LEFT_UP,
    DK_MOUSE_RIGHT_DOWN,
    DK_MOUSE_WHEEL,
    DK_MOUSE_RESET,
};
struct MouseEv { float x, y; int kind; };
std::mutex g_mmu;
std::vector<MouseEv> g_mq;

static void menu_mouse_push(float x, float y, int kind)
{
    std::lock_guard<std::mutex> lk(g_mmu);
    /* A move after a move keeps only the newer one, as the finger's
     * queue does; wheel steps add up instead of replacing. */
    if ((kind == DK_MOUSE_MOVE || kind == DK_MOUSE_WHEEL) && !g_mq.empty()
        && g_mq.back().kind == kind) {
        if (kind == DK_MOUSE_MOVE) g_mq.back() = MouseEv{x, y, kind};
        else { g_mq.back().x += x; g_mq.back().y += y; }
        return;
    }
    if (g_mq.size() >= 256) g_mq.erase(g_mq.begin());
    g_mq.push_back(MouseEv{x, y, kind});
}

/* Window coordinates to the framebuffer's: the drawable can be a
 * different size from the window (a scaled display). */
static void menu_mouse_xy(int wx, int wy, float *fx, float *fy)
{
    int ww = 0, wh = 0;
    if (g_win) SDL_GetWindowSize(g_win, &ww, &wh);
    *fx = ww > 0 ? float(wx) * float(g_fb_w.load()) / float(ww) : float(wx);
    *fy = wh > 0 ? float(wy) * float(g_fb_h.load()) / float(wh) : float(wy);
}

/* The front-end's side of the queue: up to max events, oldest first;
 * how many were taken. Defined only where the mouse is the menu's
 * (the Windows GL build): the front-end's weak hook stays unanswered
 * on Android, and every mouse manner there stays off. */
extern "C" int dk_ui_mouse_events(float *x, float *y, int *kind, int max)
{
    std::lock_guard<std::mutex> lk(g_mmu);
    const int n = int(g_mq.size()) < max ? int(g_mq.size()) : max;
    for (int i = 0; i < n; i++) {
        x[i] = g_mq[i].x;
        y[i] = g_mq[i].y;
        kind[i] = g_mq[i].kind;
    }
    g_mq.erase(g_mq.begin(), g_mq.begin() + n);
    return n;
}
#endif

extern "C" void encore_menu_set_pic_rect(int x, int y, int w, int h)
{
    g_pic[0] = x; g_pic[1] = y; g_pic[2] = w; g_pic[3] = h;
}

/* ── nv2a_dk_ui.h over the GL renderer ─────────────────────────────── */

extern "C" {

int  dk_ui_fb_w(void) { return g_fb_w.load(); }
int  dk_ui_fb_h(void) { return g_fb_h.load(); }
void dk_ui_pic_rect(int *r)
{
    if (g_pic[2] > 0 && g_pic[3] > 0) { memcpy(r, g_pic, sizeof g_pic); return; }
    r[0] = 0; r[1] = 0; r[2] = g_fb_w.load(); r[3] = g_fb_h.load();
}

int         dk_ui_scale_choice(void) { return 0; }
float       dk_ui_scale_fixed(void) { return -1.0f; }
/* The scale this run draws at (RECOMP_GL_SCALE, which the launcher sets
 * from the settings file), for the INFO page. */
const char *dk_ui_scale_name(void)
{
    static char name[8];
    const char *e = encore_env_get("RECOMP_GL_SCALE");
    int v = e ? atoi(e) : 1;
    snprintf(name, sizeof name, "%dX", v < 1 ? 1 : v);
    return name;
}
int         dk_ui_fps_state(void)
{
    int v = g_fps_on.load();
    if (v < 0) v = nv_window_pref_show_fps ? nv_window_pref_show_fps() : 0;
    return v;
}
/* The counter's two extras, as on the Switch: off unless options.txt
 * says show_fps_ms=1 / show_fps_drw=1 (the launcher maps those to these
 * variables), set live by the rows. */
static std::atomic<int> g_fps_ms{-1}, g_fps_drw{-1};
static int env_on(const char *v) { const char *e = getenv(v); return e && atoi(e) != 0; }
int         dk_ui_fps_ms_state(void)
{
    int v = g_fps_ms.load();
    if (v < 0) { v = env_on("RECOMP_DK_FPS_MS"); g_fps_ms.store(v); }
    return v;
}
int         dk_ui_fps_drw_state(void)
{
    int v = g_fps_drw.load();
    if (v < 0) { v = env_on("RECOMP_DK_FPS_DRW"); g_fps_drw.store(v); }
    return v;
}
int         dk_ui_aniso_index(void) { return 4; }
/* Post-processing: the Switch's four picture treatments, the same steps
 * and the same options.txt lines (RECOMP_DK_POST_*). The pass is the GL
 * renderer's own (src/nv2a_gl/nv2a_post.c): it draws the game's frame
 * through the filters in place of the window's blit, before the menu and
 * the HUD overlay, and holds the steps; the rows read and set them there. */
int         dk_ui_post_crt(void) { return nv2a_post_crt ? nv2a_post_crt() : 0; }
void        dk_ui_set_post_crt(int v) { if (nv2a_post_set_crt) nv2a_post_set_crt(v); }
int         dk_ui_post_vig(void) { return nv2a_post_vig ? nv2a_post_vig() : 0; }
void        dk_ui_set_post_vig(int v) { if (nv2a_post_set_vig) nv2a_post_set_vig(v); }
int         dk_ui_post_aa(void) { return nv2a_post_aa ? nv2a_post_aa() : 0; }
void        dk_ui_set_post_aa(int v) { if (nv2a_post_set_aa) nv2a_post_set_aa(v); }
int         dk_ui_post_sharp(void) { return nv2a_post_sharp ? nv2a_post_sharp() : 0; }
void        dk_ui_set_post_sharp(int v) { if (nv2a_post_set_sharp) nv2a_post_set_sharp(v); }
unsigned    dk_ui_frames(void) { return g_frames.load(); }
unsigned    dk_ui_draws(void) { return nv2a_gl_draws ? nv2a_gl_draws() : 0; }

/* The folder the settings file sits in (JSRF_SETTINGS_FILE, which the
 * activity sets), with its slash. */
const char *dk_ui_data_dir(void)
{
    if (!g_dir[0]) {
        const char *f = getenv("JSRF_SETTINGS_FILE");
        if (f && *f) {
            snprintf(g_dir, sizeof g_dir, "%s", f);
            char *slash = strrchr(g_dir, '/');
            if (slash) slash[1] = '\0';
            else g_dir[0] = '\0';
        }
        if (!g_dir[0]) snprintf(g_dir, sizeof g_dir, "./");
    }
    return g_dir;
}

void dk_ui_request_scale(int) {}
void dk_ui_request_fps(int on)
{
    g_fps_on.store(on ? 1 : 0);
    if (nv2a_gl_set_show_fps) nv2a_gl_set_show_fps(on);   // the counter itself, and show_fps= in the settings
}
void dk_ui_request_fps_ms(int on) { g_fps_ms.store(on ? 1 : 0); }
void dk_ui_request_fps_drw(int on) { g_fps_drw.store(on ? 1 : 0); }
void dk_ui_request_music(int mix)
{
    if (mix >= 0 && mix <= 18 && xbox_music_mix_select) xbox_music_mix_select(mix);
}
void dk_ui_request_fps_cap(int fps) { if (nv2a_gl_set_fps_cap) nv2a_gl_set_fps_cap(fps); }
int  dk_ui_gpu_slow_ms(void) { return -1; }
void dk_ui_request_gpu_slow_ms(int) {}
int  dk_ui_hitch_ms(void) { return 0; }
void dk_ui_request_hitch_ms(int) {}
int  dk_ui_tex_every(void) { return 0; }
void dk_ui_request_tex_every(int) {}
int  dk_ui_nodraw(void) { return 0; }
void dk_ui_request_nodraw(int) {}
int  dk_ui_trace(void) { return 0; }
void dk_ui_request_trace(int) {}
int  dk_ui_at_prove(void) { return 0; }
void dk_ui_request_at_prove(int) {}
/* The see-through fix is the DK renderer's; the GL renderer has no
 * single state point the mechanism maps onto (39ebfa9 says so), so
 * this pair only holds the row's value for the menu and the options
 * store: seeded from RECOMP_DK_SEETHRU, off by default as the fix
 * ships, and the request latch overrides it live. */
static std::atomic<int> g_seethru{-1};
int  dk_ui_seethru(void)
{
    int v = g_seethru.load();
    if (v < 0) { const char *e = getenv("RECOMP_DK_SEETHRU"); v = e && *e == '1'; g_seethru.store(v); }
    return v;
}
void dk_ui_request_seethru(int on) { g_seethru.store(on ? 1 : 0); }
int  dk_ui_ez_test(void) { return 0; }
void dk_ui_request_ez_test(int) {}

/* ── The frame counter ─────────────────────────────────────────────────
 * nv2a_gl hands over "N fps" twice a second (xbox_MenuCorner) when the
 * counter is on; the Switch's two extras are added here: the longest
 * frame since the last line (FRAME TIME), and the game's draws per frame
 * (DRAWS). The ImGui overlay draws the line in the picture's corner. */
namespace corner {
std::mutex mu;
char line[96];
Uint64 last_ns, worst_ns;    // the frame gaps, measured at each present
unsigned last_frames, last_draws;
}

static void corner_tick(void)
{
    Uint64 now = SDL_GetPerformanceCounter();
    if (corner::last_ns) {
        Uint64 gap = now - corner::last_ns;
        if (gap > corner::worst_ns) corner::worst_ns = gap;
    }
    corner::last_ns = now;
}

/* ── menu_sdl.h's entry points, for nv2a_gl.c ──────────────────────── */

int xbox_MenuInit(SDL_Window *window, void *, const char *gpu, const char *gl)
{
    g_win = window;
    fprintf(stderr, "[MENU] Encore menu on GL (%s, %s)\n", gpu ? gpu : "?", gl ? gl : "?");
    return 1;
}

/* The pad's toggle, defined below; the Windows menu key calls it. */
void encore_menu_request_toggle(void);

int xbox_MenuEvent(const SDL_Event *ev)
{
#if defined(_WIN32) && defined(XBOXRECOMP_WIN_GL)
    /* Every key event passes here on its way to the window's key
     * state, so this is where "a keyboard is in" is learned. */
    if (ev->type == SDL_KEYDOWN) g_key_seen.store(1, std::memory_order_relaxed);
#endif
#if defined(_WIN32)
    /* The desktop's menu key: F1, the key the GL window menu opens
     * with (src/menu/menu_sdl.cpp). The toggle is applied on the
     * draw thread, like the pad's. */
    if (ev->type == SDL_KEYDOWN && !ev->key.repeat
        && ev->key.keysym.scancode == SDL_SCANCODE_F1) {
        encore_menu_request_toggle();
        return 1;
    }
#endif
#if defined(_WIN32) && defined(XBOXRECOMP_WIN_GL)
    /* The desktop mouse is the menu's while it is open: every move,
     * press and wheel step is queued for the front-end and eaten
     * here, so none of it reaches the game. (While the menu is up
     * the pointer is free besides: mouse look stands down, and the
     * pump's motion case only counts a captured pointer.) With the
     * menu shut, mouse events are not the menu's at all and fall
     * through untouched. */
    if (xbox_MenuIsOpen() > 0) {
        float fx, fy;
        switch (ev->type) {
        case SDL_MOUSEMOTION:
            menu_mouse_xy(ev->motion.x, ev->motion.y, &fx, &fy);
            menu_mouse_push(fx, fy, DK_MOUSE_MOVE);
            return 1;
        case SDL_MOUSEBUTTONDOWN:
        case SDL_MOUSEBUTTONUP:
            if (ev->button.button == SDL_BUTTON_LEFT) {
                menu_mouse_xy(ev->button.x, ev->button.y, &fx, &fy);
                menu_mouse_push(fx, fy, ev->type == SDL_MOUSEBUTTONDOWN
                                            ? DK_MOUSE_LEFT_DOWN : DK_MOUSE_LEFT_UP);
                return 1;
            }
            if (ev->button.button == SDL_BUTTON_RIGHT) {
                /* The press is the menu's Back (the front-end spends
                 * it so); the release is eaten with it, so a right
                 * click arrives as one whole gesture and nothing
                 * below ever sees half of it. */
                if (ev->type == SDL_MOUSEBUTTONDOWN) {
                    menu_mouse_xy(ev->button.x, ev->button.y, &fx, &fy);
                    menu_mouse_push(fx, fy, DK_MOUSE_RIGHT_DOWN);
                }
                return 1;
            }
            break;
        case SDL_MOUSEWHEEL: {
            float wx = ev->wheel.preciseX != 0.0f ? ev->wheel.preciseX : float(ev->wheel.x);
            float wy = ev->wheel.preciseY != 0.0f ? ev->wheel.preciseY : float(ev->wheel.y);
            if (ev->wheel.direction == SDL_MOUSEWHEEL_FLIPPED) { wx = -wx; wy = -wy; }
            menu_mouse_push(wx, wy, DK_MOUSE_WHEEL);
            return 1;
        }
        default:
            break;
        }
    }
    /* Focus lost with a button held delivers no release: the queue
     * is told to lift everything, and the front-end sorts its mouse
     * state out at the next menu frame. */
    if (ev->type == SDL_WINDOWEVENT && ev->window.event == SDL_WINDOWEVENT_FOCUS_LOST
        && xbox_MenuIsOpen() > 0)
        menu_mouse_push(0.0f, 0.0f, DK_MOUSE_RESET);
#endif
    /* The phone's Back: opens the menu in game, shuts it when open. */
    if ((ev->type == SDL_KEYDOWN || ev->type == SDL_KEYUP)
        && (ev->key.keysym.scancode == SDL_SCANCODE_AC_BACK || ev->key.keysym.sym == SDLK_AC_BACK)) {
        /* Handed to the thread that draws the menu (it owns the
         * menu's state), where it opens a closed menu and otherwise
         * steps back: a choice list first, then a dialog, then the
         * menu itself, as Phantom Tracks' back() does. */
        if (ev->type == SDL_KEYDOWN && !ev->key.repeat)
            g_want_back.store(1, std::memory_order_release);
        return 1;
    }
#if !(defined(_WIN32) && defined(XBOXRECOMP_WIN_GL))
    /* While it is open, the keyboard is the menu's. */
    if (xbox_MenuIsOpen() > 0 && (ev->type == SDL_KEYDOWN || ev->type == SDL_KEYUP))
        return 1;
#endif
    /* On the Windows GL build the keys are NOT swallowed while the menu
     * is open: the window's key state is polled (nv_window_keys), and
     * eating the events would freeze it at whatever was held when the
     * menu opened, so the menu's own keyboard latch (menu_pad_latch in
     * xinput_device.c) would read stale keys. The game cannot see them
     * either way -- while the menu is open the input layer hands it a
     * silent pad. */
    return 0;
}

void xbox_MenuFrame(void) {}

/* Opening or closing from the activity's thread (the on-screen gear):
 * applied here, on the thread that draws the menu and owns its state,
 * since opening scans the custom tracks and seeds the pages. */
static std::atomic<int> g_want_open{-1};
void encore_menu_request_open(int on) { g_want_open.store(on ? 1 : 0, std::memory_order_release); }
/* The pad's menu button (xinput_device.c's menu_button_tick, polled on
 * the game's thread): a toggle, applied here like the gear's. */
static std::atomic<int> g_want_toggle{0};
void encore_menu_request_toggle(void) { g_want_toggle.store(1, std::memory_order_release); }

void xbox_MenuDraw(void)
{
    int want = g_want_open.exchange(-1, std::memory_order_acq_rel);
    if (want >= 0 && want != xbox_MenuIsOpen()) xbox_MenuSetOpen(want);
    if (g_want_toggle.exchange(0, std::memory_order_acq_rel)) xbox_MenuSetOpen(!xbox_MenuIsOpen());
    if (g_want_back.exchange(0, std::memory_order_acq_rel)) {
        if (!xbox_MenuIsOpen()) xbox_MenuSetOpen(1);
        else dk_imgui_menu_back();
    }
#if defined(_WIN32) && defined(XBOXRECOMP_WIN_GL)
    /* The cursor is the player's while the menu is up, and the
     * game's again when it shuts: mouse look already stands down on
     * an open menu (sdl_mouse_sync in nv2a_gl.c), and the pointer it
     * frees is shown here; on a shut it goes back to the window's
     * own rule (shown, unless the window is full screen, where the
     * game keeps it hidden), so closing hands control back exactly
     * as it was. A shut that lands mid-click also queues the mouse
     * a reset: the front-end must not open again believing a button
     * is still held. */
    {
        static int s_was_open = 0, s_cursor = -1;
        const int open = xbox_MenuIsOpen() > 0;
        if (s_was_open && !open) menu_mouse_push(0.0f, 0.0f, DK_MOUSE_RESET);
        s_was_open = open;
        if (g_win) {
            const int fs = (SDL_GetWindowFlags(g_win) & SDL_WINDOW_FULLSCREEN_DESKTOP) != 0;
            const int want = open || !fs;
            if (want != s_cursor) {
                s_cursor = want;
                SDL_ShowCursor(want ? SDL_ENABLE : SDL_DISABLE);
            }
        }
    }
#endif
    /* Whether a controller is in, for the footer; looked at twice a
     * second, not every frame. */
    if ((g_frames.load() & 31u) == 0) {
        int pad = 0;
        for (int i = 0, n = SDL_NumJoysticks(); i < n && !pad; i++)
            pad = SDL_IsGameController(i) ? 1 : 0;
        g_pad_seen.store(pad, std::memory_order_relaxed);
    }
    int w = 0, h = 0;
    if (g_win) SDL_GL_GetDrawableSize(g_win, &w, &h);
    if (w <= 0 || h <= 0) return;
    g_fb_w.store(w);
    g_fb_h.store(h);
    g_frames.fetch_add(1);
    corner_tick();
    /* One-time, on the first draw -- loading-screen time: warm the
     * menu front-end (its ImGui context, the shared font, the
     * backend's shaders), as the Switch's present() does. The GL
     * menu never did, so until the first open the front-end was
     * uninitialised: the overlay drew nothing while the port's
     * catch already held the game's own HUD back, and the HUD was
     * missing from character select on (Handoffs row 798).
     * dk_imgui_menu_warm is itself guarded; this latch only keeps
     * the call out of every later frame. */
    static int s_menu_warmed;
    if (!s_menu_warmed) {
        s_menu_warmed = 1;
        dk_imgui_menu_warm();
    }
    nv2a_dk_menu_draw();
}

void xbox_MenuBusy(const char *, int, int) {}
void xbox_MenuCorner(const char *text)
{
    char buf[96];
    buf[0] = 0;
    if (text && *text) {
        size_t n = (size_t)snprintf(buf, sizeof buf, "%s", text);
        if (dk_ui_fps_ms_state() && n < sizeof buf) {
            double ms = (double)corner::worst_ns * 1000.0 / (double)SDL_GetPerformanceFrequency();
            n += (size_t)snprintf(buf + n, sizeof buf - n, "  %.1f MS", ms);
        }
        if (dk_ui_fps_drw_state() && n < sizeof buf) {
            unsigned f = g_frames.load(), d = nv2a_gl_draws ? nv2a_gl_draws() : 0;
            unsigned df = f - corner::last_frames, dd = d - corner::last_draws;
            snprintf(buf + n, sizeof buf - n, "  %u DRAWS", df ? dd / df : 0u);
            corner::last_frames = f;
            corner::last_draws = d;
        }
    }
    corner::worst_ns = 0;
    std::lock_guard<std::mutex> lk(corner::mu);
    memcpy(corner::line, buf, sizeof buf);
}

/* For the overlay (nv2a_dk_menu_imgui.cpp): the counter's line, empty
 * when the counter is off. */
int dk_ui_corner_text(char *out, size_t cap)
{
    if (!out || !cap) return 0;
    std::lock_guard<std::mutex> lk(corner::mu);
    snprintf(out, cap, "%s", corner::line);
    return out[0] != 0;
}

}  // extern "C"
