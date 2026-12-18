/* huruverb_shared.h - the one definition of the GUI <-> engine state.
 *
 * Both sides include this header and map the same file in $XDG_RUNTIME_DIR:
 *   - the GUI writes the full preset under a seqlock (`seq`);
 *   - the engine (in-process audio thread now, LADSPA plugin later) reads it
 *     per block and publishes back the input/output spectrum and levels under
 *     `pseq`.
 */
#ifndef HURUVERB_SHARED_H
#define HURUVERB_SHARED_H

#include <stddef.h>
#include <stdint.h>

#include "glue_spectrum.h"
#include "huruverb_dsp.h"

#define HV_BINS        GLUE_BINS
#define HV_FFT_N       GLUE_FFT_N
#define HV_SHARED_MAGIC 0x48565632u /* "HVV2" (schema bumped: bypassed flag) */
#define HV_SCHEMA       2u
#define HV_SHARED_SIZE  (1u * 1024u * 1024u)

typedef struct {
    unsigned int magic;
    int fs;
    uint32_t schema;

    /* ---- parameters, written by the GUI under `seq` ---- */
    volatile unsigned int seq;
    HvPreset preset;

    /* ---- what the engine is doing, written under `pseq` ---- */
    volatile unsigned int pseq;
    int running;
    int bypassed;             /* set by the plugin while its bypass port is up */
    unsigned long long frames;
    float in_level_db, out_level_db;
    float in_bins_db[HV_BINS];
    float out_bins_db[HV_BINS];
} HvShared;

#ifdef __cplusplus
extern "C" {
#endif

int hv_shared_default_path(char *buf, size_t n);
HvShared *hv_shared_open(const char *path, int create);
void hv_shared_close(HvShared *sh);
int hv_shared_initialised(const HvShared *sh);
int hv_shared_read_params(const HvShared *sh, HvPreset *out);
void hv_shared_write_params(HvShared *sh, const HvPreset *p);

/* Print/save a preset in the .sat text format. */
int hv_preset_save_file(const char *path, const HvPreset *p);

/* Log-spaced spectrum engine (shared by the GUI analyser; no alloc at run). */
typedef GlueSpec HvSpec;

static inline void hv_spec_init(HvSpec *sp, int fs) { glue_spec_init(sp, fs, GLUE_FFT_N, GLUE_BINS); }
static inline void hv_spec_reset(HvSpec *sp) { glue_spec_reset(sp); }
static inline int hv_spec_push(HvSpec *sp, const float *mono, int frames,
                              float *bins_db)
{ return glue_spec_push(sp, mono, frames, bins_db); }
static inline double hv_bin_freq(int b) { return glue_bin_freq(b); }

#ifdef __cplusplus
}
#endif
#endif
