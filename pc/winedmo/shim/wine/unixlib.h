/* winedmo.dll as one PE module (pc/winedmo/build.sh): the "Unix" side is compiled into the same DLL, so a
 * Unix call is a call through the table pe_unixlib.c defines. There is no Unix library to load. */
#pragma once
#include <windef.h>
#include <winternl.h>
typedef NTSTATUS (*unixlib_entry_t)( void *args );
extern const unixlib_entry_t __wine_unix_call_funcs[];
#define __wine_unixlib_handle 1
#define WINE_UNIX_CALL( code, args ) (__wine_unix_call_funcs[code]( args ))
static inline NTSTATUS __wine_init_unix_call(void) { return 0; }
#ifndef C_ASSERT
#define C_ASSERT(e) _Static_assert(e, #e)
#endif
#ifndef ARRAY_SIZE
#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))
#endif
