#include "actor.h"
#include "actor_badplace.h"
#include "actor_death.h"
#include "actor_generic.h"
#include "actor_animapi.h"
#include "actor_exposed.h"
#include "actor_dog_exposed.h"
#include "actor_negotiation.h"
#include "actor_pain.h"
#include "actor_zombie_exposed.h"
#include "actor_orientation.h"
#include "actor_state.h"
#include "actor_navigation.h"
#include "actor_turret.h"
#include "actor_grenade_campaign.h"
#include "../game_mp/actor_mp.h"
#include <cmath>

static bool __fastcall Actor_Grenade_Start_MP(actor_s *self, ai_state_t previousState)
{
    return Actor_Grenade_Start(self, previousState);
}

static void __fastcall Actor_Grenade_Finish_MP(actor_s *self, ai_state_t nextState)
{
    Actor_Grenade_Finish(self, nextState);
}

static void __fastcall Actor_Grenade_Suspend_MP(actor_s *self, ai_state_t nextState)
{
    Actor_Grenade_Suspend(self, nextState);
}

static bool __fastcall Actor_Grenade_Resume_MP(actor_s *self, ai_state_t previousState)
{
    return Actor_Grenade_Resume(self, previousState);
}

static actor_think_result_t __fastcall Actor_Grenade_Think_MP(actor_s *self)
{
    return Actor_Grenade_Think(self);
}

static bool __fastcall Actor_CoverArrival_Start(actor_s *self, ai_state_t)
{
    Actor_SetOrientMode(self, AI_ORIENT_DONT_CHANGE);
    self->eAnimMode = AI_ANIM_USE_BOTH_DELTAS_ZONLY_PHYSICS;
    self->bUseGoalWeight = true;
    return true;
}

static bool __fastcall Actor_CoverArrival_Resume(actor_s *, ai_state_t)
{
    return false;
}

static void __fastcall Actor_CoverArrival_Finish(actor_s *, ai_state_t)
{
}

static actor_think_result_t __fastcall Actor_CoverArrival_Think(actor_s *self)
{
    Actor_SetAnimScript(self, &g_animScriptTable[self->species]->cover_arrival, AI_MOVE_STOP,
        self->eAnimMode, AI_ANIM_FUNCTION_STOP);
    self->pushable = false;
    if (!Actor_IsAnimScriptAlive(self))
    {
        Actor_SetState(self, AIS_EXPOSED);
        Actor_SetAnimScript(self, Actor_GetStopAnim(self), AI_MOVE_STOP, AI_ANIM_MOVE_CODE, AI_ANIM_FUNCTION_STOP);
        Actor_ClearPath(self);
        return ACTOR_THINK_REPEAT;
    }

    self->pszDebugInfo = "cover_arrival";
    Actor_PreThink(self);
    float *error = self->arrivalInfo.animscriptOverrideOriginError;
    const float distance = std::sqrt(error[0] * error[0] + error[1] * error[1] + error[2] * error[2]);
    const float fraction = distance > 0.25f ? 0.25f / distance : 1.0f;
    for (int axis = 0; axis < 3; ++axis)
    {
        const float correction = error[axis] * fraction;
        self->ent->r.currentOrigin[axis] += correction;
        error[axis] -= correction;
    }
    Actor_UpdateOriginAndAngles(self);
    return ACTOR_THINK_DONE;
}

#define AI_NULL_ROW { nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr }
#define AI_BADPLACE_ROW \
    { Actor_BadPlace_Flee_Start, Actor_BadPlace_Flee_Finish, Actor_Generic_Suspend, Actor_Generic_Resume, \
      Actor_BadPlace_Flee_Think, Actor_Generic_Touch, Actor_Generic_Pain }
#define AI_DEATH_ROW \
    { Actor_Death_Start, Actor_BadPlace_Flee_Finish, Actor_Generic_Suspend, Actor_Generic_Resume, \
      Actor_Death_Think, Actor_Generic_Touch, Actor_Generic_Pain }
#define AI_PAIN_ROW \
    { Actor_Pain_Start, Actor_Pain_Finish, Actor_Generic_Suspend, Actor_Generic_Resume, \
      Actor_Pain_Think, Actor_Generic_Touch, Actor_Generic_Pain }
#define AI_NEGOTIATION_ROW \
    { Actor_Negotiation_Start, Actor_BadPlace_Flee_Finish, Actor_Generic_Suspend, Actor_Generic_Resume, \
      Actor_Negotiation_Think, Actor_Generic_Touch, Actor_Generic_Pain }
#define AI_ZOMBIE_EXPOSED_ROW \
    { Actor_T4Exposed_Start, Actor_T4Exposed_Finish, Actor_Generic_Suspend, Actor_T4Exposed_Resume, \
      Actor_Zombie_Exposed_Think, Actor_T4Exposed_Touch, Actor_Generic_Pain }
#define AI_HUMAN_EXPOSED_ROW \
    { Actor_Exposed_Start, Actor_Exposed_Finish, Actor_Exposed_Suspend, Actor_Exposed_Resume, \
      Actor_Exposed_Think, Actor_Exposed_Touch, Actor_Generic_Pain }
#define AI_HUMAN_TURRET_ROW \
    { Actor_Turret_Start, Actor_Turret_Finish, Actor_Turret_Suspend, Actor_Generic_Resume, \
      Actor_Turret_Think, Actor_Turret_Touch, Actor_Turret_Pain }
#define AI_HUMAN_GRENADE_ROW \
    { Actor_Grenade_Start_MP, Actor_Grenade_Finish_MP, Actor_Grenade_Suspend_MP, Actor_Grenade_Resume_MP, \
      Actor_Grenade_Think_MP, Actor_Generic_Touch, Actor_Generic_Pain }
#define AI_SCRIPTED_ANIM_ROW \
    { Actor_ScriptedAnim_Start, Actor_ScriptedAnim_Finish, Actor_Generic_Suspend, Actor_Generic_Resume, \
      Actor_ScriptedAnim_Think, Actor_Generic_Touch, Actor_Generic_Pain }
#define AI_CUSTOM_ANIM_ROW \
    { Actor_CustomAnim_Start, Actor_Generic_Finish, Actor_Generic_Suspend, Actor_Generic_Resume, \
      Actor_CustomAnim_Think, Actor_Generic_Touch, Actor_Generic_Pain }

// BO1 uses twelve shared actor states per species. The exposed zombie row is
// its own thinker; scripted animations have a root-motion thinker. Bad-place,
// death, pain, and negotiation keep the shared engine handlers.
static const ai_funcs_t s_humanFuncs[AIS_COUNT] =
{
    AI_NULL_ROW,
    AI_HUMAN_EXPOSED_ROW,
    AI_HUMAN_TURRET_ROW,
    AI_HUMAN_GRENADE_ROW,
    AI_BADPLACE_ROW,
    { Actor_CoverArrival_Start, Actor_CoverArrival_Finish, Actor_Generic_Suspend, Actor_CoverArrival_Resume,
      Actor_CoverArrival_Think, Actor_Generic_Touch, Actor_Generic_Pain },
    AI_DEATH_ROW,
    AI_PAIN_ROW,
    AI_NULL_ROW,
    AI_SCRIPTED_ANIM_ROW,
    AI_CUSTOM_ANIM_ROW,
    AI_NEGOTIATION_ROW,
};

// CoD4 dog transitions use the SP dog handlers with the unified state indices.
static const ai_funcs_t s_dogFuncs[AIS_COUNT] =
{
    AI_NULL_ROW,
    { Actor_Dog_Exposed_Start, Actor_Dog_Exposed_Finish, Actor_Dog_Exposed_Suspend, Actor_Generic_Resume,
      Actor_Dog_Exposed_Think, Actor_Exposed_Touch, Actor_Generic_Pain },
    AI_NULL_ROW,
    AI_NULL_ROW,
    AI_BADPLACE_ROW,
    AI_NULL_ROW,
    AI_DEATH_ROW,
    AI_PAIN_ROW,
    AI_NULL_ROW,
    AI_SCRIPTED_ANIM_ROW,
    AI_CUSTOM_ANIM_ROW,
    AI_NEGOTIATION_ROW,
};

static const ai_funcs_t s_zombieFuncs[AIS_COUNT] =
{
    AI_NULL_ROW,
    AI_ZOMBIE_EXPOSED_ROW,
    AI_NULL_ROW,
    AI_NULL_ROW,
    AI_BADPLACE_ROW,
    AI_NULL_ROW,
    AI_DEATH_ROW,
    AI_PAIN_ROW,
    AI_NULL_ROW,
    AI_SCRIPTED_ANIM_ROW,
    AI_NULL_ROW,
    AI_NEGOTIATION_ROW,
};

static const ai_funcs_t s_zombieDogFuncs[AIS_COUNT] = {};

const ai_funcs_t *AIFuncTable[MAX_AI_SPECIES] =
{
    s_humanFuncs,
    s_dogFuncs,
    s_zombieFuncs,
    s_zombieDogFuncs,
};

#undef AI_ZOMBIE_EXPOSED_ROW
#undef AI_HUMAN_EXPOSED_ROW
#undef AI_HUMAN_TURRET_ROW
#undef AI_HUMAN_GRENADE_ROW
#undef AI_SCRIPTED_ANIM_ROW
#undef AI_NEGOTIATION_ROW
#undef AI_PAIN_ROW
#undef AI_DEATH_ROW
#undef AI_BADPLACE_ROW
#undef AI_NULL_ROW
