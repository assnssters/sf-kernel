/* Local WDM software devices. The PE driver and all callbacks run at CPL3
 * in the process that loaded the service. No hardware or kernel mappings. */
#define _NTOSKRNL_
#define _NTSYSTEM_
#include <ddk/wdm.h>

NTSTATUS SfCreateFile(PHANDLE,ACCESS_MASK,POBJECT_ATTRIBUTES,PIO_STATUS_BLOCK,PLARGE_INTEGER,
                      ULONG,ULONG,ULONG,ULONG,PVOID,ULONG);
NTSTATUS SfClose(HANDLE);
NTSTATUS SfDeviceIoControlFile(HANDLE,HANDLE,PIO_APC_ROUTINE,PVOID,PIO_STATUS_BLOCK,
                               ULONG,PVOID,ULONG,PVOID,ULONG);
NTSTATUS NtOpenKey(PHANDLE,ACCESS_MASK,POBJECT_ATTRIBUTES);
NTSTATUS NtQueryValueKey(HANDLE,PUNICODE_STRING,ULONG,PVOID,ULONG,PULONG);
NTSTATUS NtAllocateVirtualMemory(HANDLE,PVOID *,ULONG_PTR,PSIZE_T,ULONG,ULONG);
NTSTATUS NtFreeVirtualMemory(HANDLE,PVOID *,PSIZE_T,ULONG);
PVOID SfModule(ULONG_PTR,HANDLE,PUNICODE_STRING,PDRIVER_INITIALIZE *);
int SfAttachModules(void);

typedef struct {
    DRIVER_OBJECT driver;
    DEVICE_OBJECT device;
    WCHAR service[192],name[192],link[192];
    _Alignas(16) UCHAR extension[4096];
} Driver;
static Driver drivers[4];
static FILE_OBJECT opened[16];
static unsigned busy;
/* Calls from other threads can retry a busy device. Never hold a kernel
 * resource or spin while application code processes a request. */
static BOOLEAN enter(void) { return !__atomic_exchange_n(&busy,1,__ATOMIC_ACQUIRE); }
static NTSTATUS leave(NTSTATUS status) { __atomic_store_n(&busy,0,__ATOMIC_RELEASE); return status; }
static WCHAR lower(WCHAR c) { return c>='A' && c<='Z'?c+32:c; }
static BOOLEAN same(const WCHAR *s,const WCHAR *t) {
    while (*s && lower(*s)==lower(*t)) { ++s; ++t; }
    return lower(*s)==lower(*t);
}
static BOOLEAN copy_name(WCHAR *out,PCUNICODE_STRING str) {
    if (!str || !str->Buffer || !str->Length || str->Length%2 || str->Length>=384) return FALSE;
    unsigned n=str->Length/2;
    for (unsigned i=0;i<n;i++) out[i]=str->Buffer[i];
    out[n]=0; return TRUE;
}
static Driver *find_driver(const WCHAR *name) {
    for (unsigned i=0;i<4;i++) if (same(drivers[i].service,name)) return drivers+i;
    return NULL;
}
static void clear(void *p,SIZE_T size) { for (SIZE_T i=0;i<size;i++) ((UCHAR *)p)[i]=0; }
NTSTATUS NtLoadDriver(PUNICODE_STRING key) {
    WCHAR name[192];
    if (!copy_name(name,key)) return STATUS_INVALID_PARAMETER;
    if (!enter()) return STATUS_DEVICE_BUSY;
    if (find_driver(name)) return leave(STATUS_IMAGE_ALREADY_LOADED);
    Driver *d=find_driver(L"");
    if (!d) return leave(STATUS_INSUFFICIENT_RESOURCES);
    OBJECT_ATTRIBUTES attrs;
    InitializeObjectAttributes(&attrs,key,OBJ_CASE_INSENSITIVE,NULL,NULL);
    HANDLE h;
    NTSTATUS rc=NtOpenKey(&h,KEY_READ,&attrs);
    if (!NT_SUCCESS(rc)) return leave(rc);
    UNICODE_STRING path;
    RtlInitUnicodeString(&path,L"ImagePath");
    struct { ULONG title,type,bytes; WCHAR data[128]; } value;
    ULONG used;
    rc=NtQueryValueKey(h,&path,KeyValuePartialInformation,&value,sizeof(value),&used);
    SfClose(h);
    if (!NT_SUCCESS(rc)) return leave(rc);
    if ((value.type!=REG_SZ && value.type!=REG_EXPAND_SZ) || value.bytes<2 || value.bytes%2 ||
        value.bytes>sizeof(value.data)) return leave(STATUS_INVALID_PARAMETER);
    if (!value.data[value.bytes/2-1]) value.bytes-=2;
    path=(UNICODE_STRING){value.bytes,value.bytes,value.data};
    PDRIVER_INITIALIZE init;
    PVOID image=SfModule(4,NULL,&path,&init);
    if (!image || !SfAttachModules()) return leave(STATUS_INVALID_IMAGE_FORMAT);
    copy_name(d->service,key);
    d->driver.Type=IO_TYPE_DRIVER; d->driver.Size=sizeof(DRIVER_OBJECT);
    d->driver.DriverStart=image; d->driver.DriverInit=init;
    rc=init(&d->driver,key);
    if (!NT_SUCCESS(rc)) clear(d,sizeof(*d));
    else d->device.Flags&=~DO_DEVICE_INITIALIZING;
    return leave(rc);
}
NTSTATUS NtUnloadDriver(PUNICODE_STRING key) {
    WCHAR name[192];
    if (!copy_name(name,key)) return STATUS_INVALID_PARAMETER;
    if (!enter()) return STATUS_DEVICE_BUSY;
    Driver *d=find_driver(name);
    if (!d) return leave(STATUS_OBJECT_NAME_NOT_FOUND);
    if (d->device.ReferenceCount) return leave(STATUS_DEVICE_BUSY);
    if (!d->driver.DriverUnload) return leave(STATUS_NOT_SUPPORTED);
    d->driver.DriverUnload(&d->driver); clear(d,sizeof(*d)); return leave(STATUS_SUCCESS);
}
NTSTATUS IoCreateDevice(PDRIVER_OBJECT driver,ULONG size,PUNICODE_STRING name,DEVICE_TYPE type,
                        ULONG flags,BOOLEAN exclusive,PDEVICE_OBJECT *out) {
    Driver *d=(Driver *)driver;
    if (driver->DeviceObject || size>sizeof(d->extension)) return STATUS_INSUFFICIENT_RESOURCES;
    if (!copy_name(d->name,name)) return STATUS_INVALID_PARAMETER;
    PDEVICE_OBJECT dev=&d->device;
    dev->Type=IO_TYPE_DEVICE; dev->Size=sizeof(DEVICE_OBJECT)+size;
    dev->DriverObject=driver; dev->DeviceExtension=d->extension;
    dev->StackSize=1; dev->DeviceType=type; dev->Characteristics=flags;
    dev->Flags=DO_DEVICE_INITIALIZING|(exclusive?DO_EXCLUSIVE:0);
    *out=driver->DeviceObject=dev; return STATUS_SUCCESS;
}
void IoDeleteDevice(PDEVICE_OBJECT dev) {
    Driver *d=(Driver *)dev->DriverObject;
    d->driver.DeviceObject=NULL; d->name[0]=0;
}
static BOOLEAN link_name(WCHAR *out,PUNICODE_STRING link) {
    if (!copy_name(out,link)) return FALSE;
    const WCHAR *prefix=L"\\DosDevices\\";
    unsigned i=0;
    while (prefix[i] && lower(prefix[i])==lower(out[i])) ++i;
    if (!prefix[i]) {
        out[1]=out[2]='?'; out[3]='\\';
        for (unsigned j=4;(out[j]=out[i++]);j++) {}
    } else if (out[0]=='\\' && out[1]=='\\' && out[2]=='.' && out[3]=='\\') out[1]=out[2]='?';
    return TRUE;
}
NTSTATUS IoCreateSymbolicLink(PUNICODE_STRING link,PUNICODE_STRING target) {
    WCHAR name[192],alias[192];
    if (!copy_name(name,target) || !link_name(alias,link)) return STATUS_INVALID_PARAMETER;
    Driver *d=NULL;
    for (unsigned i=0;i<4;i++) {
        if (same(drivers[i].link,alias)) return STATUS_OBJECT_NAME_COLLISION;
        if (same(drivers[i].name,name)) d=drivers+i;
    }
    if (!d) return STATUS_OBJECT_NAME_NOT_FOUND;
    if (*d->link) return STATUS_NOT_SUPPORTED;
    link_name(d->link,link); return STATUS_SUCCESS;
}
NTSTATUS IoDeleteSymbolicLink(PUNICODE_STRING link) {
    WCHAR alias[192];
    if (!link_name(alias,link)) return STATUS_INVALID_PARAMETER;
    for (unsigned i=0;i<4;i++) if (same(drivers[i].link,alias)) {
        drivers[i].link[0]=0; return STATUS_SUCCESS;
    }
    return STATUS_OBJECT_NAME_NOT_FOUND;
}
void IofCompleteRequest(PIRP irp,CCHAR boost) {
    (void)boost;
    if (irp->UserIosb) *irp->UserIosb=irp->IoStatus;
}
static NTSTATUS request(PFILE_OBJECT file,UCHAR major,PIO_STATUS_BLOCK status,ULONG code,
                        PVOID buf,ULONG in,ULONG out) {
    PDEVICE_OBJECT dev=file->DeviceObject;
    PDRIVER_DISPATCH callback=dev->DriverObject->MajorFunction[major];
    if (!callback) return STATUS_INVALID_DEVICE_REQUEST;
    IO_STACK_LOCATION stack={.MajorFunction=major,.DeviceObject=dev,.FileObject=file};
    if (major==IRP_MJ_DEVICE_CONTROL) {
        stack.Parameters.DeviceIoControl.IoControlCode=code;
        stack.Parameters.DeviceIoControl.InputBufferLength=in;
        stack.Parameters.DeviceIoControl.OutputBufferLength=out;
    }
    IRP irp={.Type=IO_TYPE_IRP,.Size=sizeof(IRP),.StackCount=1,.CurrentLocation=1,
             .RequestorMode=UserMode,.UserIosb=status,.Flags=IRP_BUFFERED_IO};
    irp.Tail.Overlay.CurrentStackLocation=&stack;
    irp.Tail.Overlay.OriginalFileObject=file;
    irp.AssociatedIrp.SystemBuffer=buf;
    status->Status=STATUS_PENDING; status->Information=0;
    NTSTATUS rc=callback(dev,&irp);
    if (rc==STATUS_PENDING) return STATUS_NOT_SUPPORTED;
    if (status->Status==STATUS_PENDING) return NT_SUCCESS(rc)?STATUS_INVALID_DEVICE_REQUEST:rc;
    return status->Status;
}
static PFILE_OBJECT local(HANDLE h) {
    for (unsigned i=0;i<16;i++) if (h==opened+i) return opened+i;
    return NULL;
}
NTSTATUS NtCreateFile(PHANDLE h,ACCESS_MASK access,POBJECT_ATTRIBUTES attr,PIO_STATUS_BLOCK status,
                      PLARGE_INTEGER alloc,ULONG flags,ULONG share,ULONG disp,ULONG opts,PVOID ea,ULONG len) {
    WCHAR path[192];
    if (attr && !attr->RootDirectory && link_name(path,attr->ObjectName) && path[0]=='\\') {
        if (!enter()) return STATUS_DEVICE_BUSY;
        for (unsigned i=0;i<4;i++) {
            Driver *d=drivers+i;
            if (!d->driver.DeviceObject || (!same(path,d->link) && !same(path,d->name))) continue;
            if (disp!=FILE_OPEN || !h || !status) return leave(STATUS_INVALID_PARAMETER);
            if ((d->device.Flags&DO_EXCLUSIVE) && d->device.ReferenceCount) return leave(STATUS_SHARING_VIOLATION);
            for (unsigned j=0;j<16;j++) if (!opened[j].DeviceObject) {
                PFILE_OBJECT file=opened+j;
                file->Type=IO_TYPE_FILE; file->Size=sizeof(*file); file->DeviceObject=&d->device;
                file->ReadAccess=!!(access&GENERIC_READ); file->WriteAccess=!!(access&GENERIC_WRITE);
                NTSTATUS rc=request(file,IRP_MJ_CREATE,status,0,NULL,0,0);
                if (NT_SUCCESS(rc)) { d->device.ReferenceCount++; *h=file; }
                else clear(file,sizeof(*file));
                return leave(rc);
            }
            return leave(STATUS_INSUFFICIENT_RESOURCES);
        }
        leave(0);
    }
    return SfCreateFile(h,access,attr,status,alloc,flags,share,disp,opts,ea,len);
}
NTSTATUS NtClose(HANDLE h) {
    PFILE_OBJECT f=local(h);
    if (!f) return SfClose(h);
    if (!enter()) return STATUS_DEVICE_BUSY;
    if (!f->DeviceObject) return leave(STATUS_INVALID_HANDLE);
    IO_STATUS_BLOCK status;
    request(f,IRP_MJ_CLEANUP,&status,0,NULL,0,0);
    request(f,IRP_MJ_CLOSE,&status,0,NULL,0,0);
    f->DeviceObject->ReferenceCount--; clear(f,sizeof(*f)); return leave(STATUS_SUCCESS);
}
NTSTATUS NtDeviceIoControlFile(HANDLE h,HANDLE event,PIO_APC_ROUTINE apc,PVOID ctx,PIO_STATUS_BLOCK status,
                               ULONG code,PVOID input,ULONG in,PVOID output,ULONG out) {
    PFILE_OBJECT f=local(h);
    if (!f) return SfDeviceIoControlFile(h,event,apc,ctx,status,code,input,in,output,out);
    if (event || apc || (code&3)!=METHOD_BUFFERED) return STATUS_NOT_SUPPORTED;
    if (!status || (in && !input) || (out && !output)) return STATUS_INVALID_PARAMETER;
    if (!enter()) return STATUS_DEVICE_BUSY;
    if (!f->DeviceObject) return leave(STATUS_INVALID_HANDLE);
    if (((code&0x4000) && !f->ReadAccess) || ((code&0x8000) && !f->WriteAccess)) return leave(STATUS_ACCESS_DENIED);
    SIZE_T size=in>out?in:out;
    PVOID data=NULL;
    if (size && NtAllocateVirtualMemory((HANDLE)-1,&data,0,&size,0x3000,4)) return leave(STATUS_NO_MEMORY);
    for (ULONG i=0;i<in;i++) ((UCHAR *)data)[i]=((UCHAR *)input)[i];
    NTSTATUS rc=request(f,IRP_MJ_DEVICE_CONTROL,status,code,data,in,out);
    if (NT_SUCCESS(rc) && status->Information>out) rc=STATUS_BUFFER_TOO_SMALL;
    if (NT_SUCCESS(rc)) for (ULONG i=0;i<status->Information;i++) ((UCHAR *)output)[i]=((UCHAR *)data)[i];
    if (data) { size=0; NtFreeVirtualMemory((HANDLE)-1,&data,&size,0x8000); }
    return leave(rc);
}
