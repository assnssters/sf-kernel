#pragma once
#include "screen.h"

HWND create_control(HWND,UINT_PTR,const char *,const void *,BOOL,DWORD,int,int,int,int);
BOOL is_control(HWND);
BOOL is_page(HWND);
HWND create_page(HWND,DLGPROC);
void destroy_page(HWND);
BOOL show_page(HWND,BOOL);
BOOL move_page(HWND,int,int);
HWND page_window(HWND);
LRESULT page_message(HWND,UINT,WPARAM,LPARAM);
LONG_PTR page_long(HWND,int,LONG_PTR,BOOL);
BOOL destroy_control(HWND);
void forget_controls(HWND);
HWND control_handle(HWND,uint32_t);
LRESULT control_message(HWND,UINT,WPARAM,LPARAM,BOOL);
BOOL show_control(HWND,BOOL);
BOOL get_control(HWND,SfControl *);
BOOL set_control(HWND,SfControl *);
BOOL set_items(HWND,SfControl *,const SfItems *);
LRESULT list_message(HWND,SfControl *,UINT,WPARAM,LPARAM);
void list_event(HWND,UINT);
void free_list(uint32_t);
void free_menu(HWND);
__declspec(dllimport) int SfWindowControl(HWND,int,SfControl *,const void *);
