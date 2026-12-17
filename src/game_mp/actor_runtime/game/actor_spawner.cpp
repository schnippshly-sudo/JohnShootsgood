#include "actor_spawner.h"
#include <database/db_t4_oat_adapter.h>
#include <qcommon/qcommon.h>
#include <game_mp/g_main_mp.h>
#include <script/scr_stringlist.h>
#include "../game_mp/g_active_mp.h"
#include <script/scr_vm.h>
#include <game_mp/g_utils_mp.h>
#include "../game_mp/g_spawn_mp.h"
#include "../game_mp/actor_mp.h"
#include "actor_events.h"
#include "actor_senses.h"
#include "actor_animapi.h"
#include <script/scr_const.h>
#include <server/sv_world.h>
#include <server_mp/server_mp.h>
#include <qcommon/cmd.h>
#include <cmath>
#include <universal/com_files.h>

namespace
{
enum class SpawnResult { None, Visibility, Occupancy, Disabled, Exhausted, Allocation, Success };

struct SpawnEvent
{
    const char *kind;
    int time;
    int entity;
    int remaining;
};

struct SpawnRecord
{
    unsigned generation;
    int authoredCount;
    int scaledAllowance;
    int concurrency;
    bool eligible;
    SpawnResult result;
    int blocker;
    unsigned visibility, occupancy, success, allocation;
    bool pending;
    int useCount;
    char name[48];
    SpawnEvent events[12];
    unsigned eventCount;
};

SpawnRecord spawnRecords[MAX_GENTITIES];
unsigned spawnGeneration;
unsigned peakHostiles;
unsigned peakFriendlies;
int campaignFloodAndSecureSpawnHandle;
int campaignAddToWaveSpawnerHandle;

struct SpawnChild
{
    unsigned sourceGeneration;
    int useCount;
};

SpawnChild spawnChildren[MAX_GENTITIES];

struct SpawnGroup
{
    char name[64];
    int sources;
    int actors;
};

SpawnGroup spawnGroups[128];

void RecordSpawnEvent(SpawnRecord &record, const char *kind, int entity, int remaining)
{
    record.events[record.eventCount++ % ARRAY_COUNT(record.events)] = {kind, level.time, entity, remaining};
}

void RecordSpawn(gentity_s *source, SpawnResult result, int blocker = -1)
{
    auto &record = spawnRecords[source->s.number];
    if (record.result != result || record.blocker != blocker)
    {
        static const char *resultNames[] = {"none", "visibility", "occupancy", "disabled", "exhausted", "allocation", "success"};
        RecordSpawnEvent(record, resultNames[static_cast<int>(result)], blocker, source->count);
    }
    record.result = result;
    record.blocker = blocker;
    record.visibility += result == SpawnResult::Visibility;
    record.occupancy += result == SpawnResult::Occupancy;
    record.success += result == SpawnResult::Success;
    record.allocation += result == SpawnResult::Allocation;
}

void UpdateCampaignPopulationPeaks()
{
    unsigned hostiles = 0, friendlies = 0;
    for (int i = 0; i < level.num_entities; ++i)
    {
        const auto &ent = g_entities[i];
        if (!ent.r.inuse || !ent.actor || !ent.sentient || ent.health <= 0)
            continue;
        hostiles += ent.sentient->eTeam == TEAM_AXIS;
        friendlies += ent.sentient->eTeam == TEAM_ALLIES;
    }
    if (hostiles > peakHostiles)
        peakHostiles = hostiles;
    if (friendlies > peakFriendlies)
        peakFriendlies = friendlies;
}
}

bool CampaignSpawnParticipant(int slot)
{
    if (slot < 0 || slot >= level.maxclients)
        return false;
    const auto &ent = g_entities[slot];
    return svs.clients && svs.clients[slot].header.state == CS_ACTIVE
        && ent.r.inuse && ent.r.linked && ent.client && ent.sentient
        && ent.client->sess.connected == CON_CONNECTED
        && ent.client->sess.sessionState == SESS_STATE_PLAYING
        && ent.client->ps.pm_type < PM_DEAD && ent.health > 0
        && ent.sentient->eTeam == TEAM_ALLIES;
}

bool CampaignSpawnIsSource(const gentity_s *source)
{
    const auto &record = spawnRecords[source->s.number];
    return source->r.inuse && record.generation && record.useCount == source->useCount;
}

void CampaignSpawnRegisterSource(gentity_s *source, int authoredCount, bool eligible)
{
    auto &record = spawnRecords[source->s.number];
    memset(&record, 0, sizeof(record));
    record.generation = ++spawnGeneration;
    record.authoredCount = authoredCount;
    record.scaledAllowance = source->count;
    record.concurrency = eligible ? Dvar_GetInt("jsg_campaign_enemy_concurrency_scale") : 1;
    record.eligible = eligible;
    record.result = SpawnResult::None;
    record.blocker = -1;
    record.useCount = source->useCount;
    if (source->targetname)
        I_strncpyz(spawnRecords[source->s.number].name, SL_ConvertToString(source->targetname, SCRIPTINSTANCE_SERVER), sizeof(SpawnRecord::name));
}

bool CampaignSpawnShouldRetry(gentity_s *source)
{
    if (!CampaignSpawnIsSource(source) || !source->count)
        return false;
    const auto result = spawnRecords[source->s.number].result;
    return result == SpawnResult::Visibility || result == SpawnResult::Occupancy;
}

bool CampaignSpawnSetPending(gentity_s *source, bool pending)
{
    if (!CampaignSpawnIsSource(source))
        return false;
    auto &record = spawnRecords[source->s.number];
    if (pending && record.pending)
        return false;
    if (record.pending != pending)
        RecordSpawnEvent(record, pending ? "request" : (record.result == SpawnResult::Success ? "completed" : "request ended"), -1, source->count);
    record.pending = pending;
    return true;
}

void CampaignSpawnRecordFree(gentity_s *ent)
{
    if (CampaignSpawnIsSource(ent))
    {
        auto &record = spawnRecords[ent->s.number];
        RecordSpawnEvent(record, record.pending ? "source deleted while pending" : "source deleted", ent->s.number, ent->count);
        record.pending = false;
    }

    const auto &child = spawnChildren[ent->s.number];
    if (!child.sourceGeneration || child.useCount != ent->useCount)
        return;
    for (auto &record : spawnRecords)
        if (record.generation == child.sourceGeneration)
        {
            RecordSpawnEvent(record, ent->health > 0 ? "living descendant removed" : "dead descendant removed", ent->s.number, -1);
            break;
        }
}

void CampaignSpawnSetLifecycleHandles(int floodAndSecureSpawn, int addToWaveSpawner)
{
    campaignFloodAndSecureSpawnHandle = floodAndSecureSpawn;
    campaignAddToWaveSpawnerHandle = addToWaveSpawner;
}

void CampaignSpawnInitializeDescendant(gentity_s *source, gentity_s *actor)
{
    if (!DB_IsIW3CampaignSession() || !CampaignSpawnIsSource(source) || !actor
        || !actor->r.inuse || !actor->actor || !spawnRecords[source->s.number].eligible)
        return;

    // Match the authored flood-and-secure per-actor hooks: the actor owns its
    // movement/death thread, while the source owns the wave-accounting thread.
    // These are actor-local threads; no mission entrypoint or unique event is
    // started for a descendant.
    if (campaignFloodAndSecureSpawnHandle)
    {
        Scr_AddEntity(source, SCRIPTINSTANCE_SERVER);
        Scr_ExecEntThread(actor, campaignFloodAndSecureSpawnHandle, 1);
    }
    if (campaignAddToWaveSpawnerHandle)
    {
        Scr_AddEntity(actor, SCRIPTINSTANCE_SERVER);
        Scr_ExecEntThread(source, campaignAddToWaveSpawnerHandle, 1);
    }
    RecordSpawnEvent(spawnRecords[source->s.number],
        campaignFloodAndSecureSpawnHandle && campaignAddToWaveSpawnerHandle
            ? "descendant GSC behavior started" : "descendant GSC behavior unavailable",
        actor->s.number, source->count);
}

void CampaignSpawnResetGroups()
{
    memset(spawnGroups, 0, sizeof(spawnGroups));
    memset(spawnRecords, 0, sizeof(spawnRecords));
    memset(spawnChildren, 0, sizeof(spawnChildren));
    peakHostiles = 0;
    peakFriendlies = 0;
}

void CampaignSpawnGroupState(const char *name, int sources, int actors)
{
    for (auto &group : spawnGroups)
    {
        if (*group.name && I_stricmp(group.name, name))
            continue;
        I_strncpyz(group.name, name, sizeof(group.name));
        group.sources = sources;
        group.actors = actors;
        return;
    }
}

void CampaignSpawnReport_f()
{
    if (!DB_IsIW3CampaignSession() && !DB_IsT4CoopSession() && !DB_IsIW4CampaignSession())
    {
        Com_Printf(18, "ai_spawnreport is available in supported CoD4, WaW, and MW2 campaign sessions.\n");
        return;
    }

    const char *filter = Cmd_Argv(1);
    const bool groupFilter = !I_stricmp(filter, "group");
    const bool actorFilter = !I_stricmp(filter, "actors");
    const char *groupName = Cmd_Argv(2);
    if (groupFilter)
    {
        for (const auto &group : spawnGroups)
            if (*group.name && (!*groupName || !I_stricmp(groupName, group.name)))
                Com_Printf(18, "group %s spawnercount=%d aicount=%d clear=%d\n",
                    group.name, group.sources, group.actors, !group.sources && !group.actors);
    }

    if (*filter && !groupFilter && !actorFilter)
    {
        for (int i = level.maxclients; i < level.num_entities; ++i)
        {
            const auto &record = spawnRecords[i];
            if (!record.generation || (I_stricmp(filter, record.name) && I_stricmp(filter, va("%d", i))))
                continue;
            const unsigned start = record.eventCount > ARRAY_COUNT(record.events)
                ? record.eventCount - ARRAY_COUNT(record.events) : 0;
            for (unsigned j = start; j < record.eventCount; ++j)
            {
                const auto &event = record.events[j % ARRAY_COUNT(record.events)];
                Com_Printf(18, "spawn history %s %d/%u time=%d %s entity=%d remaining=%d\n",
                    record.name, i, record.generation, event.time, event.kind, event.entity, event.remaining);
            }
        }
    }

    unsigned livingBySource[MAX_GENTITIES]{};
    unsigned livingDescendants = 0;
    for (int i = level.maxclients; i < level.num_entities && i < MAX_GENTITIES; ++i)
    {
        const auto &ent = g_entities[i];
        const auto &child = spawnChildren[i];
        if (ent.r.inuse && ent.actor && ent.health > 0 && child.useCount == ent.useCount && child.sourceGeneration)
        {
            ++livingDescendants;
            for (int source = level.maxclients; source < level.num_entities; ++source)
                if (spawnRecords[source].generation == child.sourceGeneration)
                {
                    ++livingBySource[source];
                    break;
                }
        }
    }
    unsigned entities = 0, allies = 0, axis = 0, neutral = 0, corpses = 0, sources = 0, sentients = 0;
    unsigned eligibleTemplates = 0, descendantGscStarted = 0, descendantGscUnavailable = 0;
    unsigned hostilesBelowWorld = 0;
    float lowestHostileZ = 1000000.0f;
    for (int i = 0; i < level.maxclients; ++i)
        if (CampaignSpawnParticipant(i))
            Com_Printf(18, "campaign participant slot %d\n", i);
    for (int i = 0; i < MAX_SENTIENTS; ++i)
        sentients += level.sentients[i].inuse != 0;

    for (int i = 0; i < level.num_entities; ++i)
    {
        auto &ent = g_entities[i];
        if (!ent.r.inuse)
            continue;
        ++entities;
        if (ent.actor && ent.sentient && ent.health > 0)
        {
            allies += ent.sentient->eTeam == TEAM_ALLIES;
            axis += ent.sentient->eTeam == TEAM_AXIS;
            neutral += ent.sentient->eTeam != TEAM_ALLIES && ent.sentient->eTeam != TEAM_AXIS;
            if (ent.sentient->eTeam == TEAM_AXIS)
            {
                if (ent.r.currentOrigin[2] < lowestHostileZ)
                    lowestHostileZ = ent.r.currentOrigin[2];
                hostilesBelowWorld += ent.r.currentOrigin[2] < -128.0f;
            }
            if (actorFilter)
            {
                const gentity_s *target = Actor_GetTargetEntity(ent.actor);
                int descendantSource = -1;
                const auto &child = spawnChildren[i];
                if (child.sourceGeneration && child.useCount == ent.useCount)
                    for (int source = level.maxclients; source < level.num_entities && source < MAX_GENTITIES; ++source)
                        if (spawnRecords[source].generation == child.sourceGeneration)
                        {
                            descendantSource = source;
                            break;
                        }
                Com_Printf(18, "actor %d team=%d health=%d target=%d lastShotTime=%d descendantSource=%d origin=(%.1f %.1f %.1f)\n",
                    i, ent.sentient->eTeam, ent.health, target ? target->s.number : -1, ent.actor->lastShotTime, descendantSource,
                    ent.r.currentOrigin[0], ent.r.currentOrigin[1], ent.r.currentOrigin[2]);
            }
        }
        corpses += ent.s.eType == ET_T4_ACTOR_CORPSE;
        if (!CampaignSpawnIsSource(&ent))
            continue;
        ++sources;
        const auto &record = spawnRecords[i];
        eligibleTemplates += record.eligible;
        for (unsigned eventIndex = 0; eventIndex < record.eventCount && eventIndex < ARRAY_COUNT(record.events); ++eventIndex)
        {
            const auto *kind = record.events[eventIndex].kind;
            descendantGscStarted += kind && !I_stricmp(kind, "descendant GSC behavior started");
            descendantGscUnavailable += kind && !I_stricmp(kind, "descendant GSC behavior unavailable");
        }
        const char *name = ent.targetname ? SL_ConvertToString(ent.targetname, SCRIPTINSTANCE_SERVER) : "";
        if (groupFilter || actorFilter)
            continue;
        if (*filter ? (I_stricmp(filter, name) && I_stricmp(filter, va("%d", i))) : !record.pending)
            continue;
        static const char *results[] = {"none", "visibility", "occupancy", "disabled", "exhausted", "allocation", "success"};
        Com_Printf(18, "source %d/%u %s authored=%d allowance=%d concurrency=%d remaining=%d pending=%d spawned=%u living=%u LOS=%u occupied=%u allocation=%u last=%s blocker=%d\n",
            i, record.generation, name, record.authoredCount, record.scaledAllowance, record.concurrency, ent.count, record.pending && ent.count, record.success, livingBySource[i], record.visibility,
            record.occupancy, record.allocation, results[static_cast<int>(record.result)], record.blocker);
    }
    if (axis > peakHostiles)
        peakHostiles = axis;
    if (allies > peakFriendlies)
        peakFriendlies = allies;
    unsigned actorsInUse = 0;
    for (int i = 0; i < MAX_ACTORS; ++i)
        actorsInUse += level.actors && level.actors[i].inuse;
    const int countScale = DB_IsIW3CampaignSession() ? Dvar_GetInt("jsg_campaign_enemy_count_scale") : 1;
    const int concurrencyScale = DB_IsIW3CampaignSession() ? Dvar_GetInt("jsg_campaign_enemy_concurrency_scale") : 1;
    Com_Printf(18, "entities=%u/%d sentients=%u/%d actors=%u/%d living hostile=%u peak=%u friendly=%u peak=%u neutral=%u corpses=%u templates=%u eligibleTemplates=%u trackedActors=%u descendantThreads=%u threadUnavailable=%u hostileMinZ=%.1f belowWorld=%u scales=%d/%d\n",
        entities, Com_EntityAllocationLimit(), sentients, MAX_SENTIENTS, actorsInUse, MAX_ACTORS, axis, peakHostiles, allies, peakFriendlies,
        neutral, corpses, sources, eligibleTemplates, livingDescendants, descendantGscStarted, descendantGscUnavailable,
        axis ? lowestHostileZ : 0.0f, hostilesBelowWorld, countScale, concurrencyScale);
}
const float g_vSpawnCheckPoints[11][3] =
{
  { 0.5, 0.5, 0.80000001 },
  { 0.5, 0.5, 0.5 },
  { 0.5, 0.5, 0.2 },
  { 0.0, 0.0, 1.0 },
  { 0.0, 1.0, 1.0 },
  { 1.0, 1.0, 1.0 },
  { 1.0, 0.0, 1.0 },
  { 1.0, 0.0, 0.0 },
  { 1.0, 1.0, 0.0 },
  { 0.0, 1.0, 0.0 },
  { 0.0, 0.0, 0.0 }
};


static int SpawnOccupant(gentity_s *spot)
{
    int entityList[1025]; // [esp+8h] [ebp-1028h] BYREF
    float mins[3]; // [esp+100Ch] [ebp-24h] BYREF
    gentity_s *v4; // [esp+1018h] [ebp-18h]
    float maxs[3]; // [esp+101Ch] [ebp-14h] BYREF
    int v6; // [esp+1028h] [ebp-8h]
    int i; // [esp+102Ch] [ebp-4h]

    mins[0] = spot->r.currentOrigin[0] + -15.0;
    mins[1] = spot->r.currentOrigin[1] + -15.0;
    mins[2] = spot->r.currentOrigin[2] + 0.0;
    maxs[0] = spot->r.currentOrigin[0] + 15.0;
    maxs[1] = spot->r.currentOrigin[1] + 15.0;
    maxs[2] = spot->r.currentOrigin[2] + 70.0;
    v6 = CM_AreaEntities(mins, maxs, entityList, 1024, 0x2008000);
    for ( i = 0; i < v6; ++i )
    {
        v4 = &g_entities[entityList[i]];
        if (v4->client)
        {
            const int clientNum = v4->s.number;
            // A connecting or spectator client can still own a linked entity
            // with a default non-dead pm_type. It must not block campaign
            // spawners until that slot is an active in-game participant.
            if (clientNum >= 0 && clientNum < level.maxclients && svs.clients
                && svs.clients[clientNum].header.state == CS_ACTIVE
                && v4->client->sess.connected == CON_CONNECTED
                && v4->client->sess.sessionState == SESS_STATE_PLAYING
                && v4->client->ps.pm_type < 9)
                return entityList[i];
        }
        if ( v4->actor && v4->health > 0 )
            return entityList[i];
    }
    return -1;
}

int __cdecl SpotWouldTelefrag(gentity_s *spot)
{
    return SpawnOccupant(spot) >= 0;
}

int __cdecl PointCouldSeeSpawn(const float *vEyePos, const float *vSpawnPos, int iIgnoreEnt1, int iIgnoreEnt2)
{
    float fDistSqrd; // [esp+28h] [ebp-24h]
    unsigned int i; // [esp+2Ch] [ebp-20h]
    float vCheckPos[3]; // [esp+30h] [ebp-1Ch] BYREF
    int hitNum; // [esp+3Ch] [ebp-10h] BYREF
    float vDelta[3]; // [esp+40h] [ebp-Ch]

    //col_context_t::col_context_t(&context);
    vDelta[0] = *vEyePos - *vSpawnPos;
    vDelta[1] = vEyePos[1] - vSpawnPos[1];
    vDelta[2] = vEyePos[2] - vSpawnPos[2];
    fDistSqrd = (float)((float)(vDelta[0] * vDelta[0]) + (float)(vDelta[1] * vDelta[1])) + (float)(vDelta[2] * vDelta[2]);
    if ( (float)(fDistSqrd * 1.0) > level.fFogOpaqueDistSqrd )
        return 0;
    for ( i = 0; i < 0xB; ++i )
    {
        vCheckPos[0] = (float)(*vSpawnPos + -15.0) + (float)((float)(15.0 - -15.0) * (float)g_vSpawnCheckPoints[i][0]);
        vCheckPos[1] = (float)(vSpawnPos[1] + -15.0) + (float)((float)(15.0 - -15.0) * (float)g_vSpawnCheckPoints[i][1]);
        const float actorHeight = DB_IsT4CoopSession() ? t4ActorMaxs[2] : actorMaxs[2];
        vCheckPos[2] = vSpawnPos[2] + actorHeight * g_vSpawnCheckPoints[i][2];
        SV_SightTrace(&hitNum, vEyePos, vec3_origin, vec3_origin, vCheckPos, iIgnoreEnt1, iIgnoreEnt2, 6145);
        if ( !hitNum )
            return 1;
    }
    return 0;
}

static gentity_s *SpawnActorSingle(gentity_s *ent, unsigned int targetname, enumForceSpawn forceSpawn, int getEnemyInfo, bool notifySource)
{
    const char *v5; // [esp+18h] [ebp-38h]
    const char *v6; // [esp+1Ch] [ebp-34h]
    const char *v7; // [esp+20h] [ebp-30h]
    int clientNum; // [esp+24h] [ebp-2Ch]
    actor_s *pSelf; // [esp+28h] [ebp-28h]
    actor_s *pActor; // [esp+2Ch] [ebp-24h]
    sentient_s *pEnemy; // [esp+30h] [ebp-20h]
    gentity_s *spawn; // [esp+34h] [ebp-1Ch]
    float vEyePos[3]; // [esp+38h] [ebp-18h] BYREF
    unsigned int i; // [esp+44h] [ebp-Ch]
    team_t eTeam; // [esp+48h] [ebp-8h]
    gentity_s *player; // [esp+4Ch] [ebp-4h]

    if ( ai_disableSpawn->current.enabled )
    {
        RecordSpawn(ent, SpawnResult::Disabled);
        Com_DPrintf(18, "Attempted spawn prevented by ai_disableSpawn.\n");
        return 0;
    }
    if ( !ent->count )
    {
        RecordSpawn(ent, SpawnResult::Exhausted);
        const char *spawnName;
        if ( ent->targetname )
            spawnName = SL_ConvertToString(ent->targetname, SCRIPTINSTANCE_SERVER);
        else
            spawnName = "<unnamed>";
        Com_DPrintf(18, "^3Warning: SpawnActor( %s ) failed due to 0 count.\n", spawnName);
        return 0;
    }
    if ( forceSpawn == CHECK_SPAWN )
    {
        const int occupant = SpawnOccupant(ent);
        if (occupant >= 0)
        {
            RecordSpawn(ent, SpawnResult::Occupancy, occupant);
            if ( ent->targetname )
                v7 = SL_ConvertToString(ent->targetname, SCRIPTINSTANCE_SERVER);
            else
                v7 = "<unnamed>";
            Com_DPrintf(
                18,
                "^3couldn't spawn from %s because spawnpoint (%7.3f %7.3f %7.3f) would telefrag\n",
                v7,
                ent->r.currentOrigin[0],
                ent->r.currentOrigin[1],
                ent->r.currentOrigin[2]);
            return 0;
        }
        // SP permits authored actors to spawn during initial level loading
        // even when the player can see their origin. The campaign main is
        // deferred until ClientBegin in this MP runtime, so carry the same
        // loading state across that first script pass.
        if (level.campaignLoading == IW3_CAMPAIGN_LOADING_LEVEL)
            goto spawn;
        for ( clientNum = 0; clientNum < level.maxclients; ++clientNum )
        {
            if ((DB_IsIW3CampaignSession() || DB_IsT4CoopSession())
                && !CampaignSpawnParticipant(clientNum))
                continue;
            player = G_GetPlayer(clientNum);
            if ( !player )
                Scr_Error("Attempt to spawn actor before player setup.", 0);
            if ( player->sentient )
            {
                if ( player->sentient->eTeam == TEAM_ALLIES )
                {
                    Sentient_GetEyePosition(player->sentient, vEyePos);
                    if ( PointCouldSeeSpawn(vEyePos, ent->r.currentOrigin, player->s.number, ent->s.number) )
                    {
                        RecordSpawn(ent, SpawnResult::Visibility, clientNum);
                        if ( ent->targetname )
                            v6 = SL_ConvertToString(ent->targetname, SCRIPTINSTANCE_SERVER);
                        else
                            v6 = "<unnamed>";
                        Com_DPrintf(
                            18,
                            "^3couldn't spawn from %s because player can see spawnpoint (%7.3f %7.3f %7.3f)\n",
                            v6,
                            ent->r.currentOrigin[0],
                            ent->r.currentOrigin[1],
                            ent->r.currentOrigin[2]);
                        return 0;
                    }
                }
            }
        }
    }
spawn:
    spawn = G_Spawn();
    G_DuplicateEntityFields(spawn, ent);
    G_DuplicateScriptFields(spawn, ent);
    Scr_SetString(&spawn->targetname, targetname, SCRIPTINSTANCE_SERVER);
    spawn->spawnflags &= ~1u;
    if ( SP_actor(spawn, 0) )
    {
        if ( !spawn->actor
            && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game\\actor_spawner.cpp", 211, 0, "%s", "spawn->actor") )
        {
            __debugbreak();
        }
        pSelf = spawn->actor;
        // The aitype main assigns the team and species used by enemy memory.
        const auto spawnUseCount = spawn->useCount;
        Actor_FinishSpawning(pSelf);
        if (!spawn->r.inuse || spawn->useCount != spawnUseCount || spawn->actor != pSelf)
            return nullptr;

        if ( (ent->spawnflags & 8) != 0 )
        {
            for ( pEnemy = Sentient_FirstSentient(-1); pEnemy; pEnemy = Sentient_NextSentient(pEnemy, -1) )
                Actor_GetPerfectInfo(spawn->actor, pEnemy);
        }
        if ( getEnemyInfo )
        {
            eTeam = spawn->sentient->eTeam;
            for ( pActor = Actor_FirstActor(1 << eTeam); pActor; pActor = Actor_NextActor(pActor, 1 << eTeam) )
            {
                if ( pSelf != pActor )
                {
                    for ( i = 0; i < MAX_SENTIENTS; ++i )
                        SentientInfo_Copy(pSelf, pActor, i);
                }
            }
        }
        Actor_UpdateSight(pSelf);
        Actor_UpdateThreat(pSelf);
        Actor_InitAnimScript(spawn->actor);
        UpdateCampaignPopulationPeaks();
        if (notifySource)
        {
            Scr_AddEntity(spawn, SCRIPTINSTANCE_SERVER);
            Scr_Notify(ent, actor_scr_const.spawned, 1u);
        }
        if ( ent->count > 0 )
            --ent->count;
        spawnChildren[spawn->s.number] = {spawnRecords[ent->s.number].generation, spawn->useCount};
        RecordSpawn(ent, SpawnResult::Success, spawn->s.number);
        return spawn;
    }
    else
    {
        RecordSpawn(ent, SpawnResult::Allocation);
        if ( ent->targetname )
        {
            v5 = SL_ConvertToString(ent->targetname, SCRIPTINSTANCE_SERVER);
            Com_DPrintf(18, "^3couldn't spawn from %s because there are no free actors\n", v5);
        }
        else
        {
            Com_DPrintf(18, "^3couldn't spawn from %s because there are no free actors\n", "<unnamed>");
        }
        return 0;
    }
}

static unsigned CampaignSpawnLivingDescendants(const gentity_s *source)
{
    if (!CampaignSpawnIsSource(source))
        return 0;
    const unsigned generation = spawnRecords[source->s.number].generation;
    unsigned living = 0;
    for (int i = level.maxclients; i < level.num_entities; ++i)
    {
        const auto &ent = g_entities[i];
        const auto &child = spawnChildren[i];
        living += ent.r.inuse && ent.actor && ent.health > 0
            && child.sourceGeneration == generation && child.useCount == ent.useCount;
    }
    return living;
}

gentity_s *__cdecl SpawnActor(gentity_s *ent, unsigned int targetname, enumForceSpawn forceSpawn, int getEnemyInfo)
{
    gentity_s *first = SpawnActorSingle(ent, targetname, forceSpawn, getEnemyInfo, true);
    if (!first || !DB_IsIW3CampaignSession()
        || !CampaignSpawnIsSource(ent) || !spawnRecords[ent->s.number].eligible)
        return first;

    const int configuredConcurrency = spawnRecords[ent->s.number].concurrency;
    const unsigned concurrency = static_cast<unsigned>(configuredConcurrency > 1 ? configuredConcurrency : 1);
    unsigned living = CampaignSpawnLivingDescendants(ent);
    const float originalOrigin[3] = {ent->r.currentOrigin[0], ent->r.currentOrigin[1], ent->r.currentOrigin[2]};
    // Reuse the nearest available authored hostile spawn locations in this
    // encounter neighborhood. Every placement still goes through the normal
    // visibility and occupancy checks; no synthetic offset is introduced.
    bool tried[MAX_GENTITIES]{};
    constexpr float maxPlacementDistanceSq = 1024.0f * 1024.0f;
    while (living < concurrency && ent->count > 0)
    {
        int candidate = -1;
        float candidateDistanceSq = maxPlacementDistanceSq;
        for (int i = level.maxclients; i < level.num_entities && i < MAX_GENTITIES; ++i)
        {
            const auto &placement = g_entities[i];
            if (tried[i] || &placement == ent || !CampaignSpawnIsSource(&placement)
                || !spawnRecords[i].eligible || !placement.r.inuse)
                continue;
            const float dx = placement.r.currentOrigin[0] - originalOrigin[0];
            const float dy = placement.r.currentOrigin[1] - originalOrigin[1];
            const float dz = placement.r.currentOrigin[2] - originalOrigin[2];
            const float distanceSq = dx * dx + dy * dy + dz * dz;
            if (distanceSq < candidateDistanceSq)
            {
                candidate = i;
                candidateDistanceSq = distanceSq;
            }
        }
        if (candidate < 0)
            break;

        tried[candidate] = true;
        G_SetOrigin(ent, g_entities[candidate].r.currentOrigin);
        gentity_s *descendant = SpawnActorSingle(ent, targetname, CHECK_SPAWN, getEnemyInfo, false);
        if (descendant)
        {
            CampaignSpawnInitializeDescendant(ent, descendant);
            living = CampaignSpawnLivingDescendants(ent);
        }
    }
    G_SetOrigin(ent, originalOrigin);
    return first;
}

void __cdecl G_DropActorSpawnersToFloor()
{
    unsigned int v0[1025]; // [esp+20h] [ebp-1018h]
    float v1; // [esp+1024h] [ebp-14h]
    float v2; // [esp+1028h] [ebp-10h]
    float v3; // [esp+102Ch] [ebp-Ch]
    gentity_s *ent; // [esp+1030h] [ebp-8h]
    int i; // [esp+1034h] [ebp-4h]

    for ( i = 0; i < level.num_entities; ++i )
    {
        ent = &level.gentities[i];
        if ( ent->r.inuse )
        {
            v0[i] = ent->r.contents;
            if ( Path_IsDynamicBlockingEntity(ent) )
                ent->r.contents = 0;
        }
    }
    for ( i = 0; i < level.num_entities; ++i )
    {
        ent = &level.gentities[i];
        if ( ent->r.inuse )
        {
            if ( ent->s.eType == ET_T4_ACTOR_SPAWNER )
            {
                v1 = ent->r.currentOrigin[0];
                v2 = ent->r.currentOrigin[1];
                v3 = ent->r.currentOrigin[2];
                if ( Actor_droptofloor(ent) )
                {
                    Com_Printf(18, "^3Spawner at (%g %g %g) is in solid\n", v1, v2, v3);
                    ent->r.svFlags &= ~1u;
                }
            }
        }
    }
    for ( i = 0; i < level.num_entities; ++i )
    {
        ent = &level.gentities[i];
        if ( ent->r.inuse )
            ent->r.contents = v0[i];
    }
}

int __cdecl SP_actor_spawner(gentity_s *pEnt, SpawnVar *spawnVar)
{
    if ( !spawnVar->spawnVarsValid
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\game\\actor_spawner.cpp",
                    324,
                    0,
                    "%s",
                    "spawnVar.spawnVarsValid") )
    {
        __debugbreak();
    }
    // SP defaults an omitted actor-spawner count to one, while preserving an
    // explicitly authored count of zero. The MP parser zero-initializes
    // gentity_s::count, so reconstruct that distinction from the active spawn
    // vars before the spawn point is used.
    if ( !pEnt->count )
    {
        bool countWasAuthored = false;
        for ( int i = 0; i < spawnVar->numSpawnVars; ++i )
        {
            if ( spawnVar->spawnVars[i][0] && !I_stricmp(spawnVar->spawnVars[i][0], "count") )
            {
                countWasAuthored = true;
                break;
            }
        }
        if ( !countWasAuthored )
            pEnt->count = 1;
    }
    const char *actorClass = pEnt->classname
        ? SL_ConvertToString(pEnt->classname, SCRIPTINSTANCE_SERVER) : "";
    bool eligible = DB_IsIW3CampaignSession() && !strncmp(actorClass, "actor_enemy_", 12);
    for (const char *excluded : {"vehicle", "pilot", "gunner", "operator", "driver", "rider", "tank"})
        eligible = eligible && !strstr(actorClass, excluded);
    const int authoredCount = pEnt->count;
    if (eligible && authoredCount > 0)
        pEnt->count = authoredCount * Dvar_GetInt("jsg_campaign_enemy_count_scale");
    CampaignSpawnRegisterSource(pEnt, authoredCount, eligible);
    pEnt->clipmask = 0;
    pEnt->r.contents = 0;
    pEnt->r.svFlags = 1;
    pEnt->s.eType = ET_T4_ACTOR_SPAWNER;
    pEnt->item[0].clipAmmoCount = -1;
    pEnt->item[0].ammoCount = 0;
    return 1;
}

