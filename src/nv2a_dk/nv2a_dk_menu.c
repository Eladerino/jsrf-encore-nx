/* nv2a_dk_menu.c -- the settings menu's core for the Deko3D build.
 *
 * This file is the menu's working half: the settings store (the file
 * beside options.txt, and options.txt itself where a launcher option
 * stands over the file), the row tables whose get/set are views of
 * those settings and of the engine's own state, the modal actions,
 * and the cheat / music / map state machines. Following the house
 * format in docs/menu-format.md: the same pages and the same rows
 * the GL menu has, over the same stored settings.
 *
 * The front-end is Dear ImGui (nv2a_dk_menu_imgui.cpp, rendered by
 * nv2a_dk_imgui_dk.cpp inside present()) -- the hand-drawn front-end
 * this file used to carry was retired with its renderer machinery;
 * nv2a_dk_menu_state.h is the contract between the two halves. The
 * core owns the state; the front-end renders it and calls back
 * through the dk_menu_* accessors at the bottom of this file.
 *
 * The pad arrives on the game's input thread (nv2a_dk_menu_input,
 * from xinput_device.c) and is latched; the front-end consumes the
 * latch on the renderer thread, so row changes happen there now.
 * Renderer-owned changes (scale, the frame counter, the music mix)
 * still cross through dk_ui_request_* and are applied by the
 * renderer at the next present. Everything else the rows touch is
 * atomic or volatile state owned by the engine pieces themselves,
 * exactly as the GL menu's rows are.
 */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <math.h>
#include <time.h>
#include <dirent.h>   /* the custom-track folder scan */
#include <pthread.h>  /* one writer at a time for the settings files */

#include "nv2a_dk_menu.h"
#include "nv2a_dk_ui.h"
#include "nv2a_dk_menu_state.h"
#include "dk_phone.h"
#include "../../port/phone_tags.h" /* the designs' pictures for the phone */
#include "../jsrf_maps.h"
#include "../../port/cheats.h"   /* Cheats batch 1: the slot record and its gates */
#include "../input/pad_remap.h"
#include "../../port/menu_pause.h" /* D1: the hold's runtime (kernel_bridge.c) */
#include "../../port/save_protect.h" /* item 17: PROTECT SAVE AFTER A JUMP's runtime (kernel_file.c) */
#include "../../port/audio_gain.h" /* D5: the gain stage's runtime (apu_core.c) */
#include "../../port/switch/jsrf_pgo.h" /* GEN PGO: the RECORD PGO PROFILE row's runtime */
#include "../../port/voice_fix.h"  /* D3: the voice fix's runtime (recomp_manual.c) */
#include "../../port/shuffle_pool.h" /* item 39, cross-pool: the shuffle pick's pool draw */
#include "../../port/stick_feel.h" /* D2: the stick shaping's runtime (xinput_device.c) */
#include "../../port/safe_write.h"  /* D6 rework: safe settings writes */
#include "../../port/settings_presets.h" /* the DISPLAY page's PRESETS rows */
#include "../platform/encore_env.h" /* item 15: run-time writes go through the overlay, never setenv */

/* The engine pieces the rows drive. */
extern int  recomp_cheat_infinite_cans_state(void);
extern int  recomp_skater_change_ready(void);
extern void recomp_skater_change_request(void);
extern int  recomp_skater_count(void);
extern const char *recomp_skater_name(int i);
extern int  recomp_skater_now(void);
extern void recomp_skater_pick(int i);
extern int  recomp_grfi_change_design_key(int cls, int idx, PhoneTagKey *k);
extern int  phone_map_state(void);              /* port/phone_map.h */
extern int  phone_map_garage(void);
__attribute__((weak)) extern float dk_phone_place_now(void);   /* dk_phone_imgui.cpp */
extern const PhMap *phone_map_get(void);
extern int  phone_map_marks_get(PhMarks *k);
extern void recomp_cheat_infinite_cans_toggle(void);
extern void recomp_cheat_refill_cans(void);
extern int  recomp_cheat_no_damage_state(void);          /* Cheats batch 1 */
extern void recomp_cheat_no_damage_toggle(void);
extern int  recomp_cheat_stage_unlock_state(void);
extern void recomp_cheat_stage_unlock_toggle(void);
extern int  recomp_cheat_save_blocked(void);
extern void recomp_cheat_restart_request(void);
extern void recomp_cheat_full_health(void);
extern void recomp_cheat_full_cans(void);
extern int  recomp_cheat_player_pose(float xyz[3], int32_t *yaw, uint32_t *stage);
extern void recomp_cheat_position_restore(float x, float y, float z, int32_t yaw);
extern int  xbox_current_stage(void);
extern const char *xbox_stage_name(int n);
extern int  recomp_cheat_teleport_ready(void);
extern int  recomp_cheat_teleport_position(float xyz[3]);
extern void recomp_cheat_teleport_request(float x, float y, float z);
extern int  recomp_map_jump_available(void);
extern void recomp_map_jump_request(uint32_t mission);
extern int  recomp_mission_redirect_state(void);
extern int  recomp_grfi_tag_count(void);
extern int  recomp_grfi_tag_label(int idx, char *buf, size_t n);
extern int  recomp_grfi_tag_key(int idx, PhoneTagKey *k);
extern int  recomp_grfi_tag_hash(int idx, char *buf, size_t n);
extern void recomp_grfi_remove_request(const char *hash_hex);
extern void recomp_grfi_change_seed(void);
extern int  recomp_grfi_change_ready(void);
extern int  recomp_grfi_change_size_name(int cls, char *buf, size_t n);
extern int  recomp_grfi_change_size_label(int cls, char *buf, size_t n);
extern int  recomp_grfi_change_design_count(int cls);
extern int  recomp_grfi_change_design_label(int cls, int idx, char *buf, size_t n);
extern int  recomp_grfi_change_design_current(int cls);
extern void recomp_grfi_change_request(int cls, int idx);
extern int  recomp_grfi_change_can(void);
extern int  recomp_grfi_change_result(void);
extern void recomp_grfi_change_refresh(void);
extern void recomp_mission_redirect_toggle(void);
extern int  xbox_music_mix_override(void);
extern void recomp_music_track_request(uint32_t bgm_id);
extern int  recomp_music_track_pending(void);
extern void recomp_music_restart_request(void);
extern void recomp_music_back_request(void);
extern void recomp_music_track_cancel(void);
extern uint32_t recomp_music_now_id(void);
extern int  recomp_hud_hidden(void);   /* item 39: the White button's HUD toggle, the engine's flag */
extern void recomp_custom_track_request(const char *leaf);
extern void recomp_track_remove_request(const char *leaf);
extern const char *recomp_custom_tracks_dir(void);   /* the folder: the card's on the Switch, the app's on Android */
extern int  recomp_custom_track_state(void);
extern const char *recomp_custom_track_name(void);
extern void recomp_custom_track_label(const char *leaf, char *out, size_t n);   /* the name the Deck shows for it */
extern int  recomp_district_music_get(uint32_t mission, uint32_t *id_out, char *leaf_out, size_t leaf_n);
extern void recomp_district_music_set(uint32_t mission, int kind, uint32_t id, const char *leaf);
extern void xbox_now_playing_enable(int on);
extern int  xbox_now_playing_poll(char *artist, size_t an, char *title, size_t tn, unsigned *seq_out);
extern const char *recomp_version(void);
extern int  nv2a_widescreen(void);
extern void nv2a_set_widescreen(int on);
extern int  nv2a_wide_stretch(void);
extern void nv2a_set_wide_stretch(int on);

static int cfg_get(const char *key, int def);   /* the settings file, below */

/* Widescreen choice: 0 4:3, 1 STRETCH, 2 TRUE WIDE -- and on Android
 * 3 TRUE WIDE 21:9, the GL renderer's picture 2, kept as ultrawide=1
 * in the settings file like the desktop's own choice. The Switch has
 * no such picture (its host pins 16:9) and never sees the choice.
 * The stored choice
 * can differ from the live one: a change involving TRUE WIDE applies
 * from the next start (culling, HUD scopes and texture hashes are
 * latched around it), while 4:3 and STRETCH keep their shipped live
 * behaviour. options.txt always carries the stored choice, never the
 * live state over it. */
static int s_wide_choice = -1, s_wide_live = -1;
static int wide_mode_now(void)
{
    return nv2a_widescreen() ? (nv2a_wide_stretch() ? 1 : 2) : 0;
}
static void wide_choice_init(void)
{
    if (s_wide_live < 0) {
        s_wide_live = wide_mode_now();
        s_wide_choice = s_wide_live;
#if defined(__ANDROID__)
        /* A stored 21:9 is already the live picture here: the window
         * layer started at the settings file's picture (ultrawide=). */
        if (s_wide_live == 2 && cfg_get("ultrawide", 0))
            s_wide_live = s_wide_choice = 3;
#endif
    }
}

/* ── The settings file and options.txt ───────────────────────────────
 * Faithful copies of the GL menu's three helpers (sdl_cfg_get/set and
 * switch_options_set in nv2a_gl.c), so a choice made in either build's
 * menu is stored the same way and read back by the other. The settings
 * file is the one JSRF_SETTINGS_FILE names; options.txt sits beside
 * it, and the launcher turns its lines into environment at the next
 * start, friendly names and raw RECOMP_/JSRF_ lines alike. */

static void cfg_path(char *buf, size_t n)
{
    const char *f = getenv("JSRF_SETTINGS_FILE");
    if (f && *f) { snprintf(buf, n, "%s", f); return; }
    buf[0] = 0;
}

static int cfg_get(const char *key, int def)
{
    char path[1024], line[1200];
    size_t kl = strlen(key);
    FILE *f;
    int v = def;
    cfg_path(path, sizeof path);
    /* D6 rework: a missing settings file falls back to its .bak
     * (safe_fopen_read_text logs the recovery). */
    if (!path[0] || !(f = safe_fopen_read_text(path))) return def;
    while (fgets(line, sizeof line, f))
        if (!strncmp(line, key, kl) && line[kl] == '=') v = atoi(line + kl + 1);
    fclose(f);
    return v;
}

/* Every write to the settings file and options.txt goes through here,
 * one at a time (the mutex): two writers at once (the menu on the draw
 * thread, the window layer on Android, which now writes through here
 * too) could each drop the other's line. The write itself is the D6
 * rework's: the new contents are built in memory and landed with
 * safe_write_bytes (port/safe_write.h) -- written to path.tmp,
 * flushed and synced, the previous file kept as path.bak, then
 * renamed over path -- so a crash or power loss at any step leaves a
 * whole old or whole new file, never a torn one, and never the old
 * code's window where the rename fallback removed the real file
 * before renaming again. The existing contents are read through the
 * .bak-aware reader, so a store whose file was lost still rebuilds
 * from its backup. */
static pthread_mutex_t s_file_mu = PTHREAD_MUTEX_INITIALIZER;
static void file_set_locked(const char *path, const char *key, const char *val, int drop);
static void file_set(const char *path, const char *key, const char *val, int drop)
{
    pthread_mutex_lock(&s_file_mu);
    file_set_locked(path, key, val, drop);
    pthread_mutex_unlock(&s_file_mu);
}
static void file_set_locked(const char *path, const char *key, const char *val, int drop)
{
    char line[1200];
    size_t kl = strlen(key);
    FILE *in;
    int done = 0;
    char *buf = NULL;
    size_t len = 0, cap = 0;
    if (!path[0]) return;
    if ((in = safe_fopen_read_text(path)) != NULL) {
        while (fgets(line, sizeof line, in)) {
            const char *put = line;
            char replaced[1200];
            if (!strncmp(line, key, kl) && line[kl] == '=') {
                if (done || drop) continue;
                snprintf(replaced, sizeof replaced, "%s=%s\n", key, val);
                put = replaced;
                done = 1;
            }
            {
                size_t pl = strlen(put);
                if (len + pl + 1 > cap) {
                    size_t ncap = (len + pl + 1) * 2 + 256;
                    char *nb = (char *)realloc(buf, ncap);
                    if (!nb) { free(buf); fclose(in); return; }
                    buf = nb;
                    cap = ncap;
                }
                memcpy(buf + len, put, pl);
                len += pl;
            }
        }
        if (ferror(in)) { fclose(in); free(buf); return; }   /* a read that failed partway must not be rebuilt over (Review 3) */
        fclose(in);
    }
    /* Review 3 (row 1114): a store that is there but could not be
     * read (and has no readable .bak) must not be rebuilt from
     * nothing over contents nobody saw: it is kept aside if it isn't
     * ours to read (safe_store_aside), or left as it stands. */
    if (!in && safe_store_unreadable(path) && !safe_store_aside(path)) {
        fprintf(stderr, "[SAFE] %s is there but cannot be read; leaving it as it stands\n", path);
        return;
    }
    if (!done && !drop) {
        char newline_[1200];
        snprintf(newline_, sizeof newline_, "%s=%s\n", key, val);
        if (!safe_buf_append_line(&buf, &len, &cap, newline_, strlen(newline_))) {
            free(buf);
            return;
        }
    }
    if (buf) buf[len] = 0;
    safe_write_bytes(path, buf ? buf : "", len);
    free(buf);
}

/* warn_get (the Cheats page's CHEAT WARNINGS row) is called by the
 * front-end on every frame that page is drawn, and cfg_get opens
 * and scans the settings file on every call. The value is cached
 * here instead; cfg_set drops the cache whenever the key is saved,
 * so a change still lands the moment it is made. np_get (the Music
 * page's SHOW TRACK NAMES row) and vsync_get's settings-file
 * fallback (the Display page's VSYNC row) are drawn the same way
 * and cache the same way, as does quick_get (the Controller page's
 * QUICK START row). */
static int s_warn_cache = -1;
static int s_np_cache = -1;
static int s_vsync_cache = -1;
static int s_tape_cache = -1;
static int s_loc_cache = -1, s_mis_cache = -1;
static int s_pgload_cache = -1, s_pgpause_cache = -1, s_pgbrief_cache = -1, s_pggarage_cache = -1, s_splithud_cache = -1, s_stacked_cache = -1;
static int s_phone_cache = -1, s_pshell_cache = -1, s_pcover_cache = -1, s_pcharm_cache = -1, s_psound_cache = -1, s_phome_cache = -1, s_pzoom_cache = -1;
static int s_quick_cache = -1;
static int s_pause_cache;   /* D1: defined with the pause row, below (0/1 once read; -1 = unread is set there) */
static int s_vol_cache, s_duck_cache, s_mbg_cache, s_mute_cache;   /* D5: defined with the audio rows, below */
static int s_vfix_cache;   /* D3: defined with the voice row, below */
static int s_dz_cache, s_orig_cache, s_cspd_cache, s_cix_cache, s_ciy_cache;   /* D2: defined with the stick rows, below */

static void cfg_set(const char *key, int val)
{
    char path[1024], v[16];
    cfg_path(path, sizeof path);
    snprintf(v, sizeof v, "%d", val);
    file_set(path, key, v, 0);
    if (!strcmp(key, "cheat_warnings")) s_warn_cache = -1;
    if (!strcmp(key, "now_playing")) s_np_cache = -1;
    if (!strcmp(key, "vsync")) s_vsync_cache = -1;
    if (!strcmp(key, "tape_label")) s_tape_cache = -1;
    if (!strcmp(key, "hud_location")) s_loc_cache = -1;
    if (!strcmp(key, "hud_mission")) s_mis_cache = -1;
    if (!strcmp(key, "loading_screen")) s_pgload_cache = -1;
    if (!strcmp(key, "pause_screen")) s_pgpause_cache = -1;
    if (!strcmp(key, "briefing_screen")) s_pgbrief_cache = -1;
    if (!strcmp(key, "garage_screen")) s_pggarage_cache = -1;
    if (!strcmp(key, "split_hud")) s_splithud_cache = -1;
    if (!strcmp(key, "split_layout")) s_stacked_cache = -1;
    if (!strcmp(key, "phone")) s_phone_cache = -1;
    if (!strcmp(key, "phone_shell")) s_pshell_cache = -1;
    if (!strcmp(key, "phone_cover")) s_pcover_cache = -1;
    if (!strcmp(key, "phone_charm")) s_pcharm_cache = -1;
    if (!strcmp(key, "phone_sounds")) s_psound_cache = -1;
    if (!strcmp(key, "phone_home")) s_phome_cache = -1;
    if (!strcmp(key, "phone_zoom")) s_pzoom_cache = -1;
    if (!strcmp(key, "quick_start")) s_quick_cache = -1;
    if (!strcmp(key, "menu_pause")) s_pause_cache = -1;
    if (!strcmp(key, "volume")) s_vol_cache = -1;
    if (!strcmp(key, "menu_duck")) s_duck_cache = -1;
    if (!strcmp(key, "mute_background")) s_mbg_cache = -1;
    if (!strcmp(key, "muted")) s_mute_cache = -1;
    if (!strcmp(key, "voice_fix")) s_vfix_cache = -1;
    if (!strcmp(key, "stick_deadzone")) s_dz_cache = -1;
    if (!strcmp(key, "stick_original")) s_orig_cache = -1;
    if (!strcmp(key, "cam_speed")) s_cspd_cache = -1;
    if (!strcmp(key, "cam_invert_x")) s_cix_cache = -1;
    if (!strcmp(key, "cam_invert_y")) s_ciy_cache = -1;
}

/* The engine's first-use resolution of the D rows' saved values
 * (port/lazy_cfg.h) reads the settings file through this reader, in
 * every build of this menu core. It used to sit inside the Android
 * block below, so on the Switch -- which builds this same core
 * without XBOXRECOMP_ENCORE_MENU -- the weak reference in
 * lazy_cfg.h was null and every saved D value waited for the first
 * menu open, ORIGINAL STICK at the boot-time write and a saved
 * voice-fix OFF included (Review 2 on 4de9697). */
int  encore_cfg_get(const char *key, int def);
int  encore_cfg_get(const char *key, int def) { return cfg_get(key, def); }

#if defined(XBOXRECOMP_ENCORE_MENU)
/* Android: the window layer (nv2a_gl.c) writes the settings file
 * through this, so the app has one copy of the file code and one
 * writer, and the menu's caches hear about its changes too. */
void encore_cfg_set(const char *key, int val);
static void touch_forget(void);
void encore_cfg_set(const char *key, int val) { cfg_set(key, val); touch_forget(); }
#endif

/* options.txt: the file beside the settings file. val NULL drops the
 * line (a presence switch turned off, so the launcher will not set it
 * again from the file). */
static void options_set(const char *key, const char *val)
{
    char path[1100];
    const char *sf = getenv("JSRF_SETTINGS_FILE");
    char *slash;
    if (!sf || !*sf) return;
    snprintf(path, sizeof path, "%s", sf);
    slash = strrchr(path, '/');
    if (!slash) return;
    snprintf(slash + 1, sizeof path - (size_t)(slash + 1 - path), "options.txt");
    file_set(path, key, val ? val : "", val == NULL);
    /* Widescreen/stretch merge cleanup: a JSRF_WIDE_STRETCH line left
     * in the file from before the merge is inert now (it only feeds
     * the boot-time migration), so the file's next write drops it --
     * and writes the widescreen line at the state in effect, so a
     * migrated player is never dropped back to a pillarbox by losing
     * the line that carried them. */
    if (strcmp(key, "JSRF_WIDE_STRETCH")) {
        wide_choice_init();
        file_set(path, "JSRF_WIDE_STRETCH", "", 1);
        file_set(path, "widescreen", s_wide_choice != 0 ? "1" : "0", 0);
        /* Stretch belongs to 4:3 and STRETCH alone; both TRUE WIDE
         * choices (2, and Android's 21:9 at 3) store 0, as wide_set
         * itself derives it. This line once read != 2, so a stored
         * 21:9 choice was rewritten here as stretch=1 on every
         * options.txt write -- wide_set's own stretch write
         * included -- and the next start latched JSRF_WIDE_STRETCH
         * from it and opened stretched. */
        file_set(path, "stretch", (s_wide_choice == 0 || s_wide_choice == 1) ? "1" : "0", 0);
    }
}

static void options_set_int(const char *key, int val)
{
    char v[16];
    snprintf(v, sizeof v, "%d", val);
    options_set(key, v);
}

/* A switch the engine reads from its environment, in the GL menu's
 * Developer-page shape: flipping sets the variable for this process
 * and rewrites the matching line of options.txt, which is where it
 * takes effect -- the next start, so the rows say (Restart). Presence
 * switches are unset rather than set to 0 when turned off, and their
 * line is dropped where the launcher would set it again. */
typedef struct { const char *var, *opt; int def, pres, drop; } DkSwitch;

static int switch_get(const DkSwitch *sw)
{
    const char *e = encore_env_get(sw->var);
    return e ? (sw->pres ? 1 : atoi(e) != 0) : sw->def;
}

static void switch_flip(const DkSwitch *sw)
{
    int v = !switch_get(sw);
    if (sw->pres && !v) {
        encore_env_set(sw->var, NULL);
        options_set(sw->opt, NULL);
    } else {
        char b[8];
        snprintf(b, sizeof b, "%d", v);
        encore_env_set(sw->var, sw->pres ? "1" : b);
        options_set(sw->opt, b);
    }
    fprintf(stderr, "[MENU] %s = %d, from the next start (%s in options.txt)\n",
            sw->var, v, sw->opt);
}

/* Put one switch back to a chosen state through the same flip (the
 * reset-all below rides it): a flip writes the variable and the
 * options.txt line, which is all a reset of a switch is. */
static void switch_reset(const DkSwitch *sw, int target)
{
    if (switch_get(sw) != target) switch_flip(sw);
}

/* The Developer page's engine switches: the ones shared code reads
 * (the GL-only ones -- CRC32 hashing, the widescreen FX pass, the
 * merge probe, overlap accounting, the GL shader cache, the GL
 * profiler -- are not here; a row that does nothing is worse than
 * no row. The [perf] summaries in this build's log come from the
 * platform layer's reporter thread, which runs unconditionally.) */
enum { SW_LOG, SW_SAMPLE, SW_LOGDIR, SW_SPIN, SW_FASTGPU,
       SW_CALLSNAP, SW_SEMLOG, SW_STICKBOTH,
       SW_FENCELOG, SW_WALKFIX, SW_TAILSCAN, SW_BULK, SW_NOCALL,
       SW_PBSCAN, SW_EAGER, SW_ACKPRIO, SW_FENCEMIRROR, SW_DKSERVER,
       SW_ACHIEVEMENTS, SW_SAVE_BACKUPS, SW_GRFI_REMOVE, SW_GRFI_RANDOM, SW_COUNT };
static const DkSwitch k_sw[SW_COUNT] = {
    [SW_LOG]       = { "JSRF_LOG",              "log",            1, 0, 0 },
    [SW_SAMPLE]    = { "JSRF_SAMPLE",           "sample",         0, 0, 0 },
    [SW_LOGDIR]    = { "JSRF_LOG_DIRECT",       "log_direct",     0, 0, 0 },
    [SW_SPIN]      = { "JSRF_SPIN_LOG",         "JSRF_SPIN_LOG",  0, 0, 0 },
    [SW_FASTGPU]   = { "RECOMP_NV2A_FLUSH_ACK", "fast_gpu",       0, 0, 0 },
    [SW_CALLSNAP]  = { "RECOMP_PB_CALLSNAP",    "RECOMP_PB_CALLSNAP", 1, 0, 0 },
    [SW_SEMLOG]    = { "RECOMP_PB_SEMLOG",      "RECOMP_PB_SEMLOG",   0, 1, 1 },
    [SW_STICKBOTH] = { "RECOMP_MENU_STICK_BOTH","RECOMP_MENU_STICK_BOTH", 0, 1, 1 },
    [SW_FENCELOG]  = { "JSRF_FENCE_LOG",        "JSRF_FENCE_LOG",   0, 0, 0 },
    [SW_WALKFIX]   = { "RECOMP_PB_WALKFIX",     "RECOMP_PB_WALKFIX", 1, 0, 0 },
    [SW_TAILSCAN]  = { "RECOMP_PB_TAILSCAN",    "RECOMP_PB_TAILSCAN", 1, 0, 0 },
    [SW_BULK]      = { "RECOMP_PB_BULK",        "RECOMP_PB_BULK",     1, 0, 0 },
    [SW_NOCALL]    = { "RECOMP_PB_NOCALL",      "RECOMP_PB_NOCALL",   0, 1, 1 },
    [SW_PBSCAN]    = { "RECOMP_PB_SCAN",        "RECOMP_PB_SCAN",     0, 1, 1 },
    [SW_EAGER]     = { "RECOMP_PB_EAGER",       "RECOMP_PB_EAGER",    0, 0, 0 },
    [SW_ACKPRIO]   = { "RECOMP_NV2A_ACK_PRIO",  "RECOMP_NV2A_ACK_PRIO", 1, 0, 0 },
    /* This build's fence mirror defaults off: the launcher always
     * sets RECOMP_PB_EXEC, and the reader's no-variable answer is
     * "the executor writes the real values, so do not mirror". */
    [SW_FENCEMIRROR] = { "RECOMP_FENCE_MIRROR", "RECOMP_FENCE_MIRROR", 0, 0, 0 },
    [SW_DKSERVER]  = { "JSRF_DKSERVER",         "dkserver",       0, 0, 0 },
    [SW_ACHIEVEMENTS] = { "RECOMP_ACHIEVEMENTS", "RECOMP_ACHIEVEMENTS", 0, 0, 0 },
    /* The launch-time save backups (port/save_backup.h): read by
     * jsrf_android.c at start, from this line of options.txt. On
     * the Switch the same key gates that side's own boot snapshot. */
    [SW_SAVE_BACKUPS] = { "JSRF_SAVE_BACKUPS", "save_backups", 1, 0, 0 },
    /* REMOVE IMPORTED TAG's master switch (S3, row 968): default OFF
     * in the first build that carries the redo. The engine resolves
     * the same key lazily and refuses a removal while it is off. */
    [SW_GRFI_REMOVE] = { "RECOMP_GRFI_REMOVE", "grfi_remove", 0, 0, 0 },
    /* RANDOM GRAFFITI's master switch (Phase 1, the Slot Shuffle):
     * default OFF, the feature being experimental; the engine
     * resolves the same key lazily and draws a shuffle per area
     * while it is on. */
    [SW_GRFI_RANDOM] = { "RECOMP_GRFI_RANDOM", "grfi_random", 0, 0, 0 },
};

/* The Deko3D page's own switches, all read by the renderer at start. */
enum { DK_THREAD, DK_CACHED, DK_COMPRESS, DK_HEARTBEAT, DK_COMPILE,
       DK_MIPS, DK_BORDER, DK_FOG, DK_CULL, DK_POFF, DK_LIGHTING,
       DK_TEXGEN, DK_PIXALIGN, DK_SURFALPHA, DK_SW_COUNT };
static const DkSwitch k_dk_sw[DK_SW_COUNT] = {
    [DK_THREAD]    = { "RECOMP_DK_THREAD",     "RECOMP_DK_THREAD",     1, 0, 0 },
    [DK_CACHED]    = { "RECOMP_DK_DATA_CACHED","RECOMP_DK_DATA_CACHED",1, 0, 0 },
    [DK_COMPRESS]  = { "RECOMP_DK_COMPRESS",   "RECOMP_DK_COMPRESS",   1, 0, 0 },
    [DK_HEARTBEAT] = { "RECOMP_DK_HEARTBEAT",  "RECOMP_DK_HEARTBEAT",  0, 0, 0 },
    [DK_COMPILE]   = { "RECOMP_DK_COMPILE",    "RECOMP_DK_COMPILE",    1, 0, 0 },
    [DK_MIPS]      = { "RECOMP_DK_MIPS",       "RECOMP_DK_MIPS",       1, 0, 0 },
    [DK_BORDER]    = { "RECOMP_DK_BORDER",     "RECOMP_DK_BORDER",     1, 0, 0 },
    [DK_FOG]       = { "RECOMP_DK_FOG",        "RECOMP_DK_FOG",        1, 0, 0 },
    [DK_CULL]      = { "RECOMP_DK_CULL",       "RECOMP_DK_CULL",       1, 0, 0 },
    [DK_POFF]      = { "RECOMP_DK_POLY_OFFSET","RECOMP_DK_POLY_OFFSET",1, 0, 0 },
    [DK_LIGHTING]  = { "RECOMP_DK_LIGHTING",   "RECOMP_DK_LIGHTING",   1, 0, 0 },
    [DK_TEXGEN]    = { "RECOMP_DK_TEXGEN",     "RECOMP_DK_TEXGEN",     1, 0, 0 },
    [DK_PIXALIGN]  = { "RECOMP_DK_PIXEL_ALIGN","RECOMP_DK_PIXEL_ALIGN",1, 0, 0 },
    /* Presence, like the Stored Alpha reader itself: any value at
     * all restores the alpha writes, so off unsets and drops. */
    [DK_SURFALPHA] = { "RECOMP_DK_SURF_ALPHA", "RECOMP_DK_SURF_ALPHA", 0, 1, 1 },
};

/* ── The camera and layout preferences ───────────────────────────────
 * The GL build defines these in nv2a_gl.c; this build has no window
 * layer, so the menu provides them, with the same storage and the
 * same defaults the Switch GL build uses. recomp_manual.c and the
 * input layer call them every frame, so a change applies at once.
 * RECOMP_RSTICK_CAMERA, when set, still stands over the camera
 * choice -- that check is in recomp_manual.c itself. */

static volatile int s_rcam_mode = -1;   /* 0 off, 1 on, 2 look only */
static volatile int s_rcam_stays = -1;  /* WHEN YOU LET GO: 1 STAYS PUT */
static volatile int s_cam_close = -1;   /* CAMERA FEEL: 1 CLOSE */
static volatile int s_air_steer = -1, s_boost_steer = -1, s_air_dash_on = -1;
static volatile int s_boost_hold = -1, s_trick_cans = -1;   /* BOOST: 1 HOLD; CANS FROM TRICKS */
static int s_shuffle_mode = -1, s_shuffle_steer = -1, s_shuffle_speed = -1, s_shuffle_lean = -1;   /* SHUFFLE (port/shuffle.h) */
static volatile int s_layout = -1;

int nv_window_pref_rstick_camera(void)
{
    if (s_rcam_mode < 0)
        s_rcam_mode = cfg_get("rstick_camera", 1)
            ? (cfg_get("rstick_tracking", 0) || cfg_get("rstick_locked", 0) ? 2 : 1) : 0;
    return s_rcam_mode;
}

/* WHEN YOU LET GO, kept as cam_letgo= (0 BACK AS YOU SKATE, 1 STAYS PUT).
 * A file from before 0.7.0 has the three rows this one replaced: the ease
 * back turned off, or CAMERA HOLDS ITS VIEW on, kept the view where it was
 * put; TURNS KEPT OUT OF WALLS had it trail as you skate. Read that way
 * until the row is set, and never written over, so an older build still
 * finds its own. */
int nv_window_pref_rstick_stays(void);
int nv_window_pref_rstick_stays(void)
{
    if (s_rcam_stays < 0) {
        int v = cfg_get("cam_letgo", -1);
        if (v < 0) {
            const char *w = encore_env_get("RECOMP_RCAM_WALLTEST");
            v = !(w && w[0] == '1') && (cfg_get("rstick_holdview", 0) != 0 || cfg_get("rstick_easeback", 1) == 0);
        }
        s_rcam_stays = v != 0;
    }
    return s_rcam_stays;
}
/* The older question, for the window layers that still ask it. */
int nv_window_pref_rstick_ease(void) { return !nv_window_pref_rstick_stays(); }
int nv_window_pref_camera_close(void);
int nv_window_pref_camera_close(void)
{
    if (s_cam_close < 0) s_cam_close = cfg_get("cam_close", 0) != 0;
    return s_cam_close;
}

/* BOOST and CANS FROM TRICKS (port/recomp_manual.c, boost_hold):
 * asked on every update, so cached. */
int nv_window_pref_boost_hold(void);
int nv_window_pref_boost_hold(void)
{
    if (s_boost_hold < 0) s_boost_hold = cfg_get("boost_hold", 0) != 0;
    return s_boost_hold;
}
/* AIR STEERING and BOOST STEERING (port/air_control.h), in hundredths of the
 * skater's own turn: only the steps the rows offer, 100 for ORIGINAL. A
 * file from the first 0.7.0 test builds has AIR CONTROL instead, 1 for
 * STEERING, which was 3X, and 2 for STEERING + DASH: read that way until
 * the new rows are set. */
static const int k_steer_pct[] = { 100, 150, 200, 250, 300, 400, 500, 600 };
#define STEER_STEPS ((int)(sizeof k_steer_pct / sizeof k_steer_pct[0]))
static int steer_step(int pct)
{
    int i = STEER_STEPS - 1;
    while (i > 0 && pct < k_steer_pct[i]) i--;
    return i;
}
int nv_window_pref_air_steer(void);
int nv_window_pref_air_steer(void)
{
    if (s_air_steer < 0)
        s_air_steer = k_steer_pct[steer_step(cfg_get("air_steering", cfg_get("air_control", 0) > 0 ? 300 : 100))];
    return s_air_steer;
}
int nv_window_pref_boost_steer(void);
int nv_window_pref_boost_steer(void)
{
    if (s_boost_steer < 0) s_boost_steer = k_steer_pct[steer_step(cfg_get("boost_steering", 100))];
    return s_boost_steer;
}
int nv_window_pref_air_dash(void);
int nv_window_pref_air_dash(void)
{
    if (s_air_dash_on < 0) s_air_dash_on = cfg_get("air_dash", cfg_get("air_control", 0) == 2) != 0;
    return s_air_dash_on;
}
/* SHUFFLE (port/shuffle.h, port/combo_slide.h): the mode, and the three rows as
 * shares of the skater's own numbers in percent, 100 for the game's.
 * The rows offer 50 to 300 in steps of 10; a file value between steps
 * reads as the step below it. */
static int shuffle_pct_step(int pct)
{
    int i = (pct - 50) / 10;
    return i < 0 ? 0 : i > 25 ? 25 : i;
}
static int shuffle_pct_at(int i)
{
    return 50 + 10 * (i < 0 ? 0 : i > 25 ? 25 : i);
}
int nv_window_pref_shuffle_mode(void);
int nv_window_pref_shuffle_mode(void)
{
    if (s_shuffle_mode < 0) {
        s_shuffle_mode = cfg_get("shuffle_mode", 0);
        if (s_shuffle_mode < 0 || s_shuffle_mode > 2) s_shuffle_mode = 0;
    }
    return s_shuffle_mode;
}
int nv_window_pref_shuffle_steer(void);
int nv_window_pref_shuffle_steer(void)
{
    if (s_shuffle_steer < 0) s_shuffle_steer = shuffle_pct_at(shuffle_pct_step(cfg_get("shuffle_steering", 100)));
    return s_shuffle_steer;
}
int nv_window_pref_shuffle_speed(void);
int nv_window_pref_shuffle_speed(void)
{
    if (s_shuffle_speed < 0) s_shuffle_speed = shuffle_pct_at(shuffle_pct_step(cfg_get("shuffle_speed", 100)));
    return s_shuffle_speed;
}
int nv_window_pref_shuffle_lean(void);
int nv_window_pref_shuffle_lean(void)
{
    if (s_shuffle_lean < 0) s_shuffle_lean = shuffle_pct_at(shuffle_pct_step(cfg_get("shuffle_lean", 100)));
    return s_shuffle_lean;
}
/* 0 OFF, 1 RAILS, 2 AIR, 3 BOTH; the key is from when it was rails or none. */
int nv_window_pref_trick_cans(void);
int nv_window_pref_trick_cans(void)
{
    if (s_trick_cans < 0) {
        const int v = cfg_get("boost_grind_cans", 0);
        s_trick_cans = v < 0 || v > 3 ? 0 : v;
    }
    return s_trick_cans;
}

int nv_window_pref_nintendo_layout(void)
{
    if (s_layout < 0) {
        const char *e = encore_env_get("RECOMP_NINTENDO_LAYOUT");
        s_layout = e ? atoi(e) != 0 : cfg_get("nintendo_layout", 0) != 0;
    }
    return s_layout;
}

static void rcam_set_mode(int mode)
{
    s_rcam_mode = mode < 0 ? 0 : mode > 2 ? 2 : mode;
    cfg_set("rstick_camera", s_rcam_mode != 0);
    if (s_rcam_mode) {      /* off keeps which of the two it was, to come back to */
        cfg_set("rstick_tracking", s_rcam_mode == 2);
        cfg_set("rstick_locked", 0);
    }
}

static void rcam_set_stays(int on)
{
    s_rcam_stays = on ? 1 : 0;
    cfg_set("cam_letgo", s_rcam_stays);
}

/* The button map (src/input/pad_remap.h): the settings file's pad_map line.
 * Only the renderer's thread changes s_padmap, through the rows; the game's
 * thread reads s_padroute, the same map packed into one word. No line is
 * the plain pad, so a card that never remapped plays exactly as before. */
static PadMap s_padmap;
static PadRoute s_padroute;      /* 0 until the file has been read: no real route is 0 */

static void padmap_load(void)
{
    char path[1024], line[1200];
    FILE *f;
    if (__atomic_load_n(&s_padroute, __ATOMIC_ACQUIRE)) return;
    pad_map_default(&s_padmap);
    cfg_path(path, sizeof path);
    if (path[0] && (f = fopen(path, "r")) != NULL) {
        while (fgets(line, sizeof line, f))
            if (!strncmp(line, "pad_map=", 8)) pad_map_parse(&s_padmap, line + 8);
        fclose(f);
    }
    __atomic_store_n(&s_padroute, pad_route_from_map(&s_padmap), __ATOMIC_RELEASE);
}

static void padmap_store(void)
{
    char path[1024], val[160];
    __atomic_store_n(&s_padroute, pad_route_from_map(&s_padmap), __ATOMIC_RELEASE);
    cfg_path(path, sizeof path);
    pad_map_format(&s_padmap, val, sizeof val);
    file_set(path, "pad_map", val, pad_map_is_default(&s_padmap));
    fprintf(stderr, "[MENU] buttons: %s\n", val);
}

PadRoute nv_window_pref_pad_route(void)
{
    PadRoute r = __atomic_load_n(&s_padroute, __ATOMIC_ACQUIRE);
    if (r) return r;
    padmap_load();
    return __atomic_load_n(&s_padroute, __ATOMIC_ACQUIRE);
}

static void padmap_note_clear(void);
static void padmap_reset(void)
{
    pad_map_default(&s_padmap);
    padmap_note_clear();
    padmap_store();
}

/* Rumble on/off, the Controller page's RUMBLE row. The input layer
 * (src/input/xinput_device.c) asks for this on every poll and keeps the
 * motors still while it is off; turned back on, a rumble the game asked
 * for that has not run out comes back. RECOMP_RUMBLE (rumble= in
 * options.txt) stands over the settings file, as the layout's does.
 * Default on, the game's behaviour. The game thread reads it and the menu
 * writes it on the renderer thread, so it crosses as an atomic. */
static volatile int s_rumble = -1;

int nv_window_pref_rumble(void)
{
    int v = __atomic_load_n(&s_rumble, __ATOMIC_ACQUIRE);
    if (v < 0) {
        const char *e = getenv("RECOMP_RUMBLE");
        v = e ? atoi(e) != 0 : cfg_get("rumble", 1) != 0;
        __atomic_store_n(&s_rumble, v, __ATOMIC_RELEASE);
    }
    return v;
}

static void rumble_set_pref(int on)
{
    on = on ? 1 : 0;
    __atomic_store_n(&s_rumble, on, __ATOMIC_RELEASE);
    cfg_set("rumble", on);
    options_set_int("rumble", on);   /* the env stands over the file */
#if defined(_WIN32)
    /* No setenv in the MSVCRT world; _putenv_s is the same write the
     * env overlay's real-env path makes (encore_env.c env_real_set).
     * The key is not one of the overlay's slots, and its reader reads
     * getenv by design, so the write stays a real-env write. */
    _putenv_s("RECOMP_RUMBLE", on ? "1" : "0");
#else
    setenv("RECOMP_RUMBLE", on ? "1" : "0", 1);
#endif
}

static void layout_set(int on)
{
    s_layout = on ? 1 : 0;
    padmap_note_clear();   /* it named buttons that have just traded places */
    cfg_set("nintendo_layout", s_layout);
    options_set_int("nintendo_layout", s_layout);   /* the env stands over the file */
    if (on) encore_env_set("RECOMP_NINTENDO_LAYOUT", "1");
    else encore_env_set("RECOMP_NINTENDO_LAYOUT", NULL);
}

/* For the window layer on Android (nv2a_gl.c), which keeps F7 and the
 * app's own settings: one store for these, the menu's. */
void nv2a_dk_menu_set_rstick_camera(int mode);
void nv2a_dk_menu_set_rstick_ease(int on);
void nv2a_dk_menu_set_nintendo_layout(int on);
void nv2a_dk_menu_set_rstick_camera(int mode) { rcam_set_mode(mode); }
void nv2a_dk_menu_set_rstick_ease(int on) { rcam_set_stays(!on); }
/* What ON means when only on or off was asked: LOOK ONLY if it was that. */
int nv2a_dk_menu_rstick_on_mode(void);
int nv2a_dk_menu_rstick_on_mode(void)
{ return cfg_get("rstick_tracking", 0) || cfg_get("rstick_locked", 0) ? 2 : 1; }
void nv2a_dk_menu_set_nintendo_layout(int on) { layout_set(on); }

/* ── Modals ──────────────────────────────────────────────────────────
 * One modal at a time. A confirm carries an action and a parameter,
 * run by modal_confirm() when the player presses A. */
/* The values are the front-end's DK_ACT_* (nv2a_dk_menu_state.h). */
enum { ACT_NONE = DK_ACT_NONE, ACT_CHEAT_WARNING = DK_ACT_CHEAT_WARNING,
       ACT_MAP_JUMP = DK_ACT_MAP_JUMP, ACT_REDIRECT = DK_ACT_REDIRECT,
       ACT_REBUILD_PACK = DK_ACT_REBUILD_PACK, ACT_WARNINGS_OFF = DK_ACT_WARNINGS_OFF,
       ACT_RESET_ALL = DK_ACT_RESET_ALL, ACT_RESTART_TITLE = DK_ACT_RESTART_TITLE,
       ACT_NOTICE = DK_ACT_NOTICE, ACT_RESET_BUTTONS = DK_ACT_RESET_BUTTONS,
       ACT_BIND = DK_ACT_BIND,
       ACT_GRFI_REMOVE = DK_ACT_GRFI_REMOVE,
       ACT_GRFI_CHANGE = DK_ACT_GRFI_CHANGE,
       ACT_TRACK_REMOVE = DK_ACT_TRACK_REMOVE };
static volatile int s_modal_action;
static volatile uint32_t s_modal_param;
static char s_modal_title[48];
/* Room for the longest question there is (REMOVE CUSTOM TRACK with a full
 * track label), so its last line, the one that says what can't be undone,
 * is on screen (row 2007). A caller's own copy is this size too. */
#define MODAL_BODY_MAX 640
static char s_modal_body[MODAL_BODY_MAX];

static void modal_open(int action, uint32_t param, const char *title, const char *body)
{
    if (snprintf(s_modal_title, sizeof s_modal_title, "%s", title) >= (int)sizeof s_modal_title
        || snprintf(s_modal_body, sizeof s_modal_body, "%s", body) >= (int)sizeof s_modal_body)
        fprintf(stderr, "[MENU] \"%s\": its text is cut off on screen\n", title);
    __atomic_store_n(&s_modal_param, param, __ATOMIC_RELEASE);
    __atomic_store_n(&s_modal_action, action, __ATOMIC_RELEASE);
}

static void modal_close(void) { __atomic_store_n(&s_modal_action, ACT_NONE, __ATOMIC_RELEASE); }

void xbox_MenuSetOpen(int on);   /* defined with the entry points, below */

/* ── Rows and pages ──────────────────────────────────────────────── */
/* The row model itself (DkRow, DkPage and the DK_R_* kinds) is
 * shared with the front-end: nv2a_dk_menu_state.h. */
enum { R_SECTION = DK_R_SECTION, R_INFO = DK_R_INFO, R_CHECK = DK_R_CHECK,
       R_CHOICE = DK_R_CHOICE, R_BUTTON = DK_R_BUTTON, R_SLIDER = DK_R_SLIDER,
       R_BIND = DK_R_BIND };

#define SECTION(lbl)            { lbl, R_SECTION, NULL, 0, NULL, NULL, NULL, NULL, 0, NULL, NULL, NULL, NULL, 0 }
#define SECTION_NS(lbl)         { lbl, R_SECTION, NULL, 0, NULL, NULL, NULL, NULL, 0, NULL, NULL, NULL, NULL, DK_ROW_F_NEXTSTART }
#define INFO(lbl, tip, fn)      { lbl, R_INFO, tip, 0, NULL, NULL, NULL, NULL, 0, fn, NULL, NULL, NULL, 0 }
#define CHECK(lbl, tip, g, s)   { lbl, R_CHECK, tip, 0, NULL, g, s, NULL, 0, NULL, NULL, NULL, NULL, 0 }
#define CHECK_NS(lbl, tip, g, s) { lbl, R_CHECK, tip, 0, NULL, g, s, NULL, 0, NULL, NULL, NULL, NULL, DK_ROW_F_NEXTSTART }
#define CHECKA(lbl, tip, g, s, a) { lbl, R_CHECK, tip, a, NULL, g, s, NULL, 0, NULL, NULL, NULL, NULL, 0 }
#define CHECKA_NS(lbl, tip, g, s, a) { lbl, R_CHECK, tip, a, NULL, g, s, NULL, 0, NULL, NULL, NULL, NULL, DK_ROW_F_NEXTSTART }
#define CHOICE(lbl, tip, g, s, ch) { lbl, R_CHOICE, tip, 0, NULL, g, s, ch, (int)(sizeof ch / sizeof ch[0]), NULL, NULL, NULL, NULL, 0 }
#define CHOICE_NS(lbl, tip, g, s, ch) { lbl, R_CHOICE, tip, 0, NULL, g, s, ch, (int)(sizeof ch / sizeof ch[0]), NULL, NULL, NULL, NULL, DK_ROW_F_NEXTSTART }
#define CHOICEA(lbl, tip, g, s, ch, a, en) { lbl, R_CHOICE, tip, a, en, g, s, ch, (int)(sizeof ch / sizeof ch[0]), NULL, NULL, NULL, NULL, 0 }
#define CHOICEA_NS(lbl, tip, g, s, ch, a, en) { lbl, R_CHOICE, tip, a, en, g, s, ch, (int)(sizeof ch / sizeof ch[0]), NULL, NULL, NULL, NULL, DK_ROW_F_NEXTSTART }
#define BUTTON(lbl, tip, r, en) { lbl, R_BUTTON, tip, 0, en, NULL, NULL, NULL, 0, NULL, NULL, NULL, r, 0 }
#define SLIDER(lbl, tip, gf, sf, en) { lbl, R_SLIDER, tip, 0, en, NULL, NULL, NULL, 0, NULL, gf, sf, NULL, 0 }

/* File */
static const char *file_build_value(intptr_t a, char *buf, size_t n)
{ (void)a; snprintf(buf, n, "%s", recomp_version()); return buf; }
static const char *file_renderer_value(intptr_t a, char *buf, size_t n)
{
    (void)a;
#if defined(XBOXRECOMP_ENCORE_MENU)
    snprintf(buf, n, "OPENGL ES 3 (ANDROID)\nRENDER SCALE: %s", dk_ui_scale_name());
#else
    snprintf(buf, n, "THE SWITCH'S OWN GPU INTERFACE\nRENDER SCALE: %s", dk_ui_scale_name());
#endif
    return buf;
}
static const char *file_about_value(intptr_t a, char *buf, size_t n)
{ (void)a; snprintf(buf, n,
#if defined(XBOXRECOMP_ENCORE_MENU)
    "JSRF ENCORE, A FAN-MADE PORT OF JET SET RADIO FUTURE, HERE ON ANDROID,\n"
#else
    "JSRF ENCORE, A FAN-MADE PORT OF JET SET RADIO FUTURE TO THE NINTENDO SWITCH,\n"
#endif
    "BUILT ON JUMATT'S JSRF UNLEASHED.\n"
    "THE RENDERER IS ADAPTED FROM SKEAMMER'S JSRF-NX, WITH THANKS.\n"
    "NOT AFFILIATED WITH SEGA OR NINTENDO."); return buf; }
static void close_run(intptr_t a) { (void)a; xbox_MenuSetOpen(0); }
/* Reset every setting: the apply half lives with modal_confirm
 * (below the last row table, where every row's setter is in scope);
 * this half only asks, through the same modal pattern as the map
 * jumps and the cheat warning. */
static void reset_run(intptr_t a)
{ (void)a; modal_open(ACT_RESET_ALL, 0, "RESET ALL SETTINGS",
    "Put every setting on every page back to the value a fresh install starts with?\n\n"
    "Settings that apply live change at once; the ones marked (RESTART) take effect from the next start. Your save is not touched. Your position slots are kept."); }
/* ── The legacy options files ──────────────────────────────────────
 * The launcher reads three files from the folder the settings file
 * lives in -- options.txt, then env.txt, then env, later files
 * winning (jsrf_switch.c's switch_env, whose folder is SWITCH_BASE:
 * the same folder, since the launcher sets JSRF_SETTINGS_FILE to
 * SWITCH_BASE "/settings"). env.txt and env are the names from
 * before options.txt existed; a stale one left on the card stands
 * over every change this menu writes to options.txt, so the menu
 * would show one value while the next start applies another.
 *
 * This row makes the trap visible: it is on the Info page only
 * while such a file is there (the front-end does not draw an INFO
 * row whose enabled() says no). The probe mirrors the launcher
 * exactly -- the same folder, derived the way options_set derives
 * options.txt's, the same two names, tested the same way (an fopen
 * for reading) -- and it runs once: the launcher reads the files at
 * start, so one cannot begin to matter mid-session, and probing per
 * frame would be two file opens a frame for a fact that cannot
 * change. */
static int s_legacy_files = -1;   /* -1 unprobed; else 1 env.txt, 2 env, 3 both */
static int legacy_files(void)
{
    char path[1100];
    const char *sf;
    char *slash;
    FILE *f;
    if (s_legacy_files >= 0) return s_legacy_files;
    s_legacy_files = 0;
    sf = getenv("JSRF_SETTINGS_FILE");
    if (sf && *sf) {
        snprintf(path, sizeof path, "%s", sf);
        slash = strrchr(path, '/');
        if (slash) {
            snprintf(slash + 1, sizeof path - (size_t)(slash + 1 - path), "env.txt");
            if ((f = fopen(path, "r")) != NULL) { fclose(f); s_legacy_files |= 1; }
            snprintf(slash + 1, sizeof path - (size_t)(slash + 1 - path), "env");
            if ((f = fopen(path, "r")) != NULL) { fclose(f); s_legacy_files |= 2; }
        }
    }
    return s_legacy_files;
}
static int legacy_present(intptr_t a) { (void)a; return legacy_files() != 0; }
static const char *legacy_value(intptr_t a, char *buf, size_t n)
{
    int p = legacy_files();
    (void)a;
    if (p == 3)
        snprintf(buf, n, "env.txt AND env SIT BESIDE options.txt AND ARE READ AFTER IT, SO THEIR LINES WIN OVER THE MENU'S. IF A CHANGE HERE SEEMS TO BE IGNORED, DELETE BOTH FROM THE jsrf-encore FOLDER.");
    else if (p == 2)
        snprintf(buf, n, "env SITS BESIDE options.txt AND IS READ AFTER IT, SO ITS LINES WIN OVER THE MENU'S. IF A CHANGE HERE SEEMS TO BE IGNORED, DELETE env FROM THE jsrf-encore FOLDER.");
    else
        snprintf(buf, n, "env.txt SITS BESIDE options.txt AND IS READ AFTER IT, SO ITS LINES WIN OVER THE MENU'S. IF A CHANGE HERE SEEMS TO BE IGNORED, DELETE env.txt FROM THE jsrf-encore FOLDER.");
    return buf;
}
/* EXPORT LOGS (the FILE page) closes the menu and asks the app to
 * share the two log files, in the same shape
 * (encore_log_export_take, read as the menu closes). The row is
 * Android-only -- there is no app side to answer it elsewhere --
 * and the take simply never fires on other builds. */
static volatile int s_log_export;
static void log_export_run(intptr_t a)
{
    (void)a;
    __atomic_store_n(&s_log_export, 1, __ATOMIC_RELEASE);
    xbox_MenuSetOpen(0);
}
/* sw_get / sw_set are defined with the Developer switches below;
 * declared here for the SAVE BACKUPS row in k_file_rows. */
static int  sw_get(intptr_t a);
static void sw_set(intptr_t a, int on);

#if defined(JSRF_PGO_GENERATE)
/* RECORD PGO PROFILE (GEN PGO): the training build's row. The pgo
 * runtime (port/switch/jsrf_pgo.c) starts recording at boot; this
 * row is the tester's hand on it. Row and hooks exist only in the
 * training build, so no other build's menu changes. */
static int  pgo_get(intptr_t a) { (void)a; return jsrf_pgo_record_get(); }
static void pgo_set(intptr_t a, int on) { (void)a; jsrf_pgo_record_set(on); }
#endif

static const DkRow k_file_rows[] = {
    SECTION("THIS BUILD"),
    INFO("BUILD", "The build you are running. The letters after the version are the source revision it was made from.", file_build_value),
#if defined(XBOXRECOMP_ENCORE_MENU)
    INFO("RENDERER", "This build draws with OpenGL ES 3, the renderer the Android build ships. The text below names it and the render scale it is drawing at.", file_renderer_value),
#else
    INFO("RENDERER", "This build draws with the Switch's own GPU interface (Deko3D), the renderer every release ships. An OpenGL renderer can still be built from source (DEKO3D=OFF), with the desktop window menu in place of this one.", file_renderer_value),
#endif
    INFO("ABOUT", "Where this port comes from.", file_about_value),
    SECTION("SETTINGS"),
    { "LEGACY OPTIONS FILE", R_INFO, "An options file from an older build is still in the settings folder, and the launcher reads it after options.txt, so it wins over changes made in this menu. The text below names it. This row only appears while the file is there.", 0, legacy_present, NULL, NULL, NULL, 0, legacy_value, NULL, NULL, NULL, 0 },
    BUTTON("RESET ALL SETTINGS", "Put every setting on every page back to the value a fresh install starts with (the release options.txt and the settings the code starts from). Settings that apply live change at once; the ones marked (RESTART) take effect from the next start. A confirmation is asked first. Your save is not touched, and the position slots on the CHEATS page are kept.", reset_run, NULL),
#if defined(__ANDROID__)
    CHECKA_NS("SAVE BACKUPS (RESTART)", "At every start, copy the game's saves and the imported graffiti tags into a save-backups folder in the app folder, keeping the newest five, so a lost or damaged save can be put back by copying one over. A start that changed nothing makes no new copy. From the next start; kept in options.txt.", sw_get, sw_set, SW_SAVE_BACKUPS),
#endif
    SECTION("SESSION"),
#if defined(__ANDROID__)
    BUTTON("EXPORT LOGS", "Share this run's log and the one before it (Logs/last-run.log and Logs/previous-run.log in the app folder) through the phone's share sheet, so a freeze or a fault can be sent where it will be read. The menu closes and the share sheet opens. Nothing in the game or the save changes.", log_export_run, NULL),
#endif
#if defined(JSRF_PGO_GENERATE)
    CHECK("RECORD PGO PROFILE", "Training build only: while this is on, the game counts which of its own code runs as you play, and writes the counts into the pgo folder inside the jsrf-encore folder on the card: once a minute, and once more when you turn this off. The counts are used to build a faster version of the game. Recording is on from the start in this build; turn it off when you are done playing. This row is only in the training build.", pgo_get, pgo_set),
#endif
#if defined(XBOXRECOMP_ENCORE_MENU)
    BUTTON("CLOSE MENU", "Close the menu and go back to the game.", close_run, NULL),
#else
    BUTTON("CLOSE MENU", "Close the menu and go back to the game. The - button does the same.", close_run, NULL),
#endif
};

/* Display */
/* A hand-set fixed scale the list does not name (the renderer's
 * parser takes anything from 1.0 to 4.0) gets a trailing, honest
 * entry rather than dk_ui_scale_choice()'s rounding of it to a
 * neighbour. The entry exists only while such a value is
 * live; row_nchoices() is the count authority, as with the map rows. */
static char s_scale_custom[24] = "CUSTOM";
static const char *k_scale_choices[] = { "AUTO", "MAX", "1X", "1.5X", "2X", "3X", "4X", s_scale_custom };
static const char *k_scale_values[]  = { "auto", "max", "1", "1.5", "2", "3", "4", "" };
static int scale_custom(void)
{
    float f = dk_ui_scale_fixed();
    if (f < 0) return 0;
    return fabsf(f - 1.0f) > 0.01f && fabsf(f - 1.5f) > 0.01f && fabsf(f - 2.0f) > 0.01f
        && fabsf(f - 3.0f) > 0.01f && fabsf(f - 4.0f) > 0.01f;
}
static int  scale_get(intptr_t a)
{
    (void)a;
    if (scale_custom()) {
        snprintf(s_scale_custom, sizeof s_scale_custom, "CUSTOM (%gX)", (double)dk_ui_scale_fixed());
        return 7;
    }
    return dk_ui_scale_choice();
}
static void scale_set(intptr_t a, int i)
{
    (void)a;
    if (i == 7) {   /* re-selecting the custom entry keeps the value as it is */
        char b[16];
        snprintf(b, sizeof b, "%g", (double)dk_ui_scale_fixed());
        options_set("scale", b);
        return;
    }
    dk_ui_request_scale(i); options_set("scale", k_scale_values[i]);
}
#if defined(XBOXRECOMP_ENCORE_MENU)
/* Android: the GL renderer's internal resolution, a whole multiple of the
 * Xbox's 640x480, 1x to 4x. The launcher (port/android/jsrf_android.c)
 * reads scale= from the settings file at start and the renderer sizes its
 * targets once, so a pick applies from the next start. There is no AUTO or
 * MAX here: those are the Switch renderer's dynamic scale. */
static const char *k_gscale_choices[] = { "1X  640X480", "2X  1280X960", "3X  1920X1440", "4X  2560X1920" };
/* Latched like their siblings (optimization pass 4, row 1172): the
 * ImGui front-end asks every frame the GRAPHICS page is open, and the
 * reader scans the whole settings file each call. The file stays the
 * store of record; the setters update the latch too. */
static int s_gscale_cache = -1, s_ganiso_cache = -1;
static int  gscale_get(intptr_t a)
{
    int v;
    (void)a;
    if (s_gscale_cache < 0) s_gscale_cache = cfg_get("scale", 2);
    v = s_gscale_cache;
    return (v < 1 ? 1 : v > 4 ? 4 : v) - 1;
}
static void gscale_set(intptr_t a, int i) { (void)a; cfg_set("scale", i + 1); s_gscale_cache = i + 1; }
static const char *k_aniso_values_g[] = { "0", "2", "4", "8", "16" };
/* Android: the GL renderer's forced anisotropy, aniso= in the settings file
 * (RECOMP_GL_ANISO over it), 16 when never set. Read once at start. */
static int  ganiso_get(intptr_t a)
{
    int v, i;
    (void)a;
    if (s_ganiso_cache < 0) {
        const char *e = getenv("RECOMP_GL_ANISO");
        s_ganiso_cache = cfg_get("aniso", e ? atoi(e) : 16);
        if (s_ganiso_cache < 0) s_ganiso_cache = 0;
    }
    v = s_ganiso_cache;
    for (i = 4; i > 0; i--)
        if (v >= atoi(k_aniso_values_g[i])) return i;
    return 0;
}
/* One store: the settings file. An aniso= line in options.txt would be
 * read at start into RECOMP_GL_ANISO and win over it, so a pick here
 * drops that line. */
static void ganiso_set(intptr_t a, int i)
{
    (void)a;
    s_ganiso_cache = i == 0 ? 1 : atoi(k_aniso_values_g[i]);
    cfg_set("aniso", s_ganiso_cache); options_set("aniso", NULL);
}
#endif
static int  fps_get(intptr_t a) { (void)a; return dk_ui_fps_state(); }
static void fps_set(intptr_t a, int on)
{ (void)a; dk_ui_request_fps(on); options_set_int("show_fps", on); }
/* The counter's two extras, wired exactly as the counter itself:
 * a live request to the renderer and the options.txt line the
 * launcher maps back to the renderer's variable at the next start
 * (show_fps_ms -> RECOMP_DK_FPS_MS, show_fps_drw -> RECOMP_DK_FPS_DRW).
 * Both start off: the counter alone is the rate. */
static int  fpsms_get(intptr_t a) { (void)a; return dk_ui_fps_ms_state(); }
static void fpsms_set(intptr_t a, int on)
{ (void)a; dk_ui_request_fps_ms(on); options_set_int("show_fps_ms", on); }
static int  fpsdrw_get(intptr_t a) { (void)a; return dk_ui_fps_drw_state(); }
static void fpsdrw_set(intptr_t a, int on)
{ (void)a; dk_ui_request_fps_drw(on); options_set_int("show_fps_drw", on); }
/* Post-processing (build J): the renderer's final pass over the
 * finished picture, read by present() every frame, so a change
 * applies at once -- the player can stand in an area, open the
 * menu and dial the look in live. The step rides the raw RECOMP_
 * line in options.txt (the launcher passes those through), 0 is
 * OFF, and the shipped default is OFF: the picture is unchanged
 * until a player opts in. */
static const char *k_post_choices[] = { "OFF", "LOW", "MED", "HIGH", "MAX" };
static int  postcrt_get(intptr_t a) { (void)a; return dk_ui_post_crt(); }
static void postcrt_set(intptr_t a, int i)
{ char b[8]; (void)a; dk_ui_set_post_crt(i);
  snprintf(b, sizeof b, "%d", i); encore_env_set("RECOMP_DK_POST_CRT", b);
  options_set_int("RECOMP_DK_POST_CRT", i); }
static int  postvig_get(intptr_t a) { (void)a; return dk_ui_post_vig(); }
static void postvig_set(intptr_t a, int i)
{ char b[8]; (void)a; dk_ui_set_post_vig(i);
  snprintf(b, sizeof b, "%d", i); encore_env_set("RECOMP_DK_POST_VIGNETTE", b);
  options_set_int("RECOMP_DK_POST_VIGNETTE", i); }
static const char *k_post_aa_choices[] = { "OFF", "ON" };
static int  postaa_get(intptr_t a) { (void)a; return dk_ui_post_aa(); }
static void postaa_set(intptr_t a, int i)
{ char b[8]; (void)a; dk_ui_set_post_aa(i);
  snprintf(b, sizeof b, "%d", i); encore_env_set("RECOMP_DK_POST_AA", b);
  options_set_int("RECOMP_DK_POST_AA", i); }
static const char *k_post_sharp_choices[] = { "OFF", "LOW", "MED", "HIGH" };
static int  postsharp_get(intptr_t a) { (void)a; return dk_ui_post_sharp(); }
static void postsharp_set(intptr_t a, int i)
{ char b[8]; (void)a; dk_ui_set_post_sharp(i);
  snprintf(b, sizeof b, "%d", i); encore_env_set("RECOMP_DK_POST_SHARPEN", b);
  options_set_int("RECOMP_DK_POST_SHARPEN", i); }

/* The frame rate cap, the GL menu's row in this renderer's terms:
 * fps= in options.txt (the launcher maps it to RECOMP_FPS, default 60)
 * and a live request to the renderer, which enforces it between
 * presents. */
/* The row offers the two rates that are real here: 60, the game's
 * own rate, and 30. There is no UNLIMITED entry -- the guest's frame
 * loop is paced by the vblank, so a rate above it is not a cadence
 * this engine can show, and the entry only ever promised speed the
 * port does not have. The renderer still honours any number the
 * options file hands it, so a hand-set value outside the list is
 * shown as itself in a third entry that exists only while it is
 * live, never rounded to a neighbour (45 and 120 both showed as
 * "60", once). */
static char s_fpscap_custom[24] = "CUSTOM";
static const char *k_fpscap_choices[] = { "60", "30", s_fpscap_custom };
static const int   k_fpscap_values[]  = { 60, 30 };
static int s_fpscap_value = -1;
static int fpscap_value(void)
{
    if (s_fpscap_value < 0) {
        const char *e = getenv("RECOMP_FPS");
        s_fpscap_value = e ? atoi(e) : 60;
    }
    return s_fpscap_value;
}
static int fpscap_custom(void)
{
    int v = fpscap_value();
    return v != 60 && v != 30;
}
static int  fpscap_get(intptr_t a)
{
    int v = fpscap_value();
    (void)a;
    if (v == 30) return 1;
    if (v == 60) return 0;
    snprintf(s_fpscap_custom, sizeof s_fpscap_custom, "CUSTOM (%d)", v);
    return 2;
}
static void fpscap_set(intptr_t a, int i)
{
    (void)a;
    if (i == 2) {   /* re-selecting the custom entry keeps the value as it is */
        dk_ui_request_fps_cap(s_fpscap_value);
        options_set_int("fps", s_fpscap_value);
        return;
    }
    s_fpscap_value = k_fpscap_values[i];
    dk_ui_request_fps_cap(s_fpscap_value); options_set_int("fps", s_fpscap_value);
}
/* Vsync: the settings file's vsync=, with the RECOMP_VSYNC variable
 * standing over it, exactly the GL preference's shape. The renderer
 * reads the variable when it builds the swapchain, so a change is
 * restart-effective; the row keeps all three stores in step. */
static int  vsync_get(intptr_t a)
{
    const char *e = encore_env_get("RECOMP_VSYNC");
    (void)a;
    if (e) return atoi(e) != 0;
#if defined(XBOXRECOMP_ENCORE_MENU)
    /* Android's GL renderer starts with vsync off when the file has no
     * line (nv_window_pref_vsync): the row shows what it will do. */
    if (s_vsync_cache < 0) s_vsync_cache = cfg_get("vsync", 0) != 0;
#else
    if (s_vsync_cache < 0) s_vsync_cache = cfg_get("vsync", 1) != 0;
#endif
    return s_vsync_cache;
}
static void vsync_set(intptr_t a, int on)
{ (void)a; cfg_set("vsync", on); options_set_int("RECOMP_VSYNC", on); encore_env_set("RECOMP_VSYNC", on ? "1" : "0"); }
#if defined(XBOXRECOMP_ENCORE_MENU)
/* When a frame is drawn into the window and shown (RECOMP_PACE_TAIL,
 * nv2a_gl.c, which reads it once). On unless it says 0: "ab", the
 * comparison of the two, is on for half the time and shows as on. */
static int  even_get(intptr_t a)
{
    const char *e = encore_env_get("RECOMP_PACE_TAIL");
    (void)a;
    return !e || strcmp(e, "0") != 0;
}
static void even_set(intptr_t a, int on)
{ (void)a; options_set_int("pace_tail", on); encore_env_set("RECOMP_PACE_TAIL", on ? "1" : "0"); }
#endif
/* The AUTO render scale's GPU budget (RECOMP_DK_GPU_MS): how much
 * GPU time a frame may take before Auto steps the internal
 * resolution down, and how far under it a frame must run before it
 * steps back up. The renderer reads it once, when the scale is set
 * up (scale_mode_read in nv2a_dk.c, which accepts 4-33 ms; 14 is
 * its default), so the row is honestly (RESTART). Wired exactly as
 * the Developer page's GPU slow-frame row is (gpu_get/gpu_set): the
 * stored value read back from the environment, a set writing the
 * variable and the raw options.txt line the launcher passes
 * through. The renderer takes any value in its range, so a
 * hand-set value outside the list is shown as itself in a
 * trailing CUSTOM entry that exists only while it is live, the
 * same pattern gpu_get uses. */
static char s_gpubudget_custom[24] = "CUSTOM";
static const char *k_gpubudget_choices[] = { "8 MS", "11 MS", "14 MS", "17 MS", "20 MS", s_gpubudget_custom };
static const int k_gpubudget_values[] = { 8, 11, 14, 17, 20 };
static int gpubudget_value(void)
{
    const char *e = encore_env_get("RECOMP_DK_GPU_MS");
    return e ? atoi(e) : 14;
}
static int gpubudget_custom(void)
{
    int v = gpubudget_value(), i;
    for (i = 0; i < 5; i++)
        if (k_gpubudget_values[i] == v) return 0;
    return 1;
}
static int  gpubudget_get(intptr_t a)
{
    int v = gpubudget_value(), i;
    (void)a;
    for (i = 0; i < 5; i++)
        if (k_gpubudget_values[i] == v) return i;
    snprintf(s_gpubudget_custom, sizeof s_gpubudget_custom, "CUSTOM (%d MS)", v);
    return 5;
}
static void gpubudget_set(intptr_t a, int i)
{ char b[16]; int v = i == 5 ? gpubudget_value() : k_gpubudget_values[i];   /* the custom entry keeps its value */
  (void)a; snprintf(b, sizeof b, "%d", v);
  encore_env_set("RECOMP_DK_GPU_MS", b); options_set("RECOMP_DK_GPU_MS", b); }
/* The menu's own look (CLASSIC is the menu as shipped; GRAFFITI
 * sprays the selection band and draws the page in the Remade HUD's
 * design). RECOMP_MENU_LOOK in options.txt, exported to the
 * environment by the launcher and set live here. GRAFFITI is the
 * default: absent, empty or malformed reads as GRAFFITI, and only
 * an explicit "classic" picks CLASSIC. A new key: no existing line
 * changes meaning. */
static const char *k_look_choices[] = { "CLASSIC", "GRAFFITI" };
static int  look_get(intptr_t a)
{ (void)a; const char *e = encore_env_get("RECOMP_MENU_LOOK"); return (e && !strcmp(e, "classic")) ? 0 : 1; }
static void look_set(intptr_t a, int i)
{ (void)a; encore_env_set("RECOMP_MENU_LOOK", i ? "graffiti" : "classic");
  options_set("RECOMP_MENU_LOOK", i ? "graffiti" : "classic"); }
int dk_menu_look(void) { return look_get(0); }
/* PAUSE GAME IN MENU (D1): the settings file's menu_pause key is the
 * store (default on); the setter also pushes the live value into the
 * hold's runtime in the kernel, so turning it off from inside the
 * menu releases a hold already in progress, and the value the
 * present hooks act on is the one sampled when the menu opens. */
static int s_pause_cache = -1;
static int  pause_get(intptr_t a) { (void)a; if (s_pause_cache < 0) s_pause_cache = cfg_get("menu_pause", 1) != 0; return s_pause_cache; }
static void pause_set(intptr_t a, int on)
{ (void)a; on = !!on; s_pause_cache = on; cfg_set("menu_pause", on); menu_pause_set_enabled(on); }
/* Rows that only matter while another row is on are dimmed and
 * skipped while it is off, rather than left live with a tip that
 * says they do nothing (the INFO/BUTTON enabled() rule the imgui
 * front-end already draws). The getters are the rows' own. */
static int fps_shown(intptr_t a) { (void)a; return dk_ui_fps_state(); }
static int scale_is_auto(intptr_t a) { (void)a; return scale_get(0) == 0; }
static void preset_run(intptr_t a);

static const DkRow k_display_rows[] = {
    SECTION("PRESETS"),
    { "PERFORMANCE", R_BUTTON, "One tap for speed: render scale 1X, anisotropy 2X, post anti-aliasing and sharpen off, precise depth off, the auto scale budget at 11 MS. fast_gpu stays on, as in every preset. Each setting is written through its own row's setter, so it lives and is kept exactly as if you had set it by hand. RESET ALL SETTINGS on the INFO page still puts everything back.", PRESET_PERFORMANCE, NULL, NULL, NULL, NULL, 0, NULL, NULL, NULL, preset_run, 0 },
    { "BALANCED", R_BUTTON, "One tap for the middle way: render scale AUTO, anisotropy 4X, post anti-aliasing on, sharpen LOW, precise depth off, the auto scale budget at 14 MS. fast_gpu stays on, as in every preset. Each setting is written through its own row's setter, so it lives and is kept exactly as if you had set it by hand. RESET ALL SETTINGS on the INFO page still puts everything back.", PRESET_BALANCED, NULL, NULL, NULL, NULL, 0, NULL, NULL, NULL, preset_run, 0 },
    { "QUALITY", R_BUTTON, "One tap for the sharpest picture: render scale MAX, anisotropy 16X, post anti-aliasing on, sharpen MED, precise depth on (from the next start), the auto scale budget at 20 MS. fast_gpu stays on, as in every preset. Each setting is written through its own row's setter, so it lives and is kept exactly as if you had set it by hand. RESET ALL SETTINGS on the INFO page still puts everything back.", PRESET_QUALITY, NULL, NULL, NULL, NULL, 0, NULL, NULL, NULL, preset_run, 0 },
    SECTION("FRAME"),
#if defined(XBOXRECOMP_ENCORE_MENU)
    CHOICE_NS("RENDER SCALE (RESTART)", "How much detail the picture is drawn with inside, before it is shown at the screen's size: a whole multiple of the Xbox's 640x480. Higher is sharper and works the phone harder; 2X is the default. The renderer sizes its pictures once at start, so a pick applies from the next start. Kept in the settings file.", gscale_get, gscale_set, k_gscale_choices),
#else
    CHOICE("RENDER SCALE", "How much detail the picture is drawn with inside, before it is shown at the screen's size. Auto follows the screen; Max is the sharpest and the slowest. Applies at once and is kept in options.txt.", scale_get, scale_set, k_scale_choices),
#endif
    CHOICEA_NS("AUTO SCALE GPU BUDGET (RESTART)", "How much GPU time a frame may take before Auto render scale steps the picture down to hold the frame rate, and how far under it frames must run before it steps back up. Only matters while RENDER SCALE is AUTO, and the row is dimmed otherwise. The renderer reads it when the scale is set up, so it applies from the next start. Kept in options.txt.", gpubudget_get, gpubudget_set, k_gpubudget_choices, 0, scale_is_auto),
    CHOICE("FRAME RATE", "The fastest the picture may change, in frames per second. 30 holds each picture for two frames: an even cadence at full game speed, which smooths scenes that wobble between rates -- heavy scenes run no faster for it, and the menu redraws at the capped rate while it is on. Applies at once and is kept in options.txt.", fpscap_get, fpscap_set, k_fpscap_choices),
    CHECK_NS("VSYNC (RESTART)", "Wait for the screen's refresh before showing each frame: on is smooth and tear-free; off shows each frame the moment it is ready, which can tear. The swapchain is built with it, so it applies from the next start. Kept in the settings file and options.txt.", vsync_get, vsync_set),
#if defined(XBOXRECOMP_ENCORE_MENU)
    CHECK_NS("EVEN FRAMES (RESTART)", "Each frame is finished ahead of its moment, and the phone is told when to show it, so that all of them stay up for the same time. Most is gained in the cities on a fast screen. On is the default; off is how it was up to 0.7.5. Applies from the next start. Kept in options.txt.", even_get, even_set),
#endif
    CHECK("SHOW FRAME RATE", "A small counter in the corner of the picture: frames shown each second. SHOW FRAME TIME (MS) and SHOW DRAWS (DRW/F), the two rows under this one, can each add a figure under the number. Applies at once and is kept in options.txt.", fps_get, fps_set),
    { "SHOW FRAME TIME (MS)", R_CHECK, "Add the longest gap between two frames, in milliseconds, under the frame rate counter's number: a stutter shows here even while the rate reads high. It appears only while SHOW FRAME RATE is on, and the row is dimmed until then. Applies at once and is kept in options.txt.", 0, fps_shown, fpsms_get, fpsms_set, NULL, 0, NULL, NULL, NULL, NULL, 0 },
    { "SHOW DRAWS (DRW/F)", R_CHECK, "Add the draws in each frame, averaged over the counter's half second, under the frame rate counter's number: the heavier a scene is to draw, the higher it reads. It appears only while SHOW FRAME RATE is on, and the row is dimmed until then. Applies at once and is kept in options.txt.", 0, fps_shown, fpsdrw_get, fpsdrw_set, NULL, 0, NULL, NULL, NULL, NULL, 0 },
    SECTION("MENU"),
    CHOICE("MENU LOOK", "How this menu looks. CLASSIC is the menu as it has always been; GRAFFITI draws it in Encore's sprayed style, sprays the selected row on like paint, drips and all, and lets the triggers step between a page's sections. Only the look changes, never a setting. Applies at once and is kept in options.txt.", look_get, look_set, k_look_choices),
    CHECK("PAUSE GAME IN MENU", "While this menu is open, the game itself pauses: its timer stops, nothing moves, and no time is owed when you close the menu -- play resumes from the moment you left it, with no jump. The music pauses with it and picks up where it left off. Off: the game runs on behind the menu, as it always has. Applies at once; kept in the settings file.", pause_get, pause_set),
};

/* Graphics */
#if defined(__ANDROID__)
static const char *k_wide_choices[] = { "4:3", "STRETCH", "TRUE WIDE", "TRUE WIDE 21:9" };
#else
static const char *k_wide_choices[] = { "4:3", "STRETCH", "TRUE WIDE" };
#endif
/* The ones that wait for the next start say so, as the rows marked
 * (RESTART) do: one picked and not there yet read as in force (Dec 31,
 * 2026, TRUE WIDE 21:9 over a picture with bars). Which they are depends
 * on the shape this start has. */
static void wide_names(void)
{
    static const char *const later[] = { "4:3 (RESTART)", "STRETCH (RESTART)", "TRUE WIDE (RESTART)", "TRUE WIDE 21:9 (RESTART)" };
    static const char *const live[] = { "4:3", "STRETCH", "TRUE WIDE", "TRUE WIDE 21:9" };
    int i;
    for (i = 0; i < (int)(sizeof k_wide_choices / sizeof k_wide_choices[0]); i++)
        k_wide_choices[i] = i != s_wide_live && (i >= 2 || s_wide_live >= 2) ? later[i] : live[i];
}
static int  wide_get(intptr_t a)
{ (void)a; wide_choice_init(); wide_names(); return s_wide_choice; }
static void wide_set(intptr_t a, int i)
{ int on = i != 0, stretch = i != 2;   /* 4:3 stores stretch=1: widescreen on alone is never true wide */
#if defined(__ANDROID__)
  int ultra = i == 3;                  /* TRUE WIDE 21:9: a true wide, not a stretch */
  if (ultra) stretch = 0;
#endif
  (void)a;
  wide_choice_init();
  s_wide_choice = i;
  if (s_wide_live != 2 && i != 2
#if defined(__ANDROID__)
      && s_wide_live != 3 && i != 3    /* 21:9 is a TRUE WIDE change: from the next start, like 2 */
#endif
      ) {
      /* 4:3 and STRETCH, live as shipped. */
      s_wide_live = i;
      nv2a_set_widescreen(on); nv2a_set_wide_stretch(stretch);
      encore_env_set("RECOMP_WIDESCREEN", on ? "1" : "0");
  }
  fprintf(stderr, "[WIDE] wide_set: choice %d, live %d%s\n", i, s_wide_live,
          i == s_wide_live ? "" : " (from the next start)");
  cfg_set("widescreen", on); options_set_int("widescreen", on);
  cfg_set("stretch", stretch); options_set_int("stretch", stretch);
#if defined(__ANDROID__)
  cfg_set("ultrawide", ultra);         /* the GL picture's own key: picture 2 reads it back */
#endif
  /* A pre-merge stretch line reads as widescreen on at the next
   * start; a widescreen choice made here must retire it, or the
   * choice (off, especially) would be overridden by the migration.
   * The live environment is left alone when the choice is pending:
   * the presenter reads RECOMP_WIDESCREEN. */
  if (i == s_wide_live)
      encore_env_set("JSRF_WIDE_STRETCH", NULL);
  options_set("JSRF_WIDE_STRETCH", NULL); }
static int  wshud_get(intptr_t a)
{ (void)a; const char *e = encore_env_get("RECOMP_WS_HUD"); return !(e && e[0] == '0'); }
static void wshud_set(intptr_t a, int on)
{ (void)a; encore_env_set("RECOMP_WS_HUD", on ? "1" : "0"); options_set("RECOMP_WS_HUD", on ? "1" : "0"); }
static int  wshold_get(intptr_t a)
{ (void)a; const char *e = encore_env_get("RECOMP_WS_HOLD43"); return !(e && e[0] == '0'); }
static void wshold_set(intptr_t a, int on)
{ (void)a; encore_env_set("RECOMP_WS_HOLD43", on ? "1" : "0"); options_set("RECOMP_WS_HOLD43", on ? "1" : "0"); }
static int  wscull_get(intptr_t a)
{ (void)a; const char *e = encore_env_get("RECOMP_WS_CULLING"); return e && e[0] == '1'; }
static void wscull_set(intptr_t a, int on)
{ (void)a; encore_env_set("RECOMP_WS_CULLING", on ? "1" : "0"); options_set("RECOMP_WS_CULLING", on ? "1" : "0"); }
static int  wsmenus_get(intptr_t a)
{ (void)a; const char *e = encore_env_get("RECOMP_WIDE_MENUS"); return e && e[0] == '1'; }
static void wsmenus_set(intptr_t a, int on)
{ (void)a; encore_env_set("RECOMP_WIDE_MENUS", on ? "1" : "0"); options_set("RECOMP_WIDE_MENUS", on ? "1" : "0"); }
/* Precise depth: options.txt's precise_depth, exported by the launcher as
 * RECOMP_DK_PRECISE_DEPTH, which the renderer reads once before its first
 * depth buffer (nv2a_dk.c, zrev_on). Off unless it reads 1. */
static int  pdepth_get(intptr_t a)
{ (void)a; const char *e = encore_env_get("RECOMP_DK_PRECISE_DEPTH"); return e && e[0] == '1'; }
static void pdepth_set(intptr_t a, int on)
{ (void)a; encore_env_set("RECOMP_DK_PRECISE_DEPTH", on ? "1" : "0"); options_set("precise_depth", on ? "1" : "0"); }
/* The see-through fix (dk_seethru.h): the renderer's own switch,
 * read at every draw, so the row is live. Off by default since issue
 * #83; RECOMP_DK_SEETHRU in options.txt is its store. */
static int  seethru_get(intptr_t a) { (void)a; return dk_ui_seethru(); }
static void seethru_set(intptr_t a, int on)
{ (void)a; dk_ui_request_seethru(on);
  encore_env_set("RECOMP_DK_SEETHRU", on ? "1" : "0"); options_set("RECOMP_DK_SEETHRU", on ? "1" : "0"); }
/* Read once by the renderer at start, so the row only stores it. */
static int s_dxtfix = -1;
static int  dxtfix_get(intptr_t a)
{
    (void)a;
    if (s_dxtfix < 0) {
        const char *e = encore_env_get("RECOMP_DK_DXT_FIX");
        s_dxtfix = e && *e && *e != '0';
    }
    return s_dxtfix;
}
static void dxtfix_set(intptr_t a, int on)
{
    (void)a;
    s_dxtfix = on != 0;
    encore_env_set("RECOMP_DK_DXT_FIX", on ? "1" : "0");
    options_set_int("RECOMP_DK_DXT_FIX", on != 0);
}
static const char *k_aniso_choices[] = { "OFF", "2X", "4X", "8X", "16X" };
static const char *k_aniso_values[]  = { "0", "2", "4", "8", "16" };
/* The stored choice (RECOMP_DK_ANISO in options.txt, exported to the
 * environment by the launcher), resolved once. The renderer's sampler
 * index is only the fallback for "never set": it latches at first use,
 * so reading it back after a change would show the old level for the
 * rest of the session while options.txt already holds the new one. */
static int s_aniso_choice = -1;
static int  aniso_get(intptr_t a)
{
    (void)a;
    if (s_aniso_choice < 0) {
        const char *e = encore_env_get("RECOMP_DK_ANISO");
        int i;
        s_aniso_choice = dk_ui_aniso_index();
        if (e)
            for (i = 0; i < 5; i++)
                if (!strcmp(e, k_aniso_values[i])) { s_aniso_choice = i; break; }
    }
    return s_aniso_choice;
}
static void aniso_set(intptr_t a, int i)
{ (void)a; s_aniso_choice = i; encore_env_set("RECOMP_DK_ANISO", k_aniso_values[i]); options_set("RECOMP_DK_ANISO", k_aniso_values[i]); }
/* HUD style: the overlay draws Deck in place of the game's
 * health bar, cans and speed meter (port/recomp_manual.c catches them).
 * Weak, so a build without the port's half links and keeps the game's. */
__attribute__((weak)) int  xbox_hud_style(void);
__attribute__((weak)) int  xbox_hud_style(void) { return 0; }
__attribute__((weak)) void xbox_hud_set_style(int style);
__attribute__((weak)) void xbox_hud_set_style(int style) { (void)style; }
static const char *k_hud_choices[] = { "CLASSIC", "DECK" };
static int  hudstyle_get(intptr_t a) { (void)a; return xbox_hud_style() == 0 ? 0 : 1; }
static void hudstyle_set(intptr_t a, int i)
{
    char v[4];
    int style = i == 0 ? 0 : 3;   /* menu index to style: CLASSIC or DECK */
    (void)a;
    xbox_hud_set_style(style);
    snprintf(v, sizeof v, "%d", style);
    encore_env_set("RECOMP_DK_HUD", v);
    options_set_int("RECOMP_DK_HUD", style);
}
/* The Deck's tape label: the rider (SIDE B until the port can read one)
 * or the track playing, from the same names the kernel publishes.
 * The settings file's tape_label key is the store; the overlay reads it
 * every frame, so it is cached like the other per-frame rows. */
static const char *k_tape_choices[] = { "SKATER", "TRACK" };
static int  tape_get(intptr_t a)
{ (void)a; if (s_tape_cache < 0) s_tape_cache = cfg_get("tape_label", 1) ? 1 : 0; return s_tape_cache; }
static void tape_set(intptr_t a, int i) { (void)a; cfg_set("tape_label", i ? 1 : 0); }
int dk_menu_tape_track(void) { return tape_get(0); }
/* The engine's HUD-hide flag (item 39, the White button): while it
 * is set the front-end draws no host HUD at all. */
int dk_menu_hud_hidden(void) { return recomp_hud_hidden(); }
/* The Deck's location strip, bottom left: the area you are skating in.
 * The settings file's hud_location key, read every frame, so cached. */
static int  loc_get(intptr_t a) { (void)a; if (s_loc_cache < 0) s_loc_cache = cfg_get("hud_location", 1) != 0; return s_loc_cache; }
static void loc_set(intptr_t a, int on) { (void)a; cfg_set("hud_location", !!on); }
int dk_menu_hud_location(void) { return loc_get(0); }
/* The Deck's mission line, above it: the hud_mission key. */
static int  mis_get(intptr_t a) { (void)a; if (s_mis_cache < 0) s_mis_cache = cfg_get("hud_mission", 1) != 0; return s_mis_cache; }
static void mis_set(intptr_t a, int on) { (void)a; cfg_set("hud_mission", !!on); }
int dk_menu_hud_mission(void) { return mis_get(0) && hudstyle_get(0) != 0; }
/* The full screens the Deck draws in the game's place (port/hud_page.h):
 * the loading_screen, briefing_screen, pause_screen and garage_screen keys, 1 Encore's, 0 the game's own. */
static const char *k_page_choices[] = { "GAME'S OWN", "ENCORE" };
static int  pgload_get(intptr_t a) { (void)a; if (s_pgload_cache < 0) s_pgload_cache = cfg_get("loading_screen", 1) != 0; return s_pgload_cache; }
static void pgload_set(intptr_t a, int i) { (void)a; cfg_set("loading_screen", i == 1); }
static int  pgpause_get(intptr_t a) { (void)a; if (s_pgpause_cache < 0) s_pgpause_cache = cfg_get("pause_screen", 1) != 0; return s_pgpause_cache; }
static void pgpause_set(intptr_t a, int i) { (void)a; cfg_set("pause_screen", i == 1); }
static int  pgbrief_get(intptr_t a) { (void)a; if (s_pgbrief_cache < 0) s_pgbrief_cache = cfg_get("briefing_screen", 1) != 0; return s_pgbrief_cache; }
static void pgbrief_set(intptr_t a, int i) { (void)a; cfg_set("briefing_screen", i == 1); }
static int  pggarage_get(intptr_t a) { (void)a; if (s_pggarage_cache < 0) s_pggarage_cache = cfg_get("garage_screen", 1) != 0; return s_pggarage_cache; }
static void pggarage_set(intptr_t a, int i) { (void)a; cfg_set("garage_screen", i == 1); }
/* The cassette the players of a split screen share: the split_hud key, likewise. */
static int  splithud_get(intptr_t a) { (void)a; if (s_splithud_cache < 0) s_splithud_cache = cfg_get("split_hud", 1) != 0; return s_splithud_cache; }
static void splithud_set(intptr_t a, int i) { (void)a; cfg_set("split_hud", i == 1); }
/* Two players side by side, or stacked: the split_layout key. */
static const char *k_stack_choices[] = { "SIDE BY SIDE", "STACKED" };
static int  stacked_get(intptr_t a) { (void)a; if (s_stacked_cache < 0) s_stacked_cache = cfg_get("split_layout", 0) == 1; return s_stacked_cache; }
static void stacked_set(intptr_t a, int i) { (void)a; cfg_set("split_layout", i == 1); }
int dk_menu_split_stacked(void) { return stacked_get(0); }
int dk_menu_split_hud(void)    { return splithud_get(0) && hudstyle_get(0) != 0; }
int dk_menu_page_garage(void)  { return pggarage_get(0) && hudstyle_get(0) != 0; }
int dk_menu_page_brief(void)   { return pgbrief_get(0) && hudstyle_get(0) != 0; }
int dk_menu_page_loading(void) { return pgload_get(0) && hudstyle_get(0) != 0; }
int dk_menu_page_pause(void)   { return pgpause_get(0) && hudstyle_get(0) != 0; }
/* The live soul indicator (port/soul_live.h): the settings file's
 * soul_indicator key, read every frame by the flow step's lazy
 * read, so cached here like its HUD neighbours. Off by default:
 * the HUD is the game's until the player asks for the badge. */
static int s_soulind_cache = -1;
static int  soulind_get(intptr_t a) { (void)a; if (s_soulind_cache < 0) s_soulind_cache = cfg_get("soul_indicator", 0) != 0; return s_soulind_cache; }
static void soulind_set(intptr_t a, int on) { (void)a; s_soulind_cache = !!on; cfg_set("soul_indicator", !!on); }
/* The Encore phone: whether it is there at all, and its cover and charm,
 * which its own SETUP page turns over. The settings file's phone,
 * phone_cover and phone_charm keys, read every frame, so cached. */
static const char *const k_phone_covers[PH_COVERS] = { "PEARL", "DECK", "SPRAY", "CYAN", "SILVER" };    /* SILVER was WATCH in v0.7.2, before there was a watch */
static const char *const k_phone_shells[PH_SHELLS] = { "PHONE", "WATCH", "RADIO BOX" };
static const char *const k_phone_charms[PH_CHARMS] = { "CASSETTE", "SPRAY CAN", "WHEEL", "RICE BALL", "NONE" };
static int  phone_get(intptr_t a) { (void)a; if (s_phone_cache < 0) s_phone_cache = cfg_get("phone", 0) != 0; return s_phone_cache; }
static float s_pplace[2] = { -2, -2 };          /* -2: not read yet */
static int s_pplace_moved;                      /* bit n: s_pplace[n] isn't written down yet */
static const char *const k_pplace_key[2] = { "phone_place", "phone_place_touch" };   /* thousandths; -1: never moved */
float dk_menu_phone_place(int touch)
{
    const int t = touch != 0;
    if (s_pplace[t] < -1.5f) { const int v = cfg_get(k_pplace_key[t], -1); s_pplace[t] = v < 0 || v > 1000 ? -1 : v / 1000.0f; }
    return s_pplace[t];
}
void dk_menu_phone_place_set(int touch, float part)
{ s_pplace[touch != 0] = part < 0 ? -1 : part > 1 ? 1 : part; s_pplace_moved |= 1 << (touch != 0); }
void dk_menu_phone_place_keep(void)
{
    for (int t = 0; t < 2; t++) if (s_pplace_moved >> t & 1) cfg_set(k_pplace_key[t], s_pplace[t] < 0 ? -1 : (int)(s_pplace[t] * 1000 + 0.5f));
    s_pplace_moved = 0;
}
static void phone_set(intptr_t a, int on) { (void)a; cfg_set("phone", !!on); }
int dk_menu_phone_on(void) { return phone_get(0); }
int dk_menu_phone_shell(void)
{ if (s_pshell_cache < 0) s_pshell_cache = cfg_get("phone_shell", 0); return s_pshell_cache < 0 || s_pshell_cache >= PH_SHELLS ? 0 : s_pshell_cache; }
int dk_menu_phone_cover(void)
{ if (s_pcover_cache < 0) s_pcover_cache = cfg_get("phone_cover", 0); return s_pcover_cache < 0 || s_pcover_cache >= PH_COVERS ? 0 : s_pcover_cache; }
int dk_menu_phone_charm(void)
{ if (s_pcharm_cache < 0) s_pcharm_cache = cfg_get("phone_charm", 0); return s_pcharm_cache < 0 || s_pcharm_cache >= PH_CHARMS ? 0 : s_pcharm_cache; }
int dk_menu_phone_sounds(void) { if (s_psound_cache < 0) s_psound_cache = cfg_get("phone_sounds", 1) != 0; return s_psound_cache; }
int dk_menu_phone_home(void) { if (s_phome_cache < 0) s_phome_cache = cfg_get("phone_home", 0) == 1; return s_phome_cache; }
/* ── Brightness (D4) ───────────────────────────────────────────────
 * The settings file's brightness key holds hundredths (70..150);
 * the value is pushed live into port/recomp_manual.c, where the
 * gamma wrap's captured ramp lives, and both renderers' post
 * passes read the pair every frame. At 100 with an identity ramp
 * the passes are skipped entirely. */
__attribute__((weak)) void  encore_brightness_set(float b);
__attribute__((weak)) float encore_brightness_value(void);
static const char *k_bright_choices[] = { "0.70", "0.75", "0.80", "0.85", "0.90", "0.95", "1.00", "1.05", "1.10", "1.15", "1.20", "1.25", "1.30", "1.35", "1.40", "1.45", "1.50" };
static int s_bright_cache = -1;
static int  bright_centi(void) { if (s_bright_cache < 0) s_bright_cache = cfg_get("brightness", 100); return s_bright_cache < 70 ? 70 : s_bright_cache > 150 ? 150 : s_bright_cache; }
static int  bright_get(intptr_t a) { (void)a; return (bright_centi() - 70 + 2) / 5; }
static void bright_set(intptr_t a, int i)
{ (void)a; if (i < 0) i = 0; if (i > 16) i = 16; s_bright_cache = 70 + i * 5; cfg_set("brightness", s_bright_cache);
  if (encore_brightness_set) encore_brightness_set(s_bright_cache / 100.0f); }
/* Push the stored value at menu open, like the audio rows. */
static void brightness_seed(void)
{
    if (encore_brightness_set) encore_brightness_set(bright_centi() / 100.0f);
}
/* ── Settings presets (port/settings_presets.h) ────────────────────
 * Three one-tap bundles over existing settings, applied through the
 * rows' own setters, so each write lives and persists exactly as if
 * the player had set it by hand. The glue turns the header's abstract
 * values into each platform's setter arguments; nothing else here
 * knows the table. No preset RESET row: RESET ALL SETTINGS (FILE
 * page) already does that job. */
static void preset_set_one(void *ctx, int setting, int value)
{
    (void)ctx;
    switch (setting) {
    case PSET_SCALE:
#if defined(XBOXRECOMP_ENCORE_MENU)
        /* Android's GL scale is a plain multiple: AUTO reads as its
         * 2X default, MAX as its 4X top. */
        gscale_set(0, value == PSET_SCALE_1X ? 0 : value == PSET_SCALE_4X
                      || value == PSET_SCALE_MAX ? 3 : value == PSET_SCALE_2X ? 1 : 1);
#else
        scale_set(0, value == PSET_SCALE_AUTO ? 0 : value == PSET_SCALE_MAX ? 1
                     : value == PSET_SCALE_1X ? 2 : value == PSET_SCALE_2X ? 4 : 6);
#endif
        break;
    case PSET_ANISO:
#if defined(XBOXRECOMP_ENCORE_MENU)
        ganiso_set(0, value);
#else
        aniso_set(0, value);
#endif
        break;
    case PSET_POST_AA:       postaa_set(0, value);    break;
    case PSET_SHARPEN:       postsharp_set(0, value); break;
    case PSET_PRECISE_DEPTH: pdepth_set(0, value);    break;
    case PSET_FAST_GPU:      switch_reset(&k_sw[SW_FASTGPU], value); break;
    case PSET_GPU_BUDGET:    gpubudget_set(0, value); break;
    default: break;
    }
}
static void preset_run(intptr_t a)
{
    if (preset_apply((int)a, preset_set_one, NULL) > 0)
        fprintf(stderr, "[MENU] preset %s applied\n", k_preset_names[(int)a]);
}

static const DkRow k_graphics_rows[] = {
    SECTION("SCREEN SHAPE"),
    CHOICE("WIDESCREEN", "4:3 shows the game's picture at its own shape, with black bars at the sides. STRETCH fills the whole screen with the 4:3 picture stretched to fit. TRUE WIDE shows more of the scene at the sides with nothing stretched. Split screen and some setup screens are not fully tested yet. 4:3 and STRETCH apply at once; a change to or from TRUE WIDE applies from the next start. Kept in the settings file and options.txt.", wide_get, wide_set, k_wide_choices),
    CHECK_NS("HUD AT SCREEN EDGES (RESTART)", "In TRUE WIDE, move the health bar, gauge and spray count out to the screen's edges instead of leaving them where the 4:3 picture had them. Off leaves the whole cluster in the middle. The setting is read at start, so it applies from the next start. Kept in options.txt.", wshud_get, wshud_set),
    CHECK_NS("HOLD 4:3 SCREENS (RESTART)", "In TRUE WIDE, keep character select at 4:3, and the VS and graffiti setup screens the same way. Those setup screens are not fully tested yet. Menus and pause are not held. Off squeezes those setup screens too. While WIDE MENUS is on, this does not hold its screens: the wide menus lay those screens out instead. The setting is read at start, so it applies from the next start. Kept in options.txt.", wshold_get, wshold_set),
    CHECK_NS("WIDE CULLING (RESTART)", "In TRUE WIDE, keep scenery at the sides of the screen drawn instead of letting the game cull it for the 4:3 picture, so less pops in at the edges. Off by default: the extra scenery can slow heavy areas noticeably. The setting is read at start, so it applies from the next start. Kept in options.txt.", wscull_get, wscull_set),
    CHECK_NS("WIDE MENUS (RESTART)", "In TRUE WIDE, lay the menus out for the wide screen instead of squeezing them into the middle of it: the pause menus spread to the edges, the loading and list menus fill the sides, the result screens' choices sit under the banner's end, and the title is shown wide. While this is on, HOLD 4:3 SCREENS does not hold its screens. Off by default for now. The setting is read at start, so it applies from the next start. Kept in options.txt.", wsmenus_get, wsmenus_set),
    SECTION("PICTURE"),
    CHECK_NS("SMOOTH CUT-OUT EDGES (RESTART)", "Removes the dark outline that leaves, fences and other cut-out textures pick up when the picture is drawn above 1x. Those textures are re-encoded once as they load, which takes a little more memory. Off is the original look. Applies from the next start; kept in options.txt.", dxtfix_get, dxtfix_set),
#if defined(XBOXRECOMP_ENCORE_MENU)
    CHOICE_NS("TEXTURE ANISOTROPY (RESTART)", "Sharper textures at glancing angles, up to the chosen level; 16X is the default. The renderer reads it once at start, so it applies from the next start. Kept in the settings file.", ganiso_get, ganiso_set, k_aniso_choices),
#else
    CHOICE_NS("TEXTURE ANISOTROPY (RESTART)", "Sharper textures at glancing angles, up to the chosen level. The renderer's samplers are built with it, so it applies from the next start. Kept in options.txt. Your options.txt aniso choice is honoured until you change this.", aniso_get, aniso_set, k_aniso_choices),
#endif
    CHECK("SEE-THROUGH FIX", "Characters and moving objects show through glass and water instead of being hidden by them: a see-through surface that writes depth is drawn without depth writes, so what is behind it is drawn through it, tinted where the surface was drawn first. Draws with no alpha test are left as the game draws them. Off by default: it can turn characters black or white. Applies at once; kept in options.txt.", seethru_get, seethru_set),
    CHECK_NS("PRECISE DEPTH (RESTART)", "Keep the picture's depth far more precisely than the Xbox's 24 bits, for distant windows, signs and panels that flicker against the wall they sit on as the camera moves. It doubles the memory the depth takes, and what it costs the console's GPU is not measured yet, so it is off by default. The depth is set up at start, so it applies from the next start. Kept in options.txt.", pdepth_get, pdepth_set),
    CHOICE("BRIGHTNESS", "How bright the picture is: a curve over the whole picture that keeps black at black and white at white and lifts or drops everything between. 1.00 is the game as it has always looked. The game's own gamma ramp, if it ever asks for one that is not the plain ramp, is applied under this. Applies at once; kept in the settings file.", bright_get, bright_set, k_bright_choices),
    SECTION("POST-PROCESSING"),
    CHOICE("CRT FILTER", "The texture of a CRT television over the picture: fine dark lines between the picture's rows and the colour grille a tube's mask makes, stronger towards MAX. Applies at once; kept in options.txt.", postcrt_get, postcrt_set, k_post_choices),
    CHOICE("VIGNETTE", "The picture's corners and edges fall off into shadow, as a tube's light does; the middle is untouched. Stronger towards MAX. Applies at once; kept in options.txt.", postvig_get, postvig_set, k_post_choices),
    CHOICE("ANTI-ALIASING", "Smooths the jagged edges where shapes meet in the picture: edges are found and filtered along their run, while flat areas and fine detail are left alone. Applies at once; kept in options.txt.", postaa_get, postaa_set, k_post_aa_choices),
    CHOICE("SHARPEN", "Adds edge definition back to the picture, sharpening detail against a softened copy of itself; the dose is stronger towards HIGH. Applies at once; kept in options.txt.", postsharp_get, postsharp_set, k_post_sharp_choices),
    SECTION("HUD"),
    CHOICE("HUD STYLE", "CLASSIC is the game's own HUD. DECK is Encore's own look: a cassette deck with sprayed paint, and the song or your skater on its label (TAPE LABEL). DECK is the default. It is drawn by the port, not taken from the game, and takes over a piece only while the game is drawing it for one player; SPLIT SCREEN HUD has two to four. Anything the port cannot read safely stays CLASSIC. The rest of the HUD stays the game's for now. Applies at once; kept in options.txt. The White button (the right shoulder on a modern pad) hides the whole HUD in play and brings it back, whichever style is set.", hudstyle_get, hudstyle_set, k_hud_choices),
    CHOICE("TAPE LABEL", "What the DECK HUD's cassette label shows. TRACK is the name of the song playing, running past when it is long; it needs SHOW TRACK NAMES on (Music page), and shows SIDE B until a song is named. SKATER is the name of the skater you are playing as, and follows a change of skater. TRACK is the default. Applies at once; kept in the settings file.", tape_get, tape_set, k_tape_choices),
    CHOICE("SPLIT SCREEN HUD", "ENCORE has one slim cassette on the line between two to four players: each one's name, cans, boost, score and pickup, or place and lap, and in a race how far each has got. GAME'S OWN is the game's. ENCORE needs the DECK HUD, and is the default. Anything else in split screen is the game's either way. Applies at once; kept in the settings file.", splithud_get, splithud_set, k_page_choices),
    CHOICE("SPLIT SCREEN LAYOUT", "How two players share the screen. SIDE BY SIDE is the game's way, and the default. STACKED has one above the other: each sees more to the sides and less up and down, and the shared cassette runs along the line between them. Three and four players are the game's either way, and all split screen is shown 4:3. Applies at once, though it is best set before a match; kept in the settings file.", stacked_get, stacked_set, k_stack_choices),
    CHECK("SHOW LOCATION", "The DECK HUD names the area you are skating in, bottom left, for as long as you are there: Dogenzaka Hill, 99th Street and the rest, the garage and the parks too. Off leaves it out. Only areas the port can name show; others show nothing. Applies at once; kept in the settings file.", loc_get, loc_set),
    CHECK("SHOW MISSION", "The DECK HUD keeps the mission's line up above it: what the game last asked you to do.", mis_get, mis_set),
    CHOICE("LOADING SCREEN", "ENCORE is a small tape turning in the corner while the game loads. GAME'S OWN is the game's. ENCORE needs the DECK HUD, one player and English, and is the default. Applies at once; kept in the settings file.", pgload_get, pgload_set, k_page_choices),
    CHOICE("MISSION BRIEFING", "ENCORE has the area across a wall at the start of a mission, with the course painted on it and what to do on tape. GAME'S OWN is the game's. ENCORE needs the DECK HUD, one player and English, and is the default. Applies at once; kept in the settings file.", pgbrief_get, pgbrief_set, k_page_choices),
    CHOICE("GARAGE MENU", "ENCORE has the Garage's menu, settings, practice, music and test runs in wet paint and on tape, on the pause's wall; there up and down move through a list as left and right do. GAME'S OWN is the game's. Saving, choosing a skater and graffiti are the game's either way. ENCORE needs the DECK HUD, one player and English, and is the default. Applies at once; kept in the settings file.", pggarage_get, pggarage_set, k_page_choices),
    CHOICE("PAUSE SCREEN", "ENCORE has the choices in wet paint and on tape beside the game's own map, which the right stick still turns, the GG notebook on a wall and the skaters as a rack of tapes. GAME'S OWN is all the game's. ENCORE needs the DECK HUD, one player and English, and is the default. Applies at once; kept in the settings file.", pgpause_get, pgpause_set, k_page_choices),
    CHECK("SOUL INDICATOR", "While a graffiti soul challenge is under way and on track, the soul's badge shows at the bottom left of the HUD, in every HUD style; it turns red when the challenge fails, and fades out when the soul is awarded. The challenge is read from the mission's own script, so the badge only ever shows what the game itself knows. Off by default. Applies at once; kept in the settings file.", soulind_get, soulind_set),
    CHECK("FLIP PHONE", "A 2002 flip phone on the D-pad, up while you skate; it never stops the game. Up opens it, Up and Down pick, Right goes in, Left goes back and shuts it. It has your music, the HUD's switches, the volume, and a cover and charm of its own under SETUP, where SHELL makes it a watch or a radio box. GRAFFITI there picks the design you spray, one size at a time, as CHANGE GRAFFITI does. MAP is the pause screen's map with you, the souls and the spots left to spray on it, and HOME in SETUP puts it in the tape's place. PLACE there slides the phone to anywhere across the screen. SKATER changes who you are with none of the game's screens; the area starts again. With the on-screen controls, PHONE beside the gear opens it, and it works by touch. It shuts by itself when you are hit, spray or a race starts. Off is the default while it is new. Kept in the settings file.", phone_get, phone_set),
};

/* Controller */
static const char *k_feel_choices[] = { "ORIGINAL", "CLOSE" };
static const char *k_boost_choices[] = { "CLASSIC", "HOLD" };
static int  boost_get(intptr_t a) { (void)a; return nv_window_pref_boost_hold(); }
static void boost_set(intptr_t a, int i) { (void)a; s_boost_hold = i == 1; cfg_set("boost_hold", s_boost_hold); }
static const char *k_steer_choices[] = { "ORIGINAL", "1.5X", "2X", "2.5X", "3X", "4X", "5X", "6X" };
static int  asteer_get(intptr_t a) { (void)a; return steer_step(nv_window_pref_air_steer()); }
static void asteer_set(intptr_t a, int i) { (void)a; s_air_steer = k_steer_pct[i < 0 || i >= STEER_STEPS ? 0 : i]; cfg_set("air_steering", s_air_steer); }
static int  bsteer_get(intptr_t a) { (void)a; return steer_step(nv_window_pref_boost_steer()); }
static void bsteer_set(intptr_t a, int i) { (void)a; s_boost_steer = k_steer_pct[i < 0 || i >= STEER_STEPS ? 0 : i]; cfg_set("boost_steering", s_boost_steer); }
static int  adash_get(intptr_t a) { (void)a; return nv_window_pref_air_dash(); }
static void adash_set(intptr_t a, int on) { (void)a; s_air_dash_on = !!on; cfg_set("air_dash", s_air_dash_on); }
static const char *k_shuffle_mode_choices[] = { "ORIGINAL", "ENHANCED", "COMBO" };
static const char *k_shuffle_pct_choices[] = { "50%", "60%", "70%", "80%", "90%", "100%", "110%", "120%",
                                               "130%", "140%", "150%", "160%", "170%", "180%", "190%", "200%",
                                               "210%", "220%", "230%", "240%", "250%", "260%", "270%", "280%",
                                               "290%", "300%" };
static int  shmode_get(intptr_t a) { (void)a; return nv_window_pref_shuffle_mode(); }
static void shmode_set(intptr_t a, int i) { (void)a; s_shuffle_mode = i > 0 && i < 3 ? i : 0; cfg_set("shuffle_mode", s_shuffle_mode); }
static int  shsteer_get(intptr_t a) { (void)a; return shuffle_pct_step(nv_window_pref_shuffle_steer()); }
static void shsteer_set(intptr_t a, int i) { (void)a; s_shuffle_steer = shuffle_pct_at(i); cfg_set("shuffle_steering", s_shuffle_steer); }
static int  shspeed_get(intptr_t a) { (void)a; return shuffle_pct_step(nv_window_pref_shuffle_speed()); }
static void shspeed_set(intptr_t a, int i) { (void)a; s_shuffle_speed = shuffle_pct_at(i); cfg_set("shuffle_speed", s_shuffle_speed); }
static int  shlean_get(intptr_t a) { (void)a; return shuffle_pct_step(nv_window_pref_shuffle_lean()); }
static void shlean_set(intptr_t a, int i) { (void)a; s_shuffle_lean = shuffle_pct_at(i); cfg_set("shuffle_lean", s_shuffle_lean); }
static int  shuffle_tuned(intptr_t a) { (void)a; return nv_window_pref_shuffle_mode() != 0; }
static int  shuffle_enh_on(intptr_t a) { (void)a; return nv_window_pref_shuffle_mode() == 1; }
static const char *k_tcans_choices[] = { "OFF", "RAILS", "AIR", "BOTH" };
static int  boost_is_hold(intptr_t a) { (void)a; return nv_window_pref_boost_hold(); }
static int  tcans_get(intptr_t a) { (void)a; return nv_window_pref_trick_cans(); }
static void tcans_set(intptr_t a, int i) { (void)a; s_trick_cans = i < 0 || i > 3 ? 0 : i; cfg_set("boost_grind_cans", s_trick_cans); }
static int  feel_get(intptr_t a) { (void)a; return nv_window_pref_camera_close(); }
static void feel_set(intptr_t a, int i) { (void)a; s_cam_close = i == 1; cfg_set("cam_close", s_cam_close); }
/* Shown on first; the settings count 0 off, 1 on, 2 look only. */
static const char *k_rcam_choices[] = { "ON", "LOOK ONLY", "OFF" };
static int  rcam_get(intptr_t a) { (void)a; return (nv_window_pref_rstick_camera() + 2) % 3; }
static void rcam_set(intptr_t a, int i) { (void)a; rcam_set_mode((i + 1) % 3); }
static const char *k_letgo_choices[] = { "BACK AS YOU SKATE", "STAYS PUT" };
static int  letgo_get(intptr_t a) { (void)a; return nv_window_pref_rstick_stays(); }
static void letgo_set(intptr_t a, int i) { (void)a; rcam_set_stays(i == 1); }
/* Quick start (port/recomp_manual.c): read once, at the first pad
 * poll of a run, so a change here is for the next start. */
static int  quick_get(intptr_t a) { (void)a; if (s_quick_cache < 0) s_quick_cache = cfg_get("quick_start", 0) != 0; return s_quick_cache; }
static void quick_set(intptr_t a, int on) { (void)a; cfg_set("quick_start", !!on); }
static int rcam_on(intptr_t a) { (void)a; return nv_window_pref_rstick_camera() != 0; }
static int  layout_get(intptr_t a) { (void)a; return nv_window_pref_nintendo_layout(); }
static void layout_set_row(intptr_t a, int on) { (void)a; layout_set(on); }
static int  rumble_get(intptr_t a) { (void)a; return nv_window_pref_rumble(); }
static void rumble_set(intptr_t a, int on) { (void)a; rumble_set_pref(on); }
static int  sw_get(intptr_t a) { return switch_get(&k_sw[a]); }
static void sw_set(intptr_t a, int on) { (void)on; switch_flip(&k_sw[a]); }
/* The graffiti camera: the game's spot camera request (+0xE3C, mode
 * 13), masked in the camera update (port/recomp_manual.c) when off.
 * Target lock (mode 9) and talking (mode 12) are not touched.
 * RECOMP_CAM_GRAFFITI in options.txt, exported to the environment by the
 * launcher and set live here; absent or 1 is the game's behaviour, so
 * the row reads ON until a player turns it off. */
static int  grafcam_get(intptr_t a)
{ (void)a; const char *e = encore_env_get("RECOMP_CAM_GRAFFITI"); return !(e && e[0] == '0'); }
static void grafcam_set(intptr_t a, int on)
{ (void)a; encore_env_set("RECOMP_CAM_GRAFFITI", on ? "1" : "0");
  options_set_int("RECOMP_CAM_GRAFFITI", on); }
/* The camera walls (port/recomp_manual.c): RECOMP_CAM_WALLS, set live and
 * kept in options.txt. Off unless the key is 1: the game's own camera is
 * the default. */
__attribute__((weak)) int  xbox_cam_walls(void);
__attribute__((weak)) int  xbox_cam_walls(void)
{ const char *e = getenv("RECOMP_CAM_WALLS"); return e && e[0] == '1'; }
__attribute__((weak)) void xbox_cam_walls_set(int on);
__attribute__((weak)) void xbox_cam_walls_set(int on) { (void)on; }
static int  camwalls_get(intptr_t a) { (void)a; return xbox_cam_walls(); }
static void camwalls_set(intptr_t a, int on)
{ (void)a; xbox_cam_walls_set(on); encore_env_set("RECOMP_CAM_WALLS", on ? "1" : "0");
  options_set_int("RECOMP_CAM_WALLS", on);
  /* TURNS KEPT OUT OF WALLS, the row this one took in, counts as on too
   * (port/recomp_manual.c): the first change here has the say from then on. */
  { const char *w = encore_env_get("RECOMP_RCAM_WALLTEST");
    if (w && w[0] == '1') {
        (void)nv_window_pref_rstick_stays();    /* read by it before it goes */
        cfg_set("cam_letgo", s_rcam_stays);
        encore_env_set("RECOMP_RCAM_WALLTEST", "0"); options_set_int("RECOMP_RCAM_WALLTEST", 0);
    } } }
/* Hold + to skip a cutscene (port/recomp_manual.c). The port keeps the
 * switch, read from RECOMP_CUTSCENE_SKIP at its first cutscene, and the
 * row sets it live; options.txt carries it to the next start. Absent or
 * 1 is on: without the hold it changes nothing the game does. Weak, so
 * a build without the port's half links and reads the environment. */
__attribute__((weak)) int  xbox_cutscene_skip(void);
__attribute__((weak)) int  xbox_cutscene_skip(void)
{ const char *e = encore_env_get("RECOMP_CUTSCENE_SKIP"); return !(e && e[0] == '0'); }
__attribute__((weak)) void xbox_cutscene_skip_set(int on);
__attribute__((weak)) void xbox_cutscene_skip_set(int on) { (void)on; }
static int  cskip_get(intptr_t a) { (void)a; return xbox_cutscene_skip(); }
static void cskip_set(intptr_t a, int on)
{ (void)a; xbox_cutscene_skip_set(on); encore_env_set("RECOMP_CUTSCENE_SKIP", on ? "1" : "0");
  options_set_int("RECOMP_CUTSCENE_SKIP", on); }
/* ── Stick feel (D2) ───────────────────────────────────────────────
 * The STICKS section of the Controller page (below the
 * PAD section; PR #59's BUTTONS section is not in this tree's
 * lineage, so the stick rows close the page). STICK DEAD ZONE is
 * one round host dead zone with rescale (port/stick_feel.h), its
 * first choice ORIGINAL restoring the game's own 2500 property and
 * turning the host shaping off. CAMERA SPEED and the INVERT rows act
 * on Encore's own camera, by stick or by swipe, and are shown on the
 * CONTROLLER and TOUCH pages both. All five live
 * in the settings file and are pushed live into the pad bridge by
 * their setters. Defaults: dead zone 12% (10% for Android pads),
 * speed 100%, inverts off. */
__attribute__((weak)) void encore_stick_set_deadzone(int pct);
__attribute__((weak)) void encore_stick_set_original(int on);
__attribute__((weak)) void encore_stick_set_cam_speed(int pct);
__attribute__((weak)) void encore_stick_set_cam_invert(int x, int y);
static const char *k_dz_choices[] = { "ORIGINAL", "0%", "1%", "2%", "3%", "4%", "5%", "6%", "7%", "8%", "9%", "10%", "11%", "12%", "13%", "14%", "15%", "16%", "17%", "18%", "19%", "20%", "21%", "22%", "23%", "24%", "25%", "26%", "27%", "28%", "29%", "30%", "31%", "32%", "33%", "34%", "35%", "36%", "37%", "38%", "39%", "40%" };
static const char *k_cspd_choices[] = { "50%", "55%", "60%", "65%", "70%", "75%", "80%", "85%", "90%", "95%", "100%", "105%", "110%", "115%", "120%", "125%", "130%", "135%", "140%", "145%", "150%", "155%", "160%", "165%", "170%", "175%", "180%", "185%", "190%", "195%", "200%" };
static int s_dz_cache = -1, s_orig_cache = -1, s_cspd_cache = -1, s_cix_cache = -1, s_ciy_cache = -1;
#if defined(__ANDROID__)
#define STICK_DZ_DEFAULT 10   /* Android pads (the plan's default) */
#else
#define STICK_DZ_DEFAULT 12   /* the Switch (the plan's default) */
#endif
static int  dz_value(void) { if (s_dz_cache < 0) s_dz_cache = cfg_get("stick_deadzone", STICK_DZ_DEFAULT); return s_dz_cache < 0 ? 0 : s_dz_cache > 40 ? 40 : s_dz_cache; }
static int  orig_value(void) { if (s_orig_cache < 0) s_orig_cache = cfg_get("stick_original", 0) != 0; return s_orig_cache; }
static int  dz_get(intptr_t a) { (void)a; return orig_value() ? 0 : dz_value() + 1; }
static void dz_set(intptr_t a, int i)
{ (void)a; if (i <= 0) { s_orig_cache = 1; cfg_set("stick_original", 1); }
  else { s_orig_cache = 0; cfg_set("stick_original", 0);
         if (i > 41) i = 41; s_dz_cache = i - 1; cfg_set("stick_deadzone", s_dz_cache); }
  if (encore_stick_set_original) encore_stick_set_original(orig_value());
  if (encore_stick_set_deadzone) encore_stick_set_deadzone(dz_value()); }
static int  cspd_value(void) { if (s_cspd_cache < 0) s_cspd_cache = cfg_get("cam_speed", 100); return s_cspd_cache < 50 ? 50 : s_cspd_cache > 200 ? 200 : s_cspd_cache; }
static int  cspd_get(intptr_t a) { (void)a; return (cspd_value() - 50) / 5; }
static void cspd_set(intptr_t a, int i)
{ (void)a; if (i < 0) i = 0; if (i > 30) i = 30; s_cspd_cache = 50 + 5 * i; cfg_set("cam_speed", s_cspd_cache);
  if (encore_stick_set_cam_speed) encore_stick_set_cam_speed(50 + 5 * i); }
static int  cix_value(void) { if (s_cix_cache < 0) s_cix_cache = cfg_get("cam_invert_x", 0) != 0; return s_cix_cache; }
static int  ciy_value(void) { if (s_ciy_cache < 0) s_ciy_cache = cfg_get("cam_invert_y", 0) != 0; return s_ciy_cache; }
static void cinv_push(void) { if (encore_stick_set_cam_invert) encore_stick_set_cam_invert(cix_value(), ciy_value()); }
static int  cix_get(intptr_t a) { (void)a; return cix_value(); }
static void cix_set(intptr_t a, int on) { (void)a; s_cix_cache = !!on; cfg_set("cam_invert_x", s_cix_cache); cinv_push(); }
static int  ciy_get(intptr_t a) { (void)a; return ciy_value(); }
static void ciy_set(intptr_t a, int on) { (void)a; s_ciy_cache = !!on; cfg_set("cam_invert_y", s_ciy_cache); cinv_push(); }
/* Push the stored stick values into the pad bridge: called when
 * the menu opens, so a session starts from the file even if no row
 * is touched. */
static void stick_seed(void)
{
    if (encore_stick_set_original) encore_stick_set_original(orig_value());
    if (encore_stick_set_deadzone) encore_stick_set_deadzone(dz_value());
    if (encore_stick_set_cam_speed) encore_stick_set_cam_speed(cspd_value());
    cinv_push();
}
/* The BUTTONS rows. A row is a job the game has, not a button on the pad,
 * and carries the Xbox button the game's prompts draw for it, so a player
 * who moved JUMP can still read an A prompt. What each one does is SEGA's
 * manual; the rows leave out Black and White, which it says are not used,
 * and the stick clicks and Back, which it does not explain. */
static char s_bind_tip[PAD_ACT_COUNT][720];
static const char *const k_bind_what[PAD_ACT_COUNT] = {
    "Jump: hold longer to jump higher. In the game's menus it is also OK. The game's prompts show it as the Xbox A button.",
    "Boost dash, for ten spray cans, and the item in VS mode. In the game's menus it is also go back. The game's prompts show it as the Xbox B button.",
    "Tricks in the air and on a grind, and the hand plant at a ramp's edge. The game's prompts show it as the Xbox X button.",
    "Turn round to skate backwards, and tricks. The game's prompts show it as the Xbox Y button.",
    "Put the camera straight behind you; in a fight, look at your rivals. The game's prompts show it as the Xbox L trigger.",
    "Spray graffiti, and talk to people. The game's prompts show it as the Xbox R trigger.",
    "Pause. The game's prompts show it as the Xbox Start button.",
};
static const char *const k_bind_job[PAD_ACT_COUNT] = {
    "JUMP", "BOOST DASH", "TRICK", "TURN ROUND", "CAMERA BEHIND", "SPRAY / TALK", "PAUSE" };

const char *dk_menu_bind_name(int src)
{
#if defined(_WIN32)
    /* The desktop's buttons are keys: the window's key map
     * (nv2a_gl.c's sdl_key), named by the seat each key stands for. */
    static const char *const k[PAD_SRC_COUNT] = { "", "SPACE / J", "K", "H", "L", "R", "F", "Q", "E",
                                                  "C", "V", "RETURN" };
#elif defined(ANDROID)
    static const char *const k[PAD_SRC_COUNT] = { "", "A", "B", "X", "Y", "LB", "RB", "LT", "RT",
                                                  "L3", "R3", "START" };
#else
    static const char *const k[PAD_SRC_COUNT] = { "", "B", "A", "Y", "X", "L", "R", "ZL", "ZR",
                                                  "LEFT STICK CLICK", "RIGHT STICK CLICK", "+" };
#endif
    return src > 0 && src < PAD_SRC_COUNT ? k[src] : "";
}
/* A saved seat as the button to show, and back: the layout's swap is its
 * own inverse. */
static int bind_turn(int src) { return nv_window_pref_nintendo_layout() ? pad_src_nintendo(src) : src; }
int dk_menu_bind_src(intptr_t act, int slot)
{
    if (act < 0 || act >= PAD_ACT_COUNT || slot < 0 || slot >= PAD_SLOTS) return 0;
    padmap_load();
    return bind_turn(s_padmap.src[act][slot]);
}

/* A row's help: what the last change did, if it was this row's, then the
 * job, then how the row works. */
#if defined(_WIN32)
#define BIND_HOW "Left and right pick the first or the second button; K changes it. " \
                 "The prompt takes a key as well as a button. "
#elif defined(XBOXRECOMP_ENCORE_MENU)
#define BIND_HOW "Needs a controller connected; the on-screen buttons keep their own jobs. " \
                 "Tap a button's box to change it, or use left, right and A. "
#else
#define BIND_HOW "Left and right pick the first or the second button; A changes it. "
#endif
static void bind_tip(int act, const char *note)
{
    snprintf(s_bind_tip[act], sizeof s_bind_tip[act],
             "%s%s%s\n\n" BIND_HOW
             "A button does one job at a time, so one that is busy elsewhere trades places. "
             "Applies at once; kept in the settings file.",
             note ? note : "", note ? "\n\n" : "", k_bind_what[act]);
}
static void padmap_note_clear(void)
{
    int a;
    for (a = 0; a < PAD_ACT_COUNT; a++) bind_tip(a, NULL);
}

/* The prompt. The renderer's thread asks and the game's thread, which
 * polls the pad, answers: one word each way. */
static int s_cap_ask;       /* 1 begin, -1 call off */
static int s_cap_answer;    /* a PAD_SRC_*, or -1 for none; 0 while waiting */
static int s_cap_live;      /* the prompt is up, for the menu button */
static uint32_t s_cap_left = PAD_CAP_MS;
static PadCapture s_cap;    /* the game thread's own */
static int s_bind_act, s_bind_slot;

int nv2a_dk_menu_capture(int port, uint16_t held, uint32_t now)
{
    /* Any player may be holding the pad that opened the menu, so every
     * port's buttons count as one pad's. */
    static uint16_t by_port[4];
    uint16_t down = 0;
    int i, ask, got;
    by_port[port & 3] = held;
    for (i = 0; i < 4; i++) down |= by_port[i];
    ask = __atomic_exchange_n(&s_cap_ask, 0, __ATOMIC_ACQ_REL);
    if (ask > 0) pad_capture_begin(&s_cap, down, now);
    else if (ask < 0) s_cap.state = PAD_CAP_IDLE;
    if (s_cap.state == PAD_CAP_IDLE) return 0;
    got = pad_capture_step(&s_cap, down, now);
    if (s_cap.state == PAD_CAP_LISTEN)
        __atomic_store_n(&s_cap_left, PAD_CAP_MS - (now - s_cap.at), __ATOMIC_RELAXED);
    if (got) __atomic_store_n(&s_cap_answer, got, __ATOMIC_RELEASE);
    return s_cap.state != PAD_CAP_IDLE;
}

int nv2a_dk_menu_capture_cancel(void)
{
    if (!__atomic_exchange_n(&s_cap_live, 0, __ATOMIC_ACQ_REL)) return 0;
    __atomic_store_n(&s_cap_ask, -1, __ATOMIC_RELEASE);
    __atomic_store_n(&s_cap_answer, -1, __ATOMIC_RELEASE);
    return 1;
}

int dk_menu_bind_left(void)
{ return (int)((__atomic_load_n(&s_cap_left, __ATOMIC_RELAXED) + 999u) / 1000u); }

void dk_menu_bind_start(const DkRow *r, int slot)
{
    char body[200];
    int act = (int)r->arg, cur = dk_menu_bind_src(act, slot);
    if (act < 0 || act >= PAD_ACT_COUNT) return;
    s_bind_act = act;
    s_bind_slot = slot;
#if defined(_WIN32)
    if (cur && dk_menu_bind_src(act, 1))
        snprintf(body, sizeof body, "Press the key to use. Pressing %s again takes it off this job.",
                 dk_menu_bind_name(cur));
    else
        snprintf(body, sizeof body, "Press the key to use.");
#else
    if (cur && dk_menu_bind_src(act, 1))
        snprintf(body, sizeof body, "Press the button to use. Pressing %s again takes it off this job.",
                 dk_menu_bind_name(cur));
    else
        snprintf(body, sizeof body, "Press the button to use.");
#endif
    __atomic_store_n(&s_cap_answer, 0, __ATOMIC_RELEASE);
    __atomic_store_n(&s_cap_left, PAD_CAP_MS, __ATOMIC_RELAXED);
    __atomic_store_n(&s_cap_live, 1, __ATOMIC_RELEASE);
    __atomic_store_n(&s_cap_ask, 1, __ATOMIC_RELEASE);
    modal_open(ACT_BIND, 0, k_bind_job[act], body);
}

int dk_menu_bind_poll(void)
{
    char note[200];
    const char *nm;
    int got = __atomic_exchange_n(&s_cap_answer, 0, __ATOMIC_ACQ_REL), other, did, had = 0, act = s_bind_act;
    if (!got) return 0;
    __atomic_store_n(&s_cap_live, 0, __ATOMIC_RELEASE);
    modal_close();
    if (got < 0) return 1;
    nm = dk_menu_bind_name(got);
    pad_map_find(&s_padmap, bind_turn(got), &had);   /* where a traded button will land */
    did = pad_map_bind(&s_padmap, act, s_bind_slot, bind_turn(got), &other);
    padmap_note_clear();
    switch (did) {
    case PAD_BIND_SWAPPED:
        snprintf(note, sizeof note, "%s is now on %s. %s was using it, so it has %s instead.", nm, k_bind_job[act],
                 k_bind_job[other], dk_menu_bind_name(dk_menu_bind_src(other, had)));
        break;
    case PAD_BIND_TAKEN:
        snprintf(note, sizeof note, "%s is now on %s. %s keeps its other button.", nm, k_bind_job[act],
                 k_bind_job[other]);
        break;
    case PAD_BIND_CLEARED:
        snprintf(note, sizeof note, "%s is off this job.", nm);
        break;
    case PAD_BIND_KEPT:
        snprintf(note, sizeof note, "Nothing changed: %s is this job's only button.", nm);
        break;
    case PAD_BIND_REFUSED:
        snprintf(note, sizeof note, "Nothing changed: %s is the only button %s has. Give that one another first.",
                 nm, k_bind_job[other]);
        break;
    default:
        snprintf(note, sizeof note, "%s is now on %s.", nm, k_bind_job[act]);
        break;
    }
    bind_tip(act, note);
    if (did != PAD_BIND_KEPT && did != PAD_BIND_REFUSED) padmap_store();
    return 1;
}

static void buttons_reset_run(intptr_t a)
{ (void)a; modal_open(ACT_RESET_BUTTONS, 0, "RESET BUTTONS",
    "Put every button back on the job it starts with?\n\nNINTENDO LAYOUT and the other settings stay as they are."); }
/* A prompt nobody can answer is a ten-second wait, so where the front end
 * can tell (the touch builds) the rows are grey until a controller is in. */
extern int dk_ui_pad_connected(void) __attribute__((weak));
/* A front end with a keyboard (the desktop's) answers this too: the
 * rows stay live when either has been seen this run. Unanswered
 * everywhere else, where the pad is the only way in. */
extern int dk_ui_keyboard_present(void) __attribute__((weak));
static int bind_on(intptr_t a)
{ (void)a; return !dk_ui_pad_connected || dk_ui_pad_connected()
               || (dk_ui_keyboard_present && dk_ui_keyboard_present()); }
#define BIND(lbl, act) { lbl, R_BIND, s_bind_tip[act], act, bind_on, NULL, NULL, NULL, 0, NULL, NULL, NULL, NULL, 0 }
static int  skater_ready(intptr_t a) { (void)a; return recomp_skater_change_ready(); }
static void skater_run(intptr_t a) { (void)a; recomp_skater_change_request(); xbox_MenuSetOpen(0); }
/* The camera rows both pages show: one value each, changed on either. */
#if defined(XBOXRECOMP_ENCORE_MENU)
#define CAM_TIP(sw, both) both
#else
#define CAM_TIP(sw, both) sw
#endif
#define CAMERA_SHARED_ROWS \
    CHOICE("CAMERA FEEL", "ORIGINAL is the game's own camera. CLOSE sits nearer and lower, and rises less when you jump.", feel_get, feel_set, k_feel_choices), \
    CHOICE("TURN THE CAMERA", CAM_TIP("What the right stick does. ON: the view and your steering turn. LOOK ONLY: just the view turns. OFF: the game's own first-person look.", \
        "What a swipe or the right stick does. ON: the view and your steering turn. LOOK ONLY: just the view turns. OFF: the game's own first-person look."), rcam_get, rcam_set, k_rcam_choices), \
    CHOICEA("WHEN YOU LET GO", CAM_TIP("BACK AS YOU SKATE: the view trails in behind you as you move. STAYS PUT: it holds until you turn it. L puts it behind you.", \
        "BACK AS YOU SKATE: the view trails in behind you as you move. STAYS PUT: it holds until you turn it. L or a double tap puts it behind you."), letgo_get, letgo_set, k_letgo_choices, 0, rcam_on), \
    CHOICEA("CAMERA SPEED", CAM_TIP("How fast the right stick turns the camera.", \
        "How fast a swipe or the camera stick turns the camera. The CONTROLLER and TOUCH pages share this."), cspd_get, cspd_set, k_cspd_choices, 0, rcam_on), \
    { "INVERT LEFT AND RIGHT", R_CHECK, CAM_TIP("Push right to look left.", \
        "Push or swipe right to look left. The CONTROLLER and TOUCH pages share this."), 0, rcam_on, cix_get, cix_set, NULL, 0, NULL, NULL, NULL, NULL, 0 }, \
    { "INVERT UP AND DOWN", R_CHECK, CAM_TIP("Push up to look down.", \
        "Push or swipe up to look down. The CONTROLLER and TOUCH pages share this."), 0, rcam_on, ciy_get, ciy_set, NULL, 0, NULL, NULL, NULL, NULL, 0 }, \
    CHECK("KEEP OUT OF WALLS (EXPERIMENTAL)", "Moves the camera when a wall would cut into the picture, your own turns included. Matters most in widescreen.", camwalls_get, camwalls_set), \
    CHECK("GRAFFITI CAMERA", "Cut to the spot while you spray, as on the Xbox. Off, the view stays with you.", grafcam_get, grafcam_set)

static const DkRow k_controller_rows[] = {
    SECTION("CAMERA"),
    CAMERA_SHARED_ROWS,
    SECTION("PAD"),
    CHECK("NINTENDO LAYOUT (A/B, X/Y)", "The face buttons by their printed names: A does what A says, and B what B says. The game's own prompts are drawn for an Xbox pad and do not move. Applies at once; kept in the settings file and options.txt.", layout_get, layout_set_row),
    CHECK_NS("QUICK START (RESTART)", "Press Start or A during the screens before the title and the graffiti warning hurries past instead of making you wait it out; its frames are not shown while it hurries. Off by default: the start-up runs at its own pace, as it shipped. It is read when the game starts, so a change applies from the next start; kept in the settings file.", quick_get, quick_set),
    CHECK("RUMBLE", "The controller vibrates when the game asks it to, as the Xbox pad did: when your skater is hit, and when the game's own Vibration option is turned on. Off keeps the controller still. Applies at once; kept in the settings file and options.txt.", rumble_get, rumble_set),
    CHECKA_NS("BOTH STICKS IN GAME MENUS (RESTART)", "The left and the right sticks both move through the game's own menus. Takes effect from the next start; kept in options.txt.", sw_get, sw_set, SW_STICKBOTH),
#if defined(XBOXRECOMP_ENCORE_MENU)
    CHECK("CUTSCENE SKIP", "Hold Start for a moment during a cutscene to skip it, even one you have not seen before; a small prompt at the bottom right shows the hold filling. A skipped cutscene counts as seen, as one watched to the end does. A tap does what it did on the Xbox: it ends a cutscene you have seen, and a new one plays on. Off: no prompt, and cutscenes play as the game shipped. On by default. Applies at once; kept in options.txt.", cskip_get, cskip_set),
#else
    CHECK("CUTSCENE SKIP", "Hold + for a moment during a cutscene to skip it, even one you have not seen before; a small prompt at the bottom right shows the hold filling. A skipped cutscene counts as seen, as one watched to the end does. A tap does what it did on the Xbox: it ends a cutscene you have seen, and a new one plays on. Off: no prompt, and cutscenes play as the game shipped. On by default. Applies at once; kept in options.txt.", cskip_get, cskip_set),
#endif
    SECTION("BUTTONS"),
    BIND("JUMP / OK (XBOX A)", PAD_ACT_JUMP),
    BIND("BOOST DASH / BACK (XBOX B)", PAD_ACT_DASH),
    BIND("TRICK (XBOX X)", PAD_ACT_TRICK),
    BIND("TURN ROUND / TRICK (XBOX Y)", PAD_ACT_TURN),
    BIND("CAMERA BEHIND (XBOX L)", PAD_ACT_CAMERA),
    BIND("SPRAY / TALK (XBOX R)", PAD_ACT_SPRAY),
    BIND("PAUSE (XBOX START)", PAD_ACT_PAUSE),
    BUTTON("RESET BUTTONS", "Put every button above back on the job it starts with. A confirmation is asked first. NINTENDO LAYOUT stays as it is: it swaps A with B and X with Y whatever they are set to.", buttons_reset_run, NULL),
    SECTION("STICKS"),
    CHOICE("STICK DEAD ZONE", "How far a stick moves before the skater answers. On the Xbox the game itself deadened a square quarter of every stick, each axis on its own, so slow diagonals snapped to the axes. Here the zone is round and the travel beyond it is stretched over what is left, so the skater starts moving the moment the zone ends and full push is still full push. ORIGINAL is the game's own feel exactly, square zone and all. Applies at once; kept in the settings file.", dz_get, dz_set, k_dz_choices),
    SECTION("SKATER"),
    BUTTON("CHANGE SKATER", "Closes this menu and opens the game's own Change Player page where you stand, without going to a change spot. Pick a skater you have unlocked and the area starts again with them, back where you were standing; anything half done in it starts over. Back out and nothing changes. Dimmed where the game has no change spot, and in races, Test Runs and scenes.", skater_run, skater_ready),
    CHOICE("BOOST", "CLASSIC: 10 cans for one set boost. HOLD: boost while you hold the button, a can at a time. Versus and recorded runs stay CLASSIC.", boost_get, boost_set, k_boost_choices),
    CHOICEA("CANS FROM TRICKS", "With HOLD, a trick gives you a can: each one you land on a rail, each one you chain in the air, or both.", tcans_get, tcans_set, k_tcans_choices, 0, boost_is_hold),
    CHOICE("BOOST STEERING", "How sharply you turn while you boost. The original turns far less than skating; 5X is about the same as skating. Not in versus.", bsteer_get, bsteer_set, k_steer_choices),
    CHOICE("AIR STEERING", "How sharply you turn in the air. The original bends a whole jump by about 30 degrees; 3X makes that 90. Not in versus.", asteer_get, asteer_set, k_steer_choices),
    CHECK("AIR DASH", "Press boost in the air for a push the way you hold the stick, longer if you hold the button. Once a jump, no cans. Not in versus.", adash_get, adash_set),
    CHOICE("SHUFFLE", "Click the left stick while you move and you slide, keeping your speed. ORIGINAL is the game's own shuffle, untouched. ENHANCED tunes the slide with the rows below. COMBO keeps your combo going: tap it just before or after you land, and the slide holds the combo for about four seconds, longer the faster you come in. It turns with the stick, downhill costs nothing, and a boost starts it over for its usual cans. Jump or grind to carry the combo on. This is the ground slide, not the music shuffle. Not in versus.", shmode_get, shmode_set, k_shuffle_mode_choices),
    CHOICEA("SHUFFLE STEERING", "How fast the slide turns, as a share of the original: the game's own turn rate for the lean, scaled. The original turns about a degree an update at full lean, so 300% is about three. With COMBO, 100% turns the way you skate. For ENHANCED and COMBO.", shsteer_get, shsteer_set, k_shuffle_pct_choices, 0, shuffle_tuned),
    CHOICEA("SHUFFLE SPEED", "How much speed a shuffle keeps, as a share of the original: more keeps more of it and bleeds it slower, less bites harder. 100% is the original. For ENHANCED and COMBO, where more also holds the combo longer.", shspeed_get, shspeed_set, k_shuffle_pct_choices, 0, shuffle_tuned),
    CHOICEA("SHUFFLE LEAN", "How fast the slide's lean builds, as a share of the original: the lean is the slide's steering, and the game charges it over about ten updates. More builds it sooner, so the turn comes in quicker; SHUFFLE STEERING sets how hard a built lean turns. 100% is the original. ENHANCED only.", shlean_get, shlean_set, k_shuffle_pct_choices, 0, shuffle_enh_on),
};

#if defined(XBOXRECOMP_ENCORE_MENU)
/* Touch (Android only): the on-screen controls, the way Phantom Tracks'
 * Touch controls page has them (its design is Dan's, used with his
 * leave and credited in the README). Every row is a number in the
 * settings file; the app (TouchPadView.java) reads them again each
 * time the menu closes. MOVE AND RESIZE CONTROLS closes the menu and
 * asks the app for its layout editor (encore_touch_edit_take). */
typedef struct { const char *key; int def; int base; } TouchKey;
enum { TK_SHOW, TK_OPACITY, TK_SIZE, TK_SWAP, TK_VIBRATE, TK_FLOAT, TK_SSIZE, TK_PUSH,
       TK_DEAD, TK_RUN, TK_FOLLOW, TK_HIDE, TK_CAM, TK_COUNT };
/* base: what the first choice is stored as. */
static const TouchKey k_touch_keys[TK_COUNT] = {
    [TK_SHOW]    = { "touch", 1, 0 },
    [TK_OPACITY] = { "touch_opacity", 3, 0 },
    [TK_SIZE]    = { "touch_size", 1, 0 },
    [TK_SWAP]    = { "touch_swap", 0, 0 },
    [TK_VIBRATE] = { "touch_vibrate", 1, 0 },
    [TK_FLOAT]   = { "stick_float", 1, 0 },
    [TK_SSIZE]   = { "stick_size", 1, 0 },
    [TK_PUSH]    = { "stick_push", 1, 0 },
    [TK_DEAD]    = { "stick_dead", 0, 0 },
    [TK_RUN]     = { "stick_run", 1, 0 },
    [TK_FOLLOW]  = { "stick_follow", 1, 0 },
    [TK_HIDE]    = { "stick_hide", 0, 0 },
    [TK_CAM]     = { "touchcam", 0, 0 },
};
/* Read once per key, then from here: the rows are drawn every frame. */
static int s_touch_val[TK_COUNT];
static int s_touch_read;
static volatile int s_touch_edit;
static void touch_load(void)
{
    if (s_touch_read) return;
    for (int i = 0; i < TK_COUNT; i++)
        s_touch_val[i] = cfg_get(k_touch_keys[i].key, k_touch_keys[i].def) - k_touch_keys[i].base;
    s_touch_read = 1;
}
static int  touch_get(intptr_t a) { touch_load(); return s_touch_val[a]; }
static void touch_set(intptr_t a, int v)
{
    touch_load();
    s_touch_val[a] = v;
    cfg_set(k_touch_keys[a].key, v + k_touch_keys[a].base);
}
static int touch_shown(intptr_t a) { (void)a; touch_load(); return s_touch_val[TK_SHOW] != 0; }
static int touch_floating(intptr_t a) { (void)a; touch_load(); return s_touch_val[TK_SHOW] && s_touch_val[TK_FLOAT] == 1; }
static void touch_edit_run(intptr_t a)
{
    (void)a;
    __atomic_store_n(&s_touch_edit, 1, __ATOMIC_RELEASE);
    xbox_MenuSetOpen(0);
}
/* The app's side: was the layout editor asked for (taken once). */
int encore_touch_edit_take(void);
int encore_touch_edit_take(void) { return __atomic_exchange_n(&s_touch_edit, 0, __ATOMIC_ACQ_REL); }
/* Read the file again after a write from the window layer (encore_cfg_set). */
static void touch_forget(void) { s_touch_read = 0; }

static const char *k_touch_opacity[] = { "85%", "60%", "40%", "25%" };
static const char *k_touch_size[] = { "SMALL", "NORMAL", "LARGE", "LARGEST" };
static const char *k_touch_float[] = { "FIXED", "FLOATING" };
static const char *k_touch_push[] = { "SHORT", "NORMAL", "LONG" };
static const char *k_touch_dead[] = { "NONE", "SMALL", "LARGE" };
static const char *k_touch_run[] = { "LATER", "NORMAL", "SOONER", "ALWAYS" };
static const char *k_touch_cam[] = { "SWIPE", "STICK", "OFF" };
#define TCHECK(lbl, tip, k, en) { lbl, R_CHECK, tip, k, en, touch_get, touch_set, NULL, 0, NULL, NULL, NULL, NULL, 0 }
#define TCHOICE(lbl, tip, k, ch, en) CHOICEA(lbl, tip, touch_get, touch_set, ch, k, en)
static const DkRow k_touch_rows[] = {
    SECTION("ON-SCREEN CONTROLS"),
    TCHECK("SHOW ON-SCREEN CONTROLS", "The stick and buttons drawn over the game. With a controller connected they step aside by themselves. Kept in the settings file.", TK_SHOW, NULL),
    BUTTON("MOVE AND RESIZE CONTROLS", "Closes this menu: drag a control to move it, pinch it or use Smaller and Bigger to size it, Hide / show to take it off the screen, then tap Done. Each way you hold the phone keeps its own layout.", touch_edit_run, touch_shown),
    TCHOICE("OPACITY", "How solid the on-screen controls are.", TK_OPACITY, k_touch_opacity, touch_shown),
    TCHOICE("SIZE", "How large the on-screen controls are, all together. A control you sized yourself keeps its own size on top of this.", TK_SIZE, k_touch_size, touch_shown),
    TCHECK("SWAP SIDES", "For left-handed play: the stick on the right and A B X Y on the left. Controls you moved yourself stay where you put them.", TK_SWAP, touch_shown),
    TCHECK("VIBRATION", "A short buzz when your thumb lands on a button.", TK_VIBRATE, touch_shown),
    SECTION("LEFT STICK"),
    TCHOICE("STICK TYPE", "Floating: the stick's centre is wherever your thumb lands on its side of the screen. Fixed: the stick stays where it is drawn, and you can move it with MOVE AND RESIZE CONTROLS.", TK_FLOAT, k_touch_float, touch_shown),
    TCHOICE("STICK SIZE", "How large the stick is, apart from the other controls.", TK_SSIZE, k_touch_size, touch_shown),
    TCHOICE("PUSH DISTANCE", "How far your thumb goes for a full push. Short answers at once; Long gives finer control.", TK_PUSH, k_touch_push, touch_shown),
    TCHOICE("DEAD ZONE", "How far your thumb moves before the skater does. None leaves it to the game's own. Larger if the skater creeps when you only rest your thumb.", TK_DEAD, k_touch_dead, touch_shown),
    TCHOICE("FULL SPEED", "How soon a push reaches full speed. Normal follows your thumb as it is; Always: any push is a full one.", TK_RUN, k_touch_run, touch_shown),
    TCHECK("FOLLOW THE THUMB", "The floating stick moves along when your thumb goes past its edge, so turning round is always the same short push. Off: it stays where it started.", TK_FOLLOW, touch_floating),
    TCHECK("HIDE UNTIL TOUCHED", "The floating stick is drawn only while your thumb is on it.", TK_HIDE, touch_floating),
    SECTION("TOUCH CAMERA"),
    TCHOICE("RIGHT HALF OF THE SCREEN", "SWIPE: drag to turn the camera, double tap to put it behind you. STICK: a camera stick where your thumb lands. OFF: left to the buttons.", TK_CAM, k_touch_cam, rcam_on),
    CAMERA_SHARED_ROWS,
};
#endif

/* Cheats */
static volatile uint32_t s_tp_bits[3];
static volatile int s_tp_seeded;
static float tp_read(int axis)
{ uint32_t b = __atomic_load_n(&s_tp_bits[axis], __ATOMIC_ACQUIRE); float f; memcpy(&f, &b, 4); return f; }
static void tp_write(int axis, float f)
{ uint32_t b; memcpy(&b, &f, 4); __atomic_store_n(&s_tp_bits[axis], b, __ATOMIC_RELEASE); }
static void tp_seed(void)
{
    float xyz[3];
    if (recomp_cheat_teleport_position(xyz)) {
        tp_write(0, xyz[0]); tp_write(1, xyz[1]); tp_write(2, xyz[2]);
        __atomic_store_n(&s_tp_seeded, 1, __ATOMIC_RELEASE);
    }
}
static int  tp_ready(intptr_t a) { (void)a; return recomp_cheat_teleport_ready(); }
static float tp_getf(intptr_t axis) { return tp_read((int)axis); }
static void tp_setf(intptr_t axis, float f)
{ if (f > 10000.0f) f = 10000.0f; if (f < -10000.0f) f = -10000.0f; tp_write((int)axis, f); }
static int  cans_get(intptr_t a) { (void)a; return recomp_cheat_infinite_cans_state(); }
static void cans_set(intptr_t a, int on) { (void)a; (void)on; recomp_cheat_infinite_cans_toggle(); }
static void refill_run(intptr_t a) { (void)a; recomp_cheat_refill_cans(); }
static float s_bookmark[3];
static volatile int s_bookmark_ok;
static void teleport_run(intptr_t a)
{
    float xyz[3];
    (void)a;
    if (recomp_cheat_teleport_position(xyz)) {
        s_bookmark[0] = xyz[0]; s_bookmark[1] = xyz[1]; s_bookmark[2] = xyz[2];
        __atomic_store_n(&s_bookmark_ok, 1, __ATOMIC_RELEASE);
    }
    recomp_cheat_teleport_request(tp_read(0), tp_read(1), tp_read(2));
}
static int  bookmark_ok(intptr_t a) { (void)a; return __atomic_load_n(&s_bookmark_ok, __ATOMIC_ACQUIRE) && recomp_cheat_teleport_ready(); }
static void bookmark_run(intptr_t a)
{ (void)a; recomp_cheat_teleport_request(s_bookmark[0], s_bookmark[1], s_bookmark[2]); }
static int  warn_get(intptr_t a)
{ (void)a; if (s_warn_cache < 0) s_warn_cache = cfg_get("cheat_warnings", 1) != 0; return s_warn_cache; }
static void warn_set(intptr_t a, int on)
{ (void)a; if (on) cfg_set("cheat_warnings", 1);
  else modal_open(ACT_WARNINGS_OFF, 0, "WARNINGS OFF",
      "The cheat warning will not be shown again. The confirmations on map jumps remain.\n\nYou are on your own with progress-affecting cheats."); }

/* ── Cheats batch 1 ────────────────────────────────────────────────
 * The refill buttons, no damage, restart to title, the session stage
 * unlock, and the position slots. The decisions are port/cheats.h's
 * pure pieces; the state and the gates are the engine's. */
static void full_health_run(intptr_t a) { (void)a; recomp_cheat_full_health(); }
static void full_cans_run(intptr_t a)   { (void)a; recomp_cheat_full_cans(); }
static int  nodmg_get(intptr_t a) { (void)a; return recomp_cheat_no_damage_state(); }
static void nodmg_set(intptr_t a, int on)
{ (void)a; if (!!on != recomp_cheat_no_damage_state()) recomp_cheat_no_damage_toggle(); }
static void restart_run(intptr_t a)
{ (void)a; modal_open(ACT_RESTART_TITLE, 0, "RESTART TO TITLE",
    "Go back to the title screen now?\n\nThis is the game's own title path, the same one the garage menu's exit takes. Anything not saved is lost."); }
static int  unlock_get(intptr_t a) { (void)a; return recomp_cheat_stage_unlock_state(); }
static void unlock_set(intptr_t a, int on)
{ (void)a; if (!!on != recomp_cheat_stage_unlock_state()) recomp_cheat_stage_unlock_toggle(); }

/* Position slots: four of cheats.h's records, kept in the settings
 * file as integer keys (the stage key, the position and yaw as bit
 * patterns, and the stage number the display name comes from). The
 * stage key is the restore authority; the name is only a label. */
#define SLOT_N 4
static cheats_slot s_slots[SLOT_N];
static int s_slots_loaded;
static void slot_name_fill(cheats_slot *s, int num)
{
    const char *nm = num >= 0 ? xbox_stage_name(num) : NULL;
    if (nm && strcmp(nm, "not named yet"))
        snprintf(s->name, sizeof s->name, "%s", nm);
    else
        snprintf(s->name, sizeof s->name, "STAGE %08X", (unsigned)s->stage);
}
static void slots_load(void)
{
    int i, k;
    char key[40];
    if (s_slots_loaded) return;
    s_slots_loaded = 1;
    for (i = 0; i < SLOT_N; i++) {
        cheats_slot *s = &s_slots[i];
        int num;
        snprintf(key, sizeof key, "posslot%d_used", i);
        s->used = cfg_get(key, 0) != 0;
        if (!s->used) continue;
        snprintf(key, sizeof key, "posslot%d_stage", i);
        s->stage = (uint32_t)cfg_get(key, 0);
        snprintf(key, sizeof key, "posslot%d_num", i);
        num = cfg_get(key, -1);
        for (k = 0; k < 3; k++) {
            uint32_t bits;
            snprintf(key, sizeof key, "posslot%d_p%d", i, k);
            bits = (uint32_t)cfg_get(key, 0);
            memcpy(&s->pos[k], &bits, sizeof bits);
        }
        snprintf(key, sizeof key, "posslot%d_yaw", i);
        s->yaw = cfg_get(key, 0);
        slot_name_fill(s, num);
    }
}
static void slot_save_run(intptr_t a)
{
    int i = (int)a, k;
    float xyz[3];
    int32_t yaw;
    uint32_t stage, bits;
    char key[40];
    slots_load();
    if (i < 0 || i >= SLOT_N) return;
    if (!recomp_cheat_player_pose(xyz, &yaw, &stage)) return;
    s_slots[i].used = 1;
    s_slots[i].stage = stage;
    s_slots[i].yaw = yaw;
    for (k = 0; k < 3; k++) s_slots[i].pos[k] = xyz[k];
    slot_name_fill(&s_slots[i], xbox_current_stage());
    snprintf(key, sizeof key, "posslot%d_stage", i); cfg_set(key, (int)stage);
    snprintf(key, sizeof key, "posslot%d_num", i);   cfg_set(key, xbox_current_stage());
    for (k = 0; k < 3; k++) {
        memcpy(&bits, &xyz[k], sizeof bits);
        snprintf(key, sizeof key, "posslot%d_p%d", i, k); cfg_set(key, (int)bits);
    }
    snprintf(key, sizeof key, "posslot%d_yaw", i);   cfg_set(key, (int)yaw);
    snprintf(key, sizeof key, "posslot%d_used", i);  cfg_set(key, 1);
}
static int slot_filled(intptr_t a)
{ slots_load(); return a >= 0 && a < SLOT_N && s_slots[(int)a].used; }
static void slot_go_run(intptr_t a)
{
    int i = (int)a;
    float xyz[3];
    int32_t yaw;
    uint32_t stage;
    char body[220];
    slots_load();
    if (i < 0 || i >= SLOT_N || !s_slots[i].used) return;
    if (!recomp_cheat_player_pose(xyz, &yaw, &stage)) return;
    if (!cheats_slot_restore_ok(&s_slots[i], stage)) {
        snprintf(body, sizeof body,
                 "This spot was saved in %s.\n\nPosition slots only work in the stage they were saved in. Go there first, then use the slot.",
                 s_slots[i].name);
        modal_open(ACT_NOTICE, 0, "DIFFERENT STAGE", body);
        return;
    }
    recomp_cheat_position_restore(s_slots[i].pos[0], s_slots[i].pos[1],
                                  s_slots[i].pos[2], s_slots[i].yaw);
}
static const char *slot_value(intptr_t a, char *buf, size_t n)
{
    int i = (int)a;
    slots_load();
    if (i < 0 || i >= SLOT_N || !s_slots[i].used) {
        snprintf(buf, n, "EMPTY");
        return buf;
    }
    snprintf(buf, n, "%s\n(%.0f, %.0f, %.0f)", s_slots[i].name,
             (double)s_slots[i].pos[0], (double)s_slots[i].pos[1], (double)s_slots[i].pos[2]);
    return buf;
}

/* The map selector, by district (data: jsrf_maps.h, upstream 0.6.6). */
static const char *s_map_names[3][8];
static uint32_t s_map_missions[3][8];
static int s_map_counts[3], s_map_choice[3];
static const char *k_districts[3] = { "Shibuya-cho", "Kogane-cho", "Benten-cho" };
static void maps_init(void)
{
    int i, d;
    if (s_map_counts[0] || s_map_counts[1] || s_map_counts[2]) return;
    for (i = 0; i < JSRF_MAP_COUNT; i++)
        for (d = 0; d < 3; d++)
            if (!strcmp(k_jsrf_maps[i].district, k_districts[d]) && s_map_counts[d] < 8) {
                s_map_names[d][s_map_counts[d]] = k_jsrf_maps[i].name;
                s_map_missions[d][s_map_counts[d]] = k_jsrf_maps[i].mission;
                s_map_counts[d]++;
            }
    /* Defence in depth (the row counts are clamped in row_nchoices):
     * a slot with no map in it holds an empty name, never a NULL for
     * the draw to meet. The matching missions stay 0, which the
     * engine's jump request treats as "no jump". */
    for (d = 0; d < 3; d++)
        for (i = s_map_counts[d]; i < 8; i++)
            s_map_names[d][i] = "";
}
/* PROTECT SAVE AFTER A JUMP (item 17): the settings file's
 * protect_save key is the store (default on); the setter also pushes
 * the live value into the kernel's file layer, and the seed below
 * pushes it at menu open, the way PAUSE GAME IN MENU pushes D1's. */
static int s_protect_cache = -1;
static int  protect_get(intptr_t a) { (void)a; if (s_protect_cache < 0) s_protect_cache = cfg_get("protect_save", 1) != 0; return s_protect_cache; }
static void protect_set(intptr_t a, int on)
{ (void)a; on = !!on; s_protect_cache = on; cfg_set("protect_save", on); xbox_save_protect_set_enabled(on); }
static void protect_seed(void) { xbox_save_protect_set_enabled(protect_get(0)); }
static int  map_get(intptr_t d) { return s_map_choice[d]; }
static void map_set(intptr_t d, int i)
{
    char body[512];
    if (i < 0 || i >= s_map_counts[d]) return;
    s_map_choice[d] = i;
    snprintf(body, sizeof body, "Jump to %s?\n\nThis loads a new area and can move your story progress. The game may offer to save it that way.%s",
             s_map_names[d][i],
             protect_get(0) ? " While PROTECT SAVE AFTER A JUMP is on, that save goes to a side file and your real save stays as it was." : "");
    modal_open(ACT_MAP_JUMP, s_map_missions[d][i], "MAP JUMP", body);
}
static int  map_avail(intptr_t a) { (void)a; return recomp_map_jump_available(); }
/* ── Custom tracks: scan storage ─────────────────────────────────────
 * The scan itself lives with the Music rows below, but row_nchoices
 * reads the count, so the storage is declared here. */
#define CUSTOM_DIR (recomp_custom_tracks_dir())   /* port/recomp_manual.c */
#define CUSTOM_MAX 64
#define CUSTOM_NAME_MAX 96
static char s_custom_leaf[CUSTOM_MAX][CUSTOM_NAME_MAX];
#define CUSTOM_LABEL_MAX 96
static char s_custom_label[CUSTOM_MAX][CUSTOM_LABEL_MAX];   /* what each one is called: the Deck's name for it */
static const char *s_custom_names[CUSTOM_MAX];              /* the lists show these */
static int s_custom_count, s_custom_invalid, s_custom_capped;
static volatile int s_custom_choice;
static volatile int s_trkrm_choice;     /* REMOVE CUSTOM TRACK's pick, below */

/* District soundtracks: the shared choice list (DEFAULT, the track
 * table's names, the scanned custom leaves) is likewise declared
 * here for row_nchoices; the editor itself lives with the Music
 * rows below, where the track table (and so N_TRACKS) is known.
 * The capacity leaves the track table generous headroom; the fill
 * count is what row_nchoices reports. */
#define DISTRICT_CHOICES_MAX (1 + 64 + CUSTOM_MAX)
static const char *s_district_choices[DISTRICT_CHOICES_MAX];
static int s_district_nchoices;

/* REMOVE IMPORTED TAG's list (the GRAFFITI page): one label per
 * ledger entry, rebuilt at every menu open by grfi_tag_seed;
 * the fill count is what row_nchoices reports. */
#define GRFI_TAG_CHOICES_MAX 280
static char s_grfi_tag_text[GRFI_TAG_CHOICES_MAX][48];
static const char *s_grfi_tag_choices[GRFI_TAG_CHOICES_MAX];
static int s_grfi_tag_nchoices;

/* CHANGE GRAFFITI's list (the GRAFFITI page): one row, two
 * steps -- the five sizes, then one size's designs (with a way
 * back at the head). Rebuilt by grfi_chg_seed at every menu
 * open and as its steps turn; the fill count is what
 * row_nchoices reports. */
#define GRFI_CHG_CHOICES_MAX (28 + 280 + 1)
static char s_grfi_chg_text[GRFI_CHG_CHOICES_MAX][48];
static const char *s_grfi_chg_choices[GRFI_CHG_CHOICES_MAX];
static int s_grfi_chg_nchoices;

/* The district rows' choice arrays have room for 8 names, but only
 * s_map_counts[d] slots are filled; the rest are NULL. Seven more
 * rows carry a trailing CUSTOM entry that exists only while a
 * hand-set value outside the list is live (render scale, frame
 * rate, GPU slow-frame threshold, texture memory, texture check
 * interval, hitch threshold, auto scale GPU budget). Every other
 * CHOICE row's array
 * is fully populated, so its stored count is already right. All
 * count consumers must go through here. */
static int gpu_get(intptr_t a);   /* with the Developer rows, below */
static int gpu_custom(void);
static int texmb_get(intptr_t a);
static int texmb_custom(void);
static int texevery_get(intptr_t a);
static int texevery_custom(void);
static int hitch_get(intptr_t a);
static int hitch_custom(void);
static int row_nchoices(const DkRow *r)
{
    if (r->choices == s_map_names[0] || r->choices == s_map_names[1] ||
        r->choices == s_map_names[2])
        return s_map_counts[r->arg];
    if (r->choices == s_custom_names)
        return s_custom_count;
    if (r->choices == s_district_choices)
        return s_district_nchoices;
    if (r->choices == s_grfi_tag_choices)
        return s_grfi_tag_nchoices;
    if (r->choices == s_grfi_chg_choices)
        return s_grfi_chg_nchoices;
    if (r->choices == k_scale_choices) return scale_custom() ? 8 : 7;
    if (r->choices == k_fpscap_choices) return fpscap_custom() ? 3 : 2;
    if (r->get == gpu_get) return gpu_custom() ? 5 : 4;
    if (r->get == gpubudget_get) return gpubudget_custom() ? 6 : 5;
    if (r->get == texmb_get) return texmb_custom() ? 4 : 3;
    if (r->get == texevery_get) return texevery_custom() ? 5 : 4;
    if (r->get == hitch_get) return hitch_custom() ? 6 : 5;
    return r->nchoices;
}
static const DkRow k_cheat_rows[] = {
    SECTION("WARNINGS"),
    CHECK("CHEAT WARNINGS", "Show the warning when the Cheats page is opened: back up your save, or use a separate save for cheat runs. Turn it off and the warning stays away; the confirmations on map jumps remain either way.", warn_get, warn_set),
    SECTION("SESSION CHEATS"),
    CHECK("INFINITE SPRAY CANS", "Spray cans are topped up as you play. This session only; nothing is written to the save.", cans_get, cans_set),
    BUTTON("TOP UP TO 10 CANS", "Bring your spray cans up to 10, once. This session only.", refill_run, tp_ready),
    BUTTON("FULL SPRAY CANS", "Refill spray cans to their cap. (TOP UP TO 10 CANS stops at 10.)", full_cans_run, tp_ready),
    BUTTON("FULL HEALTH", "Refill health to its cap, through the game's own stat setter.", full_health_run, tp_ready),
    CHECK("NO DAMAGE", "Hits still land -- reactions, hit marks and timers run as stock -- but take no health. This session only.", nodmg_get, nodmg_set),
    CHECK("UNLOCK ALL STAGES", "This session only: the stage select offers every stage. WARNING: progress in a stage entered this way is real, so saving is blocked from the first use until you load a save -- it can never reach your save.", unlock_get, unlock_set),
    BUTTON("RESTART TO TITLE", "Back to the title screen on the game's own title path. Asks first.", restart_run, NULL),
    SECTION("TELEPORT"),
    { "TELEPORT X", R_SLIDER, "The east-west coordinate the Teleport button moves you to. Seeded from where you are standing; left and right adjust, hold to go faster, and hold A while you adjust for steps of 1.", 0, tp_ready, NULL, NULL, NULL, 0, NULL, tp_getf, tp_setf, NULL, 0 },
    { "TELEPORT Y", R_SLIDER, "The height the Teleport button moves you to. Seeded from where you are standing; left and right adjust, hold to go faster, and hold A while you adjust for steps of 1.", 1, tp_ready, NULL, NULL, NULL, 0, NULL, tp_getf, tp_setf, NULL, 0 },
    { "TELEPORT Z", R_SLIDER, "The north-south coordinate the Teleport button moves you to. Seeded from where you are standing; left and right adjust, hold to go faster, and hold A while you adjust for steps of 1.", 2, tp_ready, NULL, NULL, NULL, 0, NULL, tp_getf, tp_setf, NULL, 0 },
    BUTTON("TELEPORT TO COORDINATES", "Move to the coordinates set above, on the next game update. Your position before the jump is bookmarked, so Return can undo it. Live memory only; the save is never touched.", teleport_run, tp_ready),
    BUTTON("RETURN TO BOOKMARK", "Go back to where the last teleport started from.", bookmark_run, bookmark_ok),
    SECTION("MAP JUMPS (PROGRESS)"),
    CHECK("PROTECT SAVE AFTER A JUMP", "After a map jump or redirect this session, the game's saves go to a side file (JSRFDATA.SAV.jumped) and your real save stays as it was. Turn off to let jumps save over your save. Teleport does not count: it moves you inside the current area and changes no progress. On by default; kept in the settings file.", protect_get, protect_set),
    CHOICEA("SHIBUYA-CHO", "Jump to a free-skate area in Shibuya-cho. Loads a new area; can move story progress.", map_get, map_set, s_map_names[0], 0, map_avail),
    CHOICEA("KOGANE-CHO", "Jump to a free-skate area in Kogane-cho. Loads a new area; can move story progress.", map_get, map_set, s_map_names[1], 1, map_avail),
    CHOICEA("BENTEN-CHO", "Jump to a free-skate area in Benten-cho. Loads a new area; can move story progress.", map_get, map_set, s_map_names[2], 2, map_avail),
    SECTION("POSITION SLOTS"),
    { "SLOT 1", R_INFO, "The spot slot 1 holds.", 0, NULL, NULL, NULL, NULL, 0, slot_value, NULL, NULL, NULL, 0 },
    { "SAVE TO SLOT 1", R_BUTTON, "Save where you are standing into slot 1.", 0, tp_ready, NULL, NULL, NULL, 0, NULL, NULL, NULL, slot_save_run, 0 },
    { "GO TO SLOT 1", R_BUTTON, "Return to slot 1's spot, with its facing. Only in the stage it was saved in.", 0, slot_filled, NULL, NULL, NULL, 0, NULL, NULL, NULL, slot_go_run, 0 },
    { "SLOT 2", R_INFO, "The spot slot 2 holds.", 1, NULL, NULL, NULL, NULL, 0, slot_value, NULL, NULL, NULL, 0 },
    { "SAVE TO SLOT 2", R_BUTTON, "Save where you are standing into slot 2.", 1, tp_ready, NULL, NULL, NULL, 0, NULL, NULL, NULL, slot_save_run, 0 },
    { "GO TO SLOT 2", R_BUTTON, "Return to slot 2's spot, with its facing. Only in the stage it was saved in.", 1, slot_filled, NULL, NULL, NULL, 0, NULL, NULL, NULL, slot_go_run, 0 },
    { "SLOT 3", R_INFO, "The spot slot 3 holds.", 2, NULL, NULL, NULL, NULL, 0, slot_value, NULL, NULL, NULL, 0 },
    { "SAVE TO SLOT 3", R_BUTTON, "Save where you are standing into slot 3.", 2, tp_ready, NULL, NULL, NULL, 0, NULL, NULL, NULL, slot_save_run, 0 },
    { "GO TO SLOT 3", R_BUTTON, "Return to slot 3's spot, with its facing. Only in the stage it was saved in.", 2, slot_filled, NULL, NULL, NULL, 0, NULL, NULL, NULL, slot_go_run, 0 },
    { "SLOT 4", R_INFO, "The spot slot 4 holds.", 3, NULL, NULL, NULL, NULL, 0, slot_value, NULL, NULL, NULL, 0 },
    { "SAVE TO SLOT 4", R_BUTTON, "Save where you are standing into slot 4.", 3, tp_ready, NULL, NULL, NULL, 0, NULL, NULL, NULL, slot_save_run, 0 },
    { "GO TO SLOT 4", R_BUTTON, "Return to slot 4's spot, with its facing. Only in the stage it was saved in.", 3, slot_filled, NULL, NULL, NULL, 0, NULL, NULL, NULL, slot_go_run, 0 },
};

/* Music */
static const char *k_music_names[] = {
    "USE AREA MIX", "DJ MIX 01A", "DJ MIX 01B", "DJ MIX 02A", "DJ MIX 02B",
    "DJ MIX 03A", "DJ MIX 03B", "DJ MIX 04A", "DJ MIX 04B", "DJ MIX 05A",
    "DJ MIX 05B", "DJ MIX 06A", "DJ MIX 06B", "DJ MIX 07A", "DJ MIX 07B",
    "DJ MIX 08A", "DJ MIX 08B", "DJ MIX 09A", "DJ MIX 09B"
};
/* The staged pick: what the player is lining up. The row itself shows
 * the engine's override (xbox_music_mix_override), not this copy;
 * browsing (left/right, or moving in the list) only moves the stage,
 * and confirming the list commits it through dk_ui_request_music.
 * Seeded from the engine each time the menu opens. */
static volatile int s_music_choice;
static int  music_stage(void) { return __atomic_load_n(&s_music_choice, __ATOMIC_ACQUIRE); }
static int  music_get(intptr_t a)
{
    int v = xbox_music_mix_override();   /* engine truth, not the session copy */
    (void)a;
    return v < 0 ? 0 : v > 18 ? 18 : v;
}
static void music_set(intptr_t a, int i)   /* the commit: list confirm only */
{
    (void)a;
    if (i < 0) i = 0;
    if (i > 18) i = 18;
    __atomic_store_n(&s_music_choice, i, __ATOMIC_RELEASE);
    dk_ui_request_music(i);
}
static void music_stage_step(const DkRow *row, int d)
{
    int nc = row_nchoices(row), v = music_stage() + d;
    if (v < 0) v = nc - 1;
    else if (v >= nc) v = 0;
    __atomic_store_n(&s_music_choice, v, __ATOMIC_RELEASE);
}

/* ── Tracks: on-demand play, by BGM table id ────────────────────────
 * The game's master BGM table (guest 0x1D3878) is one id namespace:
 * the 27 licensed songs of the garage picker (0x20-0x3A), the DJ sets
 * (0x3C-0x4B and set_04 at 0x1A) and the standalones share it. The
 * names below are the table's own file stems, so a pick is always a
 * real table entry -- including the three single-file sets the mix
 * row's formula cannot name (and its four picks that name files
 * which do not exist, mixes 7/8/11/12, are simply not here).
 * Confirming a pick latches its id with recomp_music_track_request;
 * the engine fires it through the game's own PlayBGM at the next
 * in-play moment, so the track changes now, not at the next stream
 * the game happens to start. The functional one-shots (clear,
 * g_over, the endings, the DJ demos) and grace (one file under two
 * ids, context unknown) are deliberately not offered. */
static const char *k_track_names[] = {
    /* the garage pool: the 27 licensed songs, table order */
    "ANSWER", "BABY T", "BIRTHDAY", "BOKFRESH", "BOUNCE", "BUTTRFLY",
    "CONCEPT", "DEALER", "FUTURE", "INTENT", "KOTO", "LATCHULA",
    "LETMOM", "LOVELOVE", "MIC", "MODEL", "OLDIES", "POOMPOOM",
    "ROCKITON", "SCRAPPY", "SNEAKMAN", "VICTORY", "WHATBOUT",
    "PATHETIC", "LIKEIT", "SWEET", "THATS",
    /* standalones */
    "TITLE", "G PARK", "AISLE10",
    /* the DJ sets, by set number */
    "SET 01A", "SET 01B", "SET 02A", "SET 02B", "SET 03A", "SET 03B",
    "SET 04", "SET 05A", "SET 05B", "S SET 06", "SET 06",
    "SET 07A", "SET 07B", "SET 08A", "SET 08B", "SET 09A", "SET 09B"
};
static const uint32_t k_track_ids[] = {
    0x20, 0x21, 0x22, 0x23, 0x24, 0x25, 0x26, 0x27, 0x28, 0x29, 0x2A,
    0x2B, 0x2C, 0x2D, 0x2E, 0x2F, 0x30, 0x31, 0x32, 0x33, 0x34, 0x35,
    0x36, 0x37, 0x38, 0x39, 0x3A,
    0x00, 0x1E, 0x1F,
    0x3C, 0x3D, 0x3E, 0x3F, 0x40, 0x4B, 0x1A, 0x41, 0x42, 0x43, 0x44,
    0x45, 0x46, 0x47, 0x48, 0x49, 0x4A
};
#define N_TRACKS ((int)(sizeof k_track_ids / sizeof k_track_ids[0]))
static const char *track_name_for_id(uint32_t id)
{
    int i;
    for (i = 0; i < N_TRACKS; i++) if (k_track_ids[i] == id) return k_track_names[i];
    return NULL;
}
static int track_index_for_id(uint32_t id)
{
    int i;
    for (i = 0; i < N_TRACKS; i++) if (k_track_ids[i] == id) return i;
    return -1;
}
/* The mix (file-override) index naming the same file as a set id, for
 * the 14 a/b sets the mix row's formula covers; -1 for anything else.
 * Mirrors kernel_file.c's formula in reverse (mix i -> s_set_%02d%c,
 * number (i+1)/2, 'a' odd / 'b' even) via the table ids. */
static int track_mix_for_id(uint32_t id)
{
    switch (id) {
    case 0x3C: return 1;  case 0x3D: return 2;  case 0x3E: return 3;
    case 0x3F: return 4;  case 0x40: return 5;  case 0x4B: return 6;
    case 0x41: return 9;  case 0x42: return 10; case 0x45: return 13;
    case 0x46: return 14; case 0x47: return 15; case 0x48: return 16;
    case 0x49: return 17; case 0x4A: return 18;
    default:   return -1;
    }
}
/* Staged/fired exactly like the mix pick: left/right and the list
 * browse move the stage, confirming the list commits -- here, by
 * latching the id for the engine's PlayBGM trigger. The row shows
 * the engine's current track (the sound manager's own bookkeeping),
 * falling back to the stage when the game is playing something the
 * list does not offer. Seeded from the engine each menu open. */
static volatile int s_track_choice;
static int  track_stage(void) { return __atomic_load_n(&s_track_choice, __ATOMIC_ACQUIRE); }
static int  track_get(intptr_t a)
{
    int i;
    (void)a;
    i = track_index_for_id(recomp_music_now_id());
    if (i >= 0) return i;
    i = track_stage();
    return i < 0 ? 0 : i >= N_TRACKS ? N_TRACKS - 1 : i;
}
static void track_set(intptr_t a, int i)   /* the commit: list confirm only */
{
    uint32_t id;
    int mix;
    (void)a;
    if (i < 0) i = 0;
    if (i >= N_TRACKS) i = N_TRACKS - 1;
    __atomic_store_n(&s_track_choice, i, __ATOMIC_RELEASE);
    id = k_track_ids[i];
    recomp_music_track_request(id);
    /* Keep the file-level override from rewriting the stream this
     * pick is about to open: a formula set keeps its own mix (so
     * later natural opens of the same set keep the pick), everything
     * else clears the override -- a song's or a single set's leaf
     * never matches the mix matcher's pattern, so nothing can
     * substitute it once the override is out of the way. */
    mix = track_mix_for_id(id);
    dk_ui_request_music(mix >= 0 ? mix : 0);
    fprintf(stderr, "[TRACK] menu pick %s (table id %u) latched; file override -> %s\n",
            k_track_names[i], id, mix >= 0 ? k_music_names[mix] : "USE AREA MIX");
}
static void track_stage_step(const DkRow *row, int d)
{
    int nc = row_nchoices(row), v = track_stage() + d;
    if (v < 0) v = nc - 1;
    else if (v >= nc) v = 0;
    __atomic_store_n(&s_track_choice, v, __ATOMIC_RELEASE);
}
static double menu_now(void);   /* defined with the Developer rows, below */
/* The shuffle pick's pool (item 39, cross-pool): which side of the
 * music RANDOM TRACK draws from -- the game's tracks, the player's
 * custom tracks, or both together. The settings file's shuffle_pool
 * key, through a cache like the other rows; GAME ONLY is the
 * default and the standing behaviour. */
static const char *k_shuffle_pool_choices[] = { "GAME ONLY", "CUSTOM ONLY", "BOTH" };
static int s_shuffle_pool_cache = -1;
static int  shufflepool_get(intptr_t a)
{
    (void)a;
    if (s_shuffle_pool_cache < 0) {
        s_shuffle_pool_cache = cfg_get("shuffle_pool", 0);
        if (s_shuffle_pool_cache < 0 || s_shuffle_pool_cache > 2) s_shuffle_pool_cache = 0;     /* a number no version wrote */
    }
    return s_shuffle_pool_cache;
}
static void shufflepool_set(intptr_t a, int i) { (void)a; s_shuffle_pool_cache = i; cfg_set("shuffle_pool", i); }
static void custom_set(intptr_t a, int i);   /* the custom pick's commit, below */
static void custom_scan(void);               /* the folder scan, below */

/* A draw's commit: the winning side's own -- the latch, the
 * override reconciliation and the log line are the pick's own. */
static void track_random_commit(const struct shuffle_pool_pick *pick)
{
    if (pick->custom) custom_set(0, pick->index);
    else track_set(0, pick->index);
}
/* A shuffle over the pool SHUFFLE POOL names, through the winning
 * side's own commit -- the latch, the override reconciliation and
 * the log line are the pick's own (track_set for a game track,
 * custom_set for a custom file). The draw is shuffle_pool.h's:
 * item 39's clock-mixed seed and the game's own LCG, weighted by
 * what each side holds. The game's own in-area shuffle is not this
 * pick and stays on the game's tracks: the dispatcher makes those
 * picks inside the game, from its own tables (see shuffle_pool.h). */
static void track_random_run(intptr_t a)
{
    struct shuffle_pool_pick pick;
    double now = menu_now();
    uint32_t secs = (uint32_t)now;
    uint32_t state = shuffle_seed_from_clock(secs,
                        (uint32_t)((now - (double)secs) * 1000000.0));
    (void)a;
    if (!shuffle_pool_draw(&state, shufflepool_get(0), N_TRACKS,
                           s_custom_count, &pick)) {
        /* The scoped pools are empty -- CUSTOM ONLY with an empty
         * folder. The button is never dead: the game's list, as it
         * always was. */
        shuffle_pool_draw(&state, SHUFFLE_POOL_GAME_ONLY, N_TRACKS, 0, &pick);
        fprintf(stderr, "[TRACK] random pick: the shuffle pool is empty; the game's list instead\n");
    }
    track_random_commit(&pick);
}
static void track_cancel_run(intptr_t a)
{ (void)a; recomp_music_track_cancel(); }
#if defined(XBOXRECOMP_ENCORE_MENU)
/* NEXT TRACK (Android, 0.2.10): the track after the one playing, in
 * the PLAY A TRACK list's order, through the same commit (the latch,
 * the override reconciliation and the [TRACK] line), so the
 * now-playing banner names it as it does any pick. A second press
 * before it plays steps on from the latched one; with nothing from
 * the list playing yet, the staged pick plays. The playlist design's
 * first stage was this menu row; item 39 added the gameplay button
 * the design waited for, on Black -- a button the game never reads,
 * so no D-pad question arises. Host-side only: nothing in it reads
 * a game value that needs proving. */
static void track_next_run(intptr_t a)
{
    int pend = recomp_music_track_pending(), i;
    (void)a;
    i = pend >= 0 ? track_index_for_id((uint32_t)pend) : track_index_for_id(recomp_music_now_id());
    if (i < 0) {
        i = track_stage();
        track_set(0, i < 0 ? 0 : i);
        return;
    }
    track_set(0, (i + 1) % N_TRACKS);
}
/* Does a shuffle pick name the track already playing -- or the
 * pick still waiting to play, the base track_next_run steps on
 * from? A custom pick is named by its leaf, through the engine's
 * own bookkeeping (music_now reads the same pair); a game pick by
 * its place in the list. */
static int track_pick_is_current(const struct shuffle_pool_pick *pick)
{
    if (recomp_custom_track_state() != 0) {
        const char *leaf = recomp_custom_track_name();
        int i;
        if (leaf) {
            for (i = 0; i < s_custom_count; i++)
                if (!strcmp(s_custom_leaf[i], leaf))
                    return pick->custom && pick->index == i;
            return 0;   /* a custom file outside the scan's list */
        }
    }
    if (pick->custom) return 0;
    {
        int pend = recomp_music_track_pending();
        int cur = pend >= 0 ? track_index_for_id((uint32_t)pend)
                            : track_index_for_id(recomp_music_now_id());
        return cur >= 0 && pick->index == cur;
    }
}
/* The left bumper in play (item 39; a shuffle since Dec 26, on
 * Brandon's word): the pool draw RANDOM TRACK and the phone's
 * SHUFFLE make, through the same commits -- taken again while it
 * names the track already playing, because a shuffle that lands
 * where you already are is no skip at all. The re-draw is bounded
 * by the pool's own size: a pool holding one track has nowhere
 * else to go, and that pick stands. The bumper first stepped to
 * the next track in the list; that step lives on in the NEXT
 * TRACK row and the phone's NEXT, untouched. */
void dk_ui_music_shuffle_button(void)
{
    struct shuffle_pool_pick pick;
    double now = menu_now();
    uint32_t secs = (uint32_t)now;
    uint32_t state = shuffle_seed_from_clock(secs,
                        (uint32_t)((now - (double)secs) * 1000000.0));
    int scope = shufflepool_get(0), total, tries;
    if (!shuffle_pool_draw(&state, scope, N_TRACKS,
                           s_custom_count, &pick)) {
        /* The scoped pools are empty -- CUSTOM ONLY with an empty
         * folder. The button is never dead: the game's list, as it
         * always was. */
        shuffle_pool_draw(&state, SHUFFLE_POOL_GAME_ONLY, N_TRACKS, 0, &pick);
        fprintf(stderr, "[TRACK] random pick: the shuffle pool is empty; the game's list instead\n");
        scope = SHUFFLE_POOL_GAME_ONLY;
    }
    total = scope == SHUFFLE_POOL_CUSTOM_ONLY ? s_custom_count
          : scope == SHUFFLE_POOL_BOTH ? N_TRACKS + s_custom_count
          : N_TRACKS;
    for (tries = 1; tries < total && track_pick_is_current(&pick); tries++)
        shuffle_pool_draw(&state, scope, N_TRACKS, s_custom_count, &pick);
    track_random_commit(&pick);
}

/* Does a shuffle pick name the custom file that just finished --
 * the auto-draw's avoid, where the bumper's is the track already
 * playing? Named by its leaf through the scan's list, as
 * track_pick_is_current names a playing custom. A game pick can
 * never name it, and a leaf the scan no longer lists (the file
 * went away) names nothing. */
static int track_pick_is_finished(const struct shuffle_pool_pick *pick,
                                  const char *finished_leaf)
{
    if (!pick->custom || !finished_leaf || !finished_leaf[0]) return 0;
    if (pick->index < 0 || pick->index >= s_custom_count) return 0;
    return !strcmp(s_custom_leaf[pick->index], finished_leaf);
}

/* The folder is read when the menu opens; a custom track can end
 * before it ever has, and the draw's pool would then read as
 * empty on the custom side. The auto-draw scans once, behind
 * the same guard shape as the phone's phone_scan. */
static void autodraw_scan_once(void)
{
    static int done;
    if (done || s_custom_count > 0) return;
    done = 1;
    custom_scan();
}

/* The auto-draw (Dec 26): a custom track that ended on
 * its own draws the next one from the shuffle pool -- the
 * bumper's draw and commits, no second draw and no stepper. The
 * avoid is the file that just finished, not the track playing:
 * the draw is taken again while it names that file, bounded by
 * the pool's size, so a pool holding only that file replays it.
 * The commit latches like any pick; the flow fires it next
 * step, and a custom pick re-arms the hand-back when it fires,
 * so chained customs keep drawing. Fills drew and scope_name
 * with what was drawn, for the host's log line, and returns 1;
 * returns 0 when nothing could be drawn, and the caller falls
 * back to the hand-back. */
int dk_ui_music_shuffle_autodraw(const char *finished_leaf,
                                 char *drew, size_t drew_sz,
                                 char *scope_name, size_t scope_sz)
{
    struct shuffle_pool_pick pick;
    double now = menu_now();
    uint32_t secs = (uint32_t)now;
    uint32_t state = shuffle_seed_from_clock(secs,
                        (uint32_t)((now - (double)secs) * 1000000.0));
    int scope = shufflepool_get(0), total, tries;
    autodraw_scan_once();
    if (!shuffle_pool_draw(&state, scope, N_TRACKS,
                           s_custom_count, &pick)) {
        /* The scoped pools are empty -- CUSTOM ONLY with an
         * empty folder. The game's list instead, as every
         * draw does. */
        shuffle_pool_draw(&state, SHUFFLE_POOL_GAME_ONLY, N_TRACKS, 0, &pick);
        fprintf(stderr, "[TRACK] random pick: the shuffle pool is empty; the game's list instead\n");
        scope = SHUFFLE_POOL_GAME_ONLY;
    }
    total = scope == SHUFFLE_POOL_CUSTOM_ONLY ? s_custom_count
          : scope == SHUFFLE_POOL_BOTH ? N_TRACKS + s_custom_count
          : N_TRACKS;
    for (tries = 1; tries < total && track_pick_is_finished(&pick, finished_leaf); tries++)
        shuffle_pool_draw(&state, scope, N_TRACKS, s_custom_count, &pick);
    track_random_commit(&pick);
    if (drew && drew_sz)
        snprintf(drew, drew_sz, "%s track '%s'",
                 pick.custom ? "custom" : "game",
                 pick.custom ? s_custom_leaf[pick.index]
                             : k_track_names[pick.index]);
    if (scope_name && scope_sz)
        snprintf(scope_name, scope_sz, "%s", k_shuffle_pool_choices[scope]);
    return 1;
}
#endif

static int  track_pending(intptr_t a)
{ (void)a; return recomp_music_track_pending() >= 0; }

/* ── Custom tracks: user-supplied .adx files ─────────────────────────
 * The app dir's custom_tracks folder, scanned each time the menu
 * opens (at the seed point in xbox_MenuSetOpen, with the mix and
 * track seeds). A file is listed only if it passes a real ADX header
 * check: the game decodes ADX itself and raises its disc-error
 * screen on a stream it cannot parse, so a renamed MP3 must never
 * reach it -- the scan is the feature's load-bearing wall, not a
 * courtesy. Confirming a pick latches the leaf name with
 * recomp_custom_track_request; the engine fires it on the SET 01A
 * carrier stream through the kernel's one-shot host redirect (see
 * recomp_manual.c and kernel_file.c). The scan's storage is declared
 * up by row_nchoices, which reads the count. */
/* CUSTOMSCAN-BEGIN -- the scan functions (libc and
 * recomp_custom_track_label only, over the storage declared above
 * row_nchoices): the host unit test (tests/custom_scan) extracts this
 * span verbatim, declares the same storage, and runs it against a
 * synthetic folder. */
static int custom_name_is_adx(const char *name)
{
    size_t len = strlen(name);
    const char *e;
    if (len <= 4) return 0;
    e = name + len - 4;
    return e[0] == '.'
        && (e[1] == 'a' || e[1] == 'A')
        && (e[2] == 'd' || e[2] == 'D')
        && (e[3] == 'x' || e[3] == 'X');
}
/* The ADX header is self-describing and big-endian: signature 0x8000
 * at bytes 0-1, the copyright/data-start offset at bytes 2-3 (header
 * padding, not a format field; not tested), encoding type at byte 4
 * (0x03 standard ADPCM, 0x04 ADPCM with scale; 0x10 and up are AHX, a
 * different codec), channel count at byte 7, sample rate and total
 * samples as big-endian u32s at bytes 8-11 and 12-15, and the format
 * version (3 or 4) at byte 18. Byte 6 is the sample bit depth, not
 * the version. Anything else is not a file the game's decoder can be
 * handed. */
static int custom_adx_header_valid(const unsigned char *hdr, size_t rd, long total)
{
    uint32_t rate, samples;
    if (total < 64 || rd < 32) return 0;
    if (hdr[0] != 0x80 || hdr[1] != 0x00) return 0;
    if (hdr[4] != 0x03 && hdr[4] != 0x04) return 0;
    if (hdr[18] != 3 && hdr[18] != 4) return 0;
    if (hdr[7] < 1 || hdr[7] > 2) return 0;
    rate = ((uint32_t)hdr[8] << 24) | ((uint32_t)hdr[9] << 16)
         | ((uint32_t)hdr[10] << 8) | (uint32_t)hdr[11];
    if (rate < 8000u || rate > 96000u) return 0;
    samples = ((uint32_t)hdr[12] << 24) | ((uint32_t)hdr[13] << 16)
            | ((uint32_t)hdr[14] << 8) | (uint32_t)hdr[15];
    if (samples == 0) return 0;
    return 1;
}
static int custom_foldcmp(const void *a, const void *b)
{
    const unsigned char *x = (const unsigned char *)a;
    const unsigned char *y = (const unsigned char *)b;
    for (;;) {
        unsigned char cx = (*x >= 'A' && *x <= 'Z') ? (unsigned char)(*x - 'A' + 'a') : *x;
        unsigned char cy = (*y >= 'A' && *y <= 'Z') ? (unsigned char)(*y - 'A' + 'a') : *y;
        if (cx != cy || !cx) return (int)cx - (int)cy;
        x++; y++;
    }
}
/* One track as the lists sort it: by the name shown, then by file. */
typedef struct { char label[CUSTOM_LABEL_MAX]; char leaf[CUSTOM_NAME_MAX]; } CustomRow;
static int custom_rowcmp(const void *a, const void *b)
{
    const CustomRow *x = (const CustomRow *)a, *y = (const CustomRow *)b;
    int c = custom_foldcmp(x->label, y->label);
    return c ? c : custom_foldcmp(x->leaf, y->leaf);
}
/* The names for the lists. Two tracks can be given one name, and then
 * both say which file they are; a name cut to fit ends on a whole
 * character. */
static void custom_label_rows(void)
{
    static CustomRow rows[CUSTOM_MAX];
    char full[320];
    int i;
    for (i = 0; i < s_custom_count; i++) {
        size_t n;
        strcpy(rows[i].leaf, s_custom_leaf[i]);
        recomp_custom_track_label(rows[i].leaf, full, sizeof full);
        if (!full[0]) snprintf(full, sizeof full, "%s", rows[i].leaf);
        n = strlen(full);
        if (n >= CUSTOM_LABEL_MAX) {
            n = CUSTOM_LABEL_MAX - 1;
            while (n && ((unsigned char)full[n] & 0xC0) == 0x80) n--;
        }
        memcpy(rows[i].label, full, n);
        rows[i].label[n] = 0;
    }
    if (s_custom_count > 1)
        qsort(rows, (size_t)s_custom_count, sizeof rows[0], custom_rowcmp);
    for (i = 0; i < s_custom_count; i++) {
        int twin = (i > 0 && !custom_foldcmp(rows[i].label, rows[i - 1].label))
                || (i + 1 < s_custom_count && !custom_foldcmp(rows[i].label, rows[i + 1].label));
        strcpy(s_custom_leaf[i], rows[i].leaf);
        if (twin && strcmp(rows[i].label, rows[i].leaf))
            snprintf(s_custom_label[i], CUSTOM_LABEL_MAX, "%.*s (%.40s)",
                     50, rows[i].label, rows[i].leaf);
        else
            strcpy(s_custom_label[i], rows[i].label);
        s_custom_names[i] = s_custom_label[i];
    }
}
static void custom_scan_dir(const char *dir)
{
    DIR *d;
    struct dirent *de;
    int i;
    s_custom_count = 0;
    s_custom_invalid = 0;
    s_custom_capped = 0;
    for (i = 0; i < CUSTOM_MAX; i++) s_custom_names[i] = "";
    d = opendir(dir);
    if (!d) return;
    while ((de = readdir(d)) != NULL) {
        char path[512];
        unsigned char hdr[32];
        FILE *f;
        size_t rd;
        long total;
        if (!custom_name_is_adx(de->d_name)) continue;
        if (strlen(de->d_name) >= CUSTOM_NAME_MAX) { s_custom_invalid++; continue; }
        snprintf(path, sizeof path, "%s/%s", dir, de->d_name);
        f = fopen(path, "rb");
        if (!f) { s_custom_invalid++; continue; }
        rd = fread(hdr, 1, sizeof hdr, f);
        total = fseek(f, 0, SEEK_END) == 0 ? ftell(f) : -1;
        fclose(f);
        if (!custom_adx_header_valid(hdr, rd, total)) { s_custom_invalid++; continue; }
        if (s_custom_count >= CUSTOM_MAX) { s_custom_capped = 1; continue; }
        strcpy(s_custom_leaf[s_custom_count], de->d_name);
        s_custom_count++;
    }
    closedir(d);
    /* FAT readdir order is arbitrary; the list reads alphabetically by
     * the names shown, like the track list above it. */
    custom_label_rows();
}
/* CUSTOMSCAN-END */
static void custom_scan(void)
{
    custom_scan_dir(CUSTOM_DIR);
    __atomic_store_n(&s_custom_choice, 0, __ATOMIC_RELEASE);
    __atomic_store_n(&s_trkrm_choice, 0, __ATOMIC_RELEASE);   /* its list is this one too (row 1980) */
    fprintf(stderr, "[CUSTOM] scan: %d track(s) ready, %d skipped (not valid ADX)%s\n",
            s_custom_count, s_custom_invalid, s_custom_capped ? ", list capped" : "");
}
/* Staged/fired exactly like the track pick: left/right and the list
 * browse move the stage, confirming the list commits by latching the
 * leaf for the engine's carrier fire. */
static int  custom_stage(void) { return __atomic_load_n(&s_custom_choice, __ATOMIC_ACQUIRE); }
static int  custom_avail(intptr_t a) { (void)a; return s_custom_count > 0; }
static int  custom_get(intptr_t a)
{
    int i = custom_stage();
    (void)a;
    if (i < 0) i = 0;
    if (i >= s_custom_count) i = s_custom_count - 1;
    return i < 0 ? 0 : i;
}
static void custom_set(intptr_t a, int i)   /* the commit: list confirm only */
{
    (void)a;
    if (s_custom_count <= 0) return;
    if (i < 0) i = 0;
    if (i >= s_custom_count) i = s_custom_count - 1;
    __atomic_store_n(&s_custom_choice, i, __ATOMIC_RELEASE);
    recomp_custom_track_request(s_custom_leaf[i]);
    /* The kernel redirect serves this pick, not the mix formula:
     * keep the override out of the carrier stream's way, exactly as
     * a non-formula track pick does. */
    dk_ui_request_music(0);
    fprintf(stderr, "[CUSTOM] menu pick %s latched; file override -> USE AREA MIX\n",
            s_custom_leaf[i]);
}
static void custom_stage_step(const DkRow *row, int d)
{
    int nc = row_nchoices(row), v = custom_stage() + d;
    if (nc <= 0) return;
    if (v < 0) v = nc - 1;
    else if (v >= nc) v = 0;
    __atomic_store_n(&s_custom_choice, v, __ATOMIC_RELEASE);
}

/* ── Custom tracks: taking one back out ─────────────────────────────
 * REMOVE CUSTOM TRACK shares the scan's list with PLAY A CUSTOM
 * TRACK (the same s_custom_names / s_custom_leaf storage) but
 * stages its own pick, so browsing one never moves the other.
 * Confirming the list asks first, naming the track; the modal's
 * confirm hands the leaf to the engine
 * (recomp_track_remove_request), which runs the removal on the
 * flow thread -- track_remove.h's sequence: the gate, the exact-
 * name verify, the verified backup of the whole folder, the dry
 * run, the delete. No ALLOW switch, by the owner's ask: the
 * two-step (pick it from the list, then confirm it by name) is
 * the gate, the same shape as REMOVE IMPORTED TAG's confirm. */
static char s_trkrm_leaf[CUSTOM_NAME_MAX];   /* the file the question on screen names */
static int  trkrm_stage(void) { return __atomic_load_n(&s_trkrm_choice, __ATOMIC_ACQUIRE); }
static int  trkrm_get(intptr_t a)
{
    int i = trkrm_stage();
    (void)a;
    if (i < 0) i = 0;
    if (i >= s_custom_count) i = s_custom_count - 1;
    return i < 0 ? 0 : i;
}
static void trkrm_set(intptr_t a, int i)   /* the commit: list confirm only */
{
    char body[MODAL_BODY_MAX], label[256];
    (void)a;
    if (s_custom_count <= 0) return;
    if (i < 0) i = 0;
    if (i >= s_custom_count) i = s_custom_count - 1;
    __atomic_store_n(&s_trkrm_choice, i, __ATOMIC_RELEASE);
    recomp_custom_track_label(s_custom_leaf[i], label, sizeof label);
    if (!label[0]) snprintf(label, sizeof label, "%s", s_custom_leaf[i]);
    snprintf(body, sizeof body,
             "Take %s out of the custom_tracks folder?\n\n"
             "The whole folder is copied into save-backups first, "
             "and the removal only runs when that copy checks out. "
             "Then the track file and its name file are deleted by "
             "name. This cannot be undone.", label);
    snprintf(s_trkrm_leaf, sizeof s_trkrm_leaf, "%s", s_custom_leaf[i]);
    modal_open(ACT_TRACK_REMOVE, (uint32_t)i, "REMOVE CUSTOM TRACK",
               body);
}
static void trkrm_stage_step(const DkRow *row, int d)
{
    int nc = row_nchoices(row), v = trkrm_stage() + d;
    if (nc <= 0) return;
    if (v < 0) v = nc - 1;
    else if (v >= nc) v = 0;
    __atomic_store_n(&s_trkrm_choice, v, __ATOMIC_RELEASE);
}
#if defined(XBOXRECOMP_ENCORE_MENU)
/* ADD CUSTOM TRACKS closes the menu and asks the app for the phone's
 * file picker, the way MOVE AND RESIZE CONTROLS asks for the layout
 * editor (encore_tracks_import_take, read as the menu closes). The app
 * copies each picked file that reads as ADX into the custom_tracks
 * folder, and the next open's scan lists it. A phone's file manager
 * cannot reach that folder (Android/data), so without a computer this
 * is the way in. */
static volatile int s_tracks_import;
static void tracks_import_run(intptr_t a)
{
    (void)a;
    __atomic_store_n(&s_tracks_import, 1, __ATOMIC_RELEASE);
    xbox_MenuSetOpen(0);
}
/* The app's side: was the file picker asked for (taken once). */
int encore_tracks_import_take(void);
int encore_tracks_import_take(void) { return __atomic_exchange_n(&s_tracks_import, 0, __ATOMIC_ACQ_REL); }

/* NAME CUSTOM TRACKS, the same way: the app lists the folder's songs and
 * takes a title and an artist for each (encore_tracks_name_take). */
static volatile int s_tracks_name;
static void tracks_name_run(intptr_t a)
{
    (void)a;
    __atomic_store_n(&s_tracks_name, 1, __ATOMIC_RELEASE);
    xbox_MenuSetOpen(0);
}
int encore_tracks_name_take(void);
int encore_tracks_name_take(void) { return __atomic_exchange_n(&s_tracks_name, 0, __ATOMIC_ACQ_REL); }

/* ADD GRAFFITI is its own page (the GRAFFITI page, below), not a
 * MUSIC row: it closes the menu and asks the app for the phone's
 * picker through its own flag, in ADD CUSTOM TRACKS' shape
 * (encore_graffiti_import_take, read as the menu closes). The app
 * turns each picked picture into an EGT1 container in the
 * graffiti-import folder, and the engine's importer (recomp_manual.c)
 * makes it a real tag the next time the Garage graffiti list opens. */
static volatile int s_graffiti_import;
static void graffiti_import_run(intptr_t a)
{
    (void)a;
    __atomic_store_n(&s_graffiti_import, 1, __ATOMIC_RELEASE);
    xbox_MenuSetOpen(0);
}
/* The app's side: was the picture picker asked for (taken once). */
int encore_graffiti_import_take(void);
int encore_graffiti_import_take(void) { return __atomic_exchange_n(&s_graffiti_import, 0, __ATOMIC_ACQ_REL); }

/* The app's side: was EXPORT LOGS tapped (taken once). The state
 * and the run function live with the FILE page rows, above. */
int encore_log_export_take(void);
int encore_log_export_take(void) { return __atomic_exchange_n(&s_log_export, 0, __ATOMIC_ACQ_REL); }
#endif

/* The importer's kill switch (0.2.18): the engine reads
 * RECOMP_GRAFFITI_IMPORT (or RECOMP_GRFI_IMPORT) on every import
 * run, so this applies at once; the options.txt line keeps it for
 * the next start. On by default. */
static int  grfirow_get(intptr_t a)
{ (void)a; const char *e = encore_env_get("RECOMP_GRAFFITI_IMPORT");
  if (e) return e[0] != '0';
  e = encore_env_get("RECOMP_GRFI_IMPORT"); return !(e && e[0] == '0'); }
static void grfirow_set(intptr_t a, int on)
{ (void)a; encore_env_set("RECOMP_GRAFFITI_IMPORT", on ? "1" : "0");
  encore_env_set("RECOMP_GRFI_IMPORT", on ? "1" : "0");
  options_set_int("RECOMP_GRAFFITI_IMPORT", on); }

extern const char *recomp_graffiti_import_dir(void);   /* port/recomp_manual.c */
static const char *graffiti_about(intptr_t a, char *buf, size_t n)
{
    const char *d = recomp_graffiti_import_dir(), *shown = strstr(d, "/Android/");
    (void)a;
    /* The folder goes last: a phone's path is the long part. */
    snprintf(buf, n,
        "SIZE: A PICTURE GOES TO THE NEAREST SHAPE: SQUARE IS S, 3:2 IS M, 2:1 IS L, WIDER IS XL. IT ISN'T CROPPED OR STRETCHED. THE REST STAYS CLEAR.\n\n"
        "WHEN: NEW TAGS JOIN THE GAME'S LIST THE NEXT TIME IT STARTS, UP TO 280 IN ALL.\n\n"
        "LIMITS: 4096 PIXELS ON A SIDE AND 16 MB.\n\n"
#if defined(XBOXRECOMP_ENCORE_MENU)
        "ENCORE STUDIO: PICK .EGT TAGS WITH ADD GRAFFITI, OR COPY THEM TO THE FOLDER BY USB.\n\n"
#else
        "ENCORE STUDIO: COPY .EGT TAGS TO THE FOLDER BY USB.\n\n"
#endif
        "REMOVING: THE TAG'S SAVE IS COPIED TO SAVE-BACKUPS FIRST.\n\n"
        "FOLDER: %s", shown ? shown + 1 : d);
    for (char *p = buf; *p; p++)
        if (*p >= 'a' && *p <= 'z') *p = (char)(*p - 'a' + 'A');
    return buf;
}

/* ── District soundtracks: an assignment per free-skate area ─────────
 * One assignment for each area of jsrf_maps.h -- the same 14
 * free-skate missions the map jumps offer, grouped by their
 * districts: DEFAULT (the game's own music), one of the track
 * table's entries (the licensed songs, the standalones and every
 * DJ set share that id namespace, so "a set, or a specific track"
 * is one list), or one of the scanned custom tracks. The engine
 * (recomp_manual.c) owns the table, loads it from the settings
 * file at the first flow frame, and fires an area's assignment
 * through the game's own PlayBGM when the area is entered; this
 * page is the editor. A commit here updates the engine's table
 * and rewrites the area's settings line (district_music_<MISSION>
 * = T<id> or C<leaf>; DEFAULT drops the line) through the same
 * file_set every other setting uses, so an assignment survives
 * exactly like a setting does.
 *
 * Staged like the custom pick, per row: left and right move the
 * row's stage, the list confirms. All 14 rows share one choice
 * list -- DEFAULT, then the track names, then the custom leaves,
 * rebuilt at every menu open after the scan -- and each row's get
 * returns its own stage, seeded from the committed assignment at
 * the same open. */
#define DISTRICT_KIND_TRACK  1   /* recomp_manual.c's kinds; keep in step */
#define DISTRICT_KIND_CUSTOM 2
static volatile int s_district_stage[JSRF_MAP_COUNT];

static void district_build_choices(void)
{
    int i, n = 0;
    s_district_choices[n++] = "DEFAULT";
    for (i = 0; i < N_TRACKS && n < DISTRICT_CHOICES_MAX; i++)
        s_district_choices[n++] = k_track_names[i];
    for (i = 0; i < s_custom_count && n < DISTRICT_CHOICES_MAX; i++)
        s_district_choices[n++] = s_custom_names[i];
    s_district_nchoices = n;
}
/* The shared-list index of an area's committed assignment. A stored
 * leaf the current scan no longer lists (deleted, or the folder
 * changed) has no index: the row shows DEFAULT while the engine
 * keeps the assignment and falls back to the game's music if the
 * file is still gone at the fire -- DISTRICT STATUS names the gap,
 * and the assignment works again if the file comes back. */
static int district_index_of(uint32_t mission)
{
    uint32_t id = 0;
    char leaf[CUSTOM_NAME_MAX];
    int kind = recomp_district_music_get(mission, &id, leaf, sizeof leaf), i;
    if (kind == DISTRICT_KIND_TRACK) {
        i = track_index_for_id(id);
        return i >= 0 ? 1 + i : 0;
    }
    if (kind == DISTRICT_KIND_CUSTOM) {
        for (i = 0; i < s_custom_count; i++)
            if (!strcmp(s_custom_leaf[i], leaf)) return 1 + N_TRACKS + i;
        return 0;
    }
    return 0;
}
static void district_seed(void)
{
    int i;
    district_build_choices();
    for (i = 0; i < JSRF_MAP_COUNT; i++)
        __atomic_store_n(&s_district_stage[i],
                         district_index_of(k_jsrf_maps[i].mission),
                         __ATOMIC_RELEASE);
}
static int district_stage_of(intptr_t a)
{
    int v = __atomic_load_n(&s_district_stage[a], __ATOMIC_ACQUIRE);
    if (v < 0) v = 0;
    if (v >= s_district_nchoices) v = s_district_nchoices - 1;
    return v < 0 ? 0 : v;
}
static int  district_get(intptr_t a) { return district_stage_of(a); }
static void district_stage_step(const DkRow *row, int d)
{
    int nc = row_nchoices(row), v;
    if (nc <= 0) return;
    v = district_stage_of(row->arg) + d;
    if (v < 0) v = nc - 1;
    else if (v >= nc) v = 0;
    __atomic_store_n(&s_district_stage[row->arg], v, __ATOMIC_RELEASE);
}
static void district_store(uint32_t mission, const char *val)
{
    char path[1024], key[32];
    cfg_path(path, sizeof path);
    if (!path[0]) return;
    snprintf(key, sizeof key, "district_music_%08X", mission);
    file_set(path, key, val ? val : "", val == NULL);
}
static void district_set(intptr_t a, int i)   /* the commit: list confirm only */
{
    uint32_t mission = k_jsrf_maps[a].mission;
    if (i < 0) i = 0;
    if (i >= s_district_nchoices) i = s_district_nchoices - 1;
    if (i == 0) {
        recomp_district_music_set(mission, 0, 0, NULL);
        district_store(mission, NULL);
        fprintf(stderr, "[DISTRICT] menu: %s -> DEFAULT (the game's own music)\n",
                k_jsrf_maps[a].name);
    } else if (i <= N_TRACKS) {
        uint32_t id = k_track_ids[i - 1];
        char val[16];
        recomp_district_music_set(mission, DISTRICT_KIND_TRACK, id, NULL);
        snprintf(val, sizeof val, "T%u", id);
        district_store(mission, val);
        fprintf(stderr, "[DISTRICT] menu: %s -> %s (table id %u)\n",
                k_jsrf_maps[a].name, k_track_names[i - 1], id);
    } else if (i - 1 - N_TRACKS < s_custom_count) {
        const char *leaf = s_custom_leaf[i - 1 - N_TRACKS];
        char val[CUSTOM_NAME_MAX + 2];
        recomp_district_music_set(mission, DISTRICT_KIND_CUSTOM, 0, leaf);
        snprintf(val, sizeof val, "C%s", leaf);
        district_store(mission, val);
        fprintf(stderr, "[DISTRICT] menu: %s -> custom track %s\n",
                k_jsrf_maps[a].name, leaf);
    }
    __atomic_store_n(&s_district_stage[a], district_index_of(mission),
                     __ATOMIC_RELEASE);
}
static void district_clear_all(void)
{
    int i;
    for (i = 0; i < JSRF_MAP_COUNT; i++) {
        recomp_district_music_set(k_jsrf_maps[i].mission, 0, 0, NULL);
        district_store(k_jsrf_maps[i].mission, NULL);
        __atomic_store_n(&s_district_stage[i], 0, __ATOMIC_RELEASE);
    }
}
/* A song's name is cut here to what tells it from the next, so that all
 * the areas fit the front end's buffer (DK_INFO_MAX) even with every one
 * on a song that has left the folder (row 1775). */
#define DISTRICT_LABEL_MAX 48
#define DISTRICT_LINE_MAX  160
static const char *district_status(intptr_t a, char *buf, size_t n)
{
    size_t off = 0;
    int i, any = 0, more = 0;
    (void)a;
    for (i = 0; i < JSRF_MAP_COUNT; i++) {
        uint32_t id = 0;
        char line[DISTRICT_LINE_MAX];
        size_t len;
        char leaf[CUSTOM_NAME_MAX];
        int kind = recomp_district_music_get(k_jsrf_maps[i].mission,
                                             &id, leaf, sizeof leaf), j, t;
        char name[48];
        if (!kind) continue;
        any = 1;
        snprintf(name, sizeof name, "%s", k_jsrf_maps[i].name);
        for (t = 0; name[t]; t++)
            if (name[t] >= 'a' && name[t] <= 'z')
                name[t] = (char)(name[t] - 'a' + 'A');
        if (kind == DISTRICT_KIND_TRACK) {
            const char *nm = track_name_for_id(id);
            if (nm)
                snprintf(line, sizeof line, "%s: %s.", name, nm);
            else
                snprintf(line, sizeof line, "%s: TABLE ID %u.", name, id);
        } else {
            int found = 0;
            char label[256];
            recomp_custom_track_label(leaf, label, sizeof label);
            if (strlen(label) > DISTRICT_LABEL_MAX) {
                int cut = DISTRICT_LABEL_MAX - 3;
                while (cut > 0 && ((unsigned char)label[cut] & 0xC0) == 0x80) cut--;
                strcpy(label + cut, "...");
            }
            for (j = 0; j < s_custom_count; j++)
                if (!strcmp(s_custom_leaf[j], leaf)) { found = 1; break; }
            snprintf(line, sizeof line, "%s: %s%s.", name, label,
                     found ? "" : " (NOT IN THE FOLDER NOW - THE GAME'S MUSIC PLAYS)");
        }
        /* Whole lines only, and a count of any that have no room. */
        len = strlen(line) + (off > 0);
        if (more || off + len + sizeof "\n+99 MORE" > n) { more++; continue; }
        off += (size_t)snprintf(buf + off, n - off, "%s%s", off ? "\n" : "", line);
    }
    if (more) snprintf(buf + off, n - off, "%s+%d MORE", off ? "\n" : "", more);
    if (!any)
        snprintf(buf, n, "NO AREAS SET");
    return buf;
}

/* ── Now playing ───────────────────────────────────────────────────
 * The toggle for the track-name banner. The banner itself lives in
 * the front-end and the kernel (kernel_file.c publishes the name
 * when a chosen track starts); this row is the switch: the settings
 * file's now_playing key is the store, and the setter also pushes
 * the live value into the kernel, whose own lazy seed reads the
 * same key before the first banner of a session. */
static int  np_get(intptr_t a) { (void)a; if (s_np_cache < 0) s_np_cache = cfg_get("now_playing", 1) != 0; return s_np_cache; }
static void np_set(intptr_t a, int on)
{ (void)a; on = !!on; cfg_set("now_playing", on); xbox_now_playing_enable(on); }
/* ── Audio (D5) ────────────────────────────────────────────────────
 * The SOUND section of the Music page. The game's own Options
 * screen has a music and an effects level, kept in the save; what
 * is set here comes on top. VOLUME, MUSIC WHILE MENU OPEN and MUTE
 * IN BACKGROUND live in the settings file and are pushed live into
 * the APU's gain stage (apu_core.c) by their setters; MUTE keeps its
 * options.txt line as the next start's seed, but is a live gain of 0
 * now, not a restart switch. */
__attribute__((weak)) void encore_audio_set_volume(int pct);
__attribute__((weak)) void encore_audio_set_duck(int duck);
__attribute__((weak)) void encore_audio_set_mute_background(int on);
__attribute__((weak)) void encore_audio_set_muted(int on);
static const char *k_vol_choices[] = { "0", "5", "10", "15", "20", "25", "30", "35", "40", "45", "50", "55", "60", "65", "70", "75", "80", "85", "90", "95", "100" };
static int s_vol_cache = -1, s_duck_cache = -1, s_mbg_cache = -1, s_mute_cache = -1;
static int  vol_value(void) { if (s_vol_cache < 0) s_vol_cache = cfg_get("volume", 100); return s_vol_cache < 0 ? 0 : s_vol_cache > 100 ? 100 : s_vol_cache; }
static int  vol_get(intptr_t a) { (void)a; return (vol_value() + 2) / 5; }
static void vol_set(intptr_t a, int i)
{ (void)a; if (i < 0) i = 0; if (i > 20) i = 20; s_vol_cache = i * 5; cfg_set("volume", s_vol_cache);
  if (encore_audio_set_volume) encore_audio_set_volume(i * 5); }
/* MUSIC, EFFECTS, CHARACTER and NPC VOLUME (port/volume_mixer.h):
 * the row's argument is the level (0 to 3, in the header's order).
 * They lower the volumes the game sets, in port/recomp_manual.c,
 * before the sound is made. The two voice rows took VOICE's place;
 * a settings file that only has the old key seeds both until one of
 * them is moved. */
__attribute__((weak)) void recomp_mix_set(int level, int percent);
static int s_mix_cache[4] = { -1, -1, -1, -1 };
static const char *const k_mix_keys[4] = { "vol_music", "vol_effects", "vol_character", "vol_npc" };
static int  mix_value(intptr_t a) { int v = s_mix_cache[a]; if (v < 0) { v = cfg_get(k_mix_keys[a], a >= 2 ? cfg_get("vol_voice", 100) : 100); s_mix_cache[a] = v = v < 0 ? 0 : v > 100 ? 100 : v; } return v; }
static int  mix_get(intptr_t a) { return (mix_value(a) + 2) / 5; }
static void mix_set(intptr_t a, int i)
{ if (i < 0) i = 0; if (i > 20) i = 20; s_mix_cache[a] = i * 5; cfg_set(k_mix_keys[a], i * 5);
  if (recomp_mix_set) recomp_mix_set((int)a, i * 5); }
static const char *k_duck_choices[] = { "FULL", "HALF", "OFF" };
static int  duck_get(intptr_t a) { (void)a; if (s_duck_cache < 0) s_duck_cache = cfg_get("menu_duck", 1); return s_duck_cache < 0 ? 0 : s_duck_cache > 2 ? 2 : s_duck_cache; }
static void duck_set(intptr_t a, int i)
{ (void)a; if (i < 0) i = 0; if (i > 2) i = 2; s_duck_cache = i; cfg_set("menu_duck", i);
  if (encore_audio_set_duck) encore_audio_set_duck(i); }
static int  mbg_get(intptr_t a) { (void)a; if (s_mbg_cache < 0) s_mbg_cache = cfg_get("mute_background", 1) != 0; return s_mbg_cache; }
static void mbg_set(intptr_t a, int on)
{ (void)a; on = !!on; s_mbg_cache = on; cfg_set("mute_background", on);
  if (encore_audio_set_mute_background) encore_audio_set_mute_background(on); }
static int  mute_get(intptr_t a)
{ (void)a; if (s_mute_cache < 0) { const char *e = encore_env_get("RECOMP_MUTE");
    s_mute_cache = e ? atoi(e) != 0 : cfg_get("muted", 0) != 0; } return s_mute_cache; }
static void mute_set(intptr_t a, int on)
{ (void)a; on = !!on; s_mute_cache = on; cfg_set("muted", on);
  encore_env_set("RECOMP_MUTE", on ? "1" : "0"); options_set_int("mute", on);
  if (encore_audio_set_muted) encore_audio_set_muted(on); }
/* Push the stored audio values into the gain stage: called when the
 * menu opens, so a session starts from the file even if no row is
 * touched (the APU's own defaults match, but the file may not). */
static void audio_seed(void)
{
    if (encore_audio_set_volume) encore_audio_set_volume(vol_value());
    if (encore_audio_set_duck) encore_audio_set_duck(duck_get(0));
    if (encore_audio_set_mute_background) encore_audio_set_mute_background(mbg_get(0));
    if (encore_audio_set_muted) encore_audio_set_muted(mute_get(0));
    if (recomp_mix_set) for (int i = 0; i < 4; i++) recomp_mix_set(i, mix_value(i));
}
/* ── Yoyo and NT 3000 voices (D3) ──────────────────────────────────
 * One row in the SOUND section of the Music page. On
 * (the default): NT 3000 speaks with his own bank, pv_yoyob.dat --
 * the boot write and the path-builder wrap live in
 * port/recomp_manual.c, and the value pushed here is the one the
 * boot check acts on. Off: the stock game, both riders on Yoyo's
 * bank. The write happens once, a few seconds into a start, so a
 * change here applies from the next start. */
__attribute__((weak)) void encore_voice_fix_set_enabled(int on);
__attribute__((weak)) int  encore_voice_fix_enabled(void);
static int s_vfix_cache = -1;
static int  vfix_get(intptr_t a)
{ (void)a; if (s_vfix_cache < 0) s_vfix_cache = cfg_get("voice_fix", 1) != 0; return s_vfix_cache; }
static void vfix_set(intptr_t a, int on)
{ (void)a; on = !!on; s_vfix_cache = on; cfg_set("voice_fix", on);
  if (encore_voice_fix_set_enabled) encore_voice_fix_set_enabled(on); }
/* Push the stored value at menu open, like the audio rows: the
 * boot check acts on the file's value even if the row is never
 * touched (its own default matches, but the file may not). */
static void voice_fix_seed(void)
{
    if (encore_voice_fix_set_enabled) encore_voice_fix_set_enabled(vfix_get(0));
}
/* ── Headphones 3D sound (D9) ────────────────────────────────────
 * One row in the SOUND section of the Music page. Off
 * by default. The settings file's hrtf_3d key is the store; the
 * value is pushed live into the APU's HRTF gate (apu_vp.c) by its
 * setter, and RECOMP_APU_HRTF is written too -- that variable is
 * the gate's seed, so the row and the variable agree, and either
 * one alone at a start gives the same answer. */
__attribute__((weak)) void encore_hrtf_set_enabled(int on);
__attribute__((weak)) int  encore_hrtf_enabled(void);
static int s_hrtf_cache = -1;
static int  hrtf_get(intptr_t a)
{ (void)a; if (s_hrtf_cache < 0) { const char *e = encore_env_get("RECOMP_APU_HRTF");
    s_hrtf_cache = e ? atoi(e) != 0 : cfg_get("hrtf_3d", 0) != 0; } return s_hrtf_cache; }
static void hrtf_set(intptr_t a, int on)
{ (void)a; on = !!on; s_hrtf_cache = on; cfg_set("hrtf_3d", on);
  encore_env_set("RECOMP_APU_HRTF", on ? "1" : "0");
  if (encore_hrtf_set_enabled) encore_hrtf_set_enabled(on); }
/* Push the stored value at menu open, like the audio rows. */
static void hrtf_seed(void)
{
    if (encore_hrtf_set_enabled) encore_hrtf_set_enabled(hrtf_get(0));
}
/* ── The Music page's own words ────────────────────────────────────
 * One status row for the song, the pick that waits and the DJ mix; one
 * for the custom folder; and one help row at the foot of the page. The
 * page is long, and a phone shows about three rows of it at a time, so
 * what a row does goes in its tip and the rules stand together here. */
static size_t say(char *buf, size_t n, size_t at, const char *fmt, ...)
{
    va_list ap;
    int k;
    if (at + 1 >= n) return at;
    va_start(ap, fmt);
    k = vsnprintf(buf + at, n - at, fmt, ap);
    va_end(ap);
    if (k < 0) return at;
    return (size_t)k >= n - at ? n - 1 : at + (size_t)k;
}
static const char *music_now(intptr_t a, char *buf, size_t n)
{
    uint32_t now = recomp_music_now_id();
    int pend = recomp_music_track_pending(), custom = recomp_custom_track_state();
    int live = music_get(0), mix = music_stage(), st = track_stage();
    const char *leaf = recomp_custom_track_name();
    const char *name = now == 0xFFFFFFFFu ? NULL : track_name_for_id(now);
    char label[256] = "";
    size_t at = 0;
    (void)a;
    if (custom && leaf) recomp_custom_track_label(leaf, label, sizeof label);
    if (custom == 2 && label[0]) name = label;   /* the game calls it SET 01A */
    at = say(buf, n, at, "NOW: %s", name ? name : now == 0xFFFFFFFFu ? "NOTHING YET" : "THE GAME'S OWN MUSIC");
    if (custom == 1 && label[0]) {
        at = say(buf, n, at, "\nNEXT: %s", label);
    } else if (pend >= 0) {
        name = track_name_for_id((uint32_t)pend);
        at = say(buf, n, at, "\nNEXT: %s", name ? name : "THE GAME'S OWN MUSIC");
    }
    at = say(buf, n, at, "\nDJ MIX: %s", k_music_names[live]);
    /* A pick that left and right moved and no list confirmed: USE AREA MIX
     * (0) as much as any mix (row 2014). */
    if (mix >= 0 && mix < (int)(sizeof k_music_names / sizeof *k_music_names) && mix != live)
        say(buf, n, at, mix ? "\nPICKED: %s. OPEN THE LIST TO PLAY IT"
                            : "\nPICKED: %s. OPEN THE LIST TO SET IT", k_music_names[mix]);
    else if (pend < 0 && custom == 0 && st >= 0 && st < N_TRACKS
             && track_index_for_id(now) >= 0 && k_track_ids[st] != now)
        say(buf, n, at, "\nPICKED: %s. OPEN THE LIST TO PLAY IT", k_track_names[st]);
    return buf;
}
static const char *custom_folder(intptr_t a, char *buf, size_t n)
{
    size_t at = 0;
    (void)a;
    if (s_custom_count > 0)
        at = say(buf, n, at, "%d SONG%s READY", s_custom_count, s_custom_count == 1 ? "" : "S");
    else
#if defined(XBOXRECOMP_ENCORE_MENU)
        at = say(buf, n, at, "NO SONGS YET. ADD CUSTOM TRACKS BRINGS THEM IN.");
#else
        at = say(buf, n, at, "NO SONGS YET. COPY .ADX FILES INTO CUSTOM_TRACKS.");
#endif
    if (s_custom_invalid > 0)
        at = say(buf, n, at, "\n%d LEFT OUT: NOT .ADX", s_custom_invalid);
    if (s_custom_capped)
        say(buf, n, at, "\nONLY THE FIRST %d ARE LISTED", CUSTOM_MAX);
    return buf;
}
/* The folder as a computer over USB shows it on Android (from Android/
 * on), in capitals like every other value. */
static const char *music_help(intptr_t a, char *buf, size_t n)
{
    const char *d = CUSTOM_DIR, *shown = strstr(d, "/Android/");
    size_t at;
    (void)a;
    at = say(buf, n, 0,
        "YOUR PICKS: A TRACK STARTS ONCE YOU'RE BACK IN PLAY, AND LASTS UNTIL THE GAME CHANGES THE MUSIC, LIKE IN A NEW AREA OR MISSION. PICKS AND THE DJ MIX LAST UNTIL YOU QUIT.\n\n"
        "DJ MIX: A TRACK YOU PICK, OR AN AREA'S OWN TRACK, CAN SET IT BACK TO USE AREA MIX.\n\n"
        "AREAS: THEIR TRACKS ARE SAVED. THEY PLAY IN FREE SKATE, NOT IN STORY MISSIONS, AND A TRACK YOU PICK YOURSELF COMES FIRST.\n\n"
        "YOUR SONGS: ONLY .ADX FILES WORK. WITH LOOP POINTS A SONG REPEATS. WITHOUT THEM IT PLAYS ONCE, THEN THE AREA'S MUSIC COMES BACK. THE GAME CALLS THEM ALL SET 01A.\n\n"
        "FOLDER: ");
    say(buf, n, at, "%s", shown ? shown + 1 : d);
    for (char *p = buf + at; *p; p++)
        if (*p >= 'a' && *p <= 'z') *p = (char)(*p - 'a' + 'A');
    return buf;
}
static const DkRow k_music_rows[] = {
    SECTION("PLAY"),
#if defined(XBOXRECOMP_ENCORE_MENU)
    BUTTON("NEXT TRACK", "Play the next song in the PLAY A TRACK list. Press again before it starts to skip further.", track_next_run, NULL),
#endif
    BUTTON("RANDOM TRACK", "Play a track picked at random from the SHUFFLE POOL; the draw can land on the song already playing. While you play, Black (the left shoulder) makes the same draw and never lands on it.", track_random_run, NULL),
    CHOICE("PLAY A TRACK", "The game's songs and DJ sets. Open the list and select one to play it. Left and right only browse.", track_get, track_set, k_track_names),
    CHOICEA("PLAY A CUSTOM TRACK", "Your own songs. Open the list and select one to play it. Left and right only browse.", custom_get, custom_set, s_custom_names, 0, custom_avail),
    CHOICE("SHUFFLE POOL", "What RANDOM TRACK picks from: the game's tracks, your custom tracks, or both. The game's own shuffle in an area only uses its own tracks. This is the music draw, not the ground slide.", shufflepool_get, shufflepool_set, k_shuffle_pool_choices),
    CHOICE("DJ MIX (NEXT STREAM)", "Play one DJ mix in place of each area's own, from the next music the game starts. USE AREA MIX gives the choice back to the game. Open the list and select one to set it. Left and right only browse.", music_get, music_set, k_music_names),
    BUTTON("CANCEL PENDING TRACK", "Take back a pick that hasn't started yet.", track_cancel_run, track_pending),
    INFO("MUSIC STATUS", "What is playing, what is waiting to start, and the DJ mix.", music_now),
    CHECK("SHOW TRACK NAMES", "Show the names of tracks you chose on the Deck HUD's tape. Off, the tape reads SIDE B.", np_get, np_set),
    SECTION("CUSTOM TRACKS"),
#if defined(XBOXRECOMP_ENCORE_MENU)
    BUTTON("ADD CUSTOM TRACKS", "Closes this menu and opens the phone's file picker. Pick .adx files or a zip of them, name each song, then open this menu again to play them.", tracks_import_run, NULL),
    BUTTON("NAME CUSTOM TRACKS", "Closes this menu and lists your songs. Tap one to change its title and artist, or to hear it.", tracks_name_run, custom_avail),
#endif
    CHOICEA("REMOVE CUSTOM TRACK", "Delete one of your songs. It asks first, and backs up the folder before it deletes. A song that is playing or waiting can't be removed.", trkrm_get, trkrm_set, s_custom_names, 0, custom_avail),
    INFO("CUSTOM STATUS", "How many of your songs are ready, and any files that were left out.", custom_folder),
    SECTION("SOUND"),
    CHOICE("VOLUME", "How loud the game is, all of it together.", vol_get, vol_set, k_vol_choices),
    CHOICEA("MUSIC VOLUME", "The game's songs, DJ mixes, jingles and your own songs.", mix_get, mix_set, k_vol_choices, 0, NULL),
    CHOICEA("EFFECTS VOLUME", "Skates, spray, steps, crashes, the menus' sounds and the street's.", mix_get, mix_set, k_vol_choices, 1, NULL),
    CHOICEA("CHARACTER VOLUME", "The skaters' own voices, DJ K, and the speech in the story scenes and talk boxes.", mix_get, mix_set, k_vol_choices, 2, NULL),
    CHOICEA("NPC VOLUME", "Everyone else who shouts: the people in the street, the police and the enemies.", mix_get, mix_set, k_vol_choices, 3, NULL),
    CHOICE("MUSIC WHILE MENU OPEN", "How loud the game is while this menu is open.", duck_get, duck_set, k_duck_choices),
    CHECK("MUTE", "Silence everything.", mute_get, mute_set),
    /* Android only (row 1584), the SAVE BACKUPS shape: nothing on
     * the Switch ever reports another app in front, so there the
     * row would do nothing. */
#if defined(XBOXRECOMP_ENCORE_MENU)
    CHECK("MUTE IN BACKGROUND", "Stop the sound while another app is in front.", mbg_get, mbg_set),
#endif
    CHECK("HEADPHONES 3D SOUND", "For headphones: places the game's 3D voices around you, behind you too. Off, they play in plain stereo. It uses some extra processor time.", hrtf_get, hrtf_set),
    CHECK("FIX YOYO AND NT 3000 VOICES", "NT 3000 borrows Yoyo's voice, and Yoyo goes silent after chapter 7. On, both keep their voices, from the next character that loads. Turning it off waits for the next start.", vfix_get, vfix_set),
    /* The status row leads the section it sums up: under the last
     * district head it read as Benten-cho's own, and the head above
     * SHIBUYA-CHO was otherwise empty (a JUMP stop with nothing on it).
     * Area names in capitals, as every other label is: the GRAFFITI help
     * title cannot letter lower case. */
    SECTION("DISTRICT SOUNDTRACKS"),
    INFO("DISTRICT STATUS", "The areas you gave a first track.", district_status),
    SECTION("SHIBUYA-CHO"),
    CHOICEA("SHIBUYA TERMINAL", "The first music this area plays when you enter it. DEFAULT is the game's own. Open the list and select one to set it.", district_get, district_set, s_district_choices, 0, NULL),
    CHOICEA("CHUO STREET", "The first music this area plays when you enter it. DEFAULT is the game's own. Open the list and select one to set it.", district_get, district_set, s_district_choices, 1, NULL),
    CHOICEA("DOGENZAKA HILL", "The first music this area plays when you enter it. DEFAULT is the game's own. Open the list and select one to set it.", district_get, district_set, s_district_choices, 2, NULL),
    CHOICEA("HIKAGE STREET", "The first music this area plays when you enter it. DEFAULT is the game's own. Open the list and select one to set it.", district_get, district_set, s_district_choices, 3, NULL),
    SECTION("KOGANE-CHO"),
    CHOICEA("ROKKAKU-DAI HEIGHTS", "The first music this area plays when you enter it. DEFAULT is the game's own. Open the list and select one to set it.", district_get, district_set, s_district_choices, 4, NULL),
    CHOICEA("TOKYO UNDERGROUND SEWAGE FACILITY", "The first music this area plays when you enter it. DEFAULT is the game's own. Open the list and select one to set it.", district_get, district_set, s_district_choices, 5, NULL),
    CHOICEA("KIBOGAOKA HILL", "The first music this area plays when you enter it. DEFAULT is the game's own. Open the list and select one to set it.", district_get, district_set, s_district_choices, 6, NULL),
    CHOICEA("BOTTOM POINT OF THE SEWAGE FACILITY", "The first music this area plays when you enter it. DEFAULT is the game's own. Open the list and select one to set it.", district_get, district_set, s_district_choices, 7, NULL),
    CHOICEA("FORTIFIED RESIDENTIAL ZONE", "The first music this area plays when you enter it. DEFAULT is the game's own. Open the list and select one to set it.", district_get, district_set, s_district_choices, 8, NULL),
    SECTION("BENTEN-CHO"),
    CHOICEA("99TH STREET", "The first music this area plays when you enter it. DEFAULT is the game's own. Open the list and select one to set it.", district_get, district_set, s_district_choices, 9, NULL),
    CHOICEA("SKY DINOSAURIAN SQUARE", "The first music this area plays when you enter it. DEFAULT is the game's own. Open the list and select one to set it.", district_get, district_set, s_district_choices, 10, NULL),
    CHOICEA("ROKKAKU EXPO STADIUM", "The first music this area plays when you enter it. DEFAULT is the game's own. Open the list and select one to set it.", district_get, district_set, s_district_choices, 11, NULL),
    CHOICEA("HIGHWAY ZERO", "The first music this area plays when you enter it. DEFAULT is the game's own. Open the list and select one to set it.", district_get, district_set, s_district_choices, 12, NULL),
    CHOICEA("SKYSCRAPER DISTRICT", "The first music this area plays when you enter it. DEFAULT is the game's own. Open the list and select one to set it.", district_get, district_set, s_district_choices, 13, NULL),
    SECTION("HELP"),
    INFO("HOW MUSIC WORKS", "How picks, the DJ mix, areas and your own songs fit together.", music_help),
};

/* REMOVE IMPORTED TAG: the list is the import ledger and nothing
 * else, so a tag made in the game's own editor can never appear in
 * it. The row only shows while its master switch (ALLOW TAG
 * REMOVAL, above it on this page) is on. Picking one asks first
 * (the modal names it); the confirm hands the ledger index to the
 * engine, which runs the removal on its own thread (grfi_remove_tag,
 * recomp_manual.c). If the game's graffiti list is open when it
 * runs, the engine leaves the tag alone and says so in the log. */
static int s_grfi_tag_pick;
static int s_grfi_tag_empty = 1;
static char s_grfi_tag_hash[65];             /* the tag the question on screen names */

static void grfi_tag_seed(void)
{
    int i, n = recomp_grfi_tag_count();
    if (n > GRFI_TAG_CHOICES_MAX) n = GRFI_TAG_CHOICES_MAX;
    for (i = 0; i < n; i++) {
        if (!recomp_grfi_tag_label(i, s_grfi_tag_text[i],
                                   sizeof s_grfi_tag_text[i]))
            snprintf(s_grfi_tag_text[i], sizeof s_grfi_tag_text[i],
                     "TAG %d", i + 1);
        s_grfi_tag_choices[i] = s_grfi_tag_text[i];
    }
    s_grfi_tag_empty = (n == 0);
    if (n == 0) {
        snprintf(s_grfi_tag_text[0], sizeof s_grfi_tag_text[0],
                 "NONE IMPORTED");
        s_grfi_tag_choices[0] = s_grfi_tag_text[0];
        n = 1;
    }
    s_grfi_tag_nchoices = n;
    if (s_grfi_tag_pick >= n) s_grfi_tag_pick = 0;
}

static int grfi_tag_get(intptr_t a) { (void)a; return s_grfi_tag_pick; }

static void grfi_tag_set(intptr_t a, int i)
{
    char body[MODAL_BODY_MAX], name[48];
    (void)a;
    if (s_grfi_tag_empty || i < 0 || i >= s_grfi_tag_nchoices) return;
    s_grfi_tag_pick = i;
    if (!recomp_grfi_tag_label(i, name, sizeof name)) return;
    if (!recomp_grfi_tag_hash(i, s_grfi_tag_hash, sizeof s_grfi_tag_hash)) return;
    snprintf(body, sizeof body,
             "Take %s back out of the game's graffiti list?\n\n"
             "Its save folder is copied into the save-backups "
             "folder first, and the removal only runs when that "
             "copy checks out. Then the save's files and its "
             "folder are deleted by name, and any character slot "
             "using it falls back to its stock tag. The picture "
             "stays in the import folder's done/ folder, so it "
             "can be imported again. This cannot be undone.", name);
    modal_open(ACT_GRFI_REMOVE, (uint32_t)i, "REMOVE IMPORTED TAG",
               body);
}

static int grfi_tag_avail(intptr_t a)
{ (void)a; return switch_get(&k_sw[SW_GRFI_REMOVE]) &&
                   recomp_grfi_tag_count() > 0; }

/* CHANGE GRAFFITI (row 1080): a two-step pick in REMOVE IMPORTED
 * TAG's shape. Step one lists the five sizes, each labelled with
 * what is on it now; picking one rebuilds the list as that
 * size's designs -- the game's own unlocked stock by number,
 * your saved tags and your imported tags by save name -- with
 * BACK TO SIZES at its head, and the list opens on the design
 * now on the size, which is how this menu marks a current pick.
 * Picking a design asks first (the modal names size and design);
 * the confirm hands the size and the design's list index to the
 * engine, which resolves the pick from its own snapshot and
 * lands it at the next safe moment (grfi_change.h,
 * recomp_manual.c). The snapshot is the engine's -- its probe
 * walks the save slots on the engine's thread -- so the seed
 * here only asks for it and reads labels back; if it lands after
 * the menu opened, the size list refills when it arrives. */
static int s_grfi_chg_stage;      /* 0: sizes, 1: one size's designs */
static int s_grfi_chg_size;
static int s_grfi_chg_pick;
static int s_grfi_chg_empty = 1;
static int s_grfi_chg_was_ready;

static void grfi_chg_fill_sizes(void)
{
    int i;
    s_grfi_chg_stage = 0;
    for (i = 0; i < 5; i++) {
        if (!recomp_grfi_change_size_label(i, s_grfi_chg_text[i],
                                           sizeof s_grfi_chg_text[i]))
            snprintf(s_grfi_chg_text[i], sizeof s_grfi_chg_text[i],
                     "SIZE %d", i + 1);
        s_grfi_chg_choices[i] = s_grfi_chg_text[i];
    }
    s_grfi_chg_nchoices = 5;
    s_grfi_chg_pick = 0;
    s_grfi_chg_empty = 0;
}

static void grfi_chg_fill_designs(void)
{
    int i, n = recomp_grfi_change_design_count(s_grfi_chg_size);
    int cur;
    if (n > GRFI_CHG_CHOICES_MAX - 1) n = GRFI_CHG_CHOICES_MAX - 1;
    snprintf(s_grfi_chg_text[0], sizeof s_grfi_chg_text[0],
             "BACK TO SIZES");
    s_grfi_chg_choices[0] = s_grfi_chg_text[0];
    for (i = 0; i < n; i++) {
        if (!recomp_grfi_change_design_label(s_grfi_chg_size, i,
                                             s_grfi_chg_text[i + 1],
                                             sizeof s_grfi_chg_text[i + 1]))
            snprintf(s_grfi_chg_text[i + 1],
                     sizeof s_grfi_chg_text[i + 1], "DESIGN %d", i + 1);
        s_grfi_chg_choices[i + 1] = s_grfi_chg_text[i + 1];
    }
    s_grfi_chg_empty = (n == 0);
    if (n == 0) {
        snprintf(s_grfi_chg_text[1], sizeof s_grfi_chg_text[1],
                 "NOTHING TO PICK");
        s_grfi_chg_choices[1] = s_grfi_chg_text[1];
        n = 1;
    }
    s_grfi_chg_nchoices = n + 1;
    s_grfi_chg_stage = 1;
    cur = recomp_grfi_change_design_current(s_grfi_chg_size);
    s_grfi_chg_pick = cur >= 0 ? cur + 1 : 1;
}

static void grfi_chg_seed(void)
{
    recomp_grfi_change_seed();
    s_grfi_chg_was_ready = recomp_grfi_change_ready();
    grfi_chg_fill_sizes();
}

static int grfi_chg_get(intptr_t a)
{
    int ready = recomp_grfi_change_ready();
    (void)a;
    if (s_grfi_chg_stage == 0 && ready && !s_grfi_chg_was_ready)
        grfi_chg_fill_sizes();   /* the snapshot landed after the open */
    s_grfi_chg_was_ready = ready;
    return s_grfi_chg_pick;
}

static void grfi_chg_set(intptr_t a, int i)
{
    char body[MODAL_BODY_MAX], design[48], size_name[16], current[48];
    (void)a;
    if (i < 0 || i >= s_grfi_chg_nchoices) return;
    s_grfi_chg_pick = i;
    if (s_grfi_chg_stage == 0) {
        s_grfi_chg_size = i;
        grfi_chg_fill_designs();
        return;
    }
    if (i == 0) { grfi_chg_fill_sizes(); return; }   /* BACK TO SIZES */
    if (s_grfi_chg_empty) return;
    if (!recomp_grfi_change_design_label(s_grfi_chg_size, i - 1,
                                         design, sizeof design))
        return;
    if (!recomp_grfi_change_size_name(s_grfi_chg_size,
                                      size_name, sizeof size_name))
        return;
    if (!recomp_grfi_change_size_label(s_grfi_chg_size,
                                       current, sizeof current))
        return;
    snprintf(body, sizeof body,
             "Change the %s design to %s?\n\n"
             "Now on it: %s. The new one goes on the walls as you get "
             "back to play, on the tags of that size you've already "
             "sprayed too, and is kept when the game saves.", size_name, design,
             current);
    modal_open(ACT_GRFI_CHANGE,
               (uint32_t)((s_grfi_chg_size << 16) | (i - 1)),
               "CHANGE GRAFFITI", body);
}

static int grfi_chg_avail(intptr_t a)
{ (void)a; return recomp_grfi_change_ready(); }

/* RANDOM GRAFFITI's POOL (Phase 1): where the shuffle's designs
 * come from, the SHUFFLE POOL row's shape -- a cache over the
 * settings file, written through cfg_set. The engine reads the
 * same key lazily (grfi_random_pool). BOTH is the default. The
 * row is live only while the master switch is on. */
static const char *k_grfi_rand_pool_choices[] = { "UNLOCKED", "OWN", "BOTH" };
static int s_grfi_rand_pool_cache = -1;
static int grfi_rand_pool_get(intptr_t a)
{ (void)a; if (s_grfi_rand_pool_cache < 0) {
    s_grfi_rand_pool_cache = cfg_get("grfi_random_pool", 2);
    if (s_grfi_rand_pool_cache < 0 || s_grfi_rand_pool_cache > 2) s_grfi_rand_pool_cache = 2; }
  return s_grfi_rand_pool_cache; }
static void grfi_rand_pool_set(intptr_t a, int i)
{ (void)a; s_grfi_rand_pool_cache = i; cfg_set("grfi_random_pool", i); }
static int grfi_rand_avail(intptr_t a)
{ (void)a; return switch_get(&k_sw[SW_GRFI_RANDOM]); }

/* The GRAFFITI page, in both menu builds (row 1584): every row on
 * it works over the engine's own machinery -- the change machine,
 * the import ledger and the importer, all shared code in
 * recomp_manual.c -- so the Switch menu has the page too. ADD
 * GRAFFITI alone stays Android-only: it asks the app for the
 * phone's picture picker, and encore_graffiti_import_take is taken
 * only by the Android app, so on the Switch nothing would answer
 * it; tags arrive there by copying them to the folder instead, as
 * HOW GRAFFITI WORKS says. The page leaves room for more rows of
 * its own (a count of imported tags is the obvious next one); the
 * import plumbing is shared with ADD CUSTOM TRACKS, nothing else
 * is. */
static const DkRow k_graffiti_rows[] = {
    SECTION("DESIGN"),
    CHOICEA("CHANGE GRAFFITI", "Pick a size, then its design. It goes on the walls as you get back to play, on your tags of that size you've already sprayed too. Not in races, Test Runs or scenes.", grfi_chg_get, grfi_chg_set, s_grfi_chg_choices, 0, grfi_chg_avail),
    CHECKA("RANDOM GRAFFITI", "Each time you come into an area, a random design you have fills each size, instead of the Garage pick. Every spot of a size shows that area's design, and the area's picks become your picks, kept when the game saves. Experimental.", sw_get, sw_set, SW_GRFI_RANDOM),
    CHOICEA("POOL", "Where RANDOM GRAFFITI's designs come from: the stock designs you have unlocked, your own saved and imported designs, or both.", grfi_rand_pool_get, grfi_rand_pool_set, k_grfi_rand_pool_choices, 0, grfi_rand_avail),
    SECTION("IMPORT"),
#if defined(XBOXRECOMP_ENCORE_MENU)
    BUTTON("ADD GRAFFITI", "Pick pictures on your phone to turn into tags. They join the game's list the next time it starts.", graffiti_import_run, NULL),
#endif
    CHECK("GRAFFITI IMPORT", "On: your pictures and .egt files become tags when the game starts. Off: nothing is brought in, and tags you already have stay.", grfirow_get, grfirow_set),
    SECTION("REMOVE"),
    CHECKA("ALLOW TAG REMOVAL", "Shows your imported tags in REMOVE IMPORTED TAG, below. Off, nothing can be removed.", sw_get, sw_set, SW_GRFI_REMOVE),
    CHOICEA("REMOVE IMPORTED TAG", "Deletes a tag you imported. It asks first and keeps a copy. Characters using it go back to their own. Close the game's graffiti list first.", grfi_tag_get, grfi_tag_set, s_grfi_tag_choices, 0, grfi_tag_avail),
    SECTION("HELP"),
    INFO("HOW GRAFFITI WORKS", "Sizes, limits, Encore Studio tags and removing one.", graffiti_about),
};

/* The GRAFFITI lists' pictures, the phone's arrangement carried to
 * the overlay (dk_menu_choice_preview, nv2a_dk_menu_state.h). The
 * designs come through the phone's own reader over the change
 * machine's keys -- for REMOVE IMPORTED TAG, the ledger's own key
 * (recomp_grfi_tag_key) -- so a picture is the design itself or
 * nothing: while it is being read, and when there is none to read,
 * the answer is WAIT and the front-end reserves the strip and
 * draws nothing in it. Defined in every build the front-end is,
 * as the front-end calls it unconditionally. */
int dk_menu_choice_preview(const DkRow *r, int idx, DkPreview *out)
{
    memset(out, 0, sizeof *out);
    out->state = DK_PREVIEW_WAIT;
    {
        PhoneTagKey k;
        const PhTag *t;
        int state = PH_TAG_NONE, size = -1, design = -1, pic = PH_TAG_BIG;

        if (!r || idx < 0) return 0;
        if (r->choices == s_grfi_chg_choices) {
            if (s_grfi_chg_stage == 0) {
                if (idx >= PH_SIZES) return 0;
                size = idx;
                design = recomp_grfi_change_design_current(size);
                pic = PH_TAG_ROW;
            } else {
                if (idx == 0) {          /* BACK TO SIZES: no picture, the same strip */
                    out->pic = PH_TAG_BIG;
                    ph_tag_room(PH_TAG_BIG, &out->room_w, &out->room_h);
                    return 1;
                }
                size = s_grfi_chg_size;
                design = idx - 1;
                if (design >= recomp_grfi_change_design_count(size)) return 0;
                pic = PH_TAG_BIG;
            }
            out->pic = pic;
            ph_tag_room(pic, &out->room_w, &out->room_h);
            if (design < 0 || !recomp_grfi_change_design_key(size, design, &k))
                return 1;                /* nothing to read for this one */
            t = phone_tags_get(&k, &state);
            if (state == PH_TAG_READY && t && t->pic[pic].px) {
                out->state = DK_PREVIEW_READY;
                out->px = t->pic[pic].px;
                out->w = t->pic[pic].w;
                out->h = t->pic[pic].h;
                out->solid = t->solid;
            }
            return 1;
        }
        if (r->choices == s_grfi_tag_choices) {
            out->pic = PH_TAG_BIG;
            ph_tag_room(PH_TAG_BIG, &out->room_w, &out->room_h);
            if (s_grfi_tag_empty || idx >= s_grfi_tag_nchoices) return 1;
            if (!recomp_grfi_tag_key(idx, &k)) return 1;
            t = phone_tags_get(&k, &state);
            if (state == PH_TAG_READY && t && t->pic[PH_TAG_BIG].px) {
                out->state = DK_PREVIEW_READY;
                out->px = t->pic[PH_TAG_BIG].px;
                out->w = t->pic[PH_TAG_BIG].w;
                out->h = t->pic[PH_TAG_BIG].h;
                out->solid = t->solid;
            }
            return 1;
        }
        return 0;
    }
}

/* CHANGE GRAFFITI's closed chip named whichever list entry its
 * pick index happened to sit on -- a size's label at one step, a
 * design's name at the other -- never a state of the row. The row
 * is a two-step pick, so its chip says so. */
int dk_menu_row_closed_value(const DkRow *r, char *buf, size_t n)
{
    if (r && r->choices == s_grfi_chg_choices) {
        snprintf(buf, n, "PICK");
        return 1;
    }
    (void)r;
    (void)buf;
    (void)n;
    return 0;
}

/* Developer */
static double menu_now(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}

static const char *status_value(intptr_t a, char *buf, size_t n)
{
    /* A rolling window, not the GL menu's rates-between-looks: this
     * front-end calls value() on every frame the page is drawn, so a
     * between-looks baseline reset on every call and the rates never
     * showed. Keep the last couple of seconds of samples instead and
     * report against the oldest one at least a second back -- the
     * per-frame calls are exactly what a rolling window wants. */
    enum { SN = 24 };
    static double s_t[SN]; static unsigned s_f[SN], s_d[SN];
    static int s_head, s_count; static double s_last_add;
    double now = menu_now();
    unsigned frames = dk_ui_frames(), draws = dk_ui_draws();
    int i, old = -1;
    (void)a;
    if (!s_count || now - s_last_add >= 0.05) {
        s_t[s_head] = now; s_f[s_head] = frames; s_d[s_head] = draws;
        s_head = (s_head + 1) % SN;
        if (s_count < SN) s_count++;
        s_last_add = now;
    }
    for (i = s_count - 1; i >= 0; i--) {   /* oldest first; ages shrink as i falls */
        int idx = (s_head - 1 - i + SN * 2) % SN;
        double age = now - s_t[idx];
        if (age > 2.5) continue;      /* stale: from before a menu close */
        if (age >= 1.0) old = idx;    /* the oldest sample inside the window */
        break;
    }
    if (old < 0) {
        snprintf(buf, n, "Counting from now.\n\nThe rates appear here after a second of counting.");
        return buf;
    }
    {
        double dt = now - s_t[old];
        snprintf(buf, n, "%.0f FRAMES A SECOND\n%u DRAWS A SECOND\n\nOVER THE LAST %.1f SECONDS.",
                 (frames - s_f[old]) / dt, (unsigned)((draws - s_d[old]) / dt), dt);
    }
    return buf;
}
static int  redirect_get(intptr_t a) { (void)a; return recomp_mission_redirect_state(); }
static void redirect_set(intptr_t a, int on)
{ (void)a; (void)on; modal_open(ACT_REDIRECT, 0, "99TH STREET (TEST)",
    recomp_mission_redirect_state()
        ? "Start in Shibuya Terminal again instead of 99th Street, the title's hidden test stage?\n\nThe toggle is read when a stage loads."
        : "Start in 99th Street, the title's hidden test stage, instead of Shibuya Terminal?\n\nThe toggle is read when a stage loads."); }
static int  dksw_get(intptr_t a) { return switch_get(&k_dk_sw[a]); }
static void dksw_set(intptr_t a, int on) { (void)on; switch_flip(&k_dk_sw[a]); }
/* The renderer takes any threshold, so a hand-set value outside
 * the list is shown as itself in a fifth entry that exists only
 * while it is live (20 showed as "16 MS"). */
static char s_gpu_custom[24] = "CUSTOM";
static const char *k_gpu_choices[] = { "OFF", "8 MS", "16 MS", "33 MS", s_gpu_custom };
static const int k_gpu_values[] = { 0, 8, 16, 33 };
/* The renderer's live threshold once it has latched one (from the
 * environment at its first report, or from this row); the
 * environment until then. The row shows the state the engine is
 * actually in, not the file's. */
static int gpu_value(void)
{
    int live = dk_ui_gpu_slow_ms();
    const char *e;
    if (live >= 0) return live;
    e = encore_env_get("RECOMP_DK_GPU_SLOW_MS");
    return e ? atoi(e) : 16;
}
static int gpu_custom(void)
{
    int v = gpu_value(), i;
    for (i = 0; i < 4; i++)
        if (k_gpu_values[i] == v) return 0;
    return 1;
}
static int  gpu_get(intptr_t a)
{
    int v = gpu_value(), i;
    (void)a;
    for (i = 0; i < 4; i++)
        if (k_gpu_values[i] == v) return i;
    snprintf(s_gpu_custom, sizeof s_gpu_custom, "CUSTOM (%d MS)", v);
    return 4;
}
static void gpu_set(intptr_t a, int i)
{ char b[16]; int v = i == 4 ? gpu_value() : k_gpu_values[i];   /* the custom entry keeps its value */
  (void)a; snprintf(b, sizeof b, "%d", v);
  dk_ui_request_gpu_slow_ms(v);
  encore_env_set("RECOMP_DK_GPU_SLOW_MS", b); options_set("RECOMP_DK_GPU_SLOW_MS", b); }
/* The [hitch] log's threshold (RECOMP_DK_HITCH_MS): which frames
 * earn a line. Wired exactly as the GPU row above: the getter reads
 * the renderer's live variable once it has latched, the setter
 * writes the live variable through the request door as well as the
 * environment and options.txt, so a flip lands at the next present.
 * The renderer takes any value of 17 or more (below that it falls
 * back to 50), so a hand-set value outside the list is shown as
 * itself in a trailing entry that exists only while it is live. */
static char s_hitch_custom[24] = "CUSTOM";
static const char *k_hitch_choices[] = { "17 MS", "22 MS", "25 MS", "33 MS", "50 MS", s_hitch_custom };
static const int k_hitch_values[] = { 17, 22, 25, 33, 50 };
static int hitch_value(void)
{
    int live = dk_ui_hitch_ms();
    const char *e;
    if (live > 0) return live;
    e = encore_env_get("RECOMP_DK_HITCH_MS");
    return e && atoi(e) >= 17 ? atoi(e) : 50;
}
static int hitch_custom(void)
{
    int v = hitch_value(), i;
    for (i = 0; i < 5; i++)
        if (k_hitch_values[i] == v) return 0;
    return 1;
}
static int hitch_get(intptr_t a)
{
    int v = hitch_value(), i;
    (void)a;
    for (i = 0; i < 5; i++)
        if (k_hitch_values[i] == v) return i;
    snprintf(s_hitch_custom, sizeof s_hitch_custom, "CUSTOM (%d MS)", v);
    return 5;
}
static void hitch_set(intptr_t a, int i)
{ char b[16]; int v = i == 5 ? hitch_value() : k_hitch_values[i];   /* the custom entry keeps its value */
  (void)a; snprintf(b, sizeof b, "%d", v);
  dk_ui_request_hitch_ms(v);
  encore_env_set("RECOMP_DK_HITCH_MS", b); options_set("RECOMP_DK_HITCH_MS", b); }
/* How often a settled texture's contents are re-checked against the
 * game's memory (RECOMP_DK_TEX_EVERY, default every 4 frames). The
 * variable the check consults is the renderer's own, so the row is
 * live through the request door, like the two rows above. The
 * renderer takes any number from 1 up; a hand-set value outside
 * the list shows as itself. */
static char s_texevery_custom[24] = "CUSTOM";
static const char *k_texevery_choices[] = { "EVERY FRAME", "2 FRAMES", "4 FRAMES", "8 FRAMES", s_texevery_custom };
static const int k_texevery_values[] = { 1, 2, 4, 8 };
static int texevery_value(void)
{
    int live = dk_ui_tex_every();
    const char *e;
    if (live >= 1) return live;
    e = encore_env_get("RECOMP_DK_TEX_EVERY");
    return e && atoi(e) >= 1 ? atoi(e) : 4;
}
static int texevery_custom(void)
{
    int v = texevery_value(), i;
    for (i = 0; i < 4; i++)
        if (k_texevery_values[i] == v) return 0;
    return 1;
}
static int texevery_get(intptr_t a)
{
    int v = texevery_value(), i;
    (void)a;
    for (i = 0; i < 4; i++)
        if (k_texevery_values[i] == v) return i;
    snprintf(s_texevery_custom, sizeof s_texevery_custom, "CUSTOM (%d)", v);
    return 4;
}
static void texevery_set(intptr_t a, int i)
{ char b[16]; int v = i == 4 ? texevery_value() : k_texevery_values[i];   /* the custom entry keeps its value */
  (void)a; snprintf(b, sizeof b, "%d", v);
  dk_ui_request_tex_every(v);
  encore_env_set("RECOMP_DK_TEX_EVERY", b); options_set("RECOMP_DK_TEX_EVERY", b); }
/* The texture memory heap's size (RECOMP_DK_TEX_MB, default 256):
 * how much GPU memory textures may hold before the oldest are
 * evicted. The heap is built once at start, so this row is
 * (RESTART): it writes the environment and options.txt only. The
 * renderer accepts 16 to 1024 and falls back to 256 outside it; a
 * hand-set value inside the range but outside the list shows as
 * itself, like the rows above. */
static char s_texmb_custom[24] = "CUSTOM";
static const char *k_texmb_choices[] = { "128 MB", "256 MB", "512 MB", s_texmb_custom };
static const int k_texmb_values[] = { 128, 256, 512 };
static int texmb_value(void)
{
    const char *e = encore_env_get("RECOMP_DK_TEX_MB");
    int v = e ? atoi(e) : 256;
    return v >= 16 && v <= 1024 ? v : 256;
}
static int texmb_custom(void)
{
    int v = texmb_value(), i;
    for (i = 0; i < 3; i++)
        if (k_texmb_values[i] == v) return 0;
    return 1;
}
static int texmb_get(intptr_t a)
{
    int v = texmb_value(), i;
    (void)a;
    for (i = 0; i < 3; i++)
        if (k_texmb_values[i] == v) return i;
    snprintf(s_texmb_custom, sizeof s_texmb_custom, "CUSTOM (%d MB)", v);
    return 3;
}
static void texmb_set(intptr_t a, int i)
{ char b[16]; int v = i == 3 ? texmb_value() : k_texmb_values[i];   /* the custom entry keeps its value */
  (void)a; snprintf(b, sizeof b, "%d", v);
  encore_env_set("RECOMP_DK_TEX_MB", b); options_set("RECOMP_DK_TEX_MB", b); }
/* Depth clamping: per pixel in the rasterizer (the shipped
 * behaviour), or per vertex in the vertex shaders with
 * RECOMP_DK_ZCLAMP=vertex, as the renderer once did. A word, not a
 * number, so the switch helpers do not fit. The choice is latched
 * the first time a shader key is built, so the row is (RESTART). */
static int zclamp_get(intptr_t a)
{
    const char *e = encore_env_get("RECOMP_DK_ZCLAMP");
    (void)a;
    return e && !strcmp(e, "vertex");
}
static void zclamp_set(intptr_t a, int on)
{
    (void)a;
    if (on) { encore_env_set("RECOMP_DK_ZCLAMP", "vertex"); options_set("RECOMP_DK_ZCLAMP", "vertex"); }
    else { encore_env_set("RECOMP_DK_ZCLAMP", NULL); options_set("RECOMP_DK_ZCLAMP", NULL); }
    fprintf(stderr, "[MENU] RECOMP_DK_ZCLAMP = %s, from the next start (RECOMP_DK_ZCLAMP in options.txt)\n",
            on ? "vertex" : "off");
}
/* The live checks: the renderer's own state, consulted every frame
 * or every draw, so the flip lands at the next present through
 * dk_ui_request_*; each setter also keeps the environment and
 * options.txt in step, so the choice survives a restart. The
 * getters read the live state through the renderer, never the
 * file, so a row shows what the engine is actually doing. */
static int nodraw_get(intptr_t a) { (void)a; return dk_ui_nodraw(); }
static void nodraw_set(intptr_t a, int on)
{
    (void)a;
    dk_ui_request_nodraw(on);
    if (on) { encore_env_set("RECOMP_DK_NODRAW", "1"); options_set("RECOMP_DK_NODRAW", "1"); }
    else { encore_env_set("RECOMP_DK_NODRAW", NULL); options_set("RECOMP_DK_NODRAW", NULL); }
}
static int trace_get(intptr_t a) { (void)a; return dk_ui_trace(); }
static void trace_set(intptr_t a, int on)
{
    (void)a;
    dk_ui_request_trace(on);
    if (on) { encore_env_set("RECOMP_DK_TRACE", "1"); options_set("RECOMP_DK_TRACE", "1"); }
    else { encore_env_set("RECOMP_DK_TRACE", NULL); options_set("RECOMP_DK_TRACE", NULL); }
}
static int atprove_get(intptr_t a) { (void)a; return dk_ui_at_prove(); }
static void atprove_set(intptr_t a, int on)
{ (void)a; dk_ui_request_at_prove(on);
  encore_env_set("RECOMP_DK_AT_PROVE", on ? "1" : "0"); options_set("RECOMP_DK_AT_PROVE", on ? "1" : "0"); }
static int ez_get(intptr_t a) { (void)a; return dk_ui_ez_test(); }
static void ez_set(intptr_t a, int on)
{ (void)a; dk_ui_request_ez_test(on);
  encore_env_set("RECOMP_DK_EZ_TEST", on ? "1" : "0"); options_set("RECOMP_DK_EZ_TEST", on ? "1" : "0"); }
static void rebuild_run(intptr_t a)
{ (void)a; modal_open(ACT_REBUILD_PACK, 0, "REBUILD SHADER PACK",
    "Delete the compiled shader pack?\n\nThe next start recompiles every shader from the game first (the amber bar), which takes a while. This start is not affected."); }
static const DkRow k_dev_rows[] = {
    INFO("STATUS", "What the renderer has been doing: frames and draws a second, counted over the last second or so.", status_value),
    SECTION("LIVE SESSION"),
    CHECKA_NS("DEBUG SERVER (RESTART)", "A TCP server on port 6543, for the development machine: the run's log as it is written, files under the app folder, controller presses injected into the game, and the port's own server commands (help lists them once connected). There is no password: anyone on the local network who can reach the port can use it, so leave it off unless you are testing. From the next start; kept in options.txt.", sw_get, sw_set, SW_DKSERVER),
    CHECK("START IN 99TH STREET", "At the title, load the hidden 99th Street test stage instead of Shibuya Terminal. Read when a stage loads; a confirmation is asked each time it is changed.", redirect_get, redirect_set),
    SECTION("MEASUREMENT"),
    CHECK("DRAW NOTHING", "Count every draw and draw none of them: clears and presents keep running, so the screen shows the cleared frame while everything but the GPU drawing work keeps costing what it costs. Applies at once; kept in options.txt.", nodraw_get, nodraw_set),
    CHECK("RENDERER TRACE", "The renderer's trace in the log: surfaces and texture work as they happen, and a summary every 600 frames. Applies at once; kept in options.txt.", trace_get, trace_set),
    CHECK("ALPHA-TEST PROOF", "Skip the alpha test, and the extra shader pass behind it, on draws whose test is proved unable to fail: most of the cut-out textures. On is the normal way. Applies at once; kept in options.txt.", atprove_get, atprove_set),
    CHECK("NO ALPHA TEST (MEASUREMENT)", "Skip the alpha test on every draw, not just the proved ones: a measurement, not a fix. Cut-out edges are drawn solid while it is on. Applies at once; kept in options.txt.", ez_get, ez_set),
    CHOICE("TEXTURE CHECK EVERY", "How often a settled texture is checked against the game's memory. Every frame is the safest and the dearest; every 4 frames is the normal way. Applies at once; kept in options.txt.", texevery_get, texevery_set, k_texevery_choices),
    CHOICE("HITCH LOG THRESHOLD", "How slow a frame must be before the log names it a hitch and records what every thread was doing. 17 ms catches frames under about 60 fps; 50 ms is the normal way. Applies at once; kept in options.txt.", hitch_get, hitch_set, k_hitch_choices),
    CHOICE("GPU SLOW-FRAME LOG", "Log a line naming the targets of any frame whose GPU time passes the chosen threshold. Applies at once; kept in options.txt.", gpu_get, gpu_set, k_gpu_choices),
    SECTION_NS("DIAGNOSTICS (RESTART)"),
    CHECKA("RUN LOG", "Keep the run's log file. From the next start; kept in options.txt.", sw_get, sw_set, SW_LOG),
    CHECKA("LOG DIRECT", "Write the log straight to the file instead of buffering it. From the next start; kept in options.txt.", sw_get, sw_set, SW_LOGDIR),
    CHECKA("SAMPLER", "Sample where the engine's threads spend their time (a CPU sampler: each thread's program counter is read every 2 ms, and the busiest addresses land in the log every 10 seconds). From the next start; kept in options.txt.", sw_get, sw_set, SW_SAMPLE),
    CHECKA("PUSHBUFFER CALL SNAPSHOT", "Snapshot pushbuffer calls in the profile. From the next start; kept in options.txt.", sw_get, sw_set, SW_CALLSNAP),
    CHECKA("SPIN LOG", "Log the guest's make-space spin poll, once a second. It does nothing unless FAST GPU (ENGINE section) is also on. From the next start; kept in options.txt.", sw_get, sw_set, SW_SPIN),
    CHECKA("GPU FENCE BLOCK DUMP", "Dump the GPU fence block (its address and 24 words, raw) to the log once a second, so a run's semaphore state can be eyeballed. In this build that is all the switch does: the semaphore-release logging its options.txt key is named for lives in the other pushbuffer executor, which this build does not use. From the next start; kept in options.txt.", sw_get, sw_set, SW_SEMLOG),
    CHECKA("FENCE WAIT LOG", "Log each time the game waits on a GPU fence: the value it waited for, how far the renderer had got, and how long the wait ran. From the next start; kept in options.txt.", sw_get, sw_set, SW_FENCELOG),
    SECTION_NS("ENGINE (RESTART)"),
    CHECKA("FAST GPU", "Acknowledge the GPU's work without waiting for the full flush. From the next start; kept in options.txt.", sw_get, sw_set, SW_FASTGPU),
    SECTION_NS("RENDERER (RESTART)"),
    CHECKA("RENDERER ON ITS OWN THREAD", "The renderer records GPU calls on its own core while the game thread walks the pushbuffer. From the next start; kept in options.txt.", dksw_get, dksw_set, DK_THREAD),
    CHECKA("DATA RING CPU-CACHED", "The ring that carries vertices and textures to the GPU sits in CPU-cached memory. From the next start; kept in options.txt.", dksw_get, dksw_set, DK_CACHED),
    CHECKA("COMPRESS RENDER TARGETS", "Render targets and depth buffers use the GPU's compression. From the next start; kept in options.txt.", dksw_get, dksw_set, DK_COMPRESS),
    CHECKA("HEARTBEAT SQUARE", "A small square that moves every frame in the corner: if the picture hangs, it stops. From the next start; kept in options.txt.", dksw_get, dksw_set, DK_HEARTBEAT),
    CHECKA("SHADER COMPILE AT START", "Compile the shader pack from the game when it is missing or stale. Off: the pack is only ever read, never built. From the next start; kept in options.txt.", dksw_get, dksw_set, DK_COMPILE),
    CHECKA("MIP LEVELS", "Build the smaller copies of each texture that distant surfaces sample. Off sends every texture across at full size. From the next start; kept in options.txt.", dksw_get, dksw_set, DK_MIPS),
    CHECKA("WHITE TEXTURE BORDER", "Frame a texture the game gives no border colour with a plain white pixel ring of its own, which stops dark seams at the edge of signs and stickers. From the next start; kept in options.txt.", dksw_get, dksw_set, DK_BORDER),
    CHECKA("FOG", "The engine's fog: surfaces fade towards the fog colour with distance. From the next start; kept in options.txt.", dksw_get, dksw_set, DK_FOG),
    CHECKA("FACE CULLING", "Skip drawing the faces that point away from the camera. From the next start; kept in options.txt.", dksw_get, dksw_set, DK_CULL),
    CHECKA("POLYGON OFFSET", "Nudge decals and stickers a step towards the camera so they do not z-fight with the surface under them. From the next start; kept in options.txt.", dksw_get, dksw_set, DK_POFF),
    CHECKA("FIXED-FUNCTION LIGHTING", "The Xbox's built-in lights: the game's lights and materials shaded the way the hardware did it. From the next start; kept in options.txt.", dksw_get, dksw_set, DK_LIGHTING),
    CHECKA("TEXGEN AND MATRICES", "Texture coordinates the GPU generates itself (reflections, spheres) and the texture matrices that move them. From the next start; kept in options.txt.", dksw_get, dksw_set, DK_TEXGEN),
    CHECKA("PIXEL-CENTRE ALIGN", "Shift drawn positions onto the image's pixel centres at an internal resolution, which keeps thin lines and text crisp. Off is how it drew before. From the next start; kept in options.txt.", dksw_get, dksw_set, DK_PIXALIGN),
    CHECK("VERTEX DEPTH CLAMP", "Clamp depth per vertex in the vertex shaders instead of per pixel in the rasterizer, as the renderer did before the fix. Known to bring back the see-through characters it was fixed for; comparing only. From the next start; kept in options.txt.", zclamp_get, zclamp_set),
    CHECKA("STORED ALPHA", "Let drawing write the render target's alpha channel again, as it did before the fix. The boost dash's heat haze reads that alpha back, so off is the correct setting for playing; on is only for comparing the two. From the next start; kept in options.txt.", dksw_get, dksw_set, DK_SURFALPHA),
    CHOICE("TEXTURE MEMORY", "How much GPU memory textures may hold before the oldest are evicted to make room. From the next start; kept in options.txt.", texmb_get, texmb_set, k_texmb_choices),
    BUTTON("REBUILD SHADER PACK", "Delete dk_shaders.pak and dk_keys.bin so the next start recompiles every shader from the game. A confirmation is asked first.", rebuild_run, NULL),
    SECTION_NS("EXECUTOR (RESTART)"),
    CHECKA("PB WALK FIX", "Walk a pushbuffer end marker's recorded size instead of believing the marker. Turning it off brings back the torn tail a run can end on, so only for comparing. From the next start; kept in options.txt.", sw_get, sw_set, SW_WALKFIX),
    CHECKA("PB TAIL SCAN", "Scan a pushbuffer's tail for the words its end marker missed, so nothing at the end of a buffer is lost. From the next start; kept in options.txt.", sw_get, sw_set, SW_TAILSCAN),
    CHECKA("PB BULK INDEX RUNS", "Copy long runs of index writes in one go instead of word by word. From the next start; kept in options.txt.", sw_get, sw_set, SW_BULK),
    CHECKA("PB SKIP CALLS", "Skip guest call values while scanning a pushbuffer instead of treating them as commands. From the next start; kept in options.txt.", sw_get, sw_set, SW_NOCALL),
    CHECKA("PB SURVEY", "Log pushbuffer shapes whole instead of walking them command by command: a survey tool for counting, not a playing mode. From the next start; kept in options.txt.", sw_get, sw_set, SW_PBSCAN),
    CHECKA("EAGER PB COPY", "While the walk runs, copy any ring words the game has just handed over and move the read pointer on as soon as they are copied, instead of once per lap. It does nothing unless FAST GPU (ENGINE section) is also on. Off is the normal way. From the next start; kept in options.txt.", sw_get, sw_set, SW_EAGER),
    CHECKA("ACK THREAD PRIORITY", "Run the acknowledgement thread at top priority, so fence waits are answered as soon as the GPU state moves. From the next start; kept in options.txt.", sw_get, sw_set, SW_ACKPRIO),
    CHECKA("FENCE MIRROR", "Mirror the GPU semaphore values into guest memory from the acknowledgement thread. Off in this build: the executor writes the real values itself. On answers every fence before the work behind it is read, which lets the game rewrite buffers that are still being drawn, so only for comparing. From the next start; kept in options.txt.", sw_get, sw_set, SW_FENCEMIRROR),
};

/* Page order (build I): Display first -- it is
 * the page a player opening the menu usually wants -- the settings
 * and the extras next, then Cheats and Developer, and the info page
 * last. The info page was "FILE" until build I: its
 * rows are the build / renderer / about read-outs plus reset and
 * close, which is an info page, not file management. The enum
 * order IS the tab order and the opening page (s_page starts at
 * 0); everything else names pages through the enum. */
#if defined(XBOXRECOMP_ENCORE_MENU)
/* Android: TOUCH, the on-screen controls, follows the controller's page. */
enum { PG_DISPLAY, PG_GRAPHICS, PG_CONTROLLER, PG_TOUCH, PG_MUSIC, PG_GRAFFITI, PG_ACHIEVE, PG_CHEATS, PG_DEV, PG_INFO, PG_COUNT };
#else
enum { PG_DISPLAY, PG_GRAPHICS, PG_CONTROLLER, PG_MUSIC, PG_GRAFFITI, PG_ACHIEVE, PG_CHEATS, PG_DEV, PG_INFO, PG_COUNT };
#endif
#if defined(XBOXRECOMP_ENCORE_MENU)
#define DK_PAGES_CONST            /* filtered once for Android, below */
#else
#define DK_PAGES_CONST const
#endif
/* The Mixtape's page. With the runtime on, the inlay card itself takes
 * the page over (the renderer draws it full-frame); B, the card's X and
 * the phone's Back step back to these rows, and the first one goes in
 * again. It is dimmed until the switch has been on since the start. */
static int s_ach_ready, s_ach_open;
static int  ach_ready(intptr_t a) { (void)a; return __atomic_load_n(&s_ach_ready, __ATOMIC_ACQUIRE); }
static void ach_open_run(intptr_t a) { (void)a; __atomic_store_n(&s_ach_open, 1, __ATOMIC_RELEASE); }
void dk_menu_ach_set_ready(int on) { __atomic_store_n(&s_ach_ready, on != 0, __ATOMIC_RELEASE); }
int  dk_menu_ach_open_take(void) { return __atomic_exchange_n(&s_ach_open, 0, __ATOMIC_ACQ_REL); }
static const DkRow k_ach_rows[] = {
    BUTTON("OPEN THE MIXTAPE",
        "The forty tracks, side by side: what is recorded, and how far along the rest are. Dimmed until ACHIEVEMENTS below has been on since the game started.",
        ach_open_run, ach_ready),
    CHECKA_NS("ACHIEVEMENTS (RESTART)",
        "The Mixtape: forty tracks for the streets, the moves, the paint and the encore, kept in achievements.txt beside your saves. What your save already proves is credited the first time it is read. From the next start; kept in options.txt.",
        sw_get, sw_set, SW_ACHIEVEMENTS),
};

static DK_PAGES_CONST DkPage k_pages[PG_COUNT] = {
    [PG_DISPLAY]    = { "DISPLAY",    k_display_rows,    (int)(sizeof k_display_rows / sizeof k_display_rows[0]) },
    [PG_GRAPHICS]   = { "GRAPHICS",   k_graphics_rows,   (int)(sizeof k_graphics_rows / sizeof k_graphics_rows[0]) },
    [PG_CONTROLLER] = { "CONTROLLER", k_controller_rows, (int)(sizeof k_controller_rows / sizeof k_controller_rows[0]) },
#if defined(XBOXRECOMP_ENCORE_MENU)
    [PG_TOUCH]      = { "TOUCH",      k_touch_rows,      (int)(sizeof k_touch_rows / sizeof k_touch_rows[0]) },
#endif
    [PG_CHEATS]     = { "CHEATS",     k_cheat_rows,      (int)(sizeof k_cheat_rows / sizeof k_cheat_rows[0]) },
    [PG_MUSIC]      = { "MUSIC",      k_music_rows,      (int)(sizeof k_music_rows / sizeof k_music_rows[0]) },
    [PG_GRAFFITI]   = { "GRAFFITI",   k_graffiti_rows,   (int)(sizeof k_graffiti_rows / sizeof k_graffiti_rows[0]) },
    [PG_ACHIEVE]    = { "ACHIEVEMENTS", k_ach_rows,     (int)(sizeof k_ach_rows / sizeof k_ach_rows[0]) },
    [PG_DEV]        = { "DEVELOPER",  k_dev_rows,        (int)(sizeof k_dev_rows / sizeof k_dev_rows[0]) },
    [PG_INFO]       = { "INFO",       k_file_rows,       (int)(sizeof k_file_rows / sizeof k_file_rows[0]) },
};

/* ── State ───────────────────────────────────────────────────────────
 * Written on the input thread, read on the renderer thread. Plain
 * ints: a frame can at worst draw last frame's highlight. The modal
 * text is published before its action flag (release/acquire), and
 * the teleport coordinates travel as atomic float bits. */
static volatile int s_open;
static int s_page, s_prev_page;
static int s_row[PG_COUNT];         /* each page's remembered focus row */
static volatile int s_warned;       /* the cheat warning, this game session */
static volatile uint32_t s_buttons; /* the pad latch, from the input thread */

#if defined(XBOXRECOMP_ENCORE_MENU)
/* Android (src/nv2a_dk/gl) draws with GL ES, not Deko3D: rows for the
 * Switch renderer's own controls are left out, so every row shown
 * does something there. Everything else is kept; the full list, row
 * by row with the reason for each, is the 0.2.5 options audit. Whole sections go by their header; single
 * rows by their label. A section left with no rows goes too. */
static const char *const k_android_skip_rows[] = {
    /* The Switch renderer's dynamic scale: GL's scale is fixed at start. */
    "AUTO SCALE GPU BUDGET (RESTART)",
    /* True wide's own machinery (the Switch renderer's squeeze): the GL
     * renderer's widescreen keeps its own fixed culling and holds no
     * screens at 4:3, so these two would do nothing. */
    "HOLD 4:3 SCREENS (RESTART)", "WIDE CULLING (RESTART)",
    /* The debug server is not built into the Android app. */
    "DEBUG SERVER (RESTART)",
    /* The sampling profiler lives in the Switch launcher; nothing in
     * the GL build reads JSRF_SAMPLE. */
    "SAMPLER",
    /* The Deko3D renderer's own picture fixes: on GL the see-through
     * doors only hold the value (encore_menu_gl.cpp says so), and
     * nothing in the GL renderer reads the precise-depth or DXT keys. */
    "SEE-THROUGH FIX", "PRECISE DEPTH (RESTART)", "SMOOTH CUT-OUT EDGES (RESTART)",
    /* The Switch renderer's own switches (Deko3D): nothing in the GL
     * renderer reads them. */
    "RENDERER ON ITS OWN THREAD", "DATA RING CPU-CACHED", "COMPRESS RENDER TARGETS",
    "HEARTBEAT SQUARE", "SHADER COMPILE AT START", "MIP LEVELS", "WHITE TEXTURE BORDER",
    "FOG", "FACE CULLING", "POLYGON OFFSET", "FIXED-FUNCTION LIGHTING", "TEXGEN AND MATRICES",
    "PIXEL-CENTRE ALIGN", "VERTEX DEPTH CLAMP", "STORED ALPHA", "TEXTURE MEMORY",
    "REBUILD SHADER PACK",
};
static const char *const k_android_skip_sections[] = {
    /* Measurements inside the Switch renderer. */
    "MEASUREMENT",
};
static int android_in(const char *const *list, int n, const char *label)
{
    for (int i = 0; label && i < n; i++)
        if (!strcmp(list[i], label)) return 1;
    return 0;
}
static void pages_for_android(void)
{
    static int done;
    if (done) return;
    done = 1;
    for (int p = 0; p < PG_COUNT; p++) {
        const DkRow *src = k_pages[p].rows;
        int n = k_pages[p].nrows, k = 0, skip = 0;
        DkRow *dst = (DkRow *)calloc((size_t)n, sizeof *dst);
        if (!dst) continue;
        for (int i = 0; i < n; i++) {
            if (src[i].kind == R_SECTION) {
                skip = android_in(k_android_skip_sections,
                    (int)(sizeof k_android_skip_sections / sizeof *k_android_skip_sections), src[i].label);
                if (skip) continue;
                /* drop a header whose rows all went */
                if (k > 0 && dst[k - 1].kind == R_SECTION) k--;
                dst[k++] = src[i];
                continue;
            }
            if (skip) continue;
            if (android_in(k_android_skip_rows,
                    (int)(sizeof k_android_skip_rows / sizeof *k_android_skip_rows), src[i].label)) continue;
            dst[k++] = src[i];
        }
        if (k > 0 && dst[k - 1].kind == R_SECTION) k--;
        if (k == 0) { free(dst); continue; }
        k_pages[p].rows = dst;
        k_pages[p].nrows = k;
    }
}
#endif
static const DkRow *page_rows(void) { return k_pages[s_page].rows; }
static int page_nrows(void) { return k_pages[s_page].nrows; }

static int row_focusable(const DkRow *r)
{
    if (r->kind == R_SECTION) return 0;
    if (r->enabled && !r->enabled(r->arg)) return 0;
    return 1;
}

static void snap_focus(void)
{
    const DkRow *rows = page_rows();
    int n = page_nrows(), i;
    if (row_focusable(&rows[s_row[s_page]])) return;
    for (i = 0; i < n; i++)
        if (row_focusable(&rows[i])) { s_row[s_page] = i; return; }
}

static void cheat_gate(void)
{
    if (!cfg_get("cheat_warnings", 1)) return;
    if (__atomic_load_n(&s_warned, __ATOMIC_ACQUIRE)) return;
    modal_open(ACT_CHEAT_WARNING, 0, "BEFORE YOU CHEAT",
        "Cheats change the game's live state. Most are session-only and vanish when the game closes, "
        "but map jumps can move your story progress, and the game may offer to save it that way. "
        "While PROTECT SAVE AFTER A JUMP is on (on by default, on the Cheats page), that save goes "
        "to a side file instead and your real save stays as it was.\n\n"
        "Back up your save first, or use a separate save for cheat runs.");
}

static void set_page(int p)
{
    if (p == s_page) return;
    s_prev_page = s_page;
    s_page = p;
    snap_focus();
    if (p == PG_CHEATS) {
        if (!__atomic_load_n(&s_tp_seeded, __ATOMIC_ACQUIRE)) tp_seed();
        cheat_gate();
    }
}

/* Counts every open, so the front-end can tell a fresh open from a
 * slow frame (a gap between frames used to stand in for it, and a
 * hitch of a quarter second shut an open choice list). */
static unsigned s_open_serial;
unsigned dk_menu_open_serial(void) { return __atomic_load_n(&s_open_serial, __ATOMIC_ACQUIRE); }

int xbox_MenuIsOpen(void)
{
    return __atomic_load_n(&s_open, __ATOMIC_ACQUIRE) != 0;
}

void xbox_MenuSetOpen(int on)
{
    nv2a_dk_menu_capture_cancel();
    if (on) {
#if defined(XBOXRECOMP_ENCORE_MENU)
        pages_for_android();
#endif
        maps_init();
        padmap_load();
        padmap_note_clear();
        __atomic_store_n(&s_music_choice, xbox_music_mix_override(), __ATOMIC_RELEASE);
        __atomic_store_n(&s_track_choice, track_get(0), __ATOMIC_RELEASE);
        custom_scan();
        district_seed();
        grfi_tag_seed();
        grfi_chg_seed();
        if (!__atomic_load_n(&s_tp_seeded, __ATOMIC_ACQUIRE)) tp_seed();
        /* The pad latch restarts clean, so a button held across the
         * open reads as a level, never a stale edge. */
        __atomic_store_n(&s_buttons, 0, __ATOMIC_RELEASE);
        modal_close();
        snap_focus();
        menu_pause_set_enabled(pause_get(0));   /* D1: the hold acts on the row's stored value */
        protect_seed();                         /* item 17: the file layer acts on the row's stored value */
        audio_seed();                           /* D5: the gain stage acts on the stored values */
        voice_fix_seed();                       /* D3: the boot check acts on the stored value */
        brightness_seed();                      /* D4: the post passes act on the stored value */
        hrtf_seed();                            /* D9: the HRTF gate acts on the stored value */
        stick_seed();                           /* D2: the pad bridge acts on the stored values */
        __atomic_add_fetch(&s_open_serial, 1u, __ATOMIC_ACQ_REL);
        __atomic_store_n(&s_open, 1, __ATOMIC_RELEASE);
        if (s_page == PG_CHEATS) cheat_gate();
    } else {
        __atomic_store_n(&s_open, 0, __ATOMIC_RELEASE);
        modal_close();
        menu_pause_notify();                    /* D1: wake the held present hook at once */
    }
}

/* ── Reset all settings ────────────────────────────────────────────
 * Every menu-managed setting back to the value a fresh install
 * starts with, through the rows' own setters (so each setting's
 * stores -- settings file, options.txt, environment, the renderer's
 * request latches -- are written exactly as if the player had set
 * the value by hand). The targets are the shipped state: the
 * release options.txt the build writes (tools/switch/build.sh's
 * write_default_options) where it speaks, and each getter's own
 * no-file fallback where it does not (the settings-file keys, the
 * Deko3D switches, the GPU slow-frame threshold). Session-only
 * state is not a setting and is left alone: the music mix and any
 * latched track, the spray-can cheat, the teleport coordinates and
 * bookmark, and the position slots (kept, as the row's help and
 * its confirm now say). Lines in the shipped options.txt that
 * this build's menu has no row for (shader_cache,
 * RECOMP_GL_CRC32HASH -- GL-build settings) are likewise untouched. */
static void reset_apply(void)
{
    /* Display */
    scale_set(0, 2);        /* 1X: the shipped scale=1 */
    fpscap_set(0, 0);       /* 60 */
    vsync_set(0, 0);        /* the shipped RECOMP_VSYNC=0 stands over the file */
    fps_set(0, 0);          /* show_fps=0 */
    fpsms_set(0, 0);        /* show_fps_ms=0 */
    fpsdrw_set(0, 0);       /* show_fps_drw=0 */
    gpubudget_set(0, 2);    /* 14 MS: scale_mode_read's own default */
    look_set(0, 1);         /* GRAFFITI: the default look */
    pause_set(0, 1);        /* PAUSE GAME IN MENU: on, its default */
    protect_set(0, 1);      /* PROTECT SAVE AFTER A JUMP: on, its default */
#if defined(XBOXRECOMP_ENCORE_MENU)
    even_set(0, 1);         /* EVEN FRAMES: on, as jsrf_android.c starts it */
    /* Android keeps render scale and anisotropy in the settings file
     * (gscale/ganiso), not where scale_set and aniso_set above write, and
     * its launcher skips scale= in options.txt, so without these a reset
     * left both as the player had them. Defaults are the rows' own: 2X
     * and 16X. Both apply from the next start, as the rows say. */
    gscale_set(0, 1);
    ganiso_set(0, 4);
    /* The Touch page: every row back to its key's default, then drop the
     * cached values so the rows and the app read the file again. */
    for (int i = 0; i < TK_COUNT; i++)
        cfg_set(k_touch_keys[i].key, k_touch_keys[i].def);
    touch_forget();
#endif
    /* The GRAFFITI page (row 1090): the removal master switch back to
     * its shipped OFF, the importer back on, RANDOM GRAFFITI back
     * off with its pool at BOTH. */
    switch_reset(&k_sw[SW_GRFI_REMOVE], 0);
    grfirow_set(0, 1);
    switch_reset(&k_sw[SW_GRFI_RANDOM], 0);
    grfi_rand_pool_set(0, 2);   /* POOL: BOTH */
    /* Graphics */
    wide_set(0, 1);         /* STRETCH: widescreen=1, stretch=1, the shipped file's filled screen */
    wshud_set(0, 1);        /* HUD at the screen edges: on unless RECOMP_WS_HUD=0 */
    wshold_set(0, 1);       /* hold 4:3 screens: on unless RECOMP_WS_HOLD43=0 */
    wscull_set(0, 0);       /* wide culling: opt-in, off unless RECOMP_WS_CULLING=1 */
    wsmenus_set(0, 0);      /* wide menus: opt-in, off unless RECOMP_WIDE_MENUS=1 */
    aniso_set(0, 2);        /* 4X: the shipped aniso=4 */
    pdepth_set(0, 0);       /* precise depth: the shipped precise_depth=0 */
    seethru_set(0, 0);      /* the see-through fix: opt-in, off unless RECOMP_DK_SEETHRU=1 */
    dxtfix_set(0, 0);       /* cut-outs as the disc has them */
    postcrt_set(0, 0);       /* post-processing off: the shipped defaults */
    postvig_set(0, 0);
    postaa_set(0, 0);
    postsharp_set(0, 0);
    hudstyle_set(0, 1);      /* DECK, the HUD default; CLASSIC the only other choice */
    tape_set(0, 1);          /* TAPE LABEL: TRACK */
    loc_set(0, 1);           /* SHOW LOCATION on */
    mis_set(0, 1);           /* SHOW MISSION on */
    soulind_set(0, 0);       /* SOUL INDICATOR off, its default */
    phone_set(0, 0);         /* FLIP PHONE off */
    cfg_set("phone_shell", 0);   /* its own SETUP page's: PHONE */
    cfg_set("phone_cover", 0);   /* PEARL */
    cfg_set("phone_charm", 0);   /* CASSETTE */
    cfg_set("phone_sounds", 1);  /* KEY SOUNDS on */
    cfg_set("phone_home", 0);    /* HOME: the tape */
    cfg_set("phone_zoom", 1);    /* its map round you */
    dk_menu_phone_place_set(0, -1);     /* PLACE: where it starts, and so with the touch controls up */
    dk_menu_phone_place_set(1, -1);
    dk_menu_phone_place_keep();
    /* Controller */
    feel_set(0, 0);         /* CAMERA FEEL: ORIGINAL */
    boost_set(0, 0);        /* BOOST: CLASSIC */
    tcans_set(0, 0);        /* CANS FROM TRICKS: off */
    bsteer_set(0, 0);       /* BOOST STEERING: ORIGINAL */
    asteer_set(0, 0);       /* AIR STEERING: ORIGINAL */
    adash_set(0, 0);        /* AIR DASH: off */
    shmode_set(0, 0);       /* SHUFFLE: ORIGINAL */
    shsteer_set(0, 5);      /* SHUFFLE STEERING: 100% */
    shspeed_set(0, 5);      /* SHUFFLE SPEED: 100% */
    shlean_set(0, 5);       /* SHUFFLE LEAN: 100% */
    rcam_set_mode(1);       /* TURN THE CAMERA: ON */
    rcam_set_stays(0);      /* WHEN YOU LET GO: BACK AS YOU SKATE */
    grafcam_set(0, 1);      /* the shipped RECOMP_CAM_GRAFFITI=1 */
    camwalls_set(0, 0);     /* the shipped RECOMP_CAM_WALLS=0 */
    rcam_set_stays(0);      /* again: that row keeps what an old switch had meant */
    layout_set(0);          /* nintendo_layout=0 */
    quick_set(0, 0);        /* quick start off */
    padmap_reset();         /* no pad_map line: every button on its own job */
    rumble_set_pref(1);     /* rumble=1, the game's behaviour */
    switch_reset(&k_sw[SW_STICKBOTH], 0);
    cskip_set(0, 1);        /* the shipped RECOMP_CUTSCENE_SKIP=1 */
    /* Cheats */
    warn_set(0, 1);         /* cheat_warnings back on */
    /* Music: district assignments back to DEFAULT (their settings
     * lines are dropped like any other cleared setting). */
    district_clear_all();
    np_set(0, 1);           /* now_playing back on */
    shufflepool_set(0, 0);  /* SHUFFLE POOL: GAME ONLY */
    /* Developer: game */
    if (recomp_mission_redirect_state()) recomp_mission_redirect_toggle();
    /* Audio (D5): the rows' own defaults, through their setters. */
    vol_set(0, 20);         /* VOLUME 100 */
    for (int i = 0; i < 4; i++) mix_set(i, 20);     /* MUSIC, EFFECTS, CHARACTER and NPC VOLUME 100 */
    duck_set(0, 1);         /* MUSIC WHILE MENU OPEN: HALF */
    mute_set(0, 0);         /* MUTE off (also rewrites its options.txt seed) */
    mbg_set(0, 1);          /* MUTE IN BACKGROUND on */
    vfix_set(0, 1);         /* D3: FIX YOYO AND NT 3000 VOICES on */
    bright_set(0, 6);       /* D4: BRIGHTNESS 1.00 */
    hrtf_set(0, 0);         /* D9: HEADPHONES 3D SOUND off */
    /* Stick feel (D2): the rows' own defaults, through their setters. */
    dz_set(0, STICK_DZ_DEFAULT + 1);   /* STICK DEAD ZONE: the platform default, not ORIGINAL */
    cspd_set(0, 10);        /* CAMERA SPEED 100% */
    cix_set(0, 0);          /* INVERT LEFT AND RIGHT off */
    ciy_set(0, 0);          /* INVERT UP AND DOWN off */
    /* Developer: engine (the shipped options.txt values) */
    switch_reset(&k_sw[SW_LOG], 0);
    switch_reset(&k_sw[SW_LOGDIR], 0);
    switch_reset(&k_sw[SW_SPIN], 0);
    switch_reset(&k_sw[SW_SAMPLE], 0);
    switch_reset(&k_sw[SW_FASTGPU], 1);
    switch_reset(&k_sw[SW_CALLSNAP], 1);
    switch_reset(&k_sw[SW_SEMLOG], 0);
    switch_reset(&k_sw[SW_FENCELOG], 0);
    /* Developer: executor (the switches' own defaults) */
    switch_reset(&k_sw[SW_WALKFIX], 1);
    switch_reset(&k_sw[SW_TAILSCAN], 1);
    switch_reset(&k_sw[SW_BULK], 1);
    switch_reset(&k_sw[SW_NOCALL], 0);
    switch_reset(&k_sw[SW_PBSCAN], 0);
    switch_reset(&k_sw[SW_ACHIEVEMENTS], 0);
    switch_reset(&k_sw[SW_EAGER], 0);
    switch_reset(&k_sw[SW_ACKPRIO], 1);
    switch_reset(&k_sw[SW_FENCEMIRROR], 0);
    switch_reset(&k_sw[SW_DKSERVER], 0);
    switch_reset(&k_sw[SW_SAVE_BACKUPS], 1);
    /* Developer: deko3d (the switches' own defaults) */
    switch_reset(&k_dk_sw[DK_THREAD], 1);
    switch_reset(&k_dk_sw[DK_CACHED], 1);
    switch_reset(&k_dk_sw[DK_COMPRESS], 1);
    switch_reset(&k_dk_sw[DK_HEARTBEAT], 0);
    switch_reset(&k_dk_sw[DK_COMPILE], 1);
    switch_reset(&k_dk_sw[DK_MIPS], 1);
    switch_reset(&k_dk_sw[DK_BORDER], 1);
    switch_reset(&k_dk_sw[DK_FOG], 1);
    switch_reset(&k_dk_sw[DK_CULL], 1);
    switch_reset(&k_dk_sw[DK_POFF], 1);
    switch_reset(&k_dk_sw[DK_LIGHTING], 1);
    switch_reset(&k_dk_sw[DK_TEXGEN], 1);
    switch_reset(&k_dk_sw[DK_PIXALIGN], 1);
    switch_reset(&k_dk_sw[DK_SURFALPHA], 0);
    zclamp_set(0, 0);
    texmb_set(0, 1);        /* texture memory: 256 MB, the renderer's fallback */
    gpu_set(0, 2);          /* GPU slow-frame log: 16 MS, gpu_get's fallback */
    /* Developer: live compare (the renderer's own defaults) */
    nodraw_set(0, 0);
    trace_set(0, 0);
    atprove_set(0, 1);
    ez_set(0, 0);
    texevery_set(0, 2);     /* texture check every 4 frames */
    hitch_set(0, 4);        /* hitch log threshold: 50 MS */
    fprintf(stderr, "[MENU] all settings reset to the shipped defaults\n");
}

/* ── Modals, resolved ────────────────────────────────────────────── */
static void modal_confirm(void)
{
    int action = __atomic_load_n(&s_modal_action, __ATOMIC_ACQUIRE);
    uint32_t param = __atomic_load_n(&s_modal_param, __ATOMIC_ACQUIRE);
    modal_close();
    switch (action) {
    case ACT_CHEAT_WARNING:
        __atomic_store_n(&s_warned, 1, __ATOMIC_RELEASE);
        break;
    case ACT_MAP_JUMP:
        /* Shut the menu too: the jump runs at the next frame of play,
         * and the menu has nothing left to show for it. */
        recomp_map_jump_request(param);
        xbox_MenuSetOpen(0);
        break;
    case ACT_RESTART_TITLE:
        /* Likewise: the request lands at the next flow step. */
        recomp_cheat_restart_request();
        xbox_MenuSetOpen(0);
        break;
    case ACT_REDIRECT:
        recomp_mission_redirect_toggle();
        break;
    case ACT_WARNINGS_OFF:
        cfg_set("cheat_warnings", 0);
        break;
    case ACT_REBUILD_PACK: {
        char path[1100];
        snprintf(path, sizeof path, "%s/dk_shaders.pak", dk_ui_data_dir());
        remove(path);
        snprintf(path, sizeof path, "%s/dk_keys.bin", dk_ui_data_dir());
        remove(path);
        fprintf(stderr, "[MENU] shader pack deleted; the next start recompiles it\n");
        break;
    }
    case ACT_RESET_ALL:
        reset_apply();
        break;
    case ACT_RESET_BUTTONS:
        padmap_reset();
        break;
    case ACT_GRFI_REMOVE:
        /* The engine runs it on its own thread, at its gates;
         * the menu shuts so play (and a closed graffiti list)
         * is what it finds. The request carries the tag's
         * ledger hash, taken as the question went up, not the
         * row index: the list may change before the answer or
         * before the engine takes it, and the hash still names
         * the tag the player was asked about. */
        recomp_grfi_remove_request(s_grfi_tag_hash);
        xbox_MenuSetOpen(0);
        break;
    case ACT_GRFI_CHANGE:
        /* The engine resolves the pick from its own snapshot
         * (the param carries the size and the design's list
         * index) and lands it at the next safe moment; the
         * menu shuts so play is what it finds. */
        recomp_grfi_change_request((int)(param >> 16),
                                   (int)(param & 0xFFFFu));
        xbox_MenuSetOpen(0);
        break;
    case ACT_TRACK_REMOVE:
        /* The engine reads its gate on the flow thread and runs
         * the removal on a worker thread; the menu shuts so play
         * is what it finds. */
        recomp_track_remove_request(s_trkrm_leaf);
        xbox_MenuSetOpen(0);
        break;
    default:
        break;
    }
}

static void modal_cancel(void)
{
    int action = __atomic_load_n(&s_modal_action, __ATOMIC_ACQUIRE);
    modal_close();
    if (action == ACT_CHEAT_WARNING)
        s_page = s_prev_page, snap_focus();   /* backed out: ask again next time */
}

/* ── Input ───────────────────────────────────────────────────────────
 * The pad state arrives as levels, polled on the input thread; the
 * bitmask is latched here and consumed by the front-end on the
 * renderer thread, which turns levels into ImGui key events (edges
 * and key repeat are ImGui's own, tuned to this menu's old cadence
 * via io.KeyRepeatDelay/Rate in nv2a_dk_menu_imgui.cpp). Opening the
 * menu clears the latch, so a button held across the open reads as
 * a level, never a stale edge. */

void nv2a_dk_menu_input(uint32_t buttons)
{
    __atomic_store_n(&s_buttons, buttons, __ATOMIC_RELEASE);
}


/* ── The front-end bridge ────────────────────────────────────────────
 * nv2a_dk_menu_draw is present()'s hook: while the menu is open it
 * hands the latched pad and the framebuffer size to the ImGui
 * front-end (nv2a_dk_menu_imgui.cpp). The accessors below are the
 * front-end's whole view of the core (nv2a_dk_menu_state.h): the
 * pages and the focus memory, the modal state, and the music
 * staging -- the core's tables and statics stay private. */

void nv2a_dk_menu_draw(void)
{
    if (!xbox_MenuIsOpen()) {
        /* The menu is shut, but the HUD and the area banner live
         * in the front-end's overlay frame, which self-gates when
         * there is nothing to show. */
        dk_imgui_overlay_frame(dk_ui_fb_w(), dk_ui_fb_h());
        return;
    }
    dk_imgui_menu_frame(__atomic_load_n(&s_buttons, __ATOMIC_ACQUIRE),
                        dk_ui_fb_w(), dk_ui_fb_h());
}

const DkPage *dk_menu_pages(int *count)
{
    if (count) *count = PG_COUNT;
    return k_pages;
}

int dk_menu_page(void) { return s_page; }

void dk_menu_set_page(int p)
{
    set_page(((p % PG_COUNT) + PG_COUNT) % PG_COUNT);
}

/* The achievements page's index, for the renderer: the enum is
 * local to this file, and the card draw keys off it. */
int dk_menu_ach_page(void) { return PG_ACHIEVE; }

int dk_menu_focus_row(void) { return s_row[s_page]; }

void dk_menu_set_focus_row(int row)
{
    if (row >= 0 && row < page_nrows()) s_row[s_page] = row;
}

int dk_menu_row_nchoices(const DkRow *r) { return row_nchoices(r); }

unsigned dk_menu_row_flags(const DkRow *r)
{
    unsigned f = r->flags;
    if (r->set == music_set) f |= DK_ROW_F_MUSIC;
    if (r->set == track_set) f |= DK_ROW_F_TRACK;
    if (r->set == custom_set) f |= DK_ROW_F_CUSTOM;
    if (r->set == trkrm_set) f |= DK_ROW_F_TRKRM;
    if (r->set == district_set) f |= DK_ROW_F_DISTRICT;
    if (r->set == map_set) f |= DK_ROW_F_MAP;
    if (r->set == vol_set || r->set == mix_set) f |= DK_ROW_F_NOWRAP;
    if (r->enabled == tp_ready) f |= DK_ROW_F_TPGATE;
    if (r->get == grfi_rand_pool_get) f |= DK_ROW_F_SUB;
    return f;
}

int dk_menu_tp_ready(void) { return recomp_cheat_teleport_ready(); }
int dk_menu_map_avail(void) { return recomp_map_jump_available(); }
int dk_menu_music_stage(void) { return music_stage(); }
void dk_menu_music_stage_step(const DkRow *r, int d) { music_stage_step(r, d); }
int dk_menu_track_stage(void) { return track_stage(); }
void dk_menu_track_stage_step(const DkRow *r, int d) { track_stage_step(r, d); }
int dk_menu_custom_stage(void) { return custom_stage(); }
void dk_menu_custom_stage_step(const DkRow *r, int d) { custom_stage_step(r, d); }
int dk_menu_trkrm_stage(void) { return trkrm_stage(); }
void dk_menu_trkrm_stage_step(const DkRow *r, int d) { trkrm_stage_step(r, d); }
int dk_menu_district_stage(const DkRow *r) { return district_stage_of(r->arg); }
void dk_menu_district_stage_step(const DkRow *r, int d) { district_stage_step(r, d); }
unsigned dk_menu_nowplaying_poll(char *artist, size_t an,
                                 char *title, size_t tn)
{
    unsigned s = 0;
    if (!xbox_now_playing_poll(artist, an, title, tn, &s)) return 0;
    return s;
}

int dk_menu_modal_action(void)
{
    return __atomic_load_n(&s_modal_action, __ATOMIC_ACQUIRE);
}
const char *dk_menu_modal_title(void) { return s_modal_title; }
const char *dk_menu_modal_body(void) { return s_modal_body; }
void dk_menu_modal_confirm(void) { modal_confirm(); }
void dk_menu_modal_cancel(void) { modal_cancel(); }

/* ── The Encore phone's side (dk_phone.h) ──────────────────────────────
 * What its rows read and do, through this menu's own getters and setters,
 * on the overlay's thread like the rows themselves. */
static int s_phone_hud_off;             /* its HUD row: this session only */
/* Only while the phone is on: its HUD row has no other way back, so
 * turning FLIP PHONE off must not leave the HUD hidden. */
int dk_menu_phone_hud_off(void) { return s_phone_hud_off && phone_get(0); }

static int phone_tracks(void) { return N_TRACKS; }
static const char *phone_track(int i) { return i >= 0 && i < N_TRACKS ? k_track_names[i] : ""; }
static int phone_track_now(void) { return track_index_for_id(recomp_music_now_id()); }
static void phone_track_play(int i) { track_set(0, i); }
static void phone_scan(void);
static void phone_track_random(void) { phone_scan(); track_random_run(0); }
static void phone_track_next(void)
{
    /* the row's own next where it has one (track_next_run), and the same
     * rule on the Switch: on from a pick still waiting, else from what plays */
    const int pend = recomp_music_track_pending();
    int i = pend >= 0 ? track_index_for_id((uint32_t)pend) : phone_track_now();
    if (i < 0) { i = track_stage(); track_set(0, i < 0 ? 0 : i); return; }
    track_set(0, (i + 1) % N_TRACKS);
}
/* The folder is read when the menu opens; the phone may be there first. */
static void phone_scan(void)
{
    static int done;
    if (done) return;
    done = 1;
    if (!dk_menu_open_serial()) { custom_scan(); district_seed(); }
}
static int phone_own(void) { phone_scan(); return s_custom_count; }
static const char *phone_own_name(int i) { return i >= 0 && i < s_custom_count ? s_custom_names[i] : ""; }
static void phone_own_play(int i) { custom_set(0, i); }
static int phone_areas(void) { phone_scan(); return JSRF_MAP_COUNT; }
static const char *phone_area(int i) { return i >= 0 && i < JSRF_MAP_COUNT ? k_jsrf_maps[i].name : ""; }
static int phone_choices(void) { return s_district_nchoices; }
static const char *phone_choice(int j) { return j >= 0 && j < s_district_nchoices ? s_district_choices[j] : ""; }
static int phone_area_get(int i) { return district_stage_of(i); }
static void phone_area_set(int i, int j) { if (i >= 0 && i < JSRF_MAP_COUNT) district_set(i, j); }
static int phone_zoom(void)     /* kept as 0, 1, 2 */
{ if (s_pzoom_cache < 0) s_pzoom_cache = cfg_get("phone_zoom", 1); return s_pzoom_cache <= 0 ? -1 : s_pzoom_cache > 1; }
static void phone_zoom_set(int z) { cfg_set("phone_zoom", z + 1); }
static void phone_full_menu(void) { xbox_MenuSetOpen(1); }

static const char *phone_sw_text(int sw)
{
    static char vol[8];
#define ONOFF(x) ((x) ? "ON" : "OFF")
    switch (sw) {
    case PH_SW_HUD:        return hudstyle_get(0) ? ONOFF(!s_phone_hud_off) : NULL;
    case PH_SW_FPS:        return ONOFF(fps_get(0));
    case PH_SW_FPS_MS:     return fps_get(0) ? ONOFF(fpsms_get(0)) : NULL;
    case PH_SW_DRAWS:      return fps_get(0) ? ONOFF(fpsdrw_get(0)) : NULL;
    case PH_SW_TAPE:       return hudstyle_get(0) ? k_tape_choices[tape_get(0)] : NULL;
    case PH_SW_LOCATION:   return hudstyle_get(0) ? ONOFF(loc_get(0)) : NULL;
    case PH_SW_VOLUME:     snprintf(vol, sizeof vol, "%d", vol_get(0) * 5); return vol;
    case PH_SW_MUTE:       return ONOFF(mute_get(0));
    case PH_SW_MENU_MUSIC: return k_duck_choices[duck_get(0)];
    case PH_SW_SHELL:      return k_phone_shells[dk_menu_phone_shell()];
    case PH_SW_COVER:      return k_phone_covers[dk_menu_phone_cover()];
    case PH_SW_CHARM:      return k_phone_charms[dk_menu_phone_charm()];
    case PH_SW_SOUNDS:     return ONOFF(dk_menu_phone_sounds());
    case PH_SW_HOME:       return dk_menu_phone_home() ? "MAP" : "TAPE";
    case PH_SW_SHUFFLE:    return k_shuffle_pool_choices[shufflepool_get(0)];   /* the overlay row's own words: one setting, one name for it */
    case PH_SW_MUSIC:      snprintf(vol, sizeof vol, "%d", mix_value(0)); return vol;
    case PH_SW_EFFECTS:    snprintf(vol, sizeof vol, "%d", mix_value(1)); return vol;
    case PH_SW_CHARACTER:  snprintf(vol, sizeof vol, "%d", mix_value(2)); return vol;
    case PH_SW_NPC:        snprintf(vol, sizeof vol, "%d", mix_value(3)); return vol;
    case PH_SW_SOUL:       return ONOFF(soulind_get(0));
    }
#undef ONOFF
    return NULL;
}
static void phone_sw_next(int sw)
{
    switch (sw) {
    case PH_SW_HUD:        s_phone_hud_off = !s_phone_hud_off; break;
    case PH_SW_FPS:        fps_set(0, !fps_get(0)); break;
    case PH_SW_FPS_MS:     fpsms_set(0, !fpsms_get(0)); break;
    case PH_SW_DRAWS:      fpsdrw_set(0, !fpsdrw_get(0)); break;
    case PH_SW_TAPE:       tape_set(0, !tape_get(0)); break;
    case PH_SW_LOCATION:   loc_set(0, !loc_get(0)); break;
    case PH_SW_VOLUME:     vol_set(0, vol_get(0) >= 20 ? 20 : vol_get(0) + 1); break;   /* stops at 100, as the overlay row does */
    case PH_SW_MUTE:       mute_set(0, !mute_get(0)); break;
    case PH_SW_MENU_MUSIC: duck_set(0, (duck_get(0) + 1) % 3); break;
    case PH_SW_SHELL:      cfg_set("phone_shell", (dk_menu_phone_shell() + 1) % PH_SHELLS); break;
    case PH_SW_COVER:      cfg_set("phone_cover", (dk_menu_phone_cover() + 1) % PH_COVERS); break;
    case PH_SW_CHARM:      cfg_set("phone_charm", (dk_menu_phone_charm() + 1) % PH_CHARMS); break;
    case PH_SW_SOUNDS:     cfg_set("phone_sounds", !dk_menu_phone_sounds()); break;
    case PH_SW_HOME:       cfg_set("phone_home", !dk_menu_phone_home()); break;
    case PH_SW_SHUFFLE:    shufflepool_set(0, (shufflepool_get(0) + 1) % 3); break;
    case PH_SW_MUSIC:      mix_set(0, mix_get(0) >= 20 ? 20 : mix_get(0) + 1); break;   /* the column is the road; this is only its fallback */
    case PH_SW_EFFECTS:    mix_set(1, mix_get(1) >= 20 ? 20 : mix_get(1) + 1); break;
    case PH_SW_CHARACTER:  mix_set(2, mix_get(2) >= 20 ? 20 : mix_get(2) + 1); break;
    case PH_SW_NPC:        mix_set(3, mix_get(3) >= 20 ? 20 : mix_get(3) + 1); break;
    case PH_SW_SOUL:       soulind_set(0, !soulind_get(0)); break;
    }
}
/* The column of values a volume row opens on the phone: Right opens it,
 * Up and Down step through it, Left goes back, Right sets. The values are
 * VOLUME's own, 0 to 100 by 5, and the setters are the rows' own, so the
 * phone and the overlay keep one value between them. */
static int phone_level_of(int sw)
{
    switch (sw) {
    case PH_SW_MUSIC: return 0;
    case PH_SW_EFFECTS: return 1;
    case PH_SW_CHARACTER: return 2;
    case PH_SW_NPC: return 3;
    }
    return -1;
}
static int phone_sw_values(int sw)
{
    return sw == PH_SW_VOLUME || phone_level_of(sw) >= 0 ? 21 : 0;
}
static const char *phone_sw_value(int sw, int i)
{
    (void)sw;
    return i >= 0 && i < 21 ? k_vol_choices[i] : "";
}
static int phone_sw_at(int sw)
{
    const int lv = phone_level_of(sw);
    return lv >= 0 ? mix_get(lv) : vol_get(0);
}
static void phone_sw_set(int sw, int i)
{
    const int lv = phone_level_of(sw);
    if (lv >= 0) mix_set(lv, i);
    else if (sw == PH_SW_VOLUME) vol_set(0, i);
}
/* A size's designs, by CHANGE GRAFFITI's own lists: the game's by number,
 * your own by the name the game saves them under. */
static const char *phone_grfi_name(int size, int i, int *mine)
{
    static char k_name[2][48];
    static int turn;
    char *b = k_name[turn ^= 1];
    if (!recomp_grfi_change_design_label(size, i, b, sizeof k_name[0])) b[0] = 0;
    *mine = b[0] && strncmp(b, "No. ", 4) != 0;
    return b;
}
static void phone_grfi_open(void) { recomp_grfi_change_seed(); phone_tags_again(); }
static const PhTag *phone_grfi_tag(int size, int i, int *state)
{
    PhoneTagKey k;
    *state = PH_TAG_NONE;
    return recomp_grfi_change_design_key(size, i, &k) ? phone_tags_get(&k, state) : NULL;
}
const PhHost *dk_menu_phone_host(void)
{
    static PhHost h = {
        phone_tracks, phone_track, phone_track_now, phone_track_play, phone_track_next, phone_track_random,
        phone_own, phone_own_name, phone_own_play,
        phone_areas, phone_area, phone_choices, phone_choice, phone_area_get, phone_area_set,
        recomp_skater_change_ready, recomp_skater_count, recomp_skater_name, recomp_skater_now, recomp_skater_pick, phone_sw_text, phone_sw_next, phone_full_menu, NULL,
        recomp_grfi_change_can, phone_grfi_open, recomp_grfi_change_ready, recomp_grfi_change_design_count,
        phone_grfi_name, recomp_grfi_change_design_current, recomp_grfi_change_request, recomp_grfi_change_result,
        recomp_grfi_change_refresh, phone_grfi_tag, phone_map_state, phone_map_get, phone_map_marks_get,
        recomp_music_restart_request, recomp_music_back_request, phone_zoom, phone_zoom_set, phone_map_garage, dk_phone_place_now,
        phone_track_random,     /* SHUFFLE: the pool draw itself, under its own name */
        phone_sw_values, phone_sw_value, phone_sw_at, phone_sw_set };
    if (!h.version) h.version = recomp_version();
    return &h;
}
