#pragma once
#include "g_player_corpse.h"

struct gentity_s;

// BO1 actor corpses use typed 0x5E0-byte slots for animation trees and state.
extern actorCorpseInfo_t g_actorCorpseInfo[8];

int __cdecl G_GetActorCorpseIndex(gentity_s *ent);
int __cdecl G_GetFreeActorCorpseIndex(int reuse);
void __cdecl G_RemoveOneActorCorpse();
void __cdecl G_RemoveAllActorCorpses();
void __cdecl G_RemoveActorCorpses(unsigned int allowedCorpseCount);
void __cdecl G_UpdateActorCorpses();
void __cdecl ActorCorpse_Free(gentity_s *ent);
void __cdecl Actor_GetBodyPlantAngles(
                int iEntNum,
                int iClipMask,
                const float *vOrigin,
                float fYaw,
                float *pfPitch,
                float *pfRoll,
                float *pfHeight);
double __cdecl Actor_SetBodyPlantAngle(
                int iEntNum,
                int iClipMask,
                const float *vOrigin,
                const float *vCenter,
                const float *vDir,
                float *pfAngle);
void __cdecl Actor_OrientCorpseToGround(gentity_s *self, int bLerp);
void __cdecl Actor_OrientPitchToGround(gentity_s *self, int bLerp);
int __cdecl Actor_BecomeCorpse(gentity_s *self);
