#define _NTSYSTEM_
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "pe_start.h"

/* Search an AMD64 .pdata array or a table installed by an application. */
typedef struct { PRUNTIME_FUNCTION table; DWORD count; DWORD64 base; } Table;
static Table tables[32];
static unsigned guard;
static void acquire(void) { while (__atomic_exchange_n(&guard,1,__ATOMIC_ACQUIRE)) __asm__("pause"); }
static void release(void) { __atomic_store_n(&guard,0,__ATOMIC_RELEASE); }
BOOLEAN RtlAddFunctionTable(PRUNTIME_FUNCTION entries,DWORD count,DWORD64 base) {
    if (!count || !entries) return FALSE;
    acquire();
    for (unsigned i=0;i<32;i++) if (!tables[i].table) {
        tables[i]=(Table){entries,count,base}; release(); return TRUE;
    }
    release(); return FALSE;
}
BOOLEAN RtlDeleteFunctionTable(PRUNTIME_FUNCTION entries) {
    acquire();
    for (unsigned i=0;i<32;i++) if (entries && tables[i].table==entries) {
        tables[i]=(Table){0}; release(); return TRUE;
    }
    release(); return FALSE;
}
static PRUNTIME_FUNCTION lookup(Table t,DWORD64 pc,PDWORD64 base) {
    DWORD lo=0,hi=t.count;
    while (lo<hi) {
        DWORD mid=lo+(hi-lo)/2;
        PRUNTIME_FUNCTION f=t.table+mid;
        if (pc-t.base<f->BeginAddress) hi=mid;
        else if (pc-t.base>=f->EndAddress) lo=mid+1;
        else { *base=t.base; return f; }
    }
    return NULL;
}
PVOID RtlPcToFileHeader(PVOID pc,PVOID *out) {
    char *peb; __asm__("movq %%gs:0x60,%0":"=r"(peb));
    PeStart *start=(PeStart *)(peb+PE_START_OFFSET);
    for (unsigned i=0;i<start->count;i++) {
        DWORD64 image=start->modules[i].base;
        IMAGE_DOS_HEADER *dos=(void *)image;
        IMAGE_NT_HEADERS64 *nt=(void *)(image+dos->e_lfanew);
        if ((DWORD64)pc-image<nt->OptionalHeader.SizeOfImage) return *out=dos;
    }
    return *out=NULL;
}
PRUNTIME_FUNCTION RtlLookupFunctionEntry(DWORD64 pc,PDWORD64 base,PUNWIND_HISTORY_TABLE history) {
    (void)history;
    void *module;
    IMAGE_DOS_HEADER *dos=RtlPcToFileHeader((void *)pc,&module);
    if (dos) {
        DWORD64 image=(DWORD64)module;
        IMAGE_NT_HEADERS64 *nt=(void *)(image+dos->e_lfanew);
        DWORD size=nt->OptionalHeader.SizeOfImage;
        IMAGE_DATA_DIRECTORY d=nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXCEPTION];
        if (d.VirtualAddress>size || d.Size>size-d.VirtualAddress) return NULL;
        Table t={(void *)(image+d.VirtualAddress),d.Size/sizeof(RUNTIME_FUNCTION),image};
        PRUNTIME_FUNCTION f=lookup(t,pc,base);
        if (f) return f;
    }
    acquire();
    PRUNTIME_FUNCTION f=NULL;
    for (unsigned i=0;i<32 && !f;i++) f=lookup(tables[i],pc,base);
    release(); return f;
}

/* Version 1 UNWIND_INFO. Handle prologues and ordinary function bodies. */
PEXCEPTION_ROUTINE RtlVirtualUnwind(DWORD type,DWORD64 base,DWORD64 pc,PRUNTIME_FUNCTION f,
        PCONTEXT ctx,PVOID *data,PDWORD64 frame,PKNONVOLATILE_CONTEXT_POINTERS saved) {
    DWORD64 *reg=&ctx->Rax;
    if (data) *data=NULL;
    *frame=ctx->Rsp;
    for (unsigned depth=0;depth<16;depth++) {
        BYTE *u=(void *)(base+f->UnwindData);
        if ((u[0]&7)!=1) return NULL;
        unsigned flags=u[0]>>3,count=u[2],fp=u[3]&15;
        DWORD64 pos=pc-base-f->BeginAddress;
        WORD *codes=(WORD *)(u+4);
        if (fp && pos>=u[1]) *frame=reg[fp]-16*(u[3]>>4);
        for (unsigned i=0;i<count;) {
            WORD code=codes[i++]; unsigned op=(code>>8)&15,n=code>>12;
            unsigned extra=op==1?1+!!n:op==4 || op==8?1:op==5 || op==9?2:0;
            if (i+extra>count) return NULL;
            DWORD off=extra?codes[i]:0;
            if (extra==2) off|=(DWORD)codes[i+1]<<16;
            i+=extra;
            if ((code&255)>pos) continue;
            DWORD64 *p;
            switch (op) {
            case 0: case 4: case 5:
                p=(void *)(op?*frame+off*(op==4?8ull:1ull):ctx->Rsp);
                reg[n]=*p;
                if (saved) saved->IntegerContext[n]=p;
                if (!op) ctx->Rsp+=8;
                break;
            case 1: ctx->Rsp+=off*(n?1ull:8ull); break;
            case 2: ctx->Rsp+=n*8+8; break;
            case 3: ctx->Rsp=*frame=reg[fp]-16*(u[3]>>4); break;
            case 8: case 9: {
                M128A *x=(void *)(*frame+off*(op==8?16ull:1ull));
                ctx->FltSave.XmmRegisters[n]=*x;
                if (saved) saved->FloatingContext[n]=x;
                break;
            }
            default: return NULL;
            }
        }
        DWORD *tail=(void *)(codes+((count+1)&~1u));
        if (flags&4) { f=(void *)tail; continue; }
        ctx->Rip=*(DWORD64 *)ctx->Rsp; ctx->Rsp+=8;
        if (pos>=u[1] && (flags&type&3)) {
            if (data) *data=tail+1;
            return (PEXCEPTION_ROUTINE)(base+*tail);
        }
        return NULL;
    }
    return NULL;
}

_Noreturn void RtlExitUserProcess(unsigned);
void RtlUnwindEx(PVOID target,PVOID ip,PEXCEPTION_RECORD record,PVOID value,PCONTEXT ctx,PUNWIND_HISTORY_TABLE history) {
    RtlCaptureContext(ctx);
    EXCEPTION_RECORD local={.ExceptionCode=0xc0000027,.ExceptionAddress=__builtin_return_address(0)};
    PEXCEPTION_RECORD ex=record?record:&local;
    ex->ExceptionFlags|=EXCEPTION_UNWINDING|(target?0:EXCEPTION_EXIT_UNWIND);
    DWORD64 low,high;
    __asm__("movq %%gs:0x10,%0; movq %%gs:0x8,%1":"=r"(low),"=r"(high));
    while (ctx->Rip && ctx->Rsp>=low && ctx->Rsp<=high-8) {
        DISPATCHER_CONTEXT d={.ControlPc=ctx->Rip,.TargetIp=(DWORD64)ip,.ContextRecord=ctx,.HistoryTable=history};
        d.FunctionEntry=RtlLookupFunctionEntry(ctx->Rip,&d.ImageBase,history);
        CONTEXT next=*ctx;
        d.EstablisherFrame=ctx->Rsp;
        if (d.FunctionEntry) d.LanguageHandler=RtlVirtualUnwind(UNW_FLAG_UHANDLER,d.ImageBase,ctx->Rip,
                d.FunctionEntry,&next,&d.HandlerData,&d.EstablisherFrame,NULL);
        else { next.Rip=*(DWORD64 *)next.Rsp; next.Rsp+=8; }
        if (next.Rsp<=ctx->Rsp || d.EstablisherFrame>=high || d.EstablisherFrame<low) break;
        BOOL reached=target==(PVOID)d.EstablisherFrame;
        if (reached) ex->ExceptionFlags|=EXCEPTION_TARGET_UNWIND;
        if (d.LanguageHandler) d.LanguageHandler(ex,(PVOID)d.EstablisherFrame,ctx,&d);
        if (reached) {
            ctx->Rip=(DWORD64)ip; ctx->Rax=(DWORD64)value;
            RtlRestoreContext(ctx,ex);
        }
        *ctx=next;
    }
    RtlExitUserProcess(target?0xc0000029:ex->ExceptionCode);
}
void RtlUnwind(PVOID target,PVOID ip,PEXCEPTION_RECORD ex,PVOID value) {
    CONTEXT ctx;
    RtlUnwindEx(target,ip,ex,value,&ctx,NULL);
}
