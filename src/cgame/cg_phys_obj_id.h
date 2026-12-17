// SPDX-License-Identifier: GPL-3.0
//
// cpose_phys_obj_id.h - inline helpers for the cpose_t::physObjId field on
// MP, where the field is a 32-bit generation-checked token backed by
// g_cposeBodySidecar instead of a raw pointer. SP keeps the field as
// uintptr_t and reads/writes it natively, so these helpers are only used
// on the MP build. The helpers preserve the legacy sentinel contract:
// 0x00000000 == no body, 0xFFFFFFFF == dead (creation failed).
#pragma once

// C++-only header: the helpers below use C++ casts, nullptr, and
// phys_obj_id:: sidecar types. Every includer is a C++ translation
// unit, so the __cplusplus guard keeps C-language tooling (C-mode
// compiler passes, CppCheck-based analyzers) from parsing C++
// constructs as C and reporting bogus syntax errors.
#ifdef __cplusplus

#include <cstdint>

#include <bgame/bg_local.h>
#include <cgame_mp/cg_local_mp.h>
#include <universal/phys_obj_id.h>

#ifndef KISAK_SP
[[nodiscard]] inline phys_obj_id::OwnerIndex CG_CPosePhysObjId_OwnerIndex(
    int32_t localClientNum,
    const centity_s *cent)
{
    iassert(cent);
    iassert(localClientNum >= 0 && localClientNum < MAX_LOCAL_CLIENTS);
    iassert(cent->nextState.number >= 0 && cent->nextState.number < MAX_GENTITIES);
    const uint32_t ownerIndex = static_cast<uint32_t>(localClientNum) * MAX_GENTITIES
        + static_cast<uint32_t>(cent->nextState.number);
    iassert(ownerIndex < kCposeBodySidecarCapacity);
    return static_cast<phys_obj_id::OwnerIndex>(ownerIndex);
}

[[nodiscard]] inline dxBody *CG_CPosePhysObjId_GetBody(
    int32_t localClientNum,
    const centity_s *cent)
{
    if (cent == nullptr || localClientNum < 0 || localClientNum >= MAX_LOCAL_CLIENTS)
        return nullptr;
#if defined(_WIN64)
    return phys_obj_id::ReadResolve<dxBody>(
        g_cposeBodySidecar,
        cent->pose.physObjId);
#else
    if (cent->pose.physObjId == 0 || cent->pose.physObjId == -1)
        return nullptr;
    return reinterpret_cast<dxBody *>(static_cast<uintptr_t>(cent->pose.physObjId));
#endif
}

[[nodiscard]] inline bool CG_CPosePhysObjId_Assign(
    int32_t localClientNum,
    centity_s *cent,
    dxBody *body)
{
    if (cent == nullptr || body == nullptr || localClientNum < 0 || localClientNum >= MAX_LOCAL_CLIENTS)
        return false;
    if (cent->pose.physObjId != phys_obj_id::INVALID_BODY_TOKEN)
        return false;
#if defined(_WIN64)
    const phys_obj_id::OwnerIndex owner = CG_CPosePhysObjId_OwnerIndex(localClientNum, cent);
    // The frozen MP field is int32_t; the sidecar token is the
    // corresponding unsigned type, so alias through it explicitly
    // (signed/unsigned pairs may alias).
    const phys_obj_id::TokenResult bind = phys_obj_id::WriteBind(
        g_cposeBodySidecar,
        reinterpret_cast<phys_obj_id::BodyToken *>(&cent->pose.physObjId),
        owner,
        body);
    return bind.status == phys_obj_id::Status::Success;
#else
    cent->pose.physObjId = static_cast<int32_t>(reinterpret_cast<uintptr_t>(body));
    return true;
#endif
}

[[nodiscard]] inline dxBody *CG_CPosePhysObjId_TakeBody(
    int32_t localClientNum,
    centity_s *cent)
{
    if (cent == nullptr)
        return nullptr;
#if defined(_WIN64)
    dxBody *body = nullptr;
    const phys_obj_id::BodyResult r =
        g_cposeBodySidecar.Release(cent->pose.physObjId);
    if (r)
        body = static_cast<dxBody *>(r.body);
#else
    (void)localClientNum;
    dxBody *body = cent->pose.physObjId == 0 || cent->pose.physObjId == -1
        ? nullptr
        : reinterpret_cast<dxBody *>(static_cast<uintptr_t>(cent->pose.physObjId));
#endif
    cent->pose.physObjId = phys_obj_id::INVALID_BODY_TOKEN;
    return body;
}

[[nodiscard]] inline bool CG_CPosePhysObjId_IsDead(const centity_s *cent)
{
    return cent != nullptr && phys_obj_id::IsDead(cent->pose.physObjId);
}
#endif

#endif // __cplusplus
