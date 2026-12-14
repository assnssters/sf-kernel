#include "kernel.h"

/* FAT32 short names, read only. Cluster numbering starts at two. */
static struct {
    u32 fat, data, root, clusters, spc;
} vol;
typedef struct PACKED {
    char name[11];
    u8 attributes, dates[8];
    u16 high;
    u32 modified;
    u16 low;
    u32 size;
} Entry;
_Static_assert(sizeof(Entry) == 32, "FAT directory entry");
static bool valid(u32 c) { return c >= 2 && c-2 < vol.clusters; }
static u32 next_cluster(u32 c) {
    u32 entries[128];
    if (!valid(c) || !read_sector(vol.fat + c/128,entries)) return 0;
    return entries[c % 128] & 0x0fffffff;
}
static bool cluster_sector(u32 c, u32 index, void *buf) {
    return valid(c) && index < vol.spc && read_sector(vol.data + (c-2)*vol.spc + index,buf);
}
void fat32_init(void) {
    u8 buf[512];
    CHECK(read_sector(0,buf) && buf[466] == 0x0c);
    u32 first = *(u32 *)(buf+470), length = *(u32 *)(buf+474);
    CHECK(length && (u64)first + length <= (1u << 28) && read_sector(first,buf));
    CHECK(*(u16 *)(buf+11) == 512 && *(u16 *)(buf+510) == 0xaa55);
    u32 reserved = *(u16 *)(buf+14), fatsz = *(u32 *)(buf+36), total = *(u32 *)(buf+32);
    vol.spc = buf[13];
    CHECK(vol.spc && !(vol.spc & (vol.spc-1)) && buf[16] && total <= length);
    u64 overhead = reserved + (u64)buf[16]*fatsz;
    CHECK(overhead < total);
    vol.fat = first + reserved;
    vol.data = first + overhead;
    vol.clusters = (total - overhead)/vol.spc;
    vol.root = *(u32 *)(buf+44);
    CHECK(valid(vol.root) && vol.clusters+2 <= (u64)fatsz*128);
    logstr("[fat32] boot partition mounted read-only at /fat\n");
}
static bool matches(const Entry *e, const char *name) {
    char shortname[13];
    int n = 0;
    for (int i=0; i<8 && e->name[i]!=' '; i++) shortname[n++] = e->name[i];
    if (e->name[8]!=' ') shortname[n++] = '.';
    for (int i=8; i<11 && e->name[i]!=' '; i++) shortname[n++] = e->name[i];
    shortname[n] = 0;
    return iequal(shortname,name);
}
static bool find(u32 c, const char *name, Entry *out) {
    Entry entries[16];
    for (u32 hop=0; hop < vol.clusters && valid(c); hop++, c=next_cluster(c)) {
        for (u32 s=0; s<vol.spc; ++s) {
            if (!cluster_sector(c,s,entries)) return false;
            for (size_t i=0; i<COUNT(entries); ++i) {
                Entry *e = &entries[i];
                if (!e->name[0]) return false;
                if ((u8)e->name[0] == 0xe5 || (e->attributes & 8)) continue;
                if (matches(e,name)) { *out = *e; return true; }
            }
        }
    }
    return false;
}
bool fat32_read_file(const char *path, void **out, size_t *size) {
    u32 c = vol.root;
    Entry e = {.attributes=16};
    while (*path) {
        char name[13];
        unsigned n = 0;
        while (*path && *path != '/') {
            if (n == 12) return false;
            name[n++] = *path++;
        }
        name[n] = 0;
        if (!n || !(e.attributes & 16) || !find(c,name,&e)) return false;
        c = (u32)e.high << 16 | e.low;
        if (*path) ++path;
    }
    if ((e.attributes & 16) || e.size > 8*1024*1024) return false;
    u8 *bytes = kmalloc(ROUND((u64)e.size+1,512ull));
    if (!bytes) return false;
    for (u32 off=0; off < e.size; off+=512) {
        u32 index = (off/512) % vol.spc;
        if (off && !index) c = next_cluster(c);
        if (!cluster_sector(c,index,bytes+off)) { kfree(bytes); return false; }
    }
    *out = bytes;
    *size = e.size;
    return true;
}
