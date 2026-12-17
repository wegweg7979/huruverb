/* huruverb_shared.c - mmap state file with seqlock handoff (params out,
 * spectrum back) and the log-spaced spectrum engine for the analyser. */
#include "huruverb_shared.h"

#include <fcntl.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define HV_SHARED_SIZE (1u * 1024u * 1024u)

int hv_shared_default_path(char *buf, size_t n)
{
    const char *explicit_path = getenv("HURUVERB_SHARED");
    if (explicit_path && *explicit_path)
        return snprintf(buf, n, "%s", explicit_path) < (int)n ? 0 : -1;
    const char *runtime = getenv("XDG_RUNTIME_DIR");
    if (!runtime || !*runtime) return -1;
    return snprintf(buf, n, "%s/huruverb-%ld.shared", runtime, (long)getuid()) < (int)n ? 0 : -1;
}

HvShared *hv_shared_open(const char *path, int create)
{
    if (!path || !*path) return NULL;
    int flags = create ? (O_RDWR | O_CREAT) : O_RDWR;
    int fd = open(path, flags, 0600);
    if (fd < 0) return NULL;

    struct stat st;
    if (fstat(fd, &st) != 0) { close(fd); return NULL; }
    if ((size_t)st.st_size < sizeof(HvShared)) {
        if (!create) { close(fd); return NULL; }
        if (ftruncate(fd, (off_t)HV_SHARED_SIZE) != 0) { close(fd); return NULL; }
    }

    void *mem = mmap(NULL, HV_SHARED_SIZE, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    close(fd);
    if (mem == MAP_FAILED) return NULL;

    HvShared *sh = (HvShared *)mem;
    if (create && sh->magic != HV_SHARED_MAGIC) {
        memset(sh, 0, sizeof(*sh));
        hv_preset_default(&sh->preset);
        sh->magic = HV_SHARED_MAGIC;
        sh->seq = 0;
        sh->pseq = 0;
        __atomic_thread_fence(__ATOMIC_SEQ_CST);
    }
    if (sh->magic != HV_SHARED_MAGIC) {
        munmap(mem, HV_SHARED_SIZE);
        return NULL;
    }
    return sh;
}

void hv_shared_close(HvShared *sh)
{
    if (sh) munmap(sh, HV_SHARED_SIZE);
}

int hv_shared_initialised(const HvShared *sh)
{
    if (!sh || sh->magic != HV_SHARED_MAGIC) return 0;
    unsigned seq = __atomic_load_n(&sh->seq, __ATOMIC_ACQUIRE);
    return seq != 0;
}

int hv_shared_read_params(const HvShared *sh, HvPreset *out)
{
    if (!sh || !out || sh->magic != HV_SHARED_MAGIC) return 0;
    for (int attempt = 0; attempt < 8; ++attempt) {
        unsigned s1 = __atomic_load_n(&sh->seq, __ATOMIC_ACQUIRE);
        if (s1 & 1u) continue;
        __atomic_thread_fence(__ATOMIC_ACQUIRE);
        HvPreset tmp = sh->preset;
        __atomic_thread_fence(__ATOMIC_ACQUIRE);
        unsigned s2 = __atomic_load_n(&sh->seq, __ATOMIC_ACQUIRE);
        if (s1 != s2) continue;
        *out = tmp;
        return 1;
    }
    return 0;
}

void hv_shared_write_params(HvShared *sh, const HvPreset *p)
{
    if (!sh || !p || sh->magic != HV_SHARED_MAGIC) return;
    HvPreset tmp = *p;
    hv_preset_clamp(&tmp);
    unsigned s = __atomic_load_n(&sh->seq, __ATOMIC_RELAXED);
    __atomic_store_n(&sh->seq, s + 1, __ATOMIC_RELEASE); /* odd = writing */
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    sh->preset = tmp;
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    __atomic_store_n(&sh->seq, s + 2, __ATOMIC_RELEASE); /* even = done */
}

/* ---- spectrum engine ----------------------------------------------------- */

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

double hv_bin_freq(int b)
{
    const double lo = 20.0, hi = 20000.0;
    if (b < 0) b = 0;
    if (b >= HV_BINS) b = HV_BINS - 1;
    return lo * pow(hi / lo, (double)b / (double)(HV_BINS - 1));
}

static int bin_index_for(double f, int fs, int n)
{
    int k = (int)(f * (double)n / (double)fs + 0.5);
    if (k < 1) k = 1;
    if (k > n / 2 - 1) k = n / 2 - 1;
    return k;
}

void hv_spec_init(HvSpec *sp, int fs)
{
    memset(sp, 0, sizeof(*sp));
    sp->fs = fs > 0 ? fs : 48000;
    for (int i = 0; i < HV_FFT_N; ++i)
        sp->window[i] = 0.5f - 0.5f * cosf(2.0f * (float)M_PI * (float)i / (float)(HV_FFT_N - 1));
    hv_spec_reset(sp);
}

void hv_spec_reset(HvSpec *sp)
{
    sp->fill = 0;
    sp->primed = 0;
    for (int b = 0; b < HV_BINS; ++b) sp->last_db[b] = -120.0f;
}

int hv_spec_push(HvSpec *sp, const float *mono, int frames, float *bins_db)
{
    int produced = 0;
    int i = 0;
    while (i < frames) {
        int take = HV_FFT_N - sp->fill;
        if (take > frames - i) take = frames - i;
        memcpy(&sp->time[sp->fill], &mono[i], (size_t)take * sizeof(float));
        sp->fill += take;
        i += take;
        if (sp->fill < HV_FFT_N) break;

        for (int k = 0; k < HV_FFT_N; ++k) {
            sp->re[k] = sp->time[k] * sp->window[k];
            sp->im[k] = 0.0f;
        }
        fft_radix2(sp->re, sp->im, HV_FFT_N);

        const int n = HV_FFT_N;
        for (int b = 0; b < HV_BINS; ++b) {
            double f0 = hv_bin_freq(b);
            double f1 = (b + 1 < HV_BINS) ? hv_bin_freq(b + 1) : 20000.0;
            if (b > 0) f0 = sqrt(hv_bin_freq(b - 1) * f0);
            if (b + 1 < HV_BINS) f1 = sqrt(hv_bin_freq(b + 1) * hv_bin_freq(b));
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
