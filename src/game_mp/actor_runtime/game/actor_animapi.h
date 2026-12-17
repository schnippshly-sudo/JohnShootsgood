#pragma once
#include "actor.h"

enum scriptAnimAIFunctionTypes_t : __int32
{                                       // XREF: ?Actor_SetAnimScript@@YIXPAUactor_s@@PAUscr_animscript_t@@EW4ai_animmode_t@@W4scriptAnimAIFunctionTypes_t@@@Z/r
    AI_ANIM_FUNCTION_STOP   = 0x0,
    AI_ANIM_FUNCTION_MOVE   = 0x1,
    AI_ANIM_FUNCTION_COMBAT = 0x2,
    AI_ANIM_FUNCTION_PAIN   = 0x3,
    AI_ANIM_FUNCTION_REACT  = 0x4,
    AI_ANIM_FUNCTION_DEATH  = 0x5,
};

struct AnimScriptList // sizeof=0x40C0
{                                       // XREF: scr_data_t/r
    scr_animscript_t combat;
    scr_animscript_t concealment_crouch;
    scr_animscript_t concealment_prone;
    scr_animscript_t concealment_stand;
    scr_animscript_t cover_arrival;
    scr_animscript_t cover_crouch;
    scr_animscript_t cover_left;
    scr_animscript_t cover_prone;
    scr_animscript_t cover_right;
    scr_animscript_t cover_stand;
    scr_animscript_t cover_wide_left;
    scr_animscript_t cover_wide_right;
    scr_animscript_t death;             // XREF: .text:006418CE/o
    scr_animscript_t grenade_return_throw;
    scr_animscript_t init;              // XREF: .text:006418E4/o
    scr_animscript_t pain;              // XREF: .text:006418FA/o
    scr_animscript_t react;
    scr_animscript_t move;              // XREF: .text:00641910/o
    scr_animscript_t scripted;
    scr_animscript_t stop;              // XREF: .text:00641926/o
    scr_animscript_t grenade_cower;
    scr_animscript_t flashed;           // XREF: .text:0064193C/o
    scr_animscript_t jump;              // XREF: .text:00641952/o
                                        // Actor_Dog_Exposed_Think(actor_s *)+39F/o
    scr_animscript_t turn;              // XREF: .text:00641968/o
                                        // Actor_Dog_Exposed_Think(actor_s *)+3E0/o ...
    scr_animscript_t weapons[2048];
};

void IW3Campaign_WriteMeleeDiagnostic(const char *message);

void __fastcall Actor_InitAnim(actor_s *self);
bool __fastcall Actor_IsAnimScriptAlive(actor_s *self);
void __fastcall Actor_KillAnimScript(actor_s *self);
bool __fastcall Actor_ScriptedAnim_Start(actor_s *self, ai_state_t ePrevState);
void __fastcall Actor_ScriptedAnim_Finish(actor_s *self, ai_state_t eNextState);
actor_think_result_t __fastcall Actor_ScriptedAnim_Think(actor_s *self);
bool __fastcall Actor_CustomAnim_Start(actor_s *self, ai_state_t ePrevState);
actor_think_result_t __fastcall Actor_CustomAnim_Think(actor_s *self);
bool __cdecl Actor_QueueScriptedAnim(actor_s *self, float rate, float blendTime);
bool __cdecl Actor_BeginScriptedAnim(actor_s *self, const float *origin, const float *angles,
    unsigned int anim, unsigned int root, unsigned int notifyName, unsigned int animMode,
    float rate, float blendTime);
void __cdecl Actor_ScriptedAnim_Notify(gentity_s *ent, unsigned int notifyName, unsigned int notetrackName);
void __cdecl Actor_StopScriptedAnim(actor_s *self);
void __fastcall Actor_SetAnimScript(
                actor_s *self,
                scr_animscript_t *pAnimScriptFunc,
                ai_movemode_t moveMode,
                ai_animmode_t animMode,
                scriptAnimAIFunctionTypes_t animScript);
void __fastcall Actor_AnimStop(actor_s *self, scr_animscript_t *pAnimScriptFunc);
void __fastcall Actor_AnimCombat(actor_s *self);
void __fastcall Actor_AnimRun(actor_s *self, scr_animscript_t *pAfterMoveAnimScriptFunc);
void __fastcall Actor_AnimMoveAway(actor_s *self, scr_animscript_t *pAnimScriptFunc);
scr_animscript_t *__fastcall Actor_GetStopAnim(actor_s *self);
void __fastcall Actor_AnimTryWalk(actor_s *self);
void __fastcall Actor_AnimTryRun(actor_s *self);
void __fastcall Actor_AnimPain(actor_s *self);
void __fastcall Actor_AnimDeath(actor_s *self);
void __fastcall Actor_AnimSpecific(actor_s *self, scr_animscript_t *func, ai_animmode_t eAnimMode, bool bUseGoalWeight);
extern AnimScriptList *g_animScriptTable[MAX_AI_SPECIES];

// Loads WaW's actor animation scripts during script compilation. Missing
// labels remain detectable until an actor spawn actually requires them.
void JSGActor_LoadAnimScripts(bool loadHuman, bool loadZombie, bool loadDog);
int JSGActor_GetScriptedAnimInitHandle();
int JSGActor_GetScriptedAnimInitHandleForSpecies(AISpecies species);
// Capture the BO1 SP generic_human tree while script animtree lookup is live.
// Actor instances may be created after Scr_EndLoadAnimTrees closes that lookup.
void JSGActor_CaptureGenericHumanAnimTree();
XAnim_s *JSGActor_GetGenericHumanAnimTree();
bool JSGActor_HasRequiredAnimScripts(AISpecies species);
