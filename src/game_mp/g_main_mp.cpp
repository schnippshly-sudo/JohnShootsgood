#ifndef KISAK_MP
#error This File is MultiPlayer Only
#endif

#include <universal/q_shared.h>
#ifdef KISAK_UNIFIED_RUNTIME
#include "t4_path_data.h"
#endif
#include "g_main_mp.h"
#include "g_animscripted_mp.h"
#if defined(KISAK_T4_ACTOR_RUNTIME)
#include "actor_runtime/game_mp/actor_mp.h"
#include "actor_runtime/game/actor_threat.h"
#endif
#include <game/g_vehicle_path.h>
#include <game/g_bsp.h>
#if defined(KISAK_T4_ACTOR_RUNTIME)
#include "actor_runtime/game/actor_animapi.h"
#include "actor_runtime/game/actor_fields.h"
#include "actor_runtime/game/actor_dvars.h"
#include "actor_runtime/game/actor_corpse.h"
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

#include <game/game_public.h>

#include <server/sv_game.h>
#include <server/sv_world.h>

#include <script/scr_const.h>
#include <script/scr_main.h>
#include <script/scr_memorytree.h>
#include <script/scr_variable.h>
#include <script/scr_vm.h>

#include <qcommon/cmd.h>
#include <qcommon/mem_track.h>
#include <qcommon/threads.h>
#include <xanim/dobj.h>
#include <xanim/dobj_utils.h>

#include <universal/com_files.h>
#include <universal/com_math.h>
#include <universal/com_sndalias.h>
#include <universal/profile.h>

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
    return 12676;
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
static cmd_function_s s_iw3CampaignMeleeTestCommand;
static bool s_iw3CampaignMeleeTestCommandRegistered;
static cmd_function_s s_iw3CampaignVehicleDumpCommand;
static bool s_iw3CampaignVehicleDumpCommandRegistered;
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
    if (!Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname")))
    {
        Com_Printf(CON_CHANNEL_SERVER, "JSG campaign vehicle dump unavailable: this map is not CoD4 campaign co-op.\n");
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

        const uint32_t packedTeam = static_cast<uint32_t>(ent->s.lerp.u.vehicle.teamAndOwnerIndex);
        const char *modelName = ent->model ? SL_ConvertToString(G_ModelName(ent->model)) : "<none>";
        ++vehicleCount;
        Com_Printf(CON_CHANNEL_SERVER,
            "JSG campaign vehicle ent=%d target='%s' classname='%s' eType=%d packedTeam=%u owner=%u scriptTeam=%d moveState=%d info=%d speed=%.1f targetEnt=%d origin=(%.1f %.1f %.1f) model='%s'.\n",
            entnum, targetname,
            ent->classname ? SL_ConvertToString(ent->classname) : "<none>",
            ent->s.eType, packedTeam & 3u, packedTeam >> 2,
            ent->scr_vehicle->team, ent->scr_vehicle->moveState, ent->scr_vehicle->infoIdx,
            ent->scr_vehicle->speed, ent->scr_vehicle->targetEnt,
            ent->r.currentOrigin[0], ent->r.currentOrigin[1], ent->r.currentOrigin[2], modelName);
    }
    Com_Printf(CON_CHANNEL_SERVER, "JSG campaign vehicle dump end: vehicles=%u.\n", vehicleCount);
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
    Com_Printf(CON_CHANNEL_SERVER, "JSG actor dump begin: map '%s', entities %d.\n",
        Dvar_GetString("mapname"), level.num_entities);

    for (int entnum = 0; entnum < level.num_entities; ++entnum)
    {
        gentity_s *ent = &level.gentities[entnum];
        if (!ent->r.inuse)
            continue;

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
                "JSG actor ent=%d hp=%d team=%d class='%s' target='%s' state=%d sub=%d level=%u move=%d legsAnim=%d legsTimer=%d legsDuration=%d origin=(%.1f %.1f %.1f) model='%s' dobj=%d tree=%d attachments=%u hide=(%08x %08x %08x %08x) parts=(%08x %08x %08x %08x).\n",
                entnum, ent->health, ent->s.lerp.u.actor.team, classname, targetname,
                currentState, subState, stateLevel, ent->actor->moveMode,
                ent->actor->legsAnim, ent->actor->legsTimer, ent->actor->legsAnimDuration,
                ent->r.currentOrigin[0], ent->r.currentOrigin[1], ent->r.currentOrigin[2],
                model && model->name ? model->name : "<none>",
                obj != nullptr, obj && DObjGetTree(obj) != nullptr,
                attachmentCount,
                obj ? obj->hidePartBits[0] : 0, obj ? obj->hidePartBits[1] : 0,
                obj ? obj->hidePartBits[2] : 0, obj ? obj->hidePartBits[3] : 0,
                ent->s.partBits[0], ent->s.partBits[1], ent->s.partBits[2], ent->s.partBits[3]);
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

    Com_Printf(CON_CHANNEL_SERVER, "JSG actor dump end: live=%u corpses=%u.\n", actorCount, corpseCount);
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

void __cdecl G_InitGame(int32_t levelTime, int32_t randomSeed, int32_t restart, int32_t savepersist)
{
    com_parse_mark_t *v4; // edx
    char serverinfo[1028]; // [esp+4h] [ebp-810h] BYREF
    int32_t file; // [esp+408h] [ebp-40Ch]
    char buffer[1024]; // [esp+40Ch] [ebp-408h] BYREF
    int32_t i; // [esp+810h] [ebp-4h]

    if (!Sys_IsMainThread())
        MyAssertHandler(".\\game_mp\\g_main_mp.cpp", 992, 0, "%s", "Sys_IsMainThread()");
    Com_Printf(CON_CHANNEL_SERVER, "------- Game Initialization -------\n");
    Com_Printf(CON_CHANNEL_SERVER, "gamename: %s\n", "KisakCoD4");
    Com_Printf(CON_CHANNEL_SERVER, "gamedate: %s\n", __DATE__);
    Swap_Init();
    EntHandle::Init();
    memset((uint8_t *)&level, 0, sizeof(level));
    if (Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname")))
        level.campaignLoading = IW3_CAMPAIGN_LOADING_LEVEL;
#if defined(KISAK_T4_ACTOR_RUNTIME)
    s_t4DebugViewRestoreValid = false;
#endif
    GScr_ResetIW3CampaignLevelMain();
    GScr_ClearIW3CampaignCommandNotifies();
    Cmd_UnregisterAllNotifications();
    G_InitSentients();
#if defined(KISAK_T4_ACTOR_RUNTIME)
    if (G_SessionUsesActorRuntime())
    {
        if (!s_t4ActorDumpCommandRegistered)
        {
            Cmd_AddCommandInternal("jsg_actor_dump", G_DumpT4Actors_f, &s_t4ActorDumpCommand);
            s_t4ActorDumpCommandRegistered = true;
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
        G_InitActors();
        Actor_InitThreatBiasGroups();
    }
#endif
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
    if (Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname")))
    {
        // Campaign maps do not run the MP gametype's setmapcenter script.
        // The client clears its network origin center on every gamestate, so
        // carrying the prior MP map's center across a campaign map load
        // decodes actor and vehicle snapshots at unrelated world positions.
        static float campaignMapCenter[3] = { 0.0f, 0.0f, 0.0f };
        SV_SetMapCenter(campaignMapCenter);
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
    level_bgs.GetXModel = (XModel * (__cdecl *)(const char *))SV_XModelGet;
    level_bgs.CreateDObj = (void(__cdecl *)(DObjModel_s *, uint16_t, XAnimTree_s *, int, int, clientInfo_t *))G_CreateDObj;
    level_bgs.AttachWeapon = 0;
    level_bgs.GetDObj = G_GetDObj;
    level_bgs.SafeDObjFree = G_SafeDObjFree;
    level_bgs.AllocXAnim = (void *(__cdecl *)(int))Hunk_AllocXAnimServer;
    level_bgs.anim_user = 1;
    if (*(_BYTE *)g_log->current.integer)
    {
        if (g_logSync->current.enabled)
            FS_FOpenFileByMode((char *)g_log->current.integer, &level.logFile, FS_APPEND_SYNC);
        else
            FS_FOpenFileByMode((char *)g_log->current.integer, &level.logFile, FS_APPEND);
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

    if (!restart)
    {
        memset(&bgs->animScriptData, 0, sizeof(animScriptData_t));
        bgs->animScriptData.soundAlias = G_FindAnimScriptSoundAlias;
        bgs->animScriptData.playSoundAlias = G_AnimScriptSound;
        GScr_LoadScripts();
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
        // Script functions are compiled before the T4 path graph is copied.
        // Bind their handles only after Path_Init has created the live nodes.
        if (DB_IsT4CoopSession())
            T4Coop_BindTraversalScriptsToPathNodes();
#endif
    }
#endif

    G_ParseHitLocDmgTable();
    BG_LoadPenetrationDepthTable();
    G_InitVehiclePaths();
    G_VehiclesInit(restart);
    G_InitTurrets();
    G_InitTargetsMP();
    G_SpawnEntitiesFromString();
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
    if (!DB_IsT4CoopSession() && !iw3CampaignCoop)
        Scr_LoadGameType();
    if (DB_IsT4WorldWithIW3Gameplay())
        Com_Printf(CON_CHANNEL_SERVER, "T4 DM gameplay scripts: CoD4 gametype loaded; loading map script.\n");
    if (iw3CampaignCoop)
    {
        Com_Printf(CON_CHANNEL_SERVER,
            "CoD4 campaign retail map main is deferred until ClientConnect initializes the player before gamestate.\n");
    }
    else
    {
        Scr_LoadLevel();
    }
    if (iw3CampaignCoop)
        Com_Printf(CON_CHANNEL_SERVER, "CoD4 campaign map scripts compiled and awaiting player initialization.\n");
    if (DB_IsT4CoopSession())
        GScr_StartupT4BotWarfare();
    if (DB_IsT4CoopSession())
        Com_Printf(CON_CHANNEL_SERVER, "T4 co-op game init: retail map startup returned to G_InitGame.\n");
    if (DB_IsT4WorldWithIW3Gameplay())
        Com_Printf(CON_CHANNEL_SERVER, "T4 DM gameplay scripts: map script load complete; starting CoD4 gametype.\n");
    // WaW's SP/co-op startup loads CodeCallback_StartGameType but does not
    // invoke it. The map main owns Zombies initialization; only IW3 MP runs
    // the competitive gametype startup callback here.
    if (!DB_IsT4CoopSession() && !iw3CampaignCoop)
        Scr_StartupGameType();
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
    if (DB_IsIW3CampaignSession())
    {
        Dvar_RegisterBool("hud_gasMaskOverlay", 0, DVAR_SAVED,
            "Signals the original FacemaskOverlay HUD menu to draw, controlled by campaign script.");
        Dvar_RegisterBool("iw3_campaignIntroDiagnostics", false, DVAR_NOFLAG,
            "Trace original IW3 campaign player loadout, weapon animation, and player-link initialization.");
        Dvar_RegisterBool("iw3_campaignDialogueDiagnostics", false, DVAR_NOFLAG,
            "Trace CoD4 campaign dialogue alias delivery, playback, completion, and subtitles.");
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
    g_fogColorReadOnly = Dvar_RegisterColor(
        "g_fogColorReadOnly",
        1.0f,
        0.0f,
        0.0f,
        1.0f,
        DVAR_ROM | DVAR_CHEAT | DVAR_TEMP | DVAR_SAVED,
        "Fog color that was set in the most recent call to \"setexpfog\"");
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
        && Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname"))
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
#if defined(KISAK_T4_ACTOR_RUNTIME)
    if (DB_IsT4CoopSession())
        G_UpdateActorCorpses();
#endif
    if (DB_IsT4CoopSession()) T4Coop_CheckMissionFailure();
    if (Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname")))
        GScr_CheckIW3CampaignMissionFailure();
    level_bgs.time = levelTime;
    level_bgs.latestSnapshotTime = levelTime;
    level_bgs.frametime = levelTime - level.previousTime;
    iassert(bgs == 0);
    bgs = &level_bgs;
    iassert(level.frametime >= 0);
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

const dvar_s *ShowEntityInfo()
{
#ifndef DEDICATED
    const dvar_s *result; // eax
    const char *EntityTypeName; // eax
    float origin[3]; // [esp+14h] [ebp-18h] BYREF
    const char *text; // [esp+20h] [ebp-Ch]
    gentity_s *ent; // [esp+24h] [ebp-8h]
    int32_t i; // [esp+28h] [ebp-4h]

    result = g_entinfo;
    if (g_entinfo->current.integer)
    {
        ent = g_entities;
        i = 0;
        while (1)
        {
            result = (const dvar_s *)i;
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
    return result;
#else
    return NULL;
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
