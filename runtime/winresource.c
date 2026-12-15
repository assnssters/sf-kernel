#include "win.h"
#include <delayloadhandler.h>

/* Resource child offsets are relative to the root directory, while data RVAs
 * are relative to the module base. SF maps each image in a single region. */
typedef struct { BYTE *base,*root; DWORD image,size; } Resources;
static BOOL resources(HMODULE module,Resources *r) {
    if (!module) module=GetModuleHandleW(NULL);
    if (!module) return FALSE;
    IMAGE_DOS_HEADER *dos=(void *)module;
    r->base=(BYTE *)module;
    IMAGE_NT_HEADERS *nt=(void *)(r->base+dos->e_lfanew);
    const IMAGE_DATA_DIRECTORY *dir=&nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_RESOURCE];
    r->image=nt->OptionalHeader.SizeOfImage;
    if (!dir->VirtualAddress || dir->VirtualAddress>r->image || dir->Size>r->image-dir->VirtualAddress) return FALSE;
    r->root=r->base+dir->VirtualAddress; r->size=dir->Size;
    return TRUE;
}
static const IMAGE_RESOURCE_DIRECTORY_ENTRY *entry(const Resources *r,DWORD off,LPCWSTR id,BOOL fallback) {
    if (off>r->size || r->size-off<sizeof(IMAGE_RESOURCE_DIRECTORY)) return NULL;
    const IMAGE_RESOURCE_DIRECTORY *dir=(void *)(r->root+off);
    unsigned count=dir->NumberOfNamedEntries+dir->NumberOfIdEntries;
    const IMAGE_RESOURCE_DIRECTORY_ENTRY *items=(void *)(dir+1);
    if (!count || count>(r->size-off-sizeof(*dir))/sizeof(*items)) return NULL;
    for (unsigned i=0;i<count;i++) {
        const IMAGE_RESOURCE_DIRECTORY_ENTRY *e=items+i;
        if (e->NameIsString) {
            if (IS_INTRESOURCE(id) || e->NameOffset>r->size-sizeof(WORD)) continue;
            const WORD *s=(void *)(r->root+e->NameOffset);
            if ((*s+1u)*2<=r->size-e->NameOffset && CompareStringOrdinal(s+1,*s,id,-1,TRUE)==CSTR_EQUAL) return e;
        } else if ((ULONG_PTR)id==e->Id) return e;
    }
    return fallback?items:NULL;
}
static HRSRC find(HMODULE module,LPCWSTR type,LPCWSTR name,WORD lang) {
    Resources r;
    DWORD off=0;
    if (!resources(module,&r)) { SetLastError(ERROR_RESOURCE_DATA_NOT_FOUND); return NULL; }
    LPCWSTR ids[]={type,name,MAKEINTRESOURCEW(lang?lang:GetUserDefaultLCID())};
    for (unsigned i=0;i<3;i++) {
        const IMAGE_RESOURCE_DIRECTORY_ENTRY *e=entry(&r,off,ids[i],i==2 && !lang);
        if (!e || e->DataIsDirectory!=(i<2)) { SetLastError(ERROR_RESOURCE_TYPE_NOT_FOUND+i); return NULL; }
        off=e->OffsetToDirectory;
    }
    if (off>r.size || r.size-off<sizeof(IMAGE_RESOURCE_DATA_ENTRY)) return NULL;
    return (HRSRC)(r.root+off);
}
EXPORT HRSRC WINAPI FindResourceW(HMODULE h,LPCWSTR name,LPCWSTR type) { return find(h,type,name,0); }
EXPORT BOOL WINAPI EnumResourceNamesW(HMODULE h,LPCWSTR type,ENUMRESNAMEPROCW fn,LONG_PTR arg) {
    Resources r;
    if (!fn || !resources(h,&r)) return FALSE;
    const IMAGE_RESOURCE_DIRECTORY_ENTRY *e=entry(&r,0,type,FALSE);
    if (!e || !e->DataIsDirectory || e->OffsetToDirectory>r.size-sizeof(IMAGE_RESOURCE_DIRECTORY)) return FALSE;
    const IMAGE_RESOURCE_DIRECTORY *dir=(void *)(r.root+e->OffsetToDirectory);
    unsigned count=dir->NumberOfNamedEntries+dir->NumberOfIdEntries;
    if (count>(r.size-e->OffsetToDirectory-sizeof(*dir))/sizeof(*e)) return FALSE;
    e=(void *)(dir+1);
    for (unsigned i=0;i<count;i++,e++) {
        if (!e->NameIsString) {
            if (!fn(h,type,MAKEINTRESOURCEW(e->Id),arg)) return FALSE;
        } else {
            if (e->NameOffset>r.size-2) return FALSE;
            const WORD *s=(void *)(r.root+e->NameOffset);
            if ((*s+1u)*2>r.size-e->NameOffset) return FALSE;
            WCHAR *name=LocalAlloc(0,(*s+1u)*2);
            if (!name) return FALSE;
            for (unsigned j=0;j<*s;j++) name[j]=s[j+1];
            name[*s]=0;
            BOOL ok=fn(h,type,name,arg);
            LocalFree(name);
            if (!ok) return FALSE;
        }
    }
    return TRUE;
}
EXPORT HRSRC WINAPI FindResourceExW(HMODULE h,LPCWSTR type,LPCWSTR name,WORD lang) { return find(h,type,name,lang); }
EXPORT HGLOBAL WINAPI LoadResource(HMODULE h,HRSRC info) {
    Resources r;
    IMAGE_RESOURCE_DATA_ENTRY *data=(void *)info;
    if (!resources(h,&r) || r.size<sizeof(*data) || (ULONG_PTR)info-(ULONG_PTR)r.root>r.size-sizeof(*data) ||
        data->OffsetToData>r.image || data->Size>r.image-data->OffsetToData) {
        SetLastError(ERROR_RESOURCE_DATA_NOT_FOUND); return NULL;
    }
    return (HGLOBAL)(r.base+data->OffsetToData);
}
EXPORT DWORD WINAPI SizeofResource(HMODULE h,HRSRC info) {
    return LoadResource(h,info)?((IMAGE_RESOURCE_DATA_ENTRY *)info)->Size:0;
}
EXPORT LPVOID WINAPI LockResource(HGLOBAL data) { return data; }

/* Wine's PE startup library uses the Windows 8 delay-load ABI even for
 * console programs, for example to fetch localized help from USER32. */
typedef PVOID (WINAPI *SystemFailure)(LPCSTR,LPCSTR);
EXPORT PVOID WINAPI DelayLoadFailureHook(LPCSTR dll,LPCSTR name) {
    ULONG_PTR args[]={(ULONG_PTR)dll,(ULONG_PTR)name};
    RaiseException(0xc06d0000u|GetLastError(),EXCEPTION_NONCONTINUABLE,2,args);
    return NULL;
}
EXPORT PVOID WINAPI ResolveDelayLoadedAPI(void *base,PCIMAGE_DELAYLOAD_DESCRIPTOR desc,
        PDELAYLOAD_FAILURE_DLL_CALLBACK hook,SystemFailure fallback,IMAGE_THUNK_DATA *slot,ULONG flags) {
    if (flags || !desc || !desc->Attributes.RvaBased) { SetLastError(ERROR_INVALID_PARAMETER); return NULL; }
    BYTE *image=base;
    HMODULE *module=(void *)(image+desc->ModuleHandleRVA);
    IMAGE_THUNK_DATA *iat=(void *)(image+desc->ImportAddressTableRVA);
    IMAGE_THUNK_DATA *names=(void *)(image+desc->ImportNameTableRVA);
    ULONG_PTR thunk=names[slot-iat].u1.AddressOfData;
    LPCSTR dll=(void *)(image+desc->DllNameRVA);
    BOOL ordinal=IMAGE_SNAP_BY_ORDINAL(thunk);
    LPCSTR name=ordinal?MAKEINTRESOURCEA(IMAGE_ORDINAL(thunk)):(LPCSTR)(image+thunk+sizeof(WORD));
    if (!*module) *module=LoadLibraryA(dll);
    PVOID fn=*module?(PVOID)GetProcAddress(*module,name):NULL;
    if (!fn && hook) {
        DELAYLOAD_INFO info={.Size=sizeof(info),.DelayloadDescriptor=desc,.ThunkAddress=slot,
            .TargetDllName=dll,.TargetModuleBase=*module,.LastError=GetLastError()};
        info.TargetApiDescriptor.ImportDescribedByName=!ordinal;
        if (ordinal) info.TargetApiDescriptor.Description.Ordinal=IMAGE_ORDINAL(thunk);
        else info.TargetApiDescriptor.Description.Name=name;
        fn=hook(DELAYLOAD_GPA_FAILURE,&info);
    }
    if (!fn && fallback) fn=fallback(dll,name);
    if (fn) slot->u1.Function=(ULONG_PTR)fn;
    return fn;
}
