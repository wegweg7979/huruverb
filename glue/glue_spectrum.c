/* glue_spectrum.c - the FFT/log-bin engine, factored out of huruverb_shared.c
 * so huruverb/hurusat (and later flexeq) share one implementation. */

#include "glue_spectrum.h"

#include <math.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

static void fft_radix2(float *re, float *im, int n)
{
    for (int i = 0, j = 0; i < n; ++i) {
        if (i < j) {
            float tr = re[i], ti = im[i];
            re[i] = re[j]; im[i] = im[j];
            re[j] = tr; im[j] = ti;
        }
        int bit = n >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
    }
    for (int len = 2; len <= n; len <<= 1) {
        const double ang = -2.0 * M_PI / (double)len;
        const float wr = (float)cos(ang), wi = (float)sin(ang);
        for (int i = 0; i < n; i += len) {
            float cr = 1.0f, ci = 0.0f;
            for (int k = 0; k < len / 2; ++k) {
                const int a = i + k, b = i + k + len / 2;
                const float xr = re[b] * cr - im[b] * ci;
                const float xi = re[b] * ci + im[b] * cr;
                re[b] = re[a] - xr; im[b] = im[a] - xi;
                re[a] += xr; im[a] += xi;
                const float ncr = cr * wr - ci * wi;
                ci = cr * wi + ci * wr;
                cr = ncr;
            }
        }
    }
}

double glue_bin_freq(int b)
{
    const double lo = 20.0, hi = 20000.0;
    if (b < 0) b = 0;
    if (b >= GLUE_BINS) b = GLUE_BINS - 1;
    return lo * pow(hi / lo, (double)b / (double)(GLUE_BINS - 1));
}

static int bin_index_for(double f, int fs, int n)
{
    int k = (int)(f * (double)n / (double)fs + 0.5);
    if (k < 1) k = 1;
    if (k > n / 2 - 1) k = n / 2 - 1;
    return k;
}

void glue_spec_init(GlueSpec *sp, int fs)
{
    memset(sp, 0, sizeof(*sp));
    sp->fs = fs > 0 ? fs : 48000;
    for (int i = 0; i < GLUE_FFT_N; ++i)
        sp->window[i] = 0.5f - 0.5f * cosf(2.0f * (float)M_PI * (float)i / (float)(GLUE_FFT_N - 1));
    glue_spec_reset(sp);
}

void glue_spec_reset(GlueSpec *sp)
{
    sp->fill = 0;
    sp->primed = 0;
    for (int b = 0; b < GLUE_BINS; ++b) sp->last_db[b] = -120.0f;
}

int glue_spec_push(GlueSpec *sp, const float *mono, int frames, float *bins_db)
{
    int produced = 0;
    int i = 0;
    while (i < frames) {
        int take = GLUE_FFT_N - sp->fill;
        if (take > frames - i) take = frames - i;
        memcpy(&sp->time[sp->fill], &mono[i], (size_t)take * sizeof(float));
        sp->fill += take;
        i += take;
        if (sp->fill < GLUE_FFT_N) break;

        for (int k = 0; k < GLUE_FFT_N; ++k) {
            sp->re[k] = sp->time[k] * sp->window[k];
            sp->im[k] = 0.0f;
        }
        fft_radix2(sp->re, sp->im, GLUE_FFT_N);

        const int n = GLUE_FFT_N;
        for (int b = 0; b < GLUE_BINS; ++b) {
            double f0 = glue_bin_freq(b);
            double f1 = (b + 1 < GLUE_BINS) ? glue_bin_freq(b + 1) : 20000.0;
            if (b > 0) f0 = sqrt(glue_bin_freq(b - 1) * f0);
            if (b + 1 < GLUE_BINS) f1 = sqrt(glue_bin_freq(b + 1) * glue_bin_freq(b));
            int k0 = bin_index_for(f0, sp->fs, n);
            int k1 = bin_index_for(f1, sp->fs, n);
            if (k1 < k0) k1 = k0;
            double p2 = 0.0;
            for (int k = k0; k <= k1; ++k) {
                double m2 = (double)sp->re[k] * sp->re[k] + (double)sp->im[k] * sp->im[k];
                if (m2 > p2) p2 = m2;
            }
            double amp = 4.0 * sqrt(p2) / (double)n;
            double db = 20.0 * log10(amp > 1e-10 ? amp : 1e-10);
            float prev = sp->last_db[b];
            float decayed = prev - 2.0f;
            float val = db > (double)decayed ? (float)db : decayed;
            if (val < -120.0f) val = -120.0f;
            sp->last_db[b] = val;
            bins_db[b] = val;
        }
        sp->primed = 1;
        sp->fill = 0;
        produced = 1;
    }
    return produced;
}