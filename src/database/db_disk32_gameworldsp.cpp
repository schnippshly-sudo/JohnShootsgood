#include "db_disk32_load.h"

#if KISAK_ARCH_64BIT

#include <database/db_disk32_loaders.h>
#include "db_validation.h"

#include <algorithm>
#include <cstring>

namespace db::disk32_load
{
namespace
{
template <typename T>
T *LoadPathBytes(disk32::PointerToken token, int32_t bytes, int32_t alignmentMask)
{
    if (token.isNull())
        return nullptr;
    auto *record = DB_AllocStreamPos(alignmentMask);
    if (!StreamBytes(record, bytes))
    {
        Drop("Cannot read IW3 navigation bytes");
        return nullptr;
    }
    return reinterpret_cast<T *>(record);
}

bool LoadPathNodes(disk32::PointerToken token, PathData &path, int32_t bytes)
{
    // An empty authored path array can retain an inline token. Honor its
    // stream alignment, but do not request a zero-byte native allocation.
    const auto *records = LoadPathBytes<disk32::pathnode_tDisk32>(token, bytes, 3);
    if (!path.nodeCount && bytes == 0)
    {
        path.nodes = nullptr;
        return true;
    }
    if (!records)
        return bytes == 0;
    path.nodes = AllocNative<pathnode_t>(static_cast<int32_t>(path.nodeCount));
    for (uint32_t index = 0; index < path.nodeCount; ++index)
    {
        pathnode_t &node = path.nodes[index];
        node = {};
        const auto &disk = records[index];
        Copypathnode_constant_tScalars(disk.constant, &node.constant);
        Copypathnode_dynamic_tScalars(disk.dynamic, &node.dynamic);
        auto &constant = node.constant;
        Load_ScriptStringCustom(&constant.targetname);
        Load_ScriptStringCustom(&constant.script_linkName);
        Load_ScriptStringCustom(&constant.script_noteworthy);
        Load_ScriptStringCustom(&constant.target);
        Load_ScriptStringCustom(&constant.animscript);
        const auto linkBytes = static_cast<int32_t>(constant.totalLinkCount * sizeof(pathlink_s));
        constant.Links = LoadPathBytes<pathlink_s>(disk.constant.Links.token, linkBytes, 3);
        if (constant.totalLinkCount && !constant.Links)
            return Drop("IW3 pathnode has no authored links");
        for (uint16_t link = 0; link < constant.totalLinkCount; ++link)
        {
            if (constant.Links[link].nodeNum >= path.nodeCount)
                return Drop("IW3 pathnode link is outside the navigation graph");
        }
    }
    return true;
}

struct PathTreeLoad
{
    pathnode_tree_t *nodes;
    uintptr_t *addresses;
    disk32::PointerToken (*children)[2];
    uint32_t count;
    uint32_t capacity;
    uint32_t pathNodes;
};

bool ReadPathTreeNode(PathTreeLoad &tree, uint32_t index, uint32_t depth)
{
    if (depth > db::validation::kMaxPathTreeDepth)
        return Drop("IW3 path tree is too deep");
    disk32::pathnode_tree_tDisk32 disk{};
    std::memcpy(&disk, reinterpret_cast<const void *>(tree.addresses[index]), sizeof(disk));
    auto &native = tree.nodes[index];
    native = {};
    native.axis = disk.axis;
    native.dist = disk.dist;
    if (disk.axis < 0)
    {
        if (!disk.nodeCount || disk.nodeCount > tree.pathNodes || disk.nodes.token.isNull())
            return Drop("IW3 path tree leaf range is invalid");
        native.u.s.nodeCount = static_cast<int>(disk.nodeCount);
        native.u.s.nodes = LoadPathBytes<uint16_t>(disk.nodes.token,
            native.u.s.nodeCount * static_cast<int>(sizeof(uint16_t)), 1);
        return native.u.s.nodes != nullptr;
    }

    if (disk.axis > 2)
        return Drop("IW3 path tree axis is invalid");
    tree.children[index][0] = {disk.nodeCount};
    tree.children[index][1] = disk.nodes.token;
    for (uint32_t child = 0; child < 2; ++child)
    {
        const auto token = tree.children[index][child];
        if (token.isOffset())
            continue;
        if (!token.isInline() || tree.count >= tree.capacity)
            return Drop("IW3 path tree child token is invalid");

        auto *record = LoadPathBytes<uint8_t>(token, sizeof(disk), 3);
        const uint32_t childIndex = tree.count++;
        tree.addresses[childIndex] = reinterpret_cast<uintptr_t>(record);
        native.u.child[child] = &tree.nodes[childIndex];
        if (!ReadPathTreeNode(tree, childIndex, depth + 1))
            return false;
    }
    return true;
}

bool LoadPathTree(disk32::PointerToken token, PathData &path, int32_t bytes)
{
    const auto *records = LoadPathBytes<disk32::pathnode_tree_tDisk32>(token, bytes, 3);
    if (!records)
        return bytes == 0;
    const uint32_t capacity = std::min<uint32_t>(path.nodeCount * 2 - 1, db::validation::kMaxPathTreeNodes);
    const uint32_t rootCount = static_cast<uint32_t>(path.nodeTreeCount);
    if (rootCount > capacity)
        return Drop("IW3 path tree record count exceeds its navigation graph");
    using ChildTokens = disk32::PointerToken[2];
    PathTreeLoad tree{AllocNative<pathnode_tree_t>(capacity), AllocNative<uintptr_t>(capacity),
        AllocNative<ChildTokens>(capacity), rootCount, capacity, path.nodeCount};
    path.nodeTree = tree.nodes;
    for (uint32_t index = 0; index < rootCount; ++index)
        tree.addresses[index] = reinterpret_cast<uintptr_t>(&records[index]);
    for (uint32_t index = 0; index < rootCount; ++index)
    {
        if (!ReadPathTreeNode(tree, index, 1))
            return false;
    }
    for (uint32_t index = 0; index < tree.count; ++index)
    {
        auto &node = tree.nodes[index];
        if (node.axis < 0)
            continue;
        for (uint32_t child = 0; child < 2; ++child)
        {
            const auto childToken = tree.children[index][child];
            if (childToken.isInline())
                continue;
            uintptr_t address = 0;
            const auto status = DB_ResolveOffsetBytes(childToken, disk32::kPathTreeBytes, 4,
                db::relocation::BlockBit(kVirtualBlock), &address);
            auto *end = tree.addresses + tree.count;
            const auto *record = std::lower_bound(tree.addresses, end, address);
            if (status != db::relocation::Status::Ok || record == end || *record != address)
                return Drop("IW3 path tree child does not identify a materialized record");
            node.u.child[child] = &tree.nodes[record - tree.addresses];
        }
    }
    return db::validation::PathTreeGraphValid(tree.nodes, tree.count, path.nodeCount, sizeof(pathnode_tree_t))
        || Drop("Invalid IW3 navigation tree");
}
}

bool LoadGameWorldSp(GameWorldSp *world)
{
    disk32::GameWorldSpDisk32 disk{};
    auto *record = DB_GetStreamPos();
    if (!StreamBytes(record, sizeof(disk)))
        return false;
    std::memcpy(&disk, record, sizeof(disk));
    CopyGameWorldSpScalars(disk, world);

    PathData &path = world->path;
    const auto &fields = disk;
    db::validation::PathDataLayoutExtents extents{};
    // Retail empty paths can carry inline sentinels for zero-length arrays.
    // Preserve those tokens for stream alignment while validating zero count.
    const bool hasNodes = path.nodeCount != 0;
    if (!db::validation::PathDataLayoutValid(hasNodes && !fields.nodes.token.isNull(), hasNodes && !fields.basenodes.token.isNull(),
            path.nodeCount, path.chainNodeCount, hasNodes && !fields.chainNodeForNode.token.isNull(),
            hasNodes && !fields.nodeForChainNode.token.isNull(), !fields.pathVis.token.isNull(), path.visBytes,
            !fields.nodeTree.token.isNull(), path.nodeTreeCount, &extents))
    {
        Com_PrintError(CON_CHANNEL_ERROR,
            "IW3 navigation layout: nodes=%u chains=%u visBytes=%d trees=%d tokens nodes=%08x base=%08x chain=%08x reverse=%08x vis=%08x tree=%08x\n",
            path.nodeCount, path.chainNodeCount, path.visBytes, path.nodeTreeCount,
            fields.nodes.token.value, fields.basenodes.token.value,
            fields.chainNodeForNode.token.value, fields.nodeForChainNode.token.value,
            fields.pathVis.token.value, fields.nodeTree.token.value);
        return Drop("Invalid IW3 navigation layout");
    }

    DB_PushStreamPos(kVirtualBlock);
    if (!LoadXString(disk.name, &world->name) || !world->name ||
        !LoadPathNodes(fields.nodes.token, path, extents.nodeBytes))
        return Drop("Cannot materialize IW3 single-player world");

    DB_PushStreamPos(1);
    path.basenodes = LoadPathBytes<pathbasenode_t>(fields.basenodes.token, extents.baseNodeBytes, 15);
    DB_PopStreamPos();
    path.chainNodeForNode = LoadPathBytes<uint16_t>(fields.chainNodeForNode.token, extents.chainMapBytes, 1);
    path.nodeForChainNode = LoadPathBytes<uint16_t>(fields.nodeForChainNode.token, extents.chainMapBytes, 1);
    if (!path.nodeCount)
    {
        path.basenodes = nullptr;
        path.chainNodeForNode = nullptr;
        path.nodeForChainNode = nullptr;
    }
    path.pathVis = LoadPathBytes<uint8_t>(fields.pathVis.token, extents.visibilityBytes, 0);
    const bool loaded = LoadPathTree(fields.nodeTree.token, path, extents.treeBytes);
    DB_PopStreamPos();
    return loaded;
}
}

void __cdecl DB_LoadGameWorldSpPtrDisk32(bool atStreamStart, GameWorldSp **slot)
{
    db::disk32_load::LoadGameWorldSpHeaderSlot(atStreamStart, slot);
}

#endif
