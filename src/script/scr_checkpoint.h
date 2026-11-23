#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace scrcheckpoint
{
    struct CaptureStats
    {
        uint32_t objectCount = 0;
        uint32_t valueCount = 0;
        uint32_t threadCount = 0;
    };

    // Encodes the reachable live VM graph into a versioned, pointer-free section.
    // Native roots are VM object IDs owned by the world/entity serializers.
    bool Capture(const std::vector<uint32_t> &nativeRoots,
                 std::vector<uint8_t> &section,
                 CaptureStats &stats,
                 std::string &error);
}
