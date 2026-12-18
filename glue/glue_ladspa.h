/* glue_ladspa.h - the LADSPA run loop shared by the huruverb family. The
 * plugin owns the DSP/spec/shared/Plugin; this owns the chunk loop, bypass
 * skip, live-parameter/apply-RT, spectrum push, meter/level accumulation,
 * frame count and publish callback. */

#ifndef GLUE_LADSPA_H
#define GLUE_LADSPA_H

#include <stddef.h>

#include "glue_shared.h"
#include "glue_spectrum.h"

typedef struct {
    void *dsp;
    GlueSpec *spec_in, *spec_out;
    GlueShared *shared;
    float *in_buf, *mono_in, *mono_out;
    float *in_bins, *out_bins;
    void *preset_buf;
    size_t preset_size;
    unsigned *last_seq;
    unsigned long long *frames;
    int *bins_valid, *has_level;
    double *in_sq, *out_sq;
    int *meter_frames;
    float *in_level_db, *out_level_db;
    int *bypassed;
    float *bypass_port;
    unsigned chunk;

    void (*process)(void *dsp, float *buf, int n);
    void (*apply_rt)(void *dsp, const void *preset);
    void (*publish)(void *ctx);
    void *publish_ctx;
} GlueLadspa;

void glue_ladspa_run(GlueLadspa *g, float *inL, float *inR, float *outL, float *outR,
                     unsigned long samples);

#endif