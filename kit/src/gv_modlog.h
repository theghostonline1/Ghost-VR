/* gv_modlog - the log of a VR mod, in the shape LOG.md describes: a head that says which mod, game and firmware it is,
 * then a line per event with the seconds since the start. Ghost VR reads "ready" and "closed" from it, and sends its
 * end to the mod's maker with a player's report. One header, nothing to link.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <stdarg.h>
#include <stdio.h>
#include <time.h>

typedef struct {
    FILE *file;
    struct timespec start;
    unsigned long lines, most; /* a mod left running doesn't fill the disk: errors and the last line still go in */
    int closed;
} gv_modlog;

static inline void gv_modlog_line(gv_modlog *log, const char *kind, const char *format, va_list args)
{
    if (!log->file || (log->lines >= log->most && kind[0] == 'i'))
        return;
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    const double at = (double)(now.tv_sec - log->start.tv_sec) + (double)(now.tv_nsec - log->start.tv_nsec) / 1e9;
    char text[512];
    vsnprintf(text, sizeof text, format, args);
    for (char *c = text; *c; c++)
        if (*c == '\n' || *c == '\r')
            *c = ' ';
    fprintf(log->file, "[%9.3f] %s%s%s\n", at, kind, *text ? ": " : "", text);
    fflush(log->file); /* a crash keeps what came before it */
    log->lines++;
}

/* Starts the log afresh. title, game (its version) and firmware may be "" and 0 while
 * they aren't known; firmware is 0x1360 for 13.60. 0, or -1 when the file can't be made: the
 * other calls then do nothing. */
static inline int gv_modlog_open(gv_modlog *log, const char *path, const char *mod, const char *version,
                                 const char *title, const char *game, unsigned firmware)
{
    log->lines = 0, log->most = 4000, log->closed = 0;
    clock_gettime(CLOCK_MONOTONIC, &log->start);
    log->file = fopen(path, "w");
    if (!log->file)
        return -1;
    fprintf(log->file, "gvmod-log 1\nmod %s %s\ngame %s %s\n", mod, version, *title ? title : "-", *game ? game : "-");
    if (firmware)
        fprintf(log->file, "firmware %x.%02x\n", firmware >> 8, firmware & 0xff);
    else
        fputs("firmware -\n", log->file);
    fflush(log->file);
    return 0;
}

__attribute__((format(printf, 2, 3))) static inline void gv_modlog_info(gv_modlog *log, const char *format, ...)
{
    va_list args;
    va_start(args, format);
    gv_modlog_line(log, "info", format, args);
    va_end(args);
}

/* Something the player notices, or that stops the mod: the step that failed and its code. */
__attribute__((format(printf, 2, 3))) static inline void gv_modlog_error(gv_modlog *log, const char *format, ...)
{
    va_list args;
    va_start(args, format);
    gv_modlog_line(log, "error", format, args);
    va_end(args);
}

/* Up and working: the recipe's "ready" is "] ready". */
__attribute__((format(printf, 2, 3))) static inline void gv_modlog_ready(gv_modlog *log, const char *format, ...)
{
    va_list args;
    va_start(args, format);
    gv_modlog_line(log, "ready", format, args);
    va_end(args);
}

/* The game ended: the recipe's "closed" is "] closed". Say how, with the numbers of the session. */
__attribute__((format(printf, 2, 3))) static inline void gv_modlog_closed(gv_modlog *log, const char *format, ...)
{
    if (log->closed || !log->file)
        return;
    va_list args;
    va_start(args, format);
    gv_modlog_line(log, "closed", format, args);
    va_end(args);
    log->closed = 1;
    fclose(log->file);
    log->file = NULL;
}
