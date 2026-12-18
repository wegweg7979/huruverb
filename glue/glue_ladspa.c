/* glue_ladspa.c - the LADSPA run loop, factored out of huruverb_ladspa.c /
 * hurusat_ladspa.c so the bypass/analysis/meter/publish logic lives once. */

#include "glue_ladspa.h"

#include <math.h>

void glue_ladspa_run(GlueLadspa *g, float *inL, float *inR, float *outL, float *outR,
                     unsigned long samples)
{
    if (!g || !samples || !inL || !inR || !outL || !outR) return;
    if (!g->chunk) g->chunk = 512;

    const int byp = g->bypass_port && *g->bypass_port > 0.5f;
    if (g->bypassed) *g->bypassed = byp;

    /* Live parameters from the shared file (seqlock snapshot); only re-derive
     * the coefficients when the writer actually changed them. An odd sequence
     * means a writer is mid-update: leave it for the next block rather than
     * applying a half-written preset. */
    if (g->shared) {
        unsigned s = __atomic_load_n(g->shared->seq, __ATOMIC_ACQUIRE);
        if (s != *g->last_seq && !(s & 1u)) {
            if (glue_shared_read_params(g->shared, g->preset_buf)) {
                g->apply_rt(g->dsp, g->preset_buf);
                /* Store the sequence the snapshot was validated against; if a
                 * newer write landed meanwhile the next block picks it up. */
                *g->last_seq = s;
            }
        }
    }

    unsigned long done = 0;
    while (done < samples) {
        unsigned long n = samples - done;
        if (n > g->chunk) n = g->chunk;

        for (unsigned long i = 0; i < n; ++i) {
            float l = inL[done + i], r = inR[done + i];
            if (!isfinite(l)) l = 0.0f;
            if (!isfinite(r)) r = 0.0f;
            g->in_buf[2 * i] = l;
            g->in_buf[2 * i + 1] = r;
            if (!byp) {
                g->mono_in[i] = 0.5f * (l + r);
                /* Sanitised input: a NaN/Inf in the source must not poison the
                 * published input level (the meter would show nan forever). */
                *g->in_sq += (double)l * l;
            }
        }

        if (!byp) g->process(g->dsp, g->in_buf, (int)n);

        for (unsigned long i = 0; i < n; ++i) {
            outL[done + i] = g->in_buf[2 * i];
            outR[done + i] = g->in_buf[2 * i + 1];
            if (byp) continue;
            g->mono_out[i] = 0.5f * (g->in_buf[2 * i] + g->in_buf[2 * i + 1]);
            *g->out_sq += (double)outL[done + i] * outL[done + i];
        }
        *g->meter_frames += byp ? 0 : (int)n;

        int fresh = 0;
        if (!byp) {
            if (glue_spec_push(g->spec_in, g->mono_in, (int)n, g->in_bins)) fresh = 1;
            if (glue_spec_push(g->spec_out, g->mono_out, (int)n, g->out_bins)) fresh = 1;
            if (fresh) *g->bins_valid = 1;
        } else {
            /* Bypassed: no analysis/meter work, and the GUI sees the flag. */
            *g->bins_valid = 0;
            *g->has_level = 0;
            *g->in_sq = *g->out_sq = 0.0;
        }

        done += n;
    }

    if (!byp && *g->meter_frames > 0) {
        double isq = *g->in_sq / *g->meter_frames;
        double osq = *g->out_sq / *g->meter_frames;
        *g->in_level_db = (float)(10.0 * log10(isq + 1e-30));
        *g->out_level_db = (float)(10.0 * log10(osq + 1e-30));
        *g->has_level = 1;
        *g->in_sq = *g->out_sq = 0.0;
        *g->meter_frames = 0;
    } else {
        *g->has_level = 0;
        *g->meter_frames = 0;
        *g->in_sq = *g->out_sq = 0.0;
    }
    *g->frames += samples;

    if (g->publish) g->publish(g->publish_ctx);
}