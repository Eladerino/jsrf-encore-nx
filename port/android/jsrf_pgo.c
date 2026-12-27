/* GEN PGO: runtime support for the Android training build.
 *
 * The Android twin of port/switch/jsrf_pgo.c: the same design and the
 * same surface (jsrf_pgo.h). jsrf_pgo_start(data) runs right after
 * the log opens in a JSRF_PGO_GENERATE build and starts the periodic
 * profile dumps into <data>/pgo -- the app folder, beside save/ and
 * Logs/ -- and the INFO page's RECORD PGO PROFILE row is the tester's
 * hand on the thread: recording starts armed, turning it off makes
 * one last dump, turning it on resumes.
 *
 * The differences are the toolchain's. The Android engine is built
 * with the NDK's Clang, whose profile runtime is not libgcov: no
 * .gcda files, no GCOV_PREFIX. The counters live in the generated
 * TUs' __llvm_profile sections; __llvm_profile_write_file writes
 * them to the one flat file jsrf_pgo_start names through
 * __llvm_profile_set_filename, merging into what is already there,
 * and __llvm_profile_reset_counters starts the next minute's counts
 * from zero -- the dump-plus-reset pair of the Switch runtime, for
 * the same reason: the file accumulates the whole session and no
 * window is ever counted twice. The landing is flat by
 * construction -- a single file in the folder jsrf_pgo_start itself
 * makes -- so the Switch v1 failure (counters addressed into a
 * folder tree nothing created, every write failing in silence) has
 * no counterpart here. And unlike __gcov_dump,
 * __llvm_profile_write_file reports failure: a flush that could not
 * write logs it.
 *
 * A phone session ends the way a console one does -- the app is
 * swiped away or killed and exit code never runs -- so the 60 s
 * dump is what guarantees a profile survives the session. A bonus
 * dump hangs off atexit for the exits that do run it. The flush is
 * serialized on a spin flag: the profile writer is not reentrant.
 */

#include <stdio.h>
#include <stdlib.h>
#include <pthread.h>
#include <unistd.h>
#include <sys/stat.h>

#include "../switch/jsrf_pgo.h"

extern int  __llvm_profile_write_file(void);
extern void __llvm_profile_reset_counters(void);
extern void __llvm_profile_set_filename(const char *name);

static volatile int s_pgo_flushing;

/* The menu row's state: recording starts armed (a training build
 * that waited to be told would lose the boot and the title screen,
 * which are part of what the profile is for), and jsrf_pgo_start
 * latches s_pgo_started once the flush thread is up. */
static volatile int s_pgo_started;
static volatile int s_pgo_armed = 1;

/* One flush: write the counters gathered since the last flush, then
 * reset. The write merges into the file already on the phone, so
 * the file still ends up holding the whole session's counts.
 * Returns 1 when a flush ran. */
static int jsrf_pgo_flush_once(void)
{
    int rc;

    if (__atomic_exchange_n(&s_pgo_flushing, 1, __ATOMIC_ACQ_REL))
        return 0;
    rc = __llvm_profile_write_file();
    __llvm_profile_reset_counters();
    __atomic_store_n(&s_pgo_flushing, 0, __ATOMIC_RELEASE);
    if (rc != 0)
        fprintf(stderr, "[pgo] profile write failed (rc %d)\n", rc);
    return 1;
}

void jsrf_pgo_exit_dump(void)
{
    jsrf_pgo_flush_once();
}

static void *jsrf_pgo_flush_thread(void *arg)
{
    unsigned tick = 0;

    (void)arg;
    for (;;) {
        sleep(60);
        tick++;
        /* The heartbeat is the recurrence proof: one line per tick,
         * printed only after the flush returns, so a boot log alone
         * separates "flushes recurred" from "the first flush never
         * returned" and from "later flushes were skipped". */
        if (s_pgo_armed && jsrf_pgo_flush_once())
            fprintf(stderr, "[pgo] tick %u dumped\n", tick);
        else
            fprintf(stderr, "[pgo] tick %u skipped\n", tick);
        fflush(stderr);
    }
    return NULL;
}

void jsrf_pgo_start(const char *base)
{
    char dir[1024], file[1152];
    pthread_t th;

    snprintf(dir, sizeof dir, "%s/pgo", base);
    mkdir(dir, 0777);
    snprintf(file, sizeof file, "%s/jsrf-encore-trainer.profraw", dir);
    __llvm_profile_set_filename(file);
    fprintf(stderr, "[pgo] [build] pgo=instrumented (gen TUs), profile file %s\n",
            file);
    fflush(stderr);

    atexit(jsrf_pgo_exit_dump);
    if (pthread_create(&th, NULL, jsrf_pgo_flush_thread, NULL) == 0) {
        pthread_detach(th);
        s_pgo_started = 1;
        fprintf(stderr, "[pgo] recording on (INFO page: RECORD PGO PROFILE)\n");
        fflush(stderr);
    }
}

/* The menu row's pair (INFO page, training builds only: the row
 * itself is compiled in only when JSRF_PGO_GENERATE reaches the
 * menu). Turning recording off makes one last dump first, so what
 * was played up to the flip is in the file; turning it back on
 * just resumes the thread's dumps. */
int jsrf_pgo_record_get(void)
{
    return s_pgo_armed;
}

void jsrf_pgo_record_set(int on)
{
    if (!s_pgo_started)
        return;
    on = !!on;
    if (on == s_pgo_armed)
        return;
    if (!on) {
        jsrf_pgo_flush_once();
        s_pgo_armed = 0;
        fprintf(stderr, "[pgo] recording off (menu): final dump done\n");
    } else {
        s_pgo_armed = 1;
        fprintf(stderr, "[pgo] recording on (menu)\n");
    }
    fflush(stderr);
}
