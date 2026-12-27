/* tests/encore_env -- the overlay under race (Master list item 15).
 *
 * One writer thread flips 10 overlay keys 100,000 times among short
 * and long values while four reader threads read them (plus an
 * environ-only key) through encore_env_get(). Every read must be a
 * whole value that was written for that key -- never a torn string,
 * never another key's value, never freed memory (ThreadSanitizer is
 * the second witness: run.py builds with -fsanitize=thread when it
 * can). After encore_env_freeze(), the real environment must be
 * untouched (same environ pointer, same count, same strings), an
 * overlay unset must read back NULL, an unknown key set after the
 * freeze must not reach the environment, and encore_env_export_all()
 * must make the overlay values visible through plain getenv().
 * The suite also links the real per-frame widescreen reader
 * (src/nv2a_dk/nv2a_dk_compat.c) and proves it reads the overlay
 * and never getenv (Review 3). */
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <stdint.h>

#include "platform/encore_env.h"

extern char **environ;

/* The real per-frame widescreen reader, linked into this suite by
 * run.py, and the one symbol it needs from the renderer. */
int xbox_video_widescreen(void);
uint32_t nv2a_dk_frame_count(void) { return 0; }

/* A counting getenv: the widescreen proof must show the reader
 * never consults the real environment. Semantically this is getenv
 * itself (a linear scan of environ); it only also counts calls for
 * RECOMP_WIDESCREEN. Defining it here interposes it for this
 * program, the overlay's own fallback reads included. */
static _Atomic long s_getenv_wide_calls;

char *getenv(const char *name)
{
    size_t n = strlen(name);
    char **e;
    if (!strcmp(name, "RECOMP_WIDESCREEN"))
        atomic_fetch_add_explicit(&s_getenv_wide_calls, 1, memory_order_relaxed);
    for (e = environ; *e; e++)
        if (!strncmp(*e, name, n) && (*e)[n] == '=')
            return *e + n + 1;
    return NULL;
}

static const char *const k_keys[10] = {
    "RECOMP_MUTE", "RECOMP_VSYNC", "RECOMP_WIDESCREEN",
    "RECOMP_CAM_GRAFFITI", "RECOMP_MENU_LOOK", "RECOMP_DK_HUD",
    "RECOMP_GL_SCALE", "RECOMP_FULLSCREEN", "RECOMP_APU_HRTF",
    "RECOMP_CUTSCENE_SKIP",
};

/* Per key: a short value and a long one, all distinct per key, so a
 * torn or crossed read can never match another key's set. */
static char k_values[10][2][96];
static _Atomic int s_writer_done;
static _Atomic long s_bad_reads;
static _Atomic long s_reads;

static void *writer_main(void *arg)
{
    int i, k;
    (void)arg;
    for (i = 0; i < 100000; i++) {
        k = i % 10;
        encore_env_set(k_keys[k], k_values[k][(i / 10) & 1]);
    }
    atomic_store_explicit(&s_writer_done, 1, memory_order_release);
    return NULL;
}

static void *reader_main(void *arg)
{
    (void)arg;
    while (!atomic_load_explicit(&s_writer_done, memory_order_acquire)) {
        int k;
        for (k = 0; k < 10; k++) {
            const char *v = encore_env_get(k_keys[k]);
            atomic_fetch_add_explicit(&s_reads, 1, memory_order_relaxed);
            if (!v || (strcmp(v, k_values[k][0]) && strcmp(v, k_values[k][1])))
                atomic_fetch_add_explicit(&s_bad_reads, 1, memory_order_relaxed);
        }
        {
            const char *v = encore_env_get("ENCORE_ENV_TEST_ONLY");
            if (!v || strcmp(v, "envonly"))
                atomic_fetch_add_explicit(&s_bad_reads, 1, memory_order_relaxed);
        }
    }
    return NULL;
}

static int fail(const char *what)
{
    fprintf(stderr, "encore_env: FAIL: %s\n", what);
    return 1;
}

int main(void)
{
    int k, i;
    pthread_t writer, readers[4];
    char **environ_before = environ;
    size_t environ_count = 0, n;
    char **environ_snapshot;

    for (k = 0; k < 10; k++) {
        snprintf(k_values[k][0], sizeof k_values[k][0], "%d", k);
        snprintf(k_values[k][1], sizeof k_values[k][1],
                 "a-longer-value-for-key-%d-that-no-other-key-shares-0123456789", k);
        encore_env_set(k_keys[k], k_values[k][0]);
    }
    setenv("ENCORE_ENV_TEST_ONLY", "envonly", 1);

    while (environ[environ_count]) environ_count++;
    environ_snapshot = (char **)malloc(environ_count * sizeof *environ_snapshot);
    if (!environ_snapshot) return fail("out of memory");
    for (n = 0; n < environ_count; n++) {
        size_t len = strlen(environ[n]) + 1;
        environ_snapshot[n] = (char *)malloc(len);
        if (!environ_snapshot[n]) return fail("out of memory");
        memcpy(environ_snapshot[n], environ[n], len);
    }
    environ_before = environ;

    encore_env_freeze();

    if (pthread_create(&writer, NULL, writer_main, NULL)) return fail("writer thread");
    for (i = 0; i < 4; i++)
        if (pthread_create(&readers[i], NULL, reader_main, NULL)) return fail("reader thread");
    pthread_join(writer, NULL);
    for (i = 0; i < 4; i++) pthread_join(readers[i], NULL);

    if (atomic_load(&s_bad_reads)) return fail("a reader saw a torn, crossed or missing value");
    if (!atomic_load(&s_reads)) return fail("readers never read");

    /* The environment is unmodified after the freeze: same array,
     * same count, same strings. */
    if (environ != environ_before) return fail("environ pointer changed after freeze");
    n = 0;
    while (environ[n]) n++;
    if (n != environ_count) return fail("environ count changed after freeze");
    for (n = 0; n < environ_count; n++)
        if (strcmp(environ[n], environ_snapshot[n])) return fail("an environ string changed after freeze");

    /* Unset through the overlay reads back NULL. */
    encore_env_set(k_keys[0], NULL);
    if (encore_env_get(k_keys[0]) != NULL) return fail("unset overlay key did not read NULL");

    /* An unknown key after the freeze is logged and dropped, never
     * written to the real environment. */
    encore_env_set("RECOMP_NO_SUCH_KEY_XYZ", "1");
    if (getenv("RECOMP_NO_SUCH_KEY_XYZ") != NULL) return fail("unknown key reached environ after freeze");

    /* Export makes the overlay values visible through getenv(). */
    encore_env_set(k_keys[0], "final");
    encore_env_set(k_keys[1], NULL);
    encore_env_export_all();
    {
        const char *v = getenv(k_keys[0]);
        if (!v || strcmp(v, "final")) return fail("export_all did not publish the set value");
        if (getenv(k_keys[1]) != NULL) return fail("export_all did not publish the unset");
    }

    /* The slotless-switch fix (Dec 26): RECOMP_GRFI_RANDOM and
     * RECOMP_GRFI_KEEP_TAGS must have overlay slots, so a flip
     * after the freeze lands in the overlay and reads back. Before
     * the slots existed the set was dropped like an unknown key's,
     * the row's display froze at the default and options.txt took
     * the opposite value -- the graffiti rows that would not tick. */
    encore_env_set("RECOMP_GRFI_RANDOM", "1");
    encore_env_set("RECOMP_GRFI_KEEP_TAGS", "0");
    {
        const char *v = encore_env_get("RECOMP_GRFI_RANDOM");
        if (!v || strcmp(v, "1")) return fail("RECOMP_GRFI_RANDOM has no overlay slot");
        v = encore_env_get("RECOMP_GRFI_KEEP_TAGS");
        if (!v || strcmp(v, "0")) return fail("RECOMP_GRFI_KEEP_TAGS has no overlay slot");
    }
    if (getenv("RECOMP_GRFI_RANDOM") || getenv("RECOMP_GRFI_KEEP_TAGS"))
        return fail("a graffiti switch reached environ after freeze");
    encore_env_set("RECOMP_GRFI_KEEP_TAGS", NULL);
    if (encore_env_get("RECOMP_GRFI_KEEP_TAGS") != NULL)
        return fail("RECOMP_GRFI_KEEP_TAGS unset did not read NULL");
    printf("encore_env: the graffiti switches hold overlay slots\n");

    /* Review 3: the per-frame widescreen reader reads the overlay,
     * not getenv. With the value set only in the overlay and absent
     * from the real environment, the reader must still answer 1 --
     * and the counting getenv must show it never asked. (Before the
     * fix the reader was a plain getenv: it answered 0 here and the
     * counter moved.) The live 4:3 pick (0) must read 0 the same
     * way: that is the Switch STRETCH fill regression, both
     * directions. */
    encore_env_set("RECOMP_WIDESCREEN", "1");
    unsetenv("RECOMP_WIDESCREEN");
    atomic_store_explicit(&s_getenv_wide_calls, 0, memory_order_relaxed);
    if (!xbox_video_widescreen()) return fail("widescreen reader missed the overlay value");
    if (atomic_load_explicit(&s_getenv_wide_calls, memory_order_relaxed))
        return fail("widescreen reader consulted getenv");
    encore_env_set("RECOMP_WIDESCREEN", "0");
    if (xbox_video_widescreen()) return fail("widescreen reader missed the overlay 0");
    if (atomic_load_explicit(&s_getenv_wide_calls, memory_order_relaxed))
        return fail("widescreen reader consulted getenv on the 0 read");
    printf("encore_env: widescreen reader reads the overlay, never getenv\n");

    printf("encore_env: PASS (%ld reads, 0 torn)\n", atomic_load(&s_reads));
    return 0;
}
