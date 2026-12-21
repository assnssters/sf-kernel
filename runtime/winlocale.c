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
EXPORT BOOL WINAPI FileTimeToLocalFileTime(const FILETIME *ft,LPFILETIME local) {
    if (!ft || !local) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    *local=*ft; return TRUE;
}
EXPORT int WINAPI LCIDToLocaleName(LCID id,LPWSTR out,int size,DWORD flags) {
    if (flags&~LOCALE_ALLOW_NEUTRAL_NAMES) { SetLastError(ERROR_INVALID_FLAGS); return 0; }
    return GetLocaleInfoW(id,LOCALE_SNAME,out,size);
}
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
EXPORT LCID WINAPI GetThreadLocale(void) {
    LCID id;
    __asm__ volatile("movl %%gs:0x30c,%0":"=r"(id));
    return id?id:GetUserDefaultLCID();
}
EXPORT BOOL WINAPI SetThreadLocale(LCID id) {
    if (!IsValidLocale(id,0)) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    if (id==LOCALE_USER_DEFAULT || id==LOCALE_SYSTEM_DEFAULT) id=GetUserDefaultLCID();
    __asm__ volatile("movl %0,%%gs:0x30c"::"r"(id):"memory");
    return TRUE;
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
EXPORT LPWSTR WINAPI lstrcpynW(LPWSTR out,LPCWSTR in,int count) {
    if (!out || !in || count<0) return NULL;
    int i=0;
    while (i<count-1 && in[i]) { out[i]=in[i]; i++; }
    if (count) out[i]=0;
    return out;
}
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
    case LOCALE_SLANGUAGE: case LOCALE_SENGLISHDISPLAYNAME: s=L"English (United States)"; break;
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
EXPORT int WINAPI GetNumberFormatW(LCID id,DWORD flags,LPCWSTR src,const NUMBERFMTW *fmt,LPWSTR out,int size) {
    static const NUMBERFMTW english={2,1,3,L".",L",",1};
    if (!fmt) fmt=&english;
    if (!IsValidLocale(id,0) || !src || size<0 || !fmt->lpDecimalSep || !fmt->lpThousandSep ||
        fmt->NumDigits>9 || fmt->NegativeOrder>4 || fmt->Grouping>99 || fmt->LeadingZero>1) goto invalid;
    if (flags) { SetLastError(ERROR_INVALID_FLAGS); return 0; }
    BOOL neg=*src=='-';
    if (neg) src++;
    const WCHAR *p=src;
    while (*p>='0' && *p<='9') p++;
    const WCHAR *frac=p;
    if (*p=='.') {
        frac=++p;
        while (*p>='0' && *p<='9') p++;
    }
    if (*p || p==src || (*src=='.' && p==src+1)) goto invalid;
    while (*src=='0') src++;
    unsigned digits=frac-src-(frac>src && frac[-1]=='.'),places=fmt->NumDigits;
    unsigned group=fmt->Grouping,repeat=group%10;
    if (group>=10) group/=10;
    int decimal=wlen(fmt->lpDecimalSep),thousands=wlen(fmt->lpThousandSep);
    if (decimal>4 || thousands>4 || digits>128) goto invalid;
    WCHAR number[140],text[704];
    for (unsigned i=0;i<digits;i++) number[i+1]=src[i];
    for (unsigned i=0;i<places;i++) number[digits+i+1]=i<(unsigned)(p-frac)?frac[i]:'0';
    unsigned start=1;
    if ((unsigned)(p-frac)>places && frac[places]>='5') {
        unsigned i=digits+places;
        while (i && number[i]=='9') number[i--]='0';
        if (i) number[i]++;
        else { number[0]='1'; start=0; digits++; }
    }
    unsigned n=0,order=fmt->NegativeOrder;
    if (neg && order<=2) text[n++]=order?'-':'(';
    if (neg && order==2) text[n++]=' ';
    if (!digits && (fmt->LeadingZero || !places)) text[n++]='0';
    for (unsigned i=digits;i;i--) {
        if (i!=digits && group && (i==group || (repeat && i>group && !((i-group)%repeat)))) {
            lstrcpyW(text+n,fmt->lpThousandSep); n+=thousands;
        }
        text[n++]=number[start++];
    }
    if (places) {
        lstrcpyW(text+n,fmt->lpDecimalSep); n+=decimal;
        while (places--) text[n++]=number[start++];
    }
    if (neg && order==4) text[n++]=' ';
    if (neg && (!order || order>=3)) text[n++]=order?'-':')';
    text[n]=0;
    return put(text,out,size);
invalid:
    SetLastError(ERROR_INVALID_PARAMETER); return 0;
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
EXPORT int WINAPI CompareStringA(LCID id,DWORD flags,LPCSTR a,int na,LPCSTR b,int nb) {
    if (!a || !b) { SetLastError(ERROR_INVALID_PARAMETER); return 0; }
    if (na<0) na=lstrlenA(a);
    if (nb<0) nb=lstrlenA(b);
    WCHAR local[256];
    SIZE_T len=(SIZE_T)na+nb;
    WCHAR *w=len<=256?local:HeapAlloc(GetProcessHeap(),0,len*sizeof(*w));
    if (!w) return 0;
    int la=na?MultiByteToWideChar(CP_ACP,0,a,na,w,na):0;
    int lb=nb?MultiByteToWideChar(CP_ACP,0,b,nb,w+na,nb):0;
    int result=(na && !la) || (nb && !lb)?0:CompareStringW(id,flags,w,la,w+na,lb);
    if (w!=local) HeapFree(GetProcessHeap(),0,w);
    return result;
}
EXPORT int WINAPI CompareStringOrdinal(LPCWSTR a,int na,LPCWSTR b,int nb,BOOL fold) {
    return CompareStringW(LOCALE_INVARIANT,fold?NORM_IGNORECASE:0,a,na,b,nb);
}
EXPORT int WINAPI lstrcmpW(LPCWSTR a,LPCWSTR b) { return CompareStringOrdinal(a,-1,b,-1,FALSE)-CSTR_EQUAL; }
EXPORT int WINAPI lstrcmpiW(LPCWSTR a,LPCWSTR b) { return CompareStringOrdinal(a,-1,b,-1,TRUE)-CSTR_EQUAL; }
EXPORT LPWSTR WINAPI StrStrIW(LPCWSTR s,LPCWSTR pattern) {
    if (!s || !pattern || !*pattern) return NULL;
    for (;*s;s++) {
        int n=0;
        while (pattern[n] && lower(s[n])==lower(pattern[n])) n++;
        if (!pattern[n]) return (LPWSTR)s;
    }
    return NULL;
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
/* x64 va_list is an array of pointer-sized slots. Inserts may be repeated or
 * out of order, so neither pass advances the caller's argument list. */
static int message_text(LPCWSTR s,const ULONG_PTR *slots,WCHAR *out,unsigned cap) {
    unsigned used=0;
    while (*s) {
        WCHAR buf[256],c=*s++;
        const WCHAR *part=buf;
        unsigned n=1,width=0;
        WCHAR fill=' ';
        BOOL left=FALSE;
        buf[0]=c;
        if (c=='%' && *s) {
            c=*s++;
            if (c=='0') break;
            if (c>='1' && c<='9') {
                if (!slots) return -1;
                unsigned index=c-'0';
                if (*s>='0' && *s<='9') index=index*10+*s++-'0';
                ULONG_PTR arg=slots[index-1];
                WCHAR type='s';
                if (*s=='!') {
                    s++;
                    while (*s=='-' || *s=='0') { if (*s=='-') left=TRUE; else fill='0'; s++; }
                    if (*s=='*') {
                        int value=(int)arg;
                        if (value<0) { left=TRUE; width=0u-(unsigned)value; }
                        else width=value;
                        arg=slots[index]; s++;
                        if (width>32767) return -1;
                    }
                    while (*s>='0' && *s<='9') {
                        if (width>32767/10) return -1;
                        width=width*10+*s++-'0';
                    }
                    if (*s=='l' || *s=='h') s++;
                    if (!*s || s[1]!='!') return -1;
                    type=*s; s+=2;
                }
                if (type=='s') {
                    part=arg?(LPCWSTR)arg:L"(null)";
                    n=wlen(part);
                } else if (type=='S') {
                    if (!arg) { part=L"(null)"; n=6; }
                    else {
                        n=MultiByteToWideChar(CP_ACP,0,(LPCSTR)arg,-1,buf,sizeof(buf)/sizeof(*buf));
                        if (!n) return -1;
                        n--;
                    }
                } else if (type=='c') buf[0]=arg;
                else {
                    if (type!='d' && type!='i' && type!='u' && type!='x' && type!='X') return -1;
                    unsigned base=type=='x' || type=='X'?16:10;
                    BOOL neg=(type=='d' || type=='i') && (int)arg<0;
                    unsigned value=neg?0u-(unsigned)arg:(unsigned)arg;
                    n=0;
                    do {
                        unsigned d=value%base;
                        buf[(sizeof(buf)/sizeof(*buf))-1-n++]=d<10?'0'+d:(type=='X'?'A':'a')+d-10;
                        value/=base;
                    } while (value);
                    if (neg) buf[(sizeof(buf)/sizeof(*buf))-1-n++]='-';
                    part=buf+(sizeof(buf)/sizeof(*buf))-n;
                }
                if (width>n) width-=n; else width=0;
            } else if (c=='n') { part=L"\r\n"; n=2; }
            else buf[0]=c=='r'?'\r':c=='t'?'\t':c;
        }
        if (n>cap-used || width>cap-used-n) return -1;
        if (!left) {
            if (fill=='0' && n && *part=='-') {
                if (out) out[used]='-';
                used++; part++; n--;
            }
            if (out) for (unsigned i=0;i<width;i++) out[used+i]=fill;
            used+=width;
        }
        if (out) for (unsigned i=0;i<n;i++) out[used+i]=part[i];
        used+=n;
        if (out && left) for (unsigned i=0;i<width;i++) out[used+i]=' ';
        used+=left?width:0;
    }
    if (out) out[used]=0;
    return used;
}
EXPORT DWORD WINAPI FormatMessageW(DWORD flags,LPCVOID src,DWORD id,DWORD lang,LPWSTR dst,DWORD size,va_list *args) {
    (void)lang;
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
    if (!dst) { SetLastError(ERROR_INVALID_PARAMETER); return 0; }
    LPWSTR *allocated=flags&FORMAT_MESSAGE_ALLOCATE_BUFFER?(LPWSTR *)dst:NULL;
    if (allocated) *allocated=NULL;
    if (!msg) { SetLastError(ERROR_MR_MID_NOT_FOUND); return 0; }
    BOOL literal=(flags&FORMAT_MESSAGE_IGNORE_INSERTS)!=0;
    const ULONG_PTR *slots=literal || !args?NULL:flags&FORMAT_MESSAGE_ARGUMENT_ARRAY?
                           (const ULONG_PTR *)args:(const ULONG_PTR *)*args;
    int len=literal?wlen(msg):message_text(msg,slots,NULL,32767);
    if (len<0 || len>32767) { SetLastError(ERROR_INVALID_PARAMETER); return 0; }
    if (!len) { SetLastError(ERROR_NO_WORK_DONE); return 0; }
    DWORD n=len;
    if (allocated) {
        if (size<n+1) size=n+1;
        dst=LocalAlloc(LMEM_FIXED,2ull*size);
        if (!dst) return 0;
    }
    if (size<=n) { SetLastError(ERROR_INSUFFICIENT_BUFFER); return 0; }
    if (literal) { for (DWORD i=0;i<=n;i++) dst[i]=msg[i]; }
    else if (message_text(msg,slots,dst,n)!=len) {
        if (allocated) LocalFree(dst);
        SetLastError(ERROR_INVALID_PARAMETER); return 0;
    }
    if (allocated) *allocated=dst;
    return n;
}
EXPORT DWORD WINAPI FormatMessageA(DWORD flags,LPCVOID src,DWORD id,DWORD lang,LPSTR dst,DWORD size,va_list *args) {
    WCHAR text[1024];
    LPWSTR wide=dst&&(flags&FORMAT_MESSAGE_ALLOCATE_BUFFER)?NULL:text;
    DWORD cap=wide?sizeof(text)/sizeof(*text):size;
    DWORD n=FormatMessageW(flags,src,id,lang,wide,cap,args);
    if (!n) return 0;
    if (flags&FORMAT_MESSAGE_ALLOCATE_BUFFER) {
        int bytes=WideCharToMultiByte(CP_ACP,0,wide,n,NULL,0,NULL,NULL);
        char *out=bytes?LocalAlloc(LMEM_FIXED,bytes+1):NULL;
        if (!out || !WideCharToMultiByte(CP_ACP,0,wide,n,out,bytes,NULL,NULL)) {
            if (out) LocalFree(out);
            LocalFree(wide);
            SetLastError(ERROR_NOT_ENOUGH_MEMORY); return 0;
        }
        out[bytes]=0;
        LocalFree(wide);
        *(LPSTR *)dst=out;
        return bytes;
    }
    int bytes=WideCharToMultiByte(CP_ACP,0,wide,n,dst,size-1,NULL,NULL);
    if (!bytes) { SetLastError(ERROR_INSUFFICIENT_BUFFER); return 0; }
    dst[bytes]=0;
    return bytes;
}
EXPORT LANGID WINAPI GetUserDefaultLangID(void) { return 0x409; }
EXPORT LANGID WINAPI GetSystemDefaultLangID(void) { return 0x409; }
EXPORT BOOL WINAPI GetCPInfoExW(UINT cp,DWORD flags,LPCPINFOEXW info) {
    (void)flags;
    CPINFO starter;
    if (!info || !GetCPInfo(cp,&starter)) {
        if (!info) SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    if (cp==CP_OEMCP) cp=GetOEMCP();
    if (cp==CP_ACP || cp==CP_THREAD_ACP) cp=GetACP();
    *info=(CPINFOEXW){0};
    info->CodePage=cp;
    info->MaxCharSize=starter.MaxCharSize;
    for (unsigned i=0;i<sizeof(info->DefaultChar);i++) info->DefaultChar[i]=starter.DefaultChar[i];
    if (cp==CP_UTF8) lstrcpyW(info->CodePageName,L"UTF-8");
    else if (cp==437) lstrcpyW(info->CodePageName,L"OEM United States");
    else if (cp==1252) lstrcpyW(info->CodePageName,L"Western European (Windows)");
    info->UnicodeDefaultChar='?';
    return TRUE;
}
