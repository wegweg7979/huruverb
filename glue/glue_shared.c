/* glue_shared.c - mmap/seqlock state file. The reset/migrate callbacks keep
 * the project's schema default/clamp and legacy conversion here. */

#include "glue_shared.h"

#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/file.h>
#include <unistd.h>
#include <errno.h>
#include <time.h>

static unsigned glue_open_counter;

static void *glue_map(int fd, size_t size, struct stat *st, int *was_empty, int create)
{
    if (fstat(fd, st) != 0) return NULL;
    *was_empty = (st->st_size == 0);
    if ((size_t)st->st_size < size) {
        /* create=0 must leave the file exactly as it found it: a short or
         * corrupt file is rejected instead of being extended (mapping past EOF
         * would SIGBUS on the first touch anyway). */
        if (!create) return NULL;
        if (ftruncate(fd, (off_t)size) != 0) return NULL;
        st->st_size = (off_t)size;
    }
    void *mem = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    return mem == MAP_FAILED ? NULL : mem;
}

static int glue_make_backup(const char *path, char *out, size_t outsz)
{
    for (int i = 0; i < 16; ++i) {
        int n = snprintf(out, outsz, "%s.bak.%ld.%u", path,
                         (long)time(NULL), glue_open_counter++);
        if (n < 0 || n >= (int)outsz) return -1;
        int fd = open(out, O_CREAT | O_EXCL | O_WRONLY | O_CLOEXEC, 0600);
        if (fd >= 0) return fd;
        if (errno != EEXIST) return -1;
    }
    return -1;
}

static int glue_copy_to(int fd, const void *data, size_t len)
{
    const char *p = data;
    while (len > 0) {
        ssize_t w = write(fd, p, len);
        if (w < 0) { if (errno == EINTR) continue; return -1; }
        p += w; len -= (size_t)w;
    }
    return 0;
}

void glue_shared_desc(GlueShared *g, void *base, size_t size,
                      uint32_t magic, uint32_t schema,
                      size_t preset_off, size_t preset_size,
                      size_t magic_off, size_t schema_off,
                      size_t seq_off, size_t pseq_off)
{
    g->base = base;
    g->size = size;
    g->magic = magic;
    g->schema = schema;
    g->preset_off = preset_off;
    g->preset_size = preset_size;
    g->magic_off = magic_off;
    g->schema_off = schema_off;
    g->seq = (volatile unsigned int *)((char *)base + seq_off);
    g->pseq = (volatile unsigned int *)((char *)base + pseq_off);
}

void *glue_shared_open(GlueShared *g, const char *path, int create,
                      uint32_t magic, uint32_t schema, size_t size,
                      size_t preset_off, size_t preset_size,
                      size_t magic_off, size_t schema_off,
                      size_t seq_off, size_t pseq_off,
                      uint32_t legacy_magic, size_t legacy_size,
                      void (*reset)(GlueShared *, void *), void *reset_user,
                      int (*migrate)(GlueShared *, const void *, void *), void *migrate_user)
{
    if (!path || !*path || !g || !size) return NULL;

    char lockpath[600];
    int ln = snprintf(lockpath, sizeof(lockpath), "%s.lock", path);
    if (ln < 0 || ln >= (int)sizeof(lockpath)) return NULL;
    /* O_CLOEXEC: a forked child (the GUIs spawn ctl scripts) must not inherit
     * the lock fd and keep the flock alive after we close it. */
    int lfd = open(lockpath, O_CREAT | O_RDWR | O_CLOEXEC, 0600);
    if (lfd < 0) return NULL;
    if (flock(lfd, LOCK_EX) != 0) { close(lfd); return NULL; }

    void *sh = NULL;
    for (int attempt = 0; attempt < 4 && !sh; ++attempt) {
        int fd = open(path, O_RDWR | (create ? O_CREAT : 0) | O_CLOEXEC, 0600);
        if (fd < 0) break; /* ENOENT with O_CREAT means the parent dir is gone */

        struct stat st;
        off_t orig_size = 0;
        int was_empty = 0;
        if (fstat(fd, &st) == 0) orig_size = st.st_size;
        void *mem = glue_map(fd, size, &st, &was_empty, create);
        close(fd);
        if (!mem) break;

        if (*(uint32_t *)((char *)mem + magic_off) == magic &&
            *(uint32_t *)((char *)mem + schema_off) == schema &&
            (size_t)st.st_size >= size) {
            glue_shared_desc(g, mem, size, magic, schema,
                             preset_off, preset_size, magic_off, schema_off,
                             seq_off, pseq_off);
            sh = mem;
            break;
        }

        /* Migrate only when the caller actually supplied a migration: with no
         * callback the legacy mapping would be returned with the old header and
         * every later read/write would fail validation. */
        if (create && migrate &&
            *(uint32_t *)((char *)mem + magic_off) == legacy_magic &&
            legacy_size > 0 && orig_size >= (off_t)legacy_size) {
            char bak[600];
            int bfd = glue_make_backup(path, bak, sizeof(bak));
            if (bfd < 0) { munmap(mem, size); break; }
            size_t copy_len = (orig_size > 0 && (size_t)orig_size < size)
                                  ? (size_t)orig_size : size;
            if (glue_copy_to(bfd, mem, copy_len) != 0) { close(bfd); munmap(mem, size); break; }
            close(bfd);
            glue_shared_desc(g, mem, size, magic, schema,
                             preset_off, preset_size, magic_off, schema_off,
                             seq_off, pseq_off);
            if (migrate(g, mem, migrate_user ? migrate_user : mem) != 0) {
                munmap(mem, size);
                break;
            }
            /* The glue owns the header: make sure a callback that forgot it
             * cannot leave a mapping that fails glue_shared_valid(). */
            *(uint32_t *)((char *)mem + magic_off) = magic;
            *(uint32_t *)((char *)mem + schema_off) = schema;
            sh = mem;
            break;
        }

        if (!create) { munmap(mem, size); break; }

        if (was_empty) {
            glue_shared_desc(g, mem, size, magic, schema,
                             preset_off, preset_size, magic_off, schema_off,
                             seq_off, pseq_off);
            if (reset) reset(g, reset_user ? reset_user : mem);
            *(uint32_t *)((char *)mem + magic_off) = magic;
            *(uint32_t *)((char *)mem + schema_off) = schema;
            sh = mem;
            break;
        }

        munmap(mem, size);

        char bak[600];
        int bn = snprintf(bak, sizeof(bak), "%s.bak.%ld.%u",
                          path, (long)time(NULL), glue_open_counter++);
        if (bn < 0 || bn >= (int)sizeof(bak)) break;
        if (rename(path, bak) != 0) {
            if (errno == ENOENT) continue;
            break;
        }
        fd = open(path, O_RDWR | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
        if (fd < 0) {
            if (errno == EEXIST) continue;
            break;
        }
        mem = glue_map(fd, size, &st, &was_empty, 1);
        close(fd);
        if (!mem) break;
        glue_shared_desc(g, mem, size, magic, schema,
                         preset_off, preset_size, magic_off, schema_off,
                         seq_off, pseq_off);
        if (reset) reset(g, reset_user ? reset_user : mem);
        *(uint32_t *)((char *)mem + magic_off) = magic;
        *(uint32_t *)((char *)mem + schema_off) = schema;
        sh = mem;
        break;
    }

    flock(lfd, LOCK_UN);
    close(lfd);
    return sh;
}

void glue_shared_close(GlueShared *g)
{
    if (g && g->base) munmap(g->base, g->size);
    if (g) {
        g->base = NULL;
        g->seq = NULL;
        g->pseq = NULL;
    }
}

static int glue_shared_valid(const GlueShared *g);

int glue_shared_initialised(const GlueShared *g)
{
    return glue_shared_valid(g) && __atomic_load_n(g->seq, __ATOMIC_ACQUIRE) != 0;
}

static int glue_shared_valid(const GlueShared *g)
{
    if (!g || !g->base || !g->seq || !g->pseq) return 0;
    if (g->preset_off > g->size || g->preset_size > g->size - g->preset_off) return 0;
    if (g->magic_off > g->size - 4 || g->schema_off > g->size - 4) return 0;
    if (*(uint32_t *)((char *)g->base + g->magic_off) != g->magic) return 0;
    if (*(uint32_t *)((char *)g->base + g->schema_off) != g->schema) return 0;
    return 1;
}

int glue_shared_read_params(const GlueShared *g, void *preset)
{
    if (!glue_shared_valid(g) || !preset) return 0;
    for (int attempt = 0; attempt < 8; ++attempt) {
        unsigned s1 = __atomic_load_n(g->seq, __ATOMIC_ACQUIRE);
        if (s1 & 1u) continue;
        __atomic_thread_fence(__ATOMIC_ACQUIRE);
        memcpy(preset, (char *)g->base + g->preset_off, g->preset_size);
        __atomic_thread_fence(__ATOMIC_ACQUIRE);
        unsigned s2 = __atomic_load_n(g->seq, __ATOMIC_ACQUIRE);
        if (s1 != s2) continue;
        return 1;
    }
    return 0;
}

void glue_shared_write_params(const GlueShared *g, const void *preset)
{
    if (!glue_shared_valid(g) || !preset) return;

    /* Acquire the odd (writing) state with a CAS instead of a blind store: two
     * writers (e.g. the GUI and a CLI run it spawned, or a tool attaching to the
     * live file) must serialize or their memcpys can interleave under the same
     * even sequence number and hand readers a torn preset that passes the
     * seqlock check. A stuck odd sequence (writer crashed mid-update) is left
     * alone rather than compounded. */
    unsigned s = 0;
    int acquired = 0;
    for (int i = 0; i < 10000; ++i) {
        s = __atomic_load_n(g->seq, __ATOMIC_RELAXED);
        if (s & 1u) continue; /* another writer is updating */
        if (__atomic_compare_exchange_n(g->seq, &s, s + 1u, 0,
                                        __ATOMIC_ACQ_REL, __ATOMIC_RELAXED)) {
            acquired = 1;
            break;
        }
    }
    if (!acquired) return;

    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    memcpy((char *)g->base + g->preset_off, preset, g->preset_size);
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    __atomic_store_n(g->seq, s + 2u, __ATOMIC_RELEASE); /* even = done */
}