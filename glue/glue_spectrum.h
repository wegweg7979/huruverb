/* glue_spectrum.h - the log-spaced analyser engine shared by the huruverb
 * family (huruverb, hurusat, flexeq). The FFT size and bin count are per
 * spec: 4096/96 for huruverb/hurusat, 4096/128 for flexeq. */

#ifndef GLUE_SPECTRUM_H
#define GLUE_SPECTRUM_H

#define GLUE_FFT_N        4096
#define GLUE_BINS         96
#define GLUE_FFT_N_MAX    4096
#define GLUE_BINS_MAX     128

typedef struct {
    int fs;
    int fft_n;
    int bins;
    int fill;
    float time[GLUE_FFT_N_MAX];
    float re[GLUE_FFT_N_MAX];
    float im[GLUE_FFT_N_MAX];
    float window[GLUE_FFT_N_MAX];
    float last_db[GLUE_BINS_MAX];
    /* FFT bin range for each log bin, computed once in init (they depend only on
     * fs/fft_n/bins): the push loop used to redo ~5 pow()s per bin per FFT. */
    int k0[GLUE_BINS_MAX], k1[GLUE_BINS_MAX];
    int primed;
} GlueSpec;

#ifdef __cplusplus
extern "C" {
#endif

void glue_spec_init(GlueSpec *sp, int fs, int fft_n, int bins);
void glue_spec_reset(GlueSpec *sp);
int  glue_spec_push(GlueSpec *sp, const float *mono, int frames, float *bins_db);
double glue_bin_freq(int b);

#ifdef __cplusplus
}
#endif

#endif