#include "actor_fields.h"
#include <cstddef>
#include <cmath>
#include <algorithm>
#include <script/scr_vm.h>
#include <game_mp/g_utils_mp.h>
#include <script/scr_stringlist.h>
#include <script/scr_const.h>
#include "../game_mp/actor_mp.h"
#include "g_weapon.h"
#include <universal/surfaceflags.h>
#include <qcommon/cmd.h>
#include <game_mp/g_main_mp.h>
#include "../game_mp/g_spawn_mp.h"
#include <bgame/bg_local.h>
#include <xanim/xanim.h>
#include <database/db_t4_oat_adapter.h>
#include "actor_senses.h"

void __cdecl AIFIELD_NULLSUB(actor_s *pSelf, const actor_fields_s *pField)
{

}

#define SENTIENT_FIELD_OFFSET(member) static_cast<int>(offsetof(sentient_s, member))
#define ENTITY_FIELD_OFFSET(member) static_cast<int>(offsetof(gentity_s, member))

const actor_fields_s sentientfields[12] =
{
  { "threatbias", SENTIENT_FIELD_OFFSET(iThreatBias), { 4 }, AF_INT, NULL, NULL },
  { "node", SENTIENT_FIELD_OFFSET(pClaimedNode), { 4 }, AF_PATHNODE, &ActorScr_ReadOnly, NULL },
  { "prevnode", SENTIENT_FIELD_OFFSET(pPrevClaimedNode), { 4 }, AF_PATHNODE, &ActorScr_ReadOnly, NULL },
  { "enemy", SENTIENT_FIELD_OFFSET(targetEnt), { 4 }, AF_ENTHANDLE, &ActorScr_ReadOnly, NULL },
  { "scriptenemy", SENTIENT_FIELD_OFFSET(scriptTargetEnt), { 4 }, AF_ENTHANDLE, &ActorScr_ReadOnly, NULL },
  { "scriptenemytag", SENTIENT_FIELD_OFFSET(scriptTargetTag), { 2 }, AF_STRING, &ActorScr_ReadOnly, NULL },
  { "syncedmeleetarget", SENTIENT_FIELD_OFFSET(syncedMeleeEnt), { 4 }, AF_ENTHANDLE, NULL, NULL },
  { "ignoreme", SENTIENT_FIELD_OFFSET(bIgnoreMe), { 1 }, AF_BYTE, NULL, NULL },
  { "ignoreall", SENTIENT_FIELD_OFFSET(bIgnoreAll), { 1 }, AF_BYTE, NULL, NULL },
  { "maxvisibledist", SENTIENT_FIELD_OFFSET(maxVisibleDist), { 4 }, AF_FLOAT, NULL, NULL },
  { "ignoreforfriendlyfire", SENTIENT_FIELD_OFFSET(bIgnoreForFriendlyFire), { 1 }, AF_BYTE, NULL, NULL },
  { NULL, 0, { 0 }, AF_INT, NULL, NULL }
};

const actor_fields_s entfields[7] =
{
  { "health", ENTITY_FIELD_OFFSET(health), { 4 }, AF_INT, NULL, NULL },
  { "maxhealth", ENTITY_FIELD_OFFSET(maxHealth), { 4 }, AF_INT, NULL, NULL },
  { "targetname", ENTITY_FIELD_OFFSET(targetname), { 2 }, AF_STRING, NULL, NULL },
  { "classname", ENTITY_FIELD_OFFSET(classname), { 2 }, AF_STRING, &ActorScr_ReadOnly, NULL },
  { "spawnflags", ENTITY_FIELD_OFFSET(spawnflags), { 4 }, AF_INT, NULL, NULL },
  { "model", ENTITY_FIELD_OFFSET(model), { 2 }, AF_MODEL, &ActorScr_ReadOnly, NULL },
  { NULL, 0, { 0 }, AF_INT, NULL, NULL }
};

#undef SENTIENT_FIELD_OFFSET
#undef ENTITY_FIELD_OFFSET

actor_fields_s aifield_delete =
{ NULL, 0, { 0 }, AF_INT, NULL, NULL };

#define ACTOR_FIELD_OFFSET(member) static_cast<int>(offsetof(actor_s, member))

namespace
{
bool ActorFieldIsIW4CampaignOnly(const char *name)
{
    return !I_stricmp(name, "relativedir")
        || !I_stricmp(name, "gunblockedbywall")
        || !I_stricmp(name, "alertlevelint")
        || !I_stricmp(name, "script")
        || !I_stricmp(name, "prevscript")
        || !I_stricmp(name, "stairsstate")
        || !I_stricmp(name, "lookaheadhitsstairs")
        || !I_stricmp(name, "combatmode")
        || !I_stricmp(name, "doingambush")
        || !I_stricmp(name, "teammovewaittime")
        || !I_stricmp(name, "combattime")
        || !I_stricmp(name, "suppressedtime")
        || !I_stricmp(name, "damageshield")
        || !I_stricmp(name, "forceragdollimmediate");
}

bool ActorFieldAliasIsIW4CampaignOnly(const char *name)
{
    return !I_stricmp(name, "moveMode")
        || !I_stricmp(name, "lookaheadDist");
}

int IW4Campaign_GetRelativeDir(const actor_s *actor)
{
    if (!actor || !actor->ent)
        return 0;

    const float velocityX = actor->Physics.vVelocity[0];
    const float velocityY = actor->Physics.vVelocity[1];
    if (velocityX * velocityX + velocityY * velocityY < 1.0f)
        return 0;

    const float moveYaw = RAD2DEG(atan2f(velocityY, velocityX));
    const float relativeYaw = AngleNormalize180(moveYaw - actor->ent->r.currentAngles[1]);
    int direction = static_cast<int>(floorf((relativeYaw + 22.5f) / 45.0f));
    direction = (direction % 8 + 8) % 8;
    return direction;
}

int IW4Campaign_IsGunBlockedByWall(actor_s *actor)
{
    if (!actor || !actor->ent)
        return 0;

    // MW2's animscripts use this read-only state to narrow the actor's aim
    // blend when the muzzle cannot clear nearby world geometry. Reuse the
    // SP actor muzzle tag and sight trace rather than exposing a constant or
    // relying on script-authored state.
    float eye[3];
    float muzzle[3];
    float muzzleForward[3];
    if (!Actor_GetMuzzleInfo(actor, muzzle, muzzleForward))
        return 0;

    Actor_GetEyePosition(actor, eye);
    if (Vec3DistanceSq(eye, muzzle) < 1.0f)
        return 0;

    return !Actor_CanSeePointFrom(actor, eye, muzzle, 0.0f, ENTITYNUM_NONE);
}

int IW4Campaign_GetAlertLevelInt(const actor_s *actor)
{
    if (!actor || !actor->inuse || !actor->sentient)
        return 0;

    if (Actor_GetTargetEntity(const_cast<actor_s *>(actor)))
        return actor->hasThreateningEnemy ? 3 : 2;
    if (actor->lastEnemySightPosValid)
        return 2;

    // MW2 scripts use 1 for a living actor that is not currently alert, 2
    // for alert, and 3 for combat. Zero is reserved for actors not yet
    // initialized by the actor runtime.
    return 1;
}

const char *IW4Campaign_GetCombatModeName(IW4CampaignCombatMode mode)
{
    switch (mode)
    {
    case IW4CampaignCombatMode::Cover: return "cover";
    case IW4CampaignCombatMode::NoCover: return "no_cover";
    case IW4CampaignCombatMode::Ambush: return "ambush";
    case IW4CampaignCombatMode::AmbushNodesOnly: return "ambush_nodes_only";
    }
    return "cover";
}

void __cdecl ActorScr_SetIW4CombatMode(actor_s *actor, const actor_fields_s *)
{
    if (!actor || !actor->inuse)
    {
        Scr_Error("combatmode requires a live actor", SCRIPTINSTANCE_SERVER);
        return;
    }

    const uint32_t modeString = Scr_GetConstString(0, SCRIPTINSTANCE_SERVER);
    const char *modeName = SL_ConvertToString(modeString, SCRIPTINSTANCE_SERVER);
    IW4CampaignCombatMode mode;
    if (!strcmp(modeName, "cover"))
        mode = IW4CampaignCombatMode::Cover;
    else if (!strcmp(modeName, "no_cover"))
        mode = IW4CampaignCombatMode::NoCover;
    else if (!strcmp(modeName, "ambush"))
        mode = IW4CampaignCombatMode::Ambush;
    else if (!strcmp(modeName, "ambush_nodes_only"))
        mode = IW4CampaignCombatMode::AmbushNodesOnly;
    else
    {
        Scr_Error("combatmode must be cover, no_cover, ambush, or ambush_nodes_only", SCRIPTINSTANCE_SERVER);
        return;
    }

    T4Actor_GetScriptExtension(actor)->iw4CombatMode = mode;
}

void __cdecl ActorScr_GetIW4CombatMode(actor_s *actor, const actor_fields_s *)
{
    if (!actor)
        return;
    const char *mode = IW4Campaign_GetCombatModeName(T4Actor_GetScriptExtension(actor)->iw4CombatMode);
    Scr_AddString(const_cast<char *>(mode), SCRIPTINSTANCE_SERVER);
}

void __cdecl ActorScr_GetIW4DoingAmbush(actor_s *actor, const actor_fields_s *)
{
    if (!actor)
        return;
    const IW4CampaignCombatMode mode = T4Actor_GetScriptExtension(actor)->iw4CombatMode;
    Scr_AddInt(mode == IW4CampaignCombatMode::Ambush
        || mode == IW4CampaignCombatMode::AmbushNodesOnly ? 1 : 0, SCRIPTINSTANCE_SERVER);
}

void __cdecl ActorScr_SetIW4CombatTime(actor_s *actor, const actor_fields_s *)
{
    if (!actor || !actor->inuse)
    {
        Scr_Error("combattime requires a live actor", SCRIPTINSTANCE_SERVER);
        return;
    }
    T4Actor_GetScriptExtension(actor)->iw4CombatTime = Scr_GetFloat(0, SCRIPTINSTANCE_SERVER);
}

void __cdecl ActorScr_GetIW4CombatTime(actor_s *actor, const actor_fields_s *)
{
    if (actor)
        Scr_AddFloat(T4Actor_GetScriptExtension(actor)->iw4CombatTime, SCRIPTINSTANCE_SERVER);
}

void __cdecl ActorScr_SetIW4SuppressedTime(actor_s *actor, const actor_fields_s *)
{
    if (!actor || !actor->inuse)
    {
        Scr_Error("suppressedtime requires a live actor", SCRIPTINSTANCE_SERVER);
        return;
    }
    T4Actor_GetScriptExtension(actor)->iw4SuppressedTime = Scr_GetFloat(0, SCRIPTINSTANCE_SERVER);
}

void __cdecl ActorScr_GetIW4SuppressedTime(actor_s *actor, const actor_fields_s *)
{
    if (actor)
        Scr_AddFloat(T4Actor_GetScriptExtension(actor)->iw4SuppressedTime, SCRIPTINSTANCE_SERVER);
}

void __cdecl ActorScr_SetIW4ForceRagdollImmediate(actor_s *actor, const actor_fields_s *)
{
    if (!actor || !actor->inuse)
    {
        Scr_Error("forceragdollimmediate requires a live actor", SCRIPTINSTANCE_SERVER);
        return;
    }
    T4Actor_GetScriptExtension(actor)->iw4ForceRagdollImmediate = Scr_GetInt(0, SCRIPTINSTANCE_SERVER) != 0;
}

void __cdecl ActorScr_GetIW4ForceRagdollImmediate(actor_s *actor, const actor_fields_s *)
{
    if (actor)
        Scr_AddInt(T4Actor_GetScriptExtension(actor)->iw4ForceRagdollImmediate ? 1 : 0, SCRIPTINSTANCE_SERVER);
}

int IW4Campaign_GetStairsState(const actor_s *actor)
{
    if (!actor || !actor->ent || actor->Physics.iTraceMask == 0)
        return 0;

    // IW4 marks stair collision surfaces with 0x200. Reuse the actor's own
    // movement hull, collision mask and velocity so this field reflects the
    // ground state the campaign movement code is currently resolving.
    const float depth = actor->Physics.vVelocity[2] <= 0.0f
        && actor->Physics.groundEntNum != ENTITYNUM_NONE
        ? (actor->Physics.prone ? 10.0f : 18.0f)
        : 0.25f;
    float start[3] = {
        actor->Physics.vOrigin[0], actor->Physics.vOrigin[1], actor->Physics.vOrigin[2] + 0.25f
    };
    float end[3] = {
        actor->Physics.vOrigin[0], actor->Physics.vOrigin[1], actor->Physics.vOrigin[2] - depth
    };
    trace_t ground{};
    G_TraceCapsule(&ground, start, actor->Physics.vMins, actor->Physics.vMaxs, end,
        actor->ent->s.number, actor->Physics.iTraceMask);
    if (ground.startsolid || ground.allsolid || ground.fraction >= 1.0f
        || ground.normal[2] < 0.7f || (ground.surfaceFlags & 0x200) == 0)
        return 0;

    const float along = actor->Physics.vVelocity[0] * ground.normal[0]
        + actor->Physics.vVelocity[1] * ground.normal[1];
    if (ground.normal[2] >= 0.0f && along < -0.001f)
        return 1;
    if (ground.normal[2] >= 0.0f && along > 0.001f)
        return 2;
    return 0;
}

int IW4Campaign_LookaheadHitsStairs(const actor_s *actor)
{
    if (!actor || !actor->ent || actor->Physics.iTraceMask == 0
        || actor->Path.wPathLen <= 0 || !std::isfinite(actor->Path.fLookaheadDist)
        || actor->Path.fLookaheadDist <= 0.0f)
        return 0;

    const float distance = actor->Path.fLookaheadDist;
    const int sampleCount = static_cast<int>(std::clamp(std::ceil(distance / 32.0f), 1.0f, 128.0f));
    float zero[3] = { 0.0f, 0.0f, 0.0f };
    for (int sample = 1; sample <= sampleCount; ++sample)
    {
        const float fraction = static_cast<float>(sample) / static_cast<float>(sampleCount);
        float start[3];
        float end[3];
        for (int axis = 0; axis < 3; ++axis)
        {
            const float point = actor->Physics.vOrigin[axis]
                + actor->Path.lookaheadDir[axis] * distance * fraction;
            start[axis] = point;
            end[axis] = point;
        }
        start[2] += 18.0f;
        end[2] -= 36.0f;
        trace_t floor{};
        G_TraceCapsule(&floor, start, zero, zero, end,
            actor->ent->s.number, actor->Physics.iTraceMask);
        if (!floor.startsolid && !floor.allsolid && floor.fraction < 1.0f
            && floor.normal[2] >= 0.7f && (floor.surfaceFlags & 0x200) != 0)
            return 1;
    }
    return 0;
}

void __cdecl ActorScr_GetAnimScript(actor_s *actor, const actor_fields_s *)
{
    if (actor && actor->pAnimScriptFunc && actor->pAnimScriptFunc->name)
        Scr_AddConstString(actor->pAnimScriptFunc->name, SCRIPTINSTANCE_SERVER);
}

void __cdecl ActorScr_GetPreviousAnimScript(actor_s *actor, const actor_fields_s *)
{
    if (!actor)
        return;
    const uint16_t name = T4Actor_GetScriptExtension(actor)->previousAnimScript;
    if (name)
        Scr_AddConstString(name, SCRIPTINSTANCE_SERVER);
}

void __cdecl ActorScr_GetStairsState(actor_s *actor, const actor_fields_s *)
{
    static const char *const states[] = { "none", "up", "down" };
    const int state = IW4Campaign_GetStairsState(actor);
    Scr_AddString(const_cast<char *>(states[state]), SCRIPTINSTANCE_SERVER);
}

void __cdecl ActorScr_GetLookaheadHitsStairs(actor_s *actor, const actor_fields_s *)
{
    Scr_AddInt(IW4Campaign_LookaheadHitsStairs(actor), SCRIPTINSTANCE_SERVER);
}

void __cdecl ActorScr_GetRelativeDir(actor_s *actor, const actor_fields_s *)
{
    Scr_AddInt(IW4Campaign_GetRelativeDir(actor), SCRIPTINSTANCE_SERVER);
}

void __cdecl ActorScr_GetGunBlockedByWall(actor_s *actor, const actor_fields_s *)
{
    Scr_AddInt(IW4Campaign_IsGunBlockedByWall(actor), SCRIPTINSTANCE_SERVER);
}

void __cdecl ActorScr_GetAlertLevelInt(actor_s *actor, const actor_fields_s *)
{
    Scr_AddInt(IW4Campaign_GetAlertLevelInt(actor), SCRIPTINSTANCE_SERVER);
}
}

void __cdecl ActorScr_SetMaxHealth(actor_s *pSelf, const actor_fields_s *)
{
    if (!pSelf || !pSelf->ent)
    {
        Scr_Error("actor maxhealth field requires a live actor entity", SCRIPTINSTANCE_SERVER);
        return;
    }
    pSelf->ent->maxHealth = Scr_GetInt(0, SCRIPTINSTANCE_SERVER);
}

void __cdecl ActorScr_SetHealth(actor_s *pSelf, const actor_fields_s *)
{
    if (!pSelf || !pSelf->ent)
    {
        Scr_Error("actor health field requires a live actor entity", SCRIPTINSTANCE_SERVER);
        return;
    }
    pSelf->ent->health = Scr_GetInt(0, SCRIPTINSTANCE_SERVER);
}

void __cdecl ActorScr_GetHealth(actor_s *pSelf, const actor_fields_s *)
{
    if (!pSelf || !pSelf->ent)
    {
        Scr_Error("actor health field requires a live actor entity", SCRIPTINSTANCE_SERVER);
        return;
    }
    Scr_AddInt(pSelf->ent->health, SCRIPTINSTANCE_SERVER);
}

void __cdecl ActorScr_GetMaxHealth(actor_s *pSelf, const actor_fields_s *)
{
    if (!pSelf || !pSelf->ent)
    {
        Scr_Error("actor maxhealth field requires a live actor entity", SCRIPTINSTANCE_SERVER);
        return;
    }
    Scr_AddInt(pSelf->ent->maxHealth);
}

static void __cdecl ActorScr_SetProperName(actor_s *self, const actor_fields_s *)
{
    uint16_t &name = T4Actor_GetScriptExtension(self)->properName;
    Scr_SetGenericField(reinterpret_cast<uint8_t *>(&name), F_STRING, 0);
}

static void __cdecl ActorScr_GetProperName(actor_s *self, const actor_fields_s *)
{
    uint16_t &name = T4Actor_GetScriptExtension(self)->properName;
    Scr_GetGenericField(reinterpret_cast<uint8_t *>(&name), F_STRING, 0);
}

void __cdecl ActorScr_SetKeepNodeDuringScriptedAnim(actor_s *pSelf, const actor_fields_s *)
{
    if (!pSelf || !pSelf->inuse)
    {
        Scr_Error("keepnodeduringscriptedanim requires a live actor", SCRIPTINSTANCE_SERVER);
        return;
    }
    T4Actor_GetScriptExtension(pSelf)->keepNodeDuringScriptedAnim = Scr_GetInt(0, SCRIPTINSTANCE_SERVER) != 0;
}

void __cdecl ActorScr_GetKeepNodeDuringScriptedAnim(actor_s *pSelf, const actor_fields_s *)
{
    if (!pSelf || !pSelf->inuse)
    {
        Scr_Error("keepnodeduringscriptedanim requires a live actor", SCRIPTINSTANCE_SERVER);
        return;
    }
    Scr_AddInt(T4Actor_GetScriptExtension(pSelf)->keepNodeDuringScriptedAnim ? 1 : 0);
}

void __cdecl ActorScr_SetFollowMin(actor_s *self, const actor_fields_s *)
{
    IW3Campaign_SetFollowMin(self, Scr_GetInt(0, SCRIPTINSTANCE_SERVER));
}

void __cdecl ActorScr_GetFollowMin(actor_s *self, const actor_fields_s *)
{
    Scr_AddInt(T4Actor_GetScriptExtension(self)->followMin);
}

void __cdecl ActorScr_SetFollowMax(actor_s *self, const actor_fields_s *)
{
    IW3Campaign_SetFollowMax(self, Scr_GetInt(0, SCRIPTINSTANCE_SERVER));
}

void __cdecl ActorScr_GetFollowMax(actor_s *self, const actor_fields_s *)
{
    Scr_AddInt(T4Actor_GetScriptExtension(self)->followMax);
}

void __cdecl ActorScr_SetChainFallback(actor_s *self, const actor_fields_s *)
{
    IW3Campaign_SetChainFallback(self, Scr_GetInt(0, SCRIPTINSTANCE_SERVER));
}

void __cdecl ActorScr_GetChainFallback(actor_s *self, const actor_fields_s *)
{
    Scr_AddInt(T4Actor_GetScriptExtension(self)->chainFallback);
}

void __cdecl ActorScr_GetChainNode(actor_s *self, const actor_fields_s *)
{
    Scr_AddPathnode(IW3Campaign_GetDesiredChainPos(self));
}

void __cdecl ActorScr_SetUseable(actor_s *self, const actor_fields_s *)
{
    IW3Campaign_SetActorUseable(self, Scr_GetInt(0, SCRIPTINSTANCE_SERVER) != 0);
}

void __cdecl ActorScr_GetUseable(actor_s *self, const actor_fields_s *)
{
    Scr_AddInt(IW3Campaign_IsActorUseable(self) ? 1 : 0);
}

static void __cdecl ActorScr_GetEngageMinDist(actor_s *self, const actor_fields_s *)
{
    Scr_AddFloat(T4Actor_GetScriptExtension(self)->engageMinDist, SCRIPTINSTANCE_SERVER);
}

static void __cdecl ActorScr_GetEngageMinFalloffDist(actor_s *self, const actor_fields_s *)
{
    Scr_AddFloat(T4Actor_GetScriptExtension(self)->engageMinFalloffDist, SCRIPTINSTANCE_SERVER);
}

static void __cdecl ActorScr_GetEngageMaxDist(actor_s *self, const actor_fields_s *)
{
    Scr_AddFloat(T4Actor_GetScriptExtension(self)->engageMaxDist, SCRIPTINSTANCE_SERVER);
}

static void __cdecl ActorScr_GetEngageMaxFalloffDist(actor_s *self, const actor_fields_s *)
{
    Scr_AddFloat(T4Actor_GetScriptExtension(self)->engageMaxFalloffDist, SCRIPTINSTANCE_SERVER);
}

static void __cdecl ActorScr_SetGoodShootPos(actor_s *self, const actor_fields_s *)
{
    if (Scr_GetType(0) == VAR_UNDEFINED)
    {
        self->goodShootPosScriptDefined = false;
        return;
    }

    float value[3];
    Scr_GetVector(0, value);
    Vec3Copy(value, self->goodShootPos);
    self->goodShootPosScriptDefined = true;
}

static void __cdecl ActorScr_GetGoodShootPos(actor_s *self, const actor_fields_s *)
{
    if (self->goodShootPosScriptDefined)
        Scr_AddVector(self->goodShootPos);
    else
        Scr_AddUndefined();
}

static void __cdecl ActorScr_SetIW4DamageShield(actor_s *self, const actor_fields_s *)
{
    if (!self || !self->ent)
    {
        Scr_Error("damageShield requires a live actor entity");
        return;
    }

    // MW2's magic_bullet_shield script drives the engine's nonlethal damage
    // mode through this actor property. The shared CoD4 damage path already
    // clamps damage to one health while FL_DEMI_GODMODE is set.
    if (Scr_GetInt(0))
        self->ent->flags |= FL_DEMI_GODMODE;
    else
        self->ent->flags &= ~FL_DEMI_GODMODE;
}

static void __cdecl ActorScr_GetIW4DamageShield(actor_s *self, const actor_fields_s *)
{
    Scr_AddBool(self && self->ent && (self->ent->flags & FL_DEMI_GODMODE) != 0);
}

const actor_fields_s aifields[] =
{
  { "type", ACTOR_FIELD_OFFSET(species), { 4 }, AF_INT, ActorScr_SetSpecies, ActorScr_GetSpecies },
  { "isdog", ACTOR_FIELD_OFFSET(species), { 4 }, AF_INT, ActorScr_ReadOnly, ActorScr_GetIsDog },
  { "accuracy", ACTOR_FIELD_OFFSET(accuracy), { 4 }, AF_FLOAT, ActorScr_Clamp_0_Positive, NULL },
  { "lookforward", ACTOR_FIELD_OFFSET(vLookForward), { 12 }, AF_VECTOR, ActorScr_ReadOnly, NULL },
  { "lookright", ACTOR_FIELD_OFFSET(vLookRight), { 12 }, AF_VECTOR, ActorScr_ReadOnly, NULL },
  { "lookup", ACTOR_FIELD_OFFSET(vLookUp), { 12 }, AF_VECTOR, ActorScr_ReadOnly, NULL },
  { "fovcosine", ACTOR_FIELD_OFFSET(fovDot), { 4 }, AF_FLOAT, ActorScr_Clamp_0_1, NULL },
  { "maxsightdistsqrd", ACTOR_FIELD_OFFSET(fMaxSightDistSqrd), { 4 }, AF_FLOAT, NULL, NULL },
  { "ignoreclosefoliage", ACTOR_FIELD_OFFSET(ignoreCloseFoliage), { 4 }, AF_INT, NULL, NULL },
  { "interval", ACTOR_FIELD_OFFSET(fInterval), { 4 }, AF_FLOAT, NULL, NULL },
  { "damagetaken", ACTOR_FIELD_OFFSET(iDamageTaken), { 4 }, AF_INT, ActorScr_ReadOnly, NULL },
  { "damagedir", ACTOR_FIELD_OFFSET(damageDir), { 12 }, AF_VECTOR, ActorScr_ReadOnly, NULL },
  { "damageyaw", ACTOR_FIELD_OFFSET(iDamageYaw), { 4 }, AF_INT, ActorScr_ReadOnly, NULL },
  { "damagelocation", ACTOR_FIELD_OFFSET(damageHitLoc), { 2 }, AF_STRING, ActorScr_ReadOnly, NULL },
  { "damageweapon", ACTOR_FIELD_OFFSET(damageWeapon), { 2 }, AF_STRING, ActorScr_ReadOnly, NULL },
  { "damagemod", ACTOR_FIELD_OFFSET(damageMod), { 2 }, AF_STRING, ActorScr_ReadOnly, NULL },
  { "proneok", ACTOR_FIELD_OFFSET(bProneOK), { 4 }, AF_INT, ActorScr_ReadOnly, NULL },
  { "walkdist", ACTOR_FIELD_OFFSET(fWalkDist), { 4 }, AF_FLOAT, NULL, NULL },
  { "desiredangle", ACTOR_FIELD_OFFSET(fDesiredBodyYaw), { 4 }, AF_FLOAT, ActorScr_ReadOnly, NULL },
  { "pacifist", ACTOR_FIELD_OFFSET(bPacifist), { 4 }, AF_INT, NULL, NULL },
  { "pacifistwait", ACTOR_FIELD_OFFSET(iPacifistWait), { 4 }, AF_INT, ActorScr_SetTime, ActorScr_GetTime },
  { "ignoresuppression", ACTOR_FIELD_OFFSET(ignoreSuppression), { 4 }, AF_INT, NULL, NULL },
  { "suppressionwait", ACTOR_FIELD_OFFSET(suppressionWait), { 4 }, AF_INT, NULL, NULL },
  { "suppressionduration", ACTOR_FIELD_OFFSET(suppressionDuration), { 4 }, AF_INT, NULL, NULL },
  { "suppressionstarttime", ACTOR_FIELD_OFFSET(suppressionStartTime), { 4 }, AF_INT, ActorScr_ReadOnly, NULL },
  { "suppressionmeter", ACTOR_FIELD_OFFSET(suppressionMeter), { 4 }, AF_FLOAT, ActorScr_ReadOnly, NULL },
  { "name", 0, { 2 }, AF_STRING, ActorScr_SetProperName, ActorScr_GetProperName },
  { "aiweapon", ACTOR_FIELD_OFFSET(weaponName), { 2 }, AF_STRING, NULL, NULL },
  { "dontavoidplayer", ACTOR_FIELD_OFFSET(bDontAvoidPlayer), { 4 }, AF_INT, NULL, NULL },
  { "grenadeawareness", ACTOR_FIELD_OFFSET(grenadeAwareness), { 4 }, AF_FLOAT, ActorScr_Clamp_0_1, NULL },
  { "grenade", ACTOR_FIELD_OFFSET(pGrenade), { 4 }, AF_ENTHANDLE, ActorScr_ReadOnly, NULL },
  {
    "grenadeweapon",
    ACTOR_FIELD_OFFSET(iGrenadeWeaponIndex),
    { 4 },
    AF_INT,
    ActorScr_SetWeapon,
    ActorScr_GetWeapon
  },
  { "grenadeammo", ACTOR_FIELD_OFFSET(iGrenadeAmmo), { 4 }, AF_INT, NULL, NULL },
  { "grenadethrowback", ACTOR_FIELD_OFFSET(bThrowbackGrenades), { 4 }, AF_INT, NULL, NULL },
  { "favoriteenemy", ACTOR_FIELD_OFFSET(pFavoriteEnemy), { 4 }, AF_SENTIENTHANDLE, NULL, NULL },
  { "allowpain", ACTOR_FIELD_OFFSET(allowPain), { 1 }, AF_BYTE, NULL, NULL },
  { "allowdeath", ACTOR_FIELD_OFFSET(allowDeath), { 1 }, AF_BYTE, NULL, NULL },
  { "delayeddeath", ACTOR_FIELD_OFFSET(delayedDeath), { 1 }, AF_BYTE, NULL, NULL },
  { "damageshield", 0, { 4 }, AF_INT, ActorScr_SetIW4DamageShield, ActorScr_GetIW4DamageShield },
  { "providecoveringfire", ACTOR_FIELD_OFFSET(provideCoveringFire), { 1 }, AF_BYTE, NULL, NULL },
  { "ignoretriggers", ACTOR_FIELD_OFFSET(ignoreTriggers), { 1 }, AF_BYTE, NULL, NULL },
  { "pushable", ACTOR_FIELD_OFFSET(pushable), { 1 }, AF_BYTE, NULL, NULL },
  { "dropweapon", ACTOR_FIELD_OFFSET(bDropWeapon), { 4 }, AF_INT, NULL, NULL },
  { "drawoncompass", ACTOR_FIELD_OFFSET(bDrawOnCompass), { 4 }, AF_INT, NULL, NULL },
  { "activatecrosshair", ACTOR_FIELD_OFFSET(bActivateCrosshair), { 4 }, AF_INT, NULL, NULL },
  {
    "groundtype",
    ACTOR_FIELD_OFFSET(Physics.iSurfaceType),
    { 4 },
    AF_STRING,
    ActorScr_ReadOnly,
    ActorScr_GetGroundType
  },
  { "scriptstate", ACTOR_FIELD_OFFSET(scriptState), { 2 }, AF_STRING, ActorScr_ReadOnly, NULL },
  { "lastscriptstate", ACTOR_FIELD_OFFSET(lastScriptState), { 2 }, AF_STRING, ActorScr_ReadOnly, NULL },
  { "statechangereason", ACTOR_FIELD_OFFSET(stateChangeReason), { 2 }, AF_STRING, ActorScr_ReadOnly, NULL },
  { "goalradius", ACTOR_FIELD_OFFSET(scriptGoal.radius), { 4 }, AF_FLOAT, ActorScr_SetGoalRadius, NULL },
  { "goalheight", ACTOR_FIELD_OFFSET(scriptGoal.height), { 4 }, AF_FLOAT, ActorScr_SetGoalHeight, NULL },
  { "goalpos", ACTOR_FIELD_OFFSET(codeGoal.pos), { 12 }, AF_VECTOR, ActorScr_ReadOnly, NULL },
  { "ignoreforfixednodesafecheck", ACTOR_FIELD_OFFSET(ignoreForFixedNodeSafeCheck), { 1 }, AF_BYTE, NULL, NULL },
  { "fixednode", ACTOR_FIELD_OFFSET(fixedNode), { 1 }, AF_BYTE, ActorScr_SetFixedNode, NULL },
  {
    "fixednodesaferadius",
    ACTOR_FIELD_OFFSET(fixedNodeSafeRadius),
    { 4 },
    AF_FLOAT,
    ActorScr_Clamp_0_Positive,
    NULL
  },
  {
    "pathgoalpos",
    ACTOR_FIELD_OFFSET(Path.vFinalGoal),
    { 12 },
    AF_VECTOR,
    ActorScr_ReadOnly,
    ActorScr_GetPathGoalPos
  },
  { "stopanimdistsq", ACTOR_FIELD_OFFSET(Path.pathEndAnimDistSq), { 4 }, AF_FLOAT, NULL, NULL },
  {
    "lastenemysightpos",
    ACTOR_FIELD_OFFSET(lastEnemySightPos),
    { 12 },
    AF_VECTOR,
    ActorScr_SetLastEnemySightPos,
    ActorScr_GetLastEnemySightPos
  },
  { "pathenemylookahead", ACTOR_FIELD_OFFSET(pathEnemyLookahead), { 4 }, AF_FLOAT, NULL, NULL },
  { "pathenemyfightdist", ACTOR_FIELD_OFFSET(pathEnemyFightDist), { 4 }, AF_FLOAT, NULL, NULL },
  { "meleeattackdist", ACTOR_FIELD_OFFSET(meleeAttackDist), { 4 }, AF_FLOAT, NULL, NULL },
  {
    "movemode",
    ACTOR_FIELD_OFFSET(moveMode),
    { 1 },
    AF_STRING,
    ActorScr_ReadOnly,
    ActorScr_GetMoveMode
  },
  { "safetochangescript", ACTOR_FIELD_OFFSET(safeToChangeScript), { 1 }, AF_BYTE, NULL, NULL },
  { "keepclaimednode", ACTOR_FIELD_OFFSET(keepClaimedNode), { 1 }, AF_BYTE, NULL, NULL },
  { "keepclaimednodeingoal", ACTOR_FIELD_OFFSET(keepClaimedNodeInGoal), { 1 }, AF_BYTE, NULL, NULL },
  { "keepnodeduringscriptedanim", 0, { 1 }, AF_BYTE,
    ActorScr_SetKeepNodeDuringScriptedAnim, ActorScr_GetKeepNodeDuringScriptedAnim },
  { "followmin", 0, { 4 }, AF_INT, ActorScr_SetFollowMin, ActorScr_GetFollowMin },
  { "followmax", 0, { 4 }, AF_INT, ActorScr_SetFollowMax, ActorScr_GetFollowMax },
  { "chainfallback", 0, { 4 }, AF_INT, ActorScr_SetChainFallback, ActorScr_GetChainFallback },
  { "chainnode", 0, { 4 }, AF_PATHNODE, ActorScr_ReadOnly, ActorScr_GetChainNode },
  { "useable", 0, { 1 }, AF_BYTE, ActorScr_SetUseable, ActorScr_GetUseable },
  { "nododgemove", ACTOR_FIELD_OFFSET(noDodgeMove), { 1 }, AF_BYTE, NULL, NULL },
  { "leanamount", ACTOR_FIELD_OFFSET(leanAmount), { 4 }, AF_FLOAT, NULL, NULL },
  { "isfacingmotion", ACTOR_FIELD_OFFSET(isFacingMotion), { 1 }, AF_BYTE, ActorScr_ReadOnly, NULL },
  // MW2 animscripts read this IW4 spelling for the same actor orientation
  // state exposed by CoD4 SP as isfacingmotion.
  { "facemotion", ACTOR_FIELD_OFFSET(isFacingMotion), { 1 }, AF_BYTE, ActorScr_ReadOnly, NULL },
  { "badplaceawareness", ACTOR_FIELD_OFFSET(badPlaceAwareness), { 4 }, AF_FLOAT, ActorScr_Clamp_0_1, NULL },
  { "goodshootpos", ACTOR_FIELD_OFFSET(goodShootPos), { 12 }, AF_VECTOR,
    ActorScr_SetGoodShootPos, ActorScr_GetGoodShootPos },
  { "goodshootposvalid", ACTOR_FIELD_OFFSET(goodShootPosValid), { 4 }, AF_INT, NULL, NULL },
  { "flashbangimmunity", ACTOR_FIELD_OFFSET(flashBangImmunity), { 4 }, AF_INT, NULL, NULL },
  { "lookaheaddir", ACTOR_FIELD_OFFSET(Path.lookaheadDir), { 12 }, AF_VECTOR, ActorScr_ReadOnly, NULL },
  { "lookaheaddist", ACTOR_FIELD_OFFSET(Path.fLookaheadDist), { 4 }, AF_FLOAT, ActorScr_ReadOnly, NULL },
  { "exposedduration", ACTOR_FIELD_OFFSET(exposedDuration), { 4 }, AF_INT, NULL, NULL },
  { "requestarrivalnotify", ACTOR_FIELD_OFFSET(arrivalInfo.arrivalNotifyRequested), { 4 }, AF_INT, NULL, NULL },
  { "finalaccuracy", ACTOR_FIELD_OFFSET(debugLastAccuracy), { 4 }, AF_FLOAT, ActorScr_ReadOnly, NULL },
  { "weaponaccuracy", ACTOR_FIELD_OFFSET(debugWeaponAccuracy), { 4 }, AF_FLOAT, ActorScr_ReadOnly, NULL },
  { "goalangle", ACTOR_FIELD_OFFSET(scriptGoal.ang), { 12 }, AF_VECTOR, ActorScr_ReadOnly, NULL },
  { "ikpriority", ACTOR_FIELD_OFFSET(ikPriority), { 4 }, AF_INT, AIFIELD_NULLSUB, NULL },
  { "animtranslationscale", ACTOR_FIELD_OFFSET(fAnimTranslationScale), { 4 }, AF_FLOAT, NULL, NULL },
  { "health", 0, { 4 }, AF_INT, ActorScr_SetHealth, ActorScr_GetHealth },
  { "maxhealth", 0, { 4 }, AF_INT, ActorScr_SetMaxHealth, ActorScr_GetMaxHealth },
  { "engagemindist", 0, { 4 }, AF_FLOAT, ActorScr_ReadOnly, ActorScr_GetEngageMinDist },
  { "engageminfalloffdist", 0, { 4 }, AF_FLOAT, ActorScr_ReadOnly, ActorScr_GetEngageMinFalloffDist },
  { "engagemaxdist", 0, { 4 }, AF_FLOAT, ActorScr_ReadOnly, ActorScr_GetEngageMaxDist },
  { "engagemaxfalloffdist", 0, { 4 }, AF_FLOAT, ActorScr_ReadOnly, ActorScr_GetEngageMaxFalloffDist },
  { "relativedir", 0, { 4 }, AF_INT, ActorScr_ReadOnly, ActorScr_GetRelativeDir },
  { "gunblockedbywall", 0, { 4 }, AF_INT, ActorScr_ReadOnly, ActorScr_GetGunBlockedByWall },
  { "alertlevelint", 0, { 4 }, AF_INT, ActorScr_ReadOnly, ActorScr_GetAlertLevelInt },
  { "script", 0, { 2 }, AF_STRING, ActorScr_ReadOnly, ActorScr_GetAnimScript },
  { "prevscript", 0, { 2 }, AF_STRING, ActorScr_ReadOnly, ActorScr_GetPreviousAnimScript },
  { "stairsstate", 0, { 2 }, AF_STRING, ActorScr_ReadOnly, ActorScr_GetStairsState },
  { "lookaheadhitsstairs", 0, { 4 }, AF_INT, ActorScr_ReadOnly, ActorScr_GetLookaheadHitsStairs },
  { "combatmode", 0, { 2 }, AF_STRING, ActorScr_SetIW4CombatMode, ActorScr_GetIW4CombatMode },
  { "doingambush", 0, { 4 }, AF_INT, ActorScr_ReadOnly, ActorScr_GetIW4DoingAmbush },
  { "teammovewaittime", ACTOR_FIELD_OFFSET(iTeamMoveWaitTime), { 4 }, AF_INT, ActorScr_ReadOnly, NULL },
  { "combattime", 0, { 4 }, AF_FLOAT, ActorScr_SetIW4CombatTime, ActorScr_GetIW4CombatTime },
  { "suppressedtime", 0, { 4 }, AF_FLOAT, ActorScr_SetIW4SuppressedTime, ActorScr_GetIW4SuppressedTime },
  { "forceragdollimmediate", 0, { 4 }, AF_INT, ActorScr_SetIW4ForceRagdollImmediate, ActorScr_GetIW4ForceRagdollImmediate },
  { NULL, 0, { 0 }, AF_INT, NULL, NULL }
};

#undef ACTOR_FIELD_OFFSET

actor_fields_s aifield_list =
{ NULL, 0, { 0 }, AF_INT, NULL, NULL };

const unsigned __int16 *g_AISpeciesNames[MAX_AI_SPECIES] = {};
static unsigned __int16 s_AISpeciesNameValues[MAX_AI_SPECIES] = {};
static bool s_AISpeciesNamesInitialized = false;

void Actor_ResetSpeciesNames()
{
    // SL_ShutdownSystem(1) releases game-script string IDs during map changes.
    // Discard this cache before that happens so the next map interns fresh IDs.
    for (int i = 0; i < MAX_AI_SPECIES; ++i)
    {
        g_AISpeciesNames[i] = nullptr;
        s_AISpeciesNameValues[i] = 0;
    }
    s_AISpeciesNamesInitialized = false;
}

void Actor_InitSpeciesNames()
{
    if (s_AISpeciesNamesInitialized)
        return;

    static char human[] = "human";
    static char dog[] = "dog";
    static char zombie[] = "zombie";
    static char zombieDog[] = "zombie_dog";

    // BO1's table points at 16-bit script-string values. Scr_AllocString
    // returns the value itself, not an address; keep the values in stable
    // storage and point the table at those values.
    s_AISpeciesNameValues[AI_SPECIES_HUMAN] = static_cast<unsigned __int16>(Scr_AllocString(human, 1));
    s_AISpeciesNameValues[AI_SPECIES_DOG] = static_cast<unsigned __int16>(Scr_AllocString(dog, 1));
    s_AISpeciesNameValues[AI_SPECIES_ZOMBIE] = static_cast<unsigned __int16>(Scr_AllocString(zombie, 1));
    s_AISpeciesNameValues[AI_SPECIES_ZOMBIE_DOG] = static_cast<unsigned __int16>(Scr_AllocString(zombieDog, 1));
    for (int i = 0; i < MAX_AI_SPECIES; ++i)
        g_AISpeciesNames[i] = &s_AISpeciesNameValues[i];
    s_AISpeciesNamesInitialized = true;
}

static bool Actor_IsWawZombieAitype(const gentity_s *ent)
{
    if (!ent || !ent->classname)
        return false;
    const char *classname = SL_ConvertToString(ent->classname, SCRIPTINSTANCE_SERVER);
    return classname && strstr(classname, "zombie") != nullptr;
}

void __cdecl ActorScr_SetSpecies(actor_s *pSelf, const actor_fields_s *pField)
{
    const char *v1; // eax
    const char *v2; // eax
    AISpecies i; // [esp+0h] [ebp-8h]
    unsigned int type; // [esp+4h] [ebp-4h]

    if ( !pSelf && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game\\actor_fields.cpp", 304, 0, "%s", "pSelf") )
        __debugbreak();
    Actor_InitSpeciesNames();
    type = Scr_GetConstString(0, SCRIPTINSTANCE_SERVER);
    for ( i = AI_SPECIES_HUMAN; i < MAX_AI_SPECIES; ++i )
    {
        if ( type == *g_AISpeciesNames[i] )
        {
            // WaW's original zombie aitype intentionally says "human" for
            // script compatibility. Keep that value visible to scripts while
            // selecting BO1's zombie thinker internally.
            if (i == AI_SPECIES_HUMAN && Actor_IsWawZombieAitype(pSelf->ent))
                i = AI_SPECIES_ZOMBIE;
            pSelf->species = i;
            pSelf->ent->s.lerp.u.actor.species = static_cast<int32_t>(i);
            G_DObjUpdate(pSelf->ent);
            return;
        }
    }
    v1 = SL_ConvertToString(type, SCRIPTINSTANCE_SERVER);
    v2 = va("unknown type '%s', should be human, dog, zombie, zombie_dog\n", v1);
    Scr_Error(v2, 0);
}

void __cdecl ActorScr_GetSpecies(actor_s *pSelf, const actor_fields_s *pField)
{
    if ( !pSelf && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game\\actor_fields.cpp", 330, 0, "%s", "pSelf") )
        __debugbreak();
    Actor_InitSpeciesNames();
    if ( static_cast<unsigned int>(pSelf->species) >= MAX_AI_SPECIES
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\game\\actor_fields.cpp",
                    331,
                    0,
                    "pSelf->species doesn't index MAX_AI_SPECIES\n\t%i not in [0, %i)",
                    pSelf->species,
                    MAX_AI_SPECIES) )
    {
        __debugbreak();
    }
    const AISpecies scriptSpecies = pSelf->species == AI_SPECIES_ZOMBIE && Actor_IsWawZombieAitype(pSelf->ent)
        ? AI_SPECIES_HUMAN
        : pSelf->species;
    Scr_AddConstString(*g_AISpeciesNames[scriptSpecies], SCRIPTINSTANCE_SERVER);
}

void __cdecl ActorScr_GetIsDog(actor_s *pSelf, const actor_fields_s *pField)
{
    unsigned __int8 LocalClientSourceRange; // al

    if ( !pSelf && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game\\actor_fields.cpp", 343, 0, "%s", "pSelf") )
        __debugbreak();
    if ( static_cast<unsigned int>(pSelf->species) >= MAX_AI_SPECIES
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\game\\actor_fields.cpp",
                    344,
                    0,
                    "pSelf->species doesn't index MAX_AI_SPECIES\n\t%i not in [0, %i)",
                    pSelf->species,
                    MAX_AI_SPECIES) )
    {
        __debugbreak();
    }
    Scr_AddBool(pSelf->species == AI_SPECIES_DOG || pSelf->species == AI_SPECIES_ZOMBIE_DOG, SCRIPTINSTANCE_SERVER);
}

void __cdecl ActorScr_Clamp_0_1(actor_s *pSelf, const actor_fields_s *pField)
{
    const char *v2; // eax
    const char *v3; // eax
    float fValue; // [esp+Ch] [ebp-4h]

    if ( !pSelf && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game\\actor_fields.cpp", 370, 0, "%s", "pSelf") )
        __debugbreak();
    if ( !pField && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game\\actor_fields.cpp", 375, 0, "%s", "pField") )
        __debugbreak();
    fValue = Scr_GetFloat(0, SCRIPTINSTANCE_SERVER);
    if ( fValue <= 1.0 )
    {
        if ( fValue < 0.0 )
        {
            v3 = va("actor field %s clamped from %g to 0\n", pField->name, fValue);
            Scr_Error(v3, 0);
            fValue = 0.0f;
        }
    }
    else
    {
        v2 = va("actor field %s clamped from %g to 1\n", pField->name, fValue);
        Scr_Error(v2, 0);
        fValue = 1.0f;
    }
    *(float *)((char *)&pSelf->ent + pField->ofs) = fValue;
}

void __cdecl ActorScr_Clamp_0_Positive(actor_s *pSelf, const actor_fields_s *pField)
{
    const char *v2; // eax
    float value; // [esp+Ch] [ebp-4h]

    if ( !pSelf && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game\\actor_fields.cpp", 403, 0, "%s", "pSelf") )
        __debugbreak();
    if ( !pField && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game\\actor_fields.cpp", 408, 0, "%s", "pField") )
        __debugbreak();
    value = Scr_GetFloat(0, SCRIPTINSTANCE_SERVER);
    if ( value < 0.0 )
    {
        v2 = va("actor field %s clamped from %g to 0\n", pField->name, value);
        Scr_Error(v2, 0);
        value = 0.0f;
    }
    *(float *)((char *)&pSelf->ent + pField->ofs) = value;
}

void __cdecl ActorScr_ReadOnly(actor_s *pSelf, const actor_fields_s *pField)
{
    const char *v2; // eax

    if ( !pSelf && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game\\actor_fields.cpp", 431, 0, "%s", "pSelf") )
        __debugbreak();
    if ( !pField && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game\\actor_fields.cpp", 434, 0, "%s", "pField") )
        __debugbreak();
    v2 = va("actor field %s is read-only", pField->name);
    Scr_Error(v2, 0);
}

void __cdecl ActorScr_SetGoalRadius(actor_s *pSelf, const actor_fields_s *pField)
{
    float radius; // [esp+4h] [ebp-4h]

    if ( !pSelf && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game\\actor_fields.cpp", 451, 0, "%s", "pSelf") )
        __debugbreak();
    radius = Scr_GetFloat(0, SCRIPTINSTANCE_SERVER);
    if ( radius < 0.0 )
        Scr_ParamError(0, "radius must be >= 0", SCRIPTINSTANCE_SERVER);
    Actor_SetGoalRadius(&pSelf->scriptGoal, radius);
}

void __cdecl ActorScr_SetGoalHeight(actor_s *pSelf, const actor_fields_s *pField)
{
    float height; // [esp+0h] [ebp-4h]

    if ( !pSelf && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game\\actor_fields.cpp", 469, 0, "%s", "pSelf") )
        __debugbreak();
    height = Scr_GetFloat(0, SCRIPTINSTANCE_SERVER);
    Actor_SetGoalHeight(&pSelf->scriptGoal, height);
}

void __cdecl ActorScr_SetTime(actor_s *pSelf, const actor_fields_s *pField)
{
    float v2; // [esp+4h] [ebp-10h]

    if ( !pSelf && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game\\actor_fields.cpp", 483, 0, "%s", "pSelf") )
        __debugbreak();
    if ( !pField && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game\\actor_fields.cpp", 486, 0, "%s", "pField") )
        __debugbreak();
    if ( pField->type
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\game\\actor_fields.cpp",
                    488,
                    0,
                    "%s",
                    "pField->type == AF_INT") )
    {
        __debugbreak();
    }
    v2 = Scr_GetFloat(0, SCRIPTINSTANCE_SERVER) * 1000.0;
    *(int *)((char *)&pSelf->ent + pField->ofs) = (int)(v2 + 9.313225746154785e-10);
}

void __cdecl ActorScr_GetTime(actor_s *pSelf, const actor_fields_s *pField)
{
    if ( !pField && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game\\actor_fields.cpp", 501, 0, "%s", "pField") )
        __debugbreak();
    if ( pField->type
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\game\\actor_fields.cpp",
                    502,
                    0,
                    "%s",
                    "pField->type == AF_INT") )
    {
        __debugbreak();
    }
    Scr_AddFloat((float)*(int *)((char *)&pSelf->ent + pField->ofs) * 0.001, SCRIPTINSTANCE_SERVER);
}

void __cdecl ActorScr_SetWeapon(actor_s *pSelf, const actor_fields_s *pField)
{
    const char *v2; // eax
    const char *String; // eax
    const char *weapName; // [esp+0h] [ebp-8h]

    if ( !pSelf && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game\\actor_fields.cpp", 517, 0, "%s", "pSelf") )
        __debugbreak();
    if ( !pField && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game\\actor_fields.cpp", 520, 0, "%s", "pField") )
        __debugbreak();
    if ( pField->type
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\game\\actor_fields.cpp",
                    522,
                    0,
                    "%s",
                    "pField->type == AF_INT") )
    {
        __debugbreak();
    }
    weapName = Scr_GetString(0, SCRIPTINSTANCE_SERVER);
    if ( !G_GetWeaponIndexForName(weapName) )
    {
        v2 = va("Can't find weapon [%s].    It probably needs to be precached.", weapName);
        Scr_ParamError(0, v2, SCRIPTINSTANCE_SERVER);
    }
    String = Scr_GetString(0, SCRIPTINSTANCE_SERVER);
    *(int *)((char *)&pSelf->ent + pField->ofs) = G_GetWeaponIndexForName(String);
}

void __cdecl ActorScr_GetWeapon(actor_s *pSelf, const actor_fields_s *pField)
{
    const WeaponDef *weaponDef; // [esp+0h] [ebp-4h]

    if ( !pField && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game\\actor_fields.cpp", 541, 0, "%s", "pField") )
        __debugbreak();
    if ( pField->type
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\game\\actor_fields.cpp",
                    542,
                    0,
                    "%s",
                    "pField->type == AF_INT") )
    {
        __debugbreak();
    }
    weaponDef = BG_GetWeaponDef(*(unsigned int *)((char *)&pSelf->ent + pField->ofs));
    if ( weaponDef )
        Scr_AddString((char *)weaponDef->szInternalName, SCRIPTINSTANCE_SERVER);
}

void __cdecl ActorScr_GetGroundType(actor_s *pSelf, const actor_fields_s *pField)
{
    char *v2; // eax

    if ( !pSelf && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game\\actor_fields.cpp", 557, 0, "%s", "pSelf") )
        __debugbreak();
    if ( !pField && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game\\actor_fields.cpp", 558, 0, "%s", "pField") )
        __debugbreak();
    if ( pField->type != AF_STRING
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\game\\actor_fields.cpp",
                    559,
                    0,
                    "%s",
                    "pField->type == AF_STRING") )
    {
        __debugbreak();
    }
    if ( pField->ofs != offsetof(actor_s, Physics.iSurfaceType)
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\game\\actor_fields.cpp",
                    560,
                    0,
                    "%s",
                    "pField->ofs == AFOFS( Physics.iSurfaceType )") )
    {
        __debugbreak();
    }
    if ( pSelf->Physics.iSurfaceType )
    {
        v2 = (char *)Com_SurfaceTypeToName(pSelf->Physics.iSurfaceType);
        Scr_AddString(v2, SCRIPTINSTANCE_SERVER);
    }
}

void __cdecl ActorScr_SetLastEnemySightPos(actor_s *pSelf, const actor_fields_s *pField)
{
    if ( !pSelf && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game\\actor_fields.cpp", 608, 0, "%s", "pSelf") )
        __debugbreak();
    if ( !pField && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game\\actor_fields.cpp", 609, 0, "%s", "pField") )
        __debugbreak();
    if ( pField->type != AF_VECTOR
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\game\\actor_fields.cpp",
                    610,
                    0,
                    "%s",
                    "pField->type == AF_VECTOR") )
    {
        __debugbreak();
    }
    if ( pField->ofs != offsetof(actor_s, lastEnemySightPos)
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\game\\actor_fields.cpp",
                    611,
                    0,
                    "%s",
                    "pField->ofs == AFOFS( lastEnemySightPos )") )
    {
        __debugbreak();
    }
    if ( Scr_GetType(0, SCRIPTINSTANCE_SERVER) )
    {
        Scr_GetVector(0, pSelf->lastEnemySightPos, SCRIPTINSTANCE_SERVER);
        pSelf->lastEnemySightPosValid = 1;
    }
    else
    {
        pSelf->lastEnemySightPosValid = 0;
    }
}

void __cdecl ActorScr_GetLastEnemySightPos(actor_s *pSelf, const actor_fields_s *pField)
{
    if ( !pSelf && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game\\actor_fields.cpp", 631, 0, "%s", "pSelf") )
        __debugbreak();
    if ( !pField && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game\\actor_fields.cpp", 632, 0, "%s", "pField") )
        __debugbreak();
    if ( pField->type != AF_VECTOR
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\game\\actor_fields.cpp",
                    633,
                    0,
                    "%s",
                    "pField->type == AF_VECTOR") )
    {
        __debugbreak();
    }
    if ( pField->ofs != offsetof(actor_s, lastEnemySightPos)
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\game\\actor_fields.cpp",
                    634,
                    0,
                    "%s",
                    "pField->ofs == AFOFS( lastEnemySightPos )") )
    {
        __debugbreak();
    }
    if ( pSelf->lastEnemySightPosValid )
        Scr_AddVector(pSelf->lastEnemySightPos, SCRIPTINSTANCE_SERVER);
}

void __cdecl ActorScr_GetPathGoalPos(actor_s *self, const actor_fields_s *field)
{
    if ( !self && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game\\actor_fields.cpp", 649, 0, "%s", "self") )
        __debugbreak();
    if ( !field && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game\\actor_fields.cpp", 650, 0, "%s", "field") )
        __debugbreak();
    if ( field->type != AF_VECTOR
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\game\\actor_fields.cpp",
                    651,
                    0,
                    "%s",
                    "field->type == AF_VECTOR") )
    {
        __debugbreak();
    }
    if ( field->ofs != offsetof(actor_s, Path.vFinalGoal)
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\game\\actor_fields.cpp",
                    652,
                    0,
                    "%s",
                    "field->ofs == AFOFS( Path.vFinalGoal )") )
    {
        __debugbreak();
    }
    if ( Actor_HasPath(self) )
        Scr_AddVector(self->Path.vFinalGoal, SCRIPTINSTANCE_SERVER);
}

void __cdecl ActorScr_SetFixedNode(actor_s *self, const actor_fields_s *field)
{
    if ( !self && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game\\actor_fields.cpp", 667, 0, "%s", "self") )
        __debugbreak();
    if ( !field && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game\\actor_fields.cpp", 668, 0, "%s", "field") )
        __debugbreak();
    if ( field->type != AF_BYTE
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\game\\actor_fields.cpp",
                    669,
                    0,
                    "%s",
                    "field->type == AF_BYTE") )
    {
        __debugbreak();
    }
    self->fixedNode = Scr_GetInt(0, SCRIPTINSTANCE_SERVER) != 0;
    self->exposedStartTime = 0x80000000;
}

void __cdecl ActorScr_GetMoveMode(actor_s *pSelf, const actor_fields_s *pField)
{
    if ( !pSelf && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game\\actor_fields.cpp", 683, 0, "%s", "pSelf") )
        __debugbreak();
    if ( !pField && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game\\actor_fields.cpp", 684, 0, "%s", "pField") )
        __debugbreak();
    if ( pField->type != AF_STRING
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\game\\actor_fields.cpp",
                    685,
                    0,
                    "%s",
                    "pField->type == AF_STRING") )
    {
        __debugbreak();
    }
    if ( pField->ofs != offsetof(actor_s, moveMode)
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\game\\actor_fields.cpp",
                    686,
                    0,
                    "%s",
                    "pField->ofs == AFOFS( moveMode )") )
    {
        __debugbreak();
    }
    switch ( pSelf->moveMode )
    {
        case AI_MOVE_STOP:
            Scr_AddConstString(actor_scr_const.stop, SCRIPTINSTANCE_SERVER);
            break;
        case AI_MOVE_STOP_SOON:
            Scr_AddConstString(actor_scr_const.stop_soon, SCRIPTINSTANCE_SERVER);
            break;
        case AI_MOVE_WALK:
            Scr_AddConstString(actor_scr_const.walk, SCRIPTINSTANCE_SERVER);
            break;
        case AI_MOVE_RUN:
            Scr_AddConstString(actor_scr_const.run, SCRIPTINSTANCE_SERVER);
            break;
        default:
            if ( !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game\\actor_fields.cpp", 707, 0, "unhandled") )
                __debugbreak();
            break;
    }
}

void __cdecl Cmd_AI_f()
{
    int bInvertSelection; // [esp+0h] [ebp-21Ch]
    char *pszEntity; // [esp+4h] [ebp-218h]
    const actor_fields_s *fields; // [esp+8h] [ebp-214h]
    char szEntity[256]; // [esp+Ch] [ebp-210h] BYREF
    char szField[260]; // [esp+10Ch] [ebp-110h] BYREF
    const actor_fields_s *pField; // [esp+214h] [ebp-8h]
    int argc; // [esp+218h] [ebp-4h]

    bInvertSelection = 0;
    argc = SV_Cmd_Argc();
    if ( argc < 3 )
    {
        Cmd_AI_PrintUsage();
        return;
    }
    SV_Cmd_ArgvBuffer(2, szField, 256);
    if ( I_stricmp(szField, "list") )
    {
        if ( I_stricmp(szField, "delete") )
        {
            fields = aifields;
            pField = FindFieldForName(aifields, szField);
            if ( !pField )
            {
                fields = sentientfields;
                pField = FindFieldForName(sentientfields, szField);
                if ( !pField )
                {
                    fields = entfields;
                    pField = FindFieldForName(entfields, szField);
                    if ( !pField )
                    {
                        Cmd_AI_PrintUsage();
                        Com_PrintError(0, "%s is not an actor or entity field\n", szField);
                        return;
                    }
                }
            }
        }
        else
        {
            pField = &aifield_delete;
            fields = 0;
        }
    }
    else
    {
        pField = &aifield_list;
        fields = 0;
    }
    if ( !pField
        && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game\\actor_fields.cpp", 1296, 0, "%s", "pField") )
    {
        __debugbreak();
    }
    SV_Cmd_ArgvBuffer(1, szEntity, 256);
    pszEntity = szEntity;
    if ( szEntity[0] == 33 )
    {
        bInvertSelection = 1;
        pszEntity = &szEntity[1];
    }
    if ( isdigit(*pszEntity) )
    {
        Cmd_AI_EntityNumber(argc, fields, pField, pszEntity, bInvertSelection);
    }
    else if ( I_stricmp(pszEntity, "all") )
    {
        if ( I_stricmp(pszEntity, "axis") )
        {
            if ( I_stricmp(pszEntity, "allies") )
                Cmd_AI_Name(argc, fields, pField, pszEntity, bInvertSelection);
            else
                Cmd_AI_Team(argc, fields, pField, 4, bInvertSelection);
        }
        else
        {
            Cmd_AI_Team(argc, fields, pField, 2, bInvertSelection);
        }
    }
    else
    {
        Cmd_AI_Team(argc, fields, pField, -1, bInvertSelection);
    }
}

const actor_fields_s *__cdecl FindFieldForName(const actor_fields_s *fields, const char *pszFieldName)
{
    int i; // [esp+0h] [ebp-4h]

    for ( i = 0; fields[i].name; ++i )
    {
        if ( !I_stricmp(pszFieldName, fields[i].name) )
            return &fields[i];
    }
    return 0;
}

void Cmd_AI_PrintUsage()
{
    Com_Printf(0, "^5USAGE: ai (!)target field (value), or ai (!) target [list/delete]\n");
    Com_Printf(
        0,
        "^5target can be an entity number, a targetname, an entity classname,\n        'all', 'axis', 'allies', or 'neutral'\n");
    Com_Printf(0, "^5if ! immediately precedes target, it uses AI that don't match target\n");
    Com_Printf(0, "^5field can be one of:\n");
    PrintFieldUsage(aifields);
    PrintFieldUsage(sentientfields);
    PrintFieldUsage(entfields);
}

void __cdecl PrintFieldUsage(const actor_fields_s *fields)
{
    const char *v1; // eax
    int i; // [esp+8h] [ebp-4h]

    for ( i = 0; fields[i].name; ++i )
    {
        switch ( fields[i].type )
        {
            case AF_INT:
                Com_Printf(0, "^5    %-20s: %s\n", fields[i].name, "int");
                break;
            case AF_SHORT:
                Com_Printf(0, "^5    %-20s: %s\n", fields[i].name, "short");
                break;
            case AF_BYTE:
                Com_Printf(0, "^5    %-20s: %s\n", fields[i].name, "byte");
                break;
            case AF_FLOAT:
                Com_Printf(0, "^5    %-20s: %s\n", fields[i].name, "float");
                break;
            case AF_STRING:
            case AF_MODEL:
                Com_Printf(0, "^5    %-20s: %s\n", fields[i].name, "string");
                break;
            case AF_VECTOR:
                Com_Printf(0, "^5    %-20s: %s\n", fields[i].name, "vector");
                break;
            case AF_ENTITY:
            case AF_ENTHANDLE:
                Com_Printf(0, "^5    %-20s: %s\n", fields[i].name, "entnum");
                break;
            case AF_ACTOR:
                Com_Printf(0, "^5    %-20s: %s\n", fields[i].name, "actor");
                break;
            case AF_SENTIENT:
            case AF_SENTIENTHANDLE:
                Com_Printf(0, "^5    %-20s: %s\n", fields[i].name, "sentient");
                break;
            case AF_CLIENT:
                Com_Printf(0, "^5    %-20s: %s\n", fields[i].name, "clientnum");
                break;
            case AF_PATHNODE:
                Com_Printf(0, "^5    %-20s: %s\n", fields[i].name, "pathnode");
                break;
            case AF_ACTORGROUP:
                Com_Printf(0, "^5    %-20s: %s\n", fields[i].name, "actorgroup");
                break;
            default:
                v1 = va("Cmd_AI_f: unhandled field type %i\n", fields[i].type);
                if ( !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game\\actor_fields.cpp", 770, 0, v1) )
                    __debugbreak();
                break;
        }
    }
}

void __cdecl Cmd_AI_EntityNumber(
                int argc,
                const actor_fields_s *fields,
                const actor_fields_s *pField,
                const char *szNum,
                int bInvertSelection)
{
    actor_s *actor; // [esp+0h] [ebp-8h]
    unsigned int entnum; // [esp+4h] [ebp-4h]

    entnum = atoi(szNum);
    if ( bInvertSelection )
    {
        for ( actor = Actor_FirstActor(-1); actor; actor = Actor_NextActor(actor, -1) )
        {
            if ( actor->ent->s.number != entnum )
                Cmd_AI_Dispatch(argc, actor, fields, pField);
        }
    }
    else if ( entnum < MAX_GENTITIES )
    {
        if ( level.gentities[entnum].actor )
        {
            Cmd_AI_Dispatch(argc, level.gentities[entnum].actor, fields, pField);
        }
        else
        {
            Cmd_AI_PrintUsage();
            Com_PrintError(0, "entity number %i is not an actor\n", entnum);
        }
    }
    else
    {
        Cmd_AI_PrintUsage();
        Com_PrintError(0, "%i is not a valid entity number\n", entnum);
    }
}

void __cdecl Cmd_AI_Dispatch(int argc, actor_s *pSelf, const actor_fields_s *fields, const actor_fields_s *pField)
{
    unsigned __int8 *v4; // eax
    unsigned __int8 *v5; // eax

    if ( argc < 3
        && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game\\actor_fields.cpp", 1120, 0, "%s", "argc >= 3") )
    {
        __debugbreak();
    }
    if ( !pSelf && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game\\actor_fields.cpp", 1121, 0, "%s", "pSelf") )
        __debugbreak();
    if ( !pSelf->ent
        && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game\\actor_fields.cpp", 1122, 0, "%s", "pSelf->ent") )
    {
        __debugbreak();
    }
    if ( !pField
        && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game\\actor_fields.cpp", 1126, 0, "%s", "pField") )
    {
        __debugbreak();
    }
    if ( pField == &aifield_list )
    {
        if ( fields )
        {
            if ( !Assert_MyHandler(
                            "C:\\projects_pc\\cod\\codsrc\\src\\game\\actor_fields.cpp",
                            1131,
                            0,
                            "%s",
                            "fields == NULL") )
                __debugbreak();
        }
        Cmd_AI_DisplayInfo(pSelf);
    }
    else if ( pField == &aifield_delete )
    {
        if ( fields
            && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game\\actor_fields.cpp", 1136, 0, "%s", "fields == NULL") )
        {
            __debugbreak();
        }
        Cmd_AI_Delete(pSelf);
    }
    else if ( argc == 3 )
    {
        if ( !fields
            && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game\\actor_fields.cpp", 1141, 0, "%s", "fields != NULL") )
        {
            __debugbreak();
        }
        v4 = (unsigned __int8 *)BaseForFields(pSelf, fields);
        Cmd_AI_DisplayValue(pSelf, v4, pField);
    }
    else
    {
        if ( !fields
            && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game\\actor_fields.cpp", 1146, 0, "%s", "fields != NULL") )
        {
            __debugbreak();
        }
        v5 = (unsigned __int8 *)BaseForFields(pSelf, fields);
        Cmd_AI_SetValue(pSelf, argc, v5, pField);
    }
}

gentity_s *__cdecl BaseForFields(actor_s *actor, const actor_fields_s *fields)
{
    if ( fields == aifields )
        return (gentity_s *)actor;
    if ( fields == sentientfields )
        return (gentity_s *)actor->sentient;
    if ( fields == entfields )
        return actor->ent;
    if ( !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\game\\actor_fields.cpp",
                    270,
                    0,
                    "BaseForFields: invalid fields[]") )
        __debugbreak();
    Com_Error(ERR_DROP, "BaseForFields: invalid fields[]");
    return 0;
}

void __cdecl Cmd_AI_DisplayInfo(actor_s *actor)
{
    const char *v1; // eax
    const char *v2; // eax
    const char *v3; // [esp-4h] [ebp-4h]

    if ( !actor && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game\\actor_fields.cpp", 805, 0, "%s", "actor") )
        __debugbreak();
    if ( !actor->ent
        && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game\\actor_fields.cpp", 806, 0, "%s", "actor->ent") )
    {
        __debugbreak();
    }
    if ( !actor->ent->classname
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\game\\actor_fields.cpp",
                    807,
                    0,
                    "%s",
                    "actor->ent->classname") )
    {
        __debugbreak();
    }
    if ( !actor->sentient
        && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game\\actor_fields.cpp", 808, 0, "%s", "actor->sentient") )
    {
        __debugbreak();
    }
    v3 = SL_ConvertToString(actor->ent->classname, SCRIPTINSTANCE_SERVER);
    v1 = Sentient_NameForTeam(actor->sentient->eTeam);
    Com_Printf(0, "ent %i (%-7s) %-24s", actor->ent->s.number, v1, v3);
    if ( actor->ent->targetname )
    {
        v2 = SL_ConvertToString(actor->ent->targetname, SCRIPTINSTANCE_SERVER);
        Com_Printf(0, " targetname %s", v2);
    }
    Com_Printf(0, "\n");
}

void __cdecl Cmd_AI_Delete(actor_s *actor)
{
    if ( !actor && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game\\actor_fields.cpp", 827, 0, "%s", "actor") )
        __debugbreak();
    if ( !actor->ent
        && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game\\actor_fields.cpp", 828, 0, "%s", "actor->ent") )
    {
        __debugbreak();
    }
    G_FreeEntityDelay(actor->ent);
}

void __cdecl Cmd_AI_DisplayValue(actor_s *pSelf, unsigned __int8 *pBase, const actor_fields_s *pField)
{
    unsigned int v3; // eax
    unsigned int v4; // eax
    const char *v5; // eax
    const char *v6; // eax
    const char *v7; // [esp+18h] [ebp-2Ch]
    const char *v8; // [esp+1Ch] [ebp-28h]
    const char *v9; // [esp+20h] [ebp-24h]
    const char *v10; // [esp+24h] [ebp-20h]
    const char *v11; // [esp+28h] [ebp-1Ch]
    const char *v12; // [esp+2Ch] [ebp-18h]
    unsigned __int16 str; // [esp+34h] [ebp-10h]
    pathnode_t *pNode; // [esp+38h] [ebp-Ch]
    unsigned int i; // [esp+3Ch] [ebp-8h]
    int entnum; // [esp+40h] [ebp-4h]

    if ( !pField && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game\\actor_fields.cpp", 848, 0, "%s", "pField") )
        __debugbreak();
    entnum = pSelf->ent->s.number;
    if ( pField->getter == ActorScr_GetTime )
    {
        if ( pField->type )
        {
            if ( !Assert_MyHandler(
                            "C:\\projects_pc\\cod\\codsrc\\src\\game\\actor_fields.cpp",
                            854,
                            0,
                            "%s",
                            "pField->type == AF_INT") )
                __debugbreak();
        }
        Com_Printf(0, "ent %i: %s = %g\n", entnum, pField->name, (float)((float)*(int *)&pBase[pField->ofs] * 0.001));
    }
    else
    {
        switch ( pField->type )
        {
            case AF_INT:
                Com_Printf(0, "ent %i: %s = %i\n", entnum, pField->name, *(unsigned int *)&pBase[pField->ofs]);
                break;
            case AF_SHORT:
                Com_Printf(0, "ent %i: %s = %i\n", entnum, pField->name, *(__int16 *)&pBase[pField->ofs]);
                break;
            case AF_BYTE:
                Com_Printf(0, "ent %i: %s = %i\n", entnum, pField->name, pBase[pField->ofs]);
                break;
            case AF_FLOAT:
                Com_Printf(0, "ent %i: %s = %g\n", entnum, pField->name, *(float *)&pBase[pField->ofs]);
                break;
            case AF_STRING:
                str = *(_WORD *)&pBase[pField->ofs];
                if ( str )
                {
                    v12 = SL_ConvertToString(str, SCRIPTINSTANCE_SERVER);
                    Com_Printf(0, "ent %i: %s = %s\n", entnum, pField->name, v12);
                }
                else
                {
                    Com_Printf(0, "ent %i: %s = %s\n", entnum, pField->name, "<undefined>");
                }
                break;
            case AF_VECTOR:
                Com_Printf(
                    0,
                    "ent %i: %s = %g %g %g\n",
                    entnum,
                    pField->name,
                    *(float *)&pBase[pField->ofs],
                    *(float *)&pBase[pField->ofs + 4],
                    *(float *)&pBase[pField->ofs + 8]);
                break;
            case AF_ENTITY:
                {
                    gentity_s *const entity = *reinterpret_cast<gentity_s **>(&pBase[pField->ofs]);
                    if (!entity)
                        goto LABEL_43;

                    const uintptr_t entityAddress = reinterpret_cast<uintptr_t>(entity);
                    const uintptr_t entitiesAddress = reinterpret_cast<uintptr_t>(level.gentities);
                    const uintptr_t entityArrayBytes = sizeof(gentity_s) * MAX_GENTITIES;
                    if (entityAddress < entitiesAddress || entityAddress - entitiesAddress >= entityArrayBytes ||
                        (entityAddress - entitiesAddress) % sizeof(gentity_s) != 0)
                    {
                        if (!Assert_MyHandler(
                                "C:\\projects_pc\\cod\\codsrc\\src\\game\\actor_fields.cpp",
                                894,
                                0,
                                "%s",
                                "entity points to a valid level.gentities element"))
                        {
                            __debugbreak();
                        }
                        goto LABEL_43;
                    }

                    i = static_cast<int>((entityAddress - entitiesAddress) / sizeof(gentity_s));
                }
                if ( !level.gentities[i].targetname )
                    goto LABEL_46;
                v11 = SL_ConvertToString(level.gentities[i].targetname, SCRIPTINSTANCE_SERVER);
                Com_Printf(0, "ent %i: %s = %i (targetname %s)\n", entnum, pField->name, i, v11);
                break;
            case AF_ENTHANDLE:
                //if ( !EntHandle::isDefined((EntHandle *)&pBase[pField->ofs]) )
                if ( !((EntHandle *)&pBase[pField->ofs])->isDefined() )
                    goto LABEL_43;
                //i = EntHandle::entnum((EntHandle *)&pBase[pField->ofs]);
                i = ((EntHandle *)&pBase[pField->ofs])->entnum();
                if ( i >= MAX_GENTITIES
                    && !Assert_MyHandler(
                                "C:\\projects_pc\\cod\\codsrc\\src\\game\\actor_fields.cpp",
                                908,
                                0,
                                "%s",
                                "i >= 0 && i < MAX_GENTITIES") )
                {
                    __debugbreak();
                }
                if ( !level.gentities[i].targetname )
                    goto LABEL_46;
                v10 = SL_ConvertToString(level.gentities[i].targetname, SCRIPTINSTANCE_SERVER);
                Com_Printf(0, "ent %i: %s = %i (targetname %s)\n", entnum, pField->name, i, v10);
                break;
            case AF_ACTOR:
                if ( !*(unsigned int *)&pBase[pField->ofs] )
                    goto LABEL_43;
                i = ***(unsigned int ***)&pBase[pField->ofs];
                if ( !level.gentities[i].targetname )
                    goto LABEL_46;
                v9 = SL_ConvertToString(level.gentities[i].targetname, SCRIPTINSTANCE_SERVER);
                Com_Printf(0, "ent %i: %s = %i (targetname %s)\n", entnum, pField->name, i, v9);
                break;
            case AF_SENTIENT:
                if ( !*(unsigned int *)&pBase[pField->ofs] )
                    goto LABEL_43;
                i = ***(unsigned int ***)&pBase[pField->ofs];
                if ( !level.gentities[i].targetname )
                    goto LABEL_46;
                v8 = SL_ConvertToString(level.gentities[i].targetname, SCRIPTINSTANCE_SERVER);
                Com_Printf(0, "ent %i: %s = %i (targetname %s)\n", entnum, pField->name, i, v8);
                break;
            case AF_SENTIENTHANDLE:
                //if ( !SentientHandle::isDefined((SentientHandle *)&pBase[pField->ofs]) )
                if ( !((SentientHandle *)&pBase[pField->ofs])->isDefined() )
                    goto LABEL_43;
                //i = SentientHandle::sentient((SentientHandle *)&pBase[pField->ofs])->ent->s.number;
                i = ((SentientHandle *)&pBase[pField->ofs])->sentient()->ent->s.number;
                if ( level.gentities[i].targetname )
                {
                    v7 = SL_ConvertToString(level.gentities[i].targetname, SCRIPTINSTANCE_SERVER);
                    Com_Printf(0, "ent %i: %s = %i (targetname %s)\n", entnum, pField->name, i, v7);
                }
                else
                {
LABEL_46:
                    Com_Printf(0, "ent %i: %s = %i (targetname %s)\n", entnum, pField->name, i, "<undefined>");
                }
                break;
            case AF_CLIENT:
                {
                    const gclient_s *const client = *reinterpret_cast<gclient_s **>(&pBase[pField->ofs]);
                    const int clientNum = client ? static_cast<int>(client - level.clients) : -1;
                    Com_Printf(0, "ent %i: %s = client %i\n", entnum, pField->name, clientNum);
                }
                break;
            case AF_PATHNODE:
                pNode = *(pathnode_t **)&pBase[pField->ofs];
                if ( pNode )
                {
                    v3 = Path_ConvertNodeToIndex(pNode);
                    Com_Printf(0, "ent %i: %s = node %i\n", entnum, pField->name, v3);
                }
                else
                {
LABEL_43:
                    Com_Printf(0, "ent %i: %s = (null)\n", entnum, pField->name);
                }
                break;
            case AF_ACTORGROUP:
                return;
            case AF_MODEL:
                v4 = G_ModelName(pBase[pField->ofs]);
                v5 = SL_ConvertToString(v4, SCRIPTINSTANCE_SERVER);
                Com_Printf(0, "ent %i: %s = %s\n", entnum, pField->name, v5);
                break;
            default:
                v6 = va("Cmd_AI_f: unhandled field type %i for %s\n", pField->type, pField->name);
                if ( !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game\\actor_fields.cpp", 973, 0, v6) )
                    __debugbreak();
                break;
        }
    }
}

void __cdecl Cmd_AI_SetValue(actor_s *pSelf, int argc, unsigned __int8 *pBase, const actor_fields_s *pField)
{
    const char *v4; // eax
    float v5; // [esp+8h] [ebp-130h]
    float v6; // [esp+10h] [ebp-128h]
    float f; // [esp+20h] [ebp-118h]
    float fa; // [esp+20h] [ebp-118h]
    int i; // [esp+24h] [ebp-114h]
    char arg[256]; // [esp+28h] [ebp-110h] BYREF
    float v[3]; // [esp+12Ch] [ebp-Ch]

    if ( !pField && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game\\actor_fields.cpp", 993, 0, "%s", "pField") )
        __debugbreak();
    if ( pField->setter == ActorScr_ReadOnly )
    {
        Com_PrintError(0, "%s is read-only\n", pField->name);
        return;
    }
    if ( pField->setter == ActorScr_SetTime )
    {
        if ( pField->type )
        {
            if ( !Assert_MyHandler(
                            "C:\\projects_pc\\cod\\codsrc\\src\\game\\actor_fields.cpp",
                            1003,
                            0,
                            "%s",
                            "pField->type == AF_INT") )
                __debugbreak();
        }
        if ( argc == 4 )
        {
            SV_Cmd_ArgvBuffer(3, arg, 256);
            v5 = atof(arg);
            v6 = v5 * 1000.0;
            *(unsigned int *)&pBase[pField->ofs] = (int)(v6 + 9.313225746154785e-10);
            return;
        }
LABEL_28:
        Cmd_AI_PrintUsage();
        return;
    }
    if ( pField->getter == ActorScr_SetGoalRadius )
    {
        if ( argc == 4 )
        {
            SV_Cmd_ArgvBuffer(3, arg, 256);
            f = atof(arg);
            Actor_SetGoalRadius(&pSelf->scriptGoal, f);
            return;
        }
        goto LABEL_28;
    }
    switch ( pField->type )
    {
        case AF_INT:
            if ( argc != 4 )
                goto LABEL_28;
            SV_Cmd_ArgvBuffer(3, arg, 256);
            *(unsigned int *)&pBase[pField->ofs] = atoi(arg);
            break;
        case AF_SHORT:
            if ( argc != 4 )
                goto LABEL_28;
            SV_Cmd_ArgvBuffer(3, arg, 256);
            *(_WORD *)&pBase[pField->ofs] = atoi(arg);
            break;
        case AF_BYTE:
            if ( argc != 4 )
                goto LABEL_28;
            SV_Cmd_ArgvBuffer(3, arg, 256);
            pBase[pField->ofs] = atoi(arg);
            break;
        case AF_FLOAT:
            if ( argc != 4 )
                goto LABEL_28;
            SV_Cmd_ArgvBuffer(3, arg, 256);
            fa = atof(arg);
            *(float *)&pBase[pField->ofs] = fa;
            break;
        case AF_STRING:
        case AF_ENTITY:
        case AF_ENTHANDLE:
        case AF_ACTOR:
        case AF_SENTIENT:
        case AF_SENTIENTHANDLE:
        case AF_CLIENT:
        case AF_PATHNODE:
        case AF_ACTORGROUP:
        case AF_MODEL:
            Com_Printf(0, "cannot set from console\n");
            break;
        case AF_VECTOR:
            if ( argc != 6 )
                goto LABEL_28;
            for ( i = 0; i < 3; ++i )
            {
                SV_Cmd_ArgvBuffer(i + 3, arg, 256);
                v[i] = atof(arg);
                *(float *)&pBase[4 * i + pField->ofs] = v[i];
            }
            break;
        default:
            v4 = va("Cmd_AI_f: unhandled field type %i\n", pField->type);
            if ( !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game\\actor_fields.cpp", 1107, 0, v4) )
                __debugbreak();
            break;
    }
}

void __cdecl Cmd_AI_Team(
                int argc,
                const actor_fields_s *fields,
                const actor_fields_s *pField,
                int iTeamFlags,
                int bInvertSelection)
{
    actor_s *actor; // [esp+0h] [ebp-4h]

    if ( bInvertSelection )
        iTeamFlags = ~iTeamFlags;
    for ( actor = Actor_FirstActor(iTeamFlags); actor; actor = Actor_NextActor(actor, iTeamFlags) )
        Cmd_AI_Dispatch(argc, actor, fields, pField);
}

void __cdecl Cmd_AI_Name(
                int argc,
                const actor_fields_s *fields,
                const actor_fields_s *pField,
                char *szName,
                int bInvertSelection)
{
    int offset; // [esp+4h] [ebp-Ch]
    unsigned __int16 name; // [esp+8h] [ebp-8h] BYREF
    actor_s *actor; // [esp+Ch] [ebp-4h]

    if ( I_strnicmp(szName, "actor_", 6) )
        offset = 360;
    else
        offset = 356;
    name = SL_GetString(szName, 0);
    for ( actor = Actor_FirstActor(-1); actor; actor = Actor_NextActor(actor, -1) )
    {
        if ( (*(unsigned __int16 *)((char *)&actor->ent->s.number + offset) == name) == (bInvertSelection == 0) )
            Cmd_AI_Dispatch(argc, actor, fields, pField);
    }
    Scr_SetString(&name, 0, SCRIPTINSTANCE_SERVER);
}

static void ActorFields_SetGenericField(uint8_t *base, actorFieldtype_t type, int offset)
{
    switch (type)
    {
    case AF_SHORT:
        *reinterpret_cast<int16_t *>(base + offset) = static_cast<int16_t>(Scr_GetInt(0, SCRIPTINSTANCE_SERVER));
        return;
    case AF_BYTE:
        base[offset] = static_cast<uint8_t>(Scr_GetInt(0, SCRIPTINSTANCE_SERVER));
        return;
    case AF_PATHNODE:
        *reinterpret_cast<pathnode_t **>(base + offset) = Scr_GetPathnode(0, SCRIPTINSTANCE_SERVER);
        return;
    case AF_SENTIENTHANDLE:
    {
        gentity_s *ent = Scr_GetEntityAllowNull(0);
        sentient_s *sentient = ent ? ent->sentient : nullptr;
        if (ent && !sentient)
        {
            Scr_Error("actor favoriteenemy must reference a sentient entity", SCRIPTINSTANCE_SERVER);
            return;
        }
        reinterpret_cast<SentientHandle *>(base + offset)->setSentient(sentient);
        return;
    }
    case AF_ACTOR:
    case AF_SENTIENT:
    case AF_CLIENT:
    {
        gentity_s *ent = Scr_GetEntityAllowNull(0);
        if (type == AF_ACTOR)
            *reinterpret_cast<actor_s **>(base + offset) = ent ? ent->actor : nullptr;
        else if (type == AF_SENTIENT)
            *reinterpret_cast<sentient_s **>(base + offset) = ent ? ent->sentient : nullptr;
        else
            *reinterpret_cast<gclient_s **>(base + offset) = ent ? ent->client : nullptr;
        return;
    }
    case AF_INT: Scr_SetGenericField(base, F_INT, offset); return;
    case AF_FLOAT: Scr_SetGenericField(base, F_FLOAT, offset); return;
    case AF_STRING: Scr_SetGenericField(base, F_STRING, offset); return;
    case AF_VECTOR: Scr_SetGenericField(base, F_VECTOR, offset); return;
    case AF_ENTITY: Scr_SetGenericField(base, F_ENTITY, offset); return;
    case AF_ENTHANDLE: Scr_SetGenericField(base, F_ENTHANDLE, offset); return;
    case AF_VECTORHACK: Scr_SetGenericField(base, F_VECTORHACK, offset); return;
    case AF_MODEL: Scr_SetGenericField(base, F_MODEL, offset); return;
    case AF_ACTORGROUP:
        Scr_Error("actor group fields are not supported by the T4 actor runtime", SCRIPTINSTANCE_SERVER);
        return;
    }
    Scr_Error("invalid actor field type", SCRIPTINSTANCE_SERVER);
}

static void ActorFields_GetGenericField(uint8_t *base, actorFieldtype_t type, int offset)
{
    switch (type)
    {
    case AF_SHORT: Scr_AddInt(*reinterpret_cast<int16_t *>(base + offset)); return;
    case AF_BYTE: Scr_AddInt(base[offset]); return;
    case AF_PATHNODE: Scr_AddPathnode(*reinterpret_cast<pathnode_t **>(base + offset)); return;
    case AF_SENTIENTHANDLE:
    {
        const SentientHandle *handle = reinterpret_cast<const SentientHandle *>(base + offset);
        if (handle->isDefined())
            Scr_AddEntity(handle->sentient()->ent, SCRIPTINSTANCE_SERVER);
        else
            Scr_AddUndefined(SCRIPTINSTANCE_SERVER);
        return;
    }
    case AF_ACTOR:
    {
        actor_s *actor = *reinterpret_cast<actor_s **>(base + offset);
        if (actor)
            Scr_AddEntity(actor->ent, SCRIPTINSTANCE_SERVER);
        else
            Scr_AddUndefined(SCRIPTINSTANCE_SERVER);
        return;
    }
    case AF_SENTIENT:
    {
        sentient_s *sentient = *reinterpret_cast<sentient_s **>(base + offset);
        if (sentient)
            Scr_AddEntity(sentient->ent, SCRIPTINSTANCE_SERVER);
        else
            Scr_AddUndefined(SCRIPTINSTANCE_SERVER);
        return;
    }
    case AF_CLIENT:
    {
        gclient_s *client = *reinterpret_cast<gclient_s **>(base + offset);
        if (client)
            Scr_AddEntity(&level.gentities[client - level.clients], SCRIPTINSTANCE_SERVER);
        else
            Scr_AddUndefined(SCRIPTINSTANCE_SERVER);
        return;
    }
    case AF_INT: Scr_GetGenericField(base, F_INT, offset); return;
    case AF_FLOAT: Scr_GetGenericField(base, F_FLOAT, offset); return;
    case AF_STRING: Scr_GetGenericField(base, F_STRING, offset); return;
    case AF_VECTOR: Scr_GetGenericField(base, F_VECTOR, offset); return;
    case AF_ENTITY: Scr_GetGenericField(base, F_ENTITY, offset); return;
    case AF_ENTHANDLE: Scr_GetGenericField(base, F_ENTHANDLE, offset); return;
    case AF_VECTORHACK: Scr_GetGenericField(base, F_VECTORHACK, offset); return;
    case AF_MODEL: Scr_GetGenericField(base, F_MODEL, offset); return;
    case AF_ACTORGROUP:
        Scr_Error("actor group fields are not supported by the T4 actor runtime", SCRIPTINSTANCE_SERVER);
        return;
    }
    Scr_Error("invalid actor field type", SCRIPTINSTANCE_SERVER);
}

void __cdecl GScr_AddFieldsForActor()
{
    const actor_fields_s *f; // [esp+4h] [ebp-4h]

    for ( f = aifields; f->name; ++f )
    {
        if (ActorFieldIsIW4CampaignOnly(f->name) && !DB_IsIW4CampaignSession())
            continue;
        if (!DB_HasGameplayCapability(MAP_CAPABILITY_HUMAN_ACTORS)
            && (!strcmp(f->name, "useable") || !strcmp(f->name, "name")
                || !strcmp(f->name, "engagemindist")
                || !strcmp(f->name, "engageminfalloffdist")
                || !strcmp(f->name, "engagemaxdist")
                || !strcmp(f->name, "engagemaxfalloffdist")))
            continue;
        if ( ((f - aifields) & 0xC000) != 0
            && !Assert_MyHandler(
                        "C:\\projects_pc\\cod\\codsrc\\src\\game\\actor_fields.cpp",
                        1354,
                        0,
                        "%s",
                        "!((f - aifields) & ENTFIELD_MASK)") )
        {
            __debugbreak();
        }
        if ( f - aifields != (unsigned __int16)(f - aifields)
            && !Assert_MyHandler(
                        "C:\\projects_pc\\cod\\codsrc\\src\\game\\actor_fields.cpp",
                        1355,
                        0,
                        "%s",
                        "(f - aifields) == (unsigned short)( f - aifields )") )
        {
            __debugbreak();
        }
        Scr_AddClassField(0, (char *)f->name, (unsigned __int16)(f - aifields) | 0x8000, SCRIPTINSTANCE_SERVER);
    }

    // The parser canonicalizes script identifiers to lowercase. Keep aliases
    // in that same form so compiled camel-case MW2/CoD4 field references map
    // to the actor state recorded by the shared runtime.
    const struct ActorFieldAlias
    {
        const char *alias;
        const char *field;
    } aliases[] = {
        { "weapon", "aiweapon" },
        { "damagetaken", "damagetaken" },
        { "damagelocation", "damagelocation" },
        { "damageyaw", "damageyaw" },
        { "damageweapon", "damageweapon" },
        { "damagemod", "damagemod" },
        { "maxhealth", "maxhealth" },
        { "engagemindist", "engagemindist" },
        { "engageminfalloffdist", "engageminfalloffdist" },
        { "engagemaxdist", "engagemaxdist" },
        { "engagemaxfalloffdist", "engagemaxfalloffdist" },
        { "movemode", "movemode" },
        { "lookaheaddist", "lookaheaddist" },
        { "relativedir", "relativedir" },
        { "gunblockedbywall", "gunblockedbywall" },
        { "alertlevelint", "alertlevelint" }
    };
    for (const ActorFieldAlias &alias : aliases)
    {
        if ((ActorFieldIsIW4CampaignOnly(alias.field) || ActorFieldAliasIsIW4CampaignOnly(alias.alias))
            && !DB_IsIW4CampaignSession())
            continue;
        if (!DB_HasGameplayCapability(MAP_CAPABILITY_HUMAN_ACTORS)
            && !strncmp(alias.field, "engage", 6))
            continue;
        const actor_fields_s *field = FindFieldForName(aifields, alias.field);
        if (!field)
            continue;
        const unsigned __int16 offset = static_cast<unsigned __int16>(field - aifields) | 0x8000;
        Scr_AddClassField(0, const_cast<char *>(alias.alias), offset, SCRIPTINSTANCE_SERVER);
    }
}

void GScr_ReAddActorMaxHealthField()
{
    const actor_fields_s *field = FindFieldForName(aifields, "maxhealth");
    if (!field)
        return;

    const uint16_t offset = static_cast<uint16_t>(field - aifields) | 0x8000;
    Scr_AddClassField(0, const_cast<char *>("maxhealth"), offset, SCRIPTINSTANCE_SERVER);
}

void __cdecl Scr_SetActorField(actor_s *actor, unsigned int offset)
{
    const actor_fields_s *f; // [esp+0h] [ebp-4h]

    if ( !actor && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game\\actor_fields.cpp", 1370, 0, "%s", "actor") )
        __debugbreak();
    if ( offset >= ARRAY_COUNT(aifields) - 1
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\game\\actor_fields.cpp",
                    1371,
                    0,
                    "%s",
                    "(unsigned)offset < ARRAY_COUNT( aifields ) - 1") )
    {
        __debugbreak();
    }
    f = &aifields[offset];
    if ( f->setter )
        f->setter(actor, f);
    else
        ActorFields_SetGenericField((unsigned __int8 *)actor, f->type, f->ofs);
}

void __cdecl Scr_GetActorField(actor_s *actor, unsigned int offset)
{
    const actor_fields_s *f; // [esp+0h] [ebp-4h]

    if ( !actor && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\game\\actor_fields.cpp", 1394, 0, "%s", "actor") )
        __debugbreak();
    if ( offset >= ARRAY_COUNT(aifields) - 1
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\game\\actor_fields.cpp",
                    1395,
                    0,
                    "%s",
                    "(unsigned)offset < ARRAY_COUNT( aifields ) - 1") )
    {
        __debugbreak();
    }
    f = &aifields[offset];
    if ( f->getter )
        f->getter(actor, f);
    else
        ActorFields_GetGenericField((unsigned __int8 *)actor, f->type, f->ofs);
}

int __cdecl Scr_SetActorEntityFieldFallback(gentity_s *ent, unsigned int offset)
{
    if (!ent || offset >= ARRAY_COUNT(aifields) - 1)
        return 0;

    const char *name = aifields[offset].name;
    if (I_stricmp(name, "health") && I_stricmp(name, "maxhealth"))
        return 0;

    // Actor maxhealth is re-registered after the MP client field table so
    // campaign actors see their native actor value. Players still need the
    // MP client setter to keep session and playerstate health limits aligned.
    if (!I_stricmp(name, "maxhealth") && ent->client)
    {
        Scr_SetClientField(ent->client, 3);
        return 1;
    }

    const actor_fields_s *field = FindFieldForName(entfields, name);
    if (!field || field->setter)
        return 0;
    ActorFields_SetGenericField(reinterpret_cast<uint8_t *>(ent), field->type, field->ofs);
    return 1;
}

int __cdecl Scr_GetActorEntityFieldFallback(gentity_s *ent, unsigned int offset)
{
    if (!ent || offset >= ARRAY_COUNT(aifields) - 1)
        return 0;

    const char *name = aifields[offset].name;
    if (I_stricmp(name, "health") && I_stricmp(name, "maxhealth"))
        return 0;

    if (!I_stricmp(name, "maxhealth") && ent->client)
    {
        Scr_GetClientField(ent->client, 3);
        return 1;
    }

    const actor_fields_s *field = FindFieldForName(entfields, name);
    if (!field || field->setter)
        return 0;
    ActorFields_GetGenericField(reinterpret_cast<uint8_t *>(ent), field->type, field->ofs);
    return 1;
}

