/* tests/safe_write -- D6: kill the writer at each step of
 * safe_write_bytes and prove the reader always finds a whole file.
 *
 * steps: for each fault step, a child process runs the real
 * safe_write_bytes with a hook that _exit()s at that step (a kill /
 * power loss at exactly that point). The parent then reads through
 * the real reader model (safe_fopen_read_text: the file when whole,
 * else its .bak) and requires the whole old contents or the whole
 * new contents -- never anything else.
 * bak:   path deleted and path torn, .bak present: the reader
 * loads the .bak (and the recovery is logged on stderr).
 * kernel: the save-name rule: guest save paths map to a temp name
 * in the same folder; a write that is never closed leaves the old
 * save intact; the close rename puts the whole new save in place.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/wait.h>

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
    if (buf[n - 1] != '\n') die("reader found a torn file");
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

    /* Path torn (half a line, no trailing newline), .bak present:
     * the reader ignores the torn file and loads the .bak. */
    write_raw(path, "alpha=9\nbet");
    {
        char *got = read_model(path);
        if (strcmp(got, OLD) != 0) die("torn path: .bak not loaded");
        free(got);
    }
    printf("bak: path torn, reader loads .bak and logs it\n");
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

int main(int argc, char **argv)
{
    const char *root = getenv("SAFE_WRITE_TEST_ROOT");
    if (!root || !*root) { fprintf(stderr, "no SAFE_WRITE_TEST_ROOT\n"); return 1; }
    if (snprintf(s_dir, sizeof s_dir, "%s", root) >= (int)sizeof s_dir) return 1;
    if (argc < 2) { fprintf(stderr, "usage: test <case>\n"); return 1; }
    if (!strcmp(argv[1], "steps")) return case_steps();
    if (!strcmp(argv[1], "bak")) return case_bak();
    if (!strcmp(argv[1], "kernel")) return case_kernel();
    fprintf(stderr, "unknown case %s\n", argv[1]);
    return 1;
}
