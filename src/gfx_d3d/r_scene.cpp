#include <universal/q_shared.h>
#include <qcommon/t5_world_dispatch.h>
#include "r_scene.h"
#include <qcommon/mem_track.h>
#include "r_init.h"
#include "r_debug.h"
#include "r_dvars.h"
#include <qcommon/threads.h>
#include <xanim/dobj_utils.h>
#include "r_draw_method.h"
#include "r_dobj_skin.h"
#include "r_xsurface.h"
#include "r_dpvs.h"
#include "rb_logfile.h"
#include "r_model_lighting.h"
#include "rb_fog.h"
#include "r_workercmds.h"
#include "r_bsp.h"
#include "r_primarylights.h"
#include "r_sunshadow.h"
#include "r_add_staticmodel.h"
#include <DynEntity/DynEntity_client.h>
#include "r_spotshadow.h"
#include "r_shadowcookie.h"
#include "r_pretess.h"
#include "r_light.h"
#include <EffectsCore/fx_system.h>
#include "r_drawsurf.h"
#include "r_material.h"
#include "rb_postfx.h"
#include "r_meshdata.h"
#include <qcommon/com_bsp.h>
#include "r_cinematic.h"
#include <win32/win_net.h>
#include <universal/profile.h>
#include "rb_state.h"
#include <database/db_t4_oat_adapter.h>
#include "r_t4_preview.h"
#include <string>
#include <vector>
#ifdef KISAK_MP
#include <intrin.h>
#endif

#ifdef KISAK_MP
#include <cgame_mp/cg_local_mp.h>
#elif KISAK_SP
#include <cgame/cg_local.h>
#include <cgame/cg_ents.h>
#elif defined(KISAK_RADIANT)
#include <cgame/cg_local.h>
#include <cgame/cg_ents.h>
#endif

#ifdef KISAK_RADIANT
void __cdecl CL_UpdateSound();
#endif
#include "r_state.h"
#include "r_draw_sunshadow.h"

//struct GfxScene scene      859c8280     gfx_d3d : r_scene.obj
GfxViewParms lockPvsViewParms;
GfxScene scene;

namespace
{
    constexpr uint32_t SPLIT_CAPTURE_CAPACITY = 2048;
    constexpr uint32_t SPLIT_CAPTURE_ENTITY_CAPACITY = 64;
    constexpr uint32_t SPLIT_CAPTURE_BSP_SURFACE_CAPACITY = 48;
    constexpr uint32_t SPLIT_CAPTURE_CULLED_BSP_SURFACE_CAPACITY = 64;
    constexpr uint32_t SPLIT_CAPTURE_STATIC_MODEL_CAPACITY = 24;
    constexpr uint32_t SPLIT_MODEL_SURFACE_ID_LIMIT = 1 << MTL_SORT_OBJECT_ID_BITS;
    constexpr uint32_t SPLIT_MODEL_BACKEND_EVENT_CAPACITY = 16384;

    struct SplitCaptureEntity
    {
        uint16_t entnum;
        uint8_t eType;
        uint8_t dpvsVisible;
        uint8_t sceneVisible;
        uint8_t cullState;
        uint8_t hasSkinnedSurfaces;
        uint8_t predictiveSkinState;
        uint8_t nextValid;
        uint8_t poseLocalClientNum;
        const DObj_s *dobj;
        float origin[3];
        float mins[3];
        float maxs[3];
        uint32_t skinFrame;
        int32_t skinOffset;
        uint16_t skinVerts;
        uint16_t gfxEntIndex;
        uint16_t modelCount;
        uint16_t modelSurfaceCount;
        uint16_t frontendSurfaceCount[3];
        uint16_t backendDrawCount;
        const char *modelName;
    };

    struct SplitCaptureSurfaceOwner
    {
        uint32_t captureSequence;
        uint16_t entnum;
        uint8_t entityIndex;
        uint8_t eType;
        uint8_t modelIndex;
        uint8_t surfaceIndex;
        uint8_t lod;
        uint8_t drawListMask;
        const char *modelName;
    };

    struct SplitCaptureBackendEvent
    {
        uint32_t captureSequence;
        uint32_t rendererFrame;
        uint16_t entnum;
        uint16_t objectId;
        uint16_t vertexCount;
        uint16_t triCount;
        uint32_t baseIndex;
        uint32_t vertexOffset;
        uint32_t vertexStride;
        uint8_t localClientNum;
        uint8_t eType;
        uint8_t modelIndex;
        uint8_t surfaceIndex;
        uint8_t lod;
        uint8_t stage;
        uint8_t drawListMask;
        uint8_t hrSucceeded;
        const char *modelName;
        const char *materialName;
        const XSurface *xsurf;
        const void *vertexBuffer;
        const void *indexBuffer;
        float worldOrigin[3];
    };

    struct SplitCaptureBspSurface
    {
        uint16_t surfaceIndex;
        uint8_t visible;
        uint8_t drawListMask;
        uint16_t vertexCount;
        uint16_t triCount;
        float depth;
        float screenBounds[4];
        float worldBounds[2][3];
        const char *materialName;
    };

    struct SplitCaptureStaticModel
    {
        uint16_t modelIndex;
        uint8_t visible;
        uint8_t reserved;
        float depth;
        float screenBounds[4];
        float worldBounds[2][3];
        const char *modelName;
    };

    struct SplitCaptureCulledBspSurface
    {
        uint16_t surfaceIndex;
        uint16_t triCount;
        float depth;
        float screenBounds[4];
        const char *materialName;
    };

    struct SplitCaptureFrame
    {
        uint32_t sequence;
        uint32_t rendererFrame;
        int localClientNum;
        int rendererViewIndex;
        int sceneLocalClientNum;
        int time;
        int snapshotTime;
        int nextSnapshotTime;
        GfxViewport viewport;
        GfxViewport sceneViewport;
        GfxViewport displayViewport;
        GfxViewport scissorViewport;
        float tanHalfFovX;
        float tanHalfFovY;
        float zNear;
        uint64_t viewMatrixHash;
        uint64_t projectionMatrixHash;
        uint64_t viewProjectionMatrixHash;
        float camera[3];
        float angles[3];
        uint32_t sceneDObjCount;
        uint32_t sceneModelCount;
        uint32_t sceneBrushCount;
        uint32_t sceneDynModelCount;
        uint32_t sceneDynBrushCount;
        uint32_t drawSurfStageCounts[12];
        uint64_t bspDrawSurfHashes[3];
        uint32_t drawSurfLit;
        uint32_t drawSurfDecal;
        uint32_t drawSurfEmissive;
        uint32_t actorCount;
        uint32_t vehicleCount;
        uint32_t entityCount;
        uint32_t bspSurfaceCount;
        uint32_t staticModelsCount;
        uint32_t bspTested;
        uint32_t bspProjected;
        uint32_t bspRegionOverlaps;
        uint32_t bspRegionVisible;
        uint32_t bspVisible;
        uint64_t bspVisibilityHash;
        uint32_t staticProjected;
        uint32_t staticRegionOverlaps;
        uint32_t staticRegionVisible;
        uint32_t staticVisible;
        uint64_t staticVisibilityHash;
        uint32_t worldSurfaceCount;
        uint32_t worldModelFirstSurface;
        uint32_t worldModelSurfaceCount;
        uint32_t staticModelCount;
        uint8_t bspProbeStatus;
        uint8_t staticProbeStatus;
        const void *backEndData;
        bool marked;
        SplitCaptureEntity entities[SPLIT_CAPTURE_ENTITY_CAPACITY];
        SplitCaptureBspSurface bspSurfaces[SPLIT_CAPTURE_BSP_SURFACE_CAPACITY];
        uint32_t culledBspSurfaceCount;
        SplitCaptureCulledBspSurface culledBspSurfaces[SPLIT_CAPTURE_CULLED_BSP_SURFACE_CAPACITY];
        SplitCaptureStaticModel staticModels[SPLIT_CAPTURE_STATIC_MODEL_CAPACITY];
    };

    SplitCaptureFrame s_splitCaptureFrames[SPLIT_CAPTURE_CAPACITY]{};
    uint32_t s_splitCaptureSequence = 0;
    const void *s_splitCaptureBackEndData[2]{};
    SplitCaptureSurfaceOwner s_splitCaptureSurfaceOwners[2][SPLIT_MODEL_SURFACE_ID_LIMIT]{};
    uint32_t s_splitCaptureSurfaceOwnerCount[2]{};
    uint16_t s_splitCaptureSurfaceOwnerIds[2][4096]{};
    SplitCaptureBackendEvent s_splitCaptureBackendEvents[SPLIT_MODEL_BACKEND_EVENT_CAPACITY]{};
    uint32_t s_splitCaptureBackendSequence = 0;
    uint32_t s_splitCaptureBspDiagnosticFrame[2] = { UINT32_MAX, UINT32_MAX };

    int R_SplitCaptureBufferIndex(const void *backEndData, bool create)
    {
        for (int index = 0; index < 2; ++index)
        {
            if (s_splitCaptureBackEndData[index] == backEndData)
                return index;
        }
        if (!create)
            return -1;
        for (int index = 0; index < 2; ++index)
        {
            if (!s_splitCaptureBackEndData[index])
            {
                s_splitCaptureBackEndData[index] = backEndData;
                return index;
            }
        }
        return -1;
    }

    bool R_SplitCaptureProjectBounds(const float bounds[2][3], const refdef_s *refdef,
        float *depth, float *screenBounds)
    {
        float minX = 1.0f;
        float maxX = 0.0f;
        float minY = 1.0f;
        float maxY = 0.0f;
        float center[3];
        for (int axis = 0; axis < 3; ++axis)
            center[axis] = (bounds[0][axis] + bounds[1][axis]) * 0.5f;
        float centerOffset[3];
        Vec3Sub(center, refdef->vieworg, centerOffset);
        *depth = Vec3Dot(centerOffset, refdef->viewaxis[0]);
        bool projected = false;
        for (int corner = 0; corner < 8; ++corner)
        {
            float point[3];
            for (int axis = 0; axis < 3; ++axis)
                point[axis] = bounds[(corner >> axis) & 1][axis];
            float offset[3];
            Vec3Sub(point, refdef->vieworg, offset);
            const float forward = Vec3Dot(offset, refdef->viewaxis[0]);
            if (forward <= 1.0f)
                continue;
            const float x = 0.5f + 0.5f * Vec3Dot(offset, refdef->viewaxis[1])
                / (forward * refdef->tanHalfFovX);
            const float y = 0.5f - 0.5f * Vec3Dot(offset, refdef->viewaxis[2])
                / (forward * refdef->tanHalfFovY);
            minX = (std::min)(minX, x);
            maxX = (std::max)(maxX, x);
            minY = (std::min)(minY, y);
            maxY = (std::max)(maxY, y);
            projected = true;
        }
        if (!projected || *depth <= 1.0f)
            return false;

        screenBounds[0] = minX;
        screenBounds[1] = minY;
        screenBounds[2] = maxX;
        screenBounds[3] = maxY;
        return true;
    }

    bool R_SplitCaptureBoundsOverlapFacadeRegion(const float screenBounds[4])
    {
        // Select the rectangular opening in the upper-center facade of the
        // bookmarked split-view capture. This never changes submission.
        return screenBounds[2] >= 0.35f && screenBounds[0] <= 0.62f
            && screenBounds[3] >= 0.13f && screenBounds[1] <= 0.34f;
    }

    bool R_SplitCaptureBoundsOverlapFacadeTraceRegion(const float screenBounds[4])
    {
        // The visible opening spans most of the upper viewport once projected
        // into per-view coordinates; keep this wider band for culled-surface
        // tracing while retaining the narrow legacy surface sample above.
        return screenBounds[2] >= 0.35f && screenBounds[0] <= 0.62f
            && screenBounds[3] >= 0.13f && screenBounds[1] <= 0.90f;
    }

    void R_SplitCaptureCollectBspSurfaceCandidates(SplitCaptureFrame *record, const refdef_s *refdef)
    {
        if (!record || !refdef)
            return;
        if (!rgp.world || !rgp.world->models || rgp.world->modelCount == 0)
        {
            record->bspProbeStatus = 2;
            return;
        }

        const GfxBrushModel &worldModel = rgp.world->models[0];
        const uint32_t firstSurface = worldModel.startSurfIndex;
        const uint32_t endSurface = (std::min<uint32_t>)(rgp.world->surfaceCount,
            firstSurface + worldModel.surfaceCount);
        record->worldSurfaceCount = rgp.world->surfaceCount;
        record->worldModelFirstSurface = firstSurface;
        record->worldModelSurfaceCount = worldModel.surfaceCount;
        if (!rgp.world->dpvs.surfaces || !rgp.world->dpvs.surfaceVisData[0])
        {
            record->bspProbeStatus = 3;
            return;
        }
        if (refdef->tanHalfFovX <= 0.0f || refdef->tanHalfFovY <= 0.0f)
        {
            record->bspProbeStatus = 4;
            return;
        }
        const uint8_t *surfaceVisData = rgp.world->dpvs.surfaceVisData[0];
        uint64_t visibilityHash = 1469598103934665603ull;
        for (uint32_t surfaceIndex = 0; surfaceIndex < rgp.world->surfaceCount; ++surfaceIndex)
        {
            visibilityHash ^= surfaceVisData[surfaceIndex];
            visibilityHash *= 1099511628211ull;
        }
        record->bspVisibilityHash = visibilityHash;
        for (uint32_t surfaceIndex = firstSurface; surfaceIndex < endSurface; ++surfaceIndex)
        {
            ++record->bspTested;
            const GfxSurface &surface = rgp.world->dpvs.surfaces[surfaceIndex];
            float depth = 0.0f;
            float projectedBounds[4];
            if (!R_SplitCaptureProjectBounds(surface.bounds, refdef, &depth, projectedBounds))
                continue;
            ++record->bspProjected;
            if (!surfaceVisData[surfaceIndex]
                && R_SplitCaptureBoundsOverlapFacadeTraceRegion(projectedBounds))
            {
                uint32_t insertIndex = record->culledBspSurfaceCount;
                if (insertIndex >= SPLIT_CAPTURE_CULLED_BSP_SURFACE_CAPACITY)
                {
                    if (depth >= record->culledBspSurfaces[insertIndex - 1].depth)
                        insertIndex = UINT32_MAX;
                    else
                        insertIndex = SPLIT_CAPTURE_CULLED_BSP_SURFACE_CAPACITY - 1;
                }
                else
                {
                    ++record->culledBspSurfaceCount;
                }
                if (insertIndex < SPLIT_CAPTURE_CULLED_BSP_SURFACE_CAPACITY)
                {
                    while (insertIndex > 0 && depth < record->culledBspSurfaces[insertIndex - 1].depth)
                    {
                        record->culledBspSurfaces[insertIndex] = record->culledBspSurfaces[insertIndex - 1];
                        --insertIndex;
                    }
                    SplitCaptureCulledBspSurface &culled = record->culledBspSurfaces[insertIndex];
                    culled.surfaceIndex = static_cast<uint16_t>(surfaceIndex);
                    culled.triCount = static_cast<uint16_t>(surface.tris.triCount > UINT16_MAX
                        ? UINT16_MAX : surface.tris.triCount);
                    culled.depth = depth;
                    for (int axis = 0; axis < 4; ++axis)
                        culled.screenBounds[axis] = projectedBounds[axis];
                    culled.materialName = surface.material && surface.material->info.name
                        ? surface.material->info.name : "<unnamed>";
                }
            }
            if (surfaceVisData[surfaceIndex])
                ++record->bspVisible;
            if (!R_SplitCaptureBoundsOverlapFacadeRegion(projectedBounds))
                continue;
            ++record->bspRegionOverlaps;
            if (surfaceVisData[surfaceIndex])
                ++record->bspRegionVisible;

            uint32_t insertIndex = record->bspSurfaceCount;
            if (insertIndex >= SPLIT_CAPTURE_BSP_SURFACE_CAPACITY)
            {
                if (depth >= record->bspSurfaces[insertIndex - 1].depth)
                    continue;
                insertIndex = SPLIT_CAPTURE_BSP_SURFACE_CAPACITY - 1;
            }
            else
            {
                ++record->bspSurfaceCount;
            }
            while (insertIndex > 0 && depth < record->bspSurfaces[insertIndex - 1].depth)
            {
                record->bspSurfaces[insertIndex] = record->bspSurfaces[insertIndex - 1];
                --insertIndex;
            }

            SplitCaptureBspSurface &candidate = record->bspSurfaces[insertIndex];
            candidate.surfaceIndex = static_cast<uint16_t>(surfaceIndex);
            candidate.visible = surfaceVisData[surfaceIndex] != 0;
            candidate.vertexCount = surface.tris.vertexCount;
            candidate.triCount = surface.tris.triCount;
            candidate.depth = depth;
            for (int axis = 0; axis < 4; ++axis)
                candidate.screenBounds[axis] = projectedBounds[axis];
            for (int bound = 0; bound < 2; ++bound)
                Vec3Copy(surface.bounds[bound], candidate.worldBounds[bound]);
            candidate.materialName = surface.material && surface.material->info.name
                ? surface.material->info.name : "<unnamed>";
        }
        record->bspProbeStatus = 5;
    }

    void R_SplitCaptureHashWord(uint64_t *hash, uint32_t value)
    {
        for (uint32_t byteIndex = 0; byteIndex < sizeof(value); ++byteIndex)
        {
            *hash ^= static_cast<uint8_t>(value >> (byteIndex * 8));
            *hash *= 1099511628211ull;
        }
    }

    uint64_t R_SplitCaptureHashBytes(const void *data, size_t size)
    {
        const uint8_t *bytes = static_cast<const uint8_t *>(data);
        uint64_t hash = 1469598103934665603ull;
        for (size_t index = 0; index < size; ++index)
        {
            hash ^= bytes[index];
            hash *= 1099511628211ull;
        }
        return hash;
    }

    void R_SplitCaptureCollectSubmittedBsp(SplitCaptureFrame *record)
    {
        if (!record || !frontEndDataOut || record->bspProbeStatus != 5)
            return;

        const uint32_t stages[3] = { 0, 3, 9 };
        const uint32_t dataWordCount = frontEndDataOut->primDrawSurfPos;
        for (uint32_t category = 0; category < ARRAY_COUNT(stages); ++category)
        {
            const uint32_t stage = stages[category];
            uint64_t hash = 1469598103934665603ull;
            R_SplitCaptureHashWord(&hash, scene.drawSurfCount[stage]);
            for (uint32_t drawSurfIndex = 0; drawSurfIndex < scene.drawSurfCount[stage]; ++drawSurfIndex)
            {
                const GfxDrawSurf &drawSurf = scene.drawSurfs[stage][drawSurfIndex];
                const uint64_t normalizedKey = drawSurf.packed & ~static_cast<uint64_t>(0xFFFFu);
                R_SplitCaptureHashWord(&hash, static_cast<uint32_t>(normalizedKey));
                R_SplitCaptureHashWord(&hash, static_cast<uint32_t>(normalizedKey >> 32));
                const uint32_t objectId = drawSurf.fields.objectId;
                if (objectId >= dataWordCount)
                {
                    R_SplitCaptureHashWord(&hash, 0xFFFFFFFFu);
                    continue;
                }

                const uint32_t *data = &frontEndDataOut->primDrawSurfsBuf[objectId];
                if (drawSurf.fields.surfType == SF_TRIANGLES)
                {
                    const uint32_t surfaceCount = data[0];
                    const uint32_t listWords = (surfaceCount + 1) >> 1;
                    if (surfaceCount == 0 || objectId + 1 + listWords > dataWordCount)
                    {
                        R_SplitCaptureHashWord(&hash, 0xFFFFFFFEu);
                        continue;
                    }
                    R_SplitCaptureHashWord(&hash, surfaceCount);
                    const uint16_t *surfaces = reinterpret_cast<const uint16_t *>(data + 1);
                    for (uint32_t item = 0; item < surfaceCount; ++item)
                    {
                        const uint16_t surfaceIndex = surfaces[item];
                        R_SplitCaptureHashWord(&hash, surfaceIndex);
                        for (uint32_t candidateIndex = 0; candidateIndex < record->bspSurfaceCount; ++candidateIndex)
                        {
                            if (record->bspSurfaces[candidateIndex].surfaceIndex == surfaceIndex)
                                record->bspSurfaces[candidateIndex].drawListMask |= 1u << category;
                        }
                    }
                }
                else if (drawSurf.fields.surfType == SF_TRIANGLES_PRETESS)
                {
                    const uint32_t simplifiedCount = data[0];
                    if (simplifiedCount == 0 || objectId + 2 + simplifiedCount > dataWordCount)
                    {
                        R_SplitCaptureHashWord(&hash, 0xFFFFFFFDu);
                        continue;
                    }
                    R_SplitCaptureHashWord(&hash, simplifiedCount);
                    const GfxBspPreTessDrawSurf *surfaces =
                        reinterpret_cast<const GfxBspPreTessDrawSurf *>(data + 2);
                    for (uint32_t item = 0; item < simplifiedCount; ++item)
                    {
                        R_SplitCaptureHashWord(&hash, surfaces[item].baseSurfIndex);
                        R_SplitCaptureHashWord(&hash, surfaces[item].totalTriCount);
                        for (uint32_t candidateIndex = 0; candidateIndex < record->bspSurfaceCount; ++candidateIndex)
                        {
                            if (record->bspSurfaces[candidateIndex].surfaceIndex == surfaces[item].baseSurfIndex)
                                record->bspSurfaces[candidateIndex].drawListMask |= 1u << category;
                        }
                    }
                }
                else
                {
                    R_SplitCaptureHashWord(&hash, drawSurf.fields.surfType);
                }
            }
            record->bspDrawSurfHashes[category] = hash;
        }
    }

    void R_SplitCaptureCollectStaticModelCandidates(SplitCaptureFrame *record, const refdef_s *refdef)
    {
        if (!record || !refdef)
            return;
        if (!rgp.world)
        {
            record->staticProbeStatus = 2;
            return;
        }
        if (!rgp.world->dpvs.smodelInsts || !rgp.world->dpvs.smodelDrawInsts
            || !rgp.world->dpvs.smodelVisData[0])
        {
            record->staticProbeStatus = 3;
            return;
        }

        record->staticModelCount = rgp.world->dpvs.smodelCount;
        uint64_t visibilityHash = 1469598103934665603ull;
        for (uint32_t modelIndex = 0; modelIndex < record->staticModelCount; ++modelIndex)
        {
            visibilityHash ^= rgp.world->dpvs.smodelVisData[0][modelIndex];
            visibilityHash *= 1099511628211ull;
        }
        record->staticVisibilityHash = visibilityHash;
        for (uint32_t modelIndex = 0; modelIndex < record->staticModelCount; ++modelIndex)
        {
            const GfxStaticModelInst &instance = rgp.world->dpvs.smodelInsts[modelIndex];
            float instanceBounds[2][3];
            Vec3Copy(instance.mins, instanceBounds[0]);
            Vec3Copy(instance.maxs, instanceBounds[1]);
            float depth = 0.0f;
            float projectedBounds[4];
            if (!R_SplitCaptureProjectBounds(instanceBounds, refdef, &depth, projectedBounds))
                continue;
            ++record->staticProjected;
            const bool visible = rgp.world->dpvs.smodelVisData[0][modelIndex] != 0;
            if (visible)
                ++record->staticVisible;
            if (!R_SplitCaptureBoundsOverlapFacadeRegion(projectedBounds))
                continue;
            ++record->staticRegionOverlaps;
            if (visible)
                ++record->staticRegionVisible;

            uint32_t insertIndex = record->staticModelsCount;
            if (insertIndex >= SPLIT_CAPTURE_STATIC_MODEL_CAPACITY)
            {
                if (depth >= record->staticModels[insertIndex - 1].depth)
                    continue;
                insertIndex = SPLIT_CAPTURE_STATIC_MODEL_CAPACITY - 1;
            }
            else
            {
                ++record->staticModelsCount;
            }
            while (insertIndex > 0 && depth < record->staticModels[insertIndex - 1].depth)
            {
                record->staticModels[insertIndex] = record->staticModels[insertIndex - 1];
                --insertIndex;
            }

            const GfxStaticModelDrawInst &drawInstance = rgp.world->dpvs.smodelDrawInsts[modelIndex];
            SplitCaptureStaticModel &candidate = record->staticModels[insertIndex];
            candidate.modelIndex = static_cast<uint16_t>(modelIndex);
            candidate.visible = visible ? 1 : 0;
            candidate.depth = depth;
            for (int axis = 0; axis < 4; ++axis)
                candidate.screenBounds[axis] = projectedBounds[axis];
            Vec3Copy(instance.mins, candidate.worldBounds[0]);
            Vec3Copy(instance.maxs, candidate.worldBounds[1]);
            candidate.modelName = drawInstance.model && drawInstance.model->name
                ? drawInstance.model->name : "<unnamed>";
        }
        record->staticProbeStatus = 5;
    }

#ifdef KISAK_MP
    void R_SplitScreenCaptureView(const refdef_s *refdef, const GfxViewInfo *viewInfo)
    {
        const dvar_s *capture = Dvar_FindVar("iw3_campaign_splitScreenFrameCapture");
        const bool iw4CampaignCapture = DB_IsIW4CampaignSession()
            && Dvar_GetBool("iw4_campaignPlayerDiagnostics");
        if (!refdef || !viewInfo
            || ((!capture || capture->type != DVAR_TYPE_BOOL || !capture->current.enabled)
                && !iw4CampaignCapture)
            || (!iw4CampaignCapture && !CL_IsCampaignBotViewActive(refdef->localClientNum)))
            return;

        SplitCaptureFrame &record = s_splitCaptureFrames[s_splitCaptureSequence % SPLIT_CAPTURE_CAPACITY];
        Com_Memset(&record, 0, sizeof(record));
        record.sequence = ++s_splitCaptureSequence;
        record.rendererFrame = frontEndDataOut ? frontEndDataOut->frameCount : rg.frontEndFrameCount;
        record.backEndData = frontEndDataOut;
        const int backEndBuffer = R_SplitCaptureBufferIndex(frontEndDataOut, true);
        if (backEndBuffer >= 0)
        {
            for (uint32_t ownerIndex = 0; ownerIndex < s_splitCaptureSurfaceOwnerCount[backEndBuffer]; ++ownerIndex)
                s_splitCaptureSurfaceOwners[backEndBuffer][s_splitCaptureSurfaceOwnerIds[backEndBuffer][ownerIndex]].captureSequence = 0;
            s_splitCaptureSurfaceOwnerCount[backEndBuffer] = 0;
        }
        record.localClientNum = static_cast<int>(refdef->localClientNum);
        record.rendererViewIndex = frontEndDataOut ? static_cast<int>(viewInfo - frontEndDataOut->viewInfo) : -1;
        record.sceneLocalClientNum = static_cast<int>(scene.dpvs.localClientNum);
        record.time = refdef->time;
        const cg_s *cgame = CG_GetLocalClientGlobals(record.localClientNum);
        record.snapshotTime = cgame && cgame->snap ? cgame->snap->serverTime : -1;
        record.nextSnapshotTime = cgame && cgame->nextSnap ? cgame->nextSnap->serverTime : -1;
        record.viewport.x = refdef->x;
        record.viewport.y = refdef->y;
        record.viewport.width = refdef->width;
        record.viewport.height = refdef->height;
        record.sceneViewport = viewInfo->sceneViewport;
        record.displayViewport = viewInfo->displayViewport;
        record.scissorViewport = viewInfo->scissorViewport;
        record.tanHalfFovX = refdef->tanHalfFovX;
        record.tanHalfFovY = refdef->tanHalfFovY;
        record.zNear = viewInfo->viewParms.zNear;
        record.viewMatrixHash = R_SplitCaptureHashBytes(&viewInfo->viewParms.viewMatrix,
            sizeof(viewInfo->viewParms.viewMatrix));
        record.projectionMatrixHash = R_SplitCaptureHashBytes(&viewInfo->viewParms.projectionMatrix,
            sizeof(viewInfo->viewParms.projectionMatrix));
        record.viewProjectionMatrixHash = R_SplitCaptureHashBytes(&viewInfo->viewParms.viewProjectionMatrix,
            sizeof(viewInfo->viewParms.viewProjectionMatrix));
        Vec3Copy(refdef->vieworg, record.camera);
        AxisToAngles(refdef->viewaxis, record.angles);
        record.sceneDObjCount = scene.sceneDObjCount;
        record.sceneModelCount = scene.sceneModelCount;
        record.sceneBrushCount = scene.sceneBrushCount;
        record.sceneDynModelCount = scene.sceneDynModelCount;
        record.sceneDynBrushCount = scene.sceneDynBrushCount;
        for (uint32_t stage = 0; stage < ARRAY_COUNT(record.drawSurfStageCounts); ++stage)
            record.drawSurfStageCounts[stage] = static_cast<uint32_t>(scene.drawSurfCount[stage]);
        record.drawSurfLit = viewInfo->litInfo.drawSurfCount;
        record.drawSurfDecal = viewInfo->decalInfo.drawSurfCount;
        record.drawSurfEmissive = viewInfo->emissiveInfo.drawSurfCount;

        const dvar_s *surfaceDiagnostics = Dvar_FindVar("iw3_campaign_splitScreenSurfaceDiagnostics");
        record.bspProbeStatus = !surfaceDiagnostics ? 11
            : surfaceDiagnostics->type != DVAR_TYPE_BOOL ? 10
            : surfaceDiagnostics->current.enabled ? 8 : 9;
        record.staticProbeStatus = record.bspProbeStatus;
        if (surfaceDiagnostics && surfaceDiagnostics->type == DVAR_TYPE_BOOL
            && surfaceDiagnostics->current.enabled)
        {
            record.bspProbeStatus = 1; // enabled, waiting for the per-client sampling interval
            record.staticProbeStatus = 1;
            if (record.localClientNum >= 0
                && record.localClientNum < ARRAY_COUNT(s_splitCaptureBspDiagnosticFrame)
                && (s_splitCaptureBspDiagnosticFrame[record.localClientNum] == UINT32_MAX
                    || record.rendererFrame - s_splitCaptureBspDiagnosticFrame[record.localClientNum] >= 30))
            {
                s_splitCaptureBspDiagnosticFrame[record.localClientNum] = record.rendererFrame;
                record.bspProbeStatus = 6; // collection entered
                record.staticProbeStatus = 6;
                R_SplitCaptureCollectBspSurfaceCandidates(&record, refdef);
                R_SplitCaptureCollectStaticModelCandidates(&record, refdef);
            }
        }
        R_SplitCaptureCollectSubmittedBsp(&record);

        for (uint32_t sceneIndex = 0; sceneIndex < scene.sceneDObjCount; ++sceneIndex)
        {
            const GfxSceneEntity &sceneEnt = scene.sceneDObj[sceneIndex];
            const cpose_t *pose = sceneEnt.info.pose;
            if (!pose)
                continue;
            if (pose->eType == ET_T4_ACTOR || pose->eType == ET_T4_ACTOR_CORPSE)
                ++record.actorCount;
            else if (pose->eType == ET_VEHICLE || pose->eType == ET_HELICOPTER)
                ++record.vehicleCount;
            else
                continue;

            if (record.entityCount >= SPLIT_CAPTURE_ENTITY_CAPACITY)
                continue;

            SplitCaptureEntity &entity = record.entities[record.entityCount++];
            entity.entnum = sceneEnt.entnum;
            entity.eType = pose->eType;
            const centity_s *cent = CG_GetEntity(record.localClientNum, sceneEnt.entnum);
            entity.nextValid = cent && cent->nextValid ? 1 : 0;
            entity.poseLocalClientNum = static_cast<uint8_t>(pose->localClientNum);
            entity.dobj = sceneEnt.obj;
            entity.gfxEntIndex = sceneEnt.gfxEntIndex;
            entity.modelCount = static_cast<uint16_t>(DObjGetNumModels(sceneEnt.obj));
            const XModel *firstModel = entity.modelCount ? DObjGetModel(sceneEnt.obj, 0) : nullptr;
            entity.modelName = firstModel && firstModel->name ? firstModel->name : "<none>";
            entity.dpvsVisible = sceneEnt.entnum < gfxCfg.entCount && scene.dpvs.entVisData[0]
                ? scene.dpvs.entVisData[0][sceneEnt.entnum] : 0;
            entity.sceneVisible = scene.sceneDObjVisData[0][sceneIndex];
            entity.cullState = static_cast<uint8_t>(sceneEnt.cull.state);
            entity.hasSkinnedSurfaces = sceneEnt.cull.skinnedSurfs.firstSurf != nullptr;
            entity.predictiveSkinState = static_cast<uint8_t>(pose->cullIn);
            entity.origin[0] = sceneEnt.placement.base.origin[0];
            entity.origin[1] = sceneEnt.placement.base.origin[1];
            entity.origin[2] = sceneEnt.placement.base.origin[2];
            Vec3Copy(sceneEnt.cull.mins, entity.mins);
            Vec3Copy(sceneEnt.cull.maxs, entity.maxs);
            entity.skinFrame = pose->skinCacheEntry.frameCount;
            entity.skinOffset = pose->skinCacheEntry.skinnedCachedOffset;
            entity.skinVerts = pose->skinCacheEntry.numSkinnedVerts;

            if (backEndBuffer >= 0 && sceneEnt.cull.skinnedSurfs.firstSurf)
            {
                char *modelSurf = (char *)sceneEnt.cull.skinnedSurfs.firstSurf;
                for (uint32_t modelIndex = 0; modelIndex < entity.modelCount; ++modelIndex)
                {
                    const int lod = sceneEnt.cull.lods[modelIndex];
                    const XModel *model = DObjGetModel(sceneEnt.obj, modelIndex);
                    if (!model || lod < 0)
                        continue;
                    const uint32_t surfaceCount = XModelGetSurfCount((XModel *)model, lod);
                    entity.modelSurfaceCount = static_cast<uint16_t>(entity.modelSurfaceCount + surfaceCount);
                    for (uint32_t surfaceIndex = 0; surfaceIndex < surfaceCount; ++surfaceIndex)
                    {
                        const int surfaceKind = *(const int *)modelSurf;
                        if (surfaceKind != -3)
                        {
                            const ptrdiff_t objectId = (modelSurf - (char *)frontEndDataOut) / 4;
                            if (objectId >= 0 && objectId < SPLIT_MODEL_SURFACE_ID_LIMIT
                                && s_splitCaptureSurfaceOwnerCount[backEndBuffer] < ARRAY_COUNT(s_splitCaptureSurfaceOwnerIds[backEndBuffer]))
                            {
                                SplitCaptureSurfaceOwner &owner = s_splitCaptureSurfaceOwners[backEndBuffer][objectId];
                                owner.captureSequence = record.sequence;
                                owner.entnum = sceneEnt.entnum;
                                owner.entityIndex = static_cast<uint8_t>(record.entityCount - 1);
                                owner.eType = pose->eType;
                                owner.modelIndex = static_cast<uint8_t>(modelIndex);
                                owner.surfaceIndex = static_cast<uint8_t>(surfaceIndex);
                                owner.lod = static_cast<uint8_t>(lod);
                                owner.drawListMask = 0;
                                owner.modelName = model->name ? model->name : "<none>";
                                s_splitCaptureSurfaceOwnerIds[backEndBuffer][s_splitCaptureSurfaceOwnerCount[backEndBuffer]++] = static_cast<uint16_t>(objectId);
                            }
                        }
                        const int stride = surfaceKind == -2
                            ? sizeof(GfxModelRigidSurface)
                            : surfaceKind == -3 ? sizeof(int) : sizeof(GfxModelSkinnedSurface);
                        modelSurf += stride;
                    }
                }
            }
        }

        if (backEndBuffer >= 0)
        {
            const GfxDrawSurfListInfo *drawLists[] = { &viewInfo->litInfo, &viewInfo->decalInfo, &viewInfo->emissiveInfo };
            for (uint32_t listIndex = 0; listIndex < ARRAY_COUNT(drawLists); ++listIndex)
            {
                const GfxDrawSurfListInfo *drawList = drawLists[listIndex];
                for (uint32_t drawIndex = 0; drawList->drawSurfs && drawIndex < drawList->drawSurfCount; ++drawIndex)
                {
                    // Object IDs are scoped to the surface type. Provider and BSP
                    // records may share an ID with a model surface.
                    const auto surfaceType = drawList->drawSurfs[drawIndex].fields.surfType;
                    if (surfaceType != SF_XMODEL_RIGID && surfaceType != SF_XMODEL_RIGID_SKINNED
                        && surfaceType != SF_XMODEL_SKINNED)
                        continue;
                    const uint32_t objectId = drawList->drawSurfs[drawIndex].fields.objectId;
                    if (objectId >= SPLIT_MODEL_SURFACE_ID_LIMIT)
                        continue;
                    SplitCaptureSurfaceOwner &owner = s_splitCaptureSurfaceOwners[backEndBuffer][objectId];
                    if (owner.captureSequence != record.sequence || owner.entityIndex >= record.entityCount)
                        continue;
                    owner.drawListMask |= static_cast<uint8_t>(1u << listIndex);
                    ++record.entities[owner.entityIndex].frontendSurfaceCount[listIndex];

                    const XSurface *xsurf = reinterpret_cast<const GfxModelSkinnedSurface *>(
                        (const char *)frontEndDataOut + 4 * objectId)->xsurf;
                    SplitCaptureBackendEvent &event = s_splitCaptureBackendEvents[
                        s_splitCaptureBackendSequence++ % SPLIT_MODEL_BACKEND_EVENT_CAPACITY];
                    event.captureSequence = record.sequence;
                    event.rendererFrame = record.rendererFrame;
                    event.entnum = owner.entnum;
                    event.objectId = static_cast<uint16_t>(objectId);
                    event.vertexCount = xsurf ? static_cast<uint16_t>(xsurf->vertCount > UINT16_MAX ? UINT16_MAX : xsurf->vertCount) : 0;
                    event.triCount = xsurf ? static_cast<uint16_t>(xsurf->triCount > UINT16_MAX ? UINT16_MAX : xsurf->triCount) : 0;
                    event.baseIndex = 0;
                    event.vertexOffset = 0;
                    event.vertexStride = 0;
                    event.localClientNum = static_cast<uint8_t>(record.localClientNum);
                    event.eType = owner.eType;
                    event.modelIndex = owner.modelIndex;
                    event.surfaceIndex = owner.surfaceIndex;
                    event.lod = owner.lod;
                    event.stage = 1;
                    event.drawListMask = static_cast<uint8_t>(1u << listIndex);
                    event.hrSucceeded = 0;
                    event.modelName = owner.modelName;
                    const uint32_t sortedMaterialIndex = drawList->drawSurfs[drawIndex].fields.materialSortedIndex;
                    const Material *sortedMaterial = sortedMaterialIndex < static_cast<uint32_t>(rgp.materialCount)
                        ? rgp.sortedMaterials[sortedMaterialIndex] : nullptr;
                    event.materialName = sortedMaterial && sortedMaterial->info.name
                        ? sortedMaterial->info.name : "<invalid-sorted-material-index>";
                    event.xsurf = xsurf;
                    event.vertexBuffer = nullptr;
                    event.indexBuffer = nullptr;
                    event.worldOrigin[0] = 0.0f;
                    event.worldOrigin[1] = 0.0f;
                    event.worldOrigin[2] = 0.0f;
                }
            }
        }
    }
#endif
}

void R_SplitScreenRecordBackendModelDraw(
    const void *backEndData,
    uint32_t objectId,
    const XSurface *xsurf,
    const char *materialName,
    const void *vertexBuffer,
    uint32_t vertexOffset,
    uint32_t vertexStride,
    const void *indexBuffer,
    uint32_t baseIndex,
    uint32_t vertexCount,
    uint32_t triCount,
    const float *worldOrigin)
{
    const dvar_s *capture = Dvar_FindVar("iw3_campaign_splitScreenFrameCapture");
    if (!capture || capture->type != DVAR_TYPE_BOOL || !capture->current.enabled
        || objectId >= SPLIT_MODEL_SURFACE_ID_LIMIT || !worldOrigin)
        return;
    const int backEndBuffer = R_SplitCaptureBufferIndex(backEndData, false);
    if (backEndBuffer < 0)
        return;
    const SplitCaptureSurfaceOwner &owner = s_splitCaptureSurfaceOwners[backEndBuffer][objectId];
    if (!owner.captureSequence || owner.drawListMask == 0)
        return;
    SplitCaptureFrame &record = s_splitCaptureFrames[(owner.captureSequence - 1) % SPLIT_CAPTURE_CAPACITY];
    if (record.sequence != owner.captureSequence || record.backEndData != backEndData
        || owner.entityIndex >= record.entityCount)
        return;

    ++record.entities[owner.entityIndex].backendDrawCount;
    SplitCaptureBackendEvent &event = s_splitCaptureBackendEvents[s_splitCaptureBackendSequence++ % SPLIT_MODEL_BACKEND_EVENT_CAPACITY];
    event.captureSequence = owner.captureSequence;
    event.rendererFrame = record.rendererFrame;
    event.entnum = owner.entnum;
    event.objectId = static_cast<uint16_t>(objectId);
    event.vertexCount = static_cast<uint16_t>(vertexCount > UINT16_MAX ? UINT16_MAX : vertexCount);
    event.triCount = static_cast<uint16_t>(triCount > UINT16_MAX ? UINT16_MAX : triCount);
    event.baseIndex = baseIndex;
    event.vertexOffset = vertexOffset;
    event.vertexStride = vertexStride;
    event.localClientNum = static_cast<uint8_t>(record.localClientNum);
    event.eType = owner.eType;
    event.modelIndex = owner.modelIndex;
    event.surfaceIndex = owner.surfaceIndex;
    event.lod = owner.lod;
    event.stage = 2;
    event.drawListMask = owner.drawListMask;
    event.hrSucceeded = 1;
    event.modelName = owner.modelName;
    event.materialName = materialName ? materialName : "<none>";
    event.xsurf = xsurf;
    event.vertexBuffer = vertexBuffer;
    event.indexBuffer = indexBuffer;
    Vec3Copy(worldOrigin, event.worldOrigin);
}

void R_SplitScreenCaptureMarkRecent()
{
    if (!s_splitCaptureSequence)
    {
        Com_Printf(CON_CHANNEL_GFX, "Split capture: no frames retained. Enable iw3_campaign_splitScreenFrameCapture first.\n");
        return;
    }
    const uint32_t available = s_splitCaptureSequence < SPLIT_CAPTURE_CAPACITY
        ? s_splitCaptureSequence : SPLIT_CAPTURE_CAPACITY;
    const uint32_t first = s_splitCaptureSequence - available;
    for (uint32_t sequence = first; sequence < s_splitCaptureSequence; ++sequence)
        s_splitCaptureFrames[sequence % SPLIT_CAPTURE_CAPACITY].marked = false;

    uint32_t latest = (s_splitCaptureSequence - 1) % SPLIT_CAPTURE_CAPACITY;
    uint32_t markedCount = 1;
    const dvar_s *surfaceDiagnostics = Dvar_FindVar("iw3_campaign_splitScreenSurfaceDiagnostics");
    const bool preferSampledPair = surfaceDiagnostics && surfaceDiagnostics->type == DVAR_TYPE_BOOL
        && surfaceDiagnostics->current.enabled;
    if (preferSampledPair)
    {
        for (uint32_t sequence = s_splitCaptureSequence - 1; sequence > first; --sequence)
        {
            const uint32_t latestIndex = sequence % SPLIT_CAPTURE_CAPACITY;
            const uint32_t priorIndex = (sequence - 1) % SPLIT_CAPTURE_CAPACITY;
            SplitCaptureFrame &candidateLatest = s_splitCaptureFrames[latestIndex];
            SplitCaptureFrame &candidatePrior = s_splitCaptureFrames[priorIndex];
            const bool candidateHasSamples = candidateLatest.bspProbeStatus >= 2
                && candidateLatest.bspProbeStatus <= 5 && candidatePrior.bspProbeStatus >= 2
                && candidatePrior.bspProbeStatus <= 5 && candidateLatest.staticProbeStatus >= 2
                && candidateLatest.staticProbeStatus <= 5 && candidatePrior.staticProbeStatus >= 2
                && candidatePrior.staticProbeStatus <= 5;
            if (candidateLatest.sequence == sequence + 1 && candidatePrior.sequence == sequence
                && candidateLatest.localClientNum != candidatePrior.localClientNum
                && candidatePrior.rendererFrame + 1 == candidateLatest.rendererFrame && candidateHasSamples)
            {
                latest = latestIndex;
                candidateLatest.marked = true;
                candidatePrior.marked = true;
                markedCount = 2;
                break;
            }
        }
    }
    if (markedCount == 1)
    {
        s_splitCaptureFrames[latest].marked = true;
        if (s_splitCaptureSequence >= 2)
        {
            const uint32_t previous = (s_splitCaptureSequence - 2) % SPLIT_CAPTURE_CAPACITY;
            SplitCaptureFrame &priorRecord = s_splitCaptureFrames[previous];
            const SplitCaptureFrame &latestRecord = s_splitCaptureFrames[latest];
            if (priorRecord.sequence + 1 == latestRecord.sequence
                && priorRecord.localClientNum != latestRecord.localClientNum
                && priorRecord.rendererFrame + 1 == latestRecord.rendererFrame)
            {
                priorRecord.marked = true;
                markedCount = 2;
            }
        }
    }
    Com_Printf(CON_CHANNEL_GFX, "Split capture: marked the latest %s pair (%u view records; newest seq=%u client=%d rendererFrame=%u).\n",
        preferSampledPair && markedCount == 2 ? "sampled presentation" : "presentation",
        markedCount, s_splitCaptureFrames[latest].sequence, s_splitCaptureFrames[latest].localClientNum,
        s_splitCaptureFrames[latest].rendererFrame);
}

void R_SplitScreenCaptureDumpRecent()
{
    const uint32_t available = s_splitCaptureSequence < SPLIT_CAPTURE_CAPACITY
        ? s_splitCaptureSequence : SPLIT_CAPTURE_CAPACITY;
    const uint32_t first = s_splitCaptureSequence - available;
    uint32_t selected[64]{};
    uint32_t selectedCount = 0;
    bool hasMarkedRecords = false;
    for (uint32_t sequence = first; sequence < s_splitCaptureSequence; ++sequence)
    {
        const SplitCaptureFrame &record = s_splitCaptureFrames[sequence % SPLIT_CAPTURE_CAPACITY];
        if (record.sequence == sequence + 1 && record.marked && selectedCount < ARRAY_COUNT(selected))
        {
            selected[selectedCount++] = sequence % SPLIT_CAPTURE_CAPACITY;
            hasMarkedRecords = true;
        }
    }
    if (!hasMarkedRecords)
    {
        selectedCount = available < 32 ? available : 32;
        const uint32_t recentFirst = s_splitCaptureSequence - selectedCount;
        for (uint32_t i = 0; i < selectedCount; ++i)
            selected[i] = (recentFirst + i) % SPLIT_CAPTURE_CAPACITY;
    }
    Com_Printf(CON_CHANNEL_GFX, "Split capture dump: %u %s per-view records, newest sequence %u.\n",
        selectedCount, hasMarkedRecords ? "marked" : "recent", s_splitCaptureSequence);
    for (uint32_t selectedIndex = 0; selectedIndex < selectedCount; ++selectedIndex)
    {
        const SplitCaptureFrame &record = s_splitCaptureFrames[selected[selectedIndex]];
        Com_Printf(CON_CHANNEL_GFX,
            "Split frame seq=%u mark=%u client=%d renderFrame=%u view=%d sceneClient=%d time=%d snapshots=%d/%d viewport=[%d,%d %dx%d] fovTan=[%.5f %.5f] sceneVP=[%d,%d %dx%d] displayVP=[%d,%d %dx%d] scissorVP=[%d,%d %dx%d] zNear=%.4f matrixHash=%016llX/%016llX/%016llX camera=[%.2f %.2f %.2f] angles=[%.2f %.2f %.2f] sceneCounts=%u/%u/%u/%u/%u surf=%u/%u/%u stages[bsp=%u/%u/%u smodel=%u/%u/%u entity=%u/%u/%u] bspDrawHash=%016llX/%016llX/%016llX actors=%u vehicles=%u captured=%u bspCandidates=%u bspProbe=%u worldSurfs=%u modelRange=%u+%u tested=%u projected=%u roi=%u roiVisible=%u visible=%u visHash=%016llX staticProbe=%u staticModels=%u projected=%u roi=%u roiVisible=%u visible=%u visHash=%016llX candidates=%u.\n",
            record.sequence, record.marked ? 1u : 0u, record.localClientNum, record.rendererFrame,
            record.rendererViewIndex, record.sceneLocalClientNum, record.time, record.snapshotTime, record.nextSnapshotTime,
            record.viewport.x, record.viewport.y, record.viewport.width, record.viewport.height,
            record.tanHalfFovX, record.tanHalfFovY,
            record.sceneViewport.x, record.sceneViewport.y, record.sceneViewport.width, record.sceneViewport.height,
            record.displayViewport.x, record.displayViewport.y, record.displayViewport.width, record.displayViewport.height,
            record.scissorViewport.x, record.scissorViewport.y, record.scissorViewport.width, record.scissorViewport.height,
            record.zNear, static_cast<unsigned long long>(record.viewMatrixHash),
            static_cast<unsigned long long>(record.projectionMatrixHash),
            static_cast<unsigned long long>(record.viewProjectionMatrixHash),
            record.camera[0], record.camera[1], record.camera[2], record.angles[0], record.angles[1], record.angles[2],
            record.sceneDObjCount, record.sceneModelCount, record.sceneBrushCount,
            record.sceneDynModelCount, record.sceneDynBrushCount,
            record.drawSurfLit, record.drawSurfDecal, record.drawSurfEmissive,
            record.drawSurfStageCounts[0], record.drawSurfStageCounts[3], record.drawSurfStageCounts[9],
            record.drawSurfStageCounts[1], record.drawSurfStageCounts[4], record.drawSurfStageCounts[10],
            record.drawSurfStageCounts[2], record.drawSurfStageCounts[5], record.drawSurfStageCounts[11],
            static_cast<unsigned long long>(record.bspDrawSurfHashes[0]),
            static_cast<unsigned long long>(record.bspDrawSurfHashes[1]),
            static_cast<unsigned long long>(record.bspDrawSurfHashes[2]),
            record.actorCount, record.vehicleCount, record.entityCount, record.bspSurfaceCount,
            record.bspProbeStatus, record.worldSurfaceCount, record.worldModelFirstSurface,
            record.worldModelSurfaceCount, record.bspTested, record.bspProjected,
            record.bspRegionOverlaps, record.bspRegionVisible, record.bspVisible,
            static_cast<unsigned long long>(record.bspVisibilityHash), record.staticProbeStatus,
            record.staticModelCount, record.staticProjected, record.staticRegionOverlaps,
            record.staticRegionVisible, record.staticVisible,
            static_cast<unsigned long long>(record.staticVisibilityHash), record.staticModelsCount);
        for (uint32_t surfaceIndex = 0; surfaceIndex < record.bspSurfaceCount; ++surfaceIndex)
        {
            const SplitCaptureBspSurface &surface = record.bspSurfaces[surfaceIndex];
            Com_Printf(CON_CHANNEL_GFX,
                "  world-bsp surface=%u visible=%u drawLists=0x%02X material='%s' verts=%u tris=%u depth=%.1f screen=[%.3f %.3f %.3f %.3f] bounds=[%.1f %.1f %.1f]-[%.1f %.1f %.1f].\n",
                surface.surfaceIndex, surface.visible, surface.drawListMask, surface.materialName ? surface.materialName : "<unnamed>",
                surface.vertexCount, surface.triCount, surface.depth,
                surface.screenBounds[0], surface.screenBounds[1], surface.screenBounds[2], surface.screenBounds[3],
                surface.worldBounds[0][0], surface.worldBounds[0][1], surface.worldBounds[0][2],
                surface.worldBounds[1][0], surface.worldBounds[1][1], surface.worldBounds[1][2]);
        }
        for (uint32_t surfaceIndex = 0; surfaceIndex < record.culledBspSurfaceCount; ++surfaceIndex)
        {
            const SplitCaptureCulledBspSurface &surface = record.culledBspSurfaces[surfaceIndex];
            Com_Printf(CON_CHANNEL_GFX,
                "  culled-world-bsp surface=%u material='%s' tris=%u depth=%.1f screen=[%.3f %.3f %.3f %.3f].\n",
                surface.surfaceIndex, surface.materialName ? surface.materialName : "<unnamed>",
                surface.triCount, surface.depth, surface.screenBounds[0], surface.screenBounds[1],
                surface.screenBounds[2], surface.screenBounds[3]);
        }
        for (uint32_t modelIndex = 0; modelIndex < record.staticModelsCount; ++modelIndex)
        {
            const SplitCaptureStaticModel &model = record.staticModels[modelIndex];
            Com_Printf(CON_CHANNEL_GFX,
                "  static-model index=%u visible=%u model='%s' depth=%.1f screen=[%.3f %.3f %.3f %.3f] bounds=[%.1f %.1f %.1f]-[%.1f %.1f %.1f].\n",
                model.modelIndex, model.visible, model.modelName ? model.modelName : "<unnamed>", model.depth,
                model.screenBounds[0], model.screenBounds[1], model.screenBounds[2], model.screenBounds[3],
                model.worldBounds[0][0], model.worldBounds[0][1], model.worldBounds[0][2],
                model.worldBounds[1][0], model.worldBounds[1][1], model.worldBounds[1][2]);
        }
        for (uint32_t entityIndex = 0; entityIndex < record.entityCount; ++entityIndex)
        {
            const SplitCaptureEntity &entity = record.entities[entityIndex];
            Com_Printf(CON_CHANNEL_GFX,
                "  entity=%u type=%u model='%s' models=%u modelSurfs=%u drawLists=%u/%u/%u backendDraws=%u nextValid=%u poseClient=%u dobj=%p origin=[%.1f %.1f %.1f] bounds=[%.1f %.1f %.1f]-[%.1f %.1f %.1f] dpvs=%u sceneVis=%u cullState=%u skinned=%u predictiveSkinState=%u skinCache=[%u,%d,%u].\n",
                entity.entnum, entity.eType, entity.modelName ? entity.modelName : "<none>",
                entity.modelCount, entity.modelSurfaceCount,
                entity.frontendSurfaceCount[0], entity.frontendSurfaceCount[1], entity.frontendSurfaceCount[2],
                entity.backendDrawCount, entity.nextValid, entity.poseLocalClientNum, entity.dobj,
                entity.origin[0], entity.origin[1], entity.origin[2],
                entity.mins[0], entity.mins[1], entity.mins[2], entity.maxs[0], entity.maxs[1], entity.maxs[2],
                entity.dpvsVisible, entity.sceneVisible, entity.cullState, entity.hasSkinnedSurfaces,
                entity.predictiveSkinState, entity.skinFrame, entity.skinOffset, entity.skinVerts);
        }
        if (record.marked)
        {
            for (uint32_t eventIndex = 0; eventIndex < SPLIT_MODEL_BACKEND_EVENT_CAPACITY; ++eventIndex)
            {
                const SplitCaptureBackendEvent &event = s_splitCaptureBackendEvents[eventIndex];
                if (event.captureSequence != record.sequence)
                    continue;
                if (event.stage == 1)
                {
                    static const char *listNames[3] = { "lit", "decal", "emissive" };
                    const uint32_t listIndex = (event.drawListMask == 1) ? 0u : (event.drawListMask == 2) ? 1u : 2u;
                    Com_Printf(CON_CHANNEL_GFX,
                        "  frontend-surface ent=%u client=%u model='%s' lod=%u surface=%u objectId=%u list=%s material='%s' xsurf=%p verts=%u tris=%u.\n",
                        event.entnum, event.localClientNum, event.modelName ? event.modelName : "<none>",
                        event.lod, event.surfaceIndex, event.objectId, listNames[listIndex],
                        event.materialName ? event.materialName : "<none>", event.xsurf,
                        event.vertexCount, event.triCount);
                }
                else
                {
                    Com_Printf(CON_CHANNEL_GFX,
                        "  backend-draw ent=%u client=%u model='%s' lod=%u surface=%u objectId=%u material='%s' xsurf=%p verts=%u tris=%u VB=%p+%u stride=%u IB=%p baseIndex=%u origin=[%.2f %.2f %.2f] success=%u.\n",
                        event.entnum, event.localClientNum, event.modelName ? event.modelName : "<none>",
                        event.lod, event.surfaceIndex, event.objectId,
                        event.materialName ? event.materialName : "<none>", event.xsurf,
                        event.vertexCount, event.triCount, event.vertexBuffer, event.vertexOffset,
                        event.vertexStride, event.indexBuffer, event.baseIndex,
                        event.worldOrigin[0], event.worldOrigin[1], event.worldOrigin[2], event.hrSucceeded);
                }
            }
        }
    }
}

void __cdecl TRACK_r_scene()
{
    track_static_alloc_internal(&scene, sizeof(scene), "scene", 18);
}

uint32_t __cdecl R_AllocSceneDObj()
{
    uint32_t sceneEntIndex; // [esp+0h] [ebp-4h]

    iassert( rg.registered );
    iassert( rg.inFrame );
    sceneEntIndex = InterlockedExchangeAdd(&scene.sceneDObjCount, 1);
    if (sceneEntIndex >= R_MAX_SCENE_DOBJS)
    {
        scene.sceneDObjCount = R_MAX_SCENE_DOBJS;
        R_WarnOncePerFrame(R_WARN_KNOWN_MODELS, R_MAX_SCENE_DOBJS);
    }
    return sceneEntIndex;
}

uint32_t __cdecl R_AllocSceneModel()
{
    uint32_t sceneEntIndex; // [esp+0h] [ebp-4h]

    iassert( rg.registered );
    iassert( rg.inFrame );
    sceneEntIndex = InterlockedExchangeAdd(&scene.sceneModelCount, 1);
    if (sceneEntIndex >= R_MAX_SCENE_MODELS)
    {
        scene.sceneModelCount = R_MAX_SCENE_MODELS;
        R_WarnOncePerFrame(R_WARN_KNOWN_MODELS, R_MAX_SCENE_MODELS);
    }
    return sceneEntIndex;
}

uint32_t __cdecl R_AllocSceneBrush()
{
    uint32_t sceneEntIndex; // [esp+0h] [ebp-4h]

    iassert( rg.registered );
    iassert( rg.inFrame );
    sceneEntIndex = InterlockedExchangeAdd(&scene.sceneBrushCount, 1);
    if (sceneEntIndex >= R_MAX_SCENE_BRUSHES)
    {
        scene.sceneBrushCount = R_MAX_SCENE_BRUSHES;
        R_WarnOncePerFrame(R_WARN_KNOWN_MODELS, R_MAX_SCENE_BRUSHES);
    }
    return sceneEntIndex;
}

GfxBrushModel *__cdecl R_GetBrushModel(uint32_t modelIndex)
{
    iassert( rgp.world );
    if (modelIndex >= rgp.world->modelCount)
        MyAssertHandler(
            ".\\r_scene.cpp",
            181,
            0,
            "modelIndex doesn't index rgp.world->modelCount\n\t%i not in [0, %i)",
            modelIndex,
            rgp.world->modelCount);
    return &rgp.world->models[modelIndex];
}

void __cdecl R_AddBrushModelToSceneFromAngles(
    const GfxBrushModel *bmodel,
    const float *origin,
    const float *angles,
    uint16_t entnum)
{
    uint32_t sceneEntIndex; // [esp+4h] [ebp-8h]
    GfxSceneBrush *sceneBrush; // [esp+8h] [ebp-4h]

    iassert( bmodel );
    if (r_drawEntities->current.enabled && r_drawBModels->current.enabled && bmodel->surfaceCount)
    {
        sceneEntIndex = R_AllocSceneBrush();
        if (sceneEntIndex < R_MAX_SCENE_BRUSHES)
        {
            sceneBrush = &scene.sceneBrush[sceneEntIndex];
            sceneBrush->bmodel = bmodel;
            sceneBrush->entnum = entnum;
            sceneBrush->placement.origin[0] = *origin;
            sceneBrush->placement.origin[1] = origin[1];
            sceneBrush->placement.origin[2] = origin[2];
            AnglesToQuat(angles, sceneBrush->placement.quat);
        }
    }
}

void __cdecl R_AddDObjToScene(
    const DObj_s *obj,
    const cpose_t *pose,
    uint32_t entnum,
    uint32_t renderFxFlags,
    float *lightingOrigin,
    float materialTime)
{
    float s; // [esp+0h] [ebp-38h]
    GfxSceneModel *sceneModel; // [esp+10h] [ebp-28h]
    XModel *model; // [esp+14h] [ebp-24h]
    float radius; // [esp+18h] [ebp-20h]
    float radiusa; // [esp+18h] [ebp-20h]
    GfxEntity *gfxEnt; // [esp+1Ch] [ebp-1Ch]
    float angles[3]; // [esp+20h] [ebp-18h] BYREF
    GfxSceneEntity *sceneEnt; // [esp+2Ch] [ebp-Ch]
    uint32_t sceneEntIndex; // [esp+30h] [ebp-8h]
    uint32_t gfxEntIndex; // [esp+34h] [ebp-4h]

    iassert(Sys_IsMainThread());
    iassert(obj);
    iassert(pose);
    bcassert(entnum, gfxCfg.entCount);

#ifdef KISAK_MP
    const dvar_s *hideSplitScreenSceneModels = Dvar_FindVar("iw3_campaign_splitScreenHideSceneModels");
    if (hideSplitScreenSceneModels && hideSplitScreenSceneModels->type == DVAR_TYPE_BOOL
        && hideSplitScreenSceneModels->current.enabled && CL_IsCampaignBotViewActive(scene.dpvs.localClientNum))
        return;

    const dvar_s *hideSplitScreenPlayerModels = Dvar_FindVar("iw3_campaign_splitScreenHidePlayerModels");
    if (hideSplitScreenPlayerModels && hideSplitScreenPlayerModels->type == DVAR_TYPE_BOOL
        && hideSplitScreenPlayerModels->current.enabled && CL_IsCampaignBotViewActive(scene.dpvs.localClientNum)
        && pose->eType == ET_PLAYER)
        return;
#endif

    if (r_drawEntities->current.enabled)
    {
#ifdef KISAK_MP
        if (DB_IsT4CoopSession() || DB_IsIW4CampaignSession())
        {
            bool materialsReady = true;
            const XModel *failedMaterialModel = nullptr;
            std::string materialError;
            const uint32_t modelCount = DObjGetNumModels(obj);
            for (uint32_t modelIndex = 0; modelIndex < modelCount; ++modelIndex)
            {
                const XModel *model = DObjGetModel(obj, modelIndex);
                const bool t4Model = DB_T4OatIsSkeletalXModel(model);
                const bool iw4Model = DB_IW4OatIsSkeletalXModel(model);
                if (!t4Model && !iw4Model)
                    continue;
                if ((t4Model && !DB_T4OatPrepareSkeletalXModelMaterials(model, materialError))
                    || (iw4Model && !DB_IW4OatPrepareSkeletalXModelMaterials(model, materialError)))
                {
                    materialsReady = false;
                    failedMaterialModel = model;
                    break;
                }
            }
            if (rgp.needSortMaterials)
            {
                R_SyncRenderThread();
                Material_Sort();
                rgp.needSortMaterials = 0;
            }
            if (!materialsReady)
            {
                static const XModel *lastWarnedModel = nullptr;
                if (lastWarnedModel != failedMaterialModel)
                {
                    Com_PrintWarning(CON_CHANNEL_GFX,
                        "campaign DObj entity %u model '%s' was not added to the scene: %s.\n",
                        entnum,
                        failedMaterialModel && failedMaterialModel->name ? failedMaterialModel->name : "<missing>",
                        materialError.c_str());
                    lastWarnedModel = failedMaterialModel;
                }
                return;
            }
        }
#endif
        iassert(scene.dpvs.sceneDObjIndex[entnum] == (65535));
        if (materialTime == 0.0f && !renderFxFlags)
        {
            gfxEntIndex = 0;
        }
        else
        {
            gfxEntIndex = InterlockedExchangeAdd(&frontEndDataOut->gfxEntCount, 1);
            if (gfxEntIndex >= 512)
            {
                frontEndDataOut->gfxEntCount = 512;
                R_WarnOncePerFrame(R_WARN_KNOWN_SPECIAL_MODELS, 512);
                return;
            }
            gfxEnt = &frontEndDataOut->gfxEnts[gfxEntIndex];
            frontEndDataOut->gfxEnts[gfxEntIndex].materialTime = materialTime;
            gfxEnt->renderFxFlags = renderFxFlags;
        }
        if ((renderFxFlags & 4) != 0 || DObjGetTree(obj) || DObjGetNumModels(obj) != 1)
        {
            sceneEntIndex = R_AllocSceneDObj();
            if (sceneEntIndex < R_MAX_SCENE_DOBJS)
            {
                sceneEnt = &scene.sceneDObj[sceneEntIndex];
                sceneEnt->obj = obj;
                sceneEnt->entnum = entnum;
                scene.dpvs.sceneDObjIndex[entnum] = sceneEntIndex;
                sceneEnt->info.pose = (cpose_t*)pose;
                iassert(sceneEnt->cull.state == CULL_STATE_OUT);
                radiusa = DObjGetRadius(obj);
                CG_GetPoseOrigin(pose, sceneEnt->placement.base.origin);
                CG_GetPoseAngles(pose, angles);
                AnglesToQuat(angles, sceneEnt->placement.base.quat);
                sceneEnt->placement.scale = 1.0f;
                s = -radiusa;
                Vec3AddScalar(sceneEnt->placement.base.origin, s, sceneEnt->cull.mins);
                Vec3AddScalar(sceneEnt->placement.base.origin, radiusa, sceneEnt->cull.maxs);
                sceneEnt->lightingOrigin[0] = lightingOrigin[0];
                sceneEnt->lightingOrigin[1] = lightingOrigin[1];
                sceneEnt->lightingOrigin[2] = lightingOrigin[2];
                sceneEnt->gfxEntIndex = gfxEntIndex;
                CG_PredictiveSkinCEntity(sceneEnt);
            }
        }
        else
        {
            sceneEntIndex = R_AllocSceneModel();
            if (sceneEntIndex < R_MAX_SCENE_MODELS)
            {
                sceneModel = &scene.sceneModel[sceneEntIndex];
                model = DObjGetModel(obj, 0);
                sceneModel->model = model;
                sceneModel->obj = obj;
                sceneModel->entnum = entnum;
                scene.dpvs.sceneXModelIndex[entnum] = sceneEntIndex;
                sceneModel->cachedLightingHandle = const_cast<uint16_t *>(&pose->lightingHandle);
                radius = XModelGetRadius(model);
                CG_GetPoseOrigin(pose, sceneModel->placement.base.origin);
                CG_GetPoseAngles(pose, angles);
                AnglesToQuat(angles, sceneModel->placement.base.quat);
                sceneModel->placement.scale = 1.0;
                sceneModel->radius = radius;
                sceneModel->lightingOrigin[0] = *lightingOrigin;
                sceneModel->lightingOrigin[1] = lightingOrigin[1];
                sceneModel->lightingOrigin[2] = lightingOrigin[2];
                sceneModel->gfxEntIndex = gfxEntIndex;
            }
        }
    }
}

GfxParticleCloud *__cdecl R_AddParticleCloudToScene(Material *material)
{
    volatile uint32_t cloudIndex; // [esp+Ch] [ebp-4h]

    cloudIndex = InterlockedIncrement(&frontEndDataOut->cloudCount) - 1;
    if (cloudIndex < 0x100)
    {
        if (R_AddParticleCloudDrawSurf(cloudIndex, material))
            return &frontEndDataOut->clouds[cloudIndex];
        else
            return 0;
    }
    else
    {
        InterlockedDecrement(&frontEndDataOut->cloudCount);
        R_WarnOncePerFrame(R_WARN_MAX_CLOUDS);
        return 0;
    }
}

void __cdecl R_AddOmniLightToScene(const float *org, float radius, float r, float g, float b)
{
    GfxLight *dst; // [esp+8h] [ebp-4h]

    if (rg.registered && rgp.world)
    {
        iassert( rg.inFrame );
        if (radius > 0.0)
        {
            if (scene.addedLightCount < 32)
            {
                dst = &scene.addedLight[scene.addedLightCount++];
                memset(&dst->type, 0, sizeof(GfxLight));
                dst->def = rgp.dlightDef;
                dst->type = GFX_LIGHT_TYPE_OMNI;
                dst->origin[0] = *org;
                dst->origin[1] = org[1];
                dst->origin[2] = org[2];
                dst->radius = radius;
                dst->color[0] = r;
                dst->color[1] = g;
                dst->color[2] = b;
                dst->canUseShadowMap = 0;
                dst->spotShadowIndex = -1;
            }
            else
            {
                R_WarnOncePerFrame(R_WARN_MAX_DLIGHTS);
            }
        }
    }
}

void __cdecl R_AddSpotLightToScene(const float *org, const float *dir, float radius, float r, float g, float b)
{
    float v6; // [esp+Ch] [ebp-38h]
    float v7; // [esp+10h] [ebp-34h]
    float v8; // [esp+14h] [ebp-30h]
    float spotLightFovOuter; // [esp+18h] [ebp-2Ch]
    float v10; // [esp+1Ch] [ebp-28h]
    float value; // [esp+20h] [ebp-24h]
    float v12; // [esp+30h] [ebp-14h]
    float spotLightFovInner; // [esp+38h] [ebp-Ch]
    float spotLightOffset; // [esp+3Ch] [ebp-8h]
    GfxLight *dst; // [esp+40h] [ebp-4h]

    if (rg.registered && rgp.world)
    {
        iassert( rg.inFrame );
        if (radius > 0.0)
        {
            if (scene.addedLightCount < 32)
            {
                if (r_spotLightStartRadius->current.value >= (double)r_spotLightEndRadius->current.value)
                {
                    value = r_spotLightStartRadius->current.value + 0.1000000014901161;
                    Dvar_SetFloat((dvar_s *)r_spotLightEndRadius, value);
                }
                if (r_spotLightEndRadius->current.value >= r_spotLightStartRadius->current.value + radius)
                {
                    v10 = r_spotLightStartRadius->current.value + radius - 0.1000000014901161;
                    Dvar_SetFloat((dvar_s *)r_spotLightEndRadius, v10);
                }
                dst = &scene.addedLight[scene.addedLightCount++];
                v12 = (r_spotLightEndRadius->current.value - r_spotLightStartRadius->current.value) / radius;
                spotLightFovOuter = atan(v12);
                spotLightFovInner = spotLightFovOuter * r_spotLightFovInnerFraction->current.value;
                iassert( spotLightFovOuter > 0.0f );
                v8 = tan(spotLightFovOuter);
                spotLightOffset = r_spotLightStartRadius->current.value / v8;
                memset(&dst->type, 0, sizeof(GfxLight));
                dst->def = rgp.dlightDef;
                dst->type = GFX_LIGHT_TYPE_SPOT;
                dst->origin[0] = *org;
                dst->origin[1] = org[1];
                dst->origin[2] = org[2];
                Vec3Scale(dir, -1.0, dst->dir);
                Vec3Mad(dst->origin, spotLightOffset, dst->dir, dst->origin);
                dst->radius = radius + spotLightOffset;
                dst->color[0] = r;
                dst->color[1] = g;
                dst->color[2] = b;
                Vec3Scale(dst->color, r_spotLightBrightness->current.value, dst->color);
                scene.dynamicSpotLightNearPlaneOffset = spotLightOffset;
                dst->exponent = 1;
                iassert( spotLightFovOuter > spotLightFovInner );
                v7 = cos(spotLightFovInner);
                dst->cosHalfFovInner = v7;
                v6 = cos(spotLightFovOuter);
                dst->cosHalfFovOuter = v6;
                dst->canUseShadowMap = r_spotLightShadows->current.color[0];
                dst->spotShadowIndex = -1;
            }
            else
            {
                R_WarnOncePerFrame(R_WARN_MAX_DLIGHTS);
            }
        }
    }
}

double __cdecl R_GetDefaultNearClip()
{
    float v2; // [esp+4h] [ebp-8h]
    float value; // [esp+8h] [ebp-4h]

    value = r_znear->current.value;
    v2 = 0.0099999998 - value;
    if (v2 < 0.0)
        return value;
    else
        return (float)0.0099999998;
}

void __cdecl R_SetupViewProjectionMatrices(GfxViewParms *viewParms)
{
    MatrixMultiply44(viewParms->viewMatrix.m, viewParms->projectionMatrix.m, viewParms->viewProjectionMatrix.m);
    MatrixInverse44(viewParms->viewProjectionMatrix.m, viewParms->inverseViewProjectionMatrix.m);
}

void __cdecl R_AddBModelSurfacesCamera(
    BModelDrawInfo *bmodelInfo,
    const GfxBrushModel *bmodel,
    GfxDrawSurf **drawSurfs,
    GfxDrawSurf **lastDrawSurfs,
    uint32_t reflectionProbeIndex)
{
    uint16_t surfaceCount; // [esp+4h] [ebp-28h]
    uint32_t surfId; // [esp+8h] [ebp-24h]
    //unsigned __int64 drawSurf; // [esp+Ch] [ebp-20h]
    const Material *material; // [esp+14h] [ebp-18h]
    BModelSurface *modelSurf; // [esp+18h] [ebp-14h]
    const GfxSurface *bspSurf; // [esp+1Ch] [ebp-10h]
    uint32_t region; // [esp+20h] [ebp-Ch]
    uint32_t count; // [esp+28h] [ebp-4h]

    iassert(bmodel);
    surfId = bmodelInfo->surfId;
    modelSurf = (BModelSurface *)((char *)frontEndDataOut + 4 * surfId);
    if (reflectionProbeIndex >= 0x100)
        MyAssertHandler(
            ".\\r_scene.cpp",
            548,
            0,
            "reflectionProbeIndex doesn't index 1 << MTL_SORT_ENVMAP_BITS\n\t%i not in [0, %i)",
            reflectionProbeIndex,
            256);
    if (gfxDrawMethod.emissiveTechType >= (uint32_t)TECHNIQUE_COUNT)
        MyAssertHandler(
            ".\\r_scene.cpp",
            550,
            0,
            "gfxDrawMethod.emissiveTechType doesn't index TECHNIQUE_COUNT\n\t%i not in [0, %i)",
            gfxDrawMethod.emissiveTechType,
            TECHNIQUE_COUNT);
    if (r_drawDecals->current.enabled)
        surfaceCount = bmodel->surfaceCount;
    else
        surfaceCount = bmodel->surfaceCountNoDecal;
    for (count = 0; count < surfaceCount; ++count)
    {
        bspSurf = modelSurf->surf;
        material = bspSurf->material;
        iassert(rgp.sortedMaterials[material->info.drawSurf.fields.materialSortedIndex] == material);
        region = material->cameraRegion;
        if (region != 3)
        {
            if (drawSurfs[region] >= lastDrawSurfs[region])
            {
                R_WarnOncePerFrame(R_WARN_MAX_SCENE_DRAWSURFS, "R_AddBModelSurfacesCamera");
                return;
            }
            bcassert(surfId, (1 << MTL_SORT_OBJECT_ID_BITS));

            drawSurfs[region]->packed = material->info.drawSurf.packed;

            drawSurfs[region]->fields.reflectionProbeIndex = reflectionProbeIndex;
            drawSurfs[region]->fields.customIndex = bspSurf->lightmapIndex;
            drawSurfs[region]->fields.objectId = surfId;
            drawSurfs[region]->fields.primaryLightIndex = bspSurf->primaryLightIndex;

            //LODWORD(drawSurf) = ((uint8_t)reflectionProbeIndex << 16) // reflectionProbeIndex
            //    | ((bspSurf->lightmapIndex & 0x1F) << 24) // customIndex
            //    | (uint16_t)surfId // objectId
            //    | *(uint32_t *)&material->info.drawSurf.fields & 0xE0000000; // copy upper 3 bits of LODWORD

            //HIDWORD(drawSurf) = (bspSurf->primaryLightIndex << 10) // PrimaryLightIndex
            //    | HIDWORD(material->info.drawSurf.packed) & 0xFFC003FF // all other bits in HIDWORD
            //    | 0x180000; // this sets surfType to b(0110)

            drawSurfs[region]->fields.surfType = SF_BMODEL;

            ++drawSurfs[region];
        }
        ++modelSurf;
        surfId += (sizeof(BModelSurface) / sizeof(uint));
    }
}

GfxDrawSurf *__cdecl R_AddBModelSurfaces(
    BModelDrawInfo *bmodelInfo,
    const GfxBrushModel *bmodel,
    MaterialTechniqueType techType,
    GfxDrawSurf *drawSurf,
    GfxDrawSurf *lastDrawSurf)
{
    uint16_t surfaceCount; // [esp+6h] [ebp-2Ah]
    uint32_t surfId; // [esp+10h] [ebp-20h]
    const Material *material; // [esp+14h] [ebp-1Ch]
    BModelSurface *modelSurf; // [esp+20h] [ebp-10h]
    uint32_t count; // [esp+2Ch] [ebp-4h]

    iassert( bmodel );
    surfId = bmodelInfo->surfId;
    modelSurf = (BModelSurface *)((char *)frontEndDataOut + 4 * surfId);
    if (r_drawDecals->current.enabled)
        surfaceCount = bmodel->surfaceCount;
    else
        surfaceCount = bmodel->surfaceCountNoDecal;
    for (count = 0; count < surfaceCount; ++count)
    {
        if (drawSurf >= lastDrawSurf)
        {
            R_WarnOncePerFrame(R_WARN_MAX_SCENE_DRAWSURFS, "R_AddBModelSurfaces");
            return drawSurf;
        }
        material = modelSurf->surf->material;
        iassert(rgp.sortedMaterials[material->info.drawSurf.fields.materialSortedIndex] == material);
        if (Material_GetTechnique(material, techType))
        {
            bcassert(surfId, (1 << MTL_SORT_OBJECT_ID_BITS));

			drawSurf->packed = material->info.drawSurf.packed;
			drawSurf->fields.objectId = surfId;
			drawSurf->fields.surfType = SF_BMODEL;
			++drawSurf;
        }
        ++modelSurf;
        surfId += (sizeof(BModelSurface) / sizeof(uint));
    }
    return drawSurf;
}

const XSurface *__cdecl R_GetXSurface(
    const GfxModelSkinnedSurface *modelSurf,
    surfaceType_t surfType)
{
    iassert( modelSurf );
    iassert( R_IsModelSurfaceType( surfType ) );
    return modelSurf ? modelSurf->xsurf : nullptr;
}

void __cdecl R_AddXModelSurfacesCamera(
    XModelDrawInfo *modelInfo,
    const XModel *model,
    float *origin,
    uint16_t gfxEntIndex,
    uint32_t lightingHandle,
    uint8_t primaryLightIndex,
    char isShadowReceiver,
    int depthHack,
    GfxDrawSurf **drawSurfs,
    GfxDrawSurf **lastDrawSurfs,
    uint32_t reflectionProbeIndex)
{
    const XSurface *xSurf; // eax
    const XSurface *v12; // eax
    uint32_t surfId; // [esp+8h] [ebp-38h]
    int totalVertCount; // [esp+Ch] [ebp-34h]
    //__int64 drawSurf; // [esp+10h] [ebp-30h]
    int totalTriCount; // [esp+1Ch] [ebp-24h]
    Material **material; // [esp+20h] [ebp-20h]
    uint32_t subMatIndex; // [esp+24h] [ebp-1Ch]
    int skinnedCachedOffset; // [esp+28h] [ebp-18h]
    int lod; // [esp+2Ch] [ebp-14h]
    GfxModelRigidSurface *modelSurf; // [esp+30h] [ebp-10h]
    surfaceType_t surfType; // [esp+34h] [ebp-Ch]
    uint32_t region; // [esp+38h] [ebp-8h]
    uint32_t numsurfs; // [esp+3Ch] [ebp-4h]

    iassert( lightingHandle );
    totalTriCount = 0;
    totalVertCount = 0;
    iassert( model );
    surfId = modelInfo->surfId;
    modelSurf = (GfxModelRigidSurface*)((char*)frontEndDataOut + 4 * surfId);
    lod = modelInfo->lod;
    numsurfs = XModelGetSurfCount(model, lod);
    material = XModelGetSkins(model, lod);
    iassert( material );

    bcassert(reflectionProbeIndex, 1 << MTL_SORT_ENVMAP_BITS);
    bcassert(gfxDrawMethod.emissiveTechType, TECHNIQUE_COUNT);

    for (subMatIndex = 0; subMatIndex < numsurfs; ++subMatIndex)
    {
        skinnedCachedOffset = modelSurf->surf.skinnedCachedOffset;
        if (modelSurf->surf.skinnedCachedOffset == -3)
        {
            surfId += sizeof(GfxModelHiddenSurface) / sizeof(uint32_t);
            modelSurf = reinterpret_cast<GfxModelRigidSurface *>(
                reinterpret_cast<char *>(modelSurf) + sizeof(GfxModelHiddenSurface));
        }
        else
        {
            iassert( *material );
            if (rgp.sortedMaterials[(*material)->info.drawSurf.fields.materialSortedIndex] != *material)
                MyAssertHandler(
                    ".\\r_scene.cpp",
                    709,
                    0,
                    "%s",
                    "rgp.sortedMaterials[(*material)->info.drawSurf.fields.materialSortedIndex] == *material");
            region = (*material)->cameraRegion;
            if (region == 3)
            {
                surfId += (sizeof(GfxModelRigidSurface) / sizeof(uint));
                ++modelSurf;
            }
            else
            {
                if (drawSurfs[region] >= lastDrawSurfs[region])
                {
                    R_WarnOncePerFrame(R_WARN_MAX_SCENE_DRAWSURFS, "R_AddXModelSurfacesCamera");
                    break;
                }
                if (skinnedCachedOffset == -2)
                {
                    surfType = SF_BEGIN_XMODEL;
                }
                else
                {
                    if (skinnedCachedOffset != -1)
                        MyAssertHandler(
                            ".\\r_scene.cpp",
                            728,
                            0,
                            "%s\n\t(skinnedCachedOffset) = %i",
                            "(skinnedCachedOffset == (-1))",
                            skinnedCachedOffset);
                    surfType = SF_XMODEL_RIGID_SKINNED;
                }
                modelSurf->surf.info.gfxEntIndex = gfxEntIndex;
                modelSurf->surf.info.lightingHandle = lightingHandle;

                bcassert(surfId, (1 << MTL_SORT_OBJECT_ID_BITS));

                //drawSurf = (*material)->info.drawSurf.packed;

                drawSurfs[region]->packed = (*material)->info.drawSurf.packed;

                drawSurfs[region]->fields.surfType = surfType;
                drawSurfs[region]->fields.primarySortKey -= depthHack;
                
                drawSurfs[region]->fields.customIndex = isShadowReceiver;
                drawSurfs[region]->fields.reflectionProbeIndex = reflectionProbeIndex;
                drawSurfs[region]->fields.objectId = surfId;
                drawSurfs[region]->fields.primaryLightIndex = primaryLightIndex;

                //HIDWORD(drawSurf) = ((surfType & 0xF) << 18) // surfType
                //    | (((((drawSurf >> 54) & 0x3F) - depthHack) & 0x3F) << 22) // primarySortKey - depthHAck
                //    | HIDWORD(drawSurf) & 0xF003FFFF; // all bits except the 10 above

                //LODWORD(drawSurf) = ((isShadowReceiver & 0x1F) << 24) // customIndex
                //    | (reflectionProbeIndex << 16) & 0xE0FFFFFF // reflectionProbIndex
                //    | surfId // objectId
                //    | drawSurf & 0xE0000000; // top 3 bits of LODWORD
                //HIDWORD(drawSurf) = (primaryLightIndex << 10) | HIDWORD(drawSurf) & 0xFFFC03FF; // primaryLightIndex and rest of bits

                //drawSurfs[region]->packed = drawSurf;

                ++drawSurfs[region];
                if (r_showTriCounts->current.enabled)
                {
                    xSurf = R_GetXSurface(&modelSurf->surf, surfType);
                    totalTriCount += XSurfaceGetNumTris(xSurf);
                }
                else if (r_showVertCounts->current.enabled)
                {
                    v12 = R_GetXSurface(&modelSurf->surf, surfType);
                    totalVertCount += XSurfaceGetNumVerts(v12);
                }
                surfId += (sizeof(GfxModelRigidSurface) / sizeof(uint));
                ++modelSurf;
            }
        }
        ++material;
    }
    if (r_showTriCounts->current.enabled)
    {
        R_AddXModelDebugString(origin, va("%i", totalTriCount));
    }
    else if (r_showVertCounts->current.enabled)
    {
        R_AddXModelDebugString(origin, va("%i", totalVertCount));
    }
    else if (r_showSurfCounts->current.enabled)
    {
        R_AddXModelDebugString(origin, va("%i", numsurfs));
    }
}

void __cdecl R_AddXModelDebugString(const float *origin, char *string)
{
    R_AddScaledDebugString(&frontEndDataOut->debugGlobals, rg.debugViewParms, origin, colorCyan, string);
}

GfxDrawSurf *__cdecl R_AddXModelSurfaces(
    XModelDrawInfo *modelInfo,
    const XModel *model,
    MaterialTechniqueType techType,
    GfxDrawSurf *drawSurf,
    GfxDrawSurf *lastDrawSurf)
{
    uint32_t surfId; // [esp+10h] [ebp-2Ch]
    Material **material; // [esp+14h] [ebp-28h]
    uint32_t subMatIndex; // [esp+18h] [ebp-24h]
    //unsigned __int64 newDrawSurf; // [esp+1Ch] [ebp-20h]
    int skinnedCachedOffset; // [esp+28h] [ebp-14h]
    int lod; // [esp+2Ch] [ebp-10h]
    GfxModelRigidSurface *modelSurf; // [esp+30h] [ebp-Ch]
    char surfType; // [esp+34h] [ebp-8h]
    uint32_t numsurfs; // [esp+38h] [ebp-4h]

    iassert( model );
    surfId = modelInfo->surfId;
    modelSurf = (GfxModelRigidSurface *)((char *)frontEndDataOut + 4 * surfId);
    lod = modelInfo->lod;
    numsurfs = XModelGetSurfCount(model, lod);
    material = XModelGetSkins(model, lod);
    iassert( material );
    for (subMatIndex = 0; subMatIndex < numsurfs; ++subMatIndex)
    {
        skinnedCachedOffset = modelSurf->surf.skinnedCachedOffset;
        if (modelSurf->surf.skinnedCachedOffset == -3)
        {
            surfId += sizeof(GfxModelHiddenSurface) / sizeof(uint32_t);
            modelSurf = reinterpret_cast<GfxModelRigidSurface *>(
                reinterpret_cast<char *>(modelSurf) + sizeof(GfxModelHiddenSurface));
        }
        else
        {
            iassert(*material);
            iassert(rgp.sortedMaterials[(*material)->info.drawSurf.fields.materialSortedIndex] == *material);

            if (Material_GetTechnique(*material, techType))
            {
                if (drawSurf >= lastDrawSurf)
                {
                    R_WarnOncePerFrame(R_WARN_MAX_SCENE_DRAWSURFS, "R_AddXModelSurfaces");
                    return drawSurf;
                }
                if (skinnedCachedOffset == -2)
                {
                    surfType = SF_XMODEL_RIGID;
                }
                else
                {
                    iassert(skinnedCachedOffset == -1);
                    surfType = SF_XMODEL_RIGID_SKINNED;
                }

                bcassert(surfId, (1 << MTL_SORT_OBJECT_ID_BITS));

                drawSurf->packed = (*material)->info.drawSurf.packed; // copy all to start with

                drawSurf->fields.surfType = surfType;
                drawSurf->fields.objectId = surfId;
                //HIDWORD(newDrawSurf) = ((surfType & 0xF) << 18)  // surfType
                //    | HIDWORD((*material)->info.drawSurf.packed) & 0xFFC3FFFF; // rest of bits in HIDWORD
                //LODWORD(newDrawSurf) = (uint16_t)surfId  // objectID
                //    | *(uint32_t *)&(*material)->info.drawSurf.fields & 0xFFFF0000; // rest of bits in LODWORD

                //drawSurf->packed = newDrawSurf;

                ++drawSurf;
                surfId += (sizeof(GfxModelRigidSurface) / sizeof(uint));
                ++modelSurf;
            }
            else
            {
                surfId += (sizeof(GfxModelRigidSurface) / sizeof(uint));
                ++modelSurf;
            }
        }
        ++material;
    }
    return drawSurf;
}

void __cdecl R_AddDObjSurfacesCamera(
    GfxSceneEntity *sceneEnt,
    __int16 lightingHandle,
    uint8_t primaryLightIndex,
    GfxDrawSurf **drawSurfs,
    GfxDrawSurf **lastDrawSurfs)
{
    const XSurface *xSurf; // eax
    const XSurface *v6; // eax
    bool v10; // [esp+4h] [ebp-6Ch]
    uint32_t surfId; // [esp+Ch] [ebp-64h]
    int totalVertCount; // [esp+10h] [ebp-60h]
    const DObj_s *obj; // [esp+14h] [ebp-5Ch]
    //unsigned __int64 drawSurf; // [esp+18h] [ebp-58h]
    int totalTriCount; // [esp+20h] [ebp-50h]
    Material **material; // [esp+24h] [ebp-4Ch]
    XModel *model; // [esp+28h] [ebp-48h]
    uint32_t subMatIndex; // [esp+2Ch] [ebp-44h]
    uint32_t surfSize; // [esp+30h] [ebp-40h]
    int lod; // [esp+3Ch] [ebp-34h]
    uint32_t depthHack; // [esp+40h] [ebp-30h]
    char *modelSurf; // [esp+44h] [ebp-2Ch]
    bool isShadowReceiver; // [esp+48h] [ebp-28h]
    surfaceType_t surfType; // [esp+4Ch] [ebp-24h]
    uint32_t region; // [esp+50h] [ebp-20h]
    uint32_t gfxEntIndex; // [esp+54h] [ebp-1Ch]
    uint32_t numsurfs; // [esp+5Ch] [ebp-14h]
    uint32_t modelIndex; // [esp+60h] [ebp-10h]
    uint32_t modelCount; // [esp+64h] [ebp-Ch]
    int totalSurfCount; // [esp+6Ch] [ebp-4h]

    modelSurf = (char *)sceneEnt->cull.skinnedSurfs.firstSurf;
    if (!modelSurf)
        return;
    totalTriCount = 0;
    totalVertCount = 0;
    totalSurfCount = 0;
    obj = sceneEnt->obj;
    iassert( obj );
    modelCount = DObjGetNumModels(obj);

    bcassert(gfxDrawMethod.emissiveTechType, TECHNIQUE_COUNT);

    gfxEntIndex = sceneEnt->gfxEntIndex;
    if (sceneEnt->gfxEntIndex)
    {
        v10 = sc_enable->current.enabled && (frontEndDataOut->gfxEnts[gfxEntIndex].renderFxFlags & 0x100) != 0;
        isShadowReceiver = v10;
        depthHack = (frontEndDataOut->gfxEnts[gfxEntIndex].renderFxFlags & 2) != 0;
    }
    else
    {
        isShadowReceiver = 0;
        depthHack = 0;
    }
    modelIndex = 0;
LABEL_15:
    if (modelIndex < modelCount)
    {
        lod = sceneEnt->cull.lods[modelIndex];
        if (lod < 0)
            goto LABEL_14;
        model = DObjGetModel(obj, modelIndex);
        iassert( model );
        numsurfs = XModelGetSurfCount(model, lod);
        material = XModelGetSkins(model, lod);
        iassert( material );
        for (subMatIndex = 0; ; ++subMatIndex)
        {
            if (subMatIndex >= numsurfs)
            {
            LABEL_45:
                totalSurfCount += numsurfs;
            LABEL_14:
                ++modelIndex;
                goto LABEL_15;
            }
            if (*(uint32_t *)modelSurf == -2)
            {
                surfType = SF_BEGIN_XMODEL;
                surfSize = sizeof(GfxModelRigidSurface);
            }
            else
            {
                if (*(uint32_t *)modelSurf == -3)
                {
                    surfSize = sizeof(GfxModelHiddenSurface);
                    goto LABEL_22;
                }
                surfType = SF_XMODEL_SKINNED;
                surfSize = sizeof(GfxModelSkinnedSurface);
            }
            iassert(*material);
            iassert(rgp.sortedMaterials[(*material)->info.drawSurf.fields.materialSortedIndex] == *material);
            region = (*material)->cameraRegion;
            if (region != 3)
            {
                static unsigned t4ViewmodelTechniqueReports = 0;
                if (DB_IsT4WorldSession() && depthHack && t4ViewmodelTechniqueReports < 8)
                {
                    const MaterialTechniqueType selectedTechnique =
                        static_cast<MaterialTechniqueType>(frontEndDataOut->primaryLightTechType[surfType][primaryLightIndex]);
                    const MaterialTechnique *technique = Material_GetTechnique(*material, selectedTechnique);
                    Com_Printf(CON_CHANNEL_SYSTEM,
                        "T4 depth-hacked model material '%s': primary light %u selects technique %u (%s), sun-shadow available %u.\n",
                        (*material)->info.name, primaryLightIndex, static_cast<unsigned>(selectedTechnique),
                        technique ? "available" : "missing",
                        Material_GetTechnique(*material, TECHNIQUE_LIT_SUN_SHADOW) ? 1u : 0u);
                    ++t4ViewmodelTechniqueReports;
                }
                if (drawSurfs[region] >= lastDrawSurfs[region])
                {
                    R_WarnOncePerFrame(R_WARN_MAX_SCENE_DRAWSURFS, "R_AddDObjSurfacesCamera");
                    goto LABEL_45;
                }
                auto &surfaceInfo = reinterpret_cast<GfxModelSkinnedSurface *>(modelSurf)->info;
                surfaceInfo.gfxEntIndex = static_cast<uint16_t>(gfxEntIndex);
                surfaceInfo.lightingHandle = lightingHandle;
                surfId = modelSurf - (char *)frontEndDataOut;
                iassert( !(surfId & 3) );
                surfId = surfId >> 2;
                bcassert(surfId, (1 << MTL_SORT_OBJECT_ID_BITS));

                //drawSurf = (*material)->info.drawSurf.packed;

                drawSurfs[region]->packed = (*material)->info.drawSurf.packed;

                drawSurfs[region]->fields.surfType = surfType;
                drawSurfs[region]->fields.primarySortKey -= depthHack;
                drawSurfs[region]->fields.customIndex = isShadowReceiver;
                drawSurfs[region]->fields.reflectionProbeIndex = sceneEnt->reflectionProbeIndex;
                drawSurfs[region]->fields.objectId = surfId;
                drawSurfs[region]->fields.primaryLightIndex = primaryLightIndex;

                //HIDWORD(drawSurf) = ((surfType & 0xF) << 18) // surftype
                //    | (((((drawSurf >> 54) & 0x3F) - depthHack) & 0x3F) << 22) // primarySortKey
                //    | HIDWORD(drawSurf) & 0xF003FFFF; // all bits except the 10 we just set
                //LODWORD(drawSurf) = ((isShadowReceiver & 0x1F) << 24) // customIndex
                    //| (sceneEnt->reflectionProbeIndex << 16) & 0xE0FFFFFF
                    //| (uint16_t)surfIda
                    //| drawSurf & 0xE0000000; // top 3 bits
                //HIDWORD(drawSurf) = (primaryLightIndex << 10) | HIDWORD(drawSurf) & 0xFFFC03FF;

                //drawSurfs[region]->packed = drawSurf;
                ++drawSurfs[region];
                if (r_showTriCounts->current.enabled)
                {
                    xSurf = R_GetXSurface(
                        reinterpret_cast<const GfxModelSkinnedSurface *>(modelSurf),
                        surfType);
                    totalTriCount += XSurfaceGetNumTris(xSurf);
                }
                else if (r_showVertCounts->current.enabled)
                {
                    v6 = R_GetXSurface(
                        reinterpret_cast<const GfxModelSkinnedSurface *>(modelSurf),
                        surfType);
                    totalVertCount += XSurfaceGetNumVerts(v6);
                }
            }
        LABEL_22:
            ++material;
            modelSurf += surfSize;
        }
    }
    if (r_showTriCounts->current.enabled)
    {
        R_AddXModelDebugString(sceneEnt->placement.base.origin, va("%i", totalTriCount));
    }
    else if (r_showVertCounts->current.enabled)
    {
        R_AddXModelDebugString(sceneEnt->placement.base.origin, va("%i", totalVertCount));
    }
    else if (r_showSurfCounts->current.enabled)
    {
        R_AddXModelDebugString(sceneEnt->placement.base.origin, va("%i", totalSurfCount));
    }
}

GfxDrawSurf *__cdecl R_AddDObjSurfaces(
    GfxSceneEntity *sceneEnt,
    MaterialTechniqueType techType,
    GfxDrawSurf *drawSurf,
    GfxDrawSurf *lastDrawSurf)
{
    uint32_t surfId; // [esp+10h] [ebp-50h]
    const DObj_s *obj; // [esp+14h] [ebp-4Ch]
    Material **material; // [esp+18h] [ebp-48h]
    XModel *model; // [esp+1Ch] [ebp-44h]
    uint32_t subMatIndex; // [esp+20h] [ebp-40h]
    uint32_t surfSize; // [esp+24h] [ebp-3Ch]
    GfxDrawSurf newDrawSurf; // [esp+28h] [ebp-38h]
    int lod; // [esp+38h] [ebp-28h]
    uint32_t depthHack; // [esp+3Ch] [ebp-24h]
    char *modelSurf; // [esp+40h] [ebp-20h]
    char surfType; // [esp+44h] [ebp-1Ch]
    uint32_t numsurfs; // [esp+50h] [ebp-10h]
    uint32_t modelIndex; // [esp+54h] [ebp-Ch]
    uint32_t modelCount; // [esp+58h] [ebp-8h]

    modelSurf = (char *)sceneEnt->cull.skinnedSurfs.firstSurf;
    if (!modelSurf)
        return drawSurf;
    obj = sceneEnt->obj;
    iassert( obj );
    modelCount = DObjGetNumModels(obj);
    if (sceneEnt->gfxEntIndex)
        depthHack = (frontEndDataOut->gfxEnts[sceneEnt->gfxEntIndex].renderFxFlags & 2) != 0;
    else
        depthHack = 0;
    for (modelIndex = 0; modelIndex < modelCount; ++modelIndex)
    {
        lod = sceneEnt->cull.lods[modelIndex];
        if (lod >= 0)
        {
            model = DObjGetModel(obj, modelIndex);
            iassert( model );
            numsurfs = XModelGetSurfCount(model, lod);
            material = XModelGetSkins(model, lod);
            iassert( material );
            subMatIndex = 0;
        LABEL_18:
            if (subMatIndex >= numsurfs)
                continue;
            if (*(uint32_t *)modelSurf == -2)
            {
                surfType = SF_XMODEL_RIGID;
                surfSize = sizeof(GfxModelRigidSurface);
            }
            else
            {
                if (*(uint32_t *)modelSurf == -3)
                {
                    surfSize = sizeof(GfxModelHiddenSurface);
                LABEL_17:
                    ++subMatIndex;
                    ++material;
                    modelSurf += surfSize;
                    goto LABEL_18;
                }
                surfType = SF_XMODEL_SKINNED;
                surfSize = sizeof(GfxModelSkinnedSurface);
            }
            iassert(*material);
            iassert(rgp.sortedMaterials[(*material)->info.drawSurf.fields.materialSortedIndex] == *material);
            if (Material_GetTechnique(*material, techType))
            {
                if (drawSurf >= lastDrawSurf)
                {
                    R_WarnOncePerFrame(R_WARN_MAX_SCENE_DRAWSURFS, "R_AddDObjSurfaces");
                    continue;
                }
                surfId = modelSurf - (char *)frontEndDataOut;
                iassert(!(surfId & 3));

                surfId = surfId / 4;
                iassert(surfId < (1 << MTL_SORT_OBJECT_ID_BITS));

                newDrawSurf = (*material)->info.drawSurf;

                drawSurf->packed = newDrawSurf.packed; // LWSS: see explanation below, it basically copies the whole thing and sets a few custom fields.

                drawSurf->fields.objectId = (unsigned short)surfId;
                //*(uint32_t *)&drawSurf->fields = (uint16_t)surfIda  // set lower 16 (objectId)
                //    | *(uint32_t *)&newDrawSurf.fields & 0xFFFF0000; // Copy the higher 2 bytes (bits 16-32)
                
                drawSurf->fields.surfType = surfType;
                drawSurf->fields.primarySortKey = (newDrawSurf.fields.primarySortKey - depthHack);

                // HIDWORD(drawSurf->packed) = // Adds << 32 to all below
                //     ((surfType & 0xF) << 18) // surfType
                //     | (((((newDrawSurf.packed >> 54) & 0x3F) - depthHack) & 0x3F) << 22) // newDrawSurf.primarySortKey - depthhack
                //     | HIDWORD(newDrawSurf.packed) & 0xF003FFFF; // Copy everything higher than 32 except for 10bits (Surftype and primarySortKey, we did those already)

                ++drawSurf;
            }
            goto LABEL_17;
        }
    }
    return drawSurf;
}

bool __cdecl R_EndFencePending()
{
    _BYTE v2[4]; // [esp+Ch] [ebp-4h] BYREF

    return frontEndDataOut->endFence && frontEndDataOut->endFence->GetData(v2, 4u, 1u) == 1;
}

void __cdecl R_SetEndTime(int endTime)
{
    rg.endTime = endTime;
}

void __cdecl R_WaitEndTime()
{
    //KISAK_NULLSUB();
    PROF_SCOPED("MaxFPSSpin");

    while ((int)(Sys_Milliseconds() - rg.endTime) < 0)
        NET_Sleep(1);
}

void __cdecl R_InitScene()
{
    scene.drawSurfs[0] = (GfxDrawSurf *)&scene;
    scene.drawSurfs[1] = scene.smodelDrawSurfsLight;
    scene.drawSurfs[2] = scene.entDrawSurfsLight;
    scene.drawSurfs[3] = scene.bspDrawSurfsDecal;
    scene.drawSurfs[4] = scene.smodelDrawSurfsDecal;
    scene.drawSurfs[5] = scene.entDrawSurfsDecal;
    scene.drawSurfs[6] = scene.fxDrawSurfsLight;
    scene.drawSurfs[7] = scene.fxDrawSurfsLightAuto;
    scene.drawSurfs[8] = scene.fxDrawSurfsLightDecal;
    scene.drawSurfs[9] = scene.bspDrawSurfsEmissive;
    scene.drawSurfs[10] = scene.smodelDrawSurfsEmissive;
    scene.drawSurfs[11] = scene.entDrawSurfsEmissive;
    scene.drawSurfs[12] = scene.fxDrawSurfsEmissive;
    scene.drawSurfs[13] = scene.fxDrawSurfsEmissiveAuto;
    scene.drawSurfs[14] = scene.fxDrawSurfsEmissiveDecal;
    scene.drawSurfs[15] = scene.bspSunShadowDrawSurfs0;
    scene.drawSurfs[16] = scene.smodelSunShadowDrawSurfs0;
    scene.drawSurfs[17] = scene.entSunShadowDrawSurfs0;
    scene.drawSurfs[18] = scene.bspSunShadowDrawSurfs1;
    scene.drawSurfs[19] = scene.smodelSunShadowDrawSurfs1;
    scene.drawSurfs[20] = scene.entSunShadowDrawSurfs1;
    scene.drawSurfs[21] = scene.bspSpotShadowDrawSurfs0;
    scene.drawSurfs[22] = scene.smodelSpotShadowDrawSurfs0;
    scene.drawSurfs[23] = scene.entSpotShadowDrawSurfs0;
    scene.drawSurfs[24] = scene.bspSpotShadowDrawSurfs1;
    scene.drawSurfs[25] = scene.smodelSpotShadowDrawSurfs1;
    scene.drawSurfs[26] = scene.entSpotShadowDrawSurfs1;
    scene.drawSurfs[27] = scene.bspSpotShadowDrawSurfs2;
    scene.drawSurfs[28] = scene.smodelSpotShadowDrawSurfs2;
    scene.drawSurfs[29] = scene.entSpotShadowDrawSurfs2;
    scene.drawSurfs[30] = scene.bspSpotShadowDrawSurfs3;
    scene.drawSurfs[31] = scene.smodelSpotShadowDrawSurfs3;
    scene.drawSurfs[32] = scene.entSpotShadowDrawSurfs3;
    scene.drawSurfs[33] = scene.shadowDrawSurfs;
    scene.maxDrawSurfCount[0] = 0x2000;
    scene.maxDrawSurfCount[1] = 0x2000;
    scene.maxDrawSurfCount[2] = 0x2000;
    scene.maxDrawSurfCount[3] = 512;
    scene.maxDrawSurfCount[4] = 512;
    scene.maxDrawSurfCount[5] = 512;
    scene.maxDrawSurfCount[6] = 0x2000;
    scene.maxDrawSurfCount[7] = 0x2000;
    scene.maxDrawSurfCount[8] = 0x2000;
    scene.maxDrawSurfCount[9] = 0x2000;
    scene.maxDrawSurfCount[10] = 0x2000;
    scene.maxDrawSurfCount[11] = 0x2000;
    scene.maxDrawSurfCount[12] = 0x2000;
    scene.maxDrawSurfCount[13] = 0x2000;
    scene.maxDrawSurfCount[14] = 0x2000;
    scene.maxDrawSurfCount[15] = 4096;
    scene.maxDrawSurfCount[16] = 4096;
    scene.maxDrawSurfCount[17] = 4096;
    scene.maxDrawSurfCount[18] = 0x2000;
    scene.maxDrawSurfCount[19] = 0x2000;
    scene.maxDrawSurfCount[20] = 0x2000;
    scene.maxDrawSurfCount[21] = 256;
    scene.maxDrawSurfCount[22] = 256;
    scene.maxDrawSurfCount[23] = 512;
    scene.maxDrawSurfCount[24] = 256;
    scene.maxDrawSurfCount[25] = 256;
    scene.maxDrawSurfCount[26] = 512;
    scene.maxDrawSurfCount[27] = 256;
    scene.maxDrawSurfCount[28] = 256;
    scene.maxDrawSurfCount[29] = 512;
    scene.maxDrawSurfCount[30] = 256;
    scene.maxDrawSurfCount[31] = 256;
    scene.maxDrawSurfCount[32] = 512;
    scene.maxDrawSurfCount[33] = 512;
}

void __cdecl R_ClearScene(uint32_t localClientNum)
{
#if defined(KISAK_MP) && defined(KISAK_UNIFIED_T5_PROVIDER)
    R_ClearT5Characters(localClientNum);
#endif
    uint32_t viewIndex; // [esp+0h] [ebp-4h]

    iassert( rg.inFrame );
    iassert( Sys_IsMainThread() || Sys_IsRenderThread() );
    scene.dpvs.localClientNum = localClientNum;
    Com_Memset(scene.sceneDObj, 0, sizeof(GfxSceneEntity) * scene.sceneDObjCount);
    Com_Memset(scene.sceneModel, 0, sizeof(GfxSceneModel) * scene.sceneModelCount);
    Com_Memset(scene.sceneBrush, 0, sizeof(GfxSceneBrush) * scene.sceneBrushCount);
    scene.addedLightCount = 0;
    memset((uint8_t *)scene.drawSurfCount, 0, sizeof(scene.drawSurfCount));
    for (viewIndex = 0; viewIndex < 7; ++viewIndex)
        Com_Memset((uint32_t *)scene.sceneModelVisData[viewIndex], 1, scene.sceneModelCount);
    scene.sceneDObjCount = 0;
    scene.sceneModelCount = 0;
    scene.sceneBrushCount = 0;
    // Entity indices and per-view visibility belong to the scene, not the
    // IW3 world. T4 sessions also submit native entities and need that state
    // reset even though they have no IW3 world-cell arrays.
    if (rgp.world || DB_IsT4WorldSession() || DB_IsIW4WorldSession() || JSG_T5IsGameplayWorld())
        R_ClearDpvsScene();
}

void __cdecl R_SetSceneLocalClientNum(uint32_t localClientNum)
{
    iassert(localClientNum < gfxCfg.maxClientViews);
    scene.dpvs.localClientNum = localClientNum;
}

uint32_t __cdecl R_GetLocalClientNum()
{
    return scene.dpvs.localClientNum;
}

void __cdecl R_SetLodOrigin(const refdef_s *refdef)
{
    if (r_lockPvs->modified)
    {
        Dvar_ClearModified((dvar_t*)r_lockPvs);
        R_SetViewParmsForScene(refdef, &lockPvsViewParms);
    }
    R_UpdateLodParms(refdef, &rg.lodParms);
    scene.def.viewOffset[0] = refdef->viewOffset[0];
    scene.def.viewOffset[1] = refdef->viewOffset[1];
    scene.def.viewOffset[2] = refdef->viewOffset[2];
    scene.def.time = refdef->time;
    scene.def.floatTime = (double)scene.def.time * EQUAL_EPSILON;
    R_UpdateFrameFog();
    // T4 worlds have no IW3 sun state, but server fog still feeds shared
    // CoD4 techniques used by co-op models and effects. Keep the fog frame
    // state current while leaving native T4 sun updates on their own path.
    static bool reportedMissingIw3World = false;
    if (DB_IsT4WorldSession() || DB_IsIW4WorldSession() || JSG_T5IsGameplayWorld())
    {
        reportedMissingIw3World = false;
    }
    else if (rgp.world)
    {
        reportedMissingIw3World = false;
        R_UpdateFrameSun();
    }
    else if (!reportedMissingIw3World)
    {
        Com_Printf(CON_CHANNEL_GFX,
            "R_SetLodOrigin: skipped CoD4 sun update because rgp.world is unavailable.\n");
        reportedMissingIw3World = true;
    }
}

void R_UpdateFrameFog()
{
    GfxFog *p_fogSettings; // edx
    float lerpPos; // [esp+8h] [ebp-8h]
    int fadeTime; // [esp+Ch] [ebp-4h]

    if (!frontEndDataOut->viewInfoCount)
    {
        if (scene.def.time < rg.fogSettings[4].finishTime)
        {
            fadeTime = rg.fogSettings[4].finishTime - rg.fogSettings[4].startTime;
            if (rg.fogSettings[4].finishTime - rg.fogSettings[4].startTime <= 0)
                fadeTime = 1;
            lerpPos = (double)(scene.def.time - rg.fogSettings[4].startTime) / (double)fadeTime;
            if (lerpPos > 1.0)
                lerpPos = 1.0;
            rg.fogSettings[2].fogStart = (rg.fogSettings[4].fogStart - rg.fogSettings[3].fogStart) * lerpPos
                + rg.fogSettings[3].fogStart;
            rg.fogSettings[2].density = (rg.fogSettings[4].density - rg.fogSettings[3].density) * lerpPos
                + rg.fogSettings[3].density;
            rg.fogSettings[2].color.array[0] = LerpByte(
                rg.fogSettings[3].color.array[0],
                rg.fogSettings[4].color.array[0],
                lerpPos);
            rg.fogSettings[2].color.array[1] = LerpByte(
                rg.fogSettings[3].color.array[1],
                rg.fogSettings[4].color.array[1],
                lerpPos);
            rg.fogSettings[2].color.array[2] = LerpByte(
                rg.fogSettings[3].color.array[2],
                rg.fogSettings[4].color.array[2],
                lerpPos);
            rg.fogSettings[2].color.array[3] = LerpByte(
                rg.fogSettings[3].color.array[3],
                rg.fogSettings[4].color.array[3],
                lerpPos);
        }
        else
        {
            rg.fogSettings[2] = rg.fogSettings[4];
        }
    }
    if (rg.fogIndex)
    {
        frontEndDataOut->fogSettings = rg.fogSettings[2];
    }
    else
    {
        p_fogSettings = &frontEndDataOut->fogSettings;
        frontEndDataOut->fogSettings.startTime = 0;
        p_fogSettings->finishTime = 0;
        p_fogSettings->color.packed = 0;
        p_fogSettings->fogStart = 0.0;
        p_fogSettings->density = 0.0;
    }
}

uint8_t __cdecl LerpByte(uint8_t from, uint8_t to, float frac)
{
    return (int)((double)from + (double)(to - from) * frac);
}

void __cdecl R_SetViewParmsForScene(const refdef_s *refdef, GfxViewParms *viewParms)
{
    float DefaultNearClip; // [esp+Ch] [ebp-24h]

    memset((uint8_t *)viewParms, 0, sizeof(GfxViewParms));
    viewParms->origin[0] = refdef->vieworg[0];
    viewParms->origin[1] = refdef->vieworg[1];
    viewParms->origin[2] = refdef->vieworg[2];
    viewParms->origin[3] = 1.0;
    viewParms->axis[0][0] = refdef->viewaxis[0][0];
    viewParms->axis[0][1] = refdef->viewaxis[0][1];
    viewParms->axis[0][2] = refdef->viewaxis[0][2];
    viewParms->axis[1][0] = refdef->viewaxis[1][0];
    viewParms->axis[1][1] = refdef->viewaxis[1][1];
    viewParms->axis[1][2] = refdef->viewaxis[1][2];
    viewParms->axis[2][0] = refdef->viewaxis[2][0];
    viewParms->axis[2][1] = refdef->viewaxis[2][1];
    viewParms->axis[2][2] = refdef->viewaxis[2][2];
    MatrixForViewer(viewParms->viewMatrix.m, viewParms->origin, viewParms->axis);
    if (refdef->zNear <= 0.0)
        DefaultNearClip = R_GetDefaultNearClip();
    else
        DefaultNearClip = refdef->zNear;
    viewParms->zNear = DefaultNearClip;
    iassert( viewParms->zNear );
    R_SetupProjection(refdef->tanHalfFovX, refdef->tanHalfFovY, viewParms);
    R_SetupViewProjectionMatrices(viewParms);
}

void __cdecl R_SetupProjection(float tanHalfFovX, float tanHalfFovY, GfxViewParms *viewParms)
{
    InfinitePerspectiveMatrix(viewParms->projectionMatrix.m, tanHalfFovX, tanHalfFovY, viewParms->zNear);
    viewParms->depthHackNearClip = -r_znear_depthhack->current.value;
}

bool R_UpdateFrameSun()
{
    bool result; // eax
    bool v1; // [esp+10h] [ebp-24h]
    int v2; // [esp+14h] [ebp-20h]
    int v3; // [esp+18h] [ebp-1Ch]
    float *color; // [esp+2Ch] [ebp-8h]
    float *dir; // [esp+30h] [ebp-4h]

    iassert( rgp.world );
    iassert( rgp.world->sunLight );
    memcpy(&frontEndDataOut->sunLight, rgp.world->sunLight, sizeof(frontEndDataOut->sunLight));
    if (rg.useSunDirOverride)
    {
        if (rg.useSunDirLerp)
        {
            R_LerpDir(
                rg.sunDirOverride,
                rg.sunDirOverrideTarget,
                rg.sunDirLerpBeginTime,
                rg.sunDirLerpEndTime,
                scene.def.time,
                frontEndDataOut->sunLight.dir);
        }
        else
        {
            dir = frontEndDataOut->sunLight.dir;
            frontEndDataOut->sunLight.dir[0] = rg.sunDirOverride[0];
            dir[1] = rg.sunDirOverride[1];
            dir[2] = rg.sunDirOverride[2];
        }
    }
    if (rg.useSunLightOverride)
    {
        color = frontEndDataOut->sunLight.color;
        frontEndDataOut->sunLight.color[0] = rg.sunLightOverride[0];
        color[1] = rg.sunLightOverride[1];
        color[2] = rg.sunLightOverride[2];
    }
    v2 = 0;
    const DvarValue &dvarVal = r_lightTweakSunDirection->current;
    if (sm_enable->current.enabled)
    {
        if (rg.useSunDirOverride
            || ((r_lightTweakSunDirection->reset.vector[0] != r_lightTweakSunDirection->current.vector[0]
                || r_lightTweakSunDirection->reset.vector[1] != r_lightTweakSunDirection->current.vector[1]
                || r_lightTweakSunDirection->reset.vector[2] != r_lightTweakSunDirection->current.vector[2])
                ? (v3 = 0)
                : (v3 = 1),
                !v3))
        {
            v2 = 1;
        }
    }
    frontEndDataOut->prim.hasSunDirChanged = v2;
    v1 = rg.useSunDirOverride
        || AngleDelta(r_lightTweakSunDirection->current.vector[0], r_lightTweakSunDirection->reset.vector[0]) > 5.0
        || AngleDelta(r_lightTweakSunDirection->current.vector[1], r_lightTweakSunDirection->reset.vector[1]) > 5.0;
    result = v1;
    frontEndDataOut->hasApproxSunDirChanged = v1;
    return result;
}

void __cdecl R_LerpDir(
    const float *dirBegin,
    const float *dirEnd,
    int beginLerpTime,
    int endLerpTime,
    int currTime,
    float *result)
{
    float fraction; // [esp+8h] [ebp-28h]
    float v7; // [esp+Ch] [ebp-24h]
    float v8; // [esp+10h] [ebp-20h]
    float v9; // [esp+28h] [ebp-8h]
    float lerpFraction; // [esp+2Ch] [ebp-4h]

    iassert( endLerpTime > beginLerpTime );
    lerpFraction = (double)(currTime - beginLerpTime) / (double)(endLerpTime - beginLerpTime);
    v8 = lerpFraction - 1.0;
    if (v8 < 0.0)
        v9 = (double)(currTime - beginLerpTime) / (double)(endLerpTime - beginLerpTime);
    else
        v9 = 1.0;
    v7 = 0.0 - lerpFraction;
    if (v7 < 0.0)
        fraction = v9;
    else
        fraction = 0.0;
    Vec3Lerp(dirBegin, dirEnd, fraction, result);
    Vec3Normalize(result);
}

void __cdecl R_UpdateLodParms(const refdef_s *refdef, GfxLodParms *lodParms)
{
    float v2; // [esp+8h] [ebp-18h]
    float value; // [esp+14h] [ebp-Ch]
    float invFovScale; // [esp+1Ch] [ebp-4h]

    if (r_lockPvs->current.enabled)
    {
        lodParms->origin[0] = lockPvsViewParms.origin[0];
        lodParms->origin[1] = lockPvsViewParms.origin[1];
        lodParms->origin[2] = lockPvsViewParms.origin[2];
    }
    else
    {
        lodParms->origin[0] = refdef->vieworg[0];
        lodParms->origin[1] = refdef->vieworg[1];
        lodParms->origin[2] = refdef->vieworg[2];
    }
    invFovScale = refdef->tanHalfFovY * 2.118673086166382;
    value = r_lodBiasRigid->current.value;
    lodParms->ramp[0].scale = r_lodScaleRigid->current.value * invFovScale;
    lodParms->ramp[0].bias = value * invFovScale;
    v2 = r_lodBiasSkinned->current.value;
    lodParms->ramp[1].scale = r_lodScaleSkinned->current.value * invFovScale;
    lodParms->ramp[1].bias = v2 * invFovScale;
    lodParms->valid = 1;
}

void __cdecl R_CorrectLodScale(const refdef_s *refdef)
{
    R_UpdateLodParms(refdef, &rg.correctedLodParms);
}

static void R_GenerateProviderView(const GfxSceneParms *sceneParms,
    const GfxViewParms *viewParmsDpvs, const GfxViewParms *viewParmsDraw);

static const std::vector<GfxLight> *R_GetT4ProviderPrimaryLights(const T4OatGfxWorldView *worldView)
{
    struct PrimaryLightCache
    {
        const Zone *zone = nullptr;
        const T4::GfxWorld *world = nullptr;
        char mapName[128]{};
        bool attempted = false;
        bool valid = false;
        std::vector<GfxLight> lights;
    };
    static PrimaryLightCache cache;

    const MapSessionDescriptor &session = DB_GetMapSessionDescriptor();
    if (!DB_IsT4CoopSession() || !worldView || !worldView->zone || !worldView->world)
        return nullptr;

    char sessionMapName[128]{};
    I_strncpyz(sessionMapName, session.mapName.c_str(), sizeof(sessionMapName));
    if (cache.zone != worldView->zone || cache.world != worldView->world || I_stricmp(cache.mapName, sessionMapName))
    {
        cache.zone = worldView->zone;
        cache.world = worldView->world;
        I_strncpyz(cache.mapName, sessionMapName, sizeof(cache.mapName));
        cache.attempted = true;
        cache.valid = false;
        cache.lights.clear();

        T4OatPrimaryLight firstLight{};
        uint32_t primaryLightCount = 0;
        const T4OatPrimaryLightStatus firstStatus = DB_T4OatGetPrimaryLight(0, firstLight, &primaryLightCount);
        if (firstStatus == T4OatPrimaryLightStatus::VALID && primaryLightCount > 0 && primaryLightCount <= 255)
        {
            std::vector<GfxLight> converted(primaryLightCount);
            bool valid = true;
            for (uint32_t index = 0; index < primaryLightCount; ++index)
            {
                T4OatPrimaryLight source{};
                const T4OatPrimaryLightStatus status = index == 0
                    ? firstStatus
                    : DB_T4OatGetPrimaryLight(index, source, nullptr);
                if (index == 0)
                    source = firstLight;
                if (status != T4OatPrimaryLightStatus::VALID || source.type > GFX_LIGHT_TYPE_OMNI)
                {
                    Com_PrintWarning(CON_CHANNEL_GFX,
                        "T4 provider primary-light table is invalid at index %u (status %u, type %u); keeping bounded sun lighting.\n",
                        index, static_cast<unsigned int>(status), static_cast<unsigned int>(source.type));
                    valid = false;
                    break;
                }

                GfxLight &light = converted[index];
                light.type = source.type;
                light.canUseShadowMap = source.canUseShadowMap;
                light.exponent = source.exponent;
                memcpy(light.color, source.color, sizeof(light.color));
                memcpy(light.dir, source.dir, sizeof(light.dir));
                memcpy(light.origin, source.origin, sizeof(light.origin));
                light.radius = source.radius;
                light.cosHalfFovOuter = source.cosHalfFovOuter;
                light.cosHalfFovInner = source.cosHalfFovInner;
                if (light.type != GFX_LIGHT_TYPE_DIR)
                {
                    const T4::GfxLightDef *sourceDef = DB_T4OatFindLightDef(source.defName.c_str());
                    light.def = R_T4Preview_GetLightDef(sourceDef);
                    if (!light.def)
                    {
                        // The native DObj light setup requires a valid
                        // attenuation definition even when a WaW asset is
                        // missing. Keep the sampled light geometry and use
                        // the renderer's registered dynamic falloff only as
                        // a bounded rendering fallback.
                        static bool warnedAboutT4LightDefFallback = false;
                        if (!warnedAboutT4LightDefFallback)
                        {
                            Com_PrintWarning(CON_CHANNEL_GFX,
                                "T4 primary light %u ('%s') has no adapted attenuation definition; using native dynamic falloff.\n",
                                index, source.defName.empty() ? "<unnamed>" : source.defName.c_str());
                            warnedAboutT4LightDefFallback = true;
                        }
                        light.def = rgp.dlightDef;
                    }
                }
                // T4 light definitions remain Zone-owned and are not IW3
                // GfxLightDef assets. Their attenuation images are adapted
                // into renderer-owned native definitions for DObj lighting;
                // provider shadow maps continue to use the separately
                // supplied T4 sun.
            }

            if (valid)
            {
                // Index zero is the engine's no-primary-light sentinel.
                converted[0] = {};
                cache.lights.swap(converted);
                cache.valid = true;
            }
        }
        else
        {
            Com_PrintWarning(CON_CHANNEL_GFX,
                "T4 provider primary-light table is unavailable (status %u, count %u); keeping bounded sun lighting.\n",
                static_cast<unsigned int>(firstStatus), primaryLightCount);
        }
    }

    return cache.attempted && cache.valid ? &cache.lights : nullptr;
}

void __cdecl R_RenderScene(const refdef_s *refdef)
{
    GfxViewParms *dpvs; // [esp+0h] [ebp-E8h]
    GfxSceneParms sceneParms; // [esp+40h] [ebp-A8h] BYREF
    GfxViewParms *viewParmsDraw; // [esp+E4h] [ebp-4h]
    static unsigned int splitRenderDiagnosticCount[GFX_MAX_CLIENT_VIEWS] = {};
    static uint32_t splitRenderVerboseFrame[GFX_MAX_CLIENT_VIEWS] = {};
    static bool splitRenderVerboseSeen[GFX_MAX_CLIENT_VIEWS] = {};

    iassert( refdef->tanHalfFovX > 0 );
    iassert( refdef->tanHalfFovY > 0 );
    iassert( refdef->height > 0 );
    iassert( refdef->width > 0 );
    if (refdef->localClientNum >= gfxCfg.maxClientViews)
        MyAssertHandler(
            ".\\r_scene.cpp",
            2635,
            0,
            "refdef->localClientNum doesn't index gfxCfg.maxClientViews\n\t%i not in [0, %i)",
            refdef->localClientNum,
            gfxCfg.maxClientViews);
    if (rg.registered && !r_norefresh->current.enabled)
    {
        PROF_SCOPED("R_RenderScene");

        if (r_logFile->current.integer)
            RB_LogPrint("====== R_RenderScene ======\n");
        if (!rgp.world && !DB_IsT4WorldSession() && !DB_IsIW4WorldSession() && !JSG_T5IsGameplayWorld())
            Com_Error(ERR_DROP, "R_RenderScene: NULL worldmodel");
        rg.viewOrg[0] = refdef->vieworg[0];
        rg.viewOrg[1] = refdef->vieworg[1];
        rg.viewOrg[2] = refdef->vieworg[2];
        rg.viewDir[0] = refdef->viewaxis[0][0];
        rg.viewDir[1] = refdef->viewaxis[0][1];
        rg.viewDir[2] = refdef->viewaxis[0][2];
        viewParmsDraw = R_AllocViewParms();
        R_SetViewParmsForScene(refdef, viewParmsDraw);
        R_SetSceneParms(refdef, &sceneParms);
        R_CorrectLodScale(refdef);
        iassert( scene.def.time == refdef->time );
        iassert( rg.lodParms.valid );
        const dvar_s *splitRenderProbe = Dvar_FindVar("iw3_campaign_splitScreenCGameProbe");
        const dvar_s *splitRenderDiagnostics = Dvar_FindVar("iw3_campaign_splitScreenDiagnostics");
        const int splitRenderClient = static_cast<int>(refdef->localClientNum);
        const bool splitRenderVerboseEnabled = splitRenderDiagnostics
            && splitRenderDiagnostics->type == DVAR_TYPE_BOOL && splitRenderDiagnostics->current.enabled;
        const bool logSplitRender = splitRenderProbe && splitRenderProbe->type == DVAR_TYPE_BOOL
            && splitRenderProbe->current.enabled && CL_IsCampaignBotViewActive(splitRenderClient)
            && splitRenderClient >= 0 && splitRenderClient < GFX_MAX_CLIENT_VIEWS
            && splitRenderDiagnosticCount[splitRenderClient] < 2;
        const bool logSplitRenderVerbose = splitRenderVerboseEnabled && CL_IsCampaignBotViewActive(splitRenderClient)
            && splitRenderClient >= 0 && splitRenderClient < GFX_MAX_CLIENT_VIEWS
            && (!splitRenderVerboseSeen[splitRenderClient]
                || rg.frontEndFrameCount - splitRenderVerboseFrame[splitRenderClient] >= 60);
        const bool logSplitRenderDetail = logSplitRender || logSplitRenderVerbose;
        const int splitRenderViewIndex = rg.viewInfoCount;
        if (logSplitRenderDetail)
        {
            if (logSplitRenderVerbose)
            {
                const cg_s *clientGame = CG_GetLocalClientGlobals(splitRenderClient);
                const playerState_s *predicted = clientGame ? &clientGame->predictedPlayerState : nullptr;
                Com_Printf(CON_CHANNEL_GFX,
                    "IW3 split camera: client=%u rendererFrame=%u frameData=%p viewport=[%d,%d %dx%d] camera=[%.2f %.2f %.2f] axis0=[%.4f %.4f %.4f] axis1=[%.4f %.4f %.4f] predictedOrigin=[%.2f %.2f %.2f] predictedAngles=[%.2f %.2f %.2f] time=%d.\n",
                    refdef->localClientNum, frontEndDataOut->frameCount, frontEndDataOut,
                    sceneParms.displayViewport.x, sceneParms.displayViewport.y,
                    sceneParms.displayViewport.width, sceneParms.displayViewport.height,
                    refdef->vieworg[0], refdef->vieworg[1], refdef->vieworg[2],
                    refdef->viewaxis[0][0], refdef->viewaxis[0][1], refdef->viewaxis[0][2],
                    refdef->viewaxis[1][0], refdef->viewaxis[1][1], refdef->viewaxis[1][2],
                    predicted ? predicted->origin[0] : 0.0f,
                    predicted ? predicted->origin[1] : 0.0f,
                    predicted ? predicted->origin[2] : 0.0f,
                    predicted ? predicted->viewangles[0] : 0.0f,
                    predicted ? predicted->viewangles[1] : 0.0f,
                    predicted ? predicted->viewangles[2] : 0.0f,
                    refdef->time);
            }
            else
            {
                Com_Printf(CON_CHANNEL_GFX,
                    "IW3 split render submission: client=%u view=%d viewport=[%d,%d %dx%d] camera=[%.1f %.1f %.1f] forward=[%.3f %.3f %.3f] fovTan=[%.3f %.3f] world=%p T4=%d.\n",
                    refdef->localClientNum, splitRenderViewIndex,
                    sceneParms.displayViewport.x, sceneParms.displayViewport.y,
                    sceneParms.displayViewport.width, sceneParms.displayViewport.height,
                    refdef->vieworg[0], refdef->vieworg[1], refdef->vieworg[2],
                    refdef->viewaxis[0][0], refdef->viewaxis[0][1], refdef->viewaxis[0][2],
                    refdef->tanHalfFovX, refdef->tanHalfFovY, rgp.world, DB_IsT4WorldSession() ? 1 : 0);
            }
        }
        if (r_lockPvs->current.enabled)
            dpvs = &lockPvsViewParms;
        else
            dpvs = viewParmsDraw;
#if defined(KISAK_MP) && defined(KISAK_UNIFIED_T5_PROVIDER)
        const int t5ViewIndex=rg.viewInfoCount;
#endif
        if (DB_IsT4WorldSession() || DB_IsIW4WorldSession() || JSG_T5IsGameplayWorld())
        {
            const int index = rg.viewInfoCount;
            R_GenerateProviderView(&sceneParms, dpvs, viewParmsDraw);
            auto &view = frontEndDataOut->viewInfo[index];
            view.t5GameplayCamera = {};
            if (JSG_T5IsGameplayWorld() && !T5GameplayCameraFromRefdef(*refdef, viewParmsDraw->zNear, view.t5GameplayCamera))
                Com_Error(ERR_DROP, "T5 gameplay refdef is invalid");
        }
        else
            R_GenerateSortedDrawSurfs(&sceneParms, dpvs, viewParmsDraw);
#if defined(KISAK_MP) && defined(KISAK_UNIFIED_T5_PROVIDER)
        if(t5ViewIndex<frontEndDataOut->viewInfoCount)
        {
            auto &view=frontEndDataOut->viewInfo[t5ViewIndex];
            view.t5CharacterCount=R_CopyT5Characters(scene.dpvs.localClientNum,view.t5Characters);
            if(view.t5CharacterCount)
            {
                T5GameplayCameraFromRefdef(*refdef,viewParmsDraw->zNear,view.t5GameplayCamera);
                // Viewmodel geometry uses the depth-hack near plane. The
                // world near plane can clip authored first-person surfaces.
                view.t5GameplayCamera.viewModelNearClip=r_znear_depthhack->current.value;
            }
        }
#endif
#ifdef KISAK_MP
        extern void CG_CaptureCargoRideRenderer(const refdef_s *, unsigned);
        CG_CaptureCargoRideRenderer(refdef, frontEndDataOut->frameCount);
#endif
        if (splitRenderViewIndex < frontEndDataOut->viewInfoCount)
            R_SplitScreenCaptureView(refdef, &frontEndDataOut->viewInfo[splitRenderViewIndex]);
        if (logSplitRenderDetail && splitRenderViewIndex < frontEndDataOut->viewInfoCount)
        {
            const GfxViewInfo *viewInfo = &frontEndDataOut->viewInfo[splitRenderViewIndex];
            Com_Printf(CON_CHANNEL_GFX,
                "IW3 split render result: client=%u rendererFrame=%u view=%d viewport=[%d,%d %dx%d] viewCamera=[%.2f %.2f %.2f] surfaces=%u/%u/%u DObjs=%u models=%u brushes=%u.\n",
                viewInfo->localClientNum, frontEndDataOut->frameCount, splitRenderViewIndex,
                viewInfo->displayViewport.x, viewInfo->displayViewport.y,
                viewInfo->displayViewport.width, viewInfo->displayViewport.height,
                viewInfo->viewParms.origin[0], viewInfo->viewParms.origin[1], viewInfo->viewParms.origin[2],
                viewInfo->litInfo.drawSurfCount, viewInfo->decalInfo.drawSurfCount,
                viewInfo->emissiveInfo.drawSurfCount, scene.sceneDObjCount,
                scene.sceneModelCount, scene.sceneBrushCount);
            if (logSplitRender)
                ++splitRenderDiagnosticCount[splitRenderClient];
            if (logSplitRenderVerbose)
            {
                splitRenderVerboseFrame[splitRenderClient] = rg.frontEndFrameCount;
                splitRenderVerboseSeen[splitRenderClient] = true;
            }
        }
    }
}

char __cdecl R_DoesDrawSurfListInfoNeedFloatz(GfxDrawSurfListInfo *emissiveInfo)
{
    const MaterialTechnique *technique; // [esp+38h] [ebp-Ch]
    uint32_t surfIndex; // [esp+3Ch] [ebp-8h]

    PROF_SCOPED("R_DoesDrawSurfListInfoNeedFloatz");

    for (surfIndex = 0; ; ++surfIndex)
    {
        if (surfIndex == emissiveInfo->drawSurfCount)
        {
            return 0;
        }
        // Provider surfaces own their format-specific material and have no
        // registered IW3 technique or float-z dependency.
        if (emissiveInfo->drawSurfs[surfIndex].fields.surfType == SF_SCENE_PROVIDER)
            continue;
        technique = Material_GetTechnique(rgp.sortedMaterials[emissiveInfo->drawSurfs[surfIndex].fields.materialSortedIndex], emissiveInfo->baseTechType);
        if (technique)
        {
            if ((technique->flags & 0x20) != 0)
                break;
        }
    }

    if (!gfxRenderTargets[R_RENDERTARGET_FLOAT_Z].surface.color)
        Com_Error(ERR_FATAL, "Renderer attempted to use technique that uses floatz buffer, but it wasn't created.\n");

    return 1;
}

// T4 does not expose an IW3 GfxWorld. Build the native camera and entity
// lists from common scene data while the world provider supplies its own
// surfaces. T4 light types feed native DObj technique selection; no synthetic
// BSP, cells, or reflection-probe table is used.
static void R_GenerateProviderView(const GfxSceneParms *sceneParms,
    const GfxViewParms *viewParmsDpvs, const GfxViewParms *viewParmsDraw)
{
    static bool loggedStart = false;
    if (!loggedStart)
    {
        Com_Printf(CON_CHANNEL_SYSTEM, "T4 native view: starting provider-aware camera and entity submission.\n");
        loggedStart = true;
    }
    iassert(frontEndDataOut->viewInfoCount == rg.viewInfoCount);
    const int viewInfoIndex = rg.viewInfoCount++;
    frontEndDataOut->viewInfoCount = rg.viewInfoCount;
    bcassert(viewInfoIndex, GFX_MAX_CLIENT_VIEWS);
    frontEndDataOut->viewInfoIndex = viewInfoIndex;
    GfxViewInfo *viewInfo = &frontEndDataOut->viewInfo[viewInfoIndex];
    const T4OatMapProviderView *t4Map = DB_T4OatGetMapProviderView();
    const T4OatGfxWorldView *t4WorldView = DB_T4OatGetWorldView();
    const std::vector<GfxLight> *t4PrimaryLights = R_GetT4ProviderPrimaryLights(t4WorldView);
    float worldSunColor[3]{}, worldSunDirection[3]{};
    const bool hasT4Sun = DB_T4OatGetSun(worldSunColor, worldSunDirection);
    const bool hasT4ShadowBounds = t4Map && t4Map->hasWorldBounds
        && std::isfinite(t4Map->worldMins[0]) && std::isfinite(t4Map->worldMins[1]) && std::isfinite(t4Map->worldMins[2])
        && std::isfinite(t4Map->worldMaxs[0]) && std::isfinite(t4Map->worldMaxs[1]) && std::isfinite(t4Map->worldMaxs[2])
        && t4Map->worldMins[0] < t4Map->worldMaxs[0]
        && t4Map->worldMins[1] < t4Map->worldMaxs[1]
        && t4Map->worldMins[2] < t4Map->worldMaxs[2];

    // The client 2D command pointer is assigned before R_RenderScene. The
    // point-light mesh storage is initialized at renderer startup. Preserve
    // both across frames while clearing the per-view fields we actually use.
    viewInfo->input = gfxCmdBufInput;
    viewInfo->input.data = frontEndDataOut;
    viewInfo->sceneDef = scene.def;
    viewInfo->viewParms = *viewParmsDraw;
    viewInfo->sceneViewport = sceneParms->sceneViewport;
    viewInfo->displayViewport = sceneParms->displayViewport;
    viewInfo->scissorViewport = sceneParms->scissorViewport;
    // Match the native IW3 view's per-sun gate: sm_enable selects the
    // renderer path, while sm_sunEnable independently opts the sun out.
    viewInfo->dynamicShadowType = hasT4Sun && hasT4ShadowBounds && sm_sunEnable->current.enabled
        && R_DynamicShadowType() == SHADOW_MAP
        ? SHADOW_MAP : SHADOW_NONE;
    viewInfo->localClientNum = sceneParms->localClientNum;
    viewInfo->isRenderingFullScreen = sceneParms->isRenderingFullScreen;
    viewInfo->blurRadius = sceneParms->blurRadius;
    viewInfo->needsFloatZ = false;
    viewInfo->shadowCookieList.cookieCount = 0;
    viewInfo->pointLightCount = 0;
    viewInfo->spotShadowCount = 0;
    viewInfo->emissiveSpotLightCount = 0;
    viewInfo->emissiveSpotDrawSurfCount = 0;
    viewInfo->emissiveSpotDrawSurfs = nullptr;
    rg.drawSunShadow = 0;

    // The provider sun occupies primary-light slot one, matching the native
    // renderer's zero sentinel and existing sun-shadow material techniques.
    GfxLight &sun = frontEndDataOut->sunLight;
    memset(&sun, 0, sizeof(sun));
    sun.type = GFX_LIGHT_TYPE_DIR;
    sun.color[0] = sun.color[1] = sun.color[2] = 0.5f;
    sun.dir[2] = -1.0f;
    // The active world owns the sun; retain the bounded fallback only when
    // its original directional light is absent or invalid.
    if (hasT4Sun)
    {
        memcpy(sun.color, worldSunColor, sizeof(worldSunColor));
        memcpy(sun.dir, worldSunDirection, sizeof(worldSunDirection));
    }
    // Preserve the WaW primary-light indices used by the original light grid.
    // The provider owns these records; only their renderer-facing values are
    // copied. Index zero remains the native no-light sentinel.
    viewInfo->shadowableLights[0] = {};
    viewInfo->shadowableLightCount = 1;
    if (t4PrimaryLights && !t4PrimaryLights->empty())
    {
        const uint32_t primaryLightCount = static_cast<uint32_t>(t4PrimaryLights->size());
        memcpy(viewInfo->shadowableLights, t4PrimaryLights->data(), primaryLightCount * sizeof(GfxLight));
        viewInfo->shadowableLightCount = primaryLightCount;
        static bool loggedT4PrimaryLights = false;
        if (!loggedT4PrimaryLights)
        {
            const unsigned sampledType = primaryLightCount > 20 ? (*t4PrimaryLights)[20].type : GFX_LIGHT_TYPE_NONE;
            Com_Printf(CON_CHANNEL_SYSTEM,
                "T4 provider: registered %u original primary-light types for DObj techniques; light 20 type %u.\n",
                primaryLightCount, sampledType);
            loggedT4PrimaryLights = true;
        }
    }
    if (hasT4Sun)
    {
        // The provider sun supplies CoD4's sun constants and optional sun
        // shadow map. Keep it at the original WaW sun index used by the grid.
        viewInfo->shadowableLights[1] = sun;
        viewInfo->shadowableLightCount = std::max<uint32_t>(viewInfo->shadowableLightCount, 2);
    }
    memset(frontEndDataOut->shadowableLightHasShadowMap, 0,
        sizeof(frontEndDataOut->shadowableLightHasShadowMap));
    memset(scene.shadowableLightIsUsed, 0, sizeof(scene.shadowableLightIsUsed));
    // R_UpdateFrameFog populated this shared backend state before view
    // generation. Clearing it here makes all IW3 fog constants zero for the
    // T4 provider view, including co-op server fog.

    if (viewInfo->dynamicShadowType == SHADOW_MAP)
    {
        Com_BitSetAssert(frontEndDataOut->shadowableLightHasShadowMap, 1, 32);

        // Keep CoD4's two-cascade scale, texel snapping and quality controls.
        // T4 clip-map bounds replace only the unavailable IW3 world bounds.
        rg.sunShadowFull = r_rendererInUse->current.integer == 1;
        if (rg.sunShadowFull)
        {
            rg.sunShadowmapScale = sm_sunShadowScale->current.value;
            uint32_t bestDen = 1, bestNum = 1;
            float bestError = 1.0f;
            for (uint32_t den = 1; den <= 10; ++den)
            {
                const uint32_t num = static_cast<uint32_t>(floor(static_cast<float>(den) * rg.sunShadowmapScale + 0.5f));
                const float error = I_fabs(static_cast<float>(num) / static_cast<float>(den) - rg.sunShadowmapScale);
                if (error < bestError) { bestError = error; bestDen = den; bestNum = num; }
            }
            rg.sunShadowmapScale = static_cast<float>(bestNum) / static_cast<float>(bestDen);
            rg.sunShadowmapScaleNum = static_cast<float>(bestNum);
            rg.sunShadowSize = static_cast<uint32_t>(ceilf(rg.sunShadowmapScale
                * gfxRenderTargets[R_RENDERTARGET_SHADOWMAP_SUN].width));
            rg.sunShadowPartitionRatio = 4.0f / rg.sunShadowmapScale;
        }
        else
        {
            rg.sunShadowSize = gfxRenderTargets[R_RENDERTARGET_SHADOWMAP_SUN].width;
            rg.sunShadowmapScale = 1.0f;
            rg.sunShadowmapScaleNum = 1.0f;
            rg.sunShadowPartitionRatio = 4.0f;
        }
        memset(&viewInfo->sunShadow, 0, sizeof(viewInfo->sunShadow));
        for (unsigned partitionIndex = 0; partitionIndex < 2; ++partitionIndex)
        {
            GfxDrawSurfListInfo *shadowInfo = &viewInfo->sunShadow.partition[partitionIndex].info;
            R_InitDrawSurfListInfo(shadowInfo);
            shadowInfo->baseTechType = gfxMetrics.shadowmapBuildTechType;
            shadowInfo->viewInfo = viewInfo;
            memcpy(shadowInfo->viewOrigin, sun.dir, sizeof(shadowInfo->viewOrigin));
            shadowInfo->viewOrigin[3] = 0.0f;
            shadowInfo->drawSurfs = frontEndDataOut->drawSurfs;
            viewInfo->sunShadow.partition[partitionIndex].partitionIndex = partitionIndex;
        }
        rg.drawSunShadow = 1;
        static bool loggedProviderShadowSetup = false;
        if (!loggedProviderShadowSetup)
        {
            Com_Printf(CON_CHANNEL_SYSTEM,
                "T4 provider: using CoD4 sun-shadow map (%u cascades, %ux%u atlas, T4 clip-map bounds; IW3 world DPVS skipped).\n",
                2u, gfxRenderTargets[R_RENDERTARGET_SHADOWMAP_SUN].width,
                gfxRenderTargets[R_RENDERTARGET_SHADOWMAP_SUN].height);
            loggedProviderShadowSetup = true;
        }
    }
    R_UpdateDrawMethod(frontEndDataOut, viewInfo);
    R_SetupDynamicModelLighting(&viewInfo->input);
    R_SetFrameFog(&viewInfo->input);
    if (!JSG_T5IsGameplayWorld())
        R_SetT4FrameFog(&viewInfo->input, viewParmsDraw->origin[2]);
    R_SetSunConstants(&viewInfo->input);
    R_SetDepthOfField(viewInfo, sceneParms);
    R_SetFilmInfo(viewInfo, sceneParms);
    R_SetGlowInfo(viewInfo, sceneParms);
    R_SetInputCodeConstant(&viewInfo->input, CONST_SRC_CODE_ZNEAR,
        viewParmsDraw->zNear * 0.984375f, 0.0f, 0.0f, 0.0f);
    R_SetFullSceneViewMesh(viewInfoIndex, viewInfo);

    R_SetupWorldSurfacesDpvs(viewParmsDpvs);
    // R_SetupWorldSurfacesDpvs resets view slots 1 and 2 for a provider view.
    // Build the sun cascades after that reset and before entity filtering so
    // the shared DPVS entity culler can produce near/far caster visibility.
    if (viewInfo->dynamicShadowType == SHADOW_MAP)
    {
        R_SetupSunShadowMaps(viewParmsDpvs, &viewInfo->sunShadow);
        R_SetSunShadowConstants(&viewInfo->input, &viewInfo->sunShadow.sunProj);
    }
    R_SetViewFrustumPlanes(viewInfo);
    R_FilterEntitiesIntoCells(-1);
    R_WaitWorkerCmdsOfType(WRKCMD_FIRST_FRONTEND);
    R_WaitWorkerCmdsOfType(WRKCMD_UPDATE_FX_NON_DEPENDENT);
    R_WaitWorkerCmdsOfType(WRKCMD_UPDATE_FX_REMAINING);
    R_DrawAllSceneEnt(viewInfo);
    R_WaitWorkerCmdsOfType(WRKCMD_SKIN_ENT_DELAYED);
    R_AddAllSceneEntSurfacesCamera(viewInfo);
    if (!JSG_T5IsGameplayWorld())
        R_T4Scene_EmitSurfaces(viewInfo);
    if (viewInfo->dynamicShadowType == SHADOW_MAP)
    {
        // R_SunShadowMaps walks IW3 BSP cells and is intentionally not called
        // for provider worlds. The T4 provider contributes its world/model
        // casters in the backend callback; native DObjs and XModels still use
        // CoD4's standard per-cascade surface techniques here.
        R_AddAllSceneEntSurfacesRangeSunShadow(0);
        R_AddAllSceneEntSurfacesRangeSunShadow(1);
        R_GenerateSortedSunShadowDrawSurfs(viewInfo);
    }
    viewInfo->needsFloatZ |= R_T4Scene_NeedsFloatZ(frontEndDataOut);

    GfxDrawSurfListInfo *lists[] = { &viewInfo->litInfo, &viewInfo->decalInfo, &viewInfo->emissiveInfo };
    const DrawSurfType starts[] = { DRAW_SURF_CAMERA_LIT_BEGIN, DRAW_SURF_BSP_CAMERA_DECAL, DRAW_SURF_CAMERA_EMISSIVE_BEGIN };
    const int counts[] = { 3, 6, 6 };
    R_WaitWorkerCmdsOfType(WRKCMD_GENERATE_FX_VERTS);
    R_SortDrawSurfs(scene.drawSurfs[6], scene.drawSurfCount[6]);
    R_SortDrawSurfs(scene.drawSurfs[DRAW_SURF_FX_CAMERA_EMISSIVE], scene.drawSurfCount[DRAW_SURF_FX_CAMERA_EMISSIVE]);
    for (int i = 0; i < 3; ++i)
    {
        GfxDrawSurfListInfo *info = lists[i];
        R_InitDrawSurfListInfo(info);
        info->baseTechType = i == 2 ? gfxDrawMethod.emissiveTechType : gfxDrawMethod.baseTechType;
        info->viewInfo = viewInfo;
        memcpy(info->viewOrigin, viewParmsDraw->origin, sizeof(info->viewOrigin));
        info->cameraView = 1;
        const int first = frontEndDataOut->drawSurfCount;
        R_MergeAndEmitDrawSurfLists(starts[i], counts[i]);
        info->drawSurfs = &frontEndDataOut->drawSurfs[first];
        info->drawSurfCount = frontEndDataOut->drawSurfCount - first;
    }
    if (!viewInfo->needsFloatZ)
        viewInfo->needsFloatZ = R_DoesDrawSurfListInfoNeedFloatz(&viewInfo->emissiveInfo);

    // The client screen loop skips its fallback update when cgame rendered.
    // Match the native view's sound and effect-physics work; IW3 DynEnt
    // processing remains excluded because T4 has no IW3 dynamic-entity world.
    if (!viewInfo->localClientNum)
        CL_UpdateSound();
    FX_RunPhysics(viewInfo->localClientNum);

    static bool loggedView = false;
    if (!loggedView)
    {
        Com_Printf(CON_CHANNEL_SYSTEM, "T4 native view generated: client %d, viewport %dx%d, shadow fallback disabled.\n",
            viewInfo->localClientNum, viewInfo->sceneViewport.width, viewInfo->sceneViewport.height);
        loggedView = true;
    }
    static bool loggedModelSurfaces = false;
    if (!loggedModelSurfaces && (scene.sceneDObjCount || scene.sceneModelCount))
    {
        Com_Printf(CON_CHANNEL_SYSTEM, "T4 native view: %u DObjs, %u XModels; lit %u, decal %u, emissive %u surfaces.\n",
            scene.sceneDObjCount, scene.sceneModelCount, viewInfo->litInfo.drawSurfCount,
            viewInfo->decalInfo.drawSurfCount, viewInfo->emissiveInfo.drawSurfCount);
        loggedModelSurfaces = true;
    }
}

void __cdecl R_GenerateSortedDrawSurfs(
    const GfxSceneParms *sceneParms,
    const GfxViewParms *viewParmsDpvs,
    const GfxViewParms *viewParmsDraw)
{
    MaterialTechniqueType EmissiveTechnique; // eax
    char DoesDrawSurfListInfoNeedFloatz; // al
    float *viewOrigin; // [esp+BCh] [ebp-BCh]
    uint32_t data[20]; // [esp+C4h] [ebp-B4h] BYREF
    float bestError; // [esp+120h] [ebp-58h]
    uint32_t bestNum; // [esp+124h] [ebp-54h]
    float error; // [esp+128h] [ebp-50h]
    uint32_t num; // [esp+12Ch] [ebp-4Ch]
    uint32_t bestDen; // [esp+130h] [ebp-48h]
    uint32_t den; // [esp+134h] [ebp-44h]
    int pointLightCount; // [esp+138h] [ebp-40h]
    int firstDrawSurfCount; // [esp+13Ch] [ebp-3Ch]
    int cameraCellIndex; // [esp+140h] [ebp-38h]
    GfxDrawSurfListInfo *litInfo; // [esp+144h] [ebp-34h]
    GfxDrawSurfListInfo *decalInfo; // [esp+148h] [ebp-30h]
    GfxDrawSurfListInfo *emissiveInfo; // [esp+14Ch] [ebp-2Ch]
    bool usePreTess; // [esp+153h] [ebp-25h]
    GfxViewInfo *viewInfo; // [esp+154h] [ebp-24h]
    int viewInfoIndex; // [esp+158h] [ebp-20h]
    const GfxLight *visibleLights[4]; // [esp+15Ch] [ebp-1Ch] BYREF
    ShadowType dynamicShadowType; // [esp+16Ch] [ebp-Ch]
    SceneEntCmd sceneEntCmd; // [esp+170h] [ebp-8h] BYREF
    int visibleLightCount; // [esp+174h] [ebp-4h]

    iassert(frontEndDataOut->viewInfoCount == rg.viewInfoCount);
    viewInfoIndex = rg.viewInfoCount++;
    frontEndDataOut->viewInfoCount = rg.viewInfoCount;
    bcassert(viewInfoIndex, GFX_MAX_CLIENT_VIEWS);
    frontEndDataOut->viewInfoIndex = viewInfoIndex;
    viewInfo = &frontEndDataOut->viewInfo[viewInfoIndex];
    dynamicShadowType = R_DynamicShadowType();
    rg.sunShadowFull = r_rendererInUse->current.integer == 1;
    if (rg.sunShadowFull)
    {
        rg.sunShadowmapScale = sm_sunShadowScale->current.value;
        bestDen = 1; // denominator
        bestNum = 1; // numerator
        bestError = 1.0f;

        for (den = 1; den <= 10; ++den)
        {
            num = (uint32_t)floor((float)den * rg.sunShadowmapScale + 0.5f);
            error = I_fabs((float)num / (float)den - rg.sunShadowmapScale);
            if (error < bestError)
            {
                bestError = error;
                bestDen = den;
                bestNum = num;
            }
        }

        rg.sunShadowmapScale = (float)bestNum / (float)bestDen;
        rg.sunShadowmapScaleNum = (float)bestNum;
        rg.sunShadowSize = (uint32_t)ceilf(rg.sunShadowmapScale
            * gfxRenderTargets[R_RENDERTARGET_SHADOWMAP_SUN].width);
        rg.sunShadowPartitionRatio = 4.0f / rg.sunShadowmapScale;
    }
    else
    {
        rg.sunShadowSize = gfxRenderTargets[R_RENDERTARGET_SHADOWMAP_SUN].width;
        rg.sunShadowmapScale = 1.0f;
        rg.sunShadowmapScaleNum = 1.0f;
        rg.sunShadowPartitionRatio = 4.0f;
    }
    rg.drawSunShadow = 0;

    iassert(rg.lodParms.valid);
    iassert(rg.correctedLodParms.valid);

    memcpy(&viewInfo->input, &gfxCmdBufInput, sizeof(viewInfo->input));
    viewInfo->input.data = frontEndDataOut;
    viewInfo->sceneDef = scene.def;
    memcpy(&viewInfo->viewParms, viewParmsDraw, sizeof(viewInfo->viewParms));
    viewInfo->sceneViewport = sceneParms->sceneViewport;
    viewInfo->displayViewport = sceneParms->displayViewport;
    viewInfo->scissorViewport = sceneParms->scissorViewport;
    viewInfo->dynamicShadowType = dynamicShadowType;
    viewInfo->localClientNum = sceneParms->localClientNum;
    viewInfo->isRenderingFullScreen = sceneParms->isRenderingFullScreen;
    viewInfo->blurRadius = sceneParms->blurRadius;
    viewInfo->spotShadowCount = 0;
    viewInfo->needsFloatZ = 0;
    Com_Memcpy((char *)viewInfo->shadowableLights, (char *)sceneParms->primaryLights, rgp.world->primaryLightCount * sizeof(GfxLight));
    viewInfo->shadowableLightCount = rgp.world->primaryLightCount;
    scene.shadowableLightIsUsed[0] = 0;
    scene.shadowableLightIsUsed[1] = 0;
    scene.shadowableLightIsUsed[2] = 0;
    scene.shadowableLightIsUsed[3] = 0;
    scene.shadowableLightIsUsed[4] = 0;
    scene.shadowableLightIsUsed[5] = 0;
    scene.shadowableLightIsUsed[6] = 0;
    scene.shadowableLightIsUsed[7] = 0;
    R_SetupDynamicModelLighting(&viewInfo->input);
    R_SetFrameFog(&viewInfo->input);
    R_SetSunConstants(&viewInfo->input);
    DrawSunDirectionDebug(viewParmsDraw->origin, viewParmsDraw->axis[0]); // LWSS ADD from blops
    R_SetDepthOfField(viewInfo, sceneParms);
    R_SetFilmInfo(viewInfo, sceneParms);
    R_SetGlowInfo(viewInfo, sceneParms);
    R_DrawCineWarning();
    R_SetInputCodeConstant(&viewInfo->input, CONST_SRC_CODE_ZNEAR, viewParmsDraw->zNear * 0.984375, 0.0, 0.0, 0.0);
    R_SetFullSceneViewMesh(viewInfoIndex, viewInfo);
    R_SetupWorldSurfacesDpvs(viewParmsDpvs);
    R_SetViewFrustumPlanes(viewInfo);
    cameraCellIndex = R_CellForPoint(rgp.world, viewParmsDpvs->origin);
    KISAK_NULLSUB();
    R_FilterEntitiesIntoCells(cameraCellIndex);
    {
        PROF_SCOPED("R_AddWorldSurfacesDpvs");
        R_AddWorldSurfacesDpvs(viewParmsDpvs, cameraCellIndex);
    }
    R_BeginAllStaticModelLighting();
    {
        PROF_SCOPED("WaitFX");
        R_WaitWorkerCmdsOfType(WRKCMD_FIRST_FRONTEND);
    }
    R_AddEmissiveSpotLight(viewInfo);
    usePreTess = !dx.deviceLost && r_pretess->current.enabled;
    if (usePreTess)
        R_BeginPreTess();
    R_WaitWorkerCmdsOfType(WRKCMD_DPVS_CELL_STATIC);
    {
        PROF_SCOPED("bsp surfaces");
        if (gfxDrawMethod.drawScene == GFX_DRAW_SCENE_STANDARD)
        {
            R_AddAllBspDrawSurfacesCamera();
            if (!sm_sunEnable->current.enabled && rgp.world->sunPrimaryLightIndex)
                Com_BitClearAssert(scene.shadowableLightIsUsed, rgp.world->sunPrimaryLightIndex, 128);
            Com_Memset(frontEndDataOut->shadowableLightHasShadowMap, 0, 32);
            if (R_GetAllowShadowMaps())
                R_ChooseShadowedLights(viewInfo);
            R_UpdateDrawMethod(frontEndDataOut, viewInfo);
            if (dynamicShadowType == SHADOW_MAP && Com_BitCheckAssert(frontEndDataOut->shadowableLightHasShadowMap, rgp.world->sunPrimaryLightIndex, 32))
            {
                rg.drawSunShadow = 1;
                R_SetupSunShadowMaps(viewParmsDpvs, &viewInfo->sunShadow);
                R_SetSunShadowConstants(&viewInfo->input, &viewInfo->sunShadow.sunProj); // these constants look perfect
                R_SunShadowMaps();
            }
        }
        else
        {
            R_AddAllBspDrawSurfacesCameraNonlit(rgp.world->dpvs.litSurfsBegin, rgp.world->dpvs.litSurfsEnd, 0);
            R_AddAllBspDrawSurfacesCameraNonlit(rgp.world->dpvs.decalSurfsBegin, rgp.world->dpvs.decalSurfsEnd, 3u);
        }
        R_AddAllBspDrawSurfacesCameraNonlit(rgp.world->dpvs.emissiveSurfsBegin, rgp.world->dpvs.emissiveSurfsEnd, 9u);
    }
    R_AddAllStaticModelSurfacesCamera();
    {
        PROF_SCOPED("DynEntPieces_AddDrawSurfs");
        DynEntPieces_AddDrawSurfs();
    }
    {
        PROF_SCOPED("wait for r_dpvs_dynmodel");
        R_WaitWorkerCmdsOfType(WRKCMD_DPVS_CELL_DYN_MODEL);
    }
    {
        PROF_SCOPED("wait for r_dpvs_dynbrush");
        R_WaitWorkerCmdsOfType(WRKCMD_DPVS_CELL_DYN_BRUSH);
    }
    {
        PROF_SCOPED("R_DrawAllDynEnt");
        R_DrawAllDynEnt(viewInfo);
    }
    
    if (gfxDrawMethod.drawScene == GFX_DRAW_SCENE_STANDARD
        && dynamicShadowType == SHADOW_MAP
        && Com_BitCheckAssert(frontEndDataOut->shadowableLightHasShadowMap, rgp.world->sunPrimaryLightIndex, 32))
    {
        {
            PROF_SCOPED("wait for more r_dpvs_static");
            R_WaitWorkerCmdsOfType(WRKCMD_DPVS_CELL_STATIC);
        }
        {
            PROF_SCOPED("R_AddAllBspDrawSurfacesSunShadow");
            R_AddAllBspDrawSurfacesSunShadow();
        }
        {
            PROF_SCOPED("R_AddAllStaticModelSurfacesSunShadow");
            R_AddAllStaticModelSurfacesSunShadow();
        }
    }
    KISAK_NULLSUB();
    {
        PROF_SCOPED("WaitFX");
        R_WaitWorkerCmdsOfType(WRKCMD_UPDATE_FX_NON_DEPENDENT);
        R_WaitWorkerCmdsOfType(WRKCMD_UPDATE_FX_REMAINING);
    }
    R_WaitWorkerCmdsOfType(WRKCMD_DPVS_CELL_SCENE_ENT);
    R_WaitWorkerCmdsOfType(WRKCMD_DPVS_ENTITY);
    R_WaitWorkerCmdsOfType(WRKCMD_SPOT_SHADOW_ENT);
    KISAK_NULLSUB();
    R_DrawAllSceneEnt(viewInfo);
    R_WaitWorkerCmdsOfType(WRKCMD_SKIN_ENT_DELAYED);
    sceneEntCmd.viewInfo = viewInfo;
    R_AddWorkerCmd<WRKCMD_ADD_SCENE_ENT>(sceneEntCmd);
    R_SortAllStaticModelSurfacesCamera();
    visibleLightCount = R_GetVisibleDLights(visibleLights);
    R_GetLightSurfs(visibleLightCount, visibleLights);
    R_GetPointLightShadowSurfs(viewInfo, scene.visLightShadow, visibleLights);
    viewInfo->shadowCookieList.cookieCount = 0;
    if (gfxDrawMethod.drawScene == GFX_DRAW_SCENE_STANDARD)
    {
        if (dynamicShadowType == SHADOW_MAP)
        {
            if (Com_BitCheckAssert(frontEndDataOut->shadowableLightHasShadowMap, rgp.world->sunPrimaryLightIndex, 32))
            {
                KISAK_NULLSUB();
                R_AddAllSceneEntSurfacesSunShadow();
                R_SortAllStaticModelSurfacesSunShadow();
                R_GenerateSortedSunShadowDrawSurfs(viewInfo);
            }
            R_GenerateAllSortedSpotShadowDrawSurfs(viewInfo);
        }
        else if (dynamicShadowType == SHADOW_COOKIE)
        {
            ShadowCookieCmd shadowCookieCmd{};
            shadowCookieCmd.viewParmsDpvs = viewParmsDpvs;
            shadowCookieCmd.viewParmsDraw = viewParmsDraw;
            shadowCookieCmd.shadowCookieList = &viewInfo->shadowCookieList;
            shadowCookieCmd.localClientNum = viewInfo->localClientNum;
            R_AddWorkerCmd<WRKCMD_SHADOW_COOKIE>(shadowCookieCmd);
        }
    }
    R_SetAllStaticModelLighting();
    if (dynamicShadowType == SHADOW_COOKIE)
        R_WaitWorkerCmdsOfType(WRKCMD_SHADOW_COOKIE);
    KISAK_NULLSUB();
    R_EmitShadowCookieSurfs(viewInfo);
    R_WaitWorkerCmdsOfType(WRKCMD_ADD_SCENE_ENT);
    if (usePreTess)
        R_EndPreTess();
    litInfo = &viewInfo->litInfo;
    R_InitDrawSurfListInfo(&viewInfo->litInfo);
    litInfo->baseTechType = gfxDrawMethod.baseTechType;
    litInfo->viewInfo = viewInfo;
    viewOrigin = litInfo->viewOrigin;
    litInfo->viewOrigin[0] = viewParmsDraw->origin[0];
    viewOrigin[1] = viewParmsDraw->origin[1];
    viewOrigin[2] = viewParmsDraw->origin[2];
    viewOrigin[3] = viewParmsDraw->origin[3];
    litInfo->cameraView = 1;
    firstDrawSurfCount = frontEndDataOut->drawSurfCount;
    R_MergeAndEmitDrawSurfLists(DRAW_SURF_CAMERA_LIT_BEGIN, 3);
    litInfo->drawSurfs = &frontEndDataOut->drawSurfs[firstDrawSurfCount];
    litInfo->drawSurfCount = frontEndDataOut->drawSurfCount - firstDrawSurfCount;
    pointLightCount = 0;
    if (r_dlightLimit->current.integer && gfxDrawMethod.drawScene == GFX_DRAW_SCENE_STANDARD)
    {
        KISAK_NULLSUB();
        pointLightCount = R_EmitPointLightPartitionSurfs(viewInfo, visibleLights, visibleLightCount, viewParmsDpvs->origin);
    }
    viewInfo->pointLightCount = pointLightCount;
    if (!viewInfo->localClientNum)
        CL_UpdateSound();
    FX_RunPhysics(viewInfo->localClientNum);
    DynEntCl_ProcessEntities(viewInfo->localClientNum);
    R_WaitWorkerCmdsOfType(WRKCMD_GENERATE_MARK_VERTS);
    if (!dx.deviceLost && fx_marks->current.enabled)
    {
        if (fx_marks_smodels->current.enabled)
            FX_GenerateMarkVertsForStaticModels(
                viewInfo->localClientNum,
                rgp.world->dpvs.smodelCount,
                rgp.world->dpvs.smodelVisData[0]);
        if (fx_marks_ents->current.enabled)
            R_GenerateMarkVertsForDynamicModels();
    }
    KISAK_NULLSUB();
    R_SortDrawSurfs(scene.drawSurfs[6], scene.drawSurfCount[6]);
    decalInfo = &viewInfo->decalInfo;
    R_InitDrawSurfListInfo(&viewInfo->decalInfo);
    decalInfo->baseTechType = gfxDrawMethod.baseTechType;
    decalInfo->viewInfo = viewInfo;
    decalInfo->viewOrigin[0] = viewParmsDraw->origin[0];
    decalInfo->viewOrigin[1] = viewParmsDraw->origin[1];
    decalInfo->viewOrigin[2] = viewParmsDraw->origin[2];
    decalInfo->viewOrigin[3] = viewParmsDraw->origin[3];
    decalInfo->cameraView = 1;
    firstDrawSurfCount = frontEndDataOut->drawSurfCount;
    R_MergeAndEmitDrawSurfLists(DRAW_SURF_BSP_CAMERA_DECAL, 6);
    decalInfo->drawSurfs = &frontEndDataOut->drawSurfs[firstDrawSurfCount];
    decalInfo->drawSurfCount = frontEndDataOut->drawSurfCount - firstDrawSurfCount;
    R_WaitWorkerCmdsOfType(WRKCMD_GENERATE_FX_VERTS);
    KISAK_NULLSUB();
    R_SortDrawSurfs(scene.drawSurfs[DRAW_SURF_FX_CAMERA_EMISSIVE], scene.drawSurfCount[DRAW_SURF_FX_CAMERA_EMISSIVE]);
    emissiveInfo = &viewInfo->emissiveInfo;
    R_InitDrawSurfListInfo(&viewInfo->emissiveInfo);
    EmissiveTechnique = R_GetEmissiveTechnique(viewInfo, gfxDrawMethod.emissiveTechType);
    emissiveInfo->baseTechType = EmissiveTechnique;
    emissiveInfo->viewInfo = viewInfo;
    emissiveInfo->viewOrigin[0] = viewParmsDraw->origin[0];
    emissiveInfo->viewOrigin[1] = viewParmsDraw->origin[1];
    emissiveInfo->viewOrigin[2] = viewParmsDraw->origin[2];
    emissiveInfo->viewOrigin[3] = viewParmsDraw->origin[3];
    emissiveInfo->cameraView = 1;
    if (viewInfo->emissiveSpotLightCount)
    {
        iassert( viewInfo->emissiveSpotLightCount == 1 );
        emissiveInfo->light = &viewInfo->emissiveSpotLight;
    }
    firstDrawSurfCount = frontEndDataOut->drawSurfCount;
    R_MergeAndEmitDrawSurfLists(DRAW_SURF_CAMERA_EMISSIVE_BEGIN, 6);
    emissiveInfo->drawSurfs = &frontEndDataOut->drawSurfs[firstDrawSurfCount];
    emissiveInfo->drawSurfCount = frontEndDataOut->drawSurfCount - firstDrawSurfCount;
    if (!viewInfo->needsFloatZ)
    {
        DoesDrawSurfListInfoNeedFloatz = R_DoesDrawSurfListInfoNeedFloatz(emissiveInfo);
        viewInfo->needsFloatZ = DoesDrawSurfListInfoNeedFloatz;
    }
    R_ShowCull();
}

// LWSS: not sure why this variable was here, guess from initial development. (no xref's)
//static bool g_allowShadowMaps = true;
bool __cdecl R_GetAllowShadowMaps()
{
    //return sm_enable->current.enabled && g_allowShadowMaps;
    return sm_enable->current.enabled;
}

ShadowType __cdecl R_DynamicShadowType()
{
    if (R_GetAllowShadowMaps())
        return SHADOW_MAP;
    else
        return sc_enable->current.enabled ? SHADOW_COOKIE : SHADOW_NONE;
}

void __cdecl R_SetDepthOfField(GfxViewInfo *viewInfo, const GfxSceneParms *sceneParms)
{
    Font_s *font; // [esp+24h] [ebp-4h]

    if (r_dof_tweak->current.enabled)
    {
        if (r_dof_nearBlur->current.value < 4.0)
            MyAssertHandler(
                ".\\r_scene.cpp",
                1151,
                0,
                "%s\n\t(r_dof_nearBlur->current.value) = %g",
                "(r_dof_nearBlur->current.value >= 4.0f)",
                r_dof_nearBlur->current.value);
        viewInfo->dof.viewModelStart = r_dof_viewModelStart->current.value;
        viewInfo->dof.viewModelEnd = r_dof_viewModelEnd->current.value;
        viewInfo->dof.nearStart = r_dof_nearStart->current.value;
        viewInfo->dof.nearEnd = r_dof_nearEnd->current.value;
        viewInfo->dof.farStart = r_dof_farStart->current.value;
        viewInfo->dof.farEnd = r_dof_farEnd->current.value;
        viewInfo->dof.nearBlur = r_dof_nearBlur->current.value;
        viewInfo->dof.farBlur = r_dof_farBlur->current.value;
    }
    else if (r_dof_enable->current.enabled)
    {
        qmemcpy(&viewInfo->dof, &sceneParms->dof, sizeof(viewInfo->dof));
    }
    else
    {
        viewInfo->dof.viewModelStart = 0.0;
        viewInfo->dof.viewModelEnd = 0.0;
        viewInfo->dof.nearStart = 0.0;
        viewInfo->dof.nearEnd = 0.0;
        viewInfo->dof.farStart = 0.0;
        viewInfo->dof.farEnd = 0.0;
        viewInfo->dof.nearBlur = 0.0;
        viewInfo->dof.farBlur = 0.0;
    }
    if (R_UsingDepthOfField(viewInfo))
    {
        if (!gfxRenderTargets[R_RENDERTARGET_FLOAT_Z].surface.color)
            Com_Error(
                ERR_FATAL,
                "Depth of field used (enabled via r_dof_enable or r_dof_tweak) with no float-z buffer (r_floatz wasn't enabled wh"
                "en the renderer was started.)\n");
        viewInfo->needsFloatZ = 1;
        if (com_statmon->current.enabled)
        {
            font = R_RegisterFont("fonts/consoleFont", IMAGE_TRACK_DEBUG);
            R_AddCmdDrawText((char*)"DOF", 0x7FFFFFFF, font, 0.0, 320.0, 1.5, 2.0, 0.0, colorRedFaded, 0);
        }
    }
}

void __cdecl R_SetFilmInfo(GfxViewInfo *viewInfo, const GfxSceneParms *sceneParms)
{
    iassert( viewInfo );
    iassert( sceneParms );

    if (r_filmUseTweaks->current.enabled)
    {
        viewInfo->film.enabled = r_filmTweakEnable->current.enabled;
        viewInfo->film.contrast = r_filmTweakContrast->current.value;
        viewInfo->film.brightness = r_filmTweakBrightness->current.value;
        viewInfo->film.desaturation = r_filmTweakDesaturation->current.value;
        viewInfo->film.invert = r_filmTweakInvert->current.enabled;
        viewInfo->film.tintLight[0] = r_filmTweakLightTint->current.vector[0];
        viewInfo->film.tintLight[1] = r_filmTweakLightTint->current.vector[1];
        viewInfo->film.tintLight[2] = r_filmTweakLightTint->current.vector[2];
        viewInfo->film.tintDark[0] = r_filmTweakDarkTint->current.value;
        viewInfo->film.tintDark[1] = r_filmTweakDarkTint->current.vector[1];
        viewInfo->film.tintDark[2] = r_filmTweakDarkTint->current.vector[2];
    }
    else
    {
        memcpy(&viewInfo->film, &sceneParms->film, sizeof(viewInfo->film));
    }

    float desaturationScale = (1.0 - viewInfo->film.desaturation) * r_desaturation->current.value + viewInfo->film.desaturation;
    viewInfo->film.desaturation = viewInfo->film.desaturation * desaturationScale;
    viewInfo->film.contrast = viewInfo->film.contrast * r_contrast->current.value;
    viewInfo->film.brightness = viewInfo->film.brightness + r_brightness->current.value;

    R_UpdateColorManipulation(viewInfo);
}

void __cdecl R_UpdateColorManipulation(GfxViewInfo *viewInfo)
{
    float v1; // [esp+10h] [ebp-50h]
    float v2; // [esp+14h] [ebp-4Ch]
    float desaturation; // [esp+20h] [ebp-40h]
    float colorTintDelta[4]; // [esp+34h] [ebp-2Ch] BYREF
    float tintScale; // [esp+44h] [ebp-1Ch]
    float colorTintBase[4]; // [esp+48h] [ebp-18h] BYREF
    float desaturationScale; // [esp+58h] [ebp-8h]
    float tintBias; // [esp+5Ch] [ebp-4h]

    iassert( viewInfo );
    if (viewInfo->film.enabled)
    {
        desaturation = viewInfo->film.desaturation;
        v2 = (1.0f / 4096.0f) - desaturation;
        if (v2 < 0.0)
            v1 = desaturation;
        else
            v1 = (1.0f / 4096.0f);
        desaturationScale = 1.0f / v1 - 1.0f;
        tintScale = viewInfo->film.contrast * v1;
        tintBias = viewInfo->film.brightness + 0.5f - viewInfo->film.contrast * 0.5f;
        if (viewInfo->film.invert)
        {
            tintScale = -tintScale;
            tintBias = tintBias + 1.0f;
        }
        Vec3Scale(viewInfo->film.tintDark, tintScale, colorTintBase);
        colorTintBase[3] = 0.0f;
        Vec3Sub(viewInfo->film.tintLight, viewInfo->film.tintDark, colorTintDelta);
        Vec3Scale(colorTintDelta, tintScale, colorTintDelta);
        colorTintDelta[3] = 0.0f;
        R_SetInputCodeConstant(&viewInfo->input, CONST_SRC_CODE_COLOR_BIAS, tintBias, tintBias, tintBias, desaturationScale);
        R_SetInputCodeConstantFromVec4(&viewInfo->input, CONST_SRC_CODE_COLOR_TINT_BASE, colorTintBase);
        R_SetInputCodeConstantFromVec4(&viewInfo->input, CONST_SRC_CODE_COLOR_TINT_DELTA, colorTintDelta);
    }
    else
    {
        R_SetInputCodeConstant(&viewInfo->input, CONST_SRC_CODE_COLOR_BIAS, 0.0f, 0.0f, 0.0f, 4095.0f);
        R_SetInputCodeConstant(&viewInfo->input, CONST_SRC_CODE_COLOR_TINT_BASE, (1.0f / 4096.0f), (1.0f / 4096.0f), (1.0f / 4096.0f), 0.0f);
        R_SetInputCodeConstant(&viewInfo->input, CONST_SRC_CODE_COLOR_TINT_DELTA, 0.0f, 0.0f, 0.0f, 0.0f);
    }
}

void __cdecl R_SetGlowInfo(GfxViewInfo *viewInfo, const GfxSceneParms *sceneParms)
{
    Font_s *font; // [esp+24h] [ebp-10h]
    float bloomCutoffRescale; // [esp+28h] [ebp-Ch]
    float bloomCutoff; // [esp+30h] [ebp-4h]

    iassert( viewInfo );
    iassert( sceneParms );
    if (r_glowUseTweaks->current.enabled)
    {
        viewInfo->glow.enabled = r_glowTweakEnable->current.enabled;
        viewInfo->glow.radius = r_glowTweakRadius->current.value;
        viewInfo->glow.bloomIntensity = r_glowTweakBloomIntensity->current.value;
        viewInfo->glow.bloomCutoff = r_glowTweakBloomCutoff->current.value;
        viewInfo->glow.bloomDesaturation = r_glowTweakBloomDesaturation->current.value;
    }
    else
    {
        viewInfo->glow = sceneParms->glow;
    }
    iassert( viewInfo->glow.bloomIntensity >= 0.0f );
    if (viewInfo->glow.bloomIntensity != 0.0)
    {
        bloomCutoff = viewInfo->glow.bloomCutoff;
        bloomCutoffRescale = 1.0 / (1.0 - bloomCutoff);
        R_SetInputCodeConstant(
            &viewInfo->input,
            CONST_SRC_CODE_GLOW_SETUP,
            bloomCutoff,
            bloomCutoffRescale,
            0.0,
            viewInfo->glow.bloomDesaturation);
        R_SetInputCodeConstant(&viewInfo->input, CONST_SRC_CODE_GLOW_APPLY, 0.0, 0.0, 0.0, viewInfo->glow.bloomIntensity);
    }
    if (R_UsingGlow(viewInfo) && com_statmon->current.enabled)
    {
        font = R_RegisterFont("fonts/consoleFont", IMAGE_TRACK_DEBUG);
        R_AddCmdDrawText((char*)"GLOW", 0x7FFFFFFF, font, 0.0, 340.0, 1.5, 2.0, 0.0, colorRedFaded, 0);
    }
}

void __cdecl R_SetFullSceneViewMesh(int viewInfoIndex, GfxViewInfo *viewInfo)
{
    float width; // [esp+24h] [ebp-14h]
    float height; // [esp+28h] [ebp-10h]
    GfxQuadMeshData *quadMesh; // [esp+2Ch] [ebp-Ch]
    float x; // [esp+30h] [ebp-8h]
    float y; // [esp+34h] [ebp-4h]

    quadMesh = &gfxMeshGlob.fullSceneViewMesh[viewInfoIndex];
    viewInfo->fullSceneViewMesh = quadMesh;
    x = (float)viewInfo->sceneViewport.x;
    y = (float)viewInfo->sceneViewport.y;
    width = (float)viewInfo->sceneViewport.width;
    height = (float)viewInfo->sceneViewport.height;
    if (x != quadMesh->x || y != quadMesh->y || width != quadMesh->width || height != quadMesh->height)
    {
        R_SyncRenderThread();
        R_SetQuadMesh(quadMesh, x, y, width, height, 0.0, 0.0, 1.0, 1.0, 0xFFFFFFFF);
        if (x != quadMesh->x || y != quadMesh->y || width != quadMesh->width || height != quadMesh->height)
            MyAssertHandler(
                ".\\r_scene.cpp",
                1339,
                1,
                "%s",
                "quadMesh->x == x && quadMesh->y == y && quadMesh->width == width && quadMesh->height == height");
    }
}

void __cdecl R_GenerateSortedSunShadowDrawSurfs(GfxViewInfo *viewInfo)
{
    PROF_SCOPED("GenerateSunShadow");
    R_MergeAndEmitSunShadowMapsSurfs(viewInfo);
}

void __cdecl R_AddEmissiveSpotLight(GfxViewInfo *viewInfo)
{
    bool v1; // [esp+8h] [ebp-8h]

    viewInfo->emissiveSpotLightCount = 0;
    v1 = r_dlightLimit->current.integer && gfxDrawMethod.drawScene == GFX_DRAW_SCENE_STANDARD;
    if (v1 && !R_CullDynamicSpotLightInCameraView())
    {
        iassert( scene.addedLightCount > 0 );
        iassert( !scene.isAddedLightCulled[0] );
        //iassert( spotLight->type == GFX_LIGHT_TYPE_SPOT );
        iassert(scene.addedLight[0].type == GFX_LIGHT_TYPE_SPOT);
        memcpy(&viewInfo->emissiveSpotLight, scene.addedLight, sizeof(viewInfo->emissiveSpotLight));
        viewInfo->emissiveSpotLightIndex = 0;
        viewInfo->emissiveSpotDrawSurfCount = 0;
        viewInfo->emissiveSpotDrawSurfs = 0;
        viewInfo->emissiveSpotLightCount = 1;
        if (scene.addedLight[0].canUseShadowMap)
            R_AddDynamicShadowableLight(viewInfo, scene.addedLight);
    }
}

void R_GenerateMarkVertsForDynamicModels()
{
    GfxSceneModel *sceneModel; // [esp+4h] [ebp-24h]
    int dobjIndex; // [esp+8h] [ebp-20h]
    uint8_t reflectionProbeIndex; // [esp+Fh] [ebp-19h]
    uint32_t indexCount; // [esp+10h] [ebp-18h] BYREF
    int brushModelIndex; // [esp+14h] [ebp-14h]
    uint16_t entnum; // [esp+18h] [ebp-10h]
    uint16_t lightHandle; // [esp+1Ch] [ebp-Ch]
    int modelIndex; // [esp+20h] [ebp-8h]
    GfxSceneEntity *sceneEntity; // [esp+24h] [ebp-4h]

    FX_BeginGeneratingMarkVertsForEntModels(scene.dpvs.localClientNum, &indexCount);
    for (dobjIndex = 0; dobjIndex != scene.sceneDObjCount; ++dobjIndex)
    {
        sceneEntity = &scene.sceneDObj[dobjIndex];
        entnum = sceneEntity->entnum;
        if (entnum < gfxCfg.entnumOrdinaryEnd && (scene.sceneDObjVisData[0][dobjIndex] & 1) != 0)
        {
            lightHandle = sceneEntity->info.pose->lightingHandle;
            FX_GenerateMarkVertsForEntDObj(
                scene.dpvs.localClientNum,
                entnum,
                &indexCount,
                lightHandle,
                sceneEntity->reflectionProbeIndex,
                sceneEntity->obj,
                sceneEntity->info.pose);
        }
    }
    for (modelIndex = 0; modelIndex != scene.sceneModelCount; ++modelIndex)
    {
        sceneModel = &scene.sceneModel[modelIndex];
        entnum = sceneModel->entnum;
        if (entnum < gfxCfg.entnumOrdinaryEnd && (scene.sceneModelVisData[0][modelIndex] & 1) != 0)
        {
            reflectionProbeIndex = sceneModel->reflectionProbeIndex;
            iassert( sceneModel->cachedLightingHandle );
            if (sceneModel->obj)
                FX_GenerateMarkVertsForEntXModel(
                    scene.dpvs.localClientNum,
                    entnum,
                    &indexCount,
                    *sceneModel->cachedLightingHandle,
                    reflectionProbeIndex,
                    &sceneModel->placement);
        }
    }
    for (brushModelIndex = 0; brushModelIndex != scene.sceneBrushCount; ++brushModelIndex)
    {
        entnum = scene.sceneBrush[brushModelIndex].entnum;
        if (entnum < gfxCfg.entnumOrdinaryEnd && (scene.sceneBrushVisData[0][brushModelIndex] & 1) != 0)
            FX_GenerateMarkVertsForEntBrush(
                scene.dpvs.localClientNum,
                entnum,
                &indexCount,
                scene.sceneBrush[brushModelIndex].reflectionProbeIndex,
                &scene.sceneBrush[brushModelIndex].placement);
    }
    FX_EndGeneratingMarkVertsForEntModels(scene.dpvs.localClientNum);
}

int __cdecl R_GetVisibleDLights(const GfxLight **visibleLights)
{
    int visibleLightCount; // [esp+4h] [ebp-4h]

    KISAK_NULLSUB();
    visibleLightCount = 0;
    if (r_dlightLimit->current.integer && gfxDrawMethod.drawScene == GFX_DRAW_SCENE_STANDARD)
    {
        R_CullDynamicPointLightsInCameraView();
        KISAK_NULLSUB();
        return R_GetPointLightPartitions(visibleLights);
    }
    return visibleLightCount;
}

void __cdecl R_GetLightSurfs(int visibleLightCount, const GfxLight **visibleLights)
{
    if (visibleLightCount)
    {
        PROF_SCOPED("R_GetLightSurfs");
        {
            PROF_SCOPED("light surfs bsp");
            R_GetBspLightSurfs(visibleLights, visibleLightCount);
        }
        {
            PROF_SCOPED("light surfs smodel");
            R_GetStaticModelLightSurfs(visibleLights, visibleLightCount);
        }
        {
            PROF_SCOPED("light surfs scene ent");
            R_GetSceneEntLightSurfs(visibleLights, visibleLightCount);
        }
    }
}

void __cdecl R_GetPointLightShadowSurfs(GfxViewInfo *viewInfo, GfxVisibleLight *visibleLights, const GfxLight **lights)
{
    if (viewInfo->emissiveSpotLightCount)
    {
        iassert( viewInfo->emissiveSpotLightCount == 1 );
        if (viewInfo->emissiveSpotLightIndex >= 4)
            MyAssertHandler(
                ".\\r_scene.cpp",
                1650,
                0,
                "viewInfo->emissiveSpotLightIndex doesn't index MAX_VISIBLE_DLIGHTS\n\t%i not in [0, %i)",
                viewInfo->emissiveSpotLightIndex,
                4);
        iassert( viewInfo->emissiveSpotLightIndex == 0 );
        iassert( lights[0]->type == GFX_LIGHT_TYPE_SPOT );
        viewInfo->emissiveSpotDrawSurfCount = visibleLights->drawSurfCount;
        viewInfo->emissiveSpotDrawSurfs = visibleLights->drawSurfs;
    }
}

MaterialTechniqueType __cdecl R_GetEmissiveTechnique(const GfxViewInfo *viewInfo, MaterialTechniqueType baseTech)
{
    if (baseTech != TECHNIQUE_EMISSIVE)
        return baseTech;
    if (!viewInfo->emissiveSpotLightCount || !r_spotLightShadows->current.enabled)
        return TECHNIQUE_EMISSIVE;
    iassert( comWorld.isInUse );
    if (!Com_BitCheckAssert(frontEndDataOut->shadowableLightHasShadowMap, comWorld.primaryLightCount, 32))
        return TECHNIQUE_EMISSIVE;
    iassert( comWorld.isInUse );
    if (comWorld.primaryLightCount + 1 != viewInfo->shadowableLightCount)
        MyAssertHandler(
            ".\\r_scene.cpp",
            1669,
            0,
            "%s",
            "Com_GetPrimaryLightCount() + GFX_MAX_EMISSIVE_SPOT_LIGHTS == viewInfo->shadowableLightCount");
    return TECHNIQUE_EMISSIVE_SHADOW;
}

void __cdecl R_SetSunShadowConstants(GfxCmdBufInput *input, const GfxSunShadowProjection *sunProj)
{
    R_SetInputCodeConstantFromVec4(input, CONST_SRC_CODE_SHADOWMAP_SWITCH_PARTITION, sunProj->switchPartition);
    R_SetInputCodeConstantFromVec4(input, CONST_SRC_CODE_SHADOWMAP_SCALE, sunProj->shadowmapScale);
}

void __cdecl R_SetSunConstants(GfxCmdBufInput *input)
{
    const GfxLight *sun; // [esp+1Ch] [ebp-10h]
    float specularColor[3]; // [esp+20h] [ebp-Ch] BYREF

    iassert( input->data->sunLight.type == GFX_LIGHT_TYPE_DIR );
    sun = &input->data->sunLight;
    Vec3Scale(input->data->sunLight.color, r_specularColorScale->current.value, specularColor);
    R_SetInputCodeConstantFromVec4(input, CONST_SRC_CODE_SUN_POSITION, sun->dir);
    R_SetInputCodeConstant(input, CONST_SRC_CODE_SUN_DIFFUSE, sun->color[0], sun->color[1], sun->color[2], 1.0);
    R_SetInputCodeConstant(input, CONST_SRC_CODE_SUN_SPECULAR, specularColor[0], specularColor[1], specularColor[2], 1.0);
}

void R_DrawCineWarning()
{
    Font_s *font; // [esp+1Ch] [ebp-8h]
    const char *msg; // [esp+20h] [ebp-4h]

    if (com_statmon->current.enabled && R_Cinematic_IsStarted())
    {
        msg = "CINE";
        font = R_RegisterFont("fonts/consoleFont", IMAGE_TRACK_DEBUG);
        if (R_Cinematic_IsUnderrun())
            msg = "CINE UNDERRUN!";
        R_AddCmdDrawText((char*)msg, 0x7FFFFFFF, font, 0.0, 360.0, 1.5, 2.0, 0.0, colorRedFaded, 0);
    }
}

void __cdecl R_SetSceneParms(const refdef_s *refdef, GfxSceneParms *sceneParms)
{
    bool v2; // [esp+10h] [ebp-4h]

    iassert( refdef );
    iassert( sceneParms );
    iassert(refdef->blurRadius >= 0.0f);

    sceneParms->localClientNum = refdef->localClientNum;
    sceneParms->blurRadius = refdef->blurRadius;
    memcpy(&sceneParms->dof, &refdef->dof, sizeof(sceneParms->dof));
    memcpy(&sceneParms->film, &refdef->film, 0x40u);
    v2 = refdef->width == vidConfig.displayWidth && refdef->height == vidConfig.displayHeight;
    sceneParms->isRenderingFullScreen = v2;
    sceneParms->displayViewport.x = refdef->x;
    sceneParms->displayViewport.y = refdef->y;
    sceneParms->displayViewport.width = refdef->width;
    sceneParms->displayViewport.height = refdef->height;
    sceneParms->sceneViewport.x = vidConfig.sceneWidth * refdef->x / vidConfig.displayWidth;
    sceneParms->sceneViewport.y = vidConfig.sceneHeight * refdef->y / vidConfig.displayHeight;
    sceneParms->sceneViewport.width = vidConfig.sceneWidth * (refdef->width + refdef->x) / vidConfig.displayWidth
        - sceneParms->sceneViewport.x;
    sceneParms->sceneViewport.height = vidConfig.sceneHeight * (refdef->height + refdef->y) / vidConfig.displayHeight
        - sceneParms->sceneViewport.y;
    if (refdef->useScissorViewport)
    {
        sceneParms->scissorViewport.x = vidConfig.sceneWidth * refdef->scissorViewport.x / vidConfig.displayWidth;
        sceneParms->scissorViewport.y = vidConfig.sceneHeight * refdef->scissorViewport.y / vidConfig.displayHeight;
        sceneParms->scissorViewport.width = vidConfig.sceneWidth
            * (refdef->scissorViewport.width + refdef->scissorViewport.x)
            / vidConfig.displayWidth
            - sceneParms->scissorViewport.x;
        sceneParms->scissorViewport.height = vidConfig.sceneHeight
            * (refdef->scissorViewport.height + refdef->scissorViewport.y)
            / vidConfig.displayHeight
            - sceneParms->scissorViewport.y;
    }
    else
    {
        sceneParms->scissorViewport = sceneParms->sceneViewport;
    }
    sceneParms->primaryLights = refdef->primaryLights;
}

void __cdecl R_LinkDObjEntity(uint32_t localClientNum, uint32_t entnum, float *origin, float radius)
{
    // T4 has no IW3 cell or primary-light tables. Its scene visibility must
    // be derived from the active view until a T4 visibility provider exists.
    if (DB_IsT4WorldSession() || DB_IsIW4WorldSession() || JSG_T5IsGameplayWorld())
        return;
    R_FilterDObjIntoCells(localClientNum, entnum, origin, radius);
    R_LinkSphereEntityToPrimaryLights(localClientNum, entnum, origin, radius);
}

void __cdecl R_LinkBModelEntity(uint32_t localClientNum, uint32_t entnum, GfxBrushModel *bmodel)
{
    if (DB_IsT4WorldSession() || DB_IsIW4WorldSession() || JSG_T5IsGameplayWorld())
        return;
    R_FilterBModelIntoCells(localClientNum, entnum, bmodel);
    R_LinkBoxEntityToPrimaryLights(localClientNum, entnum, bmodel->writable.mins, bmodel->writable.maxs);
}

void __cdecl R_UnlinkEntity(uint32_t localClientNum, uint32_t entnum)
{
    if (DB_IsT4WorldSession() || DB_IsIW4WorldSession() || JSG_T5IsGameplayWorld())
        return;
    R_UnfilterEntFromCells(localClientNum, entnum);
    R_UnlinkEntityFromPrimaryLights(localClientNum, entnum);
}

void __cdecl R_LinkDynEnt(uint32_t dynEntId, DynEntityDrawType drawType, float *mins, float *maxs)
{
    if (DB_IsT4WorldSession() || DB_IsIW4WorldSession() || JSG_T5IsGameplayWorld())
        return;
    R_FilterDynEntIntoCells(dynEntId, drawType, mins, maxs);
    R_LinkDynEntToPrimaryLights(dynEntId, drawType, mins, maxs);
}

void __cdecl R_UnlinkDynEnt(uint32_t dynEntId, DynEntityDrawType drawType)
{
    if (DB_IsT4WorldSession())
        return;
    R_UnfilterDynEntFromCells(dynEntId, drawType);
    R_UnlinkDynEntFromPrimaryLights(dynEntId, drawType);
}

#ifdef KISAK_RADIANT
// ─────────────────────────────────────────────────────────────────────────────
// Editor 2D-view scene setup — IDB R_SetSceneParms @ 0x5062b0 (cod3src r_scene.cpp).
// Renamed R_Ed_SetSceneParms to avoid colliding with kisak's refdef-based
// R_SetSceneParms above. The editor's variant takes an explicit view origin/axis
// and a (typically orthographic) projection — built by xywnd.cpp's SetupProjectionMtx
// — and sets up a single GfxViewParms, then emits the begin-view + viewport +
// depth/stencil-clear commands the XY/Z/Camera draws render against.
//
// Single static GfxViewParms: kisak's GfxBackEndData carries only one view, and
// editor rendering is SYNCHRONOUS (R_BeginRegistration_R_InitHardware starts no SMP
// worker threads → R_HandOffToBackend returns false → the backend runs inside the
// same R_IssueRenderCommands call), so the pointer handed through RC_BEGIN_VIEW is
// valid front-end → back-end without double-buffering. (The IDB allocated from a
// frontEndDataOut->viewParms[28] ring for its 5 simultaneous windows — Phase-5.)
// scene.def time is left 0: the grid's line material is unlit/static, no animation.
// ─────────────────────────────────────────────────────────────────────────────
static GfxViewParms s_edViewParms;

// Inverse-and-validate the editor VP in one pass, byte-for-byte mirroring com_math.cpp's
// MatrixInverse44 (the transpose + 12-tmp "gluInvertMatrix" form — NOT the original binary's
// distinct cofactor layout, whose float32 rounding differs) so the dry-run det MATCHES the
// engine's bit-for-bit.  Returns false (degenerate) instead of ASSERTING on a singular det,
// then applies the same r_state_utils.cpp:20 ortho check on the result.  outInv (optional)
// receives the computed inverse VP.
static bool Ed_InvertAndCheckVP(const float (*vp)[4], float (*outInv)[4])
{
    float src[16];
    float tmp[12];
    for (int i = 0; i < 4; ++i)
    {
        src[i]      = vp[i][0];
        src[i + 4]  = vp[i][1];
        src[i + 8]  = vp[i][2];
        src[i + 12] = vp[i][3];
    }
    float dst[4][4];
    tmp[0] = src[10] * src[15];  tmp[1] = src[11] * src[14];  tmp[2] = src[9] * src[15];
    tmp[3] = src[11] * src[13];  tmp[4] = src[9] * src[14];   tmp[5] = src[10] * src[13];
    tmp[6] = src[8] * src[15];   tmp[7] = src[11] * src[12];  tmp[8] = src[8] * src[14];
    tmp[9] = src[10] * src[12];  tmp[10] = src[8] * src[13];  tmp[11] = src[9] * src[12];
    dst[0][0] = tmp[0]*src[5] + tmp[3]*src[6] + tmp[4]*src[7];
    dst[0][0] = dst[0][0] - (tmp[1]*src[5] + tmp[2]*src[6] + tmp[5]*src[7]);
    dst[0][1] = tmp[1]*src[4] + tmp[6]*src[6] + tmp[9]*src[7];
    dst[0][1] = dst[0][1] - (tmp[0]*src[4] + tmp[7]*src[6] + tmp[8]*src[7]);
    dst[0][2] = tmp[2]*src[4] + tmp[7]*src[5] + tmp[10]*src[7];
    dst[0][2] = dst[0][2] - (tmp[3]*src[4] + tmp[6]*src[5] + tmp[11]*src[7]);
    dst[0][3] = tmp[5]*src[4] + tmp[8]*src[5] + tmp[11]*src[6];
    dst[0][3] = dst[0][3] - (tmp[4]*src[4] + tmp[9]*src[5] + tmp[10]*src[6]);
    dst[1][0] = tmp[1]*src[1] + tmp[2]*src[2] + tmp[5]*src[3];
    dst[1][0] = dst[1][0] - (tmp[0]*src[1] + tmp[3]*src[2] + tmp[4]*src[3]);
    dst[1][1] = tmp[0]*src[0] + tmp[7]*src[2] + tmp[8]*src[3];
    dst[1][1] = dst[1][1] - (tmp[1]*src[0] + tmp[6]*src[2] + tmp[9]*src[3]);
    dst[1][2] = tmp[3]*src[0] + tmp[6]*src[1] + tmp[11]*src[3];
    dst[1][2] = dst[1][2] - (tmp[2]*src[0] + tmp[7]*src[1] + tmp[10]*src[3]);
    dst[1][3] = tmp[4]*src[0] + tmp[9]*src[1] + tmp[10]*src[2];
    dst[1][3] = dst[1][3] - (tmp[5]*src[0] + tmp[8]*src[1] + tmp[11]*src[2]);
    tmp[0] = src[2]*src[7];   tmp[1] = src[3]*src[6];   tmp[2] = src[1]*src[7];
    tmp[3] = src[3]*src[5];   tmp[4] = src[1]*src[6];   tmp[5] = src[2]*src[5];
    tmp[6] = src[0]*src[7];   tmp[7] = src[3]*src[4];   tmp[8] = src[0]*src[6];
    tmp[9] = src[2]*src[4];   tmp[10] = src[0]*src[5];  tmp[11] = src[1]*src[4];
    dst[2][0] = tmp[0]*src[13] + tmp[3]*src[14] + tmp[4]*src[15];
    dst[2][0] = dst[2][0] - (tmp[1]*src[13] + tmp[2]*src[14] + tmp[5]*src[15]);
    dst[2][1] = tmp[1]*src[12] + tmp[6]*src[14] + tmp[9]*src[15];
    dst[2][1] = dst[2][1] - (tmp[0]*src[12] + tmp[7]*src[14] + tmp[8]*src[15]);
    dst[2][2] = tmp[2]*src[12] + tmp[7]*src[13] + tmp[10]*src[15];
    dst[2][2] = dst[2][2] - (tmp[3]*src[12] + tmp[6]*src[13] + tmp[11]*src[15]);
    dst[2][3] = tmp[5]*src[12] + tmp[8]*src[13] + tmp[11]*src[14];
    dst[2][3] = dst[2][3] - (tmp[4]*src[12] + tmp[9]*src[13] + tmp[10]*src[14]);
    dst[3][0] = tmp[2]*src[10] + tmp[5]*src[11] + tmp[1]*src[9];
    dst[3][0] = dst[3][0] - (tmp[4]*src[11] + tmp[0]*src[9] + tmp[3]*src[10]);
    dst[3][1] = tmp[8]*src[11] + tmp[0]*src[8] + tmp[7]*src[10];
    dst[3][1] = dst[3][1] - (tmp[6]*src[10] + tmp[9]*src[11] + tmp[1]*src[8]);
    dst[3][2] = tmp[6]*src[9] + tmp[11]*src[11] + tmp[3]*src[8];
    dst[3][2] = dst[3][2] - (tmp[10]*src[11] + tmp[2]*src[8] + tmp[7]*src[9]);
    dst[3][3] = tmp[10]*src[10] + tmp[4]*src[8] + tmp[9]*src[9];
    dst[3][3] = dst[3][3] - (tmp[8]*src[9] + tmp[11]*src[10] + tmp[5]*src[8]);
    float det = src[0]*dst[0][0] + src[1]*dst[0][1] + src[2]*dst[0][2] + src[3]*dst[0][3];
    // Reject not just det==0 but a det whose magnitude is negligible vs the matrix scale: the
    // engine's MatrixInverse44 asserts only on det EXACTLY 0, but a near-zero det means the float
    // inverse is garbage (which is exactly when the ortho check below would fail anyway), and it
    // gives a margin against any 1-ULP divergence between this mirror and the engine's own copy
    // (so the guard never passes a frame the engine would then assert on).  The reference scale
    // is |det of a non-degenerate VP| ~ 1; 1e-20f is far below any real editor projection's det.
    if ( !(I_fabs(det) > 1.0e-20f) )
        return false;   // singular / near-singular VP — MatrixInverse44 would assert. Drop frame.
    det = 1.0f / det;
    float *d = &dst[0][0];
    for (int i = 0; i < 16; ++i)
        d[i] = d[i] * det;
    if ( outInv )
        memcpy(outInv, dst, sizeof(dst));

    // Now the exact quantity R_DeriveNearPlaneConstantsForView (r_state_utils.cpp:20) asserts on.
    const float m03 = dst[0][3];
    const float m13 = dst[1][3];
    const float m33 = dst[3][3];
    if ( m33 == 0.0f )
        return false;
    const float tol = 1.0e-5f * m33;   // engine compares fabs(m03/m13) against RAW m[3][3] (sign matters)
    if ( !(I_fabs(m03) < tol) )
        return false;
    if ( !(I_fabs(m13) < tol) )
        return false;
    return true;
}

// Side-effect-free dry run of the editor scene-setup matrix math, returning whether the
// resulting inverse-view-projection would PASS the engine's R_DeriveNearPlaneConstantsForView
// ortho/determinant asserts (r_state_utils.cpp:20-22).  The editor scene-setup call sites
// (CXYWnd/CCamWnd::SetupScene) call this BEFORE submitting the begin-view command, so a
// degenerate projection (e.g. a far-from-origin perspective camera whose float32 4x4 inverse
// loses the sign/orthogonality of m[3][3]/m[0][3]) is detected and the bad frame is dropped
// radiant-side rather than tripping the shared assert.  Uses a local scratch GfxViewParms —
// does NOT touch s_edViewParms or queue any command.
bool R_Ed_ProjectionWouldBeValid(const float *org, const float (*axis)[3], const GfxMatrix *projection)
{
    GfxViewParms scratch;
    memset((uint8_t *)&scratch, 0, sizeof(scratch));
    scratch.origin[0] = org[0];
    scratch.origin[1] = org[1];
    scratch.origin[2] = org[2];
    scratch.origin[3] = 1.0f;
    memcpy(scratch.axis, axis, sizeof(scratch.axis));
    MatrixForViewer(scratch.viewMatrix.m, scratch.origin, scratch.axis);
    memcpy(&scratch.projectionMatrix, projection, sizeof(scratch.projectionMatrix));
    MatrixMultiply44(scratch.viewMatrix.m, scratch.projectionMatrix.m, scratch.viewProjectionMatrix.m);
    // Invert + validate with the assert-free mirror of com_math.cpp's MatrixInverse44 so a
    // singular VP is reported degenerate instead of crashing the dry run.
    return Ed_InvertAndCheckVP((const float (*)[4])scratch.viewProjectionMatrix.m, nullptr);
}

void __cdecl R_Ed_SetSceneParms(const float *org, const float (*axis)[3], const GfxMatrix *projection)
{
    iassert( org );
    iassert( axis );
    iassert( projection );

    GfxViewParms *viewParms = &s_edViewParms;

    scene.def.time         = 0;
    scene.def.floatTime    = 0.0f;
    scene.def.viewOffset[0] = 0.0f;
    scene.def.viewOffset[1] = 0.0f;
    scene.def.viewOffset[2] = 0.0f;

    memset((uint8_t *)viewParms, 0, sizeof(GfxViewParms));
    viewParms->origin[0] = org[0];
    viewParms->origin[1] = org[1];
    viewParms->origin[2] = org[2];
    viewParms->origin[3] = 1.0f;
    memcpy(viewParms->axis, axis, sizeof(viewParms->axis));          // IDB CopyAxis (0x4a8860)
    MatrixForViewer(viewParms->viewMatrix.m, viewParms->origin, viewParms->axis);
    memcpy(&viewParms->projectionMatrix, projection, sizeof(viewParms->projectionMatrix));
    viewParms->depthHackNearClip = projection->m[3][2];
    R_SetupViewProjectionMatrices(viewParms);                       // viewProj = view*proj; + inverse

    rg.viewOrg[0] = org[0];
    rg.viewOrg[1] = org[1];
    rg.viewOrg[2] = org[2];
    rg.viewDir[0] = axis[0][0];
    rg.viewDir[1] = axis[0][1];
    rg.viewDir[2] = axis[0][2];

    R_AddBeginViewCmd(&scene.def, viewParms);
    R_AddCmdSetViewportValues(0, 0, dx.windows[dx.targetWindowIndex].width, dx.windows[dx.targetWindowIndex].height);

    float white[4] = { 1.0f, 1.0f, 1.0f, 1.0f };
    R_AddCmdClearScreen(6, white, 1.0f, 0);                         // IDB R_AddClearCmd(6, colorWhite, ...) depth+stencil
}

#endif // KISAK_RADIANT

