#include "kernel.h"

/* DOS drive roots in the shared VFS. Keep the original spelling for new files. */
bool dos_path(const char *path,char *out) {
    bool c=equal(path,"/Windows") || starts(path,"/Windows/");
    if (c) path+=8;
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

int win_path(const char *name,char *out) {
    char buf[PATH_MAX];
    if (!name || !*name || !strcopy(buf,PATH_MAX,name)) return -E_INVAL;
    for (char *q=buf;*q;q++) if (*q=='\\') *q='/';
    char *p=buf;
    if (starts(p,"/?" "?/") || starts(p,"//?/") || starts(p,"//./")) p+=4;
    if (iequal(p,"/Device/Null") || iequal(p,"NUL")) { strcopy(out,PATH_MAX,"/dev/null"); return 0; }
    if (iequal(p,"/Device/Console") || iequal(p,"CONIN$") || iequal(p,"CONOUT$") || iequal(p,"CON")) {
        strcopy(out,PATH_MAX,"/dev/console"); return 0;
    }
    if (!*p) return -E_INVAL;
    const char *root="/", *base=current->cwd;
    if (device(p,"/Device/HarddiskVolume1")) {
        p+=strlen("/Device/HarddiskVolume1"); base="/";
    } else if (p[1]==':') {
        if ((*p|32)=='c') root="/Windows";
        else if ((*p|32)!='z') return -E_NOENT;
        base=root; p+=2;
    } else if (*p=='/') base="/";
    else if (equal(base,"/Windows") || starts(base,"/Windows/")) root="/Windows";
    strcopy(out,PATH_MAX,base);
    while (*p) {
        while (*p=='/') ++p;
        char *part=p;
        while (*p && *p!='/') ++p;
        if (*p) *p++=0;
        if (!*part || equal(part,".")) continue;
        size_t n=strlen(out);
        if (equal(part,"..")) {
            while (n>strlen(root) && out[--n]!='/') {}
            out[n]=0; continue;
        }
        size_t pos=n+(n!=1);
        if (pos+strlen(part)>=PATH_MAX) return -36;
        char full[PATH_MAX],actual[PATH_MAX];
        strcopy(full,sizeof(full),out);
        if (n!=1) full[n]='/';
        strcopy(full+pos,PATH_MAX-pos,part);
        if (iequal(full,"/tmp")) strcopy(full,sizeof(full),"/tmp");
        Node *node=lookup(full,false);
        if (!node) node=lookup(full,true);
        if (!node && volume_case(out,part,actual)) {
            strcopy(full+pos,PATH_MAX-pos,actual);
            node=lookup(full,false);
        }
        if (node && node->kind==SYMLINK) {
            int rc=resolve_path("/",node->path,out,true);
            if (rc) return rc;
        } else strcopy(out,PATH_MAX,node?node->path:full);
    }
    return 0;
}
