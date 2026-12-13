#include <windows.h>

static char note[240]="Type a note here.\n\n";
static LRESULT CALLBACK proc(HWND h,UINT msg,WPARAM key,LPARAM arg) {
    if (msg==WM_PAINT) {
        PAINTSTRUCT paint;
        HDC dc=BeginPaint(h,&paint);
        DrawTextA(dc,note,-1,&paint.rcPaint,DT_LEFT|DT_WORDBREAK);
        EndPaint(h,&paint); return 0;
    }
    if (msg==WM_CHAR || (msg==WM_KEYDOWN && (key==VK_BACK || key==VK_RETURN))) {
        int n=lstrlenA(note);
        if (key==VK_BACK && n) note[n-1]=0;
        else if (n<239 && (key==VK_RETURN || (key>=32 && key<127))) note[n]=key==VK_RETURN?'\n':(char)key;
        InvalidateRect(h,NULL,TRUE); return 0;
    }
    if (msg==WM_DESTROY) { PostQuitMessage(0); return 0; }
    return DefWindowProcA(h,msg,key,arg);
}
void start(void) {
    WNDCLASSA cls={.lpfnWndProc=proc,.lpszClassName="SFNotes"};
    if (!RegisterClassA(&cls)) ExitProcess(1);
    HWND h=CreateWindowA("SFNotes","Notes",WS_OVERLAPPEDWINDOW,CW_USEDEFAULT,CW_USEDEFAULT,350,182,NULL,NULL,NULL,NULL);
    if (!h) ExitProcess(2);
    ShowWindow(h,SW_SHOW); UpdateWindow(h);
    MSG msg;
    while (GetMessageA(&msg,NULL,0,0)>0) { TranslateMessage(&msg); DispatchMessageA(&msg); }
    const char done[]="[notes] WM_QUIT\n";
    DWORD n; WriteFile(GetStdHandle(STD_OUTPUT_HANDLE),done,sizeof(done)-1,&n,NULL);
    ExitProcess(0);
}
