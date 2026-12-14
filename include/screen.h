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
    uint32_t id,x,y,w,h,revision;
    char title[96],text[256];
} SfWindow;
typedef struct { uint32_t id,msg,key,param; } SfMessage;
