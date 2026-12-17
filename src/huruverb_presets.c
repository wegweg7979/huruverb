/* huruverb_presets.c - preset defaults, .verb text parser/printer, names. */
#include "huruverb_dsp.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static float clampf(float x, float lo, float hi)
{
    if (!(x == x)) return lo;
    return x < lo ? lo : (x > hi ? hi : x);
}

static const char *kDecayShape[HV_DECAY_SHAPE_COUNT] = {
    "bell", "low_shelf", "high_shelf", "notch"
};
static const char *kPostShape[HV_POST_SHAPE_COUNT] = {
    "bell", "low_shelf", "high_shelf", "low_cut", "high_cut"
};

const char *hv_style_name(int style)
{
    switch (style) {
    case HV_MODERN:  return "modern";
    case HV_VINTAGE: return "vintage";
    case HV_PLATE:   return "plate";
    default:         return "modern";
    }
}

int hv_style_from_name(const char *name)
{
    if (!name) return -1;
    if (!strcmp(name, "modern")) return HV_MODERN;
    if (!strcmp(name, "vintage")) return HV_VINTAGE;
    if (!strcmp(name, "plate")) return HV_PLATE;
    return -1;
}

static int shape_from_name(const char **names, int count, const char *s)
{
    for (int i = 0; i < count; ++i)
        if (!strcmp(names[i], s)) return i;
    return -1;
}

void hv_preset_default(HvPreset *p)
{
    memset(p, 0, sizeof(*p));
    p->style = HV_MODERN;
    p->space = 0.45f;
    p->decay_rate = 1.0f;
    p->predelay_ms = 20.0f;
    p->character = 0.2f;
    p->thickness = 0.5f;
    p->distance = 0.3f;
    p->brightness = 0.5f;
    p->width = 1.0f;
    p->ducking_db = 0.0f;
    p->gate_on = 0;
    p->gate_hold_ms = 80.0f;
    p->freeze = 0;
    p->mix = 0.25f;
    p->input_db = 0.0f;
    p->output_db = 0.0f;
    for (int i = 0; i < HV_MAX_BANDS; ++i) {
        p->decay_eq[i].enabled = 0;
        p->decay_eq[i].shape = HV_DECAY_BELL;
        p->decay_eq[i].freq = 1000.0f * (float)(i + 1);
        p->decay_eq[i].gain_db = 0.0f;
        p->decay_eq[i].q = 1.0f;
        p->post_eq[i].enabled = 0;
        p->post_eq[i].shape = HV_POST_BELL;
        p->post_eq[i].freq = 1000.0f * (float)(i + 1);
        p->post_eq[i].gain_db = 0.0f;
        p->post_eq[i].q = 1.0f;
    }
}

void hv_preset_clamp(HvPreset *p)
{
    if (p->style < 0 || p->style >= HV_STYLE_COUNT) p->style = HV_MODERN;
    p->space = clampf(p->space, 0.0f, 1.0f);
    p->decay_rate = clampf(p->decay_rate, 0.25f, 4.0f);
    p->predelay_ms = clampf(p->predelay_ms, 0.0f, 500.0f);
    p->character = clampf(p->character, 0.0f, 1.0f);
    p->thickness = clampf(p->thickness, 0.0f, 1.0f);
    p->distance = clampf(p->distance, 0.0f, 1.0f);
    p->brightness = clampf(p->brightness, 0.0f, 1.0f);
    p->width = clampf(p->width, 0.0f, 2.0f);
    p->ducking_db = clampf(p->ducking_db, 0.0f, 24.0f);
    p->gate_on = p->gate_on ? 1 : 0;
    p->gate_hold_ms = clampf(p->gate_hold_ms, 0.0f, 500.0f);
    p->freeze = p->freeze ? 1 : 0;
    p->mix = clampf(p->mix, 0.0f, 1.0f);
    p->input_db = clampf(p->input_db, -24.0f, 24.0f);
    p->output_db = clampf(p->output_db, -24.0f, 24.0f);
    for (int i = 0; i < HV_MAX_BANDS; ++i) {
        HvDecayBand *d = &p->decay_eq[i];
        d->enabled = d->enabled ? 1 : 0;
        if (d->shape < 0 || d->shape >= HV_DECAY_SHAPE_COUNT) d->shape = HV_DECAY_BELL;
        d->freq = clampf(d->freq, 20.0f, 20000.0f);
        d->gain_db = clampf(d->gain_db, -18.0f, 18.0f);
        d->q = clampf(d->q, 0.3f, 12.0f);
        HvPostBand *b = &p->post_eq[i];
        b->enabled = b->enabled ? 1 : 0;
        if (b->shape < 0 || b->shape >= HV_POST_SHAPE_COUNT) b->shape = HV_POST_BELL;
        b->freq = clampf(b->freq, 20.0f, 20000.0f);
        b->gain_db = clampf(b->gain_db, -24.0f, 24.0f);
        b->q = clampf(b->q, 0.3f, 12.0f);
    }
}

static char *trim(char *s)
{
    while (*s && isspace((unsigned char)*s)) s++;
    char *e = s + strlen(s);
    while (e > s && isspace((unsigned char)e[-1])) *--e = 0;
    return s;
}

int hv_preset_parse_file(const char *path, HvPreset *p, char *err, size_t errn)
{
    FILE *f = fopen(path, "r");
    if (!f) {
        if (err) snprintf(err, errn, "cannot open %s", path);
        return -1;
    }
    hv_preset_default(p);
    int nd = 0, np = 0;
    char line[512];
    int lineno = 0;
    while (fgets(line, sizeof(line), f)) {
        lineno++;
        char *hash = strchr(line, '#');
        if (hash) *hash = 0;
        char *s = trim(line);
        if (!*s) continue;
        char *eq = strchr(s, '=');
        if (!eq) {
            if (err) snprintf(err, errn, "%s:%d: expected key = value", path, lineno);
            fclose(f);
            return -1;
        }
        *eq = 0;
        char *key = trim(s);
        char *val = trim(eq + 1);

        if (!strcmp(key, "style")) {
            int st = hv_style_from_name(val);
            if (st < 0) {
                if (err) snprintf(err, errn, "%s:%d: unknown style '%s'", path, lineno, val);
                fclose(f);
                return -1;
            }
            p->style = st;
        } else if (!strcmp(key, "space")) p->space = (float)atof(val);
        else if (!strcmp(key, "decay_rate")) p->decay_rate = (float)atof(val);
        else if (!strcmp(key, "predelay")) p->predelay_ms = (float)atof(val);
        else if (!strcmp(key, "character")) p->character = (float)atof(val);
        else if (!strcmp(key, "thickness")) p->thickness = (float)atof(val);
        else if (!strcmp(key, "distance")) p->distance = (float)atof(val);
        else if (!strcmp(key, "brightness")) p->brightness = (float)atof(val);
        else if (!strcmp(key, "width")) p->width = (float)atof(val);
        else if (!strcmp(key, "ducking")) p->ducking_db = (float)atof(val);
        else if (!strcmp(key, "freeze")) p->freeze = atoi(val);
        else if (!strcmp(key, "mix")) p->mix = (float)atof(val);
        else if (!strcmp(key, "input")) p->input_db = (float)atof(val);
        else if (!strcmp(key, "output")) p->output_db = (float)atof(val);
        else if (!strcmp(key, "gate")) {
            float on = 0, hold = 80;
            if (sscanf(val, "%f %f", &on, &hold) >= 1) {
                p->gate_on = on > 0.5f ? 1 : 0;
                p->gate_hold_ms = hold;
            }
        } else if (!strcmp(key, "decay_band")) {
            if (nd >= HV_MAX_BANDS) {
                if (err) snprintf(err, errn, "%s:%d: too many decay bands", path, lineno);
                fclose(f);
                return -1;
            }
            char sh[32];
            float fr = 1000, g = 0, q = 1;
            int got = sscanf(val, "%31s %f %f %f", sh, &fr, &g, &q);
            int si = shape_from_name(kDecayShape, HV_DECAY_SHAPE_COUNT, sh);
            if (got < 1 || si < 0) {
                if (err) snprintf(err, errn, "%s:%d: bad decay_band", path, lineno);
                fclose(f);
                return -1;
            }
            HvDecayBand *b = &p->decay_eq[nd++];
            b->enabled = 1;
            b->shape = si;
            b->freq = fr;
            b->gain_db = g;
            b->q = q;
        } else if (!strcmp(key, "post_band")) {
            if (np >= HV_MAX_BANDS) {
                if (err) snprintf(err, errn, "%s:%d: too many post bands", path, lineno);
                fclose(f);
                return -1;
            }
            char sh[32];
            float fr = 1000, g = 0, q = 1;
            int got = sscanf(val, "%31s %f %f %f", sh, &fr, &g, &q);
            int si = shape_from_name(kPostShape, HV_POST_SHAPE_COUNT, sh);
            if (got < 1 || si < 0) {
                if (err) snprintf(err, errn, "%s:%d: bad post_band", path, lineno);
                fclose(f);
                return -1;
            }
            HvPostBand *b = &p->post_eq[np++];
            b->enabled = 1;
            b->shape = si;
            b->freq = fr;
            b->gain_db = g;
            b->q = q;
        } else {
            if (err) snprintf(err, errn, "%s:%d: unknown key '%s'", path, lineno, key);
            fclose(f);
            return -1;
        }
    }
    fclose(f);
    hv_preset_clamp(p);
    return 0;
}

int hv_preset_path(const char *name, char *buf, size_t n)
{
    if (strchr(name, '/')) {
        snprintf(buf, n, "%s", name);
        return 0;
    }
    snprintf(buf, n, "presets/%s.verb", name);
    FILE *f = fopen(buf, "r");
    if (f) { fclose(f); return 0; }
    const char *xdg = getenv("XDG_CONFIG_HOME");
    if (xdg && *xdg)
        snprintf(buf, n, "%s/huruverb/presets/%s.verb", xdg, name);
    else
        snprintf(buf, n, "%s/.config/huruverb/presets/%s.verb",
                 getenv("HOME") ? getenv("HOME") : ".", name);
    f = fopen(buf, "r");
    if (f) { fclose(f); return 0; }
    return -1;
}

void hv_preset_print(const HvPreset *p, void (*out)(const char *line, void *ud), void *ud)
{
    char line[512];
    snprintf(line, sizeof(line), "style = %s", hv_style_name(p->style));
    out(line, ud);
#define LINE(fmt, ...) do { snprintf(line, sizeof(line), fmt, __VA_ARGS__); out(line, ud); } while (0)
    LINE("space = %.4f", (double)p->space);
    LINE("decay_rate = %.3f", (double)p->decay_rate);
    LINE("predelay = %.1f", (double)p->predelay_ms);
    LINE("character = %.3f", (double)p->character);
    LINE("thickness = %.3f", (double)p->thickness);
    LINE("distance = %.3f", (double)p->distance);
    LINE("brightness = %.3f", (double)p->brightness);
    LINE("width = %.3f", (double)p->width);
    LINE("ducking = %.1f", (double)p->ducking_db);
    LINE("gate = %d %.1f", p->gate_on, (double)p->gate_hold_ms);
    LINE("freeze = %d", p->freeze);
    LINE("mix = %.3f", (double)p->mix);
    LINE("input = %.1f", (double)p->input_db);
    LINE("output = %.1f", (double)p->output_db);
    for (int i = 0; i < HV_MAX_BANDS; ++i) {
        const HvDecayBand *b = &p->decay_eq[i];
        if (!b->enabled) continue;
        LINE("decay_band = %s %.1f %.2f %.2f", kDecayShape[b->shape],
             (double)b->freq, (double)b->gain_db, (double)b->q);
    }
    for (int i = 0; i < HV_MAX_BANDS; ++i) {
        const HvPostBand *b = &p->post_eq[i];
        if (!b->enabled) continue;
        LINE("post_band = %s %.1f %.2f %.2f", kPostShape[b->shape],
             (double)b->freq, (double)b->gain_db, (double)b->q);
    }
#undef LINE
}

static void save_line(const char *line, void *ud)
{
    fprintf((FILE *)ud, "%s\n", line);
}

int hv_preset_save_file(const char *path, const HvPreset *p)
{
    if (!path || !p) return -1;
    HvPreset tmp = *p;
    hv_preset_clamp(&tmp);
    FILE *f = fopen(path, "w");
    if (!f) return -1;
    hv_preset_print(&tmp, save_line, f);
    return fclose(f) == 0 ? 0 : -1;
}
