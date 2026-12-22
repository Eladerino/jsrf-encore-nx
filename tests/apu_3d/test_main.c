/* Appended by run.py after the 3D voice block of src/apu/apu_vp.c and the
 * HRTF filter of src/apu/apu_state.h, so it calls them directly. */

static int failures;
#define CHECK(cond, what) do { if (cond) printf("  ok   %s\n", what); \
    else { printf("  FAIL %s\n", what); failures++; } } while (0)

/* The mix step of voice_process for the first four bin slots, with a given
 * channel pick: how much of each slot's signal reaches its bin. */
static void mix4(float samples[][2], int channels, int hrtf_ran, int upstream,
                 float energy[4])
{
    for (int b = 0; b < 4; b++) {
        int ch = upstream ? b % channels : s3d_mix_channel(b, (unsigned)channels, hrtf_ran);
        energy[b] = 0.0f;
        for (int i = 0; i < NUM_SAMPLES_PER_FRAME; i++)
            energy[b] += samples[i][ch] * samples[i][ch];
    }
}

int main(void)
{
    printf("apu_3d:\n");

    /* Which channel each slot takes. */
    {
        int ok = 1;
        for (int b = 0; b < 8; b++) {
            ok &= s3d_mix_channel(b, 1, 0) == 0;            /* mono, no HRTF */
            ok &= s3d_mix_channel(b, 2, 0) == b % 2;        /* stereo, no HRTF */
            ok &= s3d_mix_channel(b, 2, 1) == b % 2;        /* stereo, HRTF */
        }
        CHECK(ok, "without HRTF, and for stereo voices, upstream's b % channels");
        CHECK(s3d_mix_channel(0, 1, 1) == 0 && s3d_mix_channel(1, 1, 1) == 1
              && s3d_mix_channel(2, 1, 1) == 0 && s3d_mix_channel(3, 1, 1) == 1,
              "a mono voice after HRTF: left, right, left, right on the four submixes");
        CHECK(s3d_mix_channel(4, 1, 1) == 0 && s3d_mix_channel(7, 1, 1) == 0,
              "slots past the HRTF submixes keep the left channel");
    }

    /* When the census prints. */
    {
        S3dSeen seen = {0};
        uint16_t a[4] = {0x100, 0x100, 0xFFF, 0xFFF}, b[4] = {0x180, 0x180, 0xFFF, 0xFFF};
        CHECK(s3d_census_due(&seen, 3, a, 5000), "the first look prints");
        CHECK(!s3d_census_due(&seen, 3, a, 5100), "the same state again does not");
        CHECK(!s3d_census_due(&seen, 3, a, 9000), "nor a second later, unchanged");
        CHECK(!s3d_census_due(&seen, 3, b, 5500), "a change within the second waits");
        CHECK(s3d_census_due(&seen, 3, b, 6000), "and prints once the second is up");
        CHECK(!s3d_census_due(&seen, 3, b, 6100), "after which it is the new state");
        CHECK(s3d_census_due(&seen, 4, b, 7000), "a new HRTF handle is a change too");
    }

    /* A mono 3D voice whose filter is all right ear. */
    {
        static HrtfFilter f;
        static float hrir[2][HRTF_NUM_TAPS];
        float samples[NUM_SAMPLES_PER_FRAME][2], e_new[4], e_up[4];
        hrtf_filter_init(&f);
        hrir[1][0] = 1.0f;                       /* left ear silent, right a tap */
        hrtf_filter_set_target_params(&f, hrir, 0.0f);
        /* The coefficients glide to their targets; run until they are there. */
        for (int frame = 0; frame < 200; frame++) {
            for (int i = 0; i < NUM_SAMPLES_PER_FRAME; i++) {
                float x = sinf((float)(frame * NUM_SAMPLES_PER_FRAME + i) * 0.05f);
                samples[i][0] = samples[i][1] = x;   /* mono, both channels */
            }
            hrtf_filter_process(&f, samples, samples);
        }
        mix4(samples, 1, 1, 0, e_new);
        mix4(samples, 1, 1, 1, e_up);
        CHECK(e_new[1] > 1.0f && e_new[3] > 1.0f,
              "the right ear reaches the front-right and back-right submixes");
        CHECK(e_new[0] < 1e-3f && e_new[2] < 1e-3f, "and the left submixes get the silent left ear");
        CHECK(e_up[1] < 1e-3f && e_up[3] < 1e-3f,
              "upstream's pick fed the right submixes the left ear (the bug)");
    }

    /* An entry whose left ear sums to exactly 1 still loads its right ear. */
    {
        static HrtfFilter f;
        static float hrir[2][HRTF_NUM_TAPS];
        hrtf_filter_init(&f);
        hrir[0][0] = 1.0f;
        hrir[1][0] = 0.5f; hrir[1][1] = 0.5f;
        hrtf_filter_set_target_params(&f, hrir, 0.0f);
        CHECK(f.ch[1].hrir_coeff_tar[0] == 0.5f && f.ch[1].hrir_coeff_tar[1] == 0.5f,
              "a left ear needing no normalising does not stop the right ear loading");
    }

    /* The census lines themselves (run.py reads stderr). */
    {
        uint16_t v1[4] = {640, 640, 0xFFF, 0xFFF}, v2[4] = {700, 700, 0xFFF, 0xFFF};
        int bins[4] = {6, 7, 8, 9};
        g_s3d_hrir_writes = 7;
        s3d_census(5, 12, v1, bins, 10000);      /* voice line + counts line */
        s3d_census(5, 12, v1, bins, 10200);      /* nothing */
        s3d_census(5, 12, v2, bins, 11000);      /* voice line + counts line */
        s3d_census(9, HRTF_NULL_HANDLE, v2, bins, 11100);  /* voice line only */
        s3d_census(70, 12, v2, bins, 11200);     /* past the 3D voices: nothing */
    }

    return failures ? 1 : 0;
}
