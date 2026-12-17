#include <qcommon/session_roster.h>

#include <cstdio>
#include <cstdlib>

namespace
{
    void Require(bool condition, const char *message)
    {
        if (!condition)
        {
            std::fprintf(stderr, "FAIL: %s\n", message);
            std::exit(1);
        }
    }
}

int main()
{
    session::SessionRoster roster;
    session::ParticipantId participantA;
    session::ParticipantId participantB;
    Require(roster.RegisterParticipant(&participantA), "register participant A");
    Require(roster.RegisterParticipant(&participantB), "register participant B");
    Require(participantA != participantB, "participants receive distinct identities");
    Require(roster.BindServerSlot(participantA, session::ServerSlotId{2}), "bind A to slot 2");
    Require(roster.BindServerSlot(participantB, session::ServerSlotId{5}), "bind B to slot 5");
    Require(roster.BindEntity(participantA, session::EntityId{17}), "bind A to entity 17");
    Require(roster.BindEntity(participantB, session::EntityId{23}), "bind B to entity 23");
    Require(roster.BindLocalController(participantA, session::LocalControllerId{0}), "bind local controller 0");
    Require(roster.BindView(participantA, session::ViewId{0}), "bind view 0");
    Require(roster.BindNetworkPeer(participantB, session::NetworkPeerId{91}), "bind network peer 91");

    const session::InputDeviceId keyboard{1};
    const session::InputDeviceId gamepad{2};
    Require(roster.AssignInputDevice(keyboard, {}, participantA), "assign keyboard to A");
    Require(roster.AssignInputDevice(gamepad, {}, participantA), "assign a second device to A");
    Require(!roster.AssignInputDevice(gamepad, {}, participantB), "reject implicit device reassignment");
    Require(roster.AssignInputDevice(gamepad, participantA, participantB), "explicitly transfer gamepad to B");
    Require(roster.GetInputDeviceOwner(keyboard) == participantA
        && roster.GetInputDeviceOwner(gamepad) == participantB, "devices have independent exclusive owners");

    session::Participant found{};
    Require(roster.FindByServerSlot(session::ServerSlotId{2}, &found) && found.id == participantA,
        "slot lookup resolves participant A");
    Require(roster.FindByServerSlot(session::ServerSlotId{5}, &found) && found.id == participantB,
        "slot lookup resolves participant B");
    Require(roster.FindByEntity(session::EntityId{17}, &found) && found.id == participantA,
        "entity lookup resolves participant A");
    Require(roster.FindByEntity(session::EntityId{23}, &found) && found.id == participantB,
        "entity lookup resolves participant B");
    Require(roster.FindByLocalController(session::LocalControllerId{0}, &found) && found.id == participantA,
        "controller lookup resolves participant A");
    Require(roster.FindByView(session::ViewId{0}, &found) && found.id == participantA,
        "view lookup resolves participant A");
    Require(roster.FindByNetworkPeer(session::NetworkPeerId{91}, &found) && found.id == participantB,
        "peer lookup resolves participant B");
    Require(roster.GetActiveAt(0, &found) && found.id == participantA, "active participant iteration finds A");
    Require(roster.GetActiveAt(1, &found) && found.id == participantB, "active participant iteration finds B");
    Require(!roster.GetActiveAt(2, &found), "active participant iteration rejects out-of-range index");
    Require(roster.SetSpectator(participantB, true), "set participant B spectator state");
    Require(roster.FindById(participantB, &found) && found.spectator, "spectator state is retained");

    Require(!roster.BindServerSlot(participantB, session::ServerSlotId{2}), "reject duplicate slot binding");
    Require(!roster.BindEntity(participantB, session::EntityId{17}), "reject duplicate entity binding");
    Require(!roster.BindView(participantB, session::ViewId{0}), "reject duplicate view binding");
    Require(!roster.BindServerSlot(participantA, session::ServerSlotId{-1}), "reject invalid slot binding");
    Require(!roster.BindEntity(participantA, session::EntityId{-1}), "reject invalid entity binding");
    Require(!roster.FindById(session::ParticipantId{}, &found), "reject invalid participant identity lookup");

    roster.ClearEntityBindings();
    Require(roster.GetInputDeviceOwner(gamepad) == participantB, "device assignment survives world shutdown");
    Require(roster.ActiveCount() == 2, "clearing entity bindings preserves both participants");
    Require(!roster.FindByEntity(session::EntityId{17}, &found)
        && !roster.FindByEntity(session::EntityId{23}, &found), "clearing bindings releases world entities");
    Require(roster.FindByServerSlot(session::ServerSlotId{2}, &found) && found.id == participantA
        && !found.hasEntity && found.entity.value == -1, "slot and identity survive world shutdown");
    Require(roster.FindByLocalController(session::LocalControllerId{0}, &found) && found.id == participantA,
        "local controller binding survives world shutdown");
    Require(roster.FindByNetworkPeer(session::NetworkPeerId{91}, &found) && found.id == participantB,
        "network peer binding survives world shutdown");
    Require(roster.BindEntity(participantA, session::EntityId{17}), "same participant can reenter on the old entity slot");
    Require(roster.BindEntity(participantB, session::EntityId{23}), "other participant can reenter independently");
    Require(!roster.ReleaseServerSlot(participantB, session::ServerSlotId{2}), "reject release of a different slot");
    Require(roster.ReleaseServerSlot(participantB, session::ServerSlotId{5}), "release B's gameplay slot");
    Require(!roster.FindByEntity(session::EntityId{23}, &found), "releasing slot also releases its entity");
    Require(roster.GetInputDeviceOwner(gamepad) == participantB, "releasing slot preserves B's gamepad");
    Require(roster.BindServerSlot(participantB, session::ServerSlotId{5}), "reserve B's slot again");

    Require(roster.RemoveParticipant(participantB), "remove participant B");
    Require(!roster.GetInputDeviceOwner(gamepad), "removal releases the gamepad");
    Require(!roster.AssignInputDevice(gamepad, {}, participantB), "reject assignment to a stale participant");
    Require(!roster.FindById(participantB, &found), "removed participant B identity is stale");
    Require(!roster.FindByServerSlot(session::ServerSlotId{5}, &found), "removed participant slot is released");
    Require(!roster.FindByEntity(session::EntityId{23}, &found), "removed participant entity is released");
    Require(roster.FindById(participantA, &found) && found.id == participantA,
        "removing B leaves participant A intact");

    session::ParticipantId participantC;
    Require(roster.RegisterParticipant(&participantC), "register participant C after removal");
    Require(participantC != participantB, "reused roster storage does not reuse stale identity");
    Require(roster.BindServerSlot(participantC, session::ServerSlotId{5}), "reuse released server slot");
    Require(roster.BindEntity(participantC, session::EntityId{23}), "reuse released entity identity");
    Require(roster.FindByServerSlot(session::ServerSlotId{5}, &found) && found.id == participantC,
        "reused slot resolves only to new participant");
    Require(!roster.FindById(participantB, &found), "old identity does not alias reused slot");

    Require(roster.ActiveCount() == 2, "active count before reset");
    roster.Reset();
    Require(!roster.GetInputDeviceOwner(keyboard), "reset releases the keyboard");
    Require(roster.ActiveCount() == 0, "reset removes all ownership");
    Require(!roster.FindById(participantA, &found), "reset invalidates old participant A identity");
    Require(!roster.FindByServerSlot(session::ServerSlotId{5}, &found), "reset clears slot ownership");
    Require(!roster.FindByEntity(session::EntityId{23}, &found), "reset clears entity ownership");

    session::ParticipantId participantD;
    Require(roster.RegisterParticipant(&participantD), "register participant after reset");
    Require(participantD != participantA && participantD != participantB && participantD != participantC,
        "reset does not create stale participant identity aliases");
    Require(roster.BindServerSlot(participantD, session::ServerSlotId{2}), "new session can allocate independently");

    roster.Reset();
    session::ParticipantId host;
    session::ParticipantId companion;
    Require(roster.RegisterPartyMember(session::PartyRole::LocalHuman, &host), "reserve lobby host");
    Require(roster.RegisterPartyMember(session::PartyRole::Companion, &companion), "reserve lobby companion");
    Require(roster.PartyMemberCount() == 2 && roster.PartyMemberCount(session::PartyRole::Companion) == 1,
        "party count includes reservations before server slots exist");
    Require(roster.FindUnboundPartyMember(session::PartyRole::Companion, &found) && found.id == companion,
        "companion admission finds the reserved companion");
    Require(roster.BindServerSlot(companion, session::ServerSlotId{7}), "materialize companion");
    Require(!roster.FindUnboundPartyMember(session::PartyRole::Companion, &found),
        "an admitted companion cannot satisfy a second admission");
    Require(roster.ReleaseServerSlot(companion, session::ServerSlotId{7}), "retire companion slot");
    Require(roster.FindUnboundPartyMember(session::PartyRole::Companion, &found) && found.id == companion,
        "companion reservation survives server shutdown");

    std::puts("PASS: session roster ownership, reuse, conflict rejection, and reset");
    return 0;
}
