/* glue_shared.h - the mmap/seqlock state-file glue shared by the huruverb
 * family. The project owns the schema, preset type, legacy layout and
 * reset/migrate semantics; this owns the file lock, mapping, migration/backup
 * bookkeeping, seqlock and descriptor offsets. `reset` receives the new mapping;
 * `migrate` receives the old bytes and the destination (the new mapping when the
 * caller has no separate destination). Both return 0 on success, nonzero to abort. */

#ifndef GLUE_SHARED_H
#define GLUE_SHARED_H

#include <stddef.h>
#include <stdint.h>

typedef struct {
    void *base;
    size_t size;
    uint32_t magic, schema;
    size_t preset_off, preset_size;
    size_t magic_off, schema_off;
    volatile unsigned int *seq, *pseq;
} GlueShared;

#ifdef __cplusplus
extern "C" {
#endif

void glue_shared_desc(GlueShared *g, void *base, size_t size,
                      uint32_t magic, uint32_t schema,
                      size_t preset_off, size_t preset_size,
                      size_t magic_off, size_t schema_off,
                      size_t seq_off, size_t pseq_off);

/* Returns the mapped base on success, NULL on failure. */
void *glue_shared_open(GlueShared *g, const char *path, int create,
                      uint32_t magic, uint32_t schema, size_t size,
                      size_t preset_off, size_t preset_size,
                      size_t magic_off, size_t schema_off,
                      size_t seq_off, size_t pseq_off,
                      uint32_t legacy_magic, size_t legacy_size,
                      void (*reset)(GlueShared *, void *), void *reset_user,
                      int (*migrate)(GlueShared *, const void *, void *), void *migrate_user);

void glue_shared_close(GlueShared *g);
int  glue_shared_initialised(const GlueShared *g);
int  glue_shared_read_params(const GlueShared *g, void *preset);
void glue_shared_write_params(const GlueShared *g, const void *preset);

#ifdef __cplusplus
}
#endif

#endif