#ifndef KISAK_SP 
#error This file is for SinglePlayer only 
#endif

#include <universal/q_shared.h>
#include "server.h"
#include "sv_game.h"
#include <client/cl_parse.h>
#include <game/g_local.h>
#include "sv_public.h"
#include <EffectsCore/fx_system.h>
#include <qcommon/session_roster.h>

void __cdecl SV_DirectConnect()
{
    client_t *clients; // r31

    Com_DPrintf(CON_CHANNEL_SERVER, "SVC_DirectConnect ()\n");
    clients = svs.clients;
    memset(svs.clients, 0, sizeof(client_t));
    clients->gentity = SV_GentityNum(0);
    clients->netchan.outgoingSequence = 1;
    SV_InitReliableCommandsForClient(clients);
    clients->state = 1;
    clients->lastUsercmd.serverTime = G_GetTime();
}

void __cdecl SV_SendClientGameState(client_t *client)
{
    if (client != svs.clients)
        MyAssertHandler("c:\\trees\\cod3\\cod3src\\src\\server\\sv_client.cpp", 64, 0, "%s", "client == svs.clients");
    CL_ParseGamestate((char *)sv.configstrings);
}

void __cdecl SV_SendGameState()
{
    CL_ParseGamestate((char *)sv.configstrings);
}

void __cdecl SV_ClientEnterWorld(client_t *client)
{
    const ptrdiff_t slotOffset = client - svs.clients;
    if (slotOffset < 0 || slotOffset >= 1)
    {
        Com_Error(ERR_DROP, "legacy campaign server client pointer is outside its single allocated slot");
        return;
    }
    const int clientNum = static_cast<int>(slotOffset);

    if (client->state != 1)
        MyAssertHandler("c:\\trees\\cod3\\cod3src\\src\\server\\sv_client.cpp", 87, 0, "%s", "client->state == CS_ACTIVE");
    ClientConnect(clientNum);

    session::Participant participant{};
    if (!session::GetSessionRoster().FindByServerSlot(session::ServerSlotId{clientNum}, &participant)
        || !participant.hasEntity)
    {
        Com_Error(ERR_DROP, "campaign server client has no participant/entity ownership binding");
        return;
    }
    client->gentity = SV_GentityNum(participant.entity.value);
}

float __cdecl SV_FX_GetVisibility(const float *start, const float *end)
{
    float ServerVisibility; // fp31

    if (sv.demo.playing)
    {
        return SV_DemoFxVisibility();
    }
    else
    {
        ServerVisibility = FX_GetServerVisibility(start, end);
        SV_RecordFxVisibility(ServerVisibility);
        return ServerVisibility;
    }
}

void __cdecl SV_ExecuteClientCommand(const char *s)
{
    // The SP command queue is still physically local-client-zero only. Resolve
    // that legacy ingress through the session roster before entering game code.
    session::Participant participant{};
    if (!SV_Loaded())
        MyAssertHandler("c:\\trees\\cod3\\cod3src\\src\\server\\sv_client.cpp", 140, 0, "%s", "SV_Loaded()");
    if (!session::GetSessionRoster().FindByServerSlot(session::ServerSlotId{0}, &participant)
        || !participant.hasServerSlot
        || participant.serverSlot.value >= 1
        || svs.clients[participant.serverSlot.value].state != 1)
    {
        MyAssertHandler(
            "c:\\trees\\cod3\\cod3src\\src\\server\\sv_client.cpp",
            141,
            0,
            "%s",
            "svs.clients[0].state == CS_ACTIVE");
        return;
    }
    ClientCommand(participant.serverSlot.value, s);
}

void __cdecl SV_ClientThink(usercmd_s *cmd)
{
    session::Participant participant{};

    if (!SV_Loaded())
        MyAssertHandler("c:\\trees\\cod3\\cod3src\\src\\server\\sv_client.cpp", 155, 0, "%s", "SV_Loaded()");
    if (!session::GetSessionRoster().FindByServerSlot(session::ServerSlotId{0}, &participant)
        || !participant.hasServerSlot
        || !participant.hasEntity
        || participant.serverSlot.value >= 1
        || svs.clients[participant.serverSlot.value].state != 1)
    {
        MyAssertHandler(
            "c:\\trees\\cod3\\cod3src\\src\\server\\sv_client.cpp",
            156,
            0,
            "%s",
            "svs.clients[0].state == CS_ACTIVE");
        return;
    }
    client_t *client = &svs.clients[participant.serverSlot.value];
    memcpy(&client->lastUsercmd, cmd, sizeof(client->lastUsercmd));
    ClientThink(participant.serverSlot.value);
}

// attributes: thunk
gentity_s *__cdecl SV_GetEntityState(int entnum)
{
    return SV_GentityNum(entnum);
}

void __cdecl SV_TrackPlayerDied()
{
    //Live_SetDeaths(++svs.playerDeaths);
}

void __cdecl SV_AddToPlayerScore(int amount)
{
    svs.playerScore += amount;
    //Live_SetScore(svs.playerScore);
}

