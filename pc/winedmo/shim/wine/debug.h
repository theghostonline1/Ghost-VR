/* winedmo.dll as one PE module: Wine's debug channels reduced to what a report needs. ERR and FIXME lines
 * go to stderr (Wine's own output, so the tile's session log) prefixed "winedmo:"; WINEDMO_TRACE=1 in the
 * environment adds WARN and TRACE. */
#pragma once
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windef.h>
#include <winbase.h>
#include <guiddef.h>

enum __wine_debug_class { __WINE_DBCL_FIXME, __WINE_DBCL_ERR, __WINE_DBCL_WARN, __WINE_DBCL_TRACE };
struct __wine_debug_channel { int unused; };
extern struct __wine_debug_channel __wine_dbch___default;
const char *wine_dbg_sprintf( const char *format, ... );
int wine_dbg_vlog( enum __wine_debug_class cls, struct __wine_debug_channel *channel, const char *func,
                   const char *format, va_list args );
int winedmo_log( enum __wine_debug_class cls, const char *func, const char *format, ... );
int winedmo_tracing(void);

#define WINE_DEFAULT_DEBUG_CHANNEL(x) static const int __wine_unused_channel_##x __attribute__((unused)) = 0
#define WINE_DECLARE_DEBUG_CHANNEL(x) WINE_DEFAULT_DEBUG_CHANNEL(x)
#define TRACE(...) do { if (winedmo_tracing()) winedmo_log( __WINE_DBCL_TRACE, __func__, __VA_ARGS__ ); } while (0)
#define WARN(...) do { if (winedmo_tracing()) winedmo_log( __WINE_DBCL_WARN, __func__, __VA_ARGS__ ); } while (0)
#define FIXME(...) winedmo_log( __WINE_DBCL_FIXME, __func__, __VA_ARGS__ )
#define ERR(...) winedmo_log( __WINE_DBCL_ERR, __func__, __VA_ARGS__ )
#define TRACE_ON(x) winedmo_tracing()
#define __WINE_IS_DEBUG_ON(cls, channel) (winedmo_tracing())
/* mingw's sal.h makes __out an annotation; Wine's sources use it as a name */
#ifdef __out
#undef __out
#endif

const char *debugstr_a( const char *s );
const char *debugstr_w( const WCHAR *s );
const char *debugstr_guid( const GUID *id );
const char *wine_dbgstr_longlong( LONGLONG value );
static inline const char *debugstr_fourcc( unsigned int x )
{
    char c[4] = {(char)x, (char)(x >> 8), (char)(x >> 16), (char)(x >> 24)};
    for (int i = 0; i < 4; i++) if (c[i] < ' ' || c[i] > '~') return wine_dbg_sprintf( "0x%08x", x );
    return wine_dbg_sprintf( "'%c%c%c%c'", c[0], c[1], c[2], c[3] );
}
