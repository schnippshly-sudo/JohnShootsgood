#pragma once

struct actor_s;
struct gentity_s;
struct TurretInfo;

bool __cdecl T4ActorTurret_CanUse(actor_s *actor, gentity_s *turret);
bool __cdecl T4ActorTurret_IsPointSafe(actor_s *actor, const float *point);
void __cdecl T4ActorTurret_Deactivate(gentity_s *turret);
void __cdecl T4ActorTurret_ClearTarget(gentity_s *turret);
bool __cdecl T4ActorTurret_IsLinkedTo(gentity_s *ent, gentity_s *parent);
void __cdecl T4ActorTurret_ReduceOriginError(float *origin, float *originError, float maxChange);
void __cdecl T4ActorTurret_ReduceAnglesError(float *angles, float *anglesError, float maxChange);
