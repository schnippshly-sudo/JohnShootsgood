#include <universal/q_shared.h>
#include "r_model_pose.h"
#include <xanim/dobj_utils.h>
#include "r_dobj_skin.h"
#include <universal/profile.h>
#include "r_dpvs.h"
#include <cmath>

#ifdef KISAK_MP
#include <cgame_mp/cg_local_mp.h>
#include <database/db_t4_oat_adapter.h>
#elif KISAK_SP
#include <cgame/cg_pose.h>
#elif defined(KISAK_RADIANT)
#include <cgame/cg_pose.h>
#endif

// LWSS: this function basically determines the visibility (dormancy) of Entities in the worldspace. Bodies will disappear in the edges of your FOV if you fk it up. Mounted machine guns as well. Edit with care I reverted this file lol
DObjAnimMat *R_UpdateSceneEntBounds(
    GfxSceneEntity *sceneEnt,
    GfxSceneEntity **pLocalSceneEnt,
    const DObj_s **pObj,
    int waitForCullState)
{
    int boneIndex; // [esp+ECh] [ebp-268h]
    uint32_t animPartBit; // [esp+F0h] [ebp-264h]
    int boneCount; // [esp+F4h] [ebp-260h]
    XBoneInfo *boneInfoArray[DOBJ_MAX_PARTS]; // [esp+F8h] [ebp-25Ch] BYREF
    float4 minWorld; // [esp+300h] [ebp-54h]
    float4 maxWorld; // [esp+310h] [ebp-44h] BYREF
    DObjAnimMat *boneMatrix; // [esp+320h] [ebp-34h]
    int surfCount; // [esp+324h] [ebp-30h]
    int partBits[DOBJ_MAX_PART_BITS];
    const DObj_s *obj; // [esp+338h] [ebp-1Ch]
    GfxSceneEntity *localSceneEnt; // [esp+33Ch] [ebp-18h]
    uint32_t state; // [esp+340h] [ebp-14h]

    if (InterlockedCompareExchange((volatile LONG *)&sceneEnt->cull, 1, 0))
    {
        *pLocalSceneEnt = 0;
        if (waitForCullState)
        {
            do
            {
                state = sceneEnt->cull.state;
                iassert(state >= CULL_STATE_BOUNDED_PENDING);
            } while (state == CULL_STATE_BOUNDED_PENDING);
            if (state == CULL_STATE_DONE)
            {
                return 0;
            }
            else
            {
                localSceneEnt = sceneEnt;
                *pLocalSceneEnt = sceneEnt;
                obj = localSceneEnt->obj;
                *pObj = obj;
                iassert(obj);
                return I_dmaGetDObjSkel(obj);
            }
        }
        else
        {
            return 0;
        }
    }
    else
    {
        localSceneEnt = sceneEnt;
        *pLocalSceneEnt = sceneEnt;
        iassert(localSceneEnt->obj);
        obj = localSceneEnt->obj;
        *pObj = obj;
        iassert(obj);
        DObjGetSurfaceData(
            obj,
            localSceneEnt->placement.base.origin,
            localSceneEnt->placement.scale,
            localSceneEnt->cull.lods);
        if (useFastFile->current.enabled || !DObjBad(obj))
        {
            surfCount = DObjGetSurfaces(obj, partBits, localSceneEnt->cull.lods);
            if (surfCount && (boneMatrix = R_DObjCalcPose(localSceneEnt, obj, partBits)) != 0)
            {
                iassert(DObjSkelAreBonesUpToDate(obj, partBits));

                minWorld.v[0] = 131072.0;
                minWorld.v[1] = 131072.0;
                minWorld.v[2] = 131072.0;
                minWorld.v[3] = 0.0;

                maxWorld.v[0] = -131072.0;
                maxWorld.v[1] = -131072.0;
                maxWorld.v[2] = -131072.0;
                maxWorld.v[3] = 0.0;

                DObjGetBoneInfo(obj, boneInfoArray);
                boneCount = DObjNumBones(obj);
                animPartBit = 0x80000000;
                boneIndex = 0;
        bool hasAnimatedBoneBounds = false;

                while (boneIndex < boneCount)
                {
                    if ((animPartBit & partBits[boneIndex >> 5]) != 0)
                    {
                hasAnimatedBoneBounds = true;
                        DObjSkelMat boneTransform;
                        ConvertQuatToSkelMat(&boneMatrix[boneIndex], &boneTransform);
                        // The skinning matrices are camera-relative. DPVS tests world bounds.
                        Vec3Add(boneTransform.origin, scene.def.viewOffset, boneTransform.origin);

                        const XBoneInfo &bone = *boneInfoArray[boneIndex];
                        for (int worldAxis = 0; worldAxis < 3; ++worldAxis)
                        {
                            float minimum = boneTransform.origin[worldAxis];
                            float maximum = minimum;
                            for (int boneAxis = 0; boneAxis < 3; ++boneAxis)
                            {
                                const float scale = boneTransform.axis[boneAxis][worldAxis];
                                const float first = scale * bone.bounds[0][boneAxis];
                                const float second = scale * bone.bounds[1][boneAxis];
                                minimum += (std::min)(first, second);
                                maximum += (std::max)(first, second);
                            }
                            minWorld.v[worldAxis] = (std::min)(minWorld.v[worldAxis], minimum);
                            maxWorld.v[worldAxis] = (std::max)(maxWorld.v[worldAxis], maximum);
                        }
                    }
                    ++boneIndex;
                    animPartBit = (animPartBit << 31) | (animPartBit >> 1);
                }

        // An IW4 model can have renderable LOD surfaces but an empty part-bit
        // union in the CoD4 DObj adapter. In that case the loop above leaves
        // the min/max sentinels behind. DPVS treats those as a real box and
        // rejects the model before the camera visibility fallback can test
        // it. Keep the authored DObj radius as a conservative world bound.
        const bool invalidBoneBounds = !hasAnimatedBoneBounds
            || !std::isfinite(minWorld.v[0]) || !std::isfinite(minWorld.v[1]) || !std::isfinite(minWorld.v[2])
            || !std::isfinite(maxWorld.v[0]) || !std::isfinite(maxWorld.v[1]) || !std::isfinite(maxWorld.v[2])
            || minWorld.v[0] > maxWorld.v[0] || minWorld.v[1] > maxWorld.v[1] || minWorld.v[2] > maxWorld.v[2];
        if (invalidBoneBounds)
        {
            const float radius = DObjGetRadius(obj) * std::fabs(localSceneEnt->placement.scale);
            if (!std::isfinite(radius) || radius <= 0.0f)
            {
                R_SetNoDraw(sceneEnt);
                return 0;
            }
            for (int axis = 0; axis < 3; ++axis)
            {
                minWorld.v[axis] = localSceneEnt->placement.base.origin[axis] - radius;
                maxWorld.v[axis] = localSceneEnt->placement.base.origin[axis] + radius;
            }

#ifdef KISAK_MP
            if (DB_IsIW4CampaignSession() && Dvar_GetBool("iw4_campaignPlayerDiagnostics"))
            {
                static unsigned loggedRadiusFallbacks = 0;
                if (loggedRadiusFallbacks < 24)
                {
                    ++loggedRadiusFallbacks;
                    const XModel *model = DObjGetNumModels(obj) ? DObjGetModel(obj, 0) : nullptr;
                    Com_PrintWarning(CON_CHANNEL_GFX,
                        "IW4 campaign DObj %u model '%s' had no animated bone bounds; using DObj radius %.2f around [%.2f %.2f %.2f].\n",
                        localSceneEnt->entnum, model && model->name ? model->name : "<none>", radius,
                        localSceneEnt->placement.base.origin[0], localSceneEnt->placement.base.origin[1],
                        localSceneEnt->placement.base.origin[2]);
                }
            }
#endif
        }

                localSceneEnt->cull.mins[0] = minWorld.v[0];
                localSceneEnt->cull.mins[1] = minWorld.v[1];
                localSceneEnt->cull.mins[2] = minWorld.v[2];

                localSceneEnt->cull.maxs[0] = maxWorld.v[0];
                localSceneEnt->cull.maxs[1] = maxWorld.v[1];
                localSceneEnt->cull.maxs[2] = maxWorld.v[2];

                iassert(localSceneEnt->cull.state == CULL_STATE_BOUNDED_PENDING);

                localSceneEnt->cull.state = CULL_STATE_BOUNDED;
                return boneMatrix;
            }
            else
            {
                R_SetNoDraw(sceneEnt);
                return 0;
            }
        }
        else
        {
            R_SetNoDraw(sceneEnt);
            return 0;
        }
    }
}

DObjAnimMat *__cdecl R_DObjCalcPose(const GfxSceneEntity *sceneEnt, const DObj_s *obj, int *partBits)
{
    DObjAnimMat *boneMatrix;
    int completePartBits[DOBJ_MAX_PART_BITS];

    iassert(sceneEnt);
    iassert(obj);

    std::copy_n(partBits, DOBJ_MAX_PART_BITS, completePartBits);

    DObjLock((DObj_s*)obj);
    {
        PROF_SCOPED("R_DObjCalcPose");
        boneMatrix = CG_DObjCalcPose(sceneEnt->info.pose, obj, completePartBits);
    }
    DObjUnlock((DObj_s *)obj);

    return boneMatrix;
}

void __cdecl R_SetNoDraw(GfxSceneEntity *sceneEnt)
{
    if (sceneEnt->cull.state != 1)
        MyAssertHandler(
            ".\\r_model_pose.cpp",
            68,
            0,
            "%s\n\t(sceneEnt->cull.state) = %i",
            "(sceneEnt->cull.state == CULL_STATE_BOUNDED_PENDING)",
            sceneEnt->cull.state);
    sceneEnt->cull.state = 4;
}

void __cdecl R_UpdateGfxEntityBoundsCmd(GfxSceneEntity **data)
{
    const DObj_s *obj; // [esp+0h] [ebp-10h] BYREF
    GfxSceneEntity *localSceneEnt; // [esp+4h] [ebp-Ch] BYREF
    GfxSceneEntity *sceneEnt; // [esp+8h] [ebp-8h]
    GfxSceneEntity **pSceneEnt; // [esp+Ch] [ebp-4h]

    iassert( data );
    pSceneEnt = data;
    sceneEnt = *data;
    if (R_UpdateSceneEntBounds(sceneEnt, &localSceneEnt, &obj, 0))
    {
        iassert( localSceneEnt );
    }
}

