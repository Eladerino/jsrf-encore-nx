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
 * Readers use safe_fopen_read: when path is missing, or (for the
 * text stores) torn -- non-empty with no trailing newline, which a
 * completed write of these stores never produces -- and path.bak
 * exists, the backup is opened instead and the recovery is logged.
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

/* 1 when path exists, is non-empty and does not end in a newline:
 * a completed write of the text stores (settings, options.txt,
 * the graffiti ledger) always ends in one, so this is their torn
 * test. */
static inline int safe_text_file_torn(const char *path)
{
    FILE *f;
    long n;
    int c = 0;
    if (!path) return 0;
    f = fopen(path, "rb");
    if (!f) return 0;
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return 0; }
    n = ftell(f);
    if (n <= 0 || fseek(f, n - 1, SEEK_SET) != 0) { fclose(f); return 0; }
    c = fgetc(f);
    fclose(f);
    return c != '\n';
}

/* The reader for the text stores: the real file when it is there
 * and whole, else its .bak (logged), else NULL. */
static inline FILE *safe_fopen_read_text(const char *path)
{
    if (!path) return NULL;
    if (!safe_text_file_torn(path)) {
        FILE *f = fopen(path, "rb");
        if (f) return f;
    }
    return safe_fopen_bak(path, "rb");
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
