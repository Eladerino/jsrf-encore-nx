/* What the Encore phone's MAP shows, out of the game (phone_map.h). */
#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "phone_map.h"
#include "skater_swap.h"
#include "xbox_memory_layout.h"
#ifdef __SWITCH__
#include <switch.h>
#endif

#define CAM_TARGET     0x0021BC78u      /* 23 rows of three floats each */
#define CAM_PLACE      0x0021BD98u
#define CAM_ANGLE      0x0021BEB8u
#define CAM_ROWS       23u
/* The city's one row stands just before each of the three (CCityMap). */
#define CITY_TARGET    (CAM_PLACE - 12u)
#define CITY_PLACE     (CAM_ANGLE - 12u)
#define CITY_ANGLE     0x0021BFCCu

#define FLOW_STAGE     0x104Cu
#define CHR_POS        0xCA4u
#define CHR_ANGLE_Y    0xCC0u

#define TAG_LIST       (0x002314B0u + 0x808u)
#define TAG_SPAN       0x110u
#define TAG_MARKS      0x98u
#define TAG_ACTIVE     0xA0u
#define TAG_STATE      0xA4u            /* three bits a mark, 7 while it is bare */
#define TAG_UNCOUNTED  0xC4u
#define TAG_NEXT       0x10Cu
#define TAG_DATA_POS   0x90u

/* What only a briefing's map has (CMissionMap), by Jet2Decomp again. */
#define TALK_FIRST     (0x0020C750u + 4u)   /* the characters to talk to: their places, how many, and the next */
#define TALK_COUNT     0x04u
#define TALK_NEXT      0x18Cu
#define TALK_SPAN      0x190u
#define TALK_ENTRY     0x48u
#define TALK_AT        0x38u
#define BALL           0x001EB938u
#define BALL_STATE     0x08u                /* 2 while somebody has it */
#define BALL_AT        0x0Cu
#define FLAGS_OBJECT   0x19B5u              /* a flag mission's flags: the first is the next to take */
#define FLAGS_TAKEN    0x44u
#define FLAGS_COUNT    0x48u
#define FLAGS_LIST     0x50u
#define OBJECTS        0x0022FCE0u          /* the game's objects by number */
#define OBJECTS_FIRST  0x98u

#define SOUL_LIST      0x001F9138u
#define SOUL_SPAN      0x3Cu
#define SOUL_ID        0x0Cu
#define SOUL_NEXT      0x38u
#define SAVE_SOULS_OUT (0x001EFFB0u + 0xD8u)    /* 256 bits each */
#define SAVE_SOULS_HAD (0x001EFFB0u + 0xF8u)

/* The mission's own words for the pause screen (CMission::setPauseOptions):
 * how many things lie on the map, and the list of them. A thing is what it
 * is and where; from 12 up it is the name of a place, in the order of the
 * areas (the game has a picture of each, SprNorm 0xBE and on). */
#define FLOW_PINS_N    0x105Cu
#define FLOW_PINS      0x1060u
#define PIN_KIND_MAX   0x22u
#define PIN_NAME       0x0Cu

static uint32_t rd(const uint8_t *m, uint32_t at) { uint32_t v; memcpy(&v, m + at, 4); return v; }
static int place(const uint8_t *m, uint32_t at, float *o)
{
    int k;
    memcpy(o, m + at, 12);
    for (k = 0; k < 3; k++) if (!(fabsf(o[k]) < 1e6f)) return 0;
    return 1;
}

int phone_map_area(uint32_t id, PhoneMapArea *a)
{
    static const uint32_t first[6] = { CAM_ROWS - 1, 0, 4, 9, 14, 17 };
    a->file = id >> 16;
    a->model = id & 0xFFFFu;
    if (a->file > 5 || a->model > 5 || (a->file == 0 && a->model)) return 0;
    a->row = a->file == 4 && a->model > 2 ? 16 : first[a->file] + a->model;
    if (id == 0x00040003u) a->model = 2;        /* the game shows it the one before's */
    a->model += 2;                              /* the file's first two are for something else */
    return a->row < CAM_ROWS;
}

int phone_map_camera(const uint8_t *m, uint32_t row, PhMapCam *c)
{
    return row < CAM_ROWS && place(m, CAM_TARGET + 12u * row, c->target) && place(m, CAM_PLACE + 12u * row, c->pos)
        && place(m, CAM_ANGLE + 12u * row, c->angle);
}

void phone_map_marks(const uint8_t *m, uint32_t skater, PhMarks *k)
{
    uint32_t t, i, n;
    int guard;
    k->here = k->spots = k->souls = 0;
    if (skater && xbox_guest_span(skater, 0xFC0u) && place(m, skater + CHR_POS, k->you)) {
        k->here = 1;
        k->yaw = (float)(rd(m, skater + CHR_ANGLE_Y) & 0xFFFFu) * (6.2831853f / 65536);
    }
    for (t = rd(m, TAG_LIST), guard = 0; guard < 1024 && xbox_guest_span(t, TAG_SPAN); guard++, t = rd(m, t + TAG_NEXT)) {
        uint32_t data = rd(m, t), state = rd(m, t + TAG_STATE);
        if (!rd(m, t + TAG_ACTIVE) || rd(m, t + TAG_UNCOUNTED)) continue;
        n = rd(m, t + TAG_MARKS);
        if (n > 10) n = 10;
        for (i = 0; i < n && (state >> (3 * i) & 7) != 7; i++) ;
        if (i == n || !xbox_guest_span(data, TAG_DATA_POS + 12u)) continue;
        if (k->spots < PH_MAP_SPOTS && place(m, data + TAG_DATA_POS, k->spot[k->spots])) k->spots++;
    }
    for (t = rd(m, SOUL_LIST), guard = 0; guard < 256 && xbox_guest_span(t, SOUL_SPAN); guard++, t = rd(m, t + SOUL_NEXT)) {
        uint32_t id = rd(m, t + SOUL_ID), bit = 1u << (id & 31), at = id >> 5 << 2;
        if (id >= 256 || !(rd(m, SAVE_SOULS_OUT + at) & bit) || (rd(m, SAVE_SOULS_HAD + at) & bit)) continue;
        if (k->souls < PH_MAP_SOULS && place(m, t, k->soul[k->souls])) k->souls++;
    }
}

int phone_map_brief(const uint8_t *m, uint32_t kind, unsigned char *what, float (*at)[3], int most)
{
    uint32_t t, i, n, guard;
    int k = 0;
    /* the tags with a mark still bare, but for the game where they're somebody's */
    for (t = kind == 6 ? 0 : rd(m, TAG_LIST), guard = 0; guard < 1024 && xbox_guest_span(t, TAG_SPAN); guard++, t = rd(m, t + TAG_NEXT)) {
        const uint32_t data = rd(m, t), state = rd(m, t + TAG_STATE);
        if (!rd(m, t + TAG_ACTIVE)) continue;
        n = rd(m, t + TAG_MARKS);
        if (n > 10) n = 10;
        for (i = 0; i < n && (state >> (3 * i) & 7) != 7; i++) ;
        if (i < n && k < most && xbox_guest_span(data, TAG_DATA_POS + 12u) && place(m, data + TAG_DATA_POS, at[k])) what[k++] = BRIEF_TAG;
    }
    for (t = rd(m, TALK_FIRST), guard = 0; guard < 64 && xbox_guest_span(t, TALK_SPAN); guard++, t = rd(m, t + TALK_NEXT)) {
        const uint32_t list = rd(m, t);
        n = rd(m, t + TALK_COUNT);
        if (n > 16 || !xbox_guest_span(list, n * TALK_ENTRY)) continue;
        for (i = 0; i < n; i++) if (k < most && place(m, list + i * TALK_ENTRY + TALK_AT, at[k])) what[k++] = BRIEF_PERSON;
    }
    if (kind == 7 && rd(m, BALL + BALL_STATE) != 2 && k < most && place(m, BALL + BALL_AT, at[k])) what[k++] = BRIEF_BALL;
    if (kind == 4 || kind == 12) {
        const uint32_t all = rd(m, OBJECTS), slot = all + OBJECTS_FIRST + 4u * FLAGS_OBJECT;
        const uint32_t set = all && xbox_guest_span(all, OBJECTS_FIRST + 4u * FLAGS_OBJECT + 4u) ? rd(m, slot) : 0;
        if (xbox_guest_span(set, FLAGS_LIST + 4u) && !rd(m, set + FLAGS_TAKEN) && rd(m, set + FLAGS_COUNT)
            && xbox_guest_span(rd(m, set + FLAGS_LIST), 12u) && k < most && place(m, rd(m, set + FLAGS_LIST), at[k])) what[k++] = BRIEF_FLAG;
    }
    return k;
}

/* The list as things of this many bytes: 1 when all of it reads as one. */
static int pins_fit(const uint8_t *m, uint32_t at, uint32_t n, uint32_t size)
{
    float p[3];
    uint32_t i;
    if (!xbox_guest_span(at, n * size)) return 0;
    for (i = 0; i < n; i++, at += size) if (rd(m, at) < 1 || rd(m, at) > PIN_KIND_MAX || !place(m, at + 4, p)) return 0;
    return 1;
}

void phone_map_names(const uint8_t *m, uint32_t flow, PhMarks *k)
{
    uint32_t n, at, size, i;
    k->names = 0;
    if (!xbox_guest_span(flow, FLOW_PINS + 4u)) return;
    n = rd(m, flow + FLOW_PINS_N);
    at = rd(m, flow + FLOW_PINS);
    if (!n || n > 256) return;
    /* 0x10 by the matched code; one note there says 0x14, so both are tried */
    size = pins_fit(m, at, n, 0x10) ? 0x10 : pins_fit(m, at, n, 0x14) ? 0x14 : 0;
    for (i = 0; size && i < n && k->names < PH_MAP_NAMES; i++, at += size) {
        const uint32_t kind = rd(m, at);
        if (kind < PIN_NAME || !ph_map_name((int)(kind - PIN_NAME))) continue;
        k->name[k->names] = (int)(kind - PIN_NAME);
        place(m, at + 4, k->name_at[k->names++]);
    }
}

/* ---- the picture, on its own thread ---------------------------------------- */

typedef struct { uint32_t id; PhoneMapArea area; PhMapCam cam; int city; } Job;
typedef struct { uint32_t id; PhMap *map; } Done;

#define NOWHERE 0xFFFFFFFFu             /* no area's id: the Garage's is 0 */
static PhCity *s_city;                  /* once it's read, for good */
static int s_city_failed;
static uint32_t s_city_ms;              /* it was last wanted */
static uint32_t s_area = NOWHERE;       /* the area being played; NOWHERE: none with a map */
static uint32_t s_failed = NOWHERE;     /* one that couldn't be read: not asked again */
static uint32_t s_wanted_ms, s_now_ms;  /* the phone last wanted it, and the game's last word */
static int s_busy;                      /* a thread is at it */
static Done *s_done;                    /* handed over, not yet taken */
static pthread_mutex_t s_marks_mu = PTHREAD_MUTEX_INITIALIZER;
static PhMarks s_marks;
static uint32_t s_marks_area = NOWHERE;

#define GET(v)    __atomic_load_n(&(v), __ATOMIC_ACQUIRE)
#define SET(v, x) __atomic_store_n(&(v), (x), __ATOMIC_RELEASE)

static void drop(Done *d) { if (d) { ph_map_free(d->map); free(d); } }

static void city_read(const PhMapCam *cam)
{
    const char *why = "the file isn't there";
    size_t dn = 0, bn = 0;
    /* English only, as the page it's for: another language has a file of its own */
    uint8_t *dat = phone_map_file("D:\\Media\\Disp\\SprNorm1.dat", &dn), *bin = phone_map_file("D:\\Media\\Disp\\SprNorm1.bin", &bn);
    PhCity *c = dat ? ph_city_make(dat, dn, bin, bn, cam, &why) : NULL;
    int i, n = 0;
    free(dat);
    free(bin);
    if (!c) {
        fprintf(stderr, "[PHONE] the city: not read: %s\n", why);
        SET(s_city_failed, 1);
        return;
    }
    for (i = 0; i < PH_CITY_FACES; i++) n += c->face[i] != NULL;
    fprintf(stderr, "[PHONE] the city: places %06X, %d faces, and %d of the skaters' portraits\n", (unsigned)c->have, c->tris, n);
    SET(s_city, c);
}

static void *read_main(void *arg)
{
    Job *j = (Job *)arg;
    char path[64];
    const char *why = "the file isn't there";
    size_t dn = 0, bn = 0;
    uint8_t *dat, *bin;
    PhMap *map = NULL;
    Done *d;
#ifdef __SWITCH__
    {   /* any of the game's cores, whichever has nothing to run, as the shader compiler's worker (dk_compile.c) */
        u64 mask = 0;
        svcSetThreadPriority(CUR_THREAD_HANDLE, 0x3B);
        if (R_SUCCEEDED(svcGetInfo(&mask, InfoType_CoreMask, CUR_PROCESS_HANDLE, 0)) && (mask &= 7u) != 0)
            svcSetThreadCoreMask(CUR_THREAD_HANDLE, 31 - __builtin_clz((u32)mask), (u32)mask);
    }
#endif
    if (j->city) {
        city_read(&j->cam);
        free(j);
        SET(s_busy, 0);
        return NULL;
    }
    snprintf(path, sizeof path, "D:\\Media\\Disp\\map\\stage%02u.dat", (unsigned)j->area.file);
    dat = phone_map_file(path, &dn);
    snprintf(path, sizeof path, "D:\\Media\\Disp\\map\\stage%02u.bin", (unsigned)j->area.file);
    bin = phone_map_file(path, &bn);
    if (dat) map = ph_map_make(dat, dn, bin, bn, j->area.model, &j->cam, &why);
    free(dat);
    free(bin);
    d = map ? (Done *)malloc(sizeof *d) : NULL;
    if (d) {
        fprintf(stderr, "[PHONE] map: area %05X, stage%02u.dat model %u: %d faces, %d textures, %d of a name's; closer is %d x %d\n",
                (unsigned)j->id, (unsigned)j->area.file, (unsigned)j->area.model, map->tris, map->textures, map->names,
                map->pic[PH_MAP_CLOSE].w, map->pic[PH_MAP_CLOSE].h);
        if (map->textures == 0)     /* the street names are textures: say why none was read */
            fprintf(stderr, "[PHONE] map: area %05X: no texture read from %d records; the first has width word %08X, flags %08X\n",
                    (unsigned)j->id, map->tex_records, map->tex_w0, map->tex_flags0);
        d->id = j->id;
        d->map = map;
        drop(__atomic_exchange_n(&s_done, d, __ATOMIC_ACQ_REL));
    } else {
        ph_map_free(map);
        fprintf(stderr, "[PHONE] map: area %05X, stage%02u.dat model %u: not read: %s\n", (unsigned)j->id,
                (unsigned)j->area.file, (unsigned)j->area.model, map ? "no memory" : why);
        SET(s_failed, j->id);
    }
    free(j);
    SET(s_busy, 0);
    return NULL;
}

static uint32_t s_have = NOWHERE;       /* the area of the map the phone holds */

static void read_start(const uint8_t *m, uint32_t id, int city)
{
    static pthread_t last;              /* joined here, not detached: the Switch gives a detached one's stack back to nobody */
    static int had;
    pthread_attr_t at;
    Job *j;
    if (had) pthread_join(last, NULL);  /* it's done: s_busy is its last word */
    had = 0;
    j = (Job *)malloc(sizeof *j);
    if (!j) return;
    j->id = id;
    j->city = city;
    if (city) {
        if (!place(m, CITY_TARGET, j->cam.target) || !place(m, CITY_PLACE, j->cam.pos) || !place(m, CITY_ANGLE, j->cam.angle)) {
            free(j);
            SET(s_city_failed, 1);
            return;
        }
    } else if (!phone_map_area(id, &j->area) || !phone_map_camera(m, j->area.row, &j->cam)) { free(j); SET(s_failed, id); return; }
    SET(s_busy, 1);
    pthread_attr_init(&at);
    pthread_attr_setstacksize(&at, 256u << 10);
    had = pthread_create(&last, &at, read_main, j) == 0;
    if (!had) { free(j); if (city) SET(s_city_failed, 1); else SET(s_failed, id); SET(s_busy, 0); }
    pthread_attr_destroy(&at);
}

/* The area's own map, if there is any use in reading it now. */
static void area_read(const uint8_t *m, uint32_t id)
{
    if (GET(s_have) != id && GET(s_failed) != id && !GET(s_busy) && !GET(s_done)) read_start(m, id, 0);
}

void phone_map_want(const uint8_t *m, uint32_t id, double now)
{
    PhoneMapArea a;
    if (!phone_map_area(id, &a)) id = NOWHERE;
    SET(s_now_ms, (uint32_t)(now * 1000) | 1u);
    if (id != GET(s_area)) SET(s_area, id);
    if (id != NOWHERE) area_read(m, id);
}

void phone_map_step(const uint8_t *m, uint32_t flow, int in_play, double now)
{
    static double next;
    static PhMarks k;                   /* this thread's own */
    static uint32_t said = NOWHERE;
    PhoneMapArea a;
    uint32_t id, ms = (uint32_t)(now * 1000) | 1u;
    if (!in_play) return;               /* the phone is on its way shut: its screen keeps what it had */
    id = xbox_guest_span(flow, FLOW_STAGE + 4u) ? rd(m, flow + FLOW_STAGE) : NOWHERE;
    if (!phone_map_area(id, &a)) id = NOWHERE;
    SET(s_now_ms, ms);
    if (id != GET(s_area)) SET(s_area, id);
    if (id == NOWHERE || !GET(s_wanted_ms) || (int32_t)(ms - GET(s_wanted_ms)) > 1500) return;
    if (GET(s_have) != id && GET(s_failed) != id && !GET(s_busy)) area_read(m, id);     /* one waiting to be taken is looked at first */
    else if (!GET(s_busy) && !GET(s_city) && !GET(s_city_failed) && GET(s_city_ms) && (int32_t)(ms - GET(s_city_ms)) <= 1500)
        read_start(m, id, 1);           /* the city after it, never in its way */
    if (now < next && now > next - 1) return;
    next = now + 1.0 / 20;
    phone_map_marks(m, skater_swap_object(m, flow), &k);
    phone_map_names(m, flow, &k);
    if (said != id) {
        said = id;
        fprintf(stderr, "[PHONE] map: area %05X, %d spots, %d souls, %d names of %u things\n", (unsigned)id, k.spots, k.souls, k.names,
                (unsigned)rd(m, flow + FLOW_PINS_N));
    }
    pthread_mutex_lock(&s_marks_mu);
    s_marks = k;
    s_marks_area = id;
    pthread_mutex_unlock(&s_marks_mu);
}

/* ---- the phone's side --------------------------------------------------------- */

int phone_map_state(void)
{
    const uint32_t id = GET(s_area);
    if (id == NOWHERE || GET(s_failed) == id) return PHONE_MAP_NONE;
    return GET(s_have) == id ? PHONE_MAP_READY : PHONE_MAP_READING;
}

int phone_city_state(void) { return GET(s_city) ? PHONE_MAP_READY : GET(s_city_failed) ? PHONE_MAP_NONE : PHONE_MAP_READING; }
const PhCity *phone_city_get(void)
{
    SET(s_city_ms, GET(s_now_ms));
    return GET(s_city);
}

int phone_map_garage(void) { return GET(s_area) == 0; }

const PhMap *phone_map_get(void)
{
    static Done *mine;
    Done *d;
    SET(s_wanted_ms, GET(s_now_ms));
    d = __atomic_exchange_n(&s_done, NULL, __ATOMIC_ACQ_REL);
    if (d) { drop(mine); mine = d; SET(s_have, d->id); }
    return mine && mine->id == GET(s_area) ? mine->map : NULL;
}

int phone_map_marks_get(PhMarks *k)
{
    int ok;
    pthread_mutex_lock(&s_marks_mu);
    ok = s_marks_area != NOWHERE && s_marks_area == GET(s_area);
    if (ok) *k = s_marks;
    pthread_mutex_unlock(&s_marks_mu);
    return ok;
}
