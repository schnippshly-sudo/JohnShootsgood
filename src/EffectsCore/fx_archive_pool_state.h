#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>

namespace fx::archive
{
// Staging-only ownership bitmap reconstructed from a serialized FX free list.
// It does not alter runtime pool layout or publish allocations.
template <std::size_t LIMIT>
struct FxPoolAllocationState
{
    static_assert(LIMIT > 0);
    static_assert(
        LIMIT <= static_cast<std::size_t>(
                     (std::numeric_limits<std::int32_t>::max)()));

    static constexpr std::size_t WORD_BITS = 64;
    static constexpr std::size_t WORD_COUNT =
        (LIMIT + WORD_BITS - 1) / WORD_BITS;

    std::array<std::uint64_t, WORD_COUNT> allocatedWords{};
    std::size_t allocatedCount = 0;
    bool initialized = false;
};

inline void FxPoolSetAllocationWordBit(
    std::uint64_t *const words,
    const std::size_t index,
    const bool allocated) noexcept
{
    const std::uint64_t bit = std::uint64_t{1} << (index % 64);
    std::uint64_t &word = words[index / 64];
    if (allocated)
        word |= bit;
    else
        word &= ~bit;
}
} // namespace fx::archive
