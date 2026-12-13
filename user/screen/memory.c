#define _GNU_SOURCE
#include <poll.h>
#include <stdbool.h>
#include <stdio.h>
#include <sys/mman.h>
#include <unistd.h>
#include <wayland-client.h>
#include "draw.h"
#include "xdg-client.h"

enum { W=406,H=184 };
static struct wl_compositor *compositor;
static struct wl_shm *shm;
static struct xdg_wm_base *shell;
static struct wl_surface *surface;
static struct wl_buffer *buffer;
static bool configured,busy,closed;
static Canvas canvas={NULL,W,H};
static void global(void *data,struct wl_registry *registry,uint32_t id,const char *name,uint32_t version) {
    if (!strcmp(name,"wl_compositor")) compositor=wl_registry_bind(registry,id,&wl_compositor_interface,1);
    if (!strcmp(name,"wl_shm")) shm=wl_registry_bind(registry,id,&wl_shm_interface,1);
    if (!strcmp(name,"xdg_wm_base")) shell=wl_registry_bind(registry,id,&xdg_wm_base_interface,1);
}
static void removed(void *data,struct wl_registry *r,uint32_t id) {}
static void ping(void *data,struct xdg_wm_base *s,uint32_t serial) { xdg_wm_base_pong(s,serial); }
static void ack(void *data,struct xdg_surface *s,uint32_t seq) { xdg_surface_ack_configure(s,seq); configured=true; }
static void size(void *data,struct xdg_toplevel *t,int w,int h,struct wl_array *states) {}
static void quit(void *data,struct xdg_toplevel *t) { closed=true; }
static void release(void *data,struct wl_buffer *b) { busy=false; }
static const struct wl_registry_listener registry_events={global,removed};
static const struct xdg_wm_base_listener shell_events={ping};
static const struct xdg_surface_listener surface_events={ack};
static const struct xdg_toplevel_listener top_events={.configure=size,.close=quit};
static const struct wl_buffer_listener buffer_events={release};
static bool paint(void) {
    int total,available;
    FILE *file=fopen("/proc/meminfo","r");
    if (!file) return false;
    int n=fscanf(file,"MemTotal: %d kB MemFree: %d kB",&total,&available);
    fclose(file);
    if (n!=2 || total<=0 || available<0 || available>total) return false;
    int used=total-available;
    char text[64];
    box(canvas,0,0,W,H,0xf8fcfb);
    label(canvas,24,20,"Physical memory",1,0x315963,W);
    snprintf(text,sizeof(text),"%.1f MiB",used/1024.);
    label(canvas,23,46,text,3,0x123648,W);
    snprintf(text,sizeof(text),"%d%% used",used*100/total);
    label(canvas,293,53,text,2,0x00776f,W);
    rounded(canvas,24,93,358,14,7,0xd9e9e7,256);
    rounded(canvas,24,93,max(14,358*used/total),14,7,0x008579,256);
    snprintf(text,sizeof(text),"%.1f MiB free",available/1024.);
    label(canvas,24,129,text,2,0x315963,W);
    snprintf(text,sizeof(text),"%.1f MiB total",total/1024.);
    label(canvas,259,129,text,2,0x315963,W);
    wl_surface_attach(surface,buffer,0,0); wl_surface_damage(surface,0,0,W,H);
    wl_surface_commit(surface); busy=true; return true;
}
int main(void) {
    struct wl_display *d=wl_display_connect(NULL);
    if (!d) { perror("wl_display_connect"); return 1; }
    struct wl_registry *registry=wl_display_get_registry(d);
    wl_registry_add_listener(registry,&registry_events,NULL);
    if (wl_display_roundtrip(d)<0 || !compositor || !shm || !shell) { perror("Wayland registry"); return 1; }
    xdg_wm_base_add_listener(shell,&shell_events,NULL);
    surface=wl_compositor_create_surface(compositor);
    struct xdg_surface *xdg=xdg_wm_base_get_xdg_surface(shell,surface);
    xdg_surface_add_listener(xdg,&surface_events,NULL);
    struct xdg_toplevel *top=xdg_surface_get_toplevel(xdg);
    xdg_toplevel_add_listener(top,&top_events,NULL); xdg_toplevel_set_title(top,"Memory");
    wl_surface_commit(surface);
    int fd=memfd_create("memory",MFD_CLOEXEC);
    if (fd<0 || ftruncate(fd,W*H*4)) { perror("memfd"); return 1; }
    canvas.px=mmap(NULL,W*H*4,PROT_READ|PROT_WRITE,MAP_SHARED,fd,0);
    if (canvas.px==MAP_FAILED) { perror("mmap"); return 1; }
    struct wl_shm_pool *pool=wl_shm_create_pool(shm,fd,W*H*4);
    buffer=wl_shm_pool_create_buffer(pool,0,W,H,W*4,WL_SHM_FORMAT_XRGB8888);
    wl_buffer_add_listener(buffer,&buffer_events,NULL);
    wl_shm_pool_destroy(pool); close(fd);
    struct pollfd socket={.fd=wl_display_get_fd(d),.events=POLLIN};
    bool update=true;
    while (!closed) {
        if (configured && !busy && update) {
            if (!paint()) { fprintf(stderr,"memory: cannot read /proc/meminfo\n"); return 1; }
            update=false;
        }
        if (wl_display_flush(d)<0) break;
        int n=poll(&socket,1,1000);
        if (n<0 || (n && wl_display_dispatch(d)<0)) break;
        if (!n) update=true;
    }
    if (closed) puts("[memory] xdg_toplevel.close");
    wl_buffer_destroy(buffer); xdg_toplevel_destroy(top); xdg_surface_destroy(xdg); wl_surface_destroy(surface);
    wl_display_flush(d); wl_display_disconnect(d); return !closed;
}
