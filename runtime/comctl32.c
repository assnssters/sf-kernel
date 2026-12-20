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
