/* No wave input endpoint has been attached to the virtual sound device. */
#include <stdint.h>
#define EXPORT __declspec(dllexport)
EXPORT unsigned waveInGetNumDevs(void) { return 0; }
EXPORT unsigned waveInOpen(void **out,unsigned id,void *fmt,uintptr_t cb,uintptr_t arg,unsigned flags) {
    (void)out; (void)id; (void)fmt; (void)cb; (void)arg; (void)flags;
    return 6; /* MMSYSERR_NODRIVER */
}
EXPORT unsigned waveInClose(void *h) { (void)h; return 5; }
EXPORT unsigned waveInStart(void *h) { return waveInClose(h); }
EXPORT unsigned waveInReset(void *h) { return waveInClose(h); }
EXPORT unsigned waveInAddBuffer(void *h,void *p,unsigned n) { (void)p; (void)n; return waveInClose(h); }
EXPORT unsigned waveInPrepareHeader(void *h,void *p,unsigned n) { return waveInAddBuffer(h,p,n); }
EXPORT unsigned waveInUnprepareHeader(void *h,void *p,unsigned n) { return waveInAddBuffer(h,p,n); }
