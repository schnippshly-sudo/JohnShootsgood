#pragma once

#include <cstdint>
#include <limits>

namespace xmodel::collision
{
inline bool TryAlignNodeBufferAddress(std::uintptr_t address, std::uintptr_t *alignedAddress) noexcept
{
    constexpr std::uintptr_t kNodeAlignment = 16;
    constexpr std::uintptr_t kAlignmentMask = kNodeAlignment - 1;
    if (!alignedAddress || address > (std::numeric_limits<std::uintptr_t>::max)() - kAlignmentMask)
        return false;

    *alignedAddress = (address + kAlignmentMask) & ~kAlignmentMask;
    return true;
}
}
