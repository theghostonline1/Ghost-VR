/*
 * MFReadWrite.dll for games on prospero-win: a Media Foundation source
 * reader on FFmpeg (libavformat/libavcodec/libswscale, built for x86_64
 * Windows), because the console's Wine has no media backend (no GStreamer,
 * no FFmpeg: winedmo "Unsupported demuxer", and Resident Evil 7 crashed on
 * the failed reader of its first ASF movie).
 *
 * It is ordinary PE code: it reads the game's IMFByteStream (or file), demuxes
 * and decodes on the CPU, and hands back IMFSamples in the type the game set:
 * video as NV12, YV12, I420/IYUV, YUY2 or RGB32/ARGB32, audio as PCM 16-bit
 * or float. A file it cannot open gives a reader that ends at once, so a
 * movie never takes the game down.
 *
 * Put it beside the game's exe and add mfreadwrite=n to the profile's
 * dll_overrides. Stream 0 is the file's video, stream 1 its audio.
 */
#define COBJMACROS
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <initguid.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mferror.h>
#include <mfreadwrite.h>
#include <stdio.h>

/* mfidl.h's MF_PD_TOTAL_FILE_SIZE, not in every mingw-w64 */
DEFINE_GUID(PD_TOTAL_FILE_SIZE, 0x6c990d38, 0xbb8e, 0x477a, 0x85, 0x98, 0x0d, 0x5d, 0x96, 0xfc, 0xd8, 0x8a);

#include <libavformat/avformat.h>
#include <libavcodec/avcodec.h>
#include <libswscale/swscale.h>
#include <libswresample/swresample.h>
#include <libavutil/opt.h>
#include <libavutil/channel_layout.h>

/* -- log (mfreadwrite.log in the working directory, the first lines only) --- */
static CRITICAL_SECTION log_cs;
static int log_lines;
static void trace(const char *format, ...)
{
    char line[512];
    va_list args;
    if (log_lines > 400)
        return;
    va_start(args, format);
    _vsnprintf(line, sizeof line - 1, format, args);
    va_end(args);
    line[sizeof line - 1] = 0;
    EnterCriticalSection(&log_cs);
    log_lines++;
    FILE *f = fopen("mfreadwrite.log", "a");
    if (f) {
        fputs(line, f);
        fclose(f);
    }
    LeaveCriticalSection(&log_cs);
}

/* -- the reader ------------------------------------------------------------- */
enum { STREAMS = 2, VIDEO = 0, AUDIO = 1, QUEUE = 512 };

typedef struct {
    AVPacket *items[QUEUE];
    int head, count;
} queue;

typedef struct {
    IMFSourceReader IMFSourceReader_iface;
    LONG refcount;
    CRITICAL_SECTION cs;
    IMFSourceReaderCallback *callback;
    IMFByteStream *bytestream;
    WCHAR *path;
    HANDLE file;
    /* FFmpeg */
    AVFormatContext *fmt;
    AVIOContext *avio;
    int av_index[STREAMS];         /* FFmpeg stream index, -1 when absent */
    AVCodecContext *dec[STREAMS];
    queue held[STREAMS];           /* packets read while another stream was asked for */
    AVFrame *frame;
    AVPacket *packet;
    struct SwsContext *sws;
    int sws_w, sws_h, sws_in, sws_out;
    SwrContext *swr;
    int eof, drained[STREAMS];
    int64_t next_pts[STREAMS];     /* 100 ns, for frames without a timestamp */
    /* Media Foundation side */
    IMFMediaType *native[STREAMS], *current[STREAMS];
    BOOL selected[STREAMS], typed[STREAMS];
    GUID out_subtype[STREAMS];
    int width, height;
} reader;

static reader *impl(IMFSourceReader *iface)
{
    return CONTAINING_RECORD(iface, reader, IMFSourceReader_iface);
}

static int stream_of(reader *r, DWORD index)
{
    if (index == (DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM)
        return r->native[VIDEO] ? VIDEO : -1;
    if (index == (DWORD)MF_SOURCE_READER_FIRST_AUDIO_STREAM)
        return r->native[AUDIO] ? AUDIO : -1;
    if (index < STREAMS && r->native[index])
        return (int)index;
    return -1;
}

/* -- IMFByteStream / file as FFmpeg I/O ---------------------------------------- */
static int io_read(void *opaque, uint8_t *buf, int size)
{
    reader *r = opaque;
    ULONG got = 0;
    if (r->bytestream) {
        if (FAILED(IMFByteStream_Read(r->bytestream, buf, (ULONG)size, &got)))
            return AVERROR(EIO);
    } else {
        DWORD n = 0;
        if (!ReadFile(r->file, buf, (DWORD)size, &n, NULL))
            return AVERROR(EIO);
        got = n;
    }
    return got ? (int)got : AVERROR_EOF;
}

static int64_t io_seek(void *opaque, int64_t offset, int whence)
{
    reader *r = opaque;
    QWORD length = 0, position = 0;
    whence &= ~AVSEEK_FORCE;
    if (r->bytestream) {
        IMFByteStream_GetLength(r->bytestream, &length);
        IMFByteStream_GetCurrentPosition(r->bytestream, &position);
    } else {
        LARGE_INTEGER size, zero = {0}, now;
        GetFileSizeEx(r->file, &size);
        SetFilePointerEx(r->file, zero, &now, FILE_CURRENT);
        length = (QWORD)size.QuadPart;
        position = (QWORD)now.QuadPart;
    }
    if (whence == AVSEEK_SIZE)
        return (int64_t)length;
    int64_t target = whence == SEEK_SET ? offset : whence == SEEK_CUR ? (int64_t)position + offset
                                                                      : (int64_t)length + offset;
    if (target < 0)
        return AVERROR(EINVAL);
    if (r->bytestream) {
        if (FAILED(IMFByteStream_SetCurrentPosition(r->bytestream, (QWORD)target)))
            return AVERROR(EIO);
    } else {
        LARGE_INTEGER to;
        to.QuadPart = target;
        if (!SetFilePointerEx(r->file, to, NULL, FILE_BEGIN))
            return AVERROR(EIO);
    }
    return target;
}

/* -- media types ------------------------------------------------------------- */
static const GUID *video_subtype_of(enum AVCodecID id)
{
    switch (id) {
    case AV_CODEC_ID_WMV3: return &MFVideoFormat_WMV3;
    case AV_CODEC_ID_VC1: return &MFVideoFormat_WVC1;
    case AV_CODEC_ID_WMV2: return &MFVideoFormat_WMV2;
    case AV_CODEC_ID_WMV1: return &MFVideoFormat_WMV1;
    case AV_CODEC_ID_H264: return &MFVideoFormat_H264;
    case AV_CODEC_ID_HEVC: return &MFVideoFormat_HEVC;
    case AV_CODEC_ID_MPEG4: return &MFVideoFormat_MP4V;
    default: return &MFVideoFormat_NV12;
    }
}

static const GUID *audio_subtype_of(enum AVCodecID id)
{
    switch (id) {
    case AV_CODEC_ID_WMAV1:
    case AV_CODEC_ID_WMAV2: return &MFAudioFormat_WMAudioV8;
    case AV_CODEC_ID_WMAPRO: return &MFAudioFormat_WMAudioV9;
    case AV_CODEC_ID_WMALOSSLESS: return &MFAudioFormat_WMAudio_Lossless;
    case AV_CODEC_ID_AAC: return &MFAudioFormat_AAC;
    case AV_CODEC_ID_MP3: return &MFAudioFormat_MP3;
    default: return &MFAudioFormat_PCM;
    }
}

static enum AVPixelFormat pix_of(const GUID *subtype)
{
    if (IsEqualGUID(subtype, &MFVideoFormat_NV12)) return AV_PIX_FMT_NV12;
    if (IsEqualGUID(subtype, &MFVideoFormat_YV12) || IsEqualGUID(subtype, &MFVideoFormat_I420) ||
        IsEqualGUID(subtype, &MFVideoFormat_IYUV)) return AV_PIX_FMT_YUV420P;
    if (IsEqualGUID(subtype, &MFVideoFormat_YUY2)) return AV_PIX_FMT_YUYV422;
    if (IsEqualGUID(subtype, &MFVideoFormat_RGB32)) return AV_PIX_FMT_BGR0;
    if (IsEqualGUID(subtype, &MFVideoFormat_ARGB32)) return AV_PIX_FMT_BGRA;
    return AV_PIX_FMT_NONE;
}

static void make_native_types(reader *r)
{
    if (r->av_index[VIDEO] >= 0) {
        AVStream *st = r->fmt->streams[r->av_index[VIDEO]];
        AVRational fr = st->avg_frame_rate.num ? st->avg_frame_rate : st->r_frame_rate;
        if (!fr.num || !fr.den) fr = (AVRational){30, 1};
        r->width = st->codecpar->width;
        r->height = st->codecpar->height;
        MFCreateMediaType(&r->native[VIDEO]);
        IMFMediaType_SetGUID(r->native[VIDEO], &MF_MT_MAJOR_TYPE, &MFMediaType_Video);
        IMFMediaType_SetGUID(r->native[VIDEO], &MF_MT_SUBTYPE, video_subtype_of(st->codecpar->codec_id));
        IMFMediaType_SetUINT64(r->native[VIDEO], &MF_MT_FRAME_SIZE, ((UINT64)r->width << 32) | (UINT32)r->height);
        IMFMediaType_SetUINT64(r->native[VIDEO], &MF_MT_FRAME_RATE, ((UINT64)fr.num << 32) | (UINT32)fr.den);
        IMFMediaType_SetUINT64(r->native[VIDEO], &MF_MT_PIXEL_ASPECT_RATIO, ((UINT64)1 << 32) | 1);
        IMFMediaType_SetUINT32(r->native[VIDEO], &MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
        r->out_subtype[VIDEO] = MFVideoFormat_NV12;
    }
    if (r->av_index[AUDIO] >= 0) {
        AVStream *st = r->fmt->streams[r->av_index[AUDIO]];
        int channels = st->codecpar->ch_layout.nb_channels ? st->codecpar->ch_layout.nb_channels : 2;
        MFCreateMediaType(&r->native[AUDIO]);
        IMFMediaType_SetGUID(r->native[AUDIO], &MF_MT_MAJOR_TYPE, &MFMediaType_Audio);
        IMFMediaType_SetGUID(r->native[AUDIO], &MF_MT_SUBTYPE, audio_subtype_of(st->codecpar->codec_id));
        IMFMediaType_SetUINT32(r->native[AUDIO], &MF_MT_AUDIO_NUM_CHANNELS, (UINT32)channels);
        IMFMediaType_SetUINT32(r->native[AUDIO], &MF_MT_AUDIO_SAMPLES_PER_SECOND, (UINT32)st->codecpar->sample_rate);
        IMFMediaType_SetUINT32(r->native[AUDIO], &MF_MT_AUDIO_BITS_PER_SAMPLE, 16);
        r->out_subtype[AUDIO] = MFAudioFormat_PCM;
    }
}

/* The type a stream delivers in: what the game set, filled in from the file. */
static void fill_current(reader *r, int s, IMFMediaType *asked)
{
    IMFMediaType *t;
    GUID subtype;
    MFCreateMediaType(&t);
    IMFMediaType_CopyAllItems(r->native[s], (IMFAttributes *)t);
    if (asked)
        IMFMediaType_CopyAllItems(asked, (IMFAttributes *)t);
    if (s == VIDEO) {
        if (FAILED(IMFMediaType_GetGUID(t, &MF_MT_SUBTYPE, &subtype)) || pix_of(&subtype) == AV_PIX_FMT_NONE)
            subtype = MFVideoFormat_NV12;
        IMFMediaType_SetGUID(t, &MF_MT_SUBTYPE, &subtype);
        IMFMediaType_SetUINT64(t, &MF_MT_FRAME_SIZE, ((UINT64)r->width << 32) | (UINT32)r->height);
        UINT32 bpp = IsEqualGUID(&subtype, &MFVideoFormat_RGB32) || IsEqualGUID(&subtype, &MFVideoFormat_ARGB32) ? 4
                   : IsEqualGUID(&subtype, &MFVideoFormat_YUY2) ? 2 : 1;
        IMFMediaType_SetUINT32(t, &MF_MT_DEFAULT_STRIDE, (UINT32)r->width * bpp);
        IMFMediaType_SetUINT32(t, &MF_MT_ALL_SAMPLES_INDEPENDENT, TRUE);
        r->out_subtype[VIDEO] = subtype;
    } else {
        if (FAILED(IMFMediaType_GetGUID(t, &MF_MT_SUBTYPE, &subtype)) ||
            (!IsEqualGUID(&subtype, &MFAudioFormat_Float) && !IsEqualGUID(&subtype, &MFAudioFormat_PCM)))
            subtype = MFAudioFormat_PCM;
        UINT32 channels = 2, rate = 48000;
        IMFMediaType_GetUINT32(t, &MF_MT_AUDIO_NUM_CHANNELS, &channels);
        IMFMediaType_GetUINT32(t, &MF_MT_AUDIO_SAMPLES_PER_SECOND, &rate);
        UINT32 bits = IsEqualGUID(&subtype, &MFAudioFormat_Float) ? 32 : 16;
        IMFMediaType_SetGUID(t, &MF_MT_SUBTYPE, &subtype);
        IMFMediaType_SetUINT32(t, &MF_MT_AUDIO_BITS_PER_SAMPLE, bits);
        IMFMediaType_SetUINT32(t, &MF_MT_AUDIO_BLOCK_ALIGNMENT, channels * bits / 8);
        IMFMediaType_SetUINT32(t, &MF_MT_AUDIO_AVG_BYTES_PER_SECOND, rate * channels * bits / 8);
        r->out_subtype[AUDIO] = subtype;
        if (r->swr)
            swr_free(&r->swr);
    }
    if (r->current[s])
        IMFMediaType_Release(r->current[s]);
    r->current[s] = t;
}

/* -- decoding ---------------------------------------------------------------- */
static int open_decoder(reader *r, int s)
{
    AVStream *st = r->fmt->streams[r->av_index[s]];
    const AVCodec *codec = avcodec_find_decoder(st->codecpar->codec_id);
    if (!codec || !(r->dec[s] = avcodec_alloc_context3(codec)))
        return -1;
    avcodec_parameters_to_context(r->dec[s], st->codecpar);
    r->dec[s]->pkt_timebase = st->time_base;
    r->dec[s]->thread_count = s == VIDEO ? 3 : 1;
    if (avcodec_open2(r->dec[s], codec, NULL) < 0) {
        avcodec_free_context(&r->dec[s]);
        return -1;
    }
    return 0;
}

static int64_t to_100ns(reader *r, int s, int64_t pts)
{
    AVStream *st = r->fmt->streams[r->av_index[s]];
    int64_t start = st->start_time != AV_NOPTS_VALUE ? st->start_time : 0;
    return av_rescale_q(pts - start, st->time_base, (AVRational){1, 10000000});
}

static HRESULT video_sample(reader *r, AVFrame *f, IMFSample **out)
{
    enum AVPixelFormat want = pix_of(&r->out_subtype[VIDEO]);
    const int w = r->width ? r->width : f->width, h = r->height ? r->height : f->height;
    const int cw = (w + 1) / 2, ch = (h + 1) / 2;
    DWORD size;
    switch (want) {
    case AV_PIX_FMT_NV12: size = (DWORD)(w * h + 2 * cw * ch); break;
    case AV_PIX_FMT_YUV420P: size = (DWORD)(w * h + 2 * cw * ch); break;
    case AV_PIX_FMT_YUYV422: size = (DWORD)(w * 2 * h); break;
    default: size = (DWORD)(w * 4 * h); break;
    }
    if (!r->sws || r->sws_w != f->width || r->sws_h != f->height || r->sws_in != f->format || r->sws_out != want) {
        sws_freeContext(r->sws);
        r->sws = sws_getContext(f->width, f->height, (enum AVPixelFormat)f->format, w, h, want, SWS_BILINEAR, NULL,
                                NULL, NULL);
        r->sws_w = f->width, r->sws_h = f->height, r->sws_in = f->format, r->sws_out = want;
        if (!r->sws)
            return E_FAIL;
    }
    IMFMediaBuffer *buffer;
    BYTE *p;
    if (FAILED(MFCreateMemoryBuffer(size, &buffer)))
        return E_OUTOFMEMORY;
    IMFMediaBuffer_Lock(buffer, &p, NULL, NULL);
    uint8_t *dst[4] = {0};
    int stride[4] = {0};
    switch (want) {
    case AV_PIX_FMT_NV12:
        dst[0] = p, stride[0] = w, dst[1] = p + w * h, stride[1] = 2 * cw;
        break;
    case AV_PIX_FMT_YUV420P: {
        uint8_t *u = p + w * h, *v = u + cw * ch;
        if (IsEqualGUID(&r->out_subtype[VIDEO], &MFVideoFormat_YV12)) { uint8_t *t = u; u = v; v = t; }
        dst[0] = p, stride[0] = w, dst[1] = u, stride[1] = cw, dst[2] = v, stride[2] = cw;
        break;
    }
    case AV_PIX_FMT_YUYV422: dst[0] = p, stride[0] = 2 * w; break;
    default: dst[0] = p, stride[0] = 4 * w; break;
    }
    sws_scale(r->sws, (const uint8_t *const *)f->data, f->linesize, 0, f->height, dst, stride);
    IMFMediaBuffer_Unlock(buffer);
    IMFMediaBuffer_SetCurrentLength(buffer, size);
    IMFSample *sample;
    MFCreateSample(&sample);
    IMFSample_AddBuffer(sample, buffer);
    IMFMediaBuffer_Release(buffer);
    int64_t t = f->best_effort_timestamp != AV_NOPTS_VALUE ? to_100ns(r, VIDEO, f->best_effort_timestamp)
                                                            : r->next_pts[VIDEO];
    AVStream *st = r->fmt->streams[r->av_index[VIDEO]];
    AVRational fr = st->avg_frame_rate.num ? st->avg_frame_rate : (AVRational){30, 1};
    int64_t d = f->duration > 0 ? av_rescale_q(f->duration, st->time_base, (AVRational){1, 10000000})
                                : av_rescale(10000000, fr.den, fr.num);
    IMFSample_SetSampleTime(sample, t);
    IMFSample_SetSampleDuration(sample, d);
    r->next_pts[VIDEO] = t + d;
    *out = sample;
    return S_OK;
}

static HRESULT audio_sample(reader *r, AVFrame *f, IMFSample **out)
{
    UINT32 channels = 2, rate = 48000;
    IMFMediaType_GetUINT32(r->current[AUDIO], &MF_MT_AUDIO_NUM_CHANNELS, &channels);
    IMFMediaType_GetUINT32(r->current[AUDIO], &MF_MT_AUDIO_SAMPLES_PER_SECOND, &rate);
    const int is_float = IsEqualGUID(&r->out_subtype[AUDIO], &MFAudioFormat_Float);
    const enum AVSampleFormat fmt = is_float ? AV_SAMPLE_FMT_FLT : AV_SAMPLE_FMT_S16;
    if (!r->swr) {
        AVChannelLayout out_layout;
        av_channel_layout_default(&out_layout, (int)channels);
        if (swr_alloc_set_opts2(&r->swr, &out_layout, fmt, (int)rate, &f->ch_layout, (enum AVSampleFormat)f->format,
                                f->sample_rate, 0, NULL) < 0 || swr_init(r->swr) < 0)
            return E_FAIL;
    }
    const int bytes = (int)channels * (is_float ? 4 : 2);
    const int max = swr_get_out_samples(r->swr, f->nb_samples) + 32;
    IMFMediaBuffer *buffer;
    BYTE *p;
    if (FAILED(MFCreateMemoryBuffer((DWORD)(max * bytes), &buffer)))
        return E_OUTOFMEMORY;
    IMFMediaBuffer_Lock(buffer, &p, NULL, NULL);
    uint8_t *dst[1] = {p};
    int n = swr_convert(r->swr, dst, max, (const uint8_t **)f->extended_data, f->nb_samples);
    IMFMediaBuffer_Unlock(buffer);
    if (n < 0) n = 0;
    IMFMediaBuffer_SetCurrentLength(buffer, (DWORD)(n * bytes));
    IMFSample *sample;
    MFCreateSample(&sample);
    IMFSample_AddBuffer(sample, buffer);
    IMFMediaBuffer_Release(buffer);
    int64_t t = f->best_effort_timestamp != AV_NOPTS_VALUE ? to_100ns(r, AUDIO, f->best_effort_timestamp)
                                                            : r->next_pts[AUDIO];
    int64_t d = av_rescale(n, 10000000, rate);
    IMFSample_SetSampleTime(sample, t);
    IMFSample_SetSampleDuration(sample, d);
    r->next_pts[AUDIO] = t + d;
    *out = sample;
    return S_OK;
}

/* A stream is decoded when it exists, is selected and (audio) has a type. */
static int active(reader *r, int s)
{
    return r->dec[s] && r->selected[s] && (s == VIDEO || r->typed[s]);
}

static int stream_for_packet(reader *r, const AVPacket *pkt)
{
    for (int s = 0; s < STREAMS; s++)
        if (r->av_index[s] == pkt->stream_index)
            return s;
    return -1;
}

static void queue_clear(queue *q)
{
    while (q->count) {
        av_packet_free(&q->items[q->head]);
        q->head = (q->head + 1) % QUEUE;
        q->count--;
    }
    q->head = 0;
}

/* Next decoded sample: of stream want (or of any active stream when want < 0).
 * S_OK with *out NULL and *ended set means that stream has ended. */
static HRESULT next_sample(reader *r, int want, int *got_stream, IMFSample **out, int *ended)
{
    *out = NULL;
    *ended = 0;
    for (int guard = 0; guard < 100000; guard++) {
        /* frames already decoded */
        for (int s = 0; s < STREAMS; s++) {
            if (!active(r, s) || (want >= 0 && s != want) || r->drained[s])
                continue;
            int rc = avcodec_receive_frame(r->dec[s], r->frame);
            if (rc == 0) {
                HRESULT hr = s == VIDEO ? video_sample(r, r->frame, out) : audio_sample(r, r->frame, out);
                av_frame_unref(r->frame);
                *got_stream = s;
                return hr;
            }
            if (rc == AVERROR_EOF)
                r->drained[s] = 1;
        }
        /* all wanted streams done */
        int done = 1;
        for (int s = 0; s < STREAMS; s++)
            if (active(r, s) && (want < 0 || s == want) && !r->drained[s])
                done = 0;
        if (done) {
            *ended = 1;
            *got_stream = want >= 0 ? want : VIDEO;
            return S_OK;
        }
        /* feed: a held packet of the wanted stream, else the file */
        AVPacket *pkt = NULL;
        if (want >= 0 && r->held[want].count) {
            queue *q = &r->held[want];
            pkt = q->items[q->head];
            q->head = (q->head + 1) % QUEUE;
            q->count--;
        } else if (!r->eof) {
            if (av_read_frame(r->fmt, r->packet) < 0) {
                r->eof = 1;
                for (int s = 0; s < STREAMS; s++)
                    if (r->dec[s])
                        avcodec_send_packet(r->dec[s], NULL);
                continue;
            }
            pkt = av_packet_clone(r->packet);
            av_packet_unref(r->packet);
        } else {
            /* file read out and the decoders flushed */
            *ended = 1;
            *got_stream = want >= 0 ? want : VIDEO;
            return S_OK;
        }
        int s = stream_for_packet(r, pkt);
        if (s < 0 || !active(r, s)) {
            av_packet_free(&pkt);
            continue;
        }
        if (want >= 0 && s != want) {
            queue *q = &r->held[s];
            if (q->count == QUEUE) {
                av_packet_free(&q->items[q->head]);
                q->head = (q->head + 1) % QUEUE;
                q->count--;
            }
            q->items[(q->head + q->count) % QUEUE] = pkt;
            q->count++;
            continue;
        }
        avcodec_send_packet(r->dec[s], pkt);
        av_packet_free(&pkt);
    }
    return E_FAIL;
}

/* -- IMFSourceReader ------------------------------------------------------------ */
static HRESULT WINAPI r_QueryInterface(IMFSourceReader *iface, REFIID riid, void **out)
{
    if (IsEqualIID(riid, &IID_IMFSourceReader) || IsEqualIID(riid, &IID_IUnknown)) {
        *out = iface;
        IMFSourceReader_AddRef(iface);
        return S_OK;
    }
    *out = NULL;
    return E_NOINTERFACE;
}

static ULONG WINAPI r_AddRef(IMFSourceReader *iface)
{
    return InterlockedIncrement(&impl(iface)->refcount);
}

static ULONG WINAPI r_Release(IMFSourceReader *iface)
{
    reader *r = impl(iface);
    ULONG n = InterlockedDecrement(&r->refcount);
    if (n)
        return n;
    for (int s = 0; s < STREAMS; s++) {
        if (r->native[s]) IMFMediaType_Release(r->native[s]);
        if (r->current[s]) IMFMediaType_Release(r->current[s]);
        avcodec_free_context(&r->dec[s]);
        queue_clear(&r->held[s]);
    }
    sws_freeContext(r->sws);
    swr_free(&r->swr);
    av_frame_free(&r->frame);
    av_packet_free(&r->packet);
    if (r->fmt) avformat_close_input(&r->fmt);
    if (r->avio) {
        av_freep(&r->avio->buffer);
        avio_context_free(&r->avio);
    }
    if (r->bytestream) IMFByteStream_Release(r->bytestream);
    if (r->file && r->file != INVALID_HANDLE_VALUE) CloseHandle(r->file);
    if (r->callback) IMFSourceReaderCallback_Release(r->callback);
    free(r->path);
    DeleteCriticalSection(&r->cs);
    free(r);
    return 0;
}

static HRESULT WINAPI r_GetStreamSelection(IMFSourceReader *iface, DWORD index, BOOL *selected)
{
    reader *r = impl(iface);
    int s = stream_of(r, index);
    if (s < 0) return MF_E_INVALIDSTREAMNUMBER;
    *selected = r->selected[s];
    return S_OK;
}

static HRESULT WINAPI r_SetStreamSelection(IMFSourceReader *iface, DWORD index, BOOL selected)
{
    reader *r = impl(iface);
    EnterCriticalSection(&r->cs);
    if (index == (DWORD)MF_SOURCE_READER_ALL_STREAMS) {
        for (int s = 0; s < STREAMS; s++) r->selected[s] = selected;
        LeaveCriticalSection(&r->cs);
        return S_OK;
    }
    int s = stream_of(r, index);
    if (s >= 0) r->selected[s] = selected;
    LeaveCriticalSection(&r->cs);
    return s < 0 ? MF_E_INVALIDSTREAMNUMBER : S_OK;
}

static HRESULT WINAPI r_GetNativeMediaType(IMFSourceReader *iface, DWORD index, DWORD type_index, IMFMediaType **type)
{
    reader *r = impl(iface);
    int s = stream_of(r, index);
    if (s < 0) return MF_E_INVALIDSTREAMNUMBER;
    if (type_index) return MF_E_NO_MORE_TYPES;
    *type = r->native[s];
    IMFMediaType_AddRef(*type);
    return S_OK;
}

static HRESULT WINAPI r_GetCurrentMediaType(IMFSourceReader *iface, DWORD index, IMFMediaType **type)
{
    reader *r = impl(iface);
    int s = stream_of(r, index);
    if (s < 0) return MF_E_INVALIDSTREAMNUMBER;
    EnterCriticalSection(&r->cs);
    if (!r->current[s]) fill_current(r, s, NULL);
    *type = r->current[s];
    IMFMediaType_AddRef(*type);
    LeaveCriticalSection(&r->cs);
    return S_OK;
}

static HRESULT WINAPI r_SetCurrentMediaType(IMFSourceReader *iface, DWORD index, DWORD *reserved, IMFMediaType *type)
{
    reader *r = impl(iface);
    int s = stream_of(r, index);
    (void)reserved;
    if (s < 0) return MF_E_INVALIDSTREAMNUMBER;
    if (!type) return E_POINTER;
    EnterCriticalSection(&r->cs);
    fill_current(r, s, type);
    r->typed[s] = TRUE;
    GUID sub = r->out_subtype[s];
    LeaveCriticalSection(&r->cs);
    trace("stream %d type set: %08lx\n", s, sub.Data1);
    return S_OK;
}

static HRESULT WINAPI r_SetCurrentPosition(IMFSourceReader *iface, REFGUID format, REFPROPVARIANT position)
{
    reader *r = impl(iface);
    static const GUID null_guid;
    if (!IsEqualGUID(format, &null_guid) || position->vt != VT_I8) return MF_E_UNSUPPORTED_TIME_FORMAT;
    if (!r->fmt) return S_OK;
    EnterCriticalSection(&r->cs);
    int base = r->av_index[VIDEO] >= 0 ? r->av_index[VIDEO] : r->av_index[AUDIO];
    if (base >= 0) {
        AVStream *st = r->fmt->streams[base];
        int64_t start = st->start_time != AV_NOPTS_VALUE ? st->start_time : 0;
        int64_t ts = av_rescale_q(position->hVal.QuadPart, (AVRational){1, 10000000}, st->time_base) + start;
        av_seek_frame(r->fmt, base, ts, AVSEEK_FLAG_BACKWARD);
    }
    for (int s = 0; s < STREAMS; s++) {
        if (r->dec[s]) avcodec_flush_buffers(r->dec[s]);
        queue_clear(&r->held[s]);
        r->drained[s] = 0;
        r->next_pts[s] = position->hVal.QuadPart;
    }
    r->eof = 0;
    LeaveCriticalSection(&r->cs);
    return S_OK;
}

static HRESULT read_one(reader *r, DWORD index, DWORD *actual, DWORD *flags, LONGLONG *timestamp, IMFSample **sample)
{
    int s = -1, ended = 0, got = 0;
    HRESULT hr;
    *sample = NULL;
    *flags = 0;
    if (timestamp) *timestamp = 0;
    if (index != (DWORD)MF_SOURCE_READER_ANY_STREAM && (s = stream_of(r, index)) < 0)
        return MF_E_INVALIDSTREAMNUMBER;
    if (!r->fmt) {
        *flags = MF_SOURCE_READERF_ENDOFSTREAM;
        if (actual) *actual = s < 0 ? 0 : (DWORD)s;
        return S_OK;
    }
    EnterCriticalSection(&r->cs);
    hr = next_sample(r, s, &got, sample, &ended);
    LeaveCriticalSection(&r->cs);
    if (actual) *actual = (DWORD)got;
    if (FAILED(hr) || ended) {
        *flags = MF_SOURCE_READERF_ENDOFSTREAM;
        if (*sample) { IMFSample_Release(*sample); *sample = NULL; }
        return S_OK;
    }
    if (timestamp) IMFSample_GetSampleTime(*sample, timestamp);
    return S_OK;
}

typedef struct {
    reader *r;
    DWORD index;
    BOOL flush;
} pending;

static DWORD WINAPI deliver(void *arg)
{
    pending *p = arg;
    reader *r = p->r;
    if (p->flush) {
        IMFSourceReaderCallback_OnFlush(r->callback, p->index);
    } else {
        DWORD actual = 0, flags = 0;
        LONGLONG ts = 0;
        IMFSample *sample = NULL;
        HRESULT hr = read_one(r, p->index, &actual, &flags, &ts, &sample);
        IMFSourceReaderCallback_OnReadSample(r->callback, hr, actual, flags, ts, sample);
        if (sample) IMFSample_Release(sample);
    }
    IMFSourceReader_Release(&r->IMFSourceReader_iface);
    free(p);
    return 0;
}

static HRESULT post(reader *r, DWORD index, BOOL flush)
{
    pending *p = malloc(sizeof *p);
    HANDLE t;
    if (!p) return E_OUTOFMEMORY;
    p->r = r, p->index = index, p->flush = flush;
    IMFSourceReader_AddRef(&r->IMFSourceReader_iface);
    if (!(t = CreateThread(NULL, 0, deliver, p, 0, NULL))) {
        IMFSourceReader_Release(&r->IMFSourceReader_iface);
        free(p);
        return E_FAIL;
    }
    CloseHandle(t);
    return S_OK;
}

static HRESULT WINAPI r_ReadSample(IMFSourceReader *iface, DWORD index, DWORD flags, DWORD *actual_index,
                                   DWORD *stream_flags, LONGLONG *timestamp, IMFSample **sample)
{
    reader *r = impl(iface);
    (void)flags;
    if (r->callback) {
        if (actual_index || stream_flags || timestamp || sample) return E_INVALIDARG;
        return post(r, index, FALSE);
    }
    if (!stream_flags || !sample) return E_POINTER;
    return read_one(r, index, actual_index, stream_flags, timestamp, sample);
}

static HRESULT WINAPI r_Flush(IMFSourceReader *iface, DWORD index)
{
    reader *r = impl(iface);
    EnterCriticalSection(&r->cs);
    for (int s = 0; s < STREAMS; s++)
        queue_clear(&r->held[s]);
    LeaveCriticalSection(&r->cs);
    return r->callback ? post(r, index, TRUE) : S_OK;
}

static HRESULT WINAPI r_GetServiceForStream(IMFSourceReader *iface, DWORD index, REFGUID service, REFIID riid,
                                            void **object)
{
    (void)iface; (void)index; (void)service; (void)riid;
    *object = NULL;
    return MF_E_UNSUPPORTED_SERVICE;
}

static HRESULT WINAPI r_GetPresentationAttribute(IMFSourceReader *iface, DWORD index, REFGUID guid,
                                                 PROPVARIANT *value)
{
    reader *r = impl(iface);
    (void)index;
    PropVariantInit(value);
    if (IsEqualGUID(guid, &MF_PD_DURATION)) {
        value->vt = VT_UI8;
        value->uhVal.QuadPart = r->fmt && r->fmt->duration > 0 ? (ULONGLONG)r->fmt->duration * 10 : 0;
        return S_OK;
    }
    if (IsEqualGUID(guid, &MF_SOURCE_READER_MEDIASOURCE_CHARACTERISTICS)) {
        value->vt = VT_UI4;
        value->ulVal = MFMEDIASOURCE_CAN_SEEK | MFMEDIASOURCE_CAN_PAUSE;
        return S_OK;
    }
    if (IsEqualGUID(guid, &PD_TOTAL_FILE_SIZE) && r->bytestream) {
        QWORD length = 0;
        IMFByteStream_GetLength(r->bytestream, &length);
        value->vt = VT_UI8;
        value->uhVal.QuadPart = length;
        return S_OK;
    }
    return MF_E_ATTRIBUTENOTFOUND;
}

static IMFSourceReaderVtbl reader_vtbl = {
    r_QueryInterface, r_AddRef, r_Release, r_GetStreamSelection, r_SetStreamSelection, r_GetNativeMediaType,
    r_GetCurrentMediaType, r_SetCurrentMediaType, r_SetCurrentPosition, r_ReadSample, r_Flush,
    r_GetServiceForStream, r_GetPresentationAttribute,
};

static int open_input(reader *r)
{
    const int size = 1 << 16;
    unsigned char *buf = av_malloc(size);
    if (!buf || !(r->avio = avio_alloc_context(buf, size, 0, r, io_read, NULL, io_seek)))
        return -1;
    if (!(r->fmt = avformat_alloc_context()))
        return -1;
    r->fmt->pb = r->avio;
    r->fmt->flags |= AVFMT_FLAG_CUSTOM_IO;
    if (avformat_open_input(&r->fmt, NULL, NULL, NULL) < 0) {
        r->fmt = NULL;
        return -1;
    }
    if (avformat_find_stream_info(r->fmt, NULL) < 0)
        trace("find_stream_info failed, carrying on\n");
    r->av_index[VIDEO] = av_find_best_stream(r->fmt, AVMEDIA_TYPE_VIDEO, -1, -1, NULL, 0);
    r->av_index[AUDIO] = av_find_best_stream(r->fmt, AVMEDIA_TYPE_AUDIO, -1, -1, NULL, 0);
    for (int s = 0; s < STREAMS; s++) {
        if (r->av_index[s] < 0) { r->av_index[s] = -1; continue; }
        if (open_decoder(r, s) < 0) {
            trace("no decoder for stream %d (codec %s)\n", s,
                  avcodec_get_name(r->fmt->streams[r->av_index[s]]->codecpar->codec_id));
            r->av_index[s] = -1;
        }
    }
    if (r->av_index[VIDEO] < 0 && r->av_index[AUDIO] < 0)
        return -1;
    return 0;
}

static HRESULT create_reader(IMFByteStream *stream, const WCHAR *url, IMFAttributes *attributes,
                             IMFSourceReader **out, const char *what)
{
    reader *r;
    if (!out) return E_POINTER;
    *out = NULL;
    if (!(r = calloc(1, sizeof *r))) return E_OUTOFMEMORY;
    r->IMFSourceReader_iface.lpVtbl = &reader_vtbl;
    r->refcount = 1;
    InitializeCriticalSection(&r->cs);
    r->av_index[VIDEO] = r->av_index[AUDIO] = -1;
    r->file = INVALID_HANDLE_VALUE;
    for (int s = 0; s < STREAMS; s++) r->selected[s] = TRUE;
    if (attributes)
        IMFAttributes_GetUnknown(attributes, &MF_SOURCE_READER_ASYNC_CALLBACK, &IID_IMFSourceReaderCallback,
                                 (void **)&r->callback);
    if (stream) {
        r->bytestream = stream;
        IMFByteStream_AddRef(stream);
    } else if (url) {
        const WCHAR *p = !wcsncmp(url, L"file:///", 8) ? url + 8 : url;
        r->file = CreateFileW(p, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    }
    r->frame = av_frame_alloc();
    r->packet = av_packet_alloc();
    if ((r->bytestream || r->file != INVALID_HANDLE_VALUE) && open_input(r) == 0) {
        make_native_types(r);
        AVStream *v = r->av_index[VIDEO] >= 0 ? r->fmt->streams[r->av_index[VIDEO]] : NULL;
        AVStream *a = r->av_index[AUDIO] >= 0 ? r->fmt->streams[r->av_index[AUDIO]] : NULL;
        trace("%s: %s, video %s %dx%d, audio %s %d Hz, %.2f s, %s\n", what, r->fmt->iformat->name,
              v ? avcodec_get_name(v->codecpar->codec_id) : "-", v ? v->codecpar->width : 0, v ? v->codecpar->height : 0,
              a ? avcodec_get_name(a->codecpar->codec_id) : "-", a ? a->codecpar->sample_rate : 0,
              r->fmt->duration > 0 ? r->fmt->duration / 1e6 : 0.0, r->callback ? "async" : "sync");
    } else {
        /* Unreadable: one video stream that ends at once. */
        trace("%s: cannot open, the reader ends at once\n", what);
        if (r->fmt) avformat_close_input(&r->fmt);
        r->fmt = NULL;
        r->width = 1280, r->height = 720;
        MFCreateMediaType(&r->native[VIDEO]);
        IMFMediaType_SetGUID(r->native[VIDEO], &MF_MT_MAJOR_TYPE, &MFMediaType_Video);
        IMFMediaType_SetGUID(r->native[VIDEO], &MF_MT_SUBTYPE, &MFVideoFormat_NV12);
        IMFMediaType_SetUINT64(r->native[VIDEO], &MF_MT_FRAME_SIZE, ((UINT64)1280 << 32) | 720);
        IMFMediaType_SetUINT64(r->native[VIDEO], &MF_MT_FRAME_RATE, ((UINT64)30 << 32) | 1);
        r->out_subtype[VIDEO] = MFVideoFormat_NV12;
    }
    *out = &r->IMFSourceReader_iface;
    return S_OK;
}

__declspec(dllexport) HRESULT WINAPI MFCreateSourceReaderFromByteStream(IMFByteStream *stream,
                                                                        IMFAttributes *attributes,
                                                                        IMFSourceReader **reader)
{
    return create_reader(stream, NULL, attributes, reader, "byte stream");
}

__declspec(dllexport) HRESULT WINAPI MFCreateSourceReaderFromURL(const WCHAR *url, IMFAttributes *attributes,
                                                                 IMFSourceReader **reader)
{
    return create_reader(NULL, url, attributes, reader, "URL");
}

__declspec(dllexport) HRESULT WINAPI MFCreateSourceReaderFromMediaSource(IMFMediaSource *source,
                                                                         IMFAttributes *attributes,
                                                                         IMFSourceReader **reader)
{
    (void)source;
    return create_reader(NULL, NULL, attributes, reader, "media source");
}

__declspec(dllexport) HRESULT WINAPI MFCreateSinkWriterFromURL(const WCHAR *url, IMFByteStream *stream,
                                                               IMFAttributes *attributes, IMFSinkWriter **writer)
{
    (void)url; (void)stream; (void)attributes;
    if (writer) *writer = NULL;
    return E_NOTIMPL;
}

__declspec(dllexport) HRESULT WINAPI MFCreateSinkWriterFromMediaSink(IMFMediaSink *sink, IMFAttributes *attributes,
                                                                     IMFSinkWriter **writer)
{
    (void)sink; (void)attributes;
    if (writer) *writer = NULL;
    return E_NOTIMPL;
}

__declspec(dllexport) HRESULT WINAPI DllGetClassObject(REFCLSID clsid, REFIID riid, void **out)
{
    (void)clsid; (void)riid;
    *out = NULL;
    return CLASS_E_CLASSNOTAVAILABLE;
}

__declspec(dllexport) HRESULT WINAPI DllCanUnloadNow(void)
{
    return S_FALSE;
}

BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, void *reserved)
{
    (void)instance; (void)reserved;
    if (reason == DLL_PROCESS_ATTACH) {
        InitializeCriticalSection(&log_cs);
        av_log_set_level(AV_LOG_ERROR);
    }
    return TRUE;
}
