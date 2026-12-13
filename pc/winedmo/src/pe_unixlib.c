/*
 * winedmo.dll as one PE module: what Wine's unixlib.c does on the Unix side, in the same DLL.
 *
 * Wine's winedmo reads the game's byte stream through user-mode callbacks from its Unix library
 * (winedmo.so, FFmpeg). prospero-win's kits ship no winedmo.so (no FFmpeg for the PS5), so every Media
 * Foundation movie failed ("cannot open .../winedmo.so", then "Unsupported bytestream type",
 * 0xc00d36c4): Space Channel 5's tutorial waited on its video for good (/gvr 444, 456). Here FFmpeg is a
 * static mingw build inside the DLL and the stream is read with direct calls.
 *
 * Copyright 2024 Rémi Bernon for CodeWeavers (the callbacks' logic, Wine dlls/winedmo/unixlib.c)
 * Copyright 2026 Ghost VR
 *
 * This library is free software; you can redistribute it and/or modify it under the terms of the GNU
 * Lesser General Public License as published by the Free Software Foundation; either version 2.1 of the
 * License, or (at your option) any later version.
 */
#include "config.h"
#include "unix_private.h"
#include "wine/debug.h"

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

/* The game's byte stream, read through the struct winedmo_stream the caller (Wine's mfsrcsnk) passed. */
static struct winedmo_stream *stream_of( struct stream_context *context )
{
    return (struct winedmo_stream *)(UINT_PTR)context->stream;
}

int64_t unix_seek_callback( void *opaque, int64_t offset, int whence )
{
    struct stream_context *context = opaque;
    struct winedmo_stream *stream = stream_of( context );

    if (whence == AVSEEK_SIZE) return context->length;
    if (whence == SEEK_END) offset += context->length;
    if (whence == SEEK_CUR) offset += context->position;
    if ((UINT64)offset > context->length) offset = context->length;

    if (offset / context->capacity != context->position / context->capacity)
    {
        for (;;)
        {
            /* seek stream to multiples of buffer capacity */
            UINT64 want = (offset / context->capacity) * context->capacity, pos = want;
            if (!stream->p_seek || stream->p_seek( stream, &pos )) return AVERROR( EINVAL );
            if (pos == want) break;
            offset = pos;
        }
        context->size = 0;
    }

    context->position = offset;
    return offset;
}

static int stream_context_read( struct stream_context *context )
{
    struct winedmo_stream *stream = stream_of( context );
    ULONG size = context->capacity;

    if (!stream->p_read || stream->p_read( stream, context->buffer, &size )) return AVERROR( EINVAL );
    context->size = size;
    return 0;
}

int unix_read_callback( void *opaque, uint8_t *buffer, int size )
{
    struct stream_context *context = opaque;
    int ret, total = 0;

    if (!(size = min( (UINT64)size, context->length - context->position ))) return AVERROR_EOF;

    while (size)
    {
        int step, buffer_offset = context->position % context->capacity;

        if (!context->size && (ret = stream_context_read( context )) < 0) return ret;
        if (!(step = min( size, (int)context->size - buffer_offset ))) break;
        memcpy( buffer, context->buffer + buffer_offset, step );
        buffer += step;
        total += step;
        size -= step;

        context->position += step;
        if (!(context->position % context->capacity)) context->size = 0;
    }

    if (!total) return AVERROR_EOF;
    return total;
}

static void vlog( void *ctx, int level, const char *fmt, va_list va_args )
{
    enum __wine_debug_class dbcl = __WINE_DBCL_TRACE;
    (void)ctx;
    if (level <= AV_LOG_ERROR) dbcl = __WINE_DBCL_ERR;
    else if (level <= AV_LOG_WARNING) dbcl = __WINE_DBCL_WARN;
    wine_dbg_vlog( dbcl, &__wine_dbch___default, "ffmpeg", fmt, va_args );
}

static NTSTATUS process_attach( void *arg )
{
    (void)arg;
    av_log_set_callback( vlog );
    return STATUS_SUCCESS;
}

const unixlib_entry_t __wine_unix_call_funcs[] =
{
#define X( name ) [unix_##name] = name
    X( process_attach ),

    X( demuxer_check ),
    X( demuxer_create ),
    X( demuxer_destroy ),
    X( demuxer_read ),
    X( demuxer_seek ),
    X( demuxer_stream_lang ),
    X( demuxer_stream_name ),
    X( demuxer_stream_type ),
};

C_ASSERT(ARRAY_SIZE(__wine_unix_call_funcs) == unix_funcs_count);
