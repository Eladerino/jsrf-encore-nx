/* safe_write.h -- D6: safe saves and settings writes.
 *
 * One helper for every small file the port writes whole (Handoffs
 * row 853, D6): safe_write_bytes(path, bytes) writes path.tmp,
 * flushes it (fflush + fsync; on the Switch also fsdevCommitDevice
 * on the SD mount after the close), keeps the previous file as
 * path.bak, then renames the temp over path. A crash or power loss
 * at any step therefore leaves either the whole old file (at path,
 * or at path.bak when the rotation had already moved it) or the
 * whole new one -- never a torn file at path.
 *
 * Readers use safe_fopen_read: when path is missing and path.bak
 * exists, the backup is opened instead and the recovery is logged.
 * A file that is present is read as it stands, however it ends: a
 * hand-edited text store with no final newline is NOT torn (the
 * D6 rework, row 900 (a)) -- Notepad writes none, and judging it
 * torn once rebuilt a player's options.txt from nothing. With
 * safe_write_bytes the file at path is only ever replaced whole,
 * so a present file needs no second guess.
 *
 * safe_restore_missing(path) is the boot-time companion (row 900
 * (b)): when path is gone but path.bak survives, the backup is
 * copied back into place, so every later reader -- the launchers'
 * own options read included -- sees the store again.
 *
 * Fault injection for the host suite (tests/safe_write): a hook,
 * installed with safe_write_set_hook, is called after each step of
 * a write (SAFE_WRITE_STEP_*). The suite's hook kills the writer
 * process at that point and proves the reader still finds a whole
 * file. Production code never installs a hook.
 *
 * The kernel save rule's pure pieces also live here: a guest path
 * is a save-game path (safe_is_save_guest_path) when it names the
 * title/user data drives, and a save being written lives under a
 * temp name in the same folder (safe_tmp_name) until the guest
 * closes it, when safe_rename_tmp puts it over the real name.
 */
#ifndef JSRF_SAFE_WRITE_H
#define JSRF_SAFE_WRITE_H

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>

#if !defined(_WIN32)
#include <unistd.h>
#endif

#if defined(__SWITCH__)
/* libnx: Result fsdevCommitDevice(const char *name), Result is u32. */
extern unsigned int fsdevCommitDevice(const char *name);
#endif

/* Flush one open file all the way to the device. */
static inline int safe_flush_file(FILE *f)
{
    if (!f) return 0;
    if (fflush(f) != 0) return 0;
#if !defined(_WIN32)
    if (fsync(fileno(f)) != 0) return 0;
#endif
    return 1;
}

/* Commit the SD mount (Switch only; a no-op elsewhere). Called
 * after a rename, when the file is already closed. */
static inline void safe_commit_device(void)
{
#if defined(__SWITCH__)
    fsdevCommitDevice("sdmc:");
#endif
}

/* The steps of safe_write_bytes, in order, for the fault hook. */
enum {
    SAFE_WRITE_STEP_TMP = 1,    /* path.tmp written, not yet flushed */
    SAFE_WRITE_STEP_FLUSHED,    /* tmp flushed, synced and closed */
    SAFE_WRITE_STEP_BAK,        /* previous file rotated to path.bak */
    SAFE_WRITE_STEP_RENAMED     /* tmp renamed over path */
};

typedef void (*SafeWriteHook)(int step, const char *path);
static SafeWriteHook s_safe_write_hook;
static inline void safe_write_set_hook(SafeWriteHook hook)
{
    s_safe_write_hook = hook;
}
static inline void safe_write_step(int step, const char *path)
{
    if (s_safe_write_hook) s_safe_write_hook(step, path);
}

/* path + suffix into buf. Returns 1 on success. */
static inline int safe_name_with(const char *path, const char *suffix,
                                 char *buf, size_t n)
{
    size_t a, b;
    if (!path || !buf) return 0;
    a = strlen(path);
    b = strlen(suffix);
    if (a + b + 1 > n) return 0;
    memcpy(buf, path, a);
    memcpy(buf + a, suffix, b + 1);
    return 1;
}

/* Write len bytes to path, whole or not at all (see the header
 * comment). Returns 1 on success, 0 on failure; on failure the old
 * file is left at path when that is still possible. */
static inline int safe_write_bytes(const char *path, const void *data,
                                   size_t len)
{
    char *tmp = NULL, *bak = NULL;
    size_t plen;
    FILE *f;
    int ok = 0, rotated = 0;

    if (!path) return 0;
    plen = strlen(path);
    tmp = (char *)malloc(plen + 5);
    bak = (char *)malloc(plen + 5);
    if (!tmp || !bak) goto out;
    if (!safe_name_with(path, ".tmp", tmp, plen + 5) ||
        !safe_name_with(path, ".bak", bak, plen + 5))
        goto out;

    f = fopen(tmp, "wb");
    if (!f) goto out;
    if (len && fwrite(data, 1, len, f) != len) { fclose(f); goto out; }
    safe_write_step(SAFE_WRITE_STEP_TMP, path);
    if (!safe_flush_file(f)) { fclose(f); goto out; }
    if (fclose(f) != 0) goto out;
    safe_write_step(SAFE_WRITE_STEP_FLUSHED, path);

    /* Keep the previous file as path.bak before the rename, so the
     * window where neither name holds the old file never opens:
     * the rename below only ever replaces a path whose previous
     * contents are already safe under .bak. */
    remove(bak);
    if (rename(path, bak) == 0)
        rotated = 1;
    /* A failed rotation because path does not exist yet (first
     * write) is fine; any other failure leaves path untouched and
     * the write is abandoned with the old file still in place. */
    {
        FILE *probe = fopen(path, "rb");
        if (probe) { fclose(probe); if (!rotated) goto out; }
    }
    safe_write_step(SAFE_WRITE_STEP_BAK, path);

    if (rename(tmp, path) != 0) {
        /* Put the old file back if the rotation moved it. */
        if (rotated) rename(bak, path);
        goto out;
    }
    safe_commit_device();
    safe_write_step(SAFE_WRITE_STEP_RENAMED, path);
    ok = 1;
out:
    if (!ok && tmp) remove(tmp);
    free(tmp);
    free(bak);
    return ok;
}

/* Open path.bak for reading, logging the recovery. NULL if none. */
static inline FILE *safe_fopen_bak(const char *path, const char *mode)
{
    char bak[1200];
    FILE *f;
    if (!safe_name_with(path, ".bak", bak, sizeof bak)) return NULL;
    f = fopen(bak, mode);
    if (f)
        fprintf(stderr, "[SAFE] %s missing or unusable; using backup %s\n",
                path, bak);
    return f;
}

/* Open path for reading; if it cannot be opened and a .bak exists,
 * open the .bak instead (and log it). */
static inline FILE *safe_fopen_read(const char *path)
{
    FILE *f = path ? fopen(path, "rb") : NULL;
    if (f) return f;
    return path ? safe_fopen_bak(path, "rb") : NULL;
}

/* The reader for the text stores: the real file when it is there
 * (read as it stands -- a missing final newline is not damage,
 * row 900 (a)), else its .bak (logged), else NULL. */
static inline FILE *safe_fopen_read_text(const char *path)
{
    FILE *f;
    if (!path) return NULL;
    f = fopen(path, "rb");
    if (f) return f;
    return safe_fopen_bak(path, "rb");
}

/* Append one line (line[0..ll), including its trailing '\n') to a
 * store's contents held in memory, growing *buf as needed. When the
 * existing contents do not end in a newline -- a hand-edited store:
 * Notepad writes no final newline -- the missing newline is added
 * first: without it the new line glues onto the last one and both
 * keys are lost ('widescreen=1fps=60', Review 3, row 1114; all
 * three settings writers and the ledger add had it). Returns 1 on
 * success; on allocation failure the buffer is left as it was. */
static inline int safe_buf_append_line(char **buf, size_t *len,
                                       size_t *cap, const char *line,
                                       size_t ll)
{
    size_t need, ncap;
    int nl;
    if (!buf || !len || !cap || !line) return 0;
    nl = (*len > 0 && *buf && (*buf)[*len - 1] != '\n') ? 1 : 0;
    need = *len + (size_t)nl + ll + 1;
    if (need > *cap) {
        char *nb;
        ncap = need * 2 + 256;
        nb = (char *)realloc(*buf, ncap);
        if (!nb) return 0;
        *buf = nb;
        *cap = ncap;
    }
    if (nl) (*buf)[(*len)++] = '\n';
    memcpy(*buf + *len, line, ll);
    *len += ll;
    (*buf)[*len] = 0;
    return 1;
}

/* An open failure is an absence when nothing is there (ENOENT) or
 * the path cannot name a file at all (ENOTDIR); anything else means
 * something is there and would not open. */
static inline int safe_open_miss_is_absence(int e)
{
    if (e == ENOENT) return 1;
#ifdef ENOTDIR
    if (e == ENOTDIR) return 1;
#endif
    return 0;
}

/* Is a store there but unreadable? 1 when path (or its .bak) exists
 * yet cannot be opened for reading -- the open failed for a reason
 * other than the file simply not being there. A writer that could
 * not read a store must not rebuild it from nothing over contents
 * it never saw (Review 3, row 1114): the text-store writers check
 * this after a failed read and leave the file exactly as it
 * stands. 0 when the store is simply absent (a fresh store is
 * written from nothing legitimately) or opens fine. */
static inline int safe_store_unreadable(const char *path)
{
    char bak[1200];
    FILE *f;
    int e;
    if (!path) return 0;
    errno = 0;
    f = fopen(path, "rb");
    if (f) { fclose(f); return 0; }
    e = errno;
    if (!safe_open_miss_is_absence(e)) return 1;
    if (!safe_name_with(path, ".bak", bak, sizeof bak)) return 0;
    errno = 0;
    f = fopen(bak, "rb");
    if (f) { fclose(f); return 0; }
    e = errno;
    return !safe_open_miss_is_absence(e);
}

/* A store the system won't let this process read, for who it belongs to and
 * not for a fault of the moment, would refuse every change made in the menu
 * from then on, without a word: on Brandon's phone a settings.bak put there
 * over adb did that for four days (Dec 31, 2026, row 2135). So it is moved
 * aside, whole, as <name>.unreadable, and the log says so; what it held read
 * as the defaults already, and it can be put back. 1 when path can be written
 * afresh now, 0 to leave it as it stands. */
static inline int safe_store_aside(const char *path)
{
    static const char *const end[2] = { "", ".bak" };
    char from[1200], to[1220];
    int i, k;
    for (i = 0; i < 2; i++) {
        FILE *f;
        if (!safe_name_with(path, end[i], from, sizeof from)) return 0;
        errno = 0;
        f = fopen(from, "rb");
        if (f) { fclose(f); continue; }
        if (safe_open_miss_is_absence(errno)) continue;
        if (errno != EACCES && errno != EPERM) return 0;
        for (k = 0; k < 9; k++) {               /* an older one is kept as well */
            snprintf(to, sizeof to, k ? "%s.unreadable%d" : "%s.unreadable", from, k + 1);
            f = fopen(to, "rb");
            if (f) { fclose(f); continue; }
            if (safe_open_miss_is_absence(errno)) break;
        }
        if (k == 9 || rename(from, to) != 0) {
            fprintf(stderr, "[SAFE] %s can't be read or moved (errno %d)\n", from, errno);
            return 0;
        }
        safe_commit_device();
        fprintf(stderr, "[SAFE] %s can't be read by the game: kept as %s, and a new one is written\n", from, to);
    }
    return !safe_store_unreadable(path);
}

/* Boot-time restore (row 900 (b)): path is missing but path.bak
 * survives -- copy the backup back into place (the .bak itself is
 * kept) and log it. Returns 1 when a file was restored. */
static inline int safe_restore_missing(const char *path)
{
    char bak[1200];
    FILE *in, *out;
    char buf[4096];
    size_t nr;
    int ok = 0;
    if (!path) return 0;
    { FILE *probe = fopen(path, "rb"); if (probe) { fclose(probe); return 0; } }
    if (!safe_name_with(path, ".bak", bak, sizeof bak)) return 0;
    errno = 0;
    in = fopen(bak, "rb");
    if (!in) {
        if (!safe_open_miss_is_absence(errno))
            fprintf(stderr, "[SAFE] %s is missing, and %s can't be read (errno %d)\n", path, bak, errno);
        return 0;
    }
    out = fopen(path, "wb");
    if (!out) { fclose(in); return 0; }
    while ((nr = fread(buf, 1, sizeof buf, in)) > 0)
        if (fwrite(buf, 1, nr, out) != nr) break;
    if (nr == 0 && !ferror(in) && safe_flush_file(out)) ok = 1;
    fclose(in);
    if (fclose(out) != 0) ok = 0;
    if (ok) {
        safe_commit_device();
        fprintf(stderr, "[SAFE] %s was missing; restored from %s\n", path, bak);
    } else {
        remove(path);
    }
    return ok;
}

/* ---- the kernel save rule ------------------------------------------
 * A guest path is a save-game path when it is on the title-data or
 * user-data drive (T: / U:, in any of the spellings the path layer
 * accepts), or names the TDATA/UDATA folders of the disk layout.
 * Cache (Z:) and game-disc paths are not saves. */
static inline int safe_is_save_guest_path(const char *p)
{
    static const char *const prefixes[] = {
        "T:\\", "U:\\", "T:/", "U:/",
        "\\??\\T:\\", "\\??\\U:\\", "\\??\\T:/", "\\??\\U:/",
        "\\Device\\Harddisk0\\Partition1\\TDATA\\",
        "\\Device\\Harddisk0\\Partition1\\UDATA\\",
    };
    size_t i;
    if (!p) return 0;
    for (i = 0; i < sizeof prefixes / sizeof prefixes[0]; i++) {
        const char *a = p, *b = prefixes[i];
        while (*b) {
            char ca = *a, cb = *b;
            if (ca >= 'A' && ca <= 'Z') ca = (char)(ca - 'A' + 'a');
            if (cb >= 'A' && cb <= 'Z') cb = (char)(cb - 'A' + 'a');
            if (ca != cb) break;
            a++;
            b++;
        }
        if (!*b) return 1;
    }
    return 0;
}

/* The temp name a save is written under, in the same folder:
 * "<real>.swtmp". */
static inline int safe_tmp_name(const char *real, char *buf, size_t n)
{
    return safe_name_with(real, ".swtmp", buf, n);
}

/* The guest closed the save: put the temp over the real name and
 * commit. Returns 1 on success. */
static inline int safe_rename_tmp(const char *tmp, const char *real)
{
    if (!tmp || !real) return 0;
    if (rename(tmp, real) != 0) return 0;
    safe_commit_device();
    return 1;
}

#endif /* JSRF_SAFE_WRITE_H */
