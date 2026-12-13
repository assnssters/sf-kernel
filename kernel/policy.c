#include "kernel.h"

/* The host compiles executable labels into the immutable boot archive. Only
 * an exec can add restrictions. Fork, threads and NT children inherit them. */
typedef struct PACKED { u32 denied; char path[PATH_MAX]; } Rule;
static const Rule *rules;
static unsigned count;
static bool enforcing;
static const char *const names[PERMISSION_COUNT]={"disk-write","network","raw","wx","mount","registry-write",
                                                  "service-control","screen-capture"};

void policy_init(void) {
    Node *file=lookup("/.sfpolicy",false);
    if (!file || file->disk) return;
    CHECK(file->size>4 && (file->size-4)%sizeof(Rule)==0);
    CHECK(!memcmp(file->data,"SF1",3) && file->data[3]<=1);
    enforcing=file->data[3];
    rules=(const void *)(file->data+4);
    count=(file->size-4)/sizeof(Rule);
    for (unsigned i=0;i<count;i++) CHECK(!rules[i].path[PATH_MAX-1]);
    logstr(enforcing?"[policy] enforcing\n":"[policy] audit\n");
}
unsigned policy_exec(const char *path) {
    unsigned denied=current->denied;
    for (unsigned i=0;i<count;i++) {
        if (equal(rules[i].path,"*") || equal(rules[i].path,path)) denied|=rules[i].denied;
    }
    return denied;
}
bool permitted_for(const Task *t,enum Permission p) {
    if (!t || !(t->denied&(1u<<p))) return true;
    logstr(enforcing?"[policy] denied ":"[policy] audit "); logstr(names[p]);
    logstr(" pid="); number(t->pid); putc(' '); logstr(t->name); putc('\n');
    return !enforcing;
}
bool permitted(enum Permission p) { return permitted_for(current,p); }
bool policy_memory(u64 flags) {
    return !(flags&RW) || (flags&NX) || permitted(WRITE_EXEC);
}
