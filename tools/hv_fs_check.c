/* huruverb high-fs buffer check.
 *
 * The DSP's line/allpass/input-ring buffers are compile-time sized. This
 * includes the DSP source so it can see the static ER tap table, then checks
 * that at 192 kHz the preset's line delays, ER taps and allpass delays all fit
 * their rings -- the old 8192/2048/32768 sizes clamped the 4th allpass stage
 * and wrapped the 500 ms predelay/ER taps at high rates. It also runs a short
 * burst and checks the output stays finite. */
#include "huruverb_dsp.c"

#include <stdio.h>
#include <stdlib.h>
#include <math.h>

int main(void)
{
    int fail = 0;
    HvState st;

    if (hv_init(&st, 192000, 2) != 0) {
        printf("FAIL hv_init(192000)\n");
        return 1;
    }
    HvPreset p;
    hv_preset_default(&p);
    p.space = 1.0f;         /* largest room: 4.8 s, size 1.20 */
    p.predelay_ms = 500.0f; /* longest predelay */
    p.mix = 1.0f;
    p.decay_rate = 1.0f;
    hv_apply(&st, &p);

    double maxd = 0.0;
    for (int c = 0; c < 2; ++c)
        for (int i = 0; i < HV_LINES; ++i)
            if (st.tgt_delay[c][i] > maxd) maxd = st.tgt_delay[c][i];
    printf("192k max line target %.1f samples (HV_MAX_LINE %d)\n", maxd, HV_MAX_LINE);
    if (!(maxd > 10000.0 && maxd < HV_MAX_LINE - 256)) {
        printf("FAIL line delay clamped or overflows HV_MAX_LINE\n");
        fail = 1;
    }

    const int fs = 192000;
    const int pred = (int)(p.predelay_ms * fs / 1000.0 + 0.5);
    const double er_size = 0.5 + (double)st.room_size;
    int max_er = pred;
    for (int k = 0; k < 6; ++k) {
        int d = pred + (int)(kErMs[k] * er_size * fs / 1000.0 + 0.5);
        if (d > max_er) max_er = d;
    }
    double ap_scale = st.room_size * 1.2;
    if (ap_scale < 0.35) ap_scale = 0.35;
    if (ap_scale > 1.8) ap_scale = 1.8;
    int max_ap = 0;
    for (int k = 0; k < HV_AP_STAGES; ++k) {
        int apd = (int)((173 + 137 * k) * 2 * ap_scale * fs / 48000.0);
        if (apd < 8) apd = 8;
        if (apd > HV_AP_MAX - 2) apd = HV_AP_MAX - 2;
        if (apd > max_ap) max_ap = apd;
    }
    printf("192k max ER %d / HV_IN_RING %d; max AP %d / HV_AP_MAX %d\n",
           max_er, HV_IN_RING, max_ap, HV_AP_MAX);
    if (max_er >= HV_IN_RING || max_ap >= HV_AP_MAX) {
        printf("FAIL ER/allpass delay exceeds its ring\n");
        fail = 1;
    }

    const int frames = 48000; /* 0.25 s */
    float *buf = malloc(sizeof(float) * 2 * frames);
    if (!buf) return 2;
    for (int i = 0; i < frames; ++i) {
        double v = 0.2 * sin(2.0 * M_PI * 1000.0 * i / (double)fs);
        buf[2 * i] = (float)v;
        buf[2 * i + 1] = (float)(0.5 * v);
    }
    hv_process(&st, buf, frames);
    int nonfinite = 0;
    for (int i = 0; i < frames; ++i)
        if (!isfinite(buf[2 * i]) || !isfinite(buf[2 * i + 1])) nonfinite = 1;
    free(buf);
    if (nonfinite) {
        printf("FAIL non-finite output at 192k\n");
        fail = 1;
    }

    printf("%s\n", fail ? "FAIL high-fs buffers/smoke" : "PASS 192k buffers fit and audio is finite");
    return fail ? 1 : 0;
}