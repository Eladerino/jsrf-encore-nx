/* The button map, driven the way a player drives it: a fake pad under the
 * real src/input/xinput_device.c and the real menu core. The test stands in
 * for the hands (press), the front-end (the DK_R_BIND calls it makes) and
 * the game (what xbox_InputGetState hands over). One case to a run. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "SDL.h"
#include "xinput_xbox.h"
#include "pad_remap.h"
#include "nv2a_dk_menu.h"
#include "nv2a_dk_menu_state.h"

#define CHECK(c) do { if (!(c)) { fprintf(stderr, "line %d: %s\n", __LINE__, #c); exit(1); } } while (0)

extern int nv_window_pref_nintendo_layout(void);
void nv2a_dk_menu_draw(void);

/* ---- the pad ---- */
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
const char *SDL_GetError(void) { return ""; }
Uint32 SDL_GetTicks(void) { return g_ms; }

/* A seat pressed (travel 32767) or let go, by PAD_SRC_*. */
static const SDL_GameControllerButton k_btn[PAD_SRC_COUNT] = {
    SDL_CONTROLLER_BUTTON_MAX, SDL_CONTROLLER_BUTTON_A, SDL_CONTROLLER_BUTTON_B, SDL_CONTROLLER_BUTTON_X,
    SDL_CONTROLLER_BUTTON_Y, SDL_CONTROLLER_BUTTON_LEFTSHOULDER, SDL_CONTROLLER_BUTTON_RIGHTSHOULDER,
    SDL_CONTROLLER_BUTTON_MAX, SDL_CONTROLLER_BUTTON_MAX, SDL_CONTROLLER_BUTTON_LEFTSTICK,
    SDL_CONTROLLER_BUTTON_RIGHTSTICK, SDL_CONTROLLER_BUTTON_START };
static void set(int src, int travel)
{
    if (src == PAD_SRC_L2) g_pad.a[SDL_CONTROLLER_AXIS_TRIGGERLEFT] = (Sint16)travel;
    else if (src == PAD_SRC_R2) g_pad.a[SDL_CONTROLLER_AXIS_TRIGGERRIGHT] = (Sint16)travel;
    else g_pad.b[k_btn[src]] = travel != 0;
}

/* The debug server's presses (libnx bits), off unless a case sets them. */
static uint64_t g_inject;
int jsrf_debug_input(uint64_t *buttons, int32_t sticks[4])
{ (void)sticks; *buttons = g_inject; return g_inject != 0; }

/* ---- the front-end's stand-in: what the menu would have been handed ---- */
static uint32_t g_menu_keys;
void dk_imgui_menu_frame(uint32_t buttons, int w, int h) { (void)w; (void)h; g_menu_keys = buttons; }
void dk_imgui_overlay_frame(int w, int h) { (void)w; (void)h; }

static XBOX_INPUT_STATE g_st;
static void poll(void)
{
    g_ms += 16;
    CHECK(xbox_InputGetState(0, &g_st) == 0);
    nv2a_dk_menu_draw();
}
static void press_release(int src) { set(src, 32767); poll(); poll(); set(src, 0); poll(); }
static void minus(void)
{ g_pad.b[SDL_CONTROLLER_BUTTON_BACK] = 1; poll(); g_pad.b[SDL_CONTROLLER_BUTTON_BACK] = 0; poll(); }

static const DkRow *bind_row(int act)
{
    int n, p, i;
    const DkPage *pg = dk_menu_pages(&n);
    for (p = 0; p < n; p++)
        for (i = 0; i < pg[p].nrows; i++)
            if (pg[p].rows[i].kind == DK_R_BIND && pg[p].rows[i].arg == act) return &pg[p].rows[i];
    CHECK(!"no such row");
    return NULL;
}
static void run_button(const char *label)
{
    int n, p, i;
    const DkPage *pg = dk_menu_pages(&n);
    for (p = 0; p < n; p++)
        for (i = 0; i < pg[p].nrows; i++)
            if (!strcmp(pg[p].rows[i].label, label)) { pg[p].rows[i].run(0); return; }
    CHECK(!"no such button row");
}
/* Answer a row's prompt with a seat, as the front-end would. */
static void answer(int act, int slot, int src)
{
    dk_menu_bind_start(bind_row(act), slot);
    CHECK(dk_menu_modal_action() == DK_ACT_BIND);
    poll();
    press_release(src);
    CHECK(dk_menu_bind_poll() == 1);
    CHECK(dk_menu_modal_action() == DK_ACT_NONE);
}

/* The settings file's pad_map line, or "" */
static const char *saved(void)
{
    static char line[512];
    FILE *f = fopen(getenv("JSRF_SETTINGS_FILE"), "r");
    int found = 0;
    while (f && fgets(line, sizeof line, f)) if (!strncmp(line, "pad_map=", 8)) { found = 1; break; }
    if (f) fclose(f);
    if (!found) return "";
    line[strcspn(line, "\n")] = 0;
    return line + 8;
}
static void set_layout(int on)
{
    int n, p, i;
    const DkPage *pg = dk_menu_pages(&n);
    for (p = 0; p < n; p++)
        for (i = 0; i < pg[p].nrows; i++)
            if (!strncmp(pg[p].rows[i].label, "NINTENDO LAYOUT", 15)) pg[p].rows[i].set(0, on);
    CHECK(nv_window_pref_nintendo_layout() == on);
}

/* What the input layer did before it had a map, written out from the
 * mapping it replaced: the yardstick for "nobody's controls changed". */
static void before(int layout, WORD *w, BYTE an[8])
{
    const uint8_t *b = g_pad.b;
    *w = 0;
    if (b[SDL_CONTROLLER_BUTTON_START]) *w |= XBOX_GAMEPAD_START;
    if (b[SDL_CONTROLLER_BUTTON_LEFTSTICK]) *w |= XBOX_GAMEPAD_LEFT_THUMB;
    if (b[SDL_CONTROLLER_BUTTON_RIGHTSTICK]) *w |= XBOX_GAMEPAD_RIGHT_THUMB;
    an[0] = b[layout ? SDL_CONTROLLER_BUTTON_B : SDL_CONTROLLER_BUTTON_A] ? 255 : 0;
    an[1] = b[layout ? SDL_CONTROLLER_BUTTON_A : SDL_CONTROLLER_BUTTON_B] ? 255 : 0;
    an[2] = b[layout ? SDL_CONTROLLER_BUTTON_Y : SDL_CONTROLLER_BUTTON_X] ? 255 : 0;
    an[3] = b[layout ? SDL_CONTROLLER_BUTTON_X : SDL_CONTROLLER_BUTTON_Y] ? 255 : 0;
    an[4] = b[SDL_CONTROLLER_BUTTON_LEFTSHOULDER] ? 255 : 0;
    an[5] = b[SDL_CONTROLLER_BUTTON_RIGHTSHOULDER] ? 255 : 0;
    an[6] = (BYTE)(g_pad.a[SDL_CONTROLLER_AXIS_TRIGGERLEFT] >> 7);
    an[7] = (BYTE)(g_pad.a[SDL_CONTROLLER_AXIS_TRIGGERRIGHT] >> 7);
}

static void t_plain(void)
{
    static const int travel[] = { 0, 1, 127, 128, 3840, 3968, 16384, 32767 };
    int layout, m, l, r, s, n = 0;
    WORD w;
    BYTE an[8];
    for (layout = 0; layout < 2; layout++) {
        set_layout(layout);
        for (m = 0; m < 512; m++)
            for (l = 0; l < 8; l++)
                for (r = 0; r < 8; r++, n++) {
                    int bit = 0;
                    for (s = 1; s < PAD_SRC_COUNT; s++)
                        if (s != PAD_SRC_L2 && s != PAD_SRC_R2) set(s, m >> bit++ & 1);
                    set(PAD_SRC_L2, travel[l]);
                    set(PAD_SRC_R2, travel[r]);
                    CHECK(xbox_InputGetState(0, &g_st) == 0);
                    before(layout, &w, an);
                    CHECK(g_st.Gamepad.wButtons == w);
                    CHECK(!memcmp(g_st.Gamepad.bAnalogButtons, an, 8));
                }
    }
    memset(&g_pad, 0, sizeof g_pad);
    set_layout(0);
    /* The debug server's A, B, X, Y, ZR and + by printed name. */
    g_inject = 1; poll(); CHECK(g_st.Gamepad.bAnalogButtons[XBOX_BUTTON_B] == 255);
    g_inject = 2; poll(); CHECK(g_st.Gamepad.bAnalogButtons[XBOX_BUTTON_A] == 255);
    g_inject = 4; poll(); CHECK(g_st.Gamepad.bAnalogButtons[XBOX_BUTTON_Y] == 255);
    g_inject = 8; poll(); CHECK(g_st.Gamepad.bAnalogButtons[XBOX_BUTTON_X] == 255);
    g_inject = 1u << 9; poll(); CHECK(g_st.Gamepad.bAnalogButtons[XBOX_BUTTON_RTRIGGER] == 255);
    g_inject = 1u << 10; poll(); CHECK(g_st.Gamepad.wButtons == XBOX_GAMEPAD_START);
    g_inject = 1; set_layout(1); poll(); CHECK(g_st.Gamepad.bAnalogButtons[XBOX_BUTTON_A] == 255);
    CHECK(!saved()[0]);
    fprintf(stderr, "plain: %d pad states read as they did before the map\n", n);
}

static void check_rules(const PadMap *m)
{
    uint32_t used = 0;
    int a, k;
    for (a = 0; a < PAD_ACT_COUNT; a++) {
        CHECK(m->src[a][0] || (pad_act_optional(a) && !m->src[a][1]));
        for (k = 0; k < 2; k++) {
            int s = m->src[a][k];
            CHECK(s < PAD_SRC_COUNT);
            CHECK(!s || !(used & (1u << s)));
            if (s) used |= 1u << s;
        }
    }
}

static void t_rules(void)
{
    PadMap m, was, back;
    char txt[160], junk[161];
    int i, k, seen[6] = { 0 };
    srand(7);
    pad_map_default(&m);
    for (i = 0; i < 200000; i++) {
        int act = rand() % PAD_ACT_COUNT, slot = rand() % 2, src = 1 + rand() % (PAD_SRC_COUNT - 1), other, did;
        int had2 = m.src[act][1] != 0;
        was = m;
        did = pad_map_bind(&m, act, slot, src, &other);
        seen[did]++;
        check_rules(&m);
        if (did == PAD_BIND_KEPT || did == PAD_BIND_REFUSED) CHECK(!memcmp(&m, &was, sizeof m));
        else if (did == PAD_BIND_CLEARED) CHECK((had2 || pad_act_optional(act)) && pad_map_find(&m, src, NULL) < 0);
        else CHECK(pad_map_find(&m, src, NULL) == act);
        if (did == PAD_BIND_SWAPPED) {
            /* the other job kept as many buttons as it had */
            CHECK(other >= 0 && !m.src[other][1] == !was.src[other][1]);
        }
        pad_map_format(&m, txt, sizeof txt);
        CHECK(strlen(txt) < sizeof txt - 1);
        pad_map_parse(&back, txt);
        CHECK(!memcmp(&m, &back, sizeof m));
    }
    for (i = 0; i < 6; i++) CHECK(seen[i] > 100);
    /* Lines a person, or a bad card, could leave. */
    for (i = 0; i < 200000; i++) {
        static const char *const bits[] = { "jump", "dash", "spray", "pause", ":", ":", "+", ",", ",", "south",
                                            "east", "r1", "r2", "start", "l3", "nonsense", " ", "=" };
        int n = rand() % 24;
        junk[0] = 0;
        for (k = 0; k < n; k++) if (strlen(junk) < 140) strcat(junk, bits[rand() % 18]);
        pad_map_parse(&m, junk);
        check_rules(&m);
    }
    pad_map_parse(&m, "spray:r1+r2,jump:banana\n");
    CHECK(m.src[PAD_ACT_SPRAY][0] == PAD_SRC_R1 && m.src[PAD_ACT_SPRAY][1] == PAD_SRC_R2);
    CHECK(m.src[PAD_ACT_JUMP][0] == PAD_SRC_SOUTH);
    fprintf(stderr, "rules: every job keeps a button and no button does two\n");
}

static void t_menu(void)
{
    int i;
    minus();
    CHECK(xbox_MenuIsOpen() == 1);

    /* The A press that opens the prompt is not its answer. */
    set(PAD_SRC_EAST, 1);
    poll();
    CHECK(g_menu_keys == DK_MENU_SELECT);
    dk_menu_bind_start(bind_row(PAD_ACT_SPRAY), 0);
    for (i = 0; i < 30; i++) { poll(); CHECK(!g_menu_keys); CHECK(!dk_menu_bind_poll()); }
    set(PAD_SRC_EAST, 0);
    poll();
    CHECK(!dk_menu_bind_poll());
    /* R answers, and the menu never hears it, held or not. */
    set(PAD_SRC_R1, 1);
    poll();
    CHECK(dk_menu_bind_poll() == 1);
    for (i = 0; i < 30; i++) { poll(); CHECK(!g_menu_keys); }
    set(PAD_SRC_R1, 0);
    poll();
    CHECK(!strcmp(saved(), "jump:south,dash:east,trick:west,turn:north,camera:l2,spray:r1,pause:start"));
    CHECK(strstr(bind_row(PAD_ACT_SPRAY)->tip, "R is now on SPRAY / TALK."));
    press_release(PAD_SRC_R1);
    CHECK(xbox_MenuIsOpen() == 1);

    /* A second button, kept beside the first. */
    answer(PAD_ACT_SPRAY, 1, PAD_SRC_R2);
    CHECK(dk_menu_bind_src(PAD_ACT_SPRAY, 0) == PAD_SRC_R1 && dk_menu_bind_src(PAD_ACT_SPRAY, 1) == PAD_SRC_R2);
    /* Trading: jump takes A from boost dash, which gets B. */
    answer(PAD_ACT_JUMP, 0, PAD_SRC_EAST);
    CHECK(dk_menu_bind_src(PAD_ACT_DASH, 0) == PAD_SRC_SOUTH);
    CHECK(strstr(bind_row(PAD_ACT_JUMP)->tip, "A is now on JUMP. BOOST DASH was using it, so it has B instead."));

    /* Minus calls the prompt off and leaves the menu open. */
    dk_menu_bind_start(bind_row(PAD_ACT_JUMP), 0);
    poll();
    minus();
    CHECK(dk_menu_bind_poll() == 1);
    CHECK(xbox_MenuIsOpen() == 1);
    CHECK(dk_menu_bind_src(PAD_ACT_JUMP, 0) == PAD_SRC_EAST);
    /* So does ten seconds of nothing. */
    dk_menu_bind_start(bind_row(PAD_ACT_JUMP), 0);
    for (i = 0; i < 620; i++) { poll(); CHECK(!dk_menu_bind_poll()); }
    CHECK(dk_menu_bind_left() == 1);
    for (i = 0; i < 10; i++) poll();
    CHECK(dk_menu_bind_poll() == 1);
    CHECK(dk_menu_bind_src(PAD_ACT_JUMP, 0) == PAD_SRC_EAST);

    /* Out to the game: the map applies at once. */
    minus();
    CHECK(xbox_MenuIsOpen() == 0);
    set(PAD_SRC_R1, 1); poll();
    CHECK(g_st.Gamepad.bAnalogButtons[XBOX_BUTTON_RTRIGGER] == 255);
    CHECK(g_st.Gamepad.bAnalogButtons[XBOX_BUTTON_WHITE] == 0);
    set(PAD_SRC_R1, 0);
    set(PAD_SRC_R2, 9000); poll();
    CHECK(g_st.Gamepad.bAnalogButtons[XBOX_BUTTON_RTRIGGER] == 9000 >> 7);
    set(PAD_SRC_R2, 0);
    set(PAD_SRC_EAST, 1); poll();
    CHECK(g_st.Gamepad.bAnalogButtons[XBOX_BUTTON_A] == 255 && !g_st.Gamepad.bAnalogButtons[XBOX_BUTTON_B]);
    set(PAD_SRC_EAST, 0);
    fprintf(stderr, "menu: press to bind, trade, cancel and time out\n");
}

/* The same settings file, a new run. */
static void t_restart(void)
{
    CHECK(saved()[0]);
    set(PAD_SRC_EAST, 1); poll();
    CHECK(g_st.Gamepad.bAnalogButtons[XBOX_BUTTON_A] == 255);
    set(PAD_SRC_EAST, 0);
    set(PAD_SRC_R1, 1); poll();
    CHECK(g_st.Gamepad.bAnalogButtons[XBOX_BUTTON_RTRIGGER] == 255);
    set(PAD_SRC_R1, 0);
    /* The Nintendo layout swaps the pair whatever it does: jump was on the
     * right face button, and is on the bottom one now. */
    minus();
    set_layout(1);
    CHECK(dk_menu_bind_src(PAD_ACT_JUMP, 0) == PAD_SRC_SOUTH);
    /* A bind made with it on lands on the button that was pressed. */
    answer(PAD_ACT_TRICK, 0, PAD_SRC_SOUTH);
    CHECK(dk_menu_bind_src(PAD_ACT_TRICK, 0) == PAD_SRC_SOUTH);
    minus();
    set(PAD_SRC_SOUTH, 1); poll();
    CHECK(g_st.Gamepad.bAnalogButtons[XBOX_BUTTON_X] == 255 && !g_st.Gamepad.bAnalogButtons[XBOX_BUTTON_A]);
    set(PAD_SRC_SOUTH, 0);
    minus();
    set_layout(0);
    run_button("RESET BUTTONS");
    CHECK(dk_menu_modal_action() == DK_ACT_RESET_BUTTONS);
    dk_menu_modal_confirm();
    CHECK(!saved()[0]);
    CHECK(dk_menu_bind_src(PAD_ACT_JUMP, 0) == PAD_SRC_SOUTH && !dk_menu_bind_src(PAD_ACT_SPRAY, 1));
    answer(PAD_ACT_JUMP, 1, PAD_SRC_L1);
    CHECK(saved()[0]);
    run_button("RESET ALL SETTINGS");
    dk_menu_modal_confirm();
    CHECK(!saved()[0]);
    fprintf(stderr, "restart: the map is read back, turned by the layout, and reset\n");
}

/* Encore's own job: no button until it is given one, one press one ask, and
 * the game never told. */
extern int g_skater_asked;
static void skater_press(int src, int asks)
{
    int i, was = g_skater_asked;
    set(src, 32767);
    for (i = 0; i < 20; i++) {
        poll();
        CHECK(!g_st.Gamepad.wButtons);
        CHECK(!asks || !memcmp(g_st.Gamepad.bAnalogButtons, "\0\0\0\0\0\0\0", 8));
    }
    set(src, 0); poll();
    CHECK(g_skater_asked == was + asks);
}
static void t_skater(void)
{
    skater_press(PAD_SRC_L1, 0);
    minus();
    answer(PAD_ACT_SKATER, 1, PAD_SRC_L1);        /* the first place fills first */
    CHECK(dk_menu_bind_src(PAD_ACT_SKATER, 0) == PAD_SRC_L1 && !dk_menu_bind_src(PAD_ACT_SKATER, 1));
    CHECK(!strcmp(saved(), "jump:south,dash:east,trick:west,turn:north,camera:l2,spray:r2,pause:start,skater:l1"));
    press_release(PAD_SRC_L1);
    CHECK(!g_skater_asked);                       /* L turns the menu's pages there */
    minus();
    skater_press(PAD_SRC_L1, 1);
    skater_press(PAD_SRC_L1, 1);
    minus();
    answer(PAD_ACT_JUMP, 0, PAD_SRC_L1);          /* taken, and A isn't handed over for it */
    CHECK(strstr(bind_row(PAD_ACT_JUMP)->tip, "L is now on JUMP. CHANGE SKATER has no button now."));
    CHECK(!dk_menu_bind_src(PAD_ACT_SKATER, 0));
    CHECK(!strcmp(saved(), "jump:l1,dash:east,trick:west,turn:north,camera:l2,spray:r2,pause:start"));
    answer(PAD_ACT_SKATER, 0, PAD_SRC_START);     /* pause's only one stays */
    CHECK(!dk_menu_bind_src(PAD_ACT_SKATER, 0) && dk_menu_bind_src(PAD_ACT_PAUSE, 0) == PAD_SRC_START);
    answer(PAD_ACT_SKATER, 0, PAD_SRC_R1);
    answer(PAD_ACT_SKATER, 0, PAD_SRC_R1);        /* its own again: off */
    CHECK(!dk_menu_bind_src(PAD_ACT_SKATER, 0));
    minus();
    skater_press(PAD_SRC_R1, 0);
    CHECK(g_skater_asked == 2);
    fprintf(stderr, "skater: no button at first, one ask a press, off again\n");
}

/* Whatever is bound, Minus opens the menu, the pad moves it, and RESET
 * BUTTONS can be reached. */
static void t_escape(void)
{
    int i;
    srand(11);
    minus();
    for (i = 0; i < 400; i++) {
        uint32_t want;
        answer(rand() % PAD_ACT_COUNT, rand() % 2, 1 + rand() % (PAD_SRC_COUNT - 1));
        if (i % 5 == 0) set_layout(rand() % 2);
        CHECK(xbox_MenuIsOpen() == 1);
        set(PAD_SRC_EAST, 1); g_pad.b[SDL_CONTROLLER_BUTTON_DPAD_DOWN] = 1; poll();
        want = DK_MENU_SELECT | DK_MENU_DOWN;
        CHECK(g_menu_keys == want);
        set(PAD_SRC_EAST, 0); g_pad.b[SDL_CONTROLLER_BUTTON_DPAD_DOWN] = 0; poll();
        minus(); CHECK(xbox_MenuIsOpen() == 0);
        /* the game's own menus: a confirm and a back that differ */
        {
            int s, ok = 0, back = 0;
            for (s = 1; s < PAD_SRC_COUNT; s++) {
                set(s, 32767); poll(); set(s, 0);
                CHECK(!(g_st.Gamepad.bAnalogButtons[0] && g_st.Gamepad.bAnalogButtons[1]));
                ok |= g_st.Gamepad.bAnalogButtons[0]; back |= g_st.Gamepad.bAnalogButtons[1];
            }
            CHECK(ok && back);
        }
        minus(); CHECK(xbox_MenuIsOpen() == 1);
    }
    fprintf(stderr, "escape: 400 random maps, the menus stayed in reach\n");
}

int main(int argc, char **argv)
{
    static const struct { const char *name; void (*run)(void); } k[] = {
        { "plain", t_plain }, { "rules", t_rules }, { "menu", t_menu }, { "restart", t_restart },
        { "skater", t_skater }, { "escape", t_escape } };
    size_t i;
    xbox_InputInit();
    for (i = 0; argc > 1 && i < sizeof k / sizeof k[0]; i++)
        if (!strcmp(argv[1], k[i].name)) { k[i].run(); return 0; }
    return 2;
}
