#include "kernel.h"
#include "sfpkg.h"

/* Shared container for boot descriptors and kernel packages. The kernel only
 * reads containers; tools/sfpkg.py writes and verifies them. All integers are
 * little-endian, and the boot descriptor keeps the boot archive or a package
 * path, so the BIOS raw-image flow stays unchanged when no descriptor exists. */
#define DESCRIPTOR "boot/initramfs.sfbdl"

typedef struct PACKED {
    u8 magic[4];
    u16 version, header_size;
    u32 flags, entries;
    u64 total_size;
    u32 table_offset, table_size, strings_offset, strings_size, data_offset;
    u32 header_crc;
    u8 reserved[16];
} Package;

typedef struct PACKED {
    u32 name_offset;
    u16 name_length, type;
    u32 mode, data_offset;
    u64 size;
    u32 crc, flags;
    u8 reserved[16];
} Member;

_Static_assert(sizeof(Package) == 64, "package header");
_Static_assert(sizeof(Member) == 48, "package member");

enum { MEMBER_FILE = 1, MEMBER_DIRECTORY = 2 };

#ifndef __aarch64__
/* ext2_read_file keeps the descriptor for the lifetime of the boot, so the
 * command line can be applied after the archive has been unpacked. */
static const u8 *descriptor;
static size_t descriptor_size;
#endif

#ifndef __aarch64__
static const Member *member(const u8 *base, size_t length, const char *magic, const char *name) {
    if (length < sizeof(Package)) return NULL;
    const Package *header = (const Package *)base;
    if (memcmp(header->magic, magic, 4) || header->version != 1 ||
        header->header_size != sizeof(Package) || header->total_size > length) return NULL;
    if (header->table_offset < sizeof(Package) ||
        (u64)header->table_size != (u64)header->entries * sizeof(Member)) return NULL;
    u64 table_end = (u64)header->table_offset + header->table_size;
    u64 strings_end = (u64)header->strings_offset + header->strings_size;
    if (table_end > length || strings_end > length) return NULL;
    size_t name_size = strlen(name);
    const Member *members = (const Member *)(base + header->table_offset);
    for (u32 i = 0; i < header->entries; ++i) {
        const Member *entry = &members[i];
        if (entry->name_length != name_size ||
            (u64)entry->name_offset + name_size > header->strings_size) continue;
        if (memcmp(base + header->strings_offset + entry->name_offset, name, name_size)) continue;
        if (entry->type != MEMBER_FILE || entry->data_offset < header->data_offset ||
            (u64)entry->data_offset + entry->size > length) return NULL;
        return entry;
    }
    return NULL;
}

bool sfpkg_boot(void **archive, size_t *size) {
    void *contents = NULL;
    size_t contents_size = 0;
    if (!ext2_read_file(DESCRIPTOR, &contents, &contents_size, false)) return false;
    descriptor = contents;
    descriptor_size = contents_size;
    const u8 *base = descriptor;
    size_t length = descriptor_size;
    const Member *entry = member(base, length, "SFBD", "initramfs.cpio");
    if (!entry) {
        const Member *package = member(base, length, "SFBD", "package");
        if (!package) {
            logstr("[sfpkg] descriptor has no initramfs.cpio or package\n");
            return false;
        }
        char path[PATH_MAX];
        if (!package->size || package->size >= sizeof(path)) {
            logstr("[sfpkg] invalid package path\n");
            return false;
        }
        memcpy(path, base + package->data_offset, package->size);
        path[package->size] = 0;
        void *package_data;
        size_t package_size;
        if (!ext2_read_file(path, &package_data, &package_size, false)) {
            logstr("[sfpkg] cannot read "); logstr(path); putc('\n');
            return false;
        }
        entry = member(package_data, package_size, "SFKG", "initramfs.cpio");
        if (!entry) {
            logstr("[sfpkg] package has no initramfs.cpio\n");
            return false;
        }
        base = package_data;
        length = package_size;
    }
    *archive = (void *)(base + entry->data_offset);
    *size = entry->size;
    logstr("[sfpkg] initramfs from boot descriptor\n");
    return true;
}
#else
bool sfpkg_boot(void **archive, size_t *size) {
    (void)archive; (void)size;
    return false;
}
#endif

void sfpkg_cmdline(void) {
#ifndef __aarch64__
    if (!descriptor) return;
    const Member *entry = member(descriptor, descriptor_size, "SFBD", "cmdline");
    if (!entry || !entry->size) return;
    Node *node = lookup("/.sfroot", false);
    if (!node) {
        logstr("[sfpkg] cmdline ignored without /.sfroot\n");
        return;
    }
    /* The init reads .sfroot as one option followed by NUL-separated
     * arguments, so store each whitespace-separated token the same way. */
    static char line[4096];
    size_t used = 0, count = 0;
    const char *p = (const char *)descriptor + entry->data_offset;
    const char *end = p + entry->size;
    while (p < end && count < MAX_ARGS) {
        while (p < end && (*p == ' ' || *p == '\t' || *p == '\n')) ++p;
        const char *start = p;
        while (p < end && *p != ' ' && *p != '\t' && *p != '\n') ++p;
        size_t n = p - start;
        if (!n) break;
        if (n >= ARG_SIZE || used + n + 1 > sizeof(line)) {
            logstr("[sfpkg] cmdline too long\n");
            return;
        }
        memcpy(line + used, start, n);
        used += n + 1;
        line[used - 1] = 0;
        ++count;
    }
    if (!count) return;
    node->data = (const u8 *)line;
    node->size = used;
    logstr("[sfpkg] cmdline overrides /.sfroot\n");
#endif
}
