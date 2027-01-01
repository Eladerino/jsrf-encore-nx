/* The menu's pages, from the row tables themselves (tests/menu_pages/run.py).
 * The core is built in here, so its tables and values can be read. */
#define _GNU_SOURCE
#include "nv2a_dk_menu.c"

static uint32_t g_now = 0xFFFFFFFFu;            /* the track playing, by table id */
static int g_pending = -1, g_custom;            /* a pick that waits; the custom latch */
static const char *g_leaf;
static char g_dir[600] = "sdmc:/switch/jsrf-encore/custom_tracks";
uint32_t recomp_music_now_id(void) { return g_now; }
int recomp_music_track_pending(void) { return g_pending; }
int recomp_custom_track_state(void) { return g_custom; }
const char *recomp_custom_track_name(void) { return g_leaf; }
const char *recomp_custom_tracks_dir(void) { return g_dir; }
const char *recomp_graffiti_import_dir(void) { return "/storage/emulated/0/Android/data/io.github.eladerino.jsrfencore/files/graffiti_import"; }
static int g_mix_live;
int xbox_music_mix_override(void) { return g_mix_live; }
void recomp_custom_track_label(const char *leaf, char *out, size_t n) { snprintf(out, n, "%s", leaf ? leaf : ""); }

/* What the two removals ask the engine for, and the lists they read. */
void menu_pause_notify(void) {}
static char g_track_asked[128], g_tag_asked[80], g_tag_hash[2][65] = { "hashA", "hashB" }, g_tag_name[2][48];
void recomp_track_remove_request(const char *leaf) { snprintf(g_track_asked, sizeof g_track_asked, "%s", leaf); }
void recomp_grfi_remove_request(const char *hash) { snprintf(g_tag_asked, sizeof g_tag_asked, "%s", hash); }
int recomp_grfi_tag_count(void) { return 2; }
int recomp_grfi_tag_label(int i, char *b, size_t n) { snprintf(b, n, "%s", g_tag_name[i]); return 1; }
int recomp_grfi_tag_hash(int i, char *b, size_t n) { snprintf(b, n, "%s", g_tag_hash[i]); return 1; }
int recomp_grfi_change_design_label(int c, int i, char *b, size_t n) { (void)c; (void)i; memset(b, 'W', n - 1); b[n - 1] = 0; return 1; }
int recomp_grfi_change_size_name(int c, char *b, size_t n) { (void)c; memset(b, 'W', n - 1); b[n - 1] = 0; return 1; }
int recomp_grfi_change_size_label(int c, char *b, size_t n) { (void)c; memset(b, 'W', n - 1); b[n - 1] = 0; return 1; }
static int g_redirect;
int recomp_mission_redirect_state(void) { return g_redirect; }
/* Every area on a song of the player's own that is not in the folder. */
static const char *g_area_leaf;
int recomp_district_music_get(uint32_t m, uint32_t *id, char *leaf, size_t n)
{ (void)m; *id = 0; if (!g_area_leaf) return 0; snprintf(leaf, n, "%s", g_area_leaf); return DISTRICT_KIND_CUSTOM; }

static int g_mix[4];
void recomp_mix_set(int level, int percent) { g_mix[level] = percent; }

/* What the audio setter pushed live, caught: the core declares it
 * weak, so this stands in for the APU. */
static int g_vol_push, g_vol_pushes;
void encore_audio_set_volume(int pct) { g_vol_push = pct; g_vol_pushes++; }

/* The renderer's doors the preset setters knock on: the menu core
 * declares them, the renderer is not linked, so they land here. */
static int g_post_aa_v, g_post_sharp_v, g_scale_choice = 2;
int dk_ui_post_aa(void) { return g_post_aa_v; }
void dk_ui_set_post_aa(int step) { g_post_aa_v = step; }
int dk_ui_post_sharp(void) { return g_post_sharp_v; }
void dk_ui_set_post_sharp(int step) { g_post_sharp_v = step; }
float dk_ui_scale_fixed(void) { return -1.0f; }
int dk_ui_scale_choice(void) { return g_scale_choice; }
void dk_ui_request_scale(int choice) { g_scale_choice = choice; }
int dk_ui_aniso_index(void) { return 2; }
int nv2a_widescreen(void) { return 1; }   /* options_set asks, through wide_choice_init */
int nv2a_wide_stretch(void) { return 1; }
void encore_env_set(const char *k, const char *v) { if (v) setenv(k, v, 1); else unsetenv(k); }

/* What a preset wrote, caught: id and value per call, in order. */
static int g_rec_id[PSET_COUNT], g_rec_val[PSET_COUNT], g_rec_n;
static void rec_fn(void *ctx, int setting, int value)
{ (void)ctx; if (g_rec_n < PSET_COUNT) { g_rec_id[g_rec_n] = setting; g_rec_val[g_rec_n] = value; } g_rec_n++; }

/* The same catch for the stick bridge's camera-speed setter. */
static int g_cspd_push, g_cspd_pushes;
void encore_stick_set_cam_speed(int pct) { g_cspd_push = pct; g_cspd_pushes++; }

static int fails, checks;
#define CHECK(x) do { checks++; if (!(x)) { fails++; printf("line %d: %s\n", __LINE__, #x); } } while (0)

static const char *g_walltest;
const char *encore_env_get(const char *k) { return !strcmp(k, "RECOMP_RCAM_WALLTEST") ? g_walltest : getenv(k); }

static int page_find(const char *title)
{
    for (int p = 0; p < PG_COUNT; p++) if (!strcmp(k_pages[p].name, title)) return p;
    return -1;
}
static int row_find(int p, const char *label)
{
    for (int i = 0; p >= 0 && i < k_pages[p].nrows; i++)
        if (k_pages[p].rows[i].label && !strcmp(k_pages[p].rows[i].label, label)) return i;
    return -1;
}
static int text_is(const char *(*value)(intptr_t, char *, size_t), const char *want)
{
    char b[1024];
    value(0, b, sizeof b);
    if (!strcmp(b, want)) return 1;
    printf("  got: %s\n  want: %s\n", b, want);
    return 0;
}

static int ends(const char *s, const char *tail)
{
    size_t a = strlen(s), b = strlen(tail);
    if (a >= b && !strcmp(s + a - b, tail)) return 1;
    printf("  ends: ...%s\n", a > 40 ? s + a - 40 : s);
    return 0;
}

/* The questions: whole on screen to their last word, and answered for the
 * thing they named. */
static void questions(void)
{
    char b[DK_INFO_MAX], line[80];
    /* (row 2007) the longest names there are */
    snprintf(s_custom_leaf[0], sizeof s_custom_leaf[0], "%s", "alpha.adx");
    memset(s_custom_leaf[1], 'W', sizeof s_custom_leaf[1] - 1);
    s_custom_count = 2;
    trkrm_set(0, 1);
    CHECK(s_modal_action == ACT_TRACK_REMOVE && ends(s_modal_body, "This cannot be undone."));
    modal_cancel();
    memset(g_tag_name[1], 'W', sizeof g_tag_name[1] - 1);
    snprintf(g_tag_name[0], sizeof g_tag_name[0], "TAG 1");
    grfi_tag_seed();
    grfi_tag_set(0, 1);
    CHECK(s_modal_action == ACT_GRFI_REMOVE && ends(s_modal_body, "This cannot be undone."));
    modal_cancel();
    s_grfi_chg_nchoices = 3; s_grfi_chg_stage = 1; s_grfi_chg_empty = 0;
    grfi_chg_set(0, 1);
    CHECK(s_modal_action == ACT_GRFI_CHANGE && ends(s_modal_body, "is kept when the game saves."));
    modal_cancel();
    s_warned = 0;
    cheat_gate();
    CHECK(s_modal_action == ACT_CHEAT_WARNING && ends(s_modal_body, "or use a separate save for cheat runs."));
    modal_close();
    s_warned = 1;
    g_redirect = 0; redirect_set(0, 1); CHECK(!strncmp(s_modal_body, "Start in 99th Street,", 21)); modal_close();
    g_redirect = 1; redirect_set(0, 0); CHECK(!strncmp(s_modal_body, "Start in Shibuya Terminal again", 31)); modal_close();

    /* (row 2017) the list moves while the question is up */
    snprintf(s_custom_leaf[0], sizeof s_custom_leaf[0], "alpha.adx");
    snprintf(s_custom_leaf[1], sizeof s_custom_leaf[1], "beta.adx");
    trkrm_set(0, 1);
    CHECK(strstr(s_modal_body, "beta.adx") != NULL);
    snprintf(s_custom_leaf[1], sizeof s_custom_leaf[1], "gamma.adx");
    modal_confirm();
    CHECK(!strcmp(g_track_asked, "beta.adx"));
    grfi_tag_set(0, 1);
    snprintf(g_tag_hash[1], sizeof g_tag_hash[1], "hashC");
    modal_confirm();
    CHECK(!strcmp(g_tag_asked, "hashB"));

    /* (row 1980) REMOVE CUSTOM TRACK's pick starts over with its list */
    s_custom_count = 40; s_trkrm_choice = 30;
    custom_scan();
    CHECK(dk_menu_trkrm_stage() == 0);

    /* (row 1775) DISTRICT STATUS holds every area, or says how many it left out */
    CHECK(!strcmp(district_status(0, b, sizeof b), "NO AREAS SET"));
    g_area_leaf = "Some Very Long Artist Name Indeed feat. Another - The Long Title Of The Song (Extended Mix).adx";
    district_status(0, b, sizeof b);
    for (int i = 0; i < JSRF_MAP_COUNT; i++) {
        snprintf(line, sizeof line, "%s: SOME", k_jsrf_maps[i].name);
        CHECK(strcasestr(b, line) != NULL);
    }
    CHECK(ends(b, "THE GAME'S MUSIC PLAYS)."));
    district_status(0, b, 400);
    CHECK(strlen(b) < 400 && strstr(b, "\n+1") != NULL && ends(b, " MORE"));
    g_area_leaf = NULL;
    s_custom_count = 0;
}

int main(int argc, char **argv)
{
    char b[1024], small[24];
    int music = page_find("MUSIC");

    /* MUSIC STATUS */
    CHECK(text_is(music_now, "NOW: NOTHING YET\nDJ MIX: USE AREA MIX"));
    g_now = k_track_ids[3];
    snprintf(b, sizeof b, "NOW: %s\nDJ MIX: USE AREA MIX\nPICKED: %s. OPEN THE LIST TO PLAY IT", k_track_names[3], k_track_names[5]);
    __atomic_store_n(&s_track_choice, 3, __ATOMIC_RELEASE);
    CHECK(!strstr(music_now(0, small, sizeof small), "PICKED"));
    __atomic_store_n(&s_track_choice, 5, __ATOMIC_RELEASE);
    CHECK(text_is(music_now, b));
    g_pending = (int)k_track_ids[5];            /* confirmed: it waits, and nothing is only picked */
    snprintf(b, sizeof b, "NOW: %s\nNEXT: %s\nDJ MIX: USE AREA MIX", k_track_names[3], k_track_names[5]);
    CHECK(text_is(music_now, b));
    g_pending = 0x7FFF;                         /* not in the list: no table id on the screen */
    CHECK(strstr(music_now(0, b, sizeof b), "\nNEXT: THE GAME'S OWN MUSIC\n") != NULL);
    g_pending = -1; g_now = 0x7FFF;
    CHECK(text_is(music_now, "NOW: THE GAME'S OWN MUSIC\nDJ MIX: USE AREA MIX"));
    g_custom = 1; g_leaf = "MY SONG";
    CHECK(text_is(music_now, "NOW: THE GAME'S OWN MUSIC\nNEXT: MY SONG\nDJ MIX: USE AREA MIX"));
    g_custom = 2;
    CHECK(text_is(music_now, "NOW: MY SONG\nDJ MIX: USE AREA MIX"));
    memset(small, 'x', sizeof small);           /* a short buffer is cut, never passed */
    music_now(0, small, 8); CHECK(!strcmp(small, "NOW: MY") && small[8] == 'x');

    /* (row 2014) giving the choice back is a pick like any mix */
    g_custom = 0; g_leaf = NULL; g_now = 0xFFFFFFFFu; g_mix_live = 5;
    snprintf(b, sizeof b, "NOW: NOTHING YET\nDJ MIX: %s\nPICKED: USE AREA MIX. OPEN THE LIST TO SET IT", k_music_names[5]);
    __atomic_store_n(&s_music_choice, 0, __ATOMIC_RELEASE);
    CHECK(text_is(music_now, b));
    snprintf(b, sizeof b, "NOW: NOTHING YET\nDJ MIX: %s\nPICKED: %s. OPEN THE LIST TO PLAY IT", k_music_names[5], k_music_names[3]);
    __atomic_store_n(&s_music_choice, 3, __ATOMIC_RELEASE);
    CHECK(text_is(music_now, b));
    __atomic_store_n(&s_music_choice, 5, __ATOMIC_RELEASE);
    CHECK(!strstr(music_now(0, b, sizeof b), "PICKED"));
    g_mix_live = 0; __atomic_store_n(&s_music_choice, 0, __ATOMIC_RELEASE);

    questions();

    /* CUSTOM STATUS */
    s_custom_count = 1; CHECK(text_is(custom_folder, "1 SONG READY"));
    s_custom_count = 12; s_custom_invalid = 2; CHECK(text_is(custom_folder, "12 SONGS READY\n2 LEFT OUT: NOT .ADX"));
    s_custom_count = s_custom_invalid = 0; CHECK(!strncmp(custom_folder(0, b, sizeof b), "NO SONGS YET.", 13));

    /* MUTE IN BACKGROUND is not in the Switch menu (row 1584):
     * the GL window layer reports another app in front, nothing on
     * the Switch does, so there the row would do nothing. */
#if defined(XBOXRECOMP_ENCORE_MENU)
    CHECK(row_find(music, "MUTE IN BACKGROUND") >= 0);
#else
    CHECK(row_find(music, "MUTE IN BACKGROUND") < 0);
#endif

    /* HOW MUSIC WORKS, whole, with the folder last. */
    CHECK(strstr(music_help(0, b, sizeof b), "FOLDER: SDMC:/SWITCH/JSRF-ENCORE/CUSTOM_TRACKS") != NULL);
    snprintf(g_dir, sizeof g_dir, "/storage/emulated/0/Android/data/io.github.eladerino.jsrfencore/files/custom_tracks");
    CHECK(strstr(music_help(0, b, sizeof b), "FOLDER: ANDROID/DATA/IO.GITHUB.ELADERINO.JSRFENCORE/FILES/CUSTOM_TRACKS") != NULL);
    memset(g_dir, 'd', sizeof g_dir - 1);
    CHECK(strlen(music_help(0, b, sizeof b)) == sizeof b - 1);

    /* The page: songs first, one block of help, at the end. */
    CHECK(music >= 0 && !strcmp(k_pages[music].rows[0].label, "PLAY"));
    CHECK(!strcmp(k_pages[music].rows[k_pages[music].nrows - 1].label, "HOW MUSIC WORKS"));
    for (int p = 0; p < PG_COUNT; p++)
        for (int i = 0; i < k_pages[p].nrows; i++) {
            const DkRow *r = &k_pages[p].rows[i];
            CHECK(r->label && r->label[0]);
            if (r->kind == R_SECTION)           /* no empty section */
                CHECK(i + 1 < k_pages[p].nrows && (k_pages[p].rows[i + 1].kind != R_SECTION || row_find(p, "DISTRICT SOUNDTRACKS") >= 0));
            for (int j = 0; j < i; j++)         /* one row, one section, by a name */
                if (strcmp(k_pages[p].rows[j].label, r->label) == 0) {
                    fails++; printf("%s: %s is there twice\n", k_pages[p].name, r->label);
                }
        }
    /* The camera: a file from before the shared rows reads as what it meant,
     * and keeps its lines. */
    { static const struct { const char *file, *walls; int stays; } old[] = {
          { "", NULL, 0 }, { "rstick_easeback=1\n", NULL, 0 }, { "rstick_easeback=0\n", NULL, 1 },
          { "rstick_holdview=1\n", NULL, 1 }, { "rstick_easeback=0\n", "1", 0 },
          { "rstick_holdview=1\ncam_letgo=0\n", NULL, 0 }, { "cam_letgo=1\n", "1", 1 } };
      const char *path = getenv("JSRF_SETTINGS_FILE");
      const int c = page_find("CONTROLLER"), let = row_find(c, "WHEN YOU LET GO"), turn = row_find(c, "TURN THE CAMERA");
      CHECK(let >= 0 && turn >= 0);
      for (int i = 0; i < (int)(sizeof old / sizeof *old); i++) {
          FILE *f = fopen(path, "w"); fputs(old[i].file, f); fclose(f);
          g_walltest = old[i].walls; s_rcam_stays = -1;
          CHECK(k_pages[c].rows[let].get(0) == old[i].stays);
      }
      /* OFF and on again is LOOK ONLY still. */
      g_walltest = NULL;
      k_pages[c].rows[turn].set(0, 1); CHECK(nv_window_pref_rstick_camera() == 2 && k_pages[c].rows[turn].get(0) == 1);
      k_pages[c].rows[turn].set(0, 2); CHECK(nv_window_pref_rstick_camera() == 0 && !rcam_on(0));
      CHECK(nv2a_dk_menu_rstick_on_mode() == 2);
      k_pages[c].rows[turn].set(0, 0); CHECK(nv_window_pref_rstick_camera() == 1 && nv2a_dk_menu_rstick_on_mode() == 1);
      remove(path); }
    /* AIR CONTROL from the first 0.7.0 test builds reads as the three rows
     * that took its place, and CANS FROM GRIND TRICKS as RAILS. */
    { static const struct { const char *file; int steer, dash, boost, cans; } old[] = {
          { "", 0, 0, 0, 0 }, { "air_control=1\n", 4, 0, 0, 0 }, { "air_control=2\n", 4, 1, 0, 0 }, { "air_control=0\nboost_grind_cans=1\n", 0, 0, 0, 1 },
          { "air_control=2\nair_steering=100\nair_dash=0\n", 0, 0, 0, 0 }, { "air_steering=600\nboost_steering=500\nair_dash=1\nboost_grind_cans=3\n", 7, 1, 6, 3 },
          { "air_steering=260\nboost_steering=9999\nboost_grind_cans=9\n", 3, 0, 7, 0 }, { "air_steering=-5\nboost_steering=0\n", 0, 0, 0, 0 } };
      const char *path = getenv("JSRF_SETTINGS_FILE");
      const int c = page_find("CONTROLLER"), row[4] = { row_find(c, "AIR STEERING"), row_find(c, "AIR DASH"), row_find(c, "BOOST STEERING"), row_find(c, "CANS FROM TRICKS") };
      CHECK(row[0] >= 0 && row[1] >= 0 && row[2] >= 0 && row[3] >= 0);
      for (int i = 0; i < (int)(sizeof old / sizeof *old); i++) {
          FILE *f = fopen(path, "w"); fputs(old[i].file, f); fclose(f);
          s_air_steer = s_boost_steer = s_air_dash_on = s_trick_cans = -1;
          CHECK(k_pages[c].rows[row[0]].get(0) == old[i].steer); CHECK(k_pages[c].rows[row[1]].get(0) == old[i].dash);
          CHECK(k_pages[c].rows[row[2]].get(0) == old[i].boost); CHECK(k_pages[c].rows[row[3]].get(0) == old[i].cans);
      }
      /* every step is kept and read back; ORIGINAL is the game's own */
      for (int i = 0; i < STEER_STEPS; i++) {
          k_pages[c].rows[row[0]].set(0, i); k_pages[c].rows[row[2]].set(0, i); s_air_steer = s_boost_steer = -1;
          CHECK(k_pages[c].rows[row[0]].get(0) == i && k_pages[c].rows[row[2]].get(0) == i);
      }
      k_pages[c].rows[row[0]].set(0, 0); CHECK(nv_window_pref_air_steer() == 100);
      CHECK(sizeof k_steer_choices / sizeof *k_steer_choices == STEER_STEPS);
      remove(path); s_air_steer = s_boost_steer = s_air_dash_on = s_trick_cans = -1; }
    /* SHUFFLE: three choices, ORIGINAL unless the file names another, and
     * the rows that are only there for the ones that read them. */
    { static const struct { const char *file; int mode, tuned, lean; } old[] = {
          { "", 0, 0, 0 }, { "shuffle_mode=1\n", 1, 1, 1 }, { "shuffle_mode=2\n", 2, 1, 0 }, { "shuffle_mode=3\n", 0, 0, 0 }, { "shuffle_mode=-4\n", 0, 0, 0 } };
      const char *path = getenv("JSRF_SETTINGS_FILE");
      const int c = page_find("CONTROLLER"), at = row_find(c, "SHUFFLE");
      CHECK(at >= 0 && row_find(c, "SHUFFLE STEERING") == at + 1 && row_find(c, "SHUFFLE SPEED") == at + 2 && row_find(c, "SHUFFLE LEAN") == at + 3);
      for (int i = 0; i < (int)(sizeof old / sizeof *old); i++) {
          FILE *f = fopen(path, "w"); fputs(old[i].file, f); fclose(f);
          s_shuffle_mode = -1;
          CHECK(k_pages[c].rows[at].get(0) == old[i].mode && nv_window_pref_shuffle_mode() == old[i].mode);
          CHECK((k_pages[c].rows[at + 1].enabled(0) != 0) == old[i].tuned && (k_pages[c].rows[at + 2].enabled(0) != 0) == old[i].tuned);
          CHECK((k_pages[c].rows[at + 3].enabled(0) != 0) == old[i].lean);
      }
      for (int i = 0; i < 3; i++) { k_pages[c].rows[at].set(0, i); s_shuffle_mode = -1; CHECK(k_pages[c].rows[at].get(0) == i); }
      remove(path); s_shuffle_mode = -1; }
    /* The four levels: after VOLUME, 100 until moved, kept, and sent on. */
    { static const char *const name[4] = { "MUSIC VOLUME", "EFFECTS VOLUME", "CHARACTER VOLUME", "NPC VOLUME" };
      static const char *const key[4] = { "vol_music", "vol_effects", "vol_character", "vol_npc" };
      const char *path = getenv("JSRF_SETTINGS_FILE");
      const int at = row_find(music, "VOLUME");
      CHECK(at > 0);
      remove(path);
      for (int k = 0; k < 4; k++) {
          const DkRow *r = &k_pages[music].rows[at + 1 + k];
          CHECK(!strcmp(r->label, name[k]) && r->arg == k && r->nchoices == 21);
          CHECK(r->get(k) == 20);
          for (int i = 0; i <= 20; i++) {
              r->set(k, i); CHECK(g_mix[k] == i * 5); s_mix_cache[k] = -1; g_mix[k] = -1;
              CHECK(r->get(k) == i && cfg_get(key[k], -1) == i * 5 && atoi(k_vol_choices[i]) == i * 5);
          }
          r->set(k, 99); CHECK(r->get(k) == 20); r->set(k, -4); CHECK(r->get(k) == 0);
          r->set(k, 5 * (k + 1));
      }
      CHECK(cfg_get("vol_music", 0) == 25 && cfg_get("vol_effects", 0) == 50 && cfg_get("vol_character", 0) == 75 && cfg_get("vol_npc", 0) == 100 && cfg_get("vol_voice", -1) == -1 && cfg_get("volume", 100) == 100);
      { FILE *f = fopen(path, "w"); fputs("vol_music=900\nvol_effects=-20\nvol_voice=33\n", f); fclose(f); }
      s_mix_cache[0] = s_mix_cache[1] = s_mix_cache[2] = s_mix_cache[3] = -1;
      audio_seed();                             /* the menu opening: a value typed in by hand holds as it is, and the old VOICE key seeds both rows that took its place */
      CHECK(g_mix[0] == 100 && g_mix[1] == 0 && g_mix[2] == 33 && g_mix[3] == 33 && mix_get(2) == 7 && mix_get(3) == 7);
      remove(path); s_mix_cache[0] = s_mix_cache[1] = s_mix_cache[2] = s_mix_cache[3] = -1; }
    /* VOLUME itself: a set must push the value it set, live, in the
     * same step. The store was never the question (the vc251 mute:
     * cfg_set clears s_vol_cache on its way through, and the push
     * read the cache after it -- -1, which the APU clamps to 0). */
    { const int at = row_find(music, "VOLUME");
      const char *path = getenv("JSRF_SETTINGS_FILE");
      const DkRow *v = &k_pages[music].rows[at];
      CHECK(at > 0 && v->set == vol_set);
      remove(path); s_vol_cache = -1; g_vol_push = -1; g_vol_pushes = 0;
      v->set(0, 12);
      CHECK(g_vol_pushes == 1 && g_vol_push == 60);
      CHECK(v->get(0) == 12 && cfg_get("volume", -1) == 60);
      v->set(0, 20); CHECK(g_vol_push == 100);
      v->set(0, 0);  CHECK(g_vol_push == 0 && g_vol_pushes == 3);
      remove(path); s_vol_cache = -1; }
    /* CAMERA SPEED is the same shape: cfg_set clears s_cspd_cache on
     * its way through, and the push read the cache after it -- -1,
     * which the bridge clamps to its 50 minimum until the next seed. */
    { const int c = page_find("CONTROLLER"), at = row_find(c, "CAMERA SPEED");
      const DkRow *r = &k_pages[c].rows[at];
      const char *path = getenv("JSRF_SETTINGS_FILE");
      CHECK(at >= 0 && r->set == cspd_set);
      remove(path); s_cspd_cache = -1; g_cspd_push = -1; g_cspd_pushes = 0;
      r->set(0, 10);
      CHECK(g_cspd_pushes == 1 && g_cspd_push == 100);
      CHECK(r->get(0) == 10 && cfg_get("cam_speed", -1) == 100);
      r->set(0, 0);  CHECK(g_cspd_push == 50);
      r->set(0, 30); CHECK(g_cspd_push == 200 && g_cspd_pushes == 3);
      remove(path); s_cspd_cache = -1; }
    /* EVEN FRAMES: Android only, on until told otherwise, and the comparison
     * of both orders (pace_tail=ab) reads as on. */
#if defined(XBOXRECOMP_ENCORE_MENU)
    { int d = page_find("DISPLAY"), at = row_find(d, "EVEN FRAMES (RESTART)");
      CHECK(at >= 0);
      const DkRow *r = &k_pages[d].rows[at];
      unsetenv("RECOMP_PACE_TAIL");     CHECK(r->get(0) == 1);
      setenv("RECOMP_PACE_TAIL", "ab", 1); CHECK(r->get(0) == 1);
      r->set(0, 0); CHECK(r->get(0) == 0 && !strcmp(getenv("RECOMP_PACE_TAIL"), "0"));
      r->set(0, 1); CHECK(r->get(0) == 1 && !strcmp(getenv("RECOMP_PACE_TAIL"), "1")); }
#else
    CHECK(row_find(page_find("DISPLAY"), "EVEN FRAMES (RESTART)") < 0);
#endif
    /* The GRAFFITI page is in both builds (row 1584): the same rows
     * in the same order, HOW GRAFFITI WORKS last. ADD GRAFFITI is
     * the page's one Android-only row (its picker is the app's),
     * and the HOW text names it only where it is. */
    { const int g = page_find("GRAFFITI");
      static const char *const rows[] = { "DESIGN", "CHANGE GRAFFITI", "RANDOM GRAFFITI", "POOL",
          "IMPORT", "GRAFFITI IMPORT", "REMOVE", "ALLOW TAG REMOVAL", "REMOVE IMPORTED TAG",
          "HELP", "HOW GRAFFITI WORKS" };
      CHECK(g >= 0);
      for (int i = 0; i < (int)(sizeof rows / sizeof *rows); i++)
          CHECK(row_find(g, rows[i]) >= 0);
      CHECK(row_find(g, "CHANGE GRAFFITI") < row_find(g, "RANDOM GRAFFITI")
            && row_find(g, "RANDOM GRAFFITI") < row_find(g, "POOL"));
      CHECK(row_find(g, "ALLOW TAG REMOVAL") < row_find(g, "REMOVE IMPORTED TAG"));
      CHECK(row_find(g, "HOW GRAFFITI WORKS") == k_pages[g].nrows - 1);
#if defined(XBOXRECOMP_ENCORE_MENU)
      CHECK(row_find(g, "ADD GRAFFITI") >= 0);
      CHECK(strstr(graffiti_about(0, b, sizeof b), "PICK .EGT TAGS WITH ADD GRAFFITI") != NULL);
#else
      CHECK(row_find(g, "ADD GRAFFITI") < 0);
      CHECK(strstr(graffiti_about(0, b, sizeof b), "ENCORE STUDIO: COPY .EGT TAGS TO THE FOLDER BY USB.") != NULL);
      CHECK(strstr(graffiti_about(0, b, sizeof b), "ADD GRAFFITI") == NULL);
#endif
    }
#if defined(XBOXRECOMP_ENCORE_MENU)
    /* TOUCH shows the same eight, the same value behind each. */
    { static const char *const both[] = { "CAMERA FEEL", "TURN THE CAMERA", "WHEN YOU LET GO", "CAMERA SPEED", "INVERT LEFT AND RIGHT", "INVERT UP AND DOWN",
        "KEEP OUT OF WALLS (EXPERIMENTAL)", "GRAFFITI CAMERA" };
      for (int i = 0; i < 8; i++) {
          const int a = row_find(PG_CONTROLLER, both[i]), t = row_find(PG_TOUCH, both[i]);
          CHECK(a >= 0 && t >= 0 && k_pages[PG_CONTROLLER].rows[a].set == k_pages[PG_TOUCH].rows[t].set
                && k_pages[PG_CONTROLLER].rows[a].get == k_pages[PG_TOUCH].rows[t].get);
      } }
    /* HOW GRAFFITI WORKS: whole, at the end of its page, the folder last. */
    { const char *h = graffiti_about(0, b, sizeof b), *f = strstr(h, "FOLDER: ");
      CHECK(strlen(h) < sizeof b - 1 && f && !strcmp(f, "FOLDER: ANDROID/DATA/IO.GITHUB.ELADERINO.JSRFENCORE/FILES/GRAFFITI_IMPORT"));
      CHECK(row_find(PG_GRAFFITI, "HOW GRAFFITI WORKS") == k_pages[PG_GRAFFITI].nrows - 1); }
    /* What Android leaves out is matched by name: every name is still a row's. */
    for (int k = 0; k < (int)(sizeof k_android_skip_rows / sizeof *k_android_skip_rows); k++) {
        int hit = 0;
        for (int p = 0; p < PG_COUNT; p++) hit |= row_find(p, k_android_skip_rows[k]) >= 0;
        if (!hit) { fails++; printf("no row is called %s\n", k_android_skip_rows[k]); }
    }
    for (int k = 0; k < (int)(sizeof k_android_skip_sections / sizeof *k_android_skip_sections); k++) {
        int hit = 0;
        for (int p = 0; p < PG_COUNT; p++) hit |= row_find(p, k_android_skip_sections[k]) >= 0;
        if (!hit) { fails++; printf("no section is called %s\n", k_android_skip_sections[k]); }
    }
#endif
    /* PRESETS: the header's table is written exactly, and the DISPLAY
     * rows write it through the real setters. */
    for (int p = 0; p < PRESET_COUNT; p++) {
        g_rec_n = 0;
        CHECK(preset_apply(p, rec_fn, NULL) == PSET_COUNT);
        CHECK(g_rec_n == PSET_COUNT);
        for (int i = 0; i < PSET_COUNT; i++)
            CHECK(g_rec_id[i] == i && g_rec_val[i] == k_preset_table[p][i]);
    }
    g_rec_n = 0;
    CHECK(preset_apply(PRESET_COUNT, rec_fn, NULL) == -1 && g_rec_n == 0);
    CHECK(preset_apply(-1, rec_fn, NULL) == -1 && g_rec_n == 0);
    { const int d = page_find("DISPLAY");
      const int perf = row_find(d, "PERFORMANCE"), bal = row_find(d, "BALANCED"),
                qual = row_find(d, "QUALITY");
      const int fps_before = fpscap_get(0);
      CHECK(perf >= 0 && bal >= 0 && qual >= 0);
      CHECK(k_pages[d].rows[perf].kind == R_BUTTON && k_pages[d].rows[perf].run == preset_run);
      k_pages[d].rows[perf].run(k_pages[d].rows[perf].arg);
#if defined(XBOXRECOMP_ENCORE_MENU)
      CHECK(gscale_get(0) == 0);
      CHECK(ganiso_get(0) == 1);
#else
      CHECK(scale_get(0) == 2);
      CHECK(aniso_get(0) == 1);
#endif
      CHECK(postaa_get(0) == 0 && postsharp_get(0) == 0 && pdepth_get(0) == 0);
      CHECK(gpubudget_get(0) == 1 && switch_get(&k_sw[SW_FASTGPU]) == 1);
      CHECK(fpscap_get(0) == fps_before);   /* nothing outside the table moved */
      k_pages[d].rows[qual].run(k_pages[d].rows[qual].arg);
#if defined(XBOXRECOMP_ENCORE_MENU)
      CHECK(gscale_get(0) == 3);
      CHECK(ganiso_get(0) == 4);
#else
      CHECK(scale_get(0) == 1);
      CHECK(aniso_get(0) == 4);
#endif
      CHECK(postaa_get(0) == 1 && postsharp_get(0) == 2 && pdepth_get(0) == 1);
      CHECK(gpubudget_get(0) == 4 && switch_get(&k_sw[SW_FASTGPU]) == 1);
      k_pages[d].rows[bal].run(k_pages[d].rows[bal].arg);
#if defined(XBOXRECOMP_ENCORE_MENU)
      CHECK(gscale_get(0) == 1);
      CHECK(ganiso_get(0) == 2);
#else
      CHECK(scale_get(0) == 0);
      CHECK(aniso_get(0) == 2);
#endif
      CHECK(postaa_get(0) == 1 && postsharp_get(0) == 1 && pdepth_get(0) == 0);
      CHECK(gpubudget_get(0) == 2);
    }
    /* the full screens: Encore's unless the player says otherwise, and never with Classic (which this build is) */
    { static const struct { const char *row, *key; int (*get)(intptr_t), (*on)(void); } page[5] = {
          { "LOADING SCREEN", "loading_screen", pgload_get, dk_menu_page_loading },
          { "MISSION BRIEFING", "briefing_screen", pgbrief_get, dk_menu_page_brief },
          { "GARAGE MENU", "garage_screen", pggarage_get, dk_menu_page_garage },
          { "PAUSE SCREEN", "pause_screen", pgpause_get, dk_menu_page_pause },
          { "SPLIT SCREEN HUD", "split_hud", splithud_get, dk_menu_split_hud } };
      int k, at, d;
      for (k = 0; k < 5; k++) {
          for (d = 0, at = -1; at < 0 && d < (int)(sizeof k_pages / sizeof k_pages[0]); d++) at = row_find(d, page[k].row);
          CHECK(at >= 0);
          CHECK(cfg_get(page[k].key, -7) == -7 && page[k].get(0) == 1);     /* nothing kept until it is changed */
          cfg_set(page[k].key, 0); CHECK(page[k].get(0) == 0);
          cfg_set(page[k].key, 1); CHECK(page[k].get(0) == 1);
          CHECK(hudstyle_get(0) == 0 && page[k].on() == 0);
      }
      /* two players side by side unless the player says otherwise, whatever the HUD */
      for (d = 0, at = -1; at < 0 && d < (int)(sizeof k_pages / sizeof k_pages[0]); d++) at = row_find(d, "SPLIT SCREEN LAYOUT");
      CHECK(at >= 0);
      CHECK(cfg_get("split_layout", -7) == -7 && stacked_get(0) == 0 && !dk_menu_split_stacked());
      stacked_set(0, 1); CHECK(stacked_get(0) == 1 && dk_menu_split_stacked() && cfg_get("split_layout", -7) == 1);
      cfg_set("split_layout", 7); CHECK(!dk_menu_split_stacked());
      stacked_set(0, 0); CHECK(!dk_menu_split_stacked());
    }
    printf("menu_pages %s: %d checks, %d failed\n", argc > 1 ? argv[1] : "", checks, fails);
    return fails != 0;
}
