/* Drives the KickOff handshake from src/kernel/xbox_memory_layout.c (the
 * kick signal, the pushbuffer thread's wait, the flush-ack thread and
 * hurry/kick, cut verbatim by run.py) with a game thread, a pushbuffer
 * thread and the flush-ack thread, as on the console. Every KickOff must
 * see its flush bit cleared and the pushbuffer thread must keep being
 * kicked. Run with and without RECOMP_KICK_LEAN; with it, signals that
 * would wake nobody must be skipped. */
#include <stdatomic.h>
static char g_regs[0x100420];
static volatile long s_walk_kicked, s_walk_waits;
static volatile int s_walk_stop;
static void *walk(void *arg)
{
    (void)arg;
    while (!s_walk_stop) {
        s_walk_waits++;
        if (nv2a_ack_wait(200)) s_walk_kicked++;
    }
    return NULL;
}
static void *flush_thread(void *arg) { nv2a_flush_ack_thread(arg); return NULL; }

static double now_s(void)
{
    struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec + ts.tv_nsec / 1e9;
}

int main(void)
{
    pthread_t w, f;
    volatile uint32_t *flush = (volatile uint32_t *)(g_regs + 0x100410);
    int i, stuck = 0, kicks = 20000;
    double t0, t1;
    const char *lean = getenv("RECOMP_KICK_LEAN");
    s_flush_ack = 1;
    pthread_create(&w, NULL, walk, NULL);
    pthread_create(&f, NULL, flush_thread, g_regs);
    usleep(20000);
    t0 = now_s();
    for (i = 0; i < kicks; i++) {
        double start;
        /* sub_001912A0: hurry, set the flush bit and spin, hurry off, kick */
        xbox_nv2a_hurry(1);
        __atomic_fetch_or(flush, 0x00010000u, __ATOMIC_SEQ_CST);
        start = now_s();
        while (*flush & 0x00010000u)
            if (now_s() - start > 0.5) { stuck++; break; }
        xbox_nv2a_hurry(0);
        xbox_nv2a_kick();
        if ((i & 255) == 0) usleep(100);   /* let the walk thread go back to sleep */
    }
    t1 = now_s();
    usleep(5000);
    s_walk_stop = 1;
    __atomic_store_n(&g_nv2a_ack_stop, 1, __ATOMIC_SEQ_CST);
    xbox_nv2a_kick();
    pthread_join(w, NULL);
    s_hurry = 0; pthread_join(f, NULL);   /* the flush thread sees the stop flag within its 20 ms wait */
    printf("kick_lean %s: %d KickOffs, %.2f us each on this host, %d stuck, "
           "walk kicked %ld times in %ld waits, %lu signals skipped\n",
           lean ? lean : "off", kicks, (t1 - t0) * 1e6 / kicks, stuck,
           s_walk_kicked, s_walk_waits, s_kick_signals_skipped);
    if (stuck) { printf("FAIL: a flush bit was never cleared\n"); return 1; }
    if (s_walk_kicked == 0) { printf("FAIL: the pushbuffer thread was never kicked\n"); return 1; }
    if (lean && atoi(lean) && s_kick_signals_skipped == 0) {
        printf("FAIL: lean mode skipped no signals\n"); return 1;
    }
    if ((!lean || !atoi(lean)) && s_kick_signals_skipped) {
        printf("FAIL: signals skipped with lean off\n"); return 1;
    }
    printf("kick_lean: passed\n");
    return 0;
}
