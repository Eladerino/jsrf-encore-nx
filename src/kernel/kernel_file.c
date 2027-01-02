/*
 * kernel_file.c - Xbox File I/O
 *
 * Implements the Nt*File kernel functions. All Xbox device paths are
 * translated through kernel_path.c before use.
 *
 * The Xbox kernel uses NT-style file I/O with ANSI strings in
 * OBJECT_ATTRIBUTES (unlike Windows NT, which uses Unicode).
 *
 * Two backends:
 *   _WIN32  -> Win32 CreateFileW / ReadFile / FindFirstFileW ...
 *   POSIX   -> open / read / write / stat / opendir ...
 * The Xbox semantics (disposition mapping, IO_STATUS_BLOCK, info classes)
 * are identical on both; only the host syscalls differ.
 */

#define _GNU_SOURCE   /* FNM_CASEFOLD */
#include "kernel.h"
#include "../platform/encore_env.h" /* item 15: jsrf_dbg_on */
#include "../../port/save_protect.h"   /* item 17: the pure save-protection decisions */
#include <string.h>
#include <stdio.h>
#include <stdlib.h>      /* getenv -- gcc lets an implicit declaration slide,
                          * clang treats it as the C99 error it has been for
                          * twenty-five years. */

#if !defined(_WIN32)
#include <fcntl.h>
#include <unistd.h>
#include <errno.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <dirent.h>
#include <fnmatch.h>
#endif
#define XBOX_BYTES_PER_SECTOR       512u
#define XBOX_SECTORS_PER_CLUSTER    32u      /* 512 * 32 = 16384 */


/* Get the ANSI path from OBJECT_ATTRIBUTES (platform-independent). */
static const char* get_xbox_path(PXBOX_OBJECT_ATTRIBUTES ObjectAttributes)
{
    if (!ObjectAttributes || !ObjectAttributes->ObjectName ||
        !ObjectAttributes->ObjectName->Buffer)
        return NULL;
    return ObjectAttributes->ObjectName->Buffer;
}

/* ── Item 17: protect the save after a map jump ────────────────────
 * The session state the pure decisions in port/save_protect.h are
 * consulted with. The row's value (CHEATS > MAP JUMPS > PROTECT SAVE
 * AFTER A JUMP, settings key protect_save, default ON) is pushed in
 * by the menu at boot / menu open and on change, the way D1 pushes
 * PAUSE GAME IN MENU; until the first push the default here is ON,
 * the row's own default, so a jump fired before the menu was ever
 * opened is still protected. Arming is set where a jump actually
 * happens (port/recomp_manual.c) and ends at the next normal title
 * load (Review 3). The state lives in the platform-independent part of
 * this file so every backend links the arm and the setter; the
 * protection itself is applied in the POSIX backend below, the
 * backend the Switch and Android builds run. */
static volatile int s_save_protect_enabled = 1;   /* the row, default ON */
static volatile int s_save_protect_armed;         /* a jump happened */
static volatile int s_save_protect_wrote_side;    /* a side file was written */
static volatile int s_save_protect_delete_logged; /* the kept-back line, once */

void xbox_save_protect_set_enabled(int on)
{
    __atomic_store_n(&s_save_protect_enabled, on != 0, __ATOMIC_RELEASE);
}

int xbox_save_protect_enabled(void)
{
    return __atomic_load_n(&s_save_protect_enabled, __ATOMIC_ACQUIRE);
}

int xbox_save_protect_armed(void)
{
    return xbox_save_protect_enabled()
        && __atomic_load_n(&s_save_protect_armed, __ATOMIC_ACQUIRE);
}

void xbox_save_protect_arm(const char *why)
{
    int was = 0;
    if (!xbox_save_protect_enabled())
        return;   /* the row is off: jumps save over the save, as before */
    if (__atomic_compare_exchange_n(&s_save_protect_armed, &was, 1, 0,
                                    __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE))
        fprintf(stderr, "[SAVE] protection armed: %s\n", why ? why : "map jump");
}

/* Review 3: protection ends at the next normal title load (the
 * call sits on the title step in port/recomp_manual.c) instead of
 * lasting the whole session with no sign it was ever on. The side
 * file stays on disk; from the title on, the save is the game's
 * again. */
void xbox_save_protect_disarm(void)
{
    int was = 1;
    if (!__atomic_compare_exchange_n(&s_save_protect_armed, &was, 0, 0,
                                     __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE))
        return;
    __atomic_store_n(&s_save_protect_wrote_side, 0, __ATOMIC_RELEASE);
    __atomic_store_n(&s_save_protect_delete_logged, 0, __ATOMIC_RELEASE);
    fprintf(stderr, "[SAVE] protection ended at the title: the save is the game's again\n");
}

/* The kept-back delete line, said once per session: the game's save
 * writer deletes before every save, and once is enough to know. */
static void save_protect_note_delete_kept(void)
{
    int was = 0;
    if (__atomic_compare_exchange_n(&s_save_protect_delete_logged, &was, 1, 0,
                                    __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE))
        fprintf(stderr, "[SAVE] protected: the game's delete of JSRFDATA.SAV was kept back\n");
}

static volatile int s_music_mix_override;

int xbox_music_mix_override(void)
{
    return __atomic_load_n(&s_music_mix_override, __ATOMIC_ACQUIRE);
}

void xbox_music_mix_select(int set)
{
    if (set < 0 || set > 18) return;
    __atomic_store_n(&s_music_mix_override, set, __ATOMIC_RELEASE);
    fprintf(stderr, "[MUSIC] DJ mix override: %s\n",
            set ? "selected for the next stream" : "game default");
}

/* ── Now playing: the track-name banner's data ──────────────────────
 * When a track the player chose starts -- a custom file served
 * through the carrier (switch_custom_track_take below), a DJ mix's
 * stream taking over an open (switch_music_override_path), or a
 * district assignment firing a table id (the engine calls
 * xbox_now_playing_notify_id) -- its artist and title are resolved
 * here and handed to recomp_now_playing_publish. The banner's state
 * (the current name, its sequence, the toggle) lives with the
 * music machinery in recomp_manual.c, NOT here: the executable's
 * link order puts libxbox_kernel.a before libxbox_nv2a_dk.a, so a
 * poll/enable defined in this file is invisible to the menu object
 * that calls it, while the engine's plain objects are always
 * linked. The toggle is the settings file's now_playing key,
 * seeded lazily over there; default ON.
 *
 * The name table covers every leaf in the game's BGM folder (the
 * USA disc's Media/Z_ADX/BGM, 55 files): the licensed songs and the
 * in-house tracks resolve to an artist and a title from the published
 * soundtrack listings (Jet Set Radio Future Original Sound Tracks,
 * SCDC-00166, and the game's licensed-song credits), cross-checked
 * against each file's own ADX header duration; the DJ sets are
 * Professor K's mixes and are named as such; the functional leaves
 * (title, garage, endings, jingles) get role names, never a raw
 * leaf. One mapping is a judgement call, flagged in build K's
 * report: mic.adx is "Rockin' the Mic" by the stem's literal
 * reading; the other candidate, "Humming the Bassline", then
 * exists only inside the set streams. Custom tracks are not in
 * this table at all: their display name comes from a name file
 * beside the track when there is one, then from the Encore Studio
 * titles dictionary staged there (titles.txt, the reader below),
 * and otherwise from the file name itself, verbatim -- the whole
 * leaf, .adx and underscores as they are.
 * A song from a mods pack takes the name in its name file, or
 * the pack's name, never the stock name (xbox_song_name_file in
 * kernel_mods.c). */
extern void recomp_now_playing_publish(const char *artist, const char *title);

typedef struct { const char *stem; const char *artist; const char *title; } NpName;
static const NpName k_np_names[] = {
    { "concept",  "Hideki Naganuma", "The Concept of Love" },
    { "buttrfly", "Hideki Naganuma", "Fly Like a Butterfly" },
    { "dealer",   "Hideki Naganuma", "Funky Dealer" },
    { "future",   "Hideki Naganuma", "Shape Da Future" },
    { "pathetic", "Hideki Naganuma", "Teknopathetic" },
    { "oldies",   "Hideki Naganuma", "Oldies But Happies" },
    { "likeit",   "Hideki Naganuma", "Like It Like This Like That" },
    { "lovelove", "Guitar Vader", "I Love Love You (Love Love Super Dimension Mix)" },
    { "baby_t",   "Guitar Vader", "Baby-T" },
    { "rockiton", "Hideki Naganuma", "Rock It On (D.S. Remix)" },
    { "sneakman", "Hideki Naganuma", "Sneakman (Toronto Mix)" },
    { "letmom",   "Hideki Naganuma", "Let Mom Sleep (No Sleep Remix)" },
    { "thats",    "Hideki Naganuma", "That's Enough (B.B. Rights Mix)" },
    { "sweet",    "Hideki Naganuma", "Sweet Soul Brother (B.B. Rights Mix)" },
    { "grace",    "Hideki Naganuma", "Grace & Glory (B.B.M.H. Mix)" },
    { "whatbout", "Richard Jacques", "What About the Future" },
    { "bokfresh", "Richard Jacques", "Bokfresh" },
    { "intent",   "Bis", "Statement of Intent" },
    { "victory",  "The Latch Brothers", "Ill Victory Beat" },
    { "model",    "Russell Simins", "I'm Not a Model" },
    { "poompoom", "The Latch Brothers", "Me Likey the Poom Poom" },
    { "birthday", "Cibo Matto", "Birthday Cake" },
    { "answer",   "Bran Van 3000", "The Answer (The Latch Brothers Remix)" },
    { "bounce",   "The Latch Brothers", "Latch Brother Bounce" },
    { "latchula", "The Latch Brothers", "Count Latchula" },
    { "aisle10",  "Scapegoat Wax", "Aisle 10" },
    { "koto",     "The Latch Brothers", "Koto Stomp" },
    { "mic",      "The Prunes", "Rockin' the Mic (The Latch Brothers Remix)" },
    { "scrappy",  "BS 2000", "The Scrappy (The Latch Brothers Remix)" },
    { "ending",   "Hideki Naganuma", "Sweet Soul Brother (B.B. Rights Mix)" },
    { "s_set_01a", "Professor K", "DJ Mix 01A" },
    { "s_set_01b", "Professor K", "DJ Mix 01B" },
    { "s_set_02a", "Professor K", "DJ Mix 02A" },
    { "s_set_02b", "Professor K", "DJ Mix 02B" },
    { "s_set_03a", "Professor K", "DJ Mix 03A" },
    { "s_set_03b", "Professor K", "DJ Mix 03B" },
    { "set_04",    "Professor K", "DJ Mix 04" },
    { "s_set_05a", "Professor K", "DJ Mix 05A" },
    { "s_set_05b", "Professor K", "DJ Mix 05B" },
    { "s_set_06",  "Professor K", "DJ Mix S06" },
    { "set_06",    "Professor K", "DJ Mix 06" },
    { "s_set_07a", "Professor K", "DJ Mix 07A" },
    { "s_set_07b", "Professor K", "DJ Mix 07B" },
    { "s_set_08a", "Professor K", "DJ Mix 08A" },
    { "s_set_08b", "Professor K", "DJ Mix 08B" },
    { "s_set_09a", "Professor K", "DJ Mix 09A" },
    { "s_set_09b", "Professor K", "DJ Mix 09B" },
    { "title",    "Jet Set Radio Future", "Title Theme" },
    { "g_park",   "Jet Set Radio Future", "Garage Theme" },
    { "ending_l", "Jet Set Radio Future", "Ending (Long)" },
    { "ending_s", "Jet Set Radio Future", "Ending (Short)" },
    { "clear",    "Jet Set Radio Future", "Mission Clear" },
    { "g_over",   "Jet Set Radio Future", "Game Over" },
    { "clr_dj1",  "Jet Set Radio Future", "DJ Interlude" },
    { "dj_demo1", "Jet Set Radio Future", "DJ Demo" },
};
/* The BGM table's ids (the Music page's track list) onto the same
 * stems: district assignments fire by id, everything else by leaf.
 * Ids 0x0A and 0x0B are not Music page rows: they are the two ids in
 * func_00117350's 10-19 family that the game's own table
 * (data_001D3878) resolves to a file -- clear.adx and g_over.adx,
 * started by func_00117060, which never records a current track.
 * W2's leg publishes that family's starts through notify_id, so
 * they resolve here; ids 12-19 have no table entry, start no file,
 * and stay unpublished. */
typedef struct { uint32_t id; const char *stem; } NpId;
static const NpId k_np_ids[] = {
    { 0x00, "title" },   { 0x0A, "clear" },   { 0x0B, "g_over" },
    { 0x1A, "set_04" },  { 0x1E, "g_park" },
    { 0x1F, "aisle10" }, { 0x20, "answer" },  { 0x21, "baby_t" },
    { 0x22, "birthday" },{ 0x23, "bokfresh" },{ 0x24, "bounce" },
    { 0x25, "buttrfly" },{ 0x26, "concept" }, { 0x27, "dealer" },
    { 0x28, "future" },  { 0x29, "intent" },  { 0x2A, "koto" },
    { 0x2B, "latchula" },{ 0x2C, "letmom" },  { 0x2D, "lovelove" },
    { 0x2E, "mic" },     { 0x2F, "model" },   { 0x30, "oldies" },
    { 0x31, "poompoom" },{ 0x32, "rockiton" },{ 0x33, "scrappy" },
    { 0x34, "sneakman" },{ 0x35, "victory" }, { 0x36, "whatbout" },
    { 0x37, "pathetic" },{ 0x38, "likeit" },  { 0x39, "sweet" },
    { 0x3A, "thats" },   { 0x3C, "s_set_01a" },{ 0x3D, "s_set_01b" },
    { 0x3E, "s_set_02a" },{ 0x3F, "s_set_02b" },{ 0x40, "s_set_03a" },
    { 0x41, "s_set_05a" },{ 0x42, "s_set_05b" },{ 0x43, "s_set_06" },
    { 0x44, "set_06" },  { 0x45, "s_set_07a" },{ 0x46, "s_set_07b" },
    { 0x47, "s_set_08a" },{ 0x48, "s_set_08b" },{ 0x49, "s_set_09a" },
    { 0x4A, "s_set_09b" },{ 0x4B, "s_set_03b" },
};

static const NpName *np_name_for_stem(const char *stem)
{
    size_t i;
    for (i = 0; i < sizeof k_np_names / sizeof k_np_names[0]; i++)
        if (!strcmp(k_np_names[i].stem, stem)) return &k_np_names[i];
    return NULL;
}

/* A game leaf (with or without its .adx) started sounding. */
void xbox_now_playing_notify_leaf(const char *leaf)
{
    char stem[64];
    size_t i;
    if (!leaf) return;
    for (i = 0; leaf[i] && leaf[i] != '.' && i < sizeof stem - 1; i++) {
        unsigned char c = (unsigned char)leaf[i];
        stem[i] = (char)(c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c);
    }
    stem[i] = 0;
    {
        char artist[96], title[160];
        if (xbox_mods_song_name(stem, artist, sizeof artist, title, sizeof title)) {
            recomp_now_playing_publish(artist[0] ? artist : NULL, title);
            return;
        }
    }
    {
        const NpName *np = np_name_for_stem(stem);
        if (np) recomp_now_playing_publish(np->artist, np->title);
        else recomp_now_playing_publish("Jet Set Radio Future", "BGM");
    }
}

/* ── What a game stream really plays ────────────────────────────────
 * A custom track rides the game's SET 01A stream and a DJ mix rewrites
 * an area's set, so the id the game calls current names a song that is
 * not the one sounding. The open names the right one, but the now-
 * playing watch (port/npw_watch.h) hears the id a couple of frames
 * later and named the carrier over it: DJ Mix 01A for every first
 * custom pick. So each stream open under the game's BGM folder is
 * noted here -- the file it was given when that was not its own, and
 * nothing when it was -- and an id is named by that note first.
 *
 * One entry per stream name, since a queued stream (sndmgr+0xB8) can
 * be opened now and become current after others have opened. Only the
 * sets are ever rewritten, so the table cannot fill. Opens come from
 * the game's threads and the menu asks from the renderer's: a spin
 * lock over a few string copies. */
void xbox_now_playing_notify_custom(const char *path);

#define NP_SERVED_MAX 24
typedef struct { char stem[16]; int custom; char to[MAX_PATH]; } NpServed;
static NpServed s_np_served[NP_SERVED_MAX];
static volatile int s_np_served_lock;

static void np_served_enter(void)
{ while (__atomic_exchange_n(&s_np_served_lock, 1, __ATOMIC_ACQUIRE)) { } }
static void np_served_leave(void)
{ __atomic_store_n(&s_np_served_lock, 0, __ATOMIC_RELEASE); }

/* What the stream was given: 0 its own file, 1 a custom track (out is
 * its host path), 2 another of the game's files (out is its leaf). */
static int np_served_get(const char *stem, char *out, size_t n)
{
    int i, kind = 0;
    np_served_enter();
    for (i = 0; i < NP_SERVED_MAX; i++)
        if (s_np_served[i].stem[0] && !strcmp(s_np_served[i].stem, stem)) {
            snprintf(out, n, "%s", s_np_served[i].to);
            kind = s_np_served[i].custom ? 1 : 2;
            break;
        }
    np_served_leave();
    return kind;
}

/* The custom track last given to the carrier stream, as a host path:
 * 1 when there is one, 0 when SET 01A last opened as itself. Whether
 * the carrier is what sounds now is the caller's to know
 * (recomp_custom_track_playing). */
int xbox_custom_track_on_carrier(char *out, size_t n)
{
    if (!out || !n) return 0;
    return np_served_get("s_set_01a", out, n) == 1;
}

/* 1 when the id's stream last opened as another file than its own. */
int xbox_now_playing_id_replaced(uint32_t id)
{
    size_t i;
    char to[MAX_PATH];
    for (i = 0; i < sizeof k_np_ids / sizeof k_np_ids[0]; i++)
        if (k_np_ids[i].id == id)
            return np_served_get(k_np_ids[i].stem, to, sizeof to) != 0;
    return 0;
}

/* A BGM table id started sounding (a district assignment's fire, a
 * track pick, or the watch on the game's own current id). */
void xbox_now_playing_notify_id(uint32_t id)
{
    size_t i;
    for (i = 0; i < sizeof k_np_ids / sizeof k_np_ids[0]; i++)
        if (k_np_ids[i].id == id) {
            char to[MAX_PATH];
            switch (np_served_get(k_np_ids[i].stem, to, sizeof to)) {
            case 1:  xbox_now_playing_notify_custom(to); break;
            case 2:  xbox_now_playing_notify_leaf(to); break;
            default: xbox_now_playing_notify_leaf(k_np_ids[i].stem); break;
            }
            return;
        }
}

/* ── Track titles: the Encore Studio dictionary ─────────────────────
 * Encore Studio stages a plain-text dictionary beside the custom
 * tracks: titles.txt in the same folder as the served file, naming
 * the tracks the user titled there. The format is the mix.txt
 * dialect: a "jsrf-titles 1" version line, then one [track] section
 * per entry holding file=<leaf> and title=<display name>; artist=
 * is carried in the format but ignored by this reader (v1 publishes
 * the title alone), and unknown keys and sections are ignored.
 *
 * The table loads lazily at the first custom notify, is parsed once
 * into a fixed static array and is cached for the session -- no
 * read at all in a session with no custom fires, and no heap. It is
 * consulted on the custom path only: base-game fires resolve
 * through the compiled table above and never see it, so a card
 * entry naming a base leaf is inert by construction.
 *
 * Every failure degrades to the file-name fallback in
 * xbox_now_playing_notify_custom below. Structural corruption (a
 * missing or different version line, a file over 256 KB, a key
 * before the first section, a line that is neither a section nor
 * key=value) makes the whole table count as absent. An entry-level
 * problem skips just that entry: no file= or no title=, a file=
 * with a path separator or over the 95-byte leaf limit, a title
 * over 191 bytes (the publish buffer's cap, so a name is never
 * truncated mid-word). A duplicate leaf keeps the first entry. At
 * most 64 entries are kept, the game's own custom-track cap.
 *
 * The lookup key is the full leaf, folded the way every leaf
 * comparison in this file folds: ASCII case only, the rest
 * byte-exact. Studio writes the table entry and the staged file's
 * name from the same library name, so the two agree byte for byte
 * apart from case. */
#define NP_TITLES_MAX        64
#define NP_TITLES_LEAF_MAX   95     /* bytes, .adx included */
#define NP_TITLES_TITLE_MAX  191    /* bytes; the publish buffer holds 192 */
#define NP_TITLES_FILE_MAX   (256 * 1024)

typedef struct { char file[NP_TITLES_LEAF_MAX + 1];
                 char title[NP_TITLES_TITLE_MAX + 1]; } NpTitleEntry;
static NpTitleEntry s_np_titles[NP_TITLES_MAX];
static int s_np_titles_n;
static volatile int s_np_titles_tried;   /* 0 nobody yet, 1 being read, 2 read */
static char s_np_titles_buf[NP_TITLES_FILE_MAX + 1];

static void np_titles_fold(char *s)
{
    for (; *s; s++) {
        unsigned char c = (unsigned char)*s;
        if (c >= 'A' && c <= 'Z') *s = (char)(c - 'A' + 'a');
    }
}

static char *np_titles_trim(char *s)
{
    char *e = s + strlen(s);
    while (*s == ' ' || *s == '\t') s++;
    while (e > s && (e[-1] == ' ' || e[-1] == '\t')) *--e = 0;
    return s;
}

/* Stash one parsed entry, or drop it per the rules above. The
 * caller's pending buffers are oversized on purpose: an over-long
 * value still reads over its cap here, never truncated into
 * validity. */
static void np_titles_add(const char *file, const char *title)
{
    char folded[NP_TITLES_LEAF_MAX + 1];
    int i;
    if (!file[0] || !title[0]) return;
    if (strchr(file, '/') || strchr(file, '\\')) return;
    if (strlen(file) > NP_TITLES_LEAF_MAX) return;
    if (strlen(title) > NP_TITLES_TITLE_MAX) return;
    snprintf(folded, sizeof folded, "%s", file);
    np_titles_fold(folded);
    for (i = 0; i < s_np_titles_n; i++)
        if (!strcmp(s_np_titles[i].file, folded)) return;   /* first wins */
    if (s_np_titles_n >= NP_TITLES_MAX) return;
    snprintf(s_np_titles[s_np_titles_n].file,
             sizeof s_np_titles[0].file, "%s", folded);
    snprintf(s_np_titles[s_np_titles_n].title,
             sizeof s_np_titles[0].title, "%s", title);
    s_np_titles_n++;
}

static void np_titles_parse(char *buf)
{
    char *p = buf, *line, *next = NULL;
    char file[512] = "", title[512] = "";
    int version = 0, section_seen = 0, in_track = 0;

    if (!strncmp(p, "\xEF\xBB\xBF", 3)) p += 3;   /* a BOM is not a version */
    for (line = p; line; line = next) {
        char *t, *eq;
        next = strchr(line, '\n');
        if (next) *next++ = 0;
        t = line + strlen(line);
        if (t > line && t[-1] == '\r') *--t = 0;   /* CRLF reads as LF */
        t = np_titles_trim(line);
        if (!version) {
            if (strcmp(t, "jsrf-titles 1")) { s_np_titles_n = 0; return; }
            version = 1;
            continue;
        }
        if (!t[0] || t[0] == '#') continue;
        if (t[0] == '[') {
            if (in_track) np_titles_add(file, title);
            file[0] = title[0] = 0;
            section_seen = 1;
            in_track = !strcmp(t, "[track]");
            continue;
        }
        eq = strchr(t, '=');
        if (!eq || !section_seen) { s_np_titles_n = 0; return; }
        if (!in_track) continue;
        *eq = 0;
        if (!strcmp(np_titles_trim(t), "file"))
            snprintf(file, sizeof file, "%s", np_titles_trim(eq + 1));
        else if (!strcmp(np_titles_trim(t), "title"))
            snprintf(title, sizeof title, "%s", np_titles_trim(eq + 1));
        /* artist= is a later version's; sha256= is Studio's drift
         * check, never the game's; both, and every unknown key,
         * are ignored here. */
    }
    if (!version) { s_np_titles_n = 0; return; }
    if (in_track) np_titles_add(file, title);
}

static void np_titles_load(const char *dir, size_t dir_len)
{
    char path[1024];
    FILE *f;
    size_t n;
    if (dir_len + sizeof "/titles.txt" > sizeof path) return;
    memcpy(path, dir, dir_len);
    memcpy(path + dir_len, "/titles.txt", sizeof "/titles.txt");
    f = fopen(path, "rb");
    if (!f) return;
    n = fread(s_np_titles_buf, 1, NP_TITLES_FILE_MAX, f);
    if (n == NP_TITLES_FILE_MAX && fgetc(f) != EOF) {
        fclose(f);
        return;   /* over the size cap: the table counts as absent */
    }
    fclose(f);
    s_np_titles_buf[n] = 0;
    np_titles_parse(s_np_titles_buf);
    if (s_np_titles_n)
        fprintf(stderr, "[NP] titles.txt: %d track titles\n", s_np_titles_n);
}

/* The Studio-entered title for the custom file at path, or NULL.
 * The first call loads the table from path's folder. */
static const char *np_titles_lookup(const char *path)
{
    const char *sep = NULL, *p;
    char leaf[NP_TITLES_LEAF_MAX + 1];
    size_t ln;
    int i;
    for (p = path; *p; p++)
        if (*p == '/' || *p == '\\') sep = p;
    /* The game's thread (a track starts) and the renderer's (the menu
     * lists the folder) can both be first to ask: one reads the table,
     * the other waits the moment that takes. */
    if (__atomic_load_n(&s_np_titles_tried, __ATOMIC_ACQUIRE) != 2) {
        int nobody = 0;
        if (__atomic_compare_exchange_n(&s_np_titles_tried, &nobody, 1, 0,
                                        __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
            if (sep) np_titles_load(path, (size_t)(sep - path));
            __atomic_store_n(&s_np_titles_tried, 2, __ATOMIC_RELEASE);
        } else {
            while (__atomic_load_n(&s_np_titles_tried, __ATOMIC_ACQUIRE) != 2) { }
        }
    }
    if (!sep || !s_np_titles_n) return NULL;
    ln = strlen(sep + 1);
    if (!ln || ln > NP_TITLES_LEAF_MAX) return NULL;
    memcpy(leaf, sep + 1, ln + 1);
    np_titles_fold(leaf);
    for (i = 0; i < s_np_titles_n; i++)
        if (!strcmp(s_np_titles[i].file, leaf))
            return s_np_titles[i].title;
    return NULL;
}

/* The name a custom file shows, on the Deck and in the menu's list. It
 * resolves in this order: a name file beside the track (<track>.txt,
 * title then artist), the Encore Studio titles dictionary staged there,
 * and otherwise the file name itself, verbatim -- the whole leaf, .adx
 * and underscores as they are. That fallback is the owner's rule.
 *
 * The name file comes first because it is what the phone's naming step
 * writes: a name typed on the device must show, and Studio's table is
 * Studio's alone to write. It is read at every call, so a new name
 * needs no restart. artist is "" when there is none.
 *
 * titles.txt and README.txt are the folder's own files, never the name
 * files of a titles.adx or a readme.adx. */
void xbox_custom_track_label(const char *path, char *artist, size_t an, char *title, size_t tn)
{
    const char *leaf, *back, *t;
    char folded[16];
    size_t i;
    if (artist && an) artist[0] = 0;
    if (!title || !tn) return;
    title[0] = 0;
    if (!path) return;
    leaf = strrchr(path, '/');
    back = strrchr(path, '\\');
    if (!leaf || (back && back > leaf)) leaf = back;
    leaf = leaf ? leaf + 1 : path;
    snprintf(folded, sizeof folded, "%s", leaf);
    np_titles_fold(folded);
    if (strcmp(folded, "titles.adx") && strcmp(folded, "readme.adx")
     && xbox_song_name_file(path, artist, an, title, tn))
        return;
    if (artist && an) artist[0] = 0;
    t = np_titles_lookup(path);          /* no artist in v1 */
    if (!t) t = leaf;
    for (i = 0; t[i] && i + 1 < tn; i++) title[i] = t[i];
    title[i] = 0;
}

/* A custom file started sounding. */
void xbox_now_playing_notify_custom(const char *path)
{
    char artist[96], title[192];
    if (!path) return;
    xbox_custom_track_label(path, artist, sizeof artist, title, sizeof title);
    recomp_now_playing_publish(artist[0] ? artist : NULL, title);
}

/* ── Custom tracks: a one-shot host-path redirect ────────────────────
 * The Music page's custom pick arms this with the absolute host path
 * of a user-supplied .adx from the app dir's custom_tracks folder.
 * The next guest open that names the carrier stream (SET 01A: a \BGM\
 * path whose leaf is s_set_01a.adx) is served the custom file instead
 * of the translated game path, and the arm is spent -- unlike the DJ
 * mix's level override above, which rewrites every matching open
 * until it is cleared, and so would keep hijacking later natural
 * opens of the same set. The guest path namespace cannot express the
 * target at all (it resolves to the game and save dirs only), so the
 * substitution happens on the host path at open time; every read
 * afterwards follows the returned handle. The menu validates the
 * file's ADX header at scan time -- the kernel only ever sees a path
 * it was handed -- and the consumer that arms this disarms it again
 * when its fabricated PlayBGM returns, so a fire whose stream never
 * opens leaves nothing stale behind. */
static volatile int s_custom_track_armed;
static char s_custom_track_path[MAX_PATH];

void xbox_custom_track_arm(const char *abs_host_path)
{
    if (!abs_host_path) return;
    snprintf(s_custom_track_path, MAX_PATH, "%s", abs_host_path);
    __atomic_store_n(&s_custom_track_armed, 1, __ATOMIC_RELEASE);
}

void xbox_custom_track_disarm(void)
{
    __atomic_store_n(&s_custom_track_armed, 0, __ATOMIC_RELEASE);
}

/* The standing map: the carrier stream's file for as long as a custom
 * is the intended current song. The one-shot arm above serves the single
 * open inside a fabricated PlayBGM call; the map answers a later natural
 * open of the same stream, such as the game asking for its carrier again
 * after a mission's jingle, so the custom comes back and not the
 * carrier's own file. The fire sites set it once a custom has started,
 * and the music consumers clear it when the custom stops being current
 * (a game track fired, the hand-back fired or dropped, the pick's state
 * cleared). The arm's claim runs first: a second custom fired over a
 * first is a new file, and the map still names the first one then. */
static volatile int s_custom_track_mapped;
static char s_custom_track_map_path[MAX_PATH];

void xbox_custom_track_map(const char *abs_host_path)
{
    if (!abs_host_path) return;
    __atomic_store_n(&s_custom_track_mapped, 0, __ATOMIC_RELEASE);
    snprintf(s_custom_track_map_path, MAX_PATH, "%s", abs_host_path);
    __atomic_store_n(&s_custom_track_mapped, 1, __ATOMIC_RELEASE);
}

void xbox_custom_track_unmap(void)
{
    __atomic_store_n(&s_custom_track_mapped, 0, __ATOMIC_RELEASE);
}

int xbox_custom_track_mapped(void)
{
    return __atomic_load_n(&s_custom_track_mapped, __ATOMIC_ACQUIRE);
}

int xbox_custom_track_armed(void)
{
    return __atomic_load_n(&s_custom_track_armed, __ATOMIC_ACQUIRE);
}

/* This claim and the DJ mix's rewrite below run in every build, from
 * both NtCreateFiles. They were the Switch's alone once, and Windows went
 * without the longest: its mix and custom picks fired the game's own
 * SET 01A. */
/* Claim the arm for this open, if it names the carrier stream. The
 * claim is a compare-exchange, so two racing opens cannot both take
 * it; a non-matching open never spends it. Caller guarantees out_n
 * room for a full path (MAX_PATH). */
static int switch_custom_track_take(const char *path, char *out, size_t out_n)
{
    const char *leaf, *p;
    char folded[MAX_PATH];
    size_t len, i;
    int want = 1;
    if (!path || (!__atomic_load_n(&s_custom_track_armed, __ATOMIC_ACQUIRE)
                && !__atomic_load_n(&s_custom_track_mapped, __ATOMIC_ACQUIRE)))
        return 0;
    len = strlen(path);
    if (len >= sizeof folded)
        return 0;
    for (i = 0; i <= len; i++) {
        unsigned char c = (unsigned char)path[i];
        folded[i] = (char)(c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c);
    }
    if (!strstr(folded, "\\bgm\\") && !strstr(folded, "/bgm/"))
        return 0;
    leaf = strrchr(folded, '/');
    { const char *back = strrchr(folded, '\\');
      if (!leaf || (back && back > leaf)) leaf = back; }
    leaf = leaf ? leaf + 1 : folded;
    if (strcmp(leaf, "s_set_01a.adx") != 0)
        return 0;
    if (!__atomic_compare_exchange_n(&s_custom_track_armed, &want, 0, 0,
                                     __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
        /* No arm, or another open took it first: the standing map's, as
         * long as its file is still there. */
        FILE *there;
        if (!__atomic_load_n(&s_custom_track_mapped, __ATOMIC_ACQUIRE))
            return 0;
        snprintf(out, out_n, "%s", s_custom_track_map_path);
        if (!(there = fopen(out, "rb"))) {
            fprintf(stderr, "[CUSTOM] stream %s: '%s' is gone; the game's own file\n", leaf, out);
            return 0;
        }
        fclose(there);
        fprintf(stderr, "[CUSTOM] stream %s -> %s (standing map)\n", leaf, out);
        xbox_now_playing_notify_custom(out);
        return 1;
    }
    snprintf(out, out_n, "%s", s_custom_track_path);
    p = strrchr(path, '/');
    { const char *back = strrchr(path, '\\');
      if (!p || (back && back > p)) p = back; }
    fprintf(stderr, "[CUSTOM] stream %s -> %s\n", p ? p + 1 : path, out);
    xbox_now_playing_notify_custom(out);   /* the custom track starts here */
    return 1;
}

/* DJ mixes are whole streams. Redirect only an exact leaf-name match, keep
 * its directory, and leave the default area selection untouched at set 0. */
static int switch_music_override_path(const char *path, char out[MAX_PATH])
{
    const char *leaf, *p;
    size_t prefix, len;
    int selected = xbox_music_mix_override();
    char folded[14];
    int i;
    if (!path || selected < 1 || selected > 18)
        return 0;
    leaf = strrchr(path, '/');
    {
        const char *back = strrchr(path, '\\');
        if (!leaf || (back && back > leaf)) leaf = back;
    }
    leaf = leaf ? leaf + 1 : path;
    len = strlen(leaf);
    if (len != 13 || strlen(path) - len + len + 1 > MAX_PATH)
        return 0;
    for (i = 0; i < 13; i++) {
        unsigned char c = (unsigned char)leaf[i];
        folded[i] = (char)(c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c);
    }
    folded[13] = '\0';
    if (strncmp(folded, "s_set_", 6) != 0
     || folded[6] < '0' || folded[6] > '9'
     || folded[7] < '0' || folded[7] > '9'
     || (folded[8] != 'a' && folded[8] != 'b')
     || strcmp(folded + 9, ".adx") != 0)
        return 0;
    prefix = (size_t)(leaf - path);
    memcpy(out, path, prefix);
    p = out + prefix;
    snprintf((char *)p, MAX_PATH - prefix, "s_set_%02d%c.adx",
             (selected + 1) / 2, (selected & 1) ? 'a' : 'b');
    fprintf(stderr, "[MUSIC] next stream %s -> %s\n", leaf, p);
    xbox_now_playing_notify_leaf(p);   /* the mix's stream starts here */
    return 1;
}

/* Every plain file open passes here with the path the guest asked for
 * and what it was given instead: a custom track's host path, a mix's
 * path, or neither. Only the game's own streams (a BGM folder path) are
 * noted; see np_served_get. */
static void np_served_note(const char *asked, const char *custom, const char *mix)
{
    char folded[MAX_PATH], stem[16];
    const char *leaf, *to = custom ? custom : mix;
    size_t len, i;
    int slot = -1, k;
    if (!asked || (len = strlen(asked)) >= sizeof folded) return;
    memcpy(folded, asked, len + 1);
    np_titles_fold(folded);
    if (!strstr(folded, "\\bgm\\") && !strstr(folded, "/bgm/")) return;
    leaf = strrchr(folded, '/');
    { const char *back = strrchr(folded, '\\');
      if (!leaf || (back && back > leaf)) leaf = back; }
    leaf++;                             /* there is one: the folder matched */
    for (i = 0; leaf[i] && leaf[i] != '.' && i < sizeof stem - 1; i++) stem[i] = leaf[i];
    stem[i] = 0;
    if (!stem[0]) return;
    if (mix && !custom) {
        const char *s = strrchr(mix, '/'), *back = strrchr(mix, '\\');
        if (!s || (back && back > s)) s = back;
        if (s) to = s + 1;
    }
    np_served_enter();
    for (k = 0; k < NP_SERVED_MAX; k++) {
        if (!strcmp(s_np_served[k].stem, stem)) { slot = k; break; }
        if (slot < 0 && !s_np_served[k].stem[0]) slot = k;
    }
    if (slot >= 0) {
        if (to) {
            snprintf(s_np_served[slot].stem, sizeof s_np_served[slot].stem, "%s", stem);
            s_np_served[slot].custom = custom != NULL;
            snprintf(s_np_served[slot].to, sizeof s_np_served[slot].to, "%s", to);
        } else {
            s_np_served[slot].stem[0] = 0;
        }
    }
    np_served_leave();
}

/* A partition device reads to the end of its partition (platform-independent).
 * The image behind it holds only what has been written (kernel_path.c), and
 * the rest reads as zero, as a blank disk does -- the zeros are already in the
 * buffer, which a short read clears. Returns how many of those bytes, from
 * host position pos, a short read also delivers: none for any other file. */
static ULONG partition_unwritten_bytes(HANDLE h, ULONGLONG pos, ULONG want)
{
    ULONGLONG end = xbox_partition_length(h);
    if (pos >= end)
        return 0;
    return (end - pos < want) ? (ULONG)(end - pos) : want;
}

/* Running file I/O totals for the renderer's [hitch] line (xbox_io_totals),
 * pulled from skeammer's jsrf-nx (kernel_bridge.c) with his permission --
 * credit: skeammer: calls, bytes and host microseconds of reads, writes and
 * opens, so a screen held still on a loading screen says how much of the
 * stall was the SD card and how much the game's own work. Unlocked: a count
 * lost to a race between two threads costs a diagnostic nothing. His
 * bridges counted around the same xbox_Nt* calls; here the counting sits
 * inside the POSIX backend's functions themselves (the backend the Switch
 * build uses), and his IO_OTHER(stmt) macro is used the same way. */
static struct {
    uint64_t reads, read_bytes, read_us;
    uint64_t writes, write_bytes, write_us;
    uint64_t opens, open_us;
    uint64_t others, other_us;      /* directory scans, attributes, deletes... */
} s_io_tot;

#if !defined(_WIN32)
#include <time.h>                   /* clock_gettime for io_now_us */
#endif
static uint64_t io_now_us(void)
{
#if defined(_WIN32)
    static LARGE_INTEGER f;
    LARGE_INTEGER c;
    if (!f.QuadPart)
        QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&c);
    return (uint64_t)(c.QuadPart / f.QuadPart) * 1000000u
         + (uint64_t)(c.QuadPart % f.QuadPart) * 1000000u / (uint64_t)f.QuadPart;
#else
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000u + (uint64_t)ts.tv_nsec / 1000u;
#endif
}

/* Time one of the file calls that are neither a read, a write nor an open. */
#define IO_OTHER(stmt) do {                                             \
        uint64_t io_t0_ = io_now_us();                                  \
        stmt;                                                           \
        s_io_tot.others++;                                              \
        s_io_tot.other_us += io_now_us() - io_t0_;                      \
    } while (0)

/* out[] = reads, bytes read, read us, writes, bytes written, write us,
 * opens (NtCreateFile and NtOpenFile, failed ones too), open us, other file
 * calls (directory queries, attribute and volume queries, set-information --
 * which is how a delete arrives -- deletes, flushes), their us. */
void xbox_io_totals(uint64_t out[10])
{
    out[0] = s_io_tot.reads;  out[1] = s_io_tot.read_bytes;  out[2] = s_io_tot.read_us;
    out[3] = s_io_tot.writes; out[4] = s_io_tot.write_bytes; out[5] = s_io_tot.write_us;
    out[6] = s_io_tot.opens;  out[7] = s_io_tot.open_us;
    out[8] = s_io_tot.others; out[9] = s_io_tot.other_us;
}

/* ======================================================================== */
#if defined(_WIN32)
/* ====================  Win32 backend  =================================== */
/* ======================================================================== */

/* Convert Xbox create disposition to Win32 */
static DWORD xbox_disposition_to_win32(ULONG Disposition)
{
    switch (Disposition) {
        case XBOX_FILE_SUPERSEDE:    return CREATE_ALWAYS;
        case XBOX_FILE_OPEN:         return OPEN_EXISTING;
        case XBOX_FILE_CREATE:       return CREATE_NEW;
        case XBOX_FILE_OPEN_IF:      return OPEN_ALWAYS;
        case XBOX_FILE_OVERWRITE:    return TRUNCATE_EXISTING;
        case XBOX_FILE_OVERWRITE_IF: return CREATE_ALWAYS;
        default:                     return OPEN_EXISTING;
    }
}

/* Convert Xbox access mask to Win32 */
static DWORD xbox_access_to_win32(ACCESS_MASK Access)
{
    DWORD result = 0;
    if (Access & XBOX_GENERIC_READ)           result |= GENERIC_READ;
    if (Access & XBOX_GENERIC_WRITE)          result |= GENERIC_WRITE;
    if (Access & XBOX_GENERIC_ALL)            result |= GENERIC_ALL;
    if (Access & XBOX_FILE_READ_DATA)         result |= FILE_READ_DATA;
    if (Access & XBOX_FILE_WRITE_DATA)        result |= FILE_WRITE_DATA;
    if (Access & XBOX_FILE_APPEND_DATA)       result |= FILE_APPEND_DATA;
    if (Access & XBOX_FILE_READ_ATTRIBUTES)   result |= FILE_READ_ATTRIBUTES;
    if (Access & XBOX_FILE_WRITE_ATTRIBUTES)  result |= FILE_WRITE_ATTRIBUTES;
    if (Access & XBOX_SYNCHRONIZE)            result |= SYNCHRONIZE;
    if (Access & XBOX_DELETE)                  result |= DELETE;
    if (result == 0 || result == SYNCHRONIZE)
        result |= GENERIC_READ;
    return result;
}

uint32_t g_xbox_last_file_error;

uint32_t xbox_LastFileError(void)
{
    return g_xbox_last_file_error;
}

/* Share access: everything, whatever the title asked.
 *
 * The POSIX backend has no share modes at all, and the title runs there; here
 * a title's own exclusive open (share 0) made its second open of the same file
 * -- a streaming reader beside a loader -- fail with a sharing violation that
 * the console's single-process kernel would not have raised against itself in
 * the same way. Same behaviour on every host. */
static DWORD xbox_share_to_win32(ULONG Share)
{
    (void)Share;
    return FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE;
}

/* Translate an Xbox OBJECT_ATTRIBUTES path to a Win32 wide path */
static BOOL translate_obj_path(PXBOX_OBJECT_ATTRIBUTES ObjectAttributes,
                               WCHAR* win_path, DWORD buf_size)
{
    const char* xbox_path = get_xbox_path(ObjectAttributes);
    if (!xbox_path)
        return FALSE;
    return xbox_translate_path_at(ObjectAttributes->RootDirectory, xbox_path,
                                  win_path, buf_size);
}

/* Said for every delete, and before any delete is made: the title asks for
 * few of them, and a wrong one costs the player files. */
static BOOL delete_allowed(const WCHAR* host_path)
{
    BOOL ok = xbox_path_deletable(host_path);
    fprintf(stderr, "  [FILE] delete %S%s\n", host_path,
            ok ? "" : " REFUSED: outside the save folders");
    return ok;
}

NTSTATUS __stdcall xbox_NtCreateFile(
    PHANDLE FileHandle, ACCESS_MASK DesiredAccess,
    PXBOX_OBJECT_ATTRIBUTES ObjectAttributes, PXBOX_IO_STATUS_BLOCK IoStatusBlock,
    PLARGE_INTEGER AllocationSize, ULONG FileAttributes, ULONG ShareAccess,
    ULONG CreateDisposition, ULONG CreateOptions)
{
    WCHAR win_path[MAX_PATH];
    HANDLE h;
    DWORD flags_and_attrs = FILE_ATTRIBUTE_NORMAL;
    (void)AllocationSize;

    if (!FileHandle || !ObjectAttributes)
        return STATUS_INVALID_PARAMETER;

    /* The directory hint, as on POSIX: a partition device opened as a
     * directory is its filesystem (the rules table), not the device image
     * -- a title asking for free space opens the partition with
     * FILE_DIRECTORY_FILE | FILE_OPEN_FOR_FREE_SPACE_QUERY and wants the
     * volume, not the bytes. */
    const char *xbox_path = get_xbox_path(ObjectAttributes);
    /* The Music page's DJ mix and the player's own songs, as in the POSIX
     * backend below. A custom track's path is the host's, in the code page
     * its folder was listed in. */
    char music_path[MAX_PATH], custom_path[MAX_PATH];
    if (switch_music_override_path(xbox_path, music_path))
        xbox_path = music_path;
    int use_custom = !(CreateOptions & XBOX_FILE_DIRECTORY_FILE)
        && switch_custom_track_take(xbox_path, custom_path, sizeof custom_path);
    if (!(CreateOptions & XBOX_FILE_DIRECTORY_FILE))
        np_served_note(get_xbox_path(ObjectAttributes), use_custom ? custom_path : NULL,
                       xbox_path == music_path ? music_path : NULL);
    extern int g_xbox_translate_want_dir;
    g_xbox_translate_want_dir = (CreateOptions & XBOX_FILE_DIRECTORY_FILE) ? 1 : 0;
    BOOL tr = xbox_path && xbox_translate_path_at(ObjectAttributes->RootDirectory, xbox_path,
                                                  win_path, MAX_PATH);
    if (use_custom)
        tr = MultiByteToWideChar(CP_ACP, 0, custom_path, -1, win_path, MAX_PATH) != 0;
    g_xbox_translate_want_dir = 0;
    if (!tr) {
        xbox_log(XBOX_LOG_ERROR, XBOX_LOG_FILE, "NtCreateFile: path translation failed");
        return STATUS_OBJECT_PATH_NOT_FOUND;
    }

    /* FILE_DIRECTORY_FILE on something that exists but is a plain file: the
     * console answers STATUS_NOT_A_DIRECTORY, and a title that probes "is
     * this a folder?" that way needs to hear "no, it is a file" rather than
     * "the path does not exist" (the POSIX branch's ENOTDIR). */
    if ((CreateOptions & XBOX_FILE_DIRECTORY_FILE) &&
        GetFileAttributesW(win_path) != INVALID_FILE_ATTRIBUTES &&
        !(GetFileAttributesW(win_path) & FILE_ATTRIBUTE_DIRECTORY)) {
        NTSTATUS st = 0xC0000103u;   /* STATUS_NOT_A_DIRECTORY */
        fprintf(stderr, "  [FILE] open %s -> %S FAILED (a file, opened as a folder) opts=0x%X disp=%u -> 0x%08X\n",
                xbox_path ? xbox_path : "?", win_path, (unsigned)CreateOptions, (unsigned)CreateDisposition, (unsigned)st);
        if (IoStatusBlock) {
            IoStatusBlock->Status = st;
            IoStatusBlock->Information = 0;
        }
        return st;
    }

    if (CreateOptions & XBOX_FILE_DIRECTORY_FILE) {
        if (CreateDisposition == XBOX_FILE_CREATE || CreateDisposition == XBOX_FILE_OPEN_IF)
            CreateDirectoryW(win_path, NULL);
        /* Read access whatever was asked, as POSIX opens a directory
         * O_RDONLY: a directory handle is for listing and for asking about
         * the volume, and write access to one can be refused. */
        h = CreateFileW(win_path, GENERIC_READ | ((DesiredAccess & XBOX_DELETE) ? DELETE : 0),
            xbox_share_to_win32(ShareAccess), NULL, OPEN_EXISTING,
            FILE_FLAG_BACKUP_SEMANTICS, NULL);
    } else {
        DWORD access = xbox_access_to_win32(DesiredAccess);
        DWORD disp = xbox_disposition_to_win32(CreateDisposition);
        /* Creating or truncating implies writing (the POSIX backend's
         * O_CREAT/O_TRUNC -> O_RDWR): without it Windows refuses the open. */
        if (disp != OPEN_EXISTING && !(access & (GENERIC_WRITE | GENERIC_ALL | FILE_WRITE_DATA)))
            access |= GENERIC_WRITE;
        /* No FILE_FLAG_NO_BUFFERING for XBOX_FILE_NO_INTERMEDIATE_BUFFERING:
         * Windows then insists on host-sector-aligned buffers, offsets and
         * lengths, which a title's DVD-sector reads are not; POSIX ignores
         * the flag too. */
        if (FileAttributes & XBOX_FILE_ATTRIBUTE_READONLY)
            flags_and_attrs |= FILE_ATTRIBUTE_READONLY;
        h = CreateFileW(win_path, access, xbox_share_to_win32(ShareAccess), NULL,
                        disp, flags_and_attrs, NULL);
    }

    if (h == INVALID_HANDLE_VALUE) {
        DWORD err = GetLastError();
        /* Kept for the caller's trace. An NTSTATUS says "it did not open";
         * only the Win32 error distinguishes a title probing for a file that
         * is genuinely absent from one it cannot open because this runtime
         * already holds it open with a share mode the second open forbids --
         * and those need opposite responses. */
        g_xbox_last_file_error = (uint32_t)err;
        /* A warning, not a compiled-out trace: a failed open is how a title
         * silently decides a volume or asset is missing, and in a Release
         * build that decision was invisible. */
        NTSTATUS st;
        switch (err) {
            case ERROR_FILE_NOT_FOUND: st = STATUS_OBJECT_NAME_NOT_FOUND; break;
            case ERROR_PATH_NOT_FOUND: st = STATUS_OBJECT_PATH_NOT_FOUND; break;
            case ERROR_ACCESS_DENIED:  st = STATUS_ACCESS_DENIED; break;
            case ERROR_FILE_EXISTS:
            case ERROR_ALREADY_EXISTS: st = STATUS_OBJECT_NAME_COLLISION; break;
            case ERROR_DIRECTORY:      st = 0xC0000103u; break;   /* STATUS_NOT_A_DIRECTORY */
            default:                   st = STATUS_UNSUCCESSFUL; break;
        }
        fprintf(stderr, "  [FILE] open %s -> %S FAILED err=%u opts=0x%X disp=%u -> 0x%08X\n",
                xbox_path ? xbox_path : "?", win_path, (unsigned)err, (unsigned)CreateOptions,
                (unsigned)CreateDisposition, (unsigned)st);
        if (IoStatusBlock) {
            IoStatusBlock->Status = st;
            IoStatusBlock->Information = 0;
        }
        return st;
    }

    *FileHandle = h;
    if (IoStatusBlock) {
        IoStatusBlock->Status = STATUS_SUCCESS;
        IoStatusBlock->Information = (CreateDisposition == XBOX_FILE_CREATE) ? 2 : 1;
    }
    fprintf(stderr, "  [FILE] open %s -> %S (handle=%p, opts=0x%X)\n",
            xbox_path ? xbox_path : "?", win_path, h, (unsigned)CreateOptions);
    { extern void xbox_file_open_hook(const char *) __attribute__((weak));
      if (xbox_file_open_hook && xbox_path) xbox_file_open_hook(xbox_path); }
    return STATUS_SUCCESS;
}

/* Counted so the periodic kernel summary can say whether a title sitting on
 * a loading screen is loading (as on POSIX). */
unsigned long long g_read_bytes, g_read_calls;

NTSTATUS __stdcall xbox_NtReadFile(
    HANDLE FileHandle, HANDLE Event, PIO_APC_ROUTINE ApcRoutine, PVOID ApcContext,
    PXBOX_IO_STATUS_BLOCK IoStatusBlock, PVOID Buffer, ULONG Length,
    PLARGE_INTEGER ByteOffset)
{
    DWORD bytes_read = 0;
    BOOL result;
    OVERLAPPED ov;
    (void)ApcRoutine; (void)ApcContext;

    if (!IoStatusBlock)
        return STATUS_INVALID_PARAMETER;

    if (ByteOffset && ByteOffset->QuadPart >= 0) {
        memset(&ov, 0, sizeof(ov));
        ov.Offset = ByteOffset->LowPart;
        ov.OffsetHigh = ByteOffset->HighPart;
        result = ReadFile(FileHandle, Buffer, Length, &bytes_read, &ov);
    } else {
        result = ReadFile(FileHandle, Buffer, Length, &bytes_read, NULL);
    }

    if (result || GetLastError() == ERROR_HANDLE_EOF) {
        /* A short read leaves the rest of the buffer as the title found it;
         * on the console the sector padding reads as zero. JSRF reads
         * Media/Progress/Progress.dat (27776 bytes) as 28160 and parses to the
         * end of its buffer -- see the POSIX twin below. The count stays short. */
        if (bytes_read < Length) {
            LARGE_INTEGER pos;
            DWORD more;
            memset((uint8_t *)Buffer + bytes_read, 0, Length - bytes_read);
            /* Where the read stopped. A read past the end with an offset
             * does not move the file pointer, so the offset says. */
            pos.QuadPart = 0;
            if (ByteOffset && ByteOffset->QuadPart >= 0)
                pos.QuadPart = ByteOffset->QuadPart + bytes_read;
            else
                SetFilePointerEx(FileHandle, pos, &pos, FILE_CURRENT);
            more = partition_unwritten_bytes(FileHandle, (ULONGLONG)pos.QuadPart,
                                             Length - bytes_read);
            if (more) {
                bytes_read += more;
                pos.QuadPart += more;
                SetFilePointerEx(FileHandle, pos, NULL, FILE_BEGIN);
            }
        }
        if (bytes_read > 0) { g_read_bytes += bytes_read; g_read_calls++; }
        IoStatusBlock->Information = bytes_read;
        if (bytes_read == 0 && Length > 0) {
            IoStatusBlock->Status = STATUS_END_OF_FILE;
            return STATUS_END_OF_FILE;
        }
        IoStatusBlock->Status = STATUS_SUCCESS;
        if (Event) SetEvent(Event);
        return STATUS_SUCCESS;
    }

    XBOX_TRACE(XBOX_LOG_FILE, "NtReadFile(handle=%p, len=%u) failed err=%u",
               FileHandle, Length, GetLastError());
    IoStatusBlock->Status = STATUS_UNSUCCESSFUL;
    IoStatusBlock->Information = 0;
    return STATUS_UNSUCCESSFUL;
}

NTSTATUS __stdcall xbox_NtWriteFile(
    HANDLE FileHandle, HANDLE Event, PIO_APC_ROUTINE ApcRoutine, PVOID ApcContext,
    PXBOX_IO_STATUS_BLOCK IoStatusBlock, PVOID Buffer, ULONG Length,
    PLARGE_INTEGER ByteOffset)
{
    DWORD bytes_written = 0;
    BOOL result;
    OVERLAPPED ov;
    (void)ApcRoutine; (void)ApcContext;

    if (!IoStatusBlock)
        return STATUS_INVALID_PARAMETER;

    if (ByteOffset && ByteOffset->QuadPart >= 0) {
        memset(&ov, 0, sizeof(ov));
        ov.Offset = ByteOffset->LowPart;
        ov.OffsetHigh = ByteOffset->HighPart;
        result = WriteFile(FileHandle, Buffer, Length, &bytes_written, &ov);
    } else {
        result = WriteFile(FileHandle, Buffer, Length, &bytes_written, NULL);
    }

    if (result) {
        IoStatusBlock->Status = STATUS_SUCCESS;
        IoStatusBlock->Information = bytes_written;
        if (Event) SetEvent(Event);
        return STATUS_SUCCESS;
    }

    XBOX_TRACE(XBOX_LOG_FILE, "NtWriteFile(handle=%p, len=%u) failed err=%u",
               FileHandle, Length, GetLastError());
    IoStatusBlock->Status = STATUS_UNSUCCESSFUL;
    IoStatusBlock->Information = 0;
    return STATUS_UNSUCCESSFUL;
}

NTSTATUS __stdcall xbox_NtClose(HANDLE Handle)
{
    XBOX_TRACE(XBOX_LOG_FILE, "NtClose(handle=%p)", Handle);
    if (Handle && Handle != INVALID_HANDLE_VALUE) {
        xbox_dir_context_release(Handle);
        CloseHandle(Handle);
        return STATUS_SUCCESS;
    }
    return STATUS_INVALID_HANDLE;
}

NTSTATUS __stdcall xbox_NtDeleteFile(PXBOX_OBJECT_ATTRIBUTES ObjectAttributes)
{
    WCHAR win_path[MAX_PATH];
    if (!translate_obj_path(ObjectAttributes, win_path, MAX_PATH))
        return STATUS_OBJECT_PATH_NOT_FOUND;
    if (GetFileAttributesW(win_path) == INVALID_FILE_ATTRIBUTES)
        return STATUS_OBJECT_NAME_NOT_FOUND;
    if (!delete_allowed(win_path))
        return STATUS_ACCESS_DENIED;
    if (DeleteFileW(win_path))    return STATUS_SUCCESS;
    if (RemoveDirectoryW(win_path)) return STATUS_SUCCESS;
    return STATUS_OBJECT_NAME_NOT_FOUND;
}

NTSTATUS __stdcall xbox_NtQueryInformationFile(
    HANDLE FileHandle, PXBOX_IO_STATUS_BLOCK IoStatusBlock,
    PVOID FileInformation, ULONG Length, XBOX_FILE_INFORMATION_CLASS FileInformationClass)
{
    (void)Length;
    if (!IoStatusBlock || !FileInformation)
        return STATUS_INVALID_PARAMETER;

    switch (FileInformationClass) {
        case XboxFileBasicInformation: {
            PXBOX_FILE_BASIC_INFORMATION info = (PXBOX_FILE_BASIC_INFORMATION)FileInformation;
            BY_HANDLE_FILE_INFORMATION fi;
            if (!GetFileInformationByHandle(FileHandle, &fi))
                return STATUS_UNSUCCESSFUL;
            info->CreationTime.LowPart    = fi.ftCreationTime.dwLowDateTime;
            info->CreationTime.HighPart   = fi.ftCreationTime.dwHighDateTime;
            info->LastAccessTime.LowPart  = fi.ftLastAccessTime.dwLowDateTime;
            info->LastAccessTime.HighPart = fi.ftLastAccessTime.dwHighDateTime;
            info->LastWriteTime.LowPart   = fi.ftLastWriteTime.dwLowDateTime;
            info->LastWriteTime.HighPart  = fi.ftLastWriteTime.dwHighDateTime;
            info->ChangeTime = info->LastWriteTime;
            info->FileAttributes = fi.dwFileAttributes;
            IoStatusBlock->Status = STATUS_SUCCESS;
            IoStatusBlock->Information = sizeof(XBOX_FILE_BASIC_INFORMATION);
            return STATUS_SUCCESS;
        }
        case XboxFileStandardInformation: {
            PXBOX_FILE_STANDARD_INFORMATION info = (PXBOX_FILE_STANDARD_INFORMATION)FileInformation;
            BY_HANDLE_FILE_INFORMATION fi;
            if (!GetFileInformationByHandle(FileHandle, &fi))
                return STATUS_UNSUCCESSFUL;
            info->AllocationSize.QuadPart = ((LONGLONG)fi.nFileSizeHigh << 32) | fi.nFileSizeLow;
            info->AllocationSize.QuadPart = (info->AllocationSize.QuadPart + 4095) & ~4095LL;
            info->EndOfFile.QuadPart = ((LONGLONG)fi.nFileSizeHigh << 32) | fi.nFileSizeLow;
            info->NumberOfLinks = fi.nNumberOfLinks;
            info->DeletePending = FALSE;
            info->Directory = (fi.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) ? TRUE : FALSE;
            IoStatusBlock->Status = STATUS_SUCCESS;
            IoStatusBlock->Information = sizeof(XBOX_FILE_STANDARD_INFORMATION);
            return STATUS_SUCCESS;
        }
        case XboxFilePositionInformation: {
            PXBOX_FILE_POSITION_INFORMATION info = (PXBOX_FILE_POSITION_INFORMATION)FileInformation;
            LARGE_INTEGER pos, zero;
            zero.QuadPart = 0;
            if (!SetFilePointerEx(FileHandle, zero, &pos, FILE_CURRENT))
                return STATUS_UNSUCCESSFUL;
            info->CurrentByteOffset = pos;
            IoStatusBlock->Status = STATUS_SUCCESS;
            IoStatusBlock->Information = sizeof(XBOX_FILE_POSITION_INFORMATION);
            return STATUS_SUCCESS;
        }
        case XboxFileNetworkOpenInformation: {
            PXBOX_FILE_NETWORK_OPEN_INFORMATION info = (PXBOX_FILE_NETWORK_OPEN_INFORMATION)FileInformation;
            BY_HANDLE_FILE_INFORMATION fi;
            if (!GetFileInformationByHandle(FileHandle, &fi))
                return STATUS_UNSUCCESSFUL;
            info->CreationTime.LowPart    = fi.ftCreationTime.dwLowDateTime;
            info->CreationTime.HighPart   = fi.ftCreationTime.dwHighDateTime;
            info->LastAccessTime.LowPart  = fi.ftLastAccessTime.dwLowDateTime;
            info->LastAccessTime.HighPart = fi.ftLastAccessTime.dwHighDateTime;
            info->LastWriteTime.LowPart   = fi.ftLastWriteTime.dwLowDateTime;
            info->LastWriteTime.HighPart  = fi.ftLastWriteTime.dwHighDateTime;
            info->ChangeTime = info->LastWriteTime;
            info->EndOfFile.QuadPart = ((LONGLONG)fi.nFileSizeHigh << 32) | fi.nFileSizeLow;
            info->AllocationSize.QuadPart = (info->EndOfFile.QuadPart + 4095) & ~4095LL;
            info->FileAttributes = fi.dwFileAttributes;
            IoStatusBlock->Status = STATUS_SUCCESS;
            IoStatusBlock->Information = sizeof(XBOX_FILE_NETWORK_OPEN_INFORMATION);
            return STATUS_SUCCESS;
        }
        default:
            xbox_log(XBOX_LOG_WARN, XBOX_LOG_FILE,
                "NtQueryInformationFile: unhandled class %d", FileInformationClass);
            return STATUS_NOT_IMPLEMENTED;
    }
}

NTSTATUS __stdcall xbox_NtSetInformationFile(
    HANDLE FileHandle, PXBOX_IO_STATUS_BLOCK IoStatusBlock,
    PVOID FileInformation, ULONG Length, XBOX_FILE_INFORMATION_CLASS FileInformationClass)
{
    (void)Length;
    if (!IoStatusBlock || !FileInformation)
        return STATUS_INVALID_PARAMETER;

    switch (FileInformationClass) {
        case XboxFilePositionInformation: {
            PXBOX_FILE_POSITION_INFORMATION info = (PXBOX_FILE_POSITION_INFORMATION)FileInformation;
            if (!SetFilePointerEx(FileHandle, info->CurrentByteOffset, NULL, FILE_BEGIN)) {
                xbox_log(XBOX_LOG_WARN, XBOX_LOG_FILE,
                    "SetFilePosition failed: offset=%lld err=%u",
                    (long long)info->CurrentByteOffset.QuadPart, GetLastError());
                return STATUS_UNSUCCESSFUL;
            }
            IoStatusBlock->Status = STATUS_SUCCESS;
            return STATUS_SUCCESS;
        }
        case XboxFileEndOfFileInformation: {
            PXBOX_FILE_END_OF_FILE_INFORMATION info = (PXBOX_FILE_END_OF_FILE_INFORMATION)FileInformation;
            LARGE_INTEGER cur, zero = {0};
            SetFilePointerEx(FileHandle, zero, &cur, FILE_CURRENT);
            SetFilePointerEx(FileHandle, info->EndOfFile, NULL, FILE_BEGIN);
            if (!SetEndOfFile(FileHandle)) {
                xbox_log(XBOX_LOG_WARN, XBOX_LOG_FILE,
                    "SetEndOfFile failed: size=%lld err=%u",
                    (long long)info->EndOfFile.QuadPart, GetLastError());
                SetFilePointerEx(FileHandle, cur, NULL, FILE_BEGIN);
                return STATUS_UNSUCCESSFUL;
            }
            if (cur.QuadPart <= info->EndOfFile.QuadPart)
                SetFilePointerEx(FileHandle, cur, NULL, FILE_BEGIN);
            IoStatusBlock->Status = STATUS_SUCCESS;
            return STATUS_SUCCESS;
        }
        case XboxFileAllocationInformation: {
            /* Reserve space for a file. Halo's save path calls this before
             * writing, and an unimplemented class here returned
             * STATUS_NOT_IMPLEMENTED, which the title turned into DOS error
             * 317 and reported as "couldn't open or create saved game file".
             *
             * Same payload shape as EndOfFile: one LARGE_INTEGER. Windows
             * FileAllocationInfo is the direct equivalent; if the filesystem
             * declines it, fall back to setting the size, since the caller
             * only needs the space to exist. */
            PXBOX_FILE_END_OF_FILE_INFORMATION info =
                (PXBOX_FILE_END_OF_FILE_INFORMATION)FileInformation;
            FILE_ALLOCATION_INFO fai;
            fai.AllocationSize = info->EndOfFile;
            if (!SetFileInformationByHandle(FileHandle, FileAllocationInfo,
                                            &fai, sizeof(fai))) {
                LARGE_INTEGER cur, zero = {0};
                SetFilePointerEx(FileHandle, zero, &cur, FILE_CURRENT);
                SetFilePointerEx(FileHandle, info->EndOfFile, NULL, FILE_BEGIN);
                SetEndOfFile(FileHandle);
                SetFilePointerEx(FileHandle, cur, NULL, FILE_BEGIN);
            }
            IoStatusBlock->Status = STATUS_SUCCESS;
            return STATUS_SUCCESS;
        }
        case XboxFileDispositionInformation: {
            PXBOX_FILE_DISPOSITION_INFORMATION info = (PXBOX_FILE_DISPOSITION_INFORMATION)FileInformation;
            FILE_DISPOSITION_INFO fdi;
            WCHAR path[MAX_PATH];
            fdi.DeleteFile = info->DeleteFile;
            if (info->DeleteFile) {
                DWORD n = GetFinalPathNameByHandleW(FileHandle, path, MAX_PATH, FILE_NAME_NORMALIZED);
                if (n == 0 || n >= MAX_PATH || !delete_allowed(path)) {
                    IoStatusBlock->Status = STATUS_ACCESS_DENIED;
                    return STATUS_ACCESS_DENIED;
                }
            }
            if (!SetFileInformationByHandle(FileHandle, FileDispositionInfo, &fdi, sizeof(fdi))) {
                fprintf(stderr, "  [FILE] delete FAILED err=%u\n", (unsigned)GetLastError());
                IoStatusBlock->Status = STATUS_UNSUCCESSFUL;
                return STATUS_UNSUCCESSFUL;
            }
            IoStatusBlock->Status = STATUS_SUCCESS;
            return STATUS_SUCCESS;
        }
        case XboxFileBasicInformation: {
            PXBOX_FILE_BASIC_INFORMATION info = (PXBOX_FILE_BASIC_INFORMATION)FileInformation;
            FILETIME ct, at, wt;
            ct.dwLowDateTime = info->CreationTime.LowPart;
            ct.dwHighDateTime = info->CreationTime.HighPart;
            at.dwLowDateTime = info->LastAccessTime.LowPart;
            at.dwHighDateTime = info->LastAccessTime.HighPart;
            wt.dwLowDateTime = info->LastWriteTime.LowPart;
            wt.dwHighDateTime = info->LastWriteTime.HighPart;
            /* A time of zero means "leave it unchanged" in NT's semantics; set
             * literally it would date the file 1601. */
            SetFileTime(FileHandle,
                        info->CreationTime.QuadPart ? &ct : NULL,
                        info->LastAccessTime.QuadPart ? &at : NULL,
                        info->LastWriteTime.QuadPart ? &wt : NULL);
            IoStatusBlock->Status = STATUS_SUCCESS;
            return STATUS_SUCCESS;
        }
        default:
            /* stderr, not xbox_log: WARN is filtered out by default, and an
             * unimplemented info class is exactly the kind of silent gap that
             * surfaces far away. Halo's save path hits one, gets
             * STATUS_NOT_IMPLEMENTED, converts it to DOS error 317 and asserts
             * "couldn't open or create saved game file". */
            fprintf(stderr, "  [FILE] NtSetInformationFile: unhandled class %d\n",
                    (int)FileInformationClass);
            fflush(stderr);
            return STATUS_NOT_IMPLEMENTED;
    }
}

/* Xbox volume geometry.
 *
 * FATX uses 16 KB clusters: 512-byte sectors, 32 sectors per cluster. That is
 * not cosmetic. A title's CRT startup asks for FileFsSizeInformation and
 * multiplies SectorsPerAllocationUnit by BytesPerSector, then *requires* the
 * product to equal the cluster size it was built for. Half-Life 2 checks for
 * 0x4000 and returns STATUS_DEVICE_NOT_READY (0xC000014F) otherwise, which
 * aborts CRT init before main ever runs -- the process then exits cleanly,
 * which reads as a title that did nothing rather than one that failed.
 *
 * Reporting the host's PC-typical 4 KB cluster (512 x 8) fails that check. */

NTSTATUS __stdcall xbox_NtQueryVolumeInformationFile(
    HANDLE FileHandle, PXBOX_IO_STATUS_BLOCK IoStatusBlock,
    PVOID FsInformation, ULONG Length, XBOX_FS_INFORMATION_CLASS FsInformationClass)
{
    (void)Length;
    if (!IoStatusBlock || !FsInformation)
        return STATUS_INVALID_PARAMETER;

    switch (FsInformationClass) {
        case XboxFileFsSizeInformation: {
            PXBOX_FILE_FS_SIZE_INFORMATION info = (PXBOX_FILE_FS_SIZE_INFORMATION)FsInformation;
            ULARGE_INTEGER free_bytes, total_bytes, total_free;
            WCHAR vol[MAX_PATH];
            const WCHAR *where = NULL;
            DWORD vl = GetFinalPathNameByHandleW(FileHandle, vol, MAX_PATH, FILE_NAME_NORMALIZED);
            if (vl && vl < MAX_PATH) where = vol;
            if (GetDiskFreeSpaceExW(where, &free_bytes, &total_bytes, &total_free)
                || GetDiskFreeSpaceExW(NULL, &free_bytes, &total_bytes, &total_free)) {
                info->BytesPerSector = XBOX_BYTES_PER_SECTOR;
                info->SectorsPerAllocationUnit = XBOX_SECTORS_PER_CLUSTER;
                ULONGLONG cs = (ULONGLONG)info->BytesPerSector * info->SectorsPerAllocationUnit;
                ULONGLONG total = total_bytes.QuadPart, avail = free_bytes.QuadPart;
                /* Console-sized volumes, not the host's: a title does its
                 * free-space arithmetic in 32 bits sized for a 750 MB cache
                 * partition, and JSRF's cache builder concluded a big host
                 * disk had no room and looped looking for a set to evict. */
                if (total > 0x2EE00000ull) total = 0x2EE00000ull;
                if (avail > total) avail = total;
                info->TotalAllocationUnits.QuadPart = total / cs;
                info->AvailableAllocationUnits.QuadPart = avail / cs;
                { static int n;
                  if (n++ < 12)
                      fprintf(stderr, "  [FILE] free space on %S: %llu of %llu units of %u bytes\n",
                              where ? where : L"(current drive)",
                              (unsigned long long)info->AvailableAllocationUnits.QuadPart,
                              (unsigned long long)info->TotalAllocationUnits.QuadPart,
                              (unsigned)(info->BytesPerSector * info->SectorsPerAllocationUnit)); }
            } else {
                info->BytesPerSector = XBOX_BYTES_PER_SECTOR;
                info->SectorsPerAllocationUnit = XBOX_SECTORS_PER_CLUSTER;
                info->TotalAllocationUnits.QuadPart = 1048576;
                info->AvailableAllocationUnits.QuadPart = 524288;
            }
            IoStatusBlock->Status = STATUS_SUCCESS;
            IoStatusBlock->Information = sizeof(XBOX_FILE_FS_SIZE_INFORMATION);
            return STATUS_SUCCESS;
        }
        default:
            xbox_log(XBOX_LOG_WARN, XBOX_LOG_FILE,
                "NtQueryVolumeInformationFile: unhandled class %d", FsInformationClass);
            return STATUS_NOT_IMPLEMENTED;
    }
}

NTSTATUS __stdcall xbox_NtFlushBuffersFile(HANDLE FileHandle, PXBOX_IO_STATUS_BLOCK IoStatusBlock)
{
    FlushFileBuffers(FileHandle);
    if (IoStatusBlock) {
        IoStatusBlock->Status = STATUS_SUCCESS;
        IoStatusBlock->Information = 0;
    }
    return STATUS_SUCCESS;
}

NTSTATUS __stdcall xbox_NtQueryFullAttributesFile(
    PXBOX_OBJECT_ATTRIBUTES ObjectAttributes,
    PXBOX_FILE_NETWORK_OPEN_INFORMATION FileInformation)
{
    WCHAR win_path[MAX_PATH];
    WIN32_FILE_ATTRIBUTE_DATA fad;

    if (!FileInformation)
        return STATUS_INVALID_PARAMETER;
    if (!translate_obj_path(ObjectAttributes, win_path, MAX_PATH))
        return STATUS_OBJECT_PATH_NOT_FOUND;

    if (!GetFileAttributesExW(win_path, GetFileExInfoStandard, &fad)) {
        DWORD err = GetLastError();
        if (err == ERROR_FILE_NOT_FOUND || err == ERROR_PATH_NOT_FOUND)
            return STATUS_OBJECT_NAME_NOT_FOUND;
        return STATUS_UNSUCCESSFUL;
    }

    FileInformation->CreationTime.LowPart    = fad.ftCreationTime.dwLowDateTime;
    FileInformation->CreationTime.HighPart   = fad.ftCreationTime.dwHighDateTime;
    FileInformation->LastAccessTime.LowPart  = fad.ftLastAccessTime.dwLowDateTime;
    FileInformation->LastAccessTime.HighPart = fad.ftLastAccessTime.dwHighDateTime;
    FileInformation->LastWriteTime.LowPart   = fad.ftLastWriteTime.dwLowDateTime;
    FileInformation->LastWriteTime.HighPart  = fad.ftLastWriteTime.dwHighDateTime;
    FileInformation->ChangeTime = FileInformation->LastWriteTime;
    FileInformation->EndOfFile.QuadPart = ((LONGLONG)fad.nFileSizeHigh << 32) | fad.nFileSizeLow;
    FileInformation->AllocationSize.QuadPart = (FileInformation->EndOfFile.QuadPart + 4095) & ~4095LL;
    FileInformation->FileAttributes = fad.dwFileAttributes;
    return STATUS_SUCCESS;
}

#define MAX_DIR_CONTEXTS 64
typedef struct {
    HANDLE file_handle;
    HANDLE find_handle;
    BOOL   first_done;
    WIN32_FIND_DATAW find_data;
} DIR_CONTEXT;

static DIR_CONTEXT s_dir_contexts[MAX_DIR_CONTEXTS];
static CRITICAL_SECTION s_dir_cs;
static BOOL s_dir_cs_init = FALSE;

static DIR_CONTEXT* find_or_create_dir_context(HANDLE FileHandle, BOOL create)
{
    if (!s_dir_cs_init) { InitializeCriticalSection(&s_dir_cs); s_dir_cs_init = TRUE; }
    EnterCriticalSection(&s_dir_cs);
    for (int i = 0; i < MAX_DIR_CONTEXTS; i++) {
        if (s_dir_contexts[i].file_handle == FileHandle && s_dir_contexts[i].find_handle != NULL) {
            LeaveCriticalSection(&s_dir_cs);
            return &s_dir_contexts[i];
        }
    }
    if (!create) { LeaveCriticalSection(&s_dir_cs); return NULL; }
    for (int i = 0; i < MAX_DIR_CONTEXTS; i++) {
        if (s_dir_contexts[i].find_handle == NULL) {
            s_dir_contexts[i].file_handle = FileHandle;
            s_dir_contexts[i].first_done = FALSE;
            LeaveCriticalSection(&s_dir_cs);
            return &s_dir_contexts[i];
        }
    }
    LeaveCriticalSection(&s_dir_cs);
    return NULL;
}

/* Item 17's protection lives in the POSIX backend (the #else half
 * of this file); on Windows there is no side file, so the bridge's
 * close note and the HUD's notice have nothing to say. */
void xbox_save_protect_note_close(HANDLE Handle) { (void)Handle; }
int xbox_save_protect_notice(char *out, size_t n) { (void)out; (void)n; return 0; }

/* See the POSIX twin below: a closed directory handle's enumeration must not
 * outlive it, or the next handle given the same value continues it. */
void xbox_dir_context_release(HANDLE FileHandle)
{
    if (!s_dir_cs_init || !FileHandle) return;
    EnterCriticalSection(&s_dir_cs);
    for (int i = 0; i < MAX_DIR_CONTEXTS; i++) {
        if (s_dir_contexts[i].file_handle != FileHandle) continue;
        if (s_dir_contexts[i].find_handle && s_dir_contexts[i].find_handle != INVALID_HANDLE_VALUE)
            FindClose(s_dir_contexts[i].find_handle);
        s_dir_contexts[i].find_handle = NULL;
        s_dir_contexts[i].file_handle = NULL;
        s_dir_contexts[i].first_done = FALSE;
    }
    LeaveCriticalSection(&s_dir_cs);
}

NTSTATUS __stdcall xbox_NtQueryDirectoryFile(
    HANDLE FileHandle, HANDLE Event, PIO_APC_ROUTINE ApcRoutine, PVOID ApcContext,
    PXBOX_IO_STATUS_BLOCK IoStatusBlock, PVOID FileInformation, ULONG Length,
    PXBOX_ANSI_STRING FileName, BOOLEAN RestartScan)
{
    DIR_CONTEXT* ctx;
    BOOL more = TRUE;
    PXBOX_FILE_DIRECTORY_INFORMATION entry;
    (void)Event; (void)ApcRoutine; (void)ApcContext;

    if (!IoStatusBlock || !FileInformation)
        return STATUS_INVALID_PARAMETER;

    ctx = find_or_create_dir_context(FileHandle, TRUE);
    if (!ctx)
        return STATUS_INSUFFICIENT_RESOURCES;

    if (RestartScan || !ctx->first_done) {
        if (ctx->find_handle && ctx->find_handle != INVALID_HANDLE_VALUE) {
            FindClose(ctx->find_handle);
            ctx->find_handle = NULL;
        }
        WCHAR search_path[MAX_PATH];
        WCHAR dir_path[MAX_PATH];
        DWORD path_len = GetFinalPathNameByHandleW(FileHandle, dir_path, MAX_PATH,
                                                   FILE_NAME_NORMALIZED);
        if (path_len == 0 || path_len >= MAX_PATH) {
            IoStatusBlock->Status = STATUS_UNSUCCESSFUL;
            return STATUS_UNSUCCESSFUL;
        }
        WCHAR* clean_path = dir_path;
        if (wcsncmp(clean_path, L"\\\\?\\", 4) == 0)
            clean_path += 4;
        if (FileName && FileName->Buffer) {
            WCHAR pattern_wide[MAX_PATH];
            MultiByteToWideChar(CP_ACP, 0, FileName->Buffer, FileName->Length,
                                pattern_wide, MAX_PATH);
            pattern_wide[FileName->Length] = L'\0';
            swprintf_s(search_path, MAX_PATH, L"%s\\%s", clean_path, pattern_wide);
        } else {
            swprintf_s(search_path, MAX_PATH, L"%s\\*", clean_path);
        }
        ctx->find_handle = FindFirstFileW(search_path, &ctx->find_data);
        if (ctx->find_handle == INVALID_HANDLE_VALUE) {
            ctx->find_handle = NULL;
            IoStatusBlock->Status = STATUS_NO_MORE_FILES;
            return STATUS_NO_MORE_FILES;
        }
        ctx->first_done = TRUE;
    } else {
        more = FindNextFileW(ctx->find_handle, &ctx->find_data);
    }
    /* FATX has no "." and "..": see the POSIX twin below. */
    while (more && (!wcscmp(ctx->find_data.cFileName, L".")
                    || !wcscmp(ctx->find_data.cFileName, L"..")))
        more = FindNextFileW(ctx->find_handle, &ctx->find_data);
    if (!more) {
        FindClose(ctx->find_handle);
        ctx->find_handle = NULL;
        ctx->file_handle = NULL;
        IoStatusBlock->Status = STATUS_NO_MORE_FILES;
        return STATUS_NO_MORE_FILES;
    }

    entry = (PXBOX_FILE_DIRECTORY_INFORMATION)FileInformation;
    memset(entry, 0, Length);
    char filename_ansi[MAX_PATH];
    int name_len = WideCharToMultiByte(CP_ACP, 0, ctx->find_data.cFileName, -1,
                                       filename_ansi, MAX_PATH, NULL, NULL);
    if (name_len > 0) name_len--;

    entry->NextEntryOffset = 0;
    entry->FileIndex = 0;
    entry->CreationTime.LowPart   = ctx->find_data.ftCreationTime.dwLowDateTime;
    entry->CreationTime.HighPart  = ctx->find_data.ftCreationTime.dwHighDateTime;
    entry->LastAccessTime.LowPart = ctx->find_data.ftLastAccessTime.dwLowDateTime;
    entry->LastAccessTime.HighPart = ctx->find_data.ftLastAccessTime.dwHighDateTime;
    entry->LastWriteTime.LowPart  = ctx->find_data.ftLastWriteTime.dwLowDateTime;
    entry->LastWriteTime.HighPart = ctx->find_data.ftLastWriteTime.dwHighDateTime;
    entry->ChangeTime = entry->LastWriteTime;
    entry->EndOfFile.QuadPart = ((LONGLONG)ctx->find_data.nFileSizeHigh << 32) | ctx->find_data.nFileSizeLow;
    entry->AllocationSize.QuadPart = (entry->EndOfFile.QuadPart + 4095) & ~4095LL;
    entry->FileAttributes = ctx->find_data.dwFileAttributes;
    entry->FileNameLength = name_len;
    {
        ULONG header_size = (ULONG)((ULONG_PTR)&((PXBOX_FILE_DIRECTORY_INFORMATION)0)->FileName);
        if (name_len > 0 && (header_size + name_len) <= Length)
            memcpy(entry->FileName, filename_ansi, name_len);
        IoStatusBlock->Status = STATUS_SUCCESS;
        IoStatusBlock->Information = header_size + name_len;
    }
    return STATUS_SUCCESS;
}

/* ======================================================================== */
#else /* !_WIN32 */
/* ====================  POSIX backend  =================================== */
uint32_t g_xbox_last_file_error;
uint32_t xbox_LastFileError(void) { return g_xbox_last_file_error; }
/* ======================================================================== */

/* Convert Xbox access mask + disposition to POSIX open() flags. */
static int posix_open_flags(ACCESS_MASK access, ULONG disposition)
{
    int wantWrite = (access & (XBOX_GENERIC_WRITE | XBOX_GENERIC_ALL |
                               XBOX_FILE_WRITE_DATA | XBOX_FILE_APPEND_DATA)) != 0;
    int rw = wantWrite ? O_RDWR : O_RDONLY;
    int extra;

    switch (disposition) {
        case XBOX_FILE_SUPERSEDE:    extra = O_CREAT | O_TRUNC; break;
        case XBOX_FILE_OPEN:         extra = 0;                 break;
        case XBOX_FILE_CREATE:       extra = O_CREAT | O_EXCL;  break;
        case XBOX_FILE_OPEN_IF:      extra = O_CREAT;           break;
        case XBOX_FILE_OVERWRITE:    extra = O_TRUNC;           break;
        case XBOX_FILE_OVERWRITE_IF: extra = O_CREAT | O_TRUNC; break;
        default:                     extra = 0;                 break;
    }
    /* O_TRUNC / O_CREAT imply write intent */
    if ((extra & (O_TRUNC | O_CREAT)) && rw == O_RDONLY)
        rw = O_RDWR;
    if (access & XBOX_FILE_APPEND_DATA)
        extra |= O_APPEND;
    return rw | extra;
}

static void unix_to_filetime(time_t sec, long nsec, LARGE_INTEGER* out)
{
    /* 100-ns ticks since 1601-01-01 */
    ULONGLONG t = 116444736000000000ULL
                + (ULONGLONG)sec * 10000000ULL
                + (ULONGLONG)nsec / 100ULL;
    out->LowPart  = (DWORD)(t & 0xFFFFFFFFULL);
    out->HighPart = (LONG)(t >> 32);
}

static ULONG mode_to_xbox_attrs(mode_t m)
{
    ULONG a = 0;
    if (S_ISDIR(m))      a |= XBOX_FILE_ATTRIBUTE_DIRECTORY;
    if (!(m & S_IWUSR))  a |= XBOX_FILE_ATTRIBUTE_READONLY;
    if (a == 0)          a = XBOX_FILE_ATTRIBUTE_NORMAL;
    return a;
}

static NTSTATUS errno_to_status(int e)
{
    switch (e) {
        case ENOENT:  return STATUS_OBJECT_NAME_NOT_FOUND;
        case ENOTDIR: return STATUS_OBJECT_PATH_NOT_FOUND;
        case EACCES:
        case EPERM:   return STATUS_ACCESS_DENIED;
        case EEXIST:  return STATUS_OBJECT_NAME_COLLISION;
        case ENOMEM:  return STATUS_NO_MEMORY;
        default:      return STATUS_UNSUCCESSFUL;
    }
}

/* Every delete a title makes ends here, by path or through an open handle.
 * Said each time, because the title asks for few and a wrong one costs the
 * player files. */
static NTSTATUS posix_delete(const char *host_path)
{
    struct stat st;
    int rc;

    if (lstat(host_path, &st) != 0)
        return errno_to_status(errno);
    if (!xbox_path_deletable(host_path)) {
        fprintf(stderr, "  [FILE] delete %s REFUSED: outside the save folders\n", host_path);
        return STATUS_ACCESS_DENIED;
    }
    rc = S_ISDIR(st.st_mode) ? rmdir(host_path) : unlink(host_path);
    if (rc != 0) {
        int e = errno;
        fprintf(stderr, "  [FILE] delete %s FAILED errno=%d\n", host_path, e);
        return errno_to_status(e);
    }
    fprintf(stderr, "  [FILE] delete %s\n", host_path);
    return STATUS_SUCCESS;
}

#if defined(__SWITCH__)
/* An fd for a directory handle: a read-only open of an empty file kept
 * beside the game folder for the purpose. */
static int switch_dir_fd(void)
{
#ifdef SWITCH_BASE
    static const char ph[] = SWITCH_BASE "/.dir-handle";
#else
    static const char ph[] = "sdmc:/switch/jsrf-encore/.dir-handle";
#endif
    int fd = open(ph, O_RDONLY);
    if (fd < 0) {
        int c = open(ph, O_WRONLY | O_CREAT, 0644);
        if (c >= 0) close(c);
        fd = open(ph, O_RDONLY);
    }
    return fd;
}
#endif

/* Item 17, POSIX side: the handles of side-file writes still open,
 * so NtClose can say the protected-save line for the write that just
 * landed. A handful is plenty: the game writes its one save through
 * one handle at a time. Unlocked, like the I/O totals above -- a lost
 * entry costs the log line, never the protection. */
static HANDLE s_sp_side_handles[16];

static void sp_side_handle_add(HANDLE h)
{
    int i;
    if (!h) return;
    for (i = 0; i < 16; i++)
        if (!s_sp_side_handles[i]) { s_sp_side_handles[i] = h; return; }
}

static int sp_side_handle_take(HANDLE h)
{
    int i;
    for (i = 0; i < 16; i++)
        if (s_sp_side_handles[i] == h) { s_sp_side_handles[i] = NULL; return 1; }
    return 0;
}

/* The protected-save notice's deadline (Review 3): the protection
 * used to run the whole session with nothing on screen and its log
 * line on a close path the guest never takes. The line is now said
 * from xbox_save_protect_note_close, which both close paths call,
 * and the notice stays up for a few seconds from the same moment. */
static volatile uint64_t s_sp_notice_until_us;

void xbox_save_protect_note_close(HANDLE Handle)
{
    if (!sp_side_handle_take(Handle)) return;
    fprintf(stderr, "[SAVE] protected: the game saved after a jump; written to "
                    "JSRFDATA.SAV.jumped, your save is unchanged\n");
    __atomic_store_n(&s_sp_notice_until_us,
                     io_now_us() + 6000000ull, __ATOMIC_RELEASE);
}

int xbox_save_protect_notice(char *out, size_t n)
{
    if (!out || n == 0) return 0;
    if (io_now_us() >= __atomic_load_n(&s_sp_notice_until_us, __ATOMIC_ACQUIRE))
        return 0;
    snprintf(out, n, "SAVE PROTECTED - WRITTEN TO JSRFDATA.SAV.JUMPED INSTEAD");
    return 1;
}

NTSTATUS __stdcall xbox_NtCreateFile(
    PHANDLE FileHandle, ACCESS_MASK DesiredAccess,
    PXBOX_OBJECT_ATTRIBUTES ObjectAttributes, PXBOX_IO_STATUS_BLOCK IoStatusBlock,
    PLARGE_INTEGER AllocationSize, ULONG FileAttributes, ULONG ShareAccess,
    ULONG CreateDisposition, ULONG CreateOptions)
{
    char host_path[MAX_PATH];
    (void)AllocationSize; (void)FileAttributes; (void)ShareAccess;

    if (!FileHandle || !ObjectAttributes)
        return STATUS_INVALID_PARAMETER;
    uint64_t io_t0_ = io_now_us();

    const char* xbox_path = get_xbox_path(ObjectAttributes);
    char music_path[MAX_PATH];
    if (switch_music_override_path(xbox_path, music_path))
        xbox_path = music_path;
    /* An armed custom track names its file by absolute host path, so
     * its open bypasses guest-path translation below. Only a plain
     * file open can be the carrier stream. (The mix override is at 0
     * whenever a pick is pending -- the pick's commit clears it -- so
     * the path matched here is the guest's own.) */
    char custom_path[MAX_PATH];
    int use_custom = !(CreateOptions & XBOX_FILE_DIRECTORY_FILE)
        && switch_custom_track_take(xbox_path, custom_path, sizeof custom_path);
    if (!(CreateOptions & XBOX_FILE_DIRECTORY_FILE))
        np_served_note(get_xbox_path(ObjectAttributes), use_custom ? custom_path : NULL,
                       xbox_path == music_path ? music_path : NULL);
    extern int g_xbox_translate_want_dir;
    g_xbox_translate_want_dir = (CreateOptions & XBOX_FILE_DIRECTORY_FILE) ? 1 : 0;
    BOOL tr = xbox_path && xbox_translate_path_at(ObjectAttributes->RootDirectory, xbox_path,
                                                  host_path, MAX_PATH);
    if (use_custom) {
        snprintf(host_path, MAX_PATH, "%s", custom_path);
        tr = TRUE;
    }
    g_xbox_translate_want_dir = 0;
    if (!tr) {
        xbox_log(XBOX_LOG_ERROR, XBOX_LOG_FILE, "NtCreateFile: path translation failed");
        s_io_tot.opens++;
        s_io_tot.open_us += io_now_us() - io_t0_;
        return STATUS_OBJECT_PATH_NOT_FOUND;
    }

    int fd;
    int sp_diverted = 0;   /* item 17: this open was diverted to the side file */
    if (CreateOptions & XBOX_FILE_DIRECTORY_FILE) {
        if (CreateDisposition == XBOX_FILE_CREATE || CreateDisposition == XBOX_FILE_OPEN_IF)
            mkdir(host_path, 0755);   /* EEXIST is fine */
        fd = open(host_path, O_RDONLY | O_DIRECTORY);
#if defined(__SWITCH__)
        /* Horizon's SD filesystem opens files only: a directory answers
         * ENOENT, and JSRF reads that as "no hard disk" and quits to the
         * dashboard. The handle needs an fd of its own all the same (it is
         * closed with the handle, and checked before every query), so it
         * gets one on an empty placeholder file, and the queries below stat
         * the handle's path instead. */
        if (fd < 0) {
            struct stat dst;
            if (stat(host_path, &dst) == 0 && S_ISDIR(dst.st_mode))
                fd = switch_dir_fd();
            else if (errno == ENOENT && stat(host_path, &dst) == 0)
                errno = ENOTDIR;
        }
#endif
    } else {
        int flags = posix_open_flags(DesiredAccess, CreateDisposition);
        /* Item 17 (port/save_protect.h): while protection is armed, the
         * story save's writes go to the side file and its reads follow
         * a side file this session wrote. Decided on the translated
         * host path (Review 3): a relative open through a directory
         * handle never spells the U: name, so the guest name cannot
         * be what is matched. Decided before the mods lookup below: a
         * pack's copy is never the save, and the save is never a
         * pack's file.
         * The divert no longer truncates (Review 3): every write open
         * used to land on an empty side file, so a read-write open
         * saw an empty save. On the session's first diverted write
         * the real save is copied into the side file, and the side
         * file then opens as it stands -- the game's writes land on a
         * copy of the save it thinks it has, and the real
         * JSRFDATA.SAV is not touched at all. */
        {
            int want_write = ((flags & O_ACCMODE) != O_RDONLY)
                          || (flags & (O_CREAT | O_TRUNC));
            enum SpAction act = sp_classify_host(
                host_path, xbox_save_protect_armed(),
                __atomic_load_n(&s_save_protect_wrote_side, __ATOMIC_ACQUIRE),
                want_write ? SP_OP_OPEN_WRITE : SP_OP_OPEN_READ);
            if (act == SP_DIVERT_WRITE || act == SP_READ_SIDE) {
                char side_path[MAX_PATH];
                if (sp_side_name(host_path, side_path, sizeof side_path)) {
                    fprintf(stderr, "  [SAVE] protected: open %s -> %s\n",
                            xbox_path, side_path);
                    if (act == SP_DIVERT_WRITE
                        && !__atomic_load_n(&s_save_protect_wrote_side, __ATOMIC_ACQUIRE))
                        sp_copy_file(host_path, side_path);   /* seed the side file with the real save */
                    snprintf(host_path, MAX_PATH, "%s", side_path);
                    if (act == SP_DIVERT_WRITE) {
                        flags = (flags & ~(O_EXCL | O_TRUNC)) | O_CREAT;
                        if ((flags & O_ACCMODE) == O_RDONLY)
                            flags = (flags & ~O_ACCMODE) | O_RDWR;
                        sp_diverted = 1;
                    }
                }
            }
        }
        /* The mods folder (kernel_mods.c): a plain open of an existing file in
         * the game folder reads a pack's copy when one has it. Only an open
         * that creates or truncates nothing is redirected, and the pack's file
         * is always opened read-only, so neither it nor the game folder can
         * change. The game folder stands for the disc, which no title can
         * write either. A custom track keeps its own host path. */
        char mod_path[MAX_PATH];
        int use_mod = CreateDisposition == XBOX_FILE_OPEN
            && !use_custom
            && xbox_mods_lookup(host_path, mod_path, sizeof mod_path);
        if (use_mod) {
            if ((flags & O_ACCMODE) != O_RDONLY)
                fprintf(stderr, "[MODS] %s asked to write; the pack's copy opens read-only\n", xbox_path);
            fprintf(stderr, "[MODS] open %s -> %s\n", xbox_path, mod_path);
            snprintf(host_path, MAX_PATH, "%s", mod_path);
            flags = O_RDONLY | (flags & ~(O_ACCMODE | O_CREAT | O_TRUNC | O_EXCL | O_APPEND));
        }
        fd = open(host_path, flags, 0644);
    }

    if (fd < 0) {
        int e = errno;
        NTSTATUS st = errno_to_status(e);
        /* FILE_DIRECTORY_FILE on something that exists but is a plain file:
         * the console answers STATUS_NOT_A_DIRECTORY, and a title that probes
         * "is this a folder?" that way needs to hear "no, it is a file" rather
         * than "the path does not exist". */
        if (e == ENOTDIR && (CreateOptions & XBOX_FILE_DIRECTORY_FILE))
            st = 0xC0000103u;   /* STATUS_NOT_A_DIRECTORY */
        fprintf(stderr, "  [FILE] open %s -> %s FAILED errno=%d opts=0x%X disp=%u -> 0x%08X\n",
                xbox_path, host_path, e, CreateOptions, CreateDisposition, (unsigned)st);
        if (IoStatusBlock) {
            IoStatusBlock->Status = st;
            IoStatusBlock->Information = 0;
        }
        s_io_tot.opens++;
        s_io_tot.open_us += io_now_us() - io_t0_;
        return st;
    }

    *FileHandle = w32_open_handle(fd, host_path);
    if (sp_diverted) {
        /* The session has a side file now: later read-only opens of
         * the save read it back (sp_classify_host's SP_READ_SIDE),
         * and the close of this handle says the protected-save line. */
        __atomic_store_n(&s_save_protect_wrote_side, 1, __ATOMIC_RELEASE);
        sp_side_handle_add(*FileHandle);
    }
    if (IoStatusBlock) {
        IoStatusBlock->Status = STATUS_SUCCESS;
        IoStatusBlock->Information = (CreateDisposition == XBOX_FILE_CREATE) ? 2 : 1;
    }
    fprintf(stderr, "  [FILE] open %s -> %s (handle=%p, opts=0x%X)\n", xbox_path, host_path, *FileHandle, CreateOptions);
    { extern void xbox_file_open_hook(const char *) __attribute__((weak));
      if (xbox_file_open_hook) xbox_file_open_hook(xbox_path); }
    s_io_tot.opens++;
    s_io_tot.open_us += io_now_us() - io_t0_;
    return STATUS_SUCCESS;
}

unsigned long long g_read_bytes, g_read_calls;

NTSTATUS __stdcall xbox_NtReadFile(
    HANDLE FileHandle, HANDLE Event, PIO_APC_ROUTINE ApcRoutine, PVOID ApcContext,
    PXBOX_IO_STATUS_BLOCK IoStatusBlock, PVOID Buffer, ULONG Length,
    PLARGE_INTEGER ByteOffset)
{
    (void)ApcRoutine; (void)ApcContext;
    if (!IoStatusBlock)
        return STATUS_INVALID_PARAMETER;
    uint64_t io_t0_ = io_now_us();

    int fd = w32_handle_fd(FileHandle);
    if (fd < 0) {
        IoStatusBlock->Status = STATUS_INVALID_HANDLE;
        return STATUS_INVALID_HANDLE;
    }

    /* A read at an offset is one call, not a seek and then a read: NtReadFile
     * drops the guest lock, so another thread reading the same handle could
     * move the position in between and this read would return its bytes.
     * The position is still left after the read, where the console leaves it;
     * the Windows twin above gets both from ReadFile with an OVERLAPPED offset. */
    int at_offset = ByteOffset && ByteOffset->QuadPart >= 0;
    ssize_t n = at_offset ? pread(fd, Buffer, Length, (off_t)ByteOffset->QuadPart)
                          : read(fd, Buffer, Length);
    if (n >= 0 && at_offset)
        lseek(fd, (off_t)ByteOffset->QuadPart + n, SEEK_SET);
    if (n < 0) {
        XBOX_TRACE(XBOX_LOG_FILE, "NtReadFile(handle=%p) errno=%d", FileHandle, errno);
        IoStatusBlock->Status = STATUS_UNSUCCESSFUL;
        IoStatusBlock->Information = 0;
        return STATUS_UNSUCCESSFUL;
    }

    /* A short read leaves the rest of the buffer as the title found it.
     *
     * On the console it is not: files sit on 2048-byte disc sectors, and a
     * title that reads its file size rounded up to a sector -- which is the
     * normal way to read a whole file on Xbox -- gets the sector padding,
     * which is zero. Here it got whatever the heap block last held.
     *
     * JSRF reads Media/Progress/Progress.dat (27776 bytes) as 28160, parses
     * a chunk table that runs to the end of *its* buffer, and built objects
     * out of 384 bytes of a freed allocation: null vtables, a 3 GB malloc,
     * and a wild pointer three frames later. Nothing in the trace pointed
     * back to the read, because the read had succeeded.
     *
     * The count stays short, so a streaming loop still sees its EOF; only
     * the bytes the title can see are made deterministic.
     */
    if ((ULONG)n < Length) {
        off_t pos = at_offset ? (off_t)ByteOffset->QuadPart + n : lseek(fd, 0, SEEK_CUR);
        ULONG more = 0;
        memset((uint8_t *)Buffer + n, 0, Length - (ULONG)n);
        if (pos >= 0)
            more = partition_unwritten_bytes(FileHandle, (ULONGLONG)pos, Length - (ULONG)n);
        if (more) {
            n += (ssize_t)more;
            lseek(fd, pos + (off_t)more, SEEK_SET);
        }
    }

    IoStatusBlock->Information = (ULONG_PTR)n;
    /* Counted so the periodic kernel summary can say whether a title sitting
     * on a loading screen is loading. */
    if (n > 0) { g_read_bytes += (unsigned long long)n; g_read_calls++; }
    s_io_tot.reads++;
    s_io_tot.read_bytes += (uint64_t)IoStatusBlock->Information;
    s_io_tot.read_us += io_now_us() - io_t0_;
    if (n == 0 && Length > 0) {
        IoStatusBlock->Status = STATUS_END_OF_FILE;
        return STATUS_END_OF_FILE;
    }
    IoStatusBlock->Status = STATUS_SUCCESS;
    if (Event) SetEvent(Event);
    return STATUS_SUCCESS;
}

NTSTATUS __stdcall xbox_NtWriteFile(
    HANDLE FileHandle, HANDLE Event, PIO_APC_ROUTINE ApcRoutine, PVOID ApcContext,
    PXBOX_IO_STATUS_BLOCK IoStatusBlock, PVOID Buffer, ULONG Length,
    PLARGE_INTEGER ByteOffset)
{
    (void)ApcRoutine; (void)ApcContext;
    if (!IoStatusBlock)
        return STATUS_INVALID_PARAMETER;
    uint64_t io_t0_ = io_now_us();

    int fd = w32_handle_fd(FileHandle);
    if (fd < 0) {
        IoStatusBlock->Status = STATUS_INVALID_HANDLE;
        return STATUS_INVALID_HANDLE;
    }

    if (ByteOffset && ByteOffset->QuadPart >= 0)
        lseek(fd, (off_t)ByteOffset->QuadPart, SEEK_SET);

    ssize_t n = write(fd, Buffer, Length);
    if (n < 0) {
        XBOX_TRACE(XBOX_LOG_FILE, "NtWriteFile(handle=%p) errno=%d", FileHandle, errno);
        IoStatusBlock->Status = STATUS_UNSUCCESSFUL;
        IoStatusBlock->Information = 0;
        return STATUS_UNSUCCESSFUL;
    }

    IoStatusBlock->Status = STATUS_SUCCESS;
    IoStatusBlock->Information = (ULONG_PTR)n;
    s_io_tot.writes++;
    s_io_tot.write_bytes += (uint64_t)n;
    s_io_tot.write_us += io_now_us() - io_t0_;
    if (Event) SetEvent(Event);
    return STATUS_SUCCESS;
}

NTSTATUS __stdcall xbox_NtClose(HANDLE Handle)
{
    XBOX_TRACE(XBOX_LOG_FILE, "NtClose(handle=%p)", Handle);
    if (Handle && Handle != INVALID_HANDLE_VALUE) {
        xbox_save_protect_note_close(Handle);   /* item 17 */
        xbox_dir_context_release(Handle);
        CloseHandle(Handle);
        return STATUS_SUCCESS;
    }
    return STATUS_INVALID_HANDLE;
}

NTSTATUS __stdcall xbox_NtDeleteFile(PXBOX_OBJECT_ATTRIBUTES ObjectAttributes)
{
    uint64_t io_t0_ = io_now_us();   /* [perf] I/O totals (skeammer) */
    char host_path[MAX_PATH];
    const char* xbox_path = get_xbox_path(ObjectAttributes);
    NTSTATUS st = STATUS_OBJECT_PATH_NOT_FOUND;
    int tr = xbox_path && xbox_translate_path_at(ObjectAttributes->RootDirectory, xbox_path,
                                                 host_path, MAX_PATH);
    /* Item 17: while armed, the story save's delete is kept back --
     * the game's writer deletes before it creates, so letting this
     * through would lose the real save before the diverted write
     * even opens. The game is told the delete happened. Matched on
     * the translated host path, not the guest name (Review 3): a
     * relative delete through a directory handle never spells the
     * U: name. */
    if (tr && sp_classify_host(host_path, xbox_save_protect_armed(), 0, SP_OP_DELETE)
            == SP_KEEP_DELETE) {
        save_protect_note_delete_kept();
        return (s_io_tot.others++, s_io_tot.other_us += io_now_us() - io_t0_,
                STATUS_SUCCESS);
    }
    if (tr)
        st = posix_delete(host_path);
    return (s_io_tot.others++, s_io_tot.other_us += io_now_us() - io_t0_, st);
}

NTSTATUS __stdcall xbox_NtQueryInformationFile(
    HANDLE FileHandle, PXBOX_IO_STATUS_BLOCK IoStatusBlock,
    PVOID FileInformation, ULONG Length, XBOX_FILE_INFORMATION_CLASS FileInformationClass)
{
    uint64_t io_t0_ = io_now_us();   /* [perf] I/O totals (skeammer) */
    (void)Length;
    if (!IoStatusBlock || !FileInformation)
        return (s_io_tot.others++, s_io_tot.other_us += io_now_us() - io_t0_, STATUS_INVALID_PARAMETER);

    int fd = w32_handle_fd(FileHandle);
    if (fd < 0)
        return (s_io_tot.others++, s_io_tot.other_us += io_now_us() - io_t0_, STATUS_INVALID_HANDLE);

    struct stat st;
    if (FileInformationClass != XboxFilePositionInformation) {
#if defined(__SWITCH__)
        /* A directory handle's fd is the placeholder's: its path is the
         * truth, and for a file the path and the fd agree. */
        const char *sp = w32_handle_path(FileHandle);
        if (!(sp && stat(sp, &st) == 0) && fstat(fd, &st) != 0)
            return (s_io_tot.others++, s_io_tot.other_us += io_now_us() - io_t0_, STATUS_UNSUCCESSFUL);
#else
        if (fstat(fd, &st) != 0)
            return (s_io_tot.others++, s_io_tot.other_us += io_now_us() - io_t0_, STATUS_UNSUCCESSFUL);
#endif
    }

    switch (FileInformationClass) {
        case XboxFileBasicInformation: {
            PXBOX_FILE_BASIC_INFORMATION info = (PXBOX_FILE_BASIC_INFORMATION)FileInformation;
            unix_to_filetime(st.st_ctime, 0, &info->CreationTime);
            unix_to_filetime(st.st_atime, 0, &info->LastAccessTime);
            unix_to_filetime(st.st_mtime, 0, &info->LastWriteTime);
            info->ChangeTime = info->LastWriteTime;
            info->FileAttributes = mode_to_xbox_attrs(st.st_mode);
            IoStatusBlock->Status = STATUS_SUCCESS;
            IoStatusBlock->Information = sizeof(XBOX_FILE_BASIC_INFORMATION);
            return (s_io_tot.others++, s_io_tot.other_us += io_now_us() - io_t0_, STATUS_SUCCESS);
        }
        case XboxFileStandardInformation: {
            PXBOX_FILE_STANDARD_INFORMATION info = (PXBOX_FILE_STANDARD_INFORMATION)FileInformation;
            info->EndOfFile.QuadPart = st.st_size;
            info->AllocationSize.QuadPart = (st.st_size + 4095) & ~4095LL;
            info->NumberOfLinks = (ULONG)st.st_nlink;
            info->DeletePending = FALSE;
            info->Directory = S_ISDIR(st.st_mode) ? TRUE : FALSE;
            IoStatusBlock->Status = STATUS_SUCCESS;
            IoStatusBlock->Information = sizeof(XBOX_FILE_STANDARD_INFORMATION);
            return (s_io_tot.others++, s_io_tot.other_us += io_now_us() - io_t0_, STATUS_SUCCESS);
        }
        case XboxFilePositionInformation: {
            PXBOX_FILE_POSITION_INFORMATION info = (PXBOX_FILE_POSITION_INFORMATION)FileInformation;
            off_t pos = lseek(fd, 0, SEEK_CUR);
            if (pos < 0) return (s_io_tot.others++, s_io_tot.other_us += io_now_us() - io_t0_, STATUS_UNSUCCESSFUL);
            info->CurrentByteOffset.QuadPart = pos;
            IoStatusBlock->Status = STATUS_SUCCESS;
            IoStatusBlock->Information = sizeof(XBOX_FILE_POSITION_INFORMATION);
            return (s_io_tot.others++, s_io_tot.other_us += io_now_us() - io_t0_, STATUS_SUCCESS);
        }
        case XboxFileNetworkOpenInformation: {
            PXBOX_FILE_NETWORK_OPEN_INFORMATION info = (PXBOX_FILE_NETWORK_OPEN_INFORMATION)FileInformation;
            unix_to_filetime(st.st_ctime, 0, &info->CreationTime);
            unix_to_filetime(st.st_atime, 0, &info->LastAccessTime);
            unix_to_filetime(st.st_mtime, 0, &info->LastWriteTime);
            info->ChangeTime = info->LastWriteTime;
            info->EndOfFile.QuadPart = st.st_size;
            info->AllocationSize.QuadPart = (st.st_size + 4095) & ~4095LL;
            info->FileAttributes = mode_to_xbox_attrs(st.st_mode);
            IoStatusBlock->Status = STATUS_SUCCESS;
            IoStatusBlock->Information = sizeof(XBOX_FILE_NETWORK_OPEN_INFORMATION);
            return (s_io_tot.others++, s_io_tot.other_us += io_now_us() - io_t0_, STATUS_SUCCESS);
        }
        default:
            xbox_log(XBOX_LOG_WARN, XBOX_LOG_FILE,
                "NtQueryInformationFile: unhandled class %d", FileInformationClass);
            return (s_io_tot.others++, s_io_tot.other_us += io_now_us() - io_t0_, STATUS_NOT_IMPLEMENTED);
    }
}

NTSTATUS __stdcall xbox_NtSetInformationFile(
    HANDLE FileHandle, PXBOX_IO_STATUS_BLOCK IoStatusBlock,
    PVOID FileInformation, ULONG Length, XBOX_FILE_INFORMATION_CLASS FileInformationClass)
{
    uint64_t io_t0_ = io_now_us();   /* [perf] I/O totals (skeammer) */
    (void)Length;
    if (!IoStatusBlock || !FileInformation)
        return (s_io_tot.others++, s_io_tot.other_us += io_now_us() - io_t0_, STATUS_INVALID_PARAMETER);

    int fd = w32_handle_fd(FileHandle);
    if (fd < 0)
        return (s_io_tot.others++, s_io_tot.other_us += io_now_us() - io_t0_, STATUS_INVALID_HANDLE);
    if (jsrf_dbg_on()) fprintf(stderr, "  [FILE] NtSetInformationFile class %d len %u fd %d\n", (int)FileInformationClass, (unsigned)Length, fd);

    switch (FileInformationClass) {
        case XboxFilePositionInformation: {
            PXBOX_FILE_POSITION_INFORMATION info = (PXBOX_FILE_POSITION_INFORMATION)FileInformation;
            if (lseek(fd, (off_t)info->CurrentByteOffset.QuadPart, SEEK_SET) < 0)
                return (s_io_tot.others++, s_io_tot.other_us += io_now_us() - io_t0_, STATUS_UNSUCCESSFUL);
            IoStatusBlock->Status = STATUS_SUCCESS;
            return (s_io_tot.others++, s_io_tot.other_us += io_now_us() - io_t0_, STATUS_SUCCESS);
        }
        case XboxFileEndOfFileInformation: {
            PXBOX_FILE_END_OF_FILE_INFORMATION info = (PXBOX_FILE_END_OF_FILE_INFORMATION)FileInformation;
            if (ftruncate(fd, (off_t)info->EndOfFile.QuadPart) != 0)
                return (s_io_tot.others++, s_io_tot.other_us += io_now_us() - io_t0_, STATUS_UNSUCCESSFUL);
            IoStatusBlock->Status = STATUS_SUCCESS;
            return (s_io_tot.others++, s_io_tot.other_us += io_now_us() - io_t0_, STATUS_SUCCESS);
        }
        case XboxFileDispositionInformation: {
            PXBOX_FILE_DISPOSITION_INFORMATION info = (PXBOX_FILE_DISPOSITION_INFORMATION)FileInformation;
            NTSTATUS st = STATUS_SUCCESS;
            /* POSIX: unlinking an open file removes it on last close -- this
             * matches NT "delete on close" semantics exactly. */
            if (info->DeleteFile) {
                const char* p = w32_handle_path(FileHandle);
                /* Item 17: the same kept-back delete as NtDeleteFile,
                 * arriving through an open handle (the writer's own
                 * route, and the one D6's temp logic never covered):
                 * while armed, neither the real save nor its side
                 * file is unlinked, and the game is told it was. */
                if (p && xbox_save_protect_armed()
                    && (sp_is_story_save_host_path(p)
                        || sp_is_story_save_side_host_path(p)))
                    save_protect_note_delete_kept();
                else if (p) st = posix_delete(p);
            }
            IoStatusBlock->Status = st;
            return (s_io_tot.others++, s_io_tot.other_us += io_now_us() - io_t0_, st);
        }
        case XboxFileBasicInformation:
            /* Setting file times is non-essential for the game; accept it. */
            IoStatusBlock->Status = STATUS_SUCCESS;
            return (s_io_tot.others++, s_io_tot.other_us += io_now_us() - io_t0_, STATUS_SUCCESS);
        default:
            /* stderr, not xbox_log: WARN is filtered out by default, and an
             * unimplemented info class is exactly the kind of silent gap that
             * surfaces far away. Halo's save path hits one, gets
             * STATUS_NOT_IMPLEMENTED, converts it to DOS error 317 and asserts
             * "couldn't open or create saved game file". */
            fprintf(stderr, "  [FILE] NtSetInformationFile: unhandled class %d\n",
                    (int)FileInformationClass);
            fflush(stderr);
            return (s_io_tot.others++, s_io_tot.other_us += io_now_us() - io_t0_, STATUS_NOT_IMPLEMENTED);
    }
}

NTSTATUS __stdcall xbox_NtQueryVolumeInformationFile(
    HANDLE FileHandle, PXBOX_IO_STATUS_BLOCK IoStatusBlock,
    PVOID FsInformation, ULONG Length, XBOX_FS_INFORMATION_CLASS FsInformationClass)
{
    uint64_t io_t0_ = io_now_us();   /* [perf] I/O totals (skeammer) */
    (void)Length;
    if (!IoStatusBlock || !FsInformation)
        return (s_io_tot.others++, s_io_tot.other_us += io_now_us() - io_t0_, STATUS_INVALID_PARAMETER);

    switch (FsInformationClass) {
        case XboxFileFsSizeInformation: {
            PXBOX_FILE_FS_SIZE_INFORMATION info = (PXBOX_FILE_FS_SIZE_INFORMATION)FsInformation;
            struct statvfs vfs;
            int fd = w32_handle_fd(FileHandle);
            /* Xbox geometry, not the host's -- see the note on
             * XBOX_SECTORS_PER_CLUSTER above. */
            info->BytesPerSector = XBOX_BYTES_PER_SECTOR;
            info->SectorsPerAllocationUnit = XBOX_SECTORS_PER_CLUSTER;
#if defined(__SWITCH__)
            /* newlib declares statvfs but not fstatvfs: stat the volume
             * through the handle's own path, which is the same SD volume
             * for every file this port opens. The numbers are clamped to
             * the console's cache-partition size below either way, and
             * the failure branch's made-up numbers remain the fallback. */
            const char *vpath = fd >= 0 ? w32_handle_path(FileHandle) : NULL;
            if (vpath && statvfs(vpath, &vfs) == 0) {
#else
            if (fd >= 0 && fstatvfs(fd, &vfs) == 0) {
#endif
                ULONGLONG cs = (ULONGLONG)info->BytesPerSector * info->SectorsPerAllocationUnit;
                ULONGLONG total = (ULONGLONG)vfs.f_blocks * vfs.f_frsize;
                ULONGLONG avail = (ULONGLONG)vfs.f_bavail * vfs.f_frsize;
                /* Report console-sized volumes, not the host's. A title does
                 * its free-space arithmetic in 32 bits sized for a 750 MB
                 * cache partition; a 29 GB host disk overflows it and JSRF's
                 * cache builder concluded it had no room and looped looking
                 * for a set to evict. */
                #define XBOX_CACHE_PARTITION_BYTES 0x2EE00000ull   /* 750 MB */
                if (total > XBOX_CACHE_PARTITION_BYTES) total = XBOX_CACHE_PARTITION_BYTES;
                if (avail > total) avail = total;
                info->TotalAllocationUnits.QuadPart = total / cs;
                info->AvailableAllocationUnits.QuadPart = avail / cs;
            } else {
                info->TotalAllocationUnits.QuadPart = 1048576;
                info->AvailableAllocationUnits.QuadPart = 524288;
            }
            { static int n;   /* what a title's free-space check is told */
              if (n++ < 12) {
                  const char *p = w32_handle_path(FileHandle);
                  fprintf(stderr, "  [FILE] free space on %s: %llu of %llu units of %u bytes%s\n",
                          p ? p : "?", (unsigned long long)info->AvailableAllocationUnits.QuadPart,
                          (unsigned long long)info->TotalAllocationUnits.QuadPart,
                          (unsigned)(info->BytesPerSector * info->SectorsPerAllocationUnit),
                          fd >= 0 ? "" : " (no fd: made-up numbers)");
              } }
            IoStatusBlock->Status = STATUS_SUCCESS;
            IoStatusBlock->Information = sizeof(XBOX_FILE_FS_SIZE_INFORMATION);
            return (s_io_tot.others++, s_io_tot.other_us += io_now_us() - io_t0_, STATUS_SUCCESS);
        }
        default:
            xbox_log(XBOX_LOG_WARN, XBOX_LOG_FILE,
                "NtQueryVolumeInformationFile: unhandled class %d", FsInformationClass);
            return (s_io_tot.others++, s_io_tot.other_us += io_now_us() - io_t0_, STATUS_NOT_IMPLEMENTED);
    }
}

NTSTATUS __stdcall xbox_NtFlushBuffersFile(HANDLE FileHandle, PXBOX_IO_STATUS_BLOCK IoStatusBlock)
{
    uint64_t io_t0_ = io_now_us();   /* [perf] I/O totals (skeammer) */
    int fd = w32_handle_fd(FileHandle);
    if (fd >= 0) fsync(fd);
    if (IoStatusBlock) {
        IoStatusBlock->Status = STATUS_SUCCESS;
        IoStatusBlock->Information = 0;
    }
    return (s_io_tot.others++, s_io_tot.other_us += io_now_us() - io_t0_, STATUS_SUCCESS);
}

NTSTATUS __stdcall xbox_NtQueryFullAttributesFile(
    PXBOX_OBJECT_ATTRIBUTES ObjectAttributes,
    PXBOX_FILE_NETWORK_OPEN_INFORMATION FileInformation)
{
    uint64_t io_t0_ = io_now_us();   /* [perf] I/O totals (skeammer) */
    char host_path[MAX_PATH];
    struct stat st;

    if (!FileInformation)
        return (s_io_tot.others++, s_io_tot.other_us += io_now_us() - io_t0_, STATUS_INVALID_PARAMETER);
    const char* xbox_path = get_xbox_path(ObjectAttributes);
    if (!xbox_path || !xbox_translate_path_at(ObjectAttributes->RootDirectory, xbox_path,
                                              host_path, MAX_PATH))
        return (s_io_tot.others++, s_io_tot.other_us += io_now_us() - io_t0_, STATUS_OBJECT_PATH_NOT_FOUND);
    {   /* A pack's file answers for its size and times too (kernel_mods.c). */
        char mod_path[MAX_PATH];
        if (xbox_mods_lookup(host_path, mod_path, sizeof mod_path))
            snprintf(host_path, MAX_PATH, "%s", mod_path);
    }
    if (stat(host_path, &st) != 0)
        return (s_io_tot.others++, s_io_tot.other_us += io_now_us() - io_t0_, STATUS_OBJECT_NAME_NOT_FOUND);

    unix_to_filetime(st.st_ctime, 0, &FileInformation->CreationTime);
    unix_to_filetime(st.st_atime, 0, &FileInformation->LastAccessTime);
    unix_to_filetime(st.st_mtime, 0, &FileInformation->LastWriteTime);
    FileInformation->ChangeTime = FileInformation->LastWriteTime;
    FileInformation->EndOfFile.QuadPart = st.st_size;
    FileInformation->AllocationSize.QuadPart = (st.st_size + 4095) & ~4095LL;
    FileInformation->FileAttributes = mode_to_xbox_attrs(st.st_mode);
    return (s_io_tot.others++, s_io_tot.other_us += io_now_us() - io_t0_, STATUS_SUCCESS);
}

/* Directory enumeration state, keyed by the directory's Nt handle. */
#define MAX_DIR_CONTEXTS 64
typedef struct {
    HANDLE handle;
    DIR*   dir;
    char   pattern[64];
} DIR_CONTEXT;

static DIR_CONTEXT s_dir_contexts[MAX_DIR_CONTEXTS];
static CRITICAL_SECTION s_dir_cs;
static BOOL s_dir_cs_init = FALSE;

/* Called from NtClose. XAPI's FindFirstFile opens the directory, reads the
 * one entry matching its pattern and closes the handle -- the enumeration is
 * never run to its end, which was the only place a context was let go. The
 * context then outlived its handle, and the host allocator hands the same
 * handle value to a later open: the next FindFirstFile on it was taken for a
 * FindNextFile of the dead search, resumed the old directory stream with the
 * old pattern, found nothing and failed. CRI's file-size query goes through
 * FindFirstFile, so a failed one made an ADX stream zero bytes long -- the
 * stream "ended" before its first read, the tutorial music never started and
 * the DJ K scene waited forever on its voice track (a black screen). About
 * half the launches, depending on how the allocator reused the address.
 * RECOMP_DIR_KEEPCTX=1 restores the old behaviour for comparison. */
void xbox_dir_context_release(HANDLE FileHandle)
{
    static int keep = -1;
    if (keep < 0) keep = getenv("RECOMP_DIR_KEEPCTX") ? 1 : 0;
    if (keep || !s_dir_cs_init || !FileHandle) return;
    EnterCriticalSection(&s_dir_cs);
    for (int i = 0; i < MAX_DIR_CONTEXTS; i++) {
        if (s_dir_contexts[i].handle != FileHandle) continue;
        if (s_dir_contexts[i].dir) closedir(s_dir_contexts[i].dir);
        s_dir_contexts[i].dir = NULL;
        s_dir_contexts[i].handle = NULL;
    }
    LeaveCriticalSection(&s_dir_cs);
}

NTSTATUS __stdcall xbox_NtQueryDirectoryFile(
    HANDLE FileHandle, HANDLE Event, PIO_APC_ROUTINE ApcRoutine, PVOID ApcContext,
    PXBOX_IO_STATUS_BLOCK IoStatusBlock, PVOID FileInformation, ULONG Length,
    PXBOX_ANSI_STRING FileName, BOOLEAN RestartScan)
{
    uint64_t io_t0_ = io_now_us();   /* [perf] I/O totals (skeammer) */
    (void)Event; (void)ApcRoutine; (void)ApcContext;
    if (!IoStatusBlock || !FileInformation)
        return (s_io_tot.others++, s_io_tot.other_us += io_now_us() - io_t0_, STATUS_INVALID_PARAMETER);

    if (!s_dir_cs_init) { InitializeCriticalSection(&s_dir_cs); s_dir_cs_init = TRUE; }
    EnterCriticalSection(&s_dir_cs);

    /* Locate or create the per-handle enumeration context. */
    DIR_CONTEXT* ctx = NULL;
    for (int i = 0; i < MAX_DIR_CONTEXTS; i++)
        if (s_dir_contexts[i].handle == FileHandle) { ctx = &s_dir_contexts[i]; break; }
    if (!ctx) {
        for (int i = 0; i < MAX_DIR_CONTEXTS; i++)
            if (s_dir_contexts[i].handle == NULL) { ctx = &s_dir_contexts[i]; break; }
        if (!ctx) { LeaveCriticalSection(&s_dir_cs); return STATUS_INSUFFICIENT_RESOURCES; }
        ctx->handle = FileHandle;
        ctx->dir = NULL;
    }

    /* A pattern comes only with the first query on a handle. Finding an
     * enumeration already open here means a context outlived its handle. */
    if (ctx->dir && !RestartScan && FileName && FileName->Buffer && FileName->Length > 0) {
        static int n;
        if (n++ < 8)
            fprintf(stderr, "  [DIR] stale enumeration on handle %p: new pattern '%.*s', old '%s'\n",
                    FileHandle, (int)FileName->Length, FileName->Buffer, ctx->pattern);
    }
    if (RestartScan || ctx->dir == NULL) {
        if (ctx->dir) { closedir(ctx->dir); ctx->dir = NULL; }
        const char* dpath = w32_handle_path(FileHandle);
        if (!dpath) { LeaveCriticalSection(&s_dir_cs); return STATUS_UNSUCCESSFUL; }
        ctx->dir = opendir(dpath);
        if (!ctx->dir) {
            LeaveCriticalSection(&s_dir_cs);
            IoStatusBlock->Status = STATUS_NO_MORE_FILES;
            return (s_io_tot.others++, s_io_tot.other_us += io_now_us() - io_t0_, STATUS_NO_MORE_FILES);
        }
        if (FileName && FileName->Buffer && FileName->Length > 0) {
            USHORT n = FileName->Length;
            if (n >= sizeof(ctx->pattern)) n = sizeof(ctx->pattern) - 1;
            memcpy(ctx->pattern, FileName->Buffer, n);
            ctx->pattern[n] = '\0';
        } else {
            strcpy(ctx->pattern, "*");
        }
    }

    /* Advance to the next entry matching the search pattern. */
    struct dirent* de;
    const char* dpath = w32_handle_path(FileHandle);
    struct stat st;
    for (;;) {
        de = readdir(ctx->dir);
        if (!de) {
            closedir(ctx->dir);
            ctx->dir = NULL;
            ctx->handle = NULL;
            LeaveCriticalSection(&s_dir_cs);
            IoStatusBlock->Status = STATUS_NO_MORE_FILES;
            return (s_io_tot.others++, s_io_tot.other_us += io_now_us() - io_t0_, STATUS_NO_MORE_FILES);
        }
        /* FATX has no "." and "..". A title that walks a folder opens every
         * name it is given, and these two lead the walk out of the folder. */
        if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, ".."))
            continue;
        if (fnmatch(ctx->pattern, de->d_name, FNM_CASEFOLD) == 0)
            break;
    }

    char full[MAX_PATH];
    snprintf(full, sizeof(full), "%s/%s", dpath ? dpath : ".", de->d_name);
    if (stat(full, &st) != 0)
        memset(&st, 0, sizeof(st));
    /* The entry is the stream's own storage: another query on this handle,
     * or its close, may take it back once the lock is let go (row 1608). */
    char leaf[sizeof(de->d_name)];
    snprintf(leaf, sizeof(leaf), "%s", de->d_name);
    LeaveCriticalSection(&s_dir_cs);

    PXBOX_FILE_DIRECTORY_INFORMATION entry = (PXBOX_FILE_DIRECTORY_INFORMATION)FileInformation;
    memset(entry, 0, Length);

    int name_len = (int)strlen(leaf);
    entry->NextEntryOffset = 0;
    entry->FileIndex = 0;
    unix_to_filetime(st.st_ctime, 0, &entry->CreationTime);
    unix_to_filetime(st.st_atime, 0, &entry->LastAccessTime);
    unix_to_filetime(st.st_mtime, 0, &entry->LastWriteTime);
    entry->ChangeTime = entry->LastWriteTime;
    entry->EndOfFile.QuadPart = st.st_size;
    entry->AllocationSize.QuadPart = (st.st_size + 4095) & ~4095LL;
    entry->FileAttributes = mode_to_xbox_attrs(st.st_mode);
    entry->FileNameLength = name_len;

    ULONG header_size = (ULONG)((ULONG_PTR)&((PXBOX_FILE_DIRECTORY_INFORMATION)0)->FileName);
    if (name_len > 0 && (header_size + (ULONG)name_len) <= Length)
        memcpy(entry->FileName, leaf, name_len);
    IoStatusBlock->Status = STATUS_SUCCESS;
    IoStatusBlock->Information = header_size + name_len;
    if (jsrf_dbg_on())
        fprintf(stderr, "  [DIR] %s: %s size=%lld attrs=0x%X (hdr %u, len %u)\n",
                dpath ? dpath : "?", leaf, (long long)st.st_size,
                (unsigned)entry->FileAttributes, (unsigned)header_size, Length);
    return (s_io_tot.others++, s_io_tot.other_us += io_now_us() - io_t0_, STATUS_SUCCESS);
}

#endif /* _WIN32 */

/* ======================================================================== */
/* ====================  Platform-independent  ============================ */
/* ======================================================================== */

NTSTATUS __stdcall xbox_NtOpenFile(
    PHANDLE FileHandle, ACCESS_MASK DesiredAccess,
    PXBOX_OBJECT_ATTRIBUTES ObjectAttributes, PXBOX_IO_STATUS_BLOCK IoStatusBlock,
    ULONG ShareAccess, ULONG OpenOptions)
{
    /* NtOpenFile is NtCreateFile with FILE_OPEN disposition */
    return xbox_NtCreateFile(FileHandle, DesiredAccess, ObjectAttributes,
        IoStatusBlock, NULL, 0, ShareAccess, XBOX_FILE_OPEN, OpenOptions);
}

NTSTATUS __stdcall xbox_IoCreateFile(
    PHANDLE FileHandle, ACCESS_MASK DesiredAccess,
    PXBOX_OBJECT_ATTRIBUTES ObjectAttributes, PXBOX_IO_STATUS_BLOCK IoStatusBlock,
    PLARGE_INTEGER AllocationSize, ULONG FileAttributes, ULONG ShareAccess,
    ULONG Disposition, ULONG CreateOptions, ULONG Options)
{
    (void)Options;
    return xbox_NtCreateFile(FileHandle, DesiredAccess, ObjectAttributes, IoStatusBlock,
        AllocationSize, FileAttributes, ShareAccess, Disposition, CreateOptions);
}

NTSTATUS __stdcall xbox_NtFsControlFile(
    HANDLE FileHandle, HANDLE Event, PIO_APC_ROUTINE ApcRoutine, PVOID ApcContext,
    PXBOX_IO_STATUS_BLOCK IoStatusBlock, ULONG FsControlCode,
    PVOID InputBuffer, ULONG InputBufferLength,
    PVOID OutputBuffer, ULONG OutputBufferLength)
{
    (void)FileHandle; (void)Event; (void)ApcRoutine; (void)ApcContext;
    (void)InputBuffer; (void)InputBufferLength; (void)OutputBuffer; (void)OutputBufferLength;
    xbox_log(XBOX_LOG_WARN, XBOX_LOG_FILE, "NtFsControlFile(0x%X) - stub", FsControlCode);
    if (IoStatusBlock) {
        IoStatusBlock->Status = STATUS_NOT_IMPLEMENTED;
        IoStatusBlock->Information = 0;
    }
    return STATUS_NOT_IMPLEMENTED;
}

NTSTATUS __stdcall xbox_NtDeviceIoControlFile(
    HANDLE FileHandle, HANDLE Event, PIO_APC_ROUTINE ApcRoutine, PVOID ApcContext,
    PXBOX_IO_STATUS_BLOCK IoStatusBlock, ULONG IoControlCode,
    PVOID InputBuffer, ULONG InputBufferLength,
    PVOID OutputBuffer, ULONG OutputBufferLength)
{
    (void)FileHandle; (void)Event; (void)ApcRoutine; (void)ApcContext;
    (void)InputBuffer; (void)InputBufferLength; (void)OutputBuffer; (void)OutputBufferLength;
    xbox_log(XBOX_LOG_WARN, XBOX_LOG_FILE, "NtDeviceIoControlFile(0x%X) - stub", IoControlCode);
    if (IoStatusBlock) {
        IoStatusBlock->Status = STATUS_NOT_IMPLEMENTED;
        IoStatusBlock->Information = 0;
    }
    return STATUS_NOT_IMPLEMENTED;
}

NTSTATUS __stdcall xbox_NtOpenSymbolicLinkObject(
    PHANDLE LinkHandle, PXBOX_OBJECT_ATTRIBUTES ObjectAttributes)
{
    /*
     * Xbox uses symbolic links for drive-letter mapping (D: -> \Device\CdRom0).
     * Path translation handles this transparently, so return a dummy handle.
     */
    if (LinkHandle)
        *LinkHandle = (HANDLE)(ULONG_PTR)0xDEAD0001;
    XBOX_TRACE(XBOX_LOG_FILE, "NtOpenSymbolicLinkObject(%s) - stub",
        get_xbox_path(ObjectAttributes) ? get_xbox_path(ObjectAttributes) : "?");
    return STATUS_SUCCESS;
}

NTSTATUS __stdcall xbox_NtQuerySymbolicLinkObject(
    HANDLE LinkHandle, PXBOX_ANSI_STRING LinkTarget, PULONG ReturnedLength)
{
    (void)LinkHandle;
    const char* target = "\\Device\\CdRom0";
    if (LinkTarget && LinkTarget->Buffer) {
        USHORT len = (USHORT)strlen(target);
        if (len < LinkTarget->MaximumLength) {
            memcpy(LinkTarget->Buffer, target, len + 1);
            LinkTarget->Length = len;
        }
    }
    if (ReturnedLength)
        *ReturnedLength = (ULONG)strlen(target);
    return STATUS_SUCCESS;
}

/* NtDeleteFile for the port's own code: one file, or one empty folder. */
int xbox_delete_path(const char *xbox_path)
{
    XBOX_ANSI_STRING name;
    XBOX_OBJECT_ATTRIBUTES oa;
    name.Buffer = (PCHAR)xbox_path;
    name.Length = (USHORT)strlen(xbox_path);
    name.MaximumLength = (USHORT)(name.Length + 1);
    memset(&oa, 0, sizeof oa);
    oa.ObjectName = &name;
    return NT_SUCCESS(xbox_NtDeleteFile(&oa));
}

/* Where a guest path lives on the host, for the port's own file work. */
int xbox_host_path(const char *xbox_path, char *out, size_t cap)
{
#if defined(_WIN32)
    WCHAR host[MAX_PATH];
    return xbox_translate_path(xbox_path, host, MAX_PATH) &&
           WideCharToMultiByte(CP_ACP, 0, host, -1, out, (int)cap, NULL, NULL) > 0;
#else
    return xbox_translate_path(xbox_path, out, (DWORD)cap);
#endif
}
