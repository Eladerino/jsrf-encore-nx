/* The graffiti designs' small pictures and their reader (run.py says what is checked). */
#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "graffiti_import.h"
#include "phone_tags.h"

static int checks, fails;
#define CHECK(x) do { checks++; if (!(x)) { fails++; if (fails < 20) printf("%s:%d: %s\n", __func__, __LINE__, #x); } } while (0)

/* A canvas of a size: soft shapes and noise, some of it see-through. */
static uint8_t *canvas(int size, unsigned seed)
{
    const size_t n = ph_tag_bytes(size);
    uint8_t *b = malloc(n);
    size_t i;
    srand(seed);
    for (i = 0; i < n; i++) b[i] = (uint8_t)(rand() >> 7);
    for (i = 0; i < n; i += 16) if (i / 16 % 5 < 2) memset(b + i, i / 16 % 5 ? 255 : 0, 8);
    return b;
}

static void t_picture(void)
{
    static const int want[PH_SIZES][PH_TAG_PICS][2] = { { { 19, 19 }, { 63, 63 } }, { { 19, 19 }, { 63, 63 } }, { { 29, 19 }, { 95, 63 } },
                                                        { { 38, 19 }, { 114, 57 } }, { { 76, 19 }, { 114, 29 } } };
    int size, k, x, y, c;
    for (size = 0; size < PH_SIZES; size++) {
        const int w = grfi_canvas_w[size], h = grfi_canvas_h[size];
        const size_t n = ph_tag_bytes(size);
        uint8_t *b = canvas(size, 7u + (unsigned)size), *cut;
        uint32_t *argb = malloc(n * 4);
        PhTag *t = ph_tag_make(b, n, size);
        CHECK(n == grfi_dxt3_size(size) && t);
        grfi_dxt3_decode(b, (uint32_t)w, (uint32_t)h, argb);
        for (k = 0; k < PH_TAG_PICS; k++) {
            const int pw = t->pic[k].w, ph = t->pic[k].h;
            double *sum = calloc((size_t)(pw * ph) * 5, sizeof *sum);
            CHECK(pw == want[size][k][0] && ph == want[size][k][1]);
            for (y = 0; y < h; y++) for (x = 0; x < w; x++) {
                const uint32_t v = argb[y * w + x];
                const double a = (v >> 24) / 255.0;
                double *s = sum + 5 * (y * ph / h * pw + x * pw / w);
                for (c = 0; c < 3; c++) s[c] += (v >> (16 - 8 * c) & 255) * a;
                s[3] += a * 255; s[4]++;
            }
            for (x = 0; x < pw * ph; x++) for (c = 0; c < 4; c++) {
                CHECK(fabs(t->pic[k].px[4 * x + c] - sum[5 * x + c] / sum[5 * x + 4]) < .51);
                CHECK(t->pic[k].px[4 * x + c] <= t->pic[k].px[4 * x + 3]);
            }
            free(sum);
        }
        CHECK(t->solid > 20 && t->solid < 80);
        ph_tag_free(t);
        cut = malloc(n - 1); memcpy(cut, b, n - 1);
        CHECK(!ph_tag_make(cut, n - 1, size) && !ph_tag_make(NULL, n, size));
        memset(b, 0, n); t = ph_tag_make(b, n, size); CHECK(t && t->solid == 0 && !t->pic[1].px[3]); ph_tag_free(t);
        memset(b, 255, n); t = ph_tag_make(b, n, size); CHECK(t && t->solid == 100 && t->pic[1].px[3] == 255); ph_tag_free(t);
        free(cut); free(b); free(argb);
    }
    CHECK(!ph_tag_bytes(-1) && !ph_tag_bytes(PH_SIZES));
    ph_tag_free(NULL);
}

/* ---- the reader ---- */

#define AT 0x6000u
static int reads, short_by, wrong, gone, slow, tint;    /* set only while nothing is being read */
static char asked[96];

uint8_t *phone_file_part(const char *path, size_t at, size_t len, size_t *n)
{
    int size = 0, no = 0, own = !strncmp(path, "U:\\", 3);
    uint8_t *b;
    if (slow) usleep(2000);
    __atomic_add_fetch(&reads, 1, __ATOMIC_RELAXED);
    snprintf(asked, sizeof asked, "%s", path);
    if (gone) return NULL;
    if (own ? sscanf(path, "U:\\F%d_%d\\save.dat", &size, &no) != 2 : sscanf(path, "D:\\Media\\Mark\\TEX\\grf_%d_%d.prs", &size, &no) != 2) abort();
    if (at != (own && len != 16 ? AT : 0)) abort();
    b = calloc(1, len);
    if (own && len == 16) { b[0] = (uint8_t)(size + wrong); memcpy(b + 4, "JSRF", 4); *n = len; return b; }
    if (len != ph_tag_bytes(size)) abort();
    memset(b, no + tint, len);
    *n = len - (size_t)short_by;
    return b;
}

static PhoneTagKey key(int size, int no, int custom)
{
    PhoneTagKey k = { .size = size, .value = custom ? no : size * 28 + no - 1, .custom = custom, .at = AT };
    if (custom) snprintf(k.folder, sizeof k.folder, "F%d_%d", size, no);
    return k;
}
static const PhTag *get(const PhoneTagKey *k, int *state)
{
    const PhTag *t;
    int i;
    for (i = 0; i < 4000; i++) {
        t = phone_tags_get(k, state);
        if (*state != PH_TAG_READING) return t;
        CHECK(!t);
        usleep(500);
    }
    return NULL;
}

static void t_reader(void)
{
    PhoneTagKey k = key(2, 3, 0), q;
    const PhTag *t, *five[5];
    int s, i, had;
    t = get(&k, &s); CHECK(t && s == PH_TAG_READY && !strcmp(asked, "D:\\Media\\Mark\\TEX\\grf_2_03.prs"));
    had = reads; CHECK(get(&k, &s) == t && reads == had);
    q = key(4, 28, 0); CHECK(get(&q, &s) && !strcmp(asked, "D:\\Media\\Mark\\TEX\\grf_4_28.prs"));
    q = key(3, 41, 1); CHECK(get(&q, &s) && !strcmp(asked, "U:\\F3_41\\save.dat"));
    /* five on the screen at once stay while each is asked for */
    for (i = 0; i < 5; i++) { q = key(i, 9, 0); CHECK(get(&q, &s)); }
    for (i = 0; i < 5; i++) { q = key(i, 9, 0); five[i] = phone_tags_get(&q, &s); CHECK(five[i] && s == PH_TAG_READY); }
    CHECK(five[2]->pic[1].w == 95 && five[4]->pic[1].w == 114);
    /* the oldest go, and come back when they are wanted */
    for (i = 1; i <= 14; i++) { q = key(0, i, 0); CHECK(get(&q, &s)); }
    had = reads; q = key(0, 14, 0); CHECK(get(&q, &s) && reads == had);
    CHECK(get(&k, &s) && reads == had + 1);
    /* one's own is read afresh once it may have changed; the game's is not */
    q = key(1, 5, 1); t = get(&q, &s); CHECK(t); had = reads; tint = 90;
    phone_tags_again();
    CHECK(phone_tags_get(&k, &s) && s == PH_TAG_READY && reads == had);
    t = get(&q, &s); CHECK(t && reads == had + 2);
    tint = 0;
    /* what isn't there, or is short, or is another size's: nothing, and not asked again until it may have changed */
    for (i = 0; i < 4; i++) {
        q = key(i & 1, 20 + i, i == 2 || i == 3);
        gone = i == 0; short_by = i == 1 || i == 3; wrong = i == 2;
        CHECK(!get(&q, &s) && s == PH_TAG_NONE);
        had = reads; CHECK(!get(&q, &s) && reads == had);
        gone = short_by = wrong = 0;
        phone_tags_again(); CHECK(get(&q, &s) && s == PH_TAG_READY);
    }
    /* keys that are no design */
    had = reads;
    q = key(5, 1, 0); CHECK(!phone_tags_get(&q, &s) && s == PH_TAG_NONE);
    q = key(2, 29, 0); CHECK(!phone_tags_get(&q, &s) && s == PH_TAG_NONE);
    q = key(2, 0, 0); CHECK(!phone_tags_get(&q, &s) && s == PH_TAG_NONE);
    q = key(2, 7, 1); q.folder[0] = 0; CHECK(!phone_tags_get(&q, &s) && s == PH_TAG_NONE);
    q = key(2, 7, 1); q.at = 0; CHECK(!phone_tags_get(&q, &s) && s == PH_TAG_NONE);
    CHECK(reads == had);
}

/* A quick thumb through the lists, with its own designs changing meanwhile. */
static void t_thumb(void)
{
    int i, s;
    PhoneTagKey k;
    slow = 1;
    for (i = 0; i < 3000; i++) {
        k = key(i / 40 % 5, i / 3 % 28 + 1, i / 9 % 2);
        const PhTag *t = phone_tags_get(&k, &s);
        CHECK((t != NULL) == (s == PH_TAG_READY));
        if (t) CHECK(t->pic[0].h == 19 && t->pic[0].px[4 * 19 * t->pic[0].w - 1] <= 255);
        if (i % 97 == 0) phone_tags_again();
        if (i % 7 == 0) usleep(400);
    }
    k = key(2, 3, 0);
    CHECK(get(&k, &s) && s == PH_TAG_READY);
}

int main(void)
{
    t_picture();
    t_reader();
    t_thumb();
    printf("phone_tags: %d checks, %d failed", checks, fails);
    return fails != 0;
}
