#define _USER32_
#include <windows.h>
#include <string.h>
#include "controls.h"

#define EXPORT __declspec(dllexport)
typedef struct Menu Menu;
typedef struct { UINT id,type,state; ULONG_PTR data; Menu *popup; WCHAR name[128]; } Item;
struct Menu { unsigned count; HWND bar; Menu *root; DWORD style,help; ULONG_PTR data; int max_height; Item item[SF_ROWS]; };
static BOOL refresh(Menu *m);
static Menu *menu(HMENU h) { return GlobalSize(h)==sizeof(Menu)?(Menu *)h:NULL; }
static Menu *create(Menu *root) {
    Menu *m=LocalAlloc(LPTR,sizeof(*m));
    if (m) m->root=root?root:m;
    return m;
}
EXPORT HMENU WINAPI CreateMenu(void) { return (HMENU)create(NULL); }
EXPORT BOOL WINAPI DestroyMenu(HMENU h) {
    Menu *m=menu(h);
    if (!m || m->bar) return FALSE;
    for (unsigned i=0;i<m->count;i++) if (m->item[i].popup) DestroyMenu((HMENU)m->item[i].popup);
    return !LocalFree(m);
}
/* Standard MENU resources use a depth-first stream of WORDs. Each popup
 * ends at MF_END on its last child. */
static BOOL parse(Menu *m,const WORD **cursor,const WORD *end,unsigned depth,unsigned *left) {
    const WORD *p=*cursor;
    if (!m || depth>8) return FALSE;
    while (p<end && *left) {
        --*left;
        Item *item=m->item+m->count++;
        WORD flags=*p++;
        item->state=flags&(MF_CHECKED|MF_GRAYED|MF_DISABLED);
        if (!(flags&MF_POPUP)) {
            if (p==end) return FALSE;
            item->id=*p++;
        }
        const WORD *s=p;
        while (p<end && *p) p++;
        if (p==end || p-s>=128) return FALSE;
        lstrcpyW(item->name,s); p++;
        if (flags&MF_POPUP) {
            item->popup=create(m->root);
            if (!parse(item->popup,&p,end,depth+1,left)) return FALSE;
        } else if (!*s && !item->id) item->type=MFT_SEPARATOR;
        if (flags&MF_END) { *cursor=p; return TRUE; }
    }
    return FALSE;
}
EXPORT HMENU WINAPI LoadMenuW(HINSTANCE module,LPCWSTR name) {
    HRSRC r=FindResourceW(module,name,MAKEINTRESOURCEW(4));
    const WORD *p=LockResource(LoadResource(module,r));
    DWORD size=SizeofResource(module,r);
    if (!p || size<4 || p[0] || (p[1]&1) || p[1]>size-4) return NULL;
    const WORD *end=p+size/2;
    p+=2+p[1]/2;
    Menu *m=create(NULL);
    unsigned left=SF_ROWS;
    if (!parse(m,&p,end,0,&left)) { DestroyMenu((HMENU)m); return NULL; }
    return (HMENU)m;
}
EXPORT HMENU WINAPI GetSubMenu(HMENU h,int pos) {
    Menu *m=menu(h);
    return m && (unsigned)pos<m->count?(HMENU)m->item[pos].popup:NULL;
}
static Item *lookup(Menu *m,UINT id,BOOL pos) {
    if (m) for (unsigned i=0;i<m->count;i++) {
        Item *item=m->item+i;
        if ((pos?i:item->id)==id) return item;
        if (!pos && item->popup) {
            Item *child=lookup(item->popup,id,FALSE);
            if (child) return child;
        }
    }
    return NULL;
}
EXPORT BOOL WINAPI GetMenuItemInfoW(HMENU h,UINT id,BOOL pos,MENUITEMINFOW *info) {
    Item *item=lookup(menu(h),id,pos);
    if (!item || !info || info->cbSize!=sizeof(*info)) return FALSE;
    if (info->fMask&MIIM_DATA) info->dwItemData=item->data;
    if (info->fMask&MIIM_ID) info->wID=item->id;
    if (info->fMask&MIIM_STATE) info->fState=item->state;
    if (info->fMask&MIIM_FTYPE) info->fType=item->type;
    if (info->fMask&MIIM_SUBMENU) info->hSubMenu=(HMENU)item->popup;
    if (info->fMask&MIIM_STRING) {
        if (info->dwTypeData && info->cch) lstrcpynW(info->dwTypeData,item->name,info->cch);
        info->cch=lstrlenW(item->name);
    }
    return TRUE;
}
EXPORT BOOL WINAPI SetMenuItemInfoW(HMENU h,UINT id,BOOL pos,const MENUITEMINFOW *info) {
    Item *item=lookup(menu(h),id,pos);
    if (!item || !info || info->cbSize!=sizeof(*info)) return FALSE;
    if (info->fMask&MIIM_DATA) item->data=info->dwItemData;
    if (info->fMask&MIIM_ID) item->id=info->wID;
    if (info->fMask&MIIM_STATE) item->state=info->fState;
    if (info->fMask&MIIM_FTYPE) item->type=info->fType;
    if (info->fMask&MIIM_SUBMENU) item->popup=menu(info->hSubMenu);
    if ((info->fMask&MIIM_STRING) && info->dwTypeData) lstrcpynW(item->name,info->dwTypeData,128);
    return refresh(menu(h)->root);
}
EXPORT BOOL WINAPI GetMenuInfo(HMENU h,LPMENUINFO info) {
    Menu *m=menu(h);
    if (!m || !info || info->cbSize!=sizeof(*info)) return FALSE;
    if (info->fMask&MIM_MAXHEIGHT) info->cyMax=m->max_height;
    if (info->fMask&MIM_MENUDATA) info->dwMenuData=m->data;
    if (info->fMask&MIM_STYLE) info->dwStyle=m->style;
    if (info->fMask&MIM_HELPID) info->dwContextHelpID=m->help;
    if ((info->fMask&MIM_BACKGROUND) && info->hbrBack) info->hbrBack=NULL;
    return TRUE;
}
EXPORT BOOL WINAPI SetMenuInfo(HMENU h,LPCMENUINFO info) {
    Menu *m=menu(h);
    if (!m || !info || info->cbSize!=sizeof(*info)) return FALSE;
    if (info->fMask&MIM_MAXHEIGHT) m->max_height=info->cyMax;
    if (info->fMask&MIM_MENUDATA) m->data=info->dwMenuData;
    if (info->fMask&MIM_STYLE) m->style=info->dwStyle;
    if (info->fMask&MIM_HELPID) m->help=info->dwContextHelpID;
    return refresh(m->root);
}
static BOOL flatten(Menu *m,SfItems *out,unsigned depth) {
    for (unsigned i=0;i<m->count;i++) {
        if (out->count==SF_ROWS) return FALSE;
        Item *item=m->item+i;
        SfRow *row=out->rows+out->count++;
        row->id=item->id;
        row->flags=(depth<<16)|(item->popup?SF_POPUP:0)|(item->type&MFT_SEPARATOR?SF_SEPARATOR:0)|
            (item->state&MFS_CHECKED?SF_CHECKED:0)|(item->state&MFS_DISABLED?SF_DISABLED:0);
        lstrcpyW((WCHAR *)row->text[0],item->name);
        if (item->popup && !flatten(item->popup,out,depth+1)) return FALSE;
    }
    return TRUE;
}
static BOOL refresh(Menu *m) {
    if (!m->bar) return TRUE;
    SfItems *items=LocalAlloc(LPTR,sizeof(*items));
    SfControl c;
    BOOL ok=items && flatten(m,items,0) && get_control(m->bar,&c) && set_items(m->bar,&c,items);
    LocalFree(items); return ok;
}
EXPORT BOOL WINAPI InsertMenuItemW(HMENU h,UINT id,BOOL pos,const MENUITEMINFOW *info) {
    Menu *m=menu(h);
    if (!m || !info || info->cbSize!=sizeof(*info) || m->count==SF_ROWS) return FALSE;
    unsigned i=0;
    while (i<m->count && (pos?i:m->item[i].id)!=id) i++;
    Item *item=m->item+i;
    memmove(item+1,item,(m->count-i)*sizeof(*item));
    *item=(Item){0}; m->count++;
    if (info->fMask&MIIM_DATA) item->data=info->dwItemData;
    if (info->fMask&MIIM_ID) item->id=info->wID;
    if (info->fMask&MIIM_STATE) item->state=info->fState;
    if (info->fMask&MIIM_FTYPE) item->type=info->fType;
    if (info->fMask&MIIM_SUBMENU) item->popup=menu(info->hSubMenu);
    if ((info->fMask&MIIM_STRING) && info->dwTypeData) lstrcpynW(item->name,info->dwTypeData,128);
    if (refresh(m->root)) return TRUE;
    memmove(item,item+1,(--m->count-i)*sizeof(*item)); return FALSE;
}
EXPORT HMENU WINAPI CreatePopupMenu(void) { return CreateMenu(); }
EXPORT int WINAPI GetMenuItemCount(HMENU h) {
    Menu *m=menu(h);
    return m?(int)m->count:-1;
}
EXPORT UINT WINAPI GetMenuState(HMENU h,UINT id,UINT flags) {
    Item *item=lookup(menu(h),id,!!(flags&MF_BYPOSITION));
    return item?item->state|item->type:(UINT)-1;
}
EXPORT BOOL WINAPI InsertMenuW(HMENU h,UINT id,UINT flags,UINT_PTR value,LPCWSTR text) {
    Menu *m=menu(h);
    if (!m) return FALSE;
    MENUITEMINFOW info={.cbSize=sizeof(info),.fMask=MIIM_ID|MIIM_FTYPE|MIIM_STATE|MIIM_STRING,
        .wID=value,.fType=(flags&MF_SEPARATOR)?MFT_SEPARATOR:MFT_STRING,
        .fState=flags&(MF_CHECKED|MF_GRAYED|MF_DISABLED),.dwTypeData=(LPWSTR)text};
    if (flags&MF_POPUP) {
        info.fMask|=MIIM_SUBMENU;
        info.hSubMenu=(HMENU)value;
    }
    return InsertMenuItemW(h,id,!!(flags&MF_BYPOSITION),&info);
}
EXPORT BOOL WINAPI AppendMenuW(HMENU h,UINT flags,UINT_PTR value,LPCWSTR text) {
    int count=GetMenuItemCount(h);
    return count<0?FALSE:InsertMenuW(h,count,flags|MF_BYPOSITION,value,text);
}
static BOOL remove_item(HMENU h,UINT id,UINT flags,BOOL destroy) {
    Menu *m=menu(h);
    if (!m) return FALSE;
    unsigned i=0;
    while (i<m->count && ((flags&MF_BYPOSITION)?i:m->item[i].id)!=id) i++;
    if (i==m->count) return FALSE;
    Item *item=m->item+i;
    if (destroy && item->popup) DestroyMenu((HMENU)item->popup);
    memmove(item,item+1,(m->count-i-1)*sizeof(*item));
    m->count--;
    return refresh(m->root);
}
EXPORT BOOL WINAPI DeleteMenu(HMENU h,UINT id,UINT flags) { return remove_item(h,id,flags,TRUE); }
EXPORT BOOL WINAPI RemoveMenu(HMENU h,UINT id,UINT flags) { return remove_item(h,id,flags,FALSE); }
EXPORT DWORD WINAPI CheckMenuItem(HMENU h,UINT id,UINT flags) {
    Item *item=lookup(menu(h),id,!!(flags&MF_BYPOSITION));
    if (!item) return (DWORD)-1;
    UINT old=item->state;
    item->state=(item->state&~MF_CHECKED)|(flags&MF_CHECKED);
    refresh(menu(h)->root);
    return old;
}
EXPORT BOOL WINAPI EnableMenuItem(HMENU h,UINT id,UINT flags) {
    Item *item=lookup(menu(h),id,!!(flags&MF_BYPOSITION));
    if (!item) return FALSE;
    UINT old=item->state;
    item->state=(item->state&~(MF_DISABLED|MF_GRAYED))|(flags&(MF_DISABLED|MF_GRAYED));
    refresh(menu(h)->root);
    return old;
}
EXPORT BOOL WINAPI SetMenuDefaultItem(HMENU h,UINT id,UINT by_position) {
    Menu *m=menu(h);
    if (!m) return FALSE;
    Item *item=lookup(m,id,by_position);
    if (!item) return FALSE;
    for (unsigned i=0;i<m->count;i++) m->item[i].state&=~MFS_DEFAULT;
    item->state|=MFS_DEFAULT;
    return refresh(m->root);
}
EXPORT BOOL WINAPI CheckMenuRadioItem(HMENU h,UINT first,UINT last,UINT checked,UINT flags) {
    Menu *m=menu(h);
    BOOL found=FALSE;
    if (!m) return FALSE;
    for (unsigned i=0;i<m->count;i++) {
        Item *item=m->item+i;
        UINT id=flags&MF_BYPOSITION?i:item->id;
        if (id<first || id>last) continue;
        item->state&=~MFS_CHECKED;
        if (id==checked) { item->state|=MFS_CHECKED; found=TRUE; }
    }
    return found && refresh(m->root);
}
static Menu *attached[8];
EXPORT HMENU WINAPI GetMenu(HWND h) {
    for (unsigned i=0;h && i<8;i++) if (attached[i] && GetParent(attached[i]->bar)==h) return (HMENU)attached[i];
    return NULL;
}
EXPORT BOOL WINAPI SetMenu(HWND h,HMENU handle) {
    Menu *m=menu(handle),*old=(Menu *)GetMenu(h);
    if (handle && (!m || m->root!=m)) return FALSE;
    if (old==m) return TRUE;
    if (m && m->bar) return FALSE;
    for (unsigned i=0;i<8;i++) if (attached[i]==old) {
        if (m) {
            m->bar=create_control(h,0,"#MENU",NULL,TRUE,WS_VISIBLE|WS_CHILD,0,0,0,0);
            if (!m->bar || !refresh(m)) { destroy_control(m->bar); m->bar=NULL; return FALSE; }
        }
        if (old) { destroy_control(old->bar); old->bar=NULL; }
        attached[i]=m; return TRUE;
    }
    return FALSE;
}
EXPORT BOOL WINAPI DrawMenuBar(HWND h) {
    Menu *m=(Menu *)GetMenu(h);
    return m && refresh(m);
}
void free_menu(HWND h) {
    HMENU m=GetMenu(h);
    if (m && SetMenu(h,NULL)) DestroyMenu(m);
}
