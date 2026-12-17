#include <universal/q_shared.h>
#include "scr_main.h"
#include "scr_stringlist.h"

#include <universal/assertive.h>
#include "scr_compiler.h"
#include <win32/win_net_debug.h>
#include <game_mp/iw3_campaign_coop.h>
#ifdef KISAK_MP
#include <database/db_t4_oat_adapter.h>
#endif
#include "scr_vm.h"
#include <universal/profile.h>
#include "scr_evaluate.h"
#include "scr_animtree.h"
#include "scr_parsetree.h"
#include "scr_yacc.h"
#include <unordered_map>

#undef GetObject

namespace
{
    constexpr int32_t NullCodePos = -1;
    std::unordered_map<const char *, uint16_t> builtinFunctionCallbackCandidates;
    std::unordered_map<const char *, uint16_t> builtinFunctionCallbacks;
    std::unordered_map<const char *, uint16_t> builtinMethodCallbackCandidates;
    std::unordered_map<const char *, uint16_t> builtinMethodCallbacks;
    std::unordered_map<const char *, uint32_t> scriptFunctionPointerCallParamCounts;

    bool TryGetOpcodeOffset(const char *pos, uint32_t &offset)
    {
        const auto start = reinterpret_cast<uintptr_t>(scrVarPub.programBuffer);
        const auto address = reinterpret_cast<uintptr_t>(pos);
        if (!start || address < start || address - start >= scrCompilePub.programLen)
            return false;

        offset = static_cast<uint32_t>(address - start);
        return true;
    }
}

void Scr_ClearBuiltinMethodCallbackRefs()
{
    builtinFunctionCallbackCandidates.clear();
    builtinFunctionCallbacks.clear();
    builtinMethodCallbackCandidates.clear();
    builtinMethodCallbacks.clear();
    scriptFunctionPointerCallParamCounts.clear();
}

void Scr_AddBuiltinFunctionCallbackCandidate(const char *referenceCodePos, uint16_t builtinIndex)
{
    if (referenceCodePos)
        builtinFunctionCallbackCandidates[referenceCodePos] = builtinIndex;
}

bool Scr_TakeBuiltinFunctionCallbackCandidate(const char *referenceCodePos, uint16_t *builtinIndex)
{
    const auto it = builtinFunctionCallbackCandidates.find(referenceCodePos);
    if (it == builtinFunctionCallbackCandidates.end())
        return false;
    if (builtinIndex)
        *builtinIndex = it->second;
    builtinFunctionCallbackCandidates.erase(it);
    return true;
}

void Scr_RegisterBuiltinFunctionCallback(const char *callbackCodePos, uint16_t builtinIndex)
{
    // The script stores an in-program code-position token, never a native
    // address. VM dispatch recognizes the token before entering script code.
    if (callbackCodePos)
        builtinFunctionCallbacks[callbackCodePos] = builtinIndex;
}

bool Scr_GetBuiltinFunctionCallback(const char *callbackCodePos, uint16_t *builtinIndex)
{
    const auto it = builtinFunctionCallbacks.find(callbackCodePos);
    if (it == builtinFunctionCallbacks.end())
        return false;
    if (builtinIndex)
        *builtinIndex = it->second;
    return true;
}

void Scr_AddBuiltinMethodCallbackCandidate(const char *referenceCodePos, uint16_t builtinIndex)
{
    if (referenceCodePos)
        builtinMethodCallbackCandidates[referenceCodePos] = builtinIndex;
}

bool Scr_TakeBuiltinMethodCallbackCandidate(const char *referenceCodePos, uint16_t *builtinIndex)
{
    const auto it = builtinMethodCallbackCandidates.find(referenceCodePos);
    if (it == builtinMethodCallbackCandidates.end())
        return false;
    if (builtinIndex)
        *builtinIndex = it->second;
    builtinMethodCallbackCandidates.erase(it);
    return true;
}

void Scr_RegisterBuiltinMethodCallback(const char *callbackCodePos, uint16_t builtinIndex)
{
    // Native method callbacks use an in-program code-position token. The
    // token is the address of its OP_GetFunction operand, never a native code
    // address, so ordinary code-position save/restore remains valid.
    if (callbackCodePos)
        builtinMethodCallbacks[callbackCodePos] = builtinIndex;
}

bool Scr_GetBuiltinMethodCallback(const char *callbackCodePos, uint16_t *builtinIndex)
{
    const auto it = builtinMethodCallbacks.find(callbackCodePos);
    if (it == builtinMethodCallbacks.end())
        return false;
    if (builtinIndex)
        *builtinIndex = it->second;
    return true;
}

void Scr_RegisterScriptFunctionPointerCall(const char *callCodePos, uint32_t paramCount)
{
    // Pointer-call opcodes carry no inline argc. Retain the compiler-known
    // count by opcode address so native callbacks see the direct-call view.
    if (callCodePos)
        scriptFunctionPointerCallParamCounts[callCodePos] = paramCount;
}

bool Scr_GetScriptFunctionPointerCallParamCount(const char *callCodePos, uint32_t *paramCount)
{
    const auto it = scriptFunctionPointerCallParamCounts.find(callCodePos);
    if (it == scriptFunctionPointerCallParamCounts.end())
        return false;
    if (paramCount)
        *paramCount = it->second;
    return true;
}

bool Scr_IsInOpcodeMemory(char const* pos)
{
    iassert(scrVarPub.programBuffer);
    iassert(pos);
    uint32_t offset;
    return TryGetOpcodeOffset(pos, offset);
}

bool Scr_TryEncodeCodePos(const char *pos, int32_t &offset)
{
    if (!pos)
    {
        offset = NullCodePos;
        return true;
    }

    uint32_t byteOffset;
    if (!TryGetOpcodeOffset(pos, byteOffset) || byteOffset > INT32_MAX)
        return false;

    offset = static_cast<int32_t>(byteOffset);
    return true;
}

bool Scr_TryDecodeCodePos(int32_t offset, const char *&pos)
{
    if (offset == NullCodePos)
    {
        pos = nullptr;
        return true;
    }

    if (!scrVarPub.programBuffer || offset < 0 || static_cast<uint32_t>(offset) >= scrCompilePub.programLen)
        return false;

    pos = scrVarPub.programBuffer + offset;
    return true;
}

bool Scr_IsIdentifier(char const* token)
{
    while (*token)
    {
        if (!I_iscsym(*token))
            return 0;
        ++token;
    }
    return 1;
}

uint32_t SL_TransferToCanonicalString(uint32_t stringValue)
{
	iassert(stringValue);
	SL_TransferRefToUser(stringValue, 2u);

	if (scrCompilePub.canonicalStrings[stringValue])
		return scrCompilePub.canonicalStrings[stringValue];

	scrCompilePub.canonicalStrings[stringValue] = ++scrVarPub.canonicalStrCount;

	return scrVarPub.canonicalStrCount;
}

uint32_t __cdecl SL_GetCanonicalString(const char* str)
{
    uint32_t v1; // eax
    uint32_t v3; // eax

    v1 = SL_FindString(str);
    if (scrCompilePub.canonicalStrings[v1])
        return scrCompilePub.canonicalStrings[v1];
    v3 = SL_GetString_(str, 0, MT_TYPE_CLASS);
    return SL_TransferToCanonicalString(v3);
}

void SL_BeginLoadScripts()
{
      Scr_ClearBuiltinMethodCallbackRefs();
    memset((uint8_t*)scrCompilePub.canonicalStrings, 0, sizeof(scrCompilePub.canonicalStrings));
    scrVarPub.canonicalStrCount = 0;
}

int __cdecl Scr_ScanFile(unsigned char *buf, int max_size)
{
    char c; // [esp+3h] [ebp-5h]
    int n; // [esp+4h] [ebp-4h]

    c = 42;
    for (n = 0; n < max_size; ++n)
    {
        c = *scrCompilePub.in_ptr++;
        if (!c || c == 10)
            break;
        buf[n] = c;
    }
    if (c == 10)
    {
        buf[n++] = c;
    }
    else if (!c)
    {
        if (scrCompilePub.parseBuf)
        {
            scrCompilePub.in_ptr = scrCompilePub.parseBuf;
            scrCompilePub.parseBuf = 0;
        }
        else
        {
            --scrCompilePub.in_ptr;
        }
    }
    return n;
}

void __cdecl Scr_SetLoadedImpureScript(bool loadedImpureScript)
{
    g_loadedImpureScript = loadedImpureScript;
}

void __cdecl Scr_BeginLoadScripts()
{
    scrVarPub.varUsagePos = "<script compile variable>";
    if (scrCompilePub.script_loading)
        MyAssertHandler(".\\script\\scr_main.cpp", 156, 0, "%s", "!scrCompilePub.script_loading");
    scrCompilePub.script_loading = 1;
    Scr_InitOpcodeLookup();
    Scr_InitDebuggerMain();
    if (scrCompilePub.loadedscripts)
        MyAssertHandler(".\\script\\scr_main.cpp", 164, 0, "%s", "!scrCompilePub.loadedscripts");
    scrCompilePub.loadedscripts = Scr_AllocArray();
    if (scrVarDebugPub)
        ++scrVarDebugPub->extRefCount[scrCompilePub.loadedscripts];
    if (!Sys_IsRemoteDebugClient())
    {
        memset(profileScript.profileScriptNames, 0, sizeof(profileScript.profileScriptNames));
        scrVmPub.showError = scrVarPub.developer;
        if (scrCompilePub.scripts)
            MyAssertHandler(".\\script\\scr_main.cpp", 184, 0, "%s", "!scrCompilePub.scripts");
        scrCompilePub.scripts = Scr_AllocArray();
        if (scrVarDebugPub)
            ++scrVarDebugPub->extRefCount[scrCompilePub.scripts];
        if (scrCompilePub.builtinFunc)
            MyAssertHandler(".\\script\\scr_main.cpp", 191, 0, "%s", "!scrCompilePub.builtinFunc");
        scrCompilePub.builtinFunc = Scr_AllocArray();
        if (scrVarDebugPub)
            ++scrVarDebugPub->extRefCount[scrCompilePub.builtinFunc];
        if (scrCompilePub.builtinMeth)
            MyAssertHandler(".\\script\\scr_main.cpp", 198, 0, "%s", "!scrCompilePub.builtinMeth");
        scrCompilePub.builtinMeth = Scr_AllocArray();
        if (scrVarDebugPub)
            ++scrVarDebugPub->extRefCount[scrCompilePub.builtinMeth];
        const bool campaignScriptProgram = Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname"))
#ifdef KISAK_MP
            || DB_IsIW4CampaignSession()
#endif
            ;
        // The retail MP executable reserves 1 MiB for compiled script opcodes.
        // The unified campaign runtime also compiles the SP map/script closure
        // and optional companion modules in this same buffer. Keep the buffer
        // contiguous (opcode offsets are relative to its base), but give that
        // larger supported closure a bounded campaign-only reserve. The exact
        // compiled byte count is reported after load for validation.
        const int programArenaCapacity = campaignScriptProgram ? 0x400000 : 0x100000;
        scrVarPub.programHunkUser = Hunk_UserCreate(programArenaCapacity, "Scr_BeginLoadScripts", 1, 0, 7);
        TempMemoryReset(scrVarPub.programHunkUser);
        scrVarPub.programBuffer = TempMalloc(0);
        if ((reinterpret_cast<uintptr_t>(scrVarPub.programBuffer) & 0x1F) != 0)
            MyAssertHandler(
                ".\\script\\scr_main.cpp",
                209,
                0,
                "%s\n\t(scrVarPub.programBuffer) = %p",
                "(!(reinterpret_cast<uintptr_t>(scrVarPub.programBuffer) & 31))",
                scrVarPub.programBuffer);
        scrCompilePub.programLen = 0;
        scrVarPub.endScriptBuffer = 0;
        SL_BeginLoadScripts();
        Scr_InitEvaluate();
        scrVarPub.fieldBuffer = 0;
        scrCompilePub.value_count = 0;
        Scr_ClearErrorMessage();
        scrCompilePub.func_table_size = 0;
        scrAnimPub.animTreeNames = 0;
        Scr_SetLoadedImpureScript(0);
        Scr_BeginLoadAnimTrees(1);
    }
}

void __cdecl Scr_EndLoadScripts()
{
    if (!Sys_IsRemoteDebugClient())
    {
        Scr_EndLoadEvaluate();
        KISAK_NULLSUB();
        SL_ShutdownSystem(2);
    }
    Scr_InitDebugger();
    scrCompilePub.script_loading = 0;
    if (!scrCompilePub.loadedscripts)
        MyAssertHandler(".\\script\\scr_main.cpp", 415, 0, "%s", "scrCompilePub.loadedscripts");
    ClearObject(scrCompilePub.loadedscripts);
    if (scrVarDebugPub)
        --scrVarDebugPub->extRefCount[scrCompilePub.loadedscripts];
    RemoveRefToObject(scrCompilePub.loadedscripts);
    scrCompilePub.loadedscripts = 0;
    if (!Sys_IsRemoteDebugClient())
    {
        if (!scrCompilePub.scripts)
            MyAssertHandler(".\\script\\scr_main.cpp", 429, 0, "%s", "scrCompilePub.scripts");
        ClearObject(scrCompilePub.scripts);
        if (scrVarDebugPub)
            --scrVarDebugPub->extRefCount[scrCompilePub.scripts];
        RemoveRefToObject(scrCompilePub.scripts);
        scrCompilePub.scripts = 0;
        if (!scrCompilePub.builtinFunc)
            MyAssertHandler(".\\script\\scr_main.cpp", 438, 0, "%s", "scrCompilePub.builtinFunc");
        ClearObject(scrCompilePub.builtinFunc);
        if (scrVarDebugPub)
            --scrVarDebugPub->extRefCount[scrCompilePub.builtinFunc];
        RemoveRefToObject(scrCompilePub.builtinFunc);
        scrCompilePub.builtinFunc = 0;
        if (!scrCompilePub.builtinMeth)
            MyAssertHandler(".\\script\\scr_main.cpp", 447, 0, "%s", "scrCompilePub.builtinMeth");
        ClearObject(scrCompilePub.builtinMeth);
        if (scrVarDebugPub)
            --scrVarDebugPub->extRefCount[scrCompilePub.builtinMeth];
        RemoveRefToObject(scrCompilePub.builtinMeth);
        scrCompilePub.builtinMeth = 0;
    }
}

void __cdecl Scr_BeginLoadAnimTrees(int user)
{
#ifdef KISAK_MP
    Scr_ResetT4AnimTreeSources();
    Scr_ResetUnavailableCampaignAnimTreeAvailability(user);
#endif
    scrVarPub.varUsagePos = "<script compile variable>";
    iassert(!scrAnimPub.animtree_loading);
    scrAnimPub.animtree_loading = 1;
    scrAnimPub.xanim_num[user] = 0;
    scrAnimPub.xanim_lookup[user][0].anims = 0;
    iassert(!scrAnimPub.animtrees);
    scrAnimPub.animtrees = Scr_AllocArray();
    if (scrVarDebugPub)
        ++scrVarDebugPub->extRefCount[scrAnimPub.animtrees];
    scrAnimPub.animtree_node = 0;
    scrCompilePub.developer_statement = 0;
}

uint32_t __cdecl Scr_LoadScriptInternal(const char *filename, PrecacheEntry *entries, int entriesCount)
{
    uint32_t Variable; // eax
    VariableValueInternal_u Object; // [esp+0h] [ebp-7Ch]
    char extFilename[64]; // [esp+14h] [ebp-68h] BYREF
    uint32_t filePtr; // [esp+58h] [ebp-24h]
    char *sourceBuffer; // [esp+5Ch] [ebp-20h]
    const char *oldFilename; // [esp+60h] [ebp-1Ch]
    uint32_t name; // [esp+64h] [ebp-18h]
    uint32_t oldAnimTreeNames; // [esp+68h] [ebp-14h]
    const char *oldSourceBuf; // [esp+6Ch] [ebp-10h]
    uint32_t scriptId; // [esp+70h] [ebp-Ch]
    sval_u parseData; // [esp+74h] [ebp-8h] BYREF
    uint32_t fileId; // [esp+78h] [ebp-4h]

    iassert(scrCompilePub.script_loading);
    iassert(strlen(filename) < MAX_QPATH);

    const bool traceIW3CampaignScript =
        Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname"))
        && Dvar_GetBool("iw3_campaignScriptTrace");
    if (traceIW3CampaignScript)
        Com_Printf(CON_CHANNEL_PARSERSCRIPT, "IW3 campaign GSC load begin: %s\n", filename);

    Hunk_CheckTempMemoryHighClear();

    name = Scr_CreateCanonicalFilename(filename);

    if (FindVariable(scrCompilePub.loadedscripts, name))
    {
        SL_RemoveRefToString(name);
        filePtr = FindVariable(scrCompilePub.scripts, name);

        if (!filePtr)
            return 0;

        return FindObject(filePtr);
    }
    else
    {
        scriptId = GetNewVariable(scrCompilePub.loadedscripts, name);
        SL_RemoveRefToString(name);
        Com_sprintf(extFilename, 64, "%s.gsc", SL_ConvertToString(name));
        oldSourceBuf = scrParserPub.sourceBuf;
        ProfLoad_Begin("Scr_AddSourceBuffer");
        sourceBuffer = Scr_AddSourceBuffer(SL_ConvertToString(name), extFilename, TempMalloc(0), 1);
        ProfLoad_End();
        if (sourceBuffer)
        {
            oldAnimTreeNames = scrAnimPub.animTreeNames;
            scrAnimPub.animTreeNames = 0;
            scrCompilePub.far_function_count = 0;
            Scr_InitAllocNode();
            oldFilename = scrParserPub.scriptfilename;
            scrParserPub.scriptfilename = extFilename;
            scrCompilePub.in_ptr = "+";
            scrCompilePub.parseBuf = sourceBuffer;
            if (traceIW3CampaignScript)
                Com_Printf(CON_CHANNEL_PARSERSCRIPT, "IW3 campaign GSC parse begin: %s\n", extFilename);
            ScriptParse(&parseData, 0);
            if (traceIW3CampaignScript)
                Com_Printf(CON_CHANNEL_PARSERSCRIPT, "IW3 campaign GSC parse complete: %s\n", extFilename);
            Variable = GetVariable(scrCompilePub.scripts, name);
            fileId = GetObject(Variable);
            ProfLoad_Begin("ScriptCompile");
            if (traceIW3CampaignScript)
                Com_Printf(CON_CHANNEL_PARSERSCRIPT, "IW3 campaign GSC compile begin: %s\n", extFilename);
            ScriptCompile(parseData, fileId, scriptId, entries, entriesCount);
            if (traceIW3CampaignScript)
                Com_Printf(CON_CHANNEL_PARSERSCRIPT, "IW3 campaign GSC compile complete: %s\n", extFilename);
            ProfLoad_End();
            scrParserPub.scriptfilename = oldFilename;
            scrParserPub.sourceBuf = oldSourceBuf;
            scrAnimPub.animTreeNames = oldAnimTreeNames;
            Hunk_CheckTempMemoryHighClear();
            return fileId;
        }
        else
        {
            return 0;
        }
    }
}

uint32_t __cdecl Scr_LoadScript(const char *filename)
{
    PrecacheEntry entries[MAX_PRECACHE_ENTRIES]; // [esp+0h] [ebp-2000h] BYREF

    return Scr_LoadScriptInternal(filename, &entries[0], 0);
}

void __cdecl Scr_PostCompileScripts()
{
    iassert(scrCompilePub.programLen == static_cast<uint>(TempMalloc(0) - scrVarPub.programBuffer));
    iassert(!scrAnimPub.animTreeNames);
    if (Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname")))
    {
        const size_t capacity = scrVarPub.programHunkUser
            && scrVarPub.programHunkUser->maxSize > static_cast<int>(offsetof(HunkUser, buf))
            ? static_cast<size_t>(scrVarPub.programHunkUser->maxSize - offsetof(HunkUser, buf)) : 0;
        Com_Printf(CON_CHANNEL_PARSERSCRIPT,
            "IW3 campaign compiled script program: used=%u bytes capacity=%llu bytes (program arena %s).\n",
            scrCompilePub.programLen, static_cast<unsigned long long>(capacity),
            scrVarPub.programHunkUser && scrVarPub.programHunkUser->name
                ? scrVarPub.programHunkUser->name : "<missing>");
    }
}

void __cdecl Scr_PrecacheAnimTrees(void *(__cdecl *Alloc)(int), int user)
{
    uint32_t i; // [esp+0h] [ebp-4h]

    for (i = 1; i <= scrAnimPub.xanim_num[user]; ++i)
        Scr_LoadAnimTreeAtIndex(i, Alloc, user);
}

void __cdecl Scr_EndLoadAnimTrees()
{
    iassert(scrAnimPub.animtrees);
    ClearObject(scrAnimPub.animtrees);
    if (scrVarDebugPub)
        --scrVarDebugPub->extRefCount[scrAnimPub.animtrees];
    RemoveRefToObject(scrAnimPub.animtrees);
    scrAnimPub.animtrees = 0;
    if (scrAnimPub.animtree_node)
        RemoveRefToObject(scrAnimPub.animtree_node);
    SL_ShutdownSystem(2);
    if (scrVarPub.programBuffer && !scrVarPub.endScriptBuffer)
        scrVarPub.endScriptBuffer = TempMalloc(0);
    scrAnimPub.animtree_loading = 0;
    scrVarPub.varUsagePos = 0;
}

void __cdecl Scr_FreeScripts(uint8_t sys)
{
    if (sys != 1)
        MyAssertHandler(".\\script\\scr_main.cpp", 498, 0, "%s", "sys == SCR_SYS_GAME");
    Hunk_CheckTempMemoryClear();
    if (scrCompilePub.script_loading)
    {
        scrCompilePub.script_loading = 0;
        Scr_EndLoadScripts();
    }
    if (scrAnimPub.animtree_loading)
    {
        scrAnimPub.animtree_loading = 0;
        Scr_EndLoadAnimTrees();
    }
    Scr_ShutdownDebugger();
    Scr_ShutdownDebuggerMain();
    Scr_ShutdownEvaluate();
    SL_ShutdownSystem(1);
    Scr_ShutdownOpcodeLookup();
    if (scrVarPub.programHunkUser)
    {
        Hunk_UserDestroy(scrVarPub.programHunkUser);
        scrVarPub.programHunkUser = 0;
    }
    scrVarPub.programBuffer = 0;
    scrCompilePub.programLen = 0;
    scrVarPub.endScriptBuffer = 0;
    scrVarPub.checksum = 0;
}

