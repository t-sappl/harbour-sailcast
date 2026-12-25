/* SPDX-License-Identifier: GPL-3.0-or-later */
/* (477) Built with C++17 (GCC 13, glibc 2.38) TagLib calls the C23 versions of these functions, and
 * the program would no longer start on an older Sailfish OS. Here they lead to the old ones, which
 * do the same except for the prefix "0b". Must be plain C without _GNU_SOURCE: there wcstol is the
 * old symbol. */
#include <wchar.h>

#if defined(__GLIBC_USE_C2X_STRTOL) && __GLIBC_USE_C2X_STRTOL
#error "wcstol is redirected: these functions would call themselves"
#endif
#if defined(__GLIBC_USE_C23_STRTOL) && __GLIBC_USE_C23_STRTOL
#error "wcstol is redirected: these functions would call themselves"
#endif

long __isoc23_wcstol(const wchar_t *text, wchar_t **end, int base) { return wcstol(text, end, base); }
long long __isoc23_wcstoll(const wchar_t *text, wchar_t **end, int base) { return wcstoll(text, end, base); }
unsigned long long __isoc23_wcstoull(const wchar_t *text, wchar_t **end, int base) { return wcstoull(text, end, base); }
