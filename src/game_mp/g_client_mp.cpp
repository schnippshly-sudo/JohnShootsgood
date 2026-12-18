#ifndef KISAK_MP
#error This File is MultiPlayer Only
#endif

#include <universal/q_shared.h>
#include <qcommon/t5_world_dispatch.h>
#include <universal/surfaceflags.h>
#include "g_public_mp.h"
#include "g_utils_mp.h"
#include "iw3_campaign_coop.h"
#include "../game/sentient.h"
#include <server_mp/server_mp.h>
#include <server/sv_game.h>
#include <server/sv_world.h>
#include <script/scr_vm.h>
#include <database/db_t4_oat_adapter.h>
#include <qcommon/com_bsp.h>
#include <qcommon/session_roster.h>
#include <bgame/bg_local.h>
#include "g_main_mp.h"
#include "jsg_local_actor.h"
#include <qcommon/jsg_t5_appearance.h>
#if defined(KISAK_T4_ACTOR_RUNTIME)
#include "actor_runtime/game/actor_navigation.h"
#endif
#include <cfloat>
#include <cmath>

void T4_ResetScoreMultiplier(unsigned int clientNum);
namespace
{
bool s_iw3CampaignSpawnPending[MAX_CLIENTS]{};
bool s_iw3CampaignSpawnPendingInitial[MAX_CLIENTS]{};
int s_iw3CampaignInitialPartySpawnsRemaining = 0;
int s_iw3CampaignInitialPartySpawnDeadline = -1;
}

// Shared initial-join and companion spawn selection. The only F.N.G.-specific
// behavior is the opening-room formation; all later joins prefer a point
// behind a nearby active participant. Every candidate is checked against the
// live collision world, current participants, sentients, and local reachability.
static void IW3Campaign_ConsumeInitialPartySpawn(const bool initialPartySpawn)
{
    if (initialPartySpawn && s_iw3CampaignInitialPartySpawnsRemaining > 0)
        --s_iw3CampaignInitialPartySpawnsRemaining;
    if (s_iw3CampaignInitialPartySpawnsRemaining == 0)
        s_iw3CampaignInitialPartySpawnDeadline = -1;
}

bool IW3Campaign_FindParticipantSpawn(gentity_s *leader, int spawningClientNum,
    bool initialPartySpawn, float *out)
{
#if defined(KISAK_T4_ACTOR_RUNTIME)
    if (!leader || !leader->client || !leader->r.inuse || leader->health <= 0
        || leader->client->ps.pm_type != PM_NORMAL || !out)
        return false;

    const char *mapName = Dvar_GetString("mapname");
    const bool openingPartyWindow = initialPartySpawn
        && s_iw3CampaignInitialPartySpawnsRemaining > 0
        && s_iw3CampaignInitialPartySpawnDeadline >= level.time;
    bool fngOpeningRoom = openingPartyWindow && mapName && !I_stricmp(mapName, "killhouse");
    float openingYaw = leader->client->ps.viewangles[1];
    if (fngOpeningRoom)
    {
        const gentity_s *insideStart = nullptr;
        for (int entityNum = level.maxclients; entityNum < level.num_entities; ++entityNum)
        {
            const gentity_s &candidate = g_entities[entityNum];
            if (!candidate.r.inuse || !candidate.targetname)
                continue;
            const char *targetname = SL_ConvertToString(candidate.targetname);
            if (targetname && !I_stricmp(targetname, "inside_start"))
            {
                insideStart = &candidate;
                break;
            }
        }
        fngOpeningRoom = insideStart
            && std::fabs(leader->r.currentOrigin[0] - insideStart->r.currentOrigin[0]) < 256.0f
            && std::fabs(leader->r.currentOrigin[1] - insideStart->r.currentOrigin[1]) < 256.0f
            && std::fabs(leader->r.currentOrigin[2] - insideStart->r.currentOrigin[2]) < 128.0f;
    }

    // The initial F.N.G. formation uses the authored view direction and keeps
    // every candidate ahead of the active initial anchor but offset from the
    // door centerline. The retail inside_start script relocates P1 after its
    // info_player_start spawn, so the party formation follows the live anchor
    // and its authored view angles rather than the obsolete map-start origin.
    // Later joins always use the active anchor's current view and prefer behind it.
    const float yaw = (fngOpeningRoom ? openingYaw : leader->client->ps.viewangles[1])
        * 0.017453292519943295f;
    const float forward[2] = {std::cos(yaw), std::sin(yaw)};
    const float right[2] = {-std::sin(yaw), std::cos(yaw)};
    const float genericDistances[] = {64.0f, 104.0f, 144.0f, 184.0f};
    const float genericLateralOffsets[] = {0.0f, -44.0f, 44.0f, -88.0f, 88.0f};
    const float openingDistances[] = {32.0f, 56.0f, 80.0f, 104.0f};
    const float openingLateralOffsets[] = {-56.0f, 56.0f, -88.0f, 88.0f};
    const float *distances = fngOpeningRoom ? openingDistances : genericDistances;
    const float *lateralOffsets = fngOpeningRoom ? openingLateralOffsets : genericLateralOffsets;
    const int distanceCount = fngOpeningRoom ? ARRAYSIZE(openingDistances) : ARRAYSIZE(genericDistances);
    const int lateralCount = fngOpeningRoom ? ARRAYSIZE(openingLateralOffsets) : ARRAYSIZE(genericLateralOffsets);
    for (int distanceIndex = 0; distanceIndex < distanceCount; ++distanceIndex)
    {
        const float distance = distances[distanceIndex];
        for (int lateralIndex = 0; lateralIndex < lateralCount; ++lateralIndex)
        {
            const float lateral = lateralOffsets[lateralIndex];
            const float sign = fngOpeningRoom ? 1.0f : -1.0f;
            const float x = leader->r.currentOrigin[0] + forward[0] * distance * sign + right[0] * lateral;
            const float y = leader->r.currentOrigin[1] + forward[1] * distance * sign + right[1] * lateral;
            float start[3] = {x, y, leader->r.currentOrigin[2] + 48.0f};
            float end[3] = {x, y, leader->r.currentOrigin[2] - 80.0f};
            trace_t ground{};
            G_TraceCapsule(&ground, start, (float *)vec3_origin, (float *)vec3_origin,
                end, spawningClientNum, MASK_PLAYERSOLID);
            if (ground.startsolid || ground.allsolid || ground.fraction >= 1.0f || ground.normal[2] < 0.7f)
                continue;
            float candidate[3] = {x, y, start[2] + (end[2] - start[2]) * ground.fraction + 1.0f};
            trace_t clearance{};
            G_TraceCapsule(&clearance, candidate, (float *)playerMins, (float *)playerMaxs,
                candidate, spawningClientNum, MASK_PLAYERSOLID);
            if (clearance.startsolid || clearance.allsolid)
                continue;

            bool separated = true;
            for (int slot = 0; slot < level.maxclients; ++slot)
            {
                if (slot == spawningClientNum || !g_entities[slot].r.inuse || !g_entities[slot].client
                    || level.clients[slot].sess.connected != CON_CONNECTED
                    || level.clients[slot].ps.pm_type >= PM_DEAD)
                    continue;
                const float dx = candidate[0] - g_entities[slot].r.currentOrigin[0];
                const float dy = candidate[1] - g_entities[slot].r.currentOrigin[1];
                const float dz = candidate[2] - g_entities[slot].r.currentOrigin[2];
                if (std::fabs(dz) < 72.0f && dx * dx + dy * dy < 56.0f * 56.0f)
                {
                    separated = false;
                    break;
                }
            }
            if (!separated)
                continue;

            for (int entityNum = level.maxclients; entityNum < level.num_entities && separated; ++entityNum)
            {
                const gentity_s &other = g_entities[entityNum];
                if (!other.r.inuse || !other.sentient || other.health <= 0)
                    continue;
                const float dx = candidate[0] - other.r.currentOrigin[0];
                const float dy = candidate[1] - other.r.currentOrigin[1];
                const float dz = candidate[2] - other.r.currentOrigin[2];
                if (std::fabs(dz) < 80.0f && dx * dx + dy * dy < 64.0f * 64.0f)
                    separated = false;
            }
            if (!separated)
                continue;

            bool reachable = false;
            if (fngOpeningRoom)
            {
                // The opening room has no guarantee of a navigable pathnode
                // graph. Require a collision-clear body-width corridor instead
                // so companions do not get assigned beyond its closed door.
                trace_t localRoute{};
                G_TraceCapsule(&localRoute, leader->r.currentOrigin,
                    (float *)playerMins, (float *)playerMaxs, candidate,
                    leader->s.number, MASK_PLAYERSOLID);
                reachable = !localRoute.startsolid && !localRoute.allsolid && localRoute.fraction >= 0.98f;
            }
            else
            {
                path_t route{};
                Path_Begin(&route);
                route.eTeam = TEAM_ALLIES;
                reachable = Path_FindPath(&route, TEAM_ALLIES, candidate, leader->r.currentOrigin, true);
            }
            if (!reachable)
                continue;

            Vec3Copy(candidate, out);
            Com_Printf(CON_CHANNEL_SERVER,
                "CoD4 campaign participant spawn candidate accepted: map=%s mode=%s anchor=%d participant=%d origin=[%.1f %.1f %.1f] ground=clear hull=clear party=clear npc=clear route=clear.\n",
                mapName ? mapName : "<unknown>", fngOpeningRoom ? "fng-opening-front" : "nearby-behind",
                leader->s.number, spawningClientNum, out[0], out[1], out[2]);
            return true;
        }
    }
#endif
    return false;
}

// Choose the active party member closest to the group's center. A late join
// must follow the current party cluster even if P1 has moved to another area.
static gentity_s *IW3Campaign_SelectSpawnAnchor(const int spawningClientNum)
{
    float center[3] = {};
    int activeCount = 0;
    for (int slot = 0; slot < level.maxclients; ++slot)
    {
        if (slot == spawningClientNum || !g_entities[slot].r.inuse || !g_entities[slot].client
            || level.clients[slot].sess.connected != CON_CONNECTED
            || level.clients[slot].sess.sessionState != SESS_STATE_PLAYING
            || level.clients[slot].ps.pm_type != PM_NORMAL || g_entities[slot].health <= 0)
            continue;
        for (int axis = 0; axis < 3; ++axis)
            center[axis] += g_entities[slot].r.currentOrigin[axis];
        ++activeCount;
    }
    if (!activeCount)
        return nullptr;
    for (float &component : center)
        component /= static_cast<float>(activeCount);

    gentity_s *best = nullptr;
    float bestDistanceSquared = FLT_MAX;
    for (int slot = 0; slot < level.maxclients; ++slot)
    {
        if (slot == spawningClientNum || !g_entities[slot].r.inuse || !g_entities[slot].client
            || level.clients[slot].sess.connected != CON_CONNECTED
            || level.clients[slot].sess.sessionState != SESS_STATE_PLAYING
            || level.clients[slot].ps.pm_type != PM_NORMAL || g_entities[slot].health <= 0)
            continue;
        const float dx = g_entities[slot].r.currentOrigin[0] - center[0];
        const float dy = g_entities[slot].r.currentOrigin[1] - center[1];
        const float dz = g_entities[slot].r.currentOrigin[2] - center[2];
        const float distanceSquared = dx * dx + dy * dy + dz * dz;
        if (distanceSquared < bestDistanceSquared)
        {
            bestDistanceSquared = distanceSquared;
            best = &g_entities[slot];
        }
    }
    return best;
}

// Used by the Bot Warfare adapter before it allocates or retains a test client.
bool IW3Campaign_FindCompanionSpawn(gentity_s *leader, float *out)
{
    const bool initialPartySpawn = s_iw3CampaignInitialPartySpawnsRemaining > 0
        && s_iw3CampaignInitialPartySpawnDeadline >= level.time;
    return IW3Campaign_FindParticipantSpawn(leader, ENTITYNUM_NONE, initialPartySpawn, out);
}

void G_EnterRetainedIW3CampaignCompanions()
{
    if (!DB_IsIW3CampaignSession() || sv.state != SS_GAME
        || level.clients[0].sess.connected != CON_CONNECTED
        || svs.clients[0].bIsTestClient)
        return;

    gentity_s *anchor = IW3Campaign_SelectSpawnAnchor(ENTITYNUM_NONE);
    if (!anchor)
        return;

    // A retained test client has no network peer to acknowledge the new
    // gamestate. Keep its slot bound until the authored intro permits a spawn.
    for (int clientNum = 1; clientNum < level.maxclients; ++clientNum)
    {
        client_t &client = svs.clients[clientNum];
        if (!client.bIsTestClient || client.header.state != CS_CONNECTED)
            continue;

        float spawnOrigin[3];
        if (!IW3Campaign_FindCompanionSpawn(anchor, spawnOrigin))
            return;

        usercmd_s nullCommand{};
        SV_SendClientGameState(&client);
        SV_ClientEnterWorld(&client, &nullCommand);
    }
}

void G_ProcessIW3CampaignPendingParticipantSpawns()
{
    if (!DB_IsIW3CampaignSession() || sv.state != SS_GAME)
        return;

    for (int clientNum = 1; clientNum < level.maxclients; ++clientNum)
    {
        if (!s_iw3CampaignSpawnPending[clientNum]
            || svs.clients[clientNum].header.state != CS_ACTIVE
            || level.clients[clientNum].sess.connected != CON_CONNECTED)
            continue;

        gentity_s *anchor = IW3Campaign_SelectSpawnAnchor(clientNum);
        if (!anchor)
            continue;

        float origin[3];
        const bool initialPartySpawn = s_iw3CampaignSpawnPendingInitial[clientNum];
        if (!IW3Campaign_FindParticipantSpawn(anchor, clientNum, initialPartySpawn, origin))
            continue;

        float angles[3] = {0.0f, anchor->client->ps.viewangles[1], 0.0f};
        gclient_s &client = level.clients[clientNum];
        const int wasInitializing = level.initializing;
        client.sess.sessionState = SESS_STATE_PLAYING;
        client.sess.cs.team = TEAM_ALLIES;
        client.ps.pm_type = PM_NORMAL;
        if (svs.clients[clientNum].bIsTestClient)
            SV_BotClearUsercmd(clientNum);
        level.initializing = 1;
        ClientSpawn(&g_entities[clientNum], origin, angles);
        level.initializing = wasInitializing;
        s_iw3CampaignSpawnPending[clientNum] = false;
        s_iw3CampaignSpawnPendingInitial[clientNum] = false;
        IW3Campaign_ConsumeInitialPartySpawn(initialPartySpawn);
        CalculateRanks();
        if (svs.clients[clientNum].bIsTestClient)
            GScr_IW3CampaignBotWarfareClientSpawned(&g_entities[clientNum]);
        Com_Printf(CON_CHANNEL_SERVER,
            "CoD4 campaign deferred participant spawn completed: client=%d origin=[%.1f %.1f %.1f].\n",
            clientNum, origin[0], origin[1], origin[2]);
    }
}

void __cdecl SetClientViewAngle(gentity_s *ent, const float *angle)
{
    double v2; // st7
    double v3; // st7
    float v4; // [esp+8h] [ebp-7Ch]
    float v5; // [esp+14h] [ebp-70h]
    float v6; // [esp+18h] [ebp-6Ch]
    float v7; // [esp+1Ch] [ebp-68h]
    float v8; // [esp+20h] [ebp-64h]
    float v9; // [esp+24h] [ebp-60h]
    float v10; // [esp+28h] [ebp-5Ch]
    float v11; // [esp+2Ch] [ebp-58h]
    float v12; // [esp+30h] [ebp-54h]
    float v13; // [esp+34h] [ebp-50h]
    float v14; // [esp+38h] [ebp-4Ch]
    float v15; // [esp+3Ch] [ebp-48h]
    float *viewangles; // [esp+40h] [ebp-44h]
    float v17; // [esp+4Ch] [ebp-38h]
    float v18; // [esp+50h] [ebp-34h]
    float v19; // [esp+54h] [ebp-30h]
    float v20; // [esp+58h] [ebp-2Ch]
    float v21; // [esp+5Ch] [ebp-28h]
    float v22; // [esp+60h] [ebp-24h]
    float v23; // [esp+64h] [ebp-20h]
    float v24; // [esp+68h] [ebp-1Ch]
    float v25; // [esp+6Ch] [ebp-18h]
    float fDeltab; // [esp+70h] [ebp-14h]
    float fDelta; // [esp+70h] [ebp-14h]
    float fDeltac; // [esp+70h] [ebp-14h]
    float fDeltad; // [esp+70h] [ebp-14h]
    float fDeltaa; // [esp+70h] [ebp-14h]
    float fDeltae; // [esp+70h] [ebp-14h]
    float newAngle[3]; // [esp+74h] [ebp-10h]
    int32_t i; // [esp+80h] [ebp-4h]

    newAngle[0] = *angle;
    newAngle[1] = angle[1];
    newAngle[2] = angle[2];
    if ((ent->client->ps.pm_flags & PMF_PRONE) != 0 && (ent->client->ps.eFlags & 0x300) == 0)
    {
        fDeltab = AngleDelta(ent->client->ps.proneDirection, newAngle[1]);
        v25 = fDeltab * 0.002777777845039964f;
        v15 = v25 + 0.5;
        v14 = floor(v15);
        fDelta = (v25 - v14) * 360.0;
        if (bg_prone_yawcap->current.value < (double)fDelta || fDelta < -bg_prone_yawcap->current.value)
        {
            if (bg_prone_yawcap->current.value >= (double)fDelta)
                v2 = fDelta + bg_prone_yawcap->current.value;
            else
                v2 = fDelta - bg_prone_yawcap->current.value;
            fDeltac = v2;
            ent->client->ps.delta_angles[1] = ent->client->ps.delta_angles[1] + fDeltac;
            if (fDeltac <= 0.0f)
            {
                v12 = ent->client->ps.proneDirection + bg_prone_yawcap->current.value;
                newAngle[1] = AngleNormalize360(v12);
            }
            else
            {
                v13 = ent->client->ps.proneDirection - bg_prone_yawcap->current.value;
                newAngle[1] = AngleNormalize360(v13);
            }
        }
        fDeltad = AngleDelta(ent->client->ps.proneTorsoPitch, newAngle[0]);
        v24 = fDeltad * 0.002777777845039964f;
        v11 = v24 + 0.5f;
        v10 = floor(v11);
        fDeltaa = (v24 - v10) * 360.0f;
        if (fDeltaa > 45.0f || fDeltaa < -45.0f)
        {
            if (fDeltaa <= 45.0f)
                v3 = fDeltaa + 45.0f;
            else
                v3 = fDeltaa - 45.0f;
            fDeltae = v3;
            ent->client->ps.delta_angles[0] = ent->client->ps.delta_angles[0] + fDeltae;
            if (fDeltae <= 0.0f)
            {
                v20 = ent->client->ps.proneTorsoPitch + 45.0f;
                v21 = v20 * 0.002777777845039964f;
                v7 = v21 + 0.5f;
                v6 = floor(v7);
                newAngle[0] = (v21 - v6) * 360.0f;
            }
            else
            {
                v22 = ent->client->ps.proneTorsoPitch - 45.0f;
                v23 = v22 * 0.002777777845039964f;
                v9 = v23 + 0.5f;
                v8 = floor(v9);
                newAngle[0] = (v23 - v8) * 360.0f;
            }
        }
    }
    for (i = 0; i < 3; ++i)
    {
        v18 = newAngle[i] - (float)ent->client->sess.cmd.angles[i] * 0.0054931640625f;
        v19 = v18 * 0.002777777845039964f;
        v5 = v19 + 0.5f;
        v4 = floor(v5);
        v17 = (v19 - v4) * 360.0f;
        ent->client->ps.delta_angles[i] = v17;
    }
    ent->r.currentAngles[0] = newAngle[0];
    ent->r.currentAngles[1] = newAngle[1];
    ent->r.currentAngles[2] = newAngle[2];
    viewangles = ent->client->ps.viewangles;
    *viewangles = ent->r.currentAngles[0];
    viewangles[1] = ent->r.currentAngles[1];
    viewangles[2] = ent->r.currentAngles[2];
}

void __cdecl G_GetPlayerViewOrigin(const playerState_s *ps, float *origin)
{
    if ((ps->eFlags & 0x300) != 0)
    {
        iassert(ps->viewlocked);
        iassert(ps->viewlocked_entNum != ENTITYNUM_NONE);
        if (!G_DObjGetWorldTagPos(&g_entities[ps->viewlocked_entNum], scr_const.tag_player, origin))
            Com_Error(ERR_DROP, "G_GetPlayerViewOrigin: Couldn't find [tag_player] on turret");
    }
    else
    {
        BG_GetPlayerViewOrigin(ps, origin, level.time);
    }
}

void __cdecl ClientUserinfoChanged(uint32_t clientNum)
{
    gclient_s *client; // [esp+0h] [ebp-814h]
    char oldname[1024]; // [esp+4h] [ebp-810h] BYREF
    char userinfo[1024]; // [esp+404h] [ebp-410h] BYREF
    clientInfo_t *ci; // [esp+808h] [ebp-Ch]
    gentity_s *ent; // [esp+80Ch] [ebp-8h]
    const char *s; // [esp+810h] [ebp-4h]

    ent = &g_entities[clientNum];
    client = ent->client;
    if (clientNum >= 0x40)
        MyAssertHandler(
            ".\\game_mp\\g_client_mp.cpp",
            207,
            0,
            "clientNum doesn't index MAX_CLIENTS\n\t%i not in [0, %i)",
            clientNum,
            64);
    SV_GetUserinfo(clientNum, userinfo, 1024);
    if (!Info_Validate(userinfo))
        strcpy(userinfo, "\\name\\badinfo");
    client->sess.localClient = SV_IsLocalClient(clientNum);
    s = Info_ValueForKey(userinfo, "cg_predictItems");
    if (atoi(s))
        client->sess.predictItemPickup = 1;
    else
        client->sess.predictItemPickup = 0;
    if (client->sess.connected == CON_CONNECTED && level.manualNameChange)
    {
        s = Info_ValueForKey(userinfo, "name");
        ClientCleanName(s, client->sess.newnetname, 16);
    }
    else
    {
        I_strncpyz(oldname, client->sess.cs.name, 1024);
        s = Info_ValueForKey(userinfo, "name");
        ClientCleanName(s, client->sess.cs.name, 16);
        I_strncpyz(client->sess.newnetname, client->sess.cs.name, 16);
    }
    if (clientNum >= 0x40)
        MyAssertHandler(
            ".\\game_mp\\g_client_mp.cpp",
            253,
            0,
            "clientNum doesn't index MAX_CLIENTS\n\t%i not in [0, %i)",
            clientNum,
            64);
    ci = &level_bgs.clientinfo[clientNum];
    if (!ci->infoValid)
        MyAssertHandler(".\\game_mp\\g_client_mp.cpp", 255, 0, "%s", "ci->infoValid");
    ci->clientNum = clientNum;
    I_strncpyz(ci->name, client->sess.cs.name, 16);
    ci->team = client->sess.cs.team;
}

void __cdecl ClientCleanName(const char *in, char *out, int32_t outSize)
{
    char v3; // [esp+3h] [ebp-11h]
    int32_t len; // [esp+4h] [ebp-10h]
    int32_t colorlessLen; // [esp+8h] [ebp-Ch]
    char *p; // [esp+Ch] [ebp-8h]
    int32_t spaces; // [esp+10h] [ebp-4h]
    int32_t outSizea; // [esp+24h] [ebp+10h]

    outSizea = outSize - 1;
    len = 0;
    colorlessLen = 0;
    p = out;
    *out = 0;
    spaces = 0;
    while (1)
    {
        v3 = *in++;
        if (!v3)
            break;
        if (*p || v3 != 32)
        {
            if (v3 == 94)
            {
                if (*in)// KISAK: a name ending in '^' must not skip past the terminator
                    ++in;
            }
            else
            {
                if (v3 != 32)
                {
                    spaces = 0;
                    goto LABEL_11;
                }
                if (++spaces <= 3)
                {
                LABEL_11:
                    if (len > outSizea - 1)
                        break;
                    *out++ = v3;
                    ++colorlessLen;
                    ++len;
                }
            }
        }
    }
    *out = 0;
    if (!*p || !colorlessLen)
        I_strncpyz(p, "UnnamedPlayer", outSizea);
}

char *__cdecl ClientConnect(uint32_t clientNum, uint16_t scriptPersId)
{
    gclient_s *client; // [esp+14h] [ebp-418h]
    XAnimTree_s *pXAnimTree; // [esp+18h] [ebp-414h]
    char userinfo[1024]; // [esp+1Ch] [ebp-410h] BYREF
    clientInfo_t *ci; // [esp+420h] [ebp-Ch]
    gentity_s *ent; // [esp+424h] [ebp-8h]
    const char *value; // [esp+428h] [ebp-4h]
    const bool iw3CampaignCoop = Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname"));
    const bool iw4Campaign = DB_IsIW4CampaignSession();
    const bool t5NativeTDM = G_T5NativeTDMActive();

#if defined(KISAK_UNIFIED_T5_PROVIDER) && defined(KISAK_UNIFIED_RUNTIME)
    if(clientNum<MAX_CLIENTS) g_jsgLocalActorSlots[clientNum]=g_jsgLocalActorConnecting;
#endif

    if (iw4Campaign && (clientNum != 0 || svs.clients[clientNum].header.netchan.remoteAddress.type != NA_LOOPBACK))
        return const_cast<char *>("Team Player requires a single local player.");

    if (!scriptPersId)
        MyAssertHandler(".\\game_mp\\g_client_mp.cpp", 302, 0, "%s", "scriptPersId");
    IW3Campaign_SetReviveUsePriority(clientNum, false);
    if (DB_IsT4CoopSession()) T4_ResetScoreMultiplier(clientNum);
    ent = &g_entities[clientNum];
    s_iw3CampaignSpawnPending[clientNum] = false;
    s_iw3CampaignSpawnPendingInitial[clientNum] = false;
    client = &level.clients[clientNum];
    if (t5NativeTDM) G_T5NativeResetClient(clientNum);
    ClientClearFields(client);
    memset((uint8_t *)client, 0, sizeof(gclient_s));
    client->groundTiltEntNum = ENTITYNUM_NONE;
    if (clientNum >= 0x40)
        MyAssertHandler(
            ".\\game_mp\\g_client_mp.cpp",
            313,
            0,
            "clientNum doesn't index MAX_CLIENTS\n\t%i not in [0, %i)",
            clientNum,
            64);
    ci = &level_bgs.clientinfo[clientNum];
    pXAnimTree = ci->pXAnimTree;
    memset((uint8_t *)ci, 0, sizeof(clientInfo_t));
    ci->pXAnimTree = pXAnimTree;
    ci->infoValid = 1;
    ci->nextValid = 1;
    client->sess.connected = CON_CONNECTING;
    client->sess.scriptPersId = scriptPersId;
    client->sess.cs.team = (team_t)RETURN_ZERO32();
    client->sess.sessionState = SESS_STATE_SPECTATOR;
    client->spectatorClient = -1;
    client->sess.forceSpectatorClient = -1;
    client->sess.killCamEntity = -1;
    G_InitGentity(ent);
    ent->handler = ENT_HANDLER_NULL;
    ent->client = client;
    if (DB_IsT4CoopSession() || iw3CampaignCoop || iw4Campaign || t5NativeTDM)
    {
        sentient_s *sentient = Sentient_Alloc();
        if (!sentient)
            Com_Error(ERR_DROP, "No sentient available for gameplay client %u.\n", clientNum);
        ent->sentient = sentient;
        sentient->ent = ent;
        // SP player sentients start on the allied side before the connecting
        // callback runs. The MP session team is a separate network/UI field.
        sentient->eTeam = t5NativeTDM ? TEAM_SPECTATOR : TEAM_ALLIES;
        sentient->maxVisibleDist = 8192.0f;
        sentient->attackerAccuracy = 1.0f;
    }
    if (DB_IsT4CoopSession() || iw3CampaignCoop || iw4Campaign || t5NativeTDM)
    {
        // The CoD4 SP startup scripts read health before the campaign spawn.
        // Seed it at connect so maxhealth = health doesn't clamp to one.
        const int maxHealth = t5NativeTDM ? 100 : Dvar_GetInt("g_player_maxhealth");
        client->sess.maxHealth = maxHealth;
        client->ps.stats[STAT_MAX_HEALTH] = maxHealth;
        client->ps.stats[STAT_HEALTH] = maxHealth;
        ent->maxHealth = maxHealth;
        ent->health = maxHealth;
    }
    if (t5NativeTDM)
    {
        client->sess.cs.team = TEAM_SPECTATOR;
        client->ps.pm_type = PM_SPECTATOR;
        ent->health = 0;
        ent->takedamage = 0;
        client->ps.jsgController = JSG_CONTROLLER_T5;
        client->ps.jsgCharacter = JSG_CHARACTER_T5;
    }
    ent->s.clientNum = clientNum;
    client->sess.cs.clientIndex = clientNum;
    client->ps.clientNum = clientNum;
    client->sess.moveSpeedScaleMultiplier = 1.0f;
    client->ps.moveSpeedScaleMultiplier = client->sess.moveSpeedScaleMultiplier;
    if (client->ps.eFlags)
        MyAssertHandler(".\\game_mp\\g_client_mp.cpp", 344, 0, "%s", "!client->ps.eFlags");
    if (ent->r.svFlags)
        MyAssertHandler(".\\game_mp\\g_client_mp.cpp", 345, 0, "%s", "!ent->r.svFlags");
    ClientUserinfoChanged(clientNum);
    SV_GetUserinfo(clientNum, userinfo, 1024);
    if (client->sess.localClient
        || (value = Info_ValueForKey(userinfo, "password"), !g_password->current.string[0])
        || !I_stricmp(g_password->current.string, "none")
        || !strcmp(g_password->current.string, value))
    {
        if (!iw3CampaignCoop && !iw4Campaign
            && (!t5NativeTDM || GScr_T5NativeTDMCallbacksLoaded())
#if defined(KISAK_UNIFIED_T5_PROVIDER) && defined(KISAK_UNIFIED_RUNTIME)
            && !g_jsgLocalActorSlots[clientNum]
#endif
           )
            Scr_PlayerConnect(ent);
        CalculateRanks();
        return 0;
    }
    else
    {
        G_FreeEntity(ent);
        return (char*)"GAME_INVALIDPASSWORD";
    }
}

void __cdecl ClientClearFields(gclient_s *client)
{
    client->useHoldEntity.setEnt(NULL);
}

namespace
{
class ScopedServerBgsContext
{
public:
    explicit ScopedServerBgsContext(bgs_t *context) : previous_(bgs)
    {
        bgs = context;
    }

    ~ScopedServerBgsContext()
    {
        bgs = previous_;
    }

private:
    bgs_t *previous_;
};
}

void __cdecl ClientBegin(int32_t clientNum)
{
    extern void G_T4_SendCampaignObjectives(int clientNum);
    gclient_s *client; // [esp+0h] [ebp-4h]

    client = &level.clients[clientNum];
    if (DB_IsIW4CampaignSession())
    {
        G_SetIW4CampaignDeathShield(clientNum, false);
        float spawnOrigin[3], spawnAngles[3];
        if (!G_GetIW3CampaignSpawnPoint(spawnOrigin, spawnAngles))
            Com_Error(ERR_DROP, "IW4 campaign map %s has no authored info_player_start.", Dvar_GetString("mapname"));

        client->sess.connected = CON_CONNECTED;
        client->sess.sessionState = SESS_STATE_PLAYING;
        client->sess.cs.team = TEAM_ALLIES;
        client->sess.maxHealth = Dvar_GetInt("g_player_maxhealth");
        client->ps.pm_type = PM_NORMAL;
        const int wasInitializing = level.initializing;
        level.initializing = 1;
        ClientSpawn(&g_entities[clientNum], spawnOrigin, spawnAngles);
        if (const dvar_s *diagnostics = Dvar_FindVar("iw4_campaignPlayerDiagnostics");
            diagnostics && diagnostics->type == DVAR_TYPE_BOOL && diagnostics->current.enabled)
        {
            gentity_s *player = &g_entities[clientNum];
            const playerState_s &ps = player->client->ps;
            const float traceStart[3] = {ps.origin[0], ps.origin[1], ps.origin[2] + 128.0f};
            const float traceEnd[3] = {ps.origin[0], ps.origin[1], ps.origin[2] - 4096.0f};
            trace_t movementTrace{};
            G_TraceCapsule(&movementTrace, traceStart, player->r.mins, player->r.maxs,
                traceEnd, player->s.number, MASK_PLAYERSOLID);
            trace_t bspTrace{};
            CM_BoxTrace(&bspTrace, traceStart, traceEnd, player->r.mins, player->r.maxs,
                0, MASK_PLAYERSOLID);
            trace_t staticModelTrace{};
            staticModelTrace.fraction = 1.0f;
            staticModelTrace.surfaceFlags = SURF_INVALID;
            CM_PointTraceStaticModels(&staticModelTrace, traceStart, traceEnd, MASK_PLAYERSOLID);
            Com_Printf(CON_CHANNEL_SERVER,
                "IW4 campaign initial player probe: client=%d sourceSpawn=[%.2f %.2f %.2f] psOrigin=[%.2f %.2f %.2f] entityOrigin=[%.2f %.2f %.2f] angles=[%.2f %.2f %.2f] velocity=[%.2f %.2f %.2f] pmType=%d pmFlags=0x%x ground=%u linked=%d maxHealth=%d entHealth=%d psHealth=%d psMaxHealth=%d clipmask=0x%x contents=0x%x bounds=[%.1f %.1f %.1f]..[%.1f %.1f %.1f] cmStaticModels=%u; moveCapsule f=%.4f hit=%u contents=0x%x startsolid=%d allsolid=%d normal=[%.2f %.2f %.2f]; bspCapsule f=%.4f contents=0x%x startsolid=%d allsolid=%d normal=[%.2f %.2f %.2f]; staticModelPoint f=%.4f contents=0x%x startsolid=%d allsolid=%d normal=[%.2f %.2f %.2f].\n",
                clientNum, spawnOrigin[0], spawnOrigin[1], spawnOrigin[2],
                ps.origin[0], ps.origin[1], ps.origin[2],
                player->r.currentOrigin[0], player->r.currentOrigin[1], player->r.currentOrigin[2],
                ps.viewangles[0], ps.viewangles[1], ps.viewangles[2],
                ps.velocity[0], ps.velocity[1], ps.velocity[2], ps.pm_type, ps.pm_flags,
                ps.groundEntityNum, player->tagInfo ? 1 : 0,
                player->client->sess.maxHealth, player->health,
                ps.stats[STAT_HEALTH], ps.stats[STAT_MAX_HEALTH], player->clipmask, player->r.contents,
                player->r.mins[0], player->r.mins[1], player->r.mins[2],
                player->r.maxs[0], player->r.maxs[1], player->r.maxs[2], cm.numStaticModels,
                movementTrace.fraction, Trace_GetEntityHitId(&movementTrace), movementTrace.contents,
                movementTrace.startsolid, movementTrace.allsolid,
                movementTrace.normal[0], movementTrace.normal[1], movementTrace.normal[2],
                bspTrace.fraction, bspTrace.contents, bspTrace.startsolid, bspTrace.allsolid,
                bspTrace.normal[0], bspTrace.normal[1], bspTrace.normal[2],
                staticModelTrace.fraction, staticModelTrace.contents, staticModelTrace.startsolid,
                staticModelTrace.allsolid, staticModelTrace.normal[0], staticModelTrace.normal[1],
                staticModelTrace.normal[2]);
        }
        CalculateRanks();

        // MW2 SP defers the authored map main until the local player exists.
        // Re-enter the original SP loading window here so actors created by
        // that main use loading-time spawn placement and visibility rules.
        level.campaignLoading = IW3_CAMPAIGN_LOADING_LEVEL;
        level.campaignLoadingStartFrame = level.framenum;
        Scr_SetLoading(1);
        // Retail maps/_load enumerates the spawned player and sets level.player.
        ScopedServerBgsContext bgsContext(&level_bgs);
        Scr_LoadLevel();
        level.initializing = wasInitializing;
        return;
    }
    if (Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname")))
    {
        float spawnOrigin[3];
        float spawnAngles[3];
        const int wasInitializing = level.initializing;
        const bool isBotWarfareTestClient = svs.clients[clientNum].bIsTestClient;
        const bool isCampaignHost = clientNum == 0 && !isBotWarfareTestClient;
        bool haveSafeSpawn = true;

        // Match the campaign host lifecycle: establish the participant at its
        // authored start in ClientBegin, then run the retail map main once.
        client->sess.connected = CON_CONNECTED;
        client->sess.sessionState = SESS_STATE_PLAYING;
        // Campaign actors and every campaign Bot Warfare player share the
        // authored allied side. This is only a sentient/team classification;
        // the campaign branch still bypasses all MP team/class callbacks.
        client->sess.cs.team = TEAM_ALLIES;
        client->sess.maxHealth = Dvar_GetInt("g_player_maxhealth");
        client->ps.pm_type = PM_NORMAL;
        G_ResetIW3CampaignDamageState(clientNum);

        if (isCampaignHost)
        {
            for (int slot = 0; slot < MAX_CLIENTS; ++slot)
            {
                s_iw3CampaignSpawnPending[slot] = false;
                s_iw3CampaignSpawnPendingInitial[slot] = false;
            }
            int expectedHumanMembers = Dvar_FindVar("iw3_campaign_expected_humans")
                ? Dvar_GetInt("iw3_campaign_expected_humans")
                : session::GetSessionRoster().PartyMemberCount(session::PartyRole::LocalHuman);
            if (expectedHumanMembers < 1)
                expectedHumanMembers = 1;
            int expectedPartyMembers = expectedHumanMembers + Dvar_GetInt("iw3_campaign_bot_warfare_count");
            if (expectedPartyMembers <= 0)
                expectedPartyMembers = session::GetSessionRoster().PartyMemberCount();
            if (expectedPartyMembers > level.maxclients)
                expectedPartyMembers = level.maxclients;
            s_iw3CampaignInitialPartySpawnsRemaining = expectedPartyMembers > 1
                ? expectedPartyMembers - 1 : 0;
            s_iw3CampaignInitialPartySpawnDeadline = s_iw3CampaignInitialPartySpawnsRemaining > 0
                ? level.time + 120000 : -1;
            Com_Printf(CON_CHANNEL_SERVER,
                "Campaign initial participant formation armed: humans=%d companions=%d remainingSecondary=%d deadline=%d.\n",
                expectedHumanMembers, Dvar_GetInt("iw3_campaign_bot_warfare_count"),
                s_iw3CampaignInitialPartySpawnsRemaining, s_iw3CampaignInitialPartySpawnDeadline);
        }
        const bool initialPartySpawn = !isCampaignHost
            && s_iw3CampaignInitialPartySpawnsRemaining > 0
            && s_iw3CampaignInitialPartySpawnDeadline >= level.time;
        if (!G_GetIW3CampaignSpawnPoint(spawnOrigin, spawnAngles))
            Com_Error(ERR_DROP, "CoD4 campaign map %s cannot initialize its player without info_player_start.\n",
                Dvar_GetString("mapname"));

        if (!isCampaignHost)
        {
            haveSafeSpawn = false;
            gentity_s *anchor = IW3Campaign_SelectSpawnAnchor(clientNum);
            if (anchor)
                haveSafeSpawn = IW3Campaign_FindParticipantSpawn(anchor, clientNum, initialPartySpawn, spawnOrigin);
            if (anchor)
            {
                spawnAngles[0] = 0.0f;
                spawnAngles[1] = anchor->client->ps.viewangles[1];
                spawnAngles[2] = 0.0f;
            }
            if (!haveSafeSpawn)
            {
                if (isBotWarfareTestClient)
                {
                    Com_PrintWarning(CON_CHANNEL_SERVER,
                        "Campaign companion: no nearby safe spawn is available; releasing its slot for a later retry.\n");
                    SV_DropClient(&svs.clients[clientNum], "EXE_DISCONNECTED", false);
                    return;
                }

                // Keep a human join connected as a spectator until the shared
                // selector finds a safe local position. Never send a joining
                // participant back to an obsolete mission-start spawn.
                s_iw3CampaignSpawnPending[clientNum] = true;
                s_iw3CampaignSpawnPendingInitial[clientNum] = initialPartySpawn;
                client->sess.sessionState = SESS_STATE_SPECTATOR;
                client->ps.pm_type = PM_SPECTATOR;
                Com_Printf(CON_CHANNEL_SERVER,
                    "CoD4 campaign participant spawn deferred: client=%d awaits a safe nearby location.\n", clientNum);
                return;
            }
        }

        level.initializing = 1;
        if (isBotWarfareTestClient)
        {
            // Put the native NA_BOT slot under neutral scripted control before
            // its first simulated frame; the unmanaged fallback generates
            // random stance and movement buttons during ClientBegin.
            SV_BotClearUsercmd(clientNum);
        }
        ClientSpawn(&g_entities[clientNum], spawnOrigin, spawnAngles);
        if (initialPartySpawn && haveSafeSpawn)
            IW3Campaign_ConsumeInitialPartySpawn(true);
        CalculateRanks();
        if (isCampaignHost)
        {
            // Retail CoD4 SP exposes the initialized local player as
            // level.player before it enters the authored map main. Many map
            // mains use it before maps/_load.gsc runs, so establish the same
            // script variable in the unified campaign lifecycle.
            GScr_SetIW3CampaignLevelPlayer(&g_entities[clientNum]);
            G_RunActorTypeLoadScripts();
            G_FinishIW3CampaignActorAnimationScripts();
            GScr_RunIW3CampaignLevelMain();
            GScr_StartupIW3CampaignBotWarfare();
        }
        else if (isBotWarfareTestClient)
        {
            // This path registers a genuine NA_BOT test client with the
            // campaign Bot Warfare adapter after its player state exists.
            GScr_IW3CampaignBotWarfareClientSpawned(&g_entities[clientNum]);
        }
        level.initializing = wasInitializing;

        Com_Printf(CON_CHANNEL_SERVER,
            "CoD4 campaign player initialized in ClientBegin: client %d connected %d, session %d, team %d, pm_type %d, health %d, weapon %d, origin [%.1f %.1f %.1f].\n",
            clientNum, client->sess.connected, client->sess.sessionState, client->sess.cs.team, client->ps.pm_type,
            g_entities[clientNum].health, client->ps.weapon, client->ps.origin[0], client->ps.origin[1], client->ps.origin[2]);
        return;
    }
    if (G_T5NativeTDMActive())
    {
        client->sess.connected = CON_CONNECTED;
        client->sess.maxHealth = 100;
        G_T5NativeSetTeam(clientNum, TEAM_SPECTATOR);
        client->ps.jsgT5Selection = JSG_T5_UNASSIGNED;
        const bool bot = svs.clients && svs.clients[clientNum].bIsTestClient
            && svs.clients[clientNum].header.netchan.remoteAddress.type == NA_BOT;
        if (bot)
        {
            if (G_T5NativeSetTeam(clientNum, G_T5NativeChooseTeam(clientNum)))
                G_T5NativeSetClass(clientNum, clientNum & 1);
        }
        if (Scr_IsSystemActive())
            Scr_Notify(&g_entities[clientNum], scr_const.begin, 0);
        CalculateRanks();
        Com_Printf(CON_CHANNEL_SERVER,
            "T5 startup: slot=%d bot=%d team=%d class=%d selection=%d session=%d pm=%d weapon=%d ammo=%d health=%d linked=%d damageable=%d spawns=%d.\n",
            clientNum, bot, client->sess.cs.team, G_T5NativeGetClass(clientNum), client->ps.jsgT5Selection,
            client->sess.sessionState, client->ps.pm_type, client->ps.weapon, client->ps.ammo[0],
            g_entities[clientNum].health, g_entities[clientNum].r.linked, g_entities[clientNum].takedamage,
            client->ps.stats[STAT_SPAWN_COUNT]);
        return;
    }
    client->sess.connected = CON_CONNECTED;
    client->ps.pm_type = PM_SPECTATOR;
    CalculateRanks();
    #if defined(KISAK_UNIFIED_T5_PROVIDER) && defined(KISAK_UNIFIED_RUNTIME)
    if(!g_jsgLocalActorSlots[clientNum])
    #endif
        Scr_Notify(&g_entities[clientNum], scr_const.begin, 0);
    G_T4_SendCampaignObjectives(clientNum);
    if (svs.clients[clientNum].bIsTestClient)
    {
        Com_Printf(CON_CHANNEL_SERVER,
            "Bot lifecycle: ClientBegin completed for slot %d; server state %d, sessionState %d, team %d, pm_type %d.\n",
            clientNum, svs.clients[clientNum].header.state, client->sess.sessionState,
            client->sess.cs.team, client->ps.pm_type);
    }
    if (DB_IsT4WorldWithIW3Gameplay() || DB_IsT4CoopSession())
        Com_Printf(CON_CHANNEL_SERVER, "T4 client begin: client %d entered the game session callback.\n", clientNum);
}

void __cdecl ClientSpawn(gentity_s *ent, const float *spawn_origin, const float *spawn_angles)
{
    // Initial campaign ClientBegin can reach ClientEndFrame before the first
    // G_RunFrame establishes the shared animation globals. Keep spawn-time
    // player animation on this server level's BGS context as well.
    ScopedServerBgsContext bgsContext(&level_bgs);
    gclient_s *client; // [esp+14h] [ebp-12Ch]
    int32_t index; // [esp+18h] [ebp-128h]
    int32_t iFlags; // [esp+1Ch] [ebp-124h]
    clientSession_t savedSess; // [esp+20h] [ebp-120h] BYREF
    int32_t savedSpawnCount; // [esp+138h] [ebp-8h]
    int32_t savedServerTime; // [esp+13Ch] [ebp-4h]
    const bool iw3CampaignCoop = Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname"));
    const bool campaignPlayer = iw3CampaignCoop || DB_IsIW4CampaignSession();
    const bool t5NativeTDM = G_T5NativeTDMActive();

    if (t5NativeTDM)
    {
        const int slot = static_cast<int>(ent - g_entities);
        bool localActor = false;
#if defined(KISAK_UNIFIED_T5_PROVIDER) && defined(KISAK_UNIFIED_RUNTIME)
        if (slot >= 0 && slot < MAX_CLIENTS) localActor = g_jsgLocalActorSlots[slot];
#endif
        const int selection = ent->client ? ent->client->ps.jsgT5Selection : JSG_T5_UNASSIGNED;
        if (!localActor && (slot < 0 || slot >= level.maxclients || G_T5NativeGetClass(slot) < 0 ||
            selection == JSG_T5_UNASSIGNED))
        {
            Com_PrintWarning(CON_CHANNEL_SERVER, "Rejected unselected T5 ClientSpawn for slot %d.\n", slot);
            return;
        }
    }

    if (JSG_T5IsGameplayWorld())
    {
        Com_Printf(CON_CHANNEL_SERVER,
            "JSG client %u world=T5 rules=%s controller=%s; native equipment consumer=%s.\n",
            ent->s.number, t5NativeTDM ? "T5 Team Deathmatch" : "IW3 compatibility",
            t5NativeTDM ? "T5" : "IW3/shared",
            t5NativeTDM ? "pending" : "IW3 compatibility");
        const gentity_s *source=nullptr;
        for (int i=0;i<level.num_entities;++i)
        {
            const gentity_s &candidate=g_entities[i];
            if (!candidate.r.inuse || !candidate.classname) continue;
            const char *name=SL_ConvertToString(candidate.classname);
            if (!name || (strcmp(name,"mp_tdm_spawn") && strcmp(name,"mp_tdm_spawn_allies_start") &&
                          strcmp(name,"mp_tdm_spawn_axis_start") && strcmp(name,"mp_dm_spawn"))) continue;
            if (std::abs(candidate.r.currentOrigin[0]-spawn_origin[0])<0.1f &&
                std::abs(candidate.r.currentOrigin[1]-spawn_origin[1])<0.1f &&
                std::abs(candidate.r.currentOrigin[2]-spawn_origin[2])<16.f)
            { source=&candidate; break; }
        }
        trace_t clearance{};
        G_TraceCapsule(&clearance,spawn_origin,(float *)playerMins,(float *)playerMaxs,
                       spawn_origin,ent->s.number,MASK_PLAYERSOLID);
        Com_Printf(CON_CHANNEL_SERVER,
            "T5 ClientSpawn source=%d class=%s origin=[%.3f %.3f %.3f] angles=[%.3f %.3f %.3f] clearance=%s contents=0x%08X.\n",
            source ? int(source->s.number) : -1,
            source ? SL_ConvertToString(source->classname) : "<unmatched>",
            spawn_origin[0],spawn_origin[1],spawn_origin[2],spawn_angles[0],spawn_angles[1],spawn_angles[2],
            clearance.startsolid || clearance.allsolid ? "blocked" : "clear",clearance.contents);
        if (clearance.startsolid || clearance.allsolid)
            Com_Error(ERR_DROP,"T5 authored player spawn has no standing clearance");
    }

    index = ent - g_entities;
    client = ent->client;

    iassert(ent->client == &level.clients[index]);
    iassert(ent->r.inuse);

    if ((client->ps.otherFlags & 4) != 0 && (client->ps.eFlags & 0x300) != 0)
    {
        iassert(client->ps.clientNum == ent->s.number);
        iassert(client->ps.viewlocked_entNum != ENTITYNUM_NONE);
        iassert(level.gentities[client->ps.viewlocked_entNum].r.ownerNum.isDefined());
        iassert(level.gentities[client->ps.viewlocked_entNum].r.ownerNum.ent() == ent);
        G_ClientStopUsingTurret(&level.gentities[client->ps.viewlocked_entNum]);
    }
    G_EntUnlink(ent);
    if (ent->r.linked)
        SV_UnlinkEntity(ent);
    ent->s.groundEntityNum = ENTITYNUM_NONE;
    Scr_SetString(&ent->classname, scr_const.player);
    ent->clipmask = MASK_PLAYERSOLID;
    const bool playablePlayer = campaignPlayer || t5NativeTDM;
    if (playablePlayer)
        ent->r.svFlags &= ~1u;
    else
        ent->r.svFlags |= 1u;
    ent->takedamage = playablePlayer ? 1 : 0;
    G_SetClientContents(ent);
    ent->handler = playablePlayer ? ENT_HANDLER_CLIENT : ENT_HANDLER_CLIENT_SPECTATOR;
    ent->flags = campaignPlayer
        ? static_cast<gentityFlags_t>(FL_SUPPORTS_LINKTO | 0x400u) // Native campaign obstacle flag
        : FL_SUPPORTS_LINKTO;
    ent->r.mins[0] = -15.0f;
    ent->r.mins[1] = -15.0f;
    ent->r.mins[2] = 0.0f;
    ent->r.maxs[0] = 15.0f;
    ent->r.maxs[1] = 15.0f;
    ent->r.maxs[2] = 70.0f;
    iFlags = client->ps.eFlags & 0x100002;
    memcpy(&savedSess, &client->sess, sizeof(savedSess));
#if defined(KISAK_UNIFIED_T5_PROVIDER)
    const int savedController=client->ps.jsgController;
    const int savedCharacter=client->ps.jsgCharacter;
#endif
    savedSpawnCount = client->ps.stats[STAT_SPAWN_COUNT];
    savedServerTime = client->lastServerTime;
    ClientClearFields(client);
    memset((uint8_t *)client, 0, sizeof(gclient_s));
    memcpy(&client->sess, &savedSess, sizeof(client->sess));
#if defined(KISAK_UNIFIED_T5_PROVIDER)
    client->ps.jsgController=savedController==JSG_CONTROLLER_T5?JSG_CONTROLLER_T5:JSG_CONTROLLER_IW3;
    client->ps.jsgCharacter=JSG_IsT5Appearance(savedCharacter)?savedCharacter:JSG_CHARACTER_IW3;
#endif
    client->groundTiltEntNum = ENTITYNUM_NONE;
    client->lastServerTime = savedServerTime;
    client->spectatorClient = -1;
    client->ps.stats[STAT_SPAWN_COUNT] = savedSpawnCount + 1;
    client->ps.stats[STAT_MAX_HEALTH] = client->sess.maxHealth;
    if (DB_IsT4CoopSession() || campaignPlayer || t5NativeTDM)
    {
        // Honor maxhealth already set by the original player script. IW3 MP
        // normally supplies health from its competitive gametype instead.
        ent->maxHealth = client->sess.maxHealth;
        ent->health = client->sess.maxHealth;
        client->ps.stats[STAT_HEALTH] = ent->health;
    }
    if (playablePlayer)
        client->ps.pm_type = PM_NORMAL;
    client->ps.eFlags = iFlags;
    client->sess.cs.clientIndex = index;
    client->sess.cs.attachedVehEntNum = ENTITYNUM_NONE;
    client->ps.clientNum = index;
    client->ps.thirdPersonShoulderLateral = 1.0f;
    client->ps.viewlocked_entNum = ENTITYNUM_NONE;
    SV_GetUsercmd(client - level.clients, &client->sess.cmd);
    if (iw3CampaignCoop && svs.clients[index].bIsTestClient)
    {
        client->sess.cmd.buttons = 0;
        client->sess.cmd.forwardmove = 0;
        client->sess.cmd.rightmove = 0;
        client->buttons = 0;
    }
    client->ps.eFlags ^= 2u;
    client->ps.viewHeightTarget = 60;
    client->ps.viewHeightCurrent = 60.0;
    client->ps.viewHeightLerpTime = 0;
    client->ps.dofNearBlur = 6.0f;
    client->ps.dofFarBlur = 1.8f;
    client->ps.spreadOverride = 0;
    client->ps.spreadOverrideState = PSOS_DISABLED;
    client->ps.throwBackGrenadeTimeLeft = 0;
    client->ps.throwBackGrenadeOwner = ENTITYNUM_NONE;
    G_SetOrigin(ent, spawn_origin);
    client->ps.origin[0] = *spawn_origin;
    client->ps.origin[1] = spawn_origin[1];
    client->ps.origin[2] = spawn_origin[2];
    if (playablePlayer && !ent->r.linked)
        SV_LinkEntity(ent);
    client->ps.pm_flags |= PMF_RESPAWNED;
    if (iw3CampaignCoop && svs.clients[index].bIsTestClient)
        client->ps.pm_flags &= ~(PMF_PRONE | PMF_DUCKED);
    SetClientViewAngle(ent, spawn_angles);
    client->inactivityTime = level.time + 1000 * g_inactivity->current.integer;
    if (client->latched_buttons)
        MyAssertHandler(".\\game_mp\\g_client_mp.cpp", 525, 0, "%s", "!client->latched_buttons");
    if (client->buttonsSinceLastFrame)
        MyAssertHandler(".\\game_mp\\g_client_mp.cpp", 526, 0, "%s", "!client->buttonsSinceLastFrame");
    client->buttons = client->sess.cmd.buttons;
    level.clientIsSpawning = 1;
    client->lastSpawnTime = level.time;
    client->sess.cmd.serverTime = level.time;
    client->ps.commandTime = level.time - 100;
    ClientEndFrame(ent);
    ClientThink_real(ent, &client->sess.cmd);
    level.clientIsSpawning = 0;
    BG_PlayerStateToEntityState(&client->ps, &ent->s, 1, 1u);
    if (Com_IsIW2Bsp() && client->ps.stats[STAT_SPAWN_COUNT] == 1)
    {
        const float traceStart[3] = {spawn_origin[0], spawn_origin[1], spawn_origin[2] + 96.0f};
        const float traceEnd[3] = {spawn_origin[0], spawn_origin[1], spawn_origin[2] - 256.0f};
        trace_t spawnGround{};
        G_TraceCapsule(&spawnGround, traceStart, (float *)vec3_origin, (float *)vec3_origin,
            traceEnd, ent->s.number, MASK_PLAYERSOLID);
        Com_Printf(CON_CHANNEL_SERVER,
            "IW2 spawn collision sample: slot=%d source=[%.2f %.2f %.2f] postThink=[%.2f %.2f %.2f] groundFraction=%.4f startsolid=%d allsolid=%d contents=0x%08X normal=[%.2f %.2f %.2f].\n",
            ent->s.number, spawn_origin[0], spawn_origin[1], spawn_origin[2],
            client->ps.origin[0], client->ps.origin[1], client->ps.origin[2],
            spawnGround.fraction, spawnGround.startsolid, spawnGround.allsolid, spawnGround.contents,
            spawnGround.normal[0], spawnGround.normal[1], spawnGround.normal[2]);
    }
    if (DB_IsT4WorldWithIW3Gameplay() || DB_IsT4CoopSession())
    {
        const T4OatMapProviderView *mapView = DB_T4OatGetMapProviderView();
        const char *sourceClass = "(unmatched original spawn)";
        size_t sourceIndex = 0;
        float bestDistanceSquared = FLT_MAX;
        if (mapView)
        {
            for (size_t spawnIndex = 0; spawnIndex < mapView->spawnPoints.size(); ++spawnIndex)
            {
                const T4OatSpawnPoint &spawn = mapView->spawnPoints[spawnIndex];
                const float dx = spawn.origin[0] - spawn_origin[0];
                const float dy = spawn.origin[1] - spawn_origin[1];
                const float dz = spawn.origin[2] - spawn_origin[2];
                const float distanceSquared = dx * dx + dy * dy + dz * dz;
                if (distanceSquared < bestDistanceSquared)
                {
                    bestDistanceSquared = distanceSquared;
                    sourceClass = spawn.className.c_str();
                    sourceIndex = spawnIndex;
                }
            }
        }
        if (client->sess.sessionState == SESS_STATE_PLAYING)
        {
            Com_Printf(CON_CHANNEL_SERVER,
                "T4 player spawned: entity %d, ps.clientNum %d, connected %d, sessionState %d, team %d, pm_type %d; original %s spawn[%zu] at [%.2f %.2f %.2f], match distance %.2f; playerState origin [%.2f %.2f %.2f], viewangles [%.2f %.2f %.2f], velocity [%.2f %.2f %.2f].\n",
                index, client->ps.clientNum, client->sess.connected, client->sess.sessionState, client->sess.cs.team, client->ps.pm_type,
                sourceClass, sourceIndex, spawn_origin[0], spawn_origin[1], spawn_origin[2], std::sqrt(bestDistanceSquared),
                client->ps.origin[0], client->ps.origin[1], client->ps.origin[2],
                client->ps.viewangles[0], client->ps.viewangles[1], client->ps.viewangles[2],
                client->ps.velocity[0], client->ps.velocity[1], client->ps.velocity[2]);
        }
        else
        {
            Com_Printf(CON_CHANNEL_SERVER,
                "T4 spectator spawned: entity %d, ps.clientNum %d, connected %d, sessionState %d, pm_type %d; original %s spawn[%zu] at [%.2f %.2f %.2f], playerState origin [%.2f %.2f %.2f].\n",
                index, client->ps.clientNum, client->sess.connected, client->sess.sessionState, client->ps.pm_type,
                sourceClass, sourceIndex, spawn_origin[0], spawn_origin[1], spawn_origin[2],
                client->ps.origin[0], client->ps.origin[1], client->ps.origin[2]);
        }
    }
    if (svs.clients[index].bIsTestClient)
    {
        Com_Printf(CON_CHANNEL_SERVER,
            "Bot lifecycle: in-world spawn for slot %d; entity inuse %d linked %d, connected %d, sessionState %d, team %d, pm_type %d, origin [%.2f %.2f %.2f], health %d, spawnCount %d, score %d.\n",
            index, ent->r.inuse, ent->r.linked, client->sess.connected, client->sess.sessionState,
            client->sess.cs.team, client->ps.pm_type, client->ps.origin[0], client->ps.origin[1], client->ps.origin[2],
            ent->health, client->ps.stats[STAT_SPAWN_COUNT], client->sess.score);
    }
}

void __cdecl ClientDisconnect(int32_t clientNum)
{
    gclient_s *client; // [esp+0h] [ebp-Ch]
    gentity_s *ent; // [esp+4h] [ebp-8h]
    int32_t i; // [esp+8h] [ebp-4h]

    client = &level.clients[clientNum];
    ent = &g_entities[clientNum];
#if defined(KISAK_UNIFIED_T5_PROVIDER) && defined(KISAK_UNIFIED_RUNTIME)
    const bool jsgLocalActor=g_jsgLocalActorSlots[clientNum];
#else
    constexpr bool jsgLocalActor=false;
#endif
    s_iw3CampaignSpawnPending[clientNum] = false;
    s_iw3CampaignSpawnPendingInitial[clientNum] = false;
    if (!ent->r.inuse)
        MyAssertHandler(".\\game_mp\\g_client_mp.cpp", 570, 0, "%s", "ent->r.inuse");
    if (!jsgLocalActor && Scr_IsSystemActive() && !Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname")))
    {
        Scr_AddString("disconnect");
        Scr_AddString("-1");
        Scr_Notify(ent, scr_const.menuresponse, 2u);
    }
    for (i = 0; i < level.maxclients; ++i)
    {
        if (level.clients[i].sess.connected
            && level.clients[i].sess.sessionState == SESS_STATE_SPECTATOR
            && level.clients[i].spectatorClient == clientNum)
        {
            StopFollowing(&g_entities[i]);
        }
    }
    if (ent->client != client)
        MyAssertHandler(".\\game_mp\\g_client_mp.cpp", 592, 0, "%s", "ent->client == client");
    if (Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname"))
        && svs.clients[clientNum].bIsTestClient)
        GScr_IW3CampaignBotWarfareClientDisconnected(ent);
    HudElem_ClientDisconnect(ent);
    if (!jsgLocalActor && Scr_IsSystemActive() && !Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname")))
        Scr_PlayerDisconnect(ent);
    G_FreeEntity(ent);
    ent->client = client;
    ClientClearFields(client);
    client->sess.connected = CON_DISCONNECTED;
#if defined(KISAK_UNIFIED_T5_PROVIDER) && defined(KISAK_UNIFIED_RUNTIME)
    g_jsgLocalActorSlots[clientNum]=false;
#endif
    memset((uint8_t *)&client->sess.cs, 0, sizeof(client->sess.cs));
    CalculateRanks();
    if (ent->client != client)
        MyAssertHandler(".\\game_mp\\g_client_mp.cpp", 612, 0, "%s", "ent->client == client");
}

uint32_t __cdecl G_GetNonPVSPlayerInfo(gentity_s *pSelf, float *vPosition, int32_t iLastUpdateEnt)
{
    bool v4; // [esp+4h] [ebp-3Ch]
    team_t team; // [esp+14h] [ebp-2Ch]
    float fScale; // [esp+1Ch] [ebp-24h]
    float fScale_4; // [esp+20h] [ebp-20h]
    int32_t iPos; // [esp+24h] [ebp-1Ch]
    int32_t iPos_4; // [esp+28h] [ebp-18h]
    int32_t iEntCount; // [esp+2Ch] [ebp-14h]
    gentity_s *pEnt; // [esp+30h] [ebp-10h]
    float vOfs; // [esp+34h] [ebp-Ch]
    float vOfs_4; // [esp+38h] [ebp-8h]
    int32_t iBaseEnt; // [esp+3Ch] [ebp-4h]

    // Campaign test clients have no network PVS history. Do not run the normal
    // compass-neighbor scan for them or against them.
    if (Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname"))
        && pSelf->s.number >= 0
        && pSelf->s.number < 64
        && svs.clients[pSelf->s.number].bIsTestClient)
    {
        return 0;
    }

    team = pSelf->client->sess.cs.team;
    if (team == TEAM_SPECTATOR)
        return 0;
    v4 = g_compassShowEnemies->current.enabled || level.teamHasRadar[team] || pSelf->client->hasRadar;
    if (team == TEAM_FREE && !v4)
        return 0;
    if (iLastUpdateEnt == ENTITYNUM_NONE)
        iBaseEnt = 0;
    else
        iBaseEnt = iLastUpdateEnt + 1;
    for (iEntCount = 0; ; ++iEntCount)
    {
        if (iEntCount >= 64)
            return 0;
        pEnt = &g_entities[(iEntCount + iBaseEnt) % 64];
        if (pEnt->r.inuse
            && pEnt->client
            && pEnt->client->sess.sessionState == SESS_STATE_PLAYING
            && !(Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname"))
                && pEnt->s.number >= 0
                && pEnt->s.number < 64
                && svs.clients[pEnt->s.number].bIsTestClient)
            && (pEnt->client->sess.cs.team == team || v4)
            && pSelf != pEnt
            && !SV_inSnapshot(vPosition, pEnt->s.number))
        {
            break;
        }
    }
    vOfs = pEnt->r.currentOrigin[0] - *vPosition;
    vOfs_4 = pEnt->r.currentOrigin[1] - vPosition[1];
    iPos = (int)(vOfs + 0.5f);
    iPos_4 = (int)(vOfs_4 + 0.5f);
    fScale = 1.0f;
    fScale_4 = 1.0f;
    if (iPos <= 1024)
    {
        if (iPos < -1022)
            fScale = -1022.0f / (double)iPos;
    }
    else
    {
        fScale = 1024.0 / (double)iPos;
    }
    if (iPos_4 <= 1024)
    {
        if (iPos_4 < -1022)
            fScale_4 = -1022.0f / (double)iPos_4;
    }
    else
    {
        fScale_4 = 1024.0 / (double)iPos_4;
    }
    if (fScale < 1.0 || fScale_4 < 1.0)
    {
        if (fScale_4 <= (double)fScale)
        {
            if (fScale > (double)fScale_4)
                iPos = (int)((double)iPos * fScale_4);
        }
        else
        {
            iPos_4 = (int)((double)iPos_4 * fScale);
        }
    }
    if (iPos <= 1024)
    {
        if (iPos < -1022)
            iPos = -1022;
    }
    else
    {
        iPos = 1024;
    }
    if (iPos_4 <= 1024)
    {
        if (iPos_4 < -1022)
            iPos_4 = -1022;
    }
    else
    {
        iPos_4 = 1024;
    }
 return ((int)(pEnt->r.currentAngles[1] * 0.7111111283302307f) << 24)
       | (((((iPos_4 + 2) / 4) + 255) & 0x1FF) << 15) & 0xFFFFFF
       | (((((iPos + 2) / 4) + 255) & 0x1FF) << 6) & 0x7FFF
       | pEnt->s.number & 0x3F;
}

