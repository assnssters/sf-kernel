#include "win.h"
#include "../third_party/musl-math/time_impl.h"

/* UTC, the Gregorian calendar and the invariant and US English locales. */
EXPORT BOOL WINAPI FileTimeToSystemTime(const FILETIME *ft,LPSYSTEMTIME st) {
    struct tm t;
    if (!ft || !st || (ft->dwHighDateTime>>31)) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    ULONGLONG ticks=((ULONGLONG)ft->dwHighDateTime<<32)|ft->dwLowDateTime;
    if (__secs_to_tm((LONGLONG)(ticks/10000000)-11644473600ll,&t)) return FALSE;
    *st=(SYSTEMTIME){t.tm_year+1900,t.tm_mon+1,t.tm_wday,t.tm_mday,t.tm_hour,t.tm_min,t.tm_sec,ticks/10000%1000};
    return TRUE;
}
EXPORT BOOL WINAPI SystemTimeToFileTime(const SYSTEMTIME *s,LPFILETIME ft) {
    if (!s || !ft || s->wYear<1601 || s->wYear>30827 || !s->wMonth || s->wMonth>12 ||
        !s->wDay || s->wDay>31 || s->wHour>=24 || s->wMinute>=60 || s->wSecond>=60 || s->wMilliseconds>=1000) {
        SetLastError(ERROR_INVALID_PARAMETER); return FALSE;
    }
    struct tm t={.tm_year=s->wYear-1900,.tm_mon=s->wMonth-1,.tm_mday=s->wDay,
        .tm_hour=s->wHour,.tm_min=s->wMinute,.tm_sec=s->wSecond};
    LONGLONG sec=__tm_to_secs(&t);
    if (__secs_to_tm(sec,&t) || t.tm_mday!=s->wDay) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    ULONGLONG ticks=(sec+11644473600ll)*10000000ull+s->wMilliseconds*10000;
    *ft=(FILETIME){(DWORD)ticks,ticks>>32}; return TRUE;
}
EXPORT void WINAPI GetSystemTime(LPSYSTEMTIME out) {
    FILETIME ft; GetSystemTimeAsFileTime(&ft); FileTimeToSystemTime(&ft,out);
}
EXPORT void WINAPI GetLocalTime(LPSYSTEMTIME out) { GetSystemTime(out); }
EXPORT BOOL WINAPI SystemTimeToTzSpecificLocalTime(const TIME_ZONE_INFORMATION *zone,const SYSTEMTIME *s,LPSYSTEMTIME out) {
    FILETIME ft;
    if (!SystemTimeToFileTime(s,&ft)) return FALSE;
    if (zone) {
        if (zone->DaylightDate.wMonth) { SetLastError(ERROR_NOT_SUPPORTED); return FALSE; }
        ULONGLONG t=(((ULONGLONG)ft.dwHighDateTime<<32)|ft.dwLowDateTime)-(LONGLONG)zone->Bias*600000000;
        ft=(FILETIME){(DWORD)t,t>>32};
    }
    return FileTimeToSystemTime(&ft,out);
}
EXPORT LCID WINAPI GetUserDefaultLCID(void) { return 0x409; }
EXPORT BOOL WINAPI IsValidLocale(LCID id,DWORD flags) {
    (void)flags;
    return id==0x409 || id==LOCALE_INVARIANT || id==LOCALE_SYSTEM_DEFAULT || id==LOCALE_USER_DEFAULT;
}
EXPORT BOOL WINAPI EnumSystemLocalesW(LOCALE_ENUMPROCW fn,DWORD flags) {
    (void)flags;
    WCHAR en[]=L"00000409";
    if (!fn) return FALSE;
    fn(en); return TRUE;
}
static int wlen(LPCWSTR s) { int n=0; while (s[n]) n++; return n; }
EXPORT int WINAPI lstrlenA(LPCSTR s) {
    int n=0;
    if (s) while (s[n]) n++;
    return n;
}
EXPORT int WINAPI lstrlenW(LPCWSTR s) { return s?wlen(s):0; }
EXPORT LPWSTR WINAPI lstrcpyW(LPWSTR out,LPCWSTR in) {
    if (!out || !in) return NULL;
    LPWSTR dst=out;
    while ((*dst++=*in++)) {}
    return out;
}
EXPORT LPWSTR WINAPI lstrcatW(LPWSTR out,LPCWSTR in) {
    return out && lstrcpyW(out+wlen(out),in)?out:NULL;
}
static int put(LPCWSTR s,LPWSTR buf,int size) {
    int n=wlen(s)+1;
    if (!size) return n;
    if (!buf || size<n) { SetLastError(ERROR_INSUFFICIENT_BUFFER); return 0; }
    for (int i=0;i<n;i++) buf[i]=s[i];
    return n;
}
EXPORT int WINAPI GetLocaleInfoW(LCID id,LCTYPE type,LPWSTR out,int size) {
    if (!IsValidLocale(id,0)) { SetLastError(ERROR_INVALID_PARAMETER); return 0; }
    const WCHAR *s;
    switch (type&0xffff) {
    case LOCALE_SNAME: s=id==LOCALE_INVARIANT?L"":L"en-US"; break;
    case LOCALE_ILANGUAGE: s=id==LOCALE_INVARIANT?L"007f":L"0409"; break;
    case LOCALE_SLANGUAGE: s=L"English (United States)"; break;
    case LOCALE_SENGLANGUAGE: s=L"English"; break;
    case LOCALE_SENGCOUNTRY: case LOCALE_SCOUNTRY: s=L"United States"; break;
    case LOCALE_SABBREVLANGNAME: s=L"ENU"; break;
    case LOCALE_SABBREVCTRYNAME: s=L"USA"; break;
    case LOCALE_SISO639LANGNAME: s=L"en"; break;
    case LOCALE_SISO3166CTRYNAME: s=L"US"; break;
    case LOCALE_IDEFAULTANSICODEPAGE: s=L"1252"; break;
    case LOCALE_IDEFAULTCODEPAGE: s=L"65001"; break;
    case LOCALE_SDECIMAL: case LOCALE_SMONDECIMALSEP: s=L"."; break;
    case LOCALE_STHOUSAND: case LOCALE_SMONTHOUSANDSEP: case LOCALE_SLIST: s=L","; break;
    case LOCALE_SGROUPING: case LOCALE_SMONGROUPING: s=L"3;0"; break;
    case LOCALE_SCURRENCY: s=L"$"; break;
    case LOCALE_SINTLSYMBOL: s=L"USD"; break;
    case LOCALE_SNEGATIVESIGN: s=L"-"; break;
    case LOCALE_SPOSITIVESIGN: s=L""; break;
    case LOCALE_SDATE: s=L"/"; break;
    case LOCALE_STIME: s=L":"; break;
    case LOCALE_SSHORTDATE: s=L"M/d/yyyy"; break;
    case LOCALE_SLONGDATE: s=L"dddd, MMMM d, yyyy"; break;
    case LOCALE_STIMEFORMAT: s=L"h:mm:ss tt"; break;
    case LOCALE_S1159: s=L"AM"; break;
    case LOCALE_S2359: s=L"PM"; break;
    case LOCALE_ITIME: case LOCALE_IDATE: case LOCALE_ICURRENCY: s=L"0"; break;
    case LOCALE_ICOUNTRY: case LOCALE_ILZERO: s=L"1"; break;
    case LOCALE_ICURRDIGITS: case LOCALE_IDIGITS: s=L"2"; break;
    default: SetLastError(ERROR_INVALID_FLAGS); return 0;
    }
    if (type&LOCALE_RETURN_NUMBER) {
        if (size && (!out || size<2)) { SetLastError(ERROR_INSUFFICIENT_BUFFER); return 0; }
        DWORD v=0;
        if ((type&0xffff)==LOCALE_ILANGUAGE) v=id==LOCALE_INVARIANT?LOCALE_INVARIANT:0x409;
        else while (*s) {
            if (*s<'0' || *s>'9') { SetLastError(ERROR_INVALID_FLAGS); return 0; }
            v=v*10+*s++-'0';
        }
        if (size) { out[0]=v; out[1]=v>>16; }
        return 2;
    }
    return put(s,out,size);
}
static WCHAR lower(WCHAR c) {
    return (c>='A' && c<='Z') || (c>=192 && c<=222 && c!=215)?c+32:c;
}
static WCHAR upper(WCHAR c) {
    return (c>='a' && c<='z') || (c>=224 && c<=254 && c!=247)?c-32:c;
}
EXPORT int WINAPI CompareStringW(LCID id,DWORD flags,LPCWSTR a,int na,LPCWSTR b,int nb) {
    if (!a || !b || !IsValidLocale(id,0)) { SetLastError(ERROR_INVALID_PARAMETER); return 0; }
    if (na<0) na=wlen(a);
    if (nb<0) nb=wlen(b);
    for (int i=0;i<na && i<nb;i++) {
        WCHAR x=a[i],y=b[i];
        if (flags&NORM_IGNORECASE) { x=lower(x); y=lower(y); }
        if (x!=y) return x<y?CSTR_LESS_THAN:CSTR_GREATER_THAN;
    }
    return na==nb?CSTR_EQUAL:na<nb?CSTR_LESS_THAN:CSTR_GREATER_THAN;
}
EXPORT int WINAPI CompareStringOrdinal(LPCWSTR a,int na,LPCWSTR b,int nb,BOOL fold) {
    return CompareStringW(LOCALE_INVARIANT,fold?NORM_IGNORECASE:0,a,na,b,nb);
}
EXPORT int WINAPI LCMapStringW(LCID id,DWORD flags,LPCWSTR src,int n,LPWSTR dst,int cap) {
    if (!src || !n || !IsValidLocale(id,0)) { SetLastError(ERROR_INVALID_PARAMETER); return 0; }
    if (flags!=LCMAP_UPPERCASE && flags!=LCMAP_LOWERCASE) { SetLastError(ERROR_INVALID_FLAGS); return 0; }
    if (n<0) n=wlen(src)+1;
    if (!cap) return n;
    if (cap<n || !dst) { SetLastError(ERROR_INSUFFICIENT_BUFFER); return 0; }
    for (int i=0;i<n;i++) dst[i]=flags==LCMAP_UPPERCASE?upper(src[i]):lower(src[i]);
    return n;
}
EXPORT BOOL WINAPI GetStringTypeW(DWORD type,LPCWSTR src,int n,LPWORD out) {
    if (type!=CT_CTYPE1 || !src || !out || !n) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    if (n<0) n=wlen(src)+1;
    for (int i=0;i<n;i++) {
        WCHAR c=src[i]; WORD bits=C1_DEFINED;
        if (c<32 || (c>=127 && c<160)) bits|=C1_CNTRL;
        if (c==' ' || c=='\t' || c==160) bits|=C1_BLANK;
        if ((bits&C1_BLANK) || (c>=10 && c<=13)) bits|=C1_SPACE;
        if (c>='0' && c<='9') bits|=C1_DIGIT|C1_XDIGIT;
        if (lower(c)>='a' && lower(c)<='f') bits|=C1_XDIGIT;
        if (lower(c)!=c) bits|=C1_UPPER|C1_ALPHA;
        if (upper(c)!=c) bits|=C1_LOWER|C1_ALPHA;
        if (bits==C1_DEFINED && c<128) bits|=C1_PUNCT;
        out[i]=bits;
    }
    return TRUE;
}
static int format_time(LCID id,const SYSTEMTIME *s,LPCWSTR fmt,LPWSTR out,int size,BOOL date) {
    static const WCHAR *days[]={L"Sunday",L"Monday",L"Tuesday",L"Wednesday",L"Thursday",L"Friday",L"Saturday"};
    static const WCHAR *months[]={L"January",L"February",L"March",L"April",L"May",L"June",L"July",L"August",L"September",L"October",L"November",L"December"};
    if (!IsValidLocale(id,0)) return 0;
    SYSTEMTIME tmp;
    if (!s) { GetLocalTime(&tmp); s=&tmp; }
    if (date) {
        SYSTEMTIME d={.wYear=s->wYear,.wMonth=s->wMonth,.wDay=s->wDay}; FILETIME ft;
        if (!SystemTimeToFileTime(&d,&ft) || !FileTimeToSystemTime(&ft,&tmp)) return 0;
        s=&tmp;
    }
    WCHAR text[256]; int n=0; BOOL quoted=FALSE;
    while (*fmt && n<240) {
        WCHAR c=*fmt++;
        if (c=='\'') { quoted=!quoted; continue; }
        if (quoted) { text[n++]=c; continue; }
        int k=1; while (*fmt==c) { fmt++; k++; }
        int v=-1; const WCHAR *word=NULL;
        if (date && c=='d') { if (k>2) word=days[s->wDayOfWeek]; else v=s->wDay; }
        else if (date && c=='M') { if (k>2) word=months[s->wMonth-1]; else v=s->wMonth; }
        else if (date && c=='y') v=k<3?s->wYear%100:s->wYear;
        else if (!date && c=='H') v=s->wHour;
        else if (!date && c=='h') v=s->wHour%12?s->wHour%12:12;
        else if (!date && c=='m') v=s->wMinute;
        else if (!date && c=='s') v=s->wSecond;
        else if (!date && c=='t') word=s->wHour>=12?L"PM":L"AM";
        if (word) {
            int len=k==3?3:k==1?1:wlen(word);
            for (int j=0;j<len;j++) text[n++]=word[j];
        } else if (v>=0) {
            WCHAR digits[8]; int i=0;
            do { digits[i++]='0'+v%10; v/=10; } while (v || (i<k && i<5));
            while (i) text[n++]=digits[--i];
        } else while (k-- && n<240) text[n++]=c;
    }
    if (*fmt || n>=240) { SetLastError(ERROR_INSUFFICIENT_BUFFER); return 0; }
    text[n]=0; return put(text,out,size);
}
EXPORT int WINAPI GetDateFormatW(LCID id,DWORD flags,const SYSTEMTIME *s,LPCWSTR fmt,LPWSTR out,int size) {
    if (!fmt) fmt=flags&DATE_LONGDATE?L"dddd, MMMM d, yyyy":L"M/d/yyyy";
    return format_time(id,s,fmt,out,size,TRUE);
}
EXPORT int WINAPI GetTimeFormatW(LCID id,DWORD flags,const SYSTEMTIME *s,LPCWSTR fmt,LPWSTR out,int size) {
    if (!fmt) fmt=flags&TIME_FORCE24HOURFORMAT?L"HH:mm:ss":L"h:mm:ss tt";
    return format_time(id,s,fmt,out,size,FALSE);
}
EXPORT DWORD WINAPI FormatMessageW(DWORD flags,LPCVOID src,DWORD id,DWORD lang,LPWSTR dst,DWORD size,va_list *args) {
    (void)lang; (void)args;
    LPCWSTR msg=NULL;
    if (flags&FORMAT_MESSAGE_FROM_STRING) msg=src;
    else if (flags&FORMAT_MESSAGE_FROM_SYSTEM) switch (id) {
    case 0: msg=L"The operation completed successfully.\r\n"; break;
    case ERROR_FILE_NOT_FOUND: msg=L"The system cannot find the file specified.\r\n"; break;
    case ERROR_PATH_NOT_FOUND: msg=L"The system cannot find the path specified.\r\n"; break;
    case ERROR_ACCESS_DENIED: msg=L"Access is denied.\r\n"; break;
    case ERROR_INVALID_HANDLE: msg=L"The handle is invalid.\r\n"; break;
    case ERROR_LOCK_VIOLATION: msg=L"The file range is locked.\r\n"; break;
    case ERROR_NO_MORE_FILES: msg=L"There are no more files.\r\n"; break;
    case ERROR_NOT_SUPPORTED: msg=L"The request is not supported.\r\n"; break;
    case ERROR_REQUEST_ABORTED: msg=L"The request was aborted.\r\n"; break;
    case ERROR_SHARING_VIOLATION: msg=L"The file is in use by another process.\r\n"; break;
    case ERROR_DIRECTORY: msg=L"The directory name is invalid.\r\n"; break;
    case ERROR_DIR_NOT_EMPTY: msg=L"The directory is not empty.\r\n"; break;
    case ERROR_FILE_EXISTS: msg=L"The file exists.\r\n"; break;
    case ERROR_INVALID_PARAMETER: msg=L"The parameter is incorrect.\r\n"; break;
    case ERROR_HANDLE_EOF: msg=L"Reached the end of the file.\r\n"; break;
    case ERROR_ALREADY_EXISTS: msg=L"Cannot create a file when that file already exists.\r\n"; break;
    case ERROR_INVALID_SERVICE_CONTROL: msg=L"The service does not accept this control.\r\n"; break;
    case ERROR_SERVICE_REQUEST_TIMEOUT: msg=L"The service did not respond in time.\r\n"; break;
    case ERROR_SERVICE_ALREADY_RUNNING: msg=L"The service is already running.\r\n"; break;
    case ERROR_SERVICE_DISABLED: msg=L"The service is disabled.\r\n"; break;
    case ERROR_SERVICE_DOES_NOT_EXIST: msg=L"The specified service is not installed.\r\n"; break;
    case ERROR_SERVICE_CANNOT_ACCEPT_CTRL: msg=L"The service cannot accept controls right now.\r\n"; break;
    case ERROR_SERVICE_NOT_ACTIVE: msg=L"The service is not running.\r\n"; break;
    case ERROR_FAILED_SERVICE_CONTROLLER_CONNECT: msg=L"The process could not connect to the service controller.\r\n"; break;
    case ERROR_PROCESS_ABORTED: msg=L"The process ended unexpectedly.\r\n"; break;
    case ERROR_SERVICE_MARKED_FOR_DELETE: msg=L"The service is marked for deletion.\r\n"; break;
    case ERROR_SERVICE_EXISTS: msg=L"The service already exists.\r\n"; break;
    case WSAEADDRINUSE: msg=L"The socket address is already in use.\r\n"; break;
    case WSAECONNREFUSED: msg=L"The remote computer refused the connection.\r\n"; break;
    case WSAECONNRESET: msg=L"The remote computer reset the connection.\r\n"; break;
    case WSAETIMEDOUT: msg=L"The connection timed out.\r\n"; break;
    case WSAEWOULDBLOCK: msg=L"The socket operation would block.\r\n"; break;
    }
    if (!msg || !dst) { SetLastError(ERROR_MR_MID_NOT_FOUND); return 0; }
    DWORD n=wlen(msg);
    if (flags&FORMAT_MESSAGE_ALLOCATE_BUFFER) {
        if (size<n+1) size=n+1;
        dst=*(WCHAR **)dst=LocalAlloc(LMEM_FIXED,2ull*size);
        if (!dst) return 0;
    }
    if (size<=n) { SetLastError(ERROR_INSUFFICIENT_BUFFER); return 0; }
    for (DWORD i=0;i<=n;i++) dst[i]=msg[i];
    return n;
}
