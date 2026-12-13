#pragma once
#include <stdint.h>

/* Private interface shared by kernel32 and the SF NT subsystem. */
enum SfPathOp { SF_CWD, SF_CHDIR, SF_FULL, SF_INFO, SF_MKDIR, SF_RMDIR, SF_DELETE, SF_MODE, SF_TIMES, SF_MOVE };
typedef struct {
    uint64_t bytes, position;
    uint32_t attributes, type, inode, links, access, modified;
} SfInfo;
typedef struct {
    uint64_t offset;
    char name[256];
} SfDir;
typedef struct {
    uint64_t path,cwd,argv,env,stdio[3];
    uint32_t suspended,inherit;
} SfSpawnInfo;
