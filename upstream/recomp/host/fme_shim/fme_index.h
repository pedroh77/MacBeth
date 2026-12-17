// Included in the MacBeth build of fme_script.c, between scan_plugin and build_edids.
// Only cache plugins without source-only scripts. Always let FME read compilable source
// from the plugin. Keep insertion order and let the regular final qsort handle overrides.
#pragma once

typedef struct {
    uint64_t version, order, device, inode, size;
    int64_t mtime, mtime_ns, ctime, ctime_ns;
    uint32_t slot, ids, scripts, quests, bytes, crc;
} IndexHeader;

enum { INDEX_LIMIT = 64 * 1024 * 1024 };

static uint64_t index_hash(uint64_t h, const char *text) {
    do {
        h = (h ^ (unsigned char)*text) * UINT64_C(1099511628211);
    } while (*text++);
    return h;
}

static uint64_t index_order(void) {
    uint32_t d = rds32(FNV_DATA_HANDLER);
    uint64_t h = UINT64_C(14695981039346656037);
    for (uint32_t i = 0; i < rds32(d + 0x218) && i < 255; i++) {
        uint32_t f = rds32(d + 0x21c + 4 * i);
        h = index_hash(h, f ? (const char *)gp(f + 0x20) : "");
    }
    return h;
}

static int index_key(const char *plugin, int slot, IndexHeader *key) {
    struct stat st;
    if (stat(plugin, &st) || !S_ISREG(st.st_mode)) return 0; // VFS-aware
    *key = (IndexHeader){ FME_INDEX_VERSION, index_order(), st.st_dev, st.st_ino, st.st_size,
                          st.st_mtimespec.tv_sec, st.st_mtimespec.tv_nsec,
                          st.st_ctimespec.tv_sec, st.st_ctimespec.tv_nsec, (uint32_t)slot, 0,0,0,0,0 };
    return 1;
}

static uint32_t index_crc(IndexHeader h, const unsigned char *data) {
    h.crc = 0;
    return (uint32_t)crc32(crc32(0, (const Bytef *)&h, sizeof h), data, h.bytes);
}

static int index_read(const char *file, const IndexHeader *key) {
    FILE *fp = fopen(file, "rb");
    if (!fp) return 0;
    IndexHeader h;
    unsigned char *data = NULL;
    int ok = 0;
    if (fread(&h, sizeof h, 1, fp) != 1 || memcmp(&h, key, offsetof(IndexHeader, ids)) ||
        h.bytes > INDEX_LIMIT || h.quests > h.bytes / sizeof(QuestScript) ||
        h.ids > h.bytes / 5 || h.scripts > h.bytes / 5) goto done;
    data = malloc(h.bytes);
    if (!data || fread(data, 1, h.bytes, fp) != h.bytes || fgetc(fp) != EOF ||
        index_crc(h, data) != h.crc) goto done;

    // Validate the complete record stream before appending anything to FME's live tables.
    size_t quest_bytes = h.quests * sizeof(QuestScript);
    unsigned char *end = data + h.bytes - quest_bytes;
    unsigned char *p = data;
    for (uint32_t i = 0; i < h.ids + h.scripts; i++) {
        if (end - p < 5) goto done;
        p += 4;
        unsigned char *nul = memchr(p, 0, (size_t)(end - p));
        if (!nul || nul-p > (i < h.ids ? 299 : 65535)) goto done;
        p = nul + 1;
    }
    if (p != end) goto done;
    if (h.scripts) {
        Source *more = realloc(texts, (ntexts + h.scripts) * sizeof *texts);
        if (!more) goto done;
        texts = more;
    }
    if (h.quests) {
        QuestScript *more = realloc(qscripts, (nqscripts + h.quests) * sizeof *qscripts);
        if (!more) goto done;
        qscripts = more;
        memcpy(qscripts + nqscripts, end, quest_bytes);
        nqscripts += h.quests;
    }
    p = data;
    for (uint32_t i = 0; i < h.ids + h.scripts; i++) {
        uint32_t id;
        memcpy(&id, p, sizeof id);
        p += 4;
        if (i < h.ids) edid_add((char *)p, id);
        else texts[ntexts++] = (Source){id, strdup((char *)p)};
        p += strlen((char *)p) + 1;
    }
    ok = 1;
done:
    free(data);
    fclose(fp);
    return ok;
}

static void index_write(const char *file, IndexHeader h, int first, int script, int quest) {
    h.ids = nedids - first;
    h.scripts = ntexts - script;
    h.quests = nqscripts - quest;
    if (!h.ids) return;
    char *data = NULL;
    size_t size = 0;
    FILE *buf = open_memstream(&data, &size);
    if (!buf) return;
    for (int i = first; i < nedids; i++) {
        fwrite(&edids[i].id, 4, 1, buf);
        fwrite(edids[i].edid, 1, strlen(edids[i].edid)+1, buf);
    }
    for (int i = script; i < ntexts; i++) {
        fwrite(&texts[i].id, 4, 1, buf);
        fwrite(texts[i].text, 1, strlen(texts[i].text)+1, buf);
    }
    if (h.quests) fwrite(qscripts + quest, sizeof *qscripts, h.quests, buf);
    int error = ferror(buf);
    if (fclose(buf) || error || size > INDEX_LIMIT) { free(data); return; }
    h.bytes = (uint32_t)size;
    h.crc = index_crc(h, (unsigned char *)data);
    char tmp[1600];
    snprintf(tmp, sizeof tmp, "%s.XXXXXX", file);
    int fd = mkstemp(tmp);
    if (fd >= 0) {
        FILE *fp = fdopen(fd, "wb");
        int ok = fp && fwrite(&h, sizeof h, 1, fp) == 1 && fwrite(data, 1, size, fp) == size;
        if (fp) { if (fclose(fp)) ok = 0; }
        else close(fd);
        if (!ok || rename(tmp, file)) unlink(tmp);
    }
    free(data);
}

static void scan_cached_plugin(const char *path, int self) {
    const char *home = getenv("HOME"), *opt = getenv("FNV_FME_CACHE");
    char dir[1400], file[1500];
    IndexHeader key, after;
    if (!home || !*home || (opt && *opt == '0') ||
        snprintf(dir, sizeof dir, "%s/Library/Caches/MacBeth-FME", home) >= (int)sizeof dir ||
        !index_key(path, self, &key)) {
        scan_plugin(path, self);
        return;
    }
    snprintf(file, sizeof file, "%s/%016llx.idx", dir, (unsigned long long)index_hash(0, path));
    if (index_read(file, &key)) return;
    int first = nedids, script = ntexts, quest = nqscripts, source = nsources;
    scan_plugin(path, self);
    if (nsources == source && nedids > first && index_key(path, self, &after) &&
        !memcmp(&key, &after, sizeof key)) {
        mkdir(dir, 0700);
        index_write(file, key, first, script, quest);
    }
}
