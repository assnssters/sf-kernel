#pragma once
#include "screen.h"

#define SCREEN_DC ((HDC)1)
__declspec(dllimport) LONG SfDisplay(ULONG_PTR,void *);
__declspec(dllimport) ULONG RtlNtStatusToDosError(LONG);

static inline BOOL display_call(ULONG_PTR op,void *data) {
    LONG rc=SfDisplay(op,data);
    if (!rc) return TRUE;
    SetLastError(RtlNtStatusToDosError(rc));
    return FALSE;
}
