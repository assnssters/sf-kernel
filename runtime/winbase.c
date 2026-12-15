#include "win.h"

EXPORT void WINAPI GetStartupInfoA(LPSTARTUPINFOA info) {
    *info = (STARTUPINFOA){
        .cb=sizeof(*info), .dwFlags=STARTF_USESTDHANDLES,
        .hStdInput=GetStdHandle(STD_INPUT_HANDLE), .hStdOutput=GetStdHandle(STD_OUTPUT_HANDLE),
        .hStdError=GetStdHandle(STD_ERROR_HANDLE)
    };
}

/* The default Windows ANSI code page in SF is the single-byte CP1252. */
static const WCHAR cp1252[] = {
    0x20ac,0x81,0x201a,0x192,0x201e,0x2026,0x2020,0x2021,
    0x2c6,0x2030,0x160,0x2039,0x152,0x8d,0x17d,0x8f,
    0x90,0x2018,0x2019,0x201c,0x201d,0x2022,0x2013,0x2014,
    0x2dc,0x2122,0x161,0x203a,0x153,0x9d,0x17e,0x178
};
static const WCHAR cp437[] = {
    0x00c7,0x00fc,0x00e9,0x00e2,0x00e4,0x00e0,0x00e5,0x00e7,
    0x00ea,0x00eb,0x00e8,0x00ef,0x00ee,0x00ec,0x00c4,0x00c5,
    0x00c9,0x00e6,0x00c6,0x00f4,0x00f6,0x00f2,0x00fb,0x00f9,
    0x00ff,0x00d6,0x00dc,0x00a2,0x00a3,0x00a5,0x20a7,0x0192,
    0x00e1,0x00ed,0x00f3,0x00fa,0x00f1,0x00d1,0x00aa,0x00ba,
    0x00bf,0x2310,0x00ac,0x00bd,0x00bc,0x00a1,0x00ab,0x00bb,
    0x2591,0x2592,0x2593,0x2502,0x2524,0x2561,0x2562,0x2556,
    0x2555,0x2563,0x2551,0x2557,0x255d,0x255c,0x255b,0x2510,
    0x2514,0x2534,0x252c,0x251c,0x2500,0x253c,0x255e,0x255f,
    0x255a,0x2554,0x2569,0x2566,0x2560,0x2550,0x256c,0x2567,
    0x2568,0x2564,0x2565,0x2559,0x2558,0x2552,0x2553,0x256b,
    0x256a,0x2518,0x250c,0x2588,0x2584,0x258c,0x2590,0x2580,
    0x03b1,0x00df,0x0393,0x03c0,0x03a3,0x03c3,0x00b5,0x03c4,
    0x03a6,0x0398,0x03a9,0x03b4,0x221e,0x03c6,0x03b5,0x2229,
    0x2261,0x00b1,0x2265,0x2264,0x2320,0x2321,0x00f7,0x2248,
    0x00b0,0x2219,0x00b7,0x221a,0x207f,0x00b2,0x25a0,0x00a0
};
static UINT code_page(UINT cp) {
    return cp==CP_OEMCP?GetOEMCP():cp==CP_ACP || cp==CP_THREAD_ACP?GetACP():cp;
}
static BOOL single_byte(UINT cp) { return cp==1252 || cp==437; }
EXPORT BOOL WINAPI IsDBCSLeadByte(BYTE c) { return IsDBCSLeadByteEx(CP_ACP,c); }
EXPORT BOOL WINAPI IsDBCSLeadByteEx(UINT cp, BYTE c) {
    (void)c;
    cp=code_page(cp);
    if (!single_byte(cp) && cp!=CP_UTF8) SetLastError(ERROR_INVALID_PARAMETER);
    return FALSE;
}
EXPORT int WINAPI MultiByteToWideChar(UINT cp, DWORD flags, LPCSTR src, int n, LPWSTR out, int capacity) {
    cp=code_page(cp);
    if ((!single_byte(cp) && cp!=CP_UTF8) || (flags & ~MB_ERR_INVALID_CHARS) || !src || n < -1 || !n ||
        capacity < 0 || (capacity && !out)) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return 0;
    }
    if (n == -1) { n = 0; while (src[n++]) {} }
    if (cp==CP_UTF8) {
        int used=0;
        for (int i=0;i<n;) {
            unsigned c=(BYTE)src[i++];
            if (c>=128) {
                int more=c<194 || c>244?-1:c<224?1:c<240?2:3;
                BOOL ok=more>0 && more<=n-i;
                if (ok) {
                    c&=0x7f>>(more+1);
                    for (int j=0;j<more;j++) {
                        BYTE b=src[i+j];
                        if ((b&192)!=128) { ok=FALSE; break; }
                        c=(c<<6)|(b&63);
                    }
                    if ((more==2 && c<2048) || (more==3 && c<65536) || (c>=0xd800 && c<=0xdfff) || c>0x10ffff) ok=FALSE;
                }
                if (ok) i+=more;
                else if (flags&MB_ERR_INVALID_CHARS) { SetLastError(ERROR_NO_UNICODE_TRANSLATION); return 0; }
                else c=0xfffd;
            }
            if (capacity && used+1+(c>65535)>capacity) { SetLastError(ERROR_INSUFFICIENT_BUFFER); return 0; }
            if (c>65535) {
                c-=65536;
                if (capacity) out[used]=0xd800+(c>>10);
                used++; c=0xdc00+(c&1023);
            }
            if (capacity) out[used]=c;
            used++;
        }
        return used;
    }
    if (!capacity) return n;
    if (capacity < n) { SetLastError(ERROR_INSUFFICIENT_BUFFER); return 0; }
    for (int i = 0; i < n; i++) {
        BYTE c = src[i];
        out[i] = cp==437 && c>=128?cp437[c-128]:c>=128 && c<160?cp1252[c-128]:c;
    }
    return n;
}
EXPORT int WINAPI WideCharToMultiByte(UINT cp, DWORD flags, LPCWSTR src, int n, LPSTR out, int capacity,
                                      LPCSTR replacement, LPBOOL used) {
    cp=code_page(cp);
    if ((cp==CP_UTF8?(flags & ~WC_ERR_INVALID_CHARS) || replacement || used:!single_byte(cp) || (flags & ~WC_NO_BEST_FIT_CHARS)) || !src || n < -1 || !n ||
        capacity < 0 || (capacity && !out)) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return 0;
    }
    if (n == -1) { n = 0; while (src[n++]) {} }
    if (cp==CP_UTF8) {
        int written=0;
        for (int i=0;i<n;i++) {
            unsigned c=src[i];
            if (c>=0xd800 && c<=0xdfff) {
                if (c<0xdc00 && i+1<n && src[i+1]>=0xdc00 && src[i+1]<=0xdfff)
                    c=65536+((c-0xd800)<<10)+(src[++i]-0xdc00);
                else if (flags&WC_ERR_INVALID_CHARS) { SetLastError(ERROR_NO_UNICODE_TRANSLATION); return 0; }
                else c=0xfffd;
            }
            int bytes=c<128?1:c<2048?2:c<65536?3:4;
            if (capacity && written+bytes>capacity) { SetLastError(ERROR_INSUFFICIENT_BUFFER); return 0; }
            if (capacity) {
                for (int j=bytes-1;j>0;j--) { out[written+j]=128+(c&63); c>>=6; }
                out[written]=c|(bytes==1?0:bytes==2?192:bytes==3?224:240);
            }
            written+=bytes;
        }
        return written;
    }
    if (capacity && capacity < n) { SetLastError(ERROR_INSUFFICIENT_BUFFER); return 0; }
    if (used) *used = FALSE;
    for (int i = 0; i < n; i++) {
        WCHAR c = src[i];
        if (cp==437 && c>=128) {
            int j=0;
            while (j<128 && cp437[j]!=c) j++;
            c=j<128?128+j:replacement?(BYTE)*replacement:'?';
            if (used && j==128) *used=TRUE;
        } else if (c >= 256 || (c >= 128 && c < 160)) {
            int j = 0;
            while (j < 32 && cp1252[j] != c) j++;
            c = j < 32 ? 128+j : (replacement ? (BYTE)*replacement : '?');
            if (used && j == 32) *used = TRUE;
        }
        if (capacity) out[i] = c;
    }
    return n;
}
EXPORT LPSTR WINAPI GetCommandLineA(void) {
    static char command[65536];
    if (!*command && !WideCharToMultiByte(CP_UTF8,0,GetCommandLineW(),-1,command,sizeof(command),NULL,NULL))
        return NULL;
    return command;
}
