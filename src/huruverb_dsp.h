/* huruverb_dsp.h - algorithmic reverb DSP core (pure C, no dependencies).
 *
 * Clean-room approximation of a modern algorithmic reverb in the spirit of
 * FabFilter Pro-R 2: stepless Space across 12 room models (200 ms .. 10 s),
 * Decay Rate 25..400 %, Style (Modern/Vintage/Plate), Predelay, Character
 * (modulation/early reflections/late echoes), Thickness (density + saturation),
 * Distance, Brightness, Stereo Width, Ducking, Auto Gate, Freeze, Mix, input/
 * output level, a 6-band Decay Rate EQ (decay per frequency) and a 6-band
 * Post EQ.
 */
#ifndef HURUVERB_DSP_H
#define HURUVERB_DSP_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define HV_MAX_BANDS   6
#define HV_LINES       8      /* delay lines per channel */
#define HV_MAX_LINE    24576  /* 128 ms @192k: line delay + modulation fit */
#define HV_AP_STAGES   4
#define HV_AP_MAX      16384  /* 85 ms @192k */
#define HV_IN_RING     131072 /* 682 ms @192k: 500 ms predelay + ER taps */

typedef enum {
    HV_MODERN = 0,
    HV_VINTAGE,
    HV_PLATE,
    HV_STYLE_COUNT
} HvStyle;

typedef enum {
    HV_DECAY_BELL = 0,
    HV_DECAY_LOW_SHELF,
    HV_DECAY_HIGH_SHELF,
    HV_DECAY_NOTCH,
    HV_DECAY_SHAPE_COUNT
} HvDecayShape;

typedef enum {
    HV_POST_BELL = 0,
    HV_POST_LOW_SHELF,
    HV_POST_HIGH_SHELF,
    HV_POST_LOW_CUT,
    HV_POST_HIGH_CUT,
    HV_POST_SHAPE_COUNT
} HvPostShape;

typedef struct {
    int   enabled;        /* 0/1 */
    int   shape;          /* HvDecayShape */
    float freq;           /* Hz */
    float gain_db;        /* decay: dB in decay-time multiplier (M = 10^(gain/20)) */
    float q;
} HvDecayBand;

typedef struct {
    int   enabled;
    int   shape;          /* HvPostShape */
    float freq;           /* Hz */
    float gain_db;        /* dB (ignored for cuts) */
    float q;              /* ignored for shelves/cuts (fixed) */
} HvPostBand;

typedef struct {
    int   style;          /* HvStyle */
    float space;          /* 0..1: 12 room models, 200 ms .. 10 s */
    float decay_rate;     /* 0.25..4.0 */
    float predelay_ms;    /* 0..500 */
    float character;      /* 0..1 */
    float thickness;      /* 0..1 (0.5 neutral) */
    float distance;       /* 0..1 */
    float brightness;     /* 0..1 (0.5 neutral) */
    float width;          /* 0..2 (0 mono, 1 true stereo, >1 side boost) */
    float ducking_db;     /* 0..24 */
    int   gate_on;        /* auto gate on/off */
    float gate_hold_ms;   /* 0..500 */
    int   freeze;         /* 0/1 */
    float mix;            /* 0..1 */
    float input_db;       /* -24..+24 */
    float output_db;      /* -24..+24 */
    HvDecayBand decay_eq[HV_MAX_BANDS];
    HvPostBand  post_eq[HV_MAX_BANDS];
} HvPreset;

/* ---- biquads (double coefficients even in the float audio path) ---- */
typedef struct { double b0, b1, b2, a1, a2; } HvBqC;
typedef struct { double z1, z2; } HvBqS;

typedef struct {
    int fs, ch;
    HvPreset cur;
    float t60_base;        /* base decay from Space, s */
    float room_size;       /* delay length scale */
    float damp_hf_ratio;   /* HF decay multiplier from Brightness */

    /* parameter targets + smoothed current values */
    double tgt_delay[2][HV_LINES];
    double cur_delay[2][HV_LINES];
    double tgt_g[2][HV_LINES];
    double cur_g[2][HV_LINES];
    double g_lp;           /* one-pole coefficient for parameter smoothing */

    /* real-time smoothing: target preset + filter targets, blended at the
     * control rate so parameter changes do not re-design coefficients at once */
    HvPreset tgt;
    int rt_ready;
    int rt_active;
    HvBqC fb_tgt[2][HV_LINES][HV_MAX_BANDS + 1];
    int fb_n_tgt[2][HV_LINES];
    HvBqC post_tgt[HV_MAX_BANDS];
    int post_n_tgt;

    /* feedback loop filters: up to 6 decay bands + 1 brightness shelf */
    HvBqC fb_c[2][HV_LINES][HV_MAX_BANDS + 1];
    HvBqS fb_s[2][HV_LINES][HV_MAX_BANDS + 1];
    int   fb_n[2][HV_LINES];

    /* post EQ per channel */
    HvBqC post_c[HV_MAX_BANDS];
    HvBqS post_s[2][HV_MAX_BANDS];
    int   post_n;

    /* audio buffers */
    float line[2][HV_LINES][HV_MAX_LINE];
    int   line_pos[2][HV_LINES];

    float apbuf[2][HV_AP_STAGES][HV_AP_MAX];
    int   ap_pos[2][HV_AP_STAGES];
    float ap_g;

    float in_ring[2][HV_IN_RING];
    int   in_pos[2];

    float er_lp[2];
    double er_lp_a;

    /* modulation LFOs */
    double lfo_phase[HV_LINES];
    double lfo_inc[HV_LINES];
    double mod_depth;      /* samples */

    /* ducking / gate envelopes */
    float duck_env;
    float duck_gain;
    double duck_att, duck_rel;
    float gate_env;
    float gate_gain;
    int   gate_hold_cnt;
    double gate_att, gate_rel;
    double gate_thresh;
} HvState;

/* ---- lifecycle ---- */
int  hv_init(HvState *s, int fs, int ch);
void hv_apply(HvState *s, const HvPreset *p);
/* Same as hv_apply but smooths preset changes over ~10 ms and slews filter
 * coefficients over ~5 ms instead of re-designing them immediately. The first
 * call after init applies the preset instantly (matching the CLI/harness). */
void hv_apply_rt(HvState *s, const HvPreset *p);
/* Process `frames` interleaved stereo frames in place. */
void hv_process(HvState *s, float *buf, int frames);

/* Room model names (12), and the Space -> base T60/size mapping. */
const char *hv_room_name(int i);
const char *hv_style_name(int style);
int hv_style_from_name(const char *name);
float hv_space_t60(float space);
float hv_space_size(float space);

/* Decay/Post EQ evaluation in dB at a frequency (for the GUI curve display). */
float hv_decay_curve_db(const HvPreset *p, float freq);
float hv_post_curve_db(const HvPreset *p, float freq);

/* ---- presets ---- */
void hv_preset_default(HvPreset *p);
void hv_preset_clamp(HvPreset *p);
int  hv_preset_parse_file(const char *path, HvPreset *p, char *err, size_t errn);
int  hv_preset_path(const char *name, char *buf, size_t n);
int  hv_preset_save_file(const char *path, const HvPreset *p);
void hv_preset_print(const HvPreset *p, void (*out)(const char *line, void *ud), void *ud);

#ifdef __cplusplus
}
#endif
#endif
