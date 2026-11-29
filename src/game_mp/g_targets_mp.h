#pragma once
#ifndef KISAK_MP
#error This file is Multiplayer only
#endif
void G_InitTargetsMP();
bool Targ_RemoveMP(gentity_s *ent);
bool G_TargetAttackProfileTopMP(const gentity_s *ent);
void Scr_Target_Set();
void Scr_Target_Remove();
void Scr_Target_SetShader();
void Scr_Target_SetOffscreenShader();
void Scr_Target_GetArray();
void Scr_Target_IsTarget();
void Scr_Target_IsInCircle();
void Scr_Target_IsInRect();
void Scr_Target_StartLockOn();
void Scr_Target_ClearLockOn();
void Scr_Target_SetAttackMode();
void Scr_Target_SetJavelinOnly();
