/* SPDX-License-Identifier: LGPL-2.1-or-later */
#pragma once
#ifdef SF_WINE_USER32
#define _USER32_
#endif
#ifdef SF_WINE_COMCTL32
#define _COMCTL32_
#endif
#ifdef SF_WINE_SHELL32
#define _SHELL32_
#define UNICODE
#endif
#ifdef SF_WINE_CRYPT32
#define WINIMPM
#endif
#include <windows.h>
#ifdef SF_WINE_COMCTL32
#include <commctrl.h>
#endif
#include <stdbool.h>
#include <string.h>
#include <stdlib.h>
#include <wchar.h>
#ifndef DECLSPEC_HOTPATCH
#define DECLSPEC_HOTPATCH
#endif
#define TRACE(...) ((void)0)
#define FIXME(...) ((void)0)
#define ARRAY_SIZE(a) (sizeof(a)/sizeof((a)[0]))

#ifdef SF_WINE_SHELL32
#include <commctrl.h>
#include <shlwapi.h>
#include "cpanel.h"
#include "control.h"
#define MAX_STRING_LEN 1024
#define WARN(...) ((void)0)
#define shell32_hInstance GetModuleHandleW(L"shell32.dll")
#define ListView_InsertColumnW ListView_InsertColumn
#define ListView_InsertItemW ListView_InsertItem
#define ListView_SetItemTextW ListView_SetItemText
#define swprintf(buf,size,...) wsprintfW(buf,__VA_ARGS__)
#endif

#ifdef SF_WINE_NTDLL
typedef struct { ULONG SizeOfBitMap; ULONG *Buffer; } RTL_BITMAP,*PRTL_BITMAP;
typedef const RTL_BITMAP *PCRTL_BITMAP;
typedef struct { ULONG StartingIndex,NumberOfBits; } RTL_BITMAP_RUN,*PRTL_BITMAP_RUN;
/* NTDLL loads before the CRT. Keep the bitmap helpers self-contained. */
static inline void fill_bytes(void *ptr,int byte,size_t size) {
    BYTE *p=ptr;
    while (size--) *p++=byte;
}
static inline void sort_runs(RTL_BITMAP_RUN *runs,ULONG count,int (*compare)(const void *,const void *)) {
    for (ULONG i=1;i<count;i++) {
        RTL_BITMAP_RUN r=runs[i];
        ULONG j=i;
        while (j && compare(&runs[j-1],&r)>0) { runs[j]=runs[j-1]; j--; }
        runs[j]=r;
    }
}
#define memset fill_bytes
#define qsort(data,count,size,cmp) sort_runs(data,count,cmp)
#endif

#ifdef SF_WINE_CRYPT32
/* Only used to decode ASCII hexadecimal digits. */
#define towlower(c) (((c)>='A' && (c)<='F')?(c)+32:(c))
#endif

#ifdef SF_WINE_KERNELBASE
#undef WINPATHCCHAPI
#define WINPATHCCHAPI
#include <pathcch.h>
#define STRSAFE_E_INSUFFICIENT_BUFFER HRESULT_FROM_WIN32(ERROR_INSUFFICIENT_BUFFER)
/* Only drive letters, GUIDs and the fixed ASCII UNC/Volume prefixes use
 * case-insensitive comparisons here. Preserve the actual UTF-16 filenames. */
static inline WCHAR lower_ascii(WCHAR c) { return c>='A' && c<='Z'?c+32:c; }
#undef isalpha
#undef isxdigit
#define isalpha(c) (lower_ascii(c)>='a' && lower_ascii(c)<='z')
#define isxdigit(c) (((c)>='0' && (c)<='9') || (lower_ascii(c)>='a' && lower_ascii(c)<='f'))
static inline int compare_prefix(const WCHAR *a,const WCHAR *b,size_t n) {
    while (n && *a && lower_ascii(*a)==lower_ascii(*b)) { ++a; ++b; --n; }
    return n?lower_ascii(*a)-lower_ascii(*b):0;
}
#define wcsnicmp compare_prefix
static inline WCHAR *StrRChrW(const WCHAR *start,const WCHAR *end,WCHAR c) {
    if (!end) end=start+lstrlenW(start);
    while (end>start) if (*--end==c) return (WCHAR *)end;
    return NULL;
}
#endif
