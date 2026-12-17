#pragma once

#include <cstddef>
#include <cstdint>

namespace fx
{
inline constexpr uint16_t kNoHandle = 0xFFFF;

// Legacy checkpoint records keep 16-bit scaled values. Convert those values
// at pool access instead of deriving an address from the archived byte scale.
template<size_t LegacyStride, size_t Capacity>
struct PoolHandle
{
    static_assert(LegacyStride > 0 && Capacity > 0);
    static_assert((Capacity - 1) * LegacyStride < kNoHandle,
        "Legacy FX handles must fit below the archive sentinel");

    static constexpr bool Contains(uint32_t handle)
    {
        return handle < kNoHandle && handle % LegacyStride == 0 &&
            handle / LegacyStride < Capacity;
    }

    static constexpr size_t Index(uint32_t handle)
    {
        return handle / LegacyStride;
    }

    static constexpr uint16_t Encode(size_t index)
    {
        return static_cast<uint16_t>(index * LegacyStride);
    }
};

template<size_t Capacity>
using EffectHandle = PoolHandle<0x80 / 4, Capacity>;
}

