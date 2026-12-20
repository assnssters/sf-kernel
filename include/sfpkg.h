#pragma once
#include <stdbool.h>
#include <stddef.h>

/* Boot descriptor (.sfbdl) and kernel package (.sfkg) reader.
 * See docs/boot-format.md for the on-disk layout. */
bool sfpkg_boot(void **archive, size_t *size);
void sfpkg_cmdline(void);
