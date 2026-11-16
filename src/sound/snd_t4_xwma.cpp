#include "snd_t4_xwma.h"
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mftransform.h>
#include <mferror.h>
#include <wmcodecdsp.h>
#include <wmsdk.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>
#include <mutex>

namespace
{
    template<typename T> struct ComPtr
    {
        T *p = nullptr;
        ~ComPtr() { if (p) p->Release(); }
        T **out() { return &p; }
        T *operator->() const { return p; }
    };
    uint32_t ReadU32(const uint8_t *p) { uint32_t value; std::memcpy(&value, p, sizeof(value)); return value; }

    uint32_t NormalizeXwmaByteRate(unsigned channels, unsigned rate, uint32_t bytesPerSecond)
    {
        // xWMA's encoder may write a nominal bitrate for a different WMA2
        // stream. These combinations follow FFmpeg's xwma demuxer fixups.
        if (channels == 1 && (rate == 22050 || rate == 32000)
            && (bytesPerSecond == 6000 || bytesPerSecond == 24000)) return 2500;
        if (channels == 1 && rate == 44100 && (bytesPerSecond == 12000 || bytesPerSecond == 24000)) return 6000;
        if (channels == 2 && rate == 22050 && (bytesPerSecond == 6000 || bytesPerSecond == 24000)) return 4000;
        if (channels == 2 && rate == 32000 && bytesPerSecond == 24000) return 6000;
        return bytesPerSecond;
    }
}

bool SND_DecodeT4Xwma(const void *data, uint32_t size, std::vector<uint8_t> &pcm,
                      uint32_t &sampleRate, uint32_t &channels, std::string &error)
{
    pcm.clear(); sampleRate = channels = 0; error.clear();
    const auto *bytes = static_cast<const uint8_t *>(data);
    if (!bytes || size < 12 || std::memcmp(bytes, "RIFF", 4) || std::memcmp(bytes + 8, "XWMA", 4))
    { error = "not an XWMA RIFF container"; return false; }
    const uint8_t *fmt = nullptr, *payload = nullptr, *dpds = nullptr;
    uint32_t fmtSize = 0, payloadSize = 0, dpdsSize = 0;
    for (size_t pos = 12; pos + 8 <= size;)
    {
        const uint32_t length = ReadU32(bytes + pos + 4);
        if (length > size - pos - 8) { error = "truncated XWMA chunk"; return false; }
        if (!std::memcmp(bytes + pos, "fmt ", 4)) { fmt = bytes + pos + 8; fmtSize = length; }
        else if (!std::memcmp(bytes + pos, "data", 4)) { payload = bytes + pos + 8; payloadSize = length; }
        else if (!std::memcmp(bytes + pos, "dpds", 4)) { dpds = bytes + pos + 8; dpdsSize = length; }
        pos += 8u + length + (length & 1u);
    }
    if (!fmt || fmtSize < sizeof(WAVEFORMATEX) || !payload || !payloadSize || (dpdsSize & 3u))
    { error = "missing or invalid XWMA format, data, or packet table"; return false; }
    WAVEFORMATEX source{}; std::memcpy(&source, fmt, sizeof(source));
    if (source.wFormatTag != 0x161 || !source.nChannels || !source.nSamplesPerSec || !source.nBlockAlign
        || sizeof(WAVEFORMATEX) + source.cbSize > fmtSize)
    { error = "unsupported or invalid XWMA codec format"; return false; }

    HRESULT comResult = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    if (FAILED(comResult) && comResult != RPC_E_CHANGED_MODE) { error = "COM initialization failed"; return false; }
    struct ComGuard { bool uninit; ~ComGuard() { if (uninit) CoUninitialize(); } } comGuard{ SUCCEEDED(comResult) };
    static std::once_flag startupOnce; static HRESULT startupResult = E_FAIL;
    std::call_once(startupOnce, [] { startupResult = MFStartup(MF_VERSION, MFSTARTUP_FULL); });
    if (FAILED(startupResult)) { error = "Media Foundation startup failed"; return false; }

    std::vector<uint8_t> waveFormat(fmt, fmt + sizeof(WAVEFORMATEX) + source.cbSize);
    if (!source.cbSize)
    {
        ComPtr<IWMProfileManager> profiles; ComPtr<IWMCodecInfo3> codecs;
        const char *profileStage = "WMCreateProfileManager";
        HRESULT hr = WMCreateProfileManager(profiles.out());
        if (SUCCEEDED(hr)) { profileStage = "IWMCodecInfo3"; hr = profiles->QueryInterface(IID_IWMCodecInfo3, reinterpret_cast<void **>(codecs.out())); }
        DWORD codecCount = 0;
        if (SUCCEEDED(hr)) { profileStage = "GetCodecInfoCount"; hr = codecs->GetCodecInfoCount(WMMEDIATYPE_Audio, &codecCount); }
        const uint32_t normalizedRate = NormalizeXwmaByteRate(source.nChannels, source.nSamplesPerSec, source.nAvgBytesPerSec);
        unsigned bestDifference = std::numeric_limits<unsigned>::max();
        for (DWORD codec = 0; SUCCEEDED(hr) && codec < codecCount; ++codec)
        {
            DWORD count = 0; if (FAILED(codecs->GetCodecFormatCount(WMMEDIATYPE_Audio, codec, &count))) continue;
            for (DWORD index = 0; index < count; ++index)
            {
                ComPtr<IWMStreamConfig> config; ComPtr<IWMMediaProps> props;
                if (FAILED(codecs->GetCodecFormat(WMMEDIATYPE_Audio, codec, index, config.out()))
                    || FAILED(config->QueryInterface(IID_IWMMediaProps, reinterpret_cast<void **>(props.out())))) continue;
                DWORD length = 0; props->GetMediaType(nullptr, &length);
                if (length < sizeof(WM_MEDIA_TYPE)) continue;
                std::vector<uint8_t> storage(length); auto *mt = reinterpret_cast<WM_MEDIA_TYPE *>(storage.data());
                if (FAILED(props->GetMediaType(mt, &length)) || !mt->pbFormat || mt->cbFormat < sizeof(WAVEFORMATEX)) continue;
                auto *candidate = reinterpret_cast<WAVEFORMATEX *>(mt->pbFormat);
                if (candidate->wFormatTag != source.wFormatTag || candidate->nChannels != source.nChannels
                    || candidate->nSamplesPerSec != source.nSamplesPerSec || candidate->nBlockAlign != source.nBlockAlign
                    || !candidate->cbSize || mt->cbFormat < sizeof(WAVEFORMATEX) + candidate->cbSize) continue;
                const unsigned difference = candidate->nAvgBytesPerSec > normalizedRate
                    ? candidate->nAvgBytesPerSec - normalizedRate : normalizedRate - candidate->nAvgBytesPerSec;
                if (difference >= bestDifference) continue;
                bestDifference = difference;
                waveFormat.assign(mt->pbFormat, mt->pbFormat + sizeof(WAVEFORMATEX) + candidate->cbSize);
            }
        }
        if (bestDifference > 16)
        {
            char detail[240];
            std::snprintf(detail, sizeof(detail), "%s 0x%08X, codec count %lu, COM 0x%08X; no WMA profile for %u channels, %u Hz, block %u, %u bytes/s",
                profileStage, static_cast<unsigned>(hr), codecCount, static_cast<unsigned>(comResult), source.nChannels,
                source.nSamplesPerSec, source.nBlockAlign, normalizedRate);
            error = detail; return false;
        }
        auto *format = reinterpret_cast<WAVEFORMATEX *>(waveFormat.data());
        format->nAvgBytesPerSec = normalizedRate;
        format->nBlockAlign = source.nBlockAlign;
    }

    ComPtr<IMFTransform> decoder; ComPtr<IMFMediaType> input; ComPtr<IMFMediaType> output;
    const char *stage = "create WMA decoder";
    HRESULT hr = CoCreateInstance(CLSID_CWMADecMediaObject, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(decoder.out()));
    if (SUCCEEDED(hr)) { stage = "create WMA input type"; hr = MFCreateMediaType(input.out()); }
    if (SUCCEEDED(hr)) { stage = "initialize WMA input type"; hr = MFInitMediaTypeFromWaveFormatEx(input.p, reinterpret_cast<WAVEFORMATEX *>(waveFormat.data()), static_cast<UINT32>(waveFormat.size())); }
    if (SUCCEEDED(hr)) { stage = "set WMA input type"; hr = decoder->SetInputType(0, input.p, 0); }
    if (SUCCEEDED(hr))
    {
        stage = "select 16-bit PCM output"; hr = MF_E_INVALIDMEDIATYPE;
        for (DWORD index = 0; index < 64; ++index)
        {
            IMFMediaType *candidate = nullptr;
            if (FAILED(decoder->GetOutputAvailableType(0, index, &candidate))) break;
            GUID subtype{}; UINT32 bits = 0;
            candidate->GetGUID(MF_MT_SUBTYPE, &subtype); candidate->GetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, &bits);
            if (subtype == MFAudioFormat_PCM && bits == 16 && SUCCEEDED(decoder->SetOutputType(0, candidate, 0)))
            { output.p = candidate; hr = S_OK; break; }
            candidate->Release();
        }
    }
    MFT_OUTPUT_STREAM_INFO info{};
    if (SUCCEEDED(hr)) { stage = "query output stream"; hr = decoder->GetOutputStreamInfo(0, &info); }
    if (SUCCEEDED(hr)) { stage = "begin WMA stream"; hr = decoder->ProcessMessage(MFT_MESSAGE_NOTIFY_BEGIN_STREAMING, 0); }
    if (SUCCEEDED(hr)) { stage = "start WMA stream"; hr = decoder->ProcessMessage(MFT_MESSAGE_NOTIFY_START_OF_STREAM, 0); }
    auto drain = [&]() -> HRESULT
    {
        for (;;)
        {
            MFT_OUTPUT_DATA_BUFFER out{}; DWORD status = 0;
            if (!(info.dwFlags & MFT_OUTPUT_STREAM_PROVIDES_SAMPLES))
            {
                IMFSample *sample = nullptr; IMFMediaBuffer *buffer = nullptr;
                HRESULT r = MFCreateSample(&sample); if (FAILED(r)) return r;
                r = MFCreateMemoryBuffer(std::max<DWORD>(info.cbSize, 262144), &buffer);
                if (FAILED(r)) { sample->Release(); return r; }
                r = sample->AddBuffer(buffer); buffer->Release();
                if (FAILED(r)) { sample->Release(); return r; }
                out.pSample = sample;
            }
            HRESULT r = decoder->ProcessOutput(0, 1, &out, &status);
            if (out.pEvents) out.pEvents->Release();
            if (r == MF_E_TRANSFORM_NEED_MORE_INPUT) { if (out.pSample) out.pSample->Release(); return S_OK; }
            if (FAILED(r)) { if (out.pSample) out.pSample->Release(); return r; }
            if (out.pSample)
            {
                IMFMediaBuffer *buffer = nullptr; r = out.pSample->ConvertToContiguousBuffer(&buffer);
                if (SUCCEEDED(r))
                {
                    BYTE *samples = nullptr; DWORD length = 0; r = buffer->Lock(&samples, nullptr, &length);
                    if (SUCCEEDED(r))
                    {
                        if (pcm.size() > 128u * 1024u * 1024u || length > 128u * 1024u * 1024u - pcm.size()) r = E_OUTOFMEMORY;
                        else pcm.insert(pcm.end(), samples, samples + length);
                        buffer->Unlock();
                    }
                    buffer->Release();
                }
                out.pSample->Release(); if (FAILED(r)) return r;
            }
        }
    };
    for (uint32_t offset = 0; SUCCEEDED(hr) && offset < payloadSize;)
    {
        const uint32_t count = std::min<uint32_t>(source.nBlockAlign, payloadSize - offset);
        ComPtr<IMFMediaBuffer> buffer; ComPtr<IMFSample> sample;
        stage = "allocate WMA packet"; hr = MFCreateMemoryBuffer(count, buffer.out());
        if (SUCCEEDED(hr)) hr = MFCreateSample(sample.out());
        if (SUCCEEDED(hr))
        {
            BYTE *target = nullptr; hr = buffer->Lock(&target, nullptr, nullptr);
            if (SUCCEEDED(hr)) { std::memcpy(target, payload + offset, count); buffer->Unlock(); hr = buffer->SetCurrentLength(count); }
            if (SUCCEEDED(hr)) hr = sample->AddBuffer(buffer.p);
        }
        if (SUCCEEDED(hr)) { stage = "submit WMA packet"; hr = decoder->ProcessInput(0, sample.p, 0); }
        if (SUCCEEDED(hr)) { stage = "read decoded WMA packet"; hr = drain(); }
        offset += count;
    }
    if (SUCCEEDED(hr))
    {
        stage = "drain WMA decoder"; decoder->ProcessMessage(MFT_MESSAGE_NOTIFY_END_OF_STREAM, 0);
        hr = decoder->ProcessMessage(MFT_MESSAGE_COMMAND_DRAIN, 0); if (SUCCEEDED(hr)) hr = drain();
    }
    UINT32 bits = 0;
    if (SUCCEEDED(hr)) hr = output->GetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, &sampleRate);
    if (SUCCEEDED(hr)) hr = output->GetUINT32(MF_MT_AUDIO_NUM_CHANNELS, &channels);
    if (SUCCEEDED(hr)) hr = output->GetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, &bits);
    if (FAILED(hr) || pcm.empty() || bits != 16 || !sampleRate || !channels
        || (dpdsSize && ReadU32(dpds + dpdsSize - 4) != pcm.size()))
    {
        char detail[160]; std::snprintf(detail, sizeof(detail), "%s failed (0x%08X, %zu PCM bytes, expected %u)",
            stage, static_cast<unsigned>(hr), pcm.size(), dpdsSize ? ReadU32(dpds + dpdsSize - 4) : 0);
        error = detail; pcm.clear(); return false;
    }
    return true;
}
