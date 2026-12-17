#pragma once

// Steps shared by the generated 64-bit family loaders (db_disk32_loaders.h,
// from db_disk32.schema) and the hand-written parts of custom families
// (db_disk32_stringtable.cpp). Internal to the family translation units. See
// docs/design/FASTFILE_LOADER.md.

#include <universal/kisak_abi.h>

#if KISAK_ARCH_64BIT

#include <database/database.h>
#include <database/db_disk32.h>
#include <database/db_disk32_load.h>
#include <database/db_stream.h>
#include <universal/q_shared.h>

#include <cstddef>
#include <cstdint>

namespace db::disk32_load
{
constexpr std::uint32_t kTempBlock = 0;
constexpr std::uint32_t kVirtualBlock = 4;

// Failure-only fast-file context for custom-family diagnostics. XAsset loading
// is serialized by DB_LoadXFileInternal, so this describes the active record
// and its immediate predecessor without adding per-asset log traffic.
inline std::int32_t g_currentAssetIndex = -1;
inline std::uint32_t g_currentAssetType = UINT32_MAX;
inline std::uint32_t g_currentAssetToken = 0;
inline std::int32_t g_previousAssetIndex = -1;
inline std::uint32_t g_previousAssetType = UINT32_MAX;
inline std::uint32_t g_assetEntryStreamIndex = UINT32_MAX;
inline std::uint64_t g_assetEntryBlock0Offset = 0;
inline std::uint64_t g_assetEntryBlock4Offset = 0;
inline std::uint64_t g_assetEntryInflateOutput = 0;

// Keep a small, allocation-free window of completed asset loader boundaries.
// If a later custom family rejects an impossible header, this shows whether
// stream/block consumption had already drifted in the immediately preceding
// assets. The database worker is the sole writer while a zone is loading.
struct AssetBoundaryTrace
{
    std::int32_t index = -1;
    std::uint32_t type = UINT32_MAX;
    std::uint32_t token = 0;
    std::uint32_t entryStream = UINT32_MAX;
    std::uint32_t exitStream = UINT32_MAX;
    std::uint64_t entryBlock0 = 0;
    std::uint64_t exitBlock0 = 0;
    std::uint64_t entryBlock4 = 0;
    std::uint64_t exitBlock4 = 0;
    std::uint64_t entryInflate = 0;
    std::uint64_t exitInflate = 0;
    std::uint64_t entryInflateInput = 0;
    std::uint64_t exitInflateInput = 0;
};
inline constexpr std::uint32_t kAssetBoundaryTraceCount = 16;
inline AssetBoundaryTrace g_assetBoundaryTrace[kAssetBoundaryTraceCount]{};
inline std::uint32_t g_assetBoundaryTraceNext = 0;
inline std::uint32_t g_currentAssetBoundaryTrace = UINT32_MAX;

inline std::uint64_t BlockOffset(std::uint32_t block)
{
    if (!g_streamZoneMem || block >= 8 || !g_streamPosArray[block] || !g_streamZoneMem->blocks[block].data)
        return 0;
    return static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(g_streamPosArray[block])
        - reinterpret_cast<std::uintptr_t>(g_streamZoneMem->blocks[block].data));
}

inline void BeginAssetBoundaryTrace()
{
    const std::uint32_t slot = g_assetBoundaryTraceNext++ % kAssetBoundaryTraceCount;
    g_currentAssetBoundaryTrace = slot;
    AssetBoundaryTrace &trace = g_assetBoundaryTrace[slot];
    trace = {};
    trace.index = g_currentAssetIndex;
    trace.type = g_currentAssetType;
    trace.token = g_currentAssetToken;
    trace.entryStream = g_streamPosIndex;
    trace.entryBlock0 = BlockOffset(0);
    trace.entryBlock4 = BlockOffset(4);
    trace.entryInflate = DB_GetCurrentFastFileOutputByteCount();
    trace.entryInflateInput = DB_GetCurrentFastFileInputByteCount();
}

inline void EndAssetBoundaryTrace()
{
    if (g_currentAssetBoundaryTrace == UINT32_MAX)
        return;
    AssetBoundaryTrace &trace = g_assetBoundaryTrace[g_currentAssetBoundaryTrace];
    trace.exitStream = g_streamPosIndex;
    trace.exitBlock0 = BlockOffset(0);
    trace.exitBlock4 = BlockOffset(4);
    trace.exitInflate = DB_GetCurrentFastFileOutputByteCount();
    trace.exitInflateInput = DB_GetCurrentFastFileInputByteCount();
    g_currentAssetBoundaryTrace = UINT32_MAX;
}

inline void LogAssetBoundaryTrace()
{
    const std::uint32_t available = g_assetBoundaryTraceNext < kAssetBoundaryTraceCount
        ? g_assetBoundaryTraceNext : kAssetBoundaryTraceCount;
    const std::uint32_t first = g_assetBoundaryTraceNext - available;
    for (std::uint32_t n = 0; n < available; ++n)
    {
        const AssetBoundaryTrace &trace = g_assetBoundaryTrace[(first + n) % kAssetBoundaryTraceCount];
        Com_PrintError(CON_CHANNEL_SYSTEM,
            "Fast-file boundary[%d] type=%u token=%08X stream=%u->%u block0=%llu->%llu block4=%llu->%llu inflate=%llu->%llu input=%llu->%llu.\n",
            trace.index, trace.type, trace.token, trace.entryStream, trace.exitStream,
            static_cast<unsigned long long>(trace.entryBlock0), static_cast<unsigned long long>(trace.exitBlock0),
            static_cast<unsigned long long>(trace.entryBlock4), static_cast<unsigned long long>(trace.exitBlock4),
            static_cast<unsigned long long>(trace.entryInflate), static_cast<unsigned long long>(trace.exitInflate),
            static_cast<unsigned long long>(trace.entryInflateInput), static_cast<unsigned long long>(trace.exitInflateInput));
    }
}

inline bool Drop(const char *message)
{
    Com_Error(ERR_DROP, "%s", message);
    return false;
}

// Streams size disk bytes at the current position of the current block, as
// Load_Stream does for the 32-bit loader, and reports whether they arrived.
inline bool StreamBytes(std::uint8_t *at, std::int32_t size)
{
    if (!at)
        return false;
    Load_Stream(true, at, size);
    return DB_GetStreamPos() == at + size;
}

// A pointer step's disk32 slot in block 4, once the step has filled the
// native slot: a later offset token may name the slot, as the 32-bit loader
// reads the pointer back out of the slot it streamed (DB_RecordPointerSlot).
inline void RecordDiskSlot(const void *diskSlot, DBAliasKind kind, const void *pointer)
{
    if (pointer)
        DB_RecordPointerSlot(diskSlot, kind, pointer);
}

// The address field had in the streamed bytes at record, where disk is the
// mirror they were copied into: the disk32 slot a pointer step records.
template <typename Disk, typename Field>
const std::uint8_t *SlotOf(const std::uint8_t *record, const Disk &disk, const Field &field)
{
    return record + (reinterpret_cast<const std::uint8_t *>(&field) - reinterpret_cast<const std::uint8_t *>(&disk));
}

// count native elements of T in zone-lifetime storage (DB_AllocZoneNative);
// exhaustion is an error, not a fallback. count is checked by the caller.
template <typename T>
T *AllocNative(std::int32_t count)
{
    auto *const storage = reinterpret_cast<T *>(
        DB_AllocZoneNative(static_cast<std::size_t>(count) * sizeof(T), alignof(T)));
    if (!storage)
        Drop("Fast-file native storage is exhausted");
    return storage;
}

// Load_XString: a null token, an inline string streamed here, or an offset
// token naming a string an earlier record streamed.
inline bool LoadXString(disk32::Ptr32<const char> field, const char **out)
{
    *out = nullptr;
    if (field.token.isNull())
        return true;
    if (field.token.isInline())
    {
        char *const text = reinterpret_cast<char *>(DB_AllocStreamPos(0));
        char *cursor = text;
        if (!text || !Load_XStringCustom(&cursor))
            return false;
        *out = text;
        return true;
    }
    std::uintptr_t address = 0;
    std::uint32_t byteCount = 0;
    const db::relocation::Status status = DB_ResolveOffsetCString(
        field.token, db::relocation::BlockBit(kVirtualBlock), &address, &byteCount);
    if (status != db::relocation::Status::Ok)
    {
        Com_Error(ERR_DROP, "Invalid fast-file string offset: %s", db::relocation::StatusName(status));
        return false;
    }
    *out = reinterpret_cast<const char *>(address);
    return true;
}
} // namespace db::disk32_load

#endif // KISAK_ARCH_64BIT
