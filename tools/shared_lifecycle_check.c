/* Shared-file lifecycle: old-layout migration + backup, short-file extension,
 * compatible reopen, corrupt-file backup, and no-create on a missing file. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <glob.h>
#include <sys/stat.h>
#include "huruverb_shared.h"

#define CHECK(cond, ...) do { ++checks; if (!(cond)) { ++failures; \
    fprintf(stderr, "FAIL %s:%d: ", __FILE__, __LINE__); \
    fprintf(stderr, __VA_ARGS__); fprintf(stderr, "\n"); } } while (0)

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
} LegacyHv;

static int write_legacy(const char *path)
{
    int fd = open(path, O_RDWR | O_CREAT | O_TRUNC, 0600);
    if (fd < 0) return -1;
    LegacyHv old;
    memset(&old, 0, sizeof(old));
    old.magic = 0x48565631u; /* HVV1 */
    old.fs = 48000;
    old.seq = 7;
    hv_preset_default(&old.preset);
    old.preset.space = 0.42f;
    old.pseq = 3;
    old.running = 1;
    old.frames = 123456;
    old.in_level_db = -12.0f;
    old.out_level_db = -20.0f;
    for (int i = 0; i < HV_BINS; ++i) old.in_bins_db[i] = (float)(i + 1);
    if (write(fd, &old, sizeof(old)) != (ssize_t)sizeof(old)) { close(fd); return -1; }
    close(fd);
    return 0;
}

static int write_new(const char *path, float space, unsigned long long frames)
{
    int fd = open(path, O_RDWR | O_CREAT | O_TRUNC, 0600);
    if (fd < 0) return -1;
    HvShared sh;
    memset(&sh, 0, sizeof(sh));
    sh.magic = HV_SHARED_MAGIC;
    sh.schema = HV_SCHEMA;
    sh.fs = 48000;
    sh.seq = 9;
    hv_preset_default(&sh.preset);
    sh.preset.space = space;
    sh.pseq = 4;
    sh.running = 0;
    sh.frames = frames;
    if (write(fd, &sh, sizeof(sh)) != (ssize_t)sizeof(sh)) { close(fd); return -1; }
    close(fd);
    return 0;
}

static int count_backups(const char *path)
{
    char pat[700];
    snprintf(pat, sizeof(pat), "%s.bak.*", path);
    glob_t g;
    int n = (glob(pat, 0, NULL, &g) == 0) ? (int)g.gl_pathc : 0;
    if (g.gl_pathc) globfree(&g);
    return n;
}

static int backup_is_legacy(const char *bak)
{
    int fd = open(bak, O_RDONLY);
    if (fd < 0) return 0;
    LegacyHv old;
    ssize_t n = read(fd, &old, sizeof(old));
    close(fd);
    if (n != (ssize_t)sizeof(old)) return 0;
    return old.magic == 0x48565631u && old.preset.space == 0.42f
        && old.frames == 123456 && old.in_bins_db[0] == 1.0f;
}

int main(void)
{
    int checks = 0, failures = 0;
    char path[512], path2[512], path3[512], path4[512];
    snprintf(path, sizeof(path), "/tmp/hv-life-%d.shared", (int)getpid());
    snprintf(path2, sizeof(path2), "/tmp/hv-life2-%d.shared", (int)getpid());
    snprintf(path3, sizeof(path3), "/tmp/hv-life3-%d.shared", (int)getpid());
    snprintf(path4, sizeof(path4), "/tmp/hv-life4-%d.shared", (int)getpid());
    unlink(path); unlink(path2); unlink(path3);
    char lock[600];
    snprintf(lock, sizeof(lock), "%s.lock", path); unlink(lock);

    /* 1. old-layout file with a known preset: must migrate and back up. */
    CHECK(write_legacy(path) == 0, "write legacy file");
    HvShared *sh = hv_shared_open(path, 1);
    CHECK(sh != NULL, "open legacy returned NULL");
    if (sh) {
        CHECK(sh->magic == HV_SHARED_MAGIC, "magic after migrate %x", sh->magic);
        CHECK(sh->schema == HV_SCHEMA, "schema after migrate %u", sh->schema);
        CHECK(sh->preset.space == 0.42f, "preset not migrated (space %.3f)", sh->preset.space);
        CHECK(sh->seq == 7, "seq not migrated (%u)", sh->seq);
        CHECK(sh->frames == 123456, "frames not migrated (%llu)", sh->frames);
        CHECK(sh->running == 1, "running not migrated (%d)", sh->running);
        CHECK(sh->bypassed == 0, "bypassed should start 0 (%d)", sh->bypassed);
        CHECK(sh->in_bins_db[0] == 1.0f, "bins not migrated");
        printf("ok  legacy schema migrated in place (preset/bins/frames kept)\n");
        hv_shared_close(sh);
    }
    int nb = count_backups(path);
    CHECK(nb == 1, "expected 1 backup after migrate, got %d", nb);
    if (nb == 1) {
        char pat[700];
        snprintf(pat, sizeof(pat), "%s.bak.*", path);
        glob_t g;
        if (glob(pat, 0, NULL, &g) == 0 && g.gl_pathc > 0) {
            CHECK(backup_is_legacy(g.gl_pathv[0]),
                  "backup does not contain the old preset/bins");
            printf("ok  old-layout file backed up before migration\n");
        }
        globfree(&g);
    }

    /* 2. short new-schema file: extend to mapping size, keep preset. */
    CHECK(write_new(path2, 0.81f, 777) == 0, "write short new file");
    struct stat st;
    CHECK(stat(path2, &st) == 0, "stat short file");
    if (st.st_size > 0 && st.st_size < (off_t)(1024 * 1024)) {
        HvShared *sh2 = hv_shared_open(path2, 1);
        CHECK(sh2 != NULL, "open short new file returned NULL");
        if (sh2) {
            CHECK(sh2->preset.space == 0.81f, "short preset not preserved (%.3f)", sh2->preset.space);
            CHECK(sh2->frames == 777, "short frames not preserved (%llu)", sh2->frames);
            CHECK(stat(path2, &st) == 0 && st.st_size == (off_t)(1024 * 1024),
                  "short file not extended to mapping size (%ld)", (long)st.st_size);
            printf("ok  short new-schema file extended, preset preserved\n");
            hv_shared_close(sh2);
        }
        CHECK(count_backups(path2) == 0, "compatible new file was backed up");
    }

    /* 3. corrupt file: backed up, new default created, no silent wipe. */
    {
        int fd = open(path3, O_RDWR | O_CREAT | O_TRUNC, 0600);
        CHECK(fd >= 0, "create corrupt file");
        if (fd >= 0) {
            const char *bad = "XXXXBAD!";
            if (write(fd, bad, 8) != 8) {}
            close(fd);
        }
    }
    HvShared *sh3 = hv_shared_open(path3, 1);
    CHECK(sh3 != NULL, "open corrupt file returned NULL");
    if (sh3) {
        HvPreset def;
        hv_preset_default(&def);
        CHECK(sh3->preset.space == def.space, "corrupt file did not reset to default (%.3f)", sh3->preset.space);
        CHECK(sh3->schema == HV_SCHEMA, "corrupt file not schema %u", sh3->schema);
        printf("ok  corrupt file backed up and reset to default\n");
        hv_shared_close(sh3);
    }
    CHECK(count_backups(path3) == 1, "corrupt file was not backed up");

    /* 4. create=0 on a corrupt file: NULL, file untouched. Missing file:
     * NULL and not created. */
    {
        int fd = open(path4, O_RDWR | O_CREAT | O_TRUNC, 0600);
        CHECK(fd >= 0, "create corrupt file 4");
        if (fd >= 0) {
            const char *bad = "XXXXBAD!";
            if (write(fd, bad, 8) != 8) {}
            close(fd);
        }
        CHECK(hv_shared_open(path4, 0) == NULL, "create=0 on corrupt returned non-NULL");
        unsigned char m[4] = {0};
        int rfd = open(path4, O_RDONLY);
        if (rfd >= 0) { read(rfd, m, 4); close(rfd); }
        CHECK(m[0] == 'X' && m[1] == 'X' && m[2] == 'X' && m[3] == 'X',
              "create=0 modified the corrupt file");
        CHECK(count_backups(path4) == 0, "create=0 backed up/modified the corrupt file");
        HvShared *sh4 = hv_shared_open(path4, 1);
        CHECK(sh4 != NULL && sh4->schema == HV_SCHEMA,
              "create=1 did not recover the corrupt file");
        CHECK(count_backups(path4) == 1, "create=1 did not back up the corrupt file");
        if (sh4) hv_shared_close(sh4);
        printf("ok  create=0 leaves corrupt file alone; create=1 backs it up\n");
        unlink(path4);
        char bpat[700];
        snprintf(bpat, sizeof(bpat), "%s.bak.*", path4);
        glob_t g;
        if (glob(bpat, 0, NULL, &g) == 0) { for (size_t i = 0; i < g.gl_pathc; ++i) unlink(g.gl_pathv[i]); globfree(&g); }
    }
    HvShared *none = hv_shared_open("/tmp/hv-life-missing-%d.shared", 0);
    CHECK(none == NULL, "create=0 on missing returned non-NULL");
    CHECK(access("/tmp/hv-life-missing-%d.shared", F_OK) != 0, "create=0 created the file");
    printf("ok  create=0 leaves files alone / missing returns NULL\n");

    printf("\n%d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
