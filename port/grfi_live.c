/* A graffiti design read for the walls, and kept on the cache drive
 * (grfi_live.h). */
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include "grfi_live.h"

#define STOCK     28                    /* a size's stock designs */
#define SAVE_HEAD 16u                   /* the size, three more bytes, then "JSRF" */

int xbox_host_path(const char *xbox_path, char *out, size_t cap);

static pthread_t s_thread;
static int s_started, s_state;          /* s_state is the thread's to change while BUSY */
static struct {
    PhoneTagKey key;
    uint32_t whole;
    int keep;
    uint8_t *canvas;
    const char *why;
} s_job;

static uint8_t *read_canvas(const PhoneTagKey *k, uint32_t whole, const char **why)
{
    const size_t need = ph_tag_bytes(k->size);
    char path[96];
    size_t n = 0;
    uint8_t *b;
    if (k->custom) {
        int ok;
        *why = "the save isn't there";
        snprintf(path, sizeof path, "U:\\%s\\save.dat", k->folder);
        b = phone_file_part(path, 0, SAVE_HEAD, &n);
        if (!b) return NULL;
        /* what the game asks of it: the size, the mark and the length to the byte */
        ok = n == SAVE_HEAD && b[0] == k->size && !memcmp(b + 4, "JSRF", 4);
        free(b);
        *why = "the save isn't a design of that size";
        if (!ok) return NULL;
        *why = "the save isn't as long as the game wants it";
        b = phone_file_part(path, whole - 1, 2, &n);
        ok = b && n == 1;
        free(b);
        if (!ok) return NULL;
        n = 0;
        b = phone_file_part(path, k->at, need, &n);
    } else {
        *why = "the file isn't there";
        snprintf(path, sizeof path, "D:\\Media\\Mark\\TEX\\grf_%d_%02d.prs", k->size, k->value - k->size * STOCK + 1);
        b = phone_file_part(path, 0, need, &n);
        if (!b) return NULL;
    }
    if (b && n >= need) return b;
    *why = "the file is too short";
    free(b);
    return NULL;
}

/* The rows of the cached picture the design is in, changed and put back. */
static const char *write_cached(int size, const uint8_t *canvas)
{
    char path[64], host[1024];
    const char *why = "it isn't there";
    grfi_place p;
    uint8_t *rows;
    size_t len;
    long at;
    FILE *f;
    if (!grfi_place_of(size, &p)) return "no such size";
    snprintf(path, sizeof path, "Z:\\Media\\Mark\\DEFAULT\\JSRF_TEXS%d.JTX", p.sheet);
    if (!xbox_host_path(path, host, sizeof host) || !(f = fopen(host, "r+b"))) return why;
    len = (size_t)p.h * GRFI_SHEET_PITCH;
    at = (long)(p.y * GRFI_SHEET_PITCH);
    rows = (uint8_t *)malloc(len);
    why = rows ? "it isn't the picture we know" : "no memory";
    if (rows && fseek(f, 0, SEEK_END) == 0 && ftell(f) == (long)GRFI_SHEET_BYTES) {
        why = "it couldn't be read";
        if (fseek(f, at, SEEK_SET) == 0 && fread(rows, 1, len, f) == len) {
            grfi_place_put(&p, rows, canvas);
            why = "it couldn't be written";
            if (fseek(f, at, SEEK_SET) == 0 && fwrite(rows, 1, len, f) == len && fflush(f) == 0) why = NULL;
        }
    }
    free(rows);
    if (fclose(f) != 0 && !why) why = "it couldn't be written";
    return why;
}

static void *work(void *arg)
{
    int end;
    (void)arg;
    if (s_job.keep) {
        const char *why = write_cached(s_job.key.size, s_job.canvas);
        if (why) fprintf(stderr, "[GRFI] live: the picture on the cache drive is unchanged: %s\n", why);
        free(s_job.canvas);
        s_job.canvas = NULL;
        end = GRFI_LIVE_IDLE;
    } else {
        s_job.canvas = read_canvas(&s_job.key, s_job.whole, &s_job.why);
        end = s_job.canvas ? GRFI_LIVE_READY : GRFI_LIVE_BAD;
    }
    __atomic_store_n(&s_state, end, __ATOMIC_RELEASE);
    return NULL;
}

static void join(void)
{
    if (s_started) pthread_join(s_thread, NULL);
    s_started = 0;
}

static int start(void)
{
    pthread_attr_t at;
    join();
    __atomic_store_n(&s_state, GRFI_LIVE_BUSY, __ATOMIC_RELEASE);
    pthread_attr_init(&at);
    pthread_attr_setstacksize(&at, 256u << 10);
    s_started = pthread_create(&s_thread, &at, work, NULL) == 0;
    pthread_attr_destroy(&at);
    return s_started;
}

int grfi_live_state(void) { return __atomic_load_n(&s_state, __ATOMIC_ACQUIRE); }

int grfi_live_ask(const PhoneTagKey *k, uint32_t whole)
{
    if (grfi_live_state() == GRFI_LIVE_BUSY) return 0;
    grfi_live_drop();
    s_job.key = *k;
    s_job.key.folder[sizeof s_job.key.folder - 1] = 0;
    s_job.whole = whole;
    s_job.keep = 0;
    s_job.why = "no thread to read it on";
    if (!ph_tag_bytes(k->size)
     || (k->custom ? !k->folder[0] || !k->at || whole < k->at + ph_tag_bytes(k->size)
                   : k->value < k->size * STOCK || k->value >= (k->size + 1) * STOCK)) {
        s_job.why = "no such design";
        __atomic_store_n(&s_state, GRFI_LIVE_BAD, __ATOMIC_RELEASE);
    } else if (!start()) __atomic_store_n(&s_state, GRFI_LIVE_BAD, __ATOMIC_RELEASE);
    return 1;
}

const uint8_t *grfi_live_canvas(void) { return grfi_live_state() == GRFI_LIVE_READY ? s_job.canvas : NULL; }
const char *grfi_live_why(void) { return grfi_live_state() == GRFI_LIVE_BAD ? s_job.why : ""; }

void grfi_live_keep(void)
{
    if (grfi_live_state() != GRFI_LIVE_READY) return;
    s_job.keep = 1;
    if (!start()) work(NULL);           /* no thread: here, then */
}

void grfi_live_drop(void)
{
    grfi_live_settle();
    free(s_job.canvas);
    s_job.canvas = NULL;
    __atomic_store_n(&s_state, GRFI_LIVE_IDLE, __ATOMIC_RELEASE);
}

void grfi_live_settle(void) { join(); }
