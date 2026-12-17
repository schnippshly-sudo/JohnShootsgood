#include <universal/q_shared.h>
#include "r_draw_bsp.h"
#include "r_state.h"
#include "rb_logfile.h"
#include "r_dvars.h"
#include "r_state.h"
#include "r_shade.h"
#include "rb_stats.h"
#include "rb_tess.h"
#include "r_pretess.h"

#ifdef KISAK_MP
static uint64_t R_SplitBspTraceHash(const void *data, size_t size)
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

static void R_TraceSplitBspSurface(
    const char *stage,
    uint32_t surfaceIndex,
    uint32_t baseIndex,
    uint32_t triangleCount,
    const GfxSurface *surface,
    GfxCmdBufContext context)
{
    static uint32_t traceCount[GFX_MAX_CLIENT_VIEWS] = {};
    const dvar_s *trace = Dvar_FindVar("iw3_campaign_splitScreenBackendSurfaceTrace");
    const dvar_s *traceIndex = Dvar_FindVar("iw3_campaign_splitScreenBackendSurfaceTraceIndex");
    const GfxBackEndData *data = backEndData;
    const uint32_t viewIndex = data ? data->viewInfoIndex : UINT32_MAX;
    const int client = data && viewIndex < data->viewInfoCount
        ? static_cast<int>(data->viewInfo[viewIndex].localClientNum) : -1;
    if (!trace || trace->type != DVAR_TYPE_BOOL || !trace->current.enabled
        || !traceIndex || traceIndex->type != DVAR_TYPE_INT
        || traceIndex->current.integer < 0
        || surfaceIndex != static_cast<uint32_t>(traceIndex->current.integer)
        || client < 0 || client >= ARRAY_COUNT(traceCount) || traceCount[client] >= 8
        || !context.state || !context.state->prim.device)
        return;

    ++traceCount[client];
    IDirect3DDevice9 *device = context.state->prim.device;
    D3DVIEWPORT9 viewport{};
    RECT scissor{};
    DWORD scissorEnabled = 0;
    DWORD depthEnabled = 0;
    DWORD depthWrite = 0;
    DWORD depthFunction = 0;
    DWORD cullMode = 0;
    DWORD alphaBlend = 0;
    IDirect3DSurface9 *colorTarget = nullptr;
    IDirect3DSurface9 *depthTarget = nullptr;
    const HRESULT viewportHr = device->GetViewport(&viewport);
    const HRESULT scissorHr = device->GetScissorRect(&scissor);
    device->GetRenderState(D3DRS_SCISSORTESTENABLE, &scissorEnabled);
    device->GetRenderState(D3DRS_ZENABLE, &depthEnabled);
    device->GetRenderState(D3DRS_ZWRITEENABLE, &depthWrite);
    device->GetRenderState(D3DRS_ZFUNC, &depthFunction);
    device->GetRenderState(D3DRS_CULLMODE, &cullMode);
    device->GetRenderState(D3DRS_ALPHABLENDENABLE, &alphaBlend);
    device->GetRenderTarget(0, &colorTarget);
    device->GetDepthStencilSurface(&depthTarget);
    const GfxBackEndData *backend = data;
    const GfxViewInfo *view = backend && viewIndex < backend->viewInfoCount
        ? &backend->viewInfo[viewIndex] : nullptr;
    const uint64_t viewProjectionHash = view
        ? R_SplitBspTraceHash(&view->viewParms.viewProjectionMatrix, sizeof(view->viewParms.viewProjectionMatrix)) : 0;
    const uint64_t vertexConstantsHash = R_SplitBspTraceHash(
        context.state->vertexShaderConstState, sizeof(context.state->vertexShaderConstState));
    const uint64_t pixelConstantsHash = R_SplitBspTraceHash(
        context.state->pixelShaderConstState, sizeof(context.state->pixelShaderConstState));
    const srfTriangles_t &tris = surface->tris;
    Com_Printf(CON_CHANNEL_GFX,
        "Split BSP target stage=%s view=%u client=%d frame=%u surface=%u material='%s' tris=%u firstVertex=%d vertexCount=%u baseIndex=%u worldBaseIndex=%d bounds=[%.1f %.1f %.1f]-[%.1f %.1f %.1f] target=%p depth=%p viewportHr=0x%08X viewport=[%u,%u %ux%u] scissorHr=0x%08X scissor=[%ld,%ld-%ld,%ld] scissorOn=%u z=%u/%u/%u cull=%u alpha=%u viewProj=%016llX constants=%016llX/%016llX drawMaterial=%p pass=%p passIndex=%u shaders=%p/%p state=%08X/%08X VB=%p+%u stride=%u IB=%p.\n",
        stage, viewIndex, client, backend ? backend->frameCount : 0, surfaceIndex,
        surface->material && surface->material->info.name ? surface->material->info.name : "<unnamed>",
        triangleCount, tris.firstVertex, tris.vertexCount, baseIndex, tris.baseIndex,
        surface->bounds[0][0], surface->bounds[0][1], surface->bounds[0][2],
        surface->bounds[1][0], surface->bounds[1][1], surface->bounds[1][2],
        colorTarget, depthTarget, static_cast<unsigned int>(viewportHr),
        viewport.X, viewport.Y, viewport.Width, viewport.Height,
        static_cast<unsigned int>(scissorHr), scissor.left, scissor.top, scissor.right, scissor.bottom,
        scissorEnabled, depthEnabled, depthWrite, depthFunction, cullMode, alphaBlend,
        static_cast<unsigned long long>(viewProjectionHash),
        static_cast<unsigned long long>(vertexConstantsHash),
        static_cast<unsigned long long>(pixelConstantsHash), context.state->material,
        context.state->pass, context.state->passIndex, context.state->vertexShader,
        context.state->pixelShader, context.state->activeStateBits[0], context.state->activeStateBits[1],
        context.state->prim.streams[0].vb, context.state->prim.streams[0].offset,
        context.state->prim.streams[0].stride, context.state->prim.indexBuffer);
    if (colorTarget)
        colorTarget->Release();
    if (depthTarget)
        depthTarget->Release();
}
#endif

const int g_layerDataStride[16] = { 0, 0, 0, 8, 12, 16, 20, 24, 24, 28, 32, 32, 36, 40, 0, 0 }; // idb

void __cdecl R_SetStreamSource(
    GfxCmdBufPrimState *primState,
    IDirect3DVertexBuffer9 *vb,
    uint32_t vertexOffset,
    uint32_t vertexStride)
{
    if (primState->streams[0].vb != vb
        || primState->streams[0].offset != vertexOffset
        || primState->streams[0].stride != vertexStride)
    {
        R_ChangeStreamSource(primState, 0, vb, vertexOffset, vertexStride);
    }
    if (primState->streams[1].vb || primState->streams[1].offset || primState->streams[1].stride)
        R_ChangeStreamSource(primState, 1u, 0, 0, 0);
}

void __cdecl R_HW_SetSamplerTexture(IDirect3DDevice9 *device, uint32_t samplerIndex, const GfxTexture *texture)
{
    int hr; // [esp+0h] [ebp-4h]

    iassert(texture);
    iassert(texture->basemap);

    do
    {
        if (r_logFile && r_logFile->current.integer)
            RB_LogPrint("device->SetTexture( samplerIndex, texture->basemap )\n");

        hr = device->SetTexture(samplerIndex, texture->basemap);
        if (hr < 0)
        {
            do
            {
                ++g_disableRendering;
                Com_Error(
                    ERR_FATAL,
                    "c:\\trees\\cod3\\src\\gfx_d3d\\r_setstate_d3d.h (%i) device->SetTexture( samplerIndex, texture->basemap ) failed: %s\n",
                    121,
                    R_ErrorDescription(hr));
            } while (alwaysfails);
        }
    } while (alwaysfails);
}

void __cdecl R_SetStreamsForBspSurface(GfxCmdBufPrimState *state, const srfTriangles_t *tris)
{
    int vertexLayerData; // [esp+0h] [ebp-2Ch]
    IDirect3DVertexBuffer9 *layerVb; // [esp+4h] [ebp-28h]
    int vertexOffset; // [esp+8h] [ebp-24h]
    IDirect3DVertexBuffer9 *vb; // [esp+Ch] [ebp-20h]
    uint32_t layerDataStride; // [esp+28h] [ebp-4h]

    layerDataStride = g_layerDataStride[state->vertDeclType];
    if (layerDataStride)
    {
        vertexLayerData = tris->vertexLayerData;
        layerVb = rgp.world->vld.layerVb;
        vertexOffset = 44 * tris->firstVertex;
        vb = rgp.world->vd.worldVb;
        if (state->streams[0].vb != vb || state->streams[0].offset != vertexOffset || state->streams[0].stride != 44)
            R_ChangeStreamSource(state, 0, vb, vertexOffset, 0x2Cu);
        if (state->streams[1].vb != layerVb
            || state->streams[1].offset != vertexLayerData
            || state->streams[1].stride != layerDataStride)
        {
            R_ChangeStreamSource(state, 1u, layerVb, vertexLayerData, layerDataStride);
        }
    }
    else
    {
        R_SetStreamSource(state, rgp.world->vd.worldVb, 44 * tris->firstVertex, 0x2Cu);
    }
}

void __cdecl R_DrawBspDrawSurfsLit(
    const uint32_t *primDrawSurfPos,
    GfxCmdBufContext context,
    GfxCmdBufContext prepassContext)
{
    GfxTrianglesDrawStream drawStream; // [esp+4h] [ebp-38h] BYREF
    const MaterialPass *pass; // [esp+34h] [ebp-8h]
    uint32_t customSamplerFlags; // [esp+38h] [ebp-4h]

    pass = context.state->pass;
    customSamplerFlags = pass->customSamplerFlags;
    if ((customSamplerFlags & 1) != 0)
        R_SetSamplerState(context.state, 1u, 0x72u);
    if ((customSamplerFlags & 2) != 0)
        R_SetSamplerState(context.state, 2u, 0x62u);
    if ((customSamplerFlags & 4) != 0)
        R_SetSamplerState(context.state, 3u, 0x62u);
    drawStream.reflectionProbeTexture = context.state->samplerTexture[1];
    drawStream.lightmapPrimaryTexture = context.state->samplerTexture[2];
    drawStream.lightmapSecondaryTexture = context.state->samplerTexture[3];
    drawStream.reflectionProbeCount = rgp.world->reflectionProbeCount;
    drawStream.lightmapCount = rgp.world->lightmapCount;
    drawStream.reflectionProbeTextures = rgp.world->reflectionProbeTextures;
    drawStream.lightmapPrimaryTextures = rgp.world->lightmapPrimaryTextures;
    drawStream.lightmapSecondaryTextures = rgp.world->lightmapSecondaryTextures;
    drawStream.whiteTexture = &rgp.whiteImage->texture;
    drawStream.primDrawSurfPos = primDrawSurfPos;
    drawStream.customSamplerFlags = pass->customSamplerFlags;
    drawStream.hasSunDirChanged = context.source->input.data->prim.hasSunDirChanged;
    if (prepassContext.state)
        R_DrawTrianglesLit(&drawStream, &context.state->prim, &prepassContext.state->prim);
    else
        R_DrawTrianglesLit(&drawStream, &context.state->prim, 0);
    context.state->samplerTexture[1] = drawStream.reflectionProbeTexture;
    context.state->samplerTexture[2] = drawStream.lightmapPrimaryTexture;
    context.state->samplerTexture[3] = drawStream.lightmapSecondaryTexture;
}

void __cdecl R_DrawTrianglesLit(
    GfxTrianglesDrawStream *drawStream,
    GfxCmdBufPrimState *primState,
    GfxCmdBufPrimState *prepassPrimState)
{
    const GfxTexture *v3; // [esp+0h] [ebp-78h]
    int baseIndex; // [esp+10h] [ebp-68h]
    uint32_t surfIndex; // [esp+14h] [ebp-64h]
    const GfxSurface *tris; // [esp+18h] [ebp-60h]
    const srfTriangles_t *prevTris; // [esp+1Ch] [ebp-5Ch]
    uint32_t lightmapSecondaryFlag; // [esp+20h] [ebp-58h]
    uint32_t reflectionProbeFlag; // [esp+24h] [ebp-54h]
    const GfxTexture *lightmapPrimaryTexture; // [esp+28h] [ebp-50h]
    const uint16_t *list; // [esp+2Ch] [ebp-4Ch] BYREF
    int triCount; // [esp+30h] [ebp-48h]
    uint32_t reflectionProbeIndex; // [esp+34h] [ebp-44h]
    const GfxTexture *reflectionProbeTexture; // [esp+38h] [ebp-40h]
    const GfxTexture *newLightmapPrimaryTexture; // [esp+3Ch] [ebp-3Ch]
    GfxTexture *reflectionProbeTextures; // [esp+40h] [ebp-38h]
    const GfxSurface *bspSurf; // [esp+44h] [ebp-34h]
    uint32_t index; // [esp+48h] [ebp-30h]
    uint32_t lightmapIndex; // [esp+4Ch] [ebp-2Ch]
    const GfxTexture *lightmapSecondaryTexture; // [esp+50h] [ebp-28h]
    const GfxTexture *newLightmapSecondaryTexture; // [esp+54h] [ebp-24h]
    IDirect3DDevice9 *device; // [esp+58h] [ebp-20h]
    uint32_t lightmapPrimaryFlag; // [esp+5Ch] [ebp-1Ch]
    const GfxImage *overrideImage; // [esp+60h] [ebp-18h]
    uint32_t count; // [esp+64h] [ebp-14h] BYREF
    int baseVertex; // [esp+68h] [ebp-10h]
    const GfxTexture *newReflectionProbeTexture; // [esp+6Ch] [ebp-Ch]
    int hasSunDirChanged; // [esp+70h] [ebp-8h]
    int override; // [esp+74h] [ebp-4h]

    reflectionProbeIndex = 255;
    lightmapIndex = 31;
    prevTris = 0;
    triCount = 0;
    baseVertex = -1;
    baseIndex = 0;
    reflectionProbeTexture = drawStream->reflectionProbeTexture;
    lightmapPrimaryTexture = drawStream->lightmapPrimaryTexture;
    lightmapSecondaryTexture = drawStream->lightmapSecondaryTexture;
    reflectionProbeFlag = drawStream->customSamplerFlags & 1;
    lightmapPrimaryFlag = drawStream->customSamplerFlags & 2;
    lightmapSecondaryFlag = drawStream->customSamplerFlags & 4;
    reflectionProbeTextures = drawStream->reflectionProbeTextures;
    hasSunDirChanged = drawStream->hasSunDirChanged;
    override = r_lightMap->current.integer != 1;
    device = primState->device;
    while (R_ReadBspDrawSurfs(&drawStream->primDrawSurfPos, &list, &count))
    {
        for (index = 0; index < count; ++index)
        {
            surfIndex = list[index];
            if (surfIndex >= rgp.world->surfaceCount)
                MyAssertHandler(
                    ".\\r_draw_bsp.cpp",
                    303,
                    0,
                    "surfIndex doesn't index rgp.world->surfaceCount\n\t%i not in [0, %i)",
                    surfIndex,
                    rgp.world->surfaceCount);
            bspSurf = &rgp.world->dpvs.surfaces[surfIndex];
            tris = bspSurf;
            if (reflectionProbeIndex == bspSurf->reflectionProbeIndex && lightmapIndex == bspSurf->lightmapIndex)
            {
                if (baseVertex != bspSurf->tris.firstVertex || baseIndex + 3 * triCount != bspSurf->tris.baseIndex)
                {
                    if (prevTris)
                        R_DrawBspTris(primState, prevTris, triCount);
                    prevTris = &tris->tris;
                    triCount = 0;
                    baseIndex = tris->tris.baseIndex;
                    if (baseVertex != tris->tris.firstVertex)
                    {
                        baseVertex = tris->tris.firstVertex;
                        R_SetStreamsForBspSurface(primState, &tris->tris);
                    }
                }
            }
            else
            {
                if (prevTris)
                    R_DrawBspTris(primState, prevTris, triCount);
                prevTris = &tris->tris;
                triCount = 0;
                baseIndex = tris->tris.baseIndex;
                if (baseVertex != tris->tris.firstVertex)
                {
                    baseVertex = tris->tris.firstVertex;
                    R_SetStreamsForBspSurface(primState, &tris->tris);
                }
                reflectionProbeIndex = bspSurf->reflectionProbeIndex;
                lightmapIndex = bspSurf->lightmapIndex;
                if (reflectionProbeFlag)
                {
                    if (reflectionProbeIndex >= drawStream->reflectionProbeCount)
                        MyAssertHandler(
                            ".\\r_draw_bsp.cpp",
                            337,
                            0,
                            "reflectionProbeIndex doesn't index drawStream->reflectionProbeCount\n\t%i not in [0, %i)",
                            reflectionProbeIndex,
                            drawStream->reflectionProbeCount);
                    newReflectionProbeTexture = &reflectionProbeTextures[reflectionProbeIndex];
                    if (reflectionProbeTexture != newReflectionProbeTexture)
                    {
                        reflectionProbeTexture = newReflectionProbeTexture;
                        R_HW_SetSamplerTexture(device, 1u, newReflectionProbeTexture);
                    }
                }
                if (lightmapIndex == 31)
                {
                    if (lightmapPrimaryFlag)
                        MyAssertHandler(
                            ".\\r_draw_bsp.cpp",
                            390,
                            0,
                            "%s\n\t(bspSurf->material->info.name) = %s",
                            "(!lightmapPrimaryFlag)",
                            bspSurf->material->info.name);
                    if (lightmapSecondaryFlag)
                        MyAssertHandler(
                            ".\\r_draw_bsp.cpp",
                            391,
                            0,
                            "%s\n\t(bspSurf->material->info.name) = %s",
                            "(!lightmapSecondaryFlag)",
                            bspSurf->material->info.name);
                }
                else
                {
                    if (lightmapIndex >= drawStream->lightmapCount)
                        MyAssertHandler(
                            ".\\r_draw_bsp.cpp",
                            348,
                            0,
                            "lightmapIndex doesn't index drawStream->lightmapCount\n\t%i not in [0, %i)",
                            lightmapIndex,
                            drawStream->lightmapCount);
                    if (lightmapPrimaryFlag)
                    {
                        if (override)
                        {
                            overrideImage = R_OverrideGrayscaleImage(r_lightMap);
                            newLightmapPrimaryTexture = &overrideImage->texture;
                        }
                        else
                        {
                            v3 = hasSunDirChanged ? drawStream->whiteTexture : &drawStream->lightmapPrimaryTextures[lightmapIndex];
                            newLightmapPrimaryTexture = v3;
                        }
                        if (lightmapPrimaryTexture != newLightmapPrimaryTexture)
                        {
                            lightmapPrimaryTexture = newLightmapPrimaryTexture;
                            R_HW_SetSamplerTexture(device, 2u, newLightmapPrimaryTexture);
                        }
                    }
                    if (lightmapSecondaryFlag)
                    {
                        if (override)
                        {
                            overrideImage = R_OverrideGrayscaleImage(r_lightMap);
                            newLightmapSecondaryTexture = &overrideImage->texture;
                        }
                        else
                        {
                            newLightmapSecondaryTexture = &drawStream->lightmapSecondaryTextures[lightmapIndex];
                        }
                        if (lightmapSecondaryTexture != newLightmapSecondaryTexture)
                        {
                            lightmapSecondaryTexture = newLightmapSecondaryTexture;
                            R_HW_SetSamplerTexture(device, 3u, newLightmapSecondaryTexture);
                        }
                    }
                }
            }
            triCount += tris->tris.triCount;
            iassert( !prepassPrimState );
        }
    }
    if (prevTris)
        R_DrawBspTris(primState, prevTris, triCount);
    drawStream->reflectionProbeTexture = reflectionProbeTexture;
    drawStream->lightmapPrimaryTexture = lightmapPrimaryTexture;
    drawStream->lightmapSecondaryTexture = lightmapSecondaryTexture;
}

void __cdecl R_DrawBspTris(GfxCmdBufPrimState *state, const srfTriangles_t *tris, uint32_t triCount)
{
    GfxDrawPrimArgs args; // [esp+0h] [ebp-Ch] BYREF

    args.vertexCount = tris->vertexCount;
    args.triCount = triCount;
    args.baseIndex = R_SetIndexData(state, (uint8_t *)&rgp.world->indices[tris->baseIndex], triCount);
    R_DrawIndexedPrimitive(state, &args);
    g_frameStatsCur.geoIndexCount += 3 * triCount;
    iassert( g_primStats );
    g_primStats->dynamicIndexCount += 3 * triCount;
}

int __cdecl R_ReadBspDrawSurfs(
    const uint32_t **primDrawSurfPos,
    const uint16_t **list,
    uint32_t *count)
{
    *count = *(*primDrawSurfPos)++;
    if (!*count)
        return 0;
    *list = (const uint16_t *)*primDrawSurfPos;
    *primDrawSurfPos += (*count + 1) >> 1;
    return 1;
}

void __cdecl R_DrawBspDrawSurfs(const uint32_t *primDrawSurfPos, GfxCmdBufState *state)
{
    GfxTrianglesDrawStream drawStream; // [esp+0h] [ebp-30h] BYREF

    drawStream.primDrawSurfPos = primDrawSurfPos;
    R_DrawTriangles(&drawStream, &state->prim);
}

void __cdecl R_DrawTriangles(GfxTrianglesDrawStream *drawStream, GfxCmdBufPrimState *state)
{
    int baseIndex; // [esp+0h] [ebp-28h]
    const GfxSurface *tris; // [esp+8h] [ebp-20h]
    const srfTriangles_t *prevTris; // [esp+Ch] [ebp-1Ch]
    const uint16_t *list; // [esp+10h] [ebp-18h] BYREF
    int triCount; // [esp+14h] [ebp-14h]
    const GfxSurface *bspSurf; // [esp+18h] [ebp-10h]
    uint32_t index; // [esp+1Ch] [ebp-Ch]
    uint32_t count; // [esp+20h] [ebp-8h] BYREF
    int baseVertex; // [esp+24h] [ebp-4h]

    prevTris = 0;
    triCount = 0;
    baseVertex = -1;
    baseIndex = 0;
    while (R_ReadBspDrawSurfs(&drawStream->primDrawSurfPos, &list, &count))
    {
        for (index = 0; index < count; ++index)
        {
            bspSurf = &rgp.world->dpvs.surfaces[list[index]];
            tris = bspSurf;
            if (baseVertex != bspSurf->tris.firstVertex || baseIndex + 3 * triCount != bspSurf->tris.baseIndex)
            {
                if (prevTris)
                    R_DrawBspTris(state, prevTris, triCount);
                prevTris = &tris->tris;
                triCount = 0;
                baseIndex = tris->tris.baseIndex;
                if (baseVertex != tris->tris.firstVertex)
                {
                    baseVertex = tris->tris.firstVertex;
                    R_SetStreamsForBspSurface(state, &tris->tris);
                }
            }
            triCount += tris->tris.triCount;
        }
    }
    if (prevTris)
        R_DrawBspTris(state, prevTris, triCount);
}

void __cdecl R_DrawPreTessTris(
    GfxCmdBufPrimState *state,
    const srfTriangles_t *tris,
    uint32_t baseIndex,
    uint32_t triCount)
{
    GfxDrawPrimArgs args; // [esp+0h] [ebp-Ch] BYREF

    R_SetStreamsForBspSurface(state, tris);
    args.vertexCount = tris->vertexCount;
    args.triCount = triCount;
    args.baseIndex = baseIndex;
    R_DrawIndexedPrimitive(state, &args);
    g_frameStatsCur.geoIndexCount += 3 * triCount;
    iassert( g_primStats );
    g_primStats->dynamicIndexCount += 3 * triCount;
}

void __cdecl R_DrawBspDrawSurfsPreTess(const uint32_t *primDrawSurfPos, GfxCmdBufContext context)
{
    uint32_t baseIndex; // [esp+0h] [ebp-2Ch] BYREF
    uint32_t surfIndex; // [esp+4h] [ebp-28h]
    GfxReadCmdBuf cmdBuf; // [esp+8h] [ebp-24h] BYREF
    const srfTriangles_t *tris; // [esp+Ch] [ebp-20h]
    const srfTriangles_t *prevTris; // [esp+10h] [ebp-1Ch]
    const GfxBspPreTessDrawSurf *list; // [esp+14h] [ebp-18h] BYREF
    uint32_t triCount; // [esp+18h] [ebp-14h]
    const GfxSurface *bspSurf; // [esp+1Ch] [ebp-10h]
    uint32_t index; // [esp+20h] [ebp-Ch]
    uint32_t count; // [esp+24h] [ebp-8h] BYREF
    int baseVertex; // [esp+28h] [ebp-4h]

    R_SetupPassPerObjectArgs(context);
    R_SetupPassPerPrimArgs(context);
    cmdBuf.primDrawSurfPos = primDrawSurfPos;
    while (R_ReadBspPreTessDrawSurfs(&cmdBuf, &list, &count, &baseIndex))
    {
        prevTris = 0;
        triCount = 0;
        baseVertex = -1;
        for (index = 0; index < count; ++index)
        {
            surfIndex = list[index].baseSurfIndex;
            if (surfIndex >= rgp.world->surfaceCount)
                MyAssertHandler(
                    ".\\r_draw_bsp.cpp",
                    675,
                    0,
                    "surfIndex doesn't index rgp.world->surfaceCount\n\t%i not in [0, %i)",
                    surfIndex,
                    rgp.world->surfaceCount);
            bspSurf = &rgp.world->dpvs.surfaces[surfIndex];
            tris = &bspSurf->tris;
#ifdef KISAK_MP
            R_TraceSplitBspSurface("depth/pre-tess", surfIndex, baseIndex,
                list[index].totalTriCount, bspSurf, context);
#endif
            if (baseVertex != bspSurf->tris.firstVertex)
            {
                if (triCount)
                {
                    R_DrawPreTessTris(&context.state->prim, prevTris, baseIndex, triCount);
                    baseIndex += 3 * triCount;
                    triCount = 0;
                }
                prevTris = tris;
                baseVertex = tris->firstVertex;
            }
            triCount += list[index].totalTriCount;
        }
        R_DrawPreTessTris(&context.state->prim, prevTris, baseIndex, triCount);
    }
}

void __cdecl R_DrawBspDrawSurfsLitPreTess(const uint32_t *primDrawSurfPos, GfxCmdBufContext context)
{
    uint32_t baseIndex; // [esp+4h] [ebp-28h] BYREF
    uint32_t surfIndex; // [esp+8h] [ebp-24h]
    GfxReadCmdBuf cmdBuf; // [esp+Ch] [ebp-20h] BYREF
    const srfTriangles_t *tris; // [esp+10h] [ebp-1Ch]
    const GfxBspPreTessDrawSurf *list; // [esp+14h] [ebp-18h] BYREF
    uint32_t reflectionProbeIndex; // [esp+18h] [ebp-14h]
    const GfxSurface *bspSurf; // [esp+1Ch] [ebp-10h]
    uint32_t index; // [esp+20h] [ebp-Ch]
    uint32_t lightmapIndex; // [esp+24h] [ebp-8h]
    uint32_t count; // [esp+28h] [ebp-4h] BYREF

#ifdef KISAK_MP
    static uint32_t splitBackendTraceCount[GFX_MAX_CLIENT_VIEWS] = {};
    const dvar_s *splitBackendTrace = Dvar_FindVar("iw3_campaign_splitScreenBackendSurfaceTrace");
    const GfxBackEndData *splitBackendData = backEndData;
    const uint32_t splitBackendView = splitBackendData ? splitBackendData->viewInfoIndex : UINT32_MAX;
    const int splitBackendClient = splitBackendData && splitBackendView < splitBackendData->viewInfoCount
        ? static_cast<int>(splitBackendData->viewInfo[splitBackendView].localClientNum) : -1;
    const bool traceSplitBackend = splitBackendTrace && splitBackendTrace->type == DVAR_TYPE_BOOL
        && splitBackendTrace->current.enabled && splitBackendClient >= 0 && splitBackendClient < GFX_MAX_CLIENT_VIEWS
        && splitBackendTraceCount[splitBackendClient] < 8;
    uint64_t splitBackendHash = 1469598103934665603ull;
    uint32_t splitBackendSurfaceCount = 0;
    uint32_t splitBackendTriangleCount = 0;
#endif

    if (sc_enable->current.enabled)
        R_SetCodeImageTexture(context.source, TEXTURE_SRC_CODE_DYNAMIC_SHADOWS, gfxRenderTargets[R_RENDERTARGET_DYNAMICSHADOWS].image);
    else
        R_SetCodeImageTexture(context.source, TEXTURE_SRC_CODE_DYNAMIC_SHADOWS, rgp.whiteImage);
    cmdBuf.primDrawSurfPos = primDrawSurfPos;
    while (R_ReadBspPreTessDrawSurfs(&cmdBuf, &list, &count, &baseIndex))
    {
        reflectionProbeIndex = 255;
        lightmapIndex = 31;
        for (index = 0; index < count; ++index)
        {
            surfIndex = list[index].baseSurfIndex;
            if (surfIndex >= rgp.world->surfaceCount)
                MyAssertHandler(
                    ".\\r_draw_bsp.cpp",
                    623,
                    0,
                    "surfIndex doesn't index rgp.world->surfaceCount\n\t%i not in [0, %i)",
                    surfIndex,
                    rgp.world->surfaceCount);
            bspSurf = &rgp.world->dpvs.surfaces[surfIndex];
            tris = &bspSurf->tris;
#ifdef KISAK_MP
            R_TraceSplitBspSurface("lit/pre-tess", surfIndex, baseIndex,
                list[index].totalTriCount, bspSurf, context);
            if (traceSplitBackend)
            {
                const uint32_t values[] = { surfIndex, list[index].totalTriCount,
                    baseIndex, static_cast<uint32_t>(tris->firstVertex),
                    static_cast<uint32_t>(tris->vertexCount), static_cast<uint32_t>(tris->baseIndex),
                    static_cast<uint32_t>(bspSurf->reflectionProbeIndex),
                    static_cast<uint32_t>(bspSurf->lightmapIndex) };
                for (uint32_t valueIndex = 0; valueIndex < ARRAY_COUNT(values); ++valueIndex)
                {
                    for (uint32_t byteIndex = 0; byteIndex < sizeof(uint32_t); ++byteIndex)
                    {
                        splitBackendHash ^= static_cast<uint8_t>(values[valueIndex] >> (byteIndex * 8));
                        splitBackendHash *= 1099511628211ull;
                    }
                }
                ++splitBackendSurfaceCount;
                splitBackendTriangleCount += list[index].totalTriCount;
            }
#endif
            if (reflectionProbeIndex != bspSurf->reflectionProbeIndex || lightmapIndex != bspSurf->lightmapIndex)
            {
                reflectionProbeIndex = bspSurf->reflectionProbeIndex;
                lightmapIndex = bspSurf->lightmapIndex;
                R_SetReflectionProbe(context, reflectionProbeIndex);
                R_SetLightmap(context, lightmapIndex);
                R_SetupPassPerObjectArgs(context);
                R_SetupPassPerPrimArgs(context);
            }
            R_DrawPreTessTris(&context.state->prim, tris, baseIndex, list[index].totalTriCount);
            baseIndex += 3 * list[index].totalTriCount;
        }
    }

#ifdef KISAK_MP
    if (traceSplitBackend && splitBackendSurfaceCount)
    {
        D3DVIEWPORT9 viewport{};
        RECT scissor{};
        DWORD scissorEnabled = 0;
        DWORD depthEnabled = 0;
        DWORD depthWrite = 0;
        DWORD depthFunction = 0;
        IDirect3DSurface9 *colorTarget = nullptr;
        IDirect3DSurface9 *depthTarget = nullptr;
        IDirect3DDevice9 *device = context.state->prim.device;
        const HRESULT viewportHr = device->GetViewport(&viewport);
        const HRESULT scissorHr = device->GetScissorRect(&scissor);
        device->GetRenderState(D3DRS_SCISSORTESTENABLE, &scissorEnabled);
        device->GetRenderState(D3DRS_ZENABLE, &depthEnabled);
        device->GetRenderState(D3DRS_ZWRITEENABLE, &depthWrite);
        device->GetRenderState(D3DRS_ZFUNC, &depthFunction);
        device->GetRenderTarget(0, &colorTarget);
        device->GetDepthStencilSurface(&depthTarget);
        Com_Printf(CON_CHANNEL_GFX,
            "Split BSP backend lit view=%u client=%d frame=%u surfaces=%u tris=%u hash=%016llX target=%p depth=%p viewportHr=0x%08X viewport=[%u,%u %ux%u] scissorHr=0x%08X scissor=[%ld,%ld-%ld,%ld] scissorOn=%u z=%u/%u/%u.\n",
            splitBackendView, splitBackendClient, splitBackendData->frameCount,
            splitBackendSurfaceCount, splitBackendTriangleCount,
            static_cast<unsigned long long>(splitBackendHash), colorTarget, depthTarget,
            static_cast<unsigned int>(viewportHr), viewport.X, viewport.Y, viewport.Width, viewport.Height,
            static_cast<unsigned int>(scissorHr), scissor.left, scissor.top, scissor.right, scissor.bottom,
            scissorEnabled, depthEnabled, depthWrite, depthFunction);
        if (colorTarget)
            colorTarget->Release();
        if (depthTarget)
            depthTarget->Release();
        ++splitBackendTraceCount[splitBackendClient];
    }
#endif
}
