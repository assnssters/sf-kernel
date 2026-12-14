#pragma once
#include <stdint.h>

/* Private SF interface. SfService returns a Win32 error code, including
 * the service-specific errors which have no direct NTSTATUS equivalent. */
enum SfServiceOp {
    SF_SCM_CONNECT, SF_SCM_CREATE, SF_SCM_OPEN, SF_SCM_CLOSE, SF_SCM_DELETE,
    SF_SCM_QUERY, SF_SCM_CONFIG, SF_SCM_ENUM, SF_SCM_START, SF_SCM_CONTROL,
    SF_SCM_CHANGE, SF_SCM_ATTACH, SF_SCM_REPORT, SF_SCM_RECEIVE, SF_SCM_REPLY
};
enum { SF_SCM_LIMIT=16, SF_SCM_ARGS=8, SF_SCM_NAME=192 };
typedef struct {
    char name[SF_SCM_NAME],display[SF_SCM_NAME],command[1024];
    uint32_t start,error;
} SfServiceConfig;
typedef struct {
    uint32_t type,state,accepted,error,specific,checkpoint,hint,pid,flags;
} SfServiceStatus;
typedef struct {
    char name[SF_SCM_NAME],display[SF_SCM_NAME];
    SfServiceStatus status;
} SfServiceEntry;
typedef struct {
    uint32_t count;
    char argv[SF_SCM_ARGS+1][SF_SCM_NAME];
} SfServiceArgs;
typedef struct { uint32_t access; uint64_t handle; } SfServiceOpen;
