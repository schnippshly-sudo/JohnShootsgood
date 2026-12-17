#include "g_animscripted_mp.h"

#include <universal/q_shared.h>
#include <database/db_t4_oat_adapter.h>
#include <game/game_public.h>
#include <game_mp/g_public_mp.h>
#include <game_mp/g_utils_mp.h>
#include <script/scr_memorytree.h>
#include <script/scr_vm.h>
#include <server/sv_game.h>
#include <server/sv_world.h>
#include <xanim/dobj.h>
#include <xanim/xanim.h>
#ifdef KISAK_T4_ACTOR_RUNTIME
#include "actor_runtime/game/actor_corpse.h"
#endif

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

static void AnimScripted_SetLinkedWorldPoseAtStart(gentity_s *ent, const float *origin, const float *angles)
{
    if (!ent || !ent->tagInfo)
        return;

    // The authored AnimScripted origin is world-space. A linked entity's
    // parent-relative axis also carries movement accumulated since link time,
    // which is correct while the clip is running but must not be applied to
    // this new world-space start pose. Rebase that motion at animation start,
    // then derive a fresh local link transform from the requested world pose.
    float parentAxis[4][3];
    G_CalcTagParentAxis(ent, parentAxis);
    MatrixInverseOrthogonal43(parentAxis, ent->tagInfo->parentInvAxis);

    Vec3Copy(origin, ent->r.currentOrigin);
    Vec3Copy(angles, ent->r.currentAngles);
    G_SetOrigin(ent, ent->r.currentOrigin);
    G_SetAngle(ent, ent->r.currentAngles);
    G_CalcTagAxis(ent, 0);
    SV_LinkEntity(ent);
}

static constexpr int kDeathPlantContents = CONTENTS_SOLID | CONTENTS_GLASS | CONTENTS_MONSTERCLIP | CONTENTS_VEHICLE;

static bool AnimScripted_PlantHeight(gentity_s *ent, float *origin, float above, float below)
{
    const float start[3] = {origin[0], origin[1], origin[2] + above};
    const float end[3] = {origin[0], origin[1], origin[2] - below};
    const float mins[3] = {-15.0f, -15.0f, 0.0f};
    const float maxs[3] = {15.0f, 15.0f, 48.0f};
    trace_t trace{};
    G_TraceCapsule(&trace, start, mins, maxs, end, ent->s.number,
        kDeathPlantContents);
    if (trace.allsolid || trace.startsolid || trace.fraction >= 1.0f)
        return false;
    origin[2] = start[2] + (end[2] - start[2]) * trace.fraction;
    return true;
}

void IW3Campaign_AnimScriptedStart(
    gentity_s *ent,
    const float *origin,
    const float *angles,
    unsigned int anim,
    unsigned int root,
    unsigned int notifyName, bool deathPlant)
{
    static unsigned int iw4CampaignStartSamples = 0;
    if (!ent || ent->actor)
    {
        Scr_ObjectError("campaign model animscripted requires a non-actor entity");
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
    scripted->mode = deathPlant ? 1 : 0;
    Vec3Copy(origin, scripted->axis[3]);
    AnglesToAxis(angles, scripted->axis);
    if (deathPlant)
    {
        float baseAngles[3] = {0.0f, angles[1], angles[2]};
        AnglesToAxis(baseAngles, scripted->axis);
        AnimScripted_PlantHeight(ent, scripted->axis[3], 36.0f, 18.0f);
        scripted->fOrientLerp = XAnimGetLength(anims, anim) >= 1.0f ? 0.0f : -1.0f;
#ifdef KISAK_T4_ACTOR_RUNTIME
        float rot[4], delta[3], endOrigin[3];
        XAnimGetAbsDelta(anims, anim, rot, delta, 1.0f);
        MatrixTransformVector43(delta, scripted->axis, endOrigin);
        const float probeRange = Vec3Length(delta) + 128.0f;
        if (AnimScripted_PlantHeight(ent, endOrigin, probeRange, probeRange))
        {
            const float endYaw = angles[1] + RotationToYaw(rot);
            Actor_GetBodyPlantAngles(ent->s.number, kDeathPlantContents, endOrigin, endYaw,
                &scripted->fEndPitch, &scripted->fEndRoll, nullptr);
        }
#endif
    }

    // MW2's anim_single helper creates unlinked script_model rigs at (0, 0, 0)
    // when no explicit spawn origin is supplied, then passes the authored
    // scene origin to AnimScripted. Establish that start pose before computing
    // CoD4 SP's slowly reduced root-motion correction. For an attached model,
    // the authored origin is still world-space: rebase the parent motion at
    // this animation start, then set the linked entity's world pose directly.
    // During later Think calls, the normal SP parent-relative composition
    // carries new parent motion into the scripted animation.
    if (DB_IsIW4CampaignSession())
    {
        if (ent->tagInfo)
            AnimScripted_SetLinkedWorldPoseAtStart(ent, origin, angles);
        else
            AnimScripted_SetWorldPose(ent, origin, angles);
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
    if (DB_IsIW4CampaignSession() && Dvar_GetBool("iw4_campaignPlayerDiagnostics")
        && iw4CampaignStartSamples < 32)
    {
        ++iw4CampaignStartSamples;
        const uint32_t modelString = ent->model ? G_ModelName(ent->model) : 0;
        Com_Printf(CON_CHANNEL_SERVER,
            "IW4 campaign AnimScripted start %u: entity=%u model='%s' anim=%u requestedOrigin=[%.2f %.2f %.2f] requestedAngles=[%.2f %.2f %.2f] entityOrigin=[%.2f %.2f %.2f] entityAngles=[%.2f %.2f %.2f] initialRootDelta=[%.3f %.3f %.3f] originError=[%.3f %.3f %.3f] linkedParent=%u.\n",
            iw4CampaignStartSamples, ent->s.number,
            modelString ? SL_ConvertToString(modelString) : "<none>", anim,
            origin[0], origin[1], origin[2], angles[0], angles[1], angles[2],
            ent->r.currentOrigin[0], ent->r.currentOrigin[1], ent->r.currentOrigin[2],
            ent->r.currentAngles[0], ent->r.currentAngles[1], ent->r.currentAngles[2],
            translation[0], translation[1], translation[2],
            scripted->originError[0], scripted->originError[1], scripted->originError[2],
            ent->tagInfo && ent->tagInfo->parent
                ? ent->tagInfo->parent->s.number : ENTITYNUM_NONE);
    }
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
    if (DB_IsIW4CampaignSession() && !I_stricmp(Dvar_GetString("mapname"), "roadkill")
        && ent->model && !I_stricmp(SL_ConvertToString(G_ModelName(ent->model)), "viewhands_player_us_army")
        && Dvar_GetBool("iw4_campaignPlayerDiagnostics"))
    {
        static int nextSampleTime = 0;
        static unsigned int samples = 0;
        if (level.time < nextSampleTime - 1000)
        {
            nextSampleTime = 0;
            samples = 0;
        }
        if (samples < 32 && level.time >= nextSampleTime)
        {
            ++samples;
            nextSampleTime = level.time + 500;
            Com_Printf(CON_CHANNEL_SERVER,
                "Roadkill rig animation %u: time=%d anim=%u phase=%.4f rootDelta=[%.3f %.3f %.3f] base=[%.3f %.3f %.3f] error=[%.3f %.3f %.3f].\n",
                samples, level.time, scripted->anim, XAnimGetTime(tree, scripted->anim),
                translation[0], translation[1], translation[2], scripted->axis[3][0],
                scripted->axis[3][1], scripted->axis[3][2], scripted->originError[0],
                scripted->originError[1], scripted->originError[2]);
        }
    }
    MatrixTransformVector43(translation, scripted->axis, origin);
    YawToAxis(RotationToYaw(rotation), localAxis);
    MatrixMultiply(localAxis, reinterpret_cast<const mat3x3 &>(scripted->axis), resultAxis);
    AxisToAngles(resultAxis, angles);
    AnimScripted_ReduceDelta(origin, scripted->originError, 0.25f);
    AnimScripted_ReduceAngles(angles, scripted->anglesError, ent->angleLerpRate * 0.05f);
    if (scripted->mode == 1)
    {
        const float rootHeight = origin[2];
        origin[2] += scripted->fHeightOfs;
        AnimScripted_PlantHeight(ent, origin, 18.0f, 18.0f);
        scripted->fHeightOfs = origin[2] - rootHeight;
        if (scripted->fOrientLerp >= 0.0f)
            scripted->fOrientLerp = (std::min)(scripted->fOrientLerp + 0.05f, 1.0f);
        const float slopeWeight = scripted->fOrientLerp >= 0.0f
            ? scripted->fOrientLerp : XAnimGetTime(tree, scripted->anim);
        angles[0] += scripted->fEndPitch * slopeWeight;
        angles[2] += scripted->fEndRoll * slopeWeight;
    }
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
