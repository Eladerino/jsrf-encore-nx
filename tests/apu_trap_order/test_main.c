/* The 0.7.0 Garage freeze's order of events, replayed on a model of the
 * voice processor's lists, DirectSound's copy of them and its idle-voice
 * handler, with the real decision from src/apu/apu_trap_order.h on whether
 * a guest method waits for the front end's trap.
 *
 * The model, in this file's own words:
 * - The processor's list is a top handle and a next link per voice (0xFFFF
 *   ends it). VOICE_ON with no antecedent puts the voice at the top; with
 *   one, right after it. That is what fe_method does.
 * - DirectSound's copy is a list of clients, each with one or two voices.
 *   Activating a client writes its VOICE_ONs (last voice first) and puts the
 *   client into the copy at once: at the head, or after the antecedent.
 * - The idle handler takes a client out by the copy alone: the previous
 *   client's last voice (or the top, with none) gets the next client's first
 *   voice, and each of its own voices points at itself.
 * Each case checks the processor's list afterwards against the copy: no
 * loop, every voice the copy holds reachable, in the copy's order. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "apu_trap_order.h"

#define NONE 0xFFFFu
static unsigned top, nxt[256];
static int failures;
#define CHECK(c, what) do { if (c) printf("  ok   %s\n", what); \
    else { printf("  FAIL %s\n", what); failures++; } } while (0)

typedef struct Client { unsigned v[2]; int n; struct Client *prev, *next; int in; } Client;
static Client head = { {0}, 0, &head, &head, 1 };

/* The front end: guest methods, held or run per apu_method_waits. */
typedef struct { unsigned voice, ante; } Method;
static Method held[64];
static unsigned nheld;
static int trapped, queue_trapped;

static void voice_on(unsigned v, unsigned ante)
{
    if (ante == NONE) { nxt[v] = top; top = v; }
    else { nxt[v] = nxt[ante]; nxt[ante] = v; }
}
static void method(unsigned v, unsigned ante)
{
    if (apu_method_waits(trapped, nheld, queue_trapped)) { held[nheld].voice = v; held[nheld].ante = ante; nheld++; }
    else voice_on(v, ante);
}
static void untrap(void)
{
    unsigned i;
    trapped = 0;
    for (i = 0; i < nheld; i++) voice_on(held[i].voice, held[i].ante);
    nheld = 0;
}

/* DirectSound's side. */
static void activate(Client *c, Client *ante)
{
    int i;
    unsigned a = ante ? ante->v[ante->n - 1] : NONE;
    for (i = c->n - 1; i >= 0; i--) method(c->v[i], a);
    {   Client *after = ante ? ante : &head;
        c->prev = after; c->next = after->next;
        after->next->prev = c; after->next = c; c->in = 1; }
}
static void remove_idle(Client *c)
{
    int i;
    unsigned nv = c->next == &head ? NONE : c->next->v[0];
    if (c->prev == &head) top = nv;
    else nxt[c->prev->v[c->prev->n - 1]] = nv;
    for (i = 0; i < c->n; i++) nxt[c->v[i]] = c->v[i];
    c->prev->next = c->next; c->next->prev = c->prev; c->in = 0;
}

static void reset(void)
{
    top = NONE;
    memset(nxt, 0xFF, sizeof nxt);
    head.prev = head.next = &head;
    nheld = 0; trapped = 0;
}

/* The processor's walk against the copy. */
static int lists_agree(const char *label)
{
    unsigned seen[256] = { 0 }, h = top, order[256];
    int n = 0, loop = 0, ok = 1;
    Client *c;
    while (h != NONE && n < 256) {
        if (seen[h]) { loop = 1; break; }
        seen[h] = 1; order[n++] = h; h = nxt[h];
    }
    {   int k = 0, i;
        for (c = head.next; c != &head; c = c->next)
            for (i = 0; i < c->n; i++)
                if (k >= n || order[k++] != c->v[i]) ok = 0;
        if (k != n) ok = 0; }
    printf("  %s: walk", label);
    for (int i = 0; i < n; i++) printf(" %u", order[i]);
    printf("%s\n", loop ? " -> A LOOP" : "");
    return !loop && ok;
}

int main(void)
{
    const char *e = getenv("RECOMP_APU_QUEUE_TRAPPED");
    Client c5 = { {5}, 1 }, c3 = { {3}, 1 }, c10 = { {10, 11}, 2 }, c8 = { {8}, 1 };
    queue_trapped = e && *e && *e != '0';
    printf("apu_trap_order: RECOMP_APU_QUEUE_TRAPPED=%s\n", e ? e : "(unset)");

    /* The Garage: voice 5 at the top, a sound behind it. Voice 5 ends and
     * the processor traps with its idle report. Before the handler runs, the
     * game starts a sound (voices 10 and 11, no antecedent). Then the
     * handler takes 5 out, and the trap clears. */
    reset();
    activate(&c3, NULL); activate(&c5, NULL);              /* list: 5, 3 */
    trapped = 1;                                           /* idle report for 5 */
    activate(&c10, NULL);                                  /* VOICE_ON 11, 10 */
    remove_idle(&c5);                                      /* the handler */
    untrap();
    if (!queue_trapped)
        CHECK(lists_agree("garage"), "the started sound and the rest stay in the walk, in DirectSound's order");
    else
        CHECK(!lists_agree("garage"), "held through the trap, the list loops at the removed voice (the freeze)");

    /* The same with an antecedent: the new sound goes after voice 3. */
    reset();
    activate(&c3, NULL); activate(&c5, NULL);              /* 5, 3 */
    trapped = 1;
    activate(&c8, &c3);                                    /* after 3 */
    remove_idle(&c5);
    untrap();
    CHECK(lists_agree("antecedent"), "a sound started after another one comes out right either way");

    /* No trap: nothing changes from before. */
    reset();
    activate(&c3, NULL); activate(&c5, NULL);
    activate(&c10, NULL);
    remove_idle(&c5);
    CHECK(lists_agree("no trap"), "with no trap standing, the lists agree as before");

    /* A method already held keeps its place: nothing jumps the queue. */
    reset();
    nheld = 1; held[0].voice = 3; held[0].ante = NONE;     /* held from before */
    CHECK(apu_method_waits(0, nheld, 0) == 1, "a method waits behind one already held, trap or not");
    CHECK(apu_method_waits(1, 0, 0) == 0, "with nothing held, a method runs during a trap");
    CHECK(apu_method_waits(1, 0, 1) == 1, "unless RECOMP_APU_QUEUE_TRAPPED asks for the old way");
    CHECK(apu_method_waits(0, 0, 1) == 0, "and with no trap it runs either way");

    printf("apu_trap_order: %s\n", failures ? "FAILED" : "all passed");
    return failures ? 1 : 0;
}
