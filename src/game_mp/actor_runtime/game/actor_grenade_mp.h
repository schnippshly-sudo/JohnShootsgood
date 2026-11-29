#pragma once

struct actor_s;
struct gentity_s;

void __cdecl Actor_PredictGrenadeLandPos(gentity_s *grenade);
bool __cdecl Actor_Grenade_IsPointSafe(actor_s *actor, const float *point);
