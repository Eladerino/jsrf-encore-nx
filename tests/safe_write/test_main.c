/* tests/safe_write -- D6: kill the writer at each step of
 * safe_write_bytes and prove the reader always finds a whole file.
 *
 * steps: for each fault step, a child process runs the real
 * safe_write_bytes with a hook that _exit()s at that step (a kill /
 * power loss at exactly that point). The parent then reads through
 * the real reader model (safe_fopen_read_text: the file when it is
 * there, else its .bak) and requires the whole old contents or the
 * whole new contents -- never anything else.
 * bak:   path deleted, .bak present: the reader loads the .bak
 * (and the recovery is logged on stderr). A present file with no
 * final newline is read as itself (row 900 (a): not torn).
 * restore: path missing with a .bak: safe_restore_missing copies
 * the backup back into place and keeps the .bak.
 * kernel: the save-name rule: guest save paths map to a temp name
 * in the same folder; a write that is never closed leaves the old
 * save intact; the close rename puts the whole new save in place.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/wait.h>
#include <sys/stat.h>

#include "safe_write.h"

static const char *OLD = "alpha=1\nbeta=2\n";
static const char *NEW = "alpha=9\nbeta=2\ngamma=3\n";

static char s_dir[512];
static int s_fail_at;

static void die(const char *msg)
{
    fprintf(stderr, "FAIL: %s\n", msg);
    exit(1);
}

static void path_of(char *buf, size_t n, const char *leaf)
{
    if (snprintf(buf, n, "%s/%s", s_dir, leaf) >= (int)n) die("path long");
}

static void write_raw(const char *path, const char *bytes)
{
    FILE *f = fopen(path, "wb");
    if (!f) die("write_raw open");
    if (fwrite(bytes, 1, strlen(bytes), f) != strlen(bytes)) die("write_raw");
    if (fclose(f) != 0) die("write_raw close");
}

/* Read a whole file; NULL when it cannot be opened. */
static char *read_raw(const char *path)
{
    FILE *f = fopen(path, "rb");
    char *buf;
    long n;
    if (!f) return NULL;
    if (fseek(f, 0, SEEK_END) != 0) die("read seek");
    n = ftell(f);
    if (n < 0 || fseek(f, 0, SEEK_SET) != 0) die("read seek2");
    buf = (char *)malloc((size_t)n + 1);
    if (!buf) die("oom");
    if (n && fread(buf, 1, (size_t)n, f) != (size_t)n) die("read_raw");
    fclose(f);
    buf[n] = 0;
    return buf;
}

/* The reader model: the real reader for the text stores. Returns
 * the contents it settles on; dies unless they are a whole file
 * (non-empty, newline-terminated). */
static char *read_model(const char *path)
{
    FILE *f = safe_fopen_read_text(path);
    char *buf;
    long n;
    if (!f) die("reader found no file at all");
    if (fseek(f, 0, SEEK_END) != 0) die("model seek");
    n = ftell(f);
    if (n <= 0 || fseek(f, 0, SEEK_SET) != 0) die("model empty");
    buf = (char *)malloc((size_t)n + 1);
    if (!buf) die("oom");
    if (fread(buf, 1, (size_t)n, f) != (size_t)n) die("model read");
    fclose(f);
    buf[n] = 0;
    return buf;
}

static void hook_kill(int step, const char *path)
{
    (void)path;
    if (step == s_fail_at) _exit(42);   /* killed mid-write */
}

static void reset_store(const char *path)
{
    char tmp[600], bak[600];
    write_raw(path, OLD);
    safe_name_with(path, ".tmp", tmp, sizeof tmp);
    safe_name_with(path, ".bak", bak, sizeof bak);
    remove(tmp);
    remove(bak);
}

static int case_steps(void)
{
    char path[600];
    int step;
    path_of(path, sizeof path, "settings.txt");

    /* No crash: the new file lands whole, the old is kept as .bak. */
    reset_store(path);
    if (!safe_write_bytes(path, NEW, strlen(NEW))) die("clean write failed");
    {
        char *got = read_model(path);
        char bak[600];
        char *old;
        if (strcmp(got, NEW) != 0) die("clean write: reader did not get NEW");
        free(got);
        safe_name_with(path, ".bak", bak, sizeof bak);
        old = read_raw(bak);
        if (!old || strcmp(old, OLD) != 0) die("clean write: .bak is not OLD");
        free(old);
    }
    printf("steps: clean write lands NEW whole, .bak keeps OLD\n");

    for (step = SAFE_WRITE_STEP_TMP; step <= SAFE_WRITE_STEP_RENAMED; step++) {
        pid_t pid;
        int status = 0;
        char *got;
        reset_store(path);
        s_fail_at = step;
        pid = fork();
        if (pid < 0) die("fork");
        if (pid == 0) {
            safe_write_set_hook(hook_kill);
            (void)safe_write_bytes(path, NEW, strlen(NEW));
            _exit(0);
        }
        if (waitpid(pid, &status, 0) < 0) die("waitpid");
        if (!WIFEXITED(status)) die("writer did not exit");
        if (step < SAFE_WRITE_STEP_RENAMED && WEXITSTATUS(status) != 42)
            die("writer was not killed at the step");
        got = read_model(path);
        if (step < SAFE_WRITE_STEP_RENAMED) {
            if (strcmp(got, OLD) != 0) {
                fprintf(stderr, "step %d: reader got:\n%s\n", step, got);
                die("killed writer left something other than whole OLD");
            }
        } else {
            if (strcmp(got, NEW) != 0) die("after rename step: not whole NEW");
        }
        free(got);
        printf("steps: killed at step %d, reader finds whole %s\n",
               step, step < SAFE_WRITE_STEP_RENAMED ? "OLD" : "NEW");
    }
    return 0;
}

static int case_bak(void)
{
    char path[600], bak[600];
    path_of(path, sizeof path, "ledger.txt");
    safe_name_with(path, ".bak", bak, sizeof bak);

    /* Path deleted, .bak present: the reader loads the .bak. */
    write_raw(bak, OLD);
    remove(path);
    {
        char *got = read_model(path);
        if (strcmp(got, OLD) != 0) die("deleted path: .bak not loaded");
        free(got);
    }
    printf("bak: path deleted, reader loads .bak and logs it\n");

    /* Path present with no final newline (a hand edit in Notepad),
     * .bak present: row 900 (a) -- that is not torn, and the reader
     * takes the file as it stands, never the .bak. */
    write_raw(path, "alpha=9\nbeta=2");
    {
        char *got = read_model(path);
        if (strcmp(got, "alpha=9\nbeta=2") != 0)
            die("no-final-newline path: reader did not take the file as it stands");
        free(got);
    }
    printf("bak: path without a final newline is read as itself, not torn\n");
    return 0;
}

static int case_restore(void)
{
    char path[600], bak[600];
    path_of(path, sizeof path, "options.txt");
    safe_name_with(path, ".bak", bak, sizeof bak);

    /* Missing path, surviving .bak: the restore copies the backup
     * back into place and keeps the .bak itself. */
    write_raw(bak, OLD);
    remove(path);
    if (!safe_restore_missing(path)) die("restore: missing path not restored");
    {
        char *got = read_raw(path);
        char *kept = read_raw(bak);
        if (!got || strcmp(got, OLD) != 0) die("restore: path is not the .bak bytes");
        if (!kept || strcmp(kept, OLD) != 0) die("restore: .bak was consumed");
        free(got);
        free(kept);
    }
    printf("restore: missing path copied back from its .bak, .bak kept\n");

    /* A present path is left alone, and a missing path with no
     * .bak restores nothing. */
    if (safe_restore_missing(path)) die("restore: present path was touched");
    remove(path);
    remove(bak);
    if (safe_restore_missing(path)) die("restore: nothing there, still claimed a restore");
    printf("restore: present path untouched, no .bak no restore\n");
    return 0;
}

static int case_kernel(void)
{
    char real[600], tmp[600];
    path_of(real, sizeof real, "save.dat");

    if (!safe_is_save_guest_path("T:\\save.dat")) die("T: not a save path");
    if (!safe_is_save_guest_path("U:\\GRAFFITI\\save.dat")) die("U: not a save");
    if (!safe_is_save_guest_path("\\??\\T:\\save.dat")) die("\\??\\T: not a save");
    if (!safe_is_save_guest_path("t:\\save.dat")) die("lowercase t: not a save");
    if (safe_is_save_guest_path("D:\\media\\file.bin")) die("D: called a save");
    if (safe_is_save_guest_path("Z:\\cache.bin")) die("Z: called a save");
    if (safe_is_save_guest_path(NULL)) die("NULL called a save");
    printf("kernel: save guest paths recognised, disc/cache paths not\n");

    if (!safe_tmp_name(real, tmp, sizeof tmp)) die("tmp name failed");
    {
        char expect[600];
        snprintf(expect, sizeof expect, "%s.swtmp", real);
        if (strcmp(tmp, expect) != 0) die("tmp name is not beside the save");
    }

    /* A write that is never closed leaves the old save intact. */
    write_raw(real, OLD);
    write_raw(tmp, NEW);
    {
        char *got = read_raw(real);
        if (!got || strcmp(got, OLD) != 0) die("unclosed write touched the save");
        free(got);
    }
    printf("kernel: never-closed write leaves the old save intact\n");

    /* The close rename puts the whole new save in place. */
    if (!safe_rename_tmp(tmp, real)) die("close rename failed");
    {
        char *got = read_raw(real);
        if (!got || strcmp(got, NEW) != 0) die("closed write did not land NEW");
        free(got);
        if (read_raw(tmp) != NULL) die("temp left behind after close");
    }
    printf("kernel: close renames the temp over the save, whole NEW\n");
    return 0;
}

static int case_append(void)
{
    char path[600];
    char *buf = NULL;
    size_t len = 0, cap = 0;
    path_of(path, sizeof path, "append.txt");

    /* The glued-keys regression (Review 3, row 1114): a store
     * whose last line has no newline (a hand edit) gains the
     * appended key on its own line, not glued onto the last one. */
    {
        const char *seed = "widescreen=1";   /* no final newline */
        buf = (char *)malloc(strlen(seed) + 1);
        if (!buf) die("oom");
        memcpy(buf, seed, strlen(seed) + 1);
        len = strlen(seed);
        cap = strlen(seed) + 1;
    }
    if (!safe_buf_append_line(&buf, &len, &cap, "fps=60\n", 7)) die("append line");
    if (strcmp(buf, "widescreen=1\nfps=60\n") != 0) die("append glued the keys");
    printf("append: key appended after a newline-less last line lands on its own line\n");
    /* A store that already ends in a newline gains no blank line. */
    if (!safe_buf_append_line(&buf, &len, &cap, "vsync=1\n", 8)) die("append line 2");
    if (strcmp(buf, "widescreen=1\nfps=60\nvsync=1\n") != 0) die("append added a blank line");
    printf("append: newline-terminated store gains no blank line\n");
    free(buf);
    buf = NULL;
    len = cap = 0;
    /* An empty store takes the line as it is. */
    if (!safe_buf_append_line(&buf, &len, &cap, "fps=60\n", 7)) die("append empty");
    if (strcmp(buf, "fps=60\n") != 0) die("append to empty store wrong");
    free(buf);
    printf("append: empty store takes the appended line as it is\n");

    /* The unreadable guard: a missing store is not unreadable; a
     * present one that cannot be opened is. (When the suite runs
     * privileged the chmod cannot block the open and the guard
     * answers 0, which the probe below mirrors.) */
    remove(path);
    if (safe_store_unreadable(path)) die("missing store called unreadable");
    write_raw(path, "alpha=1\n");
    if (safe_store_unreadable(path)) die("readable store called unreadable");
    chmod(path, 0);
    {
        FILE *probe = fopen(path, "rb");
        int blocked = (probe == NULL);
        if (probe) fclose(probe);
        if (safe_store_unreadable(path) != blocked)
            die("unreadable verdict does not match the open probe");
    }
    chmod(path, 0600);
    printf("append: present-but-unreadable store reported, missing store not\n");
    return 0;
}

/* A store this process may not read, as adb leaves one: kept aside whole, and
 * the next write goes through. Root reads anything, so it is somebody else
 * who does this part, in a folder of their own. */
static int case_aside(void)
{
    char d[] = "/tmp/safe_aside-XXXXXX", path[64], bak[80], to[120], line[80];
    int st, two;
    pid_t pid;
    if (!mkdtemp(d)) die("aside: no folder");
    chmod(d, 0777);
    fflush(stdout);
    if (!(pid = fork())) {
        if (!getuid() && (setgid(65534) || setuid(65534))) _exit(9);
        for (two = 0; two < 2; two++) {         /* the .bak alone, then the file itself beside an older one kept */
            FILE *f;
            snprintf(path, sizeof path, "%s/settings", d);
            snprintf(bak, sizeof bak, "%s%s", path, two ? "" : ".bak");
            snprintf(to, sizeof to, "%s.unreadable", bak);
            if (two) { remove(path); snprintf(line, sizeof line, "%s.bak", path); remove(line); write_raw(to, "older\n"); snprintf(to, sizeof to, "%s.unreadable2", bak); }
            write_raw(bak, "stick_hide=1\n");
            chmod(bak, 0);
            if (!safe_store_unreadable(path)) _exit(2);
            if (!safe_store_aside(path) || safe_store_unreadable(path)) _exit(3);
            if (!safe_write_bytes(path, "fps=60\n", 7)) _exit(4);
            if (!(f = safe_fopen_read_text(path)) || !fgets(line, sizeof line, f) || strcmp(line, "fps=60\n")) _exit(5);
            fclose(f);
            chmod(to, 0600);
            if (!(f = fopen(to, "rb")) || !fgets(line, sizeof line, f) || strcmp(line, "stick_hide=1\n")) _exit(6);
            fclose(f);
        }
        if (!safe_store_aside(path)) _exit(7);  /* nothing in the way: nothing moved */
        if ((two = access(path, F_OK)) != 0) _exit(8);
        _exit(0);
    }
    waitpid(pid, &st, 0);
    { char c[160]; snprintf(c, sizeof c, "rm -rf %s", d); if (system(c)) {} }
    if (!WIFEXITED(st) || WEXITSTATUS(st)) { fprintf(stderr, "aside: %d\n", WEXITSTATUS(st)); die("aside"); }
    printf("aside: an unreadable store is kept aside whole, and the change saved\n");
    return 0;
}

int main(int argc, char **argv)
{
    const char *root = getenv("SAFE_WRITE_TEST_ROOT");
    if (!root || !*root) { fprintf(stderr, "no SAFE_WRITE_TEST_ROOT\n"); return 1; }
    if (snprintf(s_dir, sizeof s_dir, "%s", root) >= (int)sizeof s_dir) return 1;
    if (argc < 2) { fprintf(stderr, "usage: test <case>\n"); return 1; }
    if (!strcmp(argv[1], "steps")) return case_steps();
    if (!strcmp(argv[1], "bak")) return case_bak();
    if (!strcmp(argv[1], "restore")) return case_restore();
    if (!strcmp(argv[1], "aside")) return case_aside();
    if (!strcmp(argv[1], "kernel")) return case_kernel();
    if (!strcmp(argv[1], "append")) return case_append();
    fprintf(stderr, "unknown case %s\n", argv[1]);
    return 1;
}
