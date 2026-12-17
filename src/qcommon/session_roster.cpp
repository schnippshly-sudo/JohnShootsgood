#include "session_roster.h"

#include <limits>

namespace session
{
    SessionRoster::SessionRoster()
        : m_nextParticipantId(1)
    {
        Reset();
    }

    bool SessionRoster::RegisterParticipant(ParticipantId *outId)
    {
        if (!outId || !m_nextParticipantId)
            return false;

        for (int32_t i = 0; i < MaxParticipants; ++i)
        {
            if (!m_entries[i].active)
            {
                Participant participant{};
                participant.id.value = m_nextParticipantId;
                m_entries[i].participant = participant;
                m_entries[i].active = true;
                *outId = participant.id;
                m_nextParticipantId = m_nextParticipantId == std::numeric_limits<uint32_t>::max()
                    ? 0
                    : m_nextParticipantId + 1;
                return true;
            }
        }
        return false;
    }

    bool SessionRoster::FindById(ParticipantId id, Participant *outParticipant) const
    {
        if (!id || !outParticipant)
            return false;
        const Entry *entry = FindEntry(id);
        if (!entry)
            return false;
        *outParticipant = entry->participant;
        return true;
    }

    bool SessionRoster::RegisterPartyMember(PartyRole role, ParticipantId *outId)
    {
        if (role == PartyRole::None || PartyMemberCount() >= MaxPartyMembers || !RegisterParticipant(outId))
            return false;
        FindEntry(*outId)->participant.partyRole = role;
        return true;
    }

    int32_t SessionRoster::PartyMemberCount(PartyRole role) const
    {
        int32_t count = 0;
        for (const Entry &entry : m_entries)
            if (entry.active && entry.participant.partyRole != PartyRole::None
                && (role == PartyRole::None || entry.participant.partyRole == role))
                ++count;
        return count;
    }

    bool SessionRoster::FindUnboundPartyMember(PartyRole role, Participant *outParticipant) const
    {
        if (role == PartyRole::None || !outParticipant)
            return false;
        for (const Entry &entry : m_entries)
        {
            if (entry.active && entry.participant.partyRole == role && !entry.participant.hasServerSlot)
            {
                *outParticipant = entry.participant;
                return true;
            }
        }
        return false;
    }

    bool SessionRoster::FindByServerSlot(ServerSlotId slot, Participant *outParticipant) const
    {
        if (slot.value < 0 || !outParticipant)
            return false;
        for (int32_t i = 0; i < MaxParticipants; ++i)
        {
            const Participant &participant = m_entries[i].participant;
            if (m_entries[i].active && participant.hasServerSlot && participant.serverSlot == slot)
            {
                *outParticipant = participant;
                return true;
            }
        }
        return false;
    }

    bool SessionRoster::FindByEntity(EntityId entity, Participant *outParticipant) const
    {
        if (entity.value < 0 || !outParticipant)
            return false;
        for (int32_t i = 0; i < MaxParticipants; ++i)
        {
            const Participant &participant = m_entries[i].participant;
            if (m_entries[i].active && participant.hasEntity && participant.entity == entity)
            {
                *outParticipant = participant;
                return true;
            }
        }
        return false;
    }

    bool SessionRoster::FindByLocalController(LocalControllerId controller, Participant *outParticipant) const
    {
        if (controller.value < 0 || !outParticipant)
            return false;
        for (int32_t i = 0; i < MaxParticipants; ++i)
        {
            const Participant &participant = m_entries[i].participant;
            if (m_entries[i].active && participant.hasLocalController && participant.localController == controller)
            {
                *outParticipant = participant;
                return true;
            }
        }
        return false;
    }

    bool SessionRoster::FindByView(ViewId view, Participant *outParticipant) const
    {
        if (view.value < 0 || !outParticipant)
            return false;
        for (int32_t i = 0; i < MaxParticipants; ++i)
        {
            const Participant &participant = m_entries[i].participant;
            if (m_entries[i].active && participant.hasView && participant.view == view)
            {
                *outParticipant = participant;
                return true;
            }
        }
        return false;
    }

    bool SessionRoster::FindByNetworkPeer(NetworkPeerId peer, Participant *outParticipant) const
    {
        if (peer.value < 0 || !outParticipant)
            return false;
        for (int32_t i = 0; i < MaxParticipants; ++i)
        {
            const Participant &participant = m_entries[i].participant;
            if (m_entries[i].active && participant.hasNetworkPeer && participant.networkPeer == peer)
            {
                *outParticipant = participant;
                return true;
            }
        }
        return false;
    }

    bool SessionRoster::BindServerSlot(ParticipantId id, ServerSlotId slot)
    {
        Entry *entry = FindEntry(id);
        if (slot.value < 0 || !entry || entry->participant.hasServerSlot)
            return false;
        Participant other{};
        if (FindByServerSlot(slot, &other))
            return false;
        entry->participant.serverSlot = slot;
        entry->participant.hasServerSlot = true;
        return true;
    }

    bool SessionRoster::BindEntity(ParticipantId id, EntityId entity)
    {
        Entry *entry = FindEntry(id);
        if (entity.value < 0 || !entry || entry->participant.hasEntity)
            return false;
        Participant other{};
        if (FindByEntity(entity, &other))
            return false;
        entry->participant.entity = entity;
        entry->participant.hasEntity = true;
        return true;
    }

    bool SessionRoster::ReleaseServerSlot(ParticipantId id, ServerSlotId expectedSlot)
    {
        Entry *entry = FindEntry(id);
        if (!entry || !entry->participant.hasServerSlot || !(entry->participant.serverSlot == expectedSlot))
            return false;

        Participant &participant = entry->participant;
        participant.serverSlot = ServerSlotId{-1};
        participant.hasServerSlot = false;
        participant.entity = EntityId{-1};
        participant.hasEntity = false;
        return true;
    }

    bool SessionRoster::BindLocalController(ParticipantId id, LocalControllerId controller)
    {
        Entry *entry = FindEntry(id);
        if (controller.value < 0 || !entry || entry->participant.hasLocalController)
            return false;
        Participant other{};
        if (FindByLocalController(controller, &other))
            return false;
        entry->participant.localController = controller;
        entry->participant.hasLocalController = true;
        return true;
    }

    bool SessionRoster::BindView(ParticipantId id, ViewId view)
    {
        Entry *entry = FindEntry(id);
        if (view.value < 0 || !entry || entry->participant.hasView)
            return false;
        Participant other{};
        if (FindByView(view, &other))
            return false;
        entry->participant.view = view;
        entry->participant.hasView = true;
        return true;
    }

    ParticipantId SessionRoster::GetInputDeviceOwner(InputDeviceId device) const
    {
        if (device)
            for (const InputAssignment &assignment : m_inputAssignments)
                if (assignment.device == device)
                    return assignment.owner;
        return {};
    }

    bool SessionRoster::AssignInputDevice(InputDeviceId device, ParticipantId expectedOwner, ParticipantId newOwner)
    {
        if (!device || (newOwner && !FindEntry(newOwner)))
            return false;

        InputAssignment *available = nullptr;
        for (InputAssignment &assignment : m_inputAssignments)
        {
            if (assignment.device == device)
            {
                if (assignment.owner != expectedOwner)
                    return false;
                assignment = newOwner ? InputAssignment{device, newOwner} : InputAssignment{};
                return true;
            }
            if (!assignment.device && !available)
                available = &assignment;
        }
        if (expectedOwner)
            return false;
        if (!newOwner)
            return true;
        if (!available)
            return false;
        *available = {device, newOwner};
        return true;
    }

    bool SessionRoster::BindNetworkPeer(ParticipantId id, NetworkPeerId peer)
    {
        Entry *entry = FindEntry(id);
        if (peer.value < 0 || !entry || entry->participant.hasNetworkPeer)
            return false;
        Participant other{};
        if (FindByNetworkPeer(peer, &other))
            return false;
        entry->participant.networkPeer = peer;
        entry->participant.hasNetworkPeer = true;
        return true;
    }

    bool SessionRoster::SetSpectator(ParticipantId id, bool spectator)
    {
        Entry *entry = FindEntry(id);
        if (!entry)
            return false;
        entry->participant.spectator = spectator;
        return true;
    }

    bool SessionRoster::GetActiveAt(int32_t index, Participant *outParticipant) const
    {
        if (index < 0 || !outParticipant)
            return false;
        for (int32_t i = 0; i < MaxParticipants; ++i)
        {
            if (m_entries[i].active && index-- == 0)
            {
                *outParticipant = m_entries[i].participant;
                return true;
            }
        }
        return false;
    }

    int32_t SessionRoster::ActiveCount() const
    {
        int32_t count = 0;
        for (int32_t i = 0; i < MaxParticipants; ++i)
            count += m_entries[i].active ? 1 : 0;
        return count;
    }

    bool SessionRoster::RemoveParticipant(ParticipantId id)
    {
        Entry *entry = FindEntry(id);
        if (!entry)
            return false;
        for (InputAssignment &assignment : m_inputAssignments)
            if (assignment.owner == id)
                assignment = {};
        *entry = Entry{};
        return true;
    }

    void SessionRoster::ClearEntityBindings()
    {
        for (Entry &entry : m_entries)
        {
            entry.participant.entity = EntityId{-1};
            entry.participant.hasEntity = false;
        }
    }

    void SessionRoster::Reset()
    {
        m_partyAdmissionsEnabled = false;
        for (int32_t i = 0; i < MaxParticipants; ++i)
            m_entries[i] = Entry{};
        for (InputAssignment &assignment : m_inputAssignments)
            assignment = {};
    }

    SessionRoster::Entry *SessionRoster::FindEntry(ParticipantId id)
    {
        if (!id)
            return nullptr;
        for (int32_t i = 0; i < MaxParticipants; ++i)
        {
            if (m_entries[i].active && m_entries[i].participant.id == id)
                return &m_entries[i];
        }
        return nullptr;
    }

    const SessionRoster::Entry *SessionRoster::FindEntry(ParticipantId id) const
    {
        if (!id)
            return nullptr;
        for (int32_t i = 0; i < MaxParticipants; ++i)
        {
            if (m_entries[i].active && m_entries[i].participant.id == id)
                return &m_entries[i];
        }
        return nullptr;
    }

    SessionRoster &GetSessionRoster()
    {
        static SessionRoster roster;
        return roster;
    }
}
