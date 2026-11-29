#pragma once

#if !defined(KISAK_MP) || !defined(KISAK_T4_ACTOR_RUNTIME)
#error CoD4 campaign actor turret integration requires the unified MP actor runtime
#endif

#include <game_mp/g_public_mp.h>

using TurretInfo = turretInfo_s;

bool IW3Campaign_CanActorUseTurret(actor_s *actor, gentity_s *turret);
void __cdecl turret_ClearTargetEnt(gentity_s *turret);
void __cdecl G_DeactivateTurret(gentity_s *turret);
