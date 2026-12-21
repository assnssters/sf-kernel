#define _VERSION_
#include <windows.h>
#include <winver.h>

#define EXPORT __declspec(dllexport)

/* Version resources are read from the loaded module's PE resource tree.
 * The API hands out a flat copy of the VS_VERSIONINFO block and lets callers
 * walk it with VerQueryValue. */
typedef struct {
    DWORD size;
    BYTE *data;
} VersionBlock;

static BOOL version_block(HMODULE module,DWORD *size,BYTE **data) {
    HRSRC resource=FindResourceW(module,MAKEINTRESOURCEW(1),MAKEINTRESOURCEW(16));
    if (!resource) {
        SetLastError(ERROR_RESOURCE_DATA_NOT_FOUND);
        return FALSE;
    }
    DWORD bytes=SizeofResource(module,resource);
    const void *source=LockResource(LoadResource(module,resource));
    if (!bytes || !source) { SetLastError(ERROR_RESOURCE_DATA_NOT_FOUND); return FALSE; }
    BYTE *copy=HeapAlloc(GetProcessHeap(),0,bytes);
    if (!copy) { SetLastError(ERROR_NOT_ENOUGH_MEMORY); return FALSE; }
    for (DWORD i=0;i<bytes;i++) copy[i]=((const BYTE *)source)[i];
    *size=bytes;
    *data=copy;
    return TRUE;
}

EXPORT DWORD WINAPI GetFileVersionInfoSizeW(LPCWSTR file,LPDWORD handle) {
    if (handle) *handle=0;
    if (!file) { SetLastError(ERROR_INVALID_PARAMETER); return 0; }
    HMODULE module=LoadLibraryExW(file,NULL,LOAD_LIBRARY_AS_DATAFILE);
    if (!module) return 0;
    DWORD size=0;
    BYTE *data=NULL;
    BOOL ok=version_block(module,&size,&data);
    if (ok) HeapFree(GetProcessHeap(),0,data);
    FreeLibrary(module);
    return ok?size:0;
}

EXPORT BOOL WINAPI GetFileVersionInfoW(LPCWSTR file,DWORD handle,DWORD size,void *data) {
    (void)handle;
    if (!file || !data || !size) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    HMODULE module=LoadLibraryExW(file,NULL,LOAD_LIBRARY_AS_DATAFILE);
    if (!module) return FALSE;
    DWORD bytes=0;
    BYTE *source=NULL;
    BOOL ok=version_block(module,&bytes,&source);
    if (ok) {
        if (bytes>size) { SetLastError(ERROR_INSUFFICIENT_BUFFER); ok=FALSE; }
        else for (DWORD i=0;i<bytes;i++) ((BYTE *)data)[i]=source[i];
        HeapFree(GetProcessHeap(),0,source);
    }
    FreeLibrary(module);
    return ok;
}

typedef struct { WORD length,value_length,type; WCHAR key[1]; } VersionNode;

static VersionNode *next_node(VersionNode *node,BYTE *end) {
    BYTE *at=(BYTE *)node+((node->length+3)&~3);
    return at+sizeof(VersionNode)<=end?(VersionNode *)at:NULL;
}

static VersionNode *find_child(VersionNode *parent,LPCWSTR key,BYTE *end) {
    VersionNode *child=(VersionNode *)((BYTE *)parent+((parent->length+3)&~3));
    while (child && (BYTE *)child+sizeof(VersionNode)<=end && child->length) {
        WCHAR name[64];
        unsigned n=0;
        for (;n<63 && child->key[n];n++) name[n]=child->key[n];
        name[n]=0;
        if (!lstrcmpiW(name,key)) return child;
        child=next_node(child,end);
    }
    return NULL;
}

EXPORT BOOL WINAPI VerQueryValueW(const void *data,LPCWSTR sub,LPVOID *out,PUINT length) {
    if (!data || !sub || !out || !length) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    VersionNode *root=(VersionNode *)data;
    BYTE *end=(BYTE *)data+root->length;
    *out=NULL;
    *length=0;
    if (!*sub) {
        *out=(BYTE *)root+sizeof(VersionNode);
        *length=root->value_length;
        return *length>0;
    }
    if (sub[0]=='\\' && !sub[1]) {
        VS_FIXEDFILEINFO *info=(VS_FIXEDFILEINFO *)&root->value_length;
        *out=info;
        *length=root->value_length>=sizeof(*info)?sizeof(*info):0;
        return *length>0;
    }
    VersionNode *table=find_child(root,L"VarFileInfo",end);
    VersionNode *translation=table?find_child(table,L"Translation",end):NULL;
    if (!table || !translation) { SetLastError(ERROR_RESOURCE_TYPE_NOT_FOUND); return FALSE; }
    WORD language=*(WORD *)&translation->value_length;
    WORD codepage=*(((WORD *)&translation->value_length)+1);
    VersionNode *strings=find_child(root,L"StringFileInfo",end);
    if (!strings) { SetLastError(ERROR_RESOURCE_TYPE_NOT_FOUND); return FALSE; }
    WCHAR block[16];
    static const WCHAR hex[]=L"0123456789abcdef";
    for (int i=0;i<4;i++) block[i]=hex[(language>>(12-4*i))&15];
    for (int i=0;i<4;i++) block[4+i]=hex[(codepage>>(12-4*i))&15];
    block[8]=0;
    VersionNode *table_strings=find_child(strings,block,end);
    if (!table_strings) { SetLastError(ERROR_RESOURCE_TYPE_NOT_FOUND); return FALSE; }
    LPCWSTR key=sub;
    if (*key=='\\') key++;
    VersionNode *value=find_child(table_strings,key,end);
    if (!value) { SetLastError(ERROR_RESOURCE_TYPE_NOT_FOUND); return FALSE; }
    *out=(BYTE *)&value->value_length;
    *length=value->value_length;
    return *length>0;
}

EXPORT BOOL WINAPI GetFileVersionInfoA(LPCSTR file,DWORD handle,DWORD size,void *data) {
    WCHAR name[MAX_PATH];
    if (!file || !MultiByteToWideChar(CP_ACP,0,file,-1,name,MAX_PATH)) {
        SetLastError(ERROR_INVALID_PARAMETER); return FALSE;
    }
    return GetFileVersionInfoW(name,handle,size,data);
}

EXPORT DWORD WINAPI GetFileVersionInfoSizeA(LPCSTR file,LPDWORD handle) {
    WCHAR name[MAX_PATH];
    if (!file || !MultiByteToWideChar(CP_ACP,0,file,-1,name,MAX_PATH)) {
        SetLastError(ERROR_INVALID_PARAMETER); return 0;
    }
    return GetFileVersionInfoSizeW(name,handle);
}

EXPORT BOOL WINAPI VerQueryValueA(const void *data,LPCSTR sub,LPVOID *out,PUINT length) {
    WCHAR key[MAX_PATH];
    if (!sub || !MultiByteToWideChar(CP_ACP,0,sub,-1,key,MAX_PATH)) {
        SetLastError(ERROR_INVALID_PARAMETER); return FALSE;
    }
    return VerQueryValueW(data,key,out,length);
}
