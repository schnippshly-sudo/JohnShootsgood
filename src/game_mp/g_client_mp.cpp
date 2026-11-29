#ifndef KISAK_MP
#error This File is MultiPlayer Only
#endif

#include <universal/q_shared.h>
#include "g_public_mp.h"
#include "g_utils_mp.h"
#include "iw3_campaign_coop.h"
#include "../game/sentient.h"
#include <server_mp/server_mp.h>
#include <server/sv_game.h>
#include <server/sv_world.h>
#include <script/scr_vm.h>
#include <database/db_t4_oat_adapter.h>
#include <cfloat>
#include <cmath>

void T4_ResetScoreMultiplier(unsigned int clientNum);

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

    if (!scriptPersId)
        MyAssertHandler(".\\game_mp\\g_client_mp.cpp", 302, 0, "%s", "scriptPersId");
    if (DB_IsT4CoopSession()) T4_ResetScoreMultiplier(clientNum);
    ent = &g_entities[clientNum];
    client = &level.clients[clientNum];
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
    if (DB_IsT4CoopSession() || iw3CampaignCoop)
    {
        sentient_s *sentient = Sentient_Alloc();
        if (!sentient)
            Com_Error(ERR_DROP, "No sentient available for co-op player %u.\n", clientNum);
        ent->sentient = sentient;
        sentient->ent = ent;
        // SP player sentients start on the allied side before the connecting
        // callback runs. The MP session team is a separate network/UI field.
        sentient->eTeam = TEAM_ALLIES;
        sentient->maxVisibleDist = 8192.0f;
        sentient->attackerAccuracy = 1.0f;
    }
    if (DB_IsT4CoopSession() || iw3CampaignCoop)
    {
        // The CoD4 SP startup scripts read health before the campaign spawn.
        // Seed it at connect so maxhealth = health doesn't clamp to one.
        const int maxHealth = Dvar_GetInt("g_player_maxhealth");
        client->sess.maxHealth = maxHealth;
        client->ps.stats[STAT_MAX_HEALTH] = maxHealth;
        client->ps.stats[STAT_HEALTH] = maxHealth;
        ent->maxHealth = maxHealth;
        ent->health = maxHealth;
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
        || (value = Info_ValueForKey(userinfo, "password"), !*(_BYTE *)g_password->current.integer)
        || !I_stricmp(g_password->current.string, "none")
        || !strcmp(g_password->current.string, value))
    {
        if (!iw3CampaignCoop)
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
    if (Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname")))
    {
        float spawnOrigin[3];
        float spawnAngles[3];
        const int wasInitializing = level.initializing;
        const bool isBotWarfareTestClient = svs.clients[clientNum].bIsTestClient;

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
        if (!G_GetIW3CampaignSpawnPoint(spawnOrigin, spawnAngles))
            Com_Error(ERR_DROP, "CoD4 campaign map %s cannot initialize its player without info_player_start.\n",
                Dvar_GetString("mapname"));

        if (isBotWarfareTestClient)
        {
            // Spawn beside the first human campaign player, keeping a full
            // player-width gap. If the host has not entered yet, retain the
            // authored start and let the Bot Warfare script initialize later.
            for (int hostNum = 0; hostNum < level.maxclients; ++hostNum)
            {
                if (hostNum == clientNum || svs.clients[hostNum].bIsTestClient
                    || level.clients[hostNum].sess.connected != CON_CONNECTED
                    || !g_entities[hostNum].r.inuse || !g_entities[hostNum].client)
                    continue;
                const float yaw = level.clients[hostNum].ps.viewangles[1] * 0.017453292519943295f;
                // The campaign playerstate can still contain the pre-map
                // snapshot origin during a map reload. The linked entity is
                // the authoritative, collision-resolved spawn location.
                spawnOrigin[0] = g_entities[hostNum].r.currentOrigin[0] - std::sin(yaw) * 72.0f;
                spawnOrigin[1] = g_entities[hostNum].r.currentOrigin[1] + std::cos(yaw) * 72.0f;
                spawnOrigin[2] = g_entities[hostNum].r.currentOrigin[2];
                spawnAngles[0] = 0.0f;
                spawnAngles[1] = level.clients[hostNum].ps.viewangles[1];
                spawnAngles[2] = 0.0f;
                break;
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
        CalculateRanks();
        if (!isBotWarfareTestClient)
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
        else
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
    client->sess.connected = CON_CONNECTED;
    client->ps.pm_type = PM_SPECTATOR;
    CalculateRanks();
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
    if (iw3CampaignCoop)
        ent->r.svFlags &= ~1u;
    else
        ent->r.svFlags |= 1u;
    ent->takedamage = iw3CampaignCoop ? 1 : 0;
    G_SetClientContents(ent);
    ent->handler = iw3CampaignCoop ? ENT_HANDLER_CLIENT : ENT_HANDLER_CLIENT_SPECTATOR;
    ent->flags = iw3CampaignCoop
        ? static_cast<gentityFlags_t>(FL_SUPPORTS_LINKTO | 0x400u) // CoD4 SP FL_OBSTACLE
        : FL_SUPPORTS_LINKTO;
    ent->r.mins[0] = -15.0f;
    ent->r.mins[1] = -15.0f;
    ent->r.mins[2] = 0.0f;
    ent->r.maxs[0] = 15.0f;
    ent->r.maxs[1] = 15.0f;
    ent->r.maxs[2] = 70.0f;
    iFlags = client->ps.eFlags & 0x100002;
    memcpy(&savedSess, &client->sess, sizeof(savedSess));
    savedSpawnCount = client->ps.stats[STAT_SPAWN_COUNT];
    savedServerTime = client->lastServerTime;
    ClientClearFields(client);
    memset((uint8_t *)client, 0, sizeof(gclient_s));
    memcpy(&client->sess, &savedSess, sizeof(client->sess));
    client->groundTiltEntNum = ENTITYNUM_NONE;
    client->lastServerTime = savedServerTime;
    client->spectatorClient = -1;
    client->ps.stats[STAT_SPAWN_COUNT] = savedSpawnCount + 1;
    client->ps.stats[STAT_MAX_HEALTH] = client->sess.maxHealth;
    if (DB_IsT4CoopSession() || iw3CampaignCoop)
    {
        // Honor maxhealth already set by the original player script. IW3 MP
        // normally supplies health from its competitive gametype instead.
        ent->maxHealth = client->sess.maxHealth;
        ent->health = client->sess.maxHealth;
        client->ps.stats[STAT_HEALTH] = ent->health;
    }
    if (iw3CampaignCoop)
        client->ps.pm_type = PM_NORMAL;
    client->ps.eFlags = iFlags;
    client->sess.cs.clientIndex = index;
    client->sess.cs.attachedVehEntNum = ENTITYNUM_NONE;
    client->ps.clientNum = index;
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
    if (iw3CampaignCoop && !ent->r.linked)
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
    if (!ent->r.inuse)
        MyAssertHandler(".\\game_mp\\g_client_mp.cpp", 570, 0, "%s", "ent->r.inuse");
    if (Scr_IsSystemActive() && !Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname")))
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
    if (Scr_IsSystemActive() && !Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname")))
        Scr_PlayerDisconnect(ent);
    G_FreeEntity(ent);
    ent->client = client;
    ClientClearFields(client);
    client->sess.connected = CON_DISCONNECTED;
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

