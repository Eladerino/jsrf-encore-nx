/* track_remove_fs.h -- REMOVE CUSTOM TRACK's host-filesystem half:
 * the exact-name check and the verified backup the removal makes
 * before anything is deleted.
 *
 * The check: the leaf the menu listed must be a directory entry of
 * the custom_tracks folder byte-equal to it (trkrm_find_exact),
 * and a regular file, not a link (trkrm_stat_entry, on lstat, so a
 * link is seen as a link and refused whatever it points at).
 *
 * The backup: only the track's own files -- the track file and,
 * when it has one, its name file -- are copied into
 * save-backups/<stamp>-removetrack/ with a MANIFEST.txt, and
 * verified file by file against the source (size and FNV-1a over
 * the bytes, the save_backup.h manifest shape) before the caller
 * may proceed. (Review 3's correction: the first version copied
 * the whole store, hundreds of MB with a BGM pack, ten copies
 * deep, with no free-space check, on the game thread -- a good
 * way to fill the storage the saves live on. The wiring now
 * checks the free space first, through trkrm_space_enough here,
 * and runs the sequence off the game thread.) Any source that
 * cannot be read, any symlink, and any mismatch fails the whole
 * backup, and a failed backup refuses the removal. This is
 * grfi_remove_fs.h's machinery in the shape a flat folder of
 * files needs; the two stand side by side on purpose, each
 * tested by its own suite.
 *
 * POSIX only, like the host test that drives it
 * (tests/track_remove/test_remove.c). On Windows the helpers
 * refuse, so a removal there refuses too rather than deleting
 * without its backup. */
#ifndef TRACK_REMOVE_FS_H
#define TRACK_REMOVE_FS_H

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if !defined(_WIN32)

#include <dirent.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/types.h>
#include <unistd.h>

#define TRKRM_PATH_MAX 1024
#define TRKRM_MAX_FILES 8192
#define TRKRM_DEPTH_MAX 16

typedef struct {
    char rel[TRKRM_PATH_MAX];
    unsigned long long size;
    uint64_t hash;              /* FNV-1a 64 of the file's bytes */
} TrkrmFile;

static uint64_t trkrm_fnv(const void *data, size_t len, uint64_t h)
{
    const unsigned char *p = (const unsigned char *)data;
    size_t i;
    for (i = 0; i < len; i++) { h ^= (uint64_t)p[i]; h *= 1099511628211ULL; }
    return h;
}

static int trkrm_hash_file(const char *path, uint64_t *hash_out,
                           unsigned long long *size_out)
{
    FILE *f = fopen(path, "rb");
    unsigned char buf[8192];
    size_t n;
    uint64_t h = 1469598103934665603ULL;
    unsigned long long total = 0;
    if (!f) return -1;
    while ((n = fread(buf, 1, sizeof buf, f)) > 0) {
        h = trkrm_fnv(buf, n, h);
        total += (unsigned long long)n;
    }
    if (ferror(f)) { fclose(f); return -1; }
    fclose(f);
    *hash_out = h;
    *size_out = total;
    return 0;
}

/* The path is there, a regular file, and not a link: 1, with its
 * size. Anything else -- absent, a folder, a link -- is 0. */
static int trkrm_stat_entry(const char *path, long *size_out)
{
    struct stat st;
    if (lstat(path, &st) != 0) return 0;
    if (!S_ISREG(st.st_mode)) return 0;
    if (size_out) *size_out = (long)st.st_size;
    return 1;
}

static int trkrm_path_exists(const char *path)
{
    struct stat st;
    return lstat(path, &st) == 0;
}

/* A directory entry of dir byte-equal to leaf: the name is found,
 * never constructed into existence. */
static int trkrm_find_exact(const char *dir, const char *leaf)
{
    DIR *d = opendir(dir);
    struct dirent *de;
    int found = 0;
    if (!d) return 0;
    while ((de = readdir(d)) != NULL) {
        if (strcmp(de->d_name, leaf) == 0) { found = 1; break; }
    }
    closedir(d);
    return found;
}

static void trkrm_mkdir_p(const char *path)
{
    char tmp[TRKRM_PATH_MAX];
    size_t len = strlen(path);
    char *p;
    if (len == 0 || len >= sizeof tmp) return;
    memcpy(tmp, path, len + 1);
    for (p = tmp + 1; *p; p++) {
        if (*p == '/') { *p = '\0'; mkdir(tmp, 0755); *p = '/'; }
    }
    mkdir(tmp, 0755);
}

static void trkrm_mkdir_parent(const char *path)
{
    char tmp[TRKRM_PATH_MAX];
    size_t len = strlen(path);
    char *slash;
    if (len == 0 || len >= sizeof tmp) return;
    memcpy(tmp, path, len + 1);
    slash = strrchr(tmp, '/');
    if (slash && slash != tmp) { *slash = '\0'; trkrm_mkdir_p(tmp); }
}

static int trkrm_cmp_names(const void *a, const void *b)
{
    return strcmp(*(const char *const *)a, *(const char *const *)b);
}

static int trkrm_cmp_files(const void *a, const void *b)
{
    return strcmp(((const TrkrmFile *)a)->rel, ((const TrkrmFile *)b)->rel);
}

typedef struct {
    TrkrmFile files[TRKRM_MAX_FILES];
    int count;
    int errors;                 /* unreadable sources, links, caps hit */
} TrkrmSet;

static void trkrm_walk(TrkrmSet *set, const char *base, const char *rel,
                       int depth)
{
    char dir[TRKRM_PATH_MAX];
    DIR *d;
    struct dirent *de;
    char **names = NULL;
    size_t count = 0, cap = 0, i;

    if (rel[0])
        snprintf(dir, sizeof dir, "%s/%s", base, rel);
    else
        snprintf(dir, sizeof dir, "%s", base);
    d = opendir(dir);
    if (!d) { set->errors++; return; }
    while ((de = readdir(d)) != NULL) {
        if (strcmp(de->d_name, ".") == 0 || strcmp(de->d_name, "..") == 0)
            continue;
        if (count == cap) {
            char **nn = (char **)realloc(names,
                (cap = cap ? cap * 2 : 32) * sizeof *names);
            if (!nn) { set->errors++; break; }
            names = nn;
        }
        names[count] = strdup(de->d_name);
        if (!names[count]) { set->errors++; break; }
        count++;
    }
    closedir(d);
    if (count > 1)
        qsort(names, count, sizeof *names, trkrm_cmp_names);
    for (i = 0; i < count; i++) {
        char child[TRKRM_PATH_MAX], full[TRKRM_PATH_MAX];
        struct stat st;
        if (rel[0])
            snprintf(child, sizeof child, "%s/%s", rel, names[i]);
        else
            snprintf(child, sizeof child, "%s", names[i]);
        snprintf(full, sizeof full, "%s/%s", base, child);
        if (lstat(full, &st) != 0) {
            set->errors++;
        } else if (S_ISLNK(st.st_mode)) {
            set->errors++;      /* a link is never followed or copied */
        } else if (S_ISDIR(st.st_mode)) {
            if (depth < TRKRM_DEPTH_MAX)
                trkrm_walk(set, base, child, depth + 1);
            else
                set->errors++;
        } else if (S_ISREG(st.st_mode)) {
            TrkrmFile *e;
            if (set->count >= TRKRM_MAX_FILES) { set->errors++; }
            else {
                e = &set->files[set->count];
                if (trkrm_hash_file(full, &e->hash, &e->size) != 0)
                    set->errors++;
                else {
                    snprintf(e->rel, sizeof e->rel, "%s", child);
                    set->count++;
                }
            }
        }
        free(names[i]);
    }
    free(names);
}

static int trkrm_copy_file(const char *src, const char *dst)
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
    if (fclose(out) != 0) bad = 1;
    fclose(in);
    return bad ? -1 : 0;
}

/* Free bytes on the filesystem holding path, or -1 when the
 * question cannot be answered. */
static long long trkrm_free_bytes(const char *path)
{
    struct statvfs v;
    if (statvfs(path, &v) != 0) return -1;
    return (long long)v.f_bavail * (long long)v.f_frsize;
}

/* 1 when the filesystem holding path has room for need bytes.
 * Fails closed: a backup that might not fit is not made, so an
 * unanswerable question is a refusal (Review 3: a removal must
 * never be what fills the storage the saves live on). */
static int trkrm_space_enough(const char *path,
                              unsigned long long need)
{
    long long freeb = trkrm_free_bytes(path);
    if (freeb < 0) return 0;
    return (unsigned long long)freeb >= need;
}

/* Copy one track's own files -- the track file leaf, and its
 * name file name_leaf when one is given (NULL when the track has
 * none, or when the name is Studio's titles.txt, which is never
 * the track's to back up or delete) -- from store_dir into
 * dest_dir (created, flat), and write dest_dir/MANIFEST.txt
 * naming them. Then verify: every copy is re-read and must match
 * size and hash, and the copied set must hold no extra files.
 * Returns 1 only when the whole backup verified. dest_dir must
 * not already hold a backup (an existing non-empty dest_dir
 * fails the walk-compare). */
static int trkrm_backup_track(const char *store_dir, const char *leaf,
                              const char *name_leaf,
                              const char *dest_dir)
{
    TrkrmFile want[2];
    int nw = 0, i;
    char mpath[TRKRM_PATH_MAX];
    FILE *mf;

    memset(want, 0, sizeof want);
    snprintf(want[nw].rel, sizeof want[nw].rel, "%s", leaf);
    nw++;
    if (name_leaf) {
        snprintf(want[nw].rel, sizeof want[nw].rel, "%s", name_leaf);
        nw++;
    }
    for (i = 0; i < nw; i++) {
        char s[TRKRM_PATH_MAX];
        long sz;
        snprintf(s, sizeof s, "%s/%s", store_dir, want[i].rel);
        /* a plain file, never a link (the verify step's rule) */
        if (!trkrm_stat_entry(s, &sz)) return 0;
        if (trkrm_hash_file(s, &want[i].hash, &want[i].size) != 0)
            return 0;
    }

    trkrm_mkdir_p(dest_dir);
    for (i = 0; i < nw; i++) {
        char s[TRKRM_PATH_MAX], d[TRKRM_PATH_MAX];
        snprintf(s, sizeof s, "%s/%s", store_dir, want[i].rel);
        snprintf(d, sizeof d, "%s/%s", dest_dir, want[i].rel);
        if (trkrm_copy_file(s, d) != 0) return 0;
    }
    snprintf(mpath, sizeof mpath, "%s/MANIFEST.txt", dest_dir);
    mf = fopen(mpath, "w");
    if (!mf) return 0;
    fprintf(mf, "remove-track backup; track %s in %s\n", leaf,
            store_dir);
    for (i = 0; i < nw; i++)
        fprintf(mf, "%s %llu %016llx\n", want[i].rel, want[i].size,
                (unsigned long long)want[i].hash);
    if (fclose(mf) != 0) return 0;

    /* Verify the copies against the sources just collected. */
    for (i = 0; i < nw; i++) {
        char d[TRKRM_PATH_MAX];
        uint64_t h;
        unsigned long long sz;
        snprintf(d, sizeof d, "%s/%s", dest_dir, want[i].rel);
        if (trkrm_hash_file(d, &h, &sz) != 0) return 0;
        if (h != want[i].hash || sz != want[i].size) return 0;
    }
    {
        static TrkrmSet dst;
        dst.count = 0;
        dst.errors = 0;
        trkrm_walk(&dst, dest_dir, "", 0);
        /* the copies plus the manifest, nothing else */
        if (dst.errors || dst.count != nw + 1) return 0;
    }
    return 1;
}

#else  /* _WIN32: refuse, so a removal refuses with us */

static int trkrm_stat_entry(const char *path, long *size_out)
{
    (void)path; (void)size_out;
    return 0;
}

static int trkrm_path_exists(const char *path)
{
    (void)path;
    return 1;                   /* assume the worst: still there */
}

static int trkrm_find_exact(const char *dir, const char *leaf)
{
    (void)dir; (void)leaf;
    return 0;
}

static long long trkrm_free_bytes(const char *path)
{
    (void)path;
    return -1;
}

static int trkrm_space_enough(const char *path,
                              unsigned long long need)
{
    (void)path; (void)need;
    return 0;
}

static int trkrm_backup_track(const char *store_dir, const char *leaf,
                              const char *name_leaf,
                              const char *dest_dir)
{
    (void)store_dir; (void)leaf; (void)name_leaf; (void)dest_dir;
    return 0;
}

#endif /* _WIN32 */

#endif /* TRACK_REMOVE_FS_H */
