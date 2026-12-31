/* Run with: python tests/apu_bounds/run.py */
#include <stdio.h>
#include <stdlib.h>
#include "apu_vp.c"

uint8_t *g_apu_ram_ptr;
int g_apu_window_only, g_dbg_voice_monitor;
MCPXAPUState *g_apu_state;
struct McpxApuDebug g_dbg;

static int fails;
#define CHECK(x) do { if (!(x)) { fails++; printf("line %d: %s\n", __LINE__, #x); } } while (0)

static uint8_t *ram;
static uint32_t sum(void)
{
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < (64u << 20); i += 4) h = (h ^ *(uint32_t *)(ram + i)) * 16777619u;
    return h;
}

int main(void)
{
    MCPXAPUState *d = calloc(1, sizeof *d);
    const uint32_t bad[] = { MCPX_HW_MAX_VOICES, 300, 0xFFFF, 0x10005, 0x80000000u, 0xFFFFFFFFu };
    ram = calloc(1, 64u << 20);
    g_apu_window_only = 1;
    g_apu_ram_ptr = ram;
    d->regs[NV_PAPU_VPVADDR] = 0x10000;

    /* In range: each still does what it did. */
    fe_method(d, NV1BA0_PIO_SET_CURRENT_VOICE, 255);
    fe_method(d, NV1BA0_PIO_SET_VOICE_SSL_A, 0xFFFFFFFFu);
    fe_method(d, NV1BA0_PIO_SET_VOICE_SSL_B, 0xFFFFFFFFu);
    CHECK(d->vp.ssl[255].base[0] && d->vp.ssl[255].base[1] && d->vp.ssl[255].count[0]);
    fe_method(d, NV1BA0_PIO_VOICE_LOCK, 1);
    CHECK(is_voice_locked(d, 255));
    fe_method(d, NV1BA0_PIO_VOICE_LOCK, 0);
    CHECK(!is_voice_locked(d, 255));
    fe_method(d, NV1BA0_PIO_SET_CURRENT_HRTF_ENTRY, HRTF_ENTRY_COUNT - 1);
    fe_method(d, NV1BA0_PIO_SET_HRIR, 0x20202020u);
    fe_method(d, NV1BA0_PIO_SET_HRIR_X, 0x20202020u);
    CHECK(d->vp.hrtf.entries[HRTF_ENTRY_COUNT - 1].hrir[0][0] != 0.0f);
    CHECK(d->vp.hrtf.entries[HRTF_ENTRY_COUNT - 1].itd != 0.0f);
    fe_method(d, NV1BA0_PIO_SET_CURRENT_VOICE, 5);
    fe_method(d, NV1BA0_PIO_SET_VOICE_TAR_HRTF, HRTF_ENTRY_COUNT - 1);
    CHECK(voice_get_mask(d, 5, NV_PAVS_VOICE_CFG_HRTF_TARGET, NV_PAVS_VOICE_CFG_HRTF_TARGET_HANDLE) == HRTF_ENTRY_COUNT - 1);
    fe_method(d, NV1BA0_PIO_SET_VOICE_TAR_HRTF, HRTF_NULL_HANDLE);   /* none: no entry is read, and it is stored */
    CHECK(voice_get_mask(d, 5, NV_PAVS_VOICE_CFG_HRTF_TARGET, NV_PAVS_VOICE_CFG_HRTF_TARGET_HANDLE) == HRTF_NULL_HANDLE);
    fe_method(d, NV1BA0_PIO_VOICE_PAUSE, 5 | NV1BA0_PIO_VOICE_PAUSE_ACTION);
    CHECK(voice_get_mask(d, 5, NV_PAVS_VOICE_PAR_STATE, NV_PAVS_VOICE_PAR_STATE_PAUSED));

    /* Past the end: passed over. */
    {
        static MCPXAPUState was;
        const uint32_t ram_was = sum();
        was = *d;
        for (size_t i = 0; i < sizeof bad / sizeof *bad; i++) {
            d->regs[NV_PAPU_FECV] = bad[i];
            fe_method(d, NV1BA0_PIO_SET_VOICE_SSL_A, 0x12345678u);
            fe_method(d, NV1BA0_PIO_SET_VOICE_SSL_B, 0x12345678u);
            fe_method(d, NV1BA0_PIO_VOICE_LOCK, 1);
            fe_method(d, NV1BA0_PIO_SET_VOICE_TAR_HRTF, 1);
        }
        d->regs[NV_PAPU_FECV] = 5;
        for (uint32_t h = HRTF_ENTRY_COUNT; h < HRTF_NULL_HANDLE; h += 4001)
            fe_method(d, NV1BA0_PIO_SET_VOICE_TAR_HRTF, h);
        for (uint32_t v = MCPX_HW_MAX_VOICES; v < 0x10000; v += 6007) {
            fe_method(d, NV1BA0_PIO_VOICE_ON, v);
            fe_method(d, NV1BA0_PIO_VOICE_RELEASE, v);
            fe_method(d, NV1BA0_PIO_VOICE_OFF, v);
            fe_method(d, NV1BA0_PIO_VOICE_PAUSE, v | NV1BA0_PIO_VOICE_PAUSE_ACTION);
            fe_method(d, NV1BA0_PIO_VOICE_PAUSE, v);
        }
        for (uint32_t e = HRTF_ENTRY_COUNT; e < 0x10000; e += 6007) {
            fe_method(d, NV1BA0_PIO_SET_CURRENT_HRTF_ENTRY, e);
            for (uint32_t m = NV1BA0_PIO_SET_HRIR; m <= NV1BA0_PIO_SET_HRIR_X; m += 4) fe_method(d, m, 0x40404040u);
        }
        CHECK(!memcmp(&was.vp.ssl, &d->vp.ssl, sizeof was.vp.ssl));
        CHECK(!memcmp(&was.vp.voice_locked, &d->vp.voice_locked, sizeof was.vp.voice_locked));
        CHECK(!memcmp(&was.vp.filters, &d->vp.filters, sizeof was.vp.filters));
        CHECK(!memcmp(&was.vp.hrtf.entries, &d->vp.hrtf.entries, sizeof was.vp.hrtf.entries));
        CHECK(sum() == ram_was);
    }
    free(ram); free(d);
    printf("apu_bounds: %d failed\n", fails);
    return fails != 0;
}
