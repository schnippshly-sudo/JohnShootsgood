#include "actor.h"
#include "actor_badplace.h"
#include "actor_death.h"
#include "actor_generic.h"
#include "actor_animapi.h"
#include "actor_negotiation.h"
#include "actor_pain.h"
#include "actor_zombie_exposed.h"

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
#define AI_SCRIPTED_ANIM_ROW \
    { Actor_ScriptedAnim_Start, Actor_ScriptedAnim_Finish, Actor_Generic_Suspend, Actor_Generic_Resume, \
      Actor_ScriptedAnim_Think, Actor_Generic_Touch, Actor_Generic_Pain }

// BO1 uses twelve shared actor states per species. The exposed zombie row is
// its own thinker; scripted animations have a root-motion thinker. Bad-place,
// death, pain, and negotiation keep the shared engine handlers.
static const ai_funcs_t s_humanFuncs[AIS_COUNT] =
{
    AI_NULL_ROW,
    AI_NULL_ROW,
    AI_NULL_ROW,
    AI_NULL_ROW,
    AI_BADPLACE_ROW,
    AI_NULL_ROW,
    AI_DEATH_ROW,
    AI_PAIN_ROW,
    AI_NULL_ROW,
    AI_NULL_ROW,
    AI_NULL_ROW,
    AI_NULL_ROW,
};

// Nacht's first-round enemies are human zombies; BO1's dog species remain in
// the species numbering but are not dispatched through a dog-only thinker.
static const ai_funcs_t s_dogFuncs[AIS_COUNT] = {};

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
#undef AI_SCRIPTED_ANIM_ROW
#undef AI_NEGOTIATION_ROW
#undef AI_PAIN_ROW
#undef AI_DEATH_ROW
#undef AI_BADPLACE_ROW
#undef AI_NULL_ROW
