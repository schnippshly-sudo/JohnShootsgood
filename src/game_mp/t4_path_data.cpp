#include "t4_path_data.h"

#include <Game/T4/T4.h>
#if defined(KISAK_UNIFIED_RUNTIME)
#define XBlock IW4OatZoneBlock
#include <Game/IW4MS/IW4MS.h>
#undef XBlock
#endif
#include <universal/q_shared.h>
#include <universal/com_math.h>
#include <database/db_t4_oat_adapter.h>
#include <game/pathnode.h>
#include <script/scr_stringlist.h>

#include <cmath>
#include <array>
#include <cstdint>
#include <cstring>
#include <limits>
#include <utility>
#include <vector>

namespace
{
    struct T4OwnedPath
    {
        PathData data;
        std::vector<pathnode_t> nodes;
        std::vector<pathbasenode_t> baseNodes;
        std::vector<std::vector<pathlink_s>> links;
        // IW4 path links have a distinct authored flags byte at offset 8,
        // where the shared runtime layout stores the first bad-place count.
        // Keep it separately so campaign code never aliases those meanings.
        std::vector<std::vector<uint8_t>> iw4LinkFlags;
        // IW4 stores dangerous-node deadlines separately from iFreeTime and
        // iValidTime. Keep the retail field in an IW4-only sidecar.
        std::vector<std::array<int, 3>> iw4DangerousNodeTimes;
        std::vector<uint16_t> chainNodeForNode;
        std::vector<uint16_t> nodeForChainNode;
        std::vector<uint8_t> visibility;
        std::vector<pathnode_tree_t> tree;
        std::vector<std::vector<uint16_t>> leafNodes;
        std::vector<uint16_t> stringRefs;
        bool ready = false;
    };

    T4OwnedPath g_t4Path;

    using SourceStringLookup = bool (*)(uint16_t, const char **);

    void ImportChainFields(const T4::pathnode_constant_t &in, pathnode_constant_t &out)
    {
        out.wChainId = in.wChainId;
        out.wChainDepth = in.wChainDepth;
        out.wChainParent = in.wChainParent;
    }

#if defined(KISAK_UNIFIED_RUNTIME)
    void ImportChainFields(const IW4MS::pathnode_constant_t &, pathnode_constant_t &out)
    {
        // IW4 has no node-level chain IDs, depth, or parent index.
        out.wChainParent = -1;
    }

    template <typename SourceLink>
    uint8_t ImportIW4LinkFlags(const SourceLink &)
    {
        return 0;
    }

    uint8_t ImportIW4LinkFlags(const IW4MS::pathlink_s &link)
    {
        return static_cast<uint8_t>(link.flags);
    }

    template <typename SourceDynamic>
    void ImportIW4DangerousNodeTimes(const SourceDynamic &, std::array<int, 3> &out)
    {
        out.fill(0);
    }

    void ImportIW4DangerousNodeTimes(const IW4MS::pathnode_dynamic_t &source, std::array<int, 3> &out)
    {
        for (size_t team = 0; team < out.size(); ++team)
            out[team] = source.dangerousNodeTime[team];
    }
#endif

    bool ConvertString(SourceStringLookup lookup, uint16_t source, uint16_t &dest, std::string &error)
    {
        dest = 0;
        if (!source)
            return true;
        const char *name = nullptr;
        if (!lookup(source, &name) || !name)
        {
            error = "a path node contains an invalid source script-string index";
            return false;
        }
        const unsigned int id = SL_GetString(name, 0);
        if (!id || id > std::numeric_limits<uint16_t>::max())
        {
            if (id)
                SL_RemoveRefToString(id);
            error = "a path node script string cannot be represented by the game VM";
            return false;
        }
        dest = static_cast<uint16_t>(id);
        g_t4Path.stringRefs.push_back(dest);
        return true;
    }

    template <typename Tree>
    bool TreeIndex(const Tree *base, size_t count, const Tree *child, size_t &index)
    {
        const uintptr_t begin = reinterpret_cast<uintptr_t>(base);
        const uintptr_t address = reinterpret_cast<uintptr_t>(child);
        const size_t bytes = count * sizeof(*base);
        if (!child || address < begin || address - begin >= bytes
            || (address - begin) % sizeof(*base))
            return false;
        index = (address - begin) / sizeof(*base);
        return true;
    }
}

void T4Path_Shutdown()
{
    for (uint16_t ref : g_t4Path.stringRefs)
        SL_RemoveRefToString(ref);
    g_t4Path = T4OwnedPath{};
}

PathData *T4Path_Get()
{
    return g_t4Path.ready ? &g_t4Path.data : nullptr;
}

template <typename SourcePath>
static bool ImportPath(
    const SourcePath *source, SourceStringLookup lookup, std::string &error, bool importIW4LinkFlags = false)
{
    T4Path_Shutdown();
    if (!source || source->nodeCount > PATH_MAX_NODES || source->chainNodeCount > source->nodeCount
        || source->visBytes < 0 || source->nodeTreeCount < 0
        || source->nodeTreeCount > PATH_MAX_NODES * 2
        || (source->nodeCount && !source->nodes)
        || (source->chainNodeCount && (!source->chainNodeForNode || !source->nodeForChainNode))
        || (source->visBytes && !source->pathVis)
        || (source->nodeTreeCount && !source->nodeTree))
    {
        error = "missing or invalid imported path graph metadata";
        return false;
    }

    const size_t count = source->nodeCount;
    // SP visibility queries index the complete directed node-pair bitmap.
    const size_t requiredVisBytes = (count * (count - (count != 0)) + 7) / 8;
    if (source->visBytes && static_cast<size_t>(source->visBytes) < requiredVisBytes)
    {
        error = "the path visibility table is too short for its node count";
        return false;
    }
    g_t4Path.nodes.resize(count);
    g_t4Path.baseNodes.resize(count);
    g_t4Path.links.resize(count);
    g_t4Path.iw4LinkFlags.resize(count);
    g_t4Path.iw4DangerousNodeTimes.resize(count);
    for (size_t i = 0; i < count; ++i)
    {
        const auto &in = source->nodes[i].constant;
        pathnode_t &out = g_t4Path.nodes[i];
#if defined(KISAK_UNIFIED_RUNTIME)
        if (importIW4LinkFlags)
            ImportIW4DangerousNodeTimes(source->nodes[i].dynamic, g_t4Path.iw4DangerousNodeTimes[i]);
#endif
        if (static_cast<unsigned int>(in.type) >= NODE_NUMTYPES
            || in.totalLinkCount > std::numeric_limits<int16_t>::max()
            || (in.totalLinkCount && !in.Links))
        {
            error = "a path node has an invalid type or link array";
            T4Path_Shutdown();
            return false;
        }
        out.constant.type = static_cast<nodeType>(in.type);
        out.constant.spawnflags = in.spawnflags;
        if (!ConvertString(lookup, in.targetname, out.constant.targetname, error)
            || !ConvertString(lookup, in.script_linkName, out.constant.script_linkName, error)
            || !ConvertString(lookup, in.script_noteworthy, out.constant.script_noteworthy, error)
            || !ConvertString(lookup, in.target, out.constant.target, error)
            || !ConvertString(lookup, in.animscript, out.constant.animscript, error))
        {
            T4Path_Shutdown();
            return false;
        }
        out.constant.animscriptfunc = 0;
        std::memcpy(out.constant.vOrigin, in.vOrigin, sizeof(in.vOrigin));
        out.constant.fAngle = in.fAngle;
        // SP Path_InitNodeDynamic derives this vector after loading a map;
        // the source bytes may contain uninitialized runtime data.
        float forward[3];
        YawVectors(in.fAngle, forward, nullptr);
        out.constant.forward[0] = forward[0];
        out.constant.forward[1] = forward[1];
        out.constant.fRadius = in.fRadius;
        out.constant.minUseDistSq = in.minUseDistSq;
        std::memcpy(out.constant.wOverlapNode, in.wOverlapNode, sizeof(in.wOverlapNode));
        ImportChainFields(in, out.constant);
        out.constant.totalLinkCount = in.totalLinkCount;
        auto &links = g_t4Path.links[i];
        links.resize(in.totalLinkCount);
        auto &iw4LinkFlags = g_t4Path.iw4LinkFlags[i];
        if (importIW4LinkFlags)
            iw4LinkFlags.resize(in.totalLinkCount);
        for (size_t j = 0; j < links.size(); ++j)
        {
            if (in.Links[j].nodeNum >= count || !std::isfinite(in.Links[j].fDist)
                || in.Links[j].fDist < 0.0f)
            {
                error = "a path link has an invalid destination or distance";
                T4Path_Shutdown();
                return false;
            }
            links[j].fDist = in.Links[j].fDist;
            links[j].nodeNum = in.Links[j].nodeNum;
            links[j].disconnectCount = static_cast<uint8_t>(in.Links[j].disconnectCount);
            links[j].negotiationLink = static_cast<uint8_t>(in.Links[j].negotiationLink);
            // SP Path_InitLinkCounts clears per-team bad-place state on load.
            std::memset(links[j].ubBadPlaceCount, 0, sizeof(links[j].ubBadPlaceCount));
#if defined(KISAK_UNIFIED_RUNTIME)
            if (importIW4LinkFlags)
                iw4LinkFlags[j] = ImportIW4LinkFlags(in.Links[j]);
#endif
        }
        out.constant.Links = links.empty() ? nullptr : links.data();
        out.dynamic.wLinkCount = in.totalLinkCount;
        out.dynamic.turretEntNumber = -1;
        pathbasenode_t &base = g_t4Path.baseNodes[i];
        std::memcpy(base.vOrigin, in.vOrigin, sizeof(in.vOrigin));
        base.type = 1u << static_cast<unsigned int>(in.type);
        if (in.spawnflags & PNF_DONTLINK)
            base.type |= 0x100000u;
    }
    if (source->chainNodeForNode && source->nodeForChainNode)
    {
        g_t4Path.chainNodeForNode.assign(source->chainNodeForNode, source->chainNodeForNode + count);
        g_t4Path.nodeForChainNode.assign(source->nodeForChainNode, source->nodeForChainNode + count);
        for (size_t i = 0; i < source->chainNodeCount; ++i)
        {
            if (g_t4Path.nodeForChainNode[i] >= count)
            {
                error = "a chain node references an invalid node";
                T4Path_Shutdown();
                return false;
            }
        }
    }
    if (source->visBytes)
        g_t4Path.visibility.assign(source->pathVis, source->pathVis + source->visBytes);

    const size_t treeCount = static_cast<size_t>(source->nodeTreeCount);
    g_t4Path.tree.resize(treeCount);
    g_t4Path.leafNodes.resize(treeCount);
    for (size_t i = 0; i < treeCount; ++i)
    {
        const auto &in = source->nodeTree[i];
        pathnode_tree_t &out = g_t4Path.tree[i];
        out.axis = in.axis;
        out.dist = in.dist;
        if (in.axis >= 0)
        {
            if (in.axis > 1 || !std::isfinite(in.dist))
            {
                error = "a path tree contains an invalid split";
                T4Path_Shutdown();
                return false;
            }
            for (size_t j = 0; j < 2; ++j)
            {
                size_t childIndex;
                if (!TreeIndex(source->nodeTree, treeCount, in.u.child[j], childIndex))
                {
                    error = "a path tree child is outside the loaded tree";
                    T4Path_Shutdown();
                    return false;
                }
                out.u.child[j] = &g_t4Path.tree[childIndex];
            }
        }
        else
        {
            if (in.u.s.nodeCount < 0 || static_cast<size_t>(in.u.s.nodeCount) > count
                || (in.u.s.nodeCount && !in.u.s.nodes))
            {
                error = "a path tree leaf has an invalid node list";
                T4Path_Shutdown();
                return false;
            }
            auto &leaves = g_t4Path.leafNodes[i];
            if (in.u.s.nodeCount)
                leaves.assign(in.u.s.nodes, in.u.s.nodes + in.u.s.nodeCount);
            for (uint16_t node : leaves)
                if (node >= count)
                {
                    error = "a path tree leaf references an invalid node";
                    T4Path_Shutdown();
                    return false;
                }
            out.u.s.nodeCount = in.u.s.nodeCount;
            out.u.s.nodes = leaves.empty() ? nullptr : leaves.data();
        }
    }
    // Path_NodesInCylinder_r assumes child links form an acyclic tree.
    // Validate from the root without recursing on the C++ call stack.
    if (treeCount)
    {
        std::vector<uint8_t> state(treeCount, 0);
        std::vector<std::pair<size_t, bool>> pending;
        pending.emplace_back(0, false);
        while (!pending.empty())
        {
            const auto [index, exiting] = pending.back();
            pending.pop_back();
            if (exiting)
            {
                state[index] = 2;
                continue;
            }
            if (state[index] == 1)
            {
                error = "the path tree contains a cycle";
                T4Path_Shutdown();
                return false;
            }
            if (state[index] == 2)
                continue;
            state[index] = 1;
            pending.emplace_back(index, true);
            const pathnode_tree_t &node = g_t4Path.tree[index];
            if (node.axis >= 0)
            {
                pending.emplace_back(static_cast<size_t>(node.u.child[1] - g_t4Path.tree.data()), false);
                pending.emplace_back(static_cast<size_t>(node.u.child[0] - g_t4Path.tree.data()), false);
            }
        }
    }
    PathData &dest = g_t4Path.data;
    dest.nodeCount = source->nodeCount;
    dest.nodes = g_t4Path.nodes.empty() ? nullptr : g_t4Path.nodes.data();
    dest.basenodes = g_t4Path.baseNodes.empty() ? nullptr : g_t4Path.baseNodes.data();
    dest.chainNodeCount = source->chainNodeCount;
    dest.chainNodeForNode = g_t4Path.chainNodeForNode.empty() ? nullptr : g_t4Path.chainNodeForNode.data();
    dest.nodeForChainNode = g_t4Path.nodeForChainNode.empty() ? nullptr : g_t4Path.nodeForChainNode.data();
    dest.visBytes = source->visBytes;
    dest.pathVis = g_t4Path.visibility.empty() ? nullptr : g_t4Path.visibility.data();
    dest.nodeTreeCount = source->nodeTreeCount;
    dest.nodeTree = g_t4Path.tree.empty() ? nullptr : g_t4Path.tree.data();
    g_t4Path.ready = true;
    return true;
}

bool T4Path_Init(std::string &error)
{
    return ImportPath(DB_T4OatGetPathData(), DB_T4OatGetPathNodeScriptString, error, false);
}

#if defined(KISAK_UNIFIED_RUNTIME)
bool IW4Path_Init(std::string &error)
{
    const IW4OatMapView *view = DB_IW4OatGetMapView();
    const IW4MS::PathData *source = view && view->gameWorldSp ? &view->gameWorldSp->path : nullptr;
    return ImportPath(source, DB_IW4OatGetPathNodeScriptString, error, true);
}
#endif

static bool IW4Path_GetImportedNodeIndex(const pathnode_t *node, size_t &nodeIndex)
{
    if (!g_t4Path.ready || !node || g_t4Path.nodes.empty())
        return false;

    const uintptr_t nodesBegin = reinterpret_cast<uintptr_t>(g_t4Path.nodes.data());
    const uintptr_t nodeAddress = reinterpret_cast<uintptr_t>(node);
    const size_t nodesBytes = g_t4Path.nodes.size() * sizeof(pathnode_t);
    if (nodeAddress < nodesBegin || nodeAddress - nodesBegin >= nodesBytes
        || (nodeAddress - nodesBegin) % sizeof(pathnode_t) != 0)
        return false;

    nodeIndex = (nodeAddress - nodesBegin) / sizeof(pathnode_t);
    return true;
}

bool IW4Path_GetLinkFlags(const pathnode_t *node, unsigned int linkIndex, uint8_t &flags)
{
    size_t nodeIndex = 0;
    if (!IW4Path_GetImportedNodeIndex(node, nodeIndex))
        return false;
    if (nodeIndex >= g_t4Path.iw4LinkFlags.size()
        || linkIndex >= g_t4Path.iw4LinkFlags[nodeIndex].size())
        return false;

    flags = g_t4Path.iw4LinkFlags[nodeIndex][linkIndex];
    return true;
}

bool IW4Path_GetDangerousNodeTime(const pathnode_t *node, unsigned int teamIndex, int &time)
{
    size_t nodeIndex = 0;
    if (!IW4Path_GetImportedNodeIndex(node, nodeIndex) || teamIndex >= 3
        || nodeIndex >= g_t4Path.iw4DangerousNodeTimes.size())
        return false;

    time = g_t4Path.iw4DangerousNodeTimes[nodeIndex][teamIndex];
    return true;
}

void IW4Path_MarkDangerousNode(const pathnode_t *node, unsigned int teamIndex, int levelTime)
{
    size_t nodeIndex = 0;
    if (!IW4Path_GetImportedNodeIndex(node, nodeIndex) || teamIndex >= 3
        || nodeIndex >= g_t4Path.iw4DangerousNodeTimes.size())
        return;

    int &dangerousNodeTime = g_t4Path.iw4DangerousNodeTimes[nodeIndex][teamIndex];
    const int duration = levelTime < dangerousNodeTime ? 60000 : 15000;
    dangerousNodeTime = levelTime + duration;
}
