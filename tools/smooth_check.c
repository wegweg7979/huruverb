/* Parameter smoothing / click test.
 *
 * Runs the same audio through two states: one that applies preset changes with
 * hv_apply_rt (blended/slewed) and one with hv_apply (instant). Filter
 * coefficient steps must produce a much smaller sample-to-sample delta when
 * smoothed, and both must converge to the same final level. The mix and
 * feedback cases check convergence/finiteness (their windows include reverb
 * tails, so an absolute max-delta comparison is not meaningful).
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "huruverb_dsp.h"

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define FS 48000
#define BLK 512
#define N (FS * 3 / 2)       /* 1.5 s */
#define STEP_BLOCK 32        /* step at ~0.333 s */
#define STEP_FRAME (STEP_BLOCK * BLK)
#define WINDOW 2048          /* 42 ms around the step */
#define TAIL (FS / 5)        /* 0.2 s final RMS */

static void base_preset(HvPreset *p)
{
    hv_preset_default(p);
    p->style = HV_MODERN;
    p->space = 0.40f;
    p->decay_rate = 1.0f;
    p->predelay_ms = 0.0f;
    p->character = 0.0f;
    p->thickness = 0.5f;
    p->distance = 0.0f;
    p->brightness = 0.5f;
    p->width = 1.0f;
    p->ducking_db = 0.0f;
    p->gate_on = 0;
    p->freeze = 0;
    p->mix = 1.0f;
    p->input_db = 0.0f;
    p->output_db = 0.0f;
    p->post_eq[0].enabled = 1;
    p->post_eq[0].shape = HV_POST_BELL;
    p->post_eq[0].freq = 100.0f;
    p->post_eq[0].gain_db = 0.0f;
    p->post_eq[0].q = 1.0f;
    p->decay_eq[0].enabled = 0;
}

static void fill_tone(float *buf, int n)
{
    for (int i = 0; i < n; ++i) {
        double v = 0.20 * sin(2.0 * M_PI * 100.0 * i / FS);
        buf[2 * i] = (float)v;
        buf[2 * i + 1] = (float)v;
    }
}

static void run_case(const HvPreset *init, const HvPreset *step, int smoothed,
                     float *out)
{
    HvState *st = malloc(sizeof(HvState));
    if (!st) { perror("malloc"); exit(2); }
    hv_init(st, FS, 2);
    if (smoothed) hv_apply_rt(st, init);
    else hv_apply(st, init);

    int pos = 0;
    while (pos < N) {
        int b = N - pos;
        if (b > BLK) b = BLK;
        if (pos == STEP_FRAME) {
            if (smoothed) hv_apply_rt(st, step);
            else hv_apply(st, step);
        }
        hv_process(st, out + 2 * pos, b);
        pos += b;
    }
    free(st);
}

static double max_adj(const float *buf, int start, int len)
{
    double m = 0.0;
    for (int i = start + 1; i < start + len; ++i) {
        double d = fabs((double)buf[2 * i] - (double)buf[2 * i - 1]);
        if (d > m) m = d;
    }
    return m;
}

static double rms(const float *buf, int start, int len)
{
    double s = 0.0;
    for (int i = 0; i < len; ++i) {
        double v = buf[2 * (start + i)];
        s += v * v;
    }
    return 10.0 * log10(s / len + 1e-30);
}

static int finite_buf(const float *buf, int n)
{
    for (int i = 0; i < n; ++i)
        if (!isfinite(buf[i])) return 0;
    return 1;
}

static int check_case(const char *name, const HvPreset *init, const HvPreset *step,
                      int ratio_check, double tol_db)
{
    float *inst = malloc(sizeof(float) * 2 * N);
    float *sm = malloc(sizeof(float) * 2 * N);
    if (!inst || !sm) { perror("malloc"); exit(2); }
    fill_tone(inst, N);
    memcpy(sm, inst, sizeof(float) * 2 * N);

    run_case(init, step, 0, inst);
    run_case(init, step, 1, sm);

    int pre_bad = 0;
    double pre_max = 0.0;
    for (int i = 0; i < STEP_FRAME * 2; ++i) {
        double d = fabs((double)inst[i] - (double)sm[i]);
        if (d > pre_max) pre_max = d;
        if (inst[i] != sm[i]) pre_bad = 1;
    }

    double imax = max_adj(inst, STEP_FRAME, WINDOW);
    double smax = max_adj(sm, STEP_FRAME, WINDOW);
    double irms = rms(inst, N - TAIL, TAIL);
    double smrms = rms(sm, N - TAIL, TAIL);
    double dr = 20.0 * log10((smrms + 1e-30) / (irms + 1e-30));
    int ratio_ok = !ratio_check || (imax > 1e-6 && smax < 0.5 * imax);
    int ok = !pre_bad && finite_buf(inst, 2 * N) && finite_buf(sm, 2 * N) &&
             ratio_ok && fabs(dr) < tol_db;

    printf("%-34s instant_max_adj=%8.4f smoothed_max_adj=%8.4f ratio=%5.2f  "
           "final_dB=%+7.2f smoothed_final=%+7.2f  pre_diff=%g  %s\n",
           name, imax, smax, imax > 0 ? smax / imax : 0.0,
           irms, smrms, pre_max, ok ? "PASS" : "FAIL");
    if (pre_bad) printf("  !! pre-step outputs differ (max %g)\n", pre_max);
    if (ratio_check && imax <= 1e-6) printf("  !! step produced no measurable change\n");
    if (ratio_check && !(smax < 0.5 * imax)) printf("  !! smoothing did not reduce the step enough\n");
    if (fabs(dr) >= tol_db) printf("  !! final levels differ by %.2f dB\n", dr);
    free(inst);
    free(sm);
    return ok;
}

int main(void)
{
    int fails = 0;

    /* 1. post-filter gain step: strong click reduction */
    HvPreset a0, a1;
    base_preset(&a0);
    a1 = a0;
    a1.post_eq[0].gain_db = 12.0f;
    fails += !check_case("post bell 100 Hz 0 -> +12 dB", &a0, &a1, 1, 0.5);

    /* 2. mix crossfade (wet -> dry): convergence/finiteness; window is tail-dominated */
    HvPreset m0, m1;
    base_preset(&m0);
    m1 = m0;
    m1.mix = 0.0f;
    fails += !check_case("mix 1.0 -> 0.0", &m0, &m1, 0, 0.5);

    /* 3. post-filter coefficient/frequency step */
    HvPreset c0, c1;
    base_preset(&c0);
    c0.post_eq[0].shape = HV_POST_LOW_CUT;
    c0.post_eq[0].freq = 100.0f;
    c0.post_eq[0].gain_db = 0.0f;
    c0.post_eq[0].q = 0.7071f;
    c1 = c0;
    c1.post_eq[0].freq = 1000.0f;
    fails += !check_case("post low cut 100 -> 1000 Hz", &c0, &c1, 1, 0.5);

    /* 4. feedback decay-band coefficient step: convergence/finiteness */
    HvPreset d0, d1;
    base_preset(&d0);
    d0.decay_eq[0].enabled = 1;
    d0.decay_eq[0].shape = HV_DECAY_BELL;
    d0.decay_eq[0].freq = 100.0f;
    d0.decay_eq[0].gain_db = -12.0f;
    d0.decay_eq[0].q = 1.0f;
    d1 = d0;
    d1.decay_eq[0].gain_db = 12.0f;
    fails += !check_case("decay band 100 Hz -12 -> +12", &d0, &d1, 0, 1.0);

    printf("\n%s (%d failure%s)\n", fails ? "SMOOTH CHECK FAILED" : "all smoothing checks passed",
           fails, fails == 1 ? "" : "s");
    return fails ? 1 : 0;
}