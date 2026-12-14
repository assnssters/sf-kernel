#pragma once

/* In-place inverse of the PE loader's quoting. The write cursor never
 * overtakes the read cursor. Reserve one extra pointer for the sentinel. */
static inline int win_split(char *src,char **argv,unsigned capacity) {
    char *dst=src;
    unsigned n=0;
    while (*src) {
        while (*src==' ' || *src=='\t') ++src;
        if (!*src) break;
        if (n==capacity) return 0;
        argv[n++]=dst;
        int quote=0;
        while (*src && (quote || (*src!=' ' && *src!='\t'))) {
            unsigned slashes=0;
            while (*src=='\\') { src++; slashes++; }
            unsigned copy=*src=='"'?slashes/2:slashes;
            while (copy--) *dst++='\\';
            if (*src=='"') {
                src++;
                if (slashes%2) *dst++='"';
                else if (quote && *src=='"') *dst++=*src++;
                else quote=!quote;
            } else if (*src && (quote || (*src!=' ' && *src!='\t'))) *dst++=*src++;
        }
        if (*src) src++;
        *dst++=0;
    }
    argv[n]=0;
    return n;
}
