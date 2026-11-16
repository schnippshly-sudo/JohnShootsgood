#pragma once
#include "actor.h"

bool __fastcall Actor_T4Exposed_Start(actor_s *self, ai_state_t previousState);
void __fastcall Actor_T4Exposed_Finish(actor_s *self, ai_state_t nextState);
void __fastcall Actor_T4Exposed_Suspend(actor_s *self, ai_state_t nextState);
bool __fastcall Actor_T4Exposed_Resume(actor_s *self, ai_state_t previousState);
void __fastcall Actor_T4Exposed_Touch(actor_s *self, gentity_s *other);
actor_think_result_t __fastcall Actor_Zombie_Exposed_Think(actor_s *self);
