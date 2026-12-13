#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include <wayland-server.h>
#include "desktop.h"
#include "xdg-server.h"

typedef struct wl_resource Resource;
typedef struct wl_client Client;
typedef struct Surface {
    Resource *surface,*xdg,*top,*pending;
    struct wl_listener buffer_destroy;
    struct wl_list callbacks;
    View *view;
    uint32_t serial;
    bool attached,configured;
} Surface;
static struct wl_display *display;
static struct wl_event_source *listener_source;
static int server;
static struct wl_list pointers,keyboards;
static Surface *hover,*keyboard;
static uint32_t now(void) {
    struct timespec ts; clock_gettime(CLOCK_MONOTONIC,&ts);
    return ts.tv_sec*1000+ts.tv_nsec/1000000;
}
static Resource *make(Client *c,const struct wl_interface *iface,int version,uint32_t id,
                      const void *impl,void *data,wl_resource_destroy_func_t destroy_cb) {
    Resource *r=wl_resource_create(c,iface,version,id);
    if (r) wl_resource_set_implementation(r,impl,data,destroy_cb);
    else wl_client_post_no_memory(c);
    return r;
}
static void release(Client *c,Resource *r) { wl_resource_destroy(r); }
static void unlink_resource(Resource *r) { wl_list_remove(wl_resource_get_link(r)); }
static bool belongs(Resource *r,Surface *s) { return s && wl_resource_get_client(r)==wl_resource_get_client(s->surface); }
static void enter(Surface *s,bool key,int x,int y) {
    Surface **old=key?&keyboard:&hover;
    if (*old==s) return;
    uint32_t seq=wl_display_next_serial(display);
    Resource *r;
    wl_resource_for_each(r,key?&keyboards:&pointers) {
        if (belongs(r,*old)) {
            if (key) wl_keyboard_send_leave(r,seq,(*old)->surface);
            else wl_pointer_send_leave(r,seq,(*old)->surface);
        }
        if (belongs(r,s)) {
            if (key) {
                struct wl_array keys={0}; wl_keyboard_send_enter(r,seq,s->surface,&keys);
            } else wl_pointer_send_enter(r,seq,s->surface,wl_fixed_from_int(x),wl_fixed_from_int(y));
        }
    }
    *old=s;
}
void wayland_focus(View *v) { enter(v && v->kind==WAYLAND?v->client:NULL,true,0,0); }
void wayland_leave(void) { enter(NULL,false,0,0); }
static void send_event(View *v,SfInput ev) {
    Surface *s=v->client;
    if (ev.type==CLOSE) { if (s->top) xdg_toplevel_send_close(s->top); return; }
    bool key=ev.type==SF_KEY;
    enter(s,key,ev.x,ev.y);
    Resource *r;
    wl_resource_for_each(r,key?&keyboards:&pointers) if (belongs(r,s)) {
        if (key) {
            wl_keyboard_send_modifiers(r,wl_display_next_serial(display),(ev.mods&1)|((ev.mods&6)<<1),0,0,0);
            wl_keyboard_send_key(r,wl_display_next_serial(display),now(),ev.code,ev.y);
        } else if (ev.type==BUTTON) wl_pointer_send_button(r,wl_display_next_serial(display),now(),272,ev.code);
        else wl_pointer_send_motion(r,now(),wl_fixed_from_int(ev.x),wl_fixed_from_int(ev.y));
    }
}
static void cursor(Client *c,Resource *r,uint32_t serial,Resource *surface,int32_t x,int32_t y) {}
static const struct wl_pointer_interface pointer_impl={.set_cursor=cursor,.release=release};
static const struct wl_keyboard_interface keyboard_impl={.release=release};
static void get_pointer(Client *c,Resource *r,uint32_t id) {
    Resource *p=make(c,&wl_pointer_interface,3,id,&pointer_impl,NULL,unlink_resource);
    if (p) wl_list_insert(&pointers,wl_resource_get_link(p));
}
static void get_keyboard(Client *c,Resource *r,uint32_t id) {
    Resource *k=make(c,&wl_keyboard_interface,3,id,&keyboard_impl,NULL,unlink_resource);
    if (!k) return;
    wl_list_insert(&keyboards,wl_resource_get_link(k));
    int fd=open("/.sfgui/keymap",O_RDONLY|O_CLOEXEC);
    struct stat st;
    if (fd<0 || fstat(fd,&st)<0) wl_client_post_implementation_error(c,"Cannot load keymap");
    else wl_keyboard_send_keymap(k,WL_KEYBOARD_KEYMAP_FORMAT_XKB_V1,fd,st.st_size);
    if (fd>=0) close(fd);
}
static void unsupported(Client *c,Resource *r,uint32_t id) { wl_client_post_implementation_error(c,"Unsupported role"); }
static const struct wl_seat_interface seat_impl={.get_pointer=get_pointer,.get_keyboard=get_keyboard,.get_touch=unsupported};
static void bind_seat(Client *c,void *data,uint32_t version,uint32_t id) {
    Resource *r=make(c,&wl_seat_interface,version,id,&seat_impl,NULL,NULL);
    if (!r) return;
    wl_seat_send_capabilities(r,WL_SEAT_CAPABILITY_KEYBOARD|WL_SEAT_CAPABILITY_POINTER);
    if (version>=2) wl_seat_send_name(r,"seat0");
}
static void bind_output(Client *c,void *data,uint32_t version,uint32_t id) {
    Resource *r=make(c,&wl_output_interface,version,id,NULL,NULL,NULL);
    if (!r) return;
    wl_output_send_geometry(r,0,0,271,203,WL_OUTPUT_SUBPIXEL_UNKNOWN,"SF","VBE",WL_OUTPUT_TRANSFORM_NORMAL);
    wl_output_send_mode(r,WL_OUTPUT_MODE_CURRENT|WL_OUTPUT_MODE_PREFERRED,SF_WIDTH,SF_HEIGHT,60000);
    if (version>=2) { wl_output_send_scale(r,1); wl_output_send_done(r); }
}

/* The resource may be destroyed before commit. Never retain a dangling
 * wl_buffer, or a client mapping after sending release. */
static void buffer_gone(struct wl_listener *l,void *data) {
    Surface *s=wl_container_of(l,s,buffer_destroy);
    s->pending=NULL;
}
static void attach(Client *c,Resource *r,Resource *buffer,int32_t x,int32_t y) {
    Surface *s=wl_resource_get_user_data(r);
    if (s->pending) wl_list_remove(&s->buffer_destroy.link);
    s->attached=true; s->pending=buffer;
    if (buffer) wl_resource_add_destroy_listener(buffer,&s->buffer_destroy);
}
static void frame(Client *c,Resource *r,uint32_t id) {
    Surface *s=wl_resource_get_user_data(r);
    Resource *cb=make(c,&wl_callback_interface,1,id,NULL,NULL,unlink_resource);
    if (cb) wl_list_insert(s->callbacks.prev,wl_resource_get_link(cb));
}
static void configure(Surface *s) {
    struct wl_array states={0};
    xdg_toplevel_send_configure(s->top,0,0,&states);
    s->serial=wl_display_next_serial(display);
    xdg_surface_send_configure(s->xdg,s->serial);
}
static void commit(Client *c,Resource *r) {
    Surface *s=wl_resource_get_user_data(r);
    View *v=s->view;
    if (s->top && !s->serial && s->xdg) configure(s);
    if (s->attached && !s->pending) { v->mapped=false; dirty=true; }
    if (s->pending) {
        struct wl_shm_buffer *b=wl_shm_buffer_get(s->pending);
        if (!b) { wl_client_post_implementation_error(c,"Expected wl_shm"); return; }
        int w=wl_shm_buffer_get_width(b),h=wl_shm_buffer_get_height(b),stride=wl_shm_buffer_get_stride(b);
        if (w<1 || h<1 || w>SF_WIDTH || h>SF_HEIGHT || stride<w*4 || wl_shm_buffer_get_format(b)>1) {
            wl_client_post_implementation_error(c,"Expected XRGB or ARGB up to 1024x768"); return;
        }
        if (s->top) {
            if (!s->configured) { wl_resource_post_error(s->xdg,XDG_SURFACE_ERROR_UNCONFIGURED_BUFFER,"Missing ack"); return; }
            void *pixels=realloc(v->pixels,w*h*4);
            if (!pixels) { wl_client_post_no_memory(c); return; }
            v->pixels=pixels; v->w=w; v->h=h;
            wl_shm_buffer_begin_access(b);
            uint8_t *src=wl_shm_buffer_get_data(b);
            for (int j=0;j<h;j++) memcpy(v->pixels+j*w,src+(size_t)j*stride,w*4);
            wl_shm_buffer_end_access(b);
            present(v);
        }
        wl_list_remove(&s->buffer_destroy.link);
        wl_buffer_send_release(s->pending); s->pending=NULL;
    }
    s->attached=false;
    Resource *cb,*next;
    wl_resource_for_each_safe(cb,next,&s->callbacks) {
        wl_callback_send_done(cb,now()); wl_resource_destroy(cb);
    }
}
static void region(Client *c,Resource *r,Resource *region) {}
static void rect(Client *c,Resource *r,int32_t x,int32_t y,int32_t w,int32_t h) {}
static const struct wl_region_interface region_impl={release,rect,rect};
static const struct wl_surface_interface surface_impl={.destroy=release,.attach=attach,.damage=rect,.frame=frame,
    .set_opaque_region=region,.set_input_region=region,.commit=commit};
static void surface_gone(Resource *r) {
    Surface *s=wl_resource_get_user_data(r);
    if (hover==s) hover=NULL;
    if (keyboard==s) keyboard=NULL;
    if (s->pending) wl_list_remove(&s->buffer_destroy.link);
    if (s->top) wl_resource_destroy(s->top);
    if (s->xdg) wl_resource_destroy(s->xdg);
    Resource *cb,*next;
    wl_resource_for_each_safe(cb,next,&s->callbacks) wl_resource_destroy(cb);
    destroy(s->view); free(s);
}
static void create_surface(Client *c,Resource *r,uint32_t id) {
    Surface *s=calloc(1,sizeof(*s));
    if (!s || !(s->view=create(WAYLAND,s,send_event))) { free(s); wl_client_post_no_memory(c); return; }
    wl_list_init(&s->callbacks); s->buffer_destroy.notify=buffer_gone;
    s->surface=make(c,&wl_surface_interface,1,id,&surface_impl,s,surface_gone);
    if (!s->surface) { destroy(s->view); free(s); }
}
static void create_region(Client *c,Resource *r,uint32_t id) { make(c,&wl_region_interface,1,id,&region_impl,NULL,NULL); }
static const struct wl_compositor_interface compositor_impl={create_surface,create_region};
static void bind_compositor(Client *c,void *data,uint32_t version,uint32_t id) {
    make(c,&wl_compositor_interface,version,id,&compositor_impl,NULL,NULL);
}
static void set_title(Client *c,Resource *r,const char *name) {
    Surface *s=wl_resource_get_user_data(r);
    snprintf(s->view->title,sizeof(s->view->title),"%s",name); dirty=true;
}
static void app_id(Client *c,Resource *r,const char *name) {}
static void size_hint(Client *c,Resource *r,int32_t w,int32_t h) {}
static void maximize(Client *c,Resource *r) {
    Surface *s=wl_resource_get_user_data(r); s->view->maximized=true; dirty=true;
}
static void restore(Client *c,Resource *r) {
    Surface *s=wl_resource_get_user_data(r); s->view->maximized=false; dirty=true;
}
static void minimize(Client *c,Resource *r) {
    Surface *s=wl_resource_get_user_data(r); s->view->hidden=true; dirty=true;
}
static void fullscreen(Client *c,Resource *r,Resource *output) { maximize(c,r); }
static void menu(Client *c,Resource *r,Resource *seat,uint32_t serial,int32_t x,int32_t y) {}
static void move(Client *c,Resource *r,Resource *seat,uint32_t serial) {}
static void resize(Client *c,Resource *r,Resource *seat,uint32_t serial,uint32_t edges) {}
static const struct xdg_toplevel_interface top_impl={.destroy=release,.set_parent=region,.set_title=set_title,
    .set_app_id=app_id,.show_window_menu=menu,.move=move,.resize=resize,.set_max_size=size_hint,.set_min_size=size_hint,
    .set_maximized=maximize,.unset_maximized=restore,.set_fullscreen=fullscreen,.unset_fullscreen=restore,.set_minimized=minimize};
static void role_gone(Resource *r) {
    Surface *s=wl_resource_get_user_data(r);
    if (r==s->top) s->top=NULL; else s->xdg=NULL;
    s->view->mapped=false; dirty=true;
}
static void toplevel(Client *c,Resource *r,uint32_t id) {
    Surface *s=wl_resource_get_user_data(r);
    if (s->top) { wl_resource_post_error(r,XDG_SURFACE_ERROR_ALREADY_CONSTRUCTED,"Role already set"); return; }
    s->top=make(c,&xdg_toplevel_interface,1,id,&top_impl,s,role_gone);
}
static void ack(Client *c,Resource *r,uint32_t serial) {
    Surface *s=wl_resource_get_user_data(r);
    if (serial && serial==s->serial) s->configured=true;
    else wl_resource_post_error(r,XDG_SURFACE_ERROR_INVALID_SERIAL,"Invalid configure");
}
static void popup(Client *c,Resource *r,uint32_t id,Resource *parent,Resource *positioner) { unsupported(c,r,id); }
static const struct xdg_surface_interface xdg_impl={.destroy=release,.get_toplevel=toplevel,.get_popup=popup,
    .set_window_geometry=rect,.ack_configure=ack};
static void xdg(Client *c,Resource *r,uint32_t id,Resource *surface) {
    Surface *s=wl_resource_get_user_data(surface);
    if (s->xdg) { wl_resource_post_error(r,XDG_WM_BASE_ERROR_ROLE,"Role already set"); return; }
    s->xdg=make(c,&xdg_surface_interface,1,id,&xdg_impl,s,role_gone);
}
static void pong(Client *c,Resource *r,uint32_t serial) {}
static const struct xdg_wm_base_interface shell_impl={release,unsupported,xdg,pong};
static void bind_shell(Client *c,void *data,uint32_t version,uint32_t id) {
    make(c,&xdg_wm_base_interface,version,id,&shell_impl,NULL,NULL);
}
static int accept_client(int fd,uint32_t mask,void *data) {
    int client=accept4(fd,NULL,NULL,SOCK_CLOEXEC|SOCK_NONBLOCK);
    if (client>=0 && !wl_client_create(display,client)) { perror("wl_client_create"); close(client); }
    return 0;
}
int wayland_start(void) {
    wl_list_init(&pointers); wl_list_init(&keyboards);
    display=wl_display_create();
    if (!display || wl_display_init_shm(display)<0 ||
        !wl_global_create(display,&wl_compositor_interface,1,NULL,bind_compositor) ||
        !wl_global_create(display,&xdg_wm_base_interface,1,NULL,bind_shell) ||
        !wl_global_create(display,&wl_output_interface,2,NULL,bind_output) ||
        !wl_global_create(display,&wl_seat_interface,3,NULL,bind_seat)) return -1;
    server=listener("/tmp/wayland-0"); if (server<0) return -1;
    listener_source=wl_event_loop_add_fd(wl_display_get_event_loop(display),server,WL_EVENT_READABLE,accept_client,NULL);
    return listener_source?0:-1;
}
int wayland_dispatch(void) {
    wl_display_flush_clients(display);
    int rc=wl_event_loop_dispatch(wl_display_get_event_loop(display),10);
    wl_display_flush_clients(display); return rc;
}
void wayland_stop(void) {
    wl_display_flush_clients(display);
    wl_event_source_remove(listener_source); close(server);
    wl_display_destroy_clients(display); wl_display_destroy(display);
}
