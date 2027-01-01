/*
 * kernel_mods.c - the read-only mods folder.
 *
 * Beside the game folder sits a "mods" folder. Each folder directly inside it
 * is one mod pack, and a pack holds files laid out exactly like the game
 * folder: mods/<pack>/Media/Mark/TEX/grf_0_1.prs stands in for
 * game/Media/Mark/TEX/grf_0_1.prs.
 *
 * Nothing in the game folder is ever changed. When the title opens a file in
 * the game folder to read it, or asks for its size and times by path, the
 * file layer asks here first; if a pack has that file, the pack's copy is
 * opened instead, read-only. Writes, creates, deletes, directory listings and
 * everything under the save folder are never redirected. Removing a pack, or
 * the whole mods folder, puts the stock behaviour back at the next launch.
 *
 * The folder is read once, at path init, into a sorted table: a lookup is a
 * binary search in memory, with no file-system call. That matters on the
 * Switch, where every stat is a round trip to the file system service on the
 * game thread. It also means a pack added while the game runs counts from
 * the next launch.
 *
 * Packs are applied in name order, ignoring case; when two packs carry the
 * same file the later name wins, and the launch log says so. A "Media"
 * folder straight under mods/ is taken as files dropped in without a pack
 * and applied before every named pack. Names starting
 * with '.' (".DS_Store", macOS "._" files, hidden folders) are skipped, file
 * or folder. Matching ignores case, as the console's own file system does.
 *
 * The game keeps its own copies of many disc files on its cache drive, Z:,
 * and reads a copy in preference to the disc from then on. So at launch the
 * copies of the files that packs carry, or carried last time, are taken out
 * (see cached_copies_refresh).
 *
 * POSIX hosts only (Switch, Linux, Android, macOS). The Windows build has no
 * mods folder: xbox_mods_lookup there answers "no".
 */
#include "kernel.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if !defined(_WIN32)
#include <dirent.h>
#include <strings.h>
#include <sys/stat.h>
#include <errno.h>
#include <unistd.h>

#define MODS_MAX_FILES  8192
#define MODS_MAX_DEPTH  16
#define MODS_PATH_MAX   512

typedef struct {
    char *key;    /* game-relative path, lower case, '/' separated */
    char *host;   /* the pack's file */
    char *pack;   /* the pack's folder name, for the log */
} ModEntry;

static ModEntry *s_mods;
static int       s_mods_n, s_mods_cap;
static char      s_mods_root[MODS_PATH_MAX];
static char      s_mods_game[MODS_PATH_MAX];
static char      s_mods_save[MODS_PATH_MAX];
static int       s_mods_packs;
static int       s_mods_dropped;

static int cmp_name(const void *a, const void *b)
{
    return strcasecmp(*(const char *const *)a, *(const char *const *)b);
}

static int cmp_entry(const void *a, const void *b)
{
    return strcmp(((const ModEntry *)a)->key, ((const ModEntry *)b)->key);
}

static void lower_copy(char *dst, const char *src, size_t n)
{
    size_t i;
    for (i = 0; i + 1 < n && src[i]; i++) {
        unsigned char c = (unsigned char)src[i];
        dst[i] = (char)(c == '\\' ? '/' : (c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c));
    }
    dst[i] = '\0';
}

static char *dup_str(const char *s)
{
    size_t n = strlen(s) + 1;
    char *d = (char *)malloc(n);
    if (d) memcpy(d, s, n);
    return d;
}

static void add_entry(const char *rel, const char *host, const char *pack)
{
    char key[MODS_PATH_MAX];
    ModEntry *e;
    int i;
    lower_copy(key, rel, sizeof key);
    /* A later pack replaces an earlier one's file. Packs are read in order
     * and this is a launch-time walk, so a linear check is fine at these
     * sizes; the table is sorted once, after the walk. */
    for (i = 0; i < s_mods_n; i++) {
        if (!strcmp(s_mods[i].key, key)) {
            fprintf(stderr, "[MODS] %s: %s replaces %s\n", rel, pack, s_mods[i].pack);
            free(s_mods[i].host);
            free(s_mods[i].pack);
            s_mods[i].host = dup_str(host);
            s_mods[i].pack = dup_str(pack);
            return;
        }
    }
    if (s_mods_n >= MODS_MAX_FILES) { s_mods_dropped++; return; }
    if (s_mods_n == s_mods_cap) {
        int cap = s_mods_cap ? s_mods_cap * 2 : 64;
        ModEntry *grown = (ModEntry *)realloc(s_mods, (size_t)cap * sizeof *grown);
        if (!grown) { s_mods_dropped++; return; }
        s_mods = grown;
        s_mods_cap = cap;
    }
    e = &s_mods[s_mods_n];
    e->key = dup_str(key);
    e->host = dup_str(host);
    e->pack = dup_str(pack);
    if (!e->key || !e->host || !e->pack) {
        free(e->key); free(e->host); free(e->pack);
        s_mods_dropped++;
        return;
    }
    s_mods_n++;
}

/* Collects the names in a folder (skipping '.' names), sorted ignoring case.
 * Returns the count; *out is freed by the caller with free_names. */
static int list_names(const char *dir, char ***out)
{
    DIR *d = opendir(dir);
    struct dirent *de;
    char **names = NULL;
    int n = 0, cap = 0;
    *out = NULL;
    if (!d) return 0;
    while ((de = readdir(d)) != NULL) {
        if (de->d_name[0] == '.') continue;
        if (n == cap) {
            int c = cap ? cap * 2 : 32;
            char **g = (char **)realloc(names, (size_t)c * sizeof *g);
            if (!g) break;
            names = g;
            cap = c;
        }
        if (!(names[n] = dup_str(de->d_name))) break;
        n++;
    }
    closedir(d);
    if (n > 1) qsort(names, (size_t)n, sizeof *names, cmp_name);
    *out = names;
    return n;
}

static void free_names(char **names, int n)
{
    int i;
    for (i = 0; i < n; i++) free(names[i]);
    free(names);
}

static void walk(const char *pack, const char *dir, const char *rel, int depth)
{
    char **names;
    int n, i;
    if (depth > MODS_MAX_DEPTH) return;
    n = list_names(dir, &names);
    for (i = 0; i < n; i++) {
        char host[MODS_PATH_MAX], sub[MODS_PATH_MAX];
        struct stat st;
        if ((size_t)snprintf(host, sizeof host, "%s/%s", dir, names[i]) >= sizeof host
         || (size_t)snprintf(sub, sizeof sub, "%s%s%s", rel, rel[0] ? "/" : "",
                             names[i]) >= sizeof sub) {
            s_mods_dropped++;
            continue;
        }
        if (stat(host, &st) != 0) continue;
        if (S_ISDIR(st.st_mode))
            walk(pack, host, sub, depth + 1);
        else if (S_ISREG(st.st_mode))
            add_entry(sub, host, pack);
    }
    free_names(names, n);
}

/* ---- the game's own copies on Z: ------------------------------------------
 *
 * The first time the game reads a character, stage, mission, object, event or
 * menu file from the disc it writes a copy to its cache drive (Z:, which is
 * <save>/Cache here) and reads that copy from then on. A lookup never looks
 * under the save folder, so a pack's file would be passed over once the game
 * had copied the stock one, and a copy made while the pack was on would stay
 * after the pack was gone.
 *
 * So at launch the copy of every file a pack carries now, or carried at the
 * last launch, is deleted. The game then finds no copy, reads the disc's
 * path, which a pack answers for, and makes its copy again itself. That also
 * leaves the copies' padding (whole 512-byte sectors, which the game counts
 * on) to the game.
 *
 * What was carried last time is kept in a text file in the save folder, one
 * game-relative path a line. Only <save>/Cache/Media/... is ever deleted from,
 * and never Media/Mark or Media/Cache, which hold what the game builds rather
 * than copies. Songs are streamed from the disc and have no copy. */
#define MODS_CARRIED_NAME "mods-carried.txt"

/* 1 when the game-relative, lower-case path may have a copy on Z: */
static int has_cached_copy(const char *key)
{
    const char *p;
    if (strncmp(key, "media/", 6) != 0 || !key[6]) return 0;
    if (!strncmp(key, "media/mark/", 11) || !strncmp(key, "media/cache/", 12)
     || !strncmp(key, "media/z_adx/", 12)) return 0;
    /* The list is a file somebody can edit: nothing that climbs out. */
    for (p = key; *p; p = strchr(p, '/') ? strchr(p, '/') + 1 : p + strlen(p))
        if (p[0] == '/' || (p[0] == '.' && (p[1] == '/' || !p[1]
            || (p[1] == '.' && (p[2] == '/' || !p[2])))))
            return 0;
    return !strchr(key, '\\');
}

/* The spelling of `name` (n bytes) in the folder `dir`, ignoring case. The
 * game names its copies as it asks for them, which need not be how the pack
 * does. Returns 0 when there is none. */
static int spelt_in(const char *dir, const char *name, size_t n, char *out, size_t out_n)
{
    DIR *d = opendir(dir);
    struct dirent *de;
    int found = 0;
    if (!d) return 0;
    while (!found && (de = readdir(d)) != NULL)
        if (strlen(de->d_name) == n && !strncasecmp(de->d_name, name, n) && n < out_n) {
            memcpy(out, de->d_name, n + 1);
            found = 1;
        }
    closedir(d);
    return found;
}

/* Deletes the copy of `key` under the cache folder. 1 deleted, 0 there was
 * none, -1 it is there and would not go. */
static int drop_cached_copy(const char *cache, const char *key)
{
    char path[MODS_PATH_MAX];
    struct stat st;
    size_t at;
    const char *p = key;
    if ((size_t)snprintf(path, sizeof path, "%s/%s", cache, key) >= sizeof path) return 0;
    if (lstat(path, &st) != 0) {
#ifdef __SWITCH__
        return 0;      /* the SD card ignores case already */
#endif
        snprintf(path, sizeof path, "%s", cache);
        at = strlen(path);
        while (*p) {
            const char *slash = strchr(p, '/');
            size_t n = slash ? (size_t)(slash - p) : strlen(p);
            char leaf[256];
            if (at + 1 + n >= sizeof path || !spelt_in(path, p, n, leaf, sizeof leaf)) return 0;
            path[at++] = '/';
            memcpy(path + at, leaf, n + 1);
            at += n;
            p += n + (slash ? 1 : 0);
        }
        if (lstat(path, &st) != 0) return 0;
    }
    if (!S_ISREG(st.st_mode)) return 0;
    if (unlink(path) == 0) return 1;
    fprintf(stderr, "[MODS] the game's copy %s could not be deleted (errno %d), so the game "
                    "may read it in place of the pack's or the stock file\n", path, errno);
    return -1;
}

static void cached_copies_refresh(void)
{
    char cache[MODS_PATH_MAX], list[MODS_PATH_MAX], temp[MODS_PATH_MAX], line[MODS_PATH_MAX + 2];
    int i, dropped = 0, had = 0, want = 0, kept = 0;
    FILE *f;
    if (!s_mods_save[0]
     || (size_t)snprintf(cache, sizeof cache, "%s/Cache", s_mods_save) >= sizeof cache
     || (size_t)snprintf(list, sizeof list, "%s/" MODS_CARRIED_NAME, s_mods_save) >= sizeof list
     || (size_t)snprintf(temp, sizeof temp, "%s/" MODS_CARRIED_NAME "~", s_mods_save) >= sizeof temp)
        return;
    for (i = 0; i < s_mods_n; i++) want += has_cached_copy(s_mods[i].key);

    /* A list that can be added to: a copy that would not go stays on it. */
    f = fopen(list, "r");
    if (!f && !want) return;       /* no pack has ever had such a file: nothing touched */
    {
        FILE *out = fopen(temp, "w");
        int bad = !out;
        while (f && fgets(line, sizeof line, f)) {
            ModEntry probe;
            line[strcspn(line, "\r\n")] = '\0';
            had = 1;
            if (!has_cached_copy(line)) continue;
            probe.key = line;
            if (s_mods_n && bsearch(&probe, s_mods, (size_t)s_mods_n, sizeof *s_mods, cmp_entry))
                continue;          /* carried still: below */
            i = drop_cached_copy(cache, line);
            dropped += i == 1;
            if (i < 0) { kept++; if (out && fprintf(out, "%s\n", line) < 0) bad = 1; }
        }
        if (f) fclose(f);
        for (i = 0; i < s_mods_n; i++) {
            if (!has_cached_copy(s_mods[i].key)) continue;
            dropped += drop_cached_copy(cache, s_mods[i].key) == 1;
            if (out && fprintf(out, "%s\n", s_mods[i].key) < 0) bad = 1;
        }
        if (out && fclose(out) != 0) bad = 1;
        if (!bad && !want && !kept) {
            unlink(temp);
            if (had || f) unlink(list);
        } else if (!bad) {
#ifdef __SWITCH__
            unlink(list);          /* the SD card's rename does not replace */
#endif
            bad = rename(temp, list) != 0;
        }
        if (bad) {
            unlink(temp);
            fprintf(stderr, "[MODS] could not write %s: a pack taken out later may leave the "
                            "game's copies of its files behind\n", list);
        }
    }
    if (dropped)
        fprintf(stderr, "[MODS] %d cop%s on Z: taken out, for the game to make again\n",
                dropped, dropped == 1 ? "y" : "ies");
}

void xbox_mods_reset(void)
{
    int i;
    for (i = 0; i < s_mods_n; i++) {
        free(s_mods[i].key); free(s_mods[i].host); free(s_mods[i].pack);
    }
    free(s_mods);
    s_mods = NULL;
    s_mods_n = s_mods_cap = s_mods_packs = s_mods_dropped = 0;
    s_mods_root[0] = s_mods_game[0] = s_mods_save[0] = '\0';
}

void xbox_mods_init(const char *game_dir, const char *save_dir)
{
    char **packs;
    int n, i;
    const char *slash;

    xbox_mods_reset();
    if (!game_dir || !game_dir[0]) return;
    snprintf(s_mods_game, sizeof s_mods_game, "%s", game_dir);
    snprintf(s_mods_save, sizeof s_mods_save, "%s", save_dir ? save_dir : "");

    /* The mods folder is the game folder's sibling. */
    slash = strrchr(game_dir, '/');
    if (slash && slash != game_dir)
        snprintf(s_mods_root, sizeof s_mods_root, "%.*s/mods",
                 (int)(slash - game_dir), game_dir);
    else
        snprintf(s_mods_root, sizeof s_mods_root, "mods");

    n = list_names(s_mods_root, &packs);
    /* A "Media" folder straight under mods/ is the game's own folder name, so
     * it is files dropped in without a pack: they count as one pack, applied
     * first, so any named pack wins over them. */
    for (i = 0; i < n; i++) {
        char dir[MODS_PATH_MAX];
        struct stat st;
        if (strcasecmp(packs[i], "Media") != 0) continue;
        if ((size_t)snprintf(dir, sizeof dir, "%s/%s", s_mods_root, packs[i]) >= sizeof dir)
            continue;
        if (stat(dir, &st) != 0 || !S_ISDIR(st.st_mode)) continue;
        s_mods_packs++;
        walk("(loose files)", dir, packs[i], 0);
    }
    for (i = 0; i < n; i++) {
        char dir[MODS_PATH_MAX];
        struct stat st;
        if (!strcasecmp(packs[i], "Media")) continue;
        if ((size_t)snprintf(dir, sizeof dir, "%s/%s", s_mods_root, packs[i]) >= sizeof dir)
            continue;
        if (stat(dir, &st) != 0 || !S_ISDIR(st.st_mode)) continue;   /* loose files: not a pack */
        s_mods_packs++;
        walk(packs[i], dir, "", 0);
    }
    free_names(packs, n);

    if (s_mods_n > 1) qsort(s_mods, (size_t)s_mods_n, sizeof *s_mods, cmp_entry);
    if (s_mods_packs)
        fprintf(stderr, "[MODS] %s: %d pack%s, %d file%s%s\n", s_mods_root,
                s_mods_packs, s_mods_packs == 1 ? "" : "s",
                s_mods_n, s_mods_n == 1 ? "" : "s",
                s_mods_dropped ? " (some skipped: too many or names too long)" : "");
    for (i = 0; i < s_mods_n; i++)
        fprintf(stderr, "[MODS]   %s <- %s\n", s_mods[i].key, s_mods[i].pack);
    cached_copies_refresh();
}

int xbox_mods_count(void) { return s_mods_n; }

static int has_dir_prefix(const char *path, const char *dir, const char **rest)
{
    size_t n = strlen(dir);
    if (!n || strncasecmp(path, dir, n) != 0 || path[n] != '/') return 0;
    *rest = path + n + 1;
    return 1;
}

int xbox_mods_lookup(const char *host_path, char *out, size_t out_n)
{
    const char *rel;
    char key[MODS_PATH_MAX];
    ModEntry probe, *hit;

    if (!s_mods_n || !host_path || !out || !out_n) return 0;
    if (s_mods_save[0] && has_dir_prefix(host_path, s_mods_save, &rel)) return 0;
    if (!has_dir_prefix(host_path, s_mods_game, &rel)) return 0;
    while (*rel == '/') rel++;
    lower_copy(key, rel, sizeof key);
    probe.key = key;
    hit = (ModEntry *)bsearch(&probe, s_mods, (size_t)s_mods_n, sizeof *s_mods, cmp_entry);
    if (!hit || strlen(hit->host) >= out_n) return 0;
    memcpy(out, hit->host, strlen(hit->host) + 1);
    return 1;
}

int xbox_mods_song_name(const char *stem, char *artist, size_t an, char *title, size_t tn)
{
    char key[MODS_PATH_MAX];
    ModEntry probe, *hit;
    if (!s_mods_n || !stem || !stem[0]) return 0;
    snprintf(key, sizeof key, "media/z_adx/bgm/%s.adx", stem);
    lower_copy(key, key, sizeof key);
    probe.key = key;
    hit = (ModEntry *)bsearch(&probe, s_mods, (size_t)s_mods_n, sizeof *s_mods, cmp_entry);
    if (!hit) return 0;
    /* A replaced song must never show the stock song's name: the player
     * would read the wrong song on screen. With no name file, the pack's
     * own name is the best label there is. */
    if (!xbox_song_name_file(hit->host, artist, an, title, tn)) {
        if (artist && an) artist[0] = 0;
        if (title && tn) snprintf(title, tn, "%s", hit->pack);
    }
    return 1;
}

#else  /* _WIN32 */

void xbox_mods_init(const char *game_dir, const char *save_dir) { (void)game_dir; (void)save_dir; }
void xbox_mods_reset(void) {}
int  xbox_mods_count(void) { return 0; }
int  xbox_mods_lookup(const char *host_path, char *out, size_t out_n)
{ (void)host_path; (void)out; (void)out_n; return 0; }
int  xbox_mods_song_name(const char *stem, char *artist, size_t an, char *title, size_t tn)
{ (void)stem; (void)artist; (void)an; (void)title; (void)tn; return 0; }

#endif

/* A song's name file is plain text beside it, so a pack maker (or Encore
 * Studio) can name a song without any format of ours inside the ADX. It is
 * read when the song starts, not at launch: a song start is rare, and the
 * launch scan stays one directory walk. Line ends of either kind and a
 * UTF-8 byte order mark are taken off. */
static void take_line(const char **p, char *out, size_t n)
{
    size_t k = 0;
    while (**p && **p != '\n' && **p != '\r') {
        if (out && k + 1 < n) out[k++] = **p;
        (*p)++;
    }
    while (k && (out[k - 1] == ' ' || out[k - 1] == '\t')) k--;
    if (out && n) out[k] = 0;
    if (**p == '\r') (*p)++;
    if (**p == '\n') (*p)++;
}

int xbox_song_name_file(const char *adx_path, char *artist, size_t an, char *title, size_t tn)
{
    char path[1024], buf[512];
    const char *dot, *p = buf;
    size_t n;
    FILE *f;
    if (!adx_path || !title || !tn) return 0;
    dot = strrchr(adx_path, '.');
    if (!dot || strchr(dot, '/') || strchr(dot, '\\')) dot = adx_path + strlen(adx_path);
    if ((size_t)snprintf(path, sizeof path, "%.*s.txt", (int)(dot - adx_path), adx_path) >= sizeof path)
        return 0;
    if (!(f = fopen(path, "rb"))) return 0;
    n = fread(buf, 1, sizeof buf - 1, f);
    fclose(f);
    buf[n] = 0;
    if (n >= 3 && (unsigned char)buf[0] == 0xEF && (unsigned char)buf[1] == 0xBB
        && (unsigned char)buf[2] == 0xBF)
        p += 3;
    take_line(&p, title, tn);
    if (artist && an) take_line(&p, artist, an);
    return title[0] != 0;
}
