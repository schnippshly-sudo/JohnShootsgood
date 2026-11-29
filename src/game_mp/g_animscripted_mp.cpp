#include "g_animscripted_mp.h"

#include <universal/q_shared.h>
#include <game/game_public.h>
#include <game_mp/g_public_mp.h>
#include <game_mp/g_utils_mp.h>
#include <script/scr_memorytree.h>
#include <script/scr_vm.h>
#include <server/sv_game.h>
#include <server/sv_world.h>
#include <xanim/dobj.h>
#include <xanim/xanim.h>

static void AnimScripted_ReduceDelta(float *value, float *error, float maxChange)
{
    const float lengthSq = error[0] * error[0] + error[1] * error[1] + error[2] * error[2];
    if (lengthSq <= 0.0f)
        return;

    const float length = sqrtf(lengthSq);
    if (length <= maxChange)
    {
        for (int i = 0; i < 3; ++i)
        {
            value[i] += error[i];
            error[i] = 0.0f;
        }
        return;
    }

    const float scale = maxChange / length;
    for (int i = 0; i < 3; ++i)
    {
        const float delta = error[i] * scale;
        value[i] += delta;
        error[i] -= delta;
    }
}

static void AnimScripted_ReduceAngles(float *angles, float *error, float maxChange)
{
    for (int i = 0; i < 3; ++i)
    {
        const float delta = AngleNormalize180(error[i]);
        if (fabsf(delta) <= maxChange)
        {
            angles[i] = AngleNormalize360(angles[i] + delta);
            error[i] = 0.0f;
        }
        else
        {
            const float step = delta < 0.0f ? -maxChange : maxChange;
            angles[i] = AngleNormalize360(angles[i] + step);
            error[i] = AngleNormalize180(delta - step);
        }
    }
}

void G_AnimScripted_UpdateEntityOriginAndAngles(gentity_s *ent, const float *origin, const float *angles)
{
    if (ent->tagInfo)
    {
        float parentRelAxis[4][3];
        float worldAxis[4][3];
        float transformedAxis[4][3];
        G_CalcTagParentRelAxis(ent, parentRelAxis);
        Vec3Copy(origin, worldAxis[3]);
        AnglesToAxis(angles, worldAxis);
        MatrixMultiply43(worldAxis, parentRelAxis, transformedAxis);
        Vec3Copy(transformedAxis[3], ent->r.currentOrigin);
        AxisToAngles(reinterpret_cast<const mat3x3 &>(transformedAxis), ent->r.currentAngles);
        G_CalcTagAxis(ent, 0);
    }
    else
    {
        Vec3Copy(origin, ent->r.currentOrigin);
        Vec3Copy(angles, ent->r.currentAngles);
    }
}

static void AnimScripted_SetWorldPose(gentity_s *ent, const float *origin, const float *angles)
{
    G_AnimScripted_UpdateEntityOriginAndAngles(ent, origin, angles);
    G_SetOrigin(ent, ent->r.currentOrigin);
    G_SetAngle(ent, ent->r.currentAngles);
    SV_LinkEntity(ent);
}

void IW3Campaign_AnimScriptedStart(
    gentity_s *ent,
    const float *origin,
    const float *angles,
    unsigned int anim,
    unsigned int root,
    unsigned int notifyName)
{
    if (!ent || ent->actor)
    {
        Scr_ObjectError("campaign model animscripted requires a non-actor entity");
        return;
    }
    if ((ent->flags & FL_SUPPORTS_ANIMSCRIPTED) == 0)
    {
        Scr_ObjectError(va("entity (classname: '%s') does not support animscripted",
            ent->classname ? SL_ConvertToString(ent->classname) : "<unnamed>"));
        return;
    }

    DObj_s *obj = Com_GetServerDObj(ent->s.number);
    XAnimTree_s *tree = ent->pAnimTree;
    if (!obj || !tree)
    {
        Scr_ObjectError("animscripted entity has no server animation tree");
        return;
    }

    const XAnim_s *anims = XAnimGetAnims(tree);
    if (!XAnimHasTime(anims, anim))
        Scr_ParamError(3, "scripted animation has no concept of time");

    const bool looped = XAnimIsLooped(anims, anim);
    if (ent->scripted)
        IW3Campaign_AnimScriptedStop(ent);

    auto *scripted = static_cast<animscripted_s *>(MT_Alloc(sizeof(animscripted_s), MT_TYPE_ANIMSCRIPTED));
    memset(scripted, 0, sizeof(*scripted));
    ent->scripted = scripted;
    scripted->anim = static_cast<unsigned __int16>(anim);
    scripted->root = static_cast<unsigned __int16>(root);
    scripted->bStarted = 0;
    scripted->mode = 0;
    Vec3Copy(origin, scripted->axis[3]);
    AnglesToAxis(angles, scripted->axis);

    // Animation can start after an entity has already been attached. Match
    // SP's link-time reference basis at the animation start so root deltas are
    // applied relative to this pose, not multiplied by the parent's world pose.
    if (ent->tagInfo)
    {
        float parentAxis[4][3];
        G_CalcTagParentAxis(ent, parentAxis);
        MatrixInverseOrthogonal43(parentAxis, ent->tagInfo->parentInvAxis);
    }

    XAnimClearTreeGoalWeightsStrict(tree, root, 0.2f);
    XAnimSetCompleteGoalWeight(obj, anim, 1.0f, 0.2f, 1.0f, notifyName, 0, !looped);
    if ((ent->flags & FL_NO_AUTO_ANIM_UPDATE) == 0)
        ent->flags |= FL_REPEAT_ANIM_UPDATE;

    float rotation[4];
    float translation[3];
    float transformedOrigin[3];
    float localAxis[3][3];
    float resultAxis[3][3];
    float transformedAngles[3];
    XAnimCalcAbsDelta(obj, anim, rotation, translation);
    MatrixTransformVector43(translation, scripted->axis, transformedOrigin);
    YawToAxis(RotationToYaw(rotation), localAxis);
    MatrixMultiply(localAxis, reinterpret_cast<const mat3x3 &>(scripted->axis), resultAxis);
    AxisToAngles(resultAxis, transformedAngles);
    Vec3Sub(ent->r.currentOrigin, transformedOrigin, scripted->originError);
    AnglesSubtract(ent->r.currentAngles, transformedAngles, scripted->anglesError);
}

void IW3Campaign_AnimScriptedStop(gentity_s *ent)
{
    if (!ent || !ent->scripted)
        return;

    animscripted_s *scripted = ent->scripted;
    if (scripted->anim)
    {
        DObj_s *obj = Com_GetServerDObj(ent->s.number);
        if (obj)
            XAnimSetCompleteGoalWeight(obj, scripted->anim, 0.0f, 0.2f, 1.0f, 0, 0, 0);
    }
    MT_Free(reinterpret_cast<unsigned char *>(scripted), sizeof(*scripted));
    ent->scripted = nullptr;
}

void IW3Campaign_AnimScriptedThink(gentity_s *ent)
{
    if (!ent || !ent->scripted || ent->actor)
        return;

    animscripted_s *scripted = ent->scripted;
    XAnimTree_s *tree = ent->pAnimTree;
    DObj_s *obj = Com_GetServerDObj(ent->s.number);
    if (!tree || !obj || !scripted->anim)
    {
        IW3Campaign_AnimScriptedStop(ent);
        return;
    }

    float rotation[4];
    float translation[3];
    float origin[3];
    float angles[3];
    float localAxis[3][3];
    float resultAxis[3][3];
    XAnimCalcAbsDelta(obj, scripted->anim, rotation, translation);
    MatrixTransformVector43(translation, scripted->axis, origin);
    YawToAxis(RotationToYaw(rotation), localAxis);
    MatrixMultiply(localAxis, reinterpret_cast<const mat3x3 &>(scripted->axis), resultAxis);
    AxisToAngles(resultAxis, angles);
    AnimScripted_ReduceDelta(origin, scripted->originError, 0.25f);
    AnimScripted_ReduceAngles(angles, scripted->anglesError, ent->angleLerpRate * 0.05f);
    AnimScripted_SetWorldPose(ent, origin, angles);

    if (scripted->bStarted)
    {
        if (XAnimHasFinished(tree, scripted->anim))
        {
            XAnimSetCompleteGoalWeight(obj, scripted->anim, 1.0f, 0.2f, 1.0f, 0, 0, 0);
            scripted->anim = 0;
            MT_Free(reinterpret_cast<unsigned char *>(scripted), sizeof(*scripted));
            ent->scripted = nullptr;
        }
    }
    else
    {
        scripted->bStarted = 1;
    }
}
