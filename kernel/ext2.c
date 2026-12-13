#include "kernel.h"

/* MBR partition 1. */
static u32 first, sectors, blocks, block_size, per_group, inode_size;
static bool read_block(u32 block, void *out) {
    if (block >= blocks) return false;
    for (u32 i = 0; i < block_size/512; ++i)
        if (!read_sector(first + block * (block_size/512) + i, (u8 *)out + i*512)) return false;
    return true;
}
void ext2_init(void) {
    u8 buf[512];
    CHECK(read_sector(0, buf) && buf[450] == 0x83);
    memcpy(&first, buf + 454, 4);
    memcpy(&sectors, buf + 458, 4);
    CHECK(first && (u64)first + sectors <= (1u << 28) && sectors >= 4);
    CHECK(read_sector(first + 2, buf));
    CHECK(*(u16 *)(buf + 56) == 0xef53 && *(u32 *)(buf + 24) <= 2);
    block_size = 1024u << *(u32 *)(buf + 24);
    blocks = *(u32 *)(buf + 4);
    per_group = *(u32 *)(buf + 40);
    inode_size = *(u16 *)(buf + 88);
    CHECK(blocks <= sectors / (block_size/512) && per_group && inode_size >= 128 && !(block_size % inode_size));
    CHECK(!(*(u32 *)(buf + 96) & ~2u));
    logstr("[ext2] IDE partition mounted read-only at /disk, block size="); number(block_size); putc('\n');
}
struct PACKED Inode { u16 mode, uid; u32 size; u8 meta[32]; u32 data[15]; };
static bool inode(u32 ino, struct Inode *out) {
    u8 buf[4096];
    if (!ino) return false;
    u32 group = (ino-1)/per_group;
    if (group >= block_size/32 || !read_block(block_size == 1024 ? 2 : 1, buf)) return false;
    u64 table = *(u32 *)(buf + group*32 + 8);
    u64 off = (u64)((ino-1) % per_group) * inode_size;
    if (table + off/block_size >= blocks || !read_block(table + off/block_size, buf)) return false;
    memcpy(out, buf + off%block_size, sizeof(*out));
    return true;
}
static bool data_block(struct Inode *in, u32 index, u8 *buf) {
    static u32 indirect[1024], cached_block, outer[1024], cached_outer;
    u32 sector;
    if (index < 12) sector = in->data[index];
    else {
        u32 per=block_size/4,table=in->data[12];
        index-=12;
        if (index>=per) {
            index-=per;
            if (index/per>=per) return false;
            if (!in->data[13]) goto hole;
            if (cached_outer!=in->data[13]) {
                cached_outer=0;
                if (!read_block(in->data[13],outer)) return false;
                cached_outer=in->data[13];
            }
            table=outer[index/per]; index%=per;
        }
        if (!table) goto hole;
        if (cached_block != table) {
            cached_block = 0;
            if (!read_block(table, indirect)) return false;
            cached_block = table;
        }
        sector = indirect[index];
    }
    if (sector) return read_block(sector, buf);
hole:
    /* mke2fs -d may omit a full subtree of zero blocks in a sparse file. */
    memset(buf, 0, block_size);
    return true;
}
static u32 find(struct Inode *dir, const char *name, size_t n, bool fold) {
    u8 buf[4096];
    if ((dir->mode & 0xf000) != 0x4000) return 0;
    for (u32 b = 0; b < dir->size / block_size; ++b) {
        if (!data_block(dir, b, buf)) return 0;
        for (u32 off = 0; off + 8 <= block_size;) {
            const u8 *entry = buf + off;
            u16 len = *(u16 *)(entry + 4);
            if (len < 8 || off + len > block_size || len < 8 + entry[6]) return 0;
            if (entry[6] == n) {
                if (!memcmp(entry + 8, name, n)) return *(u32 *)entry;
                if (fold) {
                    char actual[256], expected[256];
                    memcpy(actual,entry+8,n); actual[n] = 0;
                    memcpy(expected,name,n); expected[n] = 0;
                    if (iequal(actual,expected)) return *(u32 *)entry;
                }
            }
            off += len;
        }
    }
    return 0;
}
bool ext2_read_file(const char *path, void **out, size_t *size, bool fold) {
    struct Inode file;
    if (!inode(2, &file)) return false;
    while (*path) {
        size_t n = 0;
        while (path[n] && path[n] != '/') ++n;
        if (!n || !inode(find(&file, path, n, fold), &file)) return false;
        path += n + (path[n] == '/');
    }
    if ((file.mode & 0xf000) != 0x8000 || file.size > 64*1024*1024) return false;
    u8 *result = kmalloc(ROUND((u64)file.size + 1, (u64)block_size));
    if (!result) return false;
    for (u32 off = 0; off < file.size; off += block_size) {
        if (!data_block(&file, off/block_size, result + off)) { kfree(result); return false; }
    }
    *out = result;
    *size = file.size;
    return true;
}
