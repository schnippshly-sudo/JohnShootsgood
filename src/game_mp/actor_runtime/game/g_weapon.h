#pragma once

#include <game/game_public.h>
#include <game/bullet.h>

// These actor callers share the unified engine's weapon APIs. Only this
// declaration is MP-specific and absent from game_public.h.
void __cdecl Weapon_SetWeaponParamsWeapon(weaponParms *wp, unsigned int weapon);
