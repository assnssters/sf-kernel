#pragma once
#include "screen.h"

HWND create_control(HWND,UINT_PTR,const char *,const void *,BOOL,DWORD,int,int,int,int);
BOOL is_control(HWND);
BOOL destroy_control(HWND);
void forget_controls(HWND);
HWND control_handle(HWND,uint32_t);
LRESULT control_message(HWND,UINT,WPARAM,LPARAM,BOOL);
BOOL show_control(HWND,BOOL);
__declspec(dllimport) int SfWindowControl(HWND,int,SfControl *,HWND);
