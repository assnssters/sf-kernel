#include "kernel.h"
#define NANOPRINTF_IMPLEMENTATION
#define NANOPRINTF_USE_FIELD_WIDTH_FORMAT_SPECIFIERS 1
#define NANOPRINTF_USE_PRECISION_FORMAT_SPECIFIERS 1
#define NANOPRINTF_USE_FLOAT_FORMAT_SPECIFIERS 0
#define NANOPRINTF_USE_LARGE_FORMAT_SPECIFIERS 1
#define NANOPRINTF_USE_SMALL_FORMAT_SPECIFIERS 1
#define NANOPRINTF_USE_BINARY_FORMAT_SPECIFIERS 0
#define NANOPRINTF_USE_WRITEBACK_FORMAT_SPECIFIERS 0
#define NANOPRINTF_USE_ALT_FORM_FLAG 1
#include "../third_party/nanoprintf.h"

/* Report the number of bytes stored, so repeated appends stay in bounds. */
size_t kformat(char *buf,size_t size,const char *fmt,...) {
    if (!size) return 0;
    va_list ap;
    va_start(ap,fmt);
    int n=npf_vsnprintf(buf,size,fmt,ap);
    va_end(ap);
    return n<0?0:MIN((size_t)n,size-1);
}
