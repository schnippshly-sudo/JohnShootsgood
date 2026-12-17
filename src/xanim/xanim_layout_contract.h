#pragma once

#include <cstddef>
#include <cstdint>
#include <limits>

namespace xanim::layout
{
struct RawNotifyTrackCounts
{
    uint8_t trackCount;
    uint8_t notifyCount;
};

constexpr uint32_t MAX_ENTRY_COUNT =
    static_cast<uint32_t>((std::numeric_limits<uint16_t>::max)()) + 1u;

constexpr bool TryGetRawNotifyTrackCounts(
    uint8_t rawTrackCount,
    RawNotifyTrackCounts *counts) noexcept
{
    if (!counts || rawTrackCount == (std::numeric_limits<uint8_t>::max)())
        return false;

    counts->trackCount = rawTrackCount;
    counts->notifyCount = static_cast<uint8_t>(rawTrackCount + 1u);
    return true;
}

inline bool TryGetAllocationSize(
    uint32_t entryCount,
    std::size_t headerSize,
    std::size_t entrySize,
    int *allocationSize) noexcept
{
    const std::size_t maxSize = static_cast<std::size_t>(
        (std::numeric_limits<int>::max)());
    if (!allocationSize || entryCount == 0 || entryCount > MAX_ENTRY_COUNT
        || entrySize == 0 || headerSize > maxSize
        || entryCount > (maxSize - headerSize) / entrySize)
    {
        return false;
    }

    *allocationSize = static_cast<int>(
        headerSize + static_cast<std::size_t>(entryCount) * entrySize);
    return true;
}

constexpr bool BlendRangeIsValid(
    uint32_t animCount,
    uint32_t animIndex,
    uint32_t childStart,
    uint32_t childCount,
    uint32_t flags) noexcept
{
    constexpr uint32_t maxIndex =
        static_cast<uint32_t>((std::numeric_limits<uint16_t>::max)());
    if (animCount == 0 || animCount > MAX_ENTRY_COUNT
        || animIndex >= animCount || animIndex > maxIndex
        || childCount == 0 || childCount > maxIndex
        || childStart > animCount || childCount > animCount - childStart
        || childStart > maxIndex || childCount - 1 > maxIndex - childStart
        || flags > maxIndex)
    {
        return false;
    }
    return true;
}
}
