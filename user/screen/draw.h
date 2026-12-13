#pragma once
#include <stdint.h>
#include <string.h>
#include "glyphs.h"

typedef struct { uint32_t *px; int w,h; } Canvas;
static inline int min(int a,int b) { return a<b?a:b; }
static inline int max(int a,int b) { return a>b?a:b; }
static inline int clamp(int x,int a,int b) { return min(max(x,a),b); }
static inline uint32_t mix(uint32_t fg,uint32_t bg,unsigned alpha) {
    unsigned inv=256-alpha;
    uint32_t rb=(fg&0xff00ff)*alpha+(bg&0xff00ff)*inv;
    uint32_t g=(fg&0xff00)*alpha+(bg&0xff00)*inv;
    return ((rb>>8)&0xff00ff)|((g>>8)&0xff00);
}
static inline void dot(Canvas c,int x,int y,uint32_t color) {
    if ((unsigned)x<(unsigned)c.w && (unsigned)y<(unsigned)c.h) c.px[y*c.w+x]=color;
}
static inline void box(Canvas c,int x,int y,int w,int h,uint32_t color) {
    for (int j=max(0,y);j<min(y+h,c.h);j++)
        for (int i=max(x,0);i<min(x+w,c.w);i++) c.px[j*c.w+i]=color;
}
static inline void rounded(Canvas c,int x,int y,int w,int h,int radius,uint32_t color,int alpha) {
    for (int j=max(y,0);j<min(y+h,c.h);j++) {
        int dy=max(0,max(y+radius-j-1,j-y-h+radius)),dx=radius;
        while (dx*dx+dy*dy>radius*radius) dx--;
        int margin=radius-dx;
        for (int i=max(0,x+margin);i<min(c.w,x+w-margin);i++) {
            uint32_t *p=c.px+j*c.w+i;
            *p=alpha==256?color:mix(color,*p,alpha);
        }
    }
}
static inline void line(Canvas c,int x,int y,int x1,int y1,uint32_t color) {
    int n=max(max(x1-x,x-x1),max(y-y1,y1-y))+1;
    for (int i=0;i<=n;i++) dot(c,x+(x1-x)*i/n,y+(y1-y)*i/n,color);
}
static inline int label(Canvas c,int x,int y,const char *s,int font,uint32_t color,int limit) {
    for (;*s;s++) {
        unsigned k=(unsigned char)*s;
        if (k>=128 && k<192) continue;
        if (k<32 || k>126) k='?';
        const struct Glyph *g=&glyphs[font][k-32];
        if (x+g->advance>limit) break;
        for (int j=0;j<g->height;j++) for (int i=0;i<g->width;i++) {
            int a=mask[g->start+j*g->width+i],u=x+i,v=y+j+g->top;
            if (a && u>=0 && u<c.w && v>=0 && v<c.h) {
                uint32_t *p=c.px+v*c.w+u;
                *p=mix(color,*p,a+1);
            }
        }
        x+=g->advance;
    }
    return x;
}
