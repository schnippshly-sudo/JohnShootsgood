#pragma once

#include <string>

// IW3 lowercases high-index configstrings. Hex preserves each original byte,
// including case, for both initial gamestates and incremental updates.
inline std::string T4EncodeClientSystemName(const char *name)
{
    static constexpr char hex[] = "0123456789abcdef";
    std::string encoded;
    for (const unsigned char *p = reinterpret_cast<const unsigned char *>(name); *p; ++p)
    {
        encoded.push_back(hex[*p >> 4]);
        encoded.push_back(hex[*p & 15]);
    }
    return encoded;
}

inline bool T4DecodeClientSystemName(const std::string &encoded, std::string &name)
{
    name.clear();
    if (encoded.empty() || (encoded.size() & 1))
        return false;
    const auto nibble = [](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
    };
    for (size_t i = 0; i < encoded.size(); i += 2)
    {
        const int high = nibble(encoded[i]);
        const int low = nibble(encoded[i + 1]);
        if (high < 0 || low < 0 || (high == 0 && low == 0))
        {
            name.clear();
            return false;
        }
        name.push_back(static_cast<char>((high << 4) | low));
    }
    return true;
}
