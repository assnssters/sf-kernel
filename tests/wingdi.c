#include <windows.h>
#include <stdio.h>

#define CHECK(x) do { if (!(x)) { puts("FAIL win11 " #x); ExitProcess(1); } } while (0)

static BOOL CALLBACK monitor(HMONITOR handle,HDC dc,LPRECT rect,LPARAM param) {
    MONITORINFOEXW w={.cbSize=sizeof(w)};
    MONITORINFOEXA a={.cbSize=sizeof(a)};
    CHECK(GetMonitorInfoW(handle,(MONITORINFO *)&w) && GetMonitorInfoA(handle,(MONITORINFO *)&a));
    CHECK(w.dwFlags==MONITORINFOF_PRIMARY && !wcscmp(w.szDevice,L"\\\\.\\DISPLAY1"));
    CHECK(!strcmp(a.szDevice,"\\\\.\\DISPLAY1") && a.rcMonitor.right==640 && w.rcMonitor.bottom==480);
    CHECK(dc && rect->left==10 && rect->top==0 && rect->right==640 && rect->bottom==125);
    (*(int *)param)++;
    return TRUE;
}
static HBITMAP dib(HDC screen,int w,int h,DWORD **pixels) {
    BITMAPINFO info={.bmiHeader={.biSize=sizeof(BITMAPINFOHEADER),.biWidth=w,.biHeight=h,
                                 .biPlanes=1,.biBitCount=32,.biCompression=BI_RGB}};
    return CreateDIBSection(screen,&info,DIB_RGB_COLORS,(void **)pixels,NULL,0);
}
void display_operations(void) {
    HDC screen=GetDC(NULL),top=CreateCompatibleDC(screen),bottom=CreateCompatibleDC(NULL);
    CHECK(screen && top && bottom && GetSystemMetrics(SM_CMONITORS)==1);
    CHECK(GetSystemMetrics(SM_CXSCREEN)==640 && GetSystemMetrics(SM_CYVIRTUALSCREEN)==480);
    CHECK(GetDeviceCaps(screen,HORZRES)==640 && GetDeviceCaps(top,VERTRES)==480 && GetDeviceCaps(screen,BITSPIXEL)==32);
    int calls=0;
    RECT clip={10,-20,700,125},outside={640,0,900,400};
    CHECK(EnumDisplayMonitors(screen,&clip,monitor,(LPARAM)&calls) && calls==1);
    CHECK(EnumDisplayMonitors(screen,&outside,monitor,(LPARAM)&calls) && calls==1);
    DWORD *pixels,*flipped;
    HBITMAP first=dib(screen,640,-480,&pixels),second=dib(screen,8,8,&flipped);
    CHECK(first && second && pixels && flipped);
    HGDIOBJ old=GetCurrentObject(top,OBJ_BITMAP),other=SelectObject(bottom,second);
    CHECK(old && other && old!=HGDI_ERROR && SelectObject(top,first)==old);
    CHECK(!DeleteObject(first) && !SelectObject(bottom,first) && GetCurrentObject(bottom,OBJ_BITMAP)==second);
    /* SF's console message box has a solid green title bar above a white body. */
    CHECK(MessageBoxA(NULL,"GDI capture","SF",MB_OK)==IDOK);
    CHECK(BitBlt(top,0,0,640,480,screen,0,0,SRCCOPY|CAPTUREBLT) && GdiFlush());
    CHECK(pixels[170*640+120]==0x246452 && pixels[200*640+120]==0xf1f5f9);
    CHECK(SetStretchBltMode(bottom,COLORONCOLOR) && StretchBlt(bottom,1,2,4,4,screen,120,170,8,48,SRCCOPY|CAPTUREBLT));
    CHECK(flipped[5*8+1]==pixels[170*640+120] && flipped[2*8+4]==pixels[206*640+126] && !flipped[5*8]);
    CHECK(!BitBlt(bottom,0,0,2,1,screen,639,0,SRCCOPY) && GetLastError()==ERROR_INVALID_PARAMETER);
    CHECK(!BitBlt(bottom,0,0,1,1,screen,0,0,SRCINVERT) && GetLastError()==ERROR_NOT_SUPPORTED);
    for (DWORD i=0;i<8;i++) pixels[i]=i+10;
    CHECK(BitBlt(top,1,0,7,1,top,0,0,SRCCOPY));
    CHECK(StretchBlt(bottom,0,0,4,1,top,0,0,8,1,SRCCOPY));
    CHECK(flipped[56]==10 && flipped[57]==11 && flipped[58]==13 && flipped[59]==15);
    BITMAPINFO info={.bmiHeader={.biSize=sizeof(BITMAPINFOHEADER),.biWidth=640,.biHeight=-480,
                                 .biPlanes=1,.biBitCount=32,.biCompression=BI_RGB}};
    CHECK(!SetDIBitsToDevice(NULL,0,0,640,480,0,0,0,480,pixels,&info,DIB_RGB_COLORS) &&
          GetLastError()==ERROR_INVALID_HANDLE);
    CHECK(!SetDIBitsToDevice(screen,0,0,640,480,0,0,0,1,pixels,&info,DIB_RGB_COLORS) &&
          GetLastError()==ERROR_NOT_SUPPORTED);
    CHECK(SelectObject(top,old)==first && DeleteObject(first) && DeleteDC(top));
    CHECK(DeleteDC(bottom) && DeleteObject(second) && ReleaseDC(NULL,screen));
    puts("[pass] GDI screen capture, clipped monitor, top-down and bottom-up DIBs, scaling and overlap");
}
