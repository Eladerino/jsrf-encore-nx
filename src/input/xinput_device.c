/**
 * Xbox Input Compatibility Layer
 *
 * Translates the Xbox controller API to a host gamepad backend.
 * Handles the structural differences between the Xbox gamepad
 * (analog buttons as bytes, separate trigger channels) and the host
 * (digital face buttons, trigger axes).
 *
 *   _WIN32 -> Windows XInput
 *   POSIX  -> SDL2 GameController
 */

#include "xinput_xbox.h"
#include <string.h>
#include <stdio.h>


/* ---- scripted input ------------------------------------------------------
 *
 * A way to press buttons without hands.
 *
 * "Does it get past the title screen" cannot be answered by a headless run,
 * and answering it by hand means a person watching a window for two minutes
 * every time something changes. RECOMP_AUTO_INPUT is a list of
 * <seconds>:<button> pairs -- "12:start,16:a,20:a" -- each held for half a
 * second at that point after the process starts.
 *
 * It overrides the real pad only while a press is due, so a controller in
 * someone's hands still works alongside it.
 */
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <time.h>

typedef struct { double at; WORD buttons; BYTE analog_index; } ScriptedPress;

static double input_now(void)
{
    static double t0 = -1.0;
    struct timespec ts;
    double now;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    now = (double)ts.tv_sec + (double)ts.tv_nsec * 1e-9;
    if (t0 < 0.0) t0 = now;
    return now - t0;
}

/* Returns 1 if it filled pState, 0 to let the real pad answer. */
static int input_script(DWORD port, XBOX_INPUT_STATE *pState)
{
    #define SCRIPT_MAX 16
    static ScriptedPress press[SCRIPT_MAX];
    static int n = -1;
    static const double hold = 0.5;
    double t;
    int i;

    if (n < 0) {
        const char *spec = getenv("RECOMP_AUTO_INPUT");
        n = 0;
        if (spec) {
            char buf[512], *p, *save = NULL;
            snprintf(buf, sizeof buf, "%s", spec);
            for (p = strtok_r(buf, ",", &save); p && n < SCRIPT_MAX;
                 p = strtok_r(NULL, ",", &save)) {
                char name[32] = "";
                double at = 0.0;
                if (sscanf(p, "%lf:%31s", &at, name) != 2) continue;
                press[n].at = at;
                press[n].buttons = 0;
                press[n].analog_index = 0xFF;
                if      (!strcmp(name, "start")) press[n].buttons = XBOX_GAMEPAD_START;
                else if (!strcmp(name, "back"))  press[n].buttons = XBOX_GAMEPAD_BACK;
                else if (!strcmp(name, "up"))    press[n].buttons = XBOX_GAMEPAD_DPAD_UP;
                else if (!strcmp(name, "down"))  press[n].buttons = XBOX_GAMEPAD_DPAD_DOWN;
                else if (!strcmp(name, "left"))  press[n].buttons = XBOX_GAMEPAD_DPAD_LEFT;
                else if (!strcmp(name, "right")) press[n].buttons = XBOX_GAMEPAD_DPAD_RIGHT;
                else if (!strcmp(name, "a"))     press[n].analog_index = XBOX_BUTTON_A;
                else if (!strcmp(name, "b"))     press[n].analog_index = XBOX_BUTTON_B;
                else continue;
                n++;
            }
            fprintf(stderr, "[INPUT] scripted: %d press(es) from \"%s\"\n",
                    n, spec);
        }
    }
    if (!n || port != 0) return 0;

    t = input_now();
    for (i = 0; i < n; i++) {
        if (t < press[i].at || t > press[i].at + hold) continue;
        {
            static int said[SCRIPT_MAX];
            if (!said[i]) { said[i] = 1;
                fprintf(stderr, "[INPUT] scripted press %d at %.1fs\n", i, t); }
        }
        memset(pState, 0, sizeof *pState);
        pState->dwPacketNumber = (DWORD)(t * 1000.0);
        pState->Gamepad.wButtons = press[i].buttons;
        if (press[i].analog_index != 0xFF)
            pState->Gamepad.bAnalogButtons[press[i].analog_index] = 255;
        return 1;
    }
    return 0;
}

/* ── D2: stick feel (port/stick_feel.h) ─────────────────────────────
 * The runtime the CONTROLLER rows push, and the shaping itself.
 * Each backend shapes the physical pad's axes as it reads them --
 * before kb_merge (whose keyboard and on-screen sticks replace the
 * pad's wholesale when they are used, and so keep their own feel)
 * and before the state reaches the game. The game's own dead zone
 * is zeroed at its source by the SetProperty wrap in
 * port/recomp_manual.c; ORIGINAL STICK turns both halves off. */
#include "../../port/stick_feel.h"
#include "../../port/lazy_cfg.h"   /* row 967 fix 2: first-use resolution of the rows' values (declares the weak encore_cfg_get) */
static volatile int s_stick_dz = -1;       /* percent; -1 = unpushed */
static volatile int s_stick_orig = -1;     /* -1 = unpushed */
static volatile int s_cam_speed = -1;      /* percent; -1 = unpushed */
static volatile int s_cam_inv = -1;        /* bit0 X, bit1 Y; -1 = unpushed */

void encore_stick_set_deadzone(int pct)
{ __atomic_store_n(&s_stick_dz, pct < 0 ? 0 : pct > 40 ? 40 : pct, __ATOMIC_RELEASE); }
void encore_stick_set_original(int on)
{ __atomic_store_n(&s_stick_orig, on ? 1 : 0, __ATOMIC_RELEASE); }
void encore_stick_set_cam_speed(int pct)
{ __atomic_store_n(&s_cam_speed, pct < 50 ? 50 : pct > 200 ? 200 : pct, __ATOMIC_RELEASE); }
void encore_stick_set_cam_invert(int x, int y)
{ __atomic_store_n(&s_cam_inv, (x ? 1 : 0) | (y ? 2 : 0), __ATOMIC_RELEASE); }

int encore_stick_deadzone(void)
{
    int v = __atomic_load_n(&s_stick_dz, __ATOMIC_ACQUIRE);
    if (v < 0) {
#if defined(__ANDROID__)
        v = lazy_cfg_int("RECOMP_STICK_DEADZONE", "stick_deadzone", 10);   /* Android pads: the plan's default */
#else
        v = lazy_cfg_int("RECOMP_STICK_DEADZONE", "stick_deadzone", 12);   /* the Switch (and elsewhere): 12 */
#endif
        if (v < 0) v = 0;
        if (v > 40) v = 40;
        __atomic_store_n(&s_stick_dz, v, __ATOMIC_RELEASE);
    }
    return v;
}
int encore_stick_original(void)
{
    int v = __atomic_load_n(&s_stick_orig, __ATOMIC_ACQUIRE);
    if (v < 0) {
        /* First use resolves the saved key itself, through
         * port/lazy_cfg.h (the same resolution port/stick_feel.h's
         * stick_original_saved spells out: the RECOMP_ variable
         * stands over the settings file): the SetProperty wrap asks
         * at boot, before the menu's first open could push the
         * value, and the guest dead-zone property it writes from
         * this answer is the one the stock game keeps for the
         * whole run (D2). */
        v = lazy_cfg_int("RECOMP_STICK_ORIGINAL", "stick_original", 0) != 0;
        __atomic_store_n(&s_stick_orig, v, __ATOMIC_RELEASE);
    }
    return v;
}
int encore_stick_cam_speed(void)
{
    int v = __atomic_load_n(&s_cam_speed, __ATOMIC_ACQUIRE);
    if (v < 0) {
        v = lazy_cfg_int("RECOMP_CAM_SPEED", "cam_speed", 100);
        if (v < 50) v = 50;
        if (v > 200) v = 200;
        __atomic_store_n(&s_cam_speed, v, __ATOMIC_RELEASE);
    }
    return v;
}
static int encore_stick_cam_inv(void)
{
    int v = __atomic_load_n(&s_cam_inv, __ATOMIC_ACQUIRE);
    if (v < 0) {
        v = (lazy_cfg_int("RECOMP_CAM_INVERT_X", "cam_invert_x", 0) ? 1 : 0)
          | (lazy_cfg_int("RECOMP_CAM_INVERT_Y", "cam_invert_y", 0) ? 2 : 0);
        __atomic_store_n(&s_cam_inv, v, __ATOMIC_RELEASE);
    }
    return v;
}
int encore_stick_cam_invert_x(void) { return encore_stick_cam_inv() & 1; }
int encore_stick_cam_invert_y(void) { return encore_stick_cam_inv() & 2; }

/* Shape one pad's four axes (LX LY RX RY) with the rows' values. */
static void stick_shape_pad_axes(short axes[4])
{
    stick_shape_axes(axes, encore_stick_deadzone(), encore_stick_original());
}

/* The raw right stick's storage (port/stick_feel.h has the note,
 * the per-poll zero and the read; every backend below notes
 * through them, and each poll of player one's pad begins by
 * noting (0,0), so a source that goes silent reads as centred). */
volatile int stick_raw_rx, stick_raw_ry, stick_raw_valid;
int encore_stick_raw_right(short *x, short *y)
{
    return stick_raw_read(x, y);
}

#if !defined(_WIN32) || defined(XBOXRECOMP_WIN_GL)
/* The window's keyboard, merged in rather than instead.
 *
 * Someone with a pad in their hands and someone using the keyboard should
 * both work, and a run with neither should behave exactly as before. So
 * the keys are OR-ed over whatever the controller reported: nothing held
 * changes nothing. Only available in a windowed run -- there is no keyboard
 * to read otherwise -- so the symbol is weak (the AppKit window on the Mac,
 * the SDL one elsewhere). Returns 1 if a key was held. */
/* The iPhone app's on-screen stick (port/ios/jsrf_ios.m): 1, and where it
 * is, while a thumb is on it. A weak definition that says "none", which the
 * app's own replaces -- Mach-O will not link a weak reference that nothing
 * defines. */
__attribute__((weak)) int nv_window_touch_stick(short *x, short *y);
__attribute__((weak)) int nv_window_touch_stick(short *x, short *y)
{
    (void)x; (void)y;
    return 0;
}

/* The Android app's on-screen right stick (TOUCH CAMERA: Stick): 1, and
 * where it is, while a thumb is on it. Weak "none" as above. */
__attribute__((weak)) int nv_window_touch_rstick(short *x, short *y);
__attribute__((weak)) int nv_window_touch_rstick(short *x, short *y)
{
    (void)x; (void)y;
    return 0;
}

/* The Encore phone (port/recomp_manual.c, port/phone_pad.h): told player
 * one's D-pad and right trigger at every poll, it answers with the
 * directions it keeps from the game. Weak "none" as above. */
__attribute__((weak)) unsigned xbox_phone_pad_take(unsigned dpad, unsigned rt);
__attribute__((weak)) unsigned xbox_phone_pad_take(unsigned dpad, unsigned rt)
{
    (void)dpad; (void)rt;
    return 0;
}

/* The window's Nintendo-layout preference (nv2a_gl): 1 when the face
 * buttons are to reach the game by their printed Switch names rather
 * than by Xbox position. A weak definition that says "off", which the
 * window's replaces -- a build with no window has no swap. */
__attribute__((weak)) int nv_window_pref_nintendo_layout(void);
__attribute__((weak)) int nv_window_pref_nintendo_layout(void) { return 0; }

/* Which Xbox input each button drives (the Controller page's BUTTONS
 * rows, nv2a_dk_menu.c). Weak for the same reason: a build without that
 * menu gets the plain pad. */
#include "pad_remap.h"
__attribute__((weak)) PadRoute nv_window_pref_pad_route(void);
__attribute__((weak)) PadRoute nv_window_pref_pad_route(void) { return pad_route_default(); }

#if defined(_WIN32)
/* The window's keyboard as seat values, in read_buttons' shape:
 * nv_window_keys hands the button keys over as analog bytes in Xbox
 * order (A B X Y Black White LT RT), which is the south, east, west,
 * north, shoulder and trigger seats in that order, and Start and the
 * stick clicks as bits. Shared by the game's merge (kb_merge, below)
 * and the menu's BUTTONS capture (menu_pad_latch), so the two can
 * never disagree about which seat a key stands for. Windows only:
 * off it, the keyboard's bytes are not the map's to move (Android's
 * share of them is its on-screen controls). */
static void kb_seats(unsigned short kb, const unsigned char ka[8],
                     unsigned char val[PAD_SRC_COUNT])
{
    memset(val, 0, PAD_SRC_COUNT);
    val[PAD_SRC_SOUTH] = ka[0];
    val[PAD_SRC_EAST]  = ka[1];
    val[PAD_SRC_WEST]  = ka[2];
    val[PAD_SRC_NORTH] = ka[3];
    val[PAD_SRC_L1]    = ka[4];
    val[PAD_SRC_R1]    = ka[5];
    val[PAD_SRC_L2]    = ka[6];
    val[PAD_SRC_R2]    = ka[7];
    if (kb & 0x0010u) val[PAD_SRC_START] = 255;
    if (kb & 0x0400u) val[PAD_SRC_L3] = 255;
    if (kb & 0x0800u) val[PAD_SRC_R3] = 255;
}
#endif

static int kb_merge(DWORD dwPort, WORD *out, unsigned char analog[8], short axes[4])
{
    extern int nv_window_keys(unsigned short *b, unsigned char *a)
        __attribute__((weak));
    unsigned short kb = 0;
    unsigned char ka[8] = { 0 };
    if (!(nv_window_keys && dwPort == 0 && nv_window_keys(&kb, ka))) return 0;
    if (kb & 0x0001u) *out |= XBOX_GAMEPAD_DPAD_UP;
    if (kb & 0x0002u) *out |= XBOX_GAMEPAD_DPAD_DOWN;
    if (kb & 0x0004u) *out |= XBOX_GAMEPAD_DPAD_LEFT;
    if (kb & 0x0008u) *out |= XBOX_GAMEPAD_DPAD_RIGHT;
    if (kb & 0x0020u) *out |= XBOX_GAMEPAD_BACK;
#if defined(_WIN32)
    /* The buttons reach the game by the seats the keys stand for,
     * through the same route the pad's buttons take (the
     * pad_route_apply in xbox_InputGetState), so a BUTTONS remap and
     * the Nintendo layout move the keyboard with the pad instead of
     * leaving it on the layout it shipped with. The d-pad bits above,
     * the sticks below and Back are not the map's to move, as on the
     * pad; the phone's share was already taken from the pad's own
     * d-pad before this call, and the keyboard's d-pad bits stay out
     * of it. */
    {
        unsigned char val[PAD_SRC_COUNT];
        kb_seats(kb, ka, val);
        pad_route_apply(nv_window_pref_pad_route(),
                        nv_window_pref_nintendo_layout(), val, out, analog);
    }
#else
    {
        int i;
        if (kb & 0x0010u) *out |= XBOX_GAMEPAD_START;
        if (kb & 0x0400u) *out |= XBOX_GAMEPAD_LEFT_THUMB;
        if (kb & 0x0800u) *out |= XBOX_GAMEPAD_RIGHT_THUMB;
        for (i = 0; i < 8; i++) if (ka[i]) analog[i] = ka[i];
    }
#endif
    /* The same four keys also push the left stick, and the arrows the right
     * one: the skater only reads the stick (the d-pad is for menus). Full
     * deflection, a diagonal scaled onto the circle. A held key replaces the
     * pad's stick; nothing held leaves it. */
    {
        int lx = ((kb & 0x0008u) ? 1 : 0) - ((kb & 0x0004u) ? 1 : 0);
        int ly = ((kb & 0x0001u) ? 1 : 0) - ((kb & 0x0002u) ? 1 : 0);
        int rx = ((kb & 0x0200u) ? 1 : 0) - ((kb & 0x0100u) ? 1 : 0);
        int ry = ((kb & 0x0040u) ? 1 : 0) - ((kb & 0x0080u) ? 1 : 0);
        if (lx || ly) {
            short v = (lx && ly) ? 23170 : 32767;
            axes[0] = (short)(lx * v); axes[1] = (short)(ly * v);
        }
        if (rx || ry) {
            short v = (rx && ry) ? 23170 : 32767;
            axes[2] = (short)(rx * v); axes[3] = (short)(ry * v);
            stick_raw_note((int)dwPort, axes[2], axes[3]);
        }
    }
    /* The on-screen stick moves the left stick by as much as the thumb
     * does -- over the full deflection its d-pad bits gave above. */
    {
        short tx = 0, ty = 0;
        if (nv_window_touch_stick(&tx, &ty)) { axes[0] = tx; axes[1] = ty; }
        tx = ty = 0;
        if (nv_window_touch_rstick(&tx, &ty)) { axes[2] = tx; axes[3] = ty; stick_raw_note((int)dwPort, tx, ty); }
    }
    return 1;
}

/* RECOMP_HOST_PAD=0 leaves the host's controllers alone entirely, for
 * unattended runs driven by a script. */
static int host_pad_off(void)
{
    static int off = -1;
    if (off < 0) {
        const char *e = getenv("RECOMP_HOST_PAD");
        off = (e && e[0] == '0') ? 1 : 0;
    }
    return off;
}
#endif

/* ======================================================================== */
#if defined(_WIN32) && !defined(XBOXRECOMP_WIN_GL)
/* ====================  XInput backend  ================================== */
/* ======================================================================== */

#include <xinput.h>
#pragma comment(lib, "xinput.lib")

static BOOL  g_controller_connected[XBOX_MAX_CONTROLLERS] = { FALSE };
static DWORD g_last_packet[XBOX_MAX_CONTROLLERS] = { 0 };

void xbox_InputInit(void)
{
    for (DWORD i = 0; i < XBOX_MAX_CONTROLLERS; i++) {
        XINPUT_STATE state;
        DWORD result = XInputGetState(i, &state);
        g_controller_connected[i] = (result == ERROR_SUCCESS);
    }
}

DWORD xbox_InputGetState(DWORD dwPort, XBOX_INPUT_STATE *pState)
{
    if (pState && input_script(dwPort, pState)) return ERROR_SUCCESS;
    XINPUT_STATE xi_state;
    DWORD result;

    if (dwPort >= XBOX_MAX_CONTROLLERS || !pState)
        return ERROR_DEVICE_NOT_CONNECTED;

    stick_raw_poll_begin((int)dwPort);
    result = XInputGetState(dwPort, &xi_state);
    if (result != ERROR_SUCCESS) {
        g_controller_connected[dwPort] = FALSE;
        return result;
    }

    g_controller_connected[dwPort] = TRUE;
    g_last_packet[dwPort] = xi_state.dwPacketNumber;

    memset(pState, 0, sizeof(XBOX_INPUT_STATE));
    pState->dwPacketNumber = xi_state.dwPacketNumber;
    pState->Gamepad.wButtons = xi_state.Gamepad.wButtons & 0x00FF;

    pState->Gamepad.bAnalogButtons[XBOX_BUTTON_A] =
        (xi_state.Gamepad.wButtons & XINPUT_GAMEPAD_A) ? 255 : 0;
    pState->Gamepad.bAnalogButtons[XBOX_BUTTON_B] =
        (xi_state.Gamepad.wButtons & XINPUT_GAMEPAD_B) ? 255 : 0;
    pState->Gamepad.bAnalogButtons[XBOX_BUTTON_X] =
        (xi_state.Gamepad.wButtons & XINPUT_GAMEPAD_X) ? 255 : 0;
    pState->Gamepad.bAnalogButtons[XBOX_BUTTON_Y] =
        (xi_state.Gamepad.wButtons & XINPUT_GAMEPAD_Y) ? 255 : 0;
    pState->Gamepad.bAnalogButtons[XBOX_BUTTON_BLACK] =
        (xi_state.Gamepad.wButtons & XINPUT_GAMEPAD_LEFT_SHOULDER) ? 255 : 0;
    pState->Gamepad.bAnalogButtons[XBOX_BUTTON_WHITE] =
        (xi_state.Gamepad.wButtons & XINPUT_GAMEPAD_RIGHT_SHOULDER) ? 255 : 0;
    pState->Gamepad.bAnalogButtons[XBOX_BUTTON_LTRIGGER] = xi_state.Gamepad.bLeftTrigger;
    pState->Gamepad.bAnalogButtons[XBOX_BUTTON_RTRIGGER] = xi_state.Gamepad.bRightTrigger;

    {   /* D2: the round dead zone, on the physical pad's axes. */
        short ax[4] = { xi_state.Gamepad.sThumbLX, xi_state.Gamepad.sThumbLY,
                        xi_state.Gamepad.sThumbRX, xi_state.Gamepad.sThumbRY };
        stick_raw_note((int)dwPort, ax[2], ax[3]);
        stick_shape_pad_axes(ax);
        pState->Gamepad.sThumbLX = ax[0];
        pState->Gamepad.sThumbLY = ax[1];
        pState->Gamepad.sThumbRX = ax[2];
        pState->Gamepad.sThumbRY = ax[3];
    }

    return ERROR_SUCCESS;
}

DWORD xbox_InputSetState(DWORD dwPort, const XBOX_VIBRATION *pVibration)
{
    XINPUT_VIBRATION xi_vib;

    if (dwPort >= XBOX_MAX_CONTROLLERS || !pVibration)
        return ERROR_DEVICE_NOT_CONNECTED;

    xi_vib.wLeftMotorSpeed = pVibration->wLeftMotorSpeed;
    xi_vib.wRightMotorSpeed = pVibration->wRightMotorSpeed;
    return XInputSetState(dwPort, &xi_vib);
}

BOOL xbox_InputIsConnected(DWORD dwPort)
{
    if (dwPort >= XBOX_MAX_CONTROLLERS) return FALSE;
    return g_controller_connected[dwPort];
}

DWORD xbox_InputGetCapabilities(DWORD dwPort, DWORD dwFlags, XBOX_INPUT_CAPABILITIES *pCaps)
{
    XINPUT_CAPABILITIES xi_caps;
    DWORD result;

    if (dwPort >= XBOX_MAX_CONTROLLERS || !pCaps)
        return ERROR_DEVICE_NOT_CONNECTED;

    result = XInputGetCapabilities(dwPort, dwFlags, &xi_caps);
    if (result != ERROR_SUCCESS) return result;

    memset(pCaps, 0, sizeof(XBOX_INPUT_CAPABILITIES));
    pCaps->Type = xi_caps.Type;
    pCaps->SubType = xi_caps.SubType;
    pCaps->Flags = xi_caps.Flags;
    return ERROR_SUCCESS;
}

/* ======================================================================== */
#elif defined(__APPLE__)
/* ====================  Apple GameController backend  ==================== */
/* ======================================================================== */

/* The Objective-C half is in xinput_gc.m and speaks only plain C types --
 * see the note at the top of that file for why the two cannot share a
 * translation unit. */
void nv_gc_init(void);
int  nv_gc_poll(unsigned port, unsigned short *buttons,
                unsigned char *analog, short *axes);

/* Button bits as xinput_gc.m defines them. */
#define GC_DPAD_UP    0x0001u
#define GC_DPAD_DOWN  0x0002u
#define GC_DPAD_LEFT  0x0004u
#define GC_DPAD_RIGHT 0x0008u
#define GC_START      0x0010u
#define GC_BACK       0x0020u
#define GC_LTHUMB     0x0040u
#define GC_RTHUMB     0x0080u

static BOOL  g_connected[XBOX_MAX_CONTROLLERS];
static DWORD g_packet[XBOX_MAX_CONTROLLERS];

/* RECOMP_HOST_PAD=0 (host_pad_off, above) leaves the GameController
 * framework alone entirely. For unattended runs driven by RECOMP_AUTO_INPUT:
 * headless, the guest's main thread is the process's main thread, and the
 * framework is called from whichever guest thread reads the pad while it
 * holds the guest lock. On 23 Sep one such first call never returned (the
 * holder sat in mach_msg2_trap for the whole run, before the title) -- with
 * nobody at the keyboard there is nothing to gain from the host pad and a
 * whole run to lose. */

void xbox_InputInit(void)
{
    if (!host_pad_off())
        nv_gc_init();
}

DWORD xbox_InputGetState(DWORD dwPort, XBOX_INPUT_STATE *pState)
{
    if (pState && input_script(dwPort, pState)) return ERROR_SUCCESS;
    unsigned short btn = 0;
    unsigned char analog[8];
    short axes[4];
    WORD out = 0;

    if (dwPort >= XBOX_MAX_CONTROLLERS || !pState)
        return ERROR_DEVICE_NOT_CONNECTED;

    memset(pState, 0, sizeof(XBOX_INPUT_STATE));
    memset(analog, 0, sizeof analog);
    memset(axes, 0, sizeof axes);
    stick_raw_poll_begin((int)dwPort);

    int have_pad = host_pad_off() ? 0
                 : nv_gc_poll((unsigned)dwPort, &btn, analog, axes);
    if (have_pad) { stick_raw_note((int)dwPort, axes[2], axes[3]); stick_shape_pad_axes(axes); }   /* D2 */

    /* The window's keyboard (kb_merge, above). */
    if (kb_merge(dwPort, &out, analog, axes)) have_pad = 1;

    if (!have_pad) {
        g_connected[dwPort] = FALSE;
        return ERROR_DEVICE_NOT_CONNECTED;
    }

    /* Say once, per port, that a pad turned up. Bluetooth pairing, macOS
     * privacy prompts and the run loop all have to line up before this is
     * true, and "the game does not respond to the controller" has too many
     * possible causes to leave it unsaid. */
    if (!g_connected[dwPort])
        fprintf(stderr, "[PAD] controller %u connected\n", (unsigned)dwPort);
    g_connected[dwPort] = TRUE;
    pState->dwPacketNumber = ++g_packet[dwPort];

    if (btn & GC_DPAD_UP)    out |= XBOX_GAMEPAD_DPAD_UP;
    if (btn & GC_DPAD_DOWN)  out |= XBOX_GAMEPAD_DPAD_DOWN;
    if (btn & GC_DPAD_LEFT)  out |= XBOX_GAMEPAD_DPAD_LEFT;
    if (btn & GC_DPAD_RIGHT) out |= XBOX_GAMEPAD_DPAD_RIGHT;
    if (dwPort == 0)        /* the Encore phone's share of the pad's own D-pad */
        out &= (WORD)~xbox_phone_pad_take((btn & GC_DPAD_UP ? 1u : 0) | (btn & GC_DPAD_DOWN ? 2u : 0) |
                                          (btn & GC_DPAD_LEFT ? 4u : 0) | (btn & GC_DPAD_RIGHT ? 8u : 0), analog[7]);
    if (btn & GC_START)      out |= XBOX_GAMEPAD_START;
    if (btn & GC_BACK)       out |= XBOX_GAMEPAD_BACK;
    if (btn & GC_LTHUMB)     out |= XBOX_GAMEPAD_LEFT_THUMB;
    if (btn & GC_RTHUMB)     out |= XBOX_GAMEPAD_RIGHT_THUMB;
    pState->Gamepad.wButtons = out;

    pState->Gamepad.bAnalogButtons[XBOX_BUTTON_A]        = analog[0];
    pState->Gamepad.bAnalogButtons[XBOX_BUTTON_B]        = analog[1];
    pState->Gamepad.bAnalogButtons[XBOX_BUTTON_X]        = analog[2];
    pState->Gamepad.bAnalogButtons[XBOX_BUTTON_Y]        = analog[3];
    pState->Gamepad.bAnalogButtons[XBOX_BUTTON_BLACK]    = analog[4];
    pState->Gamepad.bAnalogButtons[XBOX_BUTTON_WHITE]    = analog[5];
    pState->Gamepad.bAnalogButtons[XBOX_BUTTON_LTRIGGER] = analog[6];
    pState->Gamepad.bAnalogButtons[XBOX_BUTTON_RTRIGGER] = analog[7];

    pState->Gamepad.sThumbLX = axes[0];
    pState->Gamepad.sThumbLY = axes[1];
    pState->Gamepad.sThumbRX = axes[2];
    pState->Gamepad.sThumbRY = axes[3];
    return ERROR_SUCCESS;
}

DWORD xbox_InputSetState(DWORD dwPort, const XBOX_VIBRATION *pVibration)
{
    /* Rumble goes through CoreHaptics here, which wants a haptic engine per
     * controller and a running pattern rather than a motor speed. The game
     * polls this every frame; reporting success and doing nothing keeps it
     * happy until that engine exists. */
    if (dwPort >= XBOX_MAX_CONTROLLERS || !pVibration)
        return ERROR_DEVICE_NOT_CONNECTED;
    return g_connected[dwPort] ? ERROR_SUCCESS : ERROR_DEVICE_NOT_CONNECTED;
}

BOOL xbox_InputIsConnected(DWORD dwPort)
{
    if (dwPort >= XBOX_MAX_CONTROLLERS) return FALSE;
    return g_connected[dwPort];
}

DWORD xbox_InputGetCapabilities(DWORD dwPort, DWORD dwFlags,
                                XBOX_INPUT_CAPABILITIES *pCaps)
{
    (void)dwFlags;
    if (dwPort >= XBOX_MAX_CONTROLLERS || !pCaps)
        return ERROR_DEVICE_NOT_CONNECTED;
    if (!g_connected[dwPort]) return ERROR_DEVICE_NOT_CONNECTED;
    memset(pCaps, 0, sizeof(XBOX_INPUT_CAPABILITIES));
    pCaps->Type    = 1;   /* gamepad */
    pCaps->SubType = 1;
    pCaps->Flags   = 0;
    return ERROR_SUCCESS;
}

/* ======================================================================== */
#else /* !_WIN32, !__APPLE__ */
/* ====================  SDL2 GameController backend  ===================== */
/* ======================================================================== */

#include <SDL.h>
#include <pthread.h>   /* the menu poll lock, below */
#if defined(XBOXRECOMP_DK_MENU)
#include "../nv2a_dk/nv2a_dk_menu.h"
#endif

static SDL_GameController *g_pads[XBOX_MAX_CONTROLLERS];
static BOOL  g_controller_connected[XBOX_MAX_CONTROLLERS];
static DWORD g_packet[XBOX_MAX_CONTROLLERS];

/* ---- rumble: hold what the game asked for until it asks again -------
 *
 * The game asks for rumble in two places only, when the skater is hit and
 * when its own Vibration option is turned on, and its pad poll sends the
 * motor speeds only when they change (ReJet, by Rossybergg, traced both).
 * An Xbox pad holds a speed until it is told another. SDL wants a
 * duration instead, and this used to give it one second on every call, on
 * the belief that the game re-sent its vibration continuously; it does
 * not, so any rumble longer than a second stopped early. Now the motors are
 * told to run until the game's next change, under a safety cap
 * (RECOMP_RUMBLE_CAP_MS, default 10 s, SDL's limit 65 s) so a rumble the
 * game never stops cannot run on. They are kept still while the in-game
 * menu is open or the RUMBLE row is off, and what is left of the game's
 * request comes back when that ends.
 *
 * The decision is kept apart from SDL (rumble_due) so it can be tested on
 * its own (tests/rumble_hold). */
typedef struct {
    uint16_t want_lo, want_hi;   /* the game's latest request */
    uint32_t want_at;            /* when it came, in ms */
    uint16_t sent_lo, sent_hi;   /* what the motors were last told */
    int      sent_valid;         /* 0: tell them again whatever it was */
} RumbleHold;

/* What the motors should be told at `now`, given whether rumble is allowed
 * (the row on and the menu shut) and the cap. Returns 1 if a send is due,
 * with the speeds and how long they should last; 0 if the motors are
 * already doing the right thing. */
static int rumble_due(RumbleHold *r, int allowed, uint32_t now, uint32_t cap_ms,
                      uint16_t *lo, uint16_t *hi, uint32_t *dur_ms)
{
    uint32_t age = now - r->want_at;
    int live = allowed && (r->want_lo || r->want_hi) && age < cap_ms;
    uint16_t l = live ? r->want_lo : 0, h = live ? r->want_hi : 0;
    if (r->sent_valid && l == r->sent_lo && h == r->sent_hi) return 0;
    r->sent_lo = l; r->sent_hi = h; r->sent_valid = 1;
    *lo = l; *hi = h;
    *dur_ms = live ? cap_ms - age : 0;   /* only what is left of the cap */
    return 1;
}

/* The game's call: a new request, and the motors told again even if the
 * speeds are the same, since the cap starts over from here. */
static void rumble_request(RumbleHold *r, uint16_t lo, uint16_t hi, uint32_t now)
{
    r->want_lo = lo; r->want_hi = hi; r->want_at = now;
    r->sent_valid = 0;
}
/* ---- end of rumble_due ---- */

static RumbleHold g_rumble[XBOX_MAX_CONTROLLERS];

/* The Controller page's RUMBLE row (nv2a_dk_menu.c). Weak, so a build
 * without that menu reads RECOMP_RUMBLE alone: absent or not 0 is on. */
__attribute__((weak)) int nv_window_pref_rumble(void);
__attribute__((weak)) int nv_window_pref_rumble(void)
{
    static int on = -1;
    if (on < 0) { const char *e = getenv("RECOMP_RUMBLE"); on = !(e && atoi(e) == 0); }
    return on;
}

static uint32_t rumble_cap_ms(void)
{
    static long cap = -1;
    if (cap < 0) {
        const char *e = getenv("RECOMP_RUMBLE_CAP_MS");
        cap = e ? atol(e) : 10000;
        if (cap < 1) cap = 1;
        if (cap > 65535) cap = 65535;   /* SDL's longest rumble */
    }
    return (uint32_t)cap;
}

static int rumble_allowed(void)
{
    if (!nv_window_pref_rumble()) return 0;
#if defined(XBOXRECOMP_MENU) || defined(XBOXRECOMP_DK_MENU)
    { extern int xbox_MenuIsOpen(void);
      if (xbox_MenuIsOpen() > 0) return 0; }
#endif
    return 1;
}

/* Bring a port's motors in line with its request; cheap when they are. */
static void rumble_tick(DWORD port)
{
    uint16_t lo, hi;
    uint32_t dur;
    SDL_GameController *c = g_pads[port];
    if (!c) return;
    if (rumble_due(&g_rumble[port], rumble_allowed(), SDL_GetTicks(),
                   rumble_cap_ms(), &lo, &hi, &dur))
        SDL_GameControllerRumble(c, lo, hi, dur);
}

/* Open the attached game controllers into free slots, in the order SDL lists
 * them, and let go of any that went away -- so a pad plugged in (or paired)
 * after the game started is picked up. */
static void list_devices(void)
{
    /* What SDL sees, whenever that changes: a pad that is listed but has no
     * controller mapping is not used, and one that is not listed at all was
     * never seen -- two different reports. Names and USB ids only: a device
     * path can carry a Bluetooth address, and logs end up in public issues. */
    static int last = -1;
    int i, n = SDL_NumJoysticks();
    if (n == last) return;
    last = n;
    fprintf(stderr, "[PAD] SDL sees %d input device(s)\n", n < 0 ? 0 : n);
    for (i = 0; i < n; i++) {
        const char *nm = SDL_JoystickNameForIndex(i);
        fprintf(stderr, "[PAD]   %d: %s (%04x:%04x)%s\n", i, nm ? nm : "unnamed",
                SDL_JoystickGetDeviceVendor(i), SDL_JoystickGetDeviceProduct(i),
                SDL_IsGameController(i) ? "" : " -- no controller mapping, not used");
    }
}

static void open_controllers(void)
{
    int slot, i;
    list_devices();
    for (slot = 0; slot < XBOX_MAX_CONTROLLERS; slot++)
        if (g_pads[slot] && !SDL_GameControllerGetAttached(g_pads[slot])) {
            fprintf(stderr, "[PAD] controller %d gone\n", slot);
            SDL_GameControllerClose(g_pads[slot]);
            g_pads[slot] = NULL;
            /* A pad that takes this slot next starts still and is told
             * whatever is then current. */
            g_rumble[slot].sent_valid = 0;
        }
    for (i = 0; i < SDL_NumJoysticks(); i++) {
        SDL_JoystickID id;
        int have = 0;
        if (!SDL_IsGameController(i)) continue;
        id = SDL_JoystickGetDeviceInstanceID(i);
        for (slot = 0; slot < XBOX_MAX_CONTROLLERS; slot++)
            if (g_pads[slot] && SDL_JoystickInstanceID(
                    SDL_GameControllerGetJoystick(g_pads[slot])) == id) have = 1;
        if (have) continue;
        for (slot = 0; slot < XBOX_MAX_CONTROLLERS; slot++)
            if (!g_pads[slot]) {
                g_pads[slot] = SDL_GameControllerOpen(i);
                if (g_pads[slot])
                    fprintf(stderr, "[PAD] %s in slot %d\n",
                            SDL_GameControllerName(g_pads[slot])
                                ? SDL_GameControllerName(g_pads[slot]) : "controller", slot);
                break;
            }
    }
}

/* How far each button the map covers is down, by seat. SDL names the face
 * buttons by Xbox position, which is a seat too: its A is the bottom one,
 * printed B on a Switch pad. */
static void read_buttons(SDL_GameController *c, unsigned char val[PAD_SRC_COUNT])
{
    static const struct { SDL_GameControllerButton b; int src; } k[] = {
        { SDL_CONTROLLER_BUTTON_A, PAD_SRC_SOUTH },
        { SDL_CONTROLLER_BUTTON_B, PAD_SRC_EAST },
        { SDL_CONTROLLER_BUTTON_X, PAD_SRC_WEST },
        { SDL_CONTROLLER_BUTTON_Y, PAD_SRC_NORTH },
        { SDL_CONTROLLER_BUTTON_LEFTSHOULDER, PAD_SRC_L1 },
        { SDL_CONTROLLER_BUTTON_RIGHTSHOULDER, PAD_SRC_R1 },
        { SDL_CONTROLLER_BUTTON_LEFTSTICK, PAD_SRC_L3 },
        { SDL_CONTROLLER_BUTTON_RIGHTSTICK, PAD_SRC_R3 },
        { SDL_CONTROLLER_BUTTON_START, PAD_SRC_START },
    };
    size_t i;
    memset(val, 0, PAD_SRC_COUNT);
    for (i = 0; i < sizeof k / sizeof k[0]; i++)
        val[k[i].src] = SDL_GameControllerGetButton(c, k[i].b) ? 255 : 0;
    /* SDL trigger axes are 0..32767 -> Xbox analog button 0..255 */
    val[PAD_SRC_L2] = (unsigned char)(SDL_GameControllerGetAxis(c, SDL_CONTROLLER_AXIS_TRIGGERLEFT) >> 7);
    val[PAD_SRC_R2] = (unsigned char)(SDL_GameControllerGetAxis(c, SDL_CONTROLLER_AXIS_TRIGGERRIGHT) >> 7);
}

void xbox_InputInit(void)
{
    if (host_pad_off()) return;
    if (!SDL_WasInit(SDL_INIT_GAMECONTROLLER)) {
#if defined(_WIN32)
        /*
         * Windows delivers a pad's input to a window. SDL makes that window
         * on the thread that starts its joystick support -- here the game's
         * own thread, which asks for the pad first -- and reads it only when
         * that thread pumps its messages, which the game's thread never does
         * (the window's events are pumped by the GPU thread). An Xbox pad is
         * claimed by SDL's raw-input driver, so it was found, opened, and
         * never moved: "the controller doesn't work". With this SDL keeps a
         * thread of its own for the window and its messages, which is what
         * the hint is for, and pads plugged in later are found there too.
         */
        SDL_SetHint(SDL_HINT_JOYSTICK_THREAD, "1");
#endif
        if (SDL_InitSubSystem(SDL_INIT_GAMECONTROLLER) != 0)
            fprintf(stderr, "[PAD] no controller support: %s\n", SDL_GetError());
    }
    open_controllers();
}

#if defined(XBOXRECOMP_MENU)
/* The in-game menu (src/menu): 1 while it has the controls, 0 while it
 * is shut, -1 when there is none. Linked in through the renderer. */
extern int xbox_MenuIsOpen(void);
#endif
/* The Switch, and Android with the Encore menu (XBOXRECOMP_ENCORE_MENU):
 * there a pad's Back or Select opens the same menu the gear does. */
#if (defined(__SWITCH__) || defined(XBOXRECOMP_ENCORE_MENU)) && defined(XBOXRECOMP_MENU)
extern void xbox_MenuSetOpen(int on);
/* 1 while a cutscene is live (its task updated within the last
 * 250 ms): the phone's fence, in port/recomp_manual.c. */
extern int xbox_cutscene_live(void);
#if defined(XBOXRECOMP_ENCORE_MENU) && !defined(__SWITCH__)
/* Android: the pad is polled on the game's thread, and the menu's
 * state belongs to the thread that draws it, so the toggle is handed
 * over (src/nv2a_dk/gl/encore_menu_gl.cpp) and applied there. */
extern void encore_menu_request_toggle(void);
#define MENU_TOGGLE() encore_menu_request_toggle()
#else
#define MENU_TOGGLE() xbox_MenuSetOpen(!xbox_MenuIsOpen())
#endif

/* One lock for the menu's pad watch (Review 2, on row 967 fix 3):
 * menu_button_tick's statics and the BUTTONS capture state behind
 * menu_pad_latch are plain statics written for one caller, and the
 * menu-pause hold's host service is a second one, on the
 * presenting thread -- a Minus release both callers saw fired
 * MENU_TOGGLE twice (on the Switch: closed, then reopened at
 * once), and a capture begin could land between the other
 * caller's begin and step. Every entry into either function
 * takes this lock: the guest's poll at the top of
 * xbox_InputGetState, and menu_pause_host_poll_pad. */
static pthread_mutex_t s_menu_poll_mu = PTHREAD_MUTEX_INITIALIZER;
static void menu_poll_lock(void)   { pthread_mutex_lock(&s_menu_poll_mu); }
static void menu_poll_unlock(void) { pthread_mutex_unlock(&s_menu_poll_mu); }

/* The toggle, fenced (issue #80): a toggle that would open the
 * menu while a cutscene is live is refused -- opened over a
 * scene, the menu rendered invisibly and its pause hold could
 * engage against the scene's updates. The phone has had this
 * fence all along (xbox_phone_in_play's cutscene test); the
 * menu never got one. Closing the menu is never refused. */
static void menu_toggle_fenced(void)
{
    if (xbox_MenuIsOpen() == 0 && xbox_cutscene_live()) {
        fprintf(stderr, "[MENU] toggle refused: a cutscene is live\n");
        return;
    }
    MENU_TOGGLE();
}

/* The menu's button, watched on player one's polls: Minus, which SDL
 * calls Back. A tap toggles the menu, a half-second hold toggles it
 * while held, and L+R+Minus toggles it at once; the press is the
 * port's in every case, never the game's (its bit is masked out of
 * the state below). Polled here because the pad reaches this layer by
 * polling, not by events the menu could take. */
static void menu_button_tick(SDL_GameController *c)
{
    static int was_down, fired;
    static Uint32 down_at;
    int down;
    Uint32 now;

    if (xbox_MenuIsOpen() < 0) return;      /* no menu in this window */
    if (!c || !SDL_GameControllerGetAttached(c)) { was_down = 0; return; }
    down = SDL_GameControllerGetButton(c, SDL_CONTROLLER_BUTTON_BACK) ? 1 : 0;
    now = SDL_GetTicks();
    if (down && !was_down) {
        down_at = now;
        fired = 0;
#if defined(XBOXRECOMP_DK_MENU)
        /* While a BUTTONS row waits for a press, Minus calls that off: it
         * is the one button that can't be an answer. */
        if (nv2a_dk_menu_capture_cancel()) { fired = 1; was_down = down; return; }
#endif
        if (SDL_GameControllerGetButton(c, SDL_CONTROLLER_BUTTON_LEFTSHOULDER)
         && SDL_GameControllerGetButton(c, SDL_CONTROLLER_BUTTON_RIGHTSHOULDER)) {
            menu_toggle_fenced();
            fired = 1;
        }
    } else if (down && !fired && now - down_at >= 500) {
        menu_toggle_fenced();
        fired = 1;
    } else if (!down && was_down && !fired) {
        menu_toggle_fenced();
    }
    was_down = down;
}

#if defined(_WIN32)
/* The keyboard's menu button, watched beside the pad's. This backend is
 * the Windows one only when _WIN32 is set (the XInput build has its own
 * half of this file). In the window's key map (nv2a_gl.c's sdl_key) Esc
 * is Back, the pad's menu button, so the keyboard gets the pad's own
 * behaviour: a tap toggles the menu, a half-second hold toggles it while
 * held, and while a BUTTONS row waits for a press it calls that off, as
 * Minus does. Without this a keyboard-only player could not open the
 * Encore menu at all, and the latch below never saw a key. */
static void menu_key_tick(void)
{
    static int was_down, fired;
    static Uint32 down_at;
    extern int nv_window_keys(unsigned short *b, unsigned char *a)
        __attribute__((weak));
    unsigned short kb = 0;
    unsigned char ka[8] = { 0 };
    int down;
    Uint32 now;

    if (xbox_MenuIsOpen() < 0) return;      /* no menu in this window */
    if (!nv_window_keys) return;
    nv_window_keys(&kb, ka);
    down = (kb & 0x0020u) ? 1 : 0;          /* Back (Esc) */
    now = SDL_GetTicks();
    if (down && !was_down) {
        down_at = now;
        fired = 0;
#if defined(XBOXRECOMP_DK_MENU)
        if (nv2a_dk_menu_capture_cancel()) { fired = 1; was_down = down; return; }
#endif
    } else if (down && !fired && now - down_at >= 500) {
        menu_toggle_fenced();
        fired = 1;
    } else if (!down && was_down && !fired) {
        menu_toggle_fenced();
    }
    was_down = down;
}
#endif
#endif

#if defined(__SWITCH__)
/* The debug server's injected controller state, provided by the
 * server's glue when it is linked in (src/nv2a_dk/jsrf_debug_server.cpp):
 * weak, so builds without the server pay a null check. It hands over
 * libnx button bits and stick axes (-32767..32767, y up), writes only
 * the sticks the core overrides into the array, and returns 1 while
 * the server runs. SwitchWaker's shim pattern. */
extern int jsrf_debug_input(uint64_t *buttons, int32_t sticks[4]) __attribute__((weak));
#endif

#if (defined(__SWITCH__) || defined(XBOXRECOMP_ENCORE_MENU)) && defined(XBOXRECOMP_DK_MENU)
/* Read one pad into the menu's latch, host-side: the d-pad, the face
 * buttons, the shoulders and triggers as the menu's keys, and the
 * BUTTONS-row capture. This is the read xbox_InputGetState makes on
 * a guest poll while the menu is open, lifted out so the menu-pause
 * hold can make it too (menu_pause_host_poll_pad, below): while the
 * guest is held its polls do not run, and without this the menu
 * would see no pad until the hold released. */
static void menu_pad_latch(DWORD dwPort)
{
        SDL_GameController *c = g_pads[dwPort];
        uint32_t keys = 0;
        int cap_live = 0;
        if (c && SDL_GameControllerGetAttached(c)) {
            SDL_GameControllerUpdate();
            if (SDL_GameControllerGetButton(c, SDL_CONTROLLER_BUTTON_DPAD_UP))
                keys |= DK_MENU_UP;
            if (SDL_GameControllerGetButton(c, SDL_CONTROLLER_BUTTON_DPAD_DOWN))
                keys |= DK_MENU_DOWN;
            if (SDL_GameControllerGetButton(c, SDL_CONTROLLER_BUTTON_DPAD_LEFT))
                keys |= DK_MENU_LEFT;
            if (SDL_GameControllerGetButton(c, SDL_CONTROLLER_BUTTON_DPAD_RIGHT))
                keys |= DK_MENU_RIGHT;
            if (SDL_GameControllerGetButton(c, SDL_CONTROLLER_BUTTON_B))
                keys |= DK_MENU_SELECT;   /* right face button, printed A */
            if (SDL_GameControllerGetButton(c, SDL_CONTROLLER_BUTTON_A))
                keys |= DK_MENU_CANCEL;   /* bottom face button, printed B */
            if (SDL_GameControllerGetButton(c, SDL_CONTROLLER_BUTTON_LEFTSHOULDER))
                keys |= DK_MENU_TAB_LEFT;
            if (SDL_GameControllerGetButton(c, SDL_CONTROLLER_BUTTON_RIGHTSHOULDER))
                keys |= DK_MENU_TAB_RIGHT;
            /* The triggers as buttons: past half travel reads as held. */
            if (SDL_GameControllerGetAxis(c, SDL_CONTROLLER_AXIS_TRIGGERLEFT) > 16384)
                keys |= DK_MENU_SEC_PREV;
            if (SDL_GameControllerGetAxis(c, SDL_CONTROLLER_AXIS_TRIGGERRIGHT) > 16384)
                keys |= DK_MENU_SEC_NEXT;
        }
        {
            /* A BUTTONS row waiting for a press takes the whole pad. */
            unsigned char val[PAD_SRC_COUNT] = { 0 };
            uint16_t held = 0;
            int s;
            if (c && SDL_GameControllerGetAttached(c)) read_buttons(c, val);
#if defined(_WIN32)
            /* The keyboard's buttons too, by the seats its keys stand
             * for (kb_seats): a key answers the prompt with that seat,
             * the one the map stores, as a pad button does. */
            {
                extern int nv_window_keys(unsigned short *b, unsigned char *a)
                    __attribute__((weak));
                unsigned short kb = 0;
                unsigned char ka[8] = { 0 };
                if (nv_window_keys && nv_window_keys(&kb, ka)) {
                    unsigned char kv[PAD_SRC_COUNT];
                    int t;
                    kb_seats(kb, ka, kv);
                    for (t = 1; t < PAD_SRC_COUNT; t++)
                        if (kv[t] > val[t]) val[t] = kv[t];
                }
            }
#endif
            for (s = 1; s < PAD_SRC_COUNT; s++)
                if (val[s] > 127) held |= (uint16_t)(1u << s);
            if (nv2a_dk_menu_capture((int)dwPort, held, SDL_GetTicks())) cap_live = 1;
        }
#if defined(_WIN32)
        {
            /* The keyboard's share of the menu, in the window's own key
             * map (nv2a_gl.c's sdl_key), OR-ed over the pad's as
             * kb_merge does in the game: W A S D and the arrows are the
             * d-pad; K, the right face button's key, is Select and
             * Space/J, the bottom one's, is Cancel -- the pad's
             * positions, as the latch above takes them; R and F are the
             * shoulders (Black and White, which the pad route sends to
             * L1 and R1) and Q and E the triggers. */
            extern int nv_window_keys(unsigned short *b, unsigned char *a)
                __attribute__((weak));
            unsigned short kb = 0;
            unsigned char ka[8] = { 0 };
            if (nv_window_keys && nv_window_keys(&kb, ka)) {
                if (kb & 0x0041u) keys |= DK_MENU_UP;
                if (kb & 0x0082u) keys |= DK_MENU_DOWN;
                if (kb & 0x0104u) keys |= DK_MENU_LEFT;
                if (kb & 0x0208u) keys |= DK_MENU_RIGHT;
                if (ka[1]) keys |= DK_MENU_SELECT;
                if (ka[0]) keys |= DK_MENU_CANCEL;
                if (ka[4]) keys |= DK_MENU_TAB_LEFT;
                if (ka[5]) keys |= DK_MENU_TAB_RIGHT;
                if (ka[6]) keys |= DK_MENU_SEC_PREV;
                if (ka[7]) keys |= DK_MENU_SEC_NEXT;
            }
        }
#endif
        /* While the prompt is up, a press is an answer, not a menu
         * key, from either source: the pad's keys were never the
         * capture's to pass on, and the keyboard's block above runs
         * after the capture's test, so the hold-back lands here, on
         * both alike. */
        if (cap_live) keys = 0;
        nv2a_dk_menu_input(keys);
}

#if defined(XBOXRECOMP_MENU)
/* Row 967 fix (3): the menu-pause hold's pad service
 * (src/kernel/kernel_bridge.c calls it once per hold slice, on
 * whichever thread is presenting): watch player one's menu button
 * and, while the menu is open, read the pad into the latch, so pads
 * and Back move and close the menu during the hold exactly as they
 * do on a guest poll. */
void menu_pause_host_poll_pad(void)
{
    if (host_pad_off()) return;
    menu_poll_lock();
    menu_button_tick(g_pads[0]);
#if defined(_WIN32)
    menu_key_tick();
#endif
    if (xbox_MenuIsOpen() > 0) menu_pad_latch(0);
    menu_poll_unlock();
}
#endif
#endif

DWORD xbox_InputGetState(DWORD dwPort, XBOX_INPUT_STATE *pState)
{
    WORD out = 0;
    unsigned phone_d = 0;
    unsigned char analog[8];
    short axes[4];
    int have_pad = 0;

    if (pState && input_script(dwPort, pState)) return ERROR_SUCCESS;
    if (dwPort >= XBOX_MAX_CONTROLLERS || !pState)
        return ERROR_DEVICE_NOT_CONNECTED;

    memset(pState, 0, sizeof(XBOX_INPUT_STATE));
    memset(analog, 0, sizeof analog);
    memset(axes, 0, sizeof axes);
    stick_raw_poll_begin((int)dwPort);
    /* Before the menu's early returns: the game keeps polling while the
     * menu is open, and these polls are what stop and restart its rumble. */
    rumble_tick(dwPort);

#if (defined(__SWITCH__) || defined(XBOXRECOMP_ENCORE_MENU)) && defined(XBOXRECOMP_MENU)
    if (dwPort == 0) {
        menu_poll_lock();
        menu_button_tick(g_pads[0]);
#if defined(_WIN32)
        menu_key_tick();
#endif
        menu_poll_unlock();
    }
#endif
#if (defined(__SWITCH__) || defined(XBOXRECOMP_ENCORE_MENU)) && defined(XBOXRECOMP_DK_MENU)
    if (xbox_MenuIsOpen() > 0) {
#if defined(XBOXRECOMP_MENU)
        menu_poll_lock();
#endif
        menu_pad_latch(dwPort);
        g_controller_connected[dwPort] = TRUE;
        pState->dwPacketNumber = ++g_packet[dwPort];
#if defined(XBOXRECOMP_MENU)
        menu_poll_unlock();
#endif
        return ERROR_SUCCESS;
    }
#endif
#if defined(XBOXRECOMP_MENU)
    /* While the menu is up, the game gets a connected, silent pad: the
     * menu is navigating with these same buttons. */
    if (xbox_MenuIsOpen() > 0) {
        g_controller_connected[dwPort] = TRUE;
        pState->dwPacketNumber = ++g_packet[dwPort];
        return ERROR_SUCCESS;
    }
#endif

    if (!host_pad_off()) {
        SDL_GameController *c;
        /* Pads come and go: look again about once a second. */
        { static double next;
          double now = input_now();
          if (dwPort == 0 && now >= next) { next = now + 1.0; open_controllers(); } }
        c = g_pads[dwPort];
        if (c && SDL_GameControllerGetAttached(c)) {
            unsigned char val[PAD_SRC_COUNT];
            SDL_GameControllerUpdate();
            have_pad = 1;
            if (SDL_GameControllerGetButton(c, SDL_CONTROLLER_BUTTON_DPAD_UP))    out |= XBOX_GAMEPAD_DPAD_UP;
            if (SDL_GameControllerGetButton(c, SDL_CONTROLLER_BUTTON_DPAD_DOWN))  out |= XBOX_GAMEPAD_DPAD_DOWN;
            if (SDL_GameControllerGetButton(c, SDL_CONTROLLER_BUTTON_DPAD_LEFT))  out |= XBOX_GAMEPAD_DPAD_LEFT;
            if (SDL_GameControllerGetButton(c, SDL_CONTROLLER_BUTTON_DPAD_RIGHT)) out |= XBOX_GAMEPAD_DPAD_RIGHT;
            if (SDL_GameControllerGetButton(c, SDL_CONTROLLER_BUTTON_BACK))       out |= XBOX_GAMEPAD_BACK;
#if (defined(__SWITCH__) || defined(XBOXRECOMP_ENCORE_MENU)) && defined(XBOXRECOMP_MENU)
            out &= ~(WORD)XBOX_GAMEPAD_BACK;   /* Minus is the menu's button */
#endif
            /* analog[] in the order the Mac's backend uses:
             * A B X Y Black White LT RT; the shoulders are Black and White.
             * SDL names the face buttons by Xbox position (A is the bottom
             * one), which on a Switch pad is the button printed B; with the
             * Nintendo layout on, both pairs trade places so the printed
             * name is the one that reaches the game. */
            read_buttons(c, val);
            pad_route_apply(nv_window_pref_pad_route(), nv_window_pref_nintendo_layout(), val, &out, analog);
            /* SDL Y axes point down; the Xbox's up -- invert, as (-1 - v) so
             * v = -32768 does not overflow. */
            axes[0] = SDL_GameControllerGetAxis(c, SDL_CONTROLLER_AXIS_LEFTX);
            axes[1] = (short)(-1 - SDL_GameControllerGetAxis(c, SDL_CONTROLLER_AXIS_LEFTY));
            axes[2] = SDL_GameControllerGetAxis(c, SDL_CONTROLLER_AXIS_RIGHTX);
            axes[3] = (short)(-1 - SDL_GameControllerGetAxis(c, SDL_CONTROLLER_AXIS_RIGHTY));
            stick_raw_note((int)dwPort, axes[2], axes[3]);   /* row 967 fix 4: the camera's raw right stick */
            /* D2: the round dead zone, on the physical pad's axes --
             * before kb_merge, whose keyboard and on-screen sticks
             * replace them wholesale when used and keep their own
             * feel. */
            stick_shape_pad_axes(axes);
        }
    }

    /* The pad's own D-pad, before the keyboard's and the on-screen stick's
     * bits go in with it: the Encore phone takes only this one. */
    phone_d = out & 15u;
    /* The window's keyboard (kb_merge, above). */
    if (kb_merge(dwPort, &out, analog, axes)) have_pad = 1;
#if defined(_WIN32)
    /* The keyboard's Back is the menu's button, like the pad's (masked
     * out of the pad's state above): kb_merge has just put Esc's Back
     * back in for the game; take it out again. */
    out &= (WORD)~XBOX_GAMEPAD_BACK;
#endif
#if defined(__SWITCH__)
    /* The debug server's presses, merged like a second pad on player
     * one: while it runs the pad counts as connected, as in
     * SwitchWaker. The face buttons are analog here; they land by the
     * printed name, under the same layout rule as the physical pad
     * above (the core's bits are libnx's: A is the printed A). The
     * sticks arrive as axes in this function's own convention (y up);
     * the hook overwrites only the ones the core overrides. */
    if (dwPort == 0 && jsrf_debug_input) {
        uint64_t inj = 0;
        int32_t ist[4] = { axes[0], axes[1], axes[2], axes[3] };
        if (jsrf_debug_input(&inj, ist)) {
            have_pad = 1;
            if (inj & (1ull << 12)) out |= XBOX_GAMEPAD_DPAD_LEFT;
            if (inj & (1ull << 13)) out |= XBOX_GAMEPAD_DPAD_UP;
            if (inj & (1ull << 14)) out |= XBOX_GAMEPAD_DPAD_RIGHT;
            if (inj & (1ull << 15)) out |= XBOX_GAMEPAD_DPAD_DOWN;
            phone_d |= (unsigned)(inj >> 12 & 1) << 2 | (unsigned)(inj >> 13 & 1) | (unsigned)(inj >> 14 & 1) << 3 | (unsigned)(inj >> 15 & 1) << 1;
            if (inj & (1ull << 11)) out |= XBOX_GAMEPAD_BACK;
            {
                /* libnx's bits by seat, through the same map as the pad. */
                static const unsigned char seat[11] = {
                    PAD_SRC_EAST, PAD_SRC_SOUTH, PAD_SRC_NORTH, PAD_SRC_WEST,   /* A B X Y */
                    PAD_SRC_L3, PAD_SRC_R3, PAD_SRC_L1, PAD_SRC_R1,
                    PAD_SRC_L2, PAD_SRC_R2, PAD_SRC_START };
                unsigned char val[PAD_SRC_COUNT] = { 0 };
                int i;
                for (i = 0; i < 11; i++) if (inj & (1ull << i)) val[seat[i]] = 255;
                pad_route_apply(nv_window_pref_pad_route(), nv_window_pref_nintendo_layout(), val, &out, analog);
            }
            axes[0] = (short)ist[0]; axes[1] = (short)ist[1];
            axes[2] = (short)ist[2]; axes[3] = (short)ist[3];
        }
    }
#endif

    if (!have_pad) {
        g_controller_connected[dwPort] = FALSE;
        return ERROR_DEVICE_NOT_CONNECTED;
    }
    if (dwPort == 0) out &= (WORD)~xbox_phone_pad_take(phone_d, analog[7]);
    if (!g_controller_connected[dwPort])
        fprintf(stderr, "[PAD] controller %u connected\n", (unsigned)dwPort);
    g_controller_connected[dwPort] = TRUE;
    pState->dwPacketNumber = ++g_packet[dwPort];
    pState->Gamepad.wButtons = out;
    pState->Gamepad.bAnalogButtons[XBOX_BUTTON_A]        = analog[0];
    pState->Gamepad.bAnalogButtons[XBOX_BUTTON_B]        = analog[1];
    pState->Gamepad.bAnalogButtons[XBOX_BUTTON_X]        = analog[2];
    pState->Gamepad.bAnalogButtons[XBOX_BUTTON_Y]        = analog[3];
    pState->Gamepad.bAnalogButtons[XBOX_BUTTON_BLACK]    = analog[4];
    pState->Gamepad.bAnalogButtons[XBOX_BUTTON_WHITE]    = analog[5];
    pState->Gamepad.bAnalogButtons[XBOX_BUTTON_LTRIGGER] = analog[6];
    pState->Gamepad.bAnalogButtons[XBOX_BUTTON_RTRIGGER] = analog[7];
    pState->Gamepad.sThumbLX = axes[0];
    pState->Gamepad.sThumbLY = axes[1];
    pState->Gamepad.sThumbRX = axes[2];
    pState->Gamepad.sThumbRY = axes[3];
    return ERROR_SUCCESS;
}

DWORD xbox_InputSetState(DWORD dwPort, const XBOX_VIBRATION *pVibration)
{
    SDL_GameController *c;
    if (dwPort >= XBOX_MAX_CONTROLLERS || !pVibration)
        return ERROR_DEVICE_NOT_CONNECTED;
    rumble_request(&g_rumble[dwPort], pVibration->wLeftMotorSpeed,
                   pVibration->wRightMotorSpeed, SDL_GetTicks());
    c = g_pads[dwPort];
    if (!c) return g_controller_connected[dwPort] ? ERROR_SUCCESS : ERROR_DEVICE_NOT_CONNECTED;
    rumble_tick(dwPort);
    return ERROR_SUCCESS;
}

BOOL xbox_InputIsConnected(DWORD dwPort)
{
    if (dwPort >= XBOX_MAX_CONTROLLERS) return FALSE;
    return g_controller_connected[dwPort];
}

DWORD xbox_InputGetCapabilities(DWORD dwPort, DWORD dwFlags, XBOX_INPUT_CAPABILITIES *pCaps)
{
    (void)dwFlags;
    if (dwPort >= XBOX_MAX_CONTROLLERS || !pCaps)
        return ERROR_DEVICE_NOT_CONNECTED;
    if (!g_pads[dwPort] && !g_controller_connected[dwPort])
        return ERROR_DEVICE_NOT_CONNECTED;

    memset(pCaps, 0, sizeof(XBOX_INPUT_CAPABILITIES));
    pCaps->Type    = 1;   /* XINPUT_DEVTYPE_GAMEPAD */
    pCaps->SubType = 1;   /* XINPUT_DEVSUBTYPE_GAMEPAD */
    pCaps->Flags   = 0;
    return ERROR_SUCCESS;
}

#endif /* _WIN32 */
