/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 theghostonline
 *
 * Stream from PC title: libc functions the WiVRn client's libraries name that
 * no PS5 module exports (the title link refuses null imports).
 *   _setjmp/_longjmp  libcurl (async.c): setjmp without the signal mask, own buffer use only
 *   pipe2             libcurl (socketpair.c): pipe + fcntl
 *   timegm            implot: UTC broken-down time to seconds
 *   if_nametoindex    libcurl (url.c, IPv6 zone ids): the SDK platform layer's
 *   fwrite_unlocked   spdlog: fwrite
 *   strfmon_l         Boost.Locale money formatting, never used by WiVRn: unsupported
 *   ___mb_cur_max     GNU libiconv (Boost.Locale): the libc variable
 *   isatty, fork, gai_strerror, fnmatch: named, exported by no PS5 module
 */
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

__asm__(".text\n"
        ".globl _setjmp\n.type _setjmp,@function\n"
        "_setjmp:\n"
        "  movq (%rsp), %rdx\n"     /* return address */
        "  movq %rdx, 0(%rdi)\n"
        "  movq %rbx, 8(%rdi)\n"
        "  leaq 8(%rsp), %rdx\n"    /* caller's stack pointer after return */
        "  movq %rdx, 16(%rdi)\n"
        "  movq %rbp, 24(%rdi)\n"
        "  movq %r12, 32(%rdi)\n"
        "  movq %r13, 40(%rdi)\n"
        "  movq %r14, 48(%rdi)\n"
        "  movq %r15, 56(%rdi)\n"
        "  xorl %eax, %eax\n"
        "  ret\n"
        ".size _setjmp, .-_setjmp\n"
        ".globl _longjmp\n.type _longjmp,@function\n"
        "_longjmp:\n"
        "  movl %esi, %eax\n"
        "  testl %eax, %eax\n"
        "  jnz 1f\n"
        "  incl %eax\n"
        "1:\n"
        "  movq 8(%rdi), %rbx\n"
        "  movq 16(%rdi), %rsp\n"
        "  movq 24(%rdi), %rbp\n"
        "  movq 32(%rdi), %r12\n"
        "  movq 40(%rdi), %r13\n"
        "  movq 48(%rdi), %r14\n"
        "  movq 56(%rdi), %r15\n"
        "  jmp *0(%rdi)\n"
        ".size _longjmp, .-_longjmp\n");

int pipe2(int fds[2], int flags)
{
    if (pipe(fds) != 0)
        return -1;
    for (int i = 0; i < 2; i++)
    {
        if (flags & O_CLOEXEC)
            fcntl(fds[i], F_SETFD, FD_CLOEXEC);
        if (flags & O_NONBLOCK)
            fcntl(fds[i], F_SETFL, fcntl(fds[i], F_GETFL) | O_NONBLOCK);
    }
    return 0;
}

time_t timegm(struct tm *tm)
{
    /* days from 1970-01-01 (H. Hinnant's days_from_civil) */
    long long y = (long long)tm->tm_year + 1900, m = tm->tm_mon + 1;
    y += m / 12;
    m %= 12;
    if (m <= 0)
        m += 12, y--;
    y -= m <= 2;
    long long era = (y >= 0 ? y : y - 399) / 400;
    long long yoe = y - era * 400;
    long long doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + tm->tm_mday - 1;
    long long doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    long long days = era * 146097 + doe - 719468;
    return (time_t)(days * 86400 + tm->tm_hour * 3600 + tm->tm_min * 60 + tm->tm_sec);
}

unsigned int ps5_if_nametoindex(const char *name);
unsigned int if_nametoindex(const char *name)
{
    return ps5_if_nametoindex(name);
}

size_t fwrite_unlocked(const void *p, size_t size, size_t n, FILE *f)
{
    return fwrite(p, size, n, f);
}

struct __locale_t;
ssize_t strfmon_l(char *s, size_t max, struct __locale_t *loc, const char *format, ...)
{
    (void)s, (void)max, (void)loc, (void)format;
    errno = ENOSYS;
    return -1;
}

/* GNU libiconv from the SDK's homebrew sysroot was built against FreeBSD's
 * per-thread locale call; the PS5 libc has the old variable (its stdlib.h). */
extern int __mb_cur_max;
size_t ___mb_cur_max(void)
{
    return (size_t)__mb_cur_max;
}

/* Named by the libraries but not exported by any PS5 module. */
int isatty(int fd) /* spdlog's colour check: no terminal on the console */
{
    (void)fd;
    errno = ENOTTY;
    return 0;
}

pid_t fork(void) /* libcurl/Boost process paths WiVRn never takes */
{
    errno = ENOSYS;
    return -1;
}

const char *gai_strerror(int code)
{
    (void)code;
    return "name resolution failed";
}

/* fnmatch(3) without flags: '*', '?', '[...]' (with '!' or '^' negation and ranges), '\\' escapes. */
int fnmatch(const char *p, const char *s, int flags)
{
    (void)flags;
    for (;; p++, s++)
    {
        switch (*p)
        {
        case '\0':
            return *s ? 1 : 0;
        case '*':
            while (*p == '*')
                p++;
            if (!*p)
                return 0;
            for (; *s; s++)
                if (fnmatch(p, s, flags) == 0)
                    return 0;
            return 1;
        case '?':
            if (!*s)
                return 1;
            break;
        case '[': {
            if (!*s)
                return 1;
            const char *q = p + 1;
            int neg = *q == '!' || *q == '^', hit = 0;
            if (neg)
                q++;
            for (int first = 1; *q && (first || *q != ']'); first = 0, q++)
            {
                if (q[1] == '-' && q[2] && q[2] != ']')
                {
                    if ((unsigned char)*s >= (unsigned char)q[0] && (unsigned char)*s <= (unsigned char)q[2])
                        hit = 1;
                    q += 2;
                }
                else if (*q == *s)
                    hit = 1;
            }
            if (*q != ']' || hit == neg)
                return 1;
            p = q;
            break;
        }
        case '\\':
            if (p[1])
                p++;
            /* fallthrough */
        default:
            if (*p != *s)
                return 1;
        }
    }
}
