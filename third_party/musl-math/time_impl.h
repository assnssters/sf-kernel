#pragma once
struct tm { int tm_sec,tm_min,tm_hour,tm_mday,tm_mon,tm_year,tm_wday,tm_yday,tm_isdst; };
long long __year_to_secs(long long,int *);
int __month_to_secs(int,int);
long long __tm_to_secs(const struct tm *);
int __secs_to_tm(long long,struct tm *);
