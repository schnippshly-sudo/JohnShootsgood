// Native x64 Bink compatibility layer adapted from jm2/kisakcod's FFmpeg
// video decoder (scripts/client_media.cmake, r_bink_ffmpeg.cpp). This target
// defines the engine-facing Bink calls locally and links no binkw32 binary.
// FFmpeg decodes file-backed and bounded memory-backed BIK streams, preserves
// the engine's five selected audio tracks and mix-bin volumes, and sends PCM
// to isolated OpenAL sources. Video timing follows the selected audio track
// while it plays, then returns to the movie clock when that track ends.
//
// Background reads are synchronous, so the existing database-thread handoff
// remains active only around the engine's existing file and RawFile callbacks.

#ifndef __RADINEXE__
#define __RADINEXE__
#endif
#include <binklib/bink.h>
#include <gfx_d3d/r_bink_ffmpeg.h>
#include <qcommon/qcommon.h>
#include <sound/snd_local.h>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/channel_layout.h>
#include <libavutil/mathematics.h>
#include <libswresample/swresample.h>
}

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <memory>
#include <new>
#include <vector>

namespace
{
constexpr U32 kAlphaFlag = 0x00100000; // video flags: the file carries an alpha plane
constexpr int kMaxAudioTracks = SND_CINEMATIC_TRACK_COUNT;
constexpr int kOutputSampleRate = 48000;
constexpr AVSampleFormat kOutputSampleFormat = AV_SAMPLE_FMT_S16;

struct MemoryInput
{
    const uint8_t *data = nullptr;
    size_t size = 0;
    size_t offset = 0;
};

struct AudioTrack
{
    AVCodecContext *codec = nullptr;
    SwrContext *resampler = nullptr;
    AVFrame *frame = nullptr;
    int stream = -1;
    int id = -1;
    int64_t submittedSamples = 0;
    uint64_t durationSamples = 0;
    S32 mixBins[8] = {32768, 32768, 32768, 32768, 32768, 32768, 32768, 32768};
    float volume = 1.0f;
};

thread_local U32 s_trackCount = kMaxAudioTracks;
thread_local U32 s_trackIds[kMaxAudioTracks] = {0, 1, 2, 3, 4};

// BinkGetError's text: always a literal, so no buffer to fill.
thread_local const char *s_error = "";

void SetError(const char *text)
{
    s_error = text;
}

using Clock = std::chrono::steady_clock;

// BINK comes first, so an HBINK is also a Movie.
struct Movie
{
    BINK bink;
    AVFormatContext *format = nullptr;
    AVIOContext *io = nullptr;
    MemoryInput memory;
    std::unique_ptr<uint8_t[]> memoryOwner;
    AVCodecContext *codec = nullptr;
    AVPacket *packet = nullptr;
    AVFrame *frame = nullptr;
    int stream = -1;
    AudioTrack audio[kMaxAudioTracks];
    int audioCount = 0;
    int clockTrack = -1;
    uint64_t audioDurationSamples = 0;
    bool audioOpen = false;
    bool audioEnded = false;
    bool soundOn = true;
    bool demuxEof = false;
    bool drainSent = false;
    U32 decoded = 0; // frames decoded since the start or the last rewind
    U32 totalDecoded = 0;
    bool hasRects = false;
    bool paused = false;
    Clock::time_point start;      // when frame 1 was due, shifted by pauses
    Clock::time_point pausedAt;
    Clock::time_point opened;
};

int ReadMemory(void *opaque, uint8_t *buffer, int bufferSize)
{
    auto *input = static_cast<MemoryInput *>(opaque);
    if (!input || !buffer || bufferSize <= 0)
        return AVERROR(EINVAL);
    if (input->offset >= input->size)
        return AVERROR_EOF;
    const size_t available = input->size - input->offset;
    const size_t count = std::min(available, static_cast<size_t>(bufferSize));
    std::memcpy(buffer, input->data + input->offset, count);
    input->offset += count;
    return static_cast<int>(count);
}

int64_t SeekMemory(void *opaque, int64_t offset, int whence)
{
    auto *input = static_cast<MemoryInput *>(opaque);
    if (!input)
        return AVERROR(EINVAL);
    if (whence & AVSEEK_SIZE)
        return input->size <= static_cast<size_t>(INT64_MAX) ? static_cast<int64_t>(input->size) : AVERROR(EOVERFLOW);
    whence &= ~AVSEEK_FORCE;
    int64_t base = 0;
    if (whence == SEEK_SET)
        base = 0;
    else if (whence == SEEK_CUR)
        base = static_cast<int64_t>(input->offset);
    else if (whence == SEEK_END)
        base = static_cast<int64_t>(input->size);
    else
        return AVERROR(EINVAL);
    if ((offset > 0 && base > INT64_MAX - offset) || (offset < 0 && offset < -base))
        return AVERROR(EINVAL);
    const int64_t target = base + offset;
    if (target < 0 || static_cast<uint64_t>(target) > input->size)
        return AVERROR(EINVAL);
    input->offset = static_cast<size_t>(target);
    return target;
}

bool IsSelectedTrack(int id)
{
    for (U32 i = 0; i < s_trackCount; ++i)
        if (s_trackIds[i] == static_cast<U32>(id))
            return true;
    return false;
}

void CloseMovie(Movie *movie)
{
    if (movie->audioOpen)
        SND_CinematicClose();
    for (AudioTrack &track : movie->audio)
    {
        av_frame_free(&track.frame);
        swr_free(&track.resampler);
        avcodec_free_context(&track.codec);
    }
    av_frame_free(&movie->frame);
    av_packet_free(&movie->packet);
    avcodec_free_context(&movie->codec);
    avformat_close_input(&movie->format);
    if (movie->io)
        avio_context_free(&movie->io);
    delete movie;
}

void TrackGains(const AudioTrack &track, float *left, float *right)
{
    const auto volume = [&track](int bin)
    {
        const float value = static_cast<float>(track.mixBins[bin]) / 32768.0f;
        return std::max(0.0f, std::min(value, 4.0f)) * track.volume;
    };
    switch (track.id)
    {
    case 0: *left = volume(0); *right = volume(1); break; // front left/right
    case 1: *left = *right = volume(2) * 0.70710678f; break; // center
    case 2: *left = *right = volume(3) * 0.5f; break; // LFE
    case 3: *left = volume(4); *right = volume(5); break; // rear left/right
    case 4: *left = volume(6); *right = volume(7); break; // side left/right
    default: *left = *right = track.volume; break;
    }
}

bool QueueAudioFrame(Movie *movie, AudioTrack *track)
{
    const int capacity = swr_get_out_samples(track->resampler, track->frame->nb_samples);
    if (capacity < 0 || capacity > kOutputSampleRate * 10)
    {
        SetError("Bink audio frame exceeds the decoder output limit");
        return false;
    }
    std::vector<int16_t> samples(static_cast<size_t>(capacity) * 2u);
    uint8_t *output[] = {reinterpret_cast<uint8_t *>(samples.data())};
    const int converted = swr_convert(track->resampler, output, capacity,
        const_cast<const uint8_t **>(track->frame->extended_data), track->frame->nb_samples);
    if (converted < 0)
    {
        SetError("FFmpeg couldn't convert a Bink audio frame");
        return false;
    }
    if (!converted)
        return true;

    int64_t startSample = track->submittedSamples;
    if (track->frame->pts != AV_NOPTS_VALUE)
    {
        const AVStream *stream = movie->format->streams[track->stream];
        const int64_t origin = stream->start_time == AV_NOPTS_VALUE ? 0 : stream->start_time;
        startSample = av_rescale_q(track->frame->pts - origin, stream->time_base, AVRational{1, kOutputSampleRate});
    }
    if (startSample < 0)
        startSample = 0;
    if (startSample > track->submittedSamples)
    {
        const int64_t silenceFrames = startSample - track->submittedSamples;
        if (silenceFrames > static_cast<int64_t>(kOutputSampleRate * 60))
        {
            SetError("Bink audio track has an invalid timestamp gap");
            return false;
        }
        static const std::vector<int16_t> silence(4096 * 2, 0);
        int64_t leftToQueue = silenceFrames;
        while (leftToQueue > 0)
        {
            const uint32_t block = static_cast<uint32_t>(std::min<int64_t>(leftToQueue, 4096));
            if (!SND_CinematicQueue(track->id, silence.data(), block))
            {
                SetError("OpenAL couldn't queue synchronized Bink audio silence");
                return false;
            }
            leftToQueue -= block;
        }
    }

    size_t trim = 0;
    if (startSample < track->submittedSamples)
        trim = static_cast<size_t>(std::min<int64_t>(track->submittedSamples - startSample, converted));
    if (trim < static_cast<size_t>(converted))
    {
        float leftGain = 1.0f;
        float rightGain = 1.0f;
        TrackGains(*track, &leftGain, &rightGain);
        if (!movie->soundOn)
            leftGain = rightGain = 0.0f;
        int16_t *out = samples.data() + trim * 2u;
        const size_t outputFrames = static_cast<size_t>(converted) - trim;
        for (size_t frame = 0; frame < outputFrames; ++frame)
        {
            out[frame * 2] = static_cast<int16_t>(std::max(-32768.0f, std::min(32767.0f, out[frame * 2] * leftGain)));
            out[frame * 2 + 1] = static_cast<int16_t>(std::max(-32768.0f, std::min(32767.0f, out[frame * 2 + 1] * rightGain)));
        }
        if (!SND_CinematicQueue(track->id, out, static_cast<uint32_t>(outputFrames)))
        {
            SetError("OpenAL couldn't queue decoded Bink audio");
            return false;
        }
    }
    track->submittedSamples = std::max(track->submittedSamples, startSample + converted);
    return true;
}

bool DecodeAudioPacket(Movie *movie, AudioTrack *track, const AVPacket *packet)
{
    if (avcodec_send_packet(track->codec, packet) < 0)
    {
        SetError("FFmpeg rejected a Bink audio packet");
        return false;
    }
    for (;;)
    {
        const int result = avcodec_receive_frame(track->codec, track->frame);
        if (result == AVERROR(EAGAIN) || result == AVERROR_EOF)
            return true;
        if (result < 0)
        {
            SetError("FFmpeg couldn't decode a Bink audio packet");
            return false;
        }
        const bool ok = QueueAudioFrame(movie, track);
        av_frame_unref(track->frame);
        if (!ok)
            return false;
    }
}

bool DrainAudio(Movie *movie)
{
    for (AudioTrack &track : movie->audio)
    {
        if (!track.codec)
            continue;
        if (avcodec_send_packet(track.codec, nullptr) < 0 && !movie->drainSent)
            return false;
        for (;;)
        {
            const int result = avcodec_receive_frame(track.codec, track.frame);
            if (result == AVERROR(EAGAIN) || result == AVERROR_EOF)
                break;
            if (result < 0)
            {
                SetError("FFmpeg couldn't drain a Bink audio track");
                return false;
            }
            const bool ok = QueueAudioFrame(movie, &track);
            av_frame_unref(track.frame);
            if (!ok)
                return false;
        }
    }
    return true;
}

// Decodes the next video frame while forwarding selected Bink audio tracks
// into their own OpenAL queues. This preserves the engine's five mix-bin buses.
bool DecodeNext(Movie *movie)
{
    for (;;)
    {
        const int got = avcodec_receive_frame(movie->codec, movie->frame);
        if (got == 0)
            return true;
        if (got != AVERROR(EAGAIN) && got != AVERROR_EOF)
        {
            SetError("FFmpeg couldn't decode a Bink video frame");
            return false;
        }
        if (movie->demuxEof)
        {
            if (!movie->drainSent)
            {
                movie->drainSent = true;
                if (avcodec_send_packet(movie->codec, nullptr) < 0 || !DrainAudio(movie))
                    return false;
                movie->audioEnded = true;
                continue;
            }
            return false;
        }
        const int read = av_read_frame(movie->format, movie->packet);
        if (read < 0)
        {
            movie->demuxEof = true;
            continue;
        }
        if (movie->packet->stream_index == movie->stream)
        {
            const int sent = avcodec_send_packet(movie->codec, movie->packet);
            av_packet_unref(movie->packet);
            if (sent < 0)
            {
                SetError("FFmpeg rejected a Bink video packet");
                return false;
            }
            continue;
        }
        for (AudioTrack &track : movie->audio)
        {
            if (track.stream == movie->packet->stream_index)
            {
                const bool ok = DecodeAudioPacket(movie, &track, movie->packet);
                av_packet_unref(movie->packet);
                if (!ok)
                    return false;
                break;
            }
        }
        av_packet_unref(movie->packet);
    }
}

bool Rewind(Movie *movie)
{
    if (av_seek_frame(movie->format, movie->stream, 0, AVSEEK_FLAG_BACKWARD) < 0)
        return false;
    avcodec_flush_buffers(movie->codec);
    for (AudioTrack &track : movie->audio)
    {
        if (!track.codec)
            continue;
        avcodec_flush_buffers(track.codec);
        swr_close(track.resampler);
        if (swr_init(track.resampler) < 0)
        {
            SetError("FFmpeg couldn't reset a Bink audio resampler");
            return false;
        }
        track.submittedSamples = 0;
    }
    if (movie->audioOpen && !SND_CinematicOpen(kOutputSampleRate))
    {
        SetError("OpenAL couldn't restart Bink audio after a loop");
        return false;
    }
    movie->audioEnded = false;
    movie->demuxEof = false;
    movie->drainSent = false;
    movie->decoded = 0;
    return true;
}

void CopyPlane(const BINKPLANE &plane, const uint8_t *src, int srcPitch, U32 width, U32 height, uint8_t fill)
{
    if (!plane.Buffer)
        return;
    uint8_t *dst = static_cast<uint8_t *>(plane.Buffer);
    for (U32 row = 0; row < height; ++row)
    {
        if (src)
            std::copy_n(src + static_cast<ptrdiff_t>(row) * srcPitch, width, dst);
        else
            std::fill_n(dst, width, fill);
        dst += plane.BufferPitch;
    }
}

Clock::time_point FrameDue(const Movie *movie, U32 frameNum)
{
    const int64_t usec = static_cast<int64_t>(frameNum - 1) * movie->bink.FrameRateDiv * 1000000 / movie->bink.FrameRate;
    return movie->start + std::chrono::microseconds(usec);
}

bool OpenCodec(Movie *movie, const AVCodec *decoder)
{
    movie->codec = avcodec_alloc_context3(decoder);
    movie->packet = av_packet_alloc();
    movie->frame = av_frame_alloc();
    return movie->codec && movie->packet && movie->frame
        && avcodec_parameters_to_context(movie->codec, movie->format->streams[movie->stream]->codecpar) >= 0
        && avcodec_open2(movie->codec, decoder, nullptr) >= 0;
}

// Opens the file and its video decoder; false (with the error set) on failure.
bool OpenDecoder(Movie *movie, const char *name, const void *memory, size_t memorySize)
{
    const AVInputFormat *binkFormat = av_find_input_format("bink");
    if (!binkFormat)
    {
        SetError("FFmpeg's Bink demuxer is unavailable");
        return false;
    }
    if (memory)
    {
        if (!memorySize || memorySize > static_cast<size_t>(INT64_MAX))
        {
            SetError("invalid memory-backed Bink file size");
            return false;
        }
        // Frontend raw files can belong to a zone released during a map
        // transition. The demuxer reads asynchronously across that transition.
        movie->memoryOwner.reset(new (std::nothrow) uint8_t[memorySize]);
        if (!movie->memoryOwner)
        {
            SetError("out of memory retaining the Bink movie");
            return false;
        }
        std::memcpy(movie->memoryOwner.get(), memory, memorySize);
        movie->memory.data = movie->memoryOwner.get();
        movie->memory.size = memorySize;
        constexpr int ioBufferSize = 64 * 1024;
        uint8_t *ioBuffer = static_cast<uint8_t *>(av_malloc(ioBufferSize));
        movie->format = avformat_alloc_context();
        if (!ioBuffer || !movie->format)
        {
            av_free(ioBuffer);
            SetError("out of memory creating a Bink memory reader");
            return false;
        }
        movie->io = avio_alloc_context(ioBuffer, ioBufferSize, 0, &movie->memory, ReadMemory, nullptr, SeekMemory);
        if (!movie->io)
        {
            av_free(ioBuffer);
            SetError("FFmpeg couldn't allocate a Bink memory reader");
            return false;
        }
        movie->format->pb = movie->io;
        movie->format->flags |= AVFMT_FLAG_CUSTOM_IO;
        if (avformat_open_input(&movie->format, nullptr, binkFormat, nullptr) < 0)
        {
            SetError("FFmpeg couldn't open the memory-backed Bink movie");
            return false;
        }
    }
    else
    {
        const int openResult = avformat_open_input(&movie->format, name, binkFormat, nullptr);
        if (openResult < 0)
        {
            char ffmpegError[AV_ERROR_MAX_STRING_SIZE] = {};
            av_strerror(openResult, ffmpegError, sizeof(ffmpegError));
            Com_PrintWarning(CON_CHANNEL_GFX,
                "Bink via FFmpeg: avformat_open_input failed for '%s' (%d): %s.\n",
                name ? name : "<null>", openResult, ffmpegError);
            SetError("FFmpeg can't open the movie file");
            return false;
        }
    }

    const AVCodec *decoder = nullptr;
    movie->stream = av_find_best_stream(movie->format, AVMEDIA_TYPE_VIDEO, -1, -1, &decoder, 0);
    if (movie->stream < 0 || !decoder)
    {
        SetError("no decodable video stream");
        return false;
    }
    for (unsigned i = 0; i < movie->format->nb_streams; ++i)
        movie->format->streams[i]->discard = static_cast<int>(i) == movie->stream ? AVDISCARD_DEFAULT : AVDISCARD_ALL;
    if (!OpenCodec(movie, decoder))
    {
        SetError("FFmpeg can't open the Bink video decoder");
        return false;
    }

    int trackId = 0;
    for (unsigned i = 0; i < movie->format->nb_streams; ++i)
    {
        AVStream *stream = movie->format->streams[i];
        if (stream->codecpar->codec_type != AVMEDIA_TYPE_AUDIO)
            continue;
        if (trackId >= kMaxAudioTracks || !IsSelectedTrack(trackId))
        {
            ++trackId;
            continue;
        }

        AudioTrack *track = &movie->audio[trackId];
        track->id = trackId;
        track->stream = static_cast<int>(i);
        const AVCodec *audioDecoder = avcodec_find_decoder(stream->codecpar->codec_id);
        if (!audioDecoder)
        {
            SetError("FFmpeg has no decoder for a selected Bink audio track");
            return false;
        }
        track->codec = avcodec_alloc_context3(audioDecoder);
        track->frame = av_frame_alloc();
        if (!track->codec || !track->frame
            || avcodec_parameters_to_context(track->codec, stream->codecpar) < 0
            || avcodec_open2(track->codec, audioDecoder, nullptr) < 0)
        {
            SetError("FFmpeg couldn't open a selected Bink audio decoder");
            return false;
        }
        if (!track->codec->ch_layout.nb_channels)
            av_channel_layout_default(&track->codec->ch_layout, stream->codecpar->ch_layout.nb_channels);

        AVChannelLayout outputLayout = AV_CHANNEL_LAYOUT_STEREO;
        const int swrResult = swr_alloc_set_opts2(&track->resampler, &outputLayout,
            kOutputSampleFormat, kOutputSampleRate, &track->codec->ch_layout,
            track->codec->sample_fmt, track->codec->sample_rate, 0, nullptr);
        av_channel_layout_uninit(&outputLayout);
        if (swrResult < 0 || !track->resampler || swr_init(track->resampler) < 0)
        {
            SetError("FFmpeg couldn't configure Bink audio resampling");
            return false;
        }
        stream->discard = AVDISCARD_DEFAULT;
        if (stream->duration > 0 && stream->time_base.num > 0 && stream->time_base.den > 0)
        {
            const int64_t duration = av_rescale_q(stream->duration, stream->time_base,
                AVRational{1, kOutputSampleRate});
            if (duration > 0)
                track->durationSamples = static_cast<uint64_t>(duration);
            if (track->durationSamples > movie->audioDurationSamples)
            {
                movie->audioDurationSamples = track->durationSamples;
                movie->clockTrack = trackId;
            }
        }
        ++movie->audioCount;
        ++trackId;
    }
    if (movie->audioCount)
    {
        if (movie->clockTrack < 0)
            for (const AudioTrack &track : movie->audio)
                if (track.codec)
                {
                    movie->clockTrack = track.id;
                    break;
                }
        if (!SND_CinematicOpen(kOutputSampleRate))
        {
            SetError("OpenAL couldn't start the Bink audio output");
            return false;
        }
        movie->audioOpen = true;
    }
    movie->bink.NumTracks = trackId;
    movie->bink.playingtracks = movie->audioCount;
    movie->bink.soundon = movie->audioCount != 0;
    movie->bink.videoon = 1;
    return true;
}

// FFmpeg's Bink demuxer carries the header: the video stream's duration is the
// frame count, its time base the inverse frame rate, and its 4-byte extradata
// the video flags.
bool ReadHeader(Movie *movie)
{
    const AVStream *stream = movie->format->streams[movie->stream];
    const AVCodecParameters *params = stream->codecpar;
    BINK &bink = movie->bink;
    if (stream->duration <= 0 || stream->duration > UINT32_MAX || params->width <= 0 || params->height <= 0
        || stream->time_base.num <= 0 || stream->time_base.den <= 0)
    {
        SetError("bad Bink header");
        return false;
    }
    bink.Frames = static_cast<U32>(stream->duration);
    bink.Width = static_cast<U32>(params->width);
    bink.Height = static_cast<U32>(params->height);
    bink.FrameRate = static_cast<U32>(stream->time_base.den);
    bink.FrameRateDiv = static_cast<U32>(stream->time_base.num);
    const uint8_t *flags = params->extradata;
    bink.BinkType = params->extradata_size >= 4
                        ? flags[0] | (flags[1] << 8) | (flags[2] << 16) | (static_cast<U32>(flags[3]) << 24)
                        : 0;
    const int64_t size = avio_size(movie->format->pb);
    bink.Size = size > 0 && size <= UINT32_MAX ? static_cast<U32>(size) : 0;
    return true;
}

Movie *OpenMovie(const char *name, U32 flags, const void *memory = nullptr, size_t memorySize = 0)
{
    if ((flags & BINKFROMMEMORY) && (!memory || !memorySize))
    {
        SetError("memory-backed Bink open requires a buffer and its exact file size");
        return nullptr;
    }
    Movie *movie = new (std::nothrow) Movie();
    if (!movie)
    {
        SetError("out of memory");
        return nullptr;
    }
    if (!OpenDecoder(movie, name, memory, memorySize) || !ReadHeader(movie))
    {
        CloseMovie(movie);
        return nullptr;
    }
    movie->bink.OpenFlags = flags;
    movie->bink.FrameNum = 1;
    movie->start = movie->opened = Clock::now();
    Com_DPrintf(CON_CHANNEL_GFX, "Bink via FFmpeg: opened %s, %ux%u, %u frames at %u/%u fps, %i audio tracks%s\n",
                name ? name : "<memory>",
                movie->bink.Width, movie->bink.Height, movie->bink.Frames, movie->bink.FrameRate,
                movie->bink.FrameRateDiv, movie->audioCount,
                (movie->bink.BinkType & kAlphaFlag) ? ", with alpha" : "");
    return movie;
}
} // namespace

// Reading the error consumes it. R_Cinematic_StartPlayback_Now checks for an
// error before it opens the next movie, so a failed open's text must not
// outlive the BinkOpen error R_Cinematic_BinkOpenPath reports.
char *RADEXPLINK BinkGetError(void)
{
    const char *error = s_error;
    s_error = "";
    return const_cast<char *>(error);
}

HBINK RADEXPLINK BinkOpen(const char *name, U32 flags)
{
    s_error = "";
    Movie *movie = OpenMovie(name, flags);
    if (!movie)
    {
        Com_PrintWarning(CON_CHANNEL_GFX,
            "Bink via FFmpeg: couldn't open '%s': %s.\n",
            name ? name : "<null>",
            s_error && *s_error ? s_error : "unknown Bink open error");
    }
    return movie ? &movie->bink : nullptr;
}

void RADEXPLINK BinkClose(HBINK bink)
{
    if (!bink)
        return;
    Movie *movie = reinterpret_cast<Movie *>(bink);
    const double seconds = std::chrono::duration<double>(Clock::now() - movie->opened).count();
    Com_DPrintf(CON_CHANNEL_GFX, "Bink via FFmpeg: closed at frame %u of %u after decoding %u frames in %.1f s\n",
                bink->FrameNum, bink->Frames, movie->totalDecoded, seconds);
    CloseMovie(movie);
}

void RADEXPLINK BinkGetFrameBuffersInfo(HBINK bink, BINKFRAMEBUFFERS *buffers)
{
    const Movie *movie = reinterpret_cast<const Movie *>(bink);
    const bool alpha = (movie->bink.OpenFlags & BINKALPHA) && (movie->bink.BinkType & kAlphaFlag);
    *buffers = {};
    buffers->TotalFrames = BINKMAXFRAMEBUFFERS;
    buffers->YABufferWidth = movie->bink.Width;
    buffers->YABufferHeight = movie->bink.Height;
    buffers->cRcBBufferWidth = (movie->bink.Width + 1) / 2;
    buffers->cRcBBufferHeight = (movie->bink.Height + 1) / 2;
    for (BINKFRAMEPLANESET &planes : buffers->Frames)
    {
        planes.YPlane.Allocate = planes.cRPlane.Allocate = planes.cBPlane.Allocate = 1;
        planes.APlane.Allocate = alpha;
    }
}

void RADEXPLINK BinkRegisterFrameBuffers(HBINK bink, BINKFRAMEBUFFERS *buffers)
{
    bink->FrameBuffers = buffers;
}

S32 RADEXPLINK BinkDoFrame(HBINK bink)
{
    Movie *movie = reinterpret_cast<Movie *>(bink);
    movie->hasRects = false;
    if (bink->FrameNum <= movie->decoded && !Rewind(movie))
        return 1;
    while (movie->decoded < bink->FrameNum)
    {
        if (!DecodeNext(movie))
        {
            bink->ReadError = 1;
            return 1;
        }
        ++movie->decoded;
        ++movie->totalDecoded;
    }
    if (movie->audioOpen)
        SND_CinematicPlay();
    bink->LastFrameNum = bink->FrameNum;

    BINKFRAMEBUFFERS *buffers = bink->FrameBuffers;
    if (!buffers)
        return 0;
    const AVFrame *frame = movie->frame;
    const U32 width = bink->Width < static_cast<U32>(frame->width) ? bink->Width : frame->width;
    const U32 height = bink->Height < static_cast<U32>(frame->height) ? bink->Height : frame->height;
    const BINKFRAMEPLANESET &planes = buffers->Frames[buffers->FrameNum];
    CopyPlane(planes.YPlane, frame->data[0], frame->linesize[0], width, height, 0);
    CopyPlane(planes.cRPlane, frame->data[2], frame->linesize[2], (width + 1) / 2, (height + 1) / 2, 0);
    CopyPlane(planes.cBPlane, frame->data[1], frame->linesize[1], (width + 1) / 2, (height + 1) / 2, 0);
    const bool frameAlpha = frame->format == AV_PIX_FMT_YUVA420P;
    CopyPlane(planes.APlane, frameAlpha ? frame->data[3] : nullptr, frameAlpha ? frame->linesize[3] : 0, width, height, 0xFF);
    bink->FrameRects[0] = {0, 0, static_cast<S32>(width), static_cast<S32>(height)};
    movie->hasRects = true;
    return 0;
}

void RADEXPLINK BinkNextFrame(HBINK bink)
{
    bink->FrameNum = bink->FrameNum < bink->Frames ? bink->FrameNum + 1 : 1;
    if (bink->FrameNum == 1)
        reinterpret_cast<Movie *>(bink)->start = Clock::now();
    if (bink->FrameBuffers)
        bink->FrameBuffers->FrameNum = (bink->FrameBuffers->FrameNum + 1) % bink->FrameBuffers->TotalFrames;
}

S32 RADEXPLINK BinkWait(HBINK bink)
{
    const Movie *movie = reinterpret_cast<const Movie *>(bink);
    if (movie->paused)
        return 1;
    if (movie->audioOpen && !movie->audioEnded)
    {
        const uint64_t due = static_cast<uint64_t>(bink->FrameNum - 1)
            * bink->FrameRateDiv * kOutputSampleRate / bink->FrameRate;
        const uint64_t audioFrames = SND_CinematicElapsedFrames(movie->clockTrack);
        if (SND_CinematicTrackActive(movie->clockTrack)
            && (!movie->audioDurationSamples || audioFrames < movie->audioDurationSamples))
            return audioFrames < due;
    }
    return Clock::now() < FrameDue(movie, bink->FrameNum);
}

S32 RADEXPLINK BinkPause(HBINK bink, S32 pause)
{
    Movie *movie = reinterpret_cast<Movie *>(bink);
    if (pause && !movie->paused)
        movie->pausedAt = Clock::now();
    else if (!pause && movie->paused)
        movie->start += Clock::now() - movie->pausedAt;
    movie->paused = pause != 0;
    if (movie->audioOpen)
        SND_CinematicPause(movie->paused);
    return movie->paused;
}

S32 RADEXPLINK BinkGetRects(HBINK bink, U32)
{
    const Movie *movie = reinterpret_cast<const Movie *>(bink);
    bink->NumRects = movie->hasRects ? 1 : 0;
    return bink->NumRects;
}

void RADEXPLINK BinkGetRealtime(HBINK bink, BINKREALTIME *run, U32)
{
    *run = {};
    run->FrameNum = bink->FrameNum;
    run->FrameRate = bink->FrameRate;
    run->FrameRateDiv = bink->FrameRateDiv;
}

// Reads are synchronous; background IO controls therefore have no worker to signal.
S32 RADEXPLINK BinkControlBackgroundIO(HBINK, U32) { return 0; }
void RADEXPLINK BinkSetIOSize(U32) { }
void RADEXPLINK BinkSetMemory(BINKMEMALLOC, BINKMEMFREE) { }
// Retained for API compatibility. Native x64 decodes audio packets through FFmpeg and queues
// them to the dedicated OpenAL cinematic sources, so no Miles callback is installed.
BINKSNDOPEN RADEXPLINK BinkOpenMiles(UINTa) { return nullptr; }
S32 RADEXPLINK BinkSetSoundSystem(BINKSNDSYSOPEN, UINTa) { return 0; }

void RADEXPLINK BinkSetSoundTrack(U32 count, U32 *tracks)
{
    if (count > kMaxAudioTracks || (count && !tracks))
    {
        SetError("the engine requested more Bink audio tracks than its five mix-bin buses");
        s_trackCount = 0;
        return;
    }
    s_trackCount = count;
    for (U32 i = 0; i < count; ++i)
        s_trackIds[i] = tracks[i];
}

void RADEXPLINK BinkSetMixBinVolumes(HBINK bink, U32 trackId, U32 *mixBins, S32 *volumes, U32 count)
{
    if (!bink || trackId >= kMaxAudioTracks || !volumes || count > 8)
    {
        SetError("invalid Bink mix-bin volume request");
        return;
    }
    Movie *movie = reinterpret_cast<Movie *>(bink);
    AudioTrack &track = movie->audio[trackId];
    if (mixBins)
    {
        std::fill(std::begin(track.mixBins), std::end(track.mixBins), 0);
        for (U32 i = 0; i < count; ++i)
        {
            if (mixBins[i] >= 8)
            {
                SetError("Bink mix-bin index is outside the eight-speaker layout");
                return;
            }
            track.mixBins[mixBins[i]] = volumes[i];
        }
    }
    else
    {
        std::fill(std::begin(track.mixBins), std::end(track.mixBins), 0);
        std::copy_n(volumes, count, track.mixBins);
    }
}

void RADEXPLINK BinkSetVolume(HBINK bink, U32 trackId, S32 volume)
{
    if (!bink || trackId >= kMaxAudioTracks)
        return;
    reinterpret_cast<Movie *>(bink)->audio[trackId].volume =
        std::max(0.0f, std::min(static_cast<float>(volume) / 32768.0f, 4.0f));
}

S32 RADEXPLINK BinkSetSoundOnOff(HBINK bink, S32 on)
{
    if (!bink)
        return 0;
    Movie *movie = reinterpret_cast<Movie *>(bink);
    movie->soundOn = on != 0;
    bink->soundon = movie->soundOn && movie->audioCount != 0;
    if (movie->audioOpen)
        for (const AudioTrack &track : movie->audio)
            if (track.codec)
                SND_CinematicSetGain(track.id, movie->soundOn ? 1.0f : 0.0f);
    return bink->soundon;
}

void RADEXPLINK BinkSetPan(HBINK, U32, S32) { }

extern "C" HBINK RADEXPLINK KisakBinkOpenMemory(const void *data, size_t size, U32 flags)
{
    s_error = "";
    Movie *movie = OpenMovie(nullptr, flags | BINKFROMMEMORY, data, size);
    return movie ? &movie->bink : nullptr;
}
