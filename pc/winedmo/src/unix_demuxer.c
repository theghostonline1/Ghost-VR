/*
 * Copyright 2024 Rémi Bernon for CodeWeavers
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 2.1 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with this library; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin St, Fifth Floor, Boston, MA 02110-1301, USA
 */

#if 0
#pragma makedep unix
#endif

#include "config.h"
#include "unix_private.h"

#include "wine/debug.h"

#ifdef HAVE_FFMPEG

#ifdef WINEDMO_PE
#include <libswscale/swscale.h>
#include <libswresample/swresample.h>
#endif

WINE_DEFAULT_DEBUG_CHANNEL(dmo);

static inline const char *debugstr_averr( int err )
{
    return wine_dbg_sprintf( "%d (%s)", err, av_err2str(err) );
}

struct stream
{
    AVBSFContext *filter;
    BOOL eos;
#ifdef WINEDMO_PE
    /* Ghost VR: decoded here when FFmpeg has a decoder, so the media source hands out raw frames (RGB32,
     * 16-bit PCM) and no decoder MFT is needed: the console's Wine has no GStreamer to decode with. */
    AVCodecContext *decoder;
    AVFrame *frame;
    struct SwsContext *scale;
    SwrContext *resample;
    BOOL decoder_eos;
    int out_width, out_height, out_channels, out_rate;
    INT64 next_pts;   /* where the stream's last output ended (100 ns), INT64_MIN before the first */
    UINT untimed;     /* frames FFmpeg gave no time */
    struct held *held, **held_tail; /* packets read past while another stream was asked for (demuxer_read_wanted) */
    UINT held_count;
    BOOL bottom_up;   /* the reader wants the last row first (WINEDMO_BOTTOM_UP) */
#endif
};

#ifdef WINEDMO_PE
/* a packet of a stream nobody asked for yet, as the file has it */
struct held
{
    struct held *next;
    AVPacket *packet;
};

/* a decoded frame or audio block waiting for the caller's buffer */
struct output
{
    struct output *next;
    UINT32 stream;
    INT64 pts, duration;
    size_t size;
    BYTE data[];
};
#endif

struct demuxer
{
    AVFormatContext *ctx;
    struct stream *streams;

    AVPacket *last_packet; /* last read packet */
    struct stream *last_stream; /* last read packet stream */
#ifdef WINEDMO_PE
    struct output *outputs, **outputs_tail;
    BOOL held_told;
#endif
};

static struct demuxer *get_demuxer( struct winedmo_demuxer demuxer )
{
    return (struct demuxer *)(UINT_PTR)demuxer.handle;
}

static INT64 get_user_time( INT64 time, AVRational time_base )
{
    static const AVRational USER_TIME_BASE_Q = {1, 10000000};
    return av_rescale_q_rnd( time, time_base, USER_TIME_BASE_Q, AV_ROUND_PASS_MINMAX );
}

static INT64 get_stream_time( const AVStream *stream, INT64 time )
{
    if (stream->time_base.num && stream->time_base.den) return get_user_time( time, stream->time_base );
    return get_user_time( time, AV_TIME_BASE_Q );
}

static INT64 get_context_duration( const AVFormatContext *ctx )
{
    INT64 i, max_duration = AV_NOPTS_VALUE;

    for (i = 0; i < ctx->nb_streams; i++)
    {
        const AVStream *stream = ctx->streams[i];
        INT64 duration = get_stream_time( stream, stream->duration );
        if (duration == AV_NOPTS_VALUE) continue;
        if (duration >= max_duration) max_duration = duration;
        if (max_duration == AV_NOPTS_VALUE) max_duration = duration;
    }

    if (max_duration == AV_NOPTS_VALUE) return get_user_time( ctx->duration, AV_TIME_BASE_Q );
    return max_duration;
}

NTSTATUS demuxer_check( void *arg )
{
    struct demuxer_check_params *params = arg;
    const AVInputFormat *format = NULL;

    if (!strcmp( params->mime_type, "video/mp4" )) format = av_find_input_format( "mp4" );
    else if (!strcmp( params->mime_type, "video/avi" )) format = av_find_input_format( "avi" );
    else if (!strcmp( params->mime_type, "audio/wav" )) format = av_find_input_format( "wav" );
    else if (!strcmp( params->mime_type, "audio/x-ms-wma" )) format = av_find_input_format( "asf" );
    else if (!strcmp( params->mime_type, "video/x-ms-wmv" )) format = av_find_input_format( "asf" );
    else if (!strcmp( params->mime_type, "video/x-ms-asf" )) format = av_find_input_format( "asf" );
    else if (!strcmp( params->mime_type, "video/mpeg" )) format = av_find_input_format( "mpeg" );
    else if (!strcmp( params->mime_type, "audio/mp3" )) format = av_find_input_format( "mp3" );

    if (format) TRACE( "Found format %s (%s)\n", format->name, format->long_name );
    else FIXME( "Unsupported MIME type %s\n", debugstr_a(params->mime_type) );

    return format ? STATUS_SUCCESS : STATUS_NOT_SUPPORTED;
}

#ifdef WINEDMO_PE
static BOOL stream_open_decoder( struct stream *stream, const AVStream *av )
{
    const AVCodecParameters *par = av->codecpar;
    const AVCodec *codec;

    if (par->codec_type != AVMEDIA_TYPE_VIDEO && par->codec_type != AVMEDIA_TYPE_AUDIO) return FALSE;
    if (!(codec = avcodec_find_decoder( par->codec_id )))
    {
        FIXME( "No decoder for stream %d's %s: it goes out undecoded\n", av->index, avcodec_get_name( par->codec_id ) );
        return FALSE;
    }
    if (!(stream->decoder = avcodec_alloc_context3( codec ))) return FALSE;
    stream->decoder->pkt_timebase = av->time_base;
    stream->next_pts = INT64_MIN;
    stream->decoder->thread_count = 0;
    if (avcodec_parameters_to_context( stream->decoder, par ) < 0 || avcodec_open2( stream->decoder, codec, NULL ) < 0
        || !(stream->frame = av_frame_alloc()))
    {
        ERR( "Failed to open the %s decoder for stream %d\n", codec->name, av->index );
        av_frame_free( &stream->frame );
        avcodec_free_context( &stream->decoder );
        return FALSE;
    }
    if (par->codec_type == AVMEDIA_TYPE_VIDEO)
    {
        stream->out_width = par->width;
        stream->out_height = par->height;
    }
    else
    {
        stream->out_channels = par->ch_layout.nb_channels >= 2 ? 2 : 1;
        stream->out_rate = par->sample_rate;
    }
    return TRUE;
}

static void stream_clear_held( struct stream *stream );

static void stream_close_decoder( struct stream *stream )
{
    stream_clear_held( stream );
    sws_freeContext( stream->scale );
    swr_free( &stream->resample );
    av_frame_free( &stream->frame );
    avcodec_free_context( &stream->decoder );
}

static void demuxer_clear_outputs( struct demuxer *demuxer )
{
    struct output *output, *next;
    for (output = demuxer->outputs; output; output = next)
    {
        next = output->next;
        free( output );
    }
    demuxer->outputs = NULL;
    demuxer->outputs_tail = &demuxer->outputs;
}

/* at the end of the stream's held packets, or back at their start */
static BOOL stream_hold_packet( struct stream *stream, AVPacket *packet, BOOL first )
{
    struct held *held, **at = &stream->held;
    if (!(held = malloc( sizeof(*held) ))) return FALSE;
    if (!first && stream->held) at = stream->held_tail;
    held->packet = packet;
    held->next = *at;
    *at = held;
    if (!held->next) stream->held_tail = &held->next;
    stream->held_count++;
    return TRUE;
}

static AVPacket *stream_next_held( struct stream *stream )
{
    struct held *held = stream->held;
    AVPacket *packet;
    if (!held) return NULL;
    packet = held->packet;
    stream->held = held->next;
    stream->held_count--;
    free( held );
    return packet;
}

static void stream_clear_held( struct stream *stream )
{
    AVPacket *packet;
    while ((packet = stream_next_held( stream ))) av_packet_free( &packet );
}

static void demuxer_queue_output( struct demuxer *demuxer, struct output *output )
{
    output->next = NULL;
    *demuxer->outputs_tail = output;
    demuxer->outputs_tail = &output->next;
}

/* One decoded frame, converted to what stream_type said (RGB32, the top row first unless the reader wants it the other way
 * up, or interleaved 16-bit PCM). */
static void stream_output_frame( struct demuxer *demuxer, UINT index, AVFrame *frame )
{
    struct stream *stream = demuxer->streams + index;
    const AVStream *av = demuxer->ctx->streams[index];
    INT64 ts = frame->best_effort_timestamp != AV_NOPTS_VALUE ? frame->best_effort_timestamp : frame->pts;
    struct output *output;

    if (av->codecpar->codec_type == AVMEDIA_TYPE_VIDEO)
    {
        int stride = stream->out_width * 4;
        uint8_t *planes[4] = {0};
        int strides[4] = {stride};
        if (!(stream->scale = sws_getCachedContext( stream->scale, frame->width, frame->height, frame->format,
                                                     stream->out_width, stream->out_height, AV_PIX_FMT_BGR0,
                                                     SWS_BILINEAR, NULL, NULL, NULL ))) return;
        if (!(output = malloc( sizeof(*output) + (size_t)stride * stream->out_height ))) return;
        output->size = (size_t)stride * stream->out_height;
        planes[0] = output->data;
        if (stream->bottom_up)
        {
            planes[0] += (size_t)stride * (stream->out_height - 1);
            strides[0] = -stride;
        }
        sws_scale( stream->scale, (const uint8_t *const *)frame->data, frame->linesize, 0, frame->height, planes, strides );
        output->duration = frame->duration > 0 ? get_stream_time( av, frame->duration )
                         : av->avg_frame_rate.num ? 10000000LL * av->avg_frame_rate.den / av->avg_frame_rate.num : INT64_MIN;
    }
    else
    {
        AVChannelLayout layout;
        int samples, got;
        uint8_t *out;
        av_channel_layout_default( &layout, stream->out_channels );
        if (!stream->resample)
        {
            if (swr_alloc_set_opts2( &stream->resample, &layout, AV_SAMPLE_FMT_S16, stream->out_rate, &frame->ch_layout,
                                     frame->format, frame->sample_rate, 0, NULL ) < 0 || swr_init( stream->resample ) < 0)
            {
                ERR( "Failed to set up resampling for stream %u\n", index );
                swr_free( &stream->resample );
                return;
            }
        }
        samples = swr_get_out_samples( stream->resample, frame->nb_samples );
        if (samples <= 0 || !(output = malloc( sizeof(*output) + (size_t)samples * stream->out_channels * 2 ))) return;
        out = output->data;
        got = swr_convert( stream->resample, &out, samples, (const uint8_t **)frame->extended_data, frame->nb_samples );
        if (got <= 0)
        {
            free( output );
            return;
        }
        output->size = (size_t)got * stream->out_channels * 2;
        output->duration = 10000000LL * got / stream->out_rate;
    }
    output->stream = index;
    output->pts = ts != AV_NOPTS_VALUE ? get_stream_time( av, ts ) : INT64_MIN;
    /* A frame without a time carries on from where the stream's last one ended: Media Foundation clients ask
     * every sample its time, and main.c leaves one without a time unset (Blade and Sorcery 564: 796 times
     * "WindowsVideoMedia error 0xc00d36c8 ... DiscardSamples : IMFSample::GetSampleTime ... Timestamp is not
     * set for the sample", then a crash). */
    if (output->pts == INT64_MIN)
    {
        output->pts = stream->next_pts != INT64_MIN ? stream->next_pts : 0;
        if (!stream->untimed++) ERR( "stream %u: a frame without a time, given %I64d (100 ns)\n", index, output->pts );
    }
    stream->next_pts = output->duration != INT64_MIN ? output->pts + output->duration : output->pts;
    demuxer_queue_output( demuxer, output );
}

static void stream_receive_frames( struct demuxer *demuxer, UINT index )
{
    struct stream *stream = demuxer->streams + index;
    int ret;
    while (!(ret = avcodec_receive_frame( stream->decoder, stream->frame )))
    {
        stream_output_frame( demuxer, index, stream->frame );
        av_frame_unref( stream->frame );
    }
    if (ret == AVERROR_EOF) stream->decoder_eos = TRUE;
    else if (ret != AVERROR(EAGAIN)) WARN( "Failed to decode stream %u, error %s.\n", index, debugstr_averr( ret ) );
}

static void stream_decode_packet( struct demuxer *demuxer, UINT index, AVPacket *packet )
{
    struct stream *stream = demuxer->streams + index;
    int ret = avcodec_send_packet( stream->decoder, packet );
    if (ret == AVERROR(EAGAIN))
    {
        stream_receive_frames( demuxer, index );
        ret = avcodec_send_packet( stream->decoder, packet );
    }
    if (ret < 0 && ret != AVERROR_EOF) WARN( "Failed to send stream %u's packet, error %s.\n", index, debugstr_averr( ret ) );
    stream_receive_frames( demuxer, index );
}

/* At the end of the file: what a decoder still holds. FALSE when it had nothing left. */
static BOOL stream_drain_decoder( struct demuxer *demuxer, UINT index )
{
    struct stream *stream = demuxer->streams + index;
    if (!stream->decoder || stream->decoder_eos) return FALSE;
    avcodec_send_packet( stream->decoder, NULL );
    stream_receive_frames( demuxer, index );
    stream->decoder_eos = TRUE;
    return TRUE;
}

static BOOL demuxer_drain_decoders( struct demuxer *demuxer )
{
    BOOL drained = FALSE;
    UINT i;
    for (i = 0; i < demuxer->ctx->nb_streams; i++) drained |= stream_drain_decoder( demuxer, i );
    return drained;
}

/* Takes the first output of a stream (any stream: UINT_MAX) out of the queue. */
static struct output **demuxer_find_output( struct demuxer *demuxer, UINT index )
{
    struct output **at;
    for (at = &demuxer->outputs; *at; at = &(*at)->next)
        if (index == UINT_MAX || (*at)->stream == index) return at;
    return NULL;
}

static NTSTATUS demuxer_give_output( struct demuxer *demuxer, struct output **at, struct demuxer_read_params *params )
{
    struct sample *sample = &params->sample;
    struct output *output = *at;
    UINT capacity = sample->size;

    sample->size = output->size;
    params->stream = output->stream;
    if (capacity < output->size) return STATUS_BUFFER_TOO_SMALL;
    sample->pts = sample->dts = output->pts;
    sample->duration = output->duration;
    sample->flags |= SAMPLE_FLAG_SYNC_POINT;
    memcpy( (void *)(UINT_PTR)sample->data, output->data, output->size );
    if (!(*at = output->next)) demuxer->outputs_tail = at;
    free( output );
    return STATUS_SUCCESS;
}
#endif /* WINEDMO_PE */

static NTSTATUS demuxer_create_streams( struct demuxer *demuxer )
{
    UINT i;

    for (i = 0; i < demuxer->ctx->nb_streams; i++)
    {
        AVCodecParameters *par = demuxer->ctx->streams[i]->codecpar;
        struct stream *stream = demuxer->streams + i;
        const AVBitStreamFilter *filter;

#ifdef WINEDMO_PE
        /* a decoded stream's packets go to its decoder as the container has them */
        if (stream_open_decoder( stream, demuxer->ctx->streams[i] ))
        {
            av_bsf_get_null_filter( &stream->filter );
            avcodec_parameters_copy( stream->filter->par_in, par );
            avcodec_parameters_copy( stream->filter->par_out, par );
            continue;
        }
#endif
        if (par->codec_id == AV_CODEC_ID_H264)
        {
            if (!(filter = av_bsf_get_by_name( "h264_mp4toannexb" )))
                ERR( "Failed to find H264 bitstream filter\n" );
            else
            {
                if (av_bsf_alloc( filter, &stream->filter ) < 0) return STATUS_UNSUCCESSFUL;
                avcodec_parameters_copy( stream->filter->par_in, par );
                av_bsf_init( stream->filter );
                continue;
            }
        }

        av_bsf_get_null_filter( &stream->filter );
        avcodec_parameters_copy( stream->filter->par_in, demuxer->ctx->streams[i]->codecpar );
        avcodec_parameters_copy( stream->filter->par_out, demuxer->ctx->streams[i]->codecpar );
    }

    return STATUS_SUCCESS;
}

NTSTATUS demuxer_create( void *arg )
{
    struct demuxer_create_params *params = arg;
    const char *ext = params->url ? strrchr( params->url, '.' ) : "";
    BOOL needs_find_stream_info = FALSE;
    const AVInputFormat *format;
    struct demuxer *demuxer;
    int i, ret;

    TRACE( "context %p, url %s, mime %s\n", params->context, debugstr_a(params->url), debugstr_a(params->mime_type) );

    if (!(demuxer = calloc( 1, sizeof(*demuxer) ))) return STATUS_NO_MEMORY;
#ifdef WINEDMO_PE
    demuxer->outputs_tail = &demuxer->outputs;
#endif
    if (!(demuxer->ctx = avformat_alloc_context())) goto failed;
    if (!(demuxer->ctx->pb = avio_alloc_context( NULL, 0, 0, params->context, unix_read_callback, NULL, unix_seek_callback ))) goto failed;

    if ((ret = avformat_open_input( &demuxer->ctx, NULL, NULL, NULL )) < 0)
    {
        ERR( "Failed to open input, error %s.\n", debugstr_averr(ret) );
        goto failed;
    }
    format = demuxer->ctx->iformat;

    /* Determine if we need a call to avformat_find_stream_info. Some stream information is only
     * available after calling it. */
    if ((params->duration = get_context_duration( demuxer->ctx )) == AV_NOPTS_VALUE ||
        strstr( format->name, "mp3" ))
        needs_find_stream_info = TRUE;

    for (i = 0; i < demuxer->ctx->nb_streams && !needs_find_stream_info; i++)
    {
        /* For H264 streams, sample aspect ratio is sometimes found in its sequence parameter set,
         * which requires avformat_find_stream_info. */
        AVStream *stream = demuxer->ctx->streams[i];
        AVCodecParameters *par = stream->codecpar;

        if (par->codec_id != AV_CODEC_ID_H264) continue;

        /* If sample aspect ratio is available somewhere, skip find stream info. */
        if (stream->sample_aspect_ratio.den && stream->sample_aspect_ratio.num) continue;
        if (par->sample_aspect_ratio.den && par->sample_aspect_ratio.num) continue;

        needs_find_stream_info = TRUE;
    }

    if (needs_find_stream_info && (ret = avformat_find_stream_info( demuxer->ctx, NULL )) < 0)
    {
        ERR( "Failed to find stream info, error %s.\n", debugstr_averr( ret ) );
        goto failed;
    }

    if (params->duration == AV_NOPTS_VALUE) params->duration = get_context_duration( demuxer->ctx );

    if (!(demuxer->streams = calloc( demuxer->ctx->nb_streams, sizeof(*demuxer->streams) ))) goto failed;
    if (demuxer_create_streams( demuxer )) goto failed;

    params->demuxer.handle = (UINT_PTR)demuxer;
    params->stream_count = demuxer->ctx->nb_streams;
    if (strstr( format->name, "mp4" )) strcpy( params->mime_type, "video/mp4" );
    else if (strstr( format->name, "avi" )) strcpy( params->mime_type, "video/avi" );
    else if (strstr( format->name, "mpeg" )) strcpy( params->mime_type, "video/mpeg" );
    else if (strstr( format->name, "mp3" )) strcpy( params->mime_type, "audio/mp3" );
    else if (strstr( format->name, "wav" )) strcpy( params->mime_type, "audio/wav" );
    else if (strstr( format->name, "asf" ))
    {
        if (!strcmp( ext, ".wma" )) strcpy( params->mime_type, "audio/x-ms-wma" );
        else if (!strcmp( ext, ".wmv" )) strcpy( params->mime_type, "video/x-ms-wmv" );
        else strcpy( params->mime_type, "video/x-ms-asf" );
    }
    else
    {
        FIXME( "Unknown MIME type for format %s, url %s\n", debugstr_a(format->name), debugstr_a(params->url) );
        strcpy( params->mime_type, "video/x-application" );
    }

    return STATUS_SUCCESS;

failed:
    for (i = 0; demuxer->streams && i < demuxer->ctx->nb_streams; i++)
    {
        av_bsf_free( &demuxer->streams[i].filter );
#ifdef WINEDMO_PE
        stream_close_decoder( demuxer->streams + i );
#endif
    }
    free( demuxer->streams );
    if (demuxer->ctx)
    {
        avio_context_free( &demuxer->ctx->pb );
        avformat_free_context( demuxer->ctx );
    }
    free( demuxer );
    return STATUS_UNSUCCESSFUL;
}

NTSTATUS demuxer_destroy( void *arg )
{
    struct demuxer_destroy_params *params = arg;
    struct demuxer *demuxer = get_demuxer( params->demuxer );
    int i;

    TRACE( "demuxer %p\n", demuxer );

    for (i = 0; i < demuxer->ctx->nb_streams; i++)
    {
        av_bsf_free( &demuxer->streams[i].filter );
#ifdef WINEDMO_PE
        stream_close_decoder( demuxer->streams + i );
#endif
    }
#ifdef WINEDMO_PE
    demuxer_clear_outputs( demuxer );
    av_packet_free( &demuxer->last_packet );
#endif
    free( demuxer->streams );
    params->context = demuxer->ctx->pb->opaque;
    avio_context_free( &demuxer->ctx->pb );
    avformat_free_context( demuxer->ctx );
    free( demuxer );

    return STATUS_SUCCESS;
}

static NTSTATUS demuxer_filter_packet( struct demuxer *demuxer, AVPacket **packet )
{
    struct stream *stream;
    int i, ret;

    do
    {
        if ((*packet = demuxer->last_packet)) return STATUS_SUCCESS;
        if (!(*packet = av_packet_alloc())) return STATUS_NO_MEMORY;

        if (!(stream = demuxer->last_stream)) ret = 0;
        else
        {
            if (!(ret = av_bsf_receive_packet( stream->filter, *packet ))) return STATUS_SUCCESS;
            if (ret == AVERROR_EOF) stream->eos = TRUE;
            if (!ret || ret == AVERROR_EOF || ret == AVERROR(EAGAIN)) ret = 0;
            else WARN( "Failed to read packet from filter, error %s.\n", debugstr_averr( ret ) );
            stream = demuxer->last_stream = NULL;
        }

        if (!ret && !(ret = av_read_frame( demuxer->ctx, *packet )))
        {
            stream = demuxer->streams + (*packet)->stream_index;
            ret = av_bsf_send_packet( stream->filter, (*packet) );
            if (ret < 0) WARN( "Failed to send packet to filter, error %s.\n", debugstr_averr( ret ) );
            else demuxer->last_stream = stream;
        }
        av_packet_free( packet );

        if (ret == AVERROR_EOF)
        {
            for (i = 0; ret == AVERROR_EOF && i < demuxer->ctx->nb_streams; i++)
            {
                if (demuxer->streams[i].eos) continue;
                stream = demuxer->streams + i;
                ret = av_bsf_send_packet( stream->filter, NULL );
                if (ret < 0) WARN( "Failed to send packet to filter, error %s.\n", debugstr_averr( ret ) );
                else demuxer->last_stream = stream;
            }

            if (ret == AVERROR_EOF) return STATUS_END_OF_FILE;
        }
    } while (!ret || ret == AVERROR(EAGAIN));

    ERR( "Failed to read packet from demuxer %p, error %s.\n", demuxer, debugstr_averr( ret ) );
    return STATUS_UNSUCCESSFUL;
}

#ifdef WINEDMO_PE
static void give_packet( struct demuxer *demuxer, const AVPacket *packet, struct demuxer_read_params *params )
{
    const AVStream *stream = demuxer->ctx->streams[packet->stream_index];
    struct sample *sample = &params->sample;

    sample->pts = get_stream_time( stream, packet->pts );
    sample->dts = get_stream_time( stream, packet->dts );
    sample->duration = get_stream_time( stream, packet->duration );
    if (packet->flags & AV_PKT_FLAG_KEY) sample->flags |= SAMPLE_FLAG_SYNC_POINT;
    memcpy( (void *)(UINT_PTR)sample->data, packet->data, packet->size );
}

/* The next sample of one stream: what the file has of the others on the way there is kept packed until they are asked
 * for. Wine's media source took whatever came and queued it: one request for sound past the end of a 5 s sound track
 * decoded the rest of the picture, 2.6 GB for 25 s of 720p (Arcade Paradise VR 653: 8.5 GB in 4 s, then out of memory).
 * Each stream ends by itself, with *stream telling which. */
static NTSTATUS demuxer_read_wanted( struct demuxer *demuxer, struct demuxer_read_params *params, UINT wanted, UINT others )
{
    struct stream *stream = demuxer->streams + wanted;
    struct output **output;
    AVPacket *packet;
    NTSTATUS status;

    for (;;)
    {
        if ((output = demuxer_find_output( demuxer, wanted ))) return demuxer_give_output( demuxer, output, params );
        if (!(packet = stream_next_held( stream )))
        {
            if ((status = demuxer_filter_packet( demuxer, &packet )))
            {
                if (status != STATUS_END_OF_FILE) return status;
                if (stream_drain_decoder( demuxer, wanted )) continue;
                params->stream = WINEDMO_WANT( wanted, 0 );
                return STATUS_END_OF_FILE;
            }
            demuxer->last_packet = NULL;
            if (packet->stream_index != wanted)
            {
                const UINT index = packet->stream_index;
                struct stream *other = demuxer->streams + index;
                if ((index < 8 && !(others & (1u << index))) || !stream_hold_packet( other, packet, FALSE ))
                    av_packet_free( &packet );
                else if (!demuxer->held_told && other->decoder && other->out_width
                         && (UINT64)other->held_count * other->out_width * other->out_height * 4 > 256 << 20)
                {
                    demuxer->held_told = TRUE;
                    ERR( "stream %u is read %u pictures of %dx%d ahead for stream %u: kept packed\n",
                         index, other->held_count, other->out_width, other->out_height, wanted );
                }
                continue;
            }
        }
        if (stream->decoder)
        {
            stream_decode_packet( demuxer, wanted, packet );
            av_packet_free( &packet );
            continue;
        }
        params->stream = wanted;
        if (params->sample.size < packet->size)
        {
            params->sample.size = packet->size;
            if (!stream_hold_packet( stream, packet, TRUE )) av_packet_free( &packet );
            return STATUS_BUFFER_TOO_SMALL;
        }
        params->sample.size = packet->size;
        give_packet( demuxer, packet, params );
        av_packet_free( &packet );
        return STATUS_SUCCESS;
    }
}
#endif

NTSTATUS demuxer_read( void *arg )
{
    struct demuxer_read_params *params = arg;
    struct demuxer *demuxer = get_demuxer( params->demuxer );
    struct sample *sample = &params->sample;
    UINT capacity = params->sample.size;
    AVStream *stream;
    AVPacket *packet;
    NTSTATUS status;

    TRACE( "demuxer %p, capacity %#x\n", demuxer, capacity );

#ifdef WINEDMO_PE
    if (WINEDMO_IS_WANT( params->stream ) && WINEDMO_WANT_INDEX( params->stream ) < demuxer->ctx->nb_streams)
    {
        demuxer->streams[WINEDMO_WANT_INDEX( params->stream )].bottom_up = !!(params->stream & WINEDMO_BOTTOM_UP);
        return demuxer_read_wanted( demuxer, params, WINEDMO_WANT_INDEX( params->stream ), WINEDMO_WANT_OTHERS( params->stream ) );
    }
    for (;;)
    {
        struct output **output = demuxer_find_output( demuxer, UINT_MAX );
        if (output) return demuxer_give_output( demuxer, output, params );
        status = demuxer_filter_packet( demuxer, &packet );
        if (status == STATUS_END_OF_FILE && demuxer_drain_decoders( demuxer )) continue;
        if (status) return status;
        if (!demuxer->streams[packet->stream_index].decoder) break; /* no decoder: the packet as before */
        stream_decode_packet( demuxer, packet->stream_index, packet );
        av_packet_free( &packet );
        demuxer->last_packet = NULL;
    }
#else
    if ((status = demuxer_filter_packet( demuxer, &packet ))) return status;
#endif

    params->sample.size = packet->size;
    if ((capacity < packet->size))
    {
        demuxer->last_packet = packet;
        return STATUS_BUFFER_TOO_SMALL;
    }

    stream = demuxer->ctx->streams[packet->stream_index];
    sample->pts = get_stream_time( stream, packet->pts );
    sample->dts = get_stream_time( stream, packet->dts );
    sample->duration = get_stream_time( stream, packet->duration );
    if (packet->flags & AV_PKT_FLAG_KEY) sample->flags |= SAMPLE_FLAG_SYNC_POINT;
    memcpy( (void *)(UINT_PTR)sample->data, packet->data, packet->size );
    params->stream = packet->stream_index;
    av_packet_free( &packet );
    demuxer->last_packet = NULL;

    return STATUS_SUCCESS;
}

NTSTATUS demuxer_seek( void *arg )
{
    struct demuxer_seek_params *params = arg;
    struct demuxer *demuxer = get_demuxer( params->demuxer );
    int64_t timestamp = params->timestamp * AV_TIME_BASE / 10000000;
    int i, ret;

    TRACE( "demuxer %p, timestamp 0x%s\n", demuxer, wine_dbgstr_longlong( params->timestamp ) );

    if ((ret = avformat_seek_file( demuxer->ctx, -1, 0, timestamp, timestamp, 0 )) < 0)
    {
        ERR( "Failed to seek demuxer %p, error %s.\n", demuxer, debugstr_averr(ret) );
        return STATUS_UNSUCCESSFUL;
    }

    for (i = 0; i < demuxer->ctx->nb_streams; i++)
    {
        av_bsf_flush( demuxer->streams[i].filter );
        demuxer->streams[i].eos = FALSE;
#ifdef WINEDMO_PE
        if (demuxer->streams[i].decoder) avcodec_flush_buffers( demuxer->streams[i].decoder );
        demuxer->streams[i].decoder_eos = FALSE;
        demuxer->streams[i].next_pts = params->timestamp;
        stream_clear_held( demuxer->streams + i );
#endif
    }
#ifdef WINEDMO_PE
    demuxer_clear_outputs( demuxer );
#endif
    av_packet_free( &demuxer->last_packet );
    demuxer->last_stream = NULL;

    return STATUS_SUCCESS;
}

NTSTATUS demuxer_stream_lang( void *arg )
{
    struct demuxer_stream_lang_params *params = arg;
    struct demuxer *demuxer = get_demuxer( params->demuxer );
    AVStream *stream = demuxer->ctx->streams[params->stream];
    AVDictionaryEntry *tag;

    TRACE( "demuxer %p, stream %u\n", demuxer, params->stream );

    if (!(tag = av_dict_get( stream->metadata, "language", NULL, AV_DICT_IGNORE_SUFFIX )))
        return STATUS_NOT_FOUND;

    lstrcpynA( params->buffer, tag->value, ARRAY_SIZE( params->buffer ) );
    return STATUS_SUCCESS;
}

NTSTATUS demuxer_stream_name( void *arg )
{
    struct demuxer_stream_name_params *params = arg;
    struct demuxer *demuxer = get_demuxer( params->demuxer );
    AVStream *stream = demuxer->ctx->streams[params->stream];
    AVDictionaryEntry *tag;

    TRACE( "demuxer %p, stream %u\n", demuxer, params->stream );

    if (!(tag = av_dict_get( stream->metadata, "title", NULL, AV_DICT_IGNORE_SUFFIX )))
        return STATUS_NOT_FOUND;

    lstrcpynA( params->buffer, tag->value, ARRAY_SIZE( params->buffer ) );
    return STATUS_SUCCESS;
}

NTSTATUS demuxer_stream_type( void *arg )
{
    struct demuxer_stream_type_params *params = arg;
    struct demuxer *demuxer = get_demuxer( params->demuxer );
    AVStream *stream = demuxer->ctx->streams[params->stream];
    AVCodecParameters *par = demuxer->streams[params->stream].filter->par_out;
    AVRational sar = stream->sample_aspect_ratio;

    TRACE( "demuxer %p, stream %u, stream %p, index %u\n", demuxer, params->stream, stream, stream->index );

    if (!sar.den || !sar.num) sar = stream->codecpar->sample_aspect_ratio;
#ifdef WINEDMO_PE
    if (demuxer->streams[params->stream].decoder)
    {
        /* what demuxer_read hands out for a decoded stream */
        const struct stream *decoded = demuxer->streams + params->stream;
        AVCodecParameters *raw = avcodec_parameters_alloc();
        NTSTATUS status;
        if (!raw) return STATUS_NO_MEMORY;
        raw->codec_type = par->codec_type;
        if (par->codec_type == AVMEDIA_TYPE_VIDEO)
        {
            raw->codec_id = AV_CODEC_ID_RAWVIDEO;
            raw->format = AV_PIX_FMT_BGR0;
            raw->width = decoded->out_width;
            raw->height = decoded->out_height;
        }
        else
        {
            raw->codec_id = AV_CODEC_ID_PCM_S16LE;
            av_channel_layout_default( &raw->ch_layout, decoded->out_channels );
            raw->sample_rate = decoded->out_rate;
            raw->bits_per_coded_sample = 16;
            raw->block_align = 2 * decoded->out_channels;
        }
        status = media_type_from_codec_params( raw, &sar, &stream->avg_frame_rate, 0, &params->media_type );
        avcodec_parameters_free( &raw );
        return status;
    }
#endif
    return media_type_from_codec_params( par, &sar, &stream->avg_frame_rate, 0, &params->media_type );
}

#endif /* HAVE_FFMPEG */
