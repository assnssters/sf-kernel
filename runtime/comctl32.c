#define _COMCTL32_
#include <windows.h>
#include <commctrl.h>
#include <string.h>
#include "winicons.h"
#define EXPORT __declspec(dllexport)

EXPORT HWND WINAPI CreateStatusWindowW(LONG style,LPCWSTR text,HWND parent,UINT id) {
    RECT r;
    if (!GetClientRect(parent,&r)) return NULL;
    return CreateWindowExW(0,STATUSCLASSNAMEW,text,style,0,r.bottom-26,r.right,26,parent,(HMENU)(UINT_PTR)id,NULL,NULL);
}
EXPORT HIMAGELIST WINAPI ImageList_Create(int w,int h,UINT flags,int initial,int grow) {
    (void)flags; (void)grow;
    if (w<=0 || h<=0 || initial<0) return NULL;
    return (HIMAGELIST)LocalAlloc(LPTR,sizeof(ImageList));
}
EXPORT int WINAPI ImageList_ReplaceIcon(HIMAGELIST h,int index,HICON icon) {
    ImageList *list=(void *)h;
    if (GlobalSize(h)!=sizeof(*list) || index< -1 || index>=list->count || !icon) return -1;
    if (index==-1) index=list->count;
    if (index>=SF_ROWS || (!IS_INTRESOURCE(icon) && GlobalSize(icon)!=sizeof(Icon))) return -1;
    IconPixels *copy=NULL;
    if (!IS_INTRESOURCE(icon)) {
        copy=LocalAlloc(0,sizeof(*copy));
        if (!copy) return -1;
        memcpy(copy,&((Icon *)icon)->pixels,sizeof(*copy));
    }
    LocalFree(list->image[index]); list->image[index]=copy;
    if (index==list->count) list->count++;
    return index;
}
EXPORT int WINAPI ImageList_GetImageCount(HIMAGELIST h) {
    return GlobalSize(h)==sizeof(ImageList)?((ImageList *)h)->count:0;
}
EXPORT BOOL WINAPI ImageList_Remove(HIMAGELIST h,int index) {
    ImageList *list=(void *)h;
    if (GlobalSize(h)!=sizeof(*list)) return FALSE;
    if (index==-1) {
        while (list->count) {
            --list->count;
            LocalFree(list->image[list->count]);
            list->image[list->count]=NULL;
        }
        return TRUE;
    }
    if (index<0 || index>=list->count) return FALSE;
    LocalFree(list->image[index]);
    for (int i=index+1;i<list->count;i++) list->image[i-1]=list->image[i];
    list->image[--list->count]=NULL;
    return TRUE;
}
EXPORT BOOL WINAPI ImageList_Destroy(HIMAGELIST h) {
    ImageList *list=(void *)h;
    if (GlobalSize(h)!=sizeof(*list)) return FALSE;
    for (int i=0;i<list->count;i++) LocalFree(list->image[i]);
    return !LocalFree(list);
}
EXPORT HIMAGELIST WINAPI ImageList_LoadImageW(HINSTANCE instance,LPCWSTR name,int width,int grow,
                                              COLORREF mask,UINT type,UINT flags) {
    (void)instance; (void)name; (void)grow; (void)mask; (void)type; (void)flags;
    return ImageList_Create(width>0?width:16,width>0?width:16,0,0,0);
}
EXPORT BOOL WINAPI ImageList_DrawEx(HIMAGELIST h,int index,HDC dc,int x,int y,int dx,int dy,
                                   COLORREF background,COLORREF foreground,UINT style) {
    ImageList *list=(void *)h;
    (void)dc; (void)x; (void)y; (void)dx; (void)dy;
    (void)background; (void)foreground; (void)style;
    return GlobalSize(h)==sizeof(*list) && index>=0 && index<list->count;
}
/* Toolbars are composited by the desktop, which has no toolbar surface yet.
 * Report the failure through window creation so callers keep their fallback. */
EXPORT HWND WINAPI CreateToolbarEx(HWND parent,DWORD style,UINT id,int bitmaps,HINSTANCE instance,
                                  UINT_PTR bitmap,const TBBUTTON *buttons,int count,
                                  int dx_button,int dy_button,int dx_bitmap,int dy_bitmap,
                                  UINT struct_size) {
    (void)style; (void)bitmaps; (void)instance; (void)bitmap; (void)buttons; (void)count;
    (void)dx_button; (void)dy_button; (void)dx_bitmap; (void)dy_bitmap; (void)struct_size;
    if (!parent) { SetLastError(ERROR_INVALID_PARAMETER); return NULL; }
    SetLastError(ERROR_NOT_SUPPORTED);
    (void)id;
    return NULL;
}
/* Subclassing is bookkeeping only: the window procedure chain lives in the
 * caller, so remember the original procedure per window. */
typedef struct { HWND window; SUBCLASSPROC proc; UINT_PTR id; DWORD_PTR data; } Subclass;
static Subclass subclasses[16];
EXPORT BOOL WINAPI SetWindowSubclass(HWND window,SUBCLASSPROC proc,UINT_PTR id,DWORD_PTR data) {
    if (!window || !proc) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    for (unsigned i=0;i<16;i++)
        if (subclasses[i].window==window && subclasses[i].id==id) {
            subclasses[i].proc=proc; subclasses[i].data=data; return TRUE;
        }
    for (unsigned i=0;i<16;i++) if (!subclasses[i].window) {
        subclasses[i]=(Subclass){window,proc,id,data};
        return TRUE;
    }
    SetLastError(ERROR_NOT_ENOUGH_MEMORY);
    return FALSE;
}
EXPORT BOOL WINAPI RemoveWindowSubclass(HWND window,SUBCLASSPROC proc,UINT_PTR id) {
    for (unsigned i=0;i<16;i++)
        if (subclasses[i].window==window && subclasses[i].id==id &&
            (!proc || subclasses[i].proc==proc)) {
            subclasses[i].window=NULL; return TRUE;
        }
    return FALSE;
}
EXPORT LRESULT WINAPI DefSubclassProc(HWND window,UINT msg,WPARAM w,LPARAM l) {
    return DefWindowProcW(window,msg,w,l);
}
/* Dynamic structure arrays used by the common dialogs' shell views. */
typedef struct { unsigned item,grow,count,capacity; BYTE data[]; } Dsa;
EXPORT HDSA WINAPI DSA_Create(int item,int grow) {
    if (item<=0) { SetLastError(ERROR_INVALID_PARAMETER); return NULL; }
    Dsa *dsa=LocalAlloc(LPTR,sizeof(*dsa)+(grow>0?(unsigned)grow:8)*(unsigned)item);
    if (!dsa) return NULL;
    dsa->item=(unsigned)item;
    dsa->grow=grow>0?(unsigned)grow:8;
    dsa->capacity=dsa->grow;
    return (HDSA)dsa;
}
EXPORT int WINAPI DSA_InsertItem(HDSA h,int index,const void *element) {
    Dsa *dsa=(void *)h;
    if (!dsa || !element || index> (int)dsa->count) { SetLastError(ERROR_INVALID_PARAMETER); return -1; }
    if (index<0) index=dsa->count;
    if (dsa->count==dsa->capacity) {
        Dsa *grown=HeapReAlloc(GetProcessHeap(),0,dsa,sizeof(*dsa)+(dsa->capacity+dsa->grow)*dsa->item);
        if (!grown) return -1;
        dsa=grown; dsa->capacity+=dsa->grow;
    }
    BYTE *at=dsa->data+(size_t)index*dsa->item;
    memmove(at+dsa->item,at,((size_t)dsa->count-index)*dsa->item);
    memcpy(at,element,dsa->item);
    dsa->count++;
    return index;
}
EXPORT void *WINAPI DSA_GetItemPtr(HDSA h,int index) {
    Dsa *dsa=(void *)h;
    if (!dsa || index<0 || (unsigned)index>=dsa->count) return NULL;
    return dsa->data+(size_t)index*dsa->item;
}
EXPORT void WINAPI DSA_DestroyCallback(HDSA h,PFNDAENUMCALLBACK callback,PVOID param) {
    Dsa *dsa=(void *)h;
    if (!dsa) return;
    if (callback) for (unsigned i=0;i<dsa->count;i++) callback(dsa->data+(size_t)i*dsa->item,param);
    LocalFree(dsa);
}
