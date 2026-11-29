#include <universal/q_shared.h>
#include "actor.h"
#include "actor_grenade_mp.h"
#include <game/game_public.h>
#include <game_mp/g_main_mp.h>
#include <game_mp/g_public_mp.h>
#include <game_mp/g_utils_mp.h>
#include <bgame/bg_local.h>
#include <cstring>

// CoD4 SP stores this cache in the leading words of the missile/mover union.
// Campaign MP has the same union offsets, named explicitly in missile_ent_t.
void __cdecl Actor_PredictGrenadeLandPos(gentity_s *grenade)
{
    if (!grenade || grenade->missile.predictLandTime)
        return;

    const int originalClipmask = grenade->clipmask;
    grenade->clipmask &= MASK_IGNORE_CHARACTERS;
    int timeAtRest = 0;
    const bool predicted = G_PredictMissile(
        grenade, grenade->nextthink - level.time, grenade->missile.predictLandPos, 1, &timeAtRest) != 0;
    if (predicted)
    {
        grenade->missile.predictLandTime = timeAtRest;
    }
    else
    {
        Vec3Copy(grenade->r.currentOrigin, grenade->missile.predictLandPos);
        // The SP fallback writes the Y origin into the overlaid mover time
        // word. Preserve the same cached union bits without aliasing a float.
        std::memcpy(&grenade->missile.predictLandTime, &grenade->r.currentOrigin[1], sizeof(int));
    }
    grenade->clipmask = originalClipmask;
}

bool __cdecl Actor_Grenade_IsPointSafe(actor_s *actor, const float *point)
{
    if (!actor || !actor->pGrenade.isDefined() || !point)
        return false;

    gentity_s *grenade = actor->pGrenade.ent();
    if (!grenade)
        return false;
    WeaponDef *weapon = BG_GetWeaponDef(grenade->s.weapon);
    if (!weapon)
        return false;
    if (weapon->projExplosion == WEAPPROJEXP_FLASHBANG)
        return true;

    Actor_PredictGrenadeLandPos(grenade);
    const float radius = static_cast<float>(weapon->iExplosionRadius) * 1.1f;
    return G_CanRadiusDamageFromPos(
        actor->ent, point, grenade, grenade->missile.predictLandPos,
        radius, 1.0f, nullptr, 0.0f, true, 0x802011) == 0;
}
