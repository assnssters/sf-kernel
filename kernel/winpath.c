#include "kernel.h"
#include "nt_files.h"

/* DOS drive roots in the shared VFS. Keep the original spelling for new files. */
bool dos_path(const char *path,char *out) {
    bool c=equal(path,"/Windows") || starts(path,"/Windows/");
    if (c && !equal(path,"/Windows/System32") && !starts(path,"/Windows/System32/")) path+=8;
    out[0]=c?'C':'Z'; out[1]=':';
    if (!strcopy(out+2,PATH_MAX-2,*path?path:"/")) return false;
    for (char *p=out+2;*p;p++) if (*p=='/') *p='\\';
    return true;
}

static bool device(const char *s,const char *name) {
    while (*name) {
        if ((*s|32)!=(*name|32)) return false;
        s++; name++;
    }
    return !*s || *s=='/';
}

/* DOS dot components are lexical, including across profile and System32 junctions. */
static void normalize(char *path) {
    char *end=path;
    for (char *p=path;*p;) {
        while (*p=='/') ++p;
        char *part=p;
        while (*p && *p!='/') ++p;
        size_t n=p-part;
        if (!n || (n==1 && *part=='.')) continue;
        if (n==2 && !memcmp(part,"..",2)) {
            while (end>path && *--end!='/') {}
        } else {
            if (end!=path) *end++='/';
            for (size_t i=0;i<n;i++) *end++=part[i];
        }
    }
    *end=0;
}

int win_open_path(const char *name,char *out,const Node *parent,unsigned mode,u8 *console) {
    char buf[PATH_MAX];
    if (!name || (!*name && !parent) || !strcopy(buf,PATH_MAX,name)) return -E_INVAL;
    for (char *q=buf;*q;q++) if (*q=='\\') *q='/';
    char *p=buf;
    const char *root="/", *base=current->cwd;
    if (parent) {
        /* NT relative opens use the live directory object, including after a
         * rename. An empty name opens the same entry with new access rights. */
        if (!*parent->path || lookup(parent->path,false)!=parent) return -E_NOENT;
        if (!*p) { strcopy(out,PATH_MAX,parent->path); return 0; }
        if (parent->kind!=DIRECTORY) return -E_NOTDIR;
        if (*p=='/' || p[1]==':') return -E_INVAL;
        root=base=parent->path;
        goto components;
    }
    bool extended=starts(p,"/?" "?/") || starts(p,"//?/") || starts(p,"//./");
    if (extended) p+=4;
    if (iequal(p,"/Device/Null") || iequal(p,"NUL")) { strcopy(out,PATH_MAX,"/dev/null"); return 0; }
    if (iequal(p,"/Device/Console") || iequal(p,"CONIN$") || iequal(p,"CONOUT$") || iequal(p,"CON")) {
        /* Follow the controlling session even when stdio has been redirected. */
        if (console && iequal(p,"CONIN$")) *console=WIN_CONSOLE_INPUT;
        if (console && iequal(p,"CONOUT$")) *console=WIN_CONSOLE_OUTPUT;
        strcopy(out,PATH_MAX,"/dev/tty"); return 0;
    }
    if (!*p) return -E_INVAL;
    if (extended && device(p,SF_VOLUME)) {
        p+=strlen(SF_VOLUME); root=base="/Windows";
    } else if (device(p,"/Device/HarddiskVolume1")) {
        p+=strlen("/Device/HarddiskVolume1"); base="/";
    } else if (device(p,"/Device/HarddiskVolume2")) {
        p+=strlen("/Device/HarddiskVolume2"); root=base="/Windows";
    } else if (device(p,"/SystemRoot")) {
        p+=strlen("/SystemRoot"); root="/Windows"; base="/Windows/Windows";
    } else if (p[1]==':') {
        if ((*p|32)=='c') root="/Windows";
        else if ((*p|32)!='z') return -E_NOENT;
        base=root; p+=2;
    } else {
        bool drive_c=equal(base,"/Windows") || starts(base,"/Windows/");
        if (drive_c && (*p!='/' || (*name=='\\' && !device(p,"/Device")))) root="/Windows";
        if (*p=='/') base=root;
    }
    if (equal(base,root)) normalize(p);
components:
    strcopy(out,PATH_MAX,base);
    while (*p) {
        while (*p=='/') ++p;
        char *part=p;
        while (*p && *p!='/') ++p;
        if (*p) *p++=0;
        if (!*part || equal(part,".")) continue;
        size_t n=strlen(out);
        if (equal(part,"..")) {
            if (parent) return -E_INVAL;
            while (n>strlen(root) && out[--n]!='/') {}
            out[n]=0; continue;
        }
        size_t pos=n+(n!=1);
        if (pos+strlen(part)>=PATH_MAX) return -36;
        char full[PATH_MAX],actual[PATH_MAX];
        strcopy(full,sizeof(full),out);
        if (n!=1) full[n]='/';
        strcopy(full+pos,PATH_MAX-pos,part);
        if ((mode&WIN_FOLD) && iequal(full,"/tmp")) strcopy(full,sizeof(full),"/tmp");
        Node *node=lookup(full,false);
        if (!node && (mode&WIN_FOLD)) node=lookup(full,true);
        if (!node && (mode&WIN_FOLD) && volume_case(out,part,actual)) {
            strcopy(full+pos,PATH_MAX-pos,actual);
            node=lookup(full,false);
        }
        if (node && node->kind==SYMLINK && !(mode&WIN_LEXICAL) && (*p || !(mode&WIN_OPEN_LINK))) {
            if (mode&WIN_NO_REPARSE) return -E_OPNOTSUPP;
            int rc=resolve_path("/",node->path,out,true);
            if (rc) return rc;
        } else {
            if (parent && *p && (!node || node->kind!=DIRECTORY)) return node?-E_NOTDIR:-E_NOENT;
            strcopy(out,PATH_MAX,node?node->path:full);
        }
    }
    return 0;
}
int win_path(const char *name,char *out) { return win_open_path(name,out,NULL,WIN_FOLD,NULL); }
int win_full_path(const char *name,char *out) {
    char path[PATH_MAX];
    return win_open_path(name,path,NULL,WIN_FOLD|WIN_LEXICAL,NULL) || !dos_path(path,out) ? -E_INVAL : 0;
}
