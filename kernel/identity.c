#include "kernel.h"

/* Linux identity transitions for package helpers. Only the two supported
 * identity capabilities can be kept across a change of uid. */
static bool in_group(const Credentials *c,u32 gid) {
    if (gid==c->gid[1]) return true;
    for (unsigned i=0;i<c->ngroups;i++) if (c->groups[i]==gid) return true;
    return false;
}
bool node_access(const Node *n,unsigned want) {
    if (!current || !current->cred.uid[1]) return true;
    const Credentials *c=&current->cred;
    unsigned shift=c->uid[1]==n->uid?6:in_group(c,n->gid)?3:0;
    return ((n->mode>>shift)&want)==want;
}
static int set_ids(Credentials *c,bool user,u32 real,u32 effective,u32 saved) {
    u32 *ids=user?c->uid:c->gid,values[]={real,effective,saved};
    bool allowed=c->effective&(user?CAP_SETUID_BIT:CAP_SETGID_BIT);
    for (unsigned i=0;i<3;i++) {
        if (values[i]==UINT32_MAX) values[i]=ids[i];
        else if (!allowed && values[i]!=ids[0] && values[i]!=ids[1] && values[i]!=ids[2]) return -E_PERM;
    }
    if (user) {
        if (!ids[1] && values[1]) c->effective=0;
        if (ids[1] && !values[1]) c->effective=c->permitted;
        if ((!ids[0] || !ids[1] || !ids[2]) && values[0] && values[1] && values[2] && !c->keep_caps)
            c->permitted=c->effective=0;
    }
    memcpy(ids,values,sizeof(values));
    return 0;
}
static int capabilities(bool set,u64 header,u64 data) {
    struct { u32 version; int pid; } h;
    if (!copyin(&h,header,sizeof(h))) return -E_FAULT;
    if (h.version!=0x20080522 && h.version!=0x20071026 && h.version!=0x19980330) {
        h.version=0x20080522;
        if (!copyout(header,&h.version,4)) return -E_FAULT;
        return !set && !data?0:-E_INVAL;
    }
    Task *task=h.pid?task_find(h.pid):current;
    if (!task || task->state==ZOMBIE) return -E_SRCH;
    Credentials *c=&task->cred;
    u32 bits[6]={c->effective,c->permitted};
    size_t len=h.version==0x19980330?12:24;
    if (!set) return !data || copyout(data,bits,len)?0:-E_FAULT;
    if (task!=current) return -E_PERM;
    if (!copyin(bits,data,len)) return -E_FAULT;
    if ((bits[0]&~bits[1]) || (bits[1]&~c->permitted) || bits[2] || bits[3] || bits[4] || bits[5]) return -E_PERM;
    c->effective=bits[0]; c->permitted=bits[1];
    return 0;
}
i64 identity_call(unsigned nr,u64 a,u64 b,u64 d) {
    Credentials *c=&current->cred;
    switch (nr) {
    case 102: return c->uid[0];
    case 104: return c->gid[0];
    case 107: return c->uid[1];
    case 108: return c->gid[1];
    case 105: case 106: {
        if ((u32)a==UINT32_MAX) return -E_INVAL;
        u32 all=c->effective&(nr==105?CAP_SETUID_BIT:CAP_SETGID_BIT)?(u32)a:UINT32_MAX;
        return set_ids(c,nr==105,all,a,all);
    }
    case 115:
        if ((int)a<0 || (a && a<c->ngroups)) return -E_INVAL;
        if (a && !copyout(b,c->groups,c->ngroups*4)) return -E_FAULT;
        return c->ngroups;
    case 116: {
        if (!(c->effective&CAP_SETGID_BIT)) return -E_PERM;
        u32 groups[COUNT(c->groups)];
        if (a>COUNT(groups)) return -E_INVAL;
        if (a && !copyin(groups,b,a*4)) return -E_FAULT;
        for (unsigned i=0;i<a;i++) if (groups[i]==UINT32_MAX) return -E_INVAL;
        memcpy(c->groups,groups,a*4); c->ngroups=a;
        return 0;
    }
    case 117: case 119: return set_ids(c,nr==117,a,b,d);
    case 118: case 120: {
        u32 *ids=nr==118?c->uid:c->gid;
        return copyout(a,ids,4) && copyout(b,ids+1,4) && copyout(d,ids+2,4)?0:-E_FAULT;
    }
    case 125: case 126: return capabilities(nr==126,a,b);
    default: return -E_NOSYS;
    }
}
