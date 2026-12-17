#pragma once


#include <universal/com_memory.h>
#include "scr_variable.h"

static const char *var_typename[] =
{
    "undefined",
    "object",
    "string",
    "localized string",
    "vector",
    "float",
    "int",
    "codepos",
    "precodepos",
    "function",
    "stack",
    "animation",
    "developer codepos",
    "include codepos",
    "thread",
    "thread",
    "thread",
    "thread",
    "struct",
    "removed entity",
    "entity",
    "array",
    "removed thread",
};

struct scrVarPub_t // sizeof=0x2007C
{
    char* fieldBuffer;
    uint16_t canonicalStrCount;
    bool developer;
    bool developer_script;
    bool evaluate;
    const char* error_message;
    int error_index;
    uint32_t time;
    uint32_t timeArrayId;
    uint32_t pauseArrayId;
    uint32_t levelId;
    uint32_t gameId;
    uint32_t animId;
    uint32_t freeEntList;
    uint32_t tempVariable;
    bool bInited;
    uint16_t savecount;
    uint32_t checksum;
    uint32_t entId;
    uint32_t entFieldName;
    HunkUser* programHunkUser;
    const char* programBuffer;
    const char* endScriptBuffer;
    uint16_t saveIdMap[32768];
    uint16_t saveIdMapRev[32768];
    bool bScriptProfile;
    float scriptProfileMinTime;
    bool bScriptProfileBuiltin;
    float scriptProfileBuiltinMinTime;
    uint32_t numScriptThreads;
    uint32_t numScriptValues;
    uint32_t numScriptObjects;
    const char* varUsagePos;
    int ext_threadcount;
    int totalObjectRefCount;
    volatile uint32_t totalVectorRefCount;
};
static_assert(sizeof(scrVarPub_t) == (sizeof(void *) == 8 ? 0x200A0 : 0x2007C));

struct PrecacheEntry // sizeof=0x8
{                                       // ...
    uint16_t filename;
    bool include;
    // padding byte
    uint32_t sourcePos;
};
static_assert(sizeof(PrecacheEntry) == 0x8);

extern scrVarPub_t scrVarPub;
extern scrVarDebugPub_t scrVarDebugPubBuf;

bool Scr_IsInOpcodeMemory(char const* pos);
void Scr_ClearBuiltinMethodCallbackRefs();
void Scr_AddBuiltinMethodCallbackCandidate(const char *referenceCodePos, uint16_t builtinIndex);
bool Scr_TakeBuiltinMethodCallbackCandidate(const char *referenceCodePos, uint16_t *builtinIndex);
void Scr_RegisterBuiltinMethodCallback(const char *callbackCodePos, uint16_t builtinIndex);
bool Scr_GetBuiltinMethodCallback(const char *callbackCodePos, uint16_t *builtinIndex);
void Scr_AddBuiltinFunctionCallbackCandidate(const char *referenceCodePos, uint16_t builtinIndex);
bool Scr_TakeBuiltinFunctionCallbackCandidate(const char *referenceCodePos, uint16_t *builtinIndex);
void Scr_RegisterBuiltinFunctionCallback(const char *callbackCodePos, uint16_t builtinIndex);
bool Scr_GetBuiltinFunctionCallback(const char *callbackCodePos, uint16_t *builtinIndex);
void Scr_RegisterScriptFunctionPointerCall(const char *callCodePos, uint32_t paramCount);
bool Scr_GetScriptFunctionPointerCallParamCount(const char *callCodePos, uint32_t *paramCount);
// Save code positions as byte offsets in the currently loaded script program.
// -1 represents a null position. Match the saved program identity before decoding.
// On failure the output is unchanged.
bool Scr_TryEncodeCodePos(const char *pos, int32_t &offset);
bool Scr_TryDecodeCodePos(int32_t offset, const char *&pos);
bool Scr_IsIdentifier(char const* token);

int Scr_GetFunctionHandle(char const*, char const*);
uint32_t SL_TransferToCanonicalString(uint32_t);
uint32_t SL_GetCanonicalString(char const*);
void Scr_BeginLoadScriptsRemote(void);
void Scr_BeginLoadAnimTrees(int);
int Scr_ScanFile(unsigned char*, int);
uint32_t Scr_LoadScriptInternal(char const*, struct PrecacheEntry*, int);
uint32_t Scr_LoadScript(char const*);
void Scr_PostCompileScripts(void);
void Scr_EndLoadScripts(void);
void Scr_PrecacheAnimTrees(void* (__cdecl*)(int), int);
void Scr_EndLoadAnimTrees(void);
void Scr_FreeScripts(unsigned char);
void Scr_BeginLoadScripts(void);
void Scr_BeginCompileDiagnostics(bool enabled, const char *provider);
bool Scr_CompileDiagnosticsActive(void);
void Scr_RecordCompileDiagnostic(const char *kind, const char *symbol, uint32_t sourcePos);
void Scr_AddPendingCompileDiagnostic(const char *kind, const char *symbol, uint32_t sourcePos,
	const char *referenceCodePos, const char *resolverHint = nullptr);
bool Scr_FinishPendingCompileDiagnostic(const char *referenceCodePos, bool unresolved, const char *reason);
void Scr_PrintCompileDiagnostics(void);
void Scr_EndCompileDiagnostics(void);


//int marker_scr_main      83043248     scr_main.obj
//int Scr_IsInScriptMemory(char const*);

extern scrVarDebugPub_t *scrVarDebugPub;
