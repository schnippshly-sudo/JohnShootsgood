extern int g_campaignCheckedSpawnerTestHandle;
extern int g_campaignCancelSpawnerTestHandle;
extern void __cdecl IW4Campaign_NotifyOnCommandGlobal();
#ifndef KISAK_MP
#error This File is MultiPlayer Only
#endif

#include <universal/q_shared.h>
#include <universal/com_math.h>
#include <qcommon/session_roster.h>
#include <bgame/bg_public.h>
#include <bgame/bg_local.h>
#include <sound/snd_public.h>
#include <cstring>
#include <array>
#include <cmath>
#include <string>
#include <cstdlib>
#if defined(KISAK_UNIFIED_T5_PROVIDER)
#include <gfx_d3d/t5_gameplay_session.h>
#include <gfx_d3d/t5_gameplay_world.h>
#include <qcommon/t5_script_namespace.h>
#include <qcommon/t5_world_dispatch.h>
void Scr_T5LoadFX();
void Scr_T5Hash();
void Scr_T5GetDvar();
void Scr_T5GetDvarInt();
void Scr_T5GetDvarFloat();
void Scr_T5SetDvar();
static int s_t5NativeFxMain=0;
#endif
#include "g_public_mp.h"
#include "g_main_mp.h"
#include "g_campaign_checkpoint_mp.h"
#include "g_animscripted_mp.h"
#include <game/g_vehicle_path.h>
#include "../game/sentient.h"
#include "actor_runtime/game/actor_threat.h"
#if defined(KISAK_T4_ACTOR_RUNTIME)
#include "actor_runtime/game/actor_badplace.h"
#include "actor_runtime/game/actor_cover_mp.h"
#include "actor_runtime/game/actor_senses.h"
#include "actor_runtime/game/actor_navigation.h"
    struct T4TurretScriptState
    {
        int targetEntityNum;
        bool hasTarget;
        int scriptTargetEntityNum;
        bool hasScriptTarget;
        int targetTime;
        int convergenceTime[2];
        bool convergenceOverride[2];
        int previousSentientIndex;
        int lastIdleDiagnosticTime;
    };
    T4TurretScriptState s_t4TurretScriptState[MAX_GENTITIES]{};
    uint32_t s_iw3CampaignTurretTraceCount = 0;
    uint32_t s_iw3CampaignTurretIdleTraceCount = 0;
    uint32_t s_iw3CampaignTurretAimTraceCount = 0;
    struct IW3CampaignProneAnimSet
    {
        uint32_t low;
        uint32_t level;
        uint32_t high;
        bool configured;
    };
    IW3CampaignProneAnimSet s_iw3CampaignProneAnimSets[MAX_GENTITIES]{};
    char s_iw3CampaignObjectiveText[MAX_OBJECTIVES][1024]{};
    char s_iw4CampaignObjectivePointerText[MAX_OBJECTIVES][64]{};
    char s_iw4CampaignWeaponHudIconOverrides[MAX_CLIENTS][4][64]{};

#include "actor_runtime/game/actor_spawner.h"
#include "actor_runtime/game/actor_animapi.h"
#include "actor_runtime/game/actor_script_cmd.h"
#include "actor_runtime/game/g_actor_prone.h"
#include "actor_runtime/game/pathnode.h"
#include "actor_runtime/game/actor_state.h"
#include "actor_runtime/game/actor_corpse.h"
#include "actor_runtime/game/actor_event_listeners.h"
#include "actor_runtime/game/actor_team_move.h"
#include "actor_runtime/game/script_instance_mp.h"
#include "actor_runtime/game_mp/actor_mp.h"
#endif

#include "g_utils_mp.h"
#include "g_targets_mp.h"
#include "iw3_campaign_coop.h"
#include <server_mp/checkpoint_probe_mp.h>
#include "t4_snapshot_wait.h"
#include "t4_clientsys_name.h"
#ifdef KISAK_UNIFIED_RUNTIME
#include "t4_path_data.h"
#endif

#include <client/client.h>
#include <client_mp/client_mp.h>

#include <database/database.h>
#include <database/db_iw4_render_view.h>
#include <database/db_t4_oat_adapter.h>
#include <game/bullet.h>
#include <game/game_public.h>
#include <gfx_d3d/r_t4_preview.h>
#include <gfx_d3d/r_bsp.h>
#include <gfx_d3d/r_cinematic.h>
#include <gfx_d3d/r_material.h>

#include <server/sv_game.h>
#include <server_mp/server_mp.h>

#include <script/scr_animtree.h>
#include <script/scr_const.h>
#include <script/scr_main.h>
#include <script/scr_parser.h>
#include <script/scr_stringlist.h>
#include <script/scr_variable.h>
#include <script/scr_vm.h>

#include <universal/com_sndalias.h>
#include <universal/com_memory.h>

#include <xanim/dobj.h>
#include <xanim/dobj_utils.h>
#include <xanim/xanim.h>
#include <qcommon/mem_track.h>
#include <qcommon/qcommon.h>
#include <stringed/stringed_hooks.h>
#include <server/sv_world.h>
#include <universal/surfaceflags.h>
#include <qcommon/cmd.h>
#include <universal/com_files.h>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstdint>
#include <cstring>
#include <ctime>
#include <limits>
#include <queue>
#include <string>
#include <span>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace
{
    struct T4PlayerAnimScriptEventState
    {
        int32_t entityUseCount;
        int32_t legsAnim;
        int32_t torsoAnim;
        uint16_t eventName;
        bool watchLegs;
        bool watchTorso;
        bool active;
    };

    T4PlayerAnimScriptEventState s_t4PlayerAnimScriptEvents[MAX_CLIENTS]{};
    constexpr uint32_t T4_PLAYER_ANIM_SCRIPT_EVENT = 0x00100000u;

    void T4Coop_ClearPlayerAnimScriptEvent(gentity_s *player, T4PlayerAnimScriptEventState &state)
    {
        if (player && player->client)
            player->client->ps.otherFlags &= ~T4_PLAYER_ANIM_SCRIPT_EVENT;
        if (state.eventName)
            Scr_SetString(&state.eventName, 0);
        state = {};
    }

    void T4Coop_PlayerAnimScriptEvent(scr_entref_t entref)
    {
        if (!DB_IsT4CoopSession())
        {
            Scr_ObjectError("playeranimscriptevent is available only for WaW campaign players");
            return;
        }
        if (entref.classnum || entref.entnum >= level.maxclients || entref.entnum >= MAX_CLIENTS
            || Scr_GetNumParam() != 1)
        {
            Scr_Error("USAGE: <player> playeranimscriptevent( <event name> )");
            return;
        }

        gentity_s *player = &g_entities[entref.entnum];
        if (!player->r.inuse || !player->client || player->client->sess.connected != CON_CONNECTED)
        {
            Scr_ObjectError("playeranimscriptevent requires a connected player entity");
            return;
        }

        const uint32_t eventNameId = Scr_GetConstString(0);
        const char *eventName = Scr_GetString(0);
        playerState_s &ps = player->client->ps;
        const int previousLegsAnim = ps.legsAnim;
        const int previousTorsoAnim = ps.torsoAnim;
        const int previousLegsTimer = ps.legsTimer;
        const int previousTorsoTimer = ps.torsoTimer;
        if (BG_AnimScriptNamedEvent(&ps, eventName, 0, 1) < 0)
        {
            Scr_Error(va("playeranimscriptevent: no playable animation event '%s'", eventName));
            return;
        }

        auto &state = s_t4PlayerAnimScriptEvents[entref.entnum];
        T4Coop_ClearPlayerAnimScriptEvent(player, state);
        state.entityUseCount = player->useCount;
        state.legsAnim = ps.legsAnim & 0xFFFFFDFF;
        state.torsoAnim = ps.torsoAnim & 0xFFFFFDFF;
        state.watchLegs = ps.legsAnim != previousLegsAnim || ps.legsTimer != previousLegsTimer;
        state.watchTorso = ps.torsoAnim != previousTorsoAnim || ps.torsoTimer != previousTorsoTimer;
        state.active = state.watchLegs || state.watchTorso;
        Scr_SetString(&state.eventName, eventNameId);
        ps.otherFlags |= T4_PLAYER_ANIM_SCRIPT_EVENT;
    }

    void T4Coop_PlayerAnimScriptEventEnd(scr_entref_t entref)
    {
        if (!DB_IsT4CoopSession())
        {
            Scr_ObjectError("playeranimscripteventend is available only for WaW campaign players");
            return;
        }
        if (entref.classnum || entref.entnum >= level.maxclients || entref.entnum >= MAX_CLIENTS
            || !g_entities[entref.entnum].client)
        {
            Scr_ObjectError("playeranimscripteventend requires a player entity");
            return;
        }

        // Retail WaW clears the pending player animation flag and stored name;
        // the animation itself remains in the normal replicated PS fields.
        T4Coop_ClearPlayerAnimScriptEvent(&g_entities[entref.entnum],
            s_t4PlayerAnimScriptEvents[entref.entnum]);
    }

    void T4Coop_StopShootTurret(scr_entref_t entref)
    {
        gentity_s *turret = GetEntity(entref);
        if (!turret->pTurretInfo)
        {
            Scr_ObjectError("stopshootturret requires a turret entity");
            return;
        }

        // WaW clears the replicated EF_FIRING bit. The T4 runtime also keeps
        // the authoritative turret firing state in pTurretInfo, so clear both
        // representations through the existing turret simulation.
        turret->s.lerp.eFlags &= ~0x40u;
        turret->pTurretInfo->flags &= ~TURRET_FIRING;
    }
}

void GScr_ResetPlayerAnimScriptEvents()
{
    for (int clientNum = 0; clientNum < MAX_CLIENTS; ++clientNum)
        T4Coop_ClearPlayerAnimScriptEvent(&g_entities[clientNum], s_t4PlayerAnimScriptEvents[clientNum]);
}

void GScr_RunPlayerAnimScriptEvents()
{
    if (!DB_IsT4CoopSession())
        return;

    for (int clientNum = 0; clientNum < level.maxclients && clientNum < MAX_CLIENTS; ++clientNum)
    {
        auto &state = s_t4PlayerAnimScriptEvents[clientNum];
        if (!state.active)
            continue;

        gentity_s *player = &g_entities[clientNum];
        if (!player->r.inuse || !player->client || player->useCount != state.entityUseCount
            || player->client->sess.connected != CON_CONNECTED)
        {
            T4Coop_ClearPlayerAnimScriptEvent(player, state);
            continue;
        }

        const playerState_s &ps = player->client->ps;
        const bool legsDone = !state.watchLegs || ps.legsTimer <= 0
            || (ps.legsAnim & 0xFFFFFDFF) != state.legsAnim;
        const bool torsoDone = !state.watchTorso || ps.torsoTimer <= 0
            || (ps.torsoAnim & 0xFFFFFDFF) != state.torsoAnim;
        if (legsDone && torsoDone)
            T4Coop_ClearPlayerAnimScriptEvent(player, state);
    }
}

static void GScr_WeaponIsGasWeapon();
void Scr_Objective_Ring();

void Scr_PrecacheNightvisionCodeAssets()
{
    if (level.initializing)
        SV_SetConfigstring(CS_NIGHTVISION, "1");
    else
        Scr_Error("PrecacheNightvisionCodeAssets() must be called during level initialization.\n");
}

static void IW3Campaign_WeaponFightDist()
{
    const char *name = Scr_GetString(0);
    const uint32_t weaponIndex = G_GetWeaponIndexForName(name);
    if (!weaponIndex)
        Scr_Error("unknown weapon");
    Scr_AddFloat(BG_GetWeaponDef(weaponIndex)->fightDist);
}

static void IW3Campaign_IsSaveSuccessful()
{
    Scr_AddBool(SV_IsCheckpointSaveSuccessful());
}

static void IW3Campaign_CinematicInGameSync()
{
    if (Scr_GetNumParam() != 1)
    {
        Scr_Error("cinematicingamesync takes one parameter: cinematicingamesync(<cinematic name>)\n");
        return;
    }
    R_Cinematic_SetNextPlayback(Scr_GetString(0), 5u);
}

static void IW3Campaign_CinematicInGame()
{
    if (Scr_GetNumParam() != 1)
    {
        Scr_Error("cinematicingame takes one parameter: cinematicingame(<cinematic name>)\n");
        return;
    }
    R_Cinematic_SetNextPlayback(Scr_GetString(0), 0u);
}

static void IW3Campaign_CinematicInGameLoop()
{
    if (Scr_GetNumParam() != 1)
    {
        Scr_Error("cinematicingameloop takes one parameter: cinematicingameloop(<cinematic name>)\n");
        return;
    }
    R_Cinematic_SetNextPlayback(Scr_GetString(0), 2u);
}

static void IW3Campaign_CinematicInGameLoopResident()
{
    if (Scr_GetNumParam() != 1)
    {
        Scr_Error("CinematicInGameLoopResident takes one parameter: CinematicInGameLoopResident(<cinematic name>)\n");
        return;
    }
    R_Cinematic_SetNextPlayback(Scr_GetString(0), 0x1Au);
}

static void IW3Campaign_CinematicInGameLoopFromFastfile()
{
    if (Scr_GetNumParam() != 1)
    {
        Scr_Error("CinematicInGameLoopFromFastfile takes one parameter: CinematicInGameLoopFromFastfile(<cinematic name>)\n");
        return;
    }
    R_Cinematic_SetNextPlayback(Scr_GetString(0), 0x3Au);
}

static void IW3Campaign_StopCinematicInGame()
{
    if (Scr_GetNumParam())
    {
        Scr_Error("stopcinematicingame takes no parameters: stopcinematicingame()\n");
        return;
    }
    R_Cinematic_UnsetNextPlayback();
    R_Cinematic_StopPlayback();
}

static void IW3Campaign_IsCinematicPlaying()
{
    if (Scr_GetNumParam())
    {
        Scr_Error("iscinematicplaying takes no parameters: iscinematicplaying()\n");
        return;
    }
    Scr_AddInt(R_Cinematic_IsStarted() || R_Cinematic_IsPending() || R_Cinematic_IsNextReady());
}

static void IW3Campaign_RefreshHudCompass()
{
    if (Scr_GetNumParam())
    {
        Scr_Error("refreshhudcompass takes no parameters\n");
        return;
    }
    // MP clients dispatch this notification through reliable command 'J'.
    // The retail SP spelling is not a registered MP client game command.
    SV_GameSendServerCommand(-1, SV_CMD_RELIABLE, va("J %i", 2));
}

static void IW3Campaign_RefreshHudAmmoCounter()
{
    if (Scr_GetNumParam())
    {
        Scr_Error("refreshhudammocounter takes no parameters\n");
        return;
    }
    SV_GameSendServerCommand(-1, SV_CMD_RELIABLE, va("J %i", 1));
}

static void IW3Campaign_PlayerCmd_UploadTime(scr_entref_t entref)
{
    if (entref.classnum || entref.entnum >= MAX_GENTITIES || !g_entities[entref.entnum].client)
    {
        Scr_ObjectError("uploadtime can only be called on a player entity");
        return;
    }
    if (Scr_GetNumParam() != 2)
    {
        Scr_Error("Incorrect number of parameters\n");
        return;
    }

    const int leaderboardCode = Scr_GetInt(0);
    const float time = Scr_GetFloat(1);
    if (time < 0.0f)
    {
        Scr_Error("Negative time is invalid\n");
        return;
    }

    SV_GameSendServerCommand(entref.entnum, SV_CMD_RELIABLE,
        va("upscore %i %i", leaderboardCode, static_cast<int>(time * -100.0f)));
}

static void IW3Campaign_PrecacheVehicle()
{
    const char *name = Scr_GetString(0);
    if (!level.initializing)
    {
        Scr_Error("precacheVehicle must be called before any wait statements in the level script\n");
        return;
    }

    if (DB_IsIW4CampaignSession())
    {
        IW4OatVehiclePrecacheData vehicle;
        std::string error;
        if (!DB_IW4OatGetVehiclePrecacheData(name, vehicle, error))
        {
            Scr_Error(va("Cannot find IW4 vehicle asset for [%s]: %s\n", name, error.c_str()));
            return;
        }

        // IW4 precacheVehicle resolves the VehicleDef's turret weapon. The
        // asset pointer stays within its OAT zone; only its owned name crosses
        // into the shared weapon resolver.
        if (!vehicle.turretWeaponName.empty())
            G_GetWeaponIndexForName(vehicle.turretWeaponName.c_str());
        Com_Printf(CON_CHANNEL_SERVER,
            "IW4 precached vehicle asset '%s' from %s%s%s.\n",
            vehicle.name.c_str(), vehicle.sourceZone.c_str(),
            vehicle.turretWeaponName.empty() ? "" : " with turret weapon ",
            vehicle.turretWeaponName.empty() ? "" : vehicle.turretWeaponName.c_str());
        return;
    }

    const int vehicleInfo = VEH_GetVehicleInfoFromName(name);
    if (vehicleInfo < 0)
    {
        Scr_Error(va("Cannot find vehicle info for [%s]\n", name));
        return;
    }

    G_GetWeaponIndexForName(s_vehicleInfos[vehicleInfo].turretWeapon);
}

static void IW3Campaign_SpawnVehicle()
{
    if (Scr_GetNumParam() != 5)
    {
        Scr_Error("spawnVehicle requires model, targetname, vehicle type, origin, and angles");
        return;
    }

    const char *modelName = Scr_GetString(0);
    const unsigned int targetname = Scr_GetConstString(1);
    const char *vehicleType = Scr_GetString(2);
    float origin[3];
    float angles[3];
    Scr_GetVector(3, origin);
    Scr_GetVector(4, angles);

    gentity_s *vehicle = G_Spawn();
    Scr_SetString(&vehicle->classname, scr_const.script_vehicle);
    G_SetModel(vehicle, const_cast<char *>(modelName));
    Scr_SetString(&vehicle->targetname, targetname);
    vehicle->flags |= FL_SUPPORTS_ANIMSCRIPTED;
    Vec3Copy(origin, vehicle->r.currentOrigin);
    Vec3Copy(angles, vehicle->r.currentAngles);
    // CoD4's _vehicletypes.gsc classifies these vehicle names as aircraft,
    // even when their vehicle file's initial type would send them through the
    // four-wheel tag validator. Use the MP helicopter controller for those
    // campaign spawns; land vehicles such as the Abrams and T-72 stay on the
    // shared ground-vehicle path.
    static const char *const campaignHelicopterTypes[] = {
        "apache", "blackhawk", "cobra", "cobra_player", "hind", "mi17",
        "mi17_noai", "mi28", "seaknight", "seaknight_airlift"
    };
    bool isHelicopter = false;
    for (const char *campaignHelicopterType : campaignHelicopterTypes)
    {
        if (!I_stricmp(vehicleType, campaignHelicopterType))
        {
            isHelicopter = true;
            break;
        }
    }
    if (isHelicopter)
        G_SpawnHelicopter(vehicle, nullptr, vehicleType, const_cast<char *>(modelName));
    else
    {
        SpawnVehicle(vehicle, vehicleType);
        // CoD4 SP attaches the authored collision map for each runtime
        // vehicle spawn, not only the map entities processed during G_Init.
        // Campaign vehicle groups call spawnVehicle after map initialization;
        // without this step the shared MP vehicle keeps MASK_WEAPONCLIP and
        // the player trace cannot block on its hull.
        if (DB_IsIW3CampaignSession() && vehicle->scr_vehicle)
            SetupCollisionMap(vehicle);
    }
    // Campaign vehicle scripts explicitly disconnect/reconnect authored
    // navigation links as vehicles stop and resume. Mark the spawned MP
    // vehicle as a dynamic path blocker so those calls use the shared path
    // link owner instead of being rejected solely by entity class.
    vehicle->flags |= static_cast<gentityFlags_t>(0x800);
    if (!I_stricmp(Dvar_GetString("mapname"), "cargoship")
        && Dvar_GetBool("iw3_campaignIntroDiagnostics"))
    {
        const uint32_t modelString = vehicle->model ? G_ModelName(vehicle->model) : 0;
        Com_Printf(CON_CHANNEL_SERVER,
            "Crew Expendable vehicle created: entity %u type %d eType %d modelIndex %u model '%s' origin [%.1f %.1f %.1f] trajectory %d linked %d.\n",
            vehicle->s.number, vehicle->scr_vehicle ? vehicle->scr_vehicle->infoIdx : -1,
            vehicle->s.eType, vehicle->model,
            modelString ? SL_ConvertToString(modelString) : "<none>",
            vehicle->r.currentOrigin[0], vehicle->r.currentOrigin[1], vehicle->r.currentOrigin[2],
            vehicle->s.lerp.pos.trType, vehicle->r.linked);
    }
    Scr_AddEntity(vehicle);
}

static void IW3Campaign_WeaponMaxDist()
{
    const char *name = Scr_GetString(0);
    const uint32_t weaponIndex = G_GetWeaponIndexForName(name);
    if (!weaponIndex)
        Scr_Error("unknown weapon");
    Scr_AddFloat(BG_GetWeaponDef(weaponIndex)->maxDist);
}

static bool IW4Campaign_GetEntityStringField(gentity_s *ent, const char *fieldName, std::string &value)
{
    if (!ent || !fieldName)
        return false;

    const uint32_t entityId = Scr_GetEntityId(ent->s.number, CLASS_NUM_ENTITY);
    // Radiant fields are stored on the entity object under the numeric field
    // offset returned by Scr_FindField. Looking them up by their canonical
    // string ID misses those values even though G_SetEntityScriptVariable has
    // already populated the entity object during MapEnt parsing.
    int fieldType = 0;
    const uint32_t fieldOffset = Scr_FindField(fieldName, &fieldType);
    uint32_t fieldId = fieldOffset && (fieldType == VAR_STRING || fieldType == VAR_ISTRING)
        ? FindVariable(entityId, fieldOffset) : 0;

    // Keep support for ordinary script-created entity variables, which use
    // their canonical string name when no Radiant field offset exists.
    if (!fieldId)
    {
        const uint32_t fieldNameId = Scr_FindCanonicalStringId(fieldName);
        if (fieldNameId)
            fieldId = FindVariable(entityId, fieldNameId);
    }
    if (fieldId)
    {
        const int type = GetValueType(fieldId);
        if (type == VAR_STRING || type == VAR_ISTRING)
        {
            const char *text = SL_ConvertToString(GetVariableValueAddress(fieldId)->u.stringValue);
            if (text)
            {
                value = text;
                return true;
            }
        }
    }

    if (const char *mapValue = G_GetEntityCustomScriptFieldByName(ent->s.number, fieldName))
    {
        value = mapValue;
        return true;
    }
    return false;
}

static void IW4Campaign_SetEntityIntVariable(gentity_s *ent, const char *fieldName, int value)
{
    const uint32_t entityId = Scr_GetEntityId(ent->s.number, CLASS_NUM_ENTITY);
    const uint32_t nameId = Scr_FindCanonicalStringId(fieldName);
    const uint32_t fieldId = FindVariable(entityId, nameId);
    VariableValue scriptValue{};
    scriptValue.type = VAR_INTEGER;
    scriptValue.u.intValue = value;
    if (fieldId)
        SetVariableValue(fieldId, &scriptValue);
    else
        SetNewVariableValue(GetNewVariable(entityId, nameId), &scriptValue);
}

static void IW4Campaign_SetEntityStringVariable(gentity_s *ent, const char *fieldName, const char *value)
{
    const uint32_t entityId = Scr_GetEntityId(ent->s.number, CLASS_NUM_ENTITY);
    const uint32_t nameId = Scr_FindCanonicalStringId(fieldName);
    const uint32_t valueId = SL_GetCanonicalString(value);
    const uint32_t fieldId = FindVariable(entityId, nameId);
    VariableValue scriptValue{};
    scriptValue.type = VAR_ISTRING;
    scriptValue.u.stringValue = static_cast<uint16_t>(valueId);
    if (fieldId)
        SetVariableValue(fieldId, &scriptValue);
    else
        SetNewVariableValue(GetNewVariable(entityId, nameId), &scriptValue);
}

static void IW4Campaign_SetActorThermalDraw(scr_entref_t entref, bool enabled)
{
    if (entref.classnum != CLASS_NUM_ENTITY || entref.entnum >= MAX_GENTITIES)
    {
        Scr_ObjectError("thermaldrawenable/disable requires an actor entity");
        return;
    }

    gentity_s *actor = &g_entities[entref.entnum];
    if (!actor->r.inuse || !actor->actor)
    {
        Scr_ObjectError("thermaldrawenable/disable requires an actor");
        return;
    }

    if (enabled)
        actor->flags |= FL_IW4_THERMAL_DRAW;
    else
        actor->flags &= ~FL_IW4_THERMAL_DRAW;
}

static void IW4Campaign_ThermalDrawEnable(scr_entref_t entref)
{
    IW4Campaign_SetActorThermalDraw(entref, true);
}

static void IW4Campaign_ThermalDrawDisable(scr_entref_t entref)
{
    IW4Campaign_SetActorThermalDraw(entref, false);
}

static void IW4Campaign_SpawnDrone(scr_entref_t entref)
{
    if (entref.classnum != CLASS_NUM_ENTITY || entref.entnum >= MAX_GENTITIES)
    {
        Scr_ObjectError("spawndrone requires an entity receiver");
        return;
    }

    gentity_s *spawner = &g_entities[entref.entnum];
    const char *classname = spawner->classname
        ? SL_ConvertToString(spawner->classname, SCRIPTINSTANCE_SERVER) : "";
    if (!spawner->r.inuse || !classname || I_strnicmp(classname, "actor_", 6)
        || (spawner->s.eType != static_cast<entityType_t>(0x12)
            && spawner->s.eType != ET_T4_ACTOR_SPAWNER))
    {
        Scr_ObjectError("spawndrone can only be applied to AI spawners");
        return;
    }

    uint16_t targetname = 0;
    if (Scr_GetNumParam() >= 2)
    {
        const int targetType = Scr_GetType(1);
        if (targetType != VAR_STRING && targetType != VAR_ISTRING)
        {
            Scr_ParamError(1, "spawndrone targetname must be a string");
            return;
        }
        targetname = static_cast<uint16_t>(Scr_GetConstString(1));
    }

    const int mainHandle = G_GetActorTypeMainHandle(classname);
    if (mainHandle <= 0)
    {
        Scr_ObjectError(va("spawndrone could not find aitype main for '%s'", classname));
        return;
    }

    gentity_s *drone = G_Spawn();
    Scr_SetString(&drone->classname, spawner->classname);
    Scr_SetString(&drone->targetname, targetname);
    drone->spawnflags = static_cast<int>(static_cast<uint32_t>(spawner->spawnflags) & ~1u);
    Vec3Copy(spawner->r.currentOrigin, drone->r.currentOrigin);
    Vec3Copy(spawner->r.currentAngles, drone->r.currentAngles);
    G_SetOrigin(drone, drone->r.currentOrigin);
    G_SetAngle(drone, drone->r.currentAngles);
    G_CopyEntityScriptState(drone, spawner);

    // The original spawndrone path starts as a script mover while the
    // aitype's main label applies its character, weapon and model fields.
    InitScriptMover(drone);
    drone->r.contents |= 0xa080u;
    const uint32_t spawnUseCount = drone->useCount;
    const uint16_t thread = Scr_ExecEntThread(drone, mainHandle, 0);
    Scr_FreeThread(thread);
    if (!drone->r.inuse || drone->useCount != spawnUseCount)
    {
        Scr_ObjectError("spawndrone type initialization deleted its entity");
        return;
    }

    // SP_script_model performs the mover/DObj setup and network linking after
    // the aitype has supplied the final model and orientation.
    SP_script_model(drone);
    Scr_SetString(&drone->classname, scr_const.script_model);
    IW4Campaign_SetEntityStringVariable(drone, "code_classname", "script_model");

    // IW4's drone helper settles the mover using the actor floor capsule
    // (15-unit radius, 30-unit height) and accepts the original position when
    // the trace begins in solid, matching the reference runtime.
    const float origin[3] = {
        drone->r.currentOrigin[0], drone->r.currentOrigin[1], drone->r.currentOrigin[2]
    };
    const float start[3] = { origin[0], origin[1], origin[2] + 42.0f };
    const float end[3] = { origin[0], origin[1], origin[2] - 1024.0f };
    const float mins[3] = { -15.0f, -15.0f, 0.0f };
    const float maxs[3] = { 15.0f, 15.0f, 30.0f };
    trace_t trace{};
    G_TraceCapsule(&trace, start, mins, maxs, end, ENTITYNUM_NONE, 0x820015);
    if (!trace.startsolid)
    {
        float floorOrigin[3];
        Vec3Lerp(start, end, trace.fraction, floorOrigin);
        G_SetOrigin(drone, floorOrigin);
    }
    drone->r.contents |= 0xa080u;
    SV_LinkEntity(drone);
    Scr_AddEntity(drone);
}

static bool IW4Campaign_IsVehicleSpawnerClass(const gentity_s *ent)
{
    if (!ent || !ent->classname)
        return false;

    const char *classname = SL_ConvertToString(ent->classname, SCRIPTINSTANCE_SERVER);
    return classname && !I_strnicmp(classname, "script_vehicle", 14)
        && I_stricmp(classname, "script_vehicle_collmap");
}

static void IW4Campaign_VehicleDoSpawn(scr_entref_t entref)
{
    static unsigned int iw4VehicleSpawnTargetTraceCount = 0;
    const uint32_t parameterCount = Scr_GetNumParam();
    if (parameterCount > 2)
    {
        Scr_Error("Vehicle_DoSpawn accepts an optional targetname and owner.");
        return;
    }
    if (entref.classnum != CLASS_NUM_ENTITY || entref.entnum >= MAX_GENTITIES)
    {
        Scr_ObjectError("Vehicle_DoSpawn receiver is not an entity.");
        return;
    }

    gentity_s *spawner = &g_entities[entref.entnum];
    if (!spawner->r.inuse || !IW4Campaign_IsVehicleSpawnerClass(spawner)
        || (spawner->spawnflags & 2u) == 0 || spawner->scr_vehicle)
    {
        Scr_ObjectError("Vehicle_DoSpawn receiver is not an inactive script_vehicle spawner.");
        return;
    }

    uint16_t targetname = 0;
    if (parameterCount > 0 && Scr_GetType(0) != VAR_UNDEFINED)
    {
        const int type = Scr_GetType(0);
        if (type != VAR_STRING && type != VAR_ISTRING)
        {
            Scr_ParamError(0, "Vehicle_DoSpawn targetname must be a string.");
            return;
        }
        targetname = static_cast<uint16_t>(Scr_GetConstString(0));
    }

    gentity_s *owner = nullptr;
    int ownerTeamAndIndex = 0;
    if (parameterCount > 1 && Scr_GetType(1) != VAR_UNDEFINED)
    {
        owner = Scr_GetEntity(1);
        if (!owner->client)
        {
            Scr_ParamError(1, "Vehicle_DoSpawn owner must be a player.");
            return;
        }
        const int team = owner->client->sess.cs.team;
        const int clientIndex = static_cast<int>(owner->client - level.clients);
        if (team < 0 || team >= TEAM_NUM_TEAMS || clientIndex < 0 || clientIndex >= MAX_CLIENTS)
        {
            Scr_ParamError(1, "Vehicle_DoSpawn owner has an invalid team or client slot.");
            return;
        }
        ownerTeamAndIndex = team | (4 * clientIndex);
    }

    const uint32_t modelNameId = spawner->model ? G_ModelName(spawner->model) : 0;
    const char *modelName = modelNameId ? SL_ConvertToString(modelNameId) : nullptr;
    if (!modelName || !modelName[0])
    {
        Scr_ObjectError("Vehicle_DoSpawn spawner has no model.");
        return;
    }

    std::string vehicleTypeStorage;
    if (!IW4Campaign_GetEntityStringField(spawner, "vehicletype", vehicleTypeStorage))
    {
        Scr_ObjectError("Vehicle_DoSpawn spawner has no vehicletype.");
        return;
    }
    const char *vehicleType = vehicleTypeStorage.c_str();
    const int vehicleInfoIndex = VEH_GetVehicleInfoFromName(vehicleType);
    if (vehicleInfoIndex < 0)
    {
        Scr_ObjectError(va("Vehicle_DoSpawn cannot find vehicle info for '%s'.", vehicleType));
        return;
    }
    const vehicle_info_t *vehicleInfo = VEH_GetVehicleInfo(static_cast<__int16>(vehicleInfoIndex));

    // IW4 enforces at most one spawn per spawner per server frame. Reset the
    // side table when a map transition or level-time rewind occurs.
    static std::array<int, MAX_GENTITIES> lastSpawnTimes = [] {
        std::array<int, MAX_GENTITIES> values{};
        values.fill((std::numeric_limits<int>::min)());
        return values;
    }();
    static std::string lastMapName;
    static int lastObservedTime = (std::numeric_limits<int>::min)();
    const char *mapName = Dvar_GetString("mapname");
    if (!mapName)
        mapName = "";
    if (I_stricmp(lastMapName.c_str(), mapName) || level.time < lastObservedTime)
    {
        lastSpawnTimes.fill((std::numeric_limits<int>::min)());
        lastMapName = mapName;
    }
    lastObservedTime = level.time;
    if (lastSpawnTimes[spawner->s.number] == level.time)
        return;
    lastSpawnTimes[spawner->s.number] = level.time;

    gentity_s *vehicle = G_Spawn();
    Scr_SetString(&vehicle->classname, scr_const.script_vehicle);
    G_SetModel(vehicle, const_cast<char *>(modelName));
    Scr_SetString(&vehicle->targetname, targetname);
    vehicle->flags |= FL_SUPPORTS_ANIMSCRIPTED;
    vehicle->spawnflags = static_cast<int>(static_cast<uint32_t>(spawner->spawnflags) & ~2u);
    Vec3Copy(spawner->r.currentOrigin, vehicle->r.currentOrigin);
    Vec3Copy(spawner->r.currentAngles, vehicle->r.currentAngles);
    G_SetOrigin(vehicle, vehicle->r.currentOrigin);
    G_SetAngle(vehicle, vehicle->r.currentAngles);
    G_CopyEntityScriptState(vehicle, spawner);
    // G_CopyEntityScriptState transfers VM-owned fields only. MW2's
    // maps/_vehicle.gsc vehicle_init()/getonpath() reads the native target
    // link to locate the authored vehicle path, so preserve that link when
    // Vehicle_DoSpawn materializes a script_vehicle from its map spawner.
    Scr_SetString(&vehicle->target, spawner->target);
    if (DB_IsIW4CampaignSession() && Dvar_GetInt("developer") != 0
        && iw4VehicleSpawnTargetTraceCount++ < 32)
    {
        Com_Printf(CON_CHANNEL_SERVER,
            "IW4 Vehicle_DoSpawn path link: spawner=%d targetname='%s' target='%s' vehicle=%d vehicleTarget='%s'.\n",
            spawner->s.number,
            spawner->targetname ? SL_ConvertToString(spawner->targetname) : "<none>",
            spawner->target ? SL_ConvertToString(spawner->target) : "<none>",
            vehicle->s.number,
            vehicle->target ? SL_ConvertToString(vehicle->target) : "<none>");
    }

    static const char *const campaignHelicopterTypes[] = {
        "apache", "blackhawk", "cobra", "cobra_player", "hind", "mi17",
        "mi17_noai", "mi28", "seaknight", "seaknight_airlift"
    };
    bool isHelicopter = vehicleInfo && vehicleInfo->type == VEH_HELICOPTER;
    for (const char *campaignHelicopterType : campaignHelicopterTypes)
    {
        if (!I_stricmp(vehicleType, campaignHelicopterType))
        {
            isHelicopter = true;
            break;
        }
    }
    if (isHelicopter)
    {
        G_SpawnHelicopter(vehicle, owner, vehicleType, const_cast<char *>(modelName));
    }
    else
    {
        SpawnVehicle(vehicle, vehicleType);
        if (owner)
            vehicle->s.lerp.u.vehicle.teamAndOwnerIndex = ownerTeamAndIndex;
    }
    if (DB_IsIW4CampaignSession() && Dvar_GetBool("iw4_campaignVehicleMotionDiagnostics")
        && vehicle->scr_vehicle)
    {
        const uint32_t spawnedModelName = vehicle->model ? G_ModelName(vehicle->model) : 0;
        const char *spawnerClassname = spawner->classname
            ? SL_ConvertToString(spawner->classname, SCRIPTINSTANCE_SERVER) : "<none>";
        const char *spawnedClassname = vehicle->classname
            ? SL_ConvertToString(vehicle->classname, SCRIPTINSTANCE_SERVER) : "<none>";
        const scr_vehicle_s *spawnedVehicle = vehicle->scr_vehicle;
        Com_Printf(CON_CHANNEL_SERVER,
            "IW4 campaign vehicle spawn state: spawner=%u classname='%s' targetname='%s' vehicle=%u classname='%s' type='%s' model='%s' originalSpawn=[%.3f %.3f %.3f] angles=[%.3f %.3f %.3f] origin=[%.3f %.3f %.3f] velocity=[%.3f %.3f %.3f] moveState=%d onGround=%d rContents=0x%x clipmask=0x%x brushModel=%u linked=%d bounds=[%.2f %.2f %.2f]/[%.2f %.2f %.2f] physBounds=[%.2f %.2f %.2f]/[%.2f %.2f %.2f] wheelTags=[%d %d %d %d %d %d].\n",
            spawner->s.number, spawnerClassname,
            spawner->targetname ? SL_ConvertToString(spawner->targetname) : "<none>",
            vehicle->s.number, spawnedClassname, vehicleType,
            spawnedModelName ? SL_ConvertToString(spawnedModelName) : "<none>",
            spawner->r.currentOrigin[0], spawner->r.currentOrigin[1], spawner->r.currentOrigin[2],
            spawner->r.currentAngles[0], spawner->r.currentAngles[1], spawner->r.currentAngles[2],
            spawnedVehicle->phys.origin[0], spawnedVehicle->phys.origin[1], spawnedVehicle->phys.origin[2],
            spawnedVehicle->phys.vel[0], spawnedVehicle->phys.vel[1], spawnedVehicle->phys.vel[2],
            spawnedVehicle->moveState, spawnedVehicle->phys.onGround,
            vehicle->r.contents, vehicle->clipmask, vehicle->s.index.brushmodel,
            vehicle->r.linked, vehicle->r.mins[0], vehicle->r.mins[1], vehicle->r.mins[2],
            vehicle->r.maxs[0], vehicle->r.maxs[1], vehicle->r.maxs[2],
            spawnedVehicle->phys.mins[0], spawnedVehicle->phys.mins[1], spawnedVehicle->phys.mins[2],
            spawnedVehicle->phys.maxs[0], spawnedVehicle->phys.maxs[1], spawnedVehicle->phys.maxs[2],
            spawnedVehicle->boneIndex.wheel[0], spawnedVehicle->boneIndex.wheel[1],
            spawnedVehicle->boneIndex.wheel[2], spawnedVehicle->boneIndex.wheel[3],
            spawnedVehicle->boneIndex.wheel[4], spawnedVehicle->boneIndex.wheel[5]);
    }
    vehicle->flags |= static_cast<gentityFlags_t>(0x800u);
    IW4Campaign_SetEntityIntVariable(vehicle, "birthtime", level.time);

    static const uint16_t spawnedEvent = static_cast<uint16_t>(SL_GetString("spawned", 0));
    Scr_AddEntity(vehicle);
    Scr_Notify(spawner, spawnedEvent, 1u);
    Scr_AddEntity(vehicle);
}

static void IW3Campaign_IsTurretActive()
{
    if (Scr_GetNumParam() != 1)
    {
        Scr_Error("illegal call to isturretactive()\n");
        return;
    }

    gentity_s *turret = Scr_GetEntity(0);
    if (!turret)
    {
        Scr_Error("NULL turret passed to isturretactive");
        return;
    }
    Scr_AddBool(turret->active);
}
// WaW's campaign scripts precache their vehicle definitions during the
// synchronous map initialization pass. Match the original SP builtin while
// using the MP runtime's shared vehicle-info table and weapon registry.
static void T4Coop_PrecacheVehicle()
{
    const char *name = Scr_GetString(0);
    if (!level.initializing)
    {
        Scr_Error("precacheVehicle must be called before any wait statements in the level script\n");
        return;
    }

    const int vehicleInfo = VEH_GetVehicleInfoFromName(name);
    if (vehicleInfo < 0)
    {
        Scr_Error(va("Cannot find vehicle info for [%s]\n", name));
        return;
    }

    G_GetWeaponIndexForName(s_vehicleInfos[vehicleInfo].turretWeapon);
}

static void T4Coop_BadPlacesEnable()
{
    if (Scr_GetNumParam() != 1)
    {
        Scr_Error("USAGE: badplacesenable( <enabled> )");
        return;
    }
#if defined(KISAK_T4_ACTOR_RUNTIME)
    Path_SetBadPlacesEnabled(Scr_GetInt(0) != 0);
#endif
}

#if defined(KISAK_T4_ACTOR_RUNTIME)
static void IW3Campaign_BadPlaceDelete()
{
    if (Scr_GetNumParam() != 1)
    {
        Scr_Error("Incorrect number of parameters\n");
        return;
    }
    if (!*Scr_GetString(0))
    {
        Scr_Error("badplace_delete called with name \"\"");
        return;
    }

    Path_RemoveBadPlace(Scr_GetConstString(0));
}

static int IW3Campaign_ScrGetTeamFlags(unsigned int firstParam)
{
    int flags = 0;
    for (unsigned int i = firstParam; i < Scr_GetNumParam(); ++i)
    {
        const char *team = Scr_GetString(i);
        if (!I_stricmp(team, "axis")) flags |= 2;
        else if (!I_stricmp(team, "allies")) flags |= 4;
        else if (!I_stricmp(team, "neutral")) flags |= 8;
        else if (!I_stricmp(team, "all")) flags |= 14;
        else Scr_Error(va("unknown team '%s' in badplace_cylinder (should be axis, allies, or neutral)", team));
    }
    return flags;
}

static void IW3Campaign_BadPlaceCylinder()
{
    if (Scr_GetNumParam() < 5)
    {
        Scr_Error("Incorrect badplace_cylinder() call.\n");
        return;
    }

    const char *name = Scr_GetString(0);
    const unsigned int nameId = *name ? Scr_GetConstString(0) : 0;
    const int duration = static_cast<int>(ceilf(Scr_GetFloat(1) * 1000.0f));
    badplace_arc_t arc{};
    Scr_GetVector(2, arc.origin);
    arc.radius = Scr_GetFloat(3);
    arc.halfheight = Scr_GetFloat(4) * 0.5f;
    arc.angle0 = 0.0f;
    arc.angle1 = 360.0f;

    int teamFlags = IW3Campaign_ScrGetTeamFlags(5);
    if (!teamFlags) teamFlags = 14;
    badplace_parms_t parms{};
    parms.arc = arc;
    Path_MakeBadPlaceEx(nameId, duration, teamFlags, 1, &parms);
}

static void IW3Campaign_BadPlaceArc()
{
    if (Scr_GetNumParam() < 8)
    {
        Scr_Error("Incorrect usage for badplace_arc()\\n");
        return;
    }

    const char *name = Scr_GetString(0);
    const unsigned int nameId = *name ? Scr_GetConstString(0) : 0;
    const int duration = static_cast<int>(ceilf(Scr_GetFloat(1) * 1000.0f));

    badplace_arc_t arc{};
    Scr_GetVector(2, arc.origin);
    arc.radius = Scr_GetFloat(3);
    arc.halfheight = Scr_GetFloat(4) * 0.5f;
    float direction[3];
    Scr_GetVector(5, direction);
    const float yaw = vectoyaw(direction);
    const float leftAngle = Scr_GetFloat(6);
    const float rightAngle = Scr_GetFloat(7);
    arc.angle0 = yaw - leftAngle;
    arc.angle1 = yaw + rightAngle;
    if (arc.angle0 > yaw)
        Scr_Error("left angle < 0 in badplace_arc\\n");
    if (arc.angle1 < yaw)
        Scr_Error("right angle < 0 in badplace_arc\\n");

    if (arc.angle1 - arc.angle0 < 360.0f)
    {
        arc.angle0 = AngleNormalize360(arc.angle0);
        arc.angle1 = AngleNormalize360(arc.angle1);
    }
    else
    {
        arc.angle0 = 0.0f;
        arc.angle1 = 360.0f;
    }

    int teamFlags = IW3Campaign_ScrGetTeamFlags(8);
    if (!teamFlags) teamFlags = 14;
    badplace_parms_t parms{};
    parms.arc = arc;
    Path_MakeBadPlaceEx(nameId, duration, teamFlags, 1, &parms);
}

static void IW3Campaign_BadPlaceBrush()
{
    if (Scr_GetNumParam() < 3)
    {
        Scr_Error("Incorrect badplace_brush() call.\n");
        return;
    }

    const char *name = Scr_GetString(0);
    const unsigned int nameId = *name ? Scr_GetConstString(0) : 0;
    const int duration = static_cast<int>(ceilf(Scr_GetFloat(1) * 1000.0f));
    gentity_s *volume = Scr_GetEntity(2);
    if (!volume)
    {
        Scr_Error("badplace_brush requires a volume entity.\n");
        return;
    }

    volume->flags |= FL_BADPLACE_VOLUME;
    badplace_parms_t parms{};
    parms.brush.volume = volume;
    parms.brush.radius = RadiusFromBounds2D(volume->r.mins, volume->r.maxs);

    int teamFlags = IW3Campaign_ScrGetTeamFlags(3);
    if (!teamFlags) teamFlags = 14;
    Path_MakeBadPlaceEx(nameId, duration, teamFlags, 2, &parms);
}

static void IW3Campaign_MagicBullet()
{
    if (Scr_GetNumParam() != 3)
    {
        Scr_Error("MagicBullet weaponName sourceLoc destLoc.\n");
        return;
    }

    const char *weaponName = Scr_GetString(0);
    const uint32_t weapon = G_GetWeaponIndexForName(weaponName);
    if (!weapon)
    {
        Scr_Error(va("MagicBullet called with unknown weapon name %s\n", weaponName));
        return;
    }

    float src[3], dst[3];
    Scr_GetVector(1, src);
    Scr_GetVector(2, dst);

    WeaponDef *weapDef = BG_GetWeaponDef(weapon);
    weaponParms wp{};
    Vec3Copy(src, wp.muzzleTrace);
    Vec3Clear(wp.right);
    Vec3Clear(wp.up);
    Vec3Clear(wp.gunForward);
    wp.weapDef = weapDef;
    Vec3Sub(dst, src, wp.forward);
    Vec3Normalize(wp.forward);

    if (weapDef->weapType == WEAPTYPE_GRENADE)
    {
        Scr_Error("MagicBullet() does not work with grenade-type weapons.\n");
        return;
    }
    if (weapDef->weapType == WEAPTYPE_BULLET)
        Bullet_Fire(&g_entities[ENTITYNUM_WORLD], 0.0f, &wp, nullptr, level.time);
    else if (weapDef->weapType == WEAPTYPE_PROJECTILE && weapDef->weapClass == WEAPCLASS_GRENADE)
        Weapon_GrenadeLauncher_Fire(&g_entities[ENTITYNUM_WORLD], weapon, 0, &wp);
    else if (weapDef->weapType == WEAPTYPE_PROJECTILE && weapDef->weapClass == WEAPCLASS_ROCKETLAUNCHER)
        Weapon_RocketLauncher_Fire(&g_entities[ENTITYNUM_WORLD], weapon, 0.0f, &wp, vec3_origin, nullptr, vec3_origin);
    else
    {
        Scr_Error("MagicBullet(): unsupported weapon type or projectile class.\n");
        return;
    }

    gentity_s *tempEnt = G_TempEntity(src, EV_FIRE_WEAPON);
    tempEnt->s.weapon = weapon;
    tempEnt->s.eventParms[tempEnt->s.eventSequence & 3] = 0;
}
#endif
#if defined(KISAK_T4_ACTOR_RUNTIME)
void GScr_IsAI()
{
    const bool isActor = Scr_GetType(0) == 1 && Scr_GetPointerType(0) == 20 && Scr_GetEntity(0)->actor;
    Scr_AddInt(isActor ? 1 : 0);
}

void IW3Campaign_IsSentient()
{
    const bool isSentient = Scr_GetType(0) == 1 && Scr_GetPointerType(0) == 20 && Scr_GetEntity(0)->sentient;
    Scr_AddInt(isSentient ? 1 : 0);
}

static void IW3Campaign_SetDebugOrigin()
{
    float origin[3];
    Scr_GetVector(0, origin);
    CG_SetDebugOrigin(origin);
}

static void IW3Campaign_SetDebugAngles()
{
    float angles[3];
    Scr_GetVector(0, angles);
    CG_SetDebugAngles(angles);
}

static void IW3Campaign_GetReflectionLocs()
{
    float locations[255][3];
    const uint32_t count = R_GetDebugReflectionProbeLocs(locations, ARRAY_COUNT(locations));
    Scr_MakeArray();
    for (uint32_t i = 0; i < count; ++i)
    {
        Scr_AddVector(locations[i]);
        Scr_AddArray();
    }
}
#endif

//   struct BuiltinFunctionDef *functions 827b5700     g_scr_main_mp.obj
//   struct scr_data_t g_scr_data 82e8a4b8     g_scr_main_mp.obj
scr_data_t g_scr_data;

namespace
{
    unsigned int s_t4ZombieTearAnimLogCount[MAX_GENTITIES] = {};

    struct ActorTypeScript
    {
        std::string name;
        int mainHandle = 0;
        int precacheHandle = 0;
        int spawnerHandle = 0;
    };
    struct ActorTraversalScript
    {
        std::string name;
        int mainHandle = 0;
    };
    struct IW3CampaignTurretAnimScript
    {
        std::string name;
        std::vector<unsigned int> weaponIndices;
    };
    std::vector<ActorTypeScript> s_actorTypeScripts;
    std::vector<ActorTraversalScript> s_actorTraversalScripts;
    std::vector<IW3CampaignTurretAnimScript> s_iw3CampaignTurretAnimScripts;
    std::unordered_set<std::string> s_t4UnimplementedScriptSymbols;
    std::unordered_map<std::string, std::unordered_set<std::string>> s_t4IncludedScriptFunctions;
    int s_t4BotWarfareAdapterHandle = 0;
    int s_t4BotWarfareEntryHandle = 0;
    bool s_t4BotWarfareEnabled = false;
    int s_iw3CampaignBotWarfareEntryHandle = 0;
    int s_iw3CampaignBotWarfareConnectedHandle = 0;
    int s_iw3CampaignBotWarfareDisconnectedHandle = 0;
    int s_iw3CampaignFloodAndSecureSpawnHandle = 0;
    int s_iw3CampaignAddToWaveSpawnerHandle = 0;
    int s_iw3MultiplayerBotWarfareAdapterHandle = 0;
    int s_iw3BotWarfareMainHandle = 0;
    int s_iw3BotWarfareInternalHandle = 0;
    int s_iw3BotWarfareScriptHandle = 0;
    int s_iw3BotWarfareUtilityHandle = 0;
    // IW3's sound/configstring ranges differ from WaW and BO1. Reserve an
    // unused IW3 range for co-op system names; store the name bytes as hex so
    // IW3's case-insensitive configstring storage cannot change CSC keys.
    constexpr int T4_CLIENT_SYSTEM_COUNT = 32;
    constexpr int T4_CLIENT_SYSTEM_FIRST = MAX_CONFIGSTRINGS - T4_CLIENT_SYSTEM_COUNT;
    // WaW SP's transmittargetname uses bit 0x100 in svFlags in addition to
    // clearing SVF_NOCLIENT. MP's shared svFlags is wide enough to preserve
    // the same marker for the T4 client entity-name path.
    constexpr uint32_t SVF_T4_TRANSMIT_TARGETNAME = 0x100;
    constexpr uint32_t T4_EF_NO_EQ = 0x200000;
    static_assert(T4_CLIENT_SYSTEM_FIRST + T4_CLIENT_SYSTEM_COUNT <= MAX_CONFIGSTRINGS);
    std::string s_t4ClientSystemNames[T4_CLIENT_SYSTEM_COUNT];
    struct T4CoopExtraCallbacks
    {
        int saveRestored = 0;
        int playerRevive = 0;
        int disconnectedDuringLoad = 0;
        int levelNotify = 0;
#if defined(KISAK_T4_ACTOR_RUNTIME)
        int faceEventNotify = 0;
        int actorKilled = 0;
#endif
    } s_t4ExtraCallbacks;

    // Keep a WaW threat-bias registry in the MP runtime. When the experimental
    // actor port is enabled it shares the actor evaluator's global registry.
    constexpr int T4_COOP_THREAT_GROUP_LIMIT = 16;
#if defined(KISAK_T4_ACTOR_RUNTIME)
    threat_bias_t &s_t4ThreatBias = g_threatBias;
#else
    threat_bias_t s_t4ThreatBias{};
#endif

    int T4Coop_FindThreatBiasGroup(const uint32_t name)
    {
        if (!name)
            return -1;
        for (int i = 0; i < s_t4ThreatBias.threatGroupCount; ++i)
        {
            if (s_t4ThreatBias.groupName[i] == name)
                return i;
        }
        return -1;
    }

    void T4Coop_CreateThreatBiasGroup()
    {
        if (Scr_GetNumParam() != 1)
            Scr_ParamError(0, "createthreatbiasgroup [name]");

        const uint32_t name = Scr_GetConstString(0);
        if (s_t4ThreatBias.threatGroupCount < T4_COOP_THREAT_GROUP_LIMIT)
        {
            if (T4Coop_FindThreatBiasGroup(name) < 0)
            {
                Scr_SetString(&s_t4ThreatBias.groupName[s_t4ThreatBias.threatGroupCount], name);
                ++s_t4ThreatBias.threatGroupCount;
            }
        }
        else
        {
            Com_PrintWarning(CON_CHANNEL_AI, "Too many threat groups, can't create '%s'\n", SL_ConvertToString(name));
        }
    }

    void T4Coop_ThreatBiasGroupExists()
    {
        if (Scr_GetNumParam() != 1)
            Scr_ParamError(0, "threatbiasgroupexists [name]");
        Scr_AddBool(T4Coop_FindThreatBiasGroup(Scr_GetConstString(0)) >= 0);
    }

    void T4Coop_GetThreatBias()
    {
        if (Scr_GetNumParam() != 2)
            Scr_ParamError(0, "getthreatbias [group for] [group against]");

        const int self = T4Coop_FindThreatBiasGroup(Scr_GetConstString(0));
        const int enemy = T4Coop_FindThreatBiasGroup(Scr_GetConstString(1));
        if (self < 0)
        {
            Scr_Error(va("Invalid threat bias group '%s'.\n", Scr_GetString(0)));
            return;
        }
        if (enemy < 0)
        {
            Scr_Error(va("Invalid threat bias group '%s'.\n", Scr_GetString(1)));
            return;
        }
        Scr_AddInt(s_t4ThreatBias.threatTable[self][enemy]);
    }

    void T4Coop_SetThreatBias()
    {
        if (Scr_GetNumParam() != 3)
            Scr_ParamError(0, "setthreatbias [group for] [group against] [threat]");

        const int self = T4Coop_FindThreatBiasGroup(Scr_GetConstString(0));
        const int enemy = T4Coop_FindThreatBiasGroup(Scr_GetConstString(1));
        const int threat = Scr_GetInt(2);
        if (self < 0)
        {
            Scr_Error(va("Invalid threat bias group '%s'.\n", Scr_GetString(0)));
            return;
        }
        if (enemy < 0)
        {
            Scr_Error(va("Invalid threat bias group '%s'.\n", Scr_GetString(1)));
            return;
        }
        s_t4ThreatBias.threatTable[self][enemy] = threat;
    }

    void T4Coop_SetThreatBiasAgainstAll()
    {
        if (Scr_GetNumParam() != 2)
            Scr_ParamError(0, "setthreatbiasagainstall [group for] [threat]");

        const int self = T4Coop_FindThreatBiasGroup(Scr_GetConstString(0));
        const int threat = Scr_GetInt(1);
        if (self < 0)
        {
            Scr_Error(va("Invalid threat bias group '%s'.\n", Scr_GetString(0)));
            return;
        }
        // Match Actor_SetThreatBiasEntireGroup's original byte-fill behavior.
        memset(s_t4ThreatBias.threatTable[self], threat, sizeof(s_t4ThreatBias.threatTable[self]));
    }

    void T4Coop_SetIgnoreMeGroup()
    {
        if (Scr_GetNumParam() != 2)
            Scr_ParamError(0, "setignoremegroup [group for] [group ignoring]");

        const int self = T4Coop_FindThreatBiasGroup(Scr_GetConstString(0));
        const int ignored = T4Coop_FindThreatBiasGroup(Scr_GetConstString(1));
        if (self < 0)
        {
            Scr_Error(va("Invalid threat bias group '%s'.\n", Scr_GetString(0)));
            return;
        }
        if (ignored < 0)
        {
            Scr_Error(va("Invalid threat bias group '%s'.\n", Scr_GetString(1)));
            return;
        }
        s_t4ThreatBias.threatTable[self][ignored] = INT_MIN;
    }

    // Retail WaW scripts use scalar angle helpers, including for wall-weapon
    // facing. Keep the 180-degree boundary consistent with the later Treyarch
    // implementation rather than IW3's [-180, 180) helper.
    float Campaign_ClampAngle180(float angle)
    {
        const float turns = angle / 360.0f;
        const float wrapped = (turns - floorf(turns)) * 360.0f;
        return wrapped <= 180.0f ? wrapped : wrapped - 360.0f;
    }

    void T4Coop_ScrClampAngle180()
    {
        Scr_AddFloat(Campaign_ClampAngle180(Scr_GetFloat(0)));
    }

    void T4Coop_ScrAbsAngleClamp180()
    {
        Scr_AddFloat(fabsf(Campaign_ClampAngle180(Scr_GetFloat(0))));
    }

    void Campaign_ScrClampAngle180()
    {
        Scr_AddFloat(Campaign_ClampAngle180(Scr_GetFloat(0)));
    }

    void Campaign_ScrAbsAngleClamp180()
    {
        Scr_AddFloat(fabsf(Campaign_ClampAngle180(Scr_GetFloat(0))));
    }

    void IW4Campaign_VectorToYaw()
    {
        if (Scr_GetNumParam() != 1)
        {
            Scr_Error("vectorToYaw expects one vector.\n");
            return;
        }

        float direction[3];
        Scr_GetVector(0, direction);
        const float yaw = direction[0] == 0.0f && direction[1] == 0.0f
            ? 0.0f : AngleNormalize360(RAD2DEG(atan2f(direction[1], direction[0])));
        Scr_AddFloat(yaw);
    }

    static void IW4Campaign_VehicleGetArray()
    {
        if (Scr_GetNumParam() != 0)
        {
            Scr_Error("Vehicle_GetArray takes no parameters.");
            return;
        }

        // The unified MP campaign backend stores script vehicles on their
        // entity via scr_vehicle. Enumerate that live provider state in entity
        // order, matching the IW4 list of active vehicle entities without
        // exposing unrelated script_vehicle spawners or freed slots.
        Scr_MakeArray();
        for (int entityNum = 0; entityNum < MAX_GENTITIES; ++entityNum)
        {
            gentity_s *vehicle = &g_entities[entityNum];
            if (!vehicle->r.inuse || vehicle->classname != scr_const.script_vehicle
                || !vehicle->scr_vehicle || vehicle->scr_vehicle->entNum == ENTITYNUM_NONE)
                continue;

            Scr_AddEntity(vehicle);
            Scr_AddArray();
        }
    }

    void T4Coop_WaterSimEnable()
    {
        if (Scr_GetNumParam() != 1)
        {
            Scr_Error("watersimenable() called with wrong params.");
            return;
        }

        // WaW maps use this to toggle the renderer's r_watersim_enabled dvar.
        // The current IW3 renderer has no T4 ComWater heightfield consumer;
        // keep the exact state transition separate from r_drawWater so a
        // script does not accidentally hide static water surfaces.
        const dvar_s *waterSim = Dvar_FindVar("r_watersim_enabled");
        if (!waterSim)
        {
            Scr_Error("watersimenable() requires the renderer's r_watersim_enabled dvar");
            return;
        }
        Dvar_SetBool(waterSim, Scr_GetInt(0) != 0);
    }

    void T4Coop_IsSaveRecentlyLoaded()
    {
        Scr_AddBool(SV_IsCheckpointRecentlyLoaded());
    }

    void T4Coop_GetDifficulty()
    {
        static const char *difficultyNames[] = { "easy", "medium", "hard", "fu" };
        const int skill = Dvar_GetInt("g_gameskill");
        if (skill < 0 || skill > 3)
        {
            Scr_Error("g_gameskill is outside the supported 0..3 difficulty range");
            return;
        }
        Scr_AddString(difficultyNames[skill]);
    }

    gentity_s *T4Coop_SetupLightEntity(scr_entref_t entref)
    {
        gentity_s *ent = GetEntity(entref);
        if (!ent)
        {
            Scr_ObjectError("not an entity");
            return nullptr;
        }
        if (ent->s.eType != ET_PRIMARY_LIGHT)
        {
            Scr_Error(va("Function can only be called on a 'light' entity; actual classname is '%s'\n",
                SL_ConvertToString(ent->classname)));
            return nullptr;
        }
        return ent;
    }

    void T4Coop_GetLightIntensity(scr_entref_t entref)
    {
        gentity_s *ent = T4Coop_SetupLightEntity(entref);
        if (ent)
            Scr_AddFloat(ent->s.lerp.u.primaryLight.intensity);
    }

    void T4Coop_SetLightIntensity(scr_entref_t entref)
    {
        gentity_s *ent = T4Coop_SetupLightEntity(entref);
        if (!ent)
            return;

        const float intensity = Scr_GetFloat(0);
        if (intensity < -0.001f)
        {
            Scr_ParamError(0, "intensity must be >= 0");
            return;
        }
        // WaW/BO1 tolerate tiny negative values and clamp them to zero. The
        // primary-light state is replicated and consumed by CG_PrimaryLight.
        ent->s.lerp.u.primaryLight.intensity = intensity < 0.0f ? 0.0f : intensity;
    }

#if !defined(KISAK_T4_ACTOR_RUNTIME)
    void T4Coop_UnsupportedActorQuery()
    {
        Scr_Error("WaW actor queries are unavailable until the co-op actor system is implemented");
    }
#endif

#if defined(KISAK_T4_ACTOR_RUNTIME)
    int T4Coop_GetActorTeamFlag(const char *teamName, const char *caller)
    {
        if (!I_stricmp(teamName, "axis"))
            return 2;
        if (!I_stricmp(teamName, "allies"))
            return 4;
        if (!I_stricmp(teamName, "neutral"))
            return 8;
        if (!I_stricmp(teamName, "all"))
            return 14;
        Scr_Error(va("unknown team '%s' in %s (should be axis, allies, or neutral)", teamName, caller));
        return 0;
    }

    void T4Coop_GetAISpeciesArray()
    {
        static int t4LastZombieSpeciesCountLogTime = -5000;
        int teamFlags = 14;
        if (Scr_GetNumParam() > 0)
        {
            const char *teamName = Scr_GetString(0);
            // IW4's autosave query uses bad_guys for the hostile and neutral
            // populations, matching the IW4 getAICount contract.
            if (DB_IsIW4CampaignSession() && !I_stricmp(teamName, "bad_guys"))
                teamFlags = (1 << 1) | (1 << 3);
            else
                teamFlags = T4Coop_GetActorTeamFlag(teamName, "getaiarray");
            if (!teamFlags)
                return;
        }

        // The retail WaW scripts call the BO1/WaW zombie aitype "human".
        // ActorScr_SetSpecies preserves that script spelling while storing
        // AI_SPECIES_ZOMBIE internally, so include both internal species in
        // the script-facing human query.
        int species = -1; // all species when omitted or explicitly "all".
        if (Scr_GetNumParam() > 1)
        {
            const char *speciesName = Scr_GetString(1);
            if (!I_stricmp(speciesName, "human"))
                species = AI_SPECIES_HUMAN;
            else if (!I_stricmp(speciesName, "dog"))
                species = AI_SPECIES_DOG;
            else if (!I_stricmp(speciesName, "zombie"))
                species = AI_SPECIES_ZOMBIE;
            else if (I_stricmp(speciesName, "all"))
            {
                Scr_Error(va("unknown species '%s' (should be human, dog, zombie, or all)", speciesName));
                return;
            }
        }

        int matchingActors = 0;
        int livingActors = 0;
        int positiveHealthActors = 0;
        int zombieActors = 0;
        int totalActors = 0;
        int actorsByTeam[4]{};
        for (actor_s *actor = Actor_FirstActor(-1); actor; actor = Actor_NextActor(actor, -1))
        {
            if (!actor->ent || !actor->sentient)
                continue;
            ++totalActors;
            const int actorTeam = static_cast<int>(actor->sentient->eTeam);
            if (actorTeam >= 0 && actorTeam < 4)
                ++actorsByTeam[actorTeam];
            if (actor->Physics.bIsAlive && !actor->delayedDeath)
                ++livingActors;
            if (actor->ent->health > 0)
                ++positiveHealthActors;
            if (actor->species == AI_SPECIES_ZOMBIE)
                ++zombieActors;
            if ((teamFlags & (1 << actorTeam)) == 0)
                continue;
            const bool scriptHuman = actor->species == AI_SPECIES_HUMAN
                || actor->species == AI_SPECIES_ZOMBIE;
            const bool matches = species < 0
                || (species == AI_SPECIES_HUMAN && scriptHuman)
                || (species == actor->species);
            if (matches && actor->Physics.bIsAlive && !actor->delayedDeath)
                ++matchingActors;
        }
        if (DB_IsT4CoopSession() && level.time - t4LastZombieSpeciesCountLogTime >= 5000)
        {
            Com_Printf(CON_CHANNEL_SERVER,
                "T4 actor species query: teamFlags 0x%x species %d returned %d; inUse %d alive %d positiveHealth %d zombies %d teamCounts [%d %d %d %d].\n",
                teamFlags, species, matchingActors, totalActors, livingActors, positiveHealthActors,
                zombieActors, actorsByTeam[0], actorsByTeam[1], actorsByTeam[2], actorsByTeam[3]);
            t4LastZombieSpeciesCountLogTime = level.time;
        }

        Scr_MakeArray();
        for (actor_s *actor = Actor_FirstActor(teamFlags); actor; actor = Actor_NextActor(actor, teamFlags))
        {
            if (!actor->ent || !actor->sentient || !actor->Physics.bIsAlive || actor->delayedDeath)
                continue;

            const bool scriptHuman = actor->species == AI_SPECIES_HUMAN
                || actor->species == AI_SPECIES_ZOMBIE;
            const bool matches = species < 0
                || (species == AI_SPECIES_HUMAN && scriptHuman)
                || (species == actor->species);
            if (!matches)
                continue;

            Scr_AddEntity(actor->ent);
            Scr_AddArray();
        }
    }
#else
    void T4Coop_GetAISpeciesArray()
    {
        T4Coop_UnsupportedActorQuery();
    }
#endif

    void T4Coop_GetSpawnerArray()
    {
        if (Scr_GetNumParam() != 0)
        {
            Scr_Error("cannot call getspawnerarray with parameters");
            return;
        }

        // Match the retail entity-backed query: actor spawners are active
        // actor_* entities with WaW's ET_ACTOR_SPAWNER value. IW3 aliases
        // nearby numeric values to event types, so validate the classname.
        constexpr int T4_ET_ACTOR_SPAWNER = 0x12;
        Scr_MakeArray();
        const int entityCount = level.num_entities < MAX_GENTITIES ? level.num_entities : MAX_GENTITIES;
        for (int i = 0; i < entityCount; ++i)
        {
            gentity_s *ent = &g_entities[i];
            if (!ent->r.inuse || static_cast<int>(ent->s.eType) != T4_ET_ACTOR_SPAWNER || !ent->classname)
                continue;
            const char *classname = SL_ConvertToString(ent->classname);
            if (!classname || strncmp(classname, "actor_", 6u))
                continue;
            Scr_AddEntity(ent);
            Scr_AddArray();
        }
    }

    void T4Coop_GetAllVehicleNodes()
    {
        // The existing vehicle-path registry and its CLASS_NUM_VEHICLENODE
        // objects are SP-only in this build. Nacht's vehicle setup still
        // calls this query, so preserve the native's empty result when this
        // map has no path-node entities; fail explicitly if one is present.
        const int entityCount = level.num_entities < MAX_GENTITIES ? level.num_entities : MAX_GENTITIES;
        for (int i = 0; i < entityCount; ++i)
        {
            const gentity_s *ent = &g_entities[i];
            if (!ent->r.inuse || !ent->classname)
                continue;
            const char *classname = SL_ConvertToString(ent->classname);
            if (classname && (!I_stricmp(classname, "info_vehicle_node")
                || !I_stricmp(classname, "info_vehicle_node_rotate")))
            {
                Scr_Error("getallvehiclenodes found WaW vehicle path nodes, but the MP vehicle-path registry is not integrated");
                return;
            }
        }
        Scr_MakeArray();
    }

#if defined(KISAK_T4_ACTOR_RUNTIME)
    void T4Coop_GetAIArray()
    {
        int teamFlags = 0;
        for (int i = 0; i < Scr_GetNumParam(); ++i)
        {
            const char *team = Scr_GetString(i);
            if (!I_stricmp(team, "axis"))
                teamFlags |= 1 << 1;
            else if (!I_stricmp(team, "allies"))
                teamFlags |= 1 << 2;
            else if (!I_stricmp(team, "neutral"))
                teamFlags |= 1 << 3;
            else if (!I_stricmp(team, "all"))
                teamFlags |= (1 << 1) | (1 << 2) | (1 << 3);
            else
            {
                Scr_Error(va("unknown team '%s' in getaiarray (should be axis, allies, neutral, or all)", team));
                return;
            }
        }
        if (!teamFlags)
            teamFlags = (1 << 1) | (1 << 2) | (1 << 3);

        Scr_MakeArray();
        for (actor_s *actor = Actor_FirstActor(teamFlags); actor; actor = Actor_NextActor(actor, teamFlags))
        {
            if (!actor->ent || !actor->sentient || !actor->Physics.bIsAlive || actor->delayedDeath)
                continue;
            Scr_AddEntity(actor->ent);
            Scr_AddArray();
        }
    }
#else
    void T4Coop_GetAIArray()
    {
        T4Coop_UnsupportedActorQuery();
    }
#endif

#if defined(KISAK_T4_ACTOR_RUNTIME)
    // CoD4 getaiarray and WaW's getaiarray share the same MP actor/sentient
    // pool. Keep the IW3 filter here so zombies and other non-human species
    // do not leak into CoD4 helicopter and campaign target searches.
    void IW3Shared_GetAIArray()
    {
        int teamFlags = 0;
        for (int param = 0; param < Scr_GetNumParam(); ++param)
        {
            const char *teamName = Scr_GetString(param);
            if (!I_stricmp(teamName, "axis"))
                teamFlags |= 1 << 1;
            else if (!I_stricmp(teamName, "allies"))
                teamFlags |= 1 << 2;
            else if (!I_stricmp(teamName, "neutral"))
                teamFlags |= 1 << (DB_IsIW4CampaignSession() ? TEAM_FREE : TEAM_SPECTATOR);
            else if (DB_IsIW4CampaignSession() && !I_stricmp(teamName, "team3"))
                // IW4 distinguishes unassigned/neutral actors from its third
                // combat team. The shared MP enum uses TEAM_FREE for the
                // former and TEAM_SPECTATOR's numeric slot for the latter.
                teamFlags |= 1 << TEAM_SPECTATOR;
            else if (!I_stricmp(teamName, "all"))
                teamFlags |= DB_IsIW4CampaignSession()
                    ? (1 << TEAM_FREE) | (1 << TEAM_AXIS) | (1 << TEAM_ALLIES) | (1 << TEAM_SPECTATOR)
                    : (1 << TEAM_AXIS) | (1 << TEAM_ALLIES) | (1 << TEAM_SPECTATOR);
            else
            {
                Scr_Error(va("unknown team '%s' in getaiarray (should be axis, allies, neutral, or all)", teamName));
                return;
            }
        }
        if (!teamFlags)
            teamFlags = DB_IsIW4CampaignSession()
                ? (1 << TEAM_FREE) | (1 << TEAM_AXIS) | (1 << TEAM_ALLIES) | (1 << TEAM_SPECTATOR)
                : (1 << TEAM_AXIS) | (1 << TEAM_ALLIES) | (1 << TEAM_SPECTATOR);

        Scr_MakeArray();
        for (actor_s *actor = Actor_FirstActor(teamFlags); actor; actor = Actor_NextActor(actor, teamFlags))
        {
            if (!actor->ent || !actor->sentient || !actor->Physics.bIsAlive || actor->delayedDeath
                || actor->species != AI_SPECIES_HUMAN)
                continue;

            Scr_AddEntity(actor->ent);
            Scr_AddArray();
        }
    }

    // IW4's getAICount uses the same team/species population as the actor
    // system's getaiarray helpers, but returns only its live population size.
    // MW2 combat_utility.gsc calls this with an actor team, and other IW5
    // scripts also use the no-argument form for the whole AI population.
    void IW4Campaign_GetAICount()
    {
        const int parameterCount = Scr_GetNumParam();
        if (parameterCount > 2)
        {
            Scr_Error("getAICount accepts an optional team and species");
            return;
        }

        int teamFlags = (1 << 1) | (1 << 2) | (1 << 3);
        if (parameterCount > 0)
        {
            teamFlags = 0;
            const char *teamName = Scr_GetString(0);
            if (!I_stricmp(teamName, "axis"))
                teamFlags = 1 << 1;
            else if (!I_stricmp(teamName, "allies"))
                teamFlags = 1 << 2;
            else if (!I_stricmp(teamName, "neutral"))
                teamFlags = 1 << 3;
            else if (!I_stricmp(teamName, "bad_guys"))
                teamFlags = (1 << 1) | (1 << 3);
            else if (!I_stricmp(teamName, "all"))
                teamFlags = (1 << 1) | (1 << 2) | (1 << 3);
            else
            {
                Scr_ParamError(0, "unknown team in getAICount (should be axis, allies, neutral, bad_guys, or all)");
                return;
            }
        }

        int speciesFilter = -1;
        if (parameterCount > 1)
        {
            const char *speciesName = Scr_GetString(1);
            if (I_stricmp(speciesName, "all"))
            {
                speciesFilter = -2;
                for (int species = 0; species < MAX_AI_SPECIES; ++species)
                {
                    const char *registeredName = g_AISpeciesNames[species]
                        ? SL_ConvertToString(*g_AISpeciesNames[species]) : nullptr;
                    if (registeredName && !I_stricmp(speciesName, registeredName))
                    {
                        speciesFilter = species;
                        break;
                    }
                }
                if (speciesFilter == -2)
                {
                    Scr_ParamError(1, "unknown species in getAICount");
                    return;
                }
            }
        }

        int count = 0;
        for (actor_s *actor = Actor_FirstActor(teamFlags); actor; actor = Actor_NextActor(actor, teamFlags))
        {
            if (!actor->ent || !actor->sentient || !actor->Physics.bIsAlive || actor->delayedDeath)
                continue;
            if (speciesFilter >= 0 && static_cast<int>(actor->species) != speciesFilter)
                continue;
            ++count;
        }
        Scr_AddInt(count);
    }
#endif

    void T4Coop_GetAllNodes()
    {
        if (Scr_GetNumParam() != 0)
        {
            Scr_Error("cannot call getallnodes with parameters");
            return;
        }

        const T4OatMapProviderView *mapView = DB_T4OatGetMapProviderView();
        if (!mapView || mapView->gameWorldSpAssetName.empty()
            || (mapView->pathNodeCount && !mapView->pathNodes)
            || mapView->pathNodeCount > 8192)
        {
            Scr_Error("getallnodes requires valid retail WaW GameWorldSp path data");
            return;
        }

#ifdef KISAK_UNIFIED_RUNTIME
        if (!T4Path_Get())
        {
            std::string error;
            if (!T4Path_Init(error))
            {
                Scr_Error(va("could not initialize the WaW path graph: %s", error.c_str()));
                return;
            }
            const PathData *path = T4Path_Get();
            Com_Printf(CON_CHANNEL_SERVER, "T4 path graph: %u nodes, %u chain nodes, %d visibility bytes, %d tree nodes copied into owned gameplay storage.\n",
                path->nodeCount, path->chainNodeCount, path->visBytes, path->nodeTreeCount);
        }
#endif
        Scr_MakeArray();
        for (uint32_t nodeIndex = 0; nodeIndex < mapView->pathNodeCount; ++nodeIndex)
        {
            Scr_AddEntityNum(nodeIndex, CLASS_NUM_PATHNODE);
            Scr_AddArray();
        }
        Com_Printf(CON_CHANNEL_SERVER, "T4 co-op path data: GetAllNodes returned %u retail path nodes from %s.\n",
            mapView->pathNodeCount, mapView->gameWorldSpAssetName.c_str());
    }

    void T4Coop_GeneratePath()
    {
        const int parameterCount = Scr_GetNumParam();
        if (parameterCount < 3 || parameterCount > 4)
        {
            Scr_Error("generatepath requires from, to, team, and an optional best-effort distance");
            return;
        }

        float from[3], to[3];
        Scr_GetVector(0, from);
        Scr_GetVector(1, to);
        PathData *path = T4Path_Get();
        if (!path || !path->nodes || !path->nodeCount || path->nodeCount > 8192)
        {
            Scr_MakeArray();
            return;
        }

        auto distanceSquared = [](const float *a, const float *b)
        {
            const float x = a[0] - b[0];
            const float y = a[1] - b[1];
            const float z = a[2] - b[2];
            return x * x + y * y + z * z;
        };
        uint32_t start = 0, goal = 0;
        float startDistance = (std::numeric_limits<float>::max)();
        float goalDistance = (std::numeric_limits<float>::max)();
        for (uint32_t i = 0; i < path->nodeCount; ++i)
        {
            const pathnode_t &node = path->nodes[i];
            if (node.constant.type == NODE_BADNODE || !std::isfinite(node.constant.vOrigin[0])
                || !std::isfinite(node.constant.vOrigin[1]) || !std::isfinite(node.constant.vOrigin[2]))
                continue;
            const float fromDistance = distanceSquared(node.constant.vOrigin, from);
            const float toDistance = distanceSquared(node.constant.vOrigin, to);
            if (fromDistance < startDistance)
            {
                startDistance = fromDistance;
                start = i;
            }
            if (toDistance < goalDistance)
            {
                goalDistance = toDistance;
                goal = i;
            }
        }

        constexpr float kUnreachable = (std::numeric_limits<float>::max)();
        std::vector<float> costs(path->nodeCount, kUnreachable);
        std::vector<uint32_t> previous(path->nodeCount, UINT32_MAX);
        using QueueEntry = std::pair<float, uint32_t>;
        std::priority_queue<QueueEntry, std::vector<QueueEntry>, std::greater<QueueEntry>> open;
        costs[start] = 0.0f;
        open.emplace(0.0f, start);
        while (!open.empty())
        {
            const auto [cost, nodeIndex] = open.top();
            open.pop();
            if (cost != costs[nodeIndex])
                continue;
            if (nodeIndex == goal)
                break;

            const pathnode_t &node = path->nodes[nodeIndex];
            const uint32_t linkCount = node.dynamic.wLinkCount < node.constant.totalLinkCount
                ? node.dynamic.wLinkCount : node.constant.totalLinkCount;
            for (uint32_t i = 0; i < linkCount; ++i)
            {
                const pathlink_s &link = node.constant.Links[i];
                if (link.nodeNum >= path->nodeCount || !std::isfinite(link.fDist) || link.fDist < 0.0f)
                    continue;
                const float nextCost = cost + (link.fDist > 1.0f ? link.fDist : 1.0f);
                if (nextCost >= costs[link.nodeNum])
                    continue;
                costs[link.nodeNum] = nextCost;
                previous[link.nodeNum] = nodeIndex;
                open.emplace(nextCost, link.nodeNum);
            }
        }

        if (costs[goal] == kUnreachable)
        {
            Scr_MakeArray();
            return;
        }
        std::vector<uint32_t> nodePath;
        for (uint32_t node = goal; node != UINT32_MAX; node = previous[node])
        {
            nodePath.push_back(node);
            if (node == start)
                break;
        }
        if (nodePath.empty() || nodePath.back() != start)
        {
            Scr_MakeArray();
            return;
        }
        std::reverse(nodePath.begin(), nodePath.end());
        Scr_MakeArray();
        for (const uint32_t node : nodePath)
        {
            Scr_AddEntityNum(node, CLASS_NUM_PATHNODE);
            Scr_AddArray();
        }
    }

    bool T4Coop_GetPathNodeStringField(const pathnode_t &node, const uint32_t fieldOffset, uint16_t &value)
    {
        switch (fieldOffset)
        {
        case 0: value = node.constant.targetname; return true;
        case 1: value = node.constant.target; return true;
        case 2: value = node.constant.animscript; return true;
        case 3: value = node.constant.script_linkName; return true;
        case 4: value = node.constant.script_noteworthy; return true;
        default: return false;
        }
    }

    int T4Coop_FindPathNode(const uint32_t stringId, const char *fieldName, const bool addArray)
    {
        const int fieldOffset = Scr_GetOffset(CLASS_NUM_PATHNODE, fieldName);
        if (fieldOffset < 0)
        {
            Scr_ParamError(1, va("key '%s' does not internally belong to nodes", fieldName));
            return 0;
        }
        if (fieldOffset > 4)
        {
            Scr_ParamError(1, "key is not internally a string");
            return 0;
        }

        const char *searchValue = SL_ConvertToString(stringId);
        if (!searchValue)
        {
            Scr_ParamError(0, "node search value is not a valid string");
            return 0;
        }

        const T4OatMapProviderView *mapView = DB_T4OatGetMapProviderView();
        if (!mapView || mapView->gameWorldSpAssetName.empty()
            || (mapView->pathNodeCount && !mapView->pathNodes)
            || mapView->pathNodeCount > 8192)
        {
            Scr_Error("pathnode lookup requires valid retail WaW GameWorldSp path data");
            return 0;
        }

#ifdef KISAK_UNIFIED_RUNTIME
        if (!T4Path_Get())
        {
            std::string error;
            if (!T4Path_Init(error))
            {
                Scr_Error(va("could not initialize the WaW path graph: %s", error.c_str()));
                return 0;
            }
        }
        const auto *nodes = T4Path_Get()->nodes;
#else
        const auto *nodes = static_cast<const pathnode_t *>(mapView->pathNodes);
#endif
        uint32_t matches = 0;
        uint32_t firstMatch = 0;
        if (addArray)
            Scr_MakeArray();

        for (uint32_t nodeIndex = 0; nodeIndex < mapView->pathNodeCount; ++nodeIndex)
        {
            uint16_t sourceString = 0;
            if (!T4Coop_GetPathNodeStringField(nodes[nodeIndex], static_cast<uint32_t>(fieldOffset), sourceString)
                || !sourceString)
                continue;

            const char *nodeValue = nullptr;
#ifdef KISAK_UNIFIED_RUNTIME
            nodeValue = SL_ConvertToString(sourceString);
            if (!nodeValue)
#else
            if (!DB_T4OatGetPathNodeScriptString(sourceString, &nodeValue) || !nodeValue)
#endif
            {
                Scr_Error(va("WaW pathnode %u references invalid script string %u", nodeIndex, sourceString));
                return 0;
            }
            if (strcmp(searchValue, nodeValue))
                continue;

            if (!matches)
                firstMatch = nodeIndex;
            ++matches;
            if (addArray)
            {
                Scr_AddEntityNum(nodeIndex, CLASS_NUM_PATHNODE);
                Scr_AddArray();
            }
        }

        if (addArray)
        {
            Com_Printf(CON_CHANNEL_SERVER, "T4 co-op path data: GetNodeArray('%s', '%s') returned %u retail path nodes.\n",
                searchValue, fieldName, matches);
        }
        else if (matches > 1)
        {
            Scr_Error("getnode used with more than one node");
            return 0;
        }
        else if (matches == 1)
        {
            Scr_AddEntityNum(firstMatch, CLASS_NUM_PATHNODE);
        }
        return static_cast<int>(matches);
    }

    void T4Coop_GetNode()
    {
        T4Coop_FindPathNode(Scr_GetConstString(0), Scr_GetString(1), false);
    }

    void T4Coop_GetNodeArray()
    {
        T4Coop_FindPathNode(Scr_GetConstString(0), Scr_GetString(1), true);
    }

    void T4Coop_IsSentient()
    {
        if (Scr_GetNumParam() != 1)
            Scr_ParamError(0, "issentient [entity]");
        gentity_s *ent = Scr_GetEntity(0);
        Scr_AddBool(ent && ent->sentient != nullptr);
    }

    sentient_s *T4Coop_GetMethodSentient(scr_entref_t entref)
    {
        if (entref.entnum >= MAX_GENTITIES || !g_entities[entref.entnum].sentient)
        {
            Scr_Error(va("WaW sentient method requires a sentient entity (entity %u)", entref.entnum));
            return nullptr;
        }
        return g_entities[entref.entnum].sentient;
    }

    void T4Coop_SetThreatBiasGroup(scr_entref_t entref)
    {
        sentient_s *sentient = T4Coop_GetMethodSentient(entref);
        if (!sentient)
            return;

        if (Scr_GetNumParam() == 1)
        {
            const uint32_t groupName = Scr_GetConstString(0);
            const int groupIndex = T4Coop_FindThreatBiasGroup(groupName);
            if (groupIndex < 0)
            {
                Scr_Error(va("Invalid threat bias group '%s'.\n", Scr_GetString(0)));
                return;
            }
            sentient->iThreatBiasGroupIndex = groupIndex;
            if (Dvar_GetBool("iw3_campaign_splitScreenDiagnostics"))
            Com_Printf(CON_CHANNEL_SERVER,
                "Campaign sentient: entity %u assigned threat-bias group '%s' (index %d).\n",
                entref.entnum, SL_ConvertToString(groupName), groupIndex);
        }
        else
        {
            // Match KisakCOD SP: a call without exactly one group selects the
            // unnamed/default group.
            sentient->iThreatBiasGroupIndex = 0;
        }
    }

    void T4Coop_GetThreatBiasGroup(scr_entref_t entref)
    {
        sentient_s *sentient = T4Coop_GetMethodSentient(entref);
        if (!sentient)
            return;

        const int groupIndex = sentient->iThreatBiasGroupIndex;
        if (groupIndex <= 0 || groupIndex >= s_t4ThreatBias.threatGroupCount)
            Scr_AddString("");
        else
            Scr_AddString(SL_ConvertToString(s_t4ThreatBias.groupName[groupIndex]));
    }

    void T4Coop_FindPath()
    {
#if defined(KISAK_T4_ACTOR_RUNTIME)
        float start[3];
        float goal[3];
        Scr_GetVector(0, start);
        Scr_GetVector(1, goal);

        // WaW findpath is a query over the authored path graph. Keep its
        // temporary route private, as the retail handler does, and use the
        // shared campaign path search rather than mutating any actor path.
        path_t route;
        Path_Begin(&route);
        Scr_AddBool(Path_FindPath(&route, TEAM_FREE, start, goal, true) != 0, SCRIPTINSTANCE_SERVER);
#else
        Scr_Error("WaW findpath requires the campaign navigation runtime");
#endif
    }

    void T4Coop_UnsupportedActorSpawn(scr_entref_t)
    {
        Scr_Error("WaW actor spawning is unavailable until the co-op actor system is implemented");
    }

#if defined(KISAK_T4_ACTOR_RUNTIME)
    void T4Coop_SpawnActorFromSpawner(scr_entref_t entref, enumForceSpawn forceSpawn, const char *methodName)
    {
        gentity_s *spawner = GetEntity(entref);
        constexpr int T4_ET_ACTOR_SPAWNER = 0x12;
        if (static_cast<int>(spawner->s.eType) != T4_ET_ACTOR_SPAWNER)
        {
            const char *targetname = spawner->targetname
                ? SL_ConvertToString(spawner->targetname, SCRIPTINSTANCE_SERVER) : "<unnamed>";
            const char *classname = spawner->classname
                ? SL_ConvertToString(spawner->classname, SCRIPTINSTANCE_SERVER) : "<unnamed>";
            Scr_Error(va(
                "%s can only be called on actor spawners\nattempted to call %s on entity with name '%s' of type '%s' at (%.0f %.0f %.0f)",
                methodName, methodName, targetname, classname,
                spawner->r.currentOrigin[0], spawner->r.currentOrigin[1], spawner->r.currentOrigin[2]));
            return;
        }

        // Match the WaW SP dospawn/StalingradSpawn contract: optional enemy
        // knowledge flag and targetname, shared one-spawn-per-server-frame
        // cooldown, and an entity result only when SpawnActor succeeds.
        if (spawner->item[0].clipAmmoCount < level.time)
        {
            const int paramCount = Scr_GetNumParam();
            const int getEnemyInfo = paramCount == 0 || Scr_GetInt(0) == 0;
            unsigned int targetname = 0;
            if (paramCount >= 2)
                targetname = Scr_GetConstString(1);

            static unsigned int loggedAttempts = 0;
            const dvar_s *actorStartupDiagnostics = DB_IsIW3CampaignSession()
                ? Dvar_FindVar("iw3_campaignActorStartupDiagnostics") : nullptr;
            const bool logAttempt = actorStartupDiagnostics
                && actorStartupDiagnostics->type == DVAR_TYPE_BOOL
                && actorStartupDiagnostics->current.enabled
                && loggedAttempts < 4;
            if (logAttempt)
            {
                ++loggedAttempts;
                const char *spawnerName = spawner->targetname
                    ? SL_ConvertToString(spawner->targetname, SCRIPTINSTANCE_SERVER) : "<unnamed>";
                Com_Printf(CON_CHANNEL_SERVER,
                    "T4 co-op actor spawn attempt %u via %s from '%s' at [%.1f %.1f %.1f] (%s, enemyInfo=%d).\n",
                    loggedAttempts, methodName, spawnerName,
                    spawner->r.currentOrigin[0], spawner->r.currentOrigin[1], spawner->r.currentOrigin[2],
                    forceSpawn == FORCE_SPAWN ? "force" : "visibility/telefrag checked", getEnemyInfo);
            }

            gentity_s *actor = SpawnActor(spawner, targetname, forceSpawn, getEnemyInfo);
            if (actor)
            {
                spawner->item[0].clipAmmoCount = level.time;
                Scr_AddEntity(actor);
                if (logAttempt)
                    Com_Printf(CON_CHANNEL_SERVER,
                        "T4 co-op actor spawned: entity %u class '%s' species %d at [%.1f %.1f %.1f].\n",
                        actor->s.number,
                        actor->classname ? SL_ConvertToString(actor->classname, SCRIPTINSTANCE_SERVER) : "<unnamed>",
                        actor->actor ? static_cast<int>(actor->actor->species) : -1,
                        actor->r.currentOrigin[0], actor->r.currentOrigin[1], actor->r.currentOrigin[2]);
            }
            else if (logAttempt)
                Com_Printf(CON_CHANNEL_SERVER, "T4 co-op actor spawn attempt %u via %s returned no actor.\n",
                    loggedAttempts, methodName);
        }
    }

    void IW3Campaign_SpawnShouldRetry(scr_entref_t entref)
    {
        Scr_AddBool(CampaignSpawnShouldRetry(GetEntity(entref)));
    }

    void IW3Campaign_SpawnSetPending(scr_entref_t entref)
    {
        Scr_AddBool(CampaignSpawnSetPending(GetEntity(entref), Scr_GetInt(0) != 0));
    }

    void T4Coop_DoSpawn(scr_entref_t entref)
    {
        T4Coop_SpawnActorFromSpawner(entref, CHECK_SPAWN, "dospawn");
    }

    void T4Coop_StalingradSpawn(scr_entref_t entref)
    {
        T4Coop_SpawnActorFromSpawner(entref, FORCE_SPAWN, "stalingradspawn");
    }
#endif

    void T4Coop_SetSpawnerTeam(scr_entref_t entref)
    {
        gentity_s *ent = GetEntity(entref);
        constexpr int T4_ET_ACTOR_SPAWNER = 0x12;
        const char *classname = ent->classname ? SL_ConvertToString(ent->classname) : nullptr;
        if (static_cast<int>(ent->s.eType) != T4_ET_ACTOR_SPAWNER
            || !classname || I_strnicmp(classname, "actor_", 6))
        {
            Scr_Error("setspawnerteam can only be applied to AI spawners");
            return;
        }

        const char *team = Scr_GetString(0);
        if (!I_stricmp(team, "axis"))
            ent->item[0].ammoCount = 1;
        else if (!I_stricmp(team, "allies"))
            ent->item[0].ammoCount = 2;
        else if (!I_stricmp(team, "neutral"))
            ent->item[0].ammoCount = 3;
        else
            Scr_ParamError(0, va("unknown team '%s', should be axis, allies, or neutral", team));
    }

    void T4Coop_GetEntNum(scr_entref_t entref)
    {
        Scr_AddInt(entref.entnum);
    }

    void T4Coop_GetPathNodeNumber(scr_entref_t entref)
    {
        PathData *path = T4Path_Get();
        if (entref.classnum != CLASS_NUM_PATHNODE || !path || entref.entnum < 0
            || static_cast<uint32_t>(entref.entnum) >= path->nodeCount)
        {
            Scr_ObjectError("getnodenumber requires a valid WaW path node");
            return;
        }
        Scr_AddInt(entref.entnum);
    }

    void T4Coop_GetLinkedPathNodes(scr_entref_t entref)
    {
        if (Scr_GetNumParam() != 0)
        {
            Scr_Error("getlinkednodes does not accept parameters");
            return;
        }
        PathData *path = T4Path_Get();
        if (entref.classnum != CLASS_NUM_PATHNODE || !path || entref.entnum < 0
            || static_cast<uint32_t>(entref.entnum) >= path->nodeCount || !path->nodes)
        {
            Scr_ObjectError("getlinkednodes requires a valid WaW path node");
            return;
        }

        const pathnode_t &node = path->nodes[entref.entnum];
        const uint32_t linkCount = node.dynamic.wLinkCount < node.constant.totalLinkCount
            ? node.dynamic.wLinkCount : node.constant.totalLinkCount;
        Scr_MakeArray();
        for (uint32_t i = 0; i < linkCount; ++i)
        {
            const uint32_t linkedNode = node.constant.Links[i].nodeNum;
            if (linkedNode >= path->nodeCount)
                continue;
            Scr_AddEntityNum(linkedNode, CLASS_NUM_PATHNODE);
            Scr_AddArray();
        }
    }

    void T4Coop_EqOn(scr_entref_t entref)
    {
        gentity_s *ent = GetEntity(entref);
        auto &flags = ent->client ? ent->client->ps.eFlags : ent->s.lerp.eFlags;
        flags &= ~T4_EF_NO_EQ;
    }

    void T4Coop_EqOff(scr_entref_t entref)
    {
        gentity_s *ent = GetEntity(entref);
        auto &flags = ent->client ? ent->client->ps.eFlags : ent->s.lerp.eFlags;
        flags |= T4_EF_NO_EQ;
    }

    void T4Coop_HasEq(scr_entref_t entref)
    {
        const gentity_s *ent = GetEntity(entref);
        const auto flags = ent->client ? ent->client->ps.eFlags : ent->s.lerp.eFlags;
        Scr_AddBool((flags & T4_EF_NO_EQ) == 0);
    }

#if defined(KISAK_T4_ACTOR_RUNTIME)
    void T4Coop_StartTanning(scr_entref_t entref)
    {
        gentity_s *ent = GetEntity(entref);
        if (ent->actor)
        {
            // BO1 sets the separate eFlags2 tanning bit. IW3's network entity
            // ABI has no eFlags2 field, so keep this actor-only state in the
            // extension rather than aliasing an unrelated replicated flag.
            T4Actor_GetScriptExtension(ent->actor)->bTanning = true;
        }
    }

    void T4Coop_TrackScriptState(scr_entref_t entref)
    {
        actor_s *actor = Actor_Get(entref);
        if (Scr_GetNumParam() != 2)
        {
            Scr_Error("trackScriptState requires a state name and a reason for the transition");
            return;
        }
        const auto state = Scr_GetConstString(0);
        const auto reason = Scr_GetConstString(1);
        Scr_SetString(&actor->lastScriptState, actor->scriptState);
        Scr_SetString(&actor->scriptState, state);
        Scr_SetString(&actor->stateChangeReason, reason);
        if (state == actor->lastScriptState)
            Scr_Error(va("trackScriptState did not transition from '%s'", SL_ConvertToString(state)));
    }
#endif

    // WaW's player_flag_* helpers are GSC functions written with entity-method
    // syntax in retail scripts. Kisak's method linker resolves that syntax as
    // an engine method, so preserve the helper's actual script state and notify
    // behavior here instead of allowing those calls to hit the unresolved trap.
    uint32_t T4Coop_GetPlayerFlagArray(gentity_s *player, bool create, const char *fieldName)
    {
        if (!player || !player->client)
        {
            Scr_Error("WaW player flag method called on a non-player entity");
            return 0;
        }

        const uint32_t entId = Scr_GetEntityId(static_cast<uint32_t>(player - g_entities), CLASS_NUM_ENTITY);
        // Script field opcodes use canonical IDs. Keep native-created arrays
        // in that same namespace for both the gameplay flags and WaW's
        // assertion lock mirror.
        const uint32_t canonicalFieldName = SL_GetCanonicalString(fieldName);
        uint32_t fieldId = FindVariable(entId, canonicalFieldName);
        if (!fieldId && create)
        {
            fieldId = GetNewVariable(entId, canonicalFieldName);
            VariableValue value{};
            value.type = VAR_POINTER;
            value.u.pointerValue = Scr_AllocArray();
            SetNewVariableValue(fieldId, &value);
        }
        if (!fieldId)
            return 0;
        if (GetValueType(fieldId) != VAR_POINTER)
        {
            Scr_Error("WaW player flag state must be an array");
            return 0;
        }

        const uint32_t arrayId = GetVariableValueAddress(fieldId)->u.pointerValue;
        if (!arrayId || GetObjectType(arrayId) != VAR_ARRAY)
        {
            Scr_Error("WaW player flag state must be an array");
            return 0;
        }
        return arrayId;
    }

    void T4Coop_PlayerFlagInit(scr_entref_t entref)
    {
        if (!Scr_GetNumParam())
        {
            Scr_Error("USAGE: player_flag_init( <flag> )");
            return;
        }
        gentity_s *player = GetPlayerEntity(entref);
        const uint32_t flagName = Scr_GetConstString(0);
        const uint32_t flags = T4Coop_GetPlayerFlagArray(player, true, "flag");
        const uint32_t locks = T4Coop_GetPlayerFlagArray(player, true, "flags_lock");
        if (!flags || !locks)
            return;
        if (FindVariable(flags, flagName))
        {
            Scr_Error(va("Attempt to reinitialize existing message: %s", SL_ConvertToString(flagName)));
            return;
        }

        const uint32_t flagEntry = GetNewVariable(flags, flagName);
        const uint32_t lockEntry = GetNewVariable(locks, flagName);
        VariableValue initialValue{};
        initialValue.type = VAR_INTEGER;
        initialValue.u.intValue = 0;
        SetNewVariableValue(flagEntry, &initialValue);
        SetNewVariableValue(lockEntry, &initialValue);
    }

    void T4Coop_PlayerFlagWrite(scr_entref_t entref, bool set)
    {
        if (!Scr_GetNumParam())
        {
            Scr_Error(set ? "USAGE: player_flag_set( <flag> )" : "USAGE: player_flag_clear( <flag> )");
            return;
        }
        gentity_s *player = GetPlayerEntity(entref);
        const uint32_t flagName = Scr_GetConstString(0);
        const uint32_t flags = T4Coop_GetPlayerFlagArray(player, false, "flag");
        const uint32_t locks = T4Coop_GetPlayerFlagArray(player, false, "flags_lock");
        if (!flags)
            return;

        const uint32_t entry = FindVariable(flags, flagName);
        const uint32_t lockEntry = locks ? FindVariable(locks, flagName) : 0;
        if (!entry)
        {
            Scr_Error(va("Attempt to update uninitialized player flag: %s", SL_ConvertToString(flagName)));
            return;
        }

        VariableValue value{};
        value.type = VAR_INTEGER;
        value.u.intValue = set ? 1 : 0;
        SetVariableValue(entry, &value);
        // The retail scripts update flags_lock only inside assertion-only
        // blocks. Keep an existing mirror synchronized, but never let stale
        // diagnostic state suppress the actual gameplay flag transition.
        if (lockEntry)
            SetVariableValue(lockEntry, &value);

        Scr_Notify(player, static_cast<uint16_t>(flagName), 0);
    }

    void T4Coop_PlayerFlagSet(scr_entref_t entref)
    {
        T4Coop_PlayerFlagWrite(entref, true);
    }

    void T4Coop_PlayerFlagClear(scr_entref_t entref)
    {
        T4Coop_PlayerFlagWrite(entref, false);
    }

    void T4Coop_PlayerFlag(scr_entref_t entref)
    {
        if (!Scr_GetNumParam())
        {
            Scr_Error("USAGE: player_flag( <flag> )");
            return;
        }
        gentity_s *player = GetPlayerEntity(entref);
        const uint32_t flagName = Scr_GetConstString(0);
        const uint32_t flags = T4Coop_GetPlayerFlagArray(player, false, "flag");
        if (!flags)
        {
            Scr_AddBool(false);
            return;
        }

        const uint32_t entry = FindVariable(flags, flagName);
        if (!entry)
        {
            Scr_AddBool(false);
            return;
        }
        VariableValue value = Scr_EvalVariable(entry);
        if (value.type == VAR_UNDEFINED)
        {
            Scr_AddBool(false);
        }
        else
        {
            Scr_CastBool(&value);
            Scr_AddBool(value.u.intValue != 0);
        }
        RemoveRefToValue(&value);
    }

    void T4Coop_GetTurretOwner(scr_entref_t entref)
    {
        gentity_s *ent = GetEntity(entref);
        if (!ent->pTurretInfo)
        {
            Scr_Error(va("entity type '%s' is not a turret", SL_ConvertToString(ent->classname)));
            return;
        }
        if (ent->active)
            Scr_AddEntity(ent->r.ownerNum.isDefined() ? ent->r.ownerNum.ent() : &g_entities[ENTITYNUM_NONE]);
    }

    void Campaign_SetStance(scr_entref_t entref)
    {
        gentity_s *ent = GetPlayerEntity(entref);
        const unsigned int stance = Scr_GetConstString(0);
        playerState_s *ps = &ent->client->ps;
        if (stance == scr_const.stand)
        {
            ps->pm_flags &= ~(PMF_PRONE | PMF_DUCKED);
            ps->viewHeightTarget = 60;
            G_AddEvent(ent, EV_STANCE_FORCE_STAND, 0);
        }
        else if (stance == scr_const.crouch)
        {
            ps->pm_flags = (ps->pm_flags & ~(PMF_PRONE | PMF_DUCKED)) | PMF_DUCKED;
            ps->viewHeightTarget = 40;
            G_AddEvent(ent, EV_STANCE_FORCE_CROUCH, 0);
        }
        else if (stance == scr_const.prone)
        {
            if (!(ps->pm_flags & PMF_PRONE))
                ps->proneDirection = ps->viewangles[1];
            ps->pm_flags = (ps->pm_flags & ~(PMF_PRONE | PMF_DUCKED)) | PMF_PRONE;
            ps->viewHeightTarget = 11;
            G_AddEvent(ent, EV_STANCE_FORCE_PRONE, 0);
        }
    }

    void T4Coop_StartFiring(scr_entref_t entref)
    {
        gentity_s *ent = GetEntity(entref);
        if (!ent->pTurretInfo)
        {
            Scr_Error("WaW startfiring called on a non-turret entity");
            return;
        }
        ent->pTurretInfo->flags |= TURRET_FIRING;
    }

    void T4Coop_StopFiring(scr_entref_t entref)
    {
        gentity_s *ent = GetEntity(entref);
        if (!ent->pTurretInfo)
        {
            Scr_Error("WaW stopfiring called on a non-turret entity");
            return;
        }
        ent->pTurretInfo->flags &= ~TURRET_FIRING;
    }

    void T4Coop_SetTurretIgnoreGoals(scr_entref_t entref)
    {
        gentity_s *ent = GetEntity(entref);
        if (!ent->pTurretInfo)
        {
            Scr_Error(va("entity type '%s' is not a turret", SL_ConvertToString(ent->classname)));
            return;
        }
        if (Scr_GetNumParam() != 1)
        {
            Scr_Error("USAGE: <turret> SetTurretIgnoreGoals( <ignore> )");
            return;
        }

        constexpr uint32_t TURRET_IGNORE_GOALS = 0x2000u;
        if (Scr_GetInt(0))
            ent->pTurretInfo->flags |= TURRET_IGNORE_GOALS;
        else
            ent->pTurretInfo->flags &= ~TURRET_IGNORE_GOALS;
    }

    void T4Coop_SetTurretMode(scr_entref_t entref)
    {
        gentity_s *ent = GetEntity(entref);
        if (!ent->pTurretInfo)
        {
            Scr_Error(va("entity type '%s' is not a turret", SL_ConvertToString(ent->classname)));
            return;
        }
        const char *mode = SL_ConvertToString(Scr_GetConstString(0));
        if (!strcmp(mode, "auto_ai"))
            ent->pTurretInfo->flags |= TURRET_REQUIRES_AI | TURRET_AUTO;
        else if (!strcmp(mode, "manual"))
            ent->pTurretInfo->flags &= ~(TURRET_REQUIRES_AI | TURRET_AUTO);
        else if (!strcmp(mode, "manual_ai"))
            ent->pTurretInfo->flags = (ent->pTurretInfo->flags & ~(TURRET_REQUIRES_AI | TURRET_AUTO)) | TURRET_REQUIRES_AI;
        else if (!strcmp(mode, "auto_nonai"))
            ent->pTurretInfo->flags = (ent->pTurretInfo->flags & ~(TURRET_REQUIRES_AI | TURRET_AUTO)) | TURRET_AUTO;
        else
            Scr_Error("Error setting the mode of a turret");
    }

    void T4Coop_SetTurretTargetEntity(scr_entref_t entref)
    {
        gentity_s *ent = GetEntity(entref);
        if (!ent->pTurretInfo)
        {
            Scr_Error(va("entity type '%s' is not a turret", SL_ConvertToString(ent->classname)));
            return;
        }
        gentity_s *target = Scr_GetEntity(0);
        s_t4TurretScriptState[ent->s.number].targetEntityNum = target->s.number;
        s_t4TurretScriptState[ent->s.number].hasTarget = true;
    }

    void T4Coop_ClearTurretTargetEntity(scr_entref_t entref)
    {
        gentity_s *ent = GetEntity(entref);
        if (!ent->pTurretInfo)
        {
            Scr_Error(va("entity type '%s' is not a turret", SL_ConvertToString(ent->classname)));
            return;
        }
        s_t4TurretScriptState[ent->s.number].hasTarget = false;
    }

    void T4Coop_IsFiringTurret(scr_entref_t entref)
    {
        gentity_s *ent = GetEntity(entref);
        if (!ent->pTurretInfo)
        {
            Scr_Error(va("entity type '%s' is not a turret", SL_ConvertToString(ent->classname)));
            return;
        }
        Scr_AddBool((ent->pTurretInfo->flags & TURRET_FIRING) != 0);
    }

    void T4Coop_ShootTurret(scr_entref_t entref)
    {
        gentity_s *ent = GetEntity(entref);
        if (!ent->pTurretInfo)
        {
            Scr_Error(va("entity type '%s' is not a turret", SL_ConvertToString(ent->classname)));
            return;
        }
        const T4TurretScriptState &state = s_t4TurretScriptState[ent->s.number];
        gentity_s *target = state.hasTarget && state.targetEntityNum >= 0 && state.targetEntityNum < ENTITYNUM_NONE
            ? &g_entities[state.targetEntityNum]
            : &g_entities[ENTITYNUM_NONE];
        ent->pTurretInfo->flags |= TURRET_FIRING;
        if (target->client || target == &g_entities[ENTITYNUM_NONE])
            turret_shoot_internal(ent, target);
    }

    void IW3Campaign_ShootTurret(scr_entref_t entref)
    {
        gentity_s *turret = GetEntity(entref);
        if (!turret->pTurretInfo)
        {
            Scr_Error("shootTurret must be called on a turret entity");
            return;
        }

        const T4TurretScriptState &state = s_t4TurretScriptState[turret->s.number];
        gentity_s *target = state.hasTarget && state.targetEntityNum >= 0
            && state.targetEntityNum < ENTITYNUM_NONE
            ? &g_entities[state.targetEntityNum]
            : &g_entities[ENTITYNUM_NONE];
        if (Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname"))
            && Dvar_GetInt("developer") != 0 && s_iw3CampaignTurretTraceCount < 64)
        {
            ++s_iw3CampaignTurretTraceCount;
            Com_Printf(CON_CHANNEL_SERVER,
                "Campaign autonomous turret script fire: entity=%u target=%d state=%d flags=0x%08x weapon=%u time=%d.\n",
                turret->s.number, target == &g_entities[ENTITYNUM_NONE] ? ENTITYNUM_NONE : target->s.number,
                turret->pTurretInfo->state, turret->pTurretInfo->flags, turret->s.weapon, level.time);
        }
        if (target != &g_entities[ENTITYNUM_NONE])
        {
            float muzzle[3];
            if (!G_DObjGetWorldTagPos(turret, scr_const.tag_flash, muzzle))
            {
                Scr_Error("shootTurret could not resolve turret tag_flash");
                return;
            }
            float targetPosition[3] = {
                target->r.currentOrigin[0] + (target->r.mins[0] + target->r.maxs[0]) * 0.5f,
                target->r.currentOrigin[1] + (target->r.mins[1] + target->r.maxs[1]) * 0.5f,
                target->r.currentOrigin[2] + (target->r.mins[2] + target->r.maxs[2]) * 0.5f
            };
            if (target->sentient)
                Sentient_GetEyePosition(target->sentient, targetPosition);
            float direction[3];
            Vec3Sub(targetPosition, muzzle, direction);
            float desiredAngles[3];
            vectosignedangles(direction, desiredAngles);
            desiredAngles[0] = AngleDelta(desiredAngles[0], turret->r.currentAngles[0]);
            desiredAngles[1] = AngleDelta(desiredAngles[1], turret->r.currentAngles[1]);
            desiredAngles[2] = 0.0f;
            for (int axis = 0; axis < 2; ++axis)
            {
                if (desiredAngles[axis] < turret->pTurretInfo->arcmin[axis])
                    desiredAngles[axis] = turret->pTurretInfo->arcmin[axis];
                if (desiredAngles[axis] > turret->pTurretInfo->arcmax[axis])
                    desiredAngles[axis] = turret->pTurretInfo->arcmax[axis];
            }
            turret_UpdateTargetAngles(turret, desiredAngles, 0);
            G_DObjUpdate(turret);
        }

        turret_shoot_internal(turret, &g_entities[ENTITYNUM_NONE]);
    }

    void T4Coop_MakeFakeAI(scr_entref_t entref)
    {
        gentity_s *ent = GetEntity(entref);
        if (ent->s.eType != ET_SCRIPTMOVER || !(ent->flags & FL_SUPPORTS_ANIMSCRIPTED))
        {
            Scr_Error("makeFakeAI must be applied to a script_model");
            return;
        }
        ent->r.svFlags = (ent->r.svFlags & 0xF9u) | 2u;
        ent->r.mins[0] = ent->r.mins[1] = -15.0f;
        ent->r.mins[2] = 0.0f;
        ent->r.maxs[0] = ent->r.maxs[1] = 15.0f;
        ent->r.maxs[2] = 72.0f;
        ent->r.contents |= 0x8000u;
        ent->s.surfType = 7;
        SV_LinkEntity(ent);
    }

    void T4Coop_UnsupportedTurretTarget(scr_entref_t)
    {
        Scr_Error("WaW turret target selection requires the original turret AI target state");
    }

    void IW3Campaign_GetVehicleOwner(scr_entref_t entref)
    {
        gentity_s *vehicle = GetEntity(entref);
        if (vehicle->classname != scr_const.script_vehicle)
        {
            Scr_Error(va("entity %i is not a script_vehicle\n", entref.entnum));
            return;
        }
        if (!vehicle->scr_vehicle)
        {
            Scr_Error(va("entity %i doesn't have a script_vehicle\n", entref.entnum));
            return;
        }
        if (vehicle->r.ownerNum.isDefined())
            Scr_AddEntity(vehicle->r.ownerNum.ent());
    }

    void IW3Campaign_MakeFakeAI(scr_entref_t entref)
    {
        gentity_s *ent = GetEntity(entref);
        if (ent->s.eType != ET_SCRIPTMOVER || !(ent->flags & FL_SUPPORTS_ANIMSCRIPTED))
        {
            Scr_Error("makeFakeAI must be applied to a script_model");
            return;
        }
        ent->r.svFlags = (ent->r.svFlags & 0xF9u) | 2u;
        ent->r.mins[0] = ent->r.mins[1] = -15.0f;
        ent->r.mins[2] = 0.0f;
        ent->r.maxs[0] = ent->r.maxs[1] = 15.0f;
        ent->r.maxs[2] = 72.0f;
        ent->r.contents |= 0x8000u;
        SV_LinkEntity(ent);
    }

    void IW3Campaign_DoDamage(scr_entref_t entref)
    {
        const unsigned int count = Scr_GetNumParam();
        if (count < 2 || count > 4)
        {
            Scr_Error("Usage: doDamage( <health>, <source position>, [attacker], [inflictor] )");
            return;
        }

        const float damage = Scr_GetFloat(0);
        float source[3];
        Scr_GetVector(1, source);
        if (!std::isfinite(damage)
            || static_cast<double>(damage) < (std::numeric_limits<int>::min)()
            || static_cast<double>(damage) > (std::numeric_limits<int>::max)())
        {
            Scr_ParamError(0, "damage must be finite and within integer range");
            return;
        }
        for (float component : source)
        {
            if (!std::isfinite(component))
            {
                Scr_ParamError(1, "source position must contain finite coordinates");
                return;
            }
        }

        gentity_s *attacker = count >= 3 && Scr_GetType(2) != VAR_UNDEFINED ? Scr_GetEntity(2) : nullptr;
        gentity_s *inflictor = count >= 4 && Scr_GetType(3) != VAR_UNDEFINED ? Scr_GetEntity(3) : nullptr;
        gentity_s *target = GetEntity(entref);
        const float *origin = target->client ? target->client->ps.origin : target->r.currentOrigin;
        float direction[3] = { origin[0] - source[0], origin[1] - source[1], origin[2] - source[2] };
        const bool hasDirection = Vec3Normalize(direction) != 0.0f;
        // The MP damage path dereferences direction for non-client targets,
        // while CoD4 SP legitimately passes null for a zero-length vector.
        float *dir = hasDirection || !target->client ? direction : nullptr;
        G_Damage(target, inflictor, attacker, dir, source, static_cast<int>(damage),
            DAMAGE_NOFLAG, MOD_UNKNOWN, 0xFFFFFFFF, HITLOC_HEAD, 0, 0, 0);
    }

    void IW3Campaign_EqOn(scr_entref_t entref)
    {
        gentity_s *ent = GetEntity(entref);
        if (ent->client)
            ent->client->ps.eFlags &= ~0x200000u;
        else
            ent->s.lerp.eFlags &= ~0x200000u;
    }

    void IW3Campaign_EqOff(scr_entref_t entref)
    {
        gentity_s *ent = GetEntity(entref);
        if (ent->client)
            ent->client->ps.eFlags |= 0x200000u;
        else
            ent->s.lerp.eFlags |= 0x200000u;
    }

    void T4Coop_UnlinkedScriptFunction()
    {
        Scr_Error("Execution reached a WaW script function linked to an unimplemented runtime trap");
    }

    void T4Coop_PlaySoundAtPosition()
    {
        if (Scr_GetNumParam() != 2)
        {
            Scr_Error("USAGE: PlaySoundAtPosition( <sound alias>, <origin> )");
            return;
        }

        const char *soundName = Scr_GetString(0);
        float origin[3];
        Scr_GetVector(1, origin);
        for (float component : origin)
        {
            if (!std::isfinite(component))
            {
                Scr_ParamError(1, "sound origin must contain finite coordinates");
                return;
            }
        }

        const int soundIndex = G_SoundAliasIndex(const_cast<char *>(soundName));
        gentity_s *soundEnt = G_TempEntity(origin, EV_SOUND_ALIAS);
        soundEnt->r.svFlags |= 8u;
        soundEnt->s.eventParm = soundIndex;
    }

    void T4Coop_GetDate()
    {
        if (Scr_GetNumParam() != 0)
        {
            Scr_Error("USAGE: GetDate()");
            return;
        }

        const std::time_t now = std::time(nullptr);
        std::tm localTime{};
        if (localtime_s(&localTime, &now) != 0)
        {
            Scr_Error("GetDate could not read the local system date");
            return;
        }

        char date[32]{};
        if (std::strftime(date, sizeof(date), "%b %d %Y", &localTime) == 0)
        {
            Scr_Error("GetDate could not format the local system date");
            return;
        }
        Scr_AddString(date);
    }

    void T4Coop_UnlinkedScriptMethod(scr_entref_t)
    {
        Scr_Error("Execution reached a WaW script method linked to an unimplemented runtime trap");
    }

    void T4Coop_SetVisibleToPlayer(scr_entref_t entref)
    {
        if (Scr_GetNumParam() != 1)
        {
            Scr_Error("USAGE: <entity> SetVisibleToPlayer( <player> )");
            return;
        }

        gentity_s *entity = GetEntity(entref);
        gentity_s *player = Scr_GetEntity(0);
        if (!entity || !entity->r.inuse || !player || !player->client
            || player->s.number < 0 || player->s.number >= MAX_CLIENTS)
        {
            Scr_ObjectError("SetVisibleToPlayer requires a live entity and player entity");
            return;
        }

        // Snapshot filtering treats clientMask bits as clients that must not
        // receive this entity. WaW's scripted viewhands are private to their
        // owning player, including when the co-op session later has peers.
        entity->r.clientMask[0] = -1;
        entity->r.clientMask[1] = -1;
        entity->r.clientMask[player->s.number >> 5] &= ~(1 << (player->s.number & 31));
    }

    void T4Coop_SetVisibleToAll(scr_entref_t entref)
    {
        if (Scr_GetNumParam() != 0)
        {
            Scr_Error("USAGE: <entity> SetVisibleToAll()");
            return;
        }
        gentity_s *entity = GetEntity(entref);
        if (!entity || !entity->r.inuse)
        {
            Scr_ObjectError("SetVisibleToAll requires a live entity");
            return;
        }
        entity->r.clientMask[0] = 0;
        entity->r.clientMask[1] = 0;
    }

    void T4Coop_StartFadingBlur(scr_entref_t entref)
    {
        if (Scr_GetNumParam() != 2)
        {
            Scr_Error("USAGE: <player> startfadingblur( <duration seconds>, <blur radius> )");
            return;
        }

        const float durationSeconds = Scr_GetFloat(0);
        const float blurRadius = Scr_GetFloat(1);
        if (!std::isfinite(durationSeconds) || durationSeconds < 0.0f
            || durationSeconds > static_cast<float>((std::numeric_limits<int>::max)()) / 1000.0f)
        {
            Scr_ParamError(0, "duration must be finite, nonnegative, and within millisecond range");
            return;
        }
        if (!std::isfinite(blurRadius) || blurRadius < 0.0f)
        {
            Scr_ParamError(1, "blur radius must be finite and nonnegative");
            return;
        }

        gentity_s *player = GetEntity(entref);
        if (!player || !player->client)
        {
            Scr_ObjectError("startfadingblur requires a player entity");
            return;
        }

        const int durationMilliseconds = static_cast<int>(durationSeconds * 1000.0f + 0.5f);
        SV_GameSendServerCommand(entref.entnum, SV_CMD_RELIABLE,
            va("scr_blur %i %.6g 0 1", durationMilliseconds, blurRadius));
    }

    void Campaign_SetBlur()
    {
        if (Scr_GetNumParam() != 2)
        {
            Scr_Error("USAGE: setblur( <blur radius>, <duration seconds> )");
            return;
        }

        const float blurRadius = Scr_GetFloat(0);
        const float durationSeconds = Scr_GetFloat(1);
        if (!std::isfinite(blurRadius) || blurRadius < 0.0f)
        {
            Scr_ParamError(0, "blur radius must be finite and nonnegative");
            return;
        }
        if (!std::isfinite(durationSeconds) || durationSeconds < 0.0f
            || durationSeconds > static_cast<float>((std::numeric_limits<int>::max)()) / 1000.0f)
        {
            Scr_ParamError(1, "duration must be finite, nonnegative, and within millisecond range");
            return;
        }

        const int durationMilliseconds = static_cast<int>(durationSeconds * 1000.0f + 0.5f);
        SV_GameSendServerCommand(-1, SV_CMD_RELIABLE,
            va("scr_blur %i %.6g 0 1", durationMilliseconds, blurRadius));
    }

#if defined(KISAK_T4_ACTOR_RUNTIME)
    void T4Coop_ConnectPaths(scr_entref_t entref)
    {
        if (Scr_GetNumParam() != 0)
        {
            Scr_Error("USAGE: <entity> ConnectPaths()");
            return;
        }

        gentity_s *ent = GetEntity(entref);
        if (!ent || !Path_IsDynamicBlockingEntity(ent))
        {
            static int invalidConnectPathsTraceCount = 0;
            if (invalidConnectPathsTraceCount < 16)
            {
                ++invalidConnectPathsTraceCount;
                const char *classname = ent && ent->classname
                    ? SL_ConvertToString(ent->classname, SCRIPTINSTANCE_SERVER)
                    : "<none>";
                Com_Printf(CON_CHANNEL_SERVER,
                    "T4 ConnectPaths rejected entity %d classname '%s' flags 0x%08x.\n",
                    ent ? ent->s.number : -1, classname, ent ? ent->flags : 0);
                const int frameCount = std::clamp(scrVmPub.function_count, 0, 31);
                for (int frame = 0; frame <= frameCount; ++frame)
                {
                    const char *codePos = scrVmPub.function_frame_start[frame].fs.pos;
                    if (!codePos)
                        continue;
                    char *filename = nullptr;
                    int line = 0;
                    Scr_GetFileAndLine(codePos, &filename, &line);
                    if (filename)
                        Com_Printf(CON_CHANNEL_SERVER,
                            "T4 ConnectPaths caller frame %d: %s:%d.\n", frame, filename, line);
                }
            }
            Scr_ObjectError("ConnectPaths requires a dynamic path-blocking entity");
            return;
        }

        // WaW calls this after a window or door opens. Restore the path links
        // that Path_DisconnectPathsForEntity removed while the clip was closed.
        const int disconnectedBefore = ent->disconnectedLinks;
        Path_ConnectPathsForEntity(ent);
        static int successfulConnectPathsTraceCount = 0;
        if (successfulConnectPathsTraceCount < 48)
        {
            ++successfulConnectPathsTraceCount;
            const char *classname = ent->classname
                ? SL_ConvertToString(ent->classname, SCRIPTINSTANCE_SERVER) : "<none>";
            Com_Printf(CON_CHANNEL_SERVER,
                "T4 ConnectPaths restored entity %d classname '%s' links %u->%u flags 0x%08x origin [%.1f %.1f %.1f].\n",
                ent->s.number, classname, disconnectedBefore, ent->disconnectedLinks, ent->flags,
                ent->r.currentOrigin[0], ent->r.currentOrigin[1], ent->r.currentOrigin[2]);
        }
    }

    void T4Coop_DisconnectPaths(scr_entref_t entref)
    {
        if (Scr_GetNumParam() != 0)
        {
            Scr_Error("USAGE: <entity> DisconnectPaths()");
            return;
        }

        gentity_s *ent = GetEntity(entref);
        if (!ent || !Path_IsDynamicBlockingEntity(ent))
        {
            Scr_ObjectError("DisconnectPaths requires a dynamic path-blocking entity");
            return;
        }

        Path_DisconnectPathsForEntity(ent);
    }

    void IW3Campaign_ConnectPaths(scr_entref_t entref)
    {
        gentity_s *ent = GetEntity(entref);
        if (!ent)
            return;
        if (!Path_IsDynamicBlockingEntity(ent))
        {
            if (ent->classname == scr_const.script_brushmodel)
                Scr_Error("script_brushmodel must have DYNAMICPATH set to connect paths");
            Scr_Error(va("entity of type '%s' cannot connect paths \n\n", SL_ConvertToString(ent->classname)));
            return;
        }
        Path_ConnectPathsForEntity(ent);
    }

    void IW3Campaign_DisconnectPaths(scr_entref_t entref)
    {
        gentity_s *ent = GetEntity(entref);
        if (!ent)
            return;
        if (!Path_IsDynamicBlockingEntity(ent))
        {
            if (ent->classname == scr_const.script_brushmodel)
                Scr_Error("script_brushmodel must have DYNAMICPATH set to disconnect paths");
            Scr_Error(va("entity of type '%s' cannot disconnect paths.\n \n ", SL_ConvertToString(ent->classname)));
            return;
        }
        Path_DisconnectPathsForEntity(ent);
    }
#endif

    void T4Coop_ReportUnimplementedScriptSymbol(const char *kind, const char *name)
    {
        const std::string key = std::string(kind) + ':' + (name ? name : "<null>");
        if (s_t4UnimplementedScriptSymbols.insert(key).second)
            Com_PrintWarning(CON_CHANNEL_PARSERSCRIPT,
                "T4 script link: unresolved %s '%s' is bound to a hard runtime error\n",
                kind, name ? name : "<null>");
    }

    void T4Coop_DisableOffhandWeapons(scr_entref_t entref)
    {
        GetPlayerEntity(entref)->client->ps.weapFlags |= PWF_T4_OFFHAND_DISABLED;
    }

    void T4Coop_EnableOffhandWeapons(scr_entref_t entref)
    {
        GetPlayerEntity(entref)->client->ps.weapFlags &= ~PWF_T4_OFFHAND_DISABLED;
    }

    void T4Coop_DoDamage(scr_entref_t entref)
    {
        const unsigned int count = Scr_GetNumParam();
        if (count < 2 || count > 5)
        {
            Scr_Error("USAGE: doDamage( <damage>, <source>, [attacker], [destructible piece], [means of death] )");
            return;
        }
        const float damage = Scr_GetFloat(0);
        if (!std::isfinite(damage) || static_cast<double>(damage) < (std::numeric_limits<int>::min)()
            || static_cast<double>(damage) > (std::numeric_limits<int>::max)())
        {
            Scr_ParamError(0, "damage must be finite and within integer range");
            return;
        }
        float source[3];
        Scr_GetVector(1, source);
        for (float component : source)
            if (!std::isfinite(component))
            {
                Scr_ParamError(1, "damage source must be finite");
                return;
            }

        gentity_s *attacker = nullptr;
        if (count >= 3 && Scr_GetType(2) != VAR_UNDEFINED)
        {
            if (Scr_GetType(2) != VAR_POINTER || Scr_GetPointerType(2) != VAR_ENTITY)
            {
                Scr_ParamError(2, "damage attacker must be an entity or undefined");
                return;
            }
            attacker = Scr_GetEntity(2);
        }
        if (count >= 4 && Scr_GetType(3) != VAR_UNDEFINED && Scr_GetInt(3) >= 0)
        {
            Scr_ParamError(3, "WaW destructible-piece damage is not implemented");
            return;
        }

        int mod = MOD_UNKNOWN;
        if (count >= 5 && Scr_GetType(4) != VAR_UNDEFINED)
        {
            const char *name = Scr_GetString(4);
            struct ModName { const char *name; int value; };
            static const ModName names[] = {
                {"unknown", MOD_UNKNOWN}, {"pistolbullet", MOD_PISTOL_BULLET},
                {"riflebullet", MOD_RIFLE_BULLET}, {"grenade", MOD_GRENADE},
                {"grenadesplash", MOD_GRENADE_SPLASH}, {"projectile", MOD_PROJECTILE},
                {"projectilesplash", MOD_PROJECTILE_SPLASH}, {"melee", MOD_MELEE},
                {"headshot", MOD_HEAD_SHOT}, {"crush", MOD_CRUSH}, {"telefrag", MOD_TELEFRAG},
                {"falling", MOD_FALLING}, {"suicide", MOD_SUICIDE},
                {"triggerhurt", MOD_TRIGGER_HURT}, {"explosive", MOD_EXPLOSIVE}, {"impact", MOD_IMPACT}
            };
            bool found = false;
            for (const ModName &entry : names)
                if (!I_stricmp(name, entry.name)) { mod = entry.value; found = true; break; }
            if (!found)
            {
                Scr_ParamError(4, va("unsupported WaW damage type '%s'", name));
                return;
            }
        }

        gentity_s *target = GetEntity(entref);
        const float *origin = target->client ? target->client->ps.origin : target->r.currentOrigin;
        if (DB_IsT4CoopSession() && target->actor && damage >= target->health)
        {
            Com_Printf(CON_CHANNEL_SERVER,
                "T4 actor scripted lethal damage: entity %d health %d damage %.1f attacker %d means %d origin [%.1f %.1f %.1f].\n",
                target->s.number, target->health, damage, attacker ? attacker->s.number : -1, mod,
                origin[0], origin[1], origin[2]);
            const int frameCount = std::clamp(scrVmPub.function_count, 0, 31);
            for (int frame = 0; frame <= frameCount; ++frame)
            {
                const char *codePos = scrVmPub.function_frame_start[frame].fs.pos;
                if (!codePos)
                    continue;
                char *filename = nullptr;
                int line = 0;
                Scr_GetFileAndLine(codePos, &filename, &line);
                if (filename)
                    Com_Printf(CON_CHANNEL_SERVER,
                        "T4 actor lethal script frame %d: %s:%d.\n", frame, filename, line);
            }
        }
        float direction[3] = { origin[0] - source[0], origin[1] - source[1], origin[2] - source[2] };
        const bool hasDirection = Vec3Normalize(direction) != 0.0f;
        // IW3's non-client G_Damage dereferences dir even when it is zero;
        // player callbacks can retain the original undefined-direction value.
        float *dir = hasDirection || !target->client ? direction : nullptr;
        G_Damage(target, attacker, attacker, dir, source, static_cast<int>(damage), 0,
            mod, static_cast<uint32_t>(-1), HITLOC_NONE, 0, 0, 0);
    }

    void T4Coop_StopSound(scr_entref_t entref)
    {
        const gentity_s *ent = GetEntity(entref);
        const char *alias = Scr_GetString(0);
        size_t length = 0;
        for (const char *p = alias; *p; ++p, ++length)
        {
            const char c = *p;
            if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z')
                || (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '/' || c == '.'))
            {
                Scr_ParamError(0, "invalid sound alias name");
                return;
            }
        }
        if (!length || length >= 128)
        {
            Scr_ParamError(0, "sound alias name must contain 1 to 127 characters");
            return;
        }
        // IW3 does not expose WaW's stop-alias event. Use a scoped reliable
        // command to deliver the same entity/alias pair to connected clients.
        SV_GameSendServerCommand(-1, SV_CMD_RELIABLE, va("t4stopsound %i %s", ent->s.number, alias));
    }

    void T4Coop_StopSounds(scr_entref_t entref)
    {
        const gentity_s *ent = GetEntity(entref);
        SV_GameSendServerCommand(-1, SV_CMD_RELIABLE, va("t4stopsounds %i", ent->s.number));
    }

    struct T4CampaignResolvedAnim
    {
        XAnimTree_s *tree;
        scr_anim_s animation;
    };

    void Campaign_SetEntityAnimTree(gentity_s *ent, XAnim_s *anims);
    T4CampaignResolvedAnim T4Coop_ResolveEntityAnimation(gentity_s *ent, unsigned int animParam);

    XAnimTree_s *T4Coop_RequireEntityAnimTree(const gentity_s *ent)
    {
        XAnimTree_s *tree = ent->pAnimTree;
#if defined(KISAK_T4_ACTOR_RUNTIME)
        if (Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname"))
            && !ent->s.lerp.u.actor.species && ent->actor)
            tree = G_GetActorAnimTree(ent->actor);
#endif
        if (!tree)
        {
            // Keep IW4's missing-tree failures actionable without flooding
            // the console while authored animation loops continue retrying.
            static unsigned int iw4MissingTreeTraceCount = 0;
            if (DB_IsIW4CampaignSession() && iw4MissingTreeTraceCount < 16)
            {
                ++iw4MissingTreeTraceCount;
                const char *classname = ent->classname
                    ? SL_ConvertToString(ent->classname) : "(none)";
                const char *targetname = ent->targetname
                    ? SL_ConvertToString(ent->targetname) : "(none)";
                const int firstParamType = Scr_GetNumParam() ? Scr_GetType(0) : VAR_UNDEFINED;
                const char *firstParamString = (firstParamType == VAR_STRING || firstParamType == VAR_ISTRING)
                    ? Scr_GetString(0) : "";
                const uint32_t entityId = Scr_GetEntityId(ent->s.number, CLASS_NUM_ENTITY);
                const uint32_t correctFieldName = Scr_FindCanonicalStringId("destructibleInfo");
                const uint32_t misspelledFieldName = Scr_FindCanonicalStringId("destuctableInfo");
                const uint32_t correctField = correctFieldName ? FindVariable(entityId, correctFieldName) : 0;
                const uint32_t misspelledField = misspelledFieldName ? FindVariable(entityId, misspelledFieldName) : 0;
                const int correctFieldType = correctField ? GetValueType(correctField) : VAR_UNDEFINED;
                const int misspelledFieldType = misspelledField ? GetValueType(misspelledField) : VAR_UNDEFINED;
                Com_PrintWarning(CON_CHANNEL_SCRIPT,
                    "IW4 campaign animation tree missing %u: entity=%u type=%d class='%s' target='%s' model=%u actor=%u species=%u animArgType=%d animArg='%s' destructibleInfoType=%d destuctableInfoType=%d.\n",
                    iw4MissingTreeTraceCount, ent->s.number, ent->s.eType, classname,
                    targetname, ent->model, ent->actor != nullptr,
                    ent->s.lerp.u.actor.species, firstParamType, firstParamString,
                    correctFieldType, misspelledFieldType);
            }
            Scr_ObjectError("Entity does not have an animation tree");
        }
        return tree;
    }

    static int T4Coop_FindAnimationLeaf(const XAnim_s *anims, const char *animationName)
    {
        if (!anims || !animationName || !*animationName)
            return 0;

        int foundIndex = 0;
        for (uint32_t index = 1; index < anims->size; ++index)
        {
            if (!XAnimIsLeafNode(anims, index) || !anims->entries[index].parts)
                continue;

            const char *partName = XAnimGetAnimName(anims, index);
            const char *debugName = XAnimGetAnimDebugName(anims, index);
            if ((!partName || I_stricmp(partName, animationName))
                && (!debugName || I_stricmp(debugName, animationName)))
                continue;

            if (foundIndex)
                return -1;
            foundIndex = static_cast<int>(index);
        }
        return foundIndex;
    }

    T4CampaignResolvedAnim T4Coop_ResolveEntityAnimation(gentity_s *ent, unsigned int animParam)
    {
        T4CampaignResolvedAnim resolved{};
        const bool iw4Campaign = DB_IsIW4CampaignSession();
        const int type = Scr_GetType(animParam);
        XAnimTree_s *tree = ent->pAnimTree;

        if (type == VAR_ANIMATION)
        {
            resolved.animation = Scr_GetAnim(animParam, nullptr);
            if (!tree && iw4Campaign && !ent->actor
                && !ent->s.lerp.u.actor.species)
            {
                XAnim_s *anims = Scr_GetAnims(resolved.animation.tree);
                Campaign_SetEntityAnimTree(ent, anims);
                tree = ent->pAnimTree;
            }

            if (!tree)
            {
                tree = T4Coop_RequireEntityAnimTree(ent);
                if (!tree)
                    return resolved;
            }

            resolved.tree = tree;
            resolved.animation = Scr_GetAnim(animParam, tree);
            return resolved;
        }

        if (iw4Campaign && (type == VAR_STRING || type == VAR_ISTRING))
        {
            const char *animationName = Scr_GetString(animParam);
            if (tree)
            {
                const int animationIndex = T4Coop_FindAnimationLeaf(XAnimGetAnims(tree), animationName);
                if (animationIndex <= 0)
                {
                    Scr_ParamError(animParam, animationIndex < 0
                        ? "animation name identifies multiple leaves in the entity's animation tree"
                        : "animation name is absent from the entity's animation tree");
                    return resolved;
                }

                resolved.tree = tree;
                resolved.animation.index = static_cast<uint16_t>(animationIndex);
                resolved.animation.tree = static_cast<uint16_t>(Scr_GetAnimsIndex(XAnimGetAnims(tree)));
                return resolved;
            }

            // MW2's destructible configuration can pass an XAnimParts name
            // rather than a VAR_ANIMATION token. Resolve that name against
            // loaded authored trees only when exactly one leaf matches. This
            // avoids inventing tree membership or borrowing a similarly
            // named animation from another model set.
            XAnim_s *matchedAnims = nullptr;
            uint32_t matchedTree = 0;
            int matchedAnimation = 0;
            bool ambiguous = false;
            for (uint32_t treeIndex = 1; treeIndex <= scrAnimPub.xanim_num[SCR_XANIM_SERVER]; ++treeIndex)
            {
                XAnim_s *anims = scrAnimPub.xanim_lookup[SCR_XANIM_SERVER][treeIndex].anims;
                if (!anims)
                    continue;
                const int animationIndex = T4Coop_FindAnimationLeaf(anims, animationName);
                if (animationIndex < 0)
                {
                    ambiguous = true;
                    break;
                }
                if (animationIndex == 0)
                    continue;
                if (matchedAnims)
                {
                    ambiguous = true;
                    break;
                }
                matchedAnims = anims;
                matchedTree = treeIndex;
                matchedAnimation = animationIndex;
            }

            if (!matchedAnims || ambiguous)
            {
                Scr_ParamError(animParam, ambiguous
                    ? "animation name matches multiple loaded XAnim leaves; call UseAnimTree to select its authored tree"
                    : "animation name is absent from every loaded XAnim tree");
                return resolved;
            }

            if (ent->actor || ent->s.lerp.u.actor.species)
            {
                Scr_ParamError(animParam, "string animations cannot select an XAnim tree for an actor");
                return resolved;
            }

            // Use the existing campaign tree lifecycle: create an entity tree,
            // rebuild its DObj, then keep the native animation's tree/index.
            XAnim_s *authoredAnims = Scr_GetAnims(matchedTree);
            Campaign_SetEntityAnimTree(ent, authoredAnims);
            resolved.tree = ent->pAnimTree;
            resolved.animation.index = static_cast<uint16_t>(matchedAnimation);
            resolved.animation.tree = static_cast<uint16_t>(matchedTree);

            static unsigned int resolvedStringAnimTraceCount = 0;
            if (resolvedStringAnimTraceCount < 8)
            {
                ++resolvedStringAnimTraceCount;
                Com_Printf(CON_CHANNEL_ANIM,
                    "IW4 campaign SetAnim resolved authored string '%s' to tree '%s', leaf %u, entity %u.\n",
                    animationName, XAnimGetAnimTreeDebugName(authoredAnims),
                    static_cast<unsigned>(resolved.animation.index), ent->s.number);
            }
            return resolved;
        }

        tree = T4Coop_RequireEntityAnimTree(ent);
        if (!tree)
            return resolved;
        resolved.tree = tree;
        resolved.animation = Scr_GetAnim(animParam, tree);
        return resolved;
    }

    float T4Coop_OptionalAnimFloat(unsigned int count, unsigned int index, float fallback)
    {
        if (count <= index)
            return fallback;
        if (!Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname"))
            && Scr_GetType(index) == VAR_UNDEFINED)
            return fallback;
        return Scr_GetFloat(index);
    }

    void T4Coop_FlagAnimForUpdate(gentity_s *ent)
    {
        if (!(ent->flags & FL_NO_AUTO_ANIM_UPDATE))
            ent->flags |= FL_REPEAT_ANIM_UPDATE;
    }

    enum class T4AnimWeightMode { Anim, Knob, KnobAll };

    // WaW's actor scripts use BO1 SP's animation-before-ancestor order and
    // depend on server notetracks to resume event waits.
    template<T4AnimWeightMode mode, bool complete, bool restart, bool flagged = false>
    void T4Coop_SetAnimWeight(scr_entref_t entref)
    {
        constexpr unsigned int animParam = flagged ? 1 : 0;
        constexpr unsigned int firstFloat = animParam + (mode == T4AnimWeightMode::KnobAll ? 2 : 1);
        const unsigned int count = Scr_GetNumParam();
        const bool iw4Campaign = DB_IsIW4CampaignSession();
        const bool hasIw4RestartArgument = iw4Campaign && count == firstFloat + 4;
        if (count < firstFloat || count > firstFloat + 3 + (iw4Campaign ? 1 : 0))
            Scr_Error("incorrect number of animation parameters");

        bool restartThisCall = restart;
        if (hasIw4RestartArgument)
            restartThisCall = restartThisCall || Scr_GetInt(firstFloat + 3) != 0;

        gentity_s *ent = GetEntity(entref);
        const T4CampaignResolvedAnim resolved = T4Coop_ResolveEntityAnimation(ent, animParam);
        XAnimTree_s *tree = resolved.tree;
        if (!tree)
            return;
        unsigned int animArg = animParam;
        unsigned int rootArg = animParam + 1;
        const unsigned int anim = resolved.animation.index;
        const float weight = T4Coop_OptionalAnimFloat(count, firstFloat, 1.0f);
        const float blendTime = T4Coop_OptionalAnimFloat(count, firstFloat + 1, 0.2f);
        const float rate = T4Coop_OptionalAnimFloat(count, firstFloat + 2, 1.0f);
        if (flagged ? !(weight > 0.0f) : !(weight >= 0.0f))
            Scr_ParamError(firstFloat, flagged ? "must set positive weight" : "must set nonnegative weight");
        if (!(blendTime >= 0.0f))
            Scr_ParamError(firstFloat + 1, "must set nonnegative blend time");
        if (!(rate >= 0.0f))
            Scr_ParamError(firstFloat + 2, "must set nonnegative rate");

        unsigned int notifyName = 0;
        if constexpr (flagged)
        {
            notifyName = Scr_GetConstString(0);
            if (!XAnimHasTime(XAnimGetAnims(tree), anim))
                Scr_ParamError(animArg, "blended nonsynchronized animation has no concept of time");
        }

        DObj_s *obj = Com_GetServerDObj(ent->s.number);
        if (!obj)
            Scr_ObjectError("No model exists.");

        int error;
        if constexpr (mode == T4AnimWeightMode::KnobAll)
        {
            const unsigned int root = Scr_GetAnim(rootArg, tree).index;
            const XAnim_s *anims = XAnimGetAnims(tree);
            unsigned int ancestor = anim;
            while (ancestor && ancestor != root)
                ancestor = anims->entries[ancestor].parent;
            if (root == anim || ancestor != root)
                Scr_Error("root animation is not an ancestor of the animation");
            if constexpr (complete)
                error = XAnimSetCompleteGoalWeightKnobAll(obj, anim, root, weight, blendTime, rate, notifyName, 0, restartThisCall);
            else
                error = XAnimSetGoalWeightKnobAll(obj, anim, root, weight, blendTime, rate, notifyName, 0, restartThisCall);
        }
        else if constexpr (mode == T4AnimWeightMode::Knob)
        {
            if constexpr (complete)
                error = XAnimSetCompleteGoalWeightKnob(obj, anim, weight, blendTime, rate, notifyName, 0, restartThisCall);
            else
                error = XAnimSetGoalWeightKnob(obj, anim, weight, blendTime, rate, notifyName, 0, restartThisCall);
        }
        else if constexpr (complete)
            error = XAnimSetCompleteGoalWeight(obj, anim, weight, blendTime, rate, notifyName, 0, restartThisCall);
        else
            error = XAnimSetGoalWeight(obj, anim, weight, blendTime, rate, notifyName, 0, restartThisCall);

        if (error == 1)
            Scr_Error("root animation is not an ancestor of the animation");
        if (error == 2)
            Scr_Error("cannot flag animation with zero effective goal weight");
        T4Coop_FlagAnimForUpdate(ent);
    }

    void T4Coop_ClearAnim(scr_entref_t entref)
    {
        XAnimTree_s *tree = T4Coop_RequireEntityAnimTree(GetEntity(entref));
        const unsigned int anim = Scr_GetAnim(0, tree).index;
        const float blendTime = Scr_GetFloat(1);
        if (!(blendTime >= 0.0f))
            Scr_ParamError(1, "must set nonnegative blend time");
        XAnimClearTreeGoalWeights(tree, anim, blendTime);
    }

    void T4Coop_GetAnimTime(scr_entref_t entref)
    {
        XAnimTree_s *tree = T4Coop_RequireEntityAnimTree(GetEntity(entref));
        const unsigned int anim = Scr_GetAnim(0, tree).index;
        if (!XAnimHasTime(XAnimGetAnims(tree), anim))
            Scr_ParamError(0, "blended nonsynchronized animation has no concept of time");
        Scr_AddFloat(XAnimGetTime(tree, anim));
    }

    void T4Coop_GetAnimCurrFrameCount(scr_entref_t entref)
    {
        if (entref.classnum || entref.entnum >= level.maxclients || entref.entnum >= MAX_CLIENTS
            || !g_entities[entref.entnum].client)
        {
            Scr_ObjectError("getanimcurrframecount requires a player entity");
            return;
        }

        XAnimTree_s *tree = T4Coop_RequireEntityAnimTree(GetEntity(entref));
        const scr_anim_s animation = Scr_GetAnim(0, tree);
        const XAnim_s *anims = XAnimGetAnims(tree);
        if (!XAnimHasTime(anims, animation.index))
            Scr_ParamError(0, "blended nonsynchronized animation has no concept of time");
        if (!XAnimIsLeafNode(anims, animation.index))
            Scr_ParamError(0, "animation must be a leaf node");

        const XAnimParts *parts = anims->entries[animation.index].parts;
        if (!parts || parts->assetType == XANIM_T4_UNAVAILABLE_ASSET_TYPE || !parts->numframes)
            Scr_ParamError(0, "animation has no frame data");

        // WaW returns normalized XAnim time multiplied by the authored frame
        // count, matching the original getanimcurrframecount native.
        Scr_AddInt(static_cast<int>(XAnimGetTime(tree, animation.index) * parts->numframes));
    }

    void T4Coop_SetAnimTime(scr_entref_t entref)
    {
        const unsigned int count = Scr_GetNumParam();
        if (count < 1 || count > 2)
            Scr_Error("incorrect number of animation parameters");
        gentity_s *ent = GetEntity(entref);
        XAnimTree_s *tree = T4Coop_RequireEntityAnimTree(ent);
        const unsigned int anim = Scr_GetAnim(0, tree).index;
        const float time = count == 2 ? Scr_GetFloat(1) : 0.0f;
        if (!(time >= 0.0f && time <= 1.0f))
            Scr_ParamError(1, "animation time must be between 0 and 1");
        const XAnim_s *anims = XAnimGetAnims(tree);
        if (!XAnimIsLeafNode(anims, anim))
            Scr_ParamError(0, "animation must be a leaf node");
        if (time == 1.0f && XAnimIsLooped(anims, anim))
            Scr_ParamError(1, "cannot set time 1 on looping animation");
        XAnimSetTime(tree, anim, time);
        T4Coop_FlagAnimForUpdate(ent);
    }

#if defined(KISAK_T4_ACTOR_RUNTIME)
    void JSG_AnimScripted(scr_entref_t entref)
    {
        const unsigned int count = Scr_GetNumParam();
        if (count < 4 || count > 8)
            Scr_Error("animscripted requires a notify name, origin, angles, and animation");

        gentity_s *ent = GetEntity(entref);
        if (!ent->actor)
        {
            if (!DB_IsT4CoopSession() && !DB_IsIW3CampaignSession()
                && !DB_IsIW4CampaignSession())
                Scr_Error("animscripted requires an actor or a supported campaign model");

            XAnimTree_s *modelTree = T4Coop_RequireEntityAnimTree(ent);
            const unsigned int notifyName = Scr_GetConstString(0);
            float origin[3], angles[3];
            Scr_GetVector(1, origin);
            Scr_GetVector(2, angles);
            const scr_anim_s modelAnim = Scr_GetAnim(3, modelTree);
            unsigned int mode = scr_const.normal;
            if (count > 4 && Scr_GetType(4) != VAR_UNDEFINED)
                mode = Scr_GetConstString(4);
            const bool deathPlant = DB_IsT4CoopSession() && !strcmp(SL_ConvertToString(mode), "deathplant");
            if (mode != scr_const.normal && !deathPlant)
                Scr_ParamError(4, "non-actor campaign entities support normal animscripted mode only");
            unsigned int root = 0;
            if (count > 5 && Scr_GetType(5) != VAR_UNDEFINED)
                root = Scr_GetAnim(5, modelTree).index;

            IW3Campaign_AnimScriptedStart(ent, origin, angles, modelAnim.index, root, notifyName, deathPlant);
            return;
        }
        XAnimTree_s *tree = T4Coop_RequireEntityAnimTree(ent);
        const unsigned int notifyName = Scr_GetConstString(0);
        float origin[3], angles[3];
        Scr_GetVector(1, origin);
        Scr_GetVector(2, angles);
        const scr_anim_s anim = Scr_GetAnim(3, tree);
        const XAnim_s *anims = XAnimGetAnims(tree);
        if (!XAnimHasTime(anims, anim.index))
            Scr_ParamError(3, "scripted animation has no concept of time");

        unsigned int animMode = 0;
        if (count > 4 && Scr_GetType(4) != VAR_UNDEFINED)
        {
            animMode = Scr_GetConstString(4);
            if (animMode != scr_const.normal && strcmp(SL_ConvertToString(animMode), "deathplant") != 0)
                Scr_ParamError(4, "scripted animation mode must be normal or deathplant");
        }

        scr_anim_s root{};
        const bool hasRoot = count > 5 && Scr_GetType(5) != VAR_UNDEFINED;
        if (hasRoot)
            root = Scr_GetAnim(5, tree);
        const float rate = count > 6 && Scr_GetType(6) != VAR_UNDEFINED ? Scr_GetFloat(6) : 1.0f;
        const float blendTime = count > 7 && Scr_GetType(7) != VAR_UNDEFINED ? Scr_GetFloat(7) : 0.0f;
        if (!(rate > 0.0f))
            Scr_ParamError(6, "scripted animation rate must be positive");
        if (!(blendTime >= 0.0f))
            Scr_ParamError(7, "scripted animation blend time must be nonnegative");

        const int initHandle = JSGActor_GetScriptedAnimInitHandleForSpecies(ent->actor->species);
        if (!initHandle || !Actor_QueueScriptedAnim(ent->actor, rate, blendTime))
            Scr_ObjectError("Actor could not queue the scripted animation state");

        // Match the original SP G_AnimScripted argument order. The retail init
        // label fills codeScripted; its main label later calls
        // startscriptedanim with the actual animation and root.
        if (hasRoot)
            Scr_AddAnim(root);
        else
            Scr_AddUndefined();
        if (animMode)
            Scr_AddConstString(animMode);
        else
            Scr_AddUndefined();
        Scr_AddAnim(anim);
        Scr_AddVector(angles);
        Scr_AddVector(origin);
        Scr_AddConstString(notifyName);
        const uint16_t thread = Scr_ExecEntThread(ent, initHandle, 6u);
        if (thread)
            Scr_FreeThread(thread);
    }

    void JSG_StartScriptedAnim(scr_entref_t entref)
    {
        if (Scr_GetNumParam() != 6)
            Scr_Error("startscriptedanim requires a notify name, origin, angles, animation, mode, and root");

        gentity_s *ent = GetEntity(entref);
        if (!ent->actor)
            Scr_ObjectError("startscriptedanim requires a supported actor");

        XAnimTree_s *tree = T4Coop_RequireEntityAnimTree(ent);
        const unsigned int notifyName = Scr_GetConstString(0);
        float origin[3], angles[3];
        Scr_GetVector(1, origin);
        Scr_GetVector(2, angles);
        const scr_anim_s anim = Scr_GetAnim(3, tree);
        const unsigned int animMode = Scr_GetConstString(4);
        if (animMode != scr_const.normal && strcmp(SL_ConvertToString(animMode), "deathplant") != 0)
            Scr_ParamError(4, "scripted animation mode must be normal or deathplant");
        const scr_anim_s root = Scr_GetAnim(5, tree);

        const JSGActorScriptedAnimState &queued = T4Actor_GetScriptExtension(ent->actor)->scriptedAnim;
        if (!Actor_BeginScriptedAnim(ent->actor, origin, angles, anim.index, root.index,
                notifyName, animMode, queued.rate, queued.blendTime))
            Scr_ObjectError("Actor could not start the root-motion animation");

        if (ent->s.number < MAX_GENTITIES && s_t4ZombieTearAnimLogCount[ent->s.number] < 8
            && strcmp(SL_ConvertToString(notifyName), "tear_anim") == 0)
        {
            const unsigned int attempt = ++s_t4ZombieTearAnimLogCount[ent->s.number];
            const XAnim_s *anims = XAnimGetAnims(tree);
            Com_Printf(CON_CHANNEL_ANIM,
                "T4 zombie scripted root-motion animation started: entity %d attempt %u notify %s clip %s root %s.\n",
                ent->s.number, attempt, SL_ConvertToString(notifyName),
                XAnimGetAnimName(anims, anim.index), XAnimGetAnimName(anims, root.index));

            if (XAnimIsLeafNode(anims, anim.index))
            {
                const XAnimParts *parts = anims->entries[anim.index].parts;
                if (parts)
                {
                    Com_Printf(CON_CHANNEL_ANIM,
                        "T4 zombie tear clip notetracks: entity %d clip %s count %u.\n",
                        ent->s.number, parts->name, parts->notifyCount);
                    for (unsigned int i = 0; i < parts->notifyCount; ++i)
                        Com_Printf(CON_CHANNEL_ANIM, "T4 zombie tear clip notetrack: entity %d %s @ %.4f.\n",
                            ent->s.number, SL_ConvertToString(parts->notify[i].name), parts->notify[i].time);
                }
            }
        }
    }

    void IW3Campaign_AnimRelative(scr_entref_t entref)
    {
        const unsigned int count = Scr_GetNumParam();
        if (count > 6)
            Scr_Error("too many parameters");
        if (count < 4)
            Scr_Error("Incorrect number of parameters for ScrCmd_animrelative command");

        gentity_s *ent = GetEntity(entref);
        JSG_AnimScripted(entref);

        // Match CoD4 SP's post-start actor state: animrelative uses the
        // point-relative controller after starting the scripted animation.
        if (ent->actor)
        {
            ent->actor->eScriptSetAnimMode = AI_ANIM_POINT_RELATIVE;
            ent->actor->eAnimMode = AI_ANIM_POINT_RELATIVE;
        }
    }

    void JSG_StopAnimScripted(scr_entref_t entref)
    {
        gentity_s *ent = GetEntity(entref);
        if (!ent->actor)
        {
            if (!DB_IsT4CoopSession() && !DB_IsIW3CampaignSession()
                && !DB_IsIW4CampaignSession())
                Scr_ObjectError("stopanimscripted requires an actor or a supported campaign model");
            IW3Campaign_AnimScriptedStop(ent);
            return;
        }
        Actor_StopScriptedAnim(ent->actor);
    }
#else
    void JSG_AnimScripted(scr_entref_t)
    {
        Scr_Error("WaW actor scripted animation is unavailable until the co-op actor system is implemented");
    }

    void JSG_StartScriptedAnim(scr_entref_t)
    {
        Scr_Error("WaW actor scripted animation is unavailable until the co-op actor system is implemented");
    }

    void JSG_StopAnimScripted(scr_entref_t)
    {
        Scr_Error("WaW actor scripted animation is unavailable until the co-op actor system is implemented");
    }
#endif

    void T4Coop_UnsupportedScriptedAnim(scr_entref_t)
    {
        Scr_Error("WaW relative scripted animation is unavailable");
    }

#define T4_ANIM_VARIANTS(name, mode, flagged) \
    { name, T4Coop_SetAnimWeight<T4AnimWeightMode::mode, true, false, flagged> }, \
    { name "limited", T4Coop_SetAnimWeight<T4AnimWeightMode::mode, false, false, flagged> }, \
    { name "restart", T4Coop_SetAnimWeight<T4AnimWeightMode::mode, true, true, flagged> }, \
    { name "limitedrestart", T4Coop_SetAnimWeight<T4AnimWeightMode::mode, false, true, flagged> },
    const struct { const char *name; void (*method)(scr_entref_t); } s_t4AnimMethods[] = {
        { "clearanim", T4Coop_ClearAnim },
        T4_ANIM_VARIANTS("setanim", Anim, false)
        T4_ANIM_VARIANTS("setanimknob", Knob, false)
        T4_ANIM_VARIANTS("setanimknoball", KnobAll, false)
        T4_ANIM_VARIANTS("setflaggedanim", Anim, true)
        T4_ANIM_VARIANTS("setflaggedanimknob", Knob, true)
        { "setflaggedanimknoball", T4Coop_SetAnimWeight<T4AnimWeightMode::KnobAll, true, false, true> },
        { "setflaggedanimknoballrestart", T4Coop_SetAnimWeight<T4AnimWeightMode::KnobAll, true, true, true> },
        { "getanimtime", T4Coop_GetAnimTime },
        { "getanimcurrframecount", T4Coop_GetAnimCurrFrameCount },
        { "setanimtime", T4Coop_SetAnimTime },
        { "animscripted", JSG_AnimScripted },
        { "animrelative", T4Coop_UnsupportedScriptedAnim },
        { "stopanimscripted", JSG_StopAnimScripted },
    };
#undef T4_ANIM_VARIANTS

    void Campaign_SetEntityAnimTree(gentity_s *ent, XAnim_s *anims)
    {
        const bool iw3Campaign = Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname"))
            || DB_HasGameplayCapability(MAP_CAPABILITY_HUMAN_ACTORS);

        // Keep the CoD4 SP anim-tree contract: scripted animation state is
        // stopped before replacing or clearing the entity tree. WaW's actor
        // animation state has its own lifecycle and remains on the existing
        // T4 path.
        if (iw3Campaign)
        {
#if defined(KISAK_T4_ACTOR_RUNTIME)
            if (ent->actor)
                Actor_StopScriptedAnim(ent->actor);
            else
#endif
            IW3Campaign_AnimScriptedStop(ent);
        }

        XAnimTree_s *oldTree = ent->pAnimTree;

        if (!anims)
        {
            if (!oldTree)
                return;
            ent->pAnimTree = nullptr;
        }
        else
        {
            if (oldTree && XAnimGetAnims(oldTree) == anims)
                return;
            ent->pAnimTree = Com_XAnimCreateSmallTree(anims);
            if (!ent->pAnimTree)
            {
                Scr_Error("could not allocate an entity animation tree");
                return;
            }
        }

        G_DObjUpdate(ent);
        if (oldTree)
            Com_XAnimFreeSmallTree(oldTree);
    }

    void Campaign_UseAnimTree(scr_entref_t entref)
    {
        gentity_s *ent = GetEntity(entref);
        XAnim_s *anims = Scr_GetAnimTree(0);
        if (!anims)
        {
            Scr_Error("useanimtree requires a valid script animation tree");
            return;
        }
        Campaign_SetEntityAnimTree(ent, anims);
    }

    void Campaign_StopUseAnimTree(scr_entref_t entref)
    {
        Campaign_SetEntityAnimTree(GetEntity(entref), nullptr);
    }

    static float IW3Campaign_ClampLinkAngle180(float angle)
    {
        if (angle >= 180.0f) return 180.0f;
        if (angle <= 0.0f) return 0.0f;
        return angle;
    }

    static void IW3Campaign_ConfigurePlayerLink(gclient_s *client, int paramCount, bool absolute, bool delta)
    {
        client->campaignViewClampLerpActive = false;
        client->campaignLinkAnglesLocked = absolute;
        client->campaignLinkRotationMovesEyePos = absolute || delta;
        client->campaignLinkUseTagAnglesForViewAngles = absolute || !delta
            ? true : (paramCount > 7 && Scr_GetInt(7) != 0);
        client->campaignLinkDoCollision = !absolute && !delta && paramCount > 7 && Scr_GetInt(7) != 0;
        client->campaignLinkAnglesFrac = absolute ? 1.0f : (paramCount > 2 ? Scr_GetFloat(2) : 0.0f);
        client->campaignPrevLinkAnglesSet = false;

        if (absolute)
        {
            client->campaignLinkAnglesMinClamp[0] = -180.0f;
            client->campaignLinkAnglesMinClamp[1] = -180.0f;
            client->campaignLinkAnglesMaxClamp[0] = 180.0f;
            client->campaignLinkAnglesMaxClamp[1] = 180.0f;
            client->ps.pm_flags |= 0x1000000u;
        }
        else
        {
            const float rightArc = paramCount > 3 ? Scr_GetFloat(3) : 180.0f;
            const float leftArc = paramCount > 4 ? Scr_GetFloat(4) : 180.0f;
            const float topArc = paramCount > 5 ? Scr_GetFloat(5) : 180.0f;
            const float bottomArc = paramCount > 6 ? Scr_GetFloat(6) : 180.0f;
            client->campaignLinkAnglesMinClamp[1] = -IW3Campaign_ClampLinkAngle180(rightArc);
            client->campaignLinkAnglesMaxClamp[1] = IW3Campaign_ClampLinkAngle180(leftArc);
            client->campaignLinkAnglesMinClamp[0] = -IW3Campaign_ClampLinkAngle180(topArc);
            client->campaignLinkAnglesMaxClamp[0] = IW3Campaign_ClampLinkAngle180(bottomArc);
            client->ps.pm_flags &= ~0x1000000u;
        }
    }

    void IW3Campaign_PlayerLinkToAbsolute(scr_entref_t entref)
    {
        gentity_s *player = GetEntity(entref);
        if (!player->client)
        {
            Scr_ObjectError("not a player entity");
            return;
        }
        if (Scr_GetType(0) != 1 || Scr_GetPointerType(0) != 20)
        {
            Scr_ParamError(0, "not an entity");
            return;
        }
        if ((player->flags & FL_SUPPORTS_LINKTO) == 0)
        {
            Scr_ObjectError("player entity does not support linkto");
            return;
        }

        gentity_s *parent = Scr_GetEntity(0);
        uint32_t tagName = 0;
        if (Scr_GetNumParam() > 1 && Scr_GetType(1))
        {
            tagName = Scr_GetConstLowercaseString(1);
            if (tagName == scr_const._)
                tagName = 0;
        }

        if (!G_EntLinkTo(player, parent, tagName))
        {
            Scr_Error("failed to link entity");
            return;
        }
        IW3Campaign_ConfigurePlayerLink(player->client, Scr_GetNumParam(), true, false);
    }

    void IW3Campaign_PlayerLinkTo(scr_entref_t entref)
    {
        gentity_s *player = GetEntity(entref);
        if (!player->client)
        {
            Scr_ObjectError("not a player entity");
            return;
        }
        if (Scr_GetType(0) != 1 || Scr_GetPointerType(0) != 20)
        {
            Scr_ParamError(0, "not an entity");
            return;
        }
        if ((player->flags & FL_SUPPORTS_LINKTO) == 0)
        {
            Scr_ObjectError("player entity does not support linkto");
            return;
        }

        gentity_s *parent = Scr_GetEntity(0);
        uint32_t tagName = 0;
        if (Scr_GetNumParam() > 1 && Scr_GetType(1))
        {
            tagName = Scr_GetConstLowercaseString(1);
            if (tagName == scr_const._)
                tagName = 0;
        }

        if (!G_EntLinkTo(player, parent, tagName))
        {
            Scr_Error("failed to link entity");
            return;
        }

        IW3Campaign_ConfigurePlayerLink(player->client, Scr_GetNumParam(), false, false);
        float parentAxis[4][3];
        G_UpdateIW3CampaignViewAngleClamp(player->client, parent->r.currentAngles);
        G_CalcTagParentAxis(player, parentAxis);
        if (player->client->campaignLinkUseTagAnglesForViewAngles)
            AxisToAngles((const mat3x3&)parentAxis, player->client->campaignLinkAngles);
        else
            Vec3Clear(player->client->campaignLinkAngles);
    }

    void IW3Campaign_PlayerLinkToDelta(scr_entref_t entref)
    {
        static unsigned int iw4CampaignLinkDiagnostics = 0;
        gentity_s *player = GetEntity(entref);
        if (!player->client)
        {
            Scr_ObjectError("not a player entity");
            return;
        }
        if (Scr_GetType(0) != 1 || Scr_GetPointerType(0) != 20)
        {
            Scr_ParamError(0, "not an entity");
            return;
        }
        if ((player->flags & FL_SUPPORTS_LINKTO) == 0)
        {
            Scr_ObjectError("player entity does not support linkto");
            return;
        }

        gentity_s *parent = Scr_GetEntity(0);
        const float playerOriginBeforeLink[3] = {
            player->r.currentOrigin[0], player->r.currentOrigin[1], player->r.currentOrigin[2]
        };
        uint32_t tagName = 0;
        if (Scr_GetNumParam() > 1 && Scr_GetType(1))
        {
            tagName = Scr_GetConstLowercaseString(1);
            if (tagName == scr_const._)
                tagName = 0;
        }

        // Match the original SP ordering: establish the link angles and eye
        // offset policy before G_EntLinkTo computes the first linked pose.
        IW3Campaign_ConfigurePlayerLink(player->client, Scr_GetNumParam(), false, true);
        G_UpdateIW3CampaignViewAngleClamp(player->client, parent->r.currentAngles);

        if (!G_EntLinkTo(player, parent, tagName))
        {
            Scr_Error("failed to link entity");
            return;
        }

        if (DB_IsIW4CampaignSession() && iw4CampaignLinkDiagnostics < 32
            && Dvar_GetBool("iw4_campaignPlayerDiagnostics"))
        {
            ++iw4CampaignLinkDiagnostics;
            float tagAxis[4][3];
            G_CalcTagParentAxis(player, tagAxis);
            const uint32_t parentModelString = parent->model ? G_ModelName(parent->model) : 0;
            const char *parentClass = parent->classname ? SL_ConvertToString(parent->classname) : "<none>";
            Com_Printf(CON_CHANNEL_SERVER,
                "IW4 campaign PlayerLinkToDelta %u: player=%u preOrigin=[%.2f %.2f %.2f] postOrigin=[%.2f %.2f %.2f] parent=%u class='%s' eType=%d model='%s' animTree=%d parentOrigin=[%.2f %.2f %.2f] parentAngles=[%.2f %.2f %.2f] tag='%s' tagIndex=%d tagWorldOrigin=[%.2f %.2f %.2f] linkEyeOffset=%d viewHeight=%.2f viewFraction=%.3f args=%d.\n",
                iw4CampaignLinkDiagnostics, player->s.number,
                playerOriginBeforeLink[0], playerOriginBeforeLink[1], playerOriginBeforeLink[2],
                player->r.currentOrigin[0], player->r.currentOrigin[1], player->r.currentOrigin[2],
                parent->s.number, parentClass, parent->s.eType,
                parentModelString ? SL_ConvertToString(parentModelString) : "<none>",
                parent->pAnimTree != nullptr,
                parent->r.currentOrigin[0], parent->r.currentOrigin[1], parent->r.currentOrigin[2],
                parent->r.currentAngles[0], parent->r.currentAngles[1], parent->r.currentAngles[2],
                tagName ? SL_ConvertToString(tagName) : "<origin>",
                player->tagInfo ? player->tagInfo->index : -1,
                tagAxis[3][0], tagAxis[3][1], tagAxis[3][2],
                player->client->campaignLinkRotationMovesEyePos,
                player->client->ps.viewHeightCurrent, player->client->campaignLinkAnglesFrac,
                Scr_GetNumParam());
        }
        if (!I_stricmp(Dvar_GetString("mapname"), "cargoship")
            && Dvar_GetBool("iw3_campaignIntroDiagnostics"))
        {
            const uint32_t parentModelString = parent->model ? G_ModelName(parent->model) : 0;
            Com_Printf(CON_CHANNEL_SERVER,
                "Crew Expendable player link: player %u pm_type %d parent %u type %d model '%s' tag '%s' playerOrigin [%.1f %.1f %.1f] parentOrigin [%.1f %.1f %.1f] tagIndex %d.\n",
                player->s.number, player->client->ps.pm_type, parent->s.number, parent->s.eType,
                parentModelString ? SL_ConvertToString(parentModelString) : "<none>",
                tagName ? SL_ConvertToString(tagName) : "<origin>",
                player->r.currentOrigin[0], player->r.currentOrigin[1], player->r.currentOrigin[2],
                parent->r.currentOrigin[0], parent->r.currentOrigin[1], parent->r.currentOrigin[2],
                player->tagInfo ? player->tagInfo->index : -1);
        }
        float parentAxis[4][3];
        G_CalcTagParentAxis(player, parentAxis);
        if (player->client->campaignLinkUseTagAnglesForViewAngles)
            AxisToAngles((const mat3x3&)parentAxis, player->client->campaignLinkAngles);
        else
            Vec3Clear(player->client->campaignLinkAngles);
    }

    static void IW4Campaign_PlayerLinkToBlend(scr_entref_t entref)
    {
        gentity_s *player = GetEntity(entref);
        if (Scr_GetNumParam() < 1)
        {
            Scr_Error("PlayerLinkToBlend requires a parent entity.");
            return;
        }
        if (Scr_GetType(0) != 1 || Scr_GetPointerType(0) != 20)
        {
            Scr_ParamError(0, "not an entity");
            return;
        }
        if (!player->client)
        {
            Scr_ObjectError("not a player entity");
            return;
        }
        if ((player->flags & FL_SUPPORTS_LINKTO) == 0)
        {
            Scr_ObjectError("player entity does not support linkto");
            return;
        }

        const int paramCount = Scr_GetNumParam();
        gentity_s *parent = Scr_GetEntity(0);
        uint32_t tagName = 0;
        if (paramCount > 1 && Scr_GetType(1))
        {
            tagName = Scr_GetConstLowercaseString(1);
            if (tagName == scr_const._)
                tagName = 0;
        }

        float duration = paramCount > 2 ? static_cast<float>(Scr_GetFloat(2)) : 1.0f;
        const float accel = paramCount > 3 ? static_cast<float>(Scr_GetFloat(3)) : 0.0f;
        const float decel = paramCount > 4 ? static_cast<float>(Scr_GetFloat(4)) : 0.0f;
        if (duration < 0.0f || accel < 0.0f || decel < 0.0f)
        {
            Scr_Error("PlayerLinkToBlend times must not be negative.");
            return;
        }

        if (duration < accel + decel)
        {
            if (duration + 0.001f < accel + decel)
            {
                Scr_Error("PlayerLinkToBlend acceleration and deceleration exceed its duration.");
                return;
            }
            duration += 0.001f;
        }

        gclient_s *client = player->client;
        const float startAngles[2] = { client->ps.viewangles[0], client->ps.viewangles[1] };
        client->campaignLinkBlendActive = false;
        client->campaignViewClampLerpActive = false;
        if (!G_EntLinkTo(player, parent, tagName))
        {
            Scr_Error("failed to link entity");
            return;
        }

        client->campaignLinkAnglesLocked = false;
        client->campaignLinkRotationMovesEyePos = false;
        client->campaignLinkUseTagAnglesForViewAngles = true;
        client->campaignLinkDoCollision = false;
        client->campaignLinkAnglesFrac = 1.0f;
        client->campaignPrevLinkAnglesSet = false;
        client->campaignLinkAnglesMinClamp[0] = -180.0f;
        client->campaignLinkAnglesMinClamp[1] = -180.0f;
        client->campaignLinkAnglesMaxClamp[0] = 180.0f;
        client->campaignLinkAnglesMaxClamp[1] = 180.0f;
        client->ps.pm_flags &= ~0x1000000u;

        client->campaignLinkBlendStartTime = static_cast<float>(level.time) * 0.001f;
        client->campaignLinkBlendDuration = duration;
        client->campaignLinkBlendAccel = accel;
        client->campaignLinkBlendDecel = decel;
        Vec2Copy(startAngles, client->campaignLinkBlendStartAngles);
        client->campaignLinkBlendActive = true;

        float parentAxis[4][3];
        float linkedAngles[3];
        G_CalcTagParentAxis(player, parentAxis);
        AxisToAngles((const mat3x3&)parentAxis, linkedAngles);
        G_UpdateIW3CampaignViewAngleClamp(client, linkedAngles);
        Vec3Copy(linkedAngles, client->campaignLinkAngles);
    }

    static void IW4Campaign_LerpViewAngleClamp(scr_entref_t entref)
    {
        gentity_s *player = GetEntity(entref);
        if (!player->client)
        {
            Scr_ObjectError("not a player entity");
            return;
        }
        if (!player->tagInfo)
        {
            Scr_Error("LerpViewAngleClamp requires a linked player.");
            return;
        }

        if (Scr_GetNumParam() != 7)
        {
            Scr_Error("LerpViewAngleClamp expects duration, acceleration, deceleration, and four angle limits.");
            return;
        }

        float duration = static_cast<float>(Scr_GetFloat(0));
        const float accel = static_cast<float>(Scr_GetFloat(1));
        const float decel = static_cast<float>(Scr_GetFloat(2));
        float rightArc = static_cast<float>(Scr_GetFloat(3));
        float leftArc = static_cast<float>(Scr_GetFloat(4));
        float topArc = static_cast<float>(Scr_GetFloat(5));
        float bottomArc = static_cast<float>(Scr_GetFloat(6));
        if (!std::isfinite(duration) || !std::isfinite(accel) || !std::isfinite(decel)
            || !std::isfinite(rightArc) || !std::isfinite(leftArc)
            || !std::isfinite(topArc) || !std::isfinite(bottomArc))
        {
            Scr_Error("LerpViewAngleClamp values must be finite.");
            return;
        }
        if (duration < 0.0f || accel < 0.0f || decel < 0.0f)
        {
            Scr_Error("LerpViewAngleClamp times must not be negative.");
            return;
        }
        if (duration < accel + decel)
        {
            if (duration + 0.001f < accel + decel)
            {
                Scr_Error("LerpViewAngleClamp acceleration and deceleration exceed its duration.");
                return;
            }
            duration += 0.001f;
        }

        gclient_s *client = player->client;
        if (client->campaignLinkBlendActive)
        {
            const float now = static_cast<float>(level.time) * 0.001f;
            if (now < client->campaignLinkBlendStartTime + client->campaignLinkBlendDuration)
            {
                Scr_Error("cannot change view angle clamp during a player link blend.");
                return;
            }
            client->campaignLinkBlendActive = false;
        }

        rightArc = IW3Campaign_ClampLinkAngle180(rightArc);
        leftArc = IW3Campaign_ClampLinkAngle180(leftArc);
        topArc = IW3Campaign_ClampLinkAngle180(topArc);
        bottomArc = IW3Campaign_ClampLinkAngle180(bottomArc);
        const float minClamp[2] = { -topArc, -rightArc };
        const float maxClamp[2] = { bottomArc, leftArc };
        G_SetIW4CampaignViewAngleClampLerp(client, duration, accel, decel, minClamp, maxClamp);
    }

    static void IW4Campaign_WorldPointInReticleCircle(scr_entref_t entref)
    {
        gentity_s *player = GetEntity(entref);
        if (!player->client)
        {
            Scr_ObjectError("not a player entity");
            return;
        }
        if (Scr_GetNumParam() != 3)
        {
            Scr_Error("WorldPointInReticle_Circle expects a world point, field of view, and radius.");
            return;
        }

        float point[3];
        Scr_GetVector(0, point);
        const float fov = static_cast<float>(Scr_GetFloat(1));
        const float radius = static_cast<float>(Scr_GetFloat(2));
        if (!std::isfinite(point[0]) || !std::isfinite(point[1]) || !std::isfinite(point[2])
            || !std::isfinite(fov) || fov <= 0.0f || fov >= 180.0f
            || !std::isfinite(radius) || radius < 0.0f)
        {
            Scr_Error("WorldPointInReticle_Circle received an invalid point, field of view, or radius.");
            return;
        }

        const playerState_s *ps = &player->client->ps;
        const float eye[3] = {
            ps->origin[0], ps->origin[1], ps->origin[2] + ps->viewHeightCurrent
        };
        const float delta[3] = { point[0] - eye[0], point[1] - eye[1], point[2] - eye[2] };
        float forward[3], right[3], up[3];
        AngleVectors(ps->viewangles, forward, right, up);
        const float depth = delta[0] * forward[0] + delta[1] * forward[1] + delta[2] * forward[2];

        bool inside = false;
        if (depth > 0.0f)
        {
            // IW4 projects with a 640-pixel reference width and uses the
            // supplied FOV to convert the view-space point to reticle pixels.
            const float focalLength = 320.0f / std::tan(fov * 0.008726646259971648f);
            const float x = (delta[0] * right[0] + delta[1] * right[1] + delta[2] * right[2]) * focalLength;
            const float y = (delta[0] * up[0] + delta[1] * up[1] + delta[2] * up[2]) * focalLength;
            const float radiusAtDepth = radius * depth;
            inside = x * x + y * y < radiusAtDepth * radiusAtDepth;
        }

        Scr_AddBool(inside);
    }

    void IW3Campaign_SetFriendlyChain(scr_entref_t entref)
    {
        gentity_s *entity = GetEntity(entref);
        if (!entity->client || !entity->sentient)
        {
            Scr_ObjectError("Entity must be a player");
            return;
        }
        if (Scr_GetNumParam() != 1)
        {
            Scr_Error("sentient SetFriendlyChain <node>, where <none> is on a friendly chain.\n");
            return;
        }

        pathnode_t *node = Scr_GetPathnode(0, SCRIPTINSTANCE_SERVER);
        if (!node || node->constant.wChainId < 1)
        {
            Scr_Error("Friendly chain target must be a node on a friendly chain.\n");
            return;
        }
        entity->sentient->pActualChainPos = node;
    }

    // BO1 SP stores these script fields in a per-actor extension because the
    // MP actor layout has no engagement-distance members. Keep that state in
    // a sidecar and preserve the original WaW argument ordering and checks.
#if defined(KISAK_T4_ACTOR_RUNTIME)
    void T4Coop_SetEngagementMinDist(scr_entref_t entref)
    {
        T4ActorScriptExtension *state = T4Actor_GetScriptExtension(Actor_Get(entref));
        state->engageMinDist = static_cast<float>(Scr_GetFloat(0));
        state->engageMinFalloffDist = static_cast<float>(Scr_GetFloat(1));
        if (state->engageMinDist < state->engageMinFalloffDist)
        {
            Scr_Error(va("Min dist falloff must be <= min dist. [%f < %f]",
                state->engageMinDist, state->engageMinFalloffDist));
        }
    }

    void T4Coop_SetEngagementMaxDist(scr_entref_t entref)
    {
        T4ActorScriptExtension *state = T4Actor_GetScriptExtension(Actor_Get(entref));
        state->engageMaxDist = static_cast<float>(Scr_GetFloat(0));
        state->engageMaxFalloffDist = static_cast<float>(Scr_GetFloat(1));
        if (state->engageMaxFalloffDist < state->engageMaxDist)
        {
            Scr_Error(va("Max dist falloff must be >= max dist. [%f > %f]",
                state->engageMaxDist, state->engageMaxFalloffDist));
        }
    }

    void T4Coop_BloodImpact(scr_entref_t entref)
    {
        if (Scr_GetNumParam() != 1 || Scr_GetType(0) != VAR_INTEGER)
        {
            Scr_Error("USAGE: <actor> BloodImpact( <enabled> )");
            return;
        }

        gentity_s *ent = GetEntity(entref);
        if (!ent->actor)
        {
            Scr_Error("BloodImpact is only valid on an actor");
            return;
        }

        // WaW's utility scripts pass false while magic-bullet shielding an
        // AI and true when restoring normal damage reactions. Keep this
        // per-actor state alongside the other T4 actor-only script fields.
        T4Actor_GetScriptExtension(ent->actor)->skipBloodImpacts = Scr_GetInt(0) == 0;
    }

    bool T4Coop_IsCoverCandidate(actor_s *actor, pathnode_t *node)
    {
        if (!node || !IsNodeEnabled(node) || !Path_CanClaimNode(node, actor->sentient))
            return false;
        const gentity_s *target = Actor_GetTargetEntity(actor);
        const float *origin = node->constant.vOrigin;
        return !target || (target->r.currentOrigin[0] - origin[0]) * node->constant.forward[0]
                       + (target->r.currentOrigin[1] - origin[1]) * node->constant.forward[1] >= 0.0f;
    }

    void T4Coop_FindBestCoverNode(scr_entref_t entref)
    {
        pathnode_t *best = Actor_Cover_FindBestCover(Actor_Get(entref));
        if (best)
            Scr_AddPathnode(best);
    }

    void T4Coop_FindCoverNode(scr_entref_t entref)
    {
        Actor_Cover_FindCoverNode(Actor_Get(entref));
    }

    void T4Coop_UseCoverNode(scr_entref_t entref)
    {
        actor_s *actor = Actor_Get(entref);
        pathnode_t *node = Scr_GetPathnode(0, SCRIPTINSTANCE_SERVER);
        if ((actor->fixedNode && actor->sentient->pClaimedNode && actor->sentient->pClaimedNode != node)
            || Actor_KeepClaimedNode(actor))
        {
            Scr_Error("cannot change cover while the actor is keeping its current node");
            return;
        }

        const ai_state_t state = actor->eState[actor->stateLevel];
        if ((state != AIS_EXPOSED && state != AIS_TURRET) || !T4Coop_IsCoverCandidate(actor, node))
        {
            Scr_AddBool(false);
            return;
        }

        const bool alreadyAtCover = !Actor_HasPath(actor)
            && ((1u << node->constant.type) & 0x3C0u) == 0
            && Actor_PointNearNode(actor->ent->r.currentOrigin, node)
            && Actor_PointAtGoal(actor->ent->r.currentOrigin, &actor->codeGoal);
        if (!actor->ent->tagInfo && !alreadyAtCover && !Actor_FindPathToNode(actor, node, 1))
        {
            Actor_TeamMoveBlocked(actor);
            Scr_AddBool(false);
            return;
        }

        Sentient_ClaimNode(actor->sentient, node);
        if (actor->sentient->pClaimedNode != node)
        {
            Scr_AddBool(false);
            return;
        }
        if (Dvar_GetBool("ai_traceCover"))
            Com_Printf(CON_CHANNEL_SERVER, "Cover claim: actor %d node %u path %d\n",
                actor->ent->s.number, Path_ConvertNodeToIndex(node), Actor_HasPath(actor));
        if (state != AIS_EXPOSED)
            Actor_SetState(actor, AIS_EXPOSED);
        Actor_SetSubState(actor, STATE_EXPOSED_COMBAT);
        Scr_AddBool(true);
    }

    struct IW3CampaignCoverNodeRange
    {
        float minAngle;
        float maxAngle;
        float minDistanceSq;
    };

    struct IW3CampaignCoverScoreDvars
    {
        const dvar_t *coverType;
        const dvar_t *distance;
        const dvar_t *engagement;
        const dvar_t *nodeAngle;
        const dvar_t *playerLos;
        const dvar_t *priority;
        const dvar_t *targetDir;
        const dvar_t *visibility;
    };

    const IW3CampaignCoverScoreDvars &IW3Campaign_GetCoverScoreDvars()
    {
        static const IW3CampaignCoverScoreDvars dvars =
        {
            Dvar_RegisterFloat("ai_coverScore_coverType", 2.0f, 0.0f, 1.0e30f, 0x82u,
                "CoD4 campaign cover-node score weight for cover type"),
            Dvar_RegisterFloat("ai_coverScore_distance", 16.0f, 0.0f, 1.0e30f, 0x82u,
                "CoD4 campaign cover-node score weight for distance"),
            Dvar_RegisterFloat("ai_coverScore_engagement", 4.0f, 0.0f, 1.0e30f, 0x82u,
                "CoD4 campaign cover-node score weight for engagement distance"),
            Dvar_RegisterFloat("ai_coverScore_nodeAngle", 4.0f, 0.0f, 1.0e30f, 0x82u,
                "CoD4 campaign cover-node score weight for node angle"),
            Dvar_RegisterFloat("ai_coverScore_playerLos", 8.0f, 0.0f, 1.0e30f, 0x82u,
                "CoD4 campaign cover-node score weight for player line of sight"),
            Dvar_RegisterFloat("ai_coverScore_priority", 8.0f, 0.0f, 1.0e30f, 0x82u,
                "CoD4 campaign cover-node score weight for mapper priority"),
            Dvar_RegisterFloat("ai_coverScore_targetDir", 4.0f, 0.0f, 1.0e30f, 0x82u,
                "CoD4 campaign cover-node score weight for target direction"),
            Dvar_RegisterFloat("ai_coverScore_visibility", 8.0f, 0.0f, 1.0e30f, 0x82u,
                "CoD4 campaign cover-node score weight for visibility")
        };
        return dvars;
    }

    void IW3Campaign_InitCoverNodeRange(const pathnode_t *node, IW3CampaignCoverNodeRange *range)
    {
        switch (node->constant.type)
        {
        case NODE_COVER_STAND:
        case NODE_COVER_CROUCH:
        case NODE_CONCEALMENT_STAND:
        case NODE_CONCEALMENT_CROUCH:
            range->minAngle = 315.0f;
            range->maxAngle = 45.0f;
            range->minDistanceSq = 81225.0f;
            break;
        case NODE_COVER_CROUCH_WINDOW:
            range->minAngle = 350.0f;
            range->maxAngle = 10.0f;
            range->minDistanceSq = 81225.0f;
            break;
        case NODE_COVER_PRONE:
        case NODE_CONCEALMENT_PRONE:
            range->minAngle = 330.0f;
            range->maxAngle = 30.0f;
            range->minDistanceSq = node->constant.type == NODE_COVER_PRONE ? 640000.0f : 81225.0f;
            break;
        case NODE_COVER_RIGHT:
        case NODE_COVER_WIDE_RIGHT:
            range->minAngle = 300.0f;
            range->maxAngle = 14.0f;
            range->minDistanceSq = 81225.0f;
            break;
        case NODE_COVER_LEFT:
        case NODE_COVER_WIDE_LEFT:
            range->minAngle = 348.0f;
            range->maxAngle = 60.0f;
            range->minDistanceSq = 81225.0f;
            break;
        case NODE_TURRET:
            range->minAngle = 305.0f;
            range->maxAngle = 55.0f;
            range->minDistanceSq = 81225.0f;
            break;
        default:
            range->minAngle = 305.0f;
            range->maxAngle = 55.0f;
            range->minDistanceSq = 0.0f;
            break;
        }
    }

    bool IW3Campaign_IsWithinCoverNodeAngle(const float *position, const pathnode_t *node,
        const IW3CampaignCoverNodeRange &range)
    {
        float angle = RAD2DEG(atan2f(position[1] - node->constant.vOrigin[1],
            position[0] - node->constant.vOrigin[0]));
        angle = AngleNormalize360(angle - node->constant.fAngle);
        return range.minAngle <= range.maxAngle
            ? angle >= range.minAngle && angle <= range.maxAngle
            : angle >= range.minAngle || angle <= range.maxAngle;
    }

    bool IW3Campaign_IsValidCoverNode(actor_s *actor, const pathnode_t *node)
    {
        if (!node || !Path_CanClaimNode(node, actor->sentient))
            return false;

        const gentity_s *target = Actor_GetTargetEntity(actor);
        if (target && (target->r.currentOrigin[0] - node->constant.vOrigin[0]) * node->constant.forward[0]
            + (target->r.currentOrigin[1] - node->constant.vOrigin[1]) * node->constant.forward[1] < 0.0f)
            return false;

        const sentient_s *targetSentient = Actor_GetTargetSentient(actor);
        if (targetSentient)
            Sentient_NearestNode(const_cast<sentient_s *>(targetSentient));

        if (target && Actor_CanSeeEnemy(actor))
        {
            IW3CampaignCoverNodeRange range{};
            IW3Campaign_InitCoverNodeRange(node, &range);
            if (Vec2DistanceSq(target->r.currentOrigin, node->constant.vOrigin) < range.minDistanceSq
                || !IW3Campaign_IsWithinCoverNodeAngle(target->r.currentOrigin, node, range))
                return false;
        }

        return true;
    }

    float IW3Campaign_GetCoverDistanceMetric(actor_s *actor, const pathnode_t *node,
        const IW3CampaignCoverScoreDvars &weights)
    {
        const float distanceSq = Vec3DistanceSq(actor->ent->r.currentOrigin, node->constant.vOrigin);
        return (1.0f - (std::min)(distanceSq, 1440000.0f) * 0.00000069444445f)
            * weights.distance->current.value;
    }

    float IW3Campaign_GetCoverEngagementScore(actor_s *actor, const pathnode_t *node)
    {
        const gentity_s *target = Actor_GetTargetEntity(actor);
        if (!target)
            return 0.0f;

        const T4ActorScriptExtension &engagement = *T4Actor_GetScriptExtension(actor);
        const float distance = sqrtf(Vec3DistanceSq(target->r.currentOrigin, node->constant.vOrigin));
        if (distance < engagement.engageMinFalloffDist || distance > engagement.engageMaxFalloffDist)
            return 0.0f;
        if (distance < engagement.engageMinDist)
            return (distance - engagement.engageMinFalloffDist)
                / (engagement.engageMinDist - engagement.engageMinFalloffDist);
        if (distance > engagement.engageMaxDist)
            return (engagement.engageMaxFalloffDist - distance)
                / (engagement.engageMaxFalloffDist - engagement.engageMaxDist);
        return 1.0f;
    }

    float IW3Campaign_GetCoverNodeAngleScore(actor_s *actor, const pathnode_t *node)
    {
        const gentity_s *target = Actor_GetTargetEntity(actor);
        if (!target || !Actor_CanSeeEnemy(actor))
            return 0.0f;

        IW3CampaignCoverNodeRange range{};
        IW3Campaign_InitCoverNodeRange(node, &range);
        return IW3Campaign_IsWithinCoverNodeAngle(target->r.currentOrigin, node, range) ? 1.0f : 0.0f;
    }

    float IW3Campaign_GetCoverTargetDirScore(actor_s *actor, const pathnode_t *node)
    {
        const gentity_s *target = Actor_GetTargetEntity(actor);
        if (!target)
            return 0.0f;
        if (Actor_PointNearNode(actor->ent->r.currentOrigin, node))
            return 1.0f;

        float toTarget[2] = { target->r.currentOrigin[0] - node->constant.vOrigin[0],
            target->r.currentOrigin[1] - node->constant.vOrigin[1] };
        float toNode[2] = { node->constant.vOrigin[0] - actor->ent->r.currentOrigin[0],
            node->constant.vOrigin[1] - actor->ent->r.currentOrigin[1] };
        Vec2Normalize(toTarget);
        Vec2Normalize(toNode);
        return 0.5f * (1.0f + toNode[0] * toTarget[0] + toNode[1] * toTarget[1]);
    }

    float IW3Campaign_GetCoverNodeMetric(actor_s *actor, const pathnode_t *node,
        const IW3CampaignCoverScoreDvars &weights)
    {
        sentient_s *targetSentient = Actor_GetTargetSentient(actor);
        const pathnode_t *targetNode = targetSentient ? Sentient_NearestNode(targetSentient) : nullptr;
        const float visibility = !targetNode || Path_NodesVisible(node, targetNode) ? 1.0f : 0.0f;
        const float coverType = ((1u << node->constant.type) & 0x1C00u) ? 0.0f : 1.0f;
        const float nodeAngle = IW3Campaign_GetCoverNodeAngleScore(actor, node);
        const float targetDirection = IW3Campaign_GetCoverTargetDirScore(actor, node);
        const float playerLos = node->dynamic.inPlayerLOSTime >= level.time
            && actor->sentient->eTeam == TEAM_ALLIES ? 0.0f : 1.0f;
        const float priority = (node->constant.spawnflags & 0x40u) ? 1.0f : 0.0f;

        return IW3Campaign_GetCoverDistanceMetric(actor, node, weights)
            + IW3Campaign_GetCoverEngagementScore(actor, node) * weights.engagement->current.value
            + visibility * weights.visibility->current.value
            + coverType * weights.coverType->current.value
            + nodeAngle * weights.nodeAngle->current.value
            + targetDirection * weights.targetDir->current.value
            + playerLos * weights.playerLos->current.value
            + priority * weights.priority->current.value;
    }

    void IW3Campaign_FindBestCoverNode(scr_entref_t entref)
    {
        actor_s *actor = Actor_Get(entref);
        pathsort_t candidates[256];
        const int candidateCount = Path_NodesInCylinder(actor->codeGoal.pos, actor->codeGoal.radius,
            actor->codeGoal.height, candidates, ARRAY_COUNT(candidates), 270332);
        const IW3CampaignCoverScoreDvars &weights = IW3Campaign_GetCoverScoreDvars();
        int validCount = 0;

        for (int i = 0; i < candidateCount; ++i)
        {
            pathnode_t *node = candidates[i].node;
            if (!IW3Campaign_IsValidCoverNode(actor, node)
                || actor->codeGoal.volume && !SV_EntityContact(node->constant.vOrigin,
                    node->constant.vOrigin, actor->codeGoal.volume))
                continue;

            candidates[validCount] = candidates[i];
            candidates[validCount].distMetric = IW3Campaign_GetCoverDistanceMetric(actor, node, weights);
            candidates[validCount].metric = IW3Campaign_GetCoverNodeMetric(actor, node, weights)
                - candidates[validCount].distMetric;
            ++validCount;
        }

        const auto sortByMetric = [](const pathsort_t &left, const pathsort_t &right)
        {
            return left.metric < right.metric;
        };
        std::sort(candidates, candidates + validCount, sortByMetric);
        for (int i = 0; i < validCount; ++i)
        {
            if (candidates[i].node != actor->sentient->pClaimedNode || i == validCount - 1)
                candidates[i].metric += candidates[i].distMetric;
        }
        std::sort(candidates, candidates + validCount, sortByMetric);
        if (validCount > 0)
            Scr_AddPathnode(candidates[validCount - 1].node);
    }

    void IW3Campaign_UseCoverNode(scr_entref_t entref)
    {
        actor_s *actor = Actor_Get(entref);
        if (actor->fixedNode)
        {
            Scr_Error("cannot change node when using fixedNode mode");
            return;
        }
        if (Actor_KeepClaimedNode(actor))
        {
            Scr_Error("cannot change node when keepclaimednode is set");
            return;
        }

        pathnode_t *node = Scr_GetPathnode(0, SCRIPTINSTANCE_SERVER);
        const ai_state_t state = actor->eState[actor->stateLevel];
        if ((state != AIS_EXPOSED && state != AIS_TURRET) || !IW3Campaign_IsValidCoverNode(actor, node))
        {
            Scr_AddBool(false, SCRIPTINSTANCE_SERVER);
            return;
        }

        const bool alreadyAtCover = !Actor_HasPath(actor)
            && ((1u << node->constant.type) & 0x3C0u) == 0
            && Actor_PointNearNode(actor->ent->r.currentOrigin, node)
            && Actor_PointAtGoal(actor->ent->r.currentOrigin, &actor->codeGoal);
        if (!actor->ent->tagInfo && !alreadyAtCover && !Actor_FindPathToNode(actor, node, 1))
        {
            Actor_TeamMoveBlocked(actor);
            Scr_AddBool(false, SCRIPTINSTANCE_SERVER);
            return;
        }

        Sentient_ClaimNode(actor->sentient, node);
        if (actor->sentient->pClaimedNode != node)
        {
            Scr_AddBool(false, SCRIPTINSTANCE_SERVER);
            return;
        }
        actor->iPotentialCoverNodeCount = 0;
        if (state != AIS_EXPOSED)
            Actor_SetState(actor, AIS_EXPOSED);
        Actor_SetSubState(actor, STATE_EXPOSED_COMBAT);
        Scr_AddBool(true, SCRIPTINSTANCE_SERVER);
    }

    void IW3Campaign_SetEngagementMinDist(scr_entref_t entref)
    {
        T4ActorScriptExtension *state = T4Actor_GetScriptExtension(Actor_Get(entref));
        state->engageMinDist = Scr_GetFloat(0);
        state->engageMinFalloffDist = Scr_GetFloat(1);
        if (state->engageMinDist < state->engageMinFalloffDist)
            Scr_Error(va("Min dist falloff must be <= min dist. [%f < %f]",
                state->engageMinDist, state->engageMinFalloffDist));
    }

    void IW3Campaign_SetEngagementMaxDist(scr_entref_t entref)
    {
        T4ActorScriptExtension *state = T4Actor_GetScriptExtension(Actor_Get(entref));
        state->engageMaxDist = Scr_GetFloat(0);
        state->engageMaxFalloffDist = Scr_GetFloat(1);
        if (state->engageMaxFalloffDist < state->engageMaxDist)
            Scr_Error(va("Max dist falloff must be >= max dist. [%f > %f]",
                state->engageMaxDist, state->engageMaxFalloffDist));
    }

    bool IW3Campaign_TurretCanTargetSentient(gentity_s *turret, const sentient_s *target)
    {
#if defined(KISAK_UNIFIED_RUNTIME)
        // IW4 sentry ownership excludes the owner from automatic target
        // selection. Store entity number plus generation in turretInfo so
        // checkpoint capture never retains an EntHandle registry pointer.
        if (DB_IsIW4CampaignSession() && turret && turret->pTurretInfo && target && target->ent
            && turret->pTurretInfo->iw4SentryOwnerEntityNum == target->ent->s.number
            && turret->pTurretInfo->iw4SentryOwnerUseCount == target->ent->useCount)
            return false;
#endif
        float muzzlePosition[3];
        if (!G_DObjGetWorldTagPos(turret, scr_const.tag_flash, muzzlePosition))
            return false;

        float targetPosition[3];
        Sentient_GetEyePosition(target, targetPosition);
        float toTarget[3] = {
            targetPosition[0] - muzzlePosition[0],
            targetPosition[1] - muzzlePosition[1],
            targetPosition[2] - muzzlePosition[2]
        };
        float desiredAngles[3];
        vectosignedangles(toTarget, desiredAngles);

        const auto *info = turret->pTurretInfo;
        const float relativeYaw = AngleSubtract(desiredAngles[1], turret->r.currentAngles[1]);
        const float relativePitch = AngleSubtract(desiredAngles[0], turret->r.currentAngles[0]);
        return relativeYaw >= info->arcmin[1] && relativeYaw <= info->arcmax[1]
            && relativePitch >= info->arcmin[0] && relativePitch <= info->arcmax[0];
    }

    bool IW3Campaign_TurretSightBlocked(const float *start, const float *end, int passEntity1, int passEntity2)
    {
        int hit = 0;
        SV_SightTrace(&hit, start, (float *)vec3_origin, (float *)vec3_origin, end,
            passEntity1, passEntity2, 8394755);
        return hit != 0;
    }

    bool IW3Campaign_TurretCanUseAuto(gentity_s *turret, actor_s *actor)
    {
        auto *info = turret->pTurretInfo;
        if (actor->pTurret && actor->pTurret != turret)
        {
            const float currentTurretDist = Vec2DistanceSq(actor->ent->r.currentOrigin, actor->pTurret->r.currentOrigin);
            const float candidateTurretDist = Vec2DistanceSq(actor->ent->r.currentOrigin, turret->r.currentOrigin);
            if (currentTurretDist >= candidateTurretDist)
                return false;
        }

        sentient_s *target = Actor_GetTargetSentient(actor);
        if (!target)
            return true;

        const sentient_info_t *sentientInfo = &actor->sentientInfo[target - level.sentients];
        const WeaponDef *weaponDef = BG_GetWeaponDef(turret->s.weapon);
        const int suppressTime = weaponDef
            ? static_cast<int>(weaponDef->suppressTime * 1000.0f) : 0;
        if (level.time - sentientInfo->lastKnownPosTime >= suppressTime)
            return true;

        const float *targetOrigin = target->ent->r.currentOrigin;
        float delta[3] = {
            targetOrigin[0] - turret->r.currentOrigin[0],
            targetOrigin[1] - turret->r.currentOrigin[1],
            targetOrigin[2] - turret->r.currentOrigin[2]
        };
        const float distanceSq = delta[0] * delta[0] + delta[1] * delta[1] + delta[2] * delta[2];
        if (Vec2DistanceSq(targetOrigin, sentientInfo->vLastKnownPos) >= 4096.0f)
            return true;

        if (sentientInfo->VisCache.bVisible)
        {
            if (IW3Campaign_TurretCanTargetSentient(turret, target))
                return true;
        }
        else
        {
            float forward[3];
            AngleVectors(turret->r.currentAngles, forward, nullptr, nullptr);
            const float distance = sqrtf(distanceSq);
            const float inverseDistance = distance > 0.0f ? 1.0f / distance : 0.0f;
            const float forwardDot = forward[0] * delta[0] * inverseDistance
                + forward[1] * delta[1] * inverseDistance
                + forward[2] * delta[2] * inverseDistance;
            const float yawArcWidth = I_fabs(info->arcmax[1] - info->arcmin[1]);
            const float forwardAngleDot = cosf(DEG2RAD(CLAMP(yawArcWidth, 90.0f, 180.0f)));
            if (forwardDot >= forwardAngleDot)
                return true;
        }

        float weaponTagPosition[3];
        float aimTagPosition[3];
        if (!G_DObjGetWorldTagPos(turret, scr_const.tag_weapon, weaponTagPosition)
            || !G_DObjGetWorldTagPos(turret, scr_const.tag_aim, aimTagPosition))
            return false;

        float weaponToAim[2] = {
            weaponTagPosition[0] - aimTagPosition[0],
            weaponTagPosition[1] - aimTagPosition[1]
        };
        Vec2Normalize(weaponToAim);
        float traceStart[3] = {
            weaponToAim[0] * 30.0f + weaponTagPosition[0],
            weaponToAim[1] * 30.0f + weaponTagPosition[1],
            aimTagPosition[2]
        };
        float eyePosition[3];
        Sentient_GetEyePosition(target, eyePosition);
        return IW3Campaign_TurretSightBlocked(traceStart, eyePosition,
            actor->ent->s.number, target->ent->s.number);
    }

    bool IW3Campaign_ActorCanUseTurret(actor_s *actor, gentity_s *turret)
    {
        if (!actor || !turret || !turret->pTurretInfo)
            return false;
        if (actor->pTurret == turret)
            return true;
        if (turret->active)
            return false;

        sentient_s *target = Actor_GetTargetSentient(actor);
        if ((turret->pTurretInfo->flags & TURRET_AUTO) != 0)
            return IW3Campaign_TurretCanUseAuto(turret, actor);
        if (!target || Vec3DistanceSq(actor->ent->r.currentOrigin,
            target->ent->r.currentOrigin) >= 65536.0f)
            return true;
        return IW3Campaign_TurretCanUseAuto(turret, actor);
    }

    void IW3Campaign_CanUseTurret(scr_entref_t entref)
    {
        actor_s *actor = Actor_Get(entref);
        gentity_s *turret = Scr_GetEntity(0);
        if (!turret->pTurretInfo)
        {
            Scr_ParamError(0, "can only use a turret");
            return;
        }
        Scr_AddBool(IW3Campaign_ActorCanUseTurret(actor, turret), SCRIPTINSTANCE_SERVER);
    }

    struct T4ActorMethod
    {
        const char *name;
        void (*handler)(scr_entref_t);
    };

    static void T4Coop_StopShoot(scr_entref_t entref)
    {
        actor_s *actor = Actor_Get(entref);
        // Retail T4 stopshoot clears EF_FIRING (0x40) from entityState.lerp.
        actor->ent->s.lerp.eFlags &= ~0x40u;
    }

    const T4ActorMethod s_t4ActorMethods[] =
    {
        { "bloodimpact", T4Coop_BloodImpact },
        { "stopshoot", T4Coop_StopShoot },
        { "findbestcovernode", T4Coop_FindBestCoverNode },
        { "findcovernode", T4Coop_FindCoverNode },
        { "usecovernode", T4Coop_UseCoverNode },
        { "makefakeai", T4Coop_MakeFakeAI },
        { "setengagementmindist", T4Coop_SetEngagementMinDist },
        { "setengagementmaxdist", T4Coop_SetEngagementMaxDist },
        { "startscriptedanim", JSG_StartScriptedAnim },
        { "setaimanims", T4ActorCmd_SetAimAnims },
        { "aimatpos", T4ActorCmd_AimAtPos },
    };
#endif

    // These are SP actor method names actually referenced by the retail WaW
    // scripts inspected so far. They are NOT implementations: allowing the
    // shared library to link exposes unrelated startup work, while executing
    // any one still fails at the precise call site with its name. Existing MP
    // methods take precedence. Replace each handler with the real actor system.
#define T4_MISSING_ACTOR_METHODS(X) \
    X(shoot) X(shootblank) X(updateplayersightaccuracy) X(findbestcovernode) \
    X(usecovernode) X(reacquirestep) X(findreacquirenode) X(getreacquirenode) \
    X(usereacquirenode) X(findreacquiredirectpath) X(trimpathtoattack) X(reacquiremove) \
    X(findreacquireproximatepath) X(flagenemyunattackable) X(enterprone) X(exitprone) \
    X(setproneanimnodes) X(updateprone) X(setlookat) X(setlookatyawlimits) X(stoplookat) \
    X(canshoot) X(cansee) X(dropweapon) X(maymovetopoint) X(teleport) X(isstanceallowed) \
    X(issuppressed) X(checkgrenadethrow) X(throwgrenade) X(useturret) X(animmode) \
    X(traversemode) X(magicgrenade) X(magicgrenademanual) \
    X(orientmode) X(getmotionangle) X(getanglestolikelyenemypath) X(trackscriptstate) \
    X(canattackenemynode) X(checkgrenadethrowpos) X(setgoalnode) X(setgoalpos) \
    X(setgoalentity) X(clearfixednodesafevolume) X(isingoal) X(nearnode) X(clearenemy) \
    X(setflashbanged) X(getflashbangedstrength) X(startcoverarrival) \
    X(checkcoverexitposwithpath) X(melee) X(clearpitchorient) X(maymovefrompointtopoint) \
    X(allowedstances) X(pickupgrenade) X(stopuseturret) X(canuseturret) \
    X(getclosestenemysqdist) \
    X(getturret) X(beginprediction) X(endprediction) X(lerpposition) X(predictoriginandangles) \
    X(predictanim) X(gethitenttype) X(gethityaw) X(getgroundenttype) X(isdeflected) X(animcustom) \
    X(getnegotiationstartnode) X(getnegotiationendnode) X(checkprone) X(pushplayer) \
    X(setgoalvolume) X(setfixednodesafevolume) X(setruntopos) \
    X(isknownenemyinradius) X(isknownenemyinvolume) \
    X(setengagementmindist) X(setengagementmaxdist) X(startscriptedanim)
#define T4_DECLARE_MISSING_ACTOR(name) \
    void T4Coop_MissingActor_##name(scr_entref_t) \
    { Scr_Error("WaW actor method '" #name "' is not implemented"); }
    T4_MISSING_ACTOR_METHODS(T4_DECLARE_MISSING_ACTOR)
#undef T4_DECLARE_MISSING_ACTOR

    struct T4MissingActorMethod
    {
        const char *name;
        void (*handler)(scr_entref_t);
    };
#define T4_ACTOR_METHOD_ENTRY(name) { #name, T4Coop_MissingActor_##name },
    const T4MissingActorMethod s_t4MissingActorMethods[] = {
        T4_MISSING_ACTOR_METHODS(T4_ACTOR_METHOD_ENTRY)
    };
#undef T4_ACTOR_METHOD_ENTRY
#undef T4_MISSING_ACTOR_METHODS

    void T4Coop_GetShootAtPosition(scr_entref_t entref)
    {
        gentity_s *ent = GetEntity(entref);
        float position[3];
        if (ent->client)
            G_GetPlayerViewOrigin(&ent->client->ps, position);
        else
        {
            const unsigned int eyeTag = SL_GetString("tag_eye", 0);
            const bool hasEye = GScr_UpdateTagInternal(ent, eyeTag, &level.cachedTagMat, 0) != 0;
            SL_RemoveRefToString(eyeTag);
            if (hasEye)
            {
                for (int i = 0; i < 3; ++i)
                    position[i] = level.cachedTagMat.tagMat[3][i];
            }
            else
            {
                float axes[3][3], center[3];
                AnglesToAxis(ent->r.currentAngles, axes);
                for (int i = 0; i < 3; ++i)
                    center[i] = (ent->r.mins[i] + ent->r.maxs[i]) * 0.5f;
                MatrixTransformVector(center, axes, position);
                for (int i = 0; i < 3; ++i)
                    position[i] += ent->r.currentOrigin[i];
            }
        }
        Scr_AddVector(position);
    }

    void IW3Campaign_GetShootAtPosition(scr_entref_t entref)
    {
        gentity_s *ent = GetEntity(entref);
        float position[3];
        if (ent->sentient)
        {
            Sentient_GetEyePosition(ent->sentient, position);
        }
        else
        {
            const uint32_t eyeTag = SL_GetString("tag_eye", 0);
            const bool hasEye = GScr_UpdateTagInternal(ent, eyeTag, &level.cachedTagMat, 0) != 0;
            SL_RemoveRefToString(eyeTag);
            if (hasEye)
            {
                for (int i = 0; i < 3; ++i)
                    position[i] = level.cachedTagMat.tagMat[3][i];
            }
            else
            {
                G_EntityCentroid(ent, position);
            }
        }
        Scr_AddVector(position);
    }

    void T4Coop_SetSavedDvar()
    {
        const char *name = Scr_GetString(0);
        char message[1024];
        const char *value;
        if (Scr_GetType(1) == VAR_ISTRING)
        {
            Scr_ConstructMessageString(1, Scr_GetNumParam() - 1, "Dvar Value", message, sizeof(message));
            value = message;
        }
        else
            value = Scr_GetString(1);

        if (!Dvar_IsValidName(name))
        {
            Scr_Error(va("Dvar %s has an invalid dvar name", name));
            return;
        }
        const dvar_s *dvar = Dvar_FindVar(name);
        if (!dvar)
        {
            Scr_Error(va("SetSavedDvar(): The dvar \"%s\" does not exist.", name));
            return;
        }
        if (!(dvar->flags & DVAR_SAVED))
        {
            Scr_Error("SetSavedDvar can only be called on dvars with the SAVED flag set");
            return;
        }
        char clean[1024]{};
        for (unsigned int i = 0; i < sizeof(clean) - 1 && value[i]; ++i)
            clean[i] = value[i] == '"' ? '\'' : value[i];
        Dvar_SetFromStringByNameFromSource(name, clean, DVAR_SOURCE_SCRIPT);
    }

    void T4Coop_SetExploderId(scr_entref_t entref)
    {
        if (entref.classnum || entref.entnum >= MAX_GENTITIES)
        {
            Scr_Error("setexploderid requires a script entity");
            return;
        }
        gentity_s *ent = &g_entities[entref.entnum];
        if (ent->s.eType != ET_SCRIPTMOVER)
        {
            Scr_Error("setexploderid requires a script mover");
            return;
        }
        ent->s.lerp.u.scriptMover.exploderIndex = Scr_GetInt(0);
    }

    void T4Coop_GetWeaponClipModel()
    {
        const char *name = Scr_GetString(0);
        const unsigned int index = G_GetWeaponIndexForName(name);
        if (index && BG_GetWeaponDef(index)->worldClipModel)
            Scr_AddString(XModelGetName(BG_GetWeaponDef(index)->worldClipModel));
        else
        {
            if (!index && *name && I_stricmp(name, "none"))
                Com_Printf(CON_CHANNEL_PARSERSCRIPT, "unknown weapon '%s' in getWeaponClipModel\n", name);
            Scr_AddString("");
        }
    }

    void T4Coop_GetPlayers()
    {
        if (DB_IsT4CoopSession())
        {
            static int zombieCallerTraceCount = 0;
            static int getPlayersTraceCount = 0;
            const int frameCount = std::clamp(scrVmPub.function_count, 0, 31);
            bool zombieSpawnerCaller = false;
            for (int frame = 0; frame <= frameCount; ++frame)
            {
                const char *codePos = scrVmPub.function_frame_start[frame].fs.pos;
                if (!codePos)
                    continue;
                char *filename = nullptr;
                int line = 0;
                Scr_GetFileAndLine(codePos, &filename, &line);
                if (filename && strstr(filename, "_zombiemode_spawner"))
                    zombieSpawnerCaller = true;
            }
            if (getPlayersTraceCount < 32)
            {
                ++getPlayersTraceCount;
                Com_Printf(CON_CHANNEL_SERVER, "T4 getplayers call trace %d (spawner caller %d).\n",
                    getPlayersTraceCount, zombieSpawnerCaller);
                for (int frame = 0; frame <= frameCount; ++frame)
                {
                    const char *codePos = scrVmPub.function_frame_start[frame].fs.pos;
                    if (!codePos)
                        continue;
                    char *filename = nullptr;
                    int line = 0;
                    Scr_GetFileAndLine(codePos, &filename, &line);
                    if (filename)
                        Com_Printf(CON_CHANNEL_SERVER, "T4 getplayers frame %d: %s:%d.\n",
                            frame, filename, line);
                }
            }
            if (zombieSpawnerCaller && zombieCallerTraceCount < 20)
            {
                ++zombieCallerTraceCount;
                Com_Printf(CON_CHANNEL_SERVER, "T4 zombie spawner entered getplayers (trace %d).\n",
                    zombieCallerTraceCount);
                for (int frame = 0; frame <= frameCount; ++frame)
                {
                    const char *codePos = scrVmPub.function_frame_start[frame].fs.pos;
                    if (!codePos)
                        continue;
                    char *filename = nullptr;
                    int line = 0;
                    Scr_GetFileAndLine(codePos, &filename, &line);
                    if (filename)
                        Com_Printf(CON_CHANNEL_SERVER, "T4 zombie getplayers frame %d: %s:%d.\n",
                            frame, filename, line);
                }
            }
        }
        bool filterTeam = false;
        team_t team = TEAM_FREE;
        if (Scr_GetNumParam() > 1)
        {
            Scr_Error("USAGE: getplayers( [team] )");
            return;
        }
        if (Scr_GetNumParam() == 1)
        {
            const char *name = Scr_GetString(0);
            filterTeam = true;
            if (!strcmp(name, "allies")) team = TEAM_ALLIES;
            else if (!strcmp(name, "axis")) team = TEAM_AXIS;
            else if (!strcmp(name, "spectator")) team = TEAM_SPECTATOR;
            else if (!strcmp(name, "all")) filterTeam = false;
            else if (!strcmp(name, "neutral"))
            {
                Scr_Error("getplayers: WaW neutral-team mapping is not implemented");
                return;
            }
            else
            {
                Scr_ParamError(0, va("unknown team '%s' passed to getplayers", name));
                return;
            }
        }
        Scr_MakeArray();
        for (int i = 0; i < level.maxclients; ++i)
        {
            gentity_s *ent = &g_entities[i];
            if (!ent->client || ent->client->sess.connected != CON_CONNECTED)
                continue;
            if (filterTeam && ent->client->sess.cs.team != team)
                continue;
            Scr_AddEntity(ent);
            Scr_AddArray();
        }
    }

    void T4Coop_IsGodMode()
    {
        // Match the existing IW3 SP query: either god-mode flag counts, and
        // non-entity values return false instead of being treated as players.
        const bool protectedEntity = Scr_GetType(0) == VAR_POINTER
            && Scr_GetPointerType(0) == VAR_ENTITY
            && (Scr_GetEntity(0)->flags & (FL_GODMODE | FL_DEMI_GODMODE)) != 0;
        Scr_AddInt(protectedEntity ? 1 : 0);
    }

    void IW3Campaign_IsGodMode()
    {
        const bool protectedEntity = Scr_GetType(0) == VAR_POINTER
            && Scr_GetPointerType(0) == VAR_ENTITY
            && (Scr_GetEntity(0)->flags & (FL_GODMODE | FL_DEMI_GODMODE)) != 0;
        Scr_AddInt(protectedEntity ? 1 : 0);
    }

    void IW3Campaign_GetKeyBinding()
    {
        char bindings[2][128]{};
        const int bindCount = CL_GetKeyBinding(0, Scr_GetString(0), bindings);
        Scr_MakeArray();
        Scr_AddIString(bindings[0]);
        Scr_AddArrayStringIndexed(scr_const.key1);
        Scr_AddIString(bindings[1]);
        Scr_AddArrayStringIndexed(scr_const.key2);
        Scr_AddInt(bindCount);
        const unsigned short count = SL_GetString("count", 0);
        Scr_AddArrayStringIndexed(count);
        SL_RemoveRefToString(count);
    }

    void IW4Campaign_IsLinked(scr_entref_t entref)
    {
        // IW4's entity method reports whether the entity currently has a
        // parent link.  tagInfo is the server-side link record used by the
        // CoD4 SP link/unlink implementation; r.linked only describes spatial
        // server linking and is not the script-visible attachment state.
        gentity_s *ent = GetEntity(entref);
        Scr_AddInt(ent->tagInfo && ent->tagInfo->parent ? 1 : 0);
    }

    void IW3Campaign_GiveAchievement()
    {
        if (Scr_GetNumParam() != 1)
        {
            Scr_ParamError(0, "giveachievement [name]");
            return;
        }
        // The CoD4 PC server implementation also leaves the platform award
        // call disabled. Consume the authored name and preserve script flow.
        (void)Scr_GetString(0);
    }

    void T4Coop_VectorCross()
    {
        float a[3], b[3], result[3];
        Scr_GetVector(0, a);
        Scr_GetVector(1, b);
        Vec3Cross(a, b, result);
        Scr_AddVector(result);
    }

    // WaW animscripts use these to place an entity at the start of an
    // animation. These mirror the preserved SP implementations and use the
    // real runtime animation tree and root-motion deltas.
    void T4Coop_GetStartOrigin()
    {
        float origin[3], angles[3], rot[3], trans[3], rotatedOrigin[3];
        Scr_GetVector(0, origin);
        Scr_GetVector(1, angles);
        const scr_anim_s anim = Scr_GetAnim(2, nullptr);
        const XAnim_s *anims = Scr_GetAnims(anim.tree);
        XAnimGetAbsDelta(anims, anim.index, rot, trans, 0.0f);

        float axisStorage[12];
        axisStorage[9] = origin[0];
        axisStorage[10] = origin[1];
        axisStorage[11] = origin[2];
        AnglesToAxis(angles, reinterpret_cast<float (*)[3]>(axisStorage));
        MatrixTransformVector43(trans, reinterpret_cast<const mat4x3 &>(axisStorage), rotatedOrigin);
        Scr_AddVector(rotatedOrigin);
    }

    void T4Coop_GetCycleOriginOffset()
    {
        float angles[3], start[3], end[3], rotation[2], offset[3], worldOffset[3];
        mat3x3 axis;
        Scr_GetVector(0, angles);
        const scr_anim_s anim = Scr_GetAnim(1, nullptr);
        const XAnim_s *anims = Scr_GetAnims(anim.tree);
        XAnimGetAbsDelta(anims, anim.index, rotation, start, 0.0f);
        XAnimGetAbsDelta(anims, anim.index, rotation, end, 1.0f);
        Vec3Sub(end, start, offset);
        AnglesToAxis(angles, axis);
        MatrixTransformVector(offset, axis, worldOffset);
        Scr_AddVector(worldOffset);
    }

    void T4Coop_GetStartAngles()
    {
        float pos[3], angles[3];
        Scr_GetVector(0, pos);
        Scr_GetVector(1, angles);
        const scr_anim_s anim = Scr_GetAnim(2, nullptr);
        const XAnim_s *anims = Scr_GetAnims(anim.tree);
        float rot[3], trans[3];
        XAnimGetAbsDelta(anims, anim.index, rot, trans, 0.0f);

        mat3x3 axis{};
        axis[2][0] = pos[0];
        axis[2][1] = pos[1];
        axis[2][2] = pos[2];
        AnglesToAxis(angles, axis);
        mat3x3 yawAxis{}, result{};
        YawToAxis(RotationToYaw(rot), yawAxis);
        MatrixMultiply(yawAxis, axis, result);
        float finalAngles[3];
        AxisToAngles(result, finalAngles);
        Scr_AddVector(finalAngles);
    }

    void T4Coop_ClientSysRegister()
    {
        const char *name = Scr_GetString(0);
        // 3-byte info-string prefix plus two hex bytes per name byte must
        // fit, including the terminator, into the engine's 1024-byte limit.
        if (!name || !*name || strlen(name) > 510)
        {
            Scr_ParamError(0, "client system name must contain 1 to 510 bytes");
            return;
        }
        for (int i = 0; i < T4_CLIENT_SYSTEM_COUNT; ++i)
        {
            if (!s_t4ClientSystemNames[i].empty() && !I_stricmp(s_t4ClientSystemNames[i].c_str(), name))
            {
                Scr_AddInt(i);
                return;
            }
        }
        for (int i = 0; i < T4_CLIENT_SYSTEM_COUNT; ++i)
        {
            if (!s_t4ClientSystemNames[i].empty())
                continue;
            char existing[1024];
            SV_GetConfigstring(T4_CLIENT_SYSTEM_FIRST + i, existing, sizeof(existing));
            if (*existing)
            {
                Scr_Error("co-op client system configstring range is already in use");
                return;
            }
            const std::string config = "\\n\\" + T4EncodeClientSystemName(name);
            s_t4ClientSystemNames[i] = name;
            SV_SetConfigstring(T4_CLIENT_SYSTEM_FIRST + i, config.c_str());
            Scr_AddInt(i);
            return;
        }
        Scr_Error("maximum number of co-op client systems exceeded");
    }

    void T4Coop_SendClientSysState(int clientNum)
    {
        const int id = Scr_GetInt(0);
        if (id < 0 || id >= T4_CLIENT_SYSTEM_COUNT || s_t4ClientSystemNames[id].empty())
        {
            Scr_ParamError(0, "client system is not registered");
            return;
        }

        const char *newState = Scr_GetString(1);
        char encodedState[1024];
        I_strncpyz(encodedState, newState ? newState : "", sizeof(encodedState));
        for (char *p = encodedState; *p; ++p)
        {
            if (*p == ' ')
                *p = '!';
        }

        // WaW sends the new state in reliable command '9'. The client reads
        // the registered system name from the matching configstring before
        // invoking clientscripts/mp/_callbacks::statechange.
        char stateInfo[MAX_INFO_STRING] = "";
        Info_SetValueForKey(stateInfo, "s", encodedState);
        SV_GameSendServerCommand(clientNum, SV_CMD_RELIABLE, va("%c %i %s", 57, id, stateInfo));
    }

    void T4Coop_ClientSysSetState()
    {
        T4Coop_SendClientSysState(-1);
    }

    void T4Coop_PlayerClientSysSetState(scr_entref_t entref)
    {
        gentity_s *player = GetPlayerEntity(entref);
        T4Coop_SendClientSysState(player->client->ps.clientNum);
    }

    void T4Coop_PlayerVisionSetNaked(scr_entref_t entref)
    {
        GetPlayerEntity(entref);
        const uint32_t numParams = Scr_GetNumParam();
        if (numParams != 1 && numParams != 2)
        {
            Scr_Error("USAGE: VisionSetNaked( <visionset name>, <transition time> )\n");
            return;
        }

        const char *name = Scr_GetString(0);
        const int duration = numParams == 2 ? SnapFloatToInt(Scr_GetFloat(1) * 1000.0f) : 1000;
        SV_SetConfigstring(CS_VISIONSET_NAKED, va("\"%s\" %i", name, duration));
    }

    void T4Coop_PlayerGetVisionSetNaked(scr_entref_t entref)
    {
        GetPlayerEntity(entref);

        char configString[MAX_STRING_CHARS] = "";
        SV_GetConfigstring(CS_VISIONSET_NAKED, configString, sizeof(configString));

        // WaW stores the active vision name and transition duration together
        // as: "vision_name" milliseconds.  GetVisionSetNaked returns only the
        // name, matching the Xbox SP player-method handler.
        const char *name = configString;
        if (*name == '"')
            ++name;
        const char *end = strchr(name, '"');
        if (!end)
            end = name + strlen(name);

        char visionName[MAX_STRING_CHARS];
        const size_t length = static_cast<size_t>(end - name);
        if (length >= sizeof(visionName))
            Scr_Error("GetVisionSetNaked returned an oversized vision name");
        memcpy(visionName, name, length);
        visionName[length] = '\0';
        Scr_AddString(visionName);
    }

    // The original co-op script captures the next outgoing message for each
    // of WaW's four player slots and a one-second expiry at array index 4.
    // The reported acknowledgment comparison is intentionally preserved even
    // though it is counterintuitive; see WAW_DECOMP.md, "What reaches the client".
    void T4Coop_GetSnapshotIndexArray()
    {
        constexpr int coopSlots = 4;
        for (int i = coopSlots; i < level.maxclients; ++i)
        {
            if (svs.clients[i].header.state == CS_ACTIVE)
            {
                Scr_Error("getsnapshotindexarray supports at most four WaW co-op players");
                return;
            }
        }
        Scr_MakeArray();
        for (int i = 0; i < coopSlots; ++i)
        {
            if (i < level.maxclients && svs.clients[i].header.state == CS_ACTIVE)
                Scr_AddInt(svs.clients[i].header.netchan.outgoingSequence + 1);
            else
                Scr_AddUndefined();
            Scr_AddArray();
        }
        Scr_AddInt(level.time + 1000);
        Scr_AddArray();
    }

    void T4Coop_SnapshotAcknowledged()
    {
        if (Scr_GetType(0) != VAR_POINTER || Scr_GetPointerType(0) != VAR_ARRAY)
        {
            Scr_ParamError(0, "snapshotacknowledged requires a snapshot index array");
            return;
        }
        const uint32_t array = Scr_GetObject(0);
        const uint32_t timeout = FindArrayVariable(array, 4);
        if (!timeout || GetValueType(timeout) != VAR_INTEGER)
        {
            Scr_ParamError(0, "snapshot index array has no expiry time");
            return;
        }
        T4SnapshotWaitSlot slots[4]{};
        for (int i = 0; i < 4 && i < level.maxclients; ++i)
        {
            const uint32_t entry = FindArrayVariable(array, i);
            slots[i].captured = entry && GetValueType(entry) == VAR_INTEGER;
            slots[i].active = svs.clients[i].header.state == CS_ACTIVE;
            if (slots[i].captured)
                slots[i].outgoing = GetVariableValueAddress(entry)->u.intValue;
            slots[i].acknowledged = svs.clients[i].messageAcknowledge;
        }
        if (T4SnapshotWaitComplete(slots, level.time, GetVariableValueAddress(timeout)->u.intValue))
            Scr_AddInt(1);
        else
            Scr_AddUndefined();
    }

    void T4Coop_GetTimeScale()
    {
        Scr_AddFloat(com_timescale->current.value);
    }

    void T4Coop_SetTimeScale()
    {
        Dvar_SetFloat(com_timescale, Scr_GetFloat(0));
    }

    // MW2's script-facing SetSlowMotion drives the existing client
    // time_slow command. CG_SlowServerCommand applies the requested linear
    // scale transition through CG_AlterTimescale/Com_SetTimeScale.
    void IW4Campaign_SetSlowMotion()
    {
        const int paramCount = Scr_GetNumParam();
        if (paramCount < 1 || paramCount > 3)
        {
            Scr_Error("SetSlowMotion expects a start scale, optional end scale, and optional transition time.\n");
            return;
        }

        const float startScale = Scr_GetFloat(0);
        const float endScale = paramCount > 1 ? Scr_GetFloat(1) : 1.0f;
        const float durationSeconds = paramCount > 2 ? Scr_GetFloat(2) : 1.0f;
        if (!std::isfinite(startScale) || startScale <= 0.0f)
        {
            Scr_ParamError(0, "SetSlowMotion scale must be finite and positive.");
            return;
        }
        if (!std::isfinite(endScale) || endScale <= 0.0f)
        {
            Scr_ParamError(1, "SetSlowMotion end scale must be finite and positive.");
            return;
        }
        const double durationMilliseconds = std::round(static_cast<double>(durationSeconds) * 1000.0);
        if (!std::isfinite(durationSeconds) || durationSeconds < 0.0f
            || durationMilliseconds > static_cast<double>((std::numeric_limits<int>::max)()))
        {
            Scr_ParamError(2, "SetSlowMotion transition time must be finite, nonnegative, and fit the level clock.");
            return;
        }

        SV_GameSendServerCommand(-1, SV_CMD_RELIABLE, va("time_slow %i %f %f",
            static_cast<int>(durationMilliseconds), startScale, endScale));
    }

    void T4Coop_GetNumExpectedPlayers()
    {
        const session::SessionRoster &roster = session::GetSessionRoster();
        const int expectedPlayers = roster.PartyMemberCount(session::PartyRole::LocalHuman)
            + roster.PartyMemberCount(session::PartyRole::RemoteHuman);
        int connectedPlayers = 0;
        bool hasUnregisteredHuman = false;
        bool hasUnregisteredRemoteHuman = false;
        for (int i = 0; i < level.maxclients; ++i)
        {
            const client_t &client = svs.clients[i];
            if (client.header.state <= CS_ZOMBIE
                || client.header.netchan.remoteAddress.type == NA_BOT)
                continue;

            ++connectedPlayers;
            session::Participant participant{};
            const session::PartyRole expectedRole = client.header.netchan.remoteAddress.type == NA_LOOPBACK
                ? session::PartyRole::LocalHuman : session::PartyRole::RemoteHuman;
            if (!roster.FindByServerSlot(session::ServerSlotId{i}, &participant)
                || participant.partyRole != expectedRole)
            {
                hasUnregisteredHuman = true;
                if (expectedRole == session::PartyRole::RemoteHuman)
                    hasUnregisteredRemoteHuman = true;
            }
        }

        if (expectedPlayers > 0)
        {
            if (hasUnregisteredHuman || expectedPlayers < connectedPlayers)
            {
                Scr_Error("getnumexpectedplayers: connected WaW co-op players are missing party-roster entries");
                return;
            }
            Scr_AddInt(expectedPlayers);
            return;
        }

        // A local WaW map can be started directly, without a front-end party
        // roster. In that case retain the existing connected-player behavior.
        // An unregistered remote transport has no trustworthy expected-party
        // count and must not be treated as a fabricated roster size.
        if (hasUnregisteredRemoteHuman)
        {
            Scr_Error("getnumexpectedplayers: remote WaW co-op party membership is unavailable");
            return;
        }
        Scr_AddInt(connectedPlayers);
    }

    template <bool activate>
    void T4Coop_ClientExploder()
    {
        const int id = Scr_GetInt(0);
        if (id <= 0)
        {
            Scr_ParamError(0, "exploder ID must be positive");
            return;
        }
        SV_GameSendServerCommand(-1, SV_CMD_RELIABLE, va("%c %d", 0x40, activate ? id : -id));
    }

    void T4Coop_GetNumConnectedPlayers()
    {
        int count = 0;
        for (int i = 0; i < level.maxclients; ++i)
            if (svs.clients[i].header.state == CS_ACTIVE)
                ++count;
        Scr_AddInt(count);
    }

    void T4Coop_NumRemoteClients()
    {
        int count = 0;
        for (int i = 0; i < level.maxclients; ++i)
        {
            const client_t &client = svs.clients[i];
            if (client.header.state <= CS_ZOMBIE)
                continue;

            const netadrtype_t addressType = client.header.netchan.remoteAddress.type;
            if (addressType != NA_LOOPBACK && addressType != NA_BOT)
                ++count;
        }
        Scr_AddInt(count);
    }

    // Conservative co-op spawn budgeting. BO1's SP implementation also
    // considers script spawns and snapshot pressure, but its exact limits
    // are not established for WaW. Use this engine's actual message capacity.
    int s_coopSpawnFrame = -1;
    int s_coopSpawnsThisFrame = 0;
    int s_coopSnapshotRoom = 0x20000;
    int s_coopMissionFailureTime = 0;
    uint32_t s_coopActiveCollectibles = 0;
    const char *const s_coopCollectibleNames[] = {
        "collectible_sticksstones", "collectible_vampire", "collectible_berserker", "collectible_zombie",
        "collectible_paintball", "collectible_dirtyharry", "collectible_morphine", "collectible_thunder",
        "collectible_flak_jacket", "collectible_hardcore", "collectible_body_armor",
        "collectible_hard_headed", "collectible_dead_hands"
    };

    int T4Coop_CollectibleIndex(const char *name)
    {
        for (unsigned int i = 0; i < sizeof(s_coopCollectibleNames) / sizeof(s_coopCollectibleNames[0]); ++i)
            if (!I_stricmp(name, s_coopCollectibleNames[i])) return static_cast<int>(i);
        Scr_ParamError(0, "unknown WaW collectible name");
        return -1;
    }

    void T4Coop_SetCollectible()
    {
        const int index = T4Coop_CollectibleIndex(Scr_GetString(0));
        if (index >= 0) s_coopActiveCollectibles |= uint32_t{1} << index;
    }

    void T4Coop_UnsetCollectible()
    {
        const int index = T4Coop_CollectibleIndex(Scr_GetString(0));
        if (index >= 0) s_coopActiveCollectibles &= ~(uint32_t{1} << index);
    }

    void T4Coop_HasCollectible()
    {
        const int index = Scr_GetInt(0);
        if (index < 0 || index >= static_cast<int>(sizeof(s_coopCollectibleNames) / sizeof(s_coopCollectibleNames[0])))
        {
            Scr_ParamError(0, "WaW collectible index is outside the supported range");
            return;
        }
        Scr_AddBool((s_coopActiveCollectibles & (uint32_t{1} << index)) != 0);
    }
    void T4Coop_UpdateSpawnFrame()
    {
        if (s_coopSpawnFrame != level.framenum)
        {
            s_coopSpawnFrame = level.framenum;
            s_coopSpawnsThisFrame = 0;
        }
    }
    void T4Coop_OkToSpawn()
    {
        T4Coop_UpdateSpawnFrame();
        const bool freeEntity = level.num_entities < ENTITYNUM_WORLD || G_MaySpawnEntity(level.firstFreeEnt);
        Scr_AddInt(freeEntity && s_coopSpawnsThisFrame < 4
            && s_coopSnapshotRoom >= 50 * (s_coopSpawnsThisFrame + 1));
    }
    void T4Coop_IsDemo()
    {
        // This host loads the installed retail game, not the co-op demo.
        Scr_AddInt(0);
    }
    void T4Coop_UnsupportedCoopInfo()
    {
        Scr_Error("WaW co-op information messages are not implemented in this runtime");
    }

    void T4Coop_UnsupportedProfileUpdate()
    {
        Scr_Error("WaW gamer-profile persistence is not implemented in the co-op runtime");
    }
    void T4Coop_GetDebugDvar()
    {
        const dvar_s *value = Dvar_FindVar(Scr_GetString(0));
        Scr_AddString(value ? Dvar_DisplayableValue(value) : "");
    }
    void T4Coop_GetDebugDvarInt()
    {
        Scr_AddInt(atoi(Dvar_GetVariantString(Scr_GetString(0))));
    }
    void T4Coop_GetDebugDvarFloat()
    {
        Scr_AddFloat(static_cast<float>(atof(Dvar_GetVariantString(Scr_GetString(0)))));
    }
    void T4Coop_MissionFailed()
    {
        bool playerPresent = false;
        for (int i = 0; i < level.maxclients; ++i)
            playerPresent = playerPresent || (g_entities[i].r.inuse && g_entities[i].client);
        if (!playerPresent || s_coopMissionFailureTime) return;
        s_coopMissionFailureTime = level.time + 3000;
        Com_Printf(CON_CHANNEL_SERVER,
            "T4 co-op mission failed: queued the shared campaign checkpoint restore for the retail 3-second delay.\n");
    }
}

void G_T4Coop_InitThreatBiasGroups()
{
    G_T4Coop_ResetGrenadeSuicide();
    for (uint16_t &name : s_t4ThreatBias.groupName)
        Scr_SetString(&name, 0);
#if defined(KISAK_T4_ACTOR_RUNTIME)
    Actor_InitThreatBiasGroups();
#else
    memset(&s_t4ThreatBias, 0, sizeof(s_t4ThreatBias));
    s_t4ThreatBias.threatGroupCount = 1;
#endif
}

#if defined(KISAK_T4_ACTOR_RUNTIME)
int __cdecl T4Actor_GetFaceEventNotify()
{
    return s_t4ExtraCallbacks.faceEventNotify;
}
#endif

void T4Coop_DisableGrenadeSuicide()
{
    if (Scr_GetNumParam() != 0)
        Scr_ParamError(0, "disablegrenadesuicide takes no parameters");
    G_T4Coop_DisableGrenadeSuicide();
}

void T4Coop_ScrSaveGame()
{
    if (Scr_GetNumParam() < 1)
        Scr_ParamError(0, "savegame [name] [description] [screenshot] [suppressPrint]");
    if (g_entities[0].health <= 0)
        Scr_Error("Attempting to save while dead\n");
    const char *saveName = Scr_GetString(0);
    const bool suppressCheckpointNotify = Scr_GetNumParam() > 3 && Scr_GetInt(3) != 0;
    const int32_t saveId = svcheckpoint::RequestSave(true, saveName, suppressCheckpointNotify);
    if (saveId < 0)
        Scr_Error("Unable to queue the T4 campaign save\n");
}

void T4Coop_ResetLevelState()
{
    s_coopSpawnFrame = -1;
    s_coopSpawnsThisFrame = 0;
    s_coopSnapshotRoom = 0x20000;
    s_coopMissionFailureTime = 0;
    s_coopActiveCollectibles = 0;
    for (int i = 0; i < T4_CLIENT_SYSTEM_COUNT; ++i)
    {
        if (!s_t4ClientSystemNames[i].empty())
        {
            char existing[1024];
            SV_GetConfigstring(T4_CLIENT_SYSTEM_FIRST + i, existing, sizeof(existing));
            const std::string owned = "\\n\\" + T4EncodeClientSystemName(s_t4ClientSystemNames[i].c_str());
            if (owned == existing)
                SV_SetConfigstring(T4_CLIENT_SYSTEM_FIRST + i, "");
        }
        s_t4ClientSystemNames[i].clear();
    }
}

// Run the original WaW level callback after a validated client packet. The
// callback issues the script-level "snapacknowledged" notify; waiting script
// threads are resumed by the VM's normal scheduler, not by a synthetic tick.
void T4Coop_NotifySnapshotAck()
{
    if (!DB_IsT4CoopSession() || sv.state != SS_GAME || !Scr_IsSystemActive()
        || !s_t4ExtraCallbacks.levelNotify)
        return;
    Scr_AddString("snapacknowledged");
    const uint16_t thread = Scr_ExecThread(s_t4ExtraCallbacks.levelNotify, 1);
    Scr_FreeThread(thread);
}

void T4Coop_CheckMissionFailure()
{
    if (DB_IsT4CoopSession() && s_coopMissionFailureTime && level.time >= s_coopMissionFailureTime)
    {
        s_coopMissionFailureTime = 0;
        svcheckpoint::RequestRestore();
    }
}

void T4Coop_BeginSnapshotBudget()
{
    s_coopSnapshotRoom = 0x20000;
}

void T4Coop_RecordSnapshotBudget(int used, int capacity)
{
    if (used >= 0 && capacity >= 0)
    {
        const int remaining = capacity > used ? capacity - used : 0;
        if (remaining < s_coopSnapshotRoom) s_coopSnapshotRoom = remaining;
    }
}

// CoD4 campaign scripts use bullettracer to emit a tracer temp entity. Use a
// dedicated event ID so this cannot collide with WaW's different event map.
static void __cdecl GScr_BulletTracer()
{
    float origin[3];
    float target[3];
    Scr_GetVector(0, origin);
    Scr_GetVector(1, target);

    gentity_s *tracer = G_TempEntity(origin, EV_IW3_BULLET_TRACER);
    tracer->s.lerp.u.turret.gunAngles[0] = target[0];
    tracer->s.lerp.u.turret.gunAngles[1] = target[1];
    tracer->s.lerp.u.turret.gunAngles[2] = target[2];
    tracer->s.eventParm = Scr_GetNumParam() == 3 && Scr_GetInt(2);
}

BuiltinFunctionDef functions[] =
{
  { "createprintchannel", &GScr_CreatePrintChannel, 1 },
  { "setprintchannel", &GScr_printChannelSet, 1 },
  { "print", &print, 1 },
  { "println", &println, 1 },
  { "iprintln", &iprintln, 0 },
  { "iprintlnbold", &iprintlnbold, 0 },
  { "print3d", &GScr_print3d, 1 },
  { "line", &GScr_line, 1 },
  { "logstring", &KISAK_NULLSUB, 0 },
  { "getent", &Scr_GetEnt, 0 },
  { "getentarray", &Scr_GetEntArray, 0 },
  { "spawn", &GScr_Spawn, 0 },
  { "spawnplane", &GScr_SpawnPlane, 0 },
  { "spawnturret", &GScr_SpawnTurret, 0 },
  { "canspawnturret", &GScr_CanSpawnTurret, 0 },
  { "precacheturret", (void(__cdecl *)())&GScr_PrecacheTurret, 0},
  { "spawnstruct", &Scr_AddStruct, 0 },
  { "spawnhelicopter", &GScr_SpawnHelicopter, 0 },
  { "assert", &assertCmd, 1 },
  { "assertex", &assertexCmd, 1 },
  { "assertmsg", &assertmsgCmd, 1 },
  { "isdefined", &GScr_IsDefined, 0 },
  { "isstring", &GScr_IsString, 0 },
  { "isalive", &GScr_IsAlive, 0 },
  { "getdvar", &GScr_GetDvar, 0 },
  { "getdvarint", &GScr_GetDvarInt, 0 },
  { "getdvarfloat", &GScr_GetDvarFloat, 0 },
  { "setdvar", &GScr_SetDvar, 0 },
  { "gettime", &GScr_GetTime, 0 },
  { "getentbynum", &Scr_GetEntByNum, 1 },
  { "getweaponmodel", &Scr_GetWeaponModel, 0 },
  { "weaponisgasweapon", &GScr_WeaponIsGasWeapon, 0 },
  { "getanimlength", &GScr_GetAnimLength, 0 },
  { "animhasnotetrack", &GScr_AnimHasNotetrack, 0 },
  { "getnotetracktimes", &GScr_GetNotetrackTimes, 0 },
  { "getbrushmodelcenter", &GScr_GetBrushModelCenter, 0 },
  { "objective_add", &Scr_Objective_Add, 0 },
  { "objective_delete", &Scr_Objective_Delete, 0 },
  { "objective_state", &Scr_Objective_State, 0 },
  { "objective_ring", &Scr_Objective_Ring, 0 },
  { "objective_icon", &Scr_Objective_Icon, 0 },
  { "objective_position", &Scr_Objective_Position, 0 },
  { "objective_onentity",  (void(__cdecl *)()) & Scr_Objective_OnEntity, 0 },
  { "objective_current", &Scr_Objective_Current, 0 },
  { "precachenightvisioncodeassets", &Scr_PrecacheNightvisionCodeAssets, 0 },
  { "target_set", &Scr_Target_Set, 0 },
  { "target_remove", &Scr_Target_Remove, 0 },
  { "target_setshader", &Scr_Target_SetShader, 0 },
  { "target_setoffscreenshader", &Scr_Target_SetOffscreenShader, 0 },
  { "target_isinrect", &Scr_Target_IsInRect, 0 },
  { "target_isincircle", &Scr_Target_IsInCircle, 0 },
  { "target_startreticlelockon", &Scr_Target_StartLockOn, 0 },
  { "target_clearreticlelockon", &Scr_Target_ClearLockOn, 0 },
  { "target_getarray", &Scr_Target_GetArray, 0 },
  { "target_istarget", &Scr_Target_IsTarget, 0 },
  { "target_setattackmode", &Scr_Target_SetAttackMode, 0 },
  { "target_setjavelinonly", &Scr_Target_SetJavelinOnly, 0 },
  { "missile_createattractorent", &Scr_MissileCreateAttractorEnt, 0 },
  { "missile_createattractororigin", &Scr_MissileCreateAttractorOrigin, 0 },
  { "missile_createrepulsorent", &Scr_MissileCreateRepulsorEnt, 0 },
  { "missile_createrepulsororigin", &Scr_MissileCreateRepulsorOrigin, 0 },
  { "missile_deleteattractor", &Scr_MissileDeleteAttractor, 0 },
  { "bullettrace", &Scr_BulletTrace, 0 },
  { "bullettracepassed", &Scr_BulletTracePassed, 0 },
  { "bullettracer", &GScr_BulletTracer, 0 },
  { "sighttracepassed", &Scr_SightTracePassed, 0 },
  { "physicstrace", &Scr_PhysicsTrace, 0 },
  { "playerphysicstrace", &Scr_PlayerPhysicsTrace, 0 },
  { "getmovedelta", &GScr_GetMoveDelta, 0 },
  { "getangledelta", &GScr_GetAngleDelta, 0 },
  { "getnorthyaw", &GScr_GetNorthYaw, 0 },
  { "randomint", &Scr_RandomInt, 0 },
  { "randomfloat", &Scr_RandomFloat, 0 },
  { "randomintrange", &Scr_RandomIntRange, 0 },
  { "randomfloatrange", &Scr_RandomFloatRange, 0 },
  { "sin", &GScr_sin, 0 },
  { "cos", &GScr_cos, 0 },
  { "tan", &GScr_tan, 0 },
  { "asin", &GScr_asin, 0 },
  { "acos", &GScr_acos, 0 },
  { "atan", &GScr_atan, 0 },
  { "int", &GScr_CastInt, 0 },
  { "abs", &GScr_abs, 0 },
  { "min", &GScr_min, 0 },
  { "max", &GScr_max, 0 },
  { "floor", &GScr_floor, 0 },
  { "ceil", &GScr_ceil, 0 },
  { "sqrt", &GScr_sqrt, 0 },
  { "vectorfromlinetopoint", &GScr_VectorFromLineToPoint, 0 },
  { "pointonsegmentnearesttopoint", &GScr_PointOnSegmentNearestToPoint, 0 },
  { "distance", &Scr_Distance, 0 },
  { "distance2d", &Scr_Distance2D, 0 },
  { "distancesquared", &Scr_DistanceSquared, 0 },
  { "length", &Scr_Length, 0 },
  { "lengthsquared", &Scr_LengthSquared, 0 },
  { "closer", &Scr_Closer, 0 },
  { "vectordot", &Scr_VectorDot, 0 },
  { "vectornormalize", &Scr_VectorNormalize, 0 },
  { "vectortoangles", &Scr_VectorToAngles, 0 },
  { "vectorlerp", &Scr_VectorLerp, 0 },
  { "anglestoup", &Scr_AnglesToUp, 0 },
  { "anglestoright", &Scr_AnglesToRight, 0 },
  { "anglestoforward", &Scr_AnglesToForward, 0 },
  { "combineangles", &Scr_CombineAngles, 0 },
  { "issubstr", &Scr_IsSubStr, 0 },
  { "getsubstr", &Scr_GetSubStr, 0 },
  { "tolower", &Scr_ToLower, 0 },
  { "strtok", &Scr_StrTok, 0 },
  { "musicplay", &Scr_MusicPlay, 0 },
  { "musicstop", &Scr_MusicStop, 0 },
  { "soundfade", &Scr_SoundFade, 0 },
  { "ambientplay", &Scr_AmbientPlay, 0 },
  { "ambientstop", &Scr_AmbientStop, 0 },
  { "precachemodel", (void(__cdecl *)()) & Scr_PrecacheModel, 0 },
  { "precacheshellshock", &Scr_PrecacheShellShock, 0 },
  { "precacheitem", &Scr_PrecacheItem, 0 },
  { "precacheshader", (void(__cdecl *)()) & Scr_PrecacheShader, 0 },
  { "precachestring", (void(__cdecl *)()) & Scr_PrecacheString, 0 },
  { "precacherumble", &KISAK_NULLSUB, 0 },
  { "loadfx", &Scr_LoadFX, 0 },
#if defined(KISAK_UNIFIED_T5_PROVIDER)
#if defined(KISAK_UNIFIED_T5_PROVIDER)
  { "t5loadfx", &Scr_T5LoadFX, 0 },
  { "t5hash", &Scr_T5Hash, 0 },
  { "t5getdvar", &Scr_T5GetDvar, 0 },
  { "t5getdvarint", &Scr_T5GetDvarInt, 0 },
  { "t5getdvarfloat", &Scr_T5GetDvarFloat, 0 },
  { "t5setdvar", &Scr_T5SetDvar, 0 },
#endif
#endif
  { "playfx", &Scr_PlayFX, 0 },
  { "playfxontag", &Scr_PlayFXOnTag, 0 },
  { "playloopedfx", &Scr_PlayLoopedFX, 0 },
  { "spawnfx", &Scr_SpawnFX, 0 },
  { "triggerfx", &Scr_TriggerFX, 0 },
  { "physicsexplosionsphere", &Scr_PhysicsExplosionSphere, 0 },
  { "physicsexplosioncylinder", &Scr_PhysicsExplosionCylinder, 0 },
  { "physicsjolt", &Scr_PhysicsRadiusJolt, 0 },
  { "physicsjitter", &Scr_PhysicsRadiusJitter, 0 },
  { "setexpfog", &Scr_SetExponentialFog, 0 },
  { "setvolfog", &Scr_SetVolumetricFog, 0 },
  { "grenadeexplosioneffect", &Scr_GrenadeExplosionEffect, 0 },
  { "radiusdamage", &GScr_RadiusDamage, 0 },
  { "setplayerignoreradiusdamage", (void(__cdecl *)()) & GScr_SetPlayerIgnoreRadiusDamage, 0 },
  { "getnumparts", &GScr_GetNumParts, 0 },
  { "getpartname", &GScr_GetPartName, 0 },
  { "earthquake", (void(__cdecl *)()) & GScr_Earthquake, 0 },
  { "newhudelem", &GScr_NewHudElem, 0 },
  { "newclienthudelem", &GScr_NewClientHudElem, 0 },
  { "newteamhudelem", &GScr_NewTeamHudElem, 0 },
  { "resettimeout", &Scr_ResetTimeout, 0 },
  { "weaponfiretime", &GScr_WeaponFireTime, 0 },
  { "isweaponcliponly", &GScr_IsWeaponClipOnly, 0 },
  { "isweapondetonationtimed", &GScr_IsWeaponDetonationTimed, 0 },
  { "weaponfiretime", &GScr_WeaponFireTime, 0 },
  { "weaponclipsize", &GScr_WeaponClipSize, 0 },
  { "weaponissemiauto", &GScr_WeaponIsSemiAuto, 0 },
  { "weaponisboltaction", &GScr_WeaponIsBoltAction, 0 },
  { "weapontype", &GScr_WeaponType, 0 },
  { "weaponclass", &GScr_WeaponClass, 0 },
  { "weaponinventorytype", &GScr_WeaponInventoryType, 0 },
  { "weaponstartammo", &GScr_WeaponStartAmmo, 0 },
  { "weaponmaxammo", &GScr_WeaponMaxAmmo, 0 },
  { "weaponaltweaponname", &GScr_WeaponAltWeaponName, 0 },
  { "isplayer", &GScr_IsPlayer, 0 },
  { "isplayernumber", &GScr_IsPlayerNumber, 0 },
  { "setwinningplayer", &GScr_SetWinningPlayer, 0 },
  { "setwinningteam", &GScr_SetWinningTeam, 0 },
  { "announcement", &GScr_Announcement, 0 },
  { "clientannouncement", &GScr_ClientAnnouncement, 0 },
  { "getteamscore", &GScr_GetTeamScore, 0 },
  { "setteamscore", &GScr_SetTeamScore, 0 },
  { "setclientnamemode", &GScr_SetClientNameMode, 0 },
  { "updateclientnames", &GScr_UpdateClientNames, 0 },
  { "getteamplayersalive", &GScr_GetTeamPlayersAlive, 0 },
  { "objective_team", &GScr_Objective_Team, 0 },
  { "logprint", &GScr_LogPrint, 0 },
  { "worldentnumber", &GScr_WorldEntNumber, 0 },
  { "obituary",  (void(__cdecl *)()) & GScr_Obituary, 0 },
  { "positionwouldtelefrag", &GScr_positionWouldTelefrag, 0 },
  { "getstarttime", &GScr_getStartTime, 0 },
  { "precachemenu", &GScr_PrecacheMenu, 0 },
  { "precachestatusicon", &GScr_PrecacheStatusIcon, 0 },
  { "precacheheadicon", &GScr_PrecacheHeadIcon, 0 },
  { "precachelocationselector", &GScr_PrecacheLocationSelector, 0 },
  { "map_restart", &GScr_MapRestart, 0 },
  { "exitlevel", &GScr_ExitLevel, 0 },
  { "addtestclient", &GScr_AddTestClient, 0 },
  { "makedvarserverinfo", &GScr_MakeDvarServerInfo, 0 },
  { "setarchive", &KISAK_NULLSUB, 0 },
  { "allclientsprint", &GScr_AllClientsPrint, 0 },
  { "clientprint", &GScr_ClientPrint, 0 },
  { "mapexists", &GScr_MapExists, 0 },
  { "isvalidgametype", &GScr_IsValidGameType, 0 },
  { "matchend", &KISAK_NULLSUB, 0 },
  { "setplayerteamrank", &KISAK_NULLSUB, 0 },
  { "sendranks", &KISAK_NULLSUB, 0 },
  { "endparty", &KISAK_NULLSUB, 0 },
  { "setteamradar",  (void(__cdecl *)()) & GScr_SetTeamRadar, 0 },
  { "getteamradar", &GScr_GetTeamRadar, 0 },
  { "getassignedteam", (void(__cdecl *)()) & PlayerCmd_buttonPressedDEVONLY, 0 },
  { "setvotestring", &GScr_SetVoteString, 0 },
  { "setvotetime", &GScr_SetVoteTime, 0 },
  { "setvoteyescount", &GScr_SetVoteYesCount, 0 },
  { "setvotenocount", &GScr_SetVoteNoCount, 0 },
  { "openfile", &GScr_OpenFile, 1 },
  { "fs_fopen", &GScr_OpenFile, 0 },
  { "closefile", &GScr_CloseFile, 1 },
  { "fs_fclose", &GScr_CloseFile, 0 },
  { "fprintln", &GScr_FPrintln, 1 },
  { "fprintfields", &GScr_FPrintFields, 1 },
  { "freadln", &GScr_FReadLn, 1 },
  { "fs_freadln", &GScr_FReadLn, 0 },
  { "fgetarg", &GScr_FGetArg, 1 },
  { "fs_fgetarg", &GScr_FGetArg, 0 },
  { "kick", &GScr_KickPlayer, 0 },
  { "ban", &GScr_BanPlayer, 0 },
  { "map", &GScr_LoadMap, 0 },
  { "playrumbleonposition", &KISAK_NULLSUB, 0 },
  { "playrumblelooponposition", &KISAK_NULLSUB, 0 },
  { "stopallrumbles", &KISAK_NULLSUB, 0 },
  { "soundexists", &ScrCmd_SoundExists, 0 },
  { "issplitscreen", (void(__cdecl *)()) & PlayerCmd_buttonPressedDEVONLY, 0 },
  { "setminimap", &GScr_SetMiniMap, 0 },
  { "setmapcenter", &GScr_SetMapCenter, 0 },
  { "setgameendtime", &GScr_SetGameEndTime, 0 },
  { "getarraykeys", &GScr_GetArrayKeys, 0 },
  { "searchforonlinegames", &KISAK_NULLSUB, 0 },
  { "quitlobby", &KISAK_NULLSUB, 0 },
  { "quitparty", &KISAK_NULLSUB, 0 },
  { "startparty", &KISAK_NULLSUB, 0 },
  { "startprivatematch", &KISAK_NULLSUB, 0 },
  { "visionsetnaked", &Scr_VisionSetNaked, 0 },
  { "visionsetnight", &Scr_VisionSetNight, 0 },
  { "VisionSetNaked", &Scr_VisionSetNaked, 0 },
  { "VisionSetNight", &Scr_VisionSetNight, 0 },
  { "tablelookup", &Scr_TableLookup, 0 },
  { "tablelookupistring", &Scr_TableLookupIString, 0 },
  { "endlobby", &KISAK_NULLSUB, 0 }
}; // idb

void __cdecl ScrCmd_NULLSUB(scr_entref_t entref)
{

}

void __cdecl ScrCmd_AddAIEventListener(scr_entref_t entref)
{
#if defined(KISAK_T4_ACTOR_RUNTIME)
    gentity_s *entity = GetEntity(entref);
    iassert(entity);
    Actor_EventListener_Add(entity->s.number, Scr_GetConstString(0));
#else
    Scr_Error("addAIEventListener requires the campaign actor runtime.\n");
#endif
}

void __cdecl ScrCmd_RemoveAIEventListener(scr_entref_t entref)
{
#if defined(KISAK_T4_ACTOR_RUNTIME)
    gentity_s *entity = GetEntity(entref);
    iassert(entity);
    if (Scr_GetNumParam())
        Actor_EventListener_Remove(entity->s.number, Scr_GetConstString(0));
    else
        Actor_EventListener_RemoveEntity(entity->s.number);
#else
    Scr_Error("removeAIEventListener requires the campaign actor runtime.\n");
#endif
}

static gclient_s *WeaponLockPlayer(scr_entref_t entref)
{
    if (entref.classnum)
        Scr_ObjectError("not an entity");
    if (entref.entnum >= MAX_GENTITIES)
        MyAssertHandler(".\\game_mp\\g_scr_main_mp.cpp", __LINE__, 0, "%s", "entref.entnum < MAX_GENTITIES");
    gentity_s *ent = &g_entities[entref.entnum];
    if (!ent->client)
        Scr_ObjectError(va("entity %i is not a player", entref.entnum));
    return ent->client;
}

static void PlayerCmd_WeaponLockStartMP(scr_entref_t entref)
{
    gclient_s *client = WeaponLockPlayer(entref);
    if (!Scr_GetNumParam()) Scr_Error("Incorrect number of parameters.\n");
    gentity_s *target = Scr_GetEntity(0);
    client->ps.weapLockFlags = (client->ps.weapLockFlags | 1) & ~2;
    client->ps.weapLockedEntnum = target->s.number;
    client->ps.weapLockFlags &= ~(4 | 8);
}

static void PlayerCmd_WeaponLockFinalizeMP(scr_entref_t entref)
{
    gclient_s *client = WeaponLockPlayer(entref);
    if (!Scr_GetNumParam()) Scr_Error("Incorrect number of parameters.\n");
    gentity_s *target = Scr_GetEntity(0);
    client->ps.weapLockFlags |= 1 | 2;
    client->ps.weapLockedEntnum = target->s.number;
    client->ps.weapLockFlags &= ~(4 | 8);
    client->ps.weapLockFlags |= G_TargetAttackProfileTopMP(target) ? 4 : 8;
}

static void PlayerCmd_WeaponLockFreeMP(scr_entref_t entref)
{
    gclient_s *client = WeaponLockPlayer(entref);
    client->ps.weapLockFlags &= ~(1 | 2 | 4 | 8);
    client->ps.weapLockedEntnum = ENTITYNUM_NONE;
}

static void PlayerCmd_WeaponLockTargetTooCloseMP(scr_entref_t entref)
{
    gclient_s *client = WeaponLockPlayer(entref);
    if (!Scr_GetNumParam()) Scr_Error("Incorrect number of parameters.\n");
    if (Scr_GetInt(0)) client->ps.weapLockFlags |= 0x10;
    else client->ps.weapLockFlags &= ~0x10;
}

static void PlayerCmd_WeaponLockNoClearanceMP(scr_entref_t entref)
{
    gclient_s *client = WeaponLockPlayer(entref);
    if (!Scr_GetNumParam()) Scr_Error("Incorrect number of parameters.\n");
    if (Scr_GetInt(0)) client->ps.weapLockFlags |= 0x20;
    else client->ps.weapLockFlags &= ~0x20;
}

BuiltinMethodDef methods_2[] =
{
  { "attach", &ScrCmd_attach, 0 },
  { "detach", &ScrCmd_detach, 0 },
  { "detachall", &ScrCmd_detachAll, 0 },
  { "getattachsize", &ScrCmd_GetAttachSize, 0 },
  { "getattachmodelname", &ScrCmd_GetAttachModelName, 0 },
  { "getattachtagname", &ScrCmd_GetAttachTagName, 0 },
  { "getattachignorecollision", &ScrCmd_GetAttachIgnoreCollision, 0 },
  { "weaponlockstart", &PlayerCmd_WeaponLockStartMP, 0 },
  { "weaponlockfinalize", &PlayerCmd_WeaponLockFinalizeMP, 0 },
  { "weaponlockfree", &PlayerCmd_WeaponLockFreeMP, 0 },
  { "weaponlocktargettooclose", &PlayerCmd_WeaponLockTargetTooCloseMP, 0 },
  { "weaponlocknoclearance", &PlayerCmd_WeaponLockNoClearanceMP, 0 },
  { "getammocount", &GScr_GetAmmoCount, 0 },
  { "getclanid", &ScrCmd_GetClanId, 0 },
  { "getclanname", &ScrCmd_GetClanName, 0 },
  { "hidepart", &ScrCmd_hidepart, 0 },
  { "showpart", &ScrCmd_showpart, 0 },
  { "showallparts", &ScrCmd_showallparts, 0 },
  { "linkto", &ScrCmd_LinkTo, 0 },
  { "unlink", &ScrCmd_Unlink, 0 },
  { "enablelinkto", &ScrCmd_EnableLinkTo, 0 },
  { "getorigin", &ScrCmd_GetOrigin, 0 },
  { "geteye", &ScrCmd_GetEye, 0 },
  { "useby", &ScrCmd_UseBy, 0 },
  { "setstablemissile", &Scr_SetStableMissile, 0 },
  { "istouching", &ScrCmd_IsTouching, 0 },
  { "playsound", &ScrCmd_PlaySound, 0 },
  { "playsoundasmaster", &ScrCmd_PlaySoundAsMaster, 0 },
  { "playsoundtoteam", &ScrCmd_PlaySoundToTeam, 0 },
  { "playsoundtoplayer", &ScrCmd_PlaySoundToPlayer, 0 },
  { "playloopsound", &ScrCmd_PlayLoopSound, 0 },
  { "stoploopsound", &ScrCmd_StopLoopSound, 0 },
  { "playrumbleonentity", ScrCmd_NULLSUB, 0},
  { "playrumblelooponentity", ScrCmd_NULLSUB, 0 },
  { "stoprumble", ScrCmd_NULLSUB, 0 },
  { "delete", &ScrCmd_Delete, 0 },
  { "setmodel", &ScrCmd_SetModel, 0 },
  { "getnormalhealth", &ScrCmd_GetNormalHealth, 0 },
  { "setnormalhealth", &ScrCmd_SetNormalHealth, 0 },
  { "addaieventlistener", &ScrCmd_AddAIEventListener, 0 },
  { "removeaieventlistener", &ScrCmd_RemoveAIEventListener, 0 },
  { "show", &ScrCmd_Show, 0 },
  { "hide", &ScrCmd_Hide, 0 },
  { "laseron", &ScrCmd_LaserOn, 0 },
  { "laseroff", &ScrCmd_LaserOff, 0 },
  { "showtoplayer", &ScrCmd_ShowToPlayer, 0 },
  { "setcontents", &ScrCmd_SetContents, 0 },
  { "getstance", &ScrCmd_GetStance, 0 },
  { "setcursorhint", &GScr_SetCursorHint, 0 },
  { "sethintstring", &GScr_SetHintString, 0 },
  { "setlookattext", +[](scr_entref_t entref) {
      gentity_s *ent = GetEntity(entref);
      const auto name = Scr_GetConstString(0);
      const auto detail = Scr_GetConstIString(1);
      Scr_SetString(&ent->lookAtText0, name);
      Scr_SetString(&ent->lookAtText1, detail);
  }, 0 },
  { "usetriggerrequirelookat", &GScr_UseTriggerRequireLookAt, 0 },
  { "shellshock", &GScr_ShellShock, 0 },
  { "gettagorigin", &GScr_GetTagOrigin, 0 },
  { "gettagangles", &GScr_GetTagAngles, 0 },
  { "stopshellshock", &GScr_StopShellShock, 0 },
  { "setdepthoffield", &GScr_SetDepthOfField, 0 },
  { "setviewmodeldepthoffield", &GScr_SetViewModelDepthOfField, 0 },
  { "viewkick", &GScr_ViewKick, 0 },
  { "localtoworldcoords", &GScr_LocalToWorldCoords, 0 },
  { "setrightarc", &GScr_SetRightArc, 0 },
  { "setleftarc", &GScr_SetLeftArc, 0 },
  { "settoparc", &GScr_SetTopArc, 0 },
  { "setbottomarc", &GScr_SetBottomArc, 0 },
  { "radiusdamage", &GScr_EntityRadiusDamage, 0 },
  { "detonate", &GScr_Detonate, 0 },
  { "damageconetrace", &GScr_DamageConeTrace, 0 },
  { "sightconetrace", &GScr_SightConeTrace, 0 },
  { "getentitynumber", &GScr_GetEntityNumber, 0 },
  { "enablegrenadetouchdamage", &GScr_EnableGrenadeTouchDamage, 0 },
  { "disablegrenadetouchdamage", &GScr_DisableGrenadeTouchDamage, 0 },
  { "enableaimassist", &GScr_EnableAimAssist, 0 },
  { "disableaimassist", &GScr_DisableAimAssist, 0 },
  { "placespawnpoint", &GScr_PlaceSpawnPoint, 0 },
  { "setteamfortrigger", &GScr_SetTeamForTrigger, 0 },
  { "clientclaimtrigger", &GScr_ClientClaimTrigger, 0 },
  { "clientreleasetrigger", &GScr_ClientReleaseTrigger, 0 },
  { "releaseclaimedtrigger", &GScr_ReleaseClaimedTrigger, 0 },
  { "getstat", &GScr_GetStat, 0 },
  { "setstat", &GScr_SetStat, 0 },
  { "sendleaderboards",ScrCmd_NULLSUB, 0 },
  { "setmovespeedscale", &ScrCmd_SetMoveSpeedScale, 0 },
  { "logstring", ScrCmd_NULLSUB, 0 },
  { "missile_settarget", &GScr_MissileSetTarget, 0 },
  { "isonladder", &GScr_IsOnLadder, 0 },
  { "ismantling", &GScr_IsMantling, 0 },
  { "startragdoll", &GScr_StartRagdoll, 0 },
  { "isragdoll", &GScr_IsRagdoll, 0 },
  { "getcorpseanim", &GScr_GetCorpseAnim, 0 },
  { "itemweaponsetammo", &ScrCmd_ItemWeaponSetAmmo, 0 }
}; // idb

uint32_t __cdecl GScr_AllocString(const char *s)
{
    return Scr_AllocString((char*)s, 1);
}

void __cdecl TRACK_g_scr_main()
{
    track_static_alloc_internal(&scr_const, 372, "scr_const", 7);
    track_static_alloc_internal(&g_scr_data, 14236, "g_scr_data", 7);
}

static bool s_iw4CampaignLevelMainStarted = false;
static std::unordered_map<int, uint32_t> s_iw4CampaignExpendableSentients;

void __cdecl Scr_LoadLevel()
{
    uint16_t t; // [esp+0h] [ebp-4h]

    if (g_scr_data.levelscript)
    {
        const bool iw4Campaign = DB_IsIW4CampaignSession();
        if (iw4Campaign)
        {
            if (s_iw4CampaignLevelMainStarted)
                return;

            s_iw4CampaignLevelMainStarted = true;
            s_iw4CampaignExpendableSentients.clear();
            G_LoadStructs();
            Com_Printf(CON_CHANNEL_SERVER, "IW4 campaign startup: entering authored map main with a local player.\n");
        }
        const bool t4Coop = DB_IsT4CoopSession();
        if (t4Coop)
            Com_Printf(CON_CHANNEL_SERVER, "T4 co-op startup: entering retail map main().\n");
#if defined(KISAK_T4_ACTOR_RUNTIME)
        // Campaign MapEnts retain script-defined pathnode key/value fields
        // alongside the compiled GameWorldSp graph. Attach them after script
        // compilation and before main() uses script_index and related fields.
        if (t4Coop || iw4Campaign)
            G_Campaign_ApplyPathnodeScriptFields();
#endif
        t = Scr_ExecThread(g_scr_data.levelscript, 0);
#if defined(KISAK_UNIFIED_T5_PROVIDER)
        if (T5GameplaySession::Active())
            Com_Printf(CON_CHANNEL_SERVER,"T5 level main reached first yield or return.\n");
#endif
        if (t4Coop)
            Com_Printf(CON_CHANNEL_SERVER, "T4 co-op startup: retail map main() reached its first yield or return.\n");
        Scr_FreeThread(t);
#if defined(KISAK_UNIFIED_T5_PROVIDER)
        if(T5GameplaySession::Active() && s_t5NativeFxMain)
        {
            Com_Printf(CON_CHANNEL_SERVER,"T5 native Nuketown FX main starting.\n");
            const auto nativeThread=Scr_ExecThread(s_t5NativeFxMain,0);
            Scr_FreeThread(nativeThread);
            Com_Printf(CON_CHANNEL_SERVER,"T5 native Nuketown FX main reached return or yield.\n");
        }
#endif
    }
}

static bool s_iw3CampaignLevelMainStarted = false;
static int s_iw3CampaignMissionFailureTime = 0;
static int s_iw4CampaignMissionFailureTime = 0;
static int s_iw3CampaignChangeLevelTime = 0;
static char s_iw3CampaignPendingChangeLevelMap[64]{};
static void IW3Campaign_IsSaveRecentlyLoaded()
{
    Scr_AddBool(SV_IsCheckpointRecentlyLoaded());
}

static int32_t Campaign_RequestSave(bool commitOnCapture)
{
    if (Scr_GetNumParam() < 1)
        Scr_ParamError(0, "saveGame requires a save name");
    if (g_entities[0].health <= 0)
        Scr_Error("Attempting to save while dead\n");
    const char *saveName = Scr_GetString(0);
    const bool suppressCheckpointNotify = Scr_GetNumParam() > 3 && Scr_GetInt(3) != 0;
    return svcheckpoint::RequestSave(commitOnCapture, saveName, suppressCheckpointNotify);
}

static void IW3Campaign_SaveGameNoCommit()
{
    Scr_AddInt(Campaign_RequestSave(false));
}

static void IW3Campaign_SaveGame()
{
    const int32_t saveId = Campaign_RequestSave(true);
    if (saveId < 0)
        Scr_Error("Attempting to save during a restart or while another campaign save is pending\n");
}

static void IW3Campaign_CommitSave()
{
    if (Scr_GetNumParam() != 1)
        Scr_ParamError(0, "commitSave requires a save ID");
    const int32_t saveId = Scr_GetInt(0);
    if (!svcheckpoint::CommitPending(saveId))
        Scr_Error("Attempting to commit an invalid or unsuccessful campaign save");
}

static void IW4Campaign_CommitWouldBeValid()
{
    if (Scr_GetNumParam() != 1)
        Scr_ParamError(0, "CommitWouldBeValid requires a save ID");
    Scr_AddBool(svcheckpoint::CommitWouldBeValid(Scr_GetInt(0)));
}

static void IW3Campaign_SetMissionDvar()
{
    const char *name = Scr_GetString(0);
    if (strcmp(name, "mis_01") && strcmp(name, "mis_difficulty"))
    {
        Scr_Error(va("Invalid mission dvar name: %s\n", name));
        return;
    }

    const dvar_s *dvar = Dvar_FindVar(name);
    if (!dvar)
    {
        Scr_Error(va("Mission dvar has a valid name, but was not found: %s\n", name));
        return;
    }

    if (dvar->type == DVAR_TYPE_INT && !strcmp(name, "mis_01"))
        Dvar_SetIntByName(name, Scr_GetInt(1));
    else if (dvar->type == DVAR_TYPE_STRING && !strcmp(name, "mis_difficulty"))
        Dvar_SetStringByName(name, Scr_GetString(1));
    else
    {
        Scr_Error(va("Mission dvar has an invalid type: %s is of type %i\n", name, dvar->type));
        return;
    }

    Com_Printf(CON_CHANNEL_SYSTEM, " * SetMissionDvar(): \"%s\" set to \"%s\".\n",
        name, Dvar_GetVariantString(name));
}

struct IW4CampaignProfileValue
{
    bool isString = false;
    int32_t integer = 0;
    std::string string;
};

static std::unordered_map<std::string, IW4CampaignProfileValue> s_iw4CampaignProfileValues;
static bool s_iw4CampaignProfileLoaded = false;
static bool s_iw4CampaignProfileDirty = false;

static bool IW4Campaign_NormalizeProfileField(const char *field, std::string &normalized)
{
    if (!field || !field[0])
        return false;

    normalized.clear();
    for (const unsigned char character : std::string(field))
    {
        if (character >= 'A' && character <= 'Z')
            normalized.push_back(static_cast<char>(character + ('a' - 'A')));
        else if ((character >= 'a' && character <= 'z')
            || (character >= '0' && character <= '9') || character == '_')
            normalized.push_back(static_cast<char>(character));
        else
            return false;
    }
    return !normalized.empty();
}

static std::string IW4Campaign_ProfileFileName()
{
    const char *profile = Dvar_GetString("com_playerProfile");
    char safeProfile[64]{};
    size_t out = 0;
    if (profile)
    {
        for (const unsigned char character : std::string(profile))
        {
            if (out + 1 >= sizeof(safeProfile))
                break;
            const bool alphaNumeric = (character >= 'A' && character <= 'Z')
                || (character >= 'a' && character <= 'z')
                || (character >= '0' && character <= '9');
            safeProfile[out++] = alphaNumeric ? static_cast<char>(character) : '_';
        }
    }
    if (!out)
        I_strncpyz(safeProfile, "default", sizeof(safeProfile));
    return va("jsg_iw4_campaign_profile_%s.txt", safeProfile);
}

static IW4CampaignProfileValue IW4Campaign_DefaultProfileValue(const std::string &field)
{
    IW4CampaignProfileValue value;
    // OpenIW4's profile model documents these defaults. MW2's Special Ops
    // scripts also use table-selected integer names, where zero means the
    // player has not recorded a time or score yet.
    if (field == "takecoverwarnings")
        value.integer = -1;
    else if (field == "autoaim")
        value.integer = 1;
    else if (field == "missionhighestdifficulty" || field == "missionsohighestdifficulty")
    {
        value.isString = true;
        value.string.clear();
    }
    return value;
}

static void IW4Campaign_LoadLocalProfileData()
{
    if (s_iw4CampaignProfileLoaded)
        return;
    s_iw4CampaignProfileLoaded = true;

    const std::string fileName = IW4Campaign_ProfileFileName();
    void *rawData = nullptr;
    const int fileSize = FS_ReadFile(fileName.c_str(), &rawData);
    if (fileSize <= 0 || !rawData)
    {
        if (rawData)
            FS_FreeFile(static_cast<char *>(rawData));
        return;
    }

    const std::string data(static_cast<const char *>(rawData), static_cast<size_t>(fileSize));
    FS_FreeFile(static_cast<char *>(rawData));
    size_t lineStart = 0;
    while (lineStart < data.size())
    {
        const size_t lineEnd = data.find('\n', lineStart);
        const std::string line = data.substr(lineStart,
            lineEnd == std::string::npos ? std::string::npos : lineEnd - lineStart);
        lineStart = lineEnd == std::string::npos ? data.size() : lineEnd + 1;
        const size_t firstTab = line.find('\t');
        const size_t secondTab = firstTab == std::string::npos
            ? std::string::npos : line.find('\t', firstTab + 1);
        if (line.size() < 3 || firstTab != 1 || secondTab == std::string::npos)
            continue;

        std::string key;
        if (!IW4Campaign_NormalizeProfileField(line.substr(firstTab + 1,
                secondTab - firstTab - 1).c_str(), key))
            continue;

        IW4CampaignProfileValue value;
        const std::string text = line.substr(secondTab + 1);
        if (line[0] == 'I')
        {
            char *end = nullptr;
            const long parsed = strtol(text.c_str(), &end, 10);
            if (!end || *end || parsed < INT32_MIN || parsed > INT32_MAX)
                continue;
            value.integer = static_cast<int32_t>(parsed);
        }
        else if (line[0] == 'S')
        {
            value.isString = true;
            value.string = text;
        }
        else
            continue;
        s_iw4CampaignProfileValues[key] = std::move(value);
    }
}

static void IW4Campaign_SaveLocalProfileData()
{
    IW4Campaign_LoadLocalProfileData();
    if (!s_iw4CampaignProfileDirty)
        return;

    std::vector<std::string> keys;
    keys.reserve(s_iw4CampaignProfileValues.size());
    for (const auto &entry : s_iw4CampaignProfileValues)
        keys.push_back(entry.first);
    std::sort(keys.begin(), keys.end());

    std::string data;
    for (const std::string &key : keys)
    {
        const IW4CampaignProfileValue &value = s_iw4CampaignProfileValues.at(key);
        if (value.isString && value.string.find_first_of("\t\r\n") != std::string::npos)
            continue;
        data += value.isString ? "S\t" : "I\t";
        data += key;
        data += '\t';
        data += value.isString ? value.string : std::to_string(value.integer);
        data += '\n';
    }

    const std::string fileName = IW4Campaign_ProfileFileName();
    if (!FS_WriteFile(const_cast<char *>(fileName.c_str()), data.data(),
            static_cast<uint32_t>(data.size())))
    {
        Com_PrintWarning(CON_CHANNEL_SYSTEM,
            "Could not save IW4 campaign profile data to %s.\n", fileName.c_str());
        return;
    }
    s_iw4CampaignProfileDirty = false;
}

static bool IW4Campaign_IsLocalProfilePlayer(scr_entref_t entref)
{
    if (entref.classnum || entref.entnum >= MAX_CLIENTS || !g_entities[entref.entnum].client)
    {
        Scr_ObjectError("local player settings must be accessed from a player entity");
        return false;
    }
    return entref.entnum == 0;
}

static uint64_t IW4Campaign_GetIntelFoundMask()
{
    IW4Campaign_LoadLocalProfileData();
    auto getWord = [](const char *field)
    {
        const auto found = s_iw4CampaignProfileValues.find(field);
        if (found == s_iw4CampaignProfileValues.end() || found->second.isString)
            return uint32_t{};
        return static_cast<uint32_t>(found->second.integer);
    };
    return static_cast<uint64_t>(getWord("intel_found_low"))
        | (static_cast<uint64_t>(getWord("intel_found_high")) << 32);
}

static void IW4Campaign_SetIntelFoundMask(uint64_t mask)
{
    auto setWord = [](const char *field, uint32_t bits)
    {
        int32_t integer;
        std::memcpy(&integer, &bits, sizeof(integer));
        IW4CampaignProfileValue value;
        value.integer = integer;
        s_iw4CampaignProfileValues[field] = std::move(value);
    };
    setWord("intel_found_low", static_cast<uint32_t>(mask));
    setWord("intel_found_high", static_cast<uint32_t>(mask >> 32));
    s_iw4CampaignProfileDirty = true;
}

static void IW4Campaign_GetPlayerIntelIsFound(scr_entref_t entref)
{
    if (Scr_GetNumParam() != 1)
    {
        Scr_ParamError(0, "GetPlayerIntelIsFound requires one intel number");
        return;
    }
    if (!IW4Campaign_IsLocalProfilePlayer(entref))
    {
        if (!entref.classnum && entref.entnum < MAX_CLIENTS && g_entities[entref.entnum].client)
            Scr_AddInt(0);
        return;
    }

    const int intelNumber = Scr_GetInt(0);
    const bool found = intelNumber >= 1 && intelNumber <= 64
        && (IW4Campaign_GetIntelFoundMask() & (uint64_t{1} << (intelNumber - 1))) != 0;
    Scr_AddInt(found ? 1 : 0);
}

static void IW4Campaign_SetPlayerIntelFound(scr_entref_t entref)
{
    if (Scr_GetNumParam() != 1)
    {
        Scr_ParamError(0, "SetPlayerIntelFound requires one intel number");
        return;
    }
    if (!IW4Campaign_IsLocalProfilePlayer(entref))
        return;

    const int intelNumber = Scr_GetInt(0);
    if (intelNumber < 1 || intelNumber > 64)
        return;

    const uint64_t current = IW4Campaign_GetIntelFoundMask();
    const uint64_t updated = current | (uint64_t{1} << (intelNumber - 1));
    if (updated != current)
        IW4Campaign_SetIntelFoundMask(updated);
}

static void IW4Campaign_GetLocalPlayerProfileData(scr_entref_t entref)
{
    if (!IW4Campaign_IsLocalProfilePlayer(entref))
    {
        if (!entref.classnum && entref.entnum < MAX_CLIENTS && g_entities[entref.entnum].client)
            Scr_AddUndefined();
        return;
    }
    if (Scr_GetNumParam() != 1)
    {
        Scr_Error("getlocalplayerprofiledata requires exactly one setting name");
        return;
    }

    std::string key;
    if (!IW4Campaign_NormalizeProfileField(Scr_GetString(0), key))
    {
        Scr_ParamError(0, "invalid local player profile setting name");
        return;
    }

    IW4Campaign_LoadLocalProfileData();
    const auto found = s_iw4CampaignProfileValues.find(key);
    const IW4CampaignProfileValue value = found == s_iw4CampaignProfileValues.end()
        ? IW4Campaign_DefaultProfileValue(key) : found->second;
    if (value.isString)
        Scr_AddString(value.string.c_str());
    else
        Scr_AddInt(value.integer);
}

static void IW4Campaign_SetLocalPlayerProfileData(scr_entref_t entref)
{
    if (!IW4Campaign_IsLocalProfilePlayer(entref))
        return;
    if (Scr_GetNumParam() != 2)
    {
        Scr_Error("setlocalplayerprofiledata expects exactly a setting name and value");
        return;
    }

    std::string key;
    if (!IW4Campaign_NormalizeProfileField(Scr_GetString(0), key))
    {
        Scr_ParamError(0, "invalid local player profile setting name");
        return;
    }

    IW4CampaignProfileValue value;
    if (Scr_GetType(1) == VAR_INTEGER)
    {
        value.integer = Scr_GetInt(1);
        if (key == "percentcompletesp" || key == "percentcompletemp" || key == "percentcompleteso")
            value.integer = static_cast<uint8_t>(value.integer);
        else if (key == "haseverplayed_sp" || key == "autoaim")
            value.integer = value.integer != 0;
    }
    else if (Scr_GetType(1) == VAR_STRING || Scr_GetType(1) == VAR_ISTRING)
    {
        const char *stringValue = Scr_GetString(1);
        if (!stringValue || strpbrk(stringValue, "\t\r\n"))
        {
            Scr_ParamError(1, "profile strings cannot contain tabs or line breaks");
            return;
        }
        value.isString = true;
        value.string = stringValue;
    }
    else
    {
        Scr_ParamError(1, "local player profile value must be an integer or string");
        return;
    }

    IW4Campaign_LoadLocalProfileData();
    s_iw4CampaignProfileValues[key] = std::move(value);
    s_iw4CampaignProfileDirty = true;
}

static void IW4Campaign_GetPlayerSetting(scr_entref_t entref)
{
    if (!IW4Campaign_IsLocalProfilePlayer(entref))
        return;
    if (Scr_GetNumParam() != 1)
    {
        Scr_Error("getplayersetting requires exactly one setting name");
        return;
    }

    const char *setting = Scr_GetString(0);
    if (I_stricmp(setting, "gameskill"))
    {
        Scr_ParamError(0, "GetPlayerSetting only supports gameskill");
        return;
    }

    const char *skillDvar = Dvar_FindVar("g_gameskill_player_1")
        ? "g_gameskill_player_1" : "g_gameskill";
    Scr_AddString(Dvar_GetVariantString(skillDvar));
}

static void IW4Campaign_SetWeaponHudIconOverride(scr_entref_t entref)
{
    if (entref.classnum || entref.entnum >= MAX_CLIENTS || !g_entities[entref.entnum].client)
    {
        Scr_ObjectError("setWeaponHudIconOverride requires a player entity");
        return;
    }
    if (Scr_GetNumParam() != 2)
    {
        Scr_Error("setWeaponHudIconOverride expects an action slot and material name");
        return;
    }

    const char *slotName = Scr_GetString(0);
    int slot = -1;
    if (!I_stricmp(slotName, "actionslot1")) slot = 0;
    else if (!I_stricmp(slotName, "actionslot2")) slot = 1;
    else if (!I_stricmp(slotName, "actionslot3")) slot = 2;
    else if (!I_stricmp(slotName, "actionslot4")) slot = 3;
    if (slot < 0)
    {
        Scr_ParamError(0, "expected actionslot1, actionslot2, actionslot3, or actionslot4");
        return;
    }

    const char *material = Scr_GetString(1);
    if (!material || !material[0] || strlen(material) >= sizeof(s_iw4CampaignWeaponHudIconOverrides[0][0])
        || strpbrk(material, "\"; \t\r\n\\"))
    {
        Scr_ParamError(1, "material name is empty, too long, or contains command separators");
        return;
    }

    char *overrideName = s_iw4CampaignWeaponHudIconOverrides[entref.entnum][slot];
    if (I_stricmp(material, "none"))
        I_strncpyz(overrideName, material, sizeof(s_iw4CampaignWeaponHudIconOverrides[0][0]));
    else
        overrideName[0] = '\0';

    SV_GameSendServerCommand(entref.entnum, SV_CMD_RELIABLE,
        va("iw4weaponhudiconoverride %d %s", slot, I_stricmp(material, "none") ? material : "none"));
}

static void Campaign_UpdateGamerProfile()
{
    if (DB_IsIW4CampaignSession())
        IW4Campaign_SaveLocalProfileData();
    // CoD4 SP already routes this native to the standard profile update
    // command. Keep that shared path and flush the IW4 campaign profile first.
    Cbuf_AddText(0, "updategamerprofile\n");
}

static void IW3Campaign_MissionSuccess()
{
    if (Scr_GetNumParam() > 2)
        Scr_Error("missionSuccess only takes two parameters: missionSuccess(nextMap, persistent)\n");
    if (Scr_GetNumParam() < 1)
        Scr_Error("missionSuccess requires a nextMap parameter\n");

    const char *nextMap = Scr_GetString(0);
    const int savePersist = Scr_GetNumParam() > 1 ? Scr_GetInt(1) : 0;
    if (!IsIW3CampaignMapName(nextMap))
    {
        // Keep the native MP host in its explicit CoD4 co-op map route. Do not
        // let the retail SP map transition silently switch runtime modes.
        Com_PrintWarning(CON_CHANNEL_SERVER,
            "CoD4 campaign co-op missionSuccess requested unsupported next map '%s'; no runtime switch was issued.\n",
            nextMap);
        return;
    }

    if (level.finished)
        Scr_Error("campaign mission success already scheduled\n");
    level.finished = 2;
    level.savepersist = savePersist;
    Com_Printf(CON_CHANNEL_SERVER,
        "CoD4 campaign co-op mission success: requesting native MP-hosted map %s.\n", nextMap);
    Cbuf_AddText(0, va("coopmap %s\n", nextMap));
}

static void IW3Campaign_ChangeLevel()
{
    const int paramCount = Scr_GetNumParam();
    if (paramCount < 1 || paramCount > 3)
    {
        Scr_Error("USAGE: changelevel( <nextMap>, [savePersistent], [exitTime] )\n");
        return;
    }

    const char *nextMap = Scr_GetString(0);
    const int savePersist = paramCount > 1 ? Scr_GetInt(1) : 0;
    int exitDelay = 0;
    if (paramCount > 2)
    {
        const float exitSeconds = Scr_GetFloat(2);
        if (!std::isfinite(exitSeconds) || exitSeconds < 0.0f || exitSeconds > 3600.0f)
        {
            Scr_ParamError(2, "exitTime must be between zero and 3600 seconds");
            return;
        }
        exitDelay = static_cast<int>(exitSeconds * 1000.0f + 0.5f);
    }

    if (!IsIW3CampaignMapName(nextMap))
    {
        Com_PrintWarning(CON_CHANNEL_SERVER,
            "CoD4 campaign co-op changelevel requested unsupported next map '%s'; no runtime switch was issued.\n",
            nextMap);
        return;
    }

    if (level.finished)
    {
        Com_PrintWarning(CON_CHANNEL_SERVER, "CoD4 campaign co-op changelevel was already scheduled.\n");
        return;
    }

    level.savepersist = savePersist;
    if (exitDelay > 0)
    {
        I_strncpyz(s_iw3CampaignPendingChangeLevelMap, nextMap,
            sizeof(s_iw3CampaignPendingChangeLevelMap));
        s_iw3CampaignChangeLevelTime = level.time + exitDelay;
        Com_Printf(CON_CHANNEL_SERVER,
            "CoD4 campaign co-op changelevel: queued native MP-hosted map %s after %d ms.\n",
            nextMap, exitDelay);
        return;
    }

    level.finished = 2;
    Com_Printf(CON_CHANNEL_SERVER,
        "CoD4 campaign co-op changelevel: requesting native MP-hosted map %s.\n", nextMap);
    Cbuf_AddText(0, va("coopmap %s\n", nextMap));
}

static void IW3Campaign_MissionFailed()
{
    if (Scr_GetNumParam() != 0)
        Scr_Error("missionFailed takes no parameters\n");
    if (level.finished || s_iw3CampaignMissionFailureTime)
        return;

    bool playerPresent = false;
    for (int i = 0; i < level.maxclients; ++i)
        playerPresent = playerPresent || (g_entities[i].r.inuse && g_entities[i].client);
    if (!playerPresent)
        return;

    s_iw3CampaignMissionFailureTime = level.time + 3000;
    Com_Printf(CON_CHANNEL_SERVER,
        "CoD4 campaign mission failed: queued checkpoint restoration after the retail 3-second delay.\n");
}

static void IW3Campaign_SetSavedDvar()
{
    const char *dvarName = Scr_GetString(0);
    char constructedValue[1024]{};
    const char *dvarValue;
    if (Scr_GetType(1) == 3)
    {
        Scr_ConstructMessageString(1, Scr_GetNumParam() - 1,
            "Dvar Value", constructedValue, sizeof(constructedValue));
        dvarValue = constructedValue;
    }
    else
    {
        dvarValue = Scr_GetString(1);
    }

    if (!Dvar_IsValidName(dvarName))
        Scr_Error(va("Dvar %s has an invalid dvar name", dvarName));
    if (!Dvar_FindVar(dvarName))
        Scr_Error(va("SetSavedDvar(): The dvar \"%s\" does not exist.", dvarName));

    char value[1024]{};
    for (size_t i = 0; i + 1 < sizeof(value) && dvarValue[i]; ++i)
    {
        value[i] = dvarValue[i] == '"' ? '\'' : dvarValue[i];
    }
    Dvar_SetFromStringByNameFromSource(dvarName, value, DVAR_SOURCE_SCRIPT);
}

static void IW4Campaign_SetSavedDvar()
{
    // MW2 campaign scripts pass ordinary string values here (for example,
    // SetSavedDvar("cg_fovScale", "1")). Resolve this in the IW4 provider
    // before shared MP actor fallbacks so its provider-specific registration
    // and CoD4 SP-compatible string handling are unambiguous.
    if (Scr_GetNumParam() < 2)
    {
        Scr_Error("SetSavedDvar requires a dvar name and value");
        return;
    }
    const char *dvarName = Scr_GetString(0);
    char constructedValue[1024]{};
    const char *dvarValue;
    char numericValue[64]{};
    switch (Scr_GetType(1))
    {
    case VAR_ISTRING:
        Scr_ConstructMessageString(1, Scr_GetNumParam() - 1,
            "Dvar Value", constructedValue, sizeof(constructedValue));
        dvarValue = constructedValue;
        break;
    case VAR_STRING:
        dvarValue = Scr_GetString(1);
        break;
    case VAR_INTEGER:
        Com_sprintf(numericValue, sizeof(numericValue), "%d", Scr_GetInt(1));
        dvarValue = numericValue;
        break;
    case VAR_FLOAT:
        Com_sprintf(numericValue, sizeof(numericValue), "%.9g", static_cast<double>(Scr_GetFloat(1)));
        dvarValue = numericValue;
        break;
    case VAR_VECTOR:
    {
        float vector[3];
        Scr_GetVector(1, vector);
        Com_sprintf(numericValue, sizeof(numericValue), "%.9g %.9g %.9g",
            static_cast<double>(vector[0]), static_cast<double>(vector[1]), static_cast<double>(vector[2]));
        dvarValue = numericValue;
        break;
    }
    default:
        Scr_ParamError(1, "SetSavedDvar value must be a string, number, or vector");
        return;
    }

    if (!Dvar_IsValidName(dvarName))
    {
        Scr_Error(va("Dvar %s has an invalid dvar name", dvarName));
        return;
    }
    if (!Dvar_FindVar(dvarName))
    {
        Scr_Error(va("SetSavedDvar(): The dvar \"%s\" does not exist.", dvarName));
        return;
    }

    char value[1024]{};
    for (size_t i = 0; i + 1 < sizeof(value) && dvarValue[i]; ++i)
        value[i] = dvarValue[i] == '"' ? '\'' : dvarValue[i];
    Dvar_SetFromStringByNameFromSource(dvarName, value, DVAR_SOURCE_SCRIPT);
}

static int IW3Campaign_GetTeamFlags(int firstParam, const char *caller)
{
    int teamFlags = 0;
    for (int param = firstParam; param < Scr_GetNumParam(); ++param)
    {
        const char *teamName = Scr_GetString(param);
        if (!I_stricmp(teamName, "axis"))
            teamFlags |= 2;
        else if (!I_stricmp(teamName, "allies"))
            teamFlags |= 4;
        else if (!I_stricmp(teamName, "neutral"))
            teamFlags |= 8;
        else if (!I_stricmp(teamName, "all"))
            teamFlags |= 14;
        else
            Scr_Error(va("unknown team '%s' in %s (should be axis, allies, or neutral)", teamName, caller));
    }
    return teamFlags;
}

static void IW3Campaign_GetSpawnerTeamArray()
{
    const int teamFlags = IW3Campaign_GetTeamFlags(0, "getspawnerteamarray");
    if (!teamFlags)
    {
        Scr_Error("no team was specified - use getspawnerarray instead");
        return;
    }

    Scr_MakeArray();
    const int entityCount = level.num_entities < MAX_GENTITIES ? level.num_entities : MAX_GENTITIES;
    for (int i = 0; i < entityCount; ++i)
    {
        gentity_s *ent = &g_entities[i];
        if (!ent->r.inuse || static_cast<int>(ent->s.eType) != 0x12 || !ent->classname)
            continue;
        const char *classname = SL_ConvertToString(ent->classname);
        if (!classname || strncmp(classname, "actor_", 6u))
            continue;
        const int team = ent->item[0].ammoCount;
        if (team >= 0 && team < 32 && ((1u << team) & static_cast<unsigned int>(teamFlags)))
        {
            Scr_AddEntity(ent);
            Scr_AddArray();
        }
    }
}

void GScr_ResetIW3CampaignLevelMain()
{
    s_iw4CampaignLevelMainStarted = false;
    s_iw3CampaignLevelMainStarted = false;
    s_iw3CampaignMissionFailureTime = 0;
    s_iw4CampaignMissionFailureTime = 0;
    s_iw3CampaignChangeLevelTime = 0;
    s_iw3CampaignPendingChangeLevelMap[0] = '\0';
#if defined(KISAK_T4_ACTOR_RUNTIME)
    memset(s_t4TurretScriptState, 0, sizeof(s_t4TurretScriptState));
    memset(s_iw3CampaignProneAnimSets, 0, sizeof(s_iw3CampaignProneAnimSets));
#endif
}

void GScr_SetIW3CampaignLevelPlayer(gentity_s *player)
{
    if (!DB_IsIW3CampaignSession() || !player || !player->client)
        return;

    const uint32_t fieldName = SL_GetCanonicalString("player");
    const uint32_t field = FindVariable(scrVarPub.levelId, fieldName);
    const uint32_t playerObject = Scr_GetEntityId(player->s.number, CLASS_NUM_ENTITY);

    VariableValue value{};
    value.type = VAR_POINTER;
    value.u.pointerValue = playerObject;
    AddRefToObject(playerObject);
    if (field)
        SetVariableValue(field, &value);
    else
        SetNewVariableValue(GetNewVariable(scrVarPub.levelId, fieldName), &value);

    Com_Printf(CON_CHANNEL_SERVER,
        "CoD4 campaign level.player initialized to player entity %u before retail map main.\n",
        player->s.number);
}

void GScr_CheckIW3CampaignMissionFailure()
{
    if (!Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname")))
    {
        s_iw3CampaignMissionFailureTime = 0;
        s_iw3CampaignChangeLevelTime = 0;
        s_iw3CampaignPendingChangeLevelMap[0] = '\0';
        return;
    }

    if (s_iw3CampaignChangeLevelTime && level.time >= s_iw3CampaignChangeLevelTime)
    {
        char nextMap[sizeof(s_iw3CampaignPendingChangeLevelMap)];
        I_strncpyz(nextMap, s_iw3CampaignPendingChangeLevelMap, sizeof(nextMap));
        s_iw3CampaignChangeLevelTime = 0;
        s_iw3CampaignPendingChangeLevelMap[0] = '\0';
        if (!level.finished && nextMap[0])
        {
            level.finished = 2;
            Com_Printf(CON_CHANNEL_SERVER,
                "CoD4 campaign co-op changelevel: requesting native MP-hosted map %s.\n", nextMap);
            Cbuf_AddText(0, va("coopmap %s\n", nextMap));
            return;
        }
    }

    if (!s_iw3CampaignMissionFailureTime || level.time < s_iw3CampaignMissionFailureTime)
        return;

    s_iw3CampaignMissionFailureTime = 0;
    if (level.finished)
        return;
    svcheckpoint::RequestRestore();
}

void GScr_CheckIW4CampaignMissionFailure()
{
    if (!DB_IsIW4CampaignSession())
    {
        s_iw4CampaignMissionFailureTime = 0;
        return;
    }

    if (!s_iw4CampaignMissionFailureTime || level.time < s_iw4CampaignMissionFailureTime)
        return;

    s_iw4CampaignMissionFailureTime = 0;
    if (level.finished)
        return;

    svcheckpoint::RequestRestore();
}

bool GScr_RunIW3CampaignLevelMain()
{
    if (!Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname")) || s_iw3CampaignLevelMainStarted)
        return false;
    if (!g_scr_data.levelscript)
        Com_Error(ERR_DROP, "CoD4 campaign map %s has no compiled retail map main script.\n", Dvar_GetString("mapname"));

    s_iw3CampaignLevelMainStarted = true;
    const int wasInitializing = level.initializing;
    level.initializing = 1;
    Com_Printf(CON_CHANNEL_SERVER,
        "CoD4 campaign co-op startup: running retail %s main after player initialization in ClientBegin.\n",
        Dvar_GetString("mapname"));
    // G_InitGame's loading window can finish before the unified local client
    // reaches ClientBegin. SP starts its authored map main under LOADING_LEVEL
    // and clears that state only after the first script frame, so re-arm the
    // same lifecycle around this deferred campaign main entry.
    level.campaignLoading = IW3_CAMPAIGN_LOADING_LEVEL;
    level.campaignLoadingStartFrame = level.framenum;
    Scr_SetLoading(1);
    Scr_LoadLevel();
    level.initializing = wasInitializing;
    Com_Printf(CON_CHANNEL_SERVER,
        "CoD4 campaign co-op startup: retail %s main reached its first yield or return.\n",
        Dvar_GetString("mapname"));
    return true;
}

namespace
{
    bool s_t5NativeTDMCallbacksLoaded = false;
}

bool GScr_T5NativeTDMCallbacksLoaded()
{
    return s_t5NativeTDMCallbacksLoaded;
}

void __cdecl GScr_LoadGameTypeScript()
{
    char filename[68]; // [esp+0h] [ebp-48h] BYREF

#if defined(KISAK_UNIFIED_T5_PROVIDER)
    if (G_T5NativeTDMActive())
    {
        g_scr_data.gametype = {};
        s_t5NativeTDMCallbacksLoaded = false;
        if (!T5GameplaySession::Active())
        {
            Com_Printf(CON_CHANNEL_PARSERSCRIPT,
                "Native T5 TDM is using the JSG rule controller in an IW3 world; no T5 map script provider is active.\n");
            return;
        }

        // Compile the original BO1 TDM entry and callback registration from
        // the active native T5 zones. These calls remain namespaced away from
        // IW3 script symbols by T5NativeScript::CompileScope.
        T5NativeScript::CompileScope native;
        g_scr_data.gametype.main = GScr_LoadScriptAndLabel(
            "t5_native/maps/mp/gametypes/tdm", "main", 1);
        const char *callback = "t5_native/maps/mp/gametypes/_callbacksetup";
        g_scr_data.gametype.startupgametype = GScr_LoadScriptAndLabel(
            callback, "CodeCallback_StartGameType", 1);
        g_scr_data.gametype.playerconnect = GScr_LoadScriptAndLabel(
            callback, "CodeCallback_PlayerConnect", 1);
        g_scr_data.gametype.playerdisconnect = GScr_LoadScriptAndLabel(
            callback, "CodeCallback_PlayerDisconnect", 1);
        g_scr_data.gametype.playerdamage = GScr_LoadScriptAndLabel(
            callback, "CodeCallback_PlayerDamage", 1);
        g_scr_data.gametype.playerkilled = GScr_LoadScriptAndLabel(
            callback, "CodeCallback_PlayerKilled", 1);
        g_scr_data.gametype.playerlaststand = GScr_LoadScriptAndLabel(
            callback, "CodeCallback_PlayerLastStand", 1);
        s_t5NativeTDMCallbacksLoaded = true;
        Com_Printf(CON_CHANNEL_PARSERSCRIPT,
            "Original T5 TDM and player lifecycle callbacks compiled from native zone scripts.\n");
        return;
    }
#endif

    Com_sprintf(filename, 0x40u, "maps/mp/gametypes/%s", g_gametype->current.string);
    g_scr_data.gametype.main = GScr_LoadScriptAndLabel(filename, "main", 1);
    g_scr_data.gametype.startupgametype = GScr_LoadScriptAndLabel(
        "maps/mp/gametypes/_callbacksetup",
        "CodeCallback_StartGameType",
        1);
    g_scr_data.gametype.playerconnect = GScr_LoadScriptAndLabel(
        "maps/mp/gametypes/_callbacksetup",
        "CodeCallback_PlayerConnect",
        1);
    g_scr_data.gametype.playerdisconnect = GScr_LoadScriptAndLabel(
        "maps/mp/gametypes/_callbacksetup",
        "CodeCallback_PlayerDisconnect",
        1);
    g_scr_data.gametype.playerdamage = GScr_LoadScriptAndLabel(
        "maps/mp/gametypes/_callbacksetup",
        "CodeCallback_PlayerDamage",
        1);
    g_scr_data.gametype.playerkilled = GScr_LoadScriptAndLabel(
        "maps/mp/gametypes/_callbacksetup",
        "CodeCallback_PlayerKilled",
        1);
    g_scr_data.gametype.playerlaststand = GScr_LoadScriptAndLabel(
        "maps/mp/gametypes/_callbacksetup",
        "CodeCallback_PlayerLastStand",
        1);
}

int32_t __cdecl GScr_LoadScriptAndLabel(const char *filename, const char *label, int32_t bEnforceExists)
{
    int32_t func; // [esp+0h] [ebp-4h]

    if (G_ExitAfterConnectPaths())
        return 0;
    if (!Scr_LoadScript(filename) && bEnforceExists)
        Com_Error(ERR_DROP, "Could not find script %s", filename);
    func = Scr_GetFunctionHandle(filename, label);
    if (!func)
    {
        if (bEnforceExists)
            Com_Error(ERR_DROP, "Could not find label %s in script %s", label, filename);
    }
    return func;
}

// Discover the map's actor and traversal script names before compiling them.
// Handles stay outside IW3's ABI-checked structs until the co-op actor and
// path systems are integrated.
static void G_CollectActorEntityScripts(bool inspectT4Sources)
{
    s_actorTypeScripts.clear();
    s_actorTraversalScripts.clear();
    s_iw3CampaignTurretAnimScripts.clear();
    SpawnVar spawnVar{};
    G_ResetEntityParsePoint();
    while (G_ParseSpawnVars(&spawnVar))
    {
        const char *classname;
        G_SpawnString(&spawnVar, "classname", "", &classname);
        if (!I_strnicmp(classname, "actor_", 6) && classname[6])
        {
            const char *name = classname + 6;
            bool seen = false;
            for (const auto &entry : s_actorTypeScripts)
                if (!I_stricmp(entry.name.c_str(), name)) { seen = true; break; }
            if (!seen) s_actorTypeScripts.push_back({name});
        }
        else if (!I_stricmp(classname, "node_negotiation_begin"))
        {
            const char *name;
            G_SpawnString(&spawnVar, "animscript", "", &name);
            if (!*name) continue;
            bool seen = false;
            for (const auto &entry : s_actorTraversalScripts)
                if (!I_stricmp(entry.name.c_str(), name)) { seen = true; break; }
            if (!seen) s_actorTraversalScripts.push_back({name});
        }
        else if (!inspectT4Sources
            && (!I_stricmp(classname, "misc_mg42") || !I_stricmp(classname, "misc_turret")))
        {
            const char *weaponInfoName;
            G_SpawnString(&spawnVar, "weaponinfo", "", &weaponInfoName);
            const unsigned int weaponIndex = G_GetWeaponIndexForName(weaponInfoName);
            if (!weaponIndex)
            {
                Com_PrintError(CON_CHANNEL_PARSERSCRIPT,
                    "ERROR: could not find weapon info '%s' for %s\n", weaponInfoName, classname);
                continue;
            }

            WeaponDef *weaponDef = BG_GetWeaponDef(weaponIndex);
            if (weaponDef->weapClass != WEAPCLASS_TURRET)
            {
                Com_PrintError(CON_CHANNEL_PARSERSCRIPT,
                    "ERROR: weapClass in weapon info '%s' for %s must be 'turret'\n",
                    weaponInfoName, classname);
                continue;
            }

            const char *scriptName = weaponDef->szScript;
            if (!scriptName || !*scriptName)
                continue;
            bool seen = false;
            for (auto &entry : s_iw3CampaignTurretAnimScripts)
            {
                if (!I_stricmp(entry.name.c_str(), scriptName))
                {
                    if (std::find(entry.weaponIndices.begin(), entry.weaponIndices.end(), weaponIndex)
                        == entry.weaponIndices.end())
                        entry.weaponIndices.push_back(weaponIndex);
                    seen = true;
                    break;
                }
            }
            if (!seen)
                s_iw3CampaignTurretAnimScripts.push_back({scriptName, {weaponIndex}});
        }
    }
    G_ResetEntityParsePoint();
    Com_Printf(CON_CHANNEL_PARSERSCRIPT, "%s entity scripts: %zu actor types, %zu traversal scripts identified from original map entities.\n",
        inspectT4Sources ? "T4 co-op" : "CoD4 campaign",
        s_actorTypeScripts.size(), s_actorTraversalScripts.size());
    if (!inspectT4Sources)
        Com_Printf(CON_CHANNEL_PARSERSCRIPT,
            "CoD4 campaign turret weapon animscripts identified from original map entities: %zu.\n",
            s_iw3CampaignTurretAnimScripts.size());
    if (inspectT4Sources)
    {
        for (const auto &entry : s_actorTypeScripts)
        {
            const std::string filename = "aitype/" + entry.name + ".gsc";
            std::string contents, source;
            if (DB_T4OatReadRawFile(filename.c_str(), contents, source))
                Com_Printf(CON_CHANNEL_PARSERSCRIPT, "  actor type: %s (%s, %zu bytes)\n",
                    filename.c_str(), source.c_str(), contents.size());
            else
                Com_PrintWarning(CON_CHANNEL_PARSERSCRIPT, "  actor type script missing from retained WaW fastfiles: %s\n", filename.c_str());
        }
        for (const auto &entry : s_actorTraversalScripts)
            Com_Printf(CON_CHANNEL_PARSERSCRIPT, "  traversal: animscripts/traverse/%s\n", entry.name.c_str());
        if (!s_actorTypeScripts.empty())
        {
            std::string contents, source;
            if (DB_T4OatReadRawFile("codescripts/character.gsc", contents, source))
                Com_Printf(CON_CHANNEL_PARSERSCRIPT, "  character helper: codescripts/character.gsc (%s, %zu bytes)\n",
                    source.c_str(), contents.size());
            else
                Com_PrintWarning(CON_CHANNEL_PARSERSCRIPT, "  WaW character helper missing from retained fastfiles: codescripts/character.gsc\n");
            if (DB_T4OatReadRawFile("animtrees/generic_human.atr", contents, source))
                Com_Printf(CON_CHANNEL_PARSERSCRIPT, "  human animation tree source: animtrees/generic_human.atr (%s, %zu bytes)\n",
                    source.c_str(), contents.size());
            else
                Com_PrintWarning(CON_CHANNEL_PARSERSCRIPT, "  WaW generic human animation tree is missing from retained fastfiles\n");
        }
    }
}

static bool T4Coop_CanLinkMissingScriptSymbol()
{
    return DB_IsT4CoopSession() && Scr_IsT4CoopScriptSource(scrParserPub.scriptfilename);
}

static bool T4Coop_IsIdentifierStart(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
}

static bool T4Coop_IsIdentifierChar(char c)
{
    return T4Coop_IsIdentifierStart(c) || (c >= '0' && c <= '9');
}

static size_t T4Coop_SkipScriptTrivia(const std::string &source, size_t position)
{
    while (position < source.size())
    {
        if (std::isspace(static_cast<unsigned char>(source[position])))
        {
            ++position;
            continue;
        }
        if (position + 1 < source.size() && source[position] == '/' && source[position + 1] == '/')
        {
            position = source.find('\n', position + 2);
            if (position == std::string::npos) return source.size();
            continue;
        }
        if (position + 1 < source.size() && source[position] == '/' && source[position + 1] == '*')
        {
            position = source.find("*/", position + 2);
            if (position == std::string::npos) return source.size();
            position += 2;
            continue;
        }
        if (position + 1 < source.size() && source[position] == '/' && source[position + 1] == '#')
        {
            position = source.find("#/", position + 2);
            if (position == std::string::npos) return source.size();
            position += 2;
            continue;
        }
        break;
    }
    return position;
}

static size_t T4Coop_SkipString(const std::string &source, size_t position)
{
    ++position;
    while (position < source.size())
    {
        if (source[position] == '\\' && position + 1 < source.size())
        {
            position += 2;
            continue;
        }
        if (source[position++] == '"') break;
    }
    return position;
}

static void T4Coop_CollectScriptFunctionNames(const std::string &source, std::unordered_set<std::string> &names)
{
    int braceDepth = 0;
    size_t position = 0;
    while (position < source.size())
    {
        position = T4Coop_SkipScriptTrivia(source, position);
        if (position >= source.size()) break;
        if (source[position] == '"')
        {
            position = T4Coop_SkipString(source, position);
            continue;
        }
        if (braceDepth == 0 && T4Coop_IsIdentifierStart(source[position]))
        {
            const size_t nameStart = position++;
            while (position < source.size() && T4Coop_IsIdentifierChar(source[position])) ++position;
            std::string name = source.substr(nameStart, position - nameStart);
            std::transform(name.begin(), name.end(), name.begin(),
                [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            size_t probe = T4Coop_SkipScriptTrivia(source, position);
            if (probe < source.size() && source[probe] == '(')
            {
                int parenDepth = 1;
                ++probe;
                while (probe < source.size() && parenDepth)
                {
                    probe = T4Coop_SkipScriptTrivia(source, probe);
                    if (probe >= source.size()) break;
                    if (source[probe] == '"')
                    {
                        probe = T4Coop_SkipString(source, probe);
                        continue;
                    }
                    if (source[probe] == '(') ++parenDepth;
                    else if (source[probe] == ')') --parenDepth;
                    ++probe;
                }
                probe = T4Coop_SkipScriptTrivia(source, probe);
                if (!parenDepth && probe < source.size() && source[probe] == '{')
                    names.insert(name);
            }
            continue;
        }
        if (source[position] == '{') ++braceDepth;
        else if (source[position] == '}') --braceDepth;
        ++position;
    }
}

static void T4Coop_CollectIncludedScriptFunctions(
    const std::string &scriptName,
    const std::string &source,
    std::unordered_set<std::string> &visited,
    std::unordered_set<std::string> &functions)
{
    T4Coop_CollectScriptFunctionNames(source, functions);
    size_t lineStart = 0;
    int blockComment = 0; // 1: C block comment, 2: GSC /# comment.
    while (lineStart < source.size())
    {
        size_t token = lineStart;
        const size_t newline = source.find('\n', lineStart);
        const size_t lineEnd = newline == std::string::npos ? source.size() : newline;
        while (token < lineEnd)
        {
            if (blockComment)
            {
                const char close0 = blockComment == 1 ? '*' : '#';
                const char close1 = blockComment == 1 ? '/' : '/';
                size_t close = std::string::npos;
                for (size_t i = token; i + 1 < lineEnd; ++i)
                {
                    if (source[i] == close0 && source[i + 1] == close1) { close = i; break; }
                }
                if (close == std::string::npos) break;
                token = close + 2;
                blockComment = 0;
                continue;
            }
            if (source[token] == ' ' || source[token] == '\t' || source[token] == '\r') { ++token; continue; }
            if (token + 1 < lineEnd && source[token] == '/' && source[token + 1] == '/') break;
            if (token + 1 < lineEnd && source[token] == '/' && source[token + 1] == '*')
            {
                blockComment = 1;
                token += 2;
                continue;
            }
            if (token + 1 < lineEnd && source[token] == '/' && source[token + 1] == '#')
            {
                blockComment = 2;
                token += 2;
                continue;
            }
            break;
        }
        if (token < source.size() && source[token] == '#' && source.compare(token, 8, "#include") == 0
            && (token + 8 == source.size() || std::isspace(static_cast<unsigned char>(source[token + 8]))))
        {
            token = T4Coop_SkipScriptTrivia(source, token + 8);
            std::string includeName;
            if (token < source.size() && source[token] == '"')
            {
                const size_t end = source.find('"', token + 1);
                if (end != std::string::npos) includeName = source.substr(token + 1, end - token - 1);
            }
            else
            {
                const size_t end = source.find_first_of("; \t\r\n", token);
                if (end != std::string::npos) includeName = source.substr(token, end - token);
            }
            std::replace(includeName.begin(), includeName.end(), '\\', '/');
            if (!includeName.empty() && includeName.size() > 4
                && I_stricmp(includeName.c_str() + includeName.size() - 4, ".gsc"))
                includeName += ".gsc";
            if (!includeName.empty())
            {
                std::string key = includeName;
                std::transform(key.begin(), key.end(), key.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
                if (visited.insert(key).second)
                {
                    std::string includedSource, sourceLabel;
                    if (DB_T4OatReadRawFile(includeName.c_str(), includedSource, sourceLabel))
                        T4Coop_CollectIncludedScriptFunctions(includeName, includedSource, visited, functions);
                }
            }
        }
        if (newline == std::string::npos) break;
        lineStart = newline + 1;
    }
    (void)scriptName;
}

static bool T4Coop_IsFunctionDeclaredInCurrentScriptGraph(const char *name)
{
    if (!name || !scrParserPub.scriptfilename)
        return false;
    std::string key = scrParserPub.scriptfilename;
    std::transform(key.begin(), key.end(), key.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    auto found = s_t4IncludedScriptFunctions.find(key);
    if (found == s_t4IncludedScriptFunctions.end())
    {
        std::string currentSource, sourceLabel;
        if (!DB_T4OatReadRawFile(scrParserPub.scriptfilename, currentSource, sourceLabel))
            return false;
        std::unordered_set<std::string> visited;
        visited.insert(key);
        std::unordered_set<std::string> functions;
        T4Coop_CollectIncludedScriptFunctions(key, currentSource, visited, functions);
        found = s_t4IncludedScriptFunctions.emplace(key, std::move(functions)).first;
    }
    std::string functionName = name;
    std::transform(functionName.begin(), functionName.end(), functionName.begin(),
        [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return found->second.find(functionName) != found->second.end();
}

static void G_LoadActorEntityScripts()
{
    for (auto &entry : s_actorTypeScripts)
    {
        const std::string filename = "aitype/" + entry.name;
        entry.mainHandle = GScr_LoadScriptAndLabel(filename.c_str(), "main", 1);
        entry.precacheHandle = GScr_LoadScriptAndLabel(filename.c_str(), "precache", 1);
        entry.spawnerHandle = GScr_LoadScriptAndLabel(filename.c_str(), "spawner", 1);
    }
    unsigned int campaignPathScriptsCached = 0;
    for (auto &entry : s_actorTraversalScripts)
    {
        const std::string filename = "animscripts/traverse/" + entry.name;
        entry.mainHandle = GScr_LoadScriptAndLabel(filename.c_str(), "main", 1);
        // SP path-node loading resolves `animscript` through the type-1 hunk
        // file cache. The MP campaign loader compiled these scripts but did
        // not publish the same name-to-main-handle mapping before entity
        // parsing, so every authored negotiation node was rejected.
        if (!DB_IsT4CoopSession() && entry.mainHandle
            && !Hunk_FindDataForFile(1, entry.name.c_str()))
        {
            Hunk_SetDataForFile(1, entry.name.c_str(),
                reinterpret_cast<void *>(static_cast<uintptr_t>(entry.mainHandle)),
                [](int size) -> void * { return Hunk_AllocLow(size, "CampaignPathAnimscript", 5); });
            ++campaignPathScriptsCached;
        }
    }
    if (!DB_IsT4CoopSession())
        Com_Printf(CON_CHANNEL_PARSERSCRIPT,
            "CoD4 campaign path animscripts cached: %u of %zu authored scripts.\n",
            campaignPathScriptsCached, s_actorTraversalScripts.size());
}

static void IW3Campaign_LoadTurretAnimScripts()
{
    AnimScriptList *humanScripts = g_animScriptTable[AI_SPECIES_HUMAN];
    if (!humanScripts && !s_iw3CampaignTurretAnimScripts.empty())
        Com_Error(ERR_DROP, "CoD4 campaign turret animations require the human actor animation table");

    for (const auto &entry : s_iw3CampaignTurretAnimScripts)
    {
        const std::string filename = "animscripts/" + entry.name;
        const int function = GScr_LoadScriptAndLabel(filename.c_str(), "main", 0);
        if (!function)
        {
            Com_PrintError(CON_CHANNEL_PARSERSCRIPT,
                "CoD4 campaign turret weapon animation script '%s' did not provide a main label.\n",
                filename.c_str());
            continue;
        }

        const uint16_t name = static_cast<uint16_t>(GScr_AllocString(entry.name.c_str()));
        for (const unsigned int weaponIndex : entry.weaponIndices)
        {
            if (weaponIndex >= ARRAY_COUNT(humanScripts->weapons))
            {
                Com_PrintError(CON_CHANNEL_PARSERSCRIPT,
                    "CoD4 campaign turret weapon index %u is outside the actor animation table.\n",
                    weaponIndex);
                continue;
            }
            humanScripts->weapons[weaponIndex].func = function;
            humanScripts->weapons[weaponIndex].name = name;
        }
    }
}

#if defined(KISAK_T4_ACTOR_RUNTIME) && defined(KISAK_UNIFIED_RUNTIME)
// Campaign path adapters import authored node strings before they can bind the
// compiled main functions. Resolve each negotiation node after the map's
// traversal scripts have loaded, matching GScr_SetScriptsForPathNodes in SP.
void Campaign_BindTraversalScriptsToPathNodes()
{
    PathData *path = T4Path_Get();
    const bool t4Session = DB_IsT4CoopSession();
    const bool iw4Session = DB_IsIW4CampaignSession();
    const char *provider = iw4Session ? "IW4" : "T4";
    Com_Printf(CON_CHANNEL_SERVER,
        "%s campaign traversal path binding entered: path %p.\n", provider, path);
    if ((!t4Session && !iw4Session) || !path)
    {
        Com_PrintWarning(CON_CHANNEL_SERVER,
            "%s campaign traversal path binding skipped: path %p.\n", provider, path);
        return;
    }

    unsigned int bound = 0;
    unsigned int missing = 0;
    for (unsigned int i = 0; i < path->nodeCount; ++i)
    {
        pathnode_t &node = path->nodes[i];
        if (node.constant.type != NODE_NEGOTIATION_BEGIN)
            continue;

        const char *name = node.constant.animscript
            ? SL_ConvertToString(node.constant.animscript, SCRIPTINSTANCE_SERVER)
            : "";
        int handle = 0;
        for (const auto &entry : s_actorTraversalScripts)
        {
            if (entry.mainHandle && !I_stricmp(entry.name.c_str(), name))
            {
                handle = entry.mainHandle;
                break;
            }
        }

        node.constant.animscriptfunc = handle;
        if (handle)
        {
            ++bound;
            const char *target = node.constant.target
                ? SL_ConvertToString(node.constant.target, SCRIPTINSTANCE_SERVER) : "";
            const char *targetname = node.constant.targetname
                ? SL_ConvertToString(node.constant.targetname, SCRIPTINSTANCE_SERVER) : "";
            Com_Printf(CON_CHANNEL_SERVER,
                "%s traversal node bound: node %u script '%s' handle %d target '%s' targetname '%s' links %d/%d origin [%.1f %.1f %.1f].\n",
                provider,
                i, name, handle, target, targetname, node.dynamic.wLinkCount,
                node.constant.totalLinkCount, node.constant.vOrigin[0],
                node.constant.vOrigin[1], node.constant.vOrigin[2]);
            for (int linkIndex = 0; linkIndex < node.constant.totalLinkCount; ++linkIndex)
            {
                const pathlink_s &link = node.constant.Links[linkIndex];
                if (!link.negotiationLink && !link.disconnectCount)
                    continue;
                const pathnode_t &destination = path->nodes[link.nodeNum];
                const char *destTargetname = destination.constant.targetname
                    ? SL_ConvertToString(destination.constant.targetname, SCRIPTINSTANCE_SERVER) : "";
                Com_Printf(CON_CHANNEL_SERVER,
                    "%s traversal link: %u -> %u type %d negotiation %d disconnect %d targetname '%s' origin [%.1f %.1f %.1f].\n",
                    provider,
                    i, link.nodeNum, destination.constant.type, link.negotiationLink,
                    link.disconnectCount, destTargetname, destination.constant.vOrigin[0],
                    destination.constant.vOrigin[1], destination.constant.vOrigin[2]);
            }
        }
        else
        {
            ++missing;
            Com_PrintWarning(CON_CHANNEL_SERVER,
                "%s traversal node has no loaded main script: node %u script '%s' origin [%.1f %.1f %.1f]; disabling this invalid negotiation node.\n",
                provider,
                i, name, node.constant.vOrigin[0], node.constant.vOrigin[1], node.constant.vOrigin[2]);
            // SP rejects negotiation nodes whose authored traversal script
            // cannot be resolved. Keep the imported campaign graph from
            // reaching Actor_Negotiation_Think with a null callback.
            node.constant.type = NODE_BADNODE;
        }
    }

    Com_Printf(CON_CHANNEL_SERVER,
        "%s campaign traversal script binding complete: %u bound, %u missing.\n",
        provider, bound, missing);
}
#endif

int G_GetActorTypeMainHandle(const char *classname)
{
    if ((!DB_IsT4CoopSession() && !DB_HasGameplayCapability(MAP_CAPABILITY_HUMAN_ACTORS))
        || !classname || I_strnicmp(classname, "actor_", 6))
        return -1;
    const char *name = classname + 6;
    for (const auto &entry : s_actorTypeScripts)
    {
        if (!I_stricmp(entry.name.c_str(), name))
            return entry.mainHandle;
    }
    return -1;
}

// Like the WaW level startup, initialize direct actors and each map spawner,
// then run each actor's WaW animation-init script before the map main thread.
// Handles are compiled from the active map's own aitype scripts.
void G_RunActorTypeLoadScripts()
{
    constexpr int T4_ET_ACTOR_SPAWNER = 0x12;
    const int entityCount = level.num_entities < MAX_GENTITIES ? level.num_entities : MAX_GENTITIES;
    for (int i = 0; i < entityCount; ++i)
    {
        gentity_s *ent = &g_entities[i];
        if (!ent->r.inuse)
            continue;

        if ((Dvar_GetInt("developer") != 0) && i >= 588 && i <= 596)
        {
            Com_Printf(CON_CHANNEL_SERVER,
                       "Actor load scan: index %d entity %u type %u classname id %u pointer %p.\n",
                       i,
                       ent->s.number,
                       ent->s.eType,
                       ent->classname,
                       ent);
        }

        if (ent->actor)
        {
            if (DB_IsIW3CampaignSession() && ent->classname)
            {
                const char *classname = SL_ConvertToString(ent->classname, SCRIPTINSTANCE_SERVER);
                ActorTypeScript *type = nullptr;
                for (auto &entry : s_actorTypeScripts)
                {
                    if (!I_stricmp(entry.name.c_str(), classname + 6))
                    {
                        type = &entry;
                        break;
                    }
                }
                if (!type || !type->mainHandle)
                    Com_Error(ERR_DROP, "No actor main script for '%s'", classname);
                // CoD4 calls the actor type's precache contract for direct
                // map actors as well as map spawners. Keep this one-shot per
                // type; a direct actor may be the only instance of its type.
                if (type->precacheHandle)
                {
                    const bool tracePrecache = Dvar_GetBool("iw3_campaignActorStartupDiagnostics");
                    if (tracePrecache)
                        Com_Printf(CON_CHANNEL_SERVER,
                            "CoD4 campaign direct actor precache begins: entity %u class '%s' type '%s'.\n",
                            ent->s.number, classname, type->name.c_str());
                    const uint16_t precacheThread = Scr_ExecThread(type->precacheHandle, 0);
                    Scr_FreeThread(precacheThread);
                    type->precacheHandle = 0;
                    if (tracePrecache)
                        Com_Printf(CON_CHANNEL_SERVER,
                            "CoD4 campaign direct actor precache completed: entity %u class '%s'.\n",
                            ent->s.number, classname);
                }
            }
            if ((Dvar_GetInt("developer") != 0))
                Com_Printf(CON_CHANNEL_SERVER, "Actor main initialization begins: entity %u.\n", ent->s.number);
            Actor_FinishSpawning(ent->actor);
            if ((Dvar_GetInt("developer") != 0))
                Com_Printf(CON_CHANNEL_SERVER, "Actor main initialization completed: entity %u.\n", ent->s.number);
            continue;
        }

        if (static_cast<int>(ent->s.eType) != T4_ET_ACTOR_SPAWNER || !ent->classname)
            continue;
        const char *classname = SL_ConvertToString(ent->classname);
        if ((Dvar_GetInt("developer") != 0) && i >= 588 && i <= 596)
            Com_Printf(CON_CHANNEL_SERVER, "Actor load scan classname: index %d %s.\n", i, classname ? classname : "<null>");
        if (!classname || I_strnicmp(classname, "actor_", 6))
            continue;

        ActorTypeScript *type = nullptr;
        for (auto &entry : s_actorTypeScripts)
        {
            if (!I_stricmp(entry.name.c_str(), classname + 6))
            {
                type = &entry;
                break;
            }
        }
        if (!type || !type->spawnerHandle)
        {
            Com_Error(ERR_DROP, "No aitype spawner script loaded for '%s'", classname);
            return;
        }

        const dvar_s *actorStartupDiagnostics = DB_IsIW3CampaignSession()
            ? Dvar_FindVar("iw3_campaignActorStartupDiagnostics") : nullptr;
        const bool logActorStartup = actorStartupDiagnostics
            && actorStartupDiagnostics->type == DVAR_TYPE_BOOL
            && actorStartupDiagnostics->current.enabled;
        if ((Dvar_GetInt("developer") != 0 && !DB_IsIW3CampaignSession()) || logActorStartup)
        {
            Com_Printf(CON_CHANNEL_SERVER, "Actor spawner script begins: entity %u classname %s script %s handle %d.\n",
                       ent->s.number, classname, type->name.c_str(), type->spawnerHandle);
            Com_Printf(CON_CHANNEL_SERVER, "Actor script-variable usage before entity %u: child %u/%u, parent %u/%u.\n",
                       ent->s.number, scrVarPub.numScriptValues, SCR_MAX_SCRIPT_VALUES,
                       scrVarPub.numScriptObjects, SCR_MAX_SCRIPT_OBJECTS);
        }
        const uint16_t spawnerThread = Scr_ExecEntThread(ent, type->spawnerHandle, 0);
        if ((Dvar_GetInt("developer") != 0 && !DB_IsIW3CampaignSession()) || logActorStartup)
            Com_Printf(CON_CHANNEL_SERVER, "Actor spawner thread returned: entity %u thread %u.\n", ent->s.number, spawnerThread);
        Scr_FreeThread(spawnerThread);
        if ((Dvar_GetInt("developer") != 0 && !DB_IsIW3CampaignSession()) || logActorStartup)
            Com_Printf(CON_CHANNEL_SERVER, "Actor spawner script completed: entity %u.\n", ent->s.number);
        if (type->precacheHandle)
        {
            if ((Dvar_GetInt("developer") != 0 && !DB_IsIW3CampaignSession()) || logActorStartup)
                Com_Printf(CON_CHANNEL_SERVER, "Actor precache script begins: entity %u.\n", ent->s.number);
            const uint16_t precacheThread = Scr_ExecThread(type->precacheHandle, 0);
            Scr_FreeThread(precacheThread);
            type->precacheHandle = 0;
            if ((Dvar_GetInt("developer") != 0 && !DB_IsIW3CampaignSession()) || logActorStartup)
                Com_Printf(CON_CHANNEL_SERVER, "Actor precache script completed: entity %u.\n", ent->s.number);
        }
    }

    // Direct actors need the species animation setup (which creates actor
    // script data such as self.a) before map scripts use them.
    if (DB_IsIW3CampaignSession())
    {
        if (Dvar_GetBool("iw3_campaignActorStartupDiagnostics"))
            Com_Printf(CON_CHANNEL_SERVER,
                "CoD4 campaign actor animation initialization deferred until the local player exists.\n");
    }
    else
    {
        if ((Dvar_GetInt("developer") != 0))
            Com_Printf(CON_CHANNEL_SERVER, "Actor animation initialization begins.\n");
        Actor_FinishSpawningAll();
        if ((Dvar_GetInt("developer") != 0))
            Com_Printf(CON_CHANNEL_SERVER, "Actor animation initialization completed.\n");
    }
}

void G_FinishIW3CampaignActorAnimationScripts()
{
    if (!DB_IsIW3CampaignSession())
        return;

    if (!G_Find(0, offsetof(gentity_s, classname), scr_const.player))
    {
        Com_Error(ERR_DROP, "CoD4 campaign actor animation initialization requires the local player entity.\n");
        return;
    }

    const bool actorStartupDiagnostics = Dvar_GetBool("iw3_campaignActorStartupDiagnostics");
    if (actorStartupDiagnostics)
        Com_Printf(CON_CHANNEL_SERVER, "CoD4 campaign actor animation initialization begins after player spawn.\n");
    Actor_FinishSpawningAll();
    Path_AutoDisconnectPaths();
    if (Dvar_GetBool("iw3_campaignActorStartupDiagnostics"))
    {
        unsigned liveActorCount = 0;
        Com_Printf(CON_CHANNEL_SERVER, "CoD4 campaign actor startup dump begins.\n");
        for (int entityNum = 0; entityNum < level.num_entities; ++entityNum)
        {
            const gentity_s *ent = &g_entities[entityNum];
            if (!ent->r.inuse || !ent->actor || ent->s.eType != ET_T4_ACTOR)
                continue;
            ++liveActorCount;
            const char *classname = ent->classname ? SL_ConvertToString(ent->classname) : "<none>";
            const char *targetname = ent->targetname ? SL_ConvertToString(ent->targetname) : "<none>";
            Com_Printf(CON_CHANNEL_SERVER,
                "CoD4 campaign startup actor ent=%d class='%s' target='%s' team=%d hp=%d origin=(%.1f %.1f %.1f).\n",
                entityNum, classname, targetname, ent->sentient ? ent->sentient->eTeam : TEAM_FREE,
                ent->health, ent->r.currentOrigin[0], ent->r.currentOrigin[1], ent->r.currentOrigin[2]);
        }
        Com_Printf(CON_CHANNEL_SERVER, "CoD4 campaign actor startup dump ends: live=%u.\n", liveActorCount);
        Com_FlushLogFile(true);
    }
    if (actorStartupDiagnostics)
        Com_Printf(CON_CHANNEL_SERVER, "CoD4 campaign actor animation initialization completed.\n");
}

void __cdecl GScr_LoadScripts()
{
    s_t5NativeTDMCallbacksLoaded = false;
    s_t4UnimplementedScriptSymbols.clear();
    s_t4IncludedScriptFunctions.clear();
    s_t4BotWarfareAdapterHandle = 0;
    s_t4BotWarfareEntryHandle = 0;
    s_t4BotWarfareEnabled = false;
    s_iw3CampaignBotWarfareEntryHandle = 0;
    s_iw3CampaignBotWarfareConnectedHandle = 0;
    s_iw3CampaignBotWarfareDisconnectedHandle = 0;
    s_iw3CampaignFloodAndSecureSpawnHandle = 0;
    s_iw3CampaignAddToWaveSpawnerHandle = 0;
    CampaignSpawnSetLifecycleHandles(0, 0);
    s_iw3MultiplayerBotWarfareAdapterHandle = 0;
    s_iw3BotWarfareMainHandle = 0;
    s_iw3BotWarfareInternalHandle = 0;
    s_iw3BotWarfareScriptHandle = 0;
    s_iw3BotWarfareUtilityHandle = 0;
    if (DB_IsT4CoopSession())
    {
        // WaW's maps/_load.gsc sets level.clientscripts from this cgame dvar
        // before starting its client-system bootstrap. KisakBlack registers it
        // with a default of true; this CoD4 client branch does not define it.
        Dvar_RegisterBool("cg_usingClientScripts", true, DVAR_NOFLAG,
                          "Whether the World at War client-script runtime is enabled");
        const dvar_s *botWarfare = Dvar_FindVar("kisak_t4_bot_warfare");
        s_t4BotWarfareEnabled = botWarfare && botWarfare->current.enabled;
    }
    Scr_BeginLoadScripts();
    const char *diagnosticProvider = DB_IsIW4CampaignSession() ? "IW4 campaign"
        : DB_IsT4CoopSession() ? "WaW/T4 campaign"
        : Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname")) ? "CoD4 campaign" : "MP";
    Scr_BeginCompileDiagnostics(Dvar_GetBool("jsg_campaign_script_diagnostics"), diagnosticProvider);
    g_scr_data.delete_ = GScr_LoadScriptAndLabel("codescripts/delete", "main", 1);
    g_scr_data.initstructs = GScr_LoadScriptAndLabel("codescripts/struct", "initstructs", 1);
    g_scr_data.createstruct = GScr_LoadScriptAndLabel("codescripts/struct", "createstruct", 1);
    if (G_T5NativeTDMActive() && !Dvar_GetBool("jsg_t5_native_scripts"))
    {
        // The retail script graph currently requires T5 remote-control state
        // that the shared VM cannot provide. Keep the TDM controller as the
        // lifecycle owner until the native script callbacks can run.
        g_scr_data.gametype = {};
        g_scr_data.levelscript = 0;
        Com_Printf(CON_CHANNEL_PARSERSCRIPT,
            "Native T5 TDM using JSG lifecycle; retail script compilation is experimental.\n");
    }
    else
    if (DB_IsIW4CampaignSession())
    {
        // IW4 campaign supplies its level entry point in maps/, like IW3
        // campaign. A competitive gametype has no role in this lifecycle.
        g_scr_data.gametype = {};
        s_t4ExtraCallbacks = {};
        s_actorTypeScripts.clear();
#if defined(KISAK_T4_ACTOR_RUNTIME)
        // Team Player's actor_* map entities point at campaign aitype modules.
        // Compile those modules before the map entry point so spawndrone and
        // the actor load pass can invoke their original main/precache/spawner
        // labels through the shared script VM.
        G_CollectActorEntityScripts(false);
        G_LoadActorEntityScripts();
        // MW2 campaign actors use the shared human actor state machine. Load
        // the same CoD SP human animation-script table before actor spawners
        // can finish their first authored actors.
        JSGActor_LoadAnimScripts(true, false, false);
#endif
        GScr_LoadLevelScript();
        // Compile the shared destructible entry point in the campaign's normal
        // script-loading pass. Its #include and far-call graph is cyclic with
        // other common helpers, so compiling it after Scr_EndLoadScripts would
        // incorrectly leave helpers such as getfx() unresolved.
        (void)GScr_LoadScriptAndLabel("common_scripts/_destructible", "init", 1);
    }
    else if (DB_IsT4CoopSession())
    {
        G_CollectActorEntityScripts(true);
#if defined(KISAK_T4_ACTOR_RUNTIME)
        // Discover actor types before loading their animation script tables.
        // Nacht has zombie actors only; load their WaW animation contract and
        // avoid compiling unrelated campaign-human and MP-dog scripts.
        bool loadHumanAnimScripts = false;
        bool loadZombieAnimScripts = false;
        bool loadDogAnimScripts = false;
        for (const auto &entry : s_actorTypeScripts)
        {
            std::string typeName = entry.name;
            std::transform(typeName.begin(), typeName.end(), typeName.begin(),
                [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            const bool zombieType = typeName.find("zombie") != std::string::npos;
            const bool dogType = typeName.find("dog") != std::string::npos
                || typeName.find("hound") != std::string::npos;
            if (zombieType && !dogType)
                loadZombieAnimScripts = true;
            else if (dogType)
                loadDogAnimScripts = true;
            else
                loadHumanAnimScripts = true;
        }
        JSGActor_LoadAnimScripts(loadHumanAnimScripts, loadZombieAnimScripts, loadDogAnimScripts);
#endif
        // WaW co-op supplies its own callbacks in the SP script namespace.
        // The map's main() starts the real Zombies logic; no IW3 gametype
        // script is loaded or run for this context.
        s_t4ExtraCallbacks = {};
        const char *callback = "maps/_callbacksetup";
        s_t4ExtraCallbacks.saveRestored = GScr_LoadScriptAndLabel(callback, "CodeCallback_SaveRestored", 1);
        g_scr_data.gametype.startupgametype = GScr_LoadScriptAndLabel(callback, "CodeCallback_StartGameType", 1);
        g_scr_data.gametype.playerconnect = GScr_LoadScriptAndLabel(callback, "CodeCallback_PlayerConnect", 1);
        g_scr_data.gametype.playerdisconnect = GScr_LoadScriptAndLabel(callback, "CodeCallback_PlayerDisconnect", 1);
        g_scr_data.gametype.playerdamage = GScr_LoadScriptAndLabel(callback, "CodeCallback_PlayerDamage", 1);
        g_scr_data.gametype.playerkilled = GScr_LoadScriptAndLabel(callback, "CodeCallback_PlayerKilled", 1);
        g_scr_data.gametype.playerlaststand = GScr_LoadScriptAndLabel(callback, "CodeCallback_PlayerLastStand", 1);
        s_t4ExtraCallbacks.playerRevive = GScr_LoadScriptAndLabel(callback, "CodeCallback_PlayerRevive", 1);
        s_t4ExtraCallbacks.disconnectedDuringLoad = GScr_LoadScriptAndLabel(callback, "CodeCallback_DisconnectedDuringLoad", 1);
        s_t4ExtraCallbacks.levelNotify = GScr_LoadScriptAndLabel(callback, "CodeCallback_LevelNotify", 1);
#if defined(KISAK_T4_ACTOR_RUNTIME)
        s_t4ExtraCallbacks.faceEventNotify = GScr_LoadScriptAndLabel(
            callback, "CodeCallback_FaceEventNotify", 0);
        // Retail WaW does not define this optional hook, while BO1 scripts can.
        // Keep the actor death callback path live when the loaded script offers it.
        s_t4ExtraCallbacks.actorKilled = GScr_LoadScriptAndLabel(callback, "CodeCallback_ActorKilled", 0);
#endif
        GScr_LoadLevelScript();
        G_LoadActorEntityScripts();
        if (s_t4BotWarfareEnabled)
        {
            s_t4BotWarfareAdapterHandle = GScr_LoadScriptAndLabel(
                "scripts/sp/bots_adapter_pt4", "init", 0);
            s_t4BotWarfareEntryHandle = GScr_LoadScriptAndLabel(
                "scripts/sp/bots", "init", 0);
            if (!s_t4BotWarfareAdapterHandle || !s_t4BotWarfareEntryHandle)
                Com_PrintWarning(CON_CHANNEL_PARSERSCRIPT,
                    "Optional T4SP Bot Warfare enabled, but its adapter or entry script was not found in the dedicated T4SP mod directory.\n");
            else
                Com_Printf(CON_CHANNEL_PARSERSCRIPT,
                    "Optional T4SP Bot Warfare scripts compiled from the dedicated T4SP mod directory.\n");
        }
    }
    else if (Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname")))
    {
        // CoD4 campaign co-op uses the retail SP map namespace and lifecycle.
        // Its player is initialized by ClientBegin, so no competitive mode or
        // team/class callbacks are compiled for this session.
        g_scr_data.gametype.main = 0;
        g_scr_data.gametype.startupgametype = 0;
        g_scr_data.gametype.playerconnect = 0;
        g_scr_data.gametype.playerdisconnect = 0;
        g_scr_data.gametype.playerdamage = 0;
        g_scr_data.gametype.playerkilled = 0;
        // Cooperative downing uses the campaign adapter only for its native
        // Last Stand presentation/loadout transition. Damage itself remains
        // native in G_DamageClient and does not use an MP damage callback.
        g_scr_data.gametype.playerlaststand = 0;
        s_t4ExtraCallbacks = {};
        Dvar_RegisterInt("iw3_campaign_bot_warfare_count", 0, 0, 3, DVAR_NOFLAG,
            "Number of IW3 Bot Warfare campaign players to maintain");
        Dvar_RegisterInt("iw3_campaign_bot_warfare_control_test", 0, 0, 1, DVAR_NOFLAG,
            "Run one controlled movement through upstream IW3 Bot Warfare interfaces");
        Dvar_RegisterBool("iw3_campaign_bot_warfare_debug", false, DVAR_NOFLAG,
            "Enable rate-limited campaign Bot Warfare target and firing diagnostics");
        Dvar_RegisterBool("iw3_campaign_bot_warfare_autonomy", true, DVAR_NOFLAG,
            "Enable upstream IW3 Bot Warfare autonomous controllers in campaign play");
        Dvar_RegisterBool("iw3_campaign_bot_snapshot_request", false, DVAR_NOFLAG,
            "Request one bounded read-only War Pig mission-state snapshot");
#if defined(KISAK_T4_ACTOR_RUNTIME)
        // The CoD4 SP actor path loads its human animscript table before map
        // actors spawn. Reuse those retail scripts here, including the
        // scripted-animation init/main labels needed by campaign actors.
        // CoD4 campaign maps include real dog actors (for example the dog
        // attack at the start of coup). Load the retail IW3 dog scripts along
        // with the human table; the actor runtime selects their script table
        // by species during Actor_FinishSpawningAll.
        JSGActor_LoadAnimScripts(true, false, true);
        G_CollectActorEntityScripts(false);
        G_LoadActorEntityScripts();
        Com_Printf(CON_CHANNEL_PARSERSCRIPT,
            "CoD4 campaign loaded %zu authored actor types and the retail human animation-script table.\n",
            s_actorTypeScripts.size());
#endif
        GScr_LoadLevelScript();
        s_iw3CampaignFloodAndSecureSpawnHandle = GScr_LoadScriptAndLabel(
            "maps/_spawner", "flood_and_secure_spawn", 0);
        s_iw3CampaignAddToWaveSpawnerHandle = GScr_LoadScriptAndLabel(
            "maps/_spawner", "addToWaveSpawner", 0);
        CampaignSpawnSetLifecycleHandles(s_iw3CampaignFloodAndSecureSpawnHandle,
            s_iw3CampaignAddToWaveSpawnerHandle);
        Com_Printf(CON_CHANNEL_PARSERSCRIPT,
            "CoD4 campaign descendant behavior handles: flood_and_secure_spawn=%d addToWaveSpawner=%d.\n",
            s_iw3CampaignFloodAndSecureSpawnHandle, s_iw3CampaignAddToWaveSpawnerHandle);
        s_iw3CampaignBotWarfareEntryHandle = GScr_LoadScriptAndLabel(
            "scripts/sp/iw3_campaign_bot_warfare", "init", 0);
        s_iw3CampaignBotWarfareConnectedHandle = GScr_LoadScriptAndLabel(
            "scripts/sp/iw3_campaign_bot_warfare", "client_connected", 0);
        s_iw3CampaignBotWarfareDisconnectedHandle = GScr_LoadScriptAndLabel(
            "scripts/sp/iw3_campaign_bot_warfare", "client_disconnected", 0);
        g_scr_data.gametype.playerlaststand = GScr_LoadScriptAndLabel(
            "scripts/sp/iw3_campaign_bot_warfare", "CodeCallback_PlayerLastStand", 0);
        s_iw3BotWarfareMainHandle = GScr_LoadScriptAndLabel(
            "maps/mp/bots/_bot", "campaign_init", 0);
        s_iw3BotWarfareInternalHandle = GScr_LoadScriptAndLabel(
            "maps/mp/bots/_bot_internal", "doBotMovement_loop", 0);
        s_iw3BotWarfareScriptHandle = GScr_LoadScriptAndLabel(
            "maps/mp/bots/_bot_script", "campaign_connected", 0);
        s_iw3BotWarfareUtilityHandle = GScr_LoadScriptAndLabel(
            "maps/mp/bots/_bot_utility", "BotBuiltinBotMovement", 0);
        if (!s_iw3CampaignBotWarfareEntryHandle || !s_iw3CampaignBotWarfareConnectedHandle
            || !s_iw3CampaignBotWarfareDisconnectedHandle || !s_iw3BotWarfareMainHandle || !s_iw3BotWarfareInternalHandle
            || !s_iw3BotWarfareScriptHandle || !s_iw3BotWarfareUtilityHandle
            || !g_scr_data.gametype.playerlaststand)
            Com_PrintWarning(CON_CHANNEL_PARSERSCRIPT,
                "IW3 campaign Bot Warfare upstream module package is incomplete; campaign bots are disabled.\n");
        else
            Com_Printf(CON_CHANNEL_PARSERSCRIPT,
                "Upstream IW3 Bot Warfare _bot, _bot_internal, _bot_script, and _bot_utility campaign entry points compiled.\n");
        IW3Campaign_LoadTurretAnimScripts();
        Com_Printf(CON_CHANNEL_PARSERSCRIPT,
            "CoD4 campaign co-op compiled retail campaign scripts without multiplayer gametype callbacks.\n");
    }
    else
    {
#if defined(KISAK_T4_ACTOR_RUNTIME)
        if (DB_HasGameplayCapability(MAP_CAPABILITY_HUMAN_ACTORS))
        {
            // IW3 MP maps can host the same server actor service as campaign
            // sessions. Compile the authentic CoD4 actor animscripts and any
            // aitype scripts named by this map before the MP gametype and map
            // scripts start using their entities.
            JSGActor_LoadAnimScripts(true, false, false);
            G_CollectActorEntityScripts(false);
            G_LoadActorEntityScripts();
            Com_Printf(CON_CHANNEL_PARSERSCRIPT,
                "IW3 multiplayer loaded %zu authored human actor types and the CoD4 human animation-script table.\n",
                s_actorTypeScripts.size());
        }
#endif
#if defined(KISAK_UNIFIED_T5_PROVIDER)
        if (!T5GameplaySession::Active())
#endif
            s_iw3MultiplayerBotWarfareAdapterHandle = GScr_LoadScriptAndLabel(
                "scripts/mp/iw3_multiplayer_bot_warfare", "jsg_mp_init", 0);
        if (!s_iw3MultiplayerBotWarfareAdapterHandle)
            Com_PrintWarning(CON_CHANNEL_PARSERSCRIPT,
                "IW3 multiplayer Bot Warfare native bridge script was not found; upstream bot behavior will have no native input or file access.\n");
        else
            Com_Printf(CON_CHANNEL_PARSERSCRIPT,
                "IW3 multiplayer Bot Warfare native bridge compiled for the shared MP runtime.\n");
        GScr_LoadGameTypeScript();
        GScr_LoadLevelScript();
    }
#if defined(KISAK_UNIFIED_T5_PROVIDER)
    if (T5GameplaySession::Active())
    {
        const auto &callbacks=g_scr_data.gametype;
        if (!g_scr_data.levelscript && (!G_T5NativeTDMActive() || GScr_T5NativeTDMCallbacksLoaded()))
            Com_Error(ERR_DROP,"T5 gameplay script profile has no compiled level entry");
        if (G_T5NativeTDMActive() && !GScr_T5NativeTDMCallbacksLoaded())
        {
            if (callbacks.main || callbacks.startupgametype || callbacks.playerconnect ||
                callbacks.playerdisconnect || callbacks.playerdamage || callbacks.playerkilled ||
                callbacks.playerlaststand)
                Com_Error(ERR_DROP,"Native T5 TDM unexpectedly retained IW3 gametype callbacks");
            Com_Printf(CON_CHANNEL_SERVER,
                "T5 TDM has no IW3 gametype callbacks; the JSG lifecycle controller owns this match.\n");
        }
        else
        {
            if (!callbacks.main || !callbacks.startupgametype || !callbacks.playerconnect ||
                !callbacks.playerdisconnect || !callbacks.playerdamage || !callbacks.playerkilled ||
                !callbacks.playerlaststand)
                Com_Error(ERR_DROP,"T5 compatibility script profile has incomplete compiled callbacks");
            Com_Printf(CON_CHANNEL_SERVER,
                "T5 compatibility script handles compiled: level=%d gametype=%d start=%d connect=%d disconnect=%d damage=%d killed=%d laststand=%d.\n",
                g_scr_data.levelscript,callbacks.main,callbacks.startupgametype,callbacks.playerconnect,
                callbacks.playerdisconnect,callbacks.playerdamage,callbacks.playerkilled,callbacks.playerlaststand);
        }
    }
#endif
    Scr_PostCompileScripts();
    GScr_PostLoadScripts();
    g_campaignCheckedSpawnerTestHandle = 0;
    g_campaignCancelSpawnerTestHandle = 0;
    if (DB_IsIW3CampaignSession())
    {
        g_campaignCheckedSpawnerTestHandle = Scr_GetFunctionHandle("maps/_spawner", "trigger_spawner_spawns_guys");
        g_campaignCancelSpawnerTestHandle = Scr_GetFunctionHandle("maps/_spawner", "jsg_cancel_spawn_test");
    }
    Scr_EndLoadScripts();
    if (Scr_CompileDiagnosticsActive())
    {
        Scr_PrintCompileDiagnostics();
        // The unresolved native placeholders exist only so this compile pass
        // can visit later callsites. Stop the map load before any script thread
        // can execute bytecode that contains them.
        Dvar_SetBool((dvar_s *)Dvar_FindVar("jsg_campaign_script_diagnostics"), false);
        Com_Error(ERR_DROP, "script compatibility diagnostics complete; no campaign bytecode was executed");
    }
}

void GScr_StartupT4BotWarfare()
{
    if (!DB_IsT4CoopSession() || !s_t4BotWarfareEnabled)
        return;
    if (!s_t4BotWarfareAdapterHandle || !s_t4BotWarfareEntryHandle)
        return;

    uint16_t thread = Scr_ExecThread(s_t4BotWarfareAdapterHandle, 0);
    Scr_FreeThread(thread);
    thread = Scr_ExecThread(s_t4BotWarfareEntryHandle, 0);
    Scr_FreeThread(thread);
    Com_Printf(CON_CHANNEL_SERVER,
        "Optional T4SP Bot Warfare adapter and entry point started for %s.\n",
        Dvar_GetString("mapname"));
}

void GScr_StartupIW3CampaignBotWarfare()
{
    if (!Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname")) || !s_iw3CampaignBotWarfareEntryHandle)
        return;

    const uint16_t thread = Scr_ExecThread(s_iw3CampaignBotWarfareEntryHandle, 0);
    Scr_FreeThread(thread);
    Com_Printf(CON_CHANNEL_SERVER,
        "IW3 campaign Bot Warfare initialized for %s; requested idle bot count is %d.\n",
        Dvar_GetString("mapname"), Dvar_GetInt("iw3_campaign_bot_warfare_count"));
}

void GScr_StartupIW3MultiplayerBotWarfare()
{
    if (!s_iw3MultiplayerBotWarfareAdapterHandle || DB_IsT4CoopSession()
        || Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname")))
        return;

    const uint16_t thread = Scr_ExecThread(s_iw3MultiplayerBotWarfareAdapterHandle, 0);
    Scr_FreeThread(thread);
    Com_Printf(CON_CHANNEL_SERVER,
        "IW3 multiplayer Bot Warfare native bridge started for %s before the gametype callback.\n",
        Dvar_GetString("mapname"));
}

void GScr_IW3CampaignBotWarfareClientSpawned(gentity_s *ent)
{
    if (!ent || !s_iw3CampaignBotWarfareConnectedHandle || !ent->client
        || !svs.clients[ent - g_entities].bIsTestClient)
        return;
    Scr_FreeThread(Scr_ExecEntThread(ent, s_iw3CampaignBotWarfareConnectedHandle, 0));
}

void GScr_IW3CampaignBotWarfareClientDisconnected(gentity_s *ent)
{
    if (!ent || !s_iw3CampaignBotWarfareDisconnectedHandle || !ent->client
        || !svs.clients[ent - g_entities].bIsTestClient)
        return;
    Scr_FreeThread(Scr_ExecEntThread(ent, s_iw3CampaignBotWarfareDisconnectedHandle, 0));
}

int32_t GScr_LoadLevelScript()
{
    int32_t result; // eax
    char filename[64]; // [esp+0h] [ebp-48h] BYREF
    const dvar_s *mapname; // [esp+44h] [ebp-4h]

    mapname = Dvar_RegisterString("mapname", (char *)"", DVAR_SERVERINFO | DVAR_ROM, "The current map name");
#if defined(KISAK_UNIFIED_T5_PROVIDER)
    if(const auto world=T5GameplaySession::Snapshot())
    {
        s_t5NativeFxMain=0;
        if(const char *mode=std::getenv("JSG_T5_NATIVE_FX"); mode && *mode)
        {
            const bool precache=!strcmp(mode,"precache");
            T5NativeScript::CompileScope native(precache);
            s_t5NativeFxMain=GScr_LoadScriptAndLabel("t5_native/maps/mp/mp_nuked_fx",precache?T5NativeScript::fxPrecacheEntry:"main",1);
            Com_Printf(CON_CHANNEL_SERVER,"T5 native Nuketown FX %s compiled handle=%d.\n",precache?"precache":"main",s_t5NativeFxMain);
        }
        T5GameplaySession::Descriptor profile;
        std::string error;
        if(!T5GameplaySession::Describe(world->Config().mapName,profile,error))
            Com_Error(ERR_DROP,"Invalid T5 gameplay script profile: %s",error.c_str());
        // The selected entry is required. Startup validation must establish
        // its compatibility with the native map before this path is enabled.
        if(!profile.levelScript || !*profile.levelScript)
            Com_Error(ERR_DROP,"T5 compatibility level script is unavailable");
        result=GScr_LoadScriptAndLabel(profile.levelScript,"main",1);
        g_scr_data.levelscript=result;
        return result;
    }
#endif
    const bool useCampaignNamespace = DB_IsT4CoopSession() || DB_IsIW4CampaignSession()
        || Com_IsIW3CampaignCoopMap(mapname->current.string);
    Com_sprintf(filename, 0x40u, useCampaignNamespace ? "maps/%s" : "maps/mp/%s", mapname->current.string);
    result = GScr_LoadScriptAndLabel(filename, "main", useCampaignNamespace ? 1 : 0);
    g_scr_data.levelscript = result;
    return result;
}

void GScr_PostLoadScripts()
{
    int32_t classnum; // [esp+0h] [ebp-4h]

    for (classnum = 0; classnum < CLASS_NUM_COUNT; ++classnum)
        Scr_SetClassMap(classnum);
    GScr_AddFieldsForEntity();
    if (DB_IsIW4CampaignSession())
    {
        Scr_AddClassField(CLASS_NUM_ENTITY, (char *)"code_classname", GAME_ENTITY_SCRIPT_FIELD_IW4_CODE_CLASSNAME);
        Scr_AddClassField(CLASS_NUM_ENTITY, (char *)"slideVelocity", GAME_ENTITY_SCRIPT_FIELD_IW4_SLIDE_VELOCITY);
        Scr_AddClassField(CLASS_NUM_ENTITY, (char *)"veh_speed", GAME_ENTITY_SCRIPT_FIELD_IW4_VEH_SPEED);
        Scr_AddClassField(CLASS_NUM_ENTITY, (char *)"velocity", GAME_ENTITY_SCRIPT_FIELD_IW4_VELOCITY);
    }
    GScr_AddFieldsForHudElems();
    GScr_AddFieldsForRadiant();
    if (DB_IsIW4CampaignSession()
        || Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname"))
        || DB_HasGameplayCapability(MAP_CAPABILITY_HUMAN_ACTORS))
        GScr_AddFieldsForVehicleNode();
    if (DB_IsT4CoopSession() || DB_HasGameplayCapability(MAP_CAPABILITY_HUMAN_ACTORS))
    {
        // WaW co-op scripts use player.playername for connect-time challenge
        // setup as well as campaign actors. It aliases the existing MP client
        // name field and is safe to expose for this T4 session.
        Scr_AddClassField(CLASS_NUM_ENTITY, (char *)"playername", 0xC000);
    }
    if (DB_HasGameplayCapability(MAP_CAPABILITY_HUMAN_ACTORS))
    {
        Scr_AddClassField(CLASS_NUM_ENTITY, (char *)"script_linkname", GAME_ENTITY_SCRIPT_FIELD_SCRIPT_LINKNAME);
        Scr_AddClassField(CLASS_NUM_ENTITY, (char *)"script_noteworthy", GAME_ENTITY_SCRIPT_FIELD_SCRIPT_NOTE_WORTHY);
    }
    // T4 Zombies registers its own gameplay capability rather than the human
    // actor capability, but its retail scripts also read pathnode.origin and
    // related fields from GetAllNodes(). Keep those fields available for both
    // T4 co-op and IW3 campaign actor scenarios.
    if (DB_IsT4CoopSession() || DB_HasGameplayCapability(MAP_CAPABILITY_HUMAN_ACTORS))
    {
        static char *pathNodeFieldNames[] = {
            (char *)"targetname", (char *)"target", (char *)"animscript", (char *)"script_linkname",
            (char *)"script_noteworthy", (char *)"origin", (char *)"angles", (char *)"radius",
            (char *)"minusedistsq", (char *)"spawnflags", (char *)"type"
        };
        for (uint32_t i = 0; i < ARRAY_COUNT(pathNodeFieldNames); ++i)
            Scr_AddClassField(CLASS_NUM_PATHNODE, pathNodeFieldNames[i], i);
    }
}

void __cdecl GScr_FreeScripts()
{
    for (int classnum = 0; classnum < CLASS_NUM_COUNT; ++classnum)
        Scr_RemoveClassMap(classnum);
}
void __cdecl ScrCmd_GetClanId(scr_entref_t entref)
{
    Scr_AddString("0");
}

void __cdecl ScrCmd_GetClanName(scr_entref_t entref)
{
    Scr_AddString((char *)"");
}

void GScr_CreatePrintChannel()
{
    const char *name; // [esp+0h] [ebp-4h]

    if (Scr_GetNumParam() != 1)
        Scr_Error("illegal call to createprintchannel()");

    name = Scr_GetString(0);

    if (!Con_OpenChannel((char*)name, 1))
        Scr_Error("Unable to create new channel.  Maximum number of channels exeeded.");
}

void GScr_printChannelSet()
{
    int32_t Type; // [esp+0h] [ebp-10h]
    int32_t oldChannel; // [esp+4h] [ebp-Ch]
    int32_t channel; // [esp+8h] [ebp-8h] BYREF
    const char *name; // [esp+Ch] [ebp-4h]

    channel = 24;
    if (Scr_GetNumParam() != 1)
    {
        Scr_Error("illegal call to setprintchannel()");
        return;
    }
    oldChannel = level.scriptPrintChannel;
    Type = Scr_GetType(0);
    if (Type == 2)
    {
        name = Scr_GetString(0);
        if (!Con_GetChannel(name, &channel))
        {
            Scr_ParamError(0, "Invalid Print Channel");
            return;
        }
    }
    else if (Type != 6 || (channel = Scr_GetInt(0), !Con_IsChannelOpen(channel)))
    {
        Scr_ParamError(0, "Invalid Print Channel");
        return;
    }
    if (Con_ScriptHasPermission(channel))
    {
        level.scriptPrintChannel = channel;
        Scr_AddInt(oldChannel);
    }
    else
    {
        Scr_ParamError(0, "Script does not have permission to print to this channel");
    }
}

void print()
{
    int32_t NumParam; // r28
    int32_t i; // r31
    const char *DebugString; // r3

    if (!g_NoScriptSpam->current.enabled)
    {
        NumParam = Scr_GetNumParam();
        for (i = 0; i < NumParam; ++i)
        {
            DebugString = Scr_GetDebugString(i);
            Com_Printf(level.scriptPrintChannel, "%s", DebugString);
        }
    }
}

void println()
{
    if (!g_NoScriptSpam->current.enabled)
    {
        print();
        Com_Printf(level.scriptPrintChannel, "\n");
    }
}

void __cdecl Scr_LocalizationError(uint32_t  iParm, const char *pszErrorMessage)
{
    Scr_ParamError(iParm, pszErrorMessage);
}

void __cdecl Scr_ConstructMessageString(
    int32_t firstParmIndex,
    int32_t lastParmIndex,
    const char *errorContext,
    char *string,
    uint32_t  stringLimit)
{
    size_t v10; // [esp+0h] [ebp-54h]
    size_t v11; // [esp+10h] [ebp-44h]
    size_t charIndex; // [esp+34h] [ebp-20h]
    size_t charIndexa; // [esp+34h] [ebp-20h]
    uint32_t  tokenLen; // [esp+38h] [ebp-1Ch]
    int32_t type; // [esp+40h] [ebp-14h]
    gentity_s *ent; // [esp+44h] [ebp-10h]
    const char *token; // [esp+4Ch] [ebp-8h]
    uint32_t  stringLen; // [esp+50h] [ebp-4h]

    stringLen = 0;
    while (firstParmIndex <= lastParmIndex)
    {
        type = Scr_GetType(firstParmIndex);
        if (type == 3)
        {
            token = Scr_GetIString(firstParmIndex);
            v10 = strlen(token);
            if (v10 >= (size_t)(stringLimit - stringLen) || v10 > 0x7FFFFFFF)
            {
                Scr_ParamError(firstParmIndex, va("%s is too long. Max length is %i\n", errorContext, stringLimit));
                return;
            }
            Scr_ValidateLocalizedStringRef(firstParmIndex, token, (int32_t)v10);
            tokenLen = (uint32_t)v10;
            if (stringLen)
                string[stringLen++] = 20;
        }
        else if (type == 1 && Scr_GetPointerType(firstParmIndex) == 20)
        {
            ent = Scr_GetEntity(firstParmIndex);
            if (!ent->client)
                Scr_ParamError(firstParmIndex, "Entity is not a player");
            token = va("%s^7", ent->client->sess.cs.name);
            v11 = strlen(token);
            if (v11 >= (size_t)(stringLimit - stringLen))
            {
                Scr_ParamError(firstParmIndex, va("%s is too long. Max length is %i\n", errorContext, stringLimit));
                return;
            }
            tokenLen = (uint32_t)v11;
            if (v11)
                string[stringLen++] = 21;
        }
        else
        {
            token = Scr_GetString(firstParmIndex);
            v10 = strlen(token);
            for (charIndex = 0; charIndex < v10; ++charIndex)
            {
                if (token[charIndex] == 20 || token[charIndex] == 21 || token[charIndex] == 22)
                {
                    Scr_ParamError(firstParmIndex, va("bad escape character (%i) present in string", token[charIndex]));
                }
                if (isalpha(token[charIndex]))
                {
                    if (loc_warnings->current.enabled)
                    {
                        if (loc_warningsAsErrors->current.enabled)
                        {
                            Scr_LocalizationError(firstParmIndex, va("non-localized %s strings are not allowed to have letters in them: \"%s\"", errorContext, token));
                        }
                        else
                        {
                            Com_PrintWarning(
                                CON_CHANNEL_PLAYERWEAP,
                                "WARNING: Non-localized %s string is not allowed to have letters in it. Must be changed over to a localiz"
                                "ed string: \"%s\"\n",
                                errorContext,
                                token);
                        }
                    }
                    break;
                }
            }
            if (v10 >= (size_t)(stringLimit - stringLen))
            {
                Scr_ParamError(firstParmIndex, va("%s is too long. Max length is %i\n", errorContext, stringLimit));
                return;
            }
            tokenLen = (uint32_t)v10;
            if (v10)
                string[stringLen++] = 21;
        }
        for (charIndexa = 0; charIndexa < tokenLen; ++charIndexa)
        {
            if (token[charIndexa] == 20 || token[charIndexa] == 21 || token[charIndexa] == 22)
                string[stringLen] = 46;
            else
                string[stringLen] = token[charIndexa];
            ++stringLen;
        }
        ++firstParmIndex;
    }
    string[stringLen] = 0;
}

void __cdecl Scr_ValidateLocalizedStringRef(uint32_t  parmIndex, const char *token, int32_t tokenLen)
{
    int32_t charIter; // [esp+0h] [ebp-4h]

    iassert(token);
    iassert(tokenLen >= 0);

    if (tokenLen > 1)
    {
        for (charIter = 0; charIter < tokenLen; ++charIter)
        {
            if (!isalnum(token[charIter]) && token[charIter] != 95)
            {
                Scr_ParamError(parmIndex, va("Illegal localized string reference: %s must contain only alpha-numeric characters and underscores", token));
            }
        }
    }
}

void __cdecl Scr_MakeGameMessage(int32_t iClientNum, const char *pszCmd)
{
    uint32_t  NumParam; // eax
    const char *v3; // eax
    char string[1028]; // [esp+0h] [ebp-408h] BYREF

    NumParam = Scr_GetNumParam();
    Scr_ConstructMessageString(0, NumParam - 1, "Game Message", string, 0x400u);
    v3 = va("%s \"%s\"", pszCmd, string);
    SV_GameSendServerCommand(iClientNum, SV_CMD_CAN_IGNORE, v3);
}

void __cdecl Scr_VerifyWeaponIndex(int32_t weaponIndex, const char *weaponName)
{
    const char *v2; // eax

    if (!weaponName)
        MyAssertHandler(".\\game_mp\\g_scr_main_mp.cpp", 517, 0, "%s", "weaponName");
    if (!weaponIndex)
    {
        if (I_stricmp("none", weaponName))
            v2 = va(
                "Unknown weapon name \"%s\": script may need to call PreCacheItem(\"%s\") during level init.\n",
                weaponName,
                weaponName);
        else
            v2 = va("Weapon name \"%s\" is not valid.\n", weaponName);
        Scr_ParamError(0, v2);
    }
}

void iprintln()
{
    const char *v0; // eax

    v0 = va("%c", 102);
    Scr_MakeGameMessage(-1, v0);
}

void iprintlnbold()
{
    const char *v0; // eax

    v0 = va("%c", 103);
    Scr_MakeGameMessage(-1, v0);
}

void GScr_print3d()
{
    VariableUnion duration; // [esp+10h] [ebp-34h]
    float origin[3]; // [esp+14h] [ebp-30h] BYREF
    float rgb[3]; // [esp+20h] [ebp-24h] BYREF
    float scale; // [esp+2Ch] [ebp-18h]
    float color[4]; // [esp+30h] [ebp-14h] BYREF
    const char *text; // [esp+40h] [ebp-4h]

    duration.intValue = 1;
    scale = 1.0;
    color[0] = 1.0;
    color[1] = 1.0;
    color[2] = 1.0;
    color[3] = 1.0;
    switch (Scr_GetNumParam())
    {
    case 2u:
        goto $LN11_16;
    case 3u:
        goto $LN3_26;
    case 4u:
        goto $LN4_36;
    case 5u:
        goto $LN5_37;
    case 6u:
        duration.intValue = Scr_GetInt(5);
    $LN5_37:
        scale = Scr_GetFloat(4);
    $LN4_36:
        color[3] = Scr_GetFloat(3);
    $LN3_26:
        Scr_GetVector(2u, rgb);
        color[0] = rgb[0];
        color[1] = rgb[1];
        color[2] = rgb[2];
    $LN11_16:
        text = Scr_GetString(1);
        Scr_GetVector(0, origin);
        G_AddDebugString(origin, color, scale, text, duration.intValue);
        break;
    default:
        Scr_Error("illegal call to print3d()");
        break;
    }
}

void GScr_line()
{
    VariableUnion duration; // [esp+4h] [ebp-3Ch]
    float rgb[3]; // [esp+8h] [ebp-38h] BYREF
    float start[3]; // [esp+14h] [ebp-2Ch] BYREF
    float end[3]; // [esp+20h] [ebp-20h] BYREF
    float color[4]; // [esp+2Ch] [ebp-14h] BYREF
    int32_t depthTest; // [esp+3Ch] [ebp-4h]

    duration.intValue = 0;
    depthTest = 0;
    color[0] = 1.0;
    color[1] = 1.0;
    color[2] = 1.0;
    color[3] = 1.0;
    switch (Scr_GetNumParam())
    {
    case 2u:
        goto $LN11_17;
    case 3u:
        goto $LN3_27;
    case 4u:
        goto $LN4_37;
    case 5u:
        goto $LN5_38;
    case 6u:
        duration.intValue = Scr_GetInt(5);
    $LN5_38:
        depthTest = Scr_GetInt(4);
    $LN4_37:
        color[3] = Scr_GetFloat(3);
    $LN3_27:
        Scr_GetVector(2u, rgb);
        color[0] = rgb[0];
        color[1] = rgb[1];
        color[2] = rgb[2];
    $LN11_17:
        Scr_GetVector(1u, end);
        Scr_GetVector(0, start);
        break;
    default:
        Scr_Error("illegal call to line()");
        break;
    }
    CL_AddDebugLine(start, end, color, depthTest, duration.intValue, 1);
}

void assertCmd()
{
    if (!Scr_GetInt(0))
        Scr_Error("assert fail");
}

void assertexCmd()
{
    const char *String; // eax
    const char *v1; // eax

    if (!Scr_GetInt(0))
    {
        String = Scr_GetString(1);
        v1 = va("assert fail: %s", String);
        Scr_Error(v1);
    }
}

void assertmsgCmd()
{
    const char *String; // eax
    const char *v1; // eax

    String = Scr_GetString(0);
    v1 = va("assert fail: %s", String);
    Scr_Error(v1);
}

void GScr_IsDefined()
{
    int32_t type; // [esp+4h] [ebp-4h]
    int32_t typea; // [esp+4h] [ebp-4h]

    type = Scr_GetType(0);
    if (type == 1)
    {
        typea = Scr_GetPointerType(0);
        if (typea < 14)
            MyAssertHandler(".\\game_mp\\g_scr_main_mp.cpp", 656, 0, "%s", "type >= FIRST_OBJECT");
        if (typea >= 22 || typea == 19)
            Scr_AddInt(0);
        else
            Scr_AddInt(1);
    }
    else
    {
        if (type >= 14)
            MyAssertHandler(".\\game_mp\\g_scr_main_mp.cpp", 661, 0, "%s", "type < FIRST_OBJECT");
        Scr_AddInt(type != 0);
    }
}

void GScr_IsString()
{
    int32_t Type; // eax

    Type = Scr_GetType(0);
    Scr_AddInt(Type == 2);
}

void GScr_IsAlive()
{
    if (Scr_GetType(0) == 1 && Scr_GetPointerType(0) == 20 && Scr_GetEntity(0)->health > 0)
        Scr_AddInt(1);
    else
        Scr_AddInt(0);
}

void GScr_GetDvar()
{
    const char *dvarName; // [esp+0h] [ebp-8h]
    const char *dvarValue; // [esp+4h] [ebp-4h]

    dvarName = Scr_GetString(0);
    dvarValue = Dvar_GetVariantString(dvarName);
    Scr_AddString(dvarValue);
}

void GScr_GetDvarInt()
{
    const char *dvarName; // [esp+0h] [ebp-8h]
    const char *dvarValue; // [esp+4h] [ebp-4h]

    dvarName = Scr_GetString(0);
    // MW2 campaign scripts use GetDvarInt(name, defaultValue) in developer
    // blocks. The shared CoD4 native ABI only reads the name; preserve that
    // behavior for CoD4/T4 and honor the IW4 fallback only when the named
    // campaign dvar has not been registered.
    if (DB_IsIW4CampaignSession() && Scr_GetNumParam() > 1 && !Dvar_FindVar(dvarName))
    {
        Scr_AddInt(Scr_GetInt(1));
        return;
    }
    dvarValue = Dvar_GetVariantString(dvarName);

    Scr_AddInt(atoi(dvarValue));
}

void GScr_GetDvarFloat()
{
    const char *dvarName; // [esp+8h] [ebp-8h]
    const char *dvarValue; // [esp+Ch] [ebp-4h]

    dvarName = Scr_GetString(0);
    dvarValue = Dvar_GetVariantString(dvarName);

    Scr_AddFloat(atof(dvarValue));
}

static void GScr_SetDvarNamed(const char *dvarName)
{
    uint32_t  NumParam; // eax
    char v1; // al
    const char *v2; // eax
    bool v3; // [esp+0h] [ebp-840h]
    char string[1028]; // [esp+18h] [ebp-828h] BYREF
    char outString[1024]; // [esp+420h] [ebp-420h] BYREF
    int32_t type; // [esp+82Ch] [ebp-14h]
    int32_t i; // [esp+830h] [ebp-10h]
    const dvar_s *dvar; // [esp+834h] [ebp-Ch]
    const char *dvarValue; // [esp+838h] [ebp-8h]
    char *pCh; // [esp+83Ch] [ebp-4h]

    type = Scr_GetType(1);
    if (type == 3)
    {
        NumParam = Scr_GetNumParam();
        Scr_ConstructMessageString(1, NumParam - 1, "Dvar Value", string, 0x400u);
        dvarValue = string;
    }
    else
    {
        dvarValue = Scr_GetString(1);
    }
    pCh = outString;
    i = 0;
    while (i < 1023 && dvarValue[i])
    {
        v1 = I_CleanChar(dvarValue[i]);
        *pCh = v1;
        if (*pCh == 34)
            *pCh = 39;
        ++i;
        ++pCh;
    }
    *pCh = 0;
    if (Dvar_IsValidName(dvarName))
    {
        v3 = Scr_GetNumParam() >= 3 && Scr_GetInt(2);
        Dvar_SetFromStringByName(dvarName, (char *)dvarValue);
        if (v3)
        {
            dvar = Dvar_FindVar(dvarName);
            if (!dvar)
                MyAssertHandler(".\\game_mp\\g_scr_main_mp.cpp", 778, 0, "%s", "dvar");
            Dvar_AddFlags(dvar, 1024);
        }
    }
    else
    {
        v2 = va("Dvar %s has an invalid dvar name", dvarName);
        Scr_Error(v2);
    }
}

void GScr_SetDvar()
{
    GScr_SetDvarNamed(Scr_GetString(0));
}

void GScr_GetTime()
{
    Scr_AddInt(level.time);
}

void Scr_GetEntByNum()
{
    int32_t entnum; // [esp+4h] [ebp-4h]

    entnum = Scr_GetInt(0);
    if ((uint32_t )entnum < MAX_GENTITIES)
    {
        if (g_entities[entnum].r.inuse)
            Scr_AddEntity(&g_entities[entnum]);
    }
}

void Scr_GetWeaponModel()
{
    if (DB_IsIW4CampaignSession())
    {
        const char *weaponName = Scr_GetString(0);
        IW4OatWeaponGameplayData weaponData{};
        std::string error;
        if (DB_IW4OatGetWeaponGameplayData(weaponName, weaponData, error))
        {
            constexpr size_t iw4WorldModelCount = 16;
            int requestedModel = 0;
            if (Scr_GetNumParam() == 2)
            {
                const int argument = Scr_GetInt(1);
                if (argument >= 0 && static_cast<size_t>(argument) < iw4WorldModelCount
                    && static_cast<size_t>(argument) < weaponData.worldModelNames.size()
                    && !weaponData.worldModelNames[argument].empty())
                    requestedModel = argument;
            }

            const char *modelName = weaponData.worldModelNames.empty()
                ? "" : weaponData.worldModelNames[requestedModel].c_str();
            Scr_AddString(modelName);
            return;
        }

        if (weaponName && *weaponName && I_stricmp(weaponName, "none"))
            Com_Printf(CON_CHANNEL_PLAYERWEAP,
                "unknown weapon '%s' in getWeaponModel (%s)\n", weaponName, error.c_str());
        Scr_AddString("");
        return;
    }

    WeaponDef *WeaponDef; // eax
    uint32_t  weaponModel; // [esp+0h] [ebp-Ch]
    int32_t iWeaponIndex; // [esp+4h] [ebp-8h]
    const char *pszWeaponName; // [esp+8h] [ebp-4h]

    pszWeaponName = Scr_GetString(0);
    iWeaponIndex = G_GetWeaponIndexForName(pszWeaponName);
    weaponModel = 0;
    if (iWeaponIndex)
    {
        if (Scr_GetNumParam() == 2)
        {
            weaponModel = Scr_GetInt(1);
            if (weaponModel < 0x100)
            {
                if (!BG_GetWeaponDef(iWeaponIndex)->worldModel[weaponModel])
                    weaponModel = 0;
            }
            else
            {
                weaponModel = 0;
            }
        }
        WeaponDef = BG_GetWeaponDef(iWeaponIndex);
        Scr_AddString(XModelGetName(WeaponDef->worldModel[weaponModel]));
    }
    else
    {
        if (*pszWeaponName)
        {
            if (I_stricmp(pszWeaponName, "none"))
            {
                Com_Printf(CON_CHANNEL_PLAYERWEAP, va("unknown weapon '%s' in getWeaponModel\n", pszWeaponName));
            }
        }
        Scr_AddString((char *)"");
    }
}

static void GScr_WeaponIsGasWeapon()
{
    const char *weaponName = Scr_GetString(0);
    bool isGasWeapon = false;

    if (DB_IsT4CoopSession())
    {
        T4OatWeaponScriptMetadata metadata{};
        const T4OatWeaponScriptMetadataStatus status = DB_T4OatGetWeaponScriptMetadata(weaponName, metadata);
        isGasWeapon = status == T4OatWeaponScriptMetadataStatus::VALID
            && I_stricmp(metadata.weaponType.c_str(), "gas") == 0;
    }
    else
    {
        const unsigned int weaponIndex = G_GetWeaponIndexForName(weaponName);
        isGasWeapon = weaponIndex
            && I_stricmp(BG_GetWeaponTypeName(BG_GetWeaponDef(weaponIndex)->weapType), "gas") == 0;
    }

    Scr_AddBool(isGasWeapon);
}

void __cdecl GScr_GetAmmoCount(scr_entref_t entref)
{
    int32_t v1; // eax
    const char *weaponName; // [esp+0h] [ebp-Ch]
    int32_t weaponIndex; // [esp+4h] [ebp-8h]
    gentity_s *ent; // [esp+8h] [ebp-4h]

    ent = GetPlayerEntity(entref);

    iassert(ent);
    iassert(ent->client);

    weaponName = Scr_GetString(0);
    weaponIndex = G_GetWeaponIndexForName(weaponName);
    if (weaponIndex)
    {
        v1 = BG_WeaponAmmo(&ent->client->ps, weaponIndex);
        Scr_AddInt(v1);
    }
    else
    {
        Scr_AddInt(0);
    }
}

gentity_s *__cdecl GetPlayerEntity(scr_entref_t entref)
{
    const char *v2; // eax
    const char *v4; // [esp+20h] [ebp-8h]
    gentity_s *ent; // [esp+24h] [ebp-4h]

    ent = GetEntity(entref);
    iassert(ent);

    if (!ent->client)
    {
        if (ent->targetname)
            v4 = SL_ConvertToString(ent->targetname);
        else
            v4 = "<undefined>";
        v2 = va(
            "only valid on players; called on entity %i at %.0f %.0f %.0f classname %s targetname %s\n",
            entref.entnum,
            ent->r.currentOrigin[0],
            ent->r.currentOrigin[1],
            ent->r.currentOrigin[2],
            SL_ConvertToString(ent->classname),
            v4);
        Scr_Error(v2);
    }
    return ent;
}

gentity_s *__cdecl GetEntity(scr_entref_t entref)
{
    if (entref.classnum)
    {
        Scr_ObjectError("not an entity");
        return 0;
    }
    else
    {
        if (entref.entnum >= MAX_GENTITIES)
            MyAssertHandler(".\\game_mp\\g_scr_main_mp.cpp", 198, 0, "%s", "entref.entnum < MAX_GENTITIES");
        return &g_entities[entref.entnum];
    }
}

void GScr_AnimHasNotetrack()
{
    scr_anim_s anim = Scr_GetAnim(0, 0);
    uint16_t name = Scr_GetConstString(1);
    Scr_AddBool(XAnimNotetrackExists(Scr_GetAnims(anim.tree), anim.index, name));
}

void GScr_GetNotetrackTimes()
{
    scr_anim_s anim = Scr_GetAnim(0, 0);
    uint32_t name = Scr_GetConstString(1);
    Scr_MakeArray();
    XAnimAddNotetrackTimesToScriptArray(Scr_GetAnims(anim.tree), anim.index, name);
}

void GScr_GetBrushModelCenter()
{
    gentity_s *pEnt; // [esp+8h] [ebp-10h]
    float vCenter[3]; // [esp+Ch] [ebp-Ch] BYREF

    pEnt = Scr_GetEntity(0);
    Vec3Add(pEnt->r.absmin, pEnt->r.absmax, vCenter);
    Vec3Scale(vCenter, 0.5, vCenter);
    Scr_AddVector(vCenter);
}

void GScr_Spawn()
{
    float *currentOrigin; // [esp+0h] [ebp-1Ch]
    float origin[3]; // [esp+4h] [ebp-18h] BYREF
    int32_t iSpawnFlags; // [esp+10h] [ebp-Ch]
    unsigned short classname; // [esp+14h] [ebp-8h]
    gentity_s *ent; // [esp+18h] [ebp-4h]

    classname = Scr_GetConstString(0);
    Scr_GetVector(1u, origin);
    if (Scr_GetNumParam() <= 2)
        iSpawnFlags = 0;
    else
        iSpawnFlags = Scr_GetInt(2);
    ent = G_Spawn();
    Scr_SetString(&ent->classname, classname);
    currentOrigin = ent->r.currentOrigin;
    ent->r.currentOrigin[0] = origin[0];
    currentOrigin[1] = origin[1];
    currentOrigin[2] = origin[2];
    ent->spawnflags = iSpawnFlags;
    if (G_CallSpawnEntity(ent))
    {
        if (DB_IsT4CoopSession())
        {
            T4Coop_UpdateSpawnFrame();
            ++s_coopSpawnsThisFrame;
        }
        Scr_AddEntity(ent);
    }
    else
    {
        Scr_Error(va("unable to spawn \"%s\" entity", SL_ConvertToString(classname)));
    }
}

void GScr_SpawnPlane()
{
    float *currentOrigin; // [esp+0h] [ebp-28h]
    float origin[3]; // [esp+4h] [ebp-24h] BYREF
    int32_t iSpawnFlags; // [esp+10h] [ebp-18h]
    int32_t team; // [esp+14h] [ebp-14h]
    gentity_s *owner; // [esp+18h] [ebp-10h]
    uint16_t classname; // [esp+1Ch] [ebp-Ch]
    gentity_s *ent; // [esp+20h] [ebp-8h]
    int32_t ownerIndex; // [esp+24h] [ebp-4h]

    owner = Scr_GetEntity(0);
    if (!owner->client)
        Scr_ParamError(0, "Owner entity is not a player");
    classname = Scr_GetConstString(1);
    Scr_GetVector(2u, origin);
    if (Scr_GetNumParam() <= 3)
        iSpawnFlags = 0;
    else
        iSpawnFlags = Scr_GetInt(3);
    ent = G_Spawn();
    Scr_SetString(&ent->classname, classname);
    currentOrigin = ent->r.currentOrigin;
    ent->r.currentOrigin[0] = origin[0];
    currentOrigin[1] = origin[1];
    currentOrigin[2] = origin[2];
    ent->spawnflags = iSpawnFlags;
    team = owner->client->sess.cs.team;
    if ((uint32_t )team >= TEAM_NUM_TEAMS)
        MyAssertHandler(
            ".\\game_mp\\g_scr_main_mp.cpp",
            964,
            0,
            "team doesn't index (1 << 2)\n\t%i not in [0, %i)",
            team,
            TEAM_NUM_TEAMS);
    ownerIndex = owner->client - level.clients;
    if (G_CallSpawnEntity(ent))
    {
        Scr_AddEntity(ent);
        ent->s.eType = ET_PLANE;
        ent->s.lerp.u.vehicle.teamAndOwnerIndex = team | (4 * ownerIndex);
    }
    else
    {
        ent->s.eType = ET_PLANE;
        ent->s.lerp.u.vehicle.teamAndOwnerIndex = team | (4 * ownerIndex);
        Scr_Error(va("unable to spawn \"%s\" entity", SL_ConvertToString(classname)));
    }
}

void GScr_SpawnTurret()
{
    float *currentOrigin; // [esp+0h] [ebp-1Ch]
    float origin[3]; // [esp+4h] [ebp-18h] BYREF
    uint16_t classname; // [esp+10h] [ebp-Ch]
    gentity_s *ent; // [esp+14h] [ebp-8h]
    const char *weaponinfoname; // [esp+18h] [ebp-4h]

    classname = Scr_GetConstString(0);
    Scr_GetVector(1u, origin);
    weaponinfoname = Scr_GetString(2);
    ent = G_Spawn();
    Scr_SetString(&ent->classname, classname);
    currentOrigin = ent->r.currentOrigin;
    ent->r.currentOrigin[0] = origin[0];
    currentOrigin[1] = origin[1];
    currentOrigin[2] = origin[2];
    G_SpawnTurret(ent, weaponinfoname);
    Scr_AddEntity(ent);
}

void GScr_CanSpawnTurret()
{
    Scr_AddBool(G_CanSpawnTurret());
}

void GScr_SpawnHelicopter()
{
    float *currentAngles; // [esp+0h] [ebp-30h]
    float *currentOrigin; // [esp+4h] [ebp-2Ch]
    float origin[3]; // [esp+8h] [ebp-28h] BYREF
    gentity_s *owner; // [esp+14h] [ebp-1Ch]
    const char *vehicleInfoName; // [esp+18h] [ebp-18h]
    float angles[3]; // [esp+1Ch] [ebp-14h] BYREF
    gentity_s *ent; // [esp+28h] [ebp-8h]
    const char *modelname; // [esp+2Ch] [ebp-4h]

    owner = Scr_GetEntity(0);
    if (!owner->client)
        Scr_ParamError(0, "Owner entity is not a player");
    Scr_GetVector(1u, origin);
    Scr_GetVector(2u, angles);
    vehicleInfoName = Scr_GetString(3);
    modelname = Scr_GetString(4);
    ent = G_Spawn();
    Scr_SetString(&ent->classname, scr_const.script_vehicle);
    currentOrigin = ent->r.currentOrigin;
    ent->r.currentOrigin[0] = origin[0];
    currentOrigin[1] = origin[1];
    currentOrigin[2] = origin[2];
    currentAngles = ent->r.currentAngles;
    ent->r.currentAngles[0] = angles[0];
    currentAngles[1] = angles[1];
    currentAngles[2] = angles[2];
    G_SpawnHelicopter(ent, owner, vehicleInfoName, (char *)modelname);
    Scr_AddEntity(ent);
}

uint32_t  GScr_PrecacheTurret()
{
    const char *turretInfo; // [esp+0h] [ebp-4h]

    if (!level.initializing)
        Scr_Error("precacheTurret must be called before any wait statements in the level script\n");

    turretInfo = Scr_GetString(0);
    return G_GetWeaponIndexForName(turretInfo);
}

void __cdecl ScrCmd_SetMoveSpeedScale(scr_entref_t entref)
{
    gentity_s *ent; // [esp+0h] [ebp-4h]

    ent = GetPlayerEntity(entref);
    if (!ent)
        MyAssertHandler(".\\game_mp\\g_scr_main_mp.cpp", 1086, 0, "%s", "ent");
    if (!ent->client)
        MyAssertHandler(".\\game_mp\\g_scr_main_mp.cpp", 1087, 0, "%s", "ent->client");
    ent->client->sess.moveSpeedScaleMultiplier = Scr_GetFloat(0);
}

void __cdecl ScrCmd_attach(scr_entref_t entref)
{
    uint32_t  v5; // [esp+0h] [ebp-18h]
    uint32_t  v6; // [esp+4h] [ebp-14h]
    const char *modelName; // [esp+Ch] [ebp-Ch]
    gentity_s *ent; // [esp+10h] [ebp-8h]

    ent = GetEntity(entref);
    modelName = Scr_GetString(0);

    if (Scr_GetNumParam() < 2)
        v6 = scr_const._;
    else
        v6 = Scr_GetConstLowercaseString(1);

    if (Scr_GetNumParam() < 3)
        v5 = 0;
    else
        v5 = Scr_GetInt(2);

    if (G_EntDetach(ent, modelName, v6))
    {
        Scr_Error(va("model '%s' already attached to tag '%s'", modelName, SL_ConvertToString(v6)));
    }
    if (!G_EntAttach(ent, (char*)modelName, v6, v5))
    {
        Scr_Error(va("failed to attach model '%s' to tag '%s'", modelName, SL_ConvertToString(v6)));
    }
}

void __cdecl ScrCmd_detach(scr_entref_t entref)
{
    uint32_t  v6; // [esp+0h] [ebp-14h]
    const char *modelName; // [esp+8h] [ebp-Ch]
    gentity_s *ent; // [esp+Ch] [ebp-8h]
    int32_t i; // [esp+10h] [ebp-4h]

    ent = GetEntity(entref);
    modelName = Scr_GetString(0);
    if (Scr_GetNumParam() < 2)
        v6 = scr_const._;
    else
        v6 = Scr_GetConstLowercaseString(1);
    if (!G_EntDetach(ent, modelName, v6))
    {
        Com_Printf(CON_CHANNEL_PARSERSCRIPT, "Current attachments:\n");
        for (i = 0; i < (Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname"))
            ? ARRAY_COUNT(ent->attachModelNames) : 19); ++i)
        {
            if (ent->attachModelNames[i])
            {
                if (ent->attachTagNames[i])
                {
                    Com_Printf(CON_CHANNEL_PARSERSCRIPT, "model: '%s', tag: '%s'\n", SL_ConvertToString(G_ModelName(ent->attachModelNames[i])), SL_ConvertToString(ent->attachTagNames[i]));
                }
            }
        }
        Scr_Error(va("failed to detach model '%s' from tag '%s'", modelName, SL_ConvertToString(v6)));
    }
}

void __cdecl ScrCmd_detachAll(scr_entref_t entref)
{
    gentity_s *ent; // [esp+0h] [ebp-4h]

    ent = GetEntity(entref);
    G_EntDetachAll(ent);
}

void __cdecl ScrCmd_GetAttachSize(scr_entref_t entref)
{
    gentity_s *ent; // [esp+0h] [ebp-8h]
    int32_t i; // [esp+4h] [ebp-4h]

    ent = GetEntity(entref);
    const int attachmentCapacity = Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname"))
        ? ARRAY_COUNT(ent->attachModelNames) : 19;
    for (i = 0; i < attachmentCapacity && ent->attachModelNames[i]; ++i)
        ;
    Scr_AddInt(i);
}

void __cdecl ScrCmd_GetAttachModelName(scr_entref_t entref)
{
    uint32_t  v1; // eax
    gentity_s *ent; // [esp+0h] [ebp-8h]
    int32_t i; // [esp+4h] [ebp-4h]

    ent = GetEntity(entref);
    i = Scr_GetInt(0);
    const int attachmentCapacity = Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname"))
        ? ARRAY_COUNT(ent->attachModelNames) : 19;
    if ((uint32_t)i >= attachmentCapacity || !ent->attachModelNames[i])
        Scr_ParamError(0, "bad index");
    v1 = G_ModelName(ent->attachModelNames[i]);
    Scr_AddConstString(v1);
}

void __cdecl ScrCmd_GetAttachTagName(scr_entref_t entref)
{
    gentity_s *ent; // [esp+0h] [ebp-8h]
    int32_t i; // [esp+4h] [ebp-4h]

    ent = GetEntity(entref);
    i = Scr_GetInt(0);
    const int attachmentCapacity = Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname"))
        ? ARRAY_COUNT(ent->attachModelNames) : 19;
    if ((uint32_t)i >= attachmentCapacity || !ent->attachModelNames[i])
        Scr_ParamError(0, "bad index");
    if (!ent->attachTagNames[i])
        MyAssertHandler(".\\game_mp\\g_scr_main_mp.cpp", 1196, 0, "%s", "ent->attachTagNames[i]");
    Scr_AddConstString(ent->attachTagNames[i]);
}

void __cdecl ScrCmd_GetAttachIgnoreCollision(scr_entref_t entref)
{
    gentity_s *ent; // [esp+0h] [ebp-8h]
    int32_t i; // [esp+4h] [ebp-4h]

    ent = GetEntity(entref);
    i = Scr_GetInt(0);
    const int attachmentCapacity = Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname"))
        ? ARRAY_COUNT(ent->attachModelNames) : 19;
    if ((uint32_t)i >= attachmentCapacity || !ent->attachModelNames[i])
        Scr_ParamError(0, "bad index");
    Scr_AddBool((ent->attachIgnoreCollision & (1 << i)) != 0);
}

void __cdecl G_EntityStateSetPartBits(gentity_s *ent, const uint32_t  *partBits)
{
    if (!ent)
        MyAssertHandler(".\\game_mp\\g_scr_main_mp.cpp", 1222, 0, "%s", "ent");
    ent->s.partBits[0] = *partBits;
    ent->s.partBits[1] = partBits[1];
    ent->s.partBits[2] = partBits[2];
    ent->s.partBits[3] = partBits[3];
}

void __cdecl G_EntityStateGetPartBits(const gentity_s *ent, uint32_t  *partBits)
{
    if (!ent)
        MyAssertHandler(".\\game_mp\\g_scr_main_mp.cpp", 1230, 0, "%s", "ent");
    *partBits = ent->s.partBits[0];
    partBits[1] = ent->s.partBits[1];
    partBits[2] = ent->s.partBits[2];
    partBits[3] = ent->s.partBits[3];
}

void __cdecl ScrCmd_hidepart(scr_entref_t entref)
{
    uint32_t  tagName; // [esp+0h] [ebp-24h]
    uint8_t boneIndex; // [esp+7h] [ebp-1Dh] BYREF
    DObj_s *obj; // [esp+8h] [ebp-1Ch]
    const char *modelName; // [esp+Ch] [ebp-18h]
    gentity_s *ent; // [esp+10h] [ebp-14h]
    uint32_t  partBits[DOBJ_MAX_PART_BITS];

    ent = GetEntity(entref);
    obj = Com_GetServerDObj(ent->s.number);
    if (!obj)
        Scr_Error("entity has no model");
    boneIndex = -2;
    tagName = Scr_GetConstLowercaseString(0);
    if (Scr_GetNumParam() == 1)
    {
        if (!DObjGetBoneIndex(obj, tagName, &boneIndex))
        {
            Scr_Error(va("cannot find part '%s' in entity model", SL_ConvertToString(tagName)));
        }
    }
    else
    {
        modelName = Scr_GetString(1);
        if (!DObjGetModelBoneIndex(obj, modelName, tagName, &boneIndex))
        {
            Scr_Error(va("cannot find part '%s' in entity model '%s'", SL_ConvertToString(tagName), modelName));
        }
    }
    DObjGetHidePartBitsWide(obj, partBits);
    partBits[(int)boneIndex >> 5] |= 0x80000000 >> (boneIndex & 0x1F);
    DObjSetHidePartBitsWide(obj, partBits);
    G_EntityStateSetPartBits(ent, partBits);
}

void __cdecl ScrCmd_showpart(scr_entref_t entref)
{
    uint32_t  tagName; // [esp+0h] [ebp-24h]
    uint8_t boneIndex; // [esp+7h] [ebp-1Dh] BYREF
    DObj_s *obj; // [esp+8h] [ebp-1Ch]
    const char *modelName; // [esp+Ch] [ebp-18h]
    gentity_s *ent; // [esp+10h] [ebp-14h]
    uint32_t  partBits[DOBJ_MAX_PART_BITS];

    ent = GetEntity(entref);
    obj = Com_GetServerDObj(ent->s.number);
    if (!obj)
        Scr_Error("entity has no model");
    boneIndex = -2;
    tagName = Scr_GetConstLowercaseString(0);
    if (Scr_GetNumParam() == 1)
    {
        if (!DObjGetBoneIndex(obj, tagName, &boneIndex))
        {
            Scr_Error(va("cannot find part '%s' in entity model", SL_ConvertToString(tagName)));
        }
    }
    else
    {
        modelName = Scr_GetString(1);
        if (!DObjGetModelBoneIndex(obj, modelName, tagName, &boneIndex))
        {
            Scr_Error(va("cannot find part '%s' in entity model '%s'", SL_ConvertToString(tagName), modelName));
        }
    }
    DObjGetHidePartBitsWide(obj, partBits);
    partBits[(int)boneIndex >> 5] &= ~(0x80000000 >> (boneIndex & 0x1F));
    DObjSetHidePartBitsWide(obj, partBits);
    G_EntityStateSetPartBits(ent, partBits);
}

void __cdecl ScrCmd_showallparts(scr_entref_t entref)
{
    DObj_s *obj; // [esp+0h] [ebp-18h]
    gentity_s *ent; // [esp+4h] [ebp-14h]
    uint32_t  partBits[DOBJ_MAX_PART_BITS];

    ent = GetEntity(entref);
    obj = Com_GetServerDObj(ent->s.number);
    if (!obj)
        Scr_Error("entity has no model");
    memset(partBits, 0, sizeof(partBits));
    DObjSetHidePartBitsWide(obj, partBits);
    G_EntityStateSetPartBits(ent, partBits);
}

void __cdecl ScrCmd_LinkTo(scr_entref_t entref)
{
    uint32_t  tagName; // [esp+0h] [ebp-28h]
    float originOffset[3]; // [esp+4h] [ebp-24h] BYREF
    float anglesOffset[3]; // [esp+10h] [ebp-18h] BYREF
    int32_t numParam; // [esp+1Ch] [ebp-Ch]
    gentity_s *parent; // [esp+20h] [ebp-8h]
    gentity_s *ent; // [esp+24h] [ebp-4h]

    ent = GetEntity(entref);
    if (Scr_GetType(0) != 1 || Scr_GetPointerType(0) != 20)
        Scr_ParamError(0, "not an entity");
    if ((ent->flags & 0x1000) == 0)
    {
        const char *classname = ent->classname ? SL_ConvertToString(ent->classname) : "";
        // CoD4 SP's sea-object setup links target entities that were authored
        // as script_struct. They are inert point entities (no client, physics,
        // or network entity type), so they can use the ordinary entity-link
        // transform and child bookkeeping without an MP script-side enable call.
        if (!Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname"))
            || strcmp(classname, "script_struct") != 0 || ent->client
            || ent->physicsObject || ent->s.eType != ET_GENERAL)
        {
            Scr_ObjectError(va("entity (classname: '%s') does not currently support linkTo", classname));
        }
        ent->flags |= FL_SUPPORTS_LINKTO;
    }
    parent = Scr_GetEntity(0);
    numParam = Scr_GetNumParam();
    tagName = 0;
    if (numParam >= 2)
    {
        tagName = Scr_GetConstLowercaseString(1);
        if (tagName == scr_const._)
            tagName = 0;
    }
    if (numParam > 2)
    {
        Scr_GetVector(2u, originOffset);
        Scr_GetVector(3u, anglesOffset);
        if (G_EntLinkToWithOffset(ent, parent, tagName, originOffset, anglesOffset))
            return;
    }
    else if (G_EntLinkTo(ent, parent, tagName))
    {
        return;
    }
    if (!SV_DObjExists(parent))
    {
        if (!parent->model)
            Scr_Error("failed to link entity since parent has no model");
        Scr_Error(va("failed to link entity since parent model '%s' is invalid", SL_ConvertToString(G_ModelName(parent->model))));
    }
    if (!parent->model)
        MyAssertHandler(".\\game_mp\\g_scr_main_mp.cpp", 1384, 0, "%s", "parent->model");
    if (tagName)
    {
        if (SV_DObjGetBoneIndex(parent, tagName) < 0)
        {
            SV_DObjDumpInfo(parent);
            Scr_Error(va("failed to link entity since tag '%s' does not exist in parent model '%s'", SL_ConvertToString(tagName), SL_ConvertToString(G_ModelName(parent->model))));
        }
    }
    Scr_Error("failed to link entity");
}

void __cdecl ScrCmd_Unlink(scr_entref_t entref)
{
    gentity_s *ent; // [esp+0h] [ebp-4h]

    ent = GetEntity(entref);
    G_EntUnlink(ent);
}

void __cdecl ScrCmd_EnableLinkTo(scr_entref_t entref)
{
    gentity_s *ent; // [esp+0h] [ebp-4h]

    ent = GetEntity(entref);
    if ((ent->flags & 0x1000) != 0)
        Scr_ObjectError("entity already has linkTo enabled");
    if (ent->s.eType || ent->physicsObject)
    {
        Scr_ObjectError(va("entity (classname: '%s') does not currently support enableLinkTo", SL_ConvertToString(ent->classname)));
    }

    iassert(!ent->client);

    ent->flags |= FL_SUPPORTS_LINKTO;
}

void __cdecl ScrCmd_GetOrigin(scr_entref_t entref)
{
    float origin[3]; // [esp+4h] [ebp-10h] BYREF
    gentity_s *ent; // [esp+10h] [ebp-4h]

    ent = GetEntity(entref);
    origin[0] = ent->r.currentOrigin[0];
    origin[1] = ent->r.currentOrigin[1];
    origin[2] = ent->r.currentOrigin[2];
    Scr_AddVector(origin);
}

void __cdecl ScrCmd_GetEye(scr_entref_t entref)
{
    gentity_s *ent; // [esp+4h] [ebp-10h]
    float eye[3]; // [esp+8h] [ebp-Ch] BYREF

    ent = GetEntity(entref);
    eye[0] = ent->r.currentOrigin[0];
    eye[1] = ent->r.currentOrigin[1];
    eye[2] = ent->r.currentOrigin[2] + 40.0;
    Scr_AddVector(eye);
}

void __cdecl T4Coop_GetEyeApprox(scr_entref_t entref)
{
    gentity_s *ent = GetEntity(entref);
    float eye[3] = {
        ent->r.currentOrigin[0],
        ent->r.currentOrigin[1],
        ent->r.currentOrigin[2] + 40.0f
    };
    Scr_AddVector(eye);
}

void __cdecl ScrCmd_UseBy(scr_entref_t entref)
{
    gentity_s *pOther; // [esp+0h] [ebp-Ch]
    void(__cdecl * use)(gentity_s *, gentity_s *, gentity_s *); // [esp+4h] [ebp-8h]
    gentity_s *pEnt; // [esp+8h] [ebp-4h]

    pEnt = GetEntity(entref);
    pOther = Scr_GetEntity(0);
    Scr_AddEntity(pOther);
    Scr_Notify(pEnt, scr_const.trigger, 1u);
    use = entityHandlers[pEnt->handler].use;
    if (use)
        use(pEnt, pOther, pOther);
}

void __cdecl ScrCmd_IsTouching(scr_entref_t entref)
{
    const gentity_s *pOther; // [esp+1Ch] [ebp-28h]
    float vMins[3]; // [esp+20h] [ebp-24h] BYREF
    gentity_s *pEnt; // [esp+2Ch] [ebp-18h]
    int32_t bTouching; // [esp+30h] [ebp-14h]
    gentity_s *pTemp; // [esp+34h] [ebp-10h]
    float vMaxs[3]; // [esp+38h] [ebp-Ch] BYREF

    bTouching = 0;
    pEnt = GetEntity(entref);
    if (pEnt->r.bmodel || (pEnt->r.svFlags & 0x60) != 0)
    {
        pTemp = pEnt;
        pEnt = Scr_GetEntity(0);
        if (pEnt->r.bmodel || (pEnt->r.svFlags & 0x60) != 0)
            Scr_Error("istouching cannot be called on 2 brush/cylinder entities");
        pOther = pTemp;
    }
    else
    {
        pOther = Scr_GetEntity(0);
    }
    iassert(pEnt);
    iassert(pEnt->r.maxs[0] >= pEnt->r.mins[0]);
    iassert(pEnt->r.maxs[1] >= pEnt->r.mins[1]);
    iassert(pEnt->r.maxs[2] >= pEnt->r.mins[2]);

    Vec3Add(pEnt->r.currentOrigin, pEnt->r.mins, vMins);
    Vec3Add(pEnt->r.currentOrigin, pEnt->r.maxs, vMaxs);
    ExpandBoundsToWidth(vMins, vMaxs);
    bTouching = SV_EntityContact(vMins, vMaxs, pOther);
    Scr_AddInt(bTouching);
}

void ScrCmd_SoundExists()
{
    const char *soundName = Scr_GetString(0);
    if (DB_IsT4CoopSession() && R_T4Preview_GetSoundAliasList(soundName))
    {
        Scr_AddBool(true);
        return;
    }
    Scr_AddBool(Com_TryFindSoundAlias(soundName) != nullptr);
}

static void ParsePlaySoundCmd(scr_entref_t entref, bool asMaster)
{
    gentity_s *ent = GetEntity(entref);
    const int numParams = Scr_GetNumParam();
    if (numParams < 1 || numParams > 3)
    {
        Scr_Error("Sound Error");
        return;
    }

    const char *soundName = Scr_GetString(0);
    snd_alias_list_t *soundAlias = DB_IsT4CoopSession()
        ? R_T4Preview_GetSoundAliasList(soundName)
        : nullptr;
    if (!soundAlias)
        soundAlias = Com_FindSoundAlias(soundName);
    if (!soundAlias)
    {
        Scr_ParamError(0, va("unknown sound alias '%s'", soundName));
        return;
    }
    const uint16_t soundIndex = static_cast<uint16_t>(G_SoundAliasIndex(const_cast<char *>(soundName)));
    const uint32_t notifyString = numParams >= 2 ? Scr_GetConstString(1) : 0;
    const int stoppable = numParams >= 3 ? Scr_GetInt(2) : 0;
    ent->r.svFlags &= ~1u;
    if (notifyString && (Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname")) || DB_IsT4CoopSession()))
    {
        // Original campaign dialogue uses short-lived script_origin emitters.
        // Keep their sound events in every client snapshot even when the
        // emitter is outside that client's PVS; playback still uses the
        // emitter's world origin and the alias's normal Miles attenuation.
        ent->r.svFlags |= 0x8u; // SVF_BROADCAST
    }
    if (Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname"))
        && Dvar_GetBool("iw3_campaignDialogueDiagnostics")
        && notifyString)
    {
        Com_Printf(CON_CHANNEL_SERVER,
            "IW3 dialogue server request: alias='%s' index=%u entity=%u type=%u notify='%s' stoppable=%d svFlags=%x linked=%d origin=(%.1f %.1f %.1f) subtitle='%s'.\n",
            soundName, soundIndex, ent->s.number, ent->s.eType,
            notifyString ? SL_ConvertToString(notifyString) : "<none>", stoppable, ent->r.svFlags, ent->r.linked,
            ent->r.currentOrigin[0], ent->r.currentOrigin[1], ent->r.currentOrigin[2],
            soundAlias->head && soundAlias->head->subtitle ? soundAlias->head->subtitle : "<none>");
        Com_FlushLogFile(true);
    }
    G_PlaySoundAliasWithNotify(ent, soundIndex, notifyString, stoppable, asMaster);
}

void __cdecl ScrCmd_PlaySound(scr_entref_t entref)
{
    ParsePlaySoundCmd(entref, false);
}

gentity_s *__cdecl StartScriptPlaySoundOnEnt(scr_entref_t entref)
{
    gentity_s *result; // eax
    const char *pszSoundName; // [esp+0h] [ebp-10h]
    uint16_t iSoundIndex;
    gentity_s *pEnt; // [esp+8h] [ebp-8h]

    pEnt = GetEntity(entref);
    pszSoundName = Scr_GetString(0);
    iSoundIndex = G_SoundAliasIndex((char*)pszSoundName);
    result = G_TempEntity(pEnt->r.currentOrigin, 3);
    result->r.svFlags |= 8u;
    result->s.eventParm = iSoundIndex;
    return result;
}

void __cdecl ScrCmd_PlaySoundToTeam(scr_entref_t entref)
{
    gentity_s *tempEnt; // [esp+0h] [ebp-18h]
    int32_t teamNum; // [esp+4h] [ebp-14h]
    uint16_t team; // [esp+8h] [ebp-10h]
    gentity_s *ignoreClientEnt; // [esp+Ch] [ebp-Ch]
    int32_t entIndex; // [esp+10h] [ebp-8h]
    gentity_s *clientEnt; // [esp+14h] [ebp-4h]

    tempEnt = StartScriptPlaySoundOnEnt(entref);
    team = Scr_GetConstString(1);
    if (team != scr_const.allies && team != scr_const.axis)
    {
        Scr_Error(va("Illegal team string '%s'. Must be allies, or axis.", SL_ConvertToString(team)));
    }
    if (team == scr_const.allies)
        teamNum = TEAM_ALLIES;
    else
        teamNum = TEAM_AXIS;
    if (Scr_GetNumParam() >= 3)
    {
        ignoreClientEnt = Scr_GetEntity(2);
        if (!ignoreClientEnt->client)
        {
            Scr_ObjectError(va("entity %i is not a player", ignoreClientEnt->s.number));
        }
    }
    else
    {
        ignoreClientEnt = 0;
    }
    tempEnt->r.clientMask[0] = -1;
    tempEnt->r.clientMask[1] = -1;
    clientEnt = g_entities;
    for (entIndex = 0; entIndex < g_maxclients->current.integer; ++entIndex)
    {
        if (clientEnt->r.inuse && clientEnt != ignoreClientEnt)
        {
            if (!clientEnt->client)
                MyAssertHandler(".\\game_mp\\g_scr_main_mp.cpp", 1597, 0, "%s", "clientEnt->client");
            if (clientEnt->client->sess.cs.team == teamNum)
                tempEnt->r.clientMask[clientEnt->s.number >> 5] &= ~(1 << (clientEnt->s.number & 0x1F));
        }
        ++clientEnt;
    }
}

void __cdecl ScrCmd_PlaySoundToPlayer(scr_entref_t entref)
{
    const char *v1; // eax
    gentity_s *tempEnt; // [esp+0h] [ebp-8h]
    gentity_s *clientEnt; // [esp+4h] [ebp-4h]

    tempEnt = StartScriptPlaySoundOnEnt(entref);
    clientEnt = Scr_GetEntity(1);
    if (!clientEnt->client)
    {
        v1 = va("entity %i is not a player", clientEnt->s.number);
        Scr_ObjectError(v1);
    }
    tempEnt->r.clientMask[0] = -1;
    tempEnt->r.clientMask[1] = -1;
    tempEnt->r.clientMask[clientEnt->s.number >> 5] &= ~(1 << (clientEnt->s.number & 0x1F));
}

void __cdecl ScrCmd_PlaySoundAsMaster(scr_entref_t entref)
{
    ParsePlaySoundCmd(entref, true);
}

void __cdecl ScrCmd_PlayLoopSound(scr_entref_t entref)
{
    const char *pszSoundName; // [esp+0h] [ebp-Ch]
    gentity_s *pEnt; // [esp+8h] [ebp-4h]

    pEnt = GetEntity(entref);
    pszSoundName = Scr_GetString(0);
    pEnt->r.broadcastTime = -1;
    pEnt->s.loopSound = G_SoundAliasIndex((char*)pszSoundName);
}

void __cdecl ScrCmd_StopLoopSound(scr_entref_t entref)
{
    gentity_s *Entity; // edx

    Entity = GetEntity(entref);
    Entity->r.broadcastTime = level.time + 300;
    Entity->s.loopSound = 0;
}

void __cdecl ScrCmd_Delete(scr_entref_t entref)
{
    gentity_s *pEnt; // [esp+0h] [ebp-4h]

    pEnt = GetEntity(entref);
    if (pEnt->client)
        Scr_Error("Cannot delete a client entity");
    if (level.currentEntityThink == pEnt->s.number)
        Scr_Error("Cannot delete entity during its think");
    Scr_Notify(pEnt, scr_const.death, 0);
    G_FreeEntity(pEnt);
}

void __cdecl Scr_ErrorOnDefaultAsset(XAssetType type, const char *assetName);

void __cdecl ScrCmd_SetModel(scr_entref_t entref)
{
    const char *modelName; // [esp+0h] [ebp-8h]
    gentity_s *pEnt; // [esp+4h] [ebp-4h]

    pEnt = GetEntity(entref);
    modelName = Scr_GetString(0);
    if (Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname")) && !level.initializing)
    {
        // SP map scripts can create a model entity after their first yield.
        // Preserve the normal asset validation and configstring registration,
        // while allowing this late model to receive the same server DObj as an
        // early precache. This supports scripted props such as the bridge chair.
        if (IsFastFileLoad())
            Scr_ErrorOnDefaultAsset(ASSET_TYPE_XMODEL, modelName);
        const int wasInitializing = level.initializing;
        level.initializing = 1;
        G_SetModel(pEnt, (char*)modelName);
        level.initializing = wasInitializing;
    }
    else
    {
        G_SetModel(pEnt, (char*)modelName);
    }
    G_DObjUpdate(pEnt);
    SV_LinkEntity(pEnt);
    if (!I_stricmp(Dvar_GetString("mapname"), "cargoship")
        && Dvar_GetBool("iw3_campaignIntroDiagnostics")
        && (!I_stricmp(modelName, "vehicle_blackhawk_hero_sas_night")
            || !I_stricmp(modelName, "fastrope_arms")
            || !I_stricmp(modelName, "vehicle_ch46e_opened_door_interior")))
    {
        const uint32_t modelString = pEnt->model ? G_ModelName(pEnt->model) : 0;
        Com_Printf(CON_CHANNEL_SERVER,
            "Crew Expendable aircraft model assigned: entity %u eType %d modelIndex %u stateModel %u model '%s' origin [%.1f %.1f %.1f] linked %d DObj %s.\n",
            pEnt->s.number, pEnt->s.eType, pEnt->model, pEnt->s.index.xmodel,
            modelString ? SL_ConvertToString(modelString) : "<none>",
            pEnt->r.currentOrigin[0], pEnt->r.currentOrigin[1], pEnt->r.currentOrigin[2],
            pEnt->r.linked, Com_GetServerDObj(pEnt->s.number) ? "present" : "missing");
    }
}

void __cdecl ScrCmd_GetNormalHealth(scr_entref_t entref)
{
    gentity_s *pEnt; // [esp+8h] [ebp-4h]

    pEnt = GetEntity(entref);
    if (pEnt->client)
    {
        if (pEnt->health)
        {
            Scr_AddFloat((double)pEnt->health / (double)pEnt->client->sess.maxHealth);
        }
        else
        {
            Scr_AddFloat(0.0f);
        }
    }
    else
    {
        Scr_AddFloat((float)pEnt->health);
    }
}

void __cdecl ScrCmd_SetNormalHealth(scr_entref_t entref)
{
    int32_t newHealth; // [esp+10h] [ebp-Ch]
    float normalHealth; // [esp+14h] [ebp-8h]
    gentity_s *ent; // [esp+18h] [ebp-4h]

    ent = GetEntity(entref);
    normalHealth = Scr_GetFloat(0);
    if (normalHealth > 1.0)
        normalHealth = 1.0;
    if (ent->client)
    {
        newHealth = SnapFloatToInt((float)ent->client->sess.maxHealth * normalHealth);        
        SV_GameSendServerCommand(ent - g_entities, SV_CMD_CAN_IGNORE, va("%c \"%i\"", 74, 0));
    }
    else if (ent->maxHealth)
    {
        newHealth = (int)((double)ent->maxHealth * normalHealth);
    }
    else
    {
        newHealth = (int)normalHealth;
    }
    if (newHealth > 0)
    {
        ent->health = newHealth;
        // The IW3 SP helper runs as a server script in the MP campaign host.
        // Keep replicated/player-state health in sync with the entity health;
        // otherwise native movement and snapshots keep reporting the old
        // value after setnormalhealth() regeneration or campaign healing.
        if (ent->client && Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname")))
            ent->client->ps.stats[STAT_HEALTH] = newHealth;
    }
    else
        Com_PrintError(CON_CHANNEL_PARSERSCRIPT, "ERROR: Cannot setnormalhealth to 0 or below.\n");
}

void __cdecl ScrCmd_Show(scr_entref_t entref)
{
    gentity_s *Entity; // eax

    Entity = GetEntity(entref);
    Entity->s.lerp.eFlags &= ~0x20u;
    Entity->r.clientMask[0] = 0;
    Entity->r.clientMask[1] = 0;
}

void __cdecl ScrCmd_Hide(scr_entref_t entref)
{
    gentity_s *Entity; // eax

    Entity = GetEntity(entref);
    Entity->s.lerp.eFlags |= 0x20u;
    Entity->r.clientMask[0] = -1;
    Entity->r.clientMask[1] = -1;
}

void __cdecl ScrCmd_LaserOn(scr_entref_t entref)
{
    gentity_s *ent; // [esp+0h] [ebp-4h]

    ent = GetEntity(entref);
    ent->s.lerp.eFlags |= 0x4000u;
}

void __cdecl ScrCmd_LaserOff(scr_entref_t entref)
{
    gentity_s *ent; // [esp+0h] [ebp-4h]

    ent = GetEntity(entref);
    ent->s.lerp.eFlags &= ~0x4000u;
}

void __cdecl ScrCmd_ShowToPlayer(scr_entref_t entref)
{
    gentity_s *pEnt; // [esp+0h] [ebp-8h]
    gentity_s *clientEnt; // [esp+4h] [ebp-4h]

    pEnt = GetEntity(entref);
    clientEnt = Scr_GetEntity(0);
    if (clientEnt->s.number < 64)
    {
        pEnt->s.lerp.eFlags &= ~0x20u;
        pEnt->r.clientMask[clientEnt->s.number >> 5] &= ~(1 << (clientEnt->s.number & 0x1F));
    }
    else
    {
        Scr_Error("showToClient error: param must be a client entity\n");
    }
}

void __cdecl ScrCmd_SetContents(scr_entref_t entref)
{
    int32_t contents; // [esp+0h] [ebp-8h]
    gentity_s *ent; // [esp+4h] [ebp-4h]

    ent = GetEntity(entref);
    contents = Scr_GetInt(0);
    Scr_AddInt(ent->r.contents);
    ent->r.contents = contents;
    SV_LinkEntity(ent);
}

void __cdecl ScrCmd_GetStance(scr_entref_t entref)
{
    gentity_s *ent; // [esp+0h] [ebp-4h]

    ent = GetEntity(entref);
    if (ent->client)
    {
        if ((ent->client->ps.pm_flags & PMF_PRONE) != 0)
        {
            Scr_AddConstString(scr_const.prone);
        }
        else if ((ent->client->ps.pm_flags & PMF_DUCKED) != 0)
        {
            Scr_AddConstString(scr_const.crouch);
        }
        else
        {
            Scr_AddConstString(scr_const.stand);
        }
    }
    else
    {
        Scr_Error("GetStance is only defined for players.");
    }
}

void __cdecl Scr_SetStableMissile(scr_entref_t entref)
{
    gentityFlags_t  v1; // eax
    int32_t stableMissile; // [esp+0h] [ebp-8h]
    gentity_s *ent; // [esp+4h] [ebp-4h]

    ent = GetEntity(entref);
    stableMissile = Scr_GetInt(0);
    if (ent->s.eType != ET_PLAYER)
        Scr_Error("Type should be a player");
    if (stableMissile)
        v1 = ent->flags | FL_STABLE_MISSILES;
    else
        v1 = ent->flags & ~(FL_STABLE_MISSILES);
    ent->flags = v1;
}

void __cdecl GScr_SetCursorHint(scr_entref_t entref)
{
    const char *pszHint; // [esp+0h] [ebp-Ch]
    gentity_s *pEnt; // [esp+4h] [ebp-8h]
    int32_t i; // [esp+8h] [ebp-4h]
    int32_t ia; // [esp+8h] [ebp-4h]

    pEnt = GetEntity(entref);
    
    iassert(pEnt->s.eType != ET_MISSILE);

    pszHint = Scr_GetString(0);
    if ((pEnt->classname == scr_const.trigger_use || pEnt->classname == scr_const.trigger_use_touch)
        && !I_stricmp(pszHint, "HINT_INHERIT"))
    {
        pEnt->s.un2.hintString = -1;
    }
    else
    {
        for (i = 1; i < 5; ++i)
        {
            if (!I_stricmp(pszHint, hintStrings[i]))
            {
                pEnt->s.un2.hintString = i;
                return;
            }
        }
        Com_Printf(CON_CHANNEL_PARSERSCRIPT, "List of valid hint type strings\n");
        if (pEnt->classname == scr_const.trigger_use || pEnt->classname == scr_const.trigger_use_touch)
            Com_Printf(CON_CHANNEL_PARSERSCRIPT, "HINT_INHERIT (for trigger_use or trigger_use_touch entities only)\n");
        for (ia = 1; ia < 5; ++ia)
            Com_Printf(CON_CHANNEL_PARSERSCRIPT, "%s\n", hintStrings[ia]);
        Scr_Error(va("%s is not a valid hint type. See above for list of valid hint types\n", pszHint));
    }
}

int32_t __cdecl G_GetHintStringIndex(int32_t *piIndex, char *pszString)
{
    char szConfigString[1024]; // [esp+14h] [ebp-408h] BYREF
    int32_t i; // [esp+418h] [ebp-4h]

    for (i = 0; i < CS_USE_TRIG_STRINGS_COUNT; ++i)
    {
        SV_GetConfigstring(i + CS_USE_TRIG_STRINGS, szConfigString, 1024);
        if (!szConfigString[0])
        {
            SV_SetConfigstring(i + CS_USE_TRIG_STRINGS, pszString);
            *piIndex = i;
            return 1;
        }
        if (!strcmp(pszString, szConfigString))
        {
            *piIndex = i;
            return 1;
        }
    }
    *piIndex = -1;
    return 0;
}

#if defined(KISAK_T4_ACTOR_RUNTIME)
bool IW3Campaign_CanActorUseTurret(actor_s *actor, gentity_s *turret)
{
    return IW3Campaign_ActorCanUseTurret(actor, turret);
}
#endif

namespace
{
    bool GScr_IsHintStringTarget(const gentity_s *ent)
    {
        if (ent->classname == scr_const.trigger_use || ent->classname == scr_const.trigger_use_touch)
            return true;
        if (ent->actor && IW3Campaign_ActorUsesHumanGameplay(ent->actor))
            return true;
        if (!DB_IsT4CoopSession())
            return false;
        if (ent->s.eType == ET_SCRIPTMOVER)
            return true;

        const char *className = SL_ConvertToString(ent->classname);
        return className && (!I_stricmp(className, "trigger_radius")
            || !I_stricmp(className, "trigger_radius_use"));
    }

    void GScr_SetHintStringWithFirstParameter(scr_entref_t entref, uint32_t firstStringParam)
    {
        const char *String;
        uint32_t NumParam;
        char szHint[1024];
        int32_t type;
        gentity_s *pEnt = GetEntity(entref);
        const bool isCampaignActor = pEnt->actor
            && IW3Campaign_ActorUsesHumanGameplay(pEnt->actor);
        int32_t i;

        if (!GScr_IsHintStringTarget(pEnt))
        {
            if (DB_IsT4CoopSession())
                Scr_Error("The setHintString command only works on use triggers, radius triggers, and script movers.\n");
            else
                Scr_Error("The setHintString command only works on trigger_use or trigger_use_touch entities.\n");
        }
        type = Scr_GetType(firstStringParam);
        if (type != 2 || (String = Scr_GetString(firstStringParam), I_stricmp(String, "")))
        {
            NumParam = Scr_GetNumParam();
            Scr_ConstructMessageString(firstStringParam, NumParam - 1, "Hint String", szHint, 0x400u);
            if (!G_GetHintStringIndex(&i, szHint))
                Scr_Error(va("Too many different hintstring values. Max allowed is %i different strings", 32));
            if (isCampaignActor)
                IW3Campaign_SetActorUseHintString(pEnt->actor, i);
            else
                pEnt->s.un1.scale = static_cast<uint8_t>(i);
        }
        else
        {
            if (isCampaignActor)
                IW3Campaign_SetActorUseHintString(pEnt->actor, -1);
            else
                pEnt->s.un1.scale = 255;
        }
    }
}

void __cdecl GScr_SetHintString(scr_entref_t entref)
{
    GScr_SetHintStringWithFirstParameter(entref, 0);
}

void T4Coop_SetHintString(scr_entref_t entref)
{
    const uint32_t numParams = Scr_GetNumParam();
    if (numParams < 1)
        Scr_Error("USAGE: <trigger> set_hint_string(<hint string>, ...)");

    // Retail WaW's set_hint_string(ent, default_ref) resolves the source
    // entity's script_hint through level.zombie_hints before assigning the
    // cursor hint. The MP-hosted runtime has no GSC wrapper for this helper,
    // so mirror that lookup here instead of exposing the internal key (for
    // example, "default_reward_barrier_piece") to the player.
    if (numParams > 1 && Scr_GetType(0) == 1 && Scr_GetPointerType(0) == 20)
    {
        gentity_s *hintSource = Scr_GetEntity(0);
        const uint32_t fallbackKey = Scr_GetConstString(1);
        uint32_t hintKey = fallbackKey;

        const uint32_t sourceId = Scr_GetEntityId(
            static_cast<uint32_t>(hintSource - g_entities), CLASS_NUM_ENTITY);
        const uint32_t scriptHintField = FindVariable(sourceId, SL_GetCanonicalString("script_hint"));
        if (scriptHintField && (GetValueType(scriptHintField) == VAR_STRING
            || GetValueType(scriptHintField) == VAR_ISTRING))
        {
            const uint32_t sourceHintKey = GetVariableValueAddress(scriptHintField)->u.stringValue;
            if (sourceHintKey)
                hintKey = sourceHintKey;
        }

        const uint32_t zombieHintsField = FindVariable(scrVarPub.levelId, SL_GetCanonicalString("zombie_hints"));
        if (zombieHintsField && GetValueType(zombieHintsField) == VAR_POINTER)
        {
            const uint32_t zombieHintsArray = GetVariableValueAddress(zombieHintsField)->u.pointerValue;
            const uint32_t hintEntry = zombieHintsArray ? FindVariable(zombieHintsArray, hintKey) : 0;
            if (hintEntry)
            {
                VariableValue localizedHint = Scr_EvalVariable(hintEntry);
                if (localizedHint.type == VAR_ISTRING || localizedHint.type == VAR_STRING)
                {
                    const char *hintText = SL_ConvertToString(localizedHint.u.stringValue);
                    std::string encodedHint;
                    encodedHint.reserve(std::strlen(hintText) + 1);
                    encodedHint.push_back(static_cast<char>(localizedHint.type == VAR_ISTRING ? 20 : 21));
                    encodedHint.append(hintText);
                    std::vector<char> encodedHintBuffer(encodedHint.begin(), encodedHint.end());
                    encodedHintBuffer.push_back('\0');

                    int32_t hintIndex = -1;
                    if (!G_GetHintStringIndex(&hintIndex, encodedHintBuffer.data()))
                    {
                        RemoveRefToValue(&localizedHint);
                        Scr_Error(va("Too many different hintstring values. Max allowed is %i different strings", 32));
                        return;
                    }

                    GetEntity(entref)->s.un1.scale = static_cast<uint8_t>(hintIndex);
                    RemoveRefToValue(&localizedHint);
                    return;
                }
                RemoveRefToValue(&localizedHint);
            }
        }
    }

    // Other callers may pass the hint directly as their first argument.
    // Preserve the original behavior as a fallback when no zombie hint map
    // entry was found.
    const uint32_t firstStringParam = numParams > 1 && (Scr_GetType(1) == VAR_STRING || Scr_GetType(1) == VAR_ISTRING) ? 1 : 0;
    GScr_SetHintStringWithFirstParameter(entref, firstStringParam);
}

void T4Coop_TransmitTargetname(scr_entref_t entref)
{
    gentity_s *ent = GetEntity(entref);
    if (!ent)
    {
        Scr_ObjectError("not an entity");
        return;
    }

    // WaW/BO1 SP clears SVF_NOCLIENT so the entity is present to clients, then
    // marks it for targetname exposure. Preserve that real server-side state
    // transition. The matching CSC targetname lookup consumer is still pending
    // with the wider WaW client-script integration.
    ent->r.svFlags &= ~1u;
    ent->r.svFlags |= SVF_T4_TRANSMIT_TARGETNAME;
}

void __cdecl GScr_UseTriggerRequireLookAt(scr_entref_t entref)
{
    gentity_s *ent; // [esp+0h] [ebp-4h]

    ent = GetEntity(entref);
    if (ent->classname != scr_const.trigger_use)
        Scr_Error("The UseTriggerRequireLookAt command only works on trigger_use entities.\n");
    ent->trigger.requireLookAt = 1;
}

void __cdecl GScr_GetEntityNumber(scr_entref_t entref)
{
    gentity_s *pEnt; // [esp+0h] [ebp-4h]

    pEnt = GetEntity(entref);
    Scr_AddInt(pEnt->s.number);
}

void __cdecl GScr_EnableGrenadeTouchDamage(scr_entref_t entref)
{
    gentity_s *ent; // [esp+0h] [ebp-4h]

    ent = GetEntity(entref);
    if (ent->classname != scr_const.trigger_damage)
        Scr_Error("Currently on supported on damage triggers");
    ent->flags |= FL_GRENADE_TOUCH_DAMAGE;
}

void __cdecl GScr_DisableGrenadeTouchDamage(scr_entref_t entref)
{
    gentity_s *ent; // [esp+0h] [ebp-4h]

    ent = GetEntity(entref);
    if (ent->classname != scr_const.trigger_damage)
        Scr_Error("Currently on supported on damage triggers");
    ent->flags &= ~(FL_GRENADE_TOUCH_DAMAGE);
}

void __cdecl GScr_MissileSetTarget(scr_entref_t entref)
{
    const char *v1; // eax
    gentity_s *Entity; // [esp+0h] [ebp-14h]
    gentity_s *missile; // [esp+Ch] [ebp-8h]

    missile = GetEntity(entref);
    if (Scr_GetType(0))
        Entity = Scr_GetEntity(0);
    else
        Entity = 0;
    if (missile->classname != scr_const.rocket)
    {
        v1 = va("Entity %i is not a rocket\n", missile->s.number);
        Scr_Error(v1);
    }
    missile->missileTargetEnt.setEnt(Entity);
    if (Scr_GetNumParam() <= 1)
    {
        missile->mover.pos2[1] = 0.0;
        missile->mover.pos2[2] = 0.0;
        missile->mover.pos3[0] = 0.0;
    }
    else
    {
        Scr_GetVector(1u, &missile->mover.pos2[1]);
    }
}

void __cdecl GScr_EnableAimAssist(scr_entref_t entref)
{
    gentity_s *ent; // [esp+0h] [ebp-4h]

    ent = GetEntity(entref);
    if (!ent->r.bmodel)
        Scr_Error("Currently only supported on entities with brush models");
    ent->s.lerp.eFlags |= 0x800u;
}

void __cdecl GScr_DisableAimAssist(scr_entref_t entref)
{
    gentity_s *ent; // [esp+0h] [ebp-4h]

    ent = GetEntity(entref);
    if (!ent->r.bmodel)
        Scr_Error("Currently only supported on entities with brush models");
    ent->s.lerp.eFlags &= ~0x800u;
}

static char s_t4ObjectiveText[MAX_OBJECTIVES][1024];
static float s_t4ObjectivePositions[MAX_OBJECTIVES][8][3];
static unsigned int s_t4ObjectivePositionMask[MAX_OBJECTIVES];
static bool s_iw3CampaignObjectiveRing[MAX_OBJECTIVES];
static void IW3Campaign_PublishObjectiveText(int clientNum);

static void IW4Campaign_SendWeaponHudIconOverrides(int clientNum)
{
    if (!DB_IsIW4CampaignSession() || clientNum < 0 || clientNum >= MAX_CLIENTS)
        return;
    for (int slot = 0; slot < 4; ++slot)
    {
        const char *material = s_iw4CampaignWeaponHudIconOverrides[clientNum][slot];
        SV_GameSendServerCommand(clientNum, SV_CMD_RELIABLE,
            va("iw4weaponhudiconoverride %d %s", slot, material[0] ? material : "none"));
    }
}

static void T4_SendObjectivePosition(int clientNum, unsigned int objective, unsigned int position)
{
    const float *origin = s_t4ObjectivePositions[objective][position];
    SV_GameSendServerCommand(clientNum, SV_CMD_RELIABLE, va("t4objectivepos %u %u %.9g %.9g %.9g",
        objective, position, origin[0], origin[1], origin[2]));
}

static void T4_ObjectiveAdditionalPosition()
{
    const unsigned int objective = Scr_GetInt(0);
    const unsigned int position = Scr_GetInt(1);
    if (objective >= MAX_OBJECTIVES || position >= 8)
    {
        Scr_ParamError(objective >= MAX_OBJECTIVES ? 0 : 1, "invalid objective or position index");
        return;
    }
    Scr_GetVector(2, s_t4ObjectivePositions[objective][position]);
    if (Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname")) || DB_IsIW4CampaignSession())
        for (float &component : s_t4ObjectivePositions[objective][position])
            component = static_cast<float>(static_cast<int>(component));
    s_t4ObjectivePositionMask[objective] |= 1u << position;
    T4_SendObjectivePosition(-1, objective, position);
}

static void T4_PublishObjectiveText(int clientNum = -1)
{
    const char *text = "";
    for (int i = 0; i < MAX_OBJECTIVES; ++i)
    {
        if (level.objectives[i].state == OBJST_CURRENT && s_t4ObjectiveText[i][0])
        {
            text = s_t4ObjectiveText[i];
            break;
        }
    }
    SV_GameSendServerCommand(clientNum, SV_CMD_RELIABLE, va("v cg_objectiveText \"%s\"", text));
}

// CoD4 campaign objective_add uses the SP signature
// objective_add(index, state, localizedText, position [, icon]). MP's native
// objective_add uses position as its third argument, so campaign scripts need
// this adapter to preserve the authored text and position ordering.
static void IW3Campaign_ObjectiveAdd()
{
    const unsigned int numParams = Scr_GetNumParam();
    if (numParams < 2)
    {
        Scr_Error("objective_add needs index, state, [localized text], [position], [icon]\n");
        return;
    }

    const int objectiveIndex = Scr_GetInt(0);
    if (objectiveIndex < 0 || objectiveIndex >= MAX_OBJECTIVES)
    {
        Scr_ParamError(0, va("index %i is an illegal objective index. Valid indexes are 0 to %i\n",
            objectiveIndex, MAX_OBJECTIVES - 1));
        return;
    }

    objectiveState_t state;
    if (!ObjectiveStateIndexFromString(&state, Scr_GetConstString(1)))
    {
        Scr_ParamError(1, "Illegal objective state. Valid states are empty, invisible, current, or active\n");
        return;
    }

    objective_t *objective = &level.objectives[objectiveIndex];
    ClearObjective_OnEntity(objective);
    objective->state = state;
    objective->entNum = ENTITYNUM_NONE;
    objective->teamNum = TEAM_FREE;

    if (numParams >= 3)
    {
        const char *text = Scr_GetType(2) == 3 ? Scr_GetIString(2) : Scr_GetString(2);
        I_strncpyz(s_iw3CampaignObjectiveText[objectiveIndex], text,
            sizeof(s_iw3CampaignObjectiveText[objectiveIndex]));
        if (numParams >= 4)
        {
            Scr_GetVector(3, objective->origin);
            objective->origin[0] = static_cast<float>(static_cast<int>(objective->origin[0]));
            objective->origin[1] = static_cast<float>(static_cast<int>(objective->origin[1]));
            objective->origin[2] = static_cast<float>(static_cast<int>(objective->origin[2]));
        }
        if (numParams >= 5)
            SetObjectiveIcon(objective, 4);
    }

    if (state == OBJST_CURRENT)
    {
        SV_GameSendServerCommand(-1, SV_CMD_RELIABLE,
            va("v cg_objectiveText \"%s\"", s_iw3CampaignObjectiveText[objectiveIndex]));
    }
}

void G_T4_SendCampaignObjectives(int clientNum)
{
    if (!DB_IsT4CoopSession() && !DB_IsIW4CampaignSession()
        && !Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname")))
        return;
    for (unsigned int objective = 0; objective < MAX_OBJECTIVES; ++objective)
    {
        if (!s_t4ObjectivePositionMask[objective])
            continue;
        std::string command = va("t4objectivepos %u", objective);
        for (unsigned int position = 0; position < 8; ++position)
        {
            if (s_t4ObjectivePositionMask[objective] & (1u << position))
            {
                const float *origin = s_t4ObjectivePositions[objective][position];
                command += va(" %u %.9g %.9g %.9g", position, origin[0], origin[1], origin[2]);
            }
        }
        SV_GameSendServerCommand(clientNum, SV_CMD_RELIABLE, command.c_str());
    }
    if (DB_IsT4CoopSession())
        T4_PublishObjectiveText(clientNum);
    else if (Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname")) || DB_IsIW4CampaignSession())
        IW3Campaign_PublishObjectiveText(clientNum);
    IW4Campaign_SendWeaponHudIconOverrides(clientNum);
}

static void T4_ObjectiveString()
{
    if (Scr_GetNumParam() < 2)
    {
        Scr_Error("objective_string requires an objective index and text");
        return;
    }
    const unsigned int index = Scr_GetInt(0);
    if (index >= MAX_OBJECTIVES)
    {
        Scr_ParamError(0, "invalid objective index");
        return;
    }
    char text[1024];
    Scr_ConstructMessageString(1, Scr_GetNumParam() - 1, "Objective String", text, sizeof(text));
    if (strpbrk(text, "\"\\;\r\n"))
    {
        Scr_ParamError(1, "invalid character in objective text");
        return;
    }
    I_strncpyz(s_t4ObjectiveText[index], text, sizeof(s_t4ObjectiveText[index]));
    if (level.objectives[index].state == OBJST_CURRENT)
        T4_PublishObjectiveText();
}

// Mirror the CoD4 SP message-string contract while storing it alongside the
// MP objective_t state. The MP client accepts cg_objectiveText; SP-only
// objective toast commands have no MP receiver and are therefore not emitted.
static void IW3Campaign_ObjectiveString(bool makeUpdateMessage)
{
    const unsigned int objectiveIndex = Scr_GetInt(0);
    if (objectiveIndex >= MAX_OBJECTIVES)
    {
        Scr_ParamError(0, va("index %i is an illegal objective index. Valid indexes are 0 to %i\n",
            objectiveIndex, MAX_OBJECTIVES - 1));
        return;
    }

    const unsigned int numParams = Scr_GetNumParam();
    if (numParams < 2)
    {
        Scr_Error("objective_string requires an objective index and text\n");
        return;
    }
    char text[1024]{};
    Scr_ConstructMessageString(1, numParams - 1, "Objective String", text, sizeof(text));
    const size_t textLength = strlen(text);
    if (textLength >= sizeof(text))
    {
        Scr_Error("Objective strings are too long (maximum 1023 characters)\n");
        return;
    }
    if (!Info_Validate(text) || strchr(text, '\\'))
    {
        Scr_Error(va("Illegal character in objective string: %s\n", text));
        return;
    }
    for (const unsigned char *cursor = reinterpret_cast<const unsigned char *>(text); *cursor; ++cursor)
    {
        if ((*cursor <= 0x1F && *cursor != 20 && *cursor != 21) || *cursor >= 0x7F)
        {
            Scr_Error(va("Illegal character (ASCII %u) in objective string: %s\n", *cursor, text));
            return;
        }
    }

    I_strncpyz(s_iw3CampaignObjectiveText[objectiveIndex], text,
        sizeof(s_iw3CampaignObjectiveText[objectiveIndex]));
    const objectiveState_t state = level.objectives[objectiveIndex].state;
    (void)makeUpdateMessage;
    if (state == OBJST_CURRENT)
        SV_GameSendServerCommand(-1, SV_CMD_RELIABLE, va("v cg_objectiveText \"%s\"", text));
}

static void IW3Campaign_ObjectiveStringWithMessage()
{
    IW3Campaign_ObjectiveString(true);
}

static void IW3Campaign_ObjectiveStringWithoutMessage()
{
    IW3Campaign_ObjectiveString(false);
}

static void IW4Campaign_ObjectiveSetPointerTextOverride()
{
    const unsigned int numParams = Scr_GetNumParam();
    if (numParams < 2)
    {
        Scr_Error("Objective_SetPointerTextOverride requires an objective and text.\n");
        return;
    }

    const int objectiveIndex = Scr_GetInt(0);
    if (objectiveIndex < 0 || objectiveIndex >= MAX_OBJECTIVES)
    {
        Scr_ParamError(0, va("index %i is an illegal objective index. Valid indexes are 0 to %i\n",
            objectiveIndex, MAX_OBJECTIVES - 1));
        return;
    }

    char text[64]{};
    Scr_ConstructMessageString(1, numParams - 1, "Objective Pointer Text Override", text, sizeof(text));
    if (!Info_Validate(text) || strchr(text, '\\'))
    {
        Scr_ParamError(1, "invalid character in objective pointer text");
        return;
    }
    for (const unsigned char *cursor = reinterpret_cast<const unsigned char *>(text); *cursor; ++cursor)
    {
        if ((*cursor <= 0x1F && *cursor != 20 && *cursor != 21) || *cursor >= 0x7F)
        {
            Scr_ParamError(1, "invalid character in objective pointer text");
            return;
        }
    }

    I_strncpyz(s_iw4CampaignObjectivePointerText[objectiveIndex], text,
        sizeof(s_iw4CampaignObjectivePointerText[objectiveIndex]));
}

static void IW3Campaign_PublishObjectiveText(int clientNum)
{
    for (int objectiveIndex = 0; objectiveIndex < MAX_OBJECTIVES; ++objectiveIndex)
    {
        if (level.objectives[objectiveIndex].state == OBJST_CURRENT)
        {
            SV_GameSendServerCommand(clientNum, SV_CMD_RELIABLE,
                va("v cg_objectiveText \"%s\"", s_iw3CampaignObjectiveText[objectiveIndex]));
            return;
        }
    }
    SV_GameSendServerCommand(clientNum, SV_CMD_RELIABLE, "v cg_objectiveText \"\"");
}

void G_CampaignCheckpoint_GetObjectiveUiState(campaign_checkpoint_objective_ui_t &state)
{
    std::memcpy(state.iw3Text, s_iw3CampaignObjectiveText, sizeof(s_iw3CampaignObjectiveText));
    std::memcpy(state.t4Text, s_t4ObjectiveText, sizeof(s_t4ObjectiveText));
    std::memcpy(state.t4Positions, s_t4ObjectivePositions, sizeof(s_t4ObjectivePositions));
    std::memcpy(state.positionMasks, s_t4ObjectivePositionMask, sizeof(s_t4ObjectivePositionMask));
    std::memcpy(state.iw3Rings, s_iw3CampaignObjectiveRing, sizeof(s_iw3CampaignObjectiveRing));
    std::memcpy(state.iw4PointerText, s_iw4CampaignObjectivePointerText,
        sizeof(s_iw4CampaignObjectivePointerText));
    std::memcpy(state.iw4WeaponIconOverrides, s_iw4CampaignWeaponHudIconOverrides,
        sizeof(s_iw4CampaignWeaponHudIconOverrides));
}

void G_CampaignCheckpoint_SetObjectiveUiState(const campaign_checkpoint_objective_ui_t &state)
{
    std::memcpy(s_iw3CampaignObjectiveText, state.iw3Text, sizeof(s_iw3CampaignObjectiveText));
    std::memcpy(s_t4ObjectiveText, state.t4Text, sizeof(s_t4ObjectiveText));
    std::memcpy(s_t4ObjectivePositions, state.t4Positions, sizeof(s_t4ObjectivePositions));
    std::memcpy(s_t4ObjectivePositionMask, state.positionMasks, sizeof(s_t4ObjectivePositionMask));
    std::memcpy(s_iw3CampaignObjectiveRing, state.iw3Rings, sizeof(s_iw3CampaignObjectiveRing));
    std::memcpy(s_iw4CampaignObjectivePointerText, state.iw4PointerText,
        sizeof(s_iw4CampaignObjectivePointerText));
    std::memcpy(s_iw4CampaignWeaponHudIconOverrides, state.iw4WeaponIconOverrides,
        sizeof(s_iw4CampaignWeaponHudIconOverrides));
    G_T4_SendCampaignObjectives(-1);
    if (DB_IsIW4CampaignSession())
        for (int clientNum = 0; clientNum < level.maxclients && clientNum < MAX_CLIENTS; ++clientNum)
            if (g_entities[clientNum].r.inuse && g_entities[clientNum].client)
                IW4Campaign_SendWeaponHudIconOverrides(clientNum);
}

bool G_CampaignCheckpoint_CaptureProviderRuntime(std::vector<uint8_t> &bytes, std::string &error)
{
    constexpr uint8_t magic[] = { 'J', 'S', 'G', 'R' };
    constexpr uint16_t version = 2;
    constexpr uint16_t pointerBits = sizeof(void *) * 8;
    std::vector<uint8_t> encoded(std::begin(magic), std::end(magic));
    auto writeU8 = [&](uint8_t value) { encoded.push_back(value); };
    auto writeU16 = [&](uint16_t value)
    {
        encoded.push_back(static_cast<uint8_t>(value));
        encoded.push_back(static_cast<uint8_t>(value >> 8));
    };
    auto writeU32 = [&](uint32_t value)
    {
        writeU16(static_cast<uint16_t>(value));
        writeU16(static_cast<uint16_t>(value >> 16));
    };
    auto writeText = [&](const std::string &value)
    {
        if (value.size() > 1023 || value.size() > UINT16_MAX)
            return false;
        writeU16(static_cast<uint16_t>(value.size()));
        encoded.insert(encoded.end(), value.begin(), value.end());
        return true;
    };
    auto writeI32 = [&](int32_t value) { writeU32(static_cast<uint32_t>(value)); };

    writeU16(version);
    writeU16(pointerBits);
    writeI32(s_coopMissionFailureTime);
    writeU32(s_coopActiveCollectibles);
    writeI32(s_iw3CampaignMissionFailureTime);
    writeI32(s_iw4CampaignMissionFailureTime);
    writeI32(s_iw3CampaignChangeLevelTime);
    writeU8(s_iw3CampaignLevelMainStarted ? 1 : 0);
    writeU8(s_iw4CampaignLevelMainStarted ? 1 : 0);
    if (!writeText(s_iw3CampaignPendingChangeLevelMap))
    {
        error = "pending campaign level-transition map is too long";
        return false;
    }

    std::vector<uint8_t> glassRuntime;
    if (DB_IsIW4CampaignSession() && !DB_IW4OatCaptureGlassRuntime(glassRuntime, error))
        return false;
    if (glassRuntime.size() > UINT32_MAX)
    {
        error = "MW2 glass runtime exceeds the campaign checkpoint section bound";
        return false;
    }
    writeU32(static_cast<uint32_t>(glassRuntime.size()));
    encoded.insert(encoded.end(), glassRuntime.begin(), glassRuntime.end());

    writeU16(T4_CLIENT_SYSTEM_COUNT);
    for (const std::string &name : s_t4ClientSystemNames)
        if (!writeText(name))
        {
            error = "WaW client-system name exceeds the checkpoint string limit";
            return false;
        }

    std::vector<std::pair<int32_t, uint32_t>> expendableSentients;
    if (DB_IsIW4CampaignSession())
    {
        expendableSentients.reserve(s_iw4CampaignExpendableSentients.size());
        for (const auto &[entityNum, useCount] : s_iw4CampaignExpendableSentients)
        {
            if (entityNum < 0 || entityNum >= level.num_entities || entityNum >= MAX_GENTITIES)
                continue;
            const gentity_s &entity = g_entities[entityNum];
            if (!entity.r.inuse || static_cast<uint32_t>(entity.useCount) != useCount)
                continue;
            expendableSentients.emplace_back(entityNum, useCount);
        }
    }
    if (expendableSentients.size() > MAX_GENTITIES)
    {
        error = "MW2 expendable-sentient cache exceeds the entity pool";
        return false;
    }
    writeU16(static_cast<uint16_t>(expendableSentients.size()));
    for (const auto &[entityNum, useCount] : expendableSentients)
    {
        writeU16(static_cast<uint16_t>(entityNum));
        writeU32(useCount);
    }

    bytes.swap(encoded);
    error.clear();
    return true;
}

bool G_CampaignCheckpoint_RestoreProviderRuntime(std::span<const uint8_t> bytes, std::string &error)
{
    constexpr uint8_t magic[] = { 'J', 'S', 'G', 'R' };
    if (bytes.size() < sizeof(magic) + 4 || !std::equal(std::begin(magic), std::end(magic), bytes.begin()))
    {
        error = "campaign provider-runtime section has an invalid header";
        return false;
    }
    size_t cursor = sizeof(magic);
    auto readU8 = [&](uint8_t &value)
    {
        if (cursor >= bytes.size()) return false;
        value = bytes[cursor++];
        return true;
    };
    auto readU16 = [&](uint16_t &value)
    {
        if (cursor > bytes.size() || bytes.size() - cursor < 2) return false;
        value = static_cast<uint16_t>(bytes[cursor] | (uint16_t(bytes[cursor + 1]) << 8));
        cursor += 2;
        return true;
    };
    auto readU32 = [&](uint32_t &value)
    {
        uint16_t low = 0, high = 0;
        if (!readU16(low) || !readU16(high)) return false;
        value = low | (uint32_t(high) << 16);
        return true;
    };
    auto readI32 = [&](int32_t &value)
    {
        uint32_t raw = 0;
        if (!readU32(raw)) return false;
        value = static_cast<int32_t>(raw);
        return true;
    };
    auto readText = [&](std::string &value)
    {
        uint16_t size = 0;
        if (!readU16(size) || size > 1023 || cursor > bytes.size() || bytes.size() - cursor < size)
            return false;
        value.assign(reinterpret_cast<const char *>(bytes.data() + cursor), size);
        cursor += size;
        return true;
    };

    uint16_t savedVersion = 0, savedPointerBits = 0;
    int32_t coopFailureTime = 0, iw3FailureTime = 0, iw4FailureTime = 0, iw3ChangeLevelTime = 0;
    uint32_t coopCollectibles = 0;
    uint8_t iw3MainStarted = 0, iw4MainStarted = 0;
    std::string pendingMap;
    if (!readU16(savedVersion) || savedVersion != 2 || !readU16(savedPointerBits)
        || savedPointerBits != sizeof(void *) * 8 || !readI32(coopFailureTime)
        || !readU32(coopCollectibles) || !readI32(iw3FailureTime) || !readI32(iw4FailureTime)
        || !readI32(iw3ChangeLevelTime) || !readU8(iw3MainStarted) || iw3MainStarted > 1
        || !readU8(iw4MainStarted) || iw4MainStarted > 1 || !readText(pendingMap))
    {
        error = "campaign provider-runtime scalar state is invalid or truncated";
        return false;
    }
    constexpr uint32_t T4CollectibleMask = (1u << 13) - 1;
    if (coopCollectibles & ~T4CollectibleMask
        || (!pendingMap.empty() && !std::all_of(pendingMap.begin(), pendingMap.end(),
            [](unsigned char c) { return std::isalnum(c) || c == '_' || c == '-'; })))
    {
        error = "campaign provider-runtime state contains an invalid collectible mask or map name";
        return false;
    }

    uint32_t glassRuntimeBytes = 0;
    if (!readU32(glassRuntimeBytes) || glassRuntimeBytes > 1024u * 1024u
        || cursor > bytes.size() || bytes.size() - cursor < glassRuntimeBytes)
    {
        error = "MW2 glass runtime checkpoint section is invalid or truncated";
        return false;
    }
    const std::span<const uint8_t> glassRuntime = bytes.subspan(cursor, glassRuntimeBytes);
    cursor += glassRuntimeBytes;

    uint16_t clientSystemCount = 0;
    if (!readU16(clientSystemCount) || clientSystemCount != T4_CLIENT_SYSTEM_COUNT)
    {
        error = "WaW client-system table does not match the active runtime";
        return false;
    }
    std::array<std::string, T4_CLIENT_SYSTEM_COUNT> clientSystemNames;
    for (std::string &name : clientSystemNames)
        if (!readText(name))
        {
            error = "WaW client-system table is truncated";
            return false;
        }

    uint16_t expendableCount = 0;
    if (!readU16(expendableCount) || expendableCount > MAX_GENTITIES)
    {
        error = "MW2 expendable-sentient record count is invalid";
        return false;
    }
    std::unordered_map<int, uint32_t> expendableSentients;
    for (uint16_t i = 0; i < expendableCount; ++i)
    {
        uint16_t entityNum = 0;
        uint32_t useCount = 0;
        if (!readU16(entityNum) || entityNum >= MAX_GENTITIES || !readU32(useCount)
            || !expendableSentients.emplace(entityNum, useCount).second)
        {
            error = "MW2 expendable-sentient records are invalid or duplicated";
            return false;
        }
        const gentity_s &entity = g_entities[entityNum];
        if (!entity.r.inuse || static_cast<uint32_t>(entity.useCount) != useCount)
        {
            error = "MW2 expendable-sentient cache no longer matches the restored entity generation";
            return false;
        }
    }
    if (cursor != bytes.size())
    {
        error = "campaign provider-runtime section has trailing bytes";
        return false;
    }

    if (DB_IsIW4CampaignSession())
    {
        if (glassRuntime.empty() || !DB_IW4OatRestoreGlassRuntime(glassRuntime, error))
            return false;
    }
    else if (!glassRuntime.empty())
    {
        error = "non-IW4 campaign checkpoint unexpectedly contains MW2 glass state";
        return false;
    }

    s_coopMissionFailureTime = coopFailureTime;
    s_coopActiveCollectibles = coopCollectibles;
    s_iw3CampaignMissionFailureTime = iw3FailureTime;
    s_iw4CampaignMissionFailureTime = iw4FailureTime;
    s_iw3CampaignChangeLevelTime = iw3ChangeLevelTime;
    s_iw3CampaignLevelMainStarted = iw3MainStarted != 0;
    s_iw4CampaignLevelMainStarted = iw4MainStarted != 0;
    I_strncpyz(s_iw3CampaignPendingChangeLevelMap, pendingMap.c_str(),
        sizeof(s_iw3CampaignPendingChangeLevelMap));
    std::copy(clientSystemNames.begin(), clientSystemNames.end(), std::begin(s_t4ClientSystemNames));
    s_iw4CampaignExpendableSentients = std::move(expendableSentients);
    error.clear();
    return true;
}

void __cdecl G_InitObjectives()
{
    memset(s_t4ObjectiveText, 0, sizeof(s_t4ObjectiveText));
    memset(s_t4ObjectivePositionMask, 0, sizeof(s_t4ObjectivePositionMask));
    memset(s_iw3CampaignObjectiveText, 0, sizeof(s_iw3CampaignObjectiveText));
    memset(s_iw3CampaignObjectiveRing, 0, sizeof(s_iw3CampaignObjectiveRing));
    memset(s_iw4CampaignObjectivePointerText, 0, sizeof(s_iw4CampaignObjectivePointerText));
    memset(s_iw4CampaignWeaponHudIconOverrides, 0, sizeof(s_iw4CampaignWeaponHudIconOverrides));
    int32_t i; // [esp+0h] [ebp-4h]

    for (i = 0; i < MAX_OBJECTIVES; ++i)
        ClearObjective(&level.objectives[i]);
}

void Scr_Objective_Ring()
{
    const int objectiveIndex = Scr_GetInt(0);
    if (objectiveIndex < 0 || objectiveIndex >= MAX_OBJECTIVES)
    {
        Scr_ParamError(0, va("index %i is an illegal objective index. Valid indexes are 0 to %i\n",
            objectiveIndex, MAX_OBJECTIVES - 1));
        return;
    }

    // The CoD4 SP runtime stores this toggle in the objective configstring.
    // MP's objective_t has no ring field, so retain the authored state without
    // changing the shared objective layout.
    s_iw3CampaignObjectiveRing[objectiveIndex] = !s_iw3CampaignObjectiveRing[objectiveIndex];
}

int32_t __cdecl ObjectiveStateIndexFromString(objectiveState_t *piStateIndex, uint32_t  stateString)
{
    // CoD4 SP exposes completion and failure as distinct objective states.
    // MP's three-bit objective snapshot can represent both existing enum
    // values; enable them only for the campaign script contract.
    if (DB_IsIW3CampaignSession())
    {
        const char *name = SL_ConvertToString(stateString);
        if (name && !I_stricmp(name, "done"))
        {
            *piStateIndex = OBJST_DONE;
            return 1;
        }
        if (name && !I_stricmp(name, "failed"))
        {
            *piStateIndex = OBJST_FAILED;
            return 1;
        }
    }
    if (stateString == scr_const.empty)
    {
        *piStateIndex = OBJST_EMPTY;
    }
    else if (stateString == scr_const.invisible)
    {
        *piStateIndex = OBJST_INVISIBLE;
    }
    else if (stateString == scr_const.current)
    {
        *piStateIndex = OBJST_CURRENT;
    }
    else
    {
        if (stateString != scr_const.active)
        {
            *piStateIndex = OBJST_EMPTY;
            return 0;
        }
        *piStateIndex = OBJST_ACTIVE;
    }
    return 1;
}

void __cdecl ClearObjective(objective_t *obj)
{
    obj->state = OBJST_EMPTY;
    obj->origin[0] = 0.0;
    obj->origin[1] = 0.0;
    obj->origin[2] = 0.0;
    obj->entNum = ENTITYNUM_NONE;
    obj->teamNum = TEAM_FREE;
    obj->icon = 0;
}

void Scr_Objective_Add()
{
    // IW4 campaign bytecode can reach this registered MP entry directly when
    // its case-preserved builtin spelling misses the provider resolver. Route
    // it through the authored SP campaign signature before the MP handler
    // interprets argument 2 as a position vector.
    if (DB_IsIW4CampaignSession())
    {
        IW3Campaign_ObjectiveAdd();
        return;
    }

    objective_t *result; // eax
    objectiveState_t state; // [esp+Ch] [ebp-14h] BYREF
    objective_t *obj; // [esp+10h] [ebp-10h]
    int32_t numParam; // [esp+14h] [ebp-Ch]
    uint16_t stateName; // [esp+18h] [ebp-8h]
    int32_t objNum; // [esp+1Ch] [ebp-4h]

    numParam = Scr_GetNumParam();
    if (numParam < 2)
        Scr_Error(
            "objective_add needs at least the first two parameters out of its parameter list of: index state [string] [position]\n");
    objNum = Scr_GetInt(0);
    if ((uint32_t)objNum >= MAX_OBJECTIVES)
    {
        Scr_ParamError(0, va("index %i is an illegal objective index. Valid indexes are 0 to %i\n", objNum, MAX_OBJECTIVES - 1));
    }
    obj = &level.objectives[objNum];
    s_iw4CampaignObjectivePointerText[objNum][0] = '\0';
    ClearObjective_OnEntity(obj);
    stateName = Scr_GetConstString(1);
    if (!ObjectiveStateIndexFromString(&state, stateName))
    {
        Scr_ParamError(1u, va("Illegal objective state \"%s\". Valid states are \"empty\", \"invisible\", \"current\", \"active\"\n", SL_ConvertToString(stateName)));
    }
    result = obj;
    obj->state = state;
    if (numParam >= 3)
    {
        Scr_GetVector(2u, obj->origin);
        obj->origin[0] = (float)(int)obj->origin[0];
        obj->origin[1] = (float)(int)obj->origin[1];
        obj->origin[2] = (float)(int)obj->origin[2];
        result = obj;
        obj->entNum = ENTITYNUM_NONE;
        if (numParam >= 4)
            SetObjectiveIcon(obj, 3u);
    }
    obj->teamNum = TEAM_FREE;
}

void __cdecl ClearObjective_OnEntity(objective_t *obj)
{
    gentity_s *pEnt; // [esp+0h] [ebp-4h]

    if (obj->entNum != ENTITYNUM_NONE)
    {
        pEnt = &g_entities[obj->entNum];
        if (pEnt->r.inuse)
            pEnt->r.svFlags &= ~0x10u;
        obj->entNum = ENTITYNUM_NONE;
    }
}

void __cdecl SetObjectiveIcon(objective_t *obj, uint32_t  paramNum)
{
    const char *shaderName; // [esp+0h] [ebp-8h]
    int32_t i; // [esp+4h] [ebp-4h]

    shaderName = Scr_GetString(paramNum);
    for (i = 0; shaderName[i]; ++i)
    {
        if (shaderName[i] <= 31 || shaderName[i] >= 127)
        {
            Scr_ParamError(3u, va("Illegal character '%c'(ascii %i) in objective icon name: %s\n", shaderName[i], (uint8_t)shaderName[i], shaderName));
        }
    }
    if (i >= 64)
    {
        Scr_ParamError(3, va("Objective icon name is too long (> %i): %s\n", 63, shaderName));
    }
    obj->icon = G_MaterialIndex(shaderName);
}

void Scr_Objective_Delete()
{
    int32_t objNum; // [esp+0h] [ebp-4h]

    objNum = Scr_GetInt(0);
    if ((uint32_t)objNum >= MAX_OBJECTIVES)
    {
        Scr_ParamError(0, va("index %i is an illegal objective index. Valid indexes are 0 to %i\n", objNum, MAX_OBJECTIVES - 1));
    }

    ClearObjective_OnEntity(&level.objectives[objNum]);
    ClearObjective(&level.objectives[objNum]);
    s_iw4CampaignObjectivePointerText[objNum][0] = '\0';
    if (DB_IsT4CoopSession())
    {
        s_t4ObjectiveText[objNum][0] = '\0';
        s_t4ObjectivePositionMask[objNum] = 0;
        SV_GameSendServerCommand(-1, SV_CMD_RELIABLE, va("t4objectivepos %d", objNum));
        T4_PublishObjectiveText();
    }
    else if (DB_IsIW4CampaignSession()
        || Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname")))
    {
        s_iw3CampaignObjectiveText[objNum][0] = '\0';
        s_t4ObjectivePositionMask[objNum] = 0;
        SV_GameSendServerCommand(-1, SV_CMD_RELIABLE, va("t4objectivepos %d", objNum));
        IW3Campaign_PublishObjectiveText(-1);
    }
}

void Scr_Objective_State()
{
    objectiveState_t state; // [esp+0h] [ebp-10h] BYREF
    objective_t *obj; // [esp+4h] [ebp-Ch]
    uint16_t stateName; // [esp+8h] [ebp-8h]
    int32_t objNum; // [esp+Ch] [ebp-4h]

    objNum = Scr_GetInt(0);
    if ((uint32_t)objNum >= MAX_OBJECTIVES)
    {
        Scr_ParamError(0, va("index %i is an illegal objective index. Valid indexes are 0 to %i\n", objNum, MAX_OBJECTIVES - 1));
    }
    obj = &level.objectives[objNum];
    stateName = Scr_GetConstString(1);
    if (!ObjectiveStateIndexFromString(&state, stateName))
    {
        Scr_ParamError(1, va("Illegal objective state \"%s\". Valid states are \"empty\", \"invisible\", \"current\", \"active\"\n", Scr_GetString(1)));
    }
    const bool wasCurrent = obj->state == OBJST_CURRENT;
    obj->state = state;
    if (state == OBJST_EMPTY || state == OBJST_INVISIBLE)
        ClearObjective_OnEntity(obj);
    if (DB_IsT4CoopSession() && wasCurrent != (state == OBJST_CURRENT))
        T4_PublishObjectiveText();
    if ((DB_IsIW3CampaignSession() || DB_IsIW4CampaignSession())
        && wasCurrent != (state == OBJST_CURRENT))
        IW3Campaign_PublishObjectiveText(-1);
}

void Scr_Objective_Icon()
{
    int32_t objNum; // [esp+0h] [ebp-4h]

    objNum = Scr_GetInt(0);
    if ((uint32_t)objNum >= MAX_OBJECTIVES)
    {
        Scr_ParamError(0, va("index %i is an illegal objective index. Valid indexes are 0 to %i\n", objNum, MAX_OBJECTIVES - 1));
    }
    SetObjectiveIcon(&level.objectives[objNum], 1u);
}

void Scr_Objective_Position()
{
    objective_t *result; // eax
    objective_t *obj; // [esp+Ch] [ebp-8h]
    int32_t objNum; // [esp+10h] [ebp-4h]

    objNum = Scr_GetInt(0);
    if ((uint32_t)objNum >= MAX_OBJECTIVES)
    {
        Scr_ParamError(0, va("index %i is an illegal objective index. Valid indexes are 0 to %i\n", objNum, MAX_OBJECTIVES - 1));
    }
    obj = &level.objectives[objNum];
    ClearObjective_OnEntity(obj);
    Scr_GetVector(1u, obj->origin);
    obj->origin[0] = (float)(int)obj->origin[0];
    obj->origin[1] = (float)(int)obj->origin[1];
    result = obj;
    obj->origin[2] = (float)(int)obj->origin[2];
}

objective_t *Scr_Objective_OnEntity()
{
    const char *v0; // eax
    objective_t *result; // eax
    gentity_s *ent; // [esp+4h] [ebp-8h]
    int32_t objNum; // [esp+8h] [ebp-4h]

    objNum = Scr_GetInt(0);
    if ((uint32_t)objNum >= MAX_OBJECTIVES)
    {
        v0 = va("index %i is an illegal objective index. Valid indexes are 0 to %i\n", objNum, MAX_OBJECTIVES - 1);
        Scr_ParamError(0, v0);
    }
    ClearObjective_OnEntity(&level.objectives[objNum]);
    ent = Scr_GetEntity(1);
    ent->r.svFlags |= 0x10u;
    result = &level.objectives[objNum];
    result->entNum = ent->s.number;
    return result;
}

void Scr_Objective_Current()
{
    const char *v0; // eax
    objective_t *obj; // [esp+0h] [ebp-50h]
    int32_t numParam; // [esp+4h] [ebp-4Ch]
    int32_t makeCurrent[MAX_OBJECTIVES]; // [esp+8h] [ebp-48h] BYREF
    int32_t i; // [esp+48h] [ebp-8h]
    int32_t objNum; // [esp+4Ch] [ebp-4h]

    numParam = Scr_GetNumParam();
    memset((uint8_t *)makeCurrent, 0, sizeof(makeCurrent));
    for (i = 0; i < numParam; ++i)
    {
        objNum = Scr_GetInt(i);
        if ((uint32_t)objNum >= MAX_OBJECTIVES)
        {
            v0 = va("index %i is an illegal objective index. Valid indexes are 0 to %i\n", objNum, MAX_OBJECTIVES - 1);
            Scr_ParamError(i, v0);
        }
        makeCurrent[objNum] = 1;
    }
    for (objNum = 0; objNum < MAX_OBJECTIVES; ++objNum)
    {
        obj = &level.objectives[objNum];
        if (makeCurrent[objNum])
        {
            if (DB_IsT4CoopSession() && obj->state != OBJST_CURRENT)
                Com_Printf(CON_CHANNEL_SERVER, "WaW objective %d became current at level time %d.\n",
                    objNum, level.time);
            obj->state = OBJST_CURRENT;
        }
        else if (obj->state == OBJST_CURRENT)
        {
            obj->state = OBJST_ACTIVE;
        }
    }
    if (DB_IsT4CoopSession())
        T4_PublishObjectiveText();
    else if (DB_IsIW3CampaignSession() || DB_IsIW4CampaignSession())
        IW3Campaign_PublishObjectiveText(-1);
}

void GScr_Objective_Team()
{
    objective_t *obj; // [esp+0h] [ebp-Ch]
    uint16_t team; // [esp+4h] [ebp-8h]
    int32_t objNum; // [esp+8h] [ebp-4h]

    objNum = Scr_GetInt(0);
    if ((uint32_t)objNum >= MAX_OBJECTIVES)
    {
        Scr_ParamError(0, va("index %i is an illegal objective index. Valid indexes are 0 to %i\n", objNum, MAX_OBJECTIVES - 1));
    }
    obj = &level.objectives[objNum];
    team = Scr_GetConstString(1);
    if (team == scr_const.allies)
    {
        obj->teamNum = TEAM_ALLIES;
    }
    else if (team == scr_const.axis)
    {
        obj->teamNum = TEAM_AXIS;
    }
    else if (team == scr_const.none)
    {
        obj->teamNum = TEAM_FREE;
    }
    else
    {
        Scr_ParamError(1u, va("Illegal team string '%s'. Must be allies, axis, or none.", SL_ConvertToString(team)));
    }
}

void GScr_LogPrint()
{
    size_t v0; // [esp+0h] [ebp-428h]
    int32_t iStringLen; // [esp+10h] [ebp-418h]
    char string[1024]; // [esp+18h] [ebp-410h] BYREF
    int32_t iNumParms; // [esp+41Ch] [ebp-Ch]
    int32_t i; // [esp+420h] [ebp-8h]
    const char *pszToken; // [esp+424h] [ebp-4h]

    string[0] = 0;
    iStringLen = 0;
    iNumParms = Scr_GetNumParam();
    for (i = 0; i < iNumParms; ++i)
    {
        pszToken = Scr_GetString(i);
        v0 = strlen(pszToken);
        if (v0 >= (size_t)(1024 - iStringLen))
            break;
        I_strncat(string, 1024, (char *)pszToken);
        iStringLen += (int32_t)v0;
    }
    G_LogPrintf(string);
}

void GScr_WorldEntNumber()
{
    Scr_AddInt(ENTITYNUM_WORLD);
}

int32_t GScr_Obituary()
{
    int32_t result; // eax
    gentity_s *pOtherEnt; // [esp+0h] [ebp-14h]
    const char *pszWeapon; // [esp+4h] [ebp-10h]
    uint32_t  iWeaponNum; // [esp+8h] [ebp-Ch]
    gentity_s *pEnt; // [esp+Ch] [ebp-8h]
    int32_t iMODNum; // [esp+10h] [ebp-4h]

    pszWeapon = Scr_GetString(2);
    iWeaponNum = G_GetWeaponIndexForName(pszWeapon);
    iMODNum = G_MeansOfDeathFromScriptParam(3);
    pOtherEnt = Scr_GetEntity(0);
    pEnt = G_TempEntity(vec3_origin, 66);
    pEnt->s.otherEntityNum = pOtherEnt->s.number;
    if (Scr_GetType(1) == 1 && Scr_GetPointerType(1) == 20)
        pEnt->s.attackerEntityNum = Scr_GetEntity(1)->s.number;
    else
        pEnt->s.attackerEntityNum = ENTITYNUM_WORLD;
    pEnt->r.svFlags = 8;
    if (iMODNum == 15 || iMODNum == 7 || iMODNum == 8 || iMODNum == 12 || iMODNum == 11 || iMODNum == 9)
    {
        result = iMODNum | 0x80;
        pEnt->s.eventParm = iMODNum | 0x80;
    }
    else
    {
        result = iWeaponNum;
        pEnt->s.eventParm = iWeaponNum;
    }
    return result;
}

void GScr_positionWouldTelefrag()
{
    int32_t entityList[1024]; // [esp+0h] [ebp-1030h] BYREF
    float sum[3]; // [esp+1000h] [ebp-30h] BYREF
    gentity_s *v2; // [esp+100Ch] [ebp-24h]
    float maxs[3]; // [esp+1010h] [ebp-20h] BYREF
    int32_t v4; // [esp+101Ch] [ebp-14h]
    int32_t i; // [esp+1020h] [ebp-10h]
    float vectorValue[3]; // [esp+1024h] [ebp-Ch] BYREF

    Scr_GetVector(0, vectorValue);
    Vec3Add(vectorValue, playerMins, sum);
    Vec3Add(vectorValue, playerMaxs, maxs);
    v4 = CM_AreaEntities(sum, maxs, entityList, 1024, CONTENTS_PLAYER);
    for (i = 0; i < v4; ++i)
    {
        v2 = &g_entities[entityList[i]];
        if (v2->client && v2->client->ps.pm_type < PM_DEAD)
        {
            Scr_AddInt(1);
            return;
        }
    }
    Scr_AddInt(0);
}

void GScr_getStartTime()
{
    Scr_AddInt(level.startTime);
}

void GScr_PrecacheMenu()
{
    const char *pszNewMenu; // [esp+0h] [ebp-410h]
    int32_t iConfigNum; // [esp+4h] [ebp-40Ch]
    int32_t iConfigNuma; // [esp+4h] [ebp-40Ch]
    char szConfigString[1028]; // [esp+8h] [ebp-408h] BYREF

    pszNewMenu = Scr_GetString(0);
    for (iConfigNum = 0; iConfigNum < CS_SCRIPT_MENUS_COUNT; ++iConfigNum)
    {
        SV_GetConfigstring(iConfigNum + CS_SCRIPT_MENUS, szConfigString, 1024);
        if (!I_stricmp(szConfigString, pszNewMenu))
        {
            Com_DPrintf(CON_CHANNEL_PARSERSCRIPT, "Script tried to precache the menu '%s' more than once\n", pszNewMenu);
            return;
        }
    }
    for (iConfigNuma = 0; iConfigNuma < CS_SCRIPT_MENUS_COUNT; ++iConfigNuma)
    {
        SV_GetConfigstring(iConfigNuma + CS_SCRIPT_MENUS, szConfigString, 1024);
        if (!szConfigString[0])
            break;
    }
    if (iConfigNuma == CS_SCRIPT_MENUS_COUNT)
    {
        Scr_Error(va("Too many menus precached. Max allowed menus is %i", CS_SCRIPT_MENUS_COUNT));
    }
    SV_SetConfigstring(iConfigNuma + CS_SCRIPT_MENUS, pszNewMenu);
}

int32_t __cdecl GScr_GetScriptMenuIndex(const char *pszMenu)
{
    const char *v2; // eax
    int32_t iConfigNum; // [esp+0h] [ebp-40Ch]
    char szConfigString[1028]; // [esp+4h] [ebp-408h] BYREF

    for (iConfigNum = 0; iConfigNum < CS_SCRIPT_MENUS_COUNT; ++iConfigNum)
    {
        SV_GetConfigstring(iConfigNum + CS_SCRIPT_MENUS, szConfigString, 1024);
        if (!I_stricmp(szConfigString, pszMenu))
            return iConfigNum;
    }
    v2 = va("Menu '%s' was not precached\n", pszMenu);
    Scr_Error(v2);
    return 0;
}

void GScr_PrecacheStatusIcon()
{
    const char *pszNewIcon; // [esp+0h] [ebp-410h]
    int32_t iConfigNum; // [esp+4h] [ebp-40Ch]
    int32_t iConfigNuma; // [esp+4h] [ebp-40Ch]
    char szConfigString[1028]; // [esp+8h] [ebp-408h] BYREF

    pszNewIcon = Scr_GetString(0);
    for (iConfigNum = 0; iConfigNum < CS_STATUS_ICONS_COUNT; ++iConfigNum)
    {
        SV_GetConfigstring(iConfigNum + CS_STATUS_ICONS, szConfigString, 1024);
        if (!I_stricmp(szConfigString, pszNewIcon))
        {
            Com_DPrintf(CON_CHANNEL_PARSERSCRIPT, "Script tried to precache the player status icon '%s' more than once\n", pszNewIcon);
            return;
        }
    }
    for (iConfigNuma = 0; iConfigNuma < CS_STATUS_ICONS_COUNT; ++iConfigNuma)
    {
        SV_GetConfigstring(iConfigNuma + CS_STATUS_ICONS, szConfigString, 1024);
        if (!szConfigString[0])
            break;
    }
    if (iConfigNuma == CS_STATUS_ICONS_COUNT)
    {
        Scr_Error(va("Too many player status icons precached. Max allowed is %i", CS_STATUS_ICONS_COUNT));
    }
    SV_SetConfigstring(iConfigNuma + CS_STATUS_ICONS, pszNewIcon);
}

int32_t __cdecl GScr_GetStatusIconIndex(const char *pszIcon)
{
    int32_t iConfigNum; // [esp+0h] [ebp-40Ch]
    char szConfigString[1028]; // [esp+4h] [ebp-408h] BYREF

    if (!*pszIcon)
        return 0;

    for (iConfigNum = 0; iConfigNum < CS_STATUS_ICONS_COUNT; ++iConfigNum)
    {
        SV_GetConfigstring(iConfigNum + CS_STATUS_ICONS, szConfigString, 1024);
        if (!I_stricmp(szConfigString, pszIcon))
            return iConfigNum + 1;
    }

    Scr_Error(va("Status icon '%s' was not precached\n", pszIcon));
    return 0;
}

void GScr_PrecacheHeadIcon()
{
    const char *pszNewIcon; // [esp+0h] [ebp-410h]
    int32_t iConfigNum; // [esp+4h] [ebp-40Ch]
    int32_t iConfigNuma; // [esp+4h] [ebp-40Ch]
    char szConfigString[1028]; // [esp+8h] [ebp-408h] BYREF

    pszNewIcon = Scr_GetString(0);
    for (iConfigNum = 0; iConfigNum < CS_HEAD_ICONS_COUNT; ++iConfigNum)
    {
        SV_GetConfigstring(iConfigNum + CS_HEAD_ICONS, szConfigString, 1024);
        if (!I_stricmp(szConfigString, pszNewIcon))
        {
            Com_DPrintf(CON_CHANNEL_PARSERSCRIPT, "Script tried to precache the player head icon '%s' more than once\n", pszNewIcon);
            return;
        }
    }
    for (iConfigNuma = 0; iConfigNuma < CS_HEAD_ICONS_COUNT; ++iConfigNuma)
    {
        SV_GetConfigstring(iConfigNuma + CS_HEAD_ICONS, szConfigString, 1024);
        if (!szConfigString[0])
            break;
    }
    if (iConfigNuma == CS_HEAD_ICONS_COUNT)
    {
        Scr_Error(va("Too many player head icons precached. Max allowed is %i", CS_HEAD_ICONS_COUNT));
    }
    SV_SetConfigstring(iConfigNuma + CS_HEAD_ICONS, pszNewIcon);
}

int32_t __cdecl GScr_GetHeadIconIndex(const char *pszIcon)
{
    int32_t iConfigNum; // [esp+0h] [ebp-40Ch]
    char szConfigString[1028]; // [esp+4h] [ebp-408h] BYREF

    if (!*pszIcon)
        return 0;

    for (iConfigNum = 0; iConfigNum < CS_HEAD_ICONS_COUNT; ++iConfigNum)
    {
        SV_GetConfigstring(iConfigNum + CS_HEAD_ICONS, szConfigString, 1024);
        if (!I_stricmp(szConfigString, pszIcon))
            return iConfigNum + 1;
    }

    Scr_Error(va("Head icon '%s' was not precached\n", pszIcon));
    return 0;
}

namespace
{
    T4OatWeaponScriptMetadataStatus T4Coop_GetScriptWeaponMetadata(
        const char *weaponName, T4OatWeaponScriptMetadata &metadata)
    {
        if (!DB_IsT4CoopSession())
            return T4OatWeaponScriptMetadataStatus::NOT_FOUND;
        return DB_T4OatGetWeaponScriptMetadata(weaponName, metadata);
    }

    void T4Coop_WeaponClipType()
    {
        if (Scr_GetNumParam() != 1)
        {
            Scr_Error("USAGE: WeaponClipType( <weapon name> )");
            return;
        }

        const char *weaponName = Scr_GetString(0);
        if (!I_stricmp(weaponName, "none"))
        {
            Scr_AddInt(0);
            return;
        }

        T4OatWeaponScriptMetadata metadata;
        const T4OatWeaponScriptMetadataStatus status =
            T4Coop_GetScriptWeaponMetadata(weaponName, metadata);
        if (status == T4OatWeaponScriptMetadataStatus::VALID)
        {
            Scr_AddInt(metadata.clipType);
            return;
        }
        if (status == T4OatWeaponScriptMetadataStatus::INVALID)
        {
            Scr_Error(va("Weapon '%s' has invalid WaW clip type metadata.\n", weaponName));
            return;
        }

        Scr_Error(va("WaW weapon '%s' has no original clip type metadata.\n", weaponName));
    }
}

void GScr_WeaponClipSize()
{
    const char *weaponName; // [esp+0h] [ebp-Ch]
    int32_t weaponIndex; // [esp+4h] [ebp-8h]
    WeaponDef *weapDef; // [esp+8h] [ebp-4h]
    T4OatWeaponScriptMetadata t4Weapon;
    const T4OatWeaponScriptMetadataStatus t4Status = T4Coop_GetScriptWeaponMetadata(Scr_GetString(0), t4Weapon);

    weaponName = Scr_GetString(0);
    if (t4Status == T4OatWeaponScriptMetadataStatus::VALID)
    {
        Scr_AddInt(t4Weapon.clipSize);
        return;
    }
    if (t4Status == T4OatWeaponScriptMetadataStatus::INVALID)
    {
        Scr_Error(va("Weapon '%s' has invalid WaW script metadata.\n", weaponName));
        return;
    }
    weaponIndex = G_GetWeaponIndexForName(weaponName);
    Scr_VerifyWeaponIndex(weaponIndex, weaponName);
    weapDef = BG_GetWeaponDef(weaponIndex);
    Scr_AddInt(weapDef->iClipSize);
}

void GScr_WeaponIsSemiAuto()
{
    const char *weaponName; // [esp+0h] [ebp-Ch]
    int32_t weaponIndex; // [esp+4h] [ebp-8h]
    WeaponDef *weapDef; // [esp+8h] [ebp-4h]
    T4OatWeaponScriptMetadata t4Weapon;
    const T4OatWeaponScriptMetadataStatus t4Status = T4Coop_GetScriptWeaponMetadata(Scr_GetString(0), t4Weapon);

    weaponName = Scr_GetString(0);
    if (t4Status == T4OatWeaponScriptMetadataStatus::VALID)
    {
        Scr_AddInt(t4Weapon.semiAuto);
        return;
    }
    if (t4Status == T4OatWeaponScriptMetadataStatus::INVALID)
    {
        Scr_Error(va("Weapon '%s' has invalid WaW script metadata.\n", weaponName));
        return;
    }
    weaponIndex = G_GetWeaponIndexForName(weaponName);
    Scr_VerifyWeaponIndex(weaponIndex, weaponName);
    weapDef = BG_GetWeaponDef(weaponIndex);
    Scr_AddInt(weapDef->fireType == WEAPON_FIRETYPE_SINGLESHOT);
}

#ifdef KISAK_UNIFIED_RUNTIME
static const WeaponDef *IW4Campaign_GetWeaponDefArgument(const char *nativeName)
{
    if (Scr_GetNumParam() != 1)
    {
        Scr_Error(va("%s requires one weapon name", nativeName));
        return nullptr;
    }

    const char *weaponName = Scr_GetString(0);
    const uint32_t weaponIndex = G_GetWeaponIndexForName(weaponName);
    Scr_VerifyWeaponIndex(static_cast<int32_t>(weaponIndex), weaponName);
    if (!weaponIndex)
        return nullptr;
    return BG_GetWeaponDef(weaponIndex);
}

static void IW4Campaign_WeaponIsAuto()
{
    const WeaponDef *weapDef = IW4Campaign_GetWeaponDefArgument("WeaponIsAuto");
    if (!weapDef)
        return;

    const bool isAuto = weapDef->weapType == WEAPTYPE_BULLET
        && weapDef->fireType == WEAPON_FIRETYPE_FULLAUTO;
    Scr_AddInt(isAuto);
}

static void IW4Campaign_WeaponBurstCount()
{
    const WeaponDef *weapDef = IW4Campaign_GetWeaponDefArgument("WeaponBurstCount");
    if (!weapDef)
        return;

    // IW4 fireType's burst variants encode their shot count as 2, 3, or 4.
    // Preserve the native's zero result for weapons without a burst mode.
    const int burstCount = weapDef->fireType >= WEAPON_FIRETYPE_BURSTFIRE2
        && weapDef->fireType <= WEAPON_FIRETYPE_BURSTFIRE4
        ? static_cast<int>(weapDef->fireType)
        : 0;
    Scr_AddInt(burstCount);
}
#endif

void GScr_WeaponIsBoltAction()
{
    const char *weaponName; // [esp+0h] [ebp-Ch]
    int32_t weaponIndex; // [esp+4h] [ebp-8h]
    WeaponDef *weapDef; // [esp+8h] [ebp-4h]
    T4OatWeaponScriptMetadata t4Weapon;
    const T4OatWeaponScriptMetadataStatus t4Status = T4Coop_GetScriptWeaponMetadata(Scr_GetString(0), t4Weapon);

    weaponName = Scr_GetString(0);
    if (t4Status == T4OatWeaponScriptMetadataStatus::VALID)
    {
        Scr_AddInt(t4Weapon.boltAction);
        return;
    }
    if (t4Status == T4OatWeaponScriptMetadataStatus::INVALID)
    {
        Scr_Error(va("Weapon '%s' has invalid WaW script metadata.\n", weaponName));
        return;
    }
    weaponIndex = G_GetWeaponIndexForName(weaponName);
    Scr_VerifyWeaponIndex(weaponIndex, weaponName);
    weapDef = BG_GetWeaponDef(weaponIndex);
    Scr_AddInt(weapDef->bBoltAction);
}

void GScr_WeaponType()
{
    const char *WeaponTypeName; // eax
    const char *weaponName; // [esp+0h] [ebp-Ch]
    int32_t weaponIndex; // [esp+4h] [ebp-8h]
    WeaponDef *weapDef; // [esp+8h] [ebp-4h]
    T4OatWeaponScriptMetadata t4Weapon;
    const T4OatWeaponScriptMetadataStatus t4Status = T4Coop_GetScriptWeaponMetadata(Scr_GetString(0), t4Weapon);

    weaponName = Scr_GetString(0);
    if (t4Status == T4OatWeaponScriptMetadataStatus::VALID)
    {
        Scr_AddString(t4Weapon.weaponType.c_str());
        return;
    }
    if (t4Status == T4OatWeaponScriptMetadataStatus::INVALID)
    {
        Scr_Error(va("Weapon '%s' has invalid WaW script metadata.\n", weaponName));
        return;
    }
    weaponIndex = G_GetWeaponIndexForName(weaponName);
    Scr_VerifyWeaponIndex(weaponIndex, weaponName);
    weapDef = BG_GetWeaponDef(weaponIndex);
    WeaponTypeName = BG_GetWeaponTypeName(weapDef->weapType);
    Scr_AddString(WeaponTypeName);
}

void GScr_WeaponClass()
{
    const char *WeaponClassName; // eax
    const char *weaponName; // [esp+0h] [ebp-Ch]
    int32_t weaponIndex; // [esp+4h] [ebp-8h]
    WeaponDef *weapDef; // [esp+8h] [ebp-4h]
    T4OatWeaponScriptMetadata t4Weapon;
    const T4OatWeaponScriptMetadataStatus t4Status = T4Coop_GetScriptWeaponMetadata(Scr_GetString(0), t4Weapon);

    weaponName = Scr_GetString(0);
    if (t4Status == T4OatWeaponScriptMetadataStatus::VALID)
    {
        Scr_AddString(t4Weapon.weaponClass.c_str());
        return;
    }
    if (t4Status == T4OatWeaponScriptMetadataStatus::INVALID)
    {
        Scr_Error(va("Weapon '%s' has invalid WaW script metadata.\n", weaponName));
        return;
    }
    weaponIndex = G_GetWeaponIndexForName(weaponName);
    if (weaponIndex)
    {
        weapDef = BG_GetWeaponDef(weaponIndex);
        WeaponClassName = BG_GetWeaponClassName(weapDef->weapClass);
        Scr_AddString(WeaponClassName);
    }
    else
    {
        Scr_AddString("none");
    }
}

void GScr_WeaponInventoryType()
{
    const char *WeaponInventoryTypeName; // eax
    const char *weaponName; // [esp+0h] [ebp-Ch]
    int32_t weaponIndex; // [esp+4h] [ebp-8h]
    WeaponDef *weapDef; // [esp+8h] [ebp-4h]
    T4OatWeaponScriptMetadata t4Weapon;
    const T4OatWeaponScriptMetadataStatus t4Status = T4Coop_GetScriptWeaponMetadata(Scr_GetString(0), t4Weapon);

    weaponName = Scr_GetString(0);
    if (t4Status == T4OatWeaponScriptMetadataStatus::VALID)
    {
        Scr_AddString(t4Weapon.inventoryType.c_str());
        return;
    }
    if (t4Status == T4OatWeaponScriptMetadataStatus::INVALID)
    {
        Scr_Error(va("Weapon '%s' has invalid WaW script metadata.\n", weaponName));
        return;
    }
    weaponIndex = G_GetWeaponIndexForName(weaponName);
    Scr_VerifyWeaponIndex(weaponIndex, weaponName);
    weapDef = BG_GetWeaponDef(weaponIndex);
    WeaponInventoryTypeName = BG_GetWeaponInventoryTypeName(weapDef->inventoryType);
    Scr_AddString(WeaponInventoryTypeName);
}

void GScr_WeaponStartAmmo()
{
    const char *weaponName; // [esp+0h] [ebp-Ch]
    int32_t weaponIndex; // [esp+4h] [ebp-8h]
    WeaponDef *weapDef; // [esp+8h] [ebp-4h]
    T4OatWeaponScriptMetadata t4Weapon;
    const T4OatWeaponScriptMetadataStatus t4Status = T4Coop_GetScriptWeaponMetadata(Scr_GetString(0), t4Weapon);

    weaponName = Scr_GetString(0);
    if (t4Status == T4OatWeaponScriptMetadataStatus::VALID)
    {
        Scr_AddInt(t4Weapon.startAmmo);
        return;
    }
    if (t4Status == T4OatWeaponScriptMetadataStatus::INVALID)
    {
        Scr_Error(va("Weapon '%s' has invalid WaW script metadata.\n", weaponName));
        return;
    }
    weaponIndex = G_GetWeaponIndexForName(weaponName);
    Scr_VerifyWeaponIndex(weaponIndex, weaponName);
    weapDef = BG_GetWeaponDef(weaponIndex);
    Scr_AddInt(weapDef->iStartAmmo);
}

void GScr_WeaponMaxAmmo()
{
    const char *weaponName; // [esp+0h] [ebp-Ch]
    int32_t weaponIndex; // [esp+4h] [ebp-8h]
    WeaponDef *weapDef; // [esp+8h] [ebp-4h]
    T4OatWeaponScriptMetadata t4Weapon;
    const T4OatWeaponScriptMetadataStatus t4Status = T4Coop_GetScriptWeaponMetadata(Scr_GetString(0), t4Weapon);

    weaponName = Scr_GetString(0);
    if (t4Status == T4OatWeaponScriptMetadataStatus::VALID)
    {
        Scr_AddInt(t4Weapon.maxAmmo);
        return;
    }
    if (t4Status == T4OatWeaponScriptMetadataStatus::INVALID)
    {
        Scr_Error(va("Weapon '%s' has invalid WaW script metadata.\n", weaponName));
        return;
    }
    weaponIndex = G_GetWeaponIndexForName(weaponName);
    Scr_VerifyWeaponIndex(weaponIndex, weaponName);
    weapDef = BG_GetWeaponDef(weaponIndex);
    Scr_AddInt(weapDef->iMaxAmmo);
}

void GScr_WeaponAltWeaponName()
{
    const char *weaponName; // [esp+0h] [ebp-14h]
    int32_t altWeaponIndex; // [esp+4h] [ebp-10h]
    int32_t weaponIndex; // [esp+8h] [ebp-Ch]
    WeaponDef *altWeapDef; // [esp+Ch] [ebp-8h]

    weaponName = Scr_GetString(0);
    weaponIndex = G_GetWeaponIndexForName(weaponName);
    Scr_VerifyWeaponIndex(weaponIndex, weaponName);
    altWeaponIndex = BG_GetWeaponDef(weaponIndex)->altWeaponIndex;
    if (altWeaponIndex)
    {
        altWeapDef = BG_GetWeaponDef(altWeaponIndex);
        if (!altWeapDef)
            MyAssertHandler(".\\game_mp\\g_scr_main_mp.cpp", 2990, 0, "%s", "altWeapDef");
        Scr_AddString((char *)altWeapDef->szInternalName);
    }
    else
    {
        Scr_AddConstString(scr_const.none);
    }
}

void GScr_WeaponFireTime()
{
    float value; // [esp+4h] [ebp-10h]
    int32_t iWeaponIndex; // [esp+Ch] [ebp-8h]
    const char *pszWeaponName; // [esp+10h] [ebp-4h]

    pszWeaponName = Scr_GetString(0);
    iWeaponIndex = G_GetWeaponIndexForName(pszWeaponName);
    if (iWeaponIndex)
    {
        value = (double)BG_GetWeaponDef(iWeaponIndex)->iFireTime * EQUAL_EPSILON;
        Scr_AddFloat(value);
    }
    else
    {
        Scr_AddFloat(0.0f);
    }
}

void GScr_IsWeaponClipOnly()
{
    uint32_t  IsClipOnly; // eax
    const char *weapName; // [esp+0h] [ebp-8h]
    int32_t weapIdx; // [esp+4h] [ebp-4h]

    weapName = Scr_GetString(0);
    weapIdx = G_GetWeaponIndexForName(weapName);
    if (weapIdx)
    {
        IsClipOnly = BG_WeaponIsClipOnly(weapIdx);
        Scr_AddBool(IsClipOnly);
    }
    else
    {
        Scr_AddBool(0);
    }
}

void GScr_IsWeaponDetonationTimed()
{
    const char *weapName; // [esp+0h] [ebp-Ch]
    int32_t weapIdx; // [esp+4h] [ebp-8h]
    WeaponDef *weapDef; // [esp+8h] [ebp-4h]

    weapName = Scr_GetString(0);
    weapIdx = G_GetWeaponIndexForName(weapName);
    if (weapIdx)
    {
        weapDef = BG_GetWeaponDef(weapIdx);
        Scr_AddBool(weapDef->timedDetonation);
    }
    else
    {
        Scr_AddBool(0);
    }
}

void GScr_PrecacheLocationSelector()
{
    const char *v0; // eax
    int32_t iConfigNum; // [esp+0h] [ebp-40Ch]
    int32_t iConfigNuma; // [esp+0h] [ebp-40Ch]
    char szConfigString[1024]; // [esp+4h] [ebp-408h] BYREF
    const char *pszNewMtl; // [esp+408h] [ebp-4h]

    pszNewMtl = Scr_GetString(0);
    for (iConfigNum = 0; iConfigNum < CS_LOC_SEL_MTLS_COUNT; ++iConfigNum)
    {
        SV_GetConfigstring(iConfigNum + CS_LOC_SEL_MTLS, szConfigString, 1024);
        if (!I_stricmp(szConfigString, pszNewMtl))
        {
            Com_DPrintf(CON_CHANNEL_PARSERSCRIPT, "Script tried to precache the location selector '%s' more than once\n", pszNewMtl);
            return;
        }
    }
    for (iConfigNuma = 0; iConfigNuma < CS_LOC_SEL_MTLS_COUNT; ++iConfigNuma)
    {
        SV_GetConfigstring(iConfigNuma + CS_LOC_SEL_MTLS, szConfigString, 1024);
        if (!szConfigString[0])
            break;
    }
    if (iConfigNuma == CS_LOC_SEL_MTLS_COUNT)
    {
        v0 = va("Too many location selectors precached. Max allowed is %i", CS_LOC_SEL_MTLS_COUNT);
        Scr_Error(v0);
    }
    SV_SetConfigstring(iConfigNuma + CS_LOC_SEL_MTLS, (char *)pszNewMtl);
}

int32_t __cdecl GScr_GetLocSelIndex(const char *mtlName)
{
    const char *v2; // eax
    int32_t iConfigNum; // [esp+0h] [ebp-40Ch]
    char szConfigString[1028]; // [esp+4h] [ebp-408h] BYREF

    if (!mtlName)
        MyAssertHandler(".\\game_mp\\g_scr_main_mp.cpp", 3095, 0, "%s", "mtlName");
    if (!*mtlName)
        return 0;
    for (iConfigNum = 0; iConfigNum < CS_LOC_SEL_MTLS_COUNT; ++iConfigNum)
    {
        SV_GetConfigstring(iConfigNum + CS_LOC_SEL_MTLS, szConfigString, 1024);
        if (!I_stricmp(szConfigString, mtlName))
            return iConfigNum + 1;
    }
    v2 = va("Location selector '%s' was not precached\n", mtlName);
    Scr_Error(v2);
    return 0;
}

void Scr_BulletTrace()
{
    const char *value; // eax
    float vNorm[3]; // [esp+14h] [ebp-74h] BYREF
    float vEnd[3]; // [esp+20h] [ebp-68h] BYREF
    gentity_s *pIgnoreEnt; // [esp+2Ch] [ebp-5Ch]
    int32_t iClipMask; // [esp+30h] [ebp-58h]
    trace_t trace; // [esp+38h] [ebp-50h] BYREF
    float endpos[3]; // [esp+64h] [ebp-24h] BYREF
    int32_t iIgnoreEntNum; // [esp+70h] [ebp-18h]
    int32_t iSurfaceTypeIndex; // [esp+74h] [ebp-14h]
    float vStart[3]; // [esp+78h] [ebp-10h] BYREF
    uint16_t hitEntId; // [esp+84h] [ebp-4h]

    pIgnoreEnt = 0;
    iIgnoreEntNum = ENTITYNUM_NONE;
    iClipMask = MASK_SHOT;
    Scr_GetVector(0, vStart);
    Scr_GetVector(1u, vEnd);
    if (!Scr_GetInt(2))
        iClipMask &= ~CONTENTS_PLAYER;
    if (Scr_GetType(3) == 1 && Scr_GetPointerType(3) == 20)
    {
        pIgnoreEnt = Scr_GetEntity(3);
        iIgnoreEntNum = pIgnoreEnt->s.number;
    }
    G_LocationalTrace(&trace, vStart, vEnd, iIgnoreEntNum, iClipMask, 0);
    Scr_MakeArray();
    Scr_AddFloat(trace.fraction);
    Scr_AddArrayStringIndexed(scr_const.fraction);
    Vec3Lerp(vStart, vEnd, trace.fraction, endpos);
    Scr_AddVector(endpos);
    Scr_AddArrayStringIndexed(scr_const.position);
    hitEntId = Trace_GetEntityHitId(&trace);
    if (hitEntId == ENTITYNUM_NONE || hitEntId == ENTITYNUM_WORLD)
        Scr_AddUndefined();
    else
        Scr_AddEntity(&g_entities[hitEntId]);
    Scr_AddArrayStringIndexed(scr_const.entity);
    if (trace.fraction >= 1.0)
    {
        Vec3Sub(vEnd, vStart, vNorm);
        Vec3Normalize(vNorm);
        Scr_AddVector(vNorm);
        Scr_AddArrayStringIndexed(scr_const.normal);
        Scr_AddConstString(scr_const.none);
        Scr_AddArrayStringIndexed(scr_const.surfacetype);
    }
    else
    {
        Scr_AddVector(trace.normal);
        Scr_AddArrayStringIndexed(scr_const.normal);
        iSurfaceTypeIndex = SURF_TYPEINDEX(trace.surfaceFlags);
        value = Com_SurfaceTypeToName(iSurfaceTypeIndex);
        Scr_AddString(value);
        Scr_AddArrayStringIndexed(scr_const.surfacetype);
    }
}

void Scr_BulletTracePassed()
{
    uint32_t  v0; // eax
    float vEnd[3]; // [esp+0h] [ebp-28h] BYREF
    gentity_s *pIgnoreEnt; // [esp+Ch] [ebp-1Ch]
    int32_t iClipMask; // [esp+10h] [ebp-18h]
    int32_t iIgnoreEntNum; // [esp+18h] [ebp-10h]
    float vStart[3]; // [esp+1Ch] [ebp-Ch] BYREF

    pIgnoreEnt = 0;
    iIgnoreEntNum = ENTITYNUM_NONE;
    iClipMask = MASK_SHOT;
    Scr_GetVector(0, vStart);
    Scr_GetVector(1u, vEnd);
    if (!Scr_GetInt(2))
        iClipMask &= ~CONTENTS_PLAYER;
    if (Scr_GetType(3) == 1 && Scr_GetPointerType(3) == 20)
    {
        pIgnoreEnt = Scr_GetEntity(3);
        iIgnoreEntNum = pIgnoreEnt->s.number;
    }
    v0 = G_LocationalTracePassed(vStart, vEnd, iIgnoreEntNum, ENTITYNUM_NONE, iClipMask, 0);
    Scr_AddBool(v0);
}

void __cdecl Scr_SightTracePassed()
{
    float vEnd[3]; // [esp+0h] [ebp-2Ch] BYREF
    gentity_s *pIgnoreEnt; // [esp+Ch] [ebp-20h]
    int32_t iClipMask; // [esp+10h] [ebp-1Ch]
    int32_t iIgnoreEntNum; // [esp+18h] [ebp-14h]
    int32_t hitNum; // [esp+1Ch] [ebp-10h] BYREF
    float vStart[3]; // [esp+20h] [ebp-Ch] BYREF

    pIgnoreEnt = 0;
    iIgnoreEntNum = ENTITYNUM_NONE;
    iClipMask = 0x2801803;
    Scr_GetVector(0, vStart);
    Scr_GetVector(1u, vEnd);
    if (!Scr_GetInt(2))
        iClipMask &= ~CONTENTS_PLAYER;
    if (Scr_GetType(3) == 1 && Scr_GetPointerType(3) == 20)
    {
        pIgnoreEnt = Scr_GetEntity(3);
        iIgnoreEntNum = pIgnoreEnt->s.number;
    }
    G_SightTrace(&hitNum, vStart, vEnd, iIgnoreEntNum, iClipMask);
    Scr_AddBool(hitNum == 0);
}

void Scr_PhysicsTrace()
{
    float start[3]; // [esp+8h] [ebp-50h] BYREF
    float end[3]; // [esp+14h] [ebp-44h] BYREF
    float endpos[3]; // [esp+20h] [ebp-38h] BYREF
    trace_t trace; // [esp+2Ch] [ebp-2Ch] BYREF

    Scr_GetVector(0, start);
    Scr_GetVector(1u, end);
    G_TraceCapsule(&trace, start, (float *)vec3_origin, (float *)vec3_origin, end, ENTITYNUM_NONE, 0x820011);
    Vec3Lerp(start, end, trace.fraction, endpos);
    Scr_AddVector(endpos);
}

void Scr_PlayerPhysicsTrace()
{
    float start[3]; // [esp+8h] [ebp-50h] BYREF
    float end[3]; // [esp+14h] [ebp-44h] BYREF
    float endpos[3]; // [esp+20h] [ebp-38h] BYREF
    trace_t trace; // [esp+2Ch] [ebp-2Ch] BYREF

    Scr_GetVector(0, start);
    Scr_GetVector(1u, end);
    G_TraceCapsule(&trace, start, (float *)playerMins, (float *)playerMaxs, end, ENTITYNUM_NONE, 0x820011);
    Vec3Lerp(start, end, trace.fraction, endpos);
    Scr_AddVector(endpos);
}

void Scr_RandomInt()
{
    int32_t v0; // eax
    int32_t iMax; // [esp+0h] [ebp-4h]

    iMax = Scr_GetInt(0);
    if (iMax > 0)
    {
        v0 = irand(0, iMax);
        Scr_AddInt(v0);
    }
    else
    {
        Com_Printf(CON_CHANNEL_PARSERSCRIPT, "RandomInt parm: %d  ", iMax);
        Scr_Error("RandomInt parm must be positive integer.\n");
    }
}

void Scr_RandomFloat()
{
    float fMax; // [esp+8h] [ebp-4h]

    fMax = Scr_GetFloat(0);
    Scr_AddFloat(flrand(0.0, fMax));
}

void Scr_RandomIntRange()
{
    int32_t v0; // eax
    int32_t iMax; // [esp+0h] [ebp-8h]
    int32_t iMin; // [esp+4h] [ebp-4h]

    iMin = Scr_GetInt(0);
    iMax = Scr_GetInt(1);
    if (iMax <= iMin)
    {
        Com_Printf(CON_CHANNEL_PARSERSCRIPT, "RandomIntRange parms: %d %d ", iMin, iMax);
        Scr_Error("RandomIntRange range must be positive integer.\n");
    }
    v0 = irand(iMin, iMax);
    Scr_AddInt(v0);
}

void Scr_RandomFloatRange()
{
    float fMin; // [esp+10h] [ebp-8h]
    float fMax; // [esp+14h] [ebp-4h]

    fMin = Scr_GetFloat(0);
    fMax = Scr_GetFloat(1);
    if (fMin >= (double)fMax)
    {
        Com_Printf(
            CON_CHANNEL_PARSERSCRIPT,
            "Scr_RandomFloatRange parms: %d %d ",
            fMin, fMax
            //(uint32_t )COERCE_UNSIGNED_INT64(fMin),
            //(uint32_t )HIDWORD(COERCE_UNSIGNED_INT64(fMin))
        );
        Scr_Error("Scr_RandomFloatRange range must be positive float.\n");
    }
    Scr_AddFloat(flrand(fMin, fMax));
}

void GScr_sin()
{
    float v1; // [esp+8h] [ebp-4h]

    v1 = DEG2RAD( Scr_GetFloat(0) );
    Scr_AddFloat(sin(v1));
}

void GScr_cos()
{
    float v1; // [esp+8h] [ebp-4h]

    v1 = DEG2RAD( Scr_GetFloat(0) );
    Scr_AddFloat(cos(v1));
}

void GScr_tan()
{
    float v1; // [esp+10h] [ebp-Ch]
    float sinT; // [esp+14h] [ebp-8h]
    float cosT; // [esp+18h] [ebp-4h]

    v1 = DEG2RAD( Scr_GetFloat(0) );

    cosT = cos(v1);
    sinT = sin(v1);

    if (cosT == 0.0)
        Scr_Error("divide by 0");

    Scr_AddFloat(sinT / cosT);
}

void GScr_asin()
{
    const char *v0; // eax
    float v2; // [esp+Ch] [ebp-8h]
    float x; // [esp+10h] [ebp-4h]

    x = Scr_GetFloat(0);
    if (x < -1.0 || x > 1.0)
    {
        v0 = va("%g out of range", x);
        Scr_Error(v0);
    }
    v2 = asin(x);
    Scr_AddFloat(RAD2DEG( v2 ));
}

void GScr_acos()
{
    const char *v0; // eax
    float v2; // [esp+Ch] [ebp-8h]
    float x; // [esp+10h] [ebp-4h]

    x = Scr_GetFloat(0);
    if (x < -1.0 || x > 1.0)
    {
        v0 = va("%g out of range", x);
        Scr_Error(v0);
    }
    v2 = acos(x);
    Scr_AddFloat(RAD2DEG( v2 ));
}

void GScr_atan()
{
    float v1; // [esp+8h] [ebp-8h]
    float Float; // [esp+Ch] [ebp-4h]

    Float = Scr_GetFloat(0);
    v1 = atan(Float);
    Scr_AddFloat(RAD2DEG( v1 ));
}

void GScr_abs()
{
    float Float; // [esp+8h] [ebp-4h]

    Float = Scr_GetFloat(0);
    Scr_AddFloat(I_fabs(Float));
}

void GScr_min()
{
    float value; // [esp+4h] [ebp-10h]
    float v1; // [esp+8h] [ebp-Ch]
    float Float; // [esp+Ch] [ebp-8h]
    float v3; // [esp+10h] [ebp-4h]

    Float = Scr_GetFloat(0);
    v3 = Scr_GetFloat(1);
    v1 = v3 - Float;

    if (v1 < 0.0)
        value = v3;
    else
        value = Float;

    Scr_AddFloat(value);
}

void GScr_max()
{
    float value; // [esp+4h] [ebp-10h]
    float v1; // [esp+8h] [ebp-Ch]
    float Float; // [esp+Ch] [ebp-8h]
    float v3; // [esp+10h] [ebp-4h]

    Float = Scr_GetFloat(0);
    v3 = Scr_GetFloat(1);
    v1 = Float - v3;
    if (v1 < 0.0)
        value = v3;
    else
        value = Float;
    Scr_AddFloat(value);
}

void GScr_floor()
{
    float Float; // [esp+Ch] [ebp-4h]

    Float = Scr_GetFloat(0);
    Scr_AddFloat(floor(Float));
}

void GScr_ceil()
{
    float Float; // [esp+Ch] [ebp-4h]

    Float = Scr_GetFloat(0);
    Scr_AddFloat(ceil(Float));
}

void GScr_sqrt()
{
    VariableUnion value; // [esp+4h] [ebp-8h]
    float Float; // [esp+8h] [ebp-4h]

    Float = Scr_GetFloat(0);
    Scr_AddFloat(sqrt(Float));
}

void GScr_CastInt()
{
    VariableUnion v0; // eax
    double Float; // st7
    const char *TypeName; // eax
    int32_t Type; // [esp+0h] [ebp-4h]

    Type = Scr_GetType(0);
    switch (Type)
    {
    case 2:
        Scr_AddInt(atoi(Scr_GetString(0)));
        break;
    case 5:
        Float = Scr_GetFloat(0);
        Scr_AddInt((int)Float);
        break;
    case 6:
        v0.intValue = Scr_GetInt(0);
        Scr_AddInt(v0.intValue);
        break;
    default:
        TypeName = Scr_GetTypeName(0);
        Scr_ParamError(0, va("cannot cast %s to int", TypeName));
        break;
    }
}

void GScr_VectorFromLineToPoint()
{
    double v0; // st7
    float scale; // [esp+0h] [ebp-5Ch]
    float segmentB[3]; // [esp+Ch] [ebp-50h] BYREF
    float result[3]; // [esp+18h] [ebp-44h] BYREF
    float BA[3]; // [esp+24h] [ebp-38h] BYREF
    float PA[3]; // [esp+30h] [ebp-2Ch] BYREF
    float fraction; // [esp+3Ch] [ebp-20h]
    float segmentLengthSq; // [esp+40h] [ebp-1Ch]
    float segmentA[3]; // [esp+44h] [ebp-18h] BYREF
    float P[3]; // [esp+50h] [ebp-Ch] BYREF

    Scr_GetVector(0, segmentA);
    Scr_GetVector(1u, segmentB);
    Scr_GetVector(2u, P);
    Vec3Sub(segmentB, segmentA, BA);
    segmentLengthSq = Vec3LengthSq(BA);
    if (segmentLengthSq == 0.0)
        Scr_ParamError(0, "The two points on the line must be different from each other");
    Vec3Sub(P, segmentA, PA);
    v0 = Vec3Dot(BA, PA);
    fraction = v0 / segmentLengthSq;
    scale = -fraction;
    Vec3Mad(PA, scale, BA, result);
    Scr_AddVector(result);
}

void GScr_PointOnSegmentNearestToPoint()
{
    double v0; // st7
    float segmentB[3]; // [esp+Ch] [ebp-50h] BYREF
    float BA[3]; // [esp+18h] [ebp-44h] BYREF
    float PA[3]; // [esp+24h] [ebp-38h] BYREF
    float fraction; // [esp+30h] [ebp-2Ch]
    float segmentLengthSq; // [esp+34h] [ebp-28h]
    float segmentA[3]; // [esp+38h] [ebp-24h] BYREF
    float P[3]; // [esp+44h] [ebp-18h] BYREF
    float nearPoint[3]; // [esp+50h] [ebp-Ch] BYREF

    Scr_GetVector(0, segmentA);
    Scr_GetVector(1u, segmentB);
    Scr_GetVector(2u, P);
    Vec3Sub(segmentB, segmentA, BA);
    segmentLengthSq = Vec3LengthSq(BA);
    if (segmentLengthSq == 0.0)
        Scr_ParamError(0, "Line segment must not have zero length");
    Vec3Sub(P, segmentA, PA);
    v0 = Vec3Dot(BA, PA);
    fraction = v0 / segmentLengthSq;
    if (fraction >= 0.0)
    {
        if (fraction <= 1.0)
        {
            Vec3Mad(segmentA, fraction, BA, nearPoint);
            Scr_AddVector(nearPoint);
        }
        else
        {
            Scr_AddVector(segmentB);
        }
    }
    else
    {
        Scr_AddVector(segmentA);
    }
}

void Scr_Distance()
{
    float diff[3]; // [esp+8h] [ebp-24h] BYREF
    float v0[3]; // [esp+14h] [ebp-18h] BYREF
    float v1[3]; // [esp+20h] [ebp-Ch] BYREF

    Scr_GetVector(0, v0);
    Scr_GetVector(1u, v1);
    Vec3Sub(v1, v0, diff);
    Scr_AddFloat(Vec3Length(diff));
}

void Scr_Distance2D()
{
    float v0[3]; // [esp+4h] [ebp-18h] BYREF
    float v1[3]; // [esp+10h] [ebp-Ch] BYREF

    Scr_GetVector(0, v0);
    Scr_GetVector(1u, v1);
    Scr_AddFloat(Vec2Distance(v0, v1));
}

void Scr_DistanceSquared()
{
    float diff[3]; // [esp+4h] [ebp-24h] BYREF
    float v0[3]; // [esp+10h] [ebp-18h] BYREF
    float v1[3]; // [esp+1Ch] [ebp-Ch] BYREF

    Scr_GetVector(0, v0);
    Scr_GetVector(1u, v1);
    Vec3Sub(v1, v0, diff);
    Scr_AddFloat(Vec3LengthSq(diff));
}

void Scr_Length()
{
    float v[3]; // [esp+8h] [ebp-Ch] BYREF

    Scr_GetVector(0, v);
    Scr_AddFloat(Vec3Length(v));
}

void Scr_LengthSquared()
{
    float v[3]; // [esp+4h] [ebp-Ch] BYREF

    Scr_GetVector(0, v);
    Scr_AddFloat(Vec3LengthSq(v));
}

static void IW4Campaign_Squared()
{
    const float value = Scr_GetFloat(0);
    Scr_AddFloat(value * value);
}

static void IW4Campaign_Clamp()
{
    if (Scr_GetNumParam() != 3)
    {
        Scr_Error("clamp requires a value, lower bound, and upper bound");
        return;
    }

    float value = Scr_GetFloat(0);
    const float lower = Scr_GetFloat(1);
    const float upper = Scr_GetFloat(2);
    if (value < lower)
        value = lower;
    if (value > upper)
        value = upper;
    Scr_AddFloat(value);
}

static void IW4Campaign_AngleClamp()
{
    if (Scr_GetNumParam() != 1)
    {
        Scr_Error("angleclamp requires one angle");
        return;
    }

    Scr_AddFloat(AngleNormalize360(Scr_GetFloat(0)));
}

void Scr_Closer()
{
    float v[3]; // [esp+4h] [ebp-44h] BYREF
    float diff[3]; // [esp+10h] [ebp-38h] BYREF
    float fDistBSqrd; // [esp+1Ch] [ebp-2Ch]
    float vB[3]; // [esp+20h] [ebp-28h] BYREF
    float fDistASqrd; // [esp+2Ch] [ebp-1Ch]
    float vRef[3]; // [esp+30h] [ebp-18h] BYREF
    float vA[3]; // [esp+3Ch] [ebp-Ch] BYREF

    Scr_GetVector(0, vRef);
    Scr_GetVector(1u, vA);
    Scr_GetVector(2u, vB);
    Vec3Sub(vRef, vA, diff);
    fDistASqrd = Vec3LengthSq(diff);
    Vec3Sub(vRef, vB, v);
    fDistBSqrd = Vec3LengthSq(v);
    Scr_AddInt(fDistBSqrd > (double)fDistASqrd);
}

void Scr_VectorDot()
{
    float b[3]; // [esp+4h] [ebp-18h] BYREF
    float a[3]; // [esp+10h] [ebp-Ch] BYREF

    Scr_GetVector(0, a);
    Scr_GetVector(1u, b);
    Scr_AddFloat(Vec3Dot(a, b));
}

void Scr_VectorNormalize()
{
    float b[3]; // [esp+Ch] [ebp-18h] BYREF
    float a[3]; // [esp+18h] [ebp-Ch] BYREF

    if (Scr_GetNumParam() != 1)
        Scr_Error("wrong number of arguments to vectornormalize!");
    Scr_GetVector(0, a);
    b[0] = a[0];
    b[1] = a[1];
    b[2] = a[2];
    Vec3Normalize(b);
    Scr_AddVector(b);
}

void Scr_VectorToAngles()
{
    float angles[3]; // [esp+0h] [ebp-18h] BYREF
    float vec[3]; // [esp+Ch] [ebp-Ch] BYREF

    if (Scr_GetNumParam() != 1)
        Scr_Error("wrong number of arguments to vectortoangle!");
    Scr_GetVector(0, vec);
    vectoangles(vec, angles);
    Scr_AddVector(angles);
}

void Scr_VectorLerp()
{
    float from[3]; // [esp+8h] [ebp-28h] BYREF
    float result[3]; // [esp+14h] [ebp-1Ch] BYREF
    float fraction; // [esp+20h] [ebp-10h]
    float to[3]; // [esp+24h] [ebp-Ch] BYREF

    if (Scr_GetNumParam() != 3)
        Scr_Error("wrong number of arguments to vectorlerp");
    Scr_GetVector(0, from);
    Scr_GetVector(1u, to);
    fraction = Scr_GetFloat(2);
    Vec3Lerp(from, to, fraction, result);
    Scr_AddVector(result);
}

void Scr_AnglesToUp()
{
    float angles[3]; // [esp+0h] [ebp-18h] BYREF
    float up[3]; // [esp+Ch] [ebp-Ch] BYREF

    Scr_GetVector(0, angles);
    AngleVectors(angles, 0, 0, up);
    Scr_AddVector(up);
}

void Scr_AnglesToRight()
{
    float right[3]; // [esp+0h] [ebp-18h] BYREF
    float angles[3]; // [esp+Ch] [ebp-Ch] BYREF

    Scr_GetVector(0, angles);
    AngleVectors(angles, 0, right, 0);
    Scr_AddVector(right);
}

void Scr_AnglesToForward()
{
    float forward[3]; // [esp+0h] [ebp-18h] BYREF
    float angles[3]; // [esp+Ch] [ebp-Ch] BYREF

    Scr_GetVector(0, angles);
    AngleVectors(angles, forward, 0, 0);
    Scr_AddVector(forward);
}

void Scr_CombineAngles()
{
    float anglesfinal[3]; // [esp+0h] [ebp-90h] BYREF
    float axisB[3][3]; // [esp+Ch] [ebp-84h] BYREF
    float anglesA[3]; // [esp+30h] [ebp-60h] BYREF
    float axisA[3][3]; // [esp+3Ch] [ebp-54h] BYREF
    float anglesB[3]; // [esp+60h] [ebp-30h] BYREF
    float combinedaxis[3][3]; // [esp+6Ch] [ebp-24h] BYREF

    Scr_GetVector(0, anglesA);
    Scr_GetVector(1u, anglesB);
    AnglesToAxis(anglesA, axisA);
    AnglesToAxis(anglesB, axisB);
    MatrixMultiply(axisB, axisA, combinedaxis);
    AxisToAngles(combinedaxis, anglesfinal);
    Scr_AddVector(anglesfinal);
}

void Scr_IsSubStr()
{
    uint8_t *v0; // eax
    char* v1; // eax
    uint8_t *String; // [esp-4h] [ebp-4h]

    String = (uint8_t *)Scr_GetString(1);
    v0 = (uint8_t *)Scr_GetString(0);
    v1 = strstr((char*)v0, (char *)String);
    Scr_AddBool(v1 != 0);
}

void Scr_GetSubStr()
{
    VariableUnion v0; // [esp+0h] [ebp-424h]
    int32_t source; // [esp+4h] [ebp-420h]
    char c; // [esp+Bh] [ebp-419h]
    char tempString[1028]; // [esp+Ch] [ebp-418h] BYREF
    int32_t start; // [esp+414h] [ebp-10h]
    int32_t end; // [esp+418h] [ebp-Ch]
    int32_t dest; // [esp+41Ch] [ebp-8h]
    const char *s; // [esp+420h] [ebp-4h]

    s = Scr_GetString(0);
    start = Scr_GetInt(1);
    if (Scr_GetNumParam() < 3)
        v0.intValue = 0x7FFFFFFF;
    else
        v0.intValue = Scr_GetInt(2);
    end = v0.intValue;
    source = start;
    for (dest = 0; source < end; ++dest)
    {
        if (dest >= 1024)
            Scr_Error("string too long");
        c = s[source];
        if (!c)
            break;
        tempString[dest] = c;
        ++source;
    }
    tempString[dest] = 0;
    Scr_AddString(tempString);
}

void Scr_ToLower()
{
    char v0; // al
    char tempString[1028]; // [esp+4h] [ebp-410h] BYREF
    const char *s; // [esp+40Ch] [ebp-8h]
    int32_t i; // [esp+410h] [ebp-4h]

    s = Scr_GetString(0);
    i = 0;
    while (i < 1024)
    {
        v0 = tolower(*s);
        tempString[i] = v0;
        if (!v0)
        {
            Scr_AddString(tempString);
            return;
        }
        ++i;
        ++s;
    }
    Scr_Error("string too long");
}

void Scr_StrTok()
{
    int32_t source; // [esp+10h] [ebp-42Ch]
    char c; // [esp+17h] [ebp-425h]
    uint32_t  delimId; // [esp+18h] [ebp-424h]
    char tempString[1028]; // [esp+1Ch] [ebp-420h] BYREF
    const char *delim; // [esp+424h] [ebp-18h]
    int32_t dest; // [esp+428h] [ebp-14h]
    const char *s; // [esp+42Ch] [ebp-10h]
    size_t i; // [esp+430h] [ebp-Ch]
    size_t delimLen; // [esp+434h] [ebp-8h]
    uint32_t  sId; // [esp+438h] [ebp-4h]

    sId = Scr_GetConstString(0);
    delimId = Scr_GetConstString(1);
    s = SL_ConvertToString(sId);
    delim = SL_ConvertToString(delimId);
    SL_AddRefToString(sId);
    SL_AddRefToString(delimId);
    delimLen = strlen(delim);
    dest = 0;
    Scr_MakeArray();
    for (source = 0; ; ++source)
    {
        c = s[source];
        if (!c)
            break;
        for (i = 0; i < delimLen; ++i)
        {
            if (c == delim[i])
            {
                if (dest)
                {
                    tempString[dest] = 0;
                    Scr_AddString(tempString);
                    Scr_AddArray();
                    dest = 0;
                }
                goto LABEL_2;
            }
        }
        tempString[dest++] = c;
        if (dest >= 1024)
        {
            SL_RemoveRefToString(sId);
            SL_RemoveRefToString(delimId);
            Scr_Error("string too long");
        }
    LABEL_2:
        ;
    }
    if (dest)
    {
        tempString[dest] = 0;
        Scr_AddString(tempString);
        Scr_AddArray();
        dest = 0;
    }
    SL_RemoveRefToString(sId);
    SL_RemoveRefToString(delimId);
}

void Scr_MusicPlay()
{

    SV_GameSendServerCommand(-1, SV_CMD_RELIABLE, va("%c %s 1", 111, Scr_GetString(0)));
}

void Scr_MusicStop()
{
    uint32_t  NumParam; // [esp+0h] [ebp-18h]
    int32_t fadeTime; // [esp+14h] [ebp-4h]

    NumParam = Scr_GetNumParam();
    if (NumParam)
    {
        if (NumParam != 1)
        {
            Scr_Error(va("USAGE: musicStop([fadetime]);\n"));
            return;
        }
        fadeTime = SnapFloatToInt(Scr_GetFloat(0) * 1000.0f);
    }
    else
    {
        fadeTime = 0;
    }
    if (fadeTime < 0)
    {
        Scr_Error(va("musicStop: fade time must be >= 0\n"));
    }
    SV_GameSendServerCommand(-1, SV_CMD_RELIABLE, va("%c %i", 112, fadeTime));
}

void Scr_SoundFade()
{
    float fTargetVol; // [esp+Ch] [ebp-8h]
    int32_t iFadeTime; // [esp+10h] [ebp-4h]

    fTargetVol = Scr_GetFloat(0);
    if (Scr_GetNumParam() <= 1)
        iFadeTime = 0;
    else
        iFadeTime = SnapFloatToInt(Scr_GetFloat(1) * 1000.0);

    SV_GameSendServerCommand(-1, SV_CMD_RELIABLE, va("%c %f %i\n", 113, fTargetVol, iFadeTime));
}

void __cdecl Scr_ErrorOnDefaultAsset(XAssetType type, const char *assetName)
{
    const char *XAssetTypeName; // eax
    const char *v3; // eax

    DB_FindXAssetHeader(type, assetName);
    if (DB_IsXAssetDefault(type, assetName))
    {
        XAssetTypeName = DB_GetXAssetTypeName(type);
        v3 = va("precache %s '%s' failed", XAssetTypeName, assetName);
        Scr_NeverTerminalError(v3);
    }
}

static bool Scr_IsCampaignPrecacheSession()
{
    const char *mapName = Dvar_GetString("mapname");
    return Com_IsIW3CampaignCoopMap(mapName)
        || DB_IsT4CampaignSession()
        || DB_IsIW4CampaignSession();
}

int32_t Scr_PrecacheModel()
{
    const char *modelName; // [esp+4h] [ebp-4h]

    const bool campaignPrecache = Scr_IsCampaignPrecacheSession();
    if (!level.initializing && !campaignPrecache)
        Scr_Error("precacheModel must be called before any wait statements in the gametype or level script\n");
    modelName = Scr_GetString(0);
    if (!*modelName)
        Scr_ParamError(0, "Model name string is empty");
    if (IsFastFileLoad())
    {
        if (DB_IsIW4CampaignSession() && DB_IW4OatHasXModel(modelName))
        {
            const int wasInitializing = level.initializing;
            level.initializing = 1;
            const int modelIndex = G_ModelIndex((char *)modelName);
            level.initializing = wasInitializing;
            return modelIndex;
        }
        Scr_ErrorOnDefaultAsset(ASSET_TYPE_XMODEL, modelName);
    }
    const bool traceIw4Model = DB_IsIW4WorldSession();
    if (traceIw4Model)
        Com_Printf(CON_CHANNEL_SERVER, "IW4 model precache: resolving '%s'.\n", modelName);
    const int wasInitializing = level.initializing;
    if (campaignPrecache)
        level.initializing = 1;
    const int modelIndex = G_ModelIndex((char*)modelName);
    level.initializing = wasInitializing;
    if (traceIw4Model)
        Com_Printf(CON_CHANNEL_SERVER, "IW4 model precache: '%s' resolved to %d.\n", modelName, modelIndex);
    return modelIndex;
}

void Scr_PrecacheShellShock()
{
    shellshock_parms_t *ShellshockParms; // eax
    const char *shellshockName; // [esp+0h] [ebp-8h]
    uint32_t  index; // [esp+4h] [ebp-4h]

    const bool campaignPrecache = Scr_IsCampaignPrecacheSession();
    if (!level.initializing && !campaignPrecache)
        Scr_Error("precacheShellShock must be called before any wait statements in the gametype or level script\n");
    const int wasInitializing = level.initializing;
    if (campaignPrecache)
        level.initializing = 1;
    shellshockName = Scr_GetString(0);
    const bool traceIw4Shellshock = DB_IsIW4WorldSession();
    if (traceIw4Shellshock)
        Com_Printf(CON_CHANNEL_SERVER, "IW4 shellshock precache: resolving '%s'.\n", shellshockName);
    index = G_ShellShockIndex((char*)shellshockName);
    if (!BG_LoadShellShockDvars(shellshockName))
        Com_Error(ERR_DROP, "Couldn't find shell shock %s -- see console", shellshockName);
    ShellshockParms = BG_GetShellshockParms(index);
    BG_SetShellShockParmsFromDvars(ShellshockParms);
    if (traceIw4Shellshock)
        Com_Printf(CON_CHANNEL_SERVER, "IW4 shellshock precache: '%s' resolved.\n", shellshockName);
    level.initializing = wasInitializing;
}

void Scr_PrecacheItem()
{
    const char *pszItemName; // [esp+4h] [ebp-4h]

    const bool campaignPrecache = Scr_IsCampaignPrecacheSession();
    if (!level.initializing && !campaignPrecache)
        Scr_Error("precacheItem must be called before any wait statements in the gametype or level script\n");

    const int wasInitializing = level.initializing;
    if (campaignPrecache)
        level.initializing = 1;

    pszItemName = Scr_GetString(0);

    const bool traceIw4Precache = DB_IsIW4WorldSession();
    if (traceIw4Precache)
        Com_Printf(CON_CHANNEL_SERVER, "IW4 weapon precache: resolving item '%s'.\n", pszItemName);
    const gitem_s *foundItem = G_FindItem(pszItemName, 0);
    if (traceIw4Precache)
        Com_Printf(CON_CHANNEL_SERVER, "IW4 weapon precache: item '%s' lookup returned %s.\n",
            pszItemName, foundItem ? "an item" : "no item");
    if (!foundItem)
    {
        if (DB_IsT4CoopSession() && DB_T4OatFindWeapon(pszItemName))
        {
            // For a native WaW weapon, precacheItem must make the gameplay
            // definition available to later weapon-field assignments and
            // loadout code, as the original script contract expects.
            if (!G_GetWeaponIndexForName(pszItemName))
                Scr_ParamError(0, va("could not load T4 weapon '%s'", pszItemName));
            level.initializing = wasInitializing;
            return;
        }
        Scr_ParamError(0, va("unknown item '%s'", pszItemName));
    }
    level.initializing = wasInitializing;
}

int32_t Scr_PrecacheShader()
{
    const char *shaderName; // [esp+0h] [ebp-4h]

    const bool campaignPrecache = Scr_IsCampaignPrecacheSession();
    if (!level.initializing && !campaignPrecache)
        Scr_Error("precacheShader must be called before any wait statements in the gametype or level script\n");

    const int wasInitializing = level.initializing;
    if (campaignPrecache)
        level.initializing = 1;

    shaderName = Scr_GetString(0);

    if (!*shaderName)
    {
#ifdef KISAK_NO_FASTFILES
        level.initializing = wasInitializing;
        return 0;
#else
        Scr_ParamError(0, "Shader name string is empty");
#endif
    }

    const int materialIndex = G_MaterialIndex(shaderName);
    level.initializing = wasInitializing;
    return materialIndex;
}

void Scr_PrecacheString()
{
    const char *result; // eax

    const bool campaignPrecache = Scr_IsCampaignPrecacheSession();
    if (!level.initializing && !campaignPrecache)
        Scr_Error("precacheString must be called before any wait statements in the gametype or level script\n");
    const int wasInitializing = level.initializing;
    if (campaignPrecache)
        level.initializing = 1;

    if (DB_IsIW4CampaignSession())
    {
        // Original CoD4 SP accepts ordinary script strings here, constructs
        // the complete message, then registers the localization key. MW2's
        // add_start passes strings such as "riverbank" through this path.
        char message[1024]{};
        Scr_ConstructMessageString(0, 0, "Precache String", message, sizeof(message));
        if (message[0])
            G_LocalizedStringIndex(message);
        level.initializing = wasInitializing;
        return;
    }

    result = Scr_GetIString(0);
    if (*result)
    {
        G_LocalizedStringIndex((char *)result);
    }
    level.initializing = wasInitializing;
}

void Scr_AmbientPlay()
{
    uint32_t  NumParam; // [esp+0h] [ebp-1Ch]
    int32_t iFadeTime; // [esp+14h] [ebp-8h]
    const char *pszAliasName; // [esp+18h] [ebp-4h]
    float volumeScale;

    iFadeTime = 0;
    volumeScale = 1.0f;
    NumParam = Scr_GetNumParam();
    if (NumParam < 1 || NumParam > 3)
    {
        Scr_Error(va("USAGE: ambientPlay(alias_name, <fadetime>, <volume_scale>);\n"));
        return;
    }
    if (NumParam >= 2)
        iFadeTime = SnapFloatToInt(Scr_GetFloat(1) * 1000.0f);
    if (NumParam == 3)
    {
        volumeScale = Scr_GetFloat(2);
        if (!std::isfinite(volumeScale) || volumeScale < 0.0f)
            Scr_ParamError(2, "ambientPlay volume_scale must be finite and nonnegative");
    }
    pszAliasName = Scr_GetString(0);
    if (!*pszAliasName)
    {
        Scr_Error(va("ambientPlay: alias name cannot be the empty string... use stop or fade version\n"));
    }
    if (iFadeTime < 0)
    {
        Scr_Error(va("ambientPlay: fade time must be >= 0\n"));
    }
    SV_SetConfigstring(CS_AMBIENT,
        va("n\\%s\\t\\%i\\v\\%.9g", pszAliasName, iFadeTime + level.time, volumeScale));
}

void Scr_AmbientStop()
{
    const char *v0; // eax
    const char *v1; // eax
    char *v2; // eax
    uint32_t  NumParam; // [esp+0h] [ebp-18h]
    int32_t iFadeTime; // [esp+14h] [ebp-4h]

    NumParam = Scr_GetNumParam();
    if (NumParam)
    {
        if (NumParam != 1)
        {
            v0 = va("USAGE: ambientStop(<fadetime>);\n");
            Scr_Error(v0);
            return;
        }
        iFadeTime = SnapFloatToInt(Scr_GetFloat(0) * 1000.0f);
    }
    else
    {
        iFadeTime = 0;
    }
    if (iFadeTime < 0)
    {
        v1 = va("ambientStop: fade time must be >= 0\n");
        Scr_Error(v1);
    }
    v2 = va("t\\%i", iFadeTime + level.time);
    SV_SetConfigstring(CS_AMBIENT, v2);
}

void Scr_GrenadeExplosionEffect()
{
    uint8_t v0; // al
    int32_t result; // eax
    float vDir[3]; // [esp+0h] [ebp-60h] BYREF
    float vOrg[3]; // [esp+Ch] [ebp-54h] BYREF
    float vEnd[3]; // [esp+18h] [ebp-48h] BYREF
    trace_t trace; // [esp+24h] [ebp-3Ch] BYREF
    gentity_s *pEnt; // [esp+50h] [ebp-10h]
    float vPos[3]; // [esp+54h] [ebp-Ch] BYREF

    Scr_GetVector(0, vOrg);
    vPos[0] = vOrg[0];
    vPos[1] = vOrg[1];
    vPos[2] = vOrg[2] + 1.0;
    pEnt = G_TempEntity(vPos, 45);
    vDir[0] = 0.0;
    vDir[1] = 0.0;
    vDir[2] = 1.0;
    v0 = DirToByte(vDir);
    pEnt->s.eventParm = v0;
    vEnd[0] = vPos[0];
    vEnd[1] = vPos[1];
    vEnd[2] = vPos[2] - 17.0;
    G_TraceCapsule(&trace, vPos, (float *)vec3_origin, (float *)vec3_origin, vEnd, ENTITYNUM_NONE, 2065);
    result = SURF_TYPEINDEX(trace.surfaceFlags);
    pEnt->s.surfType = result;
}

void GScr_RadiusDamage()
{
    GScr_RadiusDamageInternal(0);
}

void __cdecl GScr_RadiusDamageInternal(gentity_s *inflictor)
{
    gentity_s *attacker; // [esp+20h] [ebp-24h]
    meansOfDeath_t mod; // [esp+24h] [ebp-20h]
    float max_damage; // [esp+28h] [ebp-1Ch]
    float origin[3]; // [esp+2Ch] [ebp-18h] BYREF
    float range; // [esp+38h] [ebp-Ch]
    int32_t weapon; // [esp+3Ch] [ebp-8h]
    float min_damage; // [esp+40h] [ebp-4h]

    Scr_GetVector(0, origin);
    range = Scr_GetFloat(1);
    max_damage = Scr_GetFloat(2);
    min_damage = Scr_GetFloat(3);
    attacker = &g_entities[ENTITYNUM_WORLD];
    if (Scr_GetNumParam() > 4 && Scr_GetType(4))
        attacker = Scr_GetEntity(4);
    mod = MOD_EXPLOSIVE;
    if (Scr_GetNumParam() > 5 && Scr_GetType(5))
        mod = (meansOfDeath_t)G_MeansOfDeathFromScriptParam(5);
    weapon = -1;
    if (Scr_GetNumParam() > 6 && Scr_GetType(6))
    {
        weapon = G_GetWeaponIndexForName(Scr_GetString(6));
    }
    level.bPlayerIgnoreRadiusDamage = level.bPlayerIgnoreRadiusDamageLatched;
    G_RadiusDamage(origin, inflictor, attacker, max_damage, min_damage, range, 1.0, 0, inflictor, mod, weapon);
    level.bPlayerIgnoreRadiusDamage = 0;
}

void __cdecl GScr_EntityRadiusDamage(scr_entref_t entref)
{
    gentity_s *ent; // [esp+0h] [ebp-4h]

    ent = GetEntity(entref);
    GScr_RadiusDamageInternal(ent);
}

void __cdecl GScr_Detonate(scr_entref_t entref)
{
    gentity_s *ent; // [esp+0h] [ebp-Ch]
    WeaponDef *weapDef; // [esp+4h] [ebp-8h]
    gentity_s *player; // [esp+8h] [ebp-4h]

    ent = GetEntity(entref);
    weapDef = BG_GetWeaponDef(ent->s.weapon);
    if (ent->s.eType != ET_MISSILE || !weapDef || weapDef->weapType != WEAPTYPE_GRENADE)
        Scr_ObjectError("entity is not a grenade");
    if (Scr_GetNumParam())
    {
        if (Scr_GetType(0))
        {
            player = Scr_GetEntity(0);
            if (!player->client)
                Scr_ParamError(0, "Entity is not a player");
            ent->parent.setEnt(player);
        }
        else
        {
            ent->parent.setEnt(&g_entities[ENTITYNUM_WORLD]);
        }
    }
    G_ExplodeMissile(ent);
}

int GScr_SetPlayerIgnoreRadiusDamage()
{
    const int result = Scr_GetInt(0);
    level.bPlayerIgnoreRadiusDamageLatched = result;
    return result;
}

void __cdecl GScr_DamageConeTrace(scr_entref_t entref)
{
    GScr_DamageConeTraceInternal(entref, 0x802011);
}

void __cdecl GScr_DamageConeTraceInternal(scr_entref_t entref, int32_t contentMask)
{
    float damageOrigin[3]; // [esp+Ch] [ebp-18h] BYREF
    gentity_s *ignoreEnt; // [esp+18h] [ebp-Ch]
    float damageAmount; // [esp+1Ch] [ebp-8h]
    gentity_s *ent; // [esp+20h] [ebp-4h]

    ent = GetEntity(entref);
    ignoreEnt = 0;
    if (Scr_GetNumParam())
        ignoreEnt = Scr_GetEntity(1);
    Scr_GetVector(0, damageOrigin);
    damageAmount = CanDamage(ent, ignoreEnt, damageOrigin, 1.0, 0, contentMask);
    Scr_AddFloat(damageAmount);
}

void __cdecl GScr_SightConeTrace(scr_entref_t entref)
{
    GScr_DamageConeTraceInternal(entref, 2049);
}

void GScr_GetMoveDelta()
{
    const XAnim_s *Anims; // eax
    uint32_t  index; // [esp-Ch] [ebp-3Ch]
    float time1; // [esp+0h] [ebp-30h]
    float time2; // [esp+4h] [ebp-2Ch]
    uint32_t  NumParam; // [esp+8h] [ebp-28h]
    float trans[3]; // [esp+10h] [ebp-20h] BYREF
    float endTime; // [esp+1Ch] [ebp-14h]
    float startTime; // [esp+20h] [ebp-10h]
    float rot[2]; // [esp+24h] [ebp-Ch] BYREF
    scr_anim_s anim; // [esp+2Ch] [ebp-4h]

    startTime = 0.0;
    endTime = 1.0;
    NumParam = Scr_GetNumParam();
    if (NumParam != 1)
    {
        if (NumParam != 2)
        {
            endTime = Scr_GetFloat(2);
            if (endTime < 0.0 || endTime > 1.0)
                Scr_ParamError(2u, "end time must be between 0 and 1");
        }
        startTime = Scr_GetFloat(1);
        if (startTime < 0.0 || startTime > 1.0)
            Scr_ParamError(1u, "start time must be between 0 and 1");
    }
    anim = Scr_GetAnim(0, 0);
    time2 = endTime;
    time1 = startTime;
    index = anim.index;
    Anims = Scr_GetAnims(anim.tree);
    XAnimGetRelDelta(Anims, index, rot, trans, time1, time2);
    Scr_AddVector(trans);
}

void GScr_GetAngleDelta()
{
    const XAnim_s *Anims; // eax
    uint32_t  index; // [esp-Ch] [ebp-3Ch]
    float time1; // [esp+0h] [ebp-30h]
    float time2; // [esp+4h] [ebp-2Ch]
    VariableUnion time2a; // [esp+4h] [ebp-2Ch]
    uint32_t  NumParam; // [esp+8h] [ebp-28h]
    float trans[3]; // [esp+10h] [ebp-20h] BYREF
    float endTime; // [esp+1Ch] [ebp-14h]
    float startTime; // [esp+20h] [ebp-10h]
    float rot[2]; // [esp+24h] [ebp-Ch] BYREF
    scr_anim_s anim; // [esp+2Ch] [ebp-4h]

    startTime = 0.0;
    endTime = 1.0;
    NumParam = Scr_GetNumParam();
    if (NumParam != 1)
    {
        if (NumParam != 2)
        {
            endTime = Scr_GetFloat(2);
            if (endTime < 0.0 || endTime > 1.0)
                Scr_ParamError(2u, "end time must be between 0 and 1");
        }
        startTime = Scr_GetFloat(1);
        if (startTime < 0.0 || startTime > 1.0)
            Scr_ParamError(1u, "start time must be between 0 and 1");
    }
    anim = Scr_GetAnim(0, 0);
    time2 = endTime;
    time1 = startTime;
    index = anim.index;
    Anims = Scr_GetAnims(anim.tree);
    XAnimGetRelDelta(Anims, index, rot, trans, time1, time2);
    Scr_AddFloat(RotationToYaw(rot));
}

void GScr_GetNorthYaw()
{
    char northYawString[32]; // [esp+8h] [ebp-24h] BYREF

    SV_GetConfigstring(CS_NORTHYAW, northYawString, 32);
    Scr_AddFloat(atof(northYawString));
}

static bool GScr_UsesExtendedCampaignEffects()
{
#if defined(KISAK_T4_ACTOR_RUNTIME)
    return DB_IsIW3CampaignSession() || DB_IsIW4CampaignSession() || DB_IsT4CoopSession();
#else
    return false;
#endif
}

static bool GScr_IsValidEffectIndex(int fxId)
{
#if defined(KISAK_T4_ACTOR_RUNTIME)
    return fxId > 0 && fxId < (GScr_UsesExtendedCampaignEffects()
        ? CS_EFFECT_INDEX_COUNT : CS_EFFECT_NAMES_COUNT);
#else
    return fxId > 0 && fxId < CS_EFFECT_NAMES_COUNT;
#endif
}

static char *GScr_FxTagConfigStringName(int fxId, const char *tagName)
{
    return fxId < 100 ? va("%02d%s", fxId, tagName) : va("%03d:%s", fxId, tagName);
}

#if defined(KISAK_UNIFIED_T5_PROVIDER)
static uint32_t T5DvarHash(const char *text)
{
    uint32_t hash=5381;
    for(;*text;++text)
    {
        const unsigned char c=static_cast<unsigned char>(*text);
        hash=hash*33u+static_cast<unsigned char>(tolower(c));
    }
    return hash;
}

static std::unordered_map<uint32_t,std::string> s_t5HashNames;
static thread_local uint32_t s_t5LookupHash;
static thread_local const char *s_t5LookupName;
static thread_local bool s_t5LookupCollision;
static void __cdecl T5FindDvarHash(const char *name)
{
    if(T5DvarHash(name)!=s_t5LookupHash) return;
    if(s_t5LookupName && _stricmp(s_t5LookupName,name)) s_t5LookupCollision=true;
    else s_t5LookupName=name;
}

static const char *T5DvarName(int index)
{
    if(Scr_GetType(index)!=VAR_INTEGER) return Scr_GetString(index);
    const uint32_t hash=static_cast<uint32_t>(Scr_GetInt(index));
    const auto known=s_t5HashNames.find(hash);
    if(known!=s_t5HashNames.end() && Dvar_FindVar(known->second.c_str())) return known->second.c_str();
    s_t5LookupHash=hash; s_t5LookupName=nullptr; s_t5LookupCollision=false;
    Dvar_ForEachName(T5FindDvarHash);
    if(s_t5LookupCollision) Scr_Error("Ambiguous T5 dvar hash");
    if(s_t5LookupName) return s_t5LookupName;
    if(known!=s_t5HashNames.end()) return known->second.c_str();
    Scr_Error("Unknown T5 dvar hash");
    return "";
}

void Scr_T5Hash()
{
    const char *name=Scr_GetString(0);
    const uint32_t hash=T5DvarHash(name);
    const auto [it,inserted]=s_t5HashNames.emplace(hash,name);
    if(!inserted && _stricmp(it->second.c_str(),name)) Scr_Error("Conflicting T5 hash literals");
    Scr_AddInt(static_cast<int32_t>(hash));
}

void Scr_T5GetDvar() { Scr_AddString(Dvar_GetVariantString(T5DvarName(0))); }
void Scr_T5GetDvarInt() { Scr_AddInt(atoi(Dvar_GetVariantString(T5DvarName(0)))); }
void Scr_T5GetDvarFloat() { Scr_AddFloat(static_cast<float>(atof(Dvar_GetVariantString(T5DvarName(0))))); }
void Scr_T5SetDvar() { GScr_SetDvarNamed(T5DvarName(0)); }

void Scr_T5LoadFX()
{
    const char *path=Scr_GetString(0);
    const auto world=T5GameplaySession::Snapshot();
    std::string error;
    const int id=world && path ? world->RegisterScriptEffect(path,error) : 0;
    if(!id)
    {
        const std::string message="T5 native effect '"+std::string(path?path:"<null>")+"' could not be resolved: "+error;
        Scr_Error(message.c_str());
    }
    Scr_AddInt(id);
}
#endif

void Scr_LoadFX()
{
    const char *filename; // [esp+0h] [ebp-8h]
    int32_t id; // [esp+4h] [ebp-4h]

    filename = Scr_GetString(0);
    if (!I_strncmp(filename, "fx/", 3))
        Scr_ParamError(0, "effect name should start after the 'fx' folder.");
    if (Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname")) && !level.initializing)
    {
        if (IsFastFileLoad())
            Scr_ErrorOnDefaultAsset(ASSET_TYPE_FX, filename);
        const int wasInitializing = level.initializing;
        level.initializing = 1;
        id = G_EffectIndex((char*)filename);
        level.initializing = wasInitializing;
    }
    else
    {
        id = G_EffectIndex((char*)filename);
    }
    if (!id && !level.initializing)
        Scr_Error("loadFx must be called before any wait statements in the level script, or on an already loaded effect\n");
    Scr_AddInt(id);
}

void Scr_PlayFX()
{
    float pos[3]; // [esp+18h] [ebp-40h] BYREF
    int32_t numParams; // [esp+24h] [ebp-34h]
    int32_t fxId; // [esp+28h] [ebp-30h]
    gentity_s *ent; // [esp+2Ch] [ebp-2Ch]
    float axis[3][3]; // [esp+30h] [ebp-28h] BYREF
    float vecLength; // [esp+54h] [ebp-4h]

    numParams = Scr_GetNumParam();
    if (numParams < 2 || numParams > 4)
        Scr_Error("Incorrect number of parameters");
    fxId = Scr_GetInt(0);
    if(fxId<0) Scr_Error("T5 native effect playback is not available through the IW3 effect service");
    Scr_GetVector(1u, pos);
    ent = G_TempEntity(pos, EV_PLAY_FX);
    iassert(ent->s.lerp.apos.trType == TR_STATIONARY);
    ent->s.eventParm = (uint8_t)fxId;
    if (numParams == 2)
    {
        Scr_SetFxAngles(0, axis, ent->s.lerp.apos.trBase);
    }
    else
    {
        if (numParams != 3 && numParams != 4)
            MyAssertHandler(
                ".\\game_mp\\g_scr_main_mp.cpp",
                4365,
                1,
                "%s\n\t(numParams) = %i",
                "(numParams == 3 || numParams == 4)",
                numParams);
        Scr_GetVector(2u, axis[0]);
        vecLength = Vec3Normalize(axis[0]);
        if (vecLength == 0.0)
            Scr_FxParamError(2u, "playFx called with (0 0 0) forward direction", fxId);
        if (numParams == 3)
        {
            Scr_SetFxAngles(1u, axis, ent->s.lerp.apos.trBase);
        }
        else
        {
            if (numParams != 4)
                MyAssertHandler(
                    ".\\game_mp\\g_scr_main_mp.cpp",
                    4378,
                    1,
                    "%s\n\t(numParams) = %i",
                    "(numParams == 4)",
                    numParams);
            Scr_GetVector(3u, axis[2]);
            vecLength = Vec3Normalize(axis[2]);
            if (vecLength == 0.0)
                Scr_FxParamError(3u, "playFx called with (0 0 0) up direction", fxId);
            Scr_SetFxAngles(2u, axis, ent->s.lerp.apos.trBase);
        }
    }
}

void __cdecl Scr_SetFxAngles(uint32_t  givenAxisCount, float (*axis)[3], float *angles)
{
    const char *v3; // eax
    float scale; // [esp+0h] [ebp-20h]
    float dot; // [esp+1Ch] [ebp-4h]

    if (givenAxisCount > 2)
        MyAssertHandler(
            ".\\game_mp\\g_scr_main_mp.cpp",
            4284,
            0,
            "givenAxisCount not in [0, 2]\n\t%i not in [%i, %i]",
            givenAxisCount,
            0,
            2);
    if (givenAxisCount == 1)
    {
        vectoangles((const float *)axis, angles);
    }
    else if (givenAxisCount == 2)
    {
        dot = Vec3Dot((const float *)axis, &(*axis)[6]);
        scale = -dot;
        Vec3Mad(&(*axis)[6], scale, (const float *)axis, &(*axis)[6]);
        if (Vec3Normalize(&(*axis)[6]) == 0.0)
        {
            v3 = va("forward and up vectors are the same direction or exact opposite directions");
            Scr_Error(v3);
        }
        Vec3Cross(&(*axis)[6], (const float *)axis, &(*axis)[3]);
        AxisToAngles(*(const mat3x3*)axis, angles);
    }
    else
    {
        *angles = 270.0;
        angles[1] = 0.0;
        angles[2] = 0.0;
    }
}

void __cdecl Scr_FxParamError(uint32_t  paramIndex, const char *errorString, int32_t fxId)
{
    const char *v3; // eax
    char fxName[1028]; // [esp+0h] [ebp-408h] BYREF

    if (!errorString)
        MyAssertHandler(".\\game_mp\\g_scr_main_mp.cpp", 4328, 0, "%s", "errorString");
    if (fxId)
        SV_GetConfigstring(CS_EffectConfigString(fxId), fxName, 1024);
    else
        strcpy(fxName, "not successfully loaded");
    v3 = va("%s (effect = %s)\n", errorString, fxName);
    Scr_ParamError(paramIndex, v3);
}

void Scr_PlayFXOnTag()
{
    int32_t fxId; // [esp+0h] [ebp-10h]
    gentity_s *ent; // [esp+4h] [ebp-Ch]
    uint32_t  tag; // [esp+8h] [ebp-8h]
    int32_t csIndex; // [esp+Ch] [ebp-4h]

    if (Scr_GetNumParam() != 3)
        Scr_Error("Incorrect number of parameters");
    fxId = Scr_GetInt(0);
    if (!GScr_IsValidEffectIndex(fxId))
    {
        Scr_ParamError(0, va("effect id %i is invalid\n", fxId));
    }
    ent = Scr_GetEntity(1);
    if (!ent->model)
        Scr_ParamError(1u, "cannot play fx on entity with no model");
    tag = Scr_GetConstLowercaseString(2);
    if (strchr(SL_ConvertToString(tag), '"'))
        Scr_ParamError(2u, "cannot use \" characters in tag names\n");
    if (SV_DObjGetBoneIndex(ent, tag) < 0)
    {
        SV_DObjDumpInfo(ent);
        Scr_ParamError(2u, va("tag '%s' does not exist on entity with model '%s'", SL_ConvertToString(tag), SL_ConvertToString(G_ModelName(ent->model))));
    }
    csIndex = G_FindConfigstringIndex(
        GScr_FxTagConfigStringName(fxId, SL_ConvertToString(tag)),
        CS_EFFECT_TAGS,
        CS_EFFECT_TAGS_COUNT,
        1,
        0);
    if (csIndex <= 0 || csIndex >= CS_EFFECT_TAGS_COUNT)
        MyAssertHandler(".\\game_mp\\g_scr_main_mp.cpp", 4421, 0, "%s", "csIndex > 0 && csIndex < MAX_EFFECT_TAGS");
    G_AddEvent(ent, EV_PLAY_FX_ON_TAG, csIndex);
}

void Scr_PlayLoopedFX()
{
    uint32_t  NumParam; // [esp+0h] [ebp-70h]
    float pos[3]; // [esp+2Ch] [ebp-44h] BYREF
    int32_t fxId; // [esp+38h] [ebp-38h]
    int32_t repeat; // [esp+3Ch] [ebp-34h]
    gentity_s *ent; // [esp+40h] [ebp-30h]
    int32_t givenAxisCount; // [esp+44h] [ebp-2Ch]
    float axis[3][3]; // [esp+48h] [ebp-28h] BYREF
    float cullDist; // [esp+6Ch] [ebp-4h]

    if (Scr_GetNumParam() < 3 || Scr_GetNumParam() > 6)
        Scr_Error("Incorrect number of parameters");
    givenAxisCount = 0;
    cullDist = 0.0;
    fxId = Scr_GetInt(0);
    NumParam = Scr_GetNumParam();
    if (NumParam != 4)
    {
        if (NumParam != 5)
        {
            if (NumParam != 6)
                goto LABEL_13;
            ++givenAxisCount;
            Scr_GetVector(5u, axis[2]);
            if (Vec3Normalize(axis[2]) == 0.0)
                Scr_FxParamError(5u, "playLoopedFx called with (0 0 0) up direction", fxId);
        }
        Scr_GetVector(4u, axis[0]);
        if (Vec3Normalize(axis[0]) == 0.0)
            Scr_FxParamError(4u, "playLoopedFx called with (0 0 0) forward direction", fxId);
        ++givenAxisCount;
    }
    cullDist = Scr_GetFloat(3);
LABEL_13:
    Scr_GetVector(2u, pos);
    repeat = SnapFloatToInt(Scr_GetFloat(1) * 1000.0f);
    if (repeat <= 0)
        Scr_FxParamError(1u, "playLoopedFx called with repeat < 0.001 seconds", fxId);
    ent = G_Spawn();
    ent->s.eType = ET_LOOP_FX;
    ent->r.svFlags |= 8u;
    ent->s.un1.scale = (uint8_t)fxId;
    if (ent->s.un1.scale != fxId)
        MyAssertHandler(".\\game_mp\\g_scr_main_mp.cpp", 4471, 0, "%s", "ent->s.un1.eventParm2 == fxId");
    G_SetOrigin(ent, pos);
    Scr_SetFxAngles(givenAxisCount, axis, ent->s.lerp.apos.trBase);
    ent->s.lerp.u.loopFx.cullDist = cullDist;
    ent->s.lerp.u.loopFx.period = repeat;
    SV_LinkEntity(ent);
    Scr_AddEntity(ent);
}

void Scr_SpawnFX()
{
    uint32_t  NumParam; // [esp+0h] [ebp-58h]
    float pos[3]; // [esp+1Ch] [ebp-3Ch] BYREF
    int32_t fxId; // [esp+28h] [ebp-30h]
    gentity_s *ent; // [esp+2Ch] [ebp-2Ch]
    int32_t givenAxisCount; // [esp+30h] [ebp-28h]
    float axis[3][3]; // [esp+34h] [ebp-24h] BYREF

    if (Scr_GetNumParam() < 2 || Scr_GetNumParam() > 4)
        Scr_Error("Incorrect number of parameters");
    givenAxisCount = 0;
    fxId = Scr_GetInt(0);
    NumParam = Scr_GetNumParam();
    if (NumParam != 3)
    {
        if (NumParam != 4)
            goto LABEL_12;
        Scr_GetVector(3u, axis[2]);
        if (Vec3Normalize(axis[2]) == 0.0)
            Scr_FxParamError(3u, "spawnFx called with (0 0 0) up direction", fxId);
        ++givenAxisCount;
    }
    Scr_GetVector(2u, axis[0]);
    if (Vec3Normalize(axis[0]) == 0.0)
        Scr_FxParamError(2u, "spawnFx called with (0 0 0) forward direction", fxId);
    ++givenAxisCount;
LABEL_12:
    Scr_GetVector(1u, pos);
    ent = G_Spawn();
    ent->s.eType = ET_FX;
    ent->r.svFlags |= 8u;
    ent->s.un1.scale = (uint8_t)fxId;
    if (ent->s.un1.scale != fxId)
        MyAssertHandler(
            ".\\game_mp\\g_scr_main_mp.cpp",
            4518,
            0,
            "ent->s.un1.eventParm2 == fxId\n\t%i, %i",
            ent->s.un1.scale,
            fxId);
    G_SetOrigin(ent, pos);
    Scr_SetFxAngles(givenAxisCount, axis, ent->s.lerp.apos.trBase);
    if (ent->s.time2)
        MyAssertHandler(
            ".\\game_mp\\g_scr_main_mp.cpp",
            4521,
            1,
            "%s\n\t(ent->s.time2) = %i",
            "(ent->s.time2 == 0)",
            ent->s.time2);
    SV_LinkEntity(ent);
    Scr_AddEntity(ent);
}

void Scr_TriggerFX()
{
    int32_t result; // eax
    gentity_s *ent; // [esp+14h] [ebp-4h]

    if (!Scr_GetNumParam() || Scr_GetNumParam() > 2)
        Scr_Error("Incorrect number of parameters");
    ent = Scr_GetEntity(0);
    if (!ent)
        MyAssertHandler(".\\game_mp\\g_scr_main_mp.cpp", 4537, 0, "%s", "ent");
    if (ent->s.eType != ET_FX)
        Scr_ParamError(0, "entity wasn't created with 'newFx'");
    result = Scr_GetNumParam();
    if (result == 2)
    {
        result = SnapFloatToInt(Scr_GetFloat(1) * 1000.0f);
        ent->s.time2 = result;
    }
    else
    {
        ent->s.time2 = level.time;
    }
}

void Scr_PhysicsExplosionSphere()
{
    double Float; // st7
    gentity_s *result; // eax
    float pos[3]; // [esp+8h] [ebp-10h] BYREF
    gentity_s *ent; // [esp+14h] [ebp-4h]

    if (Scr_GetNumParam() != 4)
        Scr_Error("Incorrect number of parameters");
    Scr_GetVector(0, pos);
    ent = G_TempEntity(pos, EV_PHYS_EXPLOSION_SPHERE);
    if (DB_IsIW4CampaignSession())
    {
        // IW4 destructible scripts calculate the outer radius as a float
        // (for example range *= .99) before calling this native. The event
        // stores that radius as an integer, so preserve the engine's numeric
        // coercion at this provider boundary instead of rejecting VAR_FLOAT.
        const float outerRadius = Scr_GetFloat(1);
        if (!std::isfinite(outerRadius) || outerRadius < 0.0f
            || outerRadius > static_cast<float>((std::numeric_limits<int32_t>::max)()))
        {
            Scr_ParamError(1, "outer radius must be a finite nonnegative integer-sized value");
            return;
        }
        ent->s.eventParm = static_cast<int32_t>(outerRadius);
    }
    else
    {
        ent->s.eventParm = Scr_GetInt(1);
    }
    ent->s.lerp.u.explosion.innerRadius = Scr_GetFloat(2);
    if (ent->s.lerp.u.explosion.innerRadius < 0.0)
        Scr_ParamError(2u, "Radius is negative");
    if (ent->s.lerp.u.explosion.innerRadius > (double)ent->s.eventParm)
        Scr_Error("Inner radius is outside the outer radius");
    Float = Scr_GetFloat(3);
    result = ent;
    ent->s.lerp.u.explosion.magnitude = Float;
}

void Scr_PhysicsRadiusJolt()
{
    float pos[3]; // [esp+10h] [ebp-10h] BYREF
    gentity_s *ent; // [esp+1Ch] [ebp-4h]

    if (Scr_GetNumParam() != 4)
        Scr_Error("Incorrect number of parameters");
    Scr_GetVector(0, pos);
    ent = G_TempEntity(pos, EV_PHYS_EXPLOSION_JOLT);
    ent->s.eventParm = Scr_GetInt(1);
    ent->s.lerp.u.explosionJolt.innerRadius = Scr_GetFloat(2);
    if (ent->s.lerp.u.explosionJolt.innerRadius < 0.0f)
        Scr_ParamError(2u, "Radius is negative");
    if (ent->s.lerp.u.explosionJolt.innerRadius > (float)ent->s.eventParm)
        Scr_Error("Inner radius is outside the outer radius");
    Scr_GetVector(3u, &ent->s.lerp.u.explosionJolt.impulse[0]);
    if (ent->s.lerp.u.explosionJolt.impulse[0] == 0.0f
        && ent->s.lerp.u.explosionJolt.impulse[1] == 0.0f
        && ent->s.lerp.u.explosionJolt.impulse[2] == 0.0f)
    {
        ent->s.lerp.u.explosionJolt.impulse[0] = 1.1754944e-38f;
    }
}

void Scr_PhysicsRadiusJitter()
{
    float pos[3]; // [esp+8h] [ebp-10h] BYREF
    gentity_s *ent; // [esp+14h] [ebp-4h]

    if (Scr_GetNumParam() != 5)
        Scr_Error("Incorrect number of parameters");
    Scr_GetVector(0, pos);
    ent = G_TempEntity(pos, EV_PHYS_JITTER);
    ent->s.eventParm = Scr_GetInt(1);
    ent->s.lerp.u.physicsJitter.innerRadius = Scr_GetFloat(2);
    if (ent->s.lerp.u.physicsJitter.innerRadius < 0.0f)
        Scr_ParamError(2u, "Radius is negative");
    if (ent->s.lerp.u.physicsJitter.innerRadius > (float)ent->s.eventParm)
        Scr_Error("Inner radius is outside the outer radius");
    ent->s.lerp.u.physicsJitter.minDisplacement = Scr_GetFloat(3);
    ent->s.lerp.u.physicsJitter.maxDisplacement = Scr_GetFloat(4);
    if (ent->s.lerp.u.physicsJitter.maxDisplacement < ent->s.lerp.u.physicsJitter.minDisplacement)
        Scr_Error("Maximum jitter is less than minimum jitter");
}

void Scr_PhysicsExplosionCylinder()
{
    double Float; // st7
    gentity_s *result; // eax
    float pos[3]; // [esp+8h] [ebp-10h] BYREF
    gentity_s *ent; // [esp+14h] [ebp-4h]

    if (Scr_GetNumParam() != 4)
        Scr_Error("Incorrect number of parameters");
    Scr_GetVector(0, pos);
    ent = G_TempEntity(pos, EV_PHYS_EXPLOSION_CYLINDER);
    ent->s.eventParm = Scr_GetInt(1);
    ent->s.lerp.u.explosion.innerRadius = Scr_GetFloat(2);
    if (ent->s.lerp.u.explosion.innerRadius < 0.0f)
        Scr_ParamError(2u, "Radius is negative");
    if (ent->s.lerp.u.explosion.innerRadius > (float)ent->s.eventParm)
        Scr_Error("Inner radius is outside the outer radius");
    Float = Scr_GetFloat(3);
    result = ent;
    ent->s.lerp.u.explosion.magnitude = Float;
}

void Scr_SetExponentialFog()
{
    float green; // [esp+18h] [ebp-20h]
    float startDist; // [esp+1Ch] [ebp-1Ch]
    float blue; // [esp+20h] [ebp-18h]
    float red; // [esp+24h] [ebp-14h]
    float density; // [esp+28h] [ebp-10h]
    float time; // [esp+2Ch] [ebp-Ch]
    float halfwayDist; // [esp+30h] [ebp-8h]
    float maxOpacity = 1.0f;
    const uint32_t numParams = Scr_GetNumParam();
    const bool hasIW4Opacity = DB_IsIW4CampaignSession() && numParams == 7;

    if (numParams != 6 && !hasIW4Opacity)
        Scr_Error(
            "Incorrect number of parameters\n"
            "USAGE: setExpFog(<startDist>, <halfwayDist>, <red>, <green>, <blue>, [<max opacity>,] <transition time>)\n");
    startDist = Scr_GetFloat(0);
    if (startDist < 0.0)
        Scr_Error("setExpFog: startDist must be greater or equal to 0");
    halfwayDist = Scr_GetFloat(1);
    if (halfwayDist <= 0.0)
        Scr_Error("setExpFog: halfwayDist must be greater than 0");
    density = 0.69314718f / halfwayDist;
    red = Scr_GetFloat(2);
    green = Scr_GetFloat(3);
    blue = Scr_GetFloat(4);
    if (hasIW4Opacity)
    {
        maxOpacity = Scr_GetFloat(5);
        time = Scr_GetFloat(6);
    }
    else
        time = Scr_GetFloat(5);
    if (maxOpacity < 0.0f || maxOpacity > 1.0f)
        Scr_Error("setExpFog: max opacity must be in the range [0, 1]");
    Dvar_SetColor((dvar_s *)g_fogColorReadOnly, red, green, blue, maxOpacity);
    Dvar_SetFloat((dvar_s *)g_fogMaxOpacityReadOnly, maxOpacity);
    Dvar_SetFloat((dvar_s *)g_fogStartDistReadOnly, startDist);
    Dvar_SetFloat((dvar_s *)g_fogHalfDistReadOnly, halfwayDist);
    if (density <= 0.0f || density >= 1.0f)
        MyAssertHandler(
            ".\\game_mp\\g_scr_main_mp.cpp",
            4704,
            0,
            "%s\n\t(density) = %g",
            "(density > 0 && density < 1)",
            density);
    Scr_SetFog("setExpFog", startDist, density, red, green, blue, time, maxOpacity);
}

void Scr_SetVolumetricFog()
{
    float startDist;
    float halfwayDist;
    float halfwayHeight;
    float baseHeight;
    float red;
    float green;
    float blue;
    float density;
    float heightDensity;
    float colorScale = 1.0f;
    float sunColorRed = 0.5f;
    float sunColorGreen = 0.5f;
    float sunColorBlue = 0.5f;
    float sunDirX = 1.0f;
    float sunDirY = 0.0f;
    float sunDirZ = 0.0f;
    float sunStartAngle = 0.0f;
    float sunEndAngle = 0.0f;
    float transitionTime;
    float maxFogOpacity = 1.0f;
    const int parameterCount = Scr_GetNumParam();

    if (parameterCount != 8 && parameterCount != 18)
        Scr_Error(
            "Incorrect number of parameters\n"
            "USAGE: setVolFog(<startDist>, <halfwayDist>, <halfwayHeight>, <baseHeight>, <red>, <green>, <blue>, <transition time>)\n"
            "OR: SetVolFog(<startDist>, <halfwayDist>, <halfwayHeight>, <baseHeight>, <red>, <green>, <blue>, <fogColorScale>, "
            "<sunFogRed>, <sunFogGreen>, <sunFogBlue>, <sunFogDirX>, <sunFogDirY>, <sunFogDirZ>, <sunFogStartAng>, "
            "<sunFogEndAng>, <transition time>, <max fog opacity>)\n");

    startDist = Scr_GetFloat(0);
    if (startDist < 0.0f)
        Scr_Error("setVolFog: startDist must be greater or equal to 0");
    halfwayDist = Scr_GetFloat(1);
    if (halfwayDist <= 0.0f)
        Scr_Error("setVolFog: halfwayDist must be greater than 0");
    halfwayHeight = Scr_GetFloat(2);
    if (halfwayHeight < 0.0f)
        Scr_Error("setVolFog: halfwayHeight must be greater or equal to 0");

    baseHeight = Scr_GetFloat(3);
    red = Scr_GetFloat(4);
    green = Scr_GetFloat(5);
    blue = Scr_GetFloat(6);
    density = 1.0f / halfwayDist;
    heightDensity = halfwayHeight < 1.0f ? 0.0f : 1.0f / halfwayHeight;

    if (parameterCount == 18)
    {
        colorScale = Scr_GetFloat(7);
        sunColorRed = Scr_GetFloat(8);
        sunColorGreen = Scr_GetFloat(9);
        sunColorBlue = Scr_GetFloat(10);
        sunDirX = Scr_GetFloat(11);
        sunDirY = Scr_GetFloat(12);
        sunDirZ = Scr_GetFloat(13);
        sunStartAngle = Scr_GetFloat(14);
        sunEndAngle = Scr_GetFloat(15);
        transitionTime = Scr_GetFloat(16);
        maxFogOpacity = Scr_GetFloat(17);
    }
    else
    {
        colorScale = red > green ? red : green;
        if (blue > colorScale)
            colorScale = blue;
        if (colorScale > 0.0f)
        {
            red /= colorScale;
            green /= colorScale;
            blue /= colorScale;
        }
        else
        {
            red = green = blue = 0.0f;
        }
        transitionTime = Scr_GetFloat(7);
    }

    if (density > 1.0f || heightDensity > 1.0f)
        Scr_Error("setVolFog: halfway distance and height must produce densities no greater than 1");
    if (transitionTime < 0.0f)
        Scr_Error("setVolFog: transition time must be >= 0 seconds");

    // WaW/BO1 publish volumetric fog as the full 18-field CS_FOGVARS payload.
    // CG_ParseFog consumes this state and the renderer applies its transition.
    G_setfog(va(
        "%g %g %g %g %g %g %g %.0f %g %g %g %g %g %g %g %g %g %g",
        startDist, density, heightDensity, baseHeight, red, green, blue,
        transitionTime * 1000.0f, colorScale, sunColorRed, sunColorGreen, sunColorBlue,
        sunDirX, sunDirY, sunDirZ, sunStartAngle, sunEndAngle, maxFogOpacity));
}

// Retail WaW invokes SetVolFog with entity-method syntax from its art scripts.
// Keep the shared implementation as a function too, and expose the method form
// required by T4 GSC compilation in the unified MP-hosted co-op runtime.
static void T4Coop_SetVolumetricFog(scr_entref_t)
{
    Scr_SetVolumetricFog();
}

void __cdecl Scr_SetFog(const char *cmd, float start, float density, float r, float g, float b, float time, float maxOpacity)
{
    const char *v7; // eax
    const char *v8; // eax
    const char *v9; // eax
    char *v10; // eax

    if (start < 0.0f)
    {
        v7 = va("%s: near distance must be >= 0", cmd);
        Scr_Error(v7);
    }
    if (r < 0.0f || r > 1.0f || g < 0.0f || g > 1.0f || b < 0.0f || b > 1.0f)
    {
        v8 = va("%s: red/green/blue color components must be in the range [0, 1]", cmd);
        Scr_Error(v8);
    }
    if (maxOpacity < 0.0f || maxOpacity > 1.0f)
        Scr_Error(va("%s: max opacity must be in the range [0, 1]", cmd));
    if (time < 0.0f)
    {
        v9 = va("%s: transition time must be >= 0 seconds", cmd);
        Scr_Error(v9);
    }
    v10 = va("%g %g %g %g %g %g %.0f", start, density, r, g, b, maxOpacity, time * 1000.0f);
    G_setfog(v10);
}

void Scr_VisionSetNaked()
{
    uint32_t  NumParam; // [esp+0h] [ebp-1Ch]
    int32_t duration; // [esp+14h] [ebp-8h]
    const char *name; // [esp+18h] [ebp-4h]

    duration = 1000;
    NumParam = Scr_GetNumParam();
    if (NumParam == 1)
        goto LABEL_4;
    if (NumParam == 2)
    {
        duration = SnapFloatToInt(Scr_GetFloat(1) * 1000.0f);
    LABEL_4:
        name = Scr_GetString(0);
        SV_SetConfigstring(CS_VISIONSET_NAKED, va("\"%s\" %i", name, duration));
        return;
    }
    Scr_Error("USAGE: VisionSetNaked( <visionset name>, <transition time> )\n");
}

void Scr_VisionSetNight()
{
    uint32_t  NumParam; // [esp+0h] [ebp-1Ch]
    int32_t duration; // [esp+14h] [ebp-8h]
    const char *name; // [esp+18h] [ebp-4h]

    duration = 1000;
    NumParam = Scr_GetNumParam();
    if (NumParam == 1)
        goto LABEL_4;
    if (NumParam == 2)
    {
        duration = SnapFloatToInt(Scr_GetFloat(1) * 1000.0f);
    LABEL_4:
        name = Scr_GetString(0);
        SV_SetConfigstring(CS_VISIONSET_NIGHT, va("\"%s\" %i", name, duration));
        return;
    }
    Scr_Error("USAGE: VisionSetNight( <visionset name>, <transition time> )\n");
}

static void IW4Campaign_VisionSetPain()
{
    const uint32_t numParams = Scr_GetNumParam();
    int duration = 1000;
    if (numParams == 2)
    {
        const float seconds = Scr_GetFloat(1);
        if (seconds < 0.0f)
        {
            Scr_ParamError(1, "VisionSetPain transition time must be nonnegative");
            return;
        }
        duration = SnapFloatToInt(seconds * 1000.0f);
    }
    else if (numParams != 1)
    {
        Scr_Error("USAGE: VisionSetPain( <visionset name>, <transition time> )\n");
        return;
    }

    SV_SetConfigstring(CS_IW4_VISIONSET_PAIN,
        va("\"%s\" %i", Scr_GetString(0), duration));
}

static void IW4Campaign_VisionSetThermal()
{
    const uint32_t numParams = Scr_GetNumParam();
    int duration = 1000;
    if (numParams == 2)
    {
        const float seconds = Scr_GetFloat(1);
        if (seconds < 0.0f)
        {
            Scr_ParamError(1, "VisionSetThermal transition time must be nonnegative");
            return;
        }
        duration = SnapFloatToInt(seconds * 1000.0f);
    }
    else if (numParams != 1)
    {
        Scr_Error("USAGE: VisionSetThermal( <visionset name>, <transition time> )\n");
        return;
    }

    SV_SetConfigstring(CS_IW4_VISIONSET_THERMAL,
        va("\"%s\" %i", Scr_GetString(0), duration));
}

static void IW4Campaign_PainVisionOn(scr_entref_t entref)
{
    if (entref.classnum || entref.entnum >= MAX_CLIENTS || !g_entities[entref.entnum].client)
    {
        Scr_ObjectError("PainVisionOn requires a campaign player");
        return;
    }
    g_entities[entref.entnum].client->ps.otherFlags |= POF_PAIN_VISION;
}

static void IW4Campaign_PainVisionOff(scr_entref_t entref)
{
    if (entref.classnum || entref.entnum >= MAX_CLIENTS || !g_entities[entref.entnum].client)
    {
        Scr_ObjectError("PainVisionOff requires a campaign player");
        return;
    }
    g_entities[entref.entnum].client->ps.otherFlags &= ~POF_PAIN_VISION;
}

static void IW4Campaign_ThermalVisionOn(scr_entref_t entref)
{
    if (entref.classnum || entref.entnum >= MAX_CLIENTS || !g_entities[entref.entnum].client)
    {
        Scr_ObjectError("ThermalVisionOn requires a campaign player");
        return;
    }
    g_entities[entref.entnum].client->ps.otherFlags |= POF_THERMAL_VISION;
}

static void IW4Campaign_ThermalVisionOff(scr_entref_t entref)
{
    if (entref.classnum || entref.entnum >= MAX_CLIENTS || !g_entities[entref.entnum].client)
    {
        Scr_ObjectError("ThermalVisionOff requires a campaign player");
        return;
    }
    g_entities[entref.entnum].client->ps.otherFlags &= ~POF_THERMAL_VISION;
}

void Scr_TableLookup()
{
    const char *stringValue; // [esp+4h] [ebp-18h]
    const char *filename; // [esp+8h] [ebp-14h]
    const char *returnValue; // [esp+Ch] [ebp-10h]
    StringTable *table; // [esp+10h] [ebp-Ch] BYREF
    int32_t returnValueColumn; // [esp+14h] [ebp-8h]
    int32_t comparisonColumn; // [esp+18h] [ebp-4h]

#ifdef KISAK_NO_FASTFILES
    if (true)
#else
    if (IsFastFileLoad())
#endif
    {
        if (Scr_GetNumParam() < 3)
            Scr_Error("USAGE: tableLookup( filename, searchColumnNum, searchValue, returnValueColumnNum )\n");
        filename = Scr_GetString(0);
        comparisonColumn = Scr_GetInt(1);
        stringValue = Scr_GetString(2);
        returnValueColumn = Scr_GetInt(3);
        if (DB_IsT4CoopSession())
        {
            std::string t4Value;
            if (DB_T4OatLookupStringTable(filename, comparisonColumn, stringValue, returnValueColumn, t4Value))
            {
                Scr_AddString(t4Value.c_str());
                return;
            }
        }
        if (DB_IsIW4CampaignSession())
        {
            std::string iw4Value;
            if (DB_IW4OatLookupStringTable(filename, comparisonColumn, stringValue, returnValueColumn,
                    iw4Value))
            {
                Scr_AddString(iw4Value.c_str());
                return;
            }
        }
        StringTable_GetAsset(filename, &table);
        returnValue = (char *)StringTable_Lookup(table, comparisonColumn, stringValue, returnValueColumn);
        Scr_AddString(returnValue);
    }
    else
    {
        Com_Printf(CON_CHANNEL_SYSTEM, "You cannot do table lookups without fastfiles.\n");
        Scr_AddString((char *)"");
    }
}

void Scr_TableLookupIString()
{
    const char *stringValue; // [esp+4h] [ebp-18h]
    const char *filename; // [esp+8h] [ebp-14h]
    const char *returnValue; // [esp+Ch] [ebp-10h]
    StringTable *table; // [esp+10h] [ebp-Ch] BYREF
    int32_t returnValueColumn; // [esp+14h] [ebp-8h]
    int32_t comparisonColumn; // [esp+18h] [ebp-4h]

#ifdef KISAK_NO_FASTFILES
    if (true)
#else
    if (IsFastFileLoad())
#endif
    {
        if (Scr_GetNumParam() < 3)
            Scr_Error("USAGE: tableLookupIString( filename, searchColumnNum, searchValue, returnValueColumnNum )\n");
        filename = Scr_GetString(0);
        comparisonColumn = Scr_GetInt(1);
        stringValue = Scr_GetString(2);
        returnValueColumn = Scr_GetInt(3);
        if (DB_IsT4CoopSession())
        {
            std::string t4Value;
            if (DB_T4OatLookupStringTable(filename, comparisonColumn, stringValue, returnValueColumn, t4Value))
            {
                Scr_AddIString(t4Value.c_str());
                return;
            }
        }
        if (DB_IsIW4CampaignSession())
        {
            std::string iw4Value;
            if (DB_IW4OatLookupStringTable(filename, comparisonColumn, stringValue, returnValueColumn,
                    iw4Value))
            {
                Scr_AddIString(iw4Value.c_str());
                return;
            }
        }
        StringTable_GetAsset(filename, &table);
        returnValue = (char *)StringTable_Lookup(table, comparisonColumn, stringValue, returnValueColumn);
        Scr_AddIString(returnValue);
    }
    else
    {
        Com_Printf(CON_CHANNEL_SYSTEM, "You cannot do table lookups without fastfiles.\n");
        Scr_AddIString((char *)"");
    }
}

void GScr_IsPlayer()
{
    if (Scr_GetType(0) == 1 && Scr_GetPointerType(0) == 20 && Scr_GetEntity(0)->client)
        Scr_AddInt(1);
    else
        Scr_AddInt(0);
}

void GScr_IsPlayerNumber()
{
    if (Scr_GetInt(0) < 0x40)
        Scr_AddInt(1);
    else
        Scr_AddInt(0);
}

void GScr_SetWinningPlayer()
{
    const char *v0; // eax
    char *pszWinner; // [esp+0h] [ebp-410h]
    int32_t iWinner; // [esp+4h] [ebp-40Ch]
    char buffer[1024]; // [esp+8h] [ebp-408h] BYREF
    gentity_s *pEnt; // [esp+40Ch] [ebp-4h]

    pEnt = Scr_GetEntity(0);
    iWinner = pEnt->s.number + 1;
    SV_GetConfigstring(CS_MULTI_MAPWINNER, buffer, 1024);
    pszWinner = va("%i", iWinner);
    v0 = Info_ValueForKey(buffer, "winner");
    if (I_stricmp(v0, pszWinner))
    {
        Info_SetValueForKey(buffer, "winner", pszWinner);
        SV_SetConfigstring(CS_MULTI_MAPWINNER, buffer);
    }
}

void GScr_SetWinningTeam()
{
    char *pszWinner; // [esp+0h] [ebp-414h]
    uint16_t team; // [esp+4h] [ebp-410h]
    int32_t iWinner; // [esp+8h] [ebp-40Ch]
    char buffer[1028]; // [esp+Ch] [ebp-408h] BYREF

    team = Scr_GetConstString(0);
    if (team == scr_const.allies)
    {
        iWinner = -2;
    }
    else if (team == scr_const.axis)
    {
        iWinner = -1;
    }
    else
    {
        if (team != scr_const.none)
        {
            Scr_ParamError(0, va("Illegal team string '%s'. Must be allies, axis, or none.", SL_ConvertToString(team)));
            return;
        }
        iWinner = 0;
    }
    SV_GetConfigstring(CS_MULTI_MAPWINNER, buffer, 1024);
    pszWinner = va("%i", iWinner);
    if (I_stricmp(Info_ValueForKey(buffer, "winner"), pszWinner))
    {
        Info_SetValueForKey(buffer, "winner", pszWinner);
        SV_SetConfigstring(CS_MULTI_MAPWINNER, buffer);
    }
}

void GScr_Announcement()
{
    uint32_t  NumParam; // eax
    const char *v1; // eax
    char string[1028]; // [esp+0h] [ebp-408h] BYREF

    NumParam = Scr_GetNumParam();
    Scr_ConstructMessageString(0, NumParam - 1, "Announcement", string, 0x400u);
    v1 = va("%c \"%s\" 2", 99, string);
    SV_GameSendServerCommand(-1, SV_CMD_CAN_IGNORE, v1);
}

void GScr_ClientAnnouncement()
{
    uint32_t  NumParam; // eax
    const char *v1; // eax
    char string[1024]; // [esp+0h] [ebp-408h] BYREF
    gentity_s *pEnt; // [esp+404h] [ebp-4h]

    pEnt = Scr_GetEntity(0);
    NumParam = Scr_GetNumParam();
    Scr_ConstructMessageString(1, NumParam - 1, "Announcement", string, 0x400u);
    v1 = va("%c \"%s\" 2", 99, string);
    SV_GameSendServerCommand(pEnt->s.number, SV_CMD_CAN_IGNORE, v1);
}

void GScr_GetTeamScore()
{
    uint16_t team; // [esp+4h] [ebp-4h]

    team = Scr_GetConstString(0);
    if (team != scr_const.allies && team != scr_const.axis)
    {
        Scr_Error(va("Illegal team string '%s'. Must be allies, or axis.", SL_ConvertToString(team)));
    }
    if (team == scr_const.allies)
        Scr_AddInt(level.teamScores[TEAM_ALLIES]);
    else
        Scr_AddInt(level.teamScores[TEAM_AXIS]);
}

void GScr_SetTeamScore()
{
    const char *v2; // eax
    unsigned short team; // [esp+0h] [ebp-8h]
    int32_t teamScore; // [esp+4h] [ebp-4h]

    team = Scr_GetConstString(0);
    if (team != scr_const.allies && team != scr_const.axis)
    {
        Scr_Error(va("Illegal team string '%s'. Must be allies, or axis.", SL_ConvertToString(team)));
    }
    teamScore = Scr_GetInt(1);
    if (team == scr_const.allies)
    {
        level.teamScores[TEAM_ALLIES] = teamScore;
        v2 = va("%c %i", 72, teamScore);
    }
    else
    {
        level.teamScores[TEAM_AXIS] = teamScore;
        v2 = va("%c %i", 71, teamScore);
    }
    SV_GameSendServerCommand(-1, SV_CMD_CAN_IGNORE, v2);
    level.bUpdateScoresForIntermission = 1;
}

void GScr_SetClientNameMode()
{
    unsigned short mode; // [esp+0h] [ebp-4h]

    mode = Scr_GetConstString(0);
    if (mode == scr_const.auto_change)
    {
        level.manualNameChange = 0;
    }
    else if (mode == scr_const.manual_change)
    {
        level.manualNameChange = 1;
    }
    else
    {
        Scr_Error("Unknown mode");
    }
}

void GScr_UpdateClientNames()
{
    int32_t result; // eax
    gclient_s *j; // [esp+14h] [ebp-2Ch]
    char oldname[32]; // [esp+18h] [ebp-28h] BYREF
    int32_t i; // [esp+3Ch] [ebp-4h]

    if (!level.manualNameChange)
        Scr_Error("Only works in [manual_change] mode");
    i = 0;
    for (j = level.clients; ; ++j)
    {
        result = i;
        if (i >= level.maxclients)
            break;
        if (j->sess.connected == CON_CONNECTED)
        {
            if (strcmp(j->sess.cs.name, j->sess.newnetname))
            {
                I_strncpyz(oldname, j->sess.cs.name, 32);
                I_strncpyz(j->sess.cs.name, j->sess.newnetname, 16);
                ClientUserinfoChanged(i);
            }
        }
        ++i;
    }
}

void GScr_GetTeamPlayersAlive()
{
    int32_t iLivePlayers; // [esp+0h] [ebp-14h]
    unsigned short team; // [esp+4h] [ebp-10h]
    int32_t iTeamNum; // [esp+8h] [ebp-Ch]
    gentity_s *pEnt; // [esp+Ch] [ebp-8h]
    int32_t i; // [esp+10h] [ebp-4h]

    team = Scr_GetConstString(0);
    if (team != scr_const.allies && team != scr_const.axis)
    {
        Scr_Error(va("Illegal team string '%s'. Must be allies, or axis.", SL_ConvertToString(team)));
    }
    if (team == scr_const.allies)
        iTeamNum = TEAM_ALLIES;
    else
        iTeamNum = TEAM_AXIS;
    iLivePlayers = 0;
    for (i = 0; i < g_maxclients->current.integer; ++i)
    {
        pEnt = &g_entities[i];
        if (pEnt->r.inuse && pEnt->client->sess.cs.team == iTeamNum && pEnt->health > 0)
            ++iLivePlayers;
    }
    Scr_AddInt(iLivePlayers);
}

void __cdecl GScr_GetNumParts()
{
    const XModel *model; // [esp+0h] [ebp-4h]

    model = SV_XModelGet((char*)Scr_GetString(0));
    Scr_AddInt(XModelNumBones(model));
}

void __cdecl GScr_GetPartName()
{
    XModel *model; // [esp+0h] [ebp-10h]
    uint16_t name; // [esp+4h] [ebp-Ch]
    uint32_t  index; // [esp+8h] [ebp-8h]
    uint32_t  numbones; // [esp+Ch] [ebp-4h]

    model = SV_XModelGet((char*)Scr_GetString(0));
    index = Scr_GetInt(1);
    numbones = XModelNumBones(model);
    if (index >= numbones)
    {
        Scr_ParamError(1, va("index out of range (0 - %d)", numbones - 1));
    }
    name = model->boneNames[index];
    if (!name)
        Scr_ParamError(0, "bad model");
    Scr_AddConstString(name);
}

gentity_s *GScr_Earthquake()
{
    gentity_s *result; // eax
    float source[3]; // [esp+10h] [ebp-1Ch] BYREF
    gentity_s *tent; // [esp+1Ch] [ebp-10h]
    int32_t duration; // [esp+20h] [ebp-Ch]
    float radius; // [esp+24h] [ebp-8h]
    float scale; // [esp+28h] [ebp-4h]

    scale = Scr_GetFloat(0);
    duration = SnapFloatToInt(Scr_GetFloat(1) * 1000.0f);
    Scr_GetVector(2u, source);
    radius = Scr_GetFloat(3);
    if (scale <= 0.0)
        Scr_ParamError(0, "Scale must be greater than 0");
    if (duration <= 0)
        Scr_ParamError(1u, "duration must be greater than 0");
    if (radius <= 0.0)
        Scr_ParamError(3u, "Radius must be greater than 0");
    tent = G_TempEntity(source, 61);
    tent->s.lerp.u.earthquake.scale = scale;
    tent->s.lerp.u.earthquake.duration = duration;
    result = tent;
    tent->s.lerp.u.earthquake.radius = radius;
    // Spatial shake eligibility is evaluated independently by each CGame
    // observer from its own view origin. Deliver the event to every snapshot
    // so PVS differences do not hide it from otherwise eligible players.
    G_BroadcastEntity(tent);
    return result;
}

void __cdecl GScr_ShellShock(scr_entref_t entref)
{
    int32_t duration; // [esp+18h] [ebp-414h]
    const char *shock; // [esp+1Ch] [ebp-410h]
    gentity_s *ent; // [esp+20h] [ebp-40Ch]
    char s[1024]; // [esp+24h] [ebp-408h] BYREF
    int32_t id; // [esp+428h] [ebp-4h]

    SV_CheckThread();
    ent = GetPlayerEntity(entref);
    if (Scr_GetNumParam() != 2)
        Scr_Error("USAGE: <player> shellshock(<shellshockname>, <duration>)\n");
    shock = Scr_GetString(0);
    for (id = 1; ; ++id)
    {
        if (id >= CS_SHELLSHOCKS_COUNT)
        {
            Scr_Error(va("shellshock '%s' was not precached\n", shock));
            return;
        }
        SV_GetConfigstring(id + CS_SHELLSHOCKS, s, 1024);
        if (!I_stricmp(s, shock))
            break;
    }
    duration = SnapFloatToInt(Scr_GetFloat(1) * 1000.0f);
    if ((uint32_t )duration > 0xEA60)
    {
        Scr_ParamError(1u, va("duration %g should be >= 0 and <= 60", (double)duration * EQUAL_EPSILON));
    }
    ent->client->ps.shellshockIndex = id;
    ent->client->ps.shellshockTime = level.time;
    ent->client->ps.shellshockDuration = duration;
    if (ent->health > 0)
    {
        ent->client->ps.pm_flags |= PMF_SHELLSHOCKED;
        bgs = &level_bgs;
        BG_AnimScriptEvent(&ent->client->ps, ANIM_ET_SHELLSHOCK, 0, 1);
        if (bgs != &level_bgs)
            MyAssertHandler(".\\game_mp\\g_scr_main_mp.cpp", 5272, 0, "%s", "bgs == &level_bgs");
    }
}

void __cdecl GScr_StopShellShock(scr_entref_t entref)
{
    gentity_s *ent; // [esp+0h] [ebp-4h]

    ent = GetPlayerEntity(entref);
    if (Scr_GetNumParam())
        Scr_Error("USAGE: <player> stopshellshock()\n");
    ent->client->ps.shellshockIndex = 0;
    ent->client->ps.shellshockTime = 0;
    ent->client->ps.shellshockDuration = 0;
    ent->client->ps.pm_flags &= ~PMF_SHELLSHOCKED;
}

void __cdecl GScr_GetTagOrigin(scr_entref_t entref)
{
    uint32_t  tagName; // [esp+0h] [ebp-8h]
    gentity_s *ent; // [esp+4h] [ebp-4h]

    ent = GetEntity(entref);
    tagName = Scr_GetConstLowercaseString(0);
    GScr_UpdateTagInternal(ent, tagName, &level.cachedTagMat, 1);
    Scr_AddVector(level.cachedTagMat.tagMat[3]);
}

int32_t __cdecl GScr_UpdateTagInternal(
    gentity_s *ent,
    uint32_t  tagName,
    cached_tag_mat_t *cachedTag,
    int32_t showScriptError)
{
    iassert(ent);

    if (ent->s.number == cachedTag->entnum && level.time == cachedTag->time && tagName == cachedTag->name)
        return 1;

    if (!SV_DObjExists(ent))
    {
        if (showScriptError)
        {
            Scr_ObjectError(va("entity has no model defined (classname '%s')", SL_ConvertToString(ent->classname)));
        }
        return 0;
    }
    if (G_DObjGetWorldTagMatrix(ent, tagName, cachedTag->tagMat))
    {
        cachedTag->entnum = ent->s.number;
        cachedTag->time = level.time;
        Scr_SetString(&cachedTag->name, tagName);
        return 1;
    }
    if (showScriptError)
    {
        SV_DObjDumpInfo(ent);
        Scr_ParamError(0, va("tag '%s' does not exist in model '%s' (or any attached submodels)", SL_ConvertToString(tagName), SL_ConvertToString(G_ModelName(ent->model))));
    }
    return 0;
}

void __cdecl GScr_GetTagAngles(scr_entref_t entref)
{
    uint32_t  tagName; // [esp+0h] [ebp-14h]
    float angles[3]; // [esp+4h] [ebp-10h] BYREF
    gentity_s *ent; // [esp+10h] [ebp-4h]

    ent = GetEntity(entref);
    tagName = Scr_GetConstLowercaseString(0);
    GScr_UpdateTagInternal(ent, tagName, &level.cachedTagMat, 1);
    AxisToAngles(*(const mat3x3*)&level.cachedTagMat.tagMat, angles);
    Scr_AddVector(angles);
}

void __cdecl GScr_SetDepthOfField(scr_entref_t entref)
{
    const char *v1; // eax
    const char *v2; // eax
    float dofNearBlur; // [esp+10h] [ebp-1Ch]
    float dofFarBlur; // [esp+14h] [ebp-18h]
    float dofNearStart; // [esp+18h] [ebp-14h]
    float dofFarStart; // [esp+1Ch] [ebp-10h]
    gentity_s *ent; // [esp+20h] [ebp-Ch]
    float dofFarEnd; // [esp+24h] [ebp-8h]
    float dofNearEnd; // [esp+28h] [ebp-4h]

    ent = GetPlayerEntity(entref);
    if (Scr_GetNumParam() != 6)
        Scr_Error("Incorrect number of parameters\n");
    dofNearStart = Scr_GetFloat(0);
    dofNearEnd = Scr_GetFloat(1);
    dofFarStart = Scr_GetFloat(2);
    dofFarEnd = Scr_GetFloat(3);
    dofNearBlur = Scr_GetFloat(4);
    dofFarBlur = Scr_GetFloat(5);
    if (dofNearStart < 0.0)
        Scr_ParamError(0, "near start must be >= 0");
    if (dofNearEnd < 0.0)
        Scr_ParamError(1u, "near end must be >= 0");
    if (dofFarStart < 0.0)
        Scr_ParamError(2u, "far start must be >= 0");
    if (dofFarEnd < 0.0)
        Scr_ParamError(3u, "far end must be >= 0");
    if (dofNearBlur < 4.0 || dofNearBlur > 10.0)
    {
        v1 = va("near blur should be between %g and %g", 4.0, 10.0);
        Scr_ParamError(4u, v1);
    }
    if (dofFarBlur < 0.0 || dofNearBlur < (double)dofFarBlur)
    {
        v2 = va("far blur should be >= %g and <= near blur", 0.0);
        Scr_ParamError(5u, v2);
    }
    if (dofNearEnd <= (double)dofNearStart)
    {
        dofNearStart = 0.0;
        dofNearEnd = 0.0;
    }
    if (dofFarEnd <= (double)dofFarStart || dofFarBlur == 0.0)
    {
        dofFarStart = 0.0;
        dofFarEnd = 0.0;
    }
    else if (dofNearEnd > (double)dofFarStart)
    {
        Scr_ParamError(
            2u,
            "far start must be >= near end, or far depth of field should be disabled with far start >= far end or far blur == 0");
    }
    ent->client->ps.dofNearStart = dofNearStart;
    ent->client->ps.dofNearEnd = dofNearEnd;
    ent->client->ps.dofFarStart = dofFarStart;
    ent->client->ps.dofFarEnd = dofFarEnd;
    ent->client->ps.dofNearBlur = dofNearBlur;
    ent->client->ps.dofFarBlur = dofFarBlur;
}

void __cdecl GScr_SetViewModelDepthOfField(scr_entref_t entref)
{
    gentity_s *ent; // [esp+0h] [ebp-Ch]
    float dofEnd; // [esp+4h] [ebp-8h]
    float dofStart; // [esp+8h] [ebp-4h]

    ent = GetPlayerEntity(entref);
    dofStart = Scr_GetFloat(0);
    dofEnd = Scr_GetFloat(1);
    if (dofStart < 0.0)
        Scr_ParamError(0, "start must be >= 0");
    if (dofEnd < 0.0)
        Scr_ParamError(1u, "end must be >= 0");
    if (dofEnd <= (double)dofStart)
    {
        dofStart = 0.0;
        dofEnd = 0.0;
    }
    ent->client->ps.dofViewmodelStart = dofStart;
    ent->client->ps.dofViewmodelEnd = dofEnd;
}

void __cdecl GScr_ViewKick(scr_entref_t entref)
{
    double Float; // st7
    const char *v2; // eax
    float origin[3]; // [esp+8h] [ebp-10h] BYREF
    gentity_s *ent; // [esp+14h] [ebp-4h]

    ent = GetPlayerEntity(entref);
    if (Scr_GetNumParam() != 2)
        Scr_Error("USAGE: <player> viewkick <force 0-127> <source position>\n");
    ent->client->damage_blood = (ent->maxHealth * Scr_GetInt(0) + 50) / 100;
    if (ent->client->damage_blood < 0)
    {
        Float = Scr_GetFloat(0);
        v2 = va("viewkick: damage %g < 0\n", Float);
        Scr_Error(v2);
    }
    Scr_GetVector(1u, origin);
    Vec3Sub(ent->client->ps.origin, origin, ent->client->damage_from);
}

void __cdecl GScr_LocalToWorldCoords(scr_entref_t entref)
{
    float vLocal[3]; // [esp+0h] [ebp-40h] BYREF
    float vWorld[3]; // [esp+Ch] [ebp-34h] BYREF
    gentity_s *ent; // [esp+18h] [ebp-28h]
    float axis[3][3]; // [esp+1Ch] [ebp-24h] BYREF

    ent = GetEntity(entref);
    Scr_GetVector(0, vLocal);
    AnglesToAxis(ent->r.currentAngles, axis);
    MatrixTransformVector(vLocal, axis, vWorld);
    Vec3Add(vWorld, ent->r.currentOrigin, vWorld);
    Scr_AddVector(vWorld);
}

void __cdecl GScr_SetRightArc(scr_entref_t entref)
{
    turretInfo_s *pTurretInfo; // [esp+0h] [ebp-8h]

    pTurretInfo = GetEntity(entref)->pTurretInfo;
    if (!pTurretInfo)
        Scr_Error("entity is not a turret");
    pTurretInfo->arcmin[1] = -Scr_GetFloat(0);
    if (pTurretInfo->arcmin[1] > 0.0)
        pTurretInfo->arcmin[1] = 0.0;
}

void __cdecl GScr_SetLeftArc(scr_entref_t entref)
{
    turretInfo_s *pTurretInfo; // [esp+0h] [ebp-8h]

    pTurretInfo = GetEntity(entref)->pTurretInfo;
    if (!pTurretInfo)
        Scr_Error("entity is not a turret");
    pTurretInfo->arcmax[1] = Scr_GetFloat(0);
    if (pTurretInfo->arcmax[1] < 0.0)
        pTurretInfo->arcmax[1] = 0.0;
}

void __cdecl GScr_SetTopArc(scr_entref_t entref)
{
    turretInfo_s *pTurretInfo; // [esp+0h] [ebp-8h]

    pTurretInfo = GetEntity(entref)->pTurretInfo;
    if (!pTurretInfo)
        Scr_Error("entity is not a turret");
    pTurretInfo->arcmin[0] = -Scr_GetFloat(0);
    if (pTurretInfo->arcmin[0] > 0.0)
        pTurretInfo->arcmin[0] = 0.0;
}

void __cdecl GScr_SetBottomArc(scr_entref_t entref)
{
    turretInfo_s *pTurretInfo; // [esp+0h] [ebp-8h]

    pTurretInfo = GetEntity(entref)->pTurretInfo;
    if (!pTurretInfo)
        Scr_Error("entity is not a turret");
    pTurretInfo->arcmax[0] = Scr_GetFloat(0);
    if (pTurretInfo->arcmax[0] < 0.0)
        pTurretInfo->arcmax[0] = 0.0;
}

void __cdecl GScr_PlaceSpawnPoint(scr_entref_t entref)
{
    uint16_t EntityHitId; // ax
    float vEnd[3]; // [esp+10h] [ebp-48h] BYREF
    trace_t trace; // [esp+1Ch] [ebp-3Ch] BYREF
    gentity_s *pEnt; // [esp+48h] [ebp-10h]
    float vStart[3]; // [esp+4Ch] [ebp-Ch] BYREF

    pEnt = GetEntity(entref);
    vStart[0] = pEnt->r.currentOrigin[0];
    vStart[1] = pEnt->r.currentOrigin[1];
    vStart[2] = pEnt->r.currentOrigin[2];
    vEnd[0] = pEnt->r.currentOrigin[0];
    vEnd[1] = pEnt->r.currentOrigin[1];
    vEnd[2] = pEnt->r.currentOrigin[2];
    vEnd[2] = vEnd[2] + 128.0;
    const bool traceIw4Spawn = DB_IsIW4WorldSession();
    if (traceIw4Spawn)
        Com_Printf(CON_CHANNEL_SERVER, "IW4 spawn trace: entity %u raised capsule start [%.1f %.1f %.1f].\n",
            pEnt->s.number, vStart[0], vStart[1], vStart[2]);
    G_TraceCapsule(
        &trace,
        vStart,
        (float *)playerMins,
        (float *)playerMaxs,
        vEnd,
        pEnt->s.number,
        MASK_PLAYERSOLID);
    if (traceIw4Spawn)
        Com_Printf(CON_CHANNEL_SERVER, "IW4 spawn trace: entity %u raised capsule returned fraction %.4f.\n",
            pEnt->s.number, trace.fraction);
    Vec3Lerp(vStart, vEnd, trace.fraction, vStart);
    vEnd[0] = vStart[0];
    vEnd[1] = vStart[1];
    vEnd[2] = vStart[2] - 262144.0;
    G_TraceCapsule(
        &trace,
        vStart,
        (float *)playerMins,
        (float *)playerMaxs,
        vEnd,
        pEnt->s.number,
        MASK_PLAYERSOLID);
    if (traceIw4Spawn)
        Com_Printf(CON_CHANNEL_SERVER, "IW4 spawn trace: entity %u downward capsule returned fraction %.4f.\n",
            pEnt->s.number, trace.fraction);
    EntityHitId = Trace_GetEntityHitId(&trace);
    pEnt->s.groundEntityNum = EntityHitId;
    g_entities[pEnt->s.groundEntityNum].flags |= FL_GROUND_ENT;
    Vec3Lerp(vStart, vEnd, trace.fraction, vStart);
    G_TraceCapsule(
        &trace,
        vStart,
        (float *)playerMins,
        (float *)playerMaxs,
        vStart,
        pEnt->s.number,
        MASK_PLAYERSOLID);
    if (traceIw4Spawn)
        Com_Printf(CON_CHANNEL_SERVER, "IW4 spawn trace: entity %u zero-length position test returned.\n", pEnt->s.number);
    if (trace.allsolid)
        Com_PrintWarning(
            CON_CHANNEL_PARSERSCRIPT,
            "WARNING: Spawn point entity %i is in solid at (%i, %i, %i)\n",
            pEnt->s.number,
            (int)pEnt->r.currentOrigin[0],
            (int)pEnt->r.currentOrigin[1],
            (int)pEnt->r.currentOrigin[2]);
    G_SetOrigin(pEnt, vStart);
}

void GScr_MapRestart()
{
    if (level.finished)
    {
        if (level.finished == 1)
            Scr_Error("map_restart already called");
        else
            Scr_Error("exitlevel already called");
    }
    level.finished = 1;
    level.savepersist = 0;
    if (Scr_GetNumParam())
        level.savepersist = Scr_GetInt(0);
    Cbuf_AddText(0, "fast_restart\n");
}

void GScr_LoadMap()
{
    const char *mapname; // [esp+4h] [ebp-4h]

    if (Scr_GetNumParam())
    {
        mapname = Scr_GetString(0);
        if (SV_MapExists((char*)mapname))
        {
            if (level.finished)
            {
                if (level.finished == 2)
                    Scr_Error("map already called");
                else
                    Scr_Error("exitlevel already called");
            }
            level.finished = 2;
            level.savepersist = 0;
            if (Scr_GetNumParam() > 1)
                level.savepersist = Scr_GetInt(1);
            Cbuf_AddText(0, va("map %s\n", mapname));
        }
    }
}

void GScr_ExitLevel()
{
    if (level.finished)
    {
        if (level.finished == 1)
            Scr_Error("map_restart already called");
        else
            Scr_Error("exitlevel already called");
    }
    level.finished = 3;
    level.savepersist = 0;
    if (Scr_GetNumParam())
        level.savepersist = Scr_GetInt(0);
    KISAK_NULLSUB();
    ExitLevel();
}

void GScr_AddTestClient()
{
    gentity_s *ent; // [esp+0h] [ebp-4h]

    ent = SV_AddTestClient();
    if (ent)
        Scr_AddEntity(ent);
}

void GScr_MakeDvarServerInfo()
{
    uint32_t  NumParam; // eax
    char v1; // al
    char string[1028]; // [esp+10h] [ebp-828h] BYREF
    char outString[1024]; // [esp+418h] [ebp-420h] BYREF
    const char *dvarName; // [esp+820h] [ebp-18h]
    int32_t type; // [esp+824h] [ebp-14h]
    int32_t i; // [esp+828h] [ebp-10h]
    const dvar_s *dvar; // [esp+82Ch] [ebp-Ch]
    const char *dvarValue; // [esp+830h] [ebp-8h]
    char *pCh; // [esp+834h] [ebp-4h]

    dvarName = Scr_GetString(0);
    dvar = Dvar_FindVar(dvarName);
    if (dvar)
    {
        Dvar_AddFlags(dvar, 256);
    }
    else
    {
        type = Scr_GetType(1);
        if (type == 3)
        {
            NumParam = Scr_GetNumParam();
            Scr_ConstructMessageString(1, NumParam - 1, "Dvar Value", string, 0x400u);
            dvarValue = string;
        }
        else
        {
            dvarValue = Scr_GetString(1);
        }
        pCh = outString;
        i = 0;
        while (i < 1023 && dvarValue[i])
        {
            v1 = I_CleanChar(dvarValue[i]);
            *pCh = v1;
            if (*pCh == 34)
                *pCh = 39;
            ++i;
            ++pCh;
        }
        *pCh = 0;
        Dvar_RegisterString(dvarName, (char *)dvarValue, DVAR_TEMP | DVAR_EXTERNAL, "Script defined user info dvar");
    }
}

void GScr_AllClientsPrint()
{
    if (Scr_GetNumParam())
    {
        SV_GameSendServerCommand(-1, SV_CMD_CAN_IGNORE, va("%c \"%s\"", 101, Scr_GetString(0)));
    }
}

void GScr_MapExists()
{
    const char *mapname; // [esp+0h] [ebp-4h]

    if (Scr_GetNumParam())
    {
        mapname = Scr_GetString(0);
        if (SV_MapExists((char*)mapname))
            Scr_AddInt(1);
        else
            Scr_AddInt(0);
    }
}

void GScr_IsValidGameType()
{
    const char *gametype; // [esp+0h] [ebp-4h]

    if (Scr_GetNumParam())
    {
        gametype = Scr_GetString(0);
        if (Scr_IsValidGameType(gametype))
            Scr_AddInt(1);
        else
            Scr_AddInt(0);
    }
}

void GScr_SetVoteString()
{
    if (Scr_GetNumParam())
    {
        SV_SetConfigstring(CS_VOTE_STRING, Scr_GetString(0));
        SV_SetConfigstring(CS_VOTE_TIME, va("%i %i", level.voteTime, Dvar_GetInt("sv_serverId")));
        SV_SetConfigstring(CS_VOTE_YES, va("%i", level.voteYes));
        SV_SetConfigstring(CS_VOTE_NO, va("%i", level.voteNo));
    }
}

void GScr_SetVoteTime()
{
    int32_t time; // [esp+0h] [ebp-4h]

    if (Scr_GetNumParam())
    {
        time = Scr_GetInt(0);
        SV_SetConfigstring(CS_VOTE_TIME, va("%i %i", time, Dvar_GetInt("sv_serverId")));
        SV_SetConfigstring(CS_VOTE_YES, va("%i", level.voteYes));
        SV_SetConfigstring(CS_VOTE_NO, va("%i", level.voteNo));
    }
}

void GScr_SetVoteYesCount()
{
    int32_t yes; // [esp+0h] [ebp-4h]

    if (Scr_GetNumParam())
    {
        yes = Scr_GetInt(0);
        SV_SetConfigstring(CS_VOTE_YES, va("%i", yes));
        SV_SetConfigstring(CS_VOTE_NO, va("%i", level.voteNo));
    }
}

void GScr_SetVoteNoCount()
{
    int32_t no; // [esp+0h] [ebp-4h]

    if (Scr_GetNumParam())
    {
        no = Scr_GetInt(0);
        SV_SetConfigstring(CS_VOTE_NO, va("%i", no));
    }
}

void GScr_KickPlayer()
{
    int32_t playernum; // [esp+0h] [ebp-4h]

    if (Scr_GetNumParam())
    {
        playernum = Scr_GetInt(0);
        Cbuf_AddText(0, va("tempBanClient %i\n", playernum));
    }
}

void GScr_BanPlayer()
{
    int32_t playernum; // [esp+0h] [ebp-4h]

    if (Scr_GetNumParam())
    {
        playernum = Scr_GetInt(0);
        Cbuf_AddText(0, va("banClient %i\n", playernum));
    }
}

void GScr_ClientPrint()
{
    gentity_s *ent; // [esp+4h] [ebp-4h]

    if (Scr_GetNumParam())
    {
        ent = Scr_GetEntity(0);
        SV_GameSendServerCommand(ent - g_entities, SV_CMD_CAN_IGNORE, va("%c \"%s\"", 101, Scr_GetString(1)));
    }
}

void GScr_OpenFile()
{
    char *fullpathname; // [esp+3Ch] [ebp-20h]
    int32_t filesize; // [esp+40h] [ebp-1Ch]
    const char *filename; // [esp+44h] [ebp-18h]
    int32_t tempFile; // [esp+48h] [ebp-14h] BYREF
    int32_t *f; // [esp+4Ch] [ebp-10h]
    const char *mode; // [esp+50h] [ebp-Ch]
    int32_t filenum; // [esp+58h] [ebp-4h]

    f = 0;
    if (Scr_GetNumParam() > 1)
    {
        filename = Scr_GetString(0);
        mode = Scr_GetString(1);
        for (filenum = 0; filenum < 1; ++filenum)
        {
            if (!level.openScriptIOFileHandles[filenum])
            {
                //f = (int32_t *)(4 * filenum + 23808484);
                f = &level.openScriptIOFileHandles[filenum];
                break;
            }
        }
        if (!f)
        {
            Com_Printf(CON_CHANNEL_PARSERSCRIPT, "OpenFile failed.  %i files already open\n", 1);
            Scr_AddInt(-1);
            return;
        }
        if (!strcmp(mode, "read"))
        {
            fullpathname = va("%s/%s", "scriptdata", filename);
            filesize = FS_FOpenFileByMode(fullpathname, &tempFile, FS_READ);
            if (filesize >= 0)
            {
                level.openScriptIOFileBuffers[filenum] = Z_VirtualAlloc(filesize + 1, "GScr_OpenFile", 10);
                FS_Read((uint8_t *)level.openScriptIOFileBuffers[filenum], filesize, tempFile);
                FS_FCloseFile(tempFile);
                level.openScriptIOFileBuffers[filenum][filesize] = 0;
                Com_BeginParseSession(filename);
                Com_SetCSV(1);
                level.currentScriptIOLineMark[filenum].lines = 0;
                Scr_AddInt(filenum);
            }
            else
            {
                Scr_AddInt(-1);
            }
            return;
        }
        if (!strcmp(mode, "write"))
        {
            *f = FS_FOpenTextFileWrite(va("%s/%s", "scriptdata", filename));
            if (!*f)
                goto LABEL_15;
        }
        else
        {
            if (strcmp(mode, "append"))
            {
                Com_Printf(CON_CHANNEL_PARSERSCRIPT, "Valid openfile modes are 'write', 'read', and 'append'\n");
                Scr_AddInt(-1);
                return;
            }
            if ((FS_FOpenFileByMode(va("%s/%s", "scriptdata", filename), f, FS_APPEND) & 0x80000000) != 0)
            {
            LABEL_15:
                Scr_AddInt(-1);
                return;
            }
        }
        Scr_AddInt(filenum);
    }
}

void GScr_CloseFile()
{
    int32_t filenum; // [esp+0h] [ebp-4h]

    if (Scr_GetNumParam())
    {
        filenum = Scr_GetInt(0);
        if ((uint32_t )filenum >= 2)
        {
            Com_Printf(CON_CHANNEL_PARSERSCRIPT, "CloseFile failed, invalid file number %i\n", filenum);
            Scr_AddInt(-1);
            return;
        }
        if (level.openScriptIOFileHandles[filenum])
        {
            if (level.openScriptIOFileBuffers[filenum])
                MyAssertHandler(
                    ".\\game_mp\\g_scr_main_mp.cpp",
                    6112,
                    0,
                    "%s",
                    "!((level.openScriptIOFileHandles[filenum] != 0) && (level.openScriptIOFileBuffers[filenum] != NULL))");
        }
        if (level.openScriptIOFileHandles[filenum])
        {
            FS_FCloseFile(level.openScriptIOFileHandles[filenum]);
            level.openScriptIOFileHandles[filenum] = 0;
        }
        else
        {
            if (!level.openScriptIOFileBuffers[filenum])
            {
                Com_Printf(CON_CHANNEL_PARSERSCRIPT, "CloseFile failed, file number %i was not open\n", filenum);
                Scr_AddInt(-1);
                return;
            }
            Com_EndParseSession();
            Z_VirtualFree(level.openScriptIOFileBuffers[filenum]);
            level.openScriptIOFileBuffers[filenum] = 0;
        }
        Scr_AddInt(1);
    }
}

void GScr_FPrintln()
{
    Scr_FPrint_internal(0);
}

void __cdecl Scr_FPrint_internal(bool commaBetweenFields)
{
    uint32_t  NumParam; // eax
    const char *s; // [esp+10h] [ebp-Ch]
    uint32_t  arg; // [esp+14h] [ebp-8h]
    int32_t filenum; // [esp+18h] [ebp-4h]

    if (Scr_GetNumParam() > 1)
    {
        filenum = Scr_GetInt(0);
        if ((uint32_t )filenum < 2)
        {
            if (level.openScriptIOFileHandles[filenum])
            {
                for (arg = 1; arg < Scr_GetNumParam(); ++arg)
                {
                    s = Scr_GetString(arg);
                    {
                        const size_t writeLen = strlen(s);
                        if (writeLen > UINT32_MAX)
                            Scr_Error("script file field is too long");
                        FS_Write(s, (uint32_t)writeLen, level.openScriptIOFileHandles[filenum]);
                    }
                    if (commaBetweenFields)
                        FS_Write((char*)",", 1u, level.openScriptIOFileHandles[filenum]);
                }
                FS_Write((char *)"\n", 1u, level.openScriptIOFileHandles[filenum]);
                NumParam = Scr_GetNumParam();
                Scr_AddInt(NumParam - 1);
            }
            else
            {
                Com_Printf(CON_CHANNEL_PARSERSCRIPT, "FPrintln failed, file number %i was not open for writing\n", filenum);
                Scr_AddInt(-1);
            }
        }
        else
        {
            Com_Printf(CON_CHANNEL_PARSERSCRIPT, "FPrintln failed, invalid file number %i\n", filenum);
            Scr_AddInt(-1);
        }
    }
    else
    {
        Com_Printf(CON_CHANNEL_PARSERSCRIPT, "fprintln requires at least 2 parameters (file, output)\n");
        Scr_AddInt(-1);
    }
}

void GScr_FPrintFields()
{
    Scr_FPrint_internal(1);
}

void GScr_FReadLn()
{
    int32_t v0; // eax
    int32_t ArgCountOnLine; // eax
    bool eof; // [esp+0h] [ebp-10h]
    const char *buf; // [esp+4h] [ebp-Ch] BYREF
    const char *token; // [esp+8h] [ebp-8h]
    int32_t filenum; // [esp+Ch] [ebp-4h]

    if (Scr_GetNumParam())
    {
        filenum = Scr_GetInt(0);
        if ((uint32_t )filenum < 2)
        {
            if (level.openScriptIOFileBuffers[filenum])
            {
                buf = level.openScriptIOFileBuffers[filenum];
                if (level.currentScriptIOLineMark[filenum].lines)
                {
                    Com_ParseReturnToMark(&buf, &level.currentScriptIOLineMark[filenum]);
                    Com_SkipRestOfLine(&buf);
                    Com_ParseSetMark(&buf, &level.currentScriptIOLineMark[filenum]);
                    token = (const char *)Com_Parse(&buf);
                    eof = *token == 0;
                    Com_ParseReturnToMark(&buf, &level.currentScriptIOLineMark[filenum]);
                    if (eof)
                    {
                        Scr_AddInt(-1);
                    }
                    else
                    {
                        ArgCountOnLine = Com_GetArgCountOnLine(&buf);
                        Scr_AddInt(ArgCountOnLine);
                    }
                }
                else
                {
                    Com_ParseSetMark(&buf, &level.currentScriptIOLineMark[filenum]);
                    v0 = Com_GetArgCountOnLine(&buf);
                    Scr_AddInt(v0);
                }
            }
            else
            {
                Com_Printf(CON_CHANNEL_PARSERSCRIPT, "freadln failed, file number %i was not open for reading\n", filenum);
                Scr_AddInt(-1);
            }
        }
        else
        {
            Com_Printf(CON_CHANNEL_PARSERSCRIPT, "freadln failed, invalid file number %i\n", filenum);
            Scr_AddInt(-1);
        }
    }
    else
    {
        Com_Printf(CON_CHANNEL_PARSERSCRIPT, "freadln requires a parameter - the file to read from\n");
        Scr_AddInt(-1);
    }
}

void GScr_FGetArg()
{
    const char *buf; // [esp+0h] [ebp-14h] BYREF
    int32_t arg; // [esp+4h] [ebp-10h]
    int32_t i; // [esp+8h] [ebp-Ch]
    const char *token; // [esp+Ch] [ebp-8h]
    int32_t filenum; // [esp+10h] [ebp-4h]

    if (Scr_GetNumParam() > 1)
    {
        filenum = Scr_GetInt(0);
        arg = Scr_GetInt(1);
        if ((uint32_t )filenum < 2)
        {
            if (arg >= 0)
            {
                if (level.openScriptIOFileBuffers[filenum])
                {
                    token = 0;
                    buf = level.openScriptIOFileBuffers[filenum];
                    Com_ParseReturnToMark(&buf, &level.currentScriptIOLineMark[filenum]);
                    for (i = 0; i <= arg; ++i)
                    {
                        token = (const char *)Com_ParseOnLine(&buf);
                        if (!*token)
                        {
                            Com_Printf(
                                CON_CHANNEL_PARSERSCRIPT,
                                "freadline failed, there aren't %i arguments on this line, there are only %i arguments\n",
                                arg + 1,
                                i);
                            Scr_AddString((char *)"");
                            return;
                        }
                    }
                    Scr_AddString((char *)token);
                }
                else
                {
                    Com_Printf(CON_CHANNEL_PARSERSCRIPT, "freadline failed, file number %i was not open for reading\n", filenum);
                    Scr_AddString((char *)"");
                }
            }
            else
            {
                Com_Printf(CON_CHANNEL_PARSERSCRIPT, "freadline failed, invalid argument number %i\n", arg);
                Scr_AddString((char *)"");
            }
        }
        else
        {
            Com_Printf(CON_CHANNEL_PARSERSCRIPT, "freadline failed, invalid file number %i\n", filenum);
            Scr_AddString((char *)"");
        }
    }
    else
    {
        Com_Printf(CON_CHANNEL_PARSERSCRIPT, "freadline requires at least 2 parameters (file, string)\n");
        Scr_AddString((char *)"");
    }
}

void __cdecl GScr_GetStat(scr_entref_t entref)
{
    const char *v1; // eax
    gentity_s *playerEnt; // [esp+0h] [ebp-Ch]
    int32_t index; // [esp+4h] [ebp-8h]
    int32_t value; // [esp+8h] [ebp-4h]

    playerEnt = GetEntity(entref);
    index = Scr_GetInt(0);
    if (!playerEnt->client)
        Scr_Error("getstat: entity must be a player entity");
    if ((uint32_t )index >= 0xDAC)
    {
        v1 = va("getstat: invalid index %i", index);
        Scr_Error(v1);
    }
    if (playerEnt->client->sess.connected <= CON_DISCONNECTED)
        Scr_Error("getstat: called on a disconnected player");
    value = SV_GetClientStat(playerEnt->s.number, index);
    Scr_AddInt(value);
}

void __cdecl GScr_SetStat(scr_entref_t entref)
{
    const char *v1; // eax
    const char *v2; // eax
    const char *v3; // eax
    gentity_s *playerEnt; // [esp+4h] [ebp-10h]
    VariableUnion index; // [esp+8h] [ebp-Ch]
    uint32_t  value; // [esp+Ch] [ebp-8h]
    int32_t argc; // [esp+10h] [ebp-4h]

    playerEnt = GetEntity(entref);
    if (!playerEnt->client)
        Scr_Error("setstat: entity must be a player entity");
    argc = Scr_GetNumParam();
    index.intValue = 0;
    value = 0;
    if (argc == 2)
    {
        index.intValue = Scr_GetInt(0);
        if (index.intValue >= 0xDACu)
        {
            v1 = va("setstat: invalid index %i", index.intValue);
            Scr_ParamError(0, v1);
        }
        value = Scr_GetInt(1);
        if (index.intValue < 2000 && value >= 0x100)
        {
            v2 = va("setstat: index %i is a byte value, and you're trying to set it to %i", index.intValue, value);
            Scr_ParamError(1u, v2);
        }
    }
    else
    {
        v3 = va("setstat: takes 2 arguments, got %i.\n", argc);
        Scr_Error(v3);
    }
    SV_SetClientStat(playerEnt->s.number, index.intValue, value);
}

void __cdecl GScr_SetTeamForTrigger(scr_entref_t entref)
{
    uint16_t team; // [esp+0h] [ebp-8h]
    gentity_s *ent; // [esp+4h] [ebp-4h]

    ent = GetEntity(entref);
    if (ent->classname != scr_const.trigger_use && ent->classname != scr_const.trigger_use_touch)
    {
        Scr_Error(va("setteamfortrigger: trigger entity must be of type %s or %s", SL_ConvertToString(scr_const.trigger_use), SL_ConvertToString(scr_const.trigger_use_touch)));
    }
    team = Scr_GetConstString(0);
    if (team == scr_const.allies)
    {
        ent->team = TEAM_ALLIES;
    }
    else if (team == scr_const.axis)
    {
        ent->team = TEAM_AXIS;
    }
    else if (team == scr_const.none)
    {
        ent->team = TEAM_FREE;
    }
    else
    {
        Scr_Error(va("setteamfortrigger: invalid team used must be %s, %s or %s", SL_ConvertToString(scr_const.allies), SL_ConvertToString(scr_const.axis), SL_ConvertToString(scr_const.none)));
    }
}

void __cdecl GScr_ClientClaimTrigger(scr_entref_t entref)
{
    gentity_s *clientEnt; // [esp+0h] [ebp-8h]
    gentity_s *triggerEnt; // [esp+4h] [ebp-4h]

    clientEnt = GetEntity(entref);
    if (!clientEnt->client)
        Scr_Error("clientclaimtrigger: claimer must be a client.");
    triggerEnt = Scr_GetEntity(0);
    if (triggerEnt->classname != scr_const.trigger_use && triggerEnt->classname != scr_const.trigger_use_touch)
    {
        Scr_Error(va("clientclaimtrigger: trigger entity must be of type %s or %s", SL_ConvertToString(scr_const.trigger_use), SL_ConvertToString(scr_const.trigger_use_touch)));
    }
    if (triggerEnt->item[1].ammoCount == ENTITYNUM_NONE || triggerEnt->item[1].ammoCount == clientEnt->client->ps.clientNum)
        triggerEnt->item[1].ammoCount = clientEnt->client->ps.clientNum;
}

void __cdecl GScr_ClientReleaseTrigger(scr_entref_t entref)
{
    gentity_s *clientEnt; // [esp+0h] [ebp-8h]
    gentity_s *triggerEnt; // [esp+4h] [ebp-4h]

    clientEnt = GetEntity(entref);
    if (!clientEnt->client)
        Scr_Error("clientreleasetrigger: releaser must be a client.");
    triggerEnt = Scr_GetEntity(0);
    if (triggerEnt->classname != scr_const.trigger_use && triggerEnt->classname != scr_const.trigger_use_touch)
    {
        Scr_Error(va("clientreleasetrigger: trigger entity must be of type %s or %s", SL_ConvertToString(scr_const.trigger_use), SL_ConvertToString(scr_const.trigger_use_touch)));
    }
    if (triggerEnt->item[1].ammoCount == clientEnt->client->ps.clientNum)
        triggerEnt->item[1].ammoCount = ENTITYNUM_NONE;
}

void __cdecl GScr_ReleaseClaimedTrigger(scr_entref_t entref)
{
    gentity_s *triggerEnt; // [esp+0h] [ebp-4h]

    triggerEnt = GetEntity(entref);
    if (triggerEnt->classname != scr_const.trigger_use && triggerEnt->classname != scr_const.trigger_use_touch)
    {
        Scr_Error(va("releaseclaimedtrigger: trigger entity must be of type %s or %s", SL_ConvertToString(scr_const.trigger_use), SL_ConvertToString(scr_const.trigger_use_touch)));
    }
    triggerEnt->item[1].ammoCount = ENTITYNUM_NONE;
}

void GScr_SetMapCenter()
{
    float mapCenter[3]; // [esp+0h] [ebp-Ch] BYREF

    if (Scr_GetNumParam() != 1)
        Scr_Error("Expected 1 argument to setMapCenter()");
    Scr_GetVector(0, mapCenter);
    SV_SetMapCenter(mapCenter);
}

void GScr_SetGameEndTime()
{
    VariableUnion v0; // eax

    if (Scr_GetNumParam() != 1)
        Scr_Error("Expected 1 argument to setGameEndTime()");
    v0.intValue = Scr_GetInt(0);
    SV_SetGameEndTime(v0.intValue);
}

void GScr_SetMiniMap()
{
    float v1; // [esp+20h] [ebp-58h]
    float v2; // [esp+2Ch] [ebp-4Ch]
    float diff; // [esp+30h] [ebp-48h]
    float diff_4; // [esp+34h] [ebp-44h]
    float upperLeft; // [esp+38h] [ebp-40h]
    float upperLeft_4; // [esp+3Ch] [ebp-3Ch]
    const char *material; // [esp+40h] [ebp-38h]
    char northYawString[32]; // [esp+44h] [ebp-34h] BYREF
    float north[2]; // [esp+68h] [ebp-10h]
    float lowerRight[2]; // [esp+70h] [ebp-8h]

    if (Scr_GetNumParam() != 5)
        Scr_Error("Expecting 5 arguments");
    material = Scr_GetString(0);
    upperLeft = Scr_GetFloat(1);
    upperLeft_4 = Scr_GetFloat(2);
    lowerRight[0] = Scr_GetFloat(3);
    lowerRight[1] = Scr_GetFloat(4);
    SV_GetConfigstring(CS_NORTHYAW, northYawString, 32);
    v1 = atof(northYawString);
    v2 = DEG2RAD( v1 );
    north[0] = cos(v2);
    north[1] = sin(v2);
    diff = lowerRight[0] - upperLeft;
    diff_4 = lowerRight[1] - upperLeft_4;
    level.compassMapWorldSize[0] = diff * north[1] - diff_4 * north[0];
    level.compassMapWorldSize[1] = -diff * north[0] - diff_4 * north[1];
    if (level.compassMapWorldSize[0] < 0.0 || level.compassMapWorldSize[1] < 0.0)
        Scr_Error(
            "lower-right X and Y coordinates must be both south and east of upper-left X and Y coordinates in terms of the northyaw");
    level.compassMapUpperLeft[0] = upperLeft;
    level.compassMapUpperLeft[1] = upperLeft_4;
    SV_SetConfigstring(CS_MINIMAP, va("\"%s\" %f %f %f %f", material, upperLeft, upperLeft_4, lowerRight[0], lowerRight[1]));
}

bool GScr_SetTeamRadar()
{
    bool result; // al
    bool radarAvailable; // [esp+3h] [ebp-5h]
    uint16_t team; // [esp+4h] [ebp-4h]

    team = Scr_GetConstString(0);
    if (team != scr_const.allies && team != scr_const.axis && team != scr_const.none)
    {
        Scr_ParamError(0, va("Illegal team string '%s'. Must be allies, axis, or none.", SL_ConvertToString(team)));
    }
    radarAvailable = Scr_GetInt(1) != 0;
    if (team == scr_const.allies)
    {
        result = radarAvailable;
        level.teamHasRadar[TEAM_ALLIES] = radarAvailable;
    }
    else if (team == scr_const.axis)
    {
        result = radarAvailable;
        level.teamHasRadar[TEAM_AXIS] = radarAvailable;
    }
    else
    {
        iassert(team == scr_const.none);
        result = radarAvailable;
        level.teamHasRadar[TEAM_FREE] = radarAvailable;
    }
    return result;
}

void GScr_GetTeamRadar()
{
    bool radarAvailable; // [esp+3h] [ebp-5h]
    uint16_t team; // [esp+4h] [ebp-4h]

    team = Scr_GetConstString(0);
    if (team == scr_const.allies)
    {
        radarAvailable = level.teamHasRadar[TEAM_ALLIES];
    }
    else if (team == scr_const.axis)
    {
        radarAvailable = level.teamHasRadar[TEAM_AXIS];
    }
    else
    {
        if (team != scr_const.none)
        {
            Scr_ParamError(0, va("Illegal team string '%s'. Must be allies, axis, or none.", SL_ConvertToString(team)));
            return;
        }
        radarAvailable = level.teamHasRadar[TEAM_FREE];
    }
    Scr_AddInt(radarAvailable);
}

void GScr_GetArrayKeys()
{
    if (Scr_GetPointerType(0) != VAR_ARRAY)
    {
        Scr_ParamError(0, va("Parameter (%s) must be an array", Scr_GetTypeName(0)));
    }
    Scr_AddArrayKeys(Scr_GetObject(0));
}

static void IW4Campaign_AddArrayKey(uint32_t variable)
{
    if (!variable)
    {
        Scr_AddUndefined();
        return;
    }

    const VariableValue key = Scr_GetArrayIndexValue(GetVariableName(variable));
    if (key.type == VAR_STRING)
        Scr_AddConstString(key.u.stringValue);
    else if (key.type == VAR_INTEGER)
        Scr_AddInt(key.u.intValue);
    else
        Scr_Error("Unsupported array key type");
}

static uint32_t IW4Campaign_GetKeyArray()
{
    if (Scr_GetPointerType(0) != VAR_ARRAY)
        Scr_ParamError(0, "Parameter must be an array");
    return Scr_GetObject(0);
}

static void IW4Campaign_GetFirstArrayKey()
{
    IW4Campaign_AddArrayKey(FindFirstSibling(IW4Campaign_GetKeyArray()));
}

static void IW4Campaign_GetNextArrayKey()
{
    const uint32_t array = IW4Campaign_GetKeyArray();
    uint32_t variable = 0;
    if (Scr_GetType(1) == VAR_STRING)
        variable = FindVariable(array, Scr_GetConstString(1));
    else if (Scr_GetType(1) == VAR_INTEGER)
    {
        const int key = Scr_GetInt(1);
        if (IsValidArrayIndex(key))
            variable = FindArrayVariable(array, key);
    }
    else
        Scr_ParamError(1, "Array key must be a string or integer");

    if (!variable)
        Scr_ParamError(1, "Array key does not exist");
    IW4Campaign_AddArrayKey(FindNextSibling(variable));
}

void __cdecl GScr_IsOnLadder(scr_entref_t entref)
{
    gentity_s *ent; // [esp+0h] [ebp-4h]

    ent = GetEntity(entref);
    if (!ent->client)
        Scr_Error("setstat: entity must be a player entity");
    Scr_AddBool((ent->client->ps.pm_flags & PMF_LADDER) != 0);
}

void __cdecl GScr_IsMantling(scr_entref_t entref)
{
    gentity_s *ent; // [esp+0h] [ebp-4h]

    ent = GetEntity(entref);
    if (!ent->client)
        Scr_Error("setstat: entity must be a player entity");
    Scr_AddBool((ent->client->ps.pm_flags & PMF_MANTLE) != 0);
}

void __cdecl GScr_StartRagdoll(scr_entref_t entref)
{
    trType_t v1; // [esp+0h] [ebp-10h]
    trType_t trType; // [esp+4h] [ebp-Ch]
    gentity_s *ent; // [esp+Ch] [ebp-4h]

    ent = GetEntity(entref);
    if (Scr_GetNumParam())
        Scr_GetInt(0);
    trType = ent->s.lerp.pos.trType;
    if (trType == TR_INTERPOLATE)
    {
        ent->s.lerp.pos.trType = TR_RAGDOLL_INTERPOLATE;
    }
    else if (trType == TR_GRAVITY)
    {
        ent->s.lerp.pos.trType = TR_RAGDOLL_GRAVITY;
    }
    else
    {
        ent->s.lerp.pos.trType = TR_FIRST_RAGDOLL;
    }
    v1 = ent->s.lerp.apos.trType;
    if (v1 == TR_INTERPOLATE)
    {
        ent->s.lerp.apos.trType = TR_RAGDOLL_INTERPOLATE;
    }
    else if (v1 == TR_GRAVITY)
    {
        ent->s.lerp.apos.trType = TR_RAGDOLL_GRAVITY;
    }
    else
    {
        ent->s.lerp.apos.trType = TR_FIRST_RAGDOLL;
    }
}

void __cdecl GScr_StartRagdollFromImpact(scr_entref_t entref)
{
    gentity_s *ent = GetEntity(entref);
    if (Scr_GetNumParam() < 2)
    {
        Scr_Error("startRagdollFromImpact requires at least 2 parameters");
        return;
    }
    if (!ent->actor)
    {
        Scr_ObjectError("startRagdollFromImpact must be called on an actor");
        return;
    }

    // IW4 scripts pass either a hit-location string (for example
    // self.damagelocation) or a world-point vector, followed by the launch
    // direction. Validate both authored forms. This shared server trajectory
    // path has no per-bone impact channel, so the direction is applied to the
    // actor's initial ragdoll trajectory while its base pose is sampled now.
    float impactPoint[3];
    const int impactLocationType = Scr_GetType(0);
    if (impactLocationType == VAR_STRING || impactLocationType == VAR_ISTRING)
    {
        (void)Scr_GetConstString(0);
    }
    else if (impactLocationType == VAR_VECTOR)
    {
        Scr_GetVector(0, impactPoint);
    }
    else
    {
        Scr_ParamError(0, "impact location must be a string or vector");
        return;
    }

    float launchDirection[3];
    float currentOrigin[3];
    float currentAngles[3];
    Scr_GetVector(1, launchDirection);
    BG_EvaluateTrajectory(&ent->s.lerp.pos, level.time, currentOrigin);
    BG_EvaluateTrajectory(&ent->s.lerp.apos, level.time, currentAngles);

    ent->s.lerp.pos.trType = TR_FIRST_RAGDOLL;
    ent->s.lerp.pos.trTime = level.time;
    ent->s.lerp.pos.trDuration = 0;
    Vec3Copy(currentOrigin, ent->s.lerp.pos.trBase);
    Vec3Copy(launchDirection, ent->s.lerp.pos.trDelta);

    ent->s.lerp.apos.trType = TR_FIRST_RAGDOLL;
    ent->s.lerp.apos.trTime = level.time;
    ent->s.lerp.apos.trDuration = 0;
    Vec3Copy(currentAngles, ent->s.lerp.apos.trBase);
    ent->s.lerp.apos.trDelta[0] = 0.0f;
    ent->s.lerp.apos.trDelta[1] = 0.0f;
    ent->s.lerp.apos.trDelta[2] = 0.0f;
}

void __cdecl GScr_IsRagdoll(scr_entref_t entref)
{
    bool isRagdoll; // [esp+0h] [ebp-Ch]
    gentity_s *ent; // [esp+8h] [ebp-4h]

    ent = GetEntity(entref);
    isRagdoll = Com_IsRagdollTrajectory(&ent->s.lerp.pos);
    Scr_AddInt(isRagdoll);
}

void __cdecl GScr_GetCorpseAnim(scr_entref_t entref)
{
    const char *v1; // eax
    XAnim_s *treeAnims; // [esp+0h] [ebp-14h]
    gentity_s *ent; // [esp+8h] [ebp-Ch]
    scr_anim_s anim; // [esp+Ch] [ebp-8h]
    corpseInfo_t *corpseInfo; // [esp+10h] [ebp-4h]

    ent = GetEntity(entref);
    if (ent->s.eType == ET_PLAYER_CORPSE)
    {
        corpseInfo = &g_scr_data.playerCorpseInfo[G_GetPlayerCorpseIndex(ent)];
        anim.index = ent->s.legsAnim & 0xFDFF;
        treeAnims = XAnimGetAnims(corpseInfo->tree);
        anim.tree = Scr_GetAnimsIndex(treeAnims);
        Scr_AddAnim(anim);
    }
    else
    {
        v1 = va("Only valid on player corpses");
        Scr_Error(v1);
    }
}

void __cdecl ScrCmd_ItemWeaponSetAmmo(scr_entref_t entref)
{
    const char *v1; // eax
    int32_t v2; // edx
    VariableUnion v3; // [esp+0h] [ebp-24h]
    int32_t reserveAmmo; // [esp+Ch] [ebp-18h]
    int32_t clipAmmo; // [esp+10h] [ebp-14h]
    uint32_t  altIndex; // [esp+14h] [ebp-10h]
    WeaponDef *weapDef; // [esp+1Ch] [ebp-8h]
    gentity_s *itemEnt; // [esp+20h] [ebp-4h]

    itemEnt = GetEntity(entref);
    if (itemEnt->s.eType != ET_ITEM)
        Scr_Error("Entity is not an item.");
    if (bg_itemlist[itemEnt->s.index.brushmodel].giType != IT_WEAPON)
        Scr_Error("Item entity is not a weapon.");
    clipAmmo = Scr_GetInt(0);
    if (clipAmmo < 0)
        Scr_ParamError(0, "Ammo count must not be negative");
    reserveAmmo = Scr_GetInt(1);
    if (reserveAmmo < 0)
        Scr_ParamError(1u, "Ammo count must not be negative");
    altIndex = 0;
    if (Scr_GetNumParam() > 2)
    {
        altIndex = Scr_GetInt(2);
        if (altIndex >= 2)
        {
            v1 = va("Value out of range.  Allowed values: 0 to %i", 2);
            Scr_ParamError(2u, v1);
        }
    }
    v2 = itemEnt->item[altIndex].index % 128;
    if (v2 > 0)
    {
        weapDef = BG_GetWeaponDef(v2);
        if (weapDef->iClipSize < 0)
            MyAssertHandler(".\\game_mp\\g_scr_main_mp.cpp", 7335, 0, "%s", "weapDef->iClipSize >= 0");
        if (weapDef->iClipSize < clipAmmo)
            v3.intValue = weapDef->iClipSize;
        else
            v3.intValue = clipAmmo;
        itemEnt->item[altIndex].ammoCount = reserveAmmo;
        itemEnt->item[altIndex].clipAmmoCount = v3.intValue;
    }
}

void __cdecl Scr_SetOrigin(gentity_s *ent, int32_t i)
{
    float org[3]; // [esp+0h] [ebp-Ch] BYREF

    Scr_GetVector(0, org);
    G_SetOrigin(ent, org);
    if (ent->r.linked)
        SV_LinkEntity(ent);
}

void __cdecl Scr_SetAngles(gentity_s *ent, int32_t i)
{
    float angles[3]; // [esp+0h] [ebp-Ch] BYREF

    Scr_GetVector(0, angles);
    G_SetAngle(ent, angles);
}

void __cdecl Scr_SetHealth(gentity_s *ent, int32_t i)
{
    int32_t health; // [esp+0h] [ebp-4h]

    health = Scr_GetInt(0);
    if (ent->client)
    {
        ent->health = health;
        ent->client->ps.stats[STAT_HEALTH] = health;
    }
    else
    {
        ent->maxHealth = health;
        ent->health = health;
    }
}

void __cdecl GScr_AddEntity(gentity_s *pEnt)
{
    if (pEnt)
        Scr_AddEntity(pEnt);
    else
        Scr_AddUndefined();
}

int32_t Scr_ParseGameTypeList_LoadObj()
{
    const char *v0; // eax
    const char *v1; // eax
    int32_t result; // eax
    char *qpath; // [esp+10h] [ebp-1430h]
    char *src; // [esp+14h] [ebp-142Ch]
    uint8_t buffer[1024]; // [esp+18h] [ebp-1428h] BYREF
    char *data_p; // [esp+418h] [ebp-1028h] BYREF
    char *s0; // [esp+41Ch] [ebp-1024h]
    char listbuf[4096]; // [esp+420h] [ebp-1020h] BYREF
    int32_t f; // [esp+1424h] [ebp-1Ch] BYREF
    size_t v10; // [esp+1428h] [ebp-18h]
    int32_t v11; // [esp+142Ch] [ebp-14h]
    int32_t len; // [esp+1430h] [ebp-10h]
    int32_t i; // [esp+1434h] [ebp-Ch]
    char *dest; // [esp+1438h] [ebp-8h]
    int32_t FileList; // [esp+143Ch] [ebp-4h]

    memset((uint8_t *)g_scr_data.gametype.list, 0, sizeof(g_scr_data.gametype.list));
    v11 = 0;
    FileList = FS_GetFileList("maps/mp/gametypes", "gsc", FS_LIST_PURE_ONLY, listbuf, 4096);
    src = listbuf;
    for (i = 0; i < FileList; ++i)
    {
        v10 = strlen(src);
        if (*src == 95)
        {
            src += v10 + 1;
        }
        else
        {
            if (v10 >= 4 && !I_stricmp(&src[v10 - 4], ".gsc"))
                src[v10 - 4] = 0;
            if (v11 == 32)
            {
                Com_Printf(CON_CHANNEL_PARSERSCRIPT, "Too many game type scripts found! Only loading the first %i\n", 31);
                break;
            }
            dest = g_scr_data.gametype.list[v11].pszScript;
            I_strncpyz(dest, src, 64);
            //strlwr(dest);
            _strlwr(dest);
            qpath = va("maps/mp/gametypes/%s.txt", src);
            len = FS_FOpenFileByMode(qpath, &f, FS_READ);
            if (len > 0 && len < 1024)
            {
                FS_Read(buffer, len, f);
                data_p = (char *)buffer;
                s0 = (char *)Com_Parse((const char **)&data_p);
                I_strncpyz(dest + 64, s0, 64);
                s0 = (char *)Com_Parse((const char **)&data_p);
                *((_DWORD *)dest + 32) = s0 && !I_stricmp(s0, "team");
            }
            else
            {
                if (len > 0)
                {
                    v1 = va("maps/mp/gametypes/%s.txt", src);
                    Com_PrintWarning(CON_CHANNEL_PARSERSCRIPT, "WARNING: GameType description file %s is too big to load.\n", v1);
                }
                else
                {
                    v0 = va("maps/mp/gametypes/%s.txt", src);
                    Com_PrintWarning(CON_CHANNEL_PARSERSCRIPT, "WARNING: Could not load GameType description file %s for gametype %s\n", v0, src);
                }
                I_strncpyz(dest + 64, dest, 64);
                *((_DWORD *)dest + 32) = 0;
            }
            ++v11;
            if (len > 0)
                FS_FCloseFile(f);
            src += v10 + 1;
        }
    }
    result = v11;
    g_scr_data.gametype.iNumGameTypes = v11;
    return result;
}

void __cdecl Scr_ParseGameTypeList()
{
    if (IsFastFileLoad())
        Scr_ParseGameTypeList_FastFile();
    else
        Scr_ParseGameTypeList_LoadObj();
}

XAssetHeader Scr_ParseGameTypeList_FastFile()
{
    XAssetHeader result; // eax
    const char *v1; // eax
    const char *v2; // eax
    size_t v3; // [esp+0h] [ebp-44h]
    char *fullname; // [esp+1Ch] [ebp-28h]
    RawFile *rawfile; // [esp+20h] [ebp-24h]
    const char *pszFileName; // [esp+24h] [ebp-20h]
    const char *pBuffParse; // [esp+28h] [ebp-1Ch] BYREF
    const char *pToken; // [esp+2Ch] [ebp-18h]
    int32_t iNumGameTypes; // [esp+30h] [ebp-14h]
    RawFile *gametypesFile; // [esp+38h] [ebp-Ch]
    const char *gametypesBuf; // [esp+3Ch] [ebp-8h] BYREF
    gameTypeScript_t *pGameType; // [esp+40h] [ebp-4h]

    memset((uint8_t *)g_scr_data.gametype.list, 0, sizeof(g_scr_data.gametype.list));
    iNumGameTypes = 0;
    result.xmodelPieces = DB_FindXAssetHeader(ASSET_TYPE_RAWFILE, "maps/mp/gametypes/_gametypes.txt").xmodelPieces;
    gametypesFile = (RawFile *)result.xmodelPieces;
    if (result.xmodelPieces)
    {
        gametypesBuf = gametypesFile->buffer;
        while (1)
        {
            result.xmodelPieces = (XModelPieces *)Com_Parse(&gametypesBuf);
            pszFileName = (const char *)result.xmodelPieces;
            if (!gametypesBuf)
                break;
            if (iNumGameTypes == 32)
            {
                Com_Printf(CON_CHANNEL_PARSERSCRIPT, "Too many game type scripts found! Only loading the first %i\n", 31);
                break;
            }
            pGameType = &g_scr_data.gametype.list[iNumGameTypes];
            I_strncpyz(pGameType->pszScript, (char *)result.xmodelPieces, 64);
            I_strlwr(pGameType->pszScript);
            fullname = va("maps/mp/gametypes/%s.txt", pszFileName);
            rawfile = DB_FindXAssetHeader(ASSET_TYPE_RAWFILE, fullname).rawfile;
            if (rawfile)
                v3 = strlen(rawfile->buffer);
            else
                v3 = 0;
            if (v3 > 0 && v3 < 1024)
            {
                if (!rawfile)
                    MyAssertHandler(".\\game_mp\\g_scr_main_mp.cpp", 8047, 0, "%s", "rawfile");
                pBuffParse = rawfile->buffer;
                pToken = (const char *)Com_Parse(&pBuffParse);
                I_strncpyz(pGameType->pszName, (char *)pToken, 64);
                pToken = (const char *)Com_Parse(&pBuffParse);
                pGameType->bTeamBased = pToken && !I_stricmp(pToken, "team");
            }
            else
            {
                if (v3 > 0)
                {
                    v2 = va("maps/mp/gametypes/%s.txt", pszFileName);
                    Com_PrintWarning(CON_CHANNEL_PARSERSCRIPT, "WARNING: GameType description file %s is too big to load.\n", v2);
                }
                else
                {
                    v1 = va("maps/mp/gametypes/%s.txt", pszFileName);
                    Com_PrintWarning(
                        CON_CHANNEL_PARSERSCRIPT,
                        "WARNING: Could not load GameType description file %s for gametype %s\n",
                        v1,
                        pszFileName);
                }
                I_strncpyz(pGameType->pszName, pGameType->pszScript, 64);
                pGameType->bTeamBased = 0;
            }
            ++iNumGameTypes;
        }
    }
    g_scr_data.gametype.iNumGameTypes = iNumGameTypes;
    return result;
}

char *__cdecl Scr_GetGameTypeNameForScript(const char *pszGameTypeScript)
{
    int32_t i; // [esp+0h] [ebp-4h]

    for (i = 0; i < g_scr_data.gametype.iNumGameTypes; ++i)
    {
        if (!I_stricmp(g_scr_data.gametype.list[i].pszScript, pszGameTypeScript))
            return g_scr_data.gametype.list[i].pszName;
    }
    return 0;
}

bool __cdecl Scr_IsValidGameType(const char *pszGameType)
{
    return Scr_GetGameTypeNameForScript(pszGameType) != 0;
}

void __cdecl Scr_LoadGameType()
{
    uint16_t t; // [esp+0h] [ebp-4h]

    if (!g_scr_data.gametype.main)
        MyAssertHandler(".\\game_mp\\g_scr_main_mp.cpp", 8108, 0, "%s", "g_scr_data.gametype.main");
    t = Scr_ExecThread(g_scr_data.gametype.main, 0);
    Scr_FreeThread(t);
#if defined(KISAK_UNIFIED_T5_PROVIDER)
    if (T5GameplaySession::Active())
        Com_Printf(CON_CHANNEL_SERVER,"T5 IW3 gametype main reached first yield or return.\n");
#endif
}

void __cdecl Scr_StartupGameType()
{
    uint16_t callback; // [esp+0h] [ebp-4h]

    if (!g_scr_data.gametype.startupgametype)
        return;
    callback = Scr_ExecThread(g_scr_data.gametype.startupgametype, 0);
    Scr_FreeThread(callback);
}

void __cdecl Scr_PlayerConnect(gentity_s *self)
{
    uint16_t callback; // [esp+0h] [ebp-4h]

    if (!g_scr_data.gametype.playerconnect)
        return;
    callback = Scr_ExecEntThread(self, g_scr_data.gametype.playerconnect, 0);
    Scr_FreeThread(callback);
}

void __cdecl Scr_PlayerDisconnect(gentity_s *self)
{
    uint16_t callback; // [esp+0h] [ebp-4h]

    if (!g_scr_data.gametype.playerdisconnect)
        return;
    callback = Scr_ExecEntThread(self, g_scr_data.gametype.playerdisconnect, 0);
    Scr_FreeThread(callback);
}

void __cdecl Scr_PlayerDamage(
    gentity_s *self,
    gentity_s *inflictor,
    gentity_s *attacker,
    int32_t damage,
    int32_t dflags,
    uint32_t  meansOfDeath,
    uint32_t  iWeapon,
    const float *vPoint,
    const float *vDir,
    hitLocation_t hitLoc,
    int32_t timeOffset,
    uint32_t modelIndex)
{
    uint16_t HitLocationString; // ax
    WeaponDef *WeaponDef; // eax
    uint16_t callback; // [esp+0h] [ebp-4h]

    if (!g_scr_data.gametype.playerdamage)
        return;
    Scr_AddInt(timeOffset);
    // WaW's co-op callback has an additional modelIndex argument between
    // hit location and the final time offset; IW3 MP keeps its ten arguments.
    if (DB_IsT4CoopSession())
        Scr_AddInt(modelIndex);
    HitLocationString = G_GetHitLocationString(hitLoc);
    Scr_AddConstString(HitLocationString);
    GScr_AddVector(vDir);
    GScr_AddVector(vPoint);
    WeaponDef = BG_GetWeaponDef(iWeapon);
    Scr_AddString((char *)WeaponDef->szInternalName);
    if (meansOfDeath < MOD_NUM)
        Scr_AddConstString(*modNames[meansOfDeath]);
    else
        Scr_AddString("badMOD");
    Scr_AddInt(dflags);
    Scr_AddInt(damage);
    GScr_AddEntity(attacker);
    GScr_AddEntity(inflictor);
    callback = Scr_ExecEntThread(self, g_scr_data.gametype.playerdamage, DB_IsT4CoopSession() ? 11u : 10u);
    Scr_FreeThread(callback);
}

void __cdecl Scr_PlayerKilled(
    gentity_s *self,
    gentity_s *inflictor,
    gentity_s *attacker,
    int32_t damage,
    uint32_t  meansOfDeath,
    uint32_t  iWeapon,
    const float *vDir,
    hitLocation_t hitLoc,
    int32_t psTimeOffset,
    int32_t deathAnimDuration)
{
    uint16_t HitLocationString; // ax
    WeaponDef *WeaponDef; // eax
    uint16_t callback; // [esp+0h] [ebp-4h]

    if (!g_scr_data.gametype.playerkilled)
        return;
    if (DB_IsIW4WorldSession())
    {
        static unsigned iw4DeathTraceCount = 0;
        if (iw4DeathTraceCount < 32)
        {
            Com_Printf(CON_CHANNEL_SCRIPT,
                "IW4 death callback trace %u: victim=%u attacker=%u weapon=%u activeFrames=%d callbackHandle=%d.\n",
                iw4DeathTraceCount, self ? self->s.number : UINT32_MAX,
                attacker ? attacker->s.number : UINT32_MAX, iWeapon,
                scrVmPub.function_count, g_scr_data.gametype.playerkilled);
            const int firstFrame = scrVmPub.function_count > 8 ? scrVmPub.function_count - 8 : 0;
            for (int frame = firstFrame; frame < scrVmPub.function_count && frame < ARRAY_COUNT(scrVmPub.function_frame_start); ++frame)
            {
                const char *codePos = scrVmPub.function_frame_start[frame].fs.pos;
                char *fileName = nullptr;
                int lineNumber = 0;
                if (codePos)
                    Scr_GetFileAndLine(codePos, &fileName, &lineNumber);
                Com_Printf(CON_CHANNEL_SCRIPT,
                    "IW4 death callback caller frame %d: %s:%d function=%s code=%p.\n",
                    frame, fileName ? fileName : "<unknown>", lineNumber,
                    codePos ? Scr_PrevCodePosFunctionName(const_cast<char *>(codePos)) : "<null>", codePos);
            }
            ++iw4DeathTraceCount;
        }
    }
    Scr_AddInt(deathAnimDuration);
    Scr_AddInt(psTimeOffset);
    HitLocationString = G_GetHitLocationString(hitLoc);
    Scr_AddConstString(HitLocationString);
    GScr_AddVector(vDir);
    WeaponDef = BG_GetWeaponDef(iWeapon);
    Scr_AddString((char *)WeaponDef->szInternalName);
    if (meansOfDeath < MOD_NUM)
        Scr_AddConstString(*modNames[meansOfDeath]);
    else
        Scr_AddString("badMOD");
    Scr_AddInt(damage);
    GScr_AddEntity(attacker);
    GScr_AddEntity(inflictor);
    callback = Scr_ExecEntThread(self, g_scr_data.gametype.playerkilled, 9u);
    Scr_FreeThread(callback);
}

#if defined(KISAK_T4_ACTOR_RUNTIME)
void __cdecl Scr_ActorKilled(
    gentity_s *self,
    gentity_s *inflictor,
    gentity_s *attacker,
    int32_t damage,
    uint32_t meansOfDeath,
    uint32_t iWeapon,
    float *vDir,
    hitLocation_t hitLoc,
    int32_t psTimeOffset)
{
    const int callbackHandle = s_t4ExtraCallbacks.actorKilled;
    if (!callbackHandle)
        return;

    Scr_AddInt(psTimeOffset);
    Scr_AddConstString(G_GetHitLocationString(hitLoc));
    GScr_AddVector(vDir);
    Scr_AddString((char *)BG_GetWeaponDef(iWeapon)->szInternalName);
    if (meansOfDeath < MOD_NUM)
        Scr_AddConstString(*modNames[meansOfDeath]);
    else
        Scr_AddString("badMOD");
    Scr_AddInt(damage);
    GScr_AddEntity(attacker);
    GScr_AddEntity(inflictor);

    const uint16_t thread = Scr_ExecEntThread(self, callbackHandle, 8u);
    Scr_FreeThread(thread);
}
#endif

void __cdecl Scr_PlayerLastStand(
    gentity_s *self,
    gentity_s *inflictor,
    gentity_s *attacker,
    int32_t damage,
    uint32_t  meansOfDeath,
    uint32_t  iWeapon,
    const float *vDir,
    hitLocation_t hitLoc,
    int32_t psTimeOffset)
{
    uint16_t HitLocationString; // ax
    WeaponDef *WeaponDef; // eax
    uint16_t callback; // [esp+0h] [ebp-4h]

    if (!g_scr_data.gametype.playerlaststand)
        return;
    Scr_AddInt(0);
    Scr_AddInt(psTimeOffset);
    HitLocationString = G_GetHitLocationString(hitLoc);
    Scr_AddConstString(HitLocationString);
    GScr_AddVector(vDir);
    WeaponDef = BG_GetWeaponDef(iWeapon);
    Scr_AddString((char *)WeaponDef->szInternalName);
    if (meansOfDeath < MOD_NUM)
        Scr_AddConstString(*modNames[meansOfDeath]);
    else
        Scr_AddString("badMOD");
    Scr_AddInt(damage);
    GScr_AddEntity(attacker);
    GScr_AddEntity(inflictor);
    callback = Scr_ExecEntThread(self, g_scr_data.gametype.playerlaststand, 9u);
    Scr_FreeThread(callback);
}

void __cdecl Scr_VoteCalled(gentity_s *self, char *command, char *param1, char *param2)
{
    Scr_AddString(param2);
    Scr_AddString(param1);
    Scr_AddString(command);
    Scr_Notify(self, scr_const.call_vote, 3u);
}

void __cdecl Scr_PlayerVote(gentity_s *self, char *option)
{
    Scr_AddString(option);
    Scr_Notify(self, scr_const.vote, 1u);
}

void GScr_GetAnimLength()
{
    float value; // [esp+0h] [ebp-10h]
    scr_anim_s anim; // [esp+8h] [ebp-8h]
    XAnim_s *anims; // [esp+Ch] [ebp-4h]

    anim = Scr_GetAnim(0, 0);
    anims = Scr_GetAnims(anim.tree);
    if (!XAnimIsPrimitive(anims, anim.index))
        Scr_ParamError(0, "non-primitive animation has no concept of length");
    value = XAnimGetLength(anims, anim.index);
    Scr_AddFloat(value);
}

static void __cdecl IW3Shared_IsArray()
{
    const bool isArray = Scr_GetType(0) == VAR_POINTER && Scr_GetPointerType(0) == VAR_ARRAY;
    Scr_AddInt(isArray ? 1 : 0);
}

static void __cdecl IW3Shared_BulletSpread()
{
    float src[3];
    float end[3];
    weaponParms wp{};

    Scr_GetVector(0, src);
    Scr_GetVector(1, end);
    const float spread = Scr_GetFloat(2);
    wp.weapDef = BG_GetWeaponDef(0);
    Vec3Copy(src, wp.muzzleTrace);
    Vec3Sub(end, src, wp.forward);
    const float length = Vec3Normalize(wp.forward);
    if (length <= 0.0f)
        Vec3Clear(wp.forward);
    Vec3Copy(wp.forward, wp.gunForward);
    Vec3Basis_LeftHanded(wp.forward, wp.right, wp.up);
    Bullet_Endpos(level.time, spread, end, nullptr, &wp, 8192.0f);
    Scr_AddVector(end);
}

static void __cdecl IW3Shared_SetSunLight()
{
    if (Scr_GetNumParam() != 3)
    {
        Scr_Error("Incorrect number of parameters\n");
        return;
    }
    const float r = Scr_GetFloat(0);
    const float g = Scr_GetFloat(1);
    const float b = Scr_GetFloat(2);
    SV_SetConfigstring(CS_SUNLIGHT, va("%g %g %g", r, g, b));
}

static void __cdecl IW3Campaign_SetSunDirection()
{
    if (Scr_GetNumParam() != 1)
    {
        Scr_Error("setSunDirection requires one vector");
        return;
    }
    float direction[3];
    Scr_GetVector(0, direction);
    const float length = sqrtf(direction[0] * direction[0] + direction[1] * direction[1] + direction[2] * direction[2]);
    const float inverseLength = length > 0.0f ? 1.0f / length : 1.0f;
    for (float &component : direction)
        component *= inverseLength;
    SV_SetConfigstring(CS_SUNDIR, va("%g %g %g", direction[0], direction[1], direction[2]));
}

// CoD4 campaign counterpart to the WaW get_players() native. The array is a
// slot-ordered snapshot of server clients that are actually connected; it is
// rebuilt on every call and deliberately includes Bot Warfare clients.
static void IW3Campaign_GetPlayers()
{
    if (Scr_GetNumParam() != 0)
    {
        Scr_Error("USAGE: get_players()\n");
        return;
    }

    Scr_MakeArray();
    for (int slot = 0; slot < level.maxclients; ++slot)
    {
        gentity_s *ent = &g_entities[slot];
        if (!ent->client || ent->client->sess.connected != CON_CONNECTED)
            continue;
        Scr_AddEntity(ent);
        Scr_AddArray();
    }
}

static void __cdecl IW3Campaign_GetMapSunLight()
{
    if (Scr_GetNumParam() != 0)
    {
        Scr_Error("getMapSunLight takes no parameters");
        return;
    }
    Scr_MakeArray();
    for (const float component : g_iw3CampaignMapSunColor)
    {
        Scr_AddFloat(component);
        Scr_AddArray();
    }
}

static void __cdecl IW3Campaign_GetMapSunDirection()
{
    if (Scr_GetNumParam() != 0)
    {
        Scr_Error("getMapSunDirection takes no parameters");
        return;
    }
    Scr_AddVector(g_iw3CampaignMapSunDirection);
}

static void __cdecl IW3Campaign_ClearAllCorpses()
{
    if (Scr_GetNumParam() != 0)
    {
        Scr_Error("clearAllCorpses takes no parameters");
        return;
    }
#if defined(KISAK_T4_ACTOR_RUNTIME)
    G_RemoveActorCorpses(0);
#else
    Scr_Error("clearAllCorpses requires the unified actor runtime");
#endif
}

static void __cdecl IW3Campaign_GetCommandFromKey()
{
    if (Scr_GetNumParam() != 1)
    {
        Scr_Error("getCommandFromKey requires one command name");
        return;
    }
    const char *command = CL_GetCommandFromKey(Scr_GetString(0));
    Scr_AddString(command ? command : "");
}

static void __cdecl IW3Campaign_SetPhysicsGravityDir()
{
    if (Scr_GetNumParam() != 1)
    {
        Scr_Error("setPhysicsGravityDir requires one vector");
        return;
    }
    float direction[3];
    Scr_GetVector(0, direction);
    const float length = sqrtf(direction[0] * direction[0]
        + direction[1] * direction[1] + direction[2] * direction[2]);
    const float inverseLength = length > 0.0f ? 1.0f / length : 1.0f;
    for (float &component : direction)
        component *= inverseLength;
    SV_GameSendServerCommand(-1, SV_CMD_RELIABLE,
        va("phys_grav %g %g %g", direction[0], direction[1], direction[2]));
}

static void __cdecl IW3Campaign_SetTurretPlayerSpread(scr_entref_t entref)
{
    gentity_s *ent = GetEntity(entref);
    if (!ent->pTurretInfo)
    {
        Scr_Error("setPlayerSpread requires a turret");
        return;
    }
    ent->pTurretInfo->playerSpread = Scr_GetFloat(0);
}

static void __cdecl IW3Campaign_SetTurretAISpread(scr_entref_t entref)
{
    gentity_s *ent = GetEntity(entref);
    if (!ent->pTurretInfo)
    {
        Scr_Error("setAISpread requires a turret");
        return;
    }
    if (Scr_GetNumParam() != 1)
    {
        Scr_Error("setAISpread requires one spread value");
        return;
    }
    const float spread = Scr_GetFloat(0);
    if (!std::isfinite(spread) || spread < 0.0f)
    {
        Scr_Error("setAISpread requires a finite, nonnegative spread value");
        return;
    }
    ent->pTurretInfo->aiSpread = spread;
}

static void __cdecl IW3Campaign_PlayerSetGroundReferenceEnt(scr_entref_t entref)
{
    gentity_s *player = GetEntity(entref);
    if (!player->client)
    {
        Scr_ObjectError("playerSetGroundReferenceEnt requires a player entity");
        return;
    }
    if (Scr_GetNumParam() != 1)
    {
        Scr_Error("playerSetGroundReferenceEnt requires an entity or undefined");
        return;
    }

    const int type = Scr_GetType(0);
    if (type == VAR_UNDEFINED)
        player->client->groundTiltEntNum = ENTITYNUM_NONE;
    else if (type == VAR_POINTER && Scr_GetPointerType(0) == VAR_ENTITY)
        player->client->groundTiltEntNum = Scr_GetEntity(0)->s.number;
    else
    {
        Scr_ParamError(0, "not an entity");
        return;
    }
}

static void __cdecl IW3Campaign_LerpSunDirection()
{
    if (Scr_GetNumParam() != 3)
    {
        Scr_Error("lerpSunDirection requires begin, end, and duration");
        return;
    }
    float begin[3], end[3];
    Scr_GetVector(0, begin);
    Scr_GetVector(1, end);
    const float seconds = Scr_GetFloat(2);
    if (!std::isfinite(seconds) || seconds <= 0.001f)
    {
        Scr_Error("Lerp time must be greater than 1 ms");
        return;
    }
    const float beginLength = sqrtf(begin[0] * begin[0] + begin[1] * begin[1] + begin[2] * begin[2]);
    const float endLength = sqrtf(end[0] * end[0] + end[1] * end[1] + end[2] * end[2]);
    const float invBegin = beginLength > 0.0f ? 1.0f / beginLength : 1.0f;
    const float invEnd = endLength > 0.0f ? 1.0f / endLength : 1.0f;
    for (int i = 0; i < 3; ++i)
    {
        begin[i] *= invBegin;
        end[i] *= invEnd;
    }
    const int endTime = static_cast<int>(seconds * 1000.0f + static_cast<float>(level.time));
    SV_SetConfigstring(CS_SUNDIR, va("%g %g %g %g %g %g %d %d",
        begin[0], begin[1], begin[2], end[0], end[1], end[2], level.time, endTime));
}

static void __cdecl IW3Campaign_ResetSunDirection()
{
    if (Scr_GetNumParam())
    {
        Scr_Error("resetSunDirection takes no parameters");
        return;
    }
    SV_SetConfigstring(CS_SUNDIR, "");
}

static void __cdecl IW3Campaign_ResetSunLight()
{
    if (Scr_GetNumParam())
    {
        Scr_Error("resetSunLight takes no parameters");
        return;
    }
    SV_SetConfigstring(CS_SUNLIGHT, "");
}

static void __cdecl IW3Shared_GetDebugEye(scr_entref_t entref)
{
    gentity_s *ent = GetEntity(entref);
    if (!ent->sentient)
    {
        Scr_Error(va("getDebugEye must be called on an AI or player, not on a '%s'",
            SL_ConvertToString(ent->classname)));
        return;
    }
    float eye[3];
    Sentient_GetDebugEyePosition(ent->sentient, eye);
    Scr_AddVector(eye);
}

static void __cdecl IW3Shared_IsWaitingOnSound(scr_entref_t entref)
{
    gentity_s *ent = GetEntity(entref);
    Scr_AddInt(ent->snd_wait.notifyString != 0);
}

#if defined(KISAK_T4_ACTOR_RUNTIME)
static void IW3Campaign_SpawnGroupState()
{
    CampaignSpawnGroupState(Scr_GetString(0), Scr_GetInt(1), Scr_GetInt(2));
}

static void IW3Campaign_SpawnParticipants()
{
    Scr_MakeArray();
    for (int slot = 0; slot < level.maxclients; ++slot)
    {
        if (CampaignSpawnParticipant(slot))
        {
            Scr_AddEntity(&g_entities[slot]);
            Scr_AddArray();
        }
    }
}
#endif

int g_campaignCheckedSpawnerTestHandle;
int g_campaignCancelSpawnerTestHandle;

static void IW4Campaign_SetDvarIfUninitialized()
{
    if (Scr_GetNumParam() != 2)
    {
        Scr_Error("Incorrect number of parameters\n");
        return;
    }

    const char *dvarName = Scr_GetString(0);
    if (!Dvar_IsValidName(dvarName))
    {
        Scr_Error(va("Dvar %s has an invalid dvar name", dvarName));
        return;
    }

    // The IW4 helper leaves an existing dvar alone and uses setdvar's normal
    // typed-value conversion only when the name has no registered value yet.
    if (!Dvar_FindVar(dvarName))
        GScr_SetDvar();
}

static void IW4Campaign_GetThisThread()
{
    if (Scr_GetNumParam() != 0)
    {
        Scr_Error("thisthread compatibility helper expects no parameters.");
        return;
    }

    if (!scrVmPub.function_frame || !scrVmPub.function_frame->fs.localId)
    {
        Scr_Error("thisthread compatibility helper requires an active script thread.");
        return;
    }

    Scr_AddThreadObject(scrVmPub.function_frame->fs.localId);
}

static void IW4Campaign_IsSpawner()
{
    gentity_s *ent = Scr_GetEntity(0);
    const char *classname = ent && ent->classname
        ? SL_ConvertToString(ent->classname, SCRIPTINSTANCE_SERVER)
        : "";
    // IW5 classifies authored actor spawners by actor_* + spawnflags bit 0,
    // and vehicle spawners by script_vehicle* + spawnflags bit 1. The
    // script_vehicle_collmap helper is a collision-map entity, not a spawner.
    const bool actorSpawner = !I_strnicmp(classname, "actor_", 6)
        && (ent->spawnflags & 1u) != 0;
    const bool vehicleSpawner = IW4Campaign_IsVehicleSpawnerClass(ent)
        && (ent->spawnflags & 2u) != 0;
    Scr_AddInt(actorSpawner || vehicleSpawner ? 1 : 0);
}

static bool IW4Campaign_GetTeamId(const char *teamName, int *teamId)
{
    if (!I_stricmp(teamName, "axis"))
        *teamId = 1;
    else if (!I_stricmp(teamName, "allies"))
        *teamId = 2;
    else if (!I_stricmp(teamName, "team3"))
        *teamId = 3;
    else if (!I_stricmp(teamName, "neutral"))
        *teamId = 4;
    else
        return false;

    return true;
}

static void IW4Campaign_IsEnemyTeam()
{
    if (Scr_GetNumParam() != 2)
    {
        Scr_Error("isEnemyTeam expects two team strings.\n");
        return;
    }

    const char *firstName = Scr_GetString(0);
    const char *secondName = Scr_GetString(1);
    if (!I_stricmp(firstName, "dead") || !I_stricmp(secondName, "dead"))
    {
        Scr_AddInt(0);
        return;
    }

    int firstTeam;
    int secondTeam;
    if (!IW4Campaign_GetTeamId(firstName, &firstTeam))
    {
        Scr_ParamError(0, va("unknown team '%s' in isEnemyTeam", firstName));
        return;
    }
    if (!IW4Campaign_GetTeamId(secondName, &secondTeam))
    {
        Scr_ParamError(1, va("unknown team '%s' in isEnemyTeam", secondName));
        return;
    }

    // IW4 campaign team relationships are asymmetric masks: Axis opposes
    // Allies/team3, Allies opposes Axis/team3, and team3 opposes Axis/Allies.
    // Neutral is non-hostile to every team. These IDs are kept separate from
    // the MP team_t enum, where value 3 is a spectator and neutral is absent.
    static const unsigned int enemyMaskByTeam[] = { 0x00, 0x0c, 0x0a, 0x06, 0x00 };
    Scr_AddInt((enemyMaskByTeam[firstTeam] & (1u << secondTeam)) != 0 ? 1 : 0);
}

static void IW4Campaign_MissionSuccess()
{
    const int paramCount = Scr_GetNumParam();
    if (paramCount < 1 || paramCount > 2)
    {
        Scr_Error("missionSuccess expects nextMap and an optional persistent flag.");
        return;
    }

    // The IW4 SP native schedules the next campaign level. Route that request
    // through JSG's MP-hosted map transition so the session stays on this runtime.
    GScr_LoadMap();
}

static void IW4Campaign_ChangeLevel()
{
    const int paramCount = Scr_GetNumParam();
    if (paramCount < 1 || paramCount > 3)
    {
        Scr_Error("USAGE: ChangeLevel( <nextMap>, [savePersistent], [exitTime] )");
        return;
    }

    const char *nextMap = Scr_GetString(0);
    const int savePersist = paramCount > 1 ? Scr_GetInt(1) : 0;
    float exitSeconds = 0.0f;
    if (paramCount > 2)
    {
        exitSeconds = Scr_GetFloat(2);
        if (!std::isfinite(exitSeconds) || exitSeconds < 0.0f || exitSeconds > 3600.0f)
        {
            Scr_ParamError(2, "exitTime must be between zero and 3600 seconds");
            return;
        }
    }

    if (nextMap[0] && !SV_MapExists(const_cast<char *>(nextMap)))
    {
        Scr_ParamError(0, "ChangeLevel nextMap does not exist");
        return;
    }
    if (level.finished)
    {
        Scr_Error(level.finished == 2 ? "map already called" : "exitlevel already called");
        return;
    }

    level.finished = nextMap[0] ? 2 : 3;
    level.savepersist = savePersist;

    // The SP path fades, waits exitTime + 1 second, then loads the queued map
    // (or disconnects for an empty map). Preserve that timing in the unified
    // MP host while using its native map command for campaign transitions.
    const int transitionMilliseconds = static_cast<int>(exitSeconds * 1000.0f + 0.5f) + 1000;
    const dvar_t *serverFps = Dvar_FindVar("sv_fps");
    const int frameRate = serverFps ? std::clamp(serverFps->current.integer, 1, 1000) : 20;
    const int64_t waitFrames = (static_cast<int64_t>(transitionMilliseconds) * frameRate + 999) / 1000;
    if (nextMap[0])
        Cbuf_AddText(0, va("wait %lld\nmap %s\n", static_cast<long long>(waitFrames), nextMap));
    else
        Cbuf_AddText(0, va("wait %lld\ndisconnect\n", static_cast<long long>(waitFrames)));
}

static void IW4Campaign_MissionFailed()
{
    if (Scr_GetNumParam() != 0)
    {
        Scr_Error("missionFailed takes no parameters.");
        return;
    }
    if (level.finished || s_iw4CampaignMissionFailureTime)
        return;

    bool playerPresent = false;
    for (int i = 0; i < level.maxclients; ++i)
        playerPresent = playerPresent || (g_entities[i].r.inuse && g_entities[i].client);
    if (!playerPresent)
        return;

    s_iw4CampaignMissionFailureTime = level.time + 3000;
    Com_Printf(CON_CHANNEL_SERVER,
        "MW2 campaign mission failed: queued the shared campaign checkpoint restore after the retail 3-second delay.\n");
}

#if defined(KISAK_T4_ACTOR_RUNTIME)
static void IW4Campaign_GetCorpseArray()
{
    if (Scr_GetNumParam() != 0)
    {
        Scr_Error("getCorpseArray takes no parameters");
        return;
    }

    Scr_MakeArray();
    const int corpseCount = std::clamp(level.actorCorpseCount, 0,
        static_cast<int>(ARRAY_COUNT(g_actorCorpseInfo)));
    for (int i = 0; i < corpseCount; ++i)
    {
        const int entityNum = g_actorCorpseInfo[i].entnum;
        if (entityNum < 0 || entityNum >= MAX_GENTITIES)
            continue;

        gentity_s *corpse = &g_entities[entityNum];
        if (!corpse->r.inuse || corpse->s.eType != ET_T4_ACTOR_CORPSE)
            continue;

        Scr_AddEntity(corpse);
        Scr_AddArray();
    }
}
#endif

static void __cdecl IW4Campaign_IsExplosiveDamageMOD()
{
    const char *damageMod = Scr_GetString(0);
    static const char *const explosiveDamageMods[] =
    {
        "MOD_EXPLOSIVE_BULLET",
        "MOD_GRENADE",
        "MOD_GRENADE_SPLASH",
        "MOD_PROJECTILE",
        "MOD_PROJECTILE_SPLASH",
        "MOD_EXPLOSIVE"
    };

    bool isExplosive = false;
    for (const char *candidate : explosiveDamageMods)
    {
        if (!I_stricmp(damageMod, candidate))
        {
            isExplosive = true;
            break;
        }
    }
    Scr_AddBool(isExplosive ? 1u : 0u);
}

static void __cdecl IW4Campaign_GetDvarVector()
{
    const char *dvarName = Scr_GetString(0);
    const char *dvarValue = Dvar_GetVariantString(dvarName);
    float vector[3] = {};
    if (dvarValue)
        sscanf(dvarValue, "%f %f %f", &vector[0], &vector[1], &vector[2]);
    Scr_AddVector(vector);
}

static void __cdecl IW4Campaign_GetGlass()
{
    if (Scr_GetNumParam() != 1)
    {
        Scr_ParamError(0, "getglass requires one named-glass string");
        return;
    }

    std::vector<uint32_t> pieces;
    std::string error;
    if (!DB_IW4OatGetGlassPieces(Scr_GetString(0), pieces, error))
    {
        Scr_Error(error.c_str());
        return;
    }
    if (pieces.empty())
        Scr_AddUndefined();
    else
        Scr_AddInt(static_cast<int>(pieces.front()));
}

static void __cdecl IW4Campaign_GetGlassArray()
{
    if (Scr_GetNumParam() != 1)
    {
        Scr_ParamError(0, "getglassarray requires one named-glass string");
        return;
    }

    std::vector<uint32_t> pieces;
    std::string error;
    if (!DB_IW4OatGetGlassPieces(Scr_GetString(0), pieces, error))
    {
        Scr_Error(error.c_str());
        return;
    }
    Scr_MakeArray();
    for (const uint32_t piece : pieces)
    {
        Scr_AddInt(static_cast<int>(piece));
        Scr_AddArray();
    }
}

static void __cdecl IW4Campaign_DestroyGlass()
{
    if (Scr_GetNumParam() != 2)
    {
        Scr_Error("destroyglass requires a glass piece ID and an impulse direction");
        return;
    }
    const int pieceIndex = Scr_GetInt(0);
    if (pieceIndex < 0)
    {
        Scr_ParamError(0, "glass piece ID must be nonnegative");
        return;
    }
    float direction[3]{};
    Scr_GetVector(1, direction);
    std::string error;
    if (!DB_IW4OatDestroyGlassPiece(static_cast<uint32_t>(pieceIndex), level.time,
            direction, error))
    {
        Scr_Error(error.c_str());
        return;
    }
}

static void __cdecl IW4Campaign_IsGlassDestroyed()
{
    if (Scr_GetNumParam() != 1)
    {
        Scr_Error("isglassdestroyed requires one glass piece ID");
        return;
    }
    const int pieceIndex = Scr_GetInt(0);
    if (pieceIndex < 0)
    {
        Scr_ParamError(0, "glass piece ID must be nonnegative");
        return;
    }
    bool destroyed = false;
    std::string error;
    if (!DB_IW4OatIsGlassPieceDestroyed(static_cast<uint32_t>(pieceIndex), destroyed, error))
    {
        Scr_Error(error.c_str());
        return;
    }
    Scr_AddBool(destroyed);
}

static void __cdecl IW4Campaign_PlayFXOnTagForClients()
{
    if (Scr_GetNumParam() != 4)
    {
        Scr_Error("playfxontagforclients requires an effect, model entity, tag, and optional recipient\n");
        return;
    }

    const int fxId = Scr_GetInt(0);
    if (!GScr_IsValidEffectIndex(fxId))
    {
        Scr_ParamError(0, va("effect id %i is invalid\n", fxId));
        return;
    }

    gentity_s *attachedEntity = Scr_GetEntity(1);
    if (!attachedEntity || !attachedEntity->model)
    {
        Scr_ParamError(1, "cannot play fx on entity with no model");
        return;
    }

    const uint32_t tag = Scr_GetConstLowercaseString(2);
    const char *tagName = SL_ConvertToString(tag);
    if (std::strchr(tagName, '"'))
    {
        Scr_ParamError(2, "cannot use \" characters in tag names\n");
        return;
    }
    if (SV_DObjGetBoneIndex(attachedEntity, tag) < 0)
    {
        SV_DObjDumpInfo(attachedEntity);
        Scr_ParamError(2, va("tag '%s' does not exist on entity with model '%s'",
            tagName, SL_ConvertToString(G_ModelName(attachedEntity->model))));
        return;
    }

    gentity_s *recipient = nullptr;
    if (Scr_GetType(3) == VAR_ENTITY)
    {
        recipient = Scr_GetEntity(3);
        if (!recipient || !recipient->client || recipient->s.number < 0 || recipient->s.number >= MAX_CLIENTS)
        {
            Scr_ParamError(3, "playfxontagforclients recipient must be a player entity");
            return;
        }
    }
    else if (Scr_GetType(3) != VAR_UNDEFINED
        && (Scr_GetType(3) != VAR_INTEGER || Scr_GetInt(3) != 0))
    {
        Scr_ParamError(3, "recipient must be a player entity or undefined");
        return;
    }

    const int csIndex = G_FindConfigstringIndex(GScr_FxTagConfigStringName(fxId, tagName),
        CS_EFFECT_TAGS, CS_EFFECT_TAGS_COUNT, 1, 0);
    if (csIndex <= 0 || csIndex >= CS_EFFECT_TAGS_COUNT)
    {
        Scr_Error("playfxontagforclients could not register the effect/tag configstring\n");
        return;
    }

    // A temporary FX event carries the authored model entity number so the
    // cgame can bolt it to that entity's DObj. The client mask keeps the
    // event private when the script supplies a recipient player.
    gentity_s *event = G_TempEntity(attachedEntity->r.currentOrigin, EV_PLAY_FX_ON_TAG);
    event->s.eventParm = static_cast<uint32_t>(csIndex);
    event->s.otherEntityNum = attachedEntity->s.number;
    if (recipient)
    {
        event->r.clientMask[0] = -1;
        event->r.clientMask[1] = -1;
        event->r.clientMask[recipient->s.number >> 5] &= ~(1 << (recipient->s.number & 31));
    }
}

static void __cdecl IW4Campaign_StopFXOnTag()
{
    if (Scr_GetNumParam() != 3)
    {
        Scr_Error("StopFXOnTag requires an effect id, model entity, and tag\n");
        return;
    }

    const int fxId = Scr_GetInt(0);
    if (!GScr_IsValidEffectIndex(fxId))
    {
        Scr_ParamError(0, va("effect id %i is invalid\n", fxId));
        return;
    }

    gentity_s *attachedEntity = Scr_GetEntity(1);
    if (!attachedEntity || !attachedEntity->model)
    {
        Scr_ParamError(1, "cannot stop fx on entity with no model");
        return;
    }

    const uint32_t tag = Scr_GetConstLowercaseString(2);
    const char *tagName = SL_ConvertToString(tag);
    if (std::strchr(tagName, '"'))
    {
        Scr_ParamError(2, "cannot use \" characters in tag names\n");
        return;
    }
    if (SV_DObjGetBoneIndex(attachedEntity, tag) < 0)
    {
        SV_DObjDumpInfo(attachedEntity);
        Scr_ParamError(2, va("tag '%s' does not exist on entity with model '%s'",
            tagName, SL_ConvertToString(G_ModelName(attachedEntity->model))));
        return;
    }

    const int csIndex = G_FindConfigstringIndex(GScr_FxTagConfigStringName(fxId, tagName),
        CS_EFFECT_TAGS, CS_EFFECT_TAGS_COUNT, 1, 0);
    if (csIndex <= 0 || csIndex >= CS_EFFECT_TAGS_COUNT)
    {
        Scr_Error("StopFXOnTag could not register the effect/tag configstring\n");
        return;
    }

    G_AddEvent(attachedEntity, EV_STOP_FX_ON_TAG, csIndex);
}

static void __cdecl IW4Campaign_WeaponHasThermalScope()
{
    if (Scr_GetNumParam() != 1)
    {
        Scr_ParamError(0, "weaponhasthermalscope requires one weapon name");
        return;
    }

    bool hasThermalScope = false;
    std::string error;
    if (!DB_IW4OatWeaponHasThermalScope(Scr_GetString(0), hasThermalScope, error))
    {
        Scr_Error(error.c_str());
        return;
    }
    Scr_AddInt(hasThermalScope ? 1 : 0);
}

static void __cdecl IW4Campaign_GetWeaponHideTags()
{
    const WeaponDef *weapon = IW4Campaign_GetWeaponDefArgument("GetWeaponHideTags");
    if (!weapon)
        return;

    Scr_MakeArray();
    for (const uint16_t hideTag : weapon->hideTags)
    {
        if (!hideTag)
            break;
        Scr_AddConstString(hideTag);
        Scr_AddArray();
    }
}

static void __cdecl IW4Campaign_SortByDistance()
{
    if (Scr_GetNumParam() != 2)
    {
        Scr_Error("SortByDistance requires an array and an origin vector");
        return;
    }
    if (Scr_GetType(0) != VAR_POINTER || Scr_GetPointerType(0) != VAR_ARRAY)
    {
        Scr_ParamError(0, "SortByDistance requires an array of entities or structs with origin fields");
        return;
    }

    float origin[3];
    Scr_GetVector(1, origin);
    if (!std::isfinite(origin[0]) || !std::isfinite(origin[1]) || !std::isfinite(origin[2]))
    {
        Scr_ParamError(1, "SortByDistance origin must contain finite coordinates");
        return;
    }

    struct DistanceEntry
    {
        VariableValue value;
        double distanceSquared;
    };

    const uint32_t inputArray = Scr_GetObject(0);
    std::vector<DistanceEntry> entries;
    entries.reserve(GetArraySize(inputArray));
    static const uint32_t originField = SL_GetString("origin", 0);

    for (uint32_t variable = FindFirstSibling(inputArray); variable; variable = FindNextSibling(variable))
    {
        const Vartype_t valueType = static_cast<Vartype_t>(GetValueType(variable));
        if (valueType != VAR_POINTER)
        {
            Scr_ParamError(0, "SortByDistance array entries must be entities or structs with origin fields");
            return;
        }

        const uint32_t object = GetVariableValueAddress(variable)->u.pointerValue;
        const uint32_t objectType = GetObjectType(object);
        float position[3];
        if (objectType == VAR_ENTITY)
        {
            const scr_entref_t entref = Scr_GetEntityIdRef(object);
            if (entref.classnum != CLASS_NUM_ENTITY)
            {
                Scr_ParamError(0, "SortByDistance array entities must be world entities");
                return;
            }
            const gentity_s *entity = GetEntity(entref);
            Vec3Copy(entity->r.currentOrigin, position);
        }
        else if (objectType == VAR_OBJECT || objectType == VAR_ARRAY)
        {
            const uint32_t originVariable = FindVariable(object, originField);
            if (!originVariable || GetValueType(originVariable) != VAR_VECTOR)
            {
                Scr_ParamError(0, "SortByDistance array structs must have an origin vector");
                return;
            }
            Vec3Copy(GetVariableValueAddress(originVariable)->u.vectorValue, position);
        }
        else
        {
            Scr_ParamError(0, "SortByDistance array entries must be entities or structs with origin fields");
            return;
        }

        if (!std::isfinite(position[0]) || !std::isfinite(position[1]) || !std::isfinite(position[2]))
        {
            Scr_ParamError(0, "SortByDistance entries must have finite origins");
            return;
        }

        const double dx = static_cast<double>(position[0]) - origin[0];
        const double dy = static_cast<double>(position[1]) - origin[1];
        const double dz = static_cast<double>(position[2]) - origin[2];
        DistanceEntry entry{};
        entry.value.type = valueType;
        entry.value.u = GetVariableValueAddress(variable)->u;
        entry.distanceSquared = dx * dx + dy * dy + dz * dz;
        entries.push_back(entry);
    }

    // MW2's get_array_of_closest helper treats index zero as the nearest item.
    // Keep input order for equal distances, then return a dense array of the
    // original script values so entity/struct references retain normal VM refs.
    std::stable_sort(entries.begin(), entries.end(), [](const DistanceEntry &lhs, const DistanceEntry &rhs)
    {
        return lhs.distanceSquared < rhs.distanceSquared;
    });

    Scr_MakeArray();
    for (const DistanceEntry &entry : entries)
    {
        IncInParam();
        scrVmPub.top->type = entry.value.type;
        scrVmPub.top->u = entry.value.u;
        AddRefToValue(entry.value.type, entry.value.u);
        Scr_AddArray();
    }
}

#if defined(KISAK_UNIFIED_RUNTIME) && defined(KISAK_T4_ACTOR_RUNTIME)
static gentity_s *IW4Campaign_GetCurrentScriptSelfEntity(const char *nativeName)
{
    if (!scrVmPub.function_frame || !scrVmPub.function_frame->fs.localId)
    {
        Scr_ObjectError(va("%s requires an entity script self", nativeName));
        return nullptr;
    }

    const uint32_t selfId = Scr_GetSelf(scrVmPub.function_frame->fs.localId);
    if (!selfId || GetObjectType(selfId) != VAR_ENTITY)
    {
        Scr_ObjectError(va("%s requires an entity script self", nativeName));
        return nullptr;
    }

    const scr_entref_t selfRef = Scr_GetEntityIdRef(selfId);
    if (selfRef.classnum != CLASS_NUM_ENTITY || selfRef.entnum >= MAX_GENTITIES
        || !g_entities[selfRef.entnum].r.inuse)
    {
        Scr_ObjectError(va("%s requires a live entity script self", nativeName));
        return nullptr;
    }
    return &g_entities[selfRef.entnum];
}

static bool IW4Campaign_ParseGrenadeFuse(uint32_t parameterIndex, int parameterCount, int &fuseMilliseconds)
{
    if (parameterCount <= static_cast<int>(parameterIndex))
    {
        fuseMilliseconds = 5000;
        return true;
    }

    const double milliseconds = static_cast<double>(Scr_GetFloat(parameterIndex)) * 1000.0;
    if (!std::isfinite(milliseconds)
        || milliseconds < static_cast<double>((std::numeric_limits<int>::min)())
        || milliseconds > static_cast<double>((std::numeric_limits<int>::max)()))
    {
        Scr_ParamError(parameterIndex, "fuse duration must be finite and fit in milliseconds");
        return false;
    }
    fuseMilliseconds = static_cast<int>(milliseconds);
    return true;
}

static bool IW4Campaign_CheckGrenadeThrowToss(gentity_s *thrower, const float *start,
    const float *target, const char *method, float *velocity)
{
    const float gravity = g_gravity ? g_gravity->current.value : 0.0f;
    if (!thrower || gravity <= 0.0f)
        return false;

    const float dx = target[0] - start[0];
    const float dy = target[1] - start[1];
    const float dz = target[2] - start[2];
    const float distanceSq = dx * dx + dy * dy + dz * dz;
    if (distanceSq < 1.0f)
        return false;

    constexpr float speedLimit = 900.0f;
    float flightTime = 0.0f;
    if (!I_stricmp(method, "min energy"))
    {
        if ((dz + sqrtf(distanceSq)) * gravity > speedLimit * speedLimit)
            return false;
        flightTime = sqrtf(2.0f * sqrtf(distanceSq) / gravity);
    }
    else
    {
        const float speedSq = speedLimit * speedLimit;
        const float base = speedSq - gravity * dz;
        const float discriminant = base * base - gravity * gravity * distanceSq;
        if (discriminant < 0.0f)
            return false;
        const bool lob = !I_stricmp(method, "max time");
        const float verticalTerm = lob ? base + sqrtf(discriminant) : base - sqrtf(discriminant);
        if (verticalTerm <= 0.0f)
            return false;
        flightTime = sqrtf(2.0f * verticalTerm) / gravity;
    }
    if (flightTime <= 0.0f)
        return false;

    velocity[0] = dx / flightTime;
    velocity[1] = dy / flightTime;
    velocity[2] = dz / flightTime + gravity * flightTime * 0.5f;

    const float mins[3] = { -1.0f, -1.0f, -1.0f };
    const float maxs[3] = { 1.0f, 1.0f, 1.0f };
    float previous[3] = { start[0], start[1], start[2] };
    constexpr int arcSegments = 12;
    for (int segment = 1; segment <= arcSegments; ++segment)
    {
        const float t = flightTime * (static_cast<float>(segment) / arcSegments);
        const float next[3] = {
            start[0] + velocity[0] * t,
            start[1] + velocity[1] * t,
            start[2] + velocity[2] * t - 0.5f * gravity * t * t
        };
        trace_t trace{};
        G_TraceCapsule(&trace, previous, mins, maxs, next, thrower->s.number, 42004625);
        if (trace.fraction < 1.0f && segment < arcSegments)
            return false;
        Vec3Copy(next, previous);
    }
    return true;
}

static uint32_t IW4Campaign_GetGrenadeWeapon(uint32_t parameterIndex)
{
    const char *name = Scr_GetString(parameterIndex);
    const uint32_t weaponIndex = BG_FindWeaponIndexForName(name);
    if (!weaponIndex)
    {
        Scr_ParamError(parameterIndex, "grenade weapon is not loaded");
        return 0;
    }
    const WeaponDef *weapon = BG_GetWeaponDef(weaponIndex);
    if (!weapon || weapon->weapType != WEAPTYPE_GRENADE)
    {
        Scr_ParamError(parameterIndex, "weapon must be a grenade type");
        return 0;
    }
    return weaponIndex;
}

static void __cdecl IW4Campaign_MagicGrenadeManual()
{
    const int parameterCount = Scr_GetNumParam();
    if (parameterCount != 3 && parameterCount != 4)
    {
        Scr_Error("MagicGrenadeManual <grenade type> <origin> <velocity> [time To Blow (seconds)].\n");
        return;
    }

    const uint32_t weaponIndex = IW4Campaign_GetGrenadeWeapon(0);
    if (!weaponIndex)
        return;
    int fuseMilliseconds = 0;
    if (!IW4Campaign_ParseGrenadeFuse(3, parameterCount, fuseMilliseconds))
        return;
    gentity_s *thrower = IW4Campaign_GetCurrentScriptSelfEntity("MagicGrenadeManual");
    if (!thrower)
        return;

    float origin[3];
    float velocity[3];
    Scr_GetVector(1, origin);
    Scr_GetVector(2, velocity);
    G_FireGrenade(thrower, origin, velocity, weaponIndex, 0, 1, fuseMilliseconds);
}

static void __cdecl IW4Campaign_MagicGrenade()
{
    const int parameterCount = Scr_GetNumParam();
    if (parameterCount != 3 && parameterCount != 4)
    {
        Scr_Error("MagicGrenade <grenade type> <origin> <target position> [time to blow (seconds)].\n");
        return;
    }

    const uint32_t weaponIndex = IW4Campaign_GetGrenadeWeapon(0);
    if (!weaponIndex)
        return;
    int fuseMilliseconds = 0;
    if (!IW4Campaign_ParseGrenadeFuse(3, parameterCount, fuseMilliseconds))
        return;
    gentity_s *thrower = IW4Campaign_GetCurrentScriptSelfEntity("MagicGrenade");
    if (!thrower)
        return;

    float start[3];
    float target[3];
    float land[3];
    Scr_GetVector(1, start);
    Scr_GetVector(2, target);

    const WeaponDef *grenadeWeapon = BG_GetWeaponDef(weaponIndex);
    float traceStart[3] = { target[0], target[1], target[2] + 1.0f };
    float traceEnd[3] = { target[0], target[1], target[2] - 1.0f };
    trace_t trace{};
    G_MissileTrace(&trace, traceStart, traceEnd, ENTITYNUM_NONE, 2065);
    const int surfaceType = trace.fraction == 1.0f ? 0 : SURF_TYPEINDEX(trace.surfaceFlags);
    const float bounce = (grenadeWeapon->perpendicularBounce[surfaceType]
        - grenadeWeapon->parallelBounce[surfaceType]) * 0.93970001f
        + grenadeWeapon->parallelBounce[surfaceType];
    const float landingFraction = 1.0f - bounce;
    for (int axis = 0; axis < 3; ++axis)
        land[axis] = start[axis] + (target[axis] - start[axis]) * landingFraction;

    float velocity[3];
    if (!IW4Campaign_CheckGrenadeThrowToss(thrower, start, land, "min energy", velocity)
        && !IW4Campaign_CheckGrenadeThrowToss(thrower, start, land, "max energy", velocity)
        && !IW4Campaign_CheckGrenadeThrowToss(thrower, start, land, "max time", velocity))
        return;

    G_FireGrenade(thrower, start, velocity, weaponIndex, 0, 1, fuseMilliseconds);
}
#endif

#if defined(KISAK_UNIFIED_RUNTIME)
static void IW4Campaign_RandomArray()
{
    if (Scr_GetNumParam() != 1)
    {
        Scr_Error("random requires one array");
        return;
    }
    if (Scr_GetType(0) != VAR_POINTER || Scr_GetPointerType(0) != VAR_ARRAY)
    {
        Scr_ParamError(0, "random requires an array");
        return;
    }

    const uint32_t inputArray = Scr_GetObject(0);
    const uint32_t count = GetArraySize(inputArray);
    if (!count)
    {
        // MW2 common_scripts/utility.gsc returns undefined for an empty array.
        Scr_AddUndefined();
        return;
    }

    // Match utility.gsc's dense-copy behavior: foreach compacts sparse and
    // string-keyed arrays before randomint(size) chooses an element.
    uint32_t selected = static_cast<uint32_t>(irand(0, static_cast<int>(count)));
    uint32_t variable = FindFirstSibling(inputArray);
    while (variable && selected)
    {
        variable = FindNextSibling(variable);
        --selected;
    }
    if (!variable)
    {
        Scr_AddUndefined();
        return;
    }

    const Vartype_t valueType = static_cast<Vartype_t>(GetValueType(variable));
    IncInParam();
    scrVmPub.top->type = valueType;
    scrVmPub.top->u = GetVariableValueAddress(variable)->u;
    AddRefToValue(valueType, scrVmPub.top->u);
}
#endif

#if defined(KISAK_UNIFIED_T5_PROVIDER)
static void GScr_T5Log()
{
    Scr_AddFloat(std::log(Scr_GetFloat(0)));
}
#endif

void(__cdecl *__cdecl Scr_GetFunction(const char **pName, int *type))()
{
    uint32_t i; // [esp+18h] [ebp-4h]

#if defined(KISAK_UNIFIED_T5_PROVIDER)
    // Native utility scripts use the natural logarithm in their random-normal
    // distribution helper. Keep the additional builtin scoped to T5 compilation.
    if (T5NativeScript::compileDepth && !I_stricmp(*pName, "log"))
    {
        *type = 0;
        return GScr_T5Log;
    }
#endif

    if (DB_IsIW4CampaignSession())
    {
#if defined(KISAK_UNIFIED_RUNTIME)
        // MW2's common_scripts/utility.gsc implements random(array) by
        // compacting the entries and selecting randomint(array.size). Its
        // helper label is not a native in the CoD4 MP VM, so expose that exact
        // behavior to the IW4 campaign provider when compiling shared scripts.
        if (!I_stricmp(*pName, "random"))
        {
            *type = 0;
            return IW4Campaign_RandomArray;
        }
#endif
        if (!I_stricmp(*pName, "magicgrenade"))
        {
            *type = 0;
            return IW4Campaign_MagicGrenade;
        }
        if (!I_stricmp(*pName, "magicgrenademanual"))
        {
            *type = 0;
            return IW4Campaign_MagicGrenadeManual;
        }
        // GSC Tool's IW5 PC catalog identifies SortByDistance as builtin 0x18D.
        // MW2's shared _utility.gsc uses it to return entities nearest first.
        if (!I_stricmp(*pName, "sortbydistance"))
        {
            *type = 0;
            return IW4Campaign_SortByDistance;
        }
        if (!I_stricmp(*pName, "setslowmotion"))
        {
            *type = 0;
            return IW4Campaign_SetSlowMotion;
        }
        // IW5/MW2 campaign scripts author this built-in as IsGodMode while
        // the shared CoD4 SP behavior is registered as isgodmode. The native
        // contract is the same entity flag query, so accept the provider's
        // original capitalization and reuse the SP-backed campaign handler.
        if (!I_stricmp(*pName, "isgodmode"))
        {
            *type = 0;
            return IW3Campaign_IsGodMode;
        }
        // The IW5 campaign builtin returns { key1, key2, count } for a
        // command. This is the same contract as CoD4 SP GScr_GetKeyBinding;
        // the shared handler reads the active local client's real bindings.
        if (!I_stricmp(*pName, "getkeybinding"))
        {
            *type = 0;
            return IW3Campaign_GetKeyBinding;
        }
#if defined(KISAK_T4_ACTOR_RUNTIME)
        if (!I_stricmp(*pName, "getaicount"))
        {
            *type = 0;
            return IW4Campaign_GetAICount;
        }
#endif
        // Route MW2 campaign save calls through the shared campaign world
        // serializer and commit queue, whose payload is provider-neutral.
        if (!I_stricmp(*pName, "savegamenocommit"))
        {
            *type = 0;
            return IW3Campaign_SaveGameNoCommit;
        }
        if (!I_stricmp(*pName, "savegame"))
        {
            *type = 0;
            return IW3Campaign_SaveGame;
        }
        if (!I_stricmp(*pName, "commitsave"))
        {
            *type = 0;
            return IW3Campaign_CommitSave;
        }
        if (!I_stricmp(*pName, "commitwouldbevalid"))
        {
            *type = 0;
            return IW4Campaign_CommitWouldBeValid;
        }
        if (!I_stricmp(*pName, "issavesuccessful"))
        {
            *type = 0;
            return IW3Campaign_IsSaveSuccessful;
        }
        if (!I_stricmp(*pName, "issaverecentlyloaded"))
        {
            *type = 0;
            return IW3Campaign_IsSaveRecentlyLoaded;
        }
        if (!I_stricmp(*pName, "cinematicingame"))
        {
            *type = 0;
            return IW3Campaign_CinematicInGame;
        }
        if (!I_stricmp(*pName, "cinematicingamesync"))
        {
            *type = 0;
            return IW3Campaign_CinematicInGameSync;
        }
        if (!I_stricmp(*pName, "cinematicingameloop"))
        {
            *type = 0;
            return IW3Campaign_CinematicInGameLoop;
        }
        if (!I_stricmp(*pName, "cinematicingameloopresident"))
        {
            *type = 0;
            return IW3Campaign_CinematicInGameLoopResident;
        }
        if (!I_stricmp(*pName, "stopcinematicingame"))
        {
            *type = 0;
            return IW3Campaign_StopCinematicInGame;
        }
        if (!I_stricmp(*pName, "iscinematicplaying"))
        {
            *type = 0;
            return IW3Campaign_IsCinematicPlaying;
        }
        if (!I_stricmp(*pName, "getdvarvector"))
        {
            *type = 0;
            return IW4Campaign_GetDvarVector;
        }
        if (!I_stricmp(*pName, "visionsetpain"))
        {
            *type = 0;
            return IW4Campaign_VisionSetPain;
        }
        if (!I_stricmp(*pName, "visionsetthermal"))
        {
            *type = 0;
            return IW4Campaign_VisionSetThermal;
        }
#if defined(KISAK_T4_ACTOR_RUNTIME)
        if (!I_stricmp(*pName, "magicbullet"))
        {
            *type = 0;
            return reinterpret_cast<void(__cdecl *)()>(&IW3Campaign_MagicBullet);
        }
#endif
        if (!I_stricmp(*pName, "getnode"))
        {
            *type = 0;
            return reinterpret_cast<void(__cdecl *)()>(&Scr_GetNode);
        }
        if (!I_stricmp(*pName, "getnodearray"))
        {
            *type = 0;
            return reinterpret_cast<void(__cdecl *)()>(&Scr_GetNodeArray);
        }
        if (!I_stricmp(*pName, "getallnodes"))
        {
            *type = 0;
            return reinterpret_cast<void(__cdecl *)()>(&Scr_GetAllNodes);
        }
        if (!I_stricmp(*pName, "getglass"))
        {
            *type = 0;
            return IW4Campaign_GetGlass;
        }
        if (!I_stricmp(*pName, "getglassarray"))
        {
            *type = 0;
            return IW4Campaign_GetGlassArray;
        }
        if (!I_stricmp(*pName, "destroyglass"))
        {
            *type = 0;
            return IW4Campaign_DestroyGlass;
        }
        if (!I_stricmp(*pName, "isglassdestroyed"))
        {
            *type = 0;
            return IW4Campaign_IsGlassDestroyed;
        }
        if (!I_stricmp(*pName, "playfxontagforclients"))
        {
            *type = 0;
            return IW4Campaign_PlayFXOnTagForClients;
        }
        if (!I_stricmp(*pName, "stopfxontag"))
        {
            *type = 0;
            return IW4Campaign_StopFXOnTag;
        }
        if (!I_stricmp(*pName, "weaponhasthermalscope"))
        {
            *type = 0;
            return IW4Campaign_WeaponHasThermalScope;
        }
        if (!I_stricmp(*pName, "getweaponhidetags"))
        {
            *type = 0;
            return IW4Campaign_GetWeaponHideTags;
        }
        if (!I_stricmp(*pName, "isexplosivedamagemod"))
        {
            *type = 0;
            return IW4Campaign_IsExplosiveDamageMOD;
        }
        if (!I_stricmp(*pName, "squared"))
        {
            *type = 0;
            return IW4Campaign_Squared;
        }
        if (!I_stricmp(*pName, "clamp"))
        {
            *type = 0;
            return IW4Campaign_Clamp;
        }
        if (!I_stricmp(*pName, "angleclamp"))
        {
            *type = 0;
            return IW4Campaign_AngleClamp;
        }
        if (!I_stricmp(*pName, "weaponisauto"))
        {
            *type = 0;
            return IW4Campaign_WeaponIsAuto;
        }
        if (!I_stricmp(*pName, "weaponburstcount"))
        {
            *type = 0;
            return IW4Campaign_WeaponBurstCount;
        }
        if (!I_stricmp(*pName, "notifyoncommand"))
        {
            *type = 0;
            return IW4Campaign_NotifyOnCommandGlobal;
        }
        if (!I_stricmp(*pName, "isspawner"))
        {
            *type = 0;
            return IW4Campaign_IsSpawner;
        }
        if (!I_stricmp(*pName, "isenemyteam"))
        {
            *type = 0;
            return IW4Campaign_IsEnemyTeam;
        }
        if (!I_stricmp(*pName, "missionsuccess"))
        {
            *type = 0;
            return IW4Campaign_MissionSuccess;
        }
        if (!I_stricmp(*pName, "changelevel"))
        {
            *type = 0;
            return IW4Campaign_ChangeLevel;
        }
        if (!I_stricmp(*pName, "missionfailed"))
        {
            *type = 0;
            return IW4Campaign_MissionFailed;
        }
        if (!I_stricmp(*pName, "clearallcorpses"))
        {
            *type = 0;
            return IW3Campaign_ClearAllCorpses;
        }
        if (!I_stricmp(*pName, "angleclamp180"))
        {
            *type = 0;
            return Campaign_ScrClampAngle180;
        }
        if (!I_stricmp(*pName, "absangleclamp180"))
        {
            *type = 0;
            return Campaign_ScrAbsAngleClamp180;
        }
        if (!I_stricmp(*pName, "vectortoyaw"))
        {
            *type = 0;
            return IW4Campaign_VectorToYaw;
        }
#if defined(KISAK_T4_ACTOR_RUNTIME)
        if (!I_stricmp(*pName, "getcorpsearray"))
        {
            *type = 0;
            return IW4Campaign_GetCorpseArray;
        }
#endif
        if (!I_stricmp(*pName, "__jsg_iw4_get_thisthread"))
        {
            *type = 0;
            return IW4Campaign_GetThisThread;
        }
        if (!I_stricmp(*pName, "getfirstarraykey"))
        {
            *type = 0;
            return IW4Campaign_GetFirstArrayKey;
        }
        if (!I_stricmp(*pName, "getnextarraykey"))
        {
            *type = 0;
            return IW4Campaign_GetNextArrayKey;
        }
        if (!I_stricmp(*pName, "setdvarifuninitialized"))
        {
            *type = 0;
            return IW4Campaign_SetDvarIfUninitialized;
        }
        if (!I_stricmp(*pName, "setsaveddvar"))
        {
            *type = 0;
            return IW4Campaign_SetSavedDvar;
        }
        if (!I_stricmp(*pName, "setdevdvarifuninitialized"))
        {
            *type = 1;
            return IW4Campaign_SetDvarIfUninitialized;
        }
        if (!I_stricmp(*pName, "setdevdvar"))
        {
            *type = 1;
            return GScr_SetDvar;
        }
        if (!I_stricmp(*pName, "vehicle_getarray"))
        {
            *type = 0;
            return IW4Campaign_VehicleGetArray;
        }
    }

#if defined(KISAK_T4_ACTOR_RUNTIME)
    // IW4's bundled _debug.gsc script uses these global debug-camera setters.
    // The existing MP implementations match CoD4 SP's cl_freemove behavior;
    // expose only these two debug functions to the IW4 campaign profile.
    if (DB_IsIW4CampaignSession())
    {
        if (!I_stricmp(*pName, "getreflectionlocs"))
        {
            *type = 0;
            return reinterpret_cast<void(__cdecl *)()>(&IW3Campaign_GetReflectionLocs);
        }
        if (!I_stricmp(*pName, "setdebugorigin"))
        {
            *type = 0;
            return reinterpret_cast<void(__cdecl *)()>(&IW3Campaign_SetDebugOrigin);
        }
        if (!I_stricmp(*pName, "setdebugangles"))
        {
            *type = 0;
            return reinterpret_cast<void(__cdecl *)()>(&IW3Campaign_SetDebugAngles);
        }
    }
#endif

    if (!strcmp(*pName, "isarray"))
    {
        *type = 0;
        return IW3Shared_IsArray;
    }
    if (!strcmp(*pName, "bulletspread"))
    {
        *type = 0;
        return IW3Shared_BulletSpread;
    }
    if (!strcmp(*pName, "setsunlight"))
    {
        *type = 0;
        return IW3Shared_SetSunLight;
    }

#if defined(KISAK_T4_ACTOR_RUNTIME)
    // IW4 campaign scripts call the original CoD4 SP bad-place primitives.
    // The shared Path_MakeBadPlaceEx implementation preserves the authored
    // cylinder/arc/brush geometry and team filtering for the MP actor runtime.
    if (DB_IsIW4CampaignSession())
    {
        if (!I_stricmp(*pName, "badplace_delete"))
        {
            *type = 0;
            return reinterpret_cast<void(__cdecl *)()>(&IW3Campaign_BadPlaceDelete);
        }
        if (!I_stricmp(*pName, "badplace_cylinder"))
        {
            *type = 0;
            return reinterpret_cast<void(__cdecl *)()>(&IW3Campaign_BadPlaceCylinder);
        }
        if (!I_stricmp(*pName, "badplace_arc"))
        {
            *type = 0;
            return reinterpret_cast<void(__cdecl *)()>(&IW3Campaign_BadPlaceArc);
        }
        if (!I_stricmp(*pName, "badplace_brush"))
        {
            *type = 0;
            return reinterpret_cast<void(__cdecl *)()>(&IW3Campaign_BadPlaceBrush);
        }
    }
#endif

    if (Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname")))
    {
        if (!I_stricmp(*pName, "getMapSunLight"))
        {
            *type = 0;
            return IW3Campaign_GetMapSunLight;
        }
        if (!I_stricmp(*pName, "getMapSunDirection"))
        {
            *type = 0;
            return IW3Campaign_GetMapSunDirection;
        }
        if (!strcmp(*pName, "clearallcorpses"))
        {
            *type = 0;
            return IW3Campaign_ClearAllCorpses;
        }
        if (!strcmp(*pName, "getcommandfromkey"))
        {
            *type = 0;
            return IW3Campaign_GetCommandFromKey;
        }
        if (!strcmp(*pName, "setphysicsgravitydir"))
        {
            *type = 0;
            return IW3Campaign_SetPhysicsGravityDir;
        }
        if (!strcmp(*pName, "getallnodes"))
        {
            *type = 0;
            return reinterpret_cast<void(__cdecl *)()>(&Scr_GetAllNodes);
        }
        if (!I_stricmp(*pName, "getnode"))
        {
            *type = 0;
            return reinterpret_cast<void(__cdecl *)()>(&Scr_GetNode);
        }
        if (!I_stricmp(*pName, "getnodearray"))
        {
            *type = 0;
            return reinterpret_cast<void(__cdecl *)()>(&Scr_GetNodeArray);
        }
        if (!I_stricmp(*pName, "setSunDirection"))
        {
            *type = 0;
            return IW3Campaign_SetSunDirection;
        }
        if (!I_stricmp(*pName, "lerpSunDirection"))
        {
            *type = 0;
            return IW3Campaign_LerpSunDirection;
        }
        if (!I_stricmp(*pName, "resetSunDirection"))
        {
            *type = 0;
            return IW3Campaign_ResetSunDirection;
        }
        if (!I_stricmp(*pName, "resetSunLight"))
        {
            *type = 0;
            return IW3Campaign_ResetSunLight;
        }
        if (!I_stricmp(*pName, "objective_add"))
        {
            *type = 0;
            return IW3Campaign_ObjectiveAdd;
        }
        if (!strcmp(*pName, "badplace_delete"))
        {
            *type = 0;
            return reinterpret_cast<void(__cdecl *)()>(&IW3Campaign_BadPlaceDelete);
        }
        if (!strcmp(*pName, "badplace_cylinder"))
        {
            *type = 0;
            return reinterpret_cast<void(__cdecl *)()>(&IW3Campaign_BadPlaceCylinder);
        }
        if (!strcmp(*pName, "badplace_arc"))
        {
            *type = 0;
            return reinterpret_cast<void(__cdecl *)()>(&IW3Campaign_BadPlaceArc);
        }
        if (!strcmp(*pName, "badplace_brush"))
        {
            *type = 0;
            return reinterpret_cast<void(__cdecl *)()>(&IW3Campaign_BadPlaceBrush);
        }
        if (!strcmp(*pName, "magicbullet"))
        {
            *type = 0;
            return reinterpret_cast<void(__cdecl *)()>(&IW3Campaign_MagicBullet);
        }
        if (!strcmp(*pName, "spawnvehicle"))
        {
            *type = 0;
            return reinterpret_cast<void(__cdecl *)()>(&IW3Campaign_SpawnVehicle);
        }
        if (!strcmp(*pName, "getreflectionlocs"))
        {
            *type = 0;
            return reinterpret_cast<void(__cdecl *)()>(&IW3Campaign_GetReflectionLocs);
        }
        if (!I_stricmp(*pName, "setdebugorigin"))
        {
            *type = 0;
            return reinterpret_cast<void(__cdecl *)()>(&IW3Campaign_SetDebugOrigin);
        }
        if (!I_stricmp(*pName, "setdebugangles"))
        {
            *type = 0;
            return reinterpret_cast<void(__cdecl *)()>(&IW3Campaign_SetDebugAngles);
        }
    }

    if ((Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname"))
        || DB_HasGameplayCapability(MAP_CAPABILITY_HUMAN_ACTORS))
        && !I_stricmp(*pName, "weaponfightdist"))
    {
        *type = 0;
        return reinterpret_cast<void(__cdecl *)()>(&IW3Campaign_WeaponFightDist);
    }
    if ((Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname"))
        || DB_HasGameplayCapability(MAP_CAPABILITY_HUMAN_ACTORS))
        && !I_stricmp(*pName, "weaponmaxdist"))
    {
        *type = 0;
        return reinterpret_cast<void(__cdecl *)()>(&IW3Campaign_WeaponMaxDist);
    }
    if ((Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname"))
        || DB_HasGameplayCapability(MAP_CAPABILITY_HUMAN_ACTORS))
        && !I_stricmp(*pName, "isturretactive"))
    {
        *type = 0;
        return reinterpret_cast<void(__cdecl *)()>(&IW3Campaign_IsTurretActive);
    }

#if defined(KISAK_T4_ACTOR_RUNTIME)
    if (DB_HasGameplayCapability(MAP_CAPABILITY_HUMAN_ACTORS))
    {
        if (!strcmp(*pName, "getnode"))
        {
            *type = 0;
            return reinterpret_cast<void(__cdecl *)()>(&Scr_GetNode);
        }
        if (!strcmp(*pName, "getnodearray"))
        {
            *type = 0;
            return reinterpret_cast<void(__cdecl *)()>(&Scr_GetNodeArray);
        }
        if (!I_stricmp(*pName, "getallnodes"))
        {
            *type = 0;
            return reinterpret_cast<void(__cdecl *)()>(&Scr_GetAllNodes);
        }
    }
#endif

    if ((Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname"))
        || DB_HasGameplayCapability(MAP_CAPABILITY_HUMAN_ACTORS))
        && !strcmp(*pName, "issaverecentlyloaded"))
    {
        *type = 0;
        return IW3Campaign_IsSaveRecentlyLoaded;
    }

    if (Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname"))
        && !strcmp(*pName, "setmissiondvar"))
    {
        *type = 0;
        return IW3Campaign_SetMissionDvar;
    }

    if (Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname"))
        && !strcmp(*pName, "updategamerprofile"))
    {
        *type = 0;
        return Campaign_UpdateGamerProfile;
    }

    if ((DB_HasGameplayCapability(MAP_CAPABILITY_HUMAN_ACTORS) || DB_IsIW4CampaignSession())
        && !I_stricmp(*pName, "updategamerprofile"))
    {
        *type = 0;
        return Campaign_UpdateGamerProfile;
    }

    // IW5 PC's updategamerprofileall has one local profile to flush. Reuse
    // the same persisted campaign-profile writer and engine update command.
    if (DB_IsIW4CampaignSession() && !I_stricmp(*pName, "updategamerprofileall"))
    {
        *type = 0;
        return Campaign_UpdateGamerProfile;
    }

    if (Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname"))
        && !strcmp(*pName, "missionsuccess"))
    {
        *type = 0;
        return IW3Campaign_MissionSuccess;
    }

    if (Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname"))
        && !strcmp(*pName, "changelevel"))
    {
        *type = 0;
        return IW3Campaign_ChangeLevel;
    }

    // IW4 campaign scripts use the same native transition contract as the
    // original SP implementation, including an empty map for returning to
    // the frontend. Keep its player/reload checks and level state handling.
    if (DB_IsIW4CampaignSession() && !I_stricmp(*pName, "changelevel"))
    {
        *type = 0;
        return IW4Campaign_ChangeLevel;
    }

    if (Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname"))
        && !strcmp(*pName, "setsaveddvar"))
    {
        *type = 0;
        return IW3Campaign_SetSavedDvar;
    }

    // CoD4 common scripts use the stock SP/MP saved-dvar native. The MP
    // function table intentionally omits it, so expose the engine's existing
    // implementation when an ordinary IW3 map opts into shared actor assets
    // and scripts. Keep campaign and T4 routes on their dedicated adapters.
    if (DB_HasGameplayCapability(MAP_CAPABILITY_HUMAN_ACTORS)
        && !strcmp(*pName, "setsaveddvar"))
    {
        *type = 0;
        return IW3Campaign_SetSavedDvar;
    }

    if (Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname"))
        && !strcmp(*pName, "missionfailed"))
    {
        *type = 0;
        return IW3Campaign_MissionFailed;
    }

    if ((Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname"))
        || DB_HasGameplayCapability(MAP_CAPABILITY_HUMAN_ACTORS))
        && !strcmp(*pName, "getweaponclipmodel"))
    {
        // The shared implementation reads the same authentic WeaponDef field
        // as CoD4 SP and is also used by the separate WaW co-op adapter.
        *type = 0;
        return T4Coop_GetWeaponClipModel;
    }

    if (Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname"))
        && !I_stricmp(*pName, "getaiarray"))
    {
        *type = 0;
#if defined(KISAK_T4_ACTOR_RUNTIME)
        return IW3Shared_GetAIArray;
#else
        return T4Coop_UnsupportedActorQuery;
#endif
    }

    if (DB_HasGameplayCapability(MAP_CAPABILITY_HUMAN_ACTORS)
        && !I_stricmp(*pName, "getaiarray"))
    {
        *type = 0;
#if defined(KISAK_T4_ACTOR_RUNTIME)
        return IW3Shared_GetAIArray;
#else
        return T4Coop_UnsupportedActorQuery;
#endif
    }

    if (Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname"))
        && !strcmp(*pName, "getspawnerarray"))
    {
        *type = 0;
        return T4Coop_GetSpawnerArray;
    }

    if (Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname"))
        && !strcmp(*pName, "getspawnerteamarray"))
    {
        *type = 0;
        return IW3Campaign_GetSpawnerTeamArray;
    }

    if (DB_HasGameplayCapability(MAP_CAPABILITY_HUMAN_ACTORS)
        && !I_stricmp(*pName, "getspawnerteamarray"))
    {
        *type = 0;
        return IW3Campaign_GetSpawnerTeamArray;
    }

    if (Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname"))
        && (!strcmp(*pName, "gettimescale") || !strcmp(*pName, "settimescale")))
    {
        *type = 0;
        return !strcmp(*pName, "gettimescale") ? T4Coop_GetTimeScale : T4Coop_SetTimeScale;
    }
    if (DB_HasGameplayCapability(MAP_CAPABILITY_HUMAN_ACTORS)
        && (!strcmp(*pName, "gettimescale") || !strcmp(*pName, "settimescale")))
    {
        *type = 0;
        return !strcmp(*pName, "gettimescale") ? T4Coop_GetTimeScale : T4Coop_SetTimeScale;
    }

    // This builtin is part of WaW's campaign vehicle bootstrap. Keep it
    // session-gated so ordinary CoD4 MP continues to use its original symbol
    // table and expose the shared implementation's full precache behavior.
    if (DB_IsT4CoopSession() && !strcmp(*pName, "precachevehicle"))
    {
        *type = 0;
        return T4Coop_PrecacheVehicle;
    }
    if (DB_IsIW4CampaignSession() && !I_stricmp(*pName, "precachevehicle"))
    {
        *type = 0;
        return IW3Campaign_PrecacheVehicle;
    }
    if (Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname")) && !strcmp(*pName, "precachevehicle"))
    {
        *type = 0;
        return IW3Campaign_PrecacheVehicle;
    }

    if (DB_IsT4CoopSession() && !strcmp(*pName, "playsoundatposition"))
    {
        *type = 0;
        return T4Coop_PlaySoundAtPosition;
    }
    if (DB_IsT4CoopSession() && !strcmp(*pName, "getdate"))
    {
        *type = 0;
        return T4Coop_GetDate;
    }
    if (DB_IsT4CoopSession() && !strcmp(*pName, "badplacesenable"))
    {
        *type = 0;
        return T4Coop_BadPlacesEnable;
    }
    if (DB_IsT4CoopSession() && !strcmp(*pName, "disablegrenadesuicide"))
    {
        *type = 0;
        return T4Coop_DisableGrenadeSuicide;
    }
    if (DB_IsT4CoopSession() && !strcmp(*pName, "savegame"))
    {
        *type = 0;
        return T4Coop_ScrSaveGame;
    }

    if (Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname"))
        && !strcmp(*pName, "issavesuccessful"))
    {
        *type = 0;
        return IW3Campaign_IsSaveSuccessful;
    }

    if (Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname"))
        && !strcmp(*pName, "cinematicingame"))
    {
        *type = 0;
        return IW3Campaign_CinematicInGame;
    }
    if (Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname"))
        && !strcmp(*pName, "cinematicingamesync"))
    {
        *type = 0;
        return IW3Campaign_CinematicInGameSync;
    }
    if (Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname"))
        && !strcmp(*pName, "cinematicingameloop"))
    {
        *type = 0;
        return IW3Campaign_CinematicInGameLoop;
    }
    if (Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname"))
        && !strcmp(*pName, "cinematicingameloopresident"))
    {
        *type = 0;
        return IW3Campaign_CinematicInGameLoopResident;
    }
    if (Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname"))
        && !strcmp(*pName, "cinematicingameloopfromfastfile"))
    {
        *type = 0;
        return IW3Campaign_CinematicInGameLoopFromFastfile;
    }
    if (Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname"))
        && !strcmp(*pName, "stopcinematicingame"))
    {
        *type = 0;
        return IW3Campaign_StopCinematicInGame;
    }
    if (Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname"))
        && !strcmp(*pName, "iscinematicplaying"))
    {
        *type = 0;
        return IW3Campaign_IsCinematicPlaying;
    }
    if (Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname"))
        && !strcmp(*pName, "refreshhudcompass"))
    {
        *type = 0;
        return IW3Campaign_RefreshHudCompass;
    }
    if (Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname"))
        && !strcmp(*pName, "refreshhudammocounter"))
    {
        *type = 0;
        return IW3Campaign_RefreshHudAmmoCounter;
    }

    if (Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname")))
    {
        if (!strcmp(*pName, "savegamenocommit"))
        {
            *type = 0;
            return IW3Campaign_SaveGameNoCommit;
        }
        if (!strcmp(*pName, "savegame"))
        {
            *type = 0;
            return IW3Campaign_SaveGame;
        }
        if (!strcmp(*pName, "commitsave"))
        {
            *type = 0;
            return IW3Campaign_CommitSave;
        }
    }

    if (DB_IsT4CoopSession() && !strcmp(*pName, "newdebughudelem"))
    {
        *type = 0;
        return GScr_NewDebugHudElem;
    }

    if ((DB_IsT4CoopSession() || Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname"))
        || DB_HasGameplayCapability(MAP_CAPABILITY_HUMAN_ACTORS))
        && !strcmp(*pName, "createthreatbiasgroup"))
    {
        *type = 0;
        return T4Coop_CreateThreatBiasGroup;
    }
    if ((DB_IsT4CoopSession() || Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname"))
        || DB_HasGameplayCapability(MAP_CAPABILITY_HUMAN_ACTORS))
        && !strcmp(*pName, "threatbiasgroupexists"))
    {
        *type = 0;
        return T4Coop_ThreatBiasGroupExists;
    }
    if ((DB_IsT4CoopSession() || Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname"))
        || DB_HasGameplayCapability(MAP_CAPABILITY_HUMAN_ACTORS))
        && !strcmp(*pName, "getthreatbias"))
    {
        *type = 0;
        return T4Coop_GetThreatBias;
    }
    if ((DB_IsT4CoopSession() || Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname"))
        || DB_HasGameplayCapability(MAP_CAPABILITY_HUMAN_ACTORS))
        && !strcmp(*pName, "setthreatbias"))
    {
        *type = 0;
        return T4Coop_SetThreatBias;
    }
    if ((DB_IsT4CoopSession() || Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname"))
        || DB_HasGameplayCapability(MAP_CAPABILITY_HUMAN_ACTORS))
        && !strcmp(*pName, "setthreatbiasagainstall"))
    {
        *type = 0;
        return T4Coop_SetThreatBiasAgainstAll;
    }
    if (DB_IsT4CoopSession() && !strcmp(*pName, "setignoremegroup"))
    {
        *type = 0;
        return T4Coop_SetIgnoreMeGroup;
    }
    if ((Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname"))
        || DB_HasGameplayCapability(MAP_CAPABILITY_HUMAN_ACTORS))
        && !strcmp(*pName, "setignoremegroup"))
    {
        *type = 0;
        return T4Coop_SetIgnoreMeGroup;
    }

    if (DB_IsT4CoopSession() && !strcmp(*pName, "angleclamp180"))
    {
        *type = 0;
        return T4Coop_ScrClampAngle180;
    }
    if (DB_IsT4CoopSession() && !strcmp(*pName, "absangleclamp180"))
    {
        *type = 0;
        return T4Coop_ScrAbsAngleClamp180;
    }
    if (DB_IsT4CoopSession() && !strcmp(*pName, "newscorehudelem"))
    {
        *type = 0;
        return GScr_NewScoreHudElem;
    }
    if (DB_IsT4CoopSession() && !strcmp(*pName, "setsaveddvar"))
    {
        *type = 0;
        return T4Coop_SetSavedDvar;
    }
    if (DB_IsT4CoopSession() && !strcmp(*pName, "watersimenable"))
    {
        *type = 0;
        return T4Coop_WaterSimEnable;
    }
    if (DB_IsT4CoopSession() && !strcmp(*pName, "issaverecentlyloaded"))
    {
        *type = 0;
        return T4Coop_IsSaveRecentlyLoaded;
    }
    if (DB_IsT4CoopSession() && !strcmp(*pName, "getdifficulty"))
    {
        *type = 0;
        return T4Coop_GetDifficulty;
    }
    if ((Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname"))
        || DB_HasGameplayCapability(MAP_CAPABILITY_HUMAN_ACTORS))
        && !strcmp(*pName, "getdifficulty"))
    {
        *type = 0;
        return T4Coop_GetDifficulty;
    }
    if (DB_IsT4CoopSession() && !strcmp(*pName, "getweaponclipmodel"))
    {
        *type = 0;
        return T4Coop_GetWeaponClipModel;
    }
    if (DB_IsT4CoopSession() && !strcmp(*pName, "weaponcliptype"))
    {
        *type = 0;
        return T4Coop_WeaponClipType;
    }
#if defined(KISAK_T4_ACTOR_RUNTIME)
    if (DB_IsIW3CampaignSession() && !strcmp(*pName, "campaignspawngroupstate"))
        return IW3Campaign_SpawnGroupState;
    if (DB_IsIW3CampaignSession() && !strcmp(*pName, "campaignspawnparticipants"))
        return IW3Campaign_SpawnParticipants;
#endif
    if (Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname"))
        && (!strcmp(*pName, "get_players") || !strcmp(*pName, "getplayers")))
    {
        *type = 0;
        return IW3Campaign_GetPlayers;
    }
    if (DB_IsT4CoopSession() && (!strcmp(*pName, "getplayers") || !strcmp(*pName, "get_players")))
    {
        *type = 0;
        return T4Coop_GetPlayers;
    }
    if (DB_IsT4CoopSession() && !strcmp(*pName, "isgodmode"))
    {
        *type = 0;
        return T4Coop_IsGodMode;
    }
    if (Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname"))
        && !strcmp(*pName, "isgodmode"))
    {
        *type = 0;
        return IW3Campaign_IsGodMode;
    }
    if (Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname"))
        && !strcmp(*pName, "getkeybinding"))
    {
        *type = 0;
        return IW3Campaign_GetKeyBinding;
    }
    if (Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname"))
        && !strcmp(*pName, "giveachievement"))
    {
        *type = 0;
        return IW3Campaign_GiveAchievement;
    }
    if (DB_IsT4CoopSession() && !strcmp(*pName, "vectorcross"))
    {
        *type = 0;
        return T4Coop_VectorCross;
    }
    if ((DB_IsT4CoopSession() || DB_IsIW4CampaignSession()
        || Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname")))
        && !I_stricmp(*pName, "objective_additionalposition"))
    {
        *type = 0;
        return T4_ObjectiveAdditionalPosition;
    }
    if (Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname"))
        && !strcmp(*pName, "objective_additionalcurrent"))
    {
        *type = 0;
        return +[]() {
            for (unsigned int arg = 0; arg < Scr_GetNumParam(); ++arg)
            {
                const int index = Scr_GetInt(arg);
                if (index < 0 || index >= MAX_OBJECTIVES)
                    Scr_ParamError(arg, "illegal objective index");
                level.objectives[index].state = OBJST_CURRENT;
            }
        };
    }
    if ((Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname")) || DB_IsIW4CampaignSession())
        && !I_stricmp(*pName, "objective_string"))
    {
        *type = 0;
        return IW3Campaign_ObjectiveStringWithMessage;
    }
    if ((Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname")) || DB_IsIW4CampaignSession())
        && !I_stricmp(*pName, "objective_string_nomessage"))
    {
        *type = 0;
        return IW3Campaign_ObjectiveStringWithoutMessage;
    }
    if (DB_IsIW4CampaignSession() && !I_stricmp(*pName, "objective_setpointertextoverride"))
    {
        *type = 0;
        return IW4Campaign_ObjectiveSetPointerTextOverride;
    }
    if (DB_IsT4CoopSession() && (!strcmp(*pName, "objective_string") || !strcmp(*pName, "objective_string_nomessage")))
    {
        *type = 0;
        return T4_ObjectiveString;
    }
    if (DB_IsT4CoopSession() && !strcmp(*pName, "getcycleoriginoffset"))
    {
        *type = 0;
        return T4Coop_GetCycleOriginOffset;
    }
    if (DB_IsT4CoopSession() && !strcmp(*pName, "getstartangles"))
    {
        *type = 0;
        return T4Coop_GetStartAngles;
    }
    if (DB_IsT4CoopSession() && !strcmp(*pName, "getstartorigin"))
    {
        *type = 0;
        return T4Coop_GetStartOrigin;
    }
    if ((Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname"))
        || DB_HasGameplayCapability(MAP_CAPABILITY_HUMAN_ACTORS))
        && !I_stricmp(*pName, "getstartorigin"))
    {
        *type = 0;
        return T4Coop_GetStartOrigin;
    }
    if ((Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname"))
        || DB_HasGameplayCapability(MAP_CAPABILITY_HUMAN_ACTORS))
        && !I_stricmp(*pName, "getstartangles"))
    {
        *type = 0;
        return T4Coop_GetStartAngles;
    }
    if (Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname")) && !strcmp(*pName, "getcycleoriginoffset"))
    {
        *type = 0;
        return T4Coop_GetCycleOriginOffset;
    }
    if (DB_IsT4CoopSession() && !strcmp(*pName, "clientsysregister"))
    {
        *type = 0;
        return T4Coop_ClientSysRegister;
    }
    if (DB_IsT4CoopSession() && !strcmp(*pName, "clientsyssetstate"))
    {
        *type = 0;
        return T4Coop_ClientSysSetState;
    }
    if (DB_IsT4CoopSession() && !strcmp(*pName, "getsnapshotindexarray"))
    {
        *type = 0;
        return T4Coop_GetSnapshotIndexArray;
    }
    if (DB_IsT4CoopSession() && !strcmp(*pName, "snapshotacknowledged"))
    {
        *type = 0;
        return T4Coop_SnapshotAcknowledged;
    }
    if (DB_IsT4CoopSession() && !strcmp(*pName, "gettimescale"))
    {
        *type = 0;
        return T4Coop_GetTimeScale;
    }
    if (DB_IsT4CoopSession() && !strcmp(*pName, "settimescale"))
    {
        *type = 0;
        return T4Coop_SetTimeScale;
    }
    if (DB_IsT4CoopSession() && !strcmp(*pName, "activateclientexploder"))
    {
        *type = 0;
        return T4Coop_ClientExploder<true>;
    }
    if (DB_IsT4CoopSession() && !strcmp(*pName, "deactivateclientexploder"))
    {
        *type = 0;
        return T4Coop_ClientExploder<false>;
    }
    if (DB_IsT4CoopSession() && !strcmp(*pName, "getnumexpectedplayers"))
    {
        *type = 0;
        return T4Coop_GetNumExpectedPlayers;
    }
    if (DB_IsT4CoopSession() && !strcmp(*pName, "getnumconnectedplayers"))
    {
        *type = 0;
        return T4Coop_GetNumConnectedPlayers;
    }
    if (DB_IsT4CoopSession() && !strcmp(*pName, "numremoteclients"))
    {
        *type = 0;
        return T4Coop_NumRemoteClients;
    }
    if (DB_IsT4CoopSession() && !strcmp(*pName, "getaiarray"))
    {
        *type = 0;
        return T4Coop_GetAIArray;
    }
    if ((DB_IsT4CoopSession() || DB_HasGameplayCapability(MAP_CAPABILITY_HUMAN_ACTORS))
        && !I_stricmp(*pName, "getspawnerarray"))
    {
        *type = 0;
        return T4Coop_GetSpawnerArray;
    }
    if (DB_IsT4CoopSession() && !strcmp(*pName, "getallvehiclenodes"))
    {
        *type = 0;
        return T4Coop_GetAllVehicleNodes;
    }
    if ((DB_IsT4CoopSession() || DB_IsIW4CampaignSession()
        || Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname")))
        && !I_stricmp(*pName, "getvehiclenode"))
    {
        *type = 0;
        return GScr_GetVehicleNode;
    }
    if ((DB_IsT4CoopSession() || DB_IsIW4CampaignSession()
        || Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname")))
        && !I_stricmp(*pName, "getvehiclenodearray"))
    {
        *type = 0;
        return GScr_GetVehicleNodeArray;
    }
    if ((DB_IsT4CoopSession() || DB_IsIW4CampaignSession()
        || Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname")))
        && !I_stricmp(*pName, "getallvehiclenodes"))
    {
        *type = 0;
        return GScr_GetAllVehicleNodes;
    }
    if ((DB_IsT4CoopSession() || Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname")))
        && !I_stricmp(*pName, "getaispeciesarray"))
    {
        *type = 0;
        return T4Coop_GetAISpeciesArray;
    }
#if defined(KISAK_T4_ACTOR_RUNTIME)
    if (DB_HasGameplayCapability(MAP_CAPABILITY_HUMAN_ACTORS)
        && !I_stricmp(*pName, "getaispeciesarray"))
    {
        *type = 0;
        return T4Coop_GetAISpeciesArray;
    }
#endif
    if ((DB_IsT4CoopSession() || Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname"))
        || DB_HasGameplayCapability(MAP_CAPABILITY_HUMAN_ACTORS))
        && !I_stricmp(*pName, "isai"))
    {
        *type = 0;
#if defined(KISAK_T4_ACTOR_RUNTIME)
        return GScr_IsAI;
#else
        return T4Coop_UnsupportedActorQuery;
#endif
    }
    if (Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname")) && !strcmp(*pName, "issentient"))
    {
        *type = 0;
#if defined(KISAK_T4_ACTOR_RUNTIME)
        return IW3Campaign_IsSentient;
#else
        return T4Coop_UnsupportedActorQuery;
#endif
    }
    if (DB_HasGameplayCapability(MAP_CAPABILITY_HUMAN_ACTORS)
        && !strcmp(*pName, "issentient"))
    {
        *type = 0;
#if defined(KISAK_T4_ACTOR_RUNTIME)
        return IW3Campaign_IsSentient;
#else
        return T4Coop_UnsupportedActorQuery;
#endif
    }
    if (DB_IsT4CoopSession() && !strcmp(*pName, "issentient"))
    {
        *type = 0;
        return T4Coop_IsSentient;
    }
    if (DB_IsT4CoopSession() && !strcmp(*pName, "findpath"))
    {
        *type = 0;
        return T4Coop_FindPath;
    }
    if (DB_IsT4CoopSession() && !strcmp(*pName, "oktospawn"))
    {
        *type = 0;
        return T4Coop_OkToSpawn;
    }
    if (DB_IsT4CoopSession() && !strcmp(*pName, "iscoopepd"))
    {
        *type = 0;
        return T4Coop_IsDemo;
    }
    if (DB_IsT4CoopSession() && !strcmp(*pName, "coopinfo"))
    {
        *type = 0;
        return T4Coop_UnsupportedCoopInfo;
    }
    if (DB_IsT4CoopSession() && (!strcmp(*pName, "updategamerprofile")
        || !strcmp(*pName, "setpersistentprofilevar") || !strcmp(*pName, "getpersistentprofilevar")))
    {
        *type = 0;
        return T4Coop_UnsupportedProfileUpdate;
    }
    if (DB_IsT4CoopSession() && !strcmp(*pName, "missionfailed"))
    {
        *type = 0;
        return T4Coop_MissionFailed;
    }
    if (DB_IsT4CoopSession() && !strcmp(*pName, "setcollectible"))
    {
        *type = 0;
        return T4Coop_SetCollectible;
    }
    if (DB_IsT4CoopSession() && !strcmp(*pName, "unsetcollectible"))
    {
        *type = 0;
        return T4Coop_UnsetCollectible;
    }
    if (DB_IsT4CoopSession() && !strcmp(*pName, "hascollectible"))
    {
        *type = 0;
        return T4Coop_HasCollectible;
    }
    if ((DB_IsT4CoopSession() || Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname"))
        || DB_HasGameplayCapability(MAP_CAPABILITY_HUMAN_ACTORS))
        && !I_stricmp(*pName, "getdebugdvar"))
    {
        *type = 1;
        return T4Coop_GetDebugDvar;
    }
    if ((DB_IsT4CoopSession() || Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname"))
        || DB_HasGameplayCapability(MAP_CAPABILITY_HUMAN_ACTORS))
        && !I_stricmp(*pName, "getdebugdvarint"))
    {
        *type = 1;
        return T4Coop_GetDebugDvarInt;
    }
    if ((DB_IsT4CoopSession() || Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname"))
        || DB_HasGameplayCapability(MAP_CAPABILITY_HUMAN_ACTORS))
        && !I_stricmp(*pName, "getdebugdvarfloat"))
    {
        *type = 1;
        return T4Coop_GetDebugDvarFloat;
    }
    if (DB_IsT4CoopSession() && !strcmp(*pName, "getallnodes"))
    {
        *type = 0;
        return T4Coop_GetAllNodes;
    }
    if (DB_IsT4CoopSession() && !strcmp(*pName, "generatepath"))
    {
        *type = 0;
        return T4Coop_GeneratePath;
    }
    if (DB_IsT4CoopSession() && !strcmp(*pName, "getnode"))
    {
        *type = 0;
        return T4Coop_GetNode;
    }
    if (DB_IsT4CoopSession() && !strcmp(*pName, "getnodearray"))
    {
        *type = 0;
        return T4Coop_GetNodeArray;
    }
    if (DB_IsIW4CampaignSession() && !I_stricmp(*pName, "setblur"))
    {
        *type = 0;
        return Campaign_SetBlur;
    }
    if (DB_IsT4CoopSession() && !strcmp(*pName, "setblur"))
    {
        *type = 0;
        return Campaign_SetBlur;
    }
    if (Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname"))
        && !strcmp(*pName, "setblur"))
    {
        *type = 0;
        return Campaign_SetBlur;
    }
    if (Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname"))
        && !strcmp(*pName, "setculldist"))
    {
        *type = 0;
        return +[]() {
            if (Scr_GetNumParam() != 1)
                Scr_Error("Incorrect number of parameters\n");
            SV_SetConfigstring(CS_CULLDIST, va("%g", Scr_GetFloat(0)));
        };
    }

    for (i = 0; i < ARRAY_COUNT(functions); ++i)
    {
        if (!strcmp(*pName, functions[i].actionString))
        {
            *pName = functions[i].actionString;
            *type = functions[i].type;
            return functions[i].actionFunc;
        }
    }
    // Included GSC functions are imported after the including file is parsed.
    // Let those unresolved-at-parse-time names follow the script linker;
    // only true engine symbols should bind to the explicit runtime trap.
    if (T4Coop_CanLinkMissingScriptSymbol() && !T4Coop_IsFunctionDeclaredInCurrentScriptGraph(*pName))
    {
        *type = 0;
        T4Coop_ReportUnimplementedScriptSymbol("function", *pName);
        return T4Coop_UnlinkedScriptFunction;
    }
    return 0;
}

void(__cdecl *__cdecl BuiltIn_GetMethod(const char **pName, int *type))(scr_entref_t)
{
    uint32_t i; // [esp+18h] [ebp-4h]

    for (i = 0; i < ARRAY_COUNT(methods_2); ++i)
    {
        if (!strcmp(*pName, methods_2[i].actionString))
        {
            *pName = methods_2[i].actionString;
            *type = methods_2[i].type;
            return methods_2[i].actionFunc;
        }
    }
    return 0;
}

#if defined(KISAK_T4_ACTOR_RUNTIME)
static void __cdecl IW3Campaign_UpdatePlayerSightAccuracy(scr_entref_t entref)
{
    actor_s *actor = Actor_Get(entref);
    sentient_s *enemy = Actor_GetTargetSentient(actor);
    if (!enemy || !enemy->ent || !enemy->ent->client)
    {
        actor->playerSightAccuracy = 1.0f;
        return;
    }

    float enemyEye[3];
    float enemyOrigin[3];
    float eyeOffset[3];
    Sentient_GetEyePosition(enemy, enemyEye);
    Vec3Copy(enemy->ent->client->ps.origin, enemyOrigin);
    Vec3Sub(enemyEye, enemyOrigin, eyeOffset);

    float accuracy = 0.0f;
    if (Actor_CanSeePointEx(actor, enemyEye, actor->fovDot, actor->fMaxSightDistSqrd, enemy->ent->s.number))
        accuracy += 0.1f;
    const float sampleFractions[3] = { 0.75f, 0.5f, 0.25f };
    for (const float fraction : sampleFractions)
    {
        float samplePoint[3];
        Vec3Mad(enemyOrigin, fraction, eyeOffset, samplePoint);
        if (Actor_CanSeePointEx(actor, samplePoint, actor->fovDot, actor->fMaxSightDistSqrd, enemy->ent->s.number))
            accuracy += 0.3f;
    }
    actor->playerSightAccuracy = accuracy >= 0.1f ? accuracy : 0.1f;
}

static void __cdecl IW3Campaign_CheckCoverExitPosWithPath(scr_entref_t entref)
{
    actor_s *actor = Actor_Get(entref);
    float exitPos[3];
    Scr_GetVector(0, exitPos);
    if (!Actor_HasPath(actor) || !actor->sentient->pPrevClaimedNode)
    {
        Scr_AddBool(false);
        return;
    }

    const int pathLength = actor->Path.wPathLen;
    int negotiationStart = pathLength - 3;
    if (negotiationStart < actor->Path.wNegotiationStartNode)
        negotiationStart = actor->Path.wNegotiationStartNode;
    int pathIndex = pathLength - 2;
    int negativeDotCount = 0;
    const float distanceSq = Vec2DistanceSq(actor->ent->r.currentOrigin, exitPos);
    const float maxDistanceSq = distanceSq < 16384.0f ? 16384.0f : distanceSq;
    if (pathIndex < negotiationStart)
    {
        Scr_AddBool(true);
        return;
    }

    do
    {
        const float *point = actor->Path.pts[pathIndex].vOrigPoint;
        const float actorToPointX = point[0] - actor->ent->r.currentOrigin[0];
        const float actorToPointY = point[1] - actor->ent->r.currentOrigin[1];
        const float actorToExitX = exitPos[0] - actor->ent->r.currentOrigin[0];
        const float actorToExitY = exitPos[1] - actor->ent->r.currentOrigin[1];
        const bool forwardOfExit = actorToPointX * actorToExitX + actorToPointY * actorToExitY >= 0.0f;
        if (!forwardOfExit && ++negativeDotCount > 1)
        {
            Scr_AddBool(false);
            return;
        }

        const float pointX = point[0] - actor->ent->r.currentOrigin[0];
        const float pointY = point[1] - actor->ent->r.currentOrigin[1];
        if (pointX * pointX + pointY * pointY > maxDistanceSq)
        {
            Scr_AddBool(pathIndex != pathLength - 2 || negativeDotCount == 0);
            return;
        }
        if (--pathIndex < negotiationStart)
        {
            Scr_AddBool(true);
            return;
        }
    } while (true);
}

static void __cdecl IW3Campaign_SetProneAnimNodes(scr_entref_t entref)
{
    const float downAngle = Scr_GetFloat(0);
    const float upAngle = Scr_GetFloat(1);
    if (downAngle >= 0.0f)
        Scr_Error("Down angle (parameter 1) must be set to be less than 0.");
    if (upAngle <= 0.0f)
        Scr_Error("Up angle (parameter 2) must be set to be greater than 0.");

    actor_s *actor = Actor_Get(entref);
    XAnimTree_s *tree = G_GetActorAnimTree(actor);
    IW3CampaignProneAnimSet &animSet = s_iw3CampaignProneAnimSets[actor->ent->s.number];
    actor->fInvProneAnimLowPitch = 1.0f / downAngle;
    actor->fInvProneAnimHighPitch = 1.0f / upAngle;
    animSet.low = Scr_GetAnim(2, tree).index;
    animSet.level = Scr_GetAnim(3, tree).index;
    animSet.high = Scr_GetAnim(4, tree).index;
    animSet.configured = true;
    actor->fProneLastDiff = 360.0f;
}

static void __cdecl IW3Campaign_ExitProne(scr_entref_t entref)
{
    actor_s *actor = Actor_Get(entref);
    const unsigned int transitionTime = static_cast<unsigned int>(Scr_GetFloat(0) * 1000.0f);
    G_ActorExitProne(actor, transitionTime);
}

static void __cdecl IW3Campaign_EnterProne(scr_entref_t entref)
{
    actor_s *actor = Actor_Get(entref);
    const IW3CampaignProneAnimSet &animSet = s_iw3CampaignProneAnimSets[actor->ent->s.number];
    if (!animSet.configured || actor->fInvProneAnimLowPitch == 0.0f
        || actor->fInvProneAnimHighPitch == 0.0f)
    {
        Scr_Error("Must call SetProneAnimNodes before calling EnterProne");
        return;
    }

    const unsigned int transitionTime = static_cast<unsigned int>(Scr_GetFloat(0) * 1000.0f);
    G_ActorEnterProne(actor, transitionTime);
}

static void __cdecl IW3Campaign_UpdateProne(scr_entref_t entref)
{
    actor_s *actor = Actor_Get(entref);
    if (!BG_ActorIsProne(&actor->ProneInfo, level.time))
        return;

    XAnimTree_s *tree = G_GetActorAnimTree(actor);
    const scr_anim_s lowAnim = Scr_GetAnim(0, tree);
    const scr_anim_s highAnim = Scr_GetAnim(1, tree);
    const float weight = Scr_GetFloat(2);
    const float blendTime = Scr_GetFloat(3);
    const float rate = Scr_GetFloat(4);
    DObj_s *serverDObj = Com_GetServerDObj(actor->ent->s.number);
    XAnimSetCompleteGoalWeight(serverDObj, lowAnim.index, weight, blendTime, rate, 0, 0, 0);
    XAnimSetCompleteGoalWeight(serverDObj, highAnim.index, weight, blendTime, rate, 0, 0, 0);

    const IW3CampaignProneAnimSet &animSet = s_iw3CampaignProneAnimSets[actor->ent->s.number];
    if (!animSet.configured)
        return;

    const float pitchDiff = actor->ProneInfo.fWaistPitch - actor->ProneInfo.fTorsoPitch;
    const float wrappedPitchDiff = pitchDiff - floorf(pitchDiff / 360.0f + 0.5f) * 360.0f;
    if (actor->fProneLastDiff == wrappedPitchDiff)
        return;

    float lowWeight = 0.0f;
    float highWeight = 0.0f;
    if (wrappedPitchDiff >= 0.0f)
        highWeight = actor->fInvProneAnimHighPitch * wrappedPitchDiff;
    else
        lowWeight = actor->fInvProneAnimLowPitch * wrappedPitchDiff;
    if (lowWeight > 0.99f)
        lowWeight = 0.99f;
    if (highWeight > 0.99f)
        highWeight = 0.99f;
    const float levelWeight = 1.0f - lowWeight - highWeight;
    XAnimSetGoalWeight(serverDObj, animSet.low, lowWeight, 0.05f, 1.0f, 0, 0, 0);
    XAnimSetGoalWeight(serverDObj, animSet.level, levelWeight, 0.05f, 1.0f, 0, 0, 0);
    XAnimSetGoalWeight(serverDObj, animSet.high, highWeight, 0.05f, 1.0f, 0, 0, 0);
    actor->fProneLastDiff = wrappedPitchDiff;
}

static void __cdecl IW3Campaign_MagicGrenadeManual(scr_entref_t entref)
{
    gentity_s *entity = GetEntity(entref);
    actor_s *actor = entity ? entity->actor : nullptr;
    if (!actor)
    {
        Scr_Error("MagicGrenadeManual only supports actors.\n");
        return;
    }

    const int paramCount = Scr_GetNumParam();
    if (paramCount != 2 && paramCount != 3)
    {
        Scr_Error("<actor> MagicGrenadeManual <origin> <velocity> [time To Blow (seconds)].\n");
        return;
    }

    float origin[3];
    float velocity[3];
    Scr_GetVector(0, origin);
    Scr_GetVector(1, velocity);
    const int fuseTime = paramCount == 3 ? static_cast<int>(Scr_GetFloat(2) * 1000.0f) : 5000;
    if (!actor->iGrenadeWeaponIndex)
    {
        Scr_Error(va("Actor [%s] doesn't have a grenade weapon set.", SL_ConvertToString(entity->classname)));
        return;
    }

    G_FireGrenade(entity, origin, velocity, actor->iGrenadeWeaponIndex, 0, 1, fuseTime);
}

static void __cdecl T4Coop_MagicGrenadeType(scr_entref_t entref)
{
    gentity_s *entity = GetEntity(entref);
    const int paramCount = Scr_GetNumParam();
    if (paramCount != 3 && paramCount != 4)
    {
        Scr_Error("USAGE: <entity> MagicGrenadeType( <grenade weapon>, <origin>, <velocity>, [fuse seconds] )");
        return;
    }

    const uint32_t weaponIndex = BG_FindWeaponIndexForName(Scr_GetString(0));
    if (!weaponIndex)
    {
        Scr_ParamError(0, "grenade weapon is not loaded");
        return;
    }
    const WeaponDef *weapon = BG_GetWeaponDef(weaponIndex);
    if (!weapon || weapon->weapType != WEAPTYPE_GRENADE)
    {
        Scr_ParamError(0, "weapon must be a grenade type");
        return;
    }

    float origin[3];
    float velocity[3];
    Scr_GetVector(1, origin);
    Scr_GetVector(2, velocity);

    int fuseMilliseconds = 5000;
    if (paramCount == 4)
    {
        const double milliseconds = static_cast<double>(Scr_GetFloat(3)) * 1000.0;
        if (!std::isfinite(milliseconds)
            || milliseconds < static_cast<double>((std::numeric_limits<int>::min)())
            || milliseconds > static_cast<double>((std::numeric_limits<int>::max)()))
        {
            Scr_ParamError(3, "fuse duration must be finite and fit in milliseconds");
            return;
        }
        fuseMilliseconds = static_cast<int>(milliseconds);
    }

    G_FireGrenade(entity, origin, velocity, static_cast<int>(weaponIndex), 0, 1, fuseMilliseconds);
}

static void __cdecl IW3Campaign_MagicGrenade(scr_entref_t entref)
{
    gentity_s *entity = GetEntity(entref);
    actor_s *actor = entity ? entity->actor : nullptr;
    if (!actor)
    {
        Scr_Error("MagicGrenade only supports actors.\n");
        return;
    }

    const int paramCount = Scr_GetNumParam();
    if (paramCount != 2 && paramCount != 3)
    {
        Scr_Error("<actor> MagicGrenade <origin> <target position> [time to blow (seconds)].\n");
        return;
    }

    if (!actor->iGrenadeWeaponIndex)
    {
        Scr_Error(va("Actor [%s] doesn't have a grenade weapon set.", SL_ConvertToString(entity->classname)));
        return;
    }

    float start[3];
    float target[3];
    float land[3];
    Scr_GetVector(0, start);
    Scr_GetVector(1, target);

    WeaponDef *grenadeWeapon = BG_GetWeaponDef(actor->iGrenadeWeaponIndex);
    if (!grenadeWeapon)
    {
        Scr_Error("MagicGrenade actor grenade weapon has no weapon definition");
        return;
    }
    float traceStart[3] = { target[0], target[1], target[2] + 1.0f };
    float traceEnd[3] = { target[0], target[1], target[2] - 1.0f };
    trace_t trace{};
    G_MissileTrace(&trace, traceStart, traceEnd, ENTITYNUM_NONE, 2065);
    const int surfaceType = trace.fraction == 1.0f ? 0 : SURF_TYPEINDEX(trace.surfaceFlags);
    const float bounce = (grenadeWeapon->perpendicularBounce[surfaceType]
        - grenadeWeapon->parallelBounce[surfaceType]) * 0.93970001f
        + grenadeWeapon->parallelBounce[surfaceType];
    const float landingFraction = 1.0f - bounce;
    for (int axis = 0; axis < 3; ++axis)
        land[axis] = start[axis] + (target[axis] - start[axis]) * landingFraction;

    float velocity[3];
    bool foundToss = ActorCmd_CheckGrenadeThrowToss(actor, start, land, "min energy", velocity)
        || ActorCmd_CheckGrenadeThrowToss(actor, start, land, "max energy", velocity)
        || ActorCmd_CheckGrenadeThrowToss(actor, start, land, "max time", velocity);
    if (!foundToss)
    {
        Com_DPrintf(CON_CHANNEL_PARSERSCRIPT,
            "MagicGrenade: none of the MP grenade toss solutions cleared the collision path.\n");
        return;
    }

    const int fuseTime = paramCount == 3 ? static_cast<int>(Scr_GetFloat(2) * 1000.0f) : 5000;
    G_FireGrenade(entity, start, velocity, actor->iGrenadeWeaponIndex, 0, 1, fuseTime);
}

static void __cdecl IW3Campaign_GetTurret(scr_entref_t entref)
{
    actor_s *actor = Actor_Get(entref);
    gentity_s *turret = actor->pTurret;
    if (turret && turret->r.ownerNum.isDefined() && turret->r.ownerNum.ent() == actor->ent)
    {
        Scr_AddEntity(turret);
    }
}

static void __cdecl IW3Campaign_SetTurretFiring(scr_entref_t entref, bool firing)
{
    gentity_s *ent = GetEntity(entref);
    if (!ent->pTurretInfo)
    {
        Scr_Error(va("entity type '%s' is not a turret", SL_ConvertToString(ent->classname)));
        return;
    }
    if (firing)
        ent->pTurretInfo->flags |= TURRET_FIRING;
    else
        ent->pTurretInfo->flags &= ~TURRET_FIRING;
}

static void __cdecl IW3Campaign_SetTurretTeam(scr_entref_t entref)
{
    gentity_s *ent = GetEntity(entref);
    if (!ent->pTurretInfo)
    {
        Scr_Error(va("entity type '%s' is not a turret", SL_ConvertToString(ent->classname)));
        return;
    }

    const char *teamName = Scr_GetString(0);
    if (!I_stricmp(teamName, "allies"))
        ent->team = TEAM_ALLIES;
    else if (!I_stricmp(teamName, "axis"))
        ent->team = TEAM_AXIS;
    else
        Scr_Error(va("unknown team '%s', should be 'axis' or 'allies'\\n", teamName));
}

static void __cdecl IW3Campaign_SetShadowHint(scr_entref_t entref)
{
    gentity_s *ent = GetEntity(entref);
    const char *hintName = Scr_GetString(0);
    int hintFlags = 0;
    if (!I_stricmp(hintName, "normal"))
        hintFlags = 0;
    else if (!I_stricmp(hintName, "never"))
        hintFlags = 0x2000;
    else if (!I_stricmp(hintName, "high_priority"))
        hintFlags = 0x6000;
    else if (!I_stricmp(hintName, "low_priority"))
        hintFlags = 0x4000;
    else if (!I_stricmp(hintName, "always"))
        hintFlags = 0x8000;
    else if (!I_stricmp(hintName, "receiver"))
        hintFlags = 0xA000;
    else
        Scr_Error("setshadowhint argument must be \"normal\", \"never\", \"high_priority\", \"low_priority\", \"always\", or \"receiver\".");

    ent->s.lerp.eFlags = (ent->s.lerp.eFlags & 0xFFFF1FFF) | hintFlags;
}

static void __cdecl IW3Campaign_StartFiring(scr_entref_t entref)
{
    IW3Campaign_SetTurretFiring(entref, true);
}

static void __cdecl IW3Campaign_StopFiring(scr_entref_t entref)
{
    IW3Campaign_SetTurretFiring(entref, false);
}

static void __cdecl IW3Campaign_SetTurretUsable(scr_entref_t entref, bool usable)
{
    gentity_s *ent = GetEntity(entref);
    if (!ent->pTurretInfo)
    {
        Scr_Error(va("entity type '%s' is not a turret", SL_ConvertToString(ent->classname)));
        return;
    }

    // Match CoD4 SP GScr_MakeTurretUsable/Unusable. The campaign MP adapter
    // uses its own turretInfo_s, but preserves this shared usability bit.
    if (usable)
        ent->pTurretInfo->flags |= 0x1000u;
    else
        ent->pTurretInfo->flags &= ~0x1000u;
}

static void __cdecl IW3Campaign_MakeTurretUsable(scr_entref_t entref)
{
    IW3Campaign_SetTurretUsable(entref, true);
}

static void __cdecl IW3Campaign_MakeTurretUnusable(scr_entref_t entref)
{
    IW3Campaign_SetTurretUsable(entref, false);
}

static void __cdecl IW4Campaign_SetEntityUsable(scr_entref_t entref, bool usable)
{
    gentity_s *ent = GetEntity(entref);
    if (ent->pTurretInfo)
    {
        // MW2 uses MakeUsable/MakeUnusable on real turrets as well. Retain the
        // CoD4 SP turret's native usability contract for those receivers.
        if (usable)
            ent->pTurretInfo->flags |= 0x1000u;
        else
            ent->pTurretInfo->flags &= ~0x1000u;
        return;
    }

    // IW4 exposes MakeUsable on generic entities too. The shared MP player-use
    // path discovers such entities through CONTENTS_USE and sends the normal
    // "trigger" notification when the player activates them.
    if (usable)
    {
        ent->r.contents |= CONTENTS_USE;
        if (ent->s.un2.hintString == 0)
            ent->s.un2.hintString = HINT_NOICON;
    }
    else
    {
        ent->r.contents &= ~CONTENTS_USE;
    }
    SV_LinkEntity(ent);
}

static void __cdecl IW4Campaign_MakeUsable(scr_entref_t entref)
{
    IW4Campaign_SetEntityUsable(entref, true);
}

static void __cdecl IW4Campaign_MakeUnusable(scr_entref_t entref)
{
    IW4Campaign_SetEntityUsable(entref, false);
}

static void __cdecl IW3Campaign_UseTurret(scr_entref_t entref)
{
    actor_s *actor = Actor_Get(entref);
    gentity_s *turret = Scr_GetEntity(0);
    if (!turret->pTurretInfo)
    {
        Scr_ParamError(0, "can only use a turret");
        return;
    }

    const bool canUse = IW3Campaign_ActorCanUseTurret(actor, turret);
    actor->pTurret = canUse ? turret : nullptr;
    const uint32_t actorTurretFlag = 0x4'000'000u;
    if (canUse)
        turret->flags = static_cast<gentityFlags_t>(static_cast<uint32_t>(turret->flags) | actorTurretFlag);
    else
        turret->flags = static_cast<gentityFlags_t>(static_cast<uint32_t>(turret->flags) & ~actorTurretFlag);
    Scr_AddBool(canUse);
}

static void __cdecl IW3Campaign_StopUseTurret(scr_entref_t entref)
{
    actor_s *actor = Actor_Get(entref);
    if (actor->pTurret)
    {
        const uint32_t actorTurretFlag = 0x4'000'000u;
        actor->pTurret->flags = static_cast<gentityFlags_t>(
            static_cast<uint32_t>(actor->pTurret->flags) & ~actorTurretFlag);
        actor->pTurret = nullptr;
    }
}

static void __cdecl IW3Campaign_SetDefaultDropPitch(scr_entref_t entref)
{
    if (Scr_GetNumParam() != 1)
    {
        Scr_Error("illegal call to setdefaultdroppitch()\n");
        return;
    }
    gentity_s *ent = GetEntity(entref);
    if (!ent->pTurretInfo)
    {
        Scr_Error("entity is not a turret");
        return;
    }

    // CoD4 SP turret_SetDefaultDropPitch stores this value directly. Use the
    // MP turretInfo_s field consumed by this runtime's turret initialization.
    ent->pTurretInfo->dropPitch = Scr_GetFloat(0);
}

static void __cdecl IW3Campaign_RestoreDefaultDropPitch(scr_entref_t entref)
{
    if (Scr_GetNumParam() != 0)
    {
        Scr_Error("illegal call to restoredefaultdroppitch()\n");
        return;
    }
    gentity_s *ent = GetEntity(entref);
    if (!ent->pTurretInfo)
    {
        Scr_Error("entity is not a turret");
        return;
    }
    G_RestoreDefaultDropPitch(ent);
}

static void __cdecl IW3Campaign_SetTurretTargetEntity(scr_entref_t entref)
{
    gentity_s *ent = GetEntity(entref);
    if (!ent->pTurretInfo)
    {
        Scr_Error(va("entity type '%s' is not a turret", SL_ConvertToString(ent->classname)));
        return;
    }
    gentity_s *target = Scr_GetEntity(0);
    T4TurretScriptState &state = s_t4TurretScriptState[ent->s.number];
    state.scriptTargetEntityNum = target->s.number;
    state.hasScriptTarget = target != &g_entities[ENTITYNUM_NONE];
    if (state.hasScriptTarget)
        ent->pTurretInfo->flags |= TURRET_HAS_TARGET;
}

static void IW3Campaign_TurretSetState(gentity_s *turret, int state)
{
    const int oldState = turret->pTurretInfo->state;
    if ((oldState != 0) != (state != 0))
    {
        Scr_Notify(turret, scr_const.turretstatechange, 0);
        if (Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname"))
            && Dvar_GetInt("developer") != 0 && s_iw3CampaignTurretTraceCount < 64)
        {
            ++s_iw3CampaignTurretTraceCount;
            const T4TurretScriptState &runtime = s_t4TurretScriptState[turret->s.number];
            Com_Printf(CON_CHANNEL_SERVER,
                "Campaign autonomous turret state: entity=%u target=%d firing=%u flags=0x%08x team=%d weapon=%u time=%d.\n",
                turret->s.number, runtime.hasTarget ? runtime.targetEntityNum : ENTITYNUM_NONE,
                state != 0 ? 1u : 0u, turret->pTurretInfo->flags, turret->team,
                turret->s.weapon, level.time);
        }
    }
    turret->pTurretInfo->state = state;
}

void __cdecl IW3Campaign_ResetTurretRuntimeState(gentity_s *turret)
{
    if (!turret || turret->s.number < 0 || turret->s.number >= MAX_GENTITIES)
        return;

    T4TurretScriptState &state = s_t4TurretScriptState[turret->s.number];
    state = {};
    state.targetEntityNum = ENTITYNUM_NONE;
    state.scriptTargetEntityNum = ENTITYNUM_NONE;
    state.previousSentientIndex = -1;
}

static bool IW3Campaign_TurretTargetPosition(gentity_s *target, float *position)
{
    if (!target || target == &g_entities[ENTITYNUM_NONE] || !target->r.inuse)
        return false;
    if (target->sentient)
    {
        if (target->sentient->bIgnoreMe || target->health <= 0)
            return false;
        Sentient_GetEyePosition(target->sentient, position);
    }
    else
    {
        for (int axis = 0; axis < 3; ++axis)
            position[axis] = target->r.currentOrigin[axis]
                + (target->r.mins[axis] + target->r.maxs[axis]) * 0.5f;
    }
    return true;
}

static bool IW3Campaign_TurretCanSee(gentity_s *turret, gentity_s *target, const float *muzzle,
    float *targetPosition, float maxRangeSquared, float *distanceSquared)
{
    if (!IW3Campaign_TurretTargetPosition(target, targetPosition))
        return false;

    float offset[3];
    Vec3Sub(target->r.currentOrigin, turret->r.currentOrigin, offset);
    const float distSq = Vec3LengthSq(offset);
    if (distSq >= maxRangeSquared)
        return false;

    // Match the SP target eligibility check before ranking visible enemies.
    const auto *info = turret->pTurretInfo;
    float toTarget[3], angles[3];
    Vec3Sub(targetPosition, muzzle, toTarget);
    vectosignedangles(toTarget, angles);
    for (int axis = 0; axis < 2; ++axis)
    {
        const float angle = AngleDelta(angles[axis], turret->r.currentAngles[axis]);
        if (angle < info->arcmin[axis] || angle > info->arcmax[axis])
            return false;
    }

    int hitEntity = 0;
    SV_SightTrace(&hitEntity, muzzle, vec3_origin, vec3_origin, targetPosition,
        turret->s.number, target->s.number, 8394755);
    if (hitEntity)
        return false;

    if (distanceSquared)
        *distanceSquared = distSq;
    return true;
}

void __cdecl IW3Campaign_TurretThink(gentity_s *turret)
{
    if (!turret || !turret->pTurretInfo || turret->s.weapon == 0)
        return;

    turretInfo_s *info = turret->pTurretInfo;
    WeaponDef *weapon = BG_GetWeaponDef(turret->s.weapon);
    if (!weapon)
    {
        IW3Campaign_ClearTurretTargetEntity(turret);
        return;
    }

    float muzzle[3];
    if (!G_DObjGetWorldTagPos(turret, scr_const.tag_flash, muzzle))
    {
        IW3Campaign_ClearTurretTargetEntity(turret);
        turret_ReturnToDefaultPos(turret, 0);
        return;
    }

    const float maxRangeSquared = weapon->maxRange > 0.0f
        ? weapon->maxRange * weapon->maxRange
        : (std::numeric_limits<float>::max)();
    const T4TurretScriptState &state = s_t4TurretScriptState[turret->s.number];
    gentity_s *target = nullptr;
    float targetPosition[3];
    float targetDistanceSquared = maxRangeSquared;
    uint32_t checkedEnemySentients = 0;
    uint32_t visibleEnemySentients = 0;

    if (state.hasScriptTarget && state.scriptTargetEntityNum >= 0
        && state.scriptTargetEntityNum < ENTITYNUM_NONE)
    {
        gentity_s *scriptTarget = &g_entities[state.scriptTargetEntityNum];
        if (IW3Campaign_TurretCanSee(turret, scriptTarget, muzzle, targetPosition,
            maxRangeSquared, &targetDistanceSquared))
            target = scriptTarget;
    }

    const bool hasValidTeam = turret->team == TEAM_ALLIES || turret->team == TEAM_AXIS;
    if (!target && hasValidTeam && state.hasTarget && state.targetEntityNum >= 0
        && state.targetEntityNum < ENTITYNUM_NONE && level.time <= state.targetTime + 4000)
    {
        gentity_s *previousTarget = &g_entities[state.targetEntityNum];
        float previousPosition[3];
        if (previousTarget->sentient && previousTarget->sentient->eTeam == Sentient_EnemyTeam(turret->team)
            && IW3Campaign_TurretCanSee(turret, previousTarget, muzzle, previousPosition,
                maxRangeSquared, &targetDistanceSquared))
        {
            target = previousTarget;
            Vec3Copy(previousPosition, targetPosition);
        }
    }

    if (!target && hasValidTeam)
    {
        const team_t enemyTeam = Sentient_EnemyTeam(turret->team);
        float bestDistanceSquared = maxRangeSquared;
        for (sentient_s *sentient = Sentient_FirstSentient(1 << enemyTeam);
            sentient; sentient = Sentient_NextSentient(sentient, 1 << enemyTeam))
        {
            ++checkedEnemySentients;
            gentity_s *candidate = sentient->ent;
            float candidatePosition[3];
            float candidateDistanceSquared = maxRangeSquared;
            if (!candidate || !IW3Campaign_TurretCanSee(turret, candidate, muzzle,
                candidatePosition, maxRangeSquared, &candidateDistanceSquared))
                continue;
            ++visibleEnemySentients;
            if (candidateDistanceSquared < bestDistanceSquared)
            {
                target = candidate;
                bestDistanceSquared = candidateDistanceSquared;
                Vec3Copy(candidatePosition, targetPosition);
            }
        }
        targetDistanceSquared = bestDistanceSquared;
    }

    T4TurretScriptState &runtime = s_t4TurretScriptState[turret->s.number];
    if (!target)
    {
        if (Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname"))
            && Dvar_GetInt("developer") != 0 && s_iw3CampaignTurretIdleTraceCount < 32
            && (runtime.lastIdleDiagnosticTime == 0 || level.time - runtime.lastIdleDiagnosticTime >= 2000))
        {
            ++s_iw3CampaignTurretIdleTraceCount;
            runtime.lastIdleDiagnosticTime = level.time;
            Com_Printf(CON_CHANNEL_SERVER,
                "Campaign autonomous turret idle: entity=%u team=%d teamValid=%u flags=0x%08x weapon=%u enemySentients=%u visibleCandidates=%u range=%.1f origin=[%.1f %.1f %.1f] muzzle=[%.1f %.1f %.1f].\n",
                turret->s.number, turret->team, hasValidTeam ? 1u : 0u, info->flags,
                turret->s.weapon, checkedEnemySentients, visibleEnemySentients,
                weapon->maxRange, turret->r.currentOrigin[0], turret->r.currentOrigin[1],
                turret->r.currentOrigin[2], muzzle[0], muzzle[1], muzzle[2]);
        }
        runtime.hasTarget = false;
        runtime.targetEntityNum = ENTITYNUM_NONE;
        info->flags &= ~(TURRET_HAS_MISS_TARGET | TURRET_HAS_TARGET);
        IW3Campaign_TurretSetState(turret, 0);
        turret_ReturnToDefaultPos(turret, 0);
        G_DObjUpdate(turret);
        return;
    }

    const bool targetChanged = !runtime.hasTarget || runtime.targetEntityNum != target->s.number;
    if (targetChanged)
    {
        runtime.targetEntityNum = target->s.number;
        runtime.hasTarget = true;
        runtime.targetTime = level.time;
        info->flags |= TURRET_HAS_TARGET;
        IW3Campaign_TurretSetState(turret, 0);
        if (Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname"))
            && Dvar_GetInt("developer") != 0 && s_iw3CampaignTurretTraceCount < 64)
        {
            ++s_iw3CampaignTurretTraceCount;
            Com_Printf(CON_CHANNEL_SERVER,
                "Campaign autonomous turret target: entity=%u target=%u targetClass='%s' targetTeam=%d range=%.1f team=%d weapon=%u muzzle=[%.1f %.1f %.1f].\n",
                turret->s.number, target->s.number,
                target->classname ? SL_ConvertToString(target->classname) : "<none>",
                target->sentient ? target->sentient->eTeam : TEAM_FREE,
                sqrtf(targetDistanceSquared), turret->team, turret->s.weapon,
                muzzle[0], muzzle[1], muzzle[2]);
        }
    }

    float direction[3];
    Vec3Sub(targetPosition, muzzle, direction);
    float worldAngles[3];
    vectosignedangles(direction, worldAngles);
    float desiredAngles[2] = {
        AngleDelta(worldAngles[0], turret->r.currentAngles[0]),
        AngleDelta(worldAngles[1], turret->r.currentAngles[1])
    };
    const bool insideArc = desiredAngles[0] >= info->arcmin[0]
        && desiredAngles[0] <= info->arcmax[0]
        && desiredAngles[1] >= info->arcmin[1]
        && desiredAngles[1] <= info->arcmax[1];
    if (Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname"))
        && Dvar_GetInt("developer") != 0 && s_iw3CampaignTurretAimTraceCount < 16)
    {
        ++s_iw3CampaignTurretAimTraceCount;
        Com_Printf(CON_CHANNEL_SERVER,
            "Campaign autonomous turret aim: entity=%u target=%u insideArc=%u desired=[%.2f %.2f] arc=[%.2f %.2f]/[%.2f %.2f] base=[%.2f %.2f %.2f] gun=[%.2f %.2f %.2f] targetPos=[%.1f %.1f %.1f].\n",
            turret->s.number, target->s.number, insideArc ? 1u : 0u,
            desiredAngles[0], desiredAngles[1], info->arcmin[0], info->arcmax[0],
            info->arcmin[1], info->arcmax[1], turret->r.currentAngles[0],
            turret->r.currentAngles[1], turret->r.currentAngles[2],
            turret->s.lerp.u.turret.gunAngles[0], turret->s.lerp.u.turret.gunAngles[1],
            turret->s.lerp.u.turret.gunAngles[2], targetPosition[0], targetPosition[1],
            targetPosition[2]);
    }
    bool aligned = false;
    if (insideArc)
    {
        aligned = turret_UpdateTargetAngles(turret, desiredAngles, 0) != 0;
        G_DObjUpdate(turret);
    }
    else
    {
        runtime.hasTarget = false;
        runtime.targetEntityNum = ENTITYNUM_NONE;
        info->flags &= ~(TURRET_HAS_MISS_TARGET | TURRET_HAS_TARGET);
    }

    if (!insideArc)
    {
        IW3Campaign_TurretSetState(turret, 0);
        turret_ReturnToDefaultPos(turret, 0);
        G_DObjUpdate(turret);
        return;
    }

    const int pitchMs = runtime.convergenceOverride[0] ? runtime.convergenceTime[0]
        : static_cast<int>((std::max)(0.0f, weapon->pitchConvergenceTime) * 1000.0f + 0.5f);
    const int yawMs = runtime.convergenceOverride[1] ? runtime.convergenceTime[1]
        : static_cast<int>((std::max)(0.0f, weapon->yawConvergenceTime) * 1000.0f + 0.5f);
    const int convergenceMs = (std::max)(pitchMs, yawMs);
    const bool convergenceComplete = level.time - runtime.targetTime >= convergenceMs;
    const bool firing = aligned && convergenceComplete;
    IW3Campaign_TurretSetState(turret, firing ? 1 : 0);
}

void __cdecl IW3Campaign_ClearTurretTargetEntity(gentity_s *ent)
{
    if (!ent || !ent->pTurretInfo)
        return;

    IW3Campaign_TurretSetState(ent, 0);
    T4TurretScriptState &state = s_t4TurretScriptState[ent->s.number];
    state.hasTarget = false;
    state.targetEntityNum = ENTITYNUM_NONE;
    state.hasScriptTarget = false;
    state.scriptTargetEntityNum = ENTITYNUM_NONE;
    state.targetTime = 0;
    // SP turret_ClearTargetEnt resets the aim/state flags; persistent
    // startfiring/stopfiring mode is a separate flag and survives this call.
    ent->pTurretInfo->flags &= ~(TURRET_HAS_MISS_TARGET | TURRET_HAS_TARGET);
}

void __cdecl turret_ClearTargetEnt(gentity_s *ent)
{
    IW3Campaign_ClearTurretTargetEntity(ent);
}

void __cdecl G_DeactivateTurret(gentity_s *ent)
{
    if (!ent)
        return;
    if (ent->active == 1 && Scr_IsSystemActive())
        Scr_Notify(ent, scr_const.turret_deactivate, 0);
    ent->active = 0;
}

static void __cdecl IW3Campaign_ClearTurretTarget(scr_entref_t entref)
{
    gentity_s *ent = GetEntity(entref);
    if (!ent->pTurretInfo)
    {
        Scr_Error(va("entity type '%s' is not a turret", SL_ConvertToString(ent->classname)));
        return;
    }
    IW3Campaign_ClearTurretTargetEntity(ent);
}

static void __cdecl IW3Campaign_GetTurretTarget(scr_entref_t entref)
{
    gentity_s *ent = GetEntity(entref);
    if (!ent->pTurretInfo)
    {
        Scr_Error(va("entity type '%s' is not a turret", SL_ConvertToString(ent->classname)));
        return;
    }
    const T4TurretScriptState &state = s_t4TurretScriptState[ent->s.number];
    if (state.hasScriptTarget && state.scriptTargetEntityNum >= 0
        && state.scriptTargetEntityNum < ENTITYNUM_NONE)
        Scr_AddEntity(&g_entities[state.scriptTargetEntityNum]);
    else if (state.hasTarget && state.targetEntityNum >= 0 && state.targetEntityNum < ENTITYNUM_NONE)
        Scr_AddEntity(&g_entities[state.targetEntityNum]);
}

static void __cdecl IW3Campaign_IsFiringTurret(scr_entref_t entref)
{
    gentity_s *ent = GetEntity(entref);
    if (!ent->pTurretInfo)
    {
        Scr_Error(va("entity type '%s' is not a turret", SL_ConvertToString(ent->classname)));
        return;
    }
    Scr_AddBool(ent->pTurretInfo->state != 0);
}
#endif

static void __cdecl IW3Campaign_StopSounds(scr_entref_t entref)
{
    if (Scr_GetNumParam() != 0)
    {
        Scr_Error("illegal call to stopsounds()\n");
        return;
    }

    gentity_s *ent = GetEntity(entref);
    // Match CoD4 SP's sound-stop event so the authoritative MP server
    // replicates it to every client through the ordinary entity snapshot path.
    ent->r.svFlags &= ~1u;
    G_AddEvent(ent, EV_STOPSOUNDS, 0);
}

static void __cdecl IW4Campaign_StopSoundChannel(scr_entref_t entref)
{
    if (Scr_GetNumParam() < 1)
    {
        Scr_Error("stopsoundchannel requires a sound channel name");
        return;
    }

    const char *channelName = Scr_GetString(0);
    const int channel = SND_GetEntChannelFromName(channelName);
    if (channel < 0)
    {
        Scr_ParamError(0, va("unknown sound channel '%s'", channelName));
        return;
    }

    // IW4 carries the entity-channel index as eventParm + 1. Zero remains the
    // existing CoD4 EV_STOPSOUNDS meaning: stop every sound on the entity.
    G_AddEvent(GetEntity(entref), EV_STOPSOUNDS, static_cast<uint32_t>(channel + 1));
}

static gentity_s *IW3Campaign_SetupLightEntity(scr_entref_t entref)
{
    gentity_s *ent = GetEntity(entref);
    if (!ent)
    {
        Scr_ObjectError("not an entity");
        return nullptr;
    }
    if (ent->s.eType != ET_PRIMARY_LIGHT)
    {
        Scr_Error(va("Function can only be called on a 'light' entity; actual classname is '%s'\n",
            SL_ConvertToString(ent->classname)));
        return nullptr;
    }
    return ent;
}

static void __cdecl IW3Campaign_GetLightIntensity(scr_entref_t entref)
{
    if (gentity_s *ent = IW3Campaign_SetupLightEntity(entref))
        Scr_AddFloat(ent->s.lerp.u.turret.gunAngles[1]);
}

static void __cdecl IW3Campaign_SetLightIntensity(scr_entref_t entref)
{
    gentity_s *ent = IW3Campaign_SetupLightEntity(entref);
    if (!ent)
        return;
    const float intensity = Scr_GetFloat(0);
    if (intensity < -0.001f)
    {
        Scr_ParamError(0, "intensity must be >= 0");
        return;
    }
    const float clampedIntensity = intensity < 0.0f ? 0.0f : intensity;
    uint32_t intensityBits;
    static_assert(sizeof(intensityBits) == sizeof(clampedIntensity));
    memcpy(&intensityBits, &clampedIntensity, sizeof(intensityBits));
    ent->s.lerp.u.loopFx.period = intensityBits;
}

static void __cdecl IW3Campaign_GetLightColor(scr_entref_t entref)
{
    gentity_s *ent = IW3Campaign_SetupLightEntity(entref);
    if (!ent)
        return;
    float unpackedColor[4];
    Byte4UnpackRgba(reinterpret_cast<const uint8_t *>(&ent->s.lerp.u), unpackedColor);
    Scr_AddVector(unpackedColor);
}

static void __cdecl IW3Campaign_SetLightColor(scr_entref_t entref)
{
    gentity_s *ent = IW3Campaign_SetupLightEntity(entref);
    if (!ent)
        return;
    float color[3];
    Scr_GetVector(0, color);
    const auto toByte = [](float component) -> uint8_t {
        const int value = static_cast<int>(component * 255.0f + 0.5f);
        return static_cast<uint8_t>(std::clamp(value, 0, 255));
    };
    ent->s.lerp.u.primaryLight.colorAndExp[0] = toByte(color[0]);
    ent->s.lerp.u.primaryLight.colorAndExp[1] = toByte(color[1]);
    ent->s.lerp.u.primaryLight.colorAndExp[2] = toByte(color[2]);
}

static void __cdecl IW4Campaign_GetLightIntensity(scr_entref_t entref)
{
    IW3Campaign_GetLightIntensity(entref);
}

static void __cdecl IW4Campaign_SetLightIntensity(scr_entref_t entref)
{
    IW3Campaign_SetLightIntensity(entref);
}

enum LightMethodProfile : uint8_t
{
    LIGHT_METHOD_PROFILE_NONE = 0,
    LIGHT_METHOD_PROFILE_T4_COOP = 1 << 0,
    LIGHT_METHOD_PROFILE_IW3_CAMPAIGN = 1 << 1,
    LIGHT_METHOD_PROFILE_IW4_CAMPAIGN = 1 << 2,
};

struct LightMethodRegistration
{
    const char *name;
    void (*method)(scr_entref_t);
    uint8_t profiles;
    bool caseInsensitive;
};

static const LightMethodRegistration s_lightMethodRegistry[] = {
    { "getlightintensity", T4Coop_GetLightIntensity, LIGHT_METHOD_PROFILE_T4_COOP, false },
    { "setlightintensity", T4Coop_SetLightIntensity, LIGHT_METHOD_PROFILE_T4_COOP, false },
    { "getlightcolor", IW3Campaign_GetLightColor, LIGHT_METHOD_PROFILE_T4_COOP, false },
    { "setlightcolor", IW3Campaign_SetLightColor, LIGHT_METHOD_PROFILE_T4_COOP, false },
    { "getlightintensity", IW3Campaign_GetLightIntensity, LIGHT_METHOD_PROFILE_IW3_CAMPAIGN, false },
    { "setlightintensity", IW3Campaign_SetLightIntensity, LIGHT_METHOD_PROFILE_IW3_CAMPAIGN, false },
    { "getlightcolor", IW3Campaign_GetLightColor, LIGHT_METHOD_PROFILE_IW3_CAMPAIGN, false },
    { "setlightcolor", IW3Campaign_SetLightColor, LIGHT_METHOD_PROFILE_IW3_CAMPAIGN, false },
    { "getlightintensity", IW4Campaign_GetLightIntensity, LIGHT_METHOD_PROFILE_IW4_CAMPAIGN, true },
    { "setlightintensity", IW4Campaign_SetLightIntensity, LIGHT_METHOD_PROFILE_IW4_CAMPAIGN, true },
    { "getlightcolor", IW3Campaign_GetLightColor, LIGHT_METHOD_PROFILE_IW4_CAMPAIGN, true },
    { "setlightcolor", IW3Campaign_SetLightColor, LIGHT_METHOD_PROFILE_IW4_CAMPAIGN, true },
};

static void (*Light_GetMethod(const char *name))(scr_entref_t)
{
    const uint8_t activeProfile = DB_IsIW4CampaignSession()
        ? LIGHT_METHOD_PROFILE_IW4_CAMPAIGN
        : DB_IsT4CoopSession()
            ? LIGHT_METHOD_PROFILE_T4_COOP
            : Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname"))
                ? LIGHT_METHOD_PROFILE_IW3_CAMPAIGN
                : LIGHT_METHOD_PROFILE_NONE;
    if (activeProfile == LIGHT_METHOD_PROFILE_NONE)
        return nullptr;

    for (const LightMethodRegistration &entry : s_lightMethodRegistry)
    {
        if ((entry.profiles & activeProfile) == 0)
            continue;
        if (entry.caseInsensitive ? I_stricmp(name, entry.name) == 0 : strcmp(name, entry.name) == 0)
            return entry.method;
    }
    return nullptr;
}

static void IW4Campaign_EntityWillNeverChange(scr_entref_t entref)
{
    // MW2 SP registers this script method to a return-only handler. The
    // authored FX scripts use it as a marker when create-FX editing is off;
    // it has no gameplay-side mutation contract in this retail runtime.
    (void)entref;
}

static gentity_s *IW4Campaign_GetTurretEntity(scr_entref_t entref, const char *methodName)
{
    if (entref.classnum != CLASS_NUM_ENTITY || entref.entnum >= MAX_GENTITIES)
    {
        Scr_ObjectError(va("%s requires a turret entity", methodName));
        return nullptr;
    }

    gentity_s *turret = GetEntity(entref);
    if (!turret->r.inuse || turret->s.eType != ET_MG42 || !turret->pTurretInfo)
    {
        Scr_ObjectError(va("%s requires a live turret entity", methodName));
        return nullptr;
    }
    return turret;
}

static void IW4Campaign_StartBarrelSpin(scr_entref_t entref)
{
    if (Scr_GetNumParam() != 0)
    {
        Scr_Error("startBarrelSpin does not accept parameters");
        return;
    }
    if (gentity_s *turret = IW4Campaign_GetTurretEntity(entref, "startBarrelSpin"))
        G_TurretBarrelSpinSetManual(turret, true);
}

static void IW4Campaign_StopBarrelSpin(scr_entref_t entref)
{
    if (Scr_GetNumParam() != 0)
    {
        Scr_Error("stopBarrelSpin does not accept parameters");
        return;
    }
    if (gentity_s *turret = IW4Campaign_GetTurretEntity(entref, "stopBarrelSpin"))
        G_TurretBarrelSpinSetManual(turret, false);
}

static void IW4Campaign_GetBarrelSpinRate(scr_entref_t entref)
{
    if (Scr_GetNumParam() != 0)
    {
        Scr_Error("getBarrelSpinRate does not accept parameters");
        return;
    }
    if (gentity_s *turret = IW4Campaign_GetTurretEntity(entref, "getBarrelSpinRate"))
        Scr_AddFloat(G_TurretBarrelSpinGetRate(turret));
}

static void IW4Campaign_SetDefaultDropPitch(scr_entref_t entref)
{
    if (Scr_GetNumParam() != 1)
    {
        Scr_Error("SetDefaultDropPitch requires one pitch value");
        return;
    }

    if (gentity_s *turret = IW4Campaign_GetTurretEntity(entref, "SetDefaultDropPitch"))
        turret->pTurretInfo->dropPitch = Scr_GetFloat(0);
}

static void IW4Campaign_SetAutoRotationDelay(scr_entref_t entref)
{
    if (Scr_GetNumParam() != 1)
    {
        Scr_Error("SetAutoRotationDelay requires one delay in seconds");
        return;
    }

    gentity_s *turret = IW4Campaign_GetTurretEntity(entref, "SetAutoRotationDelay");
    if (!turret)
        return;

    const double delayMilliseconds = static_cast<double>(Scr_GetFloat(0)) * 1000.0;
    const double maxDelay = static_cast<double>((std::numeric_limits<int32_t>::max)() - level.time);
    if (!std::isfinite(delayMilliseconds) || delayMilliseconds < 0.0 || delayMilliseconds > maxDelay)
    {
        Scr_ParamError(0, "delay must be finite, nonnegative, and fit in the campaign clock");
        return;
    }
    turret->pTurretInfo->iw4AutoRotationDelayUntil = level.time + static_cast<int32_t>(delayMilliseconds);
}

static void IW4Campaign_VehicleCanTurretTargetPoint(scr_entref_t entref)
{
    const unsigned int count = Scr_GetNumParam();
    if (count < 1 || count > 2)
    {
        Scr_Error("Vehicle_CanTurretTargetPoint requires a target position and optional line-of-sight flag");
        return;
    }

    // IW4 registers this as a Vehicle method. The one-argument campaign
    // script form asks whether the point is an eligible target and does not
    // request a sight trace; optional argument 1 enables the actual trace.
    gentity_s *vehicle = GScr_GetVehicle(entref);
    if (!vehicle || !vehicle->r.inuse || !vehicle->scr_vehicle)
    {
        Scr_ObjectError("Vehicle_CanTurretTargetPoint requires a live script_vehicle");
        return;
    }

    float targetPosition[3];
    Scr_GetVector(0, targetPosition);
    if (count == 1 || Scr_GetInt(1) == 0)
    {
        Scr_AddBool(true);
        return;
    }

    float muzzlePosition[3];
    if (!G_DObjGetWorldTagPos(vehicle, scr_const.tag_flash, muzzlePosition))
    {
        Scr_AddBool(false);
        return;
    }

    trace_t trace{};
    G_TraceCapsule(&trace, muzzlePosition, vec3_origin, vec3_origin, targetPosition,
        vehicle->s.number, MASK_SHOT);
    Scr_AddBool(!trace.startsolid && !trace.allsolid && trace.fraction >= 1.0f);
}

static constexpr int IW4_TURRET_MODE_AUTO_AI = 1;
static constexpr int IW4_TURRET_MODE_MANUAL = 2;
static constexpr int IW4_TURRET_MODE_MANUAL_AI = 3;
static constexpr int IW4_TURRET_MODE_AUTO_NONAI = 4;
static constexpr int IW4_TURRET_MODE_SENTRY = 5;
static constexpr int IW4_TURRET_MODE_SENTRY_OFFLINE = 6;

static const char *IW4Campaign_TurretModeName(int mode)
{
    switch (mode)
    {
    case IW4_TURRET_MODE_AUTO_AI: return "auto_ai";
    case IW4_TURRET_MODE_MANUAL: return "manual";
    case IW4_TURRET_MODE_MANUAL_AI: return "manual_ai";
    case IW4_TURRET_MODE_AUTO_NONAI: return "auto_nonai";
    case IW4_TURRET_MODE_SENTRY: return "sentry";
    case IW4_TURRET_MODE_SENTRY_OFFLINE: return "sentry_offline";
    default: return nullptr;
    }
}

static void IW4Campaign_SetTurretMode(scr_entref_t entref)
{
    if (Scr_GetNumParam() != 1)
    {
        Scr_Error("SetMode requires one turret mode string");
        return;
    }
    gentity_s *turret = IW4Campaign_GetTurretEntity(entref, "SetMode");
    if (!turret)
        return;

    const char *name = Scr_GetString(0);
    int mode = 0;
    if (!I_stricmp(name, "auto_ai")) mode = IW4_TURRET_MODE_AUTO_AI;
    else if (!I_stricmp(name, "manual")) mode = IW4_TURRET_MODE_MANUAL;
    else if (!I_stricmp(name, "manual_ai")) mode = IW4_TURRET_MODE_MANUAL_AI;
    else if (!I_stricmp(name, "auto_nonai")) mode = IW4_TURRET_MODE_AUTO_NONAI;
    else if (!I_stricmp(name, "sentry")) mode = IW4_TURRET_MODE_SENTRY;
    else if (!I_stricmp(name, "sentry_offline")) mode = IW4_TURRET_MODE_SENTRY_OFFLINE;
    else
    {
        Scr_ParamError(0, "SetMode received an unknown turret mode");
        return;
    }

    switch (mode)
    {
    case IW4_TURRET_MODE_AUTO_AI:
        turret->pTurretInfo->flags |= TURRET_REQUIRES_AI | TURRET_AUTO;
        break;
    case IW4_TURRET_MODE_MANUAL:
        turret->pTurretInfo->flags &= ~(TURRET_REQUIRES_AI | TURRET_AUTO);
        break;
    case IW4_TURRET_MODE_MANUAL_AI:
        turret->pTurretInfo->flags = (turret->pTurretInfo->flags
            & ~(TURRET_REQUIRES_AI | TURRET_AUTO)) | TURRET_REQUIRES_AI;
        break;
    case IW4_TURRET_MODE_AUTO_NONAI:
        turret->pTurretInfo->flags = (turret->pTurretInfo->flags
            & ~(TURRET_REQUIRES_AI | TURRET_AUTO)) | TURRET_AUTO;
        break;
    case IW4_TURRET_MODE_SENTRY:
    case IW4_TURRET_MODE_SENTRY_OFFLINE:
        // These IW4 script modes are retained explicitly; the shared MP
        // turret's AI/auto control flags remain under the current controller.
        break;
    }
#if defined(KISAK_UNIFIED_RUNTIME)
    turret->pTurretInfo->iw4CampaignMode = mode;
#endif
}

static void IW4Campaign_GetTurretMode(scr_entref_t entref)
{
    if (Scr_GetNumParam() != 0)
    {
        Scr_Error("GetMode does not accept parameters");
        return;
    }
    gentity_s *turret = IW4Campaign_GetTurretEntity(entref, "GetMode");
    if (!turret)
        return;

    const char *name = nullptr;
#if defined(KISAK_UNIFIED_RUNTIME)
    name = IW4Campaign_TurretModeName(turret->pTurretInfo->iw4CampaignMode);
#endif
    if (!name)
    {
        const uint32_t flags = turret->pTurretInfo->flags;
        const bool automatic = (flags & TURRET_AUTO) != 0;
        const bool requiresAi = (flags & TURRET_REQUIRES_AI) != 0;
        name = automatic ? (requiresAi ? "auto_ai" : "auto_nonai")
            : (requiresAi ? "manual_ai" : "manual");
    }
    Scr_AddString(name);
}

#if defined(KISAK_UNIFIED_RUNTIME)
static void IW4Campaign_SetTurretCanAIDetach(scr_entref_t entref)
{
    if (Scr_GetNumParam() != 1)
    {
        Scr_Error("SetTurretCanAIDetach requires one boolean");
        return;
    }

    gentity_s *turret = IW4Campaign_GetTurretEntity(entref, "SetTurretCanAIDetach");
    if (!turret)
        return;

    turret->pTurretInfo->iw4CanAIDetach = Scr_GetInt(0) != 0;
}

static void IW4Campaign_SetSentryOwner(scr_entref_t entref)
{
    if (Scr_GetNumParam() != 1)
    {
        Scr_Error("SetSentryOwner requires one entity or undefined");
        return;
    }

    gentity_s *turret = IW4Campaign_GetTurretEntity(entref, "SetSentryOwner");
    if (!turret)
        return;

    const int mode = turret->pTurretInfo->iw4CampaignMode;
    if (mode != IW4_TURRET_MODE_SENTRY && mode != IW4_TURRET_MODE_SENTRY_OFFLINE)
    {
        Scr_Error("SetSentryOwner requires a sentry turret");
        return;
    }

    gentity_s *owner = Scr_GetType(0) == VAR_UNDEFINED ? nullptr : Scr_GetEntity(0);
    turret->pTurretInfo->iw4SentryOwnerEntityNum = owner ? owner->s.number : ENTITYNUM_NONE;
    turret->pTurretInfo->iw4SentryOwnerUseCount = owner ? owner->useCount : 0;
}

static void IW4Campaign_SetTurretTargetEntity(scr_entref_t entref)
{
    const int parameterCount = Scr_GetNumParam();
    if (parameterCount < 1 || parameterCount > 2)
    {
        Scr_Error("SetTargetEntity requires a target entity and optional offset");
        return;
    }

    gentity_s *turret = IW4Campaign_GetTurretEntity(entref, "SetTargetEntity");
    if (!turret)
        return;

    gentity_s *target = Scr_GetEntity(0);
    if (target == &g_entities[ENTITYNUM_NONE])
    {
        turret->pTurretInfo->iw4ScriptTargetEntityNum = ENTITYNUM_NONE;
        turret->pTurretInfo->iw4ScriptTargetUseCount = 0;
        Vec3Clear(turret->pTurretInfo->iw4ScriptTargetOffset);
        return;
    }

    float offset[3]{};
    if (parameterCount > 1 && Scr_GetType(1) != VAR_UNDEFINED)
        Scr_GetVector(1, offset);

    turret->pTurretInfo->iw4ScriptTargetEntityNum = target->s.number;
    turret->pTurretInfo->iw4ScriptTargetUseCount = target->useCount;
    Vec3Copy(offset, turret->pTurretInfo->iw4ScriptTargetOffset);
    turret->pTurretInfo->flags |= TURRET_HAS_TARGET;
}

static void IW4Campaign_ClearTargetEntity(scr_entref_t entref)
{
    gentity_s *turret = IW4Campaign_GetTurretEntity(entref, "ClearTargetEntity");
    if (!turret)
        return;

    turret->pTurretInfo->iw4ScriptTargetEntityNum = ENTITYNUM_NONE;
    turret->pTurretInfo->iw4ScriptTargetUseCount = 0;
    Vec3Clear(turret->pTurretInfo->iw4ScriptTargetOffset);
    turret->pTurretInfo->flags &= ~TURRET_HAS_TARGET;
}

static void IW4Campaign_GetTurretTarget(scr_entref_t entref)
{
    gentity_s *turret = IW4Campaign_GetTurretEntity(entref, "GetTurretTarget");
    if (!turret)
        return;

    const int entityNum = turret->pTurretInfo->iw4ScriptTargetEntityNum;
    if (entityNum < 0 || entityNum >= ENTITYNUM_NONE)
        return;

    gentity_s *target = &g_entities[entityNum];
    if (target->r.inuse && target->useCount == turret->pTurretInfo->iw4ScriptTargetUseCount)
        Scr_AddEntity(target);
}
#endif

static void IW4Campaign_SetLessFrequentLighting(scr_entref_t entref, bool enabled)
{
    if (Scr_GetNumParam() != 0)
    {
        Scr_Error("StartUsingLessFrequentLighting and StopUsingLessFrequentLighting take no parameters");
        return;
    }

    gentity_s *entity = GetEntity(entref);
    if (!entity->r.inuse || entity->s.eType != ET_SCRIPTMOVER)
    {
        Scr_ObjectError("less-frequent lighting requires a live script mover");
        return;
    }

    // IW4's SP_LESS_FREQUENT_LIGHTING is the script-mover eFlags bit 0x200.
    // The client consumes this networked state to reduce mover lighting work.
    constexpr uint32_t IW4_SP_LESS_FREQUENT_LIGHTING = 0x200u;
    if (enabled)
        entity->s.lerp.eFlags |= IW4_SP_LESS_FREQUENT_LIGHTING;
    else
        entity->s.lerp.eFlags &= ~IW4_SP_LESS_FREQUENT_LIGHTING;
}

static void IW4Campaign_StartUsingLessFrequentLighting(scr_entref_t entref)
{
    IW4Campaign_SetLessFrequentLighting(entref, true);
}

static void IW4Campaign_StopUsingLessFrequentLighting(scr_entref_t entref)
{
    IW4Campaign_SetLessFrequentLighting(entref, false);
}

static void IW4Campaign_SetHeroOnlyLighting(scr_entref_t entref, bool enabled)
{
    if (Scr_GetNumParam() != 0)
    {
        Scr_Error("StartUsingHeroOnlyLighting and StopUsingHeroOnlyLighting take no parameters");
        return;
    }

    gentity_s *entity = GetEntity(entref);
    if (!entity->r.inuse)
    {
        Scr_ObjectError("hero-only lighting requires a live entity");
        return;
    }

    // IW4's script mover contract stores hero-only lighting in the replicated
    // entity eFlags bit 0x100, adjacent to its less-frequent-lighting bit.
    constexpr uint32_t IW4_SP_HERO_ONLY_LIGHTING = 0x100u;
    if (enabled)
        entity->s.lerp.eFlags |= IW4_SP_HERO_ONLY_LIGHTING;
    else
        entity->s.lerp.eFlags &= ~IW4_SP_HERO_ONLY_LIGHTING;
}

static void IW4Campaign_StartUsingHeroOnlyLighting(scr_entref_t entref)
{
    IW4Campaign_SetHeroOnlyLighting(entref, true);
}

static void IW4Campaign_StopUsingHeroOnlyLighting(scr_entref_t entref)
{
    IW4Campaign_SetHeroOnlyLighting(entref, false);
}

static void IW4Campaign_MissileClearTarget(scr_entref_t entref)
{
    if (Scr_GetNumParam() != 0)
    {
        Scr_Error("Missile_ClearTarget does not take parameters");
        return;
    }

    gentity_s *missile = GetEntity(entref);
    if (!missile->r.inuse || missile->classname != scr_const.rocket)
    {
        Scr_ObjectError("Missile_ClearTarget requires a live rocket");
        return;
    }

    // GScr_MissileSetTarget stores the live target through EntHandle and the
    // optional aim offset in missile.targetOffset. Clear both pieces so no
    // stale entity reference or residual aim point survives target removal.
    missile->missileTargetEnt.setEnt(nullptr);
    Vec3Clear(missile->missile.targetOffset);
}

static void IW4Campaign_SetCanRadiusDamage(scr_entref_t entref)
{
    if (Scr_GetNumParam() != 1)
    {
        Scr_ParamError(0, "SetCanRadiusDamage requires one boolean argument");
        return;
    }

    gentity_s *entity = GetEntity(entref);
    if (!entity->r.inuse)
    {
        Scr_ObjectError("SetCanRadiusDamage requires a live entity");
        return;
    }

    if (Scr_GetInt(0))
        entity->flags &= ~FL_NO_RADIUS_DAMAGE;
    else
        entity->flags |= FL_NO_RADIUS_DAMAGE;
}

static bool IW4Campaign_FreeExpendableSentient()
{
    for (int sentientIndex = 0; sentientIndex < MAX_SENTIENTS; ++sentientIndex)
    {
        sentient_s *sentient = &level.sentients[sentientIndex];
        gentity_s *ent = sentient->ent;
        if (!sentient->inuse || !ent || ent->client || ent->actor
            || ent->s.number < 0 || ent->s.number >= MAX_GENTITIES
            || &g_entities[ent->s.number] != ent || !ent->r.inuse || ent->sentient != sentient)
            continue;

        const auto expendable = s_iw4CampaignExpendableSentients.find(ent->s.number);
        if (expendable == s_iw4CampaignExpendableSentients.end()
            || expendable->second != static_cast<uint32_t>(ent->useCount))
            continue;

        Sentient_Dissociate(sentient);
        Sentient_Free(sentient);
        s_iw4CampaignExpendableSentients.erase(expendable);
        return true;
    }
    return false;
}

static void IW4Campaign_MakeEntitySentient(scr_entref_t entref)
{
    gentity_s *ent = GetEntity(entref);
    if (!ent->r.inuse)
    {
        Scr_ObjectError("MakeEntitySentient requires a live entity");
        return;
    }
    if (ent->client || ent->actor)
    {
        Scr_ObjectError("Do not use MakeEntitySentient on players or actors");
        return;
    }
    if (Scr_GetNumParam() < 1)
    {
        Scr_Error("MakeEntitySentient requires a team name");
        return;
    }

    const char *teamName = Scr_GetString(0);
    team_t team = TEAM_FREE;
    if (!I_stricmp(teamName, "axis"))
        team = TEAM_AXIS;
    else if (!I_stricmp(teamName, "allies"))
        team = TEAM_ALLIES;
    else if (!I_stricmp(teamName, "free") || !I_stricmp(teamName, "neutral"))
        team = TEAM_FREE;
    else if (!I_stricmp(teamName, "spectator"))
        team = TEAM_SPECTATOR;
    else
    {
        Scr_ParamError(0, va("unknown team '%s', expected axis, allies, or neutral", teamName));
        return;
    }

    const bool expendable = Scr_GetNumParam() > 1 && Scr_GetInt(1) != 0;
    if (ent->sentient)
    {
        if (ent->sentient->ent != ent || !ent->sentient->inuse)
        {
            Scr_ObjectError("entity has an invalid sentient record");
            return;
        }
        if (expendable)
            s_iw4CampaignExpendableSentients[ent->s.number] = static_cast<uint32_t>(ent->useCount);
        else
            s_iw4CampaignExpendableSentients.erase(ent->s.number);
        Scr_AddInt(1);
        return;
    }

    sentient_s *sentient = Sentient_Alloc();
    if (!sentient && IW4Campaign_FreeExpendableSentient())
        sentient = Sentient_Alloc();
    if (!sentient)
    {
        Scr_Error("no sentient slots available for MakeEntitySentient");
        return;
    }

    sentient->ent = ent;
    Sentient_SetTeam(sentient, team);
    sentient->maxVisibleDist = 8192.0f;
    sentient->attackerAccuracy = 1.0f;
    Vec3Copy(ent->r.currentOrigin, sentient->oldOrigin);
    ent->sentient = sentient;
    if (expendable)
        s_iw4CampaignExpendableSentients[ent->s.number] = static_cast<uint32_t>(ent->useCount);
    else
        s_iw4CampaignExpendableSentients.erase(ent->s.number);
    Scr_AddInt(1);
}

static void IW4Campaign_FreeEntitySentient(scr_entref_t entref)
{
    gentity_s *ent = GetEntity(entref);
    if (!ent->r.inuse)
    {
        Scr_ObjectError("FreeEntitySentient requires a live entity");
        return;
    }
    if (ent->client || ent->actor)
    {
        Scr_ObjectError("Do not use FreeEntitySentient on players or actors");
        return;
    }

    sentient_s *sentient = ent->sentient;
    if (!sentient)
    {
        s_iw4CampaignExpendableSentients.erase(ent->s.number);
        return;
    }
    if (!sentient->inuse || sentient->ent != ent)
    {
        Scr_ObjectError("entity has an invalid sentient record");
        return;
    }

    // Match the SP/IW4 lifecycle: remove the entity from sentient targeting
    // and handle lists before returning its record to the shared pool.
    Sentient_Dissociate(sentient);
    Sentient_Free(sentient);
    s_iw4CampaignExpendableSentients.erase(ent->s.number);
}

static void IW4Campaign_DontInterpolate(scr_entref_t entref)
{
    // The CoD4 SP and IW4 vehicle handlers both use the teleport bit to make
    // the next entity-state update snap instead of interpolate. Preserve the
    // native toggle semantics, including the player-state storage location.
    gentity_s *ent = GetEntity(entref);
    if (ent->client)
        ent->client->ps.eFlags ^= 2u;
    else
        ent->s.lerp.eFlags ^= 2u;
}

static void IW4Campaign_HidePartAllInstances(scr_entref_t entref)
{
    gentity_s *ent = GetEntity(entref);
    DObj_s *obj = Com_GetServerDObj(ent->s.number);
    if (!obj)
    {
        Scr_Error("entity has no model");
        return;
    }

    const uint32_t tagName = Scr_GetConstLowercaseString(0);
    const bool filterByModel = Scr_GetNumParam() > 1;
    const char *modelName = filterByModel ? Scr_GetString(1) : nullptr;
    uint32_t partBits[DOBJ_MAX_PART_BITS];
    DObjGetHidePartBitsWide(obj, partBits);

    bool foundPart = false;
    uint32_t baseBoneIndex = 0;
    for (int modelIndex = 0; modelIndex < DObjGetNumModels(obj); ++modelIndex)
    {
        XModel *model = DObjGetModel(obj, modelIndex);
        if (!filterByModel || !I_stricmp(modelName, model->name))
        {
            uint8_t boneIndex = 0xFF;
            if (XModelGetBoneIndex(model, tagName, baseBoneIndex, &boneIndex))
            {
                if (boneIndex >= DOBJ_MAX_PARTS)
                {
                    Scr_Error("entity model bone index exceeds IW4 DObj part-bit capacity");
                    return;
                }
                partBits[boneIndex >> 5] |= 0x80000000u >> (boneIndex & 0x1F);
                foundPart = true;
            }
        }
        baseBoneIndex += model->numBones;
    }

    if (!foundPart)
    {
        if (filterByModel)
            Scr_Error(va("cannot find part '%s' in entity model '%s'", SL_ConvertToString(tagName), modelName));
        else
            Scr_Error(va("cannot find part '%s' in entity model", SL_ConvertToString(tagName)));
        return;
    }

    DObjSetHidePartBitsWide(obj, partBits);
    G_EntityStateSetPartBits(ent, partBits);
}

static void IW4Campaign_EntityLinkToBlendToTag(scr_entref_t entref)
{
    if (entref.classnum)
    {
        Scr_ObjectError("not an entity");
        return;
    }
    if (entref.entnum >= ENTITYNUM_WORLD)
    {
        Scr_ObjectError("entity number is out of range");
        return;
    }

    gentity_s *ent = &g_entities[entref.entnum];
    if (!ent->r.inuse)
    {
        Scr_ObjectError("LinkToBlendToTag requires a live entity");
        return;
    }
    if (ent->client)
    {
        Scr_ObjectError("LinkToBlendToTag requires a non-player entity");
        return;
    }

    const int parameterCount = Scr_GetNumParam();
    if (parameterCount < 1 || parameterCount > 4)
    {
        Scr_Error("LinkToBlendToTag expects parent, optional tag, yawOnly and collisionSlide");
        return;
    }
    if (Scr_GetType(0) != 1 || Scr_GetPointerType(0) != 20)
    {
        Scr_ParamError(0, "not an entity");
        return;
    }

    gentity_s *parent = Scr_GetEntity(0);
    uint32_t tagName = 0;
    if (parameterCount > 1 && Scr_GetType(1) != VAR_UNDEFINED)
    {
        tagName = Scr_GetConstLowercaseString(1);
        if (tagName == scr_const._)
            tagName = 0;
    }

    // These are IW4's LinkToBlendToTag options. The CoD4 entity-link record
    // already owns parent/tag tracking. For the full-orientation, no-slide
    // form used by _vehicle_aianim.gsc, store the settled tag pose as a zero
    // relative offset; network snapshots provide the transition interpolation.
    const bool yawOnly = parameterCount <= 2 || Scr_GetType(2) == VAR_UNDEFINED
        ? true : Scr_GetInt(2) != 0;
    const bool collisionSlide = parameterCount <= 3 || Scr_GetType(3) == VAR_UNDEFINED
        ? false : Scr_GetInt(3) != 0;

    if ((ent->flags & FL_SUPPORTS_LINKTO) == 0)
    {
        Scr_ObjectError(va("entity (classname: '%s') does not currently support LinkToBlendToTag",
            ent->classname ? SL_ConvertToString(ent->classname) : ""));
        return;
    }

    const bool linked = !yawOnly && !collisionSlide
        ? G_EntLinkToWithOffset(ent, parent, tagName, vec3_origin, vec3_origin) != 0
        : G_EntLinkTo(ent, parent, tagName) != 0;
    if (linked)
        return;

    if (!SV_DObjExists(parent))
    {
        if (!parent->model)
            Scr_Error("failed to link entity since parent has no model");
        Scr_Error(va("failed to link entity since parent model '%s' is invalid",
            SL_ConvertToString(G_ModelName(parent->model))));
    }
    if (!parent->model)
        Scr_Error("failed to link entity since parent has no model");
    if (tagName && SV_DObjGetBoneIndex(parent, tagName) < 0)
    {
        SV_DObjDumpInfo(parent);
        Scr_Error(va("failed to link entity since tag '%s' does not exist in parent model '%s'",
            SL_ConvertToString(tagName), SL_ConvertToString(G_ModelName(parent->model))));
    }
    Scr_Error("failed to link entity");
}

static void IW4Campaign_EntityKill(scr_entref_t entref)
{
    if (entref.classnum)
    {
        Scr_ObjectError("not an entity");
        return;
    }
    if (entref.entnum >= ENTITYNUM_WORLD)
    {
        Scr_ObjectError("Kill requires a live entity");
        return;
    }

    gentity_s *target = &g_entities[entref.entnum];
    if (!target->r.inuse)
    {
        Scr_ObjectError("Kill requires a live entity");
        return;
    }

    const int parameterCount = Scr_GetNumParam();
    if (parameterCount > 3)
    {
        Scr_Error("Kill expects optional source position, attacker and inflictor");
        return;
    }

    float point[3];
    if (parameterCount > 0)
        Scr_GetVector(0, point);
    else
        Vec3Copy(target->r.currentOrigin, point);

    gentity_s *attacker = parameterCount > 1 && Scr_GetType(1) != VAR_UNDEFINED
        ? Scr_GetEntity(1) : &g_entities[ENTITYNUM_WORLD];
    gentity_s *inflictor = parameterCount > 2 && Scr_GetType(2) != VAR_UNDEFINED
        ? Scr_GetEntity(2) : &g_entities[ENTITYNUM_WORLD];

    if (target->health <= 0)
        return;

    // MW2's campaign scripts use Kill for immediate scripted deaths and pass
    // the source position separately from the attacker. The Steam campaign
    // QA reference records this as a 100000-damage MOD_SUICIDE hit. Route it
    // through G_Damage so normal damage/death notifications and Actor_Die
    // still run; Kill intentionally does not synthesize a weapon-drop path.
    float direction[3] = {
        target->r.currentOrigin[0] - point[0],
        target->r.currentOrigin[1] - point[1],
        target->r.currentOrigin[2] - point[2],
    };
    Vec3Normalize(direction);

    // Scripted Kill overrides ordinary entity/player protection and must
    // finish an actor even while its scripted animation state delays damage.
    target->takedamage = true;
    target->flags &= ~(FL_GODMODE | FL_DEMI_GODMODE);
    if (target->actor)
        target->actor->allowDeath = true;

    G_Damage(target, inflictor, attacker, direction, point, 100000, DAMAGE_NOFLAG,
        MOD_SUICIDE, static_cast<uint32_t>(-1), HITLOC_NONE, 0, 0, 0);
}

static void IW4Campaign_IsBadGuy(scr_entref_t entref)
{
    if (entref.classnum)
    {
        Scr_ObjectError("not an entity");
        return;
    }
    if (entref.entnum >= MAX_GENTITIES)
    {
        Scr_ObjectError("entity number is out of range");
        return;
    }
    if (Scr_GetNumParam() != 0)
    {
        Scr_Error("isbadguy takes no parameters");
        return;
    }

    const gentity_s *entity = &g_entities[entref.entnum];
    if (!entity->sentient)
    {
        Scr_ObjectError("isbadguy requires a sentient entity");
        return;
    }

    // IW4 SP marks team IDs 1 and 3 as bad guys (the campaign catalog models
    // this as mask 0x0a). In the MP enum, TEAM_SPECTATOR is the same numeric
    // value as SP's TEAM_NEUTRAL; the actor teams here use those same IDs.
    const team_t team = entity->sentient->eTeam;
    Scr_AddInt(team == TEAM_AXIS || team == TEAM_SPECTATOR);
}

#if defined(KISAK_T4_ACTOR_RUNTIME)
static void IW4Campaign_IsIndoor(scr_entref_t entref)
{
    if (entref.classnum)
    {
        Scr_ObjectError("isindoor requires an entity");
        return;
    }
    if (entref.entnum >= MAX_GENTITIES)
    {
        Scr_ObjectError("entity number is out of range");
        return;
    }
    if (Scr_GetNumParam() != 0)
    {
        Scr_Error("isindoor takes no parameters");
        return;
    }

    const gentity_s *entity = &g_entities[entref.entnum];
    if (!entity->sentient)
    {
        Scr_ObjectError("isindoor requires a sentient entity");
        return;
    }

    // IW4 campaign indoor state comes from the nearest authored pathnode's
    // spawnflag 0x2000. Sentient_NearestNode applies the native 192-unit query.
    const pathnode_t *node = Sentient_NearestNode(entity->sentient);
    Scr_AddBool(node && (node->constant.spawnflags & 0x2000u));
}
#endif

static void IW4Campaign_GetPointInBounds(scr_entref_t entref)
{
    if (entref.classnum)
    {
        Scr_ObjectError("not an entity");
        return;
    }
    if (entref.entnum >= MAX_GENTITIES)
    {
        Scr_ObjectError("entity number is out of range");
        return;
    }
    if (Scr_GetNumParam() != 3)
    {
        Scr_Error("getPointInBounds expects three scale values");
        return;
    }

    const gentity_s *entity = &g_entities[entref.entnum];
    float point[3];
    for (int axis = 0; axis < 3; ++axis)
    {
        const float scale = Scr_GetFloat(axis);
        const float mins = entity->r.mins[axis];
        const float maxs = entity->r.maxs[axis];
        point[axis] = entity->r.currentOrigin[axis]
            + (mins + maxs) * 0.5f
            + (maxs - mins) * 0.5f * scale;
    }
    Scr_AddVector(point);
}

static void IW4Campaign_GetCentroid(scr_entref_t entref)
{
    if (entref.classnum)
    {
        Scr_ObjectError("not an entity");
        return;
    }
    if (entref.entnum >= MAX_GENTITIES)
    {
        Scr_ObjectError("entity number is out of range");
        return;
    }
    if (Scr_GetNumParam() != 0)
    {
        Scr_Error("getCentroid takes no parameters");
        return;
    }

    float centroid[3];
    G_EntityCentroid(&g_entities[entref.entnum], centroid);
    Scr_AddVector(centroid);
}

#if defined(KISAK_T4_ACTOR_RUNTIME)
static void IW4Campaign_NearClaimNodeAndAngle(scr_entref_t entref)
{
    if (Scr_GetNumParam() != 0)
    {
        Scr_Error("nearClaimNodeAndAngle takes no parameters");
        return;
    }

    actor_s *actor = Actor_Get(entref);
    if (!actor)
        return;

    const pathnode_t *node = actor->sentient ? actor->sentient->pClaimedNode : nullptr;
    bool nearAndFacing = node && actor->ent
        && Actor_PointNearNode(actor->ent->r.currentOrigin, node);
    if (nearAndFacing)
    {
        // The local actor runtime uses a 20-degree node-facing tolerance for
        // arrival; MW2-specific references provide the method registration,
        // while OpenIW4 models this as being aligned within one turn tick.
        const float angleDelta = AngleNormalize180(
            node->constant.fAngle - actor->ent->r.currentAngles[1]);
        nearAndFacing = angleDelta >= -ACTOR_GOAL_ANGLE_TOLERANCE
            && angleDelta <= ACTOR_GOAL_ANGLE_TOLERANCE;
    }
    Scr_AddInt(nearAndFacing);
}
#endif

static void IW4Campaign_GetDropToFloorPosition(scr_entref_t entref)
{
    if (entref.classnum)
    {
        Scr_ObjectError("not an entity");
        return;
    }
    if (entref.entnum >= MAX_GENTITIES)
    {
        Scr_ObjectError("entity number is out of range");
        return;
    }

    const gentity_s *entity = &g_entities[entref.entnum];
    if (!entity->sentient)
    {
        Scr_ObjectError("getDropToFloorPosition requires a sentient entity");
        return;
    }

    const int paramCount = Scr_GetNumParam();
    if (paramCount > 1)
    {
        Scr_Error("getDropToFloorPosition accepts at most one origin vector");
        return;
    }

    float origin[3];
    if (paramCount == 1)
        Scr_GetVector(0, origin);
    else
        Vec3Copy(entity->r.currentOrigin, origin);

    // IW4 campaign actor/player floor queries trace a 30-unit capsule down
    // from the entity's standing/crouched/prone height. The masks and height
    // selection follow the OpenIW4 IW4 campaign implementation; the trace is
    // executed through JSG's MP collision world.
    float height = 72.0f;
    int32_t contentMask = 0x820015;
    if (entity->client)
    {
        const int32_t pmFlags = entity->client->ps.pm_flags;
        height = (pmFlags & 1) != 0 ? 30.0f : ((pmFlags & 2) != 0 ? 50.0f : 70.0f);
        contentMask = 0x810011;
    }

    const float start[3] = { origin[0], origin[1], origin[2] + height - 30.0f };
    const float end[3] = { origin[0], origin[1], origin[2] - 1024.0f };
    const float mins[3] = { -15.0f, -15.0f, 0.0f };
    const float maxs[3] = { 15.0f, 15.0f, 30.0f };
    trace_t trace{};
    G_TraceCapsule(&trace, start, mins, maxs, end, ENTITYNUM_NONE, contentMask);
    if (trace.startsolid)
        return;

    float floorPosition[3];
    Vec3Lerp(start, end, trace.fraction, floorPosition);
    Scr_AddVector(floorPosition);
}

static void IW4Campaign_AddMoverAngle(scr_entref_t entref, int axis)
{
    if (entref.classnum)
    {
        Scr_ObjectError("not an entity");
        return;
    }
    if (entref.entnum >= MAX_GENTITIES)
    {
        Scr_ObjectError("entity number is out of range");
        return;
    }

    gentity_s *ent = &g_entities[entref.entnum];
    if (ent->classname != scr_const.script_brushmodel
        && ent->classname != scr_const.script_model
        && ent->classname != scr_const.script_origin
        && ent->classname != scr_const.light)
    {
        Scr_ObjectError(va("entity %u is not a script_brushmodel, script_model, script_origin, or light",
            entref.entnum));
        return;
    }
    if (Scr_GetNumParam() != 1)
    {
        Scr_Error("AddPitch/AddYaw/AddRoll expects exactly one parameter.");
        return;
    }

    float angles[3];
    Vec3Copy(ent->r.currentAngles, angles);
    angles[axis] += Scr_GetFloat(0);
    G_SetAngle(ent, angles);
    SV_LinkEntity(ent);
}

#if defined(KISAK_T4_ACTOR_RUNTIME)
static void IW4Campaign_PathNodeDoesNodeAllowStance(scr_entref_t entref)
{
    if (entref.classnum != CLASS_NUM_PATHNODE || entref.entnum < 0
        || static_cast<uint32_t>(entref.entnum) >= g_path.actualNodeCount)
    {
        Scr_ObjectError("doesNodeAllowStance requires a valid path node");
        return;
    }
    if (Scr_GetNumParam() != 1)
    {
        Scr_Error("doesNodeAllowStance requires a stance name");
        return;
    }

    const char *stanceName = Scr_GetString(0);
    ai_stance_e stance;
    if (!I_stricmp(stanceName, "stand"))
        stance = STANCE_STAND;
    else if (!I_stricmp(stanceName, "crouch"))
        stance = STANCE_CROUCH;
    else if (!I_stricmp(stanceName, "prone"))
        stance = STANCE_PRONE;
    else
    {
        Scr_ParamError(0, "stance must be stand, crouch, or prone");
        return;
    }

    pathnode_t *node = Path_ConvertIndexToNode(static_cast<unsigned int>(entref.entnum));
    Scr_AddBool((Path_AllowedStancesForNode(node) & stance) != 0);
}

static void IW4Campaign_PathNodeGetHighestStance(scr_entref_t entref)
{
    if (entref.classnum != CLASS_NUM_PATHNODE || entref.entnum < 0
        || static_cast<uint32_t>(entref.entnum) >= g_path.actualNodeCount)
    {
        Scr_ObjectError("getHighestNodeStance requires a valid path node");
        return;
    }
    if (Scr_GetNumParam() != 0)
    {
        Scr_Error("getHighestNodeStance does not accept parameters");
        return;
    }

    pathnode_t *node = Path_ConvertIndexToNode(static_cast<unsigned int>(entref.entnum));
    const ai_stance_e allowedStances = Path_AllowedStancesForNode(node);
    if ((allowedStances & STANCE_STAND) != 0)
        Scr_AddConstString(scr_const.stand);
    else if ((allowedStances & STANCE_CROUCH) != 0)
        Scr_AddConstString(scr_const.crouch);
    else if ((allowedStances & STANCE_PRONE) != 0)
        Scr_AddConstString(scr_const.prone);
    else
        Scr_Error("path node has no allowed stance");
}

static bool IW4Campaign_IsCoverPeekSegmentClear(const float *start, const float *end)
{
    trace_t trace;
    G_TraceCapsule(&trace, const_cast<float *>(start),
        const_cast<float *>(Actor_GetCollisionMins()), const_cast<float *>(Actor_GetCollisionMaxs()),
        const_cast<float *>(end), ENTITYNUM_NONE, 0x820011);
    return trace.fraction == 1.0f && !trace.startsolid && !trace.allsolid;
}

static bool IW4Campaign_IsCoverPeekOutClear(const pathnode_t *node, float side, bool peekOver)
{
    float start[3];
    float stepOut[3];
    float clearAhead[3];
    Vec3Copy(node->constant.vOrigin, start);
    Vec3Copy(start, stepOut);

    if (peekOver)
    {
        stepOut[2] += 32.0f;
    }
    else
    {
        // pathnode.forward is the authored facing direction. Its horizontal
        // perpendicular gives the left/right step out axis.
        stepOut[0] += -node->constant.forward[1] * side * 32.0f;
        stepOut[1] += node->constant.forward[0] * side * 32.0f;
    }

    Vec3Copy(stepOut, clearAhead);
    clearAhead[0] += node->constant.forward[0] * 32.0f;
    clearAhead[1] += node->constant.forward[1] * 32.0f;
    return IW4Campaign_IsCoverPeekSegmentClear(start, stepOut)
        && IW4Campaign_IsCoverPeekSegmentClear(stepOut, clearAhead);
}

static void IW4Campaign_PathNodeGetValidCoverPeekOuts(scr_entref_t entref)
{
    if (entref.classnum != CLASS_NUM_PATHNODE || entref.entnum < 0
        || static_cast<uint32_t>(entref.entnum) >= g_path.actualNodeCount)
    {
        Scr_ObjectError("getValidCoverPeekOuts requires a valid path node");
        return;
    }
    if (Scr_GetNumParam() != 0)
    {
        Scr_Error("getValidCoverPeekOuts does not accept parameters");
        return;
    }

    const pathnode_t *node = Path_ConvertIndexToNode(static_cast<unsigned int>(entref.entnum));
    Scr_MakeArray();
    if (IW4Campaign_IsCoverPeekOutClear(node, 0.0f, true))
    {
        Scr_AddString("over");
        Scr_AddArray();
    }
    if (IW4Campaign_IsCoverPeekOutClear(node, 1.0f, false))
    {
        Scr_AddString("left");
        Scr_AddArray();
    }
    if (IW4Campaign_IsCoverPeekOutClear(node, -1.0f, false))
    {
        Scr_AddString("right");
        Scr_AddArray();
    }
}
#endif

void(__cdecl *__cdecl Scr_GetMethod(const char **pName, int *type))(scr_entref_t)
{
    void(__cdecl * method)(scr_entref_t); // [esp+0h] [ebp-4h]

    *type = 0;

    if (DB_IsIW4CampaignSession() && !I_stricmp(*pName, "islinked"))
        return IW4Campaign_IsLinked;

#if defined(KISAK_T4_ACTOR_RUNTIME)
    // Actor_GetMethod contains explicit IW4 registrations and rejects its
    // CoD4-only fallback table for this provider.
    if (DB_IsIW4CampaignSession())
    {
        if (const auto actorMethod = Actor_GetMethod(pName))
            return actorMethod;
    }
#endif

    // MW2 campaign exposes these entity methods to scripts and callback
    // function pointers. They use the same replicated entity laser bit as
    // CoD4's laseron/laseroff methods, which the campaign actor renderer
    // consumes when drawing night-vision lasers.
    if (DB_IsIW4CampaignSession() && !I_stricmp(*pName, "laserforceon"))
        return ScrCmd_LaserOn;
    if (DB_IsIW4CampaignSession() && !I_stricmp(*pName, "laserforceoff"))
        return ScrCmd_LaserOff;
    if (DB_IsIW4CampaignSession() && !I_stricmp(*pName, "startragdollfromimpact"))
        return GScr_StartRagdollFromImpact;
    if (DB_IsIW4CampaignSession() && !I_stricmp(*pName, "stopsoundchannel"))
        return IW4Campaign_StopSoundChannel;
    if (DB_IsIW4CampaignSession() && !I_stricmp(*pName, "setcanradiusdamage"))
        return IW4Campaign_SetCanRadiusDamage;
    if (DB_IsIW4CampaignSession() && !I_stricmp(*pName, "painvisionon"))
        return IW4Campaign_PainVisionOn;
    if (DB_IsIW4CampaignSession() && !I_stricmp(*pName, "painvisionoff"))
        return IW4Campaign_PainVisionOff;
    if (DB_IsIW4CampaignSession() && !I_stricmp(*pName, "thermalvisionon"))
        return IW4Campaign_ThermalVisionOn;
    if (DB_IsIW4CampaignSession() && !I_stricmp(*pName, "thermalvisionoff"))
        return IW4Campaign_ThermalVisionOff;
    if (DB_IsIW4CampaignSession() && !I_stricmp(*pName, "thermaldrawenable"))
        return IW4Campaign_ThermalDrawEnable;
    if (DB_IsIW4CampaignSession() && !I_stricmp(*pName, "thermaldrawdisable"))
        return IW4Campaign_ThermalDrawDisable;
    if (DB_IsIW4CampaignSession() && !I_stricmp(*pName, "willneverchange"))
        return IW4Campaign_EntityWillNeverChange;
    if (DB_IsIW4CampaignSession() && !I_stricmp(*pName, "startbarrelspin"))
        return IW4Campaign_StartBarrelSpin;
    if (DB_IsIW4CampaignSession() && !I_stricmp(*pName, "stopbarrelspin"))
        return IW4Campaign_StopBarrelSpin;
    if (DB_IsIW4CampaignSession() && !I_stricmp(*pName, "getbarrelspinrate"))
        return IW4Campaign_GetBarrelSpinRate;
    if (DB_IsIW4CampaignSession() && !I_stricmp(*pName, "setmode"))
        return IW4Campaign_SetTurretMode;
    if (DB_IsIW4CampaignSession() && !I_stricmp(*pName, "getmode"))
        return IW4Campaign_GetTurretMode;
    if (DB_IsIW4CampaignSession() && !I_stricmp(*pName, "setdefaultdroppitch"))
        return IW4Campaign_SetDefaultDropPitch;
    if (DB_IsIW4CampaignSession() && !I_stricmp(*pName, "setautorotationdelay"))
        return IW4Campaign_SetAutoRotationDelay;
    if (DB_IsIW4CampaignSession() && !I_stricmp(*pName, "vehicle_canturrettargetpoint"))
        return IW4Campaign_VehicleCanTurretTargetPoint;
#if defined(KISAK_UNIFIED_RUNTIME)
    if (DB_IsIW4CampaignSession() && !I_stricmp(*pName, "setturretcanaidetach"))
        return IW4Campaign_SetTurretCanAIDetach;
    if (DB_IsIW4CampaignSession() && !I_stricmp(*pName, "setsentryowner"))
        return IW4Campaign_SetSentryOwner;
    if (DB_IsIW4CampaignSession() && !I_stricmp(*pName, "settargetentity"))
        return IW4Campaign_SetTurretTargetEntity;
    if (DB_IsIW4CampaignSession() && !I_stricmp(*pName, "cleartargetentity"))
        return IW4Campaign_ClearTargetEntity;
    if (DB_IsIW4CampaignSession() && !I_stricmp(*pName, "getturrettarget"))
        return IW4Campaign_GetTurretTarget;
#endif
    if (DB_IsIW4CampaignSession() && !I_stricmp(*pName, "startusinglessfrequentlighting"))
        return IW4Campaign_StartUsingLessFrequentLighting;
    if (DB_IsIW4CampaignSession() && !I_stricmp(*pName, "stopusinglessfrequentlighting"))
        return IW4Campaign_StopUsingLessFrequentLighting;
    if (DB_IsIW4CampaignSession() && !I_stricmp(*pName, "startusingheroonlylighting"))
        return IW4Campaign_StartUsingHeroOnlyLighting;
    if (DB_IsIW4CampaignSession() && !I_stricmp(*pName, "stopusingheroonlylighting"))
        return IW4Campaign_StopUsingHeroOnlyLighting;
    if (DB_IsIW4CampaignSession() && !I_stricmp(*pName, "missile_cleartarget"))
        return IW4Campaign_MissileClearTarget;
    if (DB_IsIW4CampaignSession() && !I_stricmp(*pName, "missile_settargetent"))
        return GScr_MissileSetTarget;
    if (DB_IsIW4CampaignSession() && !I_stricmp(*pName, "makeentitysentient"))
        return IW4Campaign_MakeEntitySentient;
    if (DB_IsIW4CampaignSession() && !I_stricmp(*pName, "freeentitysentient"))
        return IW4Campaign_FreeEntitySentient;
    if (DB_IsIW4CampaignSession() && !I_stricmp(*pName, "dontinterpolate"))
        return IW4Campaign_DontInterpolate;
    if (DB_IsIW4CampaignSession() && !I_stricmp(*pName, "hidepart_allinstances"))
        return IW4Campaign_HidePartAllInstances;
    if (DB_IsIW4CampaignSession() && !I_stricmp(*pName, "getlocalplayerprofiledata"))
        return IW4Campaign_GetLocalPlayerProfileData;
    if (DB_IsIW4CampaignSession() && !I_stricmp(*pName, "setlocalplayerprofiledata"))
        return IW4Campaign_SetLocalPlayerProfileData;
    if (DB_IsIW4CampaignSession() && !I_stricmp(*pName, "getplayerintelisfound"))
        return IW4Campaign_GetPlayerIntelIsFound;
    if (DB_IsIW4CampaignSession() && !I_stricmp(*pName, "setplayerintelfound"))
        return IW4Campaign_SetPlayerIntelFound;
    if (DB_IsIW4CampaignSession() && !I_stricmp(*pName, "getplayersetting"))
        return IW4Campaign_GetPlayerSetting;
    if (DB_IsIW4CampaignSession() && !I_stricmp(*pName, "setweaponhudiconoverride"))
        return IW4Campaign_SetWeaponHudIconOverride;
    if (DB_IsIW4CampaignSession() && !I_stricmp(*pName, "kill"))
        return IW4Campaign_EntityKill;
    if (DB_IsIW4CampaignSession() && !I_stricmp(*pName, "linktoblendtotag"))
        return IW4Campaign_EntityLinkToBlendToTag;
    if (DB_IsIW4CampaignSession() && !I_stricmp(*pName, "moveslide"))
        return ScriptEntCmd_MoveSlide;
    if (DB_IsIW4CampaignSession() && !I_stricmp(*pName, "stopmoveslide"))
        return ScriptEntCmd_StopMoveSlide;
#if defined(KISAK_T4_ACTOR_RUNTIME)
    if (DB_IsIW4CampaignSession() && !I_stricmp(*pName, "doesnodeallowstance"))
        return IW4Campaign_PathNodeDoesNodeAllowStance;
    if (DB_IsIW4CampaignSession() && !I_stricmp(*pName, "gethighestnodestance"))
        return IW4Campaign_PathNodeGetHighestStance;
    if (DB_IsIW4CampaignSession() && !I_stricmp(*pName, "getvalidcoverpeekouts"))
        return IW4Campaign_PathNodeGetValidCoverPeekOuts;
    if (DB_IsIW4CampaignSession() && !I_stricmp(*pName, "setgoalvolumeauto"))
        return ActorCmd_SetGoalVolumeAuto;
#endif
    if (DB_IsIW4CampaignSession() && !I_stricmp(*pName, "isbadguy"))
        return IW4Campaign_IsBadGuy;
#if defined(KISAK_T4_ACTOR_RUNTIME)
    if (DB_IsIW4CampaignSession() && !I_stricmp(*pName, "isindoor"))
        return IW4Campaign_IsIndoor;
#endif
    if (DB_IsIW4CampaignSession() && !I_stricmp(*pName, "getpointinbounds"))
        return IW4Campaign_GetPointInBounds;
    if (DB_IsIW4CampaignSession() && !I_stricmp(*pName, "getcentroid"))
        return IW4Campaign_GetCentroid;
    if (DB_IsIW4CampaignSession() && !I_stricmp(*pName, "getdroptofloorposition"))
        return IW4Campaign_GetDropToFloorPosition;
    // Team Player's loaded vehicle scripts use the shared CoD4 script_vehicle
    // path methods as well as IW4's Vehicle_GetSpeed/Vehicle_SetSpeed names.
    // Its soundblend helpers also call SetSoundBlend on ET_SOUND_BLEND entities;
    // CampaignVehicle_GetMethod contains that CoD4 SP-equivalent handler.
    if (DB_IsIW4CampaignSession() && !I_stricmp(*pName, "vehicle_dospawn"))
        return IW4Campaign_VehicleDoSpawn;
    if (DB_IsIW4CampaignSession() && !I_stricmp(*pName, "spawndrone"))
        return IW4Campaign_SpawnDrone;
    if (DB_IsIW4CampaignSession()
        && (!I_stricmp(*pName, "attachpath")
            || !I_stricmp(*pName, "freevehicle")
            || !I_stricmp(*pName, "getattachpos")
            || !I_stricmp(*pName, "getwheelsurface")
            || !I_stricmp(*pName, "setacceleration")
            || !I_stricmp(*pName, "setdeceleration")
            || !I_stricmp(*pName, "setsoundblend")
            || !I_stricmp(*pName, "setswitchnode")
            || !I_stricmp(*pName, "startpath")
            || !I_stricmp(*pName, "vehicle_isphysveh")
            || !I_stricmp(*pName, "vehicledriveto")
            || !I_stricmp(*pName, "vehicle_getspeed")
            || !I_stricmp(*pName, "vehicle_setspeed")
            || !I_stricmp(*pName, "vehphys_setspeed")
            || !I_stricmp(*pName, "vehphys_crash")
            || !I_stricmp(*pName, "vehphys_launch")
            || !I_stricmp(*pName, "vehphys_disablecrashing")
            || !I_stricmp(*pName, "vehphys_enablecrashing")
            || !I_stricmp(*pName, "vehicle_turnengineon")
            || !I_stricmp(*pName, "vehicle_turnengineoff")
            || !I_stricmp(*pName, "vehicle_setspeedimmediate")))
        return CampaignVehicle_GetMethod(pName);
#if defined(KISAK_T4_ACTOR_RUNTIME)
    if (DB_IsIW4CampaignSession() && !I_stricmp(*pName, "nearclaimnodeandangle"))
        return IW4Campaign_NearClaimNodeAndAngle;
#endif
    if (DB_IsIW4CampaignSession() && !I_stricmp(*pName, "openpopupmenu"))
        return PlayerCmd_OpenMenu;
    if (DB_IsIW4CampaignSession() && !I_stricmp(*pName, "closepopupmenu"))
        return PlayerCmd_CloseMenu;
    if (DB_IsIW4CampaignSession() && !I_stricmp(*pName, "addpitch"))
        return +[](scr_entref_t entref) { IW4Campaign_AddMoverAngle(entref, 0); };
    if (DB_IsIW4CampaignSession() && !I_stricmp(*pName, "addyaw"))
        return +[](scr_entref_t entref) { IW4Campaign_AddMoverAngle(entref, 1); };
    if (DB_IsIW4CampaignSession() && !I_stricmp(*pName, "addroll"))
        return +[](scr_entref_t entref) { IW4Campaign_AddMoverAngle(entref, 2); };
    if (DB_IsIW4CampaignSession()
        && (!I_stricmp(*pName, "physicslaunchclient")
            || !I_stricmp(*pName, "physicslaunchserver")))
        return ScriptEntCmd_PhysicsLaunch;

    if (!strcmp(*pName, "getdebugeye"))
        return IW3Shared_GetDebugEye;
    if (!strcmp(*pName, "iswaitingonsound"))
        return IW3Shared_IsWaitingOnSound;

    if (DB_IsT4CoopSession() && !I_stricmp(*pName, "playeranimscriptevent"))
        return T4Coop_PlayerAnimScriptEvent;
    if (DB_IsT4CoopSession() && !I_stricmp(*pName, "playeranimscripteventend"))
        return T4Coop_PlayerAnimScriptEventEnd;
    if (DB_IsT4CoopSession() && !I_stricmp(*pName, "stopshootturret"))
        return T4Coop_StopShootTurret;

    if (Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname"))
        && !I_stricmp(*pName, "issprinting"))
    {
        return +[](scr_entref_t entref) {
            if (entref.classnum || entref.entnum >= MAX_CLIENTS || !g_entities[entref.entnum].client)
            {
                Scr_ObjectError("issprinting requires a campaign player entity");
                return;
            }
            Scr_AddInt(PM_IsSprinting(&g_entities[entref.entnum].client->ps) ? 1 : 0);
        };
    }

    if (DB_IsT4CoopSession() && !I_stricmp(*pName, "setvolfog"))
    {
        *type = 0;
        return T4Coop_SetVolumetricFog;
    }

    if ((DB_IsT4CoopSession() || Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname"))
        || DB_HasGameplayCapability(MAP_CAPABILITY_HUMAN_ACTORS))
        && !I_stricmp(*pName, "getentnum"))
    {
        *type = 1;
        return T4Coop_GetEntNum;
    }
    if (DB_IsT4CoopSession() && !strcmp(*pName, "getnodenumber"))
        return T4Coop_GetPathNodeNumber;
    if (DB_IsT4CoopSession() && !strcmp(*pName, "getlinkednodes"))
        return T4Coop_GetLinkedPathNodes;
#if defined(KISAK_T4_ACTOR_RUNTIME)
    if (DB_IsT4CoopSession() && !strcmp(*pName, "starttanning"))
        return T4Coop_StartTanning;
#endif
    if (const auto lightMethod = Light_GetMethod(*pName))
        return lightMethod;
    // Retail WaW scripts spell these methods as stopSound/stopSounds, while
    // the engine's canonical method names are lowercase.
    if (DB_IsT4CoopSession() && !I_stricmp(*pName, "stopsound"))
        return T4Coop_StopSound;
    if (DB_IsT4CoopSession() && !I_stricmp(*pName, "stopsounds"))
        return T4Coop_StopSounds;
    if ((Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname")) || DB_IsIW4CampaignSession())
        && !I_stricmp(*pName, "stopsounds"))
        return IW3Campaign_StopSounds;
    if (Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname"))
        && !I_stricmp(*pName, "uploadtime"))
        return IW3Campaign_PlayerCmd_UploadTime;
    if (DB_IsT4CoopSession() && !strcmp(*pName, "eqon"))
        return T4Coop_EqOn;
    if (DB_IsT4CoopSession() && !strcmp(*pName, "eqoff"))
        return T4Coop_EqOff;
    if ((Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname"))
        || DB_HasGameplayCapability(MAP_CAPABILITY_HUMAN_ACTORS))
        && !I_stricmp(*pName, "eqon"))
        return IW3Campaign_EqOn;
    if ((Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname"))
        || DB_HasGameplayCapability(MAP_CAPABILITY_HUMAN_ACTORS))
        && !I_stricmp(*pName, "eqoff"))
        return IW3Campaign_EqOff;
    if (DB_IsT4CoopSession() && !strcmp(*pName, "haseq"))
        return T4Coop_HasEq;
#if defined(KISAK_T4_ACTOR_RUNTIME)
    if (DB_IsT4CoopSession() && !strcmp(*pName, "trackscriptstate"))
        return T4Coop_TrackScriptState;
#endif
    if (DB_IsT4CoopSession() && !strcmp(*pName, "getturretowner"))
        return T4Coop_GetTurretOwner;
    if ((Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname"))
        || DB_HasGameplayCapability(MAP_CAPABILITY_HUMAN_ACTORS))
        && !I_stricmp(*pName, "getturretowner"))
        return T4Coop_GetTurretOwner;
    if ((DB_IsT4CoopSession() || Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname"))
        || DB_IsIW4CampaignSession())
        && !I_stricmp(*pName, "setstance"))
        return Campaign_SetStance;
    if (DB_IsT4CoopSession() && !strcmp(*pName, "startfiring"))
        return T4Coop_StartFiring;
    if (DB_IsT4CoopSession() && !strcmp(*pName, "stopfiring"))
        return T4Coop_StopFiring;
    if ((Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname"))
        || DB_HasGameplayCapability(MAP_CAPABILITY_HUMAN_ACTORS))
        && !I_stricmp(*pName, "setturretteam"))
        return IW3Campaign_SetTurretTeam;
    if (Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname")) && !strcmp(*pName, "setshadowhint"))
        return IW3Campaign_SetShadowHint;
    if ((DB_IsT4CoopSession() || Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname"))
        || DB_HasGameplayCapability(MAP_CAPABILITY_HUMAN_ACTORS))
        && !I_stricmp(*pName, "setturretignoregoals"))
        return T4Coop_SetTurretIgnoreGoals;
    if ((DB_IsT4CoopSession() || Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname"))
        || DB_HasGameplayCapability(MAP_CAPABILITY_HUMAN_ACTORS))
        && !I_stricmp(*pName, "setmode"))
        return T4Coop_SetTurretMode;
    if ((DB_IsT4CoopSession() || Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname"))
        || DB_HasGameplayCapability(MAP_CAPABILITY_HUMAN_ACTORS))
        && !I_stricmp(*pName, "settargetentity"))
        return Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname"))
            ? IW3Campaign_SetTurretTargetEntity : T4Coop_SetTurretTargetEntity;
    if ((DB_IsT4CoopSession() || Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname"))
        || DB_HasGameplayCapability(MAP_CAPABILITY_HUMAN_ACTORS))
        && !I_stricmp(*pName, "cleartargetentity"))
        return Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname"))
            ? IW3Campaign_ClearTurretTarget : T4Coop_ClearTurretTargetEntity;
    if ((DB_IsT4CoopSession() || Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname"))
        || DB_HasGameplayCapability(MAP_CAPABILITY_HUMAN_ACTORS))
        && !I_stricmp(*pName, "isfiringturret"))
        return Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname"))
            ? IW3Campaign_IsFiringTurret : T4Coop_IsFiringTurret;
    if (DB_IsT4CoopSession() && !strcmp(*pName, "makefakeai"))
        return T4Coop_MakeFakeAI;
    if ((Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname"))
        || DB_HasGameplayCapability(MAP_CAPABILITY_HUMAN_ACTORS))
        && !I_stricmp(*pName, "makefakeai"))
        return IW3Campaign_MakeFakeAI;
    if ((Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname"))
        || DB_HasGameplayCapability(MAP_CAPABILITY_HUMAN_ACTORS))
        && !I_stricmp(*pName, "getvehicleowner"))
        return IW3Campaign_GetVehicleOwner;
    if (DB_IsT4CoopSession() && !strcmp(*pName, "getvehicleowner"))
        return IW3Campaign_GetVehicleOwner;
    if (DB_IsT4CoopSession() && !strcmp(*pName, "dodamage"))
        return T4Coop_DoDamage;
    if ((Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname"))
        || DB_HasGameplayCapability(MAP_CAPABILITY_HUMAN_ACTORS))
        && !strcmp(*pName, "dodamage"))
        return IW3Campaign_DoDamage;
    if ((DB_IsT4CoopSession() || DB_IsIW4CampaignSession())
        && !I_stricmp(*pName, "disableoffhandweapons"))
        return T4Coop_DisableOffhandWeapons;
    if ((DB_IsT4CoopSession() || DB_IsIW4CampaignSession())
        && !I_stricmp(*pName, "enableoffhandweapons"))
        return T4Coop_EnableOffhandWeapons;
    if (DB_IsT4CoopSession() && !strcmp(*pName, "clientsyssetstate"))
        return T4Coop_PlayerClientSysSetState;
    if (DB_IsT4CoopSession() && !strcmp(*pName, "visionsetnaked"))
        return T4Coop_PlayerVisionSetNaked;
    if (DB_IsT4CoopSession() && !strcmp(*pName, "getvisionsetnaked"))
        return T4Coop_PlayerGetVisionSetNaked;

    if (DB_IsT4CoopSession() && !strcmp(*pName, "player_flag_init"))
        return T4Coop_PlayerFlagInit;
    if (DB_IsT4CoopSession() && !strcmp(*pName, "player_flag_set"))
        return T4Coop_PlayerFlagSet;
    if (DB_IsT4CoopSession() && !strcmp(*pName, "player_flag_clear"))
        return T4Coop_PlayerFlagClear;
    if (DB_IsT4CoopSession() && !strcmp(*pName, "player_flag"))
        return T4Coop_PlayerFlag;

#if defined(KISAK_T4_ACTOR_RUNTIME)
    if (DB_IsIW3CampaignSession() && !strcmp(*pName, "campaignspawnshouldretry"))
        return IW3Campaign_SpawnShouldRetry;
    if (DB_IsIW3CampaignSession() && !strcmp(*pName, "campaignspawnsetpending"))
        return IW3Campaign_SpawnSetPending;
#endif
    if (DB_IsT4CoopSession() && !strcmp(*pName, "dospawn"))
    {
#if defined(KISAK_T4_ACTOR_RUNTIME)
        return T4Coop_DoSpawn;
#else
        return T4Coop_UnsupportedActorSpawn;
#endif
    }
    if (DB_IsT4CoopSession() && !strcmp(*pName, "stalingradspawn"))
    {
#if defined(KISAK_T4_ACTOR_RUNTIME)
        return T4Coop_StalingradSpawn;
#else
        return T4Coop_UnsupportedActorSpawn;
#endif
    }
    if ((Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname"))
        || DB_HasGameplayCapability(MAP_CAPABILITY_HUMAN_ACTORS))
        && !strcmp(*pName, "dospawn"))
    {
#if defined(KISAK_T4_ACTOR_RUNTIME)
        // CoD4 SP dospawn uses the visibility/telefrag-checked actor spawn.
        return T4Coop_DoSpawn;
#else
        return T4Coop_UnsupportedActorSpawn;
#endif
    }
    if ((Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname"))
        || DB_HasGameplayCapability(MAP_CAPABILITY_HUMAN_ACTORS))
        && !strcmp(*pName, "stalingradspawn"))
    {
#if defined(KISAK_T4_ACTOR_RUNTIME)
        // CoD4 SP StalingradSpawn uses FORCE_SPAWN, matching this adapter.
        return T4Coop_StalingradSpawn;
#else
        return T4Coop_UnsupportedActorSpawn;
#endif
    }
    if ((DB_IsT4CoopSession() || DB_HasGameplayCapability(MAP_CAPABILITY_HUMAN_ACTORS))
        && !strcmp(*pName, "setspawnerteam"))
        return T4Coop_SetSpawnerTeam;
    if (DB_IsT4CoopSession() && !strcmp(*pName, "setthreatbiasgroup"))
        return T4Coop_SetThreatBiasGroup;
    if (DB_IsT4CoopSession() && !strcmp(*pName, "getthreatbiasgroup"))
        return T4Coop_GetThreatBiasGroup;
    if ((Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname"))
        || DB_HasGameplayCapability(MAP_CAPABILITY_HUMAN_ACTORS))
        && !strcmp(*pName, "setthreatbiasgroup"))
        return T4Coop_SetThreatBiasGroup;
    if ((Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname"))
        || DB_HasGameplayCapability(MAP_CAPABILITY_HUMAN_ACTORS))
        && !strcmp(*pName, "getthreatbiasgroup"))
        return T4Coop_GetThreatBiasGroup;
    if (DB_IsT4CoopSession() && !strcmp(*pName, "set_hint_string"))
        return T4Coop_SetHintString;
#if defined(KISAK_T4_ACTOR_RUNTIME)
    if (DB_IsT4CoopSession() && !I_stricmp(*pName, "connectpaths"))
        return T4Coop_ConnectPaths;
    if (DB_IsT4CoopSession() && !I_stricmp(*pName, "disconnectpaths"))
        return T4Coop_DisconnectPaths;
    if ((Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname"))
        || DB_HasGameplayCapability(MAP_CAPABILITY_HUMAN_ACTORS))
        && !I_stricmp(*pName, "connectpaths"))
        return IW3Campaign_ConnectPaths;
    if ((Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname"))
        || DB_HasGameplayCapability(MAP_CAPABILITY_HUMAN_ACTORS))
        && !I_stricmp(*pName, "disconnectpaths"))
        return IW3Campaign_DisconnectPaths;
#endif
    if (DB_IsT4CoopSession() && !strcmp(*pName, "transmittargetname"))
        return T4Coop_TransmitTargetname;
    if (DB_IsT4CoopSession() && !strcmp(*pName, "useanimtree"))
        return Campaign_UseAnimTree;
    if (DB_IsT4CoopSession() && !strcmp(*pName, "stopuseanimtree"))
        return Campaign_StopUseAnimTree;
    if ((Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname"))
        || DB_HasGameplayCapability(MAP_CAPABILITY_HUMAN_ACTORS))
        && !I_stricmp(*pName, "useanimtree"))
        return Campaign_UseAnimTree;
    if ((Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname"))
        || DB_HasGameplayCapability(MAP_CAPABILITY_HUMAN_ACTORS))
        && !I_stricmp(*pName, "stopuseanimtree"))
        return Campaign_StopUseAnimTree;
    // MW2 script sources preserve the authored mixed-case native names, while
    // the CoD4 SP implementation is registered through lowercase tokens.
    // Route both spellings to the same entity-owned XAnim tree lifecycle.
    if (DB_IsIW4CampaignSession() && !I_stricmp(*pName, "useanimtree"))
        return Campaign_UseAnimTree;
    if (DB_IsIW4CampaignSession() && !I_stricmp(*pName, "stopuseanimtree"))
        return Campaign_StopUseAnimTree;
    if (DB_IsT4CoopSession() && !strcmp(*pName, "playerlinktoabsolute"))
        return IW3Campaign_PlayerLinkToAbsolute;
    if (DB_IsT4CoopSession() && !strcmp(*pName, "playerlinkto"))
        return IW3Campaign_PlayerLinkTo;
    if (DB_IsT4CoopSession() && !strcmp(*pName, "playerlinktodelta"))
        return IW3Campaign_PlayerLinkToDelta;
    if (Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname"))
        && !strcmp(*pName, "playerlinktoabsolute"))
        return IW3Campaign_PlayerLinkToAbsolute;
    // IW4's PlayerLinkToAbsolute takes a parent entity plus an optional tag,
    // matching the shared MP campaign adapter. Keep the route separate from
    // the CoD4 SP handler, which writes the legacy SP link state.
    if (DB_IsIW4CampaignSession() && !I_stricmp(*pName, "playerlinktoabsolute"))
        return IW3Campaign_PlayerLinkToAbsolute;
    if ((Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname")) || DB_IsIW4CampaignSession())
        && !I_stricmp(*pName, "playerlinkto"))
        return IW3Campaign_PlayerLinkTo;
    if ((Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname")) || DB_IsIW4CampaignSession())
        && !I_stricmp(*pName, "playerlinktodelta"))
        return IW3Campaign_PlayerLinkToDelta;
    if (DB_IsIW4CampaignSession() && !I_stricmp(*pName, "playerlinktoblend"))
        return IW4Campaign_PlayerLinkToBlend;
    if (DB_IsIW4CampaignSession() && !I_stricmp(*pName, "lerpviewangleclamp"))
        return IW4Campaign_LerpViewAngleClamp;
    if (DB_IsIW4CampaignSession() && !I_stricmp(*pName, "worldpointinreticle_circle"))
        return IW4Campaign_WorldPointInReticleCircle;
    if ((Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname")) && !strcmp(*pName, "setfriendlychain"))
        || (DB_IsIW4CampaignSession() && !I_stricmp(*pName, "setfriendlychain")))
        return IW3Campaign_SetFriendlyChain;
    if ((Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname"))
        || DB_HasGameplayCapability(MAP_CAPABILITY_HUMAN_ACTORS))
        && !strcmp(*pName, "getshootatpos"))
        return IW3Campaign_GetShootAtPosition;

    if (DB_IsT4CoopSession() && !strcmp(*pName, "getshootatpos"))
        return T4Coop_GetShootAtPosition;

    if (DB_IsT4CoopSession() && !strcmp(*pName, "geteyeapprox"))
        return T4Coop_GetEyeApprox;

    if (DB_IsT4CoopSession() && !strcmp(*pName, "startfadingblur"))
        return T4Coop_StartFadingBlur;

    if (DB_IsT4CoopSession() && !strcmp(*pName, "setvisibletoplayer"))
        return T4Coop_SetVisibleToPlayer;
    if (DB_IsT4CoopSession() && !strcmp(*pName, "setvisibletoall"))
        return T4Coop_SetVisibleToAll;

#if defined(KISAK_T4_ACTOR_RUNTIME)
    if ((Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname"))
        || DB_HasGameplayCapability(MAP_CAPABILITY_HUMAN_ACTORS))
        && !strcmp(*pName, "magicgrenademanual"))
        return IW3Campaign_MagicGrenadeManual;
    if ((Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname"))
        || DB_HasGameplayCapability(MAP_CAPABILITY_HUMAN_ACTORS))
        && !strcmp(*pName, "magicgrenade"))
        return IW3Campaign_MagicGrenade;
#endif

    if (DB_IsT4CoopSession() && !strcmp(*pName, "setexploderid"))
        return T4Coop_SetExploderId;

    method = Player_GetMethod(pName);
    if (method)
        return method;
    method = ScriptEnt_GetMethod(pName);
    if (method)
        return method;

    if (DB_IsIW4CampaignSession() && !I_stricmp(*pName, "settenthstimerstatic"))
        return HECmd_SetTenthsTimerStatic;

    if ((Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname"))
        || DB_HasGameplayCapability(MAP_CAPABILITY_HUMAN_ACTORS))
        && !strcmp(*pName, "changefontscaleovertime"))
        return HECmd_IW3CampaignChangeFontScaleOverTime;

    if (DB_IsIW4CampaignSession() && !I_stricmp(*pName, "setwaypointedgestyle_rotatingicon"))
        return HECmd_SetWaypointEdgeStyleRotatingIcon;
    if (DB_IsIW4CampaignSession() && !I_stricmp(*pName, "setwaypointiconoffscreenonly"))
        return HECmd_SetWaypointIconOffscreenOnly;

    method = HudElem_GetMethod(pName);
    if (method)
        return method;

    method = Helicopter_GetMethod(pName);
    if (method)
        return method;

    if (Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname")) || DB_IsT4CampaignSession())
    {
        if (!strcmp(*pName, "playersetgroundreferenceent"))
            return IW3Campaign_PlayerSetGroundReferenceEnt;
        if (!strcmp(*pName, "setplayerspread"))
            return IW3Campaign_SetTurretPlayerSpread;
        if (!strcmp(*pName, "setaispread"))
            return IW3Campaign_SetTurretAISpread;
        method = CampaignVehicle_GetMethod(pName);
        if (method)
            return method;
    }

    method = BuiltIn_GetMethod(pName, type);
    if (method)
        return method;
    if (Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname"))
        || DB_HasGameplayCapability(MAP_CAPABILITY_HUMAN_ACTORS))
    {
        if (!strcmp(*pName, "startignoringspotlight"))
            return +[](scr_entref_t entref) { GetEntity(entref)->s.lerp.eFlags |= 0x80u; };
        if (!strcmp(*pName, "stopignoringspotlight"))
            return +[](scr_entref_t entref) { GetEntity(entref)->s.lerp.eFlags &= ~0x80u; };
        if (!strcmp(*pName, "turretfiredisable"))
            return +[](scr_entref_t entref) {
                gentity_s *ent = GetEntity(entref);
                if (!ent->pTurretInfo) Scr_ObjectError("entity is not a turret");
                ent->pTurretInfo->flags |= 0x4000u;
            };
        if (!strcmp(*pName, "turretfireenable"))
            return +[](scr_entref_t entref) {
                gentity_s *ent = GetEntity(entref);
                if (!ent->pTurretInfo) Scr_ObjectError("entity is not a turret");
                ent->pTurretInfo->flags &= ~0x4000u;
            };
        if (!strcmp(*pName, "setconvergencetime"))
            return +[](scr_entref_t entref) {
                gentity_s *ent = GetEntity(entref);
                if (!ent->pTurretInfo)
                    Scr_ObjectError("entity is not a turret");
                int axis = 1;
                if (Scr_GetNumParam() > 1)
                {
                    const char *name = Scr_GetString(1);
                    if (!strcmp(name, "pitch")) axis = 0;
                    else if (strcmp(name, "yaw")) Scr_Error("Convergence type should be either 'pitch' or 'yaw'");
                }
                T4TurretScriptState &state = s_t4TurretScriptState[ent->s.number];
                state.convergenceTime[axis] = static_cast<int>(Scr_GetFloat(0) * 1000.0f);
                state.convergenceOverride[axis] = true;
            };

        if (Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname"))
            && !strcmp(*pName, "animrelative"))
        {
            // CoD4 campaign actor scripts use the stock entity method to
            // play a point-relative animation against a target position.
            return IW3Campaign_AnimRelative;
        }

        // CoD4 campaign scripts and actor-enabled IW3 MP levels use the same
        // XAnim goal-weight operations on the shared server actor service.
        for (const auto &entry : s_t4AnimMethods)
        {
            if (!strcmp(entry.name, "animscripted") || !strcmp(entry.name, "animrelative")
                || !strcmp(entry.name, "stopanimscripted"))
                continue;
            if (!strcmp(*pName, entry.name))
                return entry.method;
        }
#if defined(KISAK_T4_ACTOR_RUNTIME)
        if (!strcmp(*pName, "isfiringturret"))
            return T4Coop_IsFiringTurret;
        if (!strcmp(*pName, "getturrettarget"))
            return IW3Campaign_GetTurretTarget;
        if (!strcmp(*pName, "updateplayersightaccuracy"))
            return IW3Campaign_UpdatePlayerSightAccuracy;
        if (!strcmp(*pName, "checkcoverexitposwithpath"))
            return IW3Campaign_CheckCoverExitPosWithPath;
        if (!strcmp(*pName, "setproneanimnodes"))
            return IW3Campaign_SetProneAnimNodes;
        if (!strcmp(*pName, "enterprone"))
            return IW3Campaign_EnterProne;
        if (!strcmp(*pName, "exitprone"))
            return IW3Campaign_ExitProne;
        if (!strcmp(*pName, "updateprone"))
            return IW3Campaign_UpdateProne;
        if (!strcmp(*pName, "getturret"))
            return IW3Campaign_GetTurret;
        if (!strcmp(*pName, "startfiring"))
            return IW3Campaign_StartFiring;
        if (!strcmp(*pName, "stopfiring"))
            return IW3Campaign_StopFiring;
        if (!strcmp(*pName, "animscripted"))
            return JSG_AnimScripted;
        if (!strcmp(*pName, "stopanimscripted"))
            return JSG_StopAnimScripted;
        if (!strcmp(*pName, "startscriptedanim"))
            return JSG_StartScriptedAnim;
        if (!strcmp(*pName, "trackscriptstate"))
            return T4Coop_TrackScriptState;
        if (!strcmp(*pName, "useturret"))
            return IW3Campaign_UseTurret;
        if (!strcmp(*pName, "stopuseturret"))
            return IW3Campaign_StopUseTurret;
        if (!strcmp(*pName, "maketurretusable"))
            return IW3Campaign_MakeTurretUsable;
        if (!strcmp(*pName, "maketurretunusable"))
            return IW3Campaign_MakeTurretUnusable;
        if (!strcmp(*pName, "makeusable"))
            return IW4Campaign_MakeUsable;
        if (!strcmp(*pName, "makeunusable"))
            return IW4Campaign_MakeUnusable;
        if (!strcmp(*pName, "setdefaultdroppitch"))
            return IW3Campaign_SetDefaultDropPitch;
        if (!strcmp(*pName, "restoredefaultdroppitch"))
            return IW3Campaign_RestoreDefaultDropPitch;
        if (!strcmp(*pName, "settargetentity"))
            return IW3Campaign_SetTurretTargetEntity;
        if (!strcmp(*pName, "setturrettargetent"))
            return IW3Campaign_SetTurretTargetEntity;
        if (!strcmp(*pName, "shootturret"))
            return Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname"))
                ? IW3Campaign_ShootTurret : T4Coop_ShootTurret;
        if (!strcmp(*pName, "clearturrettarget"))
            return IW3Campaign_ClearTurretTarget;
        if (!strcmp(*pName, "findbestcovernode"))
            return IW3Campaign_FindBestCoverNode;
        if (!strcmp(*pName, "usecovernode"))
            return IW3Campaign_UseCoverNode;
        if (!strcmp(*pName, "setengagementmindist"))
            return IW3Campaign_SetEngagementMinDist;
        if (!strcmp(*pName, "setengagementmaxdist"))
            return IW3Campaign_SetEngagementMaxDist;
        if (!strcmp(*pName, "isingoal"))
            return ActorCmd_IsInGoal;
        if (!strcmp(*pName, "canuseturret"))
            return IW3Campaign_CanUseTurret;
        // CoD4's shared combat scripts call native actor methods such as
        // cansee(). The MP actor runtime has the matching CoD4 handlers; keep
        // them available only while a CoD4 campaign map is hosted here.
        if (const auto actorMethod = Actor_GetMethod(pName))
            return actorMethod;
#endif
    }
    if (DB_IsT4CoopSession())
    {
#if defined(KISAK_T4_ACTOR_RUNTIME)
        if (!strcmp(*pName, "getoccupantseat"))
            return T4Coop_GetOccupantSeat;
        if (!strcmp(*pName, "getvehoccupants"))
            return T4Coop_GetVehicleOccupants;
        if (!strcmp(*pName, "sethealthpercent"))
            return T4Coop_SetVehicleHealthPercent;
        if (!strcmp(*pName, "animrelative"))
            return IW3Campaign_AnimRelative;
        if (!strcmp(*pName, "useturret"))
            return IW3Campaign_UseTurret;
        if (!strcmp(*pName, "stopuseturret"))
            return IW3Campaign_StopUseTurret;
        if (!strcmp(*pName, "canuseturret"))
            return IW3Campaign_CanUseTurret;
        // T4 campaign scripts call these native actor commands from the
        // shared stop/cover_prone state machines. The earlier registrations
        // above are limited to IW3 campaign maps or the human-actor
        // capability; route the retail T4 co-op case here as well so these
        // calls do not fall through to the missing-method trap.
        if (!strcmp(*pName, "setproneanimnodes"))
            return IW3Campaign_SetProneAnimNodes;
        if (!strcmp(*pName, "enterprone"))
            return IW3Campaign_EnterProne;
        if (!strcmp(*pName, "exitprone"))
            return IW3Campaign_ExitProne;
        if (!strcmp(*pName, "updateprone"))
            return IW3Campaign_UpdateProne;
        if (!strcmp(*pName, "getturret"))
            return IW3Campaign_GetTurret;
        if (!strcmp(*pName, "checkcoverexitposwithpath"))
            return IW3Campaign_CheckCoverExitPosWithPath;
        if (!strcmp(*pName, "magicgrenade"))
            return IW3Campaign_MagicGrenade;
        if (!strcmp(*pName, "magicgrenademanual"))
            return IW3Campaign_MagicGrenadeManual;
        if (!strcmp(*pName, "magicgrenadetype"))
            return T4Coop_MagicGrenadeType;
#endif
        if (!strcmp(*pName, "setenginevolume") || !strcmp(*pName, "getenginevolume"))
            return CampaignVehicle_GetMethod(pName);
        for (const auto &entry : s_t4AnimMethods)
            if (!strcmp(*pName, entry.name))
                return entry.method;
#if defined(KISAK_T4_ACTOR_RUNTIME)
        for (const T4ActorMethod &entry : s_t4ActorMethods)
            if (!strcmp(*pName, entry.name))
                return entry.handler;
        if (!strcmp(*pName, "updateplayersightaccuracy"))
            return IW3Campaign_UpdatePlayerSightAccuracy;
#endif
#if defined(KISAK_T4_ACTOR_RUNTIME)
        if (const auto actorMethod = Actor_GetMethod(pName))
            return actorMethod;
#endif
        for (const T4MissingActorMethod &missing : s_t4MissingActorMethods)
            if (!strcmp(*pName, missing.name))
                return missing.handler;
    }
#if defined(KISAK_UNIFIED_T5_PROVIDER)
    // T5 _flashgrenades queries a vehicle's requested rider slot. This is the
    // inverse of the T4 getoccupantseat helper above and resolves through the
    // live shared vehicle rider-slot table; it is intentionally unavailable
    // outside a T5 world until a T5 vehicle-data adapter exists.
    if (JSG_T5IsGameplayWorld() && !strcmp(*pName, "getseatoccupant"))
        return T5Native_GetSeatOccupant;
#endif
    // WaW frequently calls shared GSC helpers with entity-method syntax
    // (for example, self player_flag_wait(...)). Keep those as real script
    // method calls so their function frames can use wait/notify semantics.
    // Bind only names that are absent from the current script/include graph
    // to the explicit missing-engine-method trap.
    if (T4Coop_CanLinkMissingScriptSymbol() && !T4Coop_IsFunctionDeclaredInCurrentScriptGraph(*pName))
    {
        T4Coop_ReportUnimplementedScriptSymbol("method", *pName);
        return T4Coop_UnlinkedScriptMethod;
    }
    return nullptr;
}

void __cdecl GScr_Shutdown()
{
    if (level.cachedTagMat.name)
        Scr_SetString(&level.cachedTagMat.name, 0);
}
