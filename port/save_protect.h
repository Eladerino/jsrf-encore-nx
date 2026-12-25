/* save_protect.h -- item 17: protect the save after a map jump.
 *
 * The pure decisions behind CHEATS > MAP JUMPS' PROTECT SAVE AFTER A
 * JUMP row (settings key protect_save, default ON). Once a jump or
 * redirect has actually happened this session, the story save --
 * JSRFDATA.SAV, the one file that holds all three slots -- is
 * protected in the host file layer (src/kernel/kernel_file.c, POSIX
 * backend):
 *
 *   - a delete of it is kept back (reported as success, not done);
 *   - a write / create open of it is diverted to the side file
 *     "<real>.jumped" beside it, seeded with a copy of the real save
 *     on the session's first diverted write and never truncated, so
 *     a read-write open sees the save it expects;
 *   - a read-only open reads the side file once one was written
 *     this session, so the game sees what it was told it saved;
 *   - everything else passes untouched.
 *
 * The save is matched on the translated HOST path (Review 3): the
 * last component is JSRFDATA.SAV (any case) and some earlier
 * component is the user-data folder -- UserData in the Switch and
 * Android layout, UDATA in the desktop layout. Matching the guest
 * U: name missed every relative open made through a directory
 * handle, which never spells the name. Graffiti saves (save.dat in
 * their own save games), versus tag saves, SaveMeta.xbx, title data
 * and every other file pass. Nothing is protected before a jump, or
 * while the row is off.
 *
 * Protection ends at the next normal title load, not at the end of
 * the session (Review 3): xbox_save_protect_disarm is called from
 * the title step, and the close of a diverted write raises an
 * on-screen notice (xbox_save_protect_notice) as well as the log
 * line, so the protection is never silent.
 *
 * The runtime half (the session arm flag and the row's value) lives
 * in kernel_file.c; this header only classifies and copies, so the
 * host suite (tests/save_protect) can drive the whole table without
 * the game.
 */
#ifndef JSRF_SAVE_PROTECT_H
#define JSRF_SAVE_PROTECT_H

#include <stddef.h>
#include <stdio.h>
#include <string.h>

/* What the file layer should do with one file call. */
enum SpAction {
    SP_PASS = 0,        /* leave the call exactly as it was */
    SP_KEEP_DELETE,     /* report the delete done; do not unlink */
    SP_DIVERT_WRITE,    /* open the side file instead of the save */
    SP_READ_SIDE        /* open the side file for reading */
};

/* The kind of call being classified. */
enum SpOp {
    SP_OP_OPEN_READ = 0,
    SP_OP_OPEN_WRITE,
    SP_OP_DELETE
};

/* Case-insensitive full-string equality. */
static inline int sp_ci_equal(const char *a, const char *b)
{
    if (!a || !b) return 0;
    while (*a && *b) {
        char ca = *a, cb = *b;
        if (ca >= 'A' && ca <= 'Z') ca = (char)(ca - 'A' + 'a');
        if (cb >= 'A' && cb <= 'Z') cb = (char)(cb - 'A' + 'a');
        if (ca != cb) return 0;
        a++;
        b++;
    }
    return *a == *b;
}

/* Case-insensitive equality of one path component (comp[0..len),
 * not NUL-terminated) with a word. */
static inline int sp_ci_component(const char *comp, size_t len, const char *word)
{
    size_t i;
    if (!comp || !word) return 0;
    if (strlen(word) != len) return 0;
    for (i = 0; i < len; i++) {
        char a = comp[i], b = word[i];
        if (a >= 'A' && a <= 'Z') a = (char)(a - 'A' + 'a');
        if (b >= 'A' && b <= 'Z') b = (char)(b - 'A' + 'a');
        if (a != b) return 0;
    }
    return 1;
}

/* 1 when host_path's last component is leaf_want (any case) and
 * some earlier component is the user-data folder (UserData or
 * UDATA, any case). Both slash directions count as separators, so
 * the one test serves every layout the path layer produces. */
static inline int sp_host_match(const char *host_path, const char *leaf_want)
{
    const char *p;
    int dir_ok = 0;
    if (!host_path || !leaf_want) return 0;
    p = host_path;
    for (;;) {
        const char *sep = p;
        size_t len;
        while (*sep && *sep != '/' && *sep != '\\') sep++;
        len = (size_t)(sep - p);
        if (!*sep)   /* p is the last component */
            return dir_ok && sp_ci_component(p, len, leaf_want);
        if (sp_ci_component(p, len, "UserData")
            || sp_ci_component(p, len, "UDATA"))
            dir_ok = 1;
        p = sep + 1;
        if (!*p) return 0;   /* a trailing separator: no leaf */
    }
}

/* 1 when host_path names the story save on the host: a user-data
 * path whose last component is JSRFDATA.SAV. */
static inline int sp_is_story_save_host_path(const char *host_path)
{
    return sp_host_match(host_path, "JSRFDATA.SAV");
}

/* 1 when host_path names the story save's side file. */
static inline int sp_is_story_save_side_host_path(const char *host_path)
{
    return sp_host_match(host_path, "JSRFDATA.SAV.jumped");
}

/* The one classification: what a call on host_path gets while
 * protection is armed (armed != 0 means the row is on AND a jump
 * happened this session) and, for reads, whether a side file was
 * already written this session. */
static inline enum SpAction sp_classify_host(const char *host_path, int armed,
                                             int wrote_side, int op)
{
    if (!armed || !sp_is_story_save_host_path(host_path))
        return SP_PASS;
    switch (op) {
    case SP_OP_DELETE:     return SP_KEEP_DELETE;
    case SP_OP_OPEN_WRITE: return SP_DIVERT_WRITE;
    case SP_OP_OPEN_READ:  return wrote_side ? SP_READ_SIDE : SP_PASS;
    default:               return SP_PASS;
    }
}

/* The side file's host name: "<real>.jumped". 1 on success. */
static inline int sp_side_name(const char *real_host, char *buf, size_t n)
{
    size_t a, b;
    static const char suffix[] = ".jumped";
    if (!real_host || !buf) return 0;
    a = strlen(real_host);
    b = sizeof suffix - 1;
    if (a + b + 1 > n) return 0;
    memcpy(buf, real_host, a);
    memcpy(buf + a, suffix, b + 1);
    return 1;
}

/* Copy a file's bytes whole (the divert's seed: the real save into
 * the side file). 1 on success; a missing source is a failure and
 * leaves no destination behind worth trusting. */
static inline int sp_copy_file(const char *from, const char *to)
{
    FILE *in, *out;
    char buf[8192];
    size_t nr;
    int ok = 1;
    if (!from || !to) return 0;
    in = fopen(from, "rb");
    if (!in) return 0;
    out = fopen(to, "wb");
    if (!out) { fclose(in); return 0; }
    while ((nr = fread(buf, 1, sizeof buf, in)) > 0)
        if (fwrite(buf, 1, nr, out) != nr) { ok = 0; break; }
    if (ferror(in)) ok = 0;
    if (fclose(out) != 0) ok = 0;
    fclose(in);
    return ok;
}

/* ---- the runtime half (src/kernel/kernel_file.c, POSIX) ----------
 * xbox_save_protect_arm is called where a jump actually happens --
 * never where one is only requested, and never for a teleport (it
 * moves the player inside the current area). Arming lasts until the
 * next normal title load, where xbox_save_protect_disarm ends it.
 * Arming does nothing while the row is off.
 * xbox_save_protect_set_enabled is how the menu pushes the row's
 * value in: at boot / menu open and on every change, the way D1
 * pushes PAUSE GAME IN MENU. Until the first push the kernel's own
 * default is ON, the row's default.
 * xbox_save_protect_notice fills the protected-save notice text
 * while it should be on screen (a few seconds after a diverted
 * write's handle closes) and returns 1, else 0. */
extern void xbox_save_protect_arm(const char *why);
extern void xbox_save_protect_disarm(void);
extern void xbox_save_protect_set_enabled(int on);
extern int  xbox_save_protect_enabled(void);
extern int  xbox_save_protect_armed(void);
extern int  xbox_save_protect_notice(char *out, size_t n);

#endif /* JSRF_SAVE_PROTECT_H */
