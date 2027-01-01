/* nv2a_dk_menu_state.h -- the settings menu's data model, shared by
 * the menu core (nv2a_dk_menu.c: settings storage, the row tables,
 * modal actions, the cheat / music / map state machines) and its
 * ImGui front-end (nv2a_dk_menu_imgui.cpp).
 *
 * The front-end owns no settings state of its own. It renders these
 * rows, calls their get/set, and asks the core to move pages and
 * resolve modals, so the behaviours the menu has always had -- music
 * picks staged until the list confirms them, map jumps behind a
 * confirmation, the cheat warning gate on the Cheats page, teleport
 * coordinates seeded from where the player stands -- stay the core's,
 * unchanged. State the front-end needs once a frame (page, modal,
 * shared availability) is sampled through here, once, not per row. */
#ifndef NV2A_DK_MENU_STATE_H
#define NV2A_DK_MENU_STATE_H

#include <stdint.h>
#include <stddef.h>
#include "dk_phone_tag.h"   /* PhTag's picture kinds, for the choice previews */

#ifdef __cplusplus
extern "C" {
#endif

/* Row kinds. */
enum { DK_R_SECTION, DK_R_INFO, DK_R_CHECK, DK_R_CHOICE, DK_R_BUTTON, DK_R_SLIDER, DK_R_BIND };

typedef struct {
    const char *label;
    int kind;
    const char *tip;
    intptr_t arg;
    int  (*enabled)(intptr_t);
    int  (*get)(intptr_t);
    void (*set)(intptr_t, int);
    const char **choices;
    int nchoices;
    const char *(*value)(intptr_t, char *buf, size_t n);
    float (*getf)(intptr_t);
    void (*setf)(intptr_t, float);
    void (*run)(intptr_t);
    unsigned flags;  /* explicit row metadata (DK_ROW_F_*), never inferred from prose */
} DkRow;
typedef struct { const char *name; const DkRow *rows; int nrows; } DkPage;

/* Modal actions. */
enum { DK_ACT_NONE, DK_ACT_CHEAT_WARNING, DK_ACT_MAP_JUMP, DK_ACT_REDIRECT,
       DK_ACT_REBUILD_PACK, DK_ACT_WARNINGS_OFF, DK_ACT_RESET_ALL,
       DK_ACT_RESTART_TITLE, DK_ACT_NOTICE, DK_ACT_RESET_BUTTONS, DK_ACT_BIND,
       DK_ACT_GRFI_REMOVE, DK_ACT_TRACK_REMOVE, DK_ACT_GRFI_CHANGE };

/* Row flavour flags (dk_menu_row_flags). */
enum {
    DK_ROW_F_MUSIC  = 1u << 0,  /* left/right stage a pick; only the list commits */
    DK_ROW_F_TRACK  = 1u << 3,  /* the Music page's track row: same staging, its own stage */
    DK_ROW_F_CUSTOM = 1u << 4,  /* the Music page's custom-track row: same staging, its own stage */
    DK_ROW_F_DISTRICT = 1u << 5,  /* the Music page's district rows: same staging, a stage per row */
    DK_ROW_F_MAP    = 1u << 1,  /* a district jump: picked from the list, never cycled into */
    DK_ROW_F_TPGATE = 1u << 2,  /* enabled() is the teleport-ready query, shared by its rows */
    DK_ROW_F_NEXTSTART = 1u << 6,  /* takes hold from the next start; on a SECTION it covers its rows */
    DK_ROW_F_TRKRM  = 1u << 7,  /* the Music page's remove-track row: staged like CUSTOM, its own stage */
    DK_ROW_F_NOWRAP = 1u << 8,  /* left/right stop at the ends instead of wrapping (the volume rows) */
    DK_ROW_F_SUB    = 1u << 9,  /* a setting of the row above it: drawn indented under it (RANDOM GRAFFITI's POOL) */
};

const DkPage *dk_menu_pages(int *count);
int  dk_menu_page(void);
int  dk_menu_ach_page(void);
void dk_menu_ach_set_ready(int on);     /* the renderer: is there a card to open */
int  dk_menu_ach_open_take(void);       /* 1 once after OPEN THE MIXTAPE */
void dk_menu_set_page(int p);
unsigned dk_menu_open_serial(void);
int  dk_menu_focus_row(void);          /* the page's remembered focus row */
void dk_menu_set_focus_row(int row);
int  dk_menu_row_nchoices(const DkRow *r);
unsigned dk_menu_row_flags(const DkRow *r);
/* The text a CHOICE row's closed chip shows, when the row's own
 * choices[cur] is not a state worth naming (CHANGE GRAFFITI's chip
 * named whichever size sat at its pick index). Returns 1 and fills
 * buf when the row overrides it; 0 leaves the front-end to its
 * usual choices[get()]. */
int  dk_menu_row_closed_value(const DkRow *r, char *buf, size_t n);
/* A choice list item's picture, the Encore Phone's arrangement
 * carried to the overlay: the GRAFFITI page's two lists show the
 * design they are talking about. CHANGE GRAFFITI's sizes step
 * shows the design now on the focused size (PH_TAG_ROW); its
 * designs step shows the focused design itself (PH_TAG_BIG);
 * REMOVE IMPORTED TAG shows the focused tag (PH_TAG_BIG).
 * Returns 0 when the row's list carries no pictures. Otherwise
 * out->state is DK_PREVIEW_READY (px holds w x h premultiplied
 * RGBA) or DK_PREVIEW_WAIT -- still being read, or there is none
 * to read: the front-end reserves room_h and draws nothing, never
 * a stand-in. room_w/room_h are the strip to reserve either way,
 * so the list never jumps when a picture lands. */
enum { DK_PREVIEW_WAIT, DK_PREVIEW_READY };
typedef struct {
    int state;
    int pic;                    /* PH_TAG_ROW or PH_TAG_BIG */
    const uint8_t *px;          /* READY only: w * h * 4 bytes */
    int w, h;                   /* the picture's own size */
    int room_w, room_h;         /* the strip to reserve */
    int solid;                  /* how much of the canvas is covered, percent */
} DkPreview;
int  dk_menu_choice_preview(const DkRow *r, int idx, DkPreview *out);
int  dk_menu_tp_ready(void);
int  dk_menu_map_avail(void);
int  dk_menu_music_stage(void);
void dk_menu_music_stage_step(const DkRow *r, int d);
int  dk_menu_track_stage(void);
void dk_menu_track_stage_step(const DkRow *r, int d);
int  dk_menu_custom_stage(void);
void dk_menu_custom_stage_step(const DkRow *r, int d);
int  dk_menu_trkrm_stage(void);
void dk_menu_trkrm_stage_step(const DkRow *r, int d);
int  dk_menu_district_stage(const DkRow *r);
void dk_menu_district_stage_step(const DkRow *r, int d);
unsigned dk_menu_nowplaying_poll(char *artist, size_t an, char *title, size_t tn);
/* 1 when the Deck HUD tape label shows the track playing (TAPE LABEL row) */
int dk_menu_tape_track(void);
/* 1 while the White button's HUD hide (item 39) is on: the front-end
 * draws no host HUD. The engine owns the flag. */
int dk_menu_hud_hidden(void);
/* 1 when the Deck HUD shows where you are, bottom left (LOCATION row) */
int dk_menu_hud_location(void);
/* 1 when the Deck HUD shows the mission's line above it (SHOW MISSION row) */
int dk_menu_hud_mission(void);
/* LOADING SCREEN and PAUSE SCREEN on ENCORE, with the Deck. */
int dk_menu_page_loading(void);
int dk_menu_page_pause(void);
int dk_menu_page_brief(void);
int dk_menu_page_garage(void);
/* SPLIT SCREEN HUD on ENCORE, with the Deck. */
int dk_menu_split_hud(void);
/* SPLIT SCREEN LAYOUT on STACKED, whatever the HUD. */
int dk_menu_split_stacked(void);
/* The BUTTONS rows (DK_R_BIND; arg is the job, slot 0 or 1). src is a
 * PAD_SRC_* seat, already turned for the Nintendo layout, so it is the
 * button to show. start opens the DK_ACT_BIND prompt; the front-end calls
 * poll once a frame while it is up, and poll puts the answer in the map and
 * shuts it, returning 1. left is the whole seconds until it gives up. */
int  dk_menu_bind_src(intptr_t act, int slot);
const char *dk_menu_bind_name(int src);
void dk_menu_bind_start(const DkRow *r, int slot);
int  dk_menu_bind_poll(void);
int  dk_menu_bind_left(void);
int  dk_menu_modal_action(void);
const char *dk_menu_modal_title(void);
const char *dk_menu_modal_body(void);
/* What a DK_R_INFO row's value() is given to write into. */
#define DK_INFO_MAX 2048
void dk_menu_modal_confirm(void);
void dk_menu_modal_cancel(void);
/* The menu look the Display page's MENU LOOK row picks: 0 CLASSIC,
 * 1 GRAFFITI. Cheap (one getenv), sampled once a frame. */
int  dk_menu_look(void);

/* The ImGui front-end's one frame: consume the latched pad bitmask
 * (DK_MENU_* bits, nv2a_dk_menu.h), build the menu and record it
 * into the renderer's command buffer. Renderer thread, called from
 * nv2a_dk_menu_draw() while the menu is open. */
void dk_imgui_menu_frame(uint32_t buttons, int fb_w, int fb_h);
void dk_imgui_menu_back(void);

/* The NOW PLAYING banner's frame, for when the menu is shut: runs
 * a front-end frame holding only the banner. Self-gating: with no
 * banner live it returns before any ImGui frame begins. Renderer
 * thread, called from nv2a_dk_menu_draw() while the menu is closed. */
void dk_imgui_overlay_frame(int fb_w, int fb_h);

/* Pay the front-end's one-time init (ImGui context, the shared
 * font, the backend's shaders and descriptors) ahead of the first
 * open: the renderer calls this once, on its first present, so the
 * cost lands on the loading screen instead of mid-game at the
 * first open. A no-op once the front-end is up (the same
 * g_init/g_broken guard the frame path uses). Renderer thread. */
void dk_imgui_menu_warm(void);

/* Whether the host HUD can draw: the front-end's one-time init
 * has run (warmed at the first present, or by the first open) and
 * it is not broken. The port's HUD catch (port/recomp_manual.c)
 * leaves the game's own pieces alone only while this holds, so a
 * front-end that warms late never leaves the screen with no HUD
 * at all. Renderer thread. */
int dk_imgui_overlay_ready(void);

#ifdef __cplusplus
}
#endif

#endif /* NV2A_DK_MENU_STATE_H */
