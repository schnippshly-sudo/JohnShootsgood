#include <database/db_disk32.h>
#include <database/db_relocation.h>
#include <database/db_validation.h>
#include <EffectsCore/fx_archive_buffers_disk32.h>
#include <EffectsCore/fx_archive_disk32.h>
#include <EffectsCore/fx_archive_system_disk32.h>
#include <EffectsCore/fx_missing_effect_alias.h>
#include <EffectsCore/fx_handle.h>
#include <game_mp/actor_runtime/game/pathnode_pointer_key.h>
#include <qcommon/hudicon.h>
#include <qcommon/files_native_contract.h>
#include <universal/q_shared.h>
#include <script/scr_variable.h>
#include <xanim/xanim_layout_contract.h>
#include <xanim/xmodel_collision_contract.h>

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <new>
#include <string_view>
#include <vector>

using namespace db::iw3_envelope;

namespace
{
template<typename T>
void Append(std::vector<uint8_t> &bytes, const T &record)
{
    const auto *first = reinterpret_cast<const uint8_t *>(&record);
    bytes.insert(bytes.end(), first, first + sizeof(record));
}

const char *Read(const std::vector<uint8_t> &bytes, std::vector<XAsset> &assets)
{
    size_t position = 0;
    return ReadIW3AssetEnvelope(static_cast<uint32_t>(bytes.size()),
        [&](void *record, uint32_t length)
        {
            if (length > bytes.size() - position)
                return false;
            std::memcpy(record, bytes.data() + position, length);
            position += length;
            return true;
        },
        [&](const XAsset &asset) { assets.push_back(asset); });
}

bool TestEnvelope()
{
    std::vector<uint8_t> bytes;
    Append(bytes, XAssetList{{3, PointerToken::Following}, 2, PointerToken::Following});
    Append(bytes, PointerToken::Null);
    Append(bytes, PointerToken::Following);
    Append(bytes, static_cast<PointerToken>(0x40000005));
    Append(bytes, uint8_t{'a'});
    Append(bytes, uint8_t{0});
    Append(bytes, XAsset{0x0A, PointerToken::Following});
    Append(bytes, XAsset{0x0D, PointerToken::Inserted});
    std::vector<XAsset> assets;
    if (Read(bytes, assets) || assets.size() != 2 || assets[0].type != 0x0A ||
        assets[1].type != 0x0D || assets[1].header != PointerToken::Inserted)
        return false;

    bytes[bytes.size() - sizeof(XAsset)] = 0x21;
    assets.clear();
    const char *error = Read(bytes, assets);
    if (!error || std::string_view(error) != "invalid serialized IW3 asset type" || assets.size() != 1)
        return false;

    bytes.resize(sizeof(XAssetList) + 3 * sizeof(PointerToken) + 1);
    assets.clear();
    error = Read(bytes, assets);
    return error && std::string_view(error) == "unterminated disk32 script string" && assets.empty();
}

bool TestAssetOutputAppend()
{
    using db::validation::AssetOutputAppend;

    void *assets[2] = {};
    int32_t count = 0;
#if defined(_M_X64)
    void *highAddress = reinterpret_cast<void *>(static_cast<uintptr_t>(0x100000123ULL));
#else
    void *highAddress = reinterpret_cast<void *>(static_cast<uintptr_t>(0x123U));
#endif
    void *secondAddress = reinterpret_cast<void *>(static_cast<uintptr_t>(0x456U));

    if (!AssetOutputAppend(assets, 2, count, highAddress)
        || count != 1
        || assets[0] != highAddress)
    {
        return false;
    }
    if (!AssetOutputAppend(assets, 2, count, secondAddress)
        || count != 2
        || assets[1] != secondAddress)
    {
        return false;
    }

    void *overflowAddress = reinterpret_cast<void *>(static_cast<uintptr_t>(0x789U));
    if (!AssetOutputAppend(assets, 2, count, overflowAddress)
        || count != 3
        || assets[1] != secondAddress)
    {
        return false;
    }

    int32_t countOnly = 0;
    if (!AssetOutputAppend<void *>(nullptr, 0, countOnly, highAddress)
        || countOnly != 1)
    {
        return false;
    }

    count = (std::numeric_limits<int32_t>::max)();
    return !AssetOutputAppend(assets, 2, count, overflowAddress)
        && !AssetOutputAppend(assets, -1, countOnly, highAddress);
}

bool TestNativeFilesystemContracts()
{
    const uintptr_t highRaw = sizeof(void *) == 8
        ? static_cast<uintptr_t>(UINT64_C(0x100000123))
        : static_cast<uintptr_t>(UINT32_C(0x123));
    const char *sourceNames[2] = {
        reinterpret_cast<const char *>(highRaw),
        reinterpret_cast<const char *>(static_cast<uintptr_t>(0x456)),
    };
    const char *copiedNames[3] = {
        reinterpret_cast<const char *>(static_cast<uintptr_t>(0x789)),
        reinterpret_cast<const char *>(static_cast<uintptr_t>(0xABC)),
        reinterpret_cast<const char *>(static_cast<uintptr_t>(0xDEF)),
    };

    if (!fs_native_contract::CopyArrayElements(copiedNames, sourceNames, 2)
        || copiedNames[0] != sourceNames[0]
        || copiedNames[1] != sourceNames[1]
        || copiedNames[2] != reinterpret_cast<const char *>(static_cast<uintptr_t>(0xDEF)))
    {
        return false;
    }
    if (sizeof(void *) == 8 && reinterpret_cast<uintptr_t>(copiedNames[0]) <= UINT32_MAX)
        return false;
    if (fs_native_contract::CopyArrayElements(copiedNames, sourceNames, 3))
        return false;

    int remainingCapacity = -1;
    if (!fs_native_contract::TryGetRemainingCapacity(1024, 0, remainingCapacity)
        || remainingCapacity != 1024
        || !fs_native_contract::TryGetRemainingCapacity(10, 9, remainingCapacity)
        || remainingCapacity != 1
        || fs_native_contract::TryGetRemainingCapacity(10, 10, remainingCapacity)
        || fs_native_contract::TryGetRemainingCapacity(10, 11, remainingCapacity)
        || fs_native_contract::TryGetRemainingCapacity(0, 0, remainingCapacity)
        || fs_native_contract::TryGetRemainingCapacity(-1, 0, remainingCapacity))
    {
        return false;
    }

    return fs_native_contract::IsGameDirectoryChild("mods/test/zone.ff", "mods/test")
        && fs_native_contract::IsGameDirectoryChild("MODS/Test/zone.ff", "mods/test")
        && !fs_native_contract::IsGameDirectoryChild("mods/test2/zone.ff", "mods/test")
        && !fs_native_contract::IsGameDirectoryChild("mods/test", "mods/test")
        && !fs_native_contract::IsGameDirectoryChild("mods/test/", "mods/test")
        && !fs_native_contract::IsGameDirectoryChild("main/zone.ff", "");
}

bool TestGfxCellBoundsContract()
{
    constexpr float normalMins[3] = {-32.0f, -16.0f, 0.0f};
    constexpr float normalMaxs[3] = {32.0f, 16.0f, 64.0f};
    constexpr float emptyMins[3] = {
        db::validation::kEmptyGfxCellBoundsMin,
        db::validation::kEmptyGfxCellBoundsMin,
        db::validation::kEmptyGfxCellBoundsMin};
    constexpr float emptyMaxs[3] = {
        db::validation::kEmptyGfxCellBoundsMax,
        db::validation::kEmptyGfxCellBoundsMax,
        db::validation::kEmptyGfxCellBoundsMax};
    constexpr float malformedMins[3] = {8.0f, -16.0f, 0.0f};
    constexpr float malformedMaxs[3] = {-8.0f, 16.0f, 64.0f};
    constexpr float partialEmptyMins[3] = {
        db::validation::kEmptyGfxCellBoundsMin, -16.0f, 0.0f};
    constexpr float partialEmptyMaxs[3] = {
        db::validation::kEmptyGfxCellBoundsMax, 16.0f, 64.0f};

    return db::validation::GfxCellBoundsValid(normalMins, normalMaxs)
        && db::validation::GfxCellBoundsValid(emptyMins, emptyMaxs)
        && !db::validation::GfxCellBoundsValid(malformedMins, malformedMaxs)
        && !db::validation::GfxCellBoundsValid(partialEmptyMins, partialEmptyMaxs);
}

bool TestRelocationTokens()
{
    BlockOffset offset{};
    if (!DecodeOffset(static_cast<PointerToken>(0x40000005), offset) || offset.block != 4 || offset.offset != 4)
        return false;
    if (!DecodeOffset(static_cast<PointerToken>(0x90000000), offset) ||
        offset.block != 8 || offset.offset != 0x0FFFFFFF)
        return false;

    return !DecodeOffset(PointerToken::Null, offset) && !DecodeOffset(PointerToken::Following, offset) &&
        !DecodeOffset(PointerToken::Inserted, offset) &&
        !DecodeOffset(static_cast<PointerToken>(0x90000001), offset);
}

bool TestNativeZoneRelocation()
{
    using namespace db::relocation;
    alignas(8) uint8_t diskBlock[64]{};
    alignas(8) uint8_t nativeObject[32]{};
    const auto base = reinterpret_cast<uintptr_t>(diskBlock);
    const auto native = reinterpret_cast<uintptr_t>(nativeObject);
    if (sizeof(void *) == 8 && static_cast<uint64_t>(native) <= UINT32_MAX)
        return false;

    BlockView blocks[db::relocation::kBlockCount]{};
    blocks[4] = {base, sizeof(diskBlock)};
    constexpr ::disk32::PointerToken slotToken{0x40000005};
    constexpr ::disk32::PointerToken interiorToken{0x40000011};
    constexpr ::disk32::PointerToken completedToken{0x40000019};

    AliasRegistry aliases;
    DirectResolver direct;
    direct.Reset(blocks, db::relocation::kBlockCount);
    if (aliases.Reset(blocks, db::relocation::kBlockCount) != Status::Ok)
        return false;

    uintptr_t resolved{};
    if (aliases.RecordSlot(base + 4, AliasKind::RawFile, native) != Status::Ok ||
        aliases.Resolve(slotToken, AliasKind::RawFile, 0, &resolved) != Status::Ok ||
        resolved != native ||
        aliases.Resolve(slotToken, AliasKind::LocalizeEntry, 0, &resolved) != Status::KindMismatch)
        return false;
    if (direct.ResolveBytes(interiorToken, 4, 4, BlockBit(4), &resolved) != Status::UnmaterializedRange ||
        direct.MarkMaterialized(base + 8, 16) != Status::Ok ||
        direct.ResolveBytes(interiorToken, 4, 4, BlockBit(4), &resolved) != Status::Ok ||
        resolved != base + 16)
        return false;

    AliasHandle completed{};
    if (aliases.RegisterSlot(base + 24, AliasKind::StringTable, &completed) != Status::Ok ||
        aliases.Publish(completed, AliasKind::StringTable, base + 24, ::disk32::kStringTableBytes, native) != Status::Ok ||
        aliases.ResolveNative(completedToken, AliasKind::StringTable, ::disk32::kStringTableBytes, &resolved) != Status::Ok ||
        resolved != native)
        return false;

    aliases.Invalidate();
    direct.Invalidate();
    if (aliases.Reset(blocks, db::relocation::kBlockCount) != Status::Ok)
        return false;
    return aliases.Publish(completed, AliasKind::StringTable, base + 24, ::disk32::kStringTableBytes, native)
            == Status::StaleHandle &&
        aliases.Resolve(slotToken, AliasKind::RawFile, 0, &resolved) == Status::UnregisteredSlot;
}

bool TestPathnodePointerKey()
{
#if defined(_WIN64)
    constexpr uintptr_t key = UINT64_C(0x100000123);
#else
    constexpr uintptr_t key = UINT32_C(0x12345);
#endif
    const pathnode_t *const node = pathnode_pointer_key::Decode(key);
    return pathnode_pointer_key::Encode(node) == key
#if defined(_WIN64)
        && key > UINT32_MAX
#endif
        ;
}

bool TestHudIconHandleRecord()
{
    static_assert(hudicon::kHandleOffset == 3);
    static_assert(hudicon::kRecordBytes == 3 + sizeof(void *));

    alignas(1) char first[hudicon::kRecordBytes + 1];
    alignas(1) char second[hudicon::kRecordBytes + 1];
    std::memset(first, 0x5C, sizeof(first));
    std::memset(second, 0x5C, sizeof(second));

    uintptr_t raw = UINT32_C(0x12345678);
#if defined(_WIN64)
    raw |= static_cast<uintptr_t>(1) << 32;
#endif
    const void *const handle = reinterpret_cast<const void *>(raw);

    first[hudicon::kTypeOffset] = 2;
    first[hudicon::kWidthOffset] = 0x2A;
    first[hudicon::kHeightOffset] = 0x33;
    hudicon::WriteHandle(first + hudicon::kHandleOffset, handle);
    if (first[hudicon::kTypeOffset] != 2 || first[hudicon::kWidthOffset] != 0x2A ||
        first[hudicon::kHeightOffset] != 0x33 || hudicon::ReadHandle(first + hudicon::kHandleOffset) != handle ||
        static_cast<unsigned char>(first[hudicon::kRecordBytes]) != 0x5C)
    {
        return false;
    }

    second[hudicon::kTypeOffset] = 1;
    second[hudicon::kWidthOffset] = 0x11;
    second[hudicon::kHeightOffset] = 0x22;
    hudicon::WriteHandle(second + hudicon::kHandleOffset, reinterpret_cast<const void *>(static_cast<uintptr_t>(1)));
    return hudicon::ReadHandle(second + hudicon::kHandleOffset) ==
            reinterpret_cast<const void *>(static_cast<uintptr_t>(1)) &&
        hudicon::ReadHandle(first + hudicon::kHandleOffset) == handle;
}

template<typename Handle, size_t Capacity>
bool TestFxHandle(uint16_t encodedLast, uint16_t malformed)
{
    for (size_t index = 0; index < Capacity; ++index)
    {
        const auto encoded = Handle::Encode(index);
        if (!Handle::Contains(encoded) || Handle::Index(encoded) != index)
            return false;
    }

    return Handle::Encode(Capacity - 1) == encodedLast &&
        !Handle::Contains(fx::kNoHandle) && !Handle::Contains(malformed) &&
        !Handle::Contains(Handle::Encode(Capacity));
}

bool TestScriptStackRecords()
{
    const size_t headerBytes = offsetof(VariableStackBuffer, buf);
    const size_t recordBytes = sizeof(uint8_t) + sizeof(VariableUnion);
    if (SCR_VARIABLE_STACK_RECORD_SIZE != recordBytes ||
        recordBytes != (sizeof(void *) == 8 ? 9 : 5))
        return false;

    uint16_t allocationBytes = 0;
    if (!Scr_TryGetVariableStackBufferBytes(2, allocationBytes) ||
        allocationBytes != headerBytes + 2 * recordBytes)
        return false;
    const size_t firstInvalidCount =
        (std::numeric_limits<uint16_t>::max() - headerBytes) / recordBytes + 1;
    if (Scr_TryGetVariableStackBufferBytes(firstInvalidCount, allocationBytes))
        return false;

    alignas(VariableStackBuffer) uint8_t storage[sizeof(VariableStackBuffer) + 2 * recordBytes]{};
    auto *stack = new (storage) VariableStackBuffer{};
    stack->size = 2;
    stack->bufLen = static_cast<uint16_t>(headerBytes + 2 * recordBytes);

    VariableUnion scriptId;
    scriptId.pointerValue = 0xF1234567u;
    Scr_WriteVariableStackRecord(stack, 0, VAR_POINTER, scriptId);

#if defined(_WIN64)
    const uintptr_t expectedStackAddress = 0x00007ABC12345678ull;
#else
    const uintptr_t expectedStackAddress = 0x12345678u;
#endif
    VariableUnion stackPointer;
    stackPointer.stackValue = reinterpret_cast<VariableStackBuffer *>(expectedStackAddress);
    Scr_WriteVariableStackRecord(stack, 1, VAR_STACK, stackPointer);

    Vartype_t type;
    VariableUnion value;
    Scr_ReadVariableStackRecord(stack, 0, type, value);
    if (type != VAR_POINTER || value.pointerValue != scriptId.pointerValue)
        return false;
    Scr_ReadVariableStackRecord(stack, 1, type, value);
    return type == VAR_STACK && reinterpret_cast<uintptr_t>(value.stackValue) == expectedStackAddress;
}

bool TestXAnimLayoutContracts()
{
    xanim::layout::RawNotifyTrackCounts notifyCounts{};
    if (!xanim::layout::TryGetRawNotifyTrackCounts(0, &notifyCounts)
        || notifyCounts.trackCount != 0 || notifyCounts.notifyCount != 1
        || !xanim::layout::TryGetRawNotifyTrackCounts(254, &notifyCounts)
        || notifyCounts.trackCount != 254 || notifyCounts.notifyCount != 255
        || xanim::layout::TryGetRawNotifyTrackCounts(255, &notifyCounts)
        || xanim::layout::TryGetRawNotifyTrackCounts(1, nullptr))
    {
        return false;
    }

    int oneEntryAllocation = 0;
    int twoEntryAllocation = 0;
    constexpr std::size_t headerSize = 3 * sizeof(void *);
    constexpr std::size_t entrySize = sizeof(void *) == 8 ? 16 : 8;
    if (!xanim::layout::TryGetAllocationSize(1, headerSize, entrySize, &oneEntryAllocation)
        || oneEntryAllocation != static_cast<int>(headerSize + entrySize)
        || !xanim::layout::TryGetAllocationSize(2, headerSize, entrySize, &twoEntryAllocation)
        || twoEntryAllocation != static_cast<int>(headerSize + 2 * entrySize)
        || xanim::layout::TryGetAllocationSize(0, headerSize, entrySize, &twoEntryAllocation)
        || xanim::layout::TryGetAllocationSize(
            xanim::layout::MAX_ENTRY_COUNT + 1u, headerSize, entrySize, &twoEntryAllocation)
        || xanim::layout::TryGetAllocationSize(1, headerSize, entrySize, nullptr))
    {
        return false;
    }

    return xanim::layout::BlendRangeIsValid(4, 1, 2, 2, 0)
        && xanim::layout::BlendRangeIsValid(
            xanim::layout::MAX_ENTRY_COUNT,
            xanim::layout::MAX_ENTRY_COUNT - 1u,
            xanim::layout::MAX_ENTRY_COUNT - 1u,
            1,
            (std::numeric_limits<uint16_t>::max)())
        && !xanim::layout::BlendRangeIsValid(0, 0, 0, 1, 0)
        && !xanim::layout::BlendRangeIsValid(4, 4, 1, 1, 0)
        && !xanim::layout::BlendRangeIsValid(4, 1, 3, 2, 0)
        && !xanim::layout::BlendRangeIsValid(
            xanim::layout::MAX_ENTRY_COUNT,
            xanim::layout::MAX_ENTRY_COUNT - 1u,
            xanim::layout::MAX_ENTRY_COUNT - 1u,
            2,
            0)
        && !xanim::layout::BlendRangeIsValid(
            xanim::layout::MAX_ENTRY_COUNT + 1u, 0, 1, 1, 0)
        && !xanim::layout::BlendRangeIsValid(4, 1, 2, 1, 65536u);
}

bool TestXModelCollisionPointerAlignment()
{
    std::uintptr_t alignedAddress = 0;
    if (!xmodel::collision::TryAlignNodeBufferAddress(0x1001, &alignedAddress)
        || alignedAddress != 0x1010
        || xmodel::collision::TryAlignNodeBufferAddress(0x1001, nullptr)
        || xmodel::collision::TryAlignNodeBufferAddress(
            (std::numeric_limits<std::uintptr_t>::max)() - 14u,
            &alignedAddress))
    {
        return false;
    }

    if (sizeof(std::uintptr_t) == 8)
    {
        constexpr std::uintptr_t highAddress = static_cast<std::uintptr_t>(0x12345678ABCDEF01ull);
        if (!xmodel::collision::TryAlignNodeBufferAddress(highAddress, &alignedAddress)
            || alignedAddress != static_cast<std::uintptr_t>(0x12345678ABCDEF10ull))
        {
            return false;
        }
    }

    return true;
}

bool TestFxArchiveDisk32Records()
{
    using namespace fx::archive;

    FxEffectDef definition{};
    FxEffect source{};
    source.def = &definition;
    source.status = 0x12345678;
    source.firstElemHandle[0] = 0x0010;
    source.firstElemHandle[1] = 0x0020;
    source.firstElemHandle[2] = 0x0030;
    source.firstSortedElemHandle = 0x0040;
    source.firstTrailHandle = 0x0050;
    source.randomSeed = 0x1234;
    source.owner = fx::EffectHandle<MAX_EFFECTS>::Encode(17);
    source.packedLighting = 0x4321;
    source.boltAndSortOrder.dobjHandle = 0xABC;
    source.boltAndSortOrder.temporalBits = 1;
    source.boltAndSortOrder.boneIndex = 0x345;
    source.boltAndSortOrder.sortOrder = 0x5A;
    source.frameCount = 31;
    source.msecBegin = 1234;
    source.msecLastUpdate = 5678;
    source.frameAtSpawn.quat[0] = 1.0f;
    source.frameAtSpawn.origin[1] = 12.5f;
    source.frameNow.quat[2] = 0.5f;
    source.framePrev.origin[2] = -7.25f;
    source.distanceTraveled = 98.75f;

    const fx::archive::EffectDefinitionKey32 key{0x89ABCDEFu};
    FxEffectDisk32 disk{};
    if (!fx::archive::TryPackFxEffectDisk32(source, true, key, &disk)
        || disk.definitionKey.value != key.value
        || disk.owner != source.owner
        || disk.boltAndSortOrder != 0x5A68BABC)
    {
        return false;
    }

    FxEffect restored{};
    if (!fx::archive::TryUnpackFxEffectDisk32(
            disk, true, &definition, &restored)
        || restored.def != &definition
        || restored.status != source.status
        || restored.owner != source.owner
        || restored.firstElemHandle[1] != source.firstElemHandle[1]
        || restored.boltAndSortOrder.dobjHandle != 0xABC
        || restored.boltAndSortOrder.temporalBits != 1
        || restored.boltAndSortOrder.boneIndex != 0x345
        || restored.boltAndSortOrder.sortOrder != 0x5A
        || restored.frameAtSpawn.origin[1] != 12.5f
        || restored.frameNow.quat[2] != 0.5f
        || restored.framePrev.origin[2] != -7.25f
        || restored.distanceTraveled != source.distanceTraveled)
    {
        return false;
    }

    FxEffectDisk32 unchanged{};
    std::memset(&unchanged, 0xA5, sizeof(unchanged));
    FxEffectDisk32 expected = unchanged;
    source.owner = fx::kNoHandle;
    if (fx::archive::TryPackFxEffectDisk32(source, true, key, &unchanged)
        || std::memcmp(&unchanged, &expected, sizeof(unchanged)) != 0)
    {
        return false;
    }

    FxSystemDisk32 invalidSystem{};
    FxSystem nativeSystem;
    FxSystem expectedNativeSystem;
    std::memset(&nativeSystem, 0x5A, sizeof(nativeSystem));
    std::memcpy(&expectedNativeSystem, &nativeSystem, sizeof(nativeSystem));
    FxSystemDisk32Metadata metadata;
    FxSystemDisk32Metadata expectedMetadata;
    std::memset(&metadata, 0xC3, sizeof(metadata));
    std::memcpy(&expectedMetadata, &metadata, sizeof(metadata));
    if (fx::archive::TryUnpackFxSystemDisk32(
            invalidSystem, &nativeSystem, &metadata)
        || std::memcmp(&nativeSystem, &expectedNativeSystem, sizeof(nativeSystem)) != 0
        || std::memcmp(&metadata, &expectedMetadata, sizeof(metadata)) != 0)
    {
        return false;
    }

    FxSystemBuffersDisk32 buffers{};
    FxSystemDisk32 fullPools{};
    fullPools.firstFreeElem = -1;
    fullPools.activeElemCount = static_cast<std::int32_t>(MAX_ELEMS);
    fullPools.firstFreeTrail = -1;
    fullPools.activeTrailCount = static_cast<std::int32_t>(MAX_TRAILS);
    fullPools.firstFreeTrailElem = -1;
    fullPools.activeTrailElemCount = static_cast<std::int32_t>(MAX_TRAIL_ELEMS);
    FxSystemBuffersDisk32PoolStates poolStates{};
    if (!TryRebuildFxSystemBuffersDisk32PoolStates(
            buffers, fullPools, &poolStates)
        || !poolStates.elems.initialized
        || !poolStates.trails.initialized
        || !poolStates.trailElems.initialized
        || poolStates.elems.allocatedCount != MAX_ELEMS
        || poolStates.trails.allocatedCount != MAX_TRAILS
        || poolStates.trailElems.allocatedCount != MAX_TRAIL_ELEMS)
    {
        return false;
    }

    FxSystemDisk32 invalidFreeList = fullPools;
    invalidFreeList.firstFreeElem = 0;
    invalidFreeList.activeElemCount = static_cast<std::int32_t>(MAX_ELEMS - 1);
    buffers.elems[0].bytes[0] = 0;
    buffers.elems[0].bytes[1] = 0;
    buffers.elems[0].bytes[2] = 0;
    buffers.elems[0].bytes[3] = 0;
    FxSystemBuffersDisk32PoolStates unchangedStates;
    FxSystemBuffersDisk32PoolStates expectedStates;
    std::memset(&unchangedStates, 0xC3, sizeof(unchangedStates));
    std::memcpy(&expectedStates, &unchangedStates, sizeof(unchangedStates));
    if (TryRebuildFxSystemBuffersDisk32PoolStates(
            buffers, invalidFreeList, &unchangedStates)
        || std::memcmp(
               &unchangedStates, &expectedStates, sizeof(unchangedStates))
            != 0)
    {
        return false;
    }
    return sizeof(FxSystemDisk32) == 0xA60
        && sizeof(FxSystemBuffersDisk32) == 0x47480;
}

bool TestFxMissingEffectAlias()
{
    struct SourceBlob
    {
        FxEffectDef effect;
        FxElemDef elemDefs[2];
        char name[sizeof("misc/missing_fx")];
    };

    SourceBlob source{};
    std::memcpy(source.name, "misc/missing_fx", sizeof(source.name));
    source.effect = {
        source.name,
        0x12345678,
        static_cast<std::int32_t>(sizeof(source)),
        9876,
        1,
        1,
        0,
        source.elemDefs,
    };

    std::array<std::uint8_t, sizeof(source)> sourceBytes{};
    std::memcpy(sourceBytes.data(), &source, sizeof(source));

    char requestedName[] = "weapons/rifle/muzzle_flash";
    FxMissingEffectAliasPlan plan{};
    if (!FX_TryPlanMissingEffectAlias(&source.effect, requestedName, &plan)
        || plan.nameLength != std::strlen(requestedName)
        || plan.nameOffset != sizeof(FxEffectDef)
        || plan.totalSize != plan.nameOffset + plan.nameLength + 1)
    {
        return false;
    }

    alignas(FxEffectDef)
        std::array<std::uint8_t, sizeof(FxEffectDef) + FX_MISSING_EFFECT_ALIAS_NAME_CAPACITY> storage{};
    FxEffectDef *alias = nullptr;
    if (!FX_TryBuildMissingEffectAlias(
            &source.effect, requestedName, storage.data(), plan.totalSize, &alias)
        || alias != reinterpret_cast<FxEffectDef *>(storage.data())
        || alias->name != reinterpret_cast<const char *>(storage.data() + plan.nameOffset)
        || std::strcmp(alias->name, requestedName) != 0
        || alias->totalSize != static_cast<std::int32_t>(plan.totalSize)
        || alias->flags != source.effect.flags
        || alias->msecLoopingLife != source.effect.msecLoopingLife
        || alias->elemDefCountLooping != source.effect.elemDefCountLooping
        || alias->elemDefCountOneShot != source.effect.elemDefCountOneShot
        || alias->elemDefCountEmission != source.effect.elemDefCountEmission
        || alias->elemDefs != source.effect.elemDefs
        || std::memcmp(&source, sourceBytes.data(), sizeof(source)) != 0)
    {
        return false;
    }

    requestedName[0] = 'X';
    if (std::strcmp(alias->name, "weapons/rifle/muzzle_flash") != 0)
        return false;

    std::array<char, FX_MISSING_EFFECT_ALIAS_NAME_CAPACITY + 1> tooLongName{};
    tooLongName.fill('x');
    tooLongName.back() = '\0';
    FxMissingEffectAliasPlan untouchedPlan{11, 22, 33};
    if (FX_TryPlanMissingEffectAlias(&source.effect, tooLongName.data(), &untouchedPlan)
        || untouchedPlan.totalSize != 11 || untouchedPlan.nameOffset != 22 || untouchedPlan.nameLength != 33)
    {
        return false;
    }

    FxEffectDef invalidSource = source.effect;
    invalidSource.elemDefCountEmission = static_cast<std::int32_t>(FX_MISSING_EFFECT_ALIAS_MAX_ELEM_DEFS + 1);
    if (FX_TryPlanMissingEffectAlias(&invalidSource, "valid_alias", &untouchedPlan))
        return false;

    alignas(FxEffectDef)
        std::array<std::uint8_t, sizeof(FxEffectDef) + FX_MISSING_EFFECT_ALIAS_NAME_CAPACITY> shortStorage{};
    shortStorage.fill(0x5A);
    const auto shortStorageBefore = shortStorage;
    FxEffectDef *const sentinel = reinterpret_cast<FxEffectDef *>(static_cast<std::uintptr_t>(1));
    FxEffectDef *shortAlias = sentinel;
    return !FX_TryBuildMissingEffectAlias(
            &source.effect,
            "weapons/rifle/muzzle_flash",
            shortStorage.data(),
            plan.totalSize - 1,
            &shortAlias)
        && shortAlias == sentinel
        && shortStorage == shortStorageBefore
        && std::memcmp(&source, sourceBytes.data(), sizeof(source)) == 0;
}
}

int main()
{
    if (!TestEnvelope() || !TestRelocationTokens())
    {
        std::fputs("IW3 disk32 envelope or token contract failed\n", stderr);
        return 1;
    }
    if (!TestAssetOutputAppend())
    {
        std::fputs("native XAsset enumeration output contract failed\n", stderr);
        return 1;
    }
    if (!TestNativeFilesystemContracts())
    {
        std::fputs("native filesystem pointer and path contract failed\n", stderr);
        return 1;
    }
    if (!TestGfxCellBoundsContract())
    {
        std::fputs("IW3 world-cell empty-bounds sentinel contract failed\n", stderr);
        return 1;
    }
    if (!TestNativeZoneRelocation())
    {
        std::fputs("IW3 native relocation identity contract failed\n", stderr);
        return 1;
    }
    if (!TestPathnodePointerKey())
    {
        std::fputs("pathnode native pointer-key contract failed\n", stderr);
        return 1;
    }
    if (!TestHudIconHandleRecord())
    {
        std::fputs("HUD icon native handle record contract failed\n", stderr);
        return 1;
    }
    if (!TestScriptStackRecords())
    {
        std::fputs("script VM native wait-stack record contract failed\n", stderr);
        return 1;
    }
    if (!TestXAnimLayoutContracts())
    {
        std::fputs("XAnim native allocation and index contract failed\n", stderr);
        return 1;
    }
    if (!TestXModelCollisionPointerAlignment())
    {
        std::fputs("XModel collision node pointer alignment contract failed\n", stderr);
        return 1;
    }
    if (!TestFxArchiveDisk32Records())
    {
        std::fputs("FX archive Disk32 conversion contract failed\n", stderr);
        return 1;
    }
    if (!TestFxMissingEffectAlias())
    {
        std::fputs("FX missing-effect alias native pointer contract failed\n", stderr);
        return 1;
    }
    if (!TestFxHandle<fx::EffectHandle<1024>, 1024>(32736, 1) ||
        !TestFxHandle<fx::PoolHandle<10, 2048>, 2048>(20470, 1) ||
        !TestFxHandle<fx::PoolHandle<2, 128>, 128>(254, 1) ||
        !TestFxHandle<fx::PoolHandle<8, 2048>, 2048>(16376, 1))
    {
        std::fputs("FX legacy handle contract failed\n", stderr);
        return 1;
    }
    return 0;
}

