#include <universal/q_shared.h>
#include "qcommon.h"
#include "mem_track.h"
#include <universal/com_memory.h>
#include <database/database.h>
#include <win32/win_local.h>
#include "com_bsp.h"
#include <gfx_d3d/rb_backend.h>
#if defined(KISAK_MP) && defined(KISAK_UNIFIED_T5_PROVIDER)
#include <gfx_d3d/t5_gameplay_session.h>
#include <gfx_d3d/t5_gameplay_world.h>
#endif
#if defined(KISAK_MP) || defined(KISAK_SP)
#include <database/db_t4_oat_adapter.h>
#include <database/db_t4_collision.h>
#include <database/db_iw4_collision.h>
#endif
#ifdef KISAK_MP
#include <game_mp/iw3_campaign_coop.h>
#endif

//Line 53199 : 0006 : 006e75b8       struct clipMap_t cm        82e975b8     cm_load.obj
clipMap_t cm;
cbrush_t g_box_brush[THREAD_CONTEXT_TRACE_COUNT];
cmodel_t g_box_model[THREAD_CONTEXT_TRACE_COUNT];

void __cdecl TRACK_cm_load()
{
    //track_static_alloc_internal(&cm, 284, "cm", 25);
    //track_static_alloc_internal(g_box_brush, 320, "g_box_brush", 25);
    //track_static_alloc_internal(g_box_model, 288, "g_box_model", 25);
}

static void CM_InitAllThreadData()
{
    uint32_t workerIndex; // [esp+0h] [ebp-4h]

    CM_InitThreadData(THREAD_CONTEXT_MAIN);
    CM_InitThreadData(THREAD_CONTEXT_BACKEND);

    // r_smp_worker threads
    for (workerIndex = 0; workerIndex < 2; ++workerIndex)
        CM_InitThreadData(workerIndex + 2);

#ifdef KISAK_SP
    CM_InitThreadData(THREAD_CONTEXT_SERVER);
#endif
}

void __cdecl CM_LoadMap(const char *name, int *checksum)
{
    if (!name || !*name)
        Com_Error(ERR_DROP, "CM_LoadMap: NULL name");
#if defined(KISAK_MP) || defined(KISAK_SP)
    const bool t4WorldSession = DB_IsT4WorldSession(name);
    const bool iw4WorldSession = DB_IsIW4WorldSession(name);
    const bool reusingT4Collision = t4WorldSession && DB_T4OatNativeCollisionThreadDataInitialized();
    const bool reusingIW4Collision = iw4WorldSession && DB_IW4OatNativeCollisionThreadDataInitialized();
#endif
#if defined(KISAK_MP) && defined(KISAK_UNIFIED_T5_PROVIDER)
    const auto t5World=T5GameplaySession::Snapshot();
    const bool reusingT5Collision=t5World && t5World->GameplayClipMap() &&
        cm.isInUse && cm.nodes==t5World->GameplayClipMap()->nodes;
#endif
    CM_LoadMapData(name);
#if defined(KISAK_MP) || defined(KISAK_SP)
    // The server and its local client share this map-scoped clipMap and trace
    // thread scratch. Reinitializing it from the client map callback would
    // allocate duplicate partition stamps and invalidate live trace contexts.
    if (!reusingT4Collision && !reusingIW4Collision
#if defined(KISAK_MP) && defined(KISAK_UNIFIED_T5_PROVIDER)
        && !reusingT5Collision
#endif
        )
#endif
    CM_InitAllThreadData();
#if defined(KISAK_MP) || defined(KISAK_SP)
    if (t4WorldSession)
        DB_T4OatMarkNativeCollisionThreadDataInitialized();
    if (iw4WorldSession)
        DB_IW4OatMarkNativeCollisionThreadDataInitialized();
#endif
    cm.isInUse = 1;
    *checksum = cm.checksum;
}

extern TraceThreadInfo g_traceThreadInfo[THREAD_CONTEXT_COUNT];
void __cdecl CM_InitThreadData(uint32_t threadContext)
{
    TraceThreadInfo *traceThreadInfo; // [esp+8h] [ebp-4h]

    bcassert(threadContext, THREAD_CONTEXT_TRACE_COUNT);

    traceThreadInfo = &g_traceThreadInfo[threadContext];
    traceThreadInfo->checkcount.global = 0;
    traceThreadInfo->checkcount.partitions = (int *)Hunk_Alloc(4 * cm.partitionCount, "CM_InitThreadData", 28);
    traceThreadInfo->box_brush = &g_box_brush[threadContext];
    memcpy(traceThreadInfo->box_brush, cm.box_brush, sizeof(cbrush_t));
    traceThreadInfo->box_model = &g_box_model[threadContext];
    memcpy(traceThreadInfo->box_model, &cm.box_model, sizeof(cmodel_t));
}

void __cdecl CM_LoadMapData(const char *name)
{
#if defined(KISAK_MP) || defined(KISAK_SP)
    if (DB_IsIW2WorldSession(name))
    {
        CM_LoadMapData_LoadObj(name);
        return;
    }
#endif
    if (IsFastFileLoad())
        CM_LoadMapData_FastFile(name);
    else
        CM_LoadMapData_LoadObj(name);
}

void __cdecl CM_LoadMapData_FastFile(const char *name)
{
#if defined(KISAK_MP) && defined(KISAK_UNIFIED_T5_PROVIDER)
    if(const auto world=T5GameplaySession::Snapshot())
    {
        if(I_stricmp(name,world->Config().worldName.c_str()))
            Com_Error(ERR_DROP,"T5 clipmap identity mismatch: %s",name);
        const auto *view=world->GameplayClipMap();
        if(!view) Com_Error(ERR_DROP,"T5 spatial metadata is unavailable");
        cm=*view;
        return;
    }
#endif
#if defined(KISAK_MP) || defined(KISAK_SP)
    if (DB_IsT4WorldSession(name))
    {
        std::string error;
        if (!DB_T4OatInstallNativeCollision(error))
            Com_Error(ERR_DROP, "CM_LoadMapData: T4 map collision setup failed: %s", error.c_str());
        return;
    }
    if (DB_IsIW4WorldSession(name))
    {
        std::string error;
        if (!DB_IW4OatInstallNativeCollision(error))
            Com_Error(ERR_DROP, "CM_LoadMapData: IW4 map collision setup failed: %s", error.c_str());
        return;
    }
#endif
#ifdef KISAK_MP
    if (DB_FindXAssetHeader(ASSET_TYPE_CLIPMAP_PVS, name).clipMap != &cm)
        MyAssertHandler(".\\qcommon\\cm_load.cpp", 133, 0, "%s", "clipMap == &cm");
#elif KISAK_SP
    if (DB_FindXAssetHeader(ASSET_TYPE_CLIPMAP, name).clipMap != &cm)
        MyAssertHandler("c:\\trees\\cod3\\cod3src\\src\\qcommon\\cm_load.cpp", 133, 0, "%s", "clipMap == &cm");
#endif
    // IW2 collision is a runtime-only extension after the native IW3
    // clipMap_t prefix. CoD4 fastfiles only deserialize that prefix, so the
    // extension can otherwise retain stale/uninitialized values and make
    // trace/physics code interpret IW3 partitions as IW2 triangle records.
    cm.iw2EdgeCount = 0;
    cm.iw2Edges = nullptr;
    cm.iw2TriangleCount = 0;
    cm.iw2Triangles = nullptr;
    cm.iw2PhysicsVerts = nullptr;
    cm.iw2PhysicsIndices = nullptr;
    cm.iw2Collision = 0;
}

void __cdecl CM_Shutdown()
{
    const char *savedName; // [esp+0h] [ebp-4h]

    savedName = cm.name;
    Com_Memset((uint32_t *)&cm, 0, sizeof(clipMap_t));
    cm.name = savedName;
#if defined(KISAK_MP) || defined(KISAK_SP)
    DB_T4OatNotifyNativeClipMapShutdown();
    DB_IW4OatNotifyNativeClipMapShutdown();
#endif
    iassert( !cm.isInUse );
}

void __cdecl CM_Unload()
{
    iassert( IsFastFileLoad() );
    if (cm.isInUse)
        Sys_Error("Cannot unload collision while it is in use");
}

int __cdecl CM_LeafCluster(uint32_t leafnum)
{
    bcassert(leafnum, cm.numLeafs);
    return cm.leafs[leafnum].cluster;
}

void __cdecl CM_ModelBounds(uint32_t model, float *mins, float *maxs)
{
    cmodel_t *cmodel; // eax

    cmodel = CM_ClipHandleToModel(model);

    mins[0] = cmodel->mins[0];
    mins[1] = cmodel->mins[1];
    mins[2] = cmodel->mins[2];

    maxs[0] = cmodel->maxs[0];
    maxs[1] = cmodel->maxs[1];
    maxs[2] = cmodel->maxs[2];
}

