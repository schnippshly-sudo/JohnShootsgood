#include "db_t4_oat_adapter.h"

// OAT's zone loader and the engine both define an unrelated global XBlock.
// Keep OAT's private zone-storage type local to these adapter includes so the
// engine animation headers can expose their native XBlock unchanged.
#define XBlock T4OatZoneBlock
#include "Game/T4/T4.h"
#include "Pool/AssetPool.h"
#include "Zone/Zone.h"
#include "Zone/ZoneRegistry.h"
#include "ZoneLoading.h"
#undef XBlock

#include <qcommon/qcommon.h>
#include <qcommon/cmd.h>
#include <script/scr_stringlist.h>
#include <xanim/xanim_parts.h>
#include <xanim/dobj.h>
#include <xanim/xmodel.h>
#include <xanim/xmodel_surface.h>
#include <gfx_d3d/r_gfx.h>
#include <gfx_d3d/r_primarylights.h>
#include <gfx_d3d/r_t4_preview.h>
#include <xanim/xanim.h>

#include <exception>
#include <filesystem>
#include <chrono>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <iterator>
#include <sstream>
#include <unordered_map>
#include <memory>
#include <new>
#include <optional>
#include <regex>
#include <utility>
#include <malloc.h>

namespace
{
    struct T4Zones
    {
        // Later zones can reference earlier ones; destroy them in reverse order.
        std::unique_ptr<Zone> codePost;
        std::unique_ptr<Zone> localizedCodePost;
        std::unique_ptr<Zone> localizedCommon;
        std::unique_ptr<Zone> common;
        std::unique_ptr<Zone> map;
        std::string commonPath;
        bool commonMatchesMap = false;
    };

    struct T4FrontendZones
    {
        std::unique_ptr<Zone> ui;
        std::unique_ptr<Zone> uiMp;
        std::unique_ptr<Zone> common;
        std::unique_ptr<Zone> localizedCommon;
        std::unique_ptr<Zone> commonMp;
        std::unique_ptr<Zone> localizedCommonMp;
        std::unique_ptr<Zone> codePost;
        std::unique_ptr<Zone> localizedCodePost;
        std::string installPath;
    };

    T4Zones &ActiveT4Zones()
    {
        // A registered Zone removes itself from this registry in its destructor.
        // Construct the registry first so it also survives process-exit cleanup
        // when normal renderer shutdown was skipped after an error.
        ZoneRegistry::GetRegistryForGame(GameId::T4);
        static T4Zones zones;
        return zones;
    }

    T4FrontendZones &ActiveT4FrontendZones()
    {
        static T4FrontendZones zones;
        return zones;
    }

    std::unique_ptr<Zone> &ActiveT4Zone() { return ActiveT4Zones().map; }
    T4OatGfxWorldView s_activeWorldView{};
    T4OatMapProviderView s_activeMapProviderView{};
    MapSessionDescriptor s_mapSession{};
    bool s_wawMenuSettingsInitialized = false;

    // T4 and IW3 use the same flattened animation-part layout and part-type
    // ordering (also reflected in OpenAssetTools' identical zone rules). The
    // script string indices, however, belong to different string tables.
    // Never expose an OAT zone pointer to an engine animation tree: a new T4
    // map may replace the zone before the old game has been torn down.
    static_assert(T4::PART_TYPE_COUNT == 10);
    static_assert(sizeof(T4::XAnimParts) == sizeof(XAnimParts));
    static_assert(sizeof(T4::UShortVec) == 3 * sizeof(uint16_t));
    static_assert(sizeof(T4::XQuat2) == 2 * sizeof(int16_t));
    static_assert(sizeof(T4::XAnimNotifyInfo) == sizeof(XAnimNotifyInfo));
    static_assert(sizeof(T4::XAnimPartTrans) == sizeof(XAnimPartTrans));
    static_assert(sizeof(T4::XAnimDeltaPartQuat) == sizeof(XAnimDeltaPartQuat));
    static_assert(offsetof(T4::XAnimPartTransFrames, indices) == offsetof(XAnimPartTransFrames, indices));
    static_assert(offsetof(T4::XAnimDeltaPartQuatDataFrames, indices) == offsetof(XAnimDeltaPartQuatDataFrames, indices));

    struct OwnedT4XAnim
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

        ~OwnedT4XAnim()
        {
            for (const uint16_t nameId : boneNames)
                if (nameId) SL_RemoveRefToString(nameId);
            for (const XAnimNotifyInfo &notify : notifies)
                if (notify.name) SL_RemoveRefToString(notify.name);
        }
    };

    using T4XAnimCache = std::unordered_map<std::string, std::unique_ptr<OwnedT4XAnim>>;
    T4XAnimCache &T4XAnims()
    {
        // Explicitly cleared while the script string system is alive. Do not
        // run a static destructor after engine shutdown has destroyed it.
        static auto *cache = new T4XAnimCache;
        return *cache;
    }
    uint64_t s_t4XAnimEpoch = 0;

    template<typename T>
    bool CopyAnimArray(std::vector<T> &destination, const T *source, size_t count,
        const char *field, std::string &error)
    {
        if (!count) return true;
        if (!source)
        {
            error = std::string("animation has a missing ") + field + " array";
            return false;
        }
        destination.assign(source, source + count);
        return true;
    }

    bool RemapAnimString(const Zone &zone, uint16_t sourceId, uint16_t &result, std::string &error)
    {
        if (!sourceId || sourceId >= zone.m_script_strings.Count())
        {
            error = "animation references an invalid WaW script string";
            return false;
        }
        const char *value = zone.m_script_strings.CValue(sourceId);
        if (!value || !*value)
        {
            error = "animation references an empty WaW script string";
            return false;
        }
        const uint32_t id = SL_GetString(value, 0);
        if (!id || id > UINT16_MAX)
        {
            if (id) SL_RemoveRefToString(id);
            error = "animation script string cannot fit in the IW3 animation format";
            return false;
        }
        result = static_cast<uint16_t>(id);
        return true;
    }

    bool RemapModelBoneString(const Zone &zone, uint16_t sourceId, uint16_t &result,
        std::string &error)
    {
        if (!sourceId)
        {
            result = 0;
            return true;
        }
        if (sourceId >= zone.m_script_strings.Count())
        {
            error = "model references an invalid WaW bone-name script string";
            return false;
        }

        const char *value = zone.m_script_strings.CValue(sourceId);
        if (!value || !*value)
        {
            // Retail WaW models can carry an unnamed root bone. Preserve that
            // as IW3 script-string zero; animation channels still require
            // named strings and continue through RemapAnimString above.
            result = 0;
            return true;
        }
        return RemapAnimString(zone, sourceId, result, error);
    }

    // CPU-owned WaW model data. This deliberately does not provide a model
    // to DObj: T4 materials and the IW3 renderer's zone GPU buffers still need
    // their own conversion and lifetime management.
    struct AlignedModelFree
    {
        void operator()(void *pointer) const { _aligned_free(pointer); }
    };

    struct T4CpuCollisionTree
    {
        XSurfaceCollisionTree tree{};
        std::vector<XSurfaceCollisionNode> nodes;
        std::vector<XSurfaceCollisionLeaf> leaves;
    };

    struct T4CpuSurface
    {
        std::unique_ptr<GfxPackedVertex, AlignedModelFree> vertices;
        std::unique_ptr<uint16_t, AlignedModelFree> indices;
        std::vector<uint16_t> blends;
        std::vector<XRigidVertList> rigid;
        std::vector<std::unique_ptr<T4CpuCollisionTree>> trees;
    };

    struct T4CpuModel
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
        std::vector<T4CpuSurface> surfaceData;
        std::vector<XModelCollSurf_s> collisionSurfaces;
        std::vector<std::vector<XModelCollTri_s>> collisionTriangles;
        std::vector<std::string> materialNames;
        std::vector<const T4::Material *> sourceMaterials;
        std::vector<Material *> runtimeMaterials;
        bool runtimeMaterialsPrepared = false;
        std::string runtimeMaterialError;
        size_t vertexCount = 0, triangleCount = 0, weightedVertexCount = 0;

        ~T4CpuModel()
        {
            for (uint16_t bone : boneNames)
                if (bone) SL_RemoveRefToString(bone);
        }
    };

    using T4CpuModelCache = std::unordered_map<std::string, std::unique_ptr<T4CpuModel>>;

    T4CpuModelCache &T4CpuModels()
    {
        // Like the adapted animation cache, this is cleared explicitly while
        // script strings are alive and only after every DObj has been freed.
        static auto *cache = new T4CpuModelCache;
        return *cache;
    }

    bool T4CpuCopyCollisionTree(const T4::XSurfaceCollisionTree &source,
        T4CpuCollisionTree &out, std::string &error)
    {
        if (source.nodeCount > 1048576 || source.leafCount > 1048576
            || (source.nodeCount && !source.nodes) || (source.leafCount && !source.leafs))
        {
            error = "surface collision tree has invalid node or leaf data";
            return false;
        }
        std::memcpy(out.tree.trans, &source.trans, sizeof(out.tree.trans));
        std::memcpy(out.tree.scale, &source.scale, sizeof(out.tree.scale));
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

    bool T4CpuConvertModel(const T4::XModel &source, const Zone &zone,
        T4CpuModel &out, std::string &error)
    {
        static_assert(sizeof(T4::GfxPackedVertex) == sizeof(GfxPackedVertex));
        static_assert(sizeof(T4::DObjAnimMat) == sizeof(DObjAnimMat));
        static_assert(sizeof(T4::XBoneInfo) == sizeof(XBoneInfo));
        static_assert(sizeof(T4::XModelCollTri_s) == sizeof(XModelCollTri_s));
        if (!source.name || !*source.name || *source.name == ',' || !source.numBones
            || source.numBones > DOBJ_MAX_PARTS || source.numRootBones > source.numBones
            || !source.numLods || source.numLods > 4 || !source.numsurfs
            || !source.boneNames || !source.partClassification || !source.baseMat
            || !source.boneInfo || !source.surfs || !source.materialHandles)
        {
            error = "model is unresolved or lacks its skeleton, surfaces, or materials";
            return false;
        }
        const size_t children = source.numBones - source.numRootBones;
        if (children && (!source.parentList || !source.quats || !source.trans))
        {
            error = "model lacks its non-root bone transforms";
            return false;
        }
        if (source.numCollSurfs < 0 || source.numCollSurfs > 65536
            || (source.numCollSurfs && !source.collSurfs))
        {
            error = "model has invalid collision surface data";
            return false;
        }

        out.name = source.name;
        XModel &model = out.model;
        model.name = out.name.c_str();
        model.numBones = source.numBones;
        model.numRootBones = source.numRootBones;
        model.numsurfs = source.numsurfs;
        out.runtimeMaterials.resize(source.numsurfs);
        model.lodRampType = static_cast<uint8_t>(source.lodRampType);
        if (model.lodRampType >= XMODEL_LOD_RAMP_COUNT)
        {
            error = "model has an unsupported LOD ramp type";
            return false;
        }
        out.boneNames.resize(source.numBones);
        for (size_t i = 0; i < out.boneNames.size(); ++i)
        {
            if (!RemapModelBoneString(zone, source.boneNames[i], out.boneNames[i], error))
            {
                error = "model bone " + std::to_string(i) + ": " + error;
                return false;
            }
        }
        if (children)
        {
            out.parents.assign(source.parentList, source.parentList + children);
            for (size_t i = 0; i < children; ++i)
                if (!out.parents[i] || out.parents[i] > i + source.numRootBones)
                {
                    error = "model has an invalid parent-bone offset";
                    return false;
                }
            out.quats.resize(children * 4);
            std::memcpy(out.quats.data(), source.quats, out.quats.size() * sizeof(int16_t));
            out.translations.assign(source.trans, source.trans + children * 4);
        }
        out.classifications.assign(source.partClassification, source.partClassification + source.numBones);
        out.basePose.resize(source.numBones);
        out.boneInfo.resize(source.numBones);
        std::memcpy(out.basePose.data(), source.baseMat, out.basePose.size() * sizeof(DObjAnimMat));
        std::memcpy(out.boneInfo.data(), source.boneInfo, out.boneInfo.size() * sizeof(XBoneInfo));
        model.boneNames = out.boneNames.data();
        model.parentList = out.parents.empty() ? nullptr : out.parents.data();
        model.quats = out.quats.empty() ? nullptr : out.quats.data();
        model.trans = out.translations.empty() ? nullptr : out.translations.data();
        model.partClassification = out.classifications.data();
        model.baseMat = out.basePose.data();
        model.boneInfo = out.boneInfo.data();
        for (size_t lod = 0; lod < 4; ++lod)
        {
            const auto &in = source.lodInfo[lod];
            auto &dst = model.lodInfo[lod];
            if (lod < source.numLods && (static_cast<size_t>(in.surfIndex) + in.numsurfs > source.numsurfs
                || !std::isfinite(in.dist)))
            {
                error = "model has an invalid LOD surface range";
                return false;
            }
            dst.dist = in.dist;
            dst.numsurfs = in.numsurfs;
            dst.surfIndex = in.surfIndex;
            std::copy(std::begin(in.partBits), std::end(in.partBits), std::begin(dst.partBits));
            dst.lod = static_cast<uint8_t>(in.lod);
            dst.smcIndexPlusOne = static_cast<uint8_t>(in.smcIndexPlusOne);
            dst.smcAllocBits = static_cast<uint8_t>(in.smcAllocBits);
            dst.unused = static_cast<uint8_t>(in.unused);
        }
        model.numLods = static_cast<int16_t>(source.numLods);
        model.collLod = source.collLod;
        model.radius = source.radius;
        std::memcpy(model.mins, &source.mins, sizeof(model.mins));
        std::memcpy(model.maxs, &source.maxs, sizeof(model.maxs));
        model.contents = source.contents;
        model.memUsage = source.memUsage;
        model.flags = source.flags;
        model.bad = source.bad;

        out.surfaces.resize(source.numsurfs);
        out.surfaceData.resize(source.numsurfs);
        out.materialNames.resize(source.numsurfs);
        out.sourceMaterials.resize(source.numsurfs);
        for (size_t s = 0; s < source.numsurfs; ++s)
        {
            const auto &in = source.surfs[s];
            auto &dst = out.surfaces[s];
            auto &storage = out.surfaceData[s];
            if ((in.vertCount && !in.verts0) || (in.triCount && !in.triIndices)
                || (in.vertListCount && !in.vertList) || in.vertListCount > in.vertCount
                || !source.materialHandles[s] || !source.materialHandles[s]->info.name)
            {
                error = "surface " + std::to_string(s) + " has missing geometry or material data";
                return false;
            }
            out.materialNames[s] = source.materialHandles[s]->info.name;
            out.sourceMaterials[s] = DB_T4OatResolveMaterial(source.materialHandles[s]);
            size_t blendEntries = 0, weighted = 0;
            for (int group = 0; group < 4; ++group)
            {
                if (in.vertInfo.vertCount[group] < 0)
                {
                    error = "surface has a negative skinning vertex count";
                    return false;
                }
                const size_t count = static_cast<size_t>(in.vertInfo.vertCount[group]);
                weighted += count;
                blendEntries += count * (2 * group + 1);
                dst.vertInfo.vertCount[group] = in.vertInfo.vertCount[group];
            }
            if (weighted > in.vertCount || (blendEntries && !in.vertInfo.vertsBlend))
            {
                error = "surface has invalid skinning weights";
                return false;
            }
            if (blendEntries)
                storage.blends.assign(in.vertInfo.vertsBlend, in.vertInfo.vertsBlend + blendEntries);
            size_t offset = 0;
            for (int group = 0; group < 4; ++group)
                for (int vertex = 0; vertex < in.vertInfo.vertCount[group]; ++vertex)
                {
                    for (int bone = 0; bone <= group; ++bone)
                    {
                        const uint16_t boneOffset = storage.blends[offset + (bone ? bone * 2 - 1 : 0)];
                        if (boneOffset % 64 || boneOffset / 64 >= source.numBones)
                        {
                            error = "surface has an invalid skinning bone offset";
                            return false;
                        }
                    }
                    offset += 2 * group + 1;
                }
            if (in.vertCount)
            {
                storage.vertices.reset(static_cast<GfxPackedVertex *>(_aligned_malloc(in.vertCount * sizeof(GfxPackedVertex), 16)));
                if (!storage.vertices) throw std::bad_alloc();
                std::memcpy(storage.vertices.get(), in.verts0, in.vertCount * sizeof(GfxPackedVertex));
            }
            if (in.triCount)
            {
                storage.indices.reset(static_cast<uint16_t *>(_aligned_malloc(in.triCount * 3 * sizeof(uint16_t), 16)));
                if (!storage.indices) throw std::bad_alloc();
                for (size_t t = 0; t < in.triCount; ++t)
                    for (size_t c = 0; c < 3; ++c)
                    {
                        const uint16_t index = in.triIndices[t].i[c];
                        if (index >= in.vertCount)
                        {
                            error = "surface has an out-of-range triangle index";
                            return false;
                        }
                        storage.indices.get()[t * 3 + c] = index;
                    }
            }
            storage.rigid.resize(in.vertListCount);
            storage.trees.resize(in.vertListCount);
            for (size_t i = 0; i < in.vertListCount; ++i)
            {
                const auto &srcRigid = in.vertList[i];
                auto &dstRigid = storage.rigid[i];
                // triOffset and triCount are triangle indices, not indices
                // into the flattened array of three uint16_t values.
                if (srcRigid.boneOffset % 64 || srcRigid.boneOffset / 64 >= source.numBones
                    || srcRigid.vertCount > in.vertCount || srcRigid.triOffset > in.triCount
                    || srcRigid.triCount > in.triCount - srcRigid.triOffset)
                {
                    error = "surface has an invalid rigid vertex list";
                    return false;
                }
                dstRigid.boneOffset = srcRigid.boneOffset;
                dstRigid.vertCount = srcRigid.vertCount;
                dstRigid.triOffset = srcRigid.triOffset;
                dstRigid.triCount = srcRigid.triCount;
                if (srcRigid.collisionTree)
                {
                    storage.trees[i] = std::make_unique<T4CpuCollisionTree>();
                    if (!T4CpuCopyCollisionTree(*srcRigid.collisionTree, *storage.trees[i], error)) return false;
                    dstRigid.collisionTree = &storage.trees[i]->tree;
                }
            }
            dst.tileMode = static_cast<uint8_t>(in.tileMode);
            dst.deformed = in.deformed;
            dst.vertCount = in.vertCount;
            dst.triCount = in.triCount;
            // These arrays are owned by T4CpuModel, not a KisakCOD DB zone.
            dst.zoneHandle = XSURFACE_RUNTIME_CPU_ZONE_HANDLE;
            dst.triIndices = storage.indices.get();
            dst.vertInfo.vertsBlend = storage.blends.empty() ? nullptr : storage.blends.data();
            dst.verts0 = storage.vertices.get();
            dst.vertListCount = in.vertListCount;
            dst.vertList = storage.rigid.empty() ? nullptr : storage.rigid.data();
            std::copy(std::begin(in.partBits), std::end(in.partBits), std::begin(dst.partBits));
            out.vertexCount += in.vertCount;
            out.triangleCount += in.triCount;
            out.weightedVertexCount += weighted;
        }
        model.surfs = out.surfaces.data();
        model.materialHandles = out.runtimeMaterials.data();

        out.collisionSurfaces.resize(source.numCollSurfs);
        out.collisionTriangles.resize(source.numCollSurfs);
        for (int i = 0; i < source.numCollSurfs; ++i)
        {
            const auto &in = source.collSurfs[i];
            auto &dst = out.collisionSurfaces[i];
            if (in.numCollTris < 0 || in.numCollTris > 1048576 || (in.numCollTris && !in.collTris))
            {
                error = "model has invalid collision triangles";
                return false;
            }
            auto &triangles = out.collisionTriangles[i];
            triangles.resize(in.numCollTris);
            if (!triangles.empty()) std::memcpy(triangles.data(), in.collTris, triangles.size() * sizeof(XModelCollTri_s));
            dst.collTris = triangles.empty() ? nullptr : triangles.data();
            dst.numCollTris = in.numCollTris;
            std::copy(std::begin(in.mins), std::end(in.mins), std::begin(dst.mins));
            std::copy(std::begin(in.maxs), std::end(in.maxs), std::begin(dst.maxs));
            dst.boneIdx = in.boneIdx;
            dst.contents = in.contents;
            dst.surfFlags = in.surfFlags;
        }
        model.collSurfs = out.collisionSurfaces.empty() ? nullptr : out.collisionSurfaces.data();
        model.numCollSurfs = source.numCollSurfs;
        return true;
    }

    // Exercises only the owned CPU conversion against a retained map asset.
    // It must never register the incomplete result as an engine XModel.
    void T4_CheckSkeletalModel_f()
    {
        if (Cmd_Argc() != 2)
        {
            Com_Printf(CON_CHANNEL_SYSTEM, "usage: wawmodelcheck <T4 model name>\n");
            return;
        }
        if (!DB_IsT4CoopSession() || !ActiveT4Zone())
        {
            Com_PrintError(CON_CHANNEL_ERROR, "wawmodelcheck requires an active WaW co-op map.\n");
            return;
        }
        const char *name = Cmd_Argv(1);
        const T4Zones &zones = ActiveT4Zones();
        const Zone *candidates[] = { zones.map.get(), zones.commonMatchesMap ? zones.common.get() : nullptr,
            zones.commonMatchesMap ? zones.localizedCommon.get() : nullptr,
            zones.localizedCodePost.get(), zones.codePost.get() };
        try
        {
            for (const Zone *zone : candidates)
            {
                const auto *info = zone ? zone->m_pools.GetAsset<T4::AssetXModel>(name) : nullptr;
                if (!info || info->IsReference() || !info->Asset()) continue;
                const T4::XModel *source = info->Asset();
                if (!source->name || source->name[0] == ',') continue;
                const Zone *sourceZone = info->m_zone ? info->m_zone : zone;
                T4CpuModel converted;
                std::string error;
                if (!T4CpuConvertModel(*source, *sourceZone, converted, error))
                {
                    Com_PrintError(CON_CHANNEL_ERROR, "WaW model '%s' CPU conversion failed: %s\n", name, error.c_str());
                    return;
                }
                Com_Printf(CON_CHANNEL_SYSTEM,
                    "WaW model '%s' CPU data: %u bones, %u roots, %u surfaces, %zu vertices, %zu weighted vertices, %zu triangles, %u LODs, %zu material names.\n",
                    name, converted.model.numBones, converted.model.numRootBones, converted.model.numsurfs,
                    converted.vertexCount, converted.weightedVertexCount, converted.triangleCount,
                    static_cast<unsigned>(converted.model.numLods), converted.materialNames.size());
                Com_Printf(CON_CHANNEL_SYSTEM,
                    "CPU data is released after this check; T4 materials, GPU buffers and DObj registration remain unimplemented.\n");
                return;
            }
            Com_PrintError(CON_CHANNEL_ERROR, "WaW model '%s' is not available in the retained fastfiles.\n", name);
        }
        catch (const std::exception &exception)
        {
            Com_PrintError(CON_CHANNEL_ERROR, "WaW model '%s' CPU conversion failed: %s\n", name, exception.what());
        }
    }

    cmd_function_s s_t4ModelCheckCommand{};

    bool ConvertT4XAnim(const T4::XAnimParts &source, const Zone &zone,
        OwnedT4XAnim &owned, std::string &error)
    {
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
        XAnimParts &out = owned.parts;
        out.name = owned.name.c_str();
        out.dataByteCount = source.dataByteCount;
        out.dataShortCount = source.dataShortCount;
        out.dataIntCount = source.dataIntCount;
        out.randomDataByteCount = source.randomDataByteCount;
        out.randomDataIntCount = source.randomDataIntCount;
        out.numframes = source.numframes;
        out.bLoop = source.bLoop;
        out.bDelta = source.bDelta;
        std::copy(std::begin(source.boneCount), std::end(source.boneCount), out.boneCount);
        out.notifyCount = source.notifyCount;
        out.assetType = source.assetType;
        out.isDefault = source.isDefault;
        out.randomDataShortCount = source.randomDataShortCount;
        out.indexCount = source.indexCount;
        out.framerate = source.framerate;
        out.frequency = source.frequency;

        const size_t boneCount = source.boneCount[T4::PART_TYPE_ALL];
        if (boneCount && !source.names)
        {
            error = "animation has no bone-name array";
            return false;
        }
        owned.boneNames.resize(boneCount);
        for (size_t i = 0; i < boneCount; ++i)
            if (!RemapAnimString(zone, source.names[i], owned.boneNames[i], error)) return false;
        out.names = owned.boneNames.empty() ? nullptr : owned.boneNames.data();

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
            if (!RemapAnimString(zone, source.notify[i].name, owned.notifies[i].name, error)) return false;
            owned.notifies[i].time = source.notify[i].time;
        }
        out.notify = owned.notifies.empty() ? nullptr : owned.notifies.data();

        if (!CopyAnimArray(owned.dataByte, source.dataByte, source.dataByteCount, "dataByte", error)
            || !CopyAnimArray(owned.dataShort, source.dataShort, source.dataShortCount, "dataShort", error)
            || !CopyAnimArray(owned.dataInt, source.dataInt, source.dataIntCount, "dataInt", error)
            || !CopyAnimArray(owned.randomDataByte, source.randomDataByte, source.randomDataByteCount, "randomDataByte", error)
            || !CopyAnimArray(owned.randomDataShort, source.randomDataShort, source.randomDataShortCount, "randomDataShort", error)
            || !CopyAnimArray(owned.randomDataInt, source.randomDataInt, source.randomDataIntCount, "randomDataInt", error))
            return false;
        out.dataByte = owned.dataByte.empty() ? nullptr : owned.dataByte.data();
        out.dataShort = owned.dataShort.empty() ? nullptr : owned.dataShort.data();
        out.dataInt = owned.dataInt.empty() ? nullptr : owned.dataInt.data();
        out.randomDataByte = owned.randomDataByte.empty() ? nullptr : owned.randomDataByte.data();
        out.randomDataShort = owned.randomDataShort.empty() ? nullptr : owned.randomDataShort.data();
        out.randomDataInt = owned.randomDataInt.empty() ? nullptr : owned.randomDataInt.data();
        if (source.numframes < 256)
        {
            if (!CopyAnimArray(owned.byteIndices, source.indices._1, source.indexCount, "indices", error)) return false;
            out.indices._1 = owned.byteIndices.empty() ? nullptr : owned.byteIndices.data();
        }
        else
        {
            if (!CopyAnimArray(owned.shortIndices, source.indices._2, source.indexCount, "indices", error)) return false;
            out.indices._2 = owned.shortIndices.empty() ? nullptr : owned.shortIndices.data();
        }

        if (!source.deltaPart) return true;
        out.deltaPart = &owned.delta;
        if (source.deltaPart->trans)
        {
            const T4::XAnimPartTrans &in = *source.deltaPart->trans;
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
                    if (!CopyAnimArray(owned.transByteFrames, reinterpret_cast<const unsigned char *>(in.u.frames.frames._1), count * 3, "translation frames", error)) return false;
                    trans->u.frames.frames._1 = reinterpret_cast<unsigned char (*)[3]>(owned.transByteFrames.data());
                }
                else
                {
                    if (!CopyAnimArray(owned.transShortFrames, reinterpret_cast<const uint16_t *>(in.u.frames.frames._2), count * 3, "translation frames", error)) return false;
                    trans->u.frames.frames._2 = reinterpret_cast<uint16_t (*)[3]>(owned.transShortFrames.data());
                }
            }
            owned.delta.trans = trans;
        }
        if (source.deltaPart->quat)
        {
            const T4::XAnimDeltaPartQuat &in = *source.deltaPart->quat;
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
                if (!CopyAnimArray(owned.quatFrames, reinterpret_cast<const int16_t *>(in.u.frames.frames), count * 2, "quaternion frames", error)) return false;
                quat->u.frames.frames = reinterpret_cast<int16_t (*)[2]>(owned.quatFrames.data());
            }
            owned.delta.quat = quat;
        }
        return true;
    }

    void InitializeWaWMenuCompatibilityDvars()
    {
        if (s_wawMenuSettingsInitialized)
            return;

        Dvar_RegisterBool("r_gfxopt_water_simulation", false, DVAR_NOFLAG,
            "WaW menu setting retained by the unified frontend; T4 water simulation is not implemented");
        Dvar_RegisterBool("r_gfxopt_dynamic_foliage", false, DVAR_NOFLAG,
            "WaW menu setting retained by the unified frontend; T4 dynamic foliage is not implemented");
        Dvar_RegisterInt("ai_corpsecount", 10, 3u, 32u, DVAR_NOFLAG,
            "WaW menu setting retained by the unified frontend; T4 corpse limits are not implemented");
        s_wawMenuSettingsInitialized = true;

        const char *runtimeHome = Dvar_GetString("fs_homepath");
        if (!runtimeHome || !runtimeHome[0])
            return;
        const std::filesystem::path settingsPath = std::filesystem::path(runtimeHome).parent_path()
            / "shared_settings.cfg";
        std::ifstream input(settingsPath);
        std::string line;
        while (std::getline(input, line))
        {
            const size_t separator = line.find('=');
            if (separator == std::string::npos || line.find('=', separator + 1) != std::string::npos)
                continue;
            const std::string settingName = line.substr(0, separator);
            const std::string value = line.substr(separator + 1);
            if (value.empty() || value.size() > 3
                || !std::all_of(value.begin(), value.end(), [](unsigned char ch) { return std::isdigit(ch); }))
                continue;
            for (const char *dvarName : { "r_gfxopt_water_simulation", "r_gfxopt_dynamic_foliage", "ai_corpsecount" })
            {
                if (settingName == std::string("waw.") + dvarName)
                {
                    Dvar_SetFromStringByName(dvarName, value.c_str());
                    break;
                }
            }
        }
    }

    std::string Lowercase(std::string value)
    {
        std::transform(value.begin(), value.end(), value.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return value;
    }

    std::string MapTokenFromAssetName(const std::string &assetName)
    {
        const size_t slash = assetName.find_last_of("/\\");
        const size_t start = slash == std::string::npos ? 0 : slash + 1;
        const size_t dot = assetName.find('.', start);
        return assetName.substr(start, dot == std::string::npos ? std::string::npos : dot - start);
    }

    bool MapAssetNameMatches(const std::string &assetName, const std::string &mapToken)
    {
        return !mapToken.empty() && Lowercase(assetName).find(Lowercase(mapToken)) != std::string::npos;
    }

    class T4EntityScanner
    {
    public:
        T4EntityScanner(const char *text, size_t length)
            : text_(text), length_(length)
        {
        }

        bool Next(std::string &token)
        {
            token.clear();
            SkipSpaceAndComments();
            if (position_ >= length_ || text_[position_] == '\0')
                return false;

            const char first = text_[position_++];
            if (first == '{' || first == '}')
            {
                token.push_back(first);
                return true;
            }

            if (first == '"')
            {
                while (position_ < length_)
                {
                    const char c = text_[position_++];
                    if (c == '"')
                        return true;
                    if (c == '\\' && position_ < length_)
                        token.push_back(text_[position_++]);
                    else
                        token.push_back(c);
                }
                return !token.empty();
            }

            token.push_back(first);
            while (position_ < length_)
            {
                const char c = text_[position_];
                if (c == '\0' || std::isspace(static_cast<unsigned char>(c)) || c == '{' || c == '}')
                    break;
                token.push_back(c);
                ++position_;
            }
            return true;
        }

    private:
        void SkipSpaceAndComments()
        {
            while (position_ < length_)
            {
                if (std::isspace(static_cast<unsigned char>(text_[position_])))
                {
                    ++position_;
                    continue;
                }
                if (text_[position_] == '/' && position_ + 1 < length_ && text_[position_ + 1] == '/')
                {
                    position_ += 2;
                    while (position_ < length_ && text_[position_] != '\n')
                        ++position_;
                    continue;
                }
                if (text_[position_] == '/' && position_ + 1 < length_ && text_[position_ + 1] == '*')
                {
                    position_ += 2;
                    while (position_ + 1 < length_ && !(text_[position_] == '*' && text_[position_ + 1] == '/'))
                        ++position_;
                    if (position_ + 1 < length_)
                        position_ += 2;
                    continue;
                }
                break;
            }
        }

        const char *text_ = nullptr;
        size_t length_ = 0;
        size_t position_ = 0;
    };

    bool ParseVector(const std::string &text, float value[3])
    {
        std::istringstream stream(text);
        return static_cast<bool>(stream >> value[0] >> value[1] >> value[2]);
    }

    std::vector<T4OatSpawnPoint> ParseT4SpawnPoints(const T4::MapEnts *mapEnts)
    {
        std::vector<T4OatSpawnPoint> spawnPoints;
        if (!mapEnts || !mapEnts->entityString || mapEnts->numEntityChars <= 0
            || mapEnts->numEntityChars > 64 * 1024 * 1024)
            return spawnPoints;

        T4EntityScanner scanner(mapEnts->entityString, static_cast<size_t>(mapEnts->numEntityChars));
        std::string token;
        size_t sourceEntityIndex = 0;
        while (scanner.Next(token))
        {
            if (token != "{")
                continue;
            const size_t entityIndex = sourceEntityIndex++;

            std::unordered_map<std::string, std::string> fields;
            std::string key;
            std::string value;
            while (scanner.Next(key) && key != "}")
            {
                if (!scanner.Next(value) || value == "}")
                    break;
                fields[key] = value;
            }

            const auto classIt = fields.find("classname");
            if (classIt == fields.end())
                continue;
            const std::string className = Lowercase(classIt->second);
            const auto targetIt = fields.find("targetname");
            const bool initialCoopSpawn = className == "script_struct" && targetIt != fields.end()
                && Lowercase(targetIt->second) == "initial_spawn_points";
            if (className.find("spawn") == std::string::npos && className != "mp_global_intermission" && !initialCoopSpawn)
                continue;

            T4OatSpawnPoint point{};
            point.className = classIt->second;
            point.sourceEntityIndex = entityIndex;
            if (targetIt != fields.end())
                point.targetName = targetIt->second;
            if (auto it = fields.find("team"); it != fields.end())
                point.team = it->second;
            else if (auto it = fields.find("teamnum"); it != fields.end())
                point.team = it->second;
            if (auto it = fields.find("gametype"); it != fields.end())
                point.gameType = it->second;
            else if (auto it = fields.find("script_gameobjectname"); it != fields.end())
                point.gameType = it->second;
            const auto originIt = fields.find("origin");
            if (originIt == fields.end() || !ParseVector(originIt->second, point.origin))
                continue;
            if (auto it = fields.find("angles"); it != fields.end())
                ParseVector(it->second, point.angles);
            else if (auto it = fields.find("angle"); it != fields.end())
            {
                std::istringstream yaw(it->second);
                yaw >> point.angles[1];
            }
            spawnPoints.push_back(std::move(point));
        }
        return spawnPoints;
    }

    T4OatMapProviderView BuildMapProviderView(const ZoneAssetPools &assets, const std::string &worldAssetName)
    {
        T4OatMapProviderView view{};
        const std::string mapToken = MapTokenFromAssetName(worldAssetName);

        for (const auto *assetInfo : assets.PoolAssets<T4::AssetGameWorldSp>())
        {
            if (!assetInfo || !assetInfo->Asset() || !MapAssetNameMatches(assetInfo->m_name, mapToken))
                continue;
            const T4::GameWorldSp &gameWorld = *assetInfo->Asset();
            view.pathData = &gameWorld.path;
            view.pathNodes = gameWorld.path.nodes;
            view.pathNodeScriptStringZone = assetInfo->m_zone;
            view.pathNodeCount = gameWorld.path.nodeCount;
            view.gameWorldSpAssetName = assetInfo->m_name;
            break;
        }

        for (const auto *assetInfo : assets.PoolAssets<T4::AssetClipMapPvs>())
        {
            if (!assetInfo || !assetInfo->Asset() || !MapAssetNameMatches(assetInfo->m_name, mapToken))
                continue;
            view.clipMap = assetInfo->Asset();
            view.clipMapAssetName = assetInfo->m_name;
            break;
        }

        // SP and co-op maps store the same clipMap structure under the SP
        // asset type, while multiplayer zones use the PVS asset type.
        if (!view.clipMap)
        {
            for (const auto *assetInfo : assets.PoolAssets<T4::AssetClipMap>())
            {
                if (!assetInfo || !assetInfo->Asset() || !MapAssetNameMatches(assetInfo->m_name, mapToken))
                    continue;
                view.clipMap = assetInfo->Asset();
                view.clipMapAssetName = assetInfo->m_name;
                break;
            }
        }

        if (view.clipMap)
        {
            const T4::clipMap_t &clipMap = *view.clipMap;
            view.planeCount = clipMap.planeCount > 0 ? static_cast<uint32_t>(clipMap.planeCount) : 0;
            view.staticModelCount = clipMap.numStaticModels;
            view.materialCount = clipMap.numMaterials;
            view.brushSideCount = clipMap.numBrushSides;
            view.brushEdgeCount = clipMap.numBrushEdges;
            view.nodeCount = clipMap.numNodes;
            view.leafCount = clipMap.numLeafs;
            view.leafBrushNodeCount = clipMap.leafbrushNodesCount;
            view.leafBrushCount = clipMap.numLeafBrushes;
            view.vertexCount = clipMap.vertCount;
            view.brushVertexCount = clipMap.numBrushVerts;
            view.triangleIndexCount = clipMap.nuinds;
            view.triangleCount = clipMap.triCount > 0 ? static_cast<uint32_t>(clipMap.triCount) : 0;
            view.borderCount = clipMap.borderCount > 0 ? static_cast<uint32_t>(clipMap.borderCount) : 0;
            view.partitionCount = clipMap.partitionCount > 0 ? static_cast<uint32_t>(clipMap.partitionCount) : 0;
            view.aabbTreeCount = clipMap.aabbTreeCount > 0 ? static_cast<uint32_t>(clipMap.aabbTreeCount) : 0;
            view.subModelCount = clipMap.numSubModels;
            view.brushCount = clipMap.numBrushes;
            view.mapEnts = clipMap.mapEnts;
        }

        for (const auto *assetInfo : assets.PoolAssets<T4::AssetMapEnts>())
        {
            if (!assetInfo || !assetInfo->Asset())
                continue;
            if (assetInfo->Asset() == view.mapEnts || MapAssetNameMatches(assetInfo->m_name, mapToken))
            {
                if (!view.mapEnts)
                    view.mapEnts = assetInfo->Asset();
                view.mapEntsAssetName = assetInfo->m_name;
                if (view.mapEnts == assetInfo->Asset())
                    break;
            }
        }

        if (view.mapEnts)
        {
            view.entityTextLength = view.mapEnts->numEntityChars > 0
                ? static_cast<uint32_t>(view.mapEnts->numEntityChars)
                : 0;
            view.spawnPoints = ParseT4SpawnPoints(view.mapEnts);
        }

        if (!view.spawnPoints.empty())
        {
            auto selected = view.spawnPoints.end();
            for (auto it = view.spawnPoints.begin(); it != view.spawnPoints.end(); ++it)
            {
                const std::string className = Lowercase(it->className);
                if (className == "mp_tdm_spawn")
                {
                    selected = it;
                    break;
                }
            }
            if (selected == view.spawnPoints.end())
            {
                for (auto it = view.spawnPoints.begin(); it != view.spawnPoints.end(); ++it)
                {
                    const std::string className = Lowercase(it->className);
                    if (className == "mp_dm_spawn")
                    {
                        selected = it;
                        break;
                    }
                }
            }
            if (selected == view.spawnPoints.end())
            {
                for (auto it = view.spawnPoints.begin(); it != view.spawnPoints.end(); ++it)
                {
                    const std::string className = Lowercase(it->className);
                    if (className.find("_start") == std::string::npos)
                    {
                        selected = it;
                        break;
                    }
                }
            }
            if (selected == view.spawnPoints.end())
                selected = view.spawnPoints.begin();
            view.hasSelectedSpawnPoint = true;
            view.selectedSpawnIndex = static_cast<uint32_t>(std::distance(view.spawnPoints.begin(), selected));

        }

        // The world clip model exists independently of MP spawn entities.
        // Campaign maps can let their scripts place the player.
        if (view.clipMap && view.clipMap->cmodels && view.clipMap->numSubModels > 0)
        {
            const T4::cmodel_t &worldModel = view.clipMap->cmodels[0];
            view.hasWorldBounds = true;
            view.selectedSpawnInsideWorldBounds = view.hasSelectedSpawnPoint;
            for (int axis = 0; axis < 3; ++axis)
            {
                view.worldMins[axis] = worldModel.mins[axis];
                view.worldMaxs[axis] = worldModel.maxs[axis];
                if (view.hasSelectedSpawnPoint)
                {
                    const float origin = view.spawnPoints[view.selectedSpawnIndex].origin[axis];
                    if (origin < worldModel.mins[axis] || origin > worldModel.maxs[axis])
                        view.selectedSpawnInsideWorldBounds = false;
                }
            }
        }
        return view;
    }

    bool HasInvalidCount(const T4::GfxWorld &world)
    {
        return world.indexCount < 0 || world.surfaceCount < 0 || world.planeCount < 0 || world.nodeCount < 0;
    }

    struct T4ComWorldSelection
    {
        const T4::ComWorld *world = nullptr;
        bool ambiguous = false;
    };

    T4ComWorldSelection FindActiveT4ComWorld()
    {
        T4ComWorldSelection selection{};
        if (!DB_IsT4CoopSession() || !ActiveT4Zone())
            return selection;

        const T4::ComWorld *fallback = nullptr;
        const T4::ComWorld *matchingWorld = nullptr;
        const std::string &mapName = s_mapSession.mapName;
        for (const auto *assetInfo : ActiveT4Zone()->m_pools.PoolAssets<T4::AssetComWorld>())
        {
            const T4::ComWorld *world = assetInfo ? assetInfo->Asset() : nullptr;
            if (!world)
                continue;
            if (!fallback)
                fallback = world;

            const bool assetNameMatches = !mapName.empty()
                && !I_stricmp(assetInfo->m_name.c_str(), mapName.c_str());
            const bool worldNameMatches = !mapName.empty() && world->name
                && !I_stricmp(world->name, mapName.c_str());
            if (assetNameMatches || worldNameMatches)
            {
                if (matchingWorld && matchingWorld != world)
                    selection.ambiguous = true;
                matchingWorld = world;
            }
        }
        selection.world = matchingWorld ? matchingWorld : fallback;
        return selection;
    }

    template <typename CullHull>
    bool T4LightRegionIntersectsShape(
        const T4::GfxLightRegion &region,
        CullHull &&cullHull)
    {
        if (!region.hullCount)
            return true;
        if (!region.hulls || region.hullCount > 4096)
            return false;

        for (uint32_t hullIndex = 0; hullIndex < region.hullCount; ++hullIndex)
        {
            const T4::GfxLightRegionHull &sourceHull = region.hulls[hullIndex];
            if (sourceHull.axisCount > 4096 || (sourceHull.axisCount && !sourceHull.axis))
                return false;

            GfxLightRegionHull runtimeHull{};
            std::copy(std::begin(sourceHull.kdopMidPoint), std::end(sourceHull.kdopMidPoint),
                runtimeHull.kdopMidPoint);
            std::copy(std::begin(sourceHull.kdopHalfSize), std::end(sourceHull.kdopHalfSize),
                runtimeHull.kdopHalfSize);
            runtimeHull.axisCount = sourceHull.axisCount;

            std::vector<GfxLightRegionAxis> axes(sourceHull.axisCount);
            for (uint32_t axisIndex = 0; axisIndex < sourceHull.axisCount; ++axisIndex)
            {
                const T4::GfxLightRegionAxis &sourceAxis = sourceHull.axis[axisIndex];
                std::copy(std::begin(sourceAxis.dir), std::end(sourceAxis.dir), axes[axisIndex].dir);
                axes[axisIndex].midPoint = sourceAxis.midPoint;
                axes[axisIndex].halfSize = sourceAxis.halfSize;
            }
            runtimeHull.axis = axes.data();

            if (!cullHull(runtimeHull))
                return true;
        }
        return false;
    }

    uint8_t FindT4PrimaryLightForShape(
        const float *center,
        const float *halfSize,
        float radius,
        bool sphere)
    {
        if (!center || (!sphere && !halfSize) || (sphere && (!std::isfinite(radius) || radius < 0.0f)))
            return 0;

        const T4::GfxWorld *gfxWorld = s_activeWorldView.world;
        const T4ComWorldSelection selection = FindActiveT4ComWorld();
        const T4::ComWorld *comWorld = selection.world;
        if (selection.ambiguous || !gfxWorld || !comWorld || !gfxWorld->lightRegion
            || comWorld->primaryLightCount > UINT8_MAX || !comWorld->primaryLights
            || gfxWorld->primaryLightCount != comWorld->primaryLightCount
            || gfxWorld->sunPrimaryLightIndex >= comWorld->primaryLightCount)
            return 0;

        for (uint32_t axis = 0; axis < 3; ++axis)
        {
            if (!std::isfinite(center[axis]) || (!sphere && (!std::isfinite(halfSize[axis]) || halfSize[axis] < 0.0f)))
                return 0;
        }

        float lightRelativeOrigin[3];
        for (uint32_t lightIndex = gfxWorld->sunPrimaryLightIndex + 1;
            lightIndex < comWorld->primaryLightCount; ++lightIndex)
        {
            const T4::ComPrimaryLight &sourceLight = comWorld->primaryLights[lightIndex];
            if (sourceLight.type != GFX_LIGHT_TYPE_SPOT && sourceLight.type != GFX_LIGHT_TYPE_OMNI)
                continue;

            bool validLight = std::isfinite(sourceLight.radius) && sourceLight.radius >= 0.0f
                && std::isfinite(sourceLight.cosHalfFovExpanded)
                && std::isfinite(sourceLight.rotationLimit);
            for (uint32_t axis = 0; axis < 3; ++axis)
                validLight = validLight && std::isfinite(sourceLight.origin[axis])
                    && std::isfinite(sourceLight.dir[axis]);
            if (!validLight)
                continue;

            ComPrimaryLight runtimeLight{};
            runtimeLight.type = sourceLight.type;
            std::copy(std::begin(sourceLight.color), std::end(sourceLight.color), runtimeLight.color);
            std::copy(std::begin(sourceLight.dir), std::end(sourceLight.dir), runtimeLight.dir);
            std::copy(std::begin(sourceLight.origin), std::end(sourceLight.origin), runtimeLight.origin);
            runtimeLight.radius = sourceLight.radius;
            runtimeLight.cosHalfFovOuter = sourceLight.cosHalfFovOuter;
            runtimeLight.cosHalfFovInner = sourceLight.cosHalfFovInner;
            runtimeLight.cosHalfFovExpanded = sourceLight.cosHalfFovExpanded;
            runtimeLight.rotationLimit = sourceLight.rotationLimit;
            runtimeLight.translationLimit = sourceLight.translationLimit;

            if (sphere
                ? Com_CullSphereFromPrimaryLight(&runtimeLight, center, radius)
                : Com_CullBoxFromPrimaryLight(&runtimeLight, center, halfSize))
                continue;

            for (uint32_t axis = 0; axis < 3; ++axis)
                lightRelativeOrigin[axis] = center[axis] - sourceLight.origin[axis];
            const T4::GfxLightRegion &region = gfxWorld->lightRegion[lightIndex];
            const bool intersects = T4LightRegionIntersectsShape(region,
                [&](const GfxLightRegionHull &hull)
                {
                    return sphere
                        ? R_CullSphereFromLightRegionHull(&hull, lightRelativeOrigin, radius) != 0
                        : R_CullBoxFromLightRegionHull(&hull, lightRelativeOrigin, halfSize) != 0;
                });
            if (intersects)
                return static_cast<uint8_t>(lightIndex);
        }
        return 0;
    }
}

bool DB_T4OatLoadZone(const std::string &fastfilePath, const std::string &worldAssetName, std::string &error)
{
    error.clear();
    if (fastfilePath.empty() || worldAssetName.empty())
    {
        error = "T4 fastfile path and GfxWorld asset name must be provided";
        return false;
    }

    const auto zoneLoadStart = std::chrono::steady_clock::now();
    try
    {
        auto loadedZone = ZoneLoading::LoadZone(fastfilePath, std::nullopt);
        if (!loadedZone)
        {
            error = loadedZone.error();
            return false;
        }

        std::unique_ptr<Zone> candidateZone = std::move(loadedZone.value());
        if (!candidateZone)
        {
            error = "OpenAssetTools returned an empty Zone";
            return false;
        }

        if (candidateZone->m_game_id != GameId::T4)
        {
            error = "OpenAssetTools loaded the fastfile as a non-T4 game";
            return false;
        }

        std::string resolvedWorldName = worldAssetName;
        auto *worldInfo = candidateZone->m_pools.GetAsset<T4::AssetGfxWorld>(resolvedWorldName);
        if (!worldInfo || !worldInfo->Asset())
        {
            // Map content uses either maps/<name> or maps/mp/<name>,
            // independently of the runtime hosting the preview.
            const std::string mapToken = MapTokenFromAssetName(worldAssetName);
            for (const std::string &prefix : { std::string("maps/"), std::string("maps/mp/") })
            {
                const std::string candidateName = prefix + mapToken + ".d3dbsp";
                auto *candidate = candidateZone->m_pools.GetAsset<T4::AssetGfxWorld>(candidateName);
                if (candidate && candidate->Asset())
                {
                    resolvedWorldName = candidateName;
                    worldInfo = candidate;
                    break;
                }
            }
        }
        if (!worldInfo || !worldInfo->Asset())
        {
            error = "OpenAssetTools loaded the Zone but did not expose the requested GfxWorld asset: " + worldAssetName;
            return false;
        }

        const T4::GfxWorld &world = *worldInfo->Asset();
        if (HasInvalidCount(world))
        {
            error = "OpenAssetTools returned a GfxWorld with a negative geometry count";
            return false;
        }
        if ((world.vertexCount && !world.vd.vertices) || (world.indexCount && !world.indices)
            || (world.surfaceCount && !world.dpvs.surfaces) || (world.planeCount && !world.dpvsPlanes.planes)
            || (world.nodeCount && !world.dpvsPlanes.nodes))
        {
            error = "OpenAssetTools returned nonzero GfxWorld counts with missing array pointers";
            return false;
        }

        T4OatGfxWorldView candidateView{};
        candidateView.zone = candidateZone.get();
        candidateView.assetRegistry = &candidateZone->m_pools;
        candidateView.world = &world;
        candidateView.vertices = world.vd.vertices;
        candidateView.indices = world.indices;
        candidateView.surfaces = world.dpvs.surfaces;
        candidateView.planes = world.dpvsPlanes.planes;
        candidateView.nodes = world.dpvsPlanes.nodes;
        candidateView.vertexCount = world.vertexCount;
        candidateView.indexCount = static_cast<uint32_t>(world.indexCount);
        candidateView.surfaceCount = static_cast<uint32_t>(world.surfaceCount);
        candidateView.planeCount = static_cast<uint32_t>(world.planeCount);
        candidateView.nodeCount = static_cast<uint32_t>(world.nodeCount);
        candidateView.assetCount = candidateZone->m_pools.GetTotalAssetCount();
        const auto *comWorldInfo =
            candidateZone->m_pools.GetAsset<T4::AssetComWorld>(resolvedWorldName);
        if (const T4::ComWorld *comWorld = comWorldInfo ? comWorldInfo->Asset() : nullptr;
            comWorld && comWorld->waterCells && comWorld->numWaterCells)
        {
            const auto &bounds = comWorld->waterHeader;
            const int64_t width = int64_t(bounds.maxx) - bounds.minx;
            const int64_t height = int64_t(bounds.maxy) - bounds.miny;
            if (width > 0 && height > 0 && width <= comWorld->numWaterCells
                && comWorld->numWaterCells % width == 0
                && comWorld->numWaterCells / width == height)
            {
                candidateView.waterCells = comWorld->waterCells;
                candidateView.waterMinX = bounds.minx;
                candidateView.waterMinY = bounds.miny;
                candidateView.waterWidth = static_cast<uint32_t>(width);
                candidateView.waterHeight = static_cast<uint32_t>(height);
            }
            else
            {
                Com_PrintWarning(CON_CHANNEL_SYSTEM,
                    "T4 ComWorld '%s' has inconsistent water bounds and cell count.\n",
                    resolvedWorldName.c_str());
            }
        }
        T4OatMapProviderView candidateMapProviderView = BuildMapProviderView(candidateZone->m_pools, resolvedWorldName);

        // Map zones contain references to materials owned by the stock MP
        // common zone. Keep that dependency alive beside the map; a missing
        // or unreadable common zone leaves the existing fallback available.
        T4Zones &zones = ActiveT4Zones();
        const bool multiplayerWorld = resolvedWorldName.find("maps/mp/") == 0;
        const auto commonPath = (std::filesystem::path(fastfilePath).parent_path() / (multiplayerWorld ? "common_mp.ff" : "common.ff")).string();
        if (zones.common && zones.commonPath != commonPath)
        {
            error = "a different T4 common zone is active; restart or release the current T4 map before switching content families";
            return false;
        }
        if (!zones.common)
        {
            try
            {
                const auto directory = std::filesystem::path(fastfilePath).parent_path();
                auto loadDependency = [&](const char *name) -> std::unique_ptr<Zone>
                {
                    auto loaded = ZoneLoading::LoadZone((directory / name).string(), std::nullopt);
                    if (loaded && loaded.value() && loaded.value()->m_game_id == GameId::T4)
                        return std::move(loaded.value());
                    return nullptr;
                };
                if (!zones.codePost) zones.codePost = loadDependency(multiplayerWorld ? "code_post_gfx_mp.ff" : "code_post_gfx.ff");
                if (!zones.localizedCodePost) zones.localizedCodePost = loadDependency(multiplayerWorld ? "localized_code_post_gfx_mp.ff" : "localized_code_post_gfx.ff");
                if (!zones.localizedCommon) zones.localizedCommon = loadDependency(multiplayerWorld ? "localized_common_mp.ff" : "localized_common.ff");
                auto common = ZoneLoading::LoadZone(commonPath, std::nullopt);
                if (common && common.value() && common.value()->m_game_id == GameId::T4)
                {
                    zones.common = std::move(common.value());
                    zones.commonPath = commonPath;
                }
            }
            catch (const std::exception &) { /* The map remains usable with its compatibility fallback. */ }
        }
        zones.commonMatchesMap = zones.common && zones.commonPath == commonPath;
        // A previous map's runtime can still hold converted clips while this
        // replacement is being prepared. Cache the new map under a new epoch.
        ++s_t4XAnimEpoch;
        ActiveT4Zone() = std::move(candidateZone);
        if (!Cmd_FindCommand("wawmodelcheck"))
            Cmd_AddCommandInternal("wawmodelcheck", T4_CheckSkeletalModel_f, &s_t4ModelCheckCommand);
        s_activeWorldView = candidateView;
        s_activeMapProviderView = std::move(candidateMapProviderView);
        for (const auto *assetInfo : ActiveT4Zone()->m_pools.PoolAssets<T4::AssetComWorld>())
        {
            const T4::ComWorld *world = assetInfo ? assetInfo->Asset() : nullptr;
            if (!world)
                continue;
            const auto &bounds = world->waterHeader;
            Com_Printf(CON_CHANNEL_SYSTEM,
                "T4 ComWorld water '%s': bounds (%d, %d) to (%d, %d), %u cells (%s).\n",
                world->name ? world->name : "<unnamed>", bounds.minx, bounds.miny,
                bounds.maxx, bounds.maxy, world->numWaterCells,
                world->waterCells ? "present" : "null");
        }
        Com_Printf(CON_CHANNEL_SYSTEM,
            "T4 OAT zone load '%s': %u map assets and dependencies prepared in %.2f ms.\n",
            resolvedWorldName.c_str(), candidateView.assetCount,
            std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - zoneLoadStart).count());
        return true;
    }
    catch (const std::exception &exception)
    {
        error = exception.what();
        return false;
    }
    catch (...)
    {
        error = "OpenAssetTools raised an unknown exception while loading the T4 fastfile";
        return false;
    }
}

bool DB_T4OatLoadFrontend(const std::string &wawInstallPath, std::string &error)
{
    error.clear();
    if (wawInstallPath.empty())
    {
        error = "World at War installation path is empty";
        return false;
    }

    try
    {
        namespace fs = std::filesystem;
        const fs::path zoneDirectory = fs::path(wawInstallPath) / "zone" / "english";
        const fs::path uiPath = zoneDirectory / "ui.ff";
        auto loadZone = [&](const fs::path &path, bool required, std::unique_ptr<Zone> &destination) -> bool
        {
            auto loaded = ZoneLoading::LoadZone(path.string(), std::nullopt);
            if (!loaded || !loaded.value() || loaded.value()->m_game_id != GameId::T4)
            {
                if (required)
                    error = loaded ? "OpenAssetTools did not return a T4 Zone for " + path.string() : loaded.error();
                return !required;
            }
            destination = std::move(loaded.value());
            return true;
        };

        T4FrontendZones candidate{};
        candidate.installPath = fs::absolute(wawInstallPath).lexically_normal().string();
        if (!loadZone(uiPath, true, candidate.ui))
            return false;
        if (!loadZone(zoneDirectory / "ui_mp.ff", true, candidate.uiMp))
        {
            error = "World at War ui_mp.ff is required to initialize its multiplayer HUD";
            return false;
        }

        // WaW menu materials and fonts reference shared assets in these zones.
        // Keep each zone alive so the menu bridge can resolve those references
        // without registering T4 assets in the CoD4 database.
        loadZone(zoneDirectory / "common.ff", false, candidate.common);
        loadZone(zoneDirectory / "localized_common.ff", false, candidate.localizedCommon);
        loadZone(zoneDirectory / "common_mp.ff", false, candidate.commonMp);
        loadZone(zoneDirectory / "localized_common_mp.ff", false, candidate.localizedCommonMp);
        loadZone(zoneDirectory / "code_post_gfx.ff", false, candidate.codePost);
        loadZone(zoneDirectory / "localized_code_post_gfx.ff", false, candidate.localizedCodePost);

        T4FrontendZones &active = ActiveT4FrontendZones();
        DB_T4OatResetFrontendUi();
        active = std::move(candidate);
        InitializeWaWMenuCompatibilityDvars();
        Com_Printf(CON_CHANNEL_SYSTEM,
            "Loaded World at War UI zone and shared frontend assets from '%s'.\n", active.installPath.c_str());
        return true;
    }
    catch (const std::exception &exception)
    {
        error = exception.what();
        return false;
    }
    catch (...)
    {
        error = "OpenAssetTools raised an unknown exception while loading the WaW frontend";
        return false;
    }
}

bool DB_T4OatFrontendLoaded()
{
    return ActiveT4FrontendZones().ui != nullptr;
}

bool DB_T4OatLoadMultiplayerHudAssets(const std::string &wawInstallPath, std::string &error)
{
    error.clear();
    if (wawInstallPath.empty())
    {
        error = "World at War installation path is empty";
        return false;
    }

    T4FrontendZones &active = ActiveT4FrontendZones();
    if (active.uiMp)
        return true;

    try
    {
        namespace fs = std::filesystem;
        const fs::path zoneDirectory = fs::path(wawInstallPath) / "zone" / "english";
        auto loadZone = [&](const fs::path &path, bool required, std::unique_ptr<Zone> &destination) -> bool
        {
            auto loaded = ZoneLoading::LoadZone(path.string(), std::nullopt);
            if (!loaded || !loaded.value() || loaded.value()->m_game_id != GameId::T4)
            {
                if (required)
                    error = loaded ? "OpenAssetTools did not return a T4 Zone for " + path.string() : loaded.error();
                return !required;
            }
            destination = std::move(loaded.value());
            return true;
        };

        std::unique_ptr<Zone> uiMp;
        if (!loadZone(zoneDirectory / "ui_mp.ff", true, uiMp))
            return false;

        std::unique_ptr<Zone> commonMp;
        std::unique_ptr<Zone> localizedCommonMp;
        std::unique_ptr<Zone> codePost;
        std::unique_ptr<Zone> localizedCodePost;
        loadZone(zoneDirectory / "common_mp.ff", false, commonMp);
        loadZone(zoneDirectory / "localized_common_mp.ff", false, localizedCommonMp);
        loadZone(zoneDirectory / "code_post_gfx_mp.ff", false, codePost);
        loadZone(zoneDirectory / "localized_code_post_gfx_mp.ff", false, localizedCodePost);

        active.installPath = fs::absolute(wawInstallPath).lexically_normal().string();
        active.uiMp = std::move(uiMp);
        active.commonMp = std::move(commonMp);
        active.localizedCommonMp = std::move(localizedCommonMp);
        if (!active.codePost) active.codePost = std::move(codePost);
        if (!active.localizedCodePost) active.localizedCodePost = std::move(localizedCodePost);
        InitializeWaWMenuCompatibilityDvars();
        Com_Printf(CON_CHANNEL_SYSTEM, "Loaded World at War multiplayer HUD assets from '%s'.\n",
            active.installPath.c_str());
        return true;
    }
    catch (const std::exception &exception)
    {
        error = exception.what();
        return false;
    }
    catch (...)
    {
        error = "OpenAssetTools raised an unknown exception while loading the World at War multiplayer HUD";
        return false;
    }
}

const T4::MenuList *DB_T4OatFindFrontendMenuList(const char *name)
{
    if (!name || !*name) return nullptr;
    const T4FrontendZones &zones = ActiveT4FrontendZones();
    // World at War's multiplayer HUD list is stored in common_mp.ff rather
    // than ui_mp.ff. Both zones are loaded by the shared frontend asset path.
    const Zone *candidates[] = { zones.uiMp.get(), zones.commonMp.get(), zones.ui.get(),
        zones.common.get(), zones.localizedCommon.get() };
    for (const Zone *zone : candidates)
    {
        const auto *asset = zone ? zone->m_pools.GetAsset<T4::AssetMenuList>(name) : nullptr;
        if (asset && asset->Asset()) return asset->Asset();
    }
    return nullptr;
}

const T4::Font_s *DB_T4OatFindFrontendFont(const char *name)
{
    if (!name || !*name) return nullptr;
    const T4FrontendZones &zones = ActiveT4FrontendZones();
    const Zone *candidates[] = { zones.uiMp.get(), zones.ui.get(), zones.commonMp.get(),
        zones.localizedCommonMp.get(), zones.common.get(), zones.localizedCommon.get(),
        zones.localizedCodePost.get(), zones.codePost.get() };
    for (const Zone *zone : candidates)
    {
        const auto *asset = zone ? zone->m_pools.GetAsset<T4::AssetFont>(name) : nullptr;
        if (asset && asset->Asset()) return asset->Asset();
    }
    return nullptr;
}

const char *DB_T4OatFindFrontendLocalizeValue(const char *name)
{
    if (!name || !*name) return nullptr;
    const T4FrontendZones &zones = ActiveT4FrontendZones();
    const Zone *candidates[] = { zones.localizedCommonMp.get(), zones.uiMp.get(), zones.localizedCommon.get(),
        zones.ui.get(), zones.commonMp.get(), zones.common.get(), zones.localizedCodePost.get(), zones.codePost.get() };
    for (const Zone *zone : candidates)
    {
        const auto *asset = zone ? zone->m_pools.GetAsset<T4::AssetLocalize>(name) : nullptr;
        if (asset && asset->Asset()) return asset->Asset()->value;
    }
    return nullptr;
}

const T4::Material *DB_T4OatFindFrontendMaterial(const char *name)
{
    if (!name || !*name) return nullptr;
    if (*name == ',') ++name;
    const T4FrontendZones &zones = ActiveT4FrontendZones();
    const Zone *candidates[] = { zones.uiMp.get(), zones.ui.get(), zones.commonMp.get(),
        zones.localizedCommonMp.get(), zones.common.get(), zones.localizedCommon.get(),
        zones.localizedCodePost.get(), zones.codePost.get() };
    for (const Zone *zone : candidates)
    {
        const auto *asset = zone ? zone->m_pools.GetAsset<T4::AssetMaterial>(name) : nullptr;
        const auto *material = asset ? asset->Asset() : nullptr;
        if (material && material->info.name && material->info.name[0] != ','
            && material->textureTable && material->textureCount)
            return material;
    }
    return nullptr;
}

const T4::GfxImage *DB_T4OatFindFrontendImage(const char *name)
{
    if (!name || !*name) return nullptr;
    if (*name == ',') ++name;
    const T4FrontendZones &zones = ActiveT4FrontendZones();
    const Zone *candidates[] = { zones.uiMp.get(), zones.ui.get(), zones.commonMp.get(),
        zones.localizedCommonMp.get(), zones.common.get(), zones.localizedCommon.get(),
        zones.localizedCodePost.get(), zones.codePost.get() };
    for (const Zone *zone : candidates)
    {
        const auto *asset = zone ? zone->m_pools.GetAsset<T4::AssetImage>(name) : nullptr;
        if (asset && asset->Asset()) return asset->Asset();
    }
    return nullptr;
}

const void *DB_T4OatFindFrontendRawFile(const char *name, size_t *length)
{
    if (length)
        *length = 0;
    if (!name || !*name)
        return nullptr;

    const T4FrontendZones &zones = ActiveT4FrontendZones();
    const Zone *candidates[] = { zones.uiMp.get(), zones.ui.get(), zones.commonMp.get(),
        zones.localizedCommonMp.get(), zones.common.get(), zones.localizedCommon.get(),
        zones.localizedCodePost.get(), zones.codePost.get() };
    for (const Zone *zone : candidates)
    {
        const auto *asset = zone ? zone->m_pools.GetAsset<T4::AssetRawFile>(name) : nullptr;
        const auto *file = asset ? asset->Asset() : nullptr;
        if (!file || !file->buffer || file->len <= 0)
            continue;
        if (length)
            *length = static_cast<size_t>(file->len);
        return file->buffer;
    }
    return nullptr;
}

bool T4OatGfxWorldView::GetWaterCellNeighbors(int sampleX, int sampleY,
    const T4::ComWaterCell *(&cells)[4]) const
{
    for (auto &cell : cells)
        cell = nullptr;
    if (!waterCells)
        return false;

    constexpr int samplesPerCell = 16;
    const int64_t localX = int64_t(sampleX) - int64_t(waterMinX) * samplesPerCell;
    const int64_t localY = int64_t(sampleY) - int64_t(waterMinY) * samplesPerCell;
    if (localX < 0 || localY < 0)
        return false;
    const auto x = static_cast<uint32_t>(localX / samplesPerCell);
    const auto y = static_cast<uint32_t>(localY / samplesPerCell);
    if (x >= waterWidth || y >= waterHeight)
        return false;

    const size_t index = size_t(y) * waterWidth + x;
    const size_t east = x + 1 < waterWidth ? 1 : 0;
    const size_t north = y + 1 < waterHeight ? waterWidth : 0;
    cells[0] = waterCells + index;
    cells[1] = cells[0] + east;
    cells[2] = cells[0] + north;
    cells[3] = east && north ? cells[2] + east : cells[0];
    return true;
}

const T4OatGfxWorldView *DB_T4OatGetWorldView()
{
    return s_activeWorldView.world ? &s_activeWorldView : nullptr;
}

bool DB_T4OatCopyLightGrid(GfxLightGrid *lightGrid)
{
    const T4::GfxWorld *world = s_activeWorldView.world;
    if (!lightGrid || !world)
        return false;

    static_assert(sizeof(T4::GfxLightGrid) == sizeof(GfxLightGrid), "T4 light grid layout differs");
    static_assert(sizeof(T4::GfxLightGridEntry) == sizeof(GfxLightGridEntry), "T4 light grid entry differs");
    static_assert(sizeof(T4::GfxLightGridColors) == sizeof(GfxLightGridColors), "T4 light grid colors differ");
    static_assert(offsetof(T4::GfxLightGrid, rawRowData) == offsetof(GfxLightGrid, rawRowData), "T4 grid row layout differs");
    std::memcpy(lightGrid, &world->lightGrid, sizeof(*lightGrid));
    return lightGrid->entries && lightGrid->colors && lightGrid->rowDataStart && lightGrid->rawRowData
        && lightGrid->entryCount && lightGrid->colorCount;
}

const T4::XModel *DB_T4OatFindXModel(const char *name)
{
    if (!name || !*name || !ActiveT4Zone()) return nullptr;
    if (*name == ',') ++name;
    const T4::XModel *incomplete = nullptr;
    auto find = [&](const Zone *zone) -> const T4::XModel *
    {
        const auto *asset = zone ? zone->m_pools.GetAsset<T4::AssetXModel>(name) : nullptr;
        const auto *model = asset ? asset->Asset() : nullptr;
        if (!model) return nullptr;
        if (!incomplete) incomplete = model;
        return model->surfs && model->numsurfs && model->numLods ? model : nullptr;
    };
    const T4Zones &zones = ActiveT4Zones();
    if (const auto *model = find(zones.map.get())) return model;
    if (zones.commonMatchesMap)
    {
        if (const auto *model = find(zones.common.get())) return model;
        if (const auto *model = find(zones.localizedCommon.get())) return model;
    }
    if (const auto *model = find(zones.localizedCodePost.get())) return model;
    if (const auto *model = find(zones.codePost.get())) return model;
    return incomplete;
}

const T4::WeaponDef *DB_T4OatFindWeapon(const char *name)
{
    if (!name || !*name || !ActiveT4Zone()) return nullptr;

    const T4Zones &zones = ActiveT4Zones();
    const Zone *candidates[] = { zones.map.get(), zones.commonMatchesMap ? zones.common.get() : nullptr,
        zones.commonMatchesMap ? zones.localizedCommon.get() : nullptr, zones.localizedCodePost.get(), zones.codePost.get() };
    for (const Zone *zone : candidates)
    {
        if (!zone) continue;
        const auto *asset = zone->m_pools.GetAsset<T4::AssetWeapon>(name);
        const auto *weapon = asset ? asset->Asset() : nullptr;
        if (weapon && weapon->szInternalName && !I_stricmp(weapon->szInternalName, name))
            return weapon;

        // Retail scripts contain names such as "Stielhandgranate" while
        // fastfile assets are commonly lowercase. Keep the normal pool lookup
        // fast, then use the native internal name as the case-insensitive key.
        for (const auto *assetInfo : zone->m_pools.PoolAssets<T4::AssetWeapon>())
        {
            if (!assetInfo || assetInfo->IsReference()) continue;
            const auto *candidate = assetInfo->Asset();
            if (candidate && candidate->szInternalName && !I_stricmp(candidate->szInternalName, name))
                return candidate;
        }
    }
    return nullptr;
}

bool DB_T4OatGetWeaponImpactType(const char *name, int *impactType)
{
    if (!name || !*name || !impactType || !DB_IsT4CoopSession())
        return false;

    const T4::WeaponDef *weapon = DB_T4OatFindWeapon(name);
    if (!weapon)
        return false;

    *impactType = static_cast<int>(weapon->impactType);
    return true;
}

static const T4::FxImpactEntry *DB_T4OatFindImpactEntry(const uint32_t row)
{
    // T4 has 16 impact profiles. Several weapon impact types use separate
    // entries for entry, exit, and flesh effects, so this is larger than the
    // T4 WeaponDef IMPACT_TYPE_NUM enum.
    constexpr uint32_t T4_IMPACT_FX_ROW_COUNT = 16;
    static_assert(sizeof(T4::FxImpactEntry) == 35 * sizeof(void *));
    if (row >= T4_IMPACT_FX_ROW_COUNT || !DB_IsT4CoopSession())
        return nullptr;

    auto find = [row](const Zone *zone) -> const T4::FxImpactEntry *
    {
        if (!zone)
            return nullptr;

        const auto *asset = zone->m_pools.GetAsset<T4::AssetImpactFx>("");
        const T4::FxImpactTable *table = asset ? asset->Asset() : nullptr;
        if ((!table || !table->table))
        {
            for (const auto *candidate : zone->m_pools.PoolAssets<T4::AssetImpactFx>())
            {
                if (!candidate || candidate->IsReference())
                    continue;
                table = candidate->Asset();
                if (table && table->table)
                    break;
            }
        }
        return table && table->table ? &table->table[row] : nullptr;
    };

    const T4Zones &zones = ActiveT4Zones();
    const Zone *candidates[] = { zones.map.get(), zones.commonMatchesMap ? zones.common.get() : nullptr,
        zones.commonMatchesMap ? zones.localizedCommon.get() : nullptr, zones.localizedCodePost.get(), zones.codePost.get() };
    for (const Zone *zone : candidates)
        if (const T4::FxImpactEntry *entry = find(zone))
            return entry;
    return nullptr;
}

bool DB_T4OatGetImpactEffectName(const uint32_t row, const uint32_t surfaceType,
    const uint32_t fleshType, const char **effectName)
{
    if (!effectName || surfaceType >= 29 || fleshType >= 4)
        return false;
    *effectName = nullptr;

    const T4::FxImpactEntry *entry = DB_T4OatFindImpactEntry(row);
    if (!entry)
        return false;

    const T4::FxEffectDef *effect = surfaceType == 7
        ? entry->flesh[fleshType]
        : entry->nonflesh[surfaceType];
    if (effect)
        *effectName = effect->name;
    return true;
}

T4OatWeaponScriptMetadataStatus DB_T4OatGetWeaponScriptMetadata(
    const char *name, T4OatWeaponScriptMetadata &metadata)
{
    static constexpr const char *weaponTypeNames[] = {
        "bullet", "grenade", "projectile", "binoculars", "gas", "bomb", "mine"
    };
    static constexpr const char *weaponClassNames[] = {
        "rifle", "mg", "smg", "spread", "pistol", "grenade", "rocketlauncher", "turret", "non-player", "gas", "item"
    };
    static constexpr const char *inventoryTypeNames[] = {
        "primary", "offhand", "item", "altmode"
    };
    static constexpr const char *fireTypeNames[] = {
        "fullauto", "singleshot", "burstfire2", "burstfire3", "burstfire4"
    };
    static_assert(sizeof(weaponTypeNames) / sizeof(weaponTypeNames[0]) == T4::WEAPTYPE_NUM);
    static_assert(sizeof(weaponClassNames) / sizeof(weaponClassNames[0]) == T4::WEAPCLASS_NUM);
    static_assert(sizeof(inventoryTypeNames) / sizeof(inventoryTypeNames[0]) == T4::WEAPINVENTORY_NUM);
    static_assert(sizeof(fireTypeNames) / sizeof(fireTypeNames[0]) == T4::WEAPON_FIRETYPE_NUM);

    metadata = {};
    const T4::WeaponDef *weapon = DB_T4OatFindWeapon(name);
    if (!weapon)
        return T4OatWeaponScriptMetadataStatus::NOT_FOUND;

    const int type = static_cast<int>(weapon->weapType);
    const int weaponClass = static_cast<int>(weapon->weapClass);
    const int inventoryType = static_cast<int>(weapon->inventoryType);
    const int fireType = static_cast<int>(weapon->fireType);
    const int clipType = static_cast<int>(weapon->clipType);
    if (type < 0 || type >= T4::WEAPTYPE_NUM
        || weaponClass < 0 || weaponClass >= T4::WEAPCLASS_NUM
        || inventoryType < 0 || inventoryType >= T4::WEAPINVENTORY_NUM
        || fireType < 0 || fireType >= T4::WEAPON_FIRETYPE_NUM
        || clipType < 0 || clipType >= T4::WEAPON_CLIPTYPE_NUM)
        return T4OatWeaponScriptMetadataStatus::INVALID;

    metadata.weaponType = weaponTypeNames[type];
    metadata.weaponClass = weaponClassNames[weaponClass];
    metadata.inventoryType = inventoryTypeNames[inventoryType];
    metadata.fireType = fireTypeNames[fireType];
    metadata.clipType = clipType;
    metadata.clipSize = weapon->iClipSize;
    metadata.startAmmo = weapon->iStartAmmo;
    metadata.maxAmmo = weapon->iMaxAmmo;
    metadata.semiAuto = weapon->fireType == T4::WEAPON_FIRETYPE_SINGLESHOT;
    metadata.boltAction = weapon->bBoltAction != 0;
    return T4OatWeaponScriptMetadataStatus::VALID;
}

bool DB_T4OatGetWeaponGameplayData(const char *name, T4OatWeaponGameplayData &data)
{
    data = {};
    if (DB_T4OatGetWeaponScriptMetadata(name, data.script) != T4OatWeaponScriptMetadataStatus::VALID)
        return false;

    const T4::WeaponDef *weapon = DB_T4OatFindWeapon(name);
    // Authored scripted artillery can use a non-player weapon with no ammo pool.
    const bool requiresAmmoPool = weapon && weapon->weapClass != T4::WEAPCLASS_TURRET
        && weapon->weapClass != T4::WEAPCLASS_NON_PLAYER;
    if (!weapon || !weapon->szInternalName || !*weapon->szInternalName
        || (requiresAmmoPool && (!weapon->szAmmoName || !*weapon->szAmmoName
            || !weapon->szClipName || !*weapon->szClipName))
        || I_stricmp(weapon->szInternalName, name))
    {
        return false;
    }

    const T4Zones &zones = ActiveT4Zones();
    const Zone *candidates[] = { zones.map.get(), zones.commonMatchesMap ? zones.common.get() : nullptr,
        zones.commonMatchesMap ? zones.localizedCommon.get() : nullptr,
        zones.localizedCodePost.get(), zones.codePost.get() };
    for (const Zone *zone : candidates)
    {
        if (!zone) continue;
        for (const auto *assetInfo : zone->m_pools.PoolAssets<T4::AssetWeapon>())
        {
            if (!assetInfo || assetInfo->IsReference() || assetInfo->Asset() != weapon)
                continue;
            const Zone *sourceZone = assetInfo->m_zone ? assetInfo->m_zone : zone;
            data.sourceZoneName = sourceZone->m_name;
            break;
        }
        if (!data.sourceZoneName.empty()) break;
    }

    data.internalName = weapon->szInternalName;
    data.accuracyGraphNames[0] = weapon->aiVsAiAccuracyGraphName;
    data.accuracyGraphNames[1] = weapon->aiVsPlayerAccuracyGraphName;
    const T4::vec2_t *graphs[] = {weapon->aiVsAiAccuracyGraphKnots, weapon->aiVsPlayerAccuracyGraphKnots};
    const int knotCounts[] = {weapon->aiVsAiAccuracyGraphKnotCount, weapon->aiVsPlayerAccuracyGraphKnotCount};
    for (size_t graph = 0; graph < std::size(graphs); ++graph)
    {
        if (!graphs[graph] || knotCounts[graph] < 2 || knotCounts[graph] > 16)
            continue;
        auto &knots = data.accuracyGraphs[graph];
        for (int i = 0; i < knotCounts[graph]; ++i)
        {
            const auto &point = graphs[graph][i];
            if (!std::isfinite(point.x) || !std::isfinite(point.y) || point.x < 0.0f || point.x > 1.0f
                || point.y < 0.0f || point.y > 1.0f || (!knots.empty() && point.x <= knots.back()[0]))
            {
                knots.clear();
                break;
            }
            knots.push_back({point.x, point.y});
        }
        if (!knots.empty() && (knots.front()[0] != 0.0f || knots.back()[0] != 1.0f))
            knots.clear();
    }
    data.displayName = weapon->szDisplayName ? weapon->szDisplayName : weapon->szInternalName;
    // Fixed WaW turret weapon definitions have no player ammo pool or clip.
    // Represent those absent names as stable empty strings for IW3 indexing.
    data.ammoName = weapon->szAmmoName ? weapon->szAmmoName : "";
    data.clipName = weapon->szClipName ? weapon->szClipName : "";
    data.sharedAmmoCapName = weapon->szSharedAmmoCapName ? weapon->szSharedAmmoCapName : "";
    data.ammoCounterClip = static_cast<int>(weapon->ammoCounterClip);
    data.altWeaponName = weapon->szAltWeaponName ? weapon->szAltWeaponName : "";
    data.useHintString = weapon->szUseHintString ? weapon->szUseHintString : "";
    data.dropHintString = weapon->dropHintString ? weapon->dropHintString : "";
    auto canonicalAssetName = [](const char *assetName) -> const char *
    {
        return assetName && assetName[0] == ',' ? assetName + 1 : (assetName ? assetName : "");
    };
    auto modelName = [&](const T4::XModel *model) -> const char *
    {
        return canonicalAssetName(model ? model->name : nullptr);
    };
    auto effectName = [&](const T4::FxEffectDef *effect) -> const char *
    {
        return canonicalAssetName(effect ? effect->name : nullptr);
    };
    auto soundName = [&](const T4::SndAliasCustom &alias) -> const char *
    {
        // Both alternatives begin with the alias name pointer. OAT may retain
        // either the resolved list or its unresolved name wrapper here.
        return canonicalAssetName(alias.sound ? alias.sound->aliasName : nullptr);
    };
    auto copyFlameTable = [&](const T4::FlameTable *table, T4OatFlameTableData &out)
    {
        out = {};
        if (!table) return;
        out.source = table;
        out.name = table->name ? table->name : "";
        const T4::Material *materials[] = {
            table->fire, table->smoke, table->heat, table->drips,
            table->streamFuel, table->streamFuel2, table->streamFlame, table->streamFlame2
        };
        for (size_t i = 0; i < std::size(materials); ++i)
        {
            out.materialAssets[i] = materials[i];
            out.materials[i] = materials[i] && materials[i]->info.name ? materials[i]->info.name : "";
        }
        out.sounds[0] = soundName(table->flameOffLoopSound);
        out.sounds[1] = soundName(table->flameIgniteSound);
        out.sounds[2] = soundName(table->flameOnLoopSound);
        out.sounds[3] = soundName(table->flameCooldownSound);
        out.streamChunkMaxSize = table->flameVar_streamChunkMaxSize;
        out.streamChunkSpeed = table->flameVar_streamChunkSpeed;
        out.streamChunkDuration = table->flameVar_streamChunkDuration;
        out.streamFuelLength = table->flameVar_streamFuelLength;
        out.streamFuelNumSegments = table->flameVar_streamFuelNumSegments;
        out.streamFuelSizeStart = table->flameVar_streamFuelSizeStart;
        out.streamFuelSizeEnd = table->flameVar_streamFuelSizeEnd;
        out.streamFuelAnimLoopTime = table->flameVar_streamFuelAnimLoopTime;
        out.streamFlameLength = table->flameVar_streamFlameLength;
        out.streamFlameNumSegments = table->flameVar_streamFlameNumSegments;
        out.streamFlameSizeStart = table->flameVar_streamFlameSizeStart;
        out.streamFlameSizeEnd = table->flameVar_streamFlameSizeEnd;
        out.streamFlameAnimLoopTime = table->flameVar_streamFlameAnimLoopTime;
        out.collisionSpeedScale = table->flameVar_collisionSpeedScale;
        out.collisionVolumeScale = table->flameVar_collisionVolumeScale;
    };
    data.viewModelNames.reserve(std::size(weapon->gunXModel));
    data.worldModelNames.reserve(std::size(weapon->worldModel));
    for (const T4::XModel *model : weapon->gunXModel)
        data.viewModelNames.push_back(modelName(model));
    data.handModelName = modelName(weapon->handXModel);
    for (const T4::XModel *model : weapon->worldModel)
        data.worldModelNames.push_back(modelName(model));
    data.viewFlashEffectName = effectName(weapon->viewFlashEffect);
    data.worldFlashEffectName = effectName(weapon->worldFlashEffect);
    data.viewShellEjectEffectName = effectName(weapon->viewShellEjectEffect);
    data.worldShellEjectEffectName = effectName(weapon->worldShellEjectEffect);
    data.viewLastShotEjectEffectName = effectName(weapon->viewLastShotEjectEffect);
    data.worldLastShotEjectEffectName = effectName(weapon->worldLastShotEjectEffect);
    data.fireSoundName = soundName(weapon->fireSound);
    data.fireSoundPlayerName = soundName(weapon->fireSoundPlayer);
    data.lastShotSoundName = soundName(weapon->fireLastSound);
    data.lastShotSoundPlayerName = soundName(weapon->fireLastSoundPlayer);
    data.emptyFireSoundName = soundName(weapon->emptyFireSound);
    data.emptyFireSoundPlayerName = soundName(weapon->emptyFireSoundPlayer);
    data.reloadSoundName = soundName(weapon->reloadSound);
    data.reloadSoundPlayerName = soundName(weapon->reloadSoundPlayer);
    data.reloadEmptySoundName = soundName(weapon->reloadEmptySound);
    data.reloadEmptySoundPlayerName = soundName(weapon->reloadEmptySoundPlayer);
    data.reloadStartSoundName = soundName(weapon->reloadStartSound);
    data.reloadStartSoundPlayerName = soundName(weapon->reloadStartSoundPlayer);
    data.reloadEndSoundName = soundName(weapon->reloadEndSound);
    data.reloadEndSoundPlayerName = soundName(weapon->reloadEndSoundPlayer);
    data.raiseSoundName = soundName(weapon->raiseSound);
    data.raiseSoundPlayerName = soundName(weapon->raiseSoundPlayer);
    data.firstRaiseSoundName = soundName(weapon->firstRaiseSound);
    data.firstRaiseSoundPlayerName = soundName(weapon->firstRaiseSoundPlayer);
    data.putawaySoundName = soundName(weapon->putawaySound);
    data.putawaySoundPlayerName = soundName(weapon->putawaySoundPlayer);
    data.meleeSwipeSoundName = soundName(weapon->meleeSwipeSound);
    data.meleeSwipeSoundPlayerName = soundName(weapon->meleeSwipeSoundPlayer);
    data.meleeHitSoundName = soundName(weapon->meleeHitSound);
    data.pickupSoundName = soundName(weapon->pickupSound);
    data.pickupSoundPlayerName = soundName(weapon->pickupSoundPlayer);
    data.ammoPickupSoundName = soundName(weapon->ammoPickupSound);
    data.ammoPickupSoundPlayerName = soundName(weapon->ammoPickupSoundPlayer);
    data.reticleCenterMaterialName = weapon->reticleCenter && weapon->reticleCenter->info.name
        ? weapon->reticleCenter->info.name : "";
    data.reticleSideMaterialName = weapon->reticleSide && weapon->reticleSide->info.name
        ? weapon->reticleSide->info.name : "";
    copyFlameTable(weapon->flameTableFirstPersonPtr, data.flameTableFirstPerson);
    copyFlameTable(weapon->flameTableThirdPersonPtr, data.flameTableThirdPerson);
    data.animationNames.assign(std::begin(weapon->szXAnims), std::end(weapon->szXAnims));
    data.locationDamageMultipliers.assign(std::begin(weapon->locationDamageMultipliers),
        std::end(weapon->locationDamageMultipliers));
    data.playerAnimType = weapon->playerAnimType;
    data.penetrateType = static_cast<int>(weapon->penetrateType);
    data.impactType = static_cast<int>(weapon->impactType);
    data.offhandClass = static_cast<int>(weapon->offhandClass);
    data.stance = static_cast<int>(weapon->stance);
    data.sharedAmmoCap = weapon->iSharedAmmoCap;
    data.shotCount = weapon->shotCount;
    data.damage = weapon->damage;
    data.unlimitedAmmo = weapon->unlimitedAmmo != 0;
    data.playerDamage = weapon->playerDamage;
    data.meleeDamage = weapon->iMeleeDamage;
    data.damageType = weapon->iDamageType;
    // The T4 field table and retail pel1a definition encode these two
    // four-byte fields as floats (the authentic value 300.0 is 0x43960000),
    // although the legacy OAT C++ WeaponDef declares them as int. Decode at
    // the T4 boundary so gameplay receives milliseconds rather than the
    // float's integer bit pattern.
    auto decodeDamageTime = [](int raw) -> int
    {
        if (raw >= 0 && raw <= 60000) return raw;
        float authored = 0.0f;
        static_assert(sizeof(authored) == sizeof(raw));
        std::memcpy(&authored, &raw, sizeof(authored));
        if (std::isfinite(authored) && authored >= 0.0f && authored <= 60000.0f)
            return static_cast<int>(std::lround(authored));
        return raw;
    };
    data.damageDuration = decodeDamageTime(weapon->damageDuration);
    data.damageInterval = decodeDamageTime(weapon->damageInterval);
    data.fireDelay = weapon->iFireDelay;
    data.meleeDelay = weapon->iMeleeDelay;
    data.meleeChargeDelay = weapon->meleeChargeDelay;
    data.fireTime = weapon->iFireTime;
    data.rechamberTime = weapon->iRechamberTime;
    data.rechamberBoltTime = weapon->iRechamberBoltTime;
    data.meleeTime = weapon->iMeleeTime;
    data.meleeChargeTime = weapon->meleeChargeTime;
    data.reloadTime = weapon->iReloadTime;
    data.reloadEmptyTime = weapon->iReloadEmptyTime;
    data.reloadAddTime = weapon->iReloadAddTime;
    data.reloadStartTime = weapon->iReloadStartTime;
    data.reloadStartAddTime = weapon->iReloadStartAddTime;
    data.reloadEndTime = weapon->iReloadEndTime;
    data.dropTime = weapon->iDropTime;
    data.raiseTime = weapon->iRaiseTime;
    data.altDropTime = weapon->iAltDropTime;
    data.altRaiseTime = weapon->iAltRaiseTime;
    data.quickDropTime = weapon->quickDropTime;
    data.quickRaiseTime = weapon->quickRaiseTime;
    data.firstRaiseTime = weapon->iFirstRaiseTime;
    data.emptyRaiseTime = weapon->iEmptyRaiseTime;
    data.emptyDropTime = weapon->iEmptyDropTime;
    data.adsTransInTime = weapon->iAdsTransInTime;
    data.adsTransOutTime = weapon->iAdsTransOutTime;
    data.reloadAmmoAdd = weapon->iReloadAmmoAdd;
    data.reloadStartAdd = weapon->iReloadStartAdd;
    data.dropAmmoMin = weapon->iDropAmmoMin;
    data.dropAmmoMax = weapon->iDropAmmoMax;
    data.minDamage = weapon->minDamage;
    data.minPlayerDamage = weapon->minPlayerDamage;
    data.maxDamageRange = weapon->fMaxDamageRange;
    data.minDamageRange = weapon->fMinDamageRange;
    data.autoAimRange = weapon->autoAimRange;
    data.aimAssistRange = weapon->aimAssistRange;
    data.aimAssistRangeAds = weapon->aimAssistRangeAds;
    data.aimPadding = weapon->aimPadding;
    data.enemyCrosshairRange = weapon->enemyCrosshairRange;
    data.moveSpeedScale = weapon->moveSpeedScale;
    data.adsMoveSpeedScale = weapon->adsMoveSpeedScale;
    data.sprintDurationScale = weapon->sprintDurationScale;
    data.adsZoomFov = weapon->fAdsZoomFov;
    data.adsZoomInFrac = weapon->fAdsZoomInFrac;
    data.adsZoomOutFrac = weapon->fAdsZoomOutFrac;
    data.hipSpreadStandMin = weapon->fHipSpreadStandMin;
    data.hipSpreadDuckedMin = weapon->fHipSpreadDuckedMin;
    data.hipSpreadProneMin = weapon->fHipSpreadProneMin;
    data.hipSpreadStandMax = weapon->hipSpreadStandMax;
    data.hipSpreadDuckedMax = weapon->hipSpreadDuckedMax;
    data.hipSpreadProneMax = weapon->hipSpreadProneMax;
    data.hipSpreadDecayRate = weapon->fHipSpreadDecayRate;
    data.hipSpreadFireAdd = weapon->fHipSpreadFireAdd;
    data.hipSpreadTurnAdd = weapon->fHipSpreadTurnAdd;
    data.hipSpreadMoveAdd = weapon->fHipSpreadMoveAdd;
    data.adsSpread = weapon->fAdsSpread;
    data.adsAimPitch = weapon->fAdsAimPitch;
    data.adsCrosshairInFrac = weapon->fAdsCrosshairInFrac;
    data.adsCrosshairOutFrac = weapon->fAdsCrosshairOutFrac;
    data.rifleBullet = weapon->bRifleBullet != 0;
    data.armorPiercing = weapon->armorPiercing != 0;
    data.boltAction = weapon->bBoltAction != 0;
    data.aimDownSight = weapon->aimDownSight != 0;
    data.rechamberWhileAds = weapon->bRechamberWhileAds != 0;
    data.noAdsWhenMagEmpty = weapon->noAdsWhenMagEmpty != 0;
    data.avoidDropCleanup = weapon->avoidDropCleanup != 0;
    data.cancelAutoHolsterWhenEmpty = weapon->cancelAutoHolsterWhenEmpty != 0;
    data.suppressAmmoReserveDisplay = weapon->suppressAmmoReserveDisplay != 0;
    data.enhanced = weapon->enhanced != 0;
    data.noPartialReload = weapon->bNoPartialReload != 0;
    data.segmentedReload = weapon->bSegmentedReload != 0;
    data.blocksProne = weapon->blocksProne != 0;
    data.silenced = weapon->silenced != 0;
    return true;
}

bool DB_T4OatWeaponHasUnlimitedAmmo(const char *name)
{
    const T4::WeaponDef *weapon = name && *name ? DB_T4OatFindWeapon(name) : nullptr;
    return weapon && weapon->unlimitedAmmo != 0;
}

uint8_t DB_T4OatFindPrimaryLightForBox(const float *boxMidPoint, const float *boxHalfSize)
{
    return FindT4PrimaryLightForShape(boxMidPoint, boxHalfSize, 0.0f, false);
}

uint8_t DB_T4OatFindPrimaryLightForSphere(const float *origin, const float radius)
{
    return FindT4PrimaryLightForShape(origin, nullptr, radius, true);
}


T4OatPrimaryLightStatus DB_T4OatGetPrimaryLight(const uint32_t index, T4OatPrimaryLight &light,
    uint32_t *primaryLightCount)
{
    light = {};
    if (primaryLightCount) *primaryLightCount = 0;
    const T4ComWorldSelection selection = FindActiveT4ComWorld();
    const T4::ComWorld *world = selection.world;
    if (!world)
        return T4OatPrimaryLightStatus::NOT_FOUND;
    if (selection.ambiguous || world->primaryLightCount > UINT8_MAX
        || (world->primaryLightCount && !world->primaryLights))
        return T4OatPrimaryLightStatus::INVALID;
    if (primaryLightCount) *primaryLightCount = world->primaryLightCount;
    if (index >= world->primaryLightCount)
        return T4OatPrimaryLightStatus::INVALID;

    const T4::ComPrimaryLight &source = world->primaryLights[index];
    const float *floatFields[] = {
        source.color, source.dir, source.origin,
        &source.radius, &source.cosHalfFovOuter, &source.cosHalfFovInner,
        &source.cosHalfFovExpanded, &source.rotationLimit, &source.translationLimit
    };
    for (const float *field : floatFields)
    {
        const size_t fieldCount = field == source.color || field == source.dir || field == source.origin ? 3 : 1;
        for (size_t i = 0; i < fieldCount; ++i)
            if (!std::isfinite(field[i])) return T4OatPrimaryLightStatus::INVALID;
    }
    if (source.radius < 0.0f || source.translationLimit < 0.0f)
        return T4OatPrimaryLightStatus::INVALID;

    light.type = source.type;
    light.canUseShadowMap = source.canUseShadowMap;
    light.exponent = source.exponent;
    std::copy(std::begin(source.color), std::end(source.color), light.color);
    std::copy(std::begin(source.dir), std::end(source.dir), light.dir);
    std::copy(std::begin(source.origin), std::end(source.origin), light.origin);
    light.radius = source.radius;
    light.cosHalfFovOuter = source.cosHalfFovOuter;
    light.cosHalfFovInner = source.cosHalfFovInner;
    light.cosHalfFovExpanded = source.cosHalfFovExpanded;
    light.rotationLimit = source.rotationLimit;
    light.translationLimit = source.translationLimit;
    if (source.defName) light.defName = source.defName;
    return T4OatPrimaryLightStatus::VALID;
}

const T4::GfxLightDef *DB_T4OatFindLightDef(const char *name)
{
    if (!name || !*name || !ActiveT4Zone())
        return nullptr;
    if (*name == ',')
        ++name;

    auto find = [&](const Zone *zone) -> const T4::GfxLightDef *
    {
        const auto *asset = zone ? zone->m_pools.GetAsset<T4::AssetLightDef>(name) : nullptr;
        return asset ? asset->Asset() : nullptr;
    };

    const T4Zones &zones = ActiveT4Zones();
    if (const auto *result = find(zones.map.get())) return result;
    if (zones.commonMatchesMap)
    {
        if (const auto *result = find(zones.common.get())) return result;
        if (const auto *result = find(zones.localizedCommon.get())) return result;
    }
    if (const auto *result = find(zones.localizedCodePost.get())) return result;
    return find(zones.codePost.get());
}

void DB_T4OatCollectEntityModelNames(std::vector<std::string> &modelNames)
{
    modelNames.clear();
    const auto *view = DB_T4OatGetMapProviderView();
    const auto *mapEnts = view ? view->mapEnts : nullptr;
    if (!mapEnts || !mapEnts->entityString || mapEnts->numEntityChars <= 0 || mapEnts->numEntityChars > 64 * 1024 * 1024) return;
    T4EntityScanner scanner(mapEnts->entityString, static_cast<size_t>(mapEnts->numEntityChars));
    std::string token, key, value;
    while (scanner.Next(token))
    {
        if (token != "{") continue;
        while (scanner.Next(key) && key != "}")
        {
            if (!scanner.Next(value) || value == "}") break;
            if (Lowercase(key) == "model" && !value.empty() && value[0] != '*'
                && std::find(modelNames.begin(), modelNames.end(), value) == modelNames.end())
                modelNames.push_back(value);
        }
    }

    // Nacht's weapon assets are not MapEnts models. Prepare the original
    // zombie weapon viewmodels/hands through the same T4 material path so the
    // player renderer can request them once a weapon DObj is active.
    if (DB_IsT4CoopSession())
    {
        auto appendModel = [&](const T4::XModel *model)
        {
            if (!model || !model->name || !*model->name) return;
            const char *name = model->name[0] == ',' ? model->name + 1 : model->name;
            if (!*name || std::find(modelNames.begin(), modelNames.end(), name) != modelNames.end()) return;
            modelNames.emplace_back(name);
        };

        const T4Zones &zones = ActiveT4Zones();
        const Zone *weaponZones[] = { zones.map.get(), zones.commonMatchesMap ? zones.common.get() : nullptr,
            zones.commonMatchesMap ? zones.localizedCommon.get() : nullptr,
            zones.localizedCodePost.get(), zones.codePost.get() };
        for (const Zone *zone : weaponZones)
        {
            if (!zone) continue;
            for (const auto *info : zone->m_pools.PoolAssets<T4::AssetWeapon>())
            {
                const T4::WeaponDef *weapon = info && !info->IsReference() ? info->Asset() : nullptr;
                if (!weapon || !weapon->szInternalName
                    || I_strnicmp(weapon->szInternalName, "zombie_", 7))
                    continue;
                for (const T4::XModel *model : weapon->gunXModel) appendModel(model);
                appendModel(weapon->handXModel);
            }
        }
    }
}

bool DB_T4OatGetXModelBounds(const char *name, float mins[3], float maxs[3])
{
    if (!mins || !maxs) return false;
    const T4::XModel *model = DB_T4OatFindXModel(name);
    if (!model) return false;
    for (int axis = 0; axis < 3; ++axis)
    {
        if (!std::isfinite(model->mins.v[axis]) || !std::isfinite(model->maxs.v[axis])
            || model->mins.v[axis] > model->maxs.v[axis]) return false;
        mins[axis] = model->mins.v[axis];
        maxs[axis] = model->maxs.v[axis];
    }
    return true;
}

bool DB_T4OatGetXModelCollisionSurfaceFlags(const char *name, uint32_t *surfaceFlags)
{
    if (!surfaceFlags) return false;
    const T4::XModel *model = DB_T4OatFindXModel(name);
    if (!model || !model->collSurfs || model->numCollSurfs <= 0) return false;
    for (int i = 0; i < model->numCollSurfs; ++i)
    {
        const auto &surface = model->collSurfs[i];
        if (surface.numCollTris <= 0 || !surface.collTris) continue;
        *surfaceFlags = static_cast<uint32_t>(surface.surfFlags);
        return true;
    }
    return false;
}

const T4::GfxImage *DB_T4OatFindImage(const char *name)
{
    if (!name || !*name || !ActiveT4Zone()) return nullptr;
    const auto *asset = ActiveT4Zone()->m_pools.GetAsset<T4::AssetImage>(name);
    return asset ? asset->Asset() : nullptr;
}

const T4::Material *DB_T4OatFindMaterial(const char *name)
{
    if (!name || !*name || !DB_IsT4WorldSession()) return nullptr;
    if (*name == ',') ++name;
    auto find = [&](const Zone *zone) -> const T4::Material *
    {
        const auto *asset = zone ? zone->m_pools.GetAsset<T4::AssetMaterial>(name) : nullptr;
        const auto *material = asset ? asset->Asset() : nullptr;
        return material && material->info.name && material->info.name[0] != ','
            && material->textureTable && material->textureCount ? material : nullptr;
    };

    const T4Zones &zones = ActiveT4Zones();
    if (const auto *material = find(zones.map.get())) return material;
    if (zones.commonMatchesMap)
    {
        if (const auto *material = find(zones.common.get())) return material;
        if (const auto *material = find(zones.localizedCommon.get())) return material;
    }
    if (const auto *material = find(zones.localizedCodePost.get())) return material;
    return find(zones.codePost.get());
}

bool DB_T4OatGetMinimap(std::string &imageName, float corners[2][2], float &range)
{
    if (!DB_IsT4WorldWithIW3Gameplay() || !corners) return false;
    const auto *mapView = DB_T4OatGetMapProviderView();
    const auto *ents = mapView ? mapView->mapEnts : nullptr;
    if (!ents || !ents->entityString || ents->numEntityChars <= 0 || ents->numEntityChars > 64 * 1024 * 1024) return false;
    T4EntityScanner scanner(ents->entityString, static_cast<size_t>(ents->numEntityChars));
    std::string token, key, value;
    int count = 0;
    while (scanner.Next(token))
    {
        if (token != "{") continue;
        std::string target, origin;
        while (scanner.Next(key) && key != "}")
        {
            if (!scanner.Next(value) || value == "}") break;
            if (Lowercase(key) == "targetname") target = Lowercase(value);
            if (Lowercase(key) == "origin") origin = value;
        }
        float position[3]{};
        if (target == "minimap_corner" && ParseVector(origin, position))
        {
            if (count >= 2) return false;
            corners[count][0] = position[0]; corners[count][1] = position[1]; ++count;
        }
    }
    if (count != 2) return false;
    const std::string map = DB_GetMapSessionDescriptor().mapName;
    std::string script, source;
    const std::string path = "maps/mp/" + map + ".gsc";
    if (!DB_T4OatReadRawFile(path.c_str(), script, source)) return false;
    const std::string lower = Lowercase(script);
    size_t pos = lower.find("setupminimap(");
    if (pos == std::string::npos) return false;
    pos = script.find('"', pos);
    if (pos == std::string::npos) return false;
    const size_t end = script.find('"', ++pos);
    if (end == std::string::npos || end == pos) return false;
    imageName = script.substr(pos, end - pos);
    range = 0.0f;
    pos = lower.find("compassmaxrange");
    if (pos != std::string::npos && (pos = script.find('"', pos)) != std::string::npos
        && (pos = script.find('"', pos + 1)) != std::string::npos)
        range = static_cast<float>(std::atof(script.c_str() + pos + 1));
    return DB_T4OatFindImage(imageName.c_str()) != nullptr;
}

bool DB_T4OatReadRawFile(const char *name, std::string &contents, std::string &source)
{
    if (!name || !*name || !DB_IsT4WorldSession()) return false;
    // WaW's campaign _load script references _debug only inside its developer
    // statement block. Keep the referenced entry point for pel1a, but exclude
    // its 100 KB debug command suite from the map's fixed 16-bit VM pool.
    const MapSessionDescriptor &session = DB_GetMapSessionDescriptor();
    if (!I_stricmp(session.mapName.c_str(), "pel1a") && !I_stricmp(name, "maps/_debug.gsc"))
    {
        contents = "mainDebug() {}\n";
        source = "pel1a developer-debug entry stub";
        return true;
    }
    auto read = [&](const Zone *zone, const char *label) -> bool
    {
        if (!zone) return false;
        const auto *info = zone->m_pools.GetAsset<T4::AssetRawFile>(name);
        const auto *file = info ? info->Asset() : nullptr;
        if (!file || !file->buffer || file->len <= 0 || file->len > 1024 * 1024) return false;
        contents.assign(file->buffer, static_cast<size_t>(file->len));
        source = label;
        return true;
    };
    if (read(ActiveT4Zone().get(), "map fastfile")) return true;
    const T4Zones &zones = ActiveT4Zones();
    if (zones.commonMatchesMap && read(zones.common.get(), "T4 common fastfile")) return true;
    if (zones.commonMatchesMap && read(zones.localizedCommon.get(), "T4 localized common fastfile")) return true;
    if (read(zones.localizedCodePost.get(), "T4 localized code post fastfile")) return true;
    return read(zones.codePost.get(), "T4 code post fastfile");
}

bool DB_T4OatLookupStringTable(const char *name, int comparisonColumn, const char *searchValue,
    int returnColumn, std::string &result)
{
    result.clear();
    if (!name || !*name || !searchValue || !DB_IsT4CoopSession())
        return false;

    auto lookup = [&](const Zone *zone) -> bool
    {
        if (!zone)
            return false;
        const auto *info = zone->m_pools.GetAsset<T4::AssetStringTable>(name);
        const auto *table = info && !info->IsReference() ? info->Asset() : nullptr;
        if (!table)
            return false;
        if (table->columnCount <= 0 || table->rowCount <= 0 || !table->values)
            return true;
        if (comparisonColumn < 0 || comparisonColumn >= table->columnCount)
        {
            Com_Error(ERR_DROP,
                "Unable to compare against column number %i - there are only %i columns in T4 string table '%s'",
                comparisonColumn, table->columnCount, name);
            return true;
        }

        for (int row = table->rowCount - 1; row >= 0; --row)
        {
            const size_t comparisonIndex = static_cast<size_t>(comparisonColumn)
                + static_cast<size_t>(table->columnCount) * static_cast<size_t>(row);
            const char *candidate = table->values[comparisonIndex];
            if (!candidate || I_stricmp(searchValue, candidate))
                continue;

            if (returnColumn >= 0 && returnColumn < table->columnCount)
            {
                const size_t resultIndex = static_cast<size_t>(returnColumn)
                    + static_cast<size_t>(table->columnCount) * static_cast<size_t>(row);
                if (table->values[resultIndex])
                    result = table->values[resultIndex];
            }
            break;
        }
        return true;
    };

    const T4Zones &zones = ActiveT4Zones();
    if (lookup(zones.map.get())) return true;
    if (zones.commonMatchesMap && lookup(zones.common.get())) return true;
    if (zones.commonMatchesMap && lookup(zones.localizedCommon.get())) return true;
    if (lookup(zones.localizedCodePost.get())) return true;
    return lookup(zones.codePost.get());
}

XAnimParts *DB_T4OatAcquireXAnim(const char *name, std::string &error)
{
    error.clear();
    if (!name || !*name || !DB_IsT4CoopSession())
    {
        error = "WaW co-op animation requested without an active T4 map or name";
        return nullptr;
    }
    const std::string cacheKey = std::to_string(s_t4XAnimEpoch) + ':' + Lowercase(name);
    const auto cached = T4XAnims().find(cacheKey);
    if (cached != T4XAnims().end())
        return &cached->second->parts;

    const T4Zones &zones = ActiveT4Zones();
    const Zone *candidates[] = { zones.map.get(), zones.commonMatchesMap ? zones.common.get() : nullptr,
        zones.commonMatchesMap ? zones.localizedCommon.get() : nullptr,
        zones.localizedCodePost.get(), zones.codePost.get() };
    try
    {
        for (const Zone *zone : candidates)
        {
            const auto *info = zone ? zone->m_pools.GetAsset<T4::AssetXAnim>(name) : nullptr;
            if (!info || info->IsReference() || !info->Asset()) continue;
            const T4::XAnimParts *source = info->Asset();
            if (!source->name || source->name[0] == ',') continue;
            const Zone *sourceZone = info->m_zone ? info->m_zone : zone;
            auto converted = std::make_unique<OwnedT4XAnim>();
            if (!ConvertT4XAnim(*source, *sourceZone, *converted, error))
            {
                error = std::string("WaW animation '") + name + "': " + error;
                return nullptr;
            }
            XAnimParts *result = &converted->parts;
            T4XAnims().emplace(cacheKey, std::move(converted));
            return result;
        }
        // Animation scripts share a tree across multiple campaigns. Some
        // branches refer to clips stored only in those campaign map zones
        // (for example, flamethrower pain clips). Keep the unresolved tree
        // leaf explicit so unrelated branches can link; XAnim rejects any
        // attempt to query or activate this leaf at runtime.
        auto unavailable = std::make_unique<OwnedT4XAnim>();
        unavailable->name = name;
        unavailable->parts.name = unavailable->name.c_str();
        unavailable->parts.assetType = XANIM_T4_UNAVAILABLE_ASSET_TYPE;
        XAnimParts *result = &unavailable->parts;
        T4XAnims().emplace(cacheKey, std::move(unavailable));
        Com_PrintWarning(CON_CHANNEL_SYSTEM,
            "WaW animation '%s' is absent from the retained map fastfiles; its tree leaf is unavailable and will hard-error if used\n",
            name);
        return result;
    }
    catch (const std::exception &exception)
    {
        error = std::string("converting WaW animation '") + name + "': " + exception.what();
    }
    return nullptr;
}

XModel *DB_T4OatAcquireSkeletalXModel(const char *name, std::string &error)
{
    error.clear();
    if (!name || !*name || !DB_IsT4WorldSession())
    {
        error = "WaW model requested without an active WaW map or model name";
        return nullptr;
    }
    if (*name == ',') ++name;
    const std::string cacheKey = std::to_string(s_t4XAnimEpoch) + ':' + Lowercase(name);
    const auto cached = T4CpuModels().find(cacheKey);
    if (cached != T4CpuModels().end())
        return &cached->second->model;

    const T4Zones &zones = ActiveT4Zones();
    const Zone *candidates[] = { zones.map.get(), zones.commonMatchesMap ? zones.common.get() : nullptr,
        zones.commonMatchesMap ? zones.localizedCommon.get() : nullptr,
        zones.localizedCodePost.get(), zones.codePost.get() };
    try
    {
        for (const Zone *zone : candidates)
        {
            const auto *info = zone ? zone->m_pools.GetAsset<T4::AssetXModel>(name) : nullptr;
            if (!info || info->IsReference() || !info->Asset()) continue;
            const T4::XModel *source = info->Asset();
            if (!source->name || !*source->name || source->name[0] == ',') continue;
            const Zone *sourceZone = info->m_zone ? info->m_zone : zone;
            auto converted = std::make_unique<T4CpuModel>();
            if (!T4CpuConvertModel(*source, *sourceZone, *converted, error))
            {
                error = std::string("WaW skeletal model '") + name + "': " + error;
                return nullptr;
            }
            XModel *result = &converted->model;
            T4CpuModels().emplace(cacheKey, std::move(converted));
            return result;
        }
        error = std::string("WaW skeletal model '") + name + "' is not available in retained fastfiles";
    }
    catch (const std::exception &exception)
    {
        error = std::string("converting WaW skeletal model '") + name + "': " + exception.what();
    }
    return nullptr;
}

bool DB_T4OatIsSkeletalXModel(const XModel *model)
{
    if (!model) return false;
    for (const auto &cached : T4CpuModels())
        if (&cached.second->model == model) return true;
    return false;
}

bool DB_T4OatPrepareSkeletalXModelMaterials(const XModel *model, std::string &error)
{
    error.clear();
    if (!model)
    {
        error = "WaW skeletal model is missing";
        return false;
    }

    T4CpuModel *runtimeModel = nullptr;
    for (auto &cached : T4CpuModels())
    {
        if (&cached.second->model == model)
        {
            runtimeModel = cached.second.get();
            break;
        }
    }
    if (!runtimeModel)
    {
        error = "model is not owned by the WaW skeletal-model bridge";
        return false;
    }

    if (!runtimeModel->runtimeMaterialError.empty())
    {
        error = runtimeModel->runtimeMaterialError;
        return false;
    }
    if (runtimeModel->runtimeMaterialsPrepared)
        return true;
    if (!model->materialHandles || !model->numsurfs
        || runtimeModel->runtimeMaterials.size() != model->numsurfs
        || runtimeModel->sourceMaterials.size() != model->numsurfs)
    {
        error = "WaW skeletal model has no matching surface material slots";
        runtimeModel->runtimeMaterialError = error;
        return false;
    }

    bool hasMissingMaterial = false;
    for (uint32_t surfaceIndex = 0; surfaceIndex < model->numsurfs; ++surfaceIndex)
        hasMissingMaterial = hasMissingMaterial || model->materialHandles[surfaceIndex] == nullptr;
    if (!hasMissingMaterial)
    {
        runtimeModel->runtimeMaterialsPrepared = true;
        return true;
    }

    for (size_t surfaceIndex = 0; surfaceIndex < runtimeModel->sourceMaterials.size(); ++surfaceIndex)
    {
        if (runtimeModel->runtimeMaterials[surfaceIndex])
            continue;
        const T4::Material *sourceMaterial = runtimeModel->sourceMaterials[surfaceIndex];
        Material *nativeMaterial = R_T4Preview_GetXModelMaterial(sourceMaterial);
        if (!nativeMaterial)
        {
            runtimeModel->runtimeMaterialError = "WaW surface material '" + runtimeModel->materialNames[surfaceIndex]
                + "' could not enter the native skinned-model renderer";
            error = runtimeModel->runtimeMaterialError;
            return false;
        }
        runtimeModel->runtimeMaterials[surfaceIndex] = nativeMaterial;
    }

    runtimeModel->runtimeMaterialsPrepared = true;
    return true;
}

void DB_T4OatClearRuntimeAssetCache()
{
    T4CpuModels().clear();
    T4XAnims().clear();
}

const T4::FxEffectDef *DB_T4OatFindEffect(const char *name)
{
    if (!name || !*name || !DB_IsT4WorldSession()) return nullptr;
    if (*name == ',') ++name;
    auto find = [&](const Zone *zone) -> const T4::FxEffectDef *
    {
        const auto *asset = zone ? zone->m_pools.GetAsset<T4::AssetFx>(name) : nullptr;
        return asset ? asset->Asset() : nullptr;
    };
    if (const auto *effect = find(ActiveT4Zone().get())) return effect;
    const T4Zones &zones = ActiveT4Zones();
    if (zones.commonMatchesMap)
    {
        if (const auto *effect = find(zones.common.get())) return effect;
        if (const auto *effect = find(zones.localizedCommon.get())) return effect;
    }
    if (const auto *effect = find(zones.localizedCodePost.get())) return effect;
    return find(zones.codePost.get());
}

const T4::SndDriverGlobals *DB_T4OatGetSoundDriverGlobals()
{
    auto find = [](const Zone *const *candidates, size_t count) -> const T4::SndDriverGlobals *
    {
        for (size_t index = 0; index < count; ++index)
            if (const Zone *zone = candidates[index])
                for (const auto *asset : zone->m_pools.PoolAssets<T4::AssetSoundDriverGlobals>())
                    if (asset && asset->Asset()) return asset->Asset();
        return nullptr;
    };
    if (DB_IsT4WorldSession())
    {
        const T4Zones &zones = ActiveT4Zones();
        const Zone *candidates[] = { zones.map.get(), zones.commonMatchesMap ? zones.common.get() : nullptr,
            zones.commonMatchesMap ? zones.localizedCommon.get() : nullptr, zones.localizedCodePost.get(), zones.codePost.get() };
        if (const auto *driver = find(candidates, std::size(candidates))) return driver;
    }
    if (DB_T4OatFrontendLoaded())
    {
        const T4FrontendZones &zones = ActiveT4FrontendZones();
        const Zone *candidates[] = { zones.ui.get(), zones.common.get(), zones.localizedCommon.get(),
            zones.localizedCodePost.get(), zones.codePost.get() };
        if (const auto *driver = find(candidates, std::size(candidates))) return driver;
    }
    return nullptr;
}

const T4::snd_alias_list_t *DB_T4OatFindSoundAlias(const char *name)
{
    if (!name || !*name || (!DB_IsT4WorldSession() && !DB_T4OatFrontendLoaded())) return nullptr;
    const T4::snd_alias_list_t *incomplete = nullptr;
    auto find = [&](const Zone *zone) -> const T4::snd_alias_list_t *
    {
        const auto *asset = zone ? zone->m_pools.GetAsset<T4::AssetSound>(name) : nullptr;
        const auto *candidate = asset ? asset->Asset() : nullptr;
        if (!candidate || !candidate->head || candidate->count <= 0) return nullptr;
        if (!incomplete) incomplete = candidate;
        for (int index = 0; index < candidate->count; ++index)
        {
            const T4::SoundFile *file = candidate->head[index].soundFile;
            if (!file) continue;
            if (file->type == T4::SAT_LOADED && file->u.loadSnd
                && file->u.loadSnd->sound.data && file->u.loadSnd->sound.data_size > 0)
                return candidate;
            if (file->type == T4::SAT_PRIMED && file->u.streamSnd.primeSnd
                && file->u.streamSnd.primeSnd->buffer && file->u.streamSnd.primeSnd->size > 0)
                return candidate;
            if (file->type == T4::SAT_STREAMED && file->u.streamSnd.filename.name
                && *file->u.streamSnd.filename.name)
                return candidate;
        }
        return nullptr;
    };
    if (DB_IsT4WorldSession())
    {
        const T4Zones &zones = ActiveT4Zones();
        if (const auto *sound = find(zones.map.get())) return sound;
        if (zones.commonMatchesMap)
        {
            if (const auto *sound = find(zones.common.get())) return sound;
            if (const auto *sound = find(zones.localizedCommon.get())) return sound;
        }
        if (const auto *sound = find(zones.localizedCodePost.get())) return sound;
        if (const auto *sound = find(zones.codePost.get())) return sound;
    }
    if (DB_T4OatFrontendLoaded())
    {
        const T4FrontendZones &zones = ActiveT4FrontendZones();
        if (const auto *sound = find(zones.ui.get())) return sound;
        if (const auto *sound = find(zones.common.get())) return sound;
        if (const auto *sound = find(zones.localizedCommon.get())) return sound;
        if (const auto *sound = find(zones.localizedCodePost.get())) return sound;
        if (const auto *sound = find(zones.codePost.get())) return sound;
    }
    return incomplete;
}

bool DB_T4OatReadEffectPlacements(std::vector<T4OatEffectPlacement> &placements, std::string &error)
{
    placements.clear();
    error.clear();
    if (!DB_IsT4WorldSession()) { error = "no active T4 map"; return false; }
    const std::string &map = DB_GetMapSessionDescriptor().mapName;
    std::string mapping, script, source;
    const std::string csc = map + "_fx.csc";
    const std::string gsc = map + "_fx.gsc";
    const bool hasMapping = DB_T4OatReadRawFile(("clientscripts/mp/" + csc).c_str(), mapping, source)
        || DB_T4OatReadRawFile(("clientscripts/" + csc).c_str(), mapping, source)
        || DB_T4OatReadRawFile(("maps/" + gsc).c_str(), mapping, source);
    const bool hasPlacements = DB_T4OatReadRawFile(("clientscripts/mp/createfx/" + csc).c_str(), script, source)
        || DB_T4OatReadRawFile(("clientscripts/createfx/" + csc).c_str(), script, source)
        || DB_T4OatReadRawFile(("maps/createfx/" + gsc).c_str(), script, source);
    if (!hasMapping || !hasPlacements)
    {
        error = !hasMapping ? "original effect alias script is missing" : "original effect placement script is missing";
        return false;
    }
    // CreateFX output is line-oriented. Strip comments before matching so a
    // disabled placement does not accidentally become an active effect.
    auto uncomment = [](const std::string &text)
    {
        std::string result;
        bool quoted = false, lineComment = false, blockComment = false;
        for (size_t i = 0; i < text.size(); ++i)
        {
            const char c = text[i], next = i + 1 < text.size() ? text[i + 1] : '\0';
            if (lineComment) { if (c == '\n') { lineComment = false; result += c; } continue; }
            if (blockComment) { if (c == '*' && next == '/') { blockComment = false; ++i; } else if (c == '\n') result += c; continue; }
            if (!quoted && c == '/' && next == '/') { lineComment = true; ++i; continue; }
            if (!quoted && c == '/' && next == '*') { blockComment = true; ++i; continue; }
            if (c == '"' && (i == 0 || text[i - 1] != '\\')) quoted = !quoted;
            result += c;
        }
        return result;
    };
    mapping = uncomment(mapping);
    script = uncomment(script);
    const std::regex aliasPattern(R"fx(level\._effect\s*\[\s*"([^"]+)"\s*\]\s*=\s*loadfx\s*\(\s*"([^"]+)")fx", std::regex::icase);
    std::unordered_map<std::string, std::string> aliases;
    for (std::sregex_iterator i(mapping.begin(), mapping.end(), aliasPattern), end; i != end; ++i)
        aliases[Lowercase((*i)[1].str())] = (*i)[2].str();
    const std::regex beginPattern(R"fx(create(LoopEffect|OneshotEffect|Exploder)\s*\(\s*"([^"]+)"\s*\))fx", std::regex::icase);
    const std::regex exploderPattern(R"fx(ent\.v\s*\[\s*"exploder"\s*\]\s*=\s*([0-9]+)\s*;)fx", std::regex::icase);
    std::unordered_map<std::string, int> exploderIds;
    bool isExploder = false;
    const std::regex vecPattern(R"fx(ent\.v\s*\[\s*"(origin|angles)"\s*\]\s*=\s*\(\s*([^,]+),\s*([^,]+),\s*([^\)]+)\))fx", std::regex::icase);
    const std::regex delayPattern(R"fx(ent\.v\s*\[\s*"delay"\s*\]\s*=\s*([^;]+))fx", std::regex::icase);
    std::istringstream lines(script);
    std::string line;
    T4OatEffectPlacement current;
    bool active = false, hasOrigin = false, hasAngles = false, hasDelay = false;
    auto finish = [&]() -> bool
    {
        if (!active) return true;
        if (isExploder && (!current.exploderId || current.assetName.empty())) return true;
        if (!hasOrigin || !hasAngles || (!hasDelay && !isExploder)) { error = "incomplete CreateFX placement"; return false; }
        placements.push_back(current);
        return true;
    };
    while (std::getline(lines, line))
    {
        std::smatch match;
        if (std::regex_search(line, match, beginPattern))
        {
            if (!finish()) { placements.clear(); return false; }
            const auto alias = aliases.find(Lowercase(match[2].str()));
            isExploder = Lowercase(match[1].str()) == "exploder";
            if (alias == aliases.end() && !isExploder) { error = "missing effect alias: " + match[2].str(); placements.clear(); return false; }
            current = {};
            current.loop = Lowercase(match[1].str()) == "loopeffect";
            if (alias != aliases.end()) current.assetName = alias->second;
            active = true; hasOrigin = hasAngles = hasDelay = false;
        }
        else if (active && isExploder && std::regex_search(line, match, exploderPattern))
        {
            current.exploderId = exploderIds.try_emplace(match[1].str(),
                static_cast<int>(exploderIds.size()) + 1).first->second;
        }
        else if (active && std::regex_search(line, match, vecPattern))
        {
            float *vec = Lowercase(match[1].str()) == "origin" ? current.origin : current.angles;
            for (int axis = 0; axis < 3; ++axis)
            {
                const std::string value = match[axis + 2].str();
                char *end = nullptr;
                vec[axis] = std::strtof(value.c_str(), &end);
                if (end == value.c_str() || !std::isfinite(vec[axis])) { error = "invalid effect position or angle"; placements.clear(); return false; }
            }
            if (vec == current.origin) hasOrigin = true; else hasAngles = true;
        }
        else if (active && std::regex_search(line, match, delayPattern))
        {
            const std::string value = match[1].str();
            char *end = nullptr;
            current.delay = std::strtof(value.c_str(), &end);
            if (end == value.c_str() || !std::isfinite(current.delay)) { error = "invalid effect delay"; placements.clear(); return false; }
            hasDelay = true;
        }
    }
    if (!finish()) { placements.clear(); return false; }
    return true;
}

const T4::Material *DB_T4OatResolveMaterial(const T4::Material *material)
{
    if (!material || !material->info.name || !ActiveT4Zones().commonMatchesMap)
        return material;
    // A comma-prefixed name is an external asset reference, not a material
    // definition. Also accept an incomplete reference whose comma was removed.
    if (material->info.name[0] != ',' && material->techniqueSet && material->textureTable)
        return material;
    const char *name = material->info.name[0] == ',' ? material->info.name + 1 : material->info.name;
    auto find = [&](const Zone *zone) -> const T4::Material *
    {
        const auto *asset = zone ? zone->m_pools.GetAsset<T4::AssetMaterial>(name) : nullptr;
        const auto *candidate = asset ? asset->Asset() : nullptr;
        return candidate && candidate->info.name && candidate->info.name[0] != ','
            && candidate->techniqueSet && candidate->textureTable ? candidate : nullptr;
    };
    const T4Zones &zones = ActiveT4Zones();
    if (const auto *result = find(zones.map.get())) return result;
    if (const auto *result = find(zones.common.get())) return result;
    if (const auto *result = find(zones.localizedCommon.get())) return result;
    if (const auto *result = find(zones.localizedCodePost.get())) return result;
    if (const auto *result = find(zones.codePost.get())) return result;
    return material;
}

const T4::MaterialTechniqueSet *DB_T4OatResolveTechniqueSet(const T4::MaterialTechniqueSet *techniqueSet)
{
    if (!techniqueSet || !techniqueSet->name) return nullptr;
    auto hasTechnique = [](const T4::MaterialTechniqueSet *candidate)
    {
        if (!candidate) return false;
        for (const auto *technique : candidate->techniques)
            if (technique) return true;
        return false;
    };
    if (techniqueSet->name[0] != ',' && hasTechnique(techniqueSet)) return techniqueSet;
    const char *name = techniqueSet->name[0] == ',' ? techniqueSet->name + 1 : techniqueSet->name;
    auto find = [&](const Zone *zone) -> const T4::MaterialTechniqueSet *
    {
        const auto *asset = zone ? zone->m_pools.GetAsset<T4::AssetTechniqueSet>(name) : nullptr;
        const auto *candidate = asset ? asset->Asset() : nullptr;
        return candidate && candidate->name && candidate->name[0] != ',' && hasTechnique(candidate) ? candidate : nullptr;
    };
    const T4Zones &zones = ActiveT4Zones();
    if (const auto *result = find(zones.map.get())) return result;
    if (const auto *result = find(zones.common.get())) return result;
    if (const auto *result = find(zones.localizedCommon.get())) return result;
    if (const auto *result = find(zones.localizedCodePost.get())) return result;
    return find(zones.codePost.get());
}

const T4::GfxImage *DB_T4OatResolveImage(const T4::GfxImage *image)
{
    if (!image || !image->name) return nullptr;
    if (image->name[0] != ',') return image;
    const char *name = image->name + 1;
    auto find = [&](const Zone *zone) -> const T4::GfxImage *
    {
        const auto *asset = zone ? zone->m_pools.GetAsset<T4::AssetImage>(name) : nullptr;
        return asset ? asset->Asset() : nullptr;
    };
    if (const auto *resolved = find(ActiveT4Zone().get()))
        if (resolved != image && resolved->name && resolved->name[0] != ',') return resolved;
    if (ActiveT4Zones().commonMatchesMap)
    {
        const T4Zones &zones = ActiveT4Zones();
        if (const auto *resolved = find(zones.common.get()))
            if (resolved->name && resolved->name[0] != ',') return resolved;
        if (const auto *resolved = find(zones.localizedCodePost.get()))
            if (resolved->name && resolved->name[0] != ',') return resolved;
        return find(zones.codePost.get());
    }
    return nullptr;
}

bool DB_T4OatGetSun(float color[3], float direction[3])
{
    const auto *world = s_activeWorldView.world;
    if (!world || !world->sunLight || !color || !direction) return false;
    float lengthSquared = 0.0f;
    for (int i = 0; i < 3; ++i)
    {
        const float c = world->sunLight->color[i];
        const float d = world->sunLight->dir[i];
        if (!std::isfinite(c) || c < 0.0f || !std::isfinite(d)) return false;
        color[i] = c;
        direction[i] = d;
        lengthSquared += d * d;
    }
    if (lengthSquared < 0.0001f || !std::isfinite(lengthSquared)) return false;
    const float inverseLength = 1.0f / std::sqrt(lengthSquared);
    for (int i = 0; i < 3; ++i) direction[i] *= inverseLength;
    return true;
}

const T4OatMapProviderView *DB_T4OatGetMapProviderView()
{
    return s_activeWorldView.world ? &s_activeMapProviderView : nullptr;
}

const T4::PathData *DB_T4OatGetPathData()
{
    const auto *view = DB_T4OatGetMapProviderView();
    return view ? view->pathData : nullptr;
}

bool DB_T4OatGetPathNodeScriptString(const uint16_t sourceString, const char **value)
{
    if (!value)
        return false;

    *value = nullptr;
    const T4OatMapProviderView *mapView = DB_T4OatGetMapProviderView();
    if (!mapView || !mapView->pathNodeScriptStringZone)
        return false;
    if (!sourceString)
        return true;

    const ZoneScriptStrings &strings = mapView->pathNodeScriptStringZone->m_script_strings;
    if (sourceString >= strings.Count())
        return false;

    *value = strings.CValue(sourceString);
    return *value != nullptr;
}

bool DB_T4OatGetExplodableBarrelAssets(T4OatExplodableBarrelAssets &assets, std::string &error)
{
    assets = {};
    error.clear();
    const auto *mapView = DB_T4OatGetMapProviderView();
    const T4::MapEnts *mapEnts = mapView ? mapView->mapEnts : nullptr;
    if (!mapEnts || !mapEnts->entityString || mapEnts->numEntityChars <= 0
        || mapEnts->numEntityChars > 64 * 1024 * 1024)
    {
        error = "original T4 barrel entity data is unavailable";
        return false;
    }
    auto appendUnique = [](std::vector<std::string> &values, const std::string &value)
    {
        if (!value.empty() && std::find(values.begin(), values.end(), value) == values.end())
            values.push_back(value);
    };

    T4EntityScanner scanner(mapEnts->entityString, static_cast<size_t>(mapEnts->numEntityChars));
    std::string token;
    while (scanner.Next(token))
    {
        if (token != "{") continue;
        std::string className, modelName, targetName, noteworthy, key, value;
        bool closed = false;
        while (scanner.Next(key))
        {
            if (key == "}") { closed = true; break; }
            if (!scanner.Next(value) || value == "}") break;
            const std::string keyName = Lowercase(key);
            if (keyName == "classname") className = Lowercase(value);
            else if (keyName == "model") modelName = value;
            else if (keyName == "targetname") targetName = Lowercase(value);
            else if (keyName == "script_noteworthy") noteworthy = Lowercase(value);
        }
        if (!closed)
        {
            error = "original T4 barrel entity data contains an incomplete entity";
            return false;
        }
        if (className == "script_model" && (targetName == "explodable_barrel" || noteworthy == "explodable_barrel"))
            appendUnique(assets.modelNames, modelName);
    }

    std::string script, source;
    if (DB_T4OatReadRawFile("maps/mp/_interactive_objects.gsc", script, source))
    {
        const std::string lower = Lowercase(script);
        auto section = [&](const std::string &begin, const std::string &end)
        {
            size_t first = lower.find(begin);
            if (first == std::string::npos) return std::string();
            size_t last = end.empty() ? std::string::npos : lower.find(end, first + begin.size());
            if (last == std::string::npos) last = script.size();
            return script.substr(first, last - first);
        };
        auto collectQuotedCalls = [&](const std::string &text, const std::string &call, std::vector<std::string> &out)
        {
            const std::string textLower = Lowercase(text);
            size_t pos = 0;
            while ((pos = textLower.find(call, pos)) != std::string::npos)
            {
                const size_t open = text.find('(', pos + call.size());
                if (open == std::string::npos) break;
                const size_t quote = text.find('"', open + 1);
                if (quote == std::string::npos) break;
                const size_t endQuote = text.find('"', quote + 1);
                if (endQuote == std::string::npos) break;
                appendUnique(out, text.substr(quote + 1, endQuote - quote - 1));
                pos = endQuote + 1;
            }
        };
        const std::string barrelInit = section("if(qbarrels)", "// flammable crates");
        collectQuotedCalls(barrelInit, "precachemodel", assets.modelNames);
        collectQuotedCalls(barrelInit, "loadfx", assets.effectNames);
        const std::string barrelExplode = section("explodable_barrel_explode()", "//flame crates!");
        collectQuotedCalls(barrelExplode, "setmodel", assets.modelNames);
        const size_t replacementCall = Lowercase(barrelExplode).find("setmodel");
        if (replacementCall != std::string::npos)
        {
            const size_t quote = barrelExplode.find('"', replacementCall);
            const size_t endQuote = quote == std::string::npos ? quote : barrelExplode.find('"', quote + 1);
            if (quote != std::string::npos && endQuote != std::string::npos)
                assets.destroyedModelName = barrelExplode.substr(quote + 1, endQuote - quote - 1);
        }
        const std::string burn = section("explodable_barrel_burn()", "explodable_barrel_explode()");
        collectQuotedCalls(burn, "playloopsound", assets.soundAliasNames);
        auto collectAssignment = [&](const char *assignment)
        {
            const size_t pos = lower.find(assignment);
            if (pos == std::string::npos) return;
            const size_t quote = script.find('"', pos + std::strlen(assignment));
            const size_t endQuote = quote == std::string::npos ? quote : script.find('"', quote + 1);
            if (quote != std::string::npos && endQuote != std::string::npos)
                appendUnique(assets.soundAliasNames, script.substr(quote + 1, endQuote - quote - 1));
        };
        collectAssignment("level.barrelingsound");
        collectAssignment("level.barrelexpsound");
        auto readAssignment = [&](const char *assignment, std::string &result)
        {
            const size_t pos = lower.find(assignment);
            if (pos == std::string::npos) return;
            const size_t quote = script.find('"', pos + std::strlen(assignment));
            const size_t endQuote = quote == std::string::npos ? quote : script.find('"', quote + 1);
            if (quote != std::string::npos && endQuote != std::string::npos)
                result = script.substr(quote + 1, endQuote - quote - 1);
        };
        readAssignment("level.barrelingsound", assets.ignitionSoundAlias);
        readAssignment("level.barrelexpsound", assets.explosionSoundAlias);
        if (!assets.soundAliasNames.empty()) assets.fuseSoundAlias = assets.soundAliasNames.front();
    }
    if (assets.modelNames.empty())
    {
        error = "no original script_model barrel placements were found in T4 MapEnts";
        return false;
    }
    return true;
}

bool DB_T4OatBuildIW3GameplayEntityText(const T4OatSpawnPoint *selectedDmSpawn, const T4OatSpawnPoint *selectedIntermissionSpawn,
    const std::vector<T4OatSpawnPoint> *validatedTdmSpawns,
    std::string &entityText, std::string &diagnostics, std::string &error)
{
    entityText.clear();
    diagnostics.clear();
    error.clear();
    if (!DB_IsT4WorldWithIW3Gameplay())
    {
        error = "the T4 world + IW3 gameplay session must be selected before building its entity view";
        return false;
    }
    if ((selectedDmSpawn && Lowercase(selectedDmSpawn->className) != "mp_dm_spawn")
        || (selectedIntermissionSpawn && Lowercase(selectedIntermissionSpawn->className) != "mp_global_intermission"))
    {
        error = "the IW3 deathmatch compatibility view requires original mp_dm_spawn and mp_global_intermission definitions in their separate roles";
        return false;
    }
    if (validatedTdmSpawns)
    {
        for (const T4OatSpawnPoint &spawn : *validatedTdmSpawns)
        {
            if (Lowercase(spawn.className) != "mp_tdm_spawn")
            {
                error = "the IW3 team-deathmatch compatibility view accepts only original mp_tdm_spawn definitions";
                return false;
            }
        }
    }

    const T4OatMapProviderView *mapView = DB_T4OatGetMapProviderView();
    const T4::MapEnts *mapEnts = mapView ? mapView->mapEnts : nullptr;
    if (!mapEnts || !mapEnts->entityString || mapEnts->numEntityChars <= 0 || mapEnts->numEntityChars > 64 * 1024 * 1024)
    {
        error = "the original T4 MapEnts entity string is unavailable or outside the compatibility-view size limit";
        return false;
    }

    std::ostringstream output;
    auto writeQuoted = [&](const std::string &value)
    {
        output << '"';
        for (char c : value)
        {
            if (c == '"' || c == '\\')
                output << '\\';
            output << c;
        }
        output << '"';
    };
    auto writeEntity = [&](const std::vector<std::pair<std::string, std::string>> &fields)
    {
        output << "{\n";
        for (const auto &field : fields)
        {
            writeQuoted(field.first);
            output << ' ';
            writeQuoted(field.second);
            output << '\n';
        }
        output << "}\n";
    };

    T4EntityScanner scanner(mapEnts->entityString, static_cast<size_t>(mapEnts->numEntityChars));
    std::string token;
    size_t sourceEntityCount = 0;
    std::unordered_map<std::string, size_t> suppressedByClass;
    size_t preservedTdmAlliesStarts = 0;
    size_t preservedTdmAxisStarts = 0;
    size_t preservedExplodableBarrelCount = 0;
    std::vector<std::string> preservedExplodableBarrelDescriptions;
    bool worldspawnFound = false;
    while (scanner.Next(token))
    {
        if (token != "{")
            continue;
        ++sourceEntityCount;
        std::vector<std::pair<std::string, std::string>> fields;
        std::string key;
        std::string value;
        bool entityClosed = false;
        while (scanner.Next(key))
        {
            if (key == "}")
            {
                entityClosed = true;
                break;
            }
            if (!scanner.Next(value) || value == "}")
            {
                error = "the original T4 MapEnts contains an incomplete key/value entity";
                return false;
            }
            fields.emplace_back(key, value);
        }
        if (!entityClosed)
        {
            error = "the original T4 MapEnts contains an unterminated entity";
            return false;
        }

        std::string className;
        for (const auto &field : fields)
            if (Lowercase(field.first) == "classname")
            {
                className = field.second;
                break;
            }
        bool originalExplodableBarrel = false;
        if (Lowercase(className) == "script_model")
        {
            for (const auto &field : fields)
            {
                const std::string keyName = Lowercase(field.first);
                if ((keyName == "targetname" || keyName == "script_noteworthy")
                    && Lowercase(field.second) == "explodable_barrel")
                {
                    originalExplodableBarrel = true;
                    break;
                }
            }
        }

        if (originalExplodableBarrel)
        {
            // WaW's mp/_interactive_objects.gsc promotes both targetname and
            // script_noteworthy barrel definitions to targetname=explodable_barrel
            // before starting the damage thread. Preserve the original entity
            // fields and placements while carrying out that same normalization.
            bool targetNameWritten = false;
            std::string modelName;
            std::string originValue;
            for (auto &field : fields)
            {
                const std::string keyName = Lowercase(field.first);
                if (keyName == "targetname")
                {
                    field.second = "explodable_barrel";
                    targetNameWritten = true;
                }
                else if (keyName == "model")
                    modelName = field.second;
                else if (keyName == "origin")
                    originValue = field.second;
            }
            if (!targetNameWritten)
                fields.emplace_back("targetname", "explodable_barrel");
            writeEntity(fields);
            ++preservedExplodableBarrelCount;
            preservedExplodableBarrelDescriptions.push_back(
                " #" + std::to_string(preservedExplodableBarrelCount) + " model='" + modelName + "' origin='" + originValue + "'");
        }
        else if (Lowercase(className) == "worldspawn" && !worldspawnFound)
        {
            writeEntity(fields);
            worldspawnFound = true;
        }
        else if (Lowercase(className) == "mp_tdm_spawn_allies_start")
        {
            // These are original Castle setup positions. Preserve their full
            // source fields and coordinates; they are not aliases for the
            // shared mp_tdm_spawn respawn pool.
            writeEntity(fields);
            ++preservedTdmAlliesStarts;
        }
        else if (Lowercase(className) == "mp_tdm_spawn_axis_start")
        {
            writeEntity(fields);
            ++preservedTdmAxisStarts;
        }
        else
        {
            ++suppressedByClass[className.empty() ? "(no classname)" : Lowercase(className)];
        }
    }
    if (!worldspawnFound)
    {
        error = "the original T4 MapEnts has no worldspawn entity for the IW3 gameplay provider";
        return false;
    }

    auto writeSpawn = [&](const T4OatSpawnPoint *spawn)
    {
        if (!spawn)
            return;
        std::ostringstream origin;
        std::ostringstream angles;
        origin << std::setprecision(9) << spawn->origin[0] << ' ' << spawn->origin[1] << ' ' << spawn->origin[2];
        angles << std::setprecision(9) << spawn->angles[0] << ' ' << spawn->angles[1] << ' ' << spawn->angles[2];
        std::vector<std::pair<std::string, std::string>> spawnFields = {
            { "classname", spawn->className },
            { "origin", origin.str() },
            { "angles", angles.str() }
        };
        if (!spawn->team.empty())
            spawnFields.emplace_back("team", spawn->team);
        if (!spawn->gameType.empty())
            spawnFields.emplace_back("gametype", spawn->gameType);
        writeEntity(spawnFields);
    };
    writeSpawn(selectedDmSpawn);
    writeSpawn(selectedIntermissionSpawn);
    if (validatedTdmSpawns)
    {
        for (const T4OatSpawnPoint &spawn : *validatedTdmSpawns)
        {
            // CoD4 war uses this neutral pool for both teams. Keep the
            // original positions in their own class; faction setup positions
            // were preserved from MapEnts above.
            writeSpawn(&spawn);
        }
    }

    entityText = output.str();
    entityText.push_back('\0');
    size_t suppressedCount = 0;
    for (const auto &entry : suppressedByClass)
        suppressedCount += entry.second;
    std::vector<std::pair<std::string, size_t>> classCounts(suppressedByClass.begin(), suppressedByClass.end());
    std::sort(classCounts.begin(), classCounts.end(), [](const auto &a, const auto &b) { return a.second > b.second; });
    std::ostringstream summary;
    summary << "CoD4 DM MapEnts compatibility view: source T4 definitions retained in the OAT Zone; preserved worldspawn";
    if (selectedDmSpawn)
        summary << " and original mp_dm_spawn at [" << selectedDmSpawn->origin[0] << ' ' << selectedDmSpawn->origin[1] << ' ' << selectedDmSpawn->origin[2] << ']';
    if (selectedIntermissionSpawn)
        summary << " and original mp_global_intermission at [" << selectedIntermissionSpawn->origin[0] << ' ' << selectedIntermissionSpawn->origin[1] << ' ' << selectedIntermissionSpawn->origin[2] << ']';
    if (validatedTdmSpawns)
        summary << " and " << validatedTdmSpawns->size()
                << " original collision-validated neutral mp_tdm_spawn positions retained for the shared CoD4 war pool";
    summary << "; preserved original TDM start entities allies=" << preservedTdmAlliesStarts
            << " axis=" << preservedTdmAxisStarts;
    if (!selectedDmSpawn || !selectedIntermissionSpawn)
        summary << "; player and spectator spawn selection pending";
    summary << "; suppressed " << suppressedCount << " incompatible or unused definitions from " << sourceEntityCount << " source entities";
    summary << "; preserved " << preservedExplodableBarrelCount << " original WaW script_model explodable_barrel definitions";
    for (const std::string &description : preservedExplodableBarrelDescriptions)
        summary << description;
    if (!classCounts.empty())
    {
        summary << "; largest suppressed classes";
        for (size_t i = 0; i < std::min<size_t>(classCounts.size(), 5); ++i)
            summary << ' ' << classCounts[i].first << '=' << classCounts[i].second;
    }
    summary << ".\n";
    diagnostics = summary.str();
    return true;
}

void DB_SelectIW3GameplaySession(const std::string &mapName, bool campaign, const std::string &savedGametype)
{
    s_mapSession = {};
    s_mapSession.active = true;
    const bool iw2Toujane = !campaign && I_stricmp(mapName.c_str(), "mp_toujane") == 0;
    s_mapSession.worldProvider = iw2Toujane ? MapWorldProvider::IW2 : MapWorldProvider::IW3;
    s_mapSession.gameplayProvider = MapGameplayProvider::IW3;
    s_mapSession.ruleSet = campaign ? MapRuleSet::IW3Campaign : MapRuleSet::IW3Multiplayer;
    s_mapSession.scriptDialect = campaign ? MapScriptDialect::IW3Campaign : MapScriptDialect::IW3Multiplayer;
    s_mapSession.wireProfile = campaign ? MapWireProfile::ExtendedEntityIds : MapWireProfile::StockIW3;
    const bool humanActorScenario = !campaign && Dvar_GetBool("kisak_mp_human_actors");
    s_mapSession.gameplayCapabilities = campaign
        ? MAP_CAPABILITY_CAMPAIGN | MAP_CAPABILITY_HUMAN_ACTORS
            | MAP_CAPABILITY_VEHICLES | MAP_CAPABILITY_TURRETS
        : MAP_CAPABILITY_MULTIPLAYER
            | (humanActorScenario ? MAP_CAPABILITY_HUMAN_ACTORS : MAP_CAPABILITY_NONE)
            | MAP_CAPABILITY_VEHICLES | MAP_CAPABILITY_HELICOPTERS | MAP_CAPABILITY_TURRETS;
    s_mapSession.requiredInitializationResources = MAP_INIT_WORLD_ASSETS | MAP_INIT_GAMEPLAY_ASSETS
        | MAP_INIT_MAP_SCRIPTS | MAP_INIT_ANIMATION
        | ((campaign || humanActorScenario) ? MAP_INIT_NAVIGATION : MAP_INIT_NONE)
        | (campaign ? MAP_INIT_CAMPAIGN_STATE : MAP_INIT_NONE);
    s_mapSession.contentProfile = campaign ? "iw3_campaign"
        : iw2Toujane ? "iw2_toujane_iw3_multiplayer"
        : humanActorScenario ? "iw3_multiplayer_human_actors" : "iw3_multiplayer";
    if (iw2Toujane)
        s_mapSession.gameplayAssetZone = "mp_crash";
    s_mapSession.mapName = Lowercase(mapName);
    s_mapSession.savedGameplayGametype = savedGametype;
}

bool DB_T4OatSelectIW3GameplaySession(const std::string &mapName, const std::string &savedGametype, std::string &error)
{
    error.clear();
    const bool enteringT4 = !s_mapSession.active || s_mapSession.worldProvider != MapWorldProvider::T4;
    const T4OatMapProviderView *mapView = DB_T4OatGetMapProviderView();
    if (mapName.empty() || !s_activeWorldView.world || !mapView || !mapView->clipMap || !mapView->mapEnts
        || !mapView->mapEnts->entityString || mapView->mapEnts->numEntityChars <= 0)
    {
        error = "a T4 GfxWorld, clipMap, and MapEnts entity string must be loaded before selecting IW4 gameplay";
        return false;
    }
    if (s_mapSession.active && s_mapSession.worldProvider == MapWorldProvider::T4
        && s_mapSession.mapName != Lowercase(mapName))
    {
        error = "end the active T4 map session before selecting a different T4 map";
        return false;
    }

    s_mapSession.active = true;
    s_mapSession.worldProvider = MapWorldProvider::T4;
    s_mapSession.gameplayProvider = MapGameplayProvider::IW3;
    s_mapSession.ruleSet = MapRuleSet::IW3Multiplayer;
    s_mapSession.scriptDialect = MapScriptDialect::IW3Multiplayer;
    s_mapSession.wireProfile = MapWireProfile::StockIW3;
    s_mapSession.gameplayCapabilities = MAP_CAPABILITY_MULTIPLAYER | MAP_CAPABILITY_VEHICLES
        | MAP_CAPABILITY_HELICOPTERS | MAP_CAPABILITY_TURRETS;
    s_mapSession.requiredInitializationResources = MAP_INIT_WORLD_ASSETS | MAP_INIT_GAMEPLAY_ASSETS
        | MAP_INIT_MAP_SCRIPTS | MAP_INIT_ANIMATION;
    s_mapSession.contentProfile = "t4_world_iw3_multiplayer";
    s_mapSession.mapName = Lowercase(mapName);
    // CoD4's MP character/weapon models referenced by the stock DM scripts
    // are supplied by this original IW3 asset zone. It is loaded as a
    // gameplay dependency; the T4 session remains the active map provider.
    s_mapSession.gameplayAssetZone = "mp_crash";
    if (enteringT4 || s_mapSession.savedGameplayGametype.empty())
        s_mapSession.savedGameplayGametype = savedGametype;
    return true;
}

bool DB_IW4OatSelectIW3GameplaySession(const std::string &mapName, const std::string &savedGametype, std::string &error)
{
    error.clear();
    const IW4OatMapView *mapView = DB_IW4OatGetMapView();
    const bool campaign = DB_IsIW4CampaignMap(mapName.c_str());
    if (mapName.empty() || !mapView || !mapView->world || !mapView->clipMap || !mapView->mapEnts
        || !mapView->entityStringSize || (campaign ? mapView->iw4CampaignEntityText.empty() : mapView->iw3TdmEntityText.empty()))
    {
        error = "an IW4MS GfxWorld, clipMap, and MapEnts entity string must be loaded before selecting IW4 gameplay";
        return false;
    }
    if (s_mapSession.active && s_mapSession.worldProvider == MapWorldProvider::IW4
        && s_mapSession.mapName != Lowercase(mapName))
    {
        error = "end the active IW4 map session before selecting a different IW4 map";
        return false;
    }

    const bool enteringIW4 = !s_mapSession.active || s_mapSession.worldProvider != MapWorldProvider::IW4;
    s_mapSession.active = true;
    s_mapSession.worldProvider = MapWorldProvider::IW4;
    s_mapSession.gameplayProvider = MapGameplayProvider::IW3;
    s_mapSession.ruleSet = campaign ? MapRuleSet::IW4Campaign : MapRuleSet::IW3Multiplayer;
    s_mapSession.scriptDialect = campaign ? MapScriptDialect::IW4Campaign : MapScriptDialect::IW3Multiplayer;
    s_mapSession.wireProfile = campaign ? MapWireProfile::ExtendedEntityIds : MapWireProfile::StockIW3;
    s_mapSession.gameplayCapabilities = (campaign ? MAP_CAPABILITY_CAMPAIGN | MAP_CAPABILITY_HUMAN_ACTORS : MAP_CAPABILITY_MULTIPLAYER)
        | MAP_CAPABILITY_VEHICLES | MAP_CAPABILITY_HELICOPTERS | MAP_CAPABILITY_TURRETS;
    s_mapSession.requiredInitializationResources = MAP_INIT_WORLD_ASSETS | MAP_INIT_GAMEPLAY_ASSETS
        | MAP_INIT_MAP_SCRIPTS | MAP_INIT_ANIMATION | MAP_INIT_NAVIGATION;
    if (campaign)
        s_mapSession.requiredInitializationResources |= MAP_INIT_CAMPAIGN_STATE;
    s_mapSession.contentProfile = campaign ? "iw4ms_campaign" : "iw4ms_world_iw3_multiplayer";
    s_mapSession.mapName = Lowercase(mapName);
    s_mapSession.gameplayAssetZone = campaign ? "" : "mp_crash";
    if (enteringIW4 || s_mapSession.savedGameplayGametype.empty())
        s_mapSession.savedGameplayGametype = savedGametype;
    return true;
}

bool DB_T4OatSelectCoopGameplaySession(const std::string &mapName, const std::string &savedGametype, bool campaignMap, std::string &error)
{
    error.clear();
    const bool enteringT4 = !s_mapSession.active || s_mapSession.worldProvider != MapWorldProvider::T4;
    const T4OatMapProviderView *mapView = DB_T4OatGetMapProviderView();
    if (mapName.empty() || !s_activeWorldView.world || !mapView || !mapView->clipMap || !mapView->mapEnts
        || !mapView->mapEnts->entityString || mapView->mapEnts->numEntityChars <= 0)
    {
        error = "a T4 world, collision map and original entities are required for co-op";
        return false;
    }
    if (s_mapSession.active && s_mapSession.worldProvider == MapWorldProvider::T4
        && (s_mapSession.mapName != Lowercase(mapName)
        || s_mapSession.gameplayProvider != MapGameplayProvider::T4Coop))
    {
        error = "end the active T4 session before selecting co-op";
        return false;
    }
    s_mapSession.active = true;
    s_mapSession.worldProvider = MapWorldProvider::T4;
    s_mapSession.gameplayProvider = MapGameplayProvider::T4Coop;
    s_mapSession.ruleSet = campaignMap ? MapRuleSet::T4Campaign : MapRuleSet::T4Zombies;
    s_mapSession.scriptDialect = MapScriptDialect::T4Coop;
    // T4 Zombies can allocate persistent actor entities above IW3's 10-bit
    // stock entity range. Use the explicit 12-bit session profile so actor
    // references remain intact in snapshots.
    s_mapSession.wireProfile = MapWireProfile::ExtendedEntityIds;
    s_mapSession.gameplayCapabilities = campaignMap
        ? MAP_CAPABILITY_CAMPAIGN | MAP_CAPABILITY_HUMAN_ACTORS
        : MAP_CAPABILITY_ZOMBIE_ACTORS;
    s_mapSession.requiredInitializationResources = MAP_INIT_WORLD_ASSETS | MAP_INIT_MAP_SCRIPTS
        | MAP_INIT_ANIMATION | MAP_INIT_NAVIGATION
        | (campaignMap ? MAP_INIT_CAMPAIGN_STATE : MAP_INIT_NONE);
    s_mapSession.contentProfile = campaignMap ? "t4_campaign" : "t4_zombies";
    s_mapSession.mapName = Lowercase(mapName);
#ifdef KISAK_SP
    // The SP game owns Nacht gameplay; this baseline zone supplies compatible
    // CoD4 SP assets while the T4 OAT zone remains authoritative for WaW data.
    s_mapSession.gameplayAssetZone = "bog_a";
#else
    // Campaign map assets and player definitions are already supplied by the
    // WaW fastfiles. Do not load an unrelated CoD4 map zone for pel1a; retain
    // the existing support-zone path for the established MP co-op maps.
    s_mapSession.gameplayAssetZone = I_stricmp(mapName.c_str(), "pel1a") == 0 ? "" : "mp_crash";
#endif
    if (enteringT4 || s_mapSession.savedGameplayGametype.empty())
        s_mapSession.savedGameplayGametype = savedGametype;
    return true;
}

const MapSessionDescriptor &DB_GetMapSessionDescriptor()
{
    return s_mapSession;
}

bool DB_IsIW3CampaignSession(const char *mapName)
{
    if (!s_mapSession.active || s_mapSession.ruleSet != MapRuleSet::IW3Campaign)
        return false;
    if (!mapName || !mapName[0])
        return true;
    return s_mapSession.mapName == Lowercase(MapTokenFromAssetName(mapName));
}

bool DB_HasGameplayCapability(uint32_t capability, const char *mapName)
{
    if (!s_mapSession.active || !capability)
        return false;
    if (mapName && mapName[0]
        && s_mapSession.mapName != Lowercase(MapTokenFromAssetName(mapName)))
        return false;
    return (s_mapSession.gameplayCapabilities & capability) == capability;
}

bool DB_IsT4WorldSession(const char *mapName)
{
    if (!s_mapSession.active || s_mapSession.worldProvider != MapWorldProvider::T4)
        return false;
    if (!mapName || !mapName[0])
        return true;
    return s_mapSession.mapName == Lowercase(MapTokenFromAssetName(mapName));
}

bool DB_IsIW2WorldSession(const char *mapName)
{
    if (!s_mapSession.active || s_mapSession.worldProvider != MapWorldProvider::IW2)
        return false;
    if (!mapName || !mapName[0])
        return true;
    return s_mapSession.mapName == Lowercase(MapTokenFromAssetName(mapName));
}

bool DB_IsIW4CampaignMap(const char *mapName)
{
    return mapName && !I_stricmp(mapName, "roadkill");
}

bool DB_IsIW4CampaignSession(const char *mapName)
{
    return DB_IsIW4WorldSession(mapName) && s_mapSession.ruleSet == MapRuleSet::IW4Campaign;
}

bool DB_IsIW4WorldSession(const char *mapName)
{
    if (!s_mapSession.active || s_mapSession.worldProvider != MapWorldProvider::IW4)
        return false;
    if (!mapName || !mapName[0])
        return true;
    return s_mapSession.mapName == Lowercase(MapTokenFromAssetName(mapName));
}

bool DB_IsT4WorldWithIW3Gameplay(const char *mapName)
{
    return DB_IsT4WorldSession(mapName) && s_mapSession.gameplayProvider == MapGameplayProvider::IW3;
}

bool DB_IsT4CoopSession(const char *mapName)
{
    return DB_IsT4WorldSession(mapName) && s_mapSession.gameplayProvider == MapGameplayProvider::T4Coop;
}

bool DB_IsT4CampaignSession(const char *mapName)
{
    return DB_IsT4CoopSession(mapName) && s_mapSession.ruleSet == MapRuleSet::T4Campaign;
}

void DB_ClearMapSessionDescriptor()
{
    s_mapSession = {};
}

void DB_T4OatShutdown()
{
    DB_IW4OatShutdown();
    DB_ClearMapSessionDescriptor();
    s_activeWorldView = {};
    s_activeMapProviderView = {};
    DB_T4OatResetFrontendUi();
    ActiveT4Zone().reset();
    ActiveT4Zones().common.reset();
    ActiveT4Zones().localizedCommon.reset();
    ActiveT4Zones().localizedCodePost.reset();
    ActiveT4Zones().codePost.reset();
    ActiveT4Zones().commonPath.clear();
    ActiveT4Zones().commonMatchesMap = false;
    ActiveT4FrontendZones() = {};
}
