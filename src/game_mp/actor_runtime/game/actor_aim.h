#pragma once
#include "actor.h"
#include <bgame/bg_weapons.h>

void __cdecl Actor_FillWeaponParms(actor_s *self, weaponParms *wp);
void __cdecl Actor_InitWeaponParms(actor_s *self, unsigned int weapon, weaponParms *wp);
gentity_s *__cdecl Actor_Melee(actor_s *self, const float *direction);
bool IW3Campaign_ResolveActorShot(actor_s *self, weaponParms *wp, sentient_s *target, float scriptAccuracy);
extern thread_local const gentity_s *iw3TracedActorShot;
