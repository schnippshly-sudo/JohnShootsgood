#ifndef KISAK_MP
#error This File is MultiPlayer Only
#endif

#include <universal/q_shared.h>
#include "cg_local_mp.h"
#include "cg_public_mp.h"

#include <aim_assist/aim_assist.h>
#include <bgame/bg_local.h>

#include <client_mp/client_mp.h>
#include <script/scr_stringlist.h>

#include <EffectsCore/fx_system.h>
#include <script/scr_const.h>
#include <gfx_d3d/r_scene.h>
#include <gfx_d3d/t5_character_scene.h>
#include <qcommon/jsg_t5_appearance.h>
#include <gfx_d3d/r_model_skin.h>
#include <xanim/xmodel.h>
#include <xanim/xmodel_surface.h>
#include <xanim/dobj.h>
#include <xanim/dobj_utils.h>
#include <xanim/xanim.h>
#include <cfloat>
#include <algorithm>
#include <vector>

static bool s_blackoutCharacterDObjLogged[MAX_LOCAL_CLIENTS][MAX_CLIENTS] = {};
static bool s_blackoutCharacterAnimationSecondSampled[MAX_LOCAL_CLIENTS][MAX_CLIENTS] = {};
static int s_blackoutCharacterAnimationFirstSampleTime[MAX_LOCAL_CLIENTS][MAX_CLIENTS] = {};
static int s_characterCompatibilityPitchBucket[MAX_LOCAL_CLIENTS][MAX_CLIENTS] = {};
static bool s_characterCompatibilityPitchBucketInitialized[MAX_LOCAL_CLIENTS][MAX_CLIENTS] = {};

static uint8_t CG_CharacterSeamBoneMask(const XModel *model, uint32_t localBone)
{
    if (!model || localBone >= model->numBones)
        return 0;
    const char *boneName = SL_ConvertToString(model->boneNames[localBone]);
    if (!I_stricmp(boneName, "j_spineupper") || !I_stricmp(boneName, "back_mid"))
        return 1u << 0;
    if (!I_stricmp(boneName, "j_spine4"))
        return 1u << 1;
    if (!I_stricmp(boneName, "j_neck") || !I_stricmp(boneName, "neck")
        || !I_stricmp(boneName, "j_head") || !I_stricmp(boneName, "head"))
        return 1u << 2;
    return 0;
}

static void CG_CollectCharacterSeamVertexMasks(const XModel *model, const XSurface *surface,
    std::vector<uint8_t> *vertexMasks)
{
    if (!model || !surface || !vertexMasks)
        return;
    vertexMasks->assign(surface->vertCount, 0);
    if (surface->deformed)
    {
        if (!surface->vertInfo.vertsBlend)
            return;
        const uint16_t *blend = surface->vertInfo.vertsBlend;
        uint32_t vertexIndex = 0;
        for (uint32_t category = 0; category < 4; ++category)
        {
            if (surface->vertInfo.vertCount[category] < 0)
                return;
            const uint32_t vertexCount = static_cast<uint32_t>(surface->vertInfo.vertCount[category]);
            const uint32_t influencesPerVertex = category + 1;
            const uint32_t wordsPerVertex = influencesPerVertex * 2 - 1;
            for (uint32_t vertex = 0; vertex < vertexCount && vertexIndex < vertexMasks->size(); ++vertex)
            {
                uint8_t mask = 0;
                for (uint32_t influence = 0; influence < influencesPerVertex; ++influence)
                {
                    const uint32_t wordIndex = influence ? 2 * influence - 1 : 0;
                    const uint16_t boneOffset = blend[wordIndex];
                    if (boneOffset % sizeof(DObjSkelMat) == 0)
                        mask |= CG_CharacterSeamBoneMask(model, boneOffset / sizeof(DObjSkelMat));
                }
                (*vertexMasks)[vertexIndex++] = mask;
                blend += wordsPerVertex;
            }
        }
        return;
    }

    uint32_t vertexIndex = 0;
    for (uint32_t listIndex = 0; listIndex < surface->vertListCount; ++listIndex)
    {
        const XRigidVertList &vertList = surface->vertList[listIndex];
        uint8_t mask = 0;
        if (vertList.boneOffset % sizeof(DObjSkelMat) == 0)
            mask = CG_CharacterSeamBoneMask(model, vertList.boneOffset / sizeof(DObjSkelMat));
        for (uint32_t vertex = 0; vertex < vertList.vertCount && vertexIndex < vertexMasks->size(); ++vertex)
            (*vertexMasks)[vertexIndex++] = mask;
    }
}

static void CG_LogBlackoutDObjGeometry(
    int localClientNum,
    int clientNum,
    DObj_s *obj,
    const cpose_t *pose,
    const char *sample)
{
    int partBits[DOBJ_MAX_PART_BITS] = {};
    DObjGetSetBones(obj, partBits);
    DObjAnimMat poseSnapshot[DOBJ_MAX_PARTS]{};
    const uint32_t poseBoneCount = DObjNumBones(obj);
    DObjAnimMat *rotTrans = nullptr;
    DObjLock(obj);
    DObjAnimMat *calculatedPose = CG_DObjCalcPose(pose, obj, partBits);
    if (calculatedPose && poseBoneCount <= ARRAY_COUNT(poseSnapshot))
    {
        memcpy(poseSnapshot, calculatedPose, poseBoneCount * sizeof(poseSnapshot[0]));
        rotTrans = poseSnapshot;
    }
    DObjUnlock(obj);

    float objMins[3] = {};
    float objMaxs[3] = {};
    DObjGetBounds(obj, objMins, objMaxs);
    Com_Printf(CON_CHANNEL_CLIENT,
        "Character geometry %s: local client %d, player %d, merged bones %u, DObj bounds min=(%.3f %.3f %.3f) max=(%.3f %.3f %.3f).\n",
        sample, localClientNum, clientNum, DObjNumBones(obj),
        objMins[0], objMins[1], objMins[2], objMaxs[0], objMaxs[1], objMaxs[2]);

    const cg_s *localCg = CG_GetLocalClientGlobals(localClientNum);
    if (localCg && localCg->nextSnap && localCg->nextSnap->ps.clientNum == clientNum)
    {
        const playerState_s &ps = localCg->nextSnap->ps;
        Com_Printf(CON_CHANNEL_CLIENT,
            "Character pose state: local client %d, player %d, sample %s, origin=(%.3f %.3f %.3f), view=(%.3f %.3f %.3f), pm_type=%d, pm_flags=0x%08X, weapon_flags=0x%08X, weapon=%u, weapon_state=%d, ads_fraction=%.3f, view_height=%.2f, third_person=%d.\n",
            localClientNum, clientNum, sample,
            ps.origin[0], ps.origin[1], ps.origin[2], ps.viewangles[0], ps.viewangles[1], ps.viewangles[2],
            ps.pm_type, static_cast<unsigned>(ps.pm_flags), static_cast<unsigned>(ps.weapFlags), ps.weapon,
            ps.weaponstate, ps.fWeaponPosFrac, ps.viewHeightCurrent, localCg->renderingThirdPerson);
    }

    if (pose->eType == ET_PLAYER)
    {
        static const char *controllerNames[6] = { "back_low", "back_mid", "back_up", "neck", "head", "pelvis" };
        for (int controllerIndex = 0; controllerIndex < 6; ++controllerIndex)
        {
            const float *angles = pose->player.control ? pose->player.control->angles[controllerIndex] : nullptr;
            Com_Printf(CON_CHANNEL_CLIENT,
                "Character player controller: local client %d, player %d, sample %s, active %d, slot %d '%s', tag %u, angles=(%.3f %.3f %.3f).\n",
                localClientNum, clientNum, sample, pose->fx.triggerTime != 0, controllerIndex,
                controllerNames[controllerIndex], pose->player.tag[controllerIndex],
                angles ? angles[0] : 0.0f, angles ? angles[1] : 0.0f, angles ? angles[2] : 0.0f);
        }
    }

    uint32_t modelBoneBase = 0;
    std::vector<float> zachBodyVertices;
    std::vector<float> zachHeadVertices;
    std::vector<int> zachBodySurfaceIndices;
    std::vector<int> zachHeadSurfaceIndices;
    std::vector<uint8_t> zachBodySeamBoneMasks;
    std::vector<uint8_t> zachHeadSeamBoneMasks;
    struct ConvertedSeamVertex
    {
        float point[3];
        int surfaceIndex;
        uint32_t vertexIndex;
    };
    std::vector<ConvertedSeamVertex> convertedTorsoVertices;
    std::vector<ConvertedSeamVertex> convertedHeadVertices;
    for (int modelIndex = 0; modelIndex < DObjGetNumModels(obj); ++modelIndex)
    {
        XModel *model = DObjGetModel(obj, modelIndex);
        if (!model)
            continue;

        float modelMins[3] = {};
        float modelMaxs[3] = {};
        XModelGetBounds(model, modelMins, modelMaxs);
        const char *parentTag = DObjGetModelParentBoneName(obj, modelIndex);
        Com_Printf(CON_CHANNEL_CLIENT,
        "Character geometry model: local client %d, player %d, model %d '%s', parent tag '%s', bones %u, roots %u, surfaces %u, LODs %d, asset-bounds min=(%.3f %.3f %.3f) max=(%.3f %.3f %.3f).\n",
            localClientNum, clientNum, modelIndex, XModelGetName(model), parentTag ? parentTag : "(none)",
            model->numBones, model->numRootBones, model->numsurfs, model->numLods,
            modelMins[0], modelMins[1], modelMins[2], modelMaxs[0], modelMaxs[1], modelMaxs[2]);

        DObjAnimMat modelPoseMats[128]{};
        uint32_t mappedBoneCount = 0;
        uint32_t orderedBoneCount = 0;
        for (unsigned int localBone = 0; localBone < model->numBones; ++localBone)
        {
            const char *boneName = SL_ConvertToString(model->boneNames[localBone]);
            const unsigned int localParent = localBone >= model->numRootBones
                ? localBone - model->parentList[localBone - model->numRootBones]
                : model->numBones;
            const char *localParentName = localParent < model->numBones
                ? SL_ConvertToString(model->boneNames[localParent]) : "(root)";
            const unsigned int parentOffset = localBone >= model->numRootBones
                ? model->parentList[localBone - model->numRootBones] : 0u;
            uint8_t mergedBone = static_cast<uint8_t>(localBone);
            const bool hasMergedBone = DObjGetModelBoneIndex(
                obj, XModelGetName(model), model->boneNames[localBone], &mergedBone) != 0
                && mergedBone < DObjNumBones(obj) && rotTrans;
            const bool modelIndexMatches = hasMergedBone && mergedBone == modelBoneBase + localBone;
            if (hasMergedBone)
            {
                modelPoseMats[localBone] = rotTrans[mergedBone];
                ++mappedBoneCount;
                if (modelIndexMatches)
                    ++orderedBoneCount;
            }

            if (I_stricmp(boneName, "tag_origin") && I_stricmp(boneName, "j_mainroot")
                && I_stricmp(boneName, "pelvis") && I_stricmp(boneName, "j_spinelower")
                && I_stricmp(boneName, "back_low") && I_stricmp(boneName, "j_spineupper")
                && I_stricmp(boneName, "back_mid") && I_stricmp(boneName, "j_spine4")
                && I_stricmp(boneName, "back_up") && I_stricmp(boneName, "j_neck")
                && I_stricmp(boneName, "neck") && I_stricmp(boneName, "j_head")
                && I_stricmp(boneName, "head"))
                continue;

            const DObjAnimMat *bind = model->baseMat ? &model->baseMat[localBone] : nullptr;
            const DObjAnimMat *animated = hasMergedBone ? &rotTrans[mergedBone] : nullptr;

            Com_Printf(CON_CHANNEL_CLIENT,
                "Character geometry bone: local client %d, player %d, model %d '%s', local %u '%s' parent %u '%s' offset %u, merged-index %s %u, ordered-map %s, bind=(%.3f %.3f %.3f), bind-quat=(%.3f %.3f %.3f %.3f), animated=(%.3f %.3f %.3f), animated-quat=(%.3f %.3f %.3f %.3f).\n",
                localClientNum, clientNum, modelIndex, XModelGetName(model), localBone, boneName,
                localParent, localParentName, parentOffset, hasMergedBone ? "valid" : "invalid", hasMergedBone ? mergedBone : 0,
                modelIndexMatches ? "valid" : "unexpected",
                bind ? bind->trans[0] : 0.0f, bind ? bind->trans[1] : 0.0f, bind ? bind->trans[2] : 0.0f,
                bind ? bind->quat[0] : 0.0f, bind ? bind->quat[1] : 0.0f,
                bind ? bind->quat[2] : 0.0f, bind ? bind->quat[3] : 0.0f,
                animated ? animated->trans[0] : 0.0f, animated ? animated->trans[1] : 0.0f,
                animated ? animated->trans[2] : 0.0f,
                animated ? animated->quat[0] : 0.0f, animated ? animated->quat[1] : 0.0f,
                animated ? animated->quat[2] : 0.0f, animated ? animated->quat[3] : 0.0f);
        }

        Com_Printf(CON_CHANNEL_CLIENT,
            "Character geometry bone map: local client %d, player %d, model %d '%s', mapped %u/%u, model-order matches %u/%u.\n",
            localClientNum, clientNum, modelIndex, XModelGetName(model), mappedBoneCount, model->numBones,
            orderedBoneCount, model->numBones);

        if (mappedBoneCount == model->numBones && orderedBoneCount == model->numBones && model->numLods > 0)
        {
            std::vector<float> *pairVertices = nullptr;
            std::vector<int> *pairSurfaceIndices = nullptr;
            std::vector<uint8_t> *pairSeamBoneMasks = nullptr;
            const char *modelName = XModelGetName(model);
            if (!I_stricmp(modelName, "body_sp_usmc_zach"))
            {
                pairVertices = &zachBodyVertices;
                pairSurfaceIndices = &zachBodySurfaceIndices;
                pairSeamBoneMasks = &zachBodySeamBoneMasks;
            }
            else if (!I_stricmp(modelName, "head_sp_usmc_zach_zach_body"))
            {
                pairVertices = &zachHeadVertices;
                pairSurfaceIndices = &zachHeadSurfaceIndices;
                pairSeamBoneMasks = &zachHeadSeamBoneMasks;
            }
            XSurface *surfaces = nullptr;
            const int surfaceCount = XModelGetSurfaces(model, &surfaces, 0);
            for (int surfaceIndex = 0; surfaceIndex < surfaceCount; ++surfaceIndex)
            {
                RSkinnedXSurfaceDiagnostics surfaceDiagnostics{};
                const uint32_t vertexCapacity = surfaces[surfaceIndex].vertCount;
                const int materialIndex = model->lodInfo[0].surfIndex + surfaceIndex;
                Material *surfaceMaterial = model->materialHandles && materialIndex >= 0 && materialIndex < model->numsurfs
                    ? model->materialHandles[materialIndex] : nullptr;
                const char *surfaceMaterialName = surfaceMaterial
                    ? Material_GetName(surfaceMaterial) : "(missing)";
                const size_t firstVertex = pairVertices ? pairVertices->size() / 3u : 0u;
                if (pairVertices)
                    pairVertices->resize(pairVertices->size() + static_cast<size_t>(vertexCapacity) * 3u);
            const bool sampleConvertedSeamVertices = !I_stricmp(XModelGetName(model), "body_complete_sp_usmc_zach_as_mp_hitbox")
                && (surfaceIndex == 0 || surfaceIndex == 6);
            std::vector<float> convertedSurfaceVertices;
            if (sampleConvertedSeamVertices)
                convertedSurfaceVertices.resize(static_cast<size_t>(vertexCapacity) * 3u);
            float *diagnosticVertices = pairVertices
                ? pairVertices->data() + firstVertex * 3u
                : sampleConvertedSeamVertices ? convertedSurfaceVertices.data() : nullptr;
            const uint32_t diagnosticVertexCapacity = pairVertices || sampleConvertedSeamVertices
                ? vertexCapacity * 3u : 0u;
            const bool skinned = R_ComputeSkinnedXSurfaceDiagnostics(
                model, &surfaces[surfaceIndex], modelPoseMats, &surfaceDiagnostics,
                diagnosticVertices, diagnosticVertexCapacity);
                if (skinned)
                {
                    if (pairSurfaceIndices)
                        pairSurfaceIndices->insert(pairSurfaceIndices->end(), vertexCapacity, surfaceIndex);
                    if (pairSeamBoneMasks)
                    {
                        std::vector<uint8_t> surfaceSeamBoneMasks;
                        CG_CollectCharacterSeamVertexMasks(model, &surfaces[surfaceIndex], &surfaceSeamBoneMasks);
                        pairSeamBoneMasks->insert(pairSeamBoneMasks->end(),
                            surfaceSeamBoneMasks.begin(), surfaceSeamBoneMasks.end());
                    }
                    if (sampleConvertedSeamVertices)
                    {
                        std::vector<uint8_t> surfaceSeamBoneMasks;
                        CG_CollectCharacterSeamVertexMasks(model, &surfaces[surfaceIndex], &surfaceSeamBoneMasks);
                        const uint8_t torsoMask = (1u << 0) | (1u << 1);
                        const uint8_t headMask = (1u << 2);
                        for (uint32_t vertex = 0; vertex < vertexCapacity && vertex < surfaceSeamBoneMasks.size(); ++vertex)
                        {
                            const float *point = &convertedSurfaceVertices[vertex * 3u];
                            if (!std::isfinite(point[0]) || !std::isfinite(point[1]) || !std::isfinite(point[2]))
                                continue;
                            if (surfaceIndex == 0 && (surfaceSeamBoneMasks[vertex] & torsoMask) && point[2] >= 38.0f)
                                convertedTorsoVertices.push_back({ { point[0], point[1], point[2] }, surfaceIndex, vertex });
                            else if (surfaceIndex == 6 && (surfaceSeamBoneMasks[vertex] & headMask))
                                convertedHeadVertices.push_back({ { point[0], point[1], point[2] }, surfaceIndex, vertex });
                        }
                    }
                    Com_Printf(CON_CHANNEL_CLIENT,
                        "Character transformed surface: local client %d, player %d, model %d '%s', LOD 0 surface %d material '%s', mode %s, triangles %u, vertices %u, skin-map valid, influences %u invalid %u, nonfinite %u, root-space min=(%.3f %.3f %.3f) max=(%.3f %.3f %.3f), samples=(%.3f %.3f %.3f);(%.3f %.3f %.3f);(%.3f %.3f %.3f).\n",
                        localClientNum, clientNum, modelIndex, XModelGetName(model), surfaceIndex, surfaceMaterialName,
                        surfaces[surfaceIndex].deformed ? "blended" : "rigid", surfaces[surfaceIndex].triCount,
                        surfaceDiagnostics.vertexCount, surfaceDiagnostics.influenceCount,
                        surfaceDiagnostics.invalidInfluenceCount, surfaceDiagnostics.nonFiniteVertexCount,
                        surfaceDiagnostics.mins[0], surfaceDiagnostics.mins[1], surfaceDiagnostics.mins[2],
                        surfaceDiagnostics.maxs[0], surfaceDiagnostics.maxs[1], surfaceDiagnostics.maxs[2],
                        surfaceDiagnostics.sampleVertices[0][0], surfaceDiagnostics.sampleVertices[0][1],
                        surfaceDiagnostics.sampleVertices[0][2], surfaceDiagnostics.sampleVertices[1][0],
                        surfaceDiagnostics.sampleVertices[1][1], surfaceDiagnostics.sampleVertices[1][2],
                        surfaceDiagnostics.sampleVertices[2][0], surfaceDiagnostics.sampleVertices[2][1],
                        surfaceDiagnostics.sampleVertices[2][2]);
                    if (!I_stricmp(XModelGetName(model), "body_complete_sp_usmc_zach_as_mp_hitbox"))
                    {
                        for (unsigned int localBone = 0; localBone < model->numBones; ++localBone)
                        {
                            const char *boneName = SL_ConvertToString(model->boneNames[localBone]);
                            if (!I_stricmp(boneName, "pelvis") || !I_stricmp(boneName, "j_mainroot")
                                || !I_stricmp(boneName, "back_low") || !I_stricmp(boneName, "j_spinelower")
                                || !I_stricmp(boneName, "back_mid") || !I_stricmp(boneName, "back_up")
                                || !I_stricmp(boneName, "j_spineupper")
                                || !I_stricmp(boneName, "neck") || !I_stricmp(boneName, "head")
                                || !I_stricmp(boneName, "j_spine4") || !I_stricmp(boneName, "j_neck")
                                || !I_stricmp(boneName, "j_head"))
                            {
                                Com_Printf(CON_CHANNEL_CLIENT,
                                    "Character surface bone-use: model '%s', LOD 0 surface %d bone %u '%s', compiled influences %u.\n",
                                    XModelGetName(model), surfaceIndex, localBone, boneName,
                                    surfaceDiagnostics.boneInfluenceCounts[localBone]);
                            }
                        }
                    }
                }
                else
                {
                    if (pairVertices)
                        pairVertices->resize(firstVertex * 3u);
                    if (pairSurfaceIndices)
                        pairSurfaceIndices->resize(firstVertex);
                    if (pairSeamBoneMasks)
                        pairSeamBoneMasks->resize(firstVertex);
                    Com_Printf(CON_CHANNEL_CLIENT,
                        "Character transformed surface: local client %d, player %d, model %d '%s', LOD 0 surface %d material '%s', mode %s, triangles %u, vertices %u, skin-map invalid, influences %u invalid %u, nonfinite %u.\n",
                        localClientNum, clientNum, modelIndex, XModelGetName(model), surfaceIndex, surfaceMaterialName,
                        surfaces[surfaceIndex].deformed ? "blended" : "rigid", surfaces[surfaceIndex].triCount,
                        surfaceDiagnostics.vertexCount, surfaceDiagnostics.influenceCount,
                        surfaceDiagnostics.invalidInfluenceCount, surfaceDiagnostics.nonFiniteVertexCount);
                }
            }
            if (pairVertices && !pairVertices->empty())
            {
                const DObjAnimMat &modelRootPose = modelPoseMats[0];
                for (size_t vertex = 0; vertex < pairVertices->size() / 3u; ++vertex)
                {
                    float local[3] = {
                        (*pairVertices)[vertex * 3u + 0u],
                        (*pairVertices)[vertex * 3u + 1u],
                        (*pairVertices)[vertex * 3u + 2u] };
                    float entitySpace[3];
                    MatrixTransformVectorQuatTrans(local, &modelRootPose, entitySpace);
                    (*pairVertices)[vertex * 3u + 0u] = entitySpace[0];
                    (*pairVertices)[vertex * 3u + 1u] = entitySpace[1];
                    (*pairVertices)[vertex * 3u + 2u] = entitySpace[2];
                }
            }
        }
        modelBoneBase += model->numBones;
    }

    if (!convertedTorsoVertices.empty() && !convertedHeadVertices.empty())
    {
        float closestDistanceSquared = FLT_MAX;
        size_t closestTorso = 0;
        size_t closestHead = 0;
        for (size_t torsoIndex = 0; torsoIndex < convertedTorsoVertices.size(); ++torsoIndex)
        {
            const float *torso = convertedTorsoVertices[torsoIndex].point;
            for (size_t headIndex = 0; headIndex < convertedHeadVertices.size(); ++headIndex)
            {
                const float *head = convertedHeadVertices[headIndex].point;
                const float dx = torso[0] - head[0];
                const float dy = torso[1] - head[1];
                const float dz = torso[2] - head[2];
                const float distanceSquared = dx * dx + dy * dy + dz * dz;
                if (std::isfinite(distanceSquared) && distanceSquared < closestDistanceSquared)
                {
                    closestDistanceSquared = distanceSquared;
                    closestTorso = torsoIndex;
                    closestHead = headIndex;
                }
            }
        }
        if (closestDistanceSquared < FLT_MAX)
        {
            const ConvertedSeamVertex &torso = convertedTorsoVertices[closestTorso];
            const ConvertedSeamVertex &head = convertedHeadVertices[closestHead];
            Com_Printf(CON_CHANNEL_CLIENT,
                "Character converted torso/head proximity: local client %d, player %d, sample %s, torso candidates %u, head candidates %u, closest weighted-vertex distance %.4f model units, torso surface %d vertex %u point=(%.3f %.3f %.3f), head surface %d vertex %u point=(%.3f %.3f %.3f). This is a proximity diagnostic, not a mesh-seam closure proof.\n",
                localClientNum, clientNum, sample,
                static_cast<unsigned>(convertedTorsoVertices.size()), static_cast<unsigned>(convertedHeadVertices.size()),
                std::sqrt(closestDistanceSquared), torso.surfaceIndex, torso.vertexIndex,
                torso.point[0], torso.point[1], torso.point[2], head.surfaceIndex, head.vertexIndex,
                head.point[0], head.point[1], head.point[2]);
        }
    }

    if (!zachBodyVertices.empty() && !zachHeadVertices.empty())
    {
        float closestDistanceSquared = FLT_MAX;
        size_t closestBodyVertex = 0;
        size_t closestHeadVertex = 0;
        uint32_t seamBodyVertexCount = 0;
        uint32_t seamHeadVertexCount = 0;
        for (size_t headVertex = 0; headVertex < zachHeadVertices.size() / 3u; ++headVertex)
        {
            if (headVertex < zachHeadSeamBoneMasks.size()
                && (zachHeadSeamBoneMasks[headVertex] & ((1u << 1) | (1u << 2)))
                && zachHeadSurfaceIndices[headVertex] < 3)
                ++seamHeadVertexCount;
        }
        for (size_t bodyVertex = 0; bodyVertex < zachBodyVertices.size() / 3u; ++bodyVertex)
        {
            if (bodyVertex >= zachBodySeamBoneMasks.size()
                || !(zachBodySeamBoneMasks[bodyVertex] & ((1u << 0) | (1u << 1))))
                continue;
            ++seamBodyVertexCount;
            const float bx = zachBodyVertices[bodyVertex * 3u + 0u];
            const float by = zachBodyVertices[bodyVertex * 3u + 1u];
            const float bz = zachBodyVertices[bodyVertex * 3u + 2u];
            for (size_t headVertex = 0; headVertex < zachHeadVertices.size() / 3u; ++headVertex)
            {
                if (headVertex >= zachHeadSeamBoneMasks.size()
                    || !(zachHeadSeamBoneMasks[headVertex] & ((1u << 1) | (1u << 2)))
                    || zachHeadSurfaceIndices[headVertex] >= 3)
                    continue;
                const float dx = bx - zachHeadVertices[headVertex * 3u + 0u];
                const float dy = by - zachHeadVertices[headVertex * 3u + 1u];
                const float dz = bz - zachHeadVertices[headVertex * 3u + 2u];
                const float distanceSquared = dx * dx + dy * dy + dz * dz;
                if (std::isfinite(distanceSquared) && distanceSquared < closestDistanceSquared)
                {
                    closestDistanceSquared = distanceSquared;
                    closestBodyVertex = bodyVertex;
                    closestHeadVertex = headVertex;
                }
            }
        }
        Com_Printf(CON_CHANNEL_CLIENT,
            "Character Zach split seam candidates: local client %d, player %d, sample %s, body j_spineupper/j_spine4 vertices %u, head j_spine4/j_neck vertices %u, closest pair distance %.4f, body surface %d vertex %u point=(%.3f %.3f %.3f), head surface %d vertex %u point=(%.3f %.3f %.3f).\n",
            localClientNum, clientNum, sample,
            seamBodyVertexCount, seamHeadVertexCount,
            std::sqrt(closestDistanceSquared),
            zachBodySurfaceIndices[closestBodyVertex], static_cast<unsigned>(closestBodyVertex),
            zachBodyVertices[closestBodyVertex * 3u + 0u],
            zachBodyVertices[closestBodyVertex * 3u + 1u],
            zachBodyVertices[closestBodyVertex * 3u + 2u],
            zachHeadSurfaceIndices[closestHeadVertex], static_cast<unsigned>(closestHeadVertex),
            zachHeadVertices[closestHeadVertex * 3u + 0u],
            zachHeadVertices[closestHeadVertex * 3u + 1u],
            zachHeadVertices[closestHeadVertex * 3u + 2u]);
    }
}

void __cdecl CG_AddAllPlayerSpriteDrawSurfs(int32_t localClientNum)
{
    int32_t entityIndex; // [esp+0h] [ebp-14h]
    centity_s *cent; // [esp+8h] [ebp-Ch]
    snapshot_s *nextSnap; // [esp+Ch] [ebp-8h]

    nextSnap = CG_GetLocalClientGlobals(localClientNum)->nextSnap;
    for (entityIndex = 0; entityIndex < nextSnap->numEntities; ++entityIndex)
    {
        cent = CG_GetEntity(localClientNum, nextSnap->entities[entityIndex].number);
        if (cent->nextState.eType == ET_PLAYER)
            CG_AddPlayerSpriteDrawSurfs(localClientNum, cent);
    }
}

void __cdecl CG_AddPlayerSpriteDrawSurfs(int32_t localClientNum, const centity_s *cent)
{
    team_t iClientTeam; // [esp+10h] [ebp-18h]
    int32_t secondaryHeight; // [esp+14h] [ebp-14h]
    Material *hMaterial; // [esp+18h] [ebp-10h]
    team_t iTeam; // [esp+1Ch] [ebp-Ch]
    playerState_s *ps; // [esp+20h] [ebp-8h]
    const char *pszIcon; // [esp+24h] [ebp-4h]
    cg_s *cgameGlob;

    cgameGlob = CG_GetLocalClientGlobals(localClientNum);
    bcassert(cent->nextState.clientNum, MAX_CLIENTS);

    if (cgameGlob->bgs.clientinfo[cent->nextState.clientNum].infoValid)
    {
        bcassert(cent->nextState.clientNum, MAX_CLIENTS);
        iTeam = cgameGlob->bgs.clientinfo[cent->nextState.clientNum].team;
        ps = &cgameGlob->nextSnap->ps;
        bcassert(ps->clientNum, MAX_CLIENTS);
        if (cgameGlob->bgs.clientinfo[ps->clientNum].infoValid)
        {
            iClientTeam = cgameGlob->bgs.clientinfo[ps->clientNum].team;
            secondaryHeight = 0;
            if (cent->nextState.iHeadIcon
                && (cent->nextState.iHeadIconTeam == TEAM_FREE
                    || iClientTeam == TEAM_SPECTATOR
                    || cent->nextState.iHeadIconTeam == iClientTeam))
            {
                pszIcon = CL_GetConfigString(localClientNum, cent->nextState.iHeadIcon + CS_HEAD_ICONS - 1);
                hMaterial = Material_RegisterHandle(pszIcon, IMAGE_TRACK_HUD);
                if (hMaterial)
                {
                    CG_AddPlayerSpriteDrawSurf(
                        localClientNum,
                        cent,
                        hMaterial,
                        cg_scriptIconSize->current.value,
                        0,
                        cg_constantSizeHeadIcons->current.enabled);
                    secondaryHeight = (int)cg_scriptIconSize->current.value + 16;
                }
            }
            if (cent->nextState.number == cgameGlob->clientNum && cgameGlob->inKillCam)
            {
                CG_AddPlayerSpriteDrawSurf(
                    localClientNum,
                    cent,
                    cgMedia.youInKillCamMaterial,
                    cg_youInKillCamSize->current.value,
                    secondaryHeight,
                    1);
            }
            else if ((cent->nextState.lerp.eFlags & 0x80) != 0)
            {
                CG_AddPlayerSpriteDrawSurf(
                    localClientNum,
                    cent,
                    cgMedia.connectionMaterial,
                    cg_connectionIconSize->current.value,
                    secondaryHeight,
                    0);
            }
            else if ((iTeam == iClientTeam || iClientTeam == TEAM_SPECTATOR) && (cent->nextState.lerp.eFlags & 0x200000) != 0)
            {
                CG_AddPlayerSpriteDrawSurf(
                    localClientNum,
                    cent,
                    cgMedia.balloonMaterial,
                    cg_voiceIconSize->current.value,
                    secondaryHeight - 5,
                    0);
            }
        }
    }
}

void  CG_AddPlayerSpriteDrawSurf(
    int32_t localClientNum,
    const centity_s *cent,
    Material *material,
    float additionalRadiusSize,
    int32_t height,
    bool fixedScreenSize)
{
    int32_t flags;
    float radius;
    float position[3];

    iassert(additionalRadiusSize >= 0);
    iassert(cg_headIconMinScreenRadius);

    iassert(localClientNum >= 0 && localClientNum < MAX_LOCAL_CLIENTS);

    snapshot_s *nextSnap = CG_GetLocalClientGlobals(localClientNum)->nextSnap;

    bool isNotVisible = (nextSnap->ps.otherFlags & 6) != 0 && cent->nextState.number == nextSnap->ps.clientNum;

    if (!isNotVisible || CG_GetLocalClientGlobals(localClientNum)->renderingThirdPerson)
    {
        if (fixedScreenSize)
        {
            flags = 3;
            radius = (additionalRadiusSize + 10.0) * 0.0043f;
        }
        else
        {
            flags = 0;
            radius = additionalRadiusSize + 10.0;
        }

        DObj_s *dobj = Com_GetClientDObj(cent->nextState.number, localClientNum);
        if (dobj  && CG_DObjGetWorldTagPos(&cent->pose, dobj, scr_const.j_head, position))
        {
            position[2] = (float)height + 21.0f + position[2];
        }
        else
        {
            position[0] = cent->pose.origin[0];
            position[1] = cent->pose.origin[1];
            position[2] = cent->pose.origin[2];
            position[2] = (float)height + 82.0f + position[2];
        }

        FxSprite sprite;
        sprite.pos[0] = position[0];
        sprite.pos[1] = position[1];
        sprite.pos[2] = position[2];
        sprite.rgbaColor[0] = 0xFF;
        sprite.rgbaColor[1] = 0xFF;
        sprite.rgbaColor[2] = 0xFF;
        sprite.rgbaColor[3] = 0xFF;

        sprite.material = material;
        sprite.radius = radius;
        sprite.minScreenRadius = cg_headIconMinScreenRadius->current.value;
        sprite.flags = flags;

        iassert(cg_headIconMinScreenRadius);

        FX_SpriteAdd(&sprite);
    }
}

void __cdecl CG_Player(int32_t localClientNum, centity_s *cent)
{
    static bool t4WeaponRenderLogged[MAX_CLIENTS] = {};
    double v2; // st7
    bool v3; // [esp+4h] [ebp-50h]
    snapshot_s *nextSnap; // [esp+10h] [ebp-44h]
    GfxScaledPlacement placement; // [esp+14h] [ebp-40h] BYREF
    DObj_s *obj; // [esp+34h] [ebp-20h]
    cg_s *cgameGlob; // [esp+38h] [ebp-1Ch]
    int32_t iClientNum; // [esp+3Ch] [ebp-18h]
    entityState_s *p_nextState; // [esp+40h] [ebp-14h]
    clientInfo_t *ci; // [esp+44h] [ebp-10h]
    float lightingOrigin[3]; // [esp+48h] [ebp-Ch] BYREF

    p_nextState = &cent->nextState;
    if ((cent->nextState.lerp.eFlags & 0x20) == 0 && (p_nextState->lerp.eFlags & 0x20000) == 0)
    {
        cgameGlob = CG_GetLocalClientGlobals(localClientNum);
        nextSnap = cgameGlob->nextSnap;
        v3 = (nextSnap->ps.otherFlags & 6) != 0 && p_nextState->number == nextSnap->ps.clientNum;
        if (!v3 || cgameGlob->renderingThirdPerson)
        {
#if defined(KISAK_UNIFIED_T5_PROVIDER) && defined(KISAK_UNIFIED_RUNTIME)
            if(JSG_IsT5Appearance(p_nextState->lerp.u.player.jsgCharacter))
            {
                T5CharacterFrame frame{};
                frame.entity=p_nextState->number;
                frame.time=cgameGlob->time;
                frame.appearance=p_nextState->lerp.u.player.jsgCharacter;
                memcpy(frame.origin,cent->pose.origin,sizeof(frame.origin));
                memcpy(frame.angles,cent->pose.angles,sizeof(frame.angles));
                frame.crouched=(p_nextState->lerp.eFlags&4)!=0;
                frame.aiming=(p_nextState->lerp.eFlags&0x40000)!=0;
                frame.airborne=p_nextState->groundEntityNum==ENTITYNUM_NONE;
                if(p_nextState->weapon>0 && p_nextState->weapon<BG_GetNumWeapons())
                {
                    const auto *weapon=BG_GetWeaponDef(p_nextState->weapon);
                    if(weapon && weapon->szInternalName && !strncmp(weapon->szInternalName,"t5:",3))
                        I_strncpyz(frame.weaponName,weapon->szInternalName+3,sizeof(frame.weaponName));
                }
                R_QueueT5Character(localClientNum,frame);
                return;
            }
#endif
            iClientNum = p_nextState->clientNum;
            iassert((unsigned)p_nextState->clientNum < ARRAY_COUNT(cgameGlob->bgs.clientinfo));
            obj = Com_GetClientDObj(p_nextState->number, localClientNum);
            if (obj)
            {
                bcassert(iClientNum, MAX_CLIENTS);
                ci = &cgameGlob->bgs.clientinfo[iClientNum];
                // Server frames may clear the shared BGS pointer between
                // snapshot processing and the client entity render pass.
                bgs = &cgameGlob->bgs;
                BG_PlayerAnimation(localClientNum, p_nextState, ci);
                const int32_t diagnosticClientNum = p_nextState->clientNum;
                const bool blackoutCharacterDiagnosticsEnabled = Dvar_GetBool("iw3_blackoutCharacterDiagnostics")
                    && (!I_stricmp(Dvar_GetString("mapname"), "blackout")
                        || !I_stricmp(Dvar_GetString("mapname"), "killhouse"));
                const bool compatibilityCharacterDiagnosticsEnabled = Dvar_GetBool("iw3_characterCompatibilityDiagnostics")
                    && !I_stricmp(Dvar_GetString("mapname"), "bog_b");
                const bool campaignCharacterDiagnosticsEnabled = (blackoutCharacterDiagnosticsEnabled
                    || compatibilityCharacterDiagnosticsEnabled)
                    && localClientNum >= 0 && localClientNum < MAX_LOCAL_CLIENTS
                    && diagnosticClientNum >= 0 && diagnosticClientNum < MAX_CLIENTS;
                if (!campaignCharacterDiagnosticsEnabled
                    && localClientNum >= 0 && localClientNum < MAX_LOCAL_CLIENTS
                    && diagnosticClientNum >= 0 && diagnosticClientNum < MAX_CLIENTS)
                {
                    s_blackoutCharacterDObjLogged[localClientNum][diagnosticClientNum] = false;
                    s_blackoutCharacterAnimationSecondSampled[localClientNum][diagnosticClientNum] = false;
                    s_characterCompatibilityPitchBucketInitialized[localClientNum][diagnosticClientNum] = false;
                }
                if ((p_nextState->lerp.eFlags & 0x300) != 0)
                    CG_PlayerTurretPositionAndBlend(localClientNum, cent);
                CG_Player_PreControllers(obj, cent);
                if (campaignCharacterDiagnosticsEnabled && compatibilityCharacterDiagnosticsEnabled
                    && diagnosticClientNum == nextSnap->ps.clientNum)
                {
                    const float pitch = AngleNormalize180(nextSnap->ps.viewangles[0]);
                    const int pitchBucket = static_cast<int>(std::floor(pitch / 10.0f + 0.5f));
                    const bool firstPitchSample = !s_characterCompatibilityPitchBucketInitialized[localClientNum][diagnosticClientNum];
                    if (firstPitchSample || pitchBucket != s_characterCompatibilityPitchBucket[localClientNum][diagnosticClientNum])
                    {
                        char sample[64];
                        Com_sprintf(sample, sizeof(sample), "pitch bucket %d (%+.1f deg)", pitchBucket * 10, pitch);
                        CG_LogBlackoutDObjGeometry(localClientNum, diagnosticClientNum, obj, &cent->pose, sample);
                        s_characterCompatibilityPitchBucket[localClientNum][diagnosticClientNum] = pitchBucket;
                        s_characterCompatibilityPitchBucketInitialized[localClientNum][diagnosticClientNum] = true;
                        s_blackoutCharacterDObjLogged[localClientNum][diagnosticClientNum] = true;
                        s_blackoutCharacterAnimationSecondSampled[localClientNum][diagnosticClientNum] = true;
                    }
                }
                else if (campaignCharacterDiagnosticsEnabled && blackoutCharacterDiagnosticsEnabled)
                {
                    if (!s_blackoutCharacterDObjLogged[localClientNum][diagnosticClientNum])
                    {
                        Com_Printf(CON_CHANNEL_CLIENT,
                            "Character third-person player DObj: local client %d, entity %u/client %d, models %d, animation tree %s.\n",
                            localClientNum, p_nextState->number, diagnosticClientNum,
                            DObjGetNumModels(obj), DObjGetTree(obj) ? "present" : "missing");
                        for (int modelIndex = 0; modelIndex < DObjGetNumModels(obj); ++modelIndex)
                        {
                            XModel *model = DObjGetModel(obj, modelIndex);
                            Com_Printf(CON_CHANNEL_CLIENT,
                                "Character third-person player model: local client %d, client %d, DObj model %d '%s', bones %u.\n",
                                localClientNum, diagnosticClientNum, modelIndex,
                                model ? XModelGetName(model) : "(none)", model ? model->numBones : 0);
                        }
                        if (DObjGetTree(obj))
                        {
                            char animBuffer[2048] = {};
                            DObjDisplayAnimToBuffer(obj, "Character third-person player animation sample 1:\n",
                                animBuffer, sizeof(animBuffer));
                            Com_Printf(CON_CHANNEL_CLIENT, "%s\n", animBuffer);
                        }
                        CG_LogBlackoutDObjGeometry(localClientNum, diagnosticClientNum, obj, &cent->pose, "sample 1");
                        s_blackoutCharacterDObjLogged[localClientNum][diagnosticClientNum] = true;
                        s_blackoutCharacterAnimationFirstSampleTime[localClientNum][diagnosticClientNum] = cgameGlob->time;
                    }
                    else if (!s_blackoutCharacterAnimationSecondSampled[localClientNum][diagnosticClientNum]
                        && cgameGlob->time - s_blackoutCharacterAnimationFirstSampleTime[localClientNum][diagnosticClientNum] >= 1000
                        && DObjGetTree(obj))
                    {
                        char animBuffer[2048] = {};
                        DObjDisplayAnimToBuffer(obj, "Character third-person player animation sample 2 (one second later):\n",
                            animBuffer, sizeof(animBuffer));
                        Com_Printf(CON_CHANNEL_CLIENT, "%s\n", animBuffer);
                        CG_LogBlackoutDObjGeometry(localClientNum, diagnosticClientNum, obj, &cent->pose, "sample 2");
                        s_blackoutCharacterAnimationSecondSampled[localClientNum][diagnosticClientNum] = true;
                    }
                }
                KISAK_NULLSUB();
                CG_UpdateWeaponVisibility(localClientNum, cent);
                if (iClientNum > 0 && iClientNum < MAX_CLIENTS && !t4WeaponRenderLogged[iClientNum]
                    && (p_nextState->weapon || ci->iDObjWeapon))
                {
                    WeaponDef *weaponDef = ci->iDObjWeapon ? BG_GetWeaponDef(ci->iDObjWeapon) : nullptr;
                    XModel *worldModel = CG_GetPlayerWeaponWorldModel(ci);
                    Com_Printf(CON_CHANNEL_CLIENT,
                        "Player weapon render state: entity %u client %u state weapon %u/model %u, client weapon %u/model %u, hidden %u, DObj models %u, world model '%s'.\n",
                        p_nextState->number, p_nextState->clientNum, p_nextState->weapon, p_nextState->weaponModel,
                        ci->iDObjWeapon, ci->weaponModel, ci->hideWeapon, obj->numModels,
                        worldModel ? XModelGetName(worldModel) : "(none)");
                    t4WeaponRenderLogged[iClientNum] = true;
                }
                lightingOrigin[0] = cent->pose.origin[0];
                lightingOrigin[1] = cent->pose.origin[1];
                lightingOrigin[2] = cent->pose.origin[2];
                if ((p_nextState->lerp.eFlags & 8) != 0)
                {
                    lightingOrigin[2] = lightingOrigin[2] + 12.0;
                }
                else
                {
                    if ((p_nextState->lerp.eFlags & 4) != 0)
                        v2 = lightingOrigin[2] + 20.0;
                    else
                        v2 = lightingOrigin[2] + 32.0;
                    lightingOrigin[2] = v2;
                }
                R_AddDObjToScene(obj, &cent->pose, p_nextState->number, 4u, lightingOrigin, 0.0);
                if ((p_nextState->lerp.eFlags & 0x20000) == 0)
                {
                    placement.base.origin[0] = cent->pose.origin[0];
                    placement.base.origin[1] = cent->pose.origin[1];
                    placement.base.origin[2] = cent->pose.origin[2];
                    AnglesToQuat(cent->pose.angles, placement.base.quat);
                    placement.scale = 1.0;
                    CG_AddPlayerWeapon(localClientNum, &placement, 0, cent, 1);
                    if (cent->nextValid && cgameGlob->predictedPlayerState.clientNum != cent->nextState.number)
                        AimTarget_ProcessEntity(localClientNum, cent);
                }
            }
        }
    }
}
void __cdecl CG_PlayerTurretPositionAndBlend(int32_t localClientNum, centity_s *cent)
{
    int32_t v4; // eax
    double v5; // st7
    float v6; // [esp+18h] [ebp-1ACh]
    float v7; // [esp+1Ch] [ebp-1A8h]
    float goalWeight; // [esp+20h] [ebp-1A4h]
    float fHeightRatio; // [esp+4Ch] [ebp-178h]
    uint32_t iPrevBlend; // [esp+50h] [ebp-174h]
    float fPrevTransZ; // [esp+54h] [ebp-170h]
    DObj_s *obj; // [esp+58h] [ebp-16Ch]
    int32_t numVertChildren; // [esp+5Ch] [ebp-168h]
    DObj_s *turretObj; // [esp+60h] [ebp-164h]
    float trans2[3]; // [esp+68h] [ebp-15Ch] BYREF
    float yaw; // [esp+74h] [ebp-150h]
    float trans[3]; // [esp+78h] [ebp-14Ch] BYREF
    float tagOrigin[3]; // [esp+84h] [ebp-140h] BYREF
    float start[3]; // [esp+90h] [ebp-134h] BYREF
    float end[3]; // [esp+9Ch] [ebp-128h] BYREF
    int32_t iBlend; // [esp+A8h] [ebp-11Ch]
    uint32_t heightAnim; // [esp+ACh] [ebp-118h]
    float fDelta; // [esp+B0h] [ebp-114h]
    float fPrevBlend; // [esp+B4h] [ebp-110h]
    float rot[2]; // [esp+B8h] [ebp-10Ch] BYREF
    float tagAxis[3][3]; // [esp+C0h] [ebp-104h] BYREF
    uint32_t leafAnim1; // [esp+E4h] [ebp-E0h]
    trace_t trace; // [esp+E8h] [ebp-DCh] BYREF
    float endpos[3]; // [esp+114h] [ebp-B0h] BYREF
    int32_t numHorChildren; // [esp+120h] [ebp-A4h]
    const clientInfo_t *ci; // [esp+124h] [ebp-A0h]
    float tagHeight; // [esp+128h] [ebp-9Ch]
    int32_t i; // [esp+12Ch] [ebp-98h]
    uint32_t baseAnim; // [esp+130h] [ebp-94h]
    int32_t clientNum; // [esp+134h] [ebp-90h]
    const centity_s *pTurretCEnt; // [esp+138h] [ebp-8Ch]
    const lerpFrame_t *pLerpAnim; // [esp+13Ch] [ebp-88h]
    const WeaponDef *weapDef; // [esp+140h] [ebp-84h]
    float fBlend; // [esp+144h] [ebp-80h]
    float axis[4][3]; // [esp+148h] [ebp-7Ch] BYREF
    XAnimTree_s *pAnimTree; // [esp+178h] [ebp-4Ch]
    XAnim_s *pXAnims; // [esp+17Ch] [ebp-48h]
    uint32_t leafAnim2; // [esp+180h] [ebp-44h]
    float localYaw; // [esp+184h] [ebp-40h]
    float turretAxis[4][3]; // [esp+188h] [ebp-3Ch] BYREF
    float vDelta[3]; // [esp+1B8h] [ebp-Ch] BYREF
    cg_s *cgameGlob;

    if (cent->nextState.otherEntityNum >= 64 && cent->nextState.otherEntityNum != ENTITYNUM_NONE)
    {
        cgameGlob = CG_GetLocalClientGlobals(localClientNum);
        clientNum = cent->nextState.clientNum;
        bcassert(clientNum, MAX_CLIENTS);
        ci = &cgameGlob->bgs.clientinfo[clientNum];
        if (ci->infoValid)
        {
            pLerpAnim = &ci->legs;
            if (ci->legs.animationNumber)
            {
                if (pLerpAnim->animation)
                {
                    if ((pLerpAnim->animation->flags & 4) != 0)
                    {
                        pTurretCEnt = CG_GetEntity(localClientNum, cent->nextState.otherEntityNum);
                        if (pTurretCEnt->nextValid)
                        {
                            turretObj = Com_GetClientDObj(pTurretCEnt->nextState.number, localClientNum);
                            if (turretObj)
                            {
                                obj = Com_GetClientDObj(cent->nextState.number, localClientNum);
                                if (obj)
                                {
                                    if (CG_DObjGetWorldTagMatrix(&pTurretCEnt->pose, turretObj, scr_const.tag_weapon, tagAxis, tagOrigin))
                                    {
                                        if (cgameGlob->frametime)
                                        {
                                            iassert(pTurretCEnt->nextState.weapon);
                                            weapDef = BG_GetWeaponDef(pTurretCEnt->nextState.weapon);
                                            iassert(weapDef->weapClass == WEAPCLASS_TURRET);
                                            iassert(weapDef->fAnimHorRotateInc);
                                            pAnimTree = ci->pXAnimTree;
                                            pXAnims = cgameGlob->bgs.animScriptData.animTree.anims;
                                            baseAnim = pLerpAnim->animationNumber & 0xFFFFFDFF;
                                            yaw = vectosignedyaw(tagAxis[0]);
                                            localYaw = AngleDelta(yaw, pTurretCEnt->pose.angles[1]);
                                            AnglesToAxis(pTurretCEnt->pose.angles, turretAxis);
                                            turretAxis[3][0] = pTurretCEnt->pose.origin[0];
                                            turretAxis[3][1] = pTurretCEnt->pose.origin[1];
                                            turretAxis[3][2] = pTurretCEnt->pose.origin[2];
                                            Vec3Sub(cent->pose.origin, turretAxis[3], vDelta);
                                            tagHeight = Vec3Dot(vDelta, turretAxis[2]);
                                            fDelta = tagHeight - (tagOrigin[2] - turretAxis[3][2]);
                                            numVertChildren = XAnimGetNumChildren(pXAnims, baseAnim);
                                            fPrevTransZ = 0.0;
                                            fPrevBlend = 0.0;
                                            iPrevBlend = 0;
                                            leafAnim2 = 0;
                                            if (!numVertChildren)
                                            {
                                                Com_Error(ERR_DROP, "Player anim %s has no children.", XAnimGetAnimDebugName(pXAnims, baseAnim));
                                            }
                                            i = 0;
                                            do
                                            {
                                                heightAnim = XAnimGetChildAt(pXAnims, baseAnim, numVertChildren - 1 - i);
                                                numHorChildren = XAnimGetNumChildren(pXAnims, heightAnim);
                                                if (!numHorChildren)
                                                {
                                                    Com_Error(ERR_DROP, "Player anim %s has no children.", XAnimGetAnimDebugName(pXAnims, heightAnim));
                                                }
                                                fBlend = numHorChildren * 0.5 + localYaw / weapDef->fAnimHorRotateInc;
                                                if (fBlend >= 0.0)
                                                {
                                                    if (fBlend >= (numHorChildren - 1))
                                                        fBlend = (numHorChildren - 1);
                                                }
                                                else
                                                {
                                                    fBlend = 0.0;
                                                }
                                                v4 = fBlend;
                                                iBlend = v4;
                                                fBlend = fBlend - v4;
                                                leafAnim1 = XAnimGetChildAt(pXAnims, heightAnim, v4);
                                                XAnimGetAbsDelta(pXAnims, leafAnim1, rot, trans, 0.0);
                                                if (fBlend != 0.0)
                                                {
                                                    leafAnim2 = XAnimGetChildAt(pXAnims, heightAnim, iBlend + 1);
                                                    XAnimGetAbsDelta(pXAnims, leafAnim2, rot, trans2, 0.0);
                                                    Vec3Lerp(trans, trans2, fBlend, trans);
                                                }
                                                if (fDelta <= trans[2])
                                                    break;
                                                fPrevTransZ = trans[2];
                                                iPrevBlend = iBlend;
                                                fPrevBlend = fBlend;
                                                ++i;
                                            } while (i < numVertChildren);
                                            XAnimClearTreeGoalWeightsStrict(pAnimTree, baseAnim, 0.0);
                                            goalWeight = 1.0 - fBlend;
                                            XAnimSetGoalWeight(obj, leafAnim1, goalWeight, 0.0, 1.0, 0, 0, 0);
                                            if (fBlend != 0.0)
                                                XAnimSetGoalWeight(obj, leafAnim2, fBlend, 0.0, 1.0, 0, 0, 0);
                                            if (i && i != numVertChildren)
                                            {
                                                iassert(trans[2] - fPrevTransZ);
                                                fHeightRatio = (fDelta - fPrevTransZ) / (trans[2] - fPrevTransZ);
                                                XAnimSetGoalWeight(obj, heightAnim, fHeightRatio, 0.0, 1.0, 0, 0, 0);
                                                heightAnim = XAnimGetChildAt(pXAnims, baseAnim, numVertChildren - i);
                                                v7 = 1.0 - fHeightRatio;
                                                XAnimSetGoalWeight(obj, heightAnim, v7, 0.0, 1.0, 0, 0, 0);
                                                leafAnim1 = XAnimGetChildAt(pXAnims, heightAnim, iPrevBlend);
                                                v6 = 1.0 - fPrevBlend;
                                                XAnimSetGoalWeight(obj, leafAnim1, v6, 0.0, 1.0, 0, 0, 0);
                                                if (fPrevBlend != 0.0)
                                                {
                                                    leafAnim2 = XAnimGetChildAt(pXAnims, heightAnim, iPrevBlend + 1);
                                                    XAnimSetGoalWeight(obj, leafAnim2, fPrevBlend, 0.0, 1.0, 0, 0, 0);
                                                }
                                            }
                                            else
                                            {
                                                XAnimSetGoalWeight(obj, heightAnim, 1.0, 0.0, 1.0, 0, 0, 0);
                                            }
                                            XAnimCalcAbsDelta(obj, baseAnim, rot, trans);
                                            VectorAngleMultiply(trans, yaw);
                                            axis[3][0] = trans[0] + tagOrigin[0];
                                            axis[3][1] = trans[1] + tagOrigin[1];
                                            axis[3][2] = tagHeight + turretAxis[3][2];
                                            v5 = RotationToYaw(rot);
                                            yaw = v5 + yaw;
                                            YawToAxis(yaw, *(mat3x3*)&axis);
                                            AxisToAngles(*(const mat3x3*)&axis, cent->pose.angles);
                                            cent->pose.origin[0] = axis[3][0];
                                            cent->pose.origin[1] = axis[3][1];
                                            cent->pose.origin[2] = axis[3][2];
                                            start[0] = cent->pose.origin[0];
                                            start[1] = cent->pose.origin[1];
                                            start[2] = cent->pose.origin[2];
                                            end[0] = cent->pose.origin[0];
                                            end[1] = cent->pose.origin[1];
                                            end[2] = cent->pose.origin[2];
                                            start[2] = pTurretCEnt->pose.origin[2];
                                            CG_TraceCapsule(&trace, start, vec3_origin, vec3_origin, end, cent->nextState.number, MASK_PLAYERSOLID);
                                            if (trace.fraction < 1.0)
                                            {
                                                Vec3Lerp(start, end, trace.fraction, endpos);
                                                cent->pose.origin[2] = endpos[2];
                                            }
                                        }
                                    }
                                    else
                                    {
                                        Com_PrintWarning(
                                            CON_CHANNEL_PLAYERWEAP,
                                            "WARNING: aborting player positioning on turret since 'tag_weapon' does not exist\n");
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
    }
}

void __cdecl CG_Corpse(int32_t localClientNum, centity_s *cent)
{
    double v2; // st7
    DObj_s *obja; // [esp+8h] [ebp-12Ch]
    DObj_s *obj; // [esp+8h] [ebp-12Ch]
    entityState_s *p_nextState; // [esp+10h] [ebp-124h]
    uint32_t corpseIndex; // [esp+14h] [ebp-120h]
    clientInfo_t *ci; // [esp+18h] [ebp-11Ch]
    FxMarkDObjUpdateContext markUpdateContext; // [esp+1Ch] [ebp-118h] BYREF
    float lightingOrigin[3]; // [esp+128h] [ebp-Ch] BYREF
    cgs_t *cgs;

    p_nextState = &cent->nextState;
    if ((cent->nextState.lerp.eFlags & 0x20000) == 0)
        MyAssertHandler(".\\cgame_mp\\cg_players_mp.cpp", 526, 0, "%s", "es->lerp.eFlags & EF_DEAD");
    if ((cent->nextState.lerp.eFlags & 0x20) == 0)
    {
        corpseIndex = p_nextState->number - 64;

        iassert((unsigned)corpseIndex < MAX_CLIENT_CORPSES);

        cgs = CG_GetLocalClientStaticGlobals(localClientNum);
        
        ci = &cgs->corpseinfo[corpseIndex];
        obja = Com_GetClientDObj(p_nextState->number, localClientNum);
        FX_MarkEntUpdateBegin(&markUpdateContext, obja, 0, 0);
        BG_UpdatePlayerDObj(localClientNum, obja, p_nextState, ci, 0, &CG_GetLocalClientGlobals(localClientNum)->bgs);
        obj = Com_GetClientDObj(p_nextState->number, localClientNum);
        FX_MarkEntUpdateEnd(&markUpdateContext, localClientNum, p_nextState->number, obj, 0, 0);
        if (obj)
        {
            // The unified host shares bgs between the MP server and client.
            // Restore client ownership before updating this rendered corpse.
            bgs = &CG_GetLocalClientGlobals(localClientNum)->bgs;
            BG_PlayerAnimation(localClientNum, p_nextState, ci);
            lightingOrigin[0] = cent->pose.origin[0];
            lightingOrigin[1] = cent->pose.origin[1];
            lightingOrigin[2] = cent->pose.origin[2];
            if ((cent->nextState.lerp.eFlags & 8) != 0)
            {
                lightingOrigin[2] = lightingOrigin[2] + 12.0;
            }
            else
            {
                if ((cent->nextState.lerp.eFlags & 4) != 0)
                    v2 = lightingOrigin[2] + 20.0;
                else
                    v2 = lightingOrigin[2] + 32.0;
                lightingOrigin[2] = v2;
            }
            R_AddDObjToScene(obj, &cent->pose, p_nextState->number, 0, lightingOrigin, 0.0);
        }
    }
}

void __cdecl CG_UpdatePlayerDObj(int32_t localClientNum, centity_s *cent)
{
    DObj_s *dobj; // [esp+0h] [ebp-114h]
    DObj_s *dobja; // [esp+0h] [ebp-114h]
    FxMarkDObjUpdateContext markUpdateContext; // [esp+Ch] [ebp-108h] BYREF
    cg_s *cgameGlob;

    if (cent->nextValid)
    {
        iassert(cent->nextState.clientNum == cent->nextState.number);
        cgameGlob = CG_GetLocalClientGlobals(localClientNum);
        bcassert(cent->nextState.clientNum, MAX_CLIENTS);
        dobj = Com_GetClientDObj(cent->nextState.clientNum, localClientNum);
        FX_MarkEntUpdateBegin(&markUpdateContext, dobj, 0, 0);
        BG_UpdatePlayerDObj(
            localClientNum,
            dobj,
            &cent->nextState,
            &cgameGlob->bgs.clientinfo[cent->nextState.clientNum],
            0,
            &cgameGlob->bgs);
        dobja = Com_GetClientDObj(cent->nextState.clientNum, localClientNum);
        FX_MarkEntUpdateEnd(&markUpdateContext, localClientNum, cent->nextState.clientNum, dobja, 0, 0);
    }
}

void __cdecl CG_ResetPlayerEntity(int32_t localClientNum, cg_s *cgameGlob, centity_s *cent, int32_t resetAnimation)
{
    XAnimTree_s *pAnimTree; // [esp+18h] [ebp-10h]
    DObj_s *obj; // [esp+1Ch] [ebp-Ch]
    clientInfo_t *ci; // [esp+24h] [ebp-4h]

    if (cent->nextState.clientNum >= 0x40u)
        MyAssertHandler(
            ".\\cgame_mp\\cg_players_mp.cpp",
            605,
            0,
            "es->clientNum doesn't index MAX_CLIENTS\n\t%i not in [0, %i)",
            cent->nextState.clientNum,
            64);
    ci = &cgameGlob->bgs.clientinfo[cent->nextState.clientNum];
    if ((cent->nextState.lerp.eFlags & 0x20000) == 0 && resetAnimation)
    {
        pAnimTree = cgameGlob->bgs.clientinfo[cent->nextState.clientNum].pXAnimTree;
        if (!pAnimTree)
            MyAssertHandler(".\\cgame_mp\\cg_players_mp.cpp", 613, 0, "%s", "pAnimTree");
        obj = Com_GetClientDObj(cent->nextState.number, localClientNum);
        if (obj)
        {
            if (!DObjGetTree(obj))
                MyAssertHandler(".\\cgame_mp\\cg_players_mp.cpp", 618, 0, "%s", "DObjGetTree( obj )");
            if (DObjGetTree(obj) != pAnimTree)
                MyAssertHandler(".\\cgame_mp\\cg_players_mp.cpp", 619, 0, "%s", "DObjGetTree( obj ) == pAnimTree");
            XAnimClearTreeGoalWeights(pAnimTree, 0, 0.0);
            XAnimSetCompleteGoalWeight(obj, cgameGlob->bgs.animScriptData.torsoAnim, 0.0, 0.0, 1.0, 0, 0, 0);
            XAnimSetCompleteGoalWeight(obj, cgameGlob->bgs.animScriptData.legsAnim, 1.0, 0.0, 1.0, 0, 0, 0);
            XAnimSetCompleteGoalWeight(obj, cgameGlob->bgs.animScriptData.turningAnim, 0.0, 0.0, 1.0, 0, 0, 0);
            memset((uint8_t *)&ci->legs, 0, sizeof(ci->legs));
            ci->legs.yawAngle = ci->playerAngles[1];
            ci->legs.yawing = 0;
            ci->legs.pitchAngle = 0.0;
            ci->legs.pitching = 0;
            memset((uint8_t *)&ci->torso, 0, sizeof(ci->torso));
            ci->torso.yawAngle = ci->playerAngles[1];
            ci->torso.yawing = 0;
            ci->torso.pitchAngle = ci->playerAngles[0];
            ci->torso.pitching = 0;
        }
    }
    if (cg_debugPosition->current.enabled)
        Com_Printf(
            CON_CHANNEL_PLAYERWEAP,
            "%i ResetPlayerEntity yaw=%i\n",
            cent->nextState.number,
            (uint32_t)(ci->torso.yawAngle));
}

const char *__cdecl CG_GetTeamName(team_t team)
{
    const char *result; // eax
    const char *v2; // eax

    switch (team)
    {
    case TEAM_FREE:
        result = "TEAM_FREE";
        break;
    case TEAM_AXIS:
        result = "TEAM_AXIS";
        break;
    case TEAM_ALLIES:
        result = "TEAM_ALLIES";
        break;
    case TEAM_SPECTATOR:
        result = "TEAM_SPECTATOR";
        break;
    default:
        if (!alwaysfails)
        {
            v2 = va("Unhandled team index %i!", team);
            MyAssertHandler(".\\cgame_mp\\cg_players_mp.cpp", 664, 0, v2);
        }
        result = "";
        break;
    }
    return result;
}

const char *__cdecl CG_GetOpposingTeamName(team_t team)
{
    const char *result; // eax
    const char *v2; // eax

    switch (team)
    {
    case TEAM_FREE:
    case TEAM_SPECTATOR:
        result = CG_GetTeamName(team);
        break;
    case TEAM_AXIS:
        result = CG_GetTeamName(TEAM_ALLIES);
        break;
    case TEAM_ALLIES:
        result = CG_GetTeamName(TEAM_AXIS);
        break;
    default:
        if (!alwaysfails)
        {
            v2 = va("Unhandled team index %i!", team);
            MyAssertHandler(".\\cgame_mp\\cg_players_mp.cpp", 682, 0, v2);
        }
        result = "";
        break;
    }
    return result;
}

const char *__cdecl CG_GetPlayerTeamName(int32_t localClientNum)
{
    cg_s *cgameGlob = CG_GetLocalClientGlobals(localClientNum);

    if (CL_GetLocalClientConnectionState(localClientNum) < CA_PRIMED)
        return CG_GetTeamName(TEAM_FREE);

    bcassert(cgameGlob->clientNum, MAX_CLIENTS);

    if (cgameGlob->bgs.clientinfo[cgameGlob->clientNum].infoValid)
        return CG_GetTeamName(cgameGlob->bgs.clientinfo[cgameGlob->clientNum].team);
    else
        return CG_GetTeamName(TEAM_FREE);
}

const char *__cdecl CG_GetPlayerOpposingTeamName(int32_t localClientNum)
{
    cg_s *cgameGlob = CG_GetLocalClientGlobals(localClientNum);

    if (CL_GetLocalClientConnectionState(localClientNum) < CA_PRIMED)
        return CG_GetOpposingTeamName(TEAM_FREE);

    bcassert(cgameGlob->clientNum, MAX_CLIENTS);

    if (cgameGlob->bgs.clientinfo[cgameGlob->clientNum].infoValid)
        return CG_GetOpposingTeamName(cgameGlob->bgs.clientinfo[cgameGlob->clientNum].team);
    else
        return CG_GetOpposingTeamName(TEAM_FREE);
}

bool __cdecl CG_IsPlayerDead(int32_t localClientNum)
{
    cg_s *cgameGlob = CG_GetLocalClientGlobals(localClientNum);

    if (CL_GetLocalClientConnectionState(localClientNum) < CA_PRIMED)
        return false;

    bcassert(cgameGlob->clientNum, MAX_CLIENTS);

    iassert(cgameGlob->bgs.clientinfo[cgameGlob->clientNum].infoValid);

    return !cgameGlob->nextSnap->ps.stats[STAT_HEALTH]
        || (cgameGlob->nextSnap->ps.otherFlags & 4) == 0
        || (cgameGlob->nextSnap->ps.otherFlags & 2) != 0;
}

int32_t __cdecl CG_GetPlayerClipAmmoCount(int32_t localClientNum)
{
    cg_s *cgameGlob = CG_GetLocalClientGlobals(localClientNum);
    playerState_s *ps = &cgameGlob->nextSnap->ps;
    return ps->ammoclip[BG_ClipForWeapon(cgameGlob->nextSnap->ps.weapon)];
}

void __cdecl CG_UpdateWeaponVisibility(int32_t localClientNum, centity_s *cent)
{
    bool IsKnifeMeleeAnim; // [esp+0h] [ebp-58h]
    uint8_t boneIndex; // [esp+7h] [ebp-51h] BYREF
    DObj_s *obj; // [esp+8h] [ebp-50h]
    float origin[3]; // [esp+Ch] [ebp-4Ch] BYREF
    cg_s *cgameGlob; // [esp+18h] [ebp-40h]
    int32_t addKnife; // [esp+1Ch] [ebp-3Ch]
    entityState_s *p_nextState; // [esp+20h] [ebp-38h]
    uint32_t boneHandle; // [esp+24h] [ebp-34h]
    clientInfo_t *ci; // [esp+28h] [ebp-30h]
    XModel *weapModel; // [esp+2Ch] [ebp-2Ch]
    float axis[3][3]; // [esp+30h] [ebp-28h] BYREF
    WeaponDef *weapDef; // [esp+54h] [ebp-4h]

    iassert(localClientNum < MAX_LOCAL_CLIENTS);
    iassert(cent);
    
    cgameGlob = CG_GetLocalClientGlobals(localClientNum);
    p_nextState = &cent->nextState;
    bcassert(cent->nextState.clientNum, MAX_CLIENTS);
    ci = &cgameGlob->bgs.clientinfo[p_nextState->clientNum];
    if (ci->iDObjWeapon)
    {
        weapDef = BG_GetWeaponDef(ci->iDObjWeapon);
        weapModel = CG_GetPlayerWeaponWorldModel(ci);
        if (weapDef->worldKnifeModel)
            IsKnifeMeleeAnim = BG_IsKnifeMeleeAnim(ci, cent->nextState.torsoAnim);
        else
            IsKnifeMeleeAnim = 0;
        addKnife = IsKnifeMeleeAnim;
        if (!IsKnifeMeleeAnim || ci->usingKnife)
        {
            if (!addKnife && ci->usingKnife)
            {
                ci->usingKnife = 0;
                ci->dobjDirty = 1;
            }
        }
        else
        {
            ci->usingKnife = 1;
            ci->dobjDirty = 1;
        }
        if (weapModel && (IsFastFileLoad() || !XModelBad(weapModel)))
        {
            boneHandle = CG_GetWeaponAttachBone(ci, weapDef->weapType);
            obj = Com_GetClientDObj(p_nextState->number, localClientNum);
            boneIndex = -2;
            if (DObjGetBoneIndex(obj, boneHandle, &boneIndex))
            {
                if (CG_DObjGetWorldBoneMatrix(&cent->pose, obj, boneIndex, axis, origin))
                {
                    if (CG_IsWeaponVisible(localClientNum, cent, weapModel, origin, axis[0]))
                    {
                        if (ci->hideWeapon)
                        {
                            ci->hideWeapon = 0;
                            ci->dobjDirty = 1;
                        }
                    }
                    else if (!ci->hideWeapon)
                    {
                        ci->hideWeapon = 1;
                        ci->dobjDirty = 1;
                    }
                }
            }
        }
    }
}

bool __cdecl CG_IsWeaponVisible(int32_t localClientNum, centity_s *cent, XModel *weapModel, float *origin, float *forward)
{
    float stock[3]; // [esp+Ch] [ebp-58h] BYREF
    float end[3]; // [esp+1Ch] [ebp-48h] BYREF
    trace_t trace; // [esp+28h] [ebp-3Ch] BYREF
    float weapLen; // [esp+54h] [ebp-10h] BYREF
    float eye[3]; // [esp+58h] [ebp-Ch] BYREF
    cg_s *cgameGlob;

    iassert(weapModel);
    iassert(cent);

    CG_CalcWeaponVisTrace(weapModel, origin, forward, stock, end, &weapLen);
    CG_TraceCapsule(&trace, stock, vec3_origin, vec3_origin, end, cent->nextState.number, CONTENTS_SOLID | CONTENTS_AI_NOSIGHT);

    iassert(cg_drawWVisDebug);

    if (cg_drawWVisDebug->current.enabled)
    {
        if (trace.fraction == 1.0)
            CG_DebugLine(stock, end, colorRed, 1, 0);
        else
            CG_DebugLine(stock, end, colorYellow, 1, 0);
    }

    if (weapLen - weapLen * trace.fraction <= 3.0)
        return 1;

    cgameGlob = CG_GetLocalClientGlobals(localClientNum);

    eye[0] = cgameGlob->refdef.vieworg[0];
    eye[1] = cgameGlob->refdef.vieworg[1];
    eye[2] = cgameGlob->refdef.vieworg[2];
    CG_TraceCapsule(&trace, eye, vec3_origin, vec3_origin, stock, cent->nextState.number, CONTENTS_SOLID | CONTENTS_AI_NOSIGHT);
    if (cg_drawWVisDebug->current.enabled)
    {
        if (trace.fraction == 1.0)
            CG_DebugLine(eye, stock, colorGreen, 1, 0);
        else
            CG_DebugLine(eye, stock, colorBlue, 1, 0);
    }
    return trace.fraction == 1.0;
}

void __cdecl CG_CalcWeaponVisTrace(
    XModel *weapModel,
    float *origin,
    float *forward,
    float *start,
    float *end,
    float *modelLen)
{
    float mins[3]; // [esp+Ch] [ebp-20h] BYREF
    float stockDist; // [esp+18h] [ebp-14h]
    float maxs[3]; // [esp+1Ch] [ebp-10h] BYREF
    const DObjAnimMat *baseMat; // [esp+28h] [ebp-4h]

    if (!weapModel)
        MyAssertHandler(".\\cgame_mp\\cg_players_mp.cpp", 1005, 0, "%s", "weapModel");
    if (!modelLen)
        MyAssertHandler(".\\cgame_mp\\cg_players_mp.cpp", 1006, 0, "%s", "modelLen");
    XModelGetBounds(weapModel, mins, maxs);
    baseMat = XModelGetBasePose(weapModel);
    stockDist = mins[0] - baseMat->trans[0];
    *modelLen = maxs[0] - mins[0];
    Vec3Mad(origin, stockDist, forward, start);
    Vec3Mad(start, *modelLen, forward, end);
}

