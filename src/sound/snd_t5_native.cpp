#define NOMINMAX
#include <universal/q_shared.h>
#include <sound/snd_local.h>
#include <universal/com_sndalias.h>
#include <xanim/xanim.h>
#include <sound/snd_t5_native.h>
#include <sound/snd_t4_xwma.h>
#include <gfx_d3d/t5_gameplay_session.h>
#include <gfx_d3d/t5_gameplay_world.h>
#undef CUSTOM_SAMPLER_COUNT
#define XBlock T5OatZoneBlock
#include <Game/T5/T5.h>
#undef XBlock
#include <bgame/t5_weapon_anim_slots.h>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#if defined(_WIN64)
extern "C" {
#include <libavcodec/avcodec.h>
#include <libavutil/channel_layout.h>
#include <libavutil/mem.h>
#include <libswresample/swresample.h>
}
#endif

namespace
{
    struct Sample
    {
        std::string name, secondary;
        std::vector<unsigned char> pcm;
        LoadedSound loaded{};
        SoundFile file{};
    };
    struct AliasList
    {
        std::string name;
        std::vector<Sample> samples;
        std::vector<snd_alias_t> aliases;
        snd_alias_list_t list{};
    };
    struct BankEntry
    {
        std::string bank;
        unsigned index;
        uint64_t zone;
    };
    // Converted data is independent of the zone and remains alive while
    // mixer voices or weapon definitions can retain pointers to it.
    std::vector<std::unique_ptr<AliasList>> retained;
    std::unordered_map<std::string, AliasList *> current;
    std::unordered_map<std::string, BankEntry> banks;
    std::unordered_set<std::string> missing;
    std::unordered_set<std::string> reportedMissing;
    std::weak_ptr<const T5GameplayWorld> indexedWorld;
    std::unordered_set<const WeaponDef *> boundWeapons;
    struct WeaponNotifyState
    {
        const WeaponDef *weapon = nullptr;
        int anim = -1, start = 0, lastTime = 0;
        float frequency = 0, lastPhase = 0;
        bool loop = false;
        std::vector<std::pair<float, std::string>> sounds;
    };
    std::unordered_map<int, WeaponNotifyState> weaponNotifies;
    std::recursive_mutex mutex;

    std::string Key(std::string name)
    {
        std::transform(name.begin(), name.end(), name.begin(),
            [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return name;
    }

    void IndexBanks(const std::shared_ptr<const T5GameplayWorld> &world)
    {
        if (indexedWorld.lock() == world) return;
        indexedWorld = world;
        current.clear(); banks.clear(); missing.clear(); reportedMissing.clear(); boundWeapons.clear(); weaponNotifies.clear();
        auto &provider = world->RenderProvider();
        const auto &nameSpace = world->Config().nameSpace;
        auto zones = provider.ListZones(nameSpace);
        std::sort(zones.begin(), zones.end(), [](const auto &a, const auto &b) {
            if (a.providerPriority != b.providerPriority) return a.providerPriority > b.providerPriority;
            return a.loadSequence > b.loadSequence;
        });
        for (const auto &zone : zones)
        {
            for (const auto &record : provider.EnumerateAssets(zone.zoneId))
            {
                if (record.identity.generationAssetType != T5::ASSET_TYPE_SOUND ||
                    record.referenceOnly || !record.rootReadable) continue;
                DBT5ResolutionContext context;
                context.nameSpace = nameSpace;
                context.overridePolicy = DBT5OverridePolicy::ExactZone;
                context.exactZoneId = zone.zoneId;
                DBT5AssetView view;
                std::string error;
                if (!provider.Resolve(context, T5::ASSET_TYPE_SOUND, record.rawName, view, error)) continue;
                const auto *bank = view.As<T5::SndBank>();
                if (!bank || !bank->alias || bank->aliasCount > 65535) continue;
                for (unsigned i = 0; i < bank->aliasCount; ++i)
                    if (bank->alias[i].name && *bank->alias[i].name)
                        banks.try_emplace(Key(bank->alias[i].name), BankEntry{record.rawName, i, zone.zoneId});
            }
        }
        Com_Printf(CON_CHANNEL_SOUND, "T5 sound index: %u aliases in %s.\n",
            static_cast<unsigned>(banks.size()), nameSpace.c_str());
    }

    int ChannelFor(bool spatial)
    {
        for (int i = 0; i < g_snd.entchannel_count && i < 64; ++i)
            if (SND_IsAliasChannel3D(i) == spatial) return i;
        return -1;
    }

    // T5 stores WMAv2 packets and a cumulative decoded-byte table separately.
    bool DecodeNativeWma(const T5::snd_asset &source, std::vector<uint8_t> &pcm,
        uint32_t &rate, uint32_t &channels, std::string &error)
    {
        if (!source.data || !source.seek_table || !source.seek_table_count ||
            source.seek_table_count > 65536 || !source.frame_count || !source.frame_rate ||
            source.channel_count < 1 || source.channel_count > 2 ||
            source.data_size % source.seek_table_count != 0)
        { error = "invalid native WMA packet metadata"; return false; }
        const uint32_t packet = source.data_size / source.seek_table_count;
        const uint64_t avg64 = uint64_t(source.data_size) * source.frame_rate / source.frame_count;
        if (packet < 2 || packet > 65535 || !avg64 || avg64 > UINT32_MAX)
        { error = "invalid native WMA packet size or byte rate"; return false; }
        uint32_t previous = 0;
        unsigned invalidSeekEntries = 0;
        for (unsigned i = 0; i < source.seek_table_count; ++i)
        {
            const uint32_t value = source.seek_table[i];
            if (value < previous || value % (source.channel_count * 2))
                ++invalidSeekEntries;
            previous = value;
        }
        if (invalidSeekEntries && std::getenv("JSG_T5_AUDIO_TRACE"))
            Com_Printf(CON_CHANNEL_SOUND, "T5 WMA: %u invalid seek entries; decoding sequentially.\n", invalidSeekEntries);
#if defined(_WIN64)
        const AVCodec *decoder = avcodec_find_decoder(AV_CODEC_ID_WMAV2);
        AVCodecContext *codec = decoder ? avcodec_alloc_context3(decoder) : nullptr;
        AVPacket *input = av_packet_alloc();
        AVFrame *frame = av_frame_alloc();
        SwrContext *resampler = nullptr;
        auto cleanup = [&]() {
            swr_free(&resampler); av_frame_free(&frame);
            av_packet_free(&input); avcodec_free_context(&codec);
        };
        if (!codec || !input || !frame) { cleanup(); error = "WMAv2 decoder allocation failed"; return false; }
        codec->sample_rate = source.frame_rate;
        av_channel_layout_default(&codec->ch_layout, source.channel_count);
        codec->block_align = packet;
        codec->bits_per_coded_sample = 16;
        // xWMA headers sometimes declare a nominal bitrate different from the
        // encoder's. Apply the WMAv2 xWMA rate corrections used by FFmpeg.
        uint32_t byteRate = (static_cast<uint32_t>(avg64) + 500) / 1000 * 1000;
        // The native bank stores padded frame counts, so the byte rate inferred
        // from total duration can land on the next WMAv2 bit-offset boundary.
        // This packet layout decodes with the 160 kb/s WMAv2 configuration.
        if (packet == 4096 && source.frame_rate == 48000 && source.channel_count == 2)
            byteRate = 20000;
        if (packet == 2230 && source.frame_rate == 44100 && source.channel_count == 1)
            byteRate = 6000;
        if (source.channel_count == 1 && source.frame_rate == 44100 &&
            (byteRate == 12000 || byteRate == 24000)) byteRate = 6000;
        else if (source.channel_count == 1 && (source.frame_rate == 22050 || source.frame_rate == 32000) &&
            (byteRate == 6000 || byteRate == 24000)) byteRate = 2500;
        else if (source.channel_count == 2 && source.frame_rate == 22050 &&
            (byteRate == 6000 || byteRate == 24000)) byteRate = 4000;
        else if (source.channel_count == 2 && source.frame_rate == 32000 && byteRate == 24000) byteRate = 6000;
        codec->bit_rate = int64_t(byteRate) * 8;
        codec->extradata_size = 6;
        codec->extradata = static_cast<uint8_t *>(av_mallocz(6 + AV_INPUT_BUFFER_PADDING_SIZE));
        if (!codec->extradata) { cleanup(); error = "WMAv2 extradata allocation failed"; return false; }
        codec->extradata[4] = 31;
        int result = avcodec_open2(codec, decoder, nullptr);
        const char *stage = "open WMAv2";
        auto drain = [&]() -> int {
            for (;;)
            {
                int r = avcodec_receive_frame(codec, frame);
                if (r == AVERROR(EAGAIN) || r == AVERROR_EOF) return 0;
                if (r < 0) return r;
                if (!resampler)
                {
                    AVChannelLayout layout{};
                    av_channel_layout_default(&layout, source.channel_count);
                    r = swr_alloc_set_opts2(&resampler, &layout, AV_SAMPLE_FMT_S16, source.frame_rate,
                        &frame->ch_layout, static_cast<AVSampleFormat>(frame->format), frame->sample_rate, 0, nullptr);
                    av_channel_layout_uninit(&layout);
                    if (r < 0 || !resampler || (r = swr_init(resampler)) < 0) return r < 0 ? r : AVERROR(EINVAL);
                }
                const int capacity = swr_get_out_samples(resampler, frame->nb_samples);
                if (capacity <= 0 || capacity > 65536 || pcm.size() > 128u * 1024u * 1024u)
                    return AVERROR(EINVAL);
                std::vector<uint8_t> block(size_t(capacity) * source.channel_count * 2);
                uint8_t *out[] = {block.data()};
                r = swr_convert(resampler, out, capacity, const_cast<const uint8_t **>(frame->extended_data), frame->nb_samples);
                if (r < 0) return r;
                pcm.insert(pcm.end(), block.begin(), block.begin() + size_t(r) * source.channel_count * 2);
                av_frame_unref(frame);
            }
        };
        for (uint32_t offset = 0; result >= 0 && offset < source.data_size; offset += packet)
        {
            stage = "submit WMAv2 packet";
            result = av_new_packet(input, packet);
            if (result < 0) break;
            memcpy(input->data, source.data + offset, packet);
            result = avcodec_send_packet(codec, input);
            av_packet_unref(input);
            if (result >= 0) { stage = "decode WMAv2 packet"; result = drain(); }
        }
        if (result >= 0) { stage = "drain WMAv2"; result = avcodec_send_packet(codec, nullptr); }
        if (result >= 0) result = drain();
        cleanup();
        if (result < 0 || pcm.empty())
        {
            error = std::string(stage) + " failed (" + std::to_string(result) + ", " + std::to_string(pcm.size()) + " PCM bytes)";
            pcm.clear(); return false;
        }
        rate = source.frame_rate; channels = source.channel_count;
        // WMAv2 may omit its initial overlap samples on sequential decoding.
        // Report larger discrepancies without flooding the player's HUD for
        // the common one-block difference in the native seek table.
        if (pcm.size() > previous || previous - pcm.size() > 8192)
            Com_PrintWarning(CON_CHANNEL_SOUND, "T5 WMAv2 decoded %zu bytes; native seek table ends at %u bytes.\n", pcm.size(), previous);
        return true;
#else
        std::vector<uint8_t> wave;
        auto tag = [&](const char *s) { wave.insert(wave.end(), s, s + 4); };
        auto u16 = [&](uint16_t n) { wave.push_back(n & 255); wave.push_back(n >> 8); };
        auto u32 = [&](uint32_t n) { for (int i = 0; i < 4; ++i) wave.push_back((n >> (8 * i)) & 255); };
        tag("RIFF"); u32(0); tag("XWMA");
        tag("fmt "); u32(18); u16(0x161); u16(static_cast<uint16_t>(source.channel_count));
        u32(source.frame_rate); u32(static_cast<uint32_t>(avg64)); u16(static_cast<uint16_t>(packet)); u16(16); u16(0);
        tag("dpds"); u32(source.seek_table_count * 4);
        for (unsigned i = 0; i < source.seek_table_count; ++i) u32(source.seek_table[i]);
        tag("data"); u32(source.data_size);
        const auto *data = reinterpret_cast<const uint8_t *>(source.data);
        wave.insert(wave.end(), data, data + source.data_size);
        if (source.data_size & 1) wave.push_back(0);
        const uint32_t riffSize = static_cast<uint32_t>(wave.size() - 8);
        for (int i = 0; i < 4; ++i) wave[4 + i] = (riffSize >> (8 * i)) & 255;
        return SND_DecodeT4Xwma(wave.data(), static_cast<uint32_t>(wave.size()), pcm, rate, channels, error);
#endif
    }

    bool ConvertSample(const T5::snd_alias_t &input, Sample &sample, snd_alias_t &output)
    {
        if (!input.soundFile || input.soundFile->type != T5::SAT_LOADED ||
            !input.soundFile->u.loadSnd) return false;
        const auto &source = input.soundFile->u.loadSnd->sound;
        if (!source.data || !source.data_size || source.data_size > 128 * 1024 * 1024) return false;
        uint32_t rate = source.frame_rate, channels = source.channel_count, frames = source.frame_count;
        if (source.format == T5::SND_ASSET_FORMAT_WMA)
        {
            if (source.data_size < 4) return false;
            std::string error;
            if (!DecodeNativeWma(source, sample.pcm, rate, channels, error))
            {
                Com_PrintWarning(CON_CHANNEL_SOUND,
                    "T5 WMA '%s' size=%u header=%u block=%u frames=%u rate=%u channels=%u seek=%u magic=%02x%02x%02x%02x/%02x%02x%02x%02x: %s.\n",
                    input.name ? input.name : "<unnamed>", source.data_size, source.header_size, source.block_size,
                    source.frame_count, source.frame_rate, source.channel_count, source.seek_table_count,
                    static_cast<unsigned char>(source.data[0]), static_cast<unsigned char>(source.data[1]),
                    static_cast<unsigned char>(source.data[2]), static_cast<unsigned char>(source.data[3]),
                    source.data_size > 8 ? static_cast<unsigned char>(source.data[8]) : 0,
                    source.data_size > 9 ? static_cast<unsigned char>(source.data[9]) : 0,
                    source.data_size > 10 ? static_cast<unsigned char>(source.data[10]) : 0,
                    source.data_size > 11 ? static_cast<unsigned char>(source.data[11]) : 0, error.c_str());
                return false;
            }
            if (!channels || sample.pcm.size() % (channels * 2)) return false;
            frames = static_cast<uint32_t>(sample.pcm.size() / (channels * 2));
        }
        else if (source.format == T5::SND_ASSET_FORMAT_PCMS16)
        {
            const uint64_t bytes = uint64_t(frames) * channels * 2;
            if (!bytes || bytes > source.data_size || bytes > 128 * 1024 * 1024) return false;
            const auto *begin = reinterpret_cast<const unsigned char *>(source.data);
            sample.pcm.assign(begin, begin + bytes);
        }
        else return false;
        if (!rate || channels < 1 || channels > 2 || !frames || sample.pcm.empty()) return false;
        const bool spatial = (input.flags & 2) != 0;
        // OpenAL spatializes mono buffers. Preserve the authored timing while
        // folding spatial stereo sources to a single emitter channel.
        if (spatial && channels == 2)
        {
            for (uint32_t i = 0; i < frames; ++i)
            {
                int16_t left, right;
                memcpy(&left, sample.pcm.data() + i * 4, 2);
                memcpy(&right, sample.pcm.data() + i * 4 + 2, 2);
                const int16_t mono = static_cast<int16_t>((int(left) + int(right)) / 2);
                memcpy(sample.pcm.data() + i * 2, &mono, 2);
            }
            sample.pcm.resize(size_t(frames) * 2);
            channels = 1;
        }
        const uint32_t bytes = static_cast<uint32_t>(sample.pcm.size());
        int peak = 0;
        for (size_t i = 0; i + 1 < sample.pcm.size(); i += 2)
        {
            int16_t value;
            memcpy(&value, sample.pcm.data() + i, 2);
            peak = (std::max)(peak, std::abs(int(value)));
        }
        Com_Printf(CON_CHANNEL_SOUND, "T5 decoded '%s': %u frames, %u Hz, %u channels, %.3f seconds, peak=%d, spatial=%d.\n",
            input.name ? input.name : "<unnamed>", frames, rate, channels, double(frames) / rate, peak, spatial ? 1 : 0);
        const int channel = ChannelFor(spatial);
        if (channel < 0) return false;
        sample.name = input.name ? input.name : "";
        sample.secondary = input.secondaryname ? input.secondaryname : "";
        auto &info = sample.loaded.sound.info;
        sample.loaded.name = sample.name.c_str();
        info.format = 1; info.bits = 16; info.rate = rate;
        info.channels = channels; info.samples = frames;
        info.block_size = channels * 2; info.data_len = bytes;
        sample.loaded.sound.data = sample.pcm.data();
        info.data_ptr = info.initial_ptr = sample.pcm.data();
        sample.file.type = SAT_LOADED; sample.file.exists = 1; sample.file.u.loadSnd = &sample.loaded;
        output = {};
        output.aliasName = sample.name.c_str();
        output.secondaryAliasName = sample.secondary.empty() ? nullptr : sample.secondary.c_str();
        output.soundFile = &sample.file;
        output.flags = (SAT_LOADED << 6) | (channel << 8) | (input.flags & 1);
        // The shared mixer requires initialized curve and speaker-map pointers.
        // T5's per-channel attenuation array is not a shared distance curve.
        output.volumeFalloffCurve = &g_sa.volumeFalloffCurves[0];
        output.speakerMap = &g_sa.speakerMaps[0].speakerMap;
        output.volMin = float(input.volMin) / 65535.f; output.volMax = float(input.volMax) / 65535.f;
        output.pitchMin = float(input.pitchMin) / 32767.f; output.pitchMax = float(input.pitchMax) / 32767.f;
        output.distMin = float(input.distMin); output.distMax = float(input.distMax);
        output.probability = float(static_cast<unsigned char>(input.probability)) / 255.f;
        output.startDelay = input.startDelay;
        return true;
    }
}

snd_alias_list_t *SND_T5GetAliasList(const char *name, bool reportMissing)
{
    std::lock_guard<std::recursive_mutex> lock(mutex);
    auto world = T5GameplaySession::Snapshot();
    if (!world || !name || !*name) return nullptr;
    IndexBanks(world);
    const std::string key = Key(name);
    if (auto it = current.find(key); it != current.end()) return &it->second->list;
    auto report = [&]() {
        if (reportMissing && reportedMissing.insert(key).second)
            Com_PrintWarning(CON_CHANNEL_SOUND, "T5 sound alias '%s' missing from %s.\n",
                name, world->Config().nameSpace.c_str());
    };
    if (missing.count(key)) { report(); return nullptr; }
    const auto found = banks.find(key);
    if (found == banks.end())
    {
        missing.insert(key);
        report();
        return nullptr;
    }
    auto &provider = world->RenderProvider();
    DBT5ResolutionContext context;
    context.nameSpace = world->Config().nameSpace;
    context.overridePolicy = DBT5OverridePolicy::ExactZone;
    context.exactZoneId = found->second.zone;
    DBT5AssetView view;
    std::string error;
    if (!provider.Resolve(context, T5::ASSET_TYPE_SOUND, found->second.bank, view, error)) return nullptr;
    const auto *bank = view.As<T5::SndBank>();
    if (!bank || !bank->alias || found->second.index >= bank->aliasCount) return nullptr;
    const auto &source = bank->alias[found->second.index];
    if (!source.head || source.count <= 0 || source.count > 256) return nullptr;
    auto result = std::make_unique<AliasList>();
    result->name = name;
    result->samples.resize(source.count);
    result->aliases.resize(source.count);
    int count = 0;
    for (int i = 0; i < source.count; ++i)
    {
        if (!ConvertSample(source.head[i], result->samples[count], result->aliases[count]))
        {
            const auto *file = source.head[i].soundFile;
            const auto *loaded = file && file->type == T5::SAT_LOADED ? file->u.loadSnd : nullptr;
            const auto *stream = file && file->type == T5::SAT_STREAMED ? file->u.streamSnd : nullptr;
            Com_PrintWarning(CON_CHANNEL_SOUND,
                "T5 sound '%s' bank=%s zone=%llu entry=%d type=%d format=%d file=%s unsupported or missing.\n",
                name, found->second.bank.c_str(), static_cast<unsigned long long>(found->second.zone), i,
                file ? int(file->type) : -1, loaded ? int(loaded->sound.format) : -1,
                loaded && loaded->name ? loaded->name : stream && stream->filename ? stream->filename : "<none>");
            continue;
        }
        ++count;
    }
    if (!count) { missing.insert(key); return nullptr; }
    result->list.aliasName = result->name.c_str();
    result->list.head = result->aliases.data();
    result->list.count = count;
    auto *ptr = result.get();
    retained.emplace_back(std::move(result));
    current.emplace(key, ptr);
    Com_Printf(CON_CHANNEL_SOUND, "T5 sound '%s' bank=%s zone=%llu loaded %d entries.\n",
        name, found->second.bank.c_str(), static_cast<unsigned long long>(found->second.zone), count);
    return &ptr->list;
}

bool SND_T5Active() { return T5GameplaySession::Active(); }

void SND_T5BindWeaponAliases(WeaponDef *weapon)
{
    std::lock_guard<std::recursive_mutex> lock(mutex);
    auto world = T5GameplaySession::Snapshot();
    if (!world || !weapon || !weapon->szInternalName ||
        strncmp(weapon->szInternalName, "t5:", 3)) return;
    IndexBanks(world);
    if (!boundWeapons.insert(weapon).second) return;
    DBT5ResolutionContext context;
    context.nameSpace = world->Config().nameSpace;
    DBT5AssetView view;
    std::string error;
    if (!world->RenderProvider().Resolve(context, T5::ASSET_TYPE_WEAPON, weapon->szInternalName + 3, view, error))
    {
        Com_PrintWarning(CON_CHANNEL_SOUND, "T5 weapon sound source %s: %s\n", weapon->szInternalName, error.c_str());
        return;
    }
    const auto *variant = view.As<T5::WeaponVariantDef>();
    if (!variant || !variant->weapDef) return;
    const auto &source = *variant->weapDef;
    auto bind = [](snd_alias_list_t *&slot, const char *name) { slot = name && *name ? SND_T5GetAliasList(name) : nullptr; };
    bind(weapon->fireSound, source.fireSound); bind(weapon->fireSoundPlayer, source.fireSoundPlayer);
    bind(weapon->fireLastSound, source.fireLastSound); bind(weapon->fireLastSoundPlayer, source.fireLastSoundPlayer);
    bind(weapon->emptyFireSound, source.emptyFireSound); bind(weapon->emptyFireSoundPlayer, source.emptyFireSoundPlayer);
    bind(weapon->reloadSound, source.reloadSound); bind(weapon->reloadSoundPlayer, source.reloadSoundPlayer);
    bind(weapon->reloadEmptySound, source.reloadEmptySound); bind(weapon->reloadEmptySoundPlayer, source.reloadEmptySoundPlayer);
    bind(weapon->reloadStartSound, source.reloadStartSound); bind(weapon->reloadStartSoundPlayer, source.reloadStartSoundPlayer);
    bind(weapon->reloadEndSound, source.reloadEndSound); bind(weapon->reloadEndSoundPlayer, source.reloadEndSoundPlayer);
    bind(weapon->raiseSound, source.raiseSound); bind(weapon->raiseSoundPlayer, source.raiseSoundPlayer);
    bind(weapon->firstRaiseSound, source.firstRaiseSound); bind(weapon->firstRaiseSoundPlayer, source.firstRaiseSoundPlayer);
    bind(weapon->putawaySound, source.putawaySound); bind(weapon->putawaySoundPlayer, source.putawaySoundPlayer);
}

void SND_T5UpdateWeaponNotifies(const WeaponDef *weapon, int weaponAnim, int time, int localClientNum)
{
    std::lock_guard<std::recursive_mutex> lock(mutex);
    auto world = T5GameplaySession::Snapshot();
    if (!world || !weapon || !weapon->szInternalName || strncmp(weapon->szInternalName, "t5:", 3)) return;
    IndexBanks(world);
    auto &state = weaponNotifies[localClientNum];
    if (state.weapon != weapon || state.anim != weaponAnim || time < state.lastTime)
    {
        state = {};
        state.weapon = weapon; state.anim = weaponAnim; state.start = time; state.lastTime = time;
        auto &provider = world->RenderProvider();
        DBT5ResolutionContext context;
        context.nameSpace = world->Config().nameSpace;
        DBT5AssetView weaponView, animView;
        std::string error;
        if (!provider.Resolve(context, T5::ASSET_TYPE_WEAPON, weapon->szInternalName + 3, weaponView, error)) return;
        const auto *variant = weaponView.As<T5::WeaponVariantDef>();
        const auto *def = variant ? variant->weapDef : nullptr;
        const unsigned slot = T5_WeaponAnimSlot(weaponAnim);
        if (!def || !def->notetrackSoundMapKeys || !def->notetrackSoundMapValues ||
            !variant->szXAnims || slot >= T5::NUM_WEAP_ANIMS || !variant->szXAnims[slot]) return;
        if (!provider.Resolve(context, T5::ASSET_TYPE_XANIMPARTS, variant->szXAnims[slot], animView, error)) return;
        const auto *parts = animView.As<T5::XAnimParts>();
        if (!parts || !parts->notify || parts->frequency <= 0) return;
        std::unordered_map<std::string, std::string> names;
        for (unsigned i = 0; i < 20 && def->notetrackSoundMapKeys[i]; ++i)
        {
            std::string key, value;
            if (def->notetrackSoundMapValues[i] &&
                provider.ReadScriptString(weaponView, def->notetrackSoundMapKeys[i], key, error) &&
                provider.ReadScriptString(weaponView, def->notetrackSoundMapValues[i], value, error))
                names.emplace(Key(key), value);
        }
        for (unsigned i = 0; i < parts->notifyCount; ++i)
        {
            const auto &note = parts->notify[i];
            std::string name;
            if (note.time >= 0 && note.time <= 1 &&
                provider.ReadScriptString(animView, note.name, name, error))
            {
                const auto found = names.find(Key(name));
                if (found != names.end()) state.sounds.emplace_back(note.time, found->second);
            }
        }
        state.frequency = parts->frequency;
        state.loop = parts->bLoop;
        state.lastPhase = -0.00001f;
    }
    if (state.frequency > 0)
    {
        const float phase = float(time - state.start) * 0.001f * state.frequency;
        // Bound catch-up after a stalled client frame.
        const int first = state.loop ? (std::max)(0, int(std::floor(phase)) - 1) : 0;
        const int last = state.loop ? int(std::floor(phase)) : 0;
        for (int cycle = first; cycle <= last; ++cycle)
            for (const auto &note : state.sounds)
            {
                const float at = float(cycle) + note.first;
                if (at > state.lastPhase && at <= phase)
                {
                    const int id = SND_PlayLocalSoundAliasByName(localClientNum, note.second.c_str(), SASYS_CGAME);
                    if (std::getenv("JSG_T5_AUDIO_TRACE"))
                        Com_Printf(CON_CHANNEL_SOUND, "T5 weapon notify '%s' slot=%u phase=%.3f playback=%d.\n",
                            note.second.c_str(), T5_WeaponAnimSlot(weaponAnim), at, id);
                }
            }
        state.lastPhase = phase;
    }
    state.lastTime = time;
}

void SND_T5ClearAliases()
{
    std::lock_guard<std::recursive_mutex> lock(mutex);
    current.clear(); banks.clear(); missing.clear(); reportedMissing.clear(); boundWeapons.clear(); weaponNotifies.clear();
    indexedWorld.reset(); retained.clear();
}
