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
#define SF_WIDTH 1024
#define SF_HEIGHT 768
#define SF_WIN_COUNT 16
enum { SF_KEY=1, SF_MOUSE, SF_REPAINT, SF_WINDOWS };
typedef struct { int type,code,x,y,mods; } SfInput;
typedef struct {
    uint32_t id,x,y,w,h;
    char title[96],text[256];
} SfWindow;
typedef struct { uint32_t id,msg,key,param; } SfMessage;
