/* See run.py. */
#include "../../src/nv2a_dk/dk_hudkit.c"
#include "dk_hud_test.h"

enum { W = 427, H = 240 };
typedef struct { float r, g, b, a; } Px;        /* a: how much of it is there; the colour already times that */
typedef struct { Px p[W * H]; } Sheet;

static void fail(const char *what) { fprintf(stderr, "%s\n", what); exit(1); }

/* One triangle over what is there, its colours run between its corners, as a
 * GPU does with no anti-aliasing: a pixel is in it when its centre is, and an
 * edge two of them share goes to one. */
static void put_tri(Sheet *s, const HkVert *v, float mul, const int clip[4])
{
    float ar = (v[1].x - v[0].x) * (v[2].y - v[0].y) - (v[2].x - v[0].x) * (v[1].y - v[0].y);
    const HkVert *q[3] = { &v[0], &v[1], &v[2] };
    int x, y, k, x0, x1, y0, y1;
    if (fabsf(ar) < 1e-9f) return;
    if (ar < 0) { const HkVert *t = q[1]; q[1] = q[2]; q[2] = t; ar = -ar; }
    x0 = (int)floorf(fminf(v[0].x, fminf(v[1].x, v[2].x)) - 0.5f); x1 = (int)ceilf(fmaxf(v[0].x, fmaxf(v[1].x, v[2].x)) + 0.5f);
    y0 = (int)floorf(fminf(v[0].y, fminf(v[1].y, v[2].y)) - 0.5f); y1 = (int)ceilf(fmaxf(v[0].y, fmaxf(v[1].y, v[2].y)) + 0.5f);
    if (x0 < clip[0]) x0 = clip[0];
    if (y0 < clip[1]) y0 = clip[1];
    if (x1 > clip[2]) x1 = clip[2];
    if (y1 > clip[3]) y1 = clip[3];
    for (y = y0; y < y1; y++)
        for (x = x0; x < x1; x++) {
            const float px = x + 0.5f, py = y + 0.5f;
            float w[3], c[4] = { 0, 0, 0, 0 };
            Px *o = &s->p[y * W + x];
            for (k = 0; k < 3; k++) {
                const HkVert *a = q[(k + 1) % 3], *b = q[(k + 2) % 3];
                const float ex = b->x - a->x, ey = b->y - a->y;
                w[k] = ex * (py - a->y) - ey * (px - a->x);
                if (w[k] < 0 || (w[k] == 0 && !(ey < 0 || (ey == 0 && ex > 0)))) break;
            }
            if (k < 3) continue;
            for (k = 0; k < 3; k++) {
                int j;
                for (j = 0; j < 4; j++) c[j] += w[k] / ar * (float)(q[k]->col >> (8 * j) & 255u) / 255.0f;
            }
            c[3] *= mul;
            o->r = c[0] * c[3] + o->r * (1 - c[3]);
            o->g = c[1] * c[3] + o->g * (1 - c[3]);
            o->b = c[2] * c[3] + o->b * (1 - c[3]);
            o->a = c[3] + o->a * (1 - c[3]);
        }
}
static const int all[4] = { 0, 0, W, H };
static void put(Sheet *s, const HkBuf *b, int at, int end, float mul)
{
    for (; at + 2 < end; at += 3) put_tri(s, &b->v[at], mul, all);
}

/* A street of sorts to fade over: light and dark, with edges. */
static void street(Sheet *s)
{
    int x, y;
    for (y = 0; y < H; y++)
        for (x = 0; x < W; x++) {
            const float k = ((x / 23 + y / 17) & 1) ? 0.85f : 0.15f;
            s->p[y * W + x] = (Px){ k, k * 0.8f + 0.1f, 1 - k, 1 };
        }
}

/* By the plan, as a renderer does it. */
static int most_kept, most_want;
static void by_plan(Sheet *s, const HkBuf *b, int levels)
{
    static Sheet kept[HK_FADE_LEVELS];
    static HkStep step[HK_STEPS + 8];
    int want, i, x, y, keeps = 0, at = 0;
    const int n = hk_fade_plan(b, W, H, levels, step, &want);
    if (n > HK_STEPS) fail("more steps than there is room for");
    if (want > most_want) most_want = want;
    for (i = 0; i < n; i++) {
        const HkStep *t = &step[i];
        if (t->what == HK_STEP_TRIS) {
            if (t->at < at || t->n % 3 || t->at + t->n > b->n) fail("triangles out of their order");
            at = t->at + t->n;
            put(s, b, t->at, at, t->mul);
            continue;
        }
        if (t->level < 0 || t->level >= levels) fail("a level there is no room for");
        if (t->x0 < 0 || t->y0 < 0 || t->x1 > W || t->y1 > H || t->x0 != floorf(t->x0) || t->y1 != floorf(t->y1)) fail("a box off the picture");
        keeps += t->what == HK_STEP_KEEP;
        for (y = (int)t->y0; y < (int)t->y1; y++)
            for (x = (int)t->x0; x < (int)t->x1; x++) {
                Px *o = &s->p[y * W + x], *k = &kept[t->level].p[y * W + x];
                if (t->what == HK_STEP_KEEP) { *k = *o; continue; }
                o->r = k->r * t->mul + o->r * (1 - t->mul);
                o->g = k->g * t->mul + o->g * (1 - t->mul);
                o->b = k->b * t->mul + o->b * (1 - t->mul);
            }
    }
    if (keeps > most_kept) most_kept = keeps;
}

/* Each piece by itself on a clear sheet, faded once, over what is there. */
static void by_sheet(Sheet *s, const HkBuf *b, int at, int end, int inside)
{
    for (;;) {
        const HkFade *f = 0;
        Sheet *own;
        int i;
        for (i = 0; i < b->fades; i++) {
            const HkFade *q = &b->fade[i];
            if (i == inside || q->n0 < at || q->n1 > end) continue;
            if (inside >= 0 && q->n0 == b->fade[inside].n0 && q->n1 == b->fade[inside].n1) continue;
            if (!f || q->n0 < f->n0 || (q->n0 == f->n0 && q->n1 > f->n1)) f = q;
        }
        if (!f) { put(s, b, at, end, 1); return; }
        put(s, b, at, f->n0, 1);
        if (!(own = calloc(1, sizeof *own))) fail("no memory");
        by_sheet(own, b, f->n0, f->n1, (int)(f - b->fade));
        for (i = 0; i < W * H; i++) {
            const Px *o = &own->p[i];
            Px *t = &s->p[i];
            t->r = o->r * f->f + t->r * (1 - o->a * f->f);
            t->g = o->g * f->f + t->g * (1 - o->a * f->f);
            t->b = o->b * f->f + t->b * (1 - o->a * f->f);
            t->a = o->a * f->f + t->a * (1 - o->a * f->f);
        }
        free(own);
        at = f->n1;
    }
}

static float apart(const Sheet *a, const Sheet *b)
{
    float d = 0;
    int i;
    for (i = 0; i < W * H; i++) {
        d = fmaxf(d, fabsf(a->p[i].r - b->p[i].r));
        d = fmaxf(d, fabsf(a->p[i].g - b->p[i].g));
        d = fmaxf(d, fabsf(a->p[i].b - b->p[i].b));
    }
    return d;
}

static Sheet s_a, s_b, s_c;
static int s_faded, s_seen;
static float s_worst;
static void check(const HkBuf *b, const char *what, float t)
{
    float d;
    s_seen++;
    if (b->dropped) { fprintf(stderr, "%s at %.2f\n", what, t); fail("pieces dropped"); }
    if (b->fades >= HK_FADES) { fprintf(stderr, "%s at %.2f\n", what, t); fail("no room for another fade"); }
    if (!b->fades) return;
    s_faded++;
    street(&s_a); by_plan(&s_a, b, HK_FADE_LEVELS);
    street(&s_b); by_sheet(&s_b, b, 0, b->n, -1);
    d = apart(&s_a, &s_b);
    if (d > s_worst) s_worst = d;
    if (d > 1.0f / 255) { fprintf(stderr, "%s at %.2f s: %.1f of 255 apart\n", what, t, d * 255); fail("not faded as one"); }
    street(&s_a); by_plan(&s_a, b, 1);          /* room for one: still drawn, and in order */
    street(&s_a); by_plan(&s_a, b, 0);
}

static HkVert s_v[HK_MAX_VERTS];
static HkBuf fresh(int whole) { HkBuf b = { s_v, 0, HK_MAX_VERTS, 0, whole, 0, { { 0, 0, 0 } } }; return b; }

static void deck(HkBuf *b, int view, float t, HkDeckAnim *an, float dt)
{
    HkState s;
    memset(&s, 0, sizeof s);
    s.group = ',';
    s.show_health = s.show_cans = s.show_speed = 1; s.health = s.health_trail = 1; s.cans = s.cans_cap = 30; s.speed = 0.5f;
    if (view) hk_test_state(&s, view, t);
    else {                                      /* what the views leave out: a combo going, a boost, a can earned, the badge */
        s.show_combo = s.show_name = 1; s.combo_base = 500; s.combo_mult = 3; s.combo_accum = 1500; s.combo_fade = s.name_fade = fmodf(t, 1);
        snprintf(s.name, sizeof s.name, "%s", "TEST SLIDE");
        s.boosting = (int)t & 1; s.cans = 9 + (int)t; s.health = t > 2 ? 0.2f : 0.8f;
        s.show_soul_live = 1; s.soul_live_alpha = fmodf(t, 1); s.soul_live_scale = 1;
        s.deck_fx = HK_FX_RAMP | HK_FX_HOTTIP | HK_FX_STREAKS | HK_FX_GLOW;
    }
    hk_deck_step(an, &s, dt);
    s.anim = an;
    hk_draw_deck(b, &s, W, H);
    check(b, "the HUD", t + 100 * view);
    *b = fresh(b->whole);
    { HkFace f; hk_draw_talk(b, &s, W, H, &f); check(b, "a talk box", t); }
    *b = fresh(b->whole);
    hk_draw_scores(b, &s, W, H); check(b, "the scores", t);
}

/* GO! halfway in, at the strength br, drawn into b. */
static void go(HkBuf *b, float br)
{
    HkState s;
    memset(&s, 0, sizeof s);
    s.group = ',';
    s.show_count = 1; s.count_bright[3] = br;
    hk_draw_deck(b, &s, W, H);
}

int main(int argc, char **argv)
{
    HkBuf b;
    HkDeckAnim an;
    int view, i, lit = 0;
    float d;
    /* GO! itself, and the way it was: every pixel of it is the whole of GO!
     * and the street in the same parts, or it isn't */
    b = fresh(1); go(&b, 0.5f);
    if (b.fades != 1) fail("GO! doesn't fade as a piece");
    street(&s_a); by_plan(&s_a, &b, HK_FADE_LEVELS);
    b = fresh(0); go(&b, 1); street(&s_b); put(&s_b, &b, 0, b.n, 1);
    street(&s_c);
    for (i = 0; i < W * H; i++) {
        lit += fabsf(s_b.p[i].r - s_c.p[i].r) > 0.02f;
        s_b.p[i].r = (s_b.p[i].r + s_c.p[i].r) / 2; s_b.p[i].g = (s_b.p[i].g + s_c.p[i].g) / 2; s_b.p[i].b = (s_b.p[i].b + s_c.p[i].b) / 2;
    }
    if (lit < 3000) fail("GO! isn't there");
    if (apart(&s_a, &s_b) > 1.0f / 255) fail("GO! halfway isn't half of GO!");
    b = fresh(0); go(&b, 0.5f); street(&s_a); put(&s_a, &b, 0, b.n, 1);
    d = apart(&s_a, &s_b);
    if (d < 0.1f) fail("the plain way passes too: nothing is proved");
    printf("fade_whole: GO! halfway is half of GO!, all over; shape by shape it was up to %.0f of 255 out\n", d * 255);
    if (argc > 1 && !strcmp(argv[1], "go")) return 0;

    for (view = 0; view <= 14; view++) {
        memset(&an, 0, sizeof an);
        for (i = 0; i < 150; i++) {
            const float t = i * 0.113f;
            b = fresh(1); deck(&b, view, t, &an, 0.113f);
        }
    }
    for (view = 15; view <= HK_TESTS; view++)
        for (i = 0; i < 60; i++) {
            const float t = i < 30 ? i * 0.0173f : (i - 30) * 0.31f;
            HkPause p; HkBook bk; HkRack rk; HkBrief bf; HkGarage ga; HkSplit sp; HkRect at;
            const int page = hk_test_page(&p, view, t);
            b = fresh(1);
            if (view == HK_TESTS) { hk_test_split(&sp, t); sp.side[1].pickup_fade = 0.5f; hk_draw_split(&b, &sp, W, H); check(&b, "split screen", t); }
            if (page == 1) { hk_draw_loading(&b, t, W, H); check(&b, "loading", t); }
            if (page == 2) {
                hk_draw_pause(&b, &p, W, H, &at); check(&b, "the pause page", t);
                b = fresh(1); hk_draw_pause_map(&b, &p, W, H, &at); check(&b, "its map", t);
            }
            if (page == 3) { hk_test_book(&bk, t); hk_draw_book(&b, &bk, W, H); check(&b, "the notebook", t); }
            if (page == 4) {
                hk_test_rack(&rk, t); hk_draw_skaters(&b, &rk, W, H, &at); check(&b, "the skaters", t);
                b = fresh(1); hk_draw_skater_name(&b, &rk, W, H); check(&b, "a skater's name", t);
            }
            if (page == 5) {
                hk_test_brief(&bf, t); hk_draw_brief(&b, W, H, &at);
                b = fresh(1); hk_draw_brief_course(&b, &bf, W, H, &at); check(&b, "a course", t);
                b = fresh(1); hk_draw_brief_words(&b, &bf, W, H); check(&b, "a briefing", t);
            }
            if (page == 6) {
                hk_test_garage(&ga, i % HK_GARAGE_PAGES, t); hk_draw_garage(&b, &ga, W, H); check(&b, "the Garage", t);
                b = fresh(1); hk_draw_garage_list(&b, &ga, W, H); check(&b, "its list", t);
            }
        }
    for (i = 1; i < 12; i++) { b = fresh(1); hk_draw_skip(&b, "+", "HOLD TO SKIP", i / 12.0f, 1, i / 12.0f, W, H); check(&b, "the skip prompt", (float)i); }
    if (most_want != HK_FADE_LEVELS) fail("nothing fades inside a piece that does: the second level isn't tried");
    if (most_kept > 4) fail("too many copies in one picture for a phone");
    printf("fade_whole: %d of %d pictures had something fading, %.2f of 255 apart at the most; copies in one, at the most: %d\n",
           s_faded, s_seen, s_worst * 255, most_kept);
    return 0;
}
