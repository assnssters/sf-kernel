#include <math.h>
#include <poll.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <xcb/xcb.h>
#include "draw.h"

enum { W=360,H=198 };
static uint32_t pixels[H][W];
static Canvas canvas={&pixels[0][0],W,H};
static void hand(double t,int from,int to,uint32_t color) {
    double x=sin(t*M_PI/30),y=-cos(t*M_PI/30);
    line(canvas,99+x*from,99+y*from,99+x*to,99+y*to,color);
}
static void paint(time_t now,bool ampm) {
    struct tm *tm=gmtime(&now);
    box(canvas,0,0,W,H,0xf9fbff);
    rounded(canvas,20,20,158,158,79,0x163858,256);
    for (int i=0;i<60;i++) hand(i,i%5?70:64,72,i%5?0x789cb1:0xffffff);
    hand(tm->tm_hour*5+tm->tm_min/12.,-4,39,0xffffff);
    hand(tm->tm_min,-4,57,0xffffff);
    hand(tm->tm_sec,-12,62,0x54e3ce);
    rounded(canvas,95,95,8,8,4,0x54e3ce,256);
    char buf[48];
    strftime(buf,sizeof(buf),"%A",tm);
    label(canvas,200,36,buf,1,0x17659e,W);
    strftime(buf,sizeof(buf),ampm?"%I:%M %p":"%H:%M:%S",tm);
    label(canvas,199,59,buf,3,0x143658,W);
    strftime(buf,sizeof(buf),"%d %b %Y",tm);
    label(canvas,200,96,buf,2,0x405673,W);
    rounded(canvas,199,130,136,30,6,0xe2effc,256);
    label(canvas,213,137,ampm?"UTC   /   12 hour":"UTC   /   24 hour",0,0x165c95,W);
}
static xcb_atom_t atom(xcb_connection_t *c,const char *name) {
    xcb_intern_atom_reply_t *r=xcb_intern_atom_reply(c,xcb_intern_atom(c,0,strlen(name),name),NULL);
    if (!r) return 0;
    xcb_atom_t a=r->atom; free(r); return a;
}
int main(void) {
    xcb_connection_t *c=xcb_connect(NULL,NULL);
    if (xcb_connection_has_error(c)) { fprintf(stderr,"clock: X11 connection failed\n"); return 1; }
    xcb_screen_t *s=xcb_setup_roots_iterator(xcb_get_setup(c)).data;
    xcb_window_t win=xcb_generate_id(c);
    uint32_t events=XCB_EVENT_MASK_EXPOSURE|XCB_EVENT_MASK_BUTTON_PRESS|XCB_EVENT_MASK_KEY_PRESS;
    xcb_create_window(c,24,win,s->root,0,0,W,H,0,XCB_WINDOW_CLASS_INPUT_OUTPUT,s->root_visual,XCB_CW_EVENT_MASK,&events);
    xcb_change_property(c,XCB_PROP_MODE_REPLACE,win,XCB_ATOM_WM_NAME,XCB_ATOM_STRING,8,5,"Clock");
    xcb_atom_t protocols=atom(c,"WM_PROTOCOLS"),close=atom(c,"WM_DELETE_WINDOW");
    xcb_change_property(c,XCB_PROP_MODE_REPLACE,win,protocols,XCB_ATOM_ATOM,32,1,&close);
    xcb_gcontext_t gc=xcb_generate_id(c);
    xcb_create_gc(c,gc,win,0,NULL); xcb_map_window(c,win); xcb_flush(c);
    bool ampm=false;
    time_t last=0;
    struct pollfd fd={.fd=xcb_get_file_descriptor(c),.events=POLLIN};
    while (!xcb_connection_has_error(c)) {
        xcb_generic_event_t *e;
        while ((e=xcb_poll_for_event(c))) {
            int type=e->response_type&127;
            if (type==XCB_CLIENT_MESSAGE && ((xcb_client_message_event_t *)e)->data.data32[0]==close) {
                free(e); xcb_disconnect(c); puts("[clock] WM_DELETE_WINDOW"); return 0;
            }
            if (type==XCB_BUTTON_PRESS || type==XCB_KEY_PRESS) { ampm=!ampm; last=0; }
            if (type==XCB_EXPOSE) last=0;
            if (!type) { fprintf(stderr,"clock: X11 error %d\n",((xcb_generic_error_t *)e)->error_code); return 1; }
            free(e);
        }
        time_t now=time(NULL);
        if (last!=now) {
            paint(now,ampm); last=now;
            for (int y=0;y<H;y+=32) {
                int n=min(H-y,32);
                xcb_put_image(c,XCB_IMAGE_FORMAT_Z_PIXMAP,win,gc,W,n,0,y,0,24,W*n*4,(uint8_t *)pixels[y]);
            }
            xcb_flush(c);
        }
        poll(&fd,1,150);
    }
    xcb_disconnect(c); return 1;
}
