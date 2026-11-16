#pragma once

#include "script_instance_mp.h"
#include <script/scr_stringlist.h>
#include <script/scr_variable.h>
#include <script/scr_vm.h>

struct gentity_s;
void __cdecl Scr_AddEntity(gentity_s *ent);

// This MP runtime has one server-side script VM. The actor sources retain the
// explicit script-instance parameter used by the SP/BO1 implementation; route
// that parameter to the real MP VM and fail loudly if a client VM is requested.
inline void ActorRuntime_RequireServerScript(int instance)
{
    if (instance != SCRIPTINSTANCE_SERVER)
        Scr_Error("actor runtime requested a non-server script instance");
}

inline int Scr_IsThreadAlive(uint32_t thread, int instance)
{
    ActorRuntime_RequireServerScript(instance);
    return ::Scr_IsThreadAlive(thread);
}

inline uint32_t Scr_GetNumParam(int instance)
{
    ActorRuntime_RequireServerScript(instance);
    return ::Scr_GetNumParam();
}

inline void Scr_AddInt(int value, int instance)
{
    ActorRuntime_RequireServerScript(instance);
    ::Scr_AddInt(value);
}

inline scr_anim_s Scr_GetAnim(uint32_t index, XAnimTree_s *tree, int instance)
{
    ActorRuntime_RequireServerScript(instance);
    return ::Scr_GetAnim(index, tree);
}

inline uint32_t Scr_GetFunc(uint32_t index, int instance)
{
    ActorRuntime_RequireServerScript(instance);
    return ::Scr_GetFunc(index);
}

inline uint32_t Scr_GetPointerType(uint32_t index, int instance)
{
    ActorRuntime_RequireServerScript(instance);
    return ::Scr_GetPointerType(index);
}

inline uint32_t Scr_GetConstLowercaseString(uint32_t index, int instance)
{
    ActorRuntime_RequireServerScript(instance);
    return ::Scr_GetConstLowercaseString(index);
}

inline void Scr_ObjectError(const char *error, int instance)
{
    ActorRuntime_RequireServerScript(instance);
    ::Scr_ObjectError(error);
}

inline BOOL Scr_IsSystemActive(unsigned int system, int instance)
{
    ActorRuntime_RequireServerScript(instance);
    return ::Scr_IsSystemActive();
}

inline void Scr_FreeThread(uint16_t handle, int instance)
{
    ActorRuntime_RequireServerScript(instance);
    ::Scr_FreeThread(handle);
}

inline void Scr_AddVector(const float *value, int instance)
{
    ActorRuntime_RequireServerScript(instance);
    ::Scr_AddVector(value);
}

inline void Scr_AddEntity(gentity_s *ent, int instance)
{
    ActorRuntime_RequireServerScript(instance);
    ::Scr_AddEntity(ent);
}

inline void Scr_AddUndefined(int instance)
{
    ActorRuntime_RequireServerScript(instance);
    ::Scr_AddUndefined();
}

inline void Scr_DecTime(int instance)
{
    ActorRuntime_RequireServerScript(instance);
    ::Scr_DecTime();
}

inline void Scr_IncTime(int instance)
{
    ActorRuntime_RequireServerScript(instance);
    ::Scr_IncTime();
}

inline void Scr_RunCurrentThreads(int instance)
{
    ActorRuntime_RequireServerScript(instance);
    ::Scr_RunCurrentThreads();
}

inline void Scr_SetString(uint16_t *to, uint32_t from, int instance)
{
    ActorRuntime_RequireServerScript(instance);
    ::Scr_SetString(to, from);
}

inline void Scr_Error(const char *error, int instance)
{
    ActorRuntime_RequireServerScript(instance);
    ::Scr_Error(error);
}

inline const char *Scr_GetString(uint32_t index, int instance)
{
    ActorRuntime_RequireServerScript(instance);
    return ::Scr_GetString(index);
}

inline void Scr_AddString(const char *value, int instance)
{
    ActorRuntime_RequireServerScript(instance);
    ::Scr_AddString(value);
}

inline uint32_t Scr_GetConstString(uint32_t index, int instance)
{
    ActorRuntime_RequireServerScript(instance);
    return ::Scr_GetConstString(index);
}

inline float Scr_GetFloat(uint32_t index, int instance)
{
    ActorRuntime_RequireServerScript(instance);
    return ::Scr_GetFloat(index);
}

inline int Scr_GetInt(uint32_t index, int instance)
{
    ActorRuntime_RequireServerScript(instance);
    return ::Scr_GetInt(index);
}

inline int Scr_GetType(uint32_t index, int instance)
{
    ActorRuntime_RequireServerScript(instance);
    return ::Scr_GetType(index);
}

inline void Scr_GetVector(uint32_t index, float *value, int instance)
{
    ActorRuntime_RequireServerScript(instance);
    ::Scr_GetVector(index, value);
}

inline void Scr_AddConstString(uint32_t value, int instance)
{
    ActorRuntime_RequireServerScript(instance);
    ::Scr_AddConstString(value);
}

inline void Scr_AddBool(uint32_t value, int instance)
{
    ActorRuntime_RequireServerScript(instance);
    ::Scr_AddBool(value);
}

inline void Scr_AddFloat(float value, int instance)
{
    ActorRuntime_RequireServerScript(instance);
    ::Scr_AddFloat(value);
}

inline void Scr_ParamError(uint32_t index, const char *error, int instance)
{
    ActorRuntime_RequireServerScript(instance);
    ::Scr_ParamError(index, error);
}

inline void Scr_AddClassField(uint32_t classnum, char *name, uint32_t offset, int instance)
{
    ActorRuntime_RequireServerScript(instance);
    ::Scr_AddClassField(classnum, name, offset);
}

inline const char *SL_ConvertToString(uint32_t stringValue, int instance)
{
    ActorRuntime_RequireServerScript(instance);
    return ::SL_ConvertToString(stringValue);
}
