/* The drawing kit for the redrawn HUDs (Remade and Refined): every piece
 * built from flat triangles in code, so it scales to any render size and
 * costs one draw call (all of it untextured, it batches into a single ImGui
 * draw list command).
 *
 * The look follows the original's own language (black strips with bar
 * marks, keylined digits, square icon tiles, yellow for the player, cyan
 * for progress) with every shape and glyph drawn here from scratch: no
 * shape, glyph or texture comes from the game or from another project.
 * Where the game's own font is wanted later it is loaded at run time from
 * the player's disc, and this lettering stays as the fallback. The one
 * exception is the graffiti counter's marker, which stands for a thing
 * in the game: it is read at run time from the player's copy (below),
 * never shipped, and the kit's own plain ring is its fallback.
 *
 * Plain C with no deko3d or ImGui dependency, so the same code draws the
 * HUD in game (nv2a_dk_menu_imgui.cpp) and the host mockup
 * (tools/switch/hud_mockup.c). */
#ifndef DK_HUDKIT_H
#define DK_HUDKIT_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Colour is ImGui's packing (R in the low byte, A in the high byte), so a
 * vertex can go straight into an ImDrawList. */
typedef struct { float x, y; uint32_t col; } HkVert;

/* Triangles, three vertices each, written into caller-owned memory. A full
 * HUD stays under HK_MAX_VERTS (the busiest is near 61,000, a boost with
 * every piece up; under 65,536 for the backends that number vertices in 16
 * bits); past it, pieces are dropped (counted
 * in `dropped`), never written out of bounds. */
#define HK_MAX_VERTS 65532

/* A piece that fades does it as one picture: every shape in it is drawn
 * whole and the lot is then faded once, so the strokes, the round joints, the
 * outline and the shadow it is built from never show through each other
 * (Brandon's own catch, Dec 31, 2026: GO! as it came in). `whole` is set by a
 * renderer that can do that; what fades is then written down in `fade`, and
 * the vertices keep their own colours until hk_fade_plan says how to draw
 * them. Without it, or past HK_FADES of them, each vertex fades by itself. */
#define HK_FADES 40
#define HK_FADE_LEVELS 2                        /* a piece that fades inside one that does */
typedef struct { int n0, n1; float f; } HkFade;
typedef struct { HkVert *v; int n, cap, dropped, whole, fades; HkFade fade[HK_FADES]; } HkBuf;

/* The order to draw a buffer in. What is there already is kept aside (KEEP),
 * the piece is drawn over it as it stands (TRIS), and what was kept goes back
 * over it in part (BACK): piece * f + kept * (1 - f), the same as the whole
 * piece faded once, whatever in it overlaps and however see-through it is. A
 * KEEP serves every piece after it at its level until the next KEEP there, so
 * tiles side by side cost one. */
enum { HK_STEP_TRIS, HK_STEP_KEEP, HK_STEP_BACK };
typedef struct {
    int what, level;
    int at, n;                                  /* TRIS: these vertices, */
    float mul;                                  /* and what is left of their alpha; BACK: how strong */
    float x0, y0, x1, y1;                       /* KEEP, BACK: whole pixels, in the picture drawn to */
} HkStep;
#define HK_STEPS (HK_FADES * 4 + 2)
/* The steps for b in a picture w by h, for a renderer with room to keep so
 * many levels: past them, what fades does it shape by shape. In *want, how
 * many levels b has. */
int hk_fade_plan(const HkBuf *b, float w, float h, int levels, HkStep *step, int *want);

/* What to draw. Each show_ flag means "the game would show its own piece
 * now"; a piece with its flag off is not drawn at all. */
/* The Deck style's motion, kept between frames by whoever draws it (the
 * overlay in game, the mockup's clips). hk_deck_step moves it on by dt from
 * what the HUD shows now; a NULL HkState.anim draws the Deck still. */
/* What somebody is saying: a call, a character's speech bubble or a notice
 * (hk_draw_talk). The words are the page's whole, in capitals, and shown is
 * how many of its letters the game has typed. */
typedef struct {
    int   show;
    int   shown;
    int   button;               /* the game waits for a press */
    char  text[256];
    unsigned char marked[256];  /* the letters the game colours */
    char  who[24];              /* a call: who it is, "" not known */
} HkTalk;

/* A match's score boxes (hk_draw_scores): a side each, up to four. */
#define HK_SIDES 4
typedef struct {
    int   n;
    int   middle;               /* across the middle; 0: near the bottom */
    struct {
        char name[20];          /* "" not known */
        int  count;
        int  colour;            /* 0 yellow, 1 pink, 2 cyan, 3 red */
    } side[HK_SIDES];
} HkScores;

/* What is asked, and what the message box says (hk_draw_box). The numbers
 * are port/hud_box.h's ASK_ and MSG_. */
enum { HK_ASK_NONE, HK_ASK_READY, HK_ASK_RETRY, HK_ASK_CONTINUE, HK_ASK_AGAIN_GARAGE, HK_ASK_AGAIN_TITLE, HK_ASKS };
enum { HK_MSG_NONE, HK_MSG_LOADING, HK_MSG_SAVING, HK_MSG_LOADED, HK_MSG_SAVED, HK_MSG_CANT_LOAD, HK_MSG_CANT_SAVE,
       HK_MSG_NO_TAGS, HK_MSG_LOST, HK_MSG_LOST_START, HK_MSGS };

typedef struct {
    int   primed;
    float clock;            /* seconds since the first step */
    float reel;             /* the reels' turn, radians */
    float last_health;      /* health at the last step */
    float shown_health;     /* health as drawn: eases up after a heal */
    float heal_from, heal_age;
    float hit_age, hit_size;
    float boost_age;        /* since BOOST! was tagged */
    float can_age;          /* since a trick earned a can */
    unsigned trick_cans;    /* HkState's, at the last step */
    float lamp_age[4];      /* since each lamp filled */
    int   was_ready, lamps_lit;
    float soul_age;         /* since the soul piece last popped in */
    int   was_soul, soul_no;
    float tag_age;          /* since a tag was last done */
    int   tag_done;
    float banner_age;       /* since the centre banner's line last changed */
    char  banner_line[200]; /* the line the centre banner is showing */
    int   banner_cut;       /* the line going away cut the banner's hold short */
    float pickup_age;       /* since the pickup shown last changed or settled */
    int   was_pickup;       /* HkState's pickup at the last step, -1 none, +100 while spinning */
    float corner_away;      /* 0 the corner's strips in place, 1 slid out for a talk box */
    float strip_age;        /* since the mission strip's line was new: it slides in */
    char  strip_line[200];
    unsigned banner_serial; /* HkState's mission_serial the banner last slapped on for */
    float hold;             /* HkState's combo_hold as drawn */
    HkTalk call, bubble, news;      /* each as last shown, for its way out */
    float call_up, bubble_up;       /* 0 away, 1 there */
    float notice_age, notice_out;   /* since it came; 0 there, 1 gone */
    float press_age[4];             /* since each began to wait for a press; [3] the message box */
    HkScores scores;                /* as last shown, for their way out */
    float scores_up, scores_lift;   /* 0 away, 1 there; and 1 raised over the corner's strips */
    float count_age[HK_SIDES];      /* since each side's count last changed */
    int   ask, ask_pick;            /* what is asked, and the answer it is on, at the last step */
    float ask_age, pick_age;        /* since it came, and since the answer changed */
    int   msg;
    float msg_age;
    int   sprayed;          /* the other count as last shown, -1 none */
    float sprayed_age;      /* since it came or went up */
} HkDeckAnim;

typedef struct {
    int   show_health;
    float health;           /* 0..1 of this character's maximum */
    float health_trail;     /* 0..1, health a moment ago: drawn white above `health` */
    int   show_cans;
    int   cans, cans_cap;   /* cap 0: not known, one arrow per 10 cans held */
    int   item_known;       /* item is the game's item stat; 0: BOOST! counts cans instead */
    int   item;             /* -1 nothing, 0 a boost ready, 1-8 a pickup (whose slot stays the game's) */
    unsigned trick_cans;    /* goes up each time a trick earns a can: Deck flashes the count */
    int   boost_hold;       /* BOOST: HOLD drains cans one at a time: Deck shows them as one level, not lamps of ten */
    int   show_speed;
    float speed;            /* 0..1 */
    int   boosting;
    int   show_score;
    uint32_t score;
    int   show_combo;
    uint32_t combo_base, combo_mult, combo_accum, combo_total;
    float combo_fade;       /* the trio node's own fade: 1 while the combo runs, ramping down as it ends */
    float combo_hold;       /* what is left of a slide's hold on the combo, 1 to 0 (SHUFFLE: COMBO): Deck's tape is that much longer */
    int   combo_finished;   /* the combo has ended: the strip shows combo_total and fades with combo_fade */
    int   show_tricks;
    uint32_t tricks;
    int   show_name;
    char  name[64];         /* the current trick's name, resolved live from the game's own tables */
    float name_fade;        /* the name node's own alpha: 1 while it holds, falling as it leaves */
    float name_slide;       /* the name node's own slide: 0 as it starts in, 1 settled */
    int   show_tags;
    int   tags_done, tags_total;
    int   tags_left;        /* total - done: the Deck counter's headline */
    float tags_pulse;       /* seconds since a tag was done; <0 none */
    int   show_sprayed;     /* another count of things sprayed, as the police in a fight */
    int   sprayed, sprayed_total;
    float sprayed_in;       /* 0..1, the game's own fade */
    int   show_area;
    char  area[40];         /* upper case; the kit draws A-Z, 0-9 and a little punctuation */
    int   show_mission;
    char  mission[200];     /* the mission's line, upper case like area; long ones take two strips */
    unsigned mission_serial;    /* goes up each time the line is given anew: the centre banner shows once for each. 0: not known, the text alone decides */
    int   mission_typed;    /* letters of it the game has typed so far, 0: all of them. The strip types along */
    int   mission_centre;   /* also slap the line across the middle as it comes (deck_banner); 0: the corner strip is all there is */
    int   corner_busy;      /* a talk box is up, bottom left: the area and mission strips slide out of its way, and back after */
    int   show_race;        /* the race block replaces the score */
    int   race_pos, lap, laps;  /* laps 0: a race from a start to a finish */
    int   show_timer;
    float timer_s;
    int   show_count;       /* a race's countdown: 3, 2, 1, GO! */
    float count_bright[4];  /* how strongly each of the four shows, 0..1, the game's own */
    float count_grow[4];    /* how far each still has to shrink to its size, 1..0, the game's own */
    int   word;             /* HK_WORD_: the word at the end of a race or mission, or 0 */
    float word_in;          /* how far it is in, 0..1, the game's own; it falls as the word leaves */
    int   show_pickup;      /* the item slot holds a pickup, or spins through them */
    int   pickup;           /* HK_PICK_ */
    int   pickup_spin;
    float pickup_fade;      /* 0..1 */
    HkTalk call, bubble, news;  /* news: a notice, as when someone joins */
    char  press[12];        /* the button to press for them, as this pad names it */
    HkScores scores;        /* n 0: none */
    int   ask;              /* HK_ASK_ */
    int   ask_pick;         /* the answer it is on: 0 the first, 1 the second */
    int   msg;              /* HK_MSG_ */
    int   msg_port;         /* the controller it is about, 1 to 4, 0 not known */
    int   msg_button;       /* it waits for a press */
    int   call_picture;     /* there is a picture of who is calling: hk_draw_talk leaves it its place */
    int   show_soul;
    int   soul_no;
    float soul_out;         /* 0 while the soul popup holds, rising to 1 as it fades out */
    int   show_soul_live;   /* the live soul indicator's badge (port/soul_live.h) */
    float soul_live_red;    /* 0 on track, rising towards red as the challenge fails */
    float soul_live_alpha;  /* the badge's fade, 0..1 */
    float soul_live_scale;  /* the badge's size, 1 is its size */
    char  group;            /* thousands separator: ',' '.' or ' ' */
    char  rider[24];        /* the active rider's name for the Deck style's label; empty shows SIDE B */
    char  tape[128];        /* the track playing, for the Deck's label in place of the rider; empty keeps the rider */
    int   show_notice;      /* the protected-save notice is up (item 17) */
    char  notice[96];       /* its text; the kit draws A-Z, 0-9 and a little punctuation */
    const HkDeckAnim *anim; /* the Deck style's motion; NULL draws it still */
    float phone_x0, phone_x1;   /* the run the flip phone stands on along the bottom, in this frame's pixels; 0, 0 with it shut */
    float tags_aside, speed_aside;  /* how far left the Deck's tags and speed band have stepped for it (hk_deck_aside, eased) */
    unsigned deck_fx;       /* HK_FX_ bits: the Deck's speed and boost extras (the game sets all four) */
} HkState;

/* The full screens (hk_draw_loading, hk_draw_pause, hk_draw_book,
 * hk_draw_skaters, hk_draw_brief). A row of the pause page,
 * by the game's own number for it. */
enum { HK_PAUSE_SKATER, HK_PAUSE_SAVE, HK_PAUSE_NOTEBOOK, HK_PAUSE_BACK, HK_PAUSE_AGAIN, HK_PAUSE_KINDS };
#define HK_PAUSE_ROWS  4
#define HK_PAUSE_TAGS  96
#define HK_PAUSE_SOULS 32
#define HK_PAUSE_NAMES 24
typedef struct { float x, y; } HkSpot;  /* on the map's picture, 0..1 across it and down */
typedef struct {
    int   n, pick;                      /* rows, and the one picked */
    unsigned char row[HK_PAUSE_ROWS], on[HK_PAUSE_ROWS];
    char  line[256];                    /* what to do, "" for none */
    char  area[40];
    int   tags_done, tags_total;        /* total 0: not known */
    int   here;                         /* you, and the way you face (a unit's step on the screen) */
    HkSpot you, face;
    int   spots, souls, names;
    HkSpot spot[HK_PAUSE_TAGS], soul[HK_PAUSE_SOULS], at[HK_PAUSE_NAMES];
    char  name[HK_PAUSE_NAMES][32];     /* the places round the area, upper case */
    int   city, both;                   /* the city's map, not the area's; and there is another to change to */
    int   souls_all;                    /* the souls you hold, for the city's (-1 not known) */
    unsigned char seen[HK_PAUSE_NAMES]; /* of the city's places: 0 not been, 1 been, 2 you are there */
    float age, pick_age;                /* seconds since it came, and since the pick moved */
} HkPause;

/* Where a picture goes, in the frame. */
typedef struct { float x0, y0, x1, y1; } HkRect;

/* The GG notebook: an area's challenges. */
#define HK_BOOK_LINES 6
#define HK_BOOK_TEXT  72
typedef struct {
    int   n;
    char  text[HK_BOOK_LINES][HK_BOOK_TEXT];
    unsigned char done[HK_BOOK_LINES];
    char  area[40];
    float age;                          /* since this area's came */
} HkBook;

/* The skaters to change to, in the game's slots: four across. */
#define HK_RACK_SLOTS 24
typedef struct {
    const char *name[HK_RACK_SLOTS];    /* "" for one not met */
    unsigned char on[HK_RACK_SLOTS];    /* 0 not met, 1 can be picked, 2 is you now */
    int   pick, face;                   /* face: there is a picture of the picked one */
    float clock, pick_age;
} HkRack;

/* A mission's briefing: the area across a wall, and the course on it. */
#define HK_BRIEF_KINDS 13
#define HK_BRIEF_WAY   64
#define HK_BRIEF_MARKS 64
#define HK_BRIEF_NAMES 16
/* what is on it, by the game's own numbers for them */
enum { HK_MARK_TAG, HK_MARK_EXIT, HK_MARK_START, HK_MARK_LINE, HK_MARK_ARROW, HK_MARK_FLAG, HK_MARK_BALL, HK_MARK_PERSON,
       HK_MARK_POINT, HK_MARK_PLAYER, HK_MARK_STAR, HK_MARK_ENEMY, HK_MARKS };
typedef struct {
    int   kind, press;                  /* of mission; and it waits for A, or what you have in its place */
    char  key[12];
    char  line[256], area[40];
    int   ways, marks, names;
    HkSpot way[HK_BRIEF_WAY], at[HK_BRIEF_MARKS], name_at[HK_BRIEF_NAMES];
    unsigned char mark[HK_BRIEF_MARKS]; /* a line is two in a row */
    char  name[HK_BRIEF_NAMES][32];     /* the places round it, upper case */
    float clock, age, map_age;          /* since it came, and since the area's picture did, < 0 not yet */
} HkBrief;
const char *hk_mission_text(int kind);

/* The Garage's menu and its pages: the port's GARAGE_ numbers. */
enum { HK_GARAGE_MAIN, HK_GARAGE_SYSTEM, HK_GARAGE_SETTINGS, HK_GARAGE_LESSONS, HK_GARAGE_SONGS, HK_GARAGE_RUNS, HK_GARAGE_STAGES, HK_GARAGE_PAGES };
#define HK_GARAGE_LINES 30
#define HK_GARAGE_TEXT  64
#define HK_GARAGE_BEST  5
typedef struct {
    int   page, at[4];                  /* at: how many lines, the pick, the song that plays (-1 none), rumble on */
    float vol[2];                       /* the music and the effects, 0 to 1 */
    char  text[HK_GARAGE_LINES][HK_GARAGE_TEXT];
    unsigned char on[HK_GARAGE_LINES], done[HK_GARAGE_LINES];
    char  line[HK_GARAGE_TEXT], more[HK_GARAGE_TEXT];   /* what the pick is, or a song's maker; and the song that plays */
    char  best[HK_GARAGE_BEST][HK_GARAGE_TEXT];         /* a stage's: who|score|rank, "" for none */
    float clock, age, pick_age;
} HkGarage;

/* The words the game puts up around a race or a mission's end, and a
 * lesson's GO and OK. hk_word_text gives each one's lettering. */
enum { HK_WORD_NONE, HK_WORD_FINISH, HK_WORD_GAME_OVER, HK_WORD_GAME_SET, HK_WORD_YOU_LOSE,
       HK_WORD_CLEARED, HK_WORD_PERFECT, HK_WORD_TIME_OVER, HK_WORD_YOU_WIN, HK_WORD_TIME_UP,
       HK_WORD_COMPLETE, HK_WORD_FINAL_LAP, HK_WORD_1ST, HK_WORD_2ND, HK_WORD_3RD, HK_WORD_4TH,
       HK_WORD_GO, HK_WORD_OK, HK_WORDS };
const char *hk_word_text(int word);

/* The item slot's pictures, by the game's own numbers. 1 is only ever seen
 * going by in the spin; what it is has not been seen. */
enum { HK_PICK_BOOST, HK_PICK_UNKNOWN, HK_PICK_BOLT, HK_PICK_SKULL, HK_PICK_BOMB1, HK_PICK_BOMB2,
       HK_PICK_BOMB3, HK_PICK_TUBE, HK_PICK_CAN, HK_PICK_CANS, HK_PICK_BALL, HK_PICKS };

/* Lay the HUD out for a w x h frame and append it to b. Pieces sit at the
 * frame's own edges, so a widescreen frame puts them in its corners rather
 * than in the middle 4:3. Returns the vertices written. */
int hk_draw(HkBuf *b, const HkState *s, float w, float h);

/* The Refined style: the original's own pieces and places (health bar,
 * can and count, speed wedge, at the right) redrawn clean, upright and
 * flat. The race position and lap stay the game's in this style. */
int hk_draw_refined(HkBuf *b, const HkState *s, float w, float h);

/* The Deck style, Encore's own look: the health, cans and boosts as a
 * cassette deck top right (health sprayed along the tape between two
 * reels, the rider's name on the label, a tape counter and three boost
 * lamps, BOOST! tagged over the label once a boost is ready), and speed as
 * a band of sprayed paint bottom right. A graffiti soul found is a large
 * GET No. N in the middle on a cassette label like the deck's, and the
 * area's tags sit under the deck on a small plate of its own. Score,
 * the race timer, the place and lap block (in the score's place) and the
 * area are Remade's pieces. */
#define HK_FX_RAMP     1u   /* speed band shifts cyan, green, yellow with speed */
#define HK_FX_HOTTIP   2u   /* boosting: pink to a flickering white-hot tip */
#define HK_FX_STREAKS  4u   /* boosting: flecks of paint spatter up and back off the tip */
#define HK_FX_GLOW     8u   /* boosting: pink glow round the deck, reels blur */
int hk_draw_deck(HkBuf *b, const HkState *s, float w, float h);

/* Where the flip phone stands (phone_x0, phone_x1), the Deck keeps clear of
 * it. The area's name and the mission's line are drawn only where it leaves
 * them whole. The tags and the speed band are asked for here: how far left
 * each is to go to stand beside it, 0 when it is not in the way or there is
 * no room short of the middle, and then they lie over its edge. */
void hk_deck_aside(const HkState *s, float w, float h, float *tags, float *speed);

/* A name or label on masking tape in ink (the owner's pick over the black
 * leaning strip, Dec 24, 2026): area names, the mission line, menu
 * section heads, the frame counter, BACK and START. pointer adds a thin
 * cyan marker line along the tape's lower edge. Returns the tape's width. */
float hk_tape_label(HkBuf *b, const char *t, float x, float y, float size, float u, int seed, float ang,
                    int pointer);

/* ---- The graffiti counter's marker ---------------------------------------
 * The Deck tags tile draws the game's own graffiti marker (the turning
 * ring with the arrow-like G above each spot), read at run time from the
 * player's copy: its shape is never in this code. The marker models are
 * Misc file items 6 to 10, one per tag size; the game's own Misc load
 * (the ReadMisc wrapper in port/recomp_manual.c) hands each item's node
 * tree to hk_marker_load_guest while the file is still in memory, and
 * the kit keeps one validated copy per item. The tile draws the first
 * item that passes, in order. hk_marker_load takes the marker model's
 * meshes, already in host memory (the host tests' road in). Either road
 * validates the shape (finite, a round outline, 21..2000 triangles),
 * drops the model's thin axis (found from its own bounds, so the marker
 * is seen flat from the front), fits the ring's outer radius to 1 and
 * caches the triangles host-side. Any failure leaves that item empty
 * and the tile draws the kit's own plain ring instead. hk_marker_reset
 * runs at the head of every Misc load: the copies are per Misc load,
 * not per area (Misc is global; it is not reloaded on an area change).
 * The real items are two boxes that carry the marker as a picture, so
 * their outline fails; the wrapper then reads the item's part texture
 * through hk_marker_load_picture (below) and the picture's mask becomes
 * the item's copy instead. */
typedef struct {
    const float *verts;      /* vertex positions: 3 floats at the head of
                                each vertex, `stride` floats per vertex */
    int stride;
    uint32_t vcount;
    const uint16_t *indices; /* NULL: the vertices are in draw order */
    uint32_t icount;         /* index count, or vcount in draw order */
    int type;                /* the model buffer's own type (+0x18):
                                0 a triangle list, 1 a triangle strip */
} HkMarkerMesh;

int hk_marker_load(const HkMarkerMesh *meshes, int nmesh);

/* What one item's read found, for the [MARKER] line and the host tests:
 * counts only, never vertex data. fail is a static string when the load
 * fell back, NULL when the item is cached. */
typedef struct {
    int nodes;         /* nodes walked (the guest road) */
    int meshes;        /* meshes taken: triangle lists and strips */
    int tris;          /* triangles kept */
    int tris_list;     /* ... of them from triangle lists */
    int tris_strip;    /* ... of them from triangle strips */
    int tris_skipped;  /* triangles in meshes of the third kind, skipped */
    float ext[3];      /* the combined outline's extents */
    int thin;          /* the axis dropped as the model's depth */
    float round_pct;   /* the outline's roundness: 100 times the smaller
                          of its two kept extents over the larger */
    uint32_t hash;     /* a hash of the quantised projected outline:
                          equal hashes are the same shape */
    const char *fail;
} HkMarkerStats;

/* A guest-memory read: copies n bytes from guest address addr into dst,
 * returns 0 on success. Every pointer and count the walk meets is checked
 * before it is trusted, so a bad read only costs the fallback. */
typedef int (*HkMarkerRead)(void *ctx, uint32_t addr, void *dst, uint32_t n);

/* Walk one Misc item's node tree in guest memory: model is the item's
 * first node, item is its Misc number (6 to 10) and says which copy this
 * fills. Places each mesh at its own node's point (+0x20; not a matrix,
 * see dk_hudkit.c) and takes every
 * mesh's triangles in the mesh's own vertex stride. One [MARKER] line
 * is logged per item per Misc load. Returns 1 when the item validated
 * and is cached. stats, when given, takes the same counts the line
 * carries. */
int hk_marker_load_guest(HkMarkerRead read, void *ctx, uint32_t model,
                         int item, HkMarkerStats *stats);

/* What one picture read found, for its [MARKER] line and the host
 * tests: sizes and counts only, never texels. */
typedef struct {
    uint32_t key;      /* the texture record's key */
    uint32_t side;     /* the texture's side in texels */
    uint32_t flags;    /* its description's flags (format, compression) */
    int used_alpha;    /* 1: the mask is the alpha channel; 0: luminance */
    int coverage_pct;  /* the mask's share of the texture */
    int grid;          /* the cells a side the mask was cut to */
    int rects;         /* rectangles the mask became */
    int tris;
    uint32_t hash;     /* a hash of the cut mask: equal is the same shape */
    const char *fail;
} HkMarkerPicStats;

/* The marker as a picture: record is the guest address of the texture
 * record (key, description at +0x10, texels at +0x20) for one of the
 * item's part texture keys, read while the Misc file is in memory. Its
 * first level becomes a mask (alpha, or luminance where it has none),
 * then rectangles, then the item's cached triangles, fitted so the
 * mask's larger side spans the marker's diameter. One [MARKER] line per
 * call. Returns 1 when the item is cached; 0 leaves it empty. */
int hk_marker_load_picture(HkMarkerRead read, void *ctx, uint32_t record,
                           int item, HkMarkerPicStats *stats);

void hk_marker_reset(void);  /* forget the marker (a new Misc load reloads it) */
int hk_marker_ok(void);      /* 1 when a validated marker is published */
/* The published marker's triangles (x, y in -1..1, y up) and their
 * count, 0 when none is published: for the host tests. */
int hk_marker_tris(const float (**tris)[3][2]);

/* Move the Deck's motion on by dt seconds from what s shows now: the reels
 * turn with speed, a heal sprays on, a hit jolts the deck, a filled lamp
 * flashes and BOOST! pops in. Call once a frame before hk_draw_deck, with
 * s->anim pointing at a. */
void hk_deck_step(HkDeckAnim *a, const HkState *s, float dt);

/* The cutscene skip's prompt, bottom right of a w x h frame, in the Deck's
 * dress: a small plate with the button as a cap (key: "+"), what it does
 * (verb, the kit's capitals), and with bar set a track the hold sprays
 * along, fill 0..1. alpha 0..1 fades the whole of it; at 0 nothing is
 * drawn. Returns the vertices written. */
/* The calls, speech bubbles and notices, over everything else and so in a
 * buffer of their own (HK_TALK_VERTS of it is enough). face, when given, is
 * where a call's picture goes: a square of side s at x, y, or s 0 for none. */
#define HK_TALK_VERTS 32766
typedef struct { float x, y, s; } HkFace;
int hk_draw_talk(HkBuf *b, const HkState *s, float w, float h, HkFace *face);

/* Now Loading: the whole frame dark, and a small tape turning in its corner.
 * It says that the game is at work, not how far it is: nothing tells. */
int hk_draw_loading(HkBuf *b, float clock, float w, float h);

/* The pause page: a wall of its own, the choices, the line and the map's
 * plate, with *map where the map's picture goes (its sides as
 * PH_MAP_PAUSE_W to PH_MAP_PAUSE_H, all of it to be seen). Then, over that
 * picture, what is on the map and the area's name. A buffer each, or one
 * after the other in one: HK_PAGE_VERTS of it is enough for either. */
#define HK_PAGE_VERTS 60000
int hk_draw_pause(HkBuf *b, const HkPause *p, float w, float h, HkRect *map);
int hk_draw_pause_map(HkBuf *b, const HkPause *p, float w, float h, const HkRect *map);
int hk_draw_book(HkBuf *b, const HkBook *k, float w, float h);
int hk_draw_garage(HkBuf *b, const HkGarage *g, float w, float h);         /* the wall and what is beside the list, */
int hk_draw_garage_list(HkBuf *b, const HkGarage *g, float w, float h);    /* then the list, a buffer each as well */
/* The briefing the same way: the wall, with *map where the area's picture goes
 * (its sides as PH_MAP_WALL_W to _H), then the course and all that is on it,
 * and then the words. */
int hk_draw_brief(HkBuf *b, float w, float h, HkRect *map);
int hk_draw_brief_course(HkBuf *b, const HkBrief *k, float w, float h, const HkRect *map);
int hk_draw_brief_words(HkBuf *b, const HkBrief *k, float w, float h);
/* *face is where the picked skater's picture goes, in a tape's window; what
 * goes over it comes from the second. */
int hk_draw_skaters(HkBuf *b, const HkRack *k, float w, float h, HkRect *face);
int hk_draw_skater_name(HkBuf *b, const HkRack *k, float w, float h);

/* A match's scores, a small deck each. Into a buffer of their own, as the
 * talk is. Returns the vertex count. */
int hk_draw_scores(HkBuf *b, const HkState *s, float w, float h);

/* Split screen's shared cassette (hk_draw_split): what is up of each player's,
 * and the line of how far each has got. */
#define HK_SPLIT_SIDES 4
typedef struct {
    int boost, cans, score, item, place, lap;   /* which of these are up */
    char name[16];                              /* "" goes by the number */
    float health, health_trail;                 /* 0 to 1; the trail is what a hit has just taken */
    int can;
    uint32_t points;
    int pickup;                                 /* HK_PICK_* */
    float pickup_fade;
    int nth, lap_now, laps;
} HkSplitSide;
typedef struct {
    int n;                                      /* 2 to 4 */
    int stacked;                                /* two, one above the other (SPLIT SCREEN LAYOUT) */
    HkSplitSide side[HK_SPLIT_SIDES];
    int line;
    int kind[HK_SPLIT_SIDES];                   /* whose spot: 0 none, 1 to 4 a player, 5 and 6 the game's own */
    float at[HK_SPLIT_SIDES], ball;             /* 0 to 1; the ball's below 0 for none */
} HkSplit;
/* One slim cassette on the line between the players: at the bottom with two
 * side by side, along the middle with two stacked, in the middle with three or
 * four. Into a buffer of its
 * own, HK_SPLIT_VERTS at the most. Returns the vertex count. */
#define HK_SPLIT_VERTS 40000
int hk_draw_split(HkBuf *b, const HkSplit *s, float w, float h);

/* What the game has stopped to ask, and its message box, over everything.
 * *asked and *said are set to 1 for each that was drawn whole: whoever draws
 * the overlay tells the port of it, which otherwise gives the game's back.
 * Returns the vertex count. */
int hk_draw_box(HkBuf *b, const HkState *s, float w, float h, int *asked, int *said);

int hk_draw_skip(HkBuf *b, const char *key, const char *verb, float fill, int bar, float alpha,
                 float w, float h);

/* A sheet of the kit's lettering and icons at large size, for judging the
 * shapes (the host mockup only; nothing in game calls it). */
int hk_draw_specimen(HkBuf *b, float w, float h);

/* ---- The drawing primitives, exported for the achievements card -----
 * port/ach_card.c draws the inlay card with this kit. The primitives
 * used to be static here, with the card including dk_hudkit.c to reach
 * them; they were approved for export instead (Handoffs row 955), so
 * the card links against the kit's own object. The colour words and
 * the RGBA packer move here with them: the card spells its plates in
 * the kit's colours.
 *
 * Shared-state note: text() and text_width() read the kit's lean and
 * track state. That state is only ever changed inside the Refined
 * entry points, which restore it (lean, track 0) before returning,
 * and drawing is sequential on one thread, so a caller between frames
 * always sees the resting state. */
#define RGBA(r, g, b, a) ((uint32_t)(r) | (uint32_t)(g) << 8 | (uint32_t)(b) << 16 | (uint32_t)(a) << 24)
#define C_INK      RGBA(12, 12, 18, 255)
#define C_SHADOW   RGBA(0, 0, 0, 110)
#define C_EMPTY    RGBA(58, 60, 70, 235)
#define C_DIM      RGBA(96, 98, 108, 255)
#define C_WHITE    RGBA(248, 248, 242, 255)
#define C_YEL_T    RGBA(255, 230, 70, 255)
#define C_YEL_B    RGBA(246, 172, 0, 255)
#define C_PLATE    RGBA(18, 18, 26, 238)
#define C_WINDOW   RGBA(10, 10, 15, 255)
#define C_RIM      RGBA(44, 45, 56, 255)
#define C_PRIMER   RGBA(46, 47, 58, 255)
#define C_LAMP     RGBA(30, 31, 40, 255)
#define C_SOFT     RGBA(200, 200, 208, 255)

uint32_t mix(uint32_t a, uint32_t c, float t);
void hk_quad(HkBuf *b, const float p[8], uint32_t ct, uint32_t cb);
void rect(HkBuf *b, float x0, float y0, float x1, float y1, uint32_t ct, uint32_t cb);
void round_rect(HkBuf *b, float x0, float y0, float x1, float y1, float r, uint32_t c);
void disc(HkBuf *b, float cx, float cy, float rx, float ry, uint32_t ct, uint32_t cb);
void stroke(HkBuf *b, float x0, float y0, float x1, float y1, float t, uint32_t c);
/* Encore's one paint drip, growing out of the edge at (x, y); see dk_hudkit.c. */
void hk_drip(HkBuf *b, float x, float y, float len, float w, float g, uint32_t ct, uint32_t cb);
void joint(HkBuf *b, float x, float y, float t, uint32_t c);
void reel(HkBuf *b, float cx, float cy, float r, float u, float ang, int blur);
void spray_fill(HkBuf *b, float x0, float x1, float ta, float tb, float bot, float xe, float u, int seed, uint32_t ct, uint32_t cb, int mist);
float text(HkBuf *b, const char *s, float x, float y, float size, uint32_t c);
float text_width(const char *s, float size);
float label(HkBuf *b, const char *s, float x, float y, float size, uint32_t c);
void rotate_since(HkBuf *b, int n0, float cx, float cy, float ang);

#ifdef __cplusplus
}
#endif
#endif
