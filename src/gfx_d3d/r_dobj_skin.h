#pragma once
#include <cstddef>
#include <cstdint>
#include "r_scene.h"
#include <xanim/dobj.h>

struct alignas(void *) GfxModelHiddenSurface
{
    int32_t tag;
};
static_assert(sizeof(GfxModelHiddenSurface) == (sizeof(void *) == 8 ? 8 : 4));

struct GfxModelSurfaceInfo // sizeof=0xC
{                                       // ...
    const struct DObjAnimMat *baseMat;
    uint8_t boneIndex;
    uint8_t boneCount;
    uint16_t gfxEntIndex;
    uint16_t lightingHandle;
    // padding byte
    // padding byte
};
static_assert(sizeof(GfxModelSurfaceInfo) == (sizeof(void *) == 8 ? 16 : 12));
static_assert(offsetof(GfxModelSurfaceInfo, baseMat) == 0);
static_assert(offsetof(GfxModelSurfaceInfo, boneIndex) == (sizeof(void *) == 8 ? 8 : 4));

struct GfxModelSkinnedSurface // sizeof=0x18
{                                       // ...
    int skinnedCachedOffset;
    XSurface *xsurf;
    GfxModelSurfaceInfo info;
    //$B667868682928995E3CB40CE466D3989 ___u3;
    union
    {
        GfxPackedVertex *skinnedVert;
        intptr_t oldSkinnedCachedOffset;
    };
};
static_assert(sizeof(GfxModelSkinnedSurface) == (sizeof(void *) == 8 ? 40 : 24));
static_assert(offsetof(GfxModelSkinnedSurface, xsurf) == (sizeof(void *) == 8 ? 8 : 4));
static_assert(offsetof(GfxModelSkinnedSurface, info) == (sizeof(void *) == 8 ? 16 : 8));
static_assert(offsetof(GfxModelSkinnedSurface, skinnedVert) == (sizeof(void *) == 8 ? 32 : 20));

struct GfxModelRigidSurface // sizeof=0x38
{
    GfxModelSkinnedSurface surf;
    GfxScaledPlacement placement;
};
static_assert(sizeof(GfxModelRigidSurface) == (sizeof(void *) == 8 ? 72 : 56));
static_assert(offsetof(GfxModelRigidSurface, placement) == (sizeof(void *) == 8 ? 40 : 24));

struct SkinXModelCmd
{                                       // ...
    void *modelSurfs;
    const DObjAnimMat *mat;
    int surfacePartBits[DOBJ_MAX_PART_BITS];
    uint16_t surfCount;
    uint16_t modelSurfWordCount;
};
static_assert(sizeof(SkinXModelCmd) == (sizeof(void *) == 8 ? 48 : 36));
static_assert(offsetof(SkinXModelCmd, modelSurfWordCount) == (sizeof(void *) == 8 ? 42 : 34));

int __cdecl DObjBad(const DObj_s *obj);
void __cdecl R_SkinSceneDObj(
    GfxSceneEntity *sceneEnt,
    GfxSceneEntity *localSceneEnt,
    const DObj_s *obj,
    DObjAnimMat *boneMatrix,
    int waitForCullState);
int  R_SkinSceneDObjModels(
    GfxSceneEntity *sceneEnt,
    const DObj_s *obj,
    DObjAnimMat *boneMatrix);
void __cdecl R_SkinGfxEntityCmd(GfxSceneEntity **data);
