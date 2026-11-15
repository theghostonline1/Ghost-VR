/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline
 *
 * What the remote server's C++ and OpenSSL want from libc that no module of the
 * payload SDK exports to a title (wineopenxr.prx is linked only against SDK stubs):
 *   - libc++'s locale layer: FreeBSD's *_l functions and its ctype internals.
 *     The server only ever runs in the "C" locale, so each *_l calls the plain
 *     function, newlocale hands out one dummy, and the rune table is ASCII.
 *   - message catalogues (libc++ messages<>): none.
 *   - __assert (assert.h), gmtime_r and dladdr (OpenSSL), recvmmsg/sendmmsg
 *     (OpenSSL's datagram BIO, FreeBSD signatures).
 *   - __cxa_thread_atexit_impl (libc++abi: thread_local destructors): not run,
 *     see below.
 *   - _setjmp/_longjmp (OpenSSL's async jobs, which the server never starts):
 *     the callee-saved registers, stack and return address, x86-64 SysV.
 * __emutls_get_address comes from the SDK's own emutls.o, as prospero-win links it. */
#include <ctype.h>
#include <locale.h>
#include <pthread.h>
#include <runetype.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <wchar.h>
#include <wctype.h>
#include <xlocale.h>

/* ---- locales: everything is "C" ---------------------------------------------- */
static struct { int dummy; } c_locale;

locale_t newlocale(int mask, const char *name, locale_t base)
{
    (void)mask, (void)name, (void)base;
    return (locale_t)&c_locale;
}
int freelocale(locale_t l) { (void)l; return 0; }
struct lconv *localeconv_l(locale_t l) { (void)l; return localeconv(); }

static _RuneLocale ascii_runes;
static int runes_ready;

static void runes_init(void)
{
    if (runes_ready)
        return;
    memcpy(ascii_runes.__magic, "RuneMagi", 8);
    strcpy(ascii_runes.__encoding, "NONE");
    ascii_runes.__invalid_rune = 0xfffd;
    for (int c = 0; c < _CACHED_RUNES; c++) {
        unsigned long t = 0;
        if (c < 128) {
            const int up = c >= 'A' && c <= 'Z', lo = c >= 'a' && c <= 'z', dig = c >= '0' && c <= '9';
            const int sp = c == ' ' || (c >= '\t' && c <= '\r'), cntrl = c < 32 || c == 127;
            const int graph = c > 32 && c < 127, xdig = dig || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
            if (up || lo) t |= _CTYPE_A;
            if (up) t |= _CTYPE_U;
            if (lo) t |= _CTYPE_L;
            if (dig) t |= _CTYPE_D | (unsigned long)(c - '0');
            if (xdig) t |= _CTYPE_X;
            if (sp) t |= _CTYPE_S;
            if (c == ' ' || c == '\t') t |= _CTYPE_B;
            if (cntrl) t |= _CTYPE_C;
            if (graph) t |= _CTYPE_G;
            if (graph || c == ' ') t |= _CTYPE_R;
            if (graph && !up && !lo && !dig) t |= _CTYPE_P;
            if (c >= 32 && c < 127) t |= _CTYPE_SW1;
        }
        ascii_runes.__runetype[c] = t;
        ascii_runes.__maplower[c] = c >= 'A' && c <= 'Z' ? c + 32 : c;
        ascii_runes.__mapupper[c] = c >= 'a' && c <= 'z' ? c - 32 : c;
    }
    runes_ready = 1;
}

_RuneLocale *__runes_for_locale(locale_t l, int *mb_sb_limit)
{
    (void)l;
    runes_init();
    if (mb_sb_limit)
        *mb_sb_limit = 128;
    return &ascii_runes;
}
unsigned long ___runetype_l(__ct_rune_t c, locale_t l) { (void)c, (void)l; return 0; }
__ct_rune_t ___tolower_l(__ct_rune_t c, locale_t l) { (void)l; return c; }
__ct_rune_t ___toupper_l(__ct_rune_t c, locale_t l) { (void)l; return c; }
int ___mb_cur_max_l(locale_t l) { (void)l; return 1; }
/* the same without a locale (<_ctype.h> for the current one) */
const _RuneLocale *__getCurrentRuneLocale(void)
{
    runes_init();
    return &ascii_runes;
}
unsigned long ___runetype(__ct_rune_t c) { (void)c; return 0; }
__ct_rune_t ___tolower(__ct_rune_t c) { return c; }
__ct_rune_t ___toupper(__ct_rune_t c) { return c; }

int strcoll_l(const char *a, const char *b, locale_t l) { (void)l; return strcmp(a, b); }
size_t strxfrm_l(char *d, const char *s, size_t n, locale_t l)
{
    (void)l;
    size_t len = strlen(s);
    if (n) {
        size_t k = len < n - 1 ? len : n - 1;
        memcpy(d, s, k);
        d[k] = 0;
    }
    return len;
}
int wcscoll_l(const wchar_t *a, const wchar_t *b, locale_t l) { (void)l; return wcscmp(a, b); }
size_t wcsxfrm_l(wchar_t *d, const wchar_t *s, size_t n, locale_t l)
{
    (void)l;
    size_t len = wcslen(s);
    if (n) {
        size_t k = len < n - 1 ? len : n - 1;
        wmemcpy(d, s, k);
        d[k] = 0;
    }
    return len;
}
size_t strftime_l(char *s, size_t n, const char *f, const struct tm *t, locale_t l) { (void)l; return strftime(s, n, f, t); }
double strtod_l(const char *s, char **e, locale_t l) { (void)l; return strtod(s, e); }
float strtof_l(const char *s, char **e, locale_t l) { (void)l; return strtof(s, e); }
long double strtold_l(const char *s, char **e, locale_t l) { (void)l; return strtold(s, e); }
long long strtoll_l(const char *s, char **e, int b, locale_t l) { (void)l; return strtoll(s, e, b); }
unsigned long long strtoull_l(const char *s, char **e, int b, locale_t l) { (void)l; return strtoull(s, e, b); }
int snprintf_l(char *s, size_t n, locale_t l, const char *f, ...)
{
    (void)l;
    va_list ap;
    va_start(ap, f);
    int r = vsnprintf(s, n, f, ap);
    va_end(ap);
    return r;
}
int sscanf_l(const char *s, locale_t l, const char *f, ...)
{
    (void)l;
    va_list ap;
    va_start(ap, f);
    int r = vsscanf(s, f, ap);
    va_end(ap);
    return r;
}
int asprintf_l(char **out, locale_t l, const char *f, ...)
{
    (void)l;
    va_list ap, ap2;
    va_start(ap, f);
    va_copy(ap2, ap);
    int n = vsnprintf(NULL, 0, f, ap);
    va_end(ap);
    *out = n >= 0 ? malloc((size_t)n + 1) : NULL;
    if (*out)
        vsnprintf(*out, (size_t)n + 1, f, ap2);
    va_end(ap2);
    return *out ? n : -1;
}
/* multibyte = single byte in "C" */
wint_t btowc_l(int c, locale_t l) { (void)l; return c == EOF ? WEOF : (wint_t)(unsigned char)c; }
int wctob_l(wint_t c, locale_t l) { (void)l; return c < 256 ? (int)c : EOF; }
int iswctype_l(wint_t c, wctype_t t, locale_t l) { (void)l; return iswctype(c, t); }
size_t mbrtowc_l(wchar_t *w, const char *s, size_t n, mbstate_t *st, locale_t l)
{
    (void)st, (void)l;
    if (!s)
        return 0;
    if (!n)
        return (size_t)-2;
    if (w)
        *w = (unsigned char)*s;
    return *s ? 1 : 0;
}
int mbtowc_l(wchar_t *w, const char *s, size_t n, locale_t l) { return s ? (int)mbrtowc_l(w, s, n, NULL, l) : 0; }
size_t mbrlen_l(const char *s, size_t n, mbstate_t *st, locale_t l) { return mbrtowc_l(NULL, s, n, st, l); }
size_t wcrtomb_l(char *s, wchar_t w, mbstate_t *st, locale_t l)
{
    (void)st, (void)l;
    if (!s)
        return 1;
    if ((unsigned)w > 255)
        return (size_t)-1;
    *s = (char)w;
    return 1;
}
size_t mbsnrtowcs_l(wchar_t *d, const char **src, size_t nms, size_t len, mbstate_t *st, locale_t l)
{
    (void)st, (void)l;
    const char *s = *src;
    size_t i = 0;
    for (; i < nms && (!d || i < len); i++) {
        if (d)
            d[i] = (unsigned char)s[i];
        if (!s[i]) {
            if (d)
                *src = NULL;
            return i;
        }
    }
    if (d)
        *src = s + i;
    return i;
}
size_t mbsrtowcs_l(wchar_t *d, const char **src, size_t len, mbstate_t *st, locale_t l)
{
    return mbsnrtowcs_l(d, src, (size_t)-1, len, st, l);
}
size_t wcsnrtombs_l(char *d, const wchar_t **src, size_t nwc, size_t len, mbstate_t *st, locale_t l)
{
    (void)st, (void)l;
    const wchar_t *s = *src;
    size_t i = 0;
    for (; i < nwc && (!d || i < len); i++) {
        if ((unsigned)s[i] > 255)
            return (size_t)-1;
        if (d)
            d[i] = (char)s[i];
        if (!s[i]) {
            if (d)
                *src = NULL;
            return i;
        }
    }
    if (d)
        *src = s + i;
    return i;
}

/* ---- message catalogues: none ------------------------------------------------- */
typedef void *gv_nl_catd;
gv_nl_catd catopen(const char *name, int flag) { (void)name, (void)flag; return (gv_nl_catd)-1; }
char *catgets(gv_nl_catd c, int set, int msg, const char *s) { (void)c, (void)set, (void)msg; return (char *)s; }
int catclose(gv_nl_catd c) { (void)c; return 0; }

/* ---- the rest ------------------------------------------------------------------ */
void __assert(const char *func, const char *file, int line, const char *expr)
{
    fprintf(stderr, "assertion \"%s\" failed: %s:%d (%s)\n", expr, file, line, func ? func : "?");
    abort();
}

struct tm *gmtime_r(const time_t *t, struct tm *tm)
{
    /* days from the civil calendar (Howard Hinnant's algorithm), UTC only */
    long long s = (long long)*t, days = s / 86400, rem = s % 86400;
    if (rem < 0) {
        rem += 86400;
        days--;
    }
    memset(tm, 0, sizeof *tm);
    tm->tm_hour = (int)(rem / 3600);
    tm->tm_min = (int)(rem % 3600 / 60);
    tm->tm_sec = (int)(rem % 60);
    tm->tm_wday = (int)((days + 4) % 7 + 7) % 7;
    long long z = days + 719468, era = (z >= 0 ? z : z - 146096) / 146097;
    unsigned doe = (unsigned)(z - era * 146097);
    unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    long long y = (long long)yoe + era * 400;
    unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    unsigned mp = (5 * doy + 2) / 153, d = doy - (153 * mp + 2) / 5 + 1, m = mp < 10 ? mp + 3 : mp - 9;
    y += m <= 2;
    tm->tm_year = (int)(y - 1900);
    tm->tm_mon = (int)m - 1;
    tm->tm_mday = (int)d;
    static const int before[12] = {0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334};
    const int leap = (y % 4 == 0 && y % 100 != 0) || y % 400 == 0;
    tm->tm_yday = before[tm->tm_mon] + tm->tm_mday - 1 + (leap && tm->tm_mon > 1);
    return tm;
}

struct gv_dl_info;
int dladdr(const void *addr, struct gv_dl_info *info) { (void)addr, (void)info; return 0; }

ssize_t recvmmsg(int fd, struct mmsghdr *v, size_t n, int flags, const struct timespec *timeout)
{
    (void)timeout;
    size_t i = 0;
    for (; i < n; i++) {
        ssize_t r = recvmsg(fd, &v[i].msg_hdr, i ? (flags | MSG_DONTWAIT) : flags);
        if (r < 0)
            return i ? (ssize_t)i : -1;
        v[i].msg_len = (unsigned)r;
    }
    return (ssize_t)i;
}
ssize_t sendmmsg(int fd, struct mmsghdr *v, size_t n, int flags)
{
    size_t i = 0;
    for (; i < n; i++) {
        ssize_t r = sendmsg(fd, &v[i].msg_hdr, flags);
        if (r < 0)
            return i ? (ssize_t)i : -1;
        v[i].msg_len = (unsigned)r;
    }
    return (ssize_t)i;
}

/* thread_local destructors are not run when a thread ends. Run from a pthread key's
 * destructor, they crashed Earth twice on the console (11-13 A9, 11-14): the only ones in
 * this module are WiVRn's per-thread send buffers (wivrn_sockets: serialization_packet,
 * iovec vectors, the UDP cipher context), whose destructor tail-calls the system free(),
 * and that free faulted (SIGSEGV, read at 0x1c, libSceLibcInternal free -> mspace) on a
 * session or capture thread's exit (klog backtrace: tdtor_run -> free). The objects are a
 * few KB per thread and threads end a handful of times a session, so they are left to the
 * process's exit instead. Returning 0 keeps libc++abi from its own pthread-key fallback. */
int __cxa_thread_atexit_impl(void (*fn)(void *), void *obj, void *dso)
{
    (void)fn;
    (void)obj;
    (void)dso;
    return 0;
}

/* jmp_buf (12 longs on FreeBSD x86-64): rbx rbp r12 r13 r14 r15 rsp rip */
__asm__(".text\n"
        ".globl _setjmp\n"
        ".type _setjmp,@function\n"
        "_setjmp:\n"
        "  movq %rbx, 0(%rdi)\n"
        "  movq %rbp, 8(%rdi)\n"
        "  movq %r12, 16(%rdi)\n"
        "  movq %r13, 24(%rdi)\n"
        "  movq %r14, 32(%rdi)\n"
        "  movq %r15, 40(%rdi)\n"
        "  leaq 8(%rsp), %rdx\n"
        "  movq %rdx, 48(%rdi)\n"
        "  movq (%rsp), %rdx\n"
        "  movq %rdx, 56(%rdi)\n"
        "  xorl %eax, %eax\n"
        "  ret\n"
        ".globl _longjmp\n"
        ".type _longjmp,@function\n"
        "_longjmp:\n"
        "  movl %esi, %eax\n"
        "  testl %eax, %eax\n"
        "  jnz 1f\n"
        "  incl %eax\n"
        "1:\n"
        "  movq 0(%rdi), %rbx\n"
        "  movq 8(%rdi), %rbp\n"
        "  movq 16(%rdi), %r12\n"
        "  movq 24(%rdi), %r13\n"
        "  movq 32(%rdi), %r14\n"
        "  movq 40(%rdi), %r15\n"
        "  movq 48(%rdi), %rsp\n"
        "  jmpq *56(%rdi)\n");

/* ---- left out of a title's reach -------------------------------------------------
 * The payload SDK's stubs put these in libScePosixForWebKit.sprx (WebKit's private
 * POSIX library) and in6addr_any in libSceNet.sprx. A game process can't load the
 * WebKit one, so with them imported the whole prx failed to load and Wine called
 * into nothing (Google Earth VR 11-13: "syscall fault calling NULL" without end).
 * Nothing here resolves names (OpenSSL's BIO_lookup is never used); arc4random feeds
 * libc++'s std::random_device (the PIN, the mDNS cookie). */
#include <netdb.h>
#include <netinet/in.h>
#include <fcntl.h>
#include <unistd.h>

#define GV_HIDDEN __attribute__((visibility("hidden")))

GV_HIDDEN const struct in6_addr in6addr_any = IN6ADDR_ANY_INIT;

GV_HIDDEN uint32_t arc4random(void)
{
    static int fd = -2;
    static uint64_t mix;
    uint32_t v = 0;
    if (fd == -2)
        fd = open("/dev/urandom", O_RDONLY);
    if (fd >= 0 && read(fd, &v, sizeof v) == (ssize_t)sizeof v)
        return v;
    /* no urandom in this sandbox: a clock-seeded splitmix64 (not for keys; OpenSSL has its own) */
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    uint64_t z = (mix += 0x9e3779b97f4a7c15ull ^ (uint64_t)ts.tv_nsec ^ ((uint64_t)ts.tv_sec << 32));
    z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ull;
    z = (z ^ (z >> 27)) * 0x94d049bb133111ebull;
    return (uint32_t)(z ^ (z >> 31));
}

GV_HIDDEN int getaddrinfo(const char *host, const char *serv, const struct addrinfo *hints, struct addrinfo **res)
{
    (void)host, (void)serv, (void)hints;
    *res = NULL;
    return EAI_FAIL;
}
GV_HIDDEN void freeaddrinfo(struct addrinfo *ai) { (void)ai; }
GV_HIDDEN const char *gai_strerror(int e) { (void)e; return "name lookup not available"; }
GV_HIDDEN int getnameinfo(const struct sockaddr *sa, socklen_t salen, char *host, size_t hostlen, char *serv,
                          size_t servlen, int flags)
{
    (void)sa, (void)salen, (void)host, (void)hostlen, (void)serv, (void)servlen, (void)flags;
    return EAI_FAIL;
}
GV_HIDDEN struct hostent *gethostbyname(const char *name) { (void)name; return NULL; }
