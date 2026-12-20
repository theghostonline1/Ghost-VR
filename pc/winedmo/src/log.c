// SPDX-License-Identifier: LGPL-2.1-or-later
/* Wine's debug output for the DLLs built here (shim/wine/debug.h), one copy in each. */
#include "wine/debug.h"
#include <winnls.h>

struct __wine_debug_channel __wine_dbch___default;

int winedmo_tracing(void)
{
    static int on = -1;
    if (on < 0)
    {
        const char *v = getenv( "WINEDMO_TRACE" );
        on = v && *v == '1';
    }
    return on;
}

int wine_dbg_vlog( enum __wine_debug_class cls, struct __wine_debug_channel *channel, const char *func,
                   const char *format, va_list args )
{
    static const char *names[] = {"fixme", "err", "warn", "trace"};
    char text[1024];
    int n;
    (void)channel;
    if (cls >= __WINE_DBCL_WARN && !winedmo_tracing()) return 0;
    n = snprintf( text, sizeof(text), "winedmo:%s:%s ", names[cls], func );
    if (n < 0) n = 0;
    vsnprintf( text + n, sizeof(text) - n, format, args );
    fputs( text, stderr );
    if (!strchr( text, '\n' )) fputc( '\n', stderr );
    return 0;
}

int winedmo_log( enum __wine_debug_class cls, const char *func, const char *format, ... )
{
    va_list args;
    va_start( args, format );
    wine_dbg_vlog( cls, &__wine_dbch___default, func, format, args );
    va_end( args );
    return 0;
}

/* Wine's debugstr helpers keep a few rotating buffers per thread; here a small rotating set per thread. */
static char *dbg_buffer(void)
{
    static __thread char buffers[8][512];
    static __thread int next;
    return buffers[next++ & 7];
}

const char *wine_dbg_sprintf( const char *format, ... )
{
    char *out = dbg_buffer();
    va_list args;
    va_start( args, format );
    vsnprintf( out, 512, format, args );
    va_end( args );
    return out;
}

const char *debugstr_a( const char *s )
{
    if (!s) return "(null)";
    return wine_dbg_sprintf( "\"%.400s\"", s );
}

const char *debugstr_w( const WCHAR *s )
{
    char *out = dbg_buffer();
    if (!s) return "(null)";
    out[0] = '"';
    WideCharToMultiByte( CP_UTF8, 0, s, -1, out + 1, 500, NULL, NULL );
    strcat( out, "\"" );
    return out;
}

const char *debugstr_guid( const GUID *id )
{
    if (!id) return "(null)";
    return wine_dbg_sprintf( "{%08lx-%04x-%04x-%02x%02x-%02x%02x%02x%02x%02x%02x}", (unsigned long)id->Data1, id->Data2,
                             id->Data3, id->Data4[0], id->Data4[1], id->Data4[2], id->Data4[3], id->Data4[4],
                             id->Data4[5], id->Data4[6], id->Data4[7] );
}

const char *wine_dbgstr_longlong( LONGLONG value )
{
    return wine_dbg_sprintf( "%lld", (long long)value );
}
