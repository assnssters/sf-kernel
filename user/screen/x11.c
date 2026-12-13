#define _GNU_SOURCE
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>
#include <xcb/xcb.h>
#include "desktop.h"

/* Little-endian core X11 on the local display. One TrueColor toplevel per
 * connection. Parse complete requests independently of stream boundaries. */
enum { ROOT=1, VISUAL=2, CMAP=3, PROTOCOLS=69, DELETE_WINDOW, NET_NAME, UTF8, MAX_REQUEST=65532 };
typedef struct {
    int fd;
    bool setup,failed;
    uint16_t seq;
    unsigned used,mask,gc,fg,bg;
    View *view;
    uint8_t data[MAX_REQUEST] __attribute__((aligned(4)));
} Client;
static int server;
static Client *clients[6];
static void emit(Client *c,const void *data,size_t n) {
    if (send(c->fd,data,n,MSG_NOSIGNAL)!=(ssize_t)n) c->failed=true;
}
static unsigned pad(unsigned n) { return (n+3)&~3u; }
static void setup(Client *c,unsigned slot) {
    struct {
        xcb_setup_t header;
        char vendor[8];
        xcb_format_t format;
        xcb_screen_t screen;
        xcb_depth_t depth;
        xcb_visualtype_t visual;
    } out={
        .header={.status=1,.protocol_major_version=11,.length=(sizeof(out)-8)/4,
            .release_number=1,.resource_id_base=(slot+1)<<20,.resource_id_mask=0xfffff,
            .vendor_len=8,.maximum_request_length=MAX_REQUEST/4,.roots_len=1,.pixmap_formats_len=1,
            .bitmap_format_scanline_unit=32,.bitmap_format_scanline_pad=32,.min_keycode=8,.max_keycode=255},
        .vendor={'s','f','s','c','r','e','e','n'},.format={.depth=24,.bits_per_pixel=32,.scanline_pad=32},
        .screen={.root=ROOT,.default_colormap=CMAP,.white_pixel=0xffffff,
            .width_in_pixels=SF_WIDTH,.height_in_pixels=SF_HEIGHT,.width_in_millimeters=271,
            .height_in_millimeters=203,.min_installed_maps=1,.max_installed_maps=1,
            .root_visual=VISUAL,.root_depth=24,.allowed_depths_len=1},
        .depth={.depth=24,.visuals_len=1},
        .visual={.visual_id=VISUAL,._class=XCB_VISUAL_CLASS_TRUE_COLOR,.bits_per_rgb_value=8,
            .colormap_entries=256,.red_mask=0xff0000,.green_mask=0xff00,.blue_mask=0xff}
    };
    emit(c,&out,sizeof(out)); c->setup=true;
}
static void error(Client *c,int code,unsigned id) {
    xcb_generic_error_t event={.error_code=code,.sequence=c->seq,.resource_id=id,.major_code=c->data[0]};
    emit(c,&event,32);
}
static void send_event(View *v,SfInput ev) {
    Client *c=v->client;
    if (ev.type==CLOSE) {
        xcb_client_message_event_t close={.response_type=XCB_CLIENT_MESSAGE,.format=32,.sequence=c->seq,
            .window=v->id,.type=PROTOCOLS,.data.data32={DELETE_WINDOW}};
        emit(c,&close,32); return;
    }
    bool key=ev.type==SF_KEY;
    int type=key?(ev.y?XCB_KEY_PRESS:XCB_KEY_RELEASE):ev.type==MOTION?XCB_MOTION_NOTIFY:
             ev.code?XCB_BUTTON_PRESS:XCB_BUTTON_RELEASE;
    if (!(c->mask&(1u<<(type==XCB_MOTION_NOTIFY?6:type-2)))) return;
    struct timespec ts; clock_gettime(CLOCK_MONOTONIC,&ts);
    xcb_key_press_event_t event={.response_type=type,.detail=key?ev.code+8:ev.type==BUTTON,
        .sequence=c->seq,.event=v->id,.root=ROOT,.same_screen=1,.time=ts.tv_sec*1000+ts.tv_nsec/1000000,
        .state=(ev.mods&1)|((ev.mods&6)<<1),.event_x=key?0:ev.x,.event_y=key?0:ev.y,
        .root_x=v->x+(key?0:ev.x),.root_y=v->y+BAR+(key?0:ev.y)};
    emit(c,&event,32);
}
static void expose(Client *c) {
    View *v=c->view;
    if (c->mask&XCB_EVENT_MASK_EXPOSURE) {
        xcb_expose_event_t ev={.response_type=XCB_EXPOSE,.sequence=c->seq,.window=v->id,.width=v->w,.height=v->h};
        emit(c,&ev,32);
    }
}
static void draw(View *v,int x,int y,int w,int h,const uint32_t *data,uint32_t color) {
    for (int j=0;j<h && y+j<v->h;j++) {
        if (y+j<0) continue;
        for (int i=0;i<w && x+i<v->w;i++) if (x+i>=0)
            v->pixels[(y+j)*v->w+x+i]=data?data[j*w+i]:color;
    }
    dirty|=v->mapped;
}
static unsigned atom(const uint8_t *name,unsigned n) {
    static const char *const names[]={"WM_PROTOCOLS","WM_DELETE_WINDOW","_NET_WM_NAME","UTF8_STRING"};
    for (unsigned i=0;i<COUNT(names);i++) if (strlen(names[i])==n && !memcmp(name,names[i],n)) return PROTOCOLS+i;
    return 0;
}
static uint32_t value(uint32_t *p,unsigned mask,unsigned bit,uint32_t fallback) {
    return mask&bit?p[__builtin_popcount(mask&(bit-1))]:fallback;
}
static void request(Client *c,unsigned size) {
    uint8_t *p=c->data;
    uint32_t *words=(void *)p;
    unsigned id=size>=8?words[1]:0;
    View *v=c->view;
    bool own=v && v->id==id;
    c->seq++;
    union {
        uint32_t words[12];
        xcb_get_geometry_reply_t geometry;
        xcb_get_window_attributes_reply_t attr;
        xcb_translate_coordinates_reply_t coords;
        xcb_query_tree_reply_t tree;
        xcb_get_property_reply_t prop;
        xcb_query_pointer_reply_t pointer;
    } reply={.words={1u|((unsigned)c->seq<<16)}};
#define REQUIRE(condition) do { if (!(condition)) return error(c,XCB_LENGTH,id); } while (0)
    switch (p[0]) {
    case XCB_CREATE_WINDOW: {
        xcb_create_window_request_t *r=(void *)p;
        REQUIRE(size>=sizeof(*r) && size==sizeof(*r)+4*__builtin_popcount(r->value_mask));
        if (v || !id || id==ROOT || r->parent!=ROOT || !r->width || !r->height ||
            r->width>SF_WIDTH || r->height>SF_HEIGHT) return error(c,XCB_MATCH,id);
        v=create(X11,c,send_event);
        if (!v) return error(c,XCB_ALLOC,id);
        v->id=id; v->w=r->width; v->h=r->height;
        if (r->x || r->y) { v->x=r->x; v->y=r->y; }
        v->pixels=malloc(4*v->w*v->h);
        if (!v->pixels) { destroy(v); return error(c,XCB_ALLOC,id); }
        c->view=v;
        c->bg=value(words+8,r->value_mask,XCB_CW_BACK_PIXEL,0xffffff);
        c->mask=value(words+8,r->value_mask,XCB_CW_EVENT_MASK,0);
        draw(v,0,0,v->w,v->h,NULL,c->bg); return;
    }
    case XCB_CHANGE_WINDOW_ATTRIBUTES:
        REQUIRE(size>=12 && size==12u+4*__builtin_popcount(words[2]));
        if (!own) return error(c,XCB_WINDOW,id);
        c->mask=value(words+3,words[2],XCB_CW_EVENT_MASK,c->mask);
        c->bg=value(words+3,words[2],XCB_CW_BACK_PIXEL,c->bg); return;
    case XCB_DESTROY_WINDOW:
        if (!own) return error(c,XCB_WINDOW,id);
        destroy(v); c->view=NULL; return;
    case XCB_UNMAP_WINDOW:
        if (!own) return error(c,XCB_WINDOW,id);
        v->mapped=false; dirty=true; return;
    case XCB_MAP_WINDOW:
        if (!own) return error(c,XCB_WINDOW,id);
        present(v);
        if (c->mask&XCB_EVENT_MASK_STRUCTURE_NOTIFY) {
            xcb_map_notify_event_t ev={.response_type=XCB_MAP_NOTIFY,.sequence=c->seq,.event=id,.window=id};
            emit(c,&ev,32);
        }
        expose(c); return;
    case XCB_INTERN_ATOM: {
        xcb_intern_atom_request_t *r=(void *)p;
        REQUIRE(size>=8 && 8+pad(r->name_len)==size);
        reply.words[2]=atom(p+8,r->name_len);
        if (!reply.words[2] && !r->only_if_exists) return error(c,XCB_NAME,0);
        break;
    }
    case XCB_CHANGE_PROPERTY: {
        xcb_change_property_request_t *r=(void *)p;
        REQUIRE(size>=sizeof(*r));
        if (!own) return error(c,XCB_WINDOW,id);
        if (r->property==XCB_ATOM_WM_NAME || r->property==NET_NAME) {
            REQUIRE(r->format==8 && r->data_len<=size-sizeof(*r));
            size_t n=r->data_len<sizeof(v->title)?r->data_len:sizeof(v->title)-1;
            memcpy(v->title,r+1,n); v->title[n]=0; dirty=true;
        }
        return;
    }
    case XCB_CREATE_GC: case XCB_CHANGE_GC: {
        unsigned i=p[0]==XCB_CREATE_GC?3:2;
        REQUIRE(size>=4*(i+1) && size==4*(i+1+__builtin_popcount(words[i])));
        c->gc=id; c->fg=value(words+i+1,words[i],XCB_GC_FOREGROUND,c->fg); return;
    }
    case XCB_FREE_GC: c->gc=0; return;
    case XCB_CLEAR_AREA: {
        xcb_clear_area_request_t *r=(void *)p; REQUIRE(size==sizeof(*r));
        if (!own) return error(c,XCB_WINDOW,id);
        draw(v,r->x,r->y,r->width?r->width:v->w,r->height?r->height:v->h,NULL,c->bg);
        if (r->exposures) expose(c);
        return;
    }
    case XCB_POLY_FILL_RECTANGLE:
        REQUIRE(size>=12 && !((size-12)%8));
        if (!own) return error(c,XCB_DRAWABLE,id);
        for (unsigned i=12;i<size;i+=8) {
            xcb_rectangle_t *r=(void *)(p+i);
            draw(v,r->x,r->y,r->width,r->height,NULL,c->fg);
        }
        return;
    case XCB_PUT_IMAGE: {
        xcb_put_image_request_t *r=(void *)p;
        REQUIRE(size>=sizeof(*r) && (uint64_t)r->width*r->height*4==size-sizeof(*r));
        if (!own || r->depth!=24 || r->format!=XCB_IMAGE_FORMAT_Z_PIXMAP) return error(c,XCB_MATCH,id);
        draw(v,r->dst_x,r->dst_y,r->width,r->height,(void *)(r+1),0); return;
    }
    case XCB_GET_GEOMETRY: case XCB_GET_WINDOW_ATTRIBUTES: case XCB_QUERY_TREE:
        if (!own && id!=ROOT) return error(c,XCB_WINDOW,id);
        if (p[0]==XCB_GET_GEOMETRY) {
            reply.geometry.depth=24; reply.geometry.root=ROOT;
            reply.geometry.width=own?v->w:SF_WIDTH; reply.geometry.height=own?v->h:SF_HEIGHT;
            if (own) { reply.geometry.x=v->x; reply.geometry.y=v->y+BAR; }
        } else if (p[0]==XCB_QUERY_TREE) {
            reply.tree.root=ROOT; reply.tree.parent=own?ROOT:0;
        } else {
            reply.attr.length=3; reply.attr.visual=VISUAL; reply.attr._class=XCB_WINDOW_CLASS_INPUT_OUTPUT;
            reply.attr.colormap=CMAP; reply.attr.map_is_installed=1;
            reply.attr.map_state=own && !v->mapped?XCB_MAP_STATE_UNMAPPED:XCB_MAP_STATE_VIEWABLE;
            reply.attr.all_event_masks=reply.attr.your_event_mask=own?c->mask:0;
            emit(c,&reply,sizeof(reply.attr)); return;
        }
        break;
    case XCB_TRANSLATE_COORDINATES: {
        xcb_translate_coordinates_request_t *r=(void *)p; REQUIRE(size==sizeof(*r));
        reply.coords.same_screen=1; reply.coords.dst_x=r->src_x+(own?v->x:0);
        reply.coords.dst_y=r->src_y+(own?v->y+BAR:0); break;
    }
    case XCB_GET_INPUT_FOCUS: reply.words[2]=v?v->id:ROOT; break;
    case XCB_QUERY_POINTER: reply.pointer.same_screen=1; reply.pointer.root=ROOT; break;
    case XCB_GET_PROPERTY: case XCB_QUERY_EXTENSION: case XCB_LIST_EXTENSIONS: break;
    case XCB_NO_OPERATION: return;
    default: return error(c,XCB_REQUEST,id);
    }
    emit(c,&reply,32);
}
int x11_start(void) {
    server=listener("/tmp/.X11-unix/X0"); return server<0?-1:0;
}
void x11_dispatch(void) {
    for (unsigned i=0;i<COUNT(clients);i++) {
        Client *c=clients[i];
        if (!c) {
            int fd=accept4(server,NULL,NULL,SOCK_NONBLOCK|SOCK_CLOEXEC);
            if (fd<0) continue;
            c=calloc(1,sizeof(*c)); if (!c) { close(fd); continue; }
            clients[i]=c; c->fd=fd;
        }
        for (int step=0;step<64 && !c->failed;step++) {
            unsigned need;
            if (!c->setup) {
                xcb_setup_request_t *r=(void *)c->data;
                need=sizeof(*r);
                if (c->used>=need) {
                    if (r->byte_order!='l' || r->protocol_major_version!=11) { c->failed=true; break; }
                    need+=pad(r->authorization_protocol_name_len)+pad(r->authorization_protocol_data_len);
                }
            } else need=c->used>=4?4u*((uint16_t *)c->data)[1]:4;
            if (!need || need>sizeof(c->data)) { c->failed=true; break; }
            if (c->used<need) {
                ssize_t n=recv(c->fd,c->data+c->used,sizeof(c->data)-c->used,0);
                if (n<0 && (errno==EAGAIN || errno==EINTR)) break;
                if (n<=0) { c->failed=true; break; }
                c->used+=n; continue;
            }
            if (c->setup) request(c,need); else setup(c,i);
            c->used-=need; memmove(c->data,c->data+need,c->used);
        }
        if (c->failed) {
            if (c->view) destroy(c->view);
            close(c->fd); free(c); clients[i]=NULL;
        }
    }
}
