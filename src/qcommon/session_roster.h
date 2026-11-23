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

    struct NetworkPeerId
    {
        int32_t value = -1;
        explicit NetworkPeerId(int32_t id) : value(id) {}
        bool operator==(const NetworkPeerId &other) const { return value == other.value; }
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
    };

    class SessionRoster
    {
    public:
        static constexpr int32_t MaxParticipants = 64;

        SessionRoster();

        bool RegisterParticipant(ParticipantId *outId);
        bool BindServerSlot(ParticipantId participant, ServerSlotId slot);
        bool BindEntity(ParticipantId participant, EntityId entity);
        bool BindLocalController(ParticipantId participant, LocalControllerId controller);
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
        uint32_t m_nextParticipantId;
    };

    SessionRoster &GetSessionRoster();
}
