#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "screen.h"

#define BAR 36
#define TOP 44
#define BOTTOM (SF_HEIGHT-68)
#define COUNT(a) (sizeof(a)/sizeof((a)[0]))
enum Backend { X11, WAYLAND, WIN32 };
typedef struct View {
    enum Backend kind;
    uint32_t id;
    int x,y,w,h;
    char title[96],text[256];
    uint32_t *pixels;
    bool mapped,hidden,maximized;
    void *client;
    void (*send)(struct View *,SfInput);
} View;
enum { CLOSE=10, BUTTON, MOTION };
extern bool dirty;
View *create(enum Backend,void *,void (*)(View *,SfInput));
void destroy(View *);
void present(View *);
int listener(const char *);
int x11_start(void);
void x11_dispatch(void);
int wayland_start(void);
int wayland_dispatch(void);
void wayland_stop(void);
void wayland_focus(View *);
void wayland_leave(void);
