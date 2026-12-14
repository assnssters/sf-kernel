#pragma once
#include <windows.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

static inline int same(const char *a,const char *b) { return !_stricmp(a,b); }
static inline const char *program(void) {
    static char path[MAX_PATH];
    GetModuleFileNameA(NULL,path,sizeof(path));
    char *name=strrchr(path,'\\');
    return name?name+1:path;
}
static inline int failed(const char *name) {
    DWORD code=GetLastError();
    fprintf(stderr,"%s: Windows error %lu\n",name,code);
    return 1;
}
static inline int display_file(const char *name) {
    FILE *in=name?fopen(name,"rb"):stdin;
    if (!in) return failed(name);
    char data[2048]; size_t n;
    while ((n=fread(data,1,sizeof(data),in))) if (fwrite(data,1,n,stdout)!=n) break;
    int rc=ferror(in) || ferror(stdout);
    if (name) fclose(in);
    return rc;
}
static inline int directory(const char *name,int brief) {
    char path[MAX_PATH];
    DWORD attributes=GetFileAttributesA(name);
    if (strlen(name)+3>sizeof(path)) return 1;
    strcpy(path,name);
    if (attributes!=INVALID_FILE_ATTRIBUTES && (attributes&FILE_ATTRIBUTE_DIRECTORY)) strcat(path,"\\*");
    WIN32_FIND_DATAA data;
    HANDLE h=FindFirstFileA(path,&data);
    if (h==INVALID_HANDLE_VALUE) return failed(path);
    do {
        if (!brief) {
            if (data.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY) printf("       <DIR> ");
            else printf("%12llu ",((unsigned long long)data.nFileSizeHigh<<32)|data.nFileSizeLow);
        }
        puts(data.cFileName);
    } while (FindNextFileA(h,&data));
    FindClose(h); return 0;
}
