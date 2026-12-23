/* The plain menus' side fill and the moving rectangles
 * (port/widescreen_menus.c), driven on synthetic guest memory: the fill's
 * conditions (class, pass, state, flags), and the slider finder on a
 * model built by hand -- a band of two sliding nodes, a chain of them,
 * and a lone sliding node (a knob, left alone). The marks are recorded
 * by the ws_inject_mark stub below, in stream order. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "widescreen_menus.h"

static uint8_t mem[0x100000];
#define TOP ((uint32_t)sizeof mem)

static void put32(uint32_t va, uint32_t v) { memcpy(mem + va, &v, 4); }
static void put16(uint32_t va, uint16_t v) { memcpy(mem + va, &v, 2); }
static void putf(uint32_t va, float f) { memcpy(mem + va, &f, 4); }

/* The marks, as ws_inject_mark (port/recomp_manual.c) would write them. */
static struct { unsigned piece; int side; unsigned flags; } s_marks[64];
static unsigned s_n_marks;
int ws_inject_mark(unsigned piece, int side, unsigned flags)
{
    if (s_n_marks < sizeof s_marks / sizeof s_marks[0]) {
        s_marks[s_n_marks].piece = piece;
        s_marks[s_n_marks].side = side;
        s_marks[s_n_marks].flags = flags;
    }
    s_n_marks++;
    return 2;
}

static int failures;
#define CHECK(cond) do { \
    if (!(cond)) { printf("wide_plain: FAIL line %d: %s\n", __LINE__, #cond); failures++; } \
} while (0)

static void reset_marks(void) { s_n_marks = 0; }

static void fill_cases(void)
{
    const uint32_t self = 0x2000;

    /* Save and load: the frame's FILL mark, then its tan strip hidden
     * (the strip's width travels as the STRIP mark's piece). */
    put32(self, 0x001D8CD0u);
    reset_marks();
    CHECK(widescreen_menus_fill(mem, WIDE_PLAIN_SAVE, self, 0, 1) == 1);
    CHECK(s_n_marks == 2);
    CHECK(s_marks[0].piece == WIDE_MENU_PIECE_FILL(WIDE_PLAIN_SAVE)
          && s_marks[0].side == NV2A_WIDE_HUD_FILL);
    CHECK(s_marks[1].piece == WIDE_MENU_STRIP && s_marks[1].side == NV2A_WIDE_HUD_STRIP);
    widescreen_menus_fill_end(1);

    /* An object of another class isn't marked. */
    put32(self, 0x001D0000u);
    reset_marks();
    CHECK(widescreen_menus_fill(mem, WIDE_PLAIN_SAVE, self, 0, 1) == 0);
    CHECK(s_n_marks == 0);

    /* Nor is anything when the menus are off. */
    put32(self, 0x001D8CD0u);
    reset_marks();
    CHECK(widescreen_menus_fill(mem, WIDE_PLAIN_SAVE, self, 0, 0) == 0);
    CHECK(s_n_marks == 0);

    /* The graffiti menu: pass 9, in its states 4 and 8 only, and its
     * strip runs to 121. */
    put32(self, 0x001DA300u);
    put32(self + WIDE_GRAFFITI_STATE, 4);
    reset_marks();
    CHECK(widescreen_menus_fill(mem, WIDE_PLAIN_GRAFFITI, self, 9, 1) == 1);
    CHECK(s_n_marks == 2 && s_marks[1].piece == WIDE_MENU_STRIP_GRAFFITI);
    widescreen_menus_fill_end(1);
    put32(self + WIDE_GRAFFITI_STATE, 8);
    CHECK(widescreen_menus_fill(mem, WIDE_PLAIN_GRAFFITI, self, 9, 1) == 1);
    widescreen_menus_fill_end(1);
    put32(self + WIDE_GRAFFITI_STATE, 5);
    reset_marks();
    CHECK(widescreen_menus_fill(mem, WIDE_PLAIN_GRAFFITI, self, 9, 1) == 0);
    CHECK(s_n_marks == 0);
    CHECK(widescreen_menus_fill(mem, WIDE_PLAIN_GRAFFITI, self, 8, 1) == 0);

    /* The loading screen: shown (+0x98 is 1) and not hidden. */
    put32(self, 0x001CB0A8u);
    put32(self + WIDE_LOADING_SHOWN, 1);
    mem[self + WIDE_LOADING_FLAGS] = 0;
    reset_marks();
    CHECK(widescreen_menus_fill(mem, WIDE_PLAIN_LOADING, self, 0, 1) == 1);
    CHECK(s_n_marks == 1);   /* no strip on the loading screen */
    widescreen_menus_fill_end(1);
    mem[self + WIDE_LOADING_FLAGS] = WIDE_LOADING_HIDDEN;
    CHECK(widescreen_menus_fill(mem, WIDE_PLAIN_LOADING, self, 0, 1) == 0);
    mem[self + WIDE_LOADING_FLAGS] = 0;
    put32(self + WIDE_LOADING_SHOWN, 0);
    CHECK(widescreen_menus_fill(mem, WIDE_PLAIN_LOADING, self, 0, 1) == 0);

    /* Held under a message box: the held flag set, the hidden clear. */
    mem[self + WIDE_LOADING_FLAGS] = WIDE_LOADING_HELD;
    CHECK(widescreen_menus_fill(mem, WIDE_PLAIN_LOADING_HELD, self, 0, 1) == 1);
    widescreen_menus_fill_end(1);
    mem[self + WIDE_LOADING_FLAGS] = WIDE_LOADING_HELD | WIDE_LOADING_HIDDEN;
    CHECK(widescreen_menus_fill(mem, WIDE_PLAIN_LOADING_HELD, self, 0, 1) == 0);
    mem[self + WIDE_LOADING_FLAGS] = 0;
    CHECK(widescreen_menus_fill(mem, WIDE_PLAIN_LOADING_HELD, self, 0, 1) == 0);

    /* VS setup: no strip either. */
    put32(self, 0x001CCA80u);
    reset_marks();
    CHECK(widescreen_menus_fill(mem, WIDE_PLAIN_VS, self, 0, 1) == 1);
    CHECK(s_n_marks == 1 && s_marks[0].side == NV2A_WIDE_HUD_FILL);
    widescreen_menus_fill_end(1);
}

/* A model object at model: its nodes (node_count of them, WIDE_NODE_SIZE
 * apart from nodes) and its animation at anim, frames frames, one track
 * a node in the walk's order. The caller fills the nodes and tracks. */
static void model_head(uint32_t model, uint32_t nodes, uint32_t node_count,
                       uint32_t anim, uint32_t tracks, int frames)
{
    put32(model + WIDE_MODEL_NODES, nodes);
    put32(model + WIDE_MODEL_NODE_COUNT, node_count);
    put16(anim + WIDE_ANIM_FRAMES, (uint16_t)frames);
    put32(anim + WIDE_ANIM_TRACKS, tracks);
}

static void node(uint32_t at, uint32_t mesh, uint32_t child, uint32_t sibling)
{
    put32(at + WIDE_NODE_MESH, mesh);
    put32(at + WIDE_NODE_CHILD, child);
    put32(at + WIDE_NODE_SIBLING, sibling);
}

static void track_slide(uint32_t at, uint32_t keys, float x0, float x1)
{
    int f;
    mem[at] = 0x01;   /* the translation keyed, nothing else */
    put32(at + WIDE_TRACK_MOVE, keys);
    for (f = 0; f < 4; f++) {
        putf(keys + 12u * (uint32_t)f + 0, x0 + (x1 - x0) * (float)f / 3.0f);
        putf(keys + 12u * (uint32_t)f + 4, 5.0f);
        putf(keys + 12u * (uint32_t)f + 8, 7.0f);
    }
}

static void slider_cases(void)
{
    const uint32_t self = 0x2000, model = 0x10000, anim = 0x20000;
    const uint32_t nodes = 0x11000, tracks = 0x21000;
    unsigned piece = 0;

    /* No plain menu drawing: nothing is found. */
    CHECK(widescreen_menus_sliders_begin(mem, TOP, model, anim) == 0);

    /* The music menu's rectangles stay as drawn (its table entry says
     * so): a fill of it doesn't arm the finder. */
    put32(self, 0x001D8F88u);
    CHECK(widescreen_menus_fill(mem, WIDE_PLAIN_MUSIC, self, 0, 1) == 1);
    CHECK(widescreen_menus_sliders_begin(mem, TOP, model, anim) == 0);
    widescreen_menus_fill_end(1);

    /* A band: a still root carrying two sliding nodes, the second
     * carried by the first (a chain of two arrows). */
    model_head(model, nodes, 3, anim, tracks, 4);
    node(nodes + 0 * WIDE_NODE_SIZE, 0, nodes + 1 * WIDE_NODE_SIZE, 0);
    node(nodes + 1 * WIDE_NODE_SIZE, 0x9000, nodes + 2 * WIDE_NODE_SIZE, 0);
    node(nodes + 2 * WIDE_NODE_SIZE, 0x9000, 0, 0);
    mem[tracks + 0 * WIDE_TRACK_SIZE] = 0;
    track_slide(tracks + 1 * WIDE_TRACK_SIZE, 0x22000, 0.0f, 30.0f);
    track_slide(tracks + 2 * WIDE_TRACK_SIZE, 0x22100, 100.0f, 70.0f);

    put32(self, 0x001D8CD0u);
    CHECK(widescreen_menus_fill(mem, WIDE_PLAIN_SAVE, self, 0, 1) == 1);
    CHECK(widescreen_menus_sliders_begin(mem, TOP, model, anim) == 1);
    CHECK(widescreen_menus_slider(model, nodes + 1 * WIDE_NODE_SIZE, 0x0005BD80u, &piece)
          == NV2A_WIDE_HUD_OVER);
    CHECK(piece == WIDE_MENU_PIECE_SLIDERS);
    CHECK(widescreen_menus_slider(model, nodes + 2 * WIDE_NODE_SIZE, 0x0005BD80u, &piece)
          == NV2A_WIDE_HUD_OVER);
    /* The still root isn't stretched, nor is another model's node. */
    CHECK(widescreen_menus_slider(model, nodes, 0x0005BD80u, &piece) == NV2A_WIDE_HUD_NONE);
    CHECK(widescreen_menus_slider(0x30000, nodes + 1 * WIDE_NODE_SIZE, 0x0005BD80u, &piece)
          == NV2A_WIDE_HUD_NONE);
    /* No anchor here (the chain's carrier is the model's first node):
     * the mark's flags are 0. */
    CHECK(widescreen_menus_mark_flags(WIDE_MENU_PIECE_SLIDERS, NV2A_WIDE_HUD_OVER) == 0);
    widescreen_menus_sliders_end(1);
    widescreen_menus_fill_end(1);

    /* One sliding node alone is a knob or a cursor: left as drawn. */
    model_head(0x30000, 0x31000, 2, 0x40000, 0x41000, 4);
    node(0x31000, 0, 0x31000 + WIDE_NODE_SIZE, 0);
    node(0x31000 + WIDE_NODE_SIZE, 0x9000, 0, 0);
    mem[0x41000] = 0;
    track_slide(0x41000 + WIDE_TRACK_SIZE, 0x42000, 0.0f, 30.0f);
    CHECK(widescreen_menus_fill(mem, WIDE_PLAIN_SAVE, self, 0, 1) == 1);
    CHECK(widescreen_menus_sliders_begin(mem, TOP, 0x30000, 0x40000) == 0);
    widescreen_menus_fill_end(1);

    /* A model that doesn't read as one (a wild nodes pointer) has none. */
    model_head(0x30000, 0x0F0000, 2, 0x40000, 0x41000, 4);
    CHECK(widescreen_menus_fill(mem, WIDE_PLAIN_SAVE, self, 0, 1) == 1);
    CHECK(widescreen_menus_sliders_begin(mem, TOP, 0x30000, 0x40000) == 0);
    widescreen_menus_fill_end(1);
}

int main(void)
{
    memset(mem, 0, sizeof mem);
    fill_cases();
    slider_cases();
    if (failures) {
        printf("wide_plain: %d failures\n", failures);
        return 1;
    }
    printf("wide_plain: all cases pass\n");
    return 0;
}
