#include "snd_t4_wave.h"
#ifndef KISAK_OPENAL
#define DR_WAV_IMPLEMENTATION
#endif
#include <dr_libs/dr_wav.h>
#include <limits>

bool SND_DecodeT4Adpcm(const void *buffer, uint32_t size, std::vector<uint8_t> &pcm,
    uint32_t &sampleRate, uint32_t &channels, std::string &error)
{
    pcm.clear(); error.clear(); sampleRate = channels = 0;
    drwav wav{};
    if (!buffer || !drwav_init_memory(&wav, buffer, size, nullptr))
    {
        error = "invalid WAVE container"; return false;
    }
    if (wav.translatedFormatTag != DR_WAVE_FORMAT_ADPCM || wav.channels < 1 || wav.channels > 2 ||
        !wav.sampleRate || !wav.totalPCMFrameCount ||
        wav.totalPCMFrameCount > std::numeric_limits<uint32_t>::max() / (wav.channels * sizeof(int16_t)))
    {
        error = "unsupported or invalid Microsoft ADPCM format";
        drwav_uninit(&wav); return false;
    }
    sampleRate = wav.sampleRate; channels = wav.channels;
    const drwav_uint64 expected = wav.totalPCMFrameCount;
    std::vector<drwav_int16> samples(static_cast<size_t>(expected) * channels);
    const drwav_uint64 decoded = drwav_read_pcm_frames_s16(&wav, expected, samples.data());
    drwav_uninit(&wav);
    if (decoded != expected)
    {
        error = "Microsoft ADPCM payload ended before its declared frames"; return false;
    }
    const auto *bytes = reinterpret_cast<const uint8_t *>(samples.data());
    pcm.assign(bytes, bytes + samples.size() * sizeof(int16_t));
    return true;
}
