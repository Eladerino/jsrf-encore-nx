/* Run with: python tests/volume_mixer/run.py */
#include "../../port/recomp_manual.c"

#define DEV 0x100000u
#define MGR 0x110000u
#define STACK 0x20000u
ptrdiff_t g_xbox_mem_offset;
uint8_t g_xbox_page_taken[XBOX_GUEST_MAX_PAGES / 8u];
RECOMP_TLS uint32_t g_eax, g_ecx, g_edx, g_esp;
static uint8_t *M;
static int fails, checks;
extern int saved[4], saved_voice, asked_file;
uint32_t nv2a_gl_flips(void) { return 0; }
const char *encore_env_get(const char *k) { return getenv(k); }
DWORD GetCurrentThreadId(void) { return 1; }
static uint32_t *U(uint32_t a) { return (uint32_t *)(M + a); }
#define EQ(a, b) do { long x_ = (long)(a), y_ = (long)(b); checks++; \
    if (x_ != y_) { fails++; printf("line %d: %s is %ld, not %ld\n", __LINE__, #a, x_, y_); } } while (0)

/* ---- the game's sound device: a volume that is a place in a range ---- */
static struct { int low, high, volume, on; } snd[400][64];
static int sets, loudest = -20000;
void sub_00168850_gen(void)
{
    const uint32_t bank = *U(g_esp + 8), item = *U(g_esp + 12);
    const int low = (int)*U(g_esp + 16), high = (int)*U(g_esp + 20);
    EQ(*U(g_esp + 4), DEV);
    sets++;
    if (bank < 400 && item - 1 < 64 && snd[bank][item - 1].on) {
        const int i = item - 1, v = snd[bank][i].volume, l = snd[bank][i].low, h = snd[bank][i].high;
        const int part = v <= l ? 0 : v >= h ? 10000 : (v - l) * 10000 / (h - l);
        snd[bank][i].low = low; snd[bank][i].high = high;
        snd[bank][i].volume = low + (high - low) * part / 10000;
        if (high > loudest) loudest = high;
        g_eax = 0;
    } else g_eax = 0x800710D8u;     /* no such sound: the bank has gone */
    g_esp += 24;
}
/* the game starts a sound: 0x1191D0, with its own effects level */
static float game_sfx = 1.0f, game_music = 1.0f;
static int start(int bank, int sound)
{
    const float a = 1.0f - game_sfx;
    const int v = a == 1.0f ? -9999 : (int)(a * a * -2500.0f);
    if (!snd[bank][sound].on) { snd[bank][sound].on = 1; snd[bank][sound].low = -10000; }
    g_esp = STACK; g_ebx = 5;
    *U(g_esp) = 0x11925Bu; *U(g_esp + 4) = DEV; *U(g_esp + 8) = bank; *U(g_esp + 12) = sound + 1;
    *U(g_esp + 16) = (uint32_t)-10000; *U(g_esp + 20) = (uint32_t)v;
    sub_00168850();
    EQ(g_esp, STACK + 24); EQ(g_ebx, 5);
    return snd[bank][sound].volume;
}
/* ---- the stream manager: SetVolumes, for its four streams ---- */
static int out[4], outs;
void sub_0013A980_gen(void)
{
    const uint32_t h = *U(g_esp + 4);
    if (h >= 0x200000u && h < 0x200400u) out[(h - 0x200000u) / 0x100] = (int)*U(g_esp + 8);
    outs++;
    g_esp += 4;
}
static int tenths(float v) { return 1.0f - v == 1.0f ? -999 : (int)((1.0f - v) * -300.0f); }
static void set_out(uint32_t h, int v)
{
    g_esp -= 12; *U(g_esp) = 0x11634Cu; *U(g_esp + 4) = h; *U(g_esp + 8) = (uint32_t)v;
    sub_0013A980();
    g_esp += 8;
}
static float gain[4] = { 1, 1, 1, 1 };
void sub_00116E30_gen(void)
{
    const uint32_t o = g_ecx;
    set_out(*U(o + 0x68), tenths(gain[0] * gain[0] * game_music));
    set_out(*U(o + 0x6C), tenths(gain[1] * gain[1] * (*U(o + 0xC4) == 2 ? game_sfx : game_music)));
    set_out(*U(o + 0x70), tenths(gain[2] * gain[2] * game_sfx));
    set_out(*U(o + 0x74), tenths(gain[3] * gain[3] * game_sfx));
}
static void frame(void) { g_ecx = MGR; g_esp = STACK; g_esi = 9; sub_00116E30(); EQ(g_esp, STACK); EQ(g_esi, 9); }
#define OUT(a, b, c, d) do { frame(); EQ(out[0], a); EQ(out[1], b); EQ(out[2], c); EQ(out[3], d); } while (0)

static void stock(void)
{
    int bank, i, n = 0;
    static const int sizes[][2] = { { 8, 16 }, { 10, 36 }, { 11, 26 }, { 35, 31 }, { 39, 26 }, { 50, 31 }, { 51, 41 }, { 56, 44 }, { 57, 33 }, { 130, 20 } };
    /* Every volume is what the game asked for, at any level of its own. */
    for (game_sfx = 1.0f; game_sfx > -0.01f; game_sfx -= 0.1f) {
        const float s = game_sfx < 0.01f ? 0 : game_sfx, a = 1.0f - s;
        const int want = a == 1.0f ? -9999 : (int)(a * a * -2500.0f);
        game_sfx = s;
        for (n = 0; n < (int)(sizeof sizes / sizeof sizes[0]); n++)
            for (i = 0; i < sizes[n][1]; i++) EQ(start(sizes[n][0], i), want);
        game_music = s;
        OUT(tenths(s), tenths(s), tenths(s), tenths(s));
    }
    n = sets; for (i = 0; i < 200; i++) frame(); EQ(sets, n);      /* and nothing is sent again */
    /* Which level a sound is on. */
#define C(b, s) EQ(mix_bank_level(b, s), MIX_CHARACTER)
#define N(b, s) EQ(mix_bank_level(b, s), MIX_NPC)
#define E(b, s) EQ(mix_bank_level(b, s), MIX_EFFECTS)
    for (bank = 11; bank <= 33; bank++) for (i = 0; i < 26; i++) C(bank, i);
    for (i = 0; i < 31; i++) { N(50, i); E(10, i); E(34, i); E(44, i); E(48, i); E(51, i); E(52, i); E(8, i); E(130, i); E(150, i); }
    C(57, 0); C(56, 43); C(9, 0); C(9, 20);
    N(35, 0); N(35, 14); N(35, 24); N(35, 27); E(35, 28); E(35, 29);
    N(36, 2); E(36, 8); E(36, 9); N(36, 11); E(36, 12);
    N(37, 0); N(37, 11); E(37, 12); E(37, 16); N(38, 12); E(38, 13);
    N(39, 0); N(39, 19); E(39, 20); E(39, 24);
    E(43, 0); E(43, 5); N(43, 6); N(43, 8); E(43, 9);
    N(46, 12); E(46, 13); E(46, 14); N(47, 11); E(47, 12); E(47, 13);
    N(49, 2); N(49, 3); N(49, 4); N(49, 5); N(49, 8); N(49, 9); N(49, 12); N(49, 14);
    E(49, 0); E(49, 1); E(49, 6); E(49, 7); E(49, 10); E(49, 11); E(49, 13); E(49, 15);
    E(50, 64); E(35, 0xFFFFFFFFu);
    /* and a stream: streamed speech rides CHARACTER, DJ K being its voice */
    EQ(mix_stream_level(0, 0, 0), MIX_MUSIC); EQ(mix_stream_level(0, 1, 1), MIX_MUSIC);
    EQ(mix_stream_level(1, 0, 0), MIX_MUSIC); EQ(mix_stream_level(1, 0, 1), MIX_CHARACTER); EQ(mix_stream_level(1, 1, 1), MIX_MUSIC);
    EQ(mix_stream_level(2, 0, 0), MIX_CHARACTER); EQ(mix_stream_level(3, 0, 1), MIX_EFFECTS);
    /* How far down: half is 6 dB, as VOLUME counts it; 0 is the game's own silence. */
    for (i = -9999; i <= 0; i += 37) {
        int p, last = -9999;
        EQ(mix_bank_volume(i, 100), i); EQ(mix_bank_volume(i, 0), -9999);
        for (p = 1; p <= 100; p++) { const int v = mix_bank_volume(i, p); checks++; if (v < last || v > i || v < -9999) { fails++; printf("%d at %d: %d\n", i, p, v); } last = v; }
    }
    EQ(mix_bank_volume(0, 50), -602); EQ(mix_bank_volume(-625, 50), -1227); EQ(mix_bank_volume(0, 5), -2602);
    EQ(mix_stream_volume(0, 50), -60); EQ(mix_stream_volume(-150, 25), -270); EQ(mix_stream_volume(0, 0), -999); EQ(mix_stream_volume(-999, 50), -999);
    for (i = 0; i < 100; i++) { checks++; if (abs(mix_bank_volume(0, i + 1) - 10 * mix_stream_volume(0, i + 1)) > 5) { fails++; printf("levels part at %d\n", i + 1); } }
}

static void from_file(void)
{
    saved[MIX_MUSIC] = 50; saved[MIX_EFFECTS] = 250; saved[MIX_NPC] = -3;     /* out of range too */
    saved[MIX_CHARACTER] = -1000; saved_voice = -3;   /* CHARACTER's own key was never written: VOICE's word stands */
    EQ(start(50, 4), -9999); EQ(start(11, 7), -9999); EQ(start(35, 20), -9999); EQ(start(35, 29), 0); EQ(start(10, 1), 0);
    EQ(start(50, 4), -9999); EQ(start(37, 0), -9999);
    OUT(-60, -60, -999, 0);
    EQ(asked_file, 6);                          /* read once a level (the voice rows ask the old key too), not at every sound */
    *U(MGR + 0xC4) = 1; OUT(-60, -999, -999, 0);        /* an event's line is made ready, then speaks */
    *U(MGR + 0xC4) = 2; OUT(-60, -999, -999, 0);
    *U(MGR + 0xCC) = 1; OUT(-60, -60, -999, 0);         /* a jingle takes the stream */
    *U(MGR + 0xCC) = 0; *U(MGR + 0xC4) = 0; OUT(-60, -60, -999, 0);
    gain[0] = 0.5f; OUT(-225 - 60, -60, -999, 0);       /* a fade goes on under a level */
    gain[0] = 0; OUT(-999, -60, -999, 0);
    /* someone else's stream, and a call from outside the update, are left alone */
    *U(MGR + 0x68) = 0x300000; gain[0] = 1; g_esp = STACK; set_out(0x200000, -7); EQ(out[0], -7);
    *U(MGR + 0x68) = 0x200000; frame(); EQ(out[0], -60);
    xbox_guest_pages_mark(MGR, 0x1000, 0); frame(); EQ(out[0], 0);      /* a manager that can't be read */
    xbox_guest_pages_mark(MGR, 0x1000, 1); frame(); EQ(out[0], -60);
}

static void live(void)
{
    int i, n;
    game_sfx = 0.5f;
    EQ(start(10, 3), -625); EQ(start(50, 9), -625); EQ(start(140, 2), -625); EQ(start(12, 5), -625);
    frame(); n = sets;
    recomp_mix_set(MIX_NPC, 50); frame();     /* what is playing follows, at once -- its own row only */
    EQ(snd[50][9].volume, -1227); EQ(snd[12][5].volume, -625); EQ(snd[10][3].volume, -625); EQ(snd[140][2].volume, -625);
    EQ(sets, n + 4);
    for (i = 0; i < 50; i++) frame();
    EQ(sets, n + 4);                            /* once */
    recomp_mix_set(MIX_NPC, 50); frame(); EQ(sets, n + 4);        /* the menu opening says it again */
    recomp_mix_set(MIX_CHARACTER, 50); frame();
    EQ(snd[12][5].volume, -1227); EQ(snd[50][9].volume, -1227); EQ(sets, n + 8);
    recomp_mix_set(MIX_CHARACTER, 100); frame();
    EQ(snd[12][5].volume, -625); EQ(sets, n + 12);
    recomp_mix_set(MIX_EFFECTS, 0); frame();
    EQ(snd[10][3].volume, -9999); EQ(snd[140][2].volume, -9999); EQ(snd[50][9].volume, -1227);
    recomp_mix_set(MIX_EFFECTS, 100); recomp_mix_set(MIX_NPC, 0); recomp_mix_set(MIX_CHARACTER, 0);
    recomp_mix_set(MIX_NPC, 100); recomp_mix_set(MIX_CHARACTER, 100); frame();
    EQ(snd[10][3].volume, -625); EQ(snd[50][9].volume, -625); EQ(snd[12][5].volume, -625); EQ(snd[140][2].volume, -625);
    /* A bank that has gone answers with its error, and a new scene's sounds replace the old one's. */
    snd[12][5].on = 0; EQ(start(141, 7), -625); snd[140][2].on = 0; n = sets;
    recomp_mix_set(MIX_EFFECTS, 50); frame();
    EQ(sets, n + 4); EQ(snd[141][7].volume, -1227); EQ(snd[10][3].volume, -1227);
    recomp_mix_set(MIX_EFFECTS, 100); frame();
    /* Many at once: a few a frame, all of them in the end; a change on the way starts over. */
    game_sfx = 1;
    for (i = 0; i < 36; i++) start(10, i);
    for (i = 0; i < 31; i++) start(35, i);
    for (i = 0; i < 31; i++) start(50, i);
    n = sets; recomp_mix_set(MIX_MUSIC, 40); frame(); EQ(sets, n + 32);
    recomp_mix_set(MIX_MUSIC, 100); recomp_mix_set(MIX_CHARACTER, 25); recomp_mix_set(MIX_NPC, 25); recomp_mix_set(MIX_EFFECTS, 50);
    for (i = 0; i < 5; i++) frame();
    EQ(sets, n + 32 + 36 + 31 + 31 + 2);
    for (i = 0; i < 36; i++) EQ(snd[10][i].volume, -602);
    for (i = 0; i < 31; i++) { EQ(snd[50][i].volume, -1204); EQ(snd[35][i].volume, i < 28 ? -1204 : -602); }
    OUT(0, 0, -120, -60 + tenths(1));
    recomp_mix_set(MIX_CHARACTER, 100); recomp_mix_set(MIX_NPC, 100); recomp_mix_set(MIX_EFFECTS, 100); for (i = 0; i < 5; i++) frame();
    recomp_mix_set(7, 0); recomp_mix_set(-1, 0);
    OUT(0, 0, 0, 0);
    for (i = 0; i < 31; i++) EQ(snd[35][i].volume, 0);
    EQ(loudest, 0);
    /* banks nobody has, and numbers past the table, are passed on and not kept */
    { const MixSounds was = s_mix; g_esp = STACK;
      const uint32_t a[5] = { DEV, 77, 200, (uint32_t)-10000, 0 };
      guest_call_cdecl(sub_00168850, 1, 5, a); EQ(memcmp(&was, &s_mix, sizeof was), 0); }
}

int main(int argc, char **argv)
{
    int i;
    M = calloc(1, 0x4000000);
    g_xbox_mem_offset = (ptrdiff_t)M;
    for (i = 0; i < 4; i++) *U(MGR + 0x68 + 4 * i) = 0x200000u + 0x100u * i;
    *U(MGR + 0x9C) = *U(MGR + 0xB8) = 0xFFFFFFFFu;        /* no song */
    if (!strcmp(argv[1], "stock")) stock();
    else if (!strcmp(argv[1], "saved")) from_file();
    else live();
    printf("volume_mixer %s: %d checks, %d failed\n", argv[1], checks, fails);
    return fails != 0;
}
