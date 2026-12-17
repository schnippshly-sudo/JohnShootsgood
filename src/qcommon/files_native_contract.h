#pragma once

#include <cstddef>
#include <cstring>

namespace fs_native_contract
{
template<typename T, std::size_t DestinationCount, std::size_t SourceCount>
inline bool CopyArrayElements(
    T (&destination)[DestinationCount],
    const T (&source)[SourceCount],
    const std::size_t count) noexcept
{
    if (count > DestinationCount || count > SourceCount)
        return false;

    if (count != 0)
        std::memcpy(destination, source, count * sizeof(T));
    return true;
}

inline std::size_t GameDirectoryLength(const char *const gameDirectory) noexcept
{
    return gameDirectory ? std::strlen(gameDirectory) : 0;
}

inline bool TryGetRemainingCapacity(
    const int totalCapacity,
    const std::size_t usedCapacity,
    int &remainingCapacity) noexcept
{
    if (totalCapacity <= 0
        || usedCapacity >= static_cast<std::size_t>(totalCapacity))
    {
        return false;
    }

    remainingCapacity = totalCapacity - static_cast<int>(usedCapacity);
    return true;
}

inline unsigned char FoldAscii(const unsigned char character) noexcept
{
    if (character >= static_cast<unsigned char>('A')
        && character <= static_cast<unsigned char>('Z'))
    {
        return static_cast<unsigned char>(character + ('a' - 'A'));
    }
    return character;
}

inline bool IsGameDirectoryChild(
    const char *const name,
    const char *const gameDirectory) noexcept
{
    const std::size_t directoryLength = GameDirectoryLength(gameDirectory);
    if (!name || directoryLength == 0 || std::strlen(name) <= directoryLength + 1
        || name[directoryLength] != '/')
    {
        return false;
    }

    for (std::size_t index = 0; index < directoryLength; ++index)
    {
        if (FoldAscii(static_cast<unsigned char>(name[index]))
            != FoldAscii(static_cast<unsigned char>(gameDirectory[index])))
        {
            return false;
        }
    }
    return true;
}
}
