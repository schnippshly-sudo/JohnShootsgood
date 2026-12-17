#pragma once

#include "r_material.h"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>

namespace MaterialNativeContracts
{
struct TechniqueStorageLayout
{
    size_t passArrayBytes;
    size_t stateMapsOffset;
    size_t nameOffset;
    size_t totalBytes;
};

inline bool AddSize(size_t left, size_t right, size_t *result)
{
    if (!result || right > (std::numeric_limits<size_t>::max)() - left)
        return false;
    *result = left + right;
    return true;
}

inline bool MultiplySize(size_t count, size_t stride, size_t *result)
{
    if (!result || (stride && count > (std::numeric_limits<size_t>::max)() / stride))
        return false;
    *result = count * stride;
    return true;
}

template <typename T>
inline bool CalculateArrayStorageBytes(size_t count, uint32_t *bytes)
{
    size_t total = 0;
    if (!bytes || !MultiplySize(count, sizeof(T), &total) || total > UINT32_MAX)
        return false;
    *bytes = static_cast<uint32_t>(total);
    return true;
}

template <typename T>
inline bool CalculateRecordWithTailBytes(size_t tailBytes, uint32_t *bytes)
{
    size_t total = 0;
    if (!bytes || !AddSize(sizeof(T), tailBytes, &total) || total > UINT32_MAX)
        return false;
    *bytes = static_cast<uint32_t>(total);
    return true;
}

template <typename T, typename Allocate>
T *AllocateRecordWithTail(size_t tailBytes, Allocate &&allocate)
{
    uint32_t bytes = 0;
    if (!CalculateRecordWithTailBytes<T>(tailBytes, &bytes))
        return nullptr;
    return static_cast<T *>(allocate(bytes));
}

template <typename T, typename Allocate>
T *AllocateArray(size_t count, Allocate &&allocate)
{
    uint32_t bytes = 0;
    if (!CalculateArrayStorageBytes<T>(count, &bytes))
        return nullptr;
    return static_cast<T *>(allocate(bytes));
}

struct LayeredMaterialStorageLayout
{
    size_t textureOffset;
    size_t textureBytes;
    size_t constantOffset;
    size_t constantBytes;
    size_t nameOffset;
    size_t totalBytes;
};

inline bool CalculateLayeredMaterialStorageLayout(
    size_t textureCount,
    size_t constantCount,
    size_t nameBytes,
    LayeredMaterialStorageLayout *layout)
{
    if (!layout || nameBytes == 0)
        return false;

    uint32_t textureBytes = 0;
    uint32_t constantBytes = 0;
    if (!CalculateArrayStorageBytes<MaterialTextureDef>(textureCount, &textureBytes) ||
        !CalculateArrayStorageBytes<MaterialConstantDef>(constantCount, &constantBytes))
    {
        return false;
    }

    size_t constantOffset = 0;
    if (!AddSize(sizeof(Material), textureBytes, &constantOffset))
        return false;
    size_t nameOffset = 0;
    if (!AddSize(constantOffset, constantBytes, &nameOffset))
        return false;
    size_t totalBytes = 0;
    if (!AddSize(nameOffset, nameBytes, &totalBytes) || totalBytes > UINT32_MAX)
        return false;

    layout->textureOffset = sizeof(Material);
    layout->textureBytes = textureBytes;
    layout->constantOffset = constantOffset;
    layout->constantBytes = constantBytes;
    layout->nameOffset = nameOffset;
    layout->totalBytes = totalBytes;
    return true;
}

inline bool CalculateTechniqueStorageLayout(uint16_t passCount, size_t nameBytes, TechniqueStorageLayout *layout)
{
    if (!layout || passCount == 0 || nameBytes == 0 ||
        static_cast<size_t>(passCount) > (std::numeric_limits<size_t>::max)() / sizeof(MaterialPass))
    {
        return false;
    }

    const size_t passArrayBytes = sizeof(MaterialPass) * passCount;
    size_t stateMapsOffset = 0;
    if (!AddSize(offsetof(MaterialTechnique, passArray), passArrayBytes, &stateMapsOffset))
        return false;

    const size_t stateMapBytes = sizeof(MaterialStateMap *) * passCount;
    size_t nameOffset = 0;
    if (!AddSize(stateMapsOffset, stateMapBytes, &nameOffset))
        return false;

    size_t totalBytes = 0;
    if (!AddSize(nameOffset, nameBytes, &totalBytes) || totalBytes > UINT32_MAX)
        return false;

    layout->passArrayBytes = passArrayBytes;
    layout->stateMapsOffset = stateMapsOffset;
    layout->nameOffset = nameOffset;
    layout->totalBytes = totalBytes;
    return true;
}

inline MaterialStateMap **GetTechniqueStateMaps(MaterialTechnique *technique)
{
    auto *bytes = reinterpret_cast<uint8_t *>(technique);
    return reinterpret_cast<MaterialStateMap **>(
        bytes + offsetof(MaterialTechnique, passArray) + sizeof(MaterialPass) * technique->passCount);
}

inline const MaterialStateMap *const *GetTechniqueStateMaps(const MaterialTechnique *technique)
{
    const auto *bytes = reinterpret_cast<const uint8_t *>(technique);
    return reinterpret_cast<const MaterialStateMap *const *>(
        bytes + offsetof(MaterialTechnique, passArray) + sizeof(MaterialPass) * technique->passCount);
}

template <typename Allocate>
MaterialTechnique *CreateTechnique(
    const char *name,
    uint16_t flags,
    uint16_t passCount,
    const MaterialPass *passes,
    MaterialStateMap *const *stateMaps,
    bool hasOptionalSource,
    Allocate &&allocate)
{
    if (!name || !passes || !stateMaps)
        return nullptr;

    const size_t nameBytes = std::strlen(name) + 1;
    TechniqueStorageLayout layout{};
    if (!CalculateTechniqueStorageLayout(passCount, nameBytes, &layout))
        return nullptr;

    auto *bytes = static_cast<uint8_t *>(allocate(static_cast<uint32_t>(layout.totalBytes)));
    if (!bytes)
        return nullptr;

    auto *technique = reinterpret_cast<MaterialTechnique *>(bytes);
    technique->name = reinterpret_cast<const char *>(bytes + layout.nameOffset);
    technique->flags = flags;
    if (std::strcmp(name, "zprepass") == 0)
        technique->flags |= 4u;
    if (hasOptionalSource)
        technique->flags |= 8u;
    technique->passCount = passCount;

    std::memcpy(technique->passArray, passes, layout.passArrayBytes);
    std::memcpy(GetTechniqueStateMaps(technique), stateMaps, sizeof(MaterialStateMap *) * passCount);
    std::memcpy(bytes + layout.nameOffset, name, nameBytes);
    return technique;
}

template <typename Allocate>
Material *DuplicateMaterial(const Material *source, const char *name, Allocate &&allocate)
{
    if (!source || !name)
        return nullptr;

    const size_t nameBytes = std::strlen(name) + 1;
    size_t totalBytes = 0;
    if (!AddSize(sizeof(Material), nameBytes, &totalBytes) || totalBytes > UINT32_MAX)
        return nullptr;

    auto *copy = static_cast<Material *>(allocate(static_cast<uint32_t>(totalBytes)));
    if (!copy)
        return nullptr;

    std::memcpy(copy, source, sizeof(Material));
    copy->info.name = reinterpret_cast<const char *>(copy + 1);
    std::memcpy(copy + 1, name, nameBytes);

    uint32_t stateBitsBytes = 0;
    if (!CalculateArrayStorageBytes<GfxStateBits>(source->stateBitsCount, &stateBitsBytes))
        return nullptr;
    copy->stateBitsTable = AllocateArray<GfxStateBits>(source->stateBitsCount, allocate);
    if (stateBitsBytes && !copy->stateBitsTable)
        return nullptr;
    if (stateBitsBytes)
        std::memcpy(copy->stateBitsTable, source->stateBitsTable, stateBitsBytes);

    if (source->textureTable)
    {
        uint32_t textureBytes = 0;
        if (!CalculateArrayStorageBytes<MaterialTextureDef>(source->textureCount, &textureBytes))
            return nullptr;
        copy->textureTable = AllocateArray<MaterialTextureDef>(source->textureCount, allocate);
        if (textureBytes && !copy->textureTable)
            return nullptr;
        if (textureBytes)
            std::memcpy(copy->textureTable, source->textureTable, textureBytes);
    }

    if (source->constantTable)
    {
        uint32_t constantBytes = 0;
        if (!CalculateArrayStorageBytes<MaterialConstantDef>(source->constantCount, &constantBytes))
            return nullptr;
        copy->constantTable = AllocateArray<MaterialConstantDef>(source->constantCount, allocate);
        if (constantBytes && !copy->constantTable)
            return nullptr;
        if (constantBytes)
            std::memcpy(copy->constantTable, source->constantTable, constantBytes);
    }

    return copy;
}
} // namespace MaterialNativeContracts
