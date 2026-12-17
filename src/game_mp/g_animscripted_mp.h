#pragma once

#ifndef KISAK_MP
#error This file is Multiplayer only
#endif

#include <bgame/bg_public.h>

// CoD4's SP scripted-animation state is shared by actors and scripted models.
// MP keeps the same state layout in the entity while providing its own update
// hooks for campaign models and vehicles.
struct animscripted_s
{
    float axis[4][3];
    float originError[3];
    float anglesError[3];
    unsigned __int16 anim;
    unsigned __int16 root;
    unsigned __int8 bStarted;
    unsigned __int8 mode;
    float fHeightOfs;
    float fEndPitch;
    float fEndRoll;
    float fOrientLerp;
};

void IW3Campaign_AnimScriptedStart(
    gentity_s *ent,
    const float *origin,
    const float *angles,
    unsigned int anim,
    unsigned int root,
    unsigned int notifyName, bool deathPlant = false);
void IW3Campaign_AnimScriptedStop(gentity_s *ent);
void IW3Campaign_AnimScriptedThink(gentity_s *ent);
void G_AnimScripted_UpdateEntityOriginAndAngles(gentity_s *ent, const float *origin, const float *angles);
