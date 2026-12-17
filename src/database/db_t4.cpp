#include "db_t4.h"
#include "db_t4_schema.h"
#include "db_t4_oat_adapter.h"
#include "db_t4_collision.h"
#include "db_iw4_collision.h"
#include "t4_retail_maps.h"
#include <gfx_d3d/r_t4_preview.h>
#include <gfx_d3d/r_rendercmds.h>
#ifdef KISAK_MP
#include <game_mp/g_public_mp.h>
#include <client_mp/client_mp.h>
#include <game_mp/iw3_campaign_coop.h>
#endif

#include <qcommon/cmd.h>
#include <qcommon/com_bsp.h>
#include <qcommon/qcommon.h>
#include <universal/com_files.h>
#include <win32/win_local.h>
#include <win32/win_localize.h>

#ifdef KISAK_MP
void __cdecl SV_SpawnServer(char *server);
bool __cdecl SV_Loaded();
#else
void __cdecl SV_SpawnServer(const char *server, int savegame);
bool __cdecl SV_Loaded();
#endif

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <limits>
#include <map>
#include <new>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include <zlib/zlib.h>

namespace
{
    constexpr uint32_t T4_FASTFILE_VERSION = 387;
    constexpr size_t T4_FASTFILE_HEADER_SIZE = 12;
    constexpr size_t T4_XFILE_HEADER_SIZE = 4 + 4 + 4 * 7;
    constexpr size_t T4_XASSET_LIST_SIZE = 16;
    constexpr size_t T4_XASSET_SIZE = 8;
    constexpr size_t T4_MAX_FILE_SIZE = 512u * 1024u * 1024u;
    constexpr uint32_t T4_MAX_ROOT_ENTRIES = 1u * 1024u * 1024u;
    constexpr uint32_t T4_POINTER_INLINE = 0xFFFFFFFFu;
    constexpr uint32_t T4_POINTER_INSERT = 0xFFFFFFFEu;
    constexpr uint32_t T4_POINTER_NULL = 0;
    constexpr uint32_t T4_POINTER_OFFSET_MASK = (1u << 29) - 1u;
    constexpr uint32_t T4_POINTER_BLOCK_SHIFT = 29;
    constexpr size_t T4_MAX_DYNAMIC_RECORDS = 4096;
    constexpr size_t T4_MAX_STRUCT_NESTING = 128;
    constexpr uint32_t T4_MAX_PARSED_STRUCTS = 2u * 1024u * 1024u;

    const char *const T4_ASSET_TYPE_NAMES[] = {
        "XModelPieces", "PhysPreset", "PhysConstraints", "DestructibleDef", "XAnimParts",
        "XModel", "Material", "TechniqueSet", "Image", "Sound", "LoadedSound", "ClipMap",
        "ClipMapPvs", "ComWorld", "GameWorldSp", "GameWorldMp", "MapEnts", "GfxWorld",
        "LightDef", "UiMap", "Font", "MenuList", "Menu", "LocalizeEntry", "Weapon",
        "SndDriverGlobals", "Fx", "ImpactFx", "AiType", "MpType", "Character", "XModelAlias",
        "RawFile", "StringTable", "PackIndex"
    };

    struct T4ZoneReport
    {
        uint32_t dataSize = 0;
        uint32_t externalSize = 0;
        std::array<uint32_t, 7> blockSizes{};
        std::array<uint32_t, 35> assetTypeCounts{};
        uint32_t scriptStringCount = 0;
        uint32_t assetCount = 0;
        uint32_t inlinePointers = 0;
        uint32_t insertPointers = 0;
        uint32_t referencePointers = 0;
        uint32_t nullPointers = 0;
        uint32_t unparsedPayloads = 0;
        size_t decompressedBytes = 0;
        size_t assetTableOffset = 0;
        uint32_t deserializedTopLevelAssets = 0;
        uint32_t deserializedAssets = 0;
        uint32_t unresolvedAssetReferences = 0;
        uint32_t unresolvedStringReferences = 0;
        uint32_t parsedStructs = 0;
        uint32_t worldIndex = UINT32_MAX;
        uint32_t worldIndexCount = 0;
        uint32_t worldSurfaceCount = 0;
        uint32_t worldVertexCount = 0;
        uint32_t worldDeclaredIndexCount = 0;
        uint32_t worldDeclaredSurfaceCount = 0;
        uint32_t worldDeclaredVertexCount = 0;
        std::vector<uint8_t> worldIndices;
        std::vector<uint8_t> worldSurfaces;
        std::vector<uint8_t> worldVertices;
        std::array<uint32_t, 7> payloadBlockPositions{};
        size_t payloadFileOffset = 0;
        std::string payloadStopReason;
    };

    uint32_t ReadU32LE(const std::vector<uint8_t> &data, size_t offset)
    {
        return static_cast<uint32_t>(data[offset])
            | (static_cast<uint32_t>(data[offset + 1]) << 8)
            | (static_cast<uint32_t>(data[offset + 2]) << 16)
            | (static_cast<uint32_t>(data[offset + 3]) << 24);
    }

    bool HasBytes(const std::vector<uint8_t> &data, size_t offset, size_t count)
    {
        return offset <= data.size() && count <= data.size() - offset;
    }

    bool DecompressT4Fastfile(const std::vector<uint8_t> &raw, std::vector<uint8_t> &zone, std::string &error)
    {
        static constexpr char magic[] = "IWffu100";
        if (raw.size() < T4_FASTFILE_HEADER_SIZE || memcmp(raw.data(), magic, sizeof(magic) - 1) != 0)
        {
            error = "expected the unsigned IWffu100 fastfile signature";
            return false;
        }

        const uint32_t version = ReadU32LE(raw, 8);
        if (version != T4_FASTFILE_VERSION)
        {
            error = va("fastfile version is %u; T4 PC requires %u", version, T4_FASTFILE_VERSION);
            return false;
        }

        z_stream stream{};
        if (inflateInit(&stream) != Z_OK)
        {
            error = "zlib inflateInit failed";
            return false;
        }

        stream.next_in = const_cast<Bytef *>(reinterpret_cast<const Bytef *>(raw.data() + T4_FASTFILE_HEADER_SIZE));
        stream.avail_in = static_cast<uInt>(raw.size() - T4_FASTFILE_HEADER_SIZE);
        std::array<uint8_t, 64 * 1024> chunk{};
        int status = Z_OK;
        while (status == Z_OK)
        {
            stream.next_out = chunk.data();
            stream.avail_out = static_cast<uInt>(chunk.size());
            status = inflate(&stream, Z_NO_FLUSH);
            const size_t produced = chunk.size() - stream.avail_out;
            if (zone.size() > T4_MAX_FILE_SIZE || produced > T4_MAX_FILE_SIZE - zone.size())
            {
                inflateEnd(&stream);
                error = "decompressed zone exceeds the 512 MiB safety limit";
                return false;
            }
            zone.insert(zone.end(), chunk.begin(), chunk.begin() + produced);
            if (status != Z_OK && status != Z_STREAM_END)
            {
                inflateEnd(&stream);
                error = va("zlib inflate failed with status %d", status);
                return false;
            }
            if (status == Z_OK && stream.avail_in == 0 && produced == 0)
            {
                inflateEnd(&stream);
                error = "compressed stream ended before zlib reached Z_STREAM_END";
                return false;
            }
        }

        inflateEnd(&stream);
        if (status != Z_STREAM_END)
        {
            error = "zlib stream did not terminate cleanly";
            return false;
        }
        return true;
    }

    bool SkipInlineString(const std::vector<uint8_t> &zone, size_t &cursor, std::string &error)
    {
        if (cursor >= zone.size())
        {
            error = "script string starts past the decompressed zone";
            return false;
        }
        const auto begin = zone.begin() + cursor;
        const auto end = std::find(begin, zone.end(), 0);
        if (end == zone.end())
        {
            error = "unterminated inline script string";
            return false;
        }
        cursor += static_cast<size_t>(end - begin) + 1;
        return true;
    }

    bool ParseT4Root(const std::vector<uint8_t> &zone, T4ZoneReport &report, std::string &error)
    {
        if (zone.size() < T4_XFILE_HEADER_SIZE + T4_XASSET_LIST_SIZE)
        {
            error = "decompressed data is shorter than the T4 XFile and XAssetList headers";
            return false;
        }

        report.dataSize = ReadU32LE(zone, 0);
        report.externalSize = ReadU32LE(zone, 4);
        for (size_t block = 0; block < report.blockSizes.size(); ++block)
            report.blockSizes[block] = ReadU32LE(zone, 8 + block * sizeof(uint32_t));

        size_t cursor = T4_XFILE_HEADER_SIZE;
        report.scriptStringCount = ReadU32LE(zone, cursor);
        const uint32_t scriptStringsPointer = ReadU32LE(zone, cursor + 4);
        report.assetCount = ReadU32LE(zone, cursor + 8);
        const uint32_t assetsPointer = ReadU32LE(zone, cursor + 12);
        cursor += T4_XASSET_LIST_SIZE;

        if (report.scriptStringCount > T4_MAX_ROOT_ENTRIES || report.assetCount > T4_MAX_ROOT_ENTRIES)
        {
            error = "XAssetList count exceeds the one-million-entry safety limit";
            return false;
        }

        if (report.scriptStringCount)
        {
            if (scriptStringsPointer != T4_POINTER_INLINE && scriptStringsPointer != T4_POINTER_INSERT)
            {
                error = "script-string pointer array is not inline; reference resolution requires asset schema parsing";
                return false;
            }
            const size_t pointerBytes = static_cast<size_t>(report.scriptStringCount) * sizeof(uint32_t);
            if (!HasBytes(zone, cursor, pointerBytes))
            {
                error = "script-string pointer array runs past the decompressed zone";
                return false;
            }
            const size_t pointerArray = cursor;
            cursor += pointerBytes;
            for (uint32_t i = 0; i < report.scriptStringCount; ++i)
            {
                const uint32_t pointer = ReadU32LE(zone, pointerArray + static_cast<size_t>(i) * sizeof(uint32_t));
                if (pointer == T4_POINTER_INLINE || pointer == T4_POINTER_INSERT)
                {
                    if (!SkipInlineString(zone, cursor, error))
                        return false;
                }
                else if (pointer != T4_POINTER_NULL)
                {
                    // References point into earlier allocations. Their data is
                    // not needed to locate the next inline string in the stream.
                    ++report.referencePointers;
                }
            }
        }

        report.assetTableOffset = cursor;
        if (report.assetCount == 0)
        {
            if (assetsPointer == T4_POINTER_NULL || assetsPointer == T4_POINTER_INLINE || assetsPointer == T4_POINTER_INSERT)
                return true;
            error = "empty XAssetList uses an invalid assets pointer";
            return false;
        }
        if (assetsPointer != T4_POINTER_INLINE && assetsPointer != T4_POINTER_INSERT)
        {
            error = "XAsset array is not inline; its referenced block allocation has not been resolved";
            return false;
        }

        const size_t assetBytes = static_cast<size_t>(report.assetCount) * T4_XASSET_SIZE;
        if (!HasBytes(zone, cursor, assetBytes))
        {
            error = "XAsset table runs past the decompressed zone";
            return false;
        }

        for (uint32_t i = 0; i < report.assetCount; ++i)
        {
            const size_t entry = cursor + static_cast<size_t>(i) * T4_XASSET_SIZE;
            const uint32_t type = ReadU32LE(zone, entry);
            const uint32_t pointer = ReadU32LE(zone, entry + sizeof(uint32_t));
            if (type >= report.assetTypeCounts.size())
            {
                error = va("XAsset #%u has unknown T4 type index %u", i, type);
                return false;
            }
            ++report.assetTypeCounts[type];

            if (pointer == T4_POINTER_NULL)
                ++report.nullPointers;
            else if (pointer == T4_POINTER_INLINE)
            {
                ++report.inlinePointers;
                ++report.unparsedPayloads;
            }
            else if (pointer == T4_POINTER_INSERT)
            {
                ++report.insertPointers;
                ++report.unparsedPayloads;
            }
            else
            {
                const uint32_t encoded = pointer - 1;
                const uint32_t block = encoded >> T4_POINTER_BLOCK_SHIFT;
                const uint32_t offset = encoded & T4_POINTER_OFFSET_MASK;
                if (block >= report.blockSizes.size())
                {
                    error = va("XAsset #%u reference uses invalid T4 block %u", i, block);
                    return false;
                }
                if (offset >= report.blockSizes[block])
                {
                    error = va("XAsset #%u reference offset 0x%08x exceeds T4 block %u size 0x%08x", i, offset, block, report.blockSizes[block]);
                    return false;
                }
                ++report.referencePointers;
            }
        }

        report.assetTableOffset = cursor;
        return true;
    }

    constexpr size_t T4_MAX_ARRAY_BYTES = 256u * 1024u * 1024u;
    constexpr uint32_t T4_BLOCK_TEMP = 0;
    constexpr uint32_t T4_BLOCK_RUNTIME = 1;
    constexpr uint32_t T4_BLOCK_LARGE_RUNTIME = 2;
    constexpr uint32_t T4_BLOCK_PHYSICAL_RUNTIME = 3;
    constexpr uint32_t T4_BLOCK_VIRTUAL = 4;
    constexpr uint32_t T4_BLOCK_LARGE = 5;
    constexpr uint32_t T4_BLOCK_PHYSICAL = 6;

    struct T4ResolvedType
    {
        std::string base;
        uint32_t pointerDepth = 0;
        std::vector<uint32_t> arrayDimensions;
        uint32_t forcedAlignment = 0;
    };

    const t4schema::Type *FindT4Type(std::string_view name)
    {
        static const std::unordered_map<std::string, const t4schema::Type *> types = []
        {
            std::unordered_map<std::string, const t4schema::Type *> found;
            found.reserve(t4schema::typeCount);
            for (const auto &type : t4schema::types)
                found.emplace(type.name, &type);
            return found;
        }();
        const auto found = types.find(std::string(name));
        return found == types.end() ? nullptr : found->second;
    }

    T4ResolvedType ResolveT4Type(std::string_view name)
    {
        T4ResolvedType resolved;
        resolved.base.assign(name);
        for (uint32_t depth = 0; depth < 32; ++depth)
        {
            const auto *type = FindT4Type(resolved.base);
            if (!type || strcmp(type->kind, "typedef") != 0)
                break;
            resolved.pointerDepth += type->ptr;
            for (const uint32_t dimension : type->arr)
                if (dimension)
                    resolved.arrayDimensions.push_back(dimension);
            if (!resolved.forcedAlignment)
                resolved.forcedAlignment = type->forceAlign;
            if (!type->of || type->ptr)
                break;
            resolved.base = type->of;
        }
        return resolved;
    }

    uint32_t T4TypeSize(std::string_view name)
    {
        static const std::unordered_map<std::string, uint32_t> primitiveSizes = {
            {"char", 1}, {"uchar", 1}, {"bool", 1}, {"int8_t", 1}, {"uint8_t", 1}, {"void", 1},
            {"short", 2}, {"ushort", 2}, {"int16_t", 2}, {"uint16_t", 2},
            {"int", 4}, {"uint", 4}, {"int32_t", 4}, {"uint32_t", 4}, {"long", 4}, {"float", 4},
            {"double", 8}, {"int64_t", 8}, {"uint64_t", 8}, {"__int64", 8},
        };
        const auto primitive = primitiveSizes.find(std::string(name));
        if (primitive != primitiveSizes.end())
            return primitive->second;
        const auto *type = FindT4Type(name);
        return type ? type->size : 4;
    }

    uint32_t T4TypeAlignment(std::string_view name)
    {
        const auto *type = FindT4Type(name);
        if (type && type->align)
            return type->align;
        const uint32_t size = T4TypeSize(name);
        return std::max<uint32_t>(1, std::min<uint32_t>(size, 8));
    }

    bool T4IsRecord(std::string_view name)
    {
        const auto *type = FindT4Type(name);
        return type && (strcmp(type->kind, "struct") == 0 || strcmp(type->kind, "union") == 0);
    }

    uint64_t T4DimensionProduct(const std::vector<uint32_t> &dimensions)
    {
        uint64_t product = 1;
        for (uint32_t value : dimensions)
        {
            if (value && product > UINT64_MAX / value)
                return UINT64_MAX;
            product *= value;
        }
        return product;
    }

    uint64_t T4DimensionProduct(const uint32_t dimensions[2])
    {
        const uint64_t first = dimensions[0] ? dimensions[0] : 1;
        const uint64_t second = dimensions[1] ? dimensions[1] : 1;
        return first * second;
    }

    struct T4Pointer
    {
        enum class Kind : uint8_t { Null, Inline, Insert, Reference } kind = Kind::Null;
        uint32_t block = 0;
        uint32_t offset = 0;
    };

    T4Pointer DecodeT4Pointer(uint32_t raw)
    {
        if (raw == T4_POINTER_NULL)
            return {T4Pointer::Kind::Null};
        if (raw == T4_POINTER_INLINE)
            return {T4Pointer::Kind::Inline};
        if (raw == T4_POINTER_INSERT)
            return {T4Pointer::Kind::Insert};
        const uint32_t encoded = raw - 1;
        return {T4Pointer::Kind::Reference, encoded >> T4_POINTER_BLOCK_SHIFT, encoded & T4_POINTER_OFFSET_MASK};
    }

    uint32_t T4PointerKey(uint32_t block, uint32_t offset)
    {
        return (block << T4_POINTER_BLOCK_SHIFT) | offset;
    }

    bool T4RuntimeBlock(uint32_t block)
    {
        return block == T4_BLOCK_RUNTIME || block == T4_BLOCK_LARGE_RUNTIME || block == T4_BLOCK_PHYSICAL_RUNTIME;
    }

    struct T4Location
    {
        uint32_t block = 0;
        uint32_t offset = 0;
    };

    class T4StreamReader
    {
    public:
        T4StreamReader(const std::vector<uint8_t> &bytes, size_t fileOffset, uint32_t virtualOffset,
            const std::array<uint32_t, 7> &blockSizes)
            : bytes_(bytes), fileOffset_(fileOffset), blockSizes_(blockSizes)
        {
            currentBlock_ = T4_BLOCK_VIRTUAL;
            blockPositions_[T4_BLOCK_VIRTUAL] = virtualOffset;
        }

        size_t FileOffset() const { return fileOffset_; }
        const std::array<uint32_t, 7> &BlockPositions() const { return blockPositions_; }
        uint32_t UnresolvedAliases() const { return unresolvedAliases_; }
        uint32_t UnresolvedStrings() const { return unresolvedStrings_; }
        bool InRuntimeBlock() const { return T4RuntimeBlock(currentBlock_); }

        bool Push(uint32_t block)
        {
            if (block >= blockPositions_.size())
                return Fail("pointer selects an invalid T4 memory block");
            stack_.push_back(currentBlock_);
            if (block == T4_BLOCK_TEMP)
                tempSaves_.push_back(blockPositions_[T4_BLOCK_TEMP]);
            currentBlock_ = block;
            return true;
        }

        bool Pop()
        {
            if (stack_.empty())
                return Fail("T4 block stack underflow");
            const uint32_t popped = currentBlock_;
            currentBlock_ = stack_.back();
            stack_.pop_back();
            if (popped == T4_BLOCK_TEMP)
            {
                if (tempSaves_.empty())
                    return Fail("T4 temporary block stack underflow");
                blockPositions_[T4_BLOCK_TEMP] = tempSaves_.back();
                tempSaves_.pop_back();
            }
            return true;
        }

        bool Allocate(uint32_t alignment, T4Location &location)
        {
            alignment = std::max<uint32_t>(1, alignment);
            if ((alignment & (alignment - 1)) != 0)
                return Fail("T4 allocation alignment is not a power of two");
            uint64_t aligned = (static_cast<uint64_t>(blockPositions_[currentBlock_]) + alignment - 1) & ~(static_cast<uint64_t>(alignment) - 1);
            if (aligned >= (1u << 29))
                return Fail("T4 block allocation exceeds the encoded 29-bit offset");
            blockPositions_[currentBlock_] = static_cast<uint32_t>(aligned);
            location = {currentBlock_, static_cast<uint32_t>(aligned)};
            if (currentBlock_ != T4_BLOCK_TEMP && !T4RuntimeBlock(currentBlock_))
                allocations_[T4PointerKey(location.block, location.offset)] = fileOffset_;
            return true;
        }

        bool Read(size_t count, std::vector<uint8_t> &result)
        {
            if (count > UINT32_MAX - blockPositions_[currentBlock_])
                return Fail("T4 block position overflow");
            const uint32_t next = blockPositions_[currentBlock_] + static_cast<uint32_t>(count);
            if (next > blockSizes_[currentBlock_])
                return Fail(va("T4 block %u read ends at 0x%08x, past declared size 0x%08x", currentBlock_, next, blockSizes_[currentBlock_]));
            blockPositions_[currentBlock_] = next;
            if (T4RuntimeBlock(currentBlock_))
            {
                result.clear();
                return true;
            }
            if (!HasBytes(bytes_, fileOffset_, count))
                return Fail(va("T4 read at file offset 0x%zx for %zu bytes exceeds decompressed zone", fileOffset_, count));
            result.assign(bytes_.begin() + fileOffset_, bytes_.begin() + fileOffset_ + count);
            fileOffset_ += count;
            return true;
        }

        bool ReadArray(uint32_t alignment, size_t elementSize, size_t count, T4Location &location, std::vector<uint8_t> &result)
        {
            if (count && elementSize > T4_MAX_ARRAY_BYTES / count)
                return Fail("T4 pointer array exceeds the 256 MiB per-allocation safety limit");
            if (!Allocate(alignment, location))
                return false;
            return Read(elementSize * count, result);
        }

        bool ReadCString(std::string &value)
        {
            T4Location location;
            if (!Allocate(1, location))
                return false;
            if (InRuntimeBlock())
                return Fail("T4 string was pointed into a runtime-only block");
            if (fileOffset_ >= bytes_.size())
                return Fail("T4 string begins past decompressed zone");
            const auto begin = bytes_.begin() + fileOffset_;
            const auto end = std::find(begin, bytes_.end(), 0);
            if (end == bytes_.end())
                return Fail("unterminated inline T4 string");
            value.assign(reinterpret_cast<const char *>(&*begin), static_cast<size_t>(end - begin));
            const size_t length = static_cast<size_t>(end - begin) + 1;
            if (length > UINT32_MAX - blockPositions_[currentBlock_])
                return Fail("T4 string size overflows block position");
            const uint32_t next = blockPositions_[currentBlock_] + static_cast<uint32_t>(length);
            if (next > blockSizes_[currentBlock_])
                return Fail("T4 string exceeds its declared memory block");
            blockPositions_[currentBlock_] = next;
            fileOffset_ += length;
            return true;
        }

        bool ReadString(T4Pointer pointer, std::string &value)
        {
            switch (pointer.kind)
            {
            case T4Pointer::Kind::Null:
                value.clear();
                return true;
            case T4Pointer::Kind::Inline:
            case T4Pointer::Kind::Insert:
                return ReadCString(value);
            case T4Pointer::Kind::Reference:
            {
                const auto found = allocations_.find(T4PointerKey(pointer.block, pointer.offset));
                if (found == allocations_.end() || found->second >= bytes_.size())
                {
                    ++unresolvedStrings_;
                    value.clear();
                    return true;
                }
                const size_t start = found->second;
                const auto begin = bytes_.begin() + start;
                const auto end = std::find(begin, bytes_.end(), 0);
                if (end == bytes_.end())
                    return Fail("referenced T4 string has no terminator in the zone");
                value.assign(reinterpret_cast<const char *>(&*begin), static_cast<size_t>(end - begin));
                return true;
            }
            }
            return false;
        }

        bool InsertAlias(uint32_t &key)
        {
            const uint32_t previous = currentBlock_;
            if (!Push(T4_BLOCK_VIRTUAL))
                return false;
            T4Location slot;
            bool ok = Allocate(4, slot);
            if (ok)
            {
                if (blockSizes_[T4_BLOCK_VIRTUAL] < 4 || blockPositions_[T4_BLOCK_VIRTUAL] > blockSizes_[T4_BLOCK_VIRTUAL] - 4)
                    ok = Fail("T4 inserted asset alias slot exceeds the virtual block");
                else
                    blockPositions_[T4_BLOCK_VIRTUAL] += 4;
            }
            const bool popped = Pop();
            if (!ok || !popped || currentBlock_ != previous)
                return false;
            key = T4PointerKey(slot.block, slot.offset);
            return true;
        }

        bool ResolveAlias(T4Pointer pointer, uint32_t &assetId)
        {
            if (pointer.kind != T4Pointer::Kind::Reference)
                return false;
            const auto found = aliases_.find(T4PointerKey(pointer.block, pointer.offset));
            if (found == aliases_.end())
            {
                ++unresolvedAliases_;
                return false;
            }
            assetId = found->second;
            return true;
        }

        void AddAlias(uint32_t key, uint32_t assetId) { aliases_[key] = assetId; }
        bool Failed() const { return !error_.empty(); }
        const std::string &Error() const { return error_; }

    private:
        bool Fail(const std::string &message)
        {
            if (error_.empty())
                error_ = message;
            return false;
        }

        const std::vector<uint8_t> &bytes_;
        size_t fileOffset_;
        const std::array<uint32_t, 7> &blockSizes_;
        std::array<uint32_t, 7> blockPositions_{};
        uint32_t currentBlock_ = T4_BLOCK_VIRTUAL;
        std::vector<uint32_t> stack_;
        std::vector<uint32_t> tempSaves_;
        std::unordered_map<uint32_t, size_t> allocations_;
        std::unordered_map<uint32_t, uint32_t> aliases_;
        uint32_t unresolvedAliases_ = 0;
        uint32_t unresolvedStrings_ = 0;
        std::string error_;
    };

    struct T4MemberLocation
    {
        const t4schema::Member *member = nullptr;
        uint32_t offset = 0;
    };

    bool FindT4MemberRecursive(const t4schema::Type *type, std::string_view name, uint32_t baseOffset, T4MemberLocation &found, uint32_t depth = 0)
    {
        if (!type || depth > 16)
            return false;
        for (uint32_t i = 0; i < type->memberCount; ++i)
        {
            const auto &member = t4schema::members[type->memberStart + i];
            if (name == member.name)
            {
                found = {&member, baseOffset + member.offset};
                return true;
            }
            if (member.anon || !member.name[0])
            {
                const T4ResolvedType resolved = ResolveT4Type(member.type);
                if (FindT4MemberRecursive(FindT4Type(resolved.base), name, baseOffset + member.offset, found, depth + 1))
                    return true;
            }
        }
        return false;
    }

    struct T4Frame
    {
        std::string type;
        std::vector<uint8_t> data;
    };

    bool ReadT4Scalar(std::string_view typeName, const std::vector<uint8_t> &data, size_t offset, const t4schema::Member *member, int64_t &value)
    {
        const T4ResolvedType resolved = ResolveT4Type(typeName);
        const size_t size = T4TypeSize(resolved.base);
        if (offset > data.size() || size > data.size() - offset || size == 0 || size > 8)
            return false;
        uint64_t raw = 0;
        for (size_t i = 0; i < size; ++i)
            raw |= static_cast<uint64_t>(data[offset + i]) << (8 * i);
        if (member && member->bits >= 0)
        {
            const uint32_t bits = static_cast<uint32_t>(member->bits);
            const uint64_t mask = bits >= 64 ? UINT64_MAX : ((uint64_t{1} << bits) - 1);
            raw = (raw >> member->bitOffset) & mask;
        }
        if (resolved.base == "uint" || resolved.base == "uint32_t" || resolved.base == "uint16_t" || resolved.base == "uint8_t" || resolved.base == "uchar" || resolved.base == "ushort" || resolved.base == "bool")
            value = static_cast<int64_t>(raw);
        else if (size == 1)
            value = static_cast<int8_t>(raw);
        else if (size == 2)
            value = static_cast<int16_t>(raw);
        else if (size == 4)
            value = static_cast<int32_t>(raw);
        else
            value = static_cast<int64_t>(raw);
        return true;
    }

    bool ReadT4Path(std::string_view typeName, const std::vector<uint8_t> &data, std::string_view path, int64_t &value)
    {
        std::string currentType(typeName);
        size_t dataStart = 0;
        size_t dataLength = data.size();
        size_t pathStart = 0;
        const t4schema::Member *lastMember = nullptr;
        size_t lastOffset = 0;
        while (pathStart < path.size())
        {
            const size_t separator = path.find("::", pathStart);
            const std::string_view segment = path.substr(pathStart, separator == std::string_view::npos ? path.size() - pathStart : separator - pathStart);
            const size_t bracket = segment.find('[');
            const std::string_view name = segment.substr(0, bracket);
            uint32_t elementIndex = 0;
            const bool indexed = bracket != std::string_view::npos;
            if (bracket != std::string_view::npos)
            {
                const size_t close = segment.find(']', bracket);
                if (close == std::string_view::npos)
                    return false;
                const std::string_view indexText = segment.substr(bracket + 1, close - bracket - 1);
                if (indexText.empty() || !std::all_of(indexText.begin(), indexText.end(), [](unsigned char c) { return c >= '0' && c <= '9'; }))
                    return false;
                try { elementIndex = static_cast<uint32_t>(std::stoul(std::string(indexText))); }
                catch (...) { return false; }
            }

            T4MemberLocation memberLocation;
            if (!FindT4MemberRecursive(FindT4Type(currentType), name, 0, memberLocation))
                return false;
            const auto *member = memberLocation.member;
            const T4ResolvedType resolved = ResolveT4Type(member->type);
            const bool pointer = member->ptr + resolved.pointerDepth > 0;
            const bool hasArrayDimension = member->arr[0] || member->arr[1]
                || !resolved.arrayDimensions.empty() || member->pointeeArr[0] || member->pointeeArr[1];
            const uint64_t elementCount = pointer
                ? T4DimensionProduct(member->arr)
                : T4DimensionProduct(member->arr) * T4DimensionProduct(resolved.arrayDimensions) * T4DimensionProduct(member->pointeeArr);
            if (indexed && (!hasArrayDimension || elementIndex >= elementCount))
                return false;
            // `member->arr` describes how many elements the field contains;
            // it must not be part of the stride between those elements.
            const uint64_t elementSize = pointer ? 4 : static_cast<uint64_t>(T4TypeSize(resolved.base))
                * T4DimensionProduct(resolved.arrayDimensions) * T4DimensionProduct(member->pointeeArr);
            const uint64_t absolute = static_cast<uint64_t>(dataStart) + memberLocation.offset + elementIndex * elementSize;
            if (absolute > data.size() || elementSize > data.size() - absolute)
                return false;
            lastMember = member;
            lastOffset = static_cast<size_t>(absolute);
            if (separator == std::string_view::npos)
                break;
            if (pointer || !T4IsRecord(resolved.base))
                return false;
            currentType = resolved.base;
            dataStart = lastOffset;
            dataLength = data.size();
            pathStart = separator + 2;
        }
        if (!lastMember)
            return false;
        const std::string currentBase = ResolveT4Type(lastMember->type).base;
        return ReadT4Scalar(currentBase, data, lastOffset, lastMember, value);
    }

    bool T4HasPointers(std::string_view name, uint32_t depth = 0)
    {
        if (depth > 16)
            return false;
        static std::unordered_map<std::string, bool> cache;
        static std::unordered_set<std::string> visiting;
        const std::string cacheKey(name);
        if (const auto found = cache.find(cacheKey); found != cache.end())
            return found->second;
        if (!visiting.insert(cacheKey).second)
            return false;
        const auto *type = FindT4Type(name);
        if (!type || (strcmp(type->kind, "struct") != 0 && strcmp(type->kind, "union") != 0))
        {
            visiting.erase(cacheKey);
            cache[cacheKey] = false;
            return false;
        }
        bool hasPointers = false;
        for (uint32_t i = 0; i < type->memberCount; ++i)
        {
            const auto &member = t4schema::members[type->memberStart + i];
            const T4ResolvedType resolved = ResolveT4Type(member.type);
            if (member.ptr + resolved.pointerDepth > 0 || T4HasPointers(resolved.base, depth + 1))
            {
                hasPointers = true;
                break;
            }
        }
        visiting.erase(cacheKey);
        cache[cacheKey] = hasPointers;
        return hasPointers;
    }

    struct T4MemberRule
    {
        const char *count = nullptr;
        const char *condition = nullptr;
        const char *arraySize = nullptr;
        const char *block = nullptr;
        const char *allocAlign = nullptr;
        const char *assetRef = nullptr;
        uint8_t flags = 0;
    };

    struct T4Scope
    {
        std::string type;
        std::string prefix;
        size_t frame = 0;
    };

    T4MemberRule FindT4Rule(const std::vector<T4Scope> &scopes, std::string_view memberName, size_t *owner = nullptr)
    {
        static const std::unordered_map<std::string, const t4schema::Rule *> rules = []
        {
            std::unordered_map<std::string, const t4schema::Rule *> found;
            found.reserve(t4schema::ruleCount);
            for (const auto &rule : t4schema::rules)
                found.emplace(std::string(rule.type) + '\x1f' + rule.member, &rule);
            return found;
        }();
        for (auto scopeIt = scopes.rbegin(); scopeIt != scopes.rend(); ++scopeIt)
        {
            const std::string key = scopeIt->prefix.empty() ? std::string(memberName) : scopeIt->prefix + "::" + std::string(memberName);
            const auto found = rules.find(scopeIt->type + '\x1f' + key);
            if (found != rules.end())
            {
                const auto &rule = *found->second;
                if (owner)
                    *owner = scopeIt->frame;
                return {rule.count, rule.condition, rule.arraySize, rule.block, rule.allocAlign, rule.assetRef, rule.flags};
            }
        }
        if (owner)
            *owner = scopes.empty() ? 0 : scopes.back().frame;
        return {};
    }

    std::vector<std::string> TokenizeT4Expression(std::string_view expression)
    {
        std::vector<std::string> tokens;
        for (size_t i = 0; i < expression.size();)
        {
            const unsigned char c = static_cast<unsigned char>(expression[i]);
            if (isspace(c))
            {
                ++i;
                continue;
            }
            if (isalnum(c) || c == '_')
            {
                const size_t start = i++;
                while (i < expression.size())
                {
                    const char next = expression[i];
                    if (isalnum(static_cast<unsigned char>(next)) || next == '_')
                    {
                        ++i;
                    }
                    else if (next == ':' && i + 1 < expression.size() && expression[i + 1] == ':')
                    {
                        i += 2;
                    }
                    else if (next == '[')
                    {
                        const size_t close = expression.find(']', i + 1);
                        if (close == std::string_view::npos)
                            break;
                        i = close + 1;
                    }
                    else
                    {
                        break;
                    }
                }
                tokens.emplace_back(expression.substr(start, i - start));
                continue;
            }
            if (i + 1 < expression.size())
            {
                const std::string_view two = expression.substr(i, 2);
                if (two == "==" || two == "!=" || two == "<=" || two == ">=" || two == "&&" || two == "||" || two == "<<" || two == ">>")
                {
                    tokens.emplace_back(two);
                    i += 2;
                    continue;
                }
            }
            tokens.emplace_back(1, expression[i++]);
        }
        return tokens;
    }

    class T4ExpressionParser
    {
    public:
        T4ExpressionParser(const std::vector<std::string> &tokens, const std::vector<T4Frame> &frames, size_t owner)
            : tokens_(tokens), frames_(frames), owner_(owner) {}

        bool Parse(int64_t &value)
        {
            if (!ParseOr(value) || index_ != tokens_.size())
                return false;
            return true;
        }

    private:
        const std::string *Peek() const { return index_ < tokens_.size() ? &tokens_[index_] : nullptr; }
        bool Take(std::string_view token)
        {
            if (Peek() && *Peek() == token)
            {
                ++index_;
                return true;
            }
            return false;
        }

        template <typename Next>
        bool ParseBinary(Next next, std::initializer_list<std::string_view> ops, int64_t &value)
        {
            if (!(this->*next)(value))
                return false;
            while (Peek() && std::find(ops.begin(), ops.end(), *Peek()) != ops.end())
            {
                const std::string op = *Peek();
                ++index_;
                int64_t rhs;
                if (!(this->*next)(rhs))
                    return false;
                if (op == "||") value = (value != 0 || rhs != 0);
                else if (op == "&&") value = (value != 0 && rhs != 0);
                else if (op == "|") value |= rhs;
                else if (op == "^") value ^= rhs;
                else if (op == "&") value &= rhs;
                else if (op == "==") value = value == rhs;
                else if (op == "!=") value = value != rhs;
                else if (op == "<") value = value < rhs;
                else if (op == "<=") value = value <= rhs;
                else if (op == ">") value = value > rhs;
                else if (op == ">=") value = value >= rhs;
                else if (op == "+") value += rhs;
                else if (op == "-") value -= rhs;
                else if (op == "*") value *= rhs;
                else if (op == "/") value = rhs == 0 ? 0 : value / rhs;
                else if (op == "%") value = rhs == 0 ? 0 : value % rhs;
                else if (op == "<<") value <<= static_cast<uint32_t>(rhs);
                else if (op == ">>") value >>= static_cast<uint32_t>(rhs);
            }
            return true;
        }

        bool ParseOr(int64_t &v) { return ParseBinary(&T4ExpressionParser::ParseAnd, {"||"}, v); }
        bool ParseAnd(int64_t &v) { return ParseBinary(&T4ExpressionParser::ParseBitOr, {"&&"}, v); }
        bool ParseBitOr(int64_t &v) { return ParseBinary(&T4ExpressionParser::ParseBitXor, {"|"}, v); }
        bool ParseBitXor(int64_t &v) { return ParseBinary(&T4ExpressionParser::ParseBitAnd, {"^"}, v); }
        bool ParseBitAnd(int64_t &v) { return ParseBinary(&T4ExpressionParser::ParseEqual, {"&"}, v); }
        bool ParseEqual(int64_t &v) { return ParseBinary(&T4ExpressionParser::ParseRel, {"==", "!="}, v); }
        bool ParseRel(int64_t &v) { return ParseBinary(&T4ExpressionParser::ParseShift, {"<", "<=", ">", ">="}, v); }
        bool ParseShift(int64_t &v) { return ParseBinary(&T4ExpressionParser::ParseAdd, {"<<", ">>"}, v); }
        bool ParseAdd(int64_t &v) { return ParseBinary(&T4ExpressionParser::ParseMul, {"+", "-"}, v); }
        bool ParseMul(int64_t &v) { return ParseBinary(&T4ExpressionParser::ParseUnary, {"*", "/", "%"}, v); }

        bool ParseUnary(int64_t &value)
        {
            if (Take("-")) { if (!ParseUnary(value)) return false; value = -value; return true; }
            if (Take("!")) { if (!ParseUnary(value)) return false; value = value == 0; return true; }
            if (Take("~")) { if (!ParseUnary(value)) return false; value = ~value; return true; }
            if (Take("("))
            {
                if (!ParseOr(value) || !Take(")"))
                    return false;
                return true;
            }
            const std::string *token = Peek();
            if (!token)
                return false;
            ++index_;
            return ResolveAtom(*token, value);
        }

        bool ResolveAtom(const std::string &token, int64_t &value)
        {
            if (token.size() > 2 && token[0] == '0' && (token[1] == 'x' || token[1] == 'X'))
            {
                try { value = static_cast<int64_t>(std::stoull(token, nullptr, 16)); return true; }
                catch (...) { return false; }
            }
            if (!token.empty() && isdigit(static_cast<unsigned char>(token[0])))
            {
                try { value = std::stoll(token, nullptr, 0); return true; }
                catch (...) { return false; }
            }
            if (token.find('[') != std::string::npos)
            {
                const size_t open = token.find('[');
                const size_t close = token.find(']', open + 1);
                if (close == std::string::npos)
                    return false;
                const std::string_view indexText(token.data() + open + 1, close - open - 1);
                if (!std::all_of(indexText.begin(), indexText.end(), [](unsigned char c) { return isdigit(c); }))
                {
                    const auto indexTokens = TokenizeT4Expression(indexText);
                    T4ExpressionParser indexParser(indexTokens, frames_, owner_);
                    int64_t indexValue = 0;
                    if (!indexParser.Parse(indexValue))
                        return false;
                    const std::string resolved = token.substr(0, open + 1) + std::to_string(indexValue) + token.substr(close);
                    return ResolvePathAtom(resolved, value);
                }
            }
            return ResolvePathAtom(token, value);
        }

        bool ResolvePathAtom(const std::string &path, int64_t &value)
        {
            const size_t separator = path.find("::");
            if (separator != std::string::npos)
            {
                const std::string_view ownerType(path.data(), separator);
                for (auto frame = frames_.rbegin(); frame != frames_.rend(); ++frame)
                    if (frame->type == ownerType)
                        return ReadT4Path(frame->type, frame->data, std::string_view(path).substr(separator + 2), value);
            }
            static const std::unordered_map<std::string, int64_t> enums = []
            {
                std::unordered_map<std::string, int64_t> found;
                found.reserve(t4schema::enumCount);
                for (const auto &entry : t4schema::enums)
                    found.emplace(entry.name, entry.value);
                return found;
            }();
            if (owner_ < frames_.size() && ReadT4Path(frames_[owner_].type, frames_[owner_].data, path, value))
                return true;
            for (auto frame = frames_.rbegin(); frame != frames_.rend(); ++frame)
                if (ReadT4Path(frame->type, frame->data, path, value))
                    return true;
            if (const auto found = enums.find(path); found != enums.end())
            {
                value = found->second;
                return true;
            }
            return false;
        }

        const std::vector<std::string> &tokens_;
        const std::vector<T4Frame> &frames_;
        size_t owner_;
        size_t index_ = 0;
    };

    bool EvaluateT4Expression(const char *expression, const std::vector<T4Frame> &frames, size_t owner, int64_t &value)
    {
        if (!expression || !expression[0])
            return false;
        const auto tokens = TokenizeT4Expression(expression);
        T4ExpressionParser parser(tokens, frames, owner);
        return parser.Parse(value);
    }

    const char *T4StructForAssetType(uint32_t type)
    {
        switch (type)
        {
        case 1: return "PhysPreset";
        case 2: return "PhysConstraints";
        case 3: return "DestructibleDef";
        case 4: return "XAnimParts";
        case 5: return "XModel";
        case 6: return "Material";
        case 7: return "MaterialTechniqueSet";
        case 8: return "GfxImage";
        case 9: return "snd_alias_list_t";
        case 10: return "LoadedSound";
        case 11: case 12: return "clipMap_t";
        case 13: return "ComWorld";
        case 14: return "GameWorldSp";
        case 15: return "GameWorldMp";
        case 16: return "MapEnts";
        case 17: return "GfxWorld";
        case 18: return "GfxLightDef";
        case 20: return "Font_s";
        case 21: return "MenuList";
        case 22: return "menuDef_t";
        case 23: return "LocalizeEntry";
        case 24: return "WeaponDef";
        case 25: return "SndDriverGlobals";
        case 26: return "FxEffectDef";
        case 27: return "FxImpactTable";
        case 32: return "RawFile";
        case 33: return "StringTable";
        case 34: return "PackIndex";
        default: return nullptr;
        }
    }

    std::optional<uint32_t> T4AssetTypeForStruct(std::string_view type)
    {
        for (const auto &asset : t4schema::assets)
        {
            if (type != asset.type)
                continue;
            std::string_view name = asset.asset;
            if (name == "AssetXAnim") name = "XAnimParts";
            else if (name == "AssetSoundDriverGlobals") name = "SndDriverGlobals";
            else if (name == "AssetLocalize") name = "LocalizeEntry";
            else if (name == "AssetFx") name = "Fx";
            else if (name == "AssetImpactFx") name = "ImpactFx";
            else if (name == "AssetClipMapPvs") name = "ClipMapPvs";
            for (uint32_t i = 0; i < std::size(T4_ASSET_TYPE_NAMES); ++i)
                if (name == T4_ASSET_TYPE_NAMES[i])
                    return i;
            return std::nullopt;
        }
        return std::nullopt;
    }

    std::vector<const t4schema::Member *> OrderedT4Members(const t4schema::Type *type)
    {
        std::vector<const t4schema::Member *> members;
        members.reserve(type->memberCount);
        for (uint32_t i = 0; i < type->memberCount; ++i)
            members.push_back(&t4schema::members[type->memberStart + i]);
        if (!type->reorder)
            return members;
        std::vector<std::string> listed;
        std::string reorder = type->reorder;
        size_t start = 0;
        while (start <= reorder.size())
        {
            const size_t end = reorder.find('|', start);
            const std::string item = reorder.substr(start, end == std::string::npos ? reorder.size() - start : end - start);
            if (!item.empty() && item != "...")
                listed.push_back(item);
            if (end == std::string::npos)
                break;
            start = end + 1;
        }
        if (listed.empty())
            return members;
        const auto first = std::find_if(members.begin(), members.end(), [&listed](const auto *member) { return listed.front() == member->name; });
        if (first == members.end())
            return members;
        const size_t originalPosition = static_cast<size_t>(first - members.begin());
        const size_t removedBefore = static_cast<size_t>(std::count_if(members.begin(), first, [&listed](const auto *member) { return std::find(listed.begin(), listed.end(), member->name) != listed.end(); }));
        members.erase(std::remove_if(members.begin(), members.end(), [&listed](const auto *member) { return std::find(listed.begin(), listed.end(), member->name) != listed.end(); }), members.end());
        // Match COD4-Rewrite's ordered_members(): clamp to the remaining list
        // before accounting for listed members removed ahead of this slot.
        const size_t retainedPosition = (std::min)(originalPosition, members.size());
        const size_t insertion = retainedPosition > removedBefore ? retainedPosition - removedBefore : 0;
        std::vector<const t4schema::Member *> ordered;
        for (const std::string &name : listed)
        {
            const auto found = std::find_if(type->memberStart ? t4schema::members + type->memberStart : t4schema::members,
                t4schema::members + type->memberStart + type->memberCount,
                [&name](const t4schema::Member &member) { return name == member.name; });
            if (found != t4schema::members + type->memberStart + type->memberCount)
                ordered.push_back(found);
        }
        members.insert(members.begin() + (std::min)(insertion, members.size()), ordered.begin(), ordered.end());
        return members;
    }

    uint32_t T4BlockForName(const char *name)
    {
        if (!name) return T4_BLOCK_VIRTUAL;
        if (strcmp(name, "XFILE_BLOCK_TEMP") == 0) return T4_BLOCK_TEMP;
        if (strcmp(name, "XFILE_BLOCK_RUNTIME") == 0) return T4_BLOCK_RUNTIME;
        if (strcmp(name, "XFILE_BLOCK_LARGE_RUNTIME") == 0) return T4_BLOCK_LARGE_RUNTIME;
        if (strcmp(name, "XFILE_BLOCK_PHYSICAL_RUNTIME") == 0) return T4_BLOCK_PHYSICAL_RUNTIME;
        if (strcmp(name, "XFILE_BLOCK_LARGE") == 0) return T4_BLOCK_LARGE;
        if (strcmp(name, "XFILE_BLOCK_PHYSICAL") == 0) return T4_BLOCK_PHYSICAL;
        return T4_BLOCK_VIRTUAL;
    }

    class T4PayloadParser
    {
    public:
        T4PayloadParser(const std::vector<uint8_t> &zone, T4ZoneReport &report, std::string &error)
            : zone_(zone), report_(report), error_(error), reader_(zone,
                report.assetTableOffset + static_cast<size_t>(report.assetCount) * T4_XASSET_SIZE,
                static_cast<uint32_t>(report.assetTableOffset + static_cast<size_t>(report.assetCount) * T4_XASSET_SIZE
                    - T4_XFILE_HEADER_SIZE - T4_XASSET_LIST_SIZE), report.blockSizes)
        {
        }

        bool ParseThroughGfxWorld()
        {
            const size_t tableStart = report_.assetTableOffset;
            const size_t tableBytes = static_cast<size_t>(report_.assetCount) * T4_XASSET_SIZE;
            if (!HasBytes(zone_, tableStart, tableBytes))
                return SetError("XAsset table is no longer in bounds while starting payload parsing");
            const uint32_t rootBlockOffset = static_cast<uint32_t>(tableStart - T4_XFILE_HEADER_SIZE - T4_XASSET_LIST_SIZE);
            for (uint32_t i = 0; i < report_.assetCount; ++i)
            {
                currentRootIndex_ = i;
                const size_t entry = tableStart + static_cast<size_t>(i) * T4_XASSET_SIZE;
                const uint32_t assetType = ReadU32LE(zone_, entry);
                const uint32_t rawPointer = ReadU32LE(zone_, entry + sizeof(uint32_t));
                const char *structType = T4StructForAssetType(assetType);
                if (!structType)
                {
                    // These types have no PC streaming schema in the reference reader.
                    if (assetType == 17)
                        return SetError("root GfxWorld type has no T4 structure mapping");
                    ++report_.deserializedTopLevelAssets;
                    continue;
                }
                const auto pointer = DecodeT4Pointer(rawPointer);
                if (assetType == 17)
                    report_.worldIndex = i;
                const uint32_t slotKey = T4PointerKey(T4_BLOCK_VIRTUAL, rootBlockOffset + i * T4_XASSET_SIZE + sizeof(uint32_t));
                if (!Handle(pointer, assetType, slotKey, 0))
                {
                    report_.payloadFileOffset = reader_.FileOffset();
                    report_.payloadBlockPositions = reader_.BlockPositions();
                    report_.unresolvedAssetReferences = reader_.UnresolvedAliases();
                    report_.unresolvedStringReferences = reader_.UnresolvedStrings();
                    return SetError(va("asset #%u (%s): %s", i, T4_ASSET_TYPE_NAMES[assetType], reader_.Error().empty() ? error_.c_str() : reader_.Error().c_str()));
                }
                ++report_.deserializedTopLevelAssets;
                if ((i + 1) % 16 == 0)
                    Com_Printf(CON_CHANNEL_SYSTEM,
                        "T4 payload progress: root %u/%u, nested assets %u, structs %u, stream 0x%zx\n",
                        i + 1, report_.assetCount, report_.deserializedAssets, report_.parsedStructs, reader_.FileOffset());
                if (assetType == 17)
                {
                    report_.payloadFileOffset = reader_.FileOffset();
                    report_.payloadBlockPositions = reader_.BlockPositions();
                    report_.unresolvedAssetReferences = reader_.UnresolvedAliases();
                    report_.unresolvedStringReferences = reader_.UnresolvedStrings();
                    if (!worldFound_)
                        return SetError("root GfxWorld entry was visited but its structure was not deserialized");
                    return true;
                }
            }
            report_.payloadFileOffset = reader_.FileOffset();
            report_.payloadBlockPositions = reader_.BlockPositions();
            report_.unresolvedAssetReferences = reader_.UnresolvedAliases();
            report_.unresolvedStringReferences = reader_.UnresolvedStrings();
            return SetError("no top-level GfxWorld asset was present in the parsed list");
        }

    private:
        bool SetError(const std::string &message)
        {
            if (error_.empty())
                error_ = message;
            return false;
        }

        bool CheckReader()
        {
            if (reader_.Failed())
                return SetError(reader_.Error());
            return true;
        }

        bool Evaluate(const char *expression, const std::vector<T4Frame> &frames, size_t owner, int64_t &value)
        {
            if (!EvaluateT4Expression(expression, frames, owner, value))
                return SetError(va("could not evaluate T4 schema expression '%s'", expression ? expression : ""));
            return true;
        }

        bool GetCount(const T4MemberRule &rule, const std::vector<T4Frame> &frames, size_t owner, size_t &count)
        {
            int64_t evaluated = 1;
            if (rule.count && !Evaluate(rule.count, frames, owner, evaluated))
                return false;
            if (evaluated < 0)
                evaluated = 0;
            if (evaluated > 16 * 1024 * 1024)
                return SetError(va("T4 array count %lld exceeds the 16M safety limit", static_cast<long long>(evaluated)));
            count = static_cast<size_t>(evaluated);
            return true;
        }

        bool ReadStruct(std::string_view typeName, uint32_t alignment, const std::vector<T4Frame> &outerFrames,
            T4Location &location, std::vector<uint8_t> &data)
        {
            const auto *type = FindT4Type(typeName);
            if (!type || !T4IsRecord(typeName))
                return SetError(va("T4 schema has no record layout for '%.*s'", static_cast<int>(typeName.size()), typeName.data()));
            if (!reader_.Allocate(alignment, location))
                return CheckReader();
            const t4schema::Rule *dynamicRule = nullptr;
            for (const auto &rule : t4schema::rules)
            {
                if (typeName == rule.type && rule.arraySize && !strstr(rule.member, "::"))
                {
                    dynamicRule = &rule;
                    break;
                }
            }
            if (!dynamicRule)
            {
                if (!reader_.Read(type->size, data))
                    return CheckReader();
                return true;
            }
            const t4schema::Member *arrayMember = nullptr;
            for (uint32_t i = 0; i < type->memberCount; ++i)
            {
                const auto &member = t4schema::members[type->memberStart + i];
                if (dynamicRule->member == std::string_view(member.name))
                {
                    arrayMember = &member;
                    break;
                }
            }
            if (!arrayMember)
                return SetError(va("dynamic T4 schema member '%s.%s' is missing", dynamicRule->type, dynamicRule->member));
            if (!reader_.Read(arrayMember->offset, data))
                return CheckReader();
            std::vector<T4Frame> frames = outerFrames;
            frames.push_back({std::string(typeName), data});
            int64_t countValue = 0;
            if (!Evaluate(dynamicRule->arraySize, frames, frames.size() - 1, countValue))
                return false;
            if (countValue < 0)
                countValue = 0;
            if (countValue > 16 * 1024 * 1024)
                return SetError("dynamic T4 struct exceeds the 16M element safety limit");
            const T4ResolvedType memberType = ResolveT4Type(arrayMember->type);
            if (T4IsRecord(memberType.base) && T4HasPointers(memberType.base) && static_cast<uint64_t>(countValue) > T4_MAX_DYNAMIC_RECORDS)
                return SetError(va("T4 dynamic record array %.*s.%s has implausible count %lld at root #%u, stream 0x%zx (prefix %02x %02x %02x %02x %02x %02x %02x %02x)",
                    static_cast<int>(typeName.size()), typeName.data(), arrayMember->name, static_cast<long long>(countValue), currentRootIndex_, reader_.FileOffset(),
                    data.size() > 0 ? data[0] : 0, data.size() > 1 ? data[1] : 0, data.size() > 2 ? data[2] : 0, data.size() > 3 ? data[3] : 0,
                    data.size() > 4 ? data[4] : 0, data.size() > 5 ? data[5] : 0, data.size() > 6 ? data[6] : 0, data.size() > 7 ? data[7] : 0));
            const uint64_t elemSize = static_cast<uint64_t>(T4TypeSize(memberType.base)) * T4DimensionProduct(memberType.arrayDimensions);
            const uint64_t total = static_cast<uint64_t>(arrayMember->offset) + static_cast<uint64_t>(countValue) * elemSize;
            if (total > T4_MAX_ARRAY_BYTES)
                return SetError("dynamic T4 struct exceeds the 256 MiB allocation safety limit");
            if (data.size() > total)
                data.resize(static_cast<size_t>(total));
            if (data.size() < total)
            {
                std::vector<uint8_t> rest;
                if (!reader_.Read(static_cast<size_t>(total) - data.size(), rest))
                    return CheckReader();
                data.insert(data.end(), rest.begin(), rest.end());
            }
            return true;
        }

        bool ProcessStruct(std::string_view typeName, const std::vector<uint8_t> &data, std::optional<T4Location> location,
            std::vector<T4Frame> &frames, const std::vector<T4Scope> &outerScopes)
        {
            const auto *type = FindT4Type(typeName);
            if (!type || !T4IsRecord(typeName))
                return SetError(va("attempted to process unsupported T4 record '%.*s'", static_cast<int>(typeName.size()), typeName.data()));
            if (frames.size() >= T4_MAX_STRUCT_NESTING)
                return SetError(va("T4 struct nesting exceeded %zu at root #%u, type %.*s, stream 0x%zx", T4_MAX_STRUCT_NESTING,
                    currentRootIndex_, static_cast<int>(typeName.size()), typeName.data(), reader_.FileOffset()));
            if (report_.parsedStructs >= T4_MAX_PARSED_STRUCTS)
                return SetError(va("T4 parsed struct budget exceeded %u at root #%u, type %.*s, stream 0x%zx", T4_MAX_PARSED_STRUCTS,
                    currentRootIndex_, static_cast<int>(typeName.size()), typeName.data(), reader_.FileOffset()));
            ++report_.parsedStructs;
            if (typeName == "GfxWorld")
            {
                worldFound_ = true;
                auto readField = [&data](const char *name, uint32_t &out)
                {
                    T4MemberLocation found;
                    int64_t value = 0;
                    if (!FindT4MemberRecursive(FindT4Type("GfxWorld"), name, 0, found)
                        || !ReadT4Scalar(found.member->type, data, found.offset, found.member, value) || value < 0 || value > UINT32_MAX)
                        return false;
                    out = static_cast<uint32_t>(value);
                    return true;
                };
                if (!readField("indexCount", report_.worldDeclaredIndexCount)
                    || !readField("surfaceCount", report_.worldDeclaredSurfaceCount)
                    || !readField("vertexCount", report_.worldDeclaredVertexCount))
                    return SetError("could not read GfxWorld index/surface/vertex count fields");
            }
            if (worldFound_ && typeName == "GfxSurface")
                ++report_.worldSurfaceCount;

            if (!T4HasPointers(typeName))
                return true;

            frames.push_back({std::string(typeName), data});
            const size_t frameIndex = frames.size() - 1;
            std::vector<T4Scope> scopes = outerScopes;
            scopes.push_back({std::string(typeName), "", frameIndex});
            const bool isUnion = strcmp(type->kind, "union") == 0;
            auto members = OrderedT4Members(type);
            if (isUnion)
            {
                const t4schema::Member *chosen = nullptr;
                const t4schema::Member *fallback = nullptr;
                for (const auto *member : members)
                {
                    size_t owner = frameIndex;
                    const auto rule = FindT4Rule(scopes, member->name, &owner);
                    if (rule.condition && strcmp(rule.condition, "never") == 0)
                        continue;
                    if (rule.condition)
                    {
                        int64_t condition = 0;
                        if (!Evaluate(rule.condition, frames, owner, condition))
                        {
                            frames.pop_back();
                            return false;
                        }
                        if (condition && !chosen)
                            chosen = member;
                    }
                    else if (!fallback)
                        fallback = member;
                }
                members.clear();
                if (chosen || fallback)
                    members.push_back(chosen ? chosen : fallback);
            }

            for (const auto *member : members)
            {
                const std::string name = member->name;
                const T4ResolvedType resolved = ResolveT4Type(member->type);
                const uint32_t pointerDepth = member->ptr + resolved.pointerDepth;
                const bool nestedPointerRecords = T4IsRecord(resolved.base) && T4HasPointers(resolved.base);
                if (pointerDepth == 0 && !nestedPointerRecords)
                    continue;

                size_t owner = frameIndex;
                const T4MemberRule rule = FindT4Rule(scopes, name, &owner);
                if (rule.condition)
                {
                    if (strcmp(rule.condition, "never") == 0)
                        continue;
                    int64_t condition = 0;
                    if (!Evaluate(rule.condition, frames, owner, condition))
                    {
                        frames.pop_back();
                        return false;
                    }
                    if (!condition)
                        continue;
                }

                const std::optional<T4Location> fieldLocation = location
                    ? std::optional<T4Location>{{location->block, location->offset + member->offset}}
                    : std::nullopt;
                if (pointerDepth == 0)
                {
                    size_t count = 1;
                    if (rule.arraySize)
                    {
                        int64_t arrayCount = 0;
                        if (!Evaluate(rule.arraySize, frames, owner, arrayCount))
                        {
                            frames.pop_back();
                            return false;
                        }
                        count = arrayCount < 0 ? 0 : static_cast<size_t>(arrayCount);
                    }
                    else
                    {
                        count = static_cast<size_t>(T4DimensionProduct(member->arr) * T4DimensionProduct(resolved.arrayDimensions));
                    }
                    if (count > 16 * 1024 * 1024)
                    {
                        frames.pop_back();
                        return SetError(va("embedded T4 array '%s.%s' exceeds the 16M safety limit", type->name, name.c_str()));
                    }
                    const uint32_t elementSize = T4TypeSize(resolved.base) * static_cast<uint32_t>(T4DimensionProduct(resolved.arrayDimensions));
                    std::vector<T4Scope> nestedScopes = scopes;
                    if (!member->anon)
                    {
                        for (auto &scope : nestedScopes)
                            scope.prefix = scope.prefix.empty() ? name : scope.prefix + "::" + name;
                    }
                    for (size_t i = 0; i < count; ++i)
                    {
                        const size_t dataOffset = member->offset + i * elementSize;
                        std::vector<uint8_t> subData;
                        if (dataOffset < data.size())
                        {
                            const size_t available = std::min<size_t>(elementSize, data.size() - dataOffset);
                            subData.assign(data.begin() + dataOffset, data.begin() + dataOffset + available);
                        }
                        subData.resize(elementSize, 0);
                        const auto subLocation = fieldLocation
                            ? std::optional<T4Location>{{fieldLocation->block, fieldLocation->offset + static_cast<uint32_t>(i * elementSize)}}
                            : std::nullopt;
                        if (!ProcessStruct(resolved.base, subData, subLocation, frames, nestedScopes))
                        {
                            frames.pop_back();
                            return false;
                        }
                    }
                    continue;
                }

                const size_t pointerSlots = static_cast<size_t>(T4DimensionProduct(member->arr));
                for (size_t slot = 0; slot < pointerSlots; ++slot)
                {
                    size_t rawOffset = member->offset + slot * sizeof(uint32_t);
                    if (rawOffset + sizeof(uint32_t) > data.size())
                    {
                        frames.pop_back();
                        return SetError(va("T4 pointer field '%s.%s[%zu]' exceeds its containing struct", type->name, name.c_str(), slot));
                    }
                    const uint32_t rawPointer = ReadU32LE(data, rawOffset);
                    T4MemberRule slotRule = rule;
                    if (pointerSlots > 1)
                    {
                        size_t arrayOwner = owner;
                        const T4MemberRule specific = FindT4Rule(scopes, name + "[" + std::to_string(slot) + "]", &arrayOwner);
                        if (specific.count)
                            slotRule.count = specific.count;
                    }
                    const auto slotLocation = fieldLocation
                        ? std::optional<T4Location>{{fieldLocation->block, fieldLocation->offset + static_cast<uint32_t>(slot * sizeof(uint32_t))}}
                        : std::nullopt;
                    const bool loaded = LoadPointer(DecodeT4Pointer(rawPointer), pointerDepth, resolved, *member, slotRule, owner, slotLocation, frames, type->name);
                    if (!loaded)
                    {
                        frames.pop_back();
                        return false;
                    }
                }
            }
            frames.pop_back();
            return CheckReader();
        }

        bool Handle(T4Pointer pointer, uint32_t assetType, uint32_t slotKey, uint32_t recursionDepth)
        {
            if (recursionDepth > 64)
                return SetError("T4 nested asset recursion exceeded 64 levels");
            if (pointer.kind == T4Pointer::Kind::Null)
                return true;
            if (pointer.kind == T4Pointer::Kind::Reference)
            {
                uint32_t existing = 0;
                if (!reader_.ResolveAlias(pointer, existing))
                    return true;
                return true;
            }
            uint32_t insertedKey = 0;
            if (pointer.kind == T4Pointer::Kind::Insert && !reader_.InsertAlias(insertedKey))
                return CheckReader();
            const char *structType = T4StructForAssetType(assetType);
            if (!structType)
                return SetError(va("T4 asset type %u has no PC schema", assetType));
            const auto *type = FindT4Type(structType);
            if (!type)
                return SetError(va("T4 schema does not define asset type %s", structType));

            bool temp = false;
            for (const auto &rule : t4schema::rules)
            {
                if (strcmp(rule.type, structType) == 0 && rule.block && strcmp(rule.block, "XFILE_BLOCK_TEMP") == 0)
                {
                    temp = true;
                    break;
                }
            }
            if (temp && !reader_.Push(T4_BLOCK_TEMP))
                return CheckReader();
            T4Location location;
            uint32_t alignment = type->align;
            for (const auto &schemaType : t4schema::types)
            {
                if (schemaType.name == std::string_view(structType) && schemaType.forceAlign)
                    alignment = schemaType.forceAlign;
            }
            if (!reader_.Allocate(std::max<uint32_t>(1, alignment), location))
                return CheckReader();
            std::vector<uint8_t> data;
            if (!ReadStructDataAfterAllocation(structType, data, {}))
            {
                if (temp) { reader_.Pop(); }
                return false;
            }
            if (temp && !reader_.Push(T4_BLOCK_VIRTUAL))
            {
                reader_.Pop();
                return CheckReader();
            }
            ++report_.deserializedAssets;
            const uint32_t assetId = report_.deserializedAssets;
            std::vector<T4Frame> frames;
            const bool parsed = ProcessStruct(structType, data, temp ? std::nullopt : std::optional<T4Location>(location), frames, {});
            if (temp)
            {
                reader_.Pop();
                reader_.Pop();
            }
            if (!parsed)
                return false;
            if (insertedKey)
                reader_.AddAlias(insertedKey, assetId);
            if (slotKey)
                reader_.AddAlias(slotKey, assetId);
            return true;
        }

        bool ReadStructDataAfterAllocation(std::string_view typeName, std::vector<uint8_t> &data, const std::vector<T4Frame> &frames)
        {
            const auto *type = FindT4Type(typeName);
            if (!type)
                return SetError("T4 struct layout is missing");
            const t4schema::Rule *dynamicRule = nullptr;
            for (const auto &rule : t4schema::rules)
                if (typeName == rule.type && rule.arraySize && !strstr(rule.member, "::")) { dynamicRule = &rule; break; }
            if (!dynamicRule)
                return reader_.Read(type->size, data) ? true : CheckReader();
            const t4schema::Member *arrayMember = nullptr;
            for (uint32_t i = 0; i < type->memberCount; ++i)
            {
                const auto &member = t4schema::members[type->memberStart + i];
                if (dynamicRule->member == std::string_view(member.name)) { arrayMember = &member; break; }
            }
            if (!arrayMember || !reader_.Read(arrayMember->offset, data))
                return CheckReader();
            std::vector<T4Frame> current = frames;
            current.push_back({std::string(typeName), data});
            int64_t count = 0;
            if (!Evaluate(dynamicRule->arraySize, current, current.size() - 1, count))
                return false;
            if (count < 0) count = 0;
            if (count > 16 * 1024 * 1024) return SetError("dynamic T4 struct element count exceeds safety limit");
            const T4ResolvedType memberType = ResolveT4Type(arrayMember->type);
            if (T4IsRecord(memberType.base) && T4HasPointers(memberType.base) && static_cast<uint64_t>(count) > T4_MAX_DYNAMIC_RECORDS)
                return SetError(va("T4 dynamic record array %.*s.%s has implausible count %lld at root #%u, stream 0x%zx (prefix %02x %02x %02x %02x %02x %02x %02x %02x)",
                    static_cast<int>(typeName.size()), typeName.data(), arrayMember->name, static_cast<long long>(count), currentRootIndex_, reader_.FileOffset(),
                    data.size() > 0 ? data[0] : 0, data.size() > 1 ? data[1] : 0, data.size() > 2 ? data[2] : 0, data.size() > 3 ? data[3] : 0,
                    data.size() > 4 ? data[4] : 0, data.size() > 5 ? data[5] : 0, data.size() > 6 ? data[6] : 0, data.size() > 7 ? data[7] : 0));
            const uint64_t total = static_cast<uint64_t>(arrayMember->offset) + static_cast<uint64_t>(count)
                * T4TypeSize(memberType.base) * T4DimensionProduct(memberType.arrayDimensions);
            if (total > T4_MAX_ARRAY_BYTES) return SetError("dynamic T4 struct exceeds the 256 MiB safety limit");
            if (total > data.size())
            {
                std::vector<uint8_t> tail;
                if (!reader_.Read(static_cast<size_t>(total) - data.size(), tail)) return CheckReader();
                data.insert(data.end(), tail.begin(), tail.end());
            }
            return true;
        }

        bool LoadPointer(T4Pointer pointer, uint32_t pointerDepth, const T4ResolvedType &resolved,
            const t4schema::Member &member, const T4MemberRule &rule, size_t owner,
            std::optional<T4Location> slot, std::vector<T4Frame> &frames, const char *ownerType)
        {
            if (pointer.kind == T4Pointer::Kind::Null)
                return true;

            const bool isString = (rule.flags & 1u) && resolved.base == "char";
            if (isString)
            {
                if (pointerDepth == 1)
                {
                    std::string value;
                    return reader_.ReadString(pointer, value) ? true : CheckReader();
                }
                if (pointer.kind != T4Pointer::Kind::Inline && pointer.kind != T4Pointer::Kind::Insert)
                    return true;
                size_t count = 1;
                if (!GetCount(rule, frames, owner, count)) return false;
                T4Location arrayLocation;
                std::vector<uint8_t> pointerData;
                if (!reader_.ReadArray(4, sizeof(uint32_t), count, arrayLocation, pointerData)) return CheckReader();
                for (size_t i = 0; i < count; ++i)
                {
                    std::string value;
                    if (!reader_.ReadString(DecodeT4Pointer(ReadU32LE(pointerData, i * sizeof(uint32_t))), value)) return CheckReader();
                }
                return true;
            }

            const std::optional<uint32_t> nestedAssetType = T4AssetTypeForStruct(resolved.base);
            if (nestedAssetType)
            {
                size_t count = 1;
                if (pointerDepth > 1 && !GetCount(rule, frames, owner, count)) return false;
                if (pointerDepth == 1)
                {
                    uint32_t key = 0;
                    if (slot)
                        key = T4PointerKey(slot->block, slot->offset);
                    return Handle(pointer, *nestedAssetType, key, 1);
                }
                if (pointer.kind != T4Pointer::Kind::Inline && pointer.kind != T4Pointer::Kind::Insert)
                    return true;
                T4Location arrayLocation;
                std::vector<uint8_t> pointerData;
                if (!reader_.ReadArray(4, sizeof(uint32_t), count, arrayLocation, pointerData)) return CheckReader();
                for (size_t i = 0; i < count; ++i)
                {
                    uint32_t key = T4PointerKey(arrayLocation.block, arrayLocation.offset + static_cast<uint32_t>(i * sizeof(uint32_t)));
                    if (!Handle(DecodeT4Pointer(ReadU32LE(pointerData, i * sizeof(uint32_t))), *nestedAssetType, key, 1)) return false;
                }
                return true;
            }

            if (pointer.kind == T4Pointer::Kind::Reference)
            {
                // Non-asset references point at an allocation that was already consumed.
                // Reusable model arrays are aliases and carry no new stream data.
                return true;
            }

            uint32_t insertedKey = 0;
            if (pointer.kind == T4Pointer::Kind::Insert && !reader_.InsertAlias(insertedKey)) return CheckReader();
            const bool changeBlock = rule.block != nullptr;
            if (changeBlock && !reader_.Push(T4BlockForName(rule.block))) return CheckReader();
            bool ok = true;
            size_t count = 1;
            if (!GetCount(rule, frames, owner, count))
                ok = false;
            if (ok && pointerDepth >= 2)
            {
                T4Location arrayLocation;
                std::vector<uint8_t> pointerData;
                if (!reader_.ReadArray(4, sizeof(uint32_t), count, arrayLocation, pointerData))
                    ok = CheckReader();
                else
                {
                    T4ResolvedType inner = resolved;
                    if (inner.pointerDepth)
                        --inner.pointerDepth;
                    for (size_t i = 0; i < count && ok; ++i)
                    {
                        if (!LoadPointer(DecodeT4Pointer(ReadU32LE(pointerData, i * sizeof(uint32_t))), pointerDepth - 1, inner,
                                member, T4MemberRule{nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, static_cast<uint8_t>(rule.flags & ~1u)}, owner, std::nullopt, frames, ownerType))
                            ok = false;
                    }
                }
            }
            else if (ok)
            {
                uint64_t dimensions = T4DimensionProduct(resolved.arrayDimensions) * T4DimensionProduct(member.pointeeArr);
                const uint64_t elementSize64 = T4TypeSize(resolved.base) * dimensions;
                if (elementSize64 > T4_MAX_ARRAY_BYTES || count > T4_MAX_ARRAY_BYTES / std::max<uint64_t>(1, elementSize64))
                    ok = SetError("T4 pointer payload exceeds the 256 MiB allocation safety limit");
                else
                {
                    uint32_t alignment = resolved.forcedAlignment ? resolved.forcedAlignment : T4TypeAlignment(resolved.base);
                    if (rule.allocAlign)
                    {
                        try { alignment = static_cast<uint32_t>(std::stoul(rule.allocAlign)); }
                        catch (...) { ok = SetError("invalid T4 schema allocation alignment"); }
                    }
                    T4Location dataLocation;
                    std::vector<uint8_t> arrayData;
                    if (ok && T4IsRecord(resolved.base) && count == 1)
                    {
                        const auto *recordType = FindT4Type(resolved.base);
                        bool dynamic = false;
                        for (const auto &typeRule : t4schema::rules)
                            if (resolved.base == typeRule.type && typeRule.arraySize) { dynamic = true; break; }
                        if (dynamic)
                        {
                            if (!reader_.Allocate(alignment, dataLocation))
                                ok = CheckReader();
                            else if (!ReadStructDataAfterAllocation(resolved.base, arrayData, frames))
                                ok = false;
                            else
                            {
                                std::vector<T4Frame> nestedFrames = frames;
                                if (!ProcessStruct(resolved.base, arrayData, dataLocation, nestedFrames, {})) ok = false;
                            }
                        }
                        else if (!recordType)
                            ok = SetError("missing T4 record schema");
                        else
                        {
                            if (!reader_.ReadArray(alignment, elementSize64, count, dataLocation, arrayData))
                                ok = CheckReader();
                            else
                            {
                                std::vector<T4Frame> nestedFrames = frames;
                                if (!ProcessStruct(resolved.base, arrayData, dataLocation, nestedFrames, {})) ok = false;
                            }
                        }
                    }
                    else if (ok)
                    {
                        if (!reader_.ReadArray(alignment, static_cast<size_t>(elementSize64), count, dataLocation, arrayData))
                            ok = CheckReader();
                        else if (!reader_.InRuntimeBlock() && T4IsRecord(resolved.base) && T4HasPointers(resolved.base)
                            && resolved.arrayDimensions.empty() && member.pointeeArr[0] == 0 && member.pointeeArr[1] == 0)
                        {
                            const size_t elementSize = T4TypeSize(resolved.base);
                            for (size_t i = 0; i < count && ok; ++i)
                            {
                                const size_t elementOffset = i * elementSize;
                                std::vector<uint8_t> element(arrayData.begin() + elementOffset, arrayData.begin() + elementOffset + elementSize);
                                std::vector<T4Frame> nestedFrames = frames;
                                const T4Location elementLocation{dataLocation.block, dataLocation.offset + static_cast<uint32_t>(elementOffset)};
                                if (!ProcessStruct(resolved.base, element, elementLocation, nestedFrames, {}))
                                    ok = false;
                            }
                        }
                        if (ok && worldFound_ && ownerType && strcmp(ownerType, "GfxWorld") == 0 && strcmp(member.name, "indices") == 0)
                        {
                            report_.worldIndices = arrayData;
                            report_.worldIndexCount = static_cast<uint32_t>(count);
                        }
                        if (ok && worldFound_ && ownerType && strcmp(ownerType, "GfxWorldVertexData") == 0 && strcmp(member.name, "vertices") == 0)
                        {
                            report_.worldVertices = arrayData;
                            report_.worldVertexCount = static_cast<uint32_t>(count);
                        }
                    }
                    if (ok && worldFound_ && ownerType && strcmp(ownerType, "GfxWorldDpvsStatic") == 0 && strcmp(member.name, "surfaces") == 0)
                    {
                        report_.worldSurfaces = arrayData;
                        report_.worldSurfaceCount = static_cast<uint32_t>(count);
                    }
                }
            }
            if (changeBlock && !reader_.Pop())
                ok = CheckReader();
            if (!ok)
                return false;
            if (insertedKey && slot && T4IsRecord(resolved.base))
                reader_.AddAlias(insertedKey, 0);
            return CheckReader();
        }

        bool ReadT4PathValue(std::string_view type, const std::vector<uint8_t> &data, std::string_view path, uint32_t &value)
        {
            int64_t v = 0;
            if (!ReadT4Path(type, data, path, v) || v < 0 || v > UINT32_MAX)
                return false;
            value = static_cast<uint32_t>(v);
            return true;
        }

        const std::vector<uint8_t> &zone_;
        T4ZoneReport &report_;
        std::string &error_;
        T4StreamReader reader_;
        bool worldFound_ = false;
        uint32_t currentRootIndex_ = UINT32_MAX;
    };

    bool DeserializeT4Payloads(const std::vector<uint8_t> &zone, T4ZoneReport &report, std::string &error)
    {
        T4PayloadParser parser(zone, report, error);
        return parser.ParseThroughGfxWorld();
    }

    bool BuildT4FastfilePath(const char *mapName, std::string &installPath, std::string &fastfilePath, std::string &error)
    {
        if (!DB_T4_ResolveInstallPath(installPath, error))
            return false;

        const char *language = Win_GetLanguage();
        if (!language || !language[0])
            language = "english";
        fastfilePath = installPath + "\\zone\\" + language + "\\" + mapName + ".ff";
        std::error_code filesystemError;
        if (!std::filesystem::is_regular_file(fastfilePath, filesystemError))
        {
            error = "required SSD fastfile is missing or unreadable: " + fastfilePath;
            return false;
        }
        return true;
    }

    void T4_WawPreview_f()
    {
        if (Cmd_Argc() != 2)
        {
            Com_Printf(CON_CHANNEL_DONT_FILTER, "Usage: wawpreview <T4 map name>\n");
            return;
        }

        const char *argument = Cmd_Argv(1);
        std::string mapName;
        if (!argument || !argument[0])
        {
            Com_Printf(CON_CHANNEL_ERROR, "wawpreview: map name is empty\n");
            return;
        }
        for (const unsigned char *p = reinterpret_cast<const unsigned char *>(argument); *p; ++p)
        {
            if (!((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') || (*p >= '0' && *p <= '9') || *p == '_'))
            {
                Com_Printf(CON_CHANNEL_ERROR, "wawpreview: only letters, numbers, and underscores are allowed\n");
                return;
            }
            mapName.push_back(static_cast<char>(*p >= 'A' && *p <= 'Z' ? *p + ('a' - 'A') : *p));
        }

        std::string installPath;
        std::string fastfilePath;
        std::string error;
        if (!BuildT4FastfilePath(mapName.c_str(), installPath, fastfilePath, error))
        {
            Com_PrintError(CON_CHANNEL_ERROR, "wawpreview: %s\n", error.c_str());
            return;
        }

        Com_Printf(CON_CHANNEL_SYSTEM, "T4 install root: %s\n", installPath.c_str());
        Com_Printf(CON_CHANNEL_SYSTEM, "Reading isolated WaW fastfile: %s\n", fastfilePath.c_str());
#if defined(KISAK_MP) || defined(KISAK_SP)
        const std::string worldAssetName = "maps/mp/" + mapName + ".d3dbsp";
        if (!DB_T4OatLoadZone(fastfilePath, worldAssetName, error))
        {
            Com_PrintError(CON_CHANNEL_ERROR, "wawpreview: OpenAssetTools T4 load failed: %s\n", error.c_str());
            return;
        }

        const T4OatGfxWorldView *worldView = DB_T4OatGetWorldView();
        if (!worldView)
        {
            Com_PrintError(CON_CHANNEL_ERROR, "wawpreview: OpenAssetTools loaded the Zone without an active GfxWorld view\n");
            return;
        }

        Com_Printf(CON_CHANNEL_SYSTEM,
            "OpenAssetTools T4 Zone loaded in memory: %zu registered assets; GfxWorld %s at %p.\n",
            worldView->assetCount, mapName.c_str(), static_cast<const void *>(worldView->world));
        Com_Printf(CON_CHANNEL_SYSTEM,
            "  GfxWorld arrays: vertices %u at %p, indices %u at %p, surfaces %u at %p, planes %u at %p, nodes %u at %p.\n",
            worldView->vertexCount, static_cast<const void *>(worldView->vertices),
            worldView->indexCount, static_cast<const void *>(worldView->indices),
            worldView->surfaceCount, static_cast<const void *>(worldView->surfaces),
            worldView->planeCount, static_cast<const void *>(worldView->planes),
            worldView->nodeCount, static_cast<const void *>(worldView->nodes));
        const T4OatMapProviderView *mapProviderView = DB_T4OatGetMapProviderView();
        if (mapProviderView && mapProviderView->clipMap)
        {
            Com_Printf(CON_CHANNEL_SYSTEM,
                "  T4 collision asset %s: %u planes, %u brushes, %u brush sides, %u nodes, %u leaves, %u leaf-brush nodes, %u leaf brushes, %u static-model placements.\n",
                mapProviderView->clipMapAssetName.c_str(), mapProviderView->planeCount, mapProviderView->brushCount,
                mapProviderView->brushSideCount, mapProviderView->nodeCount, mapProviderView->leafCount,
                mapProviderView->leafBrushNodeCount, mapProviderView->leafBrushCount, mapProviderView->staticModelCount);
            Com_Printf(CON_CHANNEL_SYSTEM,
                "  T4 terrain collision: %u vertices, %u brush vertices, %u triangle indices, %u triangles, %u borders, %u partitions, %u AABB trees; %u submodels.\n",
                mapProviderView->vertexCount, mapProviderView->brushVertexCount, mapProviderView->triangleIndexCount,
                mapProviderView->triangleCount, mapProviderView->borderCount, mapProviderView->partitionCount,
                mapProviderView->aabbTreeCount, mapProviderView->subModelCount);
        }
        else
        {
            Com_PrintError(CON_CHANNEL_ERROR,
                "  T4 collision asset for %s was not found in the retained Zone; the preview remains render-only.\n",
                mapName.c_str());
        }
        if (mapProviderView && mapProviderView->mapEnts)
        {
            Com_Printf(CON_CHANNEL_SYSTEM, "  T4 MapEnts asset %s: %u entity characters, %zu spawn entities.\n",
                mapProviderView->mapEntsAssetName.c_str(), mapProviderView->entityTextLength,
                mapProviderView->spawnPoints.size());
            std::map<std::string, size_t> spawnClassCounts;
            for (const T4OatSpawnPoint &spawn : mapProviderView->spawnPoints)
                ++spawnClassCounts[spawn.className];
            for (const auto &entry : spawnClassCounts)
                Com_Printf(CON_CHANNEL_SYSTEM, "    %s: %zu\n", entry.first.c_str(), entry.second);
            if (mapProviderView->hasSelectedSpawnPoint && mapProviderView->selectedSpawnIndex < mapProviderView->spawnPoints.size())
            {
                const T4OatSpawnPoint &spawn = mapProviderView->spawnPoints[mapProviderView->selectedSpawnIndex];
                Com_Printf(CON_CHANNEL_SYSTEM,
                    "  Deterministic spawn candidate [%u]: %s at [%.3f, %.3f, %.3f], angles [%.3f, %.3f, %.3f], team '%s', gametype '%s'.\n",
                    mapProviderView->selectedSpawnIndex, spawn.className.c_str(), spawn.origin[0], spawn.origin[1], spawn.origin[2],
                    spawn.angles[0], spawn.angles[1], spawn.angles[2], spawn.team.c_str(), spawn.gameType.c_str());
                if (mapProviderView->hasWorldBounds)
                {
                    Com_Printf(CON_CHANNEL_SYSTEM,
                        "  Candidate spawn is %s root collision model bounds [%.3f %.3f %.3f]..[%.3f %.3f %.3f].\n",
                        mapProviderView->selectedSpawnInsideWorldBounds ? "inside" : "outside",
                        mapProviderView->worldMins[0], mapProviderView->worldMins[1], mapProviderView->worldMins[2],
                        mapProviderView->worldMaxs[0], mapProviderView->worldMaxs[1], mapProviderView->worldMaxs[2]);
                }
            }
        }
        else
        {
            Com_PrintError(CON_CHANNEL_ERROR, "  T4 MapEnts asset for %s was not found in the retained Zone.\n", mapName.c_str());
        }
        bool rendererPrepared = false;
        try
        {
            rendererPrepared = R_T4Preview_SetWorld(worldView);
        }
        catch (const std::bad_alloc &)
        {
            Com_PrintError(CON_CHANNEL_ERROR, "wawmap: insufficient memory while preparing the T4 world geometry.\n");
        }
        if (!rendererPrepared)
        {
            Com_PrintError(CON_CHANNEL_ERROR, "wawpreview: failed to adapt T4 surfaces for the D3D9 preview renderer.\n");
            return;
        }
        Com_Printf(CON_CHANNEL_SYSTEM,
            "  OAT Zone and asset arrays remain owned by the adapter until another T4 Zone loads or the process exits; no IW3 assets were registered.\n");
        Com_Printf(CON_CHANNEL_SYSTEM,
            "  Collision and spawn data are inspected in their T4 structures only; IW3 CM/server/client registration and a CoD4 player simulation have not been started.\n");
        Com_Printf(CON_CHANNEL_SYSTEM, "  T4 geometry is queued for a separate D3D9 preview pass; this command does not start a playable WaW map.\n");
#else
        std::ifstream input(fastfilePath, std::ios::binary | std::ios::ate);
        if (!input)
        {
            Com_PrintError(CON_CHANNEL_ERROR, "wawmap: fastfile not found or unreadable: %s\n", fastfilePath.c_str());
            return;
        }

        const std::streamoff length = input.tellg();
        if (length < static_cast<std::streamoff>(T4_FASTFILE_HEADER_SIZE) || static_cast<uint64_t>(length) > T4_MAX_FILE_SIZE)
        {
            Com_PrintError(CON_CHANNEL_ERROR, "wawmap: fastfile size is invalid or exceeds 512 MiB\n");
            return;
        }
        input.seekg(0, std::ios::beg);
        std::vector<uint8_t> raw(static_cast<size_t>(length));
        if (!input.read(reinterpret_cast<char *>(raw.data()), static_cast<std::streamsize>(raw.size())))
        {
            Com_PrintError(CON_CHANNEL_ERROR, "wawmap: failed while reading fastfile bytes\n");
            return;
        }

        std::vector<uint8_t> zone;
        if (!DecompressT4Fastfile(raw, zone, error))
        {
            Com_PrintError(CON_CHANNEL_ERROR, "wawmap: %s\n", error.c_str());
            return;
        }

        T4ZoneReport report;
        report.decompressedBytes = zone.size();
        if (!ParseT4Root(zone, report, error))
        {
            Com_PrintError(CON_CHANNEL_ERROR, "wawmap: T4 root parse failed: %s\n", error.c_str());
            return;
        }

        Com_Printf(CON_CHANNEL_SYSTEM,
            "T4 v%u zone parsed: %zu bytes inflated (XFile dataSize %u, external %u), %u script strings, %u top-level assets.\n",
            T4_FASTFILE_VERSION, report.decompressedBytes, report.dataSize, report.externalSize, report.scriptStringCount, report.assetCount);
        Com_Printf(CON_CHANNEL_SYSTEM, "T4 block sizes [temp,runtime,large-runtime,physical-runtime,virtual,large,physical]: ");
        for (size_t i = 0; i < report.blockSizes.size(); ++i)
            Com_Printf(CON_CHANNEL_SYSTEM, "%s%u", i ? ", " : "", report.blockSizes[i]);
        Com_Printf(CON_CHANNEL_SYSTEM, "\n");

        for (size_t type = 0; type < report.assetTypeCounts.size(); ++type)
        {
            if (!report.assetTypeCounts[type])
                continue;
            Com_Printf(CON_CHANNEL_SYSTEM, "  %s: %u\n", T4_ASSET_TYPE_NAMES[type], report.assetTypeCounts[type]);
        }
        Com_Printf(CON_CHANNEL_SYSTEM,
            "T4 root table validated: %u inline, %u insert, %u reference, %u null asset pointers. Starting schema payload decoding through Castle GfxWorld.\n",
            report.inlinePointers, report.insertPointers, report.referencePointers, report.nullPointers);
        if (!DeserializeT4Payloads(zone, report, error))
        {
            Com_PrintError(CON_CHANNEL_ERROR, "wawmap: T4 payload decoding stopped: %s\n", error.c_str());
            Com_Printf(CON_CHANNEL_SYSTEM, "  consumed %zu of %zu decompressed bytes; parsed %u/%u top-level payloads, %u asset payloads, %u structs\n",
                report.payloadFileOffset, report.decompressedBytes, report.deserializedTopLevelAssets, report.assetCount,
                report.deserializedAssets, report.parsedStructs);
            Com_Printf(CON_CHANNEL_SYSTEM, "  block cursors [temp,runtime,large-runtime,physical-runtime,virtual,large,physical]: ");
            for (size_t i = 0; i < report.payloadBlockPositions.size(); ++i)
                Com_Printf(CON_CHANNEL_SYSTEM, "%s%u", i ? ", " : "", report.payloadBlockPositions[i]);
            Com_Printf(CON_CHANNEL_SYSTEM, "\n");
            return;
        }

        Com_Printf(CON_CHANNEL_SYSTEM,
            "T4 payloads deserialized through root GfxWorld #%u: %u/%u top-level assets, %u inline asset payloads, %u structs; cursor %zu/%zu bytes.\n",
            report.worldIndex, report.deserializedTopLevelAssets, report.assetCount, report.deserializedAssets,
            report.parsedStructs, report.payloadFileOffset, report.decompressedBytes);
        Com_Printf(CON_CHANNEL_SYSTEM,
            "  GfxWorld geometry: vertices %u/%u, indices %u/%u, surfaces %u/%u; decoded T4 bytes V/I/S = %zu/%zu/%zu\n",
            report.worldVertexCount, report.worldDeclaredVertexCount, report.worldIndexCount, report.worldDeclaredIndexCount,
            report.worldSurfaceCount, report.worldDeclaredSurfaceCount, report.worldVertices.size(), report.worldIndices.size(), report.worldSurfaces.size());
        Com_Printf(CON_CHANNEL_SYSTEM, "  unresolved asset aliases %u, unresolved string references %u; block positions [temp,runtime,large-runtime,physical-runtime,virtual,large,physical]: ",
            report.unresolvedAssetReferences, report.unresolvedStringReferences);
        for (size_t i = 0; i < report.payloadBlockPositions.size(); ++i)
            Com_Printf(CON_CHANNEL_SYSTEM, "%s%u", i ? ", " : "", report.payloadBlockPositions[i]);
        Com_Printf(CON_CHANNEL_SYSTEM, "\n");
        Com_PrintError(CON_CHANNEL_ERROR,
            "wawmap: original Castle payloads are decoded in memory, but no T4-to-IW3 world adapter, runtime asset registration, GPU buffers, or renderer handoff exists yet; no map was started.\n");
#endif
    }

    void T4_WawCollisionTest_f()
    {
        Com_Printf(CON_CHANNEL_SYSTEM, "wawcolltest: collision diagnostic command entered.\n");
        const int argumentCount = Cmd_Argc();
        Com_Printf(CON_CHANNEL_SYSTEM, "wawcolltest: command argument count %d.\n", argumentCount);
        if (argumentCount != 2)
        {
            Com_Printf(CON_CHANNEL_DONT_FILTER, "Usage: wawcolltest <T4 map name>\n");
            return;
        }

        const char *argument = Cmd_Argv(1);
        std::string mapName;
        if (!argument || !argument[0])
        {
            Com_PrintError(CON_CHANNEL_ERROR, "wawcolltest: map name is empty\n");
            return;
        }
        for (const unsigned char *p = reinterpret_cast<const unsigned char *>(argument); *p; ++p)
        {
            if (!((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') || (*p >= '0' && *p <= '9') || *p == '_'))
            {
                Com_PrintError(CON_CHANNEL_ERROR, "wawcolltest: only letters, numbers, and underscores are allowed\n");
                return;
            }
            mapName.push_back(static_cast<char>(*p >= 'A' && *p <= 'Z' ? *p + ('a' - 'A') : *p));
        }

#if defined(KISAK_MP) || defined(KISAK_SP)
        std::string installPath;
        std::string fastfilePath;
        std::string error;
        if (!BuildT4FastfilePath(mapName.c_str(), installPath, fastfilePath, error))
        {
            Com_PrintError(CON_CHANNEL_ERROR, "wawcolltest: %s\n", error.c_str());
            return;
        }
        Com_Printf(CON_CHANNEL_SYSTEM, "T4 collision test install root: %s\n", installPath.c_str());
        Com_Printf(CON_CHANNEL_SYSTEM, "Loading isolated T4 fastfile for native CM tests: %s\n", fastfilePath.c_str());
        const std::string worldAssetName = "maps/mp/" + mapName + ".d3dbsp";
        if (!DB_T4OatLoadZone(fastfilePath, worldAssetName, error))
        {
            Com_PrintError(CON_CHANNEL_ERROR, "wawcolltest: OpenAssetTools T4 load failed: %s\n", error.c_str());
            return;
        }
        const bool passed = DB_T4OatRunNativeCollisionTests(error);
        if (passed)
            Com_Printf(CON_CHANNEL_SYSTEM, "T4 native CM collision test completed: %s PASS\n", mapName.c_str());
        else
        {
            Com_PrintError(CON_CHANNEL_ERROR, "T4 native CM collision test completed: %s INCOMPLETE (%s)\n",
                mapName.c_str(), error.empty() ? "one or more native collision checks did not pass" : error.c_str());
        }
#else
        Com_PrintError(CON_CHANNEL_ERROR, "wawcolltest is available only in the KisakCOD MP build.\n");
#endif
    }

    void IW2_ToujaneCollisionTest_f()
    {
        char report[1024];
        Com_sprintf(report, sizeof(report), "IW2 native collision diagnostic invoked.\n");
        FS_WriteFile((char *)"iw2colltest_result.txt", report, (uint32_t)strlen(report));
        // The BSP loader's format flag is scoped to disk-BSP loading and can
        // be cleared after the server clipmap has been built. The clipmap's
        // retained native-collision flag is the authoritative runtime state.
        if (!cm.iw2Collision || cm.iw2TriangleCount <= 0)
        {
            Com_sprintf(report, sizeof(report),
                "IW2 native collision diagnostic unavailable: isIW2=%d iw2Collision=%d triangles=%d.\n",
                Com_IsIW2Bsp(), cm.iw2Collision, cm.iw2TriangleCount);
            FS_WriteFile((char *)"iw2colltest_result.txt", report, (uint32_t)strlen(report));
            Com_PrintError(CON_CHANNEL_ERROR,
                "iw2colltest: active collision map is not a loaded IW2 BSP with native collision triangles.\n");
            return;
        }

        // Research identified this authored TDM spawn as a clear terrain
        // sample in the retail BSP. Keep the sample in the opt-in diagnostic;
        // normal map loading and collision behavior remain data driven.
        const float spawn[3] = { 2324.0f, 482.0f, 51.0f };
        const float pointMins[3] = { 0.0f, 0.0f, 0.0f };
        const float pointMaxs[3] = { 0.0f, 0.0f, 0.0f };
        const float playerMins[3] = { -15.0f, -15.0f, 0.0f };
        const float playerMaxs[3] = { 15.0f, 15.0f, 70.0f };
        const float traceEnd[3] = { spawn[0], spawn[1], -2048.0f };
        const float groundedPosition[3] = { spawn[0], spawn[1], spawn[2] };
        const float belowGroundPosition[3] = { spawn[0], spawn[1], 30.0f };
        trace_t pointTrace{};
        trace_t playerTrace{};
        trace_t groundedTest{};
        trace_t embeddedTest{};

        CM_BoxTrace(&pointTrace, spawn, traceEnd, pointMins, pointMaxs, 0, CONTENTS_SOLID);
        CM_BoxTrace(&playerTrace, spawn, traceEnd, playerMins, playerMaxs, 0, CONTENTS_SOLID);
        CM_BoxTrace(&groundedTest, groundedPosition, groundedPosition,
            playerMins, playerMaxs, 0, CONTENTS_SOLID);
        CM_BoxTrace(&embeddedTest, belowGroundPosition, belowGroundPosition,
            playerMins, playerMaxs, 0, CONTENTS_SOLID);

        const bool pointHit = pointTrace.fraction < 1.0f && pointTrace.normal[2] > 0.7f;
        const bool playerHit = playerTrace.fraction < 1.0f && playerTrace.normal[2] > 0.7f;
        const bool spawnClear = !groundedTest.startsolid && !groundedTest.allsolid;
        const bool belowGroundBlocked = embeddedTest.startsolid || embeddedTest.allsolid;
        const bool passed = pointHit && playerHit && spawnClear && belowGroundBlocked;

        Com_sprintf(report, sizeof(report),
            "IW2 native collision diagnostic\n"
            "triangles=%u spawn=(%.2f %.2f %.2f)\n"
            "point_trace fraction=%.6f normalZ=%.3f hit=%d\n"
            "player_box_trace fraction=%.6f normalZ=%.3f hit=%d\n"
            "authored_spawn startsolid=%d allsolid=%d clear=%d\n"
            "below_ground startsolid=%d allsolid=%d blocked=%d\n"
            "result=%s\n",
            cm.iw2TriangleCount, spawn[0], spawn[1], spawn[2],
            pointTrace.fraction, pointTrace.normal[2], pointHit,
            playerTrace.fraction, playerTrace.normal[2], playerHit,
            groundedTest.startsolid, groundedTest.allsolid, spawnClear,
            embeddedTest.startsolid, embeddedTest.allsolid, belowGroundBlocked,
            passed ? "PASS" : "INCOMPLETE");
        FS_WriteFile((char *)"iw2colltest_result.txt", report, (uint32_t)strlen(report));
        Com_Printf(CON_CHANNEL_SYSTEM, "%s", report);
        if (passed)
            Com_Printf(CON_CHANNEL_SYSTEM, "iw2colltest: runtime IW2 point, player-box, and position tests PASS.\n");
        else
            Com_PrintError(CON_CHANNEL_ERROR,
                "iw2colltest: runtime IW2 collision checks INCOMPLETE (point=%d player=%d spawnClear=%d embeddedBlocked=%d).\n",
                pointHit, playerHit, spawnClear, belowGroundBlocked);
    }

    void T4_WawMap_f()
    {
#if defined(KISAK_MP) || defined(KISAK_SP)
        if (Cmd_Argc() != 2)
        {
            Com_Printf(CON_CHANNEL_DONT_FILTER, "Usage: wawmap <T4 map name>\n");
            return;
        }
        const char *argument = Cmd_Argv(1);
        std::string mapName;
        if (!argument || !argument[0])
        {
            Com_PrintError(CON_CHANNEL_ERROR, "wawmap: map name is empty\n");
            return;
        }
        for (const unsigned char *p = reinterpret_cast<const unsigned char *>(argument); *p; ++p)
        {
            if (!((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') || (*p >= '0' && *p <= '9') || *p == '_'))
            {
                Com_PrintError(CON_CHANNEL_ERROR, "wawmap: only letters, numbers, and underscores are allowed\n");
                return;
            }
            mapName.push_back(static_cast<char>(*p >= 'A' && *p <= 'Z' ? *p + ('a' - 'A') : *p));
        }
        const auto mapKind = T4ClassifyRetailMap(mapName);
        const MapSessionDescriptor &existingSession = DB_GetMapSessionDescriptor();
#ifndef KISAK_MP
        if (existingSession.active && existingSession.mapName != mapName)
        {
            Com_PrintError(CON_CHANNEL_ERROR,
                "wawmap: leave the active T4 session before selecting another T4 map.\n");
            return;
        }
#endif

        std::string installPath;
        std::string fastfilePath;
        std::string error;
        if (!BuildT4FastfilePath(mapName.c_str(), installPath, fastfilePath, error))
        {
            Com_PrintError(CON_CHANNEL_ERROR, "wawmap: %s\n", error.c_str());
            return;
        }
#ifdef KISAK_MP
        if (existingSession.active && existingSession.mapName != mapName)
        {
            const std::string savedGametype = existingSession.savedGameplayGametype;
            Com_Printf(CON_CHANNEL_SYSTEM, "wawmap: switching from %s to %s\n",
                existingSession.mapName.c_str(), mapName.c_str());
            // The old map owns assets still referenced by the game and renderer.
            Com_ShutdownInternal("EXE_SERVERQUIT");
            R_SyncRenderThread();
            R_T4Preview_Shutdown();
            DB_T4OatReleaseNativeCollision();
            DB_IW4OatReleaseNativeCollision();
            DB_T4OatShutdown();
            if (!savedGametype.empty())
                Dvar_SetStringByName("g_gametype", savedGametype.c_str());
        }
#endif
        // Campaign worlds live under maps/<name>; MP and Zombies worlds live
        // under maps/mp/<name>. Keep the original T4 asset path so OAT selects
        // the matching GfxWorld, clipMap, and MapEnts from the retail zone.
        const std::string worldAssetName = (mapKind == T4RetailMapKind::Campaign ? "maps/" : "maps/mp/")
            + mapName + ".d3dbsp";
        Com_Printf(CON_CHANNEL_SYSTEM, "wawmap: resolved World at War asset root %s\n", installPath.c_str());
        Com_Printf(CON_CHANNEL_SYSTEM, "wawmap: loading T4 map provider from %s\n", fastfilePath.c_str());
        if (!DB_T4OatLoadZone(fastfilePath, worldAssetName, error))
        {
            Com_PrintError(CON_CHANNEL_ERROR, "wawmap: OpenAssetTools T4 load failed: %s\n", error.c_str());
            return;
        }
        const T4OatGfxWorldView *worldView = DB_T4OatGetWorldView();
        const T4OatMapProviderView *mapView = DB_T4OatGetMapProviderView();
        if (!worldView || !mapView || !mapView->clipMap || !mapView->mapEnts)
        {
            Com_PrintError(CON_CHANNEL_ERROR,
                "wawmap: the selected T4 Zone is missing GfxWorld, clipMap, or MapEnts data.\n");
            return;
        }
#ifdef KISAK_SP
        if (mapName != "nazi_zombie_prototype")
        {
            Com_PrintError(CON_CHANNEL_ERROR,
                "wawmap: the SP runtime currently accepts only nazi_zombie_prototype.\n");
            return;
        }
        const bool coop = true;
#else
        // The existing T4 co-op-capable MP bootstrap already owns the original
        // entity strings, T4 script source, path data, and actor integration.
        // Campaign missions use that shared gameplay path while their mission
        // scripts and authored entities remain authoritative.
        const bool coop = mapKind == T4RetailMapKind::Zombies || mapKind == T4RetailMapKind::Campaign;
#endif
        if (!coop && mapView->clipMapAssetName.find("maps/mp/") != 0)
        {
            Com_PrintError(CON_CHANNEL_ERROR, "wawmap: this SP/co-op map has no supported gameplay context.\n");
            return;
        }
        const dvar_s *gameType = Dvar_FindVar("g_gametype");
#ifdef KISAK_MP
        const char *campaignRestoreGametype = SV_GetIW3CampaignCoopRestoreGametype();
#else
        const char *campaignRestoreGametype = nullptr;
#endif
        const std::string savedGametype = campaignRestoreGametype
            ? campaignRestoreGametype
            : gameType && gameType->current.string ? gameType->current.string : "war";
        if (!(coop ? DB_T4OatSelectCoopGameplaySession(mapName, savedGametype,
                       mapKind == T4RetailMapKind::Campaign, error)
                   : DB_T4OatSelectIW3GameplaySession(mapName, savedGametype, error)))
        {
            Com_PrintError(CON_CHANNEL_ERROR, "wawmap: could not select T4 world + IW3 gameplay: %s\n", error.c_str());
            return;
        }

        // Select the hybrid T4/IW3 session before building provider geometry.
        // This enables access to original WaW raw scripts in the dependent T4
        // zones, so data-driven dynamic models such as destroyed barrel states
        // are prepared alongside the map's original placements.
        if (!R_T4Preview_SetWorld(worldView))
        {
            Com_PrintError(CON_CHANNEL_ERROR, "wawmap: renderer adapter could not prepare the T4 world.\n");
            DB_ClearMapSessionDescriptor();
            return;
        }

        // Prepare the native HUD resource before SV_SpawnServer starts the
        // remote loading screen and its concurrently running render thread.
        std::string minimapImage;
        float minimapCorners[2][2]{}, minimapRange = 0.0f;
        if (DB_T4OatGetMinimap(minimapImage, minimapCorners, minimapRange))
        {
            if (!R_T4Preview_GetHudImage(minimapImage.c_str()))
                Com_PrintWarning(CON_CHANNEL_SYSTEM, "T4 minimap '%s' could not be prepared for the native HUD.\n", minimapImage.c_str());
        }
        else
        {
            Com_PrintWarning(CON_CHANNEL_SYSTEM, "T4 minimap metadata or image is missing for %s; using the existing HUD fallback.\n", mapName.c_str());
        }

        // Effect materials and their original shaders must be prepared before
        // the loading-screen thread takes ownership of the renderer.
        R_T4Preview_PrepareEffects();

        // Castle's native TDM spawn entities are installed in the IW3 gameplay
        // compatibility view, so start the CoD4 team-deathmatch gametype.
        if (coop)
        {
            Com_Printf(CON_CHANNEL_SYSTEM, "Map session providers selected: world=T4 (%s); gameplay=T4 co-op bootstrap (experimental). Original Zombies scripts are required.\n", mapName.c_str());
            Com_PrintWarning(CON_CHANNEL_SYSTEM, "T4 co-op player stats are session-only; WaW profile persistence is not implemented.\n");
        }
        else
        {
            Dvar_SetStringByName("g_gametype", "war");
            Com_Printf(CON_CHANNEL_SYSTEM,
                "Map session providers selected: world=T4 (%s); gameplay=IW3 (war team deathmatch); original T4 MapEnts retained through an IW3-compatible MapEnts view.\n",
                mapName.c_str());
        }
        char serverMapName[64];
        I_strncpyz(serverMapName, mapName.c_str(), sizeof(serverMapName));
#ifdef KISAK_MP
        SV_SpawnServer(serverMapName);
#else
        SV_SpawnServer(serverMapName, 0);
#endif
        if (SV_Loaded())
        {
#ifdef KISAK_MP
            const connstate_t localConnectionState = CL_GetLocalClientConnectionState(0);
            if (localConnectionState < CA_CONNECTING)
            {
                Com_Printf(CON_CHANNEL_SYSTEM,
                    "T4 multiplayer server reached SS_GAME for %s; starting a loopback CoD4 client connection.\n",
                    mapName.c_str());
                Cbuf_AddText(0, "connect 127.0.0.1\n");
            }
            else
            {
                Com_Printf(CON_CHANNEL_SYSTEM,
                    "T4 multiplayer server reached SS_GAME for %s; reusing local client connection attempt (state %d).\n",
                    mapName.c_str(), localConnectionState);
            }
#else
            Com_Printf(CON_CHANNEL_SYSTEM,
                "T4 SP server reached SS_GAME for %s; the SP runtime owns player and actor gameplay.\n",
                mapName.c_str());
#endif
        }
        else
        {
            Com_PrintError(CON_CHANNEL_ERROR,
                "wawmap: SV_SpawnServer returned without SS_GAME; no local client connection was requested.\n");
        }
#else
        Com_PrintError(CON_CHANNEL_ERROR, "wawmap is not available in this runtime build.\n");
#endif
    }

    void T4_WawHost_f()
    {
        T4_WawMap_f();
    }

    void IW4_ZoneLoad_f()
    {
#if defined(KISAK_MP) || defined(KISAK_SP)
        if (Cmd_Argc() != 2)
        {
            Com_Printf(CON_CHANNEL_DONT_FILTER, "Usage: iw4zone <multiplayer-map>\n");
            return;
        }
        if (DB_IsT4WorldSession() || DB_IsIW4WorldSession())
        {
            Com_PrintError(CON_CHANNEL_ERROR,
                "iw4zone: unload the active external-world session before replacing its provider-owned map\n");
            return;
        }
        std::string mapName;
        const char *argument = Cmd_Argv(1);
        if (!argument || !argument[0])
        {
            Com_PrintError(CON_CHANNEL_ERROR, "iw4zone: map name is empty\n");
            return;
        }
        for (const unsigned char *p = reinterpret_cast<const unsigned char *>(argument); *p; ++p)
        {
            if (!((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z')
                || (*p >= '0' && *p <= '9') || *p == '_'))
            {
                Com_PrintError(CON_CHANNEL_ERROR, "iw4zone: use a map token containing only letters, numbers, and underscores\n");
                return;
            }
            mapName.push_back(static_cast<char>(*p >= 'A' && *p <= 'Z' ? *p + ('a' - 'A') : *p));
        }
        const dvar_s *rootDvar = Dvar_FindVar("fs_iw4path");
        const char *rootValue = rootDvar && rootDvar->current.string ? rootDvar->current.string : nullptr;
        if (!rootValue || !rootValue[0])
        {
            Com_PrintError(CON_CHANNEL_ERROR, "iw4zone: fs_iw4path is not configured\n");
            return;
        }
        const std::filesystem::path fastfile = std::filesystem::path(rootValue)
            / "zone" / "english" / (mapName + ".ff");
        const std::string worldAsset = (DB_IsIW4CampaignMap(mapName.c_str()) ? "maps/" : "maps/mp/") + mapName + ".d3dbsp";
        std::string error;
        R_SyncRenderThread();
        if (!DB_IW4OatLoadZone(fastfile.string(), worldAsset, error))
        {
            Com_PrintError(CON_CHANNEL_ERROR, "iw4zone: %s\n", error.c_str());
            return;
        }
        const IW4OatMapView *view = DB_IW4OatGetMapView();
        if (!view)
        {
            Com_PrintError(CON_CHANNEL_ERROR, "iw4zone: provider returned no active IW4MS map view\n");
            return;
        }
        if (!R_IW4Preview_SetWorld(view))
        {
            Com_PrintError(CON_CHANNEL_ERROR, "iw4zone: provider-aware geometry preparation failed\n");
            DB_IW4OatShutdown();
            return;
        }
        Com_Printf(CON_CHANNEL_SYSTEM,
            "iw4zone: loaded IW4MS world '%s' (%u vertices, %u indices, %u surfaces); assets remain provider-owned.\n",
            view->worldAssetName.c_str(), view->vertexCount, view->indexCount, view->surfaceCount);
#else
        Com_PrintError(CON_CHANNEL_ERROR, "iw4zone is unavailable in this runtime build.\n");
#endif
    }

    void IW4_Map_f()
    {
#ifdef KISAK_MP
        if (Cmd_Argc() != 2)
        {
            Com_Printf(CON_CHANNEL_DONT_FILTER, "Usage: iw4map <map>\n");
            return;
        }
        std::string mapName;
        const char *argument = Cmd_Argv(1);
        if (!argument || !argument[0])
        {
            Com_PrintError(CON_CHANNEL_ERROR, "iw4map: map name is empty\n");
            return;
        }
        for (const unsigned char *p = reinterpret_cast<const unsigned char *>(argument); *p; ++p)
        {
            if (!((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z')
                || (*p >= '0' && *p <= '9') || *p == '_'))
            {
                Com_PrintError(CON_CHANNEL_ERROR, "iw4map: invalid map token\n");
                return;
            }
            mapName.push_back(static_cast<char>(*p >= 'A' && *p <= 'Z' ? *p + ('a' - 'A') : *p));
        }
        const bool campaign = DB_IsIW4CampaignMap(mapName.c_str());
        if (!campaign && mapName != "mp_rust" && mapName != "mp_highrise")
        {
            Com_PrintError(CON_CHANNEL_ERROR, "iw4map: supported IW4 destinations are roadkill, mp_rust, and mp_highrise\n");
            return;
        }

        const dvar_s *rootDvar = Dvar_FindVar("fs_iw4path");
        const char *rootValue = rootDvar && rootDvar->current.string ? rootDvar->current.string : nullptr;
        if (!rootValue || !rootValue[0])
        {
            Com_PrintError(CON_CHANNEL_ERROR, "iw4map: fs_iw4path is not configured\n");
            return;
        }
        const std::filesystem::path installRoot(rootValue);
        const std::filesystem::path fastfile = installRoot / "zone" / "english" / (mapName + ".ff");
        const std::filesystem::path common = installRoot / "zone" / "english" / (campaign ? "common.ff" : "common_mp.ff");
        const std::filesystem::path codePost = installRoot / "zone" / "english" / (campaign ? "code_post_gfx.ff" : "code_post_gfx_mp.ff");
        std::error_code assetError;
        const auto exists = [&](const std::filesystem::path &path)
        {
            return std::filesystem::is_regular_file(path, assetError);
        };
        if (!exists(fastfile) || !exists(common) || !exists(codePost))
        {
            Com_PrintError(CON_CHANNEL_ERROR, "iw4map: %s or required IW4 dependencies are missing under %s\n",
                mapName.c_str(), rootValue);
            return;
        }

        const MapSessionDescriptor previous = DB_GetMapSessionDescriptor();
        if (previous.active && (previous.worldProvider == MapWorldProvider::T4 || previous.worldProvider == MapWorldProvider::IW4))
        {
            Com_Printf(CON_CHANNEL_SYSTEM, "iw4map: releasing previous %s world '%s' before loading %s.\n",
                previous.worldProvider == MapWorldProvider::T4 ? "T4" : "IW4", previous.mapName.c_str(), mapName.c_str());
            Com_ShutdownInternal("EXE_SERVERQUIT");
            R_SyncRenderThread();
            R_T4Preview_Shutdown();
            DB_T4OatReleaseNativeCollision();
            DB_IW4OatReleaseNativeCollision();
            DB_T4OatShutdown();
            Dvar_SetStringByName("g_gametype", previous.savedGameplayGametype.empty() ? "war" : previous.savedGameplayGametype.c_str());
        }
        else
        {
            R_SyncRenderThread();
        }

        const std::string worldAsset = (DB_IsIW4CampaignMap(mapName.c_str()) ? "maps/" : "maps/mp/") + mapName + ".d3dbsp";
        std::string error;
        if (!DB_IW4OatLoadZone(fastfile.string(), worldAsset, error))
        {
            Com_PrintError(CON_CHANNEL_ERROR, "iw4map: IW4MS loading failed: %s\n", error.c_str());
            return;
        }
        const IW4OatMapView *view = DB_IW4OatGetMapView();
        if (!view || !view->world || !view->clipMap || !view->mapEnts || (campaign ? view->iw4CampaignEntityText.empty() : view->iw3TdmEntityText.empty()))
        {
            DB_IW4OatShutdown();
            Com_PrintError(CON_CHANNEL_ERROR, "iw4map: %s is missing world, collision or required map entities\n",
                mapName.c_str());
            return;
        }
        const dvar_s *gameType = Dvar_FindVar("g_gametype");
        const char *campaignRestoreGametype = SV_GetIW3CampaignCoopRestoreGametype();
        const std::string savedGametype = campaignRestoreGametype
            ? campaignRestoreGametype
            : gameType && gameType->current.string ? gameType->current.string : "war";
        if (!DB_IW4OatSelectIW3GameplaySession(mapName, savedGametype, error))
        {
            DB_IW4OatShutdown();
            Com_PrintError(CON_CHANNEL_ERROR, "iw4map: IW4 session selection failed: %s\n", error.c_str());
            return;
        }
        if (!R_IW4Preview_SetWorld(view))
        {
            DB_ClearMapSessionDescriptor();
            DB_IW4OatShutdown();
            Com_PrintError(CON_CHANNEL_ERROR, "iw4map: gameplay-scene renderer preparation failed for %s\n", mapName.c_str());
            return;
        }
        // Drain the preview upload before CoD4's synchronous gametype script
        // precaches XModels against its native MP asset database.
        R_SyncRenderThread();

        if (!campaign)
            R_T4Preview_GetHudImage(("compass_map_" + mapName).c_str());
        Dvar_SetStringByName("g_gametype", campaign ? "coop" : "war");
        const auto &entityText = campaign ? view->iw4CampaignEntityText : view->iw3TdmEntityText;
        Com_Printf(CON_CHANNEL_SERVER,
            "IW4 map bootstrap: world=IW4MS(%s), collision=IW4MS->IW3 typed adapter, gameplay=%s; %u validated world surfaces, %u collision brushes, %u entity blocks.\n",
            mapName.c_str(), campaign ? "IW4 campaign" : "CoD4 war", view->surfaceCount, view->collisionCounts.brushes,
            static_cast<unsigned int>(std::count(entityText.begin(), entityText.end(), '{')));
        SV_SpawnServer(mapName.data());
        if (!SV_Loaded())
        {
            Com_PrintError(CON_CHANNEL_ERROR, "iw4map: server did not reach SS_GAME for %s\n", mapName.c_str());
            return;
        }
        const connstate_t localState = CL_GetLocalClientConnectionState(0);
        if (localState < CA_CONNECTING)
        {
            Com_Printf(CON_CHANNEL_SERVER,
                "IW4 map bootstrap: SS_GAME reached; starting a loopback CoD4 client connection to %s.\n", mapName.c_str());
            Cbuf_AddText(0, campaign ? "connect localhost\n" : "connect 127.0.0.1\n");
        }
        else
        {
            Com_Printf(CON_CHANNEL_SERVER,
                "IW4 map bootstrap: retaining local client connection state %d for %s.\n", localState, mapName.c_str());
        }
#else
        Com_PrintError(CON_CHANNEL_ERROR, "iw4map is available only in the unified MP runtime\n");
#endif
    }
}

bool DB_T4_ResolveInstallPath(std::string &installPath, std::string &error)
{
    const dvar_s *pathDvar = Dvar_FindVar("fs_wawpath");
    const char *configuredPath = pathDvar ? pathDvar->current.string : nullptr;
    if (!configuredPath || !configuredPath[0])
    {
        error = "World at War asset root is not configured; set fs_wawpath with --wawpath or "
            "[GamePaths] WaWRoot in unified-install-paths.ini";
        return false;
    }

    installPath = std::filesystem::path(configuredPath).lexically_normal().string();
    const std::filesystem::path root(installPath);
    std::error_code filesystemError;
    if (!std::filesystem::is_directory(root, filesystemError) || filesystemError)
    {
        error = "World at War asset root is missing or unreadable: " + installPath;
        return false;
    }

    const std::filesystem::path requiredFiles[] = {
        root / "zone" / "english" / "ui.ff",
        root / "zone" / "english" / "common.ff",
        root / "zone" / "english" / "code_post_gfx_mp.ff"
    };
    for (const std::filesystem::path &required : requiredFiles)
    {
        filesystemError.clear();
        if (!std::filesystem::is_regular_file(required, filesystemError) || filesystemError)
        {
            error = "World at War asset root '" + installPath + "' is missing required file: " + required.string();
            return false;
        }
    }

    const std::filesystem::path mainPath = root / "main";
    filesystemError.clear();
    if (!std::filesystem::is_directory(mainPath, filesystemError) || filesystemError)
    {
        error = "World at War asset root has no main archive folder: " + mainPath.string();
        return false;
    }
    bool hasIwdArchive = false;
    std::filesystem::directory_iterator entry(mainPath, filesystemError), end;
    for (; !filesystemError && entry != end; entry.increment(filesystemError))
    {
        std::error_code fileError;
        if (entry->is_regular_file(fileError) && !fileError && _stricmp(entry->path().extension().string().c_str(), ".iwd") == 0)
        {
            hasIwdArchive = true;
            break;
        }
    }
    if (filesystemError || !hasIwdArchive)
    {
        error = "World at War asset root '" + installPath + "' has no readable .iwd archives in its main folder";
        return false;
    }
    return true;
}

void T4_RegisterCommands()
{
    static bool registered = false;
    static cmd_function_s wawmapCommand{};
    static cmd_function_s wawpreviewCommand{};
    static cmd_function_s wawcolltestCommand{};
    static cmd_function_s iw2colltestCommand{};
    static cmd_function_s iw4zoneCommand{};
    static cmd_function_s iw4mapCommand{};
    static cmd_function_s wawhostCommand{};
#ifdef KISAK_MP
    static cmd_function_s wawbarreltestCommand{};
#endif
    if (registered)
        return;

    std::string defaultInstallPath;
    std::string pathError;
    if (!DB_T4_ResolveInstallPath(defaultInstallPath, pathError))
        Com_PrintWarning(CON_CHANNEL_SYSTEM, "World at War asset path setup: %s\n", pathError.c_str());
    Dvar_RegisterString("fs_wawpath", defaultInstallPath.c_str(), DVAR_NOFLAG,
        "World at War game-content root selected by the unified host.");
    Dvar_RegisterString("fs_iw4path",
        "", DVAR_NOFLAG,
        "Modern Warfare 2 Steam asset root for the IW4MS world provider.");
    Cmd_AddCommandInternal("wawmap", T4_WawMap_f, &wawmapCommand);
    Cmd_AddCommandInternal("wawpreview", T4_WawPreview_f, &wawpreviewCommand);
    Cmd_AddCommandInternal("wawcolltest", T4_WawCollisionTest_f, &wawcolltestCommand);
    Cmd_AddCommandInternal("iw2colltest", IW2_ToujaneCollisionTest_f, &iw2colltestCommand);
    Cmd_AddCommandInternal("iw4zone", IW4_ZoneLoad_f, &iw4zoneCommand);
    Cmd_AddCommandInternal("iw4map", IW4_Map_f, &iw4mapCommand);
    Cmd_AddCommandInternal("wawhost", T4_WawHost_f, &wawhostCommand);
#ifdef KISAK_MP
    Cmd_AddCommandInternal("wawbarreltest", G_T4Barrels_DevTest, &wawbarreltestCommand);
#endif
    registered = true;
}
