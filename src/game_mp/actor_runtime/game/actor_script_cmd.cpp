#include "actor_script_cmd.h"
#include <universal/com_files.h>
#include <game_mp/g_main_mp.h>
#include <script/scr_vm.h>
#include <script/scr_evaluate.h>
#include <script/scr_main.h>
#include <script/scr_variable.h>
#include "actor_state.h"
#include "actor_animapi.h"
#include "actor_orientation.h"
#include "../game_mp/actor_mp.h"
#include "actor_aim.h"
#include "../game_mp/g_spawn_mp.h"
#include "actor_exposed.h"
#include "actor_lookat.h"
#include "actor_senses.h"
#include "actor_threat.h"
#include "actor_dvars.h"
#include <game/game_public.h>
#include "actor_navigation.h"
#include "actor_cover_mp.h"
#include "actor_grenade_campaign.h"
#include <game_mp/g_utils_mp.h>
#include <game_mp/t4_path_data.h>
#include <script/scr_const.h>
#include "actor_spawner.h"
#include <script/scr_stringlist.h>
#include <bgame/bg_public.h>
#include <game/bullet.h>
#include <database/db_t4_oat_adapter.h>
#include <server/sv_game.h>
#include <xanim/xmodel.h>
#include "actor_events.h"
#include "actor_dog_exposed.h"
#include "../game_mp/g_combat_mp.h"
#include "g_weapon.h"
#include "../game_mp/g_misc_mp.h"
#include "../game_mp/g_active_mp.h"
#include "g_scr_mover.h"

#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

static unsigned int s_t4ZombieScriptGoalLogCount[MAX_GENTITIES] = {};

static bool ActorCmd_TraceBogBActor(const actor_s *self)
{
    return self && self->ent
        && !I_stricmp(Dvar_GetString("mapname"), "bog_b")
        && ai_debugThreatSelection->current.enabled
        && ai_debugEntIndex->current.integer == self->ent->s.number;
}

bool __cdecl ActorCmd_CheckGrenadeThrowToss(
    actor_s *self, const float *start, const float *target, const char *method, float *velocity)
{
    const float gravity = g_gravity ? g_gravity->current.value : 0.0f;
    if (gravity <= 0.0f)
        return false;

    const float dx = target[0] - start[0];
    const float dy = target[1] - start[1];
    const float dz = target[2] - start[2];
    const float distanceSq = dx * dx + dy * dy + dz * dz;
    if (distanceSq < 1.0f)
        return false;

    float flightTime = 0.0f;
    const float speedLimit = 900.0f;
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

    // Validate the authored ballistic arc through the same MP collision world
    // used by missile simulation. Sample the parabola at fixed intervals and
    // sweep the grenade-sized hull through each segment.
    const float mins[3] = { -1.0f, -1.0f, -1.0f };
    const float maxs[3] = { 1.0f, 1.0f, 1.0f };
    float previous[3] = { start[0], start[1], start[2] };
    constexpr int kArcSegments = 12;
    for (int segment = 1; segment <= kArcSegments; ++segment)
    {
        const float t = flightTime * (static_cast<float>(segment) / kArcSegments);
        float next[3] = {
            start[0] + velocity[0] * t,
            start[1] + velocity[1] * t,
            start[2] + velocity[2] * t - 0.5f * gravity * t * t
        };
        trace_t trace{};
        G_TraceCapsule(&trace, previous, mins, maxs, next, self->ent->s.number, 42004625);
        if (trace.fraction < 1.0f && segment < kArcSegments)
            return false;
        Vec3Copy(next, previous);
    }
    return true;
}

static void __cdecl ActorCmd_CheckGrenadeThrow(scr_entref_t entref)
{
    actor_s *self = Actor_Get(entref);
    if (!self->sentient)
    {
        Scr_Error("checkGrenadeThrow requires an actor sentient.\n");
        return;
    }
    const sentient_s *targetSentient = Actor_GetTargetSentient(self);
    if (!targetSentient || !self->iGrenadeAmmo || self->iGrenadeWeaponIndex == 0
        || self->pGrenade.isDefined())
        return;

    float target[3];
    float targetVelocity[3];
    float stand[3];
    Sentient_GetOrigin(targetSentient, target);
    Sentient_GetVelocity(targetSentient, targetVelocity);
    for (int i = 0; i < 3; ++i)
    {
        target[i] += targetVelocity[i];
        self->vGrenadeTargetPos[i] = target[i];
        stand[i] = self->ent->r.currentOrigin[i];
    }
    self->bGrenadeTargetValid = 1;

    const unsigned int methodId = Scr_GetConstString(1, SCRIPTINSTANCE_SERVER);
    const char *method = SL_ConvertToString(methodId);
    const float randomRange = Scr_GetFloat(2, SCRIPTINSTANCE_SERVER);
    if (!I_stricmp(method, "min energy") || !I_stricmp(method, "min time")
        || !I_stricmp(method, "max time"))
    {
        if (randomRange != 0.0f)
        {
            target[0] = G_flrand(target[0] - randomRange, target[0] + randomRange);
            target[1] = G_flrand(target[1] - randomRange, target[1] + randomRange);
        }

        const WeaponDef *weaponDef = BG_GetWeaponDef(self->iGrenadeWeaponIndex);
        sentient_s *nearby = Sentient_FirstSentient(~(1 << Sentient_EnemyTeam(self->sentient->eTeam)));
        const float safeRadius = weaponDef ? weaponDef->iExplosionRadius * 1.1f : 0.0f;
        for (; nearby; nearby = Sentient_NextSentient(nearby, ~(1 << Sentient_EnemyTeam(self->sentient->eTeam))))
        {
            float friendOrigin[3];
            Sentient_GetOrigin(nearby, friendOrigin);
            const float x = target[0] - friendOrigin[0];
            const float y = target[1] - friendOrigin[1];
            const float z = target[2] - friendOrigin[2];
            if (x * x + y * y + z * z <= safeRadius * safeRadius)
                return;
        }

        float axes[3][3];
        float offset[3];
        float tossStart[3];
        Scr_GetVector(0, offset, SCRIPTINSTANCE_SERVER);
        AnglesToAxis(self->ent->r.currentAngles, axes);
        MatrixTransformVector(offset, axes, tossStart);
        for (int i = 0; i < 3; ++i)
            tossStart[i] += stand[i];

        if (ActorCmd_CheckGrenadeThrowToss(self, tossStart, target, method, self->vGrenadeTossVel))
        {
            Vec3Copy(tossStart, self->vGrenadeTossPos);
            self->bGrenadeTossValid = 1;
            Scr_SetString(&self->GrenadeTossMethod, methodId);
            Scr_AddVector(self->vGrenadeTossVel, SCRIPTINSTANCE_SERVER);
        }
        else
        {
            self->bGrenadeTossValid = 0;
        }
    }
    else
    {
        Scr_Error(va("checkGrenadeThrow: unsupported toss method '%s'.", method));
    }
}

// MW2's non-explicit grenade check takes (offset, randomRange, method...) and
// tries the authored methods in order. CoD4's native method table uses the
// different (offset, method, randomRange) contract above, so keep this adapter
// provider-specific while reusing the shared SP toss solver and actor state.
static void __cdecl ActorCmd_CheckGrenadeThrowIw4(scr_entref_t entref)
{
    actor_s *self = Actor_Get(entref);
    self->bGrenadeTossValid = 0;
    self->bGrenadeTargetValid = 0;
    Scr_SetString(&self->GrenadeTossMethod, 0, SCRIPTINSTANCE_SERVER);

    const unsigned int paramCount = Scr_GetNumParam(SCRIPTINSTANCE_SERVER);
    if (paramCount < 3 || paramCount > 5)
    {
        Scr_Error("checkGrenadeThrow requires an offset, random range, and one to three toss methods.\n");
        return;
    }

    float offset[3];
    Scr_GetVector(0, offset, SCRIPTINSTANCE_SERVER);
    const float randomRange = Scr_GetFloat(1, SCRIPTINSTANCE_SERVER);
    if (!std::isfinite(randomRange))
    {
        Scr_Error("checkGrenadeThrow random range must be finite.\n");
        return;
    }

    unsigned int methods[3]{};
    const unsigned int methodCount = paramCount - 2;
    for (unsigned int index = 0; index < methodCount; ++index)
    {
        const unsigned int methodId = Scr_GetConstString(index + 2, SCRIPTINSTANCE_SERVER);
        const char *methodName = SL_ConvertToString(methodId);
        if (!I_stricmp(methodName, "min energy"))
            methods[index] = actor_scr_const.min_energy;
        else if (!I_stricmp(methodName, "min time"))
            methods[index] = actor_scr_const.min_time;
        else if (!I_stricmp(methodName, "max time"))
            methods[index] = actor_scr_const.max_time;
        else if (!I_stricmp(methodName, "infinite energy"))
            methods[index] = actor_scr_const.infinite_energy;
        else
        {
            Scr_Error(va("checkGrenadeThrow: unsupported toss method '%s'.", methodName));
            return;
        }
    }

    if (!self->sentient || !self->iGrenadeAmmo || !self->iGrenadeWeaponIndex
        || self->pGrenade.isDefined())
        return;

    float stand[3];
    Vec3Copy(self->ent->r.currentOrigin, stand);
    for (unsigned int index = 0; index < methodCount; ++index)
    {
        if (!Actor_Grenade_CheckToss(
                self,
                stand,
                offset,
                methods[index],
                self->vGrenadeTossPos,
                self->vGrenadeTossVel,
                randomRange,
                0))
        {
            continue;
        }

        self->bGrenadeTossValid = 1;
        Scr_AddVector(self->vGrenadeTossVel, SCRIPTINSTANCE_SERVER);
        return;
    }

    self->bGrenadeTargetValid = 0;
    Scr_SetString(&self->GrenadeTossMethod, 0, SCRIPTINSTANCE_SERVER);
}

// MW2 campaign scripts pass the prospective target for this actor method, but
// the available IW4 simulator contract only uses it to enforce the entity
// argument type. Safety is determined from the destination and the receiver's
// team, with a caller-supplied positive radius or the equipped grenade's blast
// radius plus the IW4 simulator's 128-unit safety margin.
static void __cdecl ActorCmd_IsGrenadePosSafe(scr_entref_t entref)
{
    actor_s *self = Actor_Get(entref);
    if (!self->sentient)
    {
        Scr_Error("isGrenadePosSafe requires an actor sentient.\n");
        return;
    }

    const unsigned int numParams = Scr_GetNumParam();
    if (numParams < 2)
    {
        Scr_Error("isGrenadePosSafe requires a target entity, destination, and optional radius.\n");
        return;
    }

    // Validate the original first argument even though the available IW4
    // script implementation does not use the target after type checking.
    (void)Scr_GetEntity(0);
    float destination[3];
    Scr_GetVector(1, destination, SCRIPTINSTANCE_SERVER);

    float safeRadius = 0.0f;
    if (numParams == 3)
    {
        const float requestedRadius = Scr_GetFloat(2, SCRIPTINSTANCE_SERVER);
        if (!std::isfinite(requestedRadius))
        {
            Scr_ParamError(2, "radius must be finite");
            return;
        }
        if (requestedRadius > 0.0f)
            safeRadius = requestedRadius;
    }

    if (safeRadius <= 0.0f)
    {
        const WeaponDef *weapon = self->iGrenadeWeaponIndex
            ? BG_GetWeaponDef(self->iGrenadeWeaponIndex)
            : nullptr;
        safeRadius = static_cast<float>(weapon ? weapon->iExplosionRadius : 0) + 128.0f;
    }

    const int team = static_cast<int>(self->sentient->eTeam);
    if (team < 0 || team >= 31)
    {
        Scr_Error("isGrenadePosSafe encountered an invalid actor team.\n");
        return;
    }

    const int teamFlags = 1 << team;
    const float safeRadiusSq = safeRadius * safeRadius;
    for (sentient_s *friendSentient = Sentient_FirstSentient(teamFlags); friendSentient;
        friendSentient = Sentient_NextSentient(friendSentient, teamFlags))
    {
        // The retail helper compares exact team equality; the shared iterator
        // can also yield TEAM_FREE sentients for this mask.
        if (friendSentient->eTeam != self->sentient->eTeam)
            continue;

        float friendOrigin[3];
        Sentient_GetOrigin(friendSentient, friendOrigin);
        const float dx = destination[0] - friendOrigin[0];
        const float dy = destination[1] - friendOrigin[1];
        const float dz = destination[2] - friendOrigin[2];
        if (dx * dx + dy * dy + dz * dz <= safeRadiusSq)
        {
            Scr_AddInt(0, SCRIPTINSTANCE_SERVER);
            return;
        }
    }

    Scr_AddInt(1, SCRIPTINSTANCE_SERVER);
}

// MW2 door animation scripts use this to decide whether their current route
// reaches a door node along the node's authored facing direction.
static void __cdecl ActorCmd_CompareNodeDirToPathDir(scr_entref_t entref)
{
    actor_s *self = Actor_Get(entref);
    if (Scr_GetNumParam() < 1)
    {
        Scr_Error("compareNodeDirToPathDir requires a pathnode.\n");
        return;
    }

    const pathnode_t *node = Scr_GetPathnode(0, SCRIPTINSTANCE_SERVER);
    if (!Actor_HasPath(self) || !node)
    {
        Scr_AddInt(0, SCRIPTINSTANCE_SERVER);
        return;
    }

    float nodeForward[3] = { node->constant.forward[0], node->constant.forward[1], 0.0f };
    if (nodeForward[0] == 0.0f && nodeForward[1] == 0.0f)
        YawVectors(node->constant.fAngle, nodeForward, nullptr);

    const float dot = self->Path.lookaheadDir[0] * nodeForward[0]
        + self->Path.lookaheadDir[1] * nodeForward[1];
    Scr_AddInt(dot > 0.0f ? 1 : 0, SCRIPTINSTANCE_SERVER);
}

static void __cdecl ActorCmd_GetDoorPathNode(scr_entref_t entref)
{
    actor_s *self = Actor_Get(entref);
    const int pathLength = std::clamp(static_cast<int>(self->Path.wPathLen),
        0, static_cast<int>(ARRAY_COUNT(self->Path.pts)));
    const int firstPoint = std::clamp(static_cast<int>(self->Path.lookaheadNextNode), -1, pathLength - 1);

    // JSG stores actor path points from goal back toward the start; the
    // current lookahead node therefore advances toward index zero.
    for (int pointIndex = firstPoint; pointIndex >= 0; --pointIndex)
    {
        const int nodeIndex = self->Path.pts[pointIndex].iNodeNum;
        if (nodeIndex < 0 || static_cast<unsigned int>(nodeIndex) >= g_path.actualNodeCount)
            continue;

        pathnode_t *node = Path_ConvertIndexToNode(static_cast<unsigned int>(nodeIndex));
        // MW2's path node kinds 13 and 14 are Door and Door Interior. The
        // shared CoD4 enum gives those numeric values different names.
        if (node && (static_cast<int>(node->constant.type) == 13
            || static_cast<int>(node->constant.type) == 14))
        {
            Scr_AddPathnode(node);
            return;
        }
    }

    Scr_AddUndefined(SCRIPTINSTANCE_SERVER);
}

// CoD4's combat_utility script asks the actor to release either a newly
// spawned grenade or the live grenade it caught during a grenade response.
// Keep the throw tied to the actor runtime's toss solution and the MP missile
// system so the entity is replicated and simulated by the active game path.
static void __cdecl ActorCmd_ThrowGrenade(scr_entref_t entref)
{
    actor_s *self = Actor_Get(entref);
    if (self->ent->health > 0 && (self->pGrenade.isDefined() || self->bGrenadeTossValid))
    {
        float start[3];
        float velocity[3];
        Vec3Copy(self->vGrenadeTossPos, start);
        Vec3Copy(self->vGrenadeTossVel, velocity);

        if (self->pGrenade.isDefined() && self->eState[self->stateLevel] == AIS_GRENADE_RESPONSE)
        {
            gentity_s *grenade = self->pGrenade.ent();
            WeaponDef *weaponDef = BG_GetWeaponDef(grenade->s.weapon);
            if (!weaponDef || !weaponDef->worldModel[grenade->s.weaponModel])
            {
                Scr_Error("Actor grenade response has no valid grenade model.\n");
                return;
            }

            const char *modelName = XModelGetName(weaponDef->worldModel[grenade->s.weaponModel]);
            const unsigned int handTag = SL_GetString("tag_inhand", 0);
            G_EntDetach(self->ent, modelName, handTag);
            const bool hasHandPosition = G_DObjGetWorldTagPos(self->ent, handTag, start) != 0;
            SL_RemoveRefToString(handTag);
            if (!hasHandPosition)
            {
                Scr_Error("Actor grenade response is missing its grenade hand tag.\n");
                return;
            }
            G_InitGrenadeEntity(self->ent, grenade);
            G_InitGrenadeMovement(grenade, start, velocity, 1);
        }
        else
        {
            if (!self->iGrenadeWeaponIndex)
            {
                Scr_Error(va("Actor [%s] doesn't have a grenade weapon set.",
                    SL_ConvertToString(self->ent->classname)));
                return;
            }
            const WeaponDef *weaponDef = BG_GetWeaponDef(self->iGrenadeWeaponIndex);
            if (!weaponDef)
            {
                Scr_Error("Actor grenade weapon is invalid.\n");
                return;
            }
            G_FireGrenade(self->ent, start, velocity, self->iGrenadeWeaponIndex, 0, 1, weaponDef->aiFuseTime);
            if (self->iGrenadeAmmo > 0)
                --self->iGrenadeAmmo;
        }
    }

    self->bGrenadeTossValid = 0;
    Scr_SetString(&self->GrenadeTossMethod, 0);
}

static void __cdecl ActorCmd_PickUpGrenade(scr_entref_t entref)
{
    actor_s *self = Actor_Get(entref);
    if (!self->pGrenade.isDefined())
        return;

    gentity_s *grenade = self->pGrenade.ent();
    WeaponDef *weaponDef = BG_GetWeaponDef(grenade->s.weapon);
    if (!weaponDef || grenade->s.weaponModel >= ARRAY_COUNT(weaponDef->worldModel)
        || !weaponDef->worldModel[grenade->s.weaponModel])
    {
        Scr_Error("Actor grenade pickup has no valid world model.\n");
        return;
    }

    const char *modelName = XModelGetName(weaponDef->worldModel[grenade->s.weaponModel]);
    if (!modelName || !*modelName)
    {
        Scr_Error("Actor grenade pickup has no model name.\n");
        return;
    }

    const unsigned int handTag = SL_GetString("grenade_return_hand_tag", 0);
    G_EntDetach(self->ent, modelName, handTag);
    G_EntAttach(self->ent, const_cast<char *>(modelName), handTag, 0);
    SL_RemoveRefToString(handTag);
    if (self->vGrenadeTossVel[0] != 0.0f || self->vGrenadeTossVel[1] != 0.0f)
        Actor_FaceVector(&self->CodeOrient, self->vGrenadeTossVel);
    Actor_SetOrientMode(self, AI_ORIENT_DONT_CHANGE);

    grenade->s.lerp.pos.trType = TR_STATIONARY;
    grenade->r.svFlags |= 1;
    grenade->parent.setEnt(self->ent);
}

static void __cdecl ActorCmd_CheckGrenadeThrowPos(scr_entref_t entref)
{
    actor_s *self = Actor_Get(entref);
    float offset[3];
    float target[3];
    Scr_GetVector(0, offset, SCRIPTINSTANCE_SERVER);
    const unsigned int methodId = Scr_GetConstString(1, SCRIPTINSTANCE_SERVER);
    Scr_GetVector(2, target, SCRIPTINSTANCE_SERVER);
    if (self->iGrenadeAmmo <= 0 || self->iGrenadeWeaponIndex == 0 || !self->sentient)
        return;

    Vec3Copy(target, self->vGrenadeTargetPos);
    self->bGrenadeTargetValid = 1;
    float stand[3];
    Vec3Copy(self->ent->r.currentOrigin, stand);
    float tossStart[3];
    float axes[3][3];
    AnglesToAxis(self->ent->r.currentAngles, axes);
    MatrixTransformVector(offset, axes, tossStart);
    for (int i = 0; i < 3; ++i)
        tossStart[i] += stand[i];

    const char *method = SL_ConvertToString(methodId);
    const WeaponDef *weaponDef = BG_GetWeaponDef(self->iGrenadeWeaponIndex);
    const int enemyTeam = Sentient_EnemyTeam(self->sentient->eTeam);
    const int friendMask = ~(1 << enemyTeam);
    const float safeRadius = weaponDef ? weaponDef->iExplosionRadius * 1.1f : 0.0f;
    for (sentient_s *friendSentient = Sentient_FirstSentient(friendMask); friendSentient;
        friendSentient = Sentient_NextSentient(friendSentient, friendMask))
    {
        float friendOrigin[3];
        Sentient_GetOrigin(friendSentient, friendOrigin);
        const float x = target[0] - friendOrigin[0];
        const float y = target[1] - friendOrigin[1];
        const float z = target[2] - friendOrigin[2];
        if (x * x + y * y + z * z <= safeRadius * safeRadius)
            return;
    }

    if (ActorCmd_CheckGrenadeThrowToss(self, tossStart, target, method, self->vGrenadeTossVel))
    {
        Vec3Copy(tossStart, self->vGrenadeTossPos);
        self->bGrenadeTossValid = 1;
        Scr_SetString(&self->GrenadeTossMethod, methodId);
        Scr_AddVector(self->vGrenadeTossVel, SCRIPTINSTANCE_SERVER);
    }
    else
    {
        self->bGrenadeTossValid = 0;
    }
}

// IW4 campaign scripts use an explicit destination and pass the throw-method
// preference list after a withBounce flag. Keep this contract separate from
// CoD4's (offset, method, destination) method above.
static void __cdecl ActorCmd_CheckGrenadeThrowPosIw4(scr_entref_t entref)
{
    actor_s *self = Actor_Get(entref);
    self->bGrenadeTossValid = 0;
    Scr_SetString(&self->GrenadeTossMethod, 0, SCRIPTINSTANCE_SERVER);

    const unsigned int paramCount = Scr_GetNumParam(SCRIPTINSTANCE_SERVER);
    if (paramCount < 4 || paramCount > 6)
    {
        Scr_Error("checkGrenadeThrowPos requires an offset, destination, bounce flag, and one to three toss methods.\n");
        return;
    }

    float offset[3];
    float target[3];
    Scr_GetVector(0, offset, SCRIPTINSTANCE_SERVER);
    Scr_GetVector(1, target, SCRIPTINSTANCE_SERVER);
    const bool withBounce = Scr_GetInt(2, SCRIPTINSTANCE_SERVER) != 0;

    if (self->iGrenadeAmmo <= 0 || !self->iGrenadeWeaponIndex || !self->sentient)
        return;

    unsigned int methods[3] = {};
    const unsigned int methodCount = paramCount - 3;
    for (unsigned int index = 0; index < methodCount; ++index)
    {
        const unsigned int methodId = Scr_GetConstString(index + 3, SCRIPTINSTANCE_SERVER);
        const char *methodName = SL_ConvertToString(methodId);
        if (!I_stricmp(methodName, "min energy"))
            methods[index] = actor_scr_const.min_energy;
        else if (!I_stricmp(methodName, "min time"))
            methods[index] = actor_scr_const.min_time;
        else if (!I_stricmp(methodName, "max time"))
            methods[index] = actor_scr_const.max_time;
        else if (!I_stricmp(methodName, "infinite energy"))
            methods[index] = actor_scr_const.infinite_energy;
        else
        {
            Scr_Error(va("checkGrenadeThrowPos: unsupported toss method '%s'.", methodName));
            return;
        }
    }

    Vec3Copy(target, self->vGrenadeTargetPos);
    self->bGrenadeTargetValid = 1;
    float stand[3];
    Vec3Copy(self->ent->r.currentOrigin, stand);
    // Both bool values use the native toss solver; JSG currently lacks MW2's
    // separate bounce-correction pass over the candidate trajectory.
    (void)withBounce;
    for (unsigned int index = 0; index < methodCount; ++index)
    {
        if (!Actor_Grenade_CheckTossPos(
                self,
                stand,
                offset,
                target,
                methods[index],
                self->vGrenadeTossPos,
                self->vGrenadeTossVel,
                0.0,
                0))
        {
            continue;
        }

        self->bGrenadeTossValid = 1;
        Scr_SetString(&self->GrenadeTossMethod, methods[index], SCRIPTINSTANCE_SERVER);
        Scr_AddVector(self->vGrenadeTossVel, SCRIPTINSTANCE_SERVER);
        return;
    }

    Scr_SetString(&self->GrenadeTossMethod, 0, SCRIPTINSTANCE_SERVER);
}

static bool ActorCmd_CheckGrenadeLaunchSolution(actor_s *self, const float *start, const float *offset)
{
    const WeaponDef *weapon = BG_GetWeaponDef(self->ent->s.weapon);
    if (!weapon)
    {
        Scr_Error(va("checkgrenadelaunch: invalid weapon for entity %d", self->ent->s.number));
        self->bGrenadeTossValid = 0;
        return false;
    }
    if (weapon->iProjectileSpeed <= 0)
    {
        Scr_Error("checkgrenadelaunch: grenade launcher speed must be > 0");
        self->bGrenadeTossValid = 0;
        return false;
    }

    self->bGrenadeTossValid = Actor_GrenadeLauncher_CheckPos(self, start, offset,
        self->vGrenadeTargetPos, static_cast<float>(weapon->iProjectileSpeed),
        self->vGrenadeTossPos, self->vGrenadeTossVel);
    return self->bGrenadeTossValid != 0;
}

static void __cdecl ActorCmd_CheckGrenadeLaunch(scr_entref_t entref)
{
    actor_s *self = Actor_Get(entref);
    if (!self->sentient)
    {
        Scr_Error("checkgrenadelaunch requires an actor sentient.\n");
        return;
    }

    const sentient_s *target = Actor_GetTargetSentient(self);
    if (!target)
        return;

    float targetOrigin[3];
    float targetVelocity[3];
    float offset[3];
    Sentient_GetOrigin(target, targetOrigin);
    Sentient_GetVelocity(target, targetVelocity);
    for (int axis = 0; axis < 3; ++axis)
        self->vGrenadeTargetPos[axis] = targetOrigin[axis] + targetVelocity[axis];
    Scr_GetVector(0, offset, SCRIPTINSTANCE_SERVER);
    if (ActorCmd_CheckGrenadeLaunchSolution(self, self->ent->r.currentOrigin, offset))
        Scr_AddVector(self->vGrenadeTossVel, SCRIPTINSTANCE_SERVER);
}

static void __cdecl ActorCmd_CheckGrenadeLaunchPos(scr_entref_t entref)
{
    actor_s *self = Actor_Get(entref);
    float offset[3];
    Scr_GetVector(0, offset, SCRIPTINSTANCE_SERVER);
    Scr_GetVector(1, self->vGrenadeTargetPos, SCRIPTINSTANCE_SERVER);
    if (ActorCmd_CheckGrenadeLaunchSolution(self, self->ent->r.currentOrigin, offset))
        Scr_AddVector(self->vGrenadeTossVel, SCRIPTINSTANCE_SERVER);
}

static void __cdecl ActorCmd_FireGrenadeLauncher(scr_entref_t entref)
{
    actor_s *self = Actor_Get(entref);
    if (self->ent->health > 0)
    {
        if (!self->bGrenadeTossValid)
        {
            self->bGrenadeTossValid = 0;
            Scr_SetString(&self->GrenadeTossMethod, 0);
            return;
        }

        if (self->bGrenadeTargetValid)
        {
            const unsigned int tag = Scr_GetConstString(0, SCRIPTINSTANCE_SERVER);
            float start[3];
            if (!G_DObjGetWorldTagPos(self->ent, tag, start))
            {
                Scr_Error(va("Missing tag [%s] on entity [%d]\n",
                    SL_ConvertToString(tag), self->ent->s.number));
                return;
            }

            if (ActorCmd_CheckGrenadeLaunchSolution(self, start, nullptr))
            {
                gentity_s *grenade = G_FireGrenade(self->ent, start, self->vGrenadeTossVel,
                    self->ent->s.weapon, self->ent->s.weaponModel, 0, 0);
                if (grenade)
                    grenade->flags |= FL_STABLE_MISSILES;
            }
        }
    }
    self->bGrenadeTossValid = 0;
}

static void __cdecl ActorCmd_GetCoverNode(scr_entref_t entref)
{
    actor_s *self = Actor_Get(entref);
    pathnode_t *node = Actor_Cover_GetCoverNode(self);
    if (node)
        Scr_AddPathnode(node);
}

static void __cdecl ActorCmd_DumpHistory(scr_entref_t entref)
{
    // Retail implements this method as an Actor_Get validation thunk.
    (void)Actor_Get(entref);
}

static void __cdecl ActorCmd_CanShoot(scr_entref_t entref)
{
    actor_s *self = Actor_Get(entref);
    if (ActorCmd_TraceBogBActor(self))
        Com_Printf(CON_CHANNEL_AI, "BogB canShoot enter actor %u time %d.\n",
            self->ent->s.number, level.time);
    float target[3];
    float muzzle[3];
    Scr_GetVector(0, target, SCRIPTINSTANCE_SERVER);
    if (!Actor_GetMuzzleInfo(self, muzzle, nullptr))
    {
        Scr_Error(va("Couldn't find tag_flash in entity %d", self->ent->s.number));
        return;
    }
    if (Scr_GetNumParam(SCRIPTINSTANCE_SERVER) > 1)
    {
        float offset[3];
        Scr_GetVector(1, offset, SCRIPTINSTANCE_SERVER);
        Vec3Add(muzzle, offset, muzzle);
    }

    if ((DB_IsIW3CampaignSession() || DB_IsIW4CampaignSession())
        && Vec3DistanceSq(muzzle, target) > level.fFogOpaqueDistSqrd)
    {
        Scr_AddInt(0, SCRIPTINSTANCE_SERVER);
        return;
    }

    trace_t trace{};
    G_TraceCapsule(&trace, muzzle, vec3_origin, vec3_origin, target, self->ent->s.number, 33605729);
    bool canShoot = trace.fraction == 1.0f;
    unsigned int hitEntity = ENTITYNUM_NONE;
    if (!canShoot)
    {
        hitEntity = Trace_GetEntityHitId(&trace);
        if (self->sentient && self->sentient->targetEnt.isDefined()
            && self->sentient->targetEnt.entnum() == hitEntity)
            canShoot = true;
        else if (hitEntity < MAX_GENTITIES && g_entities[hitEntity].sentient)
            canShoot = g_entities[hitEntity].sentient->eTeam != self->sentient->eTeam;
    }
    if (ActorCmd_TraceBogBActor(self))
        Com_Printf(CON_CHANNEL_AI,
            "BogB canShoot actor %u target [%.1f %.1f %.1f] muzzle [%.1f %.1f %.1f] fraction %.3f hit %u result %d.\n",
            self->ent->s.number, target[0], target[1], target[2], muzzle[0], muzzle[1], muzzle[2],
            trace.fraction, hitEntity, canShoot);
    Scr_AddInt(canShoot, SCRIPTINSTANCE_SERVER);
}

static void __cdecl ActorCmd_CanShootEnemy(scr_entref_t entref)
{
    actor_s *self = Actor_Get(entref);
    if (!self->sentient || !self->sentient->targetEnt.isDefined())
    {
        Scr_AddInt(0, SCRIPTINSTANCE_SERVER);
        return;
    }

    float target[3];
    float muzzle[3];
    Actor_GetTargetLookPosition(self, target);
    if (!Actor_GetMuzzleInfo(self, muzzle, nullptr))
    {
        Scr_AddInt(0, SCRIPTINSTANCE_SERVER);
        return;
    }

    // MW2's Actor_CanShootFrom first rejects shots beyond the opaque-fog
    // distance, then checks the same capsule trace used by ActorCmd_CanShoot.
    if (Vec3DistanceSq(muzzle, target) > level.fFogOpaqueDistSqrd)
    {
        Scr_AddInt(0, SCRIPTINSTANCE_SERVER);
        return;
    }

    trace_t trace{};
    G_TraceCapsule(&trace, muzzle, vec3_origin, vec3_origin, target,
        self->ent->s.number, 33605729);
    bool canShoot = trace.fraction == 1.0f;
    if (!canShoot)
    {
        const unsigned int hitEntity = Trace_GetEntityHitId(&trace);
        if (self->sentient->targetEnt.entnum() == hitEntity)
            canShoot = true;
        else if (hitEntity < MAX_GENTITIES && g_entities[hitEntity].sentient)
            canShoot = g_entities[hitEntity].sentient->eTeam != self->sentient->eTeam;
    }

    Scr_AddInt(canShoot, SCRIPTINSTANCE_SERVER);
}

static void __cdecl ActorCmd_Shoot(scr_entref_t entref)
{
    actor_s *self = Actor_Get(entref);
    gentity_s *ent = self->ent;
    const bool iw3Campaign = DB_IsIW3CampaignSession();
    const int numParams = Scr_GetNumParam(SCRIPTINSTANCE_SERVER);
    if (ActorCmd_TraceBogBActor(self))
        Com_Printf(CON_CHANNEL_AI, "BogB actor shoot enter actor %u params %d time %d.\n",
            self->ent->s.number, numParams, level.time);
    float accuracyMod = 1.0f;
    float targetPosition[3];
    float (*positionOverride)[3] = nullptr;
    if (numParams == 1)
    {
        accuracyMod = Scr_GetFloat(0, SCRIPTINSTANCE_SERVER);
        if (accuracyMod < 0.0f)
        {
            Scr_ParamError(0, "accuracy mod must be nonnegative");
            return;
        }
    }
    if (numParams >= 2)
    {
        Scr_GetVector(1, targetPosition, SCRIPTINSTANCE_SERVER);
        positionOverride = &reinterpret_cast<float (*)[3]>(targetPosition)[0];
    }
    if (self->lastShotTime == level.time)
    {
        if (ActorCmd_TraceBogBActor(self))
            Com_Printf(CON_CHANNEL_AI, "BogB actor shoot skipped actor %u: already shot at time %d.\n",
                self->ent->s.number, level.time);
        return;
    }
    self->lastShotTime = level.time;

    const unsigned int weapon = G_GetWeaponIndexForName(SL_ConvertToString(self->weaponName));
    if (!weapon)
    {
        Scr_Error("Actor shoot requires a valid weapon.\n");
        return;
    }
    weaponParms wp{};
    Actor_InitWeaponParms(self, weapon, &wp);
    gentity_s *targetEntity = Actor_GetTargetEntity(self);
    if (ActorCmd_TraceBogBActor(self))
        Com_Printf(CON_CHANNEL_AI,
            "BogB actor shoot actor %u weapon %s index %u target %d params %d muzzle [%.1f %.1f %.1f].\n",
            self->ent->s.number, SL_ConvertToString(self->weaponName), weapon,
            targetEntity ? targetEntity->s.number : -1, numParams,
            wp.muzzleTrace[0], wp.muzzleTrace[1], wp.muzzleTrace[2]);
    const int traceBudget = iw3Campaign ? Dvar_GetInt("iw3_actorShotTrace") : 0;
    const bool traceShot = traceBudget > 0;
    const auto graphType = targetEntity && targetEntity->client ? WEAP_ACCURACY_AI_VS_PLAYER : WEAP_ACCURACY_AI_VS_AI;
    const bool t4HumanWithAccuracyGraph = DB_IsT4CoopSession() && self->species == AI_SPECIES_HUMAN
        && wp.weapDef->accuracyGraphKnots[graphType] && wp.weapDef->accuracyGraphKnotCount[graphType] > 0;
    const bool usesSentientAccuracy = (iw3Campaign || t4HumanWithAccuracyGraph)
        && targetEntity && targetEntity->sentient && !positionOverride;
    if (positionOverride)
    {
        Vec3Sub(*positionOverride, wp.muzzleTrace, wp.forward);
        Vec3Normalize(wp.forward);
    }
    else if (usesSentientAccuracy)
    {
        if (!IW3Campaign_ResolveActorShot(self, &wp, targetEntity->sentient, accuracyMod))
            return;
    }
    else if (targetEntity)
    {
        float point[3];
        if (targetEntity->sentient)
            Sentient_GetThirdPersonEyePosition(targetEntity->sentient, point);
        else
            G_EntityCentroid(targetEntity, point);
        Vec3Sub(point, wp.muzzleTrace, wp.forward);
        Vec3Normalize(wp.forward);
    }
    else
    {
        Vec3Copy(wp.gunForward, wp.forward);
    }

    // Campaign actors keep the original 15 degree clamp around their weapon
    // axis, even when an animscript supplies a point to fire toward.
    const float gunDot = Vec3Dot(wp.gunForward, wp.forward);
    if ((iw3Campaign ? fabsf(gunDot) : gunDot) < 0.96591997f)
    {
        float planeNormal[3];
        float clampedForward[3];
        Vec3Cross(wp.gunForward, wp.forward, planeNormal);
        const float normalLengthSq = Vec3Dot(planeNormal, planeNormal);
        if (normalLengthSq > 0.0001f)
        {
            Vec3Scale(planeNormal, 1.0f / sqrtf(normalLengthSq), planeNormal);
            RotatePointAroundVector(clampedForward, planeNormal, wp.gunForward, 15.0f);
            Vec3Copy(clampedForward, wp.forward);
        }
    }

    ent->s.weapon = weapon;
    if (wp.weapDef->weapType == WEAPTYPE_BULLET)
    {
        const auto *previousTrace = iw3TracedActorShot;
        if (traceShot)
            iw3TracedActorShot = ent;
        Bullet_Fire(ent, 0.0f, &wp, ent, level.time);
        iw3TracedActorShot = previousTrace;
        G_AddEvent(ent, EV_FIRE_WEAPON, 0);
        if (ActorCmd_TraceBogBActor(self))
            Com_Printf(CON_CHANNEL_AI, "BogB actor bullet fired actor %u target %d time %d.\n",
                self->ent->s.number, targetEntity ? targetEntity->s.number : -1, level.time);
    }
    else if (wp.weapDef->weapType == WEAPTYPE_PROJECTILE)
    {
        Weapon_RocketLauncher_Fire(ent, weapon, 0.0f, &wp, vec3_origin, targetEntity, nullptr);
        G_AddEvent(ent, EV_FIRE_WEAPON, 0);
        if (ActorCmd_TraceBogBActor(self))
            Com_Printf(CON_CHANNEL_AI, "BogB actor projectile fired actor %u target %d time %d.\n",
                self->ent->s.number, targetEntity ? targetEntity->s.number : -1, level.time);
    }
    else
    {
        Scr_Error("Actor shoot supports bullet and projectile weapons only.\n");
        return;
    }
    if (traceShot)
    {
        if (!usesSentientAccuracy)
            Dvar_SetIntByName("iw3_actorShotTrace", traceBudget - 1);
        const int scriptTarget = self->sentient && self->sentient->scriptTargetEnt.isDefined()
            ? self->sentient->scriptTargetEnt.entnum() : -1;
        if (Dvar_GetBool("iw3_cargoshipFireTrace") && !I_stricmp(Dvar_GetString("mapname"), "cargoship"))
        {
            const auto entityObject = Scr_GetEntityId(ent->s.number, CLASS_NUM_ENTITY);
            const auto cqbField = [&](const char *name)
            {
                const auto stringId = SL_GetString(name, 0);
                const auto canonical = Scr_CompileCanonicalString(stringId);
                SL_RemoveRefToString(stringId);
                return canonical ? FindVariable(entityObject, canonical) : 0u;
            };
            const auto targetField = cqbField("cqb_target");
            const auto walkField = cqbField("cqbwalking");
            Com_Printf(CON_CHANNEL_AI,
                "Cargoship actor aim state: time=%d shooter=%u state=%d substate=%d animscript=%s alive=%d cqbTargetType=%d cqbWalkType=%d\n",
                level.time, ent->s.number, self->eState[self->stateLevel], self->eSubState[self->stateLevel],
                self->pAnimScriptFunc && self->pAnimScriptFunc->name
                    ? SL_ConvertToString(self->pAnimScriptFunc->name) : "<none>",
                Actor_IsAnimScriptAlive(self),
                targetField ? GetValueType(targetField) : VAR_UNDEFINED,
                walkField ? GetValueType(walkField) : VAR_UNDEFINED);
        }
        Com_Printf(CON_CHANNEL_AI,
            "IW3 actor fire event: time=%d shooter=%d eType=%d target=%d scriptTarget=%d weapon=%s aim=%s muzzle=[%.1f %.1f %.1f] gun=[%.4f %.4f %.4f] forward=[%.4f %.4f %.4f]\n",
            level.time, ent->s.number, ent->s.eType,
            targetEntity ? targetEntity->s.number : -1, scriptTarget,
            wp.weapDef->szInternalName,
            positionOverride ? "script-position" : targetEntity ? "entity" : "weapon-axis",
            wp.muzzleTrace[0], wp.muzzleTrace[1], wp.muzzleTrace[2],
            wp.gunForward[0], wp.gunForward[1], wp.gunForward[2],
            wp.forward[0], wp.forward[1], wp.forward[2]);
    }
    (void)accuracyMod;
}

static void __cdecl ActorCmd_ShootBlank(scr_entref_t entref)
{
    actor_s *self = Actor_Get(entref);
    if (self->lastShotTime == level.time)
        return;
    const unsigned int weapon = G_GetWeaponIndexForName(SL_ConvertToString(self->weaponName));
    const WeaponDef *weaponDef = BG_GetWeaponDef(weapon);
    if (!weaponDef || weaponDef->weapType != WEAPTYPE_BULLET)
    {
        Scr_Error("ShootBlank() only works with bullet weapons.");
        return;
    }
    self->lastShotTime = level.time;
    weaponParms wp{};
    Actor_InitWeaponParms(self, weapon, &wp);
    self->ent->s.weapon = weapon;
    Vec3Copy(wp.gunForward, wp.forward);
    G_AddEvent(self->ent, EV_FIRE_WEAPON, 0);
}

static void __cdecl ActorCmd_DropWeapon(scr_entref_t entref)
{
    actor_s *self = Actor_Get(entref);
    const char *weaponName = Scr_GetString(0, SCRIPTINSTANCE_SERVER);
    if (!I_stricmp(weaponName, "none"))
        return;

    const unsigned int positionId = Scr_GetConstString(1, SCRIPTINSTANCE_SERVER);
    const float speed = Scr_GetFloat(2, SCRIPTINSTANCE_SERVER);
    const unsigned int weapon = G_GetWeaponIndexForName(weaponName);
    if (!weapon)
    {
        Scr_Error(va("unknown weapon '%s' in dropWeapon", weaponName));
        return;
    }

    unsigned int tag = 0;
    const char *position = SL_ConvertToString(positionId);
    if (!I_stricmp(position, "left"))
        tag = SL_GetString("tag_weapon_left", 0);
    else if (!I_stricmp(position, "right"))
        tag = SL_GetString("tag_weapon_right", 0);

    gentity_s *droppedWeapon = Drop_Weapon(self->ent, weapon, 0, tag);
    if (tag)
        SL_RemoveRefToString(tag);
    if (!droppedWeapon || speed == 0.0f)
    {
        if (droppedWeapon)
        {
            droppedWeapon->s.lerp.pos.trDelta[0] = 0.0f;
            droppedWeapon->s.lerp.pos.trDelta[1] = 0.0f;
        }
        return;
    }

    const float centerHeight = (self->ent->r.maxs[2] - self->ent->r.mins[2]) * 0.5f
        + self->ent->r.currentOrigin[2];
    float direction[3] = {
        droppedWeapon->r.currentOrigin[0] - self->ent->r.currentOrigin[0],
        droppedWeapon->r.currentOrigin[1] - self->ent->r.currentOrigin[1],
        droppedWeapon->r.currentOrigin[2] - centerHeight + 2.0f
    };
    const float length = Vec3Length(direction);
    if (length > 0.0f)
        Vec3Scale(direction, 1.0f / length, direction);
    Vec3Scale(direction, speed, droppedWeapon->s.lerp.pos.trDelta);
    droppedWeapon->s.lerp.pos.trTime = level.time;
}

static void __cdecl ActorCmd_IsSuppressed(scr_entref_t entref)
{
    const actor_s *self = Actor_Get(entref);
    Scr_AddInt(self->suppressionStartTime > 0, SCRIPTINSTANCE_SERVER);
}

static void __cdecl ActorCmd_IsMoveSuppressed(scr_entref_t entref)
{
    Scr_AddInt(Actor_IsMoveSuppressed(Actor_Get(entref)), SCRIPTINSTANCE_SERVER);
}

static void __cdecl ActorCmd_IsSuppressionWaiting(scr_entref_t entref)
{
    Scr_AddInt(Actor_IsSuppressionWaiting(Actor_Get(entref)), SCRIPTINSTANCE_SERVER);
}

// BO1 SP getclosestenemysqdist searches known, targetable enemies.
static void __cdecl ActorCmd_GetClosestEnemySqDist(scr_entref_t entref)
{
    const actor_s *self = Actor_Get(entref);
    const team_t enemyTeam = Sentient_EnemyTeam(self->sentient->eTeam);
    if (enemyTeam == TEAM_FREE)
        return;

    const int teamFlags = 1 << enemyTeam;
    float origin[3];
    Sentient_GetOrigin(self->sentient, origin);
    float closest = 100000000.0f;
    for (sentient_s *enemy = Sentient_FirstSentient(teamFlags); enemy;
        enemy = Sentient_NextSentient(enemy, teamFlags))
    {
        if (self->sentientInfo[enemy - level.sentients].lastKnownPosTime <= 0
            || (enemy->ent->flags & FL_NOTARGET) || Actor_CheckIgnore(self->sentient, enemy))
            continue;

        float enemyOrigin[3];
        Sentient_GetOrigin(enemy, enemyOrigin);
        const float x = enemyOrigin[0] - origin[0];
        const float y = enemyOrigin[1] - origin[1];
        const float z = enemyOrigin[2] - origin[2];
        const float distance = (z * z + x * x) + y * y;
        if (distance < closest)
            closest = distance;
    }
    Scr_AddFloat(closest, SCRIPTINSTANCE_SERVER);
}

void __cdecl ActorCmd_SetTurretAnim(scr_entref_t entref)
{
    actor_s *self = Actor_Get(entref);
    XAnimTree_s *tree = G_GetActorAnimTree(self);
    self->turretAnim = Scr_GetAnim(0, tree, SCRIPTINSTANCE_SERVER).index;
    self->turretAnimSet = 1;
}

static void T4Actor_PackAimAnimNetworkState(actor_s *actor, bool active, float aimPitch)
{
    const T4ActorScriptExtension *extension = T4Actor_GetScriptExtension(actor);
    LerpEntityStateT4Actor &network = actor->ent->s.lerp.u.actor;
    for (unsigned int pair = 0; pair < ARRAY_COUNT(network.aimAnimIndicesPacked); ++pair)
    {
        const unsigned int low = extension->aimAnimSet[pair * 2];
        const unsigned int high = extension->aimAnimSet[pair * 2 + 1];
        network.aimAnimIndicesPacked[pair] = low | (high << 16);
    }
    const uint32_t generation = static_cast<uint32_t>(actor->ent->useCount) & 0x7FFFFFFFu;
    network.aimAnimState = (generation << 1) | (active ? 1u : 0u);
    network.aimPitch = aimPitch;
}

static void T4Actor_ClearAimAnimWeights(actor_s *actor, const uint16_t *animSet)
{
    DObj_s *obj = Com_GetServerDObj(actor->ent->s.number);
    if (!obj)
        return;

    for (unsigned int i = 0; i < 3; ++i)
        XAnimSetCompleteGoalWeight(obj, animSet[i], 0.0f, 0.1f, 1.0f, 0, 0, 0);
    for (unsigned int i = 3; i < 6; ++i)
        XAnimSetGoalWeight(obj, animSet[i], 0.0f, 0.1f, 1.0f, 0, 0, 0);
}

void __cdecl T4ActorCmd_SetAimAnims(scr_entref_t entref)
{
    actor_s *actor = Actor_Get(entref);
    XAnimTree_s *tree = G_GetActorAnimTree(actor);
    if (!tree)
    {
        Scr_Error("setaimanims requires an initialized actor animation tree");
        return;
    }

    T4ActorScriptExtension *extension = T4Actor_GetScriptExtension(actor);
    if (extension->hasAimAnimSet && (actor->ent->s.lerp.u.actor.aimAnimState & 1u))
        T4Actor_ClearAimAnimWeights(actor, extension->aimAnimSet);

    for (unsigned int i = 0; i < ARRAY_COUNT(extension->aimAnimSet); ++i)
        extension->aimAnimSet[i] = static_cast<uint16_t>(Scr_GetAnim(i, tree).index);
    extension->hasAimAnimSet = true;
    T4Actor_PackAimAnimNetworkState(actor, false, 0.0f);
}

void __cdecl T4ActorCmd_AimAtPos(scr_entref_t entref)
{
    actor_s *actor = Actor_Get(entref);
    T4ActorScriptExtension *extension = T4Actor_GetScriptExtension(actor);
    if (!extension->hasAimAnimSet)
    {
        Scr_Error("Must call SetAimAnims before calling AimAtPos");
        return;
    }

    float target[3];
    float eye[3];
    Scr_GetVector(0, target);
    Sentient_GetEyePosition(actor->sentient, eye);

    const float deltaX = target[0] - eye[0];
    const float deltaY = target[1] - eye[1];
    const float deltaZ = target[2] - eye[2];
    const float length = sqrtf(deltaX * deltaX + deltaY * deltaY + deltaZ * deltaZ);
    const float aimPitch = length > 0.0f ? -(deltaZ / length) : 0.0f;
    const float lowWeight = aimPitch > 0.0f ? aimPitch : 0.0f;
    const float highWeight = aimPitch < 0.0f ? -aimPitch : 0.0f;
    const float levelWeight = 1.0f - (aimPitch < 0.0f ? -aimPitch : aimPitch);

    DObj_s *obj = Com_GetServerDObj(actor->ent->s.number);
    if (!obj || !DObjGetTree(obj))
    {
        Scr_Error("aimatpos requires an initialized actor DObj animation tree");
        return;
    }

    XAnimSetCompleteGoalWeight(obj, extension->aimAnimSet[0], lowWeight, 0.1f, 1.0f, 0, 0, 0);
    XAnimSetCompleteGoalWeight(obj, extension->aimAnimSet[1], levelWeight, 0.1f, 1.0f, 0, 0, 0);
    XAnimSetCompleteGoalWeight(obj, extension->aimAnimSet[2], highWeight, 0.1f, 1.0f, 0, 0, 0);
    XAnimSetGoalWeight(obj, extension->aimAnimSet[3], lowWeight, 0.1f, 1.0f, 0, 0, 0);
    XAnimSetGoalWeight(obj, extension->aimAnimSet[4], levelWeight, 0.1f, 1.0f, 0, 0, 0);
    XAnimSetGoalWeight(obj, extension->aimAnimSet[5], highWeight, 0.1f, 1.0f, 0, 0, 0);
    T4Actor_PackAimAnimNetworkState(actor, true, aimPitch);
    Scr_AddFloat(0.1f, SCRIPTINSTANCE_SERVER);
}

static bool ActorCmd_GetMuzzleInfoOrError(actor_s *self, float *position, float *forward)
{
    if (Actor_GetMuzzleInfo(self, position, forward))
        return true;

    Scr_Error(va("Couldn't find tag_flash in entity %d", self->ent->s.number));
    return false;
}

static void __cdecl ActorCmd_FindShuffleCoverNode(scr_entref_t entref)
{
    actor_s *self = Actor_Get(entref);
    if (!self->sentient || !self->sentient->pClaimedNode)
        return;

    pathnode_t *claimedNode = self->sentient->pClaimedNode;
    int linkCount = claimedNode->dynamic.wLinkCount;
    if (linkCount < 0)
        linkCount = 0;
    if (linkCount > claimedNode->constant.totalLinkCount)
        linkCount = claimedNode->constant.totalLinkCount;
    if (!linkCount)
        return;

    sentient_s *targetSentient = Actor_GetTargetSentient(self);
    pathnode_t *targetNode = targetSentient ? Sentient_NearestNode(targetSentient) : nullptr;
    const int teamIndex = static_cast<int>(self->sentient->eTeam) - static_cast<int>(TEAM_AXIS);

    std::vector<pathnode_t *> candidates;
    candidates.reserve(linkCount);
    for (int linkIndex = 0; linkIndex < linkCount; ++linkIndex)
    {
        uint8_t linkFlags = 0;
        if (!IW4Path_GetLinkFlags(claimedNode, static_cast<unsigned int>(linkIndex), linkFlags)
            || linkFlags == 0)
            continue;

        const unsigned int nodeIndex = claimedNode->constant.Links[linkIndex].nodeNum;
        if (nodeIndex >= g_path.actualNodeCount)
            continue;

        pathnode_t *candidate = Path_ConvertIndexToNode(nodeIndex);
        if (!Actor_PointAtGoal(candidate->constant.vOrigin, &self->codeGoal)
            || !Actor_Cover_IsValidCover(self, candidate)
            || (targetNode && !Path_ExpandedNodeVisible(candidate, targetNode)))
            continue;

        // IW4 dangerous-node deadlines are a distinct per-team field. The
        // shared iValidTime slots are for claim invalidation and are unrelated.
        int dangerousNodeTime = 0;
        if (teamIndex >= 0 && teamIndex < 3
            && IW4Path_GetDangerousNodeTime(candidate, static_cast<unsigned int>(teamIndex), dangerousNodeTime)
            && level.time < dangerousNodeTime)
            continue;

        candidates.push_back(candidate);
    }

    if (candidates.empty())
        return;

    // Retail swaps each candidate with a uniformly indexed entry from the
    // complete candidate list, then returns the first one that passes its
    // intervening-node and direct movement checks.
    std::vector<size_t> shuffled(candidates.size());
    for (size_t i = 0; i < shuffled.size(); ++i)
        shuffled[i] = i;
    for (size_t i = 0; i < shuffled.size(); ++i)
    {
        const size_t swapIndex = static_cast<unsigned int>(G_rand()) % shuffled.size();
        std::swap(shuffled[i], shuffled[swapIndex]);
    }

    float start[3];
    Vec3Copy(claimedNode->constant.vOrigin, start);
    for (const size_t candidateIndex : shuffled)
    {
        pathnode_t *candidate = candidates[candidateIndex];
        const float dx = candidate->constant.vOrigin[0] - start[0];
        const float dy = candidate->constant.vOrigin[1] - start[1];
        const float candidateDistanceSq = dx * dx + dy * dy;
        bool blockedByIntermediateNode = false;

        for (int linkIndex = 0; linkIndex < linkCount; ++linkIndex)
        {
            uint8_t linkFlags = 0;
            if (!IW4Path_GetLinkFlags(claimedNode, static_cast<unsigned int>(linkIndex), linkFlags)
                || linkFlags == 0)
                continue;

            const unsigned int nodeIndex = claimedNode->constant.Links[linkIndex].nodeNum;
            if (nodeIndex >= g_path.actualNodeCount)
                continue;
            pathnode_t *intermediate = Path_ConvertIndexToNode(nodeIndex);
            if (intermediate == candidate || intermediate->constant.type == NODE_BADNODE)
                continue;

            const float intermediateX = intermediate->constant.vOrigin[0] - start[0];
            const float intermediateY = intermediate->constant.vOrigin[1] - start[1];
            if (intermediateX * dy + intermediateY * dx > 0.0f
                && intermediateX * intermediateX + intermediateY * intermediateY < candidateDistanceSq)
            {
                blockedByIntermediateNode = true;
                break;
            }
        }
        if (blockedByIntermediateNode)
            continue;

        float traceEnd[3]{};
        if (!Path_PredictionTrace(start, candidate->constant.vOrigin,
                self->ent->s.number, self->ent->clipmask | 0x4000, traceEnd, 10.0f, 1))
            continue;

        Scr_AddPathnode(candidate);
        return;
    }
}

static void __cdecl ActorCmd_AtDangerousNode(scr_entref_t entref)
{
    actor_s *self = Actor_Get(entref);
    bool atDangerousNode = false;
    if (self->sentient && self->sentient->pClaimedNode && Actor_AtClaimNode(self))
    {
        const int teamIndex = static_cast<int>(self->sentient->eTeam) - static_cast<int>(TEAM_AXIS);
        int dangerousNodeTime = 0;
        if (teamIndex >= 0 && teamIndex < 3
            && IW4Path_GetDangerousNodeTime(
                self->sentient->pClaimedNode, static_cast<unsigned int>(teamIndex), dangerousNodeTime))
            atDangerousNode = level.time + 15000 < dangerousNodeTime;
    }

    Scr_AddBool(atDangerousNode, SCRIPTINSTANCE_SERVER);
}

static void __cdecl ActorCmd_IsCoverValidAgainstEnemy(scr_entref_t entref)
{
    actor_s *self = Actor_Get(entref);
    if (Scr_GetNumParam(SCRIPTINSTANCE_SERVER) != 0)
    {
        Scr_Error("isCoverValidAgainstEnemy does not accept parameters", SCRIPTINSTANCE_SERVER);
        return;
    }

    pathnode_t *node = self->sentient ? self->sentient->pClaimedNode : nullptr;
    gentity_s *target = Actor_GetTargetEntity(self);
    bool valid = false;
    if (node && target)
    {
        pathnodeRange_t range{};
        switch (node->constant.type)
        {
        case NODE_COVER_STAND:
        case NODE_COVER_CROUCH:
            range.fAngleMin = 45.0f;
            range.fAngleMax = 315.0f;
            range.minSqDist = 0.0f;
            break;
        case NODE_COVER_CROUCH_WINDOW:
            range.fAngleMin = 30.0f;
            range.fAngleMax = 330.0f;
            range.minSqDist = 0.0f;
            break;
        case NODE_COVER_PRONE:
            range.fAngleMin = 45.0f;
            range.fAngleMax = 315.0f;
            range.minSqDist = 640000.0f;
            break;
        case NODE_COVER_RIGHT:
            range.fAngleMin = (node->constant.spawnflags & 0x200) ? 45.0f : 15.0f;
            range.fAngleMax = 310.0f;
            range.minSqDist = 0.0f;
            break;
        case NODE_COVER_LEFT:
            range.fAngleMin = 50.0f;
            range.fAngleMax = (node->constant.spawnflags & 0x200) ? 315.0f : 345.0f;
            range.minSqDist = 0.0f;
            break;
        default:
            // The retail turret branch uses a dynamic arc helper. The shared
            // JSG range helper is not a verified substitute for it.
            break;
        }
        if (range.fAngleMin != range.fAngleMax || range.minSqDist != 0.0f)
            valid = Actor_Cover_NodeRangeValid(target->r.currentOrigin, node, &range) != 0;
    }

    Scr_AddBool(valid, SCRIPTINSTANCE_SERVER);
}

static void __cdecl ActorCmd_SetDefaultAimLimits(scr_entref_t entref)
{
    actor_s *self = Actor_Get(entref);
    const int numParams = Scr_GetNumParam(SCRIPTINSTANCE_SERVER);
    if (numParams > 1)
    {
        Scr_Error("setDefaultAimLimits accepts an optional pathnode", SCRIPTINSTANCE_SERVER);
        return;
    }
    if (!self->ent)
    {
        Scr_ObjectError("setDefaultAimLimits requires a live actor entity");
        return;
    }
    pathnode_t *node = numParams == 1 ? Scr_GetPathnode(0, SCRIPTINSTANCE_SERVER) : nullptr;

    // MW2's campaign actor script fields hold pitch-up, pitch-down, yaw-right,
    // and yaw-left limits in degrees. These defaults match the IW4 campaign
    // simulator for cover and concealment node types and spawnflag 0x200.
    // The exact retail node-type mapping has not been independently recovered.
    float aimLimits[4] = { 45.0f, -45.0f, 45.0f, -45.0f };
    if (node)
    {
        switch (node->constant.type)
        {
        case NODE_COVER_STAND:
        case NODE_COVER_CROUCH:
        case NODE_COVER_CROUCH_WINDOW:
        case NODE_COVER_PRONE:
        case NODE_CONCEALMENT_STAND:
        case NODE_CONCEALMENT_CROUCH:
        case NODE_CONCEALMENT_PRONE:
            aimLimits[2] = 45.0f;
            aimLimits[3] = -45.0f;
            break;
        case NODE_COVER_RIGHT:
            aimLimits[2] = 50.0f;
            aimLimits[3] = (node->constant.spawnflags & 0x200) ? -45.0f : -15.0f;
            break;
        case NODE_COVER_LEFT:
            aimLimits[2] = (node->constant.spawnflags & 0x200) ? 45.0f : 15.0f;
            aimLimits[3] = -50.0f;
            break;
        default:
            // IW4L reports the broad +/-60 yaw fallback for other node types
            // but has no turret ownership model; retail turret behavior stays
            // unverified.
            aimLimits[2] = 60.0f;
            aimLimits[3] = -60.0f;
            break;
        }
    }

    static const char *const fieldNames[4] = {
        "upAimLimit", "downAimLimit", "rightAimLimit", "leftAimLimit"
    };
    uint32_t fieldIndices[4]{};
    for (int i = 0; i < 4; ++i)
    {
        int fieldType = 0;
        fieldIndices[i] = Scr_FindField(fieldNames[i], &fieldType);
        if (!fieldIndices[i] || fieldType != 5)
        {
            Scr_Error(va("setDefaultAimLimits: missing float script field %s", fieldNames[i]),
                SCRIPTINSTANCE_SERVER);
            return;
        }
    }
    for (int i = 0; i < 4; ++i)
    {
        Scr_AddFloat(aimLimits[i]);
        GScr_SetDynamicEntityField(self->ent, fieldIndices[i]);
    }
}

static void __cdecl ActorCmd_SafeTeleport(scr_entref_t entref)
{
    // Retail Team Player calls this with a destination and optional angles. Its
    // native validation has not been recovered yet; use the existing checked
    // actor teleport path so movement, physics, orientation, and path state are
    // updated together rather than introducing a direct-origin shortcut.
    ActorCmd_Teleport(entref);
}

static void __cdecl ActorCmd_GetMuzzlePos(scr_entref_t entref)
{
    actor_s *self = Actor_Get(entref);
    float position[3];
    if (!ActorCmd_GetMuzzleInfoOrError(self, position, nullptr))
        return;
    Scr_AddVector(position, SCRIPTINSTANCE_SERVER);
}

static void __cdecl ActorCmd_GetMuzzleSideOffsetPos(scr_entref_t entref)
{
    actor_s *self = Actor_Get(entref);
    float position[3];
    if (!Actor_GetMuzzleInfo(self, position, nullptr))
        Actor_GetEyePosition(self, position);

    const gentity_s *ent = self->ent;
    float right[3];
    AngleVectors(ent->r.currentAngles, nullptr, right, nullptr);

    float muzzleOffset[3];
    Vec3Sub(position, ent->r.currentOrigin, muzzleOffset);
    const float sideOffset = Vec3Dot(muzzleOffset, right);
    position[0] = ent->r.currentOrigin[0] + sideOffset * right[0];
    position[1] = ent->r.currentOrigin[1] + sideOffset * right[1];
    Scr_AddVector(position, SCRIPTINSTANCE_SERVER);
}

static void __cdecl ActorCmd_GetMuzzleAngle(scr_entref_t entref)
{
    actor_s *self = Actor_Get(entref);
    float position[3];
    float forward[3];
    if (!ActorCmd_GetMuzzleInfoOrError(self, position, forward))
        return;

    float angles[3];
    vectoangles(forward, angles);
    Scr_AddVector(angles, SCRIPTINSTANCE_SERVER);
}

static void __cdecl ActorCmd_LastKnownTime(scr_entref_t entref)
{
    actor_s *self = Actor_Get(entref);
    gentity_s *targetEnt = Scr_GetEntity(0);
    if (!targetEnt || !targetEnt->sentient)
    {
        Scr_Error("lastKnownTime requires a sentient entity target.");
        return;
    }

    const int targetIndex = static_cast<int>(targetEnt->sentient - level.sentients);
    if (targetIndex < 0 || targetIndex >= MAX_SENTIENTS)
    {
        Scr_Error("lastKnownTime target is outside the sentient table.");
        return;
    }

    Scr_AddInt(self->sentientInfo[targetIndex].lastKnownPosTime, SCRIPTINSTANCE_SERVER);
}

static void __cdecl ActorCmd_ShouldFaceMotion(scr_entref_t entref)
{
    actor_s *self = Actor_Get(entref);
    if (!Actor_HasPath(self))
    {
        Scr_AddInt(0, SCRIPTINSTANCE_SERVER);
        return;
    }

    // IW4 asks whether there is a navigation steering point and whether the
    // current enemy is far enough away that locomotion should control facing.
    // Use the actor's native path, sentient memory and sight distance already
    // maintained by the shared CoD4 SP actor runtime.
    gentity_s *target = Actor_GetTargetEntity(self);
    float targetPosition[3] = {};
    bool hasFacingPoint = target != nullptr;
    if (target)
    {
        Vec3Copy(target->r.currentOrigin, targetPosition);
        if (target->sentient)
        {
            const ptrdiff_t targetIndex = target->sentient - level.sentients;
            if (targetIndex >= 0 && targetIndex < MAX_SENTIENTS)
            {
                const sentient_info_t &info = self->sentientInfo[targetIndex];
                if (!info.VisCache.bVisible)
                {
                    if (info.lastKnownPosTime > 0
                        && level.time >= info.lastKnownPosTime
                        && level.time - info.lastKnownPosTime < 10000)
                    {
                        Vec3Copy(info.vLastKnownPos, targetPosition);
                    }
                    else
                    {
                        hasFacingPoint = false;
                    }
                }
            }
        }
    }

    float maxFaceEnemyDistance = std::sqrt((std::max)(0.0f, self->fMaxSightDistSqrd));
    const uint32_t entityObject = Scr_GetEntityId(self->ent->s.number, CLASS_NUM_ENTITY);
    const uint32_t fieldName = SL_GetCanonicalString("maxfaceenemydist");
    const uint32_t fieldId = FindVariable(entityObject, fieldName);
    if (fieldId)
    {
        VariableValueInternal_u *field = GetVariableValueAddress(fieldId);
        switch (GetValueType(fieldId))
        {
        case VAR_FLOAT:
            maxFaceEnemyDistance = field->u.floatValue;
            break;
        case VAR_INTEGER:
            maxFaceEnemyDistance = static_cast<float>(field->u.intValue);
            break;
        default:
            break;
        }
    }

    if (!std::isfinite(maxFaceEnemyDistance) || maxFaceEnemyDistance < 0.0f)
    {
        Scr_Error("maxfaceenemydist must be finite and nonnegative");
        return;
    }

    const bool shouldFaceMotion = !hasFacingPoint
        || Vec3DistanceSq(self->ent->r.currentOrigin, targetPosition)
            > maxFaceEnemyDistance * maxFaceEnemyDistance;
    Scr_AddInt(shouldFaceMotion ? 1 : 0, SCRIPTINSTANCE_SERVER);
}

static void __cdecl ActorCmd_NearClaimNode(scr_entref_t entref)
{
    actor_s *self = Actor_Get(entref);
    Scr_AddBool(Actor_AtClaimNode(self), SCRIPTINSTANCE_SERVER);
}

static void __cdecl ActorCmd_SeeRecently(scr_entref_t entref)
{
    actor_s *self = Actor_Get(entref);
    gentity_s *target = Scr_GetEntity(0);
    if (!target)
    {
        Scr_Error("seeRecently requires an entity target.");
        return;
    }
    const int maxLatency = static_cast<int>(Scr_GetFloat(1, SCRIPTINSTANCE_SERVER) * 1000.0f);

    if (target->sentient)
    {
        const int targetIndex = static_cast<int>(target->sentient - level.sentients);
        if (targetIndex >= 0 && targetIndex < MAX_SENTIENTS)
        {
            const vis_cache_t &cache = self->sentientInfo[targetIndex].VisCache;
            if (cache.iLastUpdateTime && maxLatency + cache.iLastUpdateTime >= level.time)
            {
                const bool seenRecently = cache.iLastVisTime
                    && maxLatency + cache.iLastVisTime >= level.time;
                Scr_AddBool(seenRecently, SCRIPTINSTANCE_SERVER);
                return;
            }
        }
    }

    // A stale or unavailable sentient visibility cache falls back to the
    // native entity sight trace, matching Actor_CanSeeSentient's cache policy.
    Scr_AddBool(Actor_CanSeeEntity(self, target), SCRIPTINSTANCE_SERVER);
}

static const BuiltinMethodDef actorMethods[] =
{
  { "startcoverarrival", &ActorCmd_StartCoverArrival, 0 },
  { "getcovernode", &ActorCmd_GetCoverNode, 0 },
  { "starttraversearrival", &ActorCmd_StartTraverseArrival, 0 },
  { "melee", &ActorCmd_Melee, 0 },
  { "shoot", &ActorCmd_Shoot, 0 },
  { "shootblank", &ActorCmd_ShootBlank, 0 },
  { "checkgrenadelaunch", &ActorCmd_CheckGrenadeLaunch, 0 },
  { "checkgrenadelaunchpos", &ActorCmd_CheckGrenadeLaunchPos, 0 },
  { "firegrenadelauncher", &ActorCmd_FireGrenadeLauncher, 0 },
  { "dropweapon", &ActorCmd_DropWeapon, 0 },
  { "canshoot", &ActorCmd_CanShoot, 0 },
  { "canshootenemy", &ActorCmd_CanShootEnemy, 0 },
  { "checkgrenadethrow", &ActorCmd_CheckGrenadeThrow, 0 },
  { "checkgrenadethrowpos", &ActorCmd_CheckGrenadeThrowPos, 0 },
  { "throwgrenade", &ActorCmd_ThrowGrenade, 0 },
    { "pickupgrenade", &ActorCmd_PickUpGrenade, 0 },
  { "reacquirestep", &ActorCmd_ReacquireStep, 0 },
  { "findreacquirenode", &ActorCmd_FindReacquireNode, 0 },
  { "getreacquirenode", &ActorCmd_GetReacquireNode, 0 },
  { "usereacquirenode", &ActorCmd_UseReacquireNode, 0 },
  { "findreacquiredirectpath", &ActorCmd_FindReacquireDirectPath, 0 },
  { "trimpathtoattack", &ActorCmd_TrimPathToAttack, 0 },
  { "reacquiremove", &ActorCmd_ReacquireMove, 0 },
  { "findreacquireproximatepath", &ActorCmd_FindReacquireProximatePath, 0 },
  { "flagenemyunattackable", &ActorCmd_FlagEnemyUnattackable, 0 },
  { "clearpitchorient", &ActorCmd_ClearPitchOrient, 0 },
  { "setlookatanimnodes", &ActorCmd_SetLookAtAnimNodes, 0 },
  { "setlookat", &ActorCmd_SetLookAt, 0 },
  { "setlookatyawlimits", &ActorCmd_SetLookAtYawLimits, 0 },
  { "stoplookat", &ActorCmd_StopLookAt, 0 },
  { "cansee", &ActorCmd_CanSee, 0 },
  { "issuppressed", &ActorCmd_IsSuppressed, 0 },
  { "issuppressionwaiting", &ActorCmd_IsSuppressionWaiting, 0 },
  { "ismovesuppressed", &ActorCmd_IsMoveSuppressed, 0 },
  { "getclosestenemysqdist", &ActorCmd_GetClosestEnemySqDist, 0 },
  { "maymovetopoint", &ActorCmd_MayMoveToPoint, 0 },
  { "maymovefrompointtopoint", &ActorCmd_MayMoveFromPointToPoint, 0 },
  { "teleport", &ActorCmd_Teleport, 0 },
  { "forceteleport", &ActorCmd_ForceTeleport, 0 },
  { "withinapproxpathdist", &ActorCmd_WithinApproxPathDist, 0 },
  { "ispathdirect", &ActorCmd_IsPathDirect, 0 },
  { "allowedstances", &ActorCmd_AllowedStances, 0 },
  { "isstanceallowed", &ActorCmd_IsStanceAllowed, 0 },
  { "traversemode", &ActorCmd_TraverseMode, 0 },
  { "animmode", &ActorCmd_AnimMode, 0 },
  { "orientmode", &ActorCmd_OrientMode, 0 },
  { "getmotionangle", &ActorCmd_GetMotionAngle, 0 },
  { "getanglestolikelyenemypath", &ActorCmd_GetAnglesToLikelyEnemyPath, 0 },
  { "lerpposition", &ActorCmd_LerpPosition, 0 },
  { "predictoriginandangles", &ActorCmd_PredictOriginAndAngles, 0 },
  { "predictanim", &ActorCmd_PredictAnim, 0 },
  { "beginprediction", &ActorCmd_BeginPrediction, 0 },
  { "endprediction", &ActorCmd_EndPrediction, 0 },
  { "gethitenttype", &ActorCmd_GetHitEntType, 0 },
  { "gethityaw", &ActorCmd_GetHitYaw, 0 },
  { "getgroundenttype", &ActorCmd_GetGroundEntType, 0 },
  { "isdeflected", &ActorCmd_IsDeflected, 0 },
  { "animcustom", &ScrCmd_animcustom, 0 },
  { "canattackenemynode", &ScrCmd_CanAttackEnemyNode, 0 },
  // LWSS ADD FROM LATEST BLOPS MP RETAIL
  { "getpathlength", &ScrCmd_GetPathLength, 0 },
  { "calcpathlength", &ScrCmd_CalcPathLength, 0 },
  // LWSS END
  { "getnegotiationstartnode", &ScrCmd_GetNegotiationStartNode, 0 },
  { "getnegotiationendnode", &ScrCmd_GetNegotiationEndNode, 0 },
  { "checkprone", &ActorCmd_CheckProne, 0 },
  { "pushplayer", &ActorCmd_PushPlayer, 0 },
  { "setgoalnode", &ActorCmd_SetGoalNode, 0 },
  { "setgoalpos", &ActorCmd_SetGoalPos, 0 },
  { "setgoalentity", &ActorCmd_SetGoalEntity, 0 },
  { "setgoalvolume", &ActorCmd_SetGoalVolume, 0 },
  { "getgoalvolume", &ActorCmd_GetGoalVolume, 0 },
  { "cleargoalvolume", &ActorCmd_ClearGoalVolume, 0 },
  { "setfixednodesafevolume", &ActorCmd_SetFixedNodeSafeVolume, 0 },
  { "getfixednodesafevolume", &ActorCmd_GetFixedNodeSafeVolume, 0 },
  { "clearfixednodesafevolume", &ActorCmd_ClearFixedNodeSafeVolume, 0 },
  { "isingoal", &ActorCmd_IsInGoal, 0 },
  { "setruntopos", &ActorCmd_SetOverrideRunToPos, 0 },
  { "clearruntopos", &ActorCmd_ClearOverrideRunToPos, 0 },
  { "nearnode", &ActorCmd_NearNode, 0 },
  { "clearenemy", &ActorCmd_ClearEnemy, 0 },
  { "setentitytarget", &ActorCmd_SetEntityTarget, 0 },
  { "clearentitytarget", &ActorCmd_ClearEntityTarget, 0 },
  { "setpotentialthreat", &ActorCmd_SetPotentialThreat, 0 },
  { "clearpotentialthreat", &ActorCmd_ClearPotentialThreat, 0 },
  { "getperfectinfo", &ActorCmd_GetPerfectInfo, 0 },
  { "setflashbangimmunity", &ActorCmd_SetFlashbangImmunity, 0 },
  { "setflashbanged", &ActorCmd_SetFlashBanged, 0 },
  { "getflashbangedstrength", &ActorCmd_GetFlashBangedStrength, 0 },
  { "isknownenemyinradius", &ActorCmd_IsKnownEnemyInRadius, 0 },
  { "isknownenemyinvolume", &ActorCmd_IsKnownEnemyInVolume, 0 },
  { "settalktospecies", &ActorCmd_SetTalkToSpecies, 0 },
  { "knockback", &ActorCmd_Knockback, 0 },
  { "getdeltaturnyaw", &ActorCmd_GetDeltaTurnYaw, 0 },
  { "setentityowner", &ActorCmd_SetEntityOwner, 0 },
  { "clearentityowner", &ActorCmd_ClearEntityOwner, 0 },
  { "setanimstate", &ActorCmd_SetAnimState, 0 },
  { "setaimanimweights", &ActorCmd_SetAimAnimWeights, 0 },
  { "setturretanim", &ActorCmd_SetTurretAnim, 0 },
  { "finishactordamage", &ActorCmd_finishActorDamage, 0 },
  { "dumphistory", &ActorCmd_DumpHistory, 0 }
};





void(__cdecl *__cdecl Actor_GetMethod(const char **pName))(scr_entref_t)
{
    unsigned int i; // [esp+18h] [ebp-4h]

    if (DB_IsIW4CampaignSession() && !I_stricmp(*pName, "setturretanim"))
    {
        // MW2's actor method assigns the turret animation root consumed by
        // Actor_Turret_PostThink. The CoD4 SP command is the shared engine
        // implementation; accept the retail camel-case script spelling.
        *pName = "setturretanim";
        return &ActorCmd_SetTurretAnim;
    }

    if (DB_IsIW4CampaignSession() && !I_stricmp(*pName, "pickupgrenade"))
    {
        // MW2 animscripts use pickUpGrenade's camel-case spelling while the
        // shared actor method table stores its native name in lowercase.
        *pName = "pickupgrenade";
        return &ActorCmd_PickUpGrenade;
    }

    // IW4's Actor.SetLookAtEntity has optional-entity semantics that differ
    // from the position-based CoD4/T4 look-at methods below.
    if (DB_IsIW4CampaignSession() && !strcmp(*pName, "setlookatentity"))
    {
        *pName = "setlookatentity";
        return &ActorCmd_SetLookAtEntity;
    }
    if (DB_IsIW4CampaignSession() && !strcmp(*pName, "setdefaultaimlimits"))
    {
        *pName = "setdefaultaimlimits";
        return &ActorCmd_SetDefaultAimLimits;
    }
    if (DB_IsIW4CampaignSession() && !strcmp(*pName, "checkgrenadethrowpos"))
    {
        *pName = "checkgrenadethrowpos";
        return &ActorCmd_CheckGrenadeThrowPosIw4;
    }
    if (DB_IsIW4CampaignSession() && !strcmp(*pName, "checkgrenadethrow"))
    {
        *pName = "checkgrenadethrow";
        return &ActorCmd_CheckGrenadeThrowIw4;
    }
    if (DB_IsIW4CampaignSession() && !strcmp(*pName, "isgrenadepossafe"))
    {
        *pName = "isgrenadepossafe";
        return &ActorCmd_IsGrenadePosSafe;
    }
    if (DB_IsIW4CampaignSession() && !strcmp(*pName, "comparenodedirtopathdir"))
    {
        *pName = "comparenodedirtopathdir";
        return &ActorCmd_CompareNodeDirToPathDir;
    }
    if (DB_IsIW4CampaignSession() && !strcmp(*pName, "getdoorpathnode"))
    {
        *pName = "getdoorpathnode";
        return &ActorCmd_GetDoorPathNode;
    }
    if (DB_IsIW4CampaignSession() && !strcmp(*pName, "iscovervalidagainstenemy"))
    {
        *pName = "iscovervalidagainstenemy";
        return &ActorCmd_IsCoverValidAgainstEnemy;
    }
    if (DB_IsIW4CampaignSession() && !strcmp(*pName, "isinscriptedstate"))
    {
        *pName = "isinscriptedstate";
        return &ActorCmd_IsInScriptedState;
    }
    if (DB_IsIW4CampaignSession() && !strcmp(*pName, "lastknownpos"))
    {
        *pName = "lastknownpos";
        return &ActorCmd_LastKnownPos;
    }
    if (DB_IsIW4CampaignSession() && !strcmp(*pName, "findshufflecovernode"))
    {
        *pName = "findshufflecovernode";
        return &ActorCmd_FindShuffleCoverNode;
    }
    if (DB_IsIW4CampaignSession() && !strcmp(*pName, "atdangerousnode"))
    {
        *pName = "atdangerousnode";
        return &ActorCmd_AtDangerousNode;
    }
    if (DB_IsIW4CampaignSession() && !strcmp(*pName, "safeteleport"))
    {
        *pName = "safeteleport";
        return &ActorCmd_SafeTeleport;
    }
    if (DB_IsIW4CampaignSession() && !strcmp(*pName, "shoot"))
    {
        *pName = "shoot";
        return &ActorCmd_Shoot;
    }
    if (DB_IsIW4CampaignSession() && !strcmp(*pName, "shootblank"))
    {
        *pName = "shootblank";
        return &ActorCmd_ShootBlank;
    }
    if (DB_IsIW4CampaignSession() && !strcmp(*pName, "dropweapon"))
    {
        *pName = "dropweapon";
        return &ActorCmd_DropWeapon;
    }
    if (DB_IsIW4CampaignSession() && !strcmp(*pName, "isknownenemyinradius"))
    {
        *pName = "isknownenemyinradius";
        return &ActorCmd_IsKnownEnemyInRadius;
    }
    if (DB_IsIW4CampaignSession() && !strcmp(*pName, "isknownenemyinvolume"))
    {
        *pName = "isknownenemyinvolume";
        return &ActorCmd_IsKnownEnemyInVolume;
    }
    if (DB_IsIW4CampaignSession() && !strcmp(*pName, "setfixednodesafevolume"))
    {
        *pName = "setfixednodesafevolume";
        return &ActorCmd_SetFixedNodeSafeVolume;
    }
    if (DB_IsIW4CampaignSession() && !strcmp(*pName, "clearfixednodesafevolume"))
    {
        *pName = "clearfixednodesafevolume";
        return &ActorCmd_ClearFixedNodeSafeVolume;
    }
    if (DB_IsIW4CampaignSession() && !strcmp(*pName, "setflashbanged"))
    {
        *pName = "setflashbanged";
        return &ActorCmd_SetFlashBanged;
    }
    if (DB_IsIW4CampaignSession() && !strcmp(*pName, "getmuzzlepos"))
    {
        *pName = "getmuzzlepos";
        return &ActorCmd_GetMuzzlePos;
    }
    if (DB_IsIW4CampaignSession() && !strcmp(*pName, "getmuzzlesideoffsetpos"))
    {
        *pName = "getmuzzlesideoffsetpos";
        return &ActorCmd_GetMuzzleSideOffsetPos;
    }
    if (DB_IsIW4CampaignSession() && !strcmp(*pName, "getmuzzleangle"))
    {
        *pName = "getmuzzleangle";
        return &ActorCmd_GetMuzzleAngle;
    }
    if (DB_IsIW4CampaignSession() && !strcmp(*pName, "lastknowntime"))
    {
        *pName = "lastknowntime";
        return &ActorCmd_LastKnownTime;
    }
    if (DB_IsIW4CampaignSession() && !strcmp(*pName, "shouldfacemotion"))
    {
        *pName = "shouldfacemotion";
        return &ActorCmd_ShouldFaceMotion;
    }
    if (DB_IsIW4CampaignSession() && !strcmp(*pName, "nearclaimnode"))
    {
        *pName = "nearclaimnode";
        return &ActorCmd_NearClaimNode;
    }
    if (DB_IsIW4CampaignSession() && !strcmp(*pName, "seerecently"))
    {
        *pName = "seerecently";
        return &ActorCmd_SeeRecently;
    }
    if (DB_IsIW4CampaignSession() && !strcmp(*pName, "cansee"))
    {
        *pName = "cansee";
        return &ActorCmd_CanSee;
    }
    if (DB_IsIW4CampaignSession() && !strcmp(*pName, "issuppressed"))
    {
        *pName = "issuppressed";
        return &ActorCmd_IsSuppressed;
    }
    if (DB_IsIW4CampaignSession() && !strcmp(*pName, "issuppressionwaiting"))
    {
        *pName = "issuppressionwaiting";
        return &ActorCmd_IsSuppressionWaiting;
    }
    if (DB_IsIW4CampaignSession() && !strcmp(*pName, "ismovesuppressed"))
    {
        *pName = "ismovesuppressed";
        return &ActorCmd_IsMoveSuppressed;
    }
    if (DB_IsIW4CampaignSession() && !strcmp(*pName, "setgoalpos"))
    {
        *pName = "setgoalpos";
        return &ActorCmd_SetGoalPos;
    }
    if (DB_IsIW4CampaignSession() && !strcmp(*pName, "setgoalentity"))
    {
        *pName = "setgoalentity";
        return &ActorCmd_SetGoalEntity;
    }
    if (DB_IsIW4CampaignSession() && !strcmp(*pName, "setgoalnode"))
    {
        *pName = "setgoalnode";
        return &ActorCmd_SetGoalNode;
    }
    if (DB_IsIW4CampaignSession() && !strcmp(*pName, "setgoalvolume"))
    {
        *pName = "setgoalvolume";
        return &ActorCmd_SetGoalVolume;
    }
    if (DB_IsIW4CampaignSession() && !strcmp(*pName, "getgoalvolume"))
    {
        *pName = "getgoalvolume";
        return &ActorCmd_GetGoalVolume;
    }
    if (DB_IsIW4CampaignSession() && !strcmp(*pName, "cleargoalvolume"))
    {
        *pName = "cleargoalvolume";
        return &ActorCmd_ClearGoalVolume;
    }
    if (DB_IsIW4CampaignSession() && !strcmp(*pName, "startcoverarrival"))
    {
        *pName = "startcoverarrival";
        return &ActorCmd_StartCoverArrival;
    }
    if (DB_IsIW4CampaignSession() && !strcmp(*pName, "starttraversearrival"))
    {
        *pName = "starttraversearrival";
        return &ActorCmd_StartTraverseArrival;
    }
    if (DB_IsIW4CampaignSession() && !strcmp(*pName, "setruntopos"))
    {
        *pName = "setruntopos";
        return &ActorCmd_SetOverrideRunToPos;
    }
    if (DB_IsIW4CampaignSession() && !strcmp(*pName, "getnegotiationstartnode"))
    {
        *pName = "getnegotiationstartnode";
        return &ScrCmd_GetNegotiationStartNode;
    }
    if (DB_IsIW4CampaignSession() && !strcmp(*pName, "getnegotiationendnode"))
    {
        *pName = "getnegotiationendnode";
        return &ScrCmd_GetNegotiationEndNode;
    }
    if (DB_IsIW4CampaignSession() && !strcmp(*pName, "maymovetopoint"))
    {
        *pName = "maymovetopoint";
        return &ActorCmd_MayMoveToPoint;
    }
    if (DB_IsIW4CampaignSession() && !strcmp(*pName, "maymovefrompointtopoint"))
    {
        *pName = "maymovefrompointtopoint";
        return &ActorCmd_MayMoveFromPointToPoint;
    }
    if (DB_IsIW4CampaignSession() && !strcmp(*pName, "getanglestolikelyenemypath"))
    {
        *pName = "getanglestolikelyenemypath";
        return &ActorCmd_GetAnglesToLikelyEnemyPath;
    }
    if (DB_IsIW4CampaignSession() && !strcmp(*pName, "getmotionangle"))
    {
        *pName = "getmotionangle";
        return &ActorCmd_GetMotionAngle;
    }
    if (DB_IsIW4CampaignSession() && !I_stricmp(*pName, "canattackenemynode"))
    {
        *pName = "canattackenemynode";
        return &ScrCmd_CanAttackEnemyNode;
    }
    if (DB_IsIW4CampaignSession() && !strcmp(*pName, "allowedstances"))
    {
        *pName = "allowedstances";
        return &ActorCmd_AllowedStances;
    }
    if (DB_IsIW4CampaignSession() && !strcmp(*pName, "isstanceallowed"))
    {
        *pName = "isstanceallowed";
        return &ActorCmd_IsStanceAllowed;
    }
    if (DB_IsIW4CampaignSession() && !strcmp(*pName, "pushplayer"))
    {
        *pName = "pushplayer";
        return &ActorCmd_PushPlayer;
    }
    if (DB_IsIW4CampaignSession() && !strcmp(*pName, "teleport"))
    {
        *pName = "teleport";
        return &ActorCmd_Teleport;
    }
    if (DB_IsIW4CampaignSession() && !strcmp(*pName, "forceteleport"))
    {
        *pName = "forceteleport";
        return &ActorCmd_ForceTeleport;
    }
    if (DB_IsIW4CampaignSession() && !strcmp(*pName, "animcustom"))
    {
        *pName = "animcustom";
        return &ScrCmd_animcustom;
    }
    if (DB_IsIW4CampaignSession() && !strcmp(*pName, "orientmode"))
    {
        *pName = "orientmode";
        return &ActorCmd_OrientMode;
    }
    if (DB_IsIW4CampaignSession() && !strcmp(*pName, "animmode"))
    {
        *pName = "animmode";
        return &ActorCmd_AnimMode;
    }
    if (DB_IsIW4CampaignSession() && !I_stricmp(*pName, "traversemode"))
    {
        *pName = "traversemode";
        return &ActorCmd_TraverseMode;
    }
    if (DB_IsIW4CampaignSession() && !strcmp(*pName, "melee"))
    {
        *pName = "melee";
        return &ActorCmd_Melee;
    }
    if (DB_IsIW4CampaignSession() && !I_stricmp(*pName, "canshoot"))
    {
        *pName = "canshoot";
        return &ActorCmd_CanShoot;
    }
    if (DB_IsIW4CampaignSession() && !strcmp(*pName, "canshootenemy"))
    {
        *pName = "canshootenemy";
        return &ActorCmd_CanShootEnemy;
    }
    if (DB_IsIW4CampaignSession() && !strcmp(*pName, "throwgrenade"))
    {
        *pName = "throwgrenade";
        return &ActorCmd_ThrowGrenade;
    }
    if (DB_IsIW4CampaignSession() && !strcmp(*pName, "clearenemy"))
    {
        *pName = "clearenemy";
        return &ActorCmd_ClearEnemy;
    }
    if (DB_IsIW4CampaignSession() && !strcmp(*pName, "clearentitytarget"))
    {
        *pName = "clearentitytarget";
        return &ActorCmd_ClearEntityTarget;
    }
    if (DB_IsIW4CampaignSession() && !strcmp(*pName, "setentitytarget"))
    {
        *pName = "setentitytarget";
        return &ActorCmd_SetEntityTarget;
    }
    if (DB_IsIW4CampaignSession() && !strcmp(*pName, "flagenemyunattackable"))
    {
        *pName = "flagenemyunattackable";
        return &ActorCmd_FlagEnemyUnattackable;
    }
    if (DB_IsIW4CampaignSession() && !strcmp(*pName, "reacquirestep"))
    {
        *pName = "reacquirestep";
        return &ActorCmd_ReacquireStep;
    }
    if (DB_IsIW4CampaignSession() && !strcmp(*pName, "findreacquiredirectpath"))
    {
        *pName = "findreacquiredirectpath";
        return &ActorCmd_FindReacquireDirectPath;
    }
    if (DB_IsIW4CampaignSession() && !strcmp(*pName, "findreacquireproximatepath"))
    {
        *pName = "findreacquireproximatepath";
        return &ActorCmd_FindReacquireProximatePath;
    }
    if (DB_IsIW4CampaignSession() && !strcmp(*pName, "trimpathtoattack"))
    {
        *pName = "trimpathtoattack";
        return &ActorCmd_TrimPathToAttack;
    }
    if (DB_IsIW4CampaignSession() && !strcmp(*pName, "reacquiremove"))
    {
        *pName = "reacquiremove";
        return &ActorCmd_ReacquireMove;
    }
    if (DB_IsIW4CampaignSession() && !strcmp(*pName, "nearnode"))
    {
        *pName = "nearnode";
        return &ActorCmd_NearNode;
    }

    // The entries above are the explicit IW4 actor surface. Do not fall
    // through to CoD4-only entries in actorMethods when the active provider is
    // IW4; its remaining methods are resolved by the provider script table.
    if (DB_IsIW4CampaignSession())
        return nullptr;

    for (i = 0; i < ARRAY_COUNT(actorMethods); ++i)
    {
        if (!strcmp(*pName, actorMethods[i].actionString))
        {
            *pName = actorMethods[i].actionString;
            return actorMethods[i].actionFunc;
        }
    }
    return 0;
}

void __cdecl ActorCmd_BeginPrediction(scr_entref_t entref)
{
    Actor_BeginPrediction(Actor_Get(entref));
}

void __cdecl ActorCmd_EndPrediction(scr_entref_t entref)
{
    Actor_EndPrediction(Actor_Get(entref));
}

void __cdecl ActorCmd_StartCoverArrival(scr_entref_t entref)
{
    actor_s *self; // [esp+8h] [ebp-4h]

    self = Actor_Get(entref);
    Actor_StartArrivalState(self, AIS_COVERARRIVAL);
}

actor_s *__fastcall Actor_Get(scr_entref_t entref)
{
    if ( !entref.classnum )
    {
        if ( entref.entnum >= MAX_GENTITIES
            && !Assert_MyHandler(
                        "C:\\projects_pc\\cod\\codsrc\\src\\game\\actor_script_cmd.cpp",
                        89,
                        0,
                        "%s",
                        "entref.entnum < MAX_GENTITIES") )
        {
            __debugbreak();
        }
        if ( g_entities[entref.entnum].actor )
            return g_entities[entref.entnum].actor;
    }
    Scr_ObjectError("not an actor", SCRIPTINSTANCE_SERVER);
    return 0;
}

void __fastcall Actor_StartArrivalState(actor_s *self, ai_state_t newState)
{
    float *currentOrigin; // [esp+1Ch] [ebp-20h]
    float startPos[3]; // [esp+20h] [ebp-1Ch] BYREF
    float angles[3]; // [esp+2Ch] [ebp-10h]
    gentity_s *ent; // [esp+38h] [ebp-4h]

    ent = self->ent;
    if ( !ent && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game\\actor_script_cmd.cpp", 179, 0, "%s", "ent") )
        __debugbreak();
    if ( newState > AIS_DEATH )
    {
        Actor_PushState(self, newState);
        goto LABEL_9;
    }
    if ( !self->simulatedStateLevel )
    {
        Actor_SetState(self, newState);
LABEL_9:
        Scr_GetVector(0, startPos, SCRIPTINSTANCE_SERVER);
        currentOrigin = ent->r.currentOrigin;
        self->arrivalInfo.animscriptOverrideOriginError[0] = startPos[0] - ent->r.currentOrigin[0];
        self->arrivalInfo.animscriptOverrideOriginError[1] = startPos[1] - currentOrigin[1];
        self->arrivalInfo.animscriptOverrideOriginError[2] = startPos[2] - currentOrigin[2];
        angles[0] = 0.0f;
        angles[1] = Scr_GetFloat(1u, SCRIPTINSTANCE_SERVER);
        angles[2] = 0.0f;
        self->Physics.vVelocity[0] = 0.0f;
        self->Physics.vVelocity[1] = 0.0f;
        self->Physics.vVelocity[2] = 0.0f;
        self->Physics.vWishDelta[0] = 0.0f;
        self->Physics.vWishDelta[1] = 0.0f;
        self->Physics.vWishDelta[2] = 0.0f;
        self->ScriptOrient.eMode = AI_ORIENT_INVALID;
        Actor_SetDesiredAngles(&self->CodeOrient, angles[0], angles[1]);
        Actor_SetDesiredAngles(&self->ScriptOrient, angles[0], angles[1]);
        Actor_ClearPath(self);
    }
}

void __cdecl ActorCmd_StartTraverseArrival(scr_entref_t entref)
{
    actor_s *self; // [esp+8h] [ebp-4h]

    self = Actor_Get(entref);
    Actor_StartArrivalState(self, AIS_NEGOTIATION);
}

void __cdecl ActorCmd_Melee(scr_entref_t entref)
{
    actor_s *self; // [esp+0h] [ebp-14h]
    gentity_s *hitEnt; // [esp+4h] [ebp-10h]
    float direction[3]; // [esp+8h] [ebp-Ch] BYREF

    self = Actor_Get(entref);
    const dvar_s *meleeDiagnostics = Dvar_FindVar("iw3_campaignMeleeDiagnostics");
    gentity_s *target = meleeDiagnostics && meleeDiagnostics->current.enabled
        ? Actor_GetTargetEntity(self) : nullptr;
    const int targetHealthBefore = target ? target->health : -1;
    if ( Scr_GetNumParam(SCRIPTINSTANCE_SERVER) )
    {
        Scr_GetVector(0, direction, SCRIPTINSTANCE_SERVER);
        hitEnt = Actor_Melee(self, direction);
    }
    else
    {
        hitEnt = Actor_Melee(self, 0);
    }
    if (meleeDiagnostics && meleeDiagnostics->current.enabled && self && self->ent)
    {
        const int targetHealthAfter = target ? target->health : -1;
        char message[768];
        Com_sprintf(message, sizeof(message),
            "IW3 campaign native melee callback: actor %d target %d result %d targetHealthBefore %d targetHealthAfter %d origin [%.1f %.1f %.1f].",
            self->ent->s.number, target ? target->s.number : -1,
            hitEnt ? hitEnt->s.number : -1, targetHealthBefore, targetHealthAfter,
            self->ent->r.currentOrigin[0], self->ent->r.currentOrigin[1], self->ent->r.currentOrigin[2]);
        IW3Campaign_WriteMeleeDiagnostic(message);
    }
    if ( hitEnt )
        Scr_AddEntity(hitEnt, SCRIPTINSTANCE_SERVER);
}

void __cdecl ActorCmd_ReacquireStep(scr_entref_t entref)
{
    unsigned __int8 v1; // al
    float fDist; // [esp+0h] [ebp-Ch]
    actor_s *self; // [esp+8h] [ebp-4h]

    self = Actor_Get(entref);
    fDist = Scr_GetFloat(0, SCRIPTINSTANCE_SERVER);
    v1 = Actor_Exposed_ReacquireStepMove(self, fDist);
    Scr_AddBool(v1, SCRIPTINSTANCE_SERVER);
}

void __cdecl ActorCmd_FindReacquireNode(scr_entref_t entref)
{
    actor_s *self; // [esp+8h] [ebp-4h]

    self = Actor_Get(entref);
    Actor_Exposed_FindReacquireNode(self);
}

void __cdecl ActorCmd_GetReacquireNode(scr_entref_t entref)
{
    actor_s *self; // [esp+0h] [ebp-8h]
    pathnode_t *pNode; // [esp+4h] [ebp-4h]

    self = Actor_Get(entref);
    pNode = Actor_Exposed_GetReacquireNode(self);
    if ( pNode )
        Scr_AddPathnode(pNode);
}

void __cdecl ActorCmd_UseReacquireNode(scr_entref_t entref)
{
    pathnode_t *Pathnode; // eax
    unsigned __int8 v2; // al
    actor_s *self; // [esp+8h] [ebp-4h]

    self = Actor_Get(entref);
    if ( Actor_KeepClaimedNode(self) )
        Scr_Error("cannot change node when keepclaimednode is set", 0);
    Pathnode = Scr_GetPathnode(0, SCRIPTINSTANCE_SERVER);
    v2 = Actor_Exposed_UseReacquireNode(self, Pathnode);
    Scr_AddBool(v2, SCRIPTINSTANCE_SERVER);
}

void __cdecl ActorCmd_FindReacquireDirectPath(scr_entref_t entref)
{
    actor_s *self; // [esp+0h] [ebp-8h]
    bool ignoreSuppression; // [esp+7h] [ebp-1h]

    self = Actor_Get(entref);
    ignoreSuppression = 0;
    if ( Scr_GetNumParam(SCRIPTINSTANCE_SERVER) )
        ignoreSuppression = Scr_GetInt(0, SCRIPTINSTANCE_SERVER) != 0;
    Actor_Exposed_FindReacquireDirectPath(self, ignoreSuppression);
}

void __cdecl ActorCmd_FindReacquireProximatePath(scr_entref_t entref)
{
    actor_s *self; // [esp+0h] [ebp-8h]
    bool ignoreSuppression; // [esp+7h] [ebp-1h]

    self = Actor_Get(entref);
    ignoreSuppression = 0;
    if ( Scr_GetNumParam(SCRIPTINSTANCE_SERVER) )
        ignoreSuppression = Scr_GetInt(0, SCRIPTINSTANCE_SERVER) != 0;
    Actor_Exposed_FindReacquireProximatePath(self, ignoreSuppression);
}

void __cdecl ActorCmd_TrimPathToAttack(scr_entref_t entref)
{
    unsigned int v1; // eax
    actor_s *self; // [esp+8h] [ebp-4h]

    self = Actor_Get(entref);
    if ( !Actor_MayReacquireMove(self) )
        Scr_Error("TrimPathToAttack may only called after calling FindReacquireDirectPath or FindReacquireProximatePath", 0);
    v1 = Actor_TrimPathToAttack(self);
    Scr_AddBool(v1, SCRIPTINSTANCE_SERVER);
}

void __cdecl ActorCmd_ReacquireMove(scr_entref_t entref)
{
    unsigned __int8 started; // al
    actor_s *self; // [esp+8h] [ebp-4h]

    self = Actor_Get(entref);
    if ( !Actor_MayReacquireMove(self) )
        Scr_Error("ReacquireMove may only called after calling FindReacquireDirectPath or FindReacquireProximatePath", 0);
    started = Actor_Exposed_StartReacquireMove(self);
    Scr_AddBool(started, SCRIPTINSTANCE_SERVER);
}

void __cdecl ActorCmd_FlagEnemyUnattackable(scr_entref_t entref)
{
    actor_s *self; // [esp+8h] [ebp-4h]

    self = Actor_Get(entref);
    Actor_FlagEnemyUnattackable(self);
}

void __cdecl ActorCmd_ClearPitchOrient(scr_entref_t entref)
{
    actor_s *v1; // eax

    v1 = Actor_Get(entref);
    v1->ProneInfo.prone = 0;
    v1->ProneInfo.orientPitch = 0;
}

void __cdecl ActorCmd_SetLookAtAnimNodes(scr_entref_t entref)
{
    XAnimTree_s *tree; // [esp+Ch] [ebp-14h]
    actor_s *self; // [esp+10h] [ebp-10h]
    unsigned __int16 animRight; // [esp+14h] [ebp-Ch]
    unsigned __int16 animStraight; // [esp+18h] [ebp-8h]
    unsigned __int16 animLeft; // [esp+1Ch] [ebp-4h]

    self = Actor_Get(entref);
    tree = G_GetActorAnimTree(self);
    animStraight = Scr_GetAnim(0, tree, SCRIPTINSTANCE_SERVER).index;
    animLeft = Scr_GetAnim(1u, tree, SCRIPTINSTANCE_SERVER).index;
    animRight = Scr_GetAnim(2u, tree, SCRIPTINSTANCE_SERVER).index;
    Actor_SetLookAtAnimNodes(self, animStraight, animLeft, animRight);
}

void __cdecl ActorCmd_SetLookAt(scr_entref_t entref)
{
    float pfPosition[3]; // [esp+4h] [ebp-14h] BYREF
    float fTurnAccel; // [esp+10h] [ebp-8h]
    actor_s *self; // [esp+14h] [ebp-4h]

    fTurnAccel = 0.0f;
    self = Actor_Get(entref);
    if ( !self->lookAtInfo.bLookAtSetup )
        Scr_Error("LookAt Called without setLookAtAnimNodes being called first.", 0);
    Scr_GetVector(0, pfPosition, SCRIPTINSTANCE_SERVER);
    if ( (unsigned int)Scr_GetNumParam(SCRIPTINSTANCE_SERVER) > 1 )
        fTurnAccel = Scr_GetFloat(1u, SCRIPTINSTANCE_SERVER);
    Actor_SetLookAt(self, pfPosition, fTurnAccel);
}

void __cdecl ActorCmd_SetLookAtEntity(scr_entref_t entref)
{
    actor_s *self = Actor_Get(entref);
    const int numParams = Scr_GetNumParam(SCRIPTINSTANCE_SERVER);

    // MW2 uses the no-argument form to stop tracking the previous entity.
    if (numParams == 0)
    {
        Actor_StopLookAt(self, 0.0f);
        return;
    }

    if (!self->lookAtInfo.bLookAtSetup && DB_IsIW4CampaignSession())
    {
        // IW4 setLookAtEntity stores a live entity target without requiring
        // script-authored look-at animation nodes. Enable the shared turn
        // angle update using Actor_InitLookAt's default limits; leave the
        // animation node indices untouched.
        self->lookAtInfo.bLookAtSetup = 1;
    }
    if (!self->lookAtInfo.bLookAtSetup)
        Scr_Error("LookAt Called without setLookAtAnimNodes being called first.", 0);

    gentity_s *target = Scr_GetEntity(0);
    if (!target)
        Scr_Error("setLookAtEntity requires an entity target.", 0);

    // Actor_SetLookAt clears any prior entity target. Set the new sidecar
    // handle after initializing its current position so subsequent actor
    // updates can follow the target as it moves.
    Actor_SetLookAt(self, target->r.currentOrigin, 0.0f);
    T4ActorScriptExtension *extension = T4Actor_GetScriptExtension(self);
    extension->lookAtEntityTarget.setEnt(target);
    extension->hasLookAtEntityTarget = true;
}

void __cdecl ActorCmd_IsInScriptedState(scr_entref_t entref)
{
    actor_s *self = Actor_Get(entref);
    // IW4's predicate also covers the AIS_CUSTOMANIM state pushed by
    // animcustom(), which the shared CoD4/MP helper does not include.
    const bool scripted = Actor_InScriptedState(self)
        || Actor_IsStateOnStack(self, AIS_CUSTOMANIM) != 0;
    Scr_AddBool(scripted, SCRIPTINSTANCE_SERVER);
}

void __cdecl ActorCmd_LastKnownPos(scr_entref_t entref)
{
    actor_s *self = Actor_Get(entref);
    gentity_s *targetEnt = Scr_GetEntity(0);
    if (!targetEnt)
    {
        Scr_Error("lastKnownPos requires an entity target.", 0);
        return;
    }

    if (!targetEnt->sentient)
    {
        // IW4 animscripts call lastKnownPos for script movers as well as
        // sentients. Script movers have no sentientInfo slot, so use their
        // live engine origin, matching the no-history fallback below.
        Scr_AddVector(targetEnt->r.currentOrigin, SCRIPTINSTANCE_SERVER);
        return;
    }

    sentient_s *target = targetEnt->sentient;
    const int targetIndex = static_cast<int>(target - level.sentients);
    if (targetIndex < 0 || targetIndex >= MAX_SENTIENTS)
    {
        Scr_Error("lastKnownPos target is outside the sentient table.", 0);
        return;
    }

    float position[3];
    const sentient_info_t &info = self->sentientInfo[targetIndex];
    if (info.lastKnownPosTime > 0 && !info.VisCache.bVisible
        && level.time > info.lastKnownPosTime)
    {
        Vec3Copy(info.vLastKnownPos, position);
    }
    else
    {
        Sentient_GetOrigin(target, position);
    }

    Scr_AddVector(position, SCRIPTINSTANCE_SERVER);
}

void __cdecl ActorCmd_SetLookAtYawLimits(scr_entref_t entref)
{
    float fAnimYawLimit; // [esp+0h] [ebp-10h]
    float fYawLimit; // [esp+4h] [ebp-Ch]
    float fBlendTime; // [esp+8h] [ebp-8h]
    actor_s *self; // [esp+Ch] [ebp-4h]

    self = Actor_Get(entref);
    fBlendTime = Scr_GetFloat(2u, SCRIPTINSTANCE_SERVER);
    fYawLimit = Scr_GetFloat(1u, SCRIPTINSTANCE_SERVER);
    fAnimYawLimit = Scr_GetFloat(0, SCRIPTINSTANCE_SERVER);
    Actor_SetLookAtYawLimits(self, fAnimYawLimit, fYawLimit, fBlendTime);
}

void __cdecl ActorCmd_StopLookAt(scr_entref_t entref)
{
    float fTurnAccel; // [esp+4h] [ebp-8h]
    actor_s *self; // [esp+8h] [ebp-4h]

    fTurnAccel = 0.0f;
    self = Actor_Get(entref);
    if ( Scr_GetNumParam(SCRIPTINSTANCE_SERVER) )
        fTurnAccel = Scr_GetFloat(0, SCRIPTINSTANCE_SERVER);
    Actor_StopLookAt(self, fTurnAccel);
}

void __cdecl ActorCmd_CanSee(scr_entref_t entref)
{
    char CanSeeSentient; // al
    gentity_s *pOther; // [esp+Ch] [ebp-10h]
    unsigned __int8 bVisible; // [esp+13h] [ebp-9h]
    actor_s *self; // [esp+14h] [ebp-8h]
    int iLatency; // [esp+18h] [ebp-4h]

    PROF_SCOPED("ActorCmd_CanSee");

    self = Actor_Get(entref);
    pOther = Scr_GetEntity(0);
    if ( !pOther
        && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game\\actor_script_cmd.cpp", 1152, 0, "%s", "pOther") )
    {
        __debugbreak();
    }
    if ( pOther->sentient )
    {
        if ( (unsigned int)Scr_GetNumParam(SCRIPTINSTANCE_SERVER) <= 1 )
        {
            CanSeeSentient = Actor_CanSeeSentient(self, pOther->sentient, 250);
        }
        else
        {
            iLatency = (int)(Scr_GetFloat(1u, SCRIPTINSTANCE_SERVER) * 1000.0);
            CanSeeSentient = Actor_CanSeeSentient(self, pOther->sentient, iLatency);
        }
        bVisible = CanSeeSentient;
    }
    else
    {
        bVisible = Actor_CanSeeEntity(self, pOther);
    }
    if (ActorCmd_TraceBogBActor(self))
        Com_Printf(CON_CHANNEL_AI, "BogB canSee actor %u target %u result %d time %d.\n",
            self->ent->s.number, pOther->s.number, bVisible, level.time);
    Scr_AddBool(bVisible, SCRIPTINSTANCE_SERVER);
}

void __cdecl ActorCmd_MayMoveToPoint(scr_entref_t entref)
{
    bool ignoreActors; // [esp+44h] [ebp-28h]
    bool checkDrop; // [esp+48h] [ebp-24h]
    float vPoint[3]; // [esp+50h] [ebp-1Ch] BYREF
    actor_s *self; // [esp+5Ch] [ebp-10h]
    float myPos[3]; // [esp+60h] [ebp-Ch] BYREF

    PROF_SCOPED("MayMoveToPoint");

    self = Actor_Get(entref);
    Scr_GetVector(0, vPoint, SCRIPTINSTANCE_SERVER);
    checkDrop = (unsigned int)Scr_GetNumParam(SCRIPTINSTANCE_SERVER) <= 1
                     || Scr_GetInt(1u, SCRIPTINSTANCE_SERVER) != 0;
    ignoreActors = DB_IsIW4CampaignSession()
        && (unsigned int)Scr_GetNumParam(SCRIPTINSTANCE_SERVER) > 2
        && Scr_GetInt(2u, SCRIPTINSTANCE_SERVER) != 0;
    if ( self->ent->tagInfo )
    {
        DEBUGMAYMOVE(self->ent->r.currentOrigin, vPoint, colorMagenta, DEBUGMAYMOVE_LIFTED);
        Scr_AddInt(0, SCRIPTINSTANCE_SERVER);
    }
    else
    {
        Sentient_GetOrigin(self->sentient, myPos);
        if ( MayMove_TraceCheck(self, myPos, vPoint, 1, checkDrop, ignoreActors) )
        {
            self->mayMoveTime = level.time;
            DEBUGMAYMOVE(self->ent->r.currentOrigin, vPoint, colorGreen, DEBUGMAYMOVE_LIFTED);
            Scr_AddInt(1, SCRIPTINSTANCE_SERVER);
        }
        else
        {
            Scr_AddInt(0, SCRIPTINSTANCE_SERVER);
        }
    }
}

void __cdecl DEBUGMAYMOVE(
                const float *vec1,
                const float *vec2,
                const float *color,
                DEBUGMAYMOVE_LIFT_ENUM liftBehavior)
{
    float from[3]; // [esp+0h] [ebp-18h] BYREF
    float to[3]; // [esp+Ch] [ebp-Ch] BYREF

    if ( ai_debugMayMove->current.enabled )
    {
        from[0] = *vec1;
        from[1] = vec1[1];
        from[2] = vec1[2];
        to[0] = *vec2;
        to[1] = vec2[1];
        to[2] = vec2[2];
        if ( liftBehavior == DEBUGMAYMOVE_LIFTED )
        {
            from[2] = from[2] + 32.0;
            to[2] = to[2] + 32.0;
        }
        G_DebugLineWithDuration(from, to, color, 0, 100);
    }
}

int __cdecl MayMove_TraceCheck(
    actor_s *self,
    float *vStart,
    float *vEnd,
    int allowStartSolid,
    int checkDrop,
    int ignoreActors)
{
    float vTraceEndPos[3]; // [esp+78h] [ebp-68h] BYREF
    float stepheight; // [esp+84h] [ebp-5Ch]
    float vPointHigh[3]; // [esp+88h] [ebp-58h] BYREF
    float MAX_FALL_HEIGHT; // [esp+94h] [ebp-4Ch]
    trace_t results; // [esp+98h] [ebp-48h] BYREF
    float vPointLow[3]; // [esp+D4h] [ebp-Ch] BYREF
    int traceMask;

    MAX_FALL_HEIGHT = 32.0f;
    if ( !self
        && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game\\actor_script_cmd.cpp", 1360, 0, "%s", "self") )
    {
        __debugbreak();
    }
    if ( !vStart
        && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game\\actor_script_cmd.cpp", 1361, 0, "%s", "vStart") )
    {
        __debugbreak();
    }
    if ( !vEnd
        && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game\\actor_script_cmd.cpp", 1362, 0, "%s", "vEnd") )
    {
        __debugbreak();
    }
    traceMask = self->Physics.iTraceMask;
    if (DB_IsIW4CampaignSession())
    {
        const int actorCollisionMask = CONTENTS_PLAYER | CONTENTS_ACTOR;
        traceMask = ignoreActors
            ? traceMask & ~actorCollisionMask
            : traceMask | actorCollisionMask;
    }
    vPointHigh[0] = *vEnd;
    vPointHigh[1] = vEnd[1];
    vPointHigh[2] = vEnd[2];
    vPointLow[0] = *vEnd;
    vPointLow[1] = vEnd[1];
    vPointLow[2] = vEnd[2];
    vPointHigh[2] = vPointHigh[2] + 48.0;
    vPointLow[2] = vPointLow[2] - 48.0;
    G_TraceCapsule(
        &results,
        vPointHigh,
        vec3_origin,
        vec3_origin,
        vPointLow,
        self->ent->s.number,
        traceMask | 0xA000);
    if ( results.allsolid )
    {
        DEBUGMAYMOVE(vPointHigh, vPointLow, colorOrange, DEBUGMAYMOVE_LIFTED);
        return 0;
    }
    else
    {
        if ( self->Physics.prone )
            stepheight = 10.0f;
        else
            stepheight = 18.0f;
        if ( checkDrop
            && (Vec3Lerp(vPointHigh, vPointLow, results.fraction, vPointLow),
                    (float)(vStart[2] - vPointLow[2]) > MAX_FALL_HEIGHT) )
        {
            DEBUGMAYMOVE(vEnd, vPointLow, colorOrange, DEBUGMAYMOVE_NOT_LIFTED);
            return 0;
        }
        else if ( Path_PredictionTrace(
                                vStart,
                                vEnd,
                                self->ent->s.number,
                                traceMask | 0x8004,
                                vTraceEndPos,
                                stepheight,
                                allowStartSolid) )
        {
            return 1;
        }
        else
        {
            DEBUGMAYMOVE(vStart, vEnd, colorLtOrange, DEBUGMAYMOVE_LIFTED);
            return 0;
        }
    }
}

void __cdecl ActorCmd_MayMoveFromPointToPoint(scr_entref_t entref)
{
    bool checkDrop; // [esp+40h] [ebp-24h]
    bool ignoreActors; // [esp+44h] [ebp-20h]
    float vEnd[3]; // [esp+48h] [ebp-1Ch] BYREF
    actor_s *self; // [esp+54h] [ebp-10h]
    float vStart[3]; // [esp+58h] [ebp-Ch] BYREF

    PROF_SCOPED("MayMoveFromPointToPoint");

    self = Actor_Get(entref);
    Scr_GetVector(0, vStart, SCRIPTINSTANCE_SERVER);
    Scr_GetVector(1u, vEnd, SCRIPTINSTANCE_SERVER);
    checkDrop = (unsigned int)Scr_GetNumParam(SCRIPTINSTANCE_SERVER) <= 2
                     || Scr_GetInt(2u, SCRIPTINSTANCE_SERVER) != 0;
    ignoreActors = DB_IsIW4CampaignSession()
        && (unsigned int)Scr_GetNumParam(SCRIPTINSTANCE_SERVER) > 3
        && Scr_GetInt(3u, SCRIPTINSTANCE_SERVER) != 0;
    if ( self->ent->tagInfo )
    {
        DEBUGMAYMOVE(vStart, vEnd, colorMagenta, DEBUGMAYMOVE_LIFTED);
        Scr_AddInt(0, SCRIPTINSTANCE_SERVER);
        return;
    }
    if ( MayMove_TraceCheck(self, vStart, vEnd, 0, checkDrop, ignoreActors) )
    {
        self->mayMoveTime = level.time;
        DEBUGMAYMOVE(vStart, vEnd, colorGreen, DEBUGMAYMOVE_LIFTED);
        Scr_AddInt(1, SCRIPTINSTANCE_SERVER);
    }
    else
    {
        Scr_AddInt(0, SCRIPTINSTANCE_SERVER);
    }
}

void __cdecl ActorCmd_Teleport(scr_entref_t entref)
{
    float *vWishDelta; // [esp+8h] [ebp-4Ch]
    float *vVelocity; // [esp+Ch] [ebp-48h]
    float vAngles[3]; // [esp+1Ch] [ebp-38h] BYREF
    actor_s *self; // [esp+28h] [ebp-2Ch]
    float vEyePos[3]; // [esp+2Ch] [ebp-28h] BYREF
    const float *angles; // [esp+38h] [ebp-1Ch]
    float distSquared; // [esp+3Ch] [ebp-18h]
    float vSpawnPos[3]; // [esp+40h] [ebp-14h] BYREF
    gentity_s *ent; // [esp+4Ch] [ebp-8h]
    gentity_s *player; // [esp+50h] [ebp-4h]

    self = Actor_Get(entref);
    angles = 0;
    ent = self->ent;
    Scr_GetVector(0, vSpawnPos, SCRIPTINSTANCE_SERVER);
    if ( Scr_GetNumParam(SCRIPTINSTANCE_SERVER) > 1 )
    {
        Scr_GetVector(1u, vAngles, SCRIPTINSTANCE_SERVER);
        angles = vAngles;
    }
    distSquared = Vec3DistanceSq(vSpawnPos, ent->r.currentOrigin);
    if ( self->ent->tagInfo )
    {
        ent->s.lerp.eFlags ^= 2u;
    }
    else if ( distSquared <= 100.0 )
    {
        if ( Actor_HasPath(self) && self->Path.iPathEndTime )
        {
            Com_DPrintf(18, "Teleport failed because actor (%i) in mid-stopping.\n", ent->s.number);
            Scr_AddInt(0, SCRIPTINSTANCE_SERVER);
            return;
        }
    }
    else
    {
        player = G_Find(0, 356, scr_const.player);
        if ( player && player->sentient )
        {
            Sentient_GetEyePosition(player->sentient, vEyePos);
            if ( PointCouldSeeSpawn(vEyePos, vSpawnPos, player->s.number, entref.entnum) )
            {
                Com_DPrintf(18, "Teleport (of actor %i) failed because player could see goal pos.\n", ent->s.number);
                Scr_AddInt(0, SCRIPTINSTANCE_SERVER);
                return;
            }
            if ( PointCouldSeeSpawn(vEyePos, ent->r.currentOrigin, player->s.number, entref.entnum) )
            {
                Com_DPrintf(18, "Teleport failed because player could see actor (%i).\n", ent->s.number);
                Scr_AddInt(0, SCRIPTINSTANCE_SERVER);
                return;
            }
        }
        if ( distSquared > 16384.0 )
            ent->s.lerp.eFlags ^= 2u;
    }
    G_SetOrigin(ent, vSpawnPos);
    vVelocity = self->Physics.vVelocity;
    self->Physics.vVelocity[0] = 0.0f;
    vVelocity[1] = 0.0f;
    vVelocity[2] = 0.0f;
    vWishDelta = self->Physics.vWishDelta;
    self->Physics.vWishDelta[0] = 0.0f;
    vWishDelta[1] = 0.0f;
    vWishDelta[2] = 0.0f;
    if ( self->useEnemyGoal && (!Actor_PointAtGoal(vSpawnPos, &self->codeGoal) || distSquared > 100.0) )
    {
        self->useEnemyGoal = 0;
        Actor_UpdateGoalPos(self);
    }
    if ( angles )
    {
        G_SetAngle(ent, angles);
        Actor_SetDesiredAngles(&self->CodeOrient, ent->r.currentAngles[0], ent->r.currentAngles[1]);
        if ( self->ScriptOrient.eMode == AI_ORIENT_DONT_CHANGE )
            Actor_SetDesiredAngles(&self->ScriptOrient, ent->r.currentAngles[0], ent->r.currentAngles[1]);
        Actor_SetLookAngles(self, ent->r.currentAngles[0], ent->r.currentAngles[1]);
    }
    if ( !self->ent->tagInfo && distSquared > 100.0 )
    {
        Sentient_InvalidateNearestNode(self->sentient);
        Actor_ClearPath(self);
        Sentient_NearestNode(self->sentient);
    }
    Scr_AddInt(1, SCRIPTINSTANCE_SERVER);
}

void __cdecl ActorCmd_ForceTeleport(scr_entref_t entref)
{
    float *vWishDelta; // [esp+8h] [ebp-3Ch]
    float *vVelocity; // [esp+Ch] [ebp-38h]
    float vAngles[3]; // [esp+1Ch] [ebp-28h] BYREF
    actor_s *self; // [esp+28h] [ebp-1Ch]
    const float *angles; // [esp+2Ch] [ebp-18h]
    float distSquared; // [esp+30h] [ebp-14h]
    float vSpawnPos[3]; // [esp+34h] [ebp-10h] BYREF
    gentity_s *ent; // [esp+40h] [ebp-4h]

    self = Actor_Get(entref);
    angles = 0;
    ent = self->ent;
    Scr_GetVector(0, vSpawnPos, SCRIPTINSTANCE_SERVER);
    if ( (unsigned int)Scr_GetNumParam(SCRIPTINSTANCE_SERVER) > 1 )
    {
        Scr_GetVector(1u, vAngles, SCRIPTINSTANCE_SERVER);
        angles = vAngles;
    }
    distSquared = Vec3DistanceSq(vSpawnPos, ent->r.currentOrigin);
    if ( self->ent->tagInfo )
        ent->s.lerp.eFlags ^= 2u;
    G_SetOrigin(ent, vSpawnPos);
    vVelocity = self->Physics.vVelocity;
    self->Physics.vVelocity[0] = 0.0f;
    vVelocity[1] = 0.0f;
    vVelocity[2] = 0.0f;
    vWishDelta = self->Physics.vWishDelta;
    self->Physics.vWishDelta[0] = 0.0f;
    vWishDelta[1] = 0.0f;
    vWishDelta[2] = 0.0f;
    if ( self->useEnemyGoal && (!Actor_PointAtGoal(vSpawnPos, &self->codeGoal) || distSquared > 100.0) )
    {
        self->useEnemyGoal = 0;
        Actor_UpdateGoalPos(self);
    }
    if ( angles )
    {
        G_SetAngle(ent, angles);
        Actor_SetDesiredAngles(&self->CodeOrient, ent->r.currentAngles[0], ent->r.currentAngles[1]);
        Actor_SetLookAngles(self, ent->r.currentAngles[0], ent->r.currentAngles[1]);
    }
    if ( !self->ent->tagInfo && distSquared > 100.0 )
    {
        Sentient_InvalidateNearestNode(self->sentient);
        Actor_ClearPath(self);
        Sentient_NearestNode(self->sentient);
    }
    Scr_AddInt(1, SCRIPTINSTANCE_SERVER);
}

void __cdecl ActorCmd_WithinApproxPathDist(scr_entref_t entref)
{
    float v1; // xmm0_4
    float checkDist; // [esp+0h] [ebp-Ch]
    actor_s *self; // [esp+8h] [ebp-4h]

    self = Actor_Get(entref);
    checkDist = Scr_GetFloat(0, SCRIPTINSTANCE_SERVER);
    v1 = (float)Path_WithinApproxDist(&self->Path, checkDist);
    Scr_AddFloat(v1, SCRIPTINSTANCE_SERVER);
}

void __cdecl ActorCmd_IsPathDirect(scr_entref_t entref)
{
    bool v1; // eax
    actor_s *self; // [esp+8h] [ebp-4h]

    self = Actor_Get(entref);
    if ( Actor_HasPath(self) )
    {
        v1 = Path_CompleteLookahead(&self->Path);
        Scr_AddInt(v1, SCRIPTINSTANCE_SERVER);
    }
    else
    {
        Scr_AddInt(0, SCRIPTINSTANCE_SERVER);
    }
}

void __cdecl ActorCmd_AllowedStances(scr_entref_t entref)
{
    const char *v1; // eax
    const char *v2; // eax
    unsigned int str; // [esp+0h] [ebp-10h]
    actor_s *self; // [esp+4h] [ebp-Ch]
    int iNumParam; // [esp+8h] [ebp-8h]
    signed int i; // [esp+Ch] [ebp-4h]

    self = Actor_Get(entref);
    iNumParam = Scr_GetNumParam(SCRIPTINSTANCE_SERVER);
    if ( iNumParam < 1 )
        Scr_Error("no stances given in allowedStances()\n", 0);
    self->eAllowedStances = STANCE_BAD;
    for ( i = 0; i < iNumParam; ++i )
    {
        str = Scr_GetConstString(i, SCRIPTINSTANCE_SERVER);
        if ( str == scr_const.stand )
        {
            self->eAllowedStances |= 1;
        }
        else if ( str == scr_const.crouch )
        {
            self->eAllowedStances |= 2;
        }
        else if ( str == scr_const.prone )
        {
            self->eAllowedStances |= 4;
        }
        else
        {
            v1 = SL_ConvertToString(str, SCRIPTINSTANCE_SERVER);
            v2 = va("invalid stance '%s' in allowedStances()\n", v1);
            Scr_Error(v2, 0);
        }
    }
    if ( self->eAllowedStances == STANCE_BAD )
    {
        self->eAllowedStances = STANCE_ANY;
        Scr_Error("no allowed stances given", 0);
    }
}

void __cdecl ActorCmd_IsStanceAllowed(scr_entref_t entref)
{
    const char *v1; // eax
    const char *v2; // eax
    unsigned int str; // [esp+0h] [ebp-10h]
    ai_stance_e eAllowedStances; // [esp+4h] [ebp-Ch]
    ai_stance_e eAllowedStancesa; // [esp+4h] [ebp-Ch]
    actor_s *self; // [esp+8h] [ebp-8h]
    ai_stance_e eStance; // [esp+Ch] [ebp-4h]

    self = Actor_Get(entref);
    str = Scr_GetConstString(0, SCRIPTINSTANCE_SERVER);
    eStance = STANCE_BAD;
    if ( str == scr_const.stand )
    {
        eStance = STANCE_STAND;
    }
    else if ( str == scr_const.crouch )
    {
        eStance = STANCE_CROUCH;
    }
    else if ( str == scr_const.prone )
    {
        eStance = STANCE_PRONE;
    }
    else
    {
        v1 = SL_ConvertToString(str, SCRIPTINSTANCE_SERVER);
        v2 = va("invalid stance '%s' in isStanceAllowed()\n", v1);
        Scr_Error(v2, 0);
    }
    eAllowedStances = STANCE_ANY;
    if ( Actor_HasPath(self) )
    {
        eAllowedStances = Path_AllowedStancesForPath(&self->Path);
    }
    else if ( self->sentient->pClaimedNode
                 && Actor_PointNearNode(self->ent->r.currentOrigin, self->sentient->pClaimedNode) )
    {
        eAllowedStances = Path_AllowedStancesForNode(self->sentient->pClaimedNode);
    }
    if ( (self->eAllowedStances & eAllowedStances) != 0 )
        eAllowedStancesa = (ai_stance_e)(self->eAllowedStances & eAllowedStances);
    else
        eAllowedStancesa = self->eAllowedStances;
    if ( (eStance & eAllowedStancesa) != 0 )
        Scr_AddInt(1, SCRIPTINSTANCE_SERVER);
    else
        Scr_AddInt(0, SCRIPTINSTANCE_SERVER);
}

void __cdecl ActorCmd_Knockback(scr_entref_t entref)
{
    unsigned int v1; // eax
    gentity_s *pEnt; // [esp+8h] [ebp-4h]

    Actor_Get(entref);
    pEnt = &g_entities[entref.entnum];
    if ( Scr_GetInt(0, SCRIPTINSTANCE_SERVER) == 1 )
        v1 = pEnt->flags & 0xFFFFFFF7;
    else
        v1 = pEnt->flags | 8;
    pEnt->flags = static_cast<gentityFlags_t>(v1);
}

void __cdecl ActorCmd_TraverseMode(scr_entref_t entref)
{
    actor_s *self; // [esp+0h] [ebp-8h]
    unsigned int mode; // [esp+4h] [ebp-4h]

    self = Actor_Get(entref);
    mode = Scr_GetConstString(0, SCRIPTINSTANCE_SERVER);
    if ( mode == actor_scr_const.gravity )
    {
        self->eTraverseMode = AI_TRAVERSE_GRAVITY;
    }
    else if ( mode == actor_scr_const.nogravity )
    {
        self->eTraverseMode = AI_TRAVERSE_NOGRAVITY;
    }
    else if ( mode == actor_scr_const.noclip )
    {
        self->eTraverseMode = AI_TRAVERSE_NOCLIP;
    }
    else
    {
        Scr_Error("traverseMode must be 'gravity', 'nogravity', or 'noclip'\n", 0);
    }
}

void __cdecl ActorCmd_AnimMode(scr_entref_t entref)
{
    actor_s *self; // [esp+0h] [ebp-10h]
    unsigned int mode; // [esp+8h] [ebp-8h]
    bool clearPath; // [esp+Fh] [ebp-1h]

    self = Actor_Get(entref);
    clearPath = 1;
    mode = Scr_GetConstString(0, SCRIPTINSTANCE_SERVER);
    if ( (unsigned int)Scr_GetNumParam(SCRIPTINSTANCE_SERVER) > 1 )
        clearPath = Scr_GetInt(1u, SCRIPTINSTANCE_SERVER) != 0;
    if ( mode != scr_const.none && clearPath )
        Actor_ClearPath(self);
    if ( mode == actor_scr_const.nophysics )
    {
        self->eScriptSetAnimMode = AI_ANIM_NOPHYSICS;
        self->ent->flags |= static_cast<gentityFlags_t>(0x2000u);
    }
    else
    {
        self->ent->flags &= ~static_cast<gentityFlags_t>(0x2000u);
        if ( mode == actor_scr_const.gravity )
        {
            self->eScriptSetAnimMode = AI_ANIM_USE_BOTH_DELTAS;
        }
        else if ( mode == actor_scr_const.nogravity )
        {
            self->eScriptSetAnimMode = AI_ANIM_USE_BOTH_DELTAS_NOGRAVITY;
        }
        else if ( mode == actor_scr_const.angle_deltas )
        {
            self->eScriptSetAnimMode = AI_ANIM_USE_ANGLE_DELTAS;
        }
        else if ( mode == actor_scr_const.pos_deltas )
        {
            self->eScriptSetAnimMode = AI_ANIM_USE_POS_DELTAS;
        }
        else if ( mode == actor_scr_const.zonly_physics )
        {
            self->eScriptSetAnimMode = AI_ANIM_USE_BOTH_DELTAS_ZONLY_PHYSICS;
        }
        else if ( mode == scr_const.none )
        {
            self->eScriptSetAnimMode = AI_ANIM_UNKNOWN;
        }
        else if ( mode == scr_const.normal )
        {
            self->eScriptSetAnimMode = AI_ANIM_MOVE_CODE;
        }
        else if ( mode == actor_scr_const.point_relative )
        {
            self->eScriptSetAnimMode = AI_ANIM_POINT_RELATIVE;
        }
        else if ( mode == actor_scr_const.noclip )
        {
            self->eScriptSetAnimMode = AI_ANIM_USE_BOTH_DELTAS_NOCLIP;
        }
        else
        {
            Scr_Error("illegal call to animmode()\n", 0);
        }
    }
}

void __cdecl ActorCmd_OrientMode(scr_entref_t entref)
{
    float fYaw; // [esp+4h] [ebp-34h]
    float *currentOrigin; // [esp+8h] [ebp-30h]
    float delta[3]; // [esp+Ch] [ebp-2Ch] BYREF
    float point[3]; // [esp+18h] [ebp-20h] BYREF
    float v[3]; // [esp+24h] [ebp-14h] BYREF
    actor_s *self; // [esp+30h] [ebp-8h]
    unsigned int mode; // [esp+34h] [ebp-4h]

    self = Actor_Get(entref);
    mode = Scr_GetConstString(0, SCRIPTINSTANCE_SERVER);
    if ( mode == actor_scr_const.face_angle )
    {
        self->ScriptOrient.eMode = AI_ORIENT_DONT_CHANGE;
        fYaw = Scr_GetFloat(1u, SCRIPTINSTANCE_SERVER);
        Actor_SetDesiredAngles(&self->ScriptOrient, 0.0, fYaw);
    }
    else if ( mode == actor_scr_const.face_current )
    {
        self->ScriptOrient.eMode = AI_ORIENT_DONT_CHANGE;
        self->ScriptOrient.fDesiredBodyYaw = self->fDesiredBodyYaw;
    }
    else if ( mode == actor_scr_const.face_direction )
    {
        Scr_GetVector(1u, v, SCRIPTINSTANCE_SERVER);
        if ( v[0] == 0.0 && v[1] == 0.0 )
            Scr_Error("cannot face (0, 0, *)", 0);
        self->ScriptOrient.eMode = AI_ORIENT_DONT_CHANGE;
        Actor_FaceVector(&self->ScriptOrient, v);
    }
    else if ( mode == actor_scr_const.face_enemy )
    {
        self->ScriptOrient.eMode = AI_ORIENT_TO_ENEMY;
    }
    else if ( mode == actor_scr_const.face_enemy_or_motion )
    {
        self->ScriptOrient.eMode = AI_ORIENT_TO_ENEMY_OR_MOTION;
    }
    else if ( mode == actor_scr_const.face_goal )
    {
        self->ScriptOrient.eMode = AI_ORIENT_TO_GOAL;
    }
    else if ( mode == actor_scr_const.face_motion )
    {
        self->ScriptOrient.eMode = AI_ORIENT_TO_MOTION;
    }
    else if ( mode == actor_scr_const.face_point )
    {
        Scr_GetVector(1u, point, SCRIPTINSTANCE_SERVER);
        currentOrigin = self->ent->r.currentOrigin;
        delta[0] = point[0] - *currentOrigin;
        delta[1] = point[1] - currentOrigin[1];
        delta[2] = point[2] - currentOrigin[2];
        self->ScriptOrient.eMode = AI_ORIENT_DONT_CHANGE;
        if ( (float)((float)(delta[0] * delta[0]) + (float)(delta[1] * delta[1])) >= 1.0 )
            Actor_FaceVector(&self->ScriptOrient, delta);
    }
    else if ( mode == actor_scr_const.face_default )
    {
        Actor_ClearScriptOrient(self);
    }
    else
    {
        Scr_Error(
            "orientMode must be 'face angle', 'face current', 'face direction', 'face enemy', 'face enemy or motion', 'face goa"
            "l', 'face motion', 'face point', or 'face default'\n"
            "'face direction' and 'face point' take a second argument that is a vector giving the way to face\n"
            "'face angle' takes a second argument that is a yaw angle\n",
            0);
    }
    if ( (unsigned int)Scr_GetNumParam(SCRIPTINSTANCE_SERVER) > 2 && Scr_GetInt(2u, SCRIPTINSTANCE_SERVER) > 0 )
    {
        Actor_SetDesiredBodyAngle(&self->CodeOrient, self->ScriptOrient.fDesiredBodyYaw);
        Actor_SetBodyAngle(self, self->ScriptOrient.fDesiredBodyYaw);
    }
}

void __cdecl ActorCmd_GetMotionAngle(scr_entref_t entref)
{
    float fMoveYaw; // [esp+28h] [ebp-Ch]
    float fMoveYawa; // [esp+28h] [ebp-Ch]
    float fDeltaYaw; // [esp+2Ch] [ebp-8h]
    actor_s *self; // [esp+30h] [ebp-4h]

    PROF_SCOPED("GetMotionAngle");

    self = Actor_Get(entref);
    if ( (float)((float)(self->Physics.vVelocity[0] * self->Physics.vVelocity[0])
                         + (float)(self->Physics.vVelocity[1] * self->Physics.vVelocity[1])) <= 1.0 )
    {
        if ( Actor_HasPath(self) )
        {
            fMoveYawa = vectoyaw(self->Path.lookaheadDir);
            fDeltaYaw = AngleNormalize180(fMoveYawa - self->ent->r.currentAngles[1]);
        }
        else
        {
            fDeltaYaw = 0.0f;
        }
    }
    else
    {
        fMoveYaw = vectoyaw(self->Physics.vVelocity);
        fDeltaYaw = AngleNormalize180(fMoveYaw - self->ent->r.currentAngles[1]);
    }
    Scr_AddFloat(fDeltaYaw, SCRIPTINSTANCE_SERVER);
}

void __cdecl ActorCmd_GetAnglesToLikelyEnemyPath(scr_entref_t entref)
{
    actor_s *self; // [esp+8h] [ebp-4h]

    self = Actor_Get(entref);
    if ( Actor_GetAnglesToLikelyEnemyPath(self) )
        Scr_AddVector(self->anglesToLikelyEnemyPath, SCRIPTINSTANCE_SERVER);
}

void __cdecl ActorCmd_LerpPosition(scr_entref_t entref)
{
    float *v1; // [esp+8h] [ebp-3Ch]
    float *vWishDelta; // [esp+Ch] [ebp-38h]
    float *v3; // [esp+10h] [ebp-34h]
    float *v4; // [esp+14h] [ebp-30h]
    float *vVelocity; // [esp+18h] [ebp-2Ch]
    float *currentOrigin; // [esp+1Ch] [ebp-28h]
    float *currentAngles; // [esp+20h] [ebp-24h]
    float origin[3]; // [esp+24h] [ebp-20h] BYREF
    float angles[3]; // [esp+30h] [ebp-14h] BYREF
    actor_s *self; // [esp+3Ch] [ebp-8h]
    gentity_s *ent; // [esp+40h] [ebp-4h]

    self = Actor_Get(entref);
    if ( self->eScriptSetAnimMode != AI_ANIM_NOPHYSICS )
        Scr_Error("cannot lerp position if animMode is not 'nophysics'", 0);
    ent = self->ent;
    Scr_GetVector(0, origin, SCRIPTINSTANCE_SERVER);
    Scr_GetVector(1u, angles, SCRIPTINSTANCE_SERVER);
    currentAngles = ent->r.currentAngles;
    ent->r.currentAngles[0] = angles[0];
    currentAngles[1] = angles[1];
    currentAngles[2] = angles[2];
    Actor_SetDesiredAngles(&self->CodeOrient, ent->r.currentAngles[0], ent->r.currentAngles[1]);
    vVelocity = self->Physics.vVelocity;
    currentOrigin = ent->r.currentOrigin;
    self->Physics.vVelocity[0] = origin[0] - ent->r.currentOrigin[0];
    vVelocity[1] = origin[1] - currentOrigin[1];
    vVelocity[2] = origin[2] - currentOrigin[2];
    v3 = self->Physics.vVelocity;
    v4 = self->Physics.vVelocity;
    self->Physics.vVelocity[0] = 20.0 * self->Physics.vVelocity[0];
    v3[1] = 20.0 * v4[1];
    v3[2] = 20.0 * v4[2];
    vWishDelta = self->Physics.vWishDelta;
    self->Physics.vWishDelta[0] = 0.0f;
    vWishDelta[1] = 0.0f;
    vWishDelta[2] = 0.0f;
    v1 = ent->r.currentOrigin;
    ent->r.currentOrigin[0] = origin[0];
    v1[1] = origin[1];
    v1[2] = origin[2];
    self->Physics.groundEntNum = Com_CurrentEntityNoneNumber();
}

void __cdecl ActorCmd_PredictOriginAndAngles(scr_entref_t entref)
{
    actor_s *self; // [esp+0h] [ebp-8h]
    gentity_s *ent; // [esp+4h] [ebp-4h]

    self = Actor_Get(entref);
    if ( !self
        && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game\\actor_script_cmd.cpp", 2829, 0, "%s", "self") )
    {
        __debugbreak();
    }
    ent = self->ent;
    if ( !self->ent
        && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game\\actor_script_cmd.cpp", 2831, 0, "%s", "ent") )
    {
        __debugbreak();
    }
    if ( ent->tagInfo )
        Scr_Error("cannot predict when linked to an entity", 0);
    if ( self->eScriptSetAnimMode == AI_ANIM_NOPHYSICS )
        Scr_Error("cannot predict when using no physics", 0);
    if ( self->eScriptSetAnimMode )
        self->eAnimMode = self->eScriptSetAnimMode;
    else
        self->eAnimMode = AI_ANIM_USE_BOTH_DELTAS;
    self->bUseGoalWeight = 1;
    Actor_PredictOriginAndAngles(self);
}

void __cdecl ActorCmd_PredictAnim(scr_entref_t entref)
{
    actor_s *self; // [esp+8h] [ebp-4h]

    self = Actor_Get(entref);
    Actor_PredictAnim(self);
}

void __cdecl ActorCmd_GetHitEntType(scr_entref_t entref)
{
    actor_s *self; // [esp+8h] [ebp-4h]

    self = Actor_Get(entref);
    Actor_GetEntType(self->Physics.iHitEntnum);
}

void __cdecl Actor_GetEntType(int entnum)
{
    unsigned __int16 obstacle; // [esp+2h] [ebp-2h]

    if ( entnum == Com_CurrentEntityNoneNumber() )
    {
        Scr_AddConstString(scr_const.none, SCRIPTINSTANCE_SERVER);
    }
    else
    {
        if ((level.gentities[entnum].flags & static_cast<gentityFlags_t>(0x04000000u)) != 0)
            obstacle = actor_scr_const.obstacle;
        else
            obstacle = actor_scr_const.world;
        Scr_AddConstString(obstacle, SCRIPTINSTANCE_SERVER);
    }
}

void __cdecl ActorCmd_GetHitYaw(scr_entref_t entref)
{
    float value; // [esp+0h] [ebp-18h]
    float normal[3]; // [esp+8h] [ebp-10h] BYREF
    actor_s *self; // [esp+14h] [ebp-4h]

    self = Actor_Get(entref);
    if ( self->Physics.iHitEntnum == Com_CurrentEntityNoneNumber() )
        Scr_Error("nothing was hit", 0);
    normal[0] = -self->Physics.vHitNormal[0];
    normal[1] = -self->Physics.vHitNormal[1];
    normal[2] = 0.0f;
    value = vectoyaw(normal);
    Scr_AddFloat(value, SCRIPTINSTANCE_SERVER);
}

void __cdecl ActorCmd_GetGroundEntType(scr_entref_t entref)
{
    actor_s *self; // [esp+8h] [ebp-4h]

    self = Actor_Get(entref);
    Actor_GetEntType(self->Physics.groundEntNum);
}

void __cdecl ActorCmd_IsDeflected(scr_entref_t entref)
{
    actor_s *self; // [esp+8h] [ebp-4h]

    self = Actor_Get(entref);
    Scr_AddInt(self->Physics.bDeflected, SCRIPTINSTANCE_SERVER);
}

void __cdecl ScrCmd_animcustom(scr_entref_t entref)
{
    int func; // [esp+0h] [ebp-8h]
    actor_s *self; // [esp+4h] [ebp-4h]

    self = Actor_Get(entref);
    if ( Actor_PushState(self, AIS_CUSTOMANIM) )
    {
        func = Scr_GetFunc(0, SCRIPTINSTANCE_SERVER);
        Actor_KillAnimScript(self);
        self->AnimScriptSpecific.func = func;
        Scr_SetString(&self->AnimScriptSpecific.name, actor_scr_const._custom, SCRIPTINSTANCE_SERVER);
    }
}

void __cdecl ScrCmd_CanAttackEnemyNode(scr_entref_t entref)
{
    sentient_s *TargetSentient; // eax
    pathnode_t *enemyNode; // [esp+0h] [ebp-Ch]
    actor_s *self; // [esp+4h] [ebp-8h]
    pathnode_t *myNode; // [esp+8h] [ebp-4h]

    self = Actor_Get(entref);
    if ( Actor_GetTargetSentient(self)
        && (myNode = Sentient_NearestNode(self->sentient),
                TargetSentient = Actor_GetTargetSentient(self),
                enemyNode = Sentient_NearestNode(TargetSentient),
                myNode)
        && enemyNode
        && Path_NodesVisible(myNode, enemyNode) )
    {
        Scr_AddInt(1, SCRIPTINSTANCE_SERVER);
    }
    else
    {
        Scr_AddInt(0, SCRIPTINSTANCE_SERVER);
    }
}

// LWSS ADD
void ScrCmd_GetPathLength(scr_entref_t entref)
{
    actor_s *self;
    self = Actor_Get(entref);

    if (Actor_HasPath(self))
    {
        Scr_AddInt(self->Path.wPathLen, SCRIPTINSTANCE_SERVER);
    }
    else
    {
        Scr_AddInt(0, SCRIPTINSTANCE_SERVER);
    }
}
void ScrCmd_CalcPathLength(scr_entref_t entref)
{
    actor_s *self;
    self = Actor_Get(entref);

    float goalpos[3];
    Scr_GetVector(0, goalpos, SCRIPTINSTANCE_SERVER);
    Actor_FindPath(self, goalpos, true, true);
    if (Actor_HasPath(self))
    {
        Scr_AddInt(self->Path.wPathLen, SCRIPTINSTANCE_SERVER);
    }
    else
    {
        Scr_AddInt(0, SCRIPTINSTANCE_SERVER);
    }
}
// LWSS END

void __cdecl ScrCmd_GetNegotiationStartNode(scr_entref_t entref)
{
    pathnode_t *v1; // eax
    actor_s *self; // [esp+8h] [ebp-4h]

    self = Actor_Get(entref);
    if ( Path_HasNegotiationNode(&self->Path) )
    {
        if ( self->Path.wNegotiationStartNode >= self->Path.wPathLen
            && !Assert_MyHandler(
                        "C:\\projects_pc\\cod\\codsrc\\src\\game\\actor_script_cmd.cpp",
                        3095,
                        0,
                        "%s",
                        "self->Path.wNegotiationStartNode < self->Path.wPathLen") )
        {
            __debugbreak();
        }
        if ( self->Path.pts[self->Path.wNegotiationStartNode].iNodeNum < 0
            && !Assert_MyHandler(
                        "C:\\projects_pc\\cod\\codsrc\\src\\game\\actor_script_cmd.cpp",
                        3096,
                        0,
                        "%s",
                        "self->Path.pts[self->Path.wNegotiationStartNode].iNodeNum >= 0") )
        {
            __debugbreak();
        }
        v1 = Path_ConvertIndexToNode(self->Path.pts[self->Path.wNegotiationStartNode].iNodeNum);
        Scr_AddPathnode(v1);
    }
}

void __cdecl ScrCmd_GetNegotiationEndNode(scr_entref_t entref)
{
    pathnode_t *v1; // eax
    actor_s *self; // [esp+8h] [ebp-4h]

    self = Actor_Get(entref);
    if ( Path_HasNegotiationNode(&self->Path) )
    {
        if ( self->Path.wNegotiationStartNode >= self->Path.wPathLen
            && !Assert_MyHandler(
                        "C:\\projects_pc\\cod\\codsrc\\src\\game\\actor_script_cmd.cpp",
                        3119,
                        0,
                        "%s",
                        "self->Path.wNegotiationStartNode < self->Path.wPathLen") )
        {
            __debugbreak();
        }
        if ( self->Path.pts[self->Path.wNegotiationStartNode - 1].iNodeNum < 0
            && !Assert_MyHandler(
                        "C:\\projects_pc\\cod\\codsrc\\src\\game\\actor_script_cmd.cpp",
                        3120,
                        0,
                        "%s",
                        "self->Path.pts[self->Path.wNegotiationStartNode - 1].iNodeNum >= 0") )
        {
            __debugbreak();
        }
        v1 = Path_ConvertIndexToNode(
            self->Path.pts[self->Path.wNegotiationStartNode - 1].iNodeNum);
        Scr_AddPathnode(v1);
    }
}

void __cdecl ActorCmd_CheckProne(scr_entref_t entref)
{
    unsigned __int8 canGoProne; // [esp+2Fh] [ebp-19h]
    float yaw; // [esp+30h] [ebp-18h]
    float position[3]; // [esp+38h] [ebp-10h] BYREF
    float torsoPitch = 0.0f;
    float waistPitch = 0.0f;
    bool isProne; // [esp+47h] [ebp-1h]
    int savedregs; // [esp+48h] [ebp+0h] BYREF

    Actor_Get(entref);
    Scr_GetVector(0, position, SCRIPTINSTANCE_SERVER);
    yaw = Scr_GetFloat(1u, SCRIPTINSTANCE_SERVER);
    isProne = Scr_GetInt(2u, SCRIPTINSTANCE_SERVER) != 0;
    canGoProne = BG_CheckProne(
        entref.entnum,
        position,
        15.0f,
        48.0f,
        yaw,
        &torsoPitch,
        &waistPitch,
        isProne,
        true,
        true,
        1u,
        PCT_ACTOR,
        50.0f);
    Scr_AddBool(canGoProne, SCRIPTINSTANCE_SERVER);
}

void __cdecl ActorCmd_PushPlayer(scr_entref_t entref)
{
    unsigned int v1; // ecx
    actor_s *self; // [esp+8h] [ebp-4h]

    self = Actor_Get(entref);
    if ( Scr_GetInt(0, SCRIPTINSTANCE_SERVER) )
        v1 = self->Physics.iTraceMask & 0xFDFFFFFF;
    else
        v1 = self->Physics.iTraceMask | 0x2000000;
    self->Physics.iTraceMask = v1;
}

void __cdecl ActorCmd_SetGoalNode(scr_entref_t entref)
{
    pathnode_t *node; // [esp+18h] [ebp-14h]
    actor_s *self; // [esp+1Ch] [ebp-10h]
    float ang[3]; // [esp+20h] [ebp-Ch] BYREF

    self = Actor_Get(entref);
    memset(ang, 0, sizeof(ang));
    node = Scr_GetPathnode(0, SCRIPTINSTANCE_SERVER);
    if ( !node->constant.totalLinkCount && (node->constant.spawnflags & 1) == 0 )
        Com_PrintError(
            18,
            "AI %d's goal node at (%0.f, %0.f, %0.f) does not have any path links\n",
            self->ent->s.number,
            node->constant.vOrigin[0],
            node->constant.vOrigin[1],
            node->constant.vOrigin[2]);
    Actor_SetScriptGoalPos(self, node->constant.vOrigin, node, ang, false);
}

void __fastcall Actor_SetScriptGoalPos(actor_s *self, const float *vGoalPos, pathnode_t *node, float *ang, bool hasAngles)
{
    //EntHandle::setEnt(&self->scriptGoalEnt, 0);
    self->scriptGoalEnt.setEnt(NULL);
    Actor_ClearKeepClaimedNode(self);
    self->scriptGoal.pos[0] = *vGoalPos;
    self->scriptGoal.pos[1] = vGoalPos[1];
    self->scriptGoal.pos[2] = vGoalPos[2];
    self->scriptGoal.ang[0] = *ang;
    self->scriptGoal.ang[1] = ang[1];
    self->scriptGoal.ang[2] = ang[2];
    self->scriptGoal.node = node;
    T4Actor_GetScriptExtension(self)->hasScriptGoalAngles = hasAngles;
    if ( self->scriptGoal.volume )
    {
        if ( !SV_EntityContact(vGoalPos, vGoalPos, self->scriptGoal.volume) )
            self->scriptGoal.volume = 0;
    }
}

void __cdecl ActorCmd_SetGoalPos(scr_entref_t entref)
{
    float pos[3]; // [esp+0h] [ebp-1Ch] BYREF
    actor_s *self; // [esp+Ch] [ebp-10h]
    float ang[3]; // [esp+10h] [ebp-Ch] BYREF

    self = Actor_Get(entref);
    memset(ang, 0, sizeof(ang));
    Scr_GetVector(0, pos, SCRIPTINSTANCE_SERVER);
    if ( Scr_GetNumParam(SCRIPTINSTANCE_SERVER) == 2 )
        Scr_GetVector(1u, ang, SCRIPTINSTANCE_SERVER);
    Actor_SetScriptGoalPos(self, pos, 0, ang, Scr_GetNumParam(SCRIPTINSTANCE_SERVER) == 2);
    if (DB_IsT4CoopSession() && self->species == AI_SPECIES_ZOMBIE && self->ent->s.number < MAX_GENTITIES
        && s_t4ZombieScriptGoalLogCount[self->ent->s.number] < 12)
    {
        ++s_t4ZombieScriptGoalLogCount[self->ent->s.number];
        Com_Printf(CON_CHANNEL_SERVER,
            "T4 zombie script SetGoalPos: entity %u call %u goal [%.1f %.1f %.1f] origin [%.1f %.1f %.1f] angles %d yaw %.1f.\n",
            self->ent->s.number, s_t4ZombieScriptGoalLogCount[self->ent->s.number],
            pos[0], pos[1], pos[2], self->ent->r.currentOrigin[0], self->ent->r.currentOrigin[1],
            self->ent->r.currentOrigin[2], Scr_GetNumParam(SCRIPTINSTANCE_SERVER) == 2, ang[1]);
    }
}

void __cdecl ActorCmd_SetGoalEntity(scr_entref_t entref)
{
    actor_s *self; // [esp+0h] [ebp-8h]
    gentity_s *ent; // [esp+4h] [ebp-4h]

    self = Actor_Get(entref);
    ent = Scr_GetEntity(0);
    Actor_ClearKeepClaimedNode(self);
    Actor_SetScriptGoalEntity(self, ent);
}

void __fastcall Actor_SetScriptGoalEntity(actor_s *self, gentity_s *pGoalEnt)
{
    if ( !pGoalEnt
        && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game\\actor_script_cmd.cpp", 3243, 0, "%s", "pGoalEnt") )
    {
        __debugbreak();
    }
    if ( !pGoalEnt->r.inuse
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\game\\actor_script_cmd.cpp",
                    3244,
                    0,
                    "%s",
                    "pGoalEnt->r.inuse") )
    {
        __debugbreak();
    }
    Actor_ClearKeepClaimedNode(self);
    //EntHandle::setEnt(&self->scriptGoalEnt, pGoalEnt);
    self->scriptGoalEnt.setEnt(pGoalEnt);
    self->scriptGoal.node = 0;
    self->scriptGoal.volume = 0;
}

void __cdecl ActorCmd_SetGoalVolume(scr_entref_t entref)
{
    const char *v1; // eax
    gentity_s *volume; // [esp+1Ch] [ebp-8h]
    actor_s *self; // [esp+20h] [ebp-4h]

    self = Actor_Get(entref);
    //if ( EntHandle::isDefined(&self->scriptGoalEnt) )
    if ( self->scriptGoalEnt.isDefined() )
        Scr_Error("cannot set goal volume when a goal entity is set", 0);
    volume = Scr_GetEntity(0);
    if ( !SV_EntityContact(self->scriptGoal.pos, self->scriptGoal.pos, volume) )
    {
        v1 = va(
                     "cannot set goal volume which does not contain goal position (goal pt %f, %f, %f)",
                     self->scriptGoal.pos[0],
                     self->scriptGoal.pos[1],
                     self->scriptGoal.pos[2]);
        Scr_Error(v1, 0);
    }
    Actor_ClearKeepClaimedNode(self);
    Actor_SetScriptGoalVolume(self, volume);
}

void __cdecl ActorCmd_SetGoalVolumeAuto(scr_entref_t entref)
{
    actor_s *self = Actor_Get(entref);
    if (Scr_GetNumParam(SCRIPTINSTANCE_SERVER) != 1)
    {
        Scr_Error("USAGE: <actor> SetGoalVolumeAuto( <volume> )", SCRIPTINSTANCE_SERVER);
        return;
    }
    if (self->scriptGoalEnt.isDefined())
    {
        Scr_Error("cannot set goal volume when a goal entity is set", SCRIPTINSTANCE_SERVER);
        return;
    }

    gentity_s *volume = Scr_GetEntity(0);
    if (!volume || !volume->r.inuse)
    {
        Scr_ParamError(0, "SetGoalVolumeAuto requires a live goal volume entity", SCRIPTINSTANCE_SERVER);
        return;
    }

    float center[3];
    float half[3];
    for (int axis = 0; axis < 3; ++axis)
    {
        const float worldMin = volume->r.absmin[axis];
        const float worldMax = volume->r.absmax[axis];
        if (!std::isfinite(worldMin) || !std::isfinite(worldMax) || worldMax < worldMin)
        {
            Scr_ParamError(0, "goal volume has invalid world bounds", SCRIPTINSTANCE_SERVER);
            return;
        }
        center[axis] = (worldMin + worldMax) * 0.5f;
        half[axis] = (worldMax - worldMin) * 0.5f;
    }

    float actorHalf[3];
    for (int axis = 0; axis < 3; ++axis)
    {
        actorHalf[axis] = (self->ent->r.maxs[axis] - self->ent->r.mins[axis]) * 0.5f;
        if (!std::isfinite(actorHalf[axis]) || actorHalf[axis] < 0.0f)
        {
            Scr_ObjectError("SetGoalVolumeAuto actor has invalid collision bounds", SCRIPTINSTANCE_SERVER);
            return;
        }
    }

    constexpr float minimumAutoGoalRadius = 64.0f;
    float goalRadius = std::hypot(half[0], half[1]) + actorHalf[0];
    if (goalRadius < minimumAutoGoalRadius)
        goalRadius = minimumAutoGoalRadius;
    const float goalHeight = half[2] + actorHalf[2];
    float angles[3]{};
    Actor_SetScriptGoalPos(self, center, nullptr, angles, false);
    Actor_SetGoalRadius(&self->scriptGoal, goalRadius);
    Actor_SetGoalHeight(&self->scriptGoal, goalHeight);
    self->scriptGoal.volume = volume;
}

void __fastcall Actor_SetScriptGoalVolume(actor_s *self, gentity_s *volume)
{
    if ( !volume
        && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game\\actor_script_cmd.cpp", 3183, 0, "%s", "volume") )
    {
        __debugbreak();
    }
    if ( !volume->r.inuse
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\game\\actor_script_cmd.cpp",
                    3184,
                    0,
                    "%s",
                    "volume->r.inuse") )
    {
        __debugbreak();
    }
    //if ( EntHandle::isDefined(&self->scriptGoalEnt)
    if ( self->scriptGoalEnt.isDefined()
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\game\\actor_script_cmd.cpp",
                    3186,
                    0,
                    "%s",
                    "!self->scriptGoalEnt.isDefined()") )
    {
        __debugbreak();
    }
    if ( !SV_EntityContact(self->scriptGoal.pos, self->scriptGoal.pos, volume)
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\game\\actor_script_cmd.cpp",
                    3187,
                    0,
                    "%s",
                    "SV_EntityContact( self->scriptGoal.pos, self->scriptGoal.pos, volume )") )
    {
        __debugbreak();
    }
    self->scriptGoal.volume = volume;
}

void __cdecl ActorCmd_GetGoalVolume(scr_entref_t entref)
{
    actor_s *self; // [esp+8h] [ebp-4h]

    self = Actor_Get(entref);
    if ( self->scriptGoal.volume )
        Scr_AddEntity(self->scriptGoal.volume, SCRIPTINSTANCE_SERVER);
}

void __cdecl ActorCmd_ClearGoalVolume(scr_entref_t entref)
{
    Actor_Get(entref)->scriptGoal.volume = 0;
}

void __cdecl ActorCmd_SetFixedNodeSafeVolume(scr_entref_t entref)
{
    gentity_s *volume; // [esp+0h] [ebp-8h]
    actor_s *self; // [esp+4h] [ebp-4h]

    self = Actor_Get(entref);
    volume = Scr_GetEntity(0);
    //EntHandle::setEnt(&self->fixedNodeSafeVolume, volume);
    self->fixedNodeSafeVolume.setEnt(volume);
    self->fixedNodeSafeVolumeRadiusSq = RadiusFromBounds2DSq(volume->r.mins, volume->r.maxs);
}

void __cdecl ActorCmd_GetFixedNodeSafeVolume(scr_entref_t entref)
{
    gentity_s *v1; // eax
    actor_s *self; // [esp+8h] [ebp-4h]

    self = Actor_Get(entref);
    //if ( EntHandle::isDefined(&self->fixedNodeSafeVolume) )
    if ( self->fixedNodeSafeVolume.isDefined() )
    {
        //v1 = EntHandle::ent(&self->fixedNodeSafeVolume);
        v1 = self->fixedNodeSafeVolume.ent();
        Scr_AddEntity(v1, SCRIPTINSTANCE_SERVER);
    }
}

void __cdecl ActorCmd_ClearFixedNodeSafeVolume(scr_entref_t entref)
{
    actor_s *self; // [esp+8h] [ebp-4h]

    self = Actor_Get(entref);
    //EntHandle::setEnt(&self->fixedNodeSafeVolume, 0);
    self->fixedNodeSafeVolume.setEnt(NULL);
    self->fixedNodeSafeVolumeRadiusSq = 0.0f;
}

void __cdecl ActorCmd_IsInGoal(scr_entref_t entref)
{
    bool v1; // al
    float pos[3]; // [esp+0h] [ebp-14h] BYREF
    actor_s *self; // [esp+Ch] [ebp-8h]
    const char *usage; // [esp+10h] [ebp-4h]

    self = Actor_Get(entref);
    usage = "illegal call to isingoal()\n";
    if ( Scr_GetNumParam(SCRIPTINSTANCE_SERVER) == 1 )
    {
        Scr_GetVector(0, pos, SCRIPTINSTANCE_SERVER);
        v1 = Actor_PointAtGoal(pos, &self->codeGoal);
        Scr_AddBool(v1, SCRIPTINSTANCE_SERVER);
    }
    else
    {
        Scr_Error(usage, 0);
    }
}

void __cdecl ActorCmd_SetOverrideRunToPos(scr_entref_t entref)
{
    bool posEqual; // [esp+0h] [ebp-1Ch]
    float *animscriptOverrideRunToPos; // [esp+4h] [ebp-18h]
    float pos[3]; // [esp+Ch] [ebp-10h] BYREF
    actor_s *self; // [esp+18h] [ebp-4h]

    self = Actor_Get(entref);
    Scr_GetVector(0, pos, SCRIPTINSTANCE_SERVER);
    posEqual = pos[0] == self->arrivalInfo.animscriptOverrideRunToPos[0]
                    && pos[1] == self->arrivalInfo.animscriptOverrideRunToPos[1]
                    && pos[2] == self->arrivalInfo.animscriptOverrideRunToPos[2];
    if ( !posEqual || !self->arrivalInfo.animscriptOverrideRunTo )
        Scr_Notify(self->ent, scr_const.goal_changed, 0);
    self->arrivalInfo.animscriptOverrideRunTo = 1;
    animscriptOverrideRunToPos = self->arrivalInfo.animscriptOverrideRunToPos;
    self->arrivalInfo.animscriptOverrideRunToPos[0] = pos[0];
    animscriptOverrideRunToPos[1] = pos[1];
    animscriptOverrideRunToPos[2] = pos[2];
}

void __cdecl ActorCmd_ClearOverrideRunToPos(scr_entref_t entref)
{
    actor_s *self = Actor_Get(entref);
    self->arrivalInfo.animscriptOverrideRunTo = 0;
    Vec3Clear(self->arrivalInfo.animscriptOverrideRunToPos);
}

void __cdecl ActorCmd_NearNode(scr_entref_t entref)
{
    bool v1; // al
    pathnode_t *node; // [esp+0h] [ebp-8h]
    actor_s *self; // [esp+4h] [ebp-4h]

    self = Actor_Get(entref);
    node = Scr_GetPathnode(0, SCRIPTINSTANCE_SERVER);
    v1 = Actor_PointNearNode(self->ent->r.currentOrigin, node);
    Scr_AddBool(v1, SCRIPTINSTANCE_SERVER);
}

void __cdecl ActorCmd_ClearEnemy(scr_entref_t entref)
{
    gentity_s *TargetEntity; // esi
    actor_s *self; // [esp+8h] [ebp-4h]

    self = Actor_Get(entref);
    if ( !self->sentient
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\game\\actor_script_cmd.cpp",
                    3570,
                    0,
                    "%s",
                    "self->sentient") )
    {
        __debugbreak();
    }
    if ( Actor_GetTargetSentient(self) )
    {
        self->sentientInfo[Actor_GetTargetSentient(self) - level.sentients].lastKnownPosTime = 0;
        self->faceLikelyEnemyPathNode = 0;
    }
    //if ( EntHandle::isDefined(&self->sentient->scriptTargetEnt) )
    if ( self->sentient->scriptTargetEnt.isDefined() )
    {
        TargetEntity = Actor_GetTargetEntity(self);
        //if ( TargetEntity == EntHandle::ent(&self->sentient->scriptTargetEnt) )
        if ( TargetEntity == self->sentient->scriptTargetEnt.ent() )
        {
            //EntHandle::setEnt(&self->sentient->scriptTargetEnt, 0);
            self->sentient->scriptTargetEnt.setEnt(0);
        }
    }
    Sentient_SetEnemy(self->sentient, 0, 1);
}

static const float AI_ENTITY_TARGET_MAX_THREAT = 1.0;
void __cdecl ActorCmd_SetEntityTarget(scr_entref_t entref)
{
    float v1; // [esp+0h] [ebp-20h]
    int NumParam; // [esp+4h] [ebp-1Ch]
    float Float; // [esp+8h] [ebp-18h]
    float v4; // [esp+10h] [ebp-10h]
    float targetThreat; // [esp+14h] [ebp-Ch]
    gentity_s *targetEnt; // [esp+18h] [ebp-8h]
    actor_s *self; // [esp+1Ch] [ebp-4h]

    self = Actor_Get(entref);
    targetEnt = 0;
    targetThreat = AI_ENTITY_TARGET_MAX_THREAT;

    NumParam = Scr_GetNumParam(SCRIPTINSTANCE_SERVER);
    if ( NumParam != 1 )
    {
        if ( NumParam != 2 )
        {
            if ( NumParam != 3 )
            {
                Scr_Error("No target provided for SetEntityTarget", 0);
                goto LABEL_14;
            }
            self->sentient->scriptTargetTag = (unsigned __int16)Scr_GetConstLowercaseString(2u, SCRIPTINSTANCE_SERVER);
        }
        Float = Scr_GetFloat(1u, SCRIPTINSTANCE_SERVER);
        if ( (float)(Float - 1.0) < 0.0 )
            v4 = Float;
        else
            v4 = AI_ENTITY_TARGET_MAX_THREAT;
        if ( (float)(0.0 - Float) < 0.0 )
            v1 = v4;
        else
            v1 = 0.0f;
        targetThreat = v1;
    }

    targetEnt = Scr_GetEntity(0);
LABEL_14:
    
    iassert(self->sentient);
    iassert(targetEnt);

    self->sentient->scriptTargetEnt.setEnt(targetEnt);

    self->sentient->entityTargetThreat = targetThreat;

    if ( self->sentient->entityTargetThreat == AI_ENTITY_TARGET_MAX_THREAT )
        Sentient_SetEnemy(self->sentient, targetEnt, 1);
}

void __cdecl ActorCmd_ClearEntityTarget(scr_entref_t entref)
{
    gentity_s *TargetEntity; // esi
    actor_s *self; // [esp+4h] [ebp-4h]

    self = Actor_Get(entref);
    
    //if ( EntHandle::isDefined(&self->sentient->scriptTargetEnt) )
    if ( self->sentient->scriptTargetEnt.isDefined() )
    {
        TargetEntity = Actor_GetTargetEntity(self);
        //if ( TargetEntity == EntHandle::ent(&self->sentient->scriptTargetEnt) )
        if ( TargetEntity == self->sentient->scriptTargetEnt.ent() )
            Sentient_SetEnemy(self->sentient, 0, 1);
    }
    //EntHandle::setEnt(&self->sentient->scriptTargetEnt, 0);
    self->sentient->scriptTargetEnt.setEnt(0);
    self->sentient->scriptTargetTag = 0;
}

void __cdecl ActorCmd_ClearEntityOwner(scr_entref_t entref)
{
    actor_s *self; // [esp+4h] [ebp-4h]

    self = Actor_Get(entref);
    //EntHandle::setEnt(&self->sentient->scriptOwner, 0);
    self->sentient->scriptOwner.setEnt(0);
    self->ent->s.iHeadIconTeam = (self->ent->s.iHeadIconTeam & 3) | 0xFC;
}

void __cdecl ActorCmd_SetEntityOwner(scr_entref_t entref)
{
    actor_s *self; // [esp+4h] [ebp-8h]
    gentity_s *ownerEnt; // [esp+8h] [ebp-4h]

    self = Actor_Get(entref);
    ownerEnt = Scr_GetEntity(0);
    if ( !ownerEnt
        && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game\\actor_script_cmd.cpp", 3701, 0, "%s", "ownerEnt") )
    {
        __debugbreak();
    }
    if ( !self->sentient
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\game\\actor_script_cmd.cpp",
                    3703,
                    0,
                    "%s",
                    "self->sentient") )
    {
        __debugbreak();
    }
    //EntHandle::setEnt(&self->sentient->scriptOwner, ownerEnt);
    self->sentient->scriptOwner.setEnt(ownerEnt);
    self->ent->s.iHeadIconTeam = (self->ent->s.iHeadIconTeam & 3) | (4 * (ownerEnt->s.number & 0xFF));
}

void __cdecl ActorCmd_SetPotentialThreat(scr_entref_t entref)
{
    actor_s *self; // [esp+4h] [ebp-Ch]
    float potentialThreatDir; // [esp+8h] [ebp-8h]

    self = Actor_Get(entref);
    if ( !self || Scr_GetNumParam(SCRIPTINSTANCE_SERVER) != 1 )
        Scr_Error("illegal call to setpotentialthreat()\n", 0);
    potentialThreatDir = Scr_GetFloat(0, SCRIPTINSTANCE_SERVER);
    Actor_SetPotentialThreat(&self->potentialThreat, potentialThreatDir);
}

void __cdecl ActorCmd_ClearPotentialThreat(scr_entref_t entref)
{
    actor_s *self; // [esp+0h] [ebp-8h]

    self = Actor_Get(entref);
    if ( !self || Scr_GetNumParam(SCRIPTINSTANCE_SERVER) )
        Scr_Error("illegal call to clearpotentialthreat()\n", 0);
    Actor_ClearPotentialThreat(&self->potentialThreat);
}

void __cdecl ActorCmd_GetPerfectInfo(scr_entref_t entref)
{
    gentity_s *targetEnt; // [esp+0h] [ebp-8h]
    actor_s *self; // [esp+4h] [ebp-4h]

    self = Actor_Get(entref);
    if ( !Scr_GetNumParam(SCRIPTINSTANCE_SERVER) )
        Scr_Error("No entity provided for GetPerfectInfo", 0);
    targetEnt = Scr_GetEntity(0);
    if ( !targetEnt
        && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game\\actor_script_cmd.cpp", 3787, 0, "%s", "targetEnt") )
    {
        __debugbreak();
    }
    if ( !targetEnt->sentient )
        Scr_Error("Entity provided to GetPerfectInfo is not a sentient", 0);
    Actor_GetPerfectInfo(self, targetEnt->sentient);
}

const char *USAGEMSG = "Invalid call to setFlashBanged().";
void __cdecl ActorCmd_SetFlashBanged(scr_entref_t entref)
{
    int NumParam; // [esp+4h] [ebp-10h]
    VariableUnion flashed; // [esp+8h] [ebp-Ch]
    actor_s *self; // [esp+Ch] [ebp-8h]
    float strength; // [esp+10h] [ebp-4h]

    self = Actor_Get(entref);
    strength = 1.0f;
    NumParam = Scr_GetNumParam(SCRIPTINSTANCE_SERVER);
    if ( NumParam != 1 )
    {
        if ( NumParam != 2 )
        {
            Scr_Error(USAGEMSG, 0);
            return;
        }
        strength = Scr_GetFloat(1u, SCRIPTINSTANCE_SERVER);
    }
    flashed.intValue = Scr_GetInt(0, SCRIPTINSTANCE_SERVER);
    Actor_SetFlashed(self, flashed.intValue, strength);
}

const char *USAGEMSG_0 = "Invalid call to setFlashbangImmunity().";
void __cdecl ActorCmd_SetFlashbangImmunity(scr_entref_t entref)
{
    actor_s *self; // [esp+4h] [ebp-8h]

    self = Actor_Get(entref);
    if ( Scr_GetNumParam(SCRIPTINSTANCE_SERVER) == 1 )
        self->flashBangImmunity = Scr_GetInt(0, SCRIPTINSTANCE_SERVER);
    else
        Scr_Error(USAGEMSG_0, 0);
}

void __cdecl ActorCmd_GetFlashBangedStrength(scr_entref_t entref)
{
    actor_s *self; // [esp+8h] [ebp-4h]

    self = Actor_Get(entref);
    Scr_AddFloat(self->flashBangedStrength, SCRIPTINSTANCE_SERVER);
}

void __cdecl ActorCmd_IsKnownEnemyInRadius(scr_entref_t entref)
{
    float radius; // [esp+0h] [ebp-14h]
    actor_s *self; // [esp+4h] [ebp-10h]
    float position[3]; // [esp+8h] [ebp-Ch] BYREF

    self = Actor_Get(entref);
    Scr_GetVector(0, position, SCRIPTINSTANCE_SERVER);
    radius = Scr_GetFloat(1u, SCRIPTINSTANCE_SERVER);
    if ( Actor_IsKnownEnemyInRegion(self, 0, position, radius) )
        Scr_AddInt(0, SCRIPTINSTANCE_SERVER);
    else
        Scr_AddInt(1, SCRIPTINSTANCE_SERVER);
}

void __cdecl ActorCmd_IsKnownEnemyInVolume(scr_entref_t entref)
{
    gentity_s *volume; // [esp+4h] [ebp-8h]
    actor_s *self; // [esp+8h] [ebp-4h]

    self = Actor_Get(entref);
    volume = Scr_GetEntity(0);
    if ( Actor_IsKnownEnemyInRegion(self, volume, vec3_origin, 0.0) )
        Scr_AddInt(0, SCRIPTINSTANCE_SERVER);
    else
        Scr_AddInt(1, SCRIPTINSTANCE_SERVER);
}

void __cdecl ActorCmd_SetTalkToSpecies(scr_entref_t entref)
{
    int i; // [esp+0h] [ebp-14h]
    int speciesFlag; // [esp+4h] [ebp-10h]
    actor_s *self; // [esp+8h] [ebp-Ch]
    unsigned int species; // [esp+Ch] [ebp-8h]
    unsigned int paramNum; // [esp+10h] [ebp-4h]

    self = Actor_Get(entref);
    speciesFlag = 0;
    Actor_InitSpeciesNames();
    for ( paramNum = 0; paramNum < Scr_GetNumParam(SCRIPTINSTANCE_SERVER); ++paramNum )
    {
        species = Scr_GetConstString(paramNum, SCRIPTINSTANCE_SERVER);
        if ( species == scr_const.all )
        {
            self->talkToSpecies = -1;
            return;
        }
        for ( i = 0; i < MAX_AI_SPECIES; ++i )
        {
            if ( species == *g_AISpeciesNames[i] )
            {
                speciesFlag |= 1 << i;
                break;
            }
        }
    }
    self->talkToSpecies = speciesFlag;
}

void __cdecl ActorCmd_GetDeltaTurnYaw(scr_entref_t entref)
{
    float value; // [esp+0h] [ebp-Ch]
    actor_s *self; // [esp+8h] [ebp-4h]

    self = Actor_Get(entref);
    if ( self->species != AI_SPECIES_DOG
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\game\\actor_script_cmd.cpp",
                    4069,
                    0,
                    "%s",
                    "G_IsSpeciesDog( self->species )") )
    {
        __debugbreak();
    }
    // BO1's dog-only command computes the yaw delta from the path lookahead.
    // Keep that exact calculation local so zombie actor builds do not pull in
    // the otherwise unrelated dog AI translation unit.
    float lookAheadAngles[3];
    vectoangles(self->Path.lookaheadDir, lookAheadAngles);
    const float lookAheadYaw = AngleNormalize180(lookAheadAngles[1]);
    const float currentYaw = AngleNormalize180(self->ent->r.currentAngles[1]);
    value = AngleNormalize180(lookAheadYaw - currentYaw);
    Scr_AddFloat(value, SCRIPTINSTANCE_SERVER);
}

void __cdecl ActorCmd_SetAnimState(scr_entref_t entref)
{
    Actor_Get(entref);
    Scr_Error("setanimstate requires the dog animation-state system, which is not integrated");
}

void __cdecl ActorCmd_SetAimAnimWeights(scr_entref_t entref)
{
    Actor_Get(entref);
    Scr_Error("setaimanimweights requires the T4 actor aim-state network fields, unavailable in the CoD4 MP entity layout");
}

void __cdecl ActorCmd_finishActorDamage(scr_entref_t entref)
{
    const char *String; // eax
    unsigned __int16 floatValue; // ax
    unsigned __int8 v3; // al
    gentity_s *attacker; // [esp+Ch] [ebp-5Ch]
    int damage; // [esp+10h] [ebp-58h]
    meansOfDeath_t mod; // [esp+14h] [ebp-54h]
    float *dir; // [esp+18h] [ebp-50h]
    float localdir[3]; // [esp+1Ch] [ebp-4Ch] BYREF
    float vDir[3]; // [esp+28h] [ebp-40h] BYREF
    float vPoint[3]; // [esp+34h] [ebp-34h] BYREF
    gentity_s *tempBulletHitEntity; // [esp+40h] [ebp-28h]
    int iWeapon; // [esp+44h] [ebp-24h]
    int psTimeOffset; // [esp+48h] [ebp-20h]
    actor_s *self; // [esp+4Ch] [ebp-1Ch]
    int dflags; // [esp+50h] [ebp-18h]
    gentity_s *inflictor; // [esp+54h] [ebp-14h]
    hitLocation_t hitLoc; // [esp+58h] [ebp-10h]
    void(__cdecl * die)(gentity_s *, gentity_s *, gentity_s *, int, int, const int, const float *, const hitLocation_t, int); // [esp+5Ch] [ebp-Ch]
    void(__cdecl * pain)(gentity_s *, gentity_s *, int, const float *, const int, const float *, const hitLocation_t, const int); // [esp+60h] [ebp-8h]
    const float *point; // [esp+64h] [ebp-4h]

    self = Actor_Get(entref);
    inflictor = &g_entities[Com_CurrentEntityWorldNumber()];
    attacker = &g_entities[Com_CurrentEntityWorldNumber()];
    dir = 0;
    point = 0;
    tempBulletHitEntity = 0;
    damage = Scr_GetInt(2u, SCRIPTINSTANCE_SERVER);
    if (damage > 0)
    {
        if (Scr_GetType(0, SCRIPTINSTANCE_SERVER) && Scr_GetPointerType(0, SCRIPTINSTANCE_SERVER) == 19)
            inflictor = Scr_GetEntity(0);
        if (Scr_GetType(1u, SCRIPTINSTANCE_SERVER) && Scr_GetPointerType(1u, SCRIPTINSTANCE_SERVER) == 19)
            attacker = Scr_GetEntity(1u);
        dflags = Scr_GetInt(3u, SCRIPTINSTANCE_SERVER);
        mod = (meansOfDeath_t)G_MeansOfDeathFromScriptParam(4u);
        String = Scr_GetString(5u, SCRIPTINSTANCE_SERVER);
        iWeapon = G_GetWeaponIndexForName(String);
        if (Scr_GetType(6u, SCRIPTINSTANCE_SERVER))
        {
            Scr_GetVector(6u, vPoint, SCRIPTINSTANCE_SERVER);
            point = vPoint;
        }
        if (Scr_GetType(7u, SCRIPTINSTANCE_SERVER))
        {
            Scr_GetVector(7u, vDir, SCRIPTINSTANCE_SERVER);
            dir = vDir;
        }
        floatValue = (unsigned __int16)Scr_GetConstString(8u, SCRIPTINSTANCE_SERVER);
        hitLoc = (hitLocation_t)G_GetHitLocationIndexFromString(floatValue);
        psTimeOffset = Scr_GetInt(9u, SCRIPTINSTANCE_SERVER);
        if (self->Physics.bIsAlive)
        {
            if (dir)
                Vec3NormalizeTo(dir, localdir);
            else
                memset(localdir, 0, sizeof(localdir));
            if ((self->ent->flags & 1) == 0)
            {
                if (iWeapon && BG_GetWeaponDef(iWeapon)->weapType == WEAPTYPE_BULLET && IsBulletImpactMOD(mod))
                {
                    tempBulletHitEntity = G_TempEntity(vPoint, EV_BULLET_HIT);
                    tempBulletHitEntity->s.weapon = static_cast<uint8_t>(iWeapon);
                    v3 = DirToByte(localdir);
                    tempBulletHitEntity->s.eventParm = v3;
                    tempBulletHitEntity->s.un1.scale = hitLoc == HITLOC_HEAD;
                    tempBulletHitEntity->s.surfType = 7;
                    tempBulletHitEntity->s.otherEntityNum = static_cast<int16_t>(attacker->s.number);
                }
                if ((self->ent->flags & 2) != 0 && self->ent->health - damage <= 0)
                    damage = self->ent->health - 1;
                if (g_debugDamage->current.enabled)
                    Com_Printf(15, "target:%i health:%i damage:%i\n", self->ent->s.number, self->ent->health, damage);
                self->ent->health -= damage;
                Scr_AddEntity(attacker, SCRIPTINSTANCE_SERVER);
                Scr_AddInt(damage, SCRIPTINSTANCE_SERVER);
                Scr_Notify(self->ent, scr_const.damage, 2u);
                ScrNotify_FaceEvent(self->ent, scr_const.damage);
                if (self->ent->health > 0)
                {
                    pain = entityHandlers[self->ent->handler].pain;
                    if (pain)
                        pain(self->ent, attacker, damage, point, mod, localdir, hitLoc, iWeapon);
                }
                else
                {
                    if (self->ent->health < -999)
                        self->ent->health = -999;
                    ScrNotify_FaceEvent(self->ent, scr_const.death);
                    Scr_AddEntity(attacker, SCRIPTINSTANCE_SERVER);
                    Scr_Notify(self->ent, scr_const.death, 1u);
                    die = entityHandlers[self->ent->handler].die;
                    if (die)
                        die(self->ent, inflictor, attacker, damage, mod, iWeapon, localdir, hitLoc, psTimeOffset);
                }
            }
            else
            {
                Scr_Error("Trying to do damage to a actor that is already dead", 0);
            }
        }
    }
}
