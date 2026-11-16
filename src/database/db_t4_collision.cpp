#include "db_t4_collision.h"

#include "db_t4_oat_adapter.h"
#include "Game/T4/T4.h"
#include <qcommon/qcommon.h>
#include <qcommon/threads.h>
#include <server/sv_world.h>
#include "universal/surfaceflags.h"
#include "universal/q_shared.h"
#include "xanim/xmodel.h"
#include "xanim/xanim.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cfloat>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <iterator>
#include <limits>
#include <memory>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace
{
    constexpr int T4_CONTENTS_CLEAR_MASK = static_cast<int>(0xDFFFFFFBu);
    constexpr size_t MAX_T4_COLLISION_ELEMENTS = 4'000'000;

    template <typename T>
    bool HasArray(const T *data, size_t count)
    {
        return count == 0 || data != nullptr;
    }

    template <typename T>
    bool PointerIndex(const T *array, size_t count, const T *pointer, size_t &index, bool allowEnd = false)
    {
        if (!array || !pointer)
            return false;
        const uintptr_t base = reinterpret_cast<uintptr_t>(array);
        const uintptr_t value = reinterpret_cast<uintptr_t>(pointer);
        if (count > ((std::numeric_limits<uintptr_t>::max)() - base) / sizeof(T))
            return false;
        const uintptr_t end = base + count * sizeof(T);
        if (value < base || value > end || (!allowEnd && value == end))
            return false;
        const uintptr_t offset = value - base;
        if (offset % sizeof(T) != 0)
            return false;
        index = static_cast<size_t>(offset / sizeof(T));
        return allowEnd || index < count;
    }

    template <typename T>
    bool PointerSpanIndex(const T *array, size_t count, const T *pointer, size_t span, size_t &index)
    {
        if (span == 0)
        {
            if (!pointer)
            {
                index = 0;
                return true;
            }
            return PointerIndex(array, count, pointer, index, true);
        }
        return PointerIndex(array, count, pointer, index) && span <= count - index;
    }

    bool Finite3(const float value[3])
    {
        return std::isfinite(value[0]) && std::isfinite(value[1]) && std::isfinite(value[2]);
    }

    bool TranslateSurfaceFlags(int sourceFlags, int &nativeFlags, uint32_t &translatedTypes, std::string &error)
    {
        const int sourceType = (sourceFlags & SURF_TYPE_MASK) >> SURF_TYPE_SHIFT;
        int nativeType = sourceType;
        // T4 adds PLAYER and TALL_GRASS after the 29 surface types understood by IW3.
        if (sourceType == 29)
        {
            nativeType = 7; // flesh
            ++translatedTypes;
        }
        else if (sourceType == 30)
        {
            nativeType = 8; // foliage
            ++translatedTypes;
        }
        else if (sourceType < 0 || sourceType >= SURF_TYPECOUNT)
        {
            error = "T4 material uses an unsupported surface-type index " + std::to_string(sourceType);
            return false;
        }
        nativeFlags = (sourceFlags & ~SURF_TYPE_MASK) | (nativeType << SURF_TYPE_SHIFT);
        return true;
    }

    bool ValidateSourceCounts(const T4::clipMap_t &source, std::string &error)
    {
        if (source.planeCount <= 0 || source.planeCount > static_cast<int>(MAX_T4_COLLISION_ELEMENTS)
            || source.numMaterials == 0 || source.numMaterials > MAX_T4_COLLISION_ELEMENTS
            || source.numNodes == 0 || source.numNodes > MAX_T4_COLLISION_ELEMENTS
            || source.numLeafs == 0 || source.numLeafs > MAX_T4_COLLISION_ELEMENTS
            || source.leafbrushNodesCount == 0 || source.leafbrushNodesCount > MAX_T4_COLLISION_ELEMENTS
            || source.numBrushes > (std::numeric_limits<uint16_t>::max)()
            || source.numSubModels == 0 || source.numSubModels > 0xFFF
            || source.triCount < 0 || source.triCount > static_cast<int>(MAX_T4_COLLISION_ELEMENTS)
            || source.borderCount < 0 || source.partitionCount < 0 || source.aabbTreeCount < 0
            || static_cast<size_t>(source.borderCount) > MAX_T4_COLLISION_ELEMENTS
            || static_cast<size_t>(source.partitionCount) > MAX_T4_COLLISION_ELEMENTS
            || static_cast<size_t>(source.aabbTreeCount) > MAX_T4_COLLISION_ELEMENTS
            || source.numStaticModels > MAX_T4_COLLISION_ELEMENTS
            || source.clusterBytes < 0 || static_cast<uint64_t>(source.numClusters) * static_cast<uint64_t>(source.clusterBytes) > MAX_T4_COLLISION_ELEMENTS)
        {
            error = "T4 collision declares a missing, negative, or unreasonable required count";
            return false;
        }

        if (!HasArray(source.planes, static_cast<size_t>(source.planeCount))
            || !HasArray(source.materials, source.numMaterials)
            || !HasArray(source.brushsides, source.numBrushSides)
            || !HasArray(source.brushEdges, source.numBrushEdges)
            || !HasArray(source.nodes, source.numNodes)
            || !HasArray(source.leafs, source.numLeafs)
            || !HasArray(source.leafbrushNodes, source.leafbrushNodesCount)
            || !HasArray(source.leafbrushes, source.numLeafBrushes)
            || !HasArray(source.verts, source.vertCount)
            || !HasArray(source.triIndices, static_cast<size_t>(source.triCount) * 3)
            || !HasArray(source.triEdgeIsWalkable, (static_cast<size_t>(source.triCount) * 3 + 31) / 32 * 4)
            || !HasArray(source.borders, static_cast<size_t>(source.borderCount))
            || !HasArray(source.partitions, static_cast<size_t>(source.partitionCount))
            || !HasArray(source.aabbTrees, static_cast<size_t>(source.aabbTreeCount))
            || !HasArray(source.cmodels, source.numSubModels)
            || !HasArray(source.brushes, source.numBrushes)
            || !HasArray(source.staticModelList, source.numStaticModels)
            || !HasArray(source.visibility, static_cast<size_t>(source.numClusters) * source.clusterBytes)
            || !HasArray(source.brushVerts, source.numBrushVerts))
        {
            error = "T4 collision has a null backing pointer for a nonzero declared count";
            return false;
        }
        return true;
    }

    struct NativeT4XModel
    {
        XModel model{};
        std::string name;
        std::vector<XModelCollSurf_s> surfaces;
        std::vector<std::vector<XModelCollTri_s>> triangles;
    };

    class NativeT4CollisionStorage
    {
    public:
        clipMap_t map{};
        std::string name = "T4 in-memory collision adapter";
        std::string entityName;
        std::string entityText;
        MapEnts mapEntsView{};
        cbrush_t boxBrush{};
        std::vector<cplane_s> planes;
        std::vector<dmaterial_t> materials;
        std::vector<cbrushside_t> brushSides;
        std::vector<uint8_t> brushEdges;
        std::vector<cNode_t> nodes;
        std::vector<cLeaf_t> leaves;
        std::vector<cLeafBrushNode_s> leafBrushNodes;
        std::vector<uint16_t> leafBrushes;
        std::vector<uint32_t> leafSurfaces;
        std::vector<float> vertices;
        std::vector<uint16_t> triangleIndices;
        std::vector<uint8_t> triangleWalkable;
        std::vector<CollisionBorder> borders;
        std::vector<CollisionPartition> partitions;
        std::vector<CollisionAabbTree> aabbTrees;
        std::vector<cmodel_t> models;
        std::vector<cbrush_t> brushes;
        std::vector<uint8_t> visibility;
        std::vector<cStaticModel_s> staticModels;
        std::vector<std::unique_ptr<NativeT4XModel>> xmodels;
        std::unordered_map<const T4::XModel *, NativeT4XModel *> xmodelLookup;
        uint32_t translatedSurfaceTypes = 0;
        uint32_t supportedStaticModelPlacements = 0;
        uint32_t staticModelsWithoutCollision = 0;
        uint32_t staticModelsRejected = 0;
        uint32_t sourceBrushVertexCount = 0;
        uint32_t sourceT4IndexMetadataCount = 0;
        uint32_t sourceLeafBrushCount = 0;
        uint32_t sourceBrushCount = 0;
        uint32_t remappedDanglingBrushRefs = 0;
        uint32_t staticModelBoundsAdjusted = 0;
        float maximumStaticModelBoundsDelta = 0.0f;

        bool Build(const T4::clipMap_t &source, std::string &error)
        {
            if (!ValidateSourceCounts(source, error))
                return false;
            Com_Printf(CON_CHANNEL_SYSTEM, "T4 CM conversion: source counts and backing pointers validated.\n");

            if (!source.mapEnts || !source.mapEnts->entityString || source.mapEnts->numEntityChars <= 0
                || source.mapEnts->numEntityChars > 64 * 1024 * 1024)
            {
                error = "T4 MapEnts does not contain a bounded entity string for the IW3 gameplay view";
                return false;
            }
            entityName = source.mapEnts->name ? source.mapEnts->name : name;
            if (DB_IsT4CoopSession())
            {
                // Co-op scripts depend on original script_structs, targets,
                // triggers and spawners. Keep the source entity definitions.
                entityText.assign(source.mapEnts->entityString, static_cast<size_t>(source.mapEnts->numEntityChars));
                if (entityText.empty() || entityText.back() != '\0') entityText.push_back('\0');
                Com_Printf(CON_CHANNEL_SYSTEM, "T4 co-op collision: retaining %u bytes of original map entities.\n", source.mapEnts->numEntityChars);
            }
            else
            {
                std::string entityDiagnostics;
                if (!DB_T4OatBuildIW3GameplayEntityText(nullptr, nullptr, nullptr, entityText, entityDiagnostics, error))
                    return false;
                Com_Printf(CON_CHANNEL_SYSTEM, "%s", entityDiagnostics.c_str());
            }
            mapEntsView.name = entityName.c_str();
            mapEntsView.entityString = entityText.data();
            mapEntsView.numEntityChars = static_cast<int>(entityText.size());

            planes.resize(static_cast<size_t>(source.planeCount));
            materials.resize(source.numMaterials);
            brushSides.resize(source.numBrushSides);
            brushEdges.resize(source.numBrushEdges);
            nodes.resize(source.numNodes);
            leaves.resize(source.numLeafs);
            leafBrushNodes.resize(source.leafbrushNodesCount);
            leafBrushes.assign(source.leafbrushes, source.leafbrushes + source.numLeafBrushes);
            sourceLeafBrushCount = source.numLeafBrushes;
            sourceBrushCount = source.numBrushes;
            size_t totalLeafNodeBrushRefs = 0;
            for (size_t i = 0; i < source.leafbrushNodesCount; ++i)
            {
                const int16_t count = source.leafbrushNodes[i].leafBrushCount;
                if (count > 0)
                {
                    if (!source.leafbrushNodes[i].data.leaf.brushes
                        || static_cast<size_t>(count) > MAX_T4_COLLISION_ELEMENTS - totalLeafNodeBrushRefs)
                    {
                        error = "T4 leaf-brush node " + std::to_string(i) + " has a null or unreasonable brush list";
                        return false;
                    }
                    totalLeafNodeBrushRefs += static_cast<size_t>(count);
                }
            }
            if (leafBrushes.size() > MAX_T4_COLLISION_ELEMENTS - totalLeafNodeBrushRefs)
            {
                error = "T4 leaf-brush references exceed the conversion limit";
                return false;
            }
            leafBrushes.reserve(leafBrushes.size() + totalLeafNodeBrushRefs);
            size_t invalidBrushRefs = 0;
            size_t zeroBrushRefs = 0;
            uint16_t maximumBrushRef = 0;
            size_t invalidSamples = 0;
            for (size_t i = 0; i < source.leafbrushNodesCount; ++i)
            {
                const T4::cLeafBrushNode_s &node = source.leafbrushNodes[i];
                if (node.leafBrushCount <= 0)
                    continue;
                for (int j = 0; j < node.leafBrushCount; ++j)
                {
                    const uint16_t ref = node.data.leaf.brushes[j];
                    maximumBrushRef = (std::max)(maximumBrushRef, ref);
                    zeroBrushRefs += ref == 0;
                    if (ref >= source.numBrushes)
                    {
                        ++invalidBrushRefs;
                        if (invalidSamples++ < 8)
                            Com_Printf(CON_CHANNEL_SYSTEM, "T4 leaf-brush source reference out of range: node %zu item %d -> %u (brush count %u).\n",
                                i, j, ref, source.numBrushes);
                    }
                }
            }
            Com_Printf(CON_CHANNEL_SYSTEM,
                "T4 leaf-brush source index scan: node refs %zu; out-of-range %zu; zero refs %zu; maximum ref %u; brush count %u.\n",
                totalLeafNodeBrushRefs, invalidBrushRefs, zeroBrushRefs, maximumBrushRef, source.numBrushes);
            if (invalidBrushRefs == 1 && maximumBrushRef == source.numBrushes
                && source.numBrushes < (std::numeric_limits<uint16_t>::max)())
            {
                for (size_t i = 0; i < source.leafbrushNodesCount; ++i)
                {
                    const T4::cLeafBrushNode_s &node = source.leafbrushNodes[i];
                    if (node.leafBrushCount <= 0)
                        continue;
                    for (int j = 0; j < node.leafBrushCount; ++j)
                    {
                        if (node.data.leaf.brushes[j] != source.numBrushes)
                            continue;
                        size_t referencingLeaves = 0;
                        for (uint32_t leaf = 0; leaf < source.numLeafs; ++leaf)
                            referencingLeaves += source.leafs[leaf].leafBrushNode == static_cast<int>(i);
                        Com_Printf(CON_CHANNEL_SYSTEM,
                            "T4 collision data has one dangling brush ref %u in leaf-brush node %zu (node contents 0x%08X, world leaves referencing node %zu). It will use an explicit empty native brush sentinel; no geometry is fabricated.\n",
                            source.numBrushes, i, static_cast<unsigned int>(node.contents), referencingLeaves);
                        remappedDanglingBrushRefs = 1;
                        break;
                    }
                    if (remappedDanglingBrushRefs)
                        break;
                }
            }
            else if (invalidBrushRefs != 0)
            {
                error = "T4 leaf-brush nodes contain out-of-range brush references that cannot be represented safely";
                return false;
            }
            for (uint16_t brushIndex : leafBrushes)
            {
                if (brushIndex >= source.numBrushes)
                {
                    error = "T4 top-level leaf-brush array contains a brush index outside clipMap.brushes";
                    return false;
                }
            }
            vertices.resize(static_cast<size_t>(source.vertCount) * 3);
            triangleIndices.assign(source.triIndices, source.triIndices + static_cast<size_t>(source.triCount) * 3);
            triangleWalkable.resize((static_cast<size_t>(source.triCount) * 3 + 31) / 32 * 4);
            borders.resize(static_cast<size_t>(source.borderCount));
            partitions.resize(static_cast<size_t>(source.partitionCount));
            aabbTrees.resize(static_cast<size_t>(source.aabbTreeCount));
            models.resize(source.numSubModels);
            brushes.resize(source.numBrushes);
            if (remappedDanglingBrushRefs)
                brushes.reserve(static_cast<size_t>(source.numBrushes) + 1);
            visibility.resize(static_cast<size_t>(source.numClusters) * source.clusterBytes);
            staticModels.resize(source.numStaticModels);
            sourceBrushVertexCount = source.numBrushVerts;
            sourceT4IndexMetadataCount = source.nuinds;

            for (int i = 0; i < source.planeCount; ++i)
            {
                const T4::cplane_s &in = source.planes[i];
                if (!Finite3(in.normal) || !std::isfinite(in.dist) || static_cast<unsigned char>(in.type) > 5)
                {
                    error = "T4 collision plane " + std::to_string(i) + " has nonfinite values or an invalid type";
                    return false;
                }
                cplane_s &out = planes[static_cast<size_t>(i)];
                std::copy(in.normal, in.normal + 3, out.normal);
                out.dist = in.dist;
                out.type = static_cast<uint8_t>(in.type);
                out.signbits = 0;
                for (int axis = 0; axis < 3; ++axis)
                    if (out.normal[axis] < 0.0f)
                        out.signbits |= static_cast<uint8_t>(1u << axis);
                out.pad[0] = 0;
                out.pad[1] = 0;
            }

            for (size_t i = 0; i < materials.size(); ++i)
            {
                const T4::dmaterial_t &in = source.materials[i];
                dmaterial_t &out = materials[i];
                std::memcpy(out.material, in.material, sizeof(out.material));
                out.material[sizeof(out.material) - 1] = '\0';
                if (!TranslateSurfaceFlags(in.surfaceFlags, out.surfaceFlags, translatedSurfaceTypes, error))
                {
                    error = "T4 material '" + std::string(out.material) + "': " + error;
                    return false;
                }
                // Match the native IW3 CM loader's removal of non-colliding and translucent bits.
                out.contentFlags = in.contentFlags & T4_CONTENTS_CLEAR_MASK;
            }

            if (!brushEdges.empty())
                std::memcpy(brushEdges.data(), source.brushEdges, brushEdges.size());
            if (!triangleWalkable.empty())
                std::memcpy(triangleWalkable.data(), source.triEdgeIsWalkable, triangleWalkable.size());
            if (!vertices.empty())
                std::memcpy(vertices.data(), source.verts, vertices.size() * sizeof(float));
            if (!visibility.empty())
                std::memcpy(visibility.data(), source.visibility, visibility.size());

            for (size_t i = 0; i < brushSides.size(); ++i)
            {
                const T4::cbrushside_t &in = source.brushsides[i];
                size_t planeIndex = 0;
                if (!PointerIndex(source.planes, static_cast<size_t>(source.planeCount), in.plane, planeIndex))
                {
                    error = "T4 brush side " + std::to_string(i) + " references a plane outside clipMap.planes";
                    return false;
                }
                if (in.materialNum >= materials.size())
                {
                    error = "T4 brush side " + std::to_string(i) + " references material " + std::to_string(in.materialNum);
                    return false;
                }
                cbrushside_t &out = brushSides[i];
                out.plane = &planes[planeIndex];
                out.materialNum = in.materialNum;
                out.firstAdjacentSideOffset = in.firstAdjacentSideOffset;
                out.edgeCount = static_cast<uint8_t>(in.edgeCount);
            }

            for (size_t i = 0; i < brushes.size(); ++i)
            {
                const T4::cbrush_t &in = source.brushes[i];
                cbrush_t &out = brushes[i];
                if (!Finite3(in.mins) || !Finite3(in.maxs) || in.numsides > source.numBrushSides)
                {
                    error = "T4 brush " + std::to_string(i) + " has invalid bounds or side count";
                    return false;
                }
                size_t sideIndex = 0;
                if (!PointerSpanIndex(source.brushsides, source.numBrushSides, in.sides, in.numsides, sideIndex))
                {
                    error = "T4 brush " + std::to_string(i) + " side span is outside clipMap.brushsides";
                    return false;
                }
                size_t edgeIndex = 0;
                bool hasEdgeBase = in.baseAdjacentSide != nullptr;
                if (hasEdgeBase && !PointerIndex(source.brushEdges, source.numBrushEdges, in.baseAdjacentSide, edgeIndex, true))
                {
                    // Some SP zones retain a stale edge pointer on an axial
                    // box with no adjacency entries at all. Neither native
                    // winding builder dereferences it when every count is 0.
                    bool hasEdges = in.numsides != 0;
                    for (int sign = 0; sign < 2; ++sign)
                        for (int axis = 0; axis < 3; ++axis)
                            hasEdges = hasEdges || in.edgeCount[sign][axis] != 0;
                    if (hasEdges)
                    {
                        error = "T4 brush " + std::to_string(i) + " edge pointer is outside clipMap.brushEdges";
                        return false;
                    }
                    hasEdgeBase = false;
                    Com_PrintWarning(CON_CHANNEL_SYSTEM, "T4 brush %zu: ignored an out-of-range unused adjacency pointer (all edge counts are zero).\n", i);
                }
                std::copy(in.mins, in.mins + 3, out.mins);
                std::copy(in.maxs, in.maxs + 3, out.maxs);
                out.contents = in.contents & T4_CONTENTS_CLEAR_MASK;
                out.numsides = in.numsides;
                out.sides = in.numsides ? &brushSides[sideIndex] : nullptr;
                for (int sign = 0; sign < 2; ++sign)
                {
                    for (int axis = 0; axis < 3; ++axis)
                    {
                        const int materialIndex = in.axialMaterialNum[sign][axis];
                        if (materialIndex < 0 || static_cast<size_t>(materialIndex) >= materials.size())
                        {
                            error = "T4 brush " + std::to_string(i) + " has invalid axial material reference";
                            return false;
                        }
                        out.axialMaterialNum[sign][axis] = in.axialMaterialNum[sign][axis];
                        const size_t edgeCount = static_cast<unsigned char>(in.edgeCount[sign][axis]);
                        const int firstOffset = in.firstAdjacentSideOffsets[sign][axis];
                        if (firstOffset < 0 || !hasEdgeBase && edgeCount != 0
                            || (hasEdgeBase && (edgeIndex + static_cast<size_t>(firstOffset) > source.numBrushEdges
                                || edgeCount > source.numBrushEdges - edgeIndex - static_cast<size_t>(firstOffset))))
                        {
                            error = "T4 brush " + std::to_string(i) + " axial edge span is invalid";
                            return false;
                        }
                        out.firstAdjacentSideOffsets[sign][axis] = in.firstAdjacentSideOffsets[sign][axis];
                        out.edgeCount[sign][axis] = static_cast<uint8_t>(in.edgeCount[sign][axis]);
                    }
                }
                if (in.numverts)
                {
                    size_t brushVertIndex = 0;
                    if (!PointerSpanIndex(source.brushVerts, source.numBrushVerts, in.verts, in.numverts, brushVertIndex))
                    {
                        error = "T4 brush " + std::to_string(i) + " has an invalid brush-vertex span";
                        return false;
                    }
                    for (size_t vertex = 0; vertex < in.numverts; ++vertex)
                    {
                        if (!Finite3(source.brushVerts[brushVertIndex + vertex].v))
                        {
                            error = "T4 brush " + std::to_string(i) + " references a nonfinite brush vertex";
                            return false;
                        }
                    }
                }
                for (uint32_t side = 0; side < in.numsides; ++side)
                {
                    const cbrushside_t &nativeSide = brushSides[sideIndex + side];
                    const int edgeCount = nativeSide.edgeCount;
                    const int firstOffset = nativeSide.firstAdjacentSideOffset;
                    if (firstOffset < 0 || (edgeCount != 0 && !hasEdgeBase)
                        || (hasEdgeBase && (edgeIndex + static_cast<size_t>(firstOffset) > source.numBrushEdges
                            || static_cast<size_t>(edgeCount) > source.numBrushEdges - edgeIndex - static_cast<size_t>(firstOffset))))
                    {
                        error = "T4 brush " + std::to_string(i) + " side edge span is invalid";
                        return false;
                    }
                }
                out.baseAdjacentSide = hasEdgeBase ? brushEdges.data() + edgeIndex : nullptr;
            }
            Com_Printf(CON_CHANNEL_SYSTEM, "T4 CM conversion: copied %zu planes, %zu materials, %zu brushes and %zu brush sides.\n",
                planes.size(), materials.size(), brushes.size(), brushSides.size());

            for (size_t i = 0; i < nodes.size(); ++i)
            {
                const T4::cNode_t &in = source.nodes[i];
                size_t planeIndex = 0;
                if (!PointerIndex(source.planes, static_cast<size_t>(source.planeCount), in.plane, planeIndex))
                {
                    error = "T4 BSP node " + std::to_string(i) + " references a plane outside clipMap.planes";
                    return false;
                }
                nodes[i].plane = &planes[planeIndex];
                for (int side = 0; side < 2; ++side)
                {
                    const int child = in.children[side];
                    if ((child >= 0 && static_cast<size_t>(child) >= nodes.size())
                        || (child < 0 && static_cast<size_t>(-1 - child) >= leaves.size()))
                    {
                        error = "T4 BSP node " + std::to_string(i) + " has an out-of-range child";
                        return false;
                    }
                    nodes[i].children[side] = static_cast<int16_t>(child);
                }
            }
            if (!ValidateBspAcyclic(error))
                return false;
            Com_Printf(CON_CHANNEL_SYSTEM, "T4 CM conversion: copied and checked %zu BSP nodes.\n", nodes.size());

            if (remappedDanglingBrushRefs)
            {
                cbrush_t emptySentinel{};
                brushes.push_back(emptySentinel);
            }

            for (size_t i = 0; i < leafBrushNodes.size(); ++i)
            {
                const T4::cLeafBrushNode_s &in = source.leafbrushNodes[i];
                cLeafBrushNode_s &out = leafBrushNodes[i];
                // IW3 reserves node 0 as the null/sentinel reference; its payload is not traversed.
                if (i == 0 && in.leafBrushCount == 0)
                {
                    out = {};
                    continue;
                }
                out.axis = static_cast<uint8_t>(in.axis);
                out.leafBrushCount = in.leafBrushCount;
                out.contents = in.contents & T4_CONTENTS_CLEAR_MASK;
                if (in.leafBrushCount > 0)
                {
                    const size_t brushListIndex = leafBrushes.size();
                    for (int brush = 0; brush < in.leafBrushCount; ++brush)
                    {
                        const uint16_t brushIndex = in.data.leaf.brushes[brush];
                        if (brushIndex >= source.numBrushes && !(remappedDanglingBrushRefs && brushIndex == source.numBrushes))
                        {
                            error = "T4 leaf-brush node " + std::to_string(i) + " references brush "
                                + std::to_string(brushIndex) + " outside clipMap.brushes";
                            return false;
                        }
                        leafBrushes.push_back(brushIndex);
                    }
                    out.data.leaf.brushes = leafBrushes.data() + brushListIndex;
                }
                else
                {
                    if (in.axis < 0 || in.axis > 2 || !std::isfinite(in.data.children.dist) || !std::isfinite(in.data.children.range)
                        || (in.leafBrushCount < 0 && i + 1 >= leafBrushNodes.size()))
                    {
                        error = "T4 leaf-brush node " + std::to_string(i) + " has invalid split metadata";
                        return false;
                    }
                    out.data.children.dist = in.data.children.dist;
                    out.data.children.range = in.data.children.range;
                    for (int child = 0; child < 2; ++child)
                    {
                        const uint16_t offset = in.data.children.childOffset[child];
                        if (offset == 0 || static_cast<size_t>(offset) >= leafBrushNodes.size() - i)
                        {
                            error = "T4 leaf-brush node " + std::to_string(i) + " has an out-of-range child offset";
                            return false;
                        }
                        out.data.children.childOffset[child] = offset;
                    }
                }
            }
            for (uint16_t brushIndex : leafBrushes)
            {
                if (brushIndex >= brushes.size())
                {
                    error = "T4 leaf-brush list contains a brush index outside clipMap.brushes";
                    return false;
                }
            }
            Com_Printf(CON_CHANNEL_SYSTEM,
                "T4 CM conversion: copied %zu leaf-brush nodes and %zu per-node brush references (%u in source top-level array).\n",
                leafBrushNodes.size(), leafBrushes.size() - sourceLeafBrushCount, sourceLeafBrushCount);

            for (size_t i = 0; i < leaves.size(); ++i)
            {
                const T4::cLeaf_t &in = source.leafs[i];
                cLeaf_t &out = leaves[i];
                if (!Finite3(in.mins) || !Finite3(in.maxs) || in.leafBrushNode < 0
                    || static_cast<size_t>(in.leafBrushNode) >= leafBrushNodes.size()
                    || static_cast<size_t>(in.firstCollAabbIndex) + in.collAabbCount > aabbTrees.size())
                {
                    error = "T4 BSP leaf " + std::to_string(i) + " has invalid bounds or collision references";
                    return false;
                }
                out.firstCollAabbIndex = in.firstCollAabbIndex;
                out.collAabbCount = in.collAabbCount;
                out.brushContents = in.brushContents & T4_CONTENTS_CLEAR_MASK;
                out.terrainContents = 0;
                std::copy(in.mins, in.mins + 3, out.mins);
                std::copy(in.maxs, in.maxs + 3, out.maxs);
                out.leafBrushNode = in.leafBrushNode;
                out.cluster = in.cluster;
            }

            for (size_t i = 0; i < borders.size(); ++i)
            {
                const T4::CollisionBorder &in = source.borders[i];
                CollisionBorder &out = borders[i];
                if (!Finite3(in.distEq) || !std::isfinite(in.zBase) || !std::isfinite(in.zSlope)
                    || !std::isfinite(in.start) || !std::isfinite(in.length))
                {
                    error = "T4 collision border " + std::to_string(i) + " contains nonfinite values";
                    return false;
                }
                std::copy(in.distEq, in.distEq + 3, out.distEq);
                out.zBase = in.zBase;
                out.zSlope = in.zSlope;
                out.start = in.start;
                out.length = in.length;
            }
            uint64_t partitionTriangleTotal = 0;
            for (size_t i = 0; i < partitions.size(); ++i)
            {
                const T4::CollisionPartition &in = source.partitions[i];
                CollisionPartition &out = partitions[i];
                if (in.firstTri < 0 || static_cast<uint64_t>(in.firstTri) + in.triCount > triangleIndices.size() / 3)
                {
                    error = "T4 collision partition " + std::to_string(i) + " has an invalid triangle range";
                    return false;
                }
                size_t borderIndex = 0;
                if (!PointerSpanIndex(source.borders, static_cast<size_t>(source.borderCount), in.borders,
                    static_cast<size_t>(in.borderCount), borderIndex))
                {
                    error = "T4 collision partition " + std::to_string(i) + " has an invalid border span";
                    return false;
                }
                out.triCount = in.triCount;
                out.borderCount = in.borderCount;
                out.firstTri = in.firstTri;
                out.borders = in.borderCount ? &borders[borderIndex] : nullptr;
                partitionTriangleTotal += in.triCount;
            }
            if (partitionTriangleTotal != static_cast<uint64_t>(source.triCount))
            {
                error = "T4 collision partitions cover " + std::to_string(partitionTriangleTotal)
                    + " triangles but clipMap.triCount is " + std::to_string(source.triCount);
                return false;
            }
            for (size_t i = 0; i < triangleIndices.size(); ++i)
            {
                if (triangleIndices[i] >= source.vertCount)
                {
                    error = "T4 collision triangle index " + std::to_string(i) + " references a missing vertex";
                    return false;
                }
            }

            for (size_t i = 0; i < aabbTrees.size(); ++i)
            {
                const T4::CollisionAabbTree &in = source.aabbTrees[i];
                CollisionAabbTree &out = aabbTrees[i];
                if (!Finite3(in.origin) || !Finite3(in.halfSize) || in.halfSize[0] < 0.0f
                    || in.halfSize[1] < 0.0f || in.halfSize[2] < 0.0f || in.materialIndex >= materials.size())
                {
                    error = "T4 collision AABB tree node " + std::to_string(i) + " has invalid bounds or material";
                    return false;
                }
                std::copy(in.origin, in.origin + 3, out.origin);
                std::copy(in.halfSize, in.halfSize + 3, out.halfSize);
                out.materialIndex = in.materialIndex;
                out.childCount = in.childCount;
                out.u.firstChildIndex = in.u.firstChildIndex;
                if (in.childCount)
                {
                    if (in.u.firstChildIndex < 0 || static_cast<uint64_t>(in.u.firstChildIndex) + in.childCount > aabbTrees.size())
                    {
                        error = "T4 collision AABB internal node " + std::to_string(i) + " has an invalid child span";
                        return false;
                    }
                }
                else if (in.u.partitionIndex < 0 || static_cast<size_t>(in.u.partitionIndex) >= partitions.size())
                {
                    error = "T4 collision AABB leaf " + std::to_string(i) + " references a missing partition";
                    return false;
                }
            }
            if (!ValidateAabbTrees(error))
                return false;
            Com_Printf(CON_CHANNEL_SYSTEM, "T4 CM conversion: copied %zu terrain triangles, %zu partitions and %zu AABB nodes.\n",
                triangleIndices.size() / 3, partitions.size(), aabbTrees.size());

            for (size_t i = 0; i < leaves.size(); ++i)
            {
                cLeaf_t &leaf = leaves[i];
                for (uint32_t tree = 0; tree < leaf.collAabbCount; ++tree)
                    leaf.terrainContents |= materials[aabbTrees[leaf.firstCollAabbIndex + tree].materialIndex].contentFlags;
            }

            for (size_t i = 0; i < models.size(); ++i)
            {
                const T4::cmodel_t &in = source.cmodels[i];
                cmodel_t &out = models[i];
                if (!Finite3(in.mins) || !Finite3(in.maxs) || !std::isfinite(in.radius)
                    || !CopyLeaf(in.leaf, out.leaf, i, error))
                    return false;
                std::copy(in.mins, in.mins + 3, out.mins);
                std::copy(in.maxs, in.maxs + 3, out.maxs);
                out.radius = in.radius;
            }

            if (!BuildStaticModels(source, error))
                return false;
            Com_Printf(CON_CHANNEL_SYSTEM, "T4 CM conversion: converted %u static-model placements with native XModel collision data.\n",
                supportedStaticModelPlacements);

            map = {};
            map.name = name.c_str();
            map.isInUse = 1;
            // CM_InitThreadData copies these two temporary-trace helpers for
            // every trace context. Native clipmap loaders seed them in
            // CM_InitBoxHull; the adapted clipmap must provide the equivalent
            // storage before the server reaches that initialization step.
            boxBrush = {};
            boxBrush.contents = -1;
            for (int sign = 0; sign < 2; ++sign)
                for (int axis = 0; axis < 3; ++axis)
                    boxBrush.axialMaterialNum[sign][axis] = -1;
            map.box_brush = &boxBrush;
            map.box_model = {};
            map.box_model.leaf.brushContents = -1;
            map.box_model.leaf.terrainContents = 0;
            for (int axis = 0; axis < 3; ++axis)
            {
                map.box_model.leaf.mins[axis] = FLT_MAX;
                map.box_model.leaf.maxs[axis] = -FLT_MAX;
            }
            map.planeCount = static_cast<int>(planes.size());
            map.planes = planes.data();
            map.numStaticModels = static_cast<uint32_t>(staticModels.size());
            map.staticModelList = staticModels.empty() ? nullptr : staticModels.data();
            map.mapEnts = &mapEntsView;
            map.numMaterials = static_cast<uint32_t>(materials.size());
            map.materials = materials.data();
            map.numBrushSides = static_cast<uint32_t>(brushSides.size());
            map.brushsides = brushSides.empty() ? nullptr : brushSides.data();
            map.numBrushEdges = static_cast<uint32_t>(brushEdges.size());
            map.brushEdges = brushEdges.empty() ? nullptr : brushEdges.data();
            map.numNodes = static_cast<uint32_t>(nodes.size());
            map.nodes = nodes.data();
            map.numLeafs = static_cast<uint32_t>(leaves.size());
            map.leafs = leaves.data();
            map.leafbrushNodesCount = static_cast<uint32_t>(leafBrushNodes.size());
            map.leafbrushNodes = leafBrushNodes.data();
            map.numLeafBrushes = static_cast<uint32_t>(leafBrushes.size());
            map.leafbrushes = leafBrushes.empty() ? nullptr : leafBrushes.data();
            map.numLeafSurfaces = static_cast<uint32_t>(leafSurfaces.size());
            map.leafsurfaces = leafSurfaces.empty() ? nullptr : leafSurfaces.data();
            map.vertCount = static_cast<uint32_t>(vertices.size() / 3);
            map.verts = vertices.empty() ? nullptr : reinterpret_cast<float (*)[3]>(vertices.data());
            map.triCount = static_cast<int>(triangleIndices.size() / 3);
            map.triIndices = triangleIndices.empty() ? nullptr : triangleIndices.data();
            map.triEdgeIsWalkable = triangleWalkable.empty() ? nullptr : triangleWalkable.data();
            map.borderCount = static_cast<int>(borders.size());
            map.borders = borders.empty() ? nullptr : borders.data();
            map.partitionCount = static_cast<int>(partitions.size());
            map.partitions = partitions.empty() ? nullptr : partitions.data();
            map.aabbTreeCount = static_cast<int>(aabbTrees.size());
            map.aabbTrees = aabbTrees.empty() ? nullptr : aabbTrees.data();
            map.numSubModels = static_cast<uint32_t>(models.size());
            map.cmodels = models.data();
            map.numBrushes = static_cast<uint16_t>(brushes.size());
            map.brushes = brushes.empty() ? nullptr : brushes.data();
            map.numClusters = static_cast<int>(source.numClusters);
            map.clusterBytes = source.clusterBytes;
            map.visibility = visibility.empty() ? nullptr : visibility.data();
            map.vised = source.vised;
            map.dynEntCount[0] = 0;
            map.dynEntCount[1] = 0;
            map.dynEntDefList[0] = map.dynEntDefList[1] = nullptr;
            map.dynEntPoseList[0] = map.dynEntPoseList[1] = nullptr;
            map.dynEntClientList[0] = map.dynEntClientList[1] = nullptr;
            map.dynEntCollList[0] = map.dynEntCollList[1] = nullptr;
            map.checksum = source.checksum;
            return true;
        }

        bool InstallIW3GameplaySpawns(const T4OatSpawnPoint &dmSpawn, const T4OatSpawnPoint &intermissionSpawn,
            const std::vector<T4OatSpawnPoint> &tdmSpawns, std::string &error)
        {
            std::string compatibilityText;
            std::string diagnostics;
            if (!DB_T4OatBuildIW3GameplayEntityText(&dmSpawn, &intermissionSpawn, &tdmSpawns, compatibilityText, diagnostics, error))
                return false;
            entityText = std::move(compatibilityText);
            mapEntsView.entityString = entityText.data();
            mapEntsView.numEntityChars = static_cast<int>(entityText.size());
            map.mapEnts = &mapEntsView;
            Com_Printf(CON_CHANNEL_SERVER, "%s", diagnostics.c_str());
            return true;
        }

    private:
        bool SetStaticModelCollisionBounds(cStaticModel_s &placement, const NativeT4XModel &model, size_t index, std::string &error)
        {
            double determinant =
                static_cast<double>(placement.invScaledAxis[0][0]) * (placement.invScaledAxis[1][1] * placement.invScaledAxis[2][2] - placement.invScaledAxis[1][2] * placement.invScaledAxis[2][1])
                - static_cast<double>(placement.invScaledAxis[0][1]) * (placement.invScaledAxis[1][0] * placement.invScaledAxis[2][2] - placement.invScaledAxis[1][2] * placement.invScaledAxis[2][0])
                + static_cast<double>(placement.invScaledAxis[0][2]) * (placement.invScaledAxis[1][0] * placement.invScaledAxis[2][1] - placement.invScaledAxis[1][1] * placement.invScaledAxis[2][0]);
            if (!std::isfinite(determinant) || std::fabs(determinant) < 1e-10)
            {
                error = "T4 static-model placement " + std::to_string(index) + " has a singular collision transform";
                return false;
            }

            const double m[3][3] = {
                { placement.invScaledAxis[0][0], placement.invScaledAxis[0][1], placement.invScaledAxis[0][2] },
                { placement.invScaledAxis[1][0], placement.invScaledAxis[1][1], placement.invScaledAxis[1][2] },
                { placement.invScaledAxis[2][0], placement.invScaledAxis[2][1], placement.invScaledAxis[2][2] },
            };
            const double inverse[3][3] = {
                { (m[1][1] * m[2][2] - m[1][2] * m[2][1]) / determinant, (m[0][2] * m[2][1] - m[0][1] * m[2][2]) / determinant, (m[0][1] * m[1][2] - m[0][2] * m[1][1]) / determinant },
                { (m[1][2] * m[2][0] - m[1][0] * m[2][2]) / determinant, (m[0][0] * m[2][2] - m[0][2] * m[2][0]) / determinant, (m[0][2] * m[1][0] - m[0][0] * m[1][2]) / determinant },
                { (m[1][0] * m[2][1] - m[1][1] * m[2][0]) / determinant, (m[0][1] * m[2][0] - m[0][0] * m[2][1]) / determinant, (m[0][0] * m[1][1] - m[0][1] * m[1][0]) / determinant },
            };

            float collisionMins[3] = { FLT_MAX, FLT_MAX, FLT_MAX };
            float collisionMaxs[3] = { -FLT_MAX, -FLT_MAX, -FLT_MAX };
            bool hasBounds = false;
            for (const XModelCollSurf_s &surface : model.surfaces)
            {
                if (!surface.contents)
                    continue;
                hasBounds = true;
                for (int cornerIndex = 0; cornerIndex < 8; ++cornerIndex)
                {
                    const double local[3] = {
                        (cornerIndex & 1) ? surface.mins[0] : surface.maxs[0],
                        (cornerIndex & 2) ? surface.mins[1] : surface.maxs[1],
                        (cornerIndex & 4) ? surface.mins[2] : surface.maxs[2],
                    };
                    for (int axis = 0; axis < 3; ++axis)
                    {
                        const double world = placement.origin[axis]
                            + local[0] * inverse[0][axis]
                            + local[1] * inverse[1][axis]
                            + local[2] * inverse[2][axis];
                        if (!std::isfinite(world))
                        {
                            error = "T4 static-model placement " + std::to_string(index) + " produced nonfinite collision bounds";
                            return false;
                        }
                        collisionMins[axis] = (std::min)(collisionMins[axis], static_cast<float>(world));
                        collisionMaxs[axis] = (std::max)(collisionMaxs[axis], static_cast<float>(world));
                    }
                }
            }
            if (!hasBounds)
                return true;

            float maximumDelta = 0.0f;
            for (int axis = 0; axis < 3; ++axis)
            {
                maximumDelta = (std::max)(maximumDelta, std::fabs(placement.absmin[axis] - collisionMins[axis]));
                maximumDelta = (std::max)(maximumDelta, std::fabs(placement.absmax[axis] - collisionMaxs[axis]));
            }
            if (maximumDelta > 1.0f)
            {
                ++staticModelBoundsAdjusted;
                maximumStaticModelBoundsDelta = (std::max)(maximumStaticModelBoundsDelta, maximumDelta);
                if (staticModelBoundsAdjusted <= 8)
                    Com_Printf(CON_CHANNEL_SYSTEM,
                        "T4 static-model collision bounds differ from source placement %zu by up to %.2f units; registering collision-derived bounds.\n",
                        index, maximumDelta);
            }
            std::copy(collisionMins, collisionMins + 3, placement.absmin);
            std::copy(collisionMaxs, collisionMaxs + 3, placement.absmax);
            return true;
        }

        template <typename T4Leaf>
        bool CopyLeaf(const T4Leaf &in, cLeaf_t &out, size_t modelIndex, std::string &error)
        {
            if (!Finite3(in.mins) || !Finite3(in.maxs) || in.leafBrushNode < 0
                || static_cast<size_t>(in.leafBrushNode) >= leafBrushNodes.size()
                || static_cast<size_t>(in.firstCollAabbIndex) + in.collAabbCount > aabbTrees.size())
            {
                error = "T4 submodel " + std::to_string(modelIndex) + " has invalid leaf references";
                return false;
            }
            out.firstCollAabbIndex = in.firstCollAabbIndex;
            out.collAabbCount = in.collAabbCount;
            out.brushContents = in.brushContents & T4_CONTENTS_CLEAR_MASK;
            out.terrainContents = 0;
            std::copy(in.mins, in.mins + 3, out.mins);
            std::copy(in.maxs, in.maxs + 3, out.maxs);
            out.leafBrushNode = in.leafBrushNode;
            out.cluster = in.cluster;
            for (uint32_t tree = 0; tree < out.collAabbCount; ++tree)
                out.terrainContents |= materials[aabbTrees[out.firstCollAabbIndex + tree].materialIndex].contentFlags;
            return true;
        }

        bool ValidateBspAcyclic(std::string &error)
        {
            std::vector<uint8_t> color(nodes.size(), 0);
            std::vector<std::pair<size_t, bool>> stack;
            for (size_t root = 0; root < nodes.size(); ++root)
            {
                if (color[root])
                    continue;
                stack.emplace_back(root, false);
                while (!stack.empty())
                {
                    const auto [index, leaving] = stack.back();
                    stack.pop_back();
                    if (leaving)
                    {
                        color[index] = 2;
                        continue;
                    }
                    if (color[index] == 2)
                        continue;
                    if (color[index] == 1)
                    {
                        error = "T4 collision BSP contains a cycle at node " + std::to_string(index);
                        return false;
                    }
                    color[index] = 1;
                    stack.emplace_back(index, true);
                    for (int side = 1; side >= 0; --side)
                    {
                        const int child = nodes[index].children[side];
                        if (child >= 0)
                        {
                            const size_t childIndex = static_cast<size_t>(child);
                            if (color[childIndex] == 1)
                            {
                                error = "T4 collision BSP contains a cycle from node " + std::to_string(index);
                                return false;
                            }
                            if (color[childIndex] == 0)
                                stack.emplace_back(childIndex, false);
                        }
                    }
                }
            }
            return true;
        }

        bool ValidateAabbTrees(std::string &error)
        {
            std::vector<uint8_t> color(aabbTrees.size(), 0);
            std::vector<std::pair<size_t, bool>> stack;
            for (size_t root = 0; root < aabbTrees.size(); ++root)
            {
                if (color[root])
                    continue;
                stack.emplace_back(root, false);
                while (!stack.empty())
                {
                    const auto [index, leaving] = stack.back();
                    stack.pop_back();
                    if (leaving)
                    {
                        color[index] = 2;
                        continue;
                    }
                    if (color[index] == 2)
                        continue;
                    if (color[index] == 1)
                    {
                        error = "T4 collision AABB tree contains a cycle at node " + std::to_string(index);
                        return false;
                    }
                    color[index] = 1;
                    stack.emplace_back(index, true);
                    const CollisionAabbTree &node = aabbTrees[index];
                    if (node.childCount)
                    {
                        for (uint32_t child = node.childCount; child > 0; --child)
                        {
                            const size_t childIndex = static_cast<size_t>(node.u.firstChildIndex) + child - 1;
                            if (color[childIndex] == 1)
                            {
                                error = "T4 collision AABB tree contains a cycle from node " + std::to_string(index);
                                return false;
                            }
                            if (color[childIndex] == 0)
                                stack.emplace_back(childIndex, false);
                        }
                    }
                }
            }
            return true;
        }

        bool BuildStaticModels(const T4::clipMap_t &source, std::string &error)
        {
            for (size_t i = 0; i < staticModels.size(); ++i)
            {
                const T4::cStaticModel_s &in = source.staticModelList[i];
                cStaticModel_s &out = staticModels[i];
                if (!Finite3(in.origin) || !Finite3(in.absmin) || !Finite3(in.absmax))
                {
                    error = "T4 static-model placement " + std::to_string(i) + " has nonfinite bounds";
                    return false;
                }
                // CM_LinkAllStaticModels writes this in-place. A new map-world link
                // starts with an empty per-placement chain regardless of OAT data.
                out.writable.nextModelInWorldSector = 0;
                std::copy(in.origin, in.origin + 3, out.origin);
                std::memcpy(out.invScaledAxis, in.invScaledAxis, sizeof(out.invScaledAxis));
                std::copy(in.absmin, in.absmin + 3, out.absmin);
                std::copy(in.absmax, in.absmax + 3, out.absmax);
                for (int row = 0; row < 3; ++row)
                    if (!Finite3(out.invScaledAxis[row]))
                    {
                        error = "T4 static-model placement " + std::to_string(i) + " has a nonfinite transform";
                        return false;
                    }

                if (!in.xmodel || in.xmodel->numCollSurfs <= 0)
                {
                    ++staticModelsWithoutCollision;
                    continue;
                }
                if (!in.xmodel->collSurfs)
                {
                    error = "T4 static-model placement " + std::to_string(i) + " references collision surfaces with a null XModel array";
                    return false;
                }
                if (in.xmodel->collLod < 0)
                {
                    ++staticModelsRejected;
                    continue;
                }
                NativeT4XModel *nativeModel = FindOrBuildXModel(in.xmodel, error);
                if (!nativeModel)
                {
                    ++staticModelsRejected;
                    if (!error.empty())
                        return false;
                    continue;
                }
                out.xmodel = &nativeModel->model;
                if (!SetStaticModelCollisionBounds(out, *nativeModel, i, error))
                    return false;
                if (nativeModel->model.contents & (MASK_PLAYERSOLID | MASK_SHOT))
                    ++supportedStaticModelPlacements;
                else
                    ++staticModelsWithoutCollision;
            }
            return true;
        }

        NativeT4XModel *FindOrBuildXModel(const T4::XModel *sourceModel, std::string &error)
        {
            auto found = xmodelLookup.find(sourceModel);
            if (found != xmodelLookup.end())
                return found->second;
            if (sourceModel->numCollSurfs < 0 || sourceModel->numCollSurfs > 1000000 || !sourceModel->collSurfs)
            {
                error = "T4 XModel has an invalid collision-surface array";
                return nullptr;
            }

            auto model = std::make_unique<NativeT4XModel>();
            model->name = sourceModel->name ? sourceModel->name : "<unnamed T4 XModel>";
            model->model.name = model->name.c_str();
            model->model.collLod = sourceModel->collLod;
            model->model.numCollSurfs = sourceModel->numCollSurfs;
            model->surfaces.resize(static_cast<size_t>(sourceModel->numCollSurfs));
            model->triangles.resize(model->surfaces.size());
            int modelContents = 0;
            for (size_t surfaceIndex = 0; surfaceIndex < model->surfaces.size(); ++surfaceIndex)
            {
                const T4::XModelCollSurf_s &in = sourceModel->collSurfs[surfaceIndex];
                XModelCollSurf_s &out = model->surfaces[surfaceIndex];
                if (in.numCollTris < 0 || in.numCollTris > 1000000
                    || !HasArray(in.collTris, static_cast<size_t>(in.numCollTris))
                    || !Finite3(in.mins) || !Finite3(in.maxs))
                {
                    error = "T4 XModel '" + std::string(sourceModel->name ? sourceModel->name : "<unnamed>")
                        + "' has an invalid collision surface";
                    return nullptr;
                }
                out.numCollTris = in.numCollTris;
                std::copy(in.mins, in.mins + 3, out.mins);
                std::copy(in.maxs, in.maxs + 3, out.maxs);
                out.boneIdx = in.boneIdx;
                out.contents = in.contents & T4_CONTENTS_CLEAR_MASK;
                if (!TranslateSurfaceFlags(in.surfFlags, out.surfFlags, translatedSurfaceTypes, error))
                    return nullptr;
                modelContents |= out.contents;
                auto &triangles = model->triangles[surfaceIndex];
                triangles.resize(static_cast<size_t>(in.numCollTris));
                for (size_t tri = 0; tri < triangles.size(); ++tri)
                {
                    const T4::XModelCollTri_s &sourceTri = in.collTris[tri];
                    XModelCollTri_s &nativeTri = triangles[tri];
                    if (!std::all_of(std::begin(sourceTri.plane), std::end(sourceTri.plane), [](float v) { return std::isfinite(v); })
                        || !std::all_of(std::begin(sourceTri.svec), std::end(sourceTri.svec), [](float v) { return std::isfinite(v); })
                        || !std::all_of(std::begin(sourceTri.tvec), std::end(sourceTri.tvec), [](float v) { return std::isfinite(v); }))
                    {
                        error = "T4 XModel collision triangle contains nonfinite plane data";
                        return nullptr;
                    }
                    std::copy(sourceTri.plane, sourceTri.plane + 4, nativeTri.plane);
                    std::copy(sourceTri.svec, sourceTri.svec + 4, nativeTri.svec);
                    std::copy(sourceTri.tvec, sourceTri.tvec + 4, nativeTri.tvec);
                }
                out.collTris = triangles.empty() ? nullptr : triangles.data();
            }
            model->model.collSurfs = model->surfaces.empty() ? nullptr : model->surfaces.data();
            model->model.contents = modelContents;
            NativeT4XModel *result = model.get();
            xmodels.push_back(std::move(model));
            xmodelLookup.emplace(sourceModel, result);
            return result;
        }
    };

    std::unique_ptr<NativeT4CollisionStorage> s_persistentNativeCollision;
    bool s_persistentNativeCollisionBound = false;
    bool s_persistentTraceThreadDataInitialized = false;

    class ScopedNativeClipMap
    {
    public:
        bool Install(NativeT4CollisionStorage &storage, std::string &error)
        {
            if (cm.isInUse || cm.numNodes != 0)
            {
                error = "a CoD4 map collision world is already active; the temporary T4 diagnostic will not replace it";
                return false;
            }
            threadInfo_ = reinterpret_cast<TraceThreadInfo *>(Sys_GetValue(3));
            if (!threadInfo_)
            {
                error = "the current thread has no CoD4 collision TraceThreadInfo";
                return false;
            }
            savedMap_ = cm;
            savedThreadInfo_ = *threadInfo_;
            partitionStamps_.assign(static_cast<size_t>(storage.map.partitionCount), 0);
            cm = storage.map;
            threadInfo_->checkcount.global = 0;
            threadInfo_->checkcount.partitions = partitionStamps_.empty() ? nullptr : partitionStamps_.data();
            active_ = true;
            return true;
        }

        ~ScopedNativeClipMap()
        {
            if (active_)
            {
                cm = savedMap_;
                *threadInfo_ = savedThreadInfo_;
            }
        }

    private:
        clipMap_t savedMap_{};
        TraceThreadInfo *threadInfo_ = nullptr;
        TraceThreadInfo savedThreadInfo_{};
        std::vector<int> partitionStamps_;
        bool active_ = false;
    };

    struct LeafContentsOverride
    {
        std::vector<int> saved;
        explicit LeafContentsOverride(bool suppressTerrain, bool suppressBrushes)
        {
            saved.reserve(cm.numLeafs * 2);
            for (uint32_t i = 0; i < cm.numLeafs; ++i)
            {
                saved.push_back(cm.leafs[i].terrainContents);
                saved.push_back(cm.leafs[i].brushContents);
                if (suppressTerrain)
                    cm.leafs[i].terrainContents = 0;
                if (suppressBrushes)
                    cm.leafs[i].brushContents = 0;
            }
        }
        ~LeafContentsOverride()
        {
            for (uint32_t i = 0; i < cm.numLeafs; ++i)
            {
                cm.leafs[i].terrainContents = saved[2 * i];
                cm.leafs[i].brushContents = saved[2 * i + 1];
            }
        }
    };

    void LogNativeTrace(const char *label, const float start[3], const float end[3], const trace_t &trace)
    {
        float hit[3]{};
        for (int axis = 0; axis < 3; ++axis)
            hit[axis] = start[axis] + (end[axis] - start[axis]) * trace.fraction;
        Com_Printf(CON_CHANNEL_SYSTEM,
            "  native CM_BoxTrace %-28s from [%.2f %.2f %.2f] to [%.2f %.2f %.2f] => fraction %.6f, hit [%.2f %.2f %.2f], normal [%.4f %.4f %.4f], contents 0x%08X, surface 0x%08X, material '%s', startsolid %d, allsolid %d, walkable %d\n",
            label, start[0], start[1], start[2], end[0], end[1], end[2], trace.fraction,
            hit[0], hit[1], hit[2], trace.normal[0], trace.normal[1], trace.normal[2],
            static_cast<unsigned int>(trace.contents), static_cast<unsigned int>(trace.surfaceFlags),
            trace.material ? trace.material : "(none)", trace.startsolid, trace.allsolid, trace.walkable);
    }

    void TraceResult(const char *label, const float start[3], const float end[3], const float *mins, const float *maxs, int mask)
    {
        trace_t trace{};
        trace.fraction = 1.0f;
        trace.surfaceFlags = SURF_NONE;
        CM_BoxTrace(&trace, start, end, mins, maxs, 0, mask);
        LogNativeTrace(label, start, end, trace);
    }

    bool TraceHit(const float start[3], const float end[3], const float *mins, const float *maxs, int mask, trace_t *outTrace = nullptr)
    {
        trace_t trace{};
        trace.fraction = 1.0f;
        trace.surfaceFlags = SURF_NONE;
        CM_BoxTrace(&trace, start, end, mins, maxs, 0, mask);
        if (outTrace)
            *outTrace = trace;
        return trace.fraction < 1.0f || trace.startsolid;
    }

    std::vector<std::pair<size_t, const T4OatSpawnPoint *>> PickSpawns(const T4OatMapProviderView &view)
    {
        std::vector<std::pair<size_t, const T4OatSpawnPoint *>> result;
        auto add = [&](size_t index)
        {
            if (index >= view.spawnPoints.size())
                return;
            for (const auto &existing : result)
                if (existing.first == index)
                    return;
            result.emplace_back(index, &view.spawnPoints[index]);
        };
        if (view.hasSelectedSpawnPoint)
            add(view.selectedSpawnIndex);
        for (size_t i = 0; i < view.spawnPoints.size() && result.size() < 12; ++i)
        {
            std::string name = view.spawnPoints[i].className;
            std::transform(name.begin(), name.end(), name.begin(), [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
            if (name == "mp_tdm_spawn" || name == "mp_dm_spawn")
                add(i);
        }
        return result;
    }

    bool IsClear(const trace_t &trace)
    {
        return trace.fraction >= 1.0f && !trace.startsolid;
    }

    void TraceStaticModelResult(const char *modelName, const cStaticModel_s &model, const float start[3], const float end[3], uint32_t &hitCount)
    {
        trace_t trace{};
        trace.fraction = 1.0f;
        trace.surfaceFlags = SURF_NONE;
        CM_TraceStaticModel(const_cast<cStaticModel_s *>(&model), &trace, start, end, MASK_SHOT | MASK_PLAYERSOLID);
        if (trace.fraction < 1.0f)
        {
            const float hit[3] = {
                start[0] + (end[0] - start[0]) * trace.fraction,
                start[1] + (end[1] - start[1]) * trace.fraction,
                start[2] + (end[2] - start[2]) * trace.fraction
            };
            Com_Printf(CON_CHANNEL_SYSTEM,
                "  native CM_TraceStaticModel %-32s from [%.2f %.2f %.2f] to [%.2f %.2f %.2f] => fraction %.6f, hit [%.2f %.2f %.2f], normal [%.4f %.4f %.4f], contents 0x%08X, surface 0x%08X\n",
                modelName ? modelName : "(unnamed)", start[0], start[1], start[2], end[0], end[1], end[2],
                trace.fraction, hit[0], hit[1], hit[2], trace.normal[0], trace.normal[1], trace.normal[2],
                static_cast<unsigned int>(trace.contents), static_cast<unsigned int>(trace.surfaceFlags));
            ++hitCount;
        }
    }

    void RunStaticModelTraceSamples(NativeT4CollisionStorage &storage, uint32_t &hitCount, uint32_t &attemptCount)
    {
        for (const cStaticModel_s &model : storage.staticModels)
        {
            if (!model.xmodel || model.xmodel->numCollSurfs <= 0 || model.xmodel->collLod < 0
                || !(model.xmodel->contents & (MASK_SHOT | MASK_PLAYERSOLID)))
                continue;
            const float center[3] = {
                (model.absmin[0] + model.absmax[0]) * 0.5f,
                (model.absmin[1] + model.absmax[1]) * 0.5f,
                (model.absmin[2] + model.absmax[2]) * 0.5f
            };
            const float half[3] = {
                (model.absmax[0] - model.absmin[0]) * 0.5f,
                (model.absmax[1] - model.absmin[1]) * 0.5f,
                (model.absmax[2] - model.absmin[2]) * 0.5f
            };
            for (int axis = 0; axis < 3 && hitCount < 3; ++axis)
            {
                float start[3] = { center[0], center[1], center[2] };
                float end[3] = { center[0], center[1], center[2] };
                start[axis] += half[axis] + 48.0f;
                end[axis] -= half[axis] + 48.0f;
                ++attemptCount;
                TraceStaticModelResult(model.xmodel->name, model, start, end, hitCount);
            }
            if (hitCount >= 3)
                break;
        }
    }

    bool RunDiagnostics(NativeT4CollisionStorage &storage, const T4OatMapProviderView &view)
    {
        const float playerMins[3] = { -15.0f, -15.0f, 0.0f };
        const float playerMaxs[3] = { 15.0f, 15.0f, 70.0f };
        const float pointMins[3] = { 0.0f, 0.0f, 0.0f };
        const float pointMaxs[3] = { 0.0f, 0.0f, 0.0f };
        const int playerMask = MASK_PLAYERSOLID;
        const auto spawns = PickSpawns(view);
        uint32_t floorHits = 0;
        uint32_t terrainHits = 0;
        uint32_t clearPositions = 0;
        uint32_t clearHeadroom = 0;
        uint32_t validSpawns = 0;
        uint32_t brushWallHits = 0;
        uint32_t openAirHits = 0;
        uint32_t solidPointSamples = 0;
        uint32_t pointContentsNonzero = 0;
        uint32_t testedSurroundings = 0;
        uint32_t blockedSurroundings = 0;
        uint32_t staticHitCount = 0;
        uint32_t staticAttemptCount = 0;
        bool variedFloorHeights = false;
        float firstFloorHeight = 0.0f;
        bool haveFirstFloorHeight = false;

        Com_Printf(CON_CHANNEL_SYSTEM,
            "T4 native collision adapter installed for %s: planes %u, brushes %u, brush sides %u, BSP nodes/leaves %u/%u, leaf-brush nodes/refs %u/%u, terrain verts/triangles %u/%d, partitions %d, AABB nodes %d, submodels %u.\n",
            view.clipMapAssetName.c_str(), storage.map.planeCount, storage.map.numBrushes, storage.map.numBrushSides,
            storage.map.numNodes, storage.map.numLeafs, storage.map.leafbrushNodesCount, storage.map.numLeafBrushes,
            storage.map.vertCount, storage.map.triCount, storage.map.partitionCount, storage.map.aabbTreeCount, storage.map.numSubModels);
        Com_Printf(CON_CHANNEL_SYSTEM,
            "  T4 surface types translated: %u (PLAYER->flesh, TALL_GRASS->foliage); content masks retained with the native IW3 noncolliding/translucent clear mask. Brush winding verts retained in the OAT Zone (%u) but unused by CM plane traces; T4-only nuinds metadata %u is not read by IW3 CM.\n",
            storage.translatedSurfaceTypes, storage.sourceBrushVertexCount, storage.sourceT4IndexMetadataCount);
        Com_Printf(CON_CHANNEL_SYSTEM,
            "  Static models: %u placements, %u placements with converted native collision surfaces, %u without collision data, %u rejected/no supported XModel representation; diagnostic tests use native CM_TraceStaticModel line traces.\n",
            storage.map.numStaticModels, storage.supportedStaticModelPlacements, storage.staticModelsWithoutCollision, storage.staticModelsRejected);
        Com_Printf(CON_CHANNEL_SYSTEM,
            "  Static-model collision registration uses XModel collision-surface bounds transformed to world space: %u placements adjusted (maximum source-bounds delta %.2f units).\n",
            storage.staticModelBoundsAdjusted, storage.maximumStaticModelBoundsDelta);
        Com_Printf(CON_CHANNEL_SYSTEM,
            "  Castle genuine MP spawn candidates tested: %zu (selected spawn index %u). Player hull is the CoD4 MP bounds [-15 -15 0]..[15 15 70].\n",
            spawns.size(), view.hasSelectedSpawnPoint ? view.selectedSpawnIndex : 0);

        for (size_t candidate = 0; candidate < spawns.size(); ++candidate)
        {
            const auto [index, spawn] = spawns[candidate];
            float start[3] = { spawn->origin[0], spawn->origin[1], spawn->origin[2] + 128.0f };
            float end[3] = { spawn->origin[0], spawn->origin[1], spawn->origin[2] - 192.0f };
            trace_t fullFloor{};
            fullFloor.fraction = 1.0f;
            fullFloor.surfaceFlags = SURF_NONE;
            CM_BoxTrace(&fullFloor, start, end, playerMins, playerMaxs, 0, playerMask);
            TraceResult("spawn floor/full-world", start, end, playerMins, playerMaxs, playerMask);
            if (fullFloor.fraction < 1.0f && !fullFloor.startsolid)
                ++floorHits;

            trace_t terrainFloor{};
            {
                LeafContentsOverride terrainOnly(false, true);
                terrainFloor.fraction = 1.0f;
                terrainFloor.surfaceFlags = SURF_NONE;
                CM_BoxTrace(&terrainFloor, start, end, playerMins, playerMaxs, 0, playerMask);
            }
            LogNativeTrace("spawn floor/terrain-only", start, end, terrainFloor);
            if (terrainFloor.fraction < 1.0f && !terrainFloor.startsolid)
            {
                ++terrainHits;
                const float floorZ = start[2] + (end[2] - start[2]) * terrainFloor.fraction;
                if (!haveFirstFloorHeight)
                {
                    firstFloorHeight = floorZ;
                    haveFirstFloorHeight = true;
                }
                else if (std::fabs(floorZ - firstFloorHeight) >= 32.0f)
                {
                    variedFloorHeights = true;
                }
            }

            trace_t position{};
            position.fraction = 1.0f;
            position.surfaceFlags = SURF_NONE;
            CM_BoxTrace(&position, spawn->origin, spawn->origin, playerMins, playerMaxs, 0, playerMask);
            if (!position.startsolid && !position.allsolid)
                ++clearPositions;
            Com_Printf(CON_CHANNEL_SYSTEM,
                "  spawn[%zu] %s at [%.2f %.2f %.2f], angles [%.2f %.2f %.2f]: standing-space %s (startsolid %d), point contents 0x%08X.\n",
                index, spawn->className.c_str(), spawn->origin[0], spawn->origin[1], spawn->origin[2],
                spawn->angles[0], spawn->angles[1], spawn->angles[2],
                position.startsolid ? "blocked" : "clear", position.startsolid,
                static_cast<unsigned int>(CM_PointContents(spawn->origin, 0)));
            if (CM_PointContents(spawn->origin, 0) != 0)
                ++pointContentsNonzero;

            float headEnd[3] = { spawn->origin[0], spawn->origin[1], spawn->origin[2] + 16.0f };
            trace_t headroom{};
            headroom.fraction = 1.0f;
            headroom.surfaceFlags = SURF_NONE;
            CM_BoxTrace(&headroom, spawn->origin, headEnd, playerMins, playerMaxs, 0, playerMask);
            const bool headroomClear = IsClear(headroom);
            if (headroomClear)
                ++clearHeadroom;

            bool surroundingsClear = true;
            constexpr float dirs[4][2] = { { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 } };
            for (int direction = 0; direction < 4; ++direction)
            {
                float neighbor[3] = {
                    spawn->origin[0] + dirs[direction][0] * 32.0f,
                    spawn->origin[1] + dirs[direction][1] * 32.0f,
                    spawn->origin[2]
                };
                trace_t obstacle{};
                obstacle.fraction = 1.0f;
                obstacle.surfaceFlags = SURF_NONE;
                CM_BoxTrace(&obstacle, spawn->origin, neighbor, playerMins, playerMaxs, 0, playerMask);
                TraceResult("spawn surrounding sweep", spawn->origin, neighbor, playerMins, playerMaxs, playerMask);
                ++testedSurroundings;
                if (!IsClear(obstacle))
                {
                    surroundingsClear = false;
                    ++blockedSurroundings;
                }
            }
            if (fullFloor.fraction < 1.0f && !fullFloor.startsolid && !position.startsolid && headroomClear)
                ++validSpawns;
            Com_Printf(CON_CHANNEL_SYSTEM, "  spawn[%zu] headroom %s; four 32-unit surrounding player sweeps %s.\n",
                index, headroomClear ? "clear" : "blocked", surroundingsClear ? "clear" : "obstructed");
        }

        // CoD4 CM_PointContents represents brush volumes; terrain is queried by native CM_Trace.
        for (size_t i = 0; i < storage.brushes.size() && solidPointSamples < 3; ++i)
        {
            const cbrush_t &brush = storage.brushes[i];
            if (!(brush.contents & MASK_PLAYERSOLID))
                continue;
            float center[3] = {
                (brush.mins[0] + brush.maxs[0]) * 0.5f,
                (brush.mins[1] + brush.maxs[1]) * 0.5f,
                (brush.mins[2] + brush.maxs[2]) * 0.5f
            };
            const int contents = CM_PointContents(center, 0);
            if (contents)
            {
                ++solidPointSamples;
                Com_Printf(CON_CHANNEL_SYSTEM,
                    "  native CM_PointContents brush-center[%zu] [%.2f %.2f %.2f] => 0x%08X (brush 0x%08X).\n",
                    i, center[0], center[1], center[2], static_cast<unsigned int>(contents), static_cast<unsigned int>(brush.contents));
            }
        }

        // Look for architectural hits using the original spawn rotations and nearby cardinal directions.
        for (size_t candidate = 0; candidate < spawns.size() && brushWallHits < 3; ++candidate)
        {
            const auto [index, spawn] = spawns[candidate];
            const float bodyStart[3] = { spawn->origin[0], spawn->origin[1], spawn->origin[2] + 36.0f };
            const float yaw = spawn->angles[1] * 0.01745329251994329577f;
            const float dirs[5][2] = {
                { std::cos(yaw), std::sin(yaw) },
                { -std::cos(yaw), -std::sin(yaw) },
                { -std::sin(yaw), std::cos(yaw) },
                { std::sin(yaw), -std::cos(yaw) },
                { 1.0f, 0.0f }
            };
            for (int direction = 0; direction < 5 && brushWallHits < 3; ++direction)
            {
                float wallEnd[3] = { bodyStart[0] + dirs[direction][0] * 256.0f,
                    bodyStart[1] + dirs[direction][1] * 256.0f, bodyStart[2] };
                trace_t wall{};
                {
                    LeafContentsOverride brushOnly(true, false);
                    wall.fraction = 1.0f;
                    wall.surfaceFlags = SURF_NONE;
                    CM_BoxTrace(&wall, bodyStart, wallEnd, pointMins, pointMaxs, 0, MASK_SHOT | MASK_PLAYERSOLID);
                }
                if (wall.fraction < 1.0f)
                {
                    LogNativeTrace("architectural brush wall", bodyStart, wallEnd, wall);
                    ++brushWallHits;
                    const float hit[3] = {
                        bodyStart[0] + (wallEnd[0] - bodyStart[0]) * wall.fraction - wall.normal[0] * 2.0f,
                        bodyStart[1] + (wallEnd[1] - bodyStart[1]) * wall.fraction - wall.normal[1] * 2.0f,
                        bodyStart[2] + (wallEnd[2] - bodyStart[2]) * wall.fraction - wall.normal[2] * 2.0f
                    };
                    const int insideContents = CM_PointContents(hit, 0);
                    Com_Printf(CON_CHANNEL_SYSTEM,
                        "  wall[%u] interior point [%.2f %.2f %.2f] via native CM_PointContents => 0x%08X.\n",
                        brushWallHits, hit[0], hit[1], hit[2], static_cast<unsigned int>(insideContents));
                }
            }
        }

        if (!spawns.empty())
        {
            const T4OatSpawnPoint &spawn = *spawns.front().second;
            float openStart[3] = { spawn.origin[0], spawn.origin[1], spawn.origin[2] + 192.0f };
            float openEnd[3] = { spawn.origin[0], spawn.origin[1], spawn.origin[2] + 320.0f };
            trace_t open{};
            open.fraction = 1.0f;
            open.surfaceFlags = SURF_NONE;
            CM_BoxTrace(&open, openStart, openEnd, pointMins, pointMaxs, 0, MASK_SHOT | MASK_PLAYERSOLID);
            TraceResult("open-air bullet ray", openStart, openEnd, pointMins, pointMaxs, MASK_SHOT | MASK_PLAYERSOLID);
            if (IsClear(open))
                ++openAirHits;
            float groundStart[3] = { spawn.origin[0], spawn.origin[1], spawn.origin[2] + 320.0f };
            float groundEnd[3] = { spawn.origin[0], spawn.origin[1], spawn.origin[2] - 128.0f };
            TraceResult("bullet-style ground ray", groundStart, groundEnd, pointMins, pointMaxs, MASK_SHOT | MASK_PLAYERSOLID);
        }

        RunStaticModelTraceSamples(storage, staticHitCount, staticAttemptCount);
        Com_Printf(CON_CHANNEL_SYSTEM,
            "T4 native CM results: full-world floor hits %u/%zu; terrain-only hits %u/%zu; player standing clear %u/%zu; headroom clear %u/%zu; valid original spawns %u/%zu; brush wall hits %u; open-air clear rays %u; point contents nonzero spawn samples %u; solid brush-center queries %u; surrounding checks blocked %u/%u; static model line hits %u/%u; floor heights varied >=32 units %s.\n",
            floorHits, spawns.size(), terrainHits, spawns.size(), clearPositions, spawns.size(), clearHeadroom, spawns.size(),
            validSpawns, spawns.size(), brushWallHits, openAirHits, pointContentsNonzero, solidPointSamples,
            blockedSurroundings, testedSurroundings, staticHitCount, staticAttemptCount, variedFloorHeights ? "yes" : "no");
        Com_Printf(CON_CHANNEL_SYSTEM,
            "T4 native CM scope is being removed now; original CoD4 cm and current TraceThreadInfo are restored. Terrain point contents remain brush-only as in native CM_PointContents.\n");

        return !spawns.empty() && floorHits > 0 && terrainHits > 0 && clearPositions > 0 && clearHeadroom > 0
            && validSpawns > 0 && brushWallHits > 0 && openAirHits > 0 && solidPointSamples > 0
            && staticHitCount > 0;
    }
}

bool DB_T4OatRunNativeCollisionTests(std::string &error)
{
    Com_Printf(CON_CHANNEL_SYSTEM, "T4 native CM test: starting explicit T4-to-IW3 conversion.\n");
    const T4OatMapProviderView *view = DB_T4OatGetMapProviderView();
    if (!view || !view->clipMap)
    {
        error = "the retained T4 Zone has no clipMap_t for the requested map";
        return false;
    }
    try
    {
        NativeT4CollisionStorage storage;
        if (!storage.Build(*view->clipMap, error))
            return false;
        ScopedNativeClipMap installed;
        if (!installed.Install(storage, error))
            return false;
        return RunDiagnostics(storage, *view);
    }
    catch (const std::exception &exception)
    {
        error = std::string("T4 native collision conversion failed: ") + exception.what();
        return false;
    }
    catch (...)
    {
        error = "T4 native collision conversion failed with an unknown exception";
        return false;
    }
}

bool DB_T4OatInstallNativeCollision(std::string &error)
{
    error.clear();
    if (!DB_IsT4WorldSession())
    {
        error = "no T4 world map session is selected";
        return false;
    }
    if (s_persistentNativeCollisionBound && cm.numNodes && cm.staticModelList)
        return true;

    const T4OatMapProviderView *view = DB_T4OatGetMapProviderView();
    if (!view || !view->clipMap)
    {
        error = "the selected T4 world has no retained clipMap asset";
        return false;
    }
    try
    {
        if (!s_persistentNativeCollision)
        {
            const auto conversionStart = std::chrono::steady_clock::now();
            auto candidate = std::make_unique<NativeT4CollisionStorage>();
            if (!candidate->Build(*view->clipMap, error))
                return false;
            const double conversionMilliseconds = std::chrono::duration<double, std::milli>(
                std::chrono::steady_clock::now() - conversionStart).count();
            candidate->name = view->clipMapAssetName.empty() ? "T4 in-memory collision adapter" : view->clipMapAssetName;
            candidate->map.name = candidate->name.c_str();
            Com_Printf(CON_CHANNEL_SYSTEM,
                "T4 persistent collision ready in %.2f ms: %u static placements, %u native collision models, %u placements without collision, %u bounds adjusted (max %.2f units).\n",
                conversionMilliseconds,
                candidate->map.numStaticModels, candidate->supportedStaticModelPlacements,
                candidate->staticModelsWithoutCollision, candidate->staticModelBoundsAdjusted,
                candidate->maximumStaticModelBoundsDelta);
            s_persistentNativeCollision = std::move(candidate);
        }

        cm = s_persistentNativeCollision->map;
        cm.name = s_persistentNativeCollision->name.c_str();
        cm.isInUse = 0;
        for (cStaticModel_s &model : s_persistentNativeCollision->staticModels)
            model.writable.nextModelInWorldSector = 0;
        s_persistentNativeCollisionBound = true;
        Com_Printf(CON_CHANNEL_SYSTEM,
            "T4 persistent collision bound to native IW3 clipMap %s; MapEnts uses an owned IW3-compatible view of the original T4 entity string.\n",
            cm.name ? cm.name : "(unnamed)");
        return true;
    }
    catch (const std::exception &exception)
    {
        error = std::string("persistent T4 collision conversion failed: ") + exception.what();
        return false;
    }
    catch (...)
    {
        error = "persistent T4 collision conversion failed with an unknown exception";
        return false;
    }
}

bool DB_T4OatNativeCollisionIsBound()
{
    return s_persistentNativeCollisionBound;
}

bool DB_T4OatOwnsNativeClipMap(const clipMap_t *clipMap)
{
    return s_persistentNativeCollisionBound && clipMap == &cm;
}

bool DB_T4OatNativeCollisionThreadDataInitialized()
{
    return s_persistentTraceThreadDataInitialized;
}

void DB_T4OatMarkNativeCollisionThreadDataInitialized()
{
    s_persistentTraceThreadDataInitialized = true;
}

void DB_T4OatNotifyNativeClipMapShutdown()
{
    s_persistentNativeCollisionBound = false;
    s_persistentTraceThreadDataInitialized = false;
}

void DB_T4OatReleaseNativeCollision()
{
    if (s_persistentNativeCollisionBound || cm.isInUse)
    {
        Com_PrintWarning(CON_CHANNEL_SYSTEM,
            "T4 collision owner retained because the native clipMap is still bound or marked in use.\n");
        return;
    }
    s_persistentNativeCollision.reset();
}

bool DB_T4OatVerifyLinkedWorld(std::string &error)
{
    error.clear();
    if (!s_persistentNativeCollisionBound || !cm.isInUse || !cm.staticModelList)
    {
        error = "the persistent T4 collision world is not active for linked-world verification";
        return false;
    }

    const float point[3] = { 0.0f, 0.0f, 0.0f };
    const int mask = MASK_PLAYERSOLID | MASK_SHOT;
    IgnoreEntParams ignore{};
    ignore.baseEntity = ENTITYNUM_NONE;
    ignore.parentEntity = -1;
    ignore.ignoreSelf = 1;
    ignore.ignoreParent = 0;
    ignore.ignoreSiblings = 0;
    ignore.ignoreChildren = 0;

    uint32_t attempts = 0;
    for (const cStaticModel_s &model : s_persistentNativeCollision->staticModels)
    {
        if (!model.xmodel || !model.xmodel->numCollSurfs || !(XModelGetContents(model.xmodel) & mask))
            continue;
        const float center[3] = {
            (model.absmin[0] + model.absmax[0]) * 0.5f,
            (model.absmin[1] + model.absmax[1]) * 0.5f,
            (model.absmin[2] + model.absmax[2]) * 0.5f,
        };
        const float half[3] = {
            (model.absmax[0] - model.absmin[0]) * 0.5f,
            (model.absmax[1] - model.absmin[1]) * 0.5f,
            (model.absmax[2] - model.absmin[2]) * 0.5f,
        };
        for (int axis = 0; axis < 3; ++axis)
        {
            float start[3] = { center[0], center[1], center[2] };
            float end[3] = { center[0], center[1], center[2] };
            start[axis] += half[axis] + 48.0f;
            end[axis] -= half[axis] + 48.0f;
            trace_t modelTrace{};
            modelTrace.fraction = 1.0f;
            modelTrace.surfaceFlags = SURF_NONE;
            CM_TraceStaticModel(const_cast<cStaticModel_s *>(&model), &modelTrace, start, end, mask);
            if (modelTrace.fraction >= 1.0f)
                continue;

            trace_t worldTrace{};
            worldTrace.fraction = 1.0f;
            worldTrace.surfaceFlags = SURF_NONE;
            SV_Trace(&worldTrace, start, point, point, end, &ignore, mask, 0, nullptr, 1);
            ++attempts;
            if (worldTrace.fraction < 1.0f
                && std::fabs(worldTrace.fraction - modelTrace.fraction) < 0.002f)
            {
                Com_Printf(CON_CHANNEL_SYSTEM,
                    "T4 live combined collision verified through SV_Trace: XModel %s, fraction %.6f, world hit id %u, bounds source adjusted=%s.\n",
                    model.xmodel->name ? model.xmodel->name : "(unnamed)", worldTrace.fraction,
                    worldTrace.hitId, "collision-derived");
                return true;
            }
            if (attempts >= 128)
                break;
        }
        if (attempts >= 128)
            break;
    }

    error = "native full-world SV_Trace did not reproduce a converted static-model hit in the bounded placement sample";
    Com_PrintWarning(CON_CHANNEL_SYSTEM, "T4 live combined collision verification incomplete after %u model rays.\n", attempts);
    return false;
}

void DB_T4OatCheckCoopSpawnCollision()
{
    const T4OatMapProviderView *view = DB_T4OatGetMapProviderView();
    if (!view || !s_persistentNativeCollisionBound || !cm.isInUse)
        return;
    constexpr float mins[3] = { -15.0f, -15.0f, 0.0f };
    constexpr float maxs[3] = { 15.0f, 15.0f, 70.0f };
    unsigned int tested = 0;
    for (const T4OatSpawnPoint &spawn : view->spawnPoints)
    {
        // The provider only includes script_struct entries with the original
        // initial_spawn_points target name, in addition to MP spawn classes.
        if (I_stricmp(spawn.className.c_str(), "script_struct"))
            continue;
        trace_t standing{};
        standing.fraction = 1.0f;
        CM_BoxTrace(&standing, spawn.origin, spawn.origin, mins, maxs, 0, MASK_PLAYERSOLID);
        const float start[3] = { spawn.origin[0], spawn.origin[1], spawn.origin[2] + 4.0f };
        const float end[3] = { spawn.origin[0], spawn.origin[1], spawn.origin[2] - 128.0f };
        trace_t floor{};
        floor.fraction = 1.0f;
        CM_BoxTrace(&floor, start, end, mins, maxs, 0, MASK_PLAYERSOLID);
        Com_Printf(CON_CHANNEL_SYSTEM,
            "T4 co-op original spawn %u (entity %zu) origin [%.2f %.2f %.2f]: standing startsolid=%d allsolid=%d, floor fraction=%.4f startsolid=%d normalZ=%.3f. World clipmap only; player and static-model collision are not verified.\n",
            tested, spawn.sourceEntityIndex, spawn.origin[0], spawn.origin[1], spawn.origin[2],
            standing.startsolid, standing.allsolid, floor.fraction, floor.startsolid, floor.normal[2]);
        ++tested;
    }
    Com_Printf(CON_CHANNEL_SYSTEM, "T4 co-op original spawn collision checks: %u structures tested.\n", tested);
}

bool DB_T4OatSelectAndInstallIW3GameplaySpawn(std::string &error)
{
    error.clear();
    if (!s_persistentNativeCollisionBound || !cm.isInUse || !cm.staticModelList)
    {
        error = "the persistent T4 collision world must be active and linked before selecting an IW3 spawn";
        return false;
    }
    const T4OatMapProviderView *view = DB_T4OatGetMapProviderView();
    if (!view || view->spawnPoints.empty())
    {
        error = "the original T4 MapEnts has no parsed multiplayer spawn points";
        return false;
    }

    constexpr float playerMins[3] = { -15.0f, -15.0f, 0.0f };
    constexpr float playerMaxs[3] = { 15.0f, 15.0f, 70.0f };
    constexpr int playerMask = MASK_PLAYERSOLID;
    const T4OatSpawnPoint *selectedDmSpawn = nullptr;
    const T4OatSpawnPoint *selectedIntermissionSpawn = nullptr;
    std::vector<T4OatSpawnPoint> validatedTdmSpawns;
    size_t selectedDmIndex = 0;
    size_t selectedIntermissionIndex = 0;
    size_t testedTdm = 0;
    size_t testedDm = 0;
    size_t testedIntermission = 0;
    std::unordered_map<std::string, size_t> validatedTdmSpawnTeams;
    trace_t dmFloor{};
    trace_t intermissionFloor{};
    enum class SpawnRejectReason
    {
        None,
        FloorNoHit,
        FloorStartSolid,
        StandingStartSolid,
        StandingAllSolid,
        HeadroomBlocked,
        HeadroomStartSolid,
        HeadroomAllSolid,
    };
    struct SpawnTraceSet
    {
        trace_t floor{};
        trace_t standing{};
        trace_t headroom{};
        SpawnRejectReason reason = SpawnRejectReason::None;
    };
    auto isValidatedSpawn = [&](const T4OatSpawnPoint &spawn, SpawnTraceSet &traceSet)
    {
        trace_t &floor = traceSet.floor;
        const float floorStart[3] = { spawn.origin[0], spawn.origin[1], spawn.origin[2] + 128.0f };
        const float floorEnd[3] = { spawn.origin[0], spawn.origin[1], spawn.origin[2] - 192.0f };
        floor = {};
        floor.fraction = 1.0f;
        floor.surfaceFlags = SURF_NONE;
        CM_BoxTrace(&floor, floorStart, floorEnd, playerMins, playerMaxs, 0, playerMask);
        if (floor.startsolid)
        {
            traceSet.reason = SpawnRejectReason::FloorStartSolid;
            return false;
        }
        if (floor.fraction >= 1.0f)
        {
            traceSet.reason = SpawnRejectReason::FloorNoHit;
            return false;
        }

        trace_t &standing = traceSet.standing;
        standing.fraction = 1.0f;
        standing.surfaceFlags = SURF_NONE;
        CM_BoxTrace(&standing, spawn.origin, spawn.origin, playerMins, playerMaxs, 0, playerMask);
        if (standing.startsolid)
        {
            traceSet.reason = SpawnRejectReason::StandingStartSolid;
            return false;
        }
        if (standing.allsolid)
        {
            traceSet.reason = SpawnRejectReason::StandingAllSolid;
            return false;
        }

        const float headEnd[3] = { spawn.origin[0], spawn.origin[1], spawn.origin[2] + 16.0f };
        trace_t &headroom = traceSet.headroom;
        headroom.fraction = 1.0f;
        headroom.surfaceFlags = SURF_NONE;
        CM_BoxTrace(&headroom, spawn.origin, headEnd, playerMins, playerMaxs, 0, playerMask);
        if (headroom.startsolid)
        {
            traceSet.reason = SpawnRejectReason::HeadroomStartSolid;
            return false;
        }
        if (headroom.allsolid)
        {
            traceSet.reason = SpawnRejectReason::HeadroomAllSolid;
            return false;
        }
        if (headroom.fraction < 1.0f)
        {
            traceSet.reason = SpawnRejectReason::HeadroomBlocked;
            return false;
        }
        return true;
    };

    auto reasonName = [](SpawnRejectReason reason)
    {
        switch (reason)
        {
        case SpawnRejectReason::FloorNoHit: return "floor-no-hit";
        case SpawnRejectReason::FloorStartSolid: return "floor-startsolid";
        case SpawnRejectReason::StandingStartSolid: return "standing-startsolid";
        case SpawnRejectReason::StandingAllSolid: return "standing-allsolid";
        case SpawnRejectReason::HeadroomBlocked: return "headroom-blocked";
        case SpawnRejectReason::HeadroomStartSolid: return "headroom-startsolid";
        case SpawnRejectReason::HeadroomAllSolid: return "headroom-allsolid";
        default: return "none";
        }
    };
    std::unordered_map<std::string, size_t> rejectedTdmReasons;
    size_t tdmOrdinal = 0;

    for (size_t index = 0; index < view->spawnPoints.size(); ++index)
    {
        const T4OatSpawnPoint &spawn = view->spawnPoints[index];
        std::string className = spawn.className;
        std::transform(className.begin(), className.end(), className.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        if (className == "mp_tdm_spawn")
        {
            ++testedTdm;
            SpawnTraceSet traces{};
            if (isValidatedSpawn(spawn, traces))
            {
                validatedTdmSpawns.push_back(spawn);
                ++validatedTdmSpawnTeams[spawn.team.empty() ? "(unset)" : spawn.team];
            }
            else
            {
                const char *reason = reasonName(traces.reason);
                ++rejectedTdmReasons[reason];
                const float floorZ = traces.floor.fraction < 1.0f
                    ? spawn.origin[2] + 128.0f - traces.floor.fraction * 320.0f
                    : 0.0f;
                Com_Printf(CON_CHANNEL_SERVER,
                    "T4 CoD4 TDM spawn rejected: original MapEnts entity %zu, TDM point %zu, reason=%s, source origin [%.3f %.3f %.3f]; floor fraction %.6f hitZ %.3f normalZ %.4f startsolid %d allsolid %d; standing startsolid %d allsolid %d; headroom fraction %.6f startsolid %d allsolid %d.\n",
                    spawn.sourceEntityIndex, tdmOrdinal, reason,
                    spawn.origin[0], spawn.origin[1], spawn.origin[2],
                    traces.floor.fraction, floorZ, traces.floor.normal[2], traces.floor.startsolid, traces.floor.allsolid,
                    traces.standing.startsolid, traces.standing.allsolid,
                    traces.headroom.fraction, traces.headroom.startsolid, traces.headroom.allsolid);
            }
            ++tdmOrdinal;
        }
        else if (className == "mp_dm_spawn" && !selectedDmSpawn)
        {
            ++testedDm;
            SpawnTraceSet traces{};
            if (isValidatedSpawn(spawn, traces))
            {
                dmFloor = traces.floor;
                selectedDmSpawn = &spawn;
                selectedDmIndex = index;
            }
        }
        else if (className == "mp_global_intermission" && !selectedIntermissionSpawn)
        {
            ++testedIntermission;
            SpawnTraceSet traces{};
            if (isValidatedSpawn(spawn, traces))
            {
                intermissionFloor = traces.floor;
                selectedIntermissionSpawn = &spawn;
                selectedIntermissionIndex = index;
            }
        }
    }

    if (!selectedDmSpawn || !selectedIntermissionSpawn || validatedTdmSpawns.size() < 2)
    {
        error = "Castle needs original FFA and intermission spawns plus at least two original mp_tdm_spawn entities that pass full-world floor, standing-space, and headroom traces";
        Com_PrintError(CON_CHANNEL_SERVER,
            "T4 CoD4 team-deathmatch spawn selection failed: validated FFA %s, spectator/intermission %s, and %zu team spawns; tested %zu/%zu/%zu candidates.\n",
            selectedDmSpawn ? "yes" : "no", selectedIntermissionSpawn ? "yes" : "no",
            validatedTdmSpawns.size(), testedDm, testedIntermission, testedTdm);
        return false;
    }
    if (!s_persistentNativeCollision->InstallIW3GameplaySpawns(*selectedDmSpawn, *selectedIntermissionSpawn, validatedTdmSpawns, error))
        return false;

    auto logSelected = [](const char *role, size_t index, const T4OatSpawnPoint &spawn, const trace_t &floor, size_t tested)
    {
        const float floorStartZ = spawn.origin[2] + 128.0f;
        const float floorEndZ = spawn.origin[2] - 192.0f;
        const float floorZ = floorStartZ + (floorEndZ - floorStartZ) * floor.fraction;
        Com_Printf(CON_CHANNEL_SERVER,
            "T4 CoD4 %s spawn selected after native full-world validation: original spawn[%zu] %s at [%.2f %.2f %.2f], angles [%.2f %.2f %.2f], floor Z %.2f normal [%.4f %.4f %.4f]; tested %zu candidates.\n",
            role, index, spawn.className.c_str(), spawn.origin[0], spawn.origin[1], spawn.origin[2],
            spawn.angles[0], spawn.angles[1], spawn.angles[2], floorZ,
            floor.normal[0], floor.normal[1], floor.normal[2], tested);
    };
    logSelected("FFA fallback", selectedDmIndex, *selectedDmSpawn, dmFloor, testedDm);
    logSelected("spectator/intermission", selectedIntermissionIndex, *selectedIntermissionSpawn, intermissionFloor, testedIntermission);
    Com_Printf(CON_CHANNEL_SERVER,
        "T4 CoD4 team-deathmatch spawns installed: %zu/%zu original Castle mp_tdm_spawn entities passed native full-world floor, standing-space, and headroom validation.\n",
        validatedTdmSpawns.size(), testedTdm);
    for (const auto &reasonCount : rejectedTdmReasons)
        Com_Printf(CON_CHANNEL_SERVER, "T4 CoD4 TDM spawn rejection totals: reason=%s count=%zu.\n",
            reasonCount.first.c_str(), reasonCount.second);
    for (const auto &teamCount : validatedTdmSpawnTeams)
        Com_Printf(CON_CHANNEL_SERVER, "T4 CoD4 original Castle TDM team field '%s': %zu collision-validated spawns.\n",
            teamCount.first.c_str(), teamCount.second);
    return true;
}
