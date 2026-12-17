// IW4MS world provider. All IW4MS structures and asset pointers remain inside
// this provider-owned OAT Zone bundle; consumers receive a typed read-only view.
#define XBlock IW4OatZoneBlock
#include "Game/IW4MS/CommonIW4MS.h"
#include "Game/IW4MS/IW4MS.h"
#include "Pool/AssetPool.h"
#include "Zone/Zone.h"
#include "ZoneLoading.h"
#undef XBlock

#include "db_iw4_render_view.h"
#include "db_t4_oat_adapter.h"
#include <unordered_set>

#include <database/database.h>
#include <gfx_d3d/r_init.h>
#include <gfx_d3d/r_material.h>
#include <gfx_d3d/r_rendercmds.h>
#include <gfx_d3d/r_t4_preview.h>
#include <qcommon/qcommon.h>
#include <script/scr_stringlist.h>
#include <sound/snd_public.h>
#include <universal/com_sndalias.h>
#include <xanim/dobj.h>
#include <xanim/xanim_parts.h>
#include <xanim/xmodel.h>
#include <xanim/xmodel_surface.h>
#include <universal/com_math.h>
#include <zlib/zlib.h>

#include <filesystem>
#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <new>
#include <sstream>
#include <string>
#include <string_view>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <vector>
#include <malloc.h>

// The engine's Windows headers expose min/max macros; this adapter uses the
// standard algorithms directly with initializer lists.
#ifdef min
#undef min
#endif
#ifdef max
#undef max
#endif

namespace
{
    struct IW4Zones
    {
        // Destroy the map first because it may reference common-zone assets.
        std::unique_ptr<Zone> common;
        std::unique_ptr<Zone> localizedCommon;
        std::unique_ptr<Zone> codePost;
        std::unique_ptr<Zone> localizedCodePost;
        std::unique_ptr<Zone> codePre;
        std::unique_ptr<Zone> patchCodePre;
        std::unique_ptr<Zone> patch;
        std::unique_ptr<Zone> map;
    };

    IW4Zones s_zones;
    IW4OatMapView s_mapView{};
    IW4OatRenderEnvironment s_renderEnvironment{};

    struct OwnedIW4Material
    {
        Material material{};
        std::string name;
        std::vector<MaterialTextureDef> textures;
        std::vector<MaterialConstantDef> constants;
        std::vector<GfxStateBits> stateBits;
    };

    std::unordered_map<std::string, std::unique_ptr<OwnedIW4Material>> &IW4RuntimeMaterials()
    {
        // R_AddXModelSurfaces resolves draw-surface material indices through
        // rgp.sortedMaterials. Keep these registered materials alive for the
        // process lifetime so that table never retains pointers to freed zones.
        static auto *materials = new std::unordered_map<std::string, std::unique_ptr<OwnedIW4Material>>;
        return *materials;
    }

    GfxImage *DefaultIW4ModelImage()
    {
        if (!rgp.defaultMaterial || !rgp.defaultMaterial->textureTable)
            return nullptr;
        for (uint32_t i = 0; i < rgp.defaultMaterial->textureCount; ++i)
        {
            const MaterialTextureDef &texture = rgp.defaultMaterial->textureTable[i];
            if (texture.semantic != TS_WATER_MAP && texture.u.image)
                return texture.u.image;
        }
        return nullptr;
    }

    bool HasNativeIW4LitPass(const MaterialTechniqueSet *candidate)
    {
        return candidate && candidate->techniques[TECHNIQUE_LIT]
            && candidate->techniques[TECHNIQUE_LIT]->passCount
            && candidate->techniques[TECHNIQUE_LIT]->passArray[0].vertexDecl
            && candidate->techniques[TECHNIQUE_LIT]->passArray[0].vertexShader
            && candidate->techniques[TECHNIQUE_LIT]->passArray[0].pixelShader;
    }

    bool NativeMaterialStateBitsFitTechniques(const Material *material)
    {
        if (!material || !material->techniqueSet || !material->stateBitsTable || !material->stateBitsCount)
            return false;
        for (unsigned techniqueType = 0; techniqueType < TECHNIQUE_COUNT; ++techniqueType)
        {
            const MaterialTechnique *technique = material->techniqueSet->techniques[techniqueType];
            if (!technique || !technique->passCount)
                continue;
            const unsigned firstState = material->stateBitsEntry[techniqueType];
            if (firstState >= material->stateBitsCount
                || firstState + technique->passCount > material->stateBitsCount)
                return false;
        }
        return true;
    }

    struct NativeIW4MaterialCandidate
    {
        Material *material = nullptr;
        int score = 0;
    };

    void __cdecl CollectNativeIW4MaterialTemplate(XAssetHeader header, void *data)
    {
        auto *request = static_cast<std::pair<MaterialTechniqueSet *, NativeIW4MaterialCandidate *> *>(data);
        Material *candidate = header.material;
        if (!candidate || candidate->techniqueSet != request->first
            || !NativeMaterialStateBitsFitTechniques(candidate))
            return;

        int score = 0;
        const char *name = candidate->info.name ? candidate->info.name : "";
        if (std::string_view(name).starts_with("mc/")) score += 100;
        else if (std::string_view(name).find("mc_") != std::string_view::npos) score += 50;
        if (candidate->textureTable && candidate->textureCount) score += 10;
        if (candidate->constantTable && candidate->constantCount) score += 5;
        if (!request->second->material || score > request->second->score)
            *request->second = { candidate, score };
    }

    Material *FindNativeIW4ModelMaterialTemplate(MaterialTechniqueSet *techniqueSet)
    {
        NativeIW4MaterialCandidate best{};
        std::pair<MaterialTechniqueSet *, NativeIW4MaterialCandidate *> request{ techniqueSet, &best };
        DB_EnumXAssets(ASSET_TYPE_MATERIAL, CollectNativeIW4MaterialTemplate, &request, false);
        return best.material;
    }

    struct NativeIW4LitTechniqueCandidate
    {
        MaterialTechniqueSet *set = nullptr;
        int score = 0;
        std::string name;
    };

    void __cdecl CollectNativeIW4LitTechnique(XAssetHeader header, void *data)
    {
        auto *candidates = static_cast<std::vector<NativeIW4LitTechniqueCandidate> *>(data);
        MaterialTechniqueSet *candidate = header.techniqueSet;
        if (!candidate || !candidate->name || !HasNativeIW4LitPass(candidate))
            return;

        std::string name = candidate->name;
        int score = 0;
        if (name.find("mc_") != std::string::npos) score += 100;
        if (name.find("lit") != std::string::npos) score += 50;
        if (name.find("_sm_") != std::string::npos) score += 15;
        if (name.find("_r0c0") != std::string::npos) score += 5;
        if (name.find("unlit") != std::string::npos) score -= 200;
        candidates->push_back({ candidate, score, std::move(name) });
    }

    MaterialTechniqueSet *FindNativeIW4ModelTechniqueSet()
    {
        static bool searched = false;
        static MaterialTechniqueSet *result = nullptr;
        if (searched)
            return result;
        searched = true;

        std::vector<NativeIW4LitTechniqueCandidate> candidates;
        DB_EnumXAssets(ASSET_TYPE_TECHNIQUE_SET, CollectNativeIW4LitTechnique, &candidates, false);
        std::sort(candidates.begin(), candidates.end(), [](const auto &a, const auto &b)
        {
            if (a.score != b.score) return a.score > b.score;
            return a.name < b.name;
        });
        if (!candidates.empty())
        {
            result = candidates.front().set;
            Com_Printf(CON_CHANNEL_SYSTEM,
                "IW4 XModel adapter found native CoD4 lit technique set '%s' (%zu loaded lit model sets).\n",
                result->name, candidates.size());
        }
        else
        {
            Com_PrintWarning(CON_CHANNEL_GFX,
                "IW4 XModel adapter found no loaded CoD4 technique set with a valid lit model pass.\n");
        }
        return result;
    }

    Material *BuildIW4RuntimeMaterial(const std::string &name, const IW4MS::Material *source,
        std::string &error)
    {
        error.clear();
        if (!rgp.defaultMaterial || !rgp.defaultMaterial->techniqueSet)
        {
            error = "native default material is unavailable";
            return nullptr;
        }
        if (const auto existing = IW4RuntimeMaterials().find(name); existing != IW4RuntimeMaterials().end())
            return &existing->second->material;

        // Material_Add updates the renderer's shared sorted-material table.
        // Fence any queued scene work before publishing a new entry.
        R_SyncRenderThread();

        auto owned = std::make_unique<OwnedIW4Material>();
        owned->name = name;
        Material &material = owned->material;
        material.info.name = owned->name.c_str();
        material.info.gameFlags = source ? source->info.gameFlags : rgp.defaultMaterial->info.gameFlags;
        material.info.sortKey = source && source->info.sortKey < 64
            ? source->info.sortKey : rgp.defaultMaterial->info.sortKey;
        material.info.textureAtlasRowCount = source ? source->info.textureAtlasRowCount : 1;
        material.info.textureAtlasColumnCount = source ? source->info.textureAtlasColumnCount : 1;
        material.info.drawSurf.packed = 0;
        material.info.drawSurf.fields.primarySortKey = material.info.sortKey;
        material.info.surfaceTypeBits = source ? source->info.surfaceTypeBits : rgp.defaultMaterial->info.surfaceTypeBits;
        material.info.hashIndex = 0;

        const char *sourceTechniqueName = source && source->techniqueSet ? source->techniqueSet->name : nullptr;
        MaterialTechniqueSet *techniqueSet = sourceTechniqueName && *sourceTechniqueName
            ? Material_FindTechniqueSet(sourceTechniqueName, MTL_TECHSET_NOT_FOUND_RETURN_NULL) : nullptr;
        if (!HasNativeIW4LitPass(techniqueSet))
            techniqueSet = nullptr;
        std::string strippedTechniqueName = sourceTechniqueName ? sourceTechniqueName : "";
        if (!techniqueSet && !strippedTechniqueName.empty() && strippedTechniqueName.front() == ',')
        {
            strippedTechniqueName.erase(strippedTechniqueName.begin());
            techniqueSet = Material_FindTechniqueSet(strippedTechniqueName.c_str(), MTL_TECHSET_NOT_FOUND_RETURN_NULL);
            if (!HasNativeIW4LitPass(techniqueSet))
                techniqueSet = nullptr;
        }
        bool usedFallbackTechnique = false;
        if (!techniqueSet)
        {
            techniqueSet = FindNativeIW4ModelTechniqueSet();
            usedFallbackTechnique = techniqueSet != nullptr;
        }
        if (!techniqueSet)
        {
            error = "no loaded CoD4 technique set provides a valid lit XModel pass";
            return nullptr;
        }
        Material *nativeTemplate = FindNativeIW4ModelMaterialTemplate(techniqueSet);
        if (!nativeTemplate)
        {
            error = std::string("native CoD4 technique set '")
                + (techniqueSet->name ? techniqueSet->name : "<unnamed>")
                + "' has no loaded material with valid per-pass state bits";
            return nullptr;
        }
        material.techniqueSet = techniqueSet;
        material.stateFlags = nativeTemplate->stateFlags;
        material.cameraRegion = nativeTemplate->cameraRegion;

        const GfxImage *fallbackImage = DefaultIW4ModelImage();
        if (source && source->textureCount && source->textureTable)
        {
            if (source->textureCount > 64)
            {
                error = "IW4 material exceeds the checked model-material texture limit";
                return nullptr;
            }
            owned->textures.resize(source->textureCount);
            for (uint32_t i = 0; i < source->textureCount; ++i)
            {
                const IW4MS::MaterialTextureDef &sourceTexture = source->textureTable[i];
                MaterialTextureDef &texture = owned->textures[i];
                texture.nameHash = sourceTexture.nameHash;
                texture.nameStart = sourceTexture.nameStart;
                texture.nameEnd = sourceTexture.nameEnd;
                uint8_t samplerState = 0;
                std::memcpy(&samplerState, &sourceTexture.samplerState, sizeof(samplerState));
                texture.samplerState = samplerState;
                texture.semantic = sourceTexture.semantic <= TS_WATER_MAP
                    ? sourceTexture.semantic : TS_2D;
                const GfxImage *image = sourceTexture.u.image && sourceTexture.u.image->name
                    ? R_T4Preview_GetIW4ModelImage(sourceTexture.u.image->name) : nullptr;
                texture.u.image = const_cast<GfxImage *>(image ? image : fallbackImage);
            }
            material.textureCount = static_cast<uint8_t>(owned->textures.size());
            material.textureTable = owned->textures.data();
        }
        else
        {
            material.textureCount = rgp.defaultMaterial->textureCount;
            material.textureTable = rgp.defaultMaterial->textureTable;
        }

        if (source && source->constantCount && source->constantTable)
        {
            if (source->constantCount > 64)
            {
                error = "IW4 material exceeds the checked model-material constant limit";
                return nullptr;
            }
            owned->constants.resize(source->constantCount);
            for (uint32_t i = 0; i < source->constantCount; ++i)
            {
                const IW4MS::MaterialConstantDef &sourceConstant = source->constantTable[i];
                MaterialConstantDef &constant = owned->constants[i];
                constant.nameHash = sourceConstant.nameHash;
                std::memcpy(constant.name, sourceConstant.name, sizeof(constant.name));
                std::memcpy(constant.literal, &sourceConstant.literal, sizeof(constant.literal));
            }
            material.constantCount = static_cast<uint8_t>(owned->constants.size());
            material.constantTable = owned->constants.data();
        }
        else
        {
            material.constantCount = rgp.defaultMaterial->constantCount;
            material.constantTable = rgp.defaultMaterial->constantTable;
        }

        owned->stateBits.assign(nativeTemplate->stateBitsTable,
            nativeTemplate->stateBitsTable + nativeTemplate->stateBitsCount);
        material.stateBitsCount = static_cast<uint8_t>(owned->stateBits.size());
        material.stateBitsTable = owned->stateBits.data();
        std::copy_n(nativeTemplate->stateBitsEntry, TECHNIQUE_COUNT, material.stateBitsEntry);

        if (usedFallbackTechnique)
            Com_PrintWarning(CON_CHANNEL_SYSTEM,
                "IW4 model material '%s' uses native technique set '%s' because IW4 technique set '%s' is unavailable.\n",
                name.c_str(), techniqueSet->name ? techniqueSet->name : "<unnamed>",
                sourceTechniqueName ? sourceTechniqueName : "<none>");

        uint16_t hashIndex = 0;
        bool exists = false;
        Material_GetHashIndex(material.info.name, &hashIndex, &exists);
        if (exists)
            return rg.materialHashTable[hashIndex];
        if (rgp.materialCount >= 2047)
        {
            error = "native material sort table has no spare entries for IW4 model materials";
            return nullptr;
        }
        auto [stored, inserted] = IW4RuntimeMaterials().emplace(name, std::move(owned));
        if (!inserted)
            return &stored->second->material;
        Material_Add(&stored->second->material, hashIndex);
        return &stored->second->material;
    }

    struct OwnedIW4XAnim
    {
        XAnimParts parts{};
        std::string name;
        std::vector<uint16_t> boneNames;
        std::vector<XAnimNotifyInfo> notifies;
        std::vector<unsigned char> dataByte, randomDataByte, byteIndices, transByteFrames;
        std::vector<int16_t> dataShort, randomDataShort, quatFrames;
        std::vector<int> dataInt, randomDataInt;
        std::vector<uint16_t> shortIndices, transShortFrames;
        std::unique_ptr<unsigned char[]> transStorage, quatStorage;
        XAnimDeltaPart delta{};

        ~OwnedIW4XAnim()
        {
            for (const uint16_t nameId : boneNames)
                if (nameId) SL_RemoveRefToString(nameId);
            for (const XAnimNotifyInfo &notify : notifies)
                if (notify.name) SL_RemoveRefToString(notify.name);
        }
    };

    using IW4XAnimCache = std::unordered_map<std::string, std::unique_ptr<OwnedIW4XAnim>>;
    IW4XAnimCache &IW4XAnims()
    {
        // Release copied clips only after server/client DObjs and XAnim trees
        // have shut down, while the script string system is still alive.
        static auto *cache = new IW4XAnimCache;
        return *cache;
    }
    uint64_t s_iw4XAnimEpoch = 0;

    struct AlignedIW4ModelFree
    {
        void operator()(void *pointer) const { _aligned_free(pointer); }
    };

    struct IW4CpuCollisionTree
    {
        XSurfaceCollisionTree tree{};
        std::vector<XSurfaceCollisionNode> nodes;
        std::vector<XSurfaceCollisionLeaf> leaves;
    };

    struct IW4CpuSurface
    {
        std::unique_ptr<GfxPackedVertex, AlignedIW4ModelFree> vertices;
        std::unique_ptr<uint16_t, AlignedIW4ModelFree> indices;
        std::vector<uint16_t> blends;
        std::vector<XRigidVertList> rigid;
        std::vector<std::unique_ptr<IW4CpuCollisionTree>> trees;
    };

    struct OwnedIW4XModel
    {
        XModel model{};
        std::string name;
        std::vector<uint16_t> boneNames;
        std::vector<uint8_t> parents, classifications;
        std::vector<int16_t> quats;
        std::vector<float> translations;
        std::vector<DObjAnimMat> basePose;
        std::vector<XBoneInfo> boneInfo;
        std::vector<XSurface> surfaces;
        std::vector<IW4CpuSurface> surfaceData;
        std::vector<XModelCollSurf_s> collisionSurfaces;
        std::vector<std::vector<XModelCollTri_s>> collisionTriangles;
        std::vector<std::string> materialNames;
        std::vector<const IW4MS::Material *> sourceMaterials;
        std::vector<Material *> runtimeMaterials;
        std::vector<uint8_t> materialResolved;
        std::vector<std::unique_ptr<OwnedIW4Material>> ownedRuntimeMaterials;
        std::string runtimeMaterialError;

        ~OwnedIW4XModel()
        {
            for (const uint16_t nameId : boneNames)
                if (nameId)
                    SL_RemoveRefToString(nameId);
        }
    };

    using IW4XModelCache = std::unordered_map<std::string, std::unique_ptr<OwnedIW4XModel>>;
    IW4XModelCache &IW4XModels()
    {
        // Runtime XModels own their remapped script strings and CPU surfaces.
        // Clear them after server/client DObjs are destroyed and before the
        // source zones or script-string table are released.
        static auto *cache = new IW4XModelCache;
        return *cache;
    }

    // IW4 sound aliases have the same meaning as CoD4 aliases, but their
    // 64-bit records contain extra fields and use different loaded-sound and
    // speaker-map layouts. Keep a runtime-owned CoD4 view while borrowing only
    // immutable strings/sample bytes from the retained IW4MS zones.
    struct IW4SndCurveStorage
    {
        const char *filename = nullptr;
        int knotCount = 0;
        float knots[16][2]{};
    };

    struct OwnedIW4SoundAlias
    {
        snd_alias_list_t list{};
        std::string cacheKey;
        std::vector<snd_alias_t> aliases;
        std::vector<std::unique_ptr<SoundFile>> soundFiles;
        std::vector<std::unique_ptr<LoadedSound>> loadedSounds;
        std::vector<std::unique_ptr<IW4SndCurveStorage>> curves;
        std::vector<std::unique_ptr<SpeakerMap>> speakerMaps;
    };

    using IW4SoundAliasCache = std::unordered_map<std::string, std::unique_ptr<OwnedIW4SoundAlias>>;
    IW4SoundAliasCache &IW4SoundAliases()
    {
        static auto *cache = new IW4SoundAliasCache;
        return *cache;
    }

    using IW4SoundFileReferenceCache = std::unordered_map<const IW4MS::SoundFile *, SoundFile *>;
    IW4SoundFileReferenceCache &IW4SoundFileReferences()
    {
        // IW4 alias lists can refer to one shared SoundFile record from
        // separate assets. CoD4 blend validation compares native SoundFile
        // identity, so keep that aliasing when adapting each list.
        static auto *cache = new IW4SoundFileReferenceCache;
        return *cache;
    }

    using IW4SoundCurveReferenceCache = std::unordered_map<const IW4MS::SndCurve *, SndCurve *>;
    IW4SoundCurveReferenceCache &IW4SoundCurveReferences()
    {
        // CoD4 validates blended aliases by native SndCurve pointer identity.
        // Preserve shared curve references across separately converted IW4
        // alias lists just as we preserve shared SoundFile records above.
        static auto *cache = new IW4SoundCurveReferenceCache;
        return *cache;
    }

    const IW4MS::snd_alias_list_t *FindIW4SoundAlias(const char *name)
    {
        if (!name || !*name)
            return nullptr;
        if (*name == ',')
            ++name;
        const Zone *zones[] = {
            s_zones.map.get(), s_zones.patchCodePre.get(), s_zones.codePre.get(),
            s_zones.codePost.get(), s_zones.localizedCodePost.get(), s_zones.localizedCommon.get(),
            s_zones.patch.get(), s_zones.common.get()
        };
        for (const Zone *zone : zones)
        {
            if (!zone)
                continue;
            for (const auto *info : zone->m_pools.PoolAssets<IW4MS::AssetSound>())
            {
                if (!info || info->IsReference() || !info->Asset())
                    continue;
                const IW4MS::snd_alias_list_t *sound = info->Asset();
                if (!sound->aliasName || !sound->head || sound->count <= 0)
                    continue;
                if (I_stricmp(info->m_name.c_str(), name) == 0 || I_stricmp(sound->aliasName, name) == 0)
                    return sound;
            }
        }
        return nullptr;
    }

    std::vector<int> &IW4SoundChannelMap()
    {
        static auto *channelMap = new std::vector<int>;
        return *channelMap;
    }

    bool MapIW4SoundChannel(unsigned int iw4Channel, int &nativeChannel, std::string &error)
    {
        std::vector<int> &channelMap = IW4SoundChannelMap();
        if (channelMap.empty())
        {
            std::string channelDefinitions;
            const char *source = nullptr;
            if (!DB_IW4OatReadRawFile("soundaliases/channels.def", channelDefinitions, source))
            {
                error = "IW4 sound alias channel definitions are unavailable";
                return false;
            }

            std::istringstream lines(channelDefinitions);
            std::string line;
            while (std::getline(lines, line))
            {
                std::string_view row(line);
                const size_t first = row.find_first_not_of(" \t\r\n");
                if (first == std::string_view::npos)
                    continue;
                row.remove_prefix(first);
                if (row.empty() || row.front() == '#')
                    continue;

                const size_t comma = row.find(',');
                if (comma == std::string_view::npos)
                {
                    channelMap.clear();
                    error = std::string("IW4 sound channel definition row has no CSV fields in ") + source;
                    return false;
                }

                std::string_view name = row.substr(0, comma);
                const size_t nameStart = name.find_first_not_of(" \t\r\n");
                if (nameStart == std::string_view::npos)
                    continue;
                name.remove_prefix(nameStart);
                const size_t nameEnd = name.find_last_not_of(" \t\r\n");
                name = name.substr(0, nameEnd + 1);
                const std::string channelName(name);
                channelMap.push_back(SND_GetEntChannelFromName(channelName.c_str()));
            }

            if (channelMap.empty())
            {
                error = std::string("IW4 sound channel definitions contain no channels in ") + source;
                return false;
            }
        }

        if (iw4Channel >= channelMap.size())
        {
            error = "IW4 sound alias references a channel outside soundaliases/channels.def";
            return false;
        }
        nativeChannel = channelMap[iw4Channel];
        if (nativeChannel < 0 || nativeChannel >= SND_GetEntChannelCount())
        {
            error = std::string("IW4 sound channel '")
                + (nativeChannel < 0 ? "<unmapped>" : "<invalid>")
                + " has no CoD4 runtime channel equivalent";
            return false;
        }
        return true;
    }

    bool ConvertIW4SoundAlias(const IW4MS::snd_alias_list_t &source, OwnedIW4SoundAlias &owned,
        std::string &error)
    {
        static_assert(offsetof(IW4SndCurveStorage, knots) == offsetof(SndCurve, knots));
        if (!source.aliasName || !*source.aliasName || !source.head || source.count <= 0 || source.count > 4096)
        {
            error = "IW4 sound alias list has invalid name, entry pointer, or count";
            return false;
        }

        std::unordered_map<const IW4MS::SoundFile *, SoundFile *> soundFileMap;
        std::unordered_map<const IW4MS::SndCurve *, SndCurve *> curveMap;
        std::unordered_map<const IW4MS::SpeakerMap *, SpeakerMap *> speakerMapMap;

        const auto convertSoundFile = [&](const IW4MS::SoundFile *sourceFile) -> SoundFile *
        {
            if (!sourceFile)
                return nullptr;
            if (const auto it = soundFileMap.find(sourceFile); it != soundFileMap.end())
                return it->second;
            if (const auto it = IW4SoundFileReferences().find(sourceFile); it != IW4SoundFileReferences().end())
            {
                soundFileMap.emplace(sourceFile, it->second);
                return it->second;
            }

            auto native = std::make_unique<SoundFile>();
            native->type = static_cast<uint8_t>(sourceFile->type);
            native->exists = sourceFile->exists;
            SoundFile *result = native.get();
            if (sourceFile->type == IW4MS::SAT_LOADED)
            {
                const IW4MS::LoadedSound *sourceLoaded = sourceFile->u.loadSnd;
                if (sourceLoaded && sourceLoaded->sound.data && sourceLoaded->sound.data_len
                    && sourceLoaded->sound.nSamplesPerSec && sourceLoaded->sound.nChannels)
                {
                    auto loaded = std::make_unique<LoadedSound>();
                    loaded->name = sourceLoaded->name;
                    MssSoundCOD4 &sound = loaded->sound;
                    sound.info.format = sourceLoaded->sound.wFormatTag;
                    sound.info.data_ptr = sourceLoaded->sound.data;
                    sound.info.data_len = sourceLoaded->sound.data_len;
                    sound.info.rate = sourceLoaded->sound.nSamplesPerSec;
                    sound.info.bits = sourceLoaded->sound.wBitsPerSample;
                    sound.info.channels = sourceLoaded->sound.nChannels;
                    sound.info.block_size = sourceLoaded->sound.nBlockAlign;
                    sound.info.samples = sourceLoaded->sound.nBlockAlign
                        ? sourceLoaded->sound.data_len / sourceLoaded->sound.nBlockAlign : 0;
                    sound.info.initial_ptr = sourceLoaded->sound.data;
                    sound.data = reinterpret_cast<uint8_t *>(sourceLoaded->sound.data);
                    result->u.loadSnd = loaded.get();
                    owned.loadedSounds.push_back(std::move(loaded));
                }
                else
                {
                    result->exists = 0;
                    result->type = SAT_UNKNOWN;
                    result->u.loadSnd = nullptr;
                }
            }
            else if (sourceFile->type == IW4MS::SAT_STREAMED)
            {
                result->u.streamSnd.filename.info.raw.dir = sourceFile->u.streamSnd.dir;
                result->u.streamSnd.filename.info.raw.name = sourceFile->u.streamSnd.name;
            }
            else if (sourceFile->type == IW4MS::SAT_VOICED)
            {
                // Voiced entries have a separate MW2 voice-container contract;
                // do not reinterpret their union as a CoD4 loaded or streamed file.
                result->exists = 0;
                result->type = SAT_UNKNOWN;
            }
            soundFileMap.emplace(sourceFile, result);
            IW4SoundFileReferences().emplace(sourceFile, result);
            owned.soundFiles.push_back(std::move(native));
            return result;
        };

        const auto convertCurve = [&](const IW4MS::SndCurve *sourceCurve) -> SndCurve *
        {
            if (!sourceCurve)
                return nullptr;
            if (const auto it = curveMap.find(sourceCurve); it != curveMap.end())
                return it->second;
            if (const auto it = IW4SoundCurveReferences().find(sourceCurve); it != IW4SoundCurveReferences().end())
            {
                curveMap.emplace(sourceCurve, it->second);
                return it->second;
            }

            auto native = std::make_unique<IW4SndCurveStorage>();
            native->filename = sourceCurve->filename;
            native->knotCount = sourceCurve->knotCount;
            const size_t knotCount = std::min<size_t>(16, sourceCurve->knotCount);
            for (size_t knot = 0; knot < knotCount; ++knot)
            {
                native->knots[knot][0] = sourceCurve->knots[knot][0];
                native->knots[knot][1] = sourceCurve->knots[knot][1];
            }
            SndCurve *result = reinterpret_cast<SndCurve *>(native.get());
            curveMap.emplace(sourceCurve, result);
            IW4SoundCurveReferences().emplace(sourceCurve, result);
            owned.curves.push_back(std::move(native));
            return result;
        };

        const auto convertSpeakerMap = [&](const IW4MS::SpeakerMap *sourceMap) -> SpeakerMap *
        {
            if (!sourceMap)
                return nullptr;
            if (const auto it = speakerMapMap.find(sourceMap); it != speakerMapMap.end())
                return it->second;

            auto native = std::make_unique<SpeakerMap>();
            native->isDefault = sourceMap->isDefault;
            native->name = sourceMap->name;
            for (size_t inputChannel = 0; inputChannel < 2; ++inputChannel)
            {
                const auto &sourceChannel = sourceMap->channelMaps[inputChannel];
                for (size_t outputConfig = 0; outputConfig < 2; ++outputConfig)
                {
                    MSSChannelMap &nativeChannel = native->channelMaps[inputChannel][outputConfig];
                    const size_t outputCount = outputConfig == 0 ? 2 : 6;
                    nativeChannel.speakerCount = static_cast<int>(outputCount);
                    const auto &sourceLevels = sourceChannel.speakers[outputConfig];
                    for (size_t output = 0; output < outputCount; ++output)
                    {
                        nativeChannel.speakers[output].speaker = static_cast<int>(output);
                        nativeChannel.speakers[output].numLevels = static_cast<int>(inputChannel + 1);
                    }
                    for (size_t level = 0; sourceLevels.levels && level < sourceLevels.levelCount; ++level)
                    {
                        const IW4MS::MSSSpeakerLevel &entry = sourceLevels.levels[level];
                        if (entry.channel < inputChannel + 1 && entry.speaker < outputCount)
                            nativeChannel.speakers[entry.speaker].levels[entry.channel] = entry.gain;
                    }
                }
            }
            SpeakerMap *result = native.get();
            speakerMapMap.emplace(sourceMap, result);
            owned.speakerMaps.push_back(std::move(native));
            return result;
        };

        owned.aliases.resize(static_cast<size_t>(source.count));
        for (int index = 0; index < source.count; ++index)
        {
            const IW4MS::snd_alias_t &in = source.head[index];
            snd_alias_t &out = owned.aliases[static_cast<size_t>(index)];
            out.aliasName = in.aliasName;
            out.subtitle = in.subtitle;
            out.secondaryAliasName = in.secondaryAliasName;
            out.chainAliasName = in.chainAliasName;
            out.soundFile = convertSoundFile(in.soundFile);
            out.sequence = in.sequence;
            out.volMin = in.volMin;
            out.volMax = in.volMax;
            out.pitchMin = in.pitchMin;
            out.pitchMax = in.pitchMax;
            out.distMin = in.distMin;
            out.distMax = in.distMax;
            int nativeChannel = SND_PLAYBACKID_NOTPLAYED;
            constexpr uint32_t sourceChannelShift = 9u;
            constexpr uint32_t sourceChannelBits = 0x3Fu;
            const unsigned int iw4Channel = (static_cast<uint32_t>(in.flags) >> sourceChannelShift) & sourceChannelBits;
            if (!MapIW4SoundChannel(iw4Channel, nativeChannel, error))
                return false;
            constexpr uint32_t sourceChannelMask = sourceChannelBits << sourceChannelShift;
            constexpr uint32_t nativeChannelMask = 0x3Fu << 8u;
            constexpr uint32_t nativeTypeMask = 0x3u << 6u;
            uint32_t nativeFlags = static_cast<uint32_t>(in.flags)
                & ~(sourceChannelMask | nativeChannelMask | nativeTypeMask);
            nativeFlags |= static_cast<uint32_t>(nativeChannel) << 8u;
            const int nativeSoundType = out.soundFile ? out.soundFile->type : SAT_UNKNOWN;
            nativeFlags |= static_cast<uint32_t>(nativeSoundType & 0x3) << 6u;
            out.flags = static_cast<int>(nativeFlags);
            out.slavePercentage = in.slavePercentage;
            out.probability = in.probability;
            out.lfePercentage = in.lfePercentage;
            out.centerPercentage = in.centerPercentage;
            out.startDelay = in.startDelay;
            out.volumeFalloffCurve = convertCurve(in.volumeFalloffCurve);
            out.envelopMin = in.envelopMin;
            out.envelopMax = in.envelopMax;
            out.envelopPercentage = in.envelopPercentage;
            out.speakerMap = convertSpeakerMap(in.speakerMap);
        }
        owned.list.aliasName = source.aliasName;
        owned.list.head = owned.aliases.data();
        owned.list.count = source.count;
        return true;
    }

    bool RemapIW4AnimString(const Zone &zone, uint16_t sourceId, mtType_t stringType,
        uint16_t &result, std::string &error);

    bool RemapIW4ModelString(const Zone &zone, uint16_t sourceId, uint16_t &result,
        std::string &error)
    {
        if (!sourceId)
        {
            result = 0;
            return true;
        }
        if (sourceId >= zone.m_script_strings.Count())
        {
            error = "model references an invalid IW4 bone-name script string";
            return false;
        }
        const char *value = zone.m_script_strings.CValue(sourceId);
        if (!value || !*value)
        {
            result = 0;
            return true;
        }
        return RemapIW4AnimString(zone, sourceId, MT_TYPE_ANIM_PART, result, error);
    }

    bool IW4CopyCollisionTree(const IW4MS::XSurfaceCollisionTree &source,
        IW4CpuCollisionTree &out, std::string &error)
    {
        if (source.nodeCount > 1048576 || source.leafCount > 1048576
            || (source.nodeCount && !source.nodes) || (source.leafCount && !source.leafs))
        {
            error = "surface collision tree has invalid node or leaf data";
            return false;
        }
        std::copy(std::begin(source.trans.v), std::end(source.trans.v), std::begin(out.tree.trans));
        std::copy(std::begin(source.scale.v), std::end(source.scale.v), std::begin(out.tree.scale));
        out.nodes.resize(source.nodeCount);
        out.leaves.resize(source.leafCount);
        for (size_t i = 0; i < out.nodes.size(); ++i)
        {
            std::memcpy(&out.nodes[i].aabb, &source.nodes[i].aabb, sizeof(out.nodes[i].aabb));
            out.nodes[i].childBeginIndex = source.nodes[i].childBeginIndex;
            out.nodes[i].childCount = source.nodes[i].childCount;
        }
        for (size_t i = 0; i < out.leaves.size(); ++i)
            out.leaves[i].triangleBeginIndex = source.leafs[i].triangleBeginIndex;
        out.tree.nodeCount = source.nodeCount;
        out.tree.nodes = out.nodes.empty() ? nullptr : out.nodes.data();
        out.tree.leafCount = source.leafCount;
        out.tree.leafs = out.leaves.empty() ? nullptr : out.leaves.data();
        return true;
    }

    void IW4BoundsToMinMax(const IW4MS::Bounds &source, float mins[3], float maxs[3])
    {
        for (unsigned axis = 0; axis < 3; ++axis)
        {
            mins[axis] = source.midPoint.v[axis] - source.halfSize.v[axis];
            maxs[axis] = source.midPoint.v[axis] + source.halfSize.v[axis];
        }
    }

    bool IW4ConvertSurface(const IW4MS::XSurface &source, uint8_t boneCount,
        XSurface &target, IW4CpuSurface &storage, size_t &vertexCount,
        size_t &triangleCount, size_t &weightedVertexCount, std::string &error)
    {
        if ((source.vertCount && !source.verts0) || (source.triCount && !source.triIndices)
            || (source.vertListCount && !source.vertList) || source.vertListCount > source.vertCount)
        {
            error = "surface has missing or inconsistent vertex, triangle, or rigid-list data";
            return false;
        }

        size_t blendEntries = 0;
        size_t weighted = 0;
        for (unsigned group = 0; group < 4; ++group)
        {
            if (source.vertInfo.vertCount[group] < 0)
            {
                error = "surface has a negative skinning vertex count";
                return false;
            }
            const size_t count = static_cast<size_t>(source.vertInfo.vertCount[group]);
            weighted += count;
            blendEntries += count * (2 * group + 1);
            target.vertInfo.vertCount[group] = source.vertInfo.vertCount[group];
        }
        if (weighted > source.vertCount || (blendEntries && !source.vertInfo.vertsBlend))
        {
            error = "surface has invalid skinning weights";
            return false;
        }
        if (blendEntries)
            storage.blends.assign(source.vertInfo.vertsBlend, source.vertInfo.vertsBlend + blendEntries);
        std::fill(std::begin(target.partBits), std::end(target.partBits), 0);
        const auto markBone = [&target](uint16_t boneOffset)
        {
            const unsigned bone = boneOffset / 64;
            target.partBits[bone >> 5] |= static_cast<int>(0x80000000u >> (bone & 0x1F));
        };
        size_t blendOffset = 0;
        for (unsigned group = 0; group < 4; ++group)
            for (int vertex = 0; vertex < source.vertInfo.vertCount[group]; ++vertex)
            {
                for (unsigned bone = 0; bone <= group; ++bone)
                {
                    const uint16_t boneOffset = storage.blends[blendOffset + (bone ? bone * 2 - 1 : 0)];
                    if ((boneOffset % 64) != 0 || boneOffset / 64 >= boneCount)
                    {
                        error = "surface has a skinning weight that references an invalid bone";
                        return false;
                    }
                    markBone(boneOffset);
                }
                blendOffset += 2 * group + 1;
            }

        if (source.vertCount)
        {
            storage.vertices.reset(static_cast<GfxPackedVertex *>(_aligned_malloc(
                static_cast<size_t>(source.vertCount) * sizeof(GfxPackedVertex), 16)));
            if (!storage.vertices)
                throw std::bad_alloc();
            std::memcpy(storage.vertices.get(), source.verts0,
                static_cast<size_t>(source.vertCount) * sizeof(GfxPackedVertex));
        }
        if (source.triCount)
        {
            storage.indices.reset(static_cast<uint16_t *>(_aligned_malloc(
                static_cast<size_t>(source.triCount) * 3 * sizeof(uint16_t), 16)));
            if (!storage.indices)
                throw std::bad_alloc();
            for (size_t tri = 0; tri < source.triCount; ++tri)
                for (size_t corner = 0; corner < 3; ++corner)
                {
                    const uint16_t index = source.triIndices[tri].i[corner];
                    if (index >= source.vertCount)
                    {
                        error = "surface has an out-of-range triangle index";
                        return false;
                    }
                    storage.indices.get()[tri * 3 + corner] = index;
                }
        }

        storage.rigid.resize(source.vertListCount);
        storage.trees.resize(source.vertListCount);
        for (size_t i = 0; i < source.vertListCount; ++i)
        {
            const auto &in = source.vertList[i];
            auto &out = storage.rigid[i];
            if (in.boneOffset % 64 || in.boneOffset / 64 >= boneCount
                || in.vertCount > source.vertCount || in.triOffset > source.triCount
                || in.triCount > source.triCount - in.triOffset)
            {
                error = "surface has an invalid rigid vertex list";
                return false;
            }
            out.boneOffset = in.boneOffset;
            markBone(in.boneOffset);
            out.vertCount = in.vertCount;
            out.triOffset = in.triOffset;
            out.triCount = in.triCount;
            if (in.collisionTree)
            {
                storage.trees[i] = std::make_unique<IW4CpuCollisionTree>();
                if (!IW4CopyCollisionTree(*in.collisionTree, *storage.trees[i], error))
                    return false;
                out.collisionTree = &storage.trees[i]->tree;
            }
        }

        target.tileMode = static_cast<uint8_t>(source.tileMode);
        target.deformed = source.deformed;
        target.vertCount = source.vertCount;
        target.triCount = source.triCount;
        target.zoneHandle = XSURFACE_RUNTIME_CPU_ZONE_HANDLE;
        target.baseTriIndex = source.baseTriIndex;
        target.baseVertIndex = source.baseVertIndex;
        target.triIndices = storage.indices.get();
        target.vertInfo.vertsBlend = storage.blends.empty() ? nullptr : storage.blends.data();
        target.verts0 = storage.vertices.get();
        target.vertListCount = source.vertListCount;
        target.vertList = storage.rigid.empty() ? nullptr : storage.rigid.data();
        std::copy_n(source.partBits, std::size(target.partBits), target.partBits);
        vertexCount += source.vertCount;
        triangleCount += source.triCount;
        weightedVertexCount += weighted;
        return true;
    }

    bool IW4ConvertModel(const IW4MS::XModel &source, const Zone &zone,
        OwnedIW4XModel &owned, std::string &error)
    {
        static_assert(sizeof(IW4MS::GfxPackedVertex) == sizeof(GfxPackedVertex));
        static_assert(sizeof(IW4MS::DObjAnimMat) == sizeof(DObjAnimMat));
        static_assert(sizeof(IW4MS::XModelCollTri_s) == sizeof(XModelCollTri_s));
        static_assert(sizeof(IW4MS::XModelQuat) == 4 * sizeof(int16_t));
        if (!source.name || !*source.name || source.name[0] == ',' || !source.numBones
            || source.numBones > DOBJ_MAX_MODEL_PARTS || source.numRootBones > source.numBones
            || !source.numLods || source.numLods > MAX_LODS || !source.numsurfs
            || !source.boneNames || !source.partClassification || !source.baseMat
            || !source.boneInfo || !source.materialHandles || !std::isfinite(source.scale)
            || source.scale <= 0.0f)
        {
            error = "model is unresolved or lacks supported skeleton, LOD, surface, or material data";
            return false;
        }
        // CoD4 XModel has no model-level scale field. Baking only the static
        // geometry would desynchronize animated bones and hit bounds, so this
        // adapter accepts the normal unit-scale assets and rejects other cases.
        if (source.scale != 1.0f)
        {
            error = "non-unit IW4 model scale cannot yet be represented by the CoD4 XModel/DObj path";
            return false;
        }
        const size_t children = source.numBones - source.numRootBones;
        if (children && (!source.parentList || !source.quats || !source.trans))
        {
            error = "model is missing its child-bone hierarchy or bind transforms";
            return false;
        }
        if (source.numCollSurfs < 0 || source.numCollSurfs > 65536
            || (source.numCollSurfs && !source.collSurfs))
        {
            error = "model has invalid collision surface data";
            return false;
        }

        std::vector<const IW4MS::XSurface *> sourceLodSurfaces(source.numLods);
        std::vector<uint16_t> convertedLodSurfaceCounts(source.numLods);
        size_t totalSurfaces = 0;
        size_t omittedSurfaceReferences = 0;
        for (size_t lod = 0; lod < source.numLods; ++lod)
        {
            const auto &in = source.lodInfo[lod];
            // Some loaded IW4 zones populate the runtime-facing direct surface
            // pointer while leaving the temporary XModelSurfs wrapper null.
            // Prefer that pointer and retain the wrapper as a data-source
            // fallback for OAT versions which only populate modelSurfs.
            const IW4MS::XSurface *lodSurfaces = in.surfs;
            if (!lodSurfaces && in.modelSurfs)
                lodSurfaces = in.modelSurfs->surfs;
            // Empty IW4 LOD slots may retain a stale surfIndex. Only validate
            // the range when that LOD actually owns surfaces.
            if (in.numsurfs && (static_cast<size_t>(in.surfIndex) + in.numsurfs > source.numsurfs
                || !lodSurfaces))
            {
                if (static_cast<size_t>(in.surfIndex) + in.numsurfs > source.numsurfs)
                {
                    error = "model LOD " + std::to_string(lod) + " references material slots outside the model";
                    return false;
                }
                // Retain the model's authored skeleton, bounds, tags and
                // collision data when a zone contains only its XModel header
                // and no linked XSurface block. There is no vertex/material
                // payload to fabricate or submit for this LOD.
                omittedSurfaceReferences += in.numsurfs;
                continue;
            }
            sourceLodSurfaces[lod] = lodSurfaces;
            convertedLodSurfaceCounts[lod] = in.numsurfs;
            totalSurfaces += convertedLodSurfaceCounts[lod];
        }
        if (totalSurfaces > UINT8_MAX)
        {
            error = "model LOD surfaces cannot fit the CoD4 XModel surface count";
            return false;
        }

        owned.name = source.name;
        XModel &model = owned.model;
        model.name = owned.name.c_str();
        model.numBones = source.numBones;
        model.numRootBones = source.numRootBones;
        model.numsurfs = static_cast<uint8_t>(totalSurfaces);
        model.lodRampType = static_cast<uint8_t>(source.lodRampType);
        if (model.lodRampType >= XMODEL_LOD_RAMP_COUNT)
        {
            error = "model has an unsupported LOD ramp type";
            return false;
        }

        owned.boneNames.resize(source.numBones);
        for (size_t bone = 0; bone < owned.boneNames.size(); ++bone)
            if (!RemapIW4ModelString(zone, source.boneNames[bone], owned.boneNames[bone], error))
            {
                error = "model bone " + std::to_string(bone) + ": " + error;
                return false;
            }
        if (children)
        {
            owned.parents.assign(source.parentList, source.parentList + children);
            for (size_t i = 0; i < children; ++i)
                if (!owned.parents[i] || owned.parents[i] > i + source.numRootBones)
                {
                    error = "model has an invalid parent-bone offset";
                    return false;
                }
            owned.quats.resize(children * 4);
            std::memcpy(owned.quats.data(), source.quats, owned.quats.size() * sizeof(int16_t));
            owned.translations.resize(children * 3);
            std::memcpy(owned.translations.data(), source.trans, owned.translations.size() * sizeof(float));
        }
        owned.classifications.assign(source.partClassification, source.partClassification + source.numBones);
        owned.basePose.resize(source.numBones);
        std::memcpy(owned.basePose.data(), source.baseMat, owned.basePose.size() * sizeof(DObjAnimMat));
        owned.boneInfo.resize(source.numBones);
        for (size_t bone = 0; bone < source.numBones; ++bone)
        {
            const auto &in = source.boneInfo[bone];
            auto &out = owned.boneInfo[bone];
            for (unsigned axis = 0; axis < 3; ++axis)
            {
                out.bounds[0][axis] = in.bounds.midPoint.v[axis] - in.bounds.halfSize.v[axis];
                out.bounds[1][axis] = in.bounds.midPoint.v[axis] + in.bounds.halfSize.v[axis];
                out.offset[axis] = in.bounds.midPoint.v[axis];
            }
            out.radiusSquared = in.radiusSquared;
        }
        if (!I_stricmp(owned.name.c_str(), "viewhands_player_us_army"))
        {
            for (size_t bone = 0; bone < owned.boneNames.size(); ++bone)
            {
                if (I_stricmp(SL_ConvertToString(owned.boneNames[bone]), "tag_player"))
                    continue;
                for (size_t current = bone;;)
                {
                    if (current < source.numRootBones)
                    {
                        Com_Printf(CON_CHANNEL_SERVER, "Roadkill rig hierarchy bone=%zu name='%s' root.\n",
                            current, SL_ConvertToString(owned.boneNames[current]));
                        break;
                    }
                    const size_t child = current - source.numRootBones;
                    const size_t parent = current - owned.parents[child];
                    const float *translation = &owned.translations[child * 3];
                    Com_Printf(CON_CHANNEL_SERVER, "Roadkill rig hierarchy bone=%zu name='%s' parent=%zu bind=[%.3f %.3f %.3f].\n",
                        current, SL_ConvertToString(owned.boneNames[current]), parent,
                        translation[0], translation[1], translation[2]);
                    current = parent;
                }
            }
        }
        model.boneNames = owned.boneNames.data();
        model.parentList = owned.parents.empty() ? nullptr : owned.parents.data();
        model.quats = owned.quats.empty() ? nullptr : owned.quats.data();
        model.trans = owned.translations.empty() ? nullptr : owned.translations.data();
        model.partClassification = owned.classifications.data();
        model.baseMat = owned.basePose.data();
        model.boneInfo = owned.boneInfo.data();

        owned.surfaces.resize(totalSurfaces);
        owned.surfaceData.resize(totalSurfaces);
        owned.materialNames.resize(totalSurfaces);
        owned.sourceMaterials.resize(totalSurfaces);
        owned.runtimeMaterials.resize(totalSurfaces);
        owned.materialResolved.resize(totalSurfaces);
        size_t targetSurface = 0;
        size_t vertices = 0, triangles = 0, weightedVertices = 0;
        for (size_t lod = 0; lod < source.numLods; ++lod)
        {
            const auto &in = source.lodInfo[lod];
            auto &out = model.lodInfo[lod];
            out.dist = in.dist;
            out.numsurfs = convertedLodSurfaceCounts[lod];
            out.surfIndex = static_cast<uint16_t>(targetSurface);
            std::fill(std::begin(out.partBits), std::end(out.partBits), 0);
            out.lod = static_cast<uint8_t>(in.lod);
            // IW4's SMC base/sub-index fields are not the CoD4 rigid-cache
            // allocation fields. Scripted DObjs use their ordinary LOD path.
            out.smcIndexPlusOne = 0;
            out.smcAllocBits = 0;
            out.unused = 0;
            const IW4MS::XSurface *lodSurfaces = sourceLodSurfaces[lod];
            for (size_t surface = 0; surface < out.numsurfs; ++surface, ++targetSurface)
            {
                if (!IW4ConvertSurface(lodSurfaces[surface], source.numBones,
                        owned.surfaces[targetSurface], owned.surfaceData[targetSurface],
                        vertices, triangles, weightedVertices, error))
                {
                    error = "model LOD " + std::to_string(lod) + " surface "
                        + std::to_string(surface) + ": " + error;
                    return false;
                }
                for (size_t word = 0; word < std::size(out.partBits); ++word)
                    out.partBits[word] |= owned.surfaces[targetSurface].partBits[word];
                const auto *sourceMaterial = source.materialHandles[in.surfIndex + surface];
                if (!sourceMaterial || !sourceMaterial->info.name || !*sourceMaterial->info.name)
                {
                    error = "model surface references a missing IW4 material";
                    return false;
                }
                owned.materialNames[targetSurface] = sourceMaterial->info.name;
                owned.sourceMaterials[targetSurface] = sourceMaterial;
            }
        }
        if (omittedSurfaceReferences)
            Com_PrintWarning(CON_CHANNEL_SYSTEM,
                "IW4 XModel '%s' has %zu declared LOD surface references but no linked XSurface blocks; retaining its authored skeleton, bounds, tags, and collision data without fabricated render geometry.\n",
                owned.name.c_str(), omittedSurfaceReferences);
        model.surfs = owned.surfaces.data();
        model.materialHandles = owned.runtimeMaterials.data();

        owned.collisionSurfaces.resize(source.numCollSurfs);
        owned.collisionTriangles.resize(source.numCollSurfs);
        for (int i = 0; i < source.numCollSurfs; ++i)
        {
            const auto &in = source.collSurfs[i];
            auto &out = owned.collisionSurfaces[i];
            if (in.numCollTris < 0 || in.numCollTris > 1048576
                || (in.numCollTris && !in.collTris) || in.boneIdx < 0 || in.boneIdx >= source.numBones)
            {
                error = "model has invalid collision triangles or a collision bone index";
                return false;
            }
            auto &trianglesForSurface = owned.collisionTriangles[i];
            trianglesForSurface.resize(static_cast<size_t>(in.numCollTris));
            if (!trianglesForSurface.empty())
                std::memcpy(trianglesForSurface.data(), in.collTris,
                    trianglesForSurface.size() * sizeof(XModelCollTri_s));
            out.collTris = trianglesForSurface.empty() ? nullptr : trianglesForSurface.data();
            out.numCollTris = in.numCollTris;
            IW4BoundsToMinMax(in.bounds, out.mins, out.maxs);
            out.boneIdx = in.boneIdx;
            out.contents = in.contents;
            out.surfFlags = in.surfFlags;
        }
        model.collSurfs = owned.collisionSurfaces.empty() ? nullptr : owned.collisionSurfaces.data();
        model.numCollSurfs = source.numCollSurfs;
        model.numLods = source.numLods;
        model.collLod = source.collLod;
        model.radius = source.radius;
        IW4BoundsToMinMax(source.bounds, model.mins, model.maxs);
        model.contents = source.contents;
        model.memUsage = source.memUsage;
        model.flags = source.flags;
        model.bad = source.bad;
        // PhysPreset and PhysCollmap have IW4-owned layouts and are handled
        // separately by the shared vehicle/physics compatibility layer.
        model.physPreset = nullptr;
        model.physGeoms = nullptr;
        Com_Printf(CON_CHANNEL_SYSTEM,
            "IW4 XModel '%s' converted to the native DObj layout: %u bones, %zu LOD surfaces, %zu collision surfaces, %zu vertices, %zu triangles.\n",
            model.name, model.numBones, owned.surfaces.size(), owned.collisionSurfaces.size(), vertices, triangles);
        return true;
    }

    const IW4MS::XModel *FindIW4XModel(const char *name, const Zone **sourceZone)
    {
        if (sourceZone)
            *sourceZone = nullptr;
        if (!name || !*name)
            return nullptr;
        if (*name == ',')
            ++name;
        const Zone *zones[] = {
            s_zones.map.get(), s_zones.patchCodePre.get(), s_zones.codePre.get(),
            s_zones.codePost.get(), s_zones.localizedCodePost.get(), s_zones.localizedCommon.get(),
            s_zones.patch.get(), s_zones.common.get()
        };
        for (const Zone *zone : zones)
        {
            if (!zone)
                continue;
            for (const auto *info : zone->m_pools.PoolAssets<IW4MS::AssetXModel>())
            {
                if (!info || info->IsReference() || !info->Asset())
                    continue;
                const IW4MS::XModel *model = info->Asset();
                if (!model->name || !*model->name || model->name[0] == ',')
                    continue;
                if (I_stricmp(info->m_name.c_str(), name) != 0 && I_stricmp(model->name, name) != 0)
                    continue;
                if (sourceZone)
                    *sourceZone = info->m_zone ? info->m_zone : zone;
                return model;
            }
        }
        return nullptr;
    }

    bool PrepareIW4XModelMaterials(OwnedIW4XModel &owned, std::string &error)
    {
        if (!owned.runtimeMaterialError.empty())
        {
            error = owned.runtimeMaterialError;
            return false;
        }
        std::unordered_map<const IW4MS::Material *, Material *> resolvedInModel;
        for (size_t i = 0; i < owned.materialNames.size(); ++i)
        {
            if (owned.materialResolved[i])
                continue;
            const std::string &name = owned.materialNames[i];
            Material *material = nullptr;
            if (!DB_IsXAssetDefault(ASSET_TYPE_MATERIAL, name.c_str()))
            {
                material = DB_FindXAssetHeader(ASSET_TYPE_MATERIAL, name.c_str()).material;
                if (DB_IsXAssetDefault(ASSET_TYPE_MATERIAL, name.c_str()))
                    material = nullptr;
            }
            const IW4MS::Material *source = i < owned.sourceMaterials.size()
                ? owned.sourceMaterials[i] : nullptr;
        if (!material && source)
            {
                if (const auto existing = resolvedInModel.find(source); existing != resolvedInModel.end())
                    material = existing->second;
                else
                {
                std::string adapterError;
                material = BuildIW4RuntimeMaterial(name, source, adapterError);
                if (!material)
                    Com_PrintWarning(CON_CHANNEL_SYSTEM,
                        "IW4 model material '%s' could not be adapted; using native default material: %s.\n",
                        name.c_str(), adapterError.c_str());
                resolvedInModel.emplace(source, material ? material : rgp.defaultMaterial);
                }
            }
            if (!material)
                material = rgp.defaultMaterial;
            if (!material)
            {
                owned.runtimeMaterialError = "native default material is unavailable for IW4 XModel '" + owned.name + "'";
                error = owned.runtimeMaterialError;
                return false;
            }
            owned.runtimeMaterials[i] = material;
            owned.materialResolved[i] = 1;
        }
        error.clear();
        return true;
    }

    std::string LowercaseIW4AssetName(std::string value)
    {
        std::transform(value.begin(), value.end(), value.begin(),
            [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return value;
    }

    template<typename T>
    bool CopyIW4AnimArray(std::vector<T> &destination, const T *source, size_t count,
        const char *field, std::string &error)
    {
        if (!count)
            return true;
        if (!source)
        {
            error = std::string("animation has a missing ") + field + " array";
            return false;
        }
        destination.assign(source, source + count);
        return true;
    }

    bool RemapIW4AnimString(const Zone &zone, uint16_t sourceId, mtType_t stringType,
        uint16_t &result, std::string &error)
    {
        if (!sourceId || sourceId >= zone.m_script_strings.Count())
        {
            error = "animation references an invalid IW4 script string";
            return false;
        }
        const char *value = zone.m_script_strings.CValue(sourceId);
        if (!value || !*value)
        {
            error = "animation references an empty IW4 script string";
            return false;
        }
        const uint32_t id = SL_GetString_(value, 0, stringType);
        if (!id || id > UINT16_MAX)
        {
            if (id)
                SL_RemoveRefToString(id);
            error = "animation script string cannot fit in the IW3 runtime format";
            return false;
        }
        result = static_cast<uint16_t>(id);
        return true;
    }

    bool ConvertIW4DeltaQuaternionToPlanarYaw(const IW4MS::XQuat &source,
        int16_t *destination, std::string &error)
    {
        // CoD4's root-motion accumulator stores a unit (sin(yaw/2),
        // cos(yaw/2)) pair. IW4 can store a full x/y/z/w quaternion. Extract
        // its Z-up Euler yaw before mapping to that older contract.
        double q[4] = {
            static_cast<double>(source.value[0]),
            static_cast<double>(source.value[1]),
            static_cast<double>(source.value[2]),
            static_cast<double>(source.value[3])
        };
        double normSquared = 0.0;
        for (const double component : q)
            normSquared += component * component;
        if (!std::isfinite(normSquared) || normSquared < 1.0)
        {
            error = "animation has an invalid full-quaternion delta sample";
            return false;
        }
        const double inverseNorm = 1.0 / std::sqrt(normSquared);
        for (double &component : q)
            component *= inverseNorm;

        const double sinYaw = 2.0 * (q[3] * q[2] + q[0] * q[1]);
        const double cosYaw = 1.0 - 2.0 * (q[1] * q[1] + q[2] * q[2]);
        const double halfYaw = 0.5 * std::atan2(sinYaw, cosYaw);
        double sinHalfYaw = std::sin(halfYaw);
        double cosHalfYaw = std::cos(halfYaw);
        // The CoD4 compressed pair uses the non-negative square-root member.
        if (cosHalfYaw < 0.0)
        {
            sinHalfYaw = -sinHalfYaw;
            cosHalfYaw = -cosHalfYaw;
        }
        const auto encode = [](double value)
        {
            const long encoded = std::lround(value * 32767.0);
            return static_cast<int16_t>((std::clamp)(encoded, -32767L, 32767L));
        };
        destination[0] = encode(sinHalfYaw);
        destination[1] = encode(cosHalfYaw);
        return true;
    }

    bool ConvertIW4XAnim(const IW4MS::XAnimParts &source, const Zone &zone,
        OwnedIW4XAnim &owned, std::string &error)
    {
        static_assert(IW4MS::PART_TYPE_COUNT == 10);
        static_assert(sizeof(IW4MS::XQuat2) == 2 * sizeof(int16_t));

        owned.name = source.name ? source.name : "";
        if (owned.name.empty() || owned.name[0] == ',')
        {
            error = "animation is an unresolved fastfile reference";
            return false;
        }
        if (!std::isfinite(source.framerate) || !std::isfinite(source.frequency))
        {
            error = "animation has a non-finite frame rate";
            return false;
        }

        const size_t boneCount = source.boneCount[IW4MS::PART_TYPE_ALL];
        if (boneCount > XANIM_MAX_TRACKS)
        {
            error = "animation has more tracks than the shared XAnim-to-XModel map supports";
            return false;
        }

        XAnimParts &out = owned.parts;
        out.name = owned.name.c_str();
        out.dataByteCount = source.dataByteCount;
        out.dataShortCount = source.dataShortCount;
        out.dataIntCount = source.dataIntCount;
        out.randomDataByteCount = source.randomDataByteCount;
        out.randomDataIntCount = source.randomDataIntCount;
        out.numframes = source.numframes;
        out.bLoop = (source.flags & IW4MS::ANIM_LOOP) != 0;
        // Both planar and three-dimensional IW4 delta tracks carry root motion.
        out.bDelta = (source.flags & (IW4MS::ANIM_DELTA | IW4MS::ANIM_DELTA_3D)) != 0;
        std::copy(std::begin(source.boneCount), std::end(source.boneCount), out.boneCount);
        out.notifyCount = source.notifyCount;
        out.assetType = source.assetType;
        out.isDefault = source.isDefault;
        out.randomDataShortCount = source.randomDataShortCount;
        out.indexCount = source.indexCount;
        out.framerate = source.framerate;
        out.frequency = source.frequency;

        if (boneCount && !source.names)
        {
            error = "animation has no bone-name array";
            return false;
        }
        owned.boneNames.resize(boneCount);
        for (size_t i = 0; i < boneCount; ++i)
            if (!RemapIW4AnimString(zone, source.names[i], MT_TYPE_ANIM_PART, owned.boneNames[i], error))
                return false;
        out.names = owned.boneNames.empty() ? nullptr : owned.boneNames.data();
        if (!I_stricmp(owned.name.c_str(), "roadkill_intro_pickup_player"))
        {
            Com_Printf(CON_CHANNEL_SERVER,
                "Roadkill animation source: name='%s' frames=%u flags=0x%x delta=%d deltaPart=%d "
                "boneCounts=[%u %u %u %u %u %u %u %u %u %u] data=[%u %u %u]\n",
                owned.name.c_str(), source.numframes, source.flags, out.bDelta, source.deltaPart != nullptr,
                source.boneCount[0], source.boneCount[1], source.boneCount[2], source.boneCount[3],
                source.boneCount[4], source.boneCount[5], source.boneCount[6], source.boneCount[7],
                source.boneCount[8], source.boneCount[9], source.dataByteCount, source.dataShortCount, source.dataIntCount);
            if (source.deltaPart && source.deltaPart->quat)
            {
                const auto &q = *source.deltaPart->quat;
                const auto &first = q.size ? q.u.frames.frames[0] : q.u.frame0;
                const auto &last = q.size ? q.u.frames.frames[q.size] : q.u.frame0;
                Com_Printf(CON_CHANNEL_SERVER,
                    "Roadkill full delta quaternion keys=%u first=[%d %d %d %d] last=[%d %d %d %d].\n",
                    q.size, first.value[0], first.value[1], first.value[2], first.value[3],
                    last.value[0], last.value[1], last.value[2], last.value[3]);
            }
            const size_t transCount = size_t(source.boneCount[5]) + source.boneCount[6]
                + source.boneCount[7] + source.boneCount[8];
            if (source.dataByte && source.dataByteCount >= transCount)
            {
                size_t track = 0;
                for (int group = 5; group <= 8; ++group)
                {
                    for (unsigned j = 0; j < source.boneCount[group]; ++j, ++track)
                    {
                        const unsigned bone = source.dataByte[track];
                        if (bone < owned.boneNames.size() && !I_stricmp(SL_ConvertToString(owned.boneNames[bone]), "tag_player"))
                            Com_Printf(CON_CHANNEL_SERVER, "Roadkill source tag_player translation group=%d slot=%u track=%u.\n", group, j, bone);
                    }
                }
            }
            if (source.deltaPart)
                Com_Printf(CON_CHANNEL_SERVER, "Roadkill source delta translation=%d rotation=%d.\n",
                    source.deltaPart->trans != nullptr, source.deltaPart->quat != nullptr || source.deltaPart->quat2 != nullptr);
        }

        if (source.notifyCount && !source.notify)
        {
            error = "animation has no notification array";
            return false;
        }
        owned.notifies.resize(source.notifyCount);
        for (size_t i = 0; i < source.notifyCount; ++i)
        {
            if (!std::isfinite(source.notify[i].time))
            {
                error = "animation has a non-finite notification time";
                return false;
            }
            if (!RemapIW4AnimString(zone, source.notify[i].name, MT_TYPE_NOTETRACK,
                    owned.notifies[i].name, error))
                return false;
            owned.notifies[i].time = source.notify[i].time;
        }
        out.notify = owned.notifies.empty() ? nullptr : owned.notifies.data();

        if (!CopyIW4AnimArray(owned.dataByte, source.dataByte, source.dataByteCount, "dataByte", error)
            || !CopyIW4AnimArray(owned.dataShort, source.dataShort, source.dataShortCount, "dataShort", error)
            || !CopyIW4AnimArray(owned.dataInt, source.dataInt, source.dataIntCount, "dataInt", error)
            || !CopyIW4AnimArray(owned.randomDataByte, source.randomDataByte, source.randomDataByteCount, "randomDataByte", error)
            || !CopyIW4AnimArray(owned.randomDataShort, source.randomDataShort, source.randomDataShortCount, "randomDataShort", error)
            || !CopyIW4AnimArray(owned.randomDataInt, source.randomDataInt, source.randomDataIntCount, "randomDataInt", error))
            return false;
        out.dataByte = owned.dataByte.empty() ? nullptr : owned.dataByte.data();
        out.dataShort = owned.dataShort.empty() ? nullptr : owned.dataShort.data();
        out.dataInt = owned.dataInt.empty() ? nullptr : owned.dataInt.data();
        out.randomDataByte = owned.randomDataByte.empty() ? nullptr : owned.randomDataByte.data();
        out.randomDataShort = owned.randomDataShort.empty() ? nullptr : owned.randomDataShort.data();
        out.randomDataInt = owned.randomDataInt.empty() ? nullptr : owned.randomDataInt.data();

        if (source.numframes < 256)
        {
            if (!CopyIW4AnimArray(owned.byteIndices, source.indices._1, source.indexCount, "indices", error))
                return false;
            out.indices._1 = owned.byteIndices.empty() ? nullptr : owned.byteIndices.data();
        }
        else
        {
            if (!CopyIW4AnimArray(owned.shortIndices, source.indices._2, source.indexCount, "indices", error))
                return false;
            out.indices._2 = owned.shortIndices.empty() ? nullptr : owned.shortIndices.data();
        }

        if (!source.deltaPart)
            return true;
        if (source.deltaPart->quat && source.deltaPart->quat2)
        {
            error = "animation contains both IW4 planar and full-quaternion delta tracks";
            return false;
        }

        out.deltaPart = &owned.delta;
        if (source.deltaPart->trans)
        {
            const IW4MS::XAnimPartTrans &in = *source.deltaPart->trans;
            const size_t count = static_cast<size_t>(in.size) + 1;
            const size_t indexBytes = in.size ? count * (source.numframes < 256 ? 1 : sizeof(uint16_t)) : 0;
            const size_t indexOffset = offsetof(XAnimPartTrans, u) + offsetof(XAnimPartTransFrames, indices);
            const size_t bytes = (std::max)(sizeof(XAnimPartTrans), indexOffset + indexBytes);
            owned.transStorage = std::make_unique<unsigned char[]>(bytes);
            auto *trans = new (owned.transStorage.get()) XAnimPartTrans{};
            trans->size = in.size;
            trans->smallTrans = in.smallTrans;
            if (!in.size)
                std::copy(std::begin(in.u.frame0.v), std::end(in.u.frame0.v), trans->u.frame0);
            else
            {
                std::copy(std::begin(in.u.frames.mins.v), std::end(in.u.frames.mins.v), trans->u.frames.mins);
                std::copy(std::begin(in.u.frames.size.v), std::end(in.u.frames.size.v), trans->u.frames.size);
                std::memcpy(reinterpret_cast<unsigned char *>(trans) + indexOffset, &in.u.frames.indices, indexBytes);
                if (in.smallTrans)
                {
                    if (!CopyIW4AnimArray(owned.transByteFrames,
                            reinterpret_cast<const unsigned char *>(in.u.frames.frames._1), count * 3,
                            "translation frames", error))
                        return false;
                    trans->u.frames.frames._1 = reinterpret_cast<unsigned char (*)[3]>(owned.transByteFrames.data());
                }
                else
                {
                    if (!CopyIW4AnimArray(owned.transShortFrames,
                            reinterpret_cast<const uint16_t *>(in.u.frames.frames._2), count * 3,
                            "translation frames", error))
                        return false;
                    trans->u.frames.frames._2 = reinterpret_cast<uint16_t (*)[3]>(owned.transShortFrames.data());
                }
            }
            owned.delta.trans = trans;
        }

        if (source.deltaPart->quat)
        {
            const IW4MS::XAnimDeltaPartQuat &in = *source.deltaPart->quat;
            const size_t count = static_cast<size_t>(in.size) + 1;
            if ((in.size && !in.u.frames.frames) || in.size > source.numframes)
            {
                error = "animation has an invalid full-quaternion delta frame array";
                return false;
            }
            const size_t indexBytes = in.size ? count * (source.numframes < 256 ? 1 : sizeof(uint16_t)) : 0;
            const size_t indexOffset = offsetof(XAnimDeltaPartQuat, u) + offsetof(XAnimDeltaPartQuatDataFrames, indices);
            const size_t bytes = (std::max)(sizeof(XAnimDeltaPartQuat), indexOffset + indexBytes);
            owned.quatStorage = std::make_unique<unsigned char[]>(bytes);
            auto *quat = new (owned.quatStorage.get()) XAnimDeltaPartQuat{};
            quat->size = in.size;
            owned.quatFrames.resize(count * 2);
            if (!in.size)
            {
                if (!ConvertIW4DeltaQuaternionToPlanarYaw(in.u.frame0, quat->u.frame0, error))
                    return false;
            }
            else
            {
                std::memcpy(reinterpret_cast<unsigned char *>(quat) + indexOffset,
                    &in.u.frames.indices, indexBytes);
                for (size_t i = 0; i < count; ++i)
                {
                    int16_t *pair = owned.quatFrames.data() + i * 2;
                    if (!ConvertIW4DeltaQuaternionToPlanarYaw(in.u.frames.frames[i], pair, error))
                        return false;
                    if (i)
                    {
                        const int16_t *previous = owned.quatFrames.data() + (i - 1) * 2;
                        if (static_cast<int32_t>(previous[0]) * pair[0]
                            + static_cast<int32_t>(previous[1]) * pair[1] < 0)
                        {
                            pair[0] = static_cast<int16_t>(-pair[0]);
                            pair[1] = static_cast<int16_t>(-pair[1]);
                        }
                    }
                }
                quat->u.frames.frames = reinterpret_cast<int16_t (*)[2]>(owned.quatFrames.data());
            }
            owned.delta.quat = quat;
        }

        if (source.deltaPart->quat2)
        {
            const IW4MS::XAnimDeltaPartQuat2 &in = *source.deltaPart->quat2;
            const size_t count = static_cast<size_t>(in.size) + 1;
            const size_t indexBytes = in.size ? count * (source.numframes < 256 ? 1 : sizeof(uint16_t)) : 0;
            const size_t indexOffset = offsetof(XAnimDeltaPartQuat, u) + offsetof(XAnimDeltaPartQuatDataFrames, indices);
            const size_t bytes = (std::max)(sizeof(XAnimDeltaPartQuat), indexOffset + indexBytes);
            owned.quatStorage = std::make_unique<unsigned char[]>(bytes);
            auto *quat = new (owned.quatStorage.get()) XAnimDeltaPartQuat{};
            quat->size = in.size;
            if (!in.size)
                std::copy(std::begin(in.u.frame0.value), std::end(in.u.frame0.value), quat->u.frame0);
            else
            {
                std::memcpy(reinterpret_cast<unsigned char *>(quat) + indexOffset, &in.u.frames.indices, indexBytes);
                if (!CopyIW4AnimArray(owned.quatFrames,
                        reinterpret_cast<const int16_t *>(in.u.frames.frames), count * 2,
                        "delta quaternion frames", error))
                    return false;
                quat->u.frames.frames = reinterpret_cast<int16_t (*)[2]>(owned.quatFrames.data());
            }
            owned.delta.quat = quat;
        }
        return true;
    }

    struct IW4GlassRuntimePiece
    {
        uint16_t damageTaken = 0;
        uint16_t collapseTime = 0;
        int32_t lastStateChangeTime = 0;
        uint8_t impactDir = 0xFF;
        uint8_t impactPos[2]{};
        float scriptDirection[3]{};
    };
    static_assert(std::is_trivially_copyable_v<IW4GlassRuntimePiece>);
    const IW4MS::G_GlassData *s_glassRuntimeOwner = nullptr;
    std::vector<IW4GlassRuntimePiece> s_glassRuntimePieces;

    bool EnsureIW4GlassRuntime(std::string &error)
    {
        const IW4OatMapView *view = s_mapView.world ? &s_mapView : nullptr;
        if (!view || !view->gameWorldSp)
        {
            s_glassRuntimeOwner = nullptr;
            s_glassRuntimePieces.clear();
            error = "IW4 campaign glass data is not active";
            return false;
        }

        const IW4MS::G_GlassData *glass = view->gameWorldSp->g_glassData;
        if (!glass)
        {
            s_glassRuntimeOwner = nullptr;
            s_glassRuntimePieces.clear();
            error.clear();
            return true;
        }
        constexpr uint32_t MaxGlassPieces = 1024;
        constexpr uint32_t MaxGlassNames = 65536;
        if (glass->pieceCount > MaxGlassPieces || glass->glassNameCount > MaxGlassNames
            || (glass->pieceCount && !glass->glassPieces)
            || (glass->glassNameCount && !glass->glassNames))
        {
            error = "IW4 GameWorldSp contains an invalid glass table extent";
            return false;
        }

        if (s_glassRuntimeOwner != glass || s_glassRuntimePieces.size() != glass->pieceCount)
        {
            std::vector<IW4GlassRuntimePiece> initialized(glass->pieceCount);
            for (uint32_t i = 0; i < glass->pieceCount; ++i)
            {
                const auto &source = glass->glassPieces[i];
                auto &target = initialized[i];
                target.damageTaken = source.damageTaken;
                target.collapseTime = source.collapseTime;
                target.lastStateChangeTime = source.lastStateChangeTime;
                target.impactDir = static_cast<uint8_t>(source.impactDir);
                target.impactPos[0] = static_cast<uint8_t>(source.impactPos[0]);
                target.impactPos[1] = static_cast<uint8_t>(source.impactPos[1]);
            }
            s_glassRuntimePieces = std::move(initialized);
            s_glassRuntimeOwner = glass;
        }
        error.clear();
        return true;
    }

    void SyncIW4GlassRuntimeToAsset()
    {
        auto *glass = s_glassRuntimeOwner
            ? const_cast<IW4MS::G_GlassData *>(s_glassRuntimeOwner) : nullptr;
        if (!glass || !glass->glassPieces || glass->pieceCount != s_glassRuntimePieces.size())
            return;
        for (uint32_t i = 0; i < glass->pieceCount; ++i)
        {
            const IW4GlassRuntimePiece &source = s_glassRuntimePieces[i];
            auto &target = glass->glassPieces[i];
            target.damageTaken = source.damageTaken;
            target.collapseTime = source.collapseTime;
            target.lastStateChangeTime = source.lastStateChangeTime;
            target.impactDir = static_cast<char>(source.impactDir);
            target.impactPos[0] = static_cast<char>(source.impactPos[0]);
            target.impactPos[1] = static_cast<char>(source.impactPos[1]);
        }
    }

    using ModelLighting = std::array<std::array<float, 3>, 56>;

    const IW4MS::GfxLightGridColors *FindModelLightGridCell(
        const IW4MS::GfxLightGrid &grid, const std::array<int, 3> &position)
    {
        const int rowIndex = position[grid.rowAxis] - grid.mins[grid.rowAxis];
        if (rowIndex < 0 || position[grid.rowAxis] > grid.maxs[grid.rowAxis])
            return nullptr;
        const uint16_t rowStart = grid.rowDataStart[rowIndex];
        if (rowStart == UINT16_MAX)
            return nullptr;

        const auto *data = reinterpret_cast<const uint8_t *>(grid.rawRowData);
        const size_t row = static_cast<size_t>(rowStart) * 4;
        if (row + 12 > grid.rawRowDataSize)
            return nullptr;
        auto read16 = [data](size_t offset) -> uint16_t
        {
            return static_cast<uint16_t>(data[offset] | static_cast<unsigned>(data[offset + 1]) << 8);
        };
        // A 12-byte row header is followed by column runs sharing an occupied
        // Z span. Empty runs omit the base-Z bytes and have no color entries.
        int column = position[grid.colAxis] - read16(row);
        const int z = position[2] - read16(row + 4);
        const int rowZCount = read16(row + 6);
        if (column < 0 || column >= read16(row + 2) || z < 0 || z >= rowZCount)
            return nullptr;

        uint64_t entry = read16(row + 8) | (static_cast<uint32_t>(read16(row + 10)) << 16);
        const size_t occupiedRunSize = rowZCount > 255 ? 4 : 3;
        for (size_t run = row + 12; run + 2 <= grid.rawRowDataSize;)
        {
            const int columns = data[run];
            const int zCount = data[run + 1];
            const size_t runSize = zCount ? occupiedRunSize : 2;
            if (!columns || run + runSize > grid.rawRowDataSize)
                return nullptr;
            if (column < columns)
            {
                if (!zCount)
                    return nullptr;
                const int zStart = occupiedRunSize == 4 ? read16(run + 2) : data[run + 2];
                if (z < zStart || z >= zStart + zCount)
                    return nullptr;
                entry += column * zCount + z - zStart;
                if (entry >= grid.entryCount)
                    return nullptr;
                const uint16_t colorIndex = grid.entries[entry].colorsIndex;
                return colorIndex < grid.colorCount ? &grid.colors[colorIndex] : nullptr;
            }
            column -= columns;
            entry += columns * zCount;
            run += runSize;
        }
        return nullptr;
    }

    bool SampleModelLighting(const IW4MS::GfxLightGrid &grid, const float *origin,
        const IW4MS::GfxColor &groundLighting, ModelLighting &lighting)
    {
        if (groundLighting.packed)
        {
            float rgba[4];
            IW4MS::Common::Vec4UnpackGfxColor(groundLighting, rgba);
            lighting.fill({rgba[0], rgba[1], rgba[2]});
            return true;
        }
        if (!origin || !grid.rowDataStart || !grid.rawRowData || !grid.entries || !grid.colors
            || grid.rowAxis > 1 || grid.colAxis > 1 || grid.rowAxis == grid.colAxis)
            return false;

        std::array<int, 3> cell;
        std::array<float, 3> fraction;
        for (size_t axis = 0; axis < 3; ++axis)
        {
            if (!std::isfinite(origin[axis]) || origin[axis] < -131072.0f || origin[axis] >= 131072.0f)
                return false;
            const float coordinate = (origin[axis] + 131072.0f) / (axis == 2 ? 64.0f : 32.0f);
            cell[axis] = static_cast<int>(coordinate);
            fraction[axis] = coordinate - cell[axis];
        }
        float totalWeight = 0.0f;
        for (unsigned corner = 0; corner < 8; ++corner)
        {
            std::array<int, 3> point = cell;
            float weight = 1.0f;
            for (unsigned axis = 0; axis < 3; ++axis)
            {
                const bool high = (corner & (1u << axis)) != 0;
                point[axis] += high;
                weight *= high ? fraction[axis] : 1.0f - fraction[axis];
            }
            if (weight <= 0.0f)
                continue;
            const auto *colors = FindModelLightGridCell(grid, point);
            if (!colors)
                continue;
            for (size_t i = 0; i < lighting.size(); ++i)
                for (size_t channel = 0; channel < 3; ++channel)
                    lighting[i][channel] += static_cast<uint8_t>(colors->rgb[i][channel]) * weight;
            totalWeight += weight;
        }
        if (totalWeight <= 0.0f)
            return false;
        const float scale = 1.0f / (255.0f * totalWeight);
        for (auto &rgb : lighting)
            for (float &channel : rgb)
                channel *= scale;
        return true;
    }

    bool ModelMaterialUsesLighting(const IW4MS::Material *material, bool groundLit)
    {
        if (!material || !material->techniqueSet)
            return false;
        for (const auto type : {IW4MS::TECHNIQUE_LIT, IW4MS::TECHNIQUE_LIT_SUN})
        {
            const auto *technique = material->techniqueSet->techniques[type];
            if (!technique || !technique->passCount)
                continue;
            const auto &pass = technique->passArray[0];
            if (groundLit && pass.pixelShader && pass.pixelShader->name
                && std::string_view(pass.pixelShader->name).starts_with("lp_amb_"))
                return true;
            const unsigned count = pass.perPrimArgCount + pass.perObjArgCount + pass.stableArgCount;
            for (unsigned i = 0; pass.args && i < count; ++i)
            {
                const auto &arg = pass.args[i];
                if (arg.type == IW4MS::MTL_ARG_CODE_PIXEL_SAMPLER
                    && arg.u.codeSampler == IW4MS::TEXTURE_SRC_CODE_MODEL_LIGHTING)
                    return true;
            }
        }
        return false;
    }

    uint32_t PackModelVertexColor(const IW4MS::GfxColor &color, const float normal[3], const ModelLighting *lighting)
    {
        float rgba[4];
        IW4MS::Common::Vec4UnpackGfxColor(color, rgba);
        if (lighting)
        {
            // IW4 projects the unit normal onto the cube of a 4x4x4 volume
            // and samples that volume linearly. Interior entries mirror the
            // edge samples, as in the engine model-lighting texture upload.
            constexpr uint8_t volume[64] = {
                0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15,
                16, 17, 18, 19, 20, 0, 3, 21, 22, 12, 15, 23, 24, 25, 26, 27,
                28, 29, 30, 31, 32, 40, 43, 33, 34, 52, 55, 35, 36, 37, 38, 39,
                40, 41, 42, 43, 44, 45, 46, 47, 48, 49, 50, 51, 52, 53, 54, 55,
            };
            const float maxAxis = std::max({std::abs(normal[0]), std::abs(normal[1]), std::abs(normal[2])});
            const float coordinateScale = maxAxis > 0.0f ? 1.5f / maxAxis : 0.0f;
            std::array<int, 3> cell;
            std::array<float, 3> fraction;
            for (size_t axis = 0; axis < 3; ++axis)
            {
                const float coordinate = std::clamp(1.5f + normal[axis] * coordinateScale, 0.0f, 3.0f);
                cell[axis] = std::min(static_cast<int>(coordinate), 2);
                fraction[axis] = coordinate - cell[axis];
            }
            float rgb[3]{};
            for (unsigned corner = 0; corner < 8; ++corner)
            {
                const unsigned x = corner & 1u;
                const unsigned y = (corner >> 1) & 1u;
                const unsigned z = (corner >> 2) & 1u;
                const float weight = (x ? fraction[0] : 1.0f - fraction[0])
                    * (y ? fraction[1] : 1.0f - fraction[1]) * (z ? fraction[2] : 1.0f - fraction[2]);
                const auto &sample = (*lighting)[volume[(cell[0] + x) + (cell[1] + y) * 4 + (cell[2] + z) * 16]];
                for (size_t channel = 0; channel < 3; ++channel)
                    rgb[channel] += sample[channel] * weight;
            }
            for (size_t channel = 0; channel < 3; ++channel)
                rgba[channel] *= rgb[channel];
        }
        auto toByte = [](float value) { return static_cast<uint32_t>(std::clamp(value, 0.0f, 1.0f) * 255.0f + 0.5f); };
        // The FVF uses D3DCOLOR (ARGB), while serialized IW4 GfxColor is RGBA.
        return (toByte(rgba[3]) << 24) | (toByte(rgba[0]) << 16) | (toByte(rgba[1]) << 8) | toByte(rgba[2]);
    }

    uint8_t PackSamplerState(const IW4MS::MaterialTextureDefSamplerState &sampler)
    {
        return static_cast<uint8_t>(sampler.filter | (sampler.mipMap << 3)
            | (sampler.clampU ? 0x20 : 0) | (sampler.clampV ? 0x40 : 0) | (sampler.clampW ? 0x80 : 0));
    }

    bool IsDepthOrShadowOnlyMaterial(const IW4MS::Material *material)
    {
        if (!material || !material->techniqueSet)
            return false;
        // IW4 shadow-caster technique sets also contain an unlit pass that
        // writes the proxy into a shadow target. Its white output is not a
        // scene-color representation of the model.
        if (material->techniqueSet->name
            && std::string_view(material->techniqueSet->name).find("shadowcaster") != std::string_view::npos)
            return true;
        const auto &techniques = material->techniqueSet->techniques;
        bool hasDepthPass = false;
        for (unsigned i = IW4MS::TECHNIQUE_DEPTH_PREPASS; i <= IW4MS::TECHNIQUE_BUILD_SHADOWMAP_COLOR; ++i)
            hasDepthPass |= techniques[i] && techniques[i]->passCount;
        if (!hasDepthPass)
            return false;
        // A shadow or depth pass can have RGB writes enabled for its own target.
        // It must not be submitted as a scene-color surface without a color technique.
        for (unsigned i = IW4MS::TECHNIQUE_UNLIT; i < IW4MS::TECHNIQUE_LIT_END; ++i)
            if (techniques[i] && techniques[i]->passCount)
                return false;
        return true;
    }

    void SetDiffuseState(const IW4MS::Material *material, IW4OatRenderSurface &surface)
    {
        surface.stateBits0 = IW4MS::GFXS0_COLORWRITE_RGB | IW4MS::GFXS0_COLORWRITE_ALPHA
            | IW4MS::GFXS0_CULL_BACK | IW4MS::GFXS0_ATEST_DISABLE;
        surface.stateBits1 = IW4MS::GFXS1_DEPTHWRITE | IW4MS::GFXS1_DEPTHTEST_LESS;
        if (!material || !material->stateBitsTable || !material->stateBitsCount)
            return;
        surface.sortKey = material->info.sortKey;

        // Resolve a real color technique through the material's map. An absent
        // technique may still have a zero state-table index, which can select
        // an unrelated depth or unlit state for an alpha-tested surface.
        for (const auto technique : {IW4MS::TECHNIQUE_LIT, IW4MS::TECHNIQUE_LIT_SUN, IW4MS::TECHNIQUE_UNLIT})
        {
            const auto *pass = material->techniqueSet ? material->techniqueSet->techniques[technique] : nullptr;
            if (!pass || !pass->passCount)
                continue;
            const auto index = static_cast<uint8_t>(material->stateBitsEntry[technique]);
            if (index >= material->stateBitsCount)
                continue;
            const auto &bits = material->stateBitsTable[index].loadBits.raw;
            if (!(bits[0] & IW4MS::GFXS0_COLORWRITE_RGB))
                continue;
            surface.stateBits0 = bits[0];
            surface.stateBits1 = bits[1];
            return;
        }
        surface.stateBits0 = material->stateBitsTable[0].loadBits.raw[0];
        surface.stateBits1 = material->stateBitsTable[0].loadBits.raw[1];
    }

    void SetPassMetadata(const IW4MS::Material *material, IW4OatRenderSurface &surface, bool instanceCastsShadow = true)
    {
        surface.shadowOnly = IsDepthOrShadowOnlyMaterial(material);
        surface.fallbackStateBits0 = surface.stateBits0;
        surface.fallbackStateBits1 = surface.stateBits1;
        if (!material) return;
        surface.isDecal = (material->stateFlags & IW4MS::STATE_FLAG_DECAL) != 0;
        surface.cameraRegion = material->cameraRegion;
        if (!material->techniqueSet || !material->stateBitsTable) return;
        const auto getState = [&](IW4MS::MaterialTechniqueType type, uint32_t &bits0, uint32_t &bits1) {
            const auto *tech = material->techniqueSet->techniques[type];
            const unsigned index = static_cast<uint8_t>(material->stateBitsEntry[type]);
            if (!tech || !tech->passCount || index >= material->stateBitsCount) return false;
            bits0 = material->stateBitsTable[index].loadBits.raw[0];
            bits1 = material->stateBitsTable[index].loadBits.raw[1];
            return true;
        };
        // The fixed-function fallback consumes straight color and alpha.
        // Use the authored unlit state when a blended surface supplies one.
        if ((surface.stateBits0 & IW4MS::GFXS0_BLENDOP_RGB_MASK) || surface.isDecal)
        {
            uint32_t bits0 = 0, bits1 = 0;
            if (getState(IW4MS::TECHNIQUE_UNLIT, bits0, bits1) && (bits0 & IW4MS::GFXS0_COLORWRITE_RGB))
            { surface.fallbackStateBits0 = bits0; surface.fallbackStateBits1 = bits1; }
        }
        if (!instanceCastsShadow) return;
        surface.hasShadowBuildTechnique = getState(IW4MS::TECHNIQUE_BUILD_SHADOWMAP_DEPTH,
            surface.shadowStateBits0, surface.shadowStateBits1)
            || getState(IW4MS::TECHNIQUE_BUILD_SHADOWMAP_COLOR, surface.shadowStateBits0, surface.shadowStateBits1);
    }

    bool SetLightmappedState(const IW4MS::Material *material, IW4MS::MaterialTechniqueType techniqueType,
        IW4OatLightingSurface &surface)
    {
        if (!material || !material->techniqueSet || !material->stateBitsTable)
            return false;
        const auto stateIndex = static_cast<uint8_t>(material->stateBitsEntry[techniqueType]);
        const auto *technique = material->techniqueSet->techniques[techniqueType];
        if (stateIndex >= material->stateBitsCount || !technique || !technique->passCount)
            return false;
        const unsigned samplerFlags = technique->passArray[0].customSamplerFlags;
        if (!(samplerFlags & (1u << IW4MS::CUSTOM_SAMPLER_LIGHTMAP_SECONDARY)))
            return false;
        if (techniqueType == IW4MS::TECHNIQUE_LIT_SUN
            && !(samplerFlags & (1u << IW4MS::CUSTOM_SAMPLER_LIGHTMAP_PRIMARY)))
            return false;
        const auto &bits = material->stateBitsTable[stateIndex].loadBits.raw;
        if (!(bits[0] & IW4MS::GFXS0_COLORWRITE_RGB))
            return false;
        surface.stateBits0 = bits[0];
        surface.stateBits1 = bits[1];
        return true;
    }

    std::unique_ptr<Zone> LoadIW4MSZone(const std::filesystem::path &path)
    {
        auto loaded = ZoneLoading::LoadZone(path.string(), std::nullopt, GameId::IW4MS);
        if (!loaded || !loaded.value() || loaded.value()->m_game_id != GameId::IW4MS)
            return nullptr;
        return std::move(loaded.value());
    }

    std::string GetMapToken(const std::string &assetName)
    {
        const size_t slash = assetName.find_last_of("/\\");
        const size_t dot = assetName.find_last_of('.');
        const size_t begin = slash == std::string::npos ? 0 : slash + 1;
        const size_t end = dot == std::string::npos || dot < begin ? assetName.size() : dot;
        return assetName.substr(begin, end - begin);
    }

    template <typename T>
    bool HasBackingArray(size_t count, const T *data)
    {
        return count == 0 || data != nullptr;
    }

    bool NextEntityToken(const char *text, size_t length, size_t &position, std::string &token)
    {
        token.clear();
        while (position < length)
        {
            const unsigned char c = static_cast<unsigned char>(text[position]);
            if (std::isspace(c))
            {
                ++position;
                continue;
            }
            if (text[position] == '/' && position + 1 < length && text[position + 1] == '/')
            {
                position += 2;
                while (position < length && text[position] != '\n') ++position;
                continue;
            }
            if (text[position] == '/' && position + 1 < length && text[position + 1] == '*')
            {
                position += 2;
                while (position + 1 < length && !(text[position] == '*' && text[position + 1] == '/')) ++position;
                if (position + 1 < length) position += 2;
                continue;
            }
            break;
        }
        if (position >= length || text[position] == '\0')
            return false;
        const char first = text[position++];
        if (first == '{' || first == '}')
        {
            token.push_back(first);
            return true;
        }
        if (first == '"')
        {
            while (position < length)
            {
                const char c = text[position++];
                if (c == '"') return true;
                if (c == '\\' && position < length) token.push_back(text[position++]);
                else token.push_back(c);
            }
            return false;
        }
        token.push_back(first);
        while (position < length)
        {
            const char c = text[position];
            if (c == '\0' || std::isspace(static_cast<unsigned char>(c)) || c == '{' || c == '}') break;
            token.push_back(c);
            ++position;
        }
        return true;
    }

    bool ParseVector3(const std::string &text, float result[3])
    {
        const char *cursor = text.c_str();
        char *end = nullptr;
        for (int i = 0; i < 3; ++i)
        {
            while (*cursor && std::isspace(static_cast<unsigned char>(*cursor))) ++cursor;
            result[i] = std::strtof(cursor, &end);
            if (end == cursor || !std::isfinite(result[i])) return false;
            cursor = end;
        }
        while (*cursor && std::isspace(static_cast<unsigned char>(*cursor))) ++cursor;
        return *cursor == '\0';
    }

    bool CollectIW4SpawnPoints(const IW4MS::MapEnts &mapEnts, bool campaign, IW4OatMapView &view,
        std::vector<T4OatSpawnPoint> &spawnPoints, std::string &iw3TdmEntityText, std::string &error)
    {
        spawnPoints.clear();
        iw3TdmEntityText.clear();
        error.clear();
        if (!mapEnts.entityString || mapEnts.numEntityChars <= 0 || mapEnts.numEntityChars > 64 * 1024 * 1024)
        {
            error = "IW4MS MapEnts has no bounded entity string";
            return false;
        }
        const size_t length = static_cast<size_t>(mapEnts.numEntityChars);
        size_t position = 0;
        size_t entityIndex = 0;
        std::unordered_map<std::string, size_t> spawnClassCounts;
        std::ostringstream compatibleEntities;
        auto writeQuoted = [&](const std::string &value)
        {
            compatibleEntities << '"';
            for (char c : value)
            {
                if (c == '"' || c == '\\') compatibleEntities << '\\';
                compatibleEntities << c;
            }
            compatibleEntities << '"';
        };
        bool hasWorldspawn = false;
        size_t retainedTdmEntities = 0;
        std::string token;
        while (NextEntityToken(mapEnts.entityString, length, position, token))
        {
            if (token != "{") continue;
            ++entityIndex;
            std::vector<std::pair<std::string, std::string>> fields;
            bool closed = false;
            std::string key, value;
            while (NextEntityToken(mapEnts.entityString, length, position, key))
            {
                if (key == "}")
                {
                    closed = true;
                    break;
                }
                if (!NextEntityToken(mapEnts.entityString, length, position, value) || value == "}" || value == "{")
                {
                    error = "IW4MS MapEnts contains an incomplete key/value entity";
                    return false;
                }
                fields.emplace_back(key, value);
            }
            if (!closed)
            {
                error = "IW4MS MapEnts contains an unterminated entity";
                return false;
            }
            std::unordered_map<std::string, std::string> values;
            for (const auto &field : fields)
            {
                std::string normalized = field.first;
                std::transform(normalized.begin(), normalized.end(), normalized.begin(),
                    [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
                values.emplace(std::move(normalized), field.second);
            }
            const auto classIt = values.find("classname");
            if (classIt == values.end()) continue;
            std::string className = classIt->second;
            std::transform(className.begin(), className.end(), className.begin(),
                [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            if (values["targetname"] == "minimap_corner")
            {
                float origin[3]{};
                if (ParseVector3(values["origin"], origin) && view.minimapCornerCount < 2)
                    std::copy_n(origin, 2, view.minimapCorners[view.minimapCornerCount++]);
            }
            const bool preserve = className == "worldspawn" || className == "mp_global_intermission"
                || className == "mp_tdm_spawn" || className == "mp_tdm_spawn_allies_start"
                || className == "mp_tdm_spawn_axis_start";
            hasWorldspawn |= className == "worldspawn";
            if (!campaign && preserve)
            {
                compatibleEntities << "{\n";
                for (const auto &field : fields)
                {
                    writeQuoted(field.first);
                    compatibleEntities << ' ';
                    writeQuoted(field.second);
                    compatibleEntities << '\n';
                }
                compatibleEntities << "}\n";
                ++retainedTdmEntities;
            }
            const bool campaignStart = campaign && className == "info_player_start";
            if (!campaignStart && (className == "worldspawn" || (className.find("spawn") == std::string::npos
                && className.find("intermission") == std::string::npos)))
                continue;
            ++spawnClassCounts[className];
            const auto originIt = values.find("origin");
            if (originIt == values.end()) continue;
            T4OatSpawnPoint spawn{};
            spawn.className = classIt->second;
            spawn.sourceEntityIndex = entityIndex;
            if (!ParseVector3(originIt->second, spawn.origin)) continue;
            const auto anglesIt = values.find("angles");
            if (anglesIt != values.end()) ParseVector3(anglesIt->second, spawn.angles);
            else if (const auto angleIt = values.find("angle"); angleIt != values.end())
            {
                char *end = nullptr;
                spawn.angles[1] = std::strtof(angleIt->second.c_str(), &end);
                if (end == angleIt->second.c_str() || !std::isfinite(spawn.angles[1])) spawn.angles[1] = 0.0f;
            }
            if (const auto it = values.find("targetname"); it != values.end()) spawn.targetName = it->second;
            if (const auto it = values.find("team"); it != values.end()) spawn.team = it->second;
            if (const auto it = values.find("gametype"); it != values.end()) spawn.gameType = it->second;
            spawnPoints.push_back(std::move(spawn));
        }
        if (entityIndex == 0)
        {
            error = "IW4MS MapEnts contains no entity records";
            return false;
        }
        if (!hasWorldspawn)
        {
            error = "IW4MS MapEnts has no worldspawn";
            return false;
        }
        if (campaign)
        {
            Com_Printf(CON_CHANNEL_SYSTEM, "IW4MS campaign MapEnts: %zu authored entities, %zu spatial spawn records.\n",
                entityIndex, spawnPoints.size());
            return true;
        }
        iw3TdmEntityText = compatibleEntities.str();
        iw3TdmEntityText.push_back('\0');
        std::ostringstream summary;
        bool first = true;
        for (const auto &entry : spawnClassCounts)
        {
            if (!first) summary << ' ';
            first = false;
            summary << entry.first << '=' << entry.second;
        }
        Com_Printf(CON_CHANNEL_SYSTEM,
            "IW4MS MapEnts: %zu entities, %zu spatial spawn/intermission records, %zu CoD4 TDM entities retained (%s).\n",
            entityIndex, spawnPoints.size(), retainedTdmEntities,
            summary.str().empty() ? "none" : summary.str().c_str());
        return true;
    }
}

bool DB_IW4OatLoadZone(const std::string &fastfilePath, const std::string &worldAssetName, std::string &error)
{
    error.clear();
    if (fastfilePath.empty() || worldAssetName.empty())
    {
        error = "IW4MS fastfile path and GfxWorld asset name must be provided";
        return false;
    }

    try
    {
        auto candidateMap = LoadIW4MSZone(fastfilePath);
        if (!candidateMap)
        {
            error = "OpenAssetTools did not load the map as IW4MS";
            return false;
        }

        std::string resolvedName = worldAssetName;
        auto *worldInfo = candidateMap->m_pools.GetAsset<IW4MS::AssetGfxWorld>(resolvedName);
        if (!worldInfo || !worldInfo->Asset())
        {
            const std::string mapToken = GetMapToken(worldAssetName);
            for (const std::string &prefix : { std::string("maps/mp/"), std::string("maps/") })
            {
                const std::string candidateName = prefix + mapToken + ".d3dbsp";
                auto *candidate = candidateMap->m_pools.GetAsset<IW4MS::AssetGfxWorld>(candidateName);
                if (candidate && candidate->Asset())
                {
                    resolvedName = candidateName;
                    worldInfo = candidate;
                    break;
                }
            }
        }
        if (!worldInfo || !worldInfo->Asset())
        {
            error = "IW4MS Zone has no requested GfxWorld asset: " + worldAssetName;
            return false;
        }

        const bool campaign = resolvedName.starts_with("maps/") && !resolvedName.starts_with("maps/mp/");
        // Retail SP also uses the serialized clipmap ID that OAT calls AssetClipMapMp.
        auto *clipInfo = candidateMap->m_pools.GetAsset<IW4MS::AssetClipMapMp>(resolvedName);
        if (!clipInfo || !clipInfo->Asset())
        {
            error = "IW4MS Zone has no ClipMap asset: " + resolvedName;
            return false;
        }
        auto *mapEntsInfo = candidateMap->m_pools.GetAsset<IW4MS::AssetMapEnts>(resolvedName);
        if (!mapEntsInfo || !mapEntsInfo->Asset())
        {
            error = "IW4MS Zone has no MapEnts asset: " + resolvedName;
            return false;
        }
        const auto *gameWorldInfo = campaign
            ? candidateMap->m_pools.GetAsset<IW4MS::AssetGameWorldSp>(resolvedName) : nullptr;
        if (campaign && (!gameWorldInfo || !gameWorldInfo->Asset() || gameWorldInfo->IsReference()))
        {
            error = "IW4MS campaign zone has no GameWorldSp asset: " + resolvedName;
            return false;
        }

        const IW4MS::GfxWorld &world = *worldInfo->Asset();
        const IW4MS::clipMap_t &clipMap = *clipInfo->Asset();
        const IW4MS::MapEnts &mapEnts = *mapEntsInfo->Asset();
        const std::filesystem::path directory = std::filesystem::path(fastfilePath).parent_path();
        IW4Zones candidateZones;
        candidateZones.map = std::move(candidateMap);
        // Image assets referenced by map materials often carry metadata-only
        // stubs in the map Zone. Load the retail dependency family before
        // copying textures, then resolve full image payloads by their OAT name.
        if (campaign)
        {
            candidateZones.codePre = LoadIW4MSZone(directory / "code_pre_gfx.ff");
            candidateZones.patchCodePre = LoadIW4MSZone(directory / "patch_code_pre_gfx.ff");
            candidateZones.codePost = LoadIW4MSZone(directory / "code_post_gfx.ff");
            candidateZones.patch = LoadIW4MSZone(directory / "patch.ff");
            candidateZones.common = LoadIW4MSZone(directory / "common.ff");
        }
        else
        {
            candidateZones.codePost = LoadIW4MSZone(directory / "code_post_gfx_mp.ff");
            candidateZones.localizedCodePost = LoadIW4MSZone(directory / "localized_code_post_gfx_mp.ff");
            candidateZones.localizedCommon = LoadIW4MSZone(directory / "localized_common_mp.ff");
            candidateZones.common = LoadIW4MSZone(directory / "common_mp.ff");
        }
        if (!candidateZones.common || (campaign && (!candidateZones.codePre || !candidateZones.codePost)))
        {
            error = campaign ? "IW4MS campaign zone requires code_pre_gfx.ff, code_post_gfx.ff and common.ff"
                             : "IW4MS map loaded, but its required common_mp.ff dependency did not load";
            return false;
        }
        if (clipMap.planeCount < 0 || clipMap.triCount < 0 || clipMap.borderCount < 0
            || clipMap.partitionCount < 0 || clipMap.aabbTreeCount < 0
            || mapEnts.numEntityChars < 0 || mapEnts.numEntityChars > 64 * 1024 * 1024)
        {
            error = "IW4MS clipMap or MapEnts contains a negative or unreasonable serialized count";
            return false;
        }
        std::vector<T4OatSpawnPoint> spawnPoints;
        std::string iw3TdmEntityText;
        IW4OatMapView candidateView{};
        if (!CollectIW4SpawnPoints(mapEnts, campaign, candidateView, spawnPoints, iw3TdmEntityText, error))
            return false;
        if (campaign)
        {
            candidateView.gameWorldSp = gameWorldInfo->Asset();
            candidateView.iw4CampaignEntityText.assign(mapEnts.entityString,
                static_cast<size_t>(mapEnts.numEntityChars));
        }
        if (!HasBackingArray(static_cast<size_t>(clipMap.planeCount), clipMap.planes)
            || !HasBackingArray(clipMap.numStaticModels, clipMap.staticModelList)
            || !HasBackingArray(clipMap.numMaterials, clipMap.materials)
            || !HasBackingArray(clipMap.numBrushSides, clipMap.brushsides)
            || !HasBackingArray(clipMap.numBrushEdges, clipMap.brushEdges)
            || !HasBackingArray(clipMap.numNodes, clipMap.nodes)
            || !HasBackingArray(clipMap.numLeafs, clipMap.leafs)
            || !HasBackingArray(clipMap.leafbrushNodesCount, clipMap.leafbrushNodes)
            || !HasBackingArray(clipMap.numLeafBrushes, clipMap.leafbrushes)
            || !HasBackingArray(clipMap.numLeafSurfaces, clipMap.leafsurfaces)
            || !HasBackingArray(clipMap.vertCount, clipMap.verts)
            || !HasBackingArray(static_cast<size_t>(clipMap.triCount), clipMap.triIndices)
            || !HasBackingArray(static_cast<size_t>(clipMap.triCount), clipMap.triEdgeIsWalkable)
            || !HasBackingArray(static_cast<size_t>(clipMap.borderCount), clipMap.borders)
            || !HasBackingArray(static_cast<size_t>(clipMap.partitionCount), clipMap.partitions)
            || !HasBackingArray(static_cast<size_t>(clipMap.aabbTreeCount), clipMap.aabbTrees)
            || !HasBackingArray(clipMap.numSubModels, clipMap.cmodels)
            || !HasBackingArray(clipMap.numBrushes, clipMap.brushes)
            || !HasBackingArray(clipMap.numBrushes, clipMap.brushBounds)
            || !HasBackingArray(clipMap.numBrushes, clipMap.brushContents)
            || !HasBackingArray(clipMap.smodelNodeCount, clipMap.smodelNodes)
            || !HasBackingArray(clipMap.dynEntCount[0], clipMap.dynEntDefList[0])
            || !HasBackingArray(clipMap.dynEntCount[1], clipMap.dynEntDefList[1])
            || !HasBackingArray(clipMap.dynEntCount[0], clipMap.dynEntPoseList[0])
            || !HasBackingArray(clipMap.dynEntCount[1], clipMap.dynEntPoseList[1])
            || !HasBackingArray(clipMap.dynEntCount[0], clipMap.dynEntClientList[0])
            || !HasBackingArray(clipMap.dynEntCount[1], clipMap.dynEntClientList[1])
            || !HasBackingArray(clipMap.dynEntCount[0], clipMap.dynEntCollList[0])
            || !HasBackingArray(clipMap.dynEntCount[1], clipMap.dynEntCollList[1])
            || (mapEnts.numEntityChars && !mapEnts.entityString))
        {
            error = "IW4MS clipMap or MapEnts has a nonzero asset count with a null backing array";
            return false;
        }
        if (world.surfaceCount && !world.dpvs.surfaces)
        {
            error = "IW4MS GfxWorld has a nonzero surface count with a null surface array";
            return false;
        }
        if ((world.draw.vertexCount && !world.draw.vd.vertices)
            || (world.draw.indexCount && !world.draw.indices))
        {
            error = "IW4MS GfxWorld has nonzero geometry counts with missing vertex/index arrays";
            return false;
        }
        if (world.draw.vertexCount > 16u * 1024u * 1024u
            || world.draw.indexCount > 64u * 1024u * 1024u
            || world.surfaceCount > 1u * 1024u * 1024u)
        {
            error = "IW4MS GfxWorld exceeds the checked runtime geometry conversion limits";
            return false;
        }
        std::vector<IW4OatRenderVertex> renderVertices(world.draw.vertexCount);
        for (uint32_t vertexIndex = 0; vertexIndex < world.draw.vertexCount; ++vertexIndex)
        {
            const IW4MS::GfxWorldVertex &source = world.draw.vd.vertices[vertexIndex];
            IW4OatRenderVertex &target = renderVertices[vertexIndex];
            for (size_t axis = 0; axis < 3; ++axis)
                target.xyz[axis] = std::isfinite(source.xyz[axis]) ? source.xyz[axis] : 0.0f;
            const uint32_t rgba = source.color.packed;
            target.color = (rgba & 0xFF00FF00u) | ((rgba & 0x000000FFu) << 16) | ((rgba & 0x00FF0000u) >> 16);
            for (size_t axis = 0; axis < 2; ++axis)
            {
                target.texCoord[axis] = std::isfinite(source.texCoord[axis]) ? source.texCoord[axis] : 0.0f;
                target.lightmapCoord[axis] = std::isfinite(source.lmapCoord[axis]) ? source.lmapCoord[axis] : 0.0f;
            }
            IW4MS::Common::Vec3UnpackUnitVec(source.normal, target.normal);
            float tangent[3];
            IW4MS::Common::Vec3UnpackUnitVec(source.tangent, tangent);
            std::copy_n(tangent, 3, target.tangent);
            target.tangent[3] = std::isfinite(source.binormalSign) ? source.binormalSign : 1.0f;
        }
        std::vector<uint32_t> renderIndices;
        renderIndices.reserve(world.draw.indexCount);
        std::vector<IW4OatRenderSurface> renderSurfaces;
        renderSurfaces.reserve(world.surfaceCount);
        std::vector<IW4OatRenderTexture> renderTextures;
        std::unordered_map<const IW4MS::GfxImage *, uint32_t> renderTextureIndices;
        size_t copiedTextureBytes = 0;
        uint32_t unresolvedRenderTextureSurfaceCount = 0;
        uint32_t surfacesWithoutMaterial = 0;
        uint32_t materialsWithoutTextureTable = 0;
        uint32_t colorMapBindings = 0;
        uint32_t colorMapBindingsWithoutImage = 0;
        uint32_t colorMapImagesWithoutLoadDef = 0;
        uint32_t colorMapImagesNon2D = 0;
        uint32_t colorMapImagesInvalidDimensions = 0;
        uint32_t colorMapImagesOversized = 0;
        uint32_t colorMapImagesInvalidData = 0;
        uint32_t colorMapImagesInspected = 0;
        uint32_t dependencyImagesFound = 0;
        uint32_t dependencyImagesWithPayload = 0;
        auto findColorTexture = [&](const IW4MS::Material *material, uint8_t &samplerState) -> uint32_t
        {
            if (!material)
            {
                ++surfacesWithoutMaterial;
                return 0xFFFFFFFFu;
            }
            if (!material->textureTable || !material->textureCount)
            {
                ++materialsWithoutTextureTable;
                return 0xFFFFFFFFu;
            }
            const IW4MS::MaterialTextureDef *selected = nullptr;
            for (uint32_t i = 0; i < material->textureCount; ++i)
            {
                const auto &binding = material->textureTable[i];
                if (binding.semantic == IW4MS::TS_COLOR_MAP)
                {
                    ++colorMapBindings;
                    if (!binding.u.image)
                        ++colorMapBindingsWithoutImage;
                }
                if (binding.semantic == IW4MS::TS_COLOR_MAP && binding.u.image)
                {
                    selected = &binding;
                    break;
                }
                if (!selected && binding.semantic == IW4MS::TS_2D && binding.u.image)
                    selected = &binding;
            }
            if (!selected || !selected->u.image)
                return 0xFFFFFFFFu;
            const IW4MS::GfxImage *image = selected->u.image;
            auto hasPayload = [](const IW4MS::GfxImage *candidate)
            {
                return candidate && candidate->texture.loadDef
                    && candidate->texture.loadDef->resourceSize > 0;
            };
            if (!hasPayload(image) && image->name)
            {
                for (Zone *zone : { candidateZones.patch.get(), candidateZones.codePost.get(),
                        candidateZones.localizedCodePost.get(), candidateZones.localizedCommon.get(),
                        candidateZones.common.get(), candidateZones.patchCodePre.get(), candidateZones.codePre.get() })
                {
                    if (!zone)
                        continue;
                    auto *imageAsset = zone->m_pools.GetAsset<IW4MS::AssetImage>(image->name);
                    if (imageAsset && imageAsset->Asset())
                    {
                        ++dependencyImagesFound;
                        if (hasPayload(imageAsset->Asset()))
                        {
                            ++dependencyImagesWithPayload;
                            image = imageAsset->Asset();
                            break;
                        }
                    }
                }
            }
            if (colorMapImagesInspected++ < 3)
                Com_Printf(CON_CHANNEL_SYSTEM,
                    "IW4MS material image sample '%s': mapType=%u dimensions=%ux%u image=%p loadDef=%p levelCount=%d format=%d resourceSize=%d data=%p.\n",
                    image->name ? image->name : "<unnamed>", static_cast<unsigned>(image->mapType), image->width,
                    image->height, static_cast<const void *>(image), static_cast<const void *>(image->texture.loadDef),
                    image->texture.loadDef ? static_cast<int>(image->texture.loadDef->levelCount) : -1,
                    image->texture.loadDef ? image->texture.loadDef->format : -1,
                    image->texture.loadDef ? image->texture.loadDef->resourceSize : -1,
                    image->texture.loadDef ? static_cast<const void *>(image->texture.loadDef->data) : nullptr);
            samplerState = PackSamplerState(selected->samplerState);
            if (const auto existing = renderTextureIndices.find(image); existing != renderTextureIndices.end())
                return existing->second;
            // External zone references can carry only a name. The IWI reader
            // resolves their dimensions and format from the retail archive.
            const bool namedExternal = image->mapType == IW4MS::MAPTYPE_NONE
                && !hasPayload(image) && image->name && *image->name;
            if ((!namedExternal && (image->mapType != IW4MS::MAPTYPE_2D || !image->width || !image->height))
                || image->width > 16384 || image->height > 16384)
            {
                if (image->mapType != IW4MS::MAPTYPE_2D) ++colorMapImagesNon2D;
                if (!image->width || !image->height) ++colorMapImagesInvalidDimensions;
                if (image->width > 16384 || image->height > 16384) ++colorMapImagesOversized;
                return 0xFFFFFFFFu;
            }
            const IW4MS::GfxImageLoadDef *loadDef = image->texture.loadDef;
            const uint32_t resourceSize = loadDef && loadDef->resourceSize > 0
                ? static_cast<uint32_t>(loadDef->resourceSize) : 0;
            const uint32_t mipCount = loadDef && loadDef->levelCount > 0
                ? static_cast<uint8_t>(loadDef->levelCount) : 1;
            constexpr size_t maxTextureBytes = 256u * 1024u * 1024u;
            if (mipCount > 16 || (resourceSize && (!loadDef
                    || resourceSize > maxTextureBytes - (std::min)(copiedTextureBytes, maxTextureBytes))))
            {
                ++colorMapImagesInvalidData;
                return 0xFFFFFFFFu;
            }
            IW4OatRenderTexture texture{};
            texture.name = image->name ? image->name : "<unnamed IW4 image>";
            texture.width = image->width;
            texture.height = image->height;
            texture.mipCount = mipCount;
            texture.format = loadDef ? loadDef->format : 0;
            texture.mapType = namedExternal ? IW4MS::MAPTYPE_2D : image->mapType;
            if (resourceSize && loadDef)
            {
                texture.data.assign(reinterpret_cast<const uint8_t *>(loadDef->data),
                    reinterpret_cast<const uint8_t *>(loadDef->data) + resourceSize);
            }
            const uint32_t textureIndex = static_cast<uint32_t>(renderTextures.size());
            renderTextureIndices.emplace(image, textureIndex);
            renderTextures.push_back(std::move(texture));
            copiedTextureBytes += resourceSize;
            return textureIndex;
        };
        auto findWorldImageTexture = [&](const IW4MS::GfxImage *sourceImage) -> uint32_t
        {
            if (!sourceImage)
                return 0xFFFFFFFFu;
            const IW4MS::GfxImage *image = sourceImage;
            auto hasPayload = [](const IW4MS::GfxImage *candidate)
            {
                return candidate && candidate->texture.loadDef
                    && candidate->texture.loadDef->resourceSize > 0;
            };
            if (!hasPayload(image) && image->name)
            {
                for (Zone *zone : { candidateZones.patch.get(), candidateZones.codePost.get(),
                        candidateZones.localizedCodePost.get(), candidateZones.localizedCommon.get(),
                        candidateZones.common.get(), candidateZones.patchCodePre.get(), candidateZones.codePre.get() })
                {
                    if (!zone)
                        continue;
                    auto *imageAsset = zone->m_pools.GetAsset<IW4MS::AssetImage>(image->name);
                    if (imageAsset && imageAsset->Asset() && hasPayload(imageAsset->Asset()))
                    {
                        image = imageAsset->Asset();
                        break;
                    }
                }
            }
            if (const auto existing = renderTextureIndices.find(image); existing != renderTextureIndices.end())
                return existing->second;
            if (image->width > 16384 || image->height > 16384
                || ((!image->width || !image->height) && (hasPayload(image) || !image->name)))
                return 0xFFFFFFFFu;
            const IW4MS::GfxImageLoadDef *loadDef = image->texture.loadDef;
            const uint32_t resourceSize = loadDef && loadDef->resourceSize > 0
                ? static_cast<uint32_t>(loadDef->resourceSize) : 0;
            uint32_t mipCount = loadDef && loadDef->levelCount > 0
                ? static_cast<uint8_t>(loadDef->levelCount) : 1;
            if (resourceSize && image->mapType == IW4MS::MAPTYPE_CUBE)
            {
                constexpr int noMipmaps = 2; // IW4 IMG_FLAG_NOMIPMAPS
                mipCount = 1;
                if (!(loadDef->flags & noMipmaps))
                    for (uint32_t dimension = image->width; dimension > 1; dimension >>= 1) ++mipCount;
            }
            constexpr size_t maxTextureBytes = 256u * 1024u * 1024u;
            if (mipCount > 16 || (resourceSize && resourceSize > maxTextureBytes
                    - (std::min)(copiedTextureBytes, maxTextureBytes)))
                return 0xFFFFFFFFu;
            IW4OatRenderTexture texture{};
            texture.name = image->name ? image->name : "<unnamed IW4 world image>";
            texture.width = image->width;
            texture.height = image->height;
            texture.mipCount = mipCount;
            texture.format = loadDef ? loadDef->format : 0;
            texture.mapType = image->mapType;
            if (resourceSize && loadDef)
            {
                texture.data.assign(reinterpret_cast<const uint8_t *>(loadDef->data),
                    reinterpret_cast<const uint8_t *>(loadDef->data) + resourceSize);
            }
            const uint32_t textureIndex = static_cast<uint32_t>(renderTextures.size());
            renderTextureIndices.emplace(image, textureIndex);
            renderTextures.push_back(std::move(texture));
            copiedTextureBytes += resourceSize;
            return textureIndex;
        };
        IW4OatRenderEnvironment candidateEnvironment{};
        std::vector<uint32_t> reflectionTextures;
        if (world.draw.reflectionProbes && world.draw.reflectionProbeCount <= 256)
        {
            reflectionTextures.reserve(world.draw.reflectionProbeCount);
            for (unsigned i = 0; i < world.draw.reflectionProbeCount; ++i)
                reflectionTextures.push_back(findWorldImageTexture(world.draw.reflectionProbes[i]));
        }
        std::unordered_map<const IW4MS::Material *, uint32_t> worldMaterialIndices;
        auto findWorldMaterial = [&](const IW4MS::Material *material)
        {
            if (!material || !material->textureTable) return UINT32_MAX;
            if (const auto existing = worldMaterialIndices.find(material); existing != worldMaterialIndices.end())
                return existing->second;
            constexpr uint32_t normalMap = IW4MS::Common::R_HashString("normalMap");
            constexpr uint32_t detailMap = IW4MS::Common::R_HashString("detailMap");
            constexpr uint32_t specularMap = IW4MS::Common::R_HashString("specularMap");
            constexpr uint32_t detailScale = IW4MS::Common::R_HashString("detailScale");
            constexpr uint32_t envMapParms = IW4MS::Common::R_HashString("envMapParms");
            IW4OatWorldMaterial translated;
            for (unsigned i = 0; i < material->textureCount; ++i)
            {
                const auto &binding = material->textureTable[i];
                if (!binding.u.image || binding.semantic == IW4MS::TS_WATER_MAP) continue;
                if (binding.nameHash == normalMap)
                {
                    translated.normalTexture = findWorldImageTexture(binding.u.image);
                    translated.normalSampler = PackSamplerState(binding.samplerState);
                }
                else if (binding.nameHash == detailMap)
                {
                    translated.detailTexture = findWorldImageTexture(binding.u.image);
                    translated.detailSampler = PackSamplerState(binding.samplerState);
                    translated.detailIsNormalMap = binding.semantic == IW4MS::TS_NORMAL_MAP;
                }
                else if (binding.nameHash == specularMap)
                {
                    translated.specularTexture = findWorldImageTexture(binding.u.image);
                    translated.specularSampler = PackSamplerState(binding.samplerState);
                }
            }
            for (unsigned i = 0; material->constantTable && i < material->constantCount; ++i)
            {
                const auto &constant = material->constantTable[i];
                if (constant.nameHash == detailScale) std::copy_n(constant.literal.v, 2, translated.detailScale);
                if (constant.nameHash == envMapParms) std::copy_n(constant.literal.v, 4, translated.envMapParms);
            }
            const auto index = static_cast<uint32_t>(candidateEnvironment.worldMaterials.size());
            candidateEnvironment.worldMaterials.push_back(translated);
            worldMaterialIndices.emplace(material, index);
            return index;
        };
        const auto *comWorldInfo = candidateZones.map->m_pools.GetAsset<IW4MS::AssetComWorld>(resolvedName);
        const auto *comWorld = comWorldInfo ? comWorldInfo->Asset() : nullptr;
        if (comWorld && comWorld->primaryLights)
        {
            // GfxSurface stores an 8-bit primary-light index. ComWorld indices
            // 1 through lastSunPrimaryLightIndex identify directional lights.
            const auto lightCount = std::min({comWorld->primaryLightCount,
                std::min(world.lastSunPrimaryLightIndex, 255u) + 1u, 256u});
            candidateEnvironment.sunLights.resize(lightCount);
            for (unsigned i = 1; i < lightCount; ++i)
            {
                const auto &source = comWorld->primaryLights[i];
                auto &light = candidateEnvironment.sunLights[i];
                float directionLengthSquared = 0.0f;
                light.valid = true;
                for (unsigned axis = 0; axis < 3; ++axis)
                {
                    light.direction[axis] = source.dir[axis];
                    light.color[axis] = source.color[axis];
                    directionLengthSquared += source.dir[axis] * source.dir[axis];
                    light.valid &= std::isfinite(source.dir[axis]) && std::isfinite(source.color[axis]);
                }
                light.valid &= directionLengthSquared > 0.0f && std::isfinite(directionLengthSquared);
            }
        }
        if (world.skyCount >= 0 && world.skyCount <= 4096 && (!world.skyCount || world.skies))
        {
            candidateEnvironment.skies.reserve(static_cast<size_t>(world.skyCount));
            for (int skyIndex = 0; skyIndex < world.skyCount; ++skyIndex)
            {
                const IW4MS::GfxSky &sourceSky = world.skies[skyIndex];
                IW4OatSky sky{};
                sky.sourceSkyIndex = static_cast<uint32_t>(skyIndex);
                sky.imageTextureIndex = findWorldImageTexture(sourceSky.skyImage);
                if (sourceSky.skyStartSurfs && sourceSky.skySurfCount > 0
                    && sourceSky.skySurfCount <= static_cast<int>(world.surfaceCount))
                {
                    sky.sourceSurfaceIndices.reserve(static_cast<size_t>(sourceSky.skySurfCount));
                    for (int i = 0; i < sourceSky.skySurfCount; ++i)
                    {
                        const int surfaceIndex = sourceSky.skyStartSurfs[i];
                        if (surfaceIndex >= 0 && static_cast<uint32_t>(surfaceIndex) < world.surfaceCount)
                            sky.sourceSurfaceIndices.push_back(static_cast<uint32_t>(surfaceIndex));
                    }
                }
                candidateEnvironment.skies.push_back(sky);
            }
        }
        uint32_t texturedRenderSurfaceCount = 0;
        uint32_t skippedRenderSurfaceCount = 0;
        uint32_t depthOrShadowOnlySurfaces = 0;
        for (uint32_t surfaceIndex = 0; surfaceIndex < world.surfaceCount; ++surfaceIndex)
        {
            const IW4MS::GfxSurface &surface = world.dpvs.surfaces[surfaceIndex];
            const uint64_t indexCount = static_cast<uint64_t>(surface.tris.triCount) * 3;
            const uint64_t firstIndex = surface.tris.baseIndex;
            const uint64_t firstVertex = surface.tris.firstVertex;
            const uint64_t vertexCount = surface.tris.vertexCount;
            if (!indexCount || !vertexCount || firstIndex + indexCount > world.draw.indexCount
                || firstVertex + vertexCount > world.draw.vertexCount)
            {
                ++skippedRenderSurfaceCount;
                continue;
            }
            const size_t outputStart = renderIndices.size();
            bool valid = true;
            for (uint64_t indexOffset = 0; indexOffset < indexCount; ++indexOffset)
            {
                const uint16_t localIndex = world.draw.indices[firstIndex + indexOffset];
                if (localIndex >= vertexCount)
                {
                    valid = false;
                    break;
                }
                renderIndices.push_back(static_cast<uint32_t>(firstVertex + localIndex));
            }
            if (!valid)
            {
                renderIndices.resize(outputStart);
                ++skippedRenderSurfaceCount;
                continue;
            }
            IW4OatRenderSurface renderSurface{};
            renderSurface.firstIndex = static_cast<uint32_t>(outputStart);
            renderSurface.indexCount = static_cast<uint32_t>(indexCount);
            renderSurface.sourceSurfaceIndex = surfaceIndex;
            renderSurface.textureIndex = findColorTexture(surface.material, renderSurface.samplerState);
            // Preserve the original IW4 D3D state instead of inventing a T4
            // state with its color-write bits unset. The two engines use the
            // same serialized bit positions for the common fixed-function
            // states consumed by the transitional preview renderer.
            SetDiffuseState(surface.material, renderSurface);
            SetPassMetadata(surface.material, renderSurface);
            depthOrShadowOnlySurfaces += renderSurface.shadowOnly;
            for (const auto &sky : candidateEnvironment.skies)
                if (std::find(sky.sourceSurfaceIndices.begin(), sky.sourceSurfaceIndices.end(), surfaceIndex) != sky.sourceSurfaceIndices.end())
                    renderSurface.textureIndex = sky.imageTextureIndex;
            if (renderSurface.textureIndex != 0xFFFFFFFFu)
                ++texturedRenderSurfaceCount;
            else
                ++unresolvedRenderTextureSurfaceCount;
            renderSurfaces.push_back(renderSurface);

            IW4OatLightingSurface lighting{};
            lighting.sourceSurfaceIndex = surfaceIndex;
            const int lightmapIndex = static_cast<unsigned char>(surface.laf.fields.lightmapIndex);
            if (lightmapIndex >= 0 && lightmapIndex < world.draw.lightmapCount
                && world.draw.lightmaps)
            {
                lighting.lightmapIndex = static_cast<uint8_t>(lightmapIndex);
                const IW4MS::GfxLightmapArray &lightmap = world.draw.lightmaps[lightmapIndex];
                lighting.primaryTextureIndex = findWorldImageTexture(lightmap.primary);
                lighting.secondaryTextureIndex = findWorldImageTexture(lightmap.secondary);
                const auto lightIndex = static_cast<uint8_t>(surface.laf.fields.primaryLightIndex);
                if (lightIndex < candidateEnvironment.sunLights.size() && candidateEnvironment.sunLights[lightIndex].valid
                    && SetLightmappedState(surface.material, IW4MS::TECHNIQUE_LIT_SUN, lighting))
                {
                    lighting.primaryLightIndex = lightIndex;
                    lighting.usesLightmap = true;
                }
                else
                    lighting.usesLightmap = SetLightmappedState(surface.material, IW4MS::TECHNIQUE_LIT, lighting);
                if (lighting.usesLightmap)
                {
                    lighting.materialIndex = findWorldMaterial(surface.material);
                    const auto probe = static_cast<uint8_t>(surface.laf.fields.reflectionProbeIndex);
                    if (probe < reflectionTextures.size())
                        lighting.reflectionTextureIndex = reflectionTextures[probe];
                }
            }
            candidateEnvironment.lightingSurfaces.push_back(lighting);
        }
        if (renderSurfaces.empty())
        {
            error = "IW4MS GfxWorld contains no surfaces with validated triangle geometry";
            return false;
        }

        // Bake the retail placement transforms into the transitional world
        // stream. These are rigid environment models and use the same indexed
        // geometry and color texture contract as BSP submissions.
        const size_t bspSurfaceCount = renderSurfaces.size();
        uint32_t modelPlacementCount = 0;
        uint32_t modelLightGridCount = 0;
        uint32_t modelGroundLitCount = 0;
        uint32_t modelBoundsCheckedCount = 0;
        uint32_t modelBoundsMismatchCount = 0;
        size_t modelLitSurfaceCount = 0;
        size_t modelTexturedSurfaceCount = 0;
        if (world.dpvs.smodelDrawInsts && world.dpvs.smodelCount <= 1024u * 1024u)
        {
            for (uint32_t i = 0; i < world.dpvs.smodelCount; ++i)
            {
                const auto &instance = world.dpvs.smodelDrawInsts[i];
                const auto &placement = instance.placement;
                const auto *model = instance.model;
                if (!model || !model->materialHandles || !std::isfinite(placement.scale) || placement.scale <= 0.0f)
                    continue;
                bool finitePlacement = true;
                for (int axis = 0; axis < 3; ++axis)
                {
                    finitePlacement &= std::isfinite(placement.origin[axis]);
                    for (const float component : placement.axis[axis])
                        finitePlacement &= std::isfinite(component);
                }
                if (!finitePlacement)
                    continue;
                const IW4MS::XModelLodInfo *lod = nullptr;
                const IW4MS::XSurface *surfaces = nullptr;
                for (unsigned lodIndex = 0; lodIndex < std::min<unsigned>(model->numLods, 4); ++lodIndex)
                {
                    const auto &candidate = model->lodInfo[lodIndex];
                    if (candidate.numsurfs == 0 || candidate.surfIndex + candidate.numsurfs > model->numsurfs)
                        continue;
                    surfaces = candidate.surfs;
                    if (!surfaces && candidate.modelSurfs && candidate.modelSurfs->numsurfs >= candidate.numsurfs)
                        surfaces = candidate.modelSurfs->surfs;
                    if (surfaces)
                    {
                        lod = &candidate;
                        break;
                    }
                }
                if (!lod)
                    continue;
                const auto *sourceInstance = world.dpvs.smodelInsts ? &world.dpvs.smodelInsts[i] : nullptr;
                ModelLighting lighting{};
                const bool hasLighting = SampleModelLighting(world.lightGrid,
                    sourceInstance ? sourceInstance->lightingOrigin : nullptr, instance.groundLighting, lighting);
                bool fitsSourceBounds = true;
                bool hasLitSurface = false;
                const size_t initialSurfaceCount = renderSurfaces.size();
                for (unsigned s = 0; s < lod->numsurfs; ++s)
                {
                    const auto &surface = surfaces[s];
                    const uint32_t indexCount = static_cast<uint32_t>(surface.triCount) * 3;
                    if (!surface.vertCount || !indexCount || !surface.verts0 || !surface.triIndices
                        || renderVertices.size() > UINT32_MAX - surface.vertCount
                        || renderIndices.size() > UINT32_MAX - indexCount)
                        continue;
                    bool valid = true;
                    for (unsigned t = 0; t < surface.triCount && valid; ++t)
                        for (const uint16_t index : surface.triIndices[t].i)
                            valid &= index < surface.vertCount;
                    if (!valid)
                        continue;

                    const auto *material = model->materialHandles[lod->surfIndex + s];
                    const bool usesLighting = hasLighting && ModelMaterialUsesLighting(material, instance.groundLighting.packed != 0);
                    const uint32_t firstVertex = static_cast<uint32_t>(renderVertices.size());
                    const uint32_t firstIndex = static_cast<uint32_t>(renderIndices.size());
                    for (unsigned v = 0; v < surface.vertCount; ++v)
                    {
                        const auto &source = surface.verts0[v];
                        IW4OatRenderVertex target{};
                        float normal[3];
                        IW4MS::Common::Vec3UnpackUnitVec(source.normal, normal);
                        IW4MS::Common::Vec2UnpackTexCoords(source.texCoord, target.texCoord);
                        float worldNormal[3];
                        for (int axis = 0; axis < 3; ++axis)
                        {
                            target.xyz[axis] = placement.origin[axis] + placement.scale
                                * (source.xyz.x * placement.axis[0][axis]
                                    + source.xyz.y * placement.axis[1][axis]
                                    + source.xyz.z * placement.axis[2][axis]);
                            worldNormal[axis] = normal[0] * placement.axis[0][axis]
                                + normal[1] * placement.axis[1][axis] + normal[2] * placement.axis[2][axis];
                            if (!std::isfinite(target.xyz[axis]) || !std::isfinite(worldNormal[axis]))
                            {
                                valid = false;
                                break;
                            }
                            target.normal[axis] = worldNormal[axis];
                            if (sourceInstance && std::abs(target.xyz[axis] - sourceInstance->bounds.midPoint.v[axis])
                                    > sourceInstance->bounds.halfSize.v[axis] + 1.0f)
                                fitsSourceBounds = false;
                        }
                        if (!valid || !std::isfinite(target.texCoord[0]) || !std::isfinite(target.texCoord[1]))
                        {
                            valid = false;
                            break;
                        }
                        target.color = PackModelVertexColor(source.color, worldNormal, usesLighting ? &lighting : nullptr);
                        renderVertices.push_back(target);
                    }
                    if (!valid)
                    {
                        renderVertices.resize(firstVertex);
                        continue;
                    }
                    for (unsigned t = 0; t < surface.triCount; ++t)
                        for (const uint16_t index : surface.triIndices[t].i)
                            renderIndices.push_back(firstVertex + index);

                    IW4OatRenderSurface output{};
                    output.firstIndex = firstIndex;
                    output.indexCount = indexCount;
                    output.sourceSurfaceIndex = UINT32_MAX;
                    output.textureIndex = findColorTexture(material, output.samplerState);
                    output.usesVertexLighting = usesLighting;
                    SetDiffuseState(material, output);
                    SetPassMetadata(material, output, (instance.flags & 1) == 0);
                    depthOrShadowOnlySurfaces += output.shadowOnly;
                    renderSurfaces.push_back(output);
                    modelLitSurfaceCount += usesLighting;
                    modelTexturedSurfaceCount += output.textureIndex != UINT32_MAX;
                    hasLitSurface |= usesLighting;
                }
                if (renderSurfaces.size() != initialSurfaceCount)
                {
                    ++modelPlacementCount;
                    modelLightGridCount += hasLitSurface && !instance.groundLighting.packed;
                    modelGroundLitCount += hasLitSurface && instance.groundLighting.packed;
                    modelBoundsCheckedCount += sourceInstance != nullptr;
                    modelBoundsMismatchCount += sourceInstance && !fitsSourceBounds;
                }
            }
        }
        Com_Printf(CON_CHANNEL_SYSTEM, "IW4 retained %u depth/shadow-only surfaces outside scene color.\n", depthOrShadowOnlySurfaces);
        Com_Printf(CON_CHANNEL_SYSTEM,
            "IW4MS static model stream: %u/%u placements, %zu surfaces (%zu textured, %zu with authored vertex lighting). "
            "Lighting reaches %u light-grid and %u ground-lit placements. Geometry fits %u/%u authored placement bounds.\n",
            modelPlacementCount, world.dpvs.smodelCount, renderSurfaces.size() - bspSurfaceCount,
            modelTexturedSurfaceCount, modelLitSurfaceCount, modelLightGridCount, modelGroundLitCount,
            modelBoundsCheckedCount - modelBoundsMismatchCount, modelBoundsCheckedCount);

        candidateView.zone = candidateZones.map.get();
        candidateView.assetRegistry = &candidateZones.map->m_pools;
        candidateView.world = worldInfo->Asset();
        candidateView.clipMap = clipInfo->Asset();
        candidateView.mapEnts = mapEntsInfo->Asset();
        candidateView.worldAssetName = resolvedName;
        candidateView.clipMapAssetName = resolvedName;
        candidateView.mapEntsAssetName = resolvedName;
        candidateView.vertexCount = world.draw.vertexCount;
        candidateView.indexCount = world.draw.indexCount;
        candidateView.surfaceCount = world.surfaceCount;
        candidateView.entityStringSize = mapEnts.entityString && mapEnts.numEntityChars > 0
            ? static_cast<uint32_t>(mapEnts.numEntityChars) : 0;
        candidateView.iw3TdmEntityText = std::move(iw3TdmEntityText);
        candidateView.spawnPoints = std::move(spawnPoints);
        candidateView.renderVertices = std::move(renderVertices);
        candidateView.renderIndices = std::move(renderIndices);
        candidateView.renderSurfaces = std::move(renderSurfaces);
        candidateView.renderTextures = std::move(renderTextures);
        candidateView.skippedRenderSurfaceCount = skippedRenderSurfaceCount;
        candidateView.unresolvedRenderTextureSurfaceCount = unresolvedRenderTextureSurfaceCount;
        candidateView.collisionCounts = {
            static_cast<uint32_t>(clipMap.planeCount), clipMap.numStaticModels, clipMap.numMaterials,
            clipMap.numBrushSides, clipMap.numBrushEdges, clipMap.numNodes, clipMap.numLeafs,
            clipMap.leafbrushNodesCount, clipMap.numLeafBrushes, clipMap.numLeafSurfaces,
            clipMap.vertCount, static_cast<uint32_t>(clipMap.triCount),
            static_cast<uint32_t>(clipMap.borderCount), static_cast<uint32_t>(clipMap.partitionCount),
            static_cast<uint32_t>(clipMap.aabbTreeCount), clipMap.numSubModels, clipMap.numBrushes,
            clipMap.smodelNodeCount, { clipMap.dynEntCount[0], clipMap.dynEntCount[1] }
        };
        candidateView.assetCount = candidateZones.map->m_pools.GetTotalAssetCount();

        DB_IW4OatShutdown();
        s_zones = std::move(candidateZones);
        ++s_iw4XAnimEpoch;
        Com_Printf(CON_CHANNEL_SYSTEM, "IW4 minimap corners %u, sky %s.\n", candidateView.minimapCornerCount,
            !candidateEnvironment.skies.empty() && candidateEnvironment.skies.front().imageTextureIndex < candidateView.renderTextures.size()
                ? candidateView.renderTextures[candidateEnvironment.skies.front().imageTextureIndex].name.c_str() : "<missing>");
        s_mapView = std::move(candidateView);
        s_glassRuntimeOwner = nullptr;
        s_glassRuntimePieces.clear();
        s_renderEnvironment = std::move(candidateEnvironment);
        const size_t lightmappedSurfaces = std::count_if(s_renderEnvironment.lightingSurfaces.begin(),
            s_renderEnvironment.lightingSurfaces.end(), [](const IW4OatLightingSurface &surface)
            { return surface.lightmapIndex != 0xFF; });
        const size_t primaryLightmapImages = std::count_if(s_renderEnvironment.lightingSurfaces.begin(),
            s_renderEnvironment.lightingSurfaces.end(), [](const IW4OatLightingSurface &surface)
            { return surface.primaryTextureIndex != 0xFFFFFFFFu; });
        const size_t secondaryLightmapImages = std::count_if(s_renderEnvironment.lightingSurfaces.begin(),
            s_renderEnvironment.lightingSurfaces.end(), [](const IW4OatLightingSurface &surface)
            { return surface.secondaryTextureIndex != 0xFFFFFFFFu; });
        size_t skySurfaceReferences = 0;
        for (const IW4OatSky &sky : s_renderEnvironment.skies)
            skySurfaceReferences += sky.sourceSurfaceIndices.size();
        Com_Printf(CON_CHANNEL_SYSTEM,
            "IW4MS render environment: lightmapped surfaces=%zu/%zu (%zu primary, %zu secondary textures); skies=%zu referenced surfaces=%zu.\n",
            lightmappedSurfaces, s_renderEnvironment.lightingSurfaces.size(), primaryLightmapImages,
            secondaryLightmapImages, s_renderEnvironment.skies.size(), skySurfaceReferences);
        Com_Printf(CON_CHANNEL_SYSTEM,
            "IW4MS OAT zone '%s': %zu map assets; GfxWorld vertices=%u indices=%u surfaces=%u validated=%zu skipped=%u textured=%u images=%zu imageBytes=%zu materialMissing=%u textureTableMissing=%u colorBindings=%u colorImagesMissing=%u colorImagesNoData=%u colorNon2D=%u colorBadDims=%u colorOversized=%u colorBadData=%u dependencyImagesFound=%u dependencyImagesWithPayload=%u; ClipMap planes=%u nodes=%u leafs=%u brushes=%u brushSides=%u staticModels=%u triangles=%u; MapEnts bytes=%u.\n",
            s_mapView.worldAssetName.c_str(), s_mapView.assetCount, s_mapView.vertexCount,
            s_mapView.indexCount, s_mapView.surfaceCount, bspSurfaceCount,
            s_mapView.skippedRenderSurfaceCount, texturedRenderSurfaceCount,
            s_mapView.renderTextures.size(), copiedTextureBytes, surfacesWithoutMaterial, materialsWithoutTextureTable,
            colorMapBindings, colorMapBindingsWithoutImage, colorMapImagesWithoutLoadDef, colorMapImagesNon2D,
            colorMapImagesInvalidDimensions, colorMapImagesOversized, colorMapImagesInvalidData,
            dependencyImagesFound, dependencyImagesWithPayload, s_mapView.collisionCounts.planes,
            s_mapView.collisionCounts.nodes, s_mapView.collisionCounts.leafs,
            s_mapView.collisionCounts.brushes, s_mapView.collisionCounts.brushSides,
            s_mapView.collisionCounts.staticModels, s_mapView.collisionCounts.triangles,
            s_mapView.entityStringSize);
        return true;
    }
    catch (const std::exception &exception)
    {
        error = exception.what();
        return false;
    }
    catch (...)
    {
        error = "OpenAssetTools raised an unknown exception while loading the IW4MS fastfile";
        return false;
    }
}

const IW4OatMapView *DB_IW4OatGetMapView()
{
    return s_mapView.world ? &s_mapView : nullptr;
}

XModel *DB_IW4OatAcquireSkeletalXModel(const char *name, std::string &error)
{
    error.clear();
    if (!name || !*name || !DB_IsIW4CampaignSession())
    {
        error = "IW4 XModel requested without an active campaign map or model name";
        return nullptr;
    }
    const std::string cacheKey = std::to_string(s_iw4XAnimEpoch) + ':'
        + LowercaseIW4AssetName(name[0] == ',' ? name + 1 : name);
    const auto cached = IW4XModels().find(cacheKey);
    if (cached != IW4XModels().end())
        return &cached->second->model;

    const Zone *sourceZone = nullptr;
    const IW4MS::XModel *source = FindIW4XModel(name, &sourceZone);
    if (!source || !sourceZone)
    {
        error = std::string("IW4 XModel asset was not found for '") + name + "'";
        return nullptr;
    }
    try
    {
        auto converted = std::make_unique<OwnedIW4XModel>();
        if (!IW4ConvertModel(*source, *sourceZone, *converted, error))
        {
            error = std::string("IW4 XModel '") + name + "': " + error;
            return nullptr;
        }
        XModel *result = &converted->model;
        IW4XModels().emplace(cacheKey, std::move(converted));
        return result;
    }
    catch (const std::exception &exception)
    {
        error = std::string("converting IW4 XModel '") + name + "': " + exception.what();
    }
    return nullptr;
}

bool DB_IW4OatIsSkeletalXModel(const XModel *model)
{
    if (!model)
        return false;
    for (const auto &cached : IW4XModels())
        if (&cached.second->model == model)
            return true;
    return false;
}

bool DB_IW4OatPrepareSkeletalXModelMaterials(const XModel *model, std::string &error)
{
    error.clear();
    for (auto &cached : IW4XModels())
    {
        if (&cached.second->model != model)
            continue;
        return PrepareIW4XModelMaterials(*cached.second, error);
    }
    error = "model is not owned by the IW4 skeletal-XModel bridge";
    return false;
}

unsigned int DB_IW4OatAppendRuntimeMaterials(Material **materials,
    unsigned int count, unsigned int capacity)
{
    if (!materials || !DB_IsIW4WorldSession())
        return count;
    for (const auto &[name, owned] : IW4RuntimeMaterials())
    {
        (void)name;
        if (!owned)
            continue;
        if (count >= capacity)
        {
            Com_PrintError(CON_CHANNEL_GFX,
                "IW4 runtime material table exceeded the native sorted-material capacity (%u).\n",
                capacity);
            break;
        }
        materials[count++] = &owned->material;
    }
    return count;
}

XAnimParts *DB_IW4OatAcquireXAnim(const char *name, std::string &error)
{
    error.clear();
    if (!name || !*name || !DB_IsIW4CampaignSession())
    {
        error = "IW4 campaign animation requested without an active campaign map or name";
        return nullptr;
    }

    const std::string cacheKey = std::to_string(s_iw4XAnimEpoch) + ':'
        + LowercaseIW4AssetName(name);
    const auto cached = IW4XAnims().find(cacheKey);
    if (cached != IW4XAnims().end())
        return &cached->second->parts;

    const Zone *candidates[] = {
        s_zones.map.get(), s_zones.patchCodePre.get(), s_zones.codePre.get(),
        s_zones.codePost.get(), s_zones.localizedCodePost.get(), s_zones.localizedCommon.get(),
        s_zones.patch.get(), s_zones.common.get()
    };
    try
    {
        for (const Zone *zone : candidates)
        {
            const auto *info = zone ? zone->m_pools.GetAsset<IW4MS::AssetXAnim>(name) : nullptr;
            if (!info || info->IsReference() || !info->Asset())
                continue;
            const IW4MS::XAnimParts *source = info->Asset();
            if (!source->name || source->name[0] == ',')
                continue;
            const Zone *sourceZone = info->m_zone ? info->m_zone : zone;
            auto converted = std::make_unique<OwnedIW4XAnim>();
            if (!ConvertIW4XAnim(*source, *sourceZone, *converted, error))
            {
                error = std::string("IW4 animation '") + name + "': " + error;
                return nullptr;
            }
            XAnimParts *result = &converted->parts;
            IW4XAnims().emplace(cacheKey, std::move(converted));
            return result;
        }
        error = std::string("IW4 animation asset was not found for '") + name + "'";
        return nullptr;
    }
    catch (const std::exception &exception)
    {
        error = std::string("converting IW4 animation '") + name + "': " + exception.what();
    }
    return nullptr;
}

void DB_IW4OatClearRuntimeAssetCache()
{
    IW4SoundAliases().clear();
    IW4SoundFileReferences().clear();
    IW4SoundCurveReferences().clear();
    IW4SoundChannelMap().clear();
    IW4XAnims().clear();
    IW4XModels().clear();
}

bool DB_IW4OatHasSoundAlias(const char *name)
{
    return DB_IsIW4CampaignSession() && FindIW4SoundAlias(name) != nullptr;
}

snd_alias_list_t *DB_IW4OatAcquireSoundAlias(const char *name, std::string &error)
{
    error.clear();
    if (!name || !*name || !DB_IsIW4CampaignSession())
    {
        error = "IW4 sound alias requested without an active campaign map or alias name";
        return nullptr;
    }

    const char *normalizedName = name[0] == ',' ? name + 1 : name;
    const std::string cacheKey = std::to_string(s_iw4XAnimEpoch) + ':'
        + LowercaseIW4AssetName(normalizedName);
    const auto cached = IW4SoundAliases().find(cacheKey);
    if (cached != IW4SoundAliases().end())
        return &cached->second->list;

    const IW4MS::snd_alias_list_t *source = FindIW4SoundAlias(normalizedName);
    if (!source)
    {
        error = std::string("IW4 sound alias asset was not found for '") + normalizedName + "'";
        return nullptr;
    }

    try
    {
        auto converted = std::make_unique<OwnedIW4SoundAlias>();
        converted->cacheKey = cacheKey;
        if (!ConvertIW4SoundAlias(*source, *converted, error))
        {
            error = std::string("IW4 sound alias '") + normalizedName + "': " + error;
            return nullptr;
        }
        snd_alias_list_t *result = &converted->list;
        IW4SoundAliases().emplace(cacheKey, std::move(converted));
        Com_Printf(CON_CHANNEL_SOUND,
            "IW4 sound alias '%s' converted to the native CoD4 alias layout (%d entries).\n",
            normalizedName, result->count);
        return result;
    }
    catch (const std::exception &exception)
    {
        error = std::string("converting IW4 sound alias '") + normalizedName + "': " + exception.what();
    }
    return nullptr;
}

bool DB_IW4OatGetGlassPieces(const char *name, std::vector<uint32_t> &pieceIndices, std::string &error)
{
    pieceIndices.clear();
    if (!name || !*name)
    {
        error = "glass lookup requires a nonempty authored name";
        return false;
    }

    const IW4OatMapView *view = DB_IW4OatGetMapView();
    if (!view || !view->gameWorldSp)
    {
        error = "IW4 campaign GameWorldSp content is not active";
        return false;
    }

    const IW4MS::G_GlassData *glass = view->gameWorldSp->g_glassData;
    if (!glass)
    {
        error.clear();
        return true;
    }

    // IW4 glass state is replicated through a fixed 1024-piece table.
    // Reject malformed asset counts before walking OAT-owned arrays.
    constexpr uint32_t MaxGlassPieces = 1024;
    constexpr uint32_t MaxGlassNames = 65536;
    if (glass->pieceCount > MaxGlassPieces || glass->glassNameCount > MaxGlassNames
        || (glass->pieceCount && !glass->glassPieces)
        || (glass->glassNameCount && !glass->glassNames))
    {
        error = "IW4 GameWorldSp contains an invalid glass table extent";
        return false;
    }

    for (uint32_t nameIndex = 0; nameIndex < glass->glassNameCount; ++nameIndex)
    {
        const IW4MS::G_GlassName &entry = glass->glassNames[nameIndex];
        if (!entry.nameStr || entry.pieceCount > glass->pieceCount
            || (entry.pieceCount && !entry.pieceIndices))
        {
            error = "IW4 GameWorldSp contains an invalid named-glass entry";
            return false;
        }
        if (I_stricmp(entry.nameStr, name) != 0)
            continue;

        pieceIndices.reserve(entry.pieceCount);
        for (uint16_t piece = 0; piece < entry.pieceCount; ++piece)
        {
            const uint16_t index = entry.pieceIndices[piece];
            if (index >= glass->pieceCount)
            {
                pieceIndices.clear();
                error = "IW4 GameWorldSp named-glass entry references an invalid piece";
                return false;
            }
            pieceIndices.push_back(index);
        }
    }

    error.clear();
    return true;
}

bool DB_IW4OatGetGlassPieceCount(uint32_t &pieceCount, std::string &error)
{
    pieceCount = 0;
    if (!EnsureIW4GlassRuntime(error))
        return false;
    pieceCount = static_cast<uint32_t>(s_glassRuntimePieces.size());
    return true;
}

bool DB_IW4OatDestroyGlassPiece(uint32_t pieceIndex, int32_t atTime,
    const float direction[3], std::string &error)
{
    if (!direction || !EnsureIW4GlassRuntime(error))
        return false;
    const IW4OatMapView *view = DB_IW4OatGetMapView();
    const IW4MS::G_GlassData *glass = view->gameWorldSp->g_glassData;
    if (!glass || pieceIndex >= s_glassRuntimePieces.size())
    {
        error = "glass piece ID is outside the active GameWorldSp table";
        return false;
    }
    if (!glass->damageToDestroy)
    {
        error = "IW4 GameWorldSp has an invalid zero glass-destruction threshold";
        return false;
    }

    IW4GlassRuntimePiece &piece = s_glassRuntimePieces[pieceIndex];
    if (piece.damageTaken >= glass->damageToDestroy)
    {
        error.clear();
        return true;
    }
    float normalized[3]{};
    const float lengthSquared = direction[0] * direction[0]
        + direction[1] * direction[1] + direction[2] * direction[2];
    if (!std::isfinite(lengthSquared))
    {
        error = "glass destruction direction contains a non-finite value";
        return false;
    }
    if (lengthSquared > 1.0e-12f)
    {
        const float inverseLength = 1.0f / std::sqrt(lengthSquared);
        for (int axis = 0; axis < 3; ++axis)
        {
            normalized[axis] = direction[axis] * inverseLength;
            if (!std::isfinite(normalized[axis]))
            {
                error = "glass destruction direction could not be normalized";
                return false;
            }
        }
        piece.impactDir = DirToByte(normalized);
    }
    else
        piece.impactDir = 0xFF;

    piece.damageTaken = glass->damageToDestroy;
    piece.lastStateChangeTime = atTime;
    piece.impactPos[0] = 0;
    piece.impactPos[1] = 0;
    std::copy(std::begin(normalized), std::end(normalized), std::begin(piece.scriptDirection));
    SyncIW4GlassRuntimeToAsset();
    error.clear();
    return true;
}

bool DB_IW4OatIsGlassPieceDestroyed(uint32_t pieceIndex, bool &destroyed, std::string &error)
{
    destroyed = false;
    if (!EnsureIW4GlassRuntime(error))
        return false;
    const IW4OatMapView *view = DB_IW4OatGetMapView();
    const IW4MS::G_GlassData *glass = view->gameWorldSp->g_glassData;
    if (!glass || pieceIndex >= s_glassRuntimePieces.size())
    {
        error = "glass piece ID is outside the active GameWorldSp table";
        return false;
    }
    destroyed = glass->damageToDestroy != 0
        && s_glassRuntimePieces[pieceIndex].damageTaken >= glass->damageToDestroy;
    error.clear();
    return true;
}

bool DB_IW4OatCaptureGlassRuntime(std::vector<uint8_t> &state, std::string &error)
{
    if (!EnsureIW4GlassRuntime(error))
        return false;
    state.clear();
    constexpr uint8_t magic[] = { 'J', 'S', 'G', 'S' };
    state.insert(state.end(), std::begin(magic), std::end(magic));
    const uint16_t version = 1;
    const uint16_t pointerBits = sizeof(void *) * 8;
    const uint32_t count = static_cast<uint32_t>(s_glassRuntimePieces.size());
    auto write = [&](const auto &value)
    {
        const auto *first = reinterpret_cast<const uint8_t *>(&value);
        state.insert(state.end(), first, first + sizeof(value));
    };
    write(version);
    write(pointerBits);
    write(count);
    for (const IW4GlassRuntimePiece &piece : s_glassRuntimePieces)
    {
        write(piece.damageTaken);
        write(piece.collapseTime);
        write(piece.lastStateChangeTime);
        write(piece.impactDir);
        write(piece.impactPos);
        write(piece.scriptDirection);
    }
    error.clear();
    return true;
}

bool DB_IW4OatRestoreGlassRuntime(std::span<const uint8_t> state, std::string &error)
{
    if (!EnsureIW4GlassRuntime(error))
        return false;
    if (state.size() < 12 || std::memcmp(state.data(), "JSGS", 4) != 0)
    {
        error = "IW4 glass checkpoint section has an invalid header";
        return false;
    }
    size_t cursor = 4;
    auto read = [&](auto &value)
    {
        if (sizeof(value) > state.size() - cursor)
            return false;
        std::memcpy(&value, state.data() + cursor, sizeof(value));
        cursor += sizeof(value);
        return true;
    };
    uint16_t version = 0, pointerBits = 0;
    uint32_t count = 0;
    if (!read(version) || version != 1 || !read(pointerBits) || pointerBits != sizeof(void *) * 8
        || !read(count) || count != s_glassRuntimePieces.size())
    {
        error = "IW4 glass checkpoint layout does not match the active map";
        return false;
    }
    const size_t recordSize = sizeof(uint16_t) * 2 + sizeof(int32_t) + sizeof(uint8_t)
        + sizeof(uint8_t) * 2 + sizeof(float) * 3;
    if (count > 1024 || count > (state.size() - cursor) / recordSize
        || cursor + static_cast<size_t>(count) * recordSize != state.size())
    {
        error = "IW4 glass checkpoint table is truncated or has trailing bytes";
        return false;
    }

    std::vector<IW4GlassRuntimePiece> restored(count);
    for (IW4GlassRuntimePiece &piece : restored)
    {
        if (!read(piece.damageTaken) || !read(piece.collapseTime)
            || !read(piece.lastStateChangeTime) || !read(piece.impactDir)
            || !read(piece.impactPos) || !read(piece.scriptDirection)
            || !std::all_of(std::begin(piece.scriptDirection), std::end(piece.scriptDirection),
                [](float component) { return std::isfinite(component); }))
        {
            error = "IW4 glass checkpoint contains an invalid piece record";
            return false;
        }
    }
    s_glassRuntimePieces.swap(restored);
    SyncIW4GlassRuntimeToAsset();
    error.clear();
    return true;
}

bool DB_IW4OatWeaponHasThermalScope(const char *name, bool &hasThermalScope, std::string &error)
{
    hasThermalScope = false;
    if (!name || !*name)
    {
        error = "thermal-scope query requires a weapon name";
        return false;
    }

    if (!s_zones.map)
    {
        error = "IW4 weapon assets are not active";
        return false;
    }

    const Zone *sources[] = {
        s_zones.map.get(), s_zones.patchCodePre.get(), s_zones.codePre.get(),
        s_zones.codePost.get(), s_zones.localizedCodePost.get(), s_zones.localizedCommon.get(),
        s_zones.patch.get(), s_zones.common.get()
    };
    for (const Zone *zone : sources)
    {
        if (!zone)
            continue;
        for (const auto *assetInfo : zone->m_pools.PoolAssets<IW4MS::AssetWeapon>())
        {
            if (!assetInfo || !assetInfo->Asset() || assetInfo->IsReference())
                continue;

            const IW4MS::WeaponCompleteDef &weapon = *assetInfo->Asset();
            const bool matches = I_stricmp(assetInfo->m_name.c_str(), name) == 0
                || (weapon.szInternalName && I_stricmp(weapon.szInternalName, name) == 0);
            if (!matches)
                continue;
            if (!weapon.weapDef)
            {
                error = "IW4 weapon asset has no weapon definition";
                return false;
            }

            hasThermalScope = weapon.weapDef->thermalScope;
            error.clear();
            return true;
        }
    }

    error = std::string("IW4 weapon asset was not found for '") + name + "'";
    return false;
}

bool DB_IW4OatGetWeaponGameplayData(const char *name, IW4OatWeaponGameplayData &data, std::string &error)
{
    data = {};
    if (!name || !*name)
    {
        error = "IW4 weapon gameplay query requires a weapon name";
        return false;
    }
    if (!s_zones.map)
    {
        error = "IW4 weapon assets are not active";
        return false;
    }

    struct SourceZone
    {
        const Zone *zone;
        const char *label;
    };
    const SourceZone sources[] = {
        {s_zones.map.get(), "IW4 map fastfile"},
        {s_zones.patchCodePre.get(), "IW4 code pre patch fastfile"},
        {s_zones.codePre.get(), "IW4 code pre fastfile"},
        {s_zones.codePost.get(), "IW4 code post fastfile"},
        {s_zones.localizedCodePost.get(), "IW4 localized code post fastfile"},
        {s_zones.localizedCommon.get(), "IW4 localized common fastfile"},
        {s_zones.patch.get(), "IW4 campaign patch fastfile"},
        {s_zones.common.get(), "IW4 common fastfile"},
    };
    const auto copyName = [](const char *value) -> std::string
    {
        return value ? value : "";
    };

    for (const SourceZone &source : sources)
    {
        if (!source.zone)
            continue;
        for (const auto *assetInfo : source.zone->m_pools.PoolAssets<IW4MS::AssetWeapon>())
        {
            if (!assetInfo || !assetInfo->Asset() || assetInfo->IsReference())
                continue;
            const IW4MS::WeaponCompleteDef &weapon = *assetInfo->Asset();
            if (I_stricmp(assetInfo->m_name.c_str(), name)
                && (!weapon.szInternalName || I_stricmp(weapon.szInternalName, name)))
                continue;
            if (!weapon.weapDef)
            {
                error = std::string("IW4 weapon asset has no weapon definition: ") + name;
                return false;
            }

            const IW4MS::WeaponDef &definition = *weapon.weapDef;
            data.sourceZone = source.label;
            data.internalName = copyName(weapon.szInternalName);
            if (data.internalName.empty())
                data.internalName = assetInfo->m_name;
            data.displayName = copyName(weapon.szDisplayName);
            data.ammoName = copyName(definition.szAmmoName);
            data.clipName = copyName(definition.szClipName);
            data.sharedAmmoCapName = copyName(definition.szSharedAmmoCapName);
            data.altWeaponName = copyName(weapon.szAltWeaponName);
            data.weaponType = definition.weapType;
            data.weaponClass = definition.weapClass;
            data.penetrateType = definition.penetrateType;
            data.impactType = weapon.impactType;
            data.inventoryType = definition.inventoryType;
            data.fireType = definition.fireType;
            data.offhandClass = definition.offhandClass;
            data.stance = definition.stance;
            data.ammoCounterClip = definition.ammoCounterClip;
            data.playerAnimType = definition.playerAnimType;
            data.startAmmo = definition.iStartAmmo;
            data.maxAmmo = definition.iMaxAmmo;
            data.clipSize = weapon.iClipSize;
            data.shotCount = definition.shotCount;
            data.sharedAmmoCap = definition.iSharedAmmoCap;
            data.damage = definition.damage;
            data.playerDamage = definition.playerDamage;
            data.meleeDamage = definition.iMeleeDamage;
            data.damageType = definition.iDamageType;
            data.fireDelay = definition.iFireDelay;
            data.meleeDelay = definition.iMeleeDelay;
            data.meleeChargeDelay = definition.meleeChargeDelay;
            data.detonateDelay = definition.iDetonateDelay;
            data.rechamberTime = definition.iRechamberTime;
            data.rechamberBoltTime = definition.iRechamberBoltTime;
            data.holdFireTime = definition.iHoldFireTime;
            data.detonateTime = definition.iDetonateTime;
            data.meleeTime = definition.iMeleeTime;
            data.meleeChargeTime = definition.meleeChargeTime;
            data.fireTime = weapon.iFireTime;
            data.reloadTime = definition.iReloadTime;
            data.reloadEmptyTime = definition.iReloadEmptyTime;
            data.reloadAddTime = definition.iReloadAddTime;
            data.reloadStartTime = definition.iReloadStartTime;
            data.reloadStartAddTime = definition.iReloadStartAddTime;
            data.reloadEndTime = definition.iReloadEndTime;
            data.dropTime = definition.iDropTime;
            data.raiseTime = definition.iRaiseTime;
            data.altDropTime = definition.iAltDropTime;
            data.altRaiseTime = weapon.iAltRaiseTime;
            data.quickDropTime = definition.quickDropTime;
            data.quickRaiseTime = definition.quickRaiseTime;
            data.firstRaiseTime = weapon.iFirstRaiseTime;
            data.emptyRaiseTime = definition.iEmptyRaiseTime;
            data.emptyDropTime = definition.iEmptyDropTime;
            data.adsTransInTime = weapon.iAdsTransInTime;
            data.adsTransOutTime = weapon.iAdsTransOutTime;
            data.adsZoomFov = weapon.fAdsZoomFov;
            data.adsZoomInFrac = definition.fAdsZoomInFrac;
            data.adsZoomOutFrac = definition.fAdsZoomOutFrac;
            data.autoAimRange = definition.autoAimRange;
            data.aimAssistRange = definition.aimAssistRange;
            data.aimAssistRangeAds = definition.aimAssistRangeAds;
            data.aimPadding = definition.aimPadding;
            data.enemyCrosshairRange = definition.enemyCrosshairRange;
            data.moveSpeedScale = definition.moveSpeedScale;
            data.adsMoveSpeedScale = definition.adsMoveSpeedScale;
            data.sprintDurationScale = definition.sprintDurationScale;
            data.hipSpreadStandMin = definition.fHipSpreadStandMin;
            data.hipSpreadDuckedMin = definition.fHipSpreadDuckedMin;
            data.hipSpreadProneMin = definition.fHipSpreadProneMin;
            data.hipSpreadStandMax = definition.hipSpreadStandMax;
            data.hipSpreadDuckedMax = definition.hipSpreadDuckedMax;
            data.hipSpreadProneMax = definition.hipSpreadProneMax;
            data.hipSpreadDecayRate = definition.fHipSpreadDecayRate;
            data.hipSpreadFireAdd = definition.fHipSpreadFireAdd;
            data.hipSpreadTurnAdd = definition.fHipSpreadTurnAdd;
            data.hipSpreadMoveAdd = definition.fHipSpreadMoveAdd;
            data.adsSpread = definition.fAdsSpread;
            data.adsAimPitch = definition.fAdsAimPitch;
            data.adsCrosshairInFrac = definition.fAdsCrosshairInFrac;
            data.adsCrosshairOutFrac = definition.fAdsCrosshairOutFrac;
            data.minDamageRange = definition.fMinDamageRange;
            data.maxDamageRange = definition.fMaxDamageRange;
            data.minDamage = definition.minDamage;
            data.minPlayerDamage = definition.minPlayerDamage;
            if (definition.locationDamageMultipliers)
            {
                constexpr size_t iw4LocationDamageMultiplierCount = 20;
                data.locationDamageMultipliers.assign(definition.locationDamageMultipliers,
                    definition.locationDamageMultipliers + iw4LocationDamageMultiplierCount);
            }
            data.rifleBullet = definition.bRifleBullet;
            data.armorPiercing = definition.armorPiercing;
            data.boltAction = definition.bBoltAction;
            data.aimDownSight = definition.aimDownSight;
            data.rechamberWhileAds = definition.bRechamberWhileAds;
            data.noAdsWhenMagEmpty = definition.noAdsWhenMagEmpty;
            data.avoidDropCleanup = definition.avoidDropCleanup;
            data.cancelAutoHolsterWhenEmpty = definition.cancelAutoHolsterWhenEmpty;
            data.suppressAmmoReserveDisplay = definition.suppressAmmoReserveDisplay;
            data.enhanced = weapon.enhanced;
            data.noPartialReload = definition.bNoPartialReload;
            data.segmentedReload = definition.bSegmentedReload;
            data.blocksProne = definition.blocksProne;
            data.silenced = definition.silenced;
            if (weapon.szXAnims)
            {
                constexpr size_t iw4WeaponAnimationCount = 37;
                data.animationNames.reserve(iw4WeaponAnimationCount);
                for (size_t i = 0; i < iw4WeaponAnimationCount; ++i)
                    data.animationNames.emplace_back(copyName(weapon.szXAnims[i]));
            }
            // IW4 and IW3 WeaponDef have different layouts and model pointer
            // ownership. Copy the retail asset names while the IW4 zone owns
            // them so script queries never reinterpret a foreign WeaponDef as
            // the unified MP structure.
            constexpr size_t iw4WeaponModelCount = 16;
            if (definition.gunXModel)
            {
                data.viewModelNames.resize(iw4WeaponModelCount);
                for (size_t i = 0; i < iw4WeaponModelCount; ++i)
                {
                    const IW4MS::XModel *model = definition.gunXModel[i];
                    if (model && model->name)
                        data.viewModelNames[i] = model->name;
                }
            }
            if (definition.handXModel && definition.handXModel->name)
                data.handModelName = definition.handXModel->name;
            if (definition.worldModel)
            {
                data.worldModelNames.resize(iw4WeaponModelCount);
                for (size_t i = 0; i < iw4WeaponModelCount; ++i)
                {
                    const IW4MS::XModel *model = definition.worldModel[i];
                    if (model && model->name)
                        data.worldModelNames[i] = model->name;
                }
            }
            error.clear();
            return true;
        }
    }

    error = std::string("IW4 weapon asset was not found for '") + name + "'";
    return false;
}

bool DB_IW4OatGetVehiclePrecacheData(const char *name, IW4OatVehiclePrecacheData &data, std::string &error)
{
    data = {};
    IW4OatVehicleRuntimeData runtimeData;
    if (!DB_IW4OatGetVehicleRuntimeData(name, runtimeData, error))
        return false;

    data.sourceZone = std::move(runtimeData.sourceZone);
    data.name = std::move(runtimeData.name);
    data.turretWeaponName = std::move(runtimeData.turretWeaponName);
    return true;
}

bool DB_IW4OatGetVehicleRuntimeData(const char *name, IW4OatVehicleRuntimeData &data, std::string &error)
{
    data = {};
    if (!name || !*name)
    {
        error = "IW4 vehicle query requires a vehicle name";
        return false;
    }
    if (!s_zones.map)
    {
        error = "IW4 vehicle assets are not active";
        return false;
    }

    struct SourceZone
    {
        const Zone *zone;
        const char *label;
    };
    const SourceZone sources[] = {
        {s_zones.map.get(), "IW4 map fastfile"},
        {s_zones.patchCodePre.get(), "IW4 code pre patch fastfile"},
        {s_zones.codePre.get(), "IW4 code pre fastfile"},
        {s_zones.codePost.get(), "IW4 code post fastfile"},
        {s_zones.localizedCodePost.get(), "IW4 localized code post fastfile"},
        {s_zones.localizedCommon.get(), "IW4 localized common fastfile"},
        {s_zones.patch.get(), "IW4 campaign patch fastfile"},
        {s_zones.common.get(), "IW4 common fastfile"},
    };

    for (const SourceZone &source : sources)
    {
        if (!source.zone)
            continue;
        for (const auto *assetInfo : source.zone->m_pools.PoolAssets<IW4MS::AssetVehicle>())
        {
            if (!assetInfo || !assetInfo->Asset() || assetInfo->IsReference())
                continue;

            const IW4MS::VehicleDef &vehicle = *assetInfo->Asset();
            const bool matches = I_stricmp(assetInfo->m_name.c_str(), name) == 0
                || (vehicle.name && I_stricmp(vehicle.name, name) == 0);
            if (!matches)
                continue;

            data.sourceZone = source.label;
            data.name = vehicle.name ? vehicle.name : assetInfo->m_name;
            data.type = static_cast<int>(vehicle.type);
            data.quadBarrel = vehicle.quadBarrel;
            data.bulletDamage = vehicle.bulletDamage;
            data.armorPiercingDamage = vehicle.armorPiercingDamage;
            data.grenadeDamage = vehicle.grenadeDamage;
            data.projectileDamage = vehicle.projectileDamage;
            data.projectileSplashDamage = vehicle.projectileSplashDamage;
            data.heavyExplosiveDamage = vehicle.heavyExplosiveDamage;
            data.texScrollScale = vehicle.texScrollScale;
            data.topSpeed = vehicle.topSpeed;
            data.accel = vehicle.accel;
            data.rotRate = vehicle.rotRate;
            data.rotAccel = vehicle.rotAccel;
            data.maxBodyPitch = vehicle.maxBodyPitch;
            data.maxBodyRoll = vehicle.maxBodyRoll;
            data.collisionDamage = vehicle.collisionDamage;
            data.collisionSpeed = vehicle.collisionSpeed;
            data.suspensionTravel = vehicle.suspensionTravel;
            data.engineSndSpeed = vehicle.engineSndSpeed;
            data.turretHorizSpanLeft = vehicle.turretHorizSpanLeft;
            data.turretHorizSpanRight = vehicle.turretHorizSpanRight;
            data.turretVertSpanUp = vehicle.turretVertSpanUp;
            data.turretVertSpanDown = vehicle.turretVertSpanDown;
            data.turretRotRate = vehicle.turretRotRate;
            if (vehicle.turretWeaponName)
                data.turretWeaponName = vehicle.turretWeaponName;
            if (data.turretWeaponName.empty() && vehicle.turretWeapon
                && vehicle.turretWeapon->szInternalName)
                data.turretWeaponName = vehicle.turretWeapon->szInternalName;

            error.clear();
            return true;
        }
    }

    error = std::string("IW4 vehicle asset was not found for '") + name + "'";
    return false;
}

bool DB_IW4OatHasXModel(const char *name)
{
    if (!name || !*name || !s_zones.map)
        return false;

    const Zone *sources[] = {
        s_zones.map.get(),
        s_zones.patchCodePre.get(),
        s_zones.codePre.get(),
        s_zones.codePost.get(),
        s_zones.localizedCodePost.get(),
        s_zones.localizedCommon.get(),
        s_zones.patch.get(),
        s_zones.common.get(),
    };
    for (const Zone *zone : sources)
    {
        if (!zone)
            continue;
        for (const auto *assetInfo : zone->m_pools.PoolAssets<IW4MS::AssetXModel>())
        {
            if (!assetInfo || assetInfo->IsReference() || !assetInfo->Asset())
                continue;
            const IW4MS::XModel &model = *assetInfo->Asset();
            if (!I_stricmp(assetInfo->m_name.c_str(), name)
                || (model.name && !I_stricmp(model.name, name)))
                return true;
        }
    }
    return false;
}

bool DB_IW4OatGetTurretBarrelSpinSettings(const char *name,
    IW4OatTurretBarrelSpinSettings &settings, std::string &error)
{
    settings = {};
    if (!name || !*name)
    {
        error = "turret barrel-spin query requires a weapon name";
        return false;
    }
    if (!s_zones.map)
    {
        error = "IW4 weapon assets are not active";
        return false;
    }

    const Zone *sources[] = {
        s_zones.map.get(), s_zones.patchCodePre.get(), s_zones.codePre.get(),
        s_zones.codePost.get(), s_zones.localizedCodePost.get(), s_zones.localizedCommon.get(),
        s_zones.patch.get(), s_zones.common.get()
    };
    for (const Zone *zone : sources)
    {
        if (!zone)
            continue;
        for (const auto *assetInfo : zone->m_pools.PoolAssets<IW4MS::AssetWeapon>())
        {
            if (!assetInfo || !assetInfo->Asset() || assetInfo->IsReference())
                continue;
            const IW4MS::WeaponCompleteDef &weapon = *assetInfo->Asset();
            const bool matches = I_stricmp(assetInfo->m_name.c_str(), name) == 0
                || (weapon.szInternalName && I_stricmp(weapon.szInternalName, name) == 0);
            if (!matches)
                continue;
            if (!weapon.weapDef)
            {
                error = "IW4 weapon asset has no weapon definition";
                return false;
            }

            const IW4MS::WeaponDef &definition = *weapon.weapDef;
            settings.enabled = definition.turretBarrelSpinEnabled;
            settings.turnsPerSecond = definition.turretBarrelSpinSpeed;
            settings.upSeconds = definition.turretBarrelSpinUpTime;
            settings.downSeconds = definition.turretBarrelSpinDownTime;
            if (!std::isfinite(settings.turnsPerSecond) || !std::isfinite(settings.upSeconds)
                || !std::isfinite(settings.downSeconds) || settings.turnsPerSecond < 0.0f
                || settings.upSeconds < 0.0f || settings.downSeconds < 0.0f)
            {
                settings = {};
                error = "IW4 weapon has invalid turret barrel-spin settings";
                return false;
            }
            error.clear();
            return true;
        }
    }

    error = std::string("IW4 weapon asset was not found for '") + name + "'";
    return false;
}

bool DB_IW4OatGetPathNodeScriptString(uint16_t sourceString, const char **value)
{
    if (!value)
        return false;
    *value = nullptr;
    if (!s_mapView.gameWorldSp || !s_zones.map)
        return false;
    if (!sourceString)
        return true;

    const auto &strings = s_zones.map->m_script_strings;
    if (sourceString >= strings.Count())
        return false;
    *value = strings.CValue(sourceString);
    return *value != nullptr;
}

const IW4OatRenderEnvironment *DB_IW4OatGetRenderEnvironment()
{
    return s_mapView.world ? &s_renderEnvironment : nullptr;
}

bool DB_IW4OatReadRawFile(const char *name, std::string &contents, const char *&source)
{
    contents.clear();
    source = nullptr;
    if (!name || !*name || !s_zones.map)
        return false;

    constexpr int maxRawFileSize = 1024 * 1024;
    const auto read = [&](const Zone *zone, const char *label)
    {
        if (!zone)
            return false;
        const auto *info = zone->m_pools.GetAsset<IW4MS::AssetRawFile>(name);
        const auto *file = info && !info->IsReference() ? info->Asset() : nullptr;
        if (!file || file->len <= 0 || file->len > maxRawFileSize
            || file->compressedLen < 0 || file->compressedLen > maxRawFileSize)
            return false;

        if (file->compressedLen)
        {
            if (!file->data.compressedBuffer)
                return false;
            uLongf size = static_cast<uLongf>(file->len);
            contents.resize(size);
            const auto *compressed = reinterpret_cast<const Bytef *>(file->data.compressedBuffer);
            if (uncompress(reinterpret_cast<Bytef *>(contents.data()), &size, compressed,
                    static_cast<uLong>(file->compressedLen)) != Z_OK || size != static_cast<uLongf>(file->len))
            {
                contents.clear();
                return false;
            }
        }
        else
        {
            if (!file->data.buffer)
                return false;
            contents.assign(file->data.buffer, static_cast<size_t>(file->len));
        }
        source = label;
        return true;
    };

    return read(s_zones.map.get(), "IW4 map fastfile")
        || read(s_zones.patch.get(), "IW4 campaign patch fastfile")
        || read(s_zones.localizedCommon.get(), "IW4 localized common fastfile")
        || read(s_zones.common.get(), "IW4 common fastfile")
        || read(s_zones.localizedCodePost.get(), "IW4 localized code post fastfile")
        || read(s_zones.codePost.get(), "IW4 code post fastfile")
        || read(s_zones.patchCodePre.get(), "IW4 code pre patch fastfile")
        || read(s_zones.codePre.get(), "IW4 code pre fastfile");
}

bool DB_IW4OatLookupStringTable(const char *name, int comparisonColumn, const char *searchValue,
    int returnColumn, std::string &result)
{
    result.clear();
    if (!name || !*name || !searchValue || !DB_IsIW4CampaignSession() || !s_zones.map)
        return false;

    struct SourceZone
    {
        const Zone *zone;
        const char *label;
    };
    const SourceZone sources[] = {
        {s_zones.map.get(), "IW4 map fastfile"},
        {s_zones.patchCodePre.get(), "IW4 code pre patch fastfile"},
        {s_zones.codePre.get(), "IW4 code pre fastfile"},
        {s_zones.codePost.get(), "IW4 code post fastfile"},
        {s_zones.localizedCodePost.get(), "IW4 localized code post fastfile"},
        {s_zones.localizedCommon.get(), "IW4 localized common fastfile"},
        {s_zones.patch.get(), "IW4 campaign patch fastfile"},
        {s_zones.common.get(), "IW4 common fastfile"},
    };

    for (const SourceZone &source : sources)
    {
        if (!source.zone)
            continue;
        const auto *info = source.zone->m_pools.GetAsset<IW4MS::AssetStringTable>(name);
        const auto *table = info && !info->IsReference() ? info->Asset() : nullptr;
        if (!table)
            continue;

        if (table->columnCount <= 0 || table->rowCount <= 0 || !table->values)
            return true;
        if (comparisonColumn < 0 || comparisonColumn >= table->columnCount)
        {
            Com_Error(ERR_DROP,
                "Unable to compare against column number %i - there are only %i columns in IW4 string table '%s'",
                comparisonColumn, table->columnCount, name);
            return true;
        }

        for (int row = table->rowCount - 1; row >= 0; --row)
        {
            const size_t comparisonIndex = static_cast<size_t>(comparisonColumn)
                + static_cast<size_t>(table->columnCount) * static_cast<size_t>(row);
            const char *candidate = table->values[comparisonIndex].string;
            if (!candidate || I_stricmp(searchValue, candidate))
                continue;

            if (returnColumn >= 0 && returnColumn < table->columnCount)
            {
                const size_t resultIndex = static_cast<size_t>(returnColumn)
                    + static_cast<size_t>(table->columnCount) * static_cast<size_t>(row);
                const char *cell = table->values[resultIndex].string;
                if (cell)
                    result = cell;
            }
            break;
        }

        Com_DPrintf(CON_CHANNEL_SYSTEM,
            "IW4 OAT string table lookup: %s from %s compared column %d, returned column %d, result='%s'\n",
            name, source.label, comparisonColumn, returnColumn, result.c_str());
        return true;
    }

    return false;
}

void DB_IW4OatShutdown()
{
    ++s_iw4XAnimEpoch;
    s_mapView = {};
    s_glassRuntimeOwner = nullptr;
    s_glassRuntimePieces.clear();
    s_renderEnvironment = {};
    s_zones.map.reset();
    s_zones.patch.reset();
    s_zones.common.reset();
    s_zones.localizedCommon.reset();
    s_zones.localizedCodePost.reset();
    s_zones.codePost.reset();
    s_zones.patchCodePre.reset();
    s_zones.codePre.reset();
}
