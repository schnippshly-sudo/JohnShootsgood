#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <malloc.h>
#include <unordered_map>

#include <universal/q_shared.h>
#include <universal/com_math.h>
#include <qcommon/qcommon.h>
#include <game_mp/g_public_mp.h>
#include <game_mp/g_main_mp.h>
#include <game/sentient.h>
#include "../game/actor_dvars.h"
#include <game/bullet.h>
#include "../game/g_debug.h"
#include "../game/g_weapon.h"
#include <server/sv_game.h>
#include <server/sv_world.h>
#include <script/scr_const.h>
#include <script/scr_vm.h>
#include <xanim/dobj.h>
#include <xanim/dobj_utils.h>

#include "../physics/phys_local.h"

// BO1's G_DoTouchTriggers explicitly supports actors as well as clients and
// vehicles. KisakCOD's ordinary G_TouchTriggers is client-only, so retain the
// BO1 actor path here and use KisakCOD's existing collision and script APIs.
void __cdecl G_DoTouchTriggers(gentity_s *ent)
{
    if (!ent || !ent->actor)
    {
        iassert(ent && ent->actor);
        return;
    }

    float areaMins[3];
    float areaMaxs[3];
    for (int axis = 0; axis < 3; ++axis)
    {
        areaMins[axis] = ent->r.absmin[axis] - 20.0f;
        areaMaxs[axis] = ent->r.absmax[axis] + 20.0f;
    }

    int contentMask = 0x400000;
    if (ent->sentient)
    {
        switch (ent->sentient->eTeam)
        {
        case TEAM_AXIS:   contentMask = 0x40000; break;
        case TEAM_ALLIES: contentMask = 0x80000; break;
        case TEAM_FREE:   contentMask = 0x100000; break;
        default: break;
        }
    }

    int entityList[1024];
    const int entityCount = CM_AreaEntities(areaMins, areaMaxs, entityList,
        static_cast<int>(std::size(entityList)), contentMask);

    float contactMins[3];
    float contactMaxs[3];
    for (int axis = 0; axis < 3; ++axis)
    {
        contactMins[axis] = ent->r.currentOrigin[axis] + ent->r.mins[axis];
        contactMaxs[axis] = ent->r.currentOrigin[axis] + ent->r.maxs[axis];
    }
    ExpandBoundsToWidth(contactMins, contactMaxs);

    const auto actorTouch = entityHandlers[ent->handler].touch;
    for (int i = 0; i < entityCount; ++i)
    {
        gentity_s *trigger = &g_entities[entityList[i]];
        if ((trigger->r.contents & 0x405C0008) == 0 || trigger->s.eType == ET_MISSILE)
            continue;

        const auto triggerTouch = entityHandlers[trigger->handler].touch;
        if (!triggerTouch && !actorTouch)
            continue;
        if (!SV_EntityContact(contactMins, contactMaxs, trigger))
            continue;

        if (Scr_IsSystemActive())
        {
            Scr_AddEntity(ent);
            Scr_Notify(trigger, scr_const.touch, 1u);
            Scr_AddEntity(trigger);
            Scr_Notify(ent, scr_const.touch, 1u);
        }
        if (triggerTouch)
            triggerTouch(trigger, ent, 1);
        if (actorTouch)
            actorTouch(ent, trigger, 1);
    }
}

gentity_s *__cdecl G_GetPlayer(unsigned int clientNum)
{
    if (clientNum >= static_cast<unsigned int>(level.maxclients))
    {
        iassert(clientNum < static_cast<unsigned int>(level.maxclients));
        return nullptr;
    }
    return &g_entities[clientNum];
}

// CoD4 weaponParms has only a WeaponDef pointer; the BO1 variant pointer does
// not exist in this engine layout. Populate the native field using the same
// retail weapon-index validation and definition lookup.
void __cdecl Weapon_SetWeaponParamsWeapon(weaponParms *wp, unsigned int weapon)
{
    iassert(wp);
    iassert(weapon < BG_GetNumWeapons());
    if (!wp || weapon >= BG_GetNumWeapons())
        return;

    wp->weapDef = BG_GetWeaponDef(weapon);
    iassert(wp->weapDef);
}

// The BO1 engine exposes these server DObj helpers from sv_game.cpp. In
// KisakCOD that block is SP-only, while the underlying DObj operations are
// shared and already used throughout the MP runtime.
int SV_DObjSetRotTransIndex(const gentity_s *ent, int *partBits, int boneIndex)
{
    iassert(ent);
    DObj_s *obj = ent ? Com_GetServerDObj(ent->s.number) : nullptr;
    iassert(obj);
    return obj ? DObjSetRotTransIndex(obj, partBits, boneIndex) : 0;
}

DObjAnimMat *SV_DObjGetRotTransArray(const gentity_s *ent)
{
    iassert(ent);
    const DObj_s *obj = ent ? Com_GetServerDObj(ent->s.number) : nullptr;
    iassert(obj);
    return obj ? DObjGetRotTransArray(obj) : nullptr;
}

float __cdecl G_GetEntInfoScale()
{
    // The SP path multiplies by CG_GetViewZoomScale(); the MP server has no
    // client-view scale query, so preserve the authored actor debug scale.
    return g_entinfo_scale ? g_entinfo_scale->current.value : 1.2f;
}

void __cdecl ScrNotify_FaceEvent(gentity_s *self, unsigned __int16 faceEvent)
{
    if (!self || !Scr_IsSystemActive())
        return;

    const int callback = T4Actor_GetFaceEventNotify();
    if (!callback)
        return; // Retail WaW marks this callback optional.

    Scr_AddEntity(self);
    Scr_AddConstString(faceEvent);
    const uint16_t thread = Scr_ExecThread(callback, 2u);
    Scr_FreeThread(thread);
}

// Debug-only substitutes for SP brush/arc visualizers. They draw the MP
// server's real line primitives; the brush view is the linked entity AABB.
void __cdecl G_DebugArc(const float *center, float radius, float angle0, float angle1,
    const float *color, int depthTest, int duration)
{
    if (!center || !color)
        return;

    constexpr float degreesToRadians = 0.017453292519943295f;
    const float delta = angle1 - angle0;
    int segmentCount = static_cast<int>(std::ceil(std::fabs(delta) / 15.0f));
    segmentCount = std::clamp(segmentCount, 1, 48);

    float start[3] = { center[0], center[1], center[2] };
    for (int i = 1; i <= segmentCount; ++i)
    {
        const float angle = (angle0 + delta * (static_cast<float>(i) / segmentCount)) * degreesToRadians;
        float end[3] = {
            center[0] + std::cos(angle) * radius,
            center[1] + std::sin(angle) * radius,
            center[2]
        };
        G_DebugLineWithDuration(start, end, color, depthTest, duration);
        Vec3Copy(end, start);
    }
}

void __cdecl G_DebugDrawBrushModel(gentity_s *entity, const float *color, int depthTest, int duration)
{
    if (!entity || !color)
        return;

    float corners[8][3];
    for (int i = 0; i < 8; ++i)
    {
        corners[i][0] = (i & 1) ? entity->r.absmax[0] : entity->r.absmin[0];
        corners[i][1] = (i & 2) ? entity->r.absmax[1] : entity->r.absmin[1];
        corners[i][2] = (i & 4) ? entity->r.absmax[2] : entity->r.absmin[2];
    }

    for (int corner = 0; corner < 8; ++corner)
    {
        for (int axisBit : { 1, 2, 4 })
        {
            if ((corner & axisBit) == 0)
                G_DebugLineWithDuration(corners[corner], corners[corner | axisBit], color, depthTest, duration);
        }
    }
}

char *__cdecl GetPairValue(const SpawnVar *spawnVar, const char *key)
{
    if (!spawnVar || !key)
        return nullptr;
    for (int i = 0; i < spawnVar->numSpawnVars; ++i)
    {
        if (spawnVar->spawnVars[i][0] && !I_stricmp(key, spawnVar->spawnVars[i][0]))
            return spawnVar->spawnVars[i][1];
    }
    return nullptr;
}

namespace
{
    constexpr size_t RADIANT_GAME_ID_CAPACITY = 128; // BO1 radiant_remote.cpp
    std::array<int, RADIANT_GAME_ID_CAPACITY> s_radiantGameIds = []
    {
        std::array<int, RADIANT_GAME_ID_CAPACITY> mapping{};
        mapping.fill(-1);
        return mapping;
    }();

    struct PmmAllocation
    {
        unsigned int size;
        unsigned int requestedAlignment;
    };
    std::unordered_map<void *, PmmAllocation> s_pmmAllocations;

    bool PmmValidateAllocation(const void *ptr, unsigned int size, unsigned int alignment)
    {
        if (!ptr)
            return false;
        const auto found = s_pmmAllocations.find(const_cast<void *>(ptr));
        return found != s_pmmAllocations.end()
            && found->second.size == size
            && found->second.requestedAlignment == alignment;
    }
}

void __cdecl G_AssignGameIdMapping(int liveUpdateId, int gameId)
{
    if (liveUpdateId > 0 && static_cast<size_t>(liveUpdateId) <= s_radiantGameIds.size())
        s_radiantGameIds[static_cast<size_t>(liveUpdateId - 1)] = gameId;
}

int __cdecl G_GetGameIdMapping(int liveUpdateId)
{
    if (liveUpdateId <= 0 || static_cast<size_t>(liveUpdateId) > s_radiantGameIds.size())
        return -1;
    return s_radiantGameIds[static_cast<size_t>(liveUpdateId - 1)];
}

char *__cdecl PMM_ALLOC(unsigned int size, unsigned int alignment)
{
    if (!size || !alignment || (alignment & (alignment - 1)) != 0)
        return nullptr;

    const unsigned int pointerAlignment = static_cast<unsigned int>(sizeof(void *));
    const unsigned int actualAlignment = alignment > pointerAlignment ? alignment : pointerAlignment;
    void *allocation = _aligned_malloc(size, actualAlignment);
    if (allocation)
        s_pmmAllocations.emplace(allocation, PmmAllocation{ size, alignment });
    return static_cast<char *>(allocation);
}

void __cdecl PMM_VALIDATE(char *ptr, unsigned int size, unsigned int alignment)
{
    iassert(PmmValidateAllocation(ptr, size, alignment));
}

void __cdecl PMM_FREE(unsigned __int8 *ptr, unsigned int size, unsigned int alignment)
{
    if (!PmmValidateAllocation(ptr, size, alignment))
    {
        iassert(false);
        return;
    }

    s_pmmAllocations.erase(ptr);
    _aligned_free(ptr);
}
