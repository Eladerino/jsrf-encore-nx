// The settings menu's front-end: Dear ImGui over the deko3d
// backend in nv2a_dk_imgui_dk.cpp, styled to the approved mock-2
// tokens (the menu core's palette: charcoal panel, orange active
// tab and selection, cyan and magenta accents, amber values, flat
// solid colours throughout).
//
// Over that base, the game-assets skin (nv2a_dk_menu_skin.cpp)
// draws JSRF's own art where it serves -- the badge, the game's
// UI font for heads and labels, the panel wash, the spray-can
// cursor, the button tiles -- all of it loaded at runtime from
// the player's own game files. Every skin call site is gated on
// dk_menu_skin_ok(); when the art cannot load, what renders is
// exactly the pre-skin menu described above.
//
// This replaces the hand-drawn menu (rectangles, baked font atlas,
// premultiplied 2D blits) wholesale: that path's image machinery is
// what froze the game on menu open (RUN53-CRASH-AUDIT and
// GLYPH-PATH-AUDIT in the project notes), while everything the rows
// DO was proven sound and stays in the core (nv2a_dk_menu.c), which
// this file only renders and pokes through nv2a_dk_menu_state.h.
//
// Input: the pad bitmask the input thread latches in the core
// (DK_MENU_* bits) is turned into ImGui key events here, on the
// renderer thread, and ImGui's gamepad navigation drives the
// widgets. State changes therefore happen on the renderer thread
// now; the settings stores are plain files and the engine requests
// are the same cross-thread latches the core always used.

#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>

#if defined(__SWITCH__)
#include <switch.h>
#endif

#include "imgui.h"
#include "imgui_internal.h"  // SetFocusID: the nav focus restore (see note_focus)
#include "nv2a_dk_imgui_dk.h"
#include "nv2a_dk_menu.h"
#include "nv2a_dk_menu_skin.h"
#include "nv2a_dk_menu_state.h"
#include "dk_phone.h"
#include "dk_phone_imgui.h"
#include "dk_phone_map.h"
#include "dk_hudkit.h"
#include "dk_hud_test.h"
#include "dk_button_icons.h"
#include "hud_split.h"  /* split screen, as the port reads it (port/hud_split.h) */
#include "ach_card.h"   /* the achievements inlay card (port/ach_card.c) */

/* The achievements runtime's menu-side reads (port/ach_runtime.c),
 * weak like the HUD readers further down: a build without the
 * port's half draws no card and no banner. Declared here, ahead of
 * the anonymous namespace, because the card machinery sits inside
 * it while the other weak readers are declared after it. The soul
 * reader is declared here too for the banner's wait-out; its later
 * declaration below is the same function. */
extern "C" {
__attribute__((weak)) const ach_state *xbox_ach_get_state(void);
__attribute__((weak)) int xbox_ach_banner(int *track, int *summary_count);
__attribute__((weak)) void xbox_ach_banner_done(void);
__attribute__((weak)) const char *xbox_ach_paused_reason(void);
__attribute__((weak)) void xbox_hud_read_soul(int *show, int *number, float *out);
__attribute__((weak)) void xbox_hud_read_soul_live(int *show, float *red, float *alpha, float *scale);
}

#if defined(XBOXRECOMP_DK_MENU)

/* Host hooks for a touch screen (Android, src/nv2a_dk/gl): weak, so
 * the Switch build, which has neither, pays a null check. The panel
 * hook places the menu's window (Android docks it to the right side,
 * the game visible beside it); the pointer hook hands over the finger
 * (position in framebuffer pixels, down 1/0) once a frame. */
extern "C" {
__attribute__((weak)) void dk_ui_menu_panel(int fb_w, int fb_h, float *x, float *y, float *w, float *h);
/* Every down, move and up since the last frame, oldest first, in
 * framebuffer pixels with each one's time in seconds; how many. */
__attribute__((weak)) int  dk_ui_pointer_events(float *x, float *y, int *down, double *t, int max);
/* 1 where the menu is a touch screen's side panel (Phantom Tracks'
 * manners: a scrim, tappable tabs, a close button, a footer for a
 * finger); dk_ui_pad_connected says whether a controller is in. */
__attribute__((weak)) int  dk_ui_touch_overlay(void);
__attribute__((weak)) int  dk_ui_pad_connected(void);
/* A keyboard in, where the build has one (the desktop's front end
 * answers; unanswered on the touch builds). */
__attribute__((weak)) int  dk_ui_keyboard_present(void);
/* The touch panel's scale step, sized for a finger on that screen. */
__attribute__((weak)) float dk_ui_touch_scale(int fb_w, int fb_h);
/* The desktop mouse (the Windows GL host): every move, press and
 * wheel step since the last frame, oldest first, in framebuffer
 * pixels; for a wheel event x and y carry the wheel's own steps.
 * Weak like the finger's hook: the Switch and the phone never answer
 * it, and every mouse manner in this file is gated on its presence,
 * so those builds behave exactly as they did. */
__attribute__((weak)) int  dk_ui_mouse_events(float *x, float *y, int *kind, int max);
}

namespace {

/* The mock-2 palette (the core's COL_* values, as ImGui colours). */
constexpr ImVec4 kPanelBase{0.051f, 0.078f, 0.094f, 0.96f};  // #0D1418, dense over the game
constexpr ImVec4 kPanelTeal{0.000f, 0.302f, 0.329f, 0.96f};  // #004D54 at kPanelBase's alpha:
// the game's own 2D menus sit on this dark teal field (sampled from the VS
// screens in Garage01 -- see the game-assets survey); skin mode only, below.
constexpr ImVec4 kPanelEdge{0.360f, 0.400f, 0.450f, 1.0f};
constexpr ImVec4 kRowsFace{0.039f, 0.067f, 0.086f, 0.78f};   // #0A1116, a layer over the panel
constexpr ImVec4 kRowsEdge{0.192f, 0.259f, 0.302f, 1.0f};   // #31424D
constexpr ImVec4 kHelpFace{0.043f, 0.102f, 0.125f, 0.70f};   // #0B1A20, a lighter layer again
constexpr ImVec4 kModalFace{0.075f, 0.102f, 0.125f, 0.98f};  // #131A20
constexpr ImVec4 kCyan{0.184f, 0.831f, 0.910f, 1.0f};       // #2FD4E8
constexpr ImVec4 kOrange{0.894f, 0.341f, 0.180f, 1.0f};     // #E4572E
constexpr ImVec4 kEncoreYel{1.0f, 230 / 255.0f, 70 / 255.0f, 1.0f}; // #FFE646, the Remade HUD yellow (JSRF Encore title)
constexpr ImVec4 kMagenta{0.914f, 0.227f, 0.549f, 1.0f};    // #E93A8C
constexpr ImVec4 kAmber{1.000f, 0.808f, 0.420f, 1.0f};      // #FFCE6B
constexpr ImVec4 kText{0.929f, 0.945f, 0.953f, 1.0f};       // #EDF1F3
constexpr ImVec4 kTitle{0.957f, 0.969f, 0.973f, 1.0f};      // #F4F7F8
constexpr ImVec4 kHelpBody{0.765f, 0.808f, 0.831f, 1.0f};   // #C3CED4
constexpr ImVec4 kHelpName{1.000f, 0.620f, 0.369f, 1.0f};   // #FF9E5E
constexpr ImVec4 kMuted{0.576f, 0.639f, 0.678f, 1.0f};      // #93A3AD
constexpr ImVec4 kFoot{0.541f, 0.592f, 0.639f, 1.0f};       // #8A97A3
/* Skin-mode lifts of the two quiet greys (build H). On the shipped
 * field the originals are fine, but on the retint's teal
 * (kPanelTeal) kFoot measures ~3.2:1 and kMuted ~3.7:1 -- the
 * footer words and the header subtitle go muddy. The lifts land
 * at ~4.6:1 and ~4.8:1 on the teal. Skin-only use sites: the
 * fallback keeps the shipped values untouched. */
constexpr ImVec4 kFootBright{0.660f, 0.710f, 0.750f, 1.0f};   // #A8B5BF, on teal
constexpr ImVec4 kMutedBright{0.680f, 0.730f, 0.770f, 1.0f};  // #ADBABC, on teal
constexpr ImVec4 kTabText{0.565f, 0.624f, 0.667f, 1.0f};    // #909FAA
constexpr ImVec4 kTabFace{0.078f, 0.122f, 0.153f, 1.0f};    // #141F27
constexpr ImVec4 kInk{0.078f, 0.063f, 0.047f, 1.0f};        // #14100C
constexpr ImVec4 kSelBand{0.043f, 0.239f, 0.278f, 1.0f};    // #0B3D47
constexpr ImVec4 kSelShadow{0.016f, 0.027f, 0.039f, 1.0f};  // #04070A
constexpr ImVec4 kTxtShadow{0.020f, 0.031f, 0.039f, 1.0f};  // #05080A
constexpr ImVec4 kRule{0.220f, 0.094f, 0.165f, 1.0f};       // #38182A
constexpr ImVec4 kChipFace{0.024f, 0.039f, 0.047f, 1.0f};   // #060A0C
constexpr ImVec4 kChipEdge{0.275f, 0.329f, 0.369f, 1.0f};   // #46545E
constexpr ImVec4 kBoxFace{0.039f, 0.059f, 0.071f, 1.0f};    // #0A0F12
constexpr ImVec4 kOffWord{0.471f, 0.514f, 0.553f, 1.0f};    // #78838D
constexpr ImVec4 kDisabled{0.440f, 0.488f, 0.529f, 1.0f};   // #707C87
constexpr ImVec4 kDisEdge{0.220f, 0.259f, 0.294f, 1.0f};    // #38424B
constexpr ImVec4 kActFace{0.114f, 0.157f, 0.184f, 1.0f};    // #1D282F
constexpr ImVec4 kActEdge{0.333f, 0.388f, 0.427f, 1.0f};    // #55636D
constexpr ImVec4 kActDis{0.098f, 0.125f, 0.145f, 1.0f};     // #192025
constexpr ImVec4 kKeyFace{0.110f, 0.149f, 0.176f, 1.0f};    // #1C262D
constexpr ImVec4 kKeyText{0.843f, 0.871f, 0.890f, 1.0f};    // #D7DEE3
constexpr ImVec4 kHazardInk{0.043f, 0.055f, 0.063f, 1.0f};  // #0B0E11
constexpr ImVec4 kWhite{0.980f, 0.990f, 1.000f, 1.0f};
/* State tints on the sister ports' pattern: the accent colour at
 * partial strength over the panel (Dusklight's interactive states
 * are its accent at 20%/40%; SwitchWakerHD's border is its teal at
 * 45%). */
constexpr ImVec4 kBorderGlow{0.184f, 0.831f, 0.910f, 0.35f};   // our cyan, as WakerHD's teal border
constexpr ImVec4 kBtnHover{0.304f, 0.157f, 0.120f, 1.0f};     // kOrange at 30% over kPanelBase
constexpr ImVec4 kCyanDim{0.184f, 0.831f, 0.910f, 0.55f};
constexpr ImVec4 kScrollBg{0.051f, 0.078f, 0.094f, 0.35f};
constexpr ImVec4 kRuleSoft{0.192f, 0.259f, 0.302f, 0.55f};  // kRowsEdge, softened: the footer's hairline

ImU32 u32(ImVec4 c) { return ImGui::ColorConvertFloat4ToU32(c); }

bool g_init = false, g_broken = false;
uint32_t g_prev_buttons = 0;
double g_last_t = 0.0;
int g_page_seen = -1;    // the page the built UI last showed
int g_focus_row = -1;    // last frame's focused row: the band and the help pane
int g_restore_row = -1;  // a focus restore is pending for this row
int g_restore_age = 0;   // frames the pending restore has gone unmet
int g_first_enabled = -1;  // this frame's first enabled row (restore fallback)
bool g_reopen = false;   // the frame stream resumed after a gap: the menu was shut
ImVec2 g_panel_min, g_panel_max;  // the menu window's rect, this frame (touch: tap outside closes)

/* ---- The achievements inlay card: renderer state --------------------
 * The card (port/ach_card.c) draws into its own vertex buffers; this
 * file flushes them and sets the lettering. The runtime side
 * (port/ach_runtime.c) is weak-linked like the HUD readers below:
 * a build without the port's half draws no card and no banner. */
static bool  s_ach_dismissed = false;  // B stepped back to the page's row
static int   s_ach_sel = 0;            // the selected track, 0..39 (its side shows)
static int   s_ban_phase = 0;          // 0 idle, 1 slide in, 2 hold, 3 out
static float s_ban_t = 0.0f;
static int   s_ban_idx = -1;           // track index, or -2 for the summary
static int   s_ban_count = 0;
static float s_ban_reel = 0.0f;
static void ach_card_frame(int fb_w, int fb_h);
static bool ach_card_up(int page);
static const ach_state *ach_live(void);
int g_choice_row = -1;   // the row whose choice popup is open or opening
bool g_choice_fresh = false;
ImVec2 g_choice_anchor;
float g_choice_w = 0.0f;

/* ── The choice list's preview plate ─────────────────────────────
 * The GRAFFITI lists show the design they are talking about (the
 * core's dk_menu_choice_preview): one ImGui user texture, the
 * phone front-end's own pattern (dk_phone_imgui.cpp), re-uploaded
 * only when the focused item's picture changes. The pixels arrive
 * premultiplied and are straightened on the way in, as ImGui
 * blends straight alpha. While a design is still being read, or
 * there is none to read, nothing is uploaded and nothing drawn --
 * the popup only reserves the strip. */
static ImTextureData *g_pv_td = nullptr;
static int g_pv_idle = 0;                /* frames the texture has waited to go */
static const uint8_t *g_pv_px = nullptr; /* the picture the texture now holds */
static int g_pv_w = 0, g_pv_h = 0, g_pv_solid = -1;
static int g_pv_room_w = 0, g_pv_room_h = 0;

static void pv_tex_changed(int x, int y, int w, int h)
{
    ImTextureData *td = g_pv_td;
    if (!td || td->Status == ImTextureStatus_WantCreate) return;   /* all of it goes up anyway */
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

/* The renderer has let go of the texture. False while it is still
 * being waited out, the phone front-end's tex_drop shape. */
static bool pv_tex_drop(void)
{
    if (!g_pv_td) return true;
    if (g_pv_td->TexID != ImTextureID_Invalid) {
        if (g_pv_td->Status != ImTextureStatus_WantDestroy) {
            if (++g_pv_idle < 4) return false;
            g_pv_td->WantDestroyNextFrame = true;
            g_pv_td->UnusedFrames = 1;
            g_pv_td->SetStatus(ImTextureStatus_WantDestroy);
        }
        return false;
    }
    g_pv_idle = 0;
    ImGui::UnregisterUserTexture(g_pv_td);
    IM_DELETE(g_pv_td);
    g_pv_td = nullptr;
    g_pv_px = nullptr;
    return true;
}

static void pv_upload(const DkPreview &pv)
{
    /* A bigger room than the texture was made for: let it go and
     * make a new one. (The two rooms are fixed sizes and the big
     * one holds the small one, so this can only be a first-sizes-
     * then-designs session's one rebuild.) */
    if (g_pv_td && (pv.room_w > g_pv_room_w || pv.room_h > g_pv_room_h) && !pv_tex_drop())
        return;                          /* still going: the picture waits a few frames */
    if (!g_pv_td) {
        g_pv_td = IM_NEW(ImTextureData)();
        g_pv_td->Create(ImTextureFormat_RGBA32, pv.room_w, pv.room_h);
        memset(g_pv_td->Pixels, 0, size_t(pv.room_w) * pv.room_h * 4);
        g_pv_td->SetStatus(ImTextureStatus_WantCreate);
        ImGui::RegisterUserTexture(g_pv_td);
        g_pv_room_w = pv.room_w;
        g_pv_room_h = pv.room_h;
        g_pv_px = nullptr;
    }
    if (pv.px == g_pv_px && pv.w == g_pv_w && pv.h == g_pv_h && pv.solid == g_pv_solid)
        return;                          /* the texture already holds this picture */
    uint8_t *dst = (uint8_t *)g_pv_td->Pixels;
    const int tw = g_pv_td->Width, th = g_pv_td->Height;
    memset(dst, 0, size_t(tw) * th * 4);
    for (int y = 0; y < pv.h; y++)
        for (int x = 0; x < pv.w; x++) {
            const uint8_t *s = pv.px + 4 * (y * pv.w + x);
            uint8_t *d = dst + 4 * (y * tw + x);
            const int a = s[3];
            if (!a) continue;
            d[0] = (uint8_t)ImMin(255, s[0] * 255 / a);
            d[1] = (uint8_t)ImMin(255, s[1] * 255 / a);
            d[2] = (uint8_t)ImMin(255, s[2] * 255 / a);
            d[3] = (uint8_t)a;
        }
    pv_tex_changed(0, 0, tw, th);
    g_pv_px = pv.px;
    g_pv_w = pv.w;
    g_pv_h = pv.h;
    g_pv_solid = pv.solid;
}
int g_modal_shown = DK_ACT_NONE;
bool g_modal_fresh = false;
float g_hold_l = 0.0f, g_hold_r = 0.0f;  // slider keys' hold time, for the step size
int g_jump_row = -1;     // GRAFFITI: the section ZL/ZR stepped to, scrolled to the top once drawn
int g_reveal_row = -1;   // a page entry owes this row a scroll into full view
float g_choice_row_y0 = 0.0f;  // the choice row's top, so a list can open above it
float g_body_y0 = 0.0f, g_body_y1 = 0.0f;  // the rows/help body, screen y: a choice list stays inside it

int g_bind_slot = 0;     // a BUTTONS row's picked place: its first or second button
ImTextureData *g_icons = nullptr;

/* The button pictures (dk_button_icons.h): coverage in the alpha of plain
 * white, so one texture takes any colour the row wants. They are ours to
 * ship, unlike the footer's tiles, so they show with the skin off too.
 * Android's pads aren't Nintendo's: there the names are written out. */
constexpr int kIconStep = DK_ICON_CELL + 2;  // a clear gap, so filtering can't pick up a neighbour
void icons_init()
{
#if !defined(ANDROID)
    ImTextureData *td = IM_NEW(ImTextureData)();
    td->Create(ImTextureFormat_RGBA32, DK_ICON_COUNT * kIconStep, DK_ICON_CELL);
    memset(td->Pixels, 255, size_t(td->Width) * size_t(td->Height) * 4);
    for (int i = 0; i < td->Width * td->Height; i++) td->Pixels[i * 4 + 3] = 0;
    for (int n = 0; n < DK_ICON_COUNT; n++)
        for (int i = 0; i < DK_ICON_CELL * DK_ICON_CELL; i++) {
            const int v = k_button_icons[n][i / 2] >> (i & 1 ? 0 : 4) & 15;
            td->Pixels[((i / DK_ICON_CELL) * td->Width + n * kIconStep + i % DK_ICON_CELL) * 4 + 3] = (unsigned char)(v * 17);
        }
    td->SetStatus(ImTextureStatus_WantCreate);
    ImGui::RegisterUserTexture(td);
    g_icons = td;
#endif
}
/* Button src (a PAD_SRC_*) centred on c in a box size tall. */
void draw_button(ImDrawList *dl, int src, ImVec2 c, float size, ImU32 col)
{
    if (src < 1 || src > DK_ICON_COUNT) return;
    if (!g_icons) {
        const char *nm = dk_menu_bind_name(src);
        const ImVec2 ts = ImGui::CalcTextSize(nm);
        dl->AddText(ImVec2(c.x - ts.x * 0.5f, c.y - ts.y * 0.5f), col, nm);
        return;
    }
    const float x = float((src - 1) * kIconStep), w = float(DK_ICON_COUNT * kIconStep);
    dl->AddImage(g_icons->GetTexRef(), ImVec2(c.x - size * 0.5f, c.y - size * 0.5f),
                 ImVec2(c.x + size * 0.5f, c.y + size * 0.5f),
                 ImVec2(x / w, 0.0f), ImVec2((x + float(DK_ICON_CELL)) / w, 1.0f), col);
}

/* GSP_CHOICE_BOX_BEGIN: where a choice list goes, pure so the host
 * test can extract it. Below its row when it fits there, above the
 * row when it only fits there, otherwise clamped inside the body;
 * a list taller than the body is capped to the body and scrolls.
 * It never covers the header or the footer. */
struct ChoiceBox { float y, h; bool capped; };
ChoiceBox choice_box(float row_y0, float row_y1, float list_h,
                     float body_y0, float body_y1, float gap)
{
    const float body_h = body_y1 - body_y0;
    if (body_h <= 0.0f) return {row_y1 + gap, list_h, false};
    if (list_h >= body_h) return {body_y0, body_h, true};
    float y;
    if (row_y1 + gap + list_h <= body_y1) y = row_y1 + gap;
    else if (row_y0 - gap - list_h >= body_y0) y = row_y0 - gap - list_h;
    else y = body_y1 - list_h;
    if (y < body_y0) y = body_y0;
    if (y + list_h > body_y1) y = body_y1 - list_h;
    return {y, list_h, false};
}
/* GSP_CHOICE_BOX_END */

/* SwitchWakerHD's font recipe (runtime/src/platform/
 * overlay_switch.cpp, load_font): the console's own shared font,
 * kept by the system, so the atlas does not own it. */
bool load_font(ImGuiIO &io)
{
#if !defined(__SWITCH__)
    /* Android: the phone's own system font, read where the system
     * keeps it; nothing ships with the app. The first that loads. */
    static const char *const k_fonts[] = {
        "/system/fonts/Roboto-Regular.ttf",
        "/system/fonts/RobotoStatic-Regular.ttf",
        "/system/fonts/NotoSans-Regular.ttf",
        "/system/fonts/DroidSans.ttf",
    };
    for (const char *path : k_fonts) {
        FILE *f = fopen(path, "rb");
        if (!f) continue;
        fclose(f);
        if (io.Fonts->AddFontFromFileTTF(path, 17.0f)) {
            fprintf(stderr, "[MENU] imgui font: %s\n", path);
            return true;
        }
    }
    return false;
#else
    if (R_SUCCEEDED(plInitialize(PlServiceType_User))) {
        PlFontData font;
        if (R_SUCCEEDED(plGetSharedFontByType(&font, PlSharedFontType_Standard))) {
            ImFontConfig cfg;
            cfg.FontDataOwnedByAtlas = false;
            if (io.Fonts->AddFontFromMemoryTTF(font.address, int(font.size), 17.0f, &cfg)) {
                fprintf(stderr, "[MENU] imgui font: the system's shared font\n");
                return true;
            }
        }
    }
    return false;
#endif
}

void setup_fonts(ImGuiIO &io)
{
    if (load_font(io)) return;
    /* Their fallback: ImGui's own vector font at the same size. */
    ImFontConfig cfg;
    cfg.SizePixels = 17.0f;
    io.Fonts->AddFontDefaultVector(&cfg);
    fprintf(stderr, "[MENU] imgui font: the shared font is unavailable; ImGui's default\n");
}

void setup_style()
{
    ImGuiStyle &st = ImGui::GetStyle();
    /* The sister ports' metrics (WORKSTREAM 2; sources cited in
     * IMGUI-FIX-POLISH.md): SwitchWakerHD's rounding set and
     * padding (runtime/src/overlay/overlay.cpp, setup_style) on
     * Dusklight's spacing grid (res/rml/theme.rcss: 4/8/12/16/24),
     * with mock-2's palette carried into their alpha-layered state
     * language instead of the old all-square, all-opaque look. */
    st.WindowRounding = 10.0f;
    st.ChildRounding = 6.0f;
    st.FrameRounding = 5.0f;
    st.PopupRounding = 6.0f;
    st.ScrollbarRounding = 6.0f;
    st.GrabRounding = 5.0f;
    st.TabRounding = 6.0f;
    st.WindowBorderSize = 1.0f;
    st.ChildBorderSize = 1.0f;
    st.FrameBorderSize = 1.0f;  // WakerHD: keeps unchecked boxes visible on the dark ground
    st.PopupBorderSize = 1.0f;
    st.WindowPadding = ImVec2(20.0f, 16.0f);
    st.FramePadding = ImVec2(10.0f, 6.0f);
    st.ItemSpacing = ImVec2(12.0f, 8.0f);
    st.ItemInnerSpacing = ImVec2(8.0f, 4.0f);
    st.IndentSpacing = 16.0f;
    st.ScrollbarSize = 12.0f;
    st.DisabledAlpha = 0.55f;
    ImVec4 *c = st.Colors;
    c[ImGuiCol_Text] = kText;
    c[ImGuiCol_TextDisabled] = kDisabled;
    c[ImGuiCol_WindowBg] = kPanelBase;
    c[ImGuiCol_PopupBg] = kModalFace;
    c[ImGuiCol_Border] = kBorderGlow;
    c[ImGuiCol_FrameBg] = kBoxFace;
    c[ImGuiCol_FrameBgHovered] = kActFace;
    c[ImGuiCol_FrameBgActive] = kActFace;
    c[ImGuiCol_CheckMark] = kCyan;
    c[ImGuiCol_Button] = kActFace;
    c[ImGuiCol_ButtonHovered] = kBtnHover;
    c[ImGuiCol_ButtonActive] = kOrange;
    c[ImGuiCol_Header] = kSelBand;
    c[ImGuiCol_HeaderHovered] = kBtnHover;
    c[ImGuiCol_HeaderActive] = kSelBand;
    c[ImGuiCol_Separator] = kRowsEdge;
    c[ImGuiCol_ScrollbarBg] = kScrollBg;
    c[ImGuiCol_ScrollbarGrab] = kRowsEdge;
    c[ImGuiCol_ScrollbarGrabHovered] = kCyanDim;
    c[ImGuiCol_ScrollbarGrabActive] = kCyan;
    c[ImGuiCol_NavCursor] = kAmber;  // WakerHD's gold controller cursor, in our amber
    c[ImGuiCol_TextSelectedBg] = kSelBand;
}

bool init()
{
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO &io = ImGui::GetIO();
    io.IniFilename = nullptr;  // nothing written next to the game
    io.LogFilename = nullptr;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard | ImGuiConfigFlags_NavEnableGamepad;
    io.BackendFlags |= ImGuiBackendFlags_HasGamepad;
    io.BackendPlatformName = "jsrf_deko3d";
    io.ConfigNavCaptureKeyboard = true;
    io.KeyRepeatDelay = 0.275f;  // ImGui's own tuning -- and so the
    io.KeyRepeatRate = 0.050f;   // GL menu's: it never overrode these
    setup_style();
    setup_fonts(io);
    ImGui::GetStyle().FontSizeBase = 17.0f;
    if (!dk_imgui_backend_init()) {
        g_broken = true;
        return false;
    }
    /* The game-assets skin (the game's own art, loaded from the
     * player's copy): optional by construction -- if it cannot
     * load, the menu below renders exactly as it always has. */
    dk_menu_skin_init();
    icons_init();
    /* Skin live: the window field takes the game's dark teal
     * (kPanelTeal) in place of the shipped blue-black. Skin off:
     * the style is never touched, so the menu renders exactly
     * as shipped. The pane faces stay layered over it as before. */
    if (dk_menu_skin_ok())
        ImGui::GetStyle().Colors[ImGuiCol_WindowBg] = kPanelTeal;
    return true;
}

/* The latched pad bitmask as ImGui key events. ImGui's gamepad
 * slots are named for an Xbox pad: FaceDown is its Activate,
 * FaceRight its Cancel. The menu's contract is the physical pad
 * (xinput_device.c): the right face button (printed A) selects, the
 * bottom one (printed B) goes back -- so the bits are fed to the
 * slots by function, not by position, the same remap
 * SwitchWakerHD's gamepad_nav.h documents for its pad. */
void feed_input(ImGuiIO &io, uint32_t buttons)
{
    static const struct { uint32_t bit; ImGuiKey key; } kMap[] = {
        { DK_MENU_UP, ImGuiKey_GamepadDpadUp },
        { DK_MENU_DOWN, ImGuiKey_GamepadDpadDown },
        { DK_MENU_LEFT, ImGuiKey_GamepadDpadLeft },
        { DK_MENU_RIGHT, ImGuiKey_GamepadDpadRight },
        { DK_MENU_SELECT, ImGuiKey_GamepadFaceDown },
        { DK_MENU_CANCEL, ImGuiKey_GamepadFaceRight },
        { DK_MENU_TAB_LEFT, ImGuiKey_GamepadL1 },
        { DK_MENU_TAB_RIGHT, ImGuiKey_GamepadR1 },
        { DK_MENU_SEC_PREV, ImGuiKey_GamepadL2 },
        { DK_MENU_SEC_NEXT, ImGuiKey_GamepadR2 },
    };
    uint32_t changed = buttons ^ g_prev_buttons;
    static bool cancel_fed;
    static bool sec_fed[2];
    for (const auto &m : kMap) {
        if (!(changed & m.bit))
            continue;
        if (m.bit == DK_MENU_CANCEL) {
            /* B-focus fix: the Cancel edge reaches ImGui only while a
             * choice list is open or a modal is up; at the top level the
             * press is swallowed, so B can no longer deselect the row.
             * A forwarded press always gets its release (cancel_fed),
             * so the key state never sticks. */
            if (buttons & m.bit) {
                if (g_choice_row >= 0 || dk_menu_modal_action() != DK_ACT_NONE) {
                    io.AddKeyEvent(m.key, true);
                    cancel_fed = true;
                } else if (ach_card_up(dk_menu_page())) {
                    /* The achievements card is up: B steps back to its
                     * page, as the card's X and the phone's Back do. */
                    s_ach_dismissed = true;
                }
            } else if (cancel_fed) {
                io.AddKeyEvent(m.key, false);
                cancel_fed = false;
            }
            continue;
        }
        if (m.bit == DK_MENU_SEC_PREV || m.bit == DK_MENU_SEC_NEXT) {
            /* Section steps are GRAFFITI's alone: CLASSIC never sees
             * L2/R2 at all (vendored ImGui has no nav use for them
             * today, and this keeps it that way). A forwarded press
             * always gets its release, even if the look changed
             * while the trigger was held. IsKeyPressed(..., false)
             * at the step site makes a hold one step, no repeat. */
            bool &fed = sec_fed[m.bit == DK_MENU_SEC_NEXT ? 1 : 0];
            if (buttons & m.bit) {
                if (dk_menu_look() == 1) { io.AddKeyEvent(m.key, true); fed = true; }
            } else if (fed) { io.AddKeyEvent(m.key, false); fed = false; }
            continue;
        }
        io.AddKeyEvent(m.key, (buttons & m.bit) != 0);
    }
    g_prev_buttons = buttons;
}

/* A plate that is pure decoration (the footer keys, HELP):
 * a styled button the pad can never land on. */
/* The UI's scale step: 1.5 from 1000 px up, as the old menu's; a
 * touch panel asks the host for a finger-sized one instead. */
float menu_u(int fb_w, int fb_h)
{
    if (dk_ui_touch_overlay && dk_ui_touch_overlay() && dk_ui_touch_scale) return dk_ui_touch_scale(fb_w, fb_h);
    return fb_h >= 1000 ? 1.5f : 1.0f;
}

/* The finger as ImGui's mouse (touch source), from the host's queue
 * of touches: every down, move and up is fed in order, so a tap that
 * lands and lifts between two frames is still a tap. The list a press
 * scrolls is the one under that press, hit-tested at the finger (the
 * hovered window ImGui kept was for the last finger, and after a drag
 * there was none). A press that moves past a few pixels turns into a
 * drag that scrolls that list, and is then taken away from ImGui so the
 * row under it is not chosen on release. A press on a list's scroll
 * strip (its wide scrollbar) is left to ImGui: the strip's thumb jumps
 * to the finger and follows it, and no row is ever under it. A tap that
 * starts and ends outside the panel, with no list or modal up, shuts
 * the menu, as Phantom Tracks' side panel does. */
void feed_pointer(ImGuiIO &io)
{
    static bool was_down, dragging, outside, drag_x;
    static ImVec2 at_down, last;
    static double last_t;
    static ImGuiWindow *drag_win;
    /* 0.2.9: the tab strip scrolls sideways. A press over it, moving
     * more across than down, drags it across instead (no fling). */
    static ImGuiWindow *xdrag_win;
    /* A fling: the finger's speed at release (px a second, smoothed
     * over the last few moves) carries the list on and dies away, the
     * way a phone's own lists coast. Any new press stops it. */
    static ImGuiWindow *fling_win;
    static float vel, fling;
    if (!dk_ui_pointer_events)
        return;
    const float dt = io.DeltaTime > 0.0f && io.DeltaTime < 0.1f ? io.DeltaTime : 1.0f / 60.0f;
    const float u = menu_u(int(io.DisplaySize.x), int(io.DisplaySize.y));
    if (fling_win && !was_down) {
        ImGui::SetScrollY(fling_win, fling_win->Scroll.y - fling * dt);
        fling *= std::exp(-4.0f * dt);
        const float y0 = fling_win->Scroll.y;
        /* Spent, or against the end it is heading for. */
        if (std::fabs(fling) < 30.0f * u || (fling > 0.0f && y0 <= 0.0f) || (fling < 0.0f && y0 >= fling_win->ScrollMax.y))
            fling_win = nullptr;
    }
    float xs[64], ys[64];
    int ds[64];
    double ts[64];
    const int n = dk_ui_pointer_events(xs, ys, ds, ts, 64);
    if (n > 0)
        io.AddMouseSourceEvent(ImGuiMouseSource_TouchScreen);
    /* A frame's drag moves add up and are applied once: SetScrollY
     * takes hold at the list's next Begin, so a second call in the
     * same frame would overwrite the first. */
    ImGuiWindow *pend_win = nullptr, *pend_xwin = nullptr;
    float pend_dy = 0.0f, pend_dx = 0.0f;
    for (int i = 0; i < n; i++) {
        const ImVec2 p(xs[i], ys[i]);
        const bool down = ds[i] != 0;
        if (down && !was_down) {
            at_down = last = p;
            last_t = ts[i];
            dragging = false;
            drag_x = false;
            fling_win = nullptr;
            vel = 0.0f;
            outside = p.x < g_panel_min.x || p.x > g_panel_max.x || p.y < g_panel_min.y || p.y > g_panel_max.y;
            /* The list under this finger: the window hit at the
             * finger, or the first one up its parents that scrolls (a
             * row's own frame can be the one hit). On a list's scroll
             * strip, the press is the strip's. */
            ImGuiWindow *hit = nullptr;
            ImGui::FindHoveredWindowEx(p, true, &hit, nullptr);
            drag_win = hit;
            while (drag_win && drag_win->ScrollMax.y <= 0.0f && (drag_win->Flags & ImGuiWindowFlags_ChildWindow))
                drag_win = drag_win->ParentWindow;
            if (drag_win && drag_win->ScrollbarY && ImGui::GetWindowScrollbarRect(drag_win, ImGuiAxis_Y).Contains(p))
                drag_win = nullptr;
            xdrag_win = hit;
            while (xdrag_win && xdrag_win->ScrollMax.x <= 0.0f && (xdrag_win->Flags & ImGuiWindowFlags_ChildWindow))
                xdrag_win = xdrag_win->ParentWindow;
            if (xdrag_win && xdrag_win->ScrollMax.x <= 0.0f)
                xdrag_win = nullptr;
            io.AddMousePosEvent(p.x, p.y);
            io.AddMouseButtonEvent(0, true);
        } else if (down) {
            const float mx = std::fabs(p.x - at_down.x), my = std::fabs(p.y - at_down.y);
            if (!dragging && mx > 10.0f * u && mx > my && xdrag_win) {
                dragging = true;
                drag_x = true;
                io.AddMousePosEvent(-FLT_MAX, -FLT_MAX);
                io.AddMouseButtonEvent(0, false);
            }
            if (!dragging && my > 10.0f * u && drag_win && drag_win->ScrollMax.y > 0.0f) {
                dragging = true;
                /* Off the panel and up: nothing is chosen on release. */
                io.AddMousePosEvent(-FLT_MAX, -FLT_MAX);
                io.AddMouseButtonEvent(0, false);
            }
            if (dragging && drag_x) {
                pend_xwin = xdrag_win;
                pend_dx += p.x - last.x;
            } else if (dragging) {
                const float dy = p.y - last.y;
                pend_win = drag_win;
                pend_dy += dy;
                const double edt = ts[i] - last_t;
                if (edt > 0.001)
                    vel = vel * 0.6f + float(dy / edt) * 0.4f;
            } else {
                io.AddMousePosEvent(p.x, p.y);
            }
            last = p;
            last_t = ts[i];
        } else if (was_down) {
            if (!dragging) {
                io.AddMousePosEvent(p.x, p.y);
                io.AddMouseButtonEvent(0, false);
                const bool out_now = p.x < g_panel_min.x || p.x > g_panel_max.x || p.y < g_panel_min.y || p.y > g_panel_max.y;
                if (outside && out_now && g_choice_row < 0 && dk_menu_modal_action() == DK_ACT_NONE
                    && !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId))
                    xbox_MenuSetOpen(0);
            } else if (!drag_x && ts[i] - last_t < 0.08 && std::fabs(vel) > 120.0f * u) {
                /* Lifted while still moving (a finger that stopped
                 * before lifting leaves the list where it is). */
                fling_win = drag_win;
                fling = vel > 6000.0f * u ? 6000.0f * u : vel < -6000.0f * u ? -6000.0f * u : vel;
            }
            dragging = false;
            drag_x = false;
            drag_win = nullptr;
            xdrag_win = nullptr;
        }
        was_down = down;
    }
    if (pend_win && pend_dy != 0.0f)
        ImGui::SetScrollY(pend_win, pend_win->Scroll.y - pend_dy);
    if (pend_xwin && pend_dx != 0.0f)
        ImGui::SetScrollX(pend_xwin, pend_xwin->Scroll.x - pend_dx);
}

bool plate(const char *label, ImVec2 size, ImVec4 bg, ImVec4 fg)
{
    ImGui::PushStyleColor(ImGuiCol_Button, bg);
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, bg);
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, bg);
    ImGui::PushStyleColor(ImGuiCol_Text, fg);
    ImGui::PushItemFlag(ImGuiItemFlags_NoNav, true);
    const bool hit = ImGui::Button(label, size);
    ImGui::PopItemFlag();
    ImGui::PopStyleColor(4);
    return hit;  /* only ever a tap: the pad cannot land on a plate */
}

bool touch_overlay() { return dk_ui_touch_overlay && dk_ui_touch_overlay(); }

/* The phone's Back, handed over by the host and applied at the top of
 * the next frame: a choice list shuts first, then a dialog is
 * cancelled, then the menu closes. */
bool g_back_pending = false;

/* ── The desktop mouse ───────────────────────────────────────────────
 * A host answers dk_ui_mouse_events only where a real mouse is the
 * menu's (the Windows GL build): there, the pointer manners a pad
 * screen never had come live -- hover focus, clickable chrome, a
 * draggable slider bar. Everywhere else the hook is absent and this
 * whole section is inert. */
bool mouse_live() { return dk_ui_mouse_events != nullptr; }

/* The mouse queue's kinds: the host mirrors these numbers; they are
 * a private contract between this file and it. */
enum {
    DK_MOUSE_MOVE = 0,   /* x, y: where the pointer is */
    DK_MOUSE_LEFT_DOWN,
    DK_MOUSE_LEFT_UP,
    DK_MOUSE_RIGHT_DOWN,
    DK_MOUSE_WHEEL,      /* x, y: the wheel's steps, across and up */
    DK_MOUSE_RESET,      /* the host lost the buttons' thread: lift all */
};

bool g_mouse_moved = false;   /* the pointer moved in this frame's feed */

/* The desktop mouse as ImGui's mouse (mouse source), from the host's
 * queue: moves, the left button and the wheel, in order, so a click
 * that lands and lifts between two frames is still a click. Unlike
 * the finger, a move with no button down is fed too -- hover is half
 * of what a mouse is for, and note_focus turns it into the band
 * following the cursor. The right button is the mouse's Back: it is
 * spent through the phone Back's own path above (a choice list
 * shuts, a dialog cancels, a capture cancels, else the menu closes)
 * and never reaches ImGui as a button, so it can neither activate a
 * row nor be taken for an answer anywhere -- in a BUTTONS capture
 * least of all, where every pad and keyboard press is one. */
void feed_mouse(ImGuiIO &io)
{
    g_mouse_moved = false;
    if (!dk_ui_mouse_events)
        return;
    float xs[64], ys[64];
    int ks[64];
    const int n = dk_ui_mouse_events(xs, ys, ks, 64);
    if (n > 0)
        io.AddMouseSourceEvent(ImGuiMouseSource_Mouse);
    for (int i = 0; i < n; i++) {
        switch (ks[i]) {
        case DK_MOUSE_MOVE:
            io.AddMousePosEvent(xs[i], ys[i]);
            g_mouse_moved = true;
            break;
        case DK_MOUSE_LEFT_DOWN:
            io.AddMousePosEvent(xs[i], ys[i]);
            io.AddMouseButtonEvent(0, true);
            break;
        case DK_MOUSE_LEFT_UP:
            io.AddMousePosEvent(xs[i], ys[i]);
            io.AddMouseButtonEvent(0, false);
            break;
        case DK_MOUSE_RIGHT_DOWN:
            g_back_pending = true;
            break;
        case DK_MOUSE_WHEEL:
            io.AddMouseWheelEvent(xs[i], ys[i]);
            break;
        case DK_MOUSE_RESET:
            io.AddMousePosEvent(-FLT_MAX, -FLT_MAX);
            io.AddMouseButtonEvent(0, false);
            break;
        }
    }
}

/* ── The GRAFFITI look (MENU LOOK on the Display page) ──
 * The approved proposal's layout, drawn in the Remade HUD's own
 * design so the menu and the HUD read as one piece: the title and
 * the heads are lettered (bold, leaning, keylined in ink with a
 * shadow under), the rule under the title is a sprayed stroke that
 * drips, the tabs and the HELP mark are the HUD's slanted plates
 * with a corner cut, section heads sit on the HUD's black label
 * strip (bare since option 6), the focused row is a sprayed band
 * in the HUD's yellow, read-outs sit on a black strip in cyan like
 * the race timer, and long pages get a JUMP strip that ZL and ZR
 * step through. CLASSIC never reaches any of this. */

/* The Remade HUD's palette, dk_hudkit.c's C_* values (PR #19), so a
 * colour means the same thing on the HUD and in the menu: yellow is
 * yours and live (the open tab, the focused row, a value, a
 * next-start note), cyan is movement and place (the JUMP strip, ON,
 * the read-out, the stripe), black carries the rest, and every shape
 * is keylined in ink with a shadow under it. */
constexpr ImVec4 kHkInk{12 / 255.0f, 12 / 255.0f, 18 / 255.0f, 1.0f};
constexpr ImVec4 kHkShadow{0.0f, 0.0f, 0.0f, 110 / 255.0f};
constexpr ImVec4 kHkStrip{10 / 255.0f, 10 / 255.0f, 14 / 255.0f, 228 / 255.0f};
constexpr ImVec4 kHkEmpty{58 / 255.0f, 60 / 255.0f, 70 / 255.0f, 235 / 255.0f};
constexpr ImVec4 kHkWhite{248 / 255.0f, 248 / 255.0f, 242 / 255.0f, 1.0f};
constexpr ImVec4 kHkYelT{255 / 255.0f, 230 / 255.0f, 70 / 255.0f, 1.0f};
constexpr ImVec4 kHkYelB{246 / 255.0f, 172 / 255.0f, 0.0f, 1.0f};
constexpr ImVec4 kHkCyanT{124 / 255.0f, 238 / 255.0f, 255 / 255.0f, 1.0f};
constexpr ImVec4 kHkCyanB{16 / 255.0f, 172 / 255.0f, 226 / 255.0f, 1.0f};
/* v4: the window itself. The HUD has no teal; its plates are black
 * lit at the top, so the frame is the same black a step lighter than
 * the panes (kHkStrip) it holds, which keeps the two apart without a
 * second colour. The red is the HUD's danger red, kept to the
 * caution stripe of a confirmation that can move story progress. */
constexpr ImVec4 kHkFrameT{34 / 255.0f, 35 / 255.0f, 44 / 255.0f, 242 / 255.0f};
constexpr ImVec4 kHkFrameB{17 / 255.0f, 17 / 255.0f, 23 / 255.0f, 242 / 255.0f};
constexpr ImVec4 kHkRed{232 / 255.0f, 40 / 255.0f, 52 / 255.0f, 1.0f};

ImVec4 mix(ImVec4 a, ImVec4 b, float t)
{
    return ImVec4(a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t, a.w + (b.w - a.w) * t);
}

/* Lean the vertices dl gained since vtx0 forward about the baseline
 * y: neither font has an italic, so lettering gets its lean by
 * shearing what was drawn, the way a faux italic is made. */
void shear_since(ImDrawList *dl, int vtx0, float y, float k)
{
    for (int i = vtx0; i < dl->VtxBuffer.Size; i++) {
        ImVec2 &q = dl->VtxBuffer[i].pos;
        q.x += (y - q.y) * k;
    }
}

/* Lettering takes the game's font when the skin is live and covers
 * the string (the same gate every skin text site uses). */
bool game_letters(const char *s) { return dk_menu_skin_ok() && dk_menu_game_text_covered(s); }

/* Bold, leaning lettering: s at size, top-left at pos. Bold is a
 * second pass a hair to the right (neither font ships a bold face);
 * the lean is shear_since about the letters' foot. The game font is
 * drawn at three quarters of size, its ink height for a line that
 * tall. Returns the advance. */
float letter_w(const char *s, float size, float u)
{
    if (game_letters(s)) return dk_menu_game_text_width(s, size * 0.75f) + 0.7f * u;
    return ImGui::GetFont()->CalcTextSizeA(size, FLT_MAX, 0.0f, s).x + 0.7f * u;
}
float letter(ImDrawList *dl, ImVec2 pos, const char *s, float size, ImU32 col, float u)
{
    const int v0 = dl->VtxBuffer.Size;
    const float bold = 0.7f * u * (size > 24.0f * u ? 1.6f : 1.0f);
    float foot;
    if (game_letters(s)) {
        const float ink = size * 0.75f;
        const ImVec2 p(pos.x, pos.y + (size - ink) * 0.5f);
        dk_menu_draw_game_text(dl, p, s, ink, col);
        dk_menu_draw_game_text(dl, ImVec2(p.x + bold, p.y), s, ink, col);
        foot = p.y + ink;
    } else {
        ImFont *f = ImGui::GetFont();
        dl->AddText(f, size, pos, col, s);
        dl->AddText(f, size, ImVec2(pos.x + bold, pos.y), col, s);
        foot = pos.y + size * 0.82f;
    }
    shear_since(dl, v0, foot, 0.21f);
    return letter_w(s, size, u);
}

/* The HUD's shapes, as dk_hudkit.c builds them. hk_para: a w x h
 * shape whose top sits lean right of its bottom, the slant every HUD
 * piece shares. hk_cut: the same with the top right and bottom left
 * corners cut by c, the HUD's tile and digit cut. Corners run
 * clockwise from the top left. */
int hk_para(ImVec2 *o, float x, float y, float w, float h, float lean)
{
    o[0] = ImVec2(x + lean, y); o[1] = ImVec2(x + w + lean, y);
    o[2] = ImVec2(x + w, y + h); o[3] = ImVec2(x, y + h);
    return 4;
}
int hk_cut(ImVec2 *o, float x, float y, float w, float h, float lean, float c)
{
    const float s = lean / h;  /* the right and left sides' run per unit of height */
    o[0] = ImVec2(x + lean, y);
    o[1] = ImVec2(x + w + lean - c, y);
    o[2] = ImVec2(x + w + lean - s * c, y + c);
    o[3] = ImVec2(x + w, y + h);
    o[4] = ImVec2(x + c, y + h);
    o[5] = ImVec2(x + s * c, y + h - c);
    return 6;
}

/* A convex shape grown by k on every side, each side moved out along
 * its own normal (a mitred offset), so a keyline is k thick all
 * round however the sides slant: dk_hudkit.c's para_grow, for any
 * corner count. */
void hk_grow(const ImVec2 *p, int n, float k, ImVec2 *o)
{
    for (int i = 0; i < n; i++) {
        const ImVec2 a = p[(i + n - 1) % n], b = p[i], c = p[(i + 1) % n];
        const float l0 = sqrtf((b.x - a.x) * (b.x - a.x) + (b.y - a.y) * (b.y - a.y));
        const float l1 = sqrtf((c.x - b.x) * (c.x - b.x) + (c.y - b.y) * (c.y - b.y));
        const ImVec2 n0((b.y - a.y) / l0, -(b.x - a.x) / l0), n1((c.y - b.y) / l1, -(c.x - b.x) / l1);
        const float d = 1.0f + n0.x * n1.x + n0.y * n1.y;
        o[i] = ImVec2(b.x + (n0.x + n1.x) / d * k, b.y + (n0.y + n1.y) / d * k);
    }
}

/* A HUD plate: the shadow down and right, the ink keyline, then the
 * paint, lit at the top (ct) and shaded at the bottom (cb), the
 * HUD's whole cel shade. The face is laid in cb with ImGui's
 * antialiased fill first, so the slanted edges stay smooth, and the
 * shade goes over it as one vertex-coloured fan. */
void hk_shape(ImDrawList *dl, const ImVec2 *p, int n, float k, ImVec4 ct, ImVec4 cb, bool shadow = true)
{
    ImVec2 g[8], sh[8];
    hk_grow(p, n, k, g);
    if (shadow) {
        for (int i = 0; i < n; i++) sh[i] = ImVec2(g[i].x + k * 1.4f, g[i].y + k * 1.4f);
        dl->AddConvexPolyFilled(sh, n, u32(kHkShadow));
    }
    if (k > 0.0f) dl->AddConvexPolyFilled(g, n, u32(kHkInk));
    dl->AddConvexPolyFilled(p, n, u32(cb));
    if (ct.x == cb.x && ct.y == cb.y && ct.z == cb.z && ct.w == cb.w) return;
    float y0 = p[0].y, y1 = p[0].y;
    for (int i = 1; i < n; i++) { y0 = p[i].y < y0 ? p[i].y : y0; y1 = p[i].y > y1 ? p[i].y : y1; }
    const ImVec2 uv = dl->_Data->TexUvWhitePixel;
    dl->PrimReserve((n - 2) * 3, n);
    const ImDrawIdx i0 = ImDrawIdx(dl->_VtxCurrentIdx);
    for (int i = 1; i + 1 < n; i++) {
        dl->PrimWriteIdx(i0);
        dl->PrimWriteIdx(ImDrawIdx(i0 + i));
        dl->PrimWriteIdx(ImDrawIdx(i0 + i + 1));
    }
    for (int i = 0; i < n; i++)
        dl->PrimWriteVtx(p[i], uv, u32(mix(ct, cb, y1 > y0 ? (p[i].y - y0) / (y1 - y0) : 0.0f)));
}

/* The black strip every HUD label sits on (the area name's), drawn
 * as a shape. It carried three white bar marks at its head until
 * the owner's pick (Dec 21, 2026, sheet rows 511/513): the slashes
 * stayed on the Deck tape tab only (and left that too on Dec 22), so
 * the strip is bare and the caller closes up the space. Returns where the text starts. */
float hk_strip(ImDrawList *dl, float x, float y, float w, float h, float u)
{
    ImVec2 p[4], s[4];
    const float lean = h * 0.30f, m = h / 18.0f;  /* the text inset scales with the strip */
    hk_para(p, x, y, w, h, lean);
    for (int i = 0; i < 4; i++) s[i] = ImVec2(p[i].x + 1.6f * u, p[i].y + 1.6f * u);
    dl->AddConvexPolyFilled(s, 4, u32(kHkShadow));
    dl->AddConvexPolyFilled(p, 4, u32(kHkStrip));
    return x + 5.0f * m * u;
}

/* A strip of masking tape with torn ends, the Deck HUD's name label
 * (dk_hudkit.c's masking_tape, Dec 24, 2026), for GRAFFITI's section
 * heads in place of the slanted black strip. The tear comes from a
 * fixed hash of the seed, so a head keeps its tear from frame to
 * frame. Returns where the text starts. */
static float tape_rand(int i, int seed)
{
    uint32_t x = (uint32_t)i * 2654435761u ^ (uint32_t)seed * 2246822519u;
    x ^= x >> 15; x *= 2246822519u; x ^= x >> 13; x *= 3266489917u; x ^= x >> 16;
    return float(x & 0xFFFFFF) / 16777215.0f;
}

float hk_tape(ImDrawList *dl, float x, float y, float w, float h, float u, int seed)
{
    const int teeth = 5;
    const ImU32 top = IM_COL32(240, 232, 206, 246), bot = IM_COL32(222, 210, 178, 246);
    const ImU32 grain = IM_COL32(200, 186, 150, 120), shadow = IM_COL32(0, 0, 0, 70);
    float lx[6], rx[6], ys[6];
    for (int i = 0; i <= teeth; i++) {
        ys[i] = y + h * float(i) / teeth;
        lx[i] = x + (tape_rand(i, seed) - 0.5f) * 3.2f * u;
        rx[i] = x + w + (tape_rand(i, seed + 5) - 0.5f) * 3.2f * u;
    }
    for (int i = 0; i < teeth; i++) {
        ImVec2 q[4] = { ImVec2(lx[i] + 1.6f * u, ys[i] + 1.8f * u), ImVec2(rx[i] + 1.6f * u, ys[i] + 1.8f * u),
                        ImVec2(rx[i + 1] + 1.6f * u, ys[i + 1] + 1.8f * u), ImVec2(lx[i + 1] + 1.6f * u, ys[i + 1] + 1.8f * u) };
        dl->AddConvexPolyFilled(q, 4, shadow);
    }
    for (int i = 0; i < teeth; i++) {
        const float f0 = float(i) / teeth, f1 = float(i + 1) / teeth;
        const ImVec4 a = ImGui::ColorConvertU32ToFloat4(top), b = ImGui::ColorConvertU32ToFloat4(bot);
        auto at = [&](float f) {
            return ImGui::ColorConvertFloat4ToU32(ImVec4(a.x + (b.x - a.x) * f, a.y + (b.y - a.y) * f,
                                                         a.z + (b.z - a.z) * f, a.w + (b.w - a.w) * f));
        };
        const ImU32 c0 = at(f0), c1 = at(f1);
        const ImVec2 uv = dl->_Data->TexUvWhitePixel;
        const ImVec2 q[4] = { ImVec2(lx[i], ys[i]), ImVec2(rx[i], ys[i]), ImVec2(rx[i + 1], ys[i + 1]), ImVec2(lx[i + 1], ys[i + 1]) };
        dl->PrimReserve(6, 4);
        const ImDrawIdx base = (ImDrawIdx)dl->_VtxCurrentIdx;
        dl->PrimWriteIdx(base); dl->PrimWriteIdx((ImDrawIdx)(base + 1)); dl->PrimWriteIdx((ImDrawIdx)(base + 2));
        dl->PrimWriteIdx(base); dl->PrimWriteIdx((ImDrawIdx)(base + 2)); dl->PrimWriteIdx((ImDrawIdx)(base + 3));
        dl->PrimWriteVtx(q[0], uv, c0); dl->PrimWriteVtx(q[1], uv, c0);
        dl->PrimWriteVtx(q[2], uv, c1); dl->PrimWriteVtx(q[3], uv, c1);
    }
    dl->AddRectFilled(ImVec2(x + 2 * u, y + h * 0.30f), ImVec2(x + w - 2 * u, y + h * 0.30f + 0.5f * u), grain);
    dl->AddRectFilled(ImVec2(x + 2 * u, y + h * 0.74f), ImVec2(x + w - 2 * u, y + h * 0.74f + 0.5f * u), grain);
    return x + 8.0f * u;
}

/* The Remade HUD's spray can, the one beside its can counter
 * (dk_hudkit.c's can_icon), drawn the same way from shapes at size s
 * (s = 1 is the HUD's 14 x 24 can): an ink keyline, the yellow body
 * lit at the top, the white shoulder and nozzle, and the ink band.
 * GRAFFITI's row pointer: it is our own drawing,
 * so the pointer needs no game files and matches the HUD on screen. */
void hk_can(ImDrawList *dl, float x, float y, float s)
{
    const float cw = 14.0f * s, ch = 24.0f * s, k = 2.0f * s;
    const ImVec2 sc(x + cw * 0.5f, y + 6.0f * s);  /* the shoulder's centre */
    const ImU32 ink = u32(kHkInk);
    dl->AddRectFilled(ImVec2(x - k, sc.y - k), ImVec2(x + cw + k, y + ch + k), ink);
    dl->AddEllipseFilled(sc, ImVec2(cw * 0.5f + k, 4.0f * s + k), ink);
    dl->AddRectFilled(ImVec2(x + cw * 0.35f - k, y - k), ImVec2(x + cw * 0.65f + k, y + 4.0f * s + k), ink);
    dl->AddRectFilledMultiColor(ImVec2(x, sc.y), ImVec2(x + cw, y + ch), u32(kHkYelT), u32(kHkYelT),
                                u32(kHkYelB), u32(kHkYelB));
    /* The shoulder, white at its top fading into the body's yellow:
     * one vertex-coloured fan, as in hk_shape. */
    {
        enum { N = 24 };
        const float rx = cw * 0.5f, ry = 4.0f * s;
        const ImVec2 uv = dl->_Data->TexUvWhitePixel;
        dl->PrimReserve((N - 2) * 3, N);
        const ImDrawIdx i0 = ImDrawIdx(dl->_VtxCurrentIdx);
        for (int i = 1; i + 1 < N; i++) {
            dl->PrimWriteIdx(i0);
            dl->PrimWriteIdx(ImDrawIdx(i0 + i));
            dl->PrimWriteIdx(ImDrawIdx(i0 + i + 1));
        }
        for (int i = 0; i < N; i++) {
            const float a = 6.2831853f * float(i) / float(N);
            const ImVec2 q(sc.x + rx * cosf(a), sc.y + ry * sinf(a));
            dl->PrimWriteVtx(q, uv, u32(mix(kHkWhite, kHkYelT, (q.y - (sc.y - ry)) / (2.0f * ry))));
        }
    }
    dl->AddRectFilled(ImVec2(x + cw * 0.35f, y), ImVec2(x + cw * 0.65f, y + 4.0f * s), u32(kHkWhite));
    dl->AddRectFilled(ImVec2(x, y + 14.0f * s), ImVec2(x + cw, y + 17.5f * s), ink);
}

/* Lettering with the HUD's finish: a drop shadow, an ink keyline all
 * round (the letter drawn in ink at eight offsets), then the colour.
 * Returns the advance. */
float hk_letter(ImDrawList *dl, ImVec2 pos, const char *s, float size, ImU32 col, float u)
{
    const float k = size * 0.055f > 1.2f * u ? size * 0.055f : 1.2f * u;
    letter(dl, ImVec2(pos.x + k * 1.3f, pos.y + k * 1.5f), s, size, u32(kHkShadow), u);
    for (int d = 0; d < 8; d++) {
        const float a = 0.7853982f * float(d);
        letter(dl, ImVec2(pos.x + k * cosf(a), pos.y + k * sinf(a)), s, size, u32(kHkInk), u);
    }
    return letter(dl, pos, s, size, col, u);
}

/* A small seeded random source: a stroke's ragged edge and its runs
 * are a fixed function of the seed, so paint holds still frame to
 * frame instead of crawling. */
struct Speckle {
    unsigned h;
    explicit Speckle(unsigned seed) : h(2166136261u ^ (seed * 16777619u)) { next(); }
    float next() { h ^= h << 13; h ^= h >> 17; h ^= h << 5; return float(h & 1023) / 1023.0f; }
};

/* A stroke of spray paint over p0..p1, its colour running from ca
 * at the left through cm (if given) to cb at the right: short slices
 * whose top and bottom wander by jit, the way a hand-held can leaves
 * an edge, never ruled; a soft overspray os past the edge; and,
 * if tail > 0, a fade where the can moved off at the right. */
ImVec4 stroke_col(ImVec4 ca, const ImVec4 *cm, ImVec4 cb, float t)
{
    if (!cm) return mix(ca, cb, t);
    return t < 0.5f ? mix(ca, *cm, t * 2.0f) : mix(*cm, cb, t * 2.0f - 1.0f);
}
void spray_stroke(ImDrawList *dl, ImVec2 p0, ImVec2 p1, ImVec4 ca, const ImVec4 *cm, ImVec4 cb,
                  unsigned seed, float u, float jit, float os, float tail)
{
    Speckle rnd(seed);
    const float w = p1.x - p0.x;
    if (w <= 0.0f) return;
    const float xt = tail > 0.0f && p1.x - tail > p0.x ? p1.x - tail : p1.x;
    const float sw = 5.0f * u;
    for (float x = p0.x; x < p1.x; x += sw) {
        const float x1 = x + sw < p1.x ? x + sw : p1.x;
        ImVec4 c0 = stroke_col(ca, cm, cb, (x - p0.x) / w), c1 = stroke_col(ca, cm, cb, (x1 - p0.x) / w);
        if (x1 > xt) {  /* the tail: alpha falls off toward the end */
            c0.w *= 1.0f - (x - xt) / (p1.x - xt);
            c1.w *= 1.0f - (x1 - xt) / (p1.x - xt);
        }
        const float t = (rnd.next() - 0.5f) * 2.0f * jit, b = (rnd.next() - 0.5f) * 2.0f * jit;
        dl->AddRectFilledMultiColor(ImVec2(x, p0.y + t), ImVec2(x1 + 0.5f, p1.y + b),
                                    u32(c0), u32(c1), u32(c1), u32(c0));
        if (os > 0.0f) {  /* overspray: a mist above and below, fading out */
            ImVec4 m0 = c0, m1 = c1, z0 = c0, z1 = c1;
            m0.w *= 0.40f; m1.w *= 0.40f; z0.w = 0.0f; z1.w = 0.0f;
            dl->AddRectFilledMultiColor(ImVec2(x, p0.y + t - os), ImVec2(x1 + 0.5f, p0.y + t),
                                        u32(z0), u32(z1), u32(m1), u32(m0));
            dl->AddRectFilledMultiColor(ImVec2(x, p1.y + b), ImVec2(x1 + 0.5f, p1.y + b + os),
                                        u32(m0), u32(m1), u32(z1), u32(z0));
        }
    }
}

/* Encore's one paint drip, the ImGui twin of dk_hudkit.c's hk_drip
 * (Dec 24, 2026): it grows out of the edge at (x, y) instead of being
 * stuck under it. Wide where it leaves the paint, curving in at a
 * shoulder; a neck that thins as it falls; a round bead at the foot.
 * The colour runs ct to cb down its length. g grows it all round, for
 * the ink keyline. Same profile as the kit's, so the HUD and the menu
 * drip alike. */
void hk_drip_im(ImDrawList *dl, float x, float y, float len, float w, float g, ImU32 ct, ImU32 cb)
{
    enum { N = 14 };
    const float r = 0.66f * w, ry = 0.76f * w;
    const float y0 = y - 0.45f * w, yb = y + len - ry;
    const ImVec4 a = ImGui::ColorConvertU32ToFloat4(ct), z = ImGui::ColorConvertU32ToFloat4(cb);
    if (len < 1.2f * w) {
        dl->AddEllipseFilled(ImVec2(x, y + 0.25f * w), ImVec2(0.80f * w + g, 0.62f * w + g), u32(mix(a, z, 0.5f)));
        return;
    }
    float hx[N + 1], hy[N + 1];
    for (int i = 0; i <= N; i++) {
        const float t = float(i) / N;
        float half;
        hy[i] = y0 + (yb - y0) * t;
        if (t < 0.22f) {
            const float q = 1.0f - t / 0.22f;
            half = w * (0.48f + 1.05f * q * q);
        } else {
            const float q = (t - 0.22f) / 0.78f;
            half = w * (0.48f - 0.22f * q + 0.36f * q * q * q);
        }
        hx[i] = half + g;
    }
    hy[0] -= g;
    const ImVec2 uv = dl->_Data->TexUvWhitePixel;
    dl->PrimReserve(N * 6, N * 4);
    for (int i = 0; i < N; i++) {
        const ImU32 c0 = u32(mix(a, z, float(i) / N)), c1 = u32(mix(a, z, float(i + 1) / N));
        const ImDrawIdx base = (ImDrawIdx)dl->_VtxCurrentIdx;
        dl->PrimWriteVtx(ImVec2(x - hx[i], hy[i]), uv, c0);
        dl->PrimWriteVtx(ImVec2(x + hx[i], hy[i]), uv, c0);
        dl->PrimWriteVtx(ImVec2(x + hx[i + 1], hy[i + 1]), uv, c1);
        dl->PrimWriteVtx(ImVec2(x - hx[i + 1], hy[i + 1]), uv, c1);
        dl->PrimWriteIdx(base); dl->PrimWriteIdx((ImDrawIdx)(base + 1)); dl->PrimWriteIdx((ImDrawIdx)(base + 2));
        dl->PrimWriteIdx(base); dl->PrimWriteIdx((ImDrawIdx)(base + 2)); dl->PrimWriteIdx((ImDrawIdx)(base + 3));
    }
    dl->AddEllipseFilled(ImVec2(x, yb), ImVec2(r + g, ry + g), u32(mix(a, z, 0.92f)));
}

/* Runs where the paint pooled: n of them off a stroke's bottom edge
 * y between x0 and x1, each its own length, each Encore's drip (above).
 * g grows every run, so the same call with the same seed draws the ink
 * keyline under the paint. The paint at each run's top is the stroke's
 * own colour there, and it deepens toward cb as it falls. */
void spray_drips(ImDrawList *dl, float x0, float x1, float y, ImVec4 ca, const ImVec4 *cm, ImVec4 cb,
                 unsigned seed, int n, float len0, float len1, float dw, float g = 0.0f)
{
    Speckle rnd(seed * 7u + 3u);
    const float w = x1 - x0;
    for (int k = 0; k < n; k++) {
        const float t = (float(k) + 0.25f + 0.5f * rnd.next()) / float(n);
        const float x = x0 + w * t, len = len0 + (len1 - len0) * rnd.next();
        const ImVec4 c = stroke_col(ca, cm, cb, t);
        /* a little wider and longer than the old runs, so the shoulder
         * and the bead still read at the menu's small sizes */
        hk_drip_im(dl, x + dw * 0.5f, y, len * 1.2f + 2.0f * dw, dw * 1.35f, g, u32(c), u32(mix(c, cb, 0.55f)));
    }
}

/* The focused row's band, sprayed on in the HUD's yellow (yours,
 * live) with paint run down from it, keylined in ink as every HUD
 * shape is: the same seed draws the keyline a little larger first,
 * so the ragged edge and the runs line up. seed (the row index)
 * shapes the edge, so each row's paint is its own. */
void spray_band(ImDrawList *dl, ImVec2 p0, ImVec2 p1, int seed, float u)
{
    const float k = 1.6f * u, x0 = p0.x + (p1.x - p0.x) * 0.25f;
    /* Same x run as the paint, so each slice's jitter matches the
     * paint's slice for slice; the two ends get their keyline as a
     * cap. */
    spray_stroke(dl, ImVec2(p0.x, p0.y - k), ImVec2(p1.x, p1.y + k), kHkInk, nullptr, kHkInk,
                 unsigned(seed), u, 1.4f * u, 0.0f, 0.0f);
    dl->AddRectFilled(ImVec2(p0.x - k, p0.y - k), ImVec2(p0.x + 0.5f, p1.y + k), u32(kHkInk));
    dl->AddRectFilled(ImVec2(p1.x - 0.5f, p0.y - k), ImVec2(p1.x + k, p1.y + k), u32(kHkInk));
    spray_drips(dl, x0, p1.x, p1.y, kHkInk, nullptr, kHkInk, unsigned(seed), 5, 5.0f * u + k, 15.0f * u + k,
                2.6f * u, k);
    spray_stroke(dl, p0, p1, kHkYelT, nullptr, kHkYelB, unsigned(seed), u, 1.4f * u, 0.0f, 0.0f);
    spray_drips(dl, x0, p1.x, p1.y, kHkYelT, nullptr, kHkYelB, unsigned(seed), 5, 5.0f * u, 15.0f * u, 2.6f * u);
}

/* JUMP strip names: a section's label without its "(RESTART)"-style
 * note or a leading LIVE, so the strip stays one line. */
void jump_name(char *out, size_t n, const char *label)
{
    if (!strncmp(label, "LIVE ", 5)) label += 5;
    snprintf(out, n, "%s", label);
    if (char *p = strstr(out, " (")) *p = '\0';
}

/* The help chip's test: explicit row metadata only
 * (DK_ROW_F_NEXTSTART on the row, or on its section), never prose
 * inference -- RESET ALL SETTINGS mentions next-start settings in
 * its tip but itself changes live settings at once, so it carries
 * no flag and gets no chip. */
bool applies_next_start(const DkRow *rows, int i)
{
    if (rows[i].flags & DK_ROW_F_NEXTSTART) return true;
    for (int j = i; j >= 0; j--)
        if (rows[j].kind == DK_R_SECTION) return (rows[j].flags & DK_ROW_F_NEXTSTART) != 0;
    return false;
}

void build_menu(int fb_w, int fb_h)
{
    if (g_reopen) {  // the menu was shut and opened again: re-arm the focus restore
        g_reopen = false;
        g_page_seen = -1;
    }
    int npages = 0;
    const DkPage *pages = dk_menu_pages(&npages);
    const float u = menu_u(fb_w, fb_h);  // the UI's scale step (a finger's on a touch panel)
    ImDrawList *wdl = nullptr;

    /* Pages move on the bumpers, as they always have -- when no
     * modal is up and no choice list is open to eat the press. */
    int page = dk_menu_page();
    if (dk_menu_modal_action() == DK_ACT_NONE && g_choice_row < 0) {
        /* Edge only, no key repeat: IsKeyPressed repeats by default
         * past KeyRepeatDelay, so a bumper held a few hundred ms
         * stepped several pages. One press, one page, as ZL/ZR
         * already step sections. The d-pad has no page path at
         * all (this is the only set_page caller), so a held or
         * repeating bumper was the one route to a page changing
         * under row navigation. */
        if (ImGui::IsKeyPressed(ImGuiKey_GamepadL1, false))
            dk_menu_set_page(page - 1);
        else if (ImGui::IsKeyPressed(ImGuiKey_GamepadR1, false))
            dk_menu_set_page(page + 1);
        page = dk_menu_page();
    }
    if (page != g_page_seen) {
        g_page_seen = page;
        g_choice_row = -1;
        g_focus_row = dk_menu_focus_row();
        g_restore_row = g_focus_row;
        g_restore_age = 0;
        /* Focus alone does not scroll: SetFocusID moves the pad,
         * not the pane, so a remembered row could sit off-screen
         * or as a sliver at an edge. The row is scrolled into
         * full view when it is drawn (note_focus). */
        g_reveal_row = g_focus_row;
        g_jump_row = -1;
    }
    const DkPage &pg = pages[page];
    dk_menu_ach_set_ready(ach_live() != nullptr);
    if (dk_menu_ach_open_take()) s_ach_dismissed = false;  // the page's OPEN row
    if (page != dk_menu_ach_page()) {
        s_ach_dismissed = false;
        if (s_ban_phase == 0) ach_card_release();
    }
    if (ach_card_up(page)) { ach_card_frame(fb_w, fb_h); return; }
    const DkRow *rows = pg.rows;
    const bool graffiti = dk_menu_look() == 1;  /* MENU LOOK, once a frame */

    /* GRAFFITI's JUMP strip and its ZL/ZR steps work from the page's
     * sections. Rows ahead of the first SECTION count as one, named
     * for their first row (the Developer page's STATUS read-out). */
    int nsec = 0, sec_row[64];
    char sec_name[64][32];
    if (graffiti) {
        for (int i = 0; i < pg.nrows && nsec < 64; i++) {
            if (rows[i].kind != DK_R_SECTION && i != 0) continue;
            jump_name(sec_name[nsec], sizeof sec_name[0], rows[i].label);
            sec_row[nsec++] = i;
        }
    }
    /* Not on a touch screen (0.2.9): the plates can't be tapped and
     * the triggers they name are on no phone, so the row only took
     * height from the list. A pad still steps sections with ZL/ZR. */
    const bool jump_strip = nsec >= 2 && !touch_overlay();
    auto section_of = [&](int row) {
        int k = 0;
        for (int j = 0; j < nsec; j++)
            if (sec_row[j] <= row) k = j;
        return k;
    };
    /* A row the pad can land on: the same gates the rows loop
     * applies. GRAFFITI's INFO rows are focusable, so their help
     * stays reachable; a hidden (disabled) INFO row is not live. */
    auto row_live = [&](int j) -> bool {
        const DkRow &r = rows[j];
        if (r.kind == DK_R_SECTION) return false;
        const unsigned f = dk_menu_row_flags(&r);
        if (f & DK_ROW_F_TPGATE) return dk_menu_tp_ready() != 0;
        if (f & DK_ROW_F_MAP) return dk_menu_map_avail() != 0;
        return !r.enabled || r.enabled(r.arg) != 0;
    };
    /* First live row inside section k alone: an empty section (no
     * live rows) is skipped by the step, never landed on by
     * crossing into the section after it. */
    auto first_live_in = [&](int k) {
        const int end = k + 1 < nsec ? sec_row[k + 1] : pg.nrows;
        for (int j = sec_row[k]; j < end; j++)
            if (row_live(j)) return j;
        return -1;
    };
    /* ZL and ZR step a section back or on. Nothing else in the menu
     * reads the triggers (xinput_device.c's menu path), so they are
     * free. ZL from inside a section lands on its first row first,
     * as a page-up does; a second ZL goes on to the one before. The
     * focus moves through the same restore the page switch uses. */
    if (nsec >= 2 && dk_menu_modal_action() == DK_ACT_NONE && g_choice_row < 0) {
        const int d = ImGui::IsKeyPressed(ImGuiKey_GamepadL2, false) ? -1
                    : ImGui::IsKeyPressed(ImGuiKey_GamepadR2, false) ? 1 : 0;
        if (d) {
            const int cur = g_focus_row >= 0 ? g_focus_row : 0, cs = section_of(cur);
            const int head = first_live_in(cs);
            int ts = d > 0 ? cs + 1 : (head >= 0 && head < cur ? cs : cs - 1);
            int tr = -1;
            for (; ts >= 0 && ts < nsec; ts += d > 0 ? 1 : -1) {
                tr = first_live_in(ts);
                if (tr >= 0) break;
                if (d < 0 && ts == cs) break;  /* ZL to own head: no skip past */
            }
            if (tr >= 0 && ts >= 0 && ts < nsec) {
                g_restore_row = tr;
                g_restore_age = 0;
                g_jump_row = sec_row[ts];
            }
        }
    }

    float pw = fb_w * 0.86f, ph = fb_h * 0.86f;
    float px = (fb_w - pw) * 0.5f, py = (fb_h - ph) * 0.5f;
    if (dk_ui_menu_panel) dk_ui_menu_panel(fb_w, fb_h, &px, &py, &pw, &ph);
    g_panel_min = ImVec2(px, py);
    g_panel_max = ImVec2(px + pw, py + ph);
    const bool touch = touch_overlay();
    /* A desktop mouse works the panel's chrome the way a finger
     * works the touch panel's: clickable tabs, a close button, its
     * own cancel in a capture prompt. The layouts stay each screen's
     * own; only the answering is shared. */
    const bool mouse_ui = mouse_live();
    const bool pointer_ui = touch || mouse_ui;
    /* A phone held flat (0.2.10): a touch panel under 560 design
     * pixels tall. That is every phone at its real density -- the
     * screen's dpi (dk_ui_touch_scale) puts one held flat at 370 to
     * 400 -- where the full header, the help strip's name line and
     * the tap hint left the list about two rows and the help no line
     * of its words. Its chrome is trimmed instead of its type: a
     * smaller title, stripe, close button and tabs, the APPLIES NEXT
     * START chip beside the row's name, and no tap hint under the
     * panels while no controller is in (the close button and a tap
     * on the dimmed game already say it). A tablet keeps it all. */
    const bool compact = touch && ph < 560.0f * u;
    const bool hint_gone = compact && !(dk_ui_pad_connected && dk_ui_pad_connected());
    /* Touch: each list's scrollbar is its scroll strip, wide enough
     * for a thumb (about 9 mm on a phone), and a press anywhere on it
     * puts the list there rather than paging; the pad screen keeps its
     * own thin bar. */
    ImGui::GetStyle().ScrollbarSize = touch ? 24.0f * u : 12.0f;
    ImGui::GetIO().ConfigScrollbarScrollByPage = !touch;
    /* Touch: every row, box and choice is a finger's height (about
     * 40 dp with an 18 dp type), not the pad screen's thin frame;
     * the pad screen keeps the values set up in the style above. */
    ImGui::GetStyle().FramePadding = touch ? ImVec2(10.0f * u, 11.0f * u) : ImVec2(10.0f, 6.0f);
    ImGui::GetStyle().ItemSpacing = touch ? ImVec2(12.0f * u, 8.0f * u) : ImVec2(12.0f, 8.0f);
    ImGui::GetStyle().GrabMinSize = touch ? 28.0f * u : 12.0f;  /* 12: ImGui's own, which the pad screen keeps */
    /* A touch panel's close button sits at the header's right end,
     * clear of the frame's cut corner, with SETTINGS and the frame's
     * bar marks moved in beside it (Phantom Tracks' header has its
     * close button in the same place). */
    const float close_sz = pointer_ui ? (compact ? 40.0f : 48.0f) * u : 0.0f;
    const float close_inset = pointer_ui ? 14.0f * u : 0.0f;  /* the cut corner's reach */
    const float close_room = pointer_ui ? close_sz + close_inset + 14.0f * u : 0.0f;
    /* The badge sticker's width: the mock's 96u at a touch under
     * (88u since Dec 21, 2026: the owner asked for it a touch
     * smaller), or 60u on a touch screen's shorter header (66u in
     * 0.2.9, shrunk with the rest). */
    const float badge_w = (touch ? 60.0f : 88.0f) * u;
    if (touch) {
        /* Phantom Tracks' scrim: the game dimmed behind the panel,
         * under every window, so the panel reads as on top and a tap
         * out on the dim shuts it. */
        ImGui::GetBackgroundDrawList()->AddRectFilled(ImVec2(0.0f, 0.0f), ImVec2(float(fb_w), float(fb_h)),
                                                      IM_COL32(0, 0, 0, 0x61));
    }
    ImGui::SetNextWindowPos(ImVec2(px, py), ImGuiCond_Always);
    ImGui::SetNextWindowSize(ImVec2(pw, ph), ImGuiCond_Always);
    /* GRAFFITI v4: ImGui's own field (the skin's teal, rounded) is
     * switched off and the window is drawn as one HUD plate below. */
    if (graffiti) {
        ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0, 0, 0, 0));
        ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(0, 0, 0, 0));
    }
    const bool shown = ImGui::Begin("##jsrf_menu", nullptr,
                      ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
                      ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings |
                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    if (graffiti) ImGui::PopStyleColor(2);
    if (!shown) {
        ImGui::End();
        return;
    }
    ImGui::PushFont(nullptr, 17.0f * u);
    wdl = ImGui::GetWindowDrawList();
    if (graffiti) {
        /* The frame: the HUD's tile cut (top right and bottom left)
         * at the window's scale, keylined in ink with its drop
         * shadow (the badge holds the left corner). Upright: a lean
         * this wide would push the panes off their columns. Drawn
         * first, so every row and pane sits on it. */
        const ImVec2 wp = ImGui::GetWindowPos(), ws = ImGui::GetWindowSize();
        ImVec2 fr[6];
        const int n = hk_cut(fr, wp.x, wp.y, ws.x, ws.y, 0.0f, 22.0f * u);
        wdl->PushClipRectFullScreen();
        hk_shape(wdl, fr, n, 2.5f * u, kHkFrameT, kHkFrameB);
        wdl->PopClipRect();
    }

    /* ── Header: the title and SETTINGS ── */
    float title_x = ImGui::GetCursorScreenPos().x;  /* where GRAFFITI's stripe starts */
    ImVec2 close_at(0.0f, 0.0f);
    {
        float y0 = ImGui::GetCursorPosY();
        close_at = ImVec2(ImGui::GetWindowPos().x + ImGui::GetWindowWidth() - ImGui::GetStyle().WindowPadding.x
                              - close_sz - close_inset,
                          ImGui::GetCursorScreenPos().y + 2.0f * u);
        if (graffiti) {
            /* Lettered, not typeset: the title bold and leaning, a
             * size up, starting right of the badge where the skin
             * puts one, with the HUD score's finish (keyline and
             * shadow). JSRF in the HUD's white, the rest in its
             * yellow. */
            ImVec2 hp = ImGui::GetCursorScreenPos();
            /* 0.2.9, touch: a shorter header, so the list and its
             * help get the height. The title a size down (30u, the
             * badge with it, below), and fitted to the room left of
             * the close button; SETTINGS only where it fits beside
             * the title, never over it. */
            const float right = ImGui::GetWindowPos().x + ImGui::GetWindowWidth() - ImGui::GetStyle().WindowPadding.x
                              - close_room;
            title_x = hp.x + (dk_menu_skin_ok() ? (touch ? badge_w + 8.0f * u : 96.0f * u) : 0.0f);
            float ts = (touch ? (compact ? 24.0f : 30.0f) : 40.0f) * u;
            {
                const float tw = letter_w("JSRF ", ts, u) + 4.0f * u + letter_w("ENCORE", ts, u);
                const float room = right - 6.0f * u - title_x;
                if (touch && tw > room && room > 0.0f) ts *= room / tw;
            }
            float w1 = hk_letter(wdl, ImVec2(title_x, hp.y), "JSRF ", ts, u32(kHkWhite), u);
            const float t_end = title_x + w1 + 4.0f * u
                              + hk_letter(wdl, ImVec2(title_x + w1 + 4.0f * u, hp.y), "ENCORE", ts, u32(kHkYelT), u);
            const float sw = letter_w("SETTINGS", 15.0f * u, u);
            const float sx = right - sw - 6.0f * u;
            if (!touch || sx > t_end + 12.0f * u)
                hk_letter(wdl, ImVec2(sx, hp.y + (touch ? 6.0f : 12.0f) * u), "SETTINGS", 15.0f * u, u32(kHkWhite), u);
            ImGui::SetCursorPosY(y0 + ts + 2.0f * u);
        } else if (dk_menu_skin_ok()) {
            /* The title in the game's own font, with room at the
             * left for the badge sticker (drawn over the corner
             * once the tabs are in, below). SETTINGS is right-
             * aligned by its game-font width, as the text it
             * replaces was by its own. Layout height is unchanged:
             * the same 34-unit line the text title took. */
            ImVec2 hp = ImGui::GetCursorScreenPos();
            float settings_x = ImGui::GetWindowWidth() - ImGui::GetStyle().WindowPadding.x
                             - dk_menu_game_text_width("SETTINGS", 13.0f * u) - close_room;
            dk_menu_draw_game_text(wdl, ImVec2(ImGui::GetWindowPos().x + settings_x, hp.y + 9.0f * u),
                                   "SETTINGS", 13.0f * u, u32(kMutedBright));
            ImGui::PushFont(nullptr, 34.0f * u);
            float th = ImGui::GetTextLineHeight();
            ImGui::PopFont();
            float ty = hp.y + (th - 27.0f * u) * 0.5f;
            float w1 = dk_menu_draw_game_text(wdl, ImVec2(hp.x + 96.0f * u, ty),
                                              "JSRF ", 27.0f * u, u32(kTitle));
            dk_menu_draw_game_text(wdl, ImVec2(hp.x + 96.0f * u + w1 + 2.0f * u, ty),
                                   "ENCORE", 27.0f * u, u32(kEncoreYel));
            ImGui::SetCursorPosY(y0 + th + 6.0f * u);
        } else {
            float settings_x = ImGui::GetWindowWidth() - ImGui::GetStyle().WindowPadding.x
                             - ImGui::CalcTextSize("SETTINGS").x - close_room;
            ImGui::SetCursorPos(ImVec2(settings_x, y0 + 8.0f * u));
            ImGui::TextColored(kMuted, "SETTINGS");
            ImGui::SetCursorPos(ImVec2(ImGui::GetStyle().WindowPadding.x, y0));
            ImGui::PushFont(nullptr, 34.0f * u);
            ImGui::TextColored(kTitle, "JSRF ");
            ImGui::SameLine(0.0f, 0.0f);
            ImGui::TextColored(kEncoreYel, "ENCORE");
            float th = ImGui::GetTextLineHeight();
            ImGui::PopFont();
            ImGui::SetCursorPosY(y0 + th + 6.0f * u);
        }
    }
    if (pointer_ui) {
        /* The ✕: a HUD plate (black, keylined, corners cut) with the
         * cross in white, or the CLASSIC chip. A tap shuts the menu,
         * as the scrim and Back do. Drawn by hand: the fonts carry
         * no ✕ glyph. */
        const ImVec2 keep = ImGui::GetCursorPos();
        ImGui::SetCursorScreenPos(close_at);
        ImGui::PushItemFlag(ImGuiItemFlags_NoNav, true);
        const bool hit = ImGui::InvisibleButton("##close", ImVec2(close_sz, close_sz));
        const bool held = ImGui::IsItemActive();
        ImGui::PopItemFlag();
        ImGui::SetCursorPos(keep);
        const ImVec2 a = close_at, b(close_at.x + close_sz, close_at.y + close_sz);
        if (graffiti) {
            ImVec2 q[6];
            const int n = hk_cut(q, a.x, a.y, close_sz, close_sz, 0.0f, 7.0f * u);
            hk_shape(wdl, q, n, 1.5f * u, held ? kHkEmpty : kHkStrip, held ? kHkEmpty : kHkStrip);
        } else {
            wdl->AddRectFilled(a, b, u32(held ? kActFace : kChipFace), 4.0f * u);
            wdl->AddRect(a, b, u32(kChipEdge), 4.0f * u, 1.0f, 0);
        }
        const float c = close_sz * 0.28f;
        const ImVec2 m((a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f);
        const ImU32 xc = u32(graffiti ? kHkWhite : kTitle);
        wdl->AddLine(ImVec2(m.x - c, m.y - c), ImVec2(m.x + c, m.y + c), xc, 3.0f * u);
        wdl->AddLine(ImVec2(m.x - c, m.y + c), ImVec2(m.x + c, m.y - c), xc, 3.0f * u);
        if (hit && g_choice_row < 0 && dk_menu_modal_action() == DK_ACT_NONE) xbox_MenuSetOpen(0);
    }
    /* ── The spray stripe: three bands, stepped ends ── */
    if (graffiti) {
        /* One stroke, sprayed, under the title only, with paint run
         * down off it: the HUD's cyan, deep at the left and lit at
         * the right, keylined in ink as the HUD's tag drip is (the
         * same seed draws the keyline first, so the edges match).
         * With the skin live the game's TV-static patch is laid over
         * it faintly, so the paint has the same grain as CLASSIC's
         * bands. */
        ImVec2 p = ImGui::GetCursorScreenPos();
        float x1 = p.x + ImGui::GetContentRegionAvail().x;
        /* Touch: the close plate hangs into the stripe's band at
         * the header's right end, so the stripe (and its drips,
         * which share x1) stops clear of it instead of running
         * underneath. */
        if (touch && x1 > close_at.x - 8.0f * u) x1 = close_at.x - 8.0f * u;
        const float h = (compact ? 5.0f : 7.0f) * u, y = p.y + 3.0f * u;
        const float k = 1.5f * u;
        const float drip0 = (compact ? 4.0f : 6.0f) * u, drip1 = (compact ? 10.0f : 16.0f) * u;
        spray_stroke(wdl, ImVec2(title_x, y - k), ImVec2(x1, y + h + k), kHkInk, nullptr, kHkInk, 7u, u,
                     1.6f * u, 0.0f, 0.0f);
        wdl->AddRectFilled(ImVec2(title_x - k, y - k), ImVec2(title_x + 0.5f, y + h + k), u32(kHkInk));
        wdl->AddRectFilled(ImVec2(x1 - 0.5f, y - k), ImVec2(x1 + k, y + h + k), u32(kHkInk));
        spray_drips(wdl, title_x, x1, y + h, kHkInk, nullptr, kHkInk, 7u, 5, drip0 + k, drip1 + k,
                    2.4f * u, k);
        spray_stroke(wdl, ImVec2(title_x, y), ImVec2(x1, y + h), kHkCyanB, nullptr, kHkCyanT, 7u, u,
                     1.6f * u, 0.0f, 0.0f);
        if (dk_menu_skin_ok()) {
            ImVec2 uv0, uv1;
            dk_menu_skin_sprite_uv(DK_SPR_STATIC, uv0, uv1);
            wdl->AddImage(dk_menu_skin_atlas_ref(), ImVec2(title_x, y), ImVec2(x1, y + h), uv0, uv1,
                          u32(ImVec4(1.0f, 1.0f, 1.0f, 0.22f)));
        }
        spray_drips(wdl, title_x, x1, y + h, kHkCyanB, nullptr, kHkCyanT, 7u, 5, drip0, drip1, 2.4f * u);
        ImGui::Dummy(ImVec2(x1 - p.x, h + (touch ? (compact ? 6.0f : 10.0f) : 14.0f) * u));
    } else {
        ImVec2 p = ImGui::GetCursorScreenPos();
        /* Skin bands run a unit taller (build H): the mock's
         * stripe is chunkier than the shipped 3u bands, which read
         * thin under the title. The fallback keeps its 3u. */
        float w = ImGui::GetContentRegionAvail().x,
              sh = (dk_menu_skin_ok() ? 4.0f : 3.0f) * u;
        /* Touch: the same stop as the spray stripe's -- the bands
         * end clear of the close plate, not under it. */
        if (touch && p.x + w > close_at.x - 8.0f * u) w = close_at.x - 8.0f * u - p.x;
        if (dk_menu_skin_ok()) {
            /* The game's TV-static texture, tinted per band, in
             * the same stepped layout as the flat bands. Build I:
             * the grain sweeps. The game's loading screen is a
             * code-composed composition -- a cyan field whose
             * NOW LOADING art is moved by the game's code (its
             * data file, Media/Progress/Progress.dat, holds
             * sprite models and no textures at all; see the build
             * I survey) -- so there is no animated asset to lift.
             * This replicates that mechanism with the game's own
             * art: the texture window ping-pongs across the static
             * patch, drawn in two segments so the wrap stays
             * inside the sprite. One phase drives all three
             * bands -- the composition moves as one field, the
             * cyan (the loading screen's colour) on top. */
            ImVec2 uv0, uv1;
            dk_menu_skin_sprite_uv(DK_SPR_STATIC, uv0, uv1);
            ImTextureRef at = dk_menu_skin_atlas_ref();
            double t = ImGui::GetTime();
            double cyc = t / 6.0;
            double ph = cyc - double((long long)cyc);
            float tri = ph < 0.5 ? float(ph * 2.0) : float(2.0 - ph * 2.0);
            float off = tri * 0.45f;   /* of the sprite's width */
            auto band = [&](float bx, float by, float bw, float bh, ImU32 tint) {
                if (off <= 0.001f) {
                    wdl->AddImage(at, ImVec2(bx, by), ImVec2(bx + bw, by + bh), uv0, uv1, tint);
                    return;
                }
                float du = (uv1.x - uv0.x) * off;
                float split = bw * (1.0f - off);
                wdl->AddImage(at, ImVec2(bx, by), ImVec2(bx + split, by + bh),
                              ImVec2(uv0.x + du, uv0.y), uv1, tint);
                wdl->AddImage(at, ImVec2(bx + split, by), ImVec2(bx + bw, by + bh),
                              uv0, ImVec2(uv0.x + du, uv1.y), tint);
            };
            band(p.x, p.y, w, sh, u32(kCyan));
            band(p.x, p.y + sh, w * 0.93f, sh, u32(kOrange));
            band(p.x, p.y + 2.0f * sh, w * 0.86f, sh, u32(kMagenta));
        } else {
            wdl->AddRectFilled(p, ImVec2(p.x + w, p.y + sh), u32(kCyan));
            wdl->AddRectFilled(ImVec2(p.x, p.y + sh), ImVec2(p.x + w * 0.93f, p.y + 2.0f * sh), u32(kOrange));
            wdl->AddRectFilled(ImVec2(p.x, p.y + 2.0f * sh), ImVec2(p.x + w * 0.86f, p.y + 3.0f * sh), u32(kMagenta));
        }
        ImGui::Dummy(ImVec2(w, 3.0f * sh + 4.0f * u));
    }
    /* ── The tabs: colour-block plates. The bumpers move pages, so
     * the pad's focus never leaves the rows, exactly as the
     * hand-drawn menu had it; a pointer (a finger, or the desktop's
     * mouse) answers them directly, as it does on a touch panel. ── */
    {
        /* Left-packed with one even gap. The row used to spread
         * the tabs across the full width by dividing the leftover
         * space between them (space-between), which read as
         * scruffy next to the left-packed rows below and made the
         * gaps depend on the page names' widths; the plates now
         * sit shoulder to shoulder like the rest of the layout.
         * The active tab's orange plate + marker are unchanged. */
        float pad = 12.0f * u, tab_h = (touch ? (compact ? 40.0f : 46.0f) : 32.0f) * u;
        float widths[16];
        bool gtext[16];
        const bool skin = dk_menu_skin_ok();
        for (int i = 0; i < npages && i < 16; i++) {
            /* A page name the game font covers is drawn in it;
             * any other keeps the plate's own text (none today --
             * every page name is plain capitals). */
            gtext[i] = skin && dk_menu_game_text_covered(pages[i].name);
            widths[i] = (gtext[i] ? dk_menu_game_text_width(pages[i].name, 14.0f * u)
                                  : ImGui::CalcTextSize(pages[i].name).x)
                      + 2.0f * pad + (i == page ? 14.0f * u : 0.0f);
            if (graffiti)  /* lettered at the sticker's size, room for the lifted corner */
                widths[i] = letter_w(pages[i].name, (i == page ? 18.0f : 14.0f) * u, u)
                          + 2.0f * pad + (i == page ? 14.0f : 6.0f) * u;
        }
        /* 0.2.9, touch: the tabs sit in a strip that scrolls sideways
         * (a drag across it, feed_pointer), since a phone held flat
         * can't fit every page's tab; the open page's tab is kept in
         * view. Drawn on the strip's own list so the strip clips it. */
        ImDrawList *tdl = wdl;
        static int tabs_seen_page = -1;
        const bool tab_strip = touch;
        if (tab_strip) {
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(4.0f * u, 4.0f * u));
            ImGui::BeginChild("##tabs", ImVec2(0.0f, tab_h + 8.0f * u), ImGuiChildFlags_None,
                              ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_HorizontalScrollbar
                                  | ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoScrollWithMouse);
            ImGui::PopStyleVar();
            tdl = ImGui::GetWindowDrawList();
        }
        const float gap = 10.0f * u;
        int tab_hit = -1;
        for (int i = 0; i < npages && i < 16; i++) {
            if (i) ImGui::SameLine(0.0f, gap);
            bool on = i == page;
            /* A game-font tab's plate carries an invisible ID
             * ("##NAME": no display text, a unique ID), so the
             * plates never share one widget ID. */
            char tab_id[64];
            snprintf(tab_id, sizeof tab_id, "##%s", pages[i].name);
            if (graffiti) {
                /* The tab as a HUD plate: the plate keeps its place
                 * in the layout but draws nothing; the HUD's slanted
                 * shape with its corners cut goes over its rect,
                 * keylined, with a shadow. Closed pages are black,
                 * lettered white; the open page is the big yellow
                 * one, lettered in ink a size up, standing taller
                 * and with a deeper cut, the HUD's BOOST READY
                 * plate. */
                const ImVec4 none{0.0f, 0.0f, 0.0f, 0.0f};
                ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.0f);
                /* On a touch screen a tab is a tab: a tap opens its
                 * page (the bumpers still step them on a pad). A
                 * desktop mouse's click is the same answer. */
                if (plate(tab_id, ImVec2(widths[i], tab_h), none, none) && pointer_ui && !on) tab_hit = i;
                ImGui::PopStyleVar();
                if (tab_strip && on && tabs_seen_page != page) { ImGui::SetScrollHereX(0.5f); tabs_seen_page = page; }
                ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
                if (on) { a.y -= 3.0f * u; b.y += 3.0f * u; }
                else    { a.y += 4.0f * u; b.y -= 4.0f * u; }
                const float th = b.y - a.y, lean = th * 0.30f, ts = (on ? 18.0f : 14.0f) * u;
                ImVec2 sp[6];
                const int n = hk_cut(sp, a.x, a.y, b.x - a.x - lean, th, lean, (on ? 8.0f : 5.0f) * u);
                hk_shape(tdl, sp, n, (on ? 2.0f : 1.5f) * u, on ? kHkYelT : kHkStrip, on ? kHkYelB : kHkStrip);
                const float tw = letter_w(pages[i].name, ts, u);
                letter(tdl, ImVec2((a.x + b.x) * 0.5f - tw * 0.5f, (a.y + b.y) * 0.5f - ts * 0.5f), pages[i].name,
                       ts, u32(on ? kHkInk : kHkWhite), u);
                /* No can here: the big yellow plate already marks
                 * the open page, and the proposal keeps the can for
                 * the selected row alone. */
                continue;
            }
            if (plate(gtext[i] ? tab_id : pages[i].name, ImVec2(widths[i], tab_h),
                      on ? kOrange : kTabFace, on ? kInk : kTabText) && pointer_ui && !on)
                tab_hit = i;
            if (tab_strip && on && tabs_seen_page != page) { ImGui::SetScrollHereX(0.5f); tabs_seen_page = page; }
            ImVec2 rmin = ImGui::GetItemRectMin(), rmax = ImGui::GetItemRectMax();
            if (skin) {
                /* The message-panel's borderless interior as a
                 * wash over the plate (the bordered panel itself
                 * is 46px of art on a 30px plate; its border is
                 * reserved for the big blocks below). */
                ImVec2 uv0, uv1;
                dk_menu_skin_sprite_uv(DK_SPR_PANEL_IN, uv0, uv1);
                tdl->AddImage(dk_menu_skin_atlas_ref(),
                              ImVec2(rmin.x + 1.0f, rmin.y + 1.0f), ImVec2(rmax.x - 1.0f, rmax.y - 1.0f),
                              uv0, uv1,
                              on ? u32(ImVec4(1.0f, 0.45f, 0.20f, 0.50f))
                                 : u32(ImVec4(1.0f, 1.0f, 1.0f, 0.30f)));
            }
            if (on) {
                if (!skin) {
                    /* The shipped active-tab accents: the cyan top
                     * strip and the triangle. With the skin live
                     * both are gone: the spray can
                     * below is the sole selection indicator, with
                     * no accent line beside it. */
                    tdl->AddRectFilled(rmin, ImVec2(rmax.x, rmin.y + 2.0f * u), u32(kCyan));
                    ImVec2 c(rmin.x + 8.0f * u, (rmin.y + rmax.y) * 0.5f);
                    tdl->AddTriangleFilled(ImVec2(c.x, c.y - 5.0f * u), ImVec2(c.x, c.y + 5.0f * u),
                                           ImVec2(c.x + 6.0f * u, c.y), u32(kInk));
                } else {
                    /* The can at the active plate's left edge,
                     * straddling it -- the same placement as the
                     * row cursor, so one glyph marks selection in
                     * both strips. Drawn on the window list: no
                     * child clip can cut it. */
                    ImVec2 uv0, uv1;
                    dk_menu_skin_sprite_uv(DK_SPR_CAN, uv0, uv1);
                    ImVec2 csz = dk_menu_skin_sprite_px(DK_SPR_CAN);
                    float ch = 40.0f * u, cw = ch * csz.x / csz.y;
                    float cy = (rmin.y + rmax.y) * 0.5f;
                    tdl->AddImage(dk_menu_skin_atlas_ref(),
                                  ImVec2(rmin.x - cw * 0.5f, cy - ch * 0.5f),
                                  ImVec2(rmin.x + cw * 0.5f, cy + ch * 0.5f), uv0, uv1);
                }
            }
            if (gtext[i]) {
                float tw = dk_menu_game_text_width(pages[i].name, 14.0f * u);
                float cx = (rmin.x + rmax.x) * 0.5f + (on && !skin ? 7.0f * u : 0.0f);
                dk_menu_draw_game_text(tdl, ImVec2(cx - tw * 0.5f, (rmin.y + rmax.y) * 0.5f - 7.0f * u),
                                       pages[i].name, 14.0f * u, u32(on ? kInk : kTabText));
            }
        }
        /* Taken after the strip is drawn, so this frame stays one
         * page throughout; the next frame builds the new one (and
         * build_menu's page-change path resets the focus and any
         * open list for it). */
        if (tab_strip) {
            ImGui::EndChild();
        }
        if (tab_hit >= 0) dk_menu_set_page(tab_hit);
    }
    /* The badge sticker: drawn last in the header stack, so it
     * sits over the panel corner and the spray band the way the
     * approved mock has it. Its size is the mock's shape at a
     * touch under the mock's size (88x71.5 at the 720p scale
     * step; the owner, Dec 21, 2026: a touch smaller). */
    if (dk_menu_skin_ok()) {
        ImVec2 uv0, uv1;
        dk_menu_skin_sprite_uv(DK_SPR_BADGE, uv0, uv1);
        ImVec2 wp = ImGui::GetWindowPos();
        /* Touch (0.2.9): the header is shorter, so the badge is
         * scaled to it, keeping the sticker's 96:78 shape. */
        wdl->AddImage(dk_menu_skin_atlas_ref(),
                      ImVec2(wp.x + 6.0f * u, wp.y + 3.0f * u),
                      ImVec2(wp.x + 6.0f * u + badge_w, wp.y + 3.0f * u + badge_w * 78.0f / 96.0f), uv0, uv1);
    }
    /* ── GRAFFITI: the JUMP strip, display only (ZL/ZR do the
     * stepping, above). A small HUD plate per section, black, the
     * one holding the focus in the HUD's cyan (where you are, as the
     * HUD's lap pips). A page whose plates would not fit on one line
     * shows the run around the focus. ── */
    if (jump_strip) {
        ImGui::Dummy(ImVec2(0.0f, 2.0f * u));
        ImVec2 p = ImGui::GetCursorScreenPos();
        const float h = 20.0f * u, fs = 12.0f * u, gap = 6.0f * u, cy = p.y + h * 0.5f;
        const float avail = ImGui::GetContentRegionAvail().x;
        ImFont *f = ImGui::GetFont();
        float pw[32], x = p.x + 4.0f * u;
        x += letter(wdl, ImVec2(x, cy - 5.5f * u), "JUMP", 11.0f * u, u32(kMutedBright), u) + 12.0f * u;
        const float keys_w = f->CalcTextSizeA(fs, FLT_MAX, 0.0f, touch ? "LT  RT" : "ZL  ZR").x + 12.0f * u;
        for (int k = 0; k < nsec; k++) pw[k] = f->CalcTextSizeA(fs, FLT_MAX, 0.0f, sec_name[k]).x + 18.0f * u;
        const int cs = section_of(g_focus_row >= 0 ? g_focus_row : 0);
        int k0 = cs, k1 = cs + 1;
        float run = pw[cs];
        for (bool grew = true; grew;) {
            grew = false;
            if (k1 < nsec && run + gap + pw[k1] <= p.x + avail - keys_w - x) { run += gap + pw[k1++]; grew = true; }
            if (k0 > 0 && run + gap + pw[k0 - 1] <= p.x + avail - keys_w - x) { run += gap + pw[--k0]; grew = true; }
        }
        for (int k = k0; k < k1; k++) {
            const ImVec2 a(x, cy - h * 0.5f + 1.0f * u), b(x + pw[k], cy + h * 0.5f - 1.0f * u);
            const float jh = b.y - a.y, lean = jh * 0.30f;
            ImVec2 jp[4];
            hk_para(jp, a.x, a.y, b.x - a.x - lean, jh, lean);
            hk_shape(wdl, jp, 4, 1.2f * u, k == cs ? kHkCyanT : kHkStrip, k == cs ? kHkCyanB : kHkStrip);
            letter(wdl, ImVec2(a.x + 9.0f * u, cy - fs * 0.5f), sec_name[k], fs,
                   u32(k == cs ? kHkInk : kHkWhite), u);
            if (mouse_ui) {
                /* The plates are drawn, not widgets: an invisible
                 * button in each one's rect makes it a step to its
                 * section, with the triggers' own landing (the
                 * section's first live row restored, its head
                 * scrolled to the top). The layout cursor is saved
                 * and put back -- the strip is drawn by hand and the
                 * Dummy below keeps its height. InvisibleButton is
                 * NoNav in this ImGui unless asked, so the pad's
                 * focus is untouched. */
                const ImVec2 keep = ImGui::GetCursorPos();
                char jid[32];
                snprintf(jid, sizeof jid, "##jump%d", k);
                ImGui::SetCursorScreenPos(a);
                if (ImGui::InvisibleButton(jid, ImVec2(b.x - a.x, b.y - a.y))
                    && dk_menu_modal_action() == DK_ACT_NONE && g_choice_row < 0) {
                    const int tr = first_live_in(k);
                    if (tr >= 0) {
                        g_restore_row = tr;
                        g_restore_age = 0;
                        g_jump_row = sec_row[k];
                    }
                }
                ImGui::SetCursorPos(keep);
            }
            x += pw[k] + gap;
        }
        hk_letter(wdl, ImVec2(x + 6.0f * u, cy - fs * 0.5f), touch ? "LT  RT" : "ZL  ZR", fs, u32(kHkWhite), u);
        ImGui::Dummy(ImVec2(avail, h + 4.0f * u));
    }

    /* ── The body: rows and help on their own sub-panels ── */
    const float footer_h = hint_gone ? 0.0f : 38.0f * u;
    /* The frame's bottom-left corner is cut on the diagonal
     * (22u); whatever ends at the body's bottom left must clear
     * it. The window padding is a raw 20x16 px, which at a touch
     * panel's scale step is only a few units, so reserve what
     * the diagonal still needs (nothing where it already
     * clears). */
    const float cut_need = 26.0f * u - (ImGui::GetStyle().WindowPadding.x
                                      + ImGui::GetStyle().WindowPadding.y);
    const float cut_res = cut_need > 0.0f ? cut_need : 0.0f;
    const float body_all = ImGui::GetContentRegionAvail().y - footer_h - (hint_gone ? 0.0f : 6.0f * u) - cut_res;
    /* A touch panel is narrow and its type is finger-sized, so the
     * rows take the whole width and the help pane becomes a strip
     * under them (the focused row's name and words, scrolled by a
     * drag when they run long). A pad screen keeps rows and help
     * side by side. */
    /* 0.2.9: the strip gets the height the JUMP row and the shorter
     * header gave back, enough for the row's name and three or four
     * lines of its words (it was a name and a sliver before). */
    const float help_strip = touch ? std::fmin(body_all * 0.36f, 170.0f * u) : 0.0f;
    const float body_h = touch ? body_all - help_strip - ImGui::GetStyle().ItemSpacing.y : body_all;
    const float rows_w = touch ? ImGui::GetContentRegionAvail().x : ImGui::GetContentRegionAvail().x * 0.60f;
    /* A core modal (map jump confirm, cheat warning, ...) is armed.
     * Sampled here, after page handling: landing on the Cheats page
     * arms the warning inside set_page, and a choice pick arms its
     * confirm during last frame's popup block -- both must count
     * from this frame's first row on. While a modal is up the rows
     * still draw, but the focus machinery below stands down (see
     * note_focus): the dialog owns the pad. */
    const bool modal_up = dk_menu_modal_action() != DK_ACT_NONE;
    /* Shared engine state, sampled once a frame at most (the map
     * rows share one availability query, the teleport rows one
     * ready query), never once per row. */
    int snap_map_avail = -1, snap_tp_ready = -1;
    int focused_now = -1;
    /* GRAFFITI's panes are the HUD's black, edged in its ink. */
    ImGui::PushStyleColor(ImGuiCol_ChildBg, graffiti ? kHkStrip : kRowsFace);
    ImGui::PushStyleColor(ImGuiCol_Border, graffiti ? kHkInk : kRowsEdge);
    /* v4: the rows pane's scrollbar as a HUD gauge (the empty grey
     * track, a cyan grab while it moves) and square frames, so the
     * checkboxes and the scrollbar stop being the menu's last rounded
     * shapes. Popped with the pane. */
    if (graffiti) {
        ImGui::PushStyleColor(ImGuiCol_ScrollbarBg, ImVec4(0, 0, 0, 0));
        ImGui::PushStyleColor(ImGuiCol_ScrollbarGrab, kHkEmpty);
        ImGui::PushStyleColor(ImGuiCol_ScrollbarGrabHovered, kHkCyanB);
        ImGui::PushStyleColor(ImGuiCol_ScrollbarGrabActive, kHkCyanT);
        ImGui::PushStyleVar(ImGuiStyleVar_ScrollbarRounding, 0.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 0.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 0.0f);
    }
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(16.0f * u, 12.0f * u));
    g_body_y0 = ImGui::GetCursorScreenPos().y;
    g_body_y1 = g_body_y0 + body_h;
    /* One child per page: a single shared "##rows" carried the
     * previous page's scroll onto the next, so a page could open
     * mid-list with its focused row nowhere on screen. Each page
     * now keeps its own scroll, and g_reveal_row still corrects
     * a remembered row left at an edge or moved by a look switch. */
    char rows_id[32];
    snprintf(rows_id, sizeof rows_id, "##rows%d", page);
    ImGui::BeginChild(rows_id, ImVec2(rows_w, body_h), ImGuiChildFlags_Borders);
    ImGui::PushFont(nullptr, 17.0f * u);
    {
        ImDrawList *dl = ImGui::GetWindowDrawList();
        /* The selection band for the focused row: a near-black
         * shadow offset, the deep-teal band, an orange chunk at its
         * head and a white triangle -- drawn under the row's own
         * widgets, from last frame's focus (the nav cursor itself
         * is instant). */
        /* When a row takes focus its text steps right to clear the
         * band's orange chunk and white marker; the step must reach
         * past the marker's right edge (the marker spans 7u..13u)
         * with a letter's worth of air -- at the old 8u the marker
         * struck through the first glyph of focused labels. */
        const float focus_dx = 16.0f * u;
        /* The cursor can straddles the list's left edge, so its clip
         * is widened past the list sideways; but never up or down:
         * 0.2.9, a row scrolled out of the list left its can showing
         * over the header and the help strip. Cut to the list's own
         * top and bottom; false (draw nothing) once it is all out. */
        auto push_can_clip = [&](ImVec2 a, ImVec2 b) -> bool {
            const ImVec2 lo = dl->GetClipRectMin(), hi = dl->GetClipRectMax();
            if (a.y < lo.y) a.y = lo.y;
            if (b.y > hi.y) b.y = hi.y;
            if (b.y <= a.y) return false;
            dl->PushClipRect(a, b, false);
            return true;
        };
        auto draw_band = [&](int i, float h, float w_override = 0.0f) {
            if (i != g_focus_row) return;
            ImVec2 p = ImGui::GetCursorScreenPos();
            float w = w_override > 0.0f ? w_override : ImGui::GetContentRegionAvail().x;
            if (graffiti) {
                /* Sprayed on, not boxed: paint casts no shadow, and
                 * the orange head chunk would vanish into it. */
                spray_band(dl, p, ImVec2(p.x + w, p.y + h), i, u);
            } else {
                dl->AddRectFilled(ImVec2(p.x + 2.0f * u, p.y + 2.0f * u),
                                  ImVec2(p.x + w + 2.0f * u, p.y + h + 2.0f * u), u32(kSelShadow));
                dl->AddRectFilled(p, ImVec2(p.x + w, p.y + h), u32(kSelBand));
                dl->AddRectFilled(p, ImVec2(p.x + 3.0f * u, p.y + h), u32(kOrange));
            }
            /* Marker inset inside the band: starts 7u in (clear of
             * the 3u chunk and off the pane edge), tip at 13u --
             * inside focus_dx, so text never meets it. */
            float cy = p.y + h * 0.5f, tx = p.x + 7.0f * u;
            if (graffiti) {
                /* The Remade HUD's can, not the game's: drawn from
                 * shapes, so it shows with the skin on or off. Sized
                 * near the game can it replaces (44u tall with its
                 * keyline, 28 HUD units), centred the same 6u left of
                 * the band and straddling the pane's edge, with the
                 * clip pushed out to cover the overhang. */
                const float s = 1.55f * u, cw = 14.0f * s, ch = 24.0f * s;
                const float cx = p.x - 6.0f * u - cw * 0.5f, cy0 = cy - ch * 0.5f;
                if (push_can_clip(ImVec2(cx - 4.0f * s, cy0 - 4.0f * s),
                                  ImVec2(cx + cw + 4.0f * s, cy0 + ch + 4.0f * s))) {
                    hk_can(dl, cx, cy0, s);
                    dl->PopClipRect();
                }
            } else if (!dk_menu_skin_ok())
                dl->AddTriangleFilled(ImVec2(tx, cy - 5.0f * u), ImVec2(tx, cy + 5.0f * u),
                                      ImVec2(tx + 6.0f * u, cy), u32(kWhite));
            else {
                /* The game's spray can rides the band's left edge
                 * as the cursor, straddling the pane's border --
                 * the clip is pushed out to the can's own rect so
                 * the child window does not cut the overhang. */
                ImVec2 uv0, uv1;
                dk_menu_skin_sprite_uv(DK_SPR_CAN, uv0, uv1);
                ImVec2 csz = dk_menu_skin_sprite_px(DK_SPR_CAN);
                float ch = 44.0f * u, cw = ch * csz.x / csz.y;
                ImVec2 c0(p.x - 6.0f * u - cw * 0.5f, p.y + h * 0.5f - ch * 0.5f);
                ImVec2 c1(c0.x + cw, c0.y + ch);
                if (push_can_clip(ImVec2(c0.x - 2.0f * u, c0.y - 2.0f * u),
                                  ImVec2(c1.x + 2.0f * u, c1.y + 2.0f * u))) {
                    dl->AddImage(dk_menu_skin_atlas_ref(), c0, c1, uv0, uv1);
                    dl->PopClipRect();
                }
            }
        };
        auto note_focus = [&](int i, bool en) {
            if (en && g_first_enabled < 0) g_first_enabled = i;
            if (ImGui::IsItemFocused()) {
                focused_now = i;
                if (g_restore_row == i) {
                    g_restore_row = -1;
                    g_restore_age = 0;
                }
            } else if (en && g_mouse_moved && !modal_up && g_choice_row < 0 && ImGui::IsItemHovered()) {
                /* The moved mouse's hover is the pad's focus: the
                 * band, the help pane and the focused rows' own keys
                 * all follow the cursor, through the same SetFocusID
                 * the restore below uses. Only on a frame the pointer
                 * actually moved -- a parked cursor must never fight
                 * the pad for the focus -- and never while a dialog
                 * or the choice list owns the input. */
                ImGuiID id = ImGui::GetItemID();
                if (id != 0) ImGui::SetFocusID(id, ImGui::GetCurrentWindow());
            } else if (g_restore_row == i && en && !modal_up) {
                /* Put the pad's focus on this row outright. The
                 * public SetItemDefaultFocus() cannot do it here:
                 * it only acts while the item's window is appearing
                 * AND a nav init is pending (imgui.cpp,
                 * SetItemDefaultFocus), and neither holds on a page
                 * switch, a popup close or a menu reopen in a window
                 * that has been open all along -- the pad was left
                 * with no focus at all in exactly those moments.
                 * SetFocusID is the call the nav system itself uses
                 * to restore focus; called on the row's own widget,
                 * in its own window, right after submission.
                 *
                 * Never while a modal is up: SetFocusID moves the
                 * nav window with no regard for the popup stack
                 * (imgui.cpp, SetFocusID -> SetNavWindow), so a
                 * restore armed by the pick that opened the modal
                 * would drag the pad's focus out of the dialog and
                 * park it on this row, behind it -- the dialog's
                 * buttons would never see a press, and the press
                 * would land on the row instead, reopening the
                 * choice list over (and closing) the modal. The
                 * restore stays armed and lands when the modal
                 * closes, which is where it belongs. */
                ImGuiID id = ImGui::GetItemID();
                if (id != 0) ImGui::SetFocusID(id, ImGui::GetCurrentWindow());
            }
            if (i == g_reveal_row && en && !modal_up) {
                /* The page-entry scroll g_reveal_row owes: as little
                 * as possible, but the whole row, never a sliver
                 * (KeepVisibleEdgeY scrolls a part-visible row
                 * fully in and leaves a visible one alone). The
                 * item rect's y is the row's in every kind (a
                 * check row's box is frame height, the rest are
                 * full-row buttons). No parent scroll: the pane
                 * is the only thing that moves. */
                ImGui::ScrollToRect(ImGui::GetCurrentWindow(),
                                    ImRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax()),
                                    ImGuiScrollFlags_KeepVisibleEdgeY |
                                    ImGuiScrollFlags_NoScrollParent);
                g_reveal_row = -1;
            }
        };
        /* A section head's click target (the desktop mouse only):
         * the heads are drawn text, so an invisible button laid over
         * the head's rect makes the head answer a click by landing
         * the focus on the section's first live row -- the JUMP
         * strip's landing, without the scroll: the head clicked is
         * already on screen. The layout cursor is saved and put
         * back, as at the strip. */
        auto section_click = [&](int i, ImVec2 mn, float w, float hgt) {
            if (!mouse_ui) return;
            const ImVec2 keep = ImGui::GetCursorPos();
            ImGui::SetCursorScreenPos(mn);
            if (ImGui::InvisibleButton("##sechead", ImVec2(w, hgt))
                && dk_menu_modal_action() == DK_ACT_NONE && g_choice_row < 0) {
                for (int j = i + 1; j < pg.nrows; j++) {
                    if (rows[j].kind == DK_R_SECTION) break;
                    if (row_live(j)) {
                        g_restore_row = j;
                        g_restore_age = 0;
                        break;
                    }
                }
            }
            ImGui::SetCursorPos(keep);
        };
        g_first_enabled = -1;
        /* Row IDs carry the page: without this, the same row index
         * on two pages hashes to the same widget ID, and after a
         * tab switch the nav ID pointed at a row that does not
         * exist on the new page -- focus was a zombie until the
         * ID happened to exist again. */
        ImGui::PushID(page);
        for (int i = 0; i < pg.nrows; i++) {
            const DkRow *r = &rows[i];
            ImGui::PushID(i);
            if (i == g_jump_row) {
                /* A ZL/ZR step lands the section's head at the top. */
                ImGui::SetScrollHereY(0.0f);
                g_jump_row = -1;
            }
            if (r->kind == DK_R_SECTION && graffiti) {
                const ImVec2 sec_min = ImGui::GetCursorScreenPos();
                const float sec_w = ImGui::GetContentRegionAvail().x;
                /* The head on the HUD's black label strip, bare
                 * since option 6, and the name lettered white, as
                 * the HUD frames the area's name. A compact panel
                 * (0.2.10) sets it tighter, and the page's first head
                 * flush with the list's top. */
                if (!compact) ImGui::Dummy(ImVec2(0.0f, 8.0f * u));
                else if (i > 0) ImGui::Dummy(ImVec2(0.0f, 2.0f * u));
                const float hs = 15.0f * u, sh = (compact ? 20.0f : 22.0f) * u;
                const ImVec2 p = ImGui::GetCursorScreenPos();
                const float lw = letter_w(r->label, hs, u);
                const float tx = hk_tape(dl, p.x + 2.0f * u, p.y, lw + 18.0f * u, sh, u, 31 + i);
                letter(dl, ImVec2(tx, p.y + (sh - hs) * 0.5f), r->label, hs, u32(kHkInk), u);
                ImGui::Dummy(ImVec2(0.0f, sh + (compact ? 4.0f : 9.0f) * u));
                section_click(i, sec_min, sec_w, ImGui::GetCursorScreenPos().y - sec_min.y);
                ImGui::PopID();
                continue;
            }
            if (r->kind == DK_R_SECTION) {
                const ImVec2 sec_min = ImGui::GetCursorScreenPos();
                const float sec_w = ImGui::GetContentRegionAvail().x;
                ImGui::Dummy(ImVec2(0.0f, 8.0f * u));
                char head[160];
                snprintf(head, sizeof head, "%s", r->label);
                if (dk_menu_skin_ok() && dk_menu_game_text_covered(head)) {
                    /* The head in the game's font, without the
                     * shipped "//" prefix (build H): the slashes
                     * are a code-comment tell, and a game's menu
                     * does not comment on itself. The fallback
                     * below dropped its own "//" with the owner's
                     * option 6 pick (Dec 21, 2026), so the two
                     * paths agree. Coverage is checked on the
                     * label alone, which can only widen it. The
                     * advance is the text path's line height, so
                     * the rules below land where they always land. */
                    ImGui::PushFont(nullptr, 20.0f * u);
                    float lh = ImGui::GetTextLineHeight();
                    ImGui::PopFont();
                    dk_menu_draw_game_text(dl, ImGui::GetCursorScreenPos(), head, 15.0f * u, u32(kMagenta));
                    ImGui::Dummy(ImVec2(0.0f, lh));
                } else {
                    ImGui::PushFont(nullptr, 20.0f * u);  // a step up the type scale: heads over rows
                    ImGui::TextColored(kMagenta, "%s", r->label);
                    ImGui::PopFont();
                }
                ImVec2 p = ImGui::GetCursorScreenPos();
                float w = ImGui::GetContentRegionAvail().x;
                dl->AddLine(p, ImVec2(p.x + w, p.y), u32(kRule), 2.0f * u);
                dl->AddLine(p, ImVec2(p.x + 64.0f * u, p.y), u32(kMagenta), 2.0f * u);
                ImGui::Dummy(ImVec2(0.0f, 6.0f * u));
                section_click(i, sec_min, sec_w, ImGui::GetCursorScreenPos().y - sec_min.y);
                ImGui::PopID();
                continue;
            }
            const unsigned flags = dk_menu_row_flags(r);
            bool en = true;
            if (flags & DK_ROW_F_TPGATE) {
                if (snap_tp_ready < 0) snap_tp_ready = dk_menu_tp_ready();
                en = snap_tp_ready != 0;
            } else if (flags & DK_ROW_F_MAP) {
                if (snap_map_avail < 0) snap_map_avail = dk_menu_map_avail();
                en = snap_map_avail != 0;
            } else if (r->enabled) {
                en = r->enabled(r->arg) != 0;
            }
            if (r->kind == DK_R_INFO && !en) {
                /* An INFO row whose enabled() says no is not drawn
                 * at all: it is a warning that exists only while its
                 * condition does (the Info page's legacy-file row).
                 * Every other row kind keeps the standing shape --
                 * drawn, dimmed, and unfocusable while disabled.
                 * No INFO row carried an enabled() before this, so
                 * no existing page changes. */
                ImGui::PopID();
                continue;
            }
            if (!en) ImGui::BeginDisabled();
            const float fh = ImGui::GetFrameHeight();
            /* On GRAFFITI's yellow band the row speaks in ink, as the
             * HUD letters its yellow plates; values take the HUD's
             * yellow off the band. */
            const bool on_band = graffiti && i == g_focus_row;
            const ImVec4 row_text = on_band ? kHkInk : kText;
            const ImVec4 row_value = graffiti ? kHkYelT : kAmber;
            switch (r->kind) {
            case DK_R_CHECK: {
                draw_band(i, fh);
                if (i == g_focus_row) ImGui::SetCursorPosX(ImGui::GetCursorPosX() + focus_dx);
                /* Touch: the box is a finger's height (FramePadding
                 * 11u), and the label and its ON / OFF sat at the row's
                 * top, 11u above the box's middle; lowered to it here,
                 * where the choice rows' words already are. The pad
                 * screen's thin frame keeps its layout. */
                if (touch) ImGui::AlignTextToFramePadding();
                if (on_band) ImGui::TextColored(kHkInk, "%s", r->label);
                else ImGui::TextUnformatted(r->label);
                bool v = r->get(r->arg) != 0;
                const char *word = v ? "ON" : "OFF";
                float word_w = ImGui::CalcTextSize(word).x;
                float right = ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x;
                /* Skin rows pull the word + box off the pane's
                 * edge to the same right margin the chips and
                 * pills now keep (build H); the shipped pair sits
                 * ~2u from the border. */
                if (dk_menu_skin_ok()) right -= 4.0f * u;
                ImGui::SameLine(0.0f, 0.0f);
                ImGui::SetCursorPosX(right - word_w - fh - 8.0f * u);
                if (graffiti) {
                    /* OFF in the HUD's white and ON in its cyan, both
                     * in bold (a second pass), ink on the band: OFF
                     * was the hardest thing on the page to see. The
                     * box is the HUD's empty segment, keylined in ink,
                     * with a cyan tick. */
                    const ImVec4 wc = on_band ? kHkInk : v ? kHkCyanT : kHkWhite;
                    ImGui::TextColored(wc, "%s", word);
                    dl->AddText(ImVec2(ImGui::GetItemRectMin().x + 0.7f * u, ImGui::GetItemRectMin().y), u32(wc), word);
                    ImGui::SameLine(0.0f, 6.0f * u);
                    ImGui::PushStyleColor(ImGuiCol_Border, kHkInk);
                    ImGui::PushStyleColor(ImGuiCol_FrameBg, kHkEmpty);
                    ImGui::PushStyleColor(ImGuiCol_CheckMark, kHkCyanT);
                    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 2.0f * u);
                    if (ImGui::Checkbox("##box", &v)) r->set(r->arg, v ? 1 : 0);
                    ImGui::PopStyleVar();
                    ImGui::PopStyleColor(3);
                } else {
                    ImGui::TextColored(v ? kCyan : kOffWord, "%s", word);
                    ImGui::SameLine(0.0f, 6.0f * u);
                    if (ImGui::Checkbox("##box", &v)) r->set(r->arg, v ? 1 : 0);
                }
                note_focus(i, en);
                if (ImGui::IsItemFocused()) {
                    /* Directed set, guarded as the old input had it:
                     * a toggle-style setter is only called when the
                     * value would actually change. */
                    if (ImGui::IsKeyPressed(ImGuiKey_GamepadDpadLeft, false) && r->get(r->arg))
                        r->set(r->arg, 0);
                    if (ImGui::IsKeyPressed(ImGuiKey_GamepadDpadRight, false) && !r->get(r->arg))
                        r->set(r->arg, 1);
                }
                break;
            }
            case DK_R_CHOICE: {
                draw_band(i, fh);
                ImVec2 rp = ImGui::GetCursorScreenPos();
                float rw = ImGui::GetContentRegionAvail().x;
                /* A sub-row (a setting of the row above it) draws
                 * indented under its parent; the band and the
                 * button keep the row's full width. */
                if (flags & DK_ROW_F_SUB) { rp.x += 14.0f * u; rw -= 14.0f * u; }
                /* EnableNav: in this ImGui, InvisibleButton is
                 * NoNav unless asked (imgui_widgets.cpp) -- without
                 * it the row can neither take the pad's focus nor be
                 * passed over, a wall across the page. */
                bool activated = ImGui::InvisibleButton("##row", ImVec2(rw, fh),
                                                        ImGuiButtonFlags_EnableNav);
                note_focus(i, en);
                int nc = dk_menu_row_nchoices(r);
                int cur = r->get(r->arg);
                /* A row whose choices[cur] is no state of the row
                 * (CHANGE GRAFFITI) names its own closed chip. */
                char closed_buf[48];
                const char *val = dk_menu_row_closed_value(r, closed_buf, sizeof closed_buf)
                                ? closed_buf
                                : (cur >= 0 && cur < nc ? r->choices[cur] : "");
                float vw = ImGui::CalcTextSize(val).x;
                float chw = vw + (dk_menu_skin_ok() ? 16.0f : 20.0f) * u, chh = fh - 2.0f * u;
                /* Skin rows give the chip a right margin (build
                 * H): flush to the pane's edge, the widest value
                 * in the menu (MUSIC's USE AREA MIX) rode into
                 * the pane's border with no margin at all. The
                 * label is clipped to end clear of the chip, so
                 * a long label can never run under it. */
                float rin = dk_menu_skin_ok() ? 6.0f * u : 0.0f;
                ImVec2 c0(rp.x + rw - rin - chw, rp.y + 1.0f * u), c1(rp.x + rw - rin, rp.y + 1.0f * u + chh);
                float tx = rp.x + (i == g_focus_row ? focus_dx : 0.0f);
                if (dk_menu_skin_ok())
                    dl->PushClipRect(ImVec2(rp.x, rp.y), ImVec2(c0.x - 8.0f * u, rp.y + fh), true);
                dl->AddText(ImVec2(tx, rp.y + (fh - ImGui::GetTextLineHeight()) * 0.5f),
                            u32(en ? row_text : kDisabled), r->label);
                if (dk_menu_skin_ok())
                    dl->PopClipRect();
                if (graffiti) {
                    /* v4: the value on a HUD tile, ink faced, edged in
                     * the HUD's empty-gauge grey so it reads on the
                     * black pane and on the yellow band alike. */
                    ImVec2 t[6];
                    const int n = hk_cut(t, c0.x, c0.y, c1.x - c0.x - 3.0f * u, c1.y - c0.y, 3.0f * u, 4.0f * u);
                    dl->AddConvexPolyFilled(t, n, u32(kHkInk));
                    dl->AddPolyline(t, n, u32(en ? kHkEmpty : kDisEdge), 1.4f * u, ImDrawFlags_Closed);
                } else {
                    dl->AddRectFilled(c0, c1, u32(kChipFace), 3.0f * u);
                    dl->AddRect(c0, c1, u32(en ? kChipEdge : kDisEdge), 3.0f * u, 1.0f, 0);
                }
                dl->AddText(ImVec2(c0.x + 8.0f * u, c0.y + (chh - ImGui::GetTextLineHeight()) * 0.5f),
                            u32(en ? row_value : kDisabled), val);
                float tri_x = c0.x + 11.0f * u + vw, tri_cy = (c0.y + c1.y) * 0.5f;
                if (!dk_menu_skin_ok())
                    dl->AddTriangleFilled(ImVec2(tri_x, tri_cy - 4.0f * u), ImVec2(tri_x, tri_cy + 4.0f * u),
                                          ImVec2(tri_x + 5.0f * u, tri_cy), u32(en ? kOrange : kDisabled));
                if (activated && en) {
                    g_choice_row = i;
                    g_choice_fresh = true;
                    g_choice_anchor = ImVec2(rp.x + rw, rp.y + fh);
                    g_choice_row_y0 = rp.y;
                    g_choice_w = 0.0f;
                    for (int j = 0; j < nc; j++) {
                        float cw2 = ImGui::CalcTextSize(r->choices[j]).x;
                        if (cw2 > g_choice_w) g_choice_w = cw2;
                    }
                    g_choice_w += 28.0f * u;
                }
                if (ImGui::IsItemFocused()) {
                    if (flags & DK_ROW_F_MUSIC) {
                        /* Music picks are staged, not committed. */
                        if (ImGui::IsKeyPressed(ImGuiKey_GamepadDpadLeft, true))
                            dk_menu_music_stage_step(r, -1);
                        if (ImGui::IsKeyPressed(ImGuiKey_GamepadDpadRight, true))
                            dk_menu_music_stage_step(r, +1);
                    } else if (flags & DK_ROW_F_TRACK) {
                        /* Track picks likewise: staged here, fired
                         * only when the list confirms them. */
                        if (ImGui::IsKeyPressed(ImGuiKey_GamepadDpadLeft, true))
                            dk_menu_track_stage_step(r, -1);
                        if (ImGui::IsKeyPressed(ImGuiKey_GamepadDpadRight, true))
                            dk_menu_track_stage_step(r, +1);
                    } else if (flags & DK_ROW_F_CUSTOM) {
                        /* Custom picks likewise: staged here, fired
                         * only when the list confirms them. */
                        if (ImGui::IsKeyPressed(ImGuiKey_GamepadDpadLeft, true))
                            dk_menu_custom_stage_step(r, -1);
                        if (ImGui::IsKeyPressed(ImGuiKey_GamepadDpadRight, true))
                            dk_menu_custom_stage_step(r, +1);
                    } else if (flags & DK_ROW_F_TRKRM) {
                        /* The remove pick likewise: staged here,
                         * asked about only when the list confirms. */
                        if (ImGui::IsKeyPressed(ImGuiKey_GamepadDpadLeft, true))
                            dk_menu_trkrm_stage_step(r, -1);
                        if (ImGui::IsKeyPressed(ImGuiKey_GamepadDpadRight, true))
                            dk_menu_trkrm_stage_step(r, +1);
                    } else if (flags & DK_ROW_F_DISTRICT) {
                        /* District picks likewise: staged here, set
                         * only when the list confirms them. */
                        if (ImGui::IsKeyPressed(ImGuiKey_GamepadDpadLeft, true))
                            dk_menu_district_stage_step(r, -1);
                        if (ImGui::IsKeyPressed(ImGuiKey_GamepadDpadRight, true))
                            dk_menu_district_stage_step(r, +1);
                    } else if (!(flags & DK_ROW_F_MAP) && nc > 0) {
                        /* The volume rows stop at the ends: past 100 a
                         * press used to wrap to 0, one stray press into
                         * silence. Everything else wraps as it always has. */
                        if (ImGui::IsKeyPressed(ImGuiKey_GamepadDpadLeft, true))
                            r->set(r->arg, flags & DK_ROW_F_NOWRAP ? (cur > 0 ? cur - 1 : 0) : (cur + nc - 1) % nc);
                        if (ImGui::IsKeyPressed(ImGuiKey_GamepadDpadRight, true))
                            r->set(r->arg, flags & DK_ROW_F_NOWRAP ? (cur < nc - 1 ? cur + 1 : nc - 1) : (cur + 1) % nc);
                    }
                }
                break;
            }
            case DK_R_BIND: {
                draw_band(i, fh);
                ImVec2 rp = ImGui::GetCursorScreenPos();
                const float rw = ImGui::GetContentRegionAvail().x;
                const bool activated = ImGui::InvisibleButton("##row", ImVec2(rw, fh),
                                                              ImGuiButtonFlags_EnableNav);
                note_focus(i, en);
                if (ImGui::IsItemFocused()) {
                    if (ImGui::IsKeyPressed(ImGuiKey_GamepadDpadLeft, false)) g_bind_slot = 0;
                    if (ImGui::IsKeyPressed(ImGuiKey_GamepadDpadRight, false)) g_bind_slot = 1;
                }
                /* Two value tiles in the choice chip's own dress, one a
                 * button, all one width so they stand in columns. */
                float tile = 44.0f * u;
                const float chh = fh - 2.0f * u, gap = 6.0f * u;
                if (!g_icons)
                    for (int k = 1; k <= DK_ICON_COUNT; k++) {
                        const float w = ImGui::CalcTextSize(dk_menu_bind_name(k)).x + 16.0f * u;
                        if (w > tile) tile = w;
                    }
                const float rin = dk_menu_skin_ok() ? 6.0f * u : 0.0f;
                const float x0 = rp.x + rw - rin - 2.0f * tile - gap;
                dl->PushClipRect(rp, ImVec2(x0 - 8.0f * u, rp.y + fh), true);
                dl->AddText(ImVec2(rp.x + (i == g_focus_row ? focus_dx : 0.0f),
                                   rp.y + (fh - ImGui::GetTextLineHeight()) * 0.5f),
                            u32(en ? row_text : kDisabled), r->label);
                dl->PopClipRect();
                for (int k = 0; k < 2; k++) {
                    const ImVec2 c0(x0 + float(k) * (tile + gap), rp.y + 1.0f * u), c1(c0.x + tile, c0.y + chh);
                    const ImVec2 mid((c0.x + c1.x) * 0.5f, (c0.y + c1.y) * 0.5f);
                    const bool picked = i == g_focus_row && k == g_bind_slot;
                    if (graffiti) {
                        ImVec2 t[6];
                        const int n = hk_cut(t, c0.x, c0.y, tile - 3.0f * u, chh, 3.0f * u, 4.0f * u);
                        dl->AddConvexPolyFilled(t, n, u32(kHkInk));
                        dl->AddPolyline(t, n, u32(picked ? kHkCyanT : en ? kHkEmpty : kDisEdge),
                                        (picked ? 2.6f : 1.4f) * u, ImDrawFlags_Closed);
                    } else {
                        dl->AddRectFilled(c0, c1, u32(kChipFace), 3.0f * u);
                        dl->AddRect(c0, c1, u32(picked ? kOrange : en ? kChipEdge : kDisEdge), 3.0f * u,
                                    picked ? 2.0f * u : 1.0f, 0);
                    }
                    if (const int src = dk_menu_bind_src(r->arg, k))
                        draw_button(dl, src, mid, chh, u32(en ? row_value : kDisabled));
                    else   /* no second button: a dash, quieter than a value */
                        dl->AddLine(ImVec2(mid.x - 5.0f * u, mid.y), ImVec2(mid.x + 5.0f * u, mid.y),
                                    u32(kOffWord), 2.0f * u);
                }
                if (activated && en) {
                    /* A finger lands on the box it means. */
                    if (touch && ImGui::IsMouseReleased(ImGuiMouseButton_Left))
                        g_bind_slot = ImGui::GetIO().MouseClickedPos[0].x >= x0 + tile + gap * 0.5f ? 1 : 0;
                    dk_menu_bind_start(r, g_bind_slot);
                }
                break;
            }
            case DK_R_BUTTON: {
                draw_band(i, fh);
                ImVec2 rp = ImGui::GetCursorScreenPos();
                float rw = ImGui::GetContentRegionAvail().x;
                bool activated = ImGui::InvisibleButton("##row", ImVec2(rw, fh),
                                                        ImGuiButtonFlags_EnableNav);
                note_focus(i, en);
                float plw = ImGui::CalcTextSize("RUN").x + 18.0f * u;
                /* The RUN pill takes the same skin right margin
                 * and label clip as the choice chip (build H). */
                float rin = dk_menu_skin_ok() ? 6.0f * u : 0.0f;
                ImVec2 c0(rp.x + rw - rin - plw, rp.y + 1.0f * u), c1(rp.x + rw - rin, rp.y + fh - 1.0f * u);
                float tx = rp.x + (i == g_focus_row ? focus_dx : 0.0f);
                if (dk_menu_skin_ok())
                    dl->PushClipRect(ImVec2(rp.x, rp.y), ImVec2(c0.x - 8.0f * u, rp.y + fh), true);
                dl->AddText(ImVec2(tx, rp.y + (fh - ImGui::GetTextLineHeight()) * 0.5f),
                            u32(en ? row_text : kDisabled), r->label);
                if (dk_menu_skin_ok())
                    dl->PopClipRect();
                dl->AddRectFilled(c0, c1, u32(en ? kActFace : kActDis), 3.0f * u);
                dl->AddRect(c0, c1, u32(en ? kActEdge : kDisEdge), 3.0f * u, 1.0f, 0);
                float tri_cy = (c0.y + c1.y) * 0.5f;
                if (!dk_menu_skin_ok())
                    dl->AddTriangleFilled(ImVec2(c0.x + 5.0f * u, tri_cy - 4.0f * u),
                                          ImVec2(c0.x + 5.0f * u, tri_cy + 4.0f * u),
                                          ImVec2(c0.x + 10.0f * u, tri_cy), u32(en ? kOrange : kDisabled));
                float run_tx = dk_menu_skin_ok()
                    ? c0.x + ((c1.x - c0.x) - ImGui::CalcTextSize("RUN").x) * 0.5f
                    : c0.x + 13.0f * u;
                dl->AddText(ImVec2(run_tx, c0.y + ((c1.y - c0.y) - ImGui::GetTextLineHeight()) * 0.5f),
                            u32(en ? row_value : kDisabled), "RUN");
                if (activated && en && r->run) r->run(r->arg);
                break;
            }
            case DK_R_INFO: {
                /* One item for the whole block: a tall Invisible-
                 * Button (the slider row's shape) whose height is
                 * the label line + the standard gap + the wrapped
                 * value, with both texts drawn inside it. The old
                 * shape -- a one-line Selectable for the label plus
                 * a free Text item for the value -- put three
                 * heights at war: the band was sized fh + val_h + 2u
                 * with no room for the label/value gap, so it
                 * stopped short of the value's last line; the
                 * Selectable painted its own hover background over
                 * the label line, splitting the block into two
                 * unrelated pieces; and the value was a separate
                 * item from its label entirely, so an unfocused
                 * block had no grouping at all. Here the band's
                 * height IS the item's height by construction, the
                 * button paints nothing, and label + value read as
                 * one row of the grid. */
                char buf[DK_INFO_MAX];
                const char *v = r->value ? r->value(r->arg, buf, sizeof buf) : "";
                float rw = ImGui::GetContentRegionAvail().x;
                if (graffiti) {
                    /* A read-out on a small LCD, focusable so the
                     * row's help stays reachable. Deliberate split:
                     * a short read-out (at most 150 chars, at most
                     * 3 newlines -- STATUS, BUILD, the music
                     * statuses) keeps the big cyan figures; a long
                     * one (the ABOUT blocks, the legacy warning)
                     * sets at the rows' own size, full pane width,
                     * so it wraps and fits instead of swelling.
                     * Either way the core's text is drawn exactly:
                     * newlines and blank lines preserved, nothing
                     * flattened or demoted to a caption. The label
                     * sits small under it, as designed. */
                    ImFont *f = ImGui::GetFont();
                    const float padx = 12.0f * u, pady = 7.0f * u, cap = 11.0f * u;
                    int nl = 0;
                    for (const char *t = v; *t; t++) if (*t == '\n') nl++;
                    const bool shorty = strlen(v) <= 150 && nl <= 3;
                    const float big = ImGui::GetFontSize() * (shorty ? 1.2f : 1.0f);
                    const float wrap_w = rw - 2.0f * padx - 10.0f * u;
                    const ImVec2 hs = f->CalcTextSizeA(big, FLT_MAX, wrap_w, v);
                    const float lw = f->CalcTextSizeA(cap, FLT_MAX, 0.0f, r->label).x;
                    float bw = shorty ? (hs.x > lw ? hs.x : lw) + 2.0f * padx + 2.0f * u : rw;
                    if (bw > rw) bw = rw;
                    const float bh = pady + hs.y + 3.0f * u + cap + pady * 0.6f;
                    const float k = 1.6f * u, lean = 6.0f * u;
                    const float total = bh + 2.0f * k + 2.0f * u;
                    if (bw + lean + 2.0f * k > rw) bw = rw - lean - 2.0f * k;
                    /* The band hugs the read-out: full pane width
                     * left a large yellow block standing empty to
                     * the right of a short LCD. Same paint, same
                     * can, only the run ends at the strip's own
                     * keyline (a long read-out still spans the
                     * pane, by the clamp above). */
                    draw_band(i, total, bw + lean + 2.0f * k);
                    ImVec2 rp = ImGui::GetCursorScreenPos();
                    ImGui::InvisibleButton("##row", ImVec2(rw, total),
                                           ImGuiButtonFlags_EnableNav);
                    note_focus(i, en);
                    rp.x += k;  /* the keyline stays inside the pane */
                    ImVec2 lp[4];
                    hk_para(lp, rp.x, rp.y + k, bw, bh, lean);
                    hk_shape(dl, lp, 4, k, kHkStrip, kHkStrip);
                    const ImVec2 vp(rp.x + padx + lean * 0.6f, rp.y + k + pady);
                    dl->AddText(f, big, vp, u32(kHkCyanT), v, nullptr, wrap_w);
                    if (shorty)
                        dl->AddText(f, big, ImVec2(vp.x + 0.7f * u, vp.y), u32(kHkCyanT), v, nullptr, wrap_w);
                    dl->AddText(f, cap, ImVec2(rp.x + padx + lean * 0.2f, vp.y + hs.y + 3.0f * u),
                                u32(kHkCyanB), r->label);
                    break;
                }
                if (dk_menu_skin_ok()) {
                    /* Build I: in skin mode an INFO block is a
                     * read-out, not a row. It carries no nav item
                     * at all, so the cursor steps past it; no
                     * selection band and no panel wash are drawn;
                     * what remains is quiet inset text -- a muted
                     * caption in the game's font over the value, set
                     * off from the settings grid by a hairline rule
                     * in the rows' edge ink. Height accounting
                     * matches the shipped shape (label line + gap +
                     * wrapped value), so the page's rhythm and
                     * scroll range are unchanged; only the wrap
                     * width differs, at the inset. The skin-off path
                     * below keeps the shipped row exactly. */
                    const float inset = 14.0f * u;
                    float wrap_w = rw - inset - 6.0f * u;
                    float val_h = ImGui::CalcTextSize(v, nullptr, false, wrap_w).y;
                    float gap_y = ImGui::GetStyle().ItemSpacing.y;
                    float total_h = fh + gap_y + val_h;
                    ImVec2 rp = ImGui::GetCursorScreenPos();
                    dl->AddLine(ImVec2(rp.x + 2.0f * u, rp.y + 3.0f * u),
                                ImVec2(rp.x + 2.0f * u, rp.y + total_h - 3.0f * u),
                                u32(kRowsEdge), 2.0f * u);
                    float tx = rp.x + inset;
                    if (dk_menu_game_text_covered(r->label))
                        dk_menu_draw_game_text(dl, ImVec2(tx, rp.y + (fh - 12.0f * u) * 0.5f),
                                               r->label, 12.0f * u, u32(kMutedBright));
                    else
                        dl->AddText(ImVec2(tx, rp.y + (fh - ImGui::GetTextLineHeight()) * 0.5f),
                                    u32(kMutedBright), r->label);
                    dl->AddText(ImGui::GetFont(), ImGui::GetFontSize(),
                                ImVec2(tx, rp.y + fh + gap_y),
                                u32(kHelpBody), v, nullptr, wrap_w);
                    ImGui::Dummy(ImVec2(rw, total_h));
                    break;
                }
                /* The wrap width is measured at the focused inset
                 * in both states, so the value wraps -- and the row
                 * heights itself -- identically whether or not the
                 * focus shift is applied: no re-flow when focus
                 * arrives on or leaves the row. */
                float wrap_w = rw - focus_dx - 6.0f * u;
                float val_h = ImGui::CalcTextSize(v, nullptr, false, wrap_w).y;
                float gap_y = ImGui::GetStyle().ItemSpacing.y;
                float total_h = fh + gap_y + val_h;
                draw_band(i, total_h);
                ImVec2 rp = ImGui::GetCursorScreenPos();
                ImGui::InvisibleButton("##row", ImVec2(rw, total_h),
                                       ImGuiButtonFlags_EnableNav);
                note_focus(i, en);
                if (dk_menu_skin_ok())
                    /* The big blocks get the message panel as a
                     * framed wash (the mock's STATUS treatment,
                     * applied to the INFO blocks as a class). */
                    dk_menu_draw_panel_wash(dl, rp, ImVec2(rp.x + rw, rp.y + total_h), 0.30f, 10.0f * u);
                float tx = rp.x + (i == g_focus_row ? focus_dx : 0.0f);
                dl->AddText(ImVec2(tx, rp.y + (fh - ImGui::GetTextLineHeight()) * 0.5f),
                            u32(en ? row_text : kDisabled), r->label);
                dl->AddText(ImGui::GetFont(), ImGui::GetFontSize(),
                            ImVec2(tx, rp.y + fh + gap_y),
                            u32(en ? kHelpBody : kDisabled), v, nullptr, wrap_w);
                break;
            }
            case DK_R_SLIDER: {
                float rh = fh * 2.0f + 4.0f * u;
                draw_band(i, rh);
                ImVec2 rp = ImGui::GetCursorScreenPos();
                float rw = ImGui::GetContentRegionAvail().x;
                ImGui::InvisibleButton("##row", ImVec2(rw, rh), ImGuiButtonFlags_EnableNav);
                note_focus(i, en);
                /* Fine adjustment (build I): while the row has
                 * focus and A is held, left/right steps by 1 (see
                 * the step choice below). A is inert on a slider
                 * row today -- activation does nothing here -- so
                 * the modifier costs no existing behaviour, and
                 * the value's ink turns cyan while it is live so
                 * the player can see the fine comb is engaged. */
                const bool fine = ImGui::IsItemFocused() &&
                                  ImGui::IsKeyDown(ImGuiKey_GamepadFaceDown);
                float v = r->getf(r->arg);
                char vbuf[32];
                snprintf(vbuf, sizeof vbuf, "%.0f", double(v));
                float tx = rp.x + (i == g_focus_row ? focus_dx : 0.0f);
                dl->AddText(ImVec2(tx, rp.y + 2.0f * u), u32(en ? row_text : kDisabled), r->label);
                float vw = ImGui::CalcTextSize(vbuf).x;
                dl->AddText(ImVec2(rp.x + rw - vw, rp.y + 2.0f * u),
                            u32(en ? (fine ? kCyan : on_band ? kHkInk : row_value) : kDisabled), vbuf);
                float reserve = ImGui::CalcTextSize("-10000").x + 10.0f * u;
                float tx1 = rp.x + rw - reserve;
                float ty = rp.y + fh + 6.0f * u;
                float frac = (v + 10000.0f) / 20000.0f;
                if (frac < 0.0f) frac = 0.0f;
                if (frac > 1.0f) frac = 1.0f;
                dl->AddRectFilled(ImVec2(rp.x, ty), ImVec2(tx1, ty + 3.0f * u), u32(kTxtShadow));
                if (frac > 0.0f)
                    dl->AddRectFilled(ImVec2(rp.x, ty), ImVec2(rp.x + (tx1 - rp.x) * frac, ty + 3.0f * u),
                                      u32(graffiti ? kHkCyanB : kOrange));
                float kx = rp.x + (tx1 - rp.x) * frac;
                dl->AddRectFilled(ImVec2(kx - 2.0f * u, ty - 1.0f * u), ImVec2(kx + 2.0f * u, ty + 4.0f * u),
                                  u32(kSelShadow));
                dl->AddRectFilled(ImVec2(kx - 1.0f * u, ty), ImVec2(kx + 1.0f * u, ty + 3.0f * u),
                                  u32(kWhite));
                if (ImGui::IsItemFocused()) {
                    /* Steps: 1 a press while A is held -- the fine
                     * comb, which never escalates, or holding would
                     * run away from the very value being combed for.
                     * Otherwise the old steps: 10 a press, 40 once
                     * the key has been held ~40 polls, 160 past ~90
                     * (input polls run at the game's frame rate). */
                    float step = fine ? 1.0f
                               : g_hold_l > 1.5f || g_hold_r > 1.5f ? 160.0f
                               : g_hold_l > 0.66f || g_hold_r > 0.66f ? 40.0f : 10.0f;
                    if (ImGui::IsKeyPressed(ImGuiKey_GamepadDpadLeft, true))
                        r->setf(r->arg, v - step);
                    if (ImGui::IsKeyPressed(ImGuiKey_GamepadDpadRight, true))
                        r->setf(r->arg, v + step);
                }
                if (mouse_ui && ImGui::IsItemActive() && ImGui::GetIO().MouseDown[0]) {
                    /* The mouse works the bar itself: a press on the
                     * track, or a drag from one, puts the value
                     * where the pointer sits along it -- the span
                     * the bar is drawn over, the row's left to the
                     * value field's reserve. The physical button is
                     * the test, not the item's active state alone:
                     * the pad's A holds a slider row active too (the
                     * fine comb above), and a held A with the
                     * pointer parked elsewhere must not move the
                     * value. */
                    const float span = tx1 - rp.x;
                    if (span > 0.0f) {
                        float mf = (ImGui::GetIO().MousePos.x - rp.x) / span;
                        if (mf < 0.0f) mf = 0.0f;
                        if (mf > 1.0f) mf = 1.0f;
                        r->setf(r->arg, -10000.0f + mf * 20000.0f);
                    }
                }
                break;
            }
            default:
                break;
            }
            if (!en) ImGui::EndDisabled();
            ImGui::PopID();
        }
        ImGui::PopID();  // page
        if (g_restore_row >= 0 && !modal_up && ++g_restore_age >= 2) {
            /* The restore target stayed disabled or absent for two
             * frames (a gate closed on the remembered row): fall
             * back to the page's first enabled row rather than
             * leaving the pad with no focus. Frozen while a modal
             * is up, like the restore itself: a modal can outlast
             * the two frames, and ageing here would retarget the
             * pending restore to the first row mid-dialog. */
            g_restore_row = g_first_enabled;
            g_restore_age = 0;
            if (g_reveal_row >= 0) g_reveal_row = g_first_enabled;
        }
    }
    ImGui::PopFont();
    ImGui::EndChild();
    ImGui::PopStyleVar();
    if (graffiti) {
        ImGui::PopStyleVar(3);
        ImGui::PopStyleColor(4);
    }
    ImGui::PopStyleColor(2);
    if (focused_now >= 0) {
        g_focus_row = focused_now;
        dk_menu_set_focus_row(focused_now);
    }
    /* ── The help pane: the focused row's own words ── */
    if (!touch) ImGui::SameLine();
    ImGui::PushStyleColor(ImGuiCol_ChildBg, graffiti ? kHkStrip : kHelpFace);
    ImGui::PushStyleColor(ImGuiCol_Border, graffiti ? kHkInk : kRowsEdge);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(16.0f * u, (compact ? 8.0f : 12.0f) * u));
    ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, graffiti ? 0.0f : ImGui::GetStyle().ChildRounding);
    ImGui::BeginChild("##help", ImVec2(0.0f, touch ? help_strip : body_h), ImGuiChildFlags_Borders);
    ImGui::PushFont(nullptr, 15.0f * u);  // the pane speaks a step quieter than the rows
    {
        int hi = focused_now >= 0 ? focused_now : g_focus_row;
        const DkRow *hr = hi >= 0 && hi < pg.nrows ? &rows[hi] : nullptr;
        if (touch) {
            /* The strip under the rows has no room to spare: the row's
             * name heads it and needs no HELP plate over it. */
        } else if (graffiti) {
            /* HELP as a small HUD plate in cyan, corners cut, keylined,
             * lettered in ink. */
            const float ts = 13.0f * u, tw = letter_w("HELP", ts, u);
            const ImVec4 none{0.0f, 0.0f, 0.0f, 0.0f};
            ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.0f);
            plate("##HELP", ImVec2(tw + 24.0f * u, 24.0f * u), none, none);
            ImGui::PopStyleVar();
            ImDrawList *hdl = ImGui::GetWindowDrawList();
            const ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
            const ImVec2 c((a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f);
            const float hh = b.y - a.y, lean = hh * 0.30f;
            ImVec2 hp[6];
            const int n = hk_cut(hp, a.x + 2.0f * u, a.y, b.x - a.x - lean - 4.0f * u, hh, lean, 5.0f * u);
            hk_shape(hdl, hp, n, 1.5f * u, kHkCyanT, kHkCyanB);
            letter(hdl, ImVec2(c.x - tw * 0.5f, c.y - ts * 0.5f), "HELP", ts, u32(kHkInk), u);
        } else if (dk_menu_skin_ok()) {
            plate("##HELP", ImVec2(dk_menu_game_text_width("HELP", 11.0f * u) + 16.0f * u, 26.0f * u), kCyan, kInk);
            ImVec2 rmin = ImGui::GetItemRectMin(), rmax = ImGui::GetItemRectMax();
            float tw = dk_menu_game_text_width("HELP", 11.0f * u);
            dk_menu_draw_game_text(ImGui::GetWindowDrawList(),
                                   ImVec2((rmin.x + rmax.x) * 0.5f - tw * 0.5f,
                                          (rmin.y + rmax.y) * 0.5f - 5.5f * u),
                                   "HELP", 11.0f * u, u32(kInk));
        } else {
            plate("HELP", ImVec2(ImGui::CalcTextSize("HELP").x + 16.0f * u, 26.0f * u), kCyan, kInk);
        }
        if (hr) {
            if (!touch) ImGui::Dummy(ImVec2(0.0f, 4.0f * u));
            ImGui::PushTextWrapPos(0.0f);
            if (graffiti) {
                /* The row's name lettered in the HUD's yellow, keylined;
                 * under it, when the
                 * row's help says it waits for the next start (or its
                 * section is a RESTART one), a chip that says so, so
                 * nobody reads a whole paragraph to find out. */
                ImDrawList *hdl = ImGui::GetWindowDrawList();
                const float ns = (touch ? 15.0f : 18.0f) * u;  /* touch: the strip's lines go to the words */
                const float avail = ImGui::GetContentRegionAvail().x;
                float nsz = ns;
                if (letter_w(hr->label, nsz, u) > avail) nsz *= avail / letter_w(hr->label, nsz, u);
                const bool next_start = applies_next_start(rows, hi);
                ImFont *f = ImGui::GetFont();
                const float cs = 11.0f * u;
                const char *chip_txt = "APPLIES NEXT START";
                const float cw = f->CalcTextSizeA(cs, FLT_MAX, 0.0f, chip_txt).x + 22.0f * u, ch = 19.0f * u;
                /* The HUD's BOOST READY plate: yellow, keylined,
                 * lettered in ink. */
                auto chip_at = [&](ImVec2 a) {
                    ImVec2 cp[4];
                    hk_para(cp, a.x + 1.5f * u, a.y, cw - ch * 0.30f, ch, ch * 0.30f);
                    hk_shape(hdl, cp, 4, 1.4f * u, kHkYelT, kHkYelB);
                    const ImVec2 tp(a.x + 11.0f * u, a.y + (ch - cs) * 0.5f);
                    hdl->AddText(f, cs, tp, u32(kHkInk), chip_txt);
                    hdl->AddText(f, cs, ImVec2(tp.x + 0.6f * u, tp.y), u32(kHkInk), chip_txt);
                };
                const float name_w = letter_w(hr->label, nsz, u);
                const ImVec2 at = ImGui::GetCursorScreenPos();
                if (touch && next_start && name_w + 12.0f * u + cw <= avail) {
                    /* Touch (0.2.10): the chip on the name's line, so
                     * the words get the line it took. */
                    hk_letter(hdl, ImVec2(at.x, at.y + (ch - ns) * 0.5f), hr->label, nsz, u32(kHkYelT), u);
                    chip_at(ImVec2(at.x + name_w + 12.0f * u, at.y));
                    ImGui::Dummy(ImVec2(0.0f, ch + 2.0f * u));
                } else {
                    hk_letter(hdl, at, hr->label, nsz, u32(kHkYelT), u);
                    ImGui::Dummy(ImVec2(0.0f, ns + 2.0f * u));
                    if (next_start) {
                        ImGui::Dummy(ImVec2(0.0f, 2.0f * u));
                        chip_at(ImGui::GetCursorScreenPos());
                        ImGui::Dummy(ImVec2(cw, ch));
                    }
                }
            } else if (dk_menu_skin_ok() && dk_menu_game_text_covered(hr->label)) {
                ImGui::PushFont(nullptr, 17.0f * u);
                float lh = ImGui::GetTextLineHeight();
                ImGui::PopFont();
                dk_menu_draw_game_text(ImGui::GetWindowDrawList(), ImGui::GetCursorScreenPos(),
                                       hr->label, 13.0f * u, u32(kHelpName));
                ImGui::Dummy(ImVec2(0.0f, lh));
            } else {
                ImGui::PushFont(nullptr, 17.0f * u);
                ImGui::TextColored(kHelpName, "%s", hr->label);
                ImGui::PopFont();
            }
            if (hr->tip) {
                ImGui::Dummy(ImVec2(0.0f, 4.0f * u));
                ImGui::TextColored(kHelpBody, "%s", hr->tip);
            }
            ImGui::PopTextWrapPos();
        }
    }
    ImGui::PopFont();
    ImGui::EndChild();
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor(2);

    /* ── The footer: a chip per key, its job after it (none on a
     * compact panel with no controller in: see compact) ── */
    if (!hint_gone) {
        auto chip = [&](const char *key, const char *label, ImVec4 bg, ImVec4 fg) {
            if (graffiti) {
                /* v4, skin off: the key as a HUD tile (corners cut,
                 * keylined), drawn over a plate that only holds the
                 * place, and its job in the HUD's white. */
                const ImVec2 kp = ImGui::GetCursorScreenPos();
                const float kw = ImGui::CalcTextSize(key).x + 12.0f * u, kh = 26.0f * u;
                ImGui::Dummy(ImVec2(kw, kh));
                ImVec2 t[6];
                const int n = hk_cut(t, kp.x, kp.y, kw - 2.0f * u, kh, 2.0f * u, 4.0f * u);
                wdl->AddConvexPolyFilled(t, n, u32(bg));
                /* A black key on the black strip needs the value
                 * tiles' grey edge to show at all. */
                if (bg.x == kHkStrip.x && bg.y == kHkStrip.y && bg.z == kHkStrip.z)
                    wdl->AddPolyline(t, n, u32(kHkEmpty), 1.2f * u, ImDrawFlags_Closed);
                wdl->AddText(ImVec2(kp.x + 7.0f * u, kp.y + (kh - ImGui::GetTextLineHeight()) * 0.5f), u32(fg), key);
                ImGui::SameLine(0.0f, 6.0f * u);
                ImGui::SetCursorPosY(ImGui::GetCursorPosY() + (kh - ImGui::GetTextLineHeight()) * 0.5f);
                ImGui::TextColored(kHkWhite, "%s", label);
                ImGui::SameLine(0.0f, 16.0f * u);
                return;
            }
            plate(key, ImVec2(ImGui::CalcTextSize(key).x + 12.0f * u, 26.0f * u), bg, fg);
            ImGui::SameLine(0.0f, 6.0f * u);
            ImGui::TextColored(kFoot, "%s", label);
            ImGui::SameLine(0.0f, 16.0f * u);
        };
        ImGui::PushFont(nullptr, 15.0f * u);  // the key line, a step quieter like the help pane
        {
            /* The hint bar is set off from the panels above it,
             * drawn, not laid out, over the footer's own reserved
             * height. Skin mode (build I): the footer sits on a
             * defined bar -- the game's message panel washed
             * across the whole strip, under the rows pane and the
             * help pane alike, so the window's bottom reads as one
             * composition instead of loose chips on the field; the
             * panel's own border does the hairline's job at its
             * top edge. Skin off keeps the hairline exactly. */
            ImVec2 fp = ImGui::GetCursorScreenPos();
            float fw = ImGui::GetContentRegionAvail().x;
            if (graffiti) {
                /* v4: the key line on the HUD's black strip, leaning
                 * as every HUD strip does, in place of the game's teal
                 * panel art (skin) or the hairline (skin off). */
                ImVec2 bar[4];
                const float bh = 7.0f * u + 26.0f * u + 5.0f * u;
                hk_para(bar, fp.x - 10.0f * u, fp.y - 3.0f * u, fw + 14.0f * u, bh, 6.0f * u);
                wdl->AddConvexPolyFilled(bar, 4, u32(kHkStrip));
            } else if (dk_menu_skin_ok())
                dk_menu_draw_panel_wash(wdl, ImVec2(fp.x - 10.0f * u, fp.y - 3.0f * u),
                                        ImVec2(fp.x + fw + 10.0f * u, fp.y + 7.0f * u + 24.0f * u + 5.0f * u),
                                        0.35f, 10.0f * u);
            else
                wdl->AddLine(fp, ImVec2(fp.x + fw, fp.y), u32(kRuleSoft), 1.0f);
            ImGui::Dummy(ImVec2(0.0f, 7.0f * u));
        }
        /* A touch panel with no controller in talks to the finger, as
         * Phantom Tracks' footer does; with one in, the chips name an
         * Xbox-layout pad's keys, which is what Android maps. */
        const bool pad_in = dk_ui_pad_connected && dk_ui_pad_connected();
        if (touch && !pad_in) {
            const float lh = ImGui::GetTextLineHeight();
            ImGui::SetCursorPosY(ImGui::GetCursorPosY() + (26.0f * u - lh) * 0.5f);
            ImGui::TextColored(graffiti ? kHkWhite : kFoot, "%s",
                               "Tap a row to change it. Tap outside the menu to close it.");
            ImGui::Dummy(ImVec2(0.0f, (26.0f * u - lh) * 0.5f));
        } else if (dk_menu_skin_ok() && !touch) {
            /* Build H: the skin footer is drawn, not laid out, so
             * the whole strip shares one geometry -- every item
             * (game tile or text chip) is the tiles' own 24u tall,
             * every label sits at the item's exact centre, and the
             * spacing is one rhythm throughout (6u item to word,
             * 16u group to group, 2u inside the L R pair). The
             * laid-out version mixed 26u Button chips with 24u
             * images on a shared top edge, and the Button's label
             * placement left DPAD riding left in its chip
             * The job words take the brightened
             * footer grey (kFootBright) for the teal field. */
            const float ih = 24.0f * u;
            ImVec2 fp0 = ImGui::GetCursorScreenPos();
            const float cy = fp0.y + ih * 0.5f;
            const float lh = ImGui::GetTextLineHeight();
            float x = fp0.x;
            const ImU32 border = u32(ImGui::GetStyleColorVec4(ImGuiCol_Border));
            /* The drawn chips round at 8u, the footer-scale echo
             * of the tiles' pack-time corner rounding (build I) --
             * the whole bar speaks one rounding language. */
            const float round = 8.0f * u;
            auto tile = [&](DkSkinSprite s) {
                ImVec2 uv0, uv1;
                dk_menu_skin_sprite_uv(s, uv0, uv1);
                wdl->AddImage(dk_menu_skin_atlas_ref(), ImVec2(x, fp0.y), ImVec2(x + ih, fp0.y + ih), uv0, uv1);
                x += ih;
            };
            auto job = [&](const char *label) {
                wdl->AddText(ImVec2(x + 6.0f * u, cy - lh * 0.5f), u32(graffiti ? kHkWhite : kFootBright), label);
                x += 6.0f * u + ImGui::CalcTextSize(label).x + 16.0f * u;
            };
            /* Drawn pictogram chips (build I): no D-pad pictogram
             * exists anywhere in the game's UI art (the build I
             * survey covered the SprNorm family, Misc, Garage,
             * Title and the font pages), so the D-pad is a drawn
             * cross and Minus a drawn dash, in the footer's own
             * chip language -- drawn iconography, not game art. */
            /* A drawn key's face. GRAFFITI draws it as the HUD's
             * tile (black, corners cut, keylined) beside the game's
             * own tiles; CLASSIC keeps its rounded chip. */
            auto key_face = [&](float kx, float kw) {
                if (graffiti) {
                    ImVec2 kp[6];
                    const int n = hk_cut(kp, kx, fp0.y, kw - 2.0f * u, ih, 2.0f * u, 4.0f * u);
                    /* v4: on the footer's black strip the key is ink
                     * with the value tiles' grey edge, or it vanishes. */
                    wdl->AddConvexPolyFilled(kp, n, u32(kHkInk));
                    wdl->AddPolyline(kp, n, u32(kHkEmpty), 1.2f * u, ImDrawFlags_Closed);
                    return;
                }
                wdl->AddRectFilled(ImVec2(kx, fp0.y), ImVec2(kx + kw, fp0.y + ih), u32(kKeyFace), round);
                wdl->AddRect(ImVec2(kx, fp0.y), ImVec2(kx + kw, fp0.y + ih), border, round, 1.0f, 0);
            };
            auto dpad_chip = [&]() {
                key_face(x, ih);
                const float hw = 3.5f * u, hl = 7.5f * u, cx = x + ih * 0.5f;
                wdl->AddRectFilled(ImVec2(cx - hw, cy - hl), ImVec2(cx + hw, cy + hl), u32(kKeyText), 1.5f * u);
                wdl->AddRectFilled(ImVec2(cx - hl, cy - hw), ImVec2(cx + hl, cy + hw), u32(kKeyText), 1.5f * u);
                x += ih;
            };
            auto dash_chip = [&]() {
                key_face(x, ih);
                wdl->AddRectFilled(ImVec2(x + ih * 0.5f - 5.0f * u, cy - 1.5f * u),
                                   ImVec2(x + ih * 0.5f + 5.0f * u, cy + 1.5f * u),
                                   u32(kKeyText), 1.5f * u);
                x += ih;
            };
            /* The game's own button tiles where the sheet has
             * them (A, B, L, R); the D-pad and Minus keys carry
             * the drawn pictogram chips above. */
            dpad_chip();
            job("MOVE");
            tile(DK_SPR_TILE_A);
            job("SELECT");
            tile(DK_SPR_TILE_B);
            job("BACK");
            tile(DK_SPR_TILE_L);
            x += 2.0f * u;
            tile(DK_SPR_TILE_R);
            job("TABS");
            if (jump_strip) {
                /* No trigger tile exists in the game's art either:
                 * ZL ZR is a drawn chip in the same language. */
                const float kw = ImGui::CalcTextSize("ZL ZR").x + 12.0f * u;
                key_face(x, kw);
                wdl->AddText(ImVec2(x + 6.0f * u, cy - lh * 0.5f), u32(graffiti ? kHkWhite : kKeyText), "ZL ZR");
                x += kw;
                job("SECTIONS");
            }
            /* The button that opens and closes the menu itself
             * (Minus: a tap, a half-second hold, or L+R+Minus --
             * xinput_device.c's menu_button_tick). Display only,
             * like the other chips. */
            dash_chip();
            job("CLOSE");
            /* While a slider row holds the focus, name the fine
             * step (build I) where the eye already is: the A tile
             * plus the words. */
            if (g_focus_row >= 0 && g_focus_row < pg.nrows && rows[g_focus_row].kind == DK_R_SLIDER) {
                tile(DK_SPR_TILE_A);
                wdl->AddText(ImVec2(x + 6.0f * u, cy - lh * 0.5f), u32(graffiti ? kHkWhite : kFootBright), "+ DPAD: FINE STEP");
                x += 6.0f * u + ImGui::CalcTextSize("+ DPAD: FINE STEP").x + 16.0f * u;
            }
            ImGui::Dummy(ImVec2(0.0f, ih));
        } else {
            /* GRAFFITI: A is the HUD's yellow (the player's own act),
             * every other key its black with white letters. */
            chip("DPAD", "MOVE", graffiti ? kHkStrip : kKeyFace, graffiti ? kHkWhite : kKeyText);
            chip("A", "SELECT", graffiti ? kHkYelT : kCyan, graffiti ? kHkInk : kInk);
            chip("B", "BACK", graffiti ? kHkStrip : kMagenta, graffiti ? kHkWhite : kInk);
            chip(touch ? "LB RB" : "L R", "TABS", graffiti ? kHkStrip : kKeyFace, graffiti ? kHkWhite : kKeyText);
            if (jump_strip)  /* only GRAFFITI has the strip */
                chip(touch ? "LT RT" : "ZL ZR", "SECTIONS", kHkStrip, kHkWhite);
            /* The button that opens and closes the menu itself (Minus:
             * a tap, a half-second hold, or L+R+Minus -- xinput_device.c's
             * menu_button_tick). Display only, like the other chips. */
            chip(touch ? "VIEW" : "-", "CLOSE", graffiti ? kHkStrip : kKeyFace, graffiti ? kHkWhite : kKeyText);
            /* The fine step's footer name, shown while a slider
             * row holds the focus (build I). */
            if (g_focus_row >= 0 && g_focus_row < pg.nrows && rows[g_focus_row].kind == DK_R_SLIDER)
                chip("A + DPAD", "FINE STEP", graffiti ? kHkStrip : kKeyFace, graffiti ? kHkWhite : kKeyText);
        }
        ImGui::PopFont();
    }
    ImGui::PopFont();
    ImGui::End();

    /* ── The choice list: an ImGui popup under its row. Browsing
     * commits nothing extra -- the row's own set() is the commit,
     * which for the music row IS the commit (left/right only stage)
     * and for a district opens the jump confirmation. ── */
    if (g_choice_row >= 0 && g_choice_row < pg.nrows && !modal_up) {
        /* !modal_up: the list never opens over a dialog. A row can
         * only be activated while it holds the pad's focus, and
         * while a modal is up the focus lives in the dialog (see
         * note_focus and the modal block), so this is a guard, not
         * a path -- but if a press ever did land here, opening the
         * list would close the modal in the popup stack
         * (OpenPopupEx closes back to the caller's level) while the
         * core still holds it armed and unanswered. */
        const DkRow *r = &rows[g_choice_row];
        /* Open once, on the activation frame only. The previous
         * shape re-opened the popup on any frame it found closed,
         * which undid a nav Cancel in the same frame it landed:
         * the list could be picked from, but never backed out of. */
        if (g_choice_fresh)
            ImGui::OpenPopup("dkchoice");
        /* Sized and placed before it opens, inside the body alone:
         * auto height under a bottom row ran over the footer, and
         * a long list (PLAY A TRACK) ran past the menu at both
         * ends. A Selectable is one text line (imgui_widgets.cpp),
         * so the list height is exact; taller than the body, it
         * is capped to the body and scrolls, widened by the
         * scrollbar so no name is clipped. */
        const int nc0 = dk_menu_row_nchoices(r);
        ImGui::PushFont(nullptr, 17.0f * u);
        const float line_h = ImGui::GetTextLineHeight();
        ImGui::PopFont();
        /* A list that carries pictures (the GRAFFITI page's two)
         * reserves its picture strip in the height too, so the
         * popup is one size whether the focused design has been
         * read yet or not. The strip is sized off the pick the
         * list opens on; every item in a list shares its kind. */
        const unsigned pv_flags = dk_menu_row_flags(r);
        const int pv_open = pv_flags & DK_ROW_F_MUSIC ? dk_menu_music_stage()
                          : pv_flags & DK_ROW_F_TRACK ? dk_menu_track_stage()
                          : pv_flags & DK_ROW_F_CUSTOM ? dk_menu_custom_stage()
                          : pv_flags & DK_ROW_F_TRKRM ? dk_menu_trkrm_stage()
                          : pv_flags & DK_ROW_F_DISTRICT ? dk_menu_district_stage(r)
                          : r->get(r->arg);
        DkPreview pv0;
        const bool pv_row = dk_menu_choice_preview(r, pv_open, &pv0) != 0;
        /* ── The big picker (round two of the GRAFFITI tab): a
         * list that carries pictures is a browser, not a
         * dropdown, and the anchored dropdown was "yuck to
         * navigate". The preview lists (CHANGE GRAFFITI's two
         * steps, REMOVE IMPORTED TAG) open centred on the panel
         * at a roomier size -- 21pt rows with taller hits, the
         * preview plate at up to twice its room, up to ten rows
         * visible before the list scrolls inside its fixed box.
         * Every other choice list keeps the anchored geometry
         * below, untouched: those are short settings lists, and
         * choice_box() is host-tested shared geometry. ── */
        const bool big = pv_row;
        float pv_scale = 1.0f;   /* the plate's draw scale (big picker only) */
        float big_row_h = 0.0f;  /* a big picker's row height */
        float pv_strip = pv_row ? pv0.room_h * u + 8.0f * u : 0.0f;
        float pop_w, pop_h;
        ImVec2 pop_pos;
        if (big) {
            ImGui::PushFont(nullptr, 21.0f * u);
            const float line21 = ImGui::GetTextLineHeight();
            float text_w = 0.0f;
            for (int j = 0; j < nc0; j++) {
                const float cw2 = ImGui::CalcTextSize(r->choices[j]).x;
                if (cw2 > text_w) text_w = cw2;
            }
            ImGui::PopFont();
            big_row_h = line21 + 8.0f * u;
            pop_w = ImMin(pw * 0.58f, ImMax(text_w + 28.0f * u + 64.0f * u, 380.0f * u));
            /* The plate at up to twice its room, never wider than
             * the popup's inside. */
            if (pv0.room_w > 0) {
                pv_scale = ImMin(2.0f, (pop_w - 24.0f * u) / (pv0.room_w * u));
                if (pv_scale < 1.0f) pv_scale = 1.0f;
            }
            pv_strip = pv0.room_h * u * pv_scale + 8.0f * u;
            const int shown = nc0 < 10 ? nc0 : 10;
            pop_h = 2.0f * 10.0f * u + 2.0f * u + pv_strip
                  + (shown > 0 ? shown * big_row_h + (shown - 1) * ImGui::GetStyle().ItemSpacing.y : 0.0f);
            const float cap = ph * 0.86f;
            const bool scrolls = nc0 > shown || pop_h > cap;
            if (pop_h > cap) pop_h = cap;
            if (scrolls) pop_w += ImGui::GetStyle().ScrollbarSize + 4.0f * u;
            pop_pos = ImVec2(px + (pw - pop_w) * 0.5f, py + (ph - pop_h) * 0.5f);
        } else {
            const float list_h = 2.0f * 10.0f * u + 2.0f * u + pv_strip
                               + (nc0 > 0 ? nc0 * line_h + (nc0 - 1) * ImGui::GetStyle().ItemSpacing.y : 0.0f);
            const ChoiceBox box = choice_box(g_choice_row_y0, g_choice_anchor.y, list_h,
                                             g_body_y0, g_body_y1, 2.0f * u);
            pop_w = g_choice_w + (box.capped ? ImGui::GetStyle().ScrollbarSize + 4.0f * u : 0.0f);
            pop_h = box.h;
            pop_pos = ImVec2(g_choice_anchor.x - pop_w, box.y);
        }
        /* Always, not Appearing: BeginPopup forces
         * AlwaysAutoResize, and an Appearing size only overrides
         * it on the first frame (imgui.cpp, size_set_by_api) --
         * from the second frame the list would grow back to its
         * full content height. The anchor and body are fixed
         * while the list is open, so always is the same box. */
        ImGui::SetNextWindowPos(pop_pos, ImGuiCond_Always);
        ImGui::SetNextWindowSize(ImVec2(pop_w, pop_h), ImGuiCond_Always);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(12.0f * u, 10.0f * u));
        /* v4: the list as a HUD strip, square and edged in the empty
         * grey, the current pick on the yellow (popped below). */
        if (graffiti) {
            ImGui::PushStyleColor(ImGuiCol_PopupBg, kHkStrip);
            ImGui::PushStyleColor(ImGuiCol_Border, kHkEmpty);
            ImGui::PushStyleVar(ImGuiStyleVar_PopupRounding, 0.0f);
            ImGui::PushStyleVar(ImGuiStyleVar_PopupBorderSize, 1.5f * u);
        }
        if (ImGui::BeginPopup("dkchoice")) {
            ImGui::PushFont(nullptr, (big ? 21.0f : 17.0f) * u);
            const unsigned flags = dk_menu_row_flags(r);
            int nc = dk_menu_row_nchoices(r);
            int cur = flags & DK_ROW_F_MUSIC ? dk_menu_music_stage()
                    : flags & DK_ROW_F_TRACK ? dk_menu_track_stage()
                    : flags & DK_ROW_F_CUSTOM ? dk_menu_custom_stage()
                    : flags & DK_ROW_F_TRKRM ? dk_menu_trkrm_stage()
                    : flags & DK_ROW_F_DISTRICT ? dk_menu_district_stage(r)
                    : r->get(r->arg);
            /* The picture strip, at the list's head: reserved
             * whether or not the focused design's picture is in
             * yet, so the list below it never moves. */
            ImVec2 pv_min(0, 0);
            float pv_w_avail = 0.0f;
            int pv_focus = cur;
            if (pv_row) {
                pv_min = ImGui::GetCursorScreenPos();
                pv_w_avail = ImGui::GetContentRegionAvail().x;
                ImGui::Dummy(ImVec2(1.0f, pv_strip));
            }
            for (int j = 0; j < nc; j++) {
                bool sel = j == cur;
                if (sel) {
                    ImGui::PushStyleColor(ImGuiCol_Header, graffiti ? kHkYelT : kOrange);
                    ImGui::PushStyleColor(ImGuiCol_Text, graffiti ? kHkInk : kInk);
                }
                if (big ? ImGui::Selectable(r->choices[j], sel, 0, ImVec2(0.0f, big_row_h))
                        : ImGui::Selectable(r->choices[j], sel)) {
                    r->set(r->arg, j);
                    ImGui::CloseCurrentPopup();
                    g_restore_row = g_choice_row;  // focus returns to the row
                    g_restore_age = 0;
                    g_choice_row = -1;
                }
                if (pv_row && ImGui::IsItemFocused()) pv_focus = j;
                if (sel) {
                    ImGui::PopStyleColor(2);
                    if (g_choice_fresh) {
                        ImGui::SetItemDefaultFocus();
                        /* A capped list opens on its current pick,
                         * not at its head with the pick scrolled
                         * away. */
                        ImGui::ScrollToItem(ImGuiScrollFlags_KeepVisibleCenterY |
                                            ImGuiScrollFlags_NoScrollParent);
                    }
                }
            }
            /* The focused item's picture, on its plate in the
             * strip: the design itself, or nothing -- while it is
             * being read the strip just stays empty. */
            if (pv_row) {
                DkPreview pv;
                if (dk_menu_choice_preview(r, pv_focus, &pv) && pv.state == DK_PREVIEW_READY) {
                    pv_upload(pv);
                    if (g_pv_td) {
                        ImDrawList *pdl = ImGui::GetWindowDrawList();
                        const float pw2 = pv.room_w * u * pv_scale, ph2 = pv.room_h * u * pv_scale;
                        const ImVec2 c(pv_min.x + (pv_w_avail - pw2) * 0.5f, pv_min.y + 4.0f * u);
                        pdl->AddRectFilled(c, ImVec2(c.x + pw2, c.y + ph2), u32(graffiti ? kHkInk : kChipFace));
                        pdl->AddRect(c, ImVec2(c.x + pw2, c.y + ph2), u32(graffiti ? kHkEmpty : kChipEdge), 0.0f, 1.0f * u, 0);
                        const ImVec2 ip(c.x + (pw2 - pv.w * u * pv_scale) * 0.5f, c.y + (ph2 - pv.h * u * pv_scale) * 0.5f);
                        pdl->AddImage(g_pv_td->GetTexRef(), ip, ImVec2(ip.x + pv.w * u * pv_scale, ip.y + pv.h * u * pv_scale),
                                      ImVec2(0, 0), ImVec2(float(pv.w) / g_pv_td->Width, float(pv.h) / g_pv_td->Height));
                    }
                }
            }
            g_choice_fresh = false;
            ImGui::PopFont();
            ImGui::EndPopup();
        } else {
            /* Dismissed (nav Cancel): nothing committed, and the
             * pad's focus goes back to the row that opened the list
             * instead of being left wherever the popup dropped it. */
            g_restore_row = g_choice_row;
            g_restore_age = 0;
            g_choice_row = -1;
            g_choice_fresh = false;
        }
        if (graffiti) {
            ImGui::PopStyleVar(2);
            ImGui::PopStyleColor(2);
        }
        ImGui::PopStyleVar();
    }

    /* ── A modal, over the panel: caution stripe, title plate,
     * body, and the two buttons the core resolves. ── */
    {
        int action = dk_menu_modal_action();
        if (action != DK_ACT_NONE) {
            if (g_modal_shown != action) {
                ImGui::OpenPopup("dkmodal");
                g_modal_shown = action;
                g_modal_fresh = true;
            }
            float mw = pw * 0.64f;
            /* Centred on the panel, which is the screen's centre
             * except where a touch screen docks it to one side. */
            ImGui::SetNextWindowPos(ImVec2(px + (pw - mw) * 0.5f, py + ph * 0.5f), ImGuiCond_Appearing,
                                    ImVec2(0.0f, 0.5f));
            ImGui::SetNextWindowSize(ImVec2(mw, 0.0f), ImGuiCond_Appearing);
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(20.0f * u, 16.0f * u));
            /* v4: the dialog in the HUD's terms -- the black strip,
             * square, the caution stripe in its danger red, the title
             * and the confirm on its yellow (popped below). */
            if (graffiti) {
                ImGui::PushStyleColor(ImGuiCol_PopupBg, kHkStrip);
                ImGui::PushStyleColor(ImGuiCol_Border, kHkEmpty);
                ImGui::PushStyleVar(ImGuiStyleVar_PopupRounding, 0.0f);
                ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 0.0f);
            }
            if (ImGui::BeginPopupModal("dkmodal", nullptr,
                                       ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoTitleBar |
                                       ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize |
                                       ImGuiWindowFlags_NoSavedSettings)) {
                ImGui::PushFont(nullptr, 17.0f * u);
                ImDrawList *dl = ImGui::GetWindowDrawList();
                {
                    ImVec2 p = ImGui::GetCursorScreenPos();
                    float w = ImGui::GetContentRegionAvail().x;
                    float bh = 6.0f * u, bw = 18.0f * u;
                    for (int row2 = 0; row2 < 2; row2++) {
                        int k = row2;
                        for (float x = -row2 * bw * 0.5f; x < w; x += bw, k++) {
                            float x0 = x < 0.0f ? 0.0f : x, x1 = x + bw > w ? w : x + bw;
                            if (x1 > x0)
                                dl->AddRectFilled(ImVec2(p.x + x0, p.y + row2 * bh),
                                                  ImVec2(p.x + x1, p.y + (row2 + 1) * bh),
                                                  u32(k % 2 == 0 ? (graffiti ? kHkRed : kOrange) : kHazardInk));
                        }
                    }
                    ImGui::Dummy(ImVec2(w, 2.0f * bh + 10.0f * u));
                }
                {
                    const char *t = dk_menu_modal_title();
                    plate(t, ImVec2(ImGui::CalcTextSize(t).x + 16.0f * u, 30.0f * u),
                          graffiti ? kHkYelT : kOrange, graffiti ? kHkInk : kInk);
                }
                ImGui::Dummy(ImVec2(0.0f, 8.0f * u));
                ImGui::TextWrapped("%s", dk_menu_modal_body());
                ImGui::Dummy(ImVec2(0.0f, 12.0f * u));
                if (action == DK_ACT_BIND) {
                    /* No buttons to land on: every button is an answer
                     * here, A and B included. The core shuts the prompt
                     * on a press, on Minus, or when the time is up. */
#if defined(ANDROID)
                    ImGui::TextColored(graffiti ? kHkCyanT : kAmber, "VIEW CANCELS. CLOSING IN %d", dk_menu_bind_left());
#elif defined(_WIN32)
                    ImGui::TextColored(graffiti ? kHkCyanT : kAmber, "ESC CANCELS. CLOSING IN %d", dk_menu_bind_left());
#else
                    ImGui::TextColored(graffiti ? kHkCyanT : kAmber, "- CANCELS. CLOSING IN %d", dk_menu_bind_left());
#endif
                    if (pointer_ui) {
                        ImGui::PushItemFlag(ImGuiItemFlags_NoNav, true);  /* the pad's presses are all answers */
                        ImGui::PushStyleColor(ImGuiCol_Button, graffiti ? kHkInk : kChipFace);
                        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, graffiti ? kHkEmpty : kActFace);
                        ImGui::PushStyleColor(ImGuiCol_ButtonActive, graffiti ? kHkInk : kChipFace);
                        ImGui::PushStyleColor(ImGuiCol_Text, graffiti ? kHkWhite : kMagenta);
                        if (ImGui::Button("CANCEL", ImVec2(ImGui::CalcTextSize("CANCEL").x + 20.0f * u, 34.0f * u)))
                            nv2a_dk_menu_capture_cancel();
                        ImGui::PopStyleColor(4);
                        ImGui::PopItemFlag();
                    }
                    if (dk_menu_bind_poll()) {
                        ImGui::CloseCurrentPopup();
                        g_modal_shown = DK_ACT_NONE;
                        g_restore_row = g_focus_row;
                        g_restore_age = 0;
                    }
                    g_modal_fresh = false;
                } else {
                    /* The key letters only where a pad is in to press them,
                     * or a keyboard on the builds that have one;
                     * a finger just taps the words. */
                    const bool keys = !touch || (dk_ui_pad_connected && dk_ui_pad_connected())
                                             || (dk_ui_keyboard_present && dk_ui_keyboard_present());
                    /* A notice asks nothing: one button, and Cancel shuts it too. */
                    const bool notice = action == DK_ACT_NOTICE;
#if defined(_WIN32)
                    /* The desktop's keys, in the latch's own positions:
                     * K is Select, Space is Cancel. */
                    const char *ok = notice ? (keys ? "K  OK" : "OK")
                                   : action == DK_ACT_CHEAT_WARNING ? (keys ? "K  I UNDERSTAND" : "I UNDERSTAND")
                                                                    : (keys ? "K  CONFIRM" : "CONFIRM");
                    const char *no = action == DK_ACT_CHEAT_WARNING ? (keys ? "SPACE  GO BACK" : "GO BACK")
                                                                    : (keys ? "SPACE  CANCEL" : "CANCEL");
#else
                    const char *ok = notice ? (keys ? "A  OK" : "OK")
                                   : action == DK_ACT_CHEAT_WARNING ? (keys ? "A  I UNDERSTAND" : "I UNDERSTAND")
                                                                    : (keys ? "A  CONFIRM" : "CONFIRM");
                    const char *no = action == DK_ACT_CHEAT_WARNING ? (keys ? "B  GO BACK" : "GO BACK")
                                                                    : (keys ? "B  CANCEL" : "CANCEL");
#endif
                    bool close = false;
                    const ImVec4 okf = graffiti ? kHkYelT : kOrange;
                    ImGui::PushStyleColor(ImGuiCol_Button, okf);
                    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, okf);
                    ImGui::PushStyleColor(ImGuiCol_ButtonActive, okf);
                    ImGui::PushStyleColor(ImGuiCol_Text, graffiti ? kHkInk : kInk);
                    if (ImGui::Button(ok, ImVec2(ImGui::CalcTextSize(ok).x + 20.0f * u, 34.0f * u))) {
                        dk_menu_modal_confirm();
                        close = true;
                    }
                    const ImGuiID ok_id = ImGui::GetItemID();
                    const bool ok_focused = ImGui::IsItemFocused();
                    if (g_modal_fresh) {
                        ImGui::SetItemDefaultFocus();
                        g_modal_fresh = false;
                    }
                    ImGui::PopStyleColor(4);
                    bool no_focused = false;
                    if (!notice) {
                    float no_w = ImGui::CalcTextSize(no).x + 20.0f * u;
                    ImGui::SameLine(0.0f, 0.0f);
                    ImGui::SetCursorPosX(ImGui::GetWindowWidth() - ImGui::GetStyle().WindowPadding.x - no_w);
                    ImGui::PushStyleColor(ImGuiCol_Button, graffiti ? kHkInk : kChipFace);
                    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, graffiti ? kHkEmpty : kActFace);
                    ImGui::PushStyleColor(ImGuiCol_ButtonActive, graffiti ? kHkInk : kChipFace);
                    ImGui::PushStyleColor(ImGuiCol_Text, graffiti ? kHkWhite : kMagenta);
                    if (ImGui::Button(no, ImVec2(no_w, 34.0f * u))) {
                        dk_menu_modal_cancel();
                        close = true;
                    }
                    no_focused = ImGui::IsItemFocused();
                    ImGui::PopStyleColor(4);
                    }
                    if (ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false)) {
                        dk_menu_modal_cancel();
                        close = true;
                    }
                    /* The dialog is modal for the pad, not just in name:
                     * while it is up, the pad's focus lives on its own
                     * buttons. If neither holds it (the nav init went
                     * elsewhere, or focus was moved behind the dialog),
                     * put it on the confirm button outright, the same
                     * SetFocusID the rows' restore uses -- inside the
                     * dialog's own window, so nothing behind it can be
                     * navigated or activated until it closes. Self-
                     * limiting: once a button holds focus this stops. */
                    if (!close && !ok_focused && !no_focused && ok_id != 0)
                        ImGui::SetFocusID(ok_id, ImGui::GetCurrentWindow());
                    if (close) {
                        ImGui::CloseCurrentPopup();
                        g_modal_shown = DK_ACT_NONE;
                    }
                }
                ImGui::PopFont();
                ImGui::EndPopup();
            } else if (!ImGui::IsPopupOpen("dkmodal")) {
                /* The popup was closed behind our back (the popup
                 * stack was cut by another open) while the core
                 * still holds the modal armed: forget that we showed
                 * it, so it opens again next frame instead of
                 * staying armed and invisible for good. */
                g_modal_shown = DK_ACT_NONE;
            }
            if (graffiti) {
                ImGui::PopStyleVar(2);
                ImGui::PopStyleColor(2);
            }
            ImGui::PopStyleVar();
        } else {
            g_modal_shown = DK_ACT_NONE;
        }
    }
}

/* ---- The achievements inlay card: drawing ---------------------------
 * ach_card.c builds the geometry with dk_hudkit into its OWN buffers
 * (page cap 100,352 verts, banner cap 16,384; never the shared
 * HK_MAX_VERTS buffer) and collects the lettering as ach_sans lines
 * in 1280x720 card space; the flush and the lettering are all that
 * happen here. The scale handed to the card is the frame height over
 * 720, the reference's own rule (1.5 at 1920x1080). */
/* The banner's own lettering (1 to 5 lines); the page keeps its own. */
static ach_sans s_ach_sans[16];
#define ACH_SANS_N ((int)(sizeof s_ach_sans / sizeof s_ach_sans[0]))

static const ach_state *ach_live(void)
{
    if (!xbox_ach_get_state) return nullptr;
    return xbox_ach_get_state();
}

static bool ach_card_up(int page)
{
    return page == dk_menu_ach_page() && !s_ach_dismissed && ach_live();
}

/* In runs: ImGui's indices are 16 bits unless the build says otherwise,
 * and the page alone can pass 65,536 vertices. PrimReserve starts a new
 * vertex offset between runs, never inside one. (Android's GL ES backend
 * has no vertex offsets, so that build sets 32-bit indices instead:
 * src/nv2a_dk/gl/CMakeLists.txt.) */
static void ach_flush(ImDrawList *dl, const HkBuf *b)
{
    const int run = 49152;  /* a whole number of triangles */
    if (!b || b->n <= 0) return;
    const ImVec2 uv = ImGui::GetIO().Fonts->TexUvWhitePixel;
    for (int at = 0; at < b->n; at += run) {
        const int n = b->n - at < run ? b->n - at : run;
        dl->PrimReserve(n, n);
        for (int i = at; i < at + n; i++) {
            dl->PrimWriteIdx((ImDrawIdx)(dl->_VtxCurrentIdx));
            dl->PrimWriteVtx(ImVec2(b->v[i].x, b->v[i].y), uv, b->v[i].col);
        }
    }
}

/* One collected line of lettering, set in the menu font. Card space
 * is scaled by K; y is a baseline (the menu font's own convention:
 * the top sits 0.82 of the size above it, as letter() reckons).
 * widest shrinks a line to fit; a description wraps at its widest
 * and steps down until its widest line clears the stamp, the spec's
 * rule C3 reckoned in this font (the widest wrapped line stands in
 * for the second line, the only wider one there can be). */
static void ach_sans_draw(ImDrawList *dl, const ach_sans *lines, int n, float K)
{
    ImFont *f = ImGui::GetFont();
    for (int i = 0; i < n; i++) {
        const ach_sans &e = lines[i];
        if (!e.text[0]) continue;
        float size = e.size * K;
        if (size < 4.0f) continue;
        unsigned r = 0, g = 0, bl = 0;
        if (sscanf(e.col, "#%02x%02x%02x", &r, &g, &bl) != 3) continue;
        const ImU32 col = IM_COL32(r, g, bl, 255);
        float x = e.x * K;
        if (e.is_desc) {
            const float wrap = e.widest * K;
            for (int it = 0; it < 24 && size > 6.0f; it++) {
                const ImVec2 m = f->CalcTextSizeA(size, FLT_MAX, wrap, e.text);
                if (m.y <= size * 1.6f || m.x <= 242.0f * K) break;
                size -= 0.5f * K;
            }
            const float w = f->CalcTextSizeA(size, FLT_MAX, wrap, e.text).x;
            if (e.align == 'm') x -= w * 0.5f;
            else if (e.align == 'e') x -= w;
            dl->AddText(f, size, ImVec2(x, e.y * K - size * 0.82f), col,
                        e.text, nullptr, wrap);
        } else if (e.line > 0.0f) {
            /* Wrapped at its widest, a set way from line to line. */
            const char *t = e.text, *end = t + strlen(t);
            for (float y = e.y; t < end; y += e.line) {
                const char *cut = f->CalcWordWrapPosition(size, t, end, e.widest * K);
                if (cut == t) cut++;  /* one letter at least */
                dl->AddText(f, size, ImVec2(x, y * K - size * 0.82f), col, t, cut);
                for (t = cut; t < end && *t == ' ';) t++;
            }
        } else {
            float w = f->CalcTextSizeA(size, FLT_MAX, 0.0f, e.text).x;
            while (e.widest > 0.0f && w > e.widest * K && size > 6.0f) {
                size -= 0.5f * K;
                w = f->CalcTextSizeA(size, FLT_MAX, 0.0f, e.text).x;
            }
            if (e.align == 'm') x -= w * 0.5f;
            else if (e.align == 'e') x -= w;
            dl->AddText(f, size, ImVec2(x, e.y * K - size * 0.82f), col, e.text);
        }
    }
}

/* Another side, d on from this one, keeping the row. */
static void ach_turn(int d, int sides)
{
    s_ach_sel = (s_ach_sel + d * 10 * sides + 40) % 40;
}

/* The page, full-frame over the menu's own scrim (the card draws its
 * dim first). Two layouts (ach_card.h): a touch screen gets the
 * phone's, one side at a time, and everything else the inlay card.
 *
 * Pad: up/down step the tracks, a trigger turns the tape over (the
 * card) or goes to the side before or after (the phone); the bumpers
 * stay the menu's page step, and B steps back to the page's rows
 * (feed_input). Touch: a tap picks a track or a side, a swipe across
 * goes to the next side, and the X steps back like B (the owner, Dec
 * 23, 2026: "an X on the achievements should bring you back to the
 * overlay menu"). The zones come from the drawing itself. */
static void ach_card_frame(int fb_w, int fb_h)
{
    static bool pressed;  /* this press began on the card */
    const ach_state *st = ach_live();
    if (!st) return;
    const bool touch = touch_overlay();
    const bool idle = dk_menu_modal_action() == DK_ACT_NONE && g_choice_row < 0;
    /* The card is the whole screen: feed_pointer must not read a tap on
     * it as one outside the menu's side panel, which shuts the menu. */
    g_panel_min = ImVec2(0.0f, 0.0f);
    g_panel_max = ImVec2(float(fb_w), float(fb_h));
    if (idle) {
        const int span = touch ? 10 : 20, lo = s_ach_sel / span * span;
        if (ImGui::IsKeyPressed(ImGuiKey_GamepadDpadUp, true) && s_ach_sel > lo) s_ach_sel--;
        if (ImGui::IsKeyPressed(ImGuiKey_GamepadDpadDown, true) && s_ach_sel < lo + span - 1) s_ach_sel++;
        if (ImGui::IsKeyPressed(ImGuiKey_GamepadL2, false)) ach_turn(-1, touch ? 1 : 2);
        if (ImGui::IsKeyPressed(ImGuiKey_GamepadR2, false)) ach_turn(1, touch ? 1 : 2);
    }
    ach_page_in in = {};
    in.layout = touch ? ACH_LAYOUT_PHONE : ACH_LAYOUT_CARD;
    in.pad = !touch || (dk_ui_pad_connected && dk_ui_pad_connected());
    in.paused = xbox_ach_paused_reason ? xbox_ach_paused_reason() : nullptr;
    in.fw = float(fb_w);
    in.fh = float(fb_h);
    in.sel = s_ach_sel;
    ach_page_out out;
    ach_card_draw_page(st, &in, &out);
    /* Before it is shown, so a tap's answer is on screen this frame. */
    /* A tap answers the card on a touch screen; the desktop mouse's
     * click is the same gesture (the zones come from the drawing
     * itself, and the card's layout stays the pad screen's). */
    const bool tap = touch || mouse_live();
    if (tap && ImGui::IsMouseClicked(0)) pressed = true;
    if (tap && ImGui::IsMouseReleased(0)) {
        const bool mine = pressed && idle;
        pressed = false;
        const ImVec2 a = ImGui::GetIO().MouseClickedPos[0], b = ImGui::GetIO().MousePos;
        const float dx = b.x - a.x, dy = b.y - a.y;
        if (!mine || !ImGui::IsMousePosValid(&b)) {
            /* a press from before the card, or a lost one */
        } else if (std::fabs(dx) > 70.0f * out.scale && std::fabs(dx) > 2.0f * std::fabs(dy)) {
            ach_turn(dx < 0.0f ? 1 : -1, 1);
        } else {
            const int z = ach_card_zone_at(&out, a.x, a.y);
            if (z == ACH_Z_NONE || z != ach_card_zone_at(&out, b.x, b.y)) {
                /* nothing there, or the finger slid off it */
            } else if (z == ACH_Z_CLOSE) {
                s_ach_dismissed = true;
            } else if (z >= ACH_Z_SIDE) {
                s_ach_sel = (z - ACH_Z_SIDE) * 10 + s_ach_sel % 10;
            } else {
                s_ach_sel = z - ACH_Z_ROW;
            }
        }
        if (in.sel != s_ach_sel) {
            in.sel = s_ach_sel;
            ach_card_draw_page(st, &in, &out);
        }
    }
    ImDrawList *dl = ImGui::GetBackgroundDrawList();
    ach_flush(dl, ach_card_page_buffer());
    ach_sans_draw(dl, out.sans, out.sans_n, out.scale);
}

/* The banner queue's gate for the overlay frame: pops the head banner
 * when idle (the runtime hands it over once; it stays the current
 * banner until banner_done). */
static bool ach_banner_gate(void)
{
    if (s_ban_phase != 0) return true;
    if (!xbox_ach_banner) return false;
    int t = -1, c = 0;
    if (!xbox_ach_banner(&t, &c)) return false;
    s_ban_idx = t;   /* a track index, or -2 for the old-save summary */
    s_ban_count = c;
    s_ban_phase = 1;
    s_ban_t = 0.0f;
    return true;
}

/* The banner over gameplay: slide in, hold, slide out (the spec's
 * proposed timings), the reel turning while it is up. It never draws
 * while the menu is up: the menu frame, not this one, runs those
 * presents. It also waits out the soul popup, per the build note. */
static void ach_banner_draw(int fb_w, int fb_h, float dt)
{
    if (!ach_banner_gate()) return;
    int soul_show = 0, soul_num = 0;
    float soul_out = 0.0f;
    if (xbox_hud_read_soul) {
        xbox_hud_read_soul(&soul_show, &soul_num, &soul_out);
        if (soul_show) return;
    }
    const ach_state *st = ach_live();
    if (!st) {
        s_ban_phase = 0;
        if (xbox_ach_banner_done) xbox_ach_banner_done();
        return;
    }
    s_ban_t += dt;
    s_ban_reel += dt * 1.2f;
    const float slide = 0.25f, hold = 4.0f;
    float x;
    if (s_ban_phase == 1) {
        float t = s_ban_t / slide;
        if (t >= 1.0f) { t = 1.0f; s_ban_phase = 2; s_ban_t = 0.0f; }
        const float e = t * t * (3.0f - 2.0f * t);
        x = -478.0f + (28.0f + 478.0f) * e;
    } else if (s_ban_phase == 2) {
        x = 28.0f;
        if (s_ban_t >= hold) { s_ban_phase = 3; s_ban_t = 0.0f; }
    } else {
        float t = s_ban_t / slide;
        if (t >= 1.0f) {
            s_ban_phase = 0;
            s_ban_t = 0.0f;
            if (xbox_ach_banner_done) xbox_ach_banner_done();
            ach_card_release();
            return;
        }
        const float e = t * t * (3.0f - 2.0f * t);
        x = 28.0f - (28.0f + 478.0f) * e;
    }
    const float K = fb_h / 720.0f;
    int sn = 0;
    ach_card_draw_banner(st, s_ban_idx, s_ban_count, x, s_ban_reel, K,
                         s_ach_sans, ACH_SANS_N, &sn);
    ImDrawList *dl = ImGui::GetForegroundDrawList();
    ach_flush(dl, ach_card_banner_buffer());
    ach_sans_draw(dl, s_ach_sans, sn, K);
}


}  // namespace

/* ── NOW PLAYING: the track-name banner was REMOVED (Dec 21, 2026,
 * the owner's word: lose the old blue now-playing popup, on all
 * versions). The kernel still publishes each chosen track's artist
 * and title (kernel_file.c), and dk_menu_nowplaying_poll still
 * feeds the DECK HUD's tape label in hud_style_draw below; only
 * this panel's presentation is gone.
 * ── THE AREA NAME BANNER: REMOVED the same day, also on the owner's
 * word (lose the blue banner on entering an area, on all versions).
 * It showed the published area name in the same panel dress,
 * centred at the top, for three seconds on each entry into play.
 * Its whole publish chain went with it (the SHOW AREA NAMES row and
 * its area_names setting, xbox_area_banner_poll, dk_menu_area_poll):
 * nothing else read it. The Deck HUD's location strip is a separate
 * path (xbox_hud_area, the SHOW LOCATION row) and stays. */

/* FLAG -- INIT TIMING (needs a hardware A/B): everything init()
 * does -- the ImGui context, the pl shared-font load, the backend's
 * shader compiles and descriptor memory -- used to happen lazily at
 * the first menu open, mid-game, on the renderer thread: the known
 * first-open hitch. dk_imgui_menu_warm() runs the same one-time
 * init early instead, called by the renderer on its first present
 * (loading-screen time; present() running at all is the proof the
 * device, queue and shader services the backend init uses are up).
 * It is guarded by the same g_init/g_broken pair as the frame path,
 * so an opened menu finds the work done and dk_imgui_menu_frame is
 * otherwise unchanged. What the A/B must prove on hardware: that
 * init this early is as safe as init at first open (nothing in the
 * backend init depends on a presented frame -- it allocates and
 * compiles only -- but no run has exercised it this early), and
 * that the hitch is gone from the first open. */
void dk_imgui_menu_warm(void)
{
    if (g_broken) return;
    if (!g_init) {
        g_init = true;
        init();
    }
}

/* The host HUD's readiness, for the port's catch: init has run
 * and the front-end is not broken. dk_imgui_overlay_frame
 * returns early on the same pair; this is that gate, readable
 * from outside (Handoffs row 798). */
int dk_imgui_overlay_ready(void)
{
    return g_init && !g_broken;
}

/* ---- The HUD styles --------------------------------------------------------
 * HUD STYLE REFINED, REMADE or DECK: the pieces the port caught the game drawing
 * this moment (port/recomp_manual.c, which also left the originals out),
 * redrawn by dk_hudkit.c as one run of untextured triangles (the font
 * atlas' white texel) on the background list, so the HUD costs one draw
 * command and sits under any banner. Weak, so a build without the port's
 * half links and draws nothing. */
extern "C" {
void dk_ui_pic_rect(int *r);
__attribute__((weak)) int xbox_hud_style(void);
__attribute__((weak)) int xbox_hud_read_split(HudSplit *out);
__attribute__((weak)) void xbox_hud_split_name(int who, char *out, size_t n);
/* The frame counter's line where the build draws it here (GL ES:
 * encore_menu_gl.cpp); the Switch draws its own. */
__attribute__((weak)) int dk_ui_corner_text(char *out, size_t cap);
__attribute__((weak)) void xbox_hud_read(int *show, float *health, int *cans, int *cap, float *speed,
                                         int *boosting);
__attribute__((weak)) void xbox_hud_read_score(int *show_score, uint32_t *score,
                                               int *show_combo, uint32_t *base, uint32_t *mult,
                                               uint32_t *accum, uint32_t *total, float *fade,
                                               int *finished, int *show_tricks, uint32_t *tricks);
__attribute__((weak)) float xbox_hud_combo_hold(void);       /* a slide holding the combo, 1 to 0 (recomp_manual.c) */
__attribute__((weak)) void xbox_hud_read_name(int *show, char *buf, size_t cap,
                                              float *fade, float *slide);
__attribute__((weak)) void xbox_hud_rider(char *out, size_t n);
__attribute__((weak)) void xbox_hud_read_soul(int *show, int *number, float *out);
__attribute__((weak)) void xbox_hud_read_soul_live(int *show, float *red, float *alpha, float *scale);
__attribute__((weak)) void xbox_hud_read_item(int *known, int *item);
__attribute__((weak)) unsigned xbox_hud_trick_cans(void);     /* cans earned by tricks (recomp_manual.c) */
__attribute__((weak)) int nv_window_pref_boost_hold(void);   /* BOOST: HOLD (nv2a_dk_menu.c) */
__attribute__((weak)) void xbox_hud_read_tags(int *show, int *done, int *total, int *left, float *pulse);
__attribute__((weak)) int xbox_hud_area(char *out, size_t n);
__attribute__((weak)) int xbox_phone_goal(char *out, size_t n);     /* the mission's line (port/phone_goal.h) */
__attribute__((weak)) unsigned xbox_phone_goal_serial(void);        /* counts the lines the banner has been given */
__attribute__((weak)) int xbox_phone_goal_typed(void);              /* how much of it the game has typed, 0 all */
__attribute__((weak)) int xbox_hud_call(void);                      /* a talk box is up, bottom left */
__attribute__((weak)) int xbox_save_protect_notice(char *out, size_t n);
__attribute__((weak)) void xbox_hud_read_race(int *show_timer, float *timer_s, int *show_race,
                                              int *place, int *lap, int *laps);
__attribute__((weak)) void xbox_hud_read_say(int *show_count, float bright[4], float grow[4], int *word, float *in);
__attribute__((weak)) int xbox_hud_read_count(int *done, int *total, float *in);       /* sprayed, but not the area's tags */
__attribute__((weak)) int xbox_hud_read_jet(unsigned *score);                          /* Jet Technique's, on show throughout */
__attribute__((weak)) void xbox_hud_read_pickup(int *show, int *pickup, int *spin, float *fade);
__attribute__((weak)) int xbox_hud_read_talk(int kind, char *text, unsigned char *marked, size_t cap, int *shown,
                                             int *button, const char **who);    /* 0 a call, 1 a speech bubble, 2 a notice */
__attribute__((weak)) unsigned xbox_hud_talk_face(unsigned char *out, unsigned have);   /* who is calling, kFaceSide square */
/* a match's scores, a question (0) and the message box (1), the port's part
 * in taking the game's own away: port/hud_box.h */
__attribute__((weak)) int xbox_hud_read_scores(int *middle, const char *name[HK_SIDES], int count[HK_SIDES], int colour[HK_SIDES]);
__attribute__((weak)) int xbox_hud_read_box(int kind, int *pick, int *port, int *waits);
/* the full screens (port/hud_page.h): their parts are 2 on, in its order */
__attribute__((weak)) int xbox_hud_read_loading(void);
__attribute__((weak)) int xbox_hud_read_pause(unsigned char id[HK_PAUSE_ROWS], unsigned char on[HK_PAUSE_ROWS], int *pick, char *line,
                                              size_t cap, int *done, int *total, int more[4], unsigned *open);
__attribute__((weak)) int xbox_hud_read_book(char text[HK_BOOK_LINES][HK_BOOK_TEXT], unsigned char done[HK_BOOK_LINES], int *lines, int *area);
__attribute__((weak)) int xbox_hud_read_skaters(const char *name[HK_RACK_SLOTS], unsigned char on[HK_RACK_SLOTS],
                                                signed char face[HK_RACK_SLOTS], int *pick);
__attribute__((weak)) int xbox_hud_brief_up(void);
__attribute__((weak)) int xbox_hud_garage_up(void);
__attribute__((weak)) int xbox_hud_read_garage(int *page, int at[4], float vol[2], char text[HK_GARAGE_LINES][HK_GARAGE_TEXT], unsigned char on[HK_GARAGE_LINES],
                                               unsigned char done[HK_GARAGE_LINES], char line[HK_GARAGE_TEXT], char more[HK_GARAGE_TEXT], char best[HK_GARAGE_BEST][HK_GARAGE_TEXT]);
__attribute__((weak)) int xbox_hud_read_brief(int *kind, int *press, char *line, size_t cap, int *ways, float way[HK_BRIEF_WAY][3],
                                              int *things, unsigned char what[HK_BRIEF_MARKS], float at[HK_BRIEF_MARKS][3]);
__attribute__((weak)) const PhCity *phone_city_get(void);
__attribute__((weak)) const PhMap *phone_map_get(void);
__attribute__((weak)) int phone_map_marks_get(PhMarks *k);
__attribute__((weak)) void xbox_hud_box_beat(int can_draw);
__attribute__((weak)) void xbox_hud_box_drawn(int kind);
__attribute__((weak)) float xbox_cutscene_prompt(float *fill, int *seen);
}

/* The picture of who is calling, for a call's cassette: the game's own, from
 * the player's disc (port/hud_talk.h), in a texture that lives only as long as
 * the call does, since the renderer has few places for textures. */
constexpr int kFaceSide = 96;                   /* TALK_FACE_SIDE */
static ImTextureData *g_face_td = nullptr;
static unsigned g_face_have = 0;                /* the picture it holds, 0 none */
static int g_face_idle = 0;
static bool g_talk_up = false;                  /* one of them is on the screen, or on its way out */

static void face_take(void)
{
    static uint8_t px[kFaceSide * kFaceSide * 4];
    const unsigned now = xbox_hud_talk_face ? xbox_hud_talk_face(px, g_face_td ? g_face_have : 0) : 0;
    g_face_idle = 0;
    if (g_face_td && (g_face_td->WantDestroyNextFrame || g_face_td->Status == ImTextureStatus_WantDestroy
                      || g_face_td->Status == ImTextureStatus_Destroyed))
        return;                                 /* the last call's is still going: a few frames */
    if (!now) { g_face_have = 0; return; }
    if (g_face_td && now == g_face_have) return;
    if (!g_face_td) {
        g_face_td = IM_NEW(ImTextureData)();
        g_face_td->Create(ImTextureFormat_RGBA32, kFaceSide, kFaceSide);
        g_face_td->SetStatus(ImTextureStatus_WantCreate);
        ImGui::RegisterUserTexture(g_face_td);
    }
    memcpy(g_face_td->Pixels, px, sizeof px);
    if (g_face_td->Status != ImTextureStatus_WantCreate) {
        ImTextureRect r = { 0, 0, (unsigned short)kFaceSide, (unsigned short)kFaceSide };
        g_face_td->Updates.resize(0);
        g_face_td->Updates.push_back(r);
        g_face_td->UpdateRect = r;
        g_face_td->SetStatus(ImTextureStatus_WantUpdates);
    }
    g_face_have = now;
}

/* Between calls: let the texture go, as pv_tex_drop does. */
static void face_drop(void)
{
    if (!g_face_td) return;
    g_face_have = 0;
    if (g_face_td->TexID != ImTextureID_Invalid) {
        if (g_face_td->Status != ImTextureStatus_WantDestroy && ++g_face_idle >= 4) {
            g_face_td->WantDestroyNextFrame = true;
            g_face_td->UnusedFrames = 1;
            g_face_td->SetStatus(ImTextureStatus_WantDestroy);
        }
        return;
    }
    g_face_idle = 0;
    ImGui::UnregisterUserTexture(g_face_td);
    IM_DELETE(g_face_td);
    g_face_td = nullptr;
}

/* One of the three as the game has it. */
static int talk_read(int kind, HkTalk *k)
{
    const char *who = "";
    memset(k, 0, sizeof *k);
    if (!xbox_hud_read_talk || !xbox_hud_read_talk(kind, k->text, k->marked, sizeof k->text, &k->shown, &k->button, &who))
        return 0;
    snprintf(k->who, sizeof k->who, "%s", who);
    return k->show = 1;
}

static bool g_scores_up = false;                /* as g_talk_up */

/* A question or a message is up: 1 while there is one to draw. */
static int box_pending(void)
{
    int a, p, w;
    return xbox_hud_read_box && (xbox_hud_read_box(0, &a, &p, &w) || xbox_hud_read_box(1, &a, &p, &w));
}

/* How many pieces within each other can fade as one picture each this frame
 * (dk_hudkit.h, HkBuf), and how many were asked for: the second's room is
 * taken only once something needs it. RECOMP_DK_FADE_WHOLE=0 has each shape
 * fade by itself, as it used to. */
static_assert(DK_KEEP_LEVELS == HK_FADE_LEVELS, "the kit's levels are the backend's");
static int g_keep_have = 0, g_keep_want = 1;
static void fade_whole_ask(int fb_w, int fb_h)
{
    static int on = -1;
    if (on < 0) {
        const char *e = getenv("RECOMP_DK_FADE_WHOLE");
        on = !e || atoi(e);
    }
    g_keep_have = on ? dk_imgui_keep_room(g_keep_want, fb_w, fb_h) : 0;
}

static HkBuf kit_buf(HkVert *v, int cap)
{
    HkBuf b = {};
    b.v = v;
    b.cap = cap;
    b.whole = g_keep_have > 0;
    return b;
}
static void kit_again(HkBuf *b) { b->n = b->fades = 0; }

/* A run of the kit's triangles, on dl, in the game's picture; what fades in
 * it does so as one picture (hk_fade_plan). */
static void kit_put(ImDrawList *dl, const HkBuf *k, const int pic[4])
{
    static HkStep step[HK_STEPS];
    const ImGuiIO &io = ImGui::GetIO();
    const ImVec2 uv = io.Fonts->TexUvWhitePixel;
    const float px = float(pic[0]), py = float(pic[1]), fw = io.DisplaySize.x, fh = io.DisplaySize.y;
    int want, i, j;
    if (!k->n) return;
    /* Nothing past the picture's edge: with bars beside it, what slides off
     * the picture would stand in them (the first run, Dec 31, 2026). */
    dl->PushClipRect(ImVec2(px, py), ImVec2(px + float(pic[2]), py + float(pic[3])), true);
    const int n = hk_fade_plan(k, float(pic[2]), float(pic[3]), g_keep_have, step, &want);
    if (want > g_keep_want) g_keep_want = ImMin(want, int(HK_FADE_LEVELS));
    for (i = 0; i < n; i++) {
        const HkStep &s = step[i];
        if (s.what == HK_STEP_TRIS) {
            dl->PrimReserve(s.n, s.n);
            for (j = s.at; j < s.at + s.n; j++) {
                ImU32 c = k->v[j].col;
                if (s.mul < 1) c = (c & 0x00FFFFFFu) | ImU32(float(c >> 24) * s.mul + 0.5f) << 24;
                dl->PrimWriteIdx((ImDrawIdx)(dl->_VtxCurrentIdx));
                dl->PrimWriteVtx(ImVec2(k->v[j].x + px, k->v[j].y + py), uv, c);
            }
        } else if (s.what == HK_STEP_KEEP) {
            DkKeep box = { s.level, int(s.x0 + px), int(s.y0 + py), int(s.x1 + px), int(s.y1 + py) };
            dl->AddCallback(dk_imgui_keep, &box, sizeof box);
        } else {
            bool up = false;
            const ImTextureID tex = ImTextureID(dk_imgui_keep_tex(s.level, &up));
            const float x0 = s.x0 + px, y0 = s.y0 + py, x1 = s.x1 + px, y1 = s.y1 + py;
            dl->AddImage(tex, ImVec2(x0, y0), ImVec2(x1, y1), ImVec2(x0 / fw, up ? 1 - y0 / fh : y0 / fh),
                         ImVec2(x1 / fw, up ? 1 - y1 / fh : y1 / fh), IM_COL32(255, 255, 255, int(s.mul * 255 + 0.5f)));
        }
    }
    dl->PopClipRect();
}

/* RECOMP_DK_HUD_TEST=<n>: a test view of the HUD (dk_hud_test.h), 0 none. */
static int hud_test(void)
{
    static int n = -1;
    if (n < 0) {
        const char *e = getenv("RECOMP_DK_HUD_TEST");
        n = e ? atoi(e) : 0;
        if (n < 0 || n > HK_TESTS) n = 0;
        if (n) fprintf(stderr, "[HUD] test view %d up\n", n);
    }
    return n;
}

/* ---- The full screens ------------------------------------------------------
 * Now Loading and the pages of the pause screen (port/hud_page.h): each
 * covers the picture, so the HUD isn't drawn under them, and what waits for
 * an answer still goes over them. Their pictures are the phone's copies of
 * the game's own models (dk_phone_map.h): the area's map, the city's, or a
 * skater's portrait in the corner of it, in one texture that is there only
 * with a page that has one. */
static struct MapTex {
    const int w, h;
    ImTextureData *td;
    const void *of;                             /* what it holds: a map, or the city's file, */
    unsigned key;                               /* and which places are open and where you are, or whose portrait */
    int idle;
} g_map[2] = { { PH_MAP_PAUSE_W, PH_MAP_PAUSE_H, nullptr, nullptr, 0, 0 }, { PH_MAP_WALL_W, PH_MAP_WALL_H, nullptr, nullptr, 0, 0 } };
static bool g_page_up = false;                  /* one of them was drawn last */
enum { MAP_AREA, MAP_CITY, MAP_FACE, MAP_WALL };        /* WALL in the second, the rest in the first */

/* Has it hold this, if it doesn't: true when it does. */
static bool map_take(int what, const void *of, unsigned key)
{
    MapTex &t = g_map[what == MAP_WALL];
    const PhMapPic *pc = nullptr;
    unsigned char *to;
    int x, y, k;
    t.idle = 0;
    if (!of) { t.of = nullptr; return false; }
    if (t.td && (t.td->WantDestroyNextFrame || t.td->Status == ImTextureStatus_WantDestroy || t.td->Status == ImTextureStatus_Destroyed))
        return false;
    if (t.td && t.of == of && t.key == key) return true;
    if (what == MAP_AREA || what == MAP_WALL) {
        pc = &((const PhMap *)of)->pic[what == MAP_WALL ? PH_MAP_WALL : PH_MAP_PAUSE];
        if (!pc->px || pc->w != t.w || pc->h != t.h) { t.of = nullptr; return false; }
    }
    if (what == MAP_FACE && (key & 0xFF) < PH_CITY_FACES && !((const PhCity *)of)->face[key & 0xFF]) { t.of = nullptr; return false; }
    if (!t.td) {
        t.td = IM_NEW(ImTextureData)();
        t.td->Create(ImTextureFormat_RGBA32, t.w, t.h);
        t.td->SetStatus(ImTextureStatus_WantCreate);
        ImGui::RegisterUserTexture(t.td);
    }
    to = (unsigned char *)t.td->Pixels;
    if (what == MAP_CITY) ph_city_paint((const PhCity *)of, key & 0x7FFFFF, int(key >> 23) - 1, to);
    else if (what == MAP_WALL) {                /* on nothing: its colours back from being times the cover */
        for (size_t i = 0; i < (size_t)t.w * t.h; i++) {
            const unsigned char *q = pc->px + 4 * i;
            for (k = 0; k < 3; k++) to[4 * i + k] = q[3] ? (unsigned char)ImMin(255, (q[k] * 255 + q[3] / 2) / q[3]) : 0;
            to[4 * i + 3] = q[3];
        }
    } else if (what == MAP_AREA) {
        for (y = 0; y < t.h; y++)               /* on the phone's grid, in its colours */
            for (x = 0; x < t.w; x++) {
                const unsigned char *q = pc->px + 4 * ((size_t)y * t.w + x);
                unsigned char g[3], *o = to + 4 * ((size_t)y * t.w + x);
                ph_map_ground(x, y, g);
                for (k = 0; k < 3; k++) o[k] = (unsigned char)ImMin(255, q[k] + g[k] * (255 - q[3]) / 255);
                o[3] = 255;
            }
    } else {                                    /* a portrait, on the window's own ground */
        const unsigned char *f = ((const PhCity *)of)->face[key & 0xFF];
        for (y = 0; y < PH_CITY_FACE; y++)
            for (x = 0; x < PH_CITY_FACE; x++) {
                static const unsigned char top[3] = { 66, 150, 140 }, foot[3] = { 44, 108, 112 };
                const unsigned char *q = f + 4 * (y * PH_CITY_FACE + x);
                unsigned char *o = to + 4 * ((size_t)y * t.w + x);
                for (k = 0; k < 3; k++) {
                    const int g = top[k] + (foot[k] - top[k]) * y / PH_CITY_FACE;
                    o[k] = (unsigned char)ImMin(255, q[k] + g * (255 - q[3]) / 255);
                }
                o[3] = 255;
            }
    }
    if (t.td->Status != ImTextureStatus_WantCreate) {
        ImTextureRect r = { 0, 0, (unsigned short)t.w, (unsigned short)t.h };
        t.td->Updates.resize(0);
        t.td->Updates.push_back(r);
        t.td->UpdateRect = r;
        t.td->SetStatus(ImTextureStatus_WantUpdates);
    }
    t.of = of;
    t.key = key;
    return true;
}

static void map_drop(MapTex &t)
{
    if (!t.td) return;
    t.of = nullptr;
    if (t.td->TexID != ImTextureID_Invalid) {
        if (t.td->Status != ImTextureStatus_WantDestroy && ++t.idle >= 4) {
            t.td->WantDestroyNextFrame = true;
            t.td->UnusedFrames = 1;
            t.td->SetStatus(ImTextureStatus_WantDestroy);
        }
        return;
    }
    t.idle = 0;
    ImGui::UnregisterUserTexture(t.td);
    IM_DELETE(t.td);
    t.td = nullptr;
}
static void map_drop(void) { map_drop(g_map[0]); map_drop(g_map[1]); }
static void map_show(ImDrawList *dl, const MapTex &t, const HkRect &at, const int pic[4], ImVec2 a, ImVec2 z)
{
    dl->AddImage(t.td->GetTexRef(), ImVec2(at.x0 + float(pic[0]), at.y0 + float(pic[1])), ImVec2(at.x1 + float(pic[0]), at.y1 + float(pic[1])), a, z);
}

static bool spot_of(int ok, float x, float y, const MapTex &t, HkSpot *o)
{
    if (!ok) return false;
    o->x = x / t.w;
    o->y = y / t.h;
    return o->x > -8 && o->x < 9 && o->y > -8 && o->y < 9;
}
static bool map_spot(const PhMap *m, const float at[3], HkSpot *o)
{
    float x = 0, y = 0;
    const int ok = ph_map_at(m, PH_MAP_PAUSE, at, &x, &y);
    return spot_of(ok, x, y, g_map[0], o);
}
/* In capitals, on one line. */
static void place_name(char *to, size_t cap, const char *nm)
{
    size_t j;
    for (j = 0; nm && nm[j] && j < cap - 1; j++) to[j] = nm[j] == '|' ? ' ' : nm[j] >= 'a' && nm[j] <= 'z' ? (char)(nm[j] - 32) : nm[j];
    to[j] = 0;
}

/* What is on the map, as places on its picture. */
static void pause_marks(HkPause *p, const PhMap *m)
{
    static PhMarks k;
    int i;
    if (!phone_map_marks_get || !phone_map_marks_get(&k)) return;
    if (k.here && map_spot(m, k.you, &p->you)) {
        const float ahead[3] = { k.you[0] + 400 * sinf(k.yaw), k.you[1], k.you[2] + 400 * cosf(k.yaw) };
        HkSpot a;
        p->face.x = 0; p->face.y = -1;
        if (map_spot(m, ahead, &a)) {
            const float dx = (a.x - p->you.x) * PH_MAP_PAUSE_W, dy = (a.y - p->you.y) * PH_MAP_PAUSE_H, n = sqrtf(dx * dx + dy * dy);
            if (n > 1e-3f) { p->face.x = dx / n; p->face.y = dy / n; }
        }
        p->here = 1;
    }
    for (i = 0; i < k.spots; i++) if (map_spot(m, k.spot[i], &p->spot[p->spots])) p->spots++;
    for (i = 0; i < k.souls; i++) if (map_spot(m, k.soul[i], &p->soul[p->souls])) p->souls++;
    for (i = 0; i < k.names; i++) {
        const char *nm = ph_map_name(k.name[i]);
        if (!nm || !map_spot(m, k.name_at[i], &p->at[p->names])) continue;
        place_name(p->name[p->names++], sizeof p->name[0], nm);
    }
}

/* The city's places on its picture, by whether you have been. */
static void city_names(HkPause *p, const PhCity *c, unsigned open, int here)
{
    int i;
    for (i = 0; i < PH_CITY_PLACES && p->names < HK_PAUSE_NAMES; i++) {
        const char *nm = ph_map_name(i);
        if (!(c->have >> i & 1) || !nm) continue;
        p->seen[p->names] = i == here ? 2 : open >> i & 1;
        if (!p->seen[p->names]) nm = "? ? ?";
        place_name(p->name[p->names], sizeof p->name[0], nm);
        p->at[p->names].x = c->at[i][0];
        p->at[p->names++].y = c->at[i][1];
    }
}

/* A mission's briefing as the port has it; the course and what is on it come
 * with the area's picture. */
static bool brief_take(HkBrief *k, const PhMap **m)
{
    static float way[HK_BRIEF_WAY][3], at[HK_BRIEF_MARKS][3];
    static unsigned char what[HK_BRIEF_MARKS];
    const MapTex &t = g_map[1];
    int ways = 0, things = 0, i;
    float x = 0, y = 0;
    memset(k, 0, sizeof *k);
    if (!xbox_hud_read_brief || !xbox_hud_read_brief(&k->kind, &k->press, k->line, sizeof k->line, &ways, way, &things, what, at)) return false;
    *m = phone_map_get ? phone_map_get() : nullptr;
    for (i = 0; *m && i < ways; i++) {
        const int ok = ph_map_on(*m, PH_MAP_WALL, way[i], &x, &y);
        if (spot_of(ok, x, y, t, &k->way[k->ways])) k->ways++;
    }
    for (i = 0; *m && i < things; i++) {
        const int ok = ph_map_at(*m, PH_MAP_WALL, at[i], &x, &y), name = what[i] - HK_MARKS;
        HkSpot o;
        if (!spot_of(ok, x, y, t, &o)) continue;
        if (name < 0) { k->mark[k->marks] = what[i]; k->at[k->marks++] = o; }
        else if (k->names < HK_BRIEF_NAMES && ph_map_name(name)) {
            place_name(k->name[k->names], sizeof k->name[0], ph_map_name(name));
            k->name_at[k->names++] = o;
        }
    }
    return true;
}

/* The page that is up, if one is: 1 when it was drawn. */
enum { PAGE_NONE, PAGE_LOADING, PAGE_PAUSED, PAGE_NOTES, PAGE_RACK, PAGE_BRIEFING, PAGE_GARAGE };
static int page_draw(int fb_w, int fb_h, float dt)
{
    static HkVert verts[HK_PAGE_VERTS];
    static HkPause p;
    static HkBook bk;
    static HkRack rk;
    static HkBrief bf;
    static HkGarage ga;
    static float clock, age, pick_age, map_age;
    static int was_pick, was, was_area;
    HkBuf b = kit_buf(verts, HK_PAGE_VERTS);
    ImDrawList *dl = ImGui::GetBackgroundDrawList();
    const PhMap *m = nullptr;
    const PhCity *c = nullptr;
    signed char face[HK_RACK_SLOTS];
    int pic[4], page = PAGE_NONE, more[4] = { -1, 0, 0, -1 }, area = -1, pick = 0;
    unsigned open = 0;
    bool have = false;
    clock += dt;
    if (clock > 3600) clock = 0;
    if (hud_test()) {
        const float t = fmodf((float)ImGui::GetTime(), 8.0f);
        page = hk_test_page(&p, hud_test(), t);
        if (page == PAGE_NOTES) hk_test_book(&bk, t);
        if (page == PAGE_RACK) hk_test_rack(&rk, t);
        if (page == PAGE_BRIEFING) hk_test_brief(&bf, t);
        if (page == PAGE_GARAGE) hk_test_garage(&ga, int(t) % HK_GARAGE_PAGES, t - float(int(t)));
    } else if (xbox_hud_read_loading && xbox_hud_read_loading()) page = PAGE_LOADING;
    else if (brief_take(&bf, &m)) page = PAGE_BRIEFING;
    else if (xbox_hud_read_book && xbox_hud_read_book(bk.text, bk.done, &bk.n, &area)) {
        page = PAGE_NOTES;
        pick = area;
    } else if (xbox_hud_read_garage && xbox_hud_read_garage(&ga.page, ga.at, ga.vol, ga.text, ga.on, ga.done, ga.line, ga.more, ga.best)) {
        page = PAGE_GARAGE;
        area = ga.page;
        pick = ga.at[1];
    } else if (xbox_hud_read_skaters && xbox_hud_read_skaters(rk.name, rk.on, face, &rk.pick)) {
        page = PAGE_RACK;
        pick = rk.pick;
    } else if (xbox_hud_read_pause) {
        memset(&p, 0, sizeof p);
        if ((p.n = xbox_hud_read_pause(p.row, p.on, &p.pick, p.line, sizeof p.line, &p.tags_done, &p.tags_total, more, &open)) != 0) {
            p.souls_all = more[0]; p.city = more[1]; p.both = more[2];
            if (p.city ? phone_city_get && (c = phone_city_get()) != nullptr : phone_map_get && (m = phone_map_get()) != nullptr) page = PAGE_PAUSED;
            pick = p.pick;
        }
    }
    if (page != PAGE_PAUSED && page != PAGE_RACK) map_drop(g_map[0]);
    if (page != PAGE_BRIEFING) map_drop(g_map[1]);
    g_page_up = page != PAGE_NONE;
    if (!page) { was = 0; return 0; }
    dk_ui_pic_rect(pic);
    if (pic[2] <= 0 || pic[3] <= 0) { pic[0] = pic[1] = 0; pic[2] = fb_w; pic[3] = fb_h; }
    const float w = float(pic[2]), h = float(pic[3]);
    if (page == PAGE_GARAGE && was == page && was_area != area) was = PAGE_NONE;       /* another of its pages: it comes as one */
    was_area = area;
    if (!hud_test()) {
        age = was == page ? age + dt : 0;
        pick_age = was != page ? 9.0f : pick != was_pick ? 0 : pick_age + dt;
        was_pick = pick;
    }
    if (page == PAGE_LOADING) {
        hk_draw_loading(&b, clock, w, h);
        kit_put(dl, &b, pic);
    } else if (page == PAGE_NOTES) {
        if (!hud_test()) {
            bk.age = was == page && pick_age < age ? pick_age : age;
            place_name(bk.area, sizeof bk.area, ph_map_name(area));
        }
        hk_draw_book(&b, &bk, w, h);
        kit_put(dl, &b, pic);
    } else if (page == PAGE_GARAGE) {
        if (!hud_test()) {
            ga.clock = clock;
            ga.age = age;
            ga.pick_age = pick_age;
        }
        hk_draw_garage(&b, &ga, w, h);
        kit_put(dl, &b, pic);
        kit_again(&b);
        hk_draw_garage_list(&b, &ga, w, h);
        kit_put(dl, &b, pic);
    } else if (page == PAGE_RACK) {
        HkRect at;
        if (!hud_test()) {
            rk.clock = clock;
            rk.pick_age = pick_age;
            const int who = face[rk.pick];
            have = phone_city_get && who >= 0 && map_take(MAP_FACE, phone_city_get(), 0x80000000u | unsigned(who));
            rk.face = have;
        } else map_drop(g_map[0]);
        hk_draw_skaters(&b, &rk, w, h, &at);
        kit_put(dl, &b, pic);
        if (have)
            map_show(dl, g_map[0], at, pic, ImVec2(0.5f / PH_MAP_PAUSE_W, 0.5f / PH_MAP_PAUSE_H),
                     ImVec2((PH_CITY_FACE - 0.5f) / PH_MAP_PAUSE_W, (PH_CITY_FACE - 0.5f) / PH_MAP_PAUSE_H));
        kit_again(&b);
        hk_draw_skater_name(&b, &rk, w, h);
        kit_put(dl, &b, pic);
    } else if (page == PAGE_BRIEFING) {
        HkRect at;
        if (!hud_test()) {
            have = m && map_take(MAP_WALL, m, 0);
            map_age = !have ? -1 : was != page || map_age < 0 ? 0 : map_age + dt;
            bf.clock = clock;
            bf.age = age;
            bf.map_age = map_age;
            if (xbox_hud_area) xbox_hud_area(bf.area, sizeof bf.area);
            snprintf(bf.key, sizeof bf.key, "%s", dk_menu_bind_name(dk_menu_bind_src(0 /* PAD_ACT_JUMP */, 0)));
            if (char *more = strstr(bf.key, " /")) *more = 0;
        }
        hk_draw_brief(&b, w, h, &at);
        kit_put(dl, &b, pic);
        if (have) {
            const float in = map_age < 0.35f ? map_age / 0.35f : 1;
            dl->AddImage(g_map[1].td->GetTexRef(), ImVec2(at.x0 + float(pic[0]), at.y0 + float(pic[1])),
                         ImVec2(at.x1 + float(pic[0]), at.y1 + float(pic[1])), ImVec2(0, 0), ImVec2(1, 1), IM_COL32(255, 255, 255, int(255 * in)));
        }
        kit_again(&b);
        hk_draw_brief_course(&b, &bf, w, h, &at);
        kit_put(dl, &b, pic);
        kit_again(&b);
        hk_draw_brief_words(&b, &bf, w, h);
        kit_put(dl, &b, pic);
    } else {
        HkRect at;
        if (!hud_test()) {
            p.age = age;
            p.pick_age = pick_age;
            if (p.city) {
                city_names(&p, c, open, more[3]);
                snprintf(p.area, sizeof p.area, "%s", "TOKYO-TO");
                have = map_take(MAP_CITY, c, (open & 0x7FFFFF) | unsigned(more[3] + 1) << 23);
            } else {
                pause_marks(&p, m);
                if (xbox_hud_area) xbox_hud_area(p.area, sizeof p.area);
                have = map_take(MAP_AREA, m, 0);
            }
            if (!p.line[0] && xbox_phone_goal && xbox_phone_goal(p.line, sizeof p.line))
                for (int i = 0; p.line[i]; i++) if (p.line[i] >= 'a' && p.line[i] <= 'z') p.line[i] = (char)(p.line[i] - 32);
        }
        hk_draw_pause(&b, &p, w, h, &at);
        kit_put(dl, &b, pic);
        if (have)
            map_show(dl, g_map[0], at, pic, ImVec2(0, 0), ImVec2(1, 1));
        kit_again(&b);
        hk_draw_pause_map(&b, &p, w, h, &at);
        kit_put(dl, &b, pic);
    }
    was = page;
    /* told only of a whole one, or the port gives the game's own back: so for a
     * briefing whose course there was no memory for */
    if (!hud_test() && xbox_hud_box_drawn && !b.dropped && !(page == PAGE_BRIEFING && m && !m->pic[PH_MAP_WALL].px)) xbox_hud_box_drawn(page + 1);
    return 1;
}

/* The mission's line across the middle on masking tape as it comes, once
 * for each time one is given: off since the owner asked for ReJet's way with
 * it (Dec 31, 2026), where the line in the corner is all there is.
 * RECOMP_DK_HUD_BANNER=1 brings it back. */
static int hud_centre_banner(void)
{
    static int on = -1;
    if (on < 0) {
        const char *e = getenv("RECOMP_DK_HUD_BANNER");
        on = e && *e == '1';
    }
    return on;
}

static bool split_read(HudSplit *sp) { return xbox_hud_read_split && xbox_hud_read_split(sp) != 0; }
static int hud_pending(void)
{
    if (g_page_up || g_map[0].td || g_map[1].td) return 1;
    if (xbox_hud_read_loading && xbox_hud_read_loading()) return 1;
    if (xbox_hud_brief_up && xbox_hud_brief_up()) return 1;
    if (xbox_hud_garage_up && xbox_hud_garage_up()) return 1;
    if (xbox_hud_read_pause) {
        unsigned char id[HK_PAUSE_ROWS], on[HK_PAUSE_ROWS];
        char line[256], text[HK_BOOK_LINES][HK_BOOK_TEXT];
        const char *name[HK_RACK_SLOTS];
        unsigned char can[HK_RACK_SLOTS];
        signed char face[HK_RACK_SLOTS];
        int pick, d, t, more[4];
        unsigned open;
        if (xbox_hud_read_pause(id, on, &pick, line, sizeof line, &d, &t, more, &open)) return 1;
        if (xbox_hud_read_book && xbox_hud_read_book(text, can, &d, &t)) return 1;
        if (xbox_hud_read_skaters && xbox_hud_read_skaters(name, can, face, &pick)) return 1;
    }
    int show[3] = { 0, 0, 0 }, cans, cap, boosting;
    float hp, speed;
    if (!xbox_hud_style || !xbox_hud_read || !xbox_hud_style())
        return 0;
    xbox_hud_read(show, &hp, &cans, &cap, &speed, &boosting);
    if (show[0] || show[1] || show[2] || hud_test())
        return 1;
    {
        /* somebody can be talking with the rest hidden; and one that is done
         * has its way out to go, and its picture to let go of */
        static HkTalk k;
        const char *nm[HK_SIDES];
        int mid, cnt[HK_SIDES], cl[HK_SIDES];
        if (box_pending() || g_scores_up || (xbox_hud_read_scores && xbox_hud_read_scores(&mid, nm, cnt, cl))) return 1;
        if (g_talk_up || g_face_td || talk_read(0, &k) || talk_read(1, &k) || talk_read(2, &k)) return 1;
    }
    if (xbox_hud_read_say) {
        /* a race's countdown and its end can come with the rest hidden */
        int c, word;
        float br[4], gr[4], in;
        xbox_hud_read_say(&c, br, gr, &word, &in);
        if (c || word) return 1;
    }
    if (xbox_hud_read_soul) {
        /* The soul piece stays up through the pickup's camera spin,
         * while the rest of the HUD can be hidden. */
        int sh, no;
        float out;
        xbox_hud_read_soul(&sh, &no, &out);
        if (sh) return 1;
    }
    if (xbox_hud_read_race) {
        /* a race's timer, place and lap can be live with the rest hidden */
        int st, sr, pl, lp, lps;
        float t;
        xbox_hud_read_race(&st, &t, &sr, &pl, &lp, &lps);
        if (st || sr) return 1;
    }
    {
        int d, t;
        float in;
        unsigned sc;
        if ((xbox_hud_read_count && xbox_hud_read_count(&d, &t, &in)) || (xbox_hud_read_jet && xbox_hud_read_jet(&sc))) return 1;
    }
    if (xbox_hud_read_score) {
        /* A combo, or a finished combo's count, can be the only piece
         * live: it still needs frames. */
        int sh_score, sh_combo, fin, sh_tricks;
        uint32_t score, base, mult, accum, total, tricks;
        float fade;
        xbox_hud_read_score(&sh_score, &score, &sh_combo, &base, &mult,
                            &accum, &total, &fade, &fin, &sh_tricks, &tricks);
        if (sh_score || sh_combo || sh_tricks)
            return 1;
    }
    if (xbox_hud_read_name) {
        /* The trick's name can outlive the strip it rides under. */
        int sh;
        char nm[64];
        float f, sl;
        xbox_hud_read_name(&sh, nm, sizeof nm, &f, &sl);
        if (sh) return 1;
    }
    {
        HudSplit sp;
        if (split_read(&sp)) return 1;
    }
    return 0;
}

/* Split screen's shared cassette: what the port read, with the names and what
 * a hit has just taken off each, which drains as on the Deck. */
static bool split_draw(float w, float h, const int pic[4], float dt)
{
    static HkVert verts[HK_SPLIT_VERTS];
    static float trail[HK_SPLIT_SIDES] = { 1, 1, 1, 1 }, hold[HK_SPLIT_SIDES];
    HkBuf b = kit_buf(verts, HK_SPLIT_VERTS);
    HudSplit sp;
    HkSplit k;
    int i;
    if (hud_test() == HK_TESTS) hk_test_split(&k, fmodf(float(ImGui::GetTime()), 10.0f));
    else {
        if (hud_test() || !split_read(&sp)) return false;
        memset(&k, 0, sizeof k);
        k.n = sp.n; k.stacked = sp.stacked;
        for (i = 0; i < k.n; i++) {
            const HudSplitSide &f = sp.side[i];
            HkSplitSide &t = k.side[i];
            t.boost = f.boost; t.cans = f.cans; t.score = f.score; t.item = f.item; t.place = f.place; t.lap = f.lap;
            if (xbox_hud_split_name) xbox_hud_split_name(f.who, t.name, sizeof t.name);
            t.health = f.health;
            if (f.health >= trail[i]) { trail[i] = f.health; hold[i] = 0.35f; }
            else if ((hold[i] -= dt) < 0) trail[i] = ImMax(f.health, trail[i] - dt / 0.6f);
            t.health_trail = trail[i];
            t.can = f.can; t.points = f.points;
            t.pickup = f.pickup; t.pickup_fade = f.pickup_fade;
            t.nth = f.nth; t.lap_now = f.lap_now; t.laps = f.laps;
        }
        k.line = sp.line; k.ball = sp.ball;
        for (i = 0; i < HK_SPLIT_SIDES; i++) { k.kind[i] = sp.kind[i]; k.at[i] = sp.at[i]; }
    }
    hk_draw_split(&b, &k, w, h);
    kit_put(ImGui::GetBackgroundDrawList(), &b, pic);
    return true;
}

static void hud_style_draw(int fb_w, int fb_h, float dt)
{
    static HkVert verts[HK_MAX_VERTS];
    /* A hit leaves the lost health white for a moment, then it drains:
     * the trail holds for 0.35 s and falls at a full bar per 0.6 s. */
    static float trail = 1.0f, hold;
    HkBuf b = kit_buf(verts, HK_MAX_VERTS);
    HkState s;
    int show[3] = { 0, 0, 0 }, style, i;
    if (!xbox_hud_style || !xbox_hud_read || !(style = xbox_hud_style()) || dk_menu_phone_hud_off())
        { g_talk_up = g_scores_up = g_page_up = false; map_drop(); return; }
    memset(&s, 0, sizeof s);
    xbox_hud_read(show, &s.health, &s.cans, &s.cans_cap, &s.speed, &s.boosting);
    if (s.health >= trail) {
        trail = s.health;
        hold = 0.35f;
    } else if ((hold -= dt) < 0) {
        trail -= dt / 0.6f;
        if (trail < s.health) trail = s.health;
    }
    s.show_health = show[0]; s.health_trail = trail;
    s.show_cans = show[1];
    s.trick_cans = xbox_hud_trick_cans ? xbox_hud_trick_cans() : 0;
    s.boost_hold = nv_window_pref_boost_hold ? nv_window_pref_boost_hold() : 0;
    s.show_speed = show[2];
    if (xbox_hud_read_score) {
        int fin;
        xbox_hud_read_score(&s.show_score, &s.score, &s.show_combo,
                            &s.combo_base, &s.combo_mult, &s.combo_accum,
                            &s.combo_total, &s.combo_fade, &fin,
                            &s.show_tricks, &s.tricks);
        s.combo_finished = fin;
        if (xbox_hud_combo_hold) s.combo_hold = xbox_hud_combo_hold();
    }
    if (style == 3 && xbox_hud_read_jet && xbox_hud_read_jet(&s.score)) {
        /* it stays where a combo's total would go, and the combo under it */
        s.show_score = 1;
        if (s.combo_finished) s.show_combo = s.combo_finished = 0;
    }
    if (xbox_hud_read_name)
        xbox_hud_read_name(&s.show_name, s.name, sizeof s.name,
                           &s.name_fade, &s.name_slide);
    if (xbox_hud_read_soul)
        xbox_hud_read_soul(&s.show_soul, &s.soul_no, &s.soul_out);
    if (xbox_hud_read_soul_live)
        xbox_hud_read_soul_live(&s.show_soul_live, &s.soul_live_red, &s.soul_live_alpha, &s.soul_live_scale);
    if (xbox_hud_read_item)
        xbox_hud_read_item(&s.item_known, &s.item);   /* BOOST! from the item stat */
    if (xbox_hud_read_tags)
        xbox_hud_read_tags(&s.show_tags, &s.tags_done, &s.tags_total, &s.tags_left, &s.tags_pulse);   /* under the deck */
    if (style == 3 && xbox_hud_read_count)
        s.show_sprayed = xbox_hud_read_count(&s.sprayed, &s.sprayed_total, &s.sprayed_in);
    if (style == 3 && xbox_hud_area && dk_menu_hud_location())
        s.show_area = xbox_hud_area(s.area, sizeof s.area);           /* bottom left */
    if (style == 3 && xbox_phone_goal && dk_menu_hud_mission()
        && xbox_phone_goal(s.mission, sizeof s.mission)) {
        for (i = 0; s.mission[i]; i++)
            if (s.mission[i] >= 'a' && s.mission[i] <= 'z') s.mission[i] = (char)(s.mission[i] - 32);
        s.show_mission = 1;
        if (xbox_phone_goal_serial) s.mission_serial = xbox_phone_goal_serial();
        s.mission_centre = hud_centre_banner();
        if (xbox_phone_goal_typed) s.mission_typed = xbox_phone_goal_typed();
    }
    {
        /* A talk box takes that corner while it is up, and for a moment
         * after, so the strips don't start back between one line and the
         * next. They slide out of its way and back (hk_deck_step). */
        static float call_ago = 9.0f;
        if (xbox_hud_call && xbox_hud_call()) call_ago = 0;
        else if (call_ago < 9.0f) call_ago += dt;
        s.corner_busy = call_ago < 0.25f;
    }
    if (xbox_save_protect_notice)
        s.show_notice = xbox_save_protect_notice(s.notice, sizeof s.notice);   /* item 17: the protected-save notice, any style */
    if (xbox_hud_read_race)
        xbox_hud_read_race(&s.show_timer, &s.timer_s, &s.show_race, &s.race_pos, &s.lap, &s.laps);
    if (xbox_hud_read_say)
        xbox_hud_read_say(&s.show_count, s.count_bright, s.count_grow, &s.word, &s.word_in);
    if (xbox_hud_read_pickup)
        xbox_hud_read_pickup(&s.show_pickup, &s.pickup, &s.pickup_spin, &s.pickup_fade);
    if (style == 3) {
        talk_read(0, &s.call);
        talk_read(1, &s.bubble);
        talk_read(2, &s.news);
        if (xbox_hud_read_scores) {
            const char *nm[HK_SIDES];
            int cnt[HK_SIDES], cl[HK_SIDES];
            s.scores.n = xbox_hud_read_scores(&s.scores.middle, nm, cnt, cl);
            for (i = 0; i < s.scores.n; i++) {
                snprintf(s.scores.side[i].name, sizeof s.scores.side[i].name, "%s", nm[i]);
                s.scores.side[i].count = cnt[i];
                s.scores.side[i].colour = cl[i];
            }
        }
        if (xbox_hud_read_box) {
            int none;
            s.ask = xbox_hud_read_box(0, &s.ask_pick, &none, &none);
            s.msg = xbox_hud_read_box(1, &none, &s.msg_port, &s.msg_button);
        }
        /* the button that jumps is the one the game waits for, by the name this pad has for it */
        snprintf(s.press, sizeof s.press, "%s", dk_menu_bind_name(dk_menu_bind_src(0 /* PAD_ACT_JUMP */, 0)));
        if (char *more = strstr(s.press, " /")) *more = 0;
    }
    s.group = ',';
    if (style == 3 && hud_test()) {
        static double began;
        const double now = ImGui::GetTime();
        if (began <= 0) began = now;
        hk_test_state(&s, hud_test(), float(now - began));
    }
    if (style == 3 && xbox_hud_rider)
        xbox_hud_rider(s.rider, sizeof s.rider);     /* the skater being played, "" (SIDE B) until options name it */
    if (style == 3 && dk_menu_tape_track()) {
        /* The last song the kernel named stays on the tape until the
         * next one: the kernel names a song when it starts, not while
         * it plays, so there is no "stopped" to clear it on. */
        char artist[96], title[192];
        if (dk_menu_nowplaying_poll(artist, sizeof artist, title, sizeof title)) {
            /* title first: the label is narrow, and the song is what
             * the player looks for; the artist runs past after it */
            if (artist[0]) snprintf(s.tape, sizeof s.tape, "%s - %s", title, artist);
            else snprintf(s.tape, sizeof s.tape, "%s", title);
        }
    }
    if (style == 3) {
        /* the Deck's motion (reels, heal spray, hit jolt, lamp flash,
         * BOOST! pop, low health pulse) carries over between frames */
        static HkDeckAnim deck_anim;
        hk_deck_step(&deck_anim, &s, dt);
        s.anim = &deck_anim;
        if (s.call.show && !hud_test()) face_take();
        else if (deck_anim.call_up <= 0) face_drop();
        s.call_picture = g_face_td && g_face_have;
        g_scores_up = deck_anim.scores_up > 0;
        g_talk_up = deck_anim.call_up > 0 || deck_anim.bubble_up > 0 || deck_anim.notice_out < 1;
        /* the speed colour ramp and, on a boost, the hot tip, the paint
         * flecks and the deck's glow */
        s.deck_fx = HK_FX_RAMP | HK_FX_HOTTIP | HK_FX_STREAKS | HK_FX_GLOW;
    }
    int pic[4];
    dk_ui_pic_rect(pic);
    if (pic[2] <= 0 || pic[3] <= 0) { pic[0] = pic[1] = 0; pic[2] = fb_w; pic[3] = fb_h; }
    if (style == 3) {                           /* the flip phone's place: the Deck keeps off it */
        static float aside[2];                  /* parts of the picture's width */
        const float w = float(pic[2]), k = ImMin(1.0f, dt * 14.0f);
        float to[2];
        if (dk_phone_span(&s.phone_x0, &s.phone_x1)) { s.phone_x0 -= float(pic[0]); s.phone_x1 -= float(pic[0]); }
        hk_deck_aside(&s, w, float(pic[3]), &to[0], &to[1]);
        for (i = 0; i < 2; i++) {
            aside[i] += (to[i] / w - aside[i]) * k;
            if (fabsf(to[i] / w - aside[i]) * w < 0.5f) aside[i] = to[i] / w;
        }
        s.tags_aside = aside[0] * w;
        s.speed_aside = aside[1] * w;
    }
    const int page = style == 3 && page_draw(fb_w, fb_h, dt);      /* a full screen: nothing of the HUD's under it */
    if (style == 3 && !page && split_draw(float(pic[2]), float(pic[3]), pic, dt))
        s.show_area = s.show_mission = 0;       /* those strips would be in one player's part alone */
    if (!page) hk_draw_deck(&b, &s, float(pic[2]), float(pic[3]));  /* DECK or CLASSIC only */
    static int soul_drawn;                /* the other half of the catch's [SOUL] line */
    if (s.show_soul && s.soul_no != soul_drawn)
        fprintf(stderr, "[SOUL] No. %d on screen: Encore's popup\n", s.soul_no);
    soul_drawn = s.show_soul ? s.soul_no : 0;
    if (style == 3 && g_talk_up && !page) {     /* whoever is talking, over everything else */
        static HkVert tverts[HK_TALK_VERTS];
        HkBuf tb = kit_buf(tverts, HK_TALK_VERTS);
        HkFace face;
        hk_draw_talk(&tb, &s, float(pic[2]), float(pic[3]), &face);
        ImDrawList *tdl = ImGui::GetForegroundDrawList();
        kit_put(tdl, &tb, pic);
        if (face.s > 0 && s.call_picture) {
            tdl->PushClipRect(ImVec2(float(pic[0]), float(pic[1])), ImVec2(float(pic[0] + pic[2]), float(pic[1] + pic[3])), true);
            tdl->AddImage(g_face_td->GetTexRef(), ImVec2(face.x + float(pic[0]), face.y + float(pic[1])),
                          ImVec2(face.x + face.s + float(pic[0]), face.y + face.s + float(pic[1])));
            tdl->PopClipRect();
        }
    }
    kit_put(ImGui::GetBackgroundDrawList(), &b, pic);
    if (style == 3 && (g_scores_up || s.ask || s.msg)) {
        static HkVert bverts[HK_TALK_VERTS];
        HkBuf bb = kit_buf(bverts, HK_TALK_VERTS);
        if (g_scores_up && !page) {
            hk_draw_scores(&bb, &s, float(pic[2]), float(pic[3]));
            kit_put(ImGui::GetBackgroundDrawList(), &bb, pic);
        }
        if (s.ask || s.msg) {                   /* the game waits on these: over everything */
            int asked, said;
            kit_again(&bb);
            bb.dropped = 0;
            hk_draw_box(&bb, &s, float(pic[2]), float(pic[3]), &asked, &said);
            kit_put(ImGui::GetForegroundDrawList(), &bb, pic);
            if (!hud_test() && xbox_hud_box_drawn) {    /* told, or the port gives the game's own back */
                if (asked) xbox_hud_box_drawn(0);
                if (said) xbox_hud_box_drawn(1);
            }
        }
    }
}

/* ---- The cutscene skip's prompt ---------------------------------------------
 * Hold + during a cutscene to skip it (port/recomp_manual.c, which says
 * when and how full the hold is): the kit's plate at the bottom right of
 * the game's picture, on the foreground list, over anything else drawn.
 * Drawn whatever the HUD style, since it is not part of the HUD. A
 * cutscene seen before gets the tap's wording and no bar: the game's own
 * skip already ends it on a press. */
static int skip_pending(void)
{
    float fill = 0.0f;
    int seen = 0;
    return xbox_cutscene_prompt && xbox_cutscene_prompt(&fill, &seen) > 0.0f;
}

static void skip_prompt_draw(int fb_w, int fb_h)
{
    static HkVert verts[6144];
    HkBuf b = kit_buf(verts, (int)(sizeof verts / sizeof verts[0]));
    float fill = 0.0f, alpha;
    int seen = 0, pic[4];
    if (!xbox_cutscene_prompt || !((alpha = xbox_cutscene_prompt(&fill, &seen)) > 0.0f))
        return;
    dk_ui_pic_rect(pic);
    if (pic[2] <= 0 || pic[3] <= 0) { pic[0] = pic[1] = 0; pic[2] = fb_w; pic[3] = fb_h; }
    hk_draw_skip(&b, "+", seen ? "PRESS TO SKIP" : "HOLD TO SKIP", fill, !seen, alpha,
                 float(pic[2]), float(pic[3]));
    if (!b.n)
        return;
    kit_put(ImGui::GetForegroundDrawList(), &b, pic);
}

void dk_imgui_menu_frame(uint32_t buttons, int fb_w, int fb_h)
{
    if (xbox_hud_box_beat) xbox_hud_box_beat(0);        /* the HUD isn't drawn under the menu */
    if (g_broken) return;
    if (!g_init) {
        g_init = true;
        if (!init()) return;
    }
    ImGuiIO &io = ImGui::GetIO();
    io.DisplaySize = ImVec2(float(fb_w), float(fb_h));
    {
        struct timespec ts;
        clock_gettime(CLOCK_MONOTONIC, &ts);
        double now = double(ts.tv_sec) + double(ts.tv_nsec) / 1e9;
        /* Frames only run while the menu is open, so a long gap
         * between calls means the menu was shut and reopened:
         * build_menu re-arms the focus restore for it. */
        /* A fresh open re-arms the focus restore. Counted by the core,
         * not guessed from a gap between frames: on a phone a frame
         * that ran long (a shader compile, the custom-track scan)
         * read as a reopen and shut a choice list the moment it
         * opened. */
        static unsigned seen_serial;
        const unsigned serial = dk_menu_open_serial();
        if (serial != seen_serial) { seen_serial = serial; g_reopen = true; }
        io.DeltaTime = g_last_t > 0.0 ? float(now - g_last_t) : 1.0f / 60.0f;
        if (io.DeltaTime <= 0.0f) io.DeltaTime = 1.0f / 60.0f;
        g_last_t = now;
    }
    /* The slider keys' hold time (renderer frames, not input polls;
     * at the game's frame rate they are the same count). */
    g_hold_l = buttons & DK_MENU_LEFT ? g_hold_l + io.DeltaTime : 0.0f;
    g_hold_r = buttons & DK_MENU_RIGHT ? g_hold_r + io.DeltaTime : 0.0f;
    feed_input(io, buttons);
    feed_pointer(io);
    feed_mouse(io);
    if (g_back_pending) {
        g_back_pending = false;
        if (dk_menu_modal_action() == DK_ACT_BIND) {
            nv2a_dk_menu_capture_cancel();   /* B is an answer there, not a cancel */
        } else if (g_choice_row >= 0 || dk_menu_modal_action() != DK_ACT_NONE) {
            /* The pad's B, fed as ImGui's own cancel: the choice list
             * shuts through its nav-cancel path (focus back on its
             * row, nothing committed) and the dialog through its
             * FaceRight check (the core's cancel). The queue trickles
             * the press and the release over two frames. */
            io.AddKeyEvent(ImGuiKey_GamepadFaceRight, true);
            io.AddKeyEvent(ImGuiKey_GamepadFaceRight, false);
        } else if (ach_card_up(dk_menu_page())) {
            /* The card is up: B steps back to the page's switch row,
             * not out of the menu. */
            s_ach_dismissed = true;
        } else {
            xbox_MenuSetOpen(0);
        }
    }
    ImGui::NewFrame();
    build_menu(fb_w, fb_h);
    ImGui::Render();
    dk_imgui_render(ImGui::GetDrawData(), fb_w, fb_h);
}

/* The phone's Back while the menu is open (encore_menu_gl.cpp, on
 * the thread that draws the menu): taken at the next menu frame. */
void dk_imgui_menu_back(void)
{
    g_back_pending = true;
}

void dk_imgui_overlay_frame(int fb_w, int fb_h)
{
    /* At every present, whether it can draw what the game waits on: when it
     * can't, the game's own box is back at the game's next draw of it. */
    if (xbox_hud_box_beat)
        xbox_hud_box_beat(!g_broken && g_init && !dk_menu_hud_hidden() && !dk_menu_phone_hud_off()
                          && !hud_test() && xbox_hud_style && xbox_hud_read && xbox_hud_style() == 3
                          && fb_w > 0 && fb_h > 0);
    if (g_broken || !g_init) return;
    /* Self-gate before any frame begins: a live HUD, corner text or
     * the cutscene skip's prompt is the only reason to run one. */
    /* The pause page's map, and a briefing's, is read while there is time, in play: and before the
     * phone looks, which asks for its own again whenever it does. */
    if ((dk_menu_page_pause() || dk_menu_page_brief()) && phone_map_get) phone_map_get();
    if (dk_menu_page_pause() && phone_city_get) phone_city_get();
    const int phone = dk_phone_tick();      /* the flip phone, once a present whatever else shows */
    {
        char abuf[96];
        int hud_hidden = dk_menu_hud_hidden();   /* item 39: White hides the HUD */
        if (!phone && (!hud_pending() || hud_hidden) && !skip_pending()
         && (!ach_banner_gate() || hud_hidden)
         && !(dk_ui_corner_text && dk_ui_corner_text(abuf, sizeof abuf))) return;
    }
    ImGuiIO &io = ImGui::GetIO();
    io.DisplaySize = ImVec2(float(fb_w), float(fb_h));
    {
        /* Its own delta clock: the menu frame's gap bookkeeping
         * (g_last_t, the reopen detector) stays exactly as it was,
         * and each present runs at most one of the two paths. */
        static double s_last_t;
        struct timespec ts;
        clock_gettime(CLOCK_MONOTONIC, &ts);
        double now = double(ts.tv_sec) + double(ts.tv_nsec) / 1e9;
        io.DeltaTime = s_last_t > 0.0 ? float(now - s_last_t) : 1.0f / 60.0f;
        if (io.DeltaTime <= 0.0f) io.DeltaTime = 1.0f / 60.0f;
        if (io.DeltaTime > 0.1f) io.DeltaTime = 0.1f;
        s_last_t = now;
    }
    fade_whole_ask(fb_w, fb_h);
    ImGui::NewFrame();
    if (phone) {
        int r[4];
        dk_ui_pic_rect(r);
        if (r[2] <= 0 || r[3] <= 0) { r[0] = r[1] = 0; r[2] = fb_w; r[3] = fb_h; }
        dk_phone_draw(ImGui::GetBackgroundDrawList(),   /* under the HUD */
                      DkPhonePlace{ float(r[0]), float(r[1]), float(r[2]), float(r[3]), dk_phone_controls() * float(fb_w) },
                      fb_w, fb_h);
    }
    if (!dk_menu_hud_hidden()) hud_style_draw(fb_w, fb_h, io.DeltaTime);
    skip_prompt_draw(fb_w, fb_h);
    if (!dk_menu_hud_hidden()) ach_banner_draw(fb_w, fb_h, io.DeltaTime);
    {
        char cbuf[96];
        if (dk_ui_corner_text && dk_ui_corner_text(cbuf, sizeof cbuf)) {
            /* The frame rate counter (ENCORE-LOOK: "kit lettering on a
             * small strip"): the HUD's black label strip -- leaning, no
             * keyline -- with the line lettered in capitals on it, in
             * place of the plain text this used to be. */
            int r[4] = { 0, 0, fb_w, fb_h };
            dk_ui_pic_rect(r);
            char ubuf[96];
            size_t un = strlen(cbuf);
            if (un >= sizeof ubuf) un = sizeof ubuf - 1;
            for (size_t k = 0; k < un; k++)
                ubuf[k] = (cbuf[k] >= 'a' && cbuf[k] <= 'z') ? char(cbuf[k] - 'a' + 'A') : cbuf[k];
            ubuf[un] = 0;
            ImDrawList *dl = ImGui::GetForegroundDrawList();
            float sz = ImGui::GetFontSize() * (fb_h > 900 ? 1.25f : 1.0f);
            ImVec2 ts = ImGui::GetFont()->CalcTextSizeA(sz, 1e9f, 0.0f, ubuf);
            float lean = sz * 0.30f, padx = sz * 0.55f, pady = sz * 0.20f;
            ImVec2 a(float(r[0]) + sz * 0.6f, float(r[1]) + sz * 0.4f);
            ImVec2 p1(a.x + lean, a.y), p2(a.x + lean + ts.x + padx * 2.0f, a.y);
            ImVec2 p3(a.x + ts.x + padx * 2.0f, a.y + ts.y + pady * 2.0f), p4(a.x, p3.y);
            /* On masking tape, lettered in ink (Dec 24, 2026, the
             * owner's option), in place of the leaning black strip. */
            (void)p1; (void)p2; (void)p3; (void)p4;
            const float uu = sz / 14.0f;
            hk_tape(dl, a.x, a.y, ts.x + padx * 2.0f, ts.y + pady * 2.0f, uu, 77);
            dl->AddText(ImGui::GetFont(), sz, ImVec2(a.x + padx, a.y + pady),
                        IM_COL32(12, 12, 18, 255), ubuf);
        }
    }
    ImGui::Render();
    dk_imgui_render(ImGui::GetDrawData(), fb_w, fb_h);
}

#else  /* !XBOXRECOMP_DK_MENU */

void dk_imgui_menu_frame(uint32_t, int, int) {}
void dk_imgui_menu_back(void) {}
void dk_imgui_menu_warm(void) {}
int dk_imgui_overlay_ready(void) { return 0; }
void dk_imgui_overlay_frame(int, int) {}

#endif
