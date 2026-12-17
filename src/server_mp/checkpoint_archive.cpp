#include "checkpoint_archive.h"

#include <algorithm>
#include <limits>
#include <new>
#include <string_view>
#include <utility>

namespace checkpoint
{
    namespace
    {
        constexpr std::array<uint8_t, 4> Magic = {'J', 'S', 'G', 'C'};
        constexpr uint16_t FormatVersion = 1;
        constexpr size_t MaxIdentityText = 63;
        constexpr size_t SectionHeaderBytes = 2 + 2 + 4;

        bool ValidIdentityText(std::string_view text)
        {
            return !text.empty() && text.size() <= MaxIdentityText
                && std::all_of(text.begin(), text.end(), [](unsigned char c) { return c >= 32 && c <= 126; });
        }

        bool ValidIdentity(const Identity &identity)
        {
            const auto isMapCharacter = [](unsigned char c)
            {
                return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z')
                    || (c >= '0' && c <= '9') || c == '_' || c == '-';
            };
            return !identity.mapName.empty() && identity.mapName.size() <= MaxIdentityText
                && std::all_of(identity.mapName.begin(), identity.mapName.end(), isMapCharacter)
                && ValidIdentityText(identity.contentProfile);
        }

        void WriteU16(std::vector<uint8_t> &out, uint16_t value)
        {
            out.push_back(static_cast<uint8_t>(value));
            out.push_back(static_cast<uint8_t>(value >> 8));
        }

        void WriteU32(std::vector<uint8_t> &out, uint32_t value)
        {
            WriteU16(out, static_cast<uint16_t>(value));
            WriteU16(out, static_cast<uint16_t>(value >> 16));
        }

        void WriteText(std::vector<uint8_t> &out, std::string_view text)
        {
            WriteU16(out, static_cast<uint16_t>(text.size()));
            out.insert(out.end(), text.begin(), text.end());
        }

        class Reader
        {
        public:
            explicit Reader(std::span<const uint8_t> bytes) : m_bytes(bytes) {}

            std::span<const uint8_t> Take(size_t size)
            {
                if (size > m_bytes.size())
                    return {};
                const auto part = m_bytes.first(size);
                m_bytes = m_bytes.subspan(size);
                return part;
            }

            bool ReadU16(uint16_t &value)
            {
                const auto bytes = Take(2);
                if (bytes.empty()) return false;
                value = static_cast<uint16_t>(bytes[0] | (uint16_t(bytes[1]) << 8));
                return true;
            }

            bool ReadU32(uint32_t &value)
            {
                uint16_t low, high;
                if (!ReadU16(low) || !ReadU16(high)) return false;
                value = low | (uint32_t(high) << 16);
                return true;
            }

            bool ReadText(std::string &text)
            {
                uint16_t size;
                if (!ReadU16(size) || !size || size > MaxIdentityText) return false;
                const auto bytes = Take(size);
                if (bytes.size() != size) return false;
                text.assign(reinterpret_cast<const char *>(bytes.data()), size);
                return ValidIdentityText(text);
            }

            bool Empty() const { return m_bytes.empty(); }

        private:
            std::span<const uint8_t> m_bytes;
        };

        bool Parse(std::span<const uint8_t> archive, Identity &identity, Sections &sections)
        {
            if (archive.size() > MaxArchiveBytes) return false;

            Reader reader(archive);
            uint16_t version, count;
            if (!std::ranges::equal(reader.Take(Magic.size()), Magic)
                || !reader.ReadU16(version) || version != FormatVersion
                || !reader.ReadU16(count) || count != SectionCount
                || !reader.ReadU32(identity.collisionChecksum))
                return false;

            for (uint32_t &value : identity.scriptChecksum)
                if (!reader.ReadU32(value)) return false;

            const auto contentDigest = reader.Take(identity.contentDigest.size());
            if (contentDigest.size() != identity.contentDigest.size()) return false;
            std::ranges::copy(contentDigest, identity.contentDigest.begin());
            if (!reader.ReadText(identity.mapName) || !reader.ReadText(identity.contentProfile) || !ValidIdentity(identity))
                return false;

            for (size_t index = 0; index < sections.size(); ++index)
            {
                uint16_t kind, sectionVersion;
                uint32_t size;
                if (!reader.ReadU16(kind) || kind != index + 1
                    || !reader.ReadU16(sectionVersion) || !sectionVersion
                    || !reader.ReadU32(size) || !size)
                    return false;

                const auto payload = reader.Take(size);
                if (payload.size() != size) return false;
                sections[index] = {static_cast<Section>(kind), sectionVersion, payload};
            }
            return reader.Empty();
        }
    }

    bool Encode(const Identity &identity, const Sections &sections, std::vector<uint8_t> &archive)
    {
        if (!ValidIdentity(identity)) return false;

        size_t size = Magic.size() + 2 + 2 + 4 + 4 * identity.scriptChecksum.size()
            + identity.contentDigest.size() + 2 + identity.mapName.size() + 2 + identity.contentProfile.size()
            + SectionHeaderBytes * sections.size();
        for (size_t index = 0; index < sections.size(); ++index)
        {
            const auto &section = sections[index];
            if (section.kind != static_cast<Section>(index + 1) || !section.version || section.payload.empty()
                || section.payload.size() > MaxArchiveBytes - size)
                return false;
            size += section.payload.size();
        }

        std::vector<uint8_t> data;
        try
        {
            data.reserve(size);
        }
        catch (const std::bad_alloc &)
        {
            return false;
        }
        data.insert(data.end(), Magic.begin(), Magic.end());
        WriteU16(data, FormatVersion);
        WriteU16(data, static_cast<uint16_t>(sections.size()));
        WriteU32(data, identity.collisionChecksum);
        for (const uint32_t value : identity.scriptChecksum)
            WriteU32(data, value);
        data.insert(data.end(), identity.contentDigest.begin(), identity.contentDigest.end());
        WriteText(data, identity.mapName);
        WriteText(data, identity.contentProfile);

        for (const auto &section : sections)
        {
            WriteU16(data, static_cast<uint16_t>(section.kind));
            WriteU16(data, section.version);
            WriteU32(data, static_cast<uint32_t>(section.payload.size()));
            data.insert(data.end(), section.payload.begin(), section.payload.end());
        }
        archive = std::move(data);
        return true;
    }

    bool ReadIdentity(std::span<const uint8_t> archive, Identity &identity)
    {
        Identity parsed;
        Sections sections{};
        if (!Parse(archive, parsed, sections)) return false;
        identity = std::move(parsed);
        return true;
    }

    bool Decode(std::span<const uint8_t> archive, const Identity &expected, Sections &sections)
    {
        Identity identity;
        Sections decoded{};
        if (!Parse(archive, identity, decoded) || identity != expected) return false;
        sections = decoded;
        return true;
    }

    void Store::BeginWorld(uint64_t epoch)
    {
        m_epoch = epoch;
        m_state = CaptureState::Idle;
        m_staged.clear();
    }

    int32_t Store::Request(uint64_t epoch, SavePolicy policy)
    {
        if (!epoch || epoch != m_epoch || m_state == CaptureState::Pending
            || m_lastIssuedId == std::numeric_limits<int32_t>::max())
            return 0;

        m_policy = policy;
        m_state = CaptureState::Pending;
        m_staged.clear();
        return ++m_lastIssuedId;
    }

    int32_t Store::PendingId() const
    {
        return m_state == CaptureState::Pending ? m_lastIssuedId : 0;
    }

    int32_t Store::StagedId() const
    {
        return m_state == CaptureState::Staged ? m_lastIssuedId : 0;
    }

    bool Store::Capture(uint64_t epoch, int32_t id, const Identity &identity, const Sections &sections)
    {
        if (!epoch || epoch != m_epoch || !id || id != PendingId()) return false;
        if (!Encode(identity, sections, m_staged))
        {
            m_state = CaptureState::Failed;
            return false;
        }
        m_state = CaptureState::Staged;
        return m_policy == SavePolicy::StageOnly || Commit(epoch, id);
    }

    bool Store::FailCapture(uint64_t epoch, int32_t id)
    {
        if (!epoch || epoch != m_epoch || !id || id != PendingId()) return false;
        m_state = CaptureState::Failed;
        return true;
    }

    bool Store::FailCommit(uint64_t epoch, int32_t id)
    {
        if (!epoch || epoch != m_epoch || !id || id != m_lastIssuedId
            || m_state != CaptureState::Staged)
            return false;
        m_staged.clear();
        m_state = CaptureState::Failed;
        return true;
    }

    bool Store::Commit(uint64_t epoch, int32_t id)
    {
        if (!epoch || epoch != m_epoch || !id) return false;
        if (m_state != CaptureState::Staged)
            return epoch == m_committedEpoch && id == m_committedId;
        if (id != m_lastIssuedId) return false;

        m_committed.swap(m_staged);
        m_staged.clear();
        m_committedEpoch = epoch;
        m_committedId = id;
        m_state = CaptureState::Committed;
        return true;
    }
}
