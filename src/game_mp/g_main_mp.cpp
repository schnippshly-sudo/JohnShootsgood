extern int g_campaignCheckedSpawnerTestHandle;
extern int g_campaignCancelSpawnerTestHandle;
#ifndef KISAK_MP
#error This File is MultiPlayer Only
#endif

#include <universal/q_shared.h>
#include <qcommon/t5_gameplay_profile.h>
#include <qcommon/jsg_t5_appearance.h>
#include <qcommon/jsg_t5_factions.h>
#include <qcommon/t5_world_dispatch.h>
#include <server_mp/t5_snapshot_probe.h>
#include <server_mp/t5_local_visibility.h>
#include <cstdlib>
#include <cmath>
#if defined(KISAK_UNIFIED_T5_PROVIDER)
#include <gfx_d3d/t5_gameplay_session.h>
#include <gfx_d3d/t5_gameplay_world.h>
#endif
#include <qcommon/jsg_world_trace_scope.h>
#ifdef KISAK_UNIFIED_RUNTIME
#include "t4_path_data.h"
#endif
#include "g_main_mp.h"
#include "g_animscripted_mp.h"
#if defined(KISAK_T4_ACTOR_RUNTIME)
#include "actor_runtime/game_mp/actor_mp.h"
#include "actor_runtime/game/actor_threat.h"
#include "actor_runtime/game/actor_spawner.h"
#endif
#include <game/g_vehicle_path.h>
#include <game/g_bsp.h>
#if defined(KISAK_T4_ACTOR_RUNTIME)
#include "actor_runtime/game/actor_animapi.h"
#include "actor_runtime/game/actor_fields.h"
#include "actor_runtime/game/actor_dvars.h"
#include "actor_runtime/game/actor_corpse.h"
#include "actor_runtime/game/actor_senses.h"
#include "actor_runtime/game/pathnode.h"
#endif

#include "g_public_mp.h"
#include "g_utils_mp.h"
#include "g_targets_mp.h"
#include "iw3_campaign_coop.h"
#include "../game/sentient.h"
#include "actor_runtime/game/enthandle.h"

#include <bgame/bg_local.h>

#include <client/client.h>

#include <database/database.h>
#include <database/db_t4_oat_adapter.h>
#include <gfx_d3d/r_t4_preview.h>
#include <EffectsCore/fx_system.h>
#ifdef KISAK_UNIFIED_RUNTIME
#include "../unified/unified_runtime_internal.h"
#endif

#include <game/game_public.h>

#include <server/sv_game.h>
#include <server/sv_world.h>

#include <script/scr_const.h>
#include <script/scr_main.h>
#include <script/scr_memorytree.h>
#include <script/scr_variable.h>
#include <script/scr_vm.h>
#include <script/scr_stringlist.h>
#include <server_mp/server_mp.h>

#include <qcommon/cmd.h>
#include <qcommon/mem_track.h>
#include <qcommon/threads.h>
#include <xanim/dobj.h>
#include <xanim/dobj_utils.h>
#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstring>
#include <vector>

#include <universal/com_files.h>
#include <universal/com_math.h>
#include <universal/com_sndalias.h>
#include <universal/profile.h>

void G_ProcessIW3CampaignPendingParticipantSpawns();

//struct entityHandler_t *entityHandlers 827b5088     g_main_mp.obj
// 

const dvar_t *pickupPrints;
const dvar_t *g_password;
const dvar_t *g_smoothClients;
const dvar_t *g_voteAbstainWeight;
const dvar_t *g_TeamColor_MyTeam;
const dvar_t *g_gravity ;
const dvar_t *g_filterBan;
const dvar_t *g_voiceChatsAllowed;
const dvar_t *g_deadChat;
const dvar_t *radius_damage_debug;
const dvar_t *g_dumpAnims;
const dvar_t *g_ScoresColor_Allies;

static snd_alias_list_t *__cdecl G_FindAnimScriptSoundAlias(const char *aliasName)
{
    // Animation sound tables can contain an empty optional alias. That means
    // this event has no sound to resolve; passing it to Com_FindSoundAlias
    // reports a misleading "Missing soundalias \"\"" error on Bog B.
    if (!aliasName || !aliasName[0])
        return nullptr;

    if (DB_IsT4CoopSession())
    {
        if (snd_alias_list_t *aliasList = R_T4Preview_GetSoundAliasList(aliasName))
            return aliasList;
    }
    return Com_FindSoundAlias(aliasName);
}

void T4Coop_PlayAnimationSoundNotetrack(unsigned int entityNum, const char *aliasName)
{
    if (!DB_IsT4CoopSession() || !aliasName || !aliasName[0] || entityNum >= MAX_GENTITIES)
        return;

    if (!G_FindAnimScriptSoundAlias(aliasName))
    {
        Com_PrintWarning(CON_CHANNEL_SOUND,
            "T4 animation sound notetrack '%s' has no loaded alias.\n", aliasName);
        return;
    }

    const int soundIndex = G_SoundAliasIndex(const_cast<char *>(aliasName));
    if (soundIndex <= 0 || soundIndex >= 0xFF)
    {
        Com_PrintWarning(CON_CHANNEL_SOUND,
            "T4 animation sound notetrack '%s' has invalid network index %d.\n", aliasName, soundIndex);
        return;
    }

    gentity_s *ent = &g_entities[entityNum];
    if (!ent->r.inuse)
        return;

    G_PlaySoundAlias(ent, static_cast<uint8_t>(soundIndex));
    if (!I_stricmp(aliasName, "remove_boards") || !I_stricmp(aliasName, "attack_vocals"))
    {
        Com_Printf(CON_CHANNEL_SOUND,
            "T4 animation sound notetrack: entity %u alias '%s' index %d origin [%.1f %.1f %.1f].\n",
            entityNum, aliasName, soundIndex,
            ent->r.currentOrigin[0], ent->r.currentOrigin[1], ent->r.currentOrigin[2]);
    }
}

const dvar_t *g_friendlyfireDist;
const dvar_t *g_dropUpSpeedRand;
const dvar_t *g_maxclients;
const dvar_t *player_MGUseRadius;

namespace
{
    bool s_t5NativeTDMActive = false;
    bool s_t5NativeMatchEnded = false;
    int s_t5NativeMatchStartTime = 0;
    int s_t5NativeMatchEndTime = 0;
    int s_t5NativeMatchDeadline = 0;
    int s_t5NativeRespawnAt[MAX_CLIENTS]{};
    int s_t5NativeClass[MAX_CLIENTS]{};
    JsgT5Factions s_t5Factions;
    unsigned int s_t5NativeSpawnCursor[2]{};

    bool G_T5NativeTDMRequested()
    {
#if defined(KISAK_UNIFIED_T5_PROVIDER)
        return !I_stricmp(Dvar_GetString("jsg_game_title"), "t5");
#else
        return false;
#endif
    }

    bool G_T5NativeSpawnHasTeam(const gentity_s &spawn, team_t team)
    {
        if (!spawn.classname)
            return false;
        const char *name = SL_ConvertToString(spawn.classname);
        if (!name)
            return false;
        if (team == TEAM_AXIS && !strcmp(name, "mp_tdm_spawn_axis_start"))
            return true;
        if (team == TEAM_ALLIES && !strcmp(name, "mp_tdm_spawn_allies_start"))
            return true;
        return !strcmp(name, "mp_tdm_spawn") || !strcmp(name, "mp_dm_spawn");
    }

    bool G_T5NativeSpawnIsTeamSpecific(const gentity_s &spawn, team_t team)
    {
        if (!spawn.classname)
            return false;
        const char *name = SL_ConvertToString(spawn.classname);
        return name && ((team == TEAM_AXIS && !strcmp(name, "mp_tdm_spawn_axis_start"))
            || (team == TEAM_ALLIES && !strcmp(name, "mp_tdm_spawn_allies_start")));
    }
}

bool G_T5NativeTDMActive()
{
    return s_t5NativeTDMActive;
}

static std::string G_T5ReadQuotedValue(const std::string &source, const std::string &marker)
{
    const auto pos = source.find(marker);
    if (pos == std::string::npos) return {};
    const auto begin = source.find('"', pos + marker.size());
    if (begin == std::string::npos || source.find('\n', pos + marker.size()) < begin) return {};
    const auto end = source.find('"', begin + 1);
    return end == std::string::npos ? std::string{} : source.substr(begin + 1, end - begin - 1);
}

static void G_T5NativeConfigureFactions()
{
    s_t5Factions = {};
#if defined(KISAK_UNIFIED_T5_PROVIDER)
    const char *map = Dvar_GetString("mapname");
    if (const auto world = T5GameplaySession::Snapshot())
    {
        std::string mapSource, teamSource, error;
        if (world->ReadScript(std::string("maps/mp/") + map + ".gsc", mapSource, error))
        {
            const std::string marker = "_teamset_";
            const auto start = mapSource.find(marker);
            if (start != std::string::npos)
            {
                const auto first = start + marker.size();
                auto last = first;
                while (last < mapSource.size() && (isalnum(static_cast<unsigned char>(mapSource[last])) || mapSource[last] == '_')) ++last;
                const std::string path = "maps/mp/gametypes/" + marker + mapSource.substr(first, last - first) + ".gsc";
                if (world->ReadScript(path, teamSource, error))
                {
                    for (int side = 0; side < 2; ++side)
                    {
                        auto &f = s_t5Factions.sides[side];
                        const std::string suffix = side ? "Axis" : "Allies";
                        const std::string slot = side ? "axis" : "allies";
                        f.nameKey = G_T5ReadQuotedValue(teamSource, "\"g_TeamName_" + suffix + "\"");
                        f.faction = G_T5ReadQuotedValue(teamSource, "\"g_FactionName_" + suffix + "\"");
                        f.icon = G_T5ReadQuotedValue(teamSource, "game[\"icons\"][\"" + slot + "\"]");
                        f.voice = G_T5ReadQuotedValue(teamSource, "game[\"voice\"][\"" + slot + "\"]");
                        f.color = G_T5ReadQuotedValue(teamSource, "\"g_TeamColor_" + suffix + "\"");
                        f.scoreColor = G_T5ReadQuotedValue(teamSource, "\"g_ScoresColor_" + suffix + "\"");
                    }
                    Com_Printf(CON_CHANNEL_SERVER, "T5 faction source map=%s teamset=%s.\n", map, path.c_str());
                }
            }
        }
    }
    // The gameplay title can be selected independently of the world provider.
    // This verified map profile also covers Nuketown on a compatible world.
    if (s_t5Factions.sides[0].faction.empty() && !I_stricmp(map, "mp_nuked"))
    {
        s_t5Factions.sides[0] = {"MPUI_SPECOPS_SHORT", "usa_cia", "faction_128_specops", "vox_ops_", "0.6 0.64 0.69", "0.6 0.64 0.69"};
        s_t5Factions.sides[1] = {"MPUI_RUSSIAN_SHORT", "rus_spet", "faction_128_spetsnaz", "vox_rus_", "0.65 0.57 0.41", "0.65 0.57 0.41"};
    }
    const auto encoded = s_t5Factions.Encode();
    SV_SetConfigstring(CS_JSG_T5_FACTIONS, encoded.c_str());
    Com_Printf(CON_CHANNEL_SERVER, "T5 factions: map=%s allies=%s axis=%s.\n", map,
        s_t5Factions.sides[0].faction.c_str(), s_t5Factions.sides[1].faction.c_str());
#endif
}

void G_T5NativeResetClient(int clientNum)
{
    if (clientNum < 0 || clientNum >= MAX_CLIENTS) return;
    s_t5NativeClass[clientNum] = -1;
    s_t5NativeRespawnAt[clientNum] = 0;
}

void G_T5NativeSelectionReply(int clientNum, bool accepted)
{
    if (clientNum < 0 || clientNum >= level.maxclients) return;
    auto &ps = level.clients[clientNum].ps;
    ps.jsgT5SelectionAck = ((ps.jsgT5SelectionAck + 2) & 254) | (accepted ? 1 : 0);
    Com_Printf(CON_CHANNEL_SERVER,
        "T5 selection response: slot=%d accepted=%d ack=%d selection=%d team=%d class=%d session=%d pm=%d weapon=%d health=%d linked=%d damageable=%d spawns=%d.\n",
        clientNum, accepted, ps.jsgT5SelectionAck, ps.jsgT5Selection, level.clients[clientNum].sess.cs.team,
        s_t5NativeClass[clientNum], level.clients[clientNum].sess.sessionState, ps.pm_type, ps.weapon,
        g_entities[clientNum].health, g_entities[clientNum].r.linked, g_entities[clientNum].takedamage,
        ps.stats[STAT_SPAWN_COUNT]);
}

team_t G_T5NativeChooseTeam(int clientNum)
{
    int axisCount = 0;
    int alliesCount = 0;
    for (int i = 0; i < level.maxclients; ++i)
    {
        if (i == clientNum || level.clients[i].sess.connected == CON_DISCONNECTED
            || level.clients[i].sess.cs.team == TEAM_SPECTATOR)
            continue;
        if (level.clients[i].sess.cs.team == TEAM_AXIS)
            ++axisCount;
        else if (level.clients[i].sess.cs.team == TEAM_ALLIES)
            ++alliesCount;
    }
    return axisCount <= alliesCount ? TEAM_AXIS : TEAM_ALLIES;
}

bool G_T5NativeSelectSpawn(int clientNum, team_t team, float *origin, float *angles)
{
    if (!s_t5NativeTDMActive || !origin || !angles || (team != TEAM_AXIS && team != TEAM_ALLIES))
        return false;

    std::vector<const gentity_s *> teamSpawns;
    std::vector<const gentity_s *> fallbackSpawns;
    for (int i = level.maxclients; i < level.num_entities; ++i)
    {
        const gentity_s &spawn = g_entities[i];
        if (!spawn.r.inuse || !G_T5NativeSpawnHasTeam(spawn, team))
            continue;
        if (G_T5NativeSpawnIsTeamSpecific(spawn, team))
            teamSpawns.push_back(&spawn);
        else
            fallbackSpawns.push_back(&spawn);
    }
    const bool initialSpawn = clientNum >= 0 && clientNum < level.maxclients
        && level.clients[clientNum].ps.stats[STAT_SPAWN_COUNT] == 0;
    const std::vector<const gentity_s *> &spawns = initialSpawn && !teamSpawns.empty()
        ? teamSpawns : !fallbackSpawns.empty() ? fallbackSpawns : teamSpawns;
    if (spawns.empty())
        return false;

    const int teamSlot = team == TEAM_AXIS ? 0 : 1;
    const unsigned int first = s_t5NativeSpawnCursor[teamSlot]++ % static_cast<unsigned int>(spawns.size());
    const float mins[3] = {-15.0f, -15.0f, 0.0f};
    const float maxs[3] = {15.0f, 15.0f, 70.0f};
    const gentity_s *best = nullptr;
    float bestSafety = -1.0f;
    for (unsigned int offset = 0; offset < spawns.size(); ++offset)
    {
        const gentity_s &spawn = *spawns[(first + offset) % spawns.size()];
        trace_t clearance{};
        G_TraceCapsule(&clearance, spawn.r.currentOrigin, mins, maxs,
            spawn.r.currentOrigin, clientNum, MASK_PLAYERSOLID);
        if (clearance.startsolid || clearance.allsolid)
            continue;

        float nearestEnemySquared = FLT_MAX;
        for (int other = 0; other < level.maxclients; ++other)
        {
            if (other == clientNum || !g_entities[other].r.inuse || !g_entities[other].client
                || level.clients[other].sess.connected != CON_CONNECTED
                || level.clients[other].sess.sessionState != SESS_STATE_PLAYING
                || level.clients[other].sess.cs.team == team || g_entities[other].health <= 0)
                continue;
            const float dx = spawn.r.currentOrigin[0] - g_entities[other].r.currentOrigin[0];
            const float dy = spawn.r.currentOrigin[1] - g_entities[other].r.currentOrigin[1];
            const float dz = spawn.r.currentOrigin[2] - g_entities[other].r.currentOrigin[2];
            nearestEnemySquared = (std::min)(nearestEnemySquared, dx * dx + dy * dy + dz * dz);
        }
        if (!best || nearestEnemySquared > bestSafety)
        {
            best = &spawn;
            bestSafety = nearestEnemySquared;
        }
    }
    if (!best)
        return false;

    Vec3Copy(best->r.currentOrigin, origin);
    Vec3Copy(best->r.currentAngles, angles);
    angles[0] = 0.0f;
    angles[2] = 0.0f;
    return true;
}

bool G_T5NativeSpawnClient(int clientNum)
{
    if (!s_t5NativeTDMActive || s_t5NativeMatchEnded || clientNum < 0 || clientNum >= level.maxclients
        || !g_entities[clientNum].r.inuse || !g_entities[clientNum].client
        || level.clients[clientNum].sess.connected != CON_CONNECTED)
        return false;

    gentity_s *ent = &g_entities[clientNum];
    gclient_s *client = ent->client;
    team_t team = client->sess.cs.team;
    const int selection = client->ps.jsgT5Selection;
    if ((team != TEAM_AXIS && team != TEAM_ALLIES) || s_t5NativeClass[clientNum] < 0
        || s_t5NativeClass[clientNum] > 1
        || (team == TEAM_AXIS && selection != JSG_T5_AXIS_SELECTED && selection != JSG_T5_AXIS_PLAYING)
        || (team == TEAM_ALLIES && selection != JSG_T5_ALLIES_SELECTED && selection != JSG_T5_ALLIES_PLAYING))
        return false;

    // Supported primary choices follow the native Assault and SMG classes.
    // Keep the generation in every registered equipment identity.
    const char *loadout=s_t5NativeClass[clientNum]==1?"t5:mp5k_mp":"t5:m16_mp";
    const uint32_t weapon=BG_GetWeaponIndexForName(loadout,G_RegisterWeapon);
    const char *equipment[]={"t5:asp_mp","t5:frag_grenade_mp","t5:flash_grenade_mp"};
    uint32_t equipmentIndices[ARRAY_COUNT(equipment)]{};
    for(unsigned i=0;i<ARRAY_COUNT(equipment);++i)
        equipmentIndices[i]=BG_GetWeaponIndexForName(equipment[i],G_RegisterWeapon);
    if(!weapon || std::find(std::begin(equipmentIndices),std::end(equipmentIndices),0u)!=std::end(equipmentIndices))
    {
        Com_PrintWarning(CON_CHANNEL_SERVER,"Native T5 loadout unavailable: %s\n",loadout);
        return false;
    }

    float origin[3], angles[3];
    if (!G_T5NativeSelectSpawn(clientNum, team, origin, angles))
    {
        Com_PrintWarning(CON_CHANNEL_SERVER,
            "Native T5 TDM cannot spawn client %d: no clear authored %s spawn is available.\n",
            clientNum, team == TEAM_AXIS ? "Axis" : "Allies");
        return false;
    }

    client->sess.sessionState = SESS_STATE_PLAYING;
    client->sess.maxHealth = 100;
    client->ps.pm_type = PM_NORMAL;
    client->ps.jsgController = JSG_CONTROLLER_T5;
    client->ps.jsgCharacter = s_t5Factions.sides[team == TEAM_AXIS ? 1 : 0].Appearance();
    if (ent->sentient) ent->sentient->eTeam = team;

    const int selectionAck = client->ps.jsgT5SelectionAck;
    const int wasInitializing = level.initializing;
    level.initializing = 1;
    ClientSpawn(ent, origin, angles);
    level.initializing = wasInitializing;
    client->ps.jsgT5Selection = team == TEAM_AXIS ? JSG_T5_AXIS_PLAYING : JSG_T5_ALLIES_PLAYING;
    client->ps.jsgT5SelectionAck = selectionAck;
    G_GivePlayerWeapon(&client->ps,weapon,0);
    G_InitializeAmmo(ent,weapon,0,0);
    for(const uint32_t index:equipmentIndices)
    {
        G_GivePlayerWeapon(&client->ps,index,0);
        G_InitializeAmmo(ent,index,0,0);
    }
    client->ps.offhandSecondary=PLAYER_OFFHAND_SECONDARY_FLASH;
    // Spawn selection must also initialize the authoritative player state.
    // The reliable selection only updates the client and synthetic bot input.
    client->ps.weapon=weapon;
    client->ps.weaponstate=WEAPON_READY;
    Com_BitSetAssert(client->ps.weaponold,weapon,16);
    PM_StartWeaponAnim(&client->ps,WEAP_IDLE);
    G_SelectWeaponIndex(clientNum,weapon);
    s_t5NativeRespawnAt[clientNum] = 0;
    CalculateRanks();
    Com_Printf(CON_CHANNEL_SERVER,
        "Native T5 TDM client spawned: slot=%d team=%s class=%d controller=T5 character=T5 origin=[%.1f %.1f %.1f].\n",
        clientNum, team == TEAM_AXIS ? "axis" : "allies", s_t5NativeClass[clientNum],
        ent->client->ps.origin[0], ent->client->ps.origin[1], ent->client->ps.origin[2]);
    return true;
}

bool G_T5NativeSetTeam(int clientNum, team_t team)
{
    if (!s_t5NativeTDMActive || s_t5NativeMatchEnded || clientNum < 0 || clientNum >= level.maxclients
        || (team != TEAM_AXIS && team != TEAM_ALLIES && team != TEAM_SPECTATOR) || !g_entities[clientNum].client)
        return false;
    gentity_s &ent = g_entities[clientNum];
    auto &client = *ent.client;
    if (client.sess.cs.team == team && team != TEAM_SPECTATOR && client.ps.jsgT5Selection != JSG_T5_UNASSIGNED)
        return true;

    // A team choice leaves the old body immediately. The selected team is
    // retained while the client remains a non-solid spectator until class choice.
    float origin[3], angles[3];
    Vec3Copy(client.ps.origin, origin);
    Vec3Copy(client.ps.viewangles, angles);
    const int spawnCount = client.ps.stats[STAT_SPAWN_COUNT];
    const int ack = client.ps.jsgT5SelectionAck;
    if (!spawnCount && client.ps.jsgT5Selection == JSG_T5_UNASSIGNED)
        G_T5NativeSelectSpawn(clientNum, TEAM_ALLIES, origin, angles);
    if (ent.r.linked) SV_UnlinkEntity(&ent);
    memset(&client.ps, 0, sizeof(client.ps));
    client.ps.clientNum = clientNum;
    client.ps.jsgController = JSG_CONTROLLER_T5;
    client.ps.jsgCharacter = JSG_CHARACTER_T5;
    client.ps.jsgT5Selection = team == TEAM_AXIS ? JSG_T5_AXIS_SELECTED :
        team == TEAM_ALLIES ? JSG_T5_ALLIES_SELECTED : JSG_T5_SPECTATING;
    client.ps.jsgT5SelectionAck = ack;
    client.ps.pm_type = PM_SPECTATOR;
    client.ps.stats[STAT_SPAWN_COUNT] = spawnCount;
    client.ps.stats[STAT_MAX_HEALTH] = 100;
    client.ps.viewlocked_entNum = ENTITYNUM_NONE;
    client.ps.throwBackGrenadeOwner = ENTITYNUM_NONE;
    client.ps.moveSpeedScaleMultiplier = 1.0f;
    client.ps.viewHeightTarget = 60;
    client.ps.viewHeightCurrent = 60.0f;
    client.ps.commandTime = level.time - 100;
    Vec3Copy(origin, client.ps.origin);
    Vec3Copy(origin, ent.r.currentOrigin);
    client.sess.cs.team = team;
    client.sess.sessionState = SESS_STATE_SPECTATOR;
    client.spectatorClient = -1;
    client.buttons = client.oldbuttons = client.latched_buttons = client.buttonsSinceLastFrame = 0;
    ent.health = 0;
    ent.takedamage = 0;
    ent.r.contents = 0;
    ent.s.eType = ET_INVISIBLE;
    ent.handler = ENT_HANDLER_CLIENT_SPECTATOR;
    if (ent.sentient) ent.sentient->eTeam = TEAM_SPECTATOR;
    SetClientViewAngle(&ent, angles);
    G_T5NativeResetClient(clientNum);
    CalculateRanks();
    return true;
}

bool G_T5NativeSetClass(int clientNum, int classIndex)
{
    if (!s_t5NativeTDMActive || s_t5NativeMatchEnded || clientNum < 0 || clientNum >= level.maxclients
        || classIndex < 0 || classIndex > 1 || !g_entities[clientNum].client)
        return false;
    auto &client = *g_entities[clientNum].client;
    const int selection = client.ps.jsgT5Selection;
    if ((client.sess.cs.team == TEAM_AXIS && selection != JSG_T5_AXIS_SELECTED && selection != JSG_T5_AXIS_PLAYING)
        || (client.sess.cs.team == TEAM_ALLIES && selection != JSG_T5_ALLIES_SELECTED && selection != JSG_T5_ALLIES_PLAYING)
        || (client.sess.cs.team != TEAM_AXIS && client.sess.cs.team != TEAM_ALLIES)) return false;
    const int previous = s_t5NativeClass[clientNum];
    s_t5NativeClass[clientNum] = classIndex;
    if (previous == classIndex && client.sess.sessionState == SESS_STATE_PLAYING) return true;
    if (G_T5NativeSpawnClient(clientNum)) return true;
    s_t5NativeClass[clientNum] = previous;
    return false;
}

int G_T5NativeGetClass(int clientNum)
{
    return clientNum >= 0 && clientNum < MAX_CLIENTS ? s_t5NativeClass[clientNum] : -1;
}

void G_T5NativeRecordDeath(gentity_s *victim, gentity_s *attacker)
{
    if (!s_t5NativeTDMActive || !victim || !victim->client)
        return;
    const int victimNum = static_cast<int>(victim - g_entities);
    if (victimNum < 0 || victimNum >= level.maxclients)
        return;

    s_t5NativeRespawnAt[victimNum] = level.time + Dvar_GetInt("jsg_t5_respawn_delay");
    const bool scriptOwnsMatchScoring = GScr_T5NativeTDMCallbacksLoaded();
    if (!scriptOwnsMatchScoring)
        ++victim->client->sess.deaths;
    const bool opposingPlayer = !scriptOwnsMatchScoring && attacker && attacker != victim && attacker->client
        && attacker->client->sess.connected == CON_CONNECTED
        && (attacker->client->sess.cs.team == TEAM_AXIS || attacker->client->sess.cs.team == TEAM_ALLIES)
        && attacker->client->sess.cs.team != victim->client->sess.cs.team;
    if (opposingPlayer)
    {
        ++attacker->client->sess.kills;
        attacker->client->sess.score += 100;
        level.teamScores[attacker->client->sess.cs.team] += 100;
        const int scoreCommand = attacker->client->sess.cs.team == TEAM_AXIS ? 71 : 72;
        SV_GameSendServerCommand(-1, SV_CMD_CAN_IGNORE,
            va("%c %i", scoreCommand, level.teamScores[attacker->client->sess.cs.team]));
        level.bUpdateScoresForIntermission = 1;
        Com_Printf(CON_CHANNEL_SERVER,
            "Native T5 TDM score: killer=%d victim=%d team=%s playerScore=%d teamScore=%d.\n",
            attacker->s.number, victimNum,
            attacker->client->sess.cs.team == TEAM_AXIS ? "axis" : "allies",
            attacker->client->sess.score, level.teamScores[attacker->client->sess.cs.team]);
    }
    victim->client->sess.sessionState = SESS_STATE_DEAD;
    Com_Printf(CON_CHANNEL_SERVER, "Native T5 TDM death: victim=%d respawnAt=%d deaths=%d.\n",
        victimNum, s_t5NativeRespawnAt[victimNum], victim->client->sess.deaths);
    CalculateRanks();
}

#if defined(KISAK_UNIFIED_T5_PROVIDER)
namespace
{
    struct T5BotNavigation
    {
        bool owned = false;
        int stageMode = -1;
        int port = 0;
        int goal = -1;
        int nextDecision = 0;
        unsigned random = 1;
        float lastOrigin[3]{};
        int lastProgress = 0;
        int target = -1;
        int targetSeenAt = -1;
        int readyAt = 0;
        int burstEnd = 0;
        int nextBurst = 0;
        int reloadUntil = 0;
        int spawnCount = -1;
        int steerSide = 1;
        int steerUntil = 0;
        float lastSeen[3]{};
        float aimOffset[2]{};
    };
    T5BotNavigation s_t5Bots[MAX_CLIENTS];
    cmd_function_s s_t5StageBotCommand;
    cmd_function_s s_t5StageViewCommand;
    cmd_function_s s_t5StageDeathCommand;
    bool s_t5StageBotRegistered=false;

    void G_T5StageDeath_f()
    {
        if(!UnifiedRuntime_IsBackgroundAutomation() || !Dvar_GetInt("developer") ||
           !s_t5NativeTDMActive || !SV_T5LocalVisibilityActive() || !svs.clients ||
           svs.clients[0].header.state!=CS_ACTIVE ||
           svs.clients[0].header.netchan.remoteAddress.type!=NA_LOOPBACK ||
           !g_entities[0].r.inuse || !g_entities[0].client ||
           g_entities[0].client->sess.sessionState!=SESS_STATE_PLAYING) return;
        Cmd_Kill_f(&g_entities[0]);
    }

    void G_T5StageView_f()
    {
        if(!UnifiedRuntime_IsBackgroundAutomation() || !Dvar_GetInt("developer") ||
           !s_t5NativeTDMActive || !SV_T5LocalVisibilityActive() || Cmd_Argc()!=6 ||
           !svs.clients || svs.clients[0].header.state!=CS_ACTIVE ||
           svs.clients[0].header.netchan.remoteAddress.type!=NA_LOOPBACK) return;
        auto *player=&g_entities[0];
        if(!player->r.inuse || !player->client || player->client->sess.sessionState!=SESS_STATE_PLAYING) return;
        float origin[3],angles[3]={};
        for(int i=0;i<3;++i) origin[i]=static_cast<float>(atof(Cmd_Argv(i+1)));
        angles[1]=static_cast<float>(atof(Cmd_Argv(4)));
        angles[0]=static_cast<float>(atof(Cmd_Argv(5)));
        for(float v:origin) if(!std::isfinite(v) || fabsf(v)>1000000.f) return;
        for(float v:angles) if(!std::isfinite(v)) return;
        TeleportPlayer(player,origin,angles);
        Com_Printf(CON_CHANNEL_SERVER,"T5 staged local view at %.1f %.1f %.1f yaw %.1f pitch %.1f.\n",
            origin[0],origin[1],origin[2],angles[1],angles[0]);
        const auto &ps=player->client->ps;
        const auto *weapon=ps.weapon && ps.weapon<BG_GetNumWeapons()?BG_GetWeaponDef(ps.weapon):nullptr;
        Com_Printf(CON_CHANNEL_SERVER,"T5 local combat state: weapon=%u clip=%d reserve=%d capacity=%d start=%d maximum=%d state=%d time=%d delay=%d health=%d.\n",
            ps.weapon,weapon?ps.ammoclip[weapon->iClipIndex]:-1,weapon?ps.ammo[weapon->iAmmoIndex]:-1,
            weapon?weapon->iClipSize:-1,weapon?weapon->iStartAmmo:-1,weapon?weapon->iMaxAmmo:-1,
            ps.weaponstate,ps.weaponTime,ps.weaponDelay,player->health);
    }

    // Position existing server-owned bots for local framebuffer review.
    void G_T5StageBot_f()
    {
        if(!UnifiedRuntime_IsBackgroundAutomation() || !Dvar_GetInt("developer") ||
           !s_t5NativeTDMActive || !SV_T5LocalVisibilityActive() || Cmd_Argc()<3) return;
        const int slot=atoi(Cmd_Argv(1));
        if(slot<=0 || slot>=level.maxclients || !svs.clients || !s_t5Bots[slot].owned ||
           !svs.clients[slot].bIsTestClient || !g_entities[slot].client) return;
        auto &bot=s_t5Bots[slot];
        if(Cmd_Argc()==3 && !I_stricmp(Cmd_Argv(2),"release"))
        {
            bot.stageMode=-1;
            SV_BotSetUsercmdButton(slot,BUTTON_SPRINT,false);
            SV_BotSetUsercmdButton(slot,BUTTON_CROUCH,false);
            bot.nextDecision=0;
            return;
        }
        if(Cmd_Argc()!=7) return;
        float origin[3],angles[3]={0,0,0};
        for(int i=0;i<3;++i) origin[i]=static_cast<float>(atof(Cmd_Argv(i+2)));
        angles[1]=static_cast<float>(atof(Cmd_Argv(5)));
        for(float v:origin) if(!std::isfinite(v) || fabsf(v)>1000000.f) return;
        if(!std::isfinite(angles[1])) return;
        const char *mode=Cmd_Argv(6);
        int selected=!I_stricmp(mode,"idle")?0:!I_stricmp(mode,"walk")?1:
            !I_stricmp(mode,"run")?2:!I_stricmp(mode,"crouch")?3:-1;
        if(selected<0 || g_entities[slot].client->sess.sessionState!=SESS_STATE_PLAYING) return;
        bot.stageMode=selected;
        TeleportPlayer(&g_entities[slot],origin,angles);
        Com_Printf(CON_CHANNEL_SERVER,"T5 staged bot %d mode=%s at %.1f %.1f %.1f yaw %.1f.\n",
            slot,mode,origin[0],origin[1],origin[2],angles[1]);
    }

    unsigned G_T5BotRandom(T5BotNavigation &bot)
    {
        bot.random = bot.random * 1664525u + 1013904223u;
        return bot.random;
    }

    bool G_T5BotCanWalk(int clientNum, float yaw)
    {
        const auto &ent = g_entities[clientNum];
        const float radians = yaw * (3.14159265358979323846f / 180.0f);
        const float mins[3] = {-15, -15, 0}, maxs[3] = {15, 15, 70};
        float start[3] = {ent.r.currentOrigin[0], ent.r.currentOrigin[1], ent.r.currentOrigin[2] + 4};
        float end[3] = {start[0] + cosf(radians) * 96, start[1] + sinf(radians) * 96, start[2]};
        trace_t sweep{};
        G_TraceCapsule(&sweep, start, mins, maxs, end, clientNum, MASK_PLAYERSOLID);
        if (sweep.startsolid || sweep.allsolid || sweep.fraction < 0.99f) return false;
        float floor[3] = {end[0], end[1], end[2] - 48};
        trace_t ground{};
        G_TraceCapsule(&ground, end, mins, maxs, floor, clientNum, MASK_PLAYERSOLID);
        return !ground.startsolid && !ground.allsolid && ground.fraction < 1 && ground.normal[2] >= 0.7f;
    }

    int G_T5BotPickGoal(int clientNum, T5BotNavigation &bot)
    {
        const auto &origin = g_entities[clientNum].r.currentOrigin;
        int chosen = -1, count = 0;
        for (int i = level.maxclients; i < level.num_entities; ++i)
        {
            const auto &spawn = g_entities[i];
            if (!spawn.r.inuse || (!G_T5NativeSpawnHasTeam(spawn, TEAM_AXIS) &&
                                  !G_T5NativeSpawnHasTeam(spawn, TEAM_ALLIES))) continue;
            const float x = spawn.r.currentOrigin[0] - origin[0];
            const float y = spawn.r.currentOrigin[1] - origin[1];
            if (x*x + y*y < 256*256 || fabsf(spawn.r.currentOrigin[2] - origin[2]) > 80) continue;
            if (G_T5BotRandom(bot) % ++count == 0) chosen = i;
        }
        return chosen;
    }

    float G_T5BotDistanceSquared(const float *a, const float *b)
    {
        const float x = a[0] - b[0], y = a[1] - b[1], z = a[2] - b[2];
        return x*x + y*y + z*z;
    }

    bool G_T5BotEnemy(int self, int other)
    {
        if (other < 0 || other >= level.maxclients || other == self) return false;
        const auto &ent = g_entities[other];
        if (!ent.r.inuse || !ent.client || ent.health <= 0 ||
            ent.client->sess.connected != CON_CONNECTED ||
            ent.client->sess.sessionState != SESS_STATE_PLAYING ||
            ent.client->ps.pm_type != PM_NORMAL) return false;
        const auto team = ent.client->sess.cs.team;
        return (team == TEAM_AXIS || team == TEAM_ALLIES)
            && team != g_entities[self].client->sess.cs.team;
    }

    bool G_T5BotVisible(int self, int other, float *point)
    {
        const auto &enemy = g_entities[other];
        Vec3Copy(enemy.client->ps.origin, point);
        point[2] += enemy.client->ps.viewHeightCurrent * 0.76f;
        float eye[3];
        G_GetPlayerViewOrigin(&g_entities[self].client->ps, eye);
        return G_LocationalTracePassed(eye, point, self, other, MASK_SHOT, nullptr) != 0;
    }

    float G_T5BotTurn(float current, float desired, float maxStep)
    {
        return AngleNormalize180(current + (std::max)(-maxStep,
            (std::min)(maxStep, AngleDelta(desired, current))));
    }

    void G_T5BotCombatInput(int slot, bool attack, bool ads, bool reload)
    {
        SV_BotSetUsercmdButton(slot, BUTTON_ATTACK, attack);
        SV_BotSetUsercmdButton(slot, BUTTON_ADS, ads);
        SV_BotSetUsercmdButton(slot, BUTTON_RELOAD, reload);
    }

    void G_T5BotThink(int slot, T5BotNavigation &bot)
    {
        auto &ent = g_entities[slot];
        auto &ps = ent.client->ps;
        const int now = level.time;
        if (bot.spawnCount != ps.stats[STAT_SPAWN_COUNT])
        {
            bot.spawnCount = ps.stats[STAT_SPAWN_COUNT];
            bot.target = bot.goal = -1;
            bot.targetSeenAt = -1;
            bot.readyAt = bot.burstEnd = bot.nextBurst = bot.reloadUntil = 0;
            bot.steerUntil = bot.nextDecision = 0;
            bot.lastProgress = now;
            Vec3Copy(ps.origin, bot.lastOrigin);
        }
        if (now < bot.nextDecision) return;
        bot.nextDecision = now + 100;

        // Adapted from the available T5 Bot Warfare difficulty timings.
        // Values are controller settings while retail bot AI remains unavailable.
        struct Difficulty { int reactionMin, reactionMax, fireMin, fireMax; float turn, error; };
        static const Difficulty difficulties[] = {
            {1200, 1600, 900, 1000, 10, 3.0f},
            {800, 1200, 600, 800, 16, 1.8f},
            {400, 700, 400, 600, 22, 1.1f},
            {100, 300, 300, 500, 28, 0.6f}
        };
        const auto &difficulty = difficulties[(std::max)(0, (std::min)(3, Dvar_GetInt("jsg_t5_bot_difficulty")))];

        // Retain a visible target unless another is substantially closer.
        int target = -1;
        float best = 1800.0f * 1800.0f, aimPoint[3]{};
        for (int i = 0; i < level.maxclients; ++i)
        {
            if (!G_T5BotEnemy(slot, i)) continue;
            const float dist = G_T5BotDistanceSquared(ps.origin, g_entities[i].client->ps.origin);
            const float weighted = i == bot.target ? dist * 0.72f : dist;
            if (weighted >= best) continue;
            float point[3];
            if (!G_T5BotVisible(slot, i, point)) continue;
            best = weighted;
            target = i;
            Vec3Copy(point, aimPoint);
        }
        if (target >= 0)
        {
            if (target != bot.target || bot.targetSeenAt < 0 || now - bot.targetSeenAt > 500)
            {
                bot.readyAt = now + difficulty.reactionMin +
                    int(G_T5BotRandom(bot) % (difficulty.reactionMax - difficulty.reactionMin + 1));
                bot.burstEnd = 0;
                bot.nextBurst = bot.readyAt;
                bot.aimOffset[0] = (float(int((G_T5BotRandom(bot) >> 16) % 201) - 100) / 100.0f) * difficulty.error;
                bot.aimOffset[1] = (float(int((G_T5BotRandom(bot) >> 16) % 201) - 100) / 100.0f) * difficulty.error;
            }
            bot.target = target;
            bot.targetSeenAt = now;
            Vec3Copy(g_entities[target].client->ps.origin, bot.lastSeen);
            bot.goal = -1;
        }
        else if (bot.target >= 0 && (!G_T5BotEnemy(slot, bot.target) ||
            bot.targetSeenAt < 0 || now - bot.targetSeenAt > 2500))
        {
            bot.target = -1;
            bot.targetSeenAt = -1;
            bot.goal = -1;
        }

        const float dx = ps.origin[0] - bot.lastOrigin[0], dy = ps.origin[1] - bot.lastOrigin[1];
        if (dx*dx + dy*dy > 24*24)
        {
            Vec3Copy(ps.origin, bot.lastOrigin);
            bot.lastProgress = now;
        }
        if (target < 0 && bot.target < 0 && (bot.goal < 0 || bot.goal >= level.num_entities ||
            !g_entities[bot.goal].r.inuse || now - bot.lastProgress > 2500))
        {
            bot.goal = G_T5BotPickGoal(slot, bot);
            bot.lastProgress = now;
            Vec3Copy(ps.origin, bot.lastOrigin);
        }

        float desiredYaw = ps.viewangles[1], desiredPitch = 0;
        if (target >= 0)
        {
            float eye[3];
            G_GetPlayerViewOrigin(&ps, eye);
            const float x = aimPoint[0] - eye[0], y = aimPoint[1] - eye[1], z = aimPoint[2] - eye[2];
            desiredYaw = atan2f(y, x) * (180.0f / 3.14159265358979323846f) + bot.aimOffset[1];
            desiredPitch = -atan2f(z, sqrtf(x*x + y*y)) * (180.0f / 3.14159265358979323846f) + bot.aimOffset[0];
        }
        else if (bot.target >= 0 || bot.goal >= 0)
        {
            const float *goal = bot.target >= 0 ? bot.lastSeen : g_entities[bot.goal].r.currentOrigin;
            const float x = goal[0] - ps.origin[0], y = goal[1] - ps.origin[1];
            if (x*x + y*y > 64*64)
                desiredYaw = atan2f(y, x) * (180.0f / 3.14159265358979323846f);
        }
        float angles[3] = {
            G_T5BotTurn(ps.viewangles[0], desiredPitch, difficulty.turn * 0.6f),
            G_T5BotTurn(ps.viewangles[1], desiredYaw, difficulty.turn), 0.0f
        };
        SetClientViewAngle(&ent, angles);

        const int clipIndex = ps.weapon ? BG_ClipForWeapon(ps.weapon) : -1;
        const WeaponDef *weapon = ps.weapon ? BG_GetWeaponDef(ps.weapon) : nullptr;
        const int clip = clipIndex >= 0 ? ps.ammoclip[clipIndex] : 0;
        const int reserve = weapon ? ps.ammo[weapon->iAmmoIndex] : 0;
        const bool reloading = ps.weaponstate >= WEAPON_RELOADING && ps.weaponstate <= WEAPON_RELOAD_END;
        if (reloading) bot.reloadUntil = now + 200;
        if (!reloading && reserve > 0 && (clip == 0 || (target < 0 && weapon && clip <= weapon->iClipSize / 2))
            && now >= bot.reloadUntil)
            bot.reloadUntil = now + 200;
        const bool reload = now < bot.reloadUntil && !reloading;
        const bool aligned = target >= 0 && fabsf(AngleDelta(desiredYaw, angles[1])) < 5.0f
            && fabsf(AngleDelta(desiredPitch, angles[0])) < 5.0f;
        bool attack = false;
        if (aligned && now >= bot.readyAt && clip > 0 && !reloading && !reload)
        {
            if (now >= bot.nextBurst && now >= bot.burstEnd)
            {
                bot.burstEnd = now + difficulty.fireMin +
                    int(G_T5BotRandom(bot) % (difficulty.fireMax - difficulty.fireMin + 1));
                bot.nextBurst = bot.burstEnd + 150 + int(G_T5BotRandom(bot) % 180);
            }
            attack = now < bot.burstEnd;
        }
        G_T5BotCombatInput(slot, attack, target >= 0, reload);

        // Move independently of the view direction while engaging.
        float moveYaw = desiredYaw;
        bool wantMove = false;
        if (target >= 0)
        {
            wantMove = true;
            if (G_T5BotDistanceSquared(ps.origin, g_entities[target].client->ps.origin) <= 450*450)
            {
                if (now >= bot.steerUntil)
                {
                    bot.steerSide = (G_T5BotRandom(bot) & 0x10000u) ? 1 : -1;
                    bot.steerUntil = now + 900;
                }
                moveYaw = angles[1] + bot.steerSide * 90.0f;
            }
        }
        else if (bot.target >= 0 || bot.goal >= 0)
        {
            const float *goal = bot.target >= 0 ? bot.lastSeen : g_entities[bot.goal].r.currentOrigin;
            const float x = goal[0] - ps.origin[0], y = goal[1] - ps.origin[1];
            wantMove = x*x + y*y > 72*72;
            if (!wantMove && bot.target < 0) bot.goal = -1;
        }
        int forward = 0, right = 0;
        if (wantMove)
        {
            const int side = bot.steerSide ? bot.steerSide : 1;
            for (float turn : {0.0f, 35.0f, -35.0f, 70.0f, -70.0f, 110.0f, -110.0f, 180.0f})
            {
                const float candidate = moveYaw + side * turn;
                if (!G_T5BotCanWalk(slot, candidate)) continue;
                if (turn != 0 && now >= bot.steerUntil)
                {
                    bot.steerSide = turn > 0 ? side : -side;
                    bot.steerUntil = now + 700;
                }
                const float relative = AngleDelta(candidate, angles[1]) * (3.14159265358979323846f / 180.0f);
                forward = int(cosf(relative) * 100);
                right = int(-sinf(relative) * 100);
                break;
            }
        }
        SV_BotSetUsercmdMovement(slot, forward, right);
    }

    void G_T5NativeRunBots()
    {
        // Spawn after server loading has finished. SV_SpawnServer reconnects
        // all clients after its initial frames, which would strand early bots.
        if (!SV_Loaded() || !SV_T5LocalVisibilityActive() || !svs.clients || level.maxclients < 2) return;
        bool humanActive = false;
        for (int i = 0; i < level.maxclients; ++i)
            if (svs.clients[i].header.state == CS_ACTIVE && !svs.clients[i].bIsTestClient)
                humanActive = true;
        if (!humanActive) return;
        const int desired = (std::min)(Dvar_GetInt("jsg_t5_bots"), level.maxclients - 1);
        int count = 0;
        for (int i = 0; i < level.maxclients; ++i)
        {
            auto &bot = s_t5Bots[i];
            const auto &client = svs.clients[i];
            if (!bot.owned || !client.bIsTestClient || client.header.netchan.remoteAddress.type != NA_BOT ||
                client.header.netchan.remoteAddress.port != bot.port)
            {
                bot = {};
                continue;
            }
            if (++count > desired)
            {
                SV_DropClient(&svs.clients[i], "EXE_DISCONNECTED", false);
                bot = {};
                continue;
            }
            auto &ent = g_entities[i];
            if (Dvar_GetBool("jsg_t5_combat_debug") && level.framenum % 100 == 0)
            {
                Com_Printf(CON_CHANNEL_SERVER, "T5 bot position: slot=%d time=%d origin=[%.1f %.1f %.1f] goal=%d cmd=%d/%d move=%d pm=%d.\n",
                    i, level.time, ent.r.currentOrigin[0], ent.r.currentOrigin[1], ent.r.currentOrigin[2], bot.goal,
                    ent.client ? ent.client->ps.commandTime : -1, ent.client ? ent.client->sess.cmd.serverTime : -1,
                    ent.client ? ent.client->sess.cmd.forwardmove : 0, ent.client ? ent.client->ps.pm_type : -1);
            }
            if (!ent.client || !ent.r.inuse || ent.client->sess.sessionState != SESS_STATE_PLAYING ||
                ent.client->ps.pm_type != PM_NORMAL || ent.health <= 0)
            {
                SV_BotSetUsercmdMovement(i, 0, 0);
                G_T5BotCombatInput(i, false, false, false);
                continue;
            }
            if(bot.stageMode>=0)
            {
                G_T5BotCombatInput(i, false, false, false);
                SV_BotSetUsercmdMovement(i,bot.stageMode==0?0:100,0);
                SV_BotSetUsercmdButton(i,BUTTON_SPRINT,bot.stageMode==2);
                SV_BotSetUsercmdButton(i,BUTTON_CROUCH,bot.stageMode==3);
                continue;
            }
            G_T5BotThink(i, bot);
        }
        // A restart retires the old roster into zombie slots. Wait for their
        // normal timeout so the replacement clients can reuse those slots.
        if (count < desired)
            for (int i = 0; i < level.maxclients; ++i)
                if (svs.clients[i].bIsTestClient && svs.clients[i].header.state == CS_ZOMBIE) return;
        while (count < desired)
        {
            gentity_s *ent = SV_AddTestClient();
            if (!ent) break;
            const int slot = ent->s.number;
            if (slot < 0 || slot >= level.maxclients) break;
            auto &bot = s_t5Bots[slot];
            bot = {};
            bot.owned = true;
            bot.port = svs.clients[slot].header.netchan.remoteAddress.port;
            bot.random = static_cast<unsigned>(slot * 7919 + level.time + 1);
            bot.lastProgress = level.time;
            Vec3Copy(ent->r.currentOrigin, bot.lastOrigin);
            Com_Printf(CON_CHANNEL_SERVER, "T5 development bot joined: slot=%d team=%d.\n",
                slot, ent->client ? ent->client->sess.cs.team : TEAM_BAD);
            ++count;
        }
    }
}
#endif

void G_T5NativeRunFrame()
{
    if (!s_t5NativeTDMActive)
        return;
#if defined(KISAK_UNIFIED_T5_PROVIDER)
    // Bot navigation is independently owned. Script callbacks may own the
    // match lifecycle without suppressing the local client updates.
    if (!s_t5NativeMatchEnded)
        G_T5NativeRunBots();
#endif
    if (GScr_T5NativeTDMCallbacksLoaded())
        return;
    if (!s_t5NativeMatchEnded)
    {
        for (int clientNum = 0; clientNum < level.maxclients; ++clientNum)
        {
            if (s_t5NativeRespawnAt[clientNum] > 0 && level.time >= s_t5NativeRespawnAt[clientNum]
                && level.clients[clientNum].sess.connected == CON_CONNECTED
                && level.clients[clientNum].sess.sessionState == SESS_STATE_DEAD)
            {
                if (!G_T5NativeSpawnClient(clientNum))
                    s_t5NativeRespawnAt[clientNum] = level.time + 250;
            }
        }
        const int scoreLimit = (std::max)(1, Dvar_GetInt("jsg_t5_score_limit"));

        const bool scoreReached = level.teamScores[TEAM_AXIS] >= scoreLimit
            || level.teamScores[TEAM_ALLIES] >= scoreLimit;
        const bool timeExpired = s_t5NativeMatchDeadline > 0 && level.time >= s_t5NativeMatchDeadline;
        if (!scoreReached && !timeExpired)
            return;

        const int winner = level.teamScores[TEAM_AXIS] == level.teamScores[TEAM_ALLIES]
            ? 0 : level.teamScores[TEAM_AXIS] > level.teamScores[TEAM_ALLIES] ? -1 : -2;
        char mapWinner[1024];
        SV_GetConfigstring(CS_MULTI_MAPWINNER, mapWinner, sizeof(mapWinner));
        Info_SetValueForKey(mapWinner, "winner", va("%d", winner));
        SV_SetConfigstring(CS_MULTI_MAPWINNER, mapWinner);
        s_t5NativeMatchEnded = true;
        s_t5NativeMatchEndTime = level.time;
        Com_Printf(CON_CHANNEL_SERVER,
            "Native T5 TDM match ended: winner=%s axis=%d allies=%d duration=%dms.\n",
            winner == -1 ? "axis" : winner == -2 ? "allies" : "tie",
            level.teamScores[TEAM_AXIS], level.teamScores[TEAM_ALLIES],
            level.time - s_t5NativeMatchStartTime);
        for (int clientNum = 0; clientNum < level.maxclients; ++clientNum)
        {
            gclient_s &client = level.clients[clientNum];
            if (client.sess.connected != CON_CONNECTED)
                continue;
            client.sess.sessionState = SESS_STATE_INTERMISSION;
            client.ps.pm_type = PM_INTERMISSION;
            g_entities[clientNum].takedamage = 0;
            if (g_entities[clientNum].r.linked)
                SV_UnlinkEntity(&g_entities[clientNum]);
            BG_PlayerStateToEntityState(&client.ps, &g_entities[clientNum].s, 1, 1u);
            SendScoreboard(&g_entities[clientNum]);
        }
        return;
    }

    const int intermissionTime = (std::max)(1, Dvar_GetInt("jsg_t5_intermission_time"));
    if (level.time - s_t5NativeMatchEndTime >= intermissionTime * 1000)
    {
        s_t5NativeTDMActive = false;
        Com_Printf(CON_CHANNEL_SERVER, "Restarting T5 TDM on %s.\n", Dvar_GetString("mapname"));
        // A full same-map load reconnects the local client and retires the
        // previous synthetic roster before the next match starts.
        Cbuf_AddText(0, va("map %s\n", Dvar_GetString("mapname")));
    }
}
const dvar_t *g_TeamName_Allies;
const dvar_t *g_debugBullets;
const dvar_t *g_synchronousClients;
const dvar_t *g_knockback;
const dvar_t *player_throwbackInnerRadius;
const dvar_t *g_ScoresColor_MyTeam;
const dvar_t *g_allowVote;
const dvar_t *anim_deltas_debug;
const dvar_t *g_dedicated;
const dvar_t *g_TeamColor_Allies;
const dvar_t *g_antilag ;
const dvar_t *g_TeamIcon_Allies;
const dvar_t *g_playerCollisionEjectSpeed;
const dvar_t *g_entinfo ;
const dvar_t *melee_debug;
const dvar_t *g_useholdspawndelay;
const dvar_t *g_TeamColor_Free;
const dvar_t *g_debugPlayerAnimScript;
const dvar_t *g_fogColorReadOnly;
const dvar_t *g_fogMaxOpacityReadOnly;
const dvar_t *g_dropUpSpeedBase;
const dvar_t *g_listEntity;
const dvar_t *g_inactivity;
const dvar_t *g_TeamIcon_Spectator;
const dvar_t *g_redCrosshairs;
const dvar_t *g_cheats  ;
const dvar_t *g_TeamColor_Spectator;
const dvar_t *g_fogHalfDistReadOnly;
const dvar_t *g_maxDroppedWeapons;
const dvar_t *g_dropForwardSpeed;
const dvar_t *g_ScoresColor_Free;
const dvar_t *g_minGrenadeDamageSpeed;
const dvar_t *g_dropHorzSpeedRand;
const dvar_t *g_voiceChatTalkingDuration;
const dvar_t *g_ScoresColor_Spectator;
const dvar_t *g_useholdtime;
const dvar_t *g_ScoresColor_EnemyTeam;
const dvar_t *g_compassShowEnemies;
const dvar_t *g_speed   ;
const dvar_t *g_friendlyNameDist;
const dvar_t *g_log     ;
const dvar_t *g_TeamName_Axis;
const dvar_t *g_TeamIcon_Axis;
const dvar_t *bullet_penetrationEnabled;
const dvar_t *g_TeamColor_Axis;
const dvar_t *g_NoScriptSpam;
const dvar_t *g_banIPs  ;
const dvar_t *g_gametype;
const dvar_t *g_fogStartDistReadOnly;
const dvar_t *g_debugLocDamage;
const dvar_t *g_logSync ;
const dvar_t *g_mantleBlockTimeBuffer;
const dvar_t *player_throwbackOuterRadius;
const dvar_t *g_oldVoting;
const dvar_t *g_ScoresColor_Axis;
const dvar_t *g_TeamIcon_Free;
const dvar_t *g_motd    ;
const dvar_t *g_TeamColor_EnemyTeam;
const dvar_t *g_debugDamage;
const dvar_t *g_clonePlayerMaxVelocity;
const dvar_t *ai_coverScore_coverType;
const dvar_t *ai_coverScore_distance;
const dvar_t *ai_coverScore_engagement;
const dvar_t *ai_coverScore_nodeAngle;
const dvar_t *ai_coverScore_playerLos;
const dvar_t *ai_coverScore_priority;
const dvar_t *ai_coverScore_targetDir;
const dvar_t *ai_coverScore_visibility;
const dvar_t *ai_debugCoverSelection;
const dvar_t *g_drawGrenadeHints;
const dvar_t *ai_showSuppression;
const dvar_t *ai_debugGrenadeHintArc;

const dvar_t *voice_global;
const dvar_t *voice_localEcho;
const dvar_t *voice_deadChat;

bgs_t level_bgs;
level_locals_t level;
gentity_s g_entities[MAX_GENTITIES];
gclient_s g_clients[64];
float g_iw3CampaignMapSunColor[3] = { 1.0f, 1.0f, 1.0f };
float g_iw3CampaignMapSunDirection[3] = { 0.0f, 0.0f, 1.0f };
const char *g_entinfoNames[9] =
{
    "off",
    "all ents / draw lines / draw info",
    "selected ent / draw lines / draw info",
    "selected ent / draw info",
    "all ents / draw goal lines and radii",
    "selected ent / draw goal lines and radii",
    "reserved",
    "selected entity animation",
    NULL
};

void __cdecl TRACK_g_main()
{
    track_static_alloc_internal(&level, sizeof(level), "level", 9);
    track_static_alloc_internal(g_entities, 643072, "g_entities", 9);
    track_static_alloc_internal(g_clients, sizeof(g_clients), "g_clients", 9);
    //track_static_alloc_internal(entityHandlers, 960, "entityHandlers", 9);
    track_static_alloc_internal(g_entinfoNames, sizeof(g_entinfoNames), "g_entinfoNames", 0);
}

int32_t __cdecl G_GetSavePersist()
{
    return level.savepersist;
}

void __cdecl G_SetSavePersist(int32_t savepersist)
{
    level.savepersist = savepersist;
}

double __cdecl G_GetFogOpaqueDistSqrd()
{
    return level.fFogOpaqueDistSqrd;
}

int32_t __cdecl G_GetClientScore(int32_t clientNum)
{
    return level.clients[clientNum].sess.score;
}

int32_t __cdecl G_GetClientArchiveTime(int32_t clientNum)
{
    return level.clients[clientNum].sess.archiveTime;
}

void __cdecl G_SetClientArchiveTime(int32_t clientNum, int32_t time)
{
    level.clients[clientNum].sess.archiveTime = time;
}

clientState_s *__cdecl G_GetClientState(int32_t clientNum)
{
    return &level.clients[clientNum].sess.cs;
}

gclient_s *__cdecl G_GetPlayerState(int32_t clientNum)
{
    return &level.clients[clientNum];
}

int32_t __cdecl G_GetClientSize()
{
    return static_cast<int32_t>(sizeof(gclient_s));
}

void __cdecl G_FreeEntities()
{
    gentity_s *e; // [esp+0h] [ebp-8h]
    int32_t i; // [esp+4h] [ebp-4h]
    int32_t ia; // [esp+4h] [ebp-4h]

    e = g_entities;
    for (i = 0; i < level.num_entities; ++i)
    {
        if (e->r.inuse)
            G_FreeEntity(e);
        ++e;
    }
    if (g_entities[ENTITYNUM_WORLD].r.inuse)
        G_FreeEntity(&g_entities[ENTITYNUM_WORLD]);
    for (ia = 0; ia < 32; ++ia)
    {
        level.droppedWeaponCue[ia].setEnt(NULL);
    }
    iassert(!g_entities[ENTITYNUM_NONE].r.inuse);
    level.num_entities = 0;
    level.firstFreeEnt = 0;
    level.lastFreeEnt = 0;
}

bool __cdecl G_ExitAfterConnectPaths()
{
    return 0;
}

int32_t __cdecl G_IsServerGameSystem(int32_t clientNum)
{
    if (!g_debugPlayerAnimScript)
        return 0;
    if (clientNum != g_debugPlayerAnimScript->current.integer)
        return 0;
    if (bgs != &level_bgs)
        return 0;
    Com_Printf(CON_CHANNEL_ANIM, "(%i) ", level.time);
    return 1;
}

#if defined(KISAK_T4_ACTOR_RUNTIME)
static bool G_SessionUsesActorRuntime()
{
    return DB_HasGameplayCapability(MAP_CAPABILITY_HUMAN_ACTORS)
        || DB_HasGameplayCapability(MAP_CAPABILITY_ZOMBIE_ACTORS);
}

static cmd_function_s s_t4ActorDumpCommand;
static bool s_t4ActorDumpCommandRegistered;
static cmd_function_s s_iw3CampaignActorSpawnerTestCommand;
static bool s_iw3CampaignActorSpawnerTestCommandRegistered;
static cmd_function_s s_iw3CampaignMeleeTestCommand;
static bool s_iw3CampaignMeleeTestCommandRegistered;
static cmd_function_s s_iw3CampaignVehicleDumpCommand;
static bool s_iw3CampaignVehicleDumpCommandRegistered;
static cmd_function_s s_iw3CampaignVehicleFireTestCommand;
static bool s_iw3CampaignVehicleFireTestCommandRegistered;
static cmd_function_s s_campaignTeleportCommand;
static bool s_campaignTeleportCommandRegistered;
static cmd_function_s s_campaignBotSnapshotCommand;
static bool s_campaignBotSnapshotCommandRegistered;
static cmd_function_s s_campaignBotModeCommand;
static cmd_function_s s_campaignInvincibleCommand;
static bool s_campaignInvincibleCommandRegistered;
static bool s_campaignBotModeCommandRegistered;
static int s_campaignBotSnapshotNextTime;

// Development console command: coordinates are the player's feet, not the camera.
static void G_CampaignDebugTeleport_f()
{
    const bool campaignSession = Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname"))
        || DB_IsIW4CampaignSession() || DB_IsT4CampaignSession() || DB_IsT4WorldSession();
    if (!Dvar_GetInt("developer") || !campaignSession)
    {
        Com_Printf(CON_CHANNEL_SERVER,
            "jsg_campaign_teleport requires developer 1 and an active campaign session.\n");
        return;
    }
    if (Cmd_Argc() != 6)
    {
        Com_Printf(CON_CHANNEL_SERVER, "Usage: jsg_campaign_teleport x y z yaw pitch\n");
        return;
    }
    gentity_s *player = &g_entities[0];
    if (!player->r.inuse || !player->client || player->client->sess.sessionState != SESS_STATE_PLAYING)
        return;
    float origin[3] = { (float)atof(Cmd_Argv(1)), (float)atof(Cmd_Argv(2)), (float)atof(Cmd_Argv(3)) - 1.0f };
    float angles[3] = { (float)atof(Cmd_Argv(5)), (float)atof(Cmd_Argv(4)), 0.0f };
    TeleportPlayer(player, origin, angles);
    Com_Printf(CON_CHANNEL_SERVER, "JSG campaign teleport: player 0 origin [%.2f %.2f %.2f] pitch %.2f yaw %.2f\n",
        player->client->ps.origin[0], player->client->ps.origin[1], player->client->ps.origin[2], angles[0], angles[1]);
}

static void G_CampaignBotSnapshot_f()
{
    if (!Dvar_GetInt("developer") || !DB_IsIW3CampaignSession())
    {
        Com_Printf(CON_CHANNEL_SERVER, "jsg_campaign_bot_snapshot requires developer 1 in a local IW3 campaign session.\n");
        return;
    }
    if (level.time < s_campaignBotSnapshotNextTime)
    {
        Com_Printf(CON_CHANNEL_SERVER, "Campaign bot snapshot is rate limited.\n");
        return;
    }
    s_campaignBotSnapshotNextTime = level.time + 1000;
    Dvar_SetBoolByName("iw3_campaign_bot_snapshot_request", true);
    if (!g_entities[0].r.inuse || !g_entities[0].client || !svs.clients
        || svs.clients[0].header.state != CS_ACTIVE
        || svs.clients[0].header.netchan.remoteAddress.type != NA_LOOPBACK)
    {
        Com_Printf(CON_CHANNEL_SERVER, "Campaign bot snapshot requires active local player slot 0.\n");
        return;
    }

    const gentity_s &player = g_entities[0];
    const playerState_s &ps = player.client->ps;
    int pendingWeaponSelection = 0;
    const bool pendingSelection = SV_GetCampaignPendingWeaponSelection(0, &pendingWeaponSelection);
    const bool movementReleased = ps.pm_type == PM_NORMAL && !(ps.pm_flags & PMF_FROZEN)
        && !player.client->bFrozen && !player.tagInfo;
    const bool weaponsDisabled = (ps.weapFlags & 0x80) != 0;
    const bool weaponSelectionAllowed = movementReleased && !weaponsDisabled
        && ps.weaponstate == WEAPON_READY && ps.weaponTime <= 0;
    const WeaponDef *weaponDef = ps.weapon > 0 && ps.weapon < BG_GetNumWeapons() ? BG_GetWeaponDef(ps.weapon) : nullptr;
    const char *weaponName = weaponDef ? weaponDef->szInternalName : "none";
    const int clipAmmo = weaponDef ? ps.ammoclip[weaponDef->iClipIndex] : -1;
    const int stockAmmo = weaponDef ? ps.ammo[weaponDef->iAmmoIndex] : -1;
    Com_Printf(CON_CHANNEL_SERVER,
        "Campaign bot snapshot: map=%s player=0 origin=[%.2f %.2f %.2f] velocity=[%.2f %.2f %.2f] "
        "view=[%.2f %.2f %.2f] team=%d weapon=%u/%s clip=%d stock=%d health=%d session=%d connected=%d "
        "weaponState=%d weaponTime=%d weaponDelay=%d weapFlags=0x%x pm_type=%d pm_flags=0x%08x "
        "linked=%d playerFrozen=%d movementReleased=%d weaponsDisabled=%d weaponSelectionAllowed=%d "
        "input_owner=%s bot_mode=%d lastAcceptedUsercmdWeapon=%u pendingSelection=%d pendingWeapon=%d\n",
        Dvar_GetString("mapname"), ps.origin[0], ps.origin[1], ps.origin[2], ps.velocity[0], ps.velocity[1], ps.velocity[2],
        ps.viewangles[0], ps.viewangles[1], ps.viewangles[2], player.client->sess.cs.team,
        ps.weapon, weaponName, clipAmmo, stockAmmo, ps.stats[STAT_HEALTH], player.client->sess.sessionState,
        player.client->sess.connected, ps.weaponstate, ps.weaponTime, ps.weaponDelay, ps.weapFlags,
        ps.pm_type, ps.pm_flags, player.tagInfo != nullptr, player.client->bFrozen,
        movementReleased, weaponsDisabled, weaponSelectionAllowed,
        SV_IsCampaignPlayerBotModeEnabled(0) ? "bot" : "human",
        SV_IsCampaignPlayerBotModeEnabled(0), svs.clients[0].lastUsercmd.weapon,
        pendingSelection, pendingWeaponSelection);

    for (int slot = 0; slot < 4; ++slot)
    {
        const gentity_s &participant = g_entities[slot];
        const bool inUse = participant.r.inuse && participant.client && svs.clients
            && svs.clients[slot].header.state == CS_ACTIVE;
        if (!inUse)
        {
            Com_Printf(CON_CHANNEL_SERVER, "Campaign participant snapshot: slot=%d active=0 role=%d leader=%d\n",
                slot, SV_GetCampaignPlayerBotRole(slot), SV_GetCampaignPlayerBotLeader(slot));
            continue;
        }
        const playerState_s &participantPs = participant.client->ps;
        const WeaponDef *participantWeapon = participantPs.weapon > 0
            && participantPs.weapon < BG_GetNumWeapons() ? BG_GetWeaponDef(participantPs.weapon) : nullptr;
        Com_Printf(CON_CHANNEL_SERVER,
            "Campaign participant snapshot: slot=%d active=1 isbot=%d role=%d leader=%d origin=[%.1f %.1f %.1f] "
            "velocity=[%.1f %.1f %.1f] health=%d team=%d invincible=%d weapon=%u/%s clip=%d reserve=%d lastcmdWeapon=%u\n",
            slot, svs.clients[slot].bIsTestClient,
            SV_GetCampaignPlayerBotRole(slot), SV_GetCampaignPlayerBotLeader(slot),
            participantPs.origin[0], participantPs.origin[1], participantPs.origin[2],
            participantPs.velocity[0], participantPs.velocity[1], participantPs.velocity[2],
            participantPs.stats[STAT_HEALTH], participant.client->sess.cs.team,
            SV_IsCampaignPlayerInvincible(slot), participantPs.weapon,
            participantWeapon && participantWeapon->szInternalName ? participantWeapon->szInternalName : "none",
            participantWeapon ? participantPs.ammoclip[participantWeapon->iClipIndex] : -1,
            participantWeapon ? participantPs.ammo[participantWeapon->iAmmoIndex] : -1,
            svs.clients[slot].lastUsercmd.weapon);
    }

#if defined(KISAK_UNIFIED_RUNTIME)
    extern void __cdecl CG_PrintCampaignWeaponSnapshot(int localClientNum);
    CG_PrintCampaignWeaponSnapshot(0);
#endif

    for (uint32_t weaponIndex = 1; weaponIndex < BG_GetNumWeapons() && weaponIndex < 256; ++weaponIndex)
    {
        if (!Com_BitCheckAssert(ps.weapons, weaponIndex, 16))
            continue;
        const WeaponDef *ownedDef = BG_GetWeaponDef(weaponIndex);
        Com_Printf(CON_CHANNEL_SERVER,
            "Campaign server owned weapon: index=%u name=%s clip=%d reserve=%d.\n",
            weaponIndex, ownedDef && ownedDef->szInternalName ? ownedDef->szInternalName : "unknown",
            ownedDef ? ps.ammoclip[ownedDef->iClipIndex] : -1,
            ownedDef ? ps.ammo[ownedDef->iAmmoIndex] : -1);
    }

    for (int i = 0; i < MAX_OBJECTIVES; ++i)
    {
        const objective_t &objective = level.objectives[i];
        if (objective.state != OBJST_EMPTY)
            Com_Printf(CON_CHANNEL_SERVER,
                "Campaign objective snapshot: index=%d state=%d origin=[%.2f %.2f %.2f] entity=%d team=%d\n",
                i, objective.state, objective.origin[0], objective.origin[1], objective.origin[2],
                objective.entNum, objective.teamNum);
    }

    struct WarPigTriggerAnchor
    {
        const char *name;
        float origin[3];
    };
    if (I_stricmp(Dvar_GetString("mapname"), "bog_b"))
        return;
    static constexpr WarPigTriggerAnchor triggerAnchors[] = {
        { "truck_crush_player_in_position", { 3342.0f, 295.0f, 82.0f } },
        { "vehicle_path_gate_0", { 4917.0f, 978.0f, 64.0f } },
        { "vehicle_path_gate_1", { 3323.0f, 1297.0f, 64.0f } },
        { "vehicle_path_gate_2", { 3082.0f, 751.0f, 64.0f } },
        { "vehicle_path_gate_2_alternate", { 2736.0f, 952.0f, 64.0f } },
        { "teams_split_up", { 3544.0f, -3321.0f, -88.0f } },
        { "start_dumpster_push", { 3137.0f, -3724.0f, -91.0f } },
        { "price_inside_split_up_house", { 3412.0f, -3552.0f, -88.0f } },
        { "player_passed_dumpster", { 2718.0f, -4103.0f, -72.0f } },
        { "tank_zone_1", { 4414.0f, -1142.0f, 120.0f } },
        { "tank_zone_2", { 5225.0f, -1363.0f, 120.0f } },
        { "door_block_trigger", { 4256.0f, -4834.0f, 74.0f } },
        { "t72_kill_player_trigger", { 4462.0f, -4448.0f, -70.0f } },
        { "player_in_seaknight", { 8444.6f, -4986.8f, -134.4f } },
    };
    int emitted = 0;
    for (const WarPigTriggerAnchor &anchor : triggerAnchors)
    {
        bool found = false;
        for (int i = MAX_CLIENTS; i < level.num_entities; ++i)
        {
            const gentity_s &ent = g_entities[i];
            if (!ent.r.inuse || I_strnicmp(SL_ConvertToString(ent.classname), "trigger", 7)
                || fabsf(ent.r.currentOrigin[0] - anchor.origin[0]) > 1.0f
                || fabsf(ent.r.currentOrigin[1] - anchor.origin[1]) > 1.0f
                || fabsf(ent.r.currentOrigin[2] - anchor.origin[2]) > 1.0f)
                continue;
            Com_Printf(CON_CHANNEL_SERVER,
                "War Pig trigger snapshot: name=%s ent=%d targetname=%s classname=%s origin=[%.2f %.2f %.2f] "
                "worldBounds=[%.2f %.2f %.2f]-[%.2f %.2f %.2f] linked=%d contents=0x%x inuse=%d\n",
                anchor.name, i, SL_ConvertToString(ent.targetname), SL_ConvertToString(ent.classname),
                ent.r.currentOrigin[0], ent.r.currentOrigin[1], ent.r.currentOrigin[2],
                ent.r.absmin[0], ent.r.absmin[1], ent.r.absmin[2], ent.r.absmax[0], ent.r.absmax[1],
                ent.r.absmax[2], ent.r.linked, ent.r.contents, ent.r.inuse);
            found = true;
            ++emitted;
            break;
        }
        if (!found)
            Com_Printf(CON_CHANNEL_SERVER, "War Pig trigger snapshot: name=%s entity=not_found\n", anchor.name);
    }
    Com_Printf(CON_CHANNEL_SERVER,
        "War Pig snapshot detail: %d named triggers matched compiled anchors; bounds are runtime broad-phase world bounds, not brush interiors.\n",
        emitted);
}

static void G_CampaignBotMode_f()
{
    if (!Dvar_GetInt("developer") || !DB_IsIW3CampaignSession()
        || I_stricmp(Dvar_GetString("mapname"), "bog_b"))
    {
        Com_Printf(CON_CHANNEL_SERVER,
            "jsg_campaign_bot_mode requires developer 1 in local War Pig (bog_b).\n");
        return;
    }
    if (Cmd_Argc() == 2)
    {
        const char *action = Cmd_Argv(1);
        if (!I_stricmp(action, "status"))
        {
            Com_Printf(CON_CHANNEL_SERVER, "War Pig Bot Mode status: enabled=%d client=0\n",
                SV_IsCampaignPlayerBotModeEnabled(0) ? 1 : 0);
            return;
        }
        if (!I_stricmp(action, "on") || !I_stricmp(action, "off"))
        {
            const bool enabled = !I_stricmp(action, "on");
            if (SV_SetCampaignPlayerBotMode(0, enabled))
                Com_Printf(CON_CHANNEL_SERVER, "War Pig Bot Mode result: enabled=%d client=0\n", enabled ? 1 : 0);
            else
                Com_Printf(CON_CHANNEL_SERVER, "War Pig Bot Mode change failed: client 0 is not active.\n");
            return;
        }
    }

    // Per-slot behavior configuration used by the four-player local campaign
    // stress run: <slot> autonomous|follow|off [leaderSlot]. These role dvars
    // survive the authored retry's map_restart and are consumed by GSC.
    if (Cmd_Argc() >= 3 && Cmd_Argc() <= 4)
    {
        const int slot = atoi(Cmd_Argv(1));
        const char *behavior = Cmd_Argv(2);
        const int leader = Cmd_Argc() == 4 ? atoi(Cmd_Argv(3)) : -1;
        if (slot < 0 || slot >= 4 || !svs.clients || !g_entities[slot].r.inuse
            || !g_entities[slot].client || svs.clients[slot].header.state != CS_ACTIVE
            || (!(svs.clients[slot].bIsTestClient
                    && svs.clients[slot].header.netchan.remoteAddress.type == NA_BOT)
                && (svs.clients[slot].bIsTestClient
                    || svs.clients[slot].header.netchan.remoteAddress.type != NA_LOOPBACK)))
        {
            Com_Printf(CON_CHANNEL_SERVER, "War Pig Bot Mode change failed: slot %d is not an active local participant.\n", slot);
            return;
        }
        int role = 0;
        if (!I_stricmp(behavior, "autonomous")) role = 1;
        else if (!I_stricmp(behavior, "follow")) role = 2;
        else if (I_stricmp(behavior, "off"))
        {
            Com_Printf(CON_CHANNEL_SERVER, "Usage: jsg_campaign_bot_mode <slot> autonomous|follow|off [leaderSlot]\n");
            return;
        }
        if (role == 2 && (Cmd_Argc() != 4 || leader < 0 || leader >= 4 || leader == slot))
        {
            Com_Printf(CON_CHANNEL_SERVER, "Follower mode requires a distinct leader slot 0 through 3.\n");
            return;
        }
        if (!SV_SetCampaignPlayerBotRole(slot, role, role == 2 ? leader : -1))
        {
            Com_Printf(CON_CHANNEL_SERVER, "War Pig participant role change failed for slot %d.\n", slot);
            return;
        }
        Com_Printf(CON_CHANNEL_SERVER, "War Pig participant role configured: slot=%d behavior=%s leader=%d identity=%s\n",
            slot, behavior, role == 2 ? leader : -1,
            svs.clients[slot].header.netchan.remoteAddress.type == NA_BOT ? "bot" : "host");
        return;
    }
    Com_Printf(CON_CHANNEL_SERVER, "Usage: jsg_campaign_bot_mode status|on|off OR <slot> autonomous|follow|off [leaderSlot]\n");
}

static void G_CampaignInvincible_f()
{
    if (!Dvar_GetInt("developer") || !DB_IsIW3CampaignSession()
        || I_stricmp(Dvar_GetString("mapname"), "bog_b"))
    {
        Com_Printf(CON_CHANNEL_SERVER, "jsg_campaign_invincible is available only in developer War Pig sessions.\n");
        return;
    }
    if (Cmd_Argc() != 3)
    {
        Com_Printf(CON_CHANNEL_SERVER, "Usage: jsg_campaign_invincible <slot 0-3> on|off\n");
        return;
    }
    const int slot = atoi(Cmd_Argv(1));
    const char *action = Cmd_Argv(2);
    if (slot < 0 || slot >= 4 || (I_stricmp(action, "on") && I_stricmp(action, "off")))
    {
        Com_Printf(CON_CHANNEL_SERVER, "Usage: jsg_campaign_invincible <slot 0-3> on|off\n");
        return;
    }
    const bool enabled = !I_stricmp(action, "on");
    if (!SV_SetCampaignPlayerInvincible(slot, enabled))
    {
        Com_Printf(CON_CHANNEL_SERVER, "Campaign participant invincibility change failed: slot %d is not active.\n", slot);
        return;
    }
    Com_Printf(CON_CHANNEL_SERVER, "Campaign participant invincibility result: slot=%d enabled=%d.\n", slot, enabled ? 1 : 0);
}
static cmd_function_s s_t4DebugViewActorCommand;
static bool s_t4DebugViewActorCommandRegistered;
static cmd_function_s s_t4DebugRestoreViewCommand;
static bool s_t4DebugRestoreViewCommandRegistered;
static bool s_t4DebugViewRestoreValid;
static int s_t4DebugViewRestoreClientNum;
static float s_t4DebugViewRestoreOrigin[3];
static float s_t4DebugViewRestoreAngles[3];

static void __cdecl G_DebugViewT4Actor_f()
{
    if (!G_SessionUsesActorRuntime())
    {
        Com_Printf(CON_CHANNEL_SERVER, "JSG debug actor view unavailable: this map has no actor runtime capability.\n");
        return;
    }

    if (Cmd_Argc() < 2 || Cmd_Argc() > 3)
    {
        Com_Printf(CON_CHANNEL_SERVER,
            "Usage: jsg_debug_view_actor <entity number|latest_corpse> [player|north|east|south|west]\n");
        return;
    }

    int actorNum = -1;
    if (I_stricmp(Cmd_Argv(1), "latest_corpse") == 0)
    {
        int newestCorpseTime = -1;
        for (int entnum = 0; entnum < level.num_entities; ++entnum)
        {
            const gentity_s *candidate = &level.gentities[entnum];
            if (!candidate->r.inuse || candidate->s.eType != ET_T4_ACTOR_CORPSE)
                continue;

            for (int slot = 0; slot < ARRAY_COUNT(g_actorCorpseInfo); ++slot)
            {
                const actorCorpseInfo_t &corpseInfo = g_actorCorpseInfo[slot];
                if (corpseInfo.entnum == entnum && corpseInfo.tree && corpseInfo.time >= newestCorpseTime)
                {
                    actorNum = entnum;
                    newestCorpseTime = corpseInfo.time;
                    break;
                }
            }
        }
        if (actorNum < 0)
        {
            Com_Printf(CON_CHANNEL_SERVER, "JSG debug actor view: no valid actor corpse is available.\n");
            return;
        }
    }
    else
    {
        actorNum = atoi(Cmd_Argv(1));
    }

    if (actorNum < 0 || actorNum >= level.num_entities)
    {
        Com_Printf(CON_CHANNEL_SERVER, "JSG debug actor view: entity %d is out of range.\n", actorNum);
        return;
    }

    gentity_s *actorEnt = &level.gentities[actorNum];
    const bool isLiveActor = actorEnt->r.inuse && actorEnt->s.eType == ET_T4_ACTOR
        && actorEnt->actor && actorEnt->health > 0;
    const bool isCorpse = actorEnt->r.inuse && actorEnt->s.eType == ET_T4_ACTOR_CORPSE;
    if (!isLiveActor && !isCorpse)
    {
        Com_Printf(CON_CHANNEL_SERVER,
            "JSG debug actor view: entity %d is not a live T4 actor or corpse.\n", actorNum);
        return;
    }

    gentity_s *player = nullptr;
    for (int clientNum = 0; clientNum < level.maxclients; ++clientNum)
    {
        gentity_s *candidate = &level.gentities[clientNum];
        if (candidate->r.inuse && candidate->client
            && candidate->client->sess.sessionState == SESS_STATE_PLAYING)
        {
            player = candidate;
            break;
        }
    }
    if (!player)
    {
        Com_Printf(CON_CHANNEL_SERVER, "JSG debug actor view: no active local player was found.\n");
        return;
    }

    if (!s_t4DebugViewRestoreValid)
    {
        s_t4DebugViewRestoreClientNum = player - g_entities;
        for (int axis = 0; axis < 3; ++axis)
        {
            s_t4DebugViewRestoreOrigin[axis] = player->r.currentOrigin[axis];
            s_t4DebugViewRestoreAngles[axis] = player->client->ps.viewangles[axis];
        }
        s_t4DebugViewRestoreValid = true;
    }

    float fromActor[3] = {
        player->r.currentOrigin[0] - actorEnt->r.currentOrigin[0],
        player->r.currentOrigin[1] - actorEnt->r.currentOrigin[1],
        0.0f
    };
    if (Cmd_Argc() == 3)
    {
        const char *viewSide = Cmd_Argv(2);
        if (I_stricmp(viewSide, "north") == 0)
        {
            fromActor[0] = 0.0f;
            fromActor[1] = 1.0f;
        }
        else if (I_stricmp(viewSide, "east") == 0)
        {
            fromActor[0] = 1.0f;
            fromActor[1] = 0.0f;
        }
        else if (I_stricmp(viewSide, "south") == 0)
        {
            fromActor[0] = 0.0f;
            fromActor[1] = -1.0f;
        }
        else if (I_stricmp(viewSide, "west") == 0)
        {
            fromActor[0] = -1.0f;
            fromActor[1] = 0.0f;
        }
        else if (I_stricmp(viewSide, "player") != 0)
        {
            Com_Printf(CON_CHANNEL_SERVER,
                "JSG debug actor view: side must be player, north, east, south, or west.\n");
            return;
        }
    }
    float horizontalLength = sqrtf(fromActor[0] * fromActor[0] + fromActor[1] * fromActor[1]);
    if (horizontalLength < 1.0f)
    {
        fromActor[0] = 1.0f;
        fromActor[1] = 0.0f;
        horizontalLength = 1.0f;
    }

    float viewOrigin[3] = {
        actorEnt->r.currentOrigin[0] + fromActor[0] * (192.0f / horizontalLength),
        actorEnt->r.currentOrigin[1] + fromActor[1] * (192.0f / horizontalLength),
        actorEnt->r.currentOrigin[2]
    };
    float directionToActor[3] = {
        actorEnt->r.currentOrigin[0] - viewOrigin[0],
        actorEnt->r.currentOrigin[1] - viewOrigin[1],
        0.0f
    };
    float viewAngles[3] = {};
    vectoangles(directionToActor, viewAngles);
    viewAngles[0] = isCorpse ? 16.0f : 0.0f;
    viewAngles[2] = 0.0f;

    TeleportPlayer(player, viewOrigin, viewAngles);
    Com_Printf(CON_CHANNEL_SERVER,
        "JSG debug actor view: moved local player beside %s %d ('%s') at (%.1f %.1f %.1f), pitch %.1f yaw %.1f.\n",
        isCorpse ? "corpse" : "actor", actorNum,
        actorEnt->classname ? SL_ConvertToString(actorEnt->classname) : "<unnamed>",
        viewOrigin[0], viewOrigin[1], viewOrigin[2], viewAngles[0], viewAngles[1]);
}

static void __cdecl G_DebugRestorePlayerView_f()
{
    if (!s_t4DebugViewRestoreValid)
    {
        Com_Printf(CON_CHANNEL_SERVER, "JSG debug actor view: no saved player view is available to restore.\n");
        return;
    }

    const int clientNum = s_t4DebugViewRestoreClientNum;
    if (clientNum < 0 || clientNum >= level.maxclients)
    {
        s_t4DebugViewRestoreValid = false;
        Com_Printf(CON_CHANNEL_SERVER, "JSG debug actor view: saved player is no longer available.\n");
        return;
    }

    gentity_s *player = &g_entities[clientNum];
    if (!player->r.inuse || !player->client || player->client->sess.sessionState != SESS_STATE_PLAYING)
    {
        s_t4DebugViewRestoreValid = false;
        Com_Printf(CON_CHANNEL_SERVER, "JSG debug actor view: saved player is no longer active.\n");
        return;
    }

    float restoreOrigin[3];
    float restoreAngles[3];
    for (int axis = 0; axis < 3; ++axis)
    {
        restoreOrigin[axis] = s_t4DebugViewRestoreOrigin[axis];
        restoreAngles[axis] = s_t4DebugViewRestoreAngles[axis];
    }
    restoreOrigin[2] -= 1.0f;
    TeleportPlayer(player, restoreOrigin, restoreAngles);
    s_t4DebugViewRestoreValid = false;
    Com_Printf(CON_CHANNEL_SERVER,
        "JSG debug actor view: restored player %d to (%.1f %.1f %.1f), yaw %.1f.\n",
        clientNum, restoreOrigin[0], restoreOrigin[1], restoreOrigin[2], restoreAngles[1]);
}

static void __cdecl G_DumpIW3CampaignVehicles_f()
{
    const bool iw4Campaign = DB_IsIW4CampaignSession();
    if (!Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname")) && !iw4Campaign)
    {
        Com_Printf(CON_CHANNEL_SERVER, "JSG campaign vehicle dump unavailable: this map is not a campaign session.\n");
        return;
    }
    if (Cmd_Argc() > 2)
    {
        Com_Printf(CON_CHANNEL_SERVER, "Usage: jsg_vehicle_dump [targetname]\n");
        return;
    }

    const char *targetFilter = Cmd_Argc() == 2 ? Cmd_Argv(1) : nullptr;
    unsigned vehicleCount = 0;
    Com_Printf(CON_CHANNEL_SERVER, "JSG campaign vehicle dump begin: map '%s', entities %d, filter '%s'.\n",
        Dvar_GetString("mapname"), level.num_entities, targetFilter ? targetFilter : "<all>");
    for (int entnum = 0; entnum < level.num_entities; ++entnum)
    {
        const gentity_s *ent = &level.gentities[entnum];
        if (!ent->r.inuse || !ent->scr_vehicle)
            continue;

        const char *targetname = ent->targetname ? SL_ConvertToString(ent->targetname) : "<none>";
        if (targetFilter && I_stricmp(targetname, targetFilter))
            continue;

        const DObj_s *obj = Com_GetServerDObj(entnum);
        const XModel *dobjModel = obj && DObjGetNumModels(obj) ? DObjGetModel(obj, 0) : nullptr;
        const uint32_t packedTeam = static_cast<uint32_t>(ent->s.lerp.u.vehicle.teamAndOwnerIndex);
        const char *modelName = ent->model ? SL_ConvertToString(G_ModelName(ent->model)) : "<none>";
        ++vehicleCount;
        Com_Printf(CON_CHANNEL_SERVER,
            "JSG campaign vehicle ent=%d target='%s' classname='%s' eType=%d packedTeam=%u owner=%u scriptTeam=%d moveState=%d info=%d speed=%.1f targetEnt=%d origin=(%.1f %.1f %.1f) model='%s' dobj=%d dobjModel='%s' models=%u bones=%u tree=%d snapshotModel=%u flags=0x%x solid=0x%x linked=%d clusters=%d.\n",
            entnum, targetname,
            ent->classname ? SL_ConvertToString(ent->classname) : "<none>",
            ent->s.eType, packedTeam & 3u, packedTeam >> 2,
            ent->scr_vehicle->team, ent->scr_vehicle->moveState, ent->scr_vehicle->infoIdx,
            ent->scr_vehicle->speed, ent->scr_vehicle->targetEnt,
            ent->r.currentOrigin[0], ent->r.currentOrigin[1], ent->r.currentOrigin[2], modelName,
            obj != nullptr, dobjModel && dobjModel->name ? dobjModel->name : "<none>",
            obj ? DObjGetNumModels(obj) : 0, obj ? DObjNumBones(obj) : 0,
            obj && DObjGetTree(obj) ? 1 : 0, ent->s.un2.hintString,
            ent->s.lerp.eFlags, ent->s.solid, ent->r.linked ? 1 : 0,
            SV_SvEntityForGentity(const_cast<gentity_s *>(ent))->numClusters);
    }
    Com_Printf(CON_CHANNEL_SERVER, "JSG campaign vehicle dump end: vehicles=%u.\n", vehicleCount);
}

static void __cdecl G_TestIW3CampaignVehicleFire_f()
{
    if (!Dvar_GetInt("developer") || !Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname")))
    {
        Com_Printf(CON_CHANNEL_SERVER,
            "jsg_campaign_vehicle_fire_test requires developer 1 and a CoD4 campaign map.\n");
        return;
    }
    if (Cmd_Argc() != 2 && Cmd_Argc() != 3)
    {
        Com_Printf(CON_CHANNEL_SERVER,
            "Usage: jsg_campaign_vehicle_fire_test <vehicle_targetname> [target_entity_number|spawn_native_target]\n");
        return;
    }
    if (!Scr_IsSystemActive())
    {
        Com_Printf(CON_CHANNEL_SERVER, "Campaign vehicle fire test unavailable: script VM is inactive.\n");
        return;
    }

    const char *wantedName = Cmd_Argv(1);
    for (int entnum = 0; entnum < level.num_entities; ++entnum)
    {
        gentity_s *vehicle = &level.gentities[entnum];
        if (!vehicle->r.inuse || !vehicle->scr_vehicle || !vehicle->targetname
            || I_stricmp(SL_ConvertToString(vehicle->targetname), wantedName))
            continue;
        if (vehicle->health <= 0 || !vehicle->s.weapon)
        {
            Com_Printf(CON_CHANNEL_SERVER,
                "Campaign vehicle fire test refused: target '%s' has health=%d weapon=%u.\n",
                wantedName, vehicle->health, vehicle->s.weapon);
            return;
        }
        WeaponDef *weapon = BG_GetWeaponDef(vehicle->s.weapon);
        if (!weapon || !weapon->szInternalName
            || !I_stricmp(weapon->szInternalName, "m1a1_turret_blank"))
        {
            Com_Printf(CON_CHANNEL_SERVER,
                "Campaign vehicle fire test refused: target '%s' does not have an active weapon.\n",
                wantedName);
            return;
        }

        if (Cmd_Argc() == 3)
        {
            const char *targetArg = Cmd_Argv(2);
            gentity_s *target = nullptr;
            int targetEntityNum = -1;
            if (!I_stricmp(targetArg, "spawn_native_target"))
            {
                gentity_s *testTurret = nullptr;
                for (int candidateNum = 0; candidateNum < level.num_entities; ++candidateNum)
                {
                    gentity_s *candidate = &level.gentities[candidateNum];
                    if (!candidate->r.inuse || !candidate->pTurretInfo || candidate->team != TEAM_ALLIES
                        || (candidate->pTurretInfo->flags & TURRET_AUTO) == 0 || !candidate->s.weapon)
                        continue;
                    WeaponDef *candidateWeapon = BG_GetWeaponDef(candidate->s.weapon);
                    if (candidateWeapon && candidateWeapon->szInternalName
                        && !I_stricmp(candidateWeapon->szInternalName, "m1a1_coaxial_mg"))
                    {
                        testTurret = candidate;
                        break;
                    }
                }
                float muzzle[3];
                if (!testTurret || !G_DObjGetWorldTagPos(testTurret, scr_const.tag_flash, muzzle))
                {
                    Com_Printf(CON_CHANNEL_SERVER,
                        "Campaign vehicle fire test refused: no live allied M1A1 coaxial test anchor is available.\n");
                    return;
                }

                float forward[3];
                AngleVectors(testTurret->r.currentAngles, forward, nullptr, nullptr);
                gentity_s *testTarget = G_Spawn();
                if (!testTarget)
                {
                    Com_Printf(CON_CHANNEL_SERVER,
                        "Campaign vehicle fire test refused: no free entity for its native target.\n");
                    return;
                }
                const uint32_t testClassname = SL_GetString("actor_enemy_arab_AR_ak47", 0);
                Scr_SetString(&testTarget->classname, testClassname);
                SL_RemoveRefToString(testClassname);
                testTarget->spawnflags = 0;
                float spawnOrigin[3] = {
                    muzzle[0] + forward[0] * 600.0f,
                    muzzle[1] + forward[1] * 600.0f,
                    testTurret->r.currentOrigin[2]
                };
                G_SetOrigin(testTarget, spawnOrigin);
                Vec3Copy(testTurret->r.currentAngles, testTarget->r.currentAngles);
                G_SetAngle(testTarget, testTarget->r.currentAngles);
                if (!SP_actor(testTarget, nullptr) || !testTarget->actor || !testTarget->sentient)
                {
                    Com_Printf(CON_CHANNEL_SERVER,
                        "Campaign vehicle fire test refused: native target actor initialization failed.\n");
                    return;
                }
                Actor_FinishSpawning(testTarget->actor);
                Actor_UpdateSight(testTarget->actor);
                Actor_UpdateThreat(testTarget->actor);
                Actor_InitAnimScript(testTarget->actor);
                testTarget->maxHealth = 2000000000;
                testTarget->health = 2000000000;
                target = testTarget;
                targetEntityNum = target->s.number;
                Com_Printf(CON_CHANNEL_SERVER,
                    "Campaign vehicle fire test spawned native target entity=%d team=%d hp=%d origin=[%.1f %.1f %.1f].\n",
                    targetEntityNum, target->sentient->eTeam, target->health,
                    target->r.currentOrigin[0], target->r.currentOrigin[1], target->r.currentOrigin[2]);
            }
            else
                targetEntityNum = atoi(targetArg);

            if (targetEntityNum < 0 || targetEntityNum >= level.num_entities)
            {
                Com_Printf(CON_CHANNEL_SERVER,
                    "Campaign vehicle fire test refused: target entity %d is outside the live entity range.\n",
                    targetEntityNum);
                return;
            }

            if (!target)
                target = &level.gentities[targetEntityNum];
            if (!target->r.inuse || !target->sentient || target->health <= 0
                || target->sentient->eTeam != Sentient_EnemyTeam(vehicle->scr_vehicle->team))
            {
                Com_Printf(CON_CHANNEL_SERVER,
                    "Campaign vehicle fire test refused: entity %d is not a living opposing sentient.\n",
                    targetEntityNum);
                return;
            }

            float targetEye[3];
            Sentient_GetEyePosition(target->sentient, targetEye);
            vehicle->scr_vehicle->hasTarget = 1;
            vehicle->scr_vehicle->targetEnt = target->s.number;
            Vec3Sub(targetEye, target->r.currentOrigin, vehicle->scr_vehicle->targetOffset);
            Vec3Copy(vec3_origin, vehicle->scr_vehicle->targetOrigin);
            target->flags |= FL_VEHICLE_TARGET;

            // Run the same per-frame campaign vehicle aim routine to convergence
            // against this live target, then let the retail turret_fire listener
            // invoke fireWeapon and the native projectile/hitscan implementation.
            for (int aimStep = 0; aimStep < 24; ++aimStep)
                VEH_UpdateAim(vehicle);
            G_DObjUpdate(vehicle);
            if (vehicle->scr_vehicle->turret.turretState != VEH_TURRET_STOPPED
                || vehicle->scr_vehicle->turretHitNum != 0)
            {
                Com_Printf(CON_CHANNEL_SERVER,
                    "Campaign vehicle fire test refused: target %d did not settle on a clear turret line (state=%d hit=%d).\n",
                    targetEntityNum, vehicle->scr_vehicle->turret.turretState,
                    vehicle->scr_vehicle->turretHitNum);
                return;
            }
            Com_Printf(CON_CHANNEL_SERVER,
                "Campaign vehicle fire test aimed entity=%u at target=%d class='%s' targetEye=[%.1f %.1f %.1f] gunPitch=%.2f gunYaw=%.2f.\n",
                vehicle->s.number, targetEntityNum,
                target->classname ? SL_ConvertToString(target->classname) : "<unnamed>",
                targetEye[0], targetEye[1], targetEye[2], vehicle->s.lerp.u.vehicle.gunPitch,
                vehicle->s.lerp.u.vehicle.gunYaw);
        }

        Com_Printf(CON_CHANNEL_SERVER,
            "Campaign vehicle fire test: requesting the retail turret_fire notification on entity=%u target='%s' weapon='%s'.\n",
            vehicle->s.number, wantedName,
            weapon->szInternalName ? weapon->szInternalName : "<unnamed>");
        Scr_Notify(vehicle, scr_const.turret_fire, 0);
        return;
    }
    Com_Printf(CON_CHANNEL_SERVER, "Campaign vehicle fire test: no live vehicle named '%s'.\n", wantedName);
}

static void __cdecl G_DumpT4Actors_f()
{
    if (!G_SessionUsesActorRuntime())
    {
        Com_Printf(CON_CHANNEL_SERVER, "JSG actor dump unavailable: this map has no actor runtime capability.\n");
        return;
    }

    unsigned actorCount = 0;
    unsigned corpseCount = 0;
    unsigned spawnerCount = 0;
    Com_Printf(CON_CHANNEL_SERVER, "JSG actor dump begin: map '%s', entities %d.\n",
        Dvar_GetString("mapname"), level.num_entities);

    for (int entnum = 0; entnum < level.num_entities; ++entnum)
    {
        gentity_s *ent = &level.gentities[entnum];
        if (!ent->r.inuse)
            continue;

        if (ent->s.eType == ET_T4_ACTOR_SPAWNER)
        {
            ++spawnerCount;
            Com_Printf(CON_CHANNEL_SERVER,
                "JSG actor spawner ent=%d class='%s' target='%s' origin=(%.1f %.1f %.1f) flags=0x%x linked=%d.\n",
                entnum, ent->classname ? SL_ConvertToString(ent->classname) : "<unnamed>",
                ent->targetname ? SL_ConvertToString(ent->targetname) : "<none>",
                ent->r.currentOrigin[0], ent->r.currentOrigin[1], ent->r.currentOrigin[2],
                ent->spawnflags, ent->r.linked ? 1 : 0);
            continue;
        }

        if (ent->s.eType == ET_T4_ACTOR && ent->actor)
        {
            const DObj_s *obj = Com_GetServerDObj(entnum);
            const XModel *model = obj && DObjGetNumModels(obj) ? DObjGetModel(obj, 0) : nullptr;
            const unsigned int stateLevel = ent->actor->stateLevel;
            const char *classname = ent->classname ? SL_ConvertToString(ent->classname) : "<unnamed>";
            const char *targetname = ent->targetname ? SL_ConvertToString(ent->targetname) : "<none>";
            const int currentState = stateLevel < ARRAY_COUNT(ent->actor->eState)
                ? ent->actor->eState[stateLevel]
                : -1;
            const int subState = stateLevel < ARRAY_COUNT(ent->actor->eSubState)
                ? ent->actor->eSubState[ent->actor->stateLevel]
                : -1;
            unsigned attachmentCount = 0;
            for (int attach = 0; attach < ARRAY_COUNT(ent->attachModelNames); ++attach)
            {
                if (!ent->attachModelNames[attach])
                    break;
                ++attachmentCount;
            }
            ++actorCount;
            Com_Printf(CON_CHANNEL_SERVER,
                "JSG actor ent=%d hp=%d team=%d class='%s' target='%s' state=%d sub=%d level=%u move=%d legsAnim=%d legsTimer=%d legsDuration=%d origin=(%.1f %.1f %.1f) model='%s' dobj=%d models=%u bones=%u tree=%d attachments=%u hide=(%08x %08x %08x %08x) parts=(%08x %08x %08x %08x) snapshotModel=%u flags=0x%x solid=0x%x linked=%d clusters=%d.\n",
                entnum, ent->health, ent->s.lerp.u.actor.team, classname, targetname,
                currentState, subState, stateLevel, ent->actor->moveMode,
                ent->actor->legsAnim, ent->actor->legsTimer, ent->actor->legsAnimDuration,
                ent->r.currentOrigin[0], ent->r.currentOrigin[1], ent->r.currentOrigin[2],
                model && model->name ? model->name : "<none>",
                obj != nullptr, obj ? DObjGetNumModels(obj) : 0, obj ? DObjNumBones(obj) : 0,
                obj && DObjGetTree(obj) != nullptr,
                attachmentCount,
                obj ? obj->hidePartBits[0] : 0, obj ? obj->hidePartBits[1] : 0,
                obj ? obj->hidePartBits[2] : 0, obj ? obj->hidePartBits[3] : 0,
                ent->s.partBits[0], ent->s.partBits[1], ent->s.partBits[2], ent->s.partBits[3],
                ent->s.index.xmodel, ent->s.lerp.eFlags, ent->s.solid, ent->r.linked ? 1 : 0,
                SV_SvEntityForGentity(const_cast<gentity_s *>(ent))->numClusters);
            continue;
        }

        if (ent->s.eType != ET_T4_ACTOR_CORPSE)
            continue;

        ++corpseCount;
        const int corpseIndex = ent->s.lerp.u.actor.corpseNum;
        const bool validCorpseIndex = corpseIndex >= 0 && corpseIndex < ARRAY_COUNT(g_actorCorpseInfo);
        const actorCorpseInfo_t *corpseInfo = validCorpseIndex ? &g_actorCorpseInfo[corpseIndex] : nullptr;
        const DObj_s *obj = Com_GetServerDObj(entnum);
        const XAnimTree_s *dobjTree = obj ? DObjGetTree(obj) : nullptr;
        const XAnimTree_s *poolTree = corpseInfo ? corpseInfo->tree : nullptr;
        const XModel *model = obj && DObjGetNumModels(obj) ? DObjGetModel(obj, 0) : nullptr;
        unsigned attachmentCount = 0;
        for (int attach = 0; attach < ARRAY_COUNT(ent->attachModelNames); ++attach)
        {
            if (!ent->attachModelNames[attach])
                break;
            ++attachmentCount;
        }
        Com_Printf(CON_CHANNEL_SERVER,
            "JSG corpse ent=%d slot=%d slotMatch=%d age=%d origin=(%.1f %.1f %.1f) model='%s' dobj=%d tree=%d poolTree=%d treeMatch=%d models=%d attachments=%u trajectory=%d ground=%d hide=(%08x %08x %08x %08x) parts=(%08x %08x %08x %08x).\n",
            entnum, corpseIndex, corpseInfo && corpseInfo->entnum == entnum,
            corpseInfo ? level.time - corpseInfo->time : -1,
            ent->r.currentOrigin[0], ent->r.currentOrigin[1], ent->r.currentOrigin[2],
            model && model->name ? model->name : "<none>",
            obj != nullptr, dobjTree != nullptr, poolTree != nullptr,
            dobjTree && poolTree && dobjTree == poolTree,
            obj ? DObjGetNumModels(obj) : 0, attachmentCount,
            ent->s.lerp.pos.trType, ent->s.groundEntityNum,
            obj ? obj->hidePartBits[0] : 0, obj ? obj->hidePartBits[1] : 0,
            obj ? obj->hidePartBits[2] : 0, obj ? obj->hidePartBits[3] : 0,
            ent->s.partBits[0], ent->s.partBits[1], ent->s.partBits[2], ent->s.partBits[3]);
    }

    Com_Printf(CON_CHANNEL_SERVER, "JSG actor dump end: live=%u corpses=%u actorSpawners=%u.\n",
        actorCount, corpseCount, spawnerCount);
}

// Exercise only spare pool slots synchronously; no partially initialized actor
// can reach a server frame, and existing mission actors are never reclaimed.
static cmd_function_s s_capacityTestCommand;
static bool s_capacityTestRegistered;
static void __cdecl G_TestActorCapacity_f()
{
    if (!Dvar_GetInt("developer") || !G_SessionUsesActorRuntime() || !level.actors || !level.sentients)
    {
        Com_Printf(CON_CHANNEL_SERVER, "Capacity test requires developer 1 and an active actor map.\n");
        return;
    }
    actor_s *actors[MAX_ACTORS]{};
    sentient_s *sentients[MAX_SENTIENTS]{};
    int actorCount = 0, sentientCount = 0;
    while (actorCount < MAX_ACTORS && (actors[actorCount] = Actor_Alloc()) != nullptr)
        ++actorCount;
    const bool actorExhausted = Actor_Alloc() == nullptr;
    while (sentientCount < MAX_SENTIENTS && (sentients[sentientCount] = Sentient_Alloc()) != nullptr)
        ++sentientCount;
    const bool sentientExhausted = Sentient_Alloc() == nullptr;
    const int lastActor = actorCount ? G_GetActorIndex(actors[actorCount - 1]) : -1;
    const int lastSentient = sentientCount ? int(sentients[sentientCount - 1] - level.sentients) : -1;
    bool awareness = false;
    if (actorCount && lastSentient >= 0)
    {
        actors[actorCount - 1]->sentientInfo[lastSentient].lastKnownPosTime = 123456;
        awareness = actors[actorCount - 1]->sentientInfo[lastSentient].lastKnownPosTime == 123456;
    }
    for (int i = 0; i < actorCount; ++i)
    {
        T4Actor_FreeScriptExtension(actors[i]);
        memset(actors[i], 0, sizeof(*actors[i]));
    }
    for (int i = 0; i < sentientCount; ++i)
        Sentient_Free(sentients[i]);
    actor_s *actorReuse = Actor_Alloc();
    sentient_s *sentientReuse = Sentient_Alloc();
    const bool reused = (!actorCount || actorReuse == actors[0]) && (!sentientCount || sentientReuse == sentients[0]);
    if (actorReuse) { T4Actor_FreeScriptExtension(actorReuse); memset(actorReuse, 0, sizeof(*actorReuse)); }
    if (sentientReuse) Sentient_Free(sentientReuse);
    Com_Printf(CON_CHANNEL_SERVER, "Capacity test: allocated actors=%d last=%d exhausted=%d; sentients=%d last=%d exhausted=%d; awareness=%d reuse=%d actorBytes=%u sentientBytes=%u.\n",
        actorCount, lastActor, actorExhausted, sentientCount, lastSentient, sentientExhausted,
        awareness, reused, sizeof(actor_s), sizeof(sentient_s));
    Com_FlushLogFile(true);
}
static cmd_function_s s_capacityLiveCommand;
static bool s_capacityLiveRegistered;
static EntHandle s_capacityLiveActors[MAX_ACTORS];
static void __cdecl G_TestActorCapacityLive_f()
{
    if (!Dvar_GetInt("developer") || !Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname")) || !level.gentities[0].client)
        return;
    const char *action = Cmd_Argc() > 1 ? Cmd_Argv(1) : "inspect";
    const unsigned short marker = static_cast<unsigned short>(SL_GetString("jsg_capacity_test_actor", 0));
    int count = 0, highest = -1, models = 0, trees = 0, threads = 0;
    if (!I_stricmp(action, "spawn"))
    {
        const int requested = Cmd_Argc() > 2 ? atoi(Cmd_Argv(2)) : 1;
        const int limit = requested < 0 ? 0 : (requested > MAX_ACTORS ? MAX_ACTORS : requested);
        const gentity_s *player = &level.gentities[0];
        for (int i = 0; i < limit; ++i)
        {
            actor_s *probe = Actor_Alloc();
            if (!probe) break;
            // Return the probe slot immediately; SP_actor must own its allocation.
            T4Actor_FreeScriptExtension(probe);
            memset(probe, 0, sizeof(*probe));
            gentity_s *ent = G_Spawn();
            const unsigned short cls = static_cast<unsigned short>(SL_GetString("actor_enemy_arab_AR_ak47", 0));
            Scr_SetString(&ent->classname, cls);
            SL_RemoveRefToString(cls);
            Scr_SetString(&ent->targetname, marker);
            float pos[3] = { player->r.currentOrigin[0] - 200.0f - float(i % 10) * 55.0f,
                             player->r.currentOrigin[1] + float(i / 10) * 55.0f, player->r.currentOrigin[2] };
            G_SetOrigin(ent, pos);
            if (!SP_actor(ent, nullptr) || !ent->actor || !ent->sentient) break;
            ent->spawnflags |= 4; // Keep bounded test actors from native reclamation.
            const int actorIndex = G_GetActorIndex(ent->actor);
            if (actorIndex == 32 || actorIndex == 64 || actorIndex == 96 || actorIndex == 127)
            {
                const float flatAngles[3] = { 0.0f, player->client->ps.viewangles[1], 0.0f };
                float forward[3], right[3];
                AngleVectors(flatAngles, forward, right, nullptr);
                const float lateral = actorIndex == 32 ? -96.0f : actorIndex == 64 ? -32.0f
                    : actorIndex == 96 ? 32.0f : 96.0f;
                pos[0] = player->r.currentOrigin[0] + forward[0] * 180.0f + right[0] * lateral;
                pos[1] = player->r.currentOrigin[1] + forward[1] * 180.0f + right[1] * lateral;
                pos[2] = player->r.currentOrigin[2];
                G_SetOrigin(ent, pos);
            }
            Actor_FinishSpawning(ent->actor);
            Actor_InitAnimScript(ent->actor);
            ent->spawnflags |= 4;
            ent->takedamage = 0; // Keep the bounded actors alive long enough for client snapshot inspection.
            const bool hasModel = ent->model && Com_GetServerDObj(ent->s.number);
            const bool hasTree = ent->pAnimTree != nullptr;
            models += hasModel;
            trees += hasTree;
            threads += ent->actor->eState[0] > AIS_INVALID && ent->actor->eState[0] < AIS_COUNT;
            if (actorIndex == 32 || actorIndex == 64 || actorIndex == 96 || actorIndex == 127)
                Com_Printf(CON_CHANNEL_SERVER, "Capacity live actor: index=%d entity=%d stateIndex=%d state=%d scriptState=%s model=%d tree=%d treeInfo=%d activeAnim=%d.\n",
                    actorIndex, ent->s.number, ent->s.lerp.u.actor.actorNum, ent->actor->eState[0],
                    ent->actor->scriptState ? SL_ConvertToString(ent->actor->scriptState, SCRIPTINSTANCE_SERVER) : "<none>",
                    hasModel, hasTree, ent->pAnimTree ? ent->pAnimTree->info_usage : 0,
                    ent->actor->AnimScriptHandle != 0 || ent->actor->pAnimScriptFunc != nullptr);
            for (int slot = 0; slot < MAX_ACTORS; ++slot)
                if (!s_capacityLiveActors[slot].isDefined()) { s_capacityLiveActors[slot].setEnt(ent); break; }
            ++count;
            highest = actorIndex;
        }
        Com_Printf(CON_CHANNEL_SERVER, "Capacity live spawn: created=%d highestActor=%d models=%d trees=%d initializedStates=%d.\n",
            count, highest, models, trees, threads);
    }
    else
    {
        for (int i = 0; i < MAX_ACTORS; ++i)
        {
            if (!s_capacityLiveActors[i].isDefined()) continue;
            gentity_s *ent = s_capacityLiveActors[i].ent();
            if (!ent->r.inuse || !ent->actor) continue;
            ++count;
            const int index = G_GetActorIndex(ent->actor);
            if (index > highest) highest = index;
            if (index == 32 || index == 64 || index == 96 || index == 127)
                Com_Printf(CON_CHANNEL_SERVER, "Capacity live actor: index=%d entity=%d stateIndex=%d state=%d scriptState=%s model=%d tree=%d treeInfo=%d activeAnim=%d.\n",
                    index, ent->s.number, ent->s.lerp.u.actor.actorNum, ent->actor->eState[0],
                    ent->actor->scriptState ? SL_ConvertToString(ent->actor->scriptState, SCRIPTINSTANCE_SERVER) : "<none>",
                    ent->model != 0, ent->pAnimTree != nullptr, ent->pAnimTree ? ent->pAnimTree->info_usage : 0,
                    ent->actor->AnimScriptHandle != 0 || ent->actor->pAnimScriptFunc != nullptr);
            if (ent->model && Com_GetServerDObj(ent->s.number)) ++models;
            if (ent->pAnimTree) ++trees;
            if (ent->actor->AnimScriptHandle) ++threads;
            if (!I_stricmp(action, "cleanup")) { s_capacityLiveActors[i].setEnt(nullptr); G_FreeEntity(ent); }
        }
        Com_Printf(CON_CHANNEL_SERVER, "Capacity live %s: actors=%d highestActor=%d models=%d trees=%d animThreads=%d.\n", action, count, highest, models, trees, threads);
    }
    SL_RemoveRefToString(marker);
    Com_FlushLogFile(true);
}
// Developer-only support for validating native campaign turret targeting and
// damage against a native enemy actor without advancing map scripts.
static void __cdecl G_CampaignActorSpawnerTest_f()
{
    if (!Dvar_GetInt("developer") || !Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname"))
        || !G_SessionUsesActorRuntime())
    {
        Com_Printf(CON_CHANNEL_SERVER,
            "JSG campaign actor spawner test requires developer 1 on a campaign actor map.\n");
        return;
    }

    if (Cmd_Argc() == 3 && (!I_stricmp(Cmd_Argv(1), "checked") || !I_stricmp(Cmd_Argv(1), "cancel")))
    {
        const int number = atoi(Cmd_Argv(2));
        if (number < level.maxclients || number >= level.num_entities
            || !CampaignSpawnIsSource(&g_entities[number]))
            return;
        const int handler = !I_stricmp(Cmd_Argv(1), "checked")
            ? g_campaignCheckedSpawnerTestHandle : g_campaignCancelSpawnerTestHandle;
        if (handler)
            Scr_FreeThread(Scr_ExecEntThread(&g_entities[number], handler, 0));
        return;
    }

    const bool spawnActor = Cmd_Argc() == 3 && !I_stricmp(Cmd_Argv(1), "spawn");
    const bool spawnNativeTarget = Cmd_Argc() == 2
        && !I_stricmp(Cmd_Argv(1), "spawn_native_target");
    if (Cmd_Argc() != 1 && !spawnActor && !spawnNativeTarget)
    {
        Com_Printf(CON_CHANNEL_SERVER,
            "Usage: jsg_campaign_actor_spawner_test [spawn <authored_enemy_spawner_targetname>|spawn_native_target]\n");
        return;
    }

    if (!spawnActor && !spawnNativeTarget)
    {
        unsigned listed = 0;
        Com_Printf(CON_CHANNEL_SERVER, "JSG authored campaign enemy spawners begin.\n");
        for (int entnum = 0; entnum < level.num_entities && listed < 64; ++entnum)
        {
            const gentity_s *spawner = &level.gentities[entnum];
            if (!spawner->r.inuse || spawner->s.eType != ET_T4_ACTOR_SPAWNER || !spawner->classname)
                continue;

            const char *classname = SL_ConvertToString(spawner->classname);
            if (I_strnicmp(classname, "actor_enemy_", 12))
                continue;

            const char *targetname = spawner->targetname
                ? SL_ConvertToString(spawner->targetname) : "<none>";
            ++listed;
            Com_Printf(CON_CHANNEL_SERVER,
                "JSG authored enemy spawner ent=%d target='%s' class='%s' count=%d flags=0x%08x origin=[%.1f %.1f %.1f].\n",
                entnum, targetname, classname, spawner->count, spawner->spawnflags,
                spawner->r.currentOrigin[0], spawner->r.currentOrigin[1], spawner->r.currentOrigin[2]);
        }
        Com_Printf(CON_CHANNEL_SERVER, "JSG authored campaign enemy spawners end: listed=%u.\n", listed);
        return;
    }

    if (spawnNativeTarget)
    {
        gentity_s *turret = nullptr;
        for (int entnum = 0; entnum < level.num_entities; ++entnum)
        {
            gentity_s *candidate = &level.gentities[entnum];
            if (!candidate->r.inuse || !candidate->pTurretInfo || candidate->team != TEAM_ALLIES
                || (candidate->pTurretInfo->flags & TURRET_AUTO) == 0 || !candidate->s.weapon)
                continue;
            WeaponDef *weapon = BG_GetWeaponDef(candidate->s.weapon);
            if (weapon && weapon->szInternalName
                && !I_stricmp(weapon->szInternalName, "m1a1_coaxial_mg"))
            {
                turret = candidate;
                break;
            }
        }
        if (!turret)
        {
            Com_Printf(CON_CHANNEL_SERVER,
                "JSG campaign turret test target refused: no allied autonomous M1A1 coaxial turret is active.\n");
            return;
        }

        float muzzle[3];
        if (!G_DObjGetWorldTagPos(turret, scr_const.tag_flash, muzzle))
        {
            Com_Printf(CON_CHANNEL_SERVER,
                "JSG campaign turret test target refused: coaxial turret muzzle tag is unavailable.\n");
            return;
        }

        float turretForward[3];
        float turretRight[3];
        float turretUp[3];
        AngleVectors(turret->r.currentAngles, turretForward, turretRight, turretUp);
        gentity_s *testTarget = G_Spawn();
        if (!testTarget)
        {
            Com_Printf(CON_CHANNEL_SERVER, "JSG campaign turret test target refused: no free entity.\n");
            return;
        }

        const uint32_t testClassname = SL_GetString("actor_enemy_arab_AR_ak47", 0);
        Scr_SetString(&testTarget->classname, testClassname);
        SL_RemoveRefToString(testClassname);
        testTarget->spawnflags = 0;
        float spawnOrigin[3] = {
            muzzle[0] + turretForward[0] * 600.0f,
            muzzle[1] + turretForward[1] * 600.0f,
            turret->r.currentOrigin[2]
        };
        G_SetOrigin(testTarget, spawnOrigin);
        Vec3Copy(turret->r.currentAngles, testTarget->r.currentAngles);
        G_SetAngle(testTarget, testTarget->r.currentAngles);
        if (!SP_actor(testTarget, nullptr) || !testTarget->actor || !testTarget->sentient)
        {
            Com_Printf(CON_CHANNEL_SERVER,
                "JSG campaign turret test target failed to initialize the native enemy actor.\n");
            return;
        }

        Actor_FinishSpawning(testTarget->actor);
        Actor_UpdateSight(testTarget->actor);
        Actor_UpdateThreat(testTarget->actor);
        Actor_InitAnimScript(testTarget->actor);
        testTarget->maxHealth = 100000000;
        testTarget->health = 100000000;
        Sentient_GetEyePosition(testTarget->sentient, spawnOrigin);

        int hitEntity = ENTITYNUM_NONE;
        SV_SightTrace(&hitEntity, muzzle, vec3_origin, vec3_origin, spawnOrigin,
            turret->s.number, testTarget->s.number, 8394755);
        Com_Printf(CON_CHANNEL_SERVER,
            "JSG campaign native turret test target spawned: entity=%d team=%d hp=%d class='%s' at=[%.1f %.1f %.1f] eye=[%.1f %.1f %.1f] turret=%d baseYaw=%.2f sightHit=%d.\n",
            testTarget->s.number, testTarget->sentient->eTeam, testTarget->health,
            testTarget->classname ? SL_ConvertToString(testTarget->classname) : "<unnamed>",
            testTarget->r.currentOrigin[0], testTarget->r.currentOrigin[1], testTarget->r.currentOrigin[2],
            spawnOrigin[0], spawnOrigin[1], spawnOrigin[2], turret->s.number,
            turret->r.currentAngles[1], hitEntity);
        return;
    }

    const char *wantedTargetname = Cmd_Argv(2);
    for (int entnum = 0; entnum < level.num_entities; ++entnum)
    {
        gentity_s *spawner = &level.gentities[entnum];
        if (!spawner->r.inuse || spawner->s.eType != ET_T4_ACTOR_SPAWNER
            || !spawner->classname || !spawner->targetname)
            continue;

        const char *classname = SL_ConvertToString(spawner->classname);
        if (I_strnicmp(classname, "actor_enemy_", 12)
            || I_stricmp(SL_ConvertToString(spawner->targetname), wantedTargetname))
            continue;
        if (spawner->count <= 0)
        {
            Com_Printf(CON_CHANNEL_SERVER,
                "JSG campaign actor spawn refused: authored enemy spawner '%s' has count=%d.\n",
                wantedTargetname, spawner->count);
            return;
        }

        gentity_s *actor = SpawnActor(spawner, 0, FORCE_SPAWN, 1);
        if (!actor || !actor->actor || !actor->sentient)
        {
            Com_Printf(CON_CHANNEL_SERVER,
                "JSG campaign actor spawn failed: authored enemy spawner '%s'.\n", wantedTargetname);
            return;
        }
        Com_Printf(CON_CHANNEL_SERVER,
            "JSG campaign actor test target spawned: entity=%u class='%s' team=%d hp=%d origin=[%.1f %.1f %.1f] from spawner='%s'.\n",
            actor->s.number,
            actor->classname ? SL_ConvertToString(actor->classname) : "<unnamed>",
            actor->sentient->eTeam, actor->health,
            actor->r.currentOrigin[0], actor->r.currentOrigin[1], actor->r.currentOrigin[2],
            wantedTargetname);
        return;
    }

    Com_Printf(CON_CHANNEL_SERVER,
        "JSG campaign actor spawn failed: no authored enemy spawner named '%s'.\n", wantedTargetname);
}

// Test setup only: put the live client near the nearest living opposing human
// actor. The actor remains autonomous; normal threat selection, combat scripts,
// animation notetracks, and the native melee trace still decide the outcome.
static void __cdecl G_TestPlayerNearNearestEnemyActor_f()
{
    const dvar_s *meleeDiagnostics = Dvar_FindVar("iw3_campaignMeleeDiagnostics");
    if (!Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname"))
        || !meleeDiagnostics || !meleeDiagnostics->current.enabled)
    {
        Com_Printf(CON_CHANNEL_AI,
            "JSG melee test positioning is available only in a CoD4 campaign test session with iw3_campaignMeleeDiagnostics enabled.\n");
        return;
    }

    gentity_s *player = nullptr;
    for (int i = 0; i < level.numConnectedClients; ++i)
    {
        const int clientNum = level.sortedClients[i];
        if (clientNum >= 0 && clientNum < level.num_entities
            && level.gentities[clientNum].r.inuse && level.gentities[clientNum].client
            && level.gentities[clientNum].sentient)
        {
            player = &level.gentities[clientNum];
            break;
        }
    }
    if (!player)
    {
        Com_Printf(CON_CHANNEL_AI, "JSG melee test positioning found no connected sentient player.\n");
        return;
    }

    actor_s *targetActor = nullptr;
    float closestDistanceSq = FLT_MAX;
    for (int i = 0; i < level.num_entities; ++i)
    {
        gentity_s *candidate = &level.gentities[i];
        if (!candidate->r.inuse || !candidate->actor || !candidate->sentient
            || candidate->health <= 0 || !candidate->actor->Physics.bIsAlive
            || candidate->sentient->eTeam == player->sentient->eTeam)
            continue;

        const float distanceSq = Vec3DistanceSq(player->r.currentOrigin, candidate->r.currentOrigin);
        if (distanceSq < closestDistanceSq)
        {
            closestDistanceSq = distanceSq;
            targetActor = candidate->actor;
        }
    }
    if (!targetActor || !targetActor->ent)
    {
        Com_Printf(CON_CHANNEL_AI, "JSG melee test positioning found no living opposing human actor.\n");
        return;
    }

    float forward[3];
    YawVectors(targetActor->ent->r.currentAngles[1], forward, nullptr);
    float playerOrigin[3] = {
        targetActor->ent->r.currentOrigin[0] + forward[0] * 56.0f,
        targetActor->ent->r.currentOrigin[1] + forward[1] * 56.0f,
        targetActor->ent->r.currentOrigin[2]
    };
    float playerAngles[3] = { 0.0f, AngleNormalize360(targetActor->ent->r.currentAngles[1] + 180.0f), 0.0f };
    TeleportPlayer(player, playerOrigin, playerAngles);

    char record[768];
    Com_sprintf(record, sizeof(record),
        "JSG melee test positioned player %d at [%.1f %.1f %.1f] near live opposing actor %d team %d at [%.1f %.1f %.1f], distance %.1f.\n",
        player->s.number, playerOrigin[0], playerOrigin[1], playerOrigin[2],
        targetActor->ent->s.number, targetActor->sentient->eTeam,
        targetActor->ent->r.currentOrigin[0], targetActor->ent->r.currentOrigin[1],
        targetActor->ent->r.currentOrigin[2], sqrtf(closestDistanceSq));
    IW3Campaign_WriteMeleeDiagnostic(record);
}

#endif

#if defined(KISAK_UNIFIED_T5_PROVIDER) && defined(KISAK_UNIFIED_RUNTIME)
#include "jsg_local_actor.h"
bool g_jsgLocalActorConnecting=false;
bool g_jsgLocalActorSlots[MAX_CLIENTS]{};
static cmd_function_s s_jsgControllerCommand{};
static cmd_function_s s_jsgCharacterCommand{};
static cmd_function_s s_jsgActorAddCommand{},s_jsgActorMoveCommand{},s_jsgActorRemoveCommand{};
static void __cdecl G_JsgActorAdd_f()
{
    if(!Dvar_GetInt("developer") || !UnifiedRuntime_IsLocalDevelopmentSession() || Cmd_Argc()!=1 ||
       level.maxclients!=2 || !svs.clients || svs.clients[0].header.state!=CS_ACTIVE ||
       svs.clients[1].header.state!=CS_FREE || !g_entities[0].client) return;
    const auto &host=g_entities[0].client->ps;
    float forward[3],right[3];
    AngleVectors(host.viewangles,forward,right,nullptr);
    const float mins[3]={-15,-15,0},maxs[3]={15,15,70};
    float origin[3]{},angles[3]={0,host.viewangles[1]+180,0};
    bool found=false;
    for(int attempt=0;attempt<4 && !found;++attempt)
    {
        const float f=attempt==0?110.f:attempt==1?0.f:attempt==2?0.f:-110.f;
        const float r=attempt==1?110.f:attempt==2?-110.f:0.f;
        float start[3]={host.origin[0]+forward[0]*f+right[0]*r,
                        host.origin[1]+forward[1]*f+right[1]*r,host.origin[2]+32};
        float end[3]={start[0],start[1],host.origin[2]-128};
        trace_t trace{};
        G_TraceCapsule(&trace,start,mins,maxs,end,1,MASK_PLAYERSOLID);
        if(trace.startsolid || trace.allsolid || trace.fraction>=1 || trace.normal[2]<0.7f) continue;
        for(int i=0;i<3;++i) origin[i]=start[i]+trace.fraction*(end[i]-start[i]);
        origin[2]+=0.125f; found=true;
    }
    if(!found) { Com_PrintWarning(CON_CHANNEL_SERVER,"No clear local test actor spawn.\n"); return; }
    g_jsgLocalActorConnecting=true;
    gentity_s *ent=SV_AddTestClient();
    g_jsgLocalActorConnecting=false;
    if(!ent || !ent->client) { Com_PrintWarning(CON_CHANNEL_SERVER,"Local test client creation failed.\n"); return; }
    auto &client=*ent->client;
    client.sess.connected=CON_CONNECTED;
    client.sess.sessionState=SESS_STATE_PLAYING;
    client.sess.cs.team=TEAM_ALLIES;
    client.sess.maxHealth=host.stats[STAT_MAX_HEALTH]>0?host.stats[STAT_MAX_HEALTH]:100;
    ClientSpawn(ent,origin,angles);
    ent->maxHealth=ent->health=client.sess.maxHealth;
    client.ps.stats[STAT_MAX_HEALTH]=client.ps.stats[STAT_HEALTH]=client.sess.maxHealth;
    ent->r.svFlags &= ~1u;
    ent->takedamage=1;
    ent->handler=ENT_HANDLER_CLIENT;
    client.ps.jsgController=JSG_CONTROLLER_T5;
    client.ps.jsgCharacter=JSG_CHARACTER_T5;
    SV_LinkEntity(ent);
    BG_PlayerStateToEntityState(&client.ps,&ent->s,1,1u);
    SV_BotSetUsercmdMovement(ent->s.number,0,0);
    Com_Printf(CON_CHANNEL_SERVER,"JSG local test actor %d spawned with T5 controller and character.\n",ent->s.number);
}
static void __cdecl G_JsgActorMove_f()
{
    if(!Dvar_GetInt("developer") || !UnifiedRuntime_IsLocalDevelopmentSession() || (Cmd_Argc()!=3 && Cmd_Argc()!=4) ||
       !svs.clients || level.maxclients!=2 || !svs.clients[1].bIsTestClient) return;
    SV_BotSetUsercmdMovement(1,atoi(Cmd_Argv(1)),atoi(Cmd_Argv(2)));
    SV_BotSetUsercmdButton(1,BUTTON_CROUCH,Cmd_Argc()==4 && atoi(Cmd_Argv(3))!=0);
}
static void __cdecl G_JsgActorRemove_f()
{
    if(!Dvar_GetInt("developer") || !UnifiedRuntime_IsLocalDevelopmentSession() ||
       !svs.clients || level.maxclients!=2 || !svs.clients[1].bIsTestClient) return;
    SV_DropClient(&svs.clients[1],"EXE_DISCONNECTED",false);
}
static void __cdecl G_JsgCharacter_f()
{
    if(!Dvar_GetInt("developer") || !UnifiedRuntime_IsLocalDevelopmentSession() || Cmd_Argc()!=3) return;
    const int client=atoi(Cmd_Argv(1));
    if(client<0 || client>=level.maxclients || !g_entities[client].r.inuse || !g_entities[client].client) return;
    const char *name=Cmd_Argv(2);
    if(strcmp(name,"iw3") && strcmp(name,"t5")) return;
    g_entities[client].client->ps.jsgCharacter=strcmp(name,"t5")==0?JSG_CHARACTER_T5:JSG_CHARACTER_IW3;
    Com_Printf(CON_CHANNEL_SERVER,"JSG client %d character=%s.\n",client,name);
}
static void __cdecl G_JsgController_f()
{
    if(!Dvar_GetInt("developer") || !UnifiedRuntime_IsLocalDevelopmentSession()) return;
    if(Cmd_Argc()!=3)
    {
        Com_Printf(CON_CHANNEL_SERVER,"Usage: jsg_controller <client> <iw3|t5>\n");
        return;
    }
    const int client=atoi(Cmd_Argv(1));
    if(client<0 || client>=level.maxclients || !g_entities[client].r.inuse || !g_entities[client].client) return;
    const char *name=Cmd_Argv(2);
    if(strcmp(name,"iw3") && strcmp(name,"t5")) return;
    auto &ps=g_entities[client].client->ps;
    ps.jsgController=strcmp(name,"t5")==0?JSG_CONTROLLER_T5:JSG_CONTROLLER_IW3;
    Com_Printf(CON_CHANNEL_SERVER,"JSG client %d controller=%s at commandTime=%d.\n",client,name,ps.commandTime);
}
#endif

void __cdecl G_InitGame(int32_t levelTime, int32_t randomSeed, int32_t restart, int32_t savepersist)
{
#if defined(KISAK_UNIFIED_T5_PROVIDER) && defined(KISAK_UNIFIED_RUNTIME)
    static bool registered=false;
    if(!registered)
    {
        Cmd_AddCommandInternal("jsg_controller",G_JsgController_f,&s_jsgControllerCommand);
        Cmd_AddCommandInternal("jsg_character",G_JsgCharacter_f,&s_jsgCharacterCommand);
        Cmd_AddCommandInternal("jsg_actor_add",G_JsgActorAdd_f,&s_jsgActorAddCommand);
        Cmd_AddCommandInternal("jsg_actor_move",G_JsgActorMove_f,&s_jsgActorMoveCommand);
        Cmd_AddCommandInternal("jsg_actor_remove",G_JsgActorRemove_f,&s_jsgActorRemoveCommand);
        registered=true;
    }
#endif
    com_parse_mark_t *v4; // edx
    char serverinfo[1028]; // [esp+4h] [ebp-810h] BYREF
    int32_t file; // [esp+408h] [ebp-40Ch]
    char buffer[1024]; // [esp+40Ch] [ebp-408h] BYREF
    int32_t i; // [esp+810h] [ebp-4h]

    if (!Sys_IsMainThread())
        MyAssertHandler(".\\game_mp\\g_main_mp.cpp", 992, 0, "%s", "Sys_IsMainThread()");
    // Bot Warfare test clients can survive a multiplayer game initialization in
    // svs.clients without being restored to the new level.players list. The fill
    // controller then mistakes them for missing bots and adds duplicates. Retire
    // them while the old game level is still live; the server timeout path releases
    // their zombie slots for the fresh roster. Campaign companions use a separate
    // lifecycle and must remain connected across campaign map initialization.
    if (!DB_IsIW3CampaignSession())
    {
        const int maxClients = sv_maxclients ? sv_maxclients->current.integer : 0;
        for (int clientNum = 0; clientNum < maxClients; ++clientNum)
        {
            client_t *client = &svs.clients[clientNum];
            if (client->bIsTestClient && client->header.state >= CS_CONNECTED)
                SV_DropClient(client, "EXE_DISCONNECTED", false);
        }
    }
    Com_Printf(CON_CHANNEL_SERVER, "------- Game Initialization -------\n");
    Com_Printf(CON_CHANNEL_SERVER, "gamename: %s\n", "KisakCoD4");
    Com_Printf(CON_CHANNEL_SERVER, "gamedate: %s\n", __DATE__);
    Swap_Init();
    EntHandle::Init();
    memset((uint8_t *)&level, 0, sizeof(level));
    memset(s_t5NativeRespawnAt, 0, sizeof(s_t5NativeRespawnAt));
    for (int &selectedClass : s_t5NativeClass) selectedClass = -1;
    memset(s_t5NativeSpawnCursor, 0, sizeof(s_t5NativeSpawnCursor));
#if defined(KISAK_UNIFIED_T5_PROVIDER)
    for (auto &bot : s_t5Bots) bot = {};
#endif
    s_t5NativeMatchEnded = false;
    s_t5NativeMatchStartTime = levelTime;
    s_t5NativeMatchDeadline = 0;
    s_t5NativeMatchEndTime = 0;
    s_t5NativeTDMActive = G_T5NativeTDMRequested();
    if (s_t5NativeTDMActive && I_stricmp(Dvar_GetString("g_gametype"), "tdm"))
        Com_Error(ERR_DROP, "Native T5 multiplayer currently supports Team Deathmatch (g_gametype tdm) only");
    if (s_t5NativeTDMActive)
    {
        G_T5NativeConfigureFactions();
#if defined(KISAK_UNIFIED_T5_PROVIDER)
        if(UnifiedRuntime_IsBackgroundAutomation() && !s_t5StageBotRegistered)
        {
            Cmd_AddCommandInternal("jsg_t5_stage_bot",G_T5StageBot_f,&s_t5StageBotCommand);
            Cmd_AddCommandInternal("jsg_t5_stage_view",G_T5StageView_f,&s_t5StageViewCommand);
            Cmd_AddCommandInternal("jsg_t5_stage_death",G_T5StageDeath_f,&s_t5StageDeathCommand);
            s_t5StageBotRegistered=true;
        }
#endif
        const int minutes = Dvar_GetInt("jsg_t5_time_limit");
        s_t5NativeMatchDeadline = minutes > 0 ? levelTime + minutes * 60000 : 0;
        SV_SetConfigstring(CS_GAMEENDTIME, va("%d", s_t5NativeMatchDeadline));
        Com_Printf(CON_CHANNEL_SERVER,
            "Selected native T5 Team Deathmatch rules independently of world '%s'.\n",
            Dvar_GetString("mapname"));
    }
    if (Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname"))
        || (DB_IsT4CoopSession() && DB_HasGameplayCapability(MAP_CAPABILITY_HUMAN_ACTORS)))
    {
        level.campaignLoading = IW3_CAMPAIGN_LOADING_LEVEL;
        level.campaignLoadingStartFrame = level.framenum;
    }
#if defined(KISAK_T4_ACTOR_RUNTIME)
    s_t4DebugViewRestoreValid = false;
#endif
    GScr_ResetIW3CampaignLevelMain();
    GScr_ClearIW3CampaignCommandNotifies();
    Cmd_UnregisterAllNotifications();
    G_InitSentients();
#if defined(KISAK_T4_ACTOR_RUNTIME)
    CampaignSpawnResetGroups();
    if (G_SessionUsesActorRuntime())
    {
        if (!s_t4ActorDumpCommandRegistered)
        {
            Cmd_AddCommandInternal("jsg_actor_dump", G_DumpT4Actors_f, &s_t4ActorDumpCommand);
            s_t4ActorDumpCommandRegistered = true;
        }
        if (!s_iw3CampaignActorSpawnerTestCommandRegistered)
        {
            static cmd_function_s spawnReportCommand;
            Cmd_AddCommandInternal("ai_spawnreport", CampaignSpawnReport_f, &spawnReportCommand);
            Cmd_AddCommandInternal("jsg_campaign_actor_spawner_test", G_CampaignActorSpawnerTest_f,
                &s_iw3CampaignActorSpawnerTestCommand);
            s_iw3CampaignActorSpawnerTestCommandRegistered = true;
        }
        if (!s_iw3CampaignMeleeTestCommandRegistered)
        {
            Cmd_AddCommandInternal("jsg_campaign_test_player_near_enemy",
                G_TestPlayerNearNearestEnemyActor_f, &s_iw3CampaignMeleeTestCommand);
            s_iw3CampaignMeleeTestCommandRegistered = true;
        }
        if (!s_iw3CampaignVehicleDumpCommandRegistered)
        {
            Cmd_AddCommandInternal("jsg_vehicle_dump", G_DumpIW3CampaignVehicles_f, &s_iw3CampaignVehicleDumpCommand);
            s_iw3CampaignVehicleDumpCommandRegistered = true;
        }
        if (!s_iw3CampaignVehicleFireTestCommandRegistered)
        {
            Cmd_AddCommandInternal("jsg_campaign_vehicle_fire_test", G_TestIW3CampaignVehicleFire_f,
                &s_iw3CampaignVehicleFireTestCommand);
            s_iw3CampaignVehicleFireTestCommandRegistered = true;
        }
        if (!s_t4DebugViewActorCommandRegistered)
        {
            Cmd_AddCommandInternal("jsg_debug_view_actor", G_DebugViewT4Actor_f, &s_t4DebugViewActorCommand);
            s_t4DebugViewActorCommandRegistered = true;
        }
        if (!s_t4DebugRestoreViewCommandRegistered)
        {
            Cmd_AddCommandInternal("jsg_debug_restore_view", G_DebugRestorePlayerView_f, &s_t4DebugRestoreViewCommand);
            s_t4DebugRestoreViewCommandRegistered = true;
        }
        if (!s_capacityTestRegistered)
        {
            Cmd_AddCommandInternal("jsg_actor_capacity_test", G_TestActorCapacity_f, &s_capacityTestCommand);
            s_capacityTestRegistered = true;
        }
        if (!s_capacityLiveRegistered)
        {
            Cmd_AddCommandInternal("jsg_actor_capacity_live", G_TestActorCapacityLive_f, &s_capacityLiveCommand);
            s_capacityLiveRegistered = true;
        }
        memset(s_capacityLiveActors, 0, sizeof(s_capacityLiveActors));
        G_InitActors();
        Actor_InitThreatBiasGroups();
    }
    if (!s_campaignTeleportCommandRegistered
        && (Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname")) || DB_IsIW4CampaignSession()
            || DB_IsT4CampaignSession()
#ifdef KISAK_UNIFIED_RUNTIME
            || (DB_IsT4WorldSession() && UnifiedRuntime_IsLocalDevelopmentSession())
#endif
            ))
    {
        Cmd_AddCommandInternal("jsg_campaign_teleport", G_CampaignDebugTeleport_f, &s_campaignTeleportCommand);
        s_campaignTeleportCommandRegistered = true;
    }
#endif
    if (!s_campaignBotSnapshotCommandRegistered && Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname")))
    {
        Cmd_AddCommandInternal("jsg_campaign_bot_snapshot", G_CampaignBotSnapshot_f, &s_campaignBotSnapshotCommand);
        s_campaignBotSnapshotCommandRegistered = true;
    }
    if (!s_campaignBotModeCommandRegistered && Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname")))
    {
        Cmd_AddCommandInternal("jsg_campaign_bot_mode", G_CampaignBotMode_f, &s_campaignBotModeCommand);
        s_campaignBotModeCommandRegistered = true;
    }
    if (!s_campaignInvincibleCommandRegistered && Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname")))
    {
        Cmd_AddCommandInternal("jsg_campaign_invincible", G_CampaignInvincible_f, &s_campaignInvincibleCommand);
        s_campaignInvincibleCommandRegistered = true;
    }
    SentientHandle::Init();
    if (DB_IsT4CoopSession())
    {
        T4Coop_ResetLevelState();
    }
    level.initializing = 1;
    level.time = levelTime;
    level.startTime = levelTime;
    level.currentEntityThink = -1;
    level.scriptPrintChannel = 24;
    const bool iw4Campaign = DB_IsIW4CampaignSession();
    if (Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname")) || iw4Campaign || JSG_T5IsGameplayWorld())
    {
        // Campaign and native T5 maps do not run the MP gametype's setmapcenter script.
        // The client clears its network origin center on every gamestate, so
        // carrying the prior MP map's center across the load decodes snapshots
        // at unrelated world positions.
        static float defaultMapCenter[3] = { 0.0f, 0.0f, 0.0f };
        SV_SetMapCenter(defaultMapCenter);
    }
    srand(randomSeed);
    Rand_Init(randomSeed);
    GScr_LoadConsts();
    G_SetupWeaponDef();
    if (!restart || !savepersist)
        G_RegisterDvars();
    if (DB_IsT4CoopSession())
        FX_RegisterT4WindDvars();
    if (!Dvar_GetBool("sv_cheats") && !restart)
        Dvar_SetCheatState();
    G_ProcessIPBans();
    level_bgs.GetXModel = G_BgGetXModel; // KISAK: typed thunk; SV_XModelGet takes char *
    level_bgs.CreateDObj = G_BgCreateDObj; // KISAK: typed thunk; G_CreateDObj takes no clientInfo_t
    level_bgs.AttachWeapon = 0;
    level_bgs.GetDObj = G_GetDObj;
    level_bgs.SafeDObjFree = G_SafeDObjFree;
    level_bgs.AllocXAnim = (void *(__cdecl *)(int))Hunk_AllocXAnimServer;
    level_bgs.anim_user = 1;
    if (g_log->current.string[0])
    {
        if (g_logSync->current.enabled)
            FS_FOpenFileByMode(const_cast<char *>(g_log->current.string), &level.logFile, FS_APPEND_SYNC);
        else
            FS_FOpenFileByMode(const_cast<char *>(g_log->current.string), &level.logFile, FS_APPEND);
        if (level.logFile)
        {
            SV_GetServerinfo(serverinfo, 1024);
            G_LogPrintf("------------------------------------------------------------\n");
            G_LogPrintf("InitGame: %s\n", serverinfo);
        }
        else
        {
            Com_PrintWarning(CON_CHANNEL_SERVER, "WARNING: Couldn't open logfile: %s\n", g_log->current.string);
        }
    }
    else
    {
        Com_Printf(CON_CHANNEL_SERVER, "Not logging to disk.\n");
    }
    for (file = 0; file < 1; ++file)
    {
        level.openScriptIOFileHandles[file] = 0;
        level.openScriptIOFileBuffers[file] = 0;
        v4 = &level.currentScriptIOLineMark[file];
        v4->lines = 0;
        v4->text = 0;
        v4->ungetToken = 0;
        v4->backup_lines = 0;
        v4->backup_text = 0;
    }
    Mantle_CreateAnims((void *(__cdecl *)(int))Hunk_AllocXAnimServer);

    iassert(bgs == NULL);
    bgs = &level_bgs;

    GScr_ResetPlayerAnimScriptEvents();
    if (!restart)
    {
        memset(&bgs->animScriptData, 0, sizeof(animScriptData_t));
        bgs->animScriptData.soundAlias = G_FindAnimScriptSoundAlias;
        bgs->animScriptData.playSoundAlias = G_AnimScriptSound;
        GScr_LoadScripts();
        // Script loading can cross subsystem initialization paths that use
        // the shared animation context. The server owns this load phase, so
        // restore and diagnose its context before BG_LoadAnim reads bgs.
        if (bgs != &level_bgs)
        {
            Com_PrintWarning(CON_CHANNEL_SERVER,
                "Server animation context changed during script loading: observed %p, expected %p; restoring server ownership before BG_LoadAnim.\n",
                bgs, &level_bgs);
            bgs = &level_bgs;
        }
        BG_LoadAnim();
        G_LoadAnimTreeInstances();
    }
#if defined(KISAK_T4_ACTOR_RUNTIME)
    if (G_SessionUsesActorRuntime())
    {
        // Map startup can run actor scripts and produce deaths before the
        // first G_RunFrame. Initialize the corpse pool now, after the actor
        // dvars and animation trees are available, instead of leaving its
        // count at zero until the first frame.
        G_UpdateActorCorpses();
    }
#endif

    SV_GetConfigstring(CS_MULTI_MAPWINNER, buffer, 1024);
    Info_SetValueForKey(buffer, "winner", "0");
    SV_SetConfigstring(CS_MULTI_MAPWINNER, buffer);

    memset(g_entities, 0, sizeof(g_entities));
    level.gentities = g_entities;
#if defined(KISAK_T4_ACTOR_RUNTIME)
    if (G_SessionUsesActorRuntime())
    {
        // The shared T4 actor runtime treats ENTITYNUM_NONE as an obstacle
        // sentinel while testing collision hits. This also applies when the
        // actor runtime is enabled on an IW3 campaign map; ordinary CoD4 MP
        // still keeps its own entity-flag meanings.
        g_entities[ENTITYNUM_NONE].flags |= static_cast<gentityFlags_t>(0x04000000u);
    }
#endif
    level.maxclients = g_maxclients->current.integer;
    memset(g_clients, 0, sizeof(g_clients));
    level.clients = g_clients;
    for (i = 0; i < level.maxclients; ++i)
        g_entities[i].client = &level.clients[i];

    // MP reserves 64 client entities and eight player-clone entities. T4
    // Zombies and CoD4 campaign human actors also use eight actor-corpse
    // clones, so keep slots 72-79 out of map-entity allocation in both modes.
    const bool reserveActorCorpseClones = DB_IsT4CoopSession()
        || DB_HasGameplayCapability(MAP_CAPABILITY_HUMAN_ACTORS);
    level.num_entities = reserveActorCorpseClones ? 80 : 72;
    level.currentActorClone = 0;
    level.firstFreeEnt = 0;
    level.lastFreeEnt = 0;
    SV_LocateGameData(level.gentities, level.num_entities, sizeof(gentity_s), &level.clients->ps, sizeof(gclient_s));

#if defined(KISAK_T4_ACTOR_RUNTIME)
    if (G_SessionUsesActorRuntime())
    {
        Path_Init(restart);
        Path_PreSpawnInitPaths();
#if defined(KISAK_UNIFIED_RUNTIME)
        // Campaign traversal scripts are compiled before imported path graphs
        // are created. Bind their handles only after Path_Init has created the
        // live T4 or IW4 nodes.
        if (DB_IsT4CoopSession() || DB_IsIW4CampaignSession())
            Campaign_BindTraversalScriptsToPathNodes();
#endif
    }
#endif

    G_ParseHitLocDmgTable();
    BG_LoadPenetrationDepthTable();
    G_InitVehiclePaths();
    G_VehiclesInit(restart);
    G_InitTurrets();
    G_InitTargetsMP();
    if (DB_IsIW4WorldSession())
        Com_Printf(CON_CHANNEL_SERVER, "IW4 startup checkpoint: spawning entities from translated MapEnts.\n");
    G_SpawnEntitiesFromString();
#if defined(KISAK_UNIFIED_T5_PROVIDER)
    if (JSG_T5IsGameplayWorld())
        Com_Printf(CON_CHANNEL_SERVER,"T5 authored entity initialization returned.\n");
#endif
    if (DB_IsIW4WorldSession())
        Com_Printf(CON_CHANNEL_SERVER, "IW4 startup checkpoint: MapEnts entity parsing completed.\n");
    G_SetupVehiclePaths();
#if defined(KISAK_T4_ACTOR_RUNTIME)
    if (G_SessionUsesActorRuntime())
    {
        // Campaign and T4 path nodes are finalized after entity parsing.
        if (Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname")))
            Com_Printf(CON_CHANNEL_SERVER, "CoD4 campaign path floor-drop begins.\n");
        G_DropPathnodesToFloor();
        if (Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname")))
            Com_Printf(CON_CHANNEL_SERVER, "CoD4 campaign path floor-drop completed.\n");
#if defined(KISAK_UNIFIED_RUNTIME)
        if (const PathData *path = T4Path_Get())
        {
            for (unsigned int i = 0; i < path->nodeCount; ++i)
            {
                const pathnode_t &node = path->nodes[i];
                if (node.constant.animscriptfunc)
                    Com_Printf(CON_CHANNEL_SERVER,
                        "T4 traversal node after floor drop: node %u type %d origin [%.1f %.1f %.1f].\n",
                        i, node.constant.type, node.constant.vOrigin[0], node.constant.vOrigin[1], node.constant.vOrigin[2]);
            }
        }
#endif
        const unsigned int parsedCampaignPathNodes = g_path.actualNodeCount;
        G_UpdateTrackExtraNodes();
        if (Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname")))
            Com_Printf(CON_CHANNEL_SERVER,
                "CoD4 campaign path entity reconciliation: parsed %u of %u compiled nodes; ignored extras=%d.\n",
                parsedCampaignPathNodes, gameWorldCurrent->path.nodeCount, g_path.extraNodes);
        if (Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname")))
            Com_Printf(CON_CHANNEL_SERVER, "CoD4 campaign path link initialization begins.\n");
        Path_InitPaths();
        if (Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname")))
            Com_Printf(CON_CHANNEL_SERVER, "CoD4 campaign path link initialization completed.\n");
    }
#endif
    if (DB_IsT4WorldWithIW3Gameplay())
    {
        Com_Printf(CON_CHANNEL_SERVER, "T4 DM compatibility entities spawned: level.num_entities=%d (including CoD4 reserved entities).\n", level.num_entities);
        for (int entityNum = level.maxclients; entityNum < level.num_entities; ++entityNum)
        {
            const gentity_s &entity = g_entities[entityNum];
            Com_Printf(CON_CHANNEL_SERVER,
                "T4 DM compatibility entity %d: inuse=%d classname='%s' classId=%u origin=[%.2f %.2f %.2f].\n",
                entityNum, entity.r.inuse, entity.classname ? SL_ConvertToString(entity.classname) : "(null)", entity.classname,
                entity.r.currentOrigin[0], entity.r.currentOrigin[1], entity.r.currentOrigin[2]);
        }
    }
    G_VehiclesSetupSpawnedEnts();
    G_setfog("0");
    G_InitObjectives();
    Missile_InitAttractors();
    Scr_FreeEntityList();
    Com_Printf(CON_CHANNEL_SERVER, "-----------------------------------\n");
    Scr_InitSystem(1);
    Scr_SetLoading(1);
    Scr_AllocGameVariable();
    if (!iw4Campaign)
        G_LoadStructs();
#if defined(KISAK_T4_ACTOR_RUNTIME)
    if (DB_IsIW3CampaignSession())
    {
        Com_Printf(CON_CHANNEL_SERVER,
            "CoD4 campaign actor type/spawner scripts deferred until ClientBegin creates the local player.\n");
    }
    else if (DB_IsT4CoopSession() || DB_HasGameplayCapability(MAP_CAPABILITY_HUMAN_ACTORS))
        G_RunActorTypeLoadScripts();
#endif
    if (DB_IsT4WorldWithIW3Gameplay())
        Com_Printf(CON_CHANNEL_SERVER, "T4 DM gameplay scripts: loading CoD4 gametype.\n");
    const bool iw3CampaignCoop = Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname"));
    if (DB_IsIW4WorldSession() && !iw4Campaign)
        Com_Printf(CON_CHANNEL_SERVER, "IW4 startup checkpoint: loading CoD4 Team Deathmatch scripts.\n");
    if (!DB_IsT4CoopSession() && !iw3CampaignCoop && !iw4Campaign
        && (!s_t5NativeTDMActive || GScr_T5NativeTDMCallbacksLoaded()))
        Scr_LoadGameType();
    if (DB_IsIW4WorldSession() && !iw4Campaign)
        Com_Printf(CON_CHANNEL_SERVER, "IW4 startup checkpoint: CoD4 Team Deathmatch scripts loaded.\n");
    if (DB_IsT4WorldWithIW3Gameplay())
        Com_Printf(CON_CHANNEL_SERVER, "T4 DM gameplay scripts: CoD4 gametype loaded; loading map script.\n");
    if (iw3CampaignCoop)
    {
        Com_Printf(CON_CHANNEL_SERVER,
            "CoD4 campaign retail map main is deferred until ClientConnect initializes the player before gamestate.\n");
    }
    else if (iw4Campaign)
    {
        Com_Printf(CON_CHANNEL_SERVER, "IW4 campaign main is deferred until the local player spawns.\n");
    }
    else
    {
        Scr_LoadLevel();
    }
    if (DB_IsIW4WorldSession())
        Com_Printf(CON_CHANNEL_SERVER, "IW4 startup checkpoint: map script load returned.\n");
    if (iw3CampaignCoop)
        Com_Printf(CON_CHANNEL_SERVER, "CoD4 campaign map scripts compiled and awaiting player initialization.\n");
    if (DB_IsT4CoopSession())
        GScr_StartupT4BotWarfare();
    if (DB_IsT4CoopSession())
        Com_Printf(CON_CHANNEL_SERVER, "T4 co-op game init: retail map startup returned to G_InitGame.\n");
    if (DB_IsT4WorldWithIW3Gameplay())
        Com_Printf(CON_CHANNEL_SERVER, "T4 DM gameplay scripts: map script load complete; starting CoD4 gametype.\n");
    if (!DB_IsT4CoopSession() && !iw3CampaignCoop && !iw4Campaign && !s_t5NativeTDMActive)
        GScr_StartupIW3MultiplayerBotWarfare();
    if (DB_IsIW4WorldSession() && !iw4Campaign)
        Com_Printf(CON_CHANNEL_SERVER, "IW4 startup checkpoint: CoD4 gametype startup callback begins.\n");
    // WaW's SP/co-op startup loads CodeCallback_StartGameType but does not
    // invoke it. The map main owns Zombies initialization; only IW3 MP runs
    // the competitive gametype startup callback here.
    if (!DB_IsT4CoopSession() && !iw3CampaignCoop && !iw4Campaign
        && (!s_t5NativeTDMActive || GScr_T5NativeTDMCallbacksLoaded()))
        Scr_StartupGameType();
    if (DB_IsIW4WorldSession() && !iw4Campaign)
        Com_Printf(CON_CHANNEL_SERVER, "IW4 startup checkpoint: CoD4 gametype startup callback returned.\n");
    if (DB_IsT4WorldWithIW3Gameplay())
        Com_Printf(CON_CHANNEL_SERVER, "T4 DM gameplay scripts: CoD4 gametype startup complete.\n");

    for (i = 0; i < 8; ++i)
        g_scr_data.playerCorpseInfo[i].entnum = -1;

    if (DB_IsT4WorldWithIW3Gameplay())
        Com_Printf(CON_CHANNEL_SERVER, "T4 DM game init: finalizing corpse slots and checking fastfile errors.\n");
    if (IsFastFileLoad())
        G_PrintAllFastFileErrors();

    iassert(bgs == &level_bgs);

    bgs = 0;
    level.initializing = 0;
    if (DB_IsT4CoopSession())
        Com_Printf(CON_CHANNEL_SERVER, "T4 co-op game init: G_InitGame completed.\n");
    if (DB_IsT4WorldWithIW3Gameplay())
        Com_Printf(CON_CHANNEL_SERVER, "T4 DM game init: registering CoD4 weapons.\n");
    SaveRegisteredWeapons();
    if (DB_IsT4WorldWithIW3Gameplay())
        Com_Printf(CON_CHANNEL_SERVER, "T4 DM game init: registering CoD4 items.\n");
    SaveRegisteredItems();
    if (DB_IsT4WorldWithIW3Gameplay())
        Com_Printf(CON_CHANNEL_SERVER, "T4 DM game init: G_InitGame complete.\n");
}

int32_t MY_DEFAULT_USEHOLDSPAWNDELAY = 500;

const dvar_s *G_RegisterDvars()
{
    const dvar_s *result; // eax
    DvarLimits min; // [esp+8h] [ebp-14h]
    DvarLimits mina; // [esp+8h] [ebp-14h]
    DvarLimits minb; // [esp+8h] [ebp-14h]
    DvarLimits minc; // [esp+8h] [ebp-14h]
    DvarLimits mind; // [esp+8h] [ebp-14h]
    DvarLimits mine; // [esp+8h] [ebp-14h]
    DvarLimits minf; // [esp+8h] [ebp-14h]
    DvarLimits ming; // [esp+8h] [ebp-14h]
    DvarLimits minh; // [esp+8h] [ebp-14h]
    DvarLimits mini; // [esp+8h] [ebp-14h]
    DvarLimits minj; // [esp+8h] [ebp-14h]
    DvarLimits mink; // [esp+8h] [ebp-14h]
    DvarLimits minl; // [esp+8h] [ebp-14h]
    DvarLimits minm; // [esp+8h] [ebp-14h]
    DvarLimits minn; // [esp+8h] [ebp-14h]
    DvarLimits mino; // [esp+8h] [ebp-14h]
    DvarLimits minp; // [esp+8h] [ebp-14h]

    g_cheats = Dvar_RegisterBool("sv_cheats", true, DVAR_NOFLAG, "Enable cheats");
    Dvar_RegisterBool("jsg_campaign_script_diagnostics", false, DVAR_NOFLAG,
        "Compile the active campaign script closure with unresolved native placeholders, report resolver misses, then stop before script execution.");
    if (DB_IsIW3CampaignSession())
    {
        Dvar_RegisterInt("jsg_campaign_enemy_count_scale", 1, 1, 4, DVAR_SAVED,
            "Scale authored hostile campaign reinforcement allowances for the next map load.");
        Dvar_RegisterInt("jsg_campaign_enemy_concurrency_scale", 1, 1, 4, DVAR_SAVED,
            "Scale simultaneous hostile campaign descendants for the next map load.");
        Dvar_RegisterBool("hud_gasMaskOverlay", 0, DVAR_SAVED,
            "Signals the original FacemaskOverlay HUD menu to draw, controlled by campaign script.");
        Dvar_RegisterBool("iw3_campaignScriptTrace", false, DVAR_NOFLAG,
            "Trace campaign script parsing and compilation");
        Dvar_RegisterBool("iw3_campaignIntroDiagnostics", false, DVAR_NOFLAG,
            "Trace original IW3 campaign player loadout, weapon animation, and player-link initialization.");
        Dvar_RegisterBool("iw3_campaignDialogueDiagnostics", false, DVAR_NOFLAG,
            "Trace CoD4 campaign dialogue alias delivery, playback, completion, and subtitles.");
        Dvar_RegisterBool("iw3_campaignRideTrace", false, DVAR_NOFLAG,
            "Write a buffered trace of the authored Cargoship opening ride.");
        Dvar_RegisterBool("iw3_cargoshipFireTrace", false, DVAR_NOFLAG,
            "Trace Cargoship actor fire receipt and weapon effect dispatch.");
        Dvar_RegisterBool("iw3_campaignMotionDiagnostics", false, DVAR_NOFLAG,
            "Sample Cargo client interpolation, player-camera attachment, and crew transform timing.");
        Dvar_RegisterBool("iw3_campaignPlayerCollisionDiagnostics", false, DVAR_NOFLAG,
            "Rate-limit player movement traces that hit actors, vehicles, or players.");
        Dvar_RegisterBool("iw3_campaignPathDiagnostics", false, DVAR_NOFLAG,
            "Log CoD4 campaign A* exhaustion reasons and node/link rejections.");
        Dvar_RegisterBool("iw3_campaignMeleeDiagnostics", false, DVAR_NOFLAG,
            "Trace CoD4 campaign actor combat-script selection and native melee callbacks.");
        Dvar_RegisterBool("iw3_campaignActorStartupDiagnostics", false, DVAR_NOFLAG,
            "Dump live actor entities after campaign actor initialization and before retail map startup.");
        Dvar_RegisterBool("iw3_campaignNameTagDiagnostics", false, DVAR_NOFLAG,
            "Trace authored CoD4 friendly actor names as they enter the campaign client configstrings.");
        Dvar_RegisterBool("iw3_campaign_fng_quick_training", false, DVAR_NOFLAG,
            "Development-only Killhouse training shortcut; preserves physical weapon pickups and melee.");
    }
    if (DB_IsIW4CampaignSession())
    {
        // Team Player's campaign player lifecycle reads the SP health limit
        // during connect and again during ClientBegin. Match the original
        // CoD4 SP contract before either callback runs.
        const dvar_t *maxHealth = Dvar_RegisterInt("g_player_maxhealth", 100, 10, 2000, 0x62u,
            "Player's maximum health");
        Com_Printf(CON_CHANNEL_SERVER, "IW4 campaign player health setting: %d.\n",
            maxHealth->current.integer);
        Dvar_RegisterBool("iw4_campaignPlayerDiagnostics", true, DVAR_NOFLAG,
            "Capture bounded Team Player player, collision, and rendered-camera state during campaign startup.");
        // MW2 campaign scripts set this before starting their vehicle work.
        // The unified runtime currently uses the shared script_vehicle solver,
        // so that solver consumes the value as a trace-mask selector. The
        // separate retail PhysVeh body simulation remains outside this path.
        Dvar_RegisterBool("physVeh_collideWithClipOnly", false, DVAR_SAVED,
            "Limit unified campaign script_vehicle movement traces to vehicle clip when true.");
        Dvar_RegisterBool("iw4_campaignVehicleMotionDiagnostics", false, DVAR_NOFLAG,
            "Log IW4 campaign vehicle spawn, grounding, collision, and last valid position state.");
        Dvar_RegisterBool("sv_saveOnStartMap", false, DVAR_SAVED | DVAR_SERVERINFO,
            "Save at the start of a level");
        // MW2's _art script sets this saved renderer control during campaign
        // startup. CoD4 SP registers the same saved/cheat/userinfo dvar; keep
        // it available in the IW4 provider before scripts execute.
        Dvar_RegisterBool("scr_dof_enable", true,
            DVAR_SAVED | DVAR_CHEAT | DVAR_USERINFO, "enable dof");
        Dvar_RegisterString("ui_campaign", (char *)"american", DVAR_SAVED,
            "The current campaign");
        // The IW4 _gameskill scripts write these saved campaign tuning
        // values. Their defaults and ranges match the original SP contracts.
        Dvar_RegisterFloat("ai_accuracyDistScale", 1.0f, FLT_MIN, FLT_MAX, 0x1082u,
            "Distance scale for AI accuracy calculations. Higher = less accurate");
        Dvar_RegisterFloat("player_damageMultiplier", 1.0f, 0.0f, 1000.0f, 0x1082u,
            "Player damage is scaled by this amount; used by script for setting difficulty level");
        Dvar_RegisterFloat("player_radiusDamageMultiplier", 1.0f, 0.0f, 1000.0f, 0x1082u,
            "Radius damage to the player is scaled by this amount; used by script for setting difficulty level");
        Dvar_RegisterFloat("player_meleeDamageMultiplier", 1.0f, 0.0f, 1000.0f, 0x1082u,
            "Melee damage to the player is scaled by this amount; used by script for setting difficulty level");
        Dvar_RegisterBool("ufoHitsTriggers", false, DVAR_SAVED,
            "Whether ufo/noclip movement interacts with triggers");
#if defined(KISAK_T4_ACTOR_RUNTIME)
        // IW4 campaign scripts use the same unified actor runtime for authored
        // actor spawners. Register its shared controls before the first script
        // can call SpawnActor; the T4 actor path checks zombiemode for its
        // collision and path behavior, which is disabled for MW2 campaign.
        Dvar_RegisterBool("zombiemode", false, DVAR_SAVED,
            "Whether the shared actor runtime applies WaW Zombies behavior");
        T4Actor_RegisterDvars();
#endif
    }
    if (DB_IsT4CoopSession() || DB_IsIW3CampaignSession())
        Dvar_RegisterBool("g_debugScriptModelSpawn", 0, DVAR_CHEAT,
            "Print script_model spawn details for campaign diagnostics.");
    if (Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname")))
    {
        // CoD4 SP cover scoring is part of the actor behavior, not a visual
        // approximation. Register its authored weights and debug switch only
        // for the campaign runtime that consumes them.
        ai_coverScore_coverType = Dvar_RegisterFloat("ai_coverScore_coverType", 2.0f, 0.0f, FLT_MAX, 0x82u,
            "Cover node score used when weighting based on concealment vs. cover nodes");
        ai_coverScore_distance = Dvar_RegisterFloat("ai_coverScore_distance", 16.0f, 0.0f, FLT_MAX, 0x82u,
            "Cover node score used when weighting based on distance to node");
        ai_coverScore_engagement = Dvar_RegisterFloat("ai_coverScore_engagement", 4.0f, 0.0f, FLT_MAX, 0x82u,
            "Cover node score used when weighting based on engagement distance to enemy");
        ai_coverScore_nodeAngle = Dvar_RegisterFloat("ai_coverScore_nodeAngle", 4.0f, 0.0f, FLT_MAX, 0x82u,
            "Cover node score used when weighting based on node angles to enemy");
        ai_coverScore_playerLos = Dvar_RegisterFloat("ai_coverScore_playerLos", 8.0f, 0.0f, FLT_MAX, 0x82u,
            "Cover node score used when weighting based on blocking the player's LOS");
        ai_coverScore_priority = Dvar_RegisterFloat("ai_coverScore_priority", 8.0f, 0.0f, FLT_MAX, 0x82u,
            "Cover node score used when weighting based on node priority flag");
        ai_coverScore_targetDir = Dvar_RegisterFloat("ai_coverScore_targetDir", 4.0f, 0.0f, FLT_MAX, 0x82u,
            "Cover node score used when weighting based on direction to enemy");
        ai_coverScore_visibility = Dvar_RegisterFloat("ai_coverScore_visibility", 8.0f, 0.0f, FLT_MAX, 0x82u,
            "Cover node score used when weighting based on visibility to enemy node");
        ai_debugCoverSelection = Dvar_RegisterBool("ai_debugCoverSelection", false, 0x81u,
            "Enable debugging information for cover selection");
        g_drawGrenadeHints = Dvar_RegisterInt("g_drawGrenadeHints", 0, 0, 0x7FFFFFFF, 0x80u,
            "Draw debug information for grenades");
        ai_showSuppression = Dvar_RegisterInt("ai_showSuppression", -1, -1, ENTITYNUM_NONE, 0x80u,
            "Draw the suppression planes for this entity");
        ai_debugGrenadeHintArc = Dvar_RegisterFloat("ai_debugGrenadeHintArc", 150.0f, 0.0f, 180.0f, 0x80u,
            "Debug arc used when selecting grenade hint positions");
    }
    Dvar_RegisterString("gamename", "KisakCoD4", DVAR_SERVERINFO | DVAR_ROM, "The name of the game");
    Dvar_RegisterString("gamedate", __DATE__, DVAR_ROM, "The date compiled");
    Dvar_RegisterString("sv_mapname", (char *)"", DVAR_SERVERINFO | DVAR_ROM, "The current map name");
    g_gametype = Dvar_RegisterString("g_gametype", "war", DVAR_SERVERINFO | DVAR_LATCH, "The current campaign");
    if (DB_IsT4CoopSession() || DB_IsIW3CampaignSession())
        Dvar_RegisterInt("ui_nextMission", 0, 0, 3, DVAR_SAVED, "Next mission");

    if (DB_IsT4CoopSession())
    {
        // WaW's retail _gameskill script writes these saved difficulty values
        // during firstInit and after players spawn. Match the neighboring IW3
        // SP defaults/ranges, and register them only for T4 co-op.
        const dvar_t *maxHealth = Dvar_RegisterInt("g_player_maxhealth", 100, 10, 2000, DVAR_NOFLAG, "Player's maximum health");
        Com_Printf(CON_CHANNEL_SERVER, "T4 co-op player health setting: %d.\n", maxHealth->current.integer);
        Dvar_RegisterBool("zombiemode", false, DVAR_SAVED, "Current game is a WaW Zombies game");
        Dvar_RegisterBool("sv_saveOnStartMap", false, DVAR_SAVED | DVAR_SERVERINFO,
            "Save at the start of a level");
        Dvar_RegisterString("ui_campaign", (char *)"american", DVAR_SAVED, "The current campaign");
        // WaW's _art.gsc defaults this saved script switch to 0 before it
        // starts the map's scripted depth-of-field updater.
        Dvar_RegisterBool("scr_dof_enable", false,
            DVAR_SAVED | DVAR_CHEAT | DVAR_USERINFO, "Enable script-driven depth of field");
        Dvar_RegisterInt("g_gameskill", 1, 0, 3,
            DVAR_SAVED | DVAR_SERVERINFO | DVAR_LATCH | DVAR_ROM,
            "WaW game difficulty: 0 easy, 1 medium, 2 hard, 3 fu");
        Dvar_RegisterFloat("ai_accuracyDistScale", 1.0f, FLT_MIN, FLT_MAX,
            DVAR_SAVED | DVAR_CHEAT | DVAR_USERINFO,
            "Distance scale for AI accuracy calculations. Higher = less accurate");
        Dvar_RegisterFloat("player_damageMultiplier", 1.0f, 0.0f, 1000.0f,
            DVAR_SAVED | DVAR_CHEAT | DVAR_USERINFO,
            "Player damage is scaled by this amount; used by script for setting difficulty level");
        Dvar_RegisterFloat("player_radiusDamageMultiplier", 1.0f, 0.0f, 1000.0f,
            DVAR_SAVED | DVAR_CHEAT | DVAR_USERINFO,
            "Radius damage to the player is scaled by this amount; used by script for setting difficulty level");
        Dvar_RegisterFloat("player_meleeDamageMultiplier", 1.0f, 0.0f, 1000.0f,
            DVAR_SAVED | DVAR_CHEAT | DVAR_USERINFO,
            "Melee damage to the player is scaled by this amount; used by script for setting difficulty level");
        Dvar_RegisterInt("player_deathInvulnerableTime", 1000, 0, 0x7FFFFFFF,
            DVAR_SAVED | DVAR_CHEAT | DVAR_USERINFO,
            "The time that the player is invulnerable before dying");
#if defined(KISAK_T4_ACTOR_RUNTIME)
        T4Actor_RegisterDvars();
#endif
    }
#if defined(KISAK_T4_ACTOR_RUNTIME)
    else if (Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname")))
    {
        // CoD4's SP map scripts and player lifecycle read these campaign
        // settings directly. Keep them out of ordinary IW3 multiplayer.
        const dvar_t *maxHealth = Dvar_RegisterInt("g_player_maxhealth", 100, 10, 2000, 0x62u,
            "Player's maximum health");
        Dvar_RegisterInt("iw3_actorShotTrace", 0, 0, 256, DVAR_NOFLAG, "Trace a bounded number of native campaign shot decisions");
        Com_Printf(CON_CHANNEL_SERVER, "CoD4 campaign player health setting: %d.\n", maxHealth->current.integer);
        Dvar_RegisterBool("ai_friendlySuppression", true, 0x1082u,
            "Whether AI fire will suppress teammates or not.");
        Dvar_RegisterInt("ai_friendlyFireBlockDuration", 2000, 0,
            0x7FFFFFFF, 0x1082u, "Friendly fire movement block duration");
        Dvar_RegisterFloat("ai_friendlySuppressionDist", 128.0f, 0.0f, 2048.0f, 0x1082u,
            "Maximum distance for friendly fire movement blocking");
        Dvar_RegisterInt("mis_01", 0, 0, 20, DVAR_SAVED, "CoD4 campaign mission progress");
        Dvar_RegisterString("mis_difficulty",
            (char *)"00000000000000000000000000000000000000000000000000", DVAR_SAVED,
            "CoD4 campaign per-mission difficulty history");
        Dvar_RegisterString("ui_campaign", (char *)"american", DVAR_SAVED, "The current campaign");
        Dvar_RegisterBool("sv_saveOnStartMap", false, DVAR_SAVED | DVAR_SERVERINFO,
            "Save at the start of a level");
        Dvar_RegisterBool("scr_dof_enable", true, DVAR_SAVED | DVAR_CHEAT | DVAR_USERINFO,
            "Enable script-driven depth of field");
        Dvar_RegisterInt("g_gameskill", 1, 0, 3, 0x64u, "Game skill level");
        Dvar_RegisterFloat("ai_accuracyDistScale", 1.0f, FLT_MIN, FLT_MAX, 0x1082u,
            "Distance scale for AI accuracy calculations. Higher = less accurate");
        Dvar_RegisterFloat("player_damageMultiplier", 1.0f, 0.0f, 1000.0f, 0x1082u,
            "Player damage is scaled by this amount; used by script for setting difficulty level");
        Dvar_RegisterFloat("player_radiusDamageMultiplier", 1.0f, 0.0f, 1000.0f, 0x1082u,
            "Radius damage to the player is scaled by this amount; used by script for setting difficulty level");
        Dvar_RegisterFloat("player_meleeDamageMultiplier", 1.0f, 0.0f, 1000.0f, 0x1082u,
            "Melee damage to the player is scaled by this amount; used by script for setting difficulty level");
        Dvar_RegisterInt("player_deathInvulnerableTime", 1000, 0, 0x7FFFFFFF, 0x1082u,
            "The time that the player is invulnerable before dying");
        Dvar_RegisterBool("player_deathInvulnerableToMelee", false, 0x82u,
            "The campaign player is invulnerable to melee attacks during death invulnerability");
        Dvar_RegisterBool("player_deathInvulnerableToProjectile", true, 0x82u,
            "The campaign player is invulnerable to projectile attacks during death invulnerability");
        Dvar_RegisterFloat("iw3_campaign_coop_revive_distance", 96.0f, 48.0f, 256.0f, DVAR_NOFLAG,
            "Maximum campaign co-op distance in units for a held-use revival");
        Dvar_RegisterFloat("iw3_campaign_coop_revive_time", 4.0f, 1.0f, 10.0f, DVAR_NOFLAG,
            "Continuous use duration in seconds required for a campaign co-op revival");
        Dvar_RegisterFloat("iw3_campaign_coop_revive_health", 0.5f, 0.1f, 1.0f, DVAR_NOFLAG,
            "Fraction of normal maximum health restored by a campaign co-op revival");
        Dvar_RegisterFloat("player_maxGrenadeCatchHeight", 80.0f, 0.0f, 200.0f, 0x1082u,
            "Maximum height difference at which the player can catch a grenade");
        Dvar_RegisterBool("zombiemode", false, DVAR_SAVED,
            "Current game is running campaign co-op scripting");
        Dvar_RegisterBool("hud_showstance", true, DVAR_SAVED,
            "Show the player stance indicator during campaign gameplay");
        T4Actor_RegisterDvars();
    }
#endif
    min.integer.max = Dvar_RegisterInt(
        "ui_maxclients",
        32,
        (DvarLimits)0x4000000001LL,
        DVAR_ARCHIVE | DVAR_SERVERINFO | DVAR_LATCH,
        "The maximum number of clients that can connect to a server")->current.integer;
    min.enumeration.stringCount = 1;
    g_maxclients = Dvar_RegisterInt(
        "sv_maxclients",
        32,
        min,
        DVAR_ARCHIVE | DVAR_SERVERINFO | DVAR_LATCH,
        "The maximum number of clients that can connect to a server");
    g_synchronousClients = Dvar_RegisterBool(
        "g_synchronousClients",
        0,
        DVAR_SYSTEMINFO,
        "Call 'client think' exactly once for each server frame to make smooth demos");
    g_log = Dvar_RegisterString("g_log", "games_mp.log", DVAR_ARCHIVE, "Log file name");
    g_logSync = Dvar_RegisterBool("g_logSync", false, DVAR_ARCHIVE, "Enable synchronous logging");
    g_password = Dvar_RegisterString("g_password", (char *)"", DVAR_NOFLAG, "Password");
    g_banIPs = Dvar_RegisterString("g_banIPs", (char *)"", DVAR_ARCHIVE, "IP addresses to ban from playing");
#if defined(DEDICATED) || defined(KISAK_DEDICATED)
    g_dedicated = Dvar_RegisterEnum("dedicated", g_dedicatedEnumNames, 2, DVAR_LATCH, "Dedicated server");
#else
    g_dedicated = Dvar_RegisterEnum("dedicated", g_dedicatedEnumNames, 0, DVAR_LATCH, "Dedicated server");
    if (g_dedicated->current.integer)
        Dvar_RegisterEnum("dedicated", g_dedicatedEnumNames, 0, DVAR_ROM, "Dedicated server");
#endif

    g_speed = Dvar_RegisterInt("g_speed", 190, (DvarLimits)0x7FFFFFFF80000000LL,
        DB_IsT4CoopSession() ? DVAR_SAVED | DVAR_USERINFO : DVAR_NOFLAG,
        "Player speed");
    mina.value.max = FLT_MAX;
    mina.value.min = 1.0;
    g_gravity = Dvar_RegisterFloat("g_gravity", 800.0, mina, DVAR_NOFLAG, "Game gravity in inches per second per second");
    minb.value.max = FLT_MAX;
    minb.value.min = -FLT_MAX;
    g_knockback = Dvar_RegisterFloat("g_knockback", 1000.0, minb, DVAR_NOFLAG, "Maximum knockback");
    g_maxDroppedWeapons = Dvar_RegisterInt(
        "g_maxDroppedWeapons",
        16,
        (DvarLimits)0x2000000002LL,
        DVAR_NOFLAG,
        "Maximum number of dropped weapons");
    g_inactivity = Dvar_RegisterInt(
        "g_inactivity",
        0,
        (DvarLimits)0x7FFFFFFF00000000LL,
        DVAR_NOFLAG,
        "Time delay before player is kicked for inactivity");
    g_debugDamage = Dvar_RegisterBool("g_debugDamage", 0, DVAR_CHEAT, "Show debug information for damage");
    g_debugBullets = Dvar_RegisterInt(
        "g_debugBullets",
        0,
        (DvarLimits)0x6FFFFFFFDLL,
        DVAR_CHEAT,
        "Show debug information for bullets");
    bullet_penetrationEnabled = Dvar_RegisterBool(
        "bullet_penetrationEnabled",
        1,
        DVAR_CHEAT,
        "Enable/Disable bullet penetration.");
    g_entinfo = Dvar_RegisterEnum("g_entinfo", g_entinfoNames, 0, DVAR_CHEAT, "Display entity information");
    g_debugPlayerAnimScript = Dvar_RegisterInt(
        "g_debugPlayerAnimScript",
        -1,
        (DvarLimits)0x40FFFFFFFFLL,
        DVAR_NOFLAG,
        "Show debug information for playeranim.script");
    g_motd = Dvar_RegisterString("g_motd", (char *)"", 0, "The message of the day");
    g_playerCollisionEjectSpeed = Dvar_RegisterInt(
        "g_playerCollisionEjectSpeed",
        25,
        (DvarLimits)0x7D0000000000LL,
        DVAR_ARCHIVE,
        "Speed at which to push intersecting players away from each other");
    minc.value.max = 1000.0;
    minc.value.min = 0.0;
    g_dropForwardSpeed = Dvar_RegisterFloat("g_dropForwardSpeed", 10.0, minc, DVAR_ARCHIVE, "Forward speed of a dropped item");
    mind.value.max = 1000.0;
    mind.value.min = 0.0;
    g_dropUpSpeedBase = Dvar_RegisterFloat(
        "g_dropUpSpeedBase",
        10.0,
        mind,
        DVAR_ARCHIVE,
        "Base component of the initial vertical speed of a dropped item");
    mine.value.max = 1000.0;
    mine.value.min = 0.0;
    g_dropUpSpeedRand = Dvar_RegisterFloat(
        "g_dropUpSpeedRand",
        5.0,
        mine,
        DVAR_ARCHIVE,
        "Random component of the initial vertical speed of a dropped item");
    minf.value.max = 1000.0;
    minf.value.min = 0.0;
    g_dropHorzSpeedRand = Dvar_RegisterFloat(
        "g_dropHorzSpeedRand",
        100.0,
        minf,
        DVAR_ARCHIVE,
        "Random component of the initial horizontal speed of a dropped item");
    ming.value.max = FLT_MAX;
    ming.value.min = 0.0;
    g_clonePlayerMaxVelocity = Dvar_RegisterFloat(
        "g_clonePlayerMaxVelocity",
        80.0,
        ming,
        DVAR_ARCHIVE,
        "Maximum velocity in each axis of a cloned player\n(for death animations)");
    voice_global = Dvar_RegisterBool("voice_global", false, DVAR_ARCHIVE, "Send voice messages to everybody");
    voice_localEcho = Dvar_RegisterBool("voice_localEcho", false, DVAR_ARCHIVE, "Echo voice chat back to the player");
    voice_deadChat = Dvar_RegisterBool("voice_deadChat", false, DVAR_ARCHIVE, "Allow dead players to talk to living players");
    g_allowVote = Dvar_RegisterBool("g_allowVote", true, DVAR_NOFLAG, "Enable voting on this server");
    g_listEntity = Dvar_RegisterBool("g_listEntity", false, DVAR_NOFLAG, "List the entities");
    g_deadChat = Dvar_RegisterBool("g_deadChat", false, DVAR_ARCHIVE, "Allow dead players to chat with living players");
    g_voiceChatTalkingDuration = Dvar_RegisterInt(
        "g_voiceChatTalkingDuration",
        500,
        (DvarLimits)0x271000000000LL,
        DVAR_ARCHIVE,
        "Time after the last talk packet was received that the player is considered by the\n"
        "server to still be talking in milliseconds");
    g_TeamIcon_Allies = Dvar_RegisterString(
        "g_TeamIcon_Allies",
        "faction_128_usmc",
        DVAR_TEMP,
        "Shader name for the allied scores banner");
    g_TeamIcon_Axis = Dvar_RegisterString(
        "g_TeamIcon_Axis",
        "faction_128_arab",
        DVAR_TEMP,
        "Shader name for the axis scores banner");
    g_TeamIcon_Free = Dvar_RegisterString(
        "g_TeamIcon_Free",
        (char *)"",
        DVAR_TEMP,
        "Shader name for the scores of players with no team");
    g_TeamIcon_Spectator = Dvar_RegisterString(
        "g_TeamIcon_Spectator",
        (char *)"",
        DVAR_TEMP,
        "Shader name for the scores of players who are spectators");
    g_ScoresColor_MyTeam = Dvar_RegisterColor(
        "g_ScoresColor_MyTeam",
        0.25f,
        0.72000003f,
        0.25f,
        1.0f,
        DVAR_TEMP,
        "Player team color on scoreboard");
    g_ScoresColor_EnemyTeam = Dvar_RegisterColor(
        "g_ScoresColor_EnemyTeam",
        0.69f,
        0.07f,
        0.05f,
        1.0f,
        DVAR_TEMP,
        "Enemy team color on scoreboard");
    g_ScoresColor_Spectator = Dvar_RegisterColor(
        "g_ScoresColor_Spectator",
        0.25f,
        0.25f,
        0.25f,
        1.0f,
        DVAR_TEMP,
        "Spectator team color on scoreboard");
    g_ScoresColor_Free = Dvar_RegisterColor(
        "g_ScoresColor_Free",
        0.75999999f,
        0.77999997f,
        0.1f,
        1.0f,
        DVAR_TEMP,
        "Free Team color on scoreboard");
    g_ScoresColor_Allies = Dvar_RegisterColor(
        "g_ScoresColor_Allies",
        0.090000004f,
        0.46000001f,
        0.07f,
        1.0f,
        DVAR_TEMP,
        "Allies team color on scoreboard");
    g_ScoresColor_Axis = Dvar_RegisterColor(
        "g_ScoresColor_Axis",
        0.69f,
        0.07f,
        0.05f,
        1.0f,
        DVAR_TEMP,
        "Axis team color on scoreboard");
    g_TeamName_Allies = Dvar_RegisterString("g_TeamName_Allies", "GAME_ALLIES", DVAR_TEMP, "Allied team name");
    g_TeamName_Axis = Dvar_RegisterString("g_TeamName_Axis", "GAME_AXIS", DVAR_TEMP, "Axis team name");
    g_TeamColor_Allies = Dvar_RegisterColor(
        "g_TeamColor_Allies",
        0.60000002f,
        0.63999999f,
        0.69f,
        1.0f,
        DVAR_TEMP,
        "Allies team color");
    g_TeamColor_Axis = Dvar_RegisterColor(
        "g_TeamColor_Axis",
        0.64999998f,
        0.56999999f,
        0.41f,
        1.0f,
        DVAR_TEMP,
        "Axis team color");
    g_TeamColor_MyTeam = Dvar_RegisterColor(
        "g_TeamColor_MyTeam",
        0.40000001f,
        0.60000002f,
        0.85000002f,
        1.0f,
        DVAR_TEMP,
        "Player team color");
    g_TeamColor_EnemyTeam = Dvar_RegisterColor("g_TeamColor_EnemyTeam", 0.75f, 0.25f, 0.25f, 1.0f, DVAR_TEMP, "Enemy team color");
    g_TeamColor_Spectator = Dvar_RegisterColor(
        "g_TeamColor_Spectator",
        0.25f,
        0.25f,
        0.25f,
        1.0f,
        DVAR_TEMP,
        "Spectator team color");
    g_TeamColor_Free = Dvar_RegisterColor("g_TeamColor_Free", 0.75f, 0.25f, 0.25f, 1.0f, DVAR_TEMP, "Free Team color");
    g_smoothClients = Dvar_RegisterBool("g_smoothClients", true, DVAR_NOFLAG, "Enable extrapolation between client states");
    g_antilag = Dvar_RegisterBool("g_antilag", true, DVAR_ARCHIVE | DVAR_SERVERINFO, "Turn on antilag checks for weapon hits");
    g_oldVoting = Dvar_RegisterBool("g_oldVoting", true, DVAR_ARCHIVE, "Use old voting method");
    minh.value.max = 1.0f;
    minh.value.min = 0.0f;
    g_voteAbstainWeight = Dvar_RegisterFloat(
        "g_voteAbstainWeight",
        0.5f,
        minh,
        DVAR_ARCHIVE,
        "How much an abstained vote counts as a 'no' vote");
    g_NoScriptSpam = Dvar_RegisterBool("g_no_script_spam", 0, 0, "Turn off script debugging info");
    g_debugLocDamage = Dvar_RegisterBool(
        "g_debugLocDamage",
        0,
        DVAR_CHEAT,
        "Turn on debugging information for locational damage");
    mini.value.max = 15000.0f;
    mini.value.min = 0.0f;
    g_friendlyfireDist = Dvar_RegisterFloat(
        "g_friendlyfireDist",
        256.0f,
        mini,
        0x80u,
        "Maximum range for disabling fire at a friendly");
    minj.value.max = 15000.0f;
    minj.value.min = 0.0f;
    g_friendlyNameDist = Dvar_RegisterFloat(
        "g_friendlyNameDist",
        15000.0f,
        minj,
        DVAR_CHEAT,
        "Maximum range for seeing a friendly's name");
    melee_debug = Dvar_RegisterBool("melee_debug", 0, DVAR_CHEAT, "Turn on debug lines for melee traces");
    radius_damage_debug = Dvar_RegisterBool(
        "radius_damage_debug",
        0,
        DVAR_CHEAT,
        "Turn on debug lines for radius damage traces");
    mink.value.max = FLT_MAX;
    mink.value.min = 0.0f;
    player_throwbackInnerRadius = Dvar_RegisterFloat(
        "player_throwbackInnerRadius",
        90.0f,
        mink,
        DVAR_CHEAT,
        "The radius to a live grenade player must be within initially to do a throwback");
    minl.value.max = FLT_MAX;
    minl.value.min = 0.0f;
    player_throwbackOuterRadius = Dvar_RegisterFloat(
        "player_throwbackOuterRadius",
        160.0f,
        minl,
        DVAR_CHEAT,
        "The radius player is allow to throwback a grenade once the player has been in the inner radius");
    minm.value.max = FLT_MAX;
    minm.value.min = 0.0f;
    player_MGUseRadius = Dvar_RegisterFloat(
        "player_MGUseRadius",
        128.0f,
        minm,
        DVAR_CHEAT,
        "The radius within which a player can mount a machine gun");
    minn.value.max = FLT_MAX;
    minn.value.min = 0.0f;
    g_minGrenadeDamageSpeed = Dvar_RegisterFloat(
        "g_minGrenadeDamageSpeed",
        400.0f,
        minn,
        DVAR_CHEAT,
        "Minimum speed at which getting hit be a grenade will do damage (not the grenade explosion damage)");
    g_compassShowEnemies = Dvar_RegisterBool(
        "g_compassShowEnemies",
        0,
        DVAR_SERVERINFO | DVAR_CHEAT,
        "Whether enemies are visible on the compass at all times");
    pickupPrints = Dvar_RegisterBool(
        "pickupPrints",
        0,
        DVAR_CHEAT,
        "Print a message to the game window when picking up ammo, etc.");
    g_dumpAnims = Dvar_RegisterInt(
        "g_dumpAnims",
        -1,
        (DvarLimits)0x3FFFFFFFFFFLL,
        DVAR_CHEAT,
        "Animation debugging info for the given character number");
    g_useholdtime = Dvar_RegisterInt(
        "g_useholdtime",
        0,
        (DvarLimits)0x7FFFFFFF00000000LL,
        0,
        "Time to hold the 'use' button to activate use");
    g_useholdspawndelay = Dvar_RegisterInt(
        "g_useholdspawndelay",
        MY_DEFAULT_USEHOLDSPAWNDELAY,
        (DvarLimits)0x3E800000000LL,
        DVAR_CHEAT | DVAR_ARCHIVE,
        "Time in milliseconds that the player is unable to 'use' after spawning");
    g_redCrosshairs = Dvar_RegisterBool("g_redCrosshairs", 1, DVAR_LATCH | DVAR_ARCHIVE, "Whether red crosshairs are enabled");
    g_mantleBlockTimeBuffer = Dvar_RegisterInt(
        "g_mantleBlockTimeBuffer",
        500,
        (DvarLimits)0xEA6000000000LL,
        DVAR_CHEAT,
        "Time that the client think is delayed after mantling");
    anim_deltas_debug = Dvar_RegisterBool("anim_deltas_debug", false, DVAR_NOFLAG, "Enable animation debug data");
    Helicopter_RegisterDvars();
    G_VehRegisterDvars();
    G_RegisterMissileDvars();
    G_RegisterMissileDebugDvars();
    BG_RegisterDvars();
    // The SP Javelin script saves its HUD target layout before the client
    // game registers its display-side copies. Keep the server registrations
    // so SetSavedDvar can apply the retail layout during campaign startup.
    // Coup also saves the SP entity equalization switch; the MP actor frame
    // does not run SP's entity-EQ worker, so retain the saved setting and its
    // value across the campaign scripts without registering SP-only runtime
    // consumers.
    Dvar_RegisterBool("g_entEqEnable", 1, DVAR_SAVED, 0);
#if defined(KISAK_T4_ACTOR_RUNTIME)
    // Retail T4 campaign FX scripts save these renderer settings during
    // startup. Keep their authored state changes valid in the unified host.
    Dvar_RegisterBool("r_motionblur_enable", true, DVAR_SAVED, 0);
    Dvar_RegisterFloat("r_motionblur_positionFactor", 0.17f, 0.0f, 1.0f, DVAR_SAVED, 0);
    Dvar_RegisterFloat("r_motionblur_directionFactor", 0.17f, 0.0f, 1.0f, DVAR_SAVED, 0);
#endif
    Dvar_RegisterFloat("vehHudTargetSize", 30.0, 0.0099999998, 10000.0, DVAR_SAVED, 0);
    Dvar_RegisterFloat("vehHudTargetScreenEdgeClampBufferLeft", 0.0, -10000.0, 10000.0, DVAR_SAVED, 0);
    Dvar_RegisterFloat("vehHudTargetScreenEdgeClampBufferRight", 0.0, -10000.0, 10000.0, DVAR_SAVED, 0);
    Dvar_RegisterFloat("vehHudTargetScreenEdgeClampBufferTop", 0.0, -10000.0, 10000.0, DVAR_SAVED, 0);
    Dvar_RegisterFloat("vehHudTargetScreenEdgeClampBufferBottom", 0.0, -10000.0, 10000.0, DVAR_SAVED, 0);
    // CoD4 campaign scripts execute on the server before the active CGame/UI
    // clients register their copies. Register the script-owned saved dvars
    // here with the same client types, defaults, and ranges so SetSavedDvar
    // can apply the authentic Sniper Escape presentation and turret layout.
    Dvar_RegisterBool("ui_hideMap", false, DVAR_SAVED, 0);
    Dvar_RegisterFloat("turretScopeZoom", 20.0f, 0.0099999998f, 180.0f, DVAR_SAVED, 0);
    Dvar_RegisterFloat("turretScopeZoomMin", 5.0f, 0.0099999998f, 180.0f, DVAR_SAVED, 0);
    Dvar_RegisterFloat("turretScopeZoomMax", 20.0f, 0.0099999998f, 180.0f, DVAR_SAVED, 0);
    g_fogColorReadOnly = Dvar_RegisterColor(
        "g_fogColorReadOnly",
        1.0f,
        0.0f,
        0.0f,
        1.0f,
        DVAR_ROM | DVAR_CHEAT | DVAR_TEMP | DVAR_SAVED,
        "Fog color that was set in the most recent call to \"setexpfog\"");
    g_fogMaxOpacityReadOnly = Dvar_RegisterFloat(
        "g_fogMaxOpacityReadOnly",
        1.0f,
        0.0f,
        1.0f,
        DVAR_ROM | DVAR_CHEAT | DVAR_TEMP | DVAR_SAVED,
        "Fog max opacity that was set in the most recent call to \"setexpfog\"");
    mino.value.max = FLT_MAX;
    mino.value.min = 0.0f;
    g_fogStartDistReadOnly = Dvar_RegisterFloat(
        "g_fogStartDistReadOnly",
        0.0f,
        mino,
        DVAR_ROM | DVAR_CHEAT | DVAR_TEMP | DVAR_SAVED,
        "Fog start distance that was set in the most recent call to \"setexpfog\"");
    minp.value.max = FLT_MAX;
    minp.value.min = 0.0f;
    result = Dvar_RegisterFloat(
        "g_fogHalfDistReadOnly",
        0.1f,
        minp,
        DVAR_ROM | DVAR_CHEAT | DVAR_TEMP | DVAR_SAVED,
        "Fog start distance that was set in the most recent call to \"setexpfog\"");
    g_fogHalfDistReadOnly = result;
    return result;
}

void __cdecl G_CreateDObj(
    DObjModel_s *dobjModels,
    uint16_t numModels,
    XAnimTree_s *tree,
    uint32_t handle,
    int32_t unusedLocalClientNum)
{
    if (unusedLocalClientNum != -1)
        MyAssertHandler(
            ".\\game_mp\\g_main_mp.cpp",
            836,
            0,
            "unusedLocalClientNum == UNUSED_LOCAL_CLIENT_NUM\n\t%i, %i",
            unusedLocalClientNum,
            -1);
    Com_ServerDObjCreate(dobjModels, numModels, tree, handle);
}

DObj_s *__cdecl G_GetDObj(uint32_t handle, int32_t unusedLocalClientNum)
{
    if (unusedLocalClientNum != -1)
        MyAssertHandler(
            ".\\game_mp\\g_main_mp.cpp",
            843,
            0,
            "unusedLocalClientNum == UNUSED_LOCAL_CLIENT_NUM\n\t%i, %i",
            unusedLocalClientNum,
            -1);
    return Com_GetServerDObj(handle);
}

void G_LoadAnimTreeInstances()
{
    for (int i = 0; i < 64; ++i)
        level_bgs.clientinfo[i].pXAnimTree = XAnimCreateTree(level_bgs.generic_human.tree.anims, (void *(__cdecl *)(int))Hunk_AllocXAnimServer);
    for (int i = 0; i < 8; ++i)
        g_scr_data.playerCorpseInfo[i].tree = XAnimCreateTree(level_bgs.generic_human.tree.anims, (void *(__cdecl *)(int))Hunk_AllocXAnimServer);
#if defined(KISAK_T4_ACTOR_RUNTIME)
    if (DB_IsT4CoopSession() || DB_HasGameplayCapability(MAP_CAPABILITY_HUMAN_ACTORS))
    {
        // Actor corpses use a profile-specific human tree owned by this server.
        XAnim_s *actorAnims = JSGActor_GetGenericHumanAnimTree();
        if (!actorAnims)
            Com_Error(ERR_DROP, "%s actor corpse animation tree '%s' was not captured",
                DB_IsT4CoopSession() ? "WaW" : "CoD4", "generic_human");
        for (int i = 0; i < ARRAY_COUNT(g_actorCorpseInfo); ++i)
        {
            g_actorCorpseInfo[i].tree = XAnimCreateTree(
                actorAnims,
                (void *(__cdecl *)(int))Hunk_AllocXAnimServer);
            if (!g_actorCorpseInfo[i].tree)
                Com_Error(ERR_DROP, "Could not allocate WaW actor corpse animation tree '%s'", "generic_human");
            g_actorCorpseInfo[i].entnum = -1;
        }
    }
#endif
}

void G_PrintAllFastFileErrors()
{
    if (!sv_mapname)
        MyAssertHandler(".\\game_mp\\g_main_mp.cpp", 973, 0, "%s", "sv_mapname");
    G_PrintFastFileErrors("code_post_gfx_mp");
    G_PrintFastFileErrors("common_mp");
    if (DB_IsT4CoopSession())
    {
        // T4 zones are owned by OpenAssetTools and are not registered as IW3
        // RawFile assets. Their load/parse errors are reported by the T4 zone
        // adapter, so the CoD4 per-fastfile error-log convention cannot query
        // the WaW gameplay zone here.
        Com_Printf(CON_CHANNEL_SERVER,
            "T4 co-op: skipped IW3 fastfile error RawFile lookup for OAT zone '%s'.\n",
            DB_GetMapSessionDescriptor().gameplayAssetZone.c_str());
        return;
    }
#if defined(KISAK_UNIFIED_T5_PROVIDER)
    if (T5GameplaySession::Active())
    {
        T5GameplaySession::Descriptor profile;
        std::string error;
        if (!T5GameplaySession::Describe(sv_mapname->current.string,profile,error) || !profile.gameplayZone)
            Com_Error(ERR_DROP,"T5 gameplay support zone is unavailable");
        G_PrintFastFileErrors(profile.gameplayZone);
        return;
    }
#endif
    if (DB_IsT4WorldWithIW3Gameplay())
    {
        const std::string &gameplayZone = DB_GetMapSessionDescriptor().gameplayAssetZone;
        if (gameplayZone.empty())
            Com_Error(ERR_DROP, "T4 IW3 gameplay session has no loaded support-zone name for fastfile diagnostics");
        G_PrintFastFileErrors(gameplayZone.c_str());
    }
    else
    {
        G_PrintFastFileErrors(sv_mapname->current.string);
    }
}

void __cdecl G_PrintFastFileErrors(const char *fastfile)
{
    RawFile *rawfile; // [esp+4h] [ebp-4h]

    if (!fastfile)
        MyAssertHandler(".\\game_mp\\g_main_mp.cpp", 957, 0, "%s", "fastfile");
    rawfile = DB_FindXAssetHeader(ASSET_TYPE_RAWFILE, fastfile).rawfile;
    if (!rawfile)
    {
        if (DB_IsT4CoopSession())
        {
            Com_PrintWarning(CON_CHANNEL_SERVER,
                "T4 co-op: IW3 fastfile error RawFile '%s' is not loaded; no IW3 error report is available.\n",
                fastfile);
            return;
        }
        MyAssertHandler(".\\game_mp\\g_main_mp.cpp", 960, 1, "%s", "rawfile");
        return;
    }
    if (rawfile->len)
    {
        Com_PrintError(CON_CHANNEL_ERROR, "There were errors when building fast file '%s'\n", fastfile);
        Com_PrintError(CON_CHANNEL_ERROR, (char *)rawfile->buffer);
    }
}

void __cdecl G_ShutdownGame(int32_t freeScripts)
{
    int32_t file; // [esp+0h] [ebp-4h]

    Com_Printf(CON_CHANNEL_SERVER, "==== ShutdownGame (%d) ====\n", freeScripts);
    if (level.logFile)
    {
        G_LogPrintf("ShutdownGame:\n");
        G_LogPrintf("------------------------------------------------------------\n");
        FS_FCloseFile(level.logFile);
    }
    bgs = 0;
    G_FreeEntities();
    G_FreeVehiclePaths();
    HudElem_DestroyAll();
#if defined(KISAK_T4_ACTOR_RUNTIME)
    if (DB_IsT4CoopSession())
        Path_Shutdown();
    Actor_ResetSpeciesNames();
#endif
#ifdef KISAK_UNIFIED_RUNTIME
    T4Path_Shutdown();
#endif
    if (Scr_IsSystemActive() && !level.savepersist)
        SV_FreeClientScriptPers();
    Scr_ShutdownSystem(1u, level.savepersist == 0);
    if (freeScripts)
    {
        Mantle_ShutdownAnims();
        GScr_FreeScripts();
        Scr_FreeScripts(1);
        G_FreeAnimTreeInstances();
        Com_FreeWeaponInfoMemory(1);
        Hunk_ClearToMarkLow(0);
    }
    for (file = 0; file < 1; ++file)
    {
        if (level.openScriptIOFileBuffers[file])
            Z_VirtualFree(level.openScriptIOFileBuffers[file]);
        level.openScriptIOFileBuffers[file] = 0;
        if (level.openScriptIOFileHandles[file])
            FS_FCloseFile(level.openScriptIOFileHandles[file]);
        level.openScriptIOFileHandles[file] = 0;
    }
    EntHandle::Shutdown();
    SV_track_shutdown();
#ifdef KISAK_UNIFIED_RUNTIME
	if (Dvar_GetInt("developer"))
		Com_Printf(CON_CHANNEL_SERVER,
			"Script teardown accounting: values=%u objects=%u refs=%u threads=%u memoryNodes=%d memoryBuckets=%d.\n",
			scrVarPub.numScriptValues, scrVarPub.numScriptObjects,
			scrVarPub.totalObjectRefCount, scrVarPub.numScriptThreads,
			scrMemTreeGlob.totalAlloc, scrMemTreeGlob.totalAllocBuckets);
#endif
}

int32_t G_FreeAnimTreeInstances()
{
#if defined(KISAK_T4_ACTOR_RUNTIME)
    Actor_PredictionShutdown();
#endif
    int32_t result; // eax
    int32_t i; // [esp+0h] [ebp-4h]
    int32_t ia; // [esp+0h] [ebp-4h]

    for (i = 0; i < 64; ++i)
    {
        if (level_bgs.clientinfo[i].pXAnimTree)
        {
            XAnimFreeTree(level_bgs.clientinfo[i].pXAnimTree, 0);
            level_bgs.clientinfo[i].pXAnimTree = 0;
        }
        result = i + 1;
    }
    for (ia = 0; ia < 8; ++ia)
    {
        result = 1244 * ia;
        if (g_scr_data.playerCorpseInfo[ia].tree)
        {
            XAnimFreeTree(g_scr_data.playerCorpseInfo[ia].tree, 0);
            result = 1244 * ia;
            g_scr_data.playerCorpseInfo[ia].tree = 0;
        }
    }
    return result;
}

void __cdecl SendScoreboardMessageToAllIntermissionClients()
{
    int32_t i; // [esp+4h] [ebp-4h]

    if (level.bUpdateScoresForIntermission)
    {
        for (i = 0; i < level.maxclients; ++i)
        {
            if (level.clients[i].sess.connected == CON_CONNECTED && level.clients[i].ps.pm_type == PM_INTERMISSION)
                SendScoreboard(&g_entities[i]);
        }
        level.bUpdateScoresForIntermission = 0;
    }
}

void __cdecl CalculateRanks()
{
    int32_t i; // [esp+0h] [ebp-4h]

    level.numConnectedClients = 0;
    level.numVotingClients = 0;
    for (i = 0; i < level.maxclients; ++i)
    {
        if (level.clients[i].sess.connected)
        {
            level.sortedClients[level.numConnectedClients++] = i;
            if (level.clients[i].sess.cs.team != TEAM_SPECTATOR && level.clients[i].sess.connected == CON_CONNECTED)
                ++level.numVotingClients;
        }
    }
    qsort(level.sortedClients, level.numConnectedClients, 4u, (int(__cdecl *)(const void *, const void *))SortRanks);
    level.bUpdateScoresForIntermission = 1;
}

int32_t __cdecl SortRanks(uint32_t *a, uint32_t *b)
{
    gclient_s *cb; // [esp+0h] [ebp-8h]
    gclient_s *ca; // [esp+4h] [ebp-4h]

    ca = &level.clients[*a];
    cb = &level.clients[*b];
    if (ca->sess.connected == CON_CONNECTING)
        return 1;
    if (cb->sess.connected == CON_CONNECTING)
        return -1;
    if (ca->sess.cs.team == TEAM_SPECTATOR && cb->sess.cs.team == TEAM_SPECTATOR)
    {
        if (ca >= cb)
            return ca > cb;
        else
            return -1;
    }
    else if (ca->sess.cs.team == TEAM_SPECTATOR)
    {
        return 1;
    }
    else if (cb->sess.cs.team == TEAM_SPECTATOR)
    {
        return -1;
    }
    else if (ca->sess.score <= cb->sess.score)
    {
        if (ca->sess.score >= cb->sess.score)
        {
            if (ca->sess.deaths >= cb->sess.deaths)
                return ca->sess.deaths > cb->sess.deaths;
            else
                return -1;
        }
        else
        {
            return 1;
        }
    }
    else
    {
        return -1;
    }
}

void __cdecl ExitLevel()
{
    int32_t i; // [esp+4h] [ebp-4h]
    int32_t ia; // [esp+4h] [ebp-4h]

    Cbuf_AddText(0, "map_rotate\n");
    level.teamScores[TEAM_AXIS] = 0;
    level.teamScores[TEAM_ALLIES] = 0;
    for (i = 0; i < g_maxclients->current.integer; ++i)
    {
        if (level.clients[i].sess.connected == CON_CONNECTED)
            level.clients[i].sess.score = 0;
    }
    for (ia = 0; ia < g_maxclients->current.integer; ++ia)
    {
        if (level.clients[ia].sess.connected == CON_CONNECTED)
            level.clients[ia].sess.connected = CON_CONNECTING;
    }
    G_LogPrintf("ExitLevel: executed\n");
}

void G_LogPrintf(const char *fmt, ...)
{
    char string[1024]; // [esp+10h] [ebp-818h] BYREF
    char *argptr; // [esp+410h] [ebp-418h]
    int32_t tens; // [esp+414h] [ebp-414h]
    char string2[1028]; // [esp+418h] [ebp-410h] BYREF
    int32_t min; // [esp+820h] [ebp-8h]
    int32_t sec; // [esp+824h] [ebp-4h]
    va_list va; // [esp+834h] [ebp+Ch] BYREF

    va_start(va, fmt);
    if (level.logFile)
    {
        _vsnprintf(string2, 0x400u, fmt, va);
        argptr = 0;
        min = level.time / 1000 / 60;
        tens = level.time / 1000 % 60 / 10;
        sec = level.time / 1000 % 60 % 10;
        Com_sprintf(string, 0x400u, "%3i:%i%i %s", min, tens, sec, string2);
        FS_Write(string, &string[strlen(string) + 1] - &string[1], level.logFile);
    }
}

void __cdecl CheckVote()
{
    const char *v0; // eax
    const char *v1; // eax
    const char *v2; // eax
    float v3; // [esp+8h] [ebp-20h]
    int32_t passCount; // [esp+24h] [ebp-4h]

    if (level.voteExecuteTime)
    {
        if (level.voteExecuteTime < level.time)
        {
            level.voteExecuteTime = 0;
            v0 = va("%s\n", level.voteString);
            Cbuf_AddText(0, v0);
        }
    }
    if (level.voteTime)
    {
        if (level.time - level.voteTime >= 0)
        {
            v3 = (double)(level.numVotingClients - (level.voteNo + level.voteYes)) * g_voteAbstainWeight->current.value;
            if (level.voteYes <= (int)(v3 + 0.4999999990686774f) + level.voteNo)
                goto LABEL_11;
        LABEL_9:
            v1 = va("%c \"GAME_VOTEPASSED\"", 101);
            SV_GameSendServerCommand(-1, SV_CMD_CAN_IGNORE, v1);
            level.voteExecuteTime = level.time + 3000;
        LABEL_13:
            level.voteTime = 0;
            SV_SetConfigstring(CS_VOTE_TIME, (char *)"");
            return;
        }
        passCount = level.numVotingClients / 2 + 1;
        if (level.voteYes >= passCount)
            goto LABEL_9;
        if (level.voteNo > level.numVotingClients - passCount)
        {
        LABEL_11:
            v2 = va("%c \"GAME_VOTEFAILED\"", 101);
            SV_GameSendServerCommand(-1, SV_CMD_CAN_IGNORE, v2);
            goto LABEL_13;
        }
    }
}

void __cdecl G_UpdateObjectiveToClients()
{
    objective_t *obj; // [esp+8h] [ebp-18h]
    int32_t team; // [esp+Ch] [ebp-14h]
    gentity_s *ent; // [esp+10h] [ebp-10h]
    int32_t clientNum; // [esp+14h] [ebp-Ch]
    int32_t objNum; // [esp+18h] [ebp-8h]
    playerState_s *ps; // [esp+1Ch] [ebp-4h]

    for (clientNum = 0; clientNum < level.maxclients; ++clientNum)
    {
        ent = &level.gentities[clientNum];
        if (ent->r.inuse)
        {
            if (!ent->client)
                MyAssertHandler(".\\game_mp\\g_main_mp.cpp", 1544, 0, "%s", "ent->client");
            ps = &ent->client->ps;
            team = ent->client->sess.cs.team;
            for (objNum = 0; objNum < MAX_OBJECTIVES; ++objNum)
            {
                obj = &level.objectives[objNum];
                if (obj->state != OBJST_EMPTY && (obj->teamNum == TEAM_FREE || obj->teamNum == team))
                    memcpy(&ps->objective[objNum], obj, sizeof(ps->objective[objNum]));
                else
                    ps->objective[objNum].state = OBJST_EMPTY;
            }
        }
    }
}

void __cdecl G_UpdateHudElemsToClients()
{
    gentity_s *ent; // [esp+0h] [ebp-8h]
    int32_t clientNum; // [esp+4h] [ebp-4h]

    for (clientNum = 0; clientNum < level.maxclients; ++clientNum)
    {
        ent = &level.gentities[clientNum];
        if (ent->r.inuse)
        {
            if (!ent->client)
                MyAssertHandler(".\\game_mp\\g_main_mp.cpp", 1575, 0, "%s", "ent->client");
            HudElem_UpdateClient(ent->client, ent->s.number, HUDELEM_UPDATE_ARCHIVAL_AND_CURRENT);
        }
    }
}

void __cdecl G_RunThink(gentity_s *ent)
{
    void(__cdecl * think)(gentity_s *); // [esp+0h] [ebp-8h]
    int32_t thinktime; // [esp+4h] [ebp-4h]

    if (ent->scripted && !ent->actor
        && (DB_IsT4CoopSession() || Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname"))
            || DB_IsIW4CampaignSession())
        && ent->s.eType != ET_SCRIPTMOVER
        && ent->s.eType != ET_PLANE
        && ent->s.eType != ET_PRIMARY_LIGHT)
        IW3Campaign_AnimScriptedThink(ent);

    thinktime = ent->nextthink;
    if (thinktime > 0 && thinktime <= level.time)
    {
        ent->nextthink = 0;
        think = entityHandlers[ent->handler].think;
        if (!think)
            Com_Error(ERR_DROP, "NULL ent->think");
        think(ent);
    }
}

void __cdecl DebugDumpAnims()
{
    if (g_dumpAnims->current.integer >= 0)
    {
        if (g_dumpAnims->current.integer >= 1024)
            MyAssertHandler(".\\game_mp\\g_main_mp.cpp", 1617, 1, "%s", "g_dumpAnims->current.integer < MAX_GENTITIES");
        SV_DObjDisplayAnim(&level.gentities[g_dumpAnims->current.integer], "server:\n");
    }
}

void __cdecl G_XAnimUpdateEnt(gentity_s *ent)
{
    while (ent->r.inuse && (ent->flags & 0x2000) == 0 && G_DObjUpdateServerTime(ent, 1))
        Scr_RunCurrentThreads();
}

void __cdecl TeamplayInfoMessage(gentity_s *ent)
{
    ent->client->ps.stats[STAT_IDENT_CLIENT_NUM] = -1;
}

void __cdecl CheckTeamStatus()
{
    gentity_s *ent; // [esp+0h] [ebp-8h]
    int32_t i; // [esp+4h] [ebp-4h]

    if (level.time - level.lastTeammateHealthTime > 0)
    {
        level.lastTeammateHealthTime = level.time;
        for (i = 0; i < g_maxclients->current.integer; ++i)
        {
            ent = &g_entities[i];
            if (ent->r.inuse)
            {
                if ((ent->client->ps.otherFlags & 2) == 0)
                    TeamplayInfoMessage(ent);
            }
        }
    }
}

void __cdecl G_RunFrame(int32_t levelTime)
{
    T5GameplayProfileScope<0> t5ProfileScope;
    trigger_info_t *v1; // ecx
    float dtime; // [esp+4h] [ebp-530h]
    gentity_s *other; // [esp+110h] [ebp-424h]
    trigger_info_t *trigger_info; // [esp+114h] [ebp-420h]
    uint8_t index; // [esp+11Bh] [ebp-419h]
    uint8_t entIndex[MAX_GENTITIES + 4];
    gentity_s *ent; // [esp+524h] [ebp-10h]
    int32_t bMoreTriggered; // [esp+528h] [ebp-Ch]
    int32_t i; // [esp+52Ch] [ebp-8h]
    int32_t entnum; // [esp+530h] [ebp-4h]

    PROF_SCOPED("G_RunFrame");
    SV_CheckThread();
    ++level.framenum;
    level.previousTime = level.time;
    level.time = levelTime;
    level.frametime = levelTime - level.previousTime;
#if defined(KISAK_UNIFIED_T5_PROVIDER)
    // Opt-in local validation uses the ordinary entity allocator and linker.
    // The probe has no model, contents, script or network authority.
    static const bool snapshotProbe=std::getenv("JSG_T5_SNAPSHOT_TEST")!=nullptr;
    if(snapshotProbe && SV_T5LocalVisibilityActive() && JSG_T5IsGameplayWorld())
    {
        using namespace T5SnapshotProbe;
        static const void *world=nullptr;
        static int next=0,lastTime=-1;
        const void *current=JSG_T5GameplayWorldIdentity();
        if(current!=world || levelTime<lastTime)
        {
            world=current; entity=removed=stage=-1; next=0;
        }
        lastTime=levelTime;
        if(g_entities[0].r.inuse && g_entities[0].client &&
           g_entities[0].client->sess.connected==CON_CONNECTED && levelTime>=next && stage<5)
        {
            if(stage<0)
            {
                auto *e=G_Spawn();
                G_SetOrigin(e,g_entities[0].client->ps.origin);
                e->s.eType=ET_GENERAL;
                SV_LinkEntity(e);
                entity=e->s.number; stage=0;
            }
            else if(stage<4)
            {
                ++stage;
                auto &e=g_entities[entity];
                e.r.svFlags=stage==1 || stage>=3?1:0;
                e.r.clientMask[0]=stage>=2?1:0;
                if(stage==3) e.r.broadcastTime=levelTime+500;
            }
            else
            {
                removed=entity; G_FreeEntity(&g_entities[entity]); entity=-1; stage=5;
            }
            ++serial; next=levelTime+1000;
            Com_Printf(CON_CHANNEL_SERVER,"T5 snapshot probe stage=%d entity=%d removed=%d.\n",stage,entity,removed);
        }
    }
#endif
    if (DB_IsIW3CampaignSession())
        G_ProcessIW3CampaignPendingParticipantSpawns();
#if defined(KISAK_T4_ACTOR_RUNTIME)
    if (DB_IsT4CoopSession())
        G_UpdateActorCorpses();
#endif
    if (DB_IsT4CoopSession()) T4Coop_CheckMissionFailure();
    if (Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname")))
        GScr_CheckIW3CampaignMissionFailure();
    if (DB_IsIW4CampaignSession())
        GScr_CheckIW4CampaignMissionFailure();
    level_bgs.time = levelTime;
    level_bgs.latestSnapshotTime = levelTime;
    level_bgs.frametime = levelTime - level.previousTime;
    iassert(bgs == 0);
    bgs = &level_bgs;
    iassert(level.frametime >= 0);
    GScr_RunPlayerAnimScriptEvents();
    ent = g_entities;
    i = 0;
    while (i < level.maxclients)
    {
        if (ent->r.inuse)
        {
            iassert(ent->client);
            if (!ent->client->noclip)
                G_TouchTriggers(ent);
        }
        ++i;
        ++ent;
    }

    {
        PROF_SCOPED("G_XAnimUpdate");
        ent = g_entities;
        i = 0;
        while (i < level.num_entities)
        {
            if (ent->r.inuse)
            {
                dtime = (double)level.frametime * EQUAL_EPSILON;
                SV_DObjInitServerTime(ent, dtime);
            }
            ++i;
            ++ent;
        }
    }

    memset(entIndex, 0, MAX_GENTITIES);
    index = 0;
    {
        PROF_SCOPED("G_TriggerChecks");
        iassert(level.currentTriggerListSize == 0);

        Com_Memcpy((char *)level.currentTriggerList, (char *)level.pendingTriggerList, 12 * level.pendingTriggerListSize);
        level.currentTriggerListSize = level.pendingTriggerListSize;
        level.pendingTriggerListSize = 0;
        do
        {
            bMoreTriggered = 0;
            ++index;
            for (i = 0; i < level.currentTriggerListSize; ++i)
            {
                trigger_info = &level.currentTriggerList[i];
                entnum = trigger_info->entnum;
                ent = &g_entities[entnum];
                if (ent->useCount == trigger_info->useCount)
                {
                    if (!ent->r.inuse)
                        MyAssertHandler(".\\game_mp\\g_main_mp.cpp", 1930, 0, "%s", "ent->r.inuse");
                    other = &g_entities[trigger_info->otherEntnum];
                    if (other->useCount == trigger_info->otherUseCount)
                    {
                        if (!other->r.inuse)
                            MyAssertHandler(".\\game_mp\\g_main_mp.cpp", 1934, 0, "%s", "other->r.inuse");
                        if (entIndex[entnum] == index)
                        {
                            bMoreTriggered = 1;
                            continue;
                        }
                        entIndex[entnum] = index;
                        Scr_AddEntity(other);
                        Scr_Notify(ent, scr_const.trigger, 1u);
                    }
                }
                --level.currentTriggerListSize;
                --i;
                v1 = &level.currentTriggerList[level.currentTriggerListSize];
                *(uint32_t *)&trigger_info->entnum = *(uint32_t *)&v1->entnum;
                trigger_info->useCount = v1->useCount;
                trigger_info->otherUseCount = v1->otherUseCount;
            }
            {
                PROF_SCOPED("G_TriggerCheckScripts");
                Scr_RunCurrentThreads();
            }
        } while (bMoreTriggered);

        iassert(level.currentTriggerListSize == 0);
    }

    if (Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname")))
        GScr_ProcessIW3CampaignCommandNotifies();

    ent = g_entities;
    i = 0;
    while (i < level.maxclients)
    {
        if (ent->r.inuse)
            G_ClientDoPerFrameNotifies(ent);
        ++i;
        ++ent;
    }

    {
        PROF_SCOPED("G_XAnimUpdate");
        ent = g_entities;
        i = 0;
        while (i < level.num_entities)
        {
            G_XAnimUpdateEnt(ent);
            ++i;
            ++ent;
        }
    }

    Scr_IncTime();
    SV_ResetSkeletonCache();
    {
        PROF_SCOPED("G_RunFrameForEntity");
        if (level.currentEntityThink != -1)
            MyAssertHandler(".\\game_mp\\g_main_mp.cpp", 1984, 0, "%s", "level.currentEntityThink == -1");
        ent = g_entities;
        level.currentEntityThink = 0;
        while (level.currentEntityThink < level.num_entities)
        {
            if (ent->r.inuse)
                G_RunFrameForEntity(ent);
            ++level.currentEntityThink;
            ++ent;
        }
        level.currentEntityThink = -1;
    }
    G_T4Barrels_RunFrame();
    G_T4Flame_RunFrame();
    {
        PROF_SCOPED("G_UpdateObjectiveToClients");
        G_UpdateObjectiveToClients();
    }
    {
        PROF_SCOPED("G_UpdateHudElemsToClients");
        G_UpdateHudElemsToClients();
    }
    {
        PROF_SCOPED("ClientEndFrame");
        ent = g_entities;
        i = 0;
        while (i < level.maxclients)
        {
            if (ent->r.inuse)
            {
                bcassert(i, MAX_CLIENTS);
                iassert(level_bgs.clientinfo[i].infoValid);
                iassert(ent->client - level.clients == i);

                ClientEndFrame(ent);
            }
            ++i;
            ++ent;
        }
    }
    G_T5NativeRunFrame();
    CheckTeamStatus();
    if (g_oldVoting->current.enabled)
        CheckVote();
    SendScoreboardMessageToAllIntermissionClients();
    if (g_listEntity->current.enabled)
    {
        for (i = 0; i < level.num_entities; ++i)
        {
            Com_Printf(CON_CHANNEL_SERVER, "%4i: %s\n", i, SL_ConvertToString(g_entities[i].classname));
        }
        Dvar_SetBool((dvar_s *)g_listEntity, 0);
    }
    if (level.registerWeapons)
        SaveRegisteredWeapons();
    if (level.bRegisterItems)
        SaveRegisteredItems();
    DebugDumpAnims();
    if (bgs != &level_bgs)
        MyAssertHandler(".\\game_mp\\g_main_mp.cpp", 2043, 0, "%s\n\t(bgs) = %p", "(bgs == &level_bgs)", bgs);
    bgs = 0;
    ShowEntityInfo();
    if (level.campaignLoading == IW3_CAMPAIGN_LOADING_LEVEL
        && level.framenum > level.campaignLoadingStartFrame)
    {
        // SP runs the authored map main and one full frame before ending its
        // loading window. In unified MP the authored main is deferred until
        // ClientBegin, so the frame in which it starts is not that full frame.
        Scr_SetLoading(0);
        level.campaignLoading = IW3_CAMPAIGN_LOADING_DONE;
    }
}

void __cdecl G_ClientDoPerFrameNotifies(gentity_s *ent)
{
    WeaponDef *WeaponDef; // eax
    bool v2; // al
    bool IsSprinting; // al
    bool previouslySprinting; // [esp-Ch] [ebp-14h]
    uint16_t sprint_begin; // [esp-8h] [ebp-10h]
    uint16_t sprint_end; // [esp-4h] [ebp-Ch]
    gclient_s *client; // [esp+4h] [ebp-4h]

    if (!ent)
        MyAssertHandler(".\\game_mp\\g_main_mp.cpp", 1649, 0, "%s", "ent");
    client = ent->client;
    if (!client)
        MyAssertHandler(".\\game_mp\\g_main_mp.cpp", 1653, 0, "%s", "client");
    if (client->sess.connected == CON_DISCONNECTED)
        MyAssertHandler(".\\game_mp\\g_main_mp.cpp", 1654, 0, "%s", "client->sess.connected != CON_DISCONNECTED");
    if (client->ps.weapon != client->lastWeapon)
    {
        WeaponDef = BG_GetWeaponDef(client->ps.weapon);
        Scr_AddString((char *)WeaponDef->szInternalName);
        Scr_Notify(ent, scr_const.weapon_change, 1u);
        client->lastWeapon = client->ps.weapon;
    }
    if (client->ps.weaponstate == WEAPON_FIRING && client->ps.pm_type < PM_DEAD)
        v2 = DoPerFrameNotify(ent, 1, client->previouslyFiring, scr_const.begin_firing, scr_const.end_firing);
    else
        v2 = DoPerFrameNotify(ent, 0, client->previouslyFiring, scr_const.begin_firing, scr_const.end_firing);
    client->previouslyFiring = v2;
    client->previouslyUsingNightVision = DoPerFrameNotify(
        ent,
        (client->ps.weapFlags & 0x40) != 0,
        client->previouslyUsingNightVision,
        scr_const.night_vision_on,
        scr_const.night_vision_off);
    sprint_end = scr_const.sprint_end;
    sprint_begin = scr_const.sprint_begin;
    previouslySprinting = client->previouslySprinting;
    IsSprinting = PM_IsSprinting(&client->ps);
    client->previouslySprinting = DoPerFrameNotify(ent, IsSprinting, previouslySprinting, sprint_begin, sprint_end);
}

bool __cdecl DoPerFrameNotify(
    gentity_s *ent,
    bool isCurrently,
    bool wasPreviously,
    uint16_t begin,
    uint16_t end)
{
    if (isCurrently == wasPreviously)
        return wasPreviously;
    if (isCurrently)
        Scr_Notify(ent, begin, 0);
    else
        Scr_Notify(ent, end, 0);
    return isCurrently;
}

void ShowEntityInfo()
{
#ifndef DEDICATED
    const char *EntityTypeName; // eax
    float origin[3]; // [esp+14h] [ebp-18h] BYREF
    const char *text; // [esp+20h] [ebp-Ch]
    gentity_s *ent; // [esp+24h] [ebp-8h]
    int32_t i; // [esp+28h] [ebp-4h]

    if (g_entinfo->current.integer)
    {
        ent = g_entities;
        i = 0;
        while (1)
        {
            if (i >= level.num_entities)
                break;
            if (ent->s.eType < ET_EVENTS && ent->r.inuse && ent->r.linked)
            {
                if (ent->s.eType == ET_ITEM)
                {
                    ShowEntityInfo_Items(ent);
                }
                else
                {
                    origin[0] = ent->r.currentOrigin[0];
                    origin[1] = ent->r.currentOrigin[1];
                    origin[2] = ent->r.currentOrigin[2];
                    EntityTypeName = G_GetEntityTypeName(ent);
                    text = va("#%i; \"%s\"", i, EntityTypeName);
                    CL_AddDebugString(origin, colorWhiteFaded, 0.5, (char *)text, 1, 1);
                    origin[2] = origin[2] - 10.0;
                    text = va("ground: #%i", ent->s.groundEntityNum);
                    CL_AddDebugString(origin, colorWhiteFaded, 0.5, (char *)text, 1, 1);
                }
            }
            ++i;
            ++ent;
        }
    }
#else
    return;
#endif
}

void __cdecl ShowEntityInfo_Items(gentity_s *ent)
{
    WeaponDef *weapDef; // [esp+14h] [ebp-18h]
    char *text; // [esp+18h] [ebp-14h]
    float origin[3]; // [esp+1Ch] [ebp-10h] BYREF
    int32_t idx; // [esp+28h] [ebp-4h]

    if (!ent)
        MyAssertHandler(".\\game_mp\\g_main_mp.cpp", 1678, 0, "%s", "ent");
    if (ent == (gentity_s *)-436)
        MyAssertHandler(".\\game_mp\\g_main_mp.cpp", 1679, 0, "%s", "ent->item");
    origin[0] = ent->r.currentOrigin[0];
    origin[1] = ent->r.currentOrigin[1];
    origin[2] = ent->r.currentOrigin[2] - -4.0f * 0.5f;
    for (idx = 0; idx < 2; ++idx)
    {
        if (ent->item[idx].index)
        {
            weapDef = BG_GetWeaponDef(ent->item[idx].index);
            text = va("%s (%i + %i)", weapDef->szInternalName, ent->item[idx].clipAmmoCount, ent->item[idx].ammoCount);
            CL_AddDebugString(origin, colorRedFaded, 0.30000001f, text, 1, 1);
            origin[2] = origin[2] + -4.0f;
        }
    }
}

void __cdecl G_RunFrameForEntity(gentity_s *ent)
{

    iassert(ent->r.inuse);

    if (ent->processedFrame != level.framenum)
    {
        ent->processedFrame = level.framenum;
        G_RunSoundWait(ent);
        if (ent->tagInfo)
        {
            iassert(ent->tagInfo->parent);
            G_RunFrameForEntity(ent->tagInfo->parent);
        }

        iassert(((ent->r.svFlags & ((1 << 1) | (1 << 2))) != ((1 << 1) | (1 << 2))));
        iassert(ent->r.maxs[0] >= ent->r.mins[0]);
        iassert(ent->r.maxs[1] >= ent->r.mins[1]);
        iassert(ent->r.maxs[2] >= ent->r.mins[2]);

        if ((ent->s.lerp.eFlags & 0x10000) != 0 && level.time > ent->s.time2)
            goto LABEL_18;

        if (level.time - ent->eventTime > 300)
        {
            if (ent->freeAfterEvent)
            {
            LABEL_18:
                G_FreeEntity(ent);
                return;
            }
            if (ent->unlinkAfterEvent)
            {
                ent->unlinkAfterEvent = 0;
                SV_UnlinkEntity(ent);
            }
        }
        if (!ent->freeAfterEvent)
        {
            switch (ent->s.eType)
            {
            case ET_MISSILE:
                G_RunMissile(ent);
                return;
            case ET_ITEM:
                if (ent->tagInfo)
                {
                    G_GeneralLink(ent);
                    G_RunThink(ent);
                    return;
                }
            LABEL_33:
                G_RunItem(ent);
                return;
            case ET_PLAYER_CORPSE:
                G_RunCorpse(ent);
                return;
            case ET_T4_ACTOR_CORPSE:
                // Campaign corpses hold the actor's final position, or
                // retain its ragdoll trajectory for client simulation.
                // G_RunItem would apply gravity to a clone with no ground entity.
                if (DB_IsIW3CampaignSession() || DB_IsT4CoopSession())
                {
                    if (ent->tagInfo)
                        G_GeneralLink(ent);
                    G_RunThink(ent);
                    return;
                }
                break;
            }
            if (ent->physicsObject)
                goto LABEL_33;
            if (ent->s.eType == ET_SCRIPTMOVER || ent->s.eType == ET_PLANE || ent->s.eType == ET_PRIMARY_LIGHT)
            {
                G_RunMover(ent);
            }
            else if (ent->client)
            {
                G_RunClient(ent);
            }
            else
            {
                if (ent->s.eType == ET_GENERAL)
                {
                    if (ent->tagInfo)
                        G_GeneralLink(ent);
                }
                G_RunThink(ent);
            }
        }
    }
}

void __cdecl G_TraceCapsule(
    trace_t *results,
    const float *start,
    const float *mins,
    const float *maxs,
    const float *end,
    int32_t passEntityNum,
    int32_t contentmask)
{
#if defined(KISAK_MP) && defined(KISAK_UNIFIED_T5_PROVIDER)
    if (JsgWorldTrace::Try(results,start,mins,maxs,end,passEntityNum,contentmask)) return;
#endif
    IgnoreEntParams ignoreEntParams; // [esp+0h] [ebp-Ch] BYREF

    SV_SetupIgnoreEntParams(&ignoreEntParams, passEntityNum);
    SV_Trace(results, (float*)start, (float *)mins, (float *)maxs, (float *)end, &ignoreEntParams, contentmask, 0, 0, 0);
}

int32_t __cdecl G_TraceCapsuleComplete(
    float *start,
    float *mins,
    float *maxs,
    float *end,
    int32_t passEntityNum,
    int32_t contentmask)
{
    return SV_TracePassed(start, mins, maxs, end, passEntityNum, ENTITYNUM_NONE, contentmask, 0, 0, 0);
}

void __cdecl G_LocationalTrace(
    trace_t *results,
    float *start,
    float *end,
    int32_t passEntityNum,
    int32_t contentmask,
    uint8_t *priorityMap)
{
    IgnoreEntParams ignoreEntParams; // [esp+0h] [ebp-Ch] BYREF

    SV_SetupIgnoreEntParams(&ignoreEntParams, passEntityNum);
    SV_Trace(
        results,
        start,
        (float *)vec3_origin,
        (float *)vec3_origin,
        end,
        &ignoreEntParams,
        contentmask,
        1,
        priorityMap,
        1);
}

void __cdecl G_LocationalTraceAllowChildren(
    trace_t *results,
    float *start,
    float *end,
    int32_t passEntityNum,
    int32_t contentmask,
    uint8_t *priorityMap)
{
    IgnoreEntParams ignoreEntParams; // [esp+0h] [ebp-Ch] BYREF

    SV_SetupIgnoreEntParams(&ignoreEntParams, passEntityNum);
    ignoreEntParams.ignoreChildren = 0;
    SV_Trace(
        results,
        start,
        (float *)vec3_origin,
        (float *)vec3_origin,
        end,
        &ignoreEntParams,
        contentmask,
        1,
        priorityMap,
        1);
}

int32_t __cdecl G_LocationalTracePassed(
    float *start,
    float *end,
    int32_t passEntityNum,
    int32_t passEntityNum1,
    int32_t contentmask,
    uint8_t *priorityMap)
{
    return SV_TracePassed(
        start,
        (float *)vec3_origin,
        (float *)vec3_origin,
        end,
        passEntityNum,
        passEntityNum1,
        contentmask,
        1,
        priorityMap,
        1);
}

void __cdecl G_SightTrace(int32_t *hitNum, float *start, float *end, int32_t passEntityNum, int32_t contentmask)
{
    SV_SightTrace(hitNum, start, (float *)vec3_origin, (float *)vec3_origin, end, passEntityNum, ENTITYNUM_NONE, contentmask);
}

void __cdecl G_AddDebugString(const float *xyz, const float *color, float scale, const char *text, int32_t duration)
{
    CL_AddDebugString(xyz, color, scale, text, 1, duration);
}

bool __cdecl OnSameTeam(struct gentity_s *ent1, struct gentity_s *ent2)
{
    if (!ent1->client || !ent2->client)
        return 0;
    if (ent1->client->sess.cs.team != TEAM_FREE)
        return ent1->client->sess.cs.team == ent2->client->sess.cs.team;
    return 0;
}

// KISAK: the bgame callbacks, with the exact signatures bgs_t declares, so
// the calls through level_bgs match the callee's type.
XModel *__cdecl G_BgGetXModel(const char *name)
{
    return SV_XModelGet(const_cast<char *>(name));
}

void __cdecl G_BgCreateDObj(DObjModel_s *dobjModels, uint16_t numModels, XAnimTree_s *tree, int32_t handle,
    int32_t localClientNum, clientInfo_t *)
{
    G_CreateDObj(dobjModels, numModels, tree, static_cast<uint32_t>(handle), localClientNum);
}
