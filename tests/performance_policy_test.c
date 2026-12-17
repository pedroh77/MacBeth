// Pure timing policy and a tiny FME table fixture. No game install required.
#include <assert.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <zlib.h>
#include "FNVFramePolicy.h"

#define FME_INDEX_VERSION 7
#define FNV_DATA_HANDLER 1
static const char *master = "base.esm";
static uint32_t rds32(uint32_t p) {
    if (p == FNV_DATA_HANDLER) return 0x1000;
    return p == 0x1218 ? 1 : 0x2000;
}
static const char *gp(uint32_t p) { assert(p == 0x2020); return master; }
typedef struct { uint32_t id; char *text; } Source;
typedef struct { uint32_t quest, script; } QuestScript;
static Source *texts;
static QuestScript *qscripts;
static struct { char *edid; uint32_t id; } edids[32];
static int nedids, ntexts, nqscripts, nsources, scans;
static void edid_add(const char *s, uint32_t id) {
    edids[nedids].edid = strdup(s);
    edids[nedids++].id = id;
}
static void scan_plugin(const char *path, int slot) {
    scans++;
    edid_add("Record", slot);
    texts = realloc(texts, (ntexts + 1) * sizeof *texts);
    texts[ntexts++] = (Source){42, strdup("script")};
    qscripts = realloc(qscripts, (nqscripts + 1) * sizeof *qscripts);
    qscripts[nqscripts++] = (QuestScript){12,42};
    if (!strcmp(path, "source.esp")) nsources++;
}
#include "fme_index.h"

static void scan(int slot, int expected) {
    int old = nedids;
    scan_cached_plugin("test.esp", slot);
    assert(scans == expected && nedids == old+1 && ntexts == nedids && nqscripts == nedids);
    assert(edids[old].id == (uint32_t)slot && !strcmp(edids[old].edid, "Record"));
    assert(texts[old].id == 42 && !strcmp(texts[old].text, "script"));
    assert(qscripts[old].quest == 12 && qscripts[old].script == 42);
}

int main(void) {
    FNVFrameBudget b = {0};
    for (int i = 0; i < 23; i++) assert(fnv_budget_update(&b, 18, 60) == 0);
    assert(fnv_budget_update(&b, 400, 60) == 0);
    assert(fnv_budget_update(&b, 18, 60) == 1);
    for (int i = 0; i < 24; i++) fnv_budget_update(&b, 18, 60);
    assert(b.level == 2);
    for (int i = 0; i < 119; i++) assert(fnv_budget_update(&b, 8, 60) == 2);
    for (int i = 0; i < 160; i++) fnv_budget_update(&b, 8, 60);
    assert(b.level == 0);
    FNVFrameMultiplier m = {0};
    assert(fnv_auto_multiplier(&m, 1./60, 0.01) == 2);
    for (int i = 0; i < 11; i++) assert(fnv_auto_multiplier(&m, 1./120, .04) == 4);
    assert(fnv_auto_multiplier(&m, 1./120, .04) == 2);
    for (int i = 0; i < 119; i++) assert(fnv_auto_multiplier(&m, 0, .02) == 2);
    assert(fnv_auto_multiplier(&m, 0, .02) == 4);

    scan(1, 1);
    scan(1, 1);
    master = "changed.esm";
    scan(1, 2);
    scan(2, 3);
    scan(2, 3);
    char file[256];
    snprintf(file, sizeof file, "Library/Caches/MacBeth-FME/%016llx.idx",
             (unsigned long long)index_hash(0, "test.esp"));
    FILE *fp = fopen(file, "r+b");
    assert(fp && !fseek(fp, -1, SEEK_END));
    fputc(123, fp);
    fclose(fp);
    scan(2, 4);
    assert(!truncate(file, sizeof(IndexHeader)+1));
    scan(2, 5);
    assert(!truncate("test.esp", 4));
    scan(2, 6);
    scan(2, 6);
    scan_cached_plugin("source.esp", 3);
    scan_cached_plugin("source.esp", 3);
    assert(nsources == 2 && scans == 8);
    setenv("FNV_FME_CACHE", "0", 1);
    scan(2, 9);
    return 0;
}
