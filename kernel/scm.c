#include "kernel.h"
#include "nt_scm.h"
#include "win_command.h"

/* Local Service Control Manager for separate Windows processes. Only the
 * service PID can attach its dispatcher, report status and receive controls.
 * The single CPU serializes state transitions at the syscall boundary. */
enum { CONNECT=1, CREATE=2, ENUMERATE=4, QUERY_CONFIG=1, CHANGE_CONFIG=2, QUERY_STATUS=4,
       START=16, STOP=32, PAUSE=64, INTERROGATE=128, CUSTOM=256, DELETE=65536 };
enum { STOPPED=1, START_PENDING=2, STOP_PENDING=3, RUNNING=4, PAUSED=7, OWN_PROCESS=16 };
enum { AUTO_START=2, DEMAND_START=3, DISABLED_START=4, CONTROL_STOP=1, CONTROL_SHUTDOWN=5,
       ACCEPT_STOP=1, ACCEPT_SHUTDOWN=4 };
enum { NOT_FOUND=2, ACCESS_DENIED=5, INVALID_HANDLE=6, NO_MEMORY=8, INVALID_DATA=13,
       WRITE_ERROR=29, INVALID_PARAMETER=87, BAD_IMAGE=193, BAD_CONTROL=1052, TIMEOUT=1053,
       ALREADY_RUNNING=1056, DISABLED=1058, NO_SERVICE=1060, BUSY=1061, INACTIVE=1062,
       NOT_CONNECTED=1063, ABORTED=1067, DELETED=1072, EXISTS=1073, NEVER_STARTED=1077,
       DUPLICATE_NAME=1078, SHUTTING_DOWN=1115, INVALID_NAME=1213 };
typedef struct {
    SfServiceConfig config;
    SfServiceStatus status;
    SfServiceArgs args;
    int pid;
    Task *starter,*controller;
    unsigned refs,denied;
    bool deleted,attached,delivered,stopping,shutdown;
    u32 control,sequence;
    u64 transition,deadline;
} Service;
static Service *services[SF_SCM_LIMIT];
static bool loaded;
static u64 shutdown_at;

static bool valid_config(const SfServiceConfig *c) {
    if (!c->name[0] || !c->command[0] || !c->display[0] || c->name[sizeof(c->name)-1] ||
        c->command[sizeof(c->command)-1] || c->display[sizeof(c->display)-1] ||
        (c->start!=AUTO_START && c->start!=DEMAND_START && c->start!=DISABLED_START) || c->error>3) return false;
    for (const char *p=c->name;*p;p++) if (*p=='/' || *p=='\\') return false;
    return true;
}
static int find_service(const char *name) {
    for (unsigned i=0;i<COUNT(services);i++)
        if (services[i] && iequal(name,services[i]->config.name)) return i;
    return -1;
}
static bool duplicate(const SfServiceConfig *c,const Service *except) {
    for (unsigned i=0;i<COUNT(services);i++) {
        Service *s=services[i];
        if (!s || s==except) continue;
        if (iequal(s->config.display,c->display) || iequal(s->config.display,c->name) ||
            iequal(s->config.name,c->display)) return true;
    }
    return false;
}
static Service *new_service(const SfServiceConfig *config) {
    Service *s=kmalloc(sizeof(*s));
    if (s) {
        s->config=*config;
        s->status=(SfServiceStatus){.type=OWN_PROCESS,.state=STOPPED,.error=NEVER_STARTED};
    }
    return s;
}

/* Persist configuration only. Never restore PIDs, handles or control requests.
 * Reject an invalid database as a whole before allowing any replacement. */
typedef struct { SfServiceConfig config; u32 denied; } Record;
typedef struct { char magic[4]; u32 count; Record records[SF_SCM_LIMIT]; } Database;
static u32 restore(void) {
    if (loaded) return 0;
    Node *node=external_root?lookup(SF_SERVICE_DB,false):NULL;
    if (node) {
        if (!node->disk || node->kind!=REGULAR || node->links!=1 || node->size<8 || node->size>sizeof(Database) || !node_load(node))
            return INVALID_DATA;
        const Database *db=(const void *)node->data;
        if (memcmp(db->magic,"SFS1",4) || db->count>SF_SCM_LIMIT ||
            node->size!=8+db->count*sizeof(Record)) return INVALID_DATA;
        for (unsigned i=0;i<db->count;i++) {
            const SfServiceConfig *c=&db->records[i].config;
            bool valid=valid_config(c) && find_service(c->name)<0 && !duplicate(c,NULL) &&
                       db->records[i].denied<(1u<<PERMISSION_COUNT);
            if (!valid || !(services[i]=new_service(c))) {
                for (unsigned j=0;j<i;j++) { kfree(services[j]); services[j]=NULL; }
                return valid?NO_MEMORY:INVALID_DATA;
            }
            services[i]->denied=db->records[i].denied;
        }
    }
    loaded=true;
    return 0;
}
static u32 save(void) {
    if (!external_root) return 0;
    if (!permitted(DISK_WRITE)) return ACCESS_DENIED;
    Database *db=kmalloc(sizeof(*db));
    if (!db) return NO_MEMORY;
    memcpy(db->magic,"SFS1",4);
    for (unsigned i=0;i<COUNT(services);i++) {
        Service *s=services[i];
        if (s && !s->deleted) db->records[db->count++]=(Record){s->config,s->denied};
    }
    size_t bytes=8+db->count*sizeof(Record);
    /* An interrupted save may have left a staging file. Only write to a
     * fresh inode, as lwext4 does not enforce O_EXCL on existing files. */
    char temp[]=SF_SERVICE_DB ".new0";
    int rc=-E_EXIST;
    for (char suffix='0';suffix<='9';suffix++) {
        temp[sizeof(temp)-2]=suffix;
        if (lookup(temp,false)) continue;
        rc=volume_change(CREATE_FILE,temp,NULL,0600,0);
        break;
    }
    if (!rc) {
        Node *n=lookup(temp,false);
        if (!n || !n->disk || volume_write(n,0,db,bytes)!=(i64)bytes) rc=-E_IO;
        else rc=volume_change(RENAME,temp,SF_SERVICE_DB,0,0);
        if (rc) volume_change(REMOVE_FILE,temp,NULL,0,0);
    }
    kfree(db);
    return rc?WRITE_ERROR:0;
}
static void collect(unsigned index) {
    Service *s=services[index];
    if (s->deleted && !s->refs && !s->pid) { services[index]=NULL; kfree(s); }
}
void scm_release(int index) {
    services[index]->refs--;
    collect(index);
}
/* Block once per call. The dispatcher wakes the original thread directly, so
 * a closed or reused handle cannot redirect a pending request to a new service. */
static void complete(Service *s,u32 result) {
    Task *t=s->controller;
    if (!t) return;
    size_t len=7*sizeof(u32);
    if (!vm_check(t->vm,t->wait_out,len,RW) || !vm_put(t->vm,t->wait_out,&s->status,len)) result=INVALID_PARAMETER;
    s->controller=NULL;
    task_wake(t,result);
}
void scm_detach(int tid,int pid) {
    for (unsigned i=0;i<COUNT(services);i++) {
        Service *s=services[i];
        if (!s) continue;
        if (s->starter && s->starter->tid==tid) s->starter=NULL;
        if (s->controller && s->controller->tid==tid) s->controller=NULL;
        if (pid && s->pid==pid) {
            s->pid=0;
            s->transition=0;
            if (s->starter) { task_wake(s->starter,ABORTED); s->starter=NULL; }
            if (s->stopping) { s->status.state=STOPPED; s->status.pid=0; }
            else if (s->status.state!=STOPPED)
                s->status=(SfServiceStatus){.type=OWN_PROCESS,.state=STOPPED,.error=ABORTED};
            if (s->shutdown) {
                logstr("[scm] shutdown "); logstr(s->config.name); logstr(" exit="); number(s->status.error); putc('\n');
            }
            complete(s,s->stopping && s->control==CONTROL_STOP?0:ABORTED);
            collect(i);
        }
    }
}
void scm_tick(void) {
    static u64 last;
    if (!loaded || last==ticks) return;
    last=ticks;
    for (unsigned i=0;i<COUNT(services);i++) {
        Service *s=services[i];
        if (!s || !s->pid) continue;
        if (s->controller && ticks>=s->deadline) complete(s,TIMEOUT);
        if (s->transition && ticks>=s->transition) {
            if (s->starter) { task_wake(s->starter,TIMEOUT); s->starter=NULL; }
            s->status=(SfServiceStatus){.type=OWN_PROCESS,.state=STOPPED,.error=TIMEOUT};
            nt_abort(s->pid,9);
        }
    }
}
static u32 open_service(u32 op,int fd,u64 input,u64 out) {
    SfServiceOpen req;
    if (!copyin(&req,out,sizeof(req)) || !vm_check(current->vm,out,sizeof(req),RW)) return INVALID_PARAMETER;
    bool manager=op==SF_SCM_CONNECT,create=op==SF_SCM_CREATE;
    int index=0;
    if (manager) {
        u32 rc=restore();
        if (rc) return rc;
        req.access|=CONNECT;
    } else {
        Object *m=object(fd,SCM_OBJ);
        if (!m) return INVALID_HANDLE;
        if (!(m->flags&(create?CREATE:CONNECT))) return ACCESS_DENIED;
        SfServiceConfig c={0};
        if (create) {
            if (!permitted(SERVICE_CONTROL) || !permitted(REGISTRY_WRITE)) return ACCESS_DENIED;
            if (!copyin(&c,input,sizeof(c)) || !valid_config(&c)) return INVALID_PARAMETER;
        } else if (!userstr(c.name,sizeof(c.name),input) || !*c.name) return INVALID_NAME;
        index=find_service(c.name);
        if (index>=0 && services[index]->deleted) return DELETED;
        if (create) {
            if (index>=0) return EXISTS;
            if (duplicate(&c,NULL)) return DUPLICATE_NAME;
            for (unsigned i=0;i<COUNT(services);i++) if (!services[i]) { index=i; break; }
            if (index<0 || !(services[index]=new_service(&c))) return NO_MEMORY;
            services[index]->denied=current->denied;
        } else if (index<0) return NO_SERVICE;
    }
    enum ObjectKind kind=manager?SCM_OBJ:SERVICE_OBJ;
    int slot=install(kind,index);
    if (slot<0) {
        if (create) { kfree(services[index]); services[index]=NULL; }
        return NO_MEMORY;
    }
    object(slot,kind)->flags=req.access;
    if (!manager) services[index]->refs++;
    if (create) {
        u32 rc=save();
        if (rc) { services[index]->deleted=true; close_fd(slot); return rc; }
    }
    req.handle=(slot+1)*4;
    return copyout(out,&req,sizeof(req))?0:INVALID_PARAMETER;
}

static u32 change(Service *s,Object *o,u64 input) {
    if (!(o->flags&CHANGE_CONFIG) || !permitted(SERVICE_CONTROL) || !permitted(REGISTRY_WRITE)) return ACCESS_DENIED;
    if (s->deleted) return DELETED;
    SfServiceConfig c;
    if (!copyin(&c,input,sizeof(c))) return INVALID_PARAMETER;
    strcopy(c.name,sizeof(c.name),s->config.name);
    if (!*c.display) strcopy(c.display,sizeof(c.display),s->config.display);
    if (!*c.command) strcopy(c.command,sizeof(c.command),s->config.command);
    if (c.start==UINT32_MAX) c.start=s->config.start;
    if (c.error==UINT32_MAX) c.error=s->config.error;
    if (!valid_config(&c)) return INVALID_PARAMETER;
    if (duplicate(&c,s)) return DUPLICATE_NAME;
    Record old={s->config,s->denied};
    s->config=c; s->denied|=current->denied;
    u32 rc=save();
    if (rc) { s->config=old.config; s->denied=old.denied; }
    return rc;
}
static u32 launch(Service *s,u64 input,bool automatic) {
    if (shutdown_at) return SHUTTING_DOWN;
    if (!permitted(SERVICE_CONTROL)) return ACCESS_DENIED;
    if (s->deleted) return DELETED;
    if (s->config.start==DISABLED_START) return DISABLED;
    if (s->pid) return ALREADY_RUNNING;
    if (automatic) s->args=(SfServiceArgs){0};
    else if (!copyin(&s->args,input,sizeof(s->args)) || s->args.count>SF_SCM_ARGS) return INVALID_PARAMETER;
    for (unsigned i=1;i<=s->args.count;i++) if (s->args.argv[i][SF_SCM_NAME-1]) return INVALID_PARAMETER;
    strcopy(s->args.argv[0],SF_SCM_NAME,s->config.name);
    char line[sizeof(s->config.command)],*argv[MAX_ARGS+1],path[PATH_MAX];
    strcopy(line,sizeof(line),s->config.command);
    int argc=win_split(line,argv,MAX_ARGS);
    if (!argc || !*argv[0] || !(argv[0][0]=='/' || (argv[0][1]==':' &&
        (argv[0][2]=='\\' || argv[0][2]=='/')))) return INVALID_PARAMETER;
    if (win_path(argv[0],path)) return NOT_FOUND;
    Node *exe=lookup(path,false);
    if (!exe) return NOT_FOUND;
    if (!node_load(exe) || exe->size<2 || memcmp(exe->data,"MZ",2)) return BAD_IMAGE;
    Args *args=kmalloc(sizeof(*args));
    if (!args) return NO_MEMORY;
    for (int i=0;i<argc;i++) if (!strcopy(args->argv[i],ARG_SIZE,argv[i])) { kfree(args); return INVALID_PARAMETER; }
    args->argc=argc;
    strcopy(args->env[args->envc++],ARG_SIZE,"PATH=C:\\Windows\\System32;C:\\Windows;C:\\Apps");
    strcopy(args->env[args->envc++],ARG_SIZE,"HOME=/root");
    int fd=open_file("/dev/null",2,false);
    if (fd<0) { kfree(args); return NO_MEMORY; }
    Object *null=object(fd,FILE_OBJ),*stdio[]={null,null,null};
    int pid=nt_spawn(path,"/Windows/System32",args,stdio,false,false,s->denied);
    close_fd(fd); kfree(args);
    if (pid<0) return pid==-E_NOEXEC?BAD_IMAGE:pid==-E_ACCES?ACCESS_DENIED:NO_MEMORY;
    Task *child=task_find(pid);
    child->pgid=child->sid=pid;
    s->pid=pid; s->attached=s->stopping=false;
    s->status=(SfServiceStatus){.type=OWN_PROCESS,.state=START_PENDING,.hint=30000,.pid=pid};
    s->transition=ticks+30*HZ;
    if (!automatic) { s->starter=current; current->state=WAIT_SERVICE; }
    return 0;
}

/* Start all eligible services without blocking the login terminals on a
 * dispatcher. Each child inherits PID 1's policy and its saved restrictions. */
void scm_boot(void) {
    u32 rc=restore();
    if (rc) { logstr("[scm] restore failed error="); number(rc); putc('\n'); return; }
    for (unsigned i=0;i<COUNT(services);i++) {
        Service *s=services[i];
        if (!s || s->config.start!=AUTO_START) continue;
        rc=launch(s,0,true);
        if (rc) {
            s->status.error=rc;
            logstr("[scm] auto-start failed "); logstr(s->config.name); logstr(" error="); number(rc); putc('\n');
        }
    }
}

/* All services share one grace period. Allow an outstanding user control
 * to finish first, and never send a second notification to a slow handler. */
bool scm_shutdown(void) {
    if (!loaded) return false;
    if (!shutdown_at) shutdown_at=ticks+5*HZ;
    bool pending=false;
    for (unsigned i=0;i<COUNT(services);i++) {
        Service *s=services[i];
        if (!s || !s->pid) continue;
        if (ticks>=shutdown_at) {
            logstr("[scm] shutdown timeout "); logstr(s->config.name); putc('\n');
            s->status=(SfServiceStatus){.type=OWN_PROCESS,.state=STOPPED,.error=TIMEOUT};
            nt_abort(s->pid,9);
            continue;
        }
        pending=true;
        if (s->shutdown || s->controller || !s->attached || s->status.state==STOP_PENDING) continue;
        if (s->status.accepted&ACCEPT_SHUTDOWN) s->control=CONTROL_SHUTDOWN;
        else if (s->status.accepted&ACCEPT_STOP) s->control=CONTROL_STOP;
        else continue;
        s->shutdown=true; s->sequence++; s->delivered=false; s->deadline=shutdown_at;
    }
    return pending;
}

/* One outstanding control per service. The sequence prevents a late reply
 * after a timeout from completing a newer request. */
static u32 control(Service *s,Object *o,u32 code,u64 out) {
    if (shutdown_at) return SHUTTING_DOWN;
    unsigned right=code==CONTROL_STOP?STOP:code==2 || code==3?PAUSE:code==4?INTERROGATE:code>=128 && code<=255?CUSTOM:0;
    if (!right) return BAD_CONTROL;
    if (!(o->flags&right) || !permitted(SERVICE_CONTROL)) return ACCESS_DENIED;
    if (!s->pid || s->status.state==STOPPED) return INACTIVE;
    if (!s->attached || s->status.state==STOP_PENDING || (s->status.state==START_PENDING && code!=4)) return BUSY;
    if ((code==CONTROL_STOP && !(s->status.accepted&ACCEPT_STOP)) || (right==PAUSE && !(s->status.accepted&2))) return BAD_CONTROL;
    if (s->controller) return BUSY;
    if (!vm_check(current->vm,out,7*sizeof(u32),RW)) return INVALID_PARAMETER;
    s->controller=current; s->deadline=ticks+30*HZ;
    s->control=code; s->sequence++; s->delivered=false;
    current->wait_out=out; current->state=WAIT_SERVICE;
    return 0;
}
static u32 dispatch(Service *s,u32 op,u64 input,u64 out) {
    if (op==SF_SCM_ATTACH) {
        if (s->attached) return ALREADY_RUNNING;
        if (!copyout(out,&s->args,sizeof(s->args))) return INVALID_PARAMETER;
        s->attached=true;
        if (s->starter) { task_wake(s->starter,0); s->starter=NULL; }
        return 0;
    }
    if (!s->attached) return NOT_CONNECTED;
    if (op==SF_SCM_REPORT) {
        SfServiceStatus next={0};
        if (!copyin(&next,input,7*sizeof(u32)) || next.type!=OWN_PROCESS || !next.state || next.state>PAUSED ||
            s->stopping) return INVALID_PARAMETER;
        next.pid=s->pid;
        if (next.state==STOPPED) {
            /* Do not advertise a restartable service until its handles close. */
            s->stopping=true; next.state=STOP_PENDING; s->transition=ticks+30*HZ;
        } else if (next.state==START_PENDING || next.state==STOP_PENDING) {
            if (next.state!=s->status.state || next.checkpoint>s->status.checkpoint) s->transition=ticks+30*HZ;
        } else s->transition=0;
        s->status=next; return 0;
    }
    if (op==SF_SCM_RECEIVE) {
        if ((!s->controller && !s->shutdown) || s->delivered || ticks>=s->deadline) return INACTIVE;
        u32 pair[]={s->control,s->sequence};
        if (!copyout(out,pair,sizeof(pair))) return INVALID_PARAMETER;
        s->delivered=true; return 0;
    }
    if (op!=SF_SCM_REPLY || (!s->controller && !s->shutdown) || !s->delivered || input!=s->sequence) return INVALID_PARAMETER;
    complete(s,out); return 0;
}
u32 scm_call(u32 op,int fd,u64 input,u64 out) {
    if (op<=SF_SCM_OPEN) return open_service(op,fd,input,out);
    if (op>=SF_SCM_ATTACH) {
        for (unsigned i=0;i<COUNT(services);i++) {
            Service *s=services[i];
            if (s && s->pid==current->pid) return dispatch(s,op,input,out);
        }
        return NOT_CONNECTED;
    }
    Object *o=object(fd,SERVICE_OBJ),*m=object(fd,SCM_OBJ);
    if (op==SF_SCM_CLOSE) {
        if (!o && !m) return INVALID_HANDLE;
        if (current->files->handle_flags[fd]&2) return ACCESS_DENIED;
        return close_fd(fd)?INVALID_HANDLE:0;
    }
    if (op==SF_SCM_ENUM) {
        if (!m) return INVALID_HANDLE;
        if (!(m->flags&ENUMERATE)) return ACCESS_DENIED;
        if (input>=COUNT(services)) return INVALID_PARAMETER;
        Service *s=services[input];
        if (!s || s->deleted) return NO_SERVICE;
        SfServiceEntry entry={.status=s->status};
        strcopy(entry.name,sizeof(entry.name),s->config.name);
        strcopy(entry.display,sizeof(entry.display),s->config.display);
        return copyout(out,&entry,sizeof(entry))?0:INVALID_PARAMETER;
    }
    if (!o) return INVALID_HANDLE;
    Service *s=services[o->id];
    switch (op) {
    case SF_SCM_CHANGE: return change(s,o,input);
    case SF_SCM_CONFIG:
        if (!(o->flags&QUERY_CONFIG)) return ACCESS_DENIED;
        return copyout(out,&s->config,sizeof(s->config))?0:INVALID_PARAMETER;
    case SF_SCM_QUERY:
        if (!(o->flags&QUERY_STATUS)) return ACCESS_DENIED;
        return copyout(out,&s->status,sizeof(s->status))?0:INVALID_PARAMETER;
    case SF_SCM_DELETE: {
        if (!(o->flags&DELETE) || !permitted(SERVICE_CONTROL) || !permitted(REGISTRY_WRITE)) return ACCESS_DENIED;
        if (s->deleted) return DELETED;
        s->deleted=true;
        u32 rc=save();
        if (rc) s->deleted=false;
        return rc;
    }
    case SF_SCM_START: return (o->flags&START)?launch(s,input,false):ACCESS_DENIED;
    case SF_SCM_CONTROL: return control(s,o,input,out);
    default: return INVALID_PARAMETER;
    }
}
