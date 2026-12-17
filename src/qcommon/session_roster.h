#pragma once

#include <cstdint>

namespace session
{
    struct ParticipantId
    {
        uint32_t value = 0;
        explicit operator bool() const { return value != 0; }
        bool operator==(const ParticipantId &other) const { return value == other.value; }
        bool operator!=(const ParticipantId &other) const { return !(*this == other); }
    };

    struct ServerSlotId
    {
        int32_t value = -1;
        explicit ServerSlotId(int32_t id) : value(id) {}
        bool operator==(const ServerSlotId &other) const { return value == other.value; }
    };

    struct EntityId
    {
        int32_t value = -1;
        explicit EntityId(int32_t id) : value(id) {}
        bool operator==(const EntityId &other) const { return value == other.value; }
    };

    struct LocalControllerId
    {
        int32_t value = -1;
        explicit LocalControllerId(int32_t id) : value(id) {}
        bool operator==(const LocalControllerId &other) const { return value == other.value; }
    };

    struct ViewId
    {
        int32_t value = -1;
        explicit ViewId(int32_t id) : value(id) {}
        bool operator==(const ViewId &other) const { return value == other.value; }
    };

    // Engine-issued logical device identity. Hardware handles stay in the input backend.
    struct InputDeviceId
    {
        uint32_t value = 0;
        explicit operator bool() const { return value != 0; }
        bool operator==(InputDeviceId other) const { return value == other.value; }
    };

    inline constexpr InputDeviceId KeyboardMouse{1};

    struct NetworkPeerId
    {
        int32_t value = -1;
        explicit NetworkPeerId(int32_t id) : value(id) {}
        bool operator==(const NetworkPeerId &other) const { return value == other.value; }
    };

    enum class PartyRole : uint8_t
    {
        None,
        LocalHuman,
        Companion,
        RemoteHuman,
    };

    struct Participant
    {
        ParticipantId id;
        ServerSlotId serverSlot{-1};
        EntityId entity{-1};
        LocalControllerId localController{-1};
        ViewId view{-1};
        NetworkPeerId networkPeer{-1};
        bool hasServerSlot = false;
        bool hasEntity = false;
        bool hasLocalController = false;
        bool hasView = false;
        bool hasNetworkPeer = false;
        bool spectator = false;
        PartyRole partyRole = PartyRole::None;
    };

    class SessionRoster
    {
    public:
        static constexpr int32_t MaxPartyMembers = 4;
        static constexpr int32_t MaxParticipants = 64 + MaxPartyMembers;

        SessionRoster();

        bool RegisterParticipant(ParticipantId *outId);
        bool RegisterPartyMember(PartyRole role, ParticipantId *outId);
        bool FindUnboundPartyMember(PartyRole role, Participant *outParticipant) const;
        int32_t PartyMemberCount(PartyRole role = PartyRole::None) const;
        bool PartyAdmissionsEnabled() const { return m_partyAdmissionsEnabled; }
        void SetPartyAdmissionsEnabled(bool enabled) { m_partyAdmissionsEnabled = enabled; }
        bool BindServerSlot(ParticipantId participant, ServerSlotId slot);
        bool ReleaseServerSlot(ParticipantId participant, ServerSlotId expectedSlot);
        bool BindEntity(ParticipantId participant, EntityId entity);
        bool BindLocalController(ParticipantId participant, LocalControllerId controller);
        ParticipantId GetInputDeviceOwner(InputDeviceId device) const;
        bool AssignInputDevice(InputDeviceId device, ParticipantId expectedOwner, ParticipantId newOwner);
        bool BindView(ParticipantId participant, ViewId view);
        bool BindNetworkPeer(ParticipantId participant, NetworkPeerId peer);
        bool SetSpectator(ParticipantId participant, bool spectator);

        bool FindById(ParticipantId id, Participant *outParticipant) const;
        bool FindByServerSlot(ServerSlotId slot, Participant *outParticipant) const;
        bool FindByEntity(EntityId entity, Participant *outParticipant) const;
        bool FindByLocalController(LocalControllerId controller, Participant *outParticipant) const;
        bool FindByView(ViewId view, Participant *outParticipant) const;
        bool FindByNetworkPeer(NetworkPeerId peer, Participant *outParticipant) const;
        bool GetActiveAt(int32_t index, Participant *outParticipant) const;
        int32_t ActiveCount() const;

        bool RemoveParticipant(ParticipantId id);
        void ClearEntityBindings();
        void Reset();

    private:
        struct Entry
        {
            Participant participant;
            bool active = false;
        };

        Entry *FindEntry(ParticipantId id);
        const Entry *FindEntry(ParticipantId id) const;

        Entry m_entries[MaxParticipants];
        struct InputAssignment
        {
            InputDeviceId device;
            ParticipantId owner;
        };
        InputAssignment m_inputAssignments[32]{};
        bool m_partyAdmissionsEnabled = false;
        uint32_t m_nextParticipantId;
    };

    SessionRoster &GetSessionRoster();
}
