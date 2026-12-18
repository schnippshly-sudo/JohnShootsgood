#ifndef KISAK_MP
#error This File is MultiPlayer Only
#endif

#include <universal/q_shared.h>
#include "g_public_mp.h"
#include <qcommon/mem_track.h>
#include <script/scr_vm.h>
#include <script/scr_stringlist.h>
#include "g_utils_mp.h"
#include <server/sv_world.h>
#include <server_mp/server_mp.h>
#include <xanim/dobj.h>
#include <database/db_t4_oat_adapter.h>
#include <game/bullet.h>
#include "iw3_campaign_coop.h"
#include "g_main_mp.h"
#if defined(KISAK_T4_ACTOR_RUNTIME)
#include "actor_runtime/game_mp/actor_mp.h"
#include <script/scr_stringlist.h>
#endif

#include <array>
#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdlib>
#include <cstring>


// unsigned char *bulletPriorityMap  827b4d2c     g_combat_mp.obj
// unsigned char *riflePriorityMap   827b4d8c     g_combat_mp.obj
// unsigned short **modNames         827b4da0     g_combat_mp.obj
// float *g_fHitLocDamageMult 82cc4e00     g_combat_mp.obj


uint16_t g_HitLocConstNames[19]; // idb
float g_fHitLocDamageMult[19]{ 0.0f }; // idb
const char *g_HitLocNames[19] =
{
  "none",
  "helmet",
  "head",
  "neck",
  "torso_upper",
  "torso_lower",
  "right_arm_upper",
  "left_arm_upper",
  "right_arm_lower",
  "left_arm_lower",
  "right_hand",
  "left_hand",
  "right_leg_upper",
  "left_leg_upper",
  "right_leg_lower",
  "left_leg_lower",
  "right_foot",
  "left_foot",
  "gun"
}; // idb

namespace
{
    // SP stores these beside gclient_s. The unified MP ABI cannot grow that
    // structure without changing its engine layout, so campaign-only values
    // live in a client-slot sidecar and are reset at ClientBegin.
    std::array<bool, MAX_CLIENTS> s_iw3CampaignInvulnerableEnabled{};
    std::array<bool, MAX_CLIENTS> s_iw3CampaignInvulnerableActivated{};
    std::array<int, MAX_CLIENTS> s_iw3CampaignInvulnerableExpireTime{};
#if defined(KISAK_UNIFIED_RUNTIME)
    // IW4's death shield is independent of HealthShield/otherFlags. Keep the
    // session-only switch beside the MP damage adapter state rather than
    // changing the retail gclient/playerstate layout.
    std::array<bool, MAX_CLIENTS> s_iw4CampaignDeathShieldEnabled{};

    void G_NotifyIW4CampaignDeathShield(
        gentity_s *targ,
        gentity_s *attacker,
        const float *dir,
        const float *point,
        int damage,
        int dflags,
        uint32_t mod,
        uint32_t weapon)
    {
        // Match the PC campaign damage/deathshield notification payload used
        // by the IW4 campaign adapter: damage, attacker, direction, point,
        // means, three empty model/part strings, flags, and weapon.
        if (weapon)
            Scr_AddString((char *)BG_GetWeaponDef(weapon)->szInternalName);
        else
            Scr_AddUndefined();
        Scr_AddInt(dflags);
        Scr_AddString((char *)"");
        Scr_AddString((char *)"");
        Scr_AddString((char *)"");
        if (mod < MOD_NUM)
            Scr_AddConstString(*modNames[mod]);
        else
            Scr_AddString((char *)"badMOD");
        Scr_AddVector(point ? const_cast<float *>(point) : (float *)vec3_origin);
        Scr_AddVector(dir ? const_cast<float *>(dir) : (float *)vec3_origin);
        Scr_AddEntity(attacker ? attacker : &g_entities[ENTITYNUM_WORLD]);
        Scr_AddInt(damage);

        const uint16_t notify = static_cast<uint16_t>(SL_GetString("deathshield", 0));
        Scr_Notify(targ, notify, 10u);
        SL_RemoveRefToString(notify);
    }
#endif
}

void __cdecl G_ResetIW3CampaignDamageState(int clientNum)
{
    if (clientNum < 0 || clientNum >= MAX_CLIENTS)
        return;
    s_iw3CampaignInvulnerableEnabled[clientNum] = true;
    s_iw3CampaignInvulnerableActivated[clientNum] = false;
    s_iw3CampaignInvulnerableExpireTime[clientNum] = 0;
}

void __cdecl G_SetIW3CampaignHealthShield(int clientNum, bool enabled)
{
    if (clientNum < 0 || clientNum >= MAX_CLIENTS)
        return;
    s_iw3CampaignInvulnerableEnabled[clientNum] = enabled;
    if (!enabled)
    {
        s_iw3CampaignInvulnerableActivated[clientNum] = false;
        s_iw3CampaignInvulnerableExpireTime[clientNum] = 0;
    }
}

#if defined(KISAK_UNIFIED_RUNTIME)
void __cdecl G_SetIW4CampaignDeathShield(int clientNum, bool enabled)
{
    if (clientNum < 0 || clientNum >= MAX_CLIENTS)
        return;
    s_iw4CampaignDeathShieldEnabled[clientNum] = enabled;
}
#endif

namespace
{
    struct T4BarrelRuntimeState
    {
        bool registered = false;
        bool burning = false;
        bool exploded = false;
        bool requiresPlayer = false;
        bool selfIsAttacker = false;
        bool hasDamageOwner = false;
        bool hasImpactSurfaceFlags = false;
        int useCount = 0;
        int damageOwnerEntNum = ENTITYNUM_NONE;
        int damageOwnerUseCount = 0;
        int nextFireFxTime = 0;
        int nextBurnDamageTime = 0;
        int fxEmissions = 0;
        float radius = 250.0f;
        uint32_t impactSurfaceFlags = 0;
    };

    std::array<T4BarrelRuntimeState, MAX_GENTITIES> s_t4Barrels{};
    T4OatExplodableBarrelAssets s_t4BarrelAssets;
    bool s_t4BarrelAssetsReady = false;
    unsigned s_t4BarrelCount = 0;
    int s_t4TestBarrel = -1;
    int s_t4TestDamageTime = 0;

    bool G_T4BarrelIsCurrent(const gentity_s *ent)
    {
        if (!ent || !ent->r.inuse || ent->s.number >= MAX_GENTITIES) return false;
        const T4BarrelRuntimeState &state = s_t4Barrels[ent->s.number];
        return state.registered && state.useCount == ent->useCount;
    }

    bool G_T4BarrelUpdateBounds(gentity_s *ent, const char *modelName)
    {
        float localMins[3], localMaxs[3], axis[3][3];
        if (!DB_T4OatGetXModelBounds(modelName, localMins, localMaxs)) return false;
        AnglesToAxis(ent->r.currentAngles, axis);
        float worldMins[3] = { FLT_MAX, FLT_MAX, FLT_MAX };
        float worldMaxs[3] = { -FLT_MAX, -FLT_MAX, -FLT_MAX };
        for (unsigned corner = 0; corner < 8; ++corner)
        {
            const float point[3] = {
                corner & 1 ? localMaxs[0] : localMins[0],
                corner & 2 ? localMaxs[1] : localMins[1],
                corner & 4 ? localMaxs[2] : localMins[2],
            };
            for (int i = 0; i < 3; ++i)
            {
                const float value = ent->r.currentOrigin[i]
                    + point[0] * axis[0][i] + point[1] * axis[1][i] + point[2] * axis[2][i];
                if (value < worldMins[i]) worldMins[i] = value;
                if (value > worldMaxs[i]) worldMaxs[i] = value;
            }
        }
        for (int i = 0; i < 3; ++i)
        {
            ent->r.mins[i] = worldMins[i] - ent->r.currentOrigin[i];
            ent->r.maxs[i] = worldMaxs[i] - ent->r.currentOrigin[i];
        }
        SV_LinkEntity(ent);
        return true;
    }

    void G_T4BarrelSendFx(unsigned role, const float *origin, int barrelEntityNum)
    {
        gentity_s *event = G_TempEntity(const_cast<float *>(origin), EV_PLAY_FX);
        if (!event) return;
        // 0xF1..0xF3 are reserved for the three source-derived WaW barrel FX.
        event->s.eventParm = static_cast<uint8_t>(0xF0u + role);
        event->s.otherEntityNum = barrelEntityNum;
        event->s.lerp.apos.trBase[0] = 0.0f;
        event->s.lerp.apos.trBase[1] = 0.0f;
        event->s.lerp.apos.trBase[2] = 0.0f;
    }

    gentity_s *G_T4BarrelDamageOwner(T4BarrelRuntimeState &state, gentity_s *barrel)
    {
        if (state.selfIsAttacker) return barrel;
        if (!state.hasDamageOwner || state.damageOwnerEntNum < 0 || state.damageOwnerEntNum >= MAX_GENTITIES)
            return &g_entities[ENTITYNUM_WORLD];
        gentity_s *owner = &g_entities[state.damageOwnerEntNum];
        return owner->r.inuse && owner->useCount == state.damageOwnerUseCount
            ? owner : &g_entities[ENTITYNUM_WORLD];
    }

    void G_T4BarrelExplode(gentity_s *barrel, T4BarrelRuntimeState &state)
    {
        if (state.exploded) return;
        state.exploded = true;
        state.burning = false;
        state.hasDamageOwner = true;
        gentity_s *attacker = G_T4BarrelDamageOwner(state, barrel);
        float fxOrigin[3] = { barrel->r.currentOrigin[0], barrel->r.currentOrigin[1], barrel->r.currentOrigin[2] + 4.0f };
        G_T4BarrelSendFx(3, fxOrigin, barrel->s.number);

        gentity_s *physicsEvent = G_TempEntity(fxOrigin, EV_PHYS_EXPLOSION_SPHERE);
        if (physicsEvent)
        {
            physicsEvent->s.lerp.u.explosion.innerRadius = 100.0f;
            physicsEvent->s.eventParm = 80;
            physicsEvent->s.lerp.u.explosion.magnitude = 1.0f;
        }

        float damageOrigin[3] = {
            barrel->r.currentOrigin[0], barrel->r.currentOrigin[1], barrel->r.currentOrigin[2] + 56.0f
        };
        G_RadiusDamage(damageOrigin, barrel, attacker, 250.0f, 1.0f, state.radius,
            -1.0f, nullptr, barrel, MOD_EXPLOSIVE, 0xFFFFFFFFu);

        barrel->takedamage = 0;
        if (!s_t4BarrelAssets.destroyedModelName.empty())
        {
            // The destroyed model belongs to the T4 provider, not CoD4's
            // model precache. Keep the authoritative entity alive and encode
            // its provider-side render state for CG_ScriptMover instead of
            // calling G_SetModel, which rejects non-IW3 model configstrings.
            barrel->s.eventParm = 0xF4u;
            G_T4BarrelUpdateBounds(barrel, s_t4BarrelAssets.destroyedModelName.c_str());
        }
        Com_Printf(CON_CHANNEL_SERVER, "T4 explosive barrel entity %u exploded: owner %u, radius %.1f, original damage 250..1.\n",
            barrel->s.number, attacker->s.number, state.radius);
    }
}

bool G_T4Barrels_IsBarrelEntity(const gentity_s *ent)
{
    return DB_IsT4WorldWithIW3Gameplay() && G_T4BarrelIsCurrent(ent);
}

bool G_T4Barrels_GetImpactSurfaceFlags(const gentity_s *ent, uint32_t *surfaceFlags)
{
    if (!surfaceFlags || !G_T4Barrels_IsBarrelEntity(ent)) return false;
    const T4BarrelRuntimeState &state = s_t4Barrels[ent->s.number];
    if (!state.hasImpactSurfaceFlags) return false;
    *surfaceFlags = state.impactSurfaceFlags;
    return true;
}

void G_T4Barrels_Reset()
{
    s_t4TestBarrel = -1;
    s_t4Barrels.fill({});
    s_t4BarrelAssets = {};
    std::string error;
    s_t4BarrelAssetsReady = DB_T4OatGetExplodableBarrelAssets(s_t4BarrelAssets, error);
    if (!s_t4BarrelAssetsReady && DB_IsT4WorldWithIW3Gameplay())
        Com_PrintWarning(CON_CHANNEL_SERVER, "T4 barrel compatibility data unavailable: %s.\n", error.c_str());
    s_t4BarrelCount = 0;
}

void G_T4Barrels_Register(gentity_s *ent, const char *radius, const char *requiresPlayer, const char *selfIsAttacker)
{
    if (!DB_IsT4WorldWithIW3Gameplay() || !ent || ent->s.number >= MAX_GENTITIES
        || ent->classname != scr_const.script_model || !ent->targetname
        || I_stricmp(SL_ConvertToString(ent->targetname), "explodable_barrel")) return;
    if (!s_t4BarrelAssetsReady)
    {
        std::string error;
        s_t4BarrelAssetsReady = DB_T4OatGetExplodableBarrelAssets(s_t4BarrelAssets, error);
        if (!s_t4BarrelAssetsReady)
            Com_PrintWarning(CON_CHANNEL_SERVER, "T4 explosive barrel support could not read original assets: %s.\n", error.c_str());
    }
    const char *modelName = ent->model ? SL_ConvertToString(G_ModelName(ent->model)) : "";
    float modelMins[3], modelMaxs[3];
    if (!modelName[0] || !DB_T4OatGetXModelBounds(modelName, modelMins, modelMaxs))
    {
        Com_PrintWarning(CON_CHANNEL_SERVER, "T4 explosive barrel entity %u has no original XModel bounds for '%s'; it will not be enabled for weapon damage.\n",
            ent->s.number, modelName);
        return;
    }
    T4BarrelRuntimeState &state = s_t4Barrels[ent->s.number];
    state = {};
    state.registered = true;
    state.useCount = ent->useCount;
    state.radius = radius && *radius ? static_cast<float>(std::atof(radius)) : 250.0f;
    if (!std::isfinite(state.radius) || state.radius <= 0.0f) state.radius = 250.0f;
    state.requiresPlayer = requiresPlayer && *requiresPlayer && std::atoi(requiresPlayer) != 0;
    state.selfIsAttacker = selfIsAttacker && *selfIsAttacker && std::atoi(selfIsAttacker) != 0;
    state.hasImpactSurfaceFlags = DB_T4OatGetXModelCollisionSurfaceFlags(modelName, &state.impactSurfaceFlags);
    ent->health = 250;
    ent->takedamage = 1;
    // T4 script models have no usable CoD4 DObj. Force server collision to
    // use the source T4 bounds rather than a missing IW3 DObj's radius, and
    // include SOLID so player movement and prediction collide with the prop.
    ent->r.svFlags &= ~4u;
    ent->r.contents |= CONTENTS_SOLID;
    ent->s.eventParm = 0;
    if (!G_T4BarrelUpdateBounds(ent, modelName))
    {
        state.registered = false;
        Com_PrintWarning(CON_CHANNEL_SERVER, "T4 explosive barrel entity %u could not link original model collision bounds.\n", ent->s.number);
        return;
    }
    ++s_t4BarrelCount;
    if (s_t4BarrelCount == 1)
        Com_Printf(CON_CHANNEL_SERVER, "T4 explosive barrel compatibility active: original health 250, ignition threshold 100, timed burn damage 10..19/sec, source-derived FX/sound/model assets.\n");
    Com_Printf(CON_CHANNEL_SERVER, "T4 barrel entity %u enabled: model '%s', radius %.1f, bounds [%.1f %.1f %.1f]..[%.1f %.1f %.1f].\n",
        ent->s.number, modelName, state.radius,
        ent->r.absmin[0], ent->r.absmin[1], ent->r.absmin[2], ent->r.absmax[0], ent->r.absmax[1], ent->r.absmax[2]);
    Com_Printf(CON_CHANNEL_SERVER, "T4 barrel entity %u collision linked: contents 0x%08X, packed solid 0x%06X, server flags 0x%08X.\n",
        ent->s.number, ent->r.contents, ent->s.solid, ent->r.svFlags);
    Com_Printf(CON_CHANNEL_SERVER, "T4 barrel entity %u impact surface flags: %s0x%08X.\n",
        ent->s.number, state.hasImpactSurfaceFlags ? "source T4 collision " : "default ", state.impactSurfaceFlags);
}

bool G_T4Barrels_ShouldIgnoreDamage(gentity_s *targ, gentity_s *attacker, int32_t mod)
{
    if (!G_T4BarrelIsCurrent(targ)) return false;
    T4BarrelRuntimeState &state = s_t4Barrels[targ->s.number];
    if (state.exploded || mod == MOD_MELEE || mod == MOD_IMPACT
        || (state.requiresPlayer && (!attacker || !attacker->client))) return true;
    return false;
}

void G_T4Barrels_OnDamage(gentity_s *targ, gentity_s *attacker, int32_t damage, int32_t mod)
{
    if (!G_T4BarrelIsCurrent(targ)) return;
    T4BarrelRuntimeState &state = s_t4Barrels[targ->s.number];
    Com_Printf(CON_CHANNEL_SERVER, "T4 barrel entity %u received damage %d (mod %d), health now %d.\n",
        targ->s.number, damage, mod, targ->health);
    if (!state.selfIsAttacker && attacker)
    {
        state.damageOwnerEntNum = attacker->s.number;
        state.damageOwnerUseCount = attacker->useCount;
        state.hasDamageOwner = true;
    }
    if (!state.burning && targ->health <= 100)
    {
        state.burning = true;
        state.nextFireFxTime = level.time;
        state.nextBurnDamageTime = level.time;
    }
}

void G_T4Barrels_RunFrame()
{
    if (!DB_IsT4WorldWithIW3Gameplay()) return;
    if (s_t4TestBarrel >= 0 && level.time >= s_t4TestDamageTime)
    {
        const int target = s_t4TestBarrel;
        s_t4TestBarrel = -1;
        gentity_s *player = &g_entities[0];
        gentity_s *barrel = &g_entities[target];
        if (player->r.inuse && player->client && player->health > 0 && G_T4BarrelIsCurrent(barrel))
        {
            float dir[3]; Vec3Sub(barrel->r.currentOrigin, player->r.currentOrigin, dir);
            Com_Printf(CON_CHANNEL_SERVER, "wawbarreltest: damaging original barrel %u after client position synchronized.\n", barrel->s.number);
            G_Damage(barrel, player, player, dir, barrel->r.currentOrigin, 160, 0,
                MOD_RIFLE_BULLET, G_GetWeaponIndexForEntity(player), HITLOC_NONE, 0, 0, 0);
        }
        else Com_PrintWarning(CON_CHANNEL_SERVER, "wawbarreltest: player or barrel became unavailable.\n");
    }
    for (unsigned i = 0; i < MAX_GENTITIES; ++i)
    {
        T4BarrelRuntimeState &state = s_t4Barrels[i];
        if (!state.registered) continue;
        gentity_s *barrel = &g_entities[i];
        if (!barrel->r.inuse || barrel->useCount != state.useCount)
        {
            state = {};
            continue;
        }
        if (state.exploded) continue;
        if (!state.burning && barrel->health <= 100)
        {
            state.burning = true;
            state.nextFireFxTime = level.time;
            state.nextBurnDamageTime = level.time;
        }
        if (!state.burning) continue;
        if (barrel->health <= 0)
        {
            G_T4BarrelExplode(barrel, state);
            continue;
        }
        if (state.nextFireFxTime <= level.time)
        {
            if (state.fxEmissions == 0)
            {
                G_T4BarrelSendFx(1, barrel->r.currentOrigin, barrel->s.number);
                state.fxEmissions = 1;
            }
            float fireOrigin[3] = { barrel->r.currentOrigin[0], barrel->r.currentOrigin[1], barrel->r.currentOrigin[2] + 44.0f };
            G_T4BarrelSendFx(2, fireOrigin, barrel->s.number);
            state.nextFireFxTime = level.time + 50;
        }
        if (state.nextBurnDamageTime <= level.time)
        {
            barrel->health -= G_irand(10, 19);
            state.nextBurnDamageTime = level.time + 1050;
            if (barrel->health <= 0)
                G_T4BarrelExplode(barrel, state);
        }
    }
}

void G_T4Barrels_DevTest()
{
    if (!com_developer || !com_developer->current.enabled || !DB_IsT4WorldWithIW3Gameplay())
    {
        Com_PrintWarning(CON_CHANNEL_SERVER, "wawbarreltest requires developer 1 and an active WaW map.\n");
        return;
    }
    gentity_s *player = &g_entities[0];
    if (!player->r.inuse || !player->client || player->health <= 0)
    {
        Com_PrintWarning(CON_CHANNEL_SERVER, "wawbarreltest requires a living local player.\n");
        return;
    }
    gentity_s *closest = nullptr;
    float closestDist = FLT_MAX;
    for (unsigned i = 0; i < MAX_GENTITIES; ++i)
    {
        gentity_s *candidate = &g_entities[i];
        if (!G_T4BarrelIsCurrent(candidate) || s_t4Barrels[i].burning || s_t4Barrels[i].exploded) continue;
        float delta[3];
        Vec3Sub(candidate->r.currentOrigin, player->r.currentOrigin, delta);
        const float distance = Vec3LengthSq(delta);
        if (distance < closestDist) { closest = candidate; closestDist = distance; }
    }
    if (!closest)
    {
        Com_PrintWarning(CON_CHANNEL_SERVER, "wawbarreltest: no intact original barrel is available.\n");
        return;
    }
    float towardPlayer[3] = { player->r.currentOrigin[0] - closest->r.currentOrigin[0],
        player->r.currentOrigin[1] - closest->r.currentOrigin[1], 0.0f };
    if (Vec3LengthSq(towardPlayer) < 1.0f) towardPlayer[0] = 1.0f;
    Vec3Normalize(towardPlayer);
    float testOrigin[3]{};
    bool foundPosition = false;
    const float baseAngle = std::atan2(towardPlayer[1], towardPlayer[0]);
    for (int sample = 0; sample < 16 && !foundPosition; ++sample)
    {
        const float theta = baseAngle + sample * 0.3926990817f;
        const float x = closest->r.currentOrigin[0] + std::cos(theta) * 150.0f;
        const float y = closest->r.currentOrigin[1] + std::sin(theta) * 150.0f;
        float start[3] = {x, y, closest->r.currentOrigin[2] + 100.0f};
        float end[3] = {x, y, closest->r.currentOrigin[2] - 120.0f};
        trace_t ground{};
        G_TraceCapsule(&ground, start, vec3_origin, vec3_origin, end, player->s.number, MASK_DEADSOLID);
        if (ground.startsolid || ground.fraction >= 1.0f) continue;
        float candidate[3] = { x, y, start[2] + (end[2] - start[2]) * ground.fraction + 2.0f };
        trace_t space{};
        G_TraceCapsule(&space, candidate, player->r.mins, player->r.maxs, candidate, player->s.number, MASK_DEADSOLID);
        if (space.startsolid || space.allsolid) continue;
        float eye[3] = {x, y, candidate[2] + 60.0f};
        float target[3] = {closest->r.currentOrigin[0], closest->r.currentOrigin[1], closest->r.currentOrigin[2] + 22.0f};
        trace_t sight{};
        G_TraceCapsule(&sight, eye, vec3_origin, vec3_origin, target, player->s.number, MASK_DEADSOLID);
        if (sight.startsolid || (sight.fraction < 0.99f && sight.hitId != closest->s.number)) continue;
        Vec3Copy(candidate, testOrigin); foundPosition = true;
    }
    if (!foundPosition)
    {
        Com_PrintWarning(CON_CHANNEL_SERVER, "wawbarreltest: could not find a clear, grounded camera position for barrel %u.\n", closest->s.number);
        return;
    }
    float direction[3] = { closest->r.currentOrigin[0] - testOrigin[0],
        closest->r.currentOrigin[1] - testOrigin[1], closest->r.currentOrigin[2] + 22.0f - (testOrigin[2] + 60.0f) };
    float angles[3];
    vectoangles(direction, angles);
    TeleportPlayer(player, testOrigin, angles);
    Com_Printf(CON_CHANNEL_SERVER, "wawbarreltest: player moved to %.1f %.1f %.1f, preparing original barrel %u at %.1f %.1f %.1f.\n",
        testOrigin[0], testOrigin[1], testOrigin[2], closest->s.number,
        closest->r.currentOrigin[0], closest->r.currentOrigin[1], closest->r.currentOrigin[2]);
    s_t4TestBarrel = closest->s.number;
    s_t4TestDamageTime = level.time + 2000;
}

namespace
{
    // WaW MOD_BURNED is 0x11 in the T4 actor/runtime enum. IW3's ordinary
    // means-of-death enum stops at 0x10, so keep the T4 value local rather
    // than changing the legacy shared enum/layout.
    constexpr int T4_MOD_BURNED = 0x11;
    constexpr int T4_FLAME_RAY_COUNT = 5;

    struct T4FlameBurnState
    {
        bool active = false;
        int attackerEntNum = ENTITYNUM_NONE;
        int attackerUseCount = 0;
        int weaponIndex = 0;
        int expiresAt = 0;
        int nextDamageAt = 0;
        int damage = 0;
        int damageInterval = 0;
        float direction[3]{};
        float point[3]{};
    };

    std::array<T4FlameBurnState, MAX_GENTITIES> s_t4FlameBurns{};

    void G_T4FlameTickBurn(unsigned victimNum, T4FlameBurnState &burn)
    {
        if (!burn.active) return;
        if (level.time >= burn.expiresAt)
        {
            burn = {};
            return;
        }
        gentity_s *victim = &g_entities[victimNum];
        if (!victim->r.inuse || (!victim->client && !victim->takedamage && !victim->actor))
        {
            burn = {};
            return;
        }
        if (level.time < burn.nextDamageAt) return;

        gentity_s *attacker = &g_entities[burn.attackerEntNum];
        if (!attacker->r.inuse || attacker->useCount != burn.attackerUseCount)
            attacker = &g_entities[ENTITYNUM_WORLD];
        G_Damage(victim, attacker, attacker, burn.direction, burn.point,
            burn.damage, 0, T4_MOD_BURNED, burn.weaponIndex, HITLOC_NONE, 0, 0, 0);
        burn.nextDamageAt = level.time + burn.damageInterval;
    }
}

void G_T4Flame_Reset()
{
    s_t4FlameBurns.fill({});
}

void G_T4Flame_RunFrame()
{
    static int lastFrameTime = -1;
    if (lastFrameTime >= 0 && level.time < lastFrameTime)
        G_T4Flame_Reset();
    lastFrameTime = level.time;
    if (!DB_IsT4CoopSession() && !DB_IsT4WorldWithIW3Gameplay())
    {
        s_t4FlameBurns.fill({});
        return;
    }
    for (unsigned i = 0; i < MAX_GENTITIES; ++i)
        G_T4FlameTickBurn(i, s_t4FlameBurns[i]);
}

void G_T4FlameWeaponFire(gentity_s *attacker, weaponParms *wp)
{
    if ((!DB_IsT4CoopSession() && !DB_IsT4WorldWithIW3Gameplay())
        || !attacker || !attacker->r.inuse || !wp
        || !wp->weapDef || wp->weapDef->weapType != WEAPTYPE_GAS)
        return;

    T4OatWeaponGameplayData source;
    if (!DB_T4OatGetWeaponGameplayData(wp->weapDef->szInternalName, source)
        || !source.flameTableThirdPerson.source)
    {
        Com_PrintError(CON_CHANNEL_SERVER,
            "T4 gas weapon '%s' has no retained third-person FlameTable; refusing bullet/projectile fallback.\n",
            wp->weapDef->szInternalName ? wp->weapDef->szInternalName : "<unnamed>");
        return;
    }

    const T4OatFlameTableData &table = source.flameTableThirdPerson;
    float streamLength = (std::max)(table.streamFuelLength, table.streamFlameLength);
    // These values are T4 FlameTable data. The 768-unit fallback only covers
    // malformed third-party T4 definitions with an authored zero-length
    // stream; the original pel1a asset is expected to supply both tables.
    if (!std::isfinite(streamLength) || streamLength <= 0.0f)
        streamLength = 768.0f;
    streamLength = (std::min)(streamLength, 4096.0f);

    const float authoredWidth = table.streamChunkMaxSize > 0.0f
        ? table.streamChunkMaxSize * (std::max)(0.1f, table.collisionVolumeScale) * 0.5f
        : 8.0f;
    const float radius = std::clamp(authoredWidth, 3.0f, 48.0f);
    const float mins[3] = { -radius, -radius, -radius };
    const float maxs[3] = { radius, radius, radius };
    const int interval = std::clamp(source.damageInterval > 0 ? source.damageInterval : 100, 1, 10000);
    const int duration = std::clamp(source.damageDuration > 0 ? source.damageDuration : interval,
        interval, 60000);
    const int weaponIndex = BG_GetWeaponIndex(wp->weapDef);
    const int damage = source.damage > 0 ? source.damage : wp->weapDef->damage;
    static unsigned int traceFireCount = 0;
    const bool traceThisFire = Dvar_GetInt("developer") != 0 && traceFireCount < 24;
    if (traceThisFire)
    {
        ++traceFireCount;
        Com_Printf(CON_CHANNEL_SERVER,
            "T4 flame trace: attacker=%u weapon=%s origin=[%.1f %.1f %.1f] forward=[%.3f %.3f %.3f] length=%.1f damage=%d playerDamage=%d assetIntervalMs=%d assetDurationMs=%d interval=%d duration=%d.\n",
            attacker->s.number, wp->weapDef->szInternalName ? wp->weapDef->szInternalName : "<unnamed>",
            wp->muzzleTrace[0], wp->muzzleTrace[1], wp->muzzleTrace[2],
            wp->forward[0], wp->forward[1], wp->forward[2], streamLength,
            damage, source.playerDamage, source.damageInterval, source.damageDuration, interval, duration);
    }
    unsigned int hitCount = 0;
    float rayOffsets[T4_FLAME_RAY_COUNT][2] = {
        { 0.0f, 0.0f }, { 1.0f, 0.0f }, { -1.0f, 0.0f }, { 0.0f, 1.0f }, { 0.0f, -1.0f }
    };

    for (int ray = 0; ray < T4_FLAME_RAY_COUNT; ++ray)
    {
        float start[3], end[3];
        for (int axis = 0; axis < 3; ++axis)
        {
            start[axis] = wp->muzzleTrace[axis]
                + wp->right[axis] * rayOffsets[ray][0] * radius * 0.65f
                + wp->up[axis] * rayOffsets[ray][1] * radius * 0.65f;
            end[axis] = start[axis] + wp->forward[axis] * streamLength;
        }

        trace_t trace{};
        G_TraceCapsule(&trace, start, mins, maxs, end, attacker->s.number, MASK_SHOT);
        const unsigned victimNum = trace.hitId;
        if (trace.fraction >= 1.0f || victimNum >= MAX_GENTITIES || victimNum == attacker->s.number
            || victimNum == ENTITYNUM_WORLD || victimNum == ENTITYNUM_NONE)
            continue;

        gentity_s *victim = &g_entities[victimNum];
        if (!victim->r.inuse || (!victim->client && !victim->takedamage && !victim->actor))
            continue;
        ++hitCount;

        T4FlameBurnState &burn = s_t4FlameBurns[victimNum];
        if (!burn.active || burn.attackerEntNum != attacker->s.number
            || burn.attackerUseCount != attacker->useCount || burn.weaponIndex != weaponIndex)
        {
            burn = {};
            burn.active = true;
            burn.attackerEntNum = attacker->s.number;
            burn.attackerUseCount = attacker->useCount;
            burn.weaponIndex = weaponIndex;
            burn.nextDamageAt = level.time;
        }
        burn.damage = victim->client && source.playerDamage > 0 ? source.playerDamage : damage;
        burn.damageInterval = interval;
        burn.expiresAt = level.time + duration;
        Vec3Copy(wp->forward, burn.direction);
        for (int axis = 0; axis < 3; ++axis)
            burn.point[axis] = start[axis] + (end[axis] - start[axis]) * trace.fraction;
        G_T4FlameTickBurn(victimNum, burn);
    }
    if (traceThisFire)
        Com_Printf(CON_CHANNEL_SERVER, "T4 flame trace: valid burn contacts=%u of %d capsule rays.\n",
            hitCount, T4_FLAME_RAY_COUNT);
}

void __cdecl TRACK_g_combat()
{
    track_static_alloc_internal(g_fHitLocDamageMult, 76, "g_fHitLocDamageMult", 9);
    track_static_alloc_internal(g_HitLocNames, 76, "g_HitLocNames", 9);
    track_static_alloc_internal(g_HitLocConstNames, 38, "g_HitLocConstNames", 9);
}

void __cdecl G_ParseHitLocDmgTable()
{
    uint16_t prev; // ax
    char *pszBuffer; // [esp+4h] [ebp-20F4h]
    cspField_t pFieldList[19]; // [esp+8h] [ebp-20F0h] BYREF
    char loadBuffer[8192]; // [esp+F0h] [ebp-2008h] BYREF
    int32_t i; // [esp+20F4h] [ebp-4h]

    for (i = 0; i < 19; ++i)
    {
        g_fHitLocDamageMult[i] = 1.0;
        pFieldList[i].szName = g_HitLocNames[i];
        pFieldList[i].iOffset = 4 * i;
        pFieldList[i].iFieldType = CSPFT_FLOAT;
        prev = Scr_AllocString((char *)g_HitLocNames[i], 1);
        g_HitLocConstNames[i] = prev;
    }
    g_fHitLocDamageMult[18] = 0.0;
    pszBuffer = Com_LoadInfoString((char*)"info/mp_lochit_dmgtable", "hitloc damage table", "LOCDMGTABLE", loadBuffer);
    if (!ParseConfigStringToStruct(
        (uint8_t *)g_fHitLocDamageMult,
        pFieldList,
        19,
        pszBuffer,
        0,
        0,
        BG_StringCopy))
        Com_Error(ERR_DROP, "Error parsing hitloc damage table %s", "info/mp_lochit_dmgtable");
}

void __cdecl LookAtKiller(gentity_s *self, gentity_s *inflictor, gentity_s *attacker)
{
    float dir[3]; // [esp+0h] [ebp-18h] BYREF

    if (attacker && attacker != self)
    {
        Vec3Sub(attacker->r.currentOrigin, self->r.currentOrigin, dir);
    LABEL_10:
        self->client->ps.stats[STAT_DEAD_YAW] = (int)vectoyaw(dir);
        vectoyaw(dir);
        return;
    }
    if (inflictor && inflictor != self)
    {
        Vec3Sub(inflictor->r.currentOrigin, self->r.currentOrigin, dir);
        goto LABEL_10;
    }
    if (!self->client)
        MyAssertHandler(".\\game_mp\\g_combat_mp.cpp", 178, 0, "%s", "self->client");
    self->client->ps.stats[STAT_DEAD_YAW] = (int)self->r.currentAngles[1];
}

int32_t __cdecl G_MeansOfDeathFromScriptParam(uint32_t scrParam)
{
    uint16_t modName; // [esp+0h] [ebp-8h]
    int32_t i; // [esp+4h] [ebp-4h]

    modName = Scr_GetConstString(scrParam);
    for (i = 0; i < MOD_NUM; ++i)
    {
        if (*modNames[i] == modName)
            return i;
    }
    Scr_ParamError(scrParam, va("Unknown means of death \"%s\"\n", SL_ConvertToString(modName)));
    return 0;
}

void __cdecl player_die(
    gentity_s *self,
    gentity_s *inflictor,
    gentity_s *attacker,
    int32_t damage,
    int32_t meansOfDeath,
    int32_t iWeapon,
    const float *vDir,
    hitLocation_t hitLoc,
    int32_t psTimeOffset)
{
    float *viewangles; // [esp+0h] [ebp-14h]
    gclient_s *client; // [esp+8h] [ebp-Ch]
    int32_t deathAnimDuration; // [esp+Ch] [ebp-8h]
    int32_t i; // [esp+10h] [ebp-4h]

    SV_CheckThread();
    if (!self->client)
        MyAssertHandler(".\\game_mp\\g_combat_mp.cpp", 312, 0, "%s", "self->client");
    const bool hasPlayerObject = Com_GetServerDObj(self->client->ps.clientNum) != nullptr;
    if ((hasPlayerObject || (G_T5NativeTDMActive() && !GScr_T5NativeTDMCallbacksLoaded()))
        && (self->client->ps.pm_type < PM_NOCLIP || self->client->ps.pm_type == PM_LASTSTAND)
        && (self->client->ps.otherFlags & 2) == 0)
    {
        if (bgs != &level_bgs)
            MyAssertHandler(".\\game_mp\\g_combat_mp.cpp", 328, 0, "%s\n\t(bgs) = %p", "(bgs == &level_bgs)", bgs);
        if (attacker->s.eType == ET_MG42 && attacker->r.ownerNum.isDefined())
            attacker = attacker->r.ownerNum.ent();
        DeathGrenadeDrop(self, meansOfDeath);
        // CoD4 campaign scripts use the SP death(attacker, meansOfDeath,
        // weapon) notification even though the host runtime is MP. Keep the
        // ordinary MP signature unchanged for public/non-campaign sessions.
        if (DB_IsT4CoopSession() || DB_IsIW3CampaignSession())
        {
            if (iWeapon)
                Scr_AddString((char *)BG_GetWeaponDef(iWeapon)->szInternalName);
            else
                Scr_AddUndefined();
            Scr_AddConstString(*modNames[meansOfDeath]);
            Scr_AddEntity(attacker);
            Scr_Notify(self, scr_const.death, 3u);
        }
        else
        {
            Scr_AddEntity(attacker);
            Scr_Notify(self, scr_const.death, 1u);
        }
        iassert((self->client->ps.pm_type == PM_NORMAL_LINKED || self->client->ps.pm_type == PM_NORMAL || self->client->ps.pm_type == PM_LASTSTAND));

        self->client->ps.pm_type = (self->client->ps.pm_type == PM_NORMAL_LINKED) ? PM_DEAD_LINKED : PM_DEAD;

        deathAnimDuration = hasPlayerObject ? BG_AnimScriptEvent(&self->client->ps, ANIM_ET_DEATH, 0, 1) : 0;
        self->client->ps.stats[STAT_HEALTH] = 0;
        Scr_PlayerKilled(
            self,
            inflictor,
            attacker,
            damage,
            meansOfDeath,
            iWeapon,
            vDir,
            hitLoc,
            psTimeOffset,
            deathAnimDuration);
        G_T5NativeRecordDeath(self, attacker);
        const int victimClientNum = static_cast<int>(self - g_entities);
        const int attackerClientNum = attacker->client ? static_cast<int>(attacker - g_entities) : -1;
        if ((victimClientNum >= 0 && victimClientNum < level.maxclients && svs.clients[victimClientNum].bIsTestClient)
            || (attackerClientNum >= 0 && attackerClientNum < level.maxclients && svs.clients[attackerClientNum].bIsTestClient))
        {
            Com_Printf(CON_CHANNEL_SERVER,
                "Bot lifecycle: death victim slot %d team %d deaths %d score %d; attacker slot %d team %d score %d meansOfDeath %d weapon %d.\n",
                victimClientNum, self->client->sess.cs.team, self->client->sess.deaths, self->client->sess.score,
                attackerClientNum, attacker->client ? attacker->client->sess.cs.team : 0,
                attacker->client ? attacker->client->sess.score : 0, meansOfDeath, iWeapon);
        }
        for (i = 0; i < level.maxclients; ++i)
        {
            client = &level.clients[i];
            if (client->sess.connected == CON_CONNECTED
                && client->sess.sessionState == SESS_STATE_SPECTATOR
                && client->spectatorClient == self->s.number)
            {
                Cmd_Score_f(&g_entities[i]);
            }
        }
        self->takedamage = 1;
        self->r.contents = CONTENTS_CORPSE;
        self->r.currentAngles[2] = 0.0;
        LookAtKiller(self, inflictor, attacker);
        viewangles = self->client->ps.viewangles;
        *viewangles = self->r.currentAngles[0];
        viewangles[1] = self->r.currentAngles[1];
        viewangles[2] = self->r.currentAngles[2];
        self->s.loopSound = 0;
        SV_UnlinkEntity(self);
        self->r.maxs[2] = 30.0;
        if (self->r.mins[2] > (double)self->r.maxs[2])
            MyAssertHandler(".\\game_mp\\g_combat_mp.cpp", 381, 0, "%s", "self->r.maxs[2] >= self->r.mins[2]");
        SV_LinkEntity(self);
        self->health = 0;
        self->handler = ENT_HANDLER_CLIENT_DEAD;
        if (bgs != &level_bgs)
            MyAssertHandler(".\\game_mp\\g_combat_mp.cpp", 389, 0, "%s\n\t(bgs) = %p", "(bgs == &level_bgs)", bgs);
    }
}

void __cdecl DeathGrenadeDrop(gentity_s *self, int32_t meansOfDeath)
{
    WeaponDef *weapDef; // [esp+14h] [ebp-20h]
    int32_t grenadeWeaponIndex; // [esp+18h] [ebp-1Ch]
    int32_t grenadeWeaponIndexa; // [esp+18h] [ebp-1Ch]
    float launchvel[3]; // [esp+1Ch] [ebp-18h] BYREF
    float launchspot[3]; // [esp+28h] [ebp-Ch] BYREF

    if (self->client->ps.grenadeTimeLeft)
    {
        if ((self->client->ps.weapFlags & 2) != 0)
            grenadeWeaponIndex = self->client->ps.offHandIndex;
        else
            grenadeWeaponIndex = self->client->ps.weapon;
        launchvel[0] = G_crandom();
        launchvel[1] = G_crandom();
        launchvel[2] = G_crandom();
        Vec3Scale(launchvel, 160.0, launchvel);
        launchspot[0] = self->r.currentOrigin[0];
        launchspot[1] = self->r.currentOrigin[1];
        launchspot[2] = self->r.currentOrigin[2];
        launchspot[2] = launchspot[2] + 40.0;
        G_FireGrenade(
            self,
            launchspot,
            launchvel,
            grenadeWeaponIndex,
            self->client->ps.weaponmodels[grenadeWeaponIndex],
            1,
            self->client->ps.grenadeTimeLeft);
    }
    if (meansOfDeath != MOD_SUICIDE && (self->client->ps.perks & 0x40) != 0)
    {
        grenadeWeaponIndexa = BG_FindWeaponIndexForName(perk_grenadeDeath->current.string);
        if (grenadeWeaponIndexa)
        {
            weapDef = BG_GetWeaponDef(grenadeWeaponIndexa);
            launchvel[0] = G_crandom();
            launchvel[1] = G_crandom();
            launchvel[2] = G_crandom();
            Vec3Scale(launchvel, 160.0, launchvel);
            launchspot[0] = self->r.currentOrigin[0];
            launchspot[1] = self->r.currentOrigin[1];
            launchspot[2] = self->r.currentOrigin[2] + 40.0;
            G_FireGrenade(
                self,
                launchspot,
                launchvel,
                grenadeWeaponIndexa,
                self->client->ps.weaponmodels[grenadeWeaponIndexa],
                1,
                weapDef->fuseTime);
            BG_SetConditionValue(self->client->ps.clientNum, ANIM_COND_PERK, ANIM_PERK_GRENADEDEATH);
        }
        else
        {
            Com_PrintWarning(CON_CHANNEL_CLIENT, "Unknown perk_grenadeDeath grenade: %s\n", perk_grenadeDeath->current.string);
        }
    }
}

double __cdecl G_GetWeaponHitLocationMultiplier(hitLocation_t hitLoc, uint32_t weapon)
{
    WeaponDef *weapDef; // [esp+0h] [ebp-4h]

    if ((uint32_t)hitLoc > HITLOC_GUN)
        MyAssertHandler(".\\game_mp\\g_combat_mp.cpp", 396, 0, "%s", "(hitLoc >= HITLOC_NONE) && (hitLoc < HITLOC_NUM)");
    if (!weapon)
        return g_fHitLocDamageMult[hitLoc];
    weapDef = BG_GetWeaponDef(weapon);
    if (!weapDef || weapDef->weapType != WEAPTYPE_BULLET || weapDef->weapClass == WEAPCLASS_TURRET)
        return g_fHitLocDamageMult[hitLoc];
    else
        return weapDef->locationDamageMultipliers[hitLoc];
}

void __cdecl G_DamageClient(
    gentity_s *targ,
    gentity_s *inflictor,
    gentity_s *attacker,
    const float *dir,
    const float *point,
    int32_t damage,
    int32_t dflags,
    uint32_t mod,
    uint32_t weapon,
    hitLocation_t hitLoc,
    int32_t timeOffset,
    uint32_t modelIndex)
{
    uint32_t NumWeapons; // eax

    if (targ->takedamage
        && damage > 0
        && (!(DB_IsT4CoopSession() || Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname")))
            || !(targ->client->ps.otherFlags & 1u))
        && !targ->client->noclip
        && !targ->client->ufo
        && targ->client->sess.connected == CON_CONNECTED
        && targ->client->ps.pm_type != PM_DEAD)
    {
        if (weapon == -1)
        {
            if (inflictor)
            {
                weapon = G_GetWeaponIndexForEntity(inflictor);
            }
            else if (attacker)
            {
                weapon = G_GetWeaponIndexForEntity(attacker);
            }
            else
            {
                weapon = 0;
            }
        }
        if (weapon >= BG_GetNumWeapons())
        {
            NumWeapons = BG_GetNumWeapons();
            MyAssertHandler(
                ".\\game_mp\\g_combat_mp.cpp",
                486,
                0,
                "weapon doesn't index BG_GetNumWeapons()\n\t%i not in [0, %i)",
                weapon,
                NumWeapons);
        }
        if ((uint32_t)hitLoc > HITLOC_GUN)
            MyAssertHandler(".\\game_mp\\g_combat_mp.cpp", 489, 0, "%s", "(hitLoc >= HITLOC_NONE) && (hitLoc < HITLOC_NUM)");

        // CoD4 campaign co-op is hosted by the MP game module, but its
        // player-damage semantics are the native SP semantics: weapon damage
        // (including bullet falloff/radius calculation) arrives here once,
        // difficulty scaling is applied once, and the engine owns health,
        // feedback, notifications and pain. The ordinary MP path below is
        // intentionally left intact for MP and WaW co-op.
        if (Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname")))
        {
            gentity_s *damageAttacker = attacker ? attacker : &g_entities[ENTITYNUM_WORLD];
            gentity_s *damageInflictor = inflictor ? inflictor : &g_entities[ENTITYNUM_WORLD];
            const int rawDamage = damage;

            if (targ->scr_vehicle && G_IsVehicleImmune(targ, mod, dflags, weapon))
                return;
            if (G_IsPlayerDrivingVehicle(targ)
                || targ->client->sess.sessionState != SESS_STATE_PLAYING
                || (targ->client->ps.otherFlags & 1u))
                return;

            // Retail SP's ignoreRandomBulletDamage guard is deliberately
            // narrow: intended targets and either participant's scripted
            // animation state are allowed through.
            if (targ->sentient && targ->sentient->ignoreRandomBulletDamage && damageAttacker->actor)
            {
                const bool intendedTarget = damageAttacker->sentient
                    && damageAttacker->sentient->targetEnt.isDefined()
                    && damageAttacker->sentient->targetEnt.ent() == targ;
                const bool targetScripted = targ->actor
                    && targ->actor->eState[targ->actor->stateLevel] == AIS_SCRIPTEDANIM;
                const bool attackerScripted = damageAttacker->actor->eState[damageAttacker->actor->stateLevel]
                    == AIS_SCRIPTEDANIM;
                if (!intendedTarget && !targetScripted && !attackerScripted)
                    return;
            }

            // The campaign participants share the Allies team. SP had no
            // player-vs-player co-op path; keep friendly fire disabled for
            // this new cooperative route without changing competitive MP.
            if (damageAttacker != targ && damageAttacker->client
                && damageAttacker->client->sess.cs.team == targ->client->sess.cs.team
                && targ->client->sess.cs.team != TEAM_FREE)
                return;

            if (mod != MOD_FALLING)
            {
                const char *scaleName = (dflags & DAMAGE_RADIUS)
                    ? "player_radiusDamageMultiplier"
                    : (mod == MOD_MELEE ? "player_meleeDamageMultiplier" : "player_damageMultiplier");
                const dvar_s *scaleDvar = Dvar_FindVar(scaleName);
                const float scale = scaleDvar ? scaleDvar->current.value : 1.0f;
                damage = static_cast<int>(scale * static_cast<float>(damage));
            }
            if (damage <= 0)
                damage = 1;

            // Match the SP knockback calculation (5% of damage, stance
            // scaling, 60-unit cap) before recording the damage direction.
            float knockbackDir[3]{};
            float knockbackScale = 0.05f;
            int knockback = damage;
            int knockbackFlags = dflags;
            if (dir)
                Vec3NormalizeTo(dir, knockbackDir);
            else
                knockbackFlags |= DAMAGE_NO_KNOCKBACK;
            if ((targ->client->ps.pm_flags & PMF_PRONE) != 0)
                knockbackScale = 0.01f;
            else if ((targ->client->ps.pm_flags & PMF_DUCKED) != 0)
                knockbackScale = 0.025f;
            knockback = static_cast<int>(knockbackScale * static_cast<float>(knockback));
            if (knockback > 60)
                knockback = 60;
            if ((targ->flags & FL_NO_KNOCKBACK) != 0)
                knockback = 0;
            if ((knockbackFlags & DAMAGE_NO_KNOCKBACK) == 0 && knockback
                && (targ->client->ps.eFlags & 0x300) == 0)
            {
                const float impulse = g_knockback->current.value * static_cast<float>(knockback) * 0.004f;
                for (int axis = 0; axis < 3; ++axis)
                    targ->client->ps.velocity[axis] += knockbackDir[axis] * impulse;
                if (targ == damageAttacker
                    && (mod == MOD_PROJECTILE || mod == MOD_PROJECTILE_SPLASH
                        || mod == MOD_GRENADE || mod == MOD_GRENADE_SPLASH))
                    targ->client->ps.velocity[2] *= 0.25f;
                if (!targ->client->ps.pm_time)
                {
                    targ->client->ps.pm_time = std::clamp(2 * knockback, 50, 200);
                    targ->client->ps.pm_flags |= PMF_TIME_KNOCKBACK;
                }
            }

            if ((targ->flags & FL_GODMODE) != 0)
                return;
            if ((targ->flags & FL_DEMI_GODMODE) != 0 && targ->health - damage <= 0)
                damage = targ->health - 1;
            if (damage <= 0)
                return;

            const int previousHealth = targ->health;
            targ->client->damage_blood += damage;
            if (dir)
            {
                Vec3Copy(knockbackDir, targ->client->damage_from);
                targ->client->damage_fromWorld = 0;
            }
            else
            {
                Vec3Copy(targ->r.currentOrigin, targ->client->damage_from);
                targ->client->damage_fromWorld = 1;
            }
            targ->health -= damage;

            // Native SP death-invulnerability is still honored before the
            // cooperative down state. These campaign dvars are registered
            // alongside the original difficulty controls.
            const int clientNum = static_cast<int>(targ - g_entities);
            if (clientNum >= 0 && clientNum < MAX_CLIENTS
                && s_iw3CampaignInvulnerableEnabled[clientNum] && targ->health <= 0)
            {
                if (previousHealth == targ->client->ps.stats[STAT_MAX_HEALTH])
                    s_iw3CampaignInvulnerableActivated[clientNum] = false;
                bool eligible = mod == MOD_PISTOL_BULLET || mod == MOD_RIFLE_BULLET || mod == MOD_HEAD_SHOT;
                const dvar_s *projectileDvar = Dvar_FindVar("player_deathInvulnerableToProjectile");
                const dvar_s *meleeDvar = Dvar_FindVar("player_deathInvulnerableToMelee");
                eligible |= projectileDvar && projectileDvar->current.enabled
                    && (mod == MOD_PROJECTILE || mod == MOD_PROJECTILE_SPLASH);
                eligible |= meleeDvar && meleeDvar->current.enabled && mod == MOD_MELEE;
                if (eligible)
                {
                    if (!s_iw3CampaignInvulnerableActivated[clientNum])
                    {
                        s_iw3CampaignInvulnerableActivated[clientNum] = true;
                        const dvar_s *timeDvar = Dvar_FindVar("player_deathInvulnerableTime");
                        const int duration = timeDvar ? timeDvar->current.integer : 1000;
                        s_iw3CampaignInvulnerableExpireTime[clientNum] = level.time + duration;
                    }
                    if (s_iw3CampaignInvulnerableActivated[clientNum]
                        && level.time < s_iw3CampaignInvulnerableExpireTime[clientNum])
                        targ->health = 1;
                }
            }

            DamageNotify(scr_const.damage, targ, damageAttacker,
                dir ? knockbackDir : nullptr, const_cast<float *>(point),
                damage, mod, dflags, 0, 0);

            if (targ->health <= 0 && !targ->client->lastStand)
            {
                // Cooperative campaign players remain real clients and use
                // the MP PM_LASTSTAND movement/animation state. Unlike the
                // retail MP perk callback, this route never bleeds out or
                // discards the rest of the loadout.
                targ->health = 1;
                targ->client->lastStand = 1;
                targ->client->lastStandTime = 0x7fffffff;
                Scr_PlayerLastStand(targ, damageInflictor, damageAttacker,
                    damage, mod, weapon, knockbackDir, hitLoc, timeOffset);
            }
            else if (targ->health <= 0)
            {
                // Keep an already downed participant at one health until the
                // cooperative all-down mission-failure policy runs.
                targ->health = 1;
            }
            else if (!targ->client->lastStand)
            {
                void(__cdecl *pain)(gentity_s *, gentity_s *, int, const float *, const int,
                    const float *, const hitLocation_t, const int) = entityHandlers[targ->handler].pain;
                if (pain)
                    pain(targ, damageAttacker, damage, point, mod, knockbackDir, hitLoc, weapon);
            }
            targ->client->ps.stats[STAT_HEALTH] = targ->health;

            if (g_debugDamage->current.enabled)
            {
                const dvar_s *scaleDvar = Dvar_FindVar((dflags & DAMAGE_RADIUS)
                    ? "player_radiusDamageMultiplier"
                    : (mod == MOD_MELEE ? "player_meleeDamageMultiplier" : "player_damageMultiplier"));
                Com_Printf(CON_CHANNEL_SERVER,
                    "IW3 campaign player damage: target=%d weapon=%u mod=%d raw=%d scale=%.4f applied=%d health=%d->%d lastStand=%d\n",
                    targ->s.number, weapon, mod, rawDamage,
                    (mod == MOD_FALLING || !scaleDvar) ? 1.0f : scaleDvar->current.value,
                    damage, previousHealth, targ->health, targ->client->lastStand);
                const WeaponDef *resolvedWeapon = weapon ? BG_GetWeaponDef(weapon) : nullptr;
                if (resolvedWeapon)
                {
                    Com_Printf(CON_CHANNEL_SERVER,
                        "IW3 campaign resolved weapon: name=%s damage=%d minDamage=%d range=%.1f..%.1f playerDamage=%d minPlayerDamage=%d melee=%d explosion=%d/%d radius=%d/%d hitLoc=%d multiplier=%.4f\n",
                        resolvedWeapon->szInternalName, resolvedWeapon->damage, resolvedWeapon->minDamage,
                        resolvedWeapon->fMaxDamageRange, resolvedWeapon->fMinDamageRange,
                        resolvedWeapon->playerDamage, resolvedWeapon->minPlayerDamage,
                        resolvedWeapon->iMeleeDamage, resolvedWeapon->iExplosionInnerDamage,
                        resolvedWeapon->iExplosionOuterDamage, resolvedWeapon->iExplosionRadius,
                        resolvedWeapon->iExplosionRadiusMin, static_cast<int>(hitLoc),
                        resolvedWeapon->locationDamageMultipliers[hitLoc]);
                }
            }
            return;
        }
        if (mod != MOD_MELEE)
            damage = (int)(G_GetWeaponHitLocationMultiplier(hitLoc, weapon) * (double)damage);
        if (damage <= 0)
            damage = 1;
#if defined(KISAK_UNIFIED_RUNTIME)
        if (DB_IsIW4CampaignSession() && targ->health > 0)
        {
            const int clientNum = static_cast<int>(targ - g_entities);
            if (clientNum >= 0 && clientNum < MAX_CLIENTS
                && s_iw4CampaignDeathShieldEnabled[clientNum]
                && damage >= targ->health)
            {
                // The retail deathshield event precedes the ordinary damage
                // callback. Cap its damage argument at health-1 so that the
                // callback cannot enter the normal lethal/death path.
                G_NotifyIW4CampaignDeathShield(
                    targ, attacker, dir, point, damage, dflags, mod, weapon);
                damage = targ->health - 1;
            }
        }
#endif
        if (G_T5NativeTDMActive() && !GScr_T5NativeTDMCallbacksLoaded())
        {
            // The fallback owns damage until the retail gametype callbacks can
            // run. The shared MP path normally delegates health to that script.
            gentity_s *damageAttacker = attacker ? attacker : &g_entities[ENTITYNUM_WORLD];
            gentity_s *damageInflictor = inflictor ? inflictor : &g_entities[ENTITYNUM_WORLD];
            if (targ->client->sess.sessionState != SESS_STATE_PLAYING
                || (damageAttacker != targ && damageAttacker->client
                    && damageAttacker->client->sess.cs.team == targ->client->sess.cs.team)
                || (targ->flags & FL_GODMODE))
                return;
            if ((targ->flags & FL_DEMI_GODMODE) && damage >= targ->health)
                damage = targ->health - 1;
            if (damage <= 0)
                return;
            targ->client->damage_blood += damage;
            if (dir)
            {
                Vec3NormalizeTo(dir, targ->client->damage_from);
                targ->client->damage_fromWorld = 0;
            }
            else
            {
                Vec3Copy(targ->r.currentOrigin, targ->client->damage_from);
                targ->client->damage_fromWorld = 1;
            }
            const int previousHealth = targ->health;
            targ->health -= damage;
            if (Dvar_GetBool("jsg_t5_combat_debug"))
                Com_Printf(CON_CHANNEL_SERVER,
                    "T5 damage: attacker=%d victim=%d weapon=%u health=%d->%d damage=%d time=%d.\n",
                    damageAttacker->s.number, targ->s.number, weapon, previousHealth,
                    (std::max)(0, targ->health), damage, level.time);
            DamageNotify(scr_const.damage, targ, damageAttacker, const_cast<float *>(dir),
                const_cast<float *>(point), damage, mod, dflags, modelIndex, 0);
            if (targ->health <= 0)
                player_die(targ, damageInflictor, damageAttacker, damage, mod, weapon, dir, hitLoc, timeOffset);
            else
            {
                auto pain = entityHandlers[targ->handler].pain;
                if (pain)
                    pain(targ, damageAttacker, damage, point, mod, dir, hitLoc, weapon);
            }
            targ->client->ps.stats[STAT_HEALTH] = (std::max)(0, targ->health);
            return;
        }
        Scr_PlayerDamage(targ, inflictor, attacker, damage, dflags, mod, weapon, point, dir, hitLoc, timeOffset, modelIndex);
    }
}

uint32_t __cdecl G_GetWeaponIndexForEntity(const gentity_s *ent)
{
    gclient_s *client; // [esp+8h] [ebp-4h]

    if (!ent)
        MyAssertHandler(".\\game_mp\\g_combat_mp.cpp", 415, 0, "%s", "ent");
    client = ent->client;
    if (!client)
        return ent->s.weapon;
    if ((client->ps.eFlags & 0x300) == 0 && (client->ps.pm_flags & PMF_VEHICLE_ATTACHED) == 0)
        return BG_GetViewmodelWeaponIndex(&client->ps);

    iassert(client->ps.viewlocked);
    iassert(client->ps.viewlocked_entNum != ENTITYNUM_NONE);

    return g_entities[client->ps.viewlocked_entNum].s.weapon;
}

void __cdecl G_Damage(
    gentity_s *targ,
    gentity_s *inflictor,
    gentity_s *attacker,
    float *dir,
    float *point,
    int32_t damage,
    int32_t dFlags,
    int32_t mod,
    uint32_t weapon,
    hitLocation_t hitLoc,
    uint32_t modelIndex,
    uint32_t partName,
    int32_t timeOffset)
{
    float localdir[3]{};
    void(__cdecl * die)(gentity_s *, gentity_s *, gentity_s *, int, int, const int, const float *, const hitLocation_t, int); // [esp+Ch] [ebp-8h]
    void(__cdecl * pain)(gentity_s *, gentity_s *, int, const float *, const int, const float *, const hitLocation_t, const int); // [esp+10h] [ebp-4h]

    if ((dFlags & DAMAGE_RADIUS) != 0 && (targ->flags & FL_NO_RADIUS_DAMAGE) != 0)
        return;

    if (targ->client)
    {
        if (Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname"))
            && SV_IsCampaignPlayerInvincible(targ->s.number))
            return;
        G_DamageClient(targ, inflictor, attacker, dir, point, damage, dFlags, mod, weapon, hitLoc, timeOffset, modelIndex);
    }
    else if (targ->takedamage)
    {
        if (G_T4Barrels_ShouldIgnoreDamage(targ, attacker, mod))
            return;
        if (!inflictor)
            inflictor = &g_entities[ENTITYNUM_WORLD];
        if (!attacker)
            attacker = &g_entities[ENTITYNUM_WORLD];
        if (weapon == -1)
            weapon = G_GetWeaponIndexForEntity(inflictor);

        bcassert(weapon, BG_GetNumWeapons());
#if defined(KISAK_T4_ACTOR_RUNTIME)
        // Nacht's retail co-op scripts observe damage directly as entity
        // notifications. Apply actor damage scaling at that engine boundary.
        actor_s *actor = targ->actor;
        if (actor)
        {
            if (!actor->Physics.bIsAlive || damage <= 0)
                return;
            if (mod != MOD_MELEE)
            {
                const double multiplier = G_GetWeaponHitLocationMultiplier(hitLoc, weapon);
                if (multiplier == 0.0)
                    return;
                damage = static_cast<int>(damage * multiplier);
            }
        }
#endif
        if (!targ->scr_vehicle || !G_VehImmuneToDamage(targ, mod, dFlags, weapon))
        {
            iassert(targ->r.inuse);
            iassert(attacker->r.inuse);

            if (dir)
                Vec3NormalizeTo(dir, localdir);

            if ((targ->flags & 1) == 0)
            {
                if (damage < 1)
                    damage = 1;
                if ((targ->flags & 2) != 0 && targ->health - damage <= 0)
                    damage = targ->health - 1;
#if defined(KISAK_T4_ACTOR_RUNTIME)
                // A scripted actor that has not enabled allowdeath holds at
                // one health until it leaves that state, as in the SP runtime.
                if (actor && damage >= targ->health && !actor->allowDeath && Actor_InScriptedState(actor))
                {
                    actor->delayedDeath = true;
                    damage = targ->health - 1;
                    const auto damageNotDone = static_cast<uint16_t>(SL_GetString("damage_notdone", 0));
                    DamageNotify(damageNotDone, targ, attacker, dir, point, damage, mod, dFlags, modelIndex, partName);
                    SL_RemoveRefToString(damageNotDone);
                    if (!damage)
                        return;
                }
#endif
                if (g_debugDamage->current.enabled)
                    Com_Printf(CON_CHANNEL_SERVER, "target:%i health:%i damage:%i\n", targ->s.number, targ->health, damage);
                const dvar_s *campaignBotDebug = Dvar_FindVar("iw3_campaign_bot_warfare_debug");
                const int attackerNum = attacker->s.number;
                if (actor && attacker->client && attackerNum >= 0 && attackerNum < MAX_CLIENTS
                    && svs.clients[attackerNum].bIsTestClient
                    && svs.clients[attackerNum].header.netchan.remoteAddress.type == NA_BOT
                    && DB_IsIW3CampaignSession() && campaignBotDebug
                    && campaignBotDebug->type == DVAR_TYPE_BOOL && campaignBotDebug->current.enabled)
                {
                    Com_Printf(CON_CHANNEL_SERVER,
                        "IW3 campaign bot damage: attacker=%d target=%d team=%d damage=%d healthBefore=%d healthAfter=%d weapon=%u mod=%d lethal=%d\n",
                        attackerNum, targ->s.number, targ->sentient ? targ->sentient->eTeam : TEAM_FREE,
                        damage, targ->health, targ->health - damage, weapon, mod, targ->health - damage <= 0);
                }
                targ->health -= damage;
                G_T4Barrels_OnDamage(targ, attacker, damage, mod);
                DamageNotify(scr_const.damage, targ, attacker, dir, point, damage, mod, dFlags, modelIndex, partName);
                if (targ->health > 0)
                {
                    pain = entityHandlers[targ->handler].pain;
                    if (pain)
                        pain(targ, attacker, damage, point, mod, localdir, hitLoc, weapon);
                }
                else
                {
                    if (targ->health < -999)
                        targ->health = -999;
                    // WaW co-op and CoD4 campaign scripts receive
                    // death(attacker, meansOfDeath, weapon-or-undefined).
                    // Ordinary IW3 MP scripts receive only the attacker.
                    // Values are pushed in reverse script order.
                    const bool campaignDeathNotification =
                        DB_IsT4CoopSession() || DB_IsIW3CampaignSession();
                    if (campaignDeathNotification)
                    {
                        if (weapon)
                            Scr_AddString((char *)BG_GetWeaponDef(weapon)->szInternalName);
                        else
                            Scr_AddUndefined();
                        Scr_AddConstString(*modNames[mod]);
                    }
                    Scr_AddEntity(attacker);
                    Scr_Notify(targ, scr_const.death, campaignDeathNotification ? 3u : 1u);
                    die = entityHandlers[targ->handler].die;
                    if (die)
                        die(targ, inflictor, attacker, damage, mod, weapon, localdir, hitLoc, timeOffset);
                }
            }
        }
    }
}

void __cdecl DamageNotify(
    uint16_t notify,
    gentity_s *targ,
    gentity_s *attacker,
    float *dir,
    float *point,
    int32_t damage,
    int32_t mod,
    int32_t dFlags,
    uint32_t modelIndex,
    uint32_t partName)
{
    uint32_t modelName; // [esp+0h] [ebp-4h]

    // WaW's damage notification has eight arguments; IW3 adds damage flags
    // as a ninth argument. The shared first eight retain their existing order.
    if (!DB_IsT4CoopSession())
        Scr_AddInt(dFlags);
    if (partName)
        Scr_AddConstString(partName);
    else
        Scr_AddString((char *)"");
    if (modelIndex && (DB_IsT4CoopSession() || DB_IsIW3CampaignSession()))
    {
        // modelIndex 0 denotes the base model; later indices refer to the
        // entity's attachment arrays. Use typed access rather than the IW3
        // decompiler's 32-bit pointer arithmetic in the branch below.
        if (modelIndex > ARRAY_COUNT(targ->attachModelNames)
            || !targ->attachModelNames[modelIndex - 1]
            || !targ->attachTagNames[modelIndex - 1])
        {
            Scr_Error("damage model index does not identify an attached model");
            return;
        }
        modelName = SV_GetConfigstringConst(targ->attachModelNames[modelIndex - 1] + CS_MODELS);
        if (!modelName)
        {
            Scr_Error("damage model has no model configstring");
            return;
        }
        Scr_AddConstString(targ->attachTagNames[modelIndex - 1]);
        Scr_AddConstString(modelName);
    }
    else if (modelIndex)
    {
        if (!targ->attachModelNames[modelIndex + 18])
            MyAssertHandler(".\\game_mp\\g_combat_mp.cpp", 515, 0, "%s", "targ->attachTagNames[modelIndex - 1]");
        modelName = SV_GetConfigstringConst(*((uint16_t *)&targ->tagChildren + modelIndex + 1) + CS_MODELS);
        if (!modelName)
            MyAssertHandler(".\\game_mp\\g_combat_mp.cpp", 518, 1, "%s", "modelName");
        Scr_AddConstString(targ->attachModelNames[modelIndex + 18]);
        Scr_AddConstString(modelName);
    }
    else
    {
        Scr_AddString((char *)"");
        Scr_AddString((char *)"");
    }
    Scr_AddConstString(*modNames[mod]);
    if (point)
        Scr_AddVector(point);
    else
        Scr_AddVector((float *)vec3_origin);
    if (dir)
        Scr_AddVector(dir);
    else
        Scr_AddVector((float *)vec3_origin);
    Scr_AddEntity(attacker);
    Scr_AddInt(damage);
    Scr_Notify(targ, notify, DB_IsT4CoopSession() ? 8u : 9u);
}

#if defined(KISAK_T4_ACTOR_RUNTIME)
int __cdecl G_CanRadiusDamageFromPos(
    gentity_s *targ,
    const float *targetPos,
    gentity_s *inflictor,
    const float *centerPos,
    float radius,
    float coneAngleCos,
    const float *coneDirection,
    float maxHeight,
    bool useEyeOffset,
    int contentMask)
{
    float halfWidth; // fp27
    int inflictorNum; // r21
    sentient_s *sentient; // r3
    float heightScale; // fp0
    float halfHeight; // fp13
    char inCone; // r11
    const DObj_s *obj; // r3
    float absMaxs[3];
    float absMins[3];
    const float *color; // r29
    float dest[5][3];
    float eyeOrigin[3]; // [sp+A0h] [-F0h] BYREF

    halfWidth = 15.0;
    if ((targ->r.contents & 0x405C0008) == 0)
    {
        float pt2D[2];
        pt2D[0] = (centerPos[2] - targetPos[2]);
        pt2D[1] = (centerPos[1] - targetPos[1]); // v18
        if (((pt2D[1] * pt2D[1]) + (((*centerPos - *targetPos) * (*centerPos - *targetPos)) + (pt2D[0] * pt2D[0]))) >= (radius * radius))
            return 0;
    }

    if (inflictor)
        inflictorNum = inflictor->s.number;
    else
        inflictorNum = ENTITYNUM_NONE;

    sentient = targ->sentient;
    if (sentient)
    {
        if (targ->client)
            halfWidth = 8.0;

        //float dx = centerPos[0] - targetPos[0];
        //float dy = centerPos[1] - targetPos[1];
        //float dist2D = sqrtf(dx * dx + dy * dy);

        float forward[3];
        forward[0] = centerPos[0] - targetPos[0];
        forward[1] = centerPos[1] - targetPos[1];
        forward[2] = 0.0f;

        Vec3Normalize(forward);


        if (maxHeight == 0.0)
        {
            Sentient_GetEyePosition(sentient, eyeOrigin);
            heightScale = 0.5;
            halfHeight = ((eyeOrigin[2] - targ->r.currentOrigin[2]) * 0.5f);
        }
        else
        {
            iassert(!useEyeOffset);
            heightScale = 0.5;
            halfHeight = (float)((float)maxHeight * (float)0.5);
        }

        dest[0][0] = targetPos[0];
        if (useEyeOffset)
        {
            dest[0][0] = ((targetPos[0] + eyeOrigin[0]) * heightScale);
            dest[0][1] = ((targetPos[1] + eyeOrigin[1]) * heightScale); //v32
            dest[0][2] = ((targetPos[2] + eyeOrigin[2]) * heightScale); //v33
        }
        else
        {
            dest[0][1] = targetPos[1];
            dest[0][2] = (targetPos[2] + halfHeight);
        }

        dest[1][0] = halfWidth * (-forward[1]) + dest[0][0];
        dest[1][1] = halfWidth * forward[0] + dest[0][1];
        dest[1][2] = halfWidth * forward[2] + dest[0][2];
        dest[1][2] += halfHeight;

        dest[2][0] = dest[1][0];
        dest[2][1] = dest[1][1];
        dest[2][2] = (halfWidth * forward[2]) + dest[0][2];
        dest[2][2] -= halfHeight;

        dest[3][0] = -halfWidth * -forward[1];
        dest[3][1] = -halfWidth * forward[0] + dest[0][1];
        dest[3][2] = -halfWidth * forward[2] + dest[0][2];
        dest[3][2] += halfHeight;

        dest[4][0] = dest[3][0];
        dest[4][1] = dest[3][1];
        dest[4][2] = -halfWidth * forward[2] + dest[0][2];
        dest[4][2] -= halfHeight;

        if (radius_damage_debug->current.enabled)
        {
            for (int i = 0; i < 5; i++)
            {
                bool success = true;
                const float *color = colorWhite;

                float dir[3];

                if (coneAngleCos != -1.0f && coneDirection)
                {
                    dir[0] = dest[i][0] - centerPos[0];
                    dir[1] = dest[i][1] - centerPos[1];
                    dir[2] = dest[i][2] - centerPos[2];

                    Vec3Normalize(dir);
                    float dist = sqrtf(dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2]);
                    if (dist > 0.0001f)
                    {
                        float dot = (dir[0] * coneDirection[0] + dir[1] * coneDirection[1] + dir[2] * coneDirection[2]) / dist;
                        if (dot < coneAngleCos)
                        {
                            success = false;
                            color = colorOrange;
                        }
                    }
                }

                if (success && !G_LocationalTracePassed(const_cast<float *>(centerPos), dest[i], targ->s.number, inflictorNum, contentMask, 0))
                {
                    color = colorRed;
                }

                G_DebugLineWithDuration(centerPos, dest[i], color, 1, 200);
            }
        }

        int hits = 0;
        for (int i = 0; i < 5; ++i)
        {
            bool withinCone = true;

            if (coneAngleCos != -1.0f && coneDirection)
            {
                float dx = dest[i][0] - centerPos[0];
                float dy = dest[i][1] - centerPos[1];
                float dz = dest[i][2] - centerPos[2];

                float len = sqrtf(dx * dx + dy * dy + dz * dz);

                if (len > 0.0001f)
                {
                    float invLen = 1.0f / len;

                    float dot =
                        coneDirection[0] * dx * invLen +
                        coneDirection[1] * dy * invLen +
                        coneDirection[2] * dz * invLen;

                    if (dot < coneAngleCos)
                        withinCone = false;
                }
                else
                {
                    withinCone = false;
                }
            }

            if (withinCone && G_LocationalTracePassed(const_cast<float *>(centerPos), dest[i], targ->s.number, inflictorNum, contentMask, 0)) {
                hits = 1;
                break;
            }
        }

        if (!hits)
            return 0;
    }
    else
    {
        if (targ->classname == scr_const.script_model && targ->model)
        {
            obj = Com_GetServerDObj(targ->s.number);
            DObjPhysicsGetBounds(obj, absMins, absMaxs);
            //G_EntityCentroidWithBounds(targ, v116, v108, &v93);
            G_EntityCentroidWithBounds(targ, absMins, absMaxs, dest[0]);
            absMaxs[0] += targ->r.currentOrigin[0];
            absMaxs[1] += targ->r.currentOrigin[1];
            absMaxs[2] += targ->r.currentOrigin[2];
        }
        else
        {
            //G_EntityCentroid(targ, &v93);
            G_EntityCentroid(targ, dest[0]);
            absMaxs[0] = targ->r.absmax[0];
            absMaxs[1] = targ->r.absmax[1];
            absMaxs[2] = targ->r.absmax[2];
        }


        float v0[3];
        float v1[3];

        v0[0] = centerPos[0] - dest[0][0];
        v0[1] = centerPos[1] - dest[0][1];
        v0[2] = centerPos[2] - dest[0][2];

        Vec3Normalize(v0);

        if (((v0[0] * v0[0]) + (v0[1] * v0[1])) < 0.001f)
        {
            v0[0] = 1.0f;
            v0[1] = 0.0f;
            v0[2] = 0.0f;
        }

        v1[0] = -v0[1];
        v1[1] = v0[0];
        v1[2] = 0.0f;

        float up[3];

        Vec3Normalize(v1);
        Vec3Cross(v0, v1, up);

        float centerToCorner[3];

        centerToCorner[0] = absMaxs[0] - dest[0][0];
        centerToCorner[1] = absMaxs[1] - dest[0][1];
        centerToCorner[2] = absMaxs[2] - dest[0][2];

        float radiusRight = (-(v1[1] * (absMaxs[1] - dest[0][1]))) + (-(v1[0] * (absMaxs[0] - dest[0][0])));
        float radiusUp = ((-(up[0] * (float)(absMaxs[0] - dest[0][0])))
            + (-(up[1] * (float)(absMaxs[1] - dest[0][1]))))
            + (-(up[2] * (float)(absMaxs[2] - dest[0][2])));


        v1[0] = radiusRight * v1[0];
        v1[1] = radiusRight * v1[1];
        v1[2] = radiusRight * v1[2];
        up[0] = radiusUp * up[0];
        up[1] = radiusUp * up[1];
        up[2] = radiusUp * up[2];
        dest[1][0] = (float)(dest[0][0] + v1[0]) + up[0];
        dest[1][1] = (float)(dest[0][1] + v1[1]) + up[1];
        dest[1][2] = (float)(dest[0][2] + v1[2]) + up[2];
        dest[2][0] = (float)(-1.0 * v1[0]) + dest[0][0];
        dest[2][1] = (float)(-1.0 * v1[1]) + dest[0][1];
        dest[2][2] = (float)(-1.0 * v1[2]) + dest[0][2];
        dest[2][0] = dest[2][0] + up[0];
        dest[2][1] = dest[2][1] + up[1];
        dest[2][2] = dest[2][2] + up[2];
        dest[3][0] = (float)(-1.0 * up[0]) + (float)(dest[0][0] + v1[0]);
        dest[3][1] = (float)(-1.0 * up[1]) + (float)(dest[0][1] + v1[1]);
        dest[3][2] = (float)(-1.0 * up[2]) + (float)(dest[0][2] + v1[2]);
        dest[4][0] = (float)(-1.0 * v1[0]) + dest[0][0];
        dest[4][1] = (float)(-1.0 * v1[1]) + dest[0][1];
        dest[4][2] = (float)(-1.0 * v1[2]) + dest[0][2];
        dest[4][0] = (float)(-1.0 * up[0]) + dest[4][0];
        dest[4][1] = (float)(-1.0 * up[1]) + dest[4][1];
        dest[4][2] = (float)(-1.0 * up[2]) + dest[4][2];

        if (radius_damage_debug->current.enabled)
        {
            for (int i = 0; i < 5; i++)
            {
                bool success = true;
                color = colorWhite;

                if (coneAngleCos != -1.0)
                {
                    if (coneDirection)
                    {
                        float pt[3];
                        pt[0] = dest[i][0] - *centerPos;
                        pt[1] = dest[i][1] - centerPos[1];
                        pt[2] = dest[i][2] - centerPos[2];
                        Vec3Normalize(pt);
                        if (coneAngleCos > (((pt[0] * coneDirection[0]) + (pt[1] * coneDirection[1])) + (pt[2] * coneDirection[2])))
                        {
                            success = false;
                            color = colorOrange;
                        }
                    }
                }

                if (success && !G_LocationalTracePassed(const_cast<float *>(centerPos), dest[i], targ->s.number, inflictorNum, contentMask, 0))
                    color = colorRed;

                G_DebugLineWithDuration(centerPos, dest[i], color, 1, 200);
            }
        }

        for (int i = 0; i < 5; i++)
        {
            if (coneAngleCos == -1.0 || !coneDirection)
            {
                if (G_LocationalTracePassed(const_cast<float *>(centerPos), dest[i], targ->s.number, inflictorNum, contentMask, 0))
                    return 1;
            }
            else
            {
                float dx = dest[i][0] - centerPos[0];
                float dy = dest[i][1] - centerPos[1];
                float dz = dest[i][2] - centerPos[2];

                float len = sqrtf(dx * dx + dy * dy + dz * dz);
                float invLen = (len > 0.0001f) ? (1.0f / len) : 0.0f;

                float dot = coneDirection[0] * (dx * invLen) +
                            coneDirection[1] * (dy * invLen) +
                            coneDirection[2] * (dz * invLen);

                if (dot >= coneAngleCos)
                {
                    if (G_LocationalTracePassed(const_cast<float *>(centerPos), dest[i], targ->s.number, inflictorNum, contentMask, 0))
                        return 1;
                }
            }
        }

        return 0; // i > 5
    }

    return 1;
}

#endif

double __cdecl CanDamage(
    gentity_s *targ,
    gentity_s *inflictor,
    float *centerPos,
    float coneAngleCos,
    float *coneDirection,
    int32_t contentMask)
{
    float v20[3]; // [esp+A0h] [ebp-108h] BYREF
    float a[3]; // [esp+ACh] [ebp-FCh] BYREF
    char v22; // [esp+BBh] [ebp-EDh]
    float *v23; // [esp+BCh] [ebp-ECh]
    float centerToCorner[3]; // [esp+C0h] [ebp-E8h] BYREF
    DObj_s *obj; // [esp+CCh] [ebp-DCh]
    float radiusUp; // [esp+D0h] [ebp-D8h]
    float absMaxs[3]; // [esp+D4h] [ebp-D4h] BYREF
    float v1[3]; // [esp+E0h] [ebp-C8h] BYREF
    float v[3]; // [esp+ECh] [ebp-BCh] BYREF
    float up[3]; // [esp+F8h] [ebp-B0h] BYREF
    float radiusRight; // [esp+104h] [ebp-A4h]
    float absMins[3]; // [esp+108h] [ebp-A0h] BYREF
    float diff[3]; // [esp+114h] [ebp-94h] BYREF
    float dir[3]; // [esp+120h] [ebp-88h] BYREF
    bool success; // [esp+12Fh] [ebp-79h]
    const float *color; // [esp+130h] [ebp-78h]
    float halfWidth; // [esp+134h] [ebp-74h]
    float right[3]; // [esp+138h] [ebp-70h] BYREF
    float forward[3]; // [esp+144h] [ebp-64h] BYREF
    float eyeOrigin[3]; // [esp+150h] [ebp-58h] BYREF
    float halfHeight; // [esp+15Ch] [ebp-4Ch]
    int32_t hits; // [esp+160h] [ebp-48h]
    int32_t inflictorNum; // [esp+164h] [ebp-44h]
    float dest[5][3]; // [esp+168h] [ebp-40h] BYREF
    int32_t i; // [esp+1A4h] [ebp-4h]

    if (inflictor)
        inflictorNum = inflictor->s.number;
    else
        inflictorNum = ENTITYNUM_NONE;
    if (targ->client)
    {
        halfWidth = 15.0;
        G_GetPlayerViewOrigin(&targ->client->ps, eyeOrigin);
        halfHeight = (eyeOrigin[2] - targ->r.currentOrigin[2]) * 0.5;
        Vec3Sub(centerPos, targ->r.currentOrigin, forward);
        forward[2] = 0.0;
        Vec3Normalize(forward);
        right[0] = -forward[1];
        right[1] = forward[0];
        right[2] = forward[2];
        Vec3Add(eyeOrigin, targ->r.currentOrigin, dest[0]);
        Vec3Scale(dest[0], 0.5, dest[0]);
        Vec3Mad(dest[0], 15.0, right, dest[1]);
        dest[1][2] = dest[1][2] + halfHeight;
        Vec3Mad(dest[0], 15.0, right, dest[2]);
        dest[2][2] = dest[2][2] - halfHeight;
        Vec3Mad(dest[0], -15.0f, right, dest[3]);
        dest[3][2] = dest[3][2] + halfHeight;
        Vec3Mad(dest[0], -15.0f, right, dest[4]);
        dest[4][2] = dest[4][2] - halfHeight;
        if (radius_damage_debug->current.enabled)
        {
            for (i = 0; i < 5; ++i)
            {
                success = 1;
                color = colorWhite;
                if (coneAngleCos != -1.0)
                {
                    if (coneDirection)
                    {
                        Vec3Sub(dest[i], centerPos, dir);
                        Vec3Normalize(dir);
                        if (coneAngleCos > Vec3Dot(dir, coneDirection))
                        {
                            success = 0;
                            color = colorOrange;
                        }
                    }
                }
                if (success && !G_LocationalTracePassed(centerPos, dest[i], targ->s.number, inflictorNum, contentMask, 0))
                    color = colorRed;
                G_DebugLineWithDuration(centerPos, dest[i], color, 1, 300);
            }
        }
        hits = 0;
        for (i = 0; i < 5; ++i)
        {
            if (coneAngleCos != -1.0)
            {
                if (coneDirection)
                {
                    Vec3Sub(dest[i], centerPos, diff);
                    Vec3Normalize(diff);
                    if (coneAngleCos > Vec3Dot(diff, coneDirection))
                        continue;
                }
            }
            if (G_LocationalTracePassed(centerPos, dest[i], targ->s.number, inflictorNum, contentMask, 0))
                ++hits;
        }
        if (hits)
        {
            if (hits <= 3)
                return (float)((double)hits / 3.0);
            else
                return 1.0;
        }
        else
        {
            return 0.0;
        }
    }
    else
    {
        if (targ->classname == scr_const.script_model && targ->model)
        {
            obj = Com_GetServerDObj(targ->s.number);
            DObjPhysicsGetBounds(obj, absMins, absMaxs);
            Vec3Add(targ->r.currentOrigin, absMins, absMins);
            Vec3Add(targ->r.currentOrigin, absMaxs, absMaxs);
        }
        else
        {
            absMins[0] = targ->r.absmin[0];
            absMins[1] = targ->r.absmin[1];
            absMins[2] = targ->r.absmin[2];

            absMaxs[0] = targ->r.absmax[0];
            absMaxs[1] = targ->r.absmax[1];
            absMaxs[2] = targ->r.absmax[2];
        }
        Vec3Add(absMins, absMaxs, dest[0]);
        Vec3Scale(dest[0], 0.5, dest[0]);
        Vec3Sub(centerPos, dest[0], v);
        Vec3Normalize(v);
        v1[0] = -v[1];
        v1[1] = v[0];
        v1[2] = 0.0;
        Vec3Normalize(v1);
        Vec3Cross(v, v1, up);
        Vec3Sub(absMaxs, dest[0], centerToCorner);
        radiusRight = I_fabs((centerToCorner[0] * v1[0])) + I_fabs((centerToCorner[1] * v1[1]));
        radiusUp = I_fabs((centerToCorner[0] * up[0])) + I_fabs((centerToCorner[1] * up[1])) + I_fabs((centerToCorner[2] * up[2]));
        Vec3Scale(v1, radiusRight, v1);
        Vec3Scale(up, radiusUp, up);
        Vec3Add(dest[0], v1, dest[1]);
        Vec3Add(dest[1], up, dest[1]);
        Vec3Mad(dest[0], -1.0, v1, dest[2]);
        Vec3Add(dest[2], up, dest[2]);
        Vec3Add(dest[0], v1, dest[3]);
        Vec3Mad(dest[3], -1.0, up, dest[3]);
        Vec3Mad(dest[0], -1.0, v1, dest[4]);
        Vec3Mad(dest[4], -1.0, up, dest[4]);
        if (radius_damage_debug->current.enabled)
        {
            for (i = 0; i < 5; ++i)
            {
                v22 = 1;
                v23 = (float *)colorWhite;
                if (coneAngleCos != -1.0)
                {
                    if (coneDirection)
                    {
                        Vec3Sub(dest[i], centerPos, a);
                        Vec3Normalize(a);
                        if (coneAngleCos > Vec3Dot(a, coneDirection))
                        {
                            v22 = 0;
                            v23 = (float *)colorOrange;
                        }
                    }
                }
                if (v22 && !G_LocationalTracePassed(centerPos, dest[i], targ->s.number, inflictorNum, contentMask, 0))
                    v23 = (float *)colorRed;
                G_DebugLineWithDuration(centerPos, dest[i], v23, 1, 300);
            }
        }
        for (i = 0; i < 5; ++i)
        {
            if (coneAngleCos != -1.0)
            {
                if (coneDirection)
                {
                    Vec3Sub(dest[i], centerPos, v20);
                    Vec3Normalize(v20);
                    if (coneAngleCos > Vec3Dot(v20, coneDirection))
                        continue;
                }
            }
            if (G_LocationalTracePassed(centerPos, dest[i], targ->s.number, inflictorNum, contentMask, 0))
                return 1.0;
        }
        return 0.0;
    }
}

void __cdecl G_FlashbangBlast(float *origin, float radius_max, float radius_min, gentity_s *attacker, team_t team)
{
    int32_t i; // [esp+7Ch] [ebp-100Ch]
    int32_t entList[1024]; // [esp+80h] [ebp-1008h] BYREF
    gentity_s *ent; // [esp+1080h] [ebp-8h]
    int32_t entListCount; // [esp+1084h] [ebp-4h] BYREF

    if (radius_min < 1.0)
        radius_min = 1.0;
    if (radius_min > (double)radius_max)
        radius_max = radius_min;
    GetEntListForRadius(origin, radius_max, radius_min, entList, &entListCount);
    for (i = 0; i < entListCount; ++i)
    {
        ent = &g_entities[entList[i]];
        if (!ent)
            MyAssertHandler(".\\game_mp\\g_combat_mp.cpp", 1014, 0, "%s", "ent");
        FlashbangBlastEnt(ent, origin, radius_max, radius_min, attacker, team);
    }
}

void __cdecl GetEntListForRadius(
    const float *origin,
    float radius_max,
    float radius_min,
    int32_t *entList,
    int32_t *entListCount)
{
    float mins[3]; // [esp+0h] [ebp-20h] BYREF
    float boxradius; // [esp+Ch] [ebp-14h]
    float maxs[3]; // [esp+10h] [ebp-10h] BYREF
    int32_t i; // [esp+1Ch] [ebp-4h]

    boxradius = radius_max * 1.414213538169861;
    for (i = 0; i < 3; ++i)
    {
        mins[i] = origin[i] - boxradius;
        maxs[i] = origin[i] + boxradius;
    }
    *entListCount = CM_AreaEntities(mins, maxs, entList, 1024, -1);
}

void __cdecl FlashbangBlastEnt(
    gentity_s *ent,
    float *blastOrigin,
    float radius_max,
    float radius_min,
    gentity_s *attacker,
    team_t team)
{
    gclient_s *client; // eax
    float percent_distance; // [esp+40h] [ebp-34h]
    float percent_angle; // [esp+44h] [ebp-30h]
    float forward[3]; // [esp+48h] [ebp-2Ch] BYREF
    float viewOrigin[3]; // [esp+54h] [ebp-20h] BYREF
    float toBlast[3]; // [esp+60h] [ebp-14h] BYREF
    float dist; // [esp+6Ch] [ebp-8h]
    float damageScale; // [esp+70h] [ebp-4h]

    if (ent->client)
    {
        if (ent->takedamage)
        {
            dist = EntDistToPoint(blastOrigin, ent);
            if (radius_max >= (double)dist)
            {
                damageScale = CanDamage(ent, attacker, blastOrigin, 1.0, 0, 2049);
                if (damageScale > 0.0)
                {
                    if (radius_min < (double)dist)
                        percent_distance = 1.0 - (dist - radius_min) / (radius_max - radius_min);
                    else
                        percent_distance = 1.0;
                    AngleVectors(ent->client->ps.viewangles, forward, 0, 0);
                    client = ent->client;
                    viewOrigin[0] = client->ps.origin[0];
                    viewOrigin[1] = client->ps.origin[1];
                    viewOrigin[2] = client->ps.origin[2];
                    viewOrigin[2] = viewOrigin[2] + ent->client->ps.viewHeightCurrent;
                    Vec3Sub(blastOrigin, viewOrigin, toBlast);
                    Vec3NormalizeFast(toBlast);
                    percent_angle = (Vec3Dot(forward, toBlast) + 1.0) * 0.5;
                    AddScrTeamName(team);
                    if (attacker)
                        Scr_AddEntity(attacker);
                    else
                        Scr_AddUndefined();
                    Scr_AddFloat(percent_angle);
                    Scr_AddFloat(percent_distance);
                    Scr_Notify(ent, scr_const.flashbang, 4u);
                }
            }
        }
    }
}

double __cdecl EntDistToPoint(const float *origin, gentity_s *ent)
{
    uint32_t i; // [esp+8h] [ebp-10h]
    float v[3]; // [esp+Ch] [ebp-Ch] BYREF

    if (ent->r.bmodel)
    {
        for (i = 0; i < 3; ++i)
        {
            if (ent->r.absmin[i] <= (double)origin[i])
            {
                if (ent->r.absmax[i] >= (double)origin[i])
                    v[i] = 0.0;
                else
                    v[i] = origin[i] - ent->r.absmax[i];
            }
            else
            {
                v[i] = ent->r.absmin[i] - origin[i];
            }
        }
        return Vec3Length(v);
    }
    else
    {
        Vec3Sub(ent->r.currentOrigin, origin, v);
        return Vec3Length(v);
    }
}

void __cdecl AddScrTeamName(team_t team)
{
    switch (team)
    {
    case TEAM_FREE:
        Scr_AddConstString(scr_const.free);
        break;
    case TEAM_AXIS:
        Scr_AddConstString(scr_const.axis);
        break;
    case TEAM_ALLIES:
        Scr_AddConstString(scr_const.allies);
        break;
    case TEAM_SPECTATOR:
        Scr_AddConstString(scr_const.spectator);
        break;
    default:
        Com_PrintWarning(CON_CHANNEL_SERVER, "AddScrTeamName(): Unhandled team name %i.\n", team);
        Scr_AddUndefined();
        break;
    }
}

bool __cdecl G_WithinDamageRadius(const float *damageOrigin, float radiusSquared, gentity_s *ent)
{
    float distSqrd; // [esp+4h] [ebp-4h]

    if (!ent)
        MyAssertHandler(".\\game_mp\\g_combat_mp.cpp", 1061, 0, "%s", "ent");
    distSqrd = G_GetRadiusDamageDistanceSquared(damageOrigin, ent);
    return radiusSquared > (double)distSqrd;
}

double __cdecl G_GetRadiusDamageDistanceSquared(const float *damageOrigin, gentity_s *ent)
{
    int32_t i; // [esp+0h] [ebp-10h]
    float v[3]; // [esp+4h] [ebp-Ch] BYREF

    if (!ent)
        MyAssertHandler(".\\game_mp\\g_combat_mp.cpp", 1029, 0, "%s", "ent");
    if (ent->r.bmodel)
    {
        for (i = 0; i < 3; ++i)
        {
            if (ent->r.absmin[i] <= (double)damageOrigin[i])
            {
                if (ent->r.absmax[i] >= (double)damageOrigin[i])
                    v[i] = 0.0;
                else
                    v[i] = damageOrigin[i] - ent->r.absmax[i];
            }
            else
            {
                v[i] = ent->r.absmin[i] - damageOrigin[i];
            }
        }
    }
    else
    {
        Vec3Sub(ent->r.currentOrigin, damageOrigin, v);
    }
    return Vec3LengthSq(v);
}

int32_t __cdecl G_RadiusDamage(
    float *origin,
    gentity_s *inflictor,
    gentity_s *attacker,
    float fInnerDamage,
    float fOuterDamage,
    float radius,
    float coneAngleCos,
    float *coneDirection,
    gentity_s *ignore,
    int32_t mod,
    uint32_t weapon)
{
    float v12; // [esp+Ch] [ebp-1058h]
    int32_t j; // [esp+10h] [ebp-1054h]
    float v14; // [esp+14h] [ebp-1050h]
    float diff[3]; // [esp+18h] [ebp-104Ch] BYREF
    float v16; // [esp+24h] [ebp-1040h]
    float mins[3]; // [esp+28h] [ebp-103Ch] BYREF
    float v18; // [esp+34h] [ebp-1030h]
    float v19; // [esp+38h] [ebp-102Ch]
    float RadiusDamageDistanceSquared; // [esp+3Ch] [ebp-1028h]
    int32_t v21; // [esp+40h] [ebp-1024h]
    float maxs[3]; // [esp+44h] [ebp-1020h] BYREF
    float v23; // [esp+50h] [ebp-1014h]
    int32_t entityList[1025]; // [esp+54h] [ebp-1010h] BYREF
    gentity_s *ent; // [esp+1058h] [ebp-Ch]
    int32_t i; // [esp+105Ch] [ebp-8h]
    int32_t v27; // [esp+1060h] [ebp-4h]

    v27 = 0;
    if (!attacker)
        return 0;
    if (radius < 1.0)
        radius = 1.0;
    v18 = radius * radius;
    v19 = radius * 1.414213538169861;
    for (i = 0; i < 3; ++i)
    {
        mins[i] = origin[i] - v19;
        maxs[i] = origin[i] + v19;
    }
    v21 = CM_AreaEntities(mins, maxs, entityList, 1024, -1);
    for (j = 0; j < v21; ++j)
    {
        ent = &g_entities[entityList[j]];
        if (ent != ignore && ent->takedamage && (ent->flags & FL_NO_RADIUS_DAMAGE) == 0
            && (!ent->client || !level.bPlayerIgnoreRadiusDamage))
        {
            RadiusDamageDistanceSquared = G_GetRadiusDamageDistanceSquared(origin, ent);
            if (v18 > RadiusDamageDistanceSquared)
            {
                v12 = sqrt(RadiusDamageDistanceSquared);
                v16 = v12;
                v23 = CanDamage(ent, inflictor, origin, coneAngleCos, coneDirection, 0x802011);
                if (v23 > 0.0)
                {
                    if (LogAccuracyHit(ent, attacker))
                        v27 = 1;
                    Vec3Sub(ent->r.currentOrigin, origin, diff);
                    diff[2] = diff[2] + 24.0;
                    v14 = (fInnerDamage - fOuterDamage) * (1.0 - v12 / radius) + fOuterDamage;
                    G_Damage(ent, inflictor, attacker, diff, origin, (v14 * v23), DAMAGE_RADIUS | DAMAGE_NO_KNOCKBACK, mod, weapon, HITLOC_NONE, 0, 0, 0);
                }
            }
        }
    }
    return v27;
}

uint16_t __cdecl G_GetHitLocationString(hitLocation_t hitLoc)
{
    if ((uint32_t)hitLoc >= HITLOC_NUM)
        MyAssertHandler(".\\game_mp\\g_combat_mp.cpp", 1165, 0, "%s", "(unsigned)hitLoc < HITLOC_NUM");
    return g_HitLocConstNames[hitLoc];
}

int32_t __cdecl G_GetHitLocationIndexFromString(uint16_t sString)
{
    int32_t i; // [esp+0h] [ebp-4h]

    for (i = 0; i < 19; ++i)
    {
        if (g_HitLocConstNames[i] == sString)
            return i;
    }
    return 0;
}

