#pragma once
#include <stdint.h>

/* Console ioctls, valid on the controlling tty of the desktop owner. */
#define SF_DISPLAY_OPEN  0x53a0
#define SF_DISPLAY_FLIP  0x53a1
#define SF_DISPLAY_INPUT 0x53a2
#define SF_DISPLAY_LIST  0x53a3
#define SF_DISPLAY_SEND  0x53a4
#define SF_DISPLAY_CLOSE 0x53a5
/* Read-only queries on the caller's tty, shared with the NT display service.
 * Capture writes a packed, top-down XRGB8888 rectangle to user memory. */
#define SF_DISPLAY_INFO    0x53a6
#define SF_DISPLAY_CAPTURE 0x53a7
typedef struct { uint32_t width,height; } SfDisplayInfo;
typedef struct { uint32_t x,y,w,h; uint64_t pixels; } SfCapture;
/* A compositor fetches the latest client pixels by window serial. */
#define SF_DISPLAY_SURFACE 0x53a8
#define SF_DISPLAY_MODE    0x53a9 /* owner only, takes SfDisplayInfo */
#define SF_DISPLAY_WIDGETS 0x53aa /* advertise native controls */
#define SF_DISPLAY_CHILDREN 0x53ab /* fetch controls for one window */
#define SF_DISPLAY_NOTIFY 0x53ac /* commit a UI change and queue a notification */
#define SF_DISPLAY_ITEMS 0x53ad /* versioned view of a list or menu */
#define SF_CONTROL_COUNT 64
#define SF_CONTROL_TEXT 512
enum { SF_BUTTON=1, SF_EDIT, SF_STATIC, SF_DIALOG, SF_LISTVIEW, SF_STATUS, SF_MENU, SF_TAB, SF_FILE, SF_TRACKBAR };
enum { SF_CONTROL_GET, SF_CONTROL_SET, SF_CONTROL_REMOVE, SF_CONTROL_ITEMS };
#define SF_WM_LIST 0x7f10
#define SF_LIST_ACTIVATE 0x10000
#define SF_ROWS 64
#define SF_COLS 4
#define SF_ICON_SIZE 32
enum { SF_POPUP=1, SF_SEPARATOR=2, SF_CHECKED=4, SF_DISABLED=8, SF_ICON=16 };
/* No Windows handles, image pointers or LVITEM application data cross the ABI. */
typedef struct {
    uint32_t id,flags;
    uint16_t text[SF_COLS][128];
    uint32_t argb[SF_ICON_SIZE*SF_ICON_SIZE];
} SfRow;
typedef struct {
    uint32_t count,columns,widths[SF_COLS];
    uint16_t titles[SF_COLS][64];
    SfRow rows[SF_ROWS];
} SfItems;
typedef struct { uint32_t window,revision,token,reserved; uint64_t items; } SfItemRequest;
typedef struct {
    uint32_t token,kind,style,id,checked;
    int32_t x,y,w,h,minimum,maximum;
    uint16_t text[SF_CONTROL_TEXT];
} SfControl;
typedef struct { uint32_t window,revision; uint64_t controls; } SfChildren;
typedef struct { uint32_t window,revision; SfControl control; } SfNotification;
typedef struct { uint32_t id,revision,w,h; uint64_t pixels; } SfSurface;
#define SF_WIDTH 1024
#define SF_HEIGHT 768
#define SF_MAX_WIDTH 1920
#define SF_MAX_HEIGHT 1080
#define SF_TITLE_HEIGHT 36
#define SF_WIN_COUNT 16
enum { SF_KEY=1, SF_MOUSE, SF_REPAINT, SF_WINDOWS };
typedef struct { int type,code,x,y,mods; } SfInput;
typedef struct {
    uint32_t id,x,y,w,h,revision,controls,owner;
    char title[96],text[256];
} SfWindow;
typedef struct { uint32_t id,msg,key,param; } SfMessage;
