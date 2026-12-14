/* An AMD64 WDM software device, linked against the MinGW DDK import library. */
#include <ddk/wdm.h>

static UNICODE_STRING link;
static NTSTATUS dispatch(PDEVICE_OBJECT device,PIRP irp) {
    PIO_STACK_LOCATION io=IoGetCurrentIrpStackLocation(irp);
    NTSTATUS rc=STATUS_SUCCESS;
    irp->IoStatus.Information=0;
    if (io->MajorFunction==IRP_MJ_DEVICE_CONTROL) {
        const ULONG code=CTL_CODE(FILE_DEVICE_UNKNOWN,0x800,METHOD_BUFFERED,FILE_READ_ACCESS);
        if (io->Parameters.DeviceIoControl.IoControlCode!=code) rc=STATUS_INVALID_DEVICE_REQUEST;
        else if (io->Parameters.DeviceIoControl.InputBufferLength!=sizeof(ULONG) ||
                 io->Parameters.DeviceIoControl.OutputBufferLength<2*sizeof(ULONG)) rc=STATUS_BUFFER_TOO_SMALL;
        else {
            ULONG *words=irp->AssociatedIrp.SystemBuffer;
            USHORT cs;
            __asm__ volatile("mov %%cs,%0":"=r"(cs));
            words[0]+=++*(ULONG *)device->DeviceExtension;
            words[1]=cs&3;
            irp->IoStatus.Information=2*sizeof(ULONG);
        }
    }
    irp->IoStatus.Status=rc;
    IoCompleteRequest(irp,IO_NO_INCREMENT);
    return rc;
}
static void unload(PDRIVER_OBJECT driver) {
    IoDeleteSymbolicLink(&link);
    IoDeleteDevice(driver->DeviceObject);
}
NTSTATUS DriverEntry(PDRIVER_OBJECT driver,PUNICODE_STRING path) {
    (void)path;
    UNICODE_STRING name;
    RtlInitUnicodeString(&name,L"\\Device\\SfExample");
    RtlInitUnicodeString(&link,L"\\DosDevices\\SfExample");
    driver->DriverUnload=unload;
    driver->MajorFunction[IRP_MJ_CREATE]=dispatch;
    driver->MajorFunction[IRP_MJ_CLOSE]=dispatch;
    driver->MajorFunction[IRP_MJ_DEVICE_CONTROL]=dispatch;
    PDEVICE_OBJECT device;
    NTSTATUS rc=IoCreateDevice(driver,sizeof(ULONG),&name,FILE_DEVICE_UNKNOWN,0,FALSE,&device);
    if (!NT_SUCCESS(rc)) return rc;
    rc=IoCreateSymbolicLink(&link,&name);
    if (!NT_SUCCESS(rc)) IoDeleteDevice(device);
    return rc;
}
