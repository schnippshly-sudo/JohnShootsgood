#include <universal/q_shared.h>
#include "r_dobj_skin.h"
#include "r_model_surface_stream.h"

#include <xanim/dobj.h>
#include <xanim/xmodel.h>
#include <xanim/dobj_utils.h>
#include <universal/profile.h>
#include "r_model.h"
#include "r_dvars.h"
#include "r_workercmds.h"
#include "r_buffers.h"
#include "r_model_pose.h"
#include "r_dpvs.h"
static void __cdecl R_FlagXModelAsSkinned(GfxSceneEntity *sceneEnt, uint32_t surfaceCount)
{
    iassert(sceneEnt->cull.state == CULL_STATE_SKINNED_PENDING);
    sceneEnt->cull.state = surfaceCount + 4;
}

#ifdef KISAK_MP
static GfxSkinCacheEntry *__cdecl CG_GetSkinCacheEntry(cpose_t *pose)
{
    return &pose->skinCacheEntry;
}
#endif

static int __cdecl R_AllocSkinnedCachedVerts(int vertCount)
{
    LONG offset; // [esp+4h] [ebp-8h]

    iassert(vertCount > 0);
    if (!gfxBuf.skinnedCacheLockAddr)
        return -1;

    offset = InterlockedExchangeAdd(&frontEndDataOut->skinnedCacheVb->used, 32 * vertCount);
    if ((uint32_t)(32 * vertCount + offset) <= R_SKIN_CACHE_BYTES)
        return offset;
    R_WarnOncePerFrame(R_WARN_MAX_SKINNED_CACHE_VERTICES);
    return -1;
}

int  R_PreSkinXSurface(
    const DObj_s *obj,
    XSurface *surf,
    const GfxModelSurfaceInfo *surfaceInfo,
    uint32_t *numSkinnedVerts,
    GfxModelSkinnedSurface *surfPos_)
{
    float origin[4]; // [esp+20h] [ebp-154h] BYREF
    DObjAnimMat *mat_1; // [esp+C4h] [ebp-B0h]
    const DObjAnimMat *mat; // [esp+150h] [ebp-24h]
    int offset; // [esp+154h] [ebp-20h]
    DObjAnimMat *RotTransArray; // [esp+158h] [ebp-1Ch]
    GfxModelRigidSurface *rigidSurf; // [esp+15Ch] [ebp-18h]

    GfxModelSkinnedSurface *surfPos = surfPos_;

    iassert(obj);
    iassert(surf);
    iassert(surfaceInfo);

    // if not deformed, it isn't weighted
    if (!surf->deformed && IsFastFileLoad() && surf->vertListCount == 1)
    {
        surf->vertList = surf->vertList;
        rigidSurf = (GfxModelRigidSurface *)surfPos;
        surfPos->skinnedCachedOffset = -2;
        iassert(&rigidSurf->surf == reinterpret_cast<GfxModelSkinnedSurface *>(surfPos));
        rigidSurf->placement.scale = 1.0;
        RotTransArray = &DObjGetRotTransArray(obj)[surfaceInfo->boneIndex];
        offset = surf->vertList->boneOffset >> 6;
        mat = &surfaceInfo->baseMat[offset];

        DObjSkelMat invBaseMat;
        DObjSkelMat skelMat;
        ConvertQuatToInverseSkelMat(mat, &invBaseMat);

        mat_1 = &RotTransArray[offset];

        ConvertQuatToSkelMat(mat_1, &skelMat);
        QuatMultiplyInverse(mat->quat, mat_1->quat, origin);

        Vec4Normalize(origin);

        rigidSurf->placement.base.quat[0] = origin[0];
        rigidSurf->placement.base.quat[1] = origin[1];
        rigidSurf->placement.base.quat[2] = origin[2];
        rigidSurf->placement.base.quat[3] = origin[3];

        float tmp[3];
        R_TransformSkelMat(invBaseMat.origin, &skelMat, tmp);
        Vec3Add(tmp, scene.def.viewOffset, rigidSurf->placement.base.origin);
        return sizeof(GfxModelRigidSurface); // 56
    }
    else
    {
        surfPos->skinnedCachedOffset = *numSkinnedVerts;
        *numSkinnedVerts += surf->vertCount;
        return sizeof(GfxModelSkinnedSurface); // 24
    }
}

int  R_SkinSceneDObjModels(
    GfxSceneEntity *sceneEnt,
    const DObj_s *obj,
    DObjAnimMat *boneMatrix)
{
    iassert(!sceneEnt->cull.skinnedSurfs.firstSurf);
    iassert(obj);
    iassert(boneMatrix);
    iassert(!IsFastFileLoad() || !DObjBad(obj));

    PROF_SCOPED("R_SkinXModel");

    constexpr uint32_t kMaxModelSurfaces = 150;
    alignas(GfxModelRigidSurface)
        unsigned char surfsBuffer[kMaxModelSurfaces * sizeof(GfxModelRigidSurface)]{};
    GfxModelSkinnedSurface *surfPos = (GfxModelSkinnedSurface *)surfsBuffer;
    GfxModelSurfaceInfo targBoneIndexHigh;

    SkinXModelCmd skinCmd;
    memset(&skinCmd, 0, sizeof(skinCmd));

    uint32_t NumModels = DObjGetNumModels(obj);
    if (!NumModels)
    {
        return 0;
    }
    uint32_t lod = 0;
    uint32_t boneIndex = 0;

    uint32_t totalSurfaceCount = 0;
    uint32_t numSkinnedVerts = 0;

    uint32_t boneCount = 0;
    int cullLod;
    uint32_t surfaceCount;
    uint32_t partbits[DOBJ_MAX_PART_BITS];
    uint32_t partBitsCheck[DOBJ_MAX_PART_BITS] = {};
    GfxModelRigidSurface *rigidSurf;

    while (lod < NumModels)
    {
        const XModel *model = DObjGetModel(obj, lod);
        iassert(model);

        boneCount = XModelNumBones(model);
        cullLod = sceneEnt->cull.lods[lod];

        if (cullLod >= 0)
        {
            targBoneIndexHigh.boneIndex = boneIndex;
            targBoneIndexHigh.baseMat = XModelGetBasePose(model);
            targBoneIndexHigh.boneCount = boneCount;
            targBoneIndexHigh.gfxEntIndex = sceneEnt->gfxEntIndex;
            targBoneIndexHigh.lightingHandle = 0;

            XSurface *surfaces = NULL;
            surfaceCount = XModelGetSurfaces(model, &surfaces, cullLod);

            iassert(surfaces);
            iassert(surfaceCount);

            if (surfaceCount > kMaxModelSurfaces - totalSurfaceCount)
            {
                R_WarnOncePerFrame(R_WARN_MAX_SCENE_SURFS_SIZE);
                return 0;
            }
            totalSurfaceCount += surfaceCount;

            DObjGetHidePartBitsWide(obj, partbits);

            for (uint32_t i = 0; i < surfaceCount; i++)
            {
                XSurface *surface = &surfaces[i];

                memset(partBitsCheck, 0, sizeof(partBitsCheck));
                const uint32_t destinationWord = boneIndex >> 5;
                const uint32_t destinationShift = boneIndex & 0x1F;
                for (uint32_t sourceWord = 0; sourceWord < DOBJ_LEGACY_PART_BITS; ++sourceWord)
                {
                    const uint32_t sourceBits = static_cast<uint32_t>(surface->partBits[sourceWord]);
                    const uint32_t targetWord = destinationWord + sourceWord;
                    if (!sourceBits || targetWord >= DOBJ_MAX_PART_BITS)
                        continue;
                    partBitsCheck[targetWord] |= sourceBits >> destinationShift;
                    if (destinationShift && targetWord + 1 < DOBJ_MAX_PART_BITS)
                        partBitsCheck[targetWord + 1] |= sourceBits << (32 - destinationShift);
                }

                bool hiddenByPartBits = false;
                for (uint32_t word = 0; word < DOBJ_MAX_PART_BITS; ++word)
                    hiddenByPartBits |= (partBitsCheck[word] & partbits[word]) != 0;
                if (hiddenByPartBits)
                {
                    surfPos->skinnedCachedOffset = -3;
                    surfPos = (GfxModelSkinnedSurface *)((char *)surfPos + sizeof(GfxModelHiddenSurface));
                    continue;
                }


                for (uint32_t word = 0; word < DOBJ_MAX_PART_BITS; ++word)
                    skinCmd.surfacePartBits[word] |= partBitsCheck[word];

                // Sets *surfPos to a Rigidsurface or SkinnedSurface
                // returns either sizeof(GfxModelRigidSurface) [56] OR sizeof(GfxModelSkinnedSurface) [24] 
                // Both of them have the same 1st member `int skinnedCachedOffset`
                // In case of Rigid(56 bytes), the int is set to "-2"
                // Otherwise, the int is set to value of `numSkinnedVerts`
                int surfBufSize = R_PreSkinXSurface(obj, surface, &targBoneIndexHigh, &numSkinnedVerts, surfPos);

                GfxModelSkinnedSurface *skinnedSurface = (GfxModelSkinnedSurface *)surfPos;
                skinnedSurface->xsurf = surface;
                skinnedSurface->info = targBoneIndexHigh;

                iassert(surfBufSize);
                surfPos = (GfxModelSkinnedSurface *)((char *)surfPos + surfBufSize);
            }
        }

        lod++;
        boneIndex += boneCount;
    }

    iassert(DObjSkelAreBonesUpToDate(obj, skinCmd.surfacePartBits));

    if (numSkinnedVerts)
    {
        if (gfxBuf.skinCache)
        {
            int skinnedCachedOffset = R_AllocSkinnedCachedVerts(numSkinnedVerts);
            if (skinnedCachedOffset < 0)
            {
                return 0;
            }
            uint32_t oldSkinnedCachedOffset = 0x80000001;
#ifdef KISAK_MP
            if (gfxBuf.fastSkin)
            {
                GfxSkinCacheEntry *skinCacheEntry = CG_GetSkinCacheEntry(sceneEnt->info.pose);
                if (skinCacheEntry->ageCount < 3u
                    && gfxBuf.skinnedCacheNormalsFrameCount - skinCacheEntry->frameCount == 1
                    && skinCacheEntry->numSkinnedVerts == numSkinnedVerts)
                {
                    oldSkinnedCachedOffset = skinCacheEntry->skinnedCachedOffset;
                    ++skinCacheEntry->ageCount;
                }
                else
                {
                    skinCacheEntry->ageCount = 0;
                }
                skinCacheEntry->frameCount = gfxBuf.skinnedCacheNormalsFrameCount;
                skinCacheEntry->numSkinnedVerts = numSkinnedVerts;
                iassert(skinCacheEntry->numSkinnedVerts == numSkinnedVerts);
                skinCacheEntry->skinnedCachedOffset = skinnedCachedOffset;
            }
#endif
            GfxModelSkinnedSurface *surfPos2 = (GfxModelSkinnedSurface *)surfsBuffer;
            for (uint32_t offset = 0; offset < totalSurfaceCount; ++offset)
            {
                rigidSurf = (GfxModelRigidSurface *)surfPos2;
                if (surfPos2->skinnedCachedOffset == -2)
                {
                    surfPos2 = (GfxModelSkinnedSurface *)((char *)surfPos2 + sizeof(GfxModelRigidSurface));
                }
                else if (surfPos2->skinnedCachedOffset == -3)
                {
                    surfPos2 = (GfxModelSkinnedSurface *)((char *)surfPos2 + sizeof(GfxModelHiddenSurface));
                }
                else
                {
                    ++surfPos2;
                    int size = 32 * rigidSurf->surf.skinnedCachedOffset;
                    rigidSurf->surf.oldSkinnedCachedOffset = size + oldSkinnedCachedOffset;
                    rigidSurf->surf.skinnedCachedOffset = size + skinnedCachedOffset;
                }
            }
            iassert((byte *)surfPos == (byte *)surfPos2);
        }
        else
        {
            uint32_t vertsSize = sizeof(GfxPackedVertex) * numSkinnedVerts;
            iassert(frontEndDataOut->tempSkinBuf);
            unsigned long firstSurf = InterlockedExchangeAdd(&frontEndDataOut->tempSkinPos, vertsSize);
            if ((firstSurf + vertsSize) > R_SKIN_CACHE_BYTES)
            {
                R_WarnOncePerFrame(R_WARN_TEMP_SKIN_BUF_SIZE);
                return 0;
            }
            Z_VirtualCommit(&frontEndDataOut->tempSkinBuf[firstSurf], vertsSize);
            GfxModelSkinnedSurface *surfPos2 = (GfxModelSkinnedSurface *)surfsBuffer;
            for (uint32_t offset = 0; offset < totalSurfaceCount; ++offset)
            {
                if (surfPos2->skinnedCachedOffset == -2)
                {
                    surfPos2 = (GfxModelSkinnedSurface *)((char *)surfPos2 + sizeof(GfxModelRigidSurface));
                }
                else if (surfPos2->skinnedCachedOffset == -3)
                {
                    surfPos2 = (GfxModelSkinnedSurface *)((char *)surfPos2 + sizeof(GfxModelHiddenSurface));
                }
                else
                {
                    surfPos2->oldSkinnedCachedOffset = reinterpret_cast<intptr_t>(
                        &frontEndDataOut->tempSkinBuf[sizeof(GfxPackedVertex) * surfPos2->skinnedCachedOffset + firstSurf]);
                    surfPos2->skinnedCachedOffset = -1;
                    ++surfPos2;
                }
            }
            iassert((byte *)surfPos == (byte *)surfPos2);
        }
    }

    uint32_t totalSurfSize = ((char *)surfPos - (char *)surfsBuffer);
    uint32_t startSurfPos = 0;
    if (!gfx::model_surface_stream::TryReserveAligned(
            &frontEndDataOut->surfPos,
            totalSurfSize,
            sizeof(frontEndDataOut->surfsBuffer),
            alignof(GfxModelRigidSurface),
            &startSurfPos))
    {
        R_WarnOncePerFrame(R_WARN_MAX_SCENE_SURFS_SIZE);
        return 0;
    }

    iassert(!(totalSurfSize & 3));

    sceneEnt->cull.skinnedSurfs.firstSurf = &frontEndDataOut->surfsBuffer[startSurfPos];
    memcpy(&frontEndDataOut->surfsBuffer[startSurfPos], surfsBuffer, totalSurfSize);

    iassert(totalSurfaceCount);

    if (r_xdebug->current.integer)
        R_XModelDebug(obj, skinCmd.surfacePartBits);

    if (numSkinnedVerts)
    {
        skinCmd.modelSurfs = &frontEndDataOut->surfsBuffer[startSurfPos];
        skinCmd.surfCount = totalSurfaceCount;
        iassert(!(totalSurfSize & 3));
        iassert((totalSurfSize >> 2) <= UINT16_MAX);
        skinCmd.modelSurfWordCount = static_cast<uint16_t>(totalSurfSize >> 2);
        skinCmd.mat = boneMatrix;
        R_AddWorkerCmd<WRKCMD_SKIN_XMODEL>(skinCmd);
    }

    return totalSurfaceCount;
}

void __cdecl R_SkinGfxEntityCmd(GfxSceneEntity **data)
{
    DObjAnimMat *boneMatrix; // [esp+0h] [ebp-14h]
    const DObj_s *obj; // [esp+4h] [ebp-10h] BYREF
    GfxSceneEntity *localSceneEnt; // [esp+8h] [ebp-Ch] BYREF
    GfxSceneEntity *sceneEnt; // [esp+Ch] [ebp-8h]
    GfxSceneEntity **pSceneEnt; // [esp+10h] [ebp-4h]

    iassert( data );
    pSceneEnt = data;
    sceneEnt = *data;
    boneMatrix = R_UpdateSceneEntBounds(sceneEnt, &localSceneEnt, &obj, 0);
    if (boneMatrix)
    {
        iassert( localSceneEnt );
        R_SkinSceneDObj(sceneEnt, localSceneEnt, obj, boneMatrix, 0);
    }
}

void __cdecl R_SkinSceneDObj(
    GfxSceneEntity *sceneEnt,
    GfxSceneEntity *localSceneEnt,
    const DObj_s *obj,
    DObjAnimMat *boneMatrix,
    int waitForCullState)
{
    volatile uint32_t state; // [esp+0h] [ebp-8h]
    int surfaceCount; // [esp+4h] [ebp-4h]

    iassert(localSceneEnt);
    iassert(boneMatrix);
    iassert(obj);

    if (localSceneEnt->cull.state < 4)
    {
        if (InterlockedCompareExchange((volatile uint32_t *)&sceneEnt->cull, 3, 2) == 2)
        {
            surfaceCount = R_SkinSceneDObjModels(localSceneEnt, obj, boneMatrix);
            R_FlagXModelAsSkinned(localSceneEnt, surfaceCount);
        }
        else if (waitForCullState)
        {
            do
            {
                state = sceneEnt->cull.state;
                iassert(state >= CULL_STATE_SKINNED_PENDING);
            } while (state == CULL_STATE_SKINNED_PENDING);

            iassert(state >= CULL_STATE_DONE);
        }
    }
}

int __cdecl DObjBad(const DObj_s *obj)
{
    int j; // [esp+0h] [ebp-4h]

    for (j = obj->numModels - 1; j >= 0; --j)
    {
        if (XModelBad(obj->models[j]))
            return 1;
    }
    return 0;
}
