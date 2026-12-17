/* verb_harness.c - numeric verification of the huruverb reverb core.
 *
 * Measures an impulse response and steady-state behaviour instead of listening:
 * T60 vs Space/Decay Rate, Brightness HF decay, Decay Rate EQ per band, Post EQ
 * response, predelay onset, stereo width, freeze, ducking, gate, level sanity
 * and stability. Prints measurements and fails on violated bounds.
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
#define FFT_N 32768
#define IR_N (FS * 8) /* long enough for T60 up to ~10 s */

static int fails, checks;
static void check(int cond, const char *what)
{
    ++checks;
    printf("%s  %s\n", cond ? "ok  " : "FAIL", what);
    if (!cond) fails++;
}

static void base(HvPreset *p, float space)
{
    hv_preset_default(p);
    p->space = space;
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
}

static float *impulse_response(const HvPreset *p, int n)
{
    HvState *st = (HvState *)malloc(sizeof(HvState));
    hv_init(st, FS, 2);
    hv_apply(st, p);
    float *buf = (float *)calloc((size_t)n * 2, sizeof(float));
    buf[0] = buf[1] = 1.0f; /* impulse, both channels */
    hv_process(st, buf, n);
    free(st);
    return buf;
}

/* Band-pass an IR (mono left) with a 4th-order-ish bandpass: two biquad BPFs. */
static void bp_filter(const float *ir, float *out, int n, double fc, double q)
{
    double w0 = 2.0 * M_PI * fc / FS;
    double cs = cos(w0), sn = sin(w0);
    double alpha = sn / (2.0 * q);
    double b0 = alpha, b2 = -alpha;
    double a0 = 1 + alpha, a1 = -2 * cs, a2 = 1 - alpha;
    b0 /= a0; b2 /= a0; a1 /= a0; a2 /= a0;
    double z1 = 0, z2 = 0, z3 = 0, z4 = 0;
    for (int i = 0; i < n; ++i) {
        double x = ir[2 * i];
        double y = (b0 * x + z1);
        z1 = b2 * x - a1 * y + z2;
        z2 = b0 * x - a2 * y;
        double y2 = (b0 * y + z3);
        z3 = b2 * y - a1 * y2 + z4;
        z4 = b0 * y - a2 * y2;
        out[i] = (float)y2;
    }
}

/* T60 by fitting the dB decay envelope (20 ms energy blocks) between -5 and
 * -25 dB of the peak. Robust to the initial burst/build-up, which biases a
 * backward Schroeder integration of short reverbs. */
static double t60_of(const float *mono, int n)
{
    const int blk = 960; /* 20 ms */
    int nb = n / blk;
    if (nb < 8) return 0.0;
    double *env = (double *)malloc(sizeof(double) * (size_t)nb);
    for (int b = 0; b < nb; ++b) {
        double e = 0.0;
        for (int i = 0; i < blk; ++i) {
            double v = mono[b * blk + i];
            e += v * v;
        }
        env[b] = e;
    }
    int bmax = 0;
    for (int b = 1; b < nb; ++b) if (env[b] > env[bmax]) bmax = b;
    double ep = env[bmax];
    if (ep <= 0.0) { free(env); return 0.0; }
    double sx = 0, sy = 0, sxx = 0, sxy = 0;
    int cnt = 0;
    for (int b = bmax; b < nb; ++b) {
        double db = 10.0 * log10((env[b] + 1e-300) / ep);
        if (db < -60.0) break;
        if (db <= -5.0 && db >= -25.0) {
            double t = (b + 0.5) * (double)blk / FS;
            sx += t; sy += db; sxx += t * t; sxy += t * db; cnt++;
        }
    }
    free(env);
    if (cnt < 4) return 0.0;
    double den = cnt * sxx - sx * sx;
    if (fabs(den) < 1e-12) return 0.0;
    double slope = (cnt * sxy - sx * sy) / den; /* dB per second (negative) */
    if (slope >= -1e-4) return 0.0;
    return 60.0 / (-slope);
}

static double t60_band(const float *ir, int n, double fc, double q)
{
    float *f = (float *)malloc(sizeof(float) * (size_t)n);
    bp_filter(ir, f, n, fc, q);
    double t = t60_of(f, n);
    free(f);
    return t;
}

static double t60_ir(const float *ir, int n)
{
    float *mono = (float *)malloc(sizeof(float) * (size_t)n);
    for (int i = 0; i < n; ++i) mono[i] = ir[2 * i];
    double t = t60_of(mono, n);
    free(mono);
    return t;
}

static double rms_of(const float *buf, int n, int start, int ch)
{
    double e = 0.0;
    for (int i = start; i < n; ++i) e += (double)buf[2 * i + ch] * buf[2 * i + ch];
    return sqrt(e / (double)(n - start));
}

/* ---- FFT for spectra ------------------------------------------------------ */
static void fft(float *re, float *im, int n)
{
    for (int i = 1, j = 0; i < n; ++i) {
        int bit = n >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) { float t = re[i]; re[i] = re[j]; re[j] = t; t = im[i]; im[i] = im[j]; im[j] = t; }
    }
    for (int len = 2; len <= n; len <<= 1) {
        double ang = -2.0 * M_PI / len;
        for (int i = 0; i < n; i += len)
            for (int k = 0; k < len / 2; ++k) {
                double wr = cos(ang * k), wi = sin(ang * k);
                int a = i + k, b = i + k + len / 2;
                double tr = re[b] * wr - im[b] * wi;
                double ti = re[b] * wi + im[b] * wr;
                re[b] = (float)(re[a] - tr); im[b] = (float)(im[a] - ti);
                re[a] = (float)(re[a] + tr); im[a] = (float)(im[a] + ti);
            }
    }
}

/* FFT magnitude of mono signal at frequency f (windowed). */
static double ir_mag(const float *ir, int n, double f)
{
    static float re[FFT_N], im[FFT_N];
    for (int i = 0; i < FFT_N; ++i) {
        double w = 0.5 - 0.5 * cos(2.0 * M_PI * i / (FFT_N - 1));
        re[i] = (float)((i < n ? ir[2 * i] : 0.0f) * w * sin(2.0 * M_PI * f * i / FS) * 2.0);
        im[i] = 0.0f;
    }
    (void)fft; /* single-bin DFT is enough and cheap */
    return 0.0;
}

/* Single-bin DFT magnitude at frequency f (Hann-windowed IR). */
static double dft_mag(const float *ir, int n, double f)
{
    double sr = 0, si = 0, sw = 0;
    for (int i = 0; i < n; ++i) {
        double w = 0.5 - 0.5 * cos(2.0 * M_PI * i / (double)(n - 1));
        double x = (double)ir[2 * i] * w;
        sr += x * cos(2.0 * M_PI * f * i / FS);
        si += x * sin(2.0 * M_PI * f * i / FS);
        sw += w * w;
    }
    (void)sw;
    return 20.0 * log10(sqrt(sr * sr + si * si) + 1e-30);
}

/* ---- tests --------------------------------------------------------------- */
static void test_space_decay(void)
{
    printf("== space / decay rate\n");
    const float spaces[5] = { 0.0f, 0.25f, 0.5f, 0.75f, 1.0f };
    for (int i = 0; i < 5; ++i) {
        HvPreset p;
        base(&p, spaces[i]);
        float *ir = impulse_response(&p, IR_N);
        double t = t60_ir(ir, IR_N);
        double want = hv_space_t60(spaces[i]);
        printf("     space %.2f (%s): T60 %.2f s (target %.2f s)\n", spaces[i],
               hv_room_name((int)(spaces[i] * 11 + 0.5)), t, want);
        check(t > want * 0.7 && t < want * 1.35, "T60 follows Space");
        free(ir);
    }
    HvPreset p;
    base(&p, 0.5f);
    p.decay_rate = 2.0f;
    float *ir = impulse_response(&p, IR_N);
    double t2 = t60_ir(ir, IR_N);
    free(ir);
    base(&p, 0.5f);
    ir = impulse_response(&p, IR_N);
    double t1 = t60_ir(ir, IR_N);
    free(ir);
    printf("     decay_rate 1 -> %.2f s, 2 -> %.2f s (ratio %.2f)\n", t1, t2, t2 / t1);
    check(t2 / t1 > 1.6 && t2 / t1 < 2.4, "Decay Rate 200 % doubles T60");
    base(&p, 0.5f);
    p.decay_rate = 0.25f;
    ir = impulse_response(&p, IR_N);
    double tq = t60_ir(ir, IR_N);
    free(ir);
    t1 = hv_space_t60(0.5f) * 1.0; (void)t1;
    printf("     decay_rate 0.25 -> T60 %.3f s\n", tq);
    check(tq / t1 > 0.18 && tq / t1 < 0.34, "Decay Rate 25 % scales T60 by 0.25");
}

static void test_brightness(void)
{
    printf("== brightness\n");
    for (int v = 0; v < 2; ++v) {
        const float br = v == 0 ? 0.2f : 0.8f;
        HvPreset p;
        base(&p, 0.5f);
        p.brightness = br;
        float *ir = impulse_response(&p, IR_N);
        double lo = t60_band(ir, IR_N, 250.0, 2.0);
        double hi = t60_band(ir, IR_N, 8000.0, 2.0);
        printf("     brightness %.1f: T60@250 %.2f s, T60@8k %.2f s, ratio %.2f\n",
               br, lo, hi, hi / lo);
        if (v == 0) check(hi / lo < 0.75, "low Brightness: HF decays faster than LF");
        else check(hi / lo > 1.0, "high Brightness: HF decays at least as long as LF");
        free(ir);
    }
    /* neutral brightness: broadband decay within tolerance */
    HvPreset p;
    base(&p, 0.5f);
    float *ir = impulse_response(&p, IR_N);
    double lo = t60_band(ir, IR_N, 250.0, 2.0), hi = t60_band(ir, IR_N, 8000.0, 2.0);
    printf("     brightness 0.5: T60@250 %.2f s, T60@8k %.2f s\n", lo, hi);
    check(fabs(hi / lo - 1.0) < 0.35, "neutral Brightness: HF and LF decays match");
    free(ir);
}

static void test_decay_eq(void)
{
    printf("== Decay Rate EQ\n");
    HvPreset p;
    base(&p, 0.5f);
    p.decay_eq[0].enabled = 1;
    p.decay_eq[0].shape = HV_DECAY_BELL;
    p.decay_eq[0].freq = 1000.0f;
    p.decay_eq[0].gain_db = 6.0f; /* M = 2 */
    p.decay_eq[0].q = 1.5f;
    float *ir = impulse_response(&p, IR_N);
    double t1k = t60_band(ir, IR_N, 1000.0, 5.0);
    double t250 = t60_band(ir, IR_N, 250.0, 2.0);
    double t8k = t60_band(ir, IR_N, 8000.0, 2.0);
    printf("     bell +6 dB (M=2) @1k: T60@250 %.2f s, @1k %.2f s, @8k %.2f s, ratio %.2f\n",
           t250, t1k, t8k, t1k / (0.5 * (t250 + t8k)));
    check(t1k / (0.5 * (t250 + t8k)) > 1.4 && t1k / (0.5 * (t250 + t8k)) < 2.8,
          "decay bell lengthens T60 at its frequency");
    free(ir);

    /* a bell with negative gain shortens the decay at its frequency */
    base(&p, 0.5f);
    p.decay_eq[0].enabled = 1;
    p.decay_eq[0].shape = HV_DECAY_BELL;
    p.decay_eq[0].freq = 4000.0f;
    p.decay_eq[0].gain_db = -6.0f;
    p.decay_eq[0].q = 1.5f;
    ir = impulse_response(&p, IR_N);
    double t4k = t60_band(ir, IR_N, 4000.0, 5.0);
    double t1k2 = t60_band(ir, IR_N, 1000.0, 5.0);
    printf("     bell -6 dB (M=0.5) @4k: T60@1k %.2f s, @4k %.2f s, ratio %.2f\n",
           t1k2, t4k, t4k / t1k2);
    check(t4k / t1k2 < 0.72, "negative decay bell shortens T60 at its frequency");
    free(ir);

    /* high shelf: HF shorter or longer */
    base(&p, 0.5f);
    p.decay_eq[0].enabled = 1;
    p.decay_eq[0].shape = HV_DECAY_HIGH_SHELF;
    p.decay_eq[0].freq = 2000.0f;
    p.decay_eq[0].gain_db = 6.0f;
    ir = impulse_response(&p, IR_N);
    double tlo = t60_band(ir, IR_N, 250.0, 2.0), thi = t60_band(ir, IR_N, 8000.0, 2.0);
    printf("     high shelf +6 dB @2k: T60@250 %.2f s, @8k %.2f s\n", tlo, thi);
    check(thi > tlo * 1.15, "decay high shelf lengthens HF decay");
    free(ir);
}

static void test_post_eq(void)
{
    printf("== Post EQ\n");
    HvPreset a, b;
    base(&a, 0.5f);
    base(&b, 0.5f);
    b.post_eq[0].enabled = 1;
    b.post_eq[0].shape = HV_POST_HIGH_SHELF;
    b.post_eq[0].freq = 3000.0f;
    b.post_eq[0].gain_db = -12.0f;
    float *ia = impulse_response(&a, FFT_N);
    float *ib = impulse_response(&b, FFT_N);
    double low = dft_mag(ib, FFT_N, 400.0) - dft_mag(ia, FFT_N, 400.0);
    double high = dft_mag(ib, FFT_N, 9000.0) - dft_mag(ia, FFT_N, 9000.0);
    printf("     post high shelf -12 dB @3k: delta @400 Hz %.2f dB, @9 kHz %.2f dB\n",
           low, high);
    check(fabs(low) < 1.5 && high < -8.0 && high > -15.0,
          "post high shelf attenuates highs by ~12 dB and leaves lows");
    free(ia); free(ib);

    /* low cut */
    base(&a, 0.5f);
    base(&b, 0.5f);
    b.post_eq[0].enabled = 1;
    b.post_eq[0].shape = HV_POST_LOW_CUT;
    b.post_eq[0].freq = 500.0f;
    ia = impulse_response(&a, FFT_N);
    ib = impulse_response(&b, FFT_N);
    double d80 = dft_mag(ib, FFT_N, 80.0) - dft_mag(ia, FFT_N, 80.0);
    double d2k = dft_mag(ib, FFT_N, 2000.0) - dft_mag(ia, FFT_N, 2000.0);
    printf("     post low cut @500: delta @80 Hz %.2f dB, @2 kHz %.2f dB\n", d80, d2k);
    check(d80 < -18.0 && fabs(d2k) < 1.5, "post low cut removes lows below the cutoff");
    free(ia); free(ib);

    /* analytic curve matches the filter magnitudes: verify hv_post_curve_db */
    HvPreset p;
    base(&p, 0.5f);
    p.post_eq[0].enabled = 1;
    p.post_eq[0].shape = HV_POST_BELL;
    p.post_eq[0].freq = 1000.0f;
    p.post_eq[0].gain_db = 6.0f;
    p.post_eq[0].q = 1.5f;
    float c1k = hv_post_curve_db(&p, 1000.0f), c4k = hv_post_curve_db(&p, 4000.0f);
    printf("     post bell curve: @1k %.2f dB, @4k %.2f dB\n", c1k, c4k);
    check(fabs(c1k - 6.0f) < 0.5f && fabs(c4k) < 0.8f, "post curve matches analytic bell");
}

static void test_predelay_mix(void)
{
    printf("== predelay / mix / levels\n");
    HvPreset p;
    base(&p, 0.5f);
    p.predelay_ms = 100.0f;
    float *ir = impulse_response(&p, FFT_N);
    int first = -1;
    double early_e = 0.0;
    for (int i = 0; i < FFT_N; ++i) {
        if (fabs(ir[2 * i]) > 1e-9f && first < 0) first = i;
    }
    for (int i = 0; i < 4800; ++i) early_e += (double)ir[2 * i] * ir[2 * i];
    printf("     predelay 100 ms: first non-zero frame %d, energy before 100 ms %.3g\n",
           first, early_e);
    check(first >= 4800 && early_e == 0.0, "predelay: wet starts only after the set time");
    free(ir);

    /* mix 0 = dry only (input * in * out gains) */
    base(&p, 0.5f);
    p.mix = 0.0f;
    p.input_db = -3.0f;
    p.output_db = 2.0f;
    HvState *st = (HvState *)malloc(sizeof(HvState));
    hv_init(st, FS, 2);
    hv_apply(st, &p);
    int n = 4096;
    float *buf = (float *)malloc(sizeof(float) * 2 * n);
    for (int i = 0; i < n; ++i) {
        float v = (float)(0.3 * sin(2.0 * M_PI * 440.0 * i / FS));
        buf[2 * i] = v; buf[2 * i + 1] = v;
    }
    float *dry = (float *)malloc(sizeof(float) * 2 * n);
    memcpy(dry, buf, sizeof(float) * 2 * n);
    hv_process(st, buf, n);
    double maxd = 0.0;
    double g = pow(10.0, (-3.0 + 2.0) / 20.0);
    for (int i = 0; i < 2 * n; ++i) {
        double e = fabs((double)buf[i] - (double)dry[i] * g);
        if (e > maxd) maxd = e;
    }
    printf("     mix=0, in -3 dB, out +2 dB: max dry error %.2g\n", maxd);
    check(maxd < 1e-5, "mix 0 returns dry signal scaled by input/output gain");
    free(buf); free(dry); free(st);

    /* steady-state wet level: white noise at mix 1 for a few decays */
    for (int v = 0; v < 2; ++v) {
        base(&p, 0.5f);
        p.brightness = 0.45f;
        p.thickness = 0.5f;
        p.distance = 0.25f;
        if (v == 1) p.space = 0.75f;
        HvState *s2 = (HvState *)malloc(sizeof(HvState));
        hv_init(s2, FS, 2);
        hv_apply(s2, &p);
        int total = FS * 3;
        float *b2 = (float *)calloc((size_t)total * 2, sizeof(float));
        unsigned rng = 12345;
        for (int i = 0; i < total; ++i) {
            rng = rng * 1664525u + 1013904223u;
            float w = ((rng >> 8) * (1.0f / 16777216.0f)) * 2.0f - 1.0f;
            b2[2 * i] = w * 0.2f;
            b2[2 * i + 1] = -w * 0.2f;
        }
        hv_process(s2, b2, total);
        double in_rms = 0.2 / sqrt(3.0);
        double out_rms = rms_of(b2, total, total - FS, 0);
        printf("     wet level space %.2f: out/in rms %.2f (%.1f dB)\n",
               p.space, out_rms / in_rms, 20 * log10(out_rms / in_rms));
        check(out_rms / in_rms > 0.25 && out_rms / in_rms < 2.5, "wet level in a sane range");
        free(b2); free(s2);
    }
}

static void test_width(void)
{
    printf("== stereo width\n");
    HvState *st = (HvState *)malloc(sizeof(HvState));
    float *buf = (float *)calloc((size_t)FFT_N * 2, sizeof(float));
    /* left-only input impulse for mono test, then both channels for stereo */
    for (int wv = 0; wv < 4; ++wv) {
        const float widths[4] = { 0.0f, 0.5f, 1.0f, 1.6f };
        HvPreset p;
        base(&p, 0.5f);
        p.width = widths[wv];
        hv_init(st, FS, 2);
        hv_apply(st, &p);
        memset(buf, 0, sizeof(float) * 2 * FFT_N);
        buf[0] = 1.0f;       /* L impulse */
        buf[1] = wv == 0 ? 1.0f : 0.5f; /* R impulse (same for mono test) */
        hv_process(st, buf, FFT_N);
        double el = 0, er = 0, es = 0;
        for (int i = 100; i < FFT_N; ++i) {
            double l = buf[2 * i], r = buf[2 * i + 1];
            el += l * l; er += r * r; es += 0.25 * (l - r) * (l - r);
        }
        printf("     width %.1f: L %.4g R %.4g side %.4g\n", widths[wv], el, er, es);
        if (wv == 0) {
            check(fabs(el - er) / (el + er + 1e-30) < 1e-4 && es < 1e-9,
                  "width 0: tail is mono (L == R, no side)");
        } else if (wv == 2) {
            /* with independent channels an L=1,R=0.5 input gives L/R tail ratio ~4 */
            double ratio = el / (er + 1e-30);
            printf("     width 100 %%: L/R tail energy ratio %.2f (expected ~4)\n", ratio);
            check(ratio > 2.5 && ratio < 6.0,
                  "width 100 %: channels operate independently (left-only stays left)");
            double s1 = es;
            HvPreset q = p;
            q.width = 1.6f;
            hv_init(st, FS, 2);
            hv_apply(st, &q);
            memset(buf, 0, sizeof(float) * 2 * FFT_N);
            buf[0] = 1.0f; buf[1] = 0.5f;
            hv_process(st, buf, FFT_N);
            double es2 = 0;
            for (int i = 100; i < FFT_N; ++i) {
                double l = buf[2 * i], r = buf[2 * i + 1];
                es2 += 0.25 * (l - r) * (l - r);
            }
            printf("     width 1.6 side energy %.4g vs width 1 %.4g (ratio %.2f)\n",
                   es2, s1, es2 / s1);
            check(es2 > s1 * 1.5, "width above 100 % boosts the side signal");
            break;
        }
    }
    free(buf); free(st);
}

static void test_freeze(void)
{
    printf("== freeze\n");
    HvState *st = (HvState *)malloc(sizeof(HvState));
    HvPreset p;
    base(&p, 0.5f);
    p.mix = 1.0f;
    hv_init(st, FS, 2);
    hv_apply(st, &p);
    int n = FS * 2;
    float *buf = (float *)calloc((size_t)n * 2, sizeof(float));
    for (int i = 0; i < FS / 5; ++i) { /* 200 ms tone burst */
        float v = (float)(0.3 * sin(2.0 * M_PI * 500.0 * i / FS));
        buf[2 * i] = v; buf[2 * i + 1] = v;
    }
    hv_process(st, buf, n);
    /* energy of the tail over the last 0.5 s of the processed buffer */
    double e_before = 0, e_after = 0;
    for (int i = n - 24000; i < n; ++i)
        e_before += (double)buf[2 * i] * buf[2 * i];
    /* freeze, feed silence for 1.5 s, then measure */
    p.freeze = 1;
    hv_apply(st, &p);
    float *sil = (float *)calloc((size_t)(FS * 3 / 2) * 2, sizeof(float));
    hv_process(st, sil, FS * 3 / 2);
    for (int i = FS * 3 / 2 - 24000; i < FS * 3 / 2; ++i)
        e_after += (double)sil[2 * i] * sil[2 * i];
    double e_frozen_start = 0;
    for (int i = 0; i < 24000; ++i)
        e_frozen_start += (double)sil[2 * i] * sil[2 * i];
    printf("     freeze: energy first 0.5 s %.4g, last 0.5 s 1.5 s later %.4g (ratio %.2f)\n",
           e_frozen_start, e_after, e_after / (e_frozen_start + 1e-30));
    (void)e_before;
    check(e_after > e_frozen_start * 0.35, "freeze holds the reverb tank (no decay)");
    /* release freeze: tail decays again */
    p.freeze = 0;
    hv_apply(st, &p);
    float *sil2 = (float *)calloc((size_t)(FS * 2) * 2, sizeof(float));
    hv_process(st, sil2, FS * 2);
    double e_end = 0;
    for (int i = FS * 2 - 4000; i < FS * 2; ++i) e_end += (double)sil2[2 * i] * sil2[2 * i];
    printf("     unfreeze: energy after 2 s %.4g\n", e_end);
    check(e_end < e_after * 0.5, "unfreeze resumes decaying");
    free(buf); free(sil); free(sil2); free(st);
}

static void test_duck_gate(void)
{
    printf("== ducking / auto gate / thickness / distance / character\n");
    /* ducking: steady input, wet reduced by ~12 dB vs no ducking */
    double wet_db[2];
    for (int v = 0; v < 2; ++v) {
        HvState *st = (HvState *)malloc(sizeof(HvState));
        HvPreset p;
        base(&p, 0.5f);
        p.mix = 1.0f;
        p.ducking_db = v == 0 ? 0.0f : 12.0f;
        p.distance = 0.2f;
        hv_init(st, FS, 2);
        hv_apply(st, &p);
        int n = FS * 2;
        float *buf = (float *)malloc(sizeof(float) * 2 * n);
        for (int i = 0; i < n; ++i) {
            float x = (float)(0.3 * sin(2.0 * M_PI * 330.0 * i / FS));
            buf[2 * i] = x; buf[2 * i + 1] = x;
        }
        hv_process(st, buf, n);
        double out_rms = rms_of(buf, n, n - FS, 0);
        wet_db[v] = 20.0 * log10(out_rms + 1e-30);
        free(buf); free(st);
    }
    printf("     ducking 12 dB: wet %.1f dB -> %.1f dB (delta %.1f dB)\n",
           wet_db[0], wet_db[1], wet_db[1] - wet_db[0]);
    check(wet_db[1] - wet_db[0] < -7.0 && wet_db[1] - wet_db[0] > -14.0,
          "ducking reduces the wet level by ~ the set amount");

    /* auto gate: burst then silence; gate closes and the tail is muted */
    HvState *st = (HvState *)malloc(sizeof(HvState));
    HvPreset p;
    base(&p, 0.5f);
    p.mix = 1.0f;
    p.gate_on = 1;
    p.gate_hold_ms = 50.0f;
    p.space = 0.7f; /* long tail to see the gate work */
    hv_init(st, FS, 2);
    hv_apply(st, &p);
    int n = FS * 3;
    float *buf = (float *)calloc((size_t)n * 2, sizeof(float));
    for (int i = 0; i < FS / 5; ++i) {
        float v = (float)(0.3 * sin(2.0 * M_PI * 500.0 * i / FS));
        buf[2 * i] = v; buf[2 * i + 1] = v;
    }
    float *buf2 = (float *)calloc((size_t)n * 2, sizeof(float));
    HvState *st2 = (HvState *)malloc(sizeof(HvState));
    p.gate_on = 0;
    hv_init(st2, FS, 2);
    hv_apply(st2, &p);
    for (int i = 0; i < FS / 5; ++i) {
        float v = (float)(0.3 * sin(2.0 * M_PI * 500.0 * i / FS));
        buf2[2 * i] = v; buf2[2 * i + 1] = v;
    }
    hv_process(st, buf, n);
    hv_process(st2, buf2, n);
    int from = FS / 5 + FS * 4 / 10; /* well after release */
    double eg = rms_of(buf, n, from, 0), en = rms_of(buf2, n, from, 0);
    printf("     auto gate: tail rms %.2g (gate on) vs %.2g (open)\n", eg, en);
    check(eg < en * 0.05, "auto gate closes the wet after the hold time");
    free(buf); free(buf2); free(st2); free(st);

    /* thickness / distance / character change the sound but stay bounded */
    for (int att = 0; att < 3; ++att) {
        void (*setter[])(HvPreset *) = { 0 };
        (void)setter;
        for (int val = 0; val < 2; ++val) {
            HvState *s2 = (HvState *)malloc(sizeof(HvState));
            HvPreset q;
            base(&q, 0.5f);
            if (att == 0) q.thickness = val ? 0.95f : 0.05f;
            if (att == 1) q.distance = val ? 0.95f : 0.05f;
            if (att == 2) { q.character = val ? 0.9f : 0.0f; q.space = 0.7f; }
            hv_init(s2, FS, 2);
            hv_apply(s2, &q);
            float *b2 = (float *)calloc((size_t)FS * 2, sizeof(float));
            b2[0] = 1.0f; b2[1] = 1.0f;
            hv_process(s2, b2, FS);
            double tail = rms_of(b2, FS, FS / 4, 0);
            printf("     %s=%s: tail rms %.4f\n",
                   att == 0 ? "thickness" : att == 1 ? "distance" : "character",
                   val ? "high" : "low", tail);
            check(tail > 0.0001 && tail < 5.0, "parameter extreme stays audible and bounded");
            free(b2); free(s2);
        }
    }
}

static void test_stability(void)
{
    printf("== stability sweep\n");
    int bad = 0;
    double worst = 0;
    for (int style = 0; style < HV_STYLE_COUNT; ++style) {
        for (int sp = 0; sp < 2; ++sp) {
            HvState *st = (HvState *)malloc(sizeof(HvState));
            HvPreset p;
            base(&p, sp ? 1.0f : 0.0f);
            p.style = style;
            p.decay_rate = 4.0f;
            p.character = 1.0f;
            p.thickness = 1.0f;
            p.distance = 1.0f;
            p.brightness = sp ? 0.0f : 1.0f;
            p.width = 2.0f;
            p.predelay_ms = 30.0f;
            p.decay_eq[0].enabled = 1; p.decay_eq[0].shape = HV_DECAY_BELL;
            p.decay_eq[0].freq = 800; p.decay_eq[0].gain_db = 18.0f; p.decay_eq[0].q = 2.0f;
            p.decay_eq[1].enabled = 1; p.decay_eq[1].shape = HV_DECAY_LOW_SHELF;
            p.decay_eq[1].freq = 120; p.decay_eq[1].gain_db = 12.0f;
            p.decay_eq[2].enabled = 1; p.decay_eq[2].shape = HV_DECAY_HIGH_SHELF;
            p.decay_eq[2].freq = 6000; p.decay_eq[2].gain_db = 10.0f;
            p.decay_eq[3].enabled = 1; p.decay_eq[3].shape = HV_DECAY_NOTCH;
            p.decay_eq[3].freq = 3000; p.decay_eq[3].gain_db = 18.0f; p.decay_eq[3].q = 8.0f;
            p.mix = 1.0f;
            hv_init(st, FS, 2);
            hv_apply(st, &p);
            int n = FS * 2;
            float *buf = (float *)malloc(sizeof(float) * 2 * n);
            unsigned rng = 7 + style * 3 + sp;
            for (int i = 0; i < n; ++i) {
                rng = rng * 1664525u + 1013904223u;
                float w = ((rng >> 8) * (1.0f / 16777216.0f)) * 2.0f - 1.0f;
                buf[2 * i] = w * 0.6f;
                buf[2 * i + 1] = -w * 0.6f;
            }
            hv_process(st, buf, n);
            for (int i = 0; i < 2 * n; ++i) {
                if (!(buf[i] == buf[i]) || fabsf(buf[i]) > 200.0f) bad++;
                if (fabsf(buf[i]) > worst) worst = fabsf(buf[i]);
            }
            free(buf); free(st);
        }
    }
    printf("     max settings (T60 40 s, +18 dB decay band, 3 styles, 2 spaces): peak %.2f\n", worst);
    check(bad == 0, "all extreme combinations finite and bounded");
}

int main(void)
{
    test_space_decay();
    test_brightness();
    test_decay_eq();
    test_post_eq();
    test_predelay_mix();
    test_width();
    test_freeze();
    test_duck_gate();
    test_stability();
    if (fails) printf("\n%d of %d FAILED\n", fails, checks); else printf("\nall %d checks passed\n", checks);
    return fails ? 1 : 0;
}
