#pragma once
#include <stdint.h>

/* Console ioctls, valid on the controlling tty of the desktop owner. */
#define SF_DISPLAY_OPEN  0x53a0
#define SF_DISPLAY_FLIP  0x53a1
#define SF_DISPLAY_INPUT 0x53a2
#define SF_DISPLAY_LIST  0x53a3
#define SF_DISPLAY_SEND  0x53a4
#define SF_DISPLAY_CLOSE 0x53a5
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
