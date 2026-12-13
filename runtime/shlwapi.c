#include <windows.h>

#define EXPORT __declspec(dllexport)
#define PATH_HELPERS(suffix,type) \
EXPORT BOOL WINAPI PathIsRelative##suffix(const type *s) { \
    return !s || !*s || (*s!='/' && *s!='\\' && s[1]!=':'); \
} \
EXPORT type *WINAPI PathFindFileName##suffix(const type *path) { \
    const type *name=path; \
    for (const type *s=path;*s;s++) if (*s=='/' || *s=='\\' || *s==':') name=s+1; \
    return (type *)name; \
} \
EXPORT type *WINAPI PathFindExtension##suffix(const type *path) { \
    type *s=PathFindFileName##suffix(path),*dot=NULL; \
    for (;*s;s++) if (*s=='.') dot=s; \
    return dot?dot:s; \
} \
EXPORT BOOL WINAPI PathFileExists##suffix(const type *s) { \
    return GetFileAttributes##suffix(s)!=INVALID_FILE_ATTRIBUTES; \
} \
EXPORT BOOL WINAPI PathIsDirectory##suffix(const type *s) { \
    DWORD attr=GetFileAttributes##suffix(s); \
    return attr!=INVALID_FILE_ATTRIBUTES && (attr&FILE_ATTRIBUTE_DIRECTORY); \
}
PATH_HELPERS(A,char)
PATH_HELPERS(W,WCHAR)
