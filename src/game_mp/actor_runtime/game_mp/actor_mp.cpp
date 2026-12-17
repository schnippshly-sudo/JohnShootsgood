#include "actor_mp.h"
#include <universal/com_files.h>
#include <game_mp/g_main_mp.h>
#include <game_mp/iw3_campaign_coop.h>
#include <game_mp/g_utils_mp.h>
#include "../game/actor_spawner.h"
#include "../game/actor_orientation.h"
#include "../game/g_actor_prone.h"
#include "../game/actor_lookat.h"
#include <server/sv_world.h>
#include <script/scr_stringlist.h>
#include <script/scr_animtree.h>
#include <xanim/dobj.h>
#include <xanim/xanim.h>
#include <script/scr_vm.h>
#include <script/scr_evaluate.h>
#include <script/scr_variable.h>
#include <script/scr_const.h>
#include "g_spawn_mp.h"
#include "../game/actor_state.h"
#include <universal/com_memory.h>
#include "../game/actor_senses.h"
#include "../game/actor_events.h"
#include "../game/actor_navigation.h"
#include "../game/actor_exposed.h"
#include "g_combat_mp.h"
#include "g_active_mp.h"
#include <server/sv_game.h>
#include <server_mp/server_mp.h>
#include "../game/actor_corpse.h"
#include <game/bullet.h>
#include "g_misc_mp.h"
#include "../game/g_debug.h"
#include <universal/com_math.h>
#include <xanim/dobj_utils.h>
#include "../game/actor_team_move.h"
#include "../game/actor_animapi.h"
#include "../game/actor_dvars.h"
#include "../game/actor_script_compat.h"
#include "../game/actor_cover_mp.h"
#include <database/db_t4_oat_adapter.h>
#include <game_mp/t4_path_data.h>
#include <cstring>

// BO1/WaW FL_OBSTACLE. IW3's 0x400 bit is FL_NO_HEADCHECK and is not compatible.
static constexpr gentityFlags_t T4_FL_OBSTACLE = static_cast<gentityFlags_t>(0x04000000u);
static T4ActorScriptExtension s_t4ActorScriptExtensions[MAX_ACTORS]{};
struct ActorPredictionBackup
{
    XAnimTree_s *animTree;
    XAnim_s *anims;
    ai_animmode_t animMode;
    ai_animmode_t scriptSetAnimMode;
    bool useGoalWeight;
    actor_physics_t physics;
    ai_orient_t scriptOrient;
    ai_orient_t codeOrient;
    float desiredBodyYaw;
    float currentOrigin[3];
    float currentAngles[3];
    float lookForward[3];
    float lookRight[3];
    float lookUp[3];
};
static ActorPredictionBackup s_actorPredictionBackups[MAX_ACTORS]{};
static actor_s *s_actorPredictionActor = nullptr;
static bool s_t4ZombieRootDeltaLogged[MAX_ACTORS]{};
static bool s_t4ZombieAnimTreeDumped[MAX_ACTORS]{};
static bool s_t4ZombieGoalNotifyLogged[MAX_GENTITIES]{};
static float s_t4ZombieLastGoalNotify[MAX_GENTITIES][3]{};
struct T4WalkMeasurement
{
    int time;
    unsigned int samples;
    float root[3];
};
static T4WalkMeasurement s_t4WalkMeasurements[MAX_GENTITIES]{};
static char s_actorCrosshairNames[MAX_ACTORS][CS_T4_ACTOR_NAME_LENGTH]{};
static int s_actorCrosshairNameCheckTime[MAX_ACTORS]{};
static bool s_actorCrosshairNameDiagnosticsLogged[MAX_ACTORS]{};

static void Actor_ReadOptionalScriptString(uint32_t entityObject, const char *fieldName, int bufferSize, char *buffer)
{
    if (!entityObject || !fieldName || !buffer || bufferSize < 1)
        return;

    // Scr_GetFieldValue calls Scr_Error("unknown field") when the requested
    // dynamic field is absent. That is fatal outside an active script VM, so
    // probe the entity's variable table before using the string accessor.
    const uint32_t stringValue = SL_FindString(fieldName);
    if (!stringValue)
        return;

    const uint16_t canonicalField = Scr_CompileCanonicalString(stringValue);
    if (!canonicalField)
        return;

    const uint32_t fieldVariable = FindVariable(entityObject, canonicalField);
    if (!fieldVariable)
        return;

    VariableValue value = Scr_EvalVariable(fieldVariable);
    if (value.type == VAR_STRING || value.type == VAR_ISTRING)
        I_strncpyz(buffer, SL_ConvertToString(value.u.stringValue), bufferSize);
    RemoveRefToValue(value.type, value.u);
}

static void Actor_UpdateCrosshairName(gentity_s *ent)
{
    if (!ent || !ent->actor || !ent->actor->inuse || !ent->r.inuse)
        return;

    const unsigned int actorNum = G_GetActorIndex(ent->actor);
    if (actorNum >= MAX_ACTORS || level.time < s_actorCrosshairNameCheckTime[actorNum])
        return;

    // GSC commonly assigns self.name after the native actor spawn returns.
    // Sample at a bounded cadence so late script names reach clients without
    // adding per-frame work or replicating actor state continuously.
    s_actorCrosshairNameCheckTime[actorNum] = level.time + 250;

    char name[CS_T4_ACTOR_NAME_LENGTH]{};
    const uint32_t entityObject = Scr_GetEntityId(ent->s.number, CLASS_NUM_ENTITY);
    Actor_ReadOptionalScriptString(entityObject, "name", sizeof(name) - 1, name);
    const char *nameSource = name[0] ? "script name" : "none";
    if (!name[0] && DB_IsIW3CampaignSession())
    {
        // CoD4 map fields can land in the entity's VM variable table when the
        // field was registered by a loaded script, or in the campaign metadata
        // side table when it was first discovered while parsing this map.
        // Read both representations so authored friendly names survive either
        // field-registration order.
        Actor_ReadOptionalScriptString(entityObject, "script_friendname", sizeof(name) - 1, name);
        if (name[0])
            nameSource = "script_friendname";
        if (!name[0])
        {
            const char *friendName = G_GetEntityCustomScriptFieldByName(ent->s.number, "script_friendname");
            if (friendName)
            {
                I_strncpyz(name, friendName, sizeof(name));
                nameSource = "script_friendname metadata";
            }
        }
    }
    name[sizeof(name) - 1] = '\0';

    if (DB_IsIW3CampaignSession() && Dvar_GetBool("iw3_campaignActorStartupDiagnostics")
        && !s_actorCrosshairNameDiagnosticsLogged[actorNum])
    {
        s_actorCrosshairNameDiagnosticsLogged[actorNum] = true;
        Com_Printf(CON_CHANNEL_SERVER,
            "CoD4 campaign actor name metadata sample: actor=%u entity=%u source='%s' name='%s'.\n",
            actorNum, ent->s.number, nameSource, name[0] ? name : "<empty>");
        Com_FlushLogFile(true);
    }

    if (I_strcmp(name, s_actorCrosshairNames[actorNum]))
    {
        I_strncpyz(s_actorCrosshairNames[actorNum], name, sizeof(s_actorCrosshairNames[actorNum]));
        SV_SetConfigstring(CS_T4_ActorNameConfigString(actorNum), s_actorCrosshairNames[actorNum]);
        if (DB_IsIW3CampaignSession() && Dvar_GetBool("iw3_campaignActorStartupDiagnostics"))
        {
            Com_Printf(CON_CHANNEL_SERVER,
                "CoD4 campaign actor name configstring: actor=%u entity=%u source='%s' name='%s'.\n",
                actorNum, ent->s.number, nameSource, name[0] ? name : "<empty>");
            Com_FlushLogFile(true);
        }
    }
}

static void Actor_ClearCrosshairName(const unsigned int actorNum)
{
    if (actorNum >= MAX_ACTORS)
        return;
    s_actorCrosshairNames[actorNum][0] = '\0';
    s_actorCrosshairNameCheckTime[actorNum] = 0;
    SV_SetConfigstring(CS_T4_ActorNameConfigString(actorNum), "");
}

float colorTeam[5][4] =
{
  { 1.0, 1.0, 1.0, 1.0 },
  { 1.0, 0.40000001, 0.40000001, 1.0 },
  { 0.5, 0.5, 1.0, 1.0 },
  { 0.0, 1.0, 0.0, 1.0 },
  { 0.5, 0.5, 0.5, 1.0 }
};

const char *ai_orient_mode_text[7] =
{
  "invalid",
  "dont_change",
  "motion",
  "enemy",
  "enemy_or_motion",
  "enemy_or_motion_sidestep",
  "goal"
};

const char *animModeNames[10] =
{
  "none",
  "(code)",
  "(pos deltas)",
  "angle_deltas",
  "gravity",
  "(noclip)",
  "nogravity",
  "zonly_physics",
  "(nophysics)",
  "point_relative"
};


static const char *g_entinfoAITextNames[6] = { "all", "brief", "combat", "movement", "state", NULL };

static uint16_t ActorRuntime_NotifyString(const char *name)
{
    struct NotifyString
    {
        const char *name;
        uint16_t value;
    };
    static NotifyString strings[] = {
        { "runto_arrived", 0 },
        { "groundEntChanged", 0 },
        { "run", 0 },
        { "stop_soon", 0 },
    };
    for (NotifyString &entry : strings)
    {
        if (std::strcmp(entry.name, name) == 0)
        {
            if (!entry.value)
                entry.value = static_cast<uint16_t>(SL_GetString(entry.name, 0));
            return entry.value;
        }
    }
    Com_Error(ERR_DROP, "Unknown T4 actor notify '%s'", name);
    return 0;
}




void __fastcall VisCache_Update(vis_cache_t *pCache, bool bVisible)
{
    if ( !pCache && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp", 140, 0, "%s", "pCache") )
        __debugbreak();
    pCache->bVisible = bVisible;
    pCache->iLastUpdateTime = level.time;
    if ( bVisible )
        pCache->iLastVisTime = level.time;
}

void __fastcall SentientInfo_Clear(sentient_info_t *pInfo)
{
    if ( !pInfo && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp", 152, 0, "%s", "pInfo") )
        __debugbreak();
    *(unsigned int *)&pInfo->VisCache.bVisible = 0;
    pInfo->VisCache.iLastUpdateTime = 0;
    pInfo->VisCache.iLastVisTime = 0;
    pInfo->iLastAttackMeTime = 0;
    pInfo->lastKnownPosTime = 0;
    pInfo->attackTime = 0;
    pInfo->vLastKnownPos[0] = 0.0;
    pInfo->vLastKnownPos[1] = 0.0;
    pInfo->vLastKnownPos[2] = 0.0;
    pInfo->pLastKnownNode = 0;
}

void __fastcall SentientInfo_Copy(actor_s *pTo, const actor_s *pFrom, int index)
{
    if ( !pTo && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp", 159, 0, "%s", "pTo") )
        __debugbreak();
    if ( !pFrom && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp", 160, 0, "%s", "pFrom") )
        __debugbreak();
    if ( (pFrom->talkToSpecies & (1 << pTo->species)) != 0
        && pTo->sentientInfo[index].lastKnownPosTime < pFrom->sentientInfo[index].lastKnownPosTime )
    {
        SentientInfo_ForceCopy(&pTo->sentientInfo[index], &pFrom->sentientInfo[index]);
    }
}

void __fastcall SentientInfo_ForceCopy(sentient_info_t *pTo, const sentient_info_t *pFrom)
{
    pTo->iLastAttackMeTime = 0;
    pTo->attackTime = 0;
    pTo->lastKnownPosTime = pFrom->lastKnownPosTime;
    pTo->vLastKnownPos[0] = pFrom->vLastKnownPos[0];
    pTo->vLastKnownPos[1] = pFrom->vLastKnownPos[1];
    pTo->vLastKnownPos[2] = pFrom->vLastKnownPos[2];
    pTo->pLastKnownNode = pFrom->pLastKnownNode;
}

const float *__cdecl Actor_GetCollisionMins()
{
    return DB_IsT4CoopSession() ? t4ActorMins : actorMins;
}

const float *__cdecl Actor_GetCollisionMaxs()
{
    return DB_IsT4CoopSession() ? t4ActorMaxs : actorMaxs;
}

int __cdecl Actor_droptofloor(gentity_s *ent)
{
    float dropMins[3]; // [esp+34h] [ebp-60h] BYREF
    float vEnd[3]; // [esp+40h] [ebp-54h] BYREF
    trace_t trace; // [esp+4Ch] [ebp-48h] BYREF
    float dropMaxs[3]; // [esp+88h] [ebp-Ch] BYREF

    vEnd[0] = ent->r.currentOrigin[0];
    vEnd[1] = ent->r.currentOrigin[1];
    vEnd[2] = ent->r.currentOrigin[2];
    ent->r.currentOrigin[2] = ent->r.currentOrigin[2] + 1.0;
    vEnd[2] = vEnd[2] - 128.0;
    const float *collisionMins = Actor_GetCollisionMins();
    const float *collisionMaxs = Actor_GetCollisionMaxs();
    dropMins[0] = collisionMins[0];
    dropMins[1] = -15.0;
    dropMins[2] = 0.0;
    dropMaxs[0] = collisionMaxs[0];
    dropMaxs[1] = 15.0;
    dropMaxs[2] = (float)(15.0 - -15.0) + 0.0;
    G_TraceCapsule(&trace, ent->r.currentOrigin, dropMins, dropMaxs, vEnd, ENTITYNUM_NONE, 0x2820011);
    if ( trace.startsolid )
        return 1;
    Vec3Lerp(ent->r.currentOrigin, vEnd, trace.fraction, ent->r.currentOrigin);
    return 0;
}

int __cdecl SP_actor(gentity_s *ent, SpawnVar *spawnVar)
{
    sentient_s *sentient; // [esp+38h] [ebp-Ch]
    actor_s *actor; // [esp+3Ch] [ebp-8h]
    int savedregs; // [esp+44h] [ebp+0h] BYREF

    const bool traceT4Spawn = DB_IsT4CoopSession() && ent;
    if (traceT4Spawn && Dvar_GetInt("developer") != 0)
        Com_Printf(CON_CHANNEL_SERVER, "T4 SP_actor enter %u flags 0x%x origin [%.1f %.1f %.1f].\n",
            ent->s.number, ent->spawnflags, ent->r.currentOrigin[0], ent->r.currentOrigin[1], ent->r.currentOrigin[2]);
    ent->model = 0;
    if (ai_disableSpawn->current.enabled
        || (!DB_IsT4CoopSession() && !DB_HasGameplayCapability(MAP_CAPABILITY_HUMAN_ACTORS)))
    {
LABEL_2:
        G_FreeEntity(ent);
        return 0;
    }
    if ( (ent->spawnflags & 1) != 0 && spawnVar )
        return SP_actor_spawner(ent, spawnVar);
    Actor_droptofloor(ent);
    if (traceT4Spawn && Dvar_GetInt("developer") != 0)
        Com_Printf(CON_CHANNEL_SERVER, "T4 SP_actor floor drop complete %u.\n", ent->s.number);
    actor = Actor_Alloc();
    if (traceT4Spawn && Dvar_GetInt("developer") != 0)
        Com_Printf(CON_CHANNEL_SERVER, "T4 SP_actor allocation %u -> %p.\n", ent->s.number, actor);
    if ( !actor && (ent->spawnflags & 2) != 0 )
    {
        Actor_FreeExpendable();
        actor = Actor_Alloc();
        if ( !actor && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp", 265, 0, "%s", "actor") )
            __debugbreak();
    }
    if ( !actor )
        goto LABEL_2;
    sentient = Sentient_Alloc();
    if ( sentient )
    {
        ent->actor = actor;
        ent->sentient = sentient;
        ent->nextthink = level.time + 50;
        ent->handler = static_cast<EntHandler_t>(T4_ACTOR_HANDLER_LIVE);
        ent->r.svFlags |= 2u;
        ent->takedamage = 1;
        ent->maxHealth = 100;
        ent->health = 100;
        // Match CoD4 SP actor initialization's link capability for campaign
        // vehicle-seat animation scripts.
        ent->flags |= FL_NO_AUTO_ANIM_UPDATE | FL_SUPPORTS_LINKTO;
        const float *collisionMins = Actor_GetCollisionMins();
        const float *collisionMaxs = Actor_GetCollisionMaxs();
        Vec3Copy(collisionMins, ent->r.mins);
        Vec3Copy(collisionMaxs, ent->r.maxs);
        ent->clipmask = 0x2820011;
        // Use the host clipMap's live actor bit. The BO1 MP value 0x8000 is
        // CONTENTS_FAKE_ACTOR here and is excluded from the shot and melee traces.
        ent->r.contents = CONTENTS_ACTOR;
        ent->s.eType = ET_T4_ACTOR;
        ent->s.lerp.u.actor.aimAnimState =
            (static_cast<uint32_t>(ent->useCount) & 0x7FFFFFFFu) << 1;
        memset(ent->s.lerp.u.actor.aimAnimIndicesPacked, 0,
            sizeof(ent->s.lerp.u.actor.aimAnimIndicesPacked));
        ent->s.lerp.u.actor.aimPitch = 0.0f;
        G_SetOrigin(ent, ent->r.currentOrigin);
        actor->ent = ent;
        actor->sentient = sentient;
        Actor_InitMove(actor);
        Actor_InitAnim(actor);
        Actor_InitPath(actor);
        actor->accuracy = 0.2f;
        actor->playerSightAccuracy = 1.0f;
        actor->debugLastAccuracy = -6969.0f;
        actor->sideMove = 0.0f;
        actor->missCount = (__int64)(1.0 / actor->accuracy);
        actor->safeToChangeScript = 1;
        actor->ignoreTriggers = 0;
        actor->pushable = 1;
        actor->bDropWeapon = 1;
        actor->bDrawOnCompass = 1;
        actor->bActivateCrosshair = 1;
        actor->allowPain = 1;
        actor->allowDeath = 0;
        Actor_SetDesiredAngles(&actor->CodeOrient, ent->r.currentAngles[0], ent->r.currentAngles[1]);
        G_SetAngle(ent, ent->r.currentAngles);
        Actor_SetLookAngles(actor, ent->r.currentAngles[0], ent->r.currentAngles[1]);
        Actor_ClearMoveHistory(actor);
        actor->scriptGoal.pos[0] = ent->r.currentOrigin[0];
        actor->scriptGoal.pos[1] = ent->r.currentOrigin[1];
        actor->scriptGoal.pos[2] = ent->r.currentOrigin[2];
        if ( actor->scriptGoal.node
            && !Assert_MyHandler(
                        "C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp",
                        342,
                        0,
                        "%s",
                        "!actor->scriptGoal.node") )
        {
            __debugbreak();
        }
        if ( actor->scriptGoal.volume
            && !Assert_MyHandler(
                        "C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp",
                        343,
                        0,
                        "%s",
                        "!actor->scriptGoal.volume") )
        {
            __debugbreak();
        }
        Actor_SetGoalRadius(&actor->scriptGoal, 0.0);
        Actor_SetGoalHeight(&actor->scriptGoal, 0.0);
        memcpy(&actor->codeGoal, &actor->scriptGoal, sizeof(actor->codeGoal));
        actor->keepClaimedNode = 0;
        actor->keepClaimedNodeInGoal = 0;
        actor->noDodgeMove = 0;
        actor->goalPosChanged = 0;
        actor->fixedNode = 0;
        actor->fixedNodeSafeRadius = 64.0f;
        actor->isFacingMotion = 0;
        actor->arrivalInfo.animscriptOverrideRunTo = 0;
        actor->arrivalInfo.arrivalNotifyRequested = 0;
        actor->exposedStartTime = 0x80000000;
        actor->exposedDuration = 5000;
        Actor_InitThreatUpdateInterval(actor);
        sentient->ent = ent;
        sentient->eTeam = TEAM_SPECTATOR;
        sentient->iThreatBias = 0;
        sentient->iThreatBiasGroupIndex = 0;
        sentient->pPrevClaimedNode = 0;
        sentient->maxVisibleDist = 8192.0f;
        sentient->attackerAccuracy = 1.0f;
        sentient->oldOrigin[0] = ent->r.currentOrigin[0];
        sentient->oldOrigin[1] = ent->r.currentOrigin[1];
        sentient->oldOrigin[2] = ent->r.currentOrigin[2];
        G_InitActorProneInfo(actor);
        actor->fInvProneAnimLowPitch = 0.0f;
        actor->fInvProneAnimHighPitch = 0.0f;
        actor->fProneLastDiff = 0.0f;
        Actor_InitLookAt(actor);
        Actor_InitActorState(ent);
        // BO1 SP actors use generic_human as their shared actor base tree.
        // This MP-hosted WaW session keeps Kisak's entity-owned tree lifetime,
        // but creates that tree from the captured WaW actor tree, never the
        // CoD4 MP dog animation tree. Scr_FindAnimTree is load-phase only.
        XAnim_s *actorAnims = JSGActor_GetGenericHumanAnimTree();
        if (!actorAnims)
            Com_Error(ERR_DROP, "WaW actor animation tree '%s' was not captured during load", "generic_human");
        ent->pAnimTree = Com_XAnimCreateSmallTree(actorAnims);
        if (!ent->pAnimTree)
            Com_Error(ERR_DROP, "Could not allocate actor animation tree '%s'", "generic_human");
        if (traceT4Spawn && Dvar_GetInt("developer") != 0)
            Com_Printf(CON_CHANNEL_SERVER, "T4 SP_actor animation tree allocated %u.\n", ent->s.number);
        G_DObjUpdate(ent);
        if (traceT4Spawn && Dvar_GetInt("developer") != 0)
            Com_Printf(CON_CHANNEL_SERVER, "T4 SP_actor DObj updated %u.\n", ent->s.number);
        SV_LinkEntity(ent);
        if (traceT4Spawn && Dvar_GetInt("developer") != 0)
            Com_Printf(CON_CHANNEL_SERVER, "T4 SP_actor linked %u.\n", ent->s.number);
        Sentient_NearestNode(sentient);
        if (DB_IsIW3CampaignSession()
            && !G_Find(0, offsetof(gentity_s, classname), scr_const.player))
        {
            // Direct map actors are allocated during entity parsing, but
            // their CoD4 aitype main and animation init scripts wait for the
            // local player at ClientBegin. Do not let Actor_Think treat this
            // intentional model-less interval as a corrupt actor.
            T4Actor_SetCampaignInitializationPending(actor, true);
            ent->nextthink = 0;
        }
        return 1;
    }
    else
    {
        T4Actor_FreeScriptExtension(actor);
        actor->inuse = 0;
        G_FreeEntity(ent);
        return 0;
    }
}

void __cdecl Actor_InitActorState(gentity_s *ent)
{
    actor_s *actor; // [esp+0h] [ebp-8h]
    unsigned int actorNum; // [esp+4h] [ebp-4h]

    if ( !ent && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp", 214, 0, "%s", "ent") )
        __debugbreak();
    actor = ent->actor;
    if ( !actor && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp", 217, 0, "%s", "actor") )
        __debugbreak();
    if ( !actor->inuse
        && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp", 218, 0, "%s", "actor->inuse") )
    {
        __debugbreak();
    }
    actorNum = G_GetActorIndex(actor);
    if ( actorNum >= MAX_ACTORS
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp",
                    221,
                    0,
                    "actorNum doesn't index MAX_ACTORS\n\t%i not in [0, %i)",
                    actorNum,
                    16) )
    {
        __debugbreak();
    }
    ent->s.lerp.u.actor.actorNum = actorNum;
}

actor_s *__cdecl Actor_Alloc()
{
    actor_s *actor; // [esp+0h] [ebp-8h]
    int i; // [esp+4h] [ebp-4h]

    if ( !level.actors
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp",
                    422,
                    0,
                    "%s",
                    "level.actors != NULL") )
    {
        __debugbreak();
    }
    const int actorCapacity = DB_IsT4CoopSession() ? T4_COOP_MAX_ACTORS : MAX_ACTORS;
    for ( i = 0; i < actorCapacity; ++i )
    {
        actor = &level.actors[i];
        if ( !actor->inuse )
        {
            memset(actor, 0, sizeof(actor_s));
            actor->inuse = 1;
            Actor_SetDefaults(actor);
            T4Actor_InitScriptExtension(actor);
            return actor;
        }
    }
    Com_DPrintf(18, "Actor allocation failed\n");
    return 0;
}

void __cdecl Scr_FreeActorFields(actor_s *pActor)
{
    unsigned short *const fields[] = {
        &pActor->AnimScriptSpecific.name,
        &pActor->damageHitLoc,
        &pActor->damageWeapon,
        &pActor->damageMod,
        &pActor->weaponName,
        &pActor->GrenadeTossMethod,
        &pActor->scriptState,
        &pActor->lastScriptState,
        &pActor->stateChangeReason,
    };
    for (unsigned short *field : fields)
        Scr_SetString(field, 0, SCRIPTINSTANCE_SERVER);
}

void __cdecl Actor_Free(actor_s *actor)
{
    DObj_s *dobj; // [esp+0h] [ebp-14h]
    actor_s *other; // [esp+4h] [ebp-10h]
    gentity_s *ent; // [esp+8h] [ebp-Ch]
    int i; // [esp+Ch] [ebp-8h]
    int entnum; // [esp+10h] [ebp-4h]

    if ( !actor && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp", 519, 0, "%s", "actor") )
        __debugbreak();
    if ( !level.actors
        && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp", 520, 0, "%s", "level.actors") )
    {
        __debugbreak();
    }
    if ( (actor < level.actors || actor >= &level.actors[MAX_ACTORS])
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp",
                    521,
                    0,
                    "%s",
                    "actor >= level.actors && actor < level.actors + MAX_ACTORS") )
    {
        __debugbreak();
    }
    T4Actor_FreeScriptExtension(actor);
    if ( &level.actors[actor - level.actors] != actor
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp",
                    522,
                    0,
                    "%s",
                    "&level.actors[actor - level.actors] == actor") )
    {
        __debugbreak();
    }
    if ( !actor->sentient
        && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp", 523, 0, "%s", "actor->sentient") )
    {
        __debugbreak();
    }
    if ( !actor->inuse
        && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp", 524, 0, "%s", "actor->inuse") )
    {
        __debugbreak();
    }
    ent = actor->ent;
    Actor_ClearCrosshairName(G_GetActorIndex(actor));
    if ( actor->ent->pAnimTree )
    {
        XAnimClearTree(ent->pAnimTree);
        Com_XAnimFreeSmallTree(ent->pAnimTree);
        ent->pAnimTree = 0;
        dobj = Com_GetServerDObj(ent->s.number);
        if ( dobj )
            DObjSetTree(dobj, 0);
        G_DObjUpdate(ent);
    }
    Actor_ClearPath(actor);
    if ( Scr_IsSystemActive(1u, SCRIPTINSTANCE_SERVER) )
        Actor_KillAnimScript(actor);
    Sentient_Dissociate(actor->sentient);
    entnum = ent->s.number;
    for ( i = 0; i < MAX_ACTORS; ++i )
    {
        other = &level.actors[i];
        if ( other->inuse )
        {
            if ( other->Path.wDodgeEntity == entnum )
                other->Path.wDodgeEntity = Com_CurrentEntityNoneNumber();
            if ( other->Physics.iHitEntnum == entnum )
                other->Physics.iHitEntnum = Com_CurrentEntityNoneNumber();
            if ( other->pPileUpActor == actor )
                Actor_ClearPileUp(other);
        }
    }
    ent->actor = 0;
    Sentient_Free(actor->sentient);
    actor->sentient = 0;
    Scr_FreeActorFields(actor);
    ent->s.lerp.u.actor.actorNum = MAX_ACTORS;
    memset(actor, 0xF0u, sizeof(actor_s));
    actor->inuse = 0;
}

void __cdecl Actor_FreeExpendable()
{
    float *v0; // [esp+0h] [ebp-4Ch]
    float *v1; // [esp+4h] [ebp-48h]
    float *v2; // [esp+8h] [ebp-44h]
    float *currentOrigin; // [esp+Ch] [ebp-40h]
    float fDot; // [esp+10h] [ebp-3Ch]
    float fMaxDistSqrd; // [esp+14h] [ebp-38h]
    float vRefDir[3]; // [esp+18h] [ebp-34h] BYREF
    float vRefPos[3]; // [esp+24h] [ebp-28h] BYREF
    float fDistSqrd; // [esp+30h] [ebp-1Ch]
    actor_s *pExpendable; // [esp+34h] [ebp-18h]
    actor_s *actor; // [esp+38h] [ebp-14h]
    gentity_s *player; // [esp+3Ch] [ebp-10h]
    gentity_s *expendableEnt;
    sentient_s *expendableSentient;
    float vDelta[3]; // [esp+40h] [ebp-Ch]

    Com_Printf(18, "^3trying to delete somebody to make room for spawned AI (time %d)\n", level.time);
    player = G_Find(0, offsetof(gentity_s, classname), scr_const.player);
    if ( !player && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp", 634, 0, "%s", "player") )
        __debugbreak();
    if ( !player->client
        && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp", 635, 0, "%s", "player->client") )
    {
        __debugbreak();
    }
    if ( !player->sentient
        && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp", 636, 0, "%s", "player->sentient") )
    {
        __debugbreak();
    }
    Sentient_GetEyePosition(player->sentient, vRefPos);
    fMaxDistSqrd = 0.0f;
    pExpendable = 0;
    for ( actor = Actor_FirstActor(-1); actor; actor = Actor_NextActor(actor, -1) )
    {
        if ( Actor_IsDeletable(actor)
            && !PointCouldSeeSpawn(vRefPos, actor->ent->r.currentOrigin, player->s.number, actor->ent->s.number) )
        {
            currentOrigin = actor->ent->r.currentOrigin;
            vDelta[0] = *currentOrigin - vRefPos[0];
            vDelta[1] = currentOrigin[1] - vRefPos[1];
            vDelta[2] = currentOrigin[2] - vRefPos[2];
            fDistSqrd = (float)((float)(vDelta[0] * vDelta[0]) + (float)(vDelta[1] * vDelta[1]))
                                + (float)(vDelta[2] * vDelta[2]);
            if ( fDistSqrd > fMaxDistSqrd )
            {
                fMaxDistSqrd = fDistSqrd;
                pExpendable = actor;
            }
        }
    }
    if ( !pExpendable )
    {
        if ( fMaxDistSqrd != 0.0
            && !Assert_MyHandler(
                        "C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp",
                        664,
                        0,
                        "%s",
                        "fMaxDistSqrd == 0") )
        {
            __debugbreak();
        }
        BG_GetPlayerViewDirection(&player->client->ps, vRefDir, 0, 0);
        for ( actor = Actor_FirstActor(-1); actor; actor = Actor_NextActor(actor, -1) )
        {
            if ( Actor_IsDeletable(actor) )
            {
                v2 = actor->ent->r.currentOrigin;
                vDelta[0] = *v2 - vRefPos[0];
                vDelta[1] = v2[1] - vRefPos[1];
                vDelta[2] = v2[2] - vRefPos[2];
                if ( (float)((float)((float)(vDelta[0] * vRefDir[0]) + (float)(vDelta[1] * vRefDir[1]))
                                     + (float)(vDelta[2] * vRefDir[2])) < 0.0 )
                {
                    fDistSqrd = (float)((float)(vDelta[0] * vDelta[0]) + (float)(vDelta[1] * vDelta[1]))
                                        + (float)(vDelta[2] * vDelta[2]);
                    if ( fDistSqrd > fMaxDistSqrd )
                    {
                        fMaxDistSqrd = fDistSqrd;
                        pExpendable = actor;
                    }
                }
            }
        }
    }
    if ( !pExpendable )
    {
        if ( fMaxDistSqrd != 0.0
            && !Assert_MyHandler(
                        "C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp",
                        690,
                        0,
                        "%s",
                        "fMaxDistSqrd == 0") )
        {
            __debugbreak();
        }
        for ( actor = Actor_FirstActor(-1); actor; actor = Actor_NextActor(actor, -1) )
        {
            if ( Actor_IsDeletable(actor) )
            {
                v1 = actor->ent->r.currentOrigin;
                vDelta[0] = *v1 - vRefPos[0];
                vDelta[1] = v1[1] - vRefPos[1];
                vDelta[2] = v1[2] - vRefPos[2];
                fDistSqrd = (float)((float)(vDelta[0] * vDelta[0]) + (float)(vDelta[1] * vDelta[1]))
                                    + (float)(vDelta[2] * vDelta[2]);
                if ( fDistSqrd > fMaxDistSqrd )
                {
                    fDot = (float)((float)(vDelta[0] * vRefDir[0]) + (float)(vDelta[1] * vRefDir[1]))
                             + (float)(vDelta[2] * vRefDir[2]);
                    if ( (float)(fDot * fDot) < (float)(0.5 * fDistSqrd) )
                    {
                        fMaxDistSqrd = fDistSqrd;
                        pExpendable = actor;
                    }
                }
            }
        }
    }
    if ( !pExpendable )
    {
        if ( fMaxDistSqrd != 0.0
            && !Assert_MyHandler(
                        "C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp",
                        717,
                        0,
                        "%s",
                        "fMaxDistSqrd == 0") )
        {
            __debugbreak();
        }
        BG_GetPlayerViewDirection(&player->client->ps, vRefDir, 0, 0);
        for ( actor = Actor_FirstActor(-1); actor; actor = Actor_NextActor(actor, -1) )
        {
            if ( Actor_IsDeletable(actor) )
            {
                v0 = actor->ent->r.currentOrigin;
                vDelta[0] = *v0 - vRefPos[0];
                vDelta[1] = v0[1] - vRefPos[1];
                vDelta[2] = v0[2] - vRefPos[2];
                fDistSqrd = (float)((float)(vDelta[0] * vDelta[0]) + (float)(vDelta[1] * vDelta[1]))
                                    + (float)(vDelta[2] * vDelta[2]);
                if ( fDistSqrd >= fMaxDistSqrd )
                {
                    fMaxDistSqrd = fDistSqrd;
                    pExpendable = actor;
                }
            }
        }
    }
    if ( !pExpendable )
        Com_Error(ERR_DROP, "Tried to force spawning of an AI when all AI slots are used by undeletable AI");
    expendableEnt = pExpendable->ent;
    expendableSentient = pExpendable->sentient;
    Com_Printf(18, "^3deleting entity %i\n", expendableEnt->s.number);
    Actor_ClearPath(pExpendable);
    Scr_Notify(expendableEnt, scr_const.death, 0);
    // G_FreeEntity only releases the entity and sentient. Release the actor-pool
    // slot through Actor_Free first so the next Actor_Alloc cannot reuse live state.
    Actor_Free(pExpendable);
    if ( expendableEnt->actor
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp",
                    753,
                    0,
                    "%s",
                    "pExpendable->ent->actor == NULL") )
    {
        __debugbreak();
    }
    if ( expendableEnt->sentient
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp",
                    754,
                    0,
                    "%s",
                    "pExpendable->ent->sentient == NULL") )
    {
        __debugbreak();
    }
    if ( pExpendable->inuse
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp",
                    756,
                    0,
                    "%s",
                    "!pExpendable->inuse") )
    {
        __debugbreak();
    }
    if ( expendableSentient->inuse
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp",
                    757,
                    0,
                    "%s",
                    "!pExpendable->sentient->inuse") )
    {
        __debugbreak();
    }
    G_FreeEntity(expendableEnt);
}

bool __cdecl Actor_IsDeletable(actor_s *actor)
{
    return (actor->ent->spawnflags & 4) == 0 && actor->ent->s.number != level.currentEntityThink;
}

void __cdecl G_InitActors()
{
    static actor_s actors[MAX_ACTORS];
    memset(s_t4ActorScriptExtensions, 0, sizeof(s_t4ActorScriptExtensions));
    // Configstrings are cleared by SV_InitServer for each map. Reset this
    // cache too, or an actor that keeps the same authored name after a map
    // change would compare equal and never republish its configstring.
    memset(s_actorCrosshairNames, 0, sizeof(s_actorCrosshairNames));
    memset(s_actorCrosshairNameCheckTime, 0, sizeof(s_actorCrosshairNameCheckTime));
    memset(s_actorCrosshairNameDiagnosticsLogged, 0, sizeof(s_actorCrosshairNameDiagnosticsLogged));
    level.actors = actors;
    int i; // [esp+4h] [ebp-4h]

    for ( i = 0; i < MAX_ACTORS; ++i )
        level.actors[i].inuse = 0;
    for (i = 0; i < 8; ++i)
        g_actorCorpseInfo[i].entnum = -1;
}

int __cdecl G_GetActorIndex(actor_s *actor)
{
    if ( !actor && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp", 780, 0, "%s", "actor") )
        __debugbreak();
    if ( actor - level.actors < 0
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp",
                    781,
                    0,
                    "%s",
                    "actor - level.actors >= 0") )
    {
        __debugbreak();
    }
    if ( actor - level.actors >= MAX_ACTORS
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp",
                    782,
                    0,
                    "%s",
                    "actor - level.actors < MAX_ACTORS") )
    {
        __debugbreak();
    }
    return actor - level.actors;
}

T4ActorScriptExtension *T4Actor_GetScriptExtension(actor_s *actor)
{
    return &s_t4ActorScriptExtensions[G_GetActorIndex(actor)];
}

void T4Actor_SetCampaignInitializationPending(actor_s *actor, const bool pending)
{
    T4Actor_GetScriptExtension(actor)->campaignInitializationPending = pending;
}

bool T4Actor_IsCampaignInitializationPending(const actor_s *actor)
{
    return T4Actor_GetScriptExtension(const_cast<actor_s *>(actor))->campaignInitializationPending;
}

void T4Actor_InitScriptExtension(actor_s *actor)
{
    const unsigned int actorIndex = G_GetActorIndex(actor);
    T4ActorScriptExtension *extension = T4Actor_GetScriptExtension(actor);
    if (extension->previousAnimScript)
        Scr_SetString(&extension->previousAnimScript, 0, SCRIPTINSTANCE_SERVER);
    memset(extension, 0, sizeof(T4ActorScriptExtension));
    // CoD4 SP actor defaults. The chain controller is only used by the
    // human-actor campaign profile; T4 actors retain their existing behavior.
    T4Actor_GetScriptExtension(actor)->followMin = -5;
    T4Actor_GetScriptExtension(actor)->followMax = -1;
    if (DB_IsIW4CampaignSession())
    {
        // IW4's animscripts test prevScript as a string from their first
        // movement transition. The engine's initial stop state is its
        // semantically valid value until an actual prior script exists.
        const uint32_t stopScript = SL_FindString("stop");
        if (stopScript)
            Scr_SetString(&extension->previousAnimScript, stopScript, SCRIPTINSTANCE_SERVER);
        extension->iw4CombatMode = IW4CampaignCombatMode::Cover;
        extension->iw4CombatTime = 0.0f;
        extension->iw4SuppressedTime = 0.0f;
        extension->iw4ForceRagdollImmediate = false;
    }
    if (IW3Campaign_ActorUsesHumanGameplay(actor))
        T4Actor_GetScriptExtension(actor)->useHintString = -1;
    if (actorIndex < MAX_ACTORS)
    {
        s_t4ZombieRootDeltaLogged[actorIndex] = false;
        s_t4ZombieAnimTreeDumped[actorIndex] = false;
    }
}

bool IW3Campaign_ActorUsesHumanGameplay(const actor_s *actor)
{
    if (!actor)
        return false;
    // T4 does not advertise the IW3 human-actor capability. Its human
    // campaign actors still share these use hooks; keep Zombie species out.
    if (DB_IsT4CoopSession())
        return actor->species == AI_SPECIES_HUMAN;
    return DB_HasGameplayCapability(MAP_CAPABILITY_HUMAN_ACTORS);
}

void IW3Campaign_SetActorUseable(actor_s *actor, bool value)
{
    if (!actor || !actor->inuse || !IW3Campaign_ActorUsesHumanGameplay(actor))
        return;
    T4Actor_GetScriptExtension(actor)->useable = value;
}

bool IW3Campaign_IsActorUseable(const actor_s *actor)
{
    if (!actor || !actor->inuse || !IW3Campaign_ActorUsesHumanGameplay(actor))
        return false;
    return T4Actor_GetScriptExtension(const_cast<actor_s *>(actor))->useable;
}

void IW3Campaign_SetActorUseHintString(actor_s *actor, int hintString)
{
    if (!actor || !actor->inuse || !IW3Campaign_ActorUsesHumanGameplay(actor))
        return;
    T4Actor_GetScriptExtension(actor)->useHintString = hintString;
}

int IW3Campaign_GetActorUseHintString(const actor_s *actor)
{
    if (!actor || !actor->inuse || !IW3Campaign_ActorUsesHumanGameplay(actor))
        return -1;
    return T4Actor_GetScriptExtension(const_cast<actor_s *>(actor))->useHintString;
}

void T4Actor_FreeScriptExtension(actor_s *actor)
{
    T4ActorScriptExtension *extension = T4Actor_GetScriptExtension(actor);
    Scr_SetString(&extension->properName, 0, SCRIPTINSTANCE_SERVER);
    Scr_SetString(&extension->previousAnimScript, 0, SCRIPTINSTANCE_SERVER);
    memset(extension, 0, sizeof(*extension));
}

void Actor_DecaySuppressionLines(actor_s *actor)
{
    if (!actor || !actor->ent)
        return;

    const bool hadSuppression = actor->suppressionStartTime > 0;
    bool suppressionActive = false;
    const dvar_t *durationDvar = Dvar_FindVar("ai_friendlyFireBlockDuration");
    const int friendlyDuration = durationDvar ? durationDvar->current.integer : 2000;
    if (actor->ignoreSuppression)
        actor->suppressionMeter = 0.0f;
    else
    {
        actor->suppressionMeter -= 0.01f;
        if (actor->suppressionMeter < 0.0f)
            actor->suppressionMeter = 0.0f;
    }

    IW3SuppressionLine *lines = T4Actor_GetScriptExtension(actor)->suppressionLines;
    for (int i = 0; i < 4; ++i)
    {
        IW3SuppressionLine &line = lines[i];
        if (!line.time)
            continue;
        const int lineDuration = line.movementOnly
            ? friendlyDuration : (actor->ignoreSuppression ? 0 : actor->suppressionDuration);
        if (level.time - line.time < lineDuration)
        {
            if (!line.movementOnly)
                suppressionActive = true;
        }
        else
        {
            line.time = 0;
            line.suppressor = nullptr;
            line.movementOnly = false;
        }
    }
    if (hadSuppression && !suppressionActive)
        Scr_Notify(actor->ent, scr_const.suppression_end, 0);
    if (!suppressionActive)
        actor->suppressionStartTime = 0;
}

static int Actor_GetCampaignSuppressionPlanes(actor_s *actor, float (*normals)[2], float *distances,
    bool includeMovementOnly = true)
{
    int count = 0;
    IW3SuppressionLine *lines = T4Actor_GetScriptExtension(actor)->suppressionLines;
    for (int i = 0; i < 4; ++i)
    {
        const IW3SuppressionLine &line = lines[i];
        if (!line.time || (!includeMovementOnly && line.movementOnly))
            continue;
        normals[count][0] = line.clipPlane[0];
        normals[count][1] = line.clipPlane[1];
        distances[count] = line.clipPlane[2];
        ++count;
    }
    return count;
}

XAnimTree_s *__cdecl G_GetActorAnimTree(actor_s *actor)
{
    if (!actor || !actor->ent)
        return nullptr;
    return actor->ent->pAnimTree;
}

void __cdecl Actor_BeginPrediction(actor_s *actor)
{
    if (!actor || !actor->inuse || !actor->ent)
        Scr_Error("beginPrediction requires a live actor");
    if (s_actorPredictionActor)
        Scr_Error("beginPrediction already called");

    const unsigned int actorIndex = G_GetActorIndex(actor);
    XAnimTree_s *animTree = G_GetActorAnimTree(actor);
    if (!animTree || !animTree->anims)
        Scr_Error("beginPrediction requires an actor animation tree");

    ActorPredictionBackup &backup = s_actorPredictionBackups[actorIndex];
    if (backup.animTree && backup.anims != animTree->anims)
    {
        XAnimFreeTree(backup.animTree, nullptr);
        backup.animTree = nullptr;
        backup.anims = nullptr;
    }
    if (!backup.animTree)
    {
        backup.animTree = XAnimCreateTree(
            animTree->anims, (void *(__cdecl *)(int))Hunk_AllocXAnimServer);
        if (!backup.animTree)
            Com_Error(ERR_DROP, "Could not allocate actor prediction animation tree");
        backup.anims = animTree->anims;
    }

    XAnimCloneAnimTree(animTree, backup.animTree);
    backup.animMode = actor->eAnimMode;
    backup.scriptSetAnimMode = actor->eScriptSetAnimMode;
    backup.useGoalWeight = actor->bUseGoalWeight;
    backup.physics = actor->Physics;
    backup.scriptOrient = actor->ScriptOrient;
    backup.codeOrient = actor->CodeOrient;
    backup.desiredBodyYaw = actor->fDesiredBodyYaw;
    Vec3Copy(actor->ent->r.currentOrigin, backup.currentOrigin);
    Vec3Copy(actor->ent->r.currentAngles, backup.currentAngles);
    Vec3Copy(actor->vLookForward, backup.lookForward);
    Vec3Copy(actor->vLookRight, backup.lookRight);
    Vec3Copy(actor->vLookUp, backup.lookUp);
    s_actorPredictionActor = actor;
}

void __cdecl Actor_EndPrediction(actor_s *actor)
{
    if (!actor || s_actorPredictionActor != actor)
        Scr_Error("endPrediction does not match beginPrediction");

    const unsigned int actorIndex = G_GetActorIndex(actor);
    ActorPredictionBackup &backup = s_actorPredictionBackups[actorIndex];
    XAnimTree_s *animTree = G_GetActorAnimTree(actor);
    if (!backup.animTree || !animTree || backup.anims != animTree->anims)
        Com_Error(ERR_DROP, "Actor prediction animation tree changed before endPrediction");

    XAnimCloneAnimTree(backup.animTree, animTree);
    XAnimClearTree(backup.animTree);
    actor->eAnimMode = backup.animMode;
    actor->eScriptSetAnimMode = backup.scriptSetAnimMode;
    actor->bUseGoalWeight = backup.useGoalWeight;
    actor->Physics = backup.physics;
    actor->ScriptOrient = backup.scriptOrient;
    actor->CodeOrient = backup.codeOrient;
    actor->fDesiredBodyYaw = backup.desiredBodyYaw;
    Vec3Copy(backup.currentOrigin, actor->ent->r.currentOrigin);
    Vec3Copy(backup.currentAngles, actor->ent->r.currentAngles);
    Vec3Copy(backup.lookForward, actor->vLookForward);
    Vec3Copy(backup.lookRight, actor->vLookRight);
    Vec3Copy(backup.lookUp, actor->vLookUp);
    s_actorPredictionActor = nullptr;
}

void __cdecl Actor_PredictionShutdown()
{
    if (s_actorPredictionActor)
    {
        ActorPredictionBackup &backup = s_actorPredictionBackups[G_GetActorIndex(s_actorPredictionActor)];
        if (backup.animTree)
            XAnimClearTree(backup.animTree);
        s_actorPredictionActor = nullptr;
    }
    for (ActorPredictionBackup &backup : s_actorPredictionBackups)
    {
        if (backup.animTree)
        {
            XAnimFreeTree(backup.animTree, nullptr);
            backup.animTree = nullptr;
            backup.anims = nullptr;
        }
    }
}

void __cdecl Actor_SetDefaults(actor_s *actor)
{
    Actor_SetDefaultState(actor);
    actor->species = AI_SPECIES_HUMAN;
    // Match stock CoD4 Actor_Alloc: actors may choose any stance unless a
    // map script or the current path explicitly restricts them.
    actor->eAllowedStances = STANCE_ANY;
    actor->talkToSpecies = -1;
    // BO1 actor_mp.cpp's SP/MP defaults both use this collision content mask.
    actor->deathContents = 0x04002000;
    actor->fovDot = ACTOR_DEFAULT_FOV_COS;
    actor->fMaxSightDistSqrd = 6.7108864e7f;
    actor->eTraverseMode = AI_TRAVERSE_NOGRAVITY;
    actor->CodeOrient.eMode = AI_ORIENT_DONT_CHANGE;
    actor->ScriptOrient.eMode = AI_ORIENT_INVALID;
    actor->iPacifistWait = 20000;
    actor->fWalkDist = ACTOR_DEFAULT_WALK_DIST;
    actor->fInterval = ACTOR_DEFAULT_INTERVAL;
    actor->grenadeAwareness = ACTOR_DEFAULT_GRENADE_AWARENESS;
    actor->badPlaceAwareness = ACTOR_DEFAULT_BADPLACE_AWARENESS;
    actor->bThrowbackGrenades = 1;
    actor->goodShootPosValid = 0;
    actor->goodShootPosScriptDefined = false;
}

void __cdecl Actor_FinishSpawning(actor_s *self)
{
    unsigned __int16 hThread; // [esp+0h] [ebp-10h]
    const char *classname; // [esp+4h] [ebp-Ch]
    AITypeScript *typeScript; // [esp+8h] [ebp-8h]
    int mainHandle;
    gentity_s *ent; // [esp+Ch] [ebp-4h]

    if ( !self->ent
        && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp", 839, 0, "%s", "self->ent") )
    {
        __debugbreak();
    }
    if ( self->ent->actor != self
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp",
                    840,
                    0,
                    "%s",
                    "self->ent->actor == self") )
    {
        __debugbreak();
    }
    if ( !self->sentient
        && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp", 841, 0, "%s", "self->sentient") )
    {
        __debugbreak();
    }
    if ( self->ent->sentient != self->sentient
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp",
                    842,
                    0,
                    "%s",
                    "self->ent->sentient == self->sentient") )
    {
        __debugbreak();
    }
    if ( self->sentient->ent != self->ent
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp",
                    843,
                    0,
                    "%s",
                    "self->sentient->ent == self->ent") )
    {
        __debugbreak();
    }
    ent = self->ent;
    classname = SL_ConvertToString(self->ent->classname, SCRIPTINSTANCE_SERVER);
    if ( strncmp(classname, "actor_", 6u)
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp",
                    850,
                    0,
                    "%s",
                    "!strncmp( classname, ACTOR_CLASSNAME_PREFIX, ACTOR_CLASSNAME_PREFIX_LEN )") )
    {
        __debugbreak();
    }
    mainHandle = G_GetActorTypeMainHandle(classname);
    if (mainHandle < 0)
    {
        typeScript = (AITypeScript *)Hunk_FindDataForFile(0, classname + 6);
        if (!typeScript)
            Com_Error(ERR_DROP, "No actor main script for '%s'", classname);
        mainHandle = typeScript->main;
    }
    if (!mainHandle)
        Com_Error(ERR_DROP, "No actor main label for '%s'", classname);
    hThread = Scr_ExecEntThread(ent, mainHandle, 0);
    Scr_FreeThread(hThread, SCRIPTINSTANCE_SERVER);
}

void __cdecl Actor_InitAnimScript(actor_s *self)
{
    unsigned __int16 hThread; // [esp+4h] [ebp-8h]
    gentity_s *ent; // [esp+8h] [ebp-4h]

    if ( !self->ent
        && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp", 875, 0, "%s", "self->ent") )
    {
        __debugbreak();
    }
    if ( self->ent->actor != self
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp",
                    876,
                    0,
                    "%s",
                    "self->ent->actor == self") )
    {
        __debugbreak();
    }
    if ( !self->sentient
        && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp", 877, 0, "%s", "self->sentient") )
    {
        __debugbreak();
    }
    if ( self->ent->sentient != self->sentient
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp",
                    878,
                    0,
                    "%s",
                    "self->ent->sentient == self->sentient") )
    {
        __debugbreak();
    }
    if ( self->sentient->ent != self->ent
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp",
                    879,
                    0,
                    "%s",
                    "self->sentient->ent == self->ent") )
    {
        __debugbreak();
    }
    ent = self->ent;
    const bool developerActorTrace = Dvar_GetInt("developer") != 0;
    if (developerActorTrace)
        Com_Printf(CON_CHANNEL_SERVER,
            "Actor anim init enter: entity %u species %d state %d stateLevel %d.\n",
            ent->s.number, self->species, self->eState[0], self->stateLevel);
    // WaW's zombie aitype scripts expose the stock script species "human".
    // ActorScr_SetSpecies normally translates that value to the zombie
    // thinker, but some map-spawned actors reach finish-spawning before that
    // field setter runs. Resolve the original aitype here as well so the real
    // WaW animation table is selected instead of looking up the empty human
    // table and dropping the entire map load.
    if (self->species == AI_SPECIES_HUMAN && ent->classname)
    {
        const char *classname = SL_ConvertToString(ent->classname, SCRIPTINSTANCE_SERVER);
        if (classname && strstr(classname, "zombie"))
        {
            self->species = AI_SPECIES_ZOMBIE;
            ent->s.lerp.u.actor.species = AI_SPECIES_ZOMBIE;
        }
    }
    if (!JSGActor_HasRequiredAnimScripts(static_cast<AISpecies>(self->species)))
    {
        const char *classname = ent->classname
            ? SL_ConvertToString(ent->classname, SCRIPTINSTANCE_SERVER)
            : "<none>";
        Com_Error(ERR_DROP,
            "Required WaW actor animation scripts are unavailable for species %d on '%s'",
            self->species, classname);
    }
    hThread = Scr_ExecEntThread(self->ent, g_animScriptTable[self->species]->init.func, 0);
    if (!I_stricmp(Dvar_GetString("mapname"), "cargoship")
        && Dvar_GetBool("iw3_campaignIntroDiagnostics")
        && ent->classname
        && !I_strnicmp(SL_ConvertToString(ent->classname, SCRIPTINSTANCE_SERVER), "actor_ally", 10))
    {
        const uint32_t modelString = ent->model ? G_ModelName(ent->model) : 0;
        Com_Printf(CON_CHANNEL_SERVER,
            "Crew Expendable passenger initialized: entity %u class '%s' modelIndex %u stateModel %u model '%s' origin [%.1f %.1f %.1f] DObj %s.\n",
            ent->s.number, SL_ConvertToString(ent->classname, SCRIPTINSTANCE_SERVER), ent->model,
            ent->s.index.xmodel, modelString ? SL_ConvertToString(modelString) : "<none>",
            ent->r.currentOrigin[0], ent->r.currentOrigin[1], ent->r.currentOrigin[2],
            Com_GetServerDObj(ent->s.number) ? "present" : "missing");
    }
    if (developerActorTrace)
        Com_Printf(CON_CHANNEL_SERVER, "Actor anim init script returned: entity %u thread %u.\n", ent->s.number, hThread);
    Scr_FreeThread(hThread, SCRIPTINSTANCE_SERVER);
    if (developerActorTrace)
        Com_Printf(CON_CHANNEL_SERVER,
            "Actor anim init script freed: entity %u species %d state %d stateLevel %d.\n",
            ent->s.number, self->species, self->eState[0], self->stateLevel);
    if ( self->stateLevel
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp",
                    888,
                    0,
                    "%s\n\t(self->stateLevel) = %i",
                    "(self->stateLevel == 0)",
                    self->stateLevel) )
    {
        __debugbreak();
    }
    if ( (self->eState[0] <= AIS_INVALID || self->eState[0] >= AIS_COUNT)
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp",
                    889,
                    0,
                    "%s\n\t(self->eState[0]) = %i",
                    "(self->eState[0] > AIS_INVALID && self->eState[0] < AIS_COUNT)",
                    self->eState[0]) )
    {
        __debugbreak();
    }
    if ( !AIFuncTable[self->species][self->eState[0]].pfnStart
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp",
                    890,
                    0,
                    "%s\n\t(self->eState[0]) = %i",
                    "(AIFuncTable[self->species][self->eState[0]].pfnStart)",
                    self->eState[0]) )
    {
        __debugbreak();
    }
    AIFuncTable[self->species][self->eState[0]].pfnStart(self, AIS_INVALID);
    T4Actor_SetCampaignInitializationPending(self, false);
    ent->nextthink = level.time;
    if ( !level.time )
        ent->nextthink = 50;
        ent->handler = static_cast<EntHandler_t>(T4_ACTOR_HANDLER_LIVE);
}

void __cdecl Actor_FinishSpawningAll()
{
    actor_s *actor; // [esp+0h] [ebp-4h]

    for ( actor = Actor_FirstActor(-1); actor; actor = Actor_NextActor(actor, -1) )
        Actor_InitAnimScript(actor);
}

void __cdecl Actor_DissociateSentient(actor_s *self, sentient_s *other)
{
    if ( !self && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp", 966, 0, "%s", "self") )
        __debugbreak();
    if ( !self->sentient
        && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp", 967, 0, "%s", "self->sentient") )
    {
        __debugbreak();
    }
    if ( self->sentient == other
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp",
                    968,
                    0,
                    "%s",
                    "self->sentient != other") )
    {
        __debugbreak();
    }
    IW3SuppressionLine *suppressionLines = T4Actor_GetScriptExtension(self)->suppressionLines;
    bool suppressionRemains = false;
    for (int i = 0; i < 4; ++i)
    {
        IW3SuppressionLine &line = suppressionLines[i];
        if (line.suppressor == other)
        {
            line.time = 0;
            line.suppressor = nullptr;
            line.movementOnly = false;
        }
        if (line.time && !line.movementOnly)
            suppressionRemains = true;
    }
    if (self->suppressionStartTime > 0 && !suppressionRemains)
    {
        self->suppressionStartTime = 0;
        Scr_Notify(self->ent, scr_const.suppression_end, 0);
    }
    SentientInfo_Clear(&self->sentientInfo[other - level.sentients]);
    if ( other == Actor_GetTargetSentient(self) )
        Sentient_SetEnemy(self->sentient, 0, 1);
}

actor_s *__fastcall Actor_FirstActor(int iTeamFlags)
{
    int i; // [esp+4h] [ebp-4h]

    if ( iTeamFlags > 15
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp",
                    989,
                    0,
                    "%s",
                    "iTeamFlags <= (1 << TEAM_NUM_TEAMS) - 1") )
    {
        __debugbreak();
    }
    for ( i = 0; i < MAX_ACTORS; ++i )
    {
        if ( level.actors[i].inuse )
        {
            if ( !level.actors[i].sentient
                && !Assert_MyHandler(
                            "C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp",
                            998,
                            0,
                            "%s",
                            "level.actors[i].sentient") )
            {
                __debugbreak();
            }
            if ( (iTeamFlags & (1 << level.actors[i].sentient->eTeam)) != 0 )
                return &level.actors[i];
        }
    }
    return 0;
}

actor_s *__fastcall Actor_NextActor(actor_s *pPrevActor, int iTeamFlags)
{
    int i; // [esp+8h] [ebp-4h]

    if ( iTeamFlags > 15
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp",
                    1014,
                    0,
                    "%s",
                    "iTeamFlags <= (1 << TEAM_NUM_TEAMS) - 1") )
    {
        __debugbreak();
    }
    if ( !pPrevActor
        && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp", 1016, 0, "%s", "pPrevActor") )
    {
        __debugbreak();
    }
    if ( (pPrevActor < level.actors || pPrevActor >= &level.actors[MAX_ACTORS])
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp",
                    1017,
                    0,
                    "%s",
                    "pPrevActor >= level.actors && pPrevActor < level.actors + MAX_ACTORS") )
    {
        __debugbreak();
    }
    if ( pPrevActor != &level.actors[pPrevActor - level.actors]
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp",
                    1018,
                    0,
                    "%s",
                    "pPrevActor == level.actors + (pPrevActor - level.actors)") )
    {
        __debugbreak();
    }
    for ( i = pPrevActor - level.actors + 1; i < MAX_ACTORS; ++i )
    {
        if ( level.actors[i].inuse )
        {
            if ( !level.actors[i].sentient
                && !Assert_MyHandler(
                            "C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp",
                            1027,
                            0,
                            "%s",
                            "level.actors[i].sentient") )
            {
                __debugbreak();
            }
            if ( (iTeamFlags & (1 << level.actors[i].sentient->eTeam)) != 0 )
                return &level.actors[i];
        }
    }
    return 0;
}

void __fastcall Actor_NodeClaimRevoked(actor_s *self, int invalidTime)
{
    pathnode_t *node; // [esp+8h] [ebp-4h]

    if ( !self && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp", 1045, 0, "%s", "self") )
        __debugbreak();
    if ( !self->sentient
        && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp", 1046, 0, "%s", "self->sentient") )
    {
        __debugbreak();
    }
    node = self->sentient->pClaimedNode;
    if ( node )
    {
        if ( Actor_HasPath(self) && Actor_PointAt(self->Path.vFinalGoal, node->constant.vOrigin) )
            Actor_ClearPath(self);
        Path_MarkNodeInvalid(node, self->sentient->eTeam);
    }
}

char __fastcall Actor_KeepClaimedNode(actor_s *self)
{
    if ( !self && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp", 1082, 0, "%s", "self") )
        __debugbreak();
    if ( self->keepClaimedNode )
        return 1;
    if ( !self->keepClaimedNodeInGoal )
        return 0;
    if ( self->sentient->pClaimedNode
        && Actor_PointAtGoal(self->sentient->pClaimedNode->constant.vOrigin, &self->codeGoal) )
    {
        return 1;
    }
    self->keepClaimedNodeInGoal = 0;
    return 0;
}

void __fastcall Actor_ClearKeepClaimedNode(actor_s *self)
{
    if ( !self && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp", 1112, 0, "%s", "self") )
        __debugbreak();
    self->keepClaimedNode = 0;
    self->keepClaimedNodeInGoal = 0;
    Actor_ClearArrivalPos(self);
}

void __fastcall Actor_ClearArrivalPos(actor_s *self)
{
    if ( !self && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp", 1122, 0, "%s", "self") )
        __debugbreak();
    self->arrivalInfo.animscriptOverrideRunTo = 0;
    self->arrivalInfo.arrivalNotifyRequested = 0;
}

void __fastcall Actor_PreThink(actor_s *self)
{
    sentient_s *v1; // eax

    if ( !self && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp", 1179, 0, "%s", "self") )
        __debugbreak();
    if ( self->preThinkTime != level.time )
    {
        self->preThinkTime = level.time;
        //if ( SentientHandle::isDefined(&self->pFavoriteEnemy) )
        if ( self->pFavoriteEnemy.isDefined() )
        {
            //v1 = SentientHandle::sentient(&self->pFavoriteEnemy);
            v1 = self->pFavoriteEnemy.sentient();
            Actor_GetPerfectInfo(self, v1);
        }
        Actor_UpdateSight(self);
        Actor_UpdateThreat(self);
        Actor_UpdateLastEnemySightPos(self);
    }
}

void __fastcall Actor_PostThink(actor_s *self)
{
    if ( !self && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp", 1203, 0, "%s", "self") )
        __debugbreak();
    if ( self->eAnimMode == AI_ANIM_UNKNOWN
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp",
                    1204,
                    0,
                    "%s",
                    "self->eAnimMode != AI_ANIM_UNKNOWN") )
    {
        __debugbreak();
    }
    Actor_UpdateOriginAndAngles(self);
    if ( self->eAnimMode != AI_ANIM_MOVE_CODE )
    {
        if ( ai_showPaths->current.integer )
            Path_DebugDraw(&self->Path, self->ent->r.currentOrigin, 1, -1);
        if ( Actor_HasPath(self) )
            Path_UpdateLookahead_NonCodeMove(&self->Path, self->sentient->oldOrigin, self->ent->r.currentOrigin);
    }
    Actor_CheckNodeClaim(self);
    Actor_CheckClearNodeClaimCloseEnt(self);
}

void __fastcall Actor_CheckClearNodeClaimCloseEnt(actor_s *self)
{
    gentity_s *v1; // eax
    const pathnode_t *pClaimedNode; // [esp+4h] [ebp-4h]

    pClaimedNode = self->sentient->pClaimedNode;
    //if ( pClaimedNode && EntHandle::isDefined(&self->pCloseEnt) )
    if ( pClaimedNode && self->pCloseEnt.isDefined() )
    {
        //v1 = EntHandle::ent(&self->pCloseEnt);
        v1 = self->pCloseEnt.ent();
        if ( Actor_PointNearNode(v1->r.currentOrigin, pClaimedNode) )
            Actor_NodeClaimRevoked(self, 1000);
    }
}

void __fastcall Actor_CheckNodeClaim(actor_s *self)
{
    float *vFinalGoal; // [esp+0h] [ebp-14h]
    pathnode_t *node; // [esp+8h] [ebp-Ch]
    const pathnode_t *pClaimedNode; // [esp+10h] [ebp-4h]

    if ( self->Physics.bIsAlive
        && !self->fixedNode
        && !self->arrivalInfo.animscriptOverrideRunTo
        && !Actor_KeepClaimedNode(self) )
    {
        if ( Actor_HasPath(self) )
            vFinalGoal = self->Path.vFinalGoal;
        else
            vFinalGoal = self->ent->r.currentOrigin;
        pClaimedNode = self->sentient->pClaimedNode;
        if ( pClaimedNode )
        {
            if ( Actor_PointNearNode(vFinalGoal, pClaimedNode) || level.time < self->iTeamMoveWaitTime )
                return;
            Sentient_ClaimNode(self->sentient, 0);
        }
        node = Sentient_NearestNode(self->sentient);
        if ( node && Path_IsCoverNode(node) && Path_IsValidClaimNode(node) && Actor_PointNearNode(vFinalGoal, node) )
        {
            if ( Path_CanClaimNode(node, self->sentient) )
                Sentient_ClaimNode(self->sentient, node);
            else
                self->sentient->bNearestNodeValid = 0;
        }
    }
}

bool __fastcall Actor_IsDying(const actor_s *self)
{
    if ( !self && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp", 1441, 0, "%s", "self") )
        __debugbreak();
    return self->eState[self->stateLevel] == AIS_DEATH;
}

gentity_s *__fastcall Actor_GetTargetEntity(actor_s *self)
{
    if ( !self && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp", 1448, 0, "%s", "self") )
        __debugbreak();
    if ( !self->sentient
        && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp", 1449, 0, "%s", "self->sentient") )
    {
        __debugbreak();
    }
    //if ( EntHandle::isDefined(&self->sentient->targetEnt) )
    if (self->sentient->targetEnt.isDefined())
    {
        //return EntHandle::ent(&self->sentient->targetEnt);
        return self->sentient->targetEnt.ent();
    }
    else
        return 0;
}

sentient_s *__fastcall Actor_GetTargetSentient(actor_s *self)
{
    if ( !self && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp", 1457, 0, "%s", "self") )
        __debugbreak();
    if ( !self->sentient
        && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp", 1458, 0, "%s", "self->sentient") )
    {
        __debugbreak();
    }

    //if ( EntHandle::isDefined(&self->sentient->targetEnt) )
    if (self->sentient->targetEnt.isDefined())
    {
        //return EntHandle::ent(&self->sentient->targetEnt)->sentient;
        return self->sentient->targetEnt.ent()->sentient;
    }
    else
        return 0;
}

void __fastcall Actor_GetTargetPosition(actor_s *self, float *position)
{
    float *v2; // eax

    if ( !self && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp", 1469, 0, "%s", "self") )
        __debugbreak();
    if ( !self->sentient
        && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp", 1470, 0, "%s", "self->sentient") )
    {
        __debugbreak();
    }
    iassert(self->sentient->targetEnt.isDefined());

    //v2 = (float *)EntHandle::ent(&self->sentient->targetEnt);
    v2 = (float *)self->sentient->targetEnt.ent();
    *position = v2[73];
    v2 += 73;
    position[1] = v2[1];
    position[2] = v2[2];
}

void __fastcall Actor_GetTargetLookPosition(actor_s *self, float *position)
{
    gentity_s *targetEnt; // [esp+8h] [ebp-4h]

    if ( !self && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp", 1486, 0, "%s", "self") )
        __debugbreak();
    if ( !self->sentient
        && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp", 1487, 0, "%s", "self->sentient") )
    {
        __debugbreak();
    }

    iassert(self->sentient->targetEnt.isDefined());
    
    targetEnt = Actor_GetTargetEntity(self);
    if ( targetEnt->sentient )
        Sentient_GetEyePosition(targetEnt->sentient, position);
    else
        G_EntityCentroid(targetEnt, position);
}

gentity_s *__fastcall Actor_GetScriptTargetEntity(actor_s *self)
{
    if ( !self && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp", 1504, 0, "%s", "self") )
        __debugbreak();
    if ( !self->sentient
        && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp", 1505, 0, "%s", "self->sentient") )
    {
        __debugbreak();
    }
    //if ( EntHandle::isDefined(&self->sentient->scriptTargetEnt) )
    if ( self->sentient->scriptTargetEnt.isDefined() )
        return self->sentient->scriptTargetEnt.ent();
    else
        return 0;
}
#define ACTOR_CALL_THINK_REPEAT_MAX 10

void __cdecl Actor_Think(gentity_s *self)
{
    const char *v1; // eax
    bool isRagdoll; // [esp+4Bh] [ebp-15h]
    actor_think_result_t result; // [esp+4Ch] [ebp-14h]
    bool originChanged; // [esp+52h] [ebp-Eh]
    bool updateProne; // [esp+53h] [ebp-Dh]
    int callThinkCounter; // [esp+54h] [ebp-Ch]
    actor_s *actor; // [esp+58h] [ebp-8h]
    bool anglesChanged; // [esp+5Fh] [ebp-1h]
    int savedregs; // [esp+60h] [ebp+0h] BYREF
    callThinkCounter = 0;
    if ( g_ai->current.enabled )
    {
        iassert(self);
        actor = self->actor;
        iassert(actor);
        iassert(actor->inuse);

        if (DB_IsIW3CampaignSession() && T4Actor_IsCampaignInitializationPending(actor))
        {
            self->nextthink = 0;
            return;
        }

        if ( Com_GetServerDObj(self->s.number) )
        {
            iassert(actor->ent);
            iassert(actor->ent == self);
            iassert(actor->sentient);
            iassert(actor->sentient->ent == self);
            iassert(self->sentient == actor->sentient);
            iassert(self->client == NULL);
        if (Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname"))
            || DB_IsT4CampaignSession())
            Actor_DecaySuppressionLines(actor);
        Actor_UpdateCrosshairName(self);
            bcassert(actor->stateLevel, ARRAY_COUNT(actor->eState));
            iassert(actor->eState[actor->stateLevel] > AIS_INVALID && actor->eState[actor->stateLevel] < AIS_COUNT);
            iassert(actor->Path.iPathEndTime >= 0);
            iassert(actor->Path.iPathEndTime <= level.time + ACTOR_STOP_TIME);

            if ( actor->Physics.bIsAlive )
                Actor_UpdatePileUp(actor);

            result = ACTOR_THINK_REPEAT;
            while ( result == ACTOR_THINK_REPEAT )
            {
                result = Actor_CallThink(actor);
                if (!actor->inuse || actor->ent != self || self->actor != actor || !self->r.inuse
                    || !actor->sentient || self->sentient != actor->sentient
                    || !actor->sentient->inuse || actor->sentient->ent != self)
                {
                    Com_Printf(CON_CHANNEL_SERVER,
                        "Actor_Think stopped after entity %u was removed during its think callback at time %d.\n",
                        self->s.number, level.time);
                    return;
                }
                callThinkCounter++;
                iassert(callThinkCounter < ACTOR_CALL_THINK_REPEAT_MAX);
            }

            originChanged = !(self->r.currentOrigin[0] == actor->sentient->oldOrigin[0]
                           && self->r.currentOrigin[1] == actor->sentient->oldOrigin[1]
                           && self->r.currentOrigin[2] == actor->sentient->oldOrigin[2]);

            Vec3Copy(self->r.currentOrigin, actor->sentient->oldOrigin);

            // set lerp.pos
            isRagdoll = Com_IsRagdollTrajectory(&self->s.lerp.pos);
            // Keep T4 ragdoll actors marked as interpolated in the IW3 MP
            // trajectory ABI. WaW uses value 14 here, but IW3's BG trajectory
            // evaluator only accepts TR_RAGDOLL_INTERPOLATE (11).
            self->s.lerp.pos.trType = isRagdoll ? TR_RAGDOLL_INTERPOLATE : TR_INTERPOLATE;
            Vec3Copy(self->r.currentOrigin, self->s.lerp.pos.trBase);

            anglesChanged = !(self->r.currentAngles[0] == self->s.lerp.apos.trBase[0]
                           && self->r.currentAngles[1] == self->s.lerp.apos.trBase[1]
                           && self->r.currentAngles[2] == self->s.lerp.apos.trBase[2]);

            updateProne = originChanged || anglesChanged;

            // set lerp.apos
            isRagdoll = Com_IsRagdollTrajectory(&self->s.lerp.apos);
            self->s.lerp.apos.trType = isRagdoll ? TR_RAGDOLL_INTERPOLATE : TR_INTERPOLATE;
            Vec3Copy(self->r.currentAngles, self->s.lerp.apos.trBase);

            if ( originChanged )
            {
                SV_LinkEntity(self);
                Actor_PostPhysics(&actor->Physics);
            }
            if ( Sentient_NearestNodeDirty(actor->sentient, originChanged) )
                Sentient_InvalidateNearestNode(actor->sentient);

            Sentient_BanNearNodes(actor->sentient);

            if ( !BG_ActorIsProne(&actor->ProneInfo, level.time) )
                actor->Physics.prone = 0;

            Actor_UpdateLookAt(actor);

            if ( actor->delayedDeath && !Actor_InScriptedState(actor) )
                G_Damage(self, 0, 0, 0, self->r.currentOrigin, self->health + 1, 0, 0, 0xFFFFFFFF, HITLOC_HEAD, 0, 0, 0);

            if ( self->actor->Physics.bIsAlive && !self->actor->ignoreTriggers )
                G_DoTouchTriggers(self);

            if ( result != ACTOR_THINK_MOVE_TO_BODY_QUEUE )
                Actor_CheckNotify(actor);

            Actor_UpdateActorInfo(self);
            if ( g_debugLocDamage->current.integer == 1 && SV_DObjExists(self) )
            {
                int partBits[5]; // [esp+34h] [ebp-2Ch] BYREF
                memset(partBits, 255, sizeof(partBits));
                G_DObjCalcPose(self, partBits);
                SV_XModelDebugBoxes(self);
            }
            if ( result != ACTOR_THINK_MOVE_TO_BODY_QUEUE || Actor_BecomeCorpse(self) )
                self->nextthink = level.time + 50;
            else
                G_FreeEntity(self);
        }
        else
        {
            Com_Printf(18, "^3Deleting AI without a model.\n");
            Scr_Notify(self, scr_const.death, 0);
            G_FreeEntity(self);
        }
    }
    else //     if ( g_ai->current.enabled )
    {
        self->nextthink = level.time + 50;
    }
}

actor_think_result_t __fastcall Actor_CallThink(actor_s *self)
{
    const char *v1; // eax
    bool v3; // [esp+10h] [ebp-40h]
    float *currentOrigin; // [esp+28h] [ebp-28h]
    actor_think_result_t eThinkResult; // [esp+2Ch] [ebp-24h]
    int savedregs; // [esp+50h] [ebp+0h] BYREF

    if ( !self && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp", 1349, 0, "%s", "self") )
        __debugbreak();
    if ( !self->sentient
        && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp", 1350, 0, "%s", "self->sentient") )
    {
        __debugbreak();
    }
    if ( self->stateLevel >= 6
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp",
                    1351,
                    0,
                    "self->stateLevel doesn't index ARRAY_COUNT( self->eState )\n\t%i not in [0, %i)",
                    self->stateLevel,
                    6) )
    {
        __debugbreak();
    }
    if ( !AIFuncTable[self->species][self->eState[self->stateLevel]].pfnThink
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp",
                    1352,
                    0,
                    "%s\n\t(self->eState[self->stateLevel]) = %i",
                    "(AIFuncTable[self->species][self->eState[self->stateLevel]].pfnThink)",
                    self->eState[self->stateLevel]) )
    {
        __debugbreak();
    }
    //BLOPS_NULLSUB();
    if ( self->transitionCount )
    {
        Actor_ThinkStateTransitions(self);
        if ( self->transitionCount )
        {
            if ( !Assert_MyHandler(
                            "C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp",
                            1362,
                            0,
                            "%s",
                            "self->transitionCount == 0") )
                __debugbreak();
        }
    }
    Actor_UpdateCloseEnt(self);
    // BO1's CM_CheckForTraps is a Havok physObjId sweep used to damage AI
    // trapped by fast-moving physics objects. KisakCOD MP has no matching
    // physical-object velocity service; actor/world collision remains handled
    // by the normal trace-based actor movement path.
    currentOrigin = self->ent->r.currentOrigin;
    self->Physics.vOrigin[0] = *currentOrigin;
    self->Physics.vOrigin[1] = currentOrigin[1];
    self->Physics.vOrigin[2] = currentOrigin[2];
    //eThinkResult = ((int (__thiscall *)(actor_s *))AIFuncTable[self->species][self->eState[self->stateLevel]].pfnThink)(self);
    eThinkResult = (actor_think_result_t)((int (__thiscall *)(actor_s *))AIFuncTable[self->species][self->eState[self->stateLevel]].pfnThink)(self);
    if ( (unsigned int)eThinkResult > ACTOR_THINK_MOVE_TO_BODY_QUEUE
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp",
                    1377,
                    0,
                    "%s",
                    "eThinkResult == ACTOR_THINK || eThinkResult == ACTOR_THINK_REPEAT || eThinkResult == ACTOR_THINK_MOVE_TO_BODY_QUEUE") )
    {
        __debugbreak();
    }
    if ( self->Path.wPathLen > 1
        && self->Path.pts[self->Path.wPathLen - 2].fOrigLength < self->Path.fCurrLength )
    {
        v1 = va(
                     "self->Path.fCurrLength: %g, self->Path.pts[self->Path.wPathLen - 2].fOrigLength: %g",
                     self->Path.fCurrLength,
                     self->Path.pts[self->Path.wPathLen - 2].fOrigLength);
        if ( !Assert_MyHandler(
                        "C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp",
                        1379,
                        0,
                        "%s\n\t%s",
                        "self->Path.wPathLen <= 1 || self->Path.fCurrLength <= self->Path.pts[self->Path.wPathLen - 2].fOrigLength",
                        v1) )
            __debugbreak();
    }
    if ( Path_HasNegotiationNode(&self->Path)
        && (self->Path.pts[self->Path.wNegotiationStartNode].iNodeNum < 0
         || self->Path.wNegotiationStartNode <= 0
         || self->Path.pts[self->Path.wNegotiationStartNode - 1].iNodeNum < 0)
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp",
                    1380,
                    0,
                    "%s",
                    "!Path_HasNegotiationNode( &self->Path ) || (self->Path.pts[self->Path.wNegotiationStartNode].iNodeNum >= 0 && "
                    "self->Path.pts[self->Path.wNegotiationStartNode - 1].iNodeNum >= 0)") )
    {
        __debugbreak();
    }
    if ( self->Path.wPathLen && self->Path.wNegotiationStartNode == self->Path.wPathLen - 1 )
    {
        v3 = self->Path.pts[self->Path.wNegotiationStartNode].vOrigPoint[0] == self->Path.vCurrPoint[0]
            && self->Path.pts[self->Path.wNegotiationStartNode].vOrigPoint[1] == self->Path.vCurrPoint[1]
            && self->Path.pts[self->Path.wNegotiationStartNode].vOrigPoint[2] == self->Path.vCurrPoint[2];
        if ( !v3
            && !Assert_MyHandler(
                        "C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp",
                        1381,
                        0,
                        "%s",
                        "!self->Path.wPathLen || !Path_AtEndOrNegotiation( &self->Path ) || Vec3Compare( self->Path.pts[self->Path.wN"
                        "egotiationStartNode].vOrigPoint, self->Path.vCurrPoint )") )
        {
            __debugbreak();
        }
    }
    if ( self->Path.wPathLen
        && self->Path.lookaheadNextNode >= self->Path.wPathLen
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp",
                    1382,
                    0,
                    "%s",
                    "!self->Path.wPathLen || (self->Path.lookaheadNextNode < self->Path.wPathLen)") )
    {
        __debugbreak();
    }
    if ( self->Path.wPathLen
        && self->Path.fLookaheadDistToNextNode != 0.0
        && self->Path.lookaheadNextNode >= self->Path.wPathLen - 1
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp",
                    1383,
                    0,
                    "%s",
                    "!self->Path.wPathLen || !self->Path.fLookaheadDistToNextNode || (self->Path.lookaheadNextNode < self->Path.wPathLen - 1)") )
    {
        __debugbreak();
    }
    //BLOPS_NULLSUB();
    return eThinkResult;
}

void __fastcall Actor_UpdateCloseEnt(actor_s *self)
{
    gentity_s *v1; // eax
    gentity_s *v2; // eax
    float *currentOrigin; // [esp+8h] [ebp-28h]
    float v5; // [esp+10h] [ebp-20h]
    float v6; // [esp+14h] [ebp-1Ch]
    float distSqr; // [esp+18h] [ebp-18h]
    actor_s *closeActor; // [esp+1Ch] [ebp-14h]
    float delta[2]; // [esp+20h] [ebp-10h] BYREF
    int clientNum; // [esp+28h] [ebp-8h]
    gentity_s *player; // [esp+2Ch] [ebp-4h]

    if ( !self && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp", 1277, 0, "%s", "self") )
        __debugbreak();
    //if ( EntHandle::isDefined(&self->pCloseEnt) )
    if ( self->pCloseEnt.isDefined() )
    {
        closeActor =    self->pCloseEnt.ent()->actor;
        currentOrigin = self->pCloseEnt.ent()->r.currentOrigin;
        v5 = *currentOrigin - self->ent->r.currentOrigin[0];
        v6 = currentOrigin[1] - self->ent->r.currentOrigin[1];
        if ( (float)((float)(v5 * v5) + (float)(v6 * v6)) < 1406.25 )
        {
            if ( !closeActor || closeActor->pPileUpEnt != self->ent )
                goto LABEL_14;
        }
        else if ( closeActor
                     && closeActor->pCloseEnt.isDefined()
                     && closeActor->pCloseEnt.ent() == self->ent)
        {
            closeActor->pCloseEnt.setEnt(0);
        }
        //EntHandle::setEnt(&self->pCloseEnt, 0);
        self->pCloseEnt.setEnt(0);
    }
LABEL_14:
    for ( clientNum = 0; clientNum < level.maxclients; ++clientNum )
    {
        player = G_GetPlayer(clientNum);

        //if ( player->sentient && EntHandle::isDefined(&self->pCloseEnt) && EntHandle::ent(&self->pCloseEnt) != player )
        if ( player->sentient && self->pCloseEnt.isDefined() && self->pCloseEnt.ent() != player)
            Actor_UpdatePlayerPush(self, player);
    }
    //if ( EntHandle::isDefined(&self->pCloseEnt) )
    if ( self->pCloseEnt.isDefined() )
    {
        iassert(self->pCloseEnt.isDefined());
        
        v1 = self->pCloseEnt.ent();
        distSqr = Vec2DistanceSq(self->ent->r.currentOrigin, v1->r.currentOrigin);
        if ( distSqr >= 900.0 && !self->pPileUpActor && self->eAnimMode == AI_ANIM_MOVE_CODE && Actor_HasPath(self) )
        {
            v2 = self->pCloseEnt.ent();
            Vec2Sub(self->ent->r.currentOrigin, v2->r.currentOrigin, delta);
            if ( (float)((float)(self->Path.lookaheadDir[0] * delta[0]) + (float)(self->Path.lookaheadDir[1] * delta[1])) > 0.0 )
                self->pCloseEnt.setEnt(0);
        }
    }
}

void Vec2Sub(const vec2r a, const vec2r b, vec2r diff)
{
    diff[0] = a[0] - b[0];
    diff[1] = a[1] - b[1];
}

void __fastcall Actor_UpdatePlayerPush(actor_s *self, gentity_s *player)
{
    float *velocity; // [esp+8h] [ebp-44h]
    float mins[3]; // [esp+24h] [ebp-28h] BYREF
    int playerTeamFlags; // [esp+30h] [ebp-1Ch]
    float offset[3]; // [esp+34h] [ebp-18h]
    float maxs[3]; // [esp+40h] [ebp-Ch] BYREF

    if ( !self && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp", 1231, 0, "%s", "self") )
        __debugbreak();
    if ( !self->ent
        && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp", 1232, 0, "%s", "self->ent") )
    {
        __debugbreak();
    }
    if ( !self->sentient
        && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp", 1233, 0, "%s", "self->sentient") )
    {
        __debugbreak();
    }
    if ( !player && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp", 1235, 0, "%s", "player") )
        __debugbreak();
    if ( !player->client
        && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp", 1236, 0, "%s", "player->client") )
    {
        __debugbreak();
    }
    if ( !player->sentient
        && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp", 1237, 0, "%s", "player->sentient") )
    {
        __debugbreak();
    }
    if (!self->bDontAvoidPlayer
        && (self->Physics.iTraceMask & 0x2000000) != 0
        && self->eState[self->stateLevel] != AIS_TURRET)
    {
        playerTeamFlags = ~(1 << Sentient_EnemyTeam(player->sentient->eTeam));
        if ( (playerTeamFlags & (1 << self->sentient->eTeam)) != 0 )
        {
            velocity = player->client->ps.velocity;
            offset[0] = (float)(0.1 * *velocity) + player->r.currentOrigin[0];
            offset[1] = (float)(0.1 * velocity[1]) + player->r.currentOrigin[1];
            offset[2] = (float)(0.1 * velocity[2]) + player->r.currentOrigin[2];
            mins[0] = offset[0] + -15.0;
            mins[1] = offset[1] + -15.0;
            mins[2] = offset[2] + 0.0;
            maxs[0] = offset[0] + 15.0;
            maxs[1] = offset[1] + 15.0;
            maxs[2] = offset[2] + 70.0;
            if ( SV_EntityContact(mins, maxs, self->ent) )
            {
                if ( Actor_AtClaimNode(self) )
                    Sentient_StealClaimNode(player->sentient, self->sentient);
                self->pCloseEnt.setEnt(player);
            }
        }
    }
}

void __fastcall Actor_CheckNotify(actor_s *self)
{
    if ( !self && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp", 1419, 0, "%s", "self") )
        __debugbreak();
    if ( !self->sentient
        && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp", 1420, 0, "%s", "self->sentient") )
    {
        __debugbreak();
    }
    if ( !self->ent
        && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp", 1421, 0, "%s", "self->ent") )
    {
        __debugbreak();
    }
    if ( Actor_CheckGoalNotify(self) )
    {
        if (DB_IsT4CoopSession() && self->species == AI_SPECIES_ZOMBIE
            && self->ent->s.number < MAX_GENTITIES)
        {
            const unsigned int entnum = self->ent->s.number;
            const float *goal = self->scriptGoal.pos;
            const bool goalChanged = !s_t4ZombieGoalNotifyLogged[entnum]
                || fabsf(goal[0] - s_t4ZombieLastGoalNotify[entnum][0]) > 0.01f
                || fabsf(goal[1] - s_t4ZombieLastGoalNotify[entnum][1]) > 0.01f
                || fabsf(goal[2] - s_t4ZombieLastGoalNotify[entnum][2]) > 0.01f;
            if (goalChanged)
            {
                s_t4ZombieGoalNotifyLogged[entnum] = true;
                Vec3Copy(goal, s_t4ZombieLastGoalNotify[entnum]);
                if ((Dvar_GetInt("developer") != 0))
                    Com_Printf(CON_CHANNEL_AI,
                    "T4 zombie goal reached: entity %u origin [%.1f %.1f %.1f] scriptGoal [%.1f %.1f %.1f] codeGoal [%.1f %.1f %.1f] pathNodes %d.\n",
                    entnum,
                    self->ent->r.currentOrigin[0], self->ent->r.currentOrigin[1], self->ent->r.currentOrigin[2],
                    goal[0], goal[1], goal[2],
                    self->codeGoal.pos[0], self->codeGoal.pos[1], self->codeGoal.pos[2],
                    Path_Exists(&self->Path) ? self->Path.wPathLen : 0);
            }
        }
        Scr_Notify(self->ent, scr_const.goal, 0);
    }
    if ( self->arrivalInfo.animscriptOverrideRunTo )
    {
        if ( Actor_PointAt(self->ent->r.currentOrigin, self->arrivalInfo.animscriptOverrideRunToPos) )
        {
            Scr_Notify(self->ent, ActorRuntime_NotifyString("runto_arrived"), 0);
            self->arrivalInfo.animscriptOverrideRunTo = 0;
        }
    }
}

bool __fastcall Actor_CheckGoalNotify(actor_s *self)
{
    pathnode_t *node; // [esp+18h] [ebp-8h]
    float fAngleDelta; // [esp+1Ch] [ebp-4h]

    if ( !Actor_IsAtScriptGoal(self) )
        return 0;
    if ( self->ScriptOrient.eMode )
        return 1;
    if ( self->CodeOrient.eMode != AI_ORIENT_TO_GOAL )
        return 1;
    node = self->sentient->pClaimedNode;
    if ( !node || Path_IsCoverNode(node) || !Path_IsValidClaimNode(node) )
        return 1;
    fAngleDelta = AngleNormalize180(node->constant.fAngle - self->ent->r.currentAngles[1]);
    return fAngleDelta >= (-(ACTOR_GOAL_ANGLE_TOLERANCE)) && fAngleDelta <= 20.0;
}

int __cdecl Actor_UpdateActorInfo(gentity_s *ent)
{
    actor_s *actor; // [esp+4h] [ebp-8h]
    unsigned int actorNum; // [esp+8h] [ebp-4h]

    if ( !ent && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp", 1516, 0, "%s", "ent") )
        __debugbreak();
    actor = ent->actor;
    if ( !actor && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp", 1519, 0, "%s", "actor") )
        __debugbreak();
    if ( !actor->inuse
        && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp", 1520, 0, "%s", "actor->inuse") )
    {
        __debugbreak();
    }
    actorNum = G_GetActorIndex(actor);
    if ( actorNum >= MAX_ACTORS
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp",
                    1523,
                    0,
                    "actorNum doesn't index MAX_ACTORS\n\t%i not in [0, %i)",
                    actorNum,
                    16) )
    {
        __debugbreak();
    }
    ent->s.lerp.u.actor.actorNum = actorNum;
    if ( ent->sentient->eTeam != TEAM_SPECTATOR )
        ent->s.lerp.u.actor.team = ent->sentient->eTeam;
    return 0;
}

bool __cdecl Actor_InScriptedState(const actor_s *self)
{
    if ( !self && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp", 1729, 0, "%s", "self") )
        __debugbreak();
    return Actor_IsStateOnStack(self, AIS_SCRIPTEDANIM) || Actor_IsStateOnStack(self, AIS_NEGOTIATION) != 0;
}

void __cdecl Actor_Touch(gentity_s *self, gentity_s *other, int __formal)
{
    actor_s *actor; // [esp+4h] [ebp-4h]

    actor = self->actor;
    if ( !actor && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp", 1746, 0, "%s", "actor") )
        __debugbreak();
    if ( !actor->inuse
        && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp", 1747, 0, "%s", "actor->inuse") )
    {
        __debugbreak();
    }
    if ( actor->stateLevel >= 6
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp",
                    1756,
                    0,
                    "actor->stateLevel doesn't index ARRAY_COUNT( actor->eState )\n\t%i not in [0, %i)",
                    actor->stateLevel,
                    6) )
    {
        __debugbreak();
    }
    if ( (actor->eState[actor->stateLevel] <= AIS_INVALID || actor->eState[actor->stateLevel] >= AIS_COUNT)
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp",
                    1757,
                    0,
                    "%s\n\t(actor->eState[actor->stateLevel]) = %i",
                    "(actor->eState[actor->stateLevel] > AIS_INVALID && actor->eState[actor->stateLevel] < AIS_COUNT)",
                    actor->eState[actor->stateLevel]) )
    {
        __debugbreak();
    }
    if ( !AIFuncTable[actor->species][actor->eState[actor->stateLevel]].pfnTouch
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp",
                    1758,
                    0,
                    "%s\n\t(actor->eState[actor->stateLevel]) = %i",
                    "(AIFuncTable[actor->species][actor->eState[actor->stateLevel]].pfnTouch)",
                    actor->eState[actor->stateLevel]) )
    {
        __debugbreak();
    }
    AIFuncTable[actor->species][actor->eState[actor->stateLevel]].pfnTouch(actor, other);
}

void __cdecl Actor_Pain(
                gentity_s *self,
                gentity_s *pAttacker,
                int iDamage,
                const float *vPoint,
                int iMod,
                const float *vDir,
                hitLocation_t hitLoc,
                int weaponIdx)
{
    unsigned __int16 HitLocationString; // ax
    char *v9; // eax
    float angle; // [esp+0h] [ebp-20h]
    actor_s *actor; // [esp+1Ch] [ebp-4h]

    actor = self->actor;
    if ( !actor && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp", 1775, 0, "%s", "actor") )
        __debugbreak();
    if ( !actor->inuse
        && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp", 1776, 0, "%s", "actor->inuse") )
    {
        __debugbreak();
    }
    if ( !vDir && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp", 1777, 0, "%s", "vDir") )
        __debugbreak();

    nanassertvec3(vDir);

    // IW4 campaign marks the actor's claimed cover node as dangerous when it
    // takes pain. Keep the deadline in the IW4 path sidecar; this node state is
    // not shared with the CoD4/T4 iFreeTime or iValidTime fields.
    if (DB_IsIW4CampaignSession() && self->sentient && self->sentient->pClaimedNode)
    {
        const int teamIndex = static_cast<int>(self->sentient->eTeam) - static_cast<int>(TEAM_AXIS);
        if (teamIndex >= 0 && teamIndex < 3)
            IW4Path_MarkDangerousNode(self->sentient->pClaimedNode,
                static_cast<unsigned int>(teamIndex), level.time);
    }

    if ( actor->stateLevel >= 6
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp",
                    1797,
                    0,
                    "actor->stateLevel doesn't index ARRAY_COUNT( actor->eState )\n\t%i not in [0, %i)",
                    actor->stateLevel,
                    6) )
    {
        __debugbreak();
    }
    if ( (actor->eState[actor->stateLevel] <= AIS_INVALID || actor->eState[actor->stateLevel] >= AIS_COUNT)
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp",
                    1798,
                    0,
                    "%s\n\t(actor->eState[actor->stateLevel]) = %i",
                    "(actor->eState[actor->stateLevel] > AIS_INVALID && actor->eState[actor->stateLevel] < AIS_COUNT)",
                    actor->eState[actor->stateLevel]) )
    {
        __debugbreak();
    }
    actor->iDamageTaken = iDamage;
    angle = vectoyaw(vDir) - self->r.currentAngles[1];
    actor->iDamageYaw = (int)AngleNormalize180(angle);
    actor->damageDir[0] = *vDir;
    actor->damageDir[1] = vDir[1];
    actor->damageDir[2] = vDir[2];
    HitLocationString = G_GetHitLocationString(hitLoc);
    Scr_SetString(&actor->damageHitLoc, HitLocationString, SCRIPTINSTANCE_SERVER);
    Scr_SetString(&actor->damageMod, *modNames[iMod], SCRIPTINSTANCE_SERVER);
    if ( pAttacker )
    {
        if ( !BG_GetWeaponDef(weaponIdx)
            && !Assert_MyHandler(
                        "C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp",
                        1810,
                        0,
                        "%s",
                        "BG_GetWeaponDef( weaponIdx )") )
        {
            __debugbreak();
        }
        v9 = (char *)BG_GetWeaponDef(weaponIdx)->szInternalName;
        Scr_SetStringFromCharString(&actor->damageWeapon, v9);
    }
    if ( !AIFuncTable[actor->species][actor->eState[actor->stateLevel]].pfnPain
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp",
                    1815,
                    0,
                    "%s",
                    "AIFuncTable[actor->species][actor->eState[actor->stateLevel]].pfnPain") )
    {
        __debugbreak();
    }
    AIFuncTable[actor->species][actor->eState[actor->stateLevel]].pfnPain(
        actor,
        pAttacker,
        iDamage,
        vPoint,
        iMod,
        vDir,
        hitLoc);
    self->sentient->lastAttacker.setEnt(pAttacker);
    if ( pAttacker->sentient )
        Actor_WasAttackedBy(actor, pAttacker->sentient);
    if ( !actor->sentient->syncedMeleeEnt.isDefined() && actor->allowPain)
    {
        if ( Actor_PushState(actor, AIS_PAIN) )
            Actor_KillAnimScript(actor);
    }
}

void __cdecl Actor_Die(
                gentity_s *self,
                gentity_s *pInflictor,
                gentity_s *pAttacker,
                int iDamage,
                int iMod,
                const int iWeapon,
                const float *vDir,
                const hitLocation_t hitLoc,
                int timeOffset)
{
    unsigned __int16 HitLocationString; // ax
    float angle; // [esp+0h] [ebp-1Ch]
    actor_s *actor; // [esp+18h] [ebp-4h]

    actor = self->actor;
    if ( !actor && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp", 1848, 0, "%s", "actor") )
        __debugbreak();
    if ( !actor->inuse
        && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp", 1849, 0, "%s", "actor->inuse") )
    {
        __debugbreak();
    }
    if (DB_IsT4CoopSession() && actor->species == AI_SPECIES_ZOMBIE)
    {
        if ((Dvar_GetInt("developer") != 0))
            Com_Printf(18,
            "T4 zombie Actor_Die: entity %d health %d damage %d inflictor %d attacker %d means %d weapon %d origin [%.1f %.1f %.1f].\n",
            self->s.number, self->health, iDamage,
            pInflictor ? pInflictor->s.number : -1,
            pAttacker ? pAttacker->s.number : -1,
            iMod, iWeapon,
            self->r.currentOrigin[0], self->r.currentOrigin[1], self->r.currentOrigin[2]);
    }
    if ( !vDir && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp", 1850, 0, "%s", "vDir") )
        __debugbreak();

    nanassertvec3(vDir);

    if ( !actor->ent
        && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp", 1864, 0, "%s", "actor->ent") )
    {
        __debugbreak();
    }
    if ( actor->ent->health > 0
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp",
                    1865,
                    0,
                    "%s\n\t(actor->ent->health) = %i",
                    "(actor->ent->health <= 0)",
                    actor->ent->health) )
    {
        __debugbreak();
    }
    if ( actor->stateLevel >= 6
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp",
                    1866,
                    0,
                    "actor->stateLevel doesn't index ARRAY_COUNT( actor->eState )\n\t%i not in [0, %i)",
                    actor->stateLevel,
                    6) )
    {
        __debugbreak();
    }
    if ( (actor->eState[actor->stateLevel] <= AIS_INVALID || actor->eState[actor->stateLevel] >= AIS_COUNT)
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp",
                    1867,
                    0,
                    "%s\n\t(actor->eState[actor->stateLevel]) = %i",
                    "(actor->eState[actor->stateLevel] > AIS_INVALID && actor->eState[actor->stateLevel] < AIS_COUNT)",
                    actor->eState[actor->stateLevel]) )
    {
        __debugbreak();
    }
    if ( actor->eState[actor->stateLevel] != AIS_DEATH )
    {
        Scr_ActorKilled(self, pInflictor, pAttacker, iDamage, iMod, iWeapon, (float*)vDir, hitLoc, timeOffset);
        actor->iDamageTaken = iDamage;
        actor->damageDir[0] = *vDir;
        actor->damageDir[1] = vDir[1];
        actor->damageDir[2] = vDir[2];
        angle = vectoyaw(vDir) - self->r.currentAngles[1];
        actor->iDamageYaw = (int)AngleNormalize180(angle);
        HitLocationString = G_GetHitLocationString(hitLoc);
        Scr_SetString(&actor->damageHitLoc, HitLocationString, SCRIPTINSTANCE_SERVER);
        Scr_SetString(&actor->damageMod, *modNames[iMod], SCRIPTINSTANCE_SERVER);
        const WeaponDef *damageWeapon = BG_GetWeaponDef(iWeapon);
        Scr_SetStringFromCharString(&actor->damageWeapon, damageWeapon->szInternalName);
        Actor_ForceState(actor, AIS_DEATH);
        actor->Physics.bIsAlive = 0;
        actor->delayedDeath = false;
        self->sentient->lastAttacker.setEnt(pAttacker);
        Scr_SetString(&self->targetname, 0, SCRIPTINSTANCE_SERVER);
        Actor_KillAnimScript(actor);
    }
}

bool __cdecl usingCodeGoal(actor_s *actor)
{
    int v2; // [esp+0h] [ebp-10h]
    bool v3; // [esp+4h] [ebp-Ch]

    v2 = 0;
    if ( actor->codeGoalSrc )
    {
        if ( actor->scriptGoalEnt.isDefined() )
            return 1;
        v3 = actor->scriptGoal.pos[0] == actor->codeGoal.pos[0]
            && actor->scriptGoal.pos[1] == actor->codeGoal.pos[1]
            && actor->scriptGoal.pos[2] == actor->codeGoal.pos[2];
        if ( !v3 || actor->scriptGoal.radius != actor->codeGoal.radius )
            return 1;
    }
    return v2;
}

bool __cdecl isNodeInRegion(pathnode_t *node, gentity_s *volume)
{
    if ( !node && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp", 1971, 0, "%s", "node") )
        __debugbreak();
    if ( !volume && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp", 1972, 0, "%s", "volume") )
        __debugbreak();
    return SV_EntityContact(node->constant.vOrigin, node->constant.vOrigin, volume);
}

void __fastcall Actor_DebugDrawNodesInVolume(actor_s *self)
{
    pathnode_t *node; // [esp+18h] [ebp-181Ch]
    gentity_s *volume; // [esp+1Ch] [ebp-1818h]
    int i; // [esp+20h] [ebp-1814h]
    pathsort_t nodes[512]; // [esp+24h] [ebp-1810h] BYREF
    float pos[3]; // [esp+1824h] [ebp-10h] BYREF
    int v7; // [esp+1830h] [ebp-4h]

    Vec3Copy(level.clients[0].ps.origin, pos);
    volume = self->codeGoal.volume;
    if ( !volume && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp", 1992, 0, "%s", "volume") )
        __debugbreak();
    v7 = Path_NodesInCylinder(self->codeGoal.pos, self->codeGoal.radius, self->codeGoal.height, nodes, 512, 540668);
    for ( i = 0; i < v7; ++i )
    {
        node = nodes[i].node;
        if ( isNodeInRegion(node, volume) )
            Path_DrawDebugNode(pos, node);
    }
}

void __cdecl Actor_EntInfo(gentity_s *self, float *source)
{
    gentity_s *v2; // eax
    char *v3; // eax
    char *v4; // eax
    char *v5; // eax
    char *v6; // eax
    char *v7; // eax
    char *v8; // eax
    char *v9; // eax
    char *v10; // eax
    const char *v11; // eax
    char *v12; // eax
    const char *v13; // eax
    char *v14; // eax
    char *v15; // eax
    char *v16; // eax
    gentity_s *v17; // eax
    char *v18; // eax
    char *v19; // eax
    char *v20; // eax
    const char *v21; // [esp+14h] [ebp-998h]
    const char *v22; // [esp+1Ch] [ebp-990h]
    const char *v23; // [esp+20h] [ebp-98Ch]
    unsigned int missCount; // [esp+24h] [ebp-988h]
    int number; // [esp+28h] [ebp-984h]
    const char *v26; // [esp+2Ch] [ebp-980h]
    const char *v27; // [esp+30h] [ebp-97Ch]
    const float *v28; // [esp+34h] [ebp-978h]
    const char *v29; // [esp+38h] [ebp-974h]
    const char *v30; // [esp+3Ch] [ebp-970h]
    float v31; // [esp+70h] [ebp-93Ch]
    float v[3]; // [esp+90h] [ebp-91Ch] BYREF
    float myPos[3]; // [esp+9Ch] [ebp-910h] BYREF
    float enemyPos[3]; // [esp+A8h] [ebp-904h]
    float range; // [esp+B4h] [ebp-8F8h]
    float pos[3]; // [esp+B8h] [ebp-8F4h] BYREF
    float fact; // [esp+C4h] [ebp-8E8h]
    int cycleTime; // [esp+C8h] [ebp-8E4h]
    float timingColor[3]; // [esp+CCh] [ebp-8E0h] BYREF
    float v40; // [esp+D8h] [ebp-8D4h]
    float vAngles[3]; // [esp+DCh] [ebp-8D0h] BYREF
    float fBaseYaw; // [esp+E8h] [ebp-8C4h]
    float vColor[4]; // [esp+ECh] [ebp-8C0h] BYREF
    float vDelta[3]; // [esp+FCh] [ebp-8B0h] BYREF
    float vDebugTargetPosition[3]; // [esp+108h] [ebp-8A4h] BYREF
    float goalYaw[3]; // [esp+114h] [ebp-898h] BYREF
    float rawYaw; // [esp+120h] [ebp-88Ch]
    vis_cache_t *pCached; // [esp+124h] [ebp-888h]
    unsigned int i; // [esp+128h] [ebp-884h]
    char header[32]; // [esp+12Ch] [ebp-880h] BYREF
    char buffer[2048]; // [esp+14Ch] [ebp-860h] BYREF
    char *pszText; // [esp+950h] [ebp-5Ch]
    DObj_s *obj; // [esp+954h] [ebp-58h]
    bool drawLines; // [esp+95Bh] [ebp-51h]
    float delta[3]; // [esp+95Ch] [ebp-50h] BYREF
    float xyz[3]; // [esp+968h] [ebp-44h] BYREF
    float dist; // [esp+974h] [ebp-38h]
    gentity_s *target; // [esp+978h] [ebp-34h]
    sentient_s *enemy; // [esp+97Ch] [ebp-30h]
    float vEnemyEye[3]; // [esp+980h] [ebp-2Ch] BYREF
    bool drawGoalLineRadius; // [esp+98Fh] [ebp-1Dh]
    float forward[3]; // [esp+990h] [ebp-1Ch] BYREF
    int textMode; // [esp+99Ch] [ebp-10h]
    actor_s *actor; // [esp+9A0h] [ebp-Ch]
    const float *color; // [esp+9A4h] [ebp-8h]
    float infoScale; // [esp+9A8h] [ebp-4h]

    drawLines = 1;
    drawGoalLineRadius = 0;
    if ( !self && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp", 2052, 0, "%s", "self") )
        __debugbreak();
    if ( SV_DObjExists(self) )
    {
        actor = self->actor;
        if ( !actor && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp", 2057, 0, "%s", "actor") )
            __debugbreak();
        delta[0] = *source - self->r.currentOrigin[0];
        delta[1] = source[1] - self->r.currentOrigin[1];
        delta[2] = source[2] - self->r.currentOrigin[2];
        dist = Vec3Length(delta);
        if ( g_entinfo_maxdist->current.value <= 0.0 || dist <= g_entinfo_maxdist->current.value )
        {
            infoScale = G_GetEntInfoScale();
            infoScale = (float)(dist * 0.0026041667) * infoScale;
            Sentient_GetDebugEyePosition(actor->ent->sentient, xyz);
            if ( g_entinfo->current.integer == 7 )
            {
                if ( ai_debugEntIndex->current.integer == self->s.number )
                {
                    obj = Com_GetServerDObj(self->s.number);
                    if ( obj )
                    {
                        sprintf(header, "Entity %d\n\n", self->s.number);
                        DObjDisplayAnimToBuffer(obj, header, buffer, 2048);
                        for ( pszText = strtok(buffer, "\n"); pszText; pszText = strtok(0, "\n") )
                        {
                            for ( i = 0; i < strlen(pszText); ++i )
                            {
                                if ( pszText[i] == 94 )
                                {
                                    pszText[i] = 32;
                                    pszText[i + 1] = 32;
                                    i += 2;
                                }
                            }
                            xyz[2] = xyz[2] - (float)(infoScale * 7.0);
                            G_AddDebugString(xyz, colorWhite, infoScale * 0.60000002, pszText, 0);
                        }
                    }
                }
            }
            else
            {
                if ( g_entinfo->current.integer == 3 )
                    drawLines = 0;
                if ( g_entinfo->current.integer == 4 || g_entinfo->current.integer == 5 )
                {
                    drawLines = 0;
                    drawGoalLineRadius = 1;
                }
                actor = self->actor;
                if ( !actor
                    && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp", 2116, 0, "%s", "actor") )
                {
                    __debugbreak();
                }
                target = Actor_GetTargetEntity(actor);
                enemy = Actor_GetTargetSentient(actor);
                Sentient_GetDebugEyePosition(actor->ent->sentient, xyz);
                if ( drawLines )
                {
                    if ( enemy )
                    {
                        pCached = &actor->sentientInfo[enemy - level.sentients].VisCache;
                        if ( pCached->bVisible )
                        {
                            if ( level.time - pCached->iLastUpdateTime > 250 )
                                color = colorYellow;
                            else
                                color = colorGreen;
                        }
                        else
                        {
                            color = colorRed;
                        }
                        Sentient_GetDebugEyePosition(enemy, vEnemyEye);
                        G_DebugLine(xyz, vEnemyEye, color, 1);
                    }
                    else if ( target )
                    {
                        G_DebugLine(xyz, target->r.currentOrigin, colorBlue, 1);
                    }
                }
                if ( g_entinfo->current.integer != 3 )
                    G_DebugBox(self->r.currentOrigin, self->r.mins, self->r.maxs, self->r.currentAngles[1], colorMagenta, 1, 0);
                forward[0] = actor->eyeInfo.dir[0];
                forward[1] = actor->eyeInfo.dir[1];
                forward[2] = actor->eyeInfo.dir[2];
                forward[0] = (float)(48.0 * forward[0]) + xyz[0];
                forward[1] = (float)(48.0 * forward[1]) + xyz[1];
                forward[2] = (float)(48.0 * forward[2]) + xyz[2];
                if ( drawLines )
                    G_DebugLine(xyz, forward, colorBlue, 1);
                if ( actor->ScriptOrient.eMode )
                    rawYaw = actor->ScriptOrient.fDesiredBodyYaw;
                else
                    rawYaw = actor->CodeOrient.fDesiredBodyYaw;
                goalYaw[0] = (float)(48.0 * actor->Path.lookaheadDir[0]) + xyz[0];
                goalYaw[1] = (float)(48.0 * actor->Path.lookaheadDir[1]) + xyz[1];
                goalYaw[2] = xyz[2];
                G_DebugLine(xyz, goalYaw, colorMagenta, 1);
                goalYaw[0] = (float)(48.0 * actor->prevMoveDir[0]) + xyz[0];
                goalYaw[1] = (float)(48.0 * actor->prevMoveDir[1]) + xyz[1];
                goalYaw[2] = xyz[2];
                G_DebugLine(xyz, goalYaw, colorOrange, 1);
                if ( drawLines && (actor->lookAtInfo.bDoLookAt || actor->lookAtInfo.fLookAtTurnAngle != 0.0) )
                {
                    fBaseYaw = self->r.currentAngles[1];
                    vDelta[0] = actor->lookAtInfo.vLookAtPos[0] - xyz[0];
                    vDelta[1] = actor->lookAtInfo.vLookAtPos[1] - xyz[1];
                    vDelta[2] = actor->lookAtInfo.vLookAtPos[2] - xyz[2];
                    vectoangles(vDelta, vAngles);
                    vColor[0] = 1.0f;
                    vColor[1] = 1.0f;
                    vColor[2] = 0.25f;
                    vColor[3] = 0.5f;
                    vDebugTargetPosition[0] = actor->lookAtInfo.vLookAtPos[0];
                    vDebugTargetPosition[1] = actor->lookAtInfo.vLookAtPos[1];
                    vDebugTargetPosition[2] = actor->lookAtInfo.vLookAtPos[2];
                    vDebugTargetPosition[2] = vDebugTargetPosition[2] - 2.0;
                    G_DebugLine(xyz, vDebugTargetPosition, vColor, 1);
                    vColor[3] = 0.75f;
                    v31 = AngleNormalize360(fBaseYaw - actor->lookAtInfo.fLookAtTurnAngle);
                    vDebugTargetPosition[0] = 0.0f;
                    vDebugTargetPosition[1] = v31;
                    vDebugTargetPosition[2] = 0.0f;
                    AngleVectors(vDebugTargetPosition, forward, 0, 0);
                    vDebugTargetPosition[0] = (float)(20.0 * forward[0]) + xyz[0];
                    vDebugTargetPosition[1] = (float)(20.0 * forward[1]) + xyz[1];
                    vDebugTargetPosition[2] = (float)(20.0 * forward[2]) + xyz[2];
                    G_DebugLine(xyz, vDebugTargetPosition, vColor, 1);
                    vColor[0] = 0.5f;
                    vColor[1] = 0.5f;
                    vColor[2] = 0.0f;
                    vColor[3] = 0.75f;
                    vDebugTargetPosition[0] = 0.0f;
                    vDebugTargetPosition[1] = vAngles[1];
                    vDebugTargetPosition[2] = 0.0f;
                    AngleVectors(vDebugTargetPosition, forward, 0, 0);
                    vDebugTargetPosition[0] = (float)(20.0 * forward[0]) + xyz[0];
                    vDebugTargetPosition[1] = (float)(20.0 * forward[1]) + xyz[1];
                    vDebugTargetPosition[2] = (float)(20.0 * forward[2]) + xyz[2];
                    G_DebugLine(xyz, vDebugTargetPosition, vColor, 1);
                    vDebugTargetPosition[0] = 0.0f;
                    vDebugTargetPosition[1] = fBaseYaw;
                    vDebugTargetPosition[2] = 0.0f;
                    AngleVectors(vDebugTargetPosition, forward, 0, 0);
                    vDebugTargetPosition[0] = (float)(20.0 * forward[0]) + xyz[0];
                    vDebugTargetPosition[1] = (float)(20.0 * forward[1]) + xyz[1];
                    vDebugTargetPosition[2] = (float)(20.0 * forward[2]) + xyz[2];
                    G_DebugLine(xyz, vDebugTargetPosition, vColor, 1);
                    if ( AngleNormalize180(fBaseYaw - vAngles[1]) <= 0.0 )
                        G_DebugArc(xyz, 16.0, fBaseYaw, vAngles[1], vColor, 1, 0);
                    else
                        G_DebugArc(xyz, 16.0, vAngles[1], fBaseYaw, vColor, 1, 0);
                }
                if ( drawLines || drawGoalLineRadius )
                {
                    cycleTime = 1000;
                    fact = 0.0f;
                    v40 = 1.0f;

                    static int endTime;
                    static int direction = 1;

                    if ( level.time <= endTime )
                    {
                        if ( endTime - level.time > 1000 )
                            endTime = 0;
                    }
                    else
                    {
                        endTime = level.time + 1000;
                        direction = direction == 0;
                    }

                    fact = (float)(endTime - level.time) / 1000.0;
                    if ( direction )
                    {
                        timingColor[2] = fact;
                        timingColor[1] = fact;
                        timingColor[0] = fact;
                    }
                    else
                    {
                        timingColor[2] = 1.0 - fact;
                        timingColor[1] = 1.0 - fact;
                        timingColor[0] = 1.0 - fact;
                    }
                    if ( !actor->scriptGoalEnt.isDefined() )
                    {
                        pos[0] = actor->scriptGoal.pos[0];
                        pos[1] = actor->scriptGoal.pos[1];
                        pos[2] = actor->scriptGoal.pos[2];
                        pos[2] = pos[2] + 16.0;
                        G_DebugCircle(pos, actor->scriptGoal.radius, timingColor, 0, 1, 0);
                    }
                    if ( actor->fixedNode )
                    {
                        pos[0] = actor->scriptGoal.pos[0];
                        pos[1] = actor->scriptGoal.pos[1];
                        pos[2] = actor->scriptGoal.pos[2];
                        pos[2] = pos[2] + 16.0;
                        timingColor[2] = 0.0f;
                        timingColor[0] = 0.0f;
                        G_DebugLine(xyz, pos, timingColor, 0);
                        G_DebugCircle(pos, actor->fixedNodeSafeRadius, timingColor, 0, 1, 0);
                        if ( actor->fixedNodeSafeVolume.isDefined() )
                        {
                            if ( ai_showVolume->current.integer == self->s.number
                                || ai_showVolume->current.integer > 0 && ai_debugEntIndex->current.integer == self->s.number )
                            {
                                v2 = actor->fixedNodeSafeVolume.ent();
                                G_DebugDrawBrushModel(v2, colorGreenFaded, 0, 0);
                            }
                        }
                    }
                    if ( usingCodeGoal(actor) )
                    {
                        pos[0] = actor->codeGoal.pos[0];
                        pos[1] = actor->codeGoal.pos[1];
                        pos[2] = actor->codeGoal.pos[2];
                        pos[2] = pos[2] + 16.0;
                        G_DebugLine(xyz, pos, colorMagenta, 0);
                        if ( actor->codeGoalSrc == AI_GOAL_SRC_SCRIPT_ENTITY_GOAL )
                        {
                            timingColor[0] = colorBlue[0];
                            timingColor[1] = 0.0;
                            timingColor[2] = 1.0;
                            v40 = 1.0;
                        }
                        else if ( actor->codeGoalSrc == AI_GOAL_SRC_FRIENDLY_CHAIN )
                        {
                            timingColor[0] = colorGreen[0];
                            timingColor[1] = 1.0;
                            timingColor[2] = 0.0;
                            v40 = 1.0;
                        }
                        else
                        {
                            if ( actor->codeGoalSrc == AI_GOAL_SRC_ENEMY )
                            {
                                timingColor[0] = colorMagenta[0];
                                timingColor[1] = 0.0;
                                timingColor[2] = 1.0;
                            }
                            else
                            {
                                memset(timingColor, 0, sizeof(timingColor));
                            }
                            v40 = 1.0;
                        }
                        G_DebugCircle(pos, actor->codeGoal.radius, timingColor, 0, 1, 0);
                    }
                    if ( actor->codeGoal.volume )
                    {
                        if ( ai_showVolume->current.integer == self->s.number
                            || ai_showVolume->current.integer > 0 && ai_debugEntIndex->current.integer == self->s.number )
                        {
                            G_DebugDrawBrushModel(actor->codeGoal.volume, colorWhiteFaded, 1, 0);
                        }
                        // LWSS: wtf, I dont see this dvar anywhere
                        //if ( ai_showRegion->current.enabled )
                        //    Actor_DebugDrawNodesInVolume(actor);
                    }
                }
                if ( actor->sentient->eTeam > (unsigned int)TEAM_NUM_TEAMS )
                    color = colorYellow;
                else
                    color = colorTeam[actor->sentient->eTeam];
                if ( drawGoalLineRadius )
                {
                    xyz[2] = (float)((float)(infoScale * 7.0) * 0.5) + xyz[2];
                    v3 = va("%i", self->s.number);
                    G_AddDebugString(xyz, color, infoScale * 0.60000002, v3, 0);
                }
                else
                {
                    xyz[2] = (float)((float)(infoScale * 7.0) * 10.0) + xyz[2];
                    if ( g_entinfo->current.integer != 2 && g_entinfo_AItext->current.integer )
                    {
                        if ( self->targetname )
                            v29 = SL_ConvertToString(self->targetname, SCRIPTINSTANCE_SERVER);
                        else
                            v29 = "<noname>";
                        v5 = va("%i : %s (%s)", self->s.number, v29, g_entinfoAITextNames[g_entinfo_AItext->current.integer]);
                        G_AddDebugString(xyz, color, infoScale * 0.60000002, v5, 0);
                        textMode = 1 << g_entinfo_AItext->current.integer;
                    }
                    else
                    {
                        if ( self->targetname )
                            v30 = SL_ConvertToString(self->targetname, SCRIPTINSTANCE_SERVER);
                        else
                            v30 = "<noname>";
                        v4 = va("%i : %s", self->s.number, v30);
                        G_AddDebugString(xyz, color, infoScale * 0.60000002, v4, 0);
                        textMode = 30;
                    }
                    if ( (textMode & 6) != 0 )
                    {
                        range = 0.0f;
                        if ( (textMode & 4) != 0 )
                        {
                            xyz[2] = xyz[2] - (float)(infoScale * 7.0);
                            v6 = va("health: %i", self->health);
                            G_AddDebugString(xyz, color, infoScale * 0.60000002, v6, 0);
                        }
                        if ( target )
                        {
                            Sentient_GetOrigin(actor->sentient, myPos);
                            enemyPos[0] = target->r.currentOrigin[0];
                            enemyPos[1] = target->r.currentOrigin[1];
                            enemyPos[2] = target->r.currentOrigin[2];
                            v[0] = myPos[0] - enemyPos[0];
                            v[1] = myPos[1] - enemyPos[1];
                            v[2] = myPos[2] - enemyPos[2];
                            range = Vec3Length(v);
                        }
                        if ( target )
                            v28 = colorRed;
                        else
                            v28 = colorYellow;
                        color = v28;
                        xyz[2] = xyz[2] - (float)(infoScale * 7.0);
                        if ( target )
                        {
                            if ( target->targetname )
                                v26 = SL_ConvertToString(target->targetname, SCRIPTINSTANCE_SERVER);
                            else
                                v26 = "<noname target>";
                            v27 = v26;
                        }
                        else
                        {
                            v27 = "no target";
                        }
                        if ( target )
                            number = target->s.number;
                        else
                            number = 0;
                        v7 = va("%i : %s", number, v27);
                        G_AddDebugString(xyz, color, infoScale * 0.60000002, v7, 0);
                        if ( (textMode & 4) != 0 )
                        {
                            xyz[2] = xyz[2] - (float)(infoScale * 7.0);
                            if ( actor->missCount )
                                missCount = actor->missCount;
                            else
                                missCount = actor->hitCount;
                            if ( actor->missCount )
                                v23 = "MISS";
                            else
                                v23 = "HIT";
                            v8 = va("range: %.2f ac: %.2f %s %u", range, actor->debugLastAccuracy, v23, missCount);
                            G_AddDebugString(xyz, colorWhite, infoScale * 0.60000002, v8, 0);
                            xyz[2] = xyz[2] - (float)(infoScale * 7.0);
                            v9 = va("talkto: %d", actor->talkToSpecies);
                            G_AddDebugString(xyz, colorWhite, infoScale * 0.60000002, v9, 0);
                        }
                    }
                    if ( (textMode & 0x10) != 0 )
                    {
                        xyz[2] = xyz[2] - (float)(infoScale * 7.0);
                        v10 = va(
                                        "(%i)%i:%i = %s",
                                        actor->stateLevel,
                                        actor->eState[actor->stateLevel],
                                        actor->eSubState[actor->stateLevel],
                                        actor->pszDebugInfo);
                        G_AddDebugString(xyz, colorWhite, infoScale * 0.60000002, v10, 0);
                    }
                    if ( (textMode & 0x12) != 0 )
                    {
                        xyz[2] = xyz[2] - (float)(infoScale * 7.0);
                        if ( actor->pAnimScriptFunc )
                            v22 = SL_ConvertToString(actor->pAnimScriptFunc->name, SCRIPTINSTANCE_SERVER);
                        else
                            v22 = "<none>";
                        v11 = SL_ConvertToString(actor->scriptState, SCRIPTINSTANCE_SERVER);
                        v12 = va("%s [%s]", v22, v11);
                        G_AddDebugString(xyz, colorWhite, infoScale * 0.60000002, v12, 0);
                    }
                    if ( (textMode & 0x10) != 0 )
                    {
                        xyz[2] = xyz[2] - (float)(infoScale * 7.0);
                        v21 = SL_ConvertToString(actor->stateChangeReason, SCRIPTINSTANCE_SERVER);
                        v13 = SL_ConvertToString(actor->lastScriptState, SCRIPTINSTANCE_SERVER);
                        v14 = va("<-    %s [%s]", v13, v21);
                        G_AddDebugString(xyz, colorWhite, infoScale * 0.60000002, v14, 0);
                    }
                    if ( (textMode & 8) != 0 )
                    {
                        xyz[2] = xyz[2] - (float)(infoScale * 7.0);
                        if ( actor->ScriptOrient.eMode == AI_ORIENT_INVALID || actor->ScriptOrient.eMode == actor->CodeOrient.eMode )
                        {
                            if ( actor->ScriptOrient.eMode )
                                color = colorYellow;
                            else
                                color = colorGreen;
                        }
                        else
                        {
                            color = colorRed;
                        }
                        if ( actor->ScriptOrient.eMode )
                            v15 = va(
                                            "orient: %s (%s <- script)",
                                            ai_orient_mode_text[actor->CodeOrient.eMode],
                                            ai_orient_mode_text[actor->ScriptOrient.eMode]);
                        else
                            v15 = va("orient: %s", ai_orient_mode_text[actor->CodeOrient.eMode]);
                        G_AddDebugString(xyz, color, infoScale * 0.60000002, v15, 0);
                        if ( Actor_HasPath(actor) )
                        {
                            xyz[2] = xyz[2] - (float)(infoScale * 7.0);
                            G_AddDebugString(xyz, colorWhite, infoScale * 0.60000002, (char*)"has path", 0);
                        }
                        if ( actor->Path.wPathLen > 0 && !Path_DistanceGreaterThan(&actor->Path, 128.0) )
                        {
                            xyz[2] = xyz[2] - (float)(infoScale * 7.0);
                            G_AddDebugString(xyz, colorWhite, infoScale * 0.60000002, (char *)"minDistForceFaceEnemy", 0);
                        }
                        if ( actor->pPileUpActor )
                        {
                            xyz[2] = xyz[2] - (float)(infoScale * 7.0);
                            v16 = va("blockee: %d, blocker: %d", actor->pPileUpActor->ent->s.number, actor->pPileUpEnt->s.number);
                            G_AddDebugString(xyz, colorWhite, infoScale * 0.60000002, v16, 0);
                        }
                        if ( actor->pCloseEnt.isDefined() )
                        {
                            xyz[2] = xyz[2] - (float)(infoScale * 7.0);
                            v17 = actor->pCloseEnt.ent();
                            v18 = va("closeEnt: %d", v17->s.number);
                            G_AddDebugString(xyz, colorWhite, infoScale * 0.60000002, v18, 0);
                        }
                        if ( actor->bDontAvoidPlayer )
                        {
                            xyz[2] = xyz[2] - (float)(infoScale * 7.0);
                            G_AddDebugString(xyz, colorWhite, infoScale * 0.60000002, (char *)"dontavoidplayer", 0);
                        }
                        if ((actor->Physics.iTraceMask & 0x2000000) == 0)
                        {
                            xyz[2] = xyz[2] - (float)(infoScale * 7.0);
                            G_AddDebugString(xyz, colorWhite, infoScale * 0.60000002, (char *)"pushPlayer", 0);
                        }
                        xyz[2] = xyz[2] - (float)(infoScale * 7.0);
                        v19 = va("physics %d", actor->Physics.ePhysicsType);
                        G_AddDebugString(xyz, colorWhite, infoScale * 0.60000002, v19, 0);
                    }
                    if ( (textMode & 0xA) != 0 )
                    {
                        if ( actor->eAnimMode >= (unsigned int)(AI_ANIM_NOPHYSICS|AI_ANIM_USE_POS_DELTAS)
                            && !Assert_MyHandler(
                                        "C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp",
                                        2522,
                                        0,
                                        "actor->eAnimMode doesn't index ARRAY_COUNT( animModeNames )\n\t%i not in [0, %i)",
                                        actor->eAnimMode,
                                        10) )
                        {
                            __debugbreak();
                        }
                        xyz[2] = xyz[2] - (float)(infoScale * 7.0);
                        v20 = va(
                                        "animmode %s script: %s",
                                        animModeNames[actor->eAnimMode],
                                        animModeNames[actor->eScriptSetAnimMode]);
                        G_AddDebugString(xyz, colorWhite, infoScale * 0.60000002, v20, 0);
                    }
                    if ( (textMode & 4) != 0 )
                    {
                        if ( !actor->ent->takedamage )
                        {
                            xyz[2] = xyz[2] - (float)(infoScale * 7.0);
                            G_AddDebugString(xyz, colorRed, infoScale * 0.60000002, (char*)"Invulnerable", 0);
                        }
                        if ( actor->provideCoveringFire )
                        {
                            xyz[2] = xyz[2] - (float)(infoScale * 7.0);
                            G_AddDebugString(xyz, colorWhite, infoScale * 0.60000002, (char *)"Covering fire", 0);
                        }
                    }
                }
            }
        }
    }
}

void __fastcall Actor_InitMove(actor_s *self)
{
    float *maxs; // [esp+8h] [ebp-34h]
    float *mins; // [esp+10h] [ebp-2Ch]

    if ( !self && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp", 2568, 0, "%s", "self") )
        __debugbreak();
    if ( !self->ent
        && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp", 2569, 0, "%s", "self->ent") )
    {
        __debugbreak();
    }

    memset(&self->Physics, 0, sizeof(self->Physics));

    self->Physics.vOrigin[0] = 0.0f;
    self->Physics.vOrigin[1] = 0.0f;
    self->Physics.vOrigin[2] = 0.0f;
    self->Physics.iEntNum = self->ent->s.number;
    self->Physics.ePhysicsType = AIPHYS_BAD;
    self->Physics.iMsec = 50;
    self->Physics.bIsAlive = 1;
    if ( self->ent->health <= 0
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp",
                    2582,
                    0,
                    "%s",
                    "self->ent->health > 0") )
    {
        __debugbreak();
    }
    self->Physics.iTraceMask = 0x2820011;
    self->Physics.iHitEntnum = Com_CurrentEntityNoneNumber();
    self->Physics.groundEntNum = Com_CurrentEntityWorldNumber();
    mins = self->ent->r.mins;
    self->Physics.vMins[0] = *mins;
    self->Physics.vMins[1] = mins[1];
    self->Physics.vMins[2] = mins[2];
    maxs = self->ent->r.maxs;
    self->Physics.vMaxs[0] = *maxs;
    self->Physics.vMaxs[1] = maxs[1];
    self->Physics.vMaxs[2] = maxs[2];
}

bool __cdecl Actor_IsDodgeEntity(actor_s *self, int entnum)
{
    gentity_s *ent; // [esp+0h] [ebp-4h]

    if ( (T4_FL_OBSTACLE & level.gentities[ENTITYNUM_NONE].flags) == 0
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp",
                    2598,
                    0,
                    "%s",
                    "level.gentities[ENTITYNUM_NONE].flags & FL_OBSTACLE") )
    {
        __debugbreak();
    }
    ent = &level.gentities[entnum];
    if ( ent->sentient )
        return level.time < self->iTeamMoveDodgeTime;
    if ( (T4_FL_OBSTACLE & ent->flags) != 0 )
        return 0;
    return self->Path.iPathTime > ent->iDisconnectTime;
}

void __fastcall Actor_DoMove(actor_s *self)
{
    bool v1; // [esp+18h] [ebp-3C0h]
    bool v2; // [esp+1Ch] [ebp-3BCh]
    float *currentOrigin; // [esp+54h] [ebp-384h]
    float right[3]; // [esp+8Ch] [ebp-34Ch] BYREF
    float forward[3]; // [esp+98h] [ebp-340h] BYREF
    pathnode_t *node; // [esp+A4h] [ebp-334h]
    int iNodeCount; // [esp+A8h] [ebp-330h]
    float bestDist; // [esp+ACh] [ebp-32Ch]
    float dist; // [esp+B0h] [ebp-328h]
    unsigned __int16 oldGroundEntNum; // [esp+B4h] [ebp-324h]
    float deltaHeight; // [esp+B8h] [ebp-320h]
    pathnode_t *pTestNode; // [esp+BCh] [ebp-31Ch]
    pathsort_t nodes[64]; // [esp+C0h] [ebp-318h] BYREF
    int bSuccess; // [esp+3D0h] [ebp-8h]
    int i; // [esp+3D4h] [ebp-4h]

    iassert(self);
    iassert(self->ent);
    iassert(self->ent->s.number == self->Physics.iEntNum);
    iassert(Vec3Compare(self->ent->r.mins, self->Physics.vMins));
    iassert(Vec3Compare(self->ent->r.maxs, self->Physics.vMaxs));
    iassert(self->Physics.ePhysicsType != AIPHYS_BAD);

    oldGroundEntNum = self->Physics.groundEntNum;
    if ( self->Physics.ePhysicsType != AIPHYS_NORMAL_ABSOLUTE )
    {
        YawVectors(self->fDesiredBodyYaw, forward, right);
        
        float wishdelta[3];
        Vec3Copy(self->Physics.vWishDelta, wishdelta);

        Vec3Scale(forward, wishdelta[0], self->Physics.vWishDelta);

        self->Physics.vWishDelta[0] += ((-(wishdelta[1])) * right[0]);
        self->Physics.vWishDelta[1] += ((-(wishdelta[1])) * right[1]);
        self->Physics.vWishDelta[2] += ((-(wishdelta[1])) * right[2]);

        self->Physics.vWishDelta[2] += wishdelta[2];
    }

    self->Physics.fGravity = g_gravity->current.value;

    if ( self->eAnimMode != AI_ANIM_MOVE_CODE
        || !self->moveMode
        || !Actor_HasPath(self)
        || self->pCloseEnt.isDefined() )
    {
        if ( !Actor_ShouldMoveAwayFromCloseEnt(self) )
        {
            self->ent->flags &= static_cast<gentityFlags_t>(0xE7FFFFFFu);
            currentOrigin = self->ent->r.currentOrigin;
            self->Physics.vOrigin[0] = *currentOrigin;
            self->Physics.vOrigin[1] = currentOrigin[1];
            self->Physics.vOrigin[2] = currentOrigin[2];
            bSuccess = Actor_Physics(&self->Physics);
LABEL_41:
            if ( !bSuccess )
            {
                float vOrigin[3]; // [esp+3C4h] [ebp-14h] BYREF
                Vec3Copy(self->ent->r.currentOrigin, vOrigin);

                iNodeCount = Path_NodesInCylinder(self->ent->r.currentOrigin, 384.0, 128.0, nodes, 64, -1);
                node = 0;
                bestDist = FLT_MAX;
                for ( i = 0; i < iNodeCount; ++i )
                {
                    pTestNode = nodes[i].node;
                    dist = Vec3DistanceSq(vOrigin, pTestNode->constant.vOrigin);
                    if ( dist <= bestDist )
                    {
                        bestDist = dist;
                        node = pTestNode;
                    }
                }
                if ( node )
                {
                    deltaHeight = node->constant.vOrigin[2] - self->ent->r.currentOrigin[2];
                    if ( deltaHeight <= 8.0 )
                    {
                        if ( deltaHeight < 0.0 )
                        {
                            if ( deltaHeight >= -18.0 )
                                deltaHeight = 0.0f;
                            else
                                deltaHeight = -8.0f;
                        }
                    }
                    else
                    {
                        deltaHeight = 8.0f;
                    }
                    Vec3Copy(self->ent->r.currentOrigin, self->Physics.vOrigin);
                    self->Physics.vOrigin[2] += deltaHeight;
                    self->Physics.vVelocity[2] = 0.0f;
                }
            }
            goto LABEL_67;
        }
        bSuccess = Actor_PhysicsMoveAway(self);
        if ( bSuccess || self->eAnimMode != AI_ANIM_MOVE_CODE || !Actor_HasPath(self) )
            goto LABEL_41;
    }
    bSuccess = Actor_PhysicsAndDodge(self);
    if ( bSuccess )
    {
        if ( self->Path.lookaheadDir[2] <= 4.0
            || self->Physics.vWishDelta[2] <= 0.0
            || self->ent->r.currentOrigin[2] < self->Physics.vOrigin[2] )
        {
            if ( self->sentient->bNearestNodeBad )
            {
                Sentient_InvalidateNearestNode(self->sentient);
                Sentient_NearestNode(self->sentient);
                if ( self->sentient->bNearestNodeBad )
                    bSuccess = 0;
            }
        }
        else
        {
            bSuccess = 0;
        }
    }
    if ( !bSuccess )
    {
        Vec3Add(self->ent->r.currentOrigin, self->Physics.vWishDelta, self->Physics.vOrigin);
        self->Physics.vVelocity[2] = 0.0f;
        self->Path.wDodgeEntity = ENTITYNUM_NONE;

        if ( self->Path.fLookaheadAmount < 64.0 )
            self->Path.fLookaheadAmount = 64.0f;
    }

LABEL_67:
    if (DB_IsT4CoopSession() && self->ent->s.number < MAX_GENTITIES)
    {
        T4WalkMeasurement &sample = s_t4WalkMeasurements[self->ent->s.number];
        if (sample.time == level.time && sample.samples < 20)
        {
            ++sample.samples;
            Com_Printf(CON_CHANNEL_SERVER,
                "T4 walking measurement: ent %d tick %u time %d ms %d yaw %.2f root [%.3f %.3f %.3f] wish [%.3f %.3f %.3f] moved [%.3f %.3f %.3f] hit %d ground %d success %d.\n",
                self->ent->s.number, sample.samples, level.time, self->Physics.iMsec,
                self->ent->r.currentAngles[1], sample.root[0], sample.root[1], sample.root[2],
                self->Physics.vWishDelta[0], self->Physics.vWishDelta[1], self->Physics.vWishDelta[2],
                self->Physics.vOrigin[0] - self->ent->r.currentOrigin[0],
                self->Physics.vOrigin[1] - self->ent->r.currentOrigin[1],
                self->Physics.vOrigin[2] - self->ent->r.currentOrigin[2],
                self->Physics.iHitEntnum, self->Physics.bHasGroundPlane, bSuccess);
            sample.time = -1;
        }
    }
    if (DB_IsT4CoopSession() && self->species == AI_SPECIES_ZOMBIE
        && self->Path.wNegotiationStartNode > 0 && self->Path.wNegotiationStartNode < self->Path.wPathLen
        && self->ent->s.number < MAX_GENTITIES)
    {
        static int lastTrace[MAX_GENTITIES]{};
        const unsigned int entnum = self->ent->s.number;
        const float *nodePos = self->Path.pts[self->Path.wNegotiationStartNode].vOrigPoint;
        if (level.time - lastTrace[entnum] >= 1000
            && Vec2DistanceSq(nodePos, self->ent->r.currentOrigin) < 1600.0f)
        {
            lastTrace[entnum] = level.time;
            Com_Printf(CON_CHANNEL_SERVER,
                "T4 negotiation physics: entity %u success %d stuck %d hit %d close %d mode %d ground %d/%u origin [%.1f %.1f %.1f] result [%.1f %.1f %.1f] wish [%.2f %.2f %.2f] velocity [%.1f %.1f %.1f].\n",
                entnum, bSuccess, self->Physics.bStuck, self->Physics.iHitEntnum,
                self->pCloseEnt.isDefined() ? self->pCloseEnt.ent()->s.number : -1,
                self->Physics.ePhysicsType, self->Physics.bHasGroundPlane, self->Physics.groundEntNum,
                self->ent->r.currentOrigin[0], self->ent->r.currentOrigin[1], self->ent->r.currentOrigin[2],
                self->Physics.vOrigin[0], self->Physics.vOrigin[1], self->Physics.vOrigin[2],
                self->Physics.vWishDelta[0], self->Physics.vWishDelta[1], self->Physics.vWishDelta[2],
                self->Physics.vVelocity[0], self->Physics.vVelocity[1], self->Physics.vVelocity[2]);
        }
    }
    Vec3Copy(self->Physics.vOrigin, self->ent->r.currentOrigin);
    self->Physics.ePhysicsType = AIPHYS_BAD;
    self->ent->s.groundEntityNum = self->Physics.groundEntNum;
    if ( oldGroundEntNum != self->Physics.groundEntNum )
        Scr_Notify(self->ent, ActorRuntime_NotifyString("groundEntChanged"), 0);
}

int __fastcall Actor_PhysicsAndDodge(actor_s *self)
{
    int v2; // [esp+4h] [ebp-C4h]
    bool v3; // [esp+Ch] [ebp-BCh]
    float *v5; // [esp+30h] [ebp-98h]
    float *currentOrigin; // [esp+50h] [ebp-78h]
    int newFlags; // [esp+68h] [ebp-60h]
    float wishLen; // [esp+6Ch] [ebp-5Ch]
    float vNextNodeDir; // [esp+70h] [ebp-58h]
    float vNextNodeDir_4; // [esp+74h] [ebp-54h]
    int bDoFailsafe; // [esp+78h] [ebp-50h]
    int attempts; // [esp+80h] [ebp-48h]
    int oldPathLen; // [esp+84h] [ebp-44h]
    int iHitEntnum; // [esp+88h] [ebp-40h]
    float *pathDir; // [esp+8Ch] [ebp-3Ch]
    int oldFlags; // [esp+90h] [ebp-38h]
    float length; // [esp+98h] [ebp-30h]
    float wish[3]; // [esp+9Ch] [ebp-2Ch] BYREF
    PhysicsInputs physicsInputs; // [esp+A8h] [ebp-20h] BYREF
    float dot; // [esp+C4h] [ebp-4h]

    if ( (self->eAnimMode != AI_ANIM_MOVE_CODE || !Actor_HasPath(self))
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp",
                    2710,
                    0,
                    "%s",
                    "self->eAnimMode == AI_ANIM_MOVE_CODE && Actor_HasPath( self )") )
    {
        __debugbreak();
    }
    Actor_PhysicsBackupInputs(self, &physicsInputs);
    currentOrigin = self->ent->r.currentOrigin;
    self->Physics.vOrigin[0] = *currentOrigin;
    self->Physics.vOrigin[1] = currentOrigin[1];
    self->Physics.vOrigin[2] = currentOrigin[2];
    if ( !Actor_Physics(&self->Physics) )
    {
        self->ent->flags &= static_cast<gentityFlags_t>(0xE7FFFFFFu);
        return 0;
    }
    if ( self->Physics.iHitEntnum == Com_CurrentEntityNoneNumber() )
    {
        self->ent->flags &= static_cast<gentityFlags_t>(0xE7FFFFFFu);
        return 1;
    }
    iHitEntnum = self->Physics.iHitEntnum;
    newFlags = 0;
    if ( !self->Physics.bStuck && Actor_IsDodgeEntity(self, self->Physics.iHitEntnum) && Path_IsTrimmed(&self->Path) )
    {
        if ( self->Path.wNegotiationStartNode < 0
            && !Assert_MyHandler(
                        "C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp",
                        2734,
                        0,
                        "%s",
                        "self->Path.wNegotiationStartNode >= 0") )
        {
            __debugbreak();
        }
        if ( self->Path.wPathLen - 2 < self->Path.wNegotiationStartNode
            && !Assert_MyHandler(
                        "C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp",
                        2735,
                        0,
                        "%s",
                        "self->Path.wPathLen - 2 >= self->Path.wNegotiationStartNode") )
        {
            __debugbreak();
        }
        //pathDir = (float *)(&self->Physics.proximity_data.prims[194].4 + 7 * self->Path.wPathLen);
        pathDir = self->Path.pts[self->Path.wPathLen - 1].fDir2D;
        length = Vec2Length(self->Physics.vWishDelta);
        for ( attempts = 0; attempts < 2; ++attempts )
        {
            vNextNodeDir = self->Path.vCurrPoint[0] - self->Physics.vHitOrigin[0];
            vNextNodeDir_4 = self->Path.vCurrPoint[1] - self->Physics.vHitOrigin[1];
            Vec2Normalize(self->Physics.vHitNormal);
            length = length * 0.75;
            newFlags = (int)Actor_Physics_GetLeftOrRightDodge(
                                                self,
                                                (float)(vNextNodeDir * pathDir[1]) >= (float)(vNextNodeDir_4 * *pathDir),
                                                length);
            Actor_PhysicsRestoreInputs(self, &physicsInputs);
            v5 = self->ent->r.currentOrigin;
            self->Physics.vOrigin[0] = *v5;
            self->Physics.vOrigin[1] = v5[1];
            self->Physics.vOrigin[2] = v5[2];
            if ( !Actor_Physics(&self->Physics) )
            {
                self->ent->flags &= static_cast<gentityFlags_t>(0xE7FFFFFFu);
                return 0;
            }
            if ( self->Physics.bStuck || !Actor_IsDodgeEntity(self, self->Physics.iHitEntnum) )
                break;
        }
    }
    oldFlags = self->ent->flags & 0x18000000;
    if ( oldFlags )
    {
        v3 = newFlags && newFlags != oldFlags;
        bDoFailsafe = v3;
        self->ent->flags &= static_cast<gentityFlags_t>(0xE7FFFFFFu);
    }
    else
    {
        bDoFailsafe = 0;
    }
    self->ent->flags |= static_cast<gentityFlags_t>(newFlags);
    if ( self->Physics.iHitEntnum == Com_CurrentEntityNoneNumber() )
    {
LABEL_56:
        self->Physics.iHitEntnum = iHitEntnum;
        return 1;
    }
    if ( !bDoFailsafe )
    {
        bDoFailsafe = Path_FailedLookahead(&self->Path);
        if ( !bDoFailsafe )
        {
            wishLen = Vec2NormalizeTo(self->Physics.vWishDelta, wish);
            dot = (float)((float)(self->Physics.vOrigin[0] - self->ent->r.currentOrigin[0]) * wish[0])
                    + (float)((float)(self->Physics.vOrigin[1] - self->ent->r.currentOrigin[1]) * wish[1]);
            bDoFailsafe = (float)(0.25 * wishLen) > dot;
        }
    }
    if ( !level.gentities[iHitEntnum].sentient && !level.gentities[self->Physics.iHitEntnum].sentient )
    {
        if ( bDoFailsafe )
        {
            oldPathLen = self->Path.wPathLen;
            Actor_RecalcPath(self);
            if ( oldPathLen == self->Path.wPathLen )
                return 0;
        }
        goto LABEL_56;
    }
    if ( level.gentities[iHitEntnum].sentient )
        v2 = iHitEntnum & 0xffff;
    else
        v2 = self->Physics.iHitEntnum;
    self->Path.wDodgeEntity = v2;
    if ( !self->Path.wDodgeCount )
        self->Path.wDodgeCount = -1;
    if ( !bDoFailsafe )
    {
        self->Physics.iHitEntnum = Com_CurrentEntityNoneNumber();
        return 1;
    }
    if ( level.gentities[iHitEntnum].sentient )
        goto LABEL_56;
    if ( !level.gentities[self->Physics.iHitEntnum].sentient
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp",
                    2823,
                    0,
                    "%s",
                    "level.gentities[self->Physics.iHitEntnum].sentient") )
    {
        __debugbreak();
    }
    return 1;
}

int __fastcall Actor_Physics_GetLeftOrRightDodge(actor_s *self, bool dodgeRight, float length)
{
    float v3; // xmm0_4
    float v5; // xmm0_4

    iassert(self);

    if (dodgeRight)
    {
        if ((self->ent->flags & 0x8000000) != 0)
        {
            self->Physics.vWishDelta[0] = (float)((float)((-(self->Physics.vHitNormal[1])) * length) * 0.33000001) + self->Physics.vWishDelta[0];
            v3 = (float)((float)(self->Physics.vHitNormal[0] * length) * 0.33000001) + self->Physics.vWishDelta[1];
        }
        else
        {
            self->Physics.vWishDelta[0] = (-(self->Physics.vHitNormal[1])) * length;
            v3 = self->Physics.vHitNormal[0] * length;
        }
        self->Physics.vWishDelta[1] = v3;
        return 0x10000000;
    }
    else
    {
        if ((self->ent->flags & 0x10000000) != 0)
        {
            self->Physics.vWishDelta[0] = (float)((float)(self->Physics.vHitNormal[1] * length) * 0.33000001) + self->Physics.vWishDelta[0];
            v5 = (float)((float)((-(self->Physics.vHitNormal[0])) * length) * 0.33000001) + self->Physics.vWishDelta[1];
        }
        else
        {
            self->Physics.vWishDelta[0] = self->Physics.vHitNormal[1] * length;
            v5 = (-(self->Physics.vHitNormal[0])) * length;
        }
        self->Physics.vWishDelta[1] = v5;
        return 0x8000000;
    }
}

void __cdecl Actor_PhysicsBackupInputs(actor_s *self, PhysicsInputs *inputs)
{
    inputs->vVelocity[0] = self->Physics.vVelocity[0];
    inputs->vVelocity[1] = self->Physics.vVelocity[1];
    inputs->vVelocity[2] = self->Physics.vVelocity[2];
    inputs->groundEntNum = self->Physics.groundEntNum;
    inputs->bHasGroundPlane = self->Physics.bHasGroundPlane;
    inputs->groundplaneSlope = self->Physics.groundplaneSlope;
    inputs->iFootstepTimer = self->Physics.iFootstepTimer;
}

void __cdecl Actor_PhysicsRestoreInputs(actor_s *self, PhysicsInputs *inputs)
{
    self->Physics.vVelocity[0] = inputs->vVelocity[0];
    self->Physics.vVelocity[1] = inputs->vVelocity[1];
    self->Physics.vVelocity[2] = inputs->vVelocity[2];
    self->Physics.groundEntNum = inputs->groundEntNum;
    self->Physics.bHasGroundPlane = inputs->bHasGroundPlane;
    self->Physics.groundplaneSlope = inputs->groundplaneSlope;
    self->Physics.iFootstepTimer = inputs->iFootstepTimer;
}

bool __fastcall Actor_ShouldMoveAwayFromCloseEnt(actor_s *self)
{
    if ( !self && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp", 2923, 0, "%s", "self") )
        __debugbreak();
    //if ( !EntHandle::isDefined(&self->pCloseEnt) )
    if ( !self->pCloseEnt.isDefined() )
        return 0;
    if ( self->Physics.ePhysicsType == AIPHYS_NOCLIP )
        return 0;
    return self->pushable;
}

int __fastcall Actor_PhysicsMoveAway(actor_s *self)
{
    float *v3; // [esp+14h] [ebp-BCh]
    float *v4; // [esp+20h] [ebp-B0h]
    float v5; // [esp+40h] [ebp-90h]
    float v6; // [esp+44h] [ebp-8Ch]
    float *currentOrigin; // [esp+6Ch] [ebp-64h]
    int newFlags; // [esp+74h] [ebp-5Ch]
    float translation[3]; // [esp+7Ch] [ebp-54h] BYREF
    float distance; // [esp+88h] [ebp-48h]
    float rotation[2]; // [esp+8Ch] [ebp-44h] BYREF
    gentity_s *other; // [esp+94h] [ebp-3Ch]
    int NUM_ATTEMPTS; // [esp+98h] [ebp-38h]
    int i; // [esp+9Ch] [ebp-34h]
    float length; // [esp+A0h] [ebp-30h]
    PhysicsInputs physicsInputs; // [esp+A4h] [ebp-2Ch] BYREF
    float distanceSqrd; // [esp+C0h] [ebp-10h]
    float vDelta[2]; // [esp+C4h] [ebp-Ch] BYREF
    float lengthSqrd; // [esp+CCh] [ebp-4h]

    if ( !Actor_ShouldMoveAwayFromCloseEnt(self)
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp",
                    2979,
                    0,
                    "%s",
                    "Actor_ShouldMoveAwayFromCloseEnt( self )") )
    {
        __debugbreak();
    }
    iassert(self->pCloseEnt.isDefined());
    other = self->pCloseEnt.ent();
    Actor_PhysicsBackupInputs(self, &physicsInputs);
    currentOrigin = self->ent->r.currentOrigin;
    self->Physics.vOrigin[0] = *currentOrigin;
    self->Physics.vOrigin[1] = currentOrigin[1];
    self->Physics.vOrigin[2] = currentOrigin[2];
    if ( other->client )
    {
        v5 = other->r.currentOrigin[0] - self->Physics.vOrigin[0];
        v6 = other->r.currentOrigin[1] - self->Physics.vOrigin[1];
        distanceSqrd = (float)(v5 * v5) + (float)(v6 * v6);
        length = Actor_CalcultatePlayerPushDelta(self, other, vDelta);
        lengthSqrd = length * length;
    }
    else
    {
        vDelta[0] = self->Physics.vOrigin[0] - other->r.currentOrigin[0];
        vDelta[1] = self->Physics.vOrigin[1] - other->r.currentOrigin[1];
        distance = Vec2Normalize(vDelta);
        if ( distance == 0.0 )
        {
            vDelta[0] = G_crandom();
            vDelta[1] = G_crandom();
            Vec2Normalize(vDelta);
        }
        distanceSqrd = distance * distance;
        Actor_GetAnimDeltas(self, rotation, translation);
        lengthSqrd = (float)(translation[0] * translation[0]) + (float)(translation[1] * translation[1]);
        if ( lengthSqrd < 2.2500002 )
            lengthSqrd = 2.2500002f;
        length = sqrtf(lengthSqrd);
    }
    lengthSqrd = lengthSqrd * 0.25;
    self->Physics.vWishDelta[0] = length * vDelta[0];
    self->Physics.vWishDelta[1] = length * vDelta[1];
    if ( Actor_Physics(&self->Physics) )
    {
        if ( Actor_PhysicsCheckMoveAwayNoWorse(self, other, 0, distanceSqrd, lengthSqrd) )
        {
            return 1;
        }
        else if ( self->Physics.groundEntNum == Com_CurrentEntityNoneNumber() )
        {
            return 1;
        }
        else
        {
            NUM_ATTEMPTS = 2;
            for ( i = 0; i < 2 && self->Physics.iHitEntnum != Com_CurrentEntityNoneNumber(); ++i )
            {
                Vec2Normalize(self->Physics.vHitNormal);
                length = length * 0.75;
                lengthSqrd = lengthSqrd * 0.5625;
                newFlags = Actor_Physics_GetLeftOrRightDodge(
                                         self,
                                         (float)(self->Physics.vHitNormal[0] * vDelta[1]) >= (float)(self->Physics.vHitNormal[1] * vDelta[0]),
                                         length);
                Actor_PhysicsRestoreInputs(self, &physicsInputs);
                v4 = self->ent->r.currentOrigin;
                self->Physics.vOrigin[0] = *v4;
                self->Physics.vOrigin[1] = v4[1];
                self->Physics.vOrigin[2] = v4[2];
                if ( !Actor_Physics(&self->Physics) )
                {
                    self->ent->flags &= static_cast<gentityFlags_t>(0xE7FFFFFFu);
                    return 0;
                }
                if ( Actor_PhysicsCheckMoveAwayNoWorse(self, other, (int)newFlags, distanceSqrd, lengthSqrd) )
                    return 1;
            }
            self->Physics.iHitEntnum = other->s.number;
            if ( other->actor )
            {
                if ( !other->actor->pCloseEnt.isDefined() )
                    other->actor->pCloseEnt.setEnt(self->ent);
            }
            self->ent->flags &= static_cast<gentityFlags_t>(0xE7FFFFFFu);
            Actor_PhysicsRestoreInputs(self, &physicsInputs);
            v3 = self->ent->r.currentOrigin;
            self->Physics.vOrigin[0] = *v3;
            self->Physics.vOrigin[1] = v3[1];
            self->Physics.vOrigin[2] = v3[2];
            return 1;
        }
    }
    else
    {
        self->ent->flags &= static_cast<gentityFlags_t>(0xE7FFFFFFu);
        return 0;
    }
}

double __cdecl Actor_CalcultatePlayerPushDelta(const actor_s *self, const gentity_s *pusher, float *pushDir)
{
    float delta; // [esp+20h] [ebp-24h]
    float delta_4; // [esp+24h] [ebp-20h]
    float speed; // [esp+2Ch] [ebp-18h]
    float viewDir[3]; // [esp+30h] [ebp-14h] BYREF
    float moveDir[2]; // [esp+3Ch] [ebp-8h] BYREF

    if ( !self && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp", 2888, 0, "%s", "self") )
        __debugbreak();
    if ( !self->ent
        && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp", 2889, 0, "%s", "self->ent") )
    {
        __debugbreak();
    }
    if ( !pusher && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp", 2890, 0, "%s", "pusher") )
        __debugbreak();
    if ( !pusher->client
        && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp", 2891, 0, "%s", "pusher->client") )
    {
        __debugbreak();
    }
    delta = self->ent->r.currentOrigin[0] - pusher->r.currentOrigin[0];
    delta_4 = self->ent->r.currentOrigin[1] - pusher->r.currentOrigin[1];
    speed = Vec2NormalizeTo(pusher->client->ps.velocity, moveDir);
    if ( speed == 0.0 )
    {
        BG_GetPlayerViewDirection(&pusher->client->ps, viewDir, 0, 0);
        Vec2NormalizeTo(viewDir, moveDir);
    }
    *pushDir = moveDir[1];
    pushDir[1] = -moveDir[0];
    //*((unsigned int *)pushDir + 1) = LODWORD(moveDir[0]) ^ _mask__NegFloat_;

    if ( (float)((float)(*pushDir * delta) + (float)(pushDir[1] * delta_4)) < 0.0 )
    {
        //*(unsigned int *)pushDir = LODWORD(moveDir[1]) ^ _mask__NegFloat_;
        pushDir[0] = -moveDir[1];
        pushDir[1] = moveDir[0];
    }
    if ( speed < 60.0 )
        speed = ACTOR_PLAYER_PUSH_MIN_SPEED;
    return (float)(speed * 0.05f);
}

int __fastcall Actor_PhysicsCheckMoveAwayNoWorse(
                actor_s *self,
                gentity_s *other,
                int flags,
                float distanceSqrd,
                float lengthSqrd)
{
    float v7; // [esp+10h] [ebp-18h]
    float v8; // [esp+14h] [ebp-14h]
    float v9; // [esp+20h] [ebp-8h]
    float v10; // [esp+24h] [ebp-4h]

    v9 = other->r.currentOrigin[0] - self->Physics.vOrigin[0];
    v10 = other->r.currentOrigin[1] - self->Physics.vOrigin[1];
    if ( (float)((float)(v9 * v9) + (float)(v10 * v10)) <= distanceSqrd )
        return 0;
    v7 = self->ent->r.currentOrigin[0] - self->Physics.vOrigin[0];
    v8 = self->ent->r.currentOrigin[1] - self->Physics.vOrigin[1];
    if ( (float)((float)(v7 * v7) + (float)(v8 * v8)) <= lengthSqrd || !Actor_MoveAwayNoWorse(self) )
        return 0;
    self->ent->flags &= static_cast<gentityFlags_t>(0xE7FFFFFFu);
    self->ent->flags |= static_cast<gentityFlags_t>(flags);
    return 1;
}

int __cdecl Actor_MoveAwayNoWorse(actor_s *self)
{
    float v2; // [esp+8h] [ebp-24h]
    float v3; // [esp+Ch] [ebp-20h]
    float v4; // [esp+18h] [ebp-14h]
    float v5; // [esp+1Ch] [ebp-10h]
    int bResult; // [esp+20h] [ebp-Ch]
    actor_s *other; // [esp+24h] [ebp-8h]
    int i; // [esp+28h] [ebp-4h]

    bResult = 1;
    for ( i = 0; i < MAX_ACTORS; ++i )
    {
        other = &level.actors[i];
        if ( other->inuse
            && other != self
            && (!self->pCloseEnt.isDefined() || other->ent != self->pCloseEnt.ent()) )
        {
            v4 = other->ent->r.currentOrigin[0] - self->Physics.vOrigin[0];
            v5 = other->ent->r.currentOrigin[1] - self->Physics.vOrigin[1];
            if ( (float)((float)(v4 * v4) + (float)(v5 * v5)) < 900.0 )
            {
                v2 = other->ent->r.currentOrigin[0] - self->ent->r.currentOrigin[0];
                v3 = other->ent->r.currentOrigin[1] - self->ent->r.currentOrigin[1];
                if ( (float)((float)(v2 * v2) + (float)(v3 * v3)) >= 900.0
                    && !Actor_AtDifferentElevation(self->ent->r.currentOrigin, other->ent->r.currentOrigin) )
                {
                    if ( !other->pCloseEnt.isDefined() && !Actor_AtClaimNode(other))
                        other->pCloseEnt.setEnt(self->ent);
                    bResult = 0;
                }
            }
        }
    }
    return bResult;
}

bool __cdecl Actor_AtDifferentElevation(float *vOrgSelf, float *vOrgOther)
{
    return fabs(vOrgSelf[2] - vOrgOther[2]) >= 80.0;
}

void __cdecl actor_controller(const gentity_s *self, int *partBits)
{
    float v2; // [esp+0h] [ebp-18h]
    float fFrac; // [esp+Ch] [ebp-Ch]
    DObjAnimMat *rotTrans; // [esp+10h] [ebp-8h]
    actor_prone_info_s *pProneInfo; // [esp+14h] [ebp-4h]

    if ( !self->actor
        && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp", 3233, 0, "%s", "self->actor") )
    {
        __debugbreak();
    }
    pProneInfo = &self->actor->ProneInfo;
    if ( BG_ActorIsProne(pProneInfo, level.time) && SV_DObjSetRotTransIndex(self, partBits, 0) )
    {
        fFrac = BG_GetActorProneFraction(pProneInfo, level.time);
        rotTrans = SV_DObjGetRotTransArray(self);
        if ( rotTrans )
        {
            v2 = (float)(pProneInfo->fTorsoPitch * fFrac) * 0.0087266462;
            rotTrans->quat[0] = 0.0f;
            rotTrans->quat[2] = 0.0f;
            rotTrans->quat[3] = cos(v2);
            rotTrans->quat[1] = sin(v2);
            DObjSetTrans(rotTrans, vec3_origin);
        }
    }
}

bool __fastcall Actor_PointNear(const float *vPoint, const float *vGoalPos)
{
    float v3; // [esp+10h] [ebp-8h]
    float deltaHeight; // [esp+14h] [ebp-4h]

    deltaHeight = vPoint[2] - vGoalPos[2];
    if ( (float)(deltaHeight * deltaHeight) > 6400.0 )
        return 0;
    v3 = vGoalPos[1] - vPoint[1];
    return (float)((float)((float)(*vGoalPos - *vPoint) * (float)(*vGoalPos - *vPoint)) + (float)(v3 * v3)) <= 900.0;
}

bool __fastcall Actor_PointNearNode(const float *vPoint, const pathnode_t *node)
{
    float v3; // [esp+14h] [ebp-8h]
    float deltaHeight; // [esp+18h] [ebp-4h]

    deltaHeight = vPoint[2] - node->constant.vOrigin[2];
    if ( (float)(deltaHeight * deltaHeight) > 6400.0 )
        return 0;
    v3 = node->constant.vOrigin[1] - vPoint[1];
    return (float)(15.0 * 15.0) >= (float)((float)((float)(node->constant.vOrigin[0] - *vPoint)
                                                                                             * (float)(node->constant.vOrigin[0] - *vPoint))
                                                                             + (float)(v3 * v3));
}

bool __fastcall Actor_PointAtGoal(const float *vPoint, const actor_goal_s *goal)
{
    float v3; // [esp+Ch] [ebp-Ch]
    const gentity_s *volume; // [esp+10h] [ebp-8h]
    float deltaHeight; // [esp+14h] [ebp-4h]

    deltaHeight = vPoint[2] - goal->pos[2];
    if ( (float)(deltaHeight * deltaHeight) > (float)(goal->height * goal->height) )
        return 0;
    v3 = goal->pos[1] - vPoint[1];
    if ( (float)((float)((float)(goal->pos[0] - *vPoint) * (float)(goal->pos[0] - *vPoint)) + (float)(v3 * v3)) > (float)(goal->radius * goal->radius) )
        return 0;
    volume = goal->volume;
    return !volume || SV_EntityContact(vPoint, vPoint, volume);
}

bool __fastcall Actor_PointNearGoal(const float *vPoint, const actor_goal_s *goal, double buffer)
{
    // Preserve SP's vertical slab and expanded horizontal radius. Turret AI uses
    // a positive buffer when deciding whether the actor has reached its gun.
    const float deltaHeight = vPoint[2] - goal->pos[2];
    if (deltaHeight * deltaHeight > goal->height * goal->height)
        return false;

    const float radius = goal->radius + static_cast<float>(buffer);
    return Vec2DistanceSq(vPoint, goal->pos) <= radius * radius;
}

bool __fastcall Actor_PointNearPoint(const float *vPoint, const float *vGoalPos, float buffer)
{
    float v4; // [esp+10h] [ebp-8h]
    float deltaHeight; // [esp+14h] [ebp-4h]

    deltaHeight = vPoint[2] - vGoalPos[2];
    if ( (float)(deltaHeight * deltaHeight) > 6400.0 )
        return 0;
    v4 = vGoalPos[1] - vPoint[1];
    return (float)(buffer * buffer) >= (float)((float)((float)(*vGoalPos - *vPoint) * (float)(*vGoalPos - *vPoint))
                                                                                     + (float)(v4 * v4));
}

bool __fastcall Actor_PointAt(const float *vPoint, const float *vGoalPos)
{
    float v3; // [esp+10h] [ebp-8h]
    float deltaHeight; // [esp+14h] [ebp-4h]

    deltaHeight = vPoint[2] - vGoalPos[2];
    if ( (float)(deltaHeight * deltaHeight) > 6400.0 )
        return 0;
    v3 = vGoalPos[1] - vPoint[1];
    return (float)((float)((float)(*vGoalPos - *vPoint) * (float)(*vGoalPos - *vPoint)) + (float)(v3 * v3)) <= 4.0;
}

bool __fastcall Actor_IsAtGoal(actor_s *self)
{
    gentity_s *ent; // [esp+4h] [ebp-4h]

    if ( !self && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp", 3366, 0, "%s", "self") )
        __debugbreak();
    if ( !self->sentient
        && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp", 3367, 0, "%s", "self->sentient") )
    {
        __debugbreak();
    }
    ent = self->ent;
    if ( !self->ent && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp", 3370, 0, "%s", "ent") )
        __debugbreak();
    if ( !Actor_PointAtGoal(ent->r.currentOrigin, &self->codeGoal) )
        return 0;
    if ( Actor_HasPath(self) )
        return Actor_PointAtGoal(self->Path.vFinalGoal, &self->codeGoal)
                && (!self->sentient->pClaimedNode
                 || Actor_KeepClaimedNode(self)
                 || Actor_PointAt(ent->r.currentOrigin, self->sentient->pClaimedNode->constant.vOrigin));
    else
        return !self->sentient->pClaimedNode || Actor_IsNearClaimedNode(self);
}

bool __fastcall Actor_IsAtScriptGoal(actor_s *self)
{
    if ( !self && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp", 3398, 0, "%s", "self") )
        __debugbreak();
    if ( !self->ent
        && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp", 3399, 0, "%s", "self->ent") )
    {
        __debugbreak();
    }
    if ( !self->sentient
        && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp", 3400, 0, "%s", "self->sentient") )
    {
        __debugbreak();
    }
    if ( !Actor_PointAtGoal(self->ent->r.currentOrigin, &self->scriptGoal) )
        return 0;
    if ( Actor_HasPath(self) )
        return Actor_PointAtGoal(self->Path.vFinalGoal, &self->scriptGoal);
    return 1;
}

bool __fastcall Actor_IsNearClaimedNode(actor_s *self)
{
    if ( !self && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp", 3418, 0, "%s", "self") )
        __debugbreak();
    if ( !self->ent
        && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp", 3419, 0, "%s", "self->ent") )
    {
        __debugbreak();
    }
    if ( !self->sentient
        && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp", 3420, 0, "%s", "self->sentient") )
    {
        __debugbreak();
    }
    if ( !self->sentient->pClaimedNode
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp",
                    3421,
                    0,
                    "%s",
                    "self->sentient->pClaimedNode") )
    {
        __debugbreak();
    }
    return Actor_KeepClaimedNode(self) || Actor_PointNearNode(self->ent->r.currentOrigin, self->sentient->pClaimedNode);
}

gentity_s *__fastcall Actor_IsKnownEnemyInRegion(
                const actor_s *self,
                const gentity_s *volume,
                const float *position,
                float radius)
{
    float v7; // [esp+14h] [ebp-18h]
    float v8; // [esp+18h] [ebp-14h]
    const sentient_s *sentient; // [esp+20h] [ebp-Ch]
    const actor_s *actor; // [esp+24h] [ebp-8h]
    unsigned int i; // [esp+28h] [ebp-4h]

    if ( !self && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp", 3436, 0, "%s", "self") )
        __debugbreak();
    if ( !position
        && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp", 3437, 0, "%s", "position") )
    {
        __debugbreak();
    }
    if ( radius == 0.0 && !volume )
        return 0;
    for ( i = 0; i < 0x30; ++i )
    {
        if ( level.sentients[i].inuse )
        {
            if ( self->sentientInfo[i].lastKnownPosTime )
            {
                if ( level.time - self->sentientInfo[i].lastKnownPosTime <= 10000 )
                {
                    sentient = &level.sentients[i];
                    if ( sentient->eTeam != self->sentient->eTeam && (float)sentient->ent->health != 0.0 )
                    {
                        actor = sentient->ent->actor;
                        if ( !actor || !actor->ignoreForFixedNodeSafeCheck && !Actor_IsDying(actor) )
                        {
                            if ( volume )
                            {
                                v7 = volume->r.currentOrigin[0] - self->sentientInfo[i].vLastKnownPos[0];
                                v8 = volume->r.currentOrigin[1] - self->sentientInfo[i].vLastKnownPos[1];
                                if ( (float)((float)(v7 * v7) + (float)(v8 * v8)) <= self->fixedNodeSafeVolumeRadiusSq
                                    && SV_EntityContact(self->sentientInfo[i].vLastKnownPos, self->sentientInfo[i].vLastKnownPos, volume) )
                                {
                                    return level.sentients[i].ent;
                                }
                            }
                            else if ( Actor_PointNearPoint(position, self->sentientInfo[i].vLastKnownPos, radius) )
                            {
                                return level.sentients[i].ent;
                            }
                        }
                    }
                }
            }
        }
    }
    return 0;
}

void __fastcall Actor_FindPathToGoalDirect(actor_s *self)
{
    bool validPath; // [esp+7h] [ebp-1h]

    if ( Actor_HasPath(self) || level.time >= self->pathWaitTime )
    {
        validPath = Actor_FindPathToGoalDirectInternal(self);
        if ( !Actor_HasPath(self) )
        {
            Actor_ClearPileUp(self);
            if ( !validPath )
                Actor_HandleInvalidPath(self);
        }
    }
    else
    {
        Actor_ClearPileUp(self);
    }
}

bool __fastcall Actor_FindPathToGoalDirectInternal(actor_s *self)
{
    float vGoalPos[3]; // [esp+38h] [ebp-374h] BYREF
    float perp[2]; // [esp+44h] [ebp-368h]
    float dist[4]; // [esp+4Ch] [ebp-360h] BYREF
    pathsort_t nodes[64]; // [esp+5Ch] [ebp-350h] BYREF
    float stepheight; // [esp+360h] [ebp-4Ch]
    pathnode_t *pNearestNode; // [esp+364h] [ebp-48h]
    float vNewGoalPos[3]; // [esp+368h] [ebp-44h] BYREF
    int iPlaneCount; // [esp+374h] [ebp-38h]
    pathnode_t *pNodeTo; // [esp+378h] [ebp-34h]
    int nodeCount; // [esp+37Ch] [ebp-30h] BYREF
    float sideMove; // [esp+380h] [ebp-2Ch]
    team_t eTeam; // [esp+384h] [ebp-28h]
    pathnode_t *pNodeTo2; // [esp+388h] [ebp-24h]
    float vNormal[4][2]; // [esp+38Ch] [ebp-20h] BYREF

    if ( !self && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp", 3490, 0, "%s", "self") )
        __debugbreak();
    if ( !self->sentient
        && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp", 3491, 0, "%s", "self->sentient") )
    {
        __debugbreak();
    }
    if ( Actor_HasPath(self) )
    {
        if ( !Path_NeedsReevaluation(&self->Path) && Actor_PointAtGoal(self->Path.vFinalGoal, &self->codeGoal) )
            return 1;
        Actor_ClearPath(self);
    }
    else if ( self->meleeAttackDist == 0.0 && Actor_PointAtGoal(self->ent->r.currentOrigin, &self->codeGoal) )
    {
        return 1;
    }
    sideMove = fabs(self->sideMove);
    if ( sideMove > (float)(self->codeGoal.radius - 15.0) )
        sideMove = self->codeGoal.radius - 15.0;
    if ( sideMove <= 0.0 )
        return Actor_FindPath(self, self->codeGoal.pos, 1, 0);
    iPlaneCount = 0;
    Sentient_InvalidateNearestNode(self->sentient);
    pNearestNode = Sentient_NearestNode(self->sentient);
    if ( !pNearestNode )
        return 0;
    pNodeTo = Path_NearestNode(self->codeGoal.pos, nodes, -2, 192.0, &nodeCount, 64, NEAREST_NODE_DO_HEIGHT_CHECK);
    if ( !pNodeTo )
        return 0;
    perp[0] = self->Path.lookaheadDir[1];
    perp[1] = -self->Path.lookaheadDir[0];
    if (self->sideMove < 0.0)
        sideMove = -sideMove;
    vNewGoalPos[0] = (float)(sideMove * perp[0]) + self->codeGoal.pos[0];
    vNewGoalPos[1] = (float)(sideMove * perp[1]) + self->codeGoal.pos[1];
    vNewGoalPos[2] = self->codeGoal.pos[2];
    eTeam = self->sentient->eTeam;
    if ( self->Physics.prone )
        stepheight = 10.0f;
    else
        stepheight = 18.0f;
    pNodeTo2 = Path_FindCloseNode(eTeam, pNodeTo, vNewGoalPos, 1);
    Path_PredictionTrace(pNodeTo2->constant.vOrigin, vNewGoalPos, Com_CurrentEntityNoneNumber(), 0x820011, vGoalPos, stepheight, 1);
    if ( Actor_PointAtGoal(vGoalPos, &self->codeGoal) )
    {
        pNodeTo = pNodeTo2;
    }
    else if ( Actor_PointAtGoal(pNodeTo2->constant.vOrigin, &self->codeGoal) )
    {
        pNodeTo = pNodeTo2;
        vGoalPos[0] = pNodeTo2->constant.vOrigin[0];
        vGoalPos[1] = pNodeTo2->constant.vOrigin[1];
        vGoalPos[2] = pNodeTo2->constant.vOrigin[2];
    }
    else
    {
        vGoalPos[0] = self->codeGoal.pos[0];
        vGoalPos[1] = self->codeGoal.pos[1];
        vGoalPos[2] = self->codeGoal.pos[2];
    }
    if ( iPlaneCount )
    {
        if ( self->badPlaceAwareness == 0.0 )
            Path_FindPathFromToNotCrossPlanes(
                &self->Path,
                eTeam,
                pNearestNode,
                self->ent->r.currentOrigin,
                pNodeTo,
                vGoalPos,
                vNormal,
                dist,
                iPlaneCount,
                1,
                1);
        else
            Path_FindPathFromToNotCrossPlanes(
                &self->Path,
                eTeam,
                pNearestNode,
                self->ent->r.currentOrigin,
                pNodeTo,
                vGoalPos,
                vNormal,
                dist,
                iPlaneCount,
                1,
                0);
    }
    else if ( self->badPlaceAwareness == 0.0 )
    {
        Path_FindPathFromTo(&self->Path, eTeam, pNearestNode, self->ent->r.currentOrigin, pNodeTo, vGoalPos, 1, 1);
    }
    else
    {
        Path_FindPathFromTo(&self->Path, eTeam, pNearestNode, self->ent->r.currentOrigin, pNodeTo, vGoalPos, 1, 0);
    }
    return Actor_HasPath(self);
}

static bool IW3Campaign_IsSuppressedInAnyway(const actor_s *self);

void __fastcall Actor_HandleInvalidPath(actor_s *self)
{
    if ( !self && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp", 3607, 0, "%s", "self") )
        __debugbreak();
    self->pathWaitTime = level.time + 500;
    if ( !self->useMeleeAttackSpot )
    {
        Actor_TeamMoveBlocked(self);
        // SP treats bad paths while suppressed as routine unless explicitly
        // requested by ai_badPathSpam; keep the bad_path script notification.
        if (!Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname"))
            || !IW3Campaign_IsSuppressedInAnyway(self)
            || Dvar_GetBool("ai_badPathSpam"))
        Com_Printf(
            18,
            "%sAI (entity %d, origin %.1f %.1f %.1f) couldn't find path: attempt [%.1f %.1f %.1f], codeGoal [%.1f %.1f %.1f], scriptGoal [%.1f %.1f %.1f], useEnemyGoal %d, nearestNode %d.\n",
            "^1",
            self->ent->s.number,
            self->ent->r.currentOrigin[0],
            self->ent->r.currentOrigin[1],
            self->ent->r.currentOrigin[2],
            g_pathAttemptGoalPos[0], g_pathAttemptGoalPos[1], g_pathAttemptGoalPos[2],
            self->codeGoal.pos[0], self->codeGoal.pos[1], self->codeGoal.pos[2],
            self->scriptGoal.pos[0], self->scriptGoal.pos[1], self->scriptGoal.pos[2],
            self->useEnemyGoal, self->sentient->pNearestNode
                ? static_cast<int>(Path_ConvertNodeToIndex(self->sentient->pNearestNode)) : -1);
        if ( !self->ent
            && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp", 3630, 0, "%s", "self->ent") )
        {
            __debugbreak();
        }
        Scr_AddVector(g_pathAttemptGoalPos, SCRIPTINSTANCE_SERVER);
        Scr_Notify(self->ent, scr_const.bad_path, 1u);
    }
}

static pathnode_t *IW3Campaign_FindClaimedCoverNode(actor_s *self)
{
    pathnode_t *claimed = self->sentient->pClaimedNode;
    const bool claimedMatchesGoal = claimed && Actor_PointAtGoal(claimed->constant.vOrigin, &self->codeGoal);
    if (claimedMatchesGoal && Actor_Cover_IsValidCover(self, claimed))
        return claimed;

    if (Actor_GetTargetEntity(self) || !self->codeGoal.node)
    {
        if (pathnode_t *cover = Actor_Cover_FindBestCover(self))
            return cover;
        return claimedMatchesGoal ? claimed : nullptr;
    }

    if (Actor_Cover_IsValidCover(self, self->codeGoal.node)
        && Actor_PointAtGoal(self->codeGoal.node->constant.vOrigin, &self->codeGoal))
        return self->codeGoal.node;
    return nullptr;
}

static bool IW3Campaign_IsDoingCover(const actor_s *self)
{
    const scr_animscript_t *script = self->pAnimScriptFunc;
    const AnimScriptList *table = g_animScriptTable[self->species];
    return table && (script == &table->cover_left
        || script == &table->cover_right
        || script == &table->cover_stand
        || script == &table->cover_crouch
        || script == &table->cover_wide_left
        || script == &table->cover_wide_right);
}

static bool IW3Campaign_IsReactingDuringReacquire(const actor_s *self)
{
    const unsigned int stateLevel = self->stateLevel;
    return self->eState[stateLevel] == AIS_EXPOSED
        && self->eSubState[stateLevel] == STATE_EXPOSED_COMBAT
        && self->exposedDuration + self->exposedStartTime > level.time;
}

static bool IW3Campaign_IsSuppressedInAnyway(const actor_s *self)
{
    if (self->suppressionStartTime > 0)
        return true;
    const T4ActorScriptExtension *extension = T4Actor_GetScriptExtension(const_cast<actor_s *>(self));
    for (int i = 0; i < 4; ++i)
    {
        if (extension->suppressionLines[i].time)
            return true;
    }
    return false;
}

static bool IW3Campaign_IsFixedNodeUseable(actor_s *self)
{
    pathnode_t *node = self->codeGoal.node;
    if (!Actor_HasPath(self))
    {
        if (Actor_PointNear(self->codeGoal.pos, self->ent->r.currentOrigin))
        {
            self->commitToFixedNode = false;
            return true;
        }
    }
    else if (Actor_PointNear(self->codeGoal.pos, self->Path.vFinalGoal)
        || (self->arrivalInfo.animscriptOverrideRunTo
            && Actor_PointNear(self->arrivalInfo.animscriptOverrideRunToPos, self->Path.vFinalGoal)))
    {
        return true;
    }

    if (node && !Path_CanClaimNode(node, self->sentient))
    {
        if (PathNodeOwner(&node->dynamic).isDefined())
        {
            sentient_s *owner = PathNodeOwner(&node->dynamic).sentient();
            Scr_AddEntity(owner->ent);
            Scr_Notify(self->ent, actor_scr_const.node_taken, 1);
        }
        return false;
    }

    gentity_s *safeVolume = self->fixedNodeSafeVolume.isDefined()
        ? self->fixedNodeSafeVolume.ent() : nullptr;
    gentity_s *enemy = Actor_IsKnownEnemyInRegion(
        self, safeVolume, self->codeGoal.pos, self->fixedNodeSafeRadius);
    if (enemy)
    {
        Scr_AddEntity(enemy);
        Scr_Notify(self->ent, actor_scr_const.node_not_safe, 1);
        return false;
    }
    return true;
}

static bool IW3Campaign_InFixedNodeExposedCombat(actor_s *self)
{
    gentity_s *target = Actor_GetTargetEntity(self);
    if (!target)
        return false;
    if (target->sentient
        && level.time - self->sentientInfo[target->sentient - level.sentients].lastKnownPosTime > 10000)
        return false;
    if (!g_animScriptTable[self->species]
        || self->pAnimScriptFunc != reinterpret_cast<scr_animscript_t *>(g_animScriptTable[self->species]))
        return false;
    const float buffer = self->codeGoal.radius <= 64.0f ? self->codeGoal.radius : 64.0f;
    return Actor_PointNearPoint(self->ent->r.currentOrigin, self->codeGoal.pos, buffer);
}

static void IW3Campaign_TryPathToArrivalPos(actor_s *self)
{
    const path_t savedPath = self->Path;
    if (!Actor_FindPath(self, self->arrivalInfo.animscriptOverrideRunToPos, 1, false))
    {
        Actor_ClearPath(self);
        self->Path = savedPath;
        self->arrivalInfo.animscriptOverrideRunTo = false;
        self->arrivalInfo.arrivalNotifyRequested = false;
    }
}

static void IW3Campaign_FindPathToFixedNode(actor_s *self)
{
    self->useEnemyGoal = false;
    float previousGoal[3];
    Vec3Copy(self->codeGoal.pos, previousGoal);
    Actor_UpdateGoalPos(self);
    self->goalPosChanged = !Vec3Compare(previousGoal, self->codeGoal.pos);
    if (self->goalPosChanged)
    {
        Scr_Notify(self->ent, scr_const.goal_changed, 0);
        self->commitToFixedNode = false;
    }
    if (IW3Campaign_InFixedNodeExposedCombat(self))
        return;

    if (!Actor_KeepClaimedNode(self))
    {
        if (IW3Campaign_IsDoingCover(self))
            self->Path.flags |= 0x100u;
        sentient_s *sentient = self->sentient;
        pathnode_t *node = self->codeGoal.node;
        pathnode_t *previousClaim = sentient->pClaimedNode;
        if (IW3Campaign_IsFixedNodeUseable(self) || self->commitToFixedNode)
        {
            if (self->arrivalInfo.animscriptOverrideRunTo)
                IW3Campaign_TryPathToArrivalPos(self);
            else if (!node)
            {
                Actor_FindPathToGoalDirect(self);
                if (Actor_HasPath(self) && !self->commitToFixedNode)
                {
                    self->commitToFixedNode = true;
                    Scr_Notify(self->ent, actor_scr_const.start_move, 0);
                }
                node = nullptr;
            }
            else if (!Actor_FindPathToClaimNode(self, node))
            {
                Actor_TeamMoveBlocked(self);
                node = nullptr;
            }
            else if (!self->commitToFixedNode && Actor_HasPath(self))
            {
                self->commitToFixedNode = true;
                Scr_Notify(self->ent, actor_scr_const.start_move, 0);
            }

        }
        else
        {
            if (Actor_HasPath(self))
            {
                Actor_ClearPath(self);
                Actor_TeamMoveBlocked(self);
            }
            return;
        }

        // Preserve SP's claim transition after the path attempt: an existing
        // path claims its destination node, including null when movement is
        // going to an unrestricted point; a failed path with no route leaves
        // the prior claim untouched.
        if (node)
        {
            if (Path_CanClaimNode(node, sentient) || Actor_HasPath(self))
                Sentient_ClaimNode(sentient, node);
        }
        else if (Actor_HasPath(self))
        {
            Sentient_ClaimNode(sentient, nullptr);
        }

        if (!Actor_HasPath(self) && !self->goalPosChanged)
        {
            const pathnode_t *claimed = sentient->pClaimedNode;
            self->goalPosChanged = claimed && claimed != previousClaim;
            if (self->goalPosChanged)
            {
                Scr_Notify(self->ent, scr_const.goal_changed, 0);
                self->commitToFixedNode = false;
            }
        }
        return;
    }

    if (Actor_HasPath(self))
    {
        Actor_ClearPath(self);
        Actor_TeamMoveBlocked(self);
    }
}

static bool IW3Campaign_DistanceFromPathSegment(const float *origin,
    const float *pathPoint, float length, const float *direction, float requiredDistSq)
{
    const float along = direction[0] * (pathPoint[0] - origin[0])
        + direction[1] * (pathPoint[1] - origin[1]);
    if (along >= length)
        return false;
    if (along > 0.0f)
    {
        const float across = direction[1] * (pathPoint[0] - origin[0])
            - direction[0] * (pathPoint[1] - origin[1]);
        return across * across < requiredDistSq;
    }
    return Vec2DistanceSq(origin, pathPoint) < requiredDistSq;
}

static bool IW3Campaign_IsAlongPath(actor_s *self, const float *origin,
    const float *pathPoint, bool hadPath)
{
    const path_t *path = &self->Path;
    iassert(path->wPathLen > 0);
    iassert(path->lookaheadNextNode >= 0 && path->lookaheadNextNode < path->wPathLen);
    float lookahead = self->pathEnemyLookahead + (hadPath ? 0.0f : 256.0f);
    const float reqDistSq = lookahead * lookahead;
    if (Vec2DistanceSq(self->ent->r.currentOrigin, origin) < reqDistSq)
        return true;
    if (IW3Campaign_DistanceFromPathSegment(origin, pathPoint,
        path->fLookaheadDist, path->lookaheadDir, reqDistSq))
        return true;
    const pathpoint_t *next = &path->pts[path->lookaheadNextNode];
    if (IW3Campaign_DistanceFromPathSegment(origin, next->vOrigPoint,
        path->fLookaheadDistToNextNode, next->fDir2D, reqDistSq))
        return true;

    float walked = path->fLookaheadDist + path->fLookaheadDistToNextNode;
    int index = path->lookaheadNextNode;
    while (walked < self->pathEnemyFightDist && --index >= 0)
    {
        const pathpoint_t *point = &path->pts[index];
        if (IW3Campaign_DistanceFromPathSegment(origin, point->vOrigPoint,
            point->fOrigLength, point->fDir2D, reqDistSq))
            return true;
        walked += point->fOrigLength;
    }
    return false;
}

static bool IW3Campaign_EnemyInPathFightDist(actor_s *self, sentient_s *enemy)
{
    const float *actorOrigin = self->ent->r.currentOrigin;
    const float *enemyOrigin = enemy->ent->r.currentOrigin;
    const float distance = self->pathEnemyFightDist;
    return Vec2DistanceSq(actorOrigin, enemyOrigin) < distance * distance
        && std::fabs(enemyOrigin[2] - actorOrigin[2]) <= self->codeGoal.height;
}

static bool IW3Campaign_CheckStop(actor_s *self, bool canUseEnemyGoal,
    pathnode_t *node, bool hadPath)
{
    sentient_s *target = Actor_GetTargetSentient(self);
    if (!target || !Actor_HasPath(self) || !IW3Campaign_EnemyInPathFightDist(self, target)
        || (node && Actor_PointNearNode(self->ent->r.currentOrigin, node))
        || (self->arrivalInfo.animscriptOverrideRunTo
            && Actor_PointNear(self->ent->r.currentOrigin, self->arrivalInfo.animscriptOverrideRunToPos))
        || !Actor_CanSeeEnemy(self))
        return false;

    float pathEnd[3];
    pathEnd[0] = self->ent->r.currentOrigin[0] + self->Path.lookaheadDir[0] * self->Path.fLookaheadDist;
    pathEnd[1] = self->ent->r.currentOrigin[1] + self->Path.lookaheadDir[1] * self->Path.fLookaheadDist;
    pathEnd[2] = self->ent->r.currentOrigin[2];
    const float toEnemyX = target->ent->r.currentOrigin[0] - pathEnd[0];
    const float toEnemyY = target->ent->r.currentOrigin[1] - pathEnd[1];
    if (self->Path.lookaheadDir[0] * toEnemyX + self->Path.lookaheadDir[1] * toEnemyY > 0.0f
        && toEnemyX * toEnemyX + toEnemyY * toEnemyY < self->Path.fLookaheadDist * self->Path.fLookaheadDist)
    {
        if (canUseEnemyGoal && !self->useEnemyGoal)
        {
            self->useEnemyGoal = true;
            Actor_UpdateGoalPos(self);
        }
        return true;
    }

    if (Actor_PointAtGoal(self->ent->r.currentOrigin, &self->codeGoal) && Actor_CanSeeEnemy(self))
    {
        if (!node || Path_DistanceGreaterThan(&self->Path,
            Vec2Distance(target->ent->r.currentOrigin, node->constant.vOrigin)))
            return true;
    }

    if (!canUseEnemyGoal || self->useEnemyGoal
        || Actor_PointAtGoal(self->ent->r.currentOrigin, &self->codeGoal)
        || !IW3Campaign_IsAlongPath(self, target->ent->r.currentOrigin, pathEnd, hadPath))
        return false;

    self->useEnemyGoal = true;
    Actor_UpdateGoalPos(self);
    pathnode_t *claimed = self->sentient->pClaimedNode;
    if (claimed && Actor_PointAtGoal(claimed->constant.vOrigin, &self->codeGoal))
        return claimed != node;
    return !node || !Actor_PointAtGoal(node->constant.vOrigin, &self->codeGoal);
}

void __fastcall Actor_FindPathToGoal(actor_s *self)
{
    iassert(self);
    if (!DB_HasGameplayCapability(MAP_CAPABILITY_HUMAN_ACTORS))
    {
        Actor_FindPathToGoalDirect(self);
        return;
    }
    if (self->ent->tagInfo)
    {
        Actor_ClearPath(self);
        return;
    }

    const bool hadPath = Path_Exists(&self->Path);
    if (!hadPath && level.time < self->iTeamMoveWaitTime)
        return;
    IW3Campaign_UpdateDesiredChainPos(self);
    if (self->fixedNode)
    {
        IW3Campaign_FindPathToFixedNode(self);
        return;
    }

    const bool canUseEnemyGoal = Actor_KnowAboutEnemy(self, hadPath);
    if (!canUseEnemyGoal)
        self->useEnemyGoal = false;
    float previousGoal[3];
    Vec3Copy(self->codeGoal.pos, previousGoal);
    Actor_UpdateGoalPos(self);
    self->goalPosChanged = !Vec3Compare(previousGoal, self->codeGoal.pos);
    if (self->goalPosChanged)
        Scr_Notify(self->ent, scr_const.goal_changed, 0);

    pathnode_t *claimedNode = nullptr;
    const AISpecies species = self->species;
    if (Actor_KeepClaimedNode(self))
    {
        if (species)
            MyAssertHandler("actor_mp.cpp", __LINE__, 0, "%s", "CoD4 cover path is human-only");
        if (Actor_HasPath(self))
        {
            Actor_ClearPath(self);
            Actor_TeamMoveBlocked(self);
        }
        return;
    }

    if (!species)
    {
        if (IW3Campaign_IsReactingDuringReacquire(self) && !self->arrivalInfo.animscriptOverrideRunTo)
            return;
        if (IW3Campaign_IsDoingCover(self))
            self->Path.flags |= 0x100u;
        claimedNode = IW3Campaign_FindClaimedCoverNode(self);
    }
    sentient_s *sentient = self->sentient;
    pathnode_t *previousClaim = sentient->pClaimedNode;
    if (self->arrivalInfo.animscriptOverrideRunTo)
    {
        IW3Campaign_TryPathToArrivalPos(self);
    }
    else if (!claimedNode)
    {
        if (!self->useEnemyGoal)
            Actor_FindPathToGoalDirect(self);
        else
        {
            self->useEnemyGoal = false;
            Actor_UpdateGoalPos(self);
            if (Actor_HasPath(self))
            {
                Actor_ClearPath(self);
                Actor_TeamMoveBlocked(self);
            }
        }
    }
    else if (!Actor_FindPathToClaimNode(self, claimedNode))
    {
        if (!IW3Campaign_IsSuppressedInAnyway(self))
            Path_MarkNodeInvalid(claimedNode, sentient->eTeam);
        Actor_TeamMoveBlocked(self);
        claimedNode = nullptr;
    }
    else if (!Actor_HasPath(self) && self->useEnemyGoal)
    {
        if (!Actor_PointAtGoal(self->ent->r.currentOrigin, &self->codeGoal)
            || !Actor_PointNearNode(self->ent->r.currentOrigin, claimedNode))
        {
            self->useEnemyGoal = false;
            Actor_UpdateGoalPos(self);
        }
        Actor_TeamMoveBlocked(self);
    }

    if (IW3Campaign_CheckStop(self, canUseEnemyGoal, claimedNode, hadPath))
    {
        Actor_ClearPath(self);
        Actor_TeamMoveBlocked(self);
        return;
    }
    if (claimedNode || Actor_HasPath(self))
        Sentient_ClaimNode(sentient, claimedNode);
    if (!self->goalPosChanged)
    {
        const pathnode_t *newClaim = sentient->pClaimedNode;
        self->goalPosChanged = newClaim && newClaim != previousClaim;
        if (self->goalPosChanged)
            Scr_Notify(self->ent, scr_const.goal_changed, 0);
    }
}

void __fastcall Actor_FindPathAway(actor_s *self, const float *awayFrom,
    float minSafeDist, int allowNegotiationLinks)
{
    iassert(self);
    iassert(self->sentient);
    iassert(awayFrom);
    Actor_ClearPath(self);
    Path_FindPathAway(&self->Path, self->sentient->eTeam,
        self->ent->r.currentOrigin, awayFrom, minSafeDist, allowNegotiationLinks != 0);
}

void __fastcall Actor_FindPathAwayNotCrossPlanes(actor_s *self, const float *awayFrom,
    float minSafeDist, float *normal, float dist, int useSuppressionPlanes,
    int allowNegotiationLinks)
{
    iassert(self);
    iassert(self->sentient);
    iassert(awayFrom);

    float normals[8][2]{};
    float distances[8]{};
    int planeCount = useSuppressionPlanes
        ? Actor_GetCampaignSuppressionPlanes(self, normals, distances) : 0;
    if (dist != 0.0f)
    {
        iassert(normal);
        iassert(planeCount < 8);
        normals[planeCount][0] = normal[0];
        normals[planeCount][1] = normal[1];
        distances[planeCount++] = dist;
    }

    Actor_ClearPath(self);
    Path_FindPathAwayNotCrossPlanes(&self->Path, self->sentient->eTeam,
        self->ent->r.currentOrigin, awayFrom, minSafeDist,
        normals, distances, planeCount, allowNegotiationLinks != 0);
}

bool __fastcall Actor_FindPath(
                actor_s *self,
                const float *vGoalPos,
                int bAllowNegotiationLinks,
                bool ignoreSuppression)
{
    float distances[4];
    float normals[4][2];
    pathnode_t *pNearestNode; // [esp+20h] [ebp-28h]
    int iPlaneCount; // [esp+24h] [ebp-24h]

    if ( !self && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp", 4344, 0, "%s", "self") )
        __debugbreak();
    if ( !vGoalPos
        && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp", 4345, 0, "%s", "vGoalPos") )
    {
        __debugbreak();
    }
    if ( self->ent->tagInfo )
    {
        Actor_ClearPath(self);
        return 1;
    }
    if ( Actor_HasPath(self) )
    {
        if ( !Path_NeedsReevaluation(&self->Path) && Actor_PointAt(self->Path.vFinalGoal, vGoalPos) )
            return 1;
        Actor_ClearPath(self);
    }
    else if ( Actor_PointAt(self->ent->r.currentOrigin, vGoalPos) )
    {
        return 1;
    }
    iPlaneCount = ignoreSuppression ? 0 : Actor_GetCampaignSuppressionPlanes(self, normals, distances);
    Sentient_InvalidateNearestNode(self->sentient);
    pNearestNode = iPlaneCount
        ? Sentient_NearestNodeSuppressed(self->sentient, normals, distances, iPlaneCount)
        : Sentient_NearestNode(self->sentient);
    if ( !pNearestNode )
    {
        const dvar_s *pathDiagnostics = Dvar_FindVar("iw3_campaignPathDiagnostics");
        if (pathDiagnostics && pathDiagnostics->current.enabled)
        {
            char message[1024];
            Com_sprintf(message, sizeof(message),
                "IW3 campaign actor path rejected: no start node for actor %d at [%.1f %.1f %.1f], goal [%.1f %.1f %.1f], suppressionPlanes %d, suppressionStart %d duration %d.\n",
                self->ent->s.number, self->ent->r.currentOrigin[0], self->ent->r.currentOrigin[1],
                self->ent->r.currentOrigin[2], vGoalPos[0], vGoalPos[1], vGoalPos[2], iPlaneCount,
                self->suppressionStartTime, self->suppressionDuration);
            IW3Campaign_WritePathDiagnostic(message);
        }
        return 0;
    }
    if (iPlaneCount)
        Path_FindPathFromNotCrossPlanes(&self->Path, self->sentient->eTeam, pNearestNode,
            self->ent->r.currentOrigin, vGoalPos, normals, distances, iPlaneCount,
            bAllowNegotiationLinks, self->badPlaceAwareness != 0.0);
    else if ( self->badPlaceAwareness == 0.0 )
        Path_FindPathFrom(
            &self->Path,
            self->sentient->eTeam,
            pNearestNode,
            self->ent->r.currentOrigin,
            vGoalPos,
            bAllowNegotiationLinks,
            1);
    else
        Path_FindPathFrom(
            &self->Path,
            self->sentient->eTeam,
            pNearestNode,
            self->ent->r.currentOrigin,
            vGoalPos,
            bAllowNegotiationLinks,
            0);
    const bool foundPath = Actor_HasPath(self);
    if (!foundPath)
    {
        // Preserve CoD4's normal suppression-plane avoidance first. Friendly
        // movement-only lines are a temporary courtesy constraint, however,
        // and a continuous four-player firefight can keep every approach node
        // across a scripted mission corridor excluded forever. If the normal
        // search has no route, retry while retaining hostile suppression planes
        // but softening only those friendly movement-only lines.
        if (iPlaneCount)
        {
            float retryDistances[4]{};
            float retryNormals[4][2]{};
            const int retryPlaneCount = Actor_GetCampaignSuppressionPlanes(
                self, retryNormals, retryDistances, false);
            if (retryPlaneCount < iPlaneCount)
            {
                Sentient_InvalidateNearestNode(self->sentient);
                pathnode_t *retryStart = retryPlaneCount
                    ? Sentient_NearestNodeSuppressed(self->sentient, retryNormals, retryDistances, retryPlaneCount)
                    : Sentient_NearestNode(self->sentient);
                if (retryStart)
                {
                    Path_Begin(&self->Path);
                    if (retryPlaneCount)
                        Path_FindPathFromNotCrossPlanes(&self->Path, self->sentient->eTeam,
                            retryStart, self->ent->r.currentOrigin, vGoalPos, retryNormals,
                            retryDistances, retryPlaneCount, bAllowNegotiationLinks,
                            self->badPlaceAwareness == 0.0);
                    else
                        Path_FindPathFrom(&self->Path, self->sentient->eTeam, retryStart,
                            self->ent->r.currentOrigin, vGoalPos, bAllowNegotiationLinks,
                            self->badPlaceAwareness == 0.0);
                    static int lastFriendlySuppressionRecoveryLogTime = -10000;
                    if (Actor_HasPath(self)
                        && level.time - lastFriendlySuppressionRecoveryLogTime >= 1000)
                    {
                        lastFriendlySuppressionRecoveryLogTime = level.time;
                        Com_Printf(CON_CHANNEL_AI,
                            "IW3 campaign actor route recovered after friendly movement-only suppression: actor=%d retainedPlanes=%d relaxedPlanes=%d goal=[%.1f %.1f %.1f].\n",
                            self->ent->s.number, retryPlaneCount, iPlaneCount - retryPlaneCount,
                            vGoalPos[0], vGoalPos[1], vGoalPos[2]);
                    }
                    if (Actor_HasPath(self) && self->ent->s.number == 1856)
                    {
                        const dvar_s *pathDiagnostics = Dvar_FindVar("iw3_campaignPathDiagnostics");
                        static int lastPricePathStateTime = -10000;
                        if (pathDiagnostics && pathDiagnostics->current.enabled
                            && level.time - lastPricePathStateTime >= 1000)
                        {
                            lastPricePathStateTime = level.time;
                            Com_Printf(CON_CHANNEL_AI,
                                "IW3 War Pig Price path state: origin=[%.1f %.1f %.1f] velocity=[%.1f %.1f %.1f] goal=[%.1f %.1f %.1f] codeGoal=[%.1f %.1f %.1f] state=%d stateLevel=%d pathLen=%d pathFlags=0x%x pathWaitTime=%d.\n",
                                self->ent->r.currentOrigin[0], self->ent->r.currentOrigin[1], self->ent->r.currentOrigin[2],
                                self->ent->s.lerp.pos.trDelta[0], self->ent->s.lerp.pos.trDelta[1], self->ent->s.lerp.pos.trDelta[2],
                                vGoalPos[0], vGoalPos[1], vGoalPos[2], self->codeGoal.pos[0], self->codeGoal.pos[1],
                                self->codeGoal.pos[2], self->eState[self->stateLevel], self->stateLevel,
                                self->Path.wPathLen, self->Path.flags, self->pathWaitTime);
                        }
                    }
                }
            }
        }

        // CoD4's normal actor path policy avoids every active suppression
        // plane. Under a continuous four-player firefight, hostile planes can
        // form a temporary graph cut across authored campaign corridors (the
        // ordinary search then exhausts immediately after rejecting every
        // outgoing link). Preserve the retail avoidance search and the
        // movement-only retry above; only for the IW3 campaign runtime, fall
        // back to a normal graph route when both have no route. Suppression
        // still drives the actor's combat/cover response, and bad-place and
        // negotiation rules remain in force.
        if (!Actor_HasPath(self) && iPlaneCount
            && Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname")))
        {
            Sentient_InvalidateNearestNode(self->sentient);
            pathnode_t *retryStart = Sentient_NearestNode(self->sentient);
            if (retryStart)
            {
                Path_Begin(&self->Path);
                Path_FindPathFrom(&self->Path, self->sentient->eTeam, retryStart,
                    self->ent->r.currentOrigin, vGoalPos, bAllowNegotiationLinks,
                    self->badPlaceAwareness == 0.0);
                static int lastCampaignSuppressionFallbackLogTime = -10000;
                if (Actor_HasPath(self)
                    && level.time - lastCampaignSuppressionFallbackLogTime >= 1000)
                {
                    lastCampaignSuppressionFallbackLogTime = level.time;
                    Com_Printf(CON_CHANNEL_AI,
                        "IW3 campaign actor route recovered after suppression cut: actor=%d "
                        "retainedPlanes=%d goal=[%.1f %.1f %.1f].\n",
                        self->ent->s.number, iPlaneCount,
                        vGoalPos[0], vGoalPos[1], vGoalPos[2]);
                }
            }
        }
    }
    const bool finalFoundPath = Actor_HasPath(self);
    if (!finalFoundPath && self->badPlaceAwareness != 0.0
        && Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname")))
    {
        // Authored campaign actors occasionally have no route because active
        // bad places disconnect the remaining navigation graph. Retain the
        // ordinary bad-place-aware search above; only after it fails, retry
        // using the same collision-tested movement with bad-place link costs
        // ignored. This avoids repeatedly exhausting every equivalent goal
        // endpoint while a temporary bad-place barrier covers the only graph
        // connection. Physical collision, damage and mission triggers remain
        // authoritative.
        Sentient_InvalidateNearestNode(self->sentient);
        pathnode_t *retryStart = Sentient_NearestNode(self->sentient);
        if (retryStart)
        {
            Path_Begin(&self->Path);
            Path_FindPathFrom(&self->Path, self->sentient->eTeam, retryStart,
                self->ent->r.currentOrigin, vGoalPos, bAllowNegotiationLinks, 1);
            if (Actor_HasPath(self))
            {
                static int lastCampaignBadPlaceFallbackLogTime = -10000;
                if (level.time - lastCampaignBadPlaceFallbackLogTime >= 1000)
                {
                    lastCampaignBadPlaceFallbackLogTime = level.time;
                    Com_Printf(CON_CHANNEL_AI,
                        "IW3 campaign actor route recovered after bad-place cut: actor=%d "
                        "goal=[%.1f %.1f %.1f].\n",
                        self->ent->s.number, vGoalPos[0], vGoalPos[1], vGoalPos[2]);
                }
            }
        }
    }
    const bool recoveredFoundPath = Actor_HasPath(self);
    if (!recoveredFoundPath)
    {
        const dvar_s *pathDiagnostics = Dvar_FindVar("iw3_campaignPathDiagnostics");
        if (pathDiagnostics && pathDiagnostics->current.enabled)
        {
            char message[1024];
            Com_sprintf(message, sizeof(message),
                "IW3 campaign actor path failed after search: time %d actor %d startNode %d at [%.1f %.1f %.1f], goal [%.1f %.1f %.1f], suppressionPlanes %d, suppressionStart %d duration %d ignoreSuppression %d, pathLen %d, pathFlags 0x%x.\n",
                level.time, self->ent->s.number, Path_ConvertNodeToIndex(pNearestNode),
                self->ent->r.currentOrigin[0], self->ent->r.currentOrigin[1], self->ent->r.currentOrigin[2],
                vGoalPos[0], vGoalPos[1], vGoalPos[2], iPlaneCount,
                self->suppressionStartTime, self->suppressionDuration, self->ignoreSuppression,
                self->Path.wPathLen, self->Path.flags);
            IW3Campaign_WritePathDiagnostic(message);

            const IW3SuppressionLine *lines = T4Actor_GetScriptExtension(self)->suppressionLines;
            for (int i = 0; i < 4; ++i)
            {
                const IW3SuppressionLine &line = lines[i];
                if (!line.time)
                    continue;
                const int suppressor = line.suppressor && line.suppressor->ent
                    ? line.suppressor->ent->s.number : -1;
                Com_sprintf(message, sizeof(message),
                    "IW3 campaign actor suppression line: actor %d slot %d age %d suppressor %d movementOnly %d plane [%.4f %.4f %.4f].\n",
                    self->ent->s.number, i, level.time - line.time, suppressor, line.movementOnly,
                    line.clipPlane[0], line.clipPlane[1], line.clipPlane[2]);
                IW3Campaign_WritePathDiagnostic(message);
            }
        }
    }
    return recoveredFoundPath;
}

void __fastcall Actor_RecalcPath(actor_s *self)
{
    bool bAllowNegotiationLinks; // [esp+8h] [ebp-8h]
    pathnode_t *pNearestNode; // [esp+Ch] [ebp-4h]

    if ( !self && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp", 4413, 0, "%s", "self") )
        __debugbreak();
    if ( Actor_HasPath(self) )
    {
        bAllowNegotiationLinks = Path_AllowsObstacleNegotiation(&self->Path);
        Actor_ClearPath(self);
        self->Path.flags |= 0x80u;
        Sentient_InvalidateNearestNode(self->sentient);
        pNearestNode = Sentient_NearestNode(self->sentient);
        if ( pNearestNode )
        {
            if ( self->badPlaceAwareness == 0.0 )
                Path_FindPathFrom(
                    &self->Path,
                    self->sentient->eTeam,
                    pNearestNode,
                    self->ent->r.currentOrigin,
                    self->Path.vFinalGoal,
                    bAllowNegotiationLinks,
                    1);
            else
                Path_FindPathFrom(
                    &self->Path,
                    self->sentient->eTeam,
                    pNearestNode,
                    self->ent->r.currentOrigin,
                    self->Path.vFinalGoal,
                    bAllowNegotiationLinks,
                    0);
            self->Path.flags |= 0x80u;
        }
    }
}

bool __fastcall Actor_FindPathToNode(actor_s *self, pathnode_t *pGoalNode, int bSuppressable)
{
    return Actor_FindPathToNode(self, pGoalNode, bSuppressable, 0);
}

bool __fastcall Actor_FindPathToNode(actor_s *self, pathnode_t *pGoalNode, int bSuppressable, int bIgnoreBadplaces)
{
    float dist[4]; // [esp+20h] [ebp-340h] BYREF
    pathsort_t nodes[64]; // [esp+30h] [ebp-330h] BYREF
    pathnode_t *pNearestNode; // [esp+334h] [ebp-2Ch]
    int iPlaneCount; // [esp+338h] [ebp-28h]
    int nodeCount; // [esp+33Ch] [ebp-24h] BYREF
    float vNormal[4][2]; // [esp+340h] [ebp-20h] BYREF

    if ( !self && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp", 4450, 0, "%s", "self") )
        __debugbreak();
    if ( !pGoalNode
        && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp", 4451, 0, "%s", "pGoalNode") )
    {
        __debugbreak();
    }
    if ( Actor_HasPath(self) )
    {
        if ( !Path_NeedsReevaluation(&self->Path) && Actor_PointAt(self->Path.vFinalGoal, pGoalNode->constant.vOrigin) )
            return 1;
        Actor_ClearPath(self);
    }
    else if ( Actor_PointAt(self->ent->r.currentOrigin, pGoalNode->constant.vOrigin) )
    {
        return 1;
    }
    Sentient_InvalidateNearestNode(self->sentient);
    iPlaneCount = bSuppressable ? Actor_GetCampaignSuppressionPlanes(self, vNormal, dist) : 0;
    pNearestNode = iPlaneCount
        ? Sentient_NearestNodeSuppressed(self->sentient, vNormal, dist, iPlaneCount)
        : Sentient_NearestNode(self->sentient);
    if ( !pNearestNode )
        return 0;
    if ( (pGoalNode->constant.spawnflags & 1) != 0 )
    {
        pGoalNode = Path_NearestNode(
                                    pGoalNode->constant.vOrigin,
                                    nodes,
                                    -2,
                                    192.0,
                                    &nodeCount,
                                    64,
                                    NEAREST_NODE_DO_HEIGHT_CHECK);
        if ( !pGoalNode )
            return 0;
    }
    if ( iPlaneCount )
    {
        if ( self->badPlaceAwareness == 0.0 )
            Path_FindPathFromToNotCrossPlanes(
                &self->Path,
                self->sentient->eTeam,
                pNearestNode,
                self->ent->r.currentOrigin,
                pGoalNode,
                pGoalNode->constant.vOrigin,
                vNormal,
                dist,
                iPlaneCount,
                1,
                1);
        else
            Path_FindPathFromToNotCrossPlanes(
                &self->Path,
                self->sentient->eTeam,
                pNearestNode,
                self->ent->r.currentOrigin,
                pGoalNode,
                pGoalNode->constant.vOrigin,
                vNormal,
                dist,
                iPlaneCount,
                1,
                0);
    }
    else if ( self->badPlaceAwareness == 0.0 )
    {
        Path_FindPathFromTo(
            &self->Path,
            self->sentient->eTeam,
            pNearestNode,
            self->ent->r.currentOrigin,
            pGoalNode,
            pGoalNode->constant.vOrigin,
            1,
            1);
    }
    else
    {
        Path_FindPathFromTo(
            &self->Path,
            self->sentient->eTeam,
            pNearestNode,
            self->ent->r.currentOrigin,
            pGoalNode,
            pGoalNode->constant.vOrigin,
            1,
            0);
    }
    return Actor_HasPath(self);
}

bool __fastcall Actor_FindPathToSentient(actor_s *self, sentient_s *pGoalEnt, int bSuppressable)
{
    float distances[4];
    float normals[4][2];
    float vGoalPos[3]; // [esp+Ch] [ebp-14h] BYREF
    pathnode_t *pNearestNode; // [esp+18h] [ebp-8h]
    pathnode_t *pGoalNode; // [esp+1Ch] [ebp-4h]

    if ( !self && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp", 4516, 0, "%s", "self") )
        __debugbreak();
    if ( !pGoalEnt
        && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp", 4517, 0, "%s", "pGoalEnt") )
    {
        __debugbreak();
    }
    Sentient_GetOrigin(pGoalEnt, vGoalPos);
    if ( Actor_HasPath(self) )
    {
        if ( !Path_NeedsReevaluation(&self->Path) && Actor_PointAt(self->Path.vFinalGoal, vGoalPos) )
            return 1;
        Actor_ClearPath(self);
    }
    Sentient_InvalidateNearestNode(self->sentient);
    const int planeCount = bSuppressable ? Actor_GetCampaignSuppressionPlanes(self, normals, distances) : 0;
    pNearestNode = planeCount
        ? Sentient_NearestNodeSuppressed(self->sentient, normals, distances, planeCount)
        : Sentient_NearestNode(self->sentient);
    if ( !pNearestNode )
        return 0;
    pGoalNode = planeCount
        ? Sentient_NearestNodeSuppressed(pGoalEnt, normals, distances, planeCount)
        : Sentient_NearestNode(pGoalEnt);
    if ( !pGoalNode )
        return 0;
    if (planeCount)
        Path_FindPathFromToNotCrossPlanes(&self->Path, self->sentient->eTeam, pNearestNode,
            self->ent->r.currentOrigin, pGoalNode, vGoalPos, normals, distances,
            planeCount, 1, self->badPlaceAwareness != 0.0);
    else if ( self->badPlaceAwareness == 0.0 )
        Path_FindPathFromTo(
            &self->Path,
            self->sentient->eTeam,
            pNearestNode,
            self->ent->r.currentOrigin,
            pGoalNode,
            vGoalPos,
            1,
            1);
    else
        Path_FindPathFromTo(
            &self->Path,
            self->sentient->eTeam,
            pNearestNode,
            self->ent->r.currentOrigin,
            pGoalNode,
            vGoalPos,
            1,
            0);
    return Actor_HasPath(self);
}

void __fastcall Actor_FindPathInGoalWithLOS(
                actor_s *self,
                const float *vGoalPos,
                float fWithinDistSqrd,
                bool ignoreSuppression)
{
    if ( !self && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp", 4583, 0, "%s", "self") )
        __debugbreak();
    if ( !vGoalPos
        && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp", 4584, 0, "%s", "vGoalPos") )
    {
        __debugbreak();
    }
    Actor_ClearPath(self);
    Path_FindPathInCylinderWithLOS(
        &self->Path,
        self->sentient->eTeam,
        self->ent->r.currentOrigin,
        vGoalPos,
        &self->codeGoal,
        fWithinDistSqrd,
        1);
}

void __cdecl Actor_BadPlacesChanged()
{
    actor_s *actor; // [esp+0h] [ebp-4h]

    for ( actor = Actor_FirstActor(-1); actor; actor = Actor_NextActor(actor, -1) )
    {
        if ( Actor_HasPath(actor) )
            Path_TrimToBadPlaceLink(&actor->Path, actor->sentient->eTeam);
    }
}

bool __fastcall Actor_HasPath(actor_s *self)
{
    if ( !self && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp", 4683, 0, "%s", "self") )
        __debugbreak();
    return Path_Exists(&self->Path);
}

void __fastcall Actor_InitPath(actor_s *self)
{
    Path_Begin(&self->Path);
    self->iTeamMoveDodgeTime = 0;
}

void __fastcall Actor_ClearPath(actor_s *self)
{
    if ( !self && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp", 4709, 0, "%s", "self") )
        __debugbreak();
    if ( self->Path.wPathLen )
    {
        Path_AddTrimmedAmount(&self->Path, self->ent->r.currentOrigin);
        Path_Clear(&self->Path);
        self->iTeamMoveDodgeTime = 0;
    }
}

void __fastcall Actor_GetAnimDeltas(actor_s *self, float *rotation, float *translation)
{
    DObj_s *obj; // [esp+20h] [ebp-4h]

    if ( !self && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp", 4729, 0, "%s", "self") )
        __debugbreak();
    if ( !rotation
        && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp", 4730, 0, "%s", "rotation") )
    {
        __debugbreak();
    }
    if ( !translation
        && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp", 4731, 0, "%s", "translation") )
    {
        __debugbreak();
    }
    obj = Com_GetServerDObj(self->ent->s.number);
    if ( !obj && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp", 4734, 0, "%s", "obj") )
        __debugbreak();
    if ( DObjGetTree(obj) )
    {
        XAnimCalcDelta(obj, 0, rotation, translation, self->bUseGoalWeight);
        if (DB_IsT4CoopSession() && self->species == AI_SPECIES_ZOMBIE)
        {
            const unsigned int actorIndex = G_GetActorIndex(self);
            if (actorIndex < MAX_ACTORS && !s_t4ZombieRootDeltaLogged[actorIndex]
                && Vec3LengthSq(translation) > 0.000001f)
            {
                const char *animScriptName = self->pAnimScriptFunc
                    ? SL_ConvertToString(self->pAnimScriptFunc->name, SCRIPTINSTANCE_SERVER)
                    : "<none>";
                if ((Dvar_GetInt("developer") != 0))
                    Com_Printf(18,
                    "T4 zombie XAnim root delta: entity %d actor %u animscript '%s' mode %d delta [%.3f %.3f %.3f].\n",
                    self->ent->s.number, actorIndex,
                    animScriptName,
                    self->eAnimMode, translation[0], translation[1], translation[2]);
                if ((Dvar_GetInt("developer") != 0) && actorIndex < MAX_ACTORS
                    && !s_t4ZombieAnimTreeDumped[actorIndex] && level.time >= 5000)
                {
                    char animBuffer[2052]{};
                    char header[96]{};
                    Com_sprintf(header, sizeof(header), "T4 zombie animation state entity %d:\n", self->ent->s.number);
                    DObjDisplayAnimToBuffer(obj, header, animBuffer, sizeof(animBuffer));
                    Com_Printf(18, "%s", animBuffer);
                    s_t4ZombieAnimTreeDumped[actorIndex] = true;
                }
                s_t4ZombieRootDeltaLogged[actorIndex] = true;
            }
        }
        if ( ai_debugAnimDeltas->current.integer == self->ent->s.number )
            Com_Printf(18, "%i deltas = %g %g %g\n", level.time, *translation, translation[1], translation[2]);
    }
    else
    {
        *translation = 0.0f;
        translation[1] = 0.0f;
        translation[2] = 0.0f;
    }
}

void __fastcall Actor_UpdateAnglesAndDelta(actor_s *self)
{
    bool IsDodgeEntity; // eax
    const char *v2; // eax
    float translation[3]; // [esp+30h] [ebp-20h] BYREF
    float yawChange; // [esp+3Ch] [ebp-14h]
    float dist; // [esp+40h] [ebp-10h]
    float rotation[2]; // [esp+44h] [ebp-Ch] BYREF
    gentity_s *ent; // [esp+4Ch] [ebp-4h]

    iassert(self);
    ent = self->ent;
    iassert(ent);

    if ( self->eAnimMode != AI_ANIM_MOVE_CODE && self->Path.iPathEndTime && self->Path.iPathEndTime - level.time <= 0 )
    {
        Actor_ClearPath(self);
        self->Path.iPathEndTime = 0;
    }
    switch ( self->eAnimMode )
    {
        case AI_ANIM_MOVE_CODE:
            if ( self->moveMode && Actor_HasPath(self) && !self->pCloseEnt.isDefined() )
            {
                Actor_GetAnimDeltas(self, rotation, translation);
                if (DB_IsT4CoopSession() && self->species == AI_SPECIES_ZOMBIE
                    && ent->s.number < MAX_GENTITIES)
                {
                    T4WalkMeasurement &sample = s_t4WalkMeasurements[ent->s.number];
                    if (sample.samples < 20)
                    {
                        sample.time = level.time;
                        Vec3Copy(translation, sample.root);
                    }
                }
                iassert(Actor_HasPath(self));
                self->Physics.ePhysicsType = AIPHYS_NORMAL_ABSOLUTE;
                dist = Vec2Length(translation);
                Path_UpdateMovementDelta(self, dist);
                Actor_PathEndActions(self);
                yawChange = 0.0f;
                if ( ai_showPaths->current.integer )
                    Path_DebugDraw(&self->Path, ent->r.currentOrigin, 1, -1);
            }
            else
            {
                if ( Actor_HasPath(self) )
                {
                    IsDodgeEntity = Actor_IsDodgeEntity(self, self->Physics.iHitEntnum);
                    Path_UpdateLookahead(&self->Path, ent->r.currentOrigin, IsDodgeEntity, 0, 1, 1);
                    Actor_AddStationaryMoveHistory(self);
                }
                self->Physics.ePhysicsType = AIPHYS_NORMAL_ABSOLUTE;
                self->Physics.vWishDelta[0] = 0.0f;
                self->Physics.vWishDelta[1] = 0.0f;
                self->Physics.vWishDelta[2] = 0.0f;
                yawChange = 0.0f;
                if ( ai_showPaths->current.integer == 2 )
                    Path_DebugDraw(&self->Path, ent->r.currentOrigin, 1, -1);
            }
            goto LABEL_36;
        case AI_ANIM_USE_POS_DELTAS:
            Actor_GetAnimDeltas(self, rotation, translation);
            self->Physics.ePhysicsType = AIPHYS_NORMAL_RELATIVE;
            self->Physics.vWishDelta[0] = translation[0];
            self->Physics.vWishDelta[1] = translation[1];
            self->Physics.vWishDelta[2] = 0.0f;
            yawChange = 0.0f;
            goto LABEL_36;
        case AI_ANIM_USE_ANGLE_DELTAS:
            Actor_GetAnimDeltas(self, rotation, translation);
            self->Physics.ePhysicsType = AIPHYS_NORMAL_ABSOLUTE;
            self->Physics.vWishDelta[0] = 0.0f;
            self->Physics.vWishDelta[1] = 0.0f;
            self->Physics.vWishDelta[2] = 0.0f;
            yawChange = RotationToYaw(rotation);
            goto LABEL_36;
        case AI_ANIM_USE_BOTH_DELTAS:
            Actor_GetAnimDeltas(self, rotation, translation);
            self->Physics.ePhysicsType = AIPHYS_NORMAL_RELATIVE;
            self->Physics.vWishDelta[0] = translation[0];
            self->Physics.vWishDelta[1] = translation[1];
            self->Physics.vWishDelta[2] = 0.0f;
            yawChange = RotationToYaw(rotation);
            goto LABEL_36;
        case AI_ANIM_USE_BOTH_DELTAS_NOCLIP:
            Actor_GetAnimDeltas(self, rotation, self->Physics.vWishDelta);
            self->Physics.ePhysicsType = AIPHYS_NOCLIP;
            yawChange = RotationToYaw(rotation);
            goto LABEL_36;
        case AI_ANIM_USE_BOTH_DELTAS_NOGRAVITY:
            Actor_GetAnimDeltas(self, rotation, self->Physics.vWishDelta);
            self->Physics.ePhysicsType = AIPHYS_NOGRAVITY;
            yawChange = RotationToYaw(rotation);
            goto LABEL_36;
        case AI_ANIM_USE_BOTH_DELTAS_ZONLY_PHYSICS:
            Actor_GetAnimDeltas(self, rotation, translation);
            self->Physics.ePhysicsType = AIPHYS_ZONLY_PHYSICS_RELATIVE;
            self->Physics.vWishDelta[0] = translation[0];
            self->Physics.vWishDelta[1] = translation[1];
            self->Physics.vWishDelta[2] = 0.0f;
            yawChange = RotationToYaw(rotation);
            goto LABEL_36;
        case AI_ANIM_POINT_RELATIVE:
            self->Physics.ePhysicsType = AIPHYS_ZONLY_PHYSICS_RELATIVE;
            Actor_SetDesiredAngles(&self->CodeOrient, self->ent->r.currentAngles[0], self->ent->r.currentAngles[1]);
            self->Physics.vVelocity[0] = 0.0f;
            self->Physics.vVelocity[1] = 0.0f;
            self->Physics.vVelocity[2] = 0.0f;
            self->Physics.vWishDelta[0] = 0.0f;
            self->Physics.vWishDelta[1] = 0.0f;
            self->Physics.vWishDelta[2] = 0.0f;
            return;
        default:
            v2 = va("bad eAnimMode value: %d", self->eAnimMode);
            if ( !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp", 5041, 0, v2) )
                __debugbreak();
            yawChange = 0.0f;
LABEL_36:
            if ( ai_debugAnimDeltas->current.integer == ent->s.number )
                Com_Printf(18, "%i yawChange = %g\n", level.time, yawChange);
            if ( yawChange != 0.0 )
                Actor_ChangeAngles(self, 0.0, yawChange);
            Actor_DecideOrientation(self);
            Actor_UpdateBodyAngle(self);
            Actor_UpdateLookAngles(self);
            return;
    }
}

void __fastcall Actor_PathEndActions(actor_s *self)
{
    float v1; // [esp+8h] [ebp-50h]
    float v3; // [esp+30h] [ebp-28h]
    float fInvTimeSteps; // [esp+34h] [ebp-24h]
    float fDeltaScale; // [esp+3Ch] [ebp-1Ch]
    float vGoalDelta; // [esp+48h] [ebp-10h]
    float vGoalDelta_4; // [esp+4Ch] [ebp-Ch]
    float vGoalDelta_8; // [esp+50h] [ebp-8h]
    float distSqrd; // [esp+54h] [ebp-4h]
    float distSqrda; // [esp+54h] [ebp-4h]

    if ( !self && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp", 4822, 0, "%s", "self") )
        __debugbreak();
    if ( !Actor_HasPath(self)
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp",
                    4823,
                    0,
                    "%s",
                    "Actor_HasPath( self )") )
    {
        __debugbreak();
    }
    if ( self->Path.pathEndAnimDistSq > 0.0 )
    {
        v3 = self->ent->r.currentOrigin[1] - self->Path.vFinalGoal[1];
        distSqrd = (float)((float)(self->ent->r.currentOrigin[0] - self->Path.vFinalGoal[0])
                                         * (float)(self->ent->r.currentOrigin[0] - self->Path.vFinalGoal[0]))
                         + (float)(v3 * v3);
        if ( self->Path.pathEndAnimNotified && distSqrd > self->Path.pathEndAnimDistSq )
        {
            Scr_Notify(self->ent, ActorRuntime_NotifyString("run"), 0);
            self->Path.pathEndAnimNotified = 0;
        }
        else if ( !self->Path.pathEndAnimNotified
                     && self->Path.pathEndAnimDistSq > distSqrd
                     && Path_CompleteLookahead(&self->Path)
                     && !Actor_IsMovingToMeleeAttack(self) )
        {
            Scr_AddFloat(sqrtf(distSqrd), SCRIPTINSTANCE_SERVER);
            Scr_Notify(self->ent, ActorRuntime_NotifyString("stop_soon"), 1u);
            self->Path.pathEndAnimNotified = 1;
        }
    }
    if ( !Actor_SkipPathEndActions(self) && self->Path.pathEndAnimDistSq <= 0.0 )
    {
        vGoalDelta = self->Path.pts[self->Path.wNegotiationStartNode].vOrigPoint[0] - self->ent->r.currentOrigin[0];
        vGoalDelta_4 = self->Path.pts[self->Path.wNegotiationStartNode].vOrigPoint[1] - self->ent->r.currentOrigin[1];
        vGoalDelta_8 = self->Path.pts[self->Path.wNegotiationStartNode].vOrigPoint[2] - self->ent->r.currentOrigin[2];
        if ( self->Path.iPathEndTime )
            goto LABEL_23;
        distSqrda = (float)(vGoalDelta * vGoalDelta) + (float)(vGoalDelta_4 * vGoalDelta_4);
        if ( (distSqrda == 0.0 || Path_CompleteLookahead(&self->Path))
            && distSqrda <= (float)((float)((float)(self->Physics.vVelocity[0] * self->Physics.vVelocity[0])
                                                                        + (float)(self->Physics.vVelocity[1] * self->Physics.vVelocity[1]))
                                                        * 0.0625) )
        {
            self->Path.iPathEndTime = level.time + 500;
LABEL_23:
            if ( self->Path.iPathEndTime - level.time > 0 )
            {
                if ( self->Physics.bHasGroundPlane )
                    v1 = 1.0 / self->Physics.groundplaneSlope;
                else
                    v1 = 1.0f;
                fInvTimeSteps = 50.0 / (float)(self->Path.iPathEndTime - level.time);
                fDeltaScale = (float)((float)(2.0 - fInvTimeSteps) * fInvTimeSteps) * v1;
                self->Physics.vWishDelta[0] = fDeltaScale * vGoalDelta;
                self->Physics.vWishDelta[1] = fDeltaScale * vGoalDelta_4;
                self->Physics.vWishDelta[2] = fDeltaScale * vGoalDelta_8;
            }
            else
            {
                Actor_ClearPath(self);
                self->Path.iPathEndTime = 0;
                self->Physics.vWishDelta[0] = vGoalDelta;
                self->Physics.vWishDelta[1] = vGoalDelta_4;
                self->Physics.vWishDelta[2] = vGoalDelta_8;
            }
        }
    }
}

bool __fastcall Actor_IsMovingToMeleeAttack(actor_s *self)
{
    return self->meleeAttackDist != 0.0 && self->useEnemyGoal && self->useMeleeAttackSpot;
}

bool __fastcall Actor_SkipPathEndActions(actor_s *self)
{
    float vGoalDelta; // [esp+18h] [ebp-Ch]
    float vGoalDelta_4; // [esp+1Ch] [ebp-8h]
    float vGoalDelta_8; // [esp+20h] [ebp-4h]

    if ( !self && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp", 4768, 0, "%s", "self") )
        __debugbreak();
    if (DB_IsT4CoopSession() && self->species == AI_SPECIES_ZOMBIE && self->ent
        && self->ent->s.number < MAX_GENTITIES && self->Path.wPathLen > 0
        && self->Path.wNegotiationStartNode > 0)
    {
        static int lastNegotiationGateTrace[MAX_GENTITIES]{};
        const unsigned int entnum = self->ent->s.number;
        if (level.time - lastNegotiationGateTrace[entnum] >= 1000)
        {
            lastNegotiationGateTrace[entnum] = level.time;
            float toNode[3]{};
            if (self->Path.wNegotiationStartNode < self->Path.wPathLen)
            {
                for (int axis = 0; axis < 3; ++axis)
                    toNode[axis] = self->Path.pts[self->Path.wNegotiationStartNode].vOrigPoint[axis]
                        - self->ent->r.currentOrigin[axis];
            }
            const bool pathIndicesValid = self->Path.lookaheadNextNode >= 0
                && self->Path.lookaheadNextNode < self->Path.wPathLen
                && self->Path.wNegotiationStartNode <= self->Path.lookaheadNextNode;
            const int simulatedState = self->simulatedStateLevel >= 0
                && self->simulatedStateLevel < 6
                ? self->eSimulatedState[self->simulatedStateLevel] : AIS_INVALID;
            if ((Dvar_GetInt("developer") != 0))
                Com_Printf(CON_CHANNEL_SERVER,
                "T4 zombie negotiation gate: entity %u path %u neg %d lookahead %d indicesValid %d attempted %d complete %d obstacle %d flags 0x%x state %d level %d sim %d grounded %d groundEnt %u vel [%.1f %.1f %.1f] toNode [%.1f %.1f %.1f].\n",
                entnum, self->Path.wPathLen, self->Path.wNegotiationStartNode,
                self->Path.lookaheadNextNode, pathIndicesValid,
                pathIndicesValid && Path_AttemptedCompleteLookahead(&self->Path),
                pathIndicesValid && Path_CompleteLookahead(&self->Path),
                self->Path.wNegotiationStartNode > 0,
                self->Path.flags, self->eState[self->stateLevel], self->stateLevel,
                simulatedState, self->Physics.bHasGroundPlane,
                self->Physics.groundEntNum, self->Physics.vVelocity[0], self->Physics.vVelocity[1],
                self->Physics.vVelocity[2], toNode[0], toNode[1], toNode[2]);
        }
    }
    if ( self->Path.iPathEndTime )
        return 0;
    if ( !self->Physics.bHasGroundPlane && self->Physics.groundEntNum == Com_CurrentEntityNoneNumber() )
        return 1;
    if ( !Path_AttemptedCompleteLookahead(&self->Path) )
        return 1;
    if ( Path_UsesObstacleNegotiation(&self->Path) )
    {
        vGoalDelta = self->Path.pts[self->Path.wNegotiationStartNode].vOrigPoint[0] - self->ent->r.currentOrigin[0];
        vGoalDelta_4 = self->Path.pts[self->Path.wNegotiationStartNode].vOrigPoint[1] - self->ent->r.currentOrigin[1];
        vGoalDelta_8 = self->Path.pts[self->Path.wNegotiationStartNode].vOrigPoint[2] - self->ent->r.currentOrigin[2];
        if ( (float)((float)((float)((float)((float)(self->Physics.vVelocity[0] * self->Physics.vVelocity[0])
                                                                             + (float)(self->Physics.vVelocity[1] * self->Physics.vVelocity[1]))
                                                             + (float)(self->Physics.vVelocity[2] * self->Physics.vVelocity[2]))
                                             * 0.0049999999)
                             + 0.000001) >= (float)((float)(vGoalDelta * vGoalDelta) + (float)(vGoalDelta_4 * vGoalDelta_4)) )
        {
            const bool pushedNegotiation = Actor_PushState(self, AIS_NEGOTIATION);
            if (pushedNegotiation)
            {
                Path_GetObstacleNegotiationScript(&self->Path, &self->AnimScriptSpecific);
                self->Physics.vWishDelta[0] = vGoalDelta;
                self->Physics.vWishDelta[1] = vGoalDelta_4;
                self->Physics.vWishDelta[2] = vGoalDelta_8;
            }
            else if (DB_IsT4CoopSession() && self->species == AI_SPECIES_ZOMBIE
                && self->ent && self->ent->s.number < MAX_GENTITIES)
            {
                static int lastNegotiationPushFailure[MAX_GENTITIES]{};
                const unsigned int entnum = self->ent->s.number;
                if (level.time - lastNegotiationPushFailure[entnum] >= 1000)
                {
                    lastNegotiationPushFailure[entnum] = level.time;
                    if ((Dvar_GetInt("developer") != 0))
                        Com_Printf(CON_CHANNEL_SERVER,
                        "T4 zombie negotiation push rejected: entity %u path %u neg %d state %d level %d sim %d delta [%.1f %.1f %.1f] velocity [%.1f %.1f %.1f].\n",
                        entnum, self->Path.wPathLen, self->Path.wNegotiationStartNode,
                        self->eState[self->stateLevel], self->stateLevel,
                        self->eSimulatedState[self->simulatedStateLevel],
                        vGoalDelta, vGoalDelta_4, vGoalDelta_8,
                        self->Physics.vVelocity[0], self->Physics.vVelocity[1], self->Physics.vVelocity[2]);
                }
            }
        }
        return 1;
    }
    else
    {
        return self->Path.pathEndAnimNotified
                || self->arrivalInfo.animscriptOverrideRunTo
                || Actor_IsMovingToMeleeAttack(self);
    }
}

void __fastcall Actor_UpdateOriginAndAngles(actor_s *self)
{
    gentity_s *ent; // [esp+Ch] [ebp-4h]

    if ( !self && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp", 5087, 0, "%s", "self") )
        __debugbreak();
    ent = self->ent;
    if ( !self->ent && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp", 5089, 0, "%s", "ent") )
        __debugbreak();
    if ( self->eAnimMode != AI_ANIM_NOPHYSICS )
    {
        if ( ent->tagInfo )
        {
            G_SetFixedLink(ent, 1);
            Actor_ClearPath(self);
            Actor_UpdateAnglesAndDelta(self);
            self->Physics.vVelocity[0] = 0.0f;
            self->Physics.vVelocity[1] = 0.0f;
            self->Physics.vVelocity[2] = 0.0f;
            self->Physics.vWishDelta[0] = 0.0f;
            self->Physics.vWishDelta[1] = 0.0f;
            self->Physics.vWishDelta[2] = 0.0f;
            G_CalcTagAxis(ent, 1);
        }
        else
        {
            Actor_UpdateAnglesAndDelta(self);
            Actor_DoMove(self);
            // KisakCOD MP has no T4 server-glass prediction system. Actor_DoMove
            // still performs the authoritative capsule/world collision step.
            if ( level.gentities[self->Physics.iHitEntnum].sentient )
            {
                if ( !self->noDodgeMove )
                    Actor_TeamMoveBlocked(self);
            }
        }
    }
}

void __fastcall Actor_PredictOriginAndAngles(actor_s *self)
{
    gentity_s *ent; // [esp+8h] [ebp-4h]

    if ( !self && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp", 5129, 0, "%s", "self") )
        __debugbreak();
    ent = self->ent;
    if ( !self->ent && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp", 5131, 0, "%s", "ent") )
        __debugbreak();
    if ( ent->tagInfo
        && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp", 5133, 0, "%s", "!ent->tagInfo") )
    {
        __debugbreak();
    }
    if ( self->eAnimMode == AI_ANIM_MOVE_CODE
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp",
                    5134,
                    0,
                    "%s",
                    "self->eAnimMode != AI_ANIM_MOVE_CODE") )
    {
        __debugbreak();
    }
    Actor_UpdateAnglesAndDelta(self);
    Actor_DoMove(self);
    SV_DObjInitServerTime(ent, 0.05f);
}

void __fastcall Actor_PredictAnim(actor_s *self)
{
    VariableUnion v1; // eax
    gentity_s *ent; // [esp+4h] [ebp-4h]

    if ( !self && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp", 5150, 0, "%s", "self") )
        __debugbreak();
    ent = self->ent;
    if ( !self->ent && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp", 5152, 0, "%s", "ent") )
        __debugbreak();
    v1.intValue = Scr_GetInt(0, SCRIPTINSTANCE_SERVER);
    G_DObjUpdateServerTime(ent, v1.intValue);
    Scr_AddInt(1);
}

bool __fastcall Actor_AtClaimNode(actor_s *self)
{
    const pathnode_t *node; // [esp+4h] [ebp-4h]

    node = self->sentient->pClaimedNode;
    return node && Actor_PointNearNode(self->ent->r.currentOrigin, node);
}

bool __fastcall Actor_NearClaimNode(actor_s *self, float dist)
{
    pathnode_t *node; // [esp+8h] [ebp-4h]

    node = self->sentient->pClaimedNode;
    return node && Actor_PointNearPoint(self->ent->r.currentOrigin, node->constant.vOrigin, dist);
}

void __fastcall Actor_CheckCollisions(actor_s *self)
{
    bool v1; // [esp+0h] [ebp-24h]
    float *currentOrigin; // [esp+8h] [ebp-1Ch]
    float vOrgSelf[3]; // [esp+Ch] [ebp-18h] BYREF
    actor_s *other; // [esp+18h] [ebp-Ch]
    int i; // [esp+1Ch] [ebp-8h]
    int bDontDisturb; // [esp+20h] [ebp-4h]

    if ( !self && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp", 5193, 0, "%s", "self") )
        __debugbreak();
    if ( !self->sentient
        && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp", 5194, 0, "%s", "self->sentient") )
    {
        __debugbreak();
    }
    if ( !self->pCloseEnt.isDefined() )
    {
        currentOrigin = self->ent->r.currentOrigin;
        vOrgSelf[0] = *currentOrigin;
        vOrgSelf[1] = currentOrigin[1];
        vOrgSelf[2] = currentOrigin[2];
        v1 = self->pAnimScriptFunc == &g_animScriptTable[self->species]->grenade_cower || Actor_AtClaimNode(self);
        bDontDisturb = v1;
        for ( i = 0; i < MAX_ACTORS; ++i )
        {
            other = &level.actors[i];
            if ( other->inuse
                && other != self
                && (!bDontDisturb || level.gentities[other->Physics.iHitEntnum].sentient)
                && Actor_PointNear(other->sentient->ent->r.currentOrigin, vOrgSelf) )
            {
                self->pCloseEnt.setEnt(other->ent);
                return;
            }
        }
    }
}

void __fastcall Actor_UpdatePileUp(actor_s *self)
{
    actor_s *other; // [esp+4h] [ebp-8h]
    int iTeamMoveWaitTime; // [esp+8h] [ebp-4h]

    if ( self->eAnimMode == AI_ANIM_MOVE_CODE )
    {
        if ( self->pPileUpActor == self )
            return;
        other = self;
        while ( 1 )
        {
            other = other->pPileUpActor;
            if ( !other )
                break;
            if ( other->pPileUpActor == other )
            {
                if ( !other->pPileUpEnt
                    && !Assert_MyHandler(
                                "C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp",
                                5247,
                                0,
                                "%s",
                                "other->pPileUpEnt") )
                {
                    __debugbreak();
                }
                if ( other == self
                    && !Assert_MyHandler(
                                "C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp",
                                5248,
                                0,
                                "%s",
                                "other != self") )
                {
                    __debugbreak();
                }
                iTeamMoveWaitTime = other->iTeamMoveWaitTime;
                if ( level.time >= other->ent->nextthink )
                    iTeamMoveWaitTime += 50;
                if ( level.time < iTeamMoveWaitTime && self->ent != other->pPileUpEnt )
                {
                    self->pPileUpActor = other;
                    self->pPileUpEnt = other->pPileUpEnt;
                    return;
                }
                break;
            }
        }
    }
    Actor_ClearPileUp(self);
}

void __fastcall Actor_ClearPileUp(actor_s *self)
{
    self->pPileUpActor = 0;
    self->pPileUpEnt = 0;
}

void __fastcall Actor_ClipPathToGoal(actor_s *self)
{
    if ( !self && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp", 5278, 0, "%s", "self") )
        __debugbreak();
    if ( !self->sentient
        && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp", 5279, 0, "%s", "self->sentient") )
    {
        __debugbreak();
    }
    if ( !Path_ClipToGoal(&self->Path, &self->codeGoal) )
        Actor_ClearPath(self);
}

void __fastcall Actor_BeginTrimPath(actor_s *self)
{
    if ( !self && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp", 5291, 0, "%s", "self") )
        __debugbreak();
    Path_BeginTrim(&self->Path, &self->TrimInfo);
}

int __fastcall Actor_TrimPathToAttack(actor_s *self)
{
    gentity_s *targetEnt; // [esp+10h] [ebp-10h]
    float vEnemyPos[3]; // [esp+14h] [ebp-Ch] BYREF

    if ( !self && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp", 5305, 0, "%s", "self") )
        __debugbreak();
    if ( !self->sentient
        && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp", 5306, 0, "%s", "self->sentient") )
    {
        __debugbreak();
    }
    targetEnt = Actor_GetTargetEntity(self);
    if ( !targetEnt
        && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp", 5312, 0, "%s", "targetEnt") )
    {
        __debugbreak();
    }
    Actor_GetTargetLookPosition(self, vEnemyPos);
    return Path_TrimToSeePoint(
                     &self->Path,
                     &self->TrimInfo,
                     self,
                     self->fMaxSightDistSqrd,
                     targetEnt->s.number,
                     vEnemyPos);
}

void __fastcall Actor_ClearMoveHistory(actor_s *self)
{
    int i; // [esp+4h] [ebp-4h]

    for ( i = 0; i < 10; ++i )
    {
        self->moveHistory[i][0] = 0.0f;
        self->moveHistory[i][1] = 0.0f;
    }
    self->moveHistoryIndex = 0;
}

bool __fastcall Actor_MayReacquireMove(actor_s *self)
{
    return self->Path.wPathLen <= 0 || self->TrimInfo.iDelta;
}

void __fastcall Actor_GetMoveHistoryAverage(actor_s *self, float *vDir)
{
    int i; // [esp+8h] [ebp-4h]

    *vDir = 0.0f;
    vDir[1] = 0.0f;
    vDir[2] = 0.0f;
    for ( i = 0; i < 10; ++i )
    {
        *vDir = *vDir + self->moveHistory[i][0];
        vDir[1] = vDir[1] + self->moveHistory[i][1];
    }
}

void __fastcall Actor_UpdateMoveHistory(actor_s *self)
{
    int v1; // [esp+0h] [ebp-54h]
    int moveHistoryIndex; // [esp+4h] [ebp-50h]
    float perp_4; // [esp+34h] [ebp-20h]
    float nextWeight; // [esp+38h] [ebp-1Ch]
    int index2; // [esp+3Ch] [ebp-18h]
    int index; // [esp+40h] [ebp-14h]
    float weight; // [esp+44h] [ebp-10h]
    float weighta; // [esp+44h] [ebp-10h]
    int index3; // [esp+48h] [ebp-Ch]
    int i; // [esp+4Ch] [ebp-8h]
    int ia; // [esp+4Ch] [ebp-8h]

    index = self->moveHistoryIndex;
    if ( index )
        moveHistoryIndex = self->moveHistoryIndex;
    else
        moveHistoryIndex = 10;
    index2 = moveHistoryIndex - 1;
    if ( moveHistoryIndex == 1 )
        v1 = 10;
    else
        v1 = moveHistoryIndex - 1;
    index3 = v1 - 1;
    perp_4 = -self->moveHistory[index2][0];
    if ( (float)((float)((float)(self->moveHistory[index2][1] * *((float *)&self->pCloseEnt.infoIndex + 2 * v1))
                                         + (float)(perp_4 * self->moveHistory[v1 - 1][1]))
                         * (float)((float)(self->moveHistory[index2][1] * self->moveHistory[index][0])
                                         + (float)(perp_4 * self->moveHistory[index][1]))) <= 0.0
        && (float)((float)(self->moveHistory[index2][0] * self->moveHistory[index][0])
                         + (float)(self->moveHistory[index2][1] * self->moveHistory[index][1])) >= 0.0
        && (float)((float)(self->moveHistory[index2][0] * self->moveHistory[index3][0])
                         + (float)(self->moveHistory[index2][1] * self->moveHistory[index3][1])) >= 0.0 )
    {
        self->moveHistory[index3][0] = self->moveHistory[index][0];
        self->moveHistory[index3][1] = self->moveHistory[index][1];
    }
    nextWeight = 1.0f;
    for ( i = index + 1; i < 10; ++i )
    {
        weight = nextWeight;
        nextWeight = nextWeight + 1.0;
        self->moveHistory[i][0] = self->moveHistory[i][0] * (float)(weight / nextWeight);
        self->moveHistory[i][1] = self->moveHistory[i][1] * (float)(weight / nextWeight);
    }
    for ( ia = 0; ia < index; ++ia )
    {
        weighta = nextWeight;
        nextWeight = nextWeight + 1.0;
        self->moveHistory[ia][0] = self->moveHistory[ia][0] * (float)(weighta / nextWeight);
        self->moveHistory[ia][1] = self->moveHistory[ia][1] * (float)(weighta / nextWeight);
    }
    self->moveHistoryIndex = (index + 1) % 10;
}

void __fastcall Actor_UpdateNetworkLeanAmount(actor_s *self)
{
    self->ent->s.lerp.u.actor.leanAmount = self->leanAmount;
}

void __fastcall Path_UpdateLeanAmount(actor_s *self, float *vWishDir)
{
    if ( !self && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp", 5425, 0, "%s", "self") )
        __debugbreak();
    if ( !vWishDir
        && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp", 5426, 0, "%s", "vWishDir") )
    {
        __debugbreak();
    }
    if ( self->Path.wNegotiationStartNode == self->Path.wPathLen - 2 )
    {
        if ( Actor_PointNearPoint(
                     self->ent->r.currentOrigin,
                     self->Path.pts[self->Path.wNegotiationStartNode].vOrigPoint,
                     100.0) )
        {
            self->leanAmount = (float)((float)(1.0 - 0.5) * self->leanAmount) + (float)(1.0 * 0.5);
            self->prevMoveDir[0] = 0.0f;
            self->prevMoveDir[1] = 0.0f;
            self->leanAmount = 0.0f;
        }
        else
        {
            self->leanAmount = (float)(*vWishDir * self->prevMoveDir[0]) + (float)(vWishDir[1] * self->prevMoveDir[1]);
        }
    }
    else
    {
        self->leanAmount = (float)(*vWishDir * self->prevMoveDir[0]) + (float)(vWishDir[1] * self->prevMoveDir[1]);
    }
    Actor_UpdateNetworkLeanAmount(self);
}

double __fastcall Path_UpdateMomentum(actor_s *self, float *vWishDir, float fMoveDist)
{
    float value; // [esp+18h] [ebp-Ch]

    if ( !self && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp", 5466, 0, "%s", "self") )
        __debugbreak();
    if ( !vWishDir
        && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp", 5467, 0, "%s", "vWishDir") )
    {
        __debugbreak();
    }
    if ( fMoveDist > 15.0 )
    {
        Path_UpdateLeanAmount(self, vWishDir);
        fMoveDist = (float)((float)((float)((float)(self->leanAmount + 1.0) * 0.5) * 0.5) + 0.5) * fMoveDist;
        if ( self->leanAmount > 0.0
            && (float)((float)(*vWishDir * self->prevMoveDir[1]) - (float)(vWishDir[1] * self->prevMoveDir[0])) < 0.0 )
        {
            //LODWORD(self->leanAmount) ^= _mask__NegFloat_;
            self->leanAmount = -self->leanAmount;
            Actor_UpdateNetworkLeanAmount(self);
        }
        value = ai_pathMomentum->current.value;
        *vWishDir = (float)((float)(self->prevMoveDir[0] - *vWishDir) * value) + *vWishDir;
        vWishDir[1] = (float)((float)(self->prevMoveDir[1] - vWishDir[1]) * value) + vWishDir[1];
        Vec2Normalize(vWishDir);
    }
    self->prevMoveDir[0] = *vWishDir;
    self->prevMoveDir[1] = vWishDir[1];
    return fMoveDist;
}

void Path_UpdateMovementDelta(actor_s *self, float fMoveDist)
{
    // kcod4
    path_t *pPath; // r30
    int iHitEntnum; // r4
    long double lookAheadLen; // fp2
    double calculatedLen; // fp12
    int moveHistoryIndex; // r29
    float vWishDir[3];
    float vNewDir[3];
    float maxSideMove[2];
    float perp[3];
    float vEndPos[3];
    float dot[3];

    pPath = &self->Path;
    iassert(pPath->wPathLen > 0);

    vWishDir[0] = self->ent->r.currentOrigin[0];
    vWishDir[1] = self->ent->r.currentOrigin[1];
    vWishDir[2] = self->ent->r.currentOrigin[2];

    Path_UpdateLookahead(pPath, vWishDir, Actor_IsDodgeEntity(self, self->Physics.iHitEntnum), 0, 1, 1);

    perp[0] = pPath->lookaheadDir[0];
    perp[1] = pPath->lookaheadDir[1];
    perp[2] = pPath->lookaheadDir[2];
    moveHistoryIndex = self->moveHistoryIndex;
    float speed = g_actorAssumedSpeed[self->species];
    float t = ((fMoveDist * 20.0f) - (speed * 0.5f)) / (speed * 0.5f);

    float vLookDir[2];

    if (t > 0.0f)
    {
        if (t < 1.0f)
        {
            //forwardLookaheadDir2D = self_->Path.forwardLookaheadDir2D;
            vLookDir[0] = t * self->Path.forwardLookaheadDir2D[0];
            vLookDir[1] = t * self->Path.forwardLookaheadDir2D[1];
            t = 1.0 - t;
            vLookDir[0] = (float)(t * perp[0]) + vLookDir[0];
            vLookDir[1] = (float)(t * perp[1]) + vLookDir[1];
            Vec2Normalize(vLookDir);
        }
        else
        {
            //LODWORD(v16[0]) = self_->Path.forwardLookaheadDir2D;
            //*(_QWORD *)vLookDir = *(_QWORD *)self_->Path.forwardLookaheadDir2D;
            vLookDir[0] = self->Path.forwardLookaheadDir2D[0];
            vLookDir[1] = self->Path.forwardLookaheadDir2D[1];
        }
    }
    else
    {
        vLookDir[0] = perp[0];
        vLookDir[1] = perp[1];
    }
    if (self->sideMove != 0.0 && !Path_CompleteLookahead(pPath))
    {
        vNewDir[1] = perp[1];
        vNewDir[2] = (-perp[0]);
        vNewDir[0] = pPath->fLookaheadDist;
        maxSideMove[0] = vNewDir[0] * perp[0];
        maxSideMove[1] = vNewDir[0] * perp[1];
        vEndPos[2] = pPath->fLookaheadDist * 0.5f;
        vEndPos[1] = self->sideMove;
        vEndPos[0] = fabsf(vEndPos[1]);

        if (vEndPos[2] > vEndPos[0])
            vEndPos[2] = vEndPos[0];

        if (self->sideMove < 0.0)
            vEndPos[2] = -vEndPos[2];

        vNewDir[1] = vEndPos[2] * vNewDir[1];
        vNewDir[2] = vEndPos[2] * vNewDir[2];
        maxSideMove[0] = maxSideMove[0] + vNewDir[1];
        maxSideMove[1] = maxSideMove[1] + vNewDir[2];
        Vec2Normalize(maxSideMove);
        dot[0] = (60.0f * maxSideMove[0]) + vWishDir[0];
        dot[1] = (60.0f * maxSideMove[1]) + vWishDir[1];
        dot[2] = (60.0f * perp[2]) + vWishDir[2];
        if (Path_LookaheadPredictionTrace(pPath, vWishDir, dot))
        {
            perp[0] = maxSideMove[0];
            perp[1] = maxSideMove[1];
            vLookDir[0] = maxSideMove[0];
            vLookDir[1] = maxSideMove[1];
        }
    }

    lookAheadLen = (pPath->lookaheadDir[0] * pPath->forwardLookaheadDir2D[0]) + (pPath->lookaheadDir[1] * pPath->forwardLookaheadDir2D[1]);

    if (lookAheadLen < 0.000001f)
        lookAheadLen = 0.000001f;

    calculatedLen = exp((float)log((double)(float)lookAheadLen) * 0.333f);

    if (calculatedLen < 0.6f)
        calculatedLen = 0.6f;

    fMoveDist = fMoveDist * calculatedLen;

    if (fMoveDist > pPath->fLookaheadDist)
        fMoveDist = pPath->fLookaheadDist;

    if ((self->species == AI_SPECIES_DOG || self->species == AI_SPECIES_ZOMBIE_DOG) && (self->Path.flags & 2) != 0)
        fMoveDist = Path_UpdateMomentum(self, perp, fMoveDist);

    self->Physics.vWishDelta[0] = fMoveDist * perp[0];
    self->Physics.vWishDelta[1] = fMoveDist * perp[1];
    self->Physics.vWishDelta[2] = fMoveDist * perp[2];

    self->moveHistory[moveHistoryIndex][0] = vLookDir[0];
    self->moveHistory[moveHistoryIndex][1] = vLookDir[1];

    Actor_UpdateMoveHistory(self);
}

void __cdecl Actor_SetFlashed(actor_s *self, int flashed, float strength)
{
    if ( !self && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp", 5608, 0, "%s", "self") )
        __debugbreak();
    if ( !flashed || self->flashBangImmunity )
    {
        self->flashBanged = 0;
        self->flashBangedStrength = 0.0f;
    }
    else
    {
        if ( strength > self->flashBangedStrength )
            self->flashBangedStrength = strength;
        self->flashBanged = 1;
        self->aiBadPlace = AI_BADPLACE_NONE;
    }
}

void __fastcall Actor_AddStationaryMoveHistory(actor_s *self)
{
    float *v1; // edx
    float *v3; // [esp+Ch] [ebp-Ch]

    if ( level.time / 50 % 10 )
    {
        v3 = self->moveHistory[self->moveHistoryIndex];
        *v3 = (float)(0.1 * self->Path.lookaheadDir[0]) + *v3;
        v3[1] = (float)(0.1 * self->Path.lookaheadDir[1]) + v3[1];
    }
    else
    {
        Actor_UpdateMoveHistory(self);
        v1 = self->moveHistory[self->moveHistoryIndex];
        *v1 = 0.1 * self->Path.lookaheadDir[0];
        v1[1] = 0.1 * self->Path.lookaheadDir[1];
    }
}

bool __fastcall Actor_IsMoving(actor_s *self)
{
    return self->eAnimMode == AI_ANIM_MOVE_CODE && self->moveMode;
}

void __fastcall Actor_UpdateGoalPos(actor_s *self)
{
    gentity_s *v1; // eax
    float *vLastKnownPos; // [esp+34h] [ebp-24h]
    sentient_s *enemy; // [esp+3Ch] [ebp-1Ch]
    float prevGoalPos[3]; // [esp+4Ch] [ebp-Ch] BYREF
    bool friendlyChainGoal = false;

    if ( !self && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp", 5677, 0, "%s", "self") )
        __debugbreak();
    prevGoalPos[0] = self->codeGoal.pos[0];
    prevGoalPos[1] = self->codeGoal.pos[1];
    prevGoalPos[2] = self->codeGoal.pos[2];
    if ( self->useEnemyGoal )
    {
        enemy = Actor_GetTargetSentient(self);
        if ( !enemy && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp", 5684, 0, "%s", "enemy") )
            __debugbreak();
        vLastKnownPos = self->sentientInfo[enemy - level.sentients].vLastKnownPos;
        self->codeGoal.pos[0] = *vLastKnownPos;
        self->codeGoal.pos[1] = vLastKnownPos[1];
        self->codeGoal.pos[2] = vLastKnownPos[2];
        self->codeGoalSrc = AI_GOAL_SRC_ENEMY;
        self->codeGoal.node = 0;
        self->codeGoal.volume = 0;
        Actor_SetGoalRadius(&self->codeGoal, self->pathEnemyFightDist);
        Actor_CheckOverridePos(self, prevGoalPos);
    }
    else
    {
        if ( self->scriptGoalEnt.isDefined() )
        {
            iassert(self->scriptGoalEnt.ent()->r.inuse);
            
            if ( self->scriptGoal.node
                && !Assert_MyHandler(
                            "C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp",
                            5702,
                            0,
                            "%s",
                            "!self->scriptGoal.node") )
            {
                __debugbreak();
            }
            if ( self->scriptGoal.volume
                && !Assert_MyHandler(
                            "C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp",
                            5703,
                            0,
                            "%s",
                            "!self->scriptGoal.volume") )
            {
                __debugbreak();
            }
            self->codeGoal.node = 0;
            self->codeGoal.volume = 0;
            v1 = self->scriptGoalEnt.ent();
            const bool useFriendlyChain = DB_HasGameplayCapability(MAP_CAPABILITY_HUMAN_ACTORS)
                && v1->sentient
                && v1->sentient->eTeam != Sentient_EnemyTeam(self->sentient->eTeam)
                && T4Actor_GetScriptExtension(self)->followMin <= T4Actor_GetScriptExtension(self)->followMax;
            if (useFriendlyChain)
            {
                friendlyChainGoal = true;
                IW3Campaign_UpdateDesiredChainPos(self);
                pathnode_t *chainPos = IW3Campaign_GetDesiredChainPos(self);
                self->codeGoalSrc = AI_GOAL_SRC_FRIENDLY_CHAIN;
                if (chainPos)
                {
                    Vec3Copy(chainPos->constant.vOrigin, self->codeGoal.pos);
                    if (chainPos->constant.fRadius > 0.0f)
                        Actor_SetGoalRadius(&self->codeGoal, chainPos->constant.fRadius);
                    Actor_SetGoalHeight(&self->codeGoal, self->scriptGoal.height);
                }
                else
                {
                    Vec3Copy(self->ent->r.currentOrigin, self->codeGoal.pos);
                }
            }
            else
            {
                Vec3Copy(v1->r.currentOrigin, self->codeGoal.pos);
                self->codeGoalSrc = AI_GOAL_SRC_SCRIPT_ENTITY_GOAL;
            }
        }
        else
        {
            self->codeGoal.pos[0] = self->scriptGoal.pos[0];
            self->codeGoal.pos[1] = self->scriptGoal.pos[1];
            self->codeGoal.pos[2] = self->scriptGoal.pos[2];
            self->codeGoalSrc = AI_GOAL_SRC_SCRIPT_GOAL;
            self->codeGoal.node = self->scriptGoal.node;
            self->codeGoal.volume = self->scriptGoal.volume;
        }
        if (!friendlyChainGoal)
        {
            Actor_SetGoalRadius(&self->codeGoal, self->scriptGoal.radius);
            Actor_SetGoalHeight(&self->codeGoal, self->scriptGoal.height);
        }
        Actor_CheckOverridePos(self, prevGoalPos);
    }
}

void __cdecl Actor_CheckOverridePos(actor_s *self, const float *prevGoalPos)
{
    if ( self->arrivalInfo.animscriptOverrideRunTo )
    {
        if ( self->codeGoal.pos[0] != *prevGoalPos
            || self->codeGoal.pos[1] != prevGoalPos[1]
            || self->codeGoal.pos[2] != prevGoalPos[2] )
        {
            self->arrivalInfo.animscriptOverrideRunTo = 0;
        }
    }
}

void __fastcall Actor_SetGoalRadius(actor_goal_s *goal, float radius)
{
    iassert(goal);
    iassert(radius >= 0);

    if (radius < 4.0f)
        radius = 4.0f;

    goal->radius = radius;
}

void __fastcall Actor_SetGoalHeight(actor_goal_s *goal, float height)
{
    iassert(goal);
    iassert(height >= 0);

    if (height < 80.0)
        height = 80.0f;

    goal->height = height;
}

bool __fastcall Actor_IsInsideArc(
                actor_s *self,
                const float *origin,
                float radius,
                float angle0,
                float angle1,
                float halfHeight)
{
    if ( !self && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game_mp\\actor_mp.cpp", 5795, 0, "%s", "self") )
        __debugbreak();
    return IsPosInsideArc(self->ent->r.currentOrigin, 15.0, origin, radius, angle0, angle1, halfHeight) != 0;
}

