/* grfi_remove_fs.h -- REMOVE IMPORTED TAG's host-filesystem half:
 * the verified backup the redo makes before anything is deleted.
 *
 * Before a tag's save folder may go, the whole UDATA title folder
 * (game/UDATA/5345000a on the host) is copied into
 * save-backups/<stamp>-remove/ -- the target folder and everything
 * around it, so a removal that somehow still went wrong leaves the
 * player's whole save set one copy away, not just the one folder.
 * The copy is verified file by file against the source (size and
 * FNV-1a over the bytes, the save_backup.h manifest shape) before
 * the caller may proceed; any source that cannot be read, any
 * symlink, and any mismatch fails the whole backup, and a failed
 * backup refuses the removal. Every copied file is fsynced before
 * it is closed, so a verified copy is a durable one. A backup
 * that fails partway takes its partial folder with it (Review 3):
 * a leftover half-copy would sit in save-backups looking like a
 * backup that never verified.
 *
 * POSIX only, like the host test that drives it
 * (tests/graffiti_import/test_remove.c). On Windows the helpers
 * refuse, so a removal there refuses too rather than deleting
 * without its backup. Kept free of platform calls beyond the
 * filesystem, in save_backup.h's shape. */

#ifndef GRFI_REMOVE_FS_H
#define GRFI_REMOVE_FS_H

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if !defined(_WIN32)

#include <dirent.h>
#include <errno.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

#define GRFIR_PATH_MAX 1024
#define GRFIR_MAX_FILES 8192
#define GRFIR_DEPTH_MAX 16

typedef struct {
    char rel[GRFIR_PATH_MAX];
    unsigned long long size;
    uint64_t hash;              /* FNV-1a 64 of the file's bytes */
} GrfirFile;

static uint64_t grfir_fnv(const void *data, size_t len, uint64_t h)
{
    const unsigned char *p = (const unsigned char *)data;
    size_t i;
    for (i = 0; i < len; i++) { h ^= (uint64_t)p[i]; h *= 1099511628211ULL; }
    return h;
}

static int grfir_hash_file(const char *path, uint64_t *hash_out,
                           unsigned long long *size_out)
{
    FILE *f = fopen(path, "rb");
    unsigned char buf[8192];
    size_t n;
    uint64_t h = 1469598103934665603ULL;
    unsigned long long total = 0;
    if (!f) return -1;
    while ((n = fread(buf, 1, sizeof buf, f)) > 0) {
        h = grfir_fnv(buf, n, h);
        total += (unsigned long long)n;
    }
    if (ferror(f)) { fclose(f); return -1; }
    fclose(f);
    *hash_out = h;
    *size_out = total;
    return 0;
}

/* Read a whole small file (SaveMeta.xbx and its kin). Returns 1
 * when the file fit and was read whole, else 0. */
static int grfir_read_file(const char *path, uint8_t *buf, size_t cap,
                           size_t *len_out)
{
    FILE *f = fopen(path, "rb");
    size_t n;
    int extra;
    if (!f) return 0;
    n = fread(buf, 1, cap, f);
    extra = fgetc(f);
    if (ferror(f) || extra != EOF) { fclose(f); return 0; }
    fclose(f);
    if (len_out) *len_out = n;
    return 1;
}

static int grfir_file_size(const char *path, long *out)
{
    struct stat st;
    if (stat(path, &st) != 0 || !S_ISREG(st.st_mode)) return 0;
    *out = (long)st.st_size;
    return 1;
}

static int grfir_path_exists(const char *path)
{
    struct stat st;
    return lstat(path, &st) == 0;
}

static void grfir_mkdir_p(const char *path)
{
    char tmp[GRFIR_PATH_MAX];
    size_t len = strlen(path);
    char *p;
    if (len == 0 || len >= sizeof tmp) return;
    memcpy(tmp, path, len + 1);
    for (p = tmp + 1; *p; p++) {
        if (*p == '/') { *p = '\0'; mkdir(tmp, 0755); *p = '/'; }
    }
    mkdir(tmp, 0755);
}

static void grfir_mkdir_parent(const char *path)
{
    char tmp[GRFIR_PATH_MAX];
    size_t len = strlen(path);
    char *slash;
    if (len == 0 || len >= sizeof tmp) return;
    memcpy(tmp, path, len + 1);
    slash = strrchr(tmp, '/');
    if (slash && slash != tmp) { *slash = '\0'; grfir_mkdir_p(tmp); }
}

static int grfir_cmp_names(const void *a, const void *b)
{
    return strcmp(*(const char *const *)a, *(const char *const *)b);
}

static int grfir_cmp_files(const void *a, const void *b)
{
    return strcmp(((const GrfirFile *)a)->rel, ((const GrfirFile *)b)->rel);
}

typedef struct {
    GrfirFile files[GRFIR_MAX_FILES];
    int count;
    int errors;                 /* unreadable sources, links, caps hit */
} GrfirSet;

static void grfir_walk(GrfirSet *set, const char *base, const char *rel,
                       int depth)
{
    char path[GRFIR_PATH_MAX];
    DIR *d;
    struct dirent *de;
    char **names = NULL;
    size_t count = 0, cap = 0, i;
    if (rel[0])
        snprintf(path, sizeof path, "%s/%s", base, rel);
    else
        snprintf(path, sizeof path, "%s", base);
    d = opendir(path);
    if (!d) { set->errors++; return; }
    while ((de = readdir(d)) != NULL) {
        if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, ".."))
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
    if (count > 1) qsort(names, count, sizeof *names, grfir_cmp_names);
    for (i = 0; i < count; i++) {
        char child[GRFIR_PATH_MAX], full[GRFIR_PATH_MAX];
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
            if (depth < GRFIR_DEPTH_MAX)
                grfir_walk(set, base, child, depth + 1);
            else
                set->errors++;
        } else if (S_ISREG(st.st_mode)) {
            GrfirFile *e;
            if (set->count >= GRFIR_MAX_FILES) { set->errors++; }
            else {
                e = &set->files[set->count];
                if (grfir_hash_file(full, &e->hash, &e->size) != 0)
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

static int grfir_copy_file(const char *src, const char *dst)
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
    /* The copy is fsynced before it is closed (Review 3): the
     * verify pass re-reads the bytes, and a copy that only ever
     * reached the page cache has not yet proven it can survive
     * the delete it authorizes. A filesystem that cannot fsync
     * (EINVAL/ENOSYS) is not held against the copy. */
    if (!bad && fflush(out) != 0) bad = 1;
    if (!bad && fsync(fileno(out)) != 0 &&
        errno != EINVAL && errno != ENOSYS)
        bad = 1;
    if (fclose(out) != 0) bad = 1;
    fclose(in);
    return bad ? -1 : 0;
}

/* Remove a file or a folder tree, lstat throughout: a link is
 * unlinked itself, never followed. Used only on a failed backup's
 * own partial folder, a path this code just made. */
static void grfir_remove_tree(const char *path)
{
    struct stat st;
    if (lstat(path, &st) != 0) return;
    if (S_ISDIR(st.st_mode)) {
        DIR *d = opendir(path);
        if (d) {
            struct dirent *de;
            while ((de = readdir(d)) != NULL) {
                char child[GRFIR_PATH_MAX];
                if (!strcmp(de->d_name, ".") ||
                    !strcmp(de->d_name, ".."))
                    continue;
                snprintf(child, sizeof child, "%s/%s", path,
                         de->d_name);
                grfir_remove_tree(child);
            }
            closedir(d);
        }
    }
    remove(path);
}

/* Copy the whole tree at udata_root into dest_dir/UDATA/ (created),
 * plus the ledger file as dest_dir/graffiti_ledger.txt when
 * ledger_src is given, and write dest_dir/MANIFEST.txt naming the
 * tag's folder and every copied file. Then verify: every source
 * file's copy is re-read and must match size and hash, and the
 * copied set must hold no extra files. Returns 1 only when the
 * whole backup verified. dest_dir must not already hold a backup
 * (an existing non-empty dest_dir fails the walk-compare). The
 * public entry is the wrapper below grfir_backup_tree_inner: a
 * failed backup removes the partial folder it made. */
static int grfir_backup_tree_inner(const char *udata_root,
                                   const char *ledger_src,
                                   const char *dest_dir,
                                   const char *folder)
{
    static GrfirSet src;
    int i;
    char dst_root[GRFIR_PATH_MAX], mpath[GRFIR_PATH_MAX];
    FILE *mf;

    src.count = 0;
    src.errors = 0;
    grfir_walk(&src, udata_root, "", 0);
    if (src.errors || src.count == 0) return 0;
    if (src.count > 1)
        qsort(src.files, (size_t)src.count, sizeof(GrfirFile),
              grfir_cmp_files);

    snprintf(dst_root, sizeof dst_root, "%s/UDATA", dest_dir);
    grfir_mkdir_p(dst_root);
    for (i = 0; i < src.count; i++) {
        char s[GRFIR_PATH_MAX], d[GRFIR_PATH_MAX];
        snprintf(s, sizeof s, "%s/%s", udata_root, src.files[i].rel);
        snprintf(d, sizeof d, "%s/%s", dst_root, src.files[i].rel);
        grfir_mkdir_parent(d);
        if (grfir_copy_file(s, d) != 0) return 0;
    }
    if (ledger_src) {
        char d[GRFIR_PATH_MAX];
        snprintf(d, sizeof d, "%s/graffiti_ledger.txt", dest_dir);
        if (grfir_copy_file(ledger_src, d) != 0) return 0;
    }
    snprintf(mpath, sizeof mpath, "%s/MANIFEST.txt", dest_dir);
    mf = fopen(mpath, "w");
    if (!mf) return 0;
    fprintf(mf, "remove-tag backup; tag folder %s\n", folder);
    for (i = 0; i < src.count; i++)
        fprintf(mf, "%s %llu %016llx\n", src.files[i].rel,
                src.files[i].size,
                (unsigned long long)src.files[i].hash);
    if (fflush(mf) != 0) { fclose(mf); return 0; }
    if (fsync(fileno(mf)) != 0 && errno != EINVAL && errno != ENOSYS) {
        fclose(mf);
        return 0;
    }
    if (fclose(mf) != 0) return 0;

    /* Verify the copies against the sources just collected. */
    for (i = 0; i < src.count; i++) {
        char d[GRFIR_PATH_MAX];
        uint64_t h;
        unsigned long long sz;
        snprintf(d, sizeof d, "%s/%s", dst_root, src.files[i].rel);
        if (grfir_hash_file(d, &h, &sz) != 0) return 0;
        if (h != src.files[i].hash || sz != src.files[i].size)
            return 0;
    }
    {
        static GrfirSet dst;
        dst.count = 0;
        dst.errors = 0;
        grfir_walk(&dst, dst_root, "", 0);
        if (dst.errors || dst.count != src.count) return 0;
    }
    return 1;
}

/* The backup, with its failure cleaned up (Review 3): when the
 * copy or the verify fails, the partial folder this call made is
 * removed again, so save-backups never holds a half-copy wearing
 * a finished backup's name. A dest_dir that already existed
 * before the call is not ours to remove and is left as found. */
static int grfir_backup_tree(const char *udata_root,
                             const char *ledger_src,
                             const char *dest_dir,
                             const char *folder)
{
    int preexisting = grfir_path_exists(dest_dir);
    if (grfir_backup_tree_inner(udata_root, ledger_src, dest_dir,
                                folder))
        return 1;
    if (!preexisting) grfir_remove_tree(dest_dir);
    return 0;
}

#else  /* _WIN32: refuse, so a removal refuses with us */

static int grfir_read_file(const char *path, uint8_t *buf, size_t cap,
                           size_t *len_out)
{
    (void)path; (void)buf; (void)cap; (void)len_out;
    return 0;
}

static int grfir_file_size(const char *path, long *out)
{
    (void)path; (void)out;
    return 0;
}

static int grfir_path_exists(const char *path)
{
    (void)path;
    return 1;                   /* assume the worst: still there */
}

static int grfir_backup_tree(const char *udata_root,
                             const char *ledger_src,
                             const char *dest_dir,
                             const char *folder)
{
    (void)udata_root; (void)ledger_src; (void)dest_dir; (void)folder;
    return 0;
}

#endif /* _WIN32 */

#endif /* GRFI_REMOVE_FS_H */
