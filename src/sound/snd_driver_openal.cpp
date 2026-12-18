#ifdef KISAK_OPENAL

#include <universal/q_shared.h>
#include "snd_local.h"
#include "snd_public.h"
#include <qcommon/qcommon.h>
#include <qcommon/cmd.h>
#include <universal/com_files.h>
#include <gfx_d3d/r_cinematic.h>
#include <gfx_d3d/r_t4_preview.h>
#include <universal/com_sndalias.h>
#include <universal/profile.h>

#ifdef KISAK_MP
#include <cgame_mp/cg_local_mp.h>
#elif KISAK_SP
#include <cgame/cg_main.h>
#endif

#include <dr_libs/dr_wav.h>
#include <dr_libs/dr_mp3.h>
#include <AL/efx-presets.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>
#include <iterator>
#include <vector>
#include <cstdlib>
#if defined(KISAK_MP) && defined(KISAK_UNIFIED_T5_PROVIDER)
#include <sound/snd_t5_native.h>
#endif

AlLocal alGlob;

static float SND_GetAliasChannelVolume(const snd_alias_t *alias)
{
    const float channelVolume =
        g_snd.channelvol->channelvol[SNDALIASFLAGS_GET_CHANNEL(alias->flags)].volume;
#if defined(KISAK_MP) && !defined(KISAK_DEDICATED)
    if (alias->flags & SND_ALIAS_T4_BUS)
        return channelVolume * R_T4Preview_GetSoundBus(alias->flags).volume;
#endif
    return channelVolume;
}

const dvar_t *snd_khz;
const dvar_t *snd_outputConfiguration;

static cmd_function_s s_sndInspectVoiceCommand;

// Opt-in diagnostics for native T5 playback. Track the allocated voice until
// OpenAL reports an advancing offset, including short UI sounds.
static int s_t5TracePlayback[SND_MAX_CHANNELS] = {};
static void SND_TraceT5Start(int channel, int playbackId, const snd_alias_t *alias, bool spatial)
{
#if defined(KISAK_MP) && defined(KISAK_UNIFIED_T5_PROVIDER)
    if (!std::getenv("JSG_T5_AUDIO_TRACE") || !SND_T5Active() || playbackId <= 0 || !alias || !alias->aliasName)
        return;
    const char *name = alias->aliasName;
    if (strncmp(name, "wpn_m16_fire_", 13) && strncmp(name, "wpn_mp5_fire_", 13) && strncmp(name, "uin_navigation_", 15))
        return;
    ALint state = AL_INITIAL;
    ALfloat gain = 0;
    alGetSourcei(alGlob.source[channel], AL_SOURCE_STATE, &state);
    alGetSourcef(alGlob.source[channel], AL_GAIN, &gain);
    s_t5TracePlayback[channel] = playbackId;
    Com_Printf(CON_CHANNEL_SOUND, "T5 voice start '%s' id=%d channel=%d spatial=%d state=%x gain=%.4f.\n",
        name, playbackId, channel, spatial ? 1 : 0, state, gain);
#endif
}

static void SND_TraceT5Advance(int channel, ALint state)
{
    const int id = s_t5TracePlayback[channel];
    if (!id) return;
    const auto &voice = g_snd.chaninfo[channel];
    if (id != voice.playbackId || state == AL_STOPPED) { s_t5TracePlayback[channel] = 0; return; }
    ALfloat offset = 0, gain = 0;
    alGetSourcef(alGlob.source[channel], AL_SEC_OFFSET, &offset);
    if (state == AL_PLAYING && offset > 0)
    {
        alGetSourcef(alGlob.source[channel], AL_GAIN, &gain);
        ALfloat x = 0, y = 0, z = 0;
        ALint relative = 0;
        alGetSource3f(alGlob.source[channel], AL_POSITION, &x, &y, &z);
        alGetSourcei(alGlob.source[channel], AL_SOURCE_RELATIVE, &relative);
        static bool deviceReported = false;
        if (!deviceReported && alGlob.device)
        {
            const ALCchar *device = alcGetString(alGlob.device, ALC_DEVICE_SPECIFIER);
            Com_Printf(CON_CHANNEL_SOUND, "T5 OpenAL output device: %s.\n", device ? device : "<unknown>");
            deviceReported = true;
        }
        Com_Printf(CON_CHANNEL_SOUND, "T5 voice advance '%s' id=%d channel=%d state=playing offset=%.3fs gain=%.4f.\n",
            voice.alias0 ? voice.alias0->aliasName : "<unknown>", id, channel, offset, gain);
        if (channel >= g_snd.max_2D_channels)
            Com_Printf(CON_CHANNEL_SOUND, "T5 voice spatial id=%d position=(%.2f %.2f %.2f) relative=%d.\n", id, x, y, z, relative);
        s_t5TracePlayback[channel] = 0;
    }
}

static void SND_InspectVoice_f()
{
    if (Cmd_Argc() != 2)
    {
        Com_Printf(CON_CHANNEL_SOUND, "Usage: snd_inspectVoice <alias>\n");
        return;
    }

    const char *name = Cmd_Argv(1);
    for (int localClientNum = 0; localClientNum < static_cast<int>(std::size(g_snd.listeners)); ++localClientNum)
    {
        const auto &listener = g_snd.listeners[localClientNum];
        if (!listener.active)
            continue;
        const auto &origin = listener.orient.origin;
        const auto &axis = listener.orient.axis;
        Com_Printf(CON_CHANNEL_SOUND,
            "Listener %d player %d origin=(%.1f %.1f %.1f) forward=(%.3f %.3f %.3f) up=(%.3f %.3f %.3f)\n",
            localClientNum, listener.clientNum, origin[0], origin[1], origin[2],
            axis[0][0], axis[0][1], axis[0][2], axis[2][0], axis[2][1], axis[2][2]);
#ifdef KISAK_MP
        const auto *cg = CG_GetLocalClientGlobals(localClientNum);
        if (cg->nextSnap)
        {
            const auto &snapshot = cg->nextSnap->ps.origin;
            const auto &prediction = cg->predictedPlayerState.origin;
            const auto &camera = cg->refdef.vieworg;
            Com_Printf(CON_CHANNEL_SOUND,
                "Camera frame %d snapshot=(%.1f %.1f %.1f) predicted=(%.1f %.1f %.1f) "
                "predictedEyeZ=%.1f view=(%.1f %.1f %.1f)\n", cg->time,
                snapshot[0], snapshot[1], snapshot[2], prediction[0], prediction[1], prediction[2],
                prediction[2] + cg->predictedPlayerState.viewHeightCurrent, camera[0], camera[1], camera[2]);
        }
#endif
    }
    int matches = 0;
    for (int i = 0; i < static_cast<int>(std::size(alGlob.source)) && i < SND_MAX_CHANNELS; ++i)
    {
        const auto &voice = g_snd.chaninfo[i];
        if (!voice.alias0 || I_stricmp(voice.alias0->aliasName, name) || !alGlob.source[i])
            continue;

        ALint state = AL_INITIAL;
        ALfloat gain = 0.0f;
        ALfloat offset = 0.0f;
        alGetSourcei(alGlob.source[i], AL_SOURCE_STATE, &state);
        alGetSourcef(alGlob.source[i], AL_GAIN, &gain);
        alGetSourcef(alGlob.source[i], AL_SEC_OFFSET, &offset);
        Com_Printf(CON_CHANNEL_SOUND,
            "Sound '%s': channel %d playback %d playing %d gain %.5f offset %.3fs length %dms\n",
            name, i, voice.playbackId, state == AL_PLAYING, gain, offset, voice.totalMsec);
        ++matches;
    }
    if (!matches)
        Com_Printf(CON_CHANNEL_SOUND, "Sound '%s' has no allocated voices.\n", name);
}

void __cdecl TRACK_snd_driver()
{
    track_static_alloc_internal(&alGlob, sizeof(alGlob), "alGlob", 13);
}

bool __cdecl SND_IsMultiChannel()
{
    return alGlob.isMultiChannel;
}

char __cdecl SND_InitDriver()
{
    snd_khz = Dvar_RegisterInt("snd_khz", 44, (DvarLimits)0x2C0000000BLL, DVAR_ARCHIVE | DVAR_LATCH, "The game sound frequency.");
    snd_outputConfiguration = Dvar_RegisterEnum(
        "snd_outputConfiguration",
        snd_outputConfigurationStrings,
        0,
        DVAR_ARCHIVE | DVAR_LATCH,
        "Sound output configuration");

    if (MSS_Startup())
    {
        if (MSS_Init())
        {
            MSS_InitChannels();
            MSS_InitEq();
            if (!Cmd_FindCommand("snd_inspectVoice"))
                Cmd_AddCommandInternal("snd_inspectVoice", SND_InspectVoice_f, &s_sndInspectVoiceCommand);
            return 1;
        }
        else
        {
            MSS_ShutdownCleanup();
            MSS_InitFailed();
            return 0;
        }
    }
    else
    {
        MSS_InitFailed();
        return 0;
    }
}

void __cdecl SND_ShutdownDriver()
{
    R_Cinematic_StopPlayback();
    R_Cinematic_SyncNow();
    MSS_ShutdownCleanup();
}

int __cdecl SND_GetDriverCPUPercentage()
{
    // KISAK_OPENAL TODO: no direct OpenAL equivalent to Miles' per-driver CPU usage stat.
    return 0;
}

void __cdecl SND_Set3DPosition(int index, const float *org)
{
    iassert(index >= g_snd.max_2D_channels && index < g_snd.max_2D_channels + g_snd.max_3D_channels);

    float delta[3];
    int listenerIndex = SND_GetListenerIndexNearestToOrigin(org);
    Vec3Sub(org, g_snd.listeners[listenerIndex].orient.origin, delta);
    float transformed[3];
    MatrixTransposeTransformVector(delta, g_snd.listeners[listenerIndex].orient.axis, transformed);
    alSource3f(alGlob.source[index], AL_POSITION, -transformed[1], transformed[2], -transformed[0]);
}

#ifdef KISAK_OPENAL
void SND_ReleaseChannelBuffer(int index)
{
    alSourceStop(alGlob.source[index]);
    if (alGlob.channelBuffer[index])
    {
        alSourcei(alGlob.source[index], AL_BUFFER, 0);
        alDeleteBuffers(1, &alGlob.channelBuffer[index]);
        alGlob.channelBuffer[index] = 0;
    }
}

static void SND_ReleaseVoice(int index)
{
    const auto &voice = g_snd.chaninfo[index];
    if (!voice.alias0)
        return;
    if (voice.alias0->flags & SND_ALIAS_T4_BUS)
    {
        if (snd_debugAlias->current.string[0])
        {
            ALint state = AL_INITIAL;
            ALfloat offset = 0.0f;
            alGetSourcei(alGlob.source[index], AL_SOURCE_STATE, &state);
            alGetSourcef(alGlob.source[index], AL_SEC_OFFSET, &offset);
            SND_DebugAliasPrint(true, voice.alias0,
                va("release id=%d slot=%d state=0x%x offset=%.3fs elapsed=%dms expected=%dms",
                    voice.playbackId, index, state, offset, g_snd.time - voice.startTime, voice.totalMsec));
        }
    }
    else
        SND_RemoveVoice(voice.entchannel);
    SND_ResetChannelInfo(index);
}

// Defined near SND_SetRoomtype (Phase 6) below; forward-declared here since
// SND_StartAlias2D/3DSample and SND_StartAliasStreamOnChannel call it before that point.
void SND_ApplyReverbSend(int index, const snd_alias_t *alias);

struct AlStreamState
{
    bool active;
    bool isMp3;
    bool looping;
    int fsHandle;
    drwav wav;
    drmp3 mp3;
    uint32_t channels;
    uint32_t sampleRate;
    // Frames decoded/queued since the current loop pass began (reset to the post-seek frame
    // index on start, reset again each time SND_FillStreamBuffers loops back to frame 0).
    // Needed because AL_SEC_OFFSET on a queued streaming source only reports the offset
    // *within the currently-playing buffer chunk*, not a running position across the whole
    // stream - there's no direct AL query for that, so SND_GetStreamChannelSaveInfo's
    // fraction is approximated from this instead (see its comment for the small, bounded
    // error this introduces: up to one buffer queue's worth of look-ahead).
    uint64_t framesQueued;
};

// Per-stream-channel decoder state. Indices channel indexing is independent of active partitioning (matching
// g_snd's stream channel range), sized to 53 anyway for the same direct-index-equals-
// channel-index convention as AlLocal::source/channelBuffer. Kept file-static here rather
// than in AlLocal/snd_local.h so that widely-included header doesn't force every file that
// includes it (e.g. r_cinematic.cpp, which has nothing to do with streaming) to also pull
// in dr_wav.h/dr_mp3.h.
static AlStreamState g_streamState[SND_MAX_CHANNELS];

static const int AL_STREAM_BUFFER_COUNT = 4;
static const int AL_STREAM_BUFFER_FRAMES = 8192;

// Miles' MSS_File*Callback (snd_mss.cpp) bridges AIL's file I/O to FS_*; these do the same
// for dr_wav/dr_mp3, since neither library has a concept of a game virtual filesystem.
// Format extension is reachable from data (see WORK.md Phase 5 - Com_GetSoundFileName's
// filename comes straight from the asset CSV, not hardcoded to .wav), so both are wired up.
static size_t AL_StreamReadCallback(void *pUserData, void *pBufferOut, size_t bytesToRead)
{
    AlStreamState *stream = (AlStreamState *)pUserData;
    return FS_Read((uint8_t *)pBufferOut, (uint32_t)bytesToRead, stream->fsHandle);
}

// FS_Seek's zip-archive branch (com_files.cpp, used whenever a streamed sound is packed into an
// .iwd rather than sitting as a loose file on disk) doesn't implement standard SEEK_SET/CUR/END
// semantics - its three origin values are rotated by one relative to what every caller (including
// the original Miles snd_mss.cpp callback, and dr_wav/dr_mp3 here) assumes:
//   want SEEK_SET (absolute)         -> must pass origin 2 to FS_Seek
//   want SEEK_CUR (relative-to-here) -> must pass origin 0 to FS_Seek
//   want SEEK_END (relative-to-EOF)  -> must pass origin 1 to FS_Seek
// This is inherited unmodified from the original decompiled engine, so it isn't safe to fix inside
// FS_Seek itself without risking every other zip-file seek in the game (save data, Miles' own
// zip-streamed audio, etc.) - instead, rotate only here, and only for zip-backed handles; loose
// files go through a plain FS_FileSeek/fseek and are unaffected by this.
static int AL_FixupZipSeekOrigin(int fsHandle, int trueOrigin)
{
    static const int kZipOriginRotation[3] = { 2, 0, 1 }; // SEEK_SET->2, SEEK_CUR->0, SEEK_END->1
    return FS_IsFileInZip(fsHandle) ? kZipOriginRotation[trueOrigin] : trueOrigin;
}

static drwav_bool32 AL_WavSeekCallback(void *pUserData, int offset, drwav_seek_origin origin)
{
    AlStreamState *stream = (AlStreamState *)pUserData;
    FS_Seek(stream->fsHandle, offset, AL_FixupZipSeekOrigin(stream->fsHandle, (int)origin));
    return DRWAV_TRUE;
}

static drwav_bool32 AL_WavTellCallback(void *pUserData, drwav_int64 *pCursor)
{
    AlStreamState *stream = (AlStreamState *)pUserData;
    *pCursor = FS_FTell(stream->fsHandle);
    return DRWAV_TRUE;
}

static drmp3_bool32 AL_Mp3SeekCallback(void *pUserData, int offset, drmp3_seek_origin origin)
{
    AlStreamState *stream = (AlStreamState *)pUserData;
    FS_Seek(stream->fsHandle, offset, AL_FixupZipSeekOrigin(stream->fsHandle, (int)origin));
    return DRMP3_TRUE;
}

static drmp3_bool32 AL_Mp3TellCallback(void *pUserData, drmp3_int64 *pCursor)
{
    AlStreamState *stream = (AlStreamState *)pUserData;
    *pCursor = FS_FTell(stream->fsHandle);
    return DRMP3_TRUE;
}

// Stops, unqueues/deletes all buffers, closes the decoder and file handle for a stream
// channel. Safe to call on an already-inactive channel (no-op).
static void SND_ReleaseStreamChannel(int index)
{
    AlStreamState *stream = &g_streamState[index];
    if (!stream->active)
        return;

    alSourceStop(alGlob.source[index]);
    ALint queued = 0;
    alGetSourcei(alGlob.source[index], AL_BUFFERS_QUEUED, &queued);
    while (queued-- > 0)
    {
        ALuint buf;
        alSourceUnqueueBuffers(alGlob.source[index], 1, &buf);
        alDeleteBuffers(1, &buf);
    }
    alSourcei(alGlob.source[index], AL_BUFFER, 0);

    if (stream->isMp3)
        drmp3_uninit(&stream->mp3);
    else
        drwav_uninit(&stream->wav);
    FS_FCloseFile(stream->fsHandle);
    stream->active = false;
}

// Decodes and queues fresh PCM chunks to bring the channel's buffer queue back up to
// AL_STREAM_BUFFER_COUNT, first unqueuing/deleting any buffers that finished playing.
// Handles looping by seeking back to the start of the audio data when the decoder runs dry.
// Returns false once the stream has ended (not looping) with nothing left queued - the
// caller uses that to know when the channel should stop/free itself.
static bool SND_FillStreamBuffers(int index)
{
    AlStreamState *stream = &g_streamState[index];
    if (!stream->active)
        return false;

    ALuint source = alGlob.source[index];

    ALint processed = 0;
    alGetSourcei(source, AL_BUFFERS_PROCESSED, &processed);
    while (processed-- > 0)
    {
        ALuint buf;
        alSourceUnqueueBuffers(source, 1, &buf);
        alDeleteBuffers(1, &buf);
    }

    ALint queued = 0;
    alGetSourcei(source, AL_BUFFERS_QUEUED, &queued);

    // Reused across calls rather than stack-allocated (32KB) each time; safe because stream
    // channels are always filled one at a time, never interleaved, on a single thread.
    static int16_t chunk[AL_STREAM_BUFFER_FRAMES * 2]; // *2 for stereo worst case

    for (int i = queued; i < AL_STREAM_BUFFER_COUNT; ++i)
    {
        uint64_t framesRead = stream->isMp3
            ? drmp3_read_pcm_frames_s16(&stream->mp3, AL_STREAM_BUFFER_FRAMES, chunk)
            : drwav_read_pcm_frames_s16(&stream->wav, AL_STREAM_BUFFER_FRAMES, chunk);

        if (framesRead == 0)
        {
            if (!stream->looping)
                break;
            if (stream->isMp3)
                drmp3_seek_to_pcm_frame(&stream->mp3, 0);
            else
                drwav_seek_to_pcm_frame(&stream->wav, 0);
            framesRead = stream->isMp3
                ? drmp3_read_pcm_frames_s16(&stream->mp3, AL_STREAM_BUFFER_FRAMES, chunk)
                : drwav_read_pcm_frames_s16(&stream->wav, AL_STREAM_BUFFER_FRAMES, chunk);
            if (framesRead == 0)
                break; // zero-length file - avoid spinning forever
            stream->framesQueued = 0; // starting a fresh loop pass
        }

        ALuint buffer;
        alGenBuffers(1, &buffer);
        ALenum format = (stream->channels == 2) ? AL_FORMAT_STEREO16 : AL_FORMAT_MONO16;
        alBufferData(buffer, format, chunk, (ALsizei)(framesRead * stream->channels * sizeof(int16_t)), stream->sampleRate);
        alSourceQueueBuffers(source, 1, &buffer);
        stream->framesQueued += framesRead;
        ++queued;
    }

    return queued > 0;
}
#endif

void __cdecl SND_Stop2DChannel(int index)
{
    iassert((index >= 0 && index < 0 + g_snd.max_2D_channels));
    SND_ReleaseVoice(index);
    SND_ReleaseChannelBuffer(index);
}

void __cdecl SND_Pause2DChannel(int index)
{
    iassert(index >= 0 && index < 0 + g_snd.max_2D_channels);
    alSourcePause(alGlob.source[index]);
    g_snd.chaninfo[index].paused = 1;
}

void __cdecl SND_Unpause2DChannel(int index, int timeshift)
{
    iassert(index >= 0 && index < 0 + g_snd.max_2D_channels);

    if (!g_snd.chaninfo[index].startDelay)
    {
        alSourcePlay(alGlob.source[index]);
    }

    g_snd.chaninfo[index].soundFileInfo.endtime += timeshift;
    g_snd.chaninfo[index].startTime += timeshift;
    g_snd.chaninfo[index].paused = 0;
}

bool __cdecl SND_Is2DChannelFree(int index)
{
    iassert(index >= 0 && index < 0 + g_snd.max_2D_channels);

    return !g_snd.chaninfo[index].paused && !g_snd.chaninfo[index].startDelay && g_snd.chaninfo[index].alias0 == 0;
}

void __cdecl SND_Stop3DChannel(int index)
{
    iassert(index >= g_snd.max_2D_channels && index < g_snd.max_2D_channels + g_snd.max_3D_channels);

    SND_ReleaseVoice(index);
    SND_ReleaseChannelBuffer(index);
}

void __cdecl SND_Pause3DChannel(int index)
{
    iassert(index >= g_snd.max_2D_channels && index < g_snd.max_2D_channels + g_snd.max_3D_channels);
    alSourcePause(alGlob.source[index]);
    g_snd.chaninfo[index].paused = 1;
}

void __cdecl SND_Unpause3DChannel(int index, int timeshift)
{
    iassert(index >= g_snd.max_2D_channels && index < g_snd.max_2D_channels + g_snd.max_3D_channels);

    if (!g_snd.chaninfo[index].startDelay)
    {
        alSourcePlay(alGlob.source[index]);
    }

    g_snd.chaninfo[index].soundFileInfo.endtime += timeshift;
    g_snd.chaninfo[index].startTime += timeshift;
    g_snd.chaninfo[index].paused = 0;
}

bool __cdecl SND_Is3DChannelFree(int index)
{
    iassert(index >= g_snd.max_2D_channels && index < g_snd.max_2D_channels + g_snd.max_3D_channels);

    return !g_snd.chaninfo[index].paused && !g_snd.chaninfo[index].startDelay && g_snd.chaninfo[index].alias0 == 0;
}

void __cdecl SND_StopStreamChannel(int index)
{
    iassert(index >= g_snd.first_stream_channel && index < g_snd.first_stream_channel + g_snd.max_stream_channels);

    SND_ReleaseVoice(index);
    SND_ReleaseStreamChannel(index);
}

void __cdecl SND_PauseStreamChannel(int index)
{
    iassert(index >= g_snd.first_stream_channel && index < g_snd.first_stream_channel + g_snd.max_stream_channels);
    alSourcePause(alGlob.source[index]);
    g_snd.chaninfo[index].paused = 1;
}

void __cdecl SND_UnpauseStreamChannel(int index, int timeshift)
{
    iassert(index >= g_snd.first_stream_channel && index < g_snd.first_stream_channel + g_snd.max_stream_channels);

    if (!g_snd.chaninfo[index].startDelay)
    {
        alSourcePlay(alGlob.source[index]);
    }

    g_snd.chaninfo[index].soundFileInfo.endtime += timeshift;
    g_snd.chaninfo[index].startTime += timeshift;
    g_snd.chaninfo[index].paused = 0;
}

bool __cdecl SND_IsStreamChannelFree(int index)
{
    iassert(index >= g_snd.first_stream_channel && index < g_snd.first_stream_channel + g_snd.max_stream_channels);

    if (!g_streamState[index].active)
        return 1;

    if (g_snd.chaninfo[index].paused || g_snd.chaninfo[index].startDelay)
        return 0;

    return g_snd.chaninfo[index].alias0 == 0;
}

void __cdecl SND_ApplyChannelMap(ALuint handle, const snd_alias_t *alias, int srcChannelCount)
{
    // KISAK_OPENAL TODO (Phase 4): per-speaker channel-level mapping. 
}

int __cdecl SND_StartAlias2DSample(SndStartAliasInfo *startAliasInfo, int *pChannel)
{
    iassert(startAliasInfo->alias0);
    iassert(SNDALIASFLAGS_GET_TYPE(startAliasInfo->alias0->flags) == SAT_LOADED);
    iassert(startAliasInfo->alias0->soundFile);
    iassert(startAliasInfo->alias0->soundFile->type == SAT_LOADED);
    iassert(startAliasInfo->alias0->soundFile->u.loadSnd);
    iassert(startAliasInfo->alias0->soundFile->exists);
    iassert(startAliasInfo->alias1);
    iassert(SNDALIASFLAGS_GET_TYPE(startAliasInfo->alias1->flags) == SAT_LOADED);
    iassert(startAliasInfo->alias1->soundFile);
    iassert(startAliasInfo->alias1->soundFile->type == SAT_LOADED);
    iassert(startAliasInfo->alias1->soundFile->u.loadSnd);
    iassert(startAliasInfo->alias1->soundFile->exists);

    int entchannel = SNDALIASFLAGS_GET_CHANNEL(startAliasInfo->alias0->flags);
    if (!(startAliasInfo->alias0->flags & SND_ALIAS_T4_BUS) && !SND_HasFreeVoice(entchannel))
        return -1;

    int index = SND_FindFree2DChannel(startAliasInfo, entchannel);
    if (pChannel)
        *pChannel = index;

    if (index < 0)
        return -1;

    iassert(index >= 0 && index < 0 + g_snd.max_2D_channels);

    ALuint source = alGlob.source[index];
    MssSoundCOD4 *sound = &startAliasInfo->alias0->soundFile->u.loadSnd->sound;

    // dr_wav (Phase 3) always decoded loaded sounds to 16-bit PCM, so the format is always
    // mono/stereo 16-bit - no need to replicate MSS_DigitalFormatType's branching here.
    SND_ReleaseChannelBuffer(index);
    ALuint buffer;
    alGenBuffers(1, &buffer);
    ALenum format = (sound->info.channels == 2) ? AL_FORMAT_STEREO16 : AL_FORMAT_MONO16;
    alBufferData(buffer, format, sound->data, sound->info.data_len, sound->info.rate);
    alGlob.channelBuffer[index] = buffer;
    alSourcei(source, AL_BUFFER, buffer);

    MSS_ApplyEqFilter(source, entchannel);

    // AL_PITCH is already a ratio relative to the buffer's native (embedded) rate, unlike
    // Miles' AIL_set_sample_playback_rate which needed the current absolute rate multiplied
    // out by hand - so this is simpler than the Miles branch above, not just a translation.
    float pitch = startAliasInfo->timescale ? startAliasInfo->pitch * (float)g_snd.timescale : startAliasInfo->pitch;
    alSourcef(source, AL_PITCH, pitch);

    float realVolume = startAliasInfo->volume
        * g_snd.volume
        * SND_GetAliasChannelVolume(startAliasInfo->alias0);

    if (g_snd.slaveLerp != 0.0 && !startAliasInfo->master && (startAliasInfo->alias0->flags & 4) != 0)
        realVolume = SND_GetLerpedSlavePercentage(startAliasInfo->alias0->slavePercentage) * realVolume;

    SND_ApplyChannelMap(source, startAliasInfo->alias0, sound->info.channels);
    SND_Set2DChannelVolume(index, realVolume);
    alSourcei(source, AL_LOOPING, (startAliasInfo->alias0->flags & 1) != 0 ? AL_TRUE : AL_FALSE); // matches AIL_set_sample_loop_count's polarity above: flags bit 0 set == looping
    SND_ApplyReverbSend(index, startAliasInfo->alias0);

    // Duration at the pitch-adjusted rate, not the buffer's native rate - matches Miles'
    // behavior above, which queries AIL_sample_ms_position() *after* setting the pitched
    // playback rate, so a pitched-up sound reports a proportionally shorter duration.
    float effectiveRate = sound->info.rate * pitch;
    int total_msec = effectiveRate > 0.0f ? (int)((int64_t)sound->info.samples * 1000 / effectiveRate) : 0;

    if (startAliasInfo->timeshift >= total_msec)
        return SND_SetPlaybackIdNotPlayed(index);

    int start_msec;
    if (startAliasInfo->fraction == 0.0)
    {
        if (startAliasInfo->timeshift)
        {
            start_msec = startAliasInfo->timeshift;
        }
        else if ((startAliasInfo->alias0->flags & 0x20) != 0)
        {
            start_msec = SnapFloatToInt(random() * (float)total_msec) & 0xFFFFFF80;
        }
        else
        {
            start_msec = 0;
        }
    }
    else
    {
        start_msec = SnapFloatToInt((float)total_msec * startAliasInfo->fraction);
    }
    if (start_msec)
        startAliasInfo->startDelay = 0;

    alSourcef(source, AL_SEC_OFFSET, start_msec / 1000.0f);
    if (!startAliasInfo->startDelay
        && (!g_snd.paused || !SND_IsAliasPausable(startAliasInfo->alias0)))
    {
        alSourcePlay(source);
    }

    total_msec += startAliasInfo->startDelay;
    if ((startAliasInfo->alias0->flags & 1) != 0)
        total_msec = 0;
    SND_SetChannelStartInfo(index, startAliasInfo);
    SND_SetSoundFileChannelInfo(index, sound->info.channels, sound->info.rate, total_msec, start_msec, SFLS_LOADED);
    int playbackId = SND_AcquirePlaybackId(index, total_msec);
    SND_TraceT5Start(index, playbackId, startAliasInfo->alias0, false);

    if (playbackId != -1 && !(startAliasInfo->alias0->flags & SND_ALIAS_T4_BUS))
        SND_AddVoice(entchannel);

    return playbackId;
}

void __cdecl SND_Apply3DSpatializationTweaks(ALuint handle, const snd_alias_t *alias)
{
    // KISAK_OPENAL TODO (Phase 4)
}

int __cdecl SND_StartAlias3DSample(SndStartAliasInfo *startAliasInfo, int *pChannel)
{
    iassert(startAliasInfo->alias0);
    iassert(SNDALIASFLAGS_GET_TYPE(startAliasInfo->alias0->flags) == SAT_LOADED);
    iassert(startAliasInfo->alias0->soundFile);
    iassert(startAliasInfo->alias0->soundFile->type == SAT_LOADED);
    iassert(startAliasInfo->alias0->soundFile->u.loadSnd);
    iassert(startAliasInfo->alias0->soundFile->exists);
    iassert(startAliasInfo->alias1);
    iassert(SNDALIASFLAGS_GET_TYPE(startAliasInfo->alias1->flags) == SAT_LOADED);
    iassert(startAliasInfo->alias1->soundFile);
    iassert(startAliasInfo->alias1->soundFile->type == SAT_LOADED);
    iassert(startAliasInfo->alias1->soundFile->u.loadSnd);
    iassert(startAliasInfo->alias1->soundFile->exists);

    int entchannel = (startAliasInfo->alias0->flags & 0x3F00) >> 8;
    if (!(startAliasInfo->alias0->flags & SND_ALIAS_T4_BUS) && !SND_HasFreeVoice(entchannel))
        return -1;
    int index = SND_FindFree3DChannel(startAliasInfo, entchannel);
    if (pChannel)
        *pChannel = index;
    if (index < 0)
        return -1;
    iassert(index >= g_snd.max_2D_channels && index < g_snd.max_2D_channels + g_snd.max_3D_channels);

    ALuint source = alGlob.source[index];
    MssSoundCOD4 *sound = &startAliasInfo->alias0->soundFile->u.loadSnd->sound;
    float distMin = (1.0f - startAliasInfo->lerp) * startAliasInfo->alias0->distMin
        + startAliasInfo->alias1->distMin * startAliasInfo->lerp;
    float distMax = (1.0f - startAliasInfo->lerp) * startAliasInfo->alias0->distMax
        + startAliasInfo->alias1->distMax * startAliasInfo->lerp;

    SND_ReleaseChannelBuffer(index);
    ALuint buffer;
    alGenBuffers(1, &buffer);
    ALenum format = (sound->info.channels == 2) ? AL_FORMAT_STEREO16 : AL_FORMAT_MONO16;
    alBufferData(buffer, format, sound->data, sound->info.data_len, sound->info.rate);
    alGlob.channelBuffer[index] = buffer;
    alSourcei(source, AL_BUFFER, buffer);

    MSS_ApplyEqFilter(source, entchannel);

    const float *listener = g_snd.listeners[SND_GetListenerIndexNearestToOrigin(startAliasInfo->org)].orient.origin;
    float diff[3];
    Vec3Sub(listener, startAliasInfo->org, diff);
    float distance = Vec3Length(diff);
    float attenuation = SND_Attenuate(startAliasInfo->alias0->volumeFalloffCurve, distance, distMin, distMax);
    float realVolume = startAliasInfo->volume
        * attenuation
        * SND_GetAliasChannelVolume(startAliasInfo->alias0);
    realVolume = realVolume * g_snd.volume;
    if (g_snd.slaveLerp != 0.0 && !startAliasInfo->master && (startAliasInfo->alias0->flags & 4) != 0)
        realVolume = SND_GetLerpedSlavePercentage(startAliasInfo->alias0->slavePercentage) * realVolume;

    SND_Apply3DSpatializationTweaks(source, startAliasInfo->alias0);
    SND_Set3DChannelVolume(index, realVolume);
    // distMin/distMax feed OpenAL's automatic distance-attenuation model, which is disabled
    // (alDistanceModel(AL_NONE), see MSS_Init) since SND_Attenuate's curve above already
    // computes the final gain by hand - so unlike Miles' AIL_set_sample_3D_distances there's
    // nothing to set here at all.

    float pitch = startAliasInfo->timescale ? startAliasInfo->pitch * (float)g_snd.timescale : startAliasInfo->pitch;
    alSourcef(source, AL_PITCH, pitch);
    SND_Set3DPosition(index, startAliasInfo->org);
    alSourcei(source, AL_LOOPING, (startAliasInfo->alias0->flags & 1) != 0 ? AL_TRUE : AL_FALSE); // matches AIL_set_sample_loop_count's polarity above: flags bit 0 set == looping
    SND_ApplyReverbSend(index, startAliasInfo->alias0);

    // Duration at the pitch-adjusted rate - see the matching comment in
    // SND_StartAlias2DSample above.
    float effectiveRate = sound->info.rate * pitch;
    int total_msec = effectiveRate > 0.0f ? (int)((int64_t)sound->info.samples * 1000 / effectiveRate) : 0;

    if (startAliasInfo->timeshift >= total_msec)
        return SND_SetPlaybackIdNotPlayed(index);

    int start_msec;
    if (startAliasInfo->fraction == 0.0)
    {
        if (startAliasInfo->timeshift)
        {
            start_msec = startAliasInfo->timeshift;
        }
        else if ((startAliasInfo->alias0->flags & 0x20) != 0)
        {
            start_msec = SnapFloatToInt(random() * (float)total_msec) & 0xFFFFFF80;
        }
        else
        {
            start_msec = 0;
        }
    }
    else
    {
        start_msec = SnapFloatToInt((float)total_msec * startAliasInfo->fraction);
    }
    if (start_msec)
        startAliasInfo->startDelay = 0;

    alSourcef(source, AL_SEC_OFFSET, start_msec / 1000.0f);
    if (!startAliasInfo->startDelay
        && (!g_snd.paused || !SND_IsAliasPausable(startAliasInfo->alias0)))
    {
        alSourcePlay(source);
    }
    int totalMsecForChan = total_msec + startAliasInfo->startDelay;
    if ((startAliasInfo->alias0->flags & 1) != 0)
        totalMsecForChan = 0;
    SND_SetChannelStartInfo(index, startAliasInfo);
    SND_SetSoundFileChannelInfo(index, sound->info.channels, sound->info.rate, totalMsecForChan, start_msec, SFLS_LOADED);
    int playbackId = SND_AcquirePlaybackId(index, totalMsecForChan);
    SND_TraceT5Start(index, playbackId, startAliasInfo->alias0, true);
    if (playbackId != -1 && !(startAliasInfo->alias0->flags & SND_ALIAS_T4_BUS))
        SND_AddVoice(entchannel);
    if (!I_stricmp(snd_debugAlias->current.string, startAliasInfo->alias0->aliasName))
    {
        ALint state = AL_INITIAL;
        ALfloat gain = 0.0f;
        alGetSourcei(source, AL_SOURCE_STATE, &state);
        alGetSourcef(source, AL_GAIN, &gain);
        const size_t sampleCount = sound->info.data_len / sizeof(int16_t);
        int peak = 0;
        double squareSum = 0.0;
        for (size_t n = 0; n < sampleCount; ++n)
        {
            int16_t sample;
            std::memcpy(&sample, sound->data + n * sizeof(sample), sizeof(sample));
            peak = (std::max)(peak, std::abs(static_cast<int>(sample)));
            squareSum += static_cast<double>(sample) * sample;
        }
        const double rms = sampleCount ? std::sqrt(squareSum / sampleCount) / 32768.0 : 0.0;
        SND_DebugAliasPrint(true, startAliasInfo->alias0,
            va("OpenAL channel %d playback %d playing %d gain %.5f length %dms entity %u "
                "emitter=(%.1f %.1f %.1f) listener=(%.1f %.1f %.1f) distance=%.1f range=%.1f..%.1f "
                "aliasVolume=%.4f..%.4f chosenVolume=%.4f attenuation=%.4f channelVolume=%.4f masterVolume=%.4f slaveLerp=%.4f "
                "pcmPeak=%.5f pcmRms=%.5f",
                index, playbackId, state == AL_PLAYING, gain, total_msec, startAliasInfo->sndEnt.field.entIndex,
                startAliasInfo->org[0], startAliasInfo->org[1], startAliasInfo->org[2],
                listener[0], listener[1], listener[2], distance, distMin, distMax,
                startAliasInfo->alias0->volMin, startAliasInfo->alias0->volMax, startAliasInfo->volume,
                attenuation, SND_GetAliasChannelVolume(startAliasInfo->alias0), g_snd.volume, g_snd.slaveLerp,
                peak / 32768.0, rms));
    }
    return playbackId;
}

void __cdecl SND_Set3DStreamPosition(int index, int listenerIndex, const float *org)
{
    iassert(index >= g_snd.first_stream_channel && index < g_snd.first_stream_channel + g_snd.max_stream_channels);

    float delta[3];
    Vec3Sub(org, g_snd.listeners[listenerIndex].orient.origin, delta);
    float transformed[3];
    MatrixTransposeTransformVector(delta, g_snd.listeners[listenerIndex].orient.axis, transformed);
    alSource3f(alGlob.source[index], AL_POSITION, -transformed[1], transformed[2], -transformed[0]);
}

double __cdecl SND_GetStream3DVolumeFallOff(int index, int listenerIndex)
{
    float diff[3]; // [esp+10h] [ebp-24h] BYREF
    float maxdist; // [esp+1Ch] [ebp-18h]
    float dist; // [esp+20h] [ebp-14h]
    float lerp; // [esp+24h] [ebp-10h]
    const snd_alias_t *alias1; // [esp+28h] [ebp-Ch]
    const snd_alias_t *alias0; // [esp+2Ch] [ebp-8h]
    float mindist; // [esp+30h] [ebp-4h]

    iassert(index >= g_snd.first_stream_channel && index < g_snd.max_stream_channels + g_snd.first_stream_channel);

    alias0 = g_snd.chaninfo[index].alias0;
    alias1 = g_snd.chaninfo[index].alias1;
    if (!SND_IsSpatialAlias(alias0))
        MyAssertHandler(
            ".\\win32\\snd_driver.cpp",
            585,
            0,
            "%s",
            "SND_IsAliasChannel3D( SNDALIASFLAGS_GET_CHANNEL( alias0->flags ) )");
    Vec3Sub(g_snd.listeners[listenerIndex].orient.origin, g_snd.chaninfo[index].org, diff);
    dist = Vec3Length(diff);
    lerp = g_snd.chaninfo[index].lerp;
    mindist = (1.0 - lerp) * alias0->distMin + alias1->distMin * lerp;
    maxdist = (1.0 - lerp) * alias0->distMax + alias1->distMax * lerp;
    return SND_Attenuate(alias0->volumeFalloffCurve, dist, mindist, maxdist);
}


int __cdecl SND_StartAliasStreamOnChannel(SndStartAliasInfo *startAliasInfo, int index)
{
    iassert(startAliasInfo->alias0);
    iassert(SNDALIASFLAGS_GET_TYPE(startAliasInfo->alias0->flags) == SAT_STREAMED);
    iassert(startAliasInfo->alias1);
    iassert(SNDALIASFLAGS_GET_TYPE(startAliasInfo->alias1->flags) == SAT_STREAMED);
    iassert((index >= g_snd.first_stream_channel && index < g_snd.first_stream_channel + g_snd.max_stream_channels));

    bool fsInitialized = FS_Initialized();
    iassert(fsInitialized);

    int entchannel = SNDALIASFLAGS_GET_CHANNEL(startAliasInfo->alias0->flags);
    if (!(startAliasInfo->alias0->flags & SND_ALIAS_T4_BUS) && !SND_HasFreeVoice(entchannel))
        return -1;

    char filename[128];
    Com_GetSoundFileName(startAliasInfo->alias0, filename, 128);

    if (!startAliasInfo->alias0->soundFile->exists)
    {
        Com_DPrintf(
            CON_CHANNEL_SOUND,
            "Tried to play streamed sound '%s' from alias '%s', but it was not found at load time.\n",
            filename,
            startAliasInfo->alias0->aliasName);
        return SND_SetPlaybackIdNotPlayed(index);
    }

    char realname[256];
    Com_sprintf(realname, 0x100u, "sound/%s", filename);

    SND_ReleaseStreamChannel(index); // close any previous stream still open on this channel

    AlStreamState *stream = &g_streamState[index];
    memset(stream, 0, sizeof(*stream));

    uint32_t openResult = (FS_FOpenFileReadStream(realname, &stream->fsHandle) & 0x80000000) == 0;
    if (!openResult)
    {
        Com_PrintError(CON_CHANNEL_SOUND, "Couldn't play stream '%s' from alias '%s' - file not found\n", realname, startAliasInfo->alias0->aliasName);
        return SND_SetPlaybackIdNotPlayed(index);
    }

    size_t nameLen = strlen(filename);
    stream->isMp3 = nameLen >= 4 && I_stricmp(filename + nameLen - 4, ".mp3") == 0;

    bool decoderOk = stream->isMp3
        ? drmp3_init(&stream->mp3, AL_StreamReadCallback, AL_Mp3SeekCallback, AL_Mp3TellCallback, NULL, stream, NULL)
        : drwav_init(&stream->wav, AL_StreamReadCallback, AL_WavSeekCallback, AL_WavTellCallback, stream, NULL);

    if (!decoderOk)
    {
        FS_FCloseFile(stream->fsHandle);
        Com_PrintError(CON_CHANNEL_SOUND, "Couldn't play stream '%s' from alias '%s' - invalid or corrupted format\n", realname, startAliasInfo->alias0->aliasName);
        return SND_SetPlaybackIdNotPlayed(index);
    }

    stream->channels = stream->isMp3 ? stream->mp3.channels : stream->wav.channels;
    stream->sampleRate = stream->isMp3 ? stream->mp3.sampleRate : stream->wav.sampleRate;
    stream->looping = (startAliasInfo->alias0->flags & 1) != 0; // matches AIL_set_stream_loop_count's polarity above: flags bit 0 set == looping
    stream->active = true;

    int srcChannelCount = stream->channels;
    int baserate = stream->sampleRate;

    // dr_mp3 doesn't know its total frame count up front the way dr_wav does from the RIFF
    // header - drmp3_get_pcm_frame_count does a one-time scan to find it, paid once here at
    // stream start (same spirit as the one-time cost of opening/parsing the file at all).
    uint64_t totalFrames = stream->isMp3
        ? drmp3_get_pcm_frame_count(&stream->mp3)
        : stream->wav.totalPCMFrameCount;

    ALuint source = alGlob.source[index];
    MSS_ApplyEqFilter(source, entchannel);

    float pitch = startAliasInfo->timescale ? startAliasInfo->pitch * (float)g_snd.timescale : startAliasInfo->pitch;
    alSourcef(source, AL_PITCH, pitch);

    // Duration at the pitch-adjusted rate, not the buffer's native rate - see the matching
    // comment in SND_StartAlias2DSample. Computed after `pitch` above is known, unlike the
    // loaded-sound versions, since streaming has no separate "set sample info" step to hang
    // this off of.
    float effectiveRate = baserate * pitch;
    int total_msec = effectiveRate > 0.0f ? (int)((int64_t)totalFrames * 1000 / effectiveRate) : 0;

    float realVolume = startAliasInfo->volume
        * g_snd.volume
        * SND_GetAliasChannelVolume(startAliasInfo->alias0);
    if (g_snd.slaveLerp != 0.0 && !startAliasInfo->master && (startAliasInfo->alias0->flags & 4) != 0)
        realVolume = SND_GetLerpedSlavePercentage(startAliasInfo->alias0->slavePercentage) * realVolume;

    alSourcei(source, AL_LOOPING, AL_FALSE); // looping is handled by SND_FillStreamBuffers re-queuing, not AL_LOOPING
    SND_ApplyReverbSend(index, startAliasInfo->alias0);

    if (startAliasInfo->timeshift >= total_msec && total_msec != 0)
    {
        SND_ReleaseStreamChannel(index);
        return SND_SetPlaybackIdNotPlayed(index);
    }

    if (total_msec == 0 && totalFrames == 0)
    {
        SND_ReleaseStreamChannel(index);
        Com_PrintError(CON_CHANNEL_ERROR, "ERROR: Sound file '%s' is zero length, invalid\n", realname);
        return SND_SetPlaybackIdNotPlayed(index);
    }

    int start_msec;
    if (startAliasInfo->fraction == 0.0)
    {
        if (startAliasInfo->timeshift)
        {
            start_msec = startAliasInfo->timeshift;
        }
        else if ((startAliasInfo->alias0->flags & 0x20) != 0)
        {
            start_msec = SnapFloatToInt(random() * (float)total_msec) & 0xFFFFFF80;
        }
        else
        {
            start_msec = 0;
        }
    }
    else
    {
        start_msec = SnapFloatToInt((float)total_msec * startAliasInfo->fraction);
    }
    if (start_msec)
        startAliasInfo->startDelay = 0;

    if (start_msec > 0 && baserate > 0)
    {
        uint64_t targetFrame = (uint64_t)start_msec * baserate / 1000;
        if (stream->isMp3)
            drmp3_seek_to_pcm_frame(&stream->mp3, targetFrame);
        else
            drwav_seek_to_pcm_frame(&stream->wav, targetFrame);
        stream->framesQueued = targetFrame; // SND_FillStreamBuffers adds onto this below
    }

    SND_FillStreamBuffers(index);

    if (!startAliasInfo->startDelay
        && (!g_snd.paused || !SND_IsAliasPausable(startAliasInfo->alias0)))
    {
        alSourcePlay(source);
    }

    int totalMsecForChan = total_msec + startAliasInfo->startDelay;
    if ((startAliasInfo->alias0->flags & 1) != 0)
        totalMsecForChan = 0;

    float *org = g_snd.chaninfo[index].org;
    *org = startAliasInfo->org[0];
    org[1] = startAliasInfo->org[1];
    org[2] = startAliasInfo->org[2];
    SND_SetChannelStartInfo(index, startAliasInfo);
    SND_SetSoundFileChannelInfo(index, srcChannelCount, baserate, totalMsecForChan, start_msec, SFLS_LOADED);

    if (SND_IsSpatialAlias(g_snd.chaninfo[index].alias0))
    {
        SND_GetCurrent3DPosition(g_snd.chaninfo[index].sndEnt, g_snd.chaninfo[index].offset, g_snd.chaninfo[index].org);
        int listenerIndex = SND_GetListenerIndexNearestToOrigin(g_snd.chaninfo[index].org);
        SND_Set3DStreamPosition(index, listenerIndex, g_snd.chaninfo[index].org);
        realVolume = (float)SND_GetStream3DVolumeFallOff(index, listenerIndex) * realVolume;
    }
    else
    {
        SND_ApplyChannelMap(source, startAliasInfo->alias0, srcChannelCount);
    }
    SND_SetStreamChannelVolume(index, realVolume);

    int playbackId = SND_AcquirePlaybackId(index, totalMsecForChan);
    if (playbackId != -1 && !(startAliasInfo->alias0->flags & SND_ALIAS_T4_BUS))
        SND_AddVoice(entchannel);
    return playbackId;
}

// snd_roomStrings[27] (snd.cpp) is the exact same 26-name, same-order I3DL2/EAX preset list
// as these - verified name-for-name, not assumed - so this is a mechanical 1:1 copy, not a
// design decision. SND_RoomtypeFromString (snd.cpp) maps a string to an index into this
// same list, so the two arrays must stay in lockstep.
static const EFXEAXREVERBPROPERTIES AL_RoomPresets[26] =
{
    EFX_REVERB_PRESET_GENERIC,
    EFX_REVERB_PRESET_PADDEDCELL,
    EFX_REVERB_PRESET_ROOM,
    EFX_REVERB_PRESET_BATHROOM,
    EFX_REVERB_PRESET_LIVINGROOM,
    EFX_REVERB_PRESET_STONEROOM,
    EFX_REVERB_PRESET_AUDITORIUM,
    EFX_REVERB_PRESET_CONCERTHALL,
    EFX_REVERB_PRESET_CAVE,
    EFX_REVERB_PRESET_ARENA,
    EFX_REVERB_PRESET_HANGAR,
    EFX_REVERB_PRESET_CARPETEDHALLWAY,
    EFX_REVERB_PRESET_HALLWAY,
    EFX_REVERB_PRESET_STONECORRIDOR,
    EFX_REVERB_PRESET_ALLEY,
    EFX_REVERB_PRESET_FOREST,
    EFX_REVERB_PRESET_CITY,
    EFX_REVERB_PRESET_MOUNTAINS,
    EFX_REVERB_PRESET_QUARRY,
    EFX_REVERB_PRESET_PLAIN,
    EFX_REVERB_PRESET_PARKINGLOT,
    EFX_REVERB_PRESET_SEWERPIPE,
    EFX_REVERB_PRESET_UNDERWATER,
    EFX_REVERB_PRESET_DRUGGED,
    EFX_REVERB_PRESET_DIZZY,
    EFX_REVERB_PRESET_PSYCHOTIC,
};

static void AL_ApplyReverbPreset(ALuint effect, const EFXEAXREVERBPROPERTIES &props)
{
    alEffectf(effect, AL_EAXREVERB_DENSITY, props.flDensity);
    alEffectf(effect, AL_EAXREVERB_DIFFUSION, props.flDiffusion);
    alEffectf(effect, AL_EAXREVERB_GAIN, props.flGain);
    alEffectf(effect, AL_EAXREVERB_GAINHF, props.flGainHF);
    alEffectf(effect, AL_EAXREVERB_GAINLF, props.flGainLF);
    alEffectf(effect, AL_EAXREVERB_DECAY_TIME, props.flDecayTime);
    alEffectf(effect, AL_EAXREVERB_DECAY_HFRATIO, props.flDecayHFRatio);
    alEffectf(effect, AL_EAXREVERB_DECAY_LFRATIO, props.flDecayLFRatio);
    alEffectf(effect, AL_EAXREVERB_REFLECTIONS_GAIN, props.flReflectionsGain);
    alEffectf(effect, AL_EAXREVERB_REFLECTIONS_DELAY, props.flReflectionsDelay);
    alEffectfv(effect, AL_EAXREVERB_REFLECTIONS_PAN, props.flReflectionsPan);
    alEffectf(effect, AL_EAXREVERB_LATE_REVERB_GAIN, props.flLateReverbGain);
    alEffectf(effect, AL_EAXREVERB_LATE_REVERB_DELAY, props.flLateReverbDelay);
    alEffectfv(effect, AL_EAXREVERB_LATE_REVERB_PAN, props.flLateReverbPan);
    alEffectf(effect, AL_EAXREVERB_ECHO_TIME, props.flEchoTime);
    alEffectf(effect, AL_EAXREVERB_ECHO_DEPTH, props.flEchoDepth);
    alEffectf(effect, AL_EAXREVERB_MODULATION_TIME, props.flModulationTime);
    alEffectf(effect, AL_EAXREVERB_MODULATION_DEPTH, props.flModulationDepth);
    alEffectf(effect, AL_EAXREVERB_AIR_ABSORPTION_GAINHF, props.flAirAbsorptionGainHF);
    alEffectf(effect, AL_EAXREVERB_HFREFERENCE, props.flHFReference);
    alEffectf(effect, AL_EAXREVERB_LFREFERENCE, props.flLFReference);
    alEffectf(effect, AL_EAXREVERB_ROOM_ROLLOFF_FACTOR, props.flRoomRolloffFactor);
    alEffecti(effect, AL_EAXREVERB_DECAY_HFLIMIT, props.iDecayHFLimit);
}

// Sets the per-channel wet-send *gain* (AL_AUXILIARY_SEND_FILTER has no gain parameter of
// its own - see AlLocal::sendFilter's comment in snd_local.h for why a lowpass filter is
// used purely as a gain carrier here) and wires the channel's source to the global reverb
// aux slot. MSS_GetDryLevel() is hardcoded to 1.0f in the existing Miles code (dead code,
// see WORK.md Phase 6) so there's no dry-side control to port - the dry/direct path is left
// at its default (unfiltered, full AL_GAIN) which already matches "dry always 1.0".
void SND_ApplyReverbSend(int index, const snd_alias_t *alias)
{
    float wet = MSS_GetWetLevel(alias);
    alFilterf(alGlob.sendFilter[index], AL_LOWPASS_GAIN, wet);
    alFilterf(alGlob.sendFilter[index], AL_LOWPASS_GAINHF, 1.0f);
    alSource3i(alGlob.source[index], AL_AUXILIARY_SEND_FILTER, alGlob.auxSlot, 0, alGlob.sendFilter[index]);
}

void __cdecl SND_SetRoomtype(int roomtype)
{
    iassert(roomtype >= 0 && roomtype < ARRAY_COUNT(AL_RoomPresets));
    AL_ApplyReverbPreset(alGlob.reverbEffect, AL_RoomPresets[roomtype]);
    alAuxiliaryEffectSloti(alGlob.auxSlot, AL_EFFECTSLOT_EFFECT, alGlob.reverbEffect);
}

void __cdecl SND_UpdateEqs()
{
    // Mirrors the Miles loop, but MSS_ApplyEqFilter (snd_al.cpp) is a deliberate no-op
    for (int channelIndex = 0; channelIndex < 53; ++channelIndex)
    {
        MSS_ApplyEqFilter(alGlob.source[channelIndex], g_snd.chaninfo[channelIndex].entchannel);
    }
}

void __cdecl SND_SetEqParams(
    uint32_t entchannel,
    int eqIndex,
    uint32_t band,
    SND_EQTYPE type,
    float gain,
    float freq,
    float q)
{
    iassert(entchannel >= 0 && entchannel < 64);
    iassert(band >= 0 && band < 3);
    iassert(freq >= 0 && freq <= 20000);
    iassert(q > 0);

    iassert((unsigned)eqIndex < ARRAY_COUNT(alGlob.eq));

    alGlob.eq[eqIndex].params[band][entchannel].enabled = 1;
    alGlob.eq[eqIndex].params[band][entchannel].gain = gain;
    alGlob.eq[eqIndex].params[band][entchannel].freq = freq;
    alGlob.eq[eqIndex].params[band][entchannel].q = q;
    alGlob.eq[eqIndex].params[band][entchannel].type = type;

#ifndef KISAK_XBOX
    SND_UpdateEqs();
#endif
}

void __cdecl SND_SetEqType(uint32_t entchannel, int eqIndex, uint32_t band, SND_EQTYPE type)
{
    iassert(entchannel >= 0 && entchannel < 64);
    iassert(band >= 0 && band < 3);

    iassert((unsigned)eqIndex < ARRAY_COUNT(alGlob.eq));

    alGlob.eq[eqIndex].params[band][entchannel].enabled = 1;
    alGlob.eq[eqIndex].params[band][entchannel].type = type;
}

void __cdecl SND_SetEqFreq(uint32_t entchannel, int eqIndex, uint32_t band, float freq)
{
    iassert(entchannel >= 0 && entchannel < 64);
    iassert(band >= 0 && band < 3);
    iassert(freq >= 0 && freq <= 20000);

    iassert((unsigned)eqIndex < ARRAY_COUNT(alGlob.eq));

    alGlob.eq[eqIndex].params[band][entchannel].enabled = 1;
    alGlob.eq[eqIndex].params[band][entchannel].freq = freq;
}

void __cdecl SND_SetEqGain(uint32_t entchannel, int eqIndex, uint32_t band, float gain)
{
    iassert(entchannel >= 0 && entchannel < 64);
    iassert(band >= 0 && band < 3);

    iassert((unsigned)eqIndex < ARRAY_COUNT(alGlob.eq));
    alGlob.eq[eqIndex].params[band][entchannel].enabled = 1;
    alGlob.eq[eqIndex].params[band][entchannel].gain = gain;
}

void __cdecl SND_SetEqQ(uint32_t entchannel, int eqIndex, uint32_t band, float q)
{
    iassert(entchannel >= 0 && entchannel < 64);
    iassert(band >= 0 && band < 3);
    iassert(q > 0);

    iassert((unsigned)eqIndex < ARRAY_COUNT(alGlob.eq));

    alGlob.eq[eqIndex].params[band][entchannel].enabled = 1;
    alGlob.eq[eqIndex].params[band][entchannel].q = q;

#ifndef KISAK_XBOX
    SND_UpdateEqs();
#endif
}

void __cdecl SND_DisableEq(uint32_t entchannel, int eqIndex, uint32_t band)
{
    iassert(entchannel >= 0 && entchannel < 64);
    iassert(band >= 0 && band < 3);

    iassert((unsigned)eqIndex < ARRAY_COUNT(alGlob.eq));

    alGlob.eq[eqIndex].params[band][entchannel].enabled = 0;
}

void __cdecl SND_SaveEq(MemoryFile *memFile)
{
    int band; // [esp+0h] [ebp-Ch]
    int entchannel; // [esp+4h] [ebp-8h]
    int eqIndex; // [esp+8h] [ebp-4h]

    for (eqIndex = 0; eqIndex < 2; ++eqIndex)
    {
        for (band = 0; band < 3; ++band)
        {
            for (entchannel = 0; entchannel < 64; ++entchannel)
            {
                MemFile_WriteData(memFile, 20, &alGlob.eq[eqIndex].params[band][entchannel]);
            }
        }
    }
}

void __cdecl SND_RestoreEq(MemoryFile *memFile)
{
    int band; // [esp+0h] [ebp-Ch]
    int entchannel; // [esp+4h] [ebp-8h]
    int eqIndex; // [esp+8h] [ebp-4h]

    for (eqIndex = 0; eqIndex < 2; ++eqIndex)
    {
        for (band = 0; band < 3; ++band)
        {
            for (entchannel = 0; entchannel < 64; ++entchannel)
            {
                MemFile_ReadData(memFile, 20, (uint8_t *)&alGlob.eq[eqIndex].params[band][entchannel]);
            }
        }
    }
}

void __cdecl SND_PrintEqParams()
{
    float *v0; // edx
    snd_entchannel_info_t *channelName; // [esp+18h] [ebp-24h]
    int band; // [esp+1Ch] [ebp-20h]
    int entchannel; // [esp+20h] [ebp-1Ch]
    int eqIndex; // [esp+24h] [ebp-18h]

    Com_Printf(CON_CHANNEL_SOUND, "Current EQ Settings\n---------------\n");
    for (entchannel = 0; entchannel < g_snd.entchannel_count; ++entchannel)
    {
        channelName = SND_GetEntChannelName(entchannel);
        Com_Printf(CON_CHANNEL_SOUND, "+ %s\n", channelName->name);
        for (eqIndex = 0; eqIndex < 2; ++eqIndex)
        {
            for (band = 0; band < 3; ++band)
            {
                v0 = (float *)&alGlob.eq[eqIndex].params[band][entchannel];
                if ((uint8_t) * ((uint32_t *)v0 + 4))
                    Com_Printf(CON_CHANNEL_SOUND, "\t%i %s %f Hz %f dB %f q\n", band, snd_eqTypeStrings[*(uint32_t *)v0], v0[2], v0[1], v0[3]);
            }
        }
    }
}

float __cdecl SND_Get2DChannelVolume(int index)
{
    iassert(index >= 0 && index < 0 + g_snd.max_2D_channels);

    // Unlike Miles' separate left/right levels, AL_GAIN is a single scalar regardless of
    // channel count - no srcChannelCount branching needed on this side.
    ALfloat gain;
    alGetSourcef(alGlob.source[index], AL_GAIN, &gain);
    return gain;
}

void __cdecl SND_Set2DChannelVolume(int index, float volume)
{
    iassert(index >= 0 && index < 0 + g_snd.max_2D_channels);

    alSourcef(alGlob.source[index], AL_GAIN, volume);
}

float __cdecl SND_Get3DChannelVolume(int index)
{
    iassert(index >= g_snd.max_2D_channels && index < g_snd.max_2D_channels + g_snd.max_3D_channels);

    ALfloat gain;
    alGetSourcef(alGlob.source[index], AL_GAIN, &gain);
    return gain;
}

void __cdecl SND_Set3DChannelVolume(int index, float volume)
{
    iassert(index >= g_snd.max_2D_channels && index < g_snd.max_2D_channels + g_snd.max_3D_channels);

    alSourcef(alGlob.source[index], AL_GAIN, volume);
}

float __cdecl SND_GetStreamChannelVolume(int index)
{
    iassert(index >= g_snd.first_stream_channel && index < g_snd.first_stream_channel + g_snd.max_stream_channels);

    ALfloat gain;
    alGetSourcef(alGlob.source[index], AL_GAIN, &gain);
    return gain;
}

void __cdecl SND_SetStreamChannelVolume(int index, float volume)
{
    iassert(index >= g_snd.first_stream_channel && index < g_snd.first_stream_channel + g_snd.max_stream_channels);

    alSourcef(alGlob.source[index], AL_GAIN, volume);
}

int __cdecl SND_Get2DChannelPlaybackRate(int index)
{
    iassert(index >= 0 && index < 0 + g_snd.max_2D_channels);

    ALfloat pitch;
    alGetSourcef(alGlob.source[index], AL_PITCH, &pitch);
    return SnapFloatToInt(pitch * g_snd.chaninfo[index].soundFileInfo.baserate);
}

void __cdecl SND_Set2DChannelPlaybackRate(int index, int rate)
{
    iassert(index >= 0 && index < 0 + g_snd.max_2D_channels);
    int baserate = g_snd.chaninfo[index].soundFileInfo.baserate;
    alSourcef(alGlob.source[index], AL_PITCH, baserate ? (float)rate / baserate : 1.0f);
}

int __cdecl SND_Get3DChannelPlaybackRate(int index)
{
    iassert(index >= g_snd.max_2D_channels && index < g_snd.max_2D_channels + g_snd.max_3D_channels);

    ALfloat pitch;
    alGetSourcef(alGlob.source[index], AL_PITCH, &pitch);
    return SnapFloatToInt(pitch * g_snd.chaninfo[index].soundFileInfo.baserate);
}

void __cdecl SND_Set3DChannelPlaybackRate(int index, int rate)
{
    iassert(index >= g_snd.max_2D_channels && index < g_snd.max_2D_channels + g_snd.max_3D_channels);

    int baserate = g_snd.chaninfo[index].soundFileInfo.baserate;
    alSourcef(alGlob.source[index], AL_PITCH, baserate ? (float)rate / baserate : 1.0f);
}

int __cdecl SND_GetStreamChannelPlaybackRate(int index)
{
    iassert(index >= g_snd.first_stream_channel && index < g_snd.first_stream_channel + g_snd.max_stream_channels);

    // See SND_Get2DChannelPlaybackRate - same AL_PITCH-is-a-ratio conversion.
    ALfloat pitch;
    alGetSourcef(alGlob.source[index], AL_PITCH, &pitch);
    return SnapFloatToInt(pitch * g_snd.chaninfo[index].soundFileInfo.baserate);
}

void __cdecl SND_SetStreamChannelPlaybackRate(int index, int rate)
{
    iassert(index >= g_snd.first_stream_channel && index < g_snd.first_stream_channel + g_snd.max_stream_channels);

    int baserate = g_snd.chaninfo[index].soundFileInfo.baserate;
    alSourcef(alGlob.source[index], AL_PITCH, baserate ? (float)rate / baserate : 1.0f);
}

void __cdecl SND_Update2DChannelReverb(int index)
{
    iassert(index >= 0 && index < 0 + g_snd.max_2D_channels);

    SND_ApplyReverbSend(index, g_snd.chaninfo[index].alias0);
}

void __cdecl SND_Update3DChannelReverb(int index)
{
    iassert(index >= g_snd.max_2D_channels && index < g_snd.max_2D_channels + g_snd.max_3D_channels);

    SND_ApplyReverbSend(index, g_snd.chaninfo[index].alias0);
}

void __cdecl SND_UpdateStreamChannelReverb(int index)
{
    iassert(index >= g_snd.first_stream_channel && index < g_snd.first_stream_channel + g_snd.max_stream_channels);

    SND_ApplyReverbSend(index, g_snd.chaninfo[index].alias0);
}

int __cdecl SND_Get2DChannelLength(int index)
{
    iassert(index >= 0 && index < 0 + g_snd.max_2D_channels);

    return g_snd.chaninfo[index].totalMsec;
}

int __cdecl SND_Get3DChannelLength(int index)
{
    iassert(index >= g_snd.max_2D_channels && index < g_snd.max_2D_channels + g_snd.max_3D_channels);

    return g_snd.chaninfo[index].totalMsec;
}

int __cdecl SND_GetStreamChannelLength(int index)
{
    iassert(index >= g_snd.first_stream_channel && index < g_snd.first_stream_channel + g_snd.max_stream_channels);

    return g_snd.chaninfo[index].totalMsec;
}

void __cdecl SND_Get2DChannelSaveInfo(int index, snd_save_2D_sample_t *info)
{
    iassert(index >= 0 && index < 0 + g_snd.max_2D_channels);

    ALuint source = alGlob.source[index];
    ALfloat offsetSec = 0.0f;
    alGetSourcef(source, AL_SEC_OFFSET, &offsetSec);
    int totalMsec = g_snd.chaninfo[index].totalMsec;
    info->fraction = totalMsec > 0 ? (offsetSec * 1000.0f) / totalMsec : 0.0f;
    info->pitch = g_snd.chaninfo[index].pitch;

    ALfloat gain = 0.0f;
    alGetSourcef(source, AL_GAIN, &gain);
    if (g_snd.volume == 0.0)
        info->volume = g_snd.chaninfo[index].basevolume;
    else
        info->volume = gain / g_snd.volume;
}

void __cdecl SND_Set2DChannelFromSaveInfo(int index, snd_save_2D_sample_t *info)
{
    float volume; // [esp+4h] [ebp-4h]

    iassert(index >= 0 && index < 0 + g_snd.max_2D_channels);

    volume = info->volume * g_snd.volume;
    SND_Set2DChannelVolume(index, volume);
}

void __cdecl SND_Get3DChannelSaveInfo(int index, snd_save_3D_sample_t *info)
{
    iassert(index >= g_snd.max_2D_channels && index < g_snd.max_2D_channels + g_snd.max_3D_channels);

    ALuint source = alGlob.source[index];
    ALfloat offsetSec = 0.0f;
    alGetSourcef(source, AL_SEC_OFFSET, &offsetSec);
    int totalMsec = g_snd.chaninfo[index].totalMsec;
    info->fraction = totalMsec > 0 ? (offsetSec * 1000.0f) / totalMsec : 0.0f;
    info->pitch = g_snd.chaninfo[index].pitch;

    ALfloat gain = 0.0f;
    alGetSourcef(source, AL_GAIN, &gain);
    if (g_snd.volume == 0.0)
        info->volume = g_snd.chaninfo[index].basevolume;
    else
        info->volume = gain / g_snd.volume;

    alGetSource3f(source, AL_POSITION, &info->org[0], &info->org[1], &info->org[2]);
}

void __cdecl SND_GetStreamChannelSaveInfo(int index, snd_save_stream_t *info)
{
    iassert(index >= g_snd.first_stream_channel && index < g_snd.first_stream_channel + g_snd.max_stream_channels);

    AlStreamState *stream = &g_streamState[index];
    int baserate = g_snd.chaninfo[index].soundFileInfo.baserate;
    int totalMsec = g_snd.chaninfo[index].totalMsec;
    if (totalMsec > 0 && baserate > 0)
    {
        uint64_t totalFrames = (uint64_t)totalMsec * baserate / 1000;
        info->fraction = totalFrames > 0 ? (float)stream->framesQueued / totalFrames : 0.0f;
    }
    else
    {
        info->fraction = 0.0f;
    }

    ALuint source = alGlob.source[index];
    ALfloat alPitch = 1.0f;
    alGetSourcef(source, AL_PITCH, &alPitch);
    int rate = SnapFloatToInt(alPitch * baserate);
    if (g_snd.chaninfo[index].timescale)
        rate = SnapFloatToInt((float)rate / g_snd.timescale);
    info->rate = rate;

    info->basevolume = g_snd.chaninfo[index].basevolume;
    ALfloat gain = 0.0f;
    alGetSourcef(source, AL_GAIN, &gain);
    if (g_snd.volume == 0.0)
        info->volume = g_snd.chaninfo[index].basevolume;
    else
        info->volume = gain / g_snd.volume;

    float *org = g_snd.chaninfo[index].org;
    info->org[0] = org[0];
    info->org[1] = org[1];
    info->org[2] = org[2];
}

void __cdecl SND_SetStreamChannelFromSaveInfo(int index, snd_save_stream_t *info)
{
    float volume; // [esp+4h] [ebp-4h]

    iassert(index >= g_snd.first_stream_channel && index < g_snd.first_stream_channel + g_snd.max_stream_channels);

    volume = info->volume * g_snd.volume;
    SND_SetStreamChannelVolume(index, volume);
}

int __cdecl SND_GetSoundFileSize(uint32_t *pSoundFile)
{
    iassert(pSoundFile);

    return pSoundFile[2];
}

void __cdecl SND_DriverPostUpdate()
{
#ifndef KISAK_XBOX
    SND_UpdateEqs();
#endif
    KISAK_NULLSUB();
}

void __cdecl SND_Update2DChannel(int i, int frametime)
{
    float v2; // [esp+4h] [ebp-18h]
    float volume; // [esp+8h] [ebp-14h]
    float volumea; // [esp+8h] [ebp-14h]
    const snd_alias_t *alias1; // [esp+Ch] [ebp-10h]
    const snd_alias_t *alias0; // [esp+10h] [ebp-Ch]
    snd_channel_info_t *chaninfo; // [esp+18h] [ebp-4h]

    iassert(i >= 0 && i < 0 + g_snd.max_2D_channels);

    chaninfo = &g_snd.chaninfo[i];
    if (!chaninfo->paused)
    {
        alias0 = chaninfo->alias0;
        alias1 = chaninfo->alias1;
        iassert(alias0);
        iassert(alias1);

        volume = chaninfo->basevolume;

        ALint state;
        alGetSourcei(alGlob.source[i], AL_SOURCE_STATE, &state);
        SND_TraceT5Advance(i, state);
        bool finishedOrChaining = (!chaninfo->startDelay && state == AL_STOPPED)
            || (!(alias0->flags & SND_ALIAS_T4_BUS) && alias0->chainAliasName
                && chaninfo->totalMsec + chaninfo->startTime - g_snd.time <= 0);
        if (finishedOrChaining)
        {
            SND_StopChannelAndPlayChainAlias(i);
        }
        else
        {
            if (g_snd.slaveLerp != 0.0 && !g_snd.chaninfo[i].master && (alias0->flags & 4) != 0)
                volume = SND_GetLerpedSlavePercentage(alias0->slavePercentage) * volume;
            iassert(SNDALIASFLAGS_GET_CHANNEL(alias0->flags) < 64);
            volumea = volume * SND_GetAliasChannelVolume(alias0);
            v2 = volumea * g_snd.volume;
            SND_Set2DChannelVolume(i, v2);
            MSS_ResumeSample(i, frametime);
        }
    }
}

void __cdecl SND_Update3DChannel(int i, int frametime)
{
    double v2; // st7
    double LerpedSlavePercentage; // st7
    float v4; // [esp+Ch] [ebp-48h]
    float radius; // [esp+10h] [ebp-44h]
    snd_listener *a; // [esp+14h] [ebp-40h]
    float diff[3]; // [esp+1Ch] [ebp-38h] BYREF
    float volume; // [esp+28h] [ebp-2Ch]
    float lerp; // [esp+2Ch] [ebp-28h]
    const snd_alias_t *alias1; // [esp+30h] [ebp-24h]
    float distMin; // [esp+34h] [ebp-20h]
    const snd_alias_t *alias0; // [esp+38h] [ebp-1Ch]
    float org[3]; // [esp+3Ch] [ebp-18h] BYREF
    int timeleft; // [esp+48h] [ebp-Ch]
    float distMax; // [esp+4Ch] [ebp-8h]
    snd_channel_info_t *chaninfo; // [esp+50h] [ebp-4h]

    iassert(i >= g_snd.max_2D_channels && i < g_snd.max_2D_channels + g_snd.max_3D_channels);
    chaninfo = &g_snd.chaninfo[i];
    if (!chaninfo->paused)
    {
        alias0 = chaninfo->alias0;
        alias1 = chaninfo->alias1;
        iassert(alias0);
        iassert(alias1);
        lerp = chaninfo->lerp;
        volume = chaninfo->basevolume;
        timeleft = chaninfo->totalMsec + chaninfo->startTime - g_snd.time;
        ALint state;
        alGetSourcei(alGlob.source[i], AL_SOURCE_STATE, &state);
        SND_TraceT5Advance(i, state);
        bool finishedOrChaining = (!chaninfo->startDelay && state == AL_STOPPED)
            || (!(alias0->flags & SND_ALIAS_T4_BUS) && alias0->chainAliasName && timeleft <= 0);
        if (finishedOrChaining)
        {
            SND_StopChannelAndPlayChainAlias(i);
        }
        else
        {
            SND_GetCurrent3DPosition(g_snd.chaninfo[i].sndEnt, g_snd.chaninfo[i].offset, org);
            SND_Set3DPosition(i, org);
            distMin = (1.0 - lerp) * alias0->distMin + alias1->distMin * lerp;
            distMax = (1.0 - lerp) * alias0->distMax + alias1->distMax * lerp;
            a = &g_snd.listeners[SND_GetListenerIndexNearestToOrigin(org)];
            Vec3Sub(a->orient.origin, org, diff);
            radius = Vec3Length(diff);
            v2 = SND_Attenuate(alias0->volumeFalloffCurve, radius, distMin, distMax);
            volume = v2 * volume;
            if (g_snd.slaveLerp != 0.0 && !g_snd.chaninfo[i].master && (alias0->flags & 4) != 0)
            {
                LerpedSlavePercentage = SND_GetLerpedSlavePercentage(alias0->slavePercentage);
                volume = LerpedSlavePercentage * volume;
            }
            iassert(SNDALIASFLAGS_GET_CHANNEL(alias0->flags) < 64);
            volume = volume * SND_GetAliasChannelVolume(alias0);
            v4 = volume * g_snd.volume;
            SND_Set3DChannelVolume(i, v4);
            MSS_ResumeSample(i, frametime);
        }
    }
}

void __cdecl SND_UpdateStreamChannel(int i, int frametime)
{
    int v2; // [esp+4h] [ebp-1Ch]
    float volume; // [esp+Ch] [ebp-14h]
    float volumea; // [esp+Ch] [ebp-14h]
    float volumeb; // [esp+Ch] [ebp-14h]
    int listenerIndex; // [esp+10h] [ebp-10h]
    const snd_alias_t *alias1; // [esp+14h] [ebp-Ch]
    const snd_alias_t *alias0; // [esp+18h] [ebp-8h]
    snd_channel_info_t *chaninfo; // [esp+1Ch] [ebp-4h]

    iassert(i >= g_snd.first_stream_channel && i < g_snd.first_stream_channel + g_snd.max_stream_channels);

    chaninfo = &g_snd.chaninfo[i];
    if (!chaninfo->paused && (i >= g_snd.first_stream_channel + 5 || SND_UpdateBackgroundVolume(i - g_snd.first_stream_channel, frametime)))
    {
        alias0 = chaninfo->alias0;
        alias1 = chaninfo->alias1;
        iassert(alias0);
        iassert(alias1);
        volume = chaninfo->basevolume;
        bool hasMoreToPlay = SND_FillStreamBuffers(i);
        ALint state;
        alGetSourcei(alGlob.source[i], AL_SOURCE_STATE, &state);
        bool stillPlaying = g_snd.chaninfo[i].startDelay || hasMoreToPlay || state != AL_STOPPED;
        if (stillPlaying)
        {
            if (SND_IsSpatialAlias(alias0))
            {
                SND_GetCurrent3DPosition(g_snd.chaninfo[i].sndEnt, g_snd.chaninfo[i].offset, g_snd.chaninfo[i].org);
                listenerIndex = SND_GetListenerIndexNearestToOrigin(g_snd.chaninfo[i].org);
                SND_Set3DStreamPosition(i, listenerIndex, g_snd.chaninfo[i].org);
                volume = SND_GetStream3DVolumeFallOff(i, listenerIndex) * volume;
            }
            if (g_snd.slaveLerp != 0.0 && !g_snd.chaninfo[i].master && (alias0->flags & 4) != 0)
                volume = SND_GetLerpedSlavePercentage(alias0->slavePercentage) * volume;

            iassert(SNDALIASFLAGS_GET_CHANNEL(alias0->flags) < 64);

            volumea = volume * SND_GetAliasChannelVolume(alias0);
            volumeb = volumea * g_snd.volume;
            SND_SetStreamChannelVolume(i, volumeb);
            if (g_snd.chaninfo[i].startDelay)
            {
                if (g_snd.chaninfo[i].startDelay - frametime > 0)
                    v2 = g_snd.chaninfo[i].startDelay - frametime;
                else
                    v2 = 0;
                g_snd.chaninfo[i].startDelay = v2;
                if (!g_snd.chaninfo[i].startDelay)
                {
                    alSourcePlay(alGlob.source[i]);
                }
            }
        }
        else
        {
            SND_StopChannelAndPlayChainAlias(i);
        }
    }
}

void __cdecl SND_SetHWND(HWND hwnd)
{
    // OpenAL has no window-handle dependency (no DirectSound backend to bind).
}

// IW3 fastfiles store IMA ADPCM blocks without the RIFF wrapper that the
// loose-file loader receives. Supply the format metadata already in the asset.
static bool SND_DecodeImaBlocks(const _AILSOUNDINFO_COD4 &info, const void *data, std::vector<int16_t> &pcm)
{
    constexpr size_t headerBytes = 48;
    const uint32_t channels = static_cast<uint32_t>(info.channels);
    const uint32_t blockBytes = info.block_size;
    if (info.bits != 4 || blockBytes < 4 * channels || blockBytes > UINT16_MAX ||
        info.data_len < blockBytes || info.data_len > INT_MAX - headerBytes)
        return false;
    const uint32_t blockFrames = (blockBytes - 4 * channels) * 2 / channels + 1;
    if (blockFrames > UINT16_MAX)
        return false;

    std::vector<uint8_t> wave(headerBytes + info.data_len + (info.data_len & 1));
    const auto put = [&](size_t offset, auto value)
    {
        std::memcpy(wave.data() + offset, &value, sizeof(value));
    };
    std::memcpy(wave.data(), "RIFF", 4);
    put(4, static_cast<uint32_t>(wave.size() - 8));
    std::memcpy(wave.data() + 8, "WAVEfmt ", 8);
    put(16, uint32_t{20});
    put(20, uint16_t{DR_WAVE_FORMAT_DVI_ADPCM});
    put(22, static_cast<uint16_t>(channels));
    put(24, info.rate);
    put(28, static_cast<uint32_t>(static_cast<uint64_t>(info.rate) * blockBytes / blockFrames));
    put(32, static_cast<uint16_t>(blockBytes));
    put(34, uint16_t{4});
    put(36, uint16_t{2});
    put(38, static_cast<uint16_t>(blockFrames));
    std::memcpy(wave.data() + 40, "data", 4);
    put(44, info.data_len);
    std::memcpy(wave.data() + headerBytes, data, info.data_len);

    drwav wav{};
    if (!drwav_init_memory(&wav, wave.data(), wave.size(), nullptr))
        return false;
    const uint64_t frames = info.samples ? info.samples : wav.totalPCMFrameCount;
    const bool valid = frames != 0 && frames <= wav.totalPCMFrameCount &&
        frames <= INT_MAX / (channels * sizeof(int16_t));
    if (valid)
        pcm.resize(static_cast<size_t>(frames) * channels);
    const bool decoded = valid && drwav_read_pcm_frames_s16(&wav, frames, pcm.data()) == frames;
    drwav_uninit(&wav);
    return decoded;
}

void __cdecl SND_SetData(MssSoundCOD4 *sound, void *source)
{
    auto &info = sound->info;
    if (!source || !info.rate || !info.data_len || info.channels < 1 || info.channels > 2)
    {
        Com_Error(ERR_DROP, "Invalid loaded sound format or length");
        return;
    }

    std::vector<int16_t> decoded;
    const auto *pcm = static_cast<const uint8_t *>(source);
    const uint32_t channels = static_cast<uint32_t>(info.channels);
    const uint32_t frameBytes = channels * sizeof(int16_t);
    uint32_t sourceFrames = 0;
    if (info.format == DR_WAVE_FORMAT_PCM && info.bits == 16 && info.data_len % frameBytes == 0)
    {
        sourceFrames = info.data_len / frameBytes;
    }
    else if (info.format == DR_WAVE_FORMAT_PCM && info.bits == 8 && info.data_len % channels == 0 &&
             info.data_len <= INT_MAX / sizeof(int16_t))
    {
        decoded.resize(info.data_len);
        for (size_t index = 0; index < decoded.size(); ++index)
            decoded[index] = static_cast<int16_t>((static_cast<int>(pcm[index]) - 128) * 256);
    }
    else if (info.format == DR_WAVE_FORMAT_DVI_ADPCM)
    {
        if (!SND_DecodeImaBlocks(info, source, decoded))
        {
            std::vector<int16_t>().swap(decoded);
            Com_Error(ERR_DROP, "Invalid IW3 IMA ADPCM loaded sound (block %u, frames %u)", info.block_size, info.samples);
            return;
        }
    }
    if (!decoded.empty())
    {
        pcm = reinterpret_cast<const uint8_t *>(decoded.data());
        sourceFrames = static_cast<uint32_t>(decoded.size() / channels);
    }
    if (!sourceFrames || sourceFrames > INT_MAX / frameBytes)
    {
        Com_Error(ERR_DROP, "Unsupported loaded sound format %d, %d-bit, %u bytes", info.format, info.bits, info.data_len);
        return;
    }

    uint32_t rate = info.rate;
    uint32_t frames = sourceFrames;
    // Keep the player's existing playback-rate policy. The mixer may not yet
    // have chosen a rate if a zone loads before sound startup.
    while (g_snd.playback_rate > 0 && rate > g_snd.playback_rate && frames > 1)
    {
        rate /= 2;
        frames /= 2;
    }
    const uint32_t dataBytes = frames * frameBytes;
    sound->data = MSS_Alloc(dataBytes, rate);
    if (frames == sourceFrames)
    {
        std::memcpy(sound->data, pcm, dataBytes);
    }
    else
    {
        for (uint32_t frame = 0; frame < frames; ++frame)
        {
            const size_t sourceOffset = static_cast<uint64_t>(frame) * sourceFrames / frames * frameBytes;
            std::memcpy(sound->data + frame * frameBytes, pcm + sourceOffset, frameBytes);
        }
    }
    info.format = DR_WAVE_FORMAT_PCM;
    info.bits = 16;
    info.rate = rate;
    info.samples = frames;
    info.block_size = frameBytes;
    info.data_len = dataBytes;
    info.data_ptr = sound->data;
    info.initial_ptr = sound->data;
}

#if defined(KISAK_SP) || defined(KISAK_UNIFIED_RUNTIME)
void SND_SetEqLerp(float lerp)
{
    if (lerp < 0.0 || lerp > 1.0)
        MyAssertHandler(
            "c:\\trees\\cod3\\cod3src\\src\\xenon\\snd_driver.cpp",
            1740,
            0,
            "%s\n\t(lerp) = %g",
            HIDWORD(lerp),
            LODWORD(lerp));
#if KISAK_XBOX
    xaGlob.eqLerp = lerp;
#else
    alGlob.eqLerp = (float)lerp;
    SND_UpdateEqs();
#endif
}
#endif











#endif
