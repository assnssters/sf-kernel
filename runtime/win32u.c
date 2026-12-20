#include <windows.h>

#define EXPORT __declspec(dllexport)
typedef LRESULT (WINAPI *SF_MESSAGE_CALL)(HWND,UINT,WPARAM,LPARAM);

EXPORT LRESULT WINAPI NtUserMessageCall(HWND window,UINT message,WPARAM w,LPARAM l,
                                        void *result,SF_MESSAGE_CALL callback,BOOL ansi) {
    (void)result; (void)ansi;
    return callback?callback(window,message,w,l):0;
}
