#pragma once

#include <cstdint>
#include <functional>
#include <span>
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

    // Uses the original CoD SP VM serializer for a restorable game-system
    // image. Unlike GraphEncoder::Capture this includes suspended thread
    // stacks, wait state, root objects and script code positions.
    bool CaptureGameSystem(std::vector<uint8_t> &section, std::string &error,
        const std::function<bool(std::string &)> &captureNativeState = {});
    bool RestoreGameSystem(std::span<const uint8_t> section, std::string &error,
        const std::function<bool(std::string &)> &prepareNativeRestore = {},
        const std::function<bool(std::string &)> &restoreNativeFixups = {});
}
