/* hud_talk.h -- what a talk box says, for the Deck's own calls, speech
 * bubbles and notices (port/recomp_manual.c, "Calls, speech bubbles and
 * notices"). Pure, for tests/hud_talk.
 *
 * The game keeps a talk's words as pages of text with marks in them: $n a
 * new line, $c and a digit a colour (1 the plain one), $x, $y and others
 * with a number a place or a pace. As it types a page it wraps a long line
 * itself, with a $n and the next line's $x where the page has a space. What
 * each mark is, where a box keeps its fields, and which picture is whose
 * come from ReJet's notes and source (NOTICE); the code is written here. */
#ifndef JSRF_HUD_TALK_H
#define JSRF_HUD_TALK_H

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#define TALK_TEXT 256

/* The bubble's node (0xFDCD0), a call's or a character's. Its fields past
 * +0x48 and its words' past +0x170 sit four bytes lower than on the PAL
 * disc the notes are of. */
#define TALK_FIRST   0x28u      /* any node: its first child, */
#define TALK_NEXT    0x30u      /* the next beside it, */
#define TALK_PARENT  0x24u      /* and what holds it */
#define TALK_BUTTON  0x78u      /* the button to press, 0 while there is none to */
#define TALK_KIND    0x7Cu      /* 0 a call, 1 a character's speech bubble */
#define TALK_SPEAKER 0x8Cu      /* whose picture */
#define TALK_NEED    0x90u
/* Its words, a window of the text box's draw (0xF8130): */
#define TALK_PAGES   0x50u      /* its pages, */
#define TALK_COUNT   0x158u     /* how many, */
#define TALK_PAGE    0x15Cu     /* and the one it is on */
#define TALK_TYPED   0x54u
#define TALK_STATE   0x170u     /* 1 about to start a page, 2 typing, 4 done, 6 a question, 7 closing */
#define TALK_FADE    0x19Cu     /* 0..255, as it closes */
#define TALK_PRESS   0x1A0u     /* it waits for the button between pages */
#define TALK_WORDS_NEED 0x1A4u
#define TALK_PAGE_SIZE  0x114u
#define TALK_PAGE_KIND  0x100u  /* 1: the page asks something; */
#define TALK_PAGE_WHOSE 2u      /* or has no words: it names the page for each skater to go on to */
#define TALK_PAGES_MAX  64u
#define TALK_FACE    0x44u      /* the portrait's node (0xFFA80): whose picture */
#define TALK_FACE_SIGN 0x48u    /* the signs that turn beside it, a model of their own, which it draws after the face: 0 for none */
#define TALK_FACE_NEED 0x4Cu

/* A mission's spoken call (0xFB380), a class of its own over the other calls',
 * which has the same window of words and portrait under it. */
#define SPOKEN_STATE     0x94u      /* 2 to 5 while it is up: its window is made at the end of 2 */
#define SPOKEN_UP        2u
#define SPOKEN_UP_LAST   5u
#define SPOKEN_TEXT_AT   0xB4u      /* what it says, 0 for one with only a sound */
#define SPOKEN_NEED      0xB8u

/* The same call once the story is over (0xFA580): one line running along the
 * bottom, with no window or portrait under it. The state is where a spoken
 * call has it. */
#define RADIO_TEXT_AT    0xB8u
#define RADIO_NEED       0xBCu
#define RADIO_PACE       30.0       /* letters a second, on ours */
#define TALK_DJ          19u        /* whose picture: these are always DJ K's */

/* A line of words that runs by (0x115F40): where its words are. */
#define RUN_LINE_WORDS   0x44u
#define RUN_LINE_NEED    0x48u
#define RUN_LINE_TEXT    640

enum { TALK_CALL, TALK_BUBBLE, TALK_NOTICE, TALK_KINDS };

/* The two-byte punctuation the words use, as the plain letter for it; 0 for
 * one there is none for. The three full stops in one are '\1'. */
static inline int talk_wide(uint8_t low)
{
    switch (low) {
    case 0x40: return ' ';
    case 0x41: case 0x43: return ',';
    case 0x42: case 0x44: return '.';
    case 0x46: return ':';
    case 0x47: return ';';
    case 0x48: return '?';
    case 0x49: return '!';
    case 0x5C: case 0x5D: case 0x7C: return '-';
    case 0x5E: return '/';
    case 0x63: return 1;
    case 0x65: case 0x66: return '\'';
    case 0x67: case 0x68: return '"';
    case 0x69: return '(';
    case 0x6A: return ')';
    default: return 0;
    }
}

/* One the Deck's lettering has. */
static inline int talk_letter_ok(int c)
{
    return (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || (c && strchr(".,!?'\":;-/()&+%", c) != NULL);
}

/* The rest of the game's own font, all of it ASCII and Latin-1 and none of it
 * a button's picture, as the Deck's letters for it: "" for an ornament, which
 * is no word. */
static inline const char *talk_latin(int c)
{
    static const char *const high[32] = {
        "A", "A", "A", "A", "A", "A", "AE", "C", "E", "E", "E", "E", "I", "I", "I", "I",
        "D", "N", "O", "O", "O", "O", "O", "", "O", "U", "U", "U", "U", "Y", "", "SS"
    };
    if (c >= 0xC0) return c == 0xFF ? "Y" : c == 0xDF ? "SS" : high[(c - 0xC0) & 31];
    switch (c) {
    case '#': return "NO.";
    case '$': return "S";
    case '@': return "AT";
    case '<': case '[': case '{': return "(";
    case '>': case ']': case '}': return ")";
    case '=': case '_': case '~': case 0xAD: return "-";
    case '`': case '^': case 0xB4: return "'";
    case '\\': case '|': return "/";
    case 0xAB: case 0xBB: return "\"";
    default: return "";
    }
}

/* src's words in capitals, its marks dropped, each run of spaces and line
 * breaks one space, none at the ends. marked, when given, says which letters
 * the game colours. How many letters, or -1 for words that aren't in Latin
 * letters: the box then stays the game's. *odd, when given, is what that was.
 * Nothing else is refused: one letter without its like in the Deck's had a
 * whole talk go back to the game, though every page but that one could be
 * read (two calls in Rokkaku-dai, Jan 1, 2027). A mark or a letter cut short
 * at the end is one still being typed, and is left off. */
static inline int talk_text(const uint8_t *src, char *out, uint8_t *marked, size_t cap, int *odd)
{
    size_t n = 0;
    int gap = 0, mark = 0;
    if (odd) *odd = 0;
    if (out && cap) out[0] = 0;
    while (*src) {
        char one[4] = { 0, 0, 0, 0 };
        const char *as = one;
        int c = *src++;
        if (c == '$' && *src != '$') {
            int most;
            c = *src;
            if (!c) break;
            src++;
            /* how many digits go with it, as the game's own reading of them has it */
            most = c == 'x' ? 3 : c == 'o' || c == 'g' ? 2 : c == 'c' || c == 'f' || c == 'm' || c == 'h' ? 1 : c == 'y' ? 3 : 0;
            if (c == 'n' || c == 'r') gap = 1;
            if (c == 'c' && *src >= '0' && *src <= '9') mark = *src != '1';
            while (most-- && *src >= '0' && *src <= '9') src++;
            continue;
        }
        if (c == '$') src++;                                    /* "$$" is one */
        if (c >= 0x80 && c < 0xA0) {                            /* two bytes */
            const int low = *src;
            if (!low) break;
            if (c == 0x81) {
                c = talk_wide((uint8_t)low);
                if (c == 1) { as = "..."; c = '.'; }
                else if (!c) { src++; continue; }               /* a star or a note: an ornament */
            } else if (c == 0x82 && low >= 0x4F && low <= 0x58) c = '0' + (low - 0x4F);
            else if (c == 0x82 && low >= 0x60 && low <= 0x79) c = 'A' + (low - 0x60);
            else if (c == 0x82 && low >= 0x81 && low <= 0x9A) c = 'A' + (low - 0x81);
            else { if (odd) *odd = c << 8 | low; return -1; }
            src++;
        }
        if (c <= ' ' || c == 0xA0) { gap = 1; continue; }
        if (c >= 'a' && c <= 'z') c -= 32;
        if (as == one) {
            if (talk_letter_ok(c)) one[0] = (char)c;
            else as = talk_latin(c);
        }
        if (!*as) continue;
        if (n + 5 >= cap) return -1;
        if (gap && n) {
            if (out) out[n] = ' ';
            if (marked) marked[n] = marked[n - 1] && mark;  /* between two marked words */
            n++;
        }
        gap = 0;
        for (; *as; as++) {
            if (out) out[n] = *as;
            if (marked) marked[n] = (uint8_t)mark;
            n++;
        }
    }
    if (out && cap) out[n] = 0;
    return (int)n;
}

/* Who is calling, by the number of their picture; "" for one without a name
 * (the game's own blanks among them). */
static inline const char *talk_who(uint32_t picture)
{
    static const char *const name[] = {
        "BEAT", "GUM", "CORN", "COMBO", "BOOGIE", "GARAM", "RHYTH", "CUBE", "YOYO", "SODA", "CLUTCH", "JAZZ",
        "POISON JAM", "RAPID 99", "IMMORTALS", "NOISE TANKS", "DOOM RIDERS", "LOVE SHOCKERS", "POTTS",
        "DJ PROFESSOR K", "ROKKAKU POLICE", "ROKKAKU POLICE", "ROKKAKU POLICE", "", "HAYASHI", "GUM", "CORN",
        "", "", "ROKKAKU OFFICER", "ROKKAKU COMMANDER", "", "YOYO", "", "ZERO BEAT", "ROBOY", "", "",
        "ROKKAKU POLICE", "NT-3000", "GOUJI ROKKAKU", "A.KU.MU", "GOLDEN RHINOS"
    };
    return picture < sizeof name / sizeof name[0] ? name[picture] : "";
}

/* What to do with a talk's window in this state. before is what was decided
 * for the same box a moment ago, -1 nothing yet. */
enum { TALK_GAMES, TALK_KEEP, TALK_READ };
static inline int talk_step(uint32_t state, int asks, int before)
{
    if (asks || state == 6u) return TALK_GAMES;     /* a question's answers are the game's to show */
    if (state >= 1u && state <= 4u) return TALK_READ;
    /* starting or closing: nothing to read, and what was decided stands, so
     * the game's own box never shows for a moment at either end */
    return before == 0 ? TALK_GAMES : TALK_KEEP;
}

/* Who joined, out of a notice's words: "BEAT" HAS JOINED YOU! The name, or 0
 * for a notice that starts with none; *rest is where the words after it are. */
static inline int talk_joined(const char *t, char *name, size_t cap, const char **rest)
{
    size_t n = 0;
    *rest = t;
    if (*t != '"') return 0;
    while (t[n + 1] && t[n + 1] != '"') n++;
    if (!n || t[n + 1] != '"' || n >= cap || n > 16) return 0;
    memcpy(name, t + 1, n);
    name[n] = 0;
    for (t += n + 2; *t == ' '; t++) {}
    if (!*t) return 0;
    *rest = t;
    return 1;
}

/* A window typing a name first, as only a notice does. */
static inline int talk_named(const char *typed)
{
    char t[TALK_TEXT];
    return talk_text((const uint8_t *)typed, t, NULL, sizeof t, NULL) > 0 && t[0] == '"';
}

/* The caption with the speaker's name that comes up under a notice: a window
 * of its own, placed so. */
static inline int talk_caption(const char *typed) { return !strncmp(typed, "$x320$n$x", 9); }

/* ---- The caller's picture ------------------------------------------------
 * The portrait's draw binds the picture, so what it sent the GPU says where
 * it is: the words the port finds between the pushbuffer's put before the
 * draw and after it. It draws two things, the face and then the signs beside
 * it, whose sheet of bits was what the first test build showed (Dec 31,
 * 2026): so the face is the first of them, and the port leaves the signs out
 * besides (TALK_FACE_SIGN). */
typedef struct {
    uint32_t offset, format, rect, pitch, palette;
    int found;
} TalkTex;

/* n words of the pushbuffer: the texture on stage 0 as the first thing is
 * drawn in *t, or the last one set if nothing is, and the vertices of every draw blanked, so nothing shows of a draw run only to be
 * read (its state still arrives, as the title's own copy of it says it did).
 * 0 when the words aren't whole commands: nothing is changed then. */
static inline int talk_tex_scan(uint32_t *w, uint32_t n, TalkTex *t)
{
    uint32_t i, k, pass, drawn = 0;
    memset(t, 0, sizeof *t);
    for (pass = 0; pass < 2; pass++)
        for (i = 0; i < n; i += 1 + (w[i] >> 18 & 0x7FFu)) {
            const uint32_t h = w[i], count = h >> 18 & 0x7FFu, method = h & 0x1FFCu, inc = !(h & 0x40000000u);
            if ((h & 0xA0000003u) || i + 1 + count > n) return 0;       /* a jump, or cut short */
            if (h & 0xE000u) continue;                                  /* another engine's */
            if (pass) {
                if (method >= 0x1800u && method <= 0x1818u) {
                    /* a NO_OPERATION with nothing in it for each */
                    w[i] = 0x40000000u | count << 18 | 0x0100u;
                    for (k = 1; k <= count; k++) w[i + k] = 0;
                }
                continue;
            }
            for (k = 0; k < count && !drawn; k++)
                switch (method + (inc ? 4 * k : 0)) {
                case 0x17FC: drawn = w[i + 1 + k] && t->found == 3; break;  /* a shape begins */
                case 0x1B00: t->offset = w[i + 1 + k]; t->found |= 1; break;
                case 0x1B04: t->format = w[i + 1 + k]; t->found |= 2; break;
                case 0x1B10: t->pitch = w[i + 1 + k] >> 16; break;
                case 0x1B1C: t->rect = w[i + 1 + k]; break;
                case 0x1B20: t->palette = w[i + 1 + k]; break;
                default: break;
                }
        }
    t->found = t->found == 3;
    return 1;
}

#define TALK_FACE_SIDE 96       /* the picture as the overlay has it, square, R G B A */

typedef struct { uint32_t w, h, bytes, code; int linear, dxt, bpp; } TalkTexInfo;

/* The size and layout of t. 0 for one not read here. */
static inline int talk_tex_info(const TalkTex *t, TalkTexInfo *o)
{
    memset(o, 0, sizeof *o);
    o->code = t->format >> 8 & 0xFFu;
    o->w = 1u << (t->format >> 20 & 15u);
    o->h = 1u << (t->format >> 24 & 15u);
    if ((t->format >> 4 & 15u) != 2u || (t->format & 4u)) return 0;     /* flat, and one face */
    switch (o->code) {
    case 0x02: case 0x03: case 0x04: case 0x05: o->bpp = 2; break;
    case 0x06: case 0x07: o->bpp = 4; break;
    case 0x0B: o->bpp = 1; break;
    case 0x0C: o->dxt = 1; break;
    case 0x0E: o->dxt = 3; break;
    case 0x0F: o->dxt = 5; break;
    case 0x10: case 0x11: case 0x1C: case 0x1D: o->bpp = 2; o->linear = 1; break;
    case 0x12: case 0x1E: o->bpp = 4; o->linear = 1; break;
    default: return 0;
    }
    if (o->linear) { o->w = t->rect >> 16; o->h = t->rect & 0xFFFFu; }
    if (o->w < 8 || o->h < 8 || o->w > 512 || o->h > 512) return 0;
    if (o->linear && t->pitch < o->w * (uint32_t)o->bpp) return 0;
    o->bytes = o->dxt ? (o->w + 3) / 4 * ((o->h + 3) / 4) * (o->dxt == 1 ? 8 : 16)
             : o->linear ? t->pitch * o->h : o->w * o->h * (uint32_t)o->bpp;
    return 1;
}

/* The place of x, y in a swizzled picture: the two's bits dealt out in turn,
 * the longer side's last ones on top. */
static inline uint32_t talk_swizzle(uint32_t x, uint32_t y, uint32_t w, uint32_t h)
{
    uint32_t off = 0, bit = 0, m;
    for (m = 1; m < w || m < h; m <<= 1) {
        if (m < w) { if (x & m) off |= 1u << bit; bit++; }
        if (m < h) { if (y & m) off |= 1u << bit; bit++; }
    }
    return off;
}

static inline void talk_565(uint32_t c, int o[3])
{
    o[0] = (int)(c >> 11 & 31) * 255 / 31;
    o[1] = (int)(c >> 5 & 63) * 255 / 63;
    o[2] = (int)(c & 31) * 255 / 31;
}

static inline void talk_texel(const uint8_t *d, const TalkTex *t, const TalkTexInfo *f, const uint8_t *pal,
                              uint32_t x, uint32_t y, int o[4])
{
    o[3] = 255;
    if (f->dxt) {
        const uint8_t *b = d + (y / 4 * ((f->w + 3) / 4) + x / 4) * (f->dxt == 1 ? 8u : 16u);
        const uint32_t i = (y & 3) * 4 + (x & 3);
        const uint8_t *c = f->dxt == 1 ? b : b + 8;
        const uint32_t c0 = c[0] | (uint32_t)c[1] << 8, c1 = c[2] | (uint32_t)c[3] << 8;
        const int s = c[4 + i / 4] >> 2 * (i & 3) & 3;
        int p[2][3], k;
        talk_565(c0, p[0]); talk_565(c1, p[1]);
        for (k = 0; k < 3; k++)
            o[k] = s < 2 ? p[s][k] : c0 > c1 || f->dxt != 1 ? (s == 2 ? (2 * p[0][k] + p[1][k]) / 3 : (p[0][k] + 2 * p[1][k]) / 3)
                 : s == 2 ? (p[0][k] + p[1][k]) / 2 : 0;
        if (f->dxt == 1) o[3] = c0 <= c1 && s == 3 ? 0 : 255;
        else if (f->dxt == 3) o[3] = (b[i / 2] >> 4 * (i & 1) & 15) * 17;
        else {
            uint64_t bits = 0;
            int a;
            for (k = 0; k < 6; k++) bits |= (uint64_t)b[2 + k] << 8 * k;
            a = (int)(bits >> 3 * i & 7);
            o[3] = a < 2 ? b[a] : b[0] > b[1] ? ((8 - a) * b[0] + (a - 1) * b[1]) / 7
                 : a < 6 ? ((6 - a) * b[0] + (a - 1) * b[1]) / 5 : a == 6 ? 0 : 255;
        }
        return;
    }
    {
        const uint8_t *p = d + (f->linear ? y * t->pitch + x * (uint32_t)f->bpp
                                          : talk_swizzle(x, y, f->w, f->h) * (uint32_t)f->bpp);
        uint32_t c;
        if (f->bpp == 1) p = pal + *p * 4u;
        if (f->bpp != 2) {
            o[0] = p[2]; o[1] = p[1]; o[2] = p[0];
            if (f->code != 0x07 && f->code != 0x1E) o[3] = p[3];
            return;
        }
        c = p[0] | (uint32_t)p[1] << 8;
        if (f->code == 0x05 || f->code == 0x11) talk_565(c, o);
        else if (f->code == 0x04 || f->code == 0x1D) {
            o[0] = (int)(c >> 8 & 15) * 17; o[1] = (int)(c >> 4 & 15) * 17; o[2] = (int)(c & 15) * 17;
            o[3] = (int)(c >> 12 & 15) * 17;
        } else {
            o[0] = (int)(c >> 10 & 31) * 255 / 31; o[1] = (int)(c >> 5 & 31) * 255 / 31; o[2] = (int)(c & 31) * 255 / 31;
            if (f->code == 0x02 || f->code == 0x10) o[3] = c & 0x8000u ? 255 : 0;
        }
    }
}

/* The whole picture at TALK_FACE_SIDE square, each of its own the average of
 * what it covers. */
static inline void talk_tex_read(const uint8_t *d, const TalkTex *t, const TalkTexInfo *f, const uint8_t *pal,
                                 uint8_t *out)
{
    uint32_t x, y, i, j;
    for (y = 0; y < TALK_FACE_SIDE; y++)
        for (x = 0; x < TALK_FACE_SIDE; x++) {
            uint32_t x0 = x * f->w / TALK_FACE_SIDE, x1 = (x + 1) * f->w / TALK_FACE_SIDE;
            uint32_t y0 = y * f->h / TALK_FACE_SIDE, y1 = (y + 1) * f->h / TALK_FACE_SIDE;
            int sum[4] = { 0, 0, 0, 0 }, n = 0, k;
            if (x1 <= x0) x1 = x0 + 1;
            if (y1 <= y0) y1 = y0 + 1;
            for (j = y0; j < y1; j++)
                for (i = x0; i < x1; i++) {
                    int o[4];
                    talk_texel(d, t, f, pal, i, j, o);
                    for (k = 0; k < 3; k++) sum[k] += o[k] * o[3];
                    sum[3] += o[3];
                    n++;
                }
            for (k = 0; k < 3; k++) out[4 * (y * TALK_FACE_SIDE + x) + (uint32_t)k] = (uint8_t)(sum[3] ? sum[k] / sum[3] : 0);
            out[4 * (y * TALK_FACE_SIDE + x) + 3] = (uint8_t)(sum[3] / n);
        }
}

#endif
