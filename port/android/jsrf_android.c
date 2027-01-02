/*
 * jsrf_android.c -- the engine inside the Android app.
 *
 * SDL's Java side (launcher/android: JsrfActivity, an SDLActivity) loads
 * libmain.so and calls its SDL_main (main.c), which comes here with
 *   argv[1]  the game folder (default.xbe and Media/), in the app's storage
 *   argv[2]  the app's own folder (getExternalFilesDir): Logs/, the settings,
 *            save/ (the cache and the disk images; the game's saves are in the
 *            game folder, under UDATA, as on every platform)
 *   argv[3]  its cache folder, for temporary files
 *
 * What the Linux launcher and the iPhone app do before the engine starts is
 * done here: the environment (as the library is loaded), the log
 * (Logs/last-run.log, the one before kept as previous-run.log), the folders.
 * Then host_main runs on a thread with a 16 MB stack -- SDL's own is a Java
 * thread's.
 *
 * The setup screen (SetupActivity) unpacks a disc image through
 * nativeProbe / nativeUnpack below, over port/ios/xiso.c.
 */
#include <jni.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>
#include <errno.h>
#include <sys/stat.h>
#include <time.h>
#include <android/log.h>
#include "xiso.h"
#include "../xbe_check.h"
#include "../menu_dpad.h"
#include "../save_backup.h"
#include "../safe_write.h"   /* D6 rework: boot-time .bak restore (row 900 (b)) */
#include "../../src/platform/encore_env.h" /* item 15: freeze before the engine thread */

#ifndef JSRF_VERSION
#define JSRF_VERSION "dev"
#endif

/* The menu's Info page and the debug server name the build by this, as
 * port/switch/jsrf_switch.c does on the Switch. */
const char *recomp_version(void);
const char *recomp_version(void) { return JSRF_VERSION; }

#define TAG "JSRF"

static void mkdir_p(const char *path)
{
    char buf[1024];
    char *p;
    snprintf(buf, sizeof buf, "%s", path);
    for (p = buf + 1; *p; p++)
        if (*p == '/') { *p = 0; mkdir(buf, 0755); *p = '/'; }
    mkdir(buf, 0755);
}

/* The custom tracks folder (the menu's Music page, PLAY A CUSTOM TRACK),
 * made at start beside the settings with a note of what belongs there, as
 * the Switch launcher does on the card. Written once: a folder the player
 * has taken over is left alone. port/recomp_manual.c finds the folder from
 * JSRF_SETTINGS_FILE (recomp_custom_tracks_dir). */
static void custom_tracks_folder(const char *data)
{
    char dir[1024], path[1100];
    FILE *f;
    snprintf(dir, sizeof dir, "%s/custom_tracks", data);
    mkdir_p(dir);
    snprintf(path, sizeof path, "%s/README.txt", dir);
    f = fopen(path, "r");
    if (f) { fclose(f); return; }
    f = fopen(path, "w");
    if (!f) return;
    fputs(
"Custom tracks for JSRF Encore\n"
"\n"
"Put .adx files in this folder. They show up in the menu, under\n"
"Music, in the CUSTOM TRACKS section, the next time you open it.\n"
"This folder is Android/data/io.github.eladerino.jsrfencore/files/\n"
"custom_tracks on the phone's storage. The game's menu can copy files\n"
"in for you (MUSIC, then ADD CUSTOM TRACKS), and a computer reaches the\n"
"folder over USB.\n"
"\n"
"Only real CRI ADX files work. The game decodes ADX itself, so an\n"
"MP3 renamed to .adx will not play, and can raise the game's disc\n"
"error. Convert your audio to ADX first. VGAudio (the VGAudioCli\n"
"command line tool) encodes ADX and can write loop points.\n"
"\n"
"Loops come from the file itself, so set the loop when you convert;\n"
"looping the whole track is the usual choice. Match the game's own\n"
"files: 44.1 kHz, stereo, unencrypted.\n"
"\n"
"A pick plays through the game's own music changer, riding on the\n"
"SET 01A stream, and lasts until the game changes the music itself.\n"
"\n"
"The name on the Deck HUD's tape is the one you gave the track (MUSIC,\n"
"then NAME CUSTOM TRACKS). It is kept beside the track in a text file of\n"
"the same name, song.txt for song.adx: the title on the first line, the\n"
"artist on the second. Without one it is the title Encore Studio gave\n"
"the track, or else the file name exactly as it is.\n",
        f);
    fclose(f);
}

/* The mods folder (src/kernel/kernel_mods.c), the game folder's sibling, so
 * files/mods beside files/game. Made at start with a note, written once, as
 * the Switch launcher does on the card. The kernel reads the packs at path
 * init, after this, so a folder made here is seen on the same launch. */
static void mods_folder(const char *data)
{
    char dir[1024], path[1100];
    FILE *f;
    snprintf(dir, sizeof dir, "%s/mods", data);
    mkdir_p(dir);
    snprintf(path, sizeof path, "%s/README.txt", dir);
    f = fopen(path, "r");
    if (f) { fclose(f); return; }
    f = fopen(path, "w");
    if (!f) return;
    fputs(
"Mods for JSRF Encore\n"
"\n"
"This folder is Android/data/io.github.eladerino.jsrfencore/files/mods\n"
"on the phone's storage. A computer reaches it over USB.\n"
"\n"
"Each folder in here is one mod pack. Inside a pack, lay files out\n"
"the way the game folder is laid out, for example:\n"
"\n"
"  mods/My Graffiti/Media/Mark/TEX/grf_0_1.prs\n"
"\n"
"When the game reads a file, a pack's copy is read instead. The game\n"
"folder is never changed, and a pack's files are only ever read.\n"
"\n"
"Packs are read when the game starts. To turn a pack off, move its\n"
"folder out of mods and start the game again. Delete the whole mods\n"
"folder to go back to the stock game.\n"
"\n"
"When two packs have the same file, the pack whose name comes later\n"
"in the alphabet wins. Folders and files whose names start with a dot\n"
"are skipped. The run log lists every file a pack replaces, in lines\n"
"that start with [MODS].\n",
        f);
    fclose(f);
}

/* Lines from the Java side (JsrfActivity: which input devices it counts as
 * controllers). They come before the log is open -- the activity starts
 * before the engine -- so they wait here until jlog_start prints them. */
static pthread_mutex_t g_jlog_mu = PTHREAD_MUTEX_INITIALIZER;
static char g_jlog[4096];
static int  g_log_open;

/* Logs/last-run.log, the one before it kept as previous-run.log. Both
 * streams append to the same file, unbuffered. The two paths are kept:
 * the menu's EXPORT LOGS row shares exactly these files. */
static char g_log_last[1100], g_log_prev[1100];

static void open_log(const char *data)
{
    char logs[1024], last[1100], prev[1100];
    FILE *f;
    snprintf(logs, sizeof logs, "%s/Logs", data);
    mkdir_p(logs);
    snprintf(last, sizeof last, "%s/last-run.log", logs);
    snprintf(prev, sizeof prev, "%s/previous-run.log", logs);
    snprintf(g_log_last, sizeof g_log_last, "%s", last);
    snprintf(g_log_prev, sizeof g_log_prev, "%s", prev);
    rename(last, prev);
    if ((f = fopen(last, "w")) != NULL) fclose(f);
    if (!freopen(last, "a", stdout) || !freopen(last, "a", stderr))
        __android_log_print(ANDROID_LOG_ERROR, TAG, "cannot open %s: %s", last, strerror(errno));
    setvbuf(stdout, NULL, _IONBF, 0);
    setvbuf(stderr, NULL, _IONBF, 0);
}

/* From here on the Java side's lines go straight into the log; the ones that
 * waited go in now -- after the version line, which stays the log's first. */
static void jlog_start(void)
{
    pthread_mutex_lock(&g_jlog_mu);
    g_log_open = 1;
    fputs(g_jlog, stderr);
    g_jlog[0] = 0;
    pthread_mutex_unlock(&g_jlog_mu);
}

/* key=value lines (the file the engine's F9/F10 keys write to as well). */
static int cfg_get_int(const char *file, const char *key, int def)
{
    char line[512];
    size_t kl = strlen(key);
    int v = def;
    FILE *f = fopen(file, "r");
    if (!f) return def;
    while (fgets(line, sizeof line, f))
        if (!strncmp(line, key, kl) && line[kl] == '=') v = atoi(line + kl + 1);
    fclose(f);
    return v;
}

/* The same settings as the Linux and Windows launchers'; full screen always.
 * Then SDL's: Back is the game's (the Xbox Back button, nv2a_gl.c) rather than
 * a way out of it, the phone's motion sensor is not a controller, and neither
 * is a device without a stick or a d-pad. Phones list some of their own parts
 * as gamepads -- the fingerprint reader's or the side buttons' device declares
 * gamepad buttons -- and SDL took one for a controller: it was opened first,
 * into player 1's place, and a real controller paired after it went into
 * player 2's, which the game does not read. SDL_TV_REMOTE_AS_JOYSTICK=0 is
 * SDL's own rule for this (fewer than two axes and no hat: not a joystick). */
static const char *const k_env[][2] = {
    { "RECOMP_USB", "1" }, { "RECOMP_GL", "1" }, { "RECOMP_PB_EXEC", "1" },
    { "RECOMP_VBLANK", "1" }, { "RECOMP_AC97_READY_NOTRAP", "1" },
    { "RECOMP_TRACE_BUDGET", "0" }, { "RECOMP_GL_READBACK", "0" }, { "RECOMP_FPS", "60" },
    { "RECOMP_ABI_RESTORE", "1" }, { "RECOMP_LOCK_IDLE", "1" },
    { "RECOMP_GL_CURTAIN", "skip" }, { "RECOMP_MUTE", "0" }, { "RECOMP_WINDOW", "1" },
    { "RECOMP_FULLSCREEN", "1" },
    { "SDL_ANDROID_TRAP_BACK_BUTTON", "1" }, { "SDL_ACCELEROMETER_AS_JOYSTICK", "0" },
    { "SDL_TV_REMOTE_AS_JOYSTICK", "0" },
    /* EVEN FRAMES on the Display page (nv2a_gl.c): the window drawn before a
     * frame's wait, and each frame shown at a refresh of its own. The row
     * writes pace_tail; pace_show does nothing without it. */
    { "RECOMP_PACE_TAIL", "1" }, { "RECOMP_PACE_SHOW", "1" },
    /* Small draws by the ring (nv2a_gfx_gl.c), from 90 seconds in. small_draws=0
     * in options.txt turns it off. */
    { "RECOMP_GL_SMALL_RING", "1" },
};

/* Set when the library is loaded, before the runtime's own constructors run
 * (priority 101 comes first): some of them read these, and on a computer the
 * launcher has set them before the engine starts. Anything already set wins. */
__attribute__((constructor(101))) static void android_env(void)
{
    size_t i;
    for (i = 0; i < sizeof k_env / sizeof k_env[0]; i++)
        setenv(k_env[i][0], k_env[i][1], 0);
}

/* options.txt, the file beside the settings file. The Encore menu writes it
 * for every choice that takes hold at the next start (and for some that act
 * at once, so the next start keeps them); the Switch launcher reads it back
 * at boot, and up to 0.2.4 nothing here did, so those choices fell back to
 * their defaults each time the app started. Same format as the Switch's:
 * friendly names, '#' for a comment, raw RECOMP_ and JSRF_ lines passed
 * through. scale is not read here: on Android it lives in the settings file
 * (the RENDER SCALE row writes it there). Read in nv_android_main, before
 * the engine starts, so it wins over k_env's defaults. */
static const struct { const char *name, *var; int presence; } k_opts[] = {
    { "widescreen",      "RECOMP_WIDESCREEN",      0 },
    { "stretch",         "JSRF_WIDE_STRETCH",      0 },
    { "aniso",           "RECOMP_GL_ANISO",        0 },
    { "fps",             "RECOMP_FPS",             0 },
    { "mute",            "RECOMP_MUTE",            0 },
    { "profile",         "RECOMP_GL_PROFILE",      1 },
    { "sample",          "JSRF_SAMPLE",            0 },
    { "log_direct",      "JSRF_LOG_DIRECT",        0 },
    { "log",             "JSRF_LOG",               0 },
    { "fast_gpu",        "RECOMP_NV2A_FLUSH_ACK",  0 },
    { "nintendo_layout", "RECOMP_NINTENDO_LAYOUT", 0 },
    { "show_fps",        "RECOMP_SHOW_FPS",        0 },
    { "show_fps_ms",     "RECOMP_DK_FPS_MS",       0 },
    { "show_fps_drw",    "RECOMP_DK_FPS_DRW",      0 },
    { "pace_tail",       "RECOMP_PACE_TAIL",       0 },
    { "small_draws",     "RECOMP_GL_SMALL_RING",   0 },
    { "pace_show",       "RECOMP_PACE_SHOW",       0 },
    { "pace_meter",      "RECOMP_PACE_METER",      0 },
    { "save_backups",    "JSRF_SAVE_BACKUPS",      0 },
    { "adx_lock",        "JSRF_ADX_LOCK",          0 },
    { "grfi_random",     "RECOMP_GRFI_RANDOM",     0 },
    { "grfi_remove",     "RECOMP_GRFI_REMOVE",     0 },
    { "dkserver",        "JSRF_DKSERVER",          0 },
};

/* The one-shot reseed for the graffiti switch the wiring fix gave
 * an overlay slot and a k_opts entry. Before the fix, a flip of
 * RANDOM GRAFFITI wrote the opposite of the row's displayed
 * (default) value into this file, deterministically, so a
 * grfi_random line written before the fix says nothing about what
 * the player chose -- and honouring it, now that the boot leg
 * works, would arm the file's value while the row still shows the
 * default. So the first start under the fixed wiring ignores that
 * key's lines in this file, in either spelling: the variable stays
 * unset, the row and the engine read the default (RANDOM GRAFFITI
 * off), and the marker line below is left in the file so it
 * happens exactly once. Lines written after that were written by
 * the working switch and mean what they say. (The reseed covered
 * KEEP TAGS too, until the per-spot keep was removed on Dec 27; a
 * stored grfi_keep_tags line is simply no longer read.)
 * The Switch launcher carries the same reseed in its own copy. */
static int grfi_reseed_key(const char *k)
{
    return !strcasecmp(k, "grfi_random")
        || !strcasecmp(k, "RECOMP_GRFI_RANDOM");
}

#define GRFI_RESEED_MARK "# grfi-reseed:"
static const char k_grfi_reseed_note[] =
    "# grfi-reseed: 1 -- RANDOM GRAFFITI lines written\n"
    "# before the switch-wiring fix did not mean what they said (the\n"
    "# row showed its default while the file took the opposite),\n"
    "# so the fixed build ignored them once and reseeded the row\n"
    "# from its default. Lines from here on mean what they say.\n";

static void read_options(const char *data)
{
    char path[1024], line[512], seen[1024];
    size_t i, n = 0;
    FILE *f;

    snprintf(path, sizeof path, "%s/options.txt", data);
    f = fopen(path, "r");
    if (!f) {
        fprintf(stderr, "[ANDROID] options.txt: none yet\n");
        return;
    }
    int reseed = 1;
    while (fgets(line, sizeof line, f)) {
        char *k = line;
        if (!memcmp(k, "\xEF\xBB\xBF", 3)) k += 3;
        while (*k == ' ' || *k == '\t') k++;
        if (!strncmp(k, GRFI_RESEED_MARK, sizeof GRFI_RESEED_MARK - 1)) { reseed = 0; break; }
    }
    rewind(f);
    seen[0] = 0;
    while (fgets(line, sizeof line, f)) {
        char *k = line, *eq, *v, *end;
        const char *what = NULL;
        if (!memcmp(k, "\xEF\xBB\xBF", 3)) k += 3;   /* a UTF-8 mark */
        while (*k == ' ' || *k == '\t') k++;
        eq = strchr(k, '=');
        if (*k == '#' || !eq || eq == k) continue;
        for (end = eq; end > k && (end[-1] == ' ' || end[-1] == '\t'); end--) ;
        *end = 0;
        v = eq + 1;
        while (*v == ' ' || *v == '\t') v++;
        end = v + strcspn(v, "\r\n#");
        while (end > v && (end[-1] == ' ' || end[-1] == '\t')) end--;
        *end = 0;
        if (!strcasecmp(k, "scale")) continue;        /* the settings file's */
        if (reseed && grfi_reseed_key(k)) continue;   /* the reseed, above */
        for (i = 0; i < sizeof k_opts / sizeof k_opts[0]; i++)
            if (!strcasecmp(k, k_opts[i].name)) break;
        if (i < sizeof k_opts / sizeof k_opts[0]) {
            if (k_opts[i].presence && (!*v || !strcmp(v, "0"))) unsetenv(k_opts[i].var);
            else setenv(k_opts[i].var, v, 1);
            what = k;
        } else if (!strncmp(k, "RECOMP_", 7) || !strncmp(k, "JSRF_", 5)) {
            if (!*v) unsetenv(k);
            else setenv(k, v, 1);
            what = k;
        }
        if (what && n + strlen(what) + strlen(v) + 3 < sizeof seen)
            n += (size_t)snprintf(seen + n, sizeof seen - n, " %s=%s", what, v);
    }
    fclose(f);
    fprintf(stderr, "[ANDROID] options.txt:%s\n", seen[0] ? seen : " (nothing set)");
    if (reseed) {
        FILE *a;
        unsetenv("RECOMP_GRFI_RANDOM");
        a = fopen(path, "a");
        if (a) { fputs(k_grfi_reseed_note, a); fclose(a); }
        fprintf(stderr, "[ENV] grfi_random: options.txt lines from "
                        "before the switch-wiring fix ignored once; row reseeded "
                        "from its default (RANDOM GRAFFITI off)\n");
    }
}

struct host_call { int (*host)(void); int rc; };

static void *host_thread(void *p)
{
    struct host_call *c = (struct host_call *)p;
    c->rc = c->host();
    return NULL;
}

int nv_android_main(int argc, char **argv, int (*host)(void));
int nv_android_main(int argc, char **argv, int (*host)(void))
{
    const char *game  = argc > 1 ? argv[1] : NULL;
    const char *data  = argc > 2 ? argv[2] : NULL;
    const char *cache = argc > 3 ? argv[3] : NULL;
    char save[1024], cfg[1024], scale[8];
    struct host_call call;
    pthread_attr_t a;
    pthread_t t;

    if (!game || !data) {
        __android_log_print(ANDROID_LOG_ERROR, TAG, "started without the game and data folders");
        return 1;
    }
    open_log(data);
    snprintf(save, sizeof save, "%s/save", data);
    snprintf(cfg, sizeof cfg, "%s/settings", data);
    /* D6 rework, row 900 (b), moved on Review 3 (row 1114): one
     * startup step restores a missing settings file, options.txt or
     * graffiti ledger from its .bak, and it runs before this
     * launcher's first settings read (the scale read below), so
     * every reader benefits. A no-op when the files are there. */
    { char opt[1024], led[1024];
      const char *le = getenv("JSRF_GRAFFITI_LEDGER");
      snprintf(opt, sizeof opt, "%s/options.txt", data);
      if (le && *le) snprintf(led, sizeof led, "%s", le);
      else snprintf(led, sizeof led, "%s/graffiti_ledger.txt", data);
      safe_restore_missing(cfg); safe_restore_missing(opt);
      safe_restore_missing(led); }
    mkdir_p(save);
    custom_tracks_folder(data);
    mods_folder(data);
    { int s = cfg_get_int(cfg, "scale", 2);
      snprintf(scale, sizeof scale, "%d", s >= 1 && s <= 4 ? s : 2);
      setenv("RECOMP_GL_SCALE", scale, 0); }
    setenv("JSRF_GAME_DIR", game, 1);
    setenv("JSRF_SAVE_DIR", save, 1);
    setenv("JSRF_SETTINGS_FILE", cfg, 1);
    if (cache) setenv("TMPDIR", cache, 1);
    if (chdir(game) != 0)
        fprintf(stderr, "[ANDROID] cannot enter %s: %s\n", game, strerror(errno));
    fprintf(stderr, "[ANDROID] JSRF Encore %s\n[ANDROID] game: %s\n[ANDROID] data: %s\n",
            JSRF_VERSION, game, data);
    read_options(data);
    /* Launch-time save backups (port/save_backup.h): the Switch boot
     * snapshot's Android port. After the log is open and options.txt
     * is read, before the engine thread exists, so the files are the
     * ones the last run left -- the setup screen has finished with
     * them and the game has not touched them yet. Every launch comes
     * through here, the setup screen's already-set-up fast path
     * included, so every launch is covered. save_backups=0 in
     * options.txt turns it off (read_options maps it to
     * JSRF_SAVE_BACKUPS, as the Switch launcher's table does). One
     * log line; the result never steers the boot. */
    { const char *e = getenv("JSRF_SAVE_BACKUPS");
      if (!e || strcmp(e, "0")) {
          char stamp[24], report[320];
          time_t now = time(NULL);
          struct tm tmv;
          gmtime_r(&now, &tmv);
          strftime(stamp, sizeof stamp, "%Y%m%d-%H%M%S", &tmv);
          save_backup_run(data, stamp, 5, report, sizeof report);
          fprintf(stderr, "[SAVEBAK] %s\n", report);
      } }
    jlog_start();

    call.host = host;
    call.rc = 1;
    encore_env_freeze();   /* item 15: all startup exports are in, before the engine thread */
    pthread_attr_init(&a);
    pthread_attr_setstacksize(&a, 16u << 20);
    if (pthread_create(&t, &a, host_thread, &call) != 0) {
        fprintf(stderr, "[ANDROID] no thread for the engine\n");
        pthread_attr_destroy(&a);
        return 1;
    }
    pthread_attr_destroy(&a);
    pthread_join(t, NULL);
    fprintf(stderr, "[ANDROID] the engine returned %d\n", call.rc);
    return call.rc;
}

/* ---- the on-screen controls (JsrfActivity's TouchPadView) ---------------- */

/* What the controls hold: the keyboard's bits (Start, Back, and the d-pad
 * the stick gives, which menus read), the buttons as analog values (A B X Y
 * Black White LT RT), the stick, and whether the controls are showing. */
static volatile unsigned short g_touch_buttons;
static volatile unsigned char  g_touch_analog[8];
static volatile short g_touch_x, g_touch_y;
static volatile int   g_touch_stick, g_touch_shown;

JNIEXPORT void JNICALL
Java_io_github_eladerino_jsrfencore_JsrfActivity_nativeTouch(JNIEnv *env, jclass cls, jint buttons,
                                                       jint analog, jint x, jint y,
                                                       jboolean stick, jboolean shown)
{
    int i;
    (void)env; (void)cls;
    for (i = 0; i < 8; i++) g_touch_analog[i] = ((analog >> i) & 1) ? 255 : 0;
    g_touch_x = (short)x;
    g_touch_y = (short)y;
    g_touch_stick = stick ? 1 : 0;
    g_touch_buttons = (unsigned short)buttons;
    g_touch_shown = shown ? 1 : 0;
}

/* ---- dpad steps while one of the game's own list menus is up ------------
 *
 * port/menu_dpad.h has the reasoning and the machine. The detection is
 * recomp_manual.c's: it stamps the menu handlers it already wraps and
 * answers here through a weak hook (declared weak, not defined, as
 * encore_menu_touch below is -- a build without it reads "no menu").
 * While a menu counts as open, the buttons below lose the d-pad bits the
 * Java side derives from the stick and gain this machine's steps, and
 * nv_window_touch_stick reports no stick, so the guest menu is driven by
 * steps alone. The moment no menu is open, both functions are exactly
 * what they were: the machine is reset and the stick is the stick.
 * RECOMP_MENU_DPAD=0 turns the whole thing off. */
int xbox_guest_list_menu_open(void) __attribute__((weak));

static uint32_t menu_dpad_now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint32_t)((uint64_t)ts.tv_sec * 1000u + (uint64_t)ts.tv_nsec / 1000000u);
}

static int menu_dpad_active(void)
{
    static int off = -1;
    if (off < 0) {
        const char *e = getenv("RECOMP_MENU_DPAD");
        off = (e && e[0] == '0') ? 1 : 0;
    }
    if (off) return 0;
    return xbox_guest_list_menu_open && xbox_guest_list_menu_open();
}

/* Merged in by nv2a_gl.c's nv_window_keys; 1 while the controls show. */
int nv_touch_keys(unsigned short *buttons, unsigned char *analog);
int nv_touch_keys(unsigned short *buttons, unsigned char *analog)
{
    static menu_dpad steps;
    static int was_open;
    int i, any = g_touch_shown || g_touch_buttons;
    int open = menu_dpad_active();
    *buttons = g_touch_buttons;
    if (open) {
        unsigned bits = menu_dpad_poll(&steps,
                                       g_touch_stick ? g_touch_x : 0,
                                       g_touch_stick ? g_touch_y : 0,
                                       menu_dpad_now_ms(), 1);
        *buttons = (unsigned short)((*buttons & ~MENU_DPAD_ALL) | bits);
    } else {
        menu_dpad_poll(&steps, 0, 0, 0, 0);   /* reset while shut */
    }
    if (open != was_open) {
        static int log = -1;
        if (log < 0) log = getenv("RECOMP_MENU_DPAD_LOG") ? 1 : 0;
        if (log) fprintf(stderr, "[DPADMENU] a list menu is %s: the on-screen stick %s\n",
                         open ? "up" : "shut", open ? "steps the d-pad" : "is a stick again");
        was_open = open;
    }
    for (i = 0; i < 8; i++) {
        analog[i] = g_touch_analog[i];
        if (analog[i]) any = 1;
    }
    return any;
}

/* xinput_device.c: the on-screen stick moves the left stick, while a thumb
 * is on it (this replaces its weak "none"). While a list menu is up it
 * reports no stick at all: the menu is stepped by nv_touch_keys' d-pad
 * bits, and an analog feed alongside would move the cursor a second way. */
int nv_window_touch_stick(short *x, short *y);
int nv_window_touch_stick(short *x, short *y)
{
    if (menu_dpad_active()) return 0;
    if (!g_touch_stick) return 0;
    *x = g_touch_x;
    *y = g_touch_y;
    return 1;
}

/* The touch camera (TouchPadView, the TOUCH CAMERA setting).
 *
 * Swipe: the look finger's drag, already turned into radians by the Java
 * side, adds up here until the camera takes it (recomp_manual.c's
 * nv_window_touch_look, once a frame). A double tap asks for the view
 * straight behind. Stick: a right stick under the look finger, as the left
 * one (xinput_device.c's nv_window_touch_rstick). */
static pthread_mutex_t g_look_lock = PTHREAD_MUTEX_INITIALIZER;
static float g_look_yaw, g_look_pitch;
static int   g_look_flags;
static volatile short g_rstick_x, g_rstick_y;
static volatile int   g_rstick_on;

JNIEXPORT void JNICALL
Java_io_github_eladerino_jsrfencore_JsrfActivity_nativeTouchLook(JNIEnv *env, jclass cls,
                                                                 jfloat dyaw, jfloat dpitch,
                                                                 jboolean recentre)
{
    (void)env; (void)cls;
    pthread_mutex_lock(&g_look_lock);
    if (recentre) {
        g_look_yaw = g_look_pitch = 0.0f;
        g_look_flags = 2;
    } else if (dyaw != 0.0f || dpitch != 0.0f) {
        g_look_yaw += dyaw;
        g_look_pitch += dpitch;
        g_look_flags |= 1;
    }
    pthread_mutex_unlock(&g_look_lock);
}

int nv_window_touch_look(float *dyaw, float *dpitch);
int nv_window_touch_look(float *dyaw, float *dpitch)
{
    int f;
    pthread_mutex_lock(&g_look_lock);
    f = g_look_flags;
    *dyaw = g_look_yaw;
    *dpitch = g_look_pitch;
    g_look_yaw = g_look_pitch = 0.0f;
    g_look_flags = 0;
    pthread_mutex_unlock(&g_look_lock);
    return f;
}

JNIEXPORT void JNICALL
Java_io_github_eladerino_jsrfencore_JsrfActivity_nativeTouchRstick(JNIEnv *env, jclass cls,
                                                                   jint x, jint y, jboolean on)
{
    (void)env; (void)cls;
    g_rstick_x = (short)x;
    g_rstick_y = (short)y;
    g_rstick_on = on ? 1 : 0;
}

int nv_window_touch_rstick(short *x, short *y);
int nv_window_touch_rstick(short *x, short *y)
{
    if (!g_rstick_on) return 0;
    *x = g_rstick_x;
    *y = g_rstick_y;
    return 1;
}

/* The settings: widescreen now (by the window's thread, as F10 does it). */
int  nv2a_widescreen(void);
void nv_window_request_widescreen(int on);

JNIEXPORT jboolean JNICALL
Java_io_github_eladerino_jsrfencore_JsrfActivity_nativeWidescreen(JNIEnv *env, jclass cls)
{
    (void)env; (void)cls;
    return nv2a_widescreen() ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT void JNICALL
Java_io_github_eladerino_jsrfencore_JsrfActivity_nativeSetWidescreen(JNIEnv *env, jclass cls, jboolean on)
{
    (void)env; (void)cls;
    nv_window_request_widescreen(on ? 1 : 0);
}

/* The camera on the right stick (port/recomp_manual.c), as F7 switches it. */
int  nv_window_pref_rstick_camera(void);
void nv_window_request_rstick_camera(int on);
int  nv2a_dk_menu_rstick_on_mode(void) __attribute__((weak));   /* the Encore menu's */

JNIEXPORT jboolean JNICALL
Java_io_github_eladerino_jsrfencore_JsrfActivity_nativeRstickCamera(JNIEnv *env, jclass cls)
{
    (void)env; (void)cls;
    return nv_window_pref_rstick_camera() ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT void JNICALL
Java_io_github_eladerino_jsrfencore_JsrfActivity_nativeSetRstickCamera(JNIEnv *env, jclass cls, jboolean on)
{
    (void)env; (void)cls;
    /* On again is what it was: LOOK ONLY stays LOOK ONLY. */
    nv_window_request_rstick_camera(!on ? 0 : nv2a_dk_menu_rstick_on_mode ? nv2a_dk_menu_rstick_on_mode() : 1);
}

/* The Encore menu (src/nv2a_dk/gl): opened by the on-screen gear, and
 * while it is open the activity hands it every finger, as fractions of
 * the view (0..1), instead of the pad. Weak, so a build without the
 * menu still links and the gear falls back to the app's own settings. */
int  xbox_MenuIsOpen(void) __attribute__((weak));
void encore_menu_request_open(int on) __attribute__((weak));
void encore_menu_touch(float fx, float fy, int down) __attribute__((weak));

JNIEXPORT jboolean JNICALL
Java_io_github_eladerino_jsrfencore_JsrfActivity_nativeHasMenu(JNIEnv *env, jclass cls)
{
    (void)env; (void)cls;
    return encore_menu_request_open && encore_menu_touch ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT jboolean JNICALL
Java_io_github_eladerino_jsrfencore_JsrfActivity_nativeMenuIsOpen(JNIEnv *env, jclass cls)
{
    (void)env; (void)cls;
    return xbox_MenuIsOpen && xbox_MenuIsOpen() ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT void JNICALL
Java_io_github_eladerino_jsrfencore_JsrfActivity_nativeMenuOpen(JNIEnv *env, jclass cls, jboolean on)
{
    (void)env; (void)cls;
    if (encore_menu_request_open) encore_menu_request_open(on ? 1 : 0);
}

JNIEXPORT void JNICALL
Java_io_github_eladerino_jsrfencore_JsrfActivity_nativeMenuTouch(JNIEnv *env, jclass cls,
                                                                 jfloat fx, jfloat fy, jboolean down)
{
    (void)env; (void)cls;
    if (encore_menu_touch) encore_menu_touch(fx, fy, down ? 1 : 0);
}

/* The Encore phone by touch (dk_phone_imgui.cpp, TouchPadView): where it is
 * (0 not to be had now, 1 shut, 2 up, with its box as fractions of the
 * screen), a finger on it, its button, and where the controls it stands
 * beside end. */
int  dk_phone_where(float box[4]) __attribute__((weak));
void dk_phone_finger(float fx, float fy, int what) __attribute__((weak));
void dk_phone_button(void) __attribute__((weak));
void dk_phone_set_controls(float fx) __attribute__((weak));

JNIEXPORT jint JNICALL
Java_io_github_eladerino_jsrfencore_JsrfActivity_nativePhoneWhere(JNIEnv *env, jclass cls, jfloatArray out)
{
    float box[4] = { 0, 0, 0, 0 };
    int s = dk_phone_where ? dk_phone_where(box) : 0;
    (void)cls;
    if (out && (*env)->GetArrayLength(env, out) >= 4) (*env)->SetFloatArrayRegion(env, out, 0, 4, box);
    return s;
}

JNIEXPORT void JNICALL
Java_io_github_eladerino_jsrfencore_JsrfActivity_nativePhoneTouch(JNIEnv *env, jclass cls, jfloat fx, jfloat fy, jint what)
{
    (void)env; (void)cls;
    if (dk_phone_finger) dk_phone_finger(fx, fy, what);
}

JNIEXPORT void JNICALL
Java_io_github_eladerino_jsrfencore_JsrfActivity_nativePhoneButton(JNIEnv *env, jclass cls)
{
    (void)env; (void)cls;
    if (dk_phone_button) dk_phone_button();
}

JNIEXPORT void JNICALL
Java_io_github_eladerino_jsrfencore_JsrfActivity_nativePhoneControls(JNIEnv *env, jclass cls, jfloat fx)
{
    (void)env; (void)cls;
    if (dk_phone_set_controls) dk_phone_set_controls(fx);
}

/* The menu's TOUCH page (nv2a_dk_menu.c): whether MOVE AND RESIZE
 * CONTROLS was tapped (taken once); the app reads the page's settings
 * from the settings file each time the menu closes. */
int encore_touch_edit_take(void) __attribute__((weak));

JNIEXPORT jboolean JNICALL
Java_io_github_eladerino_jsrfencore_JsrfActivity_nativeTouchEditTake(JNIEnv *env, jclass cls)
{
    (void)env; (void)cls;
    return encore_touch_edit_take && encore_touch_edit_take() ? JNI_TRUE : JNI_FALSE;
}

/* The menu's MUSIC page: whether ADD CUSTOM TRACKS was tapped (taken
 * once), and the folder the engine reads them from
 * (recomp_custom_tracks_dir, port/recomp_manual.c), which the app copies
 * the picked files into. */
int encore_tracks_import_take(void) __attribute__((weak));
const char *recomp_custom_tracks_dir(void) __attribute__((weak));

JNIEXPORT jboolean JNICALL
Java_io_github_eladerino_jsrfencore_JsrfActivity_nativeTracksImportTake(JNIEnv *env, jclass cls)
{
    (void)env; (void)cls;
    return encore_tracks_import_take && encore_tracks_import_take() ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT jstring JNICALL
Java_io_github_eladerino_jsrfencore_JsrfActivity_nativeCustomTracksDir(JNIEnv *env, jclass cls)
{
    const char *d = recomp_custom_tracks_dir ? recomp_custom_tracks_dir() : "";
    (void)cls;
    /* NewStringUTF takes Java's modified UTF-8, which has no four-byte
     * characters: a path with one is left to the app's own default. */
    for (const unsigned char *p = (const unsigned char *)d; *p; p++)
        if (*p >= 0xF0) { d = ""; break; }
    return (*env)->NewStringUTF(env, d);
}

/* The MUSIC page's NAME CUSTOM TRACKS (taken once), and what its screen
 * asks of the engine: the custom track playing now, that one has a new
 * name, and the game's sound held at nothing while a song is heard. */
int encore_tracks_name_take(void) __attribute__((weak));
int recomp_custom_track_playing(char *leaf, size_t n) __attribute__((weak));
void recomp_custom_track_renamed(const char *leaf) __attribute__((weak));
void encore_audio_hold(int on) __attribute__((weak));

JNIEXPORT jboolean JNICALL
Java_io_github_eladerino_jsrfencore_JsrfActivity_nativeTracksNameTake(JNIEnv *env, jclass cls)
{
    (void)env; (void)cls;
    return encore_tracks_name_take && encore_tracks_name_take() ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT jstring JNICALL
Java_io_github_eladerino_jsrfencore_JsrfActivity_nativeCustomTrackPlaying(JNIEnv *env, jclass cls)
{
    char leaf[128] = "";
    (void)cls;
    if (recomp_custom_track_playing) recomp_custom_track_playing(leaf, sizeof leaf);
    /* No four-byte characters in NewStringUTF: "" is only not knowing. */
    for (const unsigned char *p = (const unsigned char *)leaf; *p; p++)
        if (*p >= 0xF0) { leaf[0] = 0; break; }
    return (*env)->NewStringUTF(env, leaf);
}

JNIEXPORT void JNICALL
Java_io_github_eladerino_jsrfencore_JsrfActivity_nativeCustomTrackRenamed(JNIEnv *env, jclass cls, jstring leaf)
{
    const char *s = leaf ? (*env)->GetStringUTFChars(env, leaf, NULL) : NULL;
    (void)cls;
    if (!s) return;
    if (recomp_custom_track_renamed) recomp_custom_track_renamed(s);
    (*env)->ReleaseStringUTFChars(env, leaf, s);
}

JNIEXPORT void JNICALL
Java_io_github_eladerino_jsrfencore_JsrfActivity_nativeHoldSound(JNIEnv *env, jclass cls, jboolean on)
{
    (void)env; (void)cls;
    if (encore_audio_hold) encore_audio_hold(on == JNI_TRUE);
}

/* The menu's GRAFFITI page: whether ADD GRAFFITI was tapped (taken
 * once), and the folder the engine's importer reads the containers
 * from (recomp_graffiti_import_dir, port/recomp_manual.c), which the
 * app writes the picked pictures' containers into. Its own flag and
 * folder, in ADD CUSTOM TRACKS' shape. */
int encore_graffiti_import_take(void) __attribute__((weak));
const char *recomp_graffiti_import_dir(void) __attribute__((weak));

JNIEXPORT jboolean JNICALL
Java_io_github_eladerino_jsrfencore_JsrfActivity_nativeGraffitiImportTake(JNIEnv *env, jclass cls)
{
    (void)env; (void)cls;
    return encore_graffiti_import_take && encore_graffiti_import_take() ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT jstring JNICALL
Java_io_github_eladerino_jsrfencore_JsrfActivity_nativeGraffitiImportDir(JNIEnv *env, jclass cls)
{
    const char *d = recomp_graffiti_import_dir ? recomp_graffiti_import_dir() : "";
    (void)cls;
    /* NewStringUTF takes Java's modified UTF-8, which has no four-byte
     * characters: a path with one is left to the app's own default. */
    for (const unsigned char *p = (const unsigned char *)d; *p; p++)
        if (*p >= 0xF0) { d = ""; break; }
    return (*env)->NewStringUTF(env, d);
}

/* The menu's FILE page: whether EXPORT LOGS was tapped (taken once),
 * and the two log files it shares (open_log above keeps their paths).
 * Its own flag, in ADD GRAFFITI's shape; the activity opens the share
 * sheet for the paths when the menu closes. */
int encore_log_export_take(void) __attribute__((weak));

JNIEXPORT jboolean JNICALL
Java_io_github_eladerino_jsrfencore_JsrfActivity_nativeLogExportTake(JNIEnv *env, jclass cls)
{
    (void)env; (void)cls;
    return encore_log_export_take && encore_log_export_take() ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT jstring JNICALL
Java_io_github_eladerino_jsrfencore_JsrfActivity_nativeLogExportPaths(JNIEnv *env, jclass cls)
{
    char both[2300];
    const char *d;
    (void)cls;
    snprintf(both, sizeof both, "%s\n%s", g_log_last, g_log_prev);
    d = both;
    /* NewStringUTF takes Java's modified UTF-8, which has no four-byte
     * characters: a path with one is left to the app's own default. */
    for (const unsigned char *p = (const unsigned char *)d; *p; p++)
        if (*p >= 0xF0) { d = ""; break; }
    return (*env)->NewStringUTF(env, d);
}

/* A line for the log, from the Java side. */
JNIEXPORT void JNICALL
Java_io_github_eladerino_jsrfencore_JsrfActivity_nativeLog(JNIEnv *env, jclass cls, jstring line)
{
    const char *s = (*env)->GetStringUTFChars(env, line, NULL);
    (void)cls;
    if (!s) return;
    pthread_mutex_lock(&g_jlog_mu);
    if (g_log_open)
        fprintf(stderr, "%s\n", s);
    else if (strlen(g_jlog) + strlen(s) + 2 < sizeof g_jlog) {
        strcat(g_jlog, s);
        strcat(g_jlog, "\n");
    }
    pthread_mutex_unlock(&g_jlog_mu);
    (*env)->ReleaseStringUTFChars(env, line, s);
}

JNIEXPORT jstring JNICALL
Java_io_github_eladerino_jsrfencore_JsrfActivity_nativeVersion(JNIEnv *env, jclass cls)
{
    (void)cls;
    return (*env)->NewStringUTF(env, JSRF_VERSION);
}

/* ---- the setup screen's unpacker (SetupActivity) ------------------------- */

JNIEXPORT jstring JNICALL
Java_io_github_eladerino_jsrfencore_SetupActivity_nativeVersion(JNIEnv *env, jclass cls)
{
    (void)cls;
    return (*env)->NewStringUTF(env, JSRF_VERSION);
}

JNIEXPORT jboolean JNICALL
Java_io_github_eladerino_jsrfencore_SetupActivity_nativeProbe(JNIEnv *env, jclass cls, jstring path)
{
    const char *p = (*env)->GetStringUTFChars(env, path, NULL);
    int r = p ? xiso_probe(p) : 0;
    (void)cls;
    if (p) (*env)->ReleaseStringUTFChars(env, path, p);
    return r ? JNI_TRUE : JNI_FALSE;
}

/* Whether the picked file (a path or "fd:N") is an image of the game's disc,
 * before unpacking it: null if it is, else what to tell the player -- not an
 * Xbox disc image (a zip...), another game's disc, another build of the game. */
JNIEXPORT jstring JNICALL
Java_io_github_eladerino_jsrfencore_SetupActivity_nativeCheckImage(JNIEnv *env, jclass cls, jstring path)
{
    const char *p = (*env)->GetStringUTFChars(env, path, NULL);
    char why[640], text[1300];
    int r = p ? jsrf_xbe_check_iso(p, why, sizeof why) : JSRF_XBE_NOT_IMAGE;
    (void)cls;
    if (p) (*env)->ReleaseStringUTFChars(env, path, p);
    if (r == JSRF_XBE_OK) return NULL;
    if (!p) snprintf(why, sizeof why, "Could not open that file.");
    __android_log_print(ANDROID_LOG_WARN, TAG, "%s", why);
    snprintf(text, sizeof text, "%s.\n\n%s%s%s", JSRF_XBE_HEADING, why,
             r == JSRF_XBE_OTHER ? "\n\n" : "", r == JSRF_XBE_OTHER ? JSRF_XBE_OTHER_ADVICE : "");
    return (*env)->NewStringUTF(env, text);
}

/* Whether <dir>/default.xbe is the standalone US disc's program
 * (port/xbe_check.c): null if it is (or cannot be read -- the engine checks
 * again), else what to tell the player. Another build starts and then
 * crashes a few seconds in. */
JNIEXPORT jstring JNICALL
Java_io_github_eladerino_jsrfencore_SetupActivity_nativeCheckGame(JNIEnv *env, jclass cls, jstring dir)
{
    const char *d = (*env)->GetStringUTFChars(env, dir, NULL);
    char why[512], text[1100];
    int r = d ? jsrf_xbe_check_folder(d, why, sizeof why) : JSRF_XBE_OK;
    (void)cls;
    if (d) (*env)->ReleaseStringUTFChars(env, dir, d);
    if (r != JSRF_XBE_OTHER) return NULL;
    __android_log_print(ANDROID_LOG_WARN, TAG, "%s", why);
    snprintf(text, sizeof text, "%s\n\n%s", why, JSRF_XBE_OTHER_ADVICE);
    return (*env)->NewStringUTF(env, text);
}

struct unpack_ctx { JNIEnv *env; jobject self; jmethodID progress; };

static int unpack_progress(void *ctx, uint64_t done, uint64_t total)
{
    struct unpack_ctx *u = (struct unpack_ctx *)ctx;
    jboolean go = (*u->env)->CallBooleanMethod(u->env, u->self, u->progress,
                                               (jlong)done, (jlong)total);
    if ((*u->env)->ExceptionCheck(u->env)) { (*u->env)->ExceptionClear(u->env); return 0; }
    return go ? 0 : 1;
}

/* Unpacks the image at `iso` (a path, or "fd:N" for a file the picker
 * handed over as a descriptor) into `dest`; progress goes to this.onUnpackProgress(done, total), which
 * returns false to stop. null on success, else a sentence for the player. */
JNIEXPORT jstring JNICALL
Java_io_github_eladerino_jsrfencore_SetupActivity_nativeUnpack(JNIEnv *env, jobject self,
                                                         jstring iso, jstring dest)
{
    const char *i = (*env)->GetStringUTFChars(env, iso, NULL);
    const char *d = (*env)->GetStringUTFChars(env, dest, NULL);
    char err[512] = "";
    struct unpack_ctx u;
    int rc = -1;
    u.env = env;
    u.self = self;
    u.progress = (*env)->GetMethodID(env, (*env)->GetObjectClass(env, self),
                                     "onUnpackProgress", "(JJ)Z");
    if (i && d && u.progress)
        rc = xiso_extract(i, d, unpack_progress, &u, err, sizeof err);
    else
        snprintf(err, sizeof err, "Internal error: the unpacker could not start.");
    if (i) (*env)->ReleaseStringUTFChars(env, iso, i);
    if (d) (*env)->ReleaseStringUTFChars(env, dest, d);
    return rc == 0 ? NULL : (*env)->NewStringUTF(env, err[0] ? err : "The image could not be unpacked.");
}
