/* Shells block SIGCHLD while updating their job table, then atomically
 * unblock it in sigsuspend. Exercise both orders with musl and glibc. */
static volatile sig_atomic_t child_pid,child_code,child_result;

static void child_handler(int sig,siginfo_t *info,void *context) {
    (void)context;
    if (sig!=SIGCHLD || info->si_signo!=SIGCHLD) return;
    child_pid=info->si_pid;
    child_code=info->si_code;
    child_result=info->si_status;
}

static void child_signal_check(void) {
    struct sigaction action={.sa_sigaction=child_handler,.sa_flags=SA_SIGINFO},old;
    sigset_t block,previous,mask;
    sigemptyset(&block);
    sigaddset(&block,SIGCHLD);
    CHECK(!sigaction(SIGCHLD,&action,&old) && !sigprocmask(SIG_BLOCK,&block,&previous));
    int pid=fork(),status;
    CHECK(pid>=0);
    if (!pid) _exit(37);
    CHECK(waitpid(pid,&status,0)==pid && WIFEXITED(status) && WEXITSTATUS(status)==37);
    CHECK(!child_pid && !sigpending(&mask) && sigismember(&mask,SIGCHLD));
    CHECK(sigsuspend(&previous)==-1 && errno==EINTR);
    CHECK(child_pid==pid && child_code==CLD_EXITED && child_result==37);
    CHECK(!sigprocmask(SIG_BLOCK,NULL,&mask) && sigismember(&mask,SIGCHLD));

    child_pid=0;
    pid=fork();
    CHECK(pid>=0);
    if (!pid) {
        usleep(30000);
        kill(getpid(),SIGTERM);
        _exit(1);
    }
    CHECK(sigsuspend(&previous)==-1 && errno==EINTR);
    CHECK(child_pid==pid && child_code==CLD_KILLED && child_result==SIGTERM);
    CHECK(waitpid(pid,&status,WNOHANG)==pid && WIFSIGNALED(status) && WTERMSIG(status)==SIGTERM);
    CHECK(!sigpending(&mask) && !sigismember(&mask,SIGCHLD));
    CHECK(!sigaction(SIGCHLD,&old,NULL) && !sigprocmask(SIG_SETMASK,&previous,NULL));
    puts("[pass] SIGCHLD before and during sigsuspend, waitpid and mask restoration");
}
