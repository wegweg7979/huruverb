/* huruverb_shared.c - mmap state file with seqlock handoff (params out,
 * spectrum back). The file lock/mapping/migration/seqlock lives in
 * glue_shared.c; this keeps the huruverb schema, preset text I/O and thin
 * wrappers. The spectrum engine is glue_spectrum.c. */
#include "huruverb_shared.h"
#include "glue_shared.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define HV_SHARED_MAGIC_LEGACY 0x48565631u /* "HVV1" */

typedef struct {
    unsigned int magic;
    int fs;
    volatile unsigned int seq;
    HvPreset preset;
    volatile unsigned int pseq;
    int running;
    unsigned long long frames;
    float in_level_db, out_level_db;
    float in_bins_db[HV_BINS];
    float out_bins_db[HV_BINS];
} LegacyHvShared;

static void hv_shared_reset(HvShared *sh)
{
    memset(sh, 0, sizeof(*sh));
    sh->magic = HV_SHARED_MAGIC;
    sh->schema = HV_SCHEMA;
    sh->seq = 0;
    sh->pseq = 0;
    sh->running = 0;
    sh->bypassed = 0;
    hv_preset_default(&sh->preset);
    hv_preset_clamp(&sh->preset);
}

static void hv_migrate_legacy(HvShared *sh, const LegacyHvShared *old)
{
    /* Copy first: sh and old alias the same mapping, and the new layout
     * overlaps the old one at the tail. */
    LegacyHvShared src;
    memcpy(&src, old, sizeof(src));
    sh->magic = HV_SHARED_MAGIC;
    sh->schema = HV_SCHEMA;
    sh->fs = src.fs;
    sh->seq = src.seq;
    sh->preset = src.preset;
    sh->pseq = src.pseq;
    sh->running = src.running;
    sh->bypassed = 0;
    sh->frames = src.frames;
    sh->in_level_db = src.in_level_db;
    sh->out_level_db = src.out_level_db;
    memcpy(sh->in_bins_db, src.in_bins_db, sizeof(sh->in_bins_db));
    memcpy(sh->out_bins_db, src.out_bins_db, sizeof(sh->out_bins_db));
}

static void hv_glue_reset(GlueShared *g, void *user)
{
    (void)user;
    hv_shared_reset((HvShared *)g->base);
}

static int hv_glue_migrate(GlueShared *g, const void *old, void *user)
{
    (void)user;
    hv_migrate_legacy((HvShared *)g->base, (const LegacyHvShared *)old);
    return 0;
}

static GlueShared hv_desc(const HvShared *sh)
{
    GlueShared g;
    glue_shared_desc(&g, (void *)sh, HV_SHARED_SIZE,
        HV_SHARED_MAGIC, HV_SCHEMA,
        offsetof(HvShared, preset), sizeof(HvPreset),
        offsetof(HvShared, magic), offsetof(HvShared, schema),
        offsetof(HvShared, seq), offsetof(HvShared, pseq));
    return g;
}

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
    GlueShared g;
    return glue_shared_open(&g, path, create,
        HV_SHARED_MAGIC, HV_SCHEMA, HV_SHARED_SIZE,
        offsetof(HvShared, preset), sizeof(HvPreset),
        offsetof(HvShared, magic), offsetof(HvShared, schema),
        offsetof(HvShared, seq), offsetof(HvShared, pseq),
        HV_SHARED_MAGIC_LEGACY, sizeof(LegacyHvShared),
        hv_glue_reset, NULL, hv_glue_migrate, NULL);
}

void hv_shared_close(HvShared *sh)
{
    if (sh) { GlueShared g = hv_desc(sh); glue_shared_close(&g); }
}

int hv_shared_initialised(const HvShared *sh)
{
    GlueShared g = hv_desc(sh);
    return glue_shared_initialised(&g);
}

int hv_shared_read_params(const HvShared *sh, HvPreset *out)
{
    GlueShared g = hv_desc(sh);
    return glue_shared_read_params(&g, out);
}

void hv_shared_write_params(HvShared *sh, const HvPreset *p)
{
    if (!sh || !p) return;
    HvPreset tmp = *p;
    hv_preset_clamp(&tmp);
    GlueShared g = hv_desc(sh);
    glue_shared_write_params(&g, &tmp);
}