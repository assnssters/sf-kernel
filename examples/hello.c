#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int main(int argc, char **argv) {
    if (argc < 1 || !argv || !argv[0]) return 1;
    char *message = malloc(64);
    if (!message) return 2;
#ifdef _WIN32
    strcpy(message, "Hello from a MinGW main() on SF");
#else
    strcpy(message, "Hello from a Linux main() on SF");
#endif
    puts(message);
    free(message);
    return 0;
}
