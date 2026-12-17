#pragma once
#include "r_material.h"

struct DObjAnimMat;
struct XModel;
struct XSurface;
struct SkinXModelCmd;
void R_SkinXModelCmd(const SkinXModelCmd *skinCmd);
void __cdecl R_SkinXSurfaceSkinned(
    const struct XSurface *xsurf,
    const DObjSkelMat *boneMatrix,
    GfxPackedVertex *skinVerticesOut);
void __cdecl R_SkinXSurfaceWeight(
    const GfxPackedVertex *inVerts,
    const struct XSurfaceVertexInfo *vertexInfo,
    const DObjSkelMat *boneMatrix,
    GfxPackedVertex *outVerts);
void __cdecl R_SkinXSurfaceWeight0(
    const GfxPackedVertex *vertsIn,
    const uint16_t *vertexBlend,
    int vertCount,
    const DObjSkelMat *boneMatrix,
    GfxPackedVertex *vertsOut);
void __cdecl R_SkinXSurfaceWeight1(
    const GfxPackedVertex *vertsIn,
    const uint16_t *vertexBlend,
    int vertCount,
    const DObjSkelMat *boneMatrix,
    GfxPackedVertex *vertsOut);
void __cdecl R_SkinXSurfaceWeight2(
    const GfxPackedVertex *vertsIn,
    const uint16_t *vertexBlend,
    int vertCount,
    const DObjSkelMat *boneMatrix,
    GfxPackedVertex *vertsOut);
void __cdecl R_SkinXSurfaceWeight3(
    const GfxPackedVertex *vertsIn,
    const uint16_t *vertexBlend,
    int vertCount,
    const DObjSkelMat *boneMatrix,
    GfxPackedVertex *vertsOut);
void __cdecl R_SkinXSurfaceRigid(
    const XSurface *surf,
    int totalVertCount,
    const DObjSkelMat *boneMatrix,
    GfxPackedVertex *vertices);

struct RSkinnedXSurfaceDiagnostics
{
    float mins[3];
    float maxs[3];
    float sampleVertices[3][3];
    uint32_t vertexCount;
    uint32_t influenceCount;
    uint32_t invalidInfluenceCount;
    uint32_t nonFiniteVertexCount;
    uint32_t boneInfluenceCounts[128];
};

bool __cdecl R_ComputeSkinnedXSurfaceDiagnostics(
    const XModel *model,
    const XSurface *xsurf,
    const DObjAnimMat *modelPoseMats,
    RSkinnedXSurfaceDiagnostics *diagnostics,
    float *rootSpaceVertices = nullptr,
    uint32_t rootSpaceVertexCapacity = 0);


// r_model_skin_sse
void __cdecl R_SkinXSurfaceSkinnedSse(
    const XSurface *xsurf,
    const DObjSkelMat *boneMatrix,
    GfxPackedVertexNormal *skinVertNormalIn,
    GfxPackedVertexNormal *skinVertNormalOut,
    GfxPackedVertex *skinVerticesOut);
