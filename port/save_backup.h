/* ---- save_backup ---- */
/* Launch-time save backups for Android: the Switch boot snapshot
 * (port/switch/jsrf_switch.c, the save_backup block there) ported to
 * this side, with the Android set and folder names.
 *
 * At every launch, before the engine starts, the save-bearing files
 * are copied byte-exact into <base>/save-backups/<stamp>-launch/:
 * game/UDATA/5345000a (the game's saved games, under the title's own
 * folder in the game folder) and mods/graffiti-import/done (the
 * imported graffiti tags' source containers, the only other thing a
 * bad run can lose that the game cannot recreate). <base> is the
 * app's own folder (getExternalFilesDir), the game folder's sibling.
 * The setup screen's own backups live in the same save-backups/
 * folder as <stamp>-setup (SaveGuard.java); the two families share
 * the folder and never touch each other's entries.
 *
 * A launch whose set is unchanged since the newest launch backup
 * makes no new copy (the set's FNV-1a manifest digest is compared
 * against the newest backup's manifest). The newest five launch
 * backups are kept. Any failure is reported and otherwise ignored:
 * this code must never stop a launch or touch anything outside
 * save-backups/.
 *
 * Kept free of platform calls (the clock_floor_decide pattern) so
 * the host test in tests/save_backup_android can compile it
 * verbatim. */

#include <ctype.h>
#include <dirent.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

#define SB_PATH_MAX  768
#define SB_MAX_FILES 4096
#define SB_DEPTH_MAX 16

typedef struct {
    char rel[SB_PATH_MAX];      /* path relative to the app folder */
    unsigned long long size;
    uint64_t hash;              /* FNV-1a 64 of the file's bytes */
} SbFile;

typedef struct {
    SbFile files[SB_MAX_FILES];
    int count;
    int errors;                 /* sources that could not be read */
    int truncated;              /* a walk cap was hit: set is partial */
    unsigned long long bytes;
    uint64_t digest;            /* FNV-1a 64 over the manifest lines */
} SbSet;

static uint64_t sb_fnv(const void *data, size_t len, uint64_t h)
{
    const unsigned char *p = (const unsigned char *)data;
    size_t i;
    for (i = 0; i < len; i++) { h ^= (uint64_t)p[i]; h *= 1099511628211ULL; }
    return h;
}

static int sb_hash_file(const char *path, uint64_t *hash_out,
                        unsigned long long *size_out)
{
    FILE *f = fopen(path, "rb");
    unsigned char buf[8192];
    size_t n;
    uint64_t h = 1469598103934665603ULL;
    unsigned long long total = 0;
    if (!f) return -1;
    while ((n = fread(buf, 1, sizeof buf, f)) > 0) {
        h = sb_fnv(buf, n, h);
        total += (unsigned long long)n;
    }
    if (ferror(f)) { fclose(f); return -1; }
    fclose(f);
    *hash_out = h;
    *size_out = total;
    return 0;
}

static char *sb_strdup(const char *s)
{
    size_t n = strlen(s) + 1;
    char *p = (char *)malloc(n);
    if (p) memcpy(p, s, n);
    return p;
}

static void sb_mkdir_p(const char *path)
{
    char tmp[SB_PATH_MAX];
    size_t len = strlen(path);
    char *p;
    if (len == 0 || len >= sizeof tmp) return;
    memcpy(tmp, path, len + 1);
    for (p = tmp + 1; *p; p++) {
        if (*p == '/') { *p = '\0'; mkdir(tmp, 0755); *p = '/'; }
    }
    mkdir(tmp, 0755);
}

static void sb_mkdir_parent(const char *path)
{
    char tmp[SB_PATH_MAX];
    size_t len = strlen(path);
    char *slash;
    if (len == 0 || len >= sizeof tmp) return;
    memcpy(tmp, path, len + 1);
    slash = strrchr(tmp, '/');
    if (slash && slash != tmp) { *slash = '\0'; sb_mkdir_p(tmp); }
}

static int sb_cmp_names(const void *a, const void *b)
{
    return strcmp(*(const char *const *)a, *(const char *const *)b);
}

static int sb_cmp_files(const void *a, const void *b)
{
    return strcmp(((const SbFile *)a)->rel, ((const SbFile *)b)->rel);
}

static int sb_cmp_rows(const void *a, const void *b)
{
    return strcmp((const char *)a, (const char *)b);
}

static void sb_add_entry(SbSet *set, const char *base, const char *rel)
{
    char path[SB_PATH_MAX];
    SbFile *e;
    snprintf(path, sizeof path, "%s/%s", base, rel);
    if (set->count >= SB_MAX_FILES) { set->truncated = 1; return; }
    e = &set->files[set->count];
    if (sb_hash_file(path, &e->hash, &e->size) != 0) { set->errors++; return; }
    snprintf(e->rel, sizeof e->rel, "%s", rel);
    set->bytes += e->size;
    set->count++;
}

static void sb_walk(SbSet *set, const char *base, const char *rel, int depth)
{
    char path[SB_PATH_MAX];
    DIR *d;
    struct dirent *de;
    char **names = NULL;
    size_t count = 0, cap = 0, i;
    snprintf(path, sizeof path, "%s/%s", base, rel);
    d = opendir(path);
    if (!d) return;                     /* absent tree: nothing to copy */
    while ((de = readdir(d)) != NULL) {
        if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, "..")) continue;
        if (count == cap) {
            char **nn = (char **)realloc(names, (cap = cap ? cap * 2 : 32) * sizeof *names);
            if (!nn) { set->errors++; break; }
            names = nn;
        }
        if (!(names[count] = sb_strdup(de->d_name))) { set->errors++; break; }
        count++;
    }
    closedir(d);
    if (count > 1) qsort(names, count, sizeof *names, sb_cmp_names);
    for (i = 0; i < count; i++) {
        char child[SB_PATH_MAX], full[SB_PATH_MAX];
        struct stat st;
        snprintf(child, sizeof child, "%s/%s", rel, names[i]);
        snprintf(full, sizeof full, "%s/%s", base, child);
        /* lstat, the same rule as the rest of this header (row 1096):
         * a link is neither followed into a folder nor collected as a
         * file, so a link planted in the save tree cannot pull outside
         * files into the backup set. */
        if (lstat(full, &st) == 0) {
            if (S_ISDIR(st.st_mode)) {
                if (depth < SB_DEPTH_MAX) sb_walk(set, base, child, depth + 1);
                else set->truncated = 1;
            } else if (S_ISREG(st.st_mode)) {
                sb_add_entry(set, base, child);
            }
        }
        free(names[i]);
    }
    free(names);
}

static void sb_collect(SbSet *set, const char *base)
{
    set->count = 0;
    set->errors = 0;
    set->truncated = 0;
    set->bytes = 0;
    sb_walk(set, base, "game/UDATA/5345000a", 0);
    sb_walk(set, base, "mods/graffiti-import/done", 0);
    if (set->count > 1)
        qsort(set->files, (size_t)set->count, sizeof(SbFile), sb_cmp_files);
    {
        uint64_t h = 1469598103934665603ULL;
        int i;
        for (i = 0; i < set->count; i++) {
            char line[SB_PATH_MAX + 64];
            int n = snprintf(line, sizeof line, "%s %llu %016llx\n",
                             set->files[i].rel, set->files[i].size,
                             (unsigned long long)set->files[i].hash);
            if (n > 0) h = sb_fnv(line, (size_t)n, h);
        }
        set->digest = h;
    }
}

static int sb_copy_file(const char *src, const char *dst)
{
    FILE *in = fopen(src, "rb");
    FILE *out;
    unsigned char buf[8192];
    size_t n;
    int bad = 0;
    if (!in) return -1;
    out = fopen(dst, "wb");
    if (!out) { fclose(in); return -1; }
    while ((n = fread(buf, 1, sizeof buf, in)) > 0) {
        if (fwrite(buf, 1, n, out) != n) { bad = 1; break; }
    }
    if (ferror(in)) bad = 1;
    fclose(in);
    if (fclose(out) != 0) bad = 1;
    return bad ? -1 : 0;
}

/* Removes a file or a folder tree. Only ever called on paths inside
 * save-backups/ that this code constructed: the partial folder of a
 * failed run, and rotated-out launch folders. lstat throughout
 * (row 1096): a link inside a backup is unlinked itself, never
 * followed into whatever it points at. */
static void sb_remove_tree(const char *path)
{
    struct stat st;
    if (lstat(path, &st) != 0) return;
    if (S_ISDIR(st.st_mode)) {
        DIR *d = opendir(path);
        if (d) {
            struct dirent *de;
            while ((de = readdir(d)) != NULL) {
                char child[SB_PATH_MAX];
                if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, "..")) continue;
                snprintf(child, sizeof child, "%s/%s", path, de->d_name);
                sb_remove_tree(child);
            }
            closedir(d);
        }
        rmdir(path);
    } else {
        remove(path);
    }
}

/* A launch backup's folder name: <YYYYMMDD>-<HHMMSS>-launch, plus
 * the -2, -3... forms a same-second collision takes. The setup
 * screen's <stamp>-setup folders share save-backups/ and never
 * match this, so listing and pruning stay inside the launch
 * family. */
static int sb_is_launch_name(const char *name)
{
    int i;
    for (i = 0; i < 8; i++)
        if (!isdigit((unsigned char)name[i])) return 0;
    if (name[8] != '-') return 0;
    for (i = 9; i < 15; i++)
        if (!isdigit((unsigned char)name[i])) return 0;
    if (strncmp(name + 15, "-launch", 7)) return 0;
    if (!name[22]) return 1;
    if (name[22] != '-') return 0;
    for (i = 23; name[i]; i++)
        if (!isdigit((unsigned char)name[i])) return 0;
    return i > 23;
}

/* Lists the launch folders' names in root, oldest first (the UTC
 * stamp sorts chronologically). Returns the count, capped at max. */
static int sb_list_backups(const char *root, char (*names)[64], int max)
{
    DIR *d = opendir(root);
    struct dirent *de;
    int count = 0;
    if (!d) return 0;
    while ((de = readdir(d)) != NULL) {
        char full[SB_PATH_MAX];
        struct stat st;
        if (!sb_is_launch_name(de->d_name)) continue;
        snprintf(full, sizeof full, "%s/%s", root, de->d_name);
        if (lstat(full, &st) != 0 || !S_ISDIR(st.st_mode)) continue;
        if (count < max) {
            snprintf(names[count], 64, "%s", de->d_name);
            count++;
        }
    }
    closedir(d);
    if (count > 1) qsort(names, (size_t)count, 64, sb_cmp_rows);
    return count;
}

static int sb_read_digest(const char *backup_dir, uint64_t *digest_out)
{
    char path[SB_PATH_MAX];
    char line[128];
    FILE *f;
    snprintf(path, sizeof path, "%s/manifest.txt", backup_dir);
    f = fopen(path, "r");
    if (!f) return -1;
    while (fgets(line, sizeof line, f)) {
        if (!strncmp(line, "digest ", 7)) {
            *digest_out = (uint64_t)strtoull(line + 7, NULL, 16);
            fclose(f);
            return 0;
        }
    }
    fclose(f);
    return -1;
}

static const char sb_howto[] =
    "JSRF Encore keeps the newest few launch-time backups of your\n"
    "saves in this folder, one per launch that changed anything,\n"
    "named by the UTC time of the launch. A launch backup (the\n"
    "folders ending in -launch) holds the game's saves under\n"
    "game/UDATA/5345000a and the imported graffiti tags under\n"
    "mods/graffiti-import/done. Folders ending in -setup are the\n"
    "setup screen's own backups, made when a disc image is picked\n"
    "again; they hold the same saves, the same way.\n"
    "\n"
    "To restore a launch backup: quit the game first. Copy the\n"
    "backup's game/UDATA/5345000a folder back into game/UDATA/,\n"
    "replacing what is there, and its mods/graffiti-import/done\n"
    "folder back into mods/graffiti-import/. Then launch the\n"
    "game as usual.\n";

/* Backs up the save-bearing set under base. stamp is the caller's
 * UTC stamp (YYYYMMDD-HHMMSS). keep is how many launch backups to
 * retain. Returns 1 when a new backup was made, 0 when there was
 * nothing to do (no save files yet, or the set is unchanged since
 * the newest launch backup), -1 on failure. report always says
 * what happened; the caller logs it and never branches on the
 * result. */
static int save_backup_run(const char *base, const char *stamp, int keep,
                           char *report, size_t report_sz)
{
    static SbSet set;
    char root[SB_PATH_MAX];
    char name[64];
    char dest[SB_PATH_MAX];
    int i, nbackups;
    char backups[64][64];

    sb_collect(&set, base);
    if (set.count == 0) {
        snprintf(report, report_sz, "no save files yet, nothing to back up");
        return 0;
    }
    snprintf(root, sizeof root, "%s/save-backups", base);
    nbackups = sb_list_backups(root, backups, 64);
    if (nbackups > 0) {
        char newest[SB_PATH_MAX];
        uint64_t prev = 0;
        snprintf(newest, sizeof newest, "%s/%s", root, backups[nbackups - 1]);
        if (sb_read_digest(newest, &prev) == 0 && prev == set.digest) {
            snprintf(report, report_sz,
                     "skipped (unchanged since %s)", backups[nbackups - 1]);
            return 0;
        }
    }
    sb_mkdir_p(root);
    {
        char howto[SB_PATH_MAX];
        struct stat st;
        snprintf(howto, sizeof howto, "%s/HOW-TO-RESTORE.txt", root);
        if (stat(howto, &st) != 0) {
            FILE *f = fopen(howto, "w");
            if (f) { fputs(sb_howto, f); fclose(f); }
        }
    }
    snprintf(name, sizeof name, "%s-launch", stamp);
    for (i = 2; ; i++) {
        struct stat st;
        snprintf(dest, sizeof dest, "%s/%s", root, name);
        if (stat(dest, &st) != 0) break;
        snprintf(name, sizeof name, "%s-launch-%d", stamp, i);
    }
    sb_mkdir_p(dest);
    for (i = 0; i < set.count; i++) {
        char src[SB_PATH_MAX], dst[SB_PATH_MAX];
        snprintf(src, sizeof src, "%s/%s", base, set.files[i].rel);
        snprintf(dst, sizeof dst, "%s/%s", dest, set.files[i].rel);
        sb_mkdir_parent(dst);
        if (sb_copy_file(src, dst) != 0) {
            sb_remove_tree(dest);
            snprintf(report, report_sz, "FAILED (could not copy %s), continuing without one",
                     set.files[i].rel);
            return -1;
        }
    }
    {
        char mpath[SB_PATH_MAX];
        FILE *f;
        snprintf(mpath, sizeof mpath, "%s/manifest.txt", dest);
        f = fopen(mpath, "w");
        if (!f) {
            sb_remove_tree(dest);
            snprintf(report, report_sz, "FAILED (could not write the backup manifest), continuing without one");
            return -1;
        }
        fprintf(f, "digest %016llx\n", (unsigned long long)set.digest);
        for (i = 0; i < set.count; i++)
            fprintf(f, "%s %llu %016llx\n", set.files[i].rel, set.files[i].size,
                    (unsigned long long)set.files[i].hash);
        if (fclose(f) != 0) {
            sb_remove_tree(dest);
            snprintf(report, report_sz, "FAILED (could not finish the backup manifest), continuing without one");
            return -1;
        }
    }
    for (i = 0; i < set.count; i++) {
        char dst[SB_PATH_MAX];
        uint64_t h;
        unsigned long long sz;
        snprintf(dst, sizeof dst, "%s/%s", dest, set.files[i].rel);
        if (sb_hash_file(dst, &h, &sz) != 0 || h != set.files[i].hash
                || sz != set.files[i].size) {
            sb_remove_tree(dest);
            snprintf(report, report_sz, "FAILED (the copy of %s did not verify), continuing without one",
                     set.files[i].rel);
            return -1;
        }
    }
    if (set.errors == 0 && !set.truncated && keep > 0) {
        nbackups = sb_list_backups(root, backups, 64);
        while (nbackups > keep) {
            char old[SB_PATH_MAX];
            int i, idx = -1, before = nbackups;
            /* Never the folder this run just wrote (name): with
             * the clock behind the older stamps it sorts oldest
             * of all, and the rotation would delete the backup it
             * exists to keep (Review 3). It still counts toward
             * keep; the next-oldest goes instead. */
            for (i = 0; i < nbackups; i++)
                if (strcmp(backups[i], name) != 0) { idx = i; break; }
            if (idx < 0) break;
            snprintf(old, sizeof old, "%s/%s", root, backups[idx]);
            sb_remove_tree(old);
            nbackups = sb_list_backups(root, backups, 64);
            /* One failed pass stops the rotation (row 1096): a
             * folder that will not delete would otherwise be
             * retried in this loop forever, at every app start. */
            if (nbackups >= before) break;
        }
    }
    snprintf(report, report_sz, "%d file(s), %llu B -> save-backups/%s%s",
             set.count, set.bytes, name,
             (set.errors || set.truncated) ? " (partial set: some sources unreadable)" : "");
    return 1;
}
/* ---- end save_backup ---- */
