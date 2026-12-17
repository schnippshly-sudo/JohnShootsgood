#include <universal/q_shared.h>
#include "snd_local.h"
#include "snd_public.h"
#include <universal/com_files.h>
#include <universal/com_memory.h>

#if defined(KISAK_MP) && !defined(KISAK_DEDICATED)
#include "snd_t4_xwma.h"
#include "snd_t4_wave.h"
#include <cstring>
#include <string>
#include <vector>
#endif

#ifdef KISAK_OPENAL
// Single-header decoders (public domain / MIT-0), vendored in deps/dr_libs. This is the
// one translation unit that generates their implementations - DR_WAV_IMPLEMENTATION/
// DR_MP3_IMPLEMENTATION are defined for this file only via CMake (set_source_files_properties
// in mp/sp CMakeLists.txt), not target-wide, since dr_wav.h/dr_mp3.h are also included
// (declarations only) elsewhere in the sound module. dr_mp3's implementation is compiled in
// now so it's ready, but nothing calls it yet - "loaded" sounds are always WAV per the
// original Miles code's own MSS_DigitalFormatType format check (snd_al.cpp); dr_mp3 is
// reserved for the streaming path (Phase 5) in case any streamed content is actually MP3.
#include <dr_libs/dr_wav.h>
#include <dr_libs/dr_mp3.h>
#endif

#ifdef KISAK_DEDICATED
LoadedSound* __cdecl SND_LoadFromBuffer(void* buffer, const char* soundName)
{
    return NULL;
}
#else

#ifndef KISAK_OPENAL
LoadedSound *__cdecl SND_LoadFromBuffer(void *buffer, const char *soundName)
{
    _AILSOUNDINFO info; // [esp+8h] [ebp-28h] BYREF
    LoadedSound *loadSnd; // [esp+2Ch] [ebp-4h]

    iassert(buffer);

    if (AIL_WAV_info(buffer, &info))
    {
        if (info.data_len)
        {
            loadSnd = (LoadedSound*)Hunk_Alloc(sizeof(LoadedSound), "SND_LoadFromBuffer", 15);
            loadSnd->name = soundName;
            // Map MSS's AILSOUNDINFO explicitly: it includes channel_mask, which the
            // COD4 sound record does not store, and its pointer offsets differ on x64.
            loadSnd->sound.info.format = info.format;
            loadSnd->sound.info.data_ptr = info.data_ptr;
            loadSnd->sound.info.data_len = info.data_len;
            loadSnd->sound.info.rate = info.rate;
            loadSnd->sound.info.bits = info.bits;
            loadSnd->sound.info.channels = info.channels;
            loadSnd->sound.info.samples = info.samples;
            loadSnd->sound.info.block_size = info.block_size;
            loadSnd->sound.info.initial_ptr = info.initial_ptr;
            SND_SetData(&loadSnd->sound, (void*)info.data_ptr);
            return loadSnd;
        }
        else
        {
            Com_PrintError(CON_CHANNEL_ERROR, "ERROR: Sound file '%s' is zero length, invalid\n", soundName);
            return 0;
        }
    }
    else
    {
        Com_PrintError(CON_CHANNEL_ERROR, "ERROR: Sound file '%s' is in an invalid or corrupted format\n", soundName);
        return 0;
    }
}
#else
// bufferSize is new vs. the Miles branch above: AIL_WAV_info trusts the RIFF header's own
// declared chunk sizes and never needed the total buffer length, but drwav_init_memory
// bounds-checks against it for safety. SND_LoadFromBuffer has no callers outside this file
// (see SND_LoadSoundFile below), so extending its signature is safe.
LoadedSound *__cdecl SND_LoadFromBuffer(void *buffer, uint32_t bufferSize, const char *soundName)
{
    iassert(buffer);

    drwav wav;
    if (!drwav_init_memory(&wav, buffer, bufferSize, NULL))
    {
        Com_PrintError(CON_CHANNEL_ERROR, "ERROR: Sound file '%s' is in an invalid or corrupted format\n", soundName);
        return 0;
    }

    if (wav.totalPCMFrameCount == 0)
    {
        drwav_uninit(&wav);
        Com_PrintError(CON_CHANNEL_ERROR, "ERROR: Sound file '%s' is zero length, invalid\n", soundName);
        return 0;
    }

    // MSS_DigitalFormatType (snd_al.cpp) only ever recognized 1 (PCM) or 17 (IMA-ADPCM)
    // source formats; dr_wav decodes both of those (and everything else it supports) to
    // plain PCM for us, so we always end up with 16-bit PCM regardless of the source
    // format/bit depth - no ADPCM-vs-PCM branching needed on this side at all.
    uint32_t channels = wav.channels;
    uint32_t sampleRate = wav.sampleRate;
    uint32_t frameCount = (uint32_t)wav.totalPCMFrameCount;
    uint32_t dataLen = frameCount * channels * sizeof(drwav_int16);

    drwav_int16 *pcm = (drwav_int16 *)Z_Malloc(dataLen, "SND_LoadFromBuffer_temp", 15);
    drwav_uint64 framesRead = drwav_read_pcm_frames_s16(&wav, frameCount, pcm);
    drwav_uninit(&wav);

    LoadedSound *loadSnd = (LoadedSound *)Hunk_Alloc(sizeof(LoadedSound), "SND_LoadFromBuffer", 15);
    loadSnd->name = soundName;
    loadSnd->sound.info.format = 1; // PCM
    loadSnd->sound.info.data_ptr = NULL; // filled in by SND_SetData below
    loadSnd->sound.info.data_len = (uint32_t)(framesRead * channels * sizeof(drwav_int16));
    loadSnd->sound.info.rate = sampleRate;
    loadSnd->sound.info.bits = 16;
    loadSnd->sound.info.channels = channels;
    loadSnd->sound.info.samples = (uint32_t)framesRead;
    loadSnd->sound.info.block_size = channels * sizeof(drwav_int16);
    loadSnd->sound.info.initial_ptr = NULL;

    SND_SetData(&loadSnd->sound, pcm);
    Z_Free(pcm, 15);

    return loadSnd;
}
#endif // KISAK_OPENAL

#endif // KISAK_DEDICATED

LoadedSound *__cdecl SND_LoadSoundFile(const char *name)
{
    void *buffer; // [esp+4h] [ebp-10Ch] BYREF
    char realname[256]; // [esp+8h] [ebp-108h] BYREF
    LoadedSound *loadSnd; // [esp+10Ch] [ebp-4h]

    if (IsFastFileLoad())
        MyAssertHandler(".\\win32\\snd_driver_load_obj.cpp", 175, 0, "%s", "IsObjFileLoad()");

    iassert(name);

    Com_sprintf(realname, 0x100u, "sound/%s", name);
    int fileLen = FS_ReadFile(realname, &buffer);
    if (fileLen >= 0)
    {
#ifndef KISAK_OPENAL
        loadSnd = SND_LoadFromBuffer(buffer, name);
#else
        loadSnd = SND_LoadFromBuffer(buffer, (uint32_t)fileLen, name);
#endif
        FS_FreeFile((char*)buffer);
        return loadSnd;
    }
    else
    {
        Com_PrintError(CON_CHANNEL_ERROR, "ERROR: Sound file '%s' not found\n", realname);
        return 0;
    }
}

LoadedSound *__cdecl SND_LoadT4SoundBuffer(const void *buffer, uint32_t bufferSize, const char *soundName)
{
#ifdef KISAK_DEDICATED
    (void)buffer; (void)bufferSize; (void)soundName;
    return nullptr;
#else
    if (!buffer || !bufferSize || !soundName) return nullptr;
#ifdef KISAK_MP
    const auto *inputBytes = static_cast<const uint8_t *>(buffer);
    const bool xwma = bufferSize >= 12 && std::memcmp(inputBytes + 8, "XWMA", 4) == 0;
    // Read fmt chunks safely: T4 also stores Microsoft ADPCM (tag 2) in WAVE.
    bool msAdpcm = false;
    if (bufferSize >= 12 && std::memcmp(inputBytes, "RIFF", 4) == 0 && std::memcmp(inputBytes + 8, "WAVE", 4) == 0)
        for (uint32_t pos = 12; pos <= bufferSize - 8; )
        {
            const uint32_t length = static_cast<uint32_t>(inputBytes[pos+4]) | (static_cast<uint32_t>(inputBytes[pos+5]) << 8)
                | (static_cast<uint32_t>(inputBytes[pos+6]) << 16) | (static_cast<uint32_t>(inputBytes[pos+7]) << 24);
            if (length > bufferSize - pos - 8) break;
            if (std::memcmp(inputBytes + pos, "fmt ", 4) == 0 && length >= 2)
            { msAdpcm = inputBytes[pos+8] == 2 && inputBytes[pos+9] == 0; break; }
            if (length == UINT32_MAX || length + (length & 1u) > bufferSize - pos - 8) break;
            pos += 8 + length + (length & 1u);
        }
    if (xwma || msAdpcm)
    {
        std::vector<uint8_t> pcm;
        uint32_t sampleRate = 0, channels = 0;
        std::string error;
        if (!(xwma ? SND_DecodeT4Xwma(buffer, bufferSize, pcm, sampleRate, channels, error)
                   : SND_DecodeT4Adpcm(buffer, bufferSize, pcm, sampleRate, channels, error)))
        {
            Com_PrintWarning(CON_CHANNEL_SOUND, "T4 %s sound '%s': %s.\n", xwma ? "XWMA" : "ADPCM", soundName, error.c_str());
            return nullptr;
        }
        auto *loaded = reinterpret_cast<LoadedSound *>(Hunk_Alloc(sizeof(LoadedSound), "SND_LoadT4SoundBuffer_XWMA", 15));
        std::memset(loaded, 0, sizeof(*loaded));
        loaded->name = soundName;
        loaded->sound.info.format = 1;
        loaded->sound.info.data_len = static_cast<uint32_t>(pcm.size());
        loaded->sound.info.rate = sampleRate;
        loaded->sound.info.bits = 16;
        loaded->sound.info.channels = channels;
        loaded->sound.info.samples = static_cast<uint32_t>(pcm.size() / (channels * sizeof(int16_t)));
        loaded->sound.info.block_size = channels * sizeof(int16_t);
        SND_SetData(&loaded->sound, pcm.data());
        Com_Printf(CON_CHANNEL_SOUND, "T4 %s sound '%s': decoded %u Hz, %u channels, %u samples to native PCM.\n",
            xwma ? "XWMA" : "ADPCM", soundName, sampleRate, channels, loaded->sound.info.samples);
        return loaded;
    }
#endif
#ifdef KISAK_OPENAL
    return SND_LoadFromBuffer(const_cast<void *>(buffer), bufferSize, soundName);
#else
    return SND_LoadFromBuffer(const_cast<void *>(buffer), soundName);
#endif
#endif
}
