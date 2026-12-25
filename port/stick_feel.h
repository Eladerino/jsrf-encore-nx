/* stick_feel.h -- D2: stick feel.
 *
 * The pure shaping lives here so it can be checked on a computer
 * (tests/stick_feel); the runtime state -- the settings the menu
 * rows push -- lives in the pad bridge (src/input/xinput_device.c)
 * and is declared at the bottom of this header. The guest half of
 * the mechanism, the SetProperty wrap that zeroes the game's own
 * dead zone, lives in port/recomp_manual.c.
 *
 * The terms (Handoffs row 850, D2):
 *  - The game's input setup (0x1638D0) sets the axis dead zone
 *    property (SetProperty, property 5, by device) to 2500 of
 *    10000 on every axis, and the poll (0x167180) zeroes each axis
 *    separately below it: a square 25% dead zone. The wrap writes
 *    0 over the 2500 (2500 again under ORIGINAL STICK), so the
 *    game itself applies no dead zone at all.
 *  - In the pad bridge, one ROUND dead zone per stick with rescale
 *    replaces it: below the zone, nothing; at the zone's edge the
 *    output starts at the game's first live value; at the rim it
 *    reaches exactly 1.0. No axis is ever zeroed on its own, so
 *    diagonals near the centre move smoothly instead of snapping.
 *  - The left stick's first live value is 0.354 of travel: the
 *    game reads its magnitude with nothing below 0.25 after a
 *    sqrt(2) scale (0x659C0), and 0.25 * sqrt(2) = 0.3536.
 *  - The right stick's first live value is 0.25: 0x659C0 gives it
 *    no magnitude curve at all (rx/ry are copied straight), so the
 *    only threshold it ever had was the poll's per-axis 2500 --
 *    0.25 of travel along an axis.
 *  - STICK DEAD ZONE 0 to 40% (default 12% on the Switch, 10% for
 *    Android pads); ORIGINAL STICK restores the 2500 property and
 *    turns host shaping off entirely, which is the stock game
 *    exactly.
 *  - CAMERA SPEED 50 to 200% (default 100) and the INVERT rows
 *    act on Encore's own right-stick camera
 *    (port/recomp_manual.c, rcam_note_pad), whose 0.20 dead zone
 *    and 1.5 curve stay as the 100% baseline shape.
 */
#ifndef JSRF_STICK_FEEL_H
#define JSRF_STICK_FEEL_H

#include <stdint.h>
#include <math.h>

/* The stock dead zone property, of 10000 (the setup at 0x1638D0). */
#define STICK_STOCK_DEADZONE 2500
/* The game's first live values, as fractions of full travel. */
#define STICK_FIRST_LIVE_LEFT  0.35355339f   /* 0.25 * sqrt(2), 0x659C0 */
#define STICK_FIRST_LIVE_RIGHT 0.25f         /* the poll's per-axis 2500 */

/* What the SetProperty wrap hands the game for the dead zone
 * property: nothing, or the stock 2500 under ORIGINAL STICK. */
static inline int stick_guest_deadzone(int original)
{
    return original ? STICK_STOCK_DEADZONE : 0;
}

/* The boot-order rule for ORIGINAL STICK (row 967 fix 4): the
 * game's input setup writes the dead-zone property once, at boot,
 * through the SetProperty wrap in port/recomp_manual.c, which reads
 * encore_stick_original() -- before the menu has ever opened to
 * push the saved value into the bridge. The getter therefore
 * resolves the saved key itself on first use, in the menu's own
 * order: the RECOMP_STICK_ORIGINAL variable stands over the
 * settings file. This is the resolution, over plain values, so it
 * can be checked on a computer (tests/stick_feel, case bootread). */
static inline int stick_original_saved(int env_set, int env_val, int saved_val)
{
    return env_set ? env_val != 0 : saved_val != 0;
}

/* One round dead zone with rescale, in float stick units (-1..1).
 * Inside the zone (or at rest): 0. At the zone's edge: first_live.
 * At the rim (magnitude 1, and beyond, at the corners): exactly
 * 1.0. The direction is never changed, so no axis snaps. */
static inline void stick_shape(float x, float y, float dead_zone,
                               float first_live, float *out_x, float *out_y)
{
    float mag = sqrtf(x * x + y * y);
    float m, t, out, k;
    if (!(mag > dead_zone) || mag <= 0.0f) { *out_x = 0.0f; *out_y = 0.0f; return; }
    m = mag > 1.0f ? 1.0f : mag;
    t = (m - dead_zone) / (1.0f - dead_zone);
    out = first_live + (1.0f - first_live) * t;
    k = out / mag;
    *out_x = x * k;
    *out_y = y * k;
}

static inline short stick_float_to_s16(float v)
{
    int i = (int)lrintf(v * 32767.0f);
    if (i > 32767) i = 32767;
    if (i < -32767) i = -32767;
    return (short)i;
}

/* Shape both sticks of a pad state (s16 axes, LX LY RX RY), in
 * place. ORIGINAL: the axes pass through untouched, exactly as
 * the stock game receives them. */
static inline void stick_shape_axes(short axes[4], int dead_zone_pct, int original)
{
    float dz, ox, oy;
    if (original) return;
    if (dead_zone_pct < 0) dead_zone_pct = 0;
    if (dead_zone_pct > 40) dead_zone_pct = 40;
    dz = (float)dead_zone_pct / 100.0f;
    stick_shape((float)axes[0] / 32767.0f, (float)axes[1] / 32767.0f,
                dz, STICK_FIRST_LIVE_LEFT, &ox, &oy);
    axes[0] = stick_float_to_s16(ox);
    axes[1] = stick_float_to_s16(oy);
    stick_shape((float)axes[2] / 32767.0f, (float)axes[3] / 32767.0f,
                dz, STICK_FIRST_LIVE_RIGHT, &ox, &oy);
    axes[2] = stick_float_to_s16(ox);
    axes[3] = stick_float_to_s16(oy);
}

/* The stock poll's per-axis zeroing (0x167180), for the host
 * tests: an axis below deadZone * 32767 / 10000 counts is zeroed,
 * on its own -- the square dead zone D2 replaces. */
static inline short stick_stock_axis(short v)
{
    long t = (long)STICK_STOCK_DEADZONE * 32767L / 10000L;   /* 8191 */
    long a = v < 0 ? -(long)v : (long)v;
    return a < t ? 0 : v;
}

/* Encore's right-stick camera: the inverts flip their axis, and
 * the speed is a share of the turn itself, worked out after the
 * camera's own curve -- so 200% is twice as fast at a full push
 * too, and a swipe on the phone's screen, which has no push to
 * scale, takes the same number. At 100% with neither invert on,
 * the stick passes through unchanged. */
static inline float stick_cam_rate(int speed_pct)
{
    if (speed_pct < 50) speed_pct = 50;
    if (speed_pct > 200) speed_pct = 200;
    return (float)speed_pct / 100.0f;
}
static inline void stick_cam_shape(float x, float y,
                                   int invert_x, int invert_y,
                                   float *out_x, float *out_y)
{
    *out_x = invert_x ? -x : x;
    *out_y = invert_y ? -y : y;
}

/* ---- the raw right stick's note (the camera's feed) ----------
 * The right stick before shaping, noted by every backend as it
 * reads the physical pad (and by kb_merge when the keyboard or
 * the on-screen stick replaces it -- neither of those is shaped).
 * The right-stick camera (port/recomp_manual.c, rcam_note_pad)
 * reads this instead of the shaped state, so its own dead zone
 * and curve are the only shaping a camera turn ever sees.
 *
 * Each poll of player one's pad BEGINS by noting (0,0)
 * (stick_raw_poll_begin, called at the top of every
 * xbox_InputGetState), and each source then overwrites it as it
 * reads. Before the Review 2 fix (findings F1) a poll that found
 * no source -- the touch stick released, the keyboard idle, the
 * pad gone -- noted nothing, so the last deflection stood
 * forever and the camera turned by itself; the note also fired
 * for every port, so another player's stick could feed player
 * one's camera. The functions are here, over storage the pad
 * bridge owns, so the host tests drive the running code
 * (tests/stick_feel, case rawcam). */
extern volatile int stick_raw_rx, stick_raw_ry, stick_raw_valid;
static inline void stick_raw_note(int port, short x, short y)
{
    if (port != 0) return;
    __atomic_store_n(&stick_raw_rx, (int)x, __ATOMIC_RELAXED);
    __atomic_store_n(&stick_raw_ry, (int)y, __ATOMIC_RELAXED);
    __atomic_store_n(&stick_raw_valid, 1, __ATOMIC_RELEASE);
}
static inline void stick_raw_poll_begin(int port)
{
    stick_raw_note(port, 0, 0);
}
static inline int stick_raw_read(short *x, short *y)
{
    if (!__atomic_load_n(&stick_raw_valid, __ATOMIC_ACQUIRE)) return 0;
    *x = (short)__atomic_load_n(&stick_raw_rx, __ATOMIC_RELAXED);
    *y = (short)__atomic_load_n(&stick_raw_ry, __ATOMIC_RELAXED);
    return 1;
}

/* ---- the runtime (src/input/xinput_device.c) ----------------- */
#ifdef __cplusplus
extern "C" {
#endif
/* The CONTROLLER rows' live values, pushed by their setters (and
 * sampled at every menu open). Before any push: the platform
 * default dead zone (12, or 10 on Android), ORIGINAL off, camera
 * speed 100, inverts off; RECOMP_STICK_DEADZONE (a percent),
 * RECOMP_STICK_ORIGINAL, RECOMP_CAM_SPEED, RECOMP_CAM_INVERT_X and
 * RECOMP_CAM_INVERT_Y seed them from the environment. */
void encore_stick_set_deadzone(int pct);
void encore_stick_set_original(int on);
int  encore_stick_deadzone(void);
int  encore_stick_original(void);
/* The right stick as the pad reported it, before stick_shape_axes
 * shaped it (row 967 fix 4): Encore's right-stick camera applies
 * its own dead zone and curve, so it reads the raw axes, not the
 * shaped ones the game gets. The current poll's stick (each poll
 * re-notes from (0,0)); 0 only before the first poll, in which
 * case the caller falls back to the state's axes. */
int  encore_stick_raw_right(short *x, short *y);
void encore_stick_set_cam_speed(int pct);
void encore_stick_set_cam_invert(int x, int y);
int  encore_stick_cam_speed(void);
int  encore_stick_cam_invert_x(void);
int  encore_stick_cam_invert_y(void);
#ifdef __cplusplus
}
#endif

#endif /* JSRF_STICK_FEEL_H */
