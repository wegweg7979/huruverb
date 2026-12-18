/* glue_spectrum.h - the log-spaced analyser engine shared by the huruverb
 * family (huruverb, hurusat, and later flexeq). Fixed sizes match the
 * huruverb/hurusat FFT (4096) and bin count (96); the flexeq pass can widen
 * these or add a parameterised variant. */

#ifndef GLUE_SPECTRUM_H
#define GLUE_SPECTRUM_H

#define GLUE_FFT_N 4096
#define GLUE_BINS  96

typedef struct {
    int fs;
    int fill;
    float time[GLUE_FFT_N];
    float re[GLUE_FFT_N];
    float im[GLUE_FFT_N];
    float window[GLUE_FFT_N];
    float last_db[GLUE_BINS];
    int primed;
} GlueSpec;

void glue_spec_init(GlueSpec *sp, int fs);
void glue_spec_reset(GlueSpec *sp);
int  glue_spec_push(GlueSpec *sp, const float *mono, int frames, float *bins_db);
double glue_bin_freq(int b);

#endif