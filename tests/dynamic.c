#include <stdio.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <sys/auxv.h>
#include <unistd.h>

static _Thread_local int local = 11;
static pthread_mutex_t gate = PTHREAD_MUTEX_INITIALIZER;
static int shared;
static void *thread_main(void *p) {
    if (local != 11 || pthread_mutex_lock(&gate)) return NULL;
    local = 77;
    shared = local;
    pthread_mutex_unlock(&gate);
    return p;
}
int main(int argc, char **argv) {
    if (argc != 2 || strcmp(argv[1],"exec") || !getauxval(AT_BASE) || !getauxval(AT_ENTRY)) return 1;
    char *data = malloc(32768);
    if (!data) return 2;
    snprintf(data,32768,"[pass] dynamic PIE musl pid=%d",getpid());
    puts(data);
    free(data);
    pthread_t worker;
    local = 42;
    if (pthread_mutex_lock(&gate) || pthread_create(&worker,NULL,thread_main,&shared)) return 3;
    usleep(20000);
    if (shared || pthread_mutex_unlock(&gate)) return 4;
    void *result;
    if (pthread_join(worker,&result) || result != &shared || shared != 77 || local != 42) return 5;
    puts("[pass] musl pthread mutex TLS join");
    return 0;
}
