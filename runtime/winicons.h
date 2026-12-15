#pragma once
#include "screen.h"

/* USER32 and COMCTL32 share the process heap. A list owns its icon copies. */
typedef struct { DWORD argb[SF_ICON_SIZE*SF_ICON_SIZE]; } IconPixels;
typedef struct { BOOL shared; IconPixels pixels; } Icon;
typedef struct { int count; IconPixels *image[SF_ROWS]; } ImageList;
