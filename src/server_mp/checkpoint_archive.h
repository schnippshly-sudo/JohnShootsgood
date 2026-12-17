#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace checkpoint
{
    enum class Section : uint16_t
    {
        World = 1,
        ScriptVm,
        Participants,
        Actors,
        VehiclesAndTurrets,
        Presentation,
    };

    inline constexpr size_t SectionCount = static_cast<size_t>(Section::Presentation);
    inline constexpr size_t MaxArchiveBytes = 64u * 1024u * 1024u;

    struct Identity
    {
        std::string mapName;
        std::string contentProfile;
        uint32_t collisionChecksum = 0;
        std::array<uint32_t, 3> scriptChecksum{};
        // Fingerprint of the ordered world and gameplay asset dependencies.
        std::array<uint8_t, 32> contentDigest{};

        bool operator==(const Identity &) const = default;
    };

    struct SectionView
    {
        Section kind{};
        uint16_t version = 0;
        std::span<const uint8_t> payload;
    };

    using Sections = std::array<SectionView, SectionCount>;

    // Writes a complete envelope. Each subsystem owns its versioned payload.
    // Sections must appear once each in Section order. A subsystem with zero
    // active objects still supplies its encoded record count or equivalent.
    bool Encode(const Identity &identity, const Sections &sections, std::vector<uint8_t> &archive);

    // Reads the map and profile for a cold load after checking the envelope.
    // The restore path must still Decode against the resulting live world.
    bool ReadIdentity(std::span<const uint8_t> archive, Identity &identity);

    // Validates framing and matches the loaded world identity before releasing
    // section views. The caller retains the archive bytes and validates each
    // section version and its records before applying any gameplay state.
    bool Decode(std::span<const uint8_t> archive, const Identity &expected, Sections &sections);

    enum class SavePolicy { StageOnly, CommitOnCapture };
    enum class CaptureState { Idle, Pending, Failed, Staged, Committed };

    // Owns checkpoint transactions on the simulation thread. The server queues
    // during script execution and supplies complete sections after simulation.
    // This store keeps one committed image in memory across world replacement.
    class Store
    {
    public:
        // A world epoch changes whenever gameplay entities and the VM are rebuilt.
        void BeginWorld(uint64_t epoch);
        int32_t Request(uint64_t epoch, SavePolicy policy);
        bool Capture(uint64_t epoch, int32_t id, const Identity &identity, const Sections &sections);
        bool FailCapture(uint64_t epoch, int32_t id);
        bool Commit(uint64_t epoch, int32_t id);
        bool FailCommit(uint64_t epoch, int32_t id);

        int32_t PendingId() const;
        int32_t StagedId() const;
        CaptureState State() const { return m_state; }
        std::span<const uint8_t> StagedBytes() const { return m_staged; }
        std::span<const uint8_t> CommittedBytes() const { return m_committed; }

    private:
        uint64_t m_epoch = 0;
        uint64_t m_committedEpoch = 0;
        int32_t m_lastIssuedId = 0;
        int32_t m_committedId = 0;
        SavePolicy m_policy = SavePolicy::StageOnly;
        CaptureState m_state = CaptureState::Idle;
        std::vector<uint8_t> m_staged;
        std::vector<uint8_t> m_committed;
    };
}
