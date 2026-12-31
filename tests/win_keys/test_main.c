/* The Windows keyboard through the real input layer: src/input/
 * xinput_device.c compiled as the Windows GL build compiles it
 * (_WIN32 + XBOXRECOMP_WIN_GL), over the pad_remap suite's fake SDL
 * pad and a fake keyboard (nv_window_keys), with the menu core's
 * capture and latch stubbed so what the latch hands them can be
 * read. The pad route and the layout preference are this file's, so
 * a case can remap. One run, every case.
 *
 * What it pins:
 *   plain:   with the default map, every key reads as it did before
 *            the route -- and the phone never sees the keyboard's
 *            d-pad, only the pad's own.
 *   remap:   a BUTTONS remap moves the keys with the pad seats they
 *            stand for, Start included.
 *   layout:  the Nintendo layout trades the keys' face seats too.
 *   capture: a key answers a BUTTONS prompt with its seat; while the
 *            prompt is up, neither source's keys reach the menu; and
 *            with no prompt up, the keyboard still drives the menu. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "SDL.h"
#include "xinput_xbox.h"
#include "pad_remap.h"
#include "nv2a_dk_menu.h"

#define CHECK(c) do { if (!(c)) { fprintf(stderr, "line %d: %s\n", __LINE__, #c); exit(1); } } while (0)

/* ---- the pad (the pad_remap suite's fake, plus the hint) ---- */
struct SDL_GameController { uint8_t b[SDL_CONTROLLER_BUTTON_MAX]; Sint16 a[SDL_CONTROLLER_AXIS_MAX]; };
static SDL_GameController g_pad;
static Uint32 g_ms = 1000;
int SDL_NumJoysticks(void) { return 1; }
const char *SDL_JoystickNameForIndex(int i) { (void)i; return "test pad"; }
Uint16 SDL_JoystickGetDeviceVendor(int i) { (void)i; return 0; }
Uint16 SDL_JoystickGetDeviceProduct(int i) { (void)i; return 0; }
int SDL_IsGameController(int i) { (void)i; return 1; }
SDL_JoystickID SDL_JoystickGetDeviceInstanceID(int i) { return i; }
SDL_JoystickID SDL_JoystickInstanceID(SDL_Joystick *j) { (void)j; return 0; }
SDL_Joystick *SDL_GameControllerGetJoystick(SDL_GameController *c) { return (SDL_Joystick *)c; }
SDL_GameController *SDL_GameControllerOpen(int i) { (void)i; return &g_pad; }
void SDL_GameControllerClose(SDL_GameController *c) { (void)c; }
const char *SDL_GameControllerName(SDL_GameController *c) { (void)c; return "test pad"; }
int SDL_GameControllerGetAttached(SDL_GameController *c) { return c != NULL; }
void SDL_GameControllerUpdate(void) {}
uint8_t SDL_GameControllerGetButton(SDL_GameController *c, SDL_GameControllerButton b) { return c->b[b]; }
Sint16 SDL_GameControllerGetAxis(SDL_GameController *c, SDL_GameControllerAxis a) { return c->a[a]; }
int SDL_GameControllerRumble(SDL_GameController *c, Uint16 l, Uint16 h, Uint32 ms)
{ (void)c; (void)l; (void)h; (void)ms; return 0; }
Uint32 SDL_WasInit(Uint32 f) { return f; }
int SDL_InitSubSystem(Uint32 f) { (void)f; return 0; }
int SDL_SetHint(const char *name, const char *value) { (void)name; (void)value; return 1; }
const char *SDL_GetError(void) { return ""; }
Uint32 SDL_GetTicks(void) { return g_ms; }

/* ---- the window's keyboard, in nv_window_keys' own shape ---- */
static unsigned short g_kb;      /* W S A D, Return, Esc, arrows, C, V */
static unsigned char g_ka[8];    /* A B X Y Black White LT RT */
int nv_window_keys(unsigned short *b, unsigned char *a)
{
    int i, any = g_kb != 0;
    *b = g_kb;
    memcpy(a, g_ka, 8);
    for (i = 0; i < 8; i++) if (g_ka[i]) any = 1;
    return any;
}
static void keys_up(void) { g_kb = 0; memset(g_ka, 0, sizeof g_ka); }

/* ---- the route and the layout, as the menu core publishes them ---- */
static PadRoute g_route;
static int g_layout;
PadRoute nv_window_pref_pad_route(void) { return g_route; }
int nv_window_pref_nintendo_layout(void) { return g_layout; }

/* ---- the menu, stubbed at the seams the input layer talks to ---- */
static int g_menu_open, g_toggle_req;
int xbox_MenuIsOpen(void) { return g_menu_open; }
void xbox_MenuSetOpen(int on) { g_menu_open = on; }
void encore_menu_request_toggle(void) { g_toggle_req++; }
int xbox_cutscene_live(void) { return 0; }

static int g_cap_live, g_cap_calls;
static uint16_t g_cap_held;
int nv2a_dk_menu_capture(int port, uint16_t held, uint32_t now)
{ (void)port; (void)now; g_cap_calls++; g_cap_held = held; return g_cap_live; }
int nv2a_dk_menu_capture_cancel(void) { return 0; }
static uint32_t g_menu_in;
static int g_menu_in_calls;
void nv2a_dk_menu_input(uint32_t keys) { g_menu_in = keys; g_menu_in_calls++; }

/* The phone's take, recorded: which d-pad bits it was offered. */
static unsigned g_phone_d;
unsigned xbox_phone_pad_take(unsigned dpad, unsigned rt)
{ g_phone_d = dpad; (void)rt; return 0; }

static XBOX_INPUT_STATE g_st;
static void poll(void)
{
    g_ms += 16;
    CHECK(xbox_InputGetState(0, &g_st) == 0);
}
static void plain_route(void)
{
    g_route = pad_route_default();
    g_layout = 0;
}

static void t_plain(void)
{
    plain_route();
    keys_up();
    poll();
    CHECK(g_st.Gamepad.wButtons == 0 && !g_st.Gamepad.bAnalogButtons[0]);

    g_ka[0] = 255; poll();                       /* Space/J: the A seat */
    CHECK(g_st.Gamepad.bAnalogButtons[XBOX_BUTTON_A] == 255 && !g_st.Gamepad.bAnalogButtons[XBOX_BUTTON_B]);
    g_ka[0] = 0; g_ka[1] = 255; poll();          /* K: the B seat */
    CHECK(g_st.Gamepad.bAnalogButtons[XBOX_BUTTON_B] == 255 && !g_st.Gamepad.bAnalogButtons[XBOX_BUTTON_A]);
    g_ka[1] = 0; g_ka[6] = 255; poll();          /* Q: the left trigger, travel kept */
    CHECK(g_st.Gamepad.bAnalogButtons[XBOX_BUTTON_LTRIGGER] == 255);
    keys_up(); poll();

    g_kb = 1u << 4; poll();                      /* Return: Start */
    CHECK(g_st.Gamepad.wButtons & XBOX_GAMEPAD_START);
    g_kb = 1u << 10; poll();                     /* C: left stick click */
    CHECK(g_st.Gamepad.wButtons & XBOX_GAMEPAD_LEFT_THUMB);
    g_kb = 1u << 11; poll();                     /* V: right stick click */
    CHECK(g_st.Gamepad.wButtons & XBOX_GAMEPAD_RIGHT_THUMB);

    /* W is the game's d-pad and its left stick -- but the phone takes
     * only the pad's own d-pad, and the keyboard's bits stay out. */
    g_kb = 1u << 0; g_phone_d = 0xFFFFu; poll();
    CHECK(g_st.Gamepad.wButtons & XBOX_GAMEPAD_DPAD_UP);
    CHECK(g_st.Gamepad.sThumbLY == 32767);
    CHECK(g_phone_d == 0);
    keys_up();
    g_pad.b[SDL_CONTROLLER_BUTTON_DPAD_UP] = 1; g_phone_d = 0; poll();
    CHECK(g_phone_d & 1u);
    g_pad.b[SDL_CONTROLLER_BUTTON_DPAD_UP] = 0; poll();

    /* Esc is the menu's button, never the game's: masked out of the
     * state, and a tap asks for the menu on its release. */
    g_toggle_req = 0;
    g_kb = 1u << 5; poll();
    CHECK(!(g_st.Gamepad.wButtons & XBOX_GAMEPAD_BACK));
    CHECK(g_toggle_req == 0);
    g_kb = 0; poll();
    CHECK(g_toggle_req == 1);
    fprintf(stderr, "plain: the keys read as they did, and the phone keeps the pad's d-pad\n");
}

static void t_remap(void)
{
    PadMap m;
    int other = -1;
    keys_up();
    /* JUMP and BOOST DASH trade seats. */
    pad_map_default(&m);
    CHECK(pad_map_bind(&m, PAD_ACT_JUMP, 0, PAD_SRC_EAST, &other) == PAD_BIND_SWAPPED);
    g_route = pad_route_from_map(&m);
    g_ka[0] = 255; poll();                       /* Space was jump: now the dash's output */
    CHECK(g_st.Gamepad.bAnalogButtons[XBOX_BUTTON_B] == 255 && !g_st.Gamepad.bAnalogButtons[XBOX_BUTTON_A]);
    g_ka[0] = 0; g_ka[1] = 255; poll();          /* K was dash: now jump */
    CHECK(g_st.Gamepad.bAnalogButtons[XBOX_BUTTON_A] == 255 && !g_st.Gamepad.bAnalogButtons[XBOX_BUTTON_B]);
    keys_up();

    /* PAUSE moves to the left shoulder's seat: R pauses, Return rests. */
    pad_map_default(&m);
    pad_map_bind(&m, PAD_ACT_PAUSE, 0, PAD_SRC_L1, &other);
    g_route = pad_route_from_map(&m);
    g_ka[4] = 255; poll();                       /* R: Black's key, the L1 seat */
    CHECK(g_st.Gamepad.wButtons & XBOX_GAMEPAD_START);
    CHECK(!g_st.Gamepad.bAnalogButtons[XBOX_BUTTON_BLACK]);
    g_ka[4] = 0; g_kb = 1u << 4; poll();          /* Return: the Start seat, unbound now */
    CHECK(!(g_st.Gamepad.wButtons & XBOX_GAMEPAD_START));
    keys_up();
    plain_route();
    fprintf(stderr, "remap: the keys follow the map, Start included\n");
}

static void t_layout(void)
{
    keys_up();
    plain_route();
    g_layout = 1;
    g_ka[0] = 255; poll();                       /* Space: the south seat, driving the east seat's job */
    CHECK(g_st.Gamepad.bAnalogButtons[XBOX_BUTTON_B] == 255 && !g_st.Gamepad.bAnalogButtons[XBOX_BUTTON_A]);
    g_ka[0] = 0; g_ka[1] = 255; poll();          /* K: the east seat, driving the south seat's */
    CHECK(g_st.Gamepad.bAnalogButtons[XBOX_BUTTON_A] == 255 && !g_st.Gamepad.bAnalogButtons[XBOX_BUTTON_B]);
    keys_up();
    g_layout = 0;
    fprintf(stderr, "layout: the layout trades the keys' face seats too\n");
}

static void t_capture(void)
{
    keys_up();
    plain_route();
    g_menu_open = 1;
    g_cap_live = 1;

    /* A key answers with the seat it stands for. */
    g_ka[2] = 255; poll();                       /* H: the west seat */
    CHECK(g_cap_calls > 0);
    CHECK(g_cap_held & (1u << PAD_SRC_WEST));
    /* While the prompt is up, the keyboard's menu keys are held back
     * with the pad's: K would be Select, and must not land. */
    g_ka[1] = 255; poll();
    CHECK(g_menu_in_calls > 0 && g_menu_in == 0);
    keys_up();

    /* The pad still answers, and is held back the same way. */
    g_pad.b[SDL_CONTROLLER_BUTTON_X] = 1; poll();
    CHECK(g_cap_held & (1u << PAD_SRC_WEST));
    CHECK(g_menu_in == 0);
    g_pad.b[SDL_CONTROLLER_BUTTON_X] = 0;

    /* Return answers with the Start seat. */
    g_kb = 1u << 4; poll();
    CHECK(g_cap_held & (1u << PAD_SRC_START));
    keys_up(); poll();

    /* No prompt: the keyboard drives the menu as it did. */
    g_cap_live = 0;
    g_ka[1] = 255; poll();                       /* K: Select */
    CHECK(g_menu_in & DK_MENU_SELECT);
    keys_up();
    g_kb = 1u << 0; poll();                      /* W: up */
    CHECK(g_menu_in & DK_MENU_UP);
    keys_up(); poll();
    g_menu_open = 0;
    fprintf(stderr, "capture: a key answers with its seat, and the prompt holds both sources back\n");
}

int main(void)
{
    g_route = pad_route_default();
    xbox_InputInit();
    t_plain();
    t_remap();
    t_layout();
    t_capture();
    fprintf(stderr, "win_keys: all cases pass\n");
    return 0;
}
