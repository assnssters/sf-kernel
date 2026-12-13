#include <unistd.h>
#include <string.h>
#include <stdlib.h>
#include <sys/utsname.h>

int main(int argc, char **argv) {
    struct utsname u;
    if (argc != 2 || strcmp(argv[1],"exec") || !getenv("ABI") || strcmp(getenv("ABI"),"linux")) return 1;
    if (uname(&u) || strcmp(u.machine,"x86_64") || getppid() != 1) return 2;
    const char text[] = "[pass] Linux ELF execve argv envp musl uname\n";
    write(1,text,sizeof(text)-1);
    return 42;
}
