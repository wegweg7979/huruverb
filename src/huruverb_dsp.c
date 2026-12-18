/* huruverb_dsp.c - algorithmic reverb core (FDN + diffusion + early
 * reflections + decay EQ in the feedback loop), pure C.
 */
#include "huruverb_dsp.h"

#include <math.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

static double clampd(double x, double lo, double hi)
{
    return x < lo ? lo : (x > hi ? hi : x);
}

static float clampf(float x, float lo, float hi)
{
    if (!(x == x)) return lo;
    return x < lo ? lo : (x > hi ? hi : x);
}

/* ---- room models: 12 sofas across 200 ms .. 10 s --------------------------- */
typedef struct { const char *name; float t60; float size; } Room;
static const Room kRooms[12] = {
    { "Ambience",    0.20f, 0.12f },
    { "Booth",       0.32f, 0.17f },
    { "Small Room",  0.48f, 0.23f },
    { "Bedroom",     0.68f, 0.31f },
    { "Studio",      0.90f, 0.42f },
    { "Live Room",   1.25f, 0.55f },
    { "Wood Room",   1.70f, 0.70f },
    { "Chamber",     2.30f, 0.86f },
    { "Theater",     3.20f, 1.04f },
    { "Concert Hall", 4.80f, 1.20f },
    { "Cathedral",   7.00f, 1.38f },
    { "Hangar",     10.00f, 1.55f },
};

const char *hv_room_name(int i)
{
    if (i < 0) i = 0;
    if (i >= 12) i = 11;
    return kRooms[i].name;
}

static void space_lookup(float space, float *t60, float *size)
{
    space = clampf(space, 0.0f, 1.0f);
    float x = space * 11.0f;
    int i = (int)x;
    if (i > 10) i = 10;
    float f = x - (float)i;
    /* T60 in log domain, size linearly */
    double t = exp(log((double)kRooms[i].t60) * (1.0 - f) +
                   log((double)kRooms[i + 1].t60) * f);
    *t60 = (float)t;
    *size = kRooms[i].size * (1.0f - f) + kRooms[i + 1].size * f;
}

float hv_space_t60(float space)
{
    float t, s;
    space_lookup(space, &t, &s);
    return t;
}

float hv_space_size(float space)
{
    float t, s;
    space_lookup(space, &t, &s);
    return s;
}

/* ---- biquads (double coefficients, double state) --------------------------- */
static void bq_identity(HvBqC *c)
{
    c->b0 = 1; c->b1 = 0; c->b2 = 0; c->a1 = 0; c->a2 = 0;
}

static void bq_norm(HvBqC *c, double b0, double b1, double b2,
                    double a0, double a1, double a2)
{
    c->b0 = b0 / a0; c->b1 = b1 / a0; c->b2 = b2 / a0;
    c->a1 = a1 / a0; c->a2 = a2 / a0;
}

static void bq_bell(HvBqC *c, double fc, double q, double gain_db, int fs)
{
    if (fabs(gain_db) < 1e-9) { bq_identity(c); return; }
    double f = clampd(fc, 10.0, 0.45 * fs);
    double w0 = 2.0 * M_PI * f / (double)fs;
    double cs = cos(w0), sn = sin(w0);
    double A = pow(10.0, gain_db / 40.0);
    double alpha = sn / (2.0 * clampd(q, 0.05, 50.0));
    bq_norm(c, 1 + alpha * A, -2 * cs, 1 - alpha * A,
            1 + alpha / A, -2 * cs, 1 - alpha / A);
}

static void bq_shelf(HvBqC *c, double fc, double q, double gain_db, int fs, int high)
{
    if (fabs(gain_db) < 1e-9) { bq_identity(c); return; }
    double f = clampd(fc, 10.0, 0.45 * fs);
    double w0 = 2.0 * M_PI * f / (double)fs;
    double cs = cos(w0), sn = sin(w0);
    double A = pow(10.0, gain_db / 40.0);
    double alpha = sn / (2.0 * clampd(q, 0.05, 50.0));
    double sqA = sqrt(A);
    double b0, b1, b2, a0, a1, a2;
    if (!high) {
        b0 = A * ((A + 1) - (A - 1) * cs + 2 * sqA * alpha);
        b1 = 2 * A * ((A - 1) - (A + 1) * cs);
        b2 = A * ((A + 1) - (A - 1) * cs - 2 * sqA * alpha);
        a0 = (A + 1) + (A - 1) * cs + 2 * sqA * alpha;
        a1 = -2 * ((A - 1) + (A + 1) * cs);
        a2 = (A + 1) + (A - 1) * cs - 2 * sqA * alpha;
    } else {
        b0 = A * ((A + 1) + (A - 1) * cs + 2 * sqA * alpha);
        b1 = -2 * A * ((A - 1) + (A + 1) * cs);
        b2 = A * ((A + 1) + (A - 1) * cs - 2 * sqA * alpha);
        a0 = (A + 1) - (A - 1) * cs + 2 * sqA * alpha;
        a1 = 2 * ((A - 1) - (A + 1) * cs);
        a2 = (A + 1) - (A - 1) * cs - 2 * sqA * alpha;
    }
    bq_norm(c, b0, b1, b2, a0, a1, a2);
}

static void bq_hp(HvBqC *c, double fc, double q, int fs)
{
    double f = clampd(fc, 10.0, 0.45 * fs);
    double w0 = 2.0 * M_PI * f / (double)fs;
    double cs = cos(w0), sn = sin(w0);
    double alpha = sn / (2.0 * q);
    bq_norm(c, (1 + cs) * 0.5, -(1 + cs), (1 + cs) * 0.5,
            1 + alpha, -2 * cs, 1 - alpha);
}

static void bq_lp(HvBqC *c, double fc, double q, int fs)
{
    double f = clampd(fc, 10.0, 0.45 * fs);
    double w0 = 2.0 * M_PI * f / (double)fs;
    double cs = cos(w0), sn = sin(w0);
    double alpha = sn / (2.0 * q);
    bq_norm(c, (1 - cs) * 0.5, 1 - cs, (1 - cs) * 0.5,
            1 + alpha, -2 * cs, 1 - alpha);
}

static inline double bq_tick(const HvBqC *c, HvBqS *s, double x)
{
    double y = c->b0 * x + s->z1;
    s->z1 = c->b1 * x - c->a1 * y + s->z2;
    s->z2 = c->b2 * x - c->a2 * y;
    return y;
}

/* Magnitude response in dB of a biquad at frequency f (for curve displays). */
static double bq_mag_db(const HvBqC *c, double f, int fs)
{
    double w = 2.0 * M_PI * f / (double)fs;
    double c1 = cos(w), s1 = sin(w), c2 = cos(2 * w), s2 = sin(2 * w);
    double nre = c->b0 + c->b1 * c1 + c->b2 * c2;
    double nim = -(c->b1 * s1 + c->b2 * s2);
    double dre = 1.0 + c->a1 * c1 + c->a2 * c2;
    double dim = -(c->a1 * s1 + c->a2 * s2);
    double num = nre * nre + nim * nim;
    double den = dre * dre + dim * dim;
    return 10.0 * log10((num + 1e-30) / (den + 1e-30));
}

/* ---- shared frequency layout for the loop EQ ----------------------------- */

/* Map a decay band's user gain to the per-pass loop-filter gain. A band with
 * gain +6 dB is a decay-time multiplier M=2 at its centre; the loop filter gain
 * is (per-pass attenuation) * (1 - 1/M) dB, tiny because one pass is a fraction
 * of the decay. */
static double decay_loop_gain_db(const HvDecayBand *b, double att_db)
{
    double M;
    if (b->shape == HV_DECAY_NOTCH) M = pow(10.0, -fabs((double)b->gain_db) / 20.0);
    else M = pow(10.0, (double)b->gain_db / 20.0);
    if (M < 0.05) M = 0.05;
    return att_db * (1.0 - 1.0 / M);
}

/* ---- tuning constants ----------------------------------------------------- */
static const double kLineBase[HV_LINES] = {
    1123.0, 1349.0, 1601.0, 1831.0, 2089.0, 2377.0, 2659.0, 2953.0
}; /* samples at 48 kHz: ~23..61 ms */
static const double kErMs[6] = { 7.1, 11.3, 17.9, 23.7, 31.1, 41.9 };
static const double kErGain[6] = { 0.075, -0.058, 0.048, -0.037, 0.030, -0.022 };
static const double kInj[HV_LINES] = { 0.5, -0.5, 0.5, -0.5, 0.5, -0.5, 0.5, -0.5 };
static const double kTankScale = 0.30;

int hv_init(HvState *s, int fs, int ch)
{
    memset(s, 0, sizeof(*s));
    s->fs = fs > 0 ? fs : 48000;
    s->ch = ch == 1 ? 1 : 2;
    s->duck_env = 0.0f;
    s->duck_gain = 1.0f;
    s->gate_env = 0.0f;
    s->gate_gain = 1.0f;
    s->gate_thresh = 0.0045; /* ~-47 dBFS amplitude */
    for (int i = 0; i < HV_LINES; ++i) s->lfo_phase[i] = 0.13 * i;
    HvPreset def;
    hv_preset_default(&def);
    hv_apply(s, &def);
    for (int c = 0; c < 2; ++c)
        for (int i = 0; i < HV_LINES; ++i) s->cur_delay[c][i] = s->tgt_delay[c][i],
            s->cur_g[c][i] = s->tgt_g[c][i];
    s->rt_ready = 0; /* first hv_apply_rt after init applies instantly */
    return 0;
}

/* ---- parameter smoothing ---------------------------------------------- */
#define HV_CTRL 64

static void hv_blend_preset(HvPreset *d, const HvPreset *s, float a)
{
    if (a <= 0.0f) return;
    if (a >= 1.0f) { *d = *s; return; }
#define BL(f) d->f = d->f + (s->f - d->f) * a
    BL(space); BL(decay_rate); BL(predelay_ms); BL(character); BL(thickness);
    BL(distance); BL(brightness); BL(width); BL(ducking_db); BL(gate_hold_ms);
    BL(mix); BL(input_db); BL(output_db);
    d->style = (a > 0.5f ? s->style : d->style);
    d->gate_on = (a > 0.5f ? s->gate_on : d->gate_on);
    d->freeze = (a > 0.5f ? s->freeze : d->freeze);
    for (int b = 0; b < HV_MAX_BANDS; ++b) {
        d->decay_eq[b].enabled = (a > 0.5f ? s->decay_eq[b].enabled : d->decay_eq[b].enabled);
        d->decay_eq[b].shape = (a > 0.5f ? s->decay_eq[b].shape : d->decay_eq[b].shape);
        BL(decay_eq[b].freq); BL(decay_eq[b].gain_db); BL(decay_eq[b].q);
        d->post_eq[b].enabled = (a > 0.5f ? s->post_eq[b].enabled : d->post_eq[b].enabled);
        d->post_eq[b].shape = (a > 0.5f ? s->post_eq[b].shape : d->post_eq[b].shape);
        BL(post_eq[b].freq); BL(post_eq[b].gain_db); BL(post_eq[b].q);
    }
#undef BL
}

static void hv_update_derived(HvState *s, const HvPreset *p)
{
    const int fs = s->fs;
    float t60, size;
    space_lookup(p->space, &t60, &size);
    t60 *= p->decay_rate;
    if (p->style == HV_PLATE) size *= 0.55f;
    if (p->style == HV_VINTAGE) size *= 1.05f;
    s->t60_base = clampf(t60, 0.05f, 30.0f);
    s->room_size = clampf(size, 0.08f, 1.6f);

    /* Brightness: HF decay multiplier (0.25x at 0, 1x at 0.5, 4x at 1) */
    s->damp_hf_ratio = (float)pow(4.0, ((double)p->brightness - 0.5) * 2.0);

    double apg = 0.35 + 0.40 * p->thickness + (p->style == HV_PLATE ? 0.15 : 0.0)
               + 0.05 * p->distance;
    s->ap_g = (float)clampd(apg, 0.0, 0.82);
    double base_mod = (p->style == HV_VINTAGE ? 0.0006 : 0.0)
                    + (p->style == HV_PLATE ? 0.0003 : 0.0);
    s->mod_depth = (base_mod + (double)p->character * 0.0015) * (double)s->fs;
    for (int i = 0; i < HV_LINES; ++i)
        s->lfo_inc[i] = 2.0 * M_PI * (0.13 + 0.071 * i) / (double)s->fs;

    s->duck_att = exp(-1.0 / (0.005 * (double)fs));
    s->duck_rel = exp(-1.0 / (0.120 * (double)fs));
    s->gate_att = exp(-1.0 / (0.0005 * (double)fs));
    s->gate_rel = exp(-1.0 / (0.020 * (double)fs));

    double er_cut = 12000.0 * pow(0.125, (double)p->distance); /* 12k -> 1.5k */
    s->er_lp_a = 1.0 - exp(-2.0 * M_PI * er_cut / (double)fs);
    s->g_lp = exp(-1.0 / (0.020 * (double)fs));
}

static void hv_update_delay_targets(HvState *s, const HvPreset *p)
{
    const double fsr = (double)s->fs / 48000.0;
    for (int c = 0; c < 2; ++c) {
        for (int i = 0; i < HV_LINES; ++i) {
            double D = kLineBase[i] * (double)s->room_size * fsr;
            if (D < 16.0) D = 16.0;
            if (D > HV_MAX_LINE - 256.0) D = HV_MAX_LINE - 256.0;
            s->tgt_delay[c][i] = D;
            double g = pow(10.0, -3.0 * D / (s->t60_base * (double)s->fs));
            if (g > 0.9995) g = 0.9995;
            if (p->freeze) g = 0.99999;
            s->tgt_g[c][i] = g;
        }
    }
}

static void hv_design_fb_post(HvState *s, const HvPreset *p,
                             HvBqC fb[2][HV_LINES][HV_MAX_BANDS + 1],
                             int fb_n[2][HV_LINES],
                             HvBqC post[HV_MAX_BANDS], int *post_n)
{
    /* Feedback loop filters per line: decay bands + brightness shelf. */
    for (int c = 0; c < 2; ++c) {
        for (int i = 0; i < HV_LINES; ++i) {
            const double g = s->tgt_g[c][i];
            if (p->freeze) {
                /* frozen tank: no damping, all filters bypassed */
                fb_n[c][i] = 0;
                continue;
            }
            double att = -20.0 * log10(g);
            double fdb[HV_MAX_BANDS + 1];
            int bands = 0;
            for (int b = 0; b < HV_MAX_BANDS; ++b) {
                if (!p->decay_eq[b].enabled) continue;
                fdb[bands] = decay_loop_gain_db(&p->decay_eq[b], att);
                bands++;
            }
            /* brightness high shelf at 2.5 kHz */
            fdb[bands] = att * (1.0 - 1.0 / (double)s->damp_hf_ratio);
            const int shelf_slot = bands;
            bands++;

            double boost = 0.0;
            for (int b = 0; b < bands; ++b)
                if (fdb[b] > 0.0) boost += fdb[b];
            double comp = boost > 0.0 ? pow(10.0, -boost / 20.0) : 1.0;
            double gg = g * comp;
            double att2 = -20.0 * log10(gg);
            double scale = att2 / (att > 1e-12 ? att : 1e-12);
            for (int b = 0; b < bands; ++b) fdb[b] *= scale;

            int slot = 0;
            for (int b = 0, k = 0; b < HV_MAX_BANDS; ++b) {
                if (!p->decay_eq[b].enabled) continue;
                const HvDecayBand *db = &p->decay_eq[b];
                HvBqC *co = &fb[c][i][slot++];
                if (db->shape == HV_DECAY_LOW_SHELF)
                    bq_shelf(co, db->freq, 0.7071, fdb[k], s->fs, 0);
                else if (db->shape == HV_DECAY_HIGH_SHELF)
                    bq_shelf(co, db->freq, 0.7071, fdb[k], s->fs, 1);
                else /* bell and notch are both bells; notch maps to negative gain */
                    bq_bell(co, db->freq, db->q, fdb[k], s->fs);
                k++;
            }
            {
                HvBqC *co = &fb[c][i][slot++];
                bq_shelf(co, 2500.0, 0.7071, fdb[shelf_slot], s->fs, 1);
            }
            fb_n[c][i] = slot;
            /* The compressed gain (EQ makeup) is the actual loop gain. */
            s->tgt_g[c][i] = gg;
        }
    }

    /* Post EQ */
    *post_n = 0;
    for (int b = 0; b < HV_MAX_BANDS; ++b) {
        const HvPostBand *pb = &p->post_eq[b];
        if (!pb->enabled) continue;
        HvBqC *co = &post[(*post_n)++];
        switch (pb->shape) {
        case HV_POST_LOW_SHELF:  bq_shelf(co, pb->freq, 0.7071, pb->gain_db, s->fs, 0); break;
        case HV_POST_HIGH_SHELF: bq_shelf(co, pb->freq, 0.7071, pb->gain_db, s->fs, 1); break;
        case HV_POST_LOW_CUT:    bq_hp(co, pb->freq, 0.7071, s->fs); break;
        case HV_POST_HIGH_CUT:   bq_lp(co, pb->freq, 0.7071, s->fs); break;
        case HV_POST_BELL:
        default:                 bq_bell(co, pb->freq, pb->q, pb->gain_db, s->fs); break;
        }
    }
}

static void hv_design_current(HvState *s, const HvPreset *p)
{
    hv_update_derived(s, p);
    hv_update_delay_targets(s, p);
    hv_design_fb_post(s, p, s->fb_c, s->fb_n, s->post_c, &s->post_n);
    for (int c = 0; c < 2; ++c)
        for (int i = 0; i < HV_LINES; ++i) {
            if (s->cur_delay[c][i] < 1.0) s->cur_delay[c][i] = s->tgt_delay[c][i];
            if (s->cur_g[c][i] <= 0.0 || s->cur_g[c][i] >= 1.0)
                s->cur_g[c][i] = s->tgt_g[c][i];
        }
}

static void hv_slew_bq(HvBqC *d, const HvBqC *t, float a)
{
    d->b0 += (t->b0 - d->b0) * a;
    d->b1 += (t->b1 - d->b1) * a;
    d->b2 += (t->b2 - d->b2) * a;
    d->a1 += (t->a1 - d->a1) * a;
    d->a2 += (t->a2 - d->a2) * a;
}

static int hv_preset_converged(const HvPreset *d, const HvPreset *t)
{
    if (d->style != t->style || d->gate_on != t->gate_on || d->freeze != t->freeze)
        return 0;
    if (fabsf(d->space - t->space) > 1e-4f ||
        fabsf(d->decay_rate - t->decay_rate) > 1e-4f ||
        fabsf(d->predelay_ms - t->predelay_ms) > 1e-4f ||
        fabsf(d->character - t->character) > 1e-4f ||
        fabsf(d->thickness - t->thickness) > 1e-4f ||
        fabsf(d->distance - t->distance) > 1e-4f ||
        fabsf(d->brightness - t->brightness) > 1e-4f ||
        fabsf(d->width - t->width) > 1e-4f ||
        fabsf(d->ducking_db - t->ducking_db) > 1e-4f ||
        fabsf(d->gate_hold_ms - t->gate_hold_ms) > 1e-4f ||
        fabsf(d->mix - t->mix) > 1e-4f ||
        fabsf(d->input_db - t->input_db) > 1e-4f ||
        fabsf(d->output_db - t->output_db) > 1e-4f)
        return 0;
    for (int b = 0; b < HV_MAX_BANDS; ++b) {
        if (d->decay_eq[b].enabled != t->decay_eq[b].enabled ||
            d->decay_eq[b].shape != t->decay_eq[b].shape ||
            fabsf(d->decay_eq[b].freq - t->decay_eq[b].freq) > 1e-3f ||
            fabsf(d->decay_eq[b].gain_db - t->decay_eq[b].gain_db) > 1e-3f ||
            fabsf(d->decay_eq[b].q - t->decay_eq[b].q) > 1e-3f)
            return 0;
        if (d->post_eq[b].enabled != t->post_eq[b].enabled ||
            d->post_eq[b].shape != t->post_eq[b].shape ||
            fabsf(d->post_eq[b].freq - t->post_eq[b].freq) > 1e-3f ||
            fabsf(d->post_eq[b].gain_db - t->post_eq[b].gain_db) > 1e-3f ||
            fabsf(d->post_eq[b].q - t->post_eq[b].q) > 1e-3f)
            return 0;
    }
    return 1;
}
    static void hv_control_update(HvState *s)
{
    /* Blend the preset over ~10 ms, then slew the feedback/post coefficients
     * over ~5 ms. Topology changes (band on/off, freeze) snap filters and
     * drop their states so old ringing cannot feed new coefficients. */
    const double tau = 0.010;
    float a = (float)(1.0 - exp(-HV_CTRL / (tau * (double)s->fs)));
    hv_blend_preset(&s->cur, &s->tgt, a);
    hv_update_derived(s, &s->cur);
    hv_update_delay_targets(s, &s->cur);
    hv_design_fb_post(s, &s->cur, s->fb_tgt, s->fb_n_tgt, s->post_tgt, &s->post_n_tgt);

    int topology = 0;
    for (int c = 0; c < 2; ++c)
        for (int i = 0; i < HV_LINES; ++i)
            if (s->fb_n_tgt[c][i] != s->fb_n[c][i]) topology = 1;
    if (s->post_n_tgt != s->post_n) topology = 1;

    if (topology) {
        for (int c = 0; c < 2; ++c)
            for (int i = 0; i < HV_LINES; ++i) {
                int n = s->fb_n_tgt[c][i];
                for (int k = 0; k < n; ++k) s->fb_c[c][i][k] = s->fb_tgt[c][i][k];
                s->fb_n[c][i] = n;
            }
        for (int k = 0; k < s->post_n_tgt; ++k) s->post_c[k] = s->post_tgt[k];
        s->post_n = s->post_n_tgt;
        memset(s->fb_s, 0, sizeof(s->fb_s));
        memset(s->post_s, 0, sizeof(s->post_s));
    } else {
        float ac = (float)(1.0 - exp(-HV_CTRL / (0.005 * (double)s->fs)));
        for (int c = 0; c < 2; ++c)
            for (int i = 0; i < HV_LINES; ++i) {
                int n = s->fb_n[c][i];
                for (int k = 0; k < n; ++k)
                    hv_slew_bq(&s->fb_c[c][i][k], &s->fb_tgt[c][i][k], ac);
            }
        for (int k = 0; k < s->post_n; ++k)
            hv_slew_bq(&s->post_c[k], &s->post_tgt[k], ac);
    }

    if (hv_preset_converged(&s->cur, &s->tgt)) {
        /* Preset settled: snap filters to targets and stop the control loop. */
        for (int c = 0; c < 2; ++c)
            for (int i = 0; i < HV_LINES; ++i) {
                int n = s->fb_n_tgt[c][i];
                for (int k = 0; k < n; ++k) s->fb_c[c][i][k] = s->fb_tgt[c][i][k];
                s->fb_n[c][i] = n;
            }
        for (int k = 0; k < s->post_n_tgt; ++k) s->post_c[k] = s->post_tgt[k];
        s->post_n = s->post_n_tgt;
        s->rt_active = 0;
    }
}

void hv_apply(HvState *s, const HvPreset *in)
{
    HvPreset p = *in;
    hv_preset_clamp(&p);
    s->cur = p;
    hv_design_current(s, &p);
    s->tgt = p;
    s->rt_ready = 1;
    s->rt_active = 0;
}

void hv_apply_rt(HvState *s, const HvPreset *in)
{
    HvPreset p = *in;
    hv_preset_clamp(&p);
    if (!s->rt_ready) { hv_apply(s, &p); return; } /* first apply: instant, like the CLI */
    s->tgt = p;
    s->rt_active = 1;
}

/* ---- curve evaluation for the GUI ----------------------------------------- */
float hv_decay_curve_db(const HvPreset *p, float freq)
{
    /* Display the decay-time multiplier in dB (M in dB): sum of band responses,
     * evaluated as user gain curves (bell/shelf/notch). */
    double sum = 0.0;
    for (int b = 0; b < HV_MAX_BANDS; ++b) {
        const HvDecayBand *d = &p->decay_eq[b];
        if (!d->enabled) continue;
        HvBqC c;
        if (d->shape == HV_DECAY_LOW_SHELF) bq_shelf(&c, d->freq, 0.7071, d->gain_db, 48000, 0);
        else if (d->shape == HV_DECAY_HIGH_SHELF) bq_shelf(&c, d->freq, 0.7071, d->gain_db, 48000, 1);
        else if (d->shape == HV_DECAY_NOTCH) bq_bell(&c, d->freq, d->q, -fabs(d->gain_db), 48000);
        else bq_bell(&c, d->freq, d->q, d->gain_db, 48000);
        sum += bq_mag_db(&c, freq, 48000);
    }
    return (float)sum;
}

float hv_post_curve_db(const HvPreset *p, float freq)
{
    double sum = 0.0;
    for (int b = 0; b < HV_MAX_BANDS; ++b) {
        const HvPostBand *d = &p->post_eq[b];
        if (!d->enabled) continue;
        HvBqC c;
        switch (d->shape) {
        case HV_POST_LOW_SHELF:  bq_shelf(&c, d->freq, 0.7071, d->gain_db, 48000, 0); break;
        case HV_POST_HIGH_SHELF: bq_shelf(&c, d->freq, 0.7071, d->gain_db, 48000, 1); break;
        case HV_POST_LOW_CUT:    bq_hp(&c, d->freq, 0.7071, 48000); break;
        case HV_POST_HIGH_CUT:   bq_lp(&c, d->freq, 0.7071, 48000); break;
        default:                 bq_bell(&c, d->freq, d->q, d->gain_db, 48000); break;
        }
        sum += bq_mag_db(&c, freq, 48000);
    }
    return (float)sum;
}

/* ---- process -------------------------------------------------------------- */
static inline double read_interp(const float *buf, double pos, int mask)
{
    double fl = floor(pos);
    long long i0 = (long long)fl;
    double fr = pos - fl;
    float a = buf[i0 & mask];
    float b = buf[(i0 - 1) & mask];
    return (double)a * (1.0 - fr) + (double)b * fr;
}

static void hv_process_chunk(HvState *s, float *buf, int frames);

void hv_process(HvState *s, float *buf, int frames)
{
    /* Process in control-rate chunks so a pending preset change is applied
     * between chunks, not once per host block. */
    int done = 0;
    while (done < frames) {
        int n = frames - done;
        if (n > HV_CTRL) n = HV_CTRL;
        if (s->rt_active) hv_control_update(s);
        hv_process_chunk(s, buf + 2 * done, n);
        done += n;
    }
}

static void hv_process_chunk(HvState *s, float *buf, int frames)
{
    const HvPreset *p = &s->cur;
    const int fs = s->fs;
    const int mask = HV_MAX_LINE - 1;
    const int in_mask = HV_IN_RING - 1;
    const int ap_mask = HV_AP_MAX - 1;

    const double in_gain = pow(10.0, (double)p->input_db / 20.0);
    const double out_gain = pow(10.0, (double)p->output_db / 20.0);
    const double mix = (double)p->mix;
    const int pred_samples = (int)((double)p->predelay_ms * (double)fs / 1000.0 + 0.5);
    const double width = (double)p->width;
    const double cross = 0.5 * (1.0 - clampd(width, 0.0, 1.0));
    const double side_mult = width > 1.0 ? width : 1.0;
    const double er_gain = 1.0 - 0.75 * (double)p->distance;
    const double freeze = p->freeze ? 1.0 : 0.0;
    const int gate_on = p->gate_on;
    const int gate_hold_samples = (int)((double)p->gate_hold_ms * (double)fs / 1000.0);
    const double duck_db = (double)p->ducking_db;
    const double ap_g = s->ap_g;
    const double thickness = (double)p->thickness;
    const double loop_sat = thickness > 0.5 ? (thickness - 0.5) * 2.0 * 5.0 : 0.0;
    const double er_scale = (0.7 + 0.5 * (double)p->character) * er_gain;
    const double er_size = 0.5 + (double)s->room_size;
    double ap_scale = (double)s->room_size * 1.2;
    if (ap_scale < 0.35) ap_scale = 0.35;
    if (ap_scale > 1.8) ap_scale = 1.8;

    /* Hoisted out of the per-sample loop: the ER tap distances and the
     * allpass delays depend only on the preset/fs, which are constant for
     * the whole control-rate chunk. */
    int er_d[6];
    for (int k = 0; k < 6; ++k)
        er_d[k] = pred_samples + (int)(kErMs[k] * er_size * (double)fs / 1000.0 + 0.5);
    int ap_d[HV_AP_STAGES];
    for (int k = 0; k < HV_AP_STAGES; ++k) {
        int apd = (int)((173 + 137 * k) * 2 * ap_scale * (double)fs / 48000.0);
        if (apd < 8) apd = 8;
        if (apd > HV_AP_MAX - 2) apd = HV_AP_MAX - 2;
        ap_d[k] = apd;
    }

    for (int n = 0; n < frames; ++n) {
        double xL = buf[2 * n], xR = buf[2 * n + 1];
        if (!isfinite(xL)) xL = 0.0;
        if (!isfinite(xR)) xR = 0.0;
        const double ax = fmax(fabs(xL), fabs(xR));

        /* detectors on the raw input */
        {
            double coef = ax > s->duck_env ? s->duck_att : s->duck_rel;
            s->duck_env = (float)(ax + coef * (s->duck_env - ax));
            double frac = fmin(1.0, (double)s->duck_env / 0.05);
            double gdb = -duck_db * frac;
            double target = pow(10.0, gdb / 20.0);
            s->duck_gain = (float)(target + 0.3 * (s->duck_gain - target));
            double gcoef = ax > s->gate_env ? s->gate_att : s->gate_rel;
            s->gate_env = (float)(ax + gcoef * (s->gate_env - ax));
        }

        double dL = xL * in_gain, dR = xR * in_gain; /* dry */
        /* input ring (post input gain) */
        for (int c = 0; c < 2; ++c) {
            double v = c == 0 ? dL : dR;
            s->in_ring[c][s->in_pos[c] & in_mask] = (float)v;
        }
        double pr[2], er[2];
        for (int c = 0; c < 2; ++c) {
            int pos = s->in_pos[c];
            double v = s->in_ring[c][(pos - pred_samples) & in_mask];
            pr[c] = v;
            s->in_pos[c] = pos + 1;
            if (freeze > 0.5) { er[c] = 0.0; continue; }
            double e = 0.0;
            for (int k = 0; k < 6; ++k) {
                e += kErGain[k] * s->in_ring[c][(pos - er_d[k]) & in_mask];
            }
            s->er_lp[c] = (float)(s->er_lp[c] + s->er_lp_a * (e - s->er_lp[c]));
            er[c] = (double)s->er_lp[c] * er_scale;
        }

        /* width cross-feed into the two diffusion banks, then allpass chain */
        double bank_in[2] = {
            (1.0 - cross) * pr[0] + cross * pr[1],
            (1.0 - cross) * pr[1] + cross * pr[0]
        };
        double diffused[2];
        for (int c = 0; c < 2; ++c) {
            double v = bank_in[c];
            if (freeze > 0.5) { diffused[c] = 0.0; continue; }
            for (int k = 0; k < HV_AP_STAGES; ++k) {
                int idx = (s->ap_pos[c][k] - ap_d[k]) & ap_mask;
                double bo = s->apbuf[c][k][idx];
                double out = -ap_g * v + bo;
                s->apbuf[c][k][s->ap_pos[c][k] & ap_mask] = (float)(v + ap_g * out);
                s->ap_pos[c][k]++;
                v = out;
            }
            diffused[c] = v;
        }

        /* smooth delay lengths and feedback gains toward the targets */
        const double sc = 1.0 - s->g_lp;
        for (int c = 0; c < 2; ++c)
            for (int i = 0; i < HV_LINES; ++i) {
                s->cur_delay[c][i] += (s->tgt_delay[c][i] - s->cur_delay[c][i]) * sc;
                s->cur_g[c][i] += (s->tgt_g[c][i] - s->cur_g[c][i]) * sc;
            }

        /* FDN: read, filter, mix, write. The LFO modulation is evaluated once
         * per line per sample and shared by both channels (the phases are
         * shared), instead of being recomputed for L and R. */
        double lfo_mod[HV_LINES];
        for (int i = 0; i < HV_LINES; ++i)
            lfo_mod[i] = s->mod_depth * sin(s->lfo_phase[i]);

        double h[2][HV_LINES];
        for (int c = 0; c < 2; ++c) {
            for (int i = 0; i < HV_LINES; ++i) {
                double cd = s->cur_delay[c][i];
                double m = lfo_mod[i];
                double y;
                if (fabs(m) > 0.05) {
                    /* modulating lines need fractional reads */
                    double pos = (double)s->line_pos[c][i] - cd - m;
                    y = read_interp(s->line[c][i], pos, mask);
                } else {
                    /* static lines read at an integer delay: fractional linear
                     * interpolation would attenuate the tail on every pass */
                    long long d = (long long)(cd + 0.5);
                    y = (double)s->line[c][i][(s->line_pos[c][i] - d) & mask];
                }
                double out = y;
                if (s->fb_n[c][i] > 0) {
                    for (int b = 0; b < s->fb_n[c][i]; ++b)
                        out = bq_tick(&s->fb_c[c][i][b], &s->fb_s[c][i][b], out);
                }
                if (loop_sat > 0.0) {
                    double drive = 1.0 + loop_sat;
                    out = tanh(out * drive) / drive;
                }
                h[c][i] = out;
            }
        }

        double tankL = 0.0, tankR = 0.0;
        for (int c = 0; c < 2; ++c) {
            double sum = 0.0, sig = 0.0;
            for (int i = 0; i < HV_LINES; ++i) {
                sum += h[c][i];
                sig += kInj[i] * h[c][i];
            }
            double tank = sig * kTankScale;
            if (c == 0) tankL = tank; else tankR = tank;
            for (int i = 0; i < HV_LINES; ++i) {
                /* Householder feedback (orthogonal) scaled by the line's decay gain */
                double fb = h[c][i] - (2.0 / HV_LINES) * sum;
                double v = s->cur_g[c][i] * fb + kInj[i] * diffused[c] * (freeze > 0.5 ? 0.0 : 1.0);
                s->line[c][i][s->line_pos[c][i] & mask] = (float)v;
            }
        }
        for (int c = 0; c < 2; ++c)
            for (int i = 0; i < HV_LINES; ++i) {
                s->line_pos[c][i]++;
                s->lfo_phase[i] += s->lfo_inc[i];
                if (s->lfo_phase[i] > 2.0 * M_PI) s->lfo_phase[i] -= 2.0 * M_PI;
            }

        /* early reflections share the same stereo cross-feed, so a mono width
         * also collapses the ER to mono */
        {
            double el = (1.0 - cross) * er[0] + cross * er[1];
            double er2 = (1.0 - cross) * er[1] + cross * er[0];
            er[0] = el; er[1] = er2;
        }
        double wl = tankL + er[0];
        double wr = tankR + er[1];

        /* post EQ */
        for (int b = 0; b < s->post_n; ++b) {
            wl = bq_tick(&s->post_c[b], &s->post_s[0][b], wl);
            wr = bq_tick(&s->post_c[b], &s->post_s[1][b], wr);
        }

        /* stereo width (M/S side gain above 100 %) */
        {
            double mid = 0.5 * (wl + wr);
            double side = 0.5 * (wl - wr) * side_mult;
            wl = mid + side;
            wr = mid - side;
        }

        /* auto gate */
        if (gate_on) {
            double env = s->gate_env;
            int open = env > s->gate_thresh || s->gate_hold_cnt > 0;
            if (env > s->gate_thresh) s->gate_hold_cnt = gate_hold_samples;
            else if (s->gate_hold_cnt > 0) s->gate_hold_cnt--;
            double target = open ? 1.0 : 0.0;
            double gcoef = target > s->gate_gain ? s->gate_att : s->gate_rel;
            s->gate_gain = (float)(target + gcoef * (s->gate_gain - target));
            wl *= s->gate_gain;
            wr *= s->gate_gain;
        }

        /* ducking */
        if (duck_db > 0.0) {
            wl *= s->duck_gain;
            wr *= s->duck_gain;
        }

        double oL = (dL * (1.0 - mix) + wl * mix) * out_gain;
        double oR = (dR * (1.0 - mix) + wr * mix) * out_gain;
        if (!isfinite(oL)) oL = 0.0;
        if (!isfinite(oR)) oR = 0.0;
        buf[2 * n] = (float)oL;
        buf[2 * n + 1] = (float)oR;
    }
}
