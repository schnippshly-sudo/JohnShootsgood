#define XBlock IW4OatZoneBlock
#include "Game/IW4MS/IW4MS.h"
#undef XBlock

#include "db_iw4_collision.h"
#include "db_t4_oat_adapter.h"

#include <database/database.h>
#include <qcommon/qcommon.h>
#include <universal/surfaceflags.h>
#include <xanim/xanim.h>

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <memory>
#include <string>
#include <utility>
#include <unordered_map>
#include <vector>

namespace
{
    constexpr size_t kMaxCollisionElements = 4'000'000;
    constexpr size_t kCapsuleClipHandle = 4095;
    constexpr int kContentsClearMask = static_cast<int>(0xDFFFFFFBu);

    template <typename T>
    bool HasArray(const T *data, size_t count) { return !count || data; }

    template <typename T>
    bool SourceIndex(const T *base, size_t count, const T *value, size_t &index, bool allowEnd = false)
    {
        if (!base || !value) return false;
        const uintptr_t begin = reinterpret_cast<uintptr_t>(base);
        const uintptr_t ptr = reinterpret_cast<uintptr_t>(value);
        if (count > (UINTPTR_MAX - begin) / sizeof(T)) return false;
        const uintptr_t end = begin + count * sizeof(T);
        if (ptr < begin || ptr > end || (!allowEnd && ptr == end)) return false;
        const uintptr_t offset = ptr - begin;
        if (offset % sizeof(T)) return false;
        index = static_cast<size_t>(offset / sizeof(T));
        return allowEnd || index < count;
    }

    template <typename T>
    bool SourceSpan(const T *base, size_t count, const T *value, size_t span, size_t &index)
    {
        if (!span)
        {
            if (!value) { index = 0; return true; }
            return SourceIndex(base, count, value, index, true);
        }
        return SourceIndex(base, count, value, index) && span <= count - index;
    }

    struct NativeIW4Collision
    {
        struct StaticCollisionModel
        {
            XModel model{};
            std::string name;
            std::vector<XModelCollSurf_s> surfaces;
            std::vector<std::vector<XModelCollTri_s>> triangles;
        };

        std::unordered_map<const IW4MS::XModel *, StaticCollisionModel> staticCollisionModels;
        std::vector<cStaticModel_s> staticModels;
        clipMap_t map{};
        std::string name;
        std::string entityName;
        std::string entityText;
        MapEnts mapEnts{};
        cbrush_t boxBrush{};
        std::vector<cplane_s> planes;
        std::vector<dmaterial_t> materials;
        std::vector<cbrushside_t> sides;
        std::vector<uint8_t> edges;
        std::vector<cNode_t> nodes;
        std::vector<cLeaf_t> leaves;
        std::vector<cLeafBrushNode_s> leafNodes;
        std::vector<uint16_t> leafBrushes;
        std::vector<uint32_t> leafSurfaces;
        std::vector<float> verts;
        std::vector<uint16_t> triIndices;
        std::vector<uint8_t> triWalkable;
        std::vector<CollisionBorder> borders;
        std::vector<CollisionPartition> partitions;
        std::vector<CollisionAabbTree> aabbTrees;
        std::vector<cmodel_t> models;
        std::vector<cbrush_t> brushes;
        size_t firstTriggerModel = 0;
        std::vector<cplane_s> triggerPlanes;
        std::vector<cbrushside_t> triggerSides;
        std::vector<uint16_t> triggerBrushIndices;
        std::vector<uint8_t> visibility;

        bool Build(const IW4MS::clipMap_t &src, const IW4OatMapView &view, std::string &error)
        {
            auto bounded = [&](uint64_t count, const char *label)
            {
                if (count > kMaxCollisionElements)
                {
                    error = std::string("IW4 clipMap ") + label + " count exceeds the safety limit";
                    return false;
                }
                return true;
            };
            if (src.planeCount <= 0 || src.numMaterials == 0 || src.numNodes == 0 || src.numLeafs == 0
                || src.leafbrushNodesCount == 0 || src.numSubModels == 0 || src.numBrushes > 65535
                || src.triCount < 0 || src.borderCount < 0 || src.partitionCount < 0 || src.aabbTreeCount < 0
                || !bounded(src.planeCount, "plane") || !bounded(src.numMaterials, "material")
                || !bounded(src.numBrushSides, "brush side") || !bounded(src.numBrushEdges, "brush edge")
                || !bounded(src.numNodes, "node") || !bounded(src.numLeafs, "leaf")
                || !bounded(src.leafbrushNodesCount, "leaf-brush node") || !bounded(src.numLeafBrushes, "leaf brush")
                || !bounded(src.vertCount, "terrain vertex") || !bounded(src.triCount, "terrain triangle")
                || !bounded(src.borderCount, "terrain border") || !bounded(src.partitionCount, "terrain partition")
                || !bounded(src.aabbTreeCount, "terrain tree") || !bounded(src.numSubModels, "submodel")
                || !bounded(src.numBrushes, "brush") || !bounded(src.numStaticModels, "static model"))
            {
                if (error.empty()) error = "IW4 clipMap has a missing or invalid required count";
                return false;
            }
            if (!HasArray(src.planes, src.planeCount) || !HasArray(src.materials, src.numMaterials)
                || !HasArray(src.brushsides, src.numBrushSides) || !HasArray(src.brushEdges, src.numBrushEdges)
                || !HasArray(src.nodes, src.numNodes) || !HasArray(src.leafs, src.numLeafs)
                || !HasArray(src.leafbrushNodes, src.leafbrushNodesCount) || !HasArray(src.leafbrushes, src.numLeafBrushes)
                || !HasArray(src.leafsurfaces, src.numLeafSurfaces) || !HasArray(src.verts, src.vertCount)
                || !HasArray(src.triIndices, static_cast<size_t>(src.triCount) * 3)
                || !HasArray(src.triEdgeIsWalkable, (static_cast<size_t>(src.triCount) * 3 + 31) / 32 * 4)
                || !HasArray(src.borders, src.borderCount) || !HasArray(src.partitions, src.partitionCount)
                || !HasArray(src.aabbTrees, src.aabbTreeCount) || !HasArray(src.cmodels, src.numSubModels)
                || !HasArray(src.brushes, src.numBrushes) || !HasArray(src.brushBounds, src.numBrushes)
                || !HasArray(src.brushContents, src.numBrushes) || !HasArray(src.smodelNodes, src.smodelNodeCount))
            {
                error = "IW4 clipMap has a null array for a nonzero declared count";
                return false;
            }
            const bool campaign = DB_IsIW4CampaignSession();
            const std::string &sourceEntityText = campaign ? view.iw4CampaignEntityText : view.iw3TdmEntityText;
            if (sourceEntityText.empty() || sourceEntityText.size() > 64 * 1024 * 1024)
            {
                error = campaign ? "IW4 MapEnts has no bounded campaign entity string"
                    : "IW4 MapEnts has no bounded CoD4 TDM compatibility entity string";
                return false;
            }
            name = src.name ? src.name : view.clipMapAssetName;
            entityName = view.mapEnts && view.mapEnts->name ? view.mapEnts->name : name;
            entityText = sourceEntityText;
            if (entityText.back() != '\0') entityText.push_back('\0');
            mapEnts.name = entityName.c_str();
            mapEnts.entityString = entityText.data();
            mapEnts.numEntityChars = static_cast<int>(entityText.size());

            planes.resize(src.planeCount);
            materials.resize(src.numMaterials);
            sides.resize(src.numBrushSides);
            edges.resize(src.numBrushEdges);
            nodes.resize(src.numNodes);
            leaves.resize(src.numLeafs);
            leafNodes.resize(src.leafbrushNodesCount);
            if (src.numLeafBrushes) leafBrushes.assign(src.leafbrushes, src.leafbrushes + src.numLeafBrushes);
            if (src.numLeafSurfaces)
                leafSurfaces.assign(src.leafsurfaces, src.leafsurfaces + src.numLeafSurfaces);
            verts.resize(static_cast<size_t>(src.vertCount) * 3);
            if (src.triCount)
                triIndices.assign(src.triIndices, src.triIndices + static_cast<size_t>(src.triCount) * 3);
            triWalkable.resize((static_cast<size_t>(src.triCount) * 3 + 31) / 32 * 4);
            borders.resize(src.borderCount);
            partitions.resize(src.partitionCount);
            aabbTrees.resize(src.aabbTreeCount);
            models.resize(src.numSubModels);
            brushes.resize(src.numBrushes);

            for (size_t i = 0; i < planes.size(); ++i)
            {
                const auto &in = src.planes[i];
                if (!std::isfinite(in.normal[0]) || !std::isfinite(in.normal[1]) || !std::isfinite(in.normal[2])
                    || !std::isfinite(in.dist) || static_cast<unsigned char>(in.type) > 5)
                { error = "IW4 plane contains invalid values"; return false; }
                auto &out = planes[i]; std::copy(in.normal, in.normal + 3, out.normal); out.dist = in.dist;
                out.type = static_cast<uint8_t>(in.type); out.signbits = 0;
                for (int a = 0; a < 3; ++a) if (out.normal[a] < 0) out.signbits |= static_cast<uint8_t>(1u << a);
                out.pad[0] = out.pad[1] = 0;
            }
            for (size_t i = 0; i < materials.size(); ++i)
            {
                const auto &in = src.materials[i]; auto &out = materials[i];
                if (!in.name || !std::isfinite(static_cast<float>(in.contents)))
                { error = "IW4 clip material has an invalid name or contents"; return false; }
                I_strncpyz(out.material, in.name, sizeof(out.material));
                const int surfaceType = (in.surfaceFlags & SURF_TYPE_MASK) >> SURF_TYPE_SHIFT;
                if (surfaceType < 0 || surfaceType >= SURF_TYPECOUNT)
                { error = "IW4 clip material has an unsupported CoD4 surface type"; return false; }
                out.surfaceFlags = in.surfaceFlags;
                out.contentFlags = in.contents & kContentsClearMask;
            }
            if (!edges.empty()) std::memcpy(edges.data(), src.brushEdges, edges.size());
            if (!triWalkable.empty()) std::memcpy(triWalkable.data(), src.triEdgeIsWalkable, triWalkable.size());
            if (!verts.empty()) std::memcpy(verts.data(), src.verts, verts.size() * sizeof(float));

            for (size_t i = 0; i < sides.size(); ++i)
            {
                const auto &in = src.brushsides[i]; size_t planeIndex = 0;
                if (!SourceIndex(src.planes, src.planeCount, in.plane, planeIndex) || in.materialNum >= materials.size())
                { error = "IW4 brush side has an invalid plane or material reference"; return false; }
                sides[i].plane = &planes[planeIndex]; sides[i].materialNum = in.materialNum;
                sides[i].firstAdjacentSideOffset = in.firstAdjacentSideOffset; sides[i].edgeCount = in.edgeCount;
            }
            for (size_t i = 0; i < brushes.size(); ++i)
            {
                const auto &in = src.brushes[i]; auto &out = brushes[i];
                size_t sideIndex = 0, edgeIndex = 0;
                if (!SourceSpan(src.brushsides, src.numBrushSides, in.sides, in.numsides, sideIndex))
                { error = "IW4 brush has an invalid side span"; return false; }
                const auto &bounds = src.brushBounds[i];
                if (!std::isfinite(bounds.midPoint.v[0]) || !std::isfinite(bounds.midPoint.v[1]) || !std::isfinite(bounds.midPoint.v[2])
                    || !std::isfinite(bounds.halfSize.v[0]) || !std::isfinite(bounds.halfSize.v[1]) || !std::isfinite(bounds.halfSize.v[2]))
                { error = "IW4 brush has nonfinite bounds"; return false; }
                for (int a = 0; a < 3; ++a) { out.mins[a] = bounds.midPoint.v[a] - bounds.halfSize.v[a]; out.maxs[a] = bounds.midPoint.v[a] + bounds.halfSize.v[a]; }
                out.contents = src.brushContents[i] & kContentsClearMask; out.numsides = in.numsides;
                out.sides = in.numsides ? &sides[sideIndex] : nullptr;
                bool hasEdgeBase = in.baseAdjacentSide && SourceIndex(src.brushEdges, src.numBrushEdges, in.baseAdjacentSide, edgeIndex, true);
                for (int sign = 0; sign < 2; ++sign) for (int a = 0; a < 3; ++a)
                {
                    const int materialIndex = in.axialMaterialNum[sign][a];
                    const size_t edgeCount = static_cast<unsigned char>(in.edgeCount[sign][a]);
                    const int first = in.firstAdjacentSideOffsets[sign][a];
                    if (materialIndex < 0 || static_cast<size_t>(materialIndex) >= materials.size() || first < 0
                        || (!hasEdgeBase && edgeCount) || (hasEdgeBase && (static_cast<size_t>(first) > src.numBrushEdges - edgeIndex
                            || edgeCount > src.numBrushEdges - edgeIndex - static_cast<size_t>(first))))
                    { error = "IW4 brush has invalid axial material or edge references"; return false; }
                    out.axialMaterialNum[sign][a] = static_cast<int16_t>(materialIndex);
                    out.firstAdjacentSideOffsets[sign][a] = static_cast<int16_t>(first); out.edgeCount[sign][a] = static_cast<uint8_t>(edgeCount);
                }
                for (uint32_t side = 0; side < in.numsides; ++side)
                {
                    const auto &s = sides[sideIndex + side]; const int first = s.firstAdjacentSideOffset;
                    if (first < 0 || (s.edgeCount && !hasEdgeBase) || (hasEdgeBase && (edgeIndex + static_cast<size_t>(first) > src.numBrushEdges
                        || s.edgeCount > src.numBrushEdges - edgeIndex - static_cast<size_t>(first))))
                    { error = "IW4 brush side has an invalid adjacency span"; return false; }
                }
                out.baseAdjacentSide = hasEdgeBase ? edges.data() + edgeIndex : nullptr;
            }
            for (size_t i = 0; i < nodes.size(); ++i)
            {
                size_t planeIndex = 0; const auto &in = src.nodes[i];
                if (!SourceIndex(src.planes, src.planeCount, in.plane, planeIndex)) { error = "IW4 BSP node references a missing plane"; return false; }
                nodes[i].plane = &planes[planeIndex];
                for (int side = 0; side < 2; ++side)
                {
                    const int child = in.children[side];
                    if ((child >= 0 && static_cast<size_t>(child) >= nodes.size()) || (child < 0 && static_cast<size_t>(-1 - child) >= leaves.size()))
                    { error = "IW4 BSP node child index is out of range"; return false; }
                    nodes[i].children[side] = static_cast<int16_t>(child);
                }
            }
            if (!ValidateBspAcyclic(error)) return false;
            size_t dynamicLeafRefs = 0;
            // Count the source node references before writing native pointers.
            // leafNodes is only resized at this point and contains zeroed output;
            // counting it would reserve no per-node storage and later appends
            // would invalidate brush-list pointers already copied into nodes.
            for (uint32_t i = 0; i < src.leafbrushNodesCount; ++i)
            {
                const auto &node = src.leafbrushNodes[i];
                if (node.leafBrushCount <= 0) continue;
                if (!node.data.leaf.brushes || static_cast<size_t>(node.leafBrushCount) > kMaxCollisionElements - dynamicLeafRefs)
                { error = "IW4 leaf-brush node has an invalid brush array"; return false; }
                dynamicLeafRefs += static_cast<size_t>(node.leafBrushCount);
            }
            leafBrushes.reserve(leafBrushes.size() + dynamicLeafRefs);
            for (size_t i = 0; i < leafNodes.size(); ++i)
            {
                const auto &in = src.leafbrushNodes[i]; auto &out = leafNodes[i];
                if (i == 0 && in.leafBrushCount == 0)
                {
                    // IW3 reserves node 0 as the null/sentinel node.
                    out = {};
                    continue;
                }
                out.axis = static_cast<uint8_t>(in.axis); out.leafBrushCount = in.leafBrushCount; out.contents = in.contents & kContentsClearMask;
                if (in.leafBrushCount > 0)
                {
                    const size_t start = leafBrushes.size();
                    for (int j = 0; j < in.leafBrushCount; ++j)
                    { if (in.data.leaf.brushes[j] >= brushes.size()) { error = "IW4 leaf node references an invalid brush"; return false; } leafBrushes.push_back(in.data.leaf.brushes[j]); }
                    out.data.leaf.brushes = leafBrushes.data() + start;
                }
                else
                {
                    if (in.axis < 0 || in.axis > 2 || !std::isfinite(in.data.children.dist) || !std::isfinite(in.data.children.range)
                        || (in.leafBrushCount < 0 && i + 1 >= leafNodes.size()))
                    { error = "IW4 leaf-brush branch has invalid split data"; return false; }
                    out.data.children.dist = in.data.children.dist; out.data.children.range = in.data.children.range;
                    for (int j = 0; j < 2; ++j)
                    { const uint16_t offset = in.data.children.childOffset[j]; if (!offset || offset >= leafNodes.size() - i) { error = "IW4 leaf-brush branch child offset is invalid"; return false; } out.data.children.childOffset[j] = offset; }
                }
            }
            for (size_t i = 0; i < leaves.size(); ++i)
            {
                const auto &in = src.leafs[i]; auto &out = leaves[i];
                const size_t node = in.leafBrushNode;
                if (node >= leafNodes.size() || static_cast<size_t>(in.firstCollAabbIndex) + in.collAabbCount > aabbTrees.size())
                { error = "IW4 leaf has an invalid brush node or terrain range"; return false; }
                out.firstCollAabbIndex = in.firstCollAabbIndex; out.collAabbCount = in.collAabbCount;
                out.brushContents = in.brushContents & kContentsClearMask; out.terrainContents = 0;
                for (int a = 0; a < 3; ++a) { out.mins[a] = in.bounds.midPoint.v[a] - in.bounds.halfSize.v[a]; out.maxs[a] = in.bounds.midPoint.v[a] + in.bounds.halfSize.v[a]; }
                out.leafBrushNode = static_cast<int>(node); out.cluster = -1;
            }
            for (size_t i = 0; i < borders.size(); ++i)
            {
                const IW4MS::CollisionBorder &in = src.borders[i];
                CollisionBorder &out = borders[i];
                if (!std::all_of(std::begin(in.distEq), std::end(in.distEq), [](float x) { return std::isfinite(x); })
                    || !std::isfinite(in.zBase) || !std::isfinite(in.zSlope)
                    || !std::isfinite(in.start) || !std::isfinite(in.length))
                {
                    error = "IW4 terrain border " + std::to_string(i) + " contains nonfinite values";
                    return false;
                }
                std::copy(std::begin(in.distEq), std::end(in.distEq), std::begin(out.distEq));
                out.zBase = in.zBase;
                out.zSlope = in.zSlope;
                out.start = in.start;
                out.length = in.length;
            }
            for (size_t i = 0; i < partitions.size(); ++i)
            {
                const auto &in = src.partitions[i]; auto &out = partitions[i]; size_t borderIndex = 0;
                if (in.firstTri < 0 || static_cast<uint64_t>(in.firstTri) + static_cast<uint8_t>(in.triCount) > static_cast<size_t>(src.triCount)
                    || !SourceSpan(src.borders, src.borderCount, in.borders, static_cast<uint8_t>(in.borderCount), borderIndex))
                { error = "IW4 terrain partition has an invalid triangle or border span"; return false; }
                out.triCount = static_cast<uint8_t>(in.triCount); out.borderCount = static_cast<uint8_t>(in.borderCount); out.firstTri = in.firstTri;
                out.borders = out.borderCount ? &borders[borderIndex] : nullptr;
            }
            for (size_t i = 0; i < triIndices.size(); ++i) if (triIndices[i] >= src.vertCount)
            { error = "IW4 terrain index references a missing vertex"; return false; }
            for (size_t i = 0; i < aabbTrees.size(); ++i)
            {
                const auto &in = src.aabbTrees[i]; auto &out = aabbTrees[i];
                if (in.materialIndex >= materials.size() || in.halfSize[0] < 0 || in.halfSize[1] < 0 || in.halfSize[2] < 0)
                { error = "IW4 terrain AABB has invalid material or extents"; return false; }
                std::copy(in.midPoint, in.midPoint + 3, out.origin); std::copy(in.halfSize, in.halfSize + 3, out.halfSize);
                out.materialIndex = in.materialIndex; out.childCount = in.childCount; out.u.firstChildIndex = in.u.firstChildIndex;
                if (in.childCount ? (in.u.firstChildIndex < 0 || static_cast<uint64_t>(in.u.firstChildIndex) + in.childCount > aabbTrees.size())
                    : (in.u.partitionIndex < 0 || static_cast<size_t>(in.u.partitionIndex) >= partitions.size()))
                { error = "IW4 terrain AABB child or partition reference is invalid"; return false; }
            }
            for (size_t i = 0; i < leaves.size(); ++i)
                for (uint32_t t = 0; t < leaves[i].collAabbCount; ++t)
                    leaves[i].terrainContents |= materials[aabbTrees[leaves[i].firstCollAabbIndex + t].materialIndex].contentFlags;
            for (size_t i = 0; i < models.size(); ++i)
            {
                const auto &in = src.cmodels[i]; auto &out = models[i];
                for (int a = 0; a < 3; ++a) { out.mins[a] = in.bounds.midPoint.v[a] - in.bounds.halfSize.v[a]; out.maxs[a] = in.bounds.midPoint.v[a] + in.bounds.halfSize.v[a]; }
                out.radius = std::sqrt(in.bounds.halfSize.v[0]*in.bounds.halfSize.v[0] + in.bounds.halfSize.v[1]*in.bounds.halfSize.v[1] + in.bounds.halfSize.v[2]*in.bounds.halfSize.v[2]);
                const auto &leaf = in.leaf;
                if (leaf.leafBrushNode >= leafNodes.size() || static_cast<size_t>(leaf.firstCollAabbIndex) + leaf.collAabbCount > aabbTrees.size())
                { error = "IW4 submodel has invalid leaf references"; return false; }
                out.leaf.firstCollAabbIndex = leaf.firstCollAabbIndex; out.leaf.collAabbCount = leaf.collAabbCount;
                out.leaf.brushContents = leaf.brushContents & kContentsClearMask; out.leaf.terrainContents = 0;
                for (int a = 0; a < 3; ++a) { out.leaf.mins[a] = leaf.bounds.midPoint.v[a] - leaf.bounds.halfSize.v[a]; out.leaf.maxs[a] = leaf.bounds.midPoint.v[a] + leaf.bounds.halfSize.v[a]; }
                out.leaf.leafBrushNode = leaf.leafBrushNode; out.leaf.cluster = -1;
                for (uint32_t t = 0; t < leaf.collAabbCount; ++t)
                    out.leaf.terrainContents |= materials[aabbTrees[leaf.firstCollAabbIndex + t].materialIndex].contentFlags;
            }
            for (size_t i = 0; i < brushes.size(); ++i)
                for (int sign = 0; sign < 2; ++sign) for (int a = 0; a < 3; ++a)
                    if (brushes[i].axialMaterialNum[sign][a] < 0 || static_cast<size_t>(brushes[i].axialMaterialNum[sign][a]) >= materials.size())
                    { error = "IW4 axial brush material index is invalid"; return false; }

            if (!BuildStaticModels(src, error))
                return false;
            if (campaign && view.mapEnts && !AppendTriggerModels(view.mapEnts->trigger, error))
                return false;

            boxBrush = {}; boxBrush.contents = -1;
            for (int sign = 0; sign < 2; ++sign) for (int a = 0; a < 3; ++a) boxBrush.axialMaterialNum[sign][a] = -1;
            map = {}; map.name = name.c_str(); map.box_brush = &boxBrush; map.box_model = {};
            map.box_model.leaf.brushContents = -1; map.box_model.leaf.terrainContents = 0;
            for (int a = 0; a < 3; ++a) { map.box_model.leaf.mins[a] = FLT_MAX; map.box_model.leaf.maxs[a] = -FLT_MAX; }
            map.planeCount = static_cast<int>(planes.size()); map.planes = planes.data();
            map.numMaterials = static_cast<uint32_t>(materials.size()); map.materials = materials.data();
            map.numBrushSides = static_cast<uint32_t>(sides.size()); map.brushsides = sides.data();
            map.numBrushEdges = static_cast<uint32_t>(edges.size()); map.brushEdges = edges.data();
            map.numNodes = static_cast<uint32_t>(nodes.size()); map.nodes = nodes.data();
            map.numLeafs = static_cast<uint32_t>(leaves.size()); map.leafs = leaves.data();
            map.leafbrushNodesCount = static_cast<uint32_t>(leafNodes.size()); map.leafbrushNodes = leafNodes.data();
            map.numLeafBrushes = static_cast<uint32_t>(leafBrushes.size()); map.leafbrushes = leafBrushes.data();
            map.numLeafSurfaces = static_cast<uint32_t>(leafSurfaces.size()); map.leafsurfaces = leafSurfaces.data();
            map.vertCount = src.vertCount; map.verts = verts.empty() ? nullptr : reinterpret_cast<float (*)[3]>(verts.data());
            map.triCount = src.triCount; map.triIndices = triIndices.data(); map.triEdgeIsWalkable = triWalkable.data();
            map.borderCount = src.borderCount; map.borders = borders.data(); map.partitionCount = src.partitionCount; map.partitions = partitions.data();
            map.aabbTreeCount = src.aabbTreeCount; map.aabbTrees = aabbTrees.data();
            map.numSubModels = static_cast<uint32_t>(models.size()); map.cmodels = models.data();
            map.numBrushes = static_cast<uint16_t>(brushes.size()); map.brushes = brushes.data();
            map.numStaticModels = static_cast<uint32_t>(staticModels.size());
            map.staticModelList = staticModels.empty() ? nullptr : staticModels.data();
            // IW4MP stores its visibility graph in GameWorldMp, not ClipMap.
            // CoD4 clipMap has no equivalent IW4 node membership; leave PVS disabled here.
            map.numClusters = 0; map.clusterBytes = 0; map.visibility = nullptr; map.vised = 0;
            map.mapEnts = &mapEnts; map.dynEntCount[0] = map.dynEntCount[1] = 0;
            map.dynEntDefList[0] = map.dynEntDefList[1] = nullptr; map.dynEntPoseList[0] = map.dynEntPoseList[1] = nullptr;
            map.dynEntClientList[0] = map.dynEntClientList[1] = nullptr; map.dynEntCollList[0] = map.dynEntCollList[1] = nullptr;
            map.checksum = src.checksum;
            Com_Printf(CON_CHANNEL_SERVER, "IW4 collision translated: %zu planes, %zu brushes, %zu brush sides, %zu terrain triangles, %zu terrain borders, %zu submodels, %zu/%u static model placements.\n",
                planes.size(), brushes.size(), sides.size(), triIndices.size()/3, borders.size(), models.size(), staticModels.size(), src.numStaticModels);
            return true;
        }

        bool AppendTriggerModels(const IW4MS::MapTriggers &trigger, std::string &error)
        {
            firstTriggerModel = models.size();
            const size_t firstBrush = brushes.size();
            const size_t firstLeafNode = leafNodes.size();
            if (firstTriggerModel > kCapsuleClipHandle || trigger.count > kCapsuleClipHandle - firstTriggerModel
                || trigger.hullCount > UINT16_MAX - firstBrush || trigger.slabCount > kMaxCollisionElements / 2
                || !HasArray(trigger.models, trigger.count) || !HasArray(trigger.hulls, trigger.hullCount)
                || !HasArray(trigger.slabs, trigger.slabCount))
            {
                error = "IW4 trigger models exceed native collision capacity or have missing data";
                return false;
            }

            size_t brushReferences = 0;
            for (size_t i = 0; i < trigger.count; ++i)
            {
                const auto &model = trigger.models[i];
                if (!model.hullCount || model.hullCount > INT16_MAX
                    || size_t(model.firstHull) + model.hullCount > trigger.hullCount
                    || model.hullCount > kMaxCollisionElements - brushReferences)
                {
                    error = "IW4 trigger model has an invalid hull span";
                    return false;
                }
                brushReferences += model.hullCount;
            }

            // A trigger model is the union of its convex hulls. Each hull has
            // axial bounds and pairs of planes defined by model-local slabs.
            triggerPlanes.resize(size_t(trigger.slabCount) * 2);
            triggerSides.resize(triggerPlanes.size());
            for (size_t i = 0; i < trigger.slabCount; ++i)
            {
                const auto &slab = trigger.slabs[i];
                const float lengthSq = Vec3LengthSq(slab.dir);
                if (!std::isfinite(lengthSq) || lengthSq <= 0.0f
                    || !std::isfinite(slab.midPoint) || !std::isfinite(slab.halfSize) || slab.halfSize < 0.0f)
                {
                    error = "IW4 trigger slab has invalid directional extents";
                    return false;
                }

                const float inverseLength = 1.0f / std::sqrt(lengthSq);
                for (size_t side = 0; side < 2; ++side)
                {
                    const float sign = side == 0 ? 1.0f : -1.0f;
                    const size_t index = i * 2 + side;
                    auto &plane = triggerPlanes[index];
                    for (unsigned axis = 0; axis < 3; ++axis)
                    {
                        plane.normal[axis] = sign * slab.dir[axis] * inverseLength;
                        if (plane.normal[axis] < 0.0f)
                            plane.signbits |= static_cast<uint8_t>(1u << axis);
                    }
                    plane.dist = (slab.halfSize + sign * slab.midPoint) * inverseLength;
                    plane.type = 3;
                    triggerSides[index].plane = &plane;
                }
            }

            brushes.resize(firstBrush + trigger.hullCount);
            for (size_t i = 0; i < trigger.hullCount; ++i)
            {
                const auto &hull = trigger.hulls[i];
                if (size_t(hull.firstSlab) + hull.slabCount > trigger.slabCount)
                {
                    error = "IW4 trigger hull has an invalid slab span";
                    return false;
                }
                auto &brush = brushes[firstBrush + i];
                for (unsigned axis = 0; axis < 3; ++axis)
                {
                    const float center = hull.bounds.midPoint.v[axis];
                    const float halfSize = hull.bounds.halfSize.v[axis];
                    if (!std::isfinite(center) || !std::isfinite(halfSize) || halfSize < 0.0f)
                    {
                        error = "IW4 trigger hull has invalid axial extents";
                        return false;
                    }
                    brush.mins[axis] = center - halfSize;
                    brush.maxs[axis] = center + halfSize;
                }
                brush.contents = hull.contents & kContentsClearMask;
                brush.numsides = hull.slabCount * 2u;
                brush.sides = hull.slabCount ? triggerSides.data() + size_t(hull.firstSlab) * 2 : nullptr;
            }

            models.resize(firstTriggerModel + trigger.count);
            leafNodes.resize(firstLeafNode + trigger.count);
            triggerBrushIndices.resize(brushReferences);
            size_t referenceIndex = 0;
            for (size_t i = 0; i < trigger.count; ++i)
            {
                const auto &source = trigger.models[i];
                auto &model = models[firstTriggerModel + i];
                auto &leaf = model.leaf;
                auto &node = leafNodes[firstLeafNode + i];
                leaf.cluster = -1;
                leaf.leafBrushNode = static_cast<int>(firstLeafNode + i);
                leaf.brushContents = source.contents & kContentsClearMask;
                node.leafBrushCount = static_cast<int16_t>(source.hullCount);
                node.data.leaf.brushes = triggerBrushIndices.data() + referenceIndex;
                std::fill_n(model.mins, 3, FLT_MAX);
                std::fill_n(model.maxs, 3, -FLT_MAX);
                for (size_t hull = 0; hull < source.hullCount; ++hull)
                {
                    const size_t brushIndex = firstBrush + source.firstHull + hull;
                    const auto &brush = brushes[brushIndex];
                    triggerBrushIndices[referenceIndex++] = static_cast<uint16_t>(brushIndex);
                    node.contents |= brush.contents;
                    for (unsigned axis = 0; axis < 3; ++axis)
                    {
                        model.mins[axis] = (std::min)(model.mins[axis], brush.mins[axis]);
                        model.maxs[axis] = (std::max)(model.maxs[axis], brush.maxs[axis]);
                    }
                }
                float farthestCorner[3];
                for (unsigned axis = 0; axis < 3; ++axis)
                {
                    leaf.mins[axis] = model.mins[axis];
                    leaf.maxs[axis] = model.maxs[axis];
                    farthestCorner[axis] = (std::max)(std::abs(model.mins[axis]), std::abs(model.maxs[axis]));
                }
                model.radius = std::sqrt(Vec3LengthSq(farthestCorner));
            }

            Com_Printf(CON_CHANNEL_SERVER, "IW4 campaign trigger collision: %u models, %u hulls, %u slabs.\n",
                trigger.count, trigger.hullCount, trigger.slabCount);
            return true;
        }

        bool BuildStaticModels(const IW4MS::clipMap_t &src, std::string &error)
        {
            if (!HasArray(src.staticModelList, src.numStaticModels))
            {
                error = "IW4 clipMap has no static model placement array";
                return false;
            }
            for (uint32_t i = 0; i < src.numStaticModels; ++i)
            {
                const auto &placement = src.staticModelList[i];
                const auto *model = placement.xmodel;
                if (!model || model->bad || static_cast<int8_t>(model->collLod) < 0 || model->numCollSurfs == 0)
                    continue;
                if (staticModels.size() == UINT16_MAX)
                {
                    error = "IW4 static models exceed IW3 world sector index capacity";
                    return false;
                }

                auto [entry, inserted] = staticCollisionModels.try_emplace(model);
                auto &owned = entry->second;
                if (inserted)
                {
                    if (model->numCollSurfs < 0 || static_cast<size_t>(model->numCollSurfs) > kMaxCollisionElements || !model->collSurfs)
                    {
                        error = "IW4 XModel has an invalid collision surface array";
                        return false;
                    }
                    owned.name = model->name ? model->name : "";
                    owned.model.name = owned.name.c_str();
                    owned.model.collLod = static_cast<int8_t>(model->collLod);
                    owned.model.contents = model->contents & kContentsClearMask;
                    owned.surfaces.resize(model->numCollSurfs);
                    owned.triangles.resize(model->numCollSurfs);
                    for (int j = 0; j < model->numCollSurfs; ++j)
                    {
                        const auto &in = model->collSurfs[j];
                        auto &out = owned.surfaces[j];
                        if (in.numCollTris < 0 || static_cast<size_t>(in.numCollTris) > kMaxCollisionElements || !HasArray(in.collTris, in.numCollTris))
                        {
                            error = "IW4 XModel has an invalid collision triangle array";
                            return false;
                        }
                        auto &triangles = owned.triangles[j];
                        triangles.resize(in.numCollTris);
                        for (int k = 0; k < in.numCollTris; ++k)
                        {
                            std::memcpy(triangles[k].plane, in.collTris[k].plane, sizeof(triangles[k].plane));
                            std::memcpy(triangles[k].svec, in.collTris[k].svec, sizeof(triangles[k].svec));
                            std::memcpy(triangles[k].tvec, in.collTris[k].tvec, sizeof(triangles[k].tvec));
                        }
                        out.collTris = triangles.empty() ? nullptr : triangles.data();
                        out.numCollTris = in.numCollTris;
                        out.boneIdx = in.boneIdx;
                        out.contents = in.contents & kContentsClearMask;
                        out.surfFlags = in.surfFlags;
                        for (int axis = 0; axis < 3; ++axis)
                        {
                            out.mins[axis] = in.bounds.midPoint.v[axis] - in.bounds.halfSize.v[axis];
                            out.maxs[axis] = in.bounds.midPoint.v[axis] + in.bounds.halfSize.v[axis];
                        }
                    }
                    owned.model.collSurfs = owned.surfaces.data();
                    owned.model.numCollSurfs = model->numCollSurfs;
                }
                cStaticModel_s out{};
                out.xmodel = &owned.model;
                std::memcpy(out.origin, placement.origin, sizeof(out.origin));
                std::memcpy(out.invScaledAxis, placement.invScaledAxis, sizeof(out.invScaledAxis));
                for (int axis = 0; axis < 3; ++axis)
                {
                    out.absmin[axis] = placement.absBounds.midPoint.v[axis] - placement.absBounds.halfSize.v[axis];
                    out.absmax[axis] = placement.absBounds.midPoint.v[axis] + placement.absBounds.halfSize.v[axis];
                }
                staticModels.push_back(out);
            }
            return true;
        }

        bool ValidateBspAcyclic(std::string &error) const
        {
            std::vector<uint8_t> color(nodes.size(), 0);
            std::vector<std::pair<size_t, bool>> stack;
            for (size_t root = 0; root < nodes.size(); ++root)
            {
                if (color[root]) continue;
                stack.emplace_back(root, false);
                while (!stack.empty())
                {
                    const auto [index, leaving] = stack.back(); stack.pop_back();
                    if (leaving) { color[index] = 2; continue; }
                    if (color[index] == 2) continue;
                    if (color[index] == 1)
                    { error = "IW4 collision BSP contains a cycle at node " + std::to_string(index); return false; }
                    color[index] = 1;
                    stack.emplace_back(index, true);
                    for (int side = 1; side >= 0; --side)
                    {
                        const int child = nodes[index].children[side];
                        if (child < 0) continue;
                        const size_t childIndex = static_cast<size_t>(child);
                        if (color[childIndex] == 1)
                        { error = "IW4 collision BSP contains a cycle from node " + std::to_string(index); return false; }
                        if (color[childIndex] == 0) stack.emplace_back(childIndex, false);
                    }
                }
            }
            return true;
        }
    };

    std::unique_ptr<NativeIW4Collision> s_collision;
    bool s_bound = false;
    bool s_threadData = false;
}

bool DB_IW4OatInstallNativeCollision(std::string &error)
{
    error.clear();
    if (!DB_IsIW4WorldSession()) { error = "no IW4 world session is selected"; return false; }
    if (s_bound && cm.numNodes) return true;
    const IW4OatMapView *view = DB_IW4OatGetMapView();
    if (!view || !view->clipMap) { error = "the IW4 provider has no retained ClipMap"; return false; }
    try
    {
        if (!s_collision)
        {
            auto candidate = std::make_unique<NativeIW4Collision>();
            if (!candidate->Build(*view->clipMap, *view, error)) return false;
            s_collision = std::move(candidate);
        }
        cm = s_collision->map;
        cm.isInUse = 0;
        s_bound = true;
        return true;
    }
    catch (const std::exception &e) { error = std::string("IW4 collision translation failed: ") + e.what(); return false; }
    catch (...) { error = "IW4 collision translation failed with an unknown exception"; return false; }
}

void DB_IW4OatNotifyNativeClipMapShutdown() { s_bound = false; s_threadData = false; }
void DB_IW4OatReleaseNativeCollision() { if (!s_bound && !cm.isInUse) s_collision.reset(); }
bool DB_IW4OatNativeCollisionThreadDataInitialized() { return s_threadData; }
void DB_IW4OatMarkNativeCollisionThreadDataInitialized() { s_threadData = true; }

int DB_IW4OatCampaignTriggerClipHandle(unsigned int index)
{
    if (!DB_IsIW4CampaignSession() || !s_bound || !s_collision)
        return -1;
    const size_t first = s_collision->firstTriggerModel;
    if (index >= s_collision->models.size() - first)
        return -1;
    return static_cast<int>(first + index);
}
