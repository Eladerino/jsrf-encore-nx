/* The graffiti designs' pictures for the Encore phone (phone_tags.h). */
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "phone_tags.h"
#ifdef __SWITCH__
#include <switch.h>
#endif

#define KEEP    12              /* at most 36 KB each */
#define STOCK   28              /* a size's stock designs */
#define SAVE_HEAD 16u           /* the size, three more bytes, then "JSRF" */

typedef struct { PhoneTagKey key; PhTag *tag; int state; uint32_t used; } Kept;

static Kept s_kept[KEEP];
static uint32_t s_clock;

/* The one being read: the thread's while s_busy, then this side's again. */
static struct { PhoneTagKey key; PhTag *tag; const char *why; int stale; } s_job;
static int s_busy, s_had;
static pthread_t s_thread;

static int same(const PhoneTagKey *a, const PhoneTagKey *b)
{
    return a->size == b->size && a->custom == b->custom && a->value == b->value;
}

static void name_of(const PhoneTagKey *k, char *b, size_t n)
{
    if (k->custom) snprintf(b, n, "size %d, save %d (%s)", k->size, k->value, k->folder);
    else snprintf(b, n, "size %d, stock %d", k->size, k->value - k->size * STOCK + 1);
}

static PhTag *read_one(const PhoneTagKey *k, const char **why)
{
    const size_t need = ph_tag_bytes(k->size);
    char path[96];
    size_t n = 0;
    uint8_t *b;
    PhTag *t;
    *why = "the file isn't there";
    if (k->custom) {
        int ok;
        snprintf(path, sizeof path, "U:\\%s\\save.dat", k->folder);
        b = phone_file_part(path, 0, SAVE_HEAD, &n);
        if (!b) return NULL;
        ok = n == SAVE_HEAD && b[0] == k->size && !memcmp(b + 4, "JSRF", 4);
        free(b);
        *why = "the save isn't a design of that size";
        if (!ok) return NULL;
        b = phone_file_part(path, k->at, need, &n);
    } else {
        snprintf(path, sizeof path, "D:\\Media\\Mark\\TEX\\grf_%d_%02d.prs", k->size, k->value - k->size * STOCK + 1);
        b = phone_file_part(path, 0, need, &n);
        if (!b) return NULL;
    }
    *why = "the file is too short";
    t = b && n >= need ? ph_tag_make(b, n, k->size) : NULL;
    if (b && n >= need && !t) *why = "no memory";
    free(b);
    return t;
}

static void *read_main(void *arg)
{
    (void)arg;
#ifdef __SWITCH__
    {   /* as the map's reader (phone_map.c) */
        u64 mask = 0;
        svcSetThreadPriority(CUR_THREAD_HANDLE, 0x3B);
        if (R_SUCCEEDED(svcGetInfo(&mask, InfoType_CoreMask, CUR_PROCESS_HANDLE, 0)) && (mask &= 7u) != 0)
            svcSetThreadCoreMask(CUR_THREAD_HANDLE, 31 - __builtin_clz((u32)mask), (u32)mask);
    }
#endif
    s_job.tag = read_one(&s_job.key, &s_job.why);
    __atomic_store_n(&s_busy, 0, __ATOMIC_RELEASE);
    return NULL;
}

static Kept *find(const PhoneTagKey *k)
{
    int i;
    for (i = 0; i < KEEP; i++) if (s_kept[i].state && same(&s_kept[i].key, k)) return &s_kept[i];
    return NULL;
}

static void let_go(Kept *e) { ph_tag_free(e->tag); memset(e, 0, sizeof *e); }

/* What the reader brought, into the place of the one longest unasked for. */
static void take(void)
{
    static unsigned said;               /* the first good one of each size, stock and own */
    const unsigned bit = 1u << (s_job.key.size * 2 + !!s_job.key.custom);
    char name[64];
    Kept *e = &s_kept[0];
    int i;
    if (!s_had) return;
    pthread_join(s_thread, NULL);
    s_had = 0;
    if (s_job.stale) { ph_tag_free(s_job.tag); return; }
    for (i = 1; i < KEEP; i++) if (!s_kept[i].state ? e->state : e->state && s_clock - s_kept[i].used > s_clock - e->used) e = &s_kept[i];
    let_go(e);
    e->key = s_job.key;
    e->tag = s_job.tag;
    e->state = s_job.tag ? PH_TAG_READY : PH_TAG_NONE + 3;     /* 3: tried, and there is none */
    e->used = s_clock;
    if (s_job.tag && said & bit) return;
    if (s_job.tag) said |= bit;
    name_of(&s_job.key, name, sizeof name);
    if (s_job.tag) fprintf(stderr, "[PHONE] design: %s: read, %d%% of it covered\n", name, s_job.tag->solid);
    else fprintf(stderr, "[PHONE] design: %s: not read: %s\n", name, s_job.why);
}

const PhTag *phone_tags_get(const PhoneTagKey *k, int *state)
{
    pthread_attr_t at;
    const int busy = __atomic_load_n(&s_busy, __ATOMIC_ACQUIRE);
    Kept *e;
    *state = PH_TAG_NONE;
    if (!ph_tag_bytes(k->size) || (k->custom ? !k->folder[0] || !k->at : k->value < k->size * STOCK || k->value >= (k->size + 1) * STOCK)) return NULL;
    if (!busy) take();
    s_clock++;
    e = find(k);
    if (e) {
        e->used = s_clock;
        if (e->state == PH_TAG_READY) *state = PH_TAG_READY;
        return e->tag;
    }
    *state = PH_TAG_READING;
    if (busy) return NULL;
    s_job.key = *k;
    s_job.key.folder[sizeof s_job.key.folder - 1] = 0;
    s_job.tag = NULL;
    s_job.why = "";
    s_job.stale = 0;
    __atomic_store_n(&s_busy, 1, __ATOMIC_RELEASE);
    pthread_attr_init(&at);
    pthread_attr_setstacksize(&at, 256u << 10);
    s_had = pthread_create(&s_thread, &at, read_main, NULL) == 0;
    if (!s_had) __atomic_store_n(&s_busy, 0, __ATOMIC_RELEASE);     /* asked again next time */
    pthread_attr_destroy(&at);
    return NULL;
}

void phone_tags_again(void)
{
    int i;
    for (i = 0; i < KEEP; i++) if (s_kept[i].state != PH_TAG_READY || s_kept[i].key.custom) let_go(&s_kept[i]);
    s_job.stale = s_had && s_job.key.custom;    /* the reader never looks at this one */
}
