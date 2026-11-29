#ifndef KISAK_MP
#error This file is Multiplayer only
#endif

#include <universal/q_shared.h>
#include <universal/com_math.h>
#include <universal/com_constantconfigstrings.h>
#include "g_public_mp.h"
#include "g_utils_mp.h"
#include "g_targets_mp.h"
#include <server/sv_game.h>
#include <script/scr_vm.h>
#include <script/scr_const.h>

namespace
{
constexpr int kMaxTargets = 32;
struct TargetEntry
{
    gentity_s *ent{};
    float offset[3]{};
    int materialIndex{-1};
    int offscreenMaterialIndex{-1};
    int flags{};
};
TargetEntry s_targets[kMaxTargets];
unsigned int s_targetCount{};

int TargetIndex(const gentity_s *ent)
{
    for (int i = 0; i < kMaxTargets; ++i)
        if (s_targets[i].ent == ent) return i;
    return kMaxTargets;
}

void WriteTarget(int index)
{
    const TargetEntry &target = s_targets[index];
    char info[1024]{};
    Info_SetValueForKey(info, "ent", va("%i", target.ent->s.number));
    Info_SetValueForKey(info, "offs", va("%i %i %i", (int)target.offset[0], (int)target.offset[1], (int)target.offset[2]));
    Info_SetValueForKey(info, "mat", va("%i", target.materialIndex));
    Info_SetValueForKey(info, "offmat", va("%i", target.offscreenMaterialIndex));
    Info_SetValueForKey(info, "flags", va("%i", target.flags));
    SV_SetConfigstring(CS_IW3_TARGETS_BASE + index, info);
}

TargetEntry &RequireTarget(gentity_s *ent)
{
    const int index = TargetIndex(ent);
    if (index == kMaxTargets) Scr_Error(va("Entity %i is not a target", ent->s.number));
    return s_targets[index];
}

bool ScreenPosition(gentity_s *target, gentity_s *player, float fov, float *screen)
{
    if (!player->client || fov <= 0.0f) return false;
    float axis[3][3], relative[3], local[3];
    const int targetIndex = TargetIndex(target);
    if (targetIndex == kMaxTargets) return false;
    for (int i = 0; i < 3; ++i)
        relative[i] = target->r.currentOrigin[i] + s_targets[targetIndex].offset[i] - player->r.currentOrigin[i];
    relative[2] -= player->client->ps.viewHeightCurrent;
    AnglesToAxis(player->s.lerp.apos.trBase, axis);
    MatrixTransposeTransformVector(relative, (const mat3x3 &)axis, local);
    if (local[0] <= 0.0f) return false;
    const float tanHalfX = tanf(DEG2RAD(fov) * 0.5f);
    const float tanHalfY = tanHalfX * 0.75f;
    if (tanHalfX <= 0.0f || tanHalfY <= 0.0f) return false;
    screen[0] = local[1] / local[0] / tanHalfX * -320.0f;
    screen[1] = local[2] / local[0] / tanHalfY * -240.0f;
    return true;
}
}

void G_InitTargetsMP()
{
    s_targetCount = 0;
    for (int i = 0; i < kMaxTargets; ++i)
    {
        s_targets[i] = TargetEntry{};
        SV_SetConfigstring(CS_IW3_TARGETS_BASE + i, "");
    }
}

bool Targ_RemoveMP(gentity_s *ent)
{
    const int index = TargetIndex(ent);
    if (index == kMaxTargets) return false;
    s_targets[index] = TargetEntry{};
    if (s_targetCount) --s_targetCount;
    SV_SetConfigstring(CS_IW3_TARGETS_BASE + index, "");
    return true;
}

bool G_TargetAttackProfileTopMP(const gentity_s *ent)
{
    const int index = TargetIndex(ent);
    return index != kMaxTargets && (s_targets[index].flags & 1) != 0;
}

void Scr_Target_Set()
{
    if (!Scr_GetNumParam()) Scr_Error("Too few arguments\n");
    gentity_s *ent = Scr_GetEntity(0);
    int index = TargetIndex(ent);
    if (index == kMaxTargets)
    {
        if (s_targetCount >= kMaxTargets) Scr_Error("Maximum number of targets exceeded");
        for (index = 0; index < kMaxTargets && s_targets[index].ent; ++index) {}
        if (index == kMaxTargets) Scr_Error("Maximum number of targets exceeded");
        s_targets[index] = TargetEntry{};
        s_targets[index].ent = ent;
        ent->flags = (gentityFlags_t)(ent->flags | 0x02000000);
        ++s_targetCount;
    }
    if (Scr_GetNumParam() > 1) Scr_GetVector(1, s_targets[index].offset);
    else s_targets[index].offset[0] = s_targets[index].offset[1] = s_targets[index].offset[2] = 0.0f;
    WriteTarget(index);
}

void Scr_Target_Remove()
{
    if (!Scr_GetNumParam()) Scr_Error("Too few arguments\n");
    gentity_s *ent = Scr_GetEntity(0);
    if (!Targ_RemoveMP(ent)) Scr_Error(va("Entity %i is not a target", ent->s.number));
}

void Scr_Target_SetShader()
{
    if (Scr_GetNumParam() < 2) Scr_Error("Too few arguments\n");
    gentity_s *ent = Scr_GetEntity(0);
    TargetEntry &target = RequireTarget(ent);
    const char *name = Scr_GetString(1);
    target.materialIndex = *name ? G_MaterialIndex(name) : -1;
    WriteTarget(TargetIndex(ent));
}

void Scr_Target_SetOffscreenShader()
{
    if (Scr_GetNumParam() < 2) Scr_Error("Too few arguments\n");
    gentity_s *ent = Scr_GetEntity(0);
    TargetEntry &target = RequireTarget(ent);
    const char *name = Scr_GetString(1);
    target.offscreenMaterialIndex = *name ? G_MaterialIndex(name) : -1;
    WriteTarget(TargetIndex(ent));
}

void Scr_Target_GetArray()
{
    Scr_MakeArray();
    for (TargetEntry &target : s_targets)
        if (target.ent && target.ent->r.inuse) { Scr_AddEntity(target.ent); Scr_AddArray(); }
}

void Scr_Target_IsTarget()
{
    if (!Scr_GetNumParam()) Scr_Error("Too few arguments\n");
    Scr_AddBool(TargetIndex(Scr_GetEntity(0)) != kMaxTargets);
}

void Scr_Target_IsInCircle()
{
    if (Scr_GetNumParam() < 4) Scr_Error("Too few arguments\n");
    gentity_s *target = Scr_GetEntity(0), *player = Scr_GetEntity(1);
    float screen[2];
    const float fov = Scr_GetFloat(2), radius = Scr_GetFloat(3);
    Scr_AddBool(ScreenPosition(target, player, fov, screen) && screen[0] * screen[0] + screen[1] * screen[1] < radius * radius);
}

void Scr_Target_IsInRect()
{
    if (Scr_GetNumParam() < 5) Scr_Error("Too few arguments\n");
    gentity_s *target = Scr_GetEntity(0), *player = Scr_GetEntity(1);
    float screen[2];
    const float fov = Scr_GetFloat(2), halfWidth = Scr_GetFloat(3), halfHeight = Scr_GetFloat(4);
    Scr_AddBool(ScreenPosition(target, player, fov, screen) && fabsf(screen[0]) < halfWidth && fabsf(screen[1]) < halfHeight);
}

void Scr_Target_StartLockOn()
{
    gentity_s *ent = Scr_GetEntity(0);
    SV_GameSendServerCommand(-1, SV_CMD_CAN_IGNORE, va("ret_lock_on %i %i", ent->s.number, (int)(Scr_GetFloat(1) * 1000.0f)));
}

void Scr_Target_ClearLockOn()
{
    SV_GameSendServerCommand(-1, SV_CMD_CAN_IGNORE, va("ret_lock_on %i %i", ENTITYNUM_NONE, 0));
}

void Scr_Target_SetAttackMode()
{
    if (Scr_GetNumParam() < 2) Scr_Error("Too few arguments\n");
    gentity_s *ent = Scr_GetEntity(0);
    const int index = TargetIndex(ent);
    if (index == kMaxTargets) Scr_Error(va("Entity %i is not a target", ent->s.number));
    const uint32_t mode = Scr_GetConstString(1);
    if (mode == scr_const.top) s_targets[index].flags |= 1;
    else if (mode == scr_const.direct) s_targets[index].flags &= ~1;
    else Scr_Error("Incorrect mode name passed to target_setAttackMode().\n");
    WriteTarget(index);
}

void Scr_Target_SetJavelinOnly()
{
    if (Scr_GetNumParam() < 2) Scr_Error("Too few arguments\n");
    gentity_s *ent = Scr_GetEntity(0);
    const int index = TargetIndex(ent);
    if (index == kMaxTargets) Scr_Error(va("Entity %i is not a target", ent->s.number));
    if (Scr_GetInt(1)) s_targets[index].flags |= 2;
    else s_targets[index].flags &= ~2;
    WriteTarget(index);
}
