#include <universal/q_shared.h>
#include "DynEntity_client.h"
#include <win32/win_local.h>
#include <gfx_d3d/r_dpvs.h>
#include <universal/profile.h>
#include <universal/phys_obj_id.h>

const dvar_t *dynEntPieces_velocity;
const dvar_t *dynEntPieces_angularVelocity;
const dvar_t *dynEntPieces_impactForce;

int32_t numPieces;
BreakablePiece g_breakablePieces[100];

namespace
{
dxBody *DynEntPieces_GetBodyLocked(int32_t index)
{
    const BreakablePiece &piece = g_breakablePieces[index];
    if (piece.physObjId == 0)
        return nullptr;
#if defined(_WIN64)
    return phys_obj_id::ReadResolve<dxBody>(
        g_breakablePieceBodySidecar,
        static_cast<phys_obj_id::BodyToken>(piece.physObjId));
#else
    return reinterpret_cast<dxBody *>(static_cast<uintptr_t>(piece.physObjId));
#endif
}

dxBody *DynEntPieces_ReleaseSlotLocked(int32_t index)
{
    BreakablePiece &piece = g_breakablePieces[index];
#if defined(_WIN64)
    const phys_obj_id::BodyResult released = g_breakablePieceBodySidecar.ReleaseByOwner(
        static_cast<phys_obj_id::OwnerIndex>(index));
    dxBody *body = released ? static_cast<dxBody *>(released.body) : nullptr;
#else
    dxBody *body = piece.physObjId != 0
        ? reinterpret_cast<dxBody *>(static_cast<uintptr_t>(piece.physObjId))
        : nullptr;
#endif
    piece.physObjId = 0;
    piece.active = false;
    piece.model = nullptr;
    piece.lightingHandle = 0;
    return body;
}
} // namespace

void __cdecl DynEntPieces_Shutdown()
{
    dxBody *retiredBodies[100];
    int32_t retiredCount = 0;

    Sys_EnterCriticalSection(CRITSECT_PHYSICS);
    for (int32_t index = 0; index < 100; ++index)
    {
        if (dxBody *const body = DynEntPieces_ReleaseSlotLocked(index))
            retiredBodies[retiredCount++] = body;
    }
    Sys_LeaveCriticalSection(CRITSECT_PHYSICS);

    for (int32_t index = 0; index < retiredCount; ++index)
        Phys_ObjDestroy(PHYS_WORLD_FX, retiredBodies[index]);
}

void __cdecl DynEntPieces_RegisterDvars()
{
    DvarLimits min; // [esp+Ch] [ebp-10h]
    DvarLimits mina; // [esp+Ch] [ebp-10h]
    DvarLimits minb; // [esp+Ch] [ebp-10h]

    min.value.max = 1000.0;
    min.value.min = -1000.0;
    dynEntPieces_velocity = Dvar_RegisterVec3(
        "dynEntPieces_velocity",
        0.0,
        0.0,
        0.0,
        min,
        DVAR_CHEAT,
        "Initial breakable pieces velocity");
    mina.value.max = 180.0;
    mina.value.min = -180.0;
    dynEntPieces_angularVelocity = Dvar_RegisterVec3(
        "dynEntPieces_angularVelocity",
        0.0,
        0.0,
        0.0,
        mina,
        DVAR_CHEAT,
        "Initial breakable pieces angular velocity");
    minb.value.max = 1000000.0;
    minb.value.min = 0.0;
    dynEntPieces_impactForce = Dvar_RegisterFloat(
        "dynEntPieces_impactForce",
        1000.0,
        minb,
        DVAR_CHEAT,
        "Force applied when breakable is destroyed");
}

void __cdecl DynEntPieces_AddDrawSurfs()
{
    GfxScaledPlacement placement; // [esp+30h] [ebp-24h] BYREF
    int32_t i; // [esp+50h] [ebp-4h]

    PROF_SCOPED("DynEntCl_AddBreakableDrawSurfs");
    for (i = 0; i < numPieces; ++i)
    {
        if (g_breakablePieces[i].active)
        {
            Sys_EnterCriticalSection(CRITSECT_PHYSICS);
            dxBody *const body = DynEntPieces_GetBodyLocked(i);
            if (body)
            {
                Phys_ObjGetInterpolatedState(
                    PHYS_WORLD_FX,
                    body,
                    placement.base.origin,
                    placement.base.quat);
                placement.scale = 1.0;
            }
            Sys_LeaveCriticalSection(CRITSECT_PHYSICS);
            if (body)
                R_FilterXModelIntoScene(g_breakablePieces[i].model, &placement, 0, &g_breakablePieces[i].lightingHandle);
        }
    }
}

void __cdecl DynEntPieces_SpawnPieces(
    int32_t localClientNum,
    const XModelPieces *pieces,
    const float *origin,
    const float (*axis)[3],
    const float *hitPos,
    const float *hitDir)
{
    int32_t pieceIndex; // [esp+0h] [ebp-4h]

    if (!pieces)
        MyAssertHandler(".\\DynEntity\\DynEntity_pieces.cpp", 184, 0, "%s", "pieces");
    for (pieceIndex = 0; pieceIndex < pieces->numpieces; ++pieceIndex)
        DynEntPieces_SpawnPhysicsModel(
            localClientNum,
            pieces->pieces[pieceIndex].model,
            pieces->pieces[pieceIndex].offset,
            origin,
            axis,
            hitPos,
            hitDir);
}

bool __cdecl DynEntPieces_SpawnPhysicsModel(
    int32_t localClientNum,
    const XModel *model,
    const float *offset,
    const float *origin,
    const float (*axis)[3],
    const float *hitPos,
    const float *hitDir)
{
    bool result; // al
    float forceDir[3]; // [esp+10h] [ebp-5Ch] BYREF
    float velocity[3]; // [esp+1Ch] [ebp-50h] BYREF
    float angularVelocity[3]; // [esp+28h] [ebp-44h] BYREF
    dxBody *physObjId; // [esp+34h] [ebp-38h]
    float mins[3]; // [esp+38h] [ebp-34h] BYREF
    float quat[4]; // [esp+44h] [ebp-28h] BYREF
    float maxs[3]; // [esp+54h] [ebp-18h] BYREF
    float worldOffset[3]; // [esp+60h] [ebp-Ch] BYREF

    if (!model)
        MyAssertHandler(".\\DynEntity\\DynEntity_pieces.cpp", 131, 0, "%s", "model");
    XModelGetBounds(model, mins, maxs);
    if (maxs[0] == mins[0] || maxs[1] == mins[1] || maxs[2] == mins[2])
    {
        Com_PrintWarning(CON_CHANNEL_ERROR, "Failed to spawn pieces model '%s'.  No bounds.\n", model->name);
        return 0;
    }
    else
    {
        MatrixTransformVector(offset, *(const mat3x3*)axis, worldOffset);
        Vec3Add(worldOffset, origin, worldOffset);
        AxisToQuat(axis, quat);
        velocity[0] = dynEntPieces_velocity->current.value;
        velocity[1] = dynEntPieces_velocity->current.vector[1];
        velocity[2] = dynEntPieces_velocity->current.vector[2];
        angularVelocity[0] = dynEntPieces_angularVelocity->current.value;
        angularVelocity[1] = dynEntPieces_angularVelocity->current.vector[1];
        angularVelocity[2] = dynEntPieces_angularVelocity->current.vector[2];
        velocity[2] = velocity[2] + model->physPreset->piecesUpwardVelocity;
        Sys_EnterCriticalSection(CRITSECT_PHYSICS);
        physObjId = DynEntPieces_SpawnPhysObj(
            model->name,
            mins,
            maxs,
            worldOffset,
            quat,
            velocity,
            angularVelocity,
            model->physPreset);
        Sys_LeaveCriticalSection(CRITSECT_PHYSICS);
        if (physObjId)
        {
            int32_t slotIndex = -1;
            bool bound = false;
            Sys_EnterCriticalSection(CRITSECT_PHYSICS);
            if (numPieces < 100)
            {
                slotIndex = numPieces;
                BreakablePiece &piece = g_breakablePieces[slotIndex];
#if defined(_WIN64)
                const auto bind = g_breakablePieceBodySidecar.Bind(
                    static_cast<phys_obj_id::OwnerIndex>(slotIndex), physObjId);
                if (bind)
                {
                    *reinterpret_cast<phys_obj_id::BodyToken *>(&piece.physObjId) = bind.token;
                    bound = true;
                }
#else
                piece.physObjId = static_cast<int32_t>(reinterpret_cast<uintptr_t>(physObjId));
                bound = true;
#endif
                if (bound)
                {
                    piece.model = model;
                    piece.lightingHandle = 0;
                    piece.active = true;
                    ++numPieces;
                }
            }
            Sys_LeaveCriticalSection(CRITSECT_PHYSICS);
            if (!bound)
            {
                Phys_ObjDestroy(PHYS_WORLD_FX, physObjId);
                return 0;
            }
            DynEntPieces_CalcForceDir(hitDir, model->physPreset->piecesSpreadFraction, forceDir);
            Phys_ObjBulletImpact(
                PHYS_WORLD_DYNENT,
                physObjId,
                hitPos,
                forceDir,
                dynEntPieces_impactForce->current.value,
                model->physPreset->bulletForceScale);
            result = 1;
        }
        else
        {
            return 0;
        }
    }
    return result;
}

dxBody *__cdecl DynEntPieces_SpawnPhysObj(
    const char *modelName,
    const float *mins,
    const float *maxs,
    float *position,
    float *quat,
    float *velocity,
    float *angularVelocity,
    const PhysPreset *physPreset)
{
    dxBody *physObjId; // [esp+0h] [ebp-4h]

    if (numPieces < 100 && physPreset)
    {
        physObjId = Phys_ObjCreate(PHYS_WORLD_FX, position, quat, velocity, physPreset);
        if (physObjId)
        {
            Phys_ObjAddGeomBox(PHYS_WORLD_FX, physObjId, mins, maxs);
            Phys_ObjSetAngularVelocity(physObjId, angularVelocity);
            return physObjId;
        }
        else
        {
            Com_PrintWarning(CON_CHANNEL_ERROR, "Failed to create physics object for '%s'.\n", modelName);
            return 0;
        }
    }
    else
    {
        Com_PrintWarning(CON_CHANNEL_ERROR, "Failed to spawn pieces model '%s'.  It is missing physics preset.\n", modelName);
        return 0;
    }
}

void __cdecl DynEntPieces_CalcForceDir(const float *hitDir, float spreadFraction, float *forceDir)
{
    int32_t v3; // [esp+8h] [ebp-18h]
    int32_t v4; // [esp+Ch] [ebp-14h]
    int32_t v5; // [esp+10h] [ebp-10h]
    float outDir[3]; // [esp+14h] [ebp-Ch] BYREF

    v5 = rand();
    outDir[0] = (double)v5 / 32767.0 + (double)v5 / 32767.0 - 1.0;
    v4 = rand();
    outDir[1] = (double)v4 / 32767.0 + (double)v4 / 32767.0 - 1.0;
    v3 = rand();
    outDir[2] = (double)v3 / 32767.0 + (double)v3 / 32767.0 - 1.0;
    Vec3Lerp(hitDir, outDir, spreadFraction, forceDir);
}

