#include <universal/q_shared.h>
#include "scr_parser.h"
#include <qcommon/mem_track.h>
#include <universal/assertive.h>
#include "scr_main.h"
#include <universal/com_memory.h>
#include <win32/win_net_debug.h>
#include <universal/com_files.h>
#include <database/database.h>
#ifdef KISAK_MP
#include <database/db_iw4_render_view.h>
#endif
#include <database/db_t4_oat_adapter.h>
#include <game_mp/iw3_campaign_coop.h>
#include <qcommon/qcommon.h>
#include <qcommon/t5_world_dispatch.h>
#if defined(KISAK_MP) && defined(KISAK_UNIFIED_T5_PROVIDER)
#include <qcommon/t5_script_namespace.h>
#include <gfx_d3d/t5_gameplay_session.h>
#include <gfx_d3d/t5_gameplay_world.h>
#endif
#include <universal/profile.h>
#include <qcommon/threads.h>
#include "scr_vm.h"
#include "scr_compiler.h"
#include "scr_animtree.h"

#include <algorithm>
#include <cstring>
#include <fstream>
#include <initializer_list>
#include <iterator>
#include <string_view>
#include <vector>
#include "scr_parsetree.h"


scrParserGlob_t scrParserGlob;
scrParserPub_t scrParserPub;

char g_EndPos;
bool g_loadedImpureScript;

void __cdecl TRACK_scr_parser()
{
    track_static_alloc_internal(&scrParserGlob, 52, "scrParserGlob", 7);
    track_static_alloc_internal(&scrParserPub, 16, "scrParserPub", 7);
}

void __cdecl Scr_InitOpcodeLookup()
{
    iassert(!scrParserGlob.opcodeLookup);
    iassert(!scrParserGlob.sourcePosLookup);
    iassert(!scrParserPub.sourceBufferLookup);

    if (scrVarPub.developer)
    {
        scrParserGlob.delayedSourceIndex = -1;
        scrParserGlob.opcodeLookupMaxLen = 0x40000;
        scrParserGlob.opcodeLookupLen = 0;
        scrParserGlob.opcodeLookup = (OpcodeLookup *)Hunk_AllocDebugMem(sizeof(OpcodeLookup) * 0x40000, "Scr_InitOpcodeLookup");
        memset(scrParserGlob.opcodeLookup, 0, sizeof(OpcodeLookup) * scrParserGlob.opcodeLookupMaxLen);
        scrParserGlob.sourcePosLookupMaxLen = 0x40000;
        scrParserGlob.sourcePosLookupLen = 0;
        scrParserGlob.sourcePosLookup = (SourceLookup *)Hunk_AllocDebugMem(sizeof(SourceLookup) * 0x40000, "Scr_InitOpcodeLookup");
        scrParserGlob.currentCodePos = 0;
        scrParserGlob.currentSourcePosCount = 0;
        scrParserGlob.sourceBufferLookupMaxLen = 256;
        scrParserPub.sourceBufferLookupLen = 0;
        scrParserPub.sourceBufferLookup = (SourceBufferInfo *)Hunk_AllocDebugMem(sizeof(SourceBufferInfo) * 256, "Scr_InitOpcodeLookup");
    }
}

void __cdecl Scr_ShutdownOpcodeLookup()
{
    uint32_t i; // [esp+0h] [ebp-4h]
    uint32_t ia; // [esp+0h] [ebp-4h]

    if (scrParserGlob.opcodeLookup)
    {
        Hunk_FreeDebugMem(scrParserGlob.opcodeLookup);
        scrParserGlob.opcodeLookup = 0;
    }
    if (scrParserGlob.sourcePosLookup)
    {
        Hunk_FreeDebugMem(scrParserGlob.sourcePosLookup);
        scrParserGlob.sourcePosLookup = 0;
    }
    if (scrParserPub.sourceBufferLookup)
    {
        for (i = 0; i < scrParserPub.sourceBufferLookupLen; ++i)
            Hunk_FreeDebugMem(scrParserPub.sourceBufferLookup[i].buf);
        Hunk_FreeDebugMem(scrParserPub.sourceBufferLookup);
        scrParserPub.sourceBufferLookup = 0;
    }
    if (scrParserGlob.saveSourceBufferLookup)
    {
        for (ia = 0; ia < scrParserGlob.saveSourceBufferLookupLen; ++ia)
        {
            if (scrParserGlob.saveSourceBufferLookup[ia].sourceBuf)
                Hunk_FreeDebugMem(scrParserGlob.saveSourceBufferLookup[ia].sourceBuf);
        }
        Hunk_FreeDebugMem(scrParserGlob.saveSourceBufferLookup);
        scrParserGlob.saveSourceBufferLookup = 0;
    }
}

static uint32_t Scr_NextDebugLookupCapacity(uint32_t currentCapacity, size_t elementSize)
{
    const uint32_t maxAllocationSize = Hunk_GetDebugMemMaxAllocationSize();
    const uint32_t maxCapacity = elementSize
        ? static_cast<uint32_t>(maxAllocationSize / elementSize)
        : 0;
    const uint64_t doubledCapacity = static_cast<uint64_t>(currentCapacity) * 2;
    const uint32_t nextCapacity = static_cast<uint32_t>(
        doubledCapacity > maxCapacity ? maxCapacity : doubledCapacity);

    if (!maxCapacity || nextCapacity <= currentCapacity)
    {
        Com_Error(ERR_DROP, "Script source lookup exceeds the maximum debug allocation capacity");
        return 0;
    }

    return nextCapacity;
}

void __cdecl AddOpcodePos(uint32_t sourcePos, int type)
{
    uint32_t sourcePosLookupIndex; // [esp+0h] [ebp-14h]
    OpcodeLookup *opcodeLookup; // [esp+4h] [ebp-10h]
    SourceLookup *sourcePosLookup; // [esp+8h] [ebp-Ch]
    SourceLookup *newSourcePosLookup; // [esp+Ch] [ebp-8h]
    OpcodeLookup *newOpcodeLookup; // [esp+10h] [ebp-4h]

    if (scrVarPub.developer)
    {
        if (scrCompilePub.developer_statement == 2)
        {
            iassert(!scrVarPub.developer_script);
        }
        else if (scrCompilePub.developer_statement != 3)
        {
            if (!scrCompilePub.allowedBreakpoint)
                type &= ~1u;

            iassert(scrParserGlob.opcodeLookup);
            iassert(scrParserGlob.opcodeLookupMaxLen);
            iassert(scrParserGlob.sourcePosLookup);
            iassert(scrCompilePub.opcodePos);

            if (scrParserGlob.opcodeLookupLen >= scrParserGlob.opcodeLookupMaxLen)
            {
                const uint32_t nextCapacity = Scr_NextDebugLookupCapacity(
                    scrParserGlob.opcodeLookupMaxLen, sizeof(OpcodeLookup));
                if (!nextCapacity)
                    return;

                iassert(scrParserGlob.opcodeLookupLen < nextCapacity);

                newOpcodeLookup = (OpcodeLookup *)Hunk_AllocDebugMem(sizeof(OpcodeLookup) * nextCapacity);
                memcpy(newOpcodeLookup, scrParserGlob.opcodeLookup, sizeof(OpcodeLookup) * scrParserGlob.opcodeLookupLen);
                Hunk_FreeDebugMem();
                scrParserGlob.opcodeLookup = newOpcodeLookup;
                scrParserGlob.opcodeLookupMaxLen = nextCapacity;
            }

            if (scrParserGlob.sourcePosLookupLen >= scrParserGlob.sourcePosLookupMaxLen)
            {
                const uint32_t nextCapacity = Scr_NextDebugLookupCapacity(
                    scrParserGlob.sourcePosLookupMaxLen, sizeof(SourceLookup));
                if (!nextCapacity)
                    return;

                iassert(scrParserGlob.sourcePosLookupLen < nextCapacity);

                newSourcePosLookup = (SourceLookup *)Hunk_AllocDebugMem(sizeof(SourceLookup) * nextCapacity);
                memcpy(newSourcePosLookup, scrParserGlob.sourcePosLookup, sizeof(SourceLookup) * scrParserGlob.sourcePosLookupLen);
                Hunk_FreeDebugMem();
                scrParserGlob.sourcePosLookup = (SourceLookup *)newSourcePosLookup;
                scrParserGlob.sourcePosLookupMaxLen = nextCapacity;
            }
            if (scrParserGlob.currentCodePos == scrCompilePub.opcodePos)
            {
                iassert(scrParserGlob.currentSourcePosCount);

                opcodeLookup = &scrParserGlob.opcodeLookup[--scrParserGlob.opcodeLookupLen];

                iassert(opcodeLookup->sourcePosIndex + scrParserGlob.currentSourcePosCount == scrParserGlob.sourcePosLookupLen);
                iassert(opcodeLookup->codePos == (char *)scrParserGlob.currentCodePos);
            }
            else
            {
                scrParserGlob.currentSourcePosCount = 0;
                scrParserGlob.currentCodePos = scrCompilePub.opcodePos;
                opcodeLookup = &scrParserGlob.opcodeLookup[scrParserGlob.opcodeLookupLen];
                opcodeLookup->sourcePosIndex = scrParserGlob.sourcePosLookupLen;
                opcodeLookup->codePos = (const char *)scrParserGlob.currentCodePos;
            }
            sourcePosLookupIndex = scrParserGlob.currentSourcePosCount + opcodeLookup->sourcePosIndex;
            sourcePosLookup = &scrParserGlob.sourcePosLookup[sourcePosLookupIndex];
            sourcePosLookup->sourcePos = sourcePos;
            if (sourcePos == -1)
            {
                iassert(scrParserGlob.delayedSourceIndex == -1);
                iassert(type & SOURCE_TYPE_BREAKPOINT);
                scrParserGlob.delayedSourceIndex = sourcePosLookupIndex;
            }
            else if (sourcePos == -2)
            {
                scrParserGlob.threadStartSourceIndex = sourcePosLookupIndex;
            }
            else if (scrParserGlob.delayedSourceIndex >= 0 && (type & 1) != 0)
            {
                scrParserGlob.sourcePosLookup[scrParserGlob.delayedSourceIndex].sourcePos = sourcePos;
                scrParserGlob.delayedSourceIndex = -1;
            }
            sourcePosLookup->type |= type;
            opcodeLookup->sourcePosCount = ++scrParserGlob.currentSourcePosCount;
            ++scrParserGlob.opcodeLookupLen;
            ++scrParserGlob.sourcePosLookupLen;
        }
    }
}

void __cdecl RemoveOpcodePos()
{
    OpcodeLookup *opcodeLookup; // [esp+0h] [ebp-4h]

    if (scrVarPub.developer)
    {
        if (scrCompilePub.developer_statement == 2)
        {
            iassert(!scrVarPub.developer_script);
        }
        else
        {
            iassert(scrParserGlob.opcodeLookup);
            iassert(scrParserGlob.opcodeLookupMaxLen);
            iassert(scrParserGlob.sourcePosLookup);
            iassert(scrCompilePub.opcodePos);
            iassert(scrParserGlob.sourcePosLookupLen);

            --scrParserGlob.sourcePosLookupLen;

            iassert(scrParserGlob.opcodeLookupLen);
            --scrParserGlob.opcodeLookupLen;

            iassert(scrParserGlob.currentSourcePosCount);
            --scrParserGlob.currentSourcePosCount;

            opcodeLookup = &scrParserGlob.opcodeLookup[scrParserGlob.opcodeLookupLen];
            iassert(scrParserGlob.currentCodePos == scrCompilePub.opcodePos);
            iassert(opcodeLookup->sourcePosIndex + scrParserGlob.currentSourcePosCount == scrParserGlob.sourcePosLookupLen);
            iassert(opcodeLookup->codePos == (char *)scrParserGlob.currentCodePos);

            if (!scrParserGlob.currentSourcePosCount)
                scrParserGlob.currentCodePos = 0;

            opcodeLookup->sourcePosCount = scrParserGlob.currentSourcePosCount;
        }
    }
}

void __cdecl AddThreadStartOpcodePos(uint32_t sourcePos)
{
    SourceLookup *sourcePosLookup; // [esp+0h] [ebp-4h]

    if (scrVarPub.developer)
    {
        if (scrCompilePub.developer_statement == 2)
        {
            iassert(!scrVarPub.developer_script);
        }
        else
        {
            iassert(scrParserGlob.threadStartSourceIndex >= 0);
            sourcePosLookup = &scrParserGlob.sourcePosLookup[scrParserGlob.threadStartSourceIndex];
            sourcePosLookup->sourcePos = sourcePos;
            iassert(!sourcePosLookup->type);
            sourcePosLookup->type = 4;
            scrParserGlob.threadStartSourceIndex = -1;
        }
    }
}

const char *__cdecl Scr_GetOpcodePosOfType(
    uint32_t bufferIndex,
    uint32_t startSourcePos,
    uint32_t endSourcePos,
    int type,
    uint32_t *sourcePos)
{
    const char *codePos; // [esp+0h] [ebp-34h]
    SourceBufferInfo *v7; // [esp+4h] [ebp-30h]
    uint32_t j; // [esp+8h] [ebp-2Ch]
    signed int sourcePosCount; // [esp+10h] [ebp-24h]
    uint32_t firstSourcePos; // [esp+14h] [ebp-20h]
    int k; // [esp+18h] [ebp-1Ch]
    SourceLookup *sourcePosLookup; // [esp+1Ch] [ebp-18h]
    SourceBufferInfo *sourceBufData; // [esp+20h] [ebp-14h]
    const char *startBufferCodePos; // [esp+24h] [ebp-10h]
    const char *firstOpcodePos; // [esp+28h] [ebp-Ch]
    const char *opcodePos; // [esp+2Ch] [ebp-8h]

    iassert(!Sys_IsRemoteDebugClient());

    sourceBufData = &scrParserPub.sourceBufferLookup[bufferIndex];
    if (bufferIndex + 1 >= scrParserPub.sourceBufferLookupLen)
        v7 = 0;
    else
        v7 = &scrParserPub.sourceBufferLookup[bufferIndex + 1];
    startBufferCodePos = sourceBufData->codePos;
    if (sourceBufData->codePos)
    {
        firstOpcodePos = 0;
        firstSourcePos = 0;
        if (v7)
            codePos = v7->codePos;
        else
            codePos = 0;
        for (j = 0; j < scrParserGlob.opcodeLookupLen; ++j)
        {
            sourcePosCount = scrParserGlob.opcodeLookup[j].sourcePosCount;
            for (k = 0; k < sourcePosCount; ++k)
            {
                opcodePos = scrParserGlob.opcodeLookup[j].codePos;
                if (opcodePos >= startBufferCodePos)
                {
                    if (opcodePos <= codePos - 1)
                    {
                        sourcePosLookup = &scrParserGlob.sourcePosLookup[k + scrParserGlob.opcodeLookup[j].sourcePosIndex];
                        if ((type & sourcePosLookup->type) == type
                            && sourcePosLookup->sourcePos >= startSourcePos
                            && sourcePosLookup->sourcePos < endSourcePos
                            && (!firstOpcodePos || scrParserGlob.opcodeLookup[j].codePos < firstOpcodePos))
                        {
                            firstOpcodePos = scrParserGlob.opcodeLookup[j].codePos;
                            firstSourcePos = sourcePosLookup->sourcePos;
                        }
                    }
                    else if (!v7)
                    {
                        MyAssertHandler(".\\script\\scr_parser.cpp", 347, 0, "%s", "nextSourceBufData");
                    }
                }
            }
        }
        *sourcePos = firstSourcePos;
        return firstOpcodePos;
    }
    else
    {
        *sourcePos = 0;
        return 0;
    }
}

uint32_t __cdecl Scr_GetClosestSourcePosOfType(uint32_t bufferIndex, uint32_t sourcePos, int type)
{
    const char *codePos; // [esp+0h] [ebp-30h]
    SourceBufferInfo *v5; // [esp+4h] [ebp-2Ch]
    uint32_t j; // [esp+8h] [ebp-28h]
    signed int sourcePosCount; // [esp+10h] [ebp-20h]
    int k; // [esp+14h] [ebp-1Ch]
    SourceLookup *sourcePosLookup; // [esp+18h] [ebp-18h]
    SourceBufferInfo *sourceBufData; // [esp+1Ch] [ebp-14h]
    const char *startBufferCodePos; // [esp+20h] [ebp-10h]
    uint32_t bestSourcePos; // [esp+24h] [ebp-Ch]
    const char *opcodePos; // [esp+28h] [ebp-8h]

    iassert(!Sys_IsRemoteDebugClient());

    bestSourcePos = 0;
    sourceBufData = &scrParserPub.sourceBufferLookup[bufferIndex];
    if (bufferIndex + 1 >= scrParserPub.sourceBufferLookupLen)
        v5 = 0;
    else
        v5 = &scrParserPub.sourceBufferLookup[bufferIndex + 1];
    startBufferCodePos = sourceBufData->codePos;
    if (!sourceBufData->codePos)
        return 0;
    if (v5)
        codePos = v5->codePos;
    else
        codePos = 0;
    for (j = 0; j < scrParserGlob.opcodeLookupLen; ++j)
    {
        sourcePosCount = scrParserGlob.opcodeLookup[j].sourcePosCount;
        for (k = 0; k < sourcePosCount; ++k)
        {
            opcodePos = scrParserGlob.opcodeLookup[j].codePos;
            if (opcodePos >= startBufferCodePos)
            {
                if (opcodePos <= codePos - 1)
                {
                    sourcePosLookup = &scrParserGlob.sourcePosLookup[k + scrParserGlob.opcodeLookup[j].sourcePosIndex];
                    if ((type & sourcePosLookup->type) == type
                        && sourcePosLookup->sourcePos >= bestSourcePos
                        && sourcePosLookup->sourcePos <= sourcePos)
                    {
                        bestSourcePos = sourcePosLookup->sourcePos;
                    }
                }
                else if (!v5)
                {
                    MyAssertHandler(".\\script\\scr_parser.cpp", 407, 0, "%s", "nextSourceBufData");
                }
            }
        }
    }
    return bestSourcePos;
}

uint32_t __cdecl Scr_GetPrevSourcePos(const char *codePos, uint32_t index)
{
    OpcodeLookup *opcodeLookup = Scr_GetPrevSourcePosOpcodeLookup(codePos);
    if (!opcodeLookup
        || index >= opcodeLookup->sourcePosCount
        || opcodeLookup->sourcePosIndex >= scrParserGlob.sourcePosLookupLen
        || index >= scrParserGlob.sourcePosLookupLen - opcodeLookup->sourcePosIndex)
    {
        return 0;
    }
    return scrParserGlob.sourcePosLookup[index + opcodeLookup->sourcePosIndex].sourcePos;
}

OpcodeLookup *__cdecl Scr_GetPrevSourcePosOpcodeLookup(const char *codePos)
{
    uint32_t low; // [esp+0h] [ebp-Ch]
    uint32_t middle; // [esp+4h] [ebp-8h]
    uint32_t high; // [esp+8h] [ebp-4h]

    iassert(Scr_IsInOpcodeMemory(codePos));
    iassert(scrParserGlob.opcodeLookup);

    if (!scrParserGlob.opcodeLookup || !scrParserGlob.opcodeLookupLen
        || codePos < scrParserGlob.opcodeLookup[0].codePos)
    {
        return nullptr;
    }

    low = 0;
    high = scrParserGlob.opcodeLookupLen;

    while (low < high)
    {
        middle = low + (high - low) / 2;
        if (codePos < scrParserGlob.opcodeLookup[middle].codePos)
        {
            high = middle;
        }
        else
        {
            low = middle + 1;
        }
    }
    return low ? &scrParserGlob.opcodeLookup[low - 1] : nullptr;
}

uint32_t __cdecl Scr_GetLineNum(uint32_t bufferIndex, uint32_t sourcePos)
{
    const char *startLine; // [esp+0h] [ebp-8h] BYREF
    int col; // [esp+4h] [ebp-4h] BYREF

    iassert(scrVarPub.developer);

    return Scr_GetLineNumInternal(scrParserPub.sourceBufferLookup[bufferIndex].sourceBuf, sourcePos, &startLine, &col);
}

uint32_t __cdecl Scr_GetLineNumInternal(const char *buf, uint32_t sourcePos, const char **startLine, int *col)
{
    uint32_t lineNum; // [esp+0h] [ebp-4h]

    iassert(buf);

    *startLine = buf;
    lineNum = 0;
    while (sourcePos)
    {
        if (!*buf)
        {
            *startLine = buf + 1;
            ++lineNum;
        }
        ++buf;
        --sourcePos;
    }
    *col = buf - *startLine;
    return lineNum;
}

uint32_t __cdecl Scr_GetFunctionLineNumInternal(const char *buf, uint32_t sourcePos, const char **startLine)
{
    uint32_t lineNum; // [esp+0h] [ebp-Ch]
    uint32_t functionLine; // [esp+4h] [ebp-8h]
    const char *functionStartLine; // [esp+8h] [ebp-4h]

    iassert(buf);

    *startLine = buf;
    lineNum = 0;
    functionLine = 0;
    functionStartLine = buf;
    while (sourcePos)
    {
        if (!*buf)
        {
            if (buf[1] == 123)
            {
                functionLine = lineNum;
                functionStartLine = *startLine;
            }
            *startLine = buf + 1;
            ++lineNum;
        }
        ++buf;
        --sourcePos;
    }
    *startLine = functionStartLine;
    return functionLine;
}

int __cdecl Scr_GetSourcePosOfType(const char *codePos, int type, Scr_SourcePos_t *pos)
{
    OpcodeLookup *SourcePosOpcodeLookup; // [esp+0h] [ebp-Ch]
    uint32_t index; // [esp+8h] [ebp-4h]

    if (type)
        SourcePosOpcodeLookup = Scr_GetSourcePosOpcodeLookup(codePos);
    else
        SourcePosOpcodeLookup = Scr_GetPrevSourcePosOpcodeLookup(codePos);
    if (SourcePosOpcodeLookup)
    {
        for (index = 0; index < SourcePosOpcodeLookup->sourcePosCount; ++index)
        {
            if ((type & scrParserGlob.sourcePosLookup[index + SourcePosOpcodeLookup->sourcePosIndex].type) == type)
            {
                pos->sourcePos = scrParserGlob.sourcePosLookup[index + SourcePosOpcodeLookup->sourcePosIndex].sourcePos;
                pos->bufferIndex = Scr_GetSourceBuffer(codePos);
                pos->lineNum = Scr_GetLineNum(pos->bufferIndex, pos->sourcePos);
                return 1;
            }
        }
    }
    pos->sourcePos = 0;
    pos->bufferIndex = 0;
    pos->lineNum = 0;
    return 0;
}

OpcodeLookup *__cdecl Scr_GetSourcePosOpcodeLookup(const char *codePos)
{
    int low; // [esp+0h] [ebp-Ch]
    int middle; // [esp+4h] [ebp-8h]
    int high; // [esp+8h] [ebp-4h]

    iassert(Scr_IsInOpcodeMemory(codePos));
    iassert(scrParserGlob.opcodeLookup);

    low = 0;
    high = scrParserGlob.opcodeLookupLen - 1;
    while (low <= high)
    {
        middle = (high + low) / 2;
        if (codePos < scrParserGlob.opcodeLookup[middle].codePos)
        {
            high = middle - 1;
        }
        else
        {
            if (codePos == scrParserGlob.opcodeLookup[middle].codePos)
                return &scrParserGlob.opcodeLookup[middle];
            low = middle + 1;
        }
    }
    return 0;
}

void __cdecl Scr_AddSourceBufferInternal(
    const char *extFilename,
    const char *codePos,
    char *sourceBuf,
    int len,
    bool doEolFixup,
    bool archive)
{
    SourceBufferInfo *newBuffer;
    const char *source;
    char *buf;
    char c;
    char count;
    int i;
    int j;
    char *tmp;
    size_t size;
    char *dest;

    if (scrParserPub.sourceBufferLookup)
    {
        size = strlen(extFilename) + 1;
        dest = (char *)Hunk_AllocDebugMem(size + len + 2);
        strcpy(dest, extFilename);

        if (sourceBuf)
            source = &dest[size];
        else
            source = 0;

        buf = sourceBuf;
        tmp = (char *)source;

        if (doEolFixup)
        {
            for (i = 0; i <= len; ++i)
            {
                c = *buf++;

                if (c == 10 || c == 13 && *buf != 10)
                    *tmp = 0;
                else
                    *tmp = c;

                ++tmp;
            }
        }
        else
        {
            for (j = 0; j <= len; ++j)
            {
                count = *buf++;
                *tmp++ = count;
            }
        }

        newBuffer = Scr_GetNewSourceBuffer();
        newBuffer->codePos = codePos;
        newBuffer->buf = dest;
        newBuffer->sourceBuf = source;
        newBuffer->len = len;
        newBuffer->sortedIndex = -1;
        newBuffer->archive = archive;

        if (source)
            scrParserPub.sourceBuf = source;
    }
    else
    {
        scrParserPub.sourceBuf = 0;
    }
}

SourceBufferInfo *__cdecl Scr_GetNewSourceBuffer()
{
    char *newSourceBufferInfo; // [esp+4h] [ebp-4h]

    iassert(scrParserPub.sourceBufferLookup);
    iassert(scrParserGlob.sourceBufferLookupMaxLen);

    if (scrParserPub.sourceBufferLookupLen >= scrParserGlob.sourceBufferLookupMaxLen)
    {
        scrParserGlob.sourceBufferLookupMaxLen *= 2;

        iassert(scrParserPub.sourceBufferLookupLen < scrParserGlob.sourceBufferLookupMaxLen);

        newSourceBufferInfo = (char *)Hunk_AllocDebugMem(sizeof(SourceBufferInfo) * scrParserGlob.sourceBufferLookupMaxLen);
        Com_Memcpy(
            newSourceBufferInfo,
            (char *)scrParserPub.sourceBufferLookup,
            sizeof(SourceBufferInfo) * scrParserPub.sourceBufferLookupLen);
        Hunk_FreeDebugMem();
        scrParserPub.sourceBufferLookup = (SourceBufferInfo *)newSourceBufferInfo;
    }
    return &scrParserPub.sourceBufferLookup[scrParserPub.sourceBufferLookupLen++];
}

char *__cdecl Scr_AddSourceBuffer(const char *filename, char *extFilename, const char *codePos, bool archive)
{
    char v5; // [esp+3h] [ebp-1Dh]
    const char *source; // [esp+4h] [ebp-1Ch]
    char c; // [esp+Bh] [ebp-15h]
    SaveSourceBufferInfo *saveSourceBuffer; // [esp+Ch] [ebp-14h]
    int len; // [esp+10h] [ebp-10h]
    char *dest; // [esp+14h] [ebp-Ch]
    int i; // [esp+18h] [ebp-8h]
    char *sourceBuf; // [esp+1Ch] [ebp-4h]

    if (!archive || !scrParserGlob.saveSourceBufferLookup)
        return Scr_ReadFile(filename, extFilename, codePos, archive);

    iassert(scrParserGlob.saveSourceBufferLookupLen > 0);

    saveSourceBuffer = &scrParserGlob.saveSourceBufferLookup[--scrParserGlob.saveSourceBufferLookupLen];
    len = saveSourceBuffer->len;
    iassert(len >= -1);
    if (len >= 0)
    {
        sourceBuf = (char *)Hunk_AllocateTempMemoryHigh(len + 1, "Scr_AddSourceBuffer1");
        source = saveSourceBuffer->sourceBuf;
        dest = sourceBuf;
        for (i = 0; i < len; ++i)
        {
            c = *source++;
            if (c)
                v5 = c;
            else
                v5 = 10;
            *dest++ = v5;
        }
        *dest = 0;
        if (saveSourceBuffer->sourceBuf)
            Hunk_FreeDebugMem();
        Scr_AddSourceBufferInternal(extFilename, codePos, sourceBuf, len, 1, archive);
    }
    else
    {
        sourceBuf = 0;
        Scr_AddSourceBufferInternal(extFilename, codePos, 0, len, 1, archive);
    }
    return sourceBuf;
}

#ifdef KISAK_MP
static void Scr_ApplyIW3CampaignSpawnerPatch(const char *filename, char *&source);
#endif

char *__cdecl Scr_ReadFile_LoadObj(const char *filename, char *extFilename, const char *codePos, bool archive)
{
    int len; // [esp+0h] [ebp-Ch]
    int f; // [esp+4h] [ebp-8h] BYREF
    char *sourceBuf; // [esp+8h] [ebp-4h]

    len = FS_FOpenFileByMode(extFilename, &f, FS_READ);
    if (len >= 0)
    {
        g_loadedImpureScript = 1;
        sourceBuf = (char*)Hunk_AllocateTempMemoryHigh(len + 1, "Scr_ReadFile");
        FS_Read((unsigned char*)sourceBuf, len, f);
        sourceBuf[len] = 0;
        if (!_stricmp(extFilename, "animscripts/utility.gsc"))
        {
            char prefix[3 * 16 + 1] = {};
            for (int i = 0; i < 16 && i < len; ++i)
                sprintf_s(prefix + i * 3, sizeof(prefix) - i * 3, "%02X ", static_cast<unsigned char>(sourceBuf[i]));
            Com_Printf(CON_CHANNEL_PARSERSCRIPT,
                "Script loose-file probe: name=%s len=%d prefix=%s\n", extFilename, len, prefix);
        }
        FS_FCloseFile(f);
#ifdef KISAK_MP
        Scr_ApplyIW3CampaignSpawnerPatch(extFilename, sourceBuf);
        len = static_cast<int>(strlen(sourceBuf));
#endif
        Scr_AddSourceBufferInternal(extFilename, codePos, sourceBuf, len, 1, archive);
        return sourceBuf;
    }
    else
    {
        Scr_AddSourceBufferInternal(extFilename, codePos, 0, -1, 1, archive);
        return 0;
    }
}

bool Scr_IsT4CoopScriptSource(const char *filename)
{
    return filename && DB_IsT4CoopSession() && (!_strnicmp(filename, "maps/", 5)
        || !_strnicmp(filename, "common_scripts/", 15) || !_strnicmp(filename, "animscripts/", 12)
        || !_strnicmp(filename, "aitype/", 7) || !_strnicmp(filename, "character/", 10)
        || !_strnicmp(filename, "mptype/", 7)
        || !_strnicmp(filename, "xmodelalias/", 12)
        || !_stricmp(filename, "codescripts/character.gsc")
        || !_stricmp(filename, "codescripts/delete.gsc")
        || !_stricmp(filename, "codescripts/struct.gsc"));
}

// T4SP Bot Warfare is an optional T4 co-op script package kept alongside the
// active game mod under the runtime home directory. It is read directly from
// its own folder below; it is not part of fs_game and must not override the
// unrelated IW3 Bot Warfare or ordinary WaW scripts.
static bool Scr_IsT4BotWarfareScriptSource(const char *filename)
{
    return filename && ( !_strnicmp(filename, "maps/bots/", 10)
        || !_stricmp(filename, "scripts/sp/bots.gsc")
        || !_stricmp(filename, "scripts/sp/bots_debug.gsc")
        || !_stricmp(filename, "scripts/sp/bots_adapter_pt4.gsc") );
}

// Campaign Bot Warfare has its own source folder under the campaign co-op
// mod. Keep these scripts separate from both the IW3 MP and T4SP packages.
static bool Scr_IsIW3CampaignBotWarfareScriptSource(const char *filename)
{
	return filename && (!_stricmp(filename, "scripts/sp/iw3_campaign_bot_warfare.gsc")
		|| !_stricmp(filename, "scripts/sp/iw3_campaign_bot_internal.gsc")
		|| !_strnicmp(filename, "maps/mp/bots/", 13));
}

static bool Scr_ReadIW3CampaignBotWarfareScript(const char *filename, std::string &contents, std::string &source)
{
    if (!filename || !fs_homepath || !fs_homepath->current.string || !*fs_homepath->current.string)
        return false;

    char osPath[MAX_OSPATH];
    FS_BuildOSPath(fs_homepath->current.string, "mods/iw3_campaign_coop", filename, osPath);
    std::ifstream input(osPath, std::ios::binary);
    if (!input)
    {
        Com_PrintWarning(CON_CHANNEL_PARSERSCRIPT, "IW3 campaign Bot Warfare source file not found at: %s\n", osPath);
        return false;
    }

    contents.assign(std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>());
    source = osPath;
    return true;
}

static bool Scr_ReadT4BotWarfareScript(const char *filename, std::string &contents, std::string &source)
{
    if (!filename || !fs_homepath || !fs_homepath->current.string || !*fs_homepath->current.string)
        return false;

    char osPath[MAX_OSPATH];
    // fs_homepath is already the active runtime's MP home directory.
    FS_BuildOSPath(fs_homepath->current.string, "mods/t4sp_bot_warfare_kisak", filename, osPath);
    std::ifstream input(osPath, std::ios::binary);
    if (!input)
    {
        if (!_stricmp(filename, "scripts/sp/bots.gsc") || !_stricmp(filename, "scripts/sp/bots_adapter_pt4.gsc"))
            Com_PrintWarning(CON_CHANNEL_PARSERSCRIPT, "T4SP Bot Warfare source file not found at: %s\n", osPath);
        return false;
    }

    contents.assign(std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>());
    source = osPath;
    return true;
}

static bool Scr_IsPlaintextScriptSource(int file, uint32_t length)
{
    bool valid = true;
    uint32_t remaining = length;
    unsigned char buffer[4096];
    while (remaining && valid)
    {
        const uint32_t chunkSize = std::min<uint32_t>(remaining, sizeof(buffer));
        if (FS_Read(buffer, chunkSize, file) != chunkSize)
        {
            valid = false;
            break;
        }
        for (uint32_t i = 0; i < chunkSize; ++i)
        {
            const unsigned char byte = buffer[i];
            if (!byte || (byte < 0x20 && byte != '\t' && byte != '\n' && byte != '\r' && byte != '\f')
                || byte == 0x7f)
            {
                valid = false;
                break;
            }
        }
        remaining -= chunkSize;
    }
    return valid && length > 0;
}

static bool Scr_IsPlaintextLooseScriptSource(const char *filename)
{
    int file = 0;
    const uint32_t length = FS_FOpenFileRead(filename, &file);
    if (length & 0x80000000)
        return false;
    const bool valid = Scr_IsPlaintextScriptSource(file, length);
    FS_FCloseFile(file);
    return valid;
}

#ifdef KISAK_MP
namespace
{
    struct IW4ScriptToken
    {
        std::string_view text;
        size_t offset;
        size_t closingToken = std::string_view::npos;
    };

    bool IW4ScriptIdentifier(char ch)
    {
        return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z')
            || (ch >= '0' && ch <= '9') || ch == '_';
    }

    std::vector<IW4ScriptToken> IW4ScriptTokenize(std::string_view source)
    {
        std::vector<IW4ScriptToken> tokens;
        std::vector<size_t> delimiters;
        for (size_t pos = 0; pos < source.size();)
        {
            const size_t start = pos++;
            const char ch = source[start];
            if (ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n' || ch == '\f')
                continue;
            if (source.substr(start, 2) == "//")
            {
                const size_t end = source.find('\n', pos + 1);
                pos = end == std::string_view::npos ? source.size() : end;
                continue;
            }
            if (source.substr(start, 2) == "/*")
            {
                const size_t end = source.find("*/", pos + 1);
                pos = end == std::string_view::npos ? source.size() : end + 2;
                continue;
            }
            if (ch == '"')
            {
                while (pos < source.size())
                {
                    const char next = source[pos++];
                    if (next == '"')
                        break;
                    if (next == '\\' && pos < source.size())
                        ++pos;
                }
            }
            else if (IW4ScriptIdentifier(ch))
            {
                while (pos < source.size() && IW4ScriptIdentifier(source[pos]))
                    ++pos;
            }
            else if (ch == '(' || ch == '[' || ch == '{')
                delimiters.push_back(tokens.size());
            else if ((ch == ')' || ch == ']' || ch == '}') && !delimiters.empty())
            {
                auto &open = tokens[delimiters.back()];
                if ((open.text == "(" && ch == ')') || (open.text == "[" && ch == ']')
                    || (open.text == "{" && ch == '}'))
                {
                    open.closingToken = tokens.size();
                    delimiters.pop_back();
                }
            }
            tokens.push_back({source.substr(start, pos - start), start});
        }
        return tokens;
    }

    size_t IW4ScriptLowerThisThread(std::string &source)
    {
        const auto tokens = IW4ScriptTokenize(source);
        std::vector<size_t> offsets;
        for (const IW4ScriptToken &token : tokens)
        {
            if (token.text == "thisthread")
                offsets.push_back(token.offset);
        }

        constexpr char replacement[] = "__jsg_iw4_get_thisthread()";
        for (auto offset = offsets.rbegin(); offset != offsets.rend(); ++offset)
            source.replace(*offset, sizeof("thisthread") - 1, replacement);
        return offsets.size();
    }

    bool IW4ScriptIsDecimalInteger(std::string_view text)
    {
        return !text.empty() && std::all_of(text.begin(), text.end(), [](char ch)
        {
            return ch >= '0' && ch <= '9';
        });
    }

    bool IW4ScriptIsHexInteger(std::string_view text)
    {
        return text.size() > 2 && text[0] == '0' && (text[1] == 'x' || text[1] == 'X')
            && std::all_of(text.begin() + 2, text.end(), [](char ch)
        {
            return (ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f') || (ch >= 'A' && ch <= 'F');
        });
    }

    bool IW4ScriptParseConstantNumber(const std::vector<IW4ScriptToken> &tokens, size_t &token)
    {
        if (token >= tokens.size())
            return false;

        if (tokens[token].text == ".")
        {
            if (token + 1 >= tokens.size() || !IW4ScriptIsDecimalInteger(tokens[token + 1].text))
                return false;
            token += 2;
            return true;
        }

        if (!IW4ScriptIsDecimalInteger(tokens[token].text) && !IW4ScriptIsHexInteger(tokens[token].text))
            return false;
        const bool decimalInteger = IW4ScriptIsDecimalInteger(tokens[token].text);
        ++token;
        if (decimalInteger && token + 1 < tokens.size() && tokens[token].text == "."
            && IW4ScriptIsDecimalInteger(tokens[token + 1].text))
            token += 2;
        return true;
    }

    bool IW4ScriptParseConstantExpression(const std::vector<IW4ScriptToken> &tokens, size_t &token);

    bool IW4ScriptParseConstantPrimary(const std::vector<IW4ScriptToken> &tokens, size_t &token)
    {
        if (token < tokens.size() && tokens[token].text == "(")
        {
            ++token;
            if (!IW4ScriptParseConstantExpression(tokens, token))
                return false;

            // IW4 uses parenthesized three-component vector literals in
            // file-scope constants, for example (0.55, 1, 0.55). The scalar
            // expression parser naturally stops at each comma; consume the
            // remaining two constant components here while retaining the
            // original literal text for substitution into script code.
            if (token < tokens.size() && tokens[token].text == ",")
            {
                ++token;
                if (!IW4ScriptParseConstantExpression(tokens, token)
                    || token >= tokens.size() || tokens[token].text != ",")
                    return false;
                ++token;
                if (!IW4ScriptParseConstantExpression(tokens, token))
                    return false;
            }

            if (token >= tokens.size() || tokens[token].text != ")")
                return false;
            ++token;
            return true;
        }
        return IW4ScriptParseConstantNumber(tokens, token);
    }

    bool IW4ScriptParseConstantUnary(const std::vector<IW4ScriptToken> &tokens, size_t &token)
    {
        if (token < tokens.size() && (tokens[token].text == "+" || tokens[token].text == "-"))
        {
            ++token;
            return IW4ScriptParseConstantUnary(tokens, token);
        }
        return IW4ScriptParseConstantPrimary(tokens, token);
    }

    bool IW4ScriptParseConstantTerm(const std::vector<IW4ScriptToken> &tokens, size_t &token)
    {
        if (!IW4ScriptParseConstantUnary(tokens, token))
            return false;
        while (token < tokens.size() && (tokens[token].text == "*" || tokens[token].text == "/"
            || tokens[token].text == "%"))
        {
            ++token;
            if (!IW4ScriptParseConstantUnary(tokens, token))
                return false;
        }
        return true;
    }

    bool IW4ScriptParseConstantExpression(const std::vector<IW4ScriptToken> &tokens, size_t &token)
    {
        if (!IW4ScriptParseConstantTerm(tokens, token))
            return false;
        while (token < tokens.size() && (tokens[token].text == "+" || tokens[token].text == "-"))
        {
            ++token;
            if (!IW4ScriptParseConstantTerm(tokens, token))
                return false;
        }
        return true;
    }

    size_t IW4ScriptLowerFileScopeLiteralConstants(std::string &source)
    {
        const auto tokens = IW4ScriptTokenize(source);
        struct Definition
        {
            size_t nameToken;
            size_t semicolonToken;
            std::string name;
            std::string value;
        };
        struct Edit
        {
            size_t begin;
            size_t end;
            std::string replacement;
        };

        std::vector<Definition> definitions;
        size_t braceDepth = 0;
        for (size_t token = 0; token + 2 < tokens.size(); ++token)
        {
            if (tokens[token].text == "}")
            {
                if (braceDepth)
                    --braceDepth;
                continue;
            }
            if (!braceDepth && tokens[token].text.size()
                && (tokens[token].text.front() == '_' || (tokens[token].text.front() >= 'A' && tokens[token].text.front() <= 'Z')
                    || (tokens[token].text.front() >= 'a' && tokens[token].text.front() <= 'z'))
                && tokens[token + 1].text == "=")
            {
                size_t valueToken = token + 2;
                std::string value;
                size_t valueEndToken = valueToken;
                if (tokens[valueToken].text == "true" || tokens[valueToken].text == "false"
                    || tokens[valueToken].text == "undefined"
                    || (tokens[valueToken].text.size() >= 2 && tokens[valueToken].text.front() == '"'
                        && tokens[valueToken].text.back() == '"'))
                {
                    value.assign(tokens[valueToken].text);
                }
                else
                {
                    const size_t expressionFirstToken = valueToken;
                    size_t expressionEndToken = expressionFirstToken;
                    if (!IW4ScriptParseConstantExpression(tokens, expressionEndToken)
                        || expressionEndToken == expressionFirstToken || expressionEndToken >= tokens.size()
                        || tokens[expressionEndToken].text != ";")
                        continue;

                    valueEndToken = expressionEndToken - 1;
                    for (size_t expressionToken = expressionFirstToken; expressionToken < expressionEndToken; ++expressionToken)
                        value.append(tokens[expressionToken].text);
                }
                const size_t semicolonToken = valueEndToken + 1;
                if (semicolonToken < tokens.size() && tokens[semicolonToken].text == ";")
                {
                    const std::string name(tokens[token].text);
                    const auto duplicate = std::find_if(definitions.begin(), definitions.end(), [&](const Definition &item)
                    {
                        return item.name == name;
                    });
                    if (duplicate == definitions.end())
                        definitions.push_back({token, semicolonToken, name, value});
                    else if (duplicate->value != value)
                        duplicate->semicolonToken = std::string_view::npos;
                    token = semicolonToken;
                    continue;
                }
            }
            if (tokens[token].text == "{")
                ++braceDepth;
        }

        std::vector<Edit> edits;
        size_t loweredCount = 0;
        for (const auto &definition : definitions)
        {
            if (definition.semicolonToken == std::string_view::npos)
                continue;

            bool mutated = false;
            for (size_t token = 0; token + 1 < tokens.size(); ++token)
            {
                if (token == definition.nameToken || tokens[token].text != definition.name
                    || (token > 0 && tokens[token - 1].text == "."))
                    continue;
                if (tokens[token + 1].text == "=" || tokens[token + 1].text == "+="
                    || tokens[token + 1].text == "-=" || tokens[token + 1].text == "++"
                    || tokens[token + 1].text == "--")
                {
                    mutated = true;
                    break;
                }
            }
            if (mutated)
                continue;
            ++loweredCount;

            const size_t declarationBegin = tokens[definition.nameToken].offset;
            const size_t declarationEnd = tokens[definition.semicolonToken].offset + tokens[definition.semicolonToken].text.size();
            std::string blank(source, declarationBegin, declarationEnd - declarationBegin);
            for (char &ch : blank)
            {
                if (ch != '\r' && ch != '\n')
                    ch = ' ';
            }
            edits.push_back({declarationBegin, declarationEnd, std::move(blank)});

            for (size_t token = 0; token < tokens.size(); ++token)
            {
                if (token == definition.nameToken || tokens[token].text != definition.name
                    || (token > 0 && (tokens[token - 1].text == "." || tokens[token - 1].text == "::")))
                    continue;
                if (tokens[token].offset >= declarationBegin && tokens[token].offset < declarationEnd)
                    continue;
                std::string replacement = definition.value;
                if (replacement.size() < tokens[token].text.size())
                    replacement.append(tokens[token].text.size() - replacement.size(), ' ');
                edits.push_back({tokens[token].offset, tokens[token].offset + tokens[token].text.size(), std::move(replacement)});
            }
        }

        std::sort(edits.begin(), edits.end(), [](const Edit &left, const Edit &right)
        {
            return left.begin > right.begin;
        });
        for (const auto &edit : edits)
            source.replace(edit.begin, edit.end - edit.begin, edit.replacement);
        return loweredCount;
    }

    // Locate the complete body of a loop, including an unbraced nested
    // statement and any else clause associated with it.
    size_t IW4ScriptStatementEnd(const std::vector<IW4ScriptToken> &tokens, size_t first, unsigned depth = 0)
    {
        constexpr size_t invalid = std::string_view::npos;
        if (first >= tokens.size() || depth == 128)
            return invalid;
        const auto &start = tokens[first];
        if (start.text == "{")
            return start.closingToken;
        if (start.text == "if" || start.text == "for" || start.text == "foreach"
            || start.text == "while" || start.text == "switch")
        {
            if (first + 1 >= tokens.size() || tokens[first + 1].text != "(")
                return invalid;
            const size_t close = tokens[first + 1].closingToken;
            if (close == invalid)
                return invalid;
            const size_t end = IW4ScriptStatementEnd(tokens, close + 1, depth + 1);
            if (start.text == "if" && end != invalid && end + 1 < tokens.size()
                && tokens[end + 1].text == "else")
                return IW4ScriptStatementEnd(tokens, end + 2, depth + 1);
            return end;
        }
        for (size_t token = first; token < tokens.size(); ++token)
        {
            if (tokens[token].text == ";")
                return token;
            if (tokens[token].text == "}" || tokens[token].text == "{")
                break;
            if (tokens[token].closingToken != invalid)
                token = tokens[token].closingToken;
        }
        return invalid;
    }

    void IW4ScriptLowerForeach(std::string &source)
    {
        if (source.find("foreach") == std::string::npos)
            return;
        const auto tokens = IW4ScriptTokenize(source);
        std::string prefix = "_jsg_foreach_";
        while (std::any_of(tokens.begin(), tokens.end(), [&](const IW4ScriptToken &token)
        {
            return token.text.size() >= prefix.size() && !I_strnicmp(token.text.data(), prefix.c_str(), prefix.size());
        }))
            prefix += '_';

        struct Edit
        {
            size_t begin, end;
            size_t loopOffset;
            std::string replacement;
        };
        std::vector<Edit> edits;
        for (size_t token = 0; token + 4 < tokens.size(); ++token)
        {
            if (tokens[token].text != "foreach" || tokens[token + 1].text != "(")
                continue;
            const size_t close = tokens[token + 1].closingToken;
            if (close == std::string_view::npos)
                continue;
            size_t valueToken = token + 2;
            std::string_view key;
            if (tokens[valueToken + 1].text == ",")
            {
                key = tokens[valueToken].text;
                valueToken += 2;
            }
            const size_t expression = valueToken + 2;
            if (expression >= close || tokens[valueToken + 1].text != "in")
                continue;
            const size_t body = IW4ScriptStatementEnd(tokens, close + 1);
            if (body == std::string_view::npos)
                continue;

            const size_t startOffset = tokens[token].offset;
            const size_t expressionOffset = tokens[expression].offset;
            const size_t closeOffset = tokens[close].offset;
            const size_t bodyEndOffset = tokens[body].offset + tokens[body].text.size();
            const std::string serial = std::to_string(token);
            const std::string array = prefix + "array" + serial;
            const std::string iterator = prefix + "key" + serial;

            // IW4 key iterators visit the live array in sibling order. Keep
            // the container expression single-evaluation and the iterator
            // distinct from the script's optional user-visible key variable.
            std::string header = "{ " + array + " = ";
            header.append(std::count(source.begin() + startOffset, source.begin() + expressionOffset, '\n'), '\n');
            header.append(source, expressionOffset, closeOffset - expressionOffset);
            header += "; for (" + iterator + " = getfirstarraykey(" + array + "); isdefined(" + iterator
                + "); " + iterator + " = getnextarraykey(" + array + ", " + iterator + ")) { ";
            header += std::string(tokens[valueToken].text) + " = " + array + '[' + iterator + "]; ";
            if (!key.empty())
                header += std::string(key) + " = " + iterator + "; ";
            edits.push_back({startOffset, closeOffset + 1, startOffset, std::move(header)});
            edits.push_back({bodyEndOffset, bodyEndOffset, startOffset,
                " } " + array + " = undefined; " + iterator + " = undefined; }"});
        }
        std::sort(edits.begin(), edits.end(), [](const Edit &left, const Edit &right)
        {
            if (left.begin != right.begin)
                return left.begin < right.begin;
            if (left.end != right.end)
                return left.end < right.end;
            return left.loopOffset > right.loopOffset;
        });
        std::string result;
        size_t copied = 0;
        for (const auto &edit : edits)
        {
            result.append(source, copied, edit.begin - copied);
            result += edit.replacement;
            copied = edit.end;
        }
        if (copied)
        {
            result.append(source, copied);
            source = std::move(result);
        }
    }

    void IW4ScriptLowerDynamicCalls(std::string &source)
    {
        const auto tokens = IW4ScriptTokenize(source);
        std::vector<size_t> callOffsets;
        for (size_t token = 0; token + 2 < tokens.size(); ++token)
        {
            if (tokens[token].text != "call" || tokens[token + 1].text != "["
                || tokens[token + 2].text != "[")
                continue;

            // IW4 spells a function-pointer invocation as "call [[...]]".
            // CoD4's equivalent AST already compiles the pointer expression
            // directly, with a preceding object supplying method-call context.
            callOffsets.push_back(tokens[token].offset);
        }
        for (auto offset = callOffsets.rbegin(); offset != callOffsets.rend(); ++offset)
            source.erase(*offset, 4);
    }
}
#endif

char *__cdecl Scr_ReadFile(const char *filename, char *extFilename, const char *codePos, bool archive)
{
    int file; // [esp+24h] [ebp-4h] BYREF

#ifdef KISAK_MP
#if defined(KISAK_UNIFIED_T5_PROVIDER)
    const bool nativeScript=T5NativeScript::IsNative(extFilename);
    const bool nativeTree=T5NativeScript::compileDepth && !filename &&
        !strncmp(extFilename,"animtrees/",10);
    if(nativeScript || nativeTree)
    {
        const auto world=T5GameplaySession::Snapshot();
        if(!world) Com_Error(ERR_DROP,"T5 native script requested without a T5 world");
        const char *path=nativeScript ? extFilename+T5NativeScript::prefix.size() : extFilename;
        std::string contents,error;
        if(!world->ReadScript(path,contents,error))
            Com_Error(ERR_DROP,"T5 native script %s: %s",path,error.c_str());
        if(nativeScript)
        {
            if(T5NativeScript::selectFxPrecache && !strcmp(path,"maps/mp/mp_nuked_fx.gsc"))
            {
                size_t removed=0;
                if(!T5NativeScript::SelectFunction(contents,T5NativeScript::fxPrecacheEntry,removed))
                    Com_Error(ERR_DROP,"Cannot select T5 Nuketown FX precache entry");
                Com_Printf(CON_CHANNEL_PARSERSCRIPT,"T5 FX precache entry selected; other exports omitted=%zu.\n",removed);
            }
            if(!strcmp(path,"maps/mp/mp_nuked_fx.gsc") || !strcmp(path,"maps/mp/createfx/mp_nuked_fx.gsc"))
            {
                const size_t removed=T5NativeScript::RemoveUnusedImports(contents,[&](const std::string &name,std::string &body) {
                    std::string readError; return world->ReadScript(name,body,readError);
                });
                Com_Printf(CON_CHANNEL_PARSERSCRIPT,"T5 native FX %s: verified unused imports removed=%zu.\n",path,removed);
            }
            contents=T5NativeScript::NamespaceSource(contents);
        }
        auto *buffer=static_cast<char *>(Hunk_AllocateTempMemoryHigh(static_cast<int>(contents.size())+1,"T5 native script"));
        std::memcpy(buffer,contents.c_str(),contents.size()+1);
        Scr_AddSourceBufferInternal(extFilename,codePos,buffer,static_cast<int>(contents.size()),1,archive);
        return buffer;
    }
#endif
    if (JSG_T5IsGameplayWorld())
    {
        // T5 selects the base-game filesystem for its support zone. Read only
        // these JSG-owned compatibility scripts from the isolated mod home.
        static const char *const staged[]={
            "maps/mp/jsg_t5_nuked.gsc", "maps/mp/_utility.gsc",
            "maps/mp/gametypes/_hud_util.gsc", "maps/mp/gametypes/_globallogic.gsc",
            "maps/mp/gametypes/_hud_message.gsc", "maps/mp/gametypes/_damagefeedback.gsc",
            "maps/mp/gametypes/_rank.gsc", "maps/mp/gametypes/_class.gsc"
        };
        for (const char *name:staged)
        {
            if (_stricmp(name,extFilename)) continue;
            char path[MAX_OSPATH];
            FS_BuildOSPath(fs_homepath->current.string,"mods/iw3_bot_warfare_kisak",extFilename,path);
            std::ifstream input(path,std::ios::binary);
            if (!input) Com_Error(ERR_DROP,"T5 JSG script missing: %s",path);
            std::string contents{std::istreambuf_iterator<char>(input),std::istreambuf_iterator<char>()};
            if (contents.empty() || contents.find('\0')!=std::string::npos || contents.size()>1048576)
                Com_Error(ERR_DROP,"Invalid T5 JSG script: %s",path);
            auto *buffer=static_cast<char *>(Hunk_AllocateTempMemoryHigh(static_cast<int>(contents.size())+1,"T5 JSG script"));
            std::memcpy(buffer,contents.c_str(),contents.size()+1);
            g_loadedImpureScript=true;
            Com_Printf(CON_CHANNEL_PARSERSCRIPT,"T5 JSG script source: %s (%u bytes).\n",extFilename,static_cast<unsigned>(contents.size()));
            Scr_AddSourceBufferInternal(extFilename,codePos,buffer,static_cast<int>(contents.size()),1,archive);
            return buffer;
        }
    }
    if (DB_IsIW4CampaignSession())
    {
        std::string contents;
        const char *source = nullptr;
        if (!DB_IW4OatReadRawFile(extFilename, contents, source))
        {
            Com_PrintError(CON_CHANNEL_PARSERSCRIPT, "IW4 campaign script missing from retail fastfiles: %s\n", extFilename);
            Scr_AddSourceBufferInternal(extFilename, codePos, nullptr, -1, 1, archive);
            return nullptr;
        }

        while (!contents.empty() && contents.back() == '\0')
            contents.pop_back();
        if (contents.empty() || contents.find('\0') != std::string::npos)
            Com_Error(ERR_DROP, "IW4 campaign script is not a valid text rawfile: %s", extFilename);

        if (filename)
        {
            IW4ScriptLowerDynamicCalls(contents);
            const size_t loweredThisThreads = IW4ScriptLowerThisThread(contents);
            if (loweredThisThreads)
                Com_Printf(CON_CHANNEL_PARSERSCRIPT, "IW4 campaign script lowered %u thisthread expressions: %s\n",
                    static_cast<unsigned>(loweredThisThreads), extFilename);
            size_t loweredConstants = 0;
            for (size_t pass = 0; ; ++pass)
            {
                const size_t loweredThisPass = IW4ScriptLowerFileScopeLiteralConstants(contents);
                loweredConstants += loweredThisPass;
                if (!loweredThisPass || pass >= 63)
                    break;
            }
            if (loweredConstants)
                Com_Printf(CON_CHANNEL_PARSERSCRIPT, "IW4 campaign script lowered %u file-scope literal constants: %s\n",
                    static_cast<unsigned>(loweredConstants), extFilename);
            IW4ScriptLowerForeach(contents);
        }
        const int length = static_cast<int>(contents.size());
        auto *buffer = static_cast<char *>(Hunk_AllocateTempMemoryHigh(length + 1, "IW4 campaign script"));
        std::memcpy(buffer, contents.c_str(), length + 1);
        Com_Printf(CON_CHANNEL_PARSERSCRIPT, "IW4 campaign script source: %s (%s, %d bytes)\n", extFilename, source, length);
        Scr_AddSourceBufferInternal(extFilename, codePos, buffer, length, 1, archive);
        return buffer;
    }
#endif

    // The retail map and its SP common scripts must win over CoD4 scripts
    // with the same names. Do not silently substitute an IW3 map script if
    // a required WaW dependency is absent from the retained fastfiles.
    bool useT4Source = Scr_IsT4CoopScriptSource(extFilename);
    const bool useIW3CampaignBotSource = Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname"))
        && Scr_IsIW3CampaignBotWarfareScriptSource(extFilename);
    if (useIW3CampaignBotSource)
    {
        std::string contents, source;
        if (!Scr_ReadIW3CampaignBotWarfareScript(extFilename, contents, source))
        {
            Scr_AddSourceBufferInternal(extFilename, codePos, nullptr, -1, 1, archive);
            return nullptr;
        }
        if (contents.find('\0') != std::string::npos)
            Com_Error(ERR_DROP, "IW3 campaign Bot Warfare script contains an unexpected embedded NUL: %s", extFilename);
        if (!_stricmp(extFilename, "scripts/sp/iw3_campaign_bot_warfare.gsc"))
        {
            const std::string participantLookup = "maps\\_load::iw3_campaign_get_participants()";
            size_t participantLookupCount = 0;
            for (size_t position = contents.find(participantLookup); position != std::string::npos;
                position = contents.find(participantLookup, position + strlen("get_players()")))
            {
                contents.replace(position, participantLookup.size(), "get_players()");
                ++participantLookupCount;
            }
            if (participantLookupCount != 6)
                Com_PrintWarning(CON_CHANNEL_PARSERSCRIPT,
                    "IW3 campaign Bot Warfare participant helper count changed: adapted %u of 6 calls in %s.\n",
                    static_cast<unsigned>(participantLookupCount), extFilename);
        }
        char *buffer = reinterpret_cast<char *>(Hunk_AllocateTempMemoryHigh(static_cast<int>(contents.size()) + 1, "IW3 campaign Bot Warfare script"));
        std::memcpy(buffer, contents.data(), contents.size());
        buffer[contents.size()] = '\0';
        Com_Printf(CON_CHANNEL_PARSERSCRIPT, "IW3 campaign Bot Warfare script source: %s (%u bytes)\n", source.c_str(), static_cast<unsigned>(contents.size()));
        Scr_AddSourceBufferInternal(extFilename, codePos, buffer, static_cast<int>(contents.size()), 1, archive);
        return buffer;
    }
#ifdef KISAK_MP
    useT4Source = useT4Source || Scr_IsT4AnimTreeSource(extFilename);
#endif
    useT4Source = useT4Source || (DB_IsT4CoopSession() && Scr_IsT4BotWarfareScriptSource(extFilename));
    if (useT4Source)
    {
        if (DB_IsT4CoopSession() && Scr_IsT4BotWarfareScriptSource(extFilename))
        {
            std::string botContents, botSource;
            if (Scr_ReadT4BotWarfareScript(extFilename, botContents, botSource))
            {
                if (botContents.find('\0') != std::string::npos)
                    Com_Error(ERR_DROP, "T4SP Bot Warfare script contains an unexpected embedded NUL: %s", extFilename);
                char *buffer = reinterpret_cast<char *>(Hunk_AllocateTempMemoryHigh(static_cast<int>(botContents.size()) + 1, "T4SP Bot Warfare script"));
                std::memcpy(buffer, botContents.data(), botContents.size());
                buffer[botContents.size()] = '\0';
                Com_Printf(CON_CHANNEL_PARSERSCRIPT, "T4SP Bot Warfare script source: %s (%u bytes)\n", botSource.c_str(), static_cast<unsigned>(botContents.size()));
                Scr_AddSourceBufferInternal(extFilename, codePos, buffer, static_cast<int>(botContents.size()), 1, archive);
                return buffer;
            }
        }

        std::string contents, source;
        if (!DB_T4OatReadRawFile(extFilename, contents, source))
        {
            Com_PrintError(CON_CHANNEL_PARSERSCRIPT, "T4 co-op script missing from original fastfiles: %s\n", extFilename);
            Scr_AddSourceBufferInternal(extFilename, codePos, nullptr, -1, 1, archive);
            return nullptr;
        }
        while (!contents.empty() && contents.back() == '\0') contents.pop_back();
        if (contents.find('\0') != std::string::npos)
            Com_Error(ERR_DROP, "T4 co-op script contains an unexpected embedded NUL: %s", extFilename);
        char *buffer = reinterpret_cast<char *>(Hunk_AllocateTempMemoryHigh(static_cast<int>(contents.size()) + 1, "T4 co-op script"));
        std::memcpy(buffer, contents.data(), contents.size());
        buffer[contents.size()] = '\0';
        Com_Printf(CON_CHANNEL_PARSERSCRIPT, "T4 co-op script source: %s (%s, %u bytes)\n", extFilename, source.c_str(), static_cast<unsigned>(contents.size()));
        Scr_AddSourceBufferInternal(extFilename, codePos, buffer, static_cast<int>(contents.size()), 1, archive);
        return buffer;
    }

    if (fs_gameDirVar->current.string[0])
    {
        // Script overrides may come from the active mod directory or its IWDs.
        // Do not let the broader FS search expose the install's devraw/raw trees
        // as gameplay source unless the candidate is readable GSC text; raw
        // directories can contain packaged binary copies of fastfile assets.
        const uint32_t modLength = FS_FOpenFileReadFromGameDirectory(
            fs_gameDirVar->current.string, extFilename, &file);
        if (!(modLength & 0x80000000))
        {
            const bool validModScript = Scr_IsPlaintextScriptSource(file, modLength);
            FS_FCloseFile(file);
            if (validModScript)
                return Scr_ReadFile_LoadObj(filename, extFilename, codePos, archive);
        }
        else if (Scr_IsPlaintextLooseScriptSource(extFilename))
        {
            return Scr_ReadFile_LoadObj(filename, extFilename, codePos, archive);
        }

        if (!_stricmp(extFilename, "animscripts/utility.gsc"))
            Com_Printf(CON_CHANNEL_PARSERSCRIPT, "Script source route: fastfile (fs_game=%s)\n", fs_gameDirVar->current.string);
        return Scr_ReadFile_FastFile(filename, extFilename, codePos, archive);
    }
    else if (IsFastFileLoad())
    {
        return Scr_ReadFile_FastFile(filename, extFilename, codePos, archive);
    }
    else
    {
        return Scr_ReadFile_LoadObj(filename, extFilename, codePos, archive);
    }
}

#ifdef KISAK_MP
// Patch the two checked branches of the retail one-shot worker at compile time.
static char *Scr_PatchIW3CampaignSpawner(const char *source)
{
    std::string script(source);
    const auto header = script.find("trigger_spawner_spawns_guys()");
    const auto start = header == std::string::npos ? header : script.find('{', header);
    const auto end = start == std::string::npos ? start : script.find("\n}", start);
    if (end == std::string::npos)
        return nullptr;

    std::string worker = script.substr(start, end - start);
    const auto withFlag = worker.find("self doSpawn( true )");
    const auto defaultCall = worker.find("self doSpawn()");
    if (withFlag == std::string::npos || defaultCall == std::string::npos)
        return nullptr;
    worker.replace(withFlag, sizeof("self doSpawn( true )") - 1, "self jsg_retry_checked_spawn( true )");
    worker.replace(worker.find("self doSpawn()"), sizeof("self doSpawn()") - 1, "self jsg_retry_checked_spawn( false )");
    script.replace(start, end - start, worker);
    const auto groupInit = script.find("level._ai_group[ aigroup ].spawners = [];");
    if (groupInit == std::string::npos)
        return nullptr;
    script.insert(groupInit + sizeof("level._ai_group[ aigroup ].spawners = [];") - 1,
        "\n\tlevel._ai_group[ aigroup ].spawnreport_name = aigroup;"
        "\n\tcampaignSpawnGroupState( aigroup, 0, 0 );");

    const char *groupChanges[] = {
        "tracker.spawnercount++ ;", "tracker.spawnercount -- ;",
        "tracker.aicount++ ;", "tracker.aicount -- ;"
    };
    const std::string reportGroup =
        "\n\tcampaignSpawnGroupState( tracker.spawnreport_name, tracker.spawnercount, tracker.aicount );";
    for (const char *change : groupChanges)
    {
        const auto length = strlen(change);
        for (size_t pos = script.find(change); pos != std::string::npos; pos = script.find(change, pos))
        {
            pos += length;
            script.insert(pos, reportGroup);
            pos += reportGroup.size();
        }
    }

    // These are shared encounter-presence and reinforcement-kill predicates.
    // Keep the campaign's story-player references in the rest of the script.
    const auto replacePredicate = [&script](const char *oldText, const char *newText)
    {
        const auto length = strlen(oldText);
        for (size_t pos = script.find(oldText); pos != std::string::npos; pos = script.find(oldText, pos + strlen(newText)))
            script.replace(pos, length, newText);
    };
    replacePredicate("level.player isTouching( trigger )", "jsg_spawn_participant_touching( trigger )");
    replacePredicate("isalive( other ) && other == level.player", "jsg_is_spawn_participant( other )");
    replacePredicate("if ( attacker == level.player )", "if ( jsg_is_spawn_participant( attacker ) )");
    replacePredicate("distance( attacker.origin, level.player.origin ) < 200", "jsg_spawn_participant_near( attacker.origin, 200 )");
    replacePredicate("distance( guy.origin, level.player.origin ) < 200", "jsg_spawn_participant_near( guy.origin, 200 )");
    replacePredicate("return bulletTracePassed( level.player geteye(), guy geteye(), false, undefined );",
        "return jsg_spawn_participant_sees( guy );");

    script += R"GSC(

jsg_spawn_participant_touching( trigger )
{
    players = campaignSpawnParticipants();
    for ( i = 0; i < players.size; i++ )
        if ( players[i] isTouching( trigger ) )
            return true;
    return false;
}

jsg_is_spawn_participant( ent )
{
    if ( !isdefined( ent ) )
        return false;
    players = campaignSpawnParticipants();
    for ( i = 0; i < players.size; i++ )
        if ( players[i] == ent )
            return true;
    return false;
}

jsg_spawn_participant_near( origin, radius )
{
    players = campaignSpawnParticipants();
    for ( i = 0; i < players.size; i++ )
        if ( distance( players[i].origin, origin ) < radius )
            return true;
    return false;
}

jsg_spawn_participant_sees( guy )
{
    players = campaignSpawnParticipants();
    for ( i = 0; i < players.size; i++ )
        if ( bulletTracePassed( players[i] geteye(), guy geteye(), false, undefined ) )
            return true;
    return false;
}

jsg_cancel_spawn_test()
{
    self.count = 0;
    self notify( "emptied spawner" );
}

jsg_retry_checked_spawn( noenemyinfo )
{
    if ( !self campaignSpawnSetPending( true ) )
        return;

    soldier = undefined;
    while ( self.count )
    {
        if ( noenemyinfo )
            soldier = self doSpawn( true );
        else
            soldier = self doSpawn();

        if ( isdefined( soldier ) || !self campaignSpawnShouldRetry() )
            break;
        wait( 0.25 );
    }

    self campaignSpawnSetPending( false );
    return soldier;
}
)GSC";
    auto *buffer = reinterpret_cast<char *>(Hunk_AllocateTempMemoryHigh(
        static_cast<int>(script.size()) + 1, "IW3 campaign spawner script"));
    std::memcpy(buffer, script.c_str(), script.size() + 1);
    return buffer;
}

static bool Scr_PatchIW3CampaignFlagTriggerFunction(std::string &script, const char *functionName)
{
    const auto header = script.find(functionName);
    const auto start = header == std::string::npos ? header : script.find('{', header);
    const auto end = start == std::string::npos ? start : script.find("\n}", start);
    if (end == std::string::npos)
        return false;

    std::string worker = script.substr(start, end - start);
    const char *wait = "trigger waittill( \"trigger\" );";
    const auto waitPos = worker.find(wait);
    if (waitPos == std::string::npos || worker.find(wait, waitPos + strlen(wait)) != std::string::npos)
        return false;

    worker.replace(waitPos, strlen(wait),
        "trigger waittill( \"trigger\", other );\n"
        "\t\tif ( !jsg_campaign_flag_trigger_accepts( trigger, other ) )\n"
        "\t\t\tcontinue;");
    script.replace(start, end - start, worker);
    return true;
}

static char *Scr_PatchIW3CampaignLoad(const char *source)
{
    std::string script(source);
    if (!Scr_PatchIW3CampaignFlagTriggerFunction(script, "flag_set_trigger( trigger )")
        || !Scr_PatchIW3CampaignFlagTriggerFunction(script, "flag_unset_trigger( trigger )"))
        return nullptr;

    // Retail SP helper threads assert and then keep polling level.player,
    // even though trigger notifications already carry the touching entity.
    // Scope these shared helpers to that actual participant so a secondary
    // human can satisfy look-at, line-of-sight, hint and fog triggers without
    // changing the mission's stable level.player protagonist reference.
    const auto replaceOnce = [&script](const char *before, const char *after)
    {
        const auto first = script.find(before);
        if (first == std::string::npos || script.find(before, first + strlen(before)) != std::string::npos)
            return false;
        script.replace(first, strlen(before), after);
        return true;
    };
    const auto replaceInFunction = [&script](const char *functionName, const char *before, const char *after)
    {
        const auto header = script.find(functionName);
        const auto bodyStart = header == std::string::npos ? header : script.find('{', header);
        const auto bodyEnd = bodyStart == std::string::npos ? bodyStart : script.find("\n}", bodyStart);
        const auto first = bodyStart == std::string::npos ? bodyStart : script.find(before, bodyStart);
        if (bodyEnd == std::string::npos || first == std::string::npos || first >= bodyEnd
            || script.find(before, first + strlen(before)) < bodyEnd)
            return false;
        script.replace(first, strlen(before), after);
        return true;
    };
    if (!replaceInFunction("trigger_lookat_think( trigger, endOnFlag )",
            "assertEx( other == level.player, \"trigger_lookat currently only supports looking from the player\" );",
            "assertEx( iw3_campaign_is_participant( other ), \"trigger_lookat requires a campaign participant\" );")
        || !replaceInFunction("trigger_cansee( trigger )",
            "assertEx( other == level.player, \"trigger_cansee currently only supports looking from the player\" );",
            "assertEx( iw3_campaign_is_participant( other ), \"trigger_cansee requires a campaign participant\" );")
        || !replaceOnce("assertEx( other == level.player, \"Tried to do a trigger_hint on a non player entity\" );",
            "assertEx( iw3_campaign_is_participant( other ) && !other isbot(), \"trigger_hint requires a human campaign participant\" );")
        || !replaceOnce("assertEx( other == level.player, \"Non-player entity touched a trigger_fog.\" );",
            "assertEx( iw3_campaign_is_participant( other ), \"trigger_fog requires a campaign participant\" );"))
        return nullptr;

    if (!replaceInFunction("trigger_lookat_think( trigger, endOnFlag )",
            "while ( level.player istouching( trigger ) )",
            "while ( other istouching( trigger ) )")
        || !replaceInFunction("trigger_cansee( trigger )",
            "while ( level.player istouching( trigger ) )",
            "while ( other istouching( trigger ) )")
        || !replaceInFunction("trigger_lookat_think( trigger, endOnFlag )",
            "player_angles = level.player GetPlayerAngles();",
            "player_angles = other GetPlayerAngles();"))
        return nullptr;

    const std::string actualActivator =
        "\t\tif ( !jsg_campaign_flag_trigger_accepts( trigger, other ) )\n"
        "\t\t\tcontinue;";
    const std::string retainActivator = actualActivator +
        "\n\t\ttrigger.iw3CampaignLastActivator = other;";
    size_t activatorCount = 0;
    for (size_t pos = script.find(actualActivator); pos != std::string::npos;
        pos = script.find(actualActivator, pos + retainActivator.size()))
    {
        script.replace(pos, actualActivator.size(), retainActivator);
        ++activatorCount;
    }
    if (activatorCount != 2)
        return nullptr;

    script += R"GSC(

// Generic shared campaign flag triggers accept a currently connected player
// entity and retain the triggering participant in `other`. Killhouse training
// flags require a human action; Bot Warfare companions cannot perform them.
jsg_campaign_flag_trigger_accepts( trigger, other )
{
    if ( !isdefined( other ) )
        return false;

    participants = get_players();
    isParticipant = false;
    for ( i = 0; i < participants.size; i++ )
    {
        if ( participants[ i ] == other )
        {
            isParticipant = true;
            break;
        }
    }
    if ( !isParticipant )
        return false;

    // F.N.G. authored training requirements must be completed by a human,
    // but any connected human may initiate them. Bot Warfare companions can
    // still activate ordinary campaign encounters and environmental events.
    if ( level.script == "killhouse" && other isbot()
        && jsg_killhouse_human_only_flag( trigger ) )
        return false;
    return true;
}

jsg_killhouse_human_only_flag( trigger )
{
    if ( !isdefined( trigger.script_flag ) )
        return false;

    flagName = trigger.script_flag;
    return flagName == "at_ladder" || flagName == "at_top_of_ladder"
        || flagName == "on_ladder" || flagName == "sprint" || flagName == "at_finish"
        || flagName == "at_rifle_range" || flagName == "start_course"
        || flagName == "inside_firing_range" || flagName == "near_melee"
        || flagName == "obstacle_course_end" || flagName == "crawl_dialog"
        || flagName == "obstacleTraining_mantle2" || flagName == "obstacleTraining_crouch"
        || flagName == "near_grenade_area" || flagName == "near_car"
        || flagName == "open_ship_hanger" || flagName == "past_gaz";
}

// Match WaW's fresh get_players() snapshots: entries are connected gameplay
// entities, never a persistent cache of render clients or stale slot handles.
iw3_campaign_get_participants()
{
    return get_players();
}

// Find a human participant whose own live server state satisfies an authored
// shared F.N.G. inventory or equipment gate.
iw3_campaign_find_killhouse_human_weapon( weaponName, requireEquipped )
{
    participants = iw3_campaign_get_participants();
    for ( i = 0; i < participants.size; i++ )
    {
        participant = participants[ i ];
        if ( participant isbot() || !participant HasWeapon( weaponName ) )
            continue;
        if ( requireEquipped && participant getCurrentWeapon() != weaponName )
            continue;
        return participant;
    }
    return undefined;
}

iw3_campaign_find_killhouse_human_stock( weaponName, requiredStock )
{
    participants = iw3_campaign_get_participants();
    for ( i = 0; i < participants.size; i++ )
    {
        participant = participants[ i ];
        if ( participant isbot() )
            continue;
        if ( participant GetWeaponAmmoStock( weaponName ) >= requiredStock )
            return participant;
    }
    return undefined;
}

iw3_campaign_find_killhouse_human_clip( weaponName, requiredClip )
{
    participants = iw3_campaign_get_participants();
    for ( i = 0; i < participants.size; i++ )
    {
        participant = participants[ i ];
        if ( participant isbot() )
            continue;
        if ( participant GetWeaponAmmoClip( weaponName ) >= requiredClip )
            return participant;
    }
    return undefined;
}

iw3_campaign_is_participant( candidate )
{
    if ( !isdefined( candidate ) )
        return false;

    participants = iw3_campaign_get_participants();
    for ( i = 0; i < participants.size; i++ )
    {
        if ( participants[ i ] == candidate )
            return true;
    }
    return false;
}

// Return the human actually inside a campaign touch volume. Killhouse's
// reveal actor uses this rather than treating level.player as the only actor.
iw3_campaign_wait_for_human_touch( trigger )
{
    for ( ;; )
    {
        participants = get_players();
        for ( i = 0; i < participants.size; i++ )
        {
            participant = participants[ i ];
            if ( !participant isbot() && participant istouching( trigger ) )
            {
                trigger.iw3CampaignLastActivator = participant;
                return participant;
            }
        }
        wait( 0.1 );
    }
}

// Event ownership is synchronous, so simultaneous touches cannot create
// duplicate shared progression. The callback itself must not yield.
iw3_campaign_claim_shared_event( eventName )
{
    if ( !isdefined( eventName ) || eventName == "" )
        return false;
    if ( !isdefined( level.iw3CampaignSharedEvents ) )
        level.iw3CampaignSharedEvents = [];

    for ( i = 0; i < level.iw3CampaignSharedEvents.size; i++ )
    {
        if ( level.iw3CampaignSharedEvents[ i ] == eventName )
            return false;
    }

    level.iw3CampaignSharedEvents[ level.iw3CampaignSharedEvents.size ] = eventName;
    return true;
}

// Authored mission grants can opt into a one-shot party application. This
// executes the original callback synchronously once per fresh participant;
// physical pickups keep their original individual-player handlers.
iw3_campaign_apply_shared_inventory_once( eventName, callback, arg1, arg2, arg3 )
{
    participants = iw3_campaign_get_participants();
    if ( participants.size == 0 || !iw3_campaign_claim_shared_event( eventName ) )
        return false;

    for ( i = 0; i < participants.size; i++ )
    {
        participant = participants[ i ];
        if ( !isdefined( participant ) )
            continue;
        participant [[ callback ]]( arg1, arg2, arg3 );
    }
    return true;
}

// Retail maps/_loadout.gsc gives Killhouse's two grenade classes to
// level.player with zero stock. The co-op client lifecycle does not run that
// primary-only block for secondary human clients, so mirror that exact
// authored baseline to those humans once during the same loadout pass.
// Companions already receive it through Bot Warfare's authored adapter.
iw3_campaign_initialize_killhouse_secondary_humans()
{
    if ( level.script != "killhouse" )
        return;
    expectedHumans = getDvarInt( "iw3_campaign_expected_humans" );
    if ( expectedHumans < 1 )
        expectedHumans = 1;
    if ( !isdefined( level.iw3KillhouseAuthoredOffhands ) )
        level.iw3KillhouseAuthoredOffhands = [];
    initializedHumans = 0;
    while ( initializedHumans < expectedHumans - 1 )
    {
        participants = get_players();
        initializedHumans = 0;
        for ( i = 0; i < participants.size; i++ )
        {
            participant = participants[ i ];
            if ( participant == level.player || participant isbot()
                || participant.sessionstate != "playing" || !isAlive( participant ) )
                continue;
            initializedHumans++;
            participantNum = participant getEntityNumber();
            alreadyInitialized = false;
            for ( j = 0; j < level.iw3KillhouseAuthoredOffhands.size; j++ )
            {
                if ( level.iw3KillhouseAuthoredOffhands[ j ] == participantNum )
                {
                    alreadyInitialized = true;
                    break;
                }
            }
            if ( alreadyInitialized )
                continue;
            participant giveWeapon( "fraggrenade" );
            participant SetWeaponAmmoStock( "fraggrenade", 0 );
            participant SetWeaponAmmoClip( "fraggrenade", 0 );
            participant giveWeapon( "flash_grenade" );
            participant SetWeaponAmmoStock( "flash_grenade", 0 );
            participant SetWeaponAmmoClip( "flash_grenade", 0 );
            participant setOffhandSecondaryClass( "flash" );
            level.iw3KillhouseAuthoredOffhands[ level.iw3KillhouseAuthoredOffhands.size ] = participantNum;
            println( "F.N.G. authored zero-ammo grenade baseline initialized for secondary human " + participantNum + "." );
        }
        if ( initializedHumans < expectedHumans - 1 )
            wait( 0.1 );
    }
}
)GSC";

    auto *buffer = reinterpret_cast<char *>(Hunk_AllocateTempMemoryHigh(
        static_cast<int>(script.size()) + 1, "IW3 campaign shared flag trigger script"));
    std::memcpy(buffer, script.c_str(), script.size() + 1);
    return buffer;
}

static char *Scr_PatchIW3CampaignKillhouse(const char *source)
{
    std::string script(source);

    const auto replaceFunctionLoadout = [&script](
        const char *functionName, const char *eventName, const char *loadoutName,
        std::initializer_list<const char *> authoredStatements)
    {
        const auto header = script.find(functionName);
        const auto bodyStart = header == std::string::npos ? header : script.find('{', header);
        const auto bodyEnd = bodyStart == std::string::npos ? bodyStart : script.find("\n}", bodyStart);
        if (bodyEnd == std::string::npos)
        {
            Com_PrintWarning(CON_CHANNEL_SERVER,
                "Killhouse loadout patch boundary missing: %s.\n", functionName);
            return false;
        }

        const auto firstStatement = script.find(*authoredStatements.begin(), bodyStart);
        if (firstStatement == std::string::npos || firstStatement >= bodyEnd)
        {
            Com_PrintWarning(CON_CHANNEL_SERVER,
                "Killhouse loadout patch statement missing: %s.\n", functionName);
            return false;
        }
        auto lastStatement = firstStatement;
        for (auto statement = authoredStatements.begin(); statement != authoredStatements.end(); ++statement)
        {
            const auto position = statement == authoredStatements.begin()
                ? firstStatement : script.find(*statement, lastStatement + strlen(*(statement - 1)));
            if (position == std::string::npos || position >= bodyEnd
                || (statement != authoredStatements.begin()
                    && script.find(*statement, position + strlen(*statement)) < bodyEnd))
            {
                Com_PrintWarning(CON_CHANNEL_SERVER,
                    "Killhouse loadout patch statement order mismatch: %s.\n", functionName);
                return false;
            }
            if (statement != authoredStatements.begin())
            {
                const auto gapStart = lastStatement + strlen(*(statement - 1));
                for (auto i = gapStart; i < position; ++i)
                    if (script[i] != ' ' && script[i] != '\t' && script[i] != '\r' && script[i] != '\n')
                        return false;
            }
            lastStatement = position;
        }
        const auto lastEnd = lastStatement + strlen(*(authoredStatements.end() - 1));
        std::string replacement = "maps\\_load::iw3_campaign_apply_shared_inventory_once( \"";
        replacement += eventName;
        replacement += "\", ::jsg_killhouse_apply_authored_loadout, \"";
        replacement += loadoutName;
        replacement += "\" );";
        script.replace(firstStatement, lastEnd - firstStatement, replacement);
        return true;
    };

    if (!replaceFunctionLoadout("rifle_timed_start()", "killhouse.rifle_timed_start", "g36c", {
            "level.player giveWeapon(\"g36c\");", "level.player switchtoWeapon(\"g36c\");" })
        || !replaceFunctionLoadout("sidearm_start()", "killhouse.sidearm_start", "g36c", {
            "level.player giveWeapon(\"g36c\");", "level.player switchtoWeapon(\"g36c\");" })
        || !replaceFunctionLoadout("frag_start()", "killhouse.frag_start", "sidearm", {
            "level.player giveWeapon(\"g36c\");", "level.player giveWeapon(\"usp\");",
            "level.player switchtoWeapon(\"g36c\");" })
        || !replaceFunctionLoadout("launcher_start()", "killhouse.launcher_start", "sidearm", {
            "level.player giveWeapon(\"g36c\");", "level.player giveWeapon(\"usp\");",
            "level.player switchtoWeapon(\"g36c\");" })
        || !replaceFunctionLoadout("explosives_start()", "killhouse.explosives_start", "grenadier", {
            "level.player giveWeapon(\"g36c\");", "level.player giveWeapon(\"m4_grenadier\");",
            "level.player switchtoWeapon(\"m4_grenadier\");" })
        || !replaceFunctionLoadout("obstacle_start()", "killhouse.obstacle_start", "grenadier", {
            "level.player giveWeapon(\"g36c\");", "level.player giveWeapon(\"m4_grenadier\");",
            "level.player switchtoWeapon(\"m4_grenadier\");" })
        || !replaceFunctionLoadout("reveal_start()", "killhouse.reveal_start", "grenadier", {
            "level.player giveWeapon(\"g36c\");", "level.player giveWeapon(\"m4_grenadier\");",
            "level.player switchtoWeapon(\"m4_grenadier\");" })
        || !replaceFunctionLoadout("cargoship_start()", "killhouse.cargoship_start", "grenadier", {
            "level.player giveWeapon(\"g36c\");", "level.player giveWeapon(\"m4_grenadier\");",
            "level.player switchtoWeapon(\"m4_grenadier\");" })
        || !replaceFunctionLoadout("debrief_start()", "killhouse.debrief_start", "grenadier", {
            "level.player giveWeapon(\"g36c\");", "level.player giveWeapon(\"m4_grenadier\");",
            "level.player switchtoWeapon(\"m4_grenadier\");" }))
        return nullptr;

    const char *priceTouchWait = "while ( ! level.player istouching ( looking_at_price ) )";
    const auto priceTouch = script.find(priceTouchWait);
    const auto priceTouchWaitEnd = priceTouch == std::string::npos
        ? priceTouch : script.find("wait .1;", priceTouch + strlen(priceTouchWait));
    if (priceTouch == std::string::npos || priceTouchWaitEnd == std::string::npos
        || script.find(priceTouchWait, priceTouch + strlen(priceTouchWait)) != std::string::npos)
    {
        Com_PrintWarning(CON_CHANNEL_SERVER, "Killhouse Price interaction patch boundary mismatch.\n");
        return nullptr;
    }
    for (auto i = priceTouch + strlen(priceTouchWait); i < priceTouchWaitEnd; ++i)
        if (script[i] != ' ' && script[i] != '\t' && script[i] != '\r' && script[i] != '\n')
            return nullptr;
    script.replace(priceTouch, priceTouchWaitEnd + strlen("wait .1;") - priceTouch,
        "\tparticipant = maps\\_load::iw3_campaign_wait_for_human_touch( looking_at_price );\n"
        "\tlevel.price.iw3CampaignInteractionParticipant = participant;\n"
        "\tlevel.price orientMode( \"face point\", participant.origin );");

    // Remove each complete retail intro inversion interaction, including the
    // open-menu, freeze, and menuresponse wait. The old partial replacement
    // left the first popup and freeze in place because it only removed the
    // optional try_invert branch. The normal input dvars and settings menus
    // are not touched; only the two tutorial questions are skipped.
    const auto removeInversionQuestion = [&script](const char *beginMarker, const char *endMarker)
    {
        const auto begin = script.find(beginMarker);
        const auto end = begin == std::string::npos ? begin : script.find(endMarker, begin);
        if (begin == std::string::npos || end == std::string::npos)
            return false;

        const std::string block = script.substr(begin, end - begin);
        if (block.find("openMenu(\"invert_axis") == std::string::npos
            || block.find("waittill(\"menuresponse\"") == std::string::npos
            || block.find("freezecontrols(true)") == std::string::npos
            || block.find("freezecontrols(false)") == std::string::npos)
            return false;

        script.replace(begin, end - begin,
            "// Co-op preserves saved inversion preferences and skips the retail tutorial question.\n");
        return true;
    };
    if (!removeInversionQuestion(
            "setDvar( \"ui_start_inverted\", 0 );",
            "\tflag_clear ( \"aa_look_training\" );")
        || !removeInversionQuestion(
            "setDvar( \"ui_start_inverted\", 0 );",
            "\tlevel.waters execDialog( \"lovely\" );"))
    {
        Com_PrintWarning(CON_CHANNEL_SERVER, "Killhouse inversion tutorial patch boundary mismatch.\n");
        return nullptr;
    }

    // The first replacement leaves the second marker for the next pass. Both
    // markers must be gone after replacing their complete handler sections.
    if (script.find("setDvar( \"ui_start_inverted\", 0 );") != std::string::npos
        || script.find("openMenu(\"invert_axis") != std::string::npos)
    {
        Com_PrintWarning(CON_CHANNEL_SERVER, "Killhouse inversion tutorial statements remain after patch.\n");
        return nullptr;
    }

    // F.N.G. training is a shared requirement, but the action must be owned by
    // one human participant who has actually equipped the MP5 and collected
    // the authored four flashbangs. The shared flag is raised only after that
    // same participant satisfies both conditions.
    const char *trainingCheck =
        "if ( ( !( level.player getCurrentWeapon() == \"mp5\" ) ) || ( level.player GetWeaponAmmoStock( \"flash_grenade\" ) < 4 ) )";
    const auto trainingCondition = script.find(trainingCheck);
    const auto trainingStart = trainingCondition == std::string::npos
        ? trainingCondition : script.rfind("\t\tif ( first_time )", trainingCondition);
    const char *trainingFlag = "\t\t\tflag_set ( \"got_flashes\" );";
    const auto trainingFlagEnd = trainingCondition == std::string::npos
        ? trainingCondition : script.find(trainingFlag, trainingCondition);
    if (trainingCondition == std::string::npos || trainingStart == std::string::npos
        || trainingFlagEnd == std::string::npos
        || script.find(trainingCheck, trainingCondition + strlen(trainingCheck)) != std::string::npos)
    {
        Com_PrintWarning(CON_CHANNEL_SERVER, "Killhouse MP5 training patch boundary mismatch.\n");
        return nullptr;
    }
    const auto trainingEnd = trainingFlagEnd + strlen(trainingFlag);
    script.replace(trainingStart, trainingEnd - trainingStart,
        "\t\tif ( first_time && !isdefined( iw3_campaign_find_killhouse_mp5_participant( 4 ) ) )\n"
        "\t\t{\n"
        "\t\t\tlevel.price thread execDialog( \"pickupmp5\" );\n"
        "\t\t\tsetObjectiveString( \"obj_price\", &\"KILLHOUSE_EQUIP_THE_MP5_AND_PICK\" );\n"
        "\t\t\tsetObjectiveLocation( \"obj_price\", getent( \"obj_flashes\", \"targetname\" ) );\n"
        "\t\t}\n"
        "\t\telse if ( !first_time && !isdefined( iw3_campaign_find_killhouse_mp5_participant( 0 ) ) )\n"
        "\t\t{\n"
        "\t\t\tjump_off_trigger thread jumpoff_monitor();\n"
        "\t\t\tlevel.price execDialog( \"replaceflash\" );\n"
        "\t\t\tlevel.price execDialog( \"equipmp5\" );\n"
        "\t\t}\n"
        "\t\tnag_time = 0;\n"
        "\t\tfor ( ;; )\n"
        "\t\t{\n"
        "\t\t\tif ( first_time )\n"
        "\t\t\t\tparticipant = iw3_campaign_find_killhouse_mp5_participant( 4 );\n"
        "\t\t\telse\n"
        "\t\t\t\tparticipant = iw3_campaign_find_killhouse_mp5_participant( 0 );\n"
        "\t\t\tif ( isdefined( participant ) )\n"
        "\t\t\t\tbreak;\n"
        "\t\t\tif ( level.player istouching( near_rope ) && nag_time > 4 )\n"
        "\t\t\t{\n"
        "\t\t\t\tif ( first_time )\n"
        "\t\t\t\t\tlevel.price thread execDialog( \"soapequipmp5\" );\n"
        "\t\t\t\telse\n"
        "\t\t\t\t\tlevel.price thread execDialog( \"equipmp5\" );\n"
        "\t\t\t\tnag_time = 0;\n"
        "\t\t\t}\n"
        "\t\t\twait( 1.0 );\n"
        "\t\t\tnag_time++;\n"
        "\t\t}\n"
        "\t\tlevel.iw3KillhouseTrainingParticipant = participant;\n"
        "\t\tlevel.price orientMode( \"face point\", participant.origin );\n"
        "\t\tif ( first_time )\n"
        "\t\t\tflag_set( \"got_flashes\" );");

    // The remaining nearby F.N.G. inventory and equipment gates are shared
    // campaign progression. Allow either human to satisfy them from that
    // participant's actual server-side state; Bot Warfare never qualifies.
    const auto replaceKillhouseGate = [&script](const char *from, const char *to, int expectedCount)
    {
        int count = 0;
        auto position = script.find(from);
        while (position != std::string::npos)
        {
            script.replace(position, strlen(from), to);
            position = script.find(to, position + strlen(to));
            ++count;
        }
        if (count != expectedCount)
            Com_PrintWarning(CON_CHANNEL_SERVER,
                "Killhouse co-op gate source mismatch: expected %d occurrence(s), found %d: %.96s\n",
                expectedCount, count, from);
        return count == expectedCount;
    };
    if (!replaceKillhouseGate(
            "while ( ! level.player HasWeapon( \"usp\" ) )",
            "while ( !isdefined( maps\\_load::iw3_campaign_find_killhouse_human_weapon( \"usp\", false ) ) )", 1)
        || !replaceKillhouseGate(
            "if ( level.player getCurrentWeapon() != level.gunPrimary )",
            "if ( !isdefined( maps\\_load::iw3_campaign_find_killhouse_human_weapon( level.gunPrimary, true ) ) )", 1)
        || !replaceKillhouseGate(
            "while ( level.player getCurrentWeapon() != level.gunPrimary )",
            "while ( !isdefined( maps\\_load::iw3_campaign_find_killhouse_human_weapon( level.gunPrimary, true ) ) )", 1)
        || !replaceKillhouseGate(
            "if ( level.player getCurrentWeapon() != level.gunSidearm )",
            "if ( !isdefined( maps\\_load::iw3_campaign_find_killhouse_human_weapon( level.gunSidearm, true ) ) )", 1)
        || !replaceKillhouseGate(
            "\twhile ( level.player getCurrentWeapon() != level.gunSidearm )",
            "\twhile ( !isdefined( maps\\_load::iw3_campaign_find_killhouse_human_weapon( level.gunSidearm, true ) ) )", 1)
        || !replaceKillhouseGate(
            "while ( level.player GetWeaponAmmoStock( \"fraggrenade\" ) < 3 )",
            "while ( !isdefined( maps\\_load::iw3_campaign_find_killhouse_human_stock( \"fraggrenade\", 3 ) ) )", 1)
        || !replaceKillhouseGate(
            "if ( !level.player hasWeapon( \"m203_m4\" ) )",
            "if ( !isdefined( maps\\_load::iw3_campaign_find_killhouse_human_weapon( \"m203_m4\", false ) ) )", 1)
        || !replaceKillhouseGate(
            "while ( !level.player hasWeapon( \"m203_m4\" ) )",
            "while ( !isdefined( maps\\_load::iw3_campaign_find_killhouse_human_weapon( \"m203_m4\", false ) ) )", 1)
        || !replaceKillhouseGate(
            "while ( !(level.player getCurrentWeapon() == \"m203_m4\") )",
            "while ( !isdefined( maps\\_load::iw3_campaign_find_killhouse_human_weapon( \"m203_m4\", true ) ) )", 1))
        return nullptr;

    const char *primaryAmmoGate = "while ( !(level.player GetWeaponAmmoStock( level.gunPrimary ) ) )";
    if (!replaceKillhouseGate(
            primaryAmmoGate,
            "while ( !isdefined( maps\\_load::iw3_campaign_find_killhouse_human_stock( level.gunPrimary, 1 ) ) )", 1))
        return nullptr;

    // Insert after the retail wait body rather than matching across line
    // endings, which vary between retail script files and loaded buffers.
    const char *humanPrimaryWait =
        "while ( !isdefined( maps\\_load::iw3_campaign_find_killhouse_human_stock( level.gunPrimary, 1 ) ) )";
    const auto humanPrimary = script.find(humanPrimaryWait);
    const auto primaryWait = humanPrimary == std::string::npos
        ? humanPrimary : script.find("wait ( 0.05 );", humanPrimary + strlen(humanPrimaryWait));
    if (humanPrimary == std::string::npos || primaryWait == std::string::npos)
    {
        Com_PrintWarning(CON_CHANNEL_SERVER, "Killhouse G36C pickup wait body did not match the checked source boundary.\n");
        return nullptr;
    }
    const auto waitEnd = primaryWait + strlen("wait ( 0.05 );");
    script.insert(waitEnd,
        "\n\tif ( getDvarInt( \"iw3_campaign_fng_quick_training\" ) )\n"
        "\t{\n"
        "\t\tclose_firing_range_door();\n"
        "\t\tautosave_by_name( \"rifle_training\" );\n"
        "\t\tsetObjectiveState( \"obj_rifle\", \"done\" );\n"
        "\t\twait ( 0.5 );\n"
        "\t\tthread sideArm_Training();\n"
        "\t\treturn;\n"
        "\t}");

    if (!replaceKillhouseGate(
            "if ( (level.player GetWeaponAmmoClip( level.gunPrimary ) ) < level.gunPrimaryClipAmmo )",
            "if ( !isdefined( maps\\_load::iw3_campaign_find_killhouse_human_clip( level.gunPrimary, level.gunPrimaryClipAmmo ) ) )", 1)
        || !replaceKillhouseGate(
            "while ( (level.player GetWeaponAmmoClip( level.gunPrimary ) ) < level.gunPrimaryClipAmmo )",
            "while ( !isdefined( maps\\_load::iw3_campaign_find_killhouse_human_clip( level.gunPrimary, level.gunPrimaryClipAmmo ) ) )", 1)
        || !replaceKillhouseGate(
            "notify_on_sprint();",
            "// Sprint completion checks each human participant's live movement state.", 1))
        return nullptr;

    // In quick mode skip gallery-only threads before waiting for a genuine
    // human G36C pickup, then enter the existing retail sidearm objective.
    if (!replaceKillhouseGate(
            "thread delay_objective_after_intro();",
            "if ( !getDvarInt( \"iw3_campaign_fng_quick_training\" ) )\n"
            "\t\tthread delay_objective_after_intro();", 1)
        || !replaceKillhouseGate(
            "thread move_gaz_once_player_past();",
            "if ( !getDvarInt( \"iw3_campaign_fng_quick_training\" ) )\n"
            "\t\tthread move_gaz_once_player_past();", 1))
        return nullptr;

    const char *c4WaitStart = "flag_when_c4_thrown()";
    // The call site appears before the definition in retail Killhouse.
    const auto c4Start = script.rfind(c4WaitStart);
    const auto c4BodyStart = c4Start == std::string::npos ? c4Start : script.find('{', c4Start);
    auto c4End = std::string::npos;
    if (c4BodyStart != std::string::npos)
    {
        int braceDepth = 0;
        for (auto i = c4BodyStart; i < script.size(); ++i)
        {
            if (script[i] == '{')
                ++braceDepth;
            else if (script[i] == '}' && --braceDepth == 0)
            {
                c4End = i;
                break;
            }
        }
    }
    if (c4Start == std::string::npos || c4BodyStart == std::string::npos || c4End == std::string::npos
        || script.find(c4WaitStart, c4Start + strlen(c4WaitStart)) != std::string::npos)
    {
        Com_PrintWarning(CON_CHANNEL_SERVER, "Killhouse C4 action patch boundary mismatch.\n");
        return nullptr;
    }
    script.replace(c4Start, c4End + 1 - c4Start,
        "flag_when_c4_thrown()\n{\n"
        "    participants = maps\\_load::iw3_campaign_get_participants();\n"
        "    for ( i = 0; i < participants.size; i++ )\n"
        "        if ( !participants[ i ] isbot() )\n"
        "            participants[ i ] thread iw3_killhouse_watch_c4_throw();\n"
        "}\n");

    const char *oldWaiter = "thread flag_on_notify( \"sprinted\" );";
    const char *newWaiter = "thread flag_on_sprint_state( \"sprinted\" );";
    const auto firstWaiter = script.find(oldWaiter);
    if (firstWaiter == std::string::npos
        || script.find(oldWaiter, firstWaiter + strlen(oldWaiter)) != std::string::npos)
    {
        Com_PrintWarning(CON_CHANNEL_SERVER, "Killhouse sprint action patch boundary mismatch.\n");
        return nullptr;
    }

    script.replace(firstWaiter, strlen(oldWaiter), newWaiter);
    const char *sequenceStartMarker = "\t\tsetObjectiveLocation( \"obj_price\", final_obj );";
    const char *sequenceEndMarker = "\t\tsetObjectiveState( \"obj_price\", \"done\" );";
    const auto sequenceStart = script.find(sequenceStartMarker);
    const auto sequenceEnd = sequenceStart == std::string::npos
        ? sequenceStart : script.find(sequenceEndMarker, sequenceStart);
    if (sequenceStart == std::string::npos || sequenceEnd == std::string::npos
        || script.find(sequenceStartMarker, sequenceStart + strlen(sequenceStartMarker)) != std::string::npos)
    {
        Com_PrintWarning(CON_CHANNEL_SERVER, "Killhouse ending sequence patch boundary mismatch.\n");
        return nullptr;
    }

    const auto sequenceEndAfter = sequenceEnd + strlen(sequenceEndMarker);
    std::string authoredSequence = script.substr(sequenceStart, sequenceEndAfter - sequenceStart);
    script.replace(sequenceStart, sequenceEndAfter - sequenceStart,
        "\t\tresult = killhouse_final_training_sequence( first_time, previous_time, previous_selection, final_obj );\n"
        "\t\tfinal_time = result.final_time;\n"
        "\t\tselection = result.selection;\n"
        "\t\tprevious_selection = result.previous_selection;\n"
        "\t\tprevious_time = result.previous_time;\n"
        "\t\tfirst_time = result.first_time;");

    std::string helper = R"GSC(

// Preserve the authored F.N.G. ending sequence while returning its values to
// the surrounding script exactly where the original statements ran.
killhouse_final_training_sequence( first_time, previous_time, previous_selection, final_obj )
{
)GSC";
    helper += authoredSequence;
    helper += R"GSC(

    result = spawnstruct();
    result.final_time = final_time;
    result.selection = selection;
    result.previous_selection = previous_selection;
    result.previous_time = previous_time;
    result.first_time = first_time;
    return result;
}
)GSC";
    script += helper;

    script += R"GSC(

// The retail command notification is a button-command edge. F.N.G.'s authored
// requirement is actual sprint movement, so check the live per-player server
// movement state and retain the human who actually fulfilled the requirement.
flag_on_sprint_state( msg )
{
    for ( ;; )
    {
        participants = maps\_load::iw3_campaign_get_participants();
        for ( i = 0; i < participants.size; i++ )
        {
            participant = participants[ i ];
            if ( participant isbot() )
                continue;
            if ( participant issprinting() )
            {
                level.iw3KillhouseTrainingParticipant = participant;
                flag_set( msg );
                return;
            }
        }
        wait( 0.05 );
    }
}

iw3_killhouse_watch_c4_throw()
{
    self endon( "disconnect" );
    while ( 1 )
    {
        self waittill( "grenade_fire", grenade );
        if ( self getCurrentWeapon() == "c4" )
        {
            level.iw3KillhouseTrainingParticipant = self;
            flag_set( "c4_thrown" );
            return;
        }
    }
}

// Return the human whose own current weapon and flash inventory satisfy the
// authored cooperative training step. Physical pickups remain per-player.
iw3_campaign_find_killhouse_mp5_participant( requiredFlashAmmo )
{
    participants = maps\_load::iw3_campaign_get_participants();
    for ( i = 0; i < participants.size; i++ )
    {
        participant = participants[ i ];
        if ( participant isbot() )
            continue;
        if ( participant getCurrentWeapon() != "mp5" )
            continue;
        if ( participant GetWeaponAmmoStock( "flash_grenade" ) < requiredFlashAmmo )
            continue;
        return participant;
    }
    return undefined;
}

// Preserve each authored F.N.G. startpoint's exact stage equipment while
// applying it once to the connected campaign party. Ordinary C4/ground pickup
// handlers remain individual-player gameplay actions.
jsg_killhouse_apply_authored_loadout( loadout )
{
    if ( loadout == "g36c" )
    {
        self giveWeapon( "g36c" );
        self switchtoWeapon( "g36c" );
    }
    else if ( loadout == "sidearm" )
    {
        self giveWeapon( "g36c" );
        self giveWeapon( "usp" );
        self switchtoWeapon( "g36c" );
    }
    else if ( loadout == "grenadier" )
    {
        self giveWeapon( "g36c" );
        self giveWeapon( "m4_grenadier" );
        self switchtoWeapon( "m4_grenadier" );
    }
}
)GSC";

    auto *buffer = reinterpret_cast<char *>(Hunk_AllocateTempMemoryHigh(
        static_cast<int>(script.size()) + 1, "IW3 Killhouse actual sprint-state script"));
    std::memcpy(buffer, script.c_str(), script.size() + 1);
    return buffer;
}

static void Scr_ApplyIW3CampaignSpawnerPatch(const char *filename, char *&source)
{
    if (!Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname")))
        return;

    if (Dvar_GetBool("iw3_cargoshipFireTrace") && !I_stricmp(Dvar_GetString("mapname"), "cargoship")
        && (!I_stricmp(filename, "maps/cargoship_code.gsc") || !I_stricmp(filename, "maps/mo_tools.gsc")
            || !I_stricmp(filename, "maps/_utility.gsc") || !I_stricmp(filename, "animscripts/shared.gsc")))
    {
        Com_Printf(CON_CHANNEL_PARSERSCRIPT,
            "Cargoship CQB source: %s bytes=%zu wrapper=%d enable=%d walkField=%d targetField=%d tracker=%d\n",
            filename, strlen(source), strstr(source, "enable_cqbwalk_ign_demo_wrapper") != nullptr,
            strstr(source, "enable_cqbwalk(") != nullptr, strstr(source, "cqbwalking") != nullptr,
            strstr(source, "cqb_target") != nullptr, strstr(source, "trackLoop(") != nullptr);
    }

    if (!I_stricmp(filename, "maps/_load.gsc"))
    {
        if (char *patched = Scr_PatchIW3CampaignLoad(source))
        {
            source = patched;
            Com_Printf(CON_CHANNEL_SERVER,
                "IW3 campaign shared flag triggers now retain eligible participant identity.\n");
        }
        else
            Com_PrintWarning(CON_CHANNEL_SERVER,
                "IW3 campaign shared flag trigger source did not match the checked adaptation.\n");
        return;
    }

    if (!I_stricmp(filename, "maps/_loadout.gsc"))
    {
        std::string script(source);
        const char *loadoutFunction = "give_loadout()";
        const auto functionStart = script.find(loadoutFunction);
        const auto bodyStart = functionStart == std::string::npos
            ? functionStart : script.find('{', functionStart);
        const char *killhouseBranch = "if ( level.script == \"killhouse\" )";
        const auto branchStart = bodyStart == std::string::npos
            ? bodyStart : script.find(killhouseBranch, bodyStart);
        const char *viewmodelLine = "level.player setViewmodel( \"viewhands_black_kit\" );";
        const auto viewmodel = branchStart == std::string::npos
            ? branchStart : script.find(viewmodelLine, branchStart);
        if (bodyStart == std::string::npos || branchStart == std::string::npos
            || viewmodel == std::string::npos
            || script.find(killhouseBranch, branchStart + strlen(killhouseBranch))
                < script.find("\n}", bodyStart))
        {
            Com_PrintWarning(CON_CHANNEL_SERVER,
                "Killhouse secondary-human loadout patch did not match maps/_loadout.gsc.\n");
            return;
        }
        const auto insertAt = viewmodel + strlen(viewmodelLine);
        script.insert(insertAt,
            "\n\t\tlevel thread maps\\_load::iw3_campaign_initialize_killhouse_secondary_humans();");
        source = reinterpret_cast<char *>(Hunk_AllocateTempMemoryHigh(
            static_cast<int>(script.size()) + 1, "IW3 Killhouse secondary human authored inventory"));
        std::memcpy(source, script.c_str(), script.size() + 1);
        Com_Printf(CON_CHANNEL_SERVER,
            "Killhouse now initializes secondary humans with the retail zero-ammo grenade baseline.\n");
        return;
    }

    if (!I_stricmp(filename, "maps/killhouse.gsc"))
    {
        if (char *patched = Scr_PatchIW3CampaignKillhouse(source))
        {
            source = patched;
            Com_Printf(CON_CHANNEL_SERVER,
                "F.N.G. sprint completion now verifies actual server sprint state.\n");
        }
        else
            Com_PrintWarning(CON_CHANNEL_SERVER,
                "F.N.G. sprint script did not match the checked actual sprint-state adaptation.\n");
        return;
    }

    if (!I_stricmp(filename, "maps/_utility.gsc"))
    {
        std::string script(source);
        const char *waiterStart = "waittill_player_lookat( dot, timer, dot_only )";
        const auto start = script.find(waiterStart);
        const char *waiterNextDoc = "\"Name: waittill_player_lookat_for_time";
        const auto waiterDoc = start == std::string::npos
            ? start : script.find(waiterNextDoc, start);
        const auto end = waiterDoc == std::string::npos
            ? waiterDoc : script.rfind("/*", waiterDoc);
        if (start == std::string::npos || end == std::string::npos || end <= start)
        {
            Com_PrintWarning(CON_CHANNEL_SERVER,
                "IW3 campaign NPC look-at helper did not match the checked source boundary.\n");
            return;
        }
        const std::string participantWaiter = R"GSC(waittill_player_lookat( dot, timer, dot_only )
{
    if ( !isdefined( dot ) )
        dot = 0.92;
    if ( !isdefined( timer ) )
        timer = 0;

    base_time = int( timer * 20 );
    count = base_time;
    self endon( "death" );
    ai_guy = isai( self );
    for ( ;; )
    {
        if ( ai_guy )
            org = self geteye();
        else
            org = self.origin;

        participants = get_players();
        looking_participant = undefined;
        for ( i = 0; i < participants.size; i++ )
        {
            if ( player_looking_at( org, dot, dot_only, participants[i] ) )
            {
                looking_participant = participants[i];
                break;
            }
        }
        if ( isdefined( looking_participant ) )
        {
            self.iw3CampaignInteractionParticipant = looking_participant;
            if ( ai_guy )
                self orientMode( "face point", looking_participant.origin );
            count--;
            if ( count <= 0 )
                return true;
        }
        else
        {
            count = base_time;
        }
        wait( 0.1 );
    }
}
)GSC";
        const auto waiterBody = script.find('{', start);
        if (waiterBody == std::string::npos || waiterBody >= end)
            return;
        script.replace(start, end - start, participantWaiter);

        const char *lookingHeader = "player_looking_at( start, dot, dot_only )";
        const auto lookingStart = script.find(lookingHeader);
        const char *lookingNextDoc = "\"Name: add_wait";
        const auto nextDoc = lookingStart == std::string::npos
            ? lookingStart : script.find(lookingNextDoc, lookingStart);
        const auto lookingDoc = nextDoc == std::string::npos
            ? nextDoc : script.rfind("/*", nextDoc);
        const auto closingBrace = lookingDoc == std::string::npos
            ? lookingDoc : script.rfind("\n}", lookingDoc);
        if (lookingStart == std::string::npos || nextDoc == std::string::npos
            || lookingDoc == std::string::npos || closingBrace == std::string::npos)
        {
            Com_PrintWarning(CON_CHANNEL_SERVER,
                "IW3 campaign NPC participant look test did not match the checked source boundary.\n");
            return;
        }
        const std::string participantLooking = R"GSC(player_looking_at( start, dot, dot_only, participant )
{
    if ( !isdefined( participant ) )
        participant = level.player;
    end = participant geteye();
    angles = vectorToAngles( start - end );
    forward = anglesToForward( angles );
    player_angles = participant getplayerangles();
    player_forward = anglesToForward( player_angles );
    new_dot = vectordot( forward, player_forward );
    if ( new_dot < dot )
        return false;
    if ( isdefined( dot_only ) )
    {
        assertex( dot_only, "dot_only must be true or undefined" );
        return true;
    }
    trace = bullettrace( start, end, false, participant );
    return trace[ "fraction" ] == 1;
}
)GSC";
        script.replace(lookingStart, closingBrace + 2 - lookingStart, participantLooking);

        source = reinterpret_cast<char *>(Hunk_AllocateTempMemoryHigh(
            static_cast<int>(script.size()) + 1, "IW3 campaign participant-aware NPC utility"));
        std::memcpy(source, script.c_str(), script.size() + 1);
        Com_Printf(CON_CHANNEL_SERVER,
            "IW3 campaign NPC look-at helpers retain the observing participant and face that player.\n");
        return;
    }

    if (!I_stricmp(filename, "maps/_ambient.gsc"))
    {
        // The ambient mix is shared by the local split-screen listener, so
        // only the primary story player may update it. MP companions can
        // touch the same trigger and must not trip the SP-only assertion.
        std::string script(source);
        const char *singlePlayerAssert =
            "assertEx( other == level.player, \"Non - player entity touched an ambient trigger.\" );";
        const std::string companionTriggerGuard =
            "if ( other != level.player )\n\t\t\t\tcontinue;";
        std::size_t singlePlayerAssertCount = 0;
        std::size_t searchPosition = 0;
        while ((searchPosition = script.find(singlePlayerAssert, searchPosition)) != std::string::npos)
        {
            script.replace(searchPosition, std::strlen(singlePlayerAssert), companionTriggerGuard);
            searchPosition += companionTriggerGuard.size();
            ++singlePlayerAssertCount;
        }

        // The SP multi-track worker also assumes that only level.player can
        // notify the trigger. Ignore companion-only events until the primary
        // listener actually enters the volume.
        const auto gate = script.find("progress = undefined;");
        if (singlePlayerAssertCount == 3 && gate != std::string::npos)
        {
            script.insert(gate,
                "if ( other != level.player || !level.player isTouching( self ) )\n\t\t\tcontinue;\n\t\t");
            source = reinterpret_cast<char *>(Hunk_AllocateTempMemoryHigh(
                static_cast<int>(script.size()) + 1, "IW3 campaign ambient script"));
            std::memcpy(source, script.c_str(), script.size() + 1);
            Com_Printf(CON_CHANNEL_SERVER,
                "CoD4 campaign ambient script filters all non-primary trigger events.\n");
        }
        else
            Com_PrintWarning(CON_CHANNEL_SERVER,
                "CoD4 campaign ambient script did not match its checked companion-trigger adaptation.\n");
        return;
    }

    if (I_stricmp(filename, "maps/_spawner.gsc"))
        return;
    if (char *patched = Scr_PatchIW3CampaignSpawner(source))
    {
        source = patched;
        Com_Printf(CON_CHANNEL_SERVER, "IW3 campaign shared spawner retry and reporting enabled.\n");
    }
    else
        Com_PrintWarning(CON_CHANNEL_SERVER, "IW3 campaign spawner script did not match the checked-spawn retry patch.\n");
}

#endif

char *__cdecl Scr_ReadFile_FastFile(const char *filename, const char *extFilename, const char *codePos, bool archive)
{
    RawFile *rawfile; // [esp+14h] [ebp-Ch]
    char *sourceBuf; // [esp+1Ch] [ebp-4h]

    rawfile = DB_FindXAssetHeader(ASSET_TYPE_RAWFILE, extFilename).rawfile;
    if (rawfile)
    {
        sourceBuf = (char *)rawfile->buffer;
        if (!_stricmp(extFilename, "animscripts/utility.gsc"))
        {
            const auto *bytes = reinterpret_cast<const unsigned char *>(sourceBuf);
            char prefix[3 * 16 + 1] = {};
            for (int i = 0; i < 16; ++i)
                sprintf_s(prefix + i * 3, sizeof(prefix) - i * 3, "%02X ", bytes[i]);
            Com_Printf(CON_CHANNEL_PARSERSCRIPT,
                "Script rawfile probe: name=%s len=%d buffer=%p prefix=%s\n",
                rawfile->name ? rawfile->name : "<null>", rawfile->len, sourceBuf, prefix);
        }
#ifdef KISAK_MP
        Scr_ApplyIW3CampaignSpawnerPatch(extFilename, sourceBuf);
#endif
        Scr_AddSourceBufferInternal(extFilename, codePos, sourceBuf, strlen(sourceBuf), 1, archive);
        return sourceBuf;
    }
    else
    {
        Scr_AddSourceBufferInternal(extFilename, codePos, 0, -1, 1, archive);
        return 0;
    }
}

uint32_t __cdecl Scr_GetSourcePos(
    uint32_t bufferIndex,
    uint32_t sourcePos,
    char *outBuf,
    uint32_t outBufLen)
{
    uint32_t lineNum; // [esp+4h] [ebp-40Ch]
    char line[1024]; // [esp+8h] [ebp-408h] BYREF
    int col; // [esp+40Ch] [ebp-4h] BYREF

    iassert(scrVarPub.developer);

    lineNum = Scr_GetLineInfo(scrParserPub.sourceBufferLookup[bufferIndex].sourceBuf, sourcePos, &col, line);

    if (scrParserGlob.saveSourceBufferLookup)
        Com_sprintf(
            outBuf,
            outBufLen,
            "%s // %s%s, line %d",
            line,
            scrParserPub.sourceBufferLookup[bufferIndex].buf,
            " (savegame)",
            lineNum + 1);
    else
        Com_sprintf(
            outBuf,
            outBufLen,
            "%s // %s%s, line %d",
            line,
            scrParserPub.sourceBufferLookup[bufferIndex].buf,
            "",
            lineNum + 1);

    return lineNum;
}

uint32_t __cdecl Scr_GetLineInfo(const char *buf, uint32_t sourcePos, int *col, char *line)
{
    const char *startLine; // [esp+0h] [ebp-8h] BYREF
    uint32_t lineNum; // [esp+4h] [ebp-4h]

    lineNum = Scr_GetLineNumInternal(buf, sourcePos, &startLine, col);
    Scr_CopyFormattedLine(line, startLine);
    return lineNum;
}

void __cdecl Scr_CopyFormattedLine(char *line, const char *rawLine)
{
    char v2; // [esp+3h] [ebp-1Dh]
    int len; // [esp+18h] [ebp-8h]
    int i; // [esp+1Ch] [ebp-4h]

    len = strlen(rawLine);
    if (len >= 1024)
        len = 1023;
    for (i = 0; i < len; ++i)
    {
        if (rawLine[i] == 9)
            v2 = 32;
        else
            v2 = rawLine[i];
        line[i] = v2;
    }
    if (line[len - 1] == 13)
        line[len - 1] = 0;
    line[len] = 0;
}

uint32_t __cdecl Scr_GetSourceBuffer(const char *codePos)
{
    uint32_t bufferIndex; // [esp+0h] [ebp-4h]

    iassert(Scr_IsInOpcodeMemory(codePos));
    iassert(scrParserPub.sourceBufferLookupLen > 0);

    for (bufferIndex = scrParserPub.sourceBufferLookupLen - 1;
        bufferIndex
        && (!scrParserPub.sourceBufferLookup[bufferIndex].codePos
            || scrParserPub.sourceBufferLookup[bufferIndex].codePos > codePos);
        --bufferIndex)
    {
        ;
    }
    return bufferIndex;
}

void __cdecl Scr_PrintPrevCodePos(int channel, char *codePos, uint32_t index)
{
    char *v3; // eax
    uint32_t PrevSourcePos; // eax
    char *v5; // eax
    uint32_t bufferIndex; // [esp+0h] [ebp-4h]

    if (!codePos)
    {
        Com_PrintMessage(channel, "<frozen thread>\n", 0);
        return;
    }
    if (codePos == &g_EndPos)
    {
        Com_PrintMessage(channel, "<removed thread>\n", 0);
    }
    else
    {
        if (scrVarPub.developer)
        {
            if (scrVarPub.programBuffer && Scr_IsInOpcodeMemory(codePos))
            {
                bufferIndex = Scr_GetSourceBuffer(codePos - 1);
                PrevSourcePos = Scr_GetPrevSourcePos(codePos - 1, index);
                Scr_PrintSourcePos(
                    channel,
                    scrParserPub.sourceBufferLookup[bufferIndex].buf,
                    scrParserPub.sourceBufferLookup[bufferIndex].sourceBuf,
                    PrevSourcePos);
                return;
            }
        }
        else if (Scr_IsInOpcodeMemory(codePos - 1))
        {
            v3 = va("@ %d\n", codePos - scrVarPub.programBuffer);
            Com_PrintMessage(channel, v3, 0);
            return;
        }
        v5 = va("%s\n\n", codePos);
        Com_PrintMessage(channel, v5, 0);
    }
}

void __cdecl Scr_PrintSourcePos(int channel, const char *filename, const char *buf, uint32_t sourcePos)
{
    char *v4; // eax
    char *v5; // eax
    const char *v6; // [esp+0h] [ebp-418h]
    uint32_t lineNum; // [esp+4h] [ebp-414h]
    char line[1028]; // [esp+8h] [ebp-410h] BYREF
    int i; // [esp+410h] [ebp-8h]
    int col; // [esp+414h] [ebp-4h] BYREF

    if (!filename)
        MyAssertHandler(".\\script\\scr_parser.cpp", 956, 0, "%s", "filename");
    lineNum = Scr_GetLineInfo(buf, sourcePos, &col, line);
    if (scrParserGlob.saveSourceBufferLookup)
        v6 = " (savegame)";
    else
        v6 = "";
    v4 = va("(file '%s'%s, line %d)\n", filename, v6, lineNum + 1);
    Com_PrintMessage(channel, v4, 0);
    v5 = va("%s\n", line);
    Com_PrintMessage(channel, v5, 0);
    for (i = 0; i < col; ++i)
        Com_PrintMessage(channel, " ", 0);
    Com_PrintMessage(channel, "*\n", 0);
}

const char *__cdecl Scr_PrevCodePosFileName(char *codePos)
{
    if (!scrVarPub.developer)
        MyAssertHandler(".\\script\\scr_parser.cpp", 1096, 0, "%s", "scrVarPub.developer");
    if (!codePos)
        return "<frozen thread>";
    if (codePos == &g_EndPos)
        return "<removed thread>";
    if (scrVarPub.programBuffer && Scr_IsInOpcodeMemory(codePos))
        return scrParserPub.sourceBufferLookup[Scr_GetSourceBuffer(codePos - 1)].buf;
    return codePos;
}

const char *__cdecl Scr_PrevCodePosFunctionName(char *codePos)
{
    uint32_t PrevSourcePos; // eax
    uint32_t bufferIndex; // [esp+0h] [ebp-8h]
    const char *startLine; // [esp+4h] [ebp-4h] BYREF

    if (!scrVarPub.developer)
        MyAssertHandler(".\\script\\scr_parser.cpp", 1120, 0, "%s", "scrVarPub.developer");
    if (!codePos)
        return "<frozen thread>";
    if (codePos == &g_EndPos)
        return "<removed thread>";
    if (!scrVarPub.programBuffer || !Scr_IsInOpcodeMemory(codePos))
        return "<unknown>";
    bufferIndex = Scr_GetSourceBuffer(codePos - 1);
    PrevSourcePos = Scr_GetPrevSourcePos(codePos - 1, 0);
    Scr_GetFunctionLineNumInternal(scrParserPub.sourceBufferLookup[bufferIndex].sourceBuf, PrevSourcePos, &startLine);
    return startLine;
}

bool __cdecl Scr_PrevCodePosFileNameMatches(char *codePos, const char *fileName)
{
    const char *codePosFileName; // [esp+0h] [ebp-4h]

    if (!fileName)
        MyAssertHandler(".\\script\\scr_parser.cpp", 1149, 0, "%s", "fileName");
    if (!scrVarPub.developer)
        MyAssertHandler(".\\script\\scr_parser.cpp", 1150, 0, "%s", "scrVarPub.developer");
    codePosFileName = Scr_PrevCodePosFileName(codePos);
    return codePosFileName && I_stristr(codePosFileName, fileName) != 0;
}

void __cdecl Scr_PrintPrevCodePosSpreadSheet(int channel, char *codePos, bool summary, bool functionSummary)
{
    uint32_t PrevSourcePos; // eax
    char *v5; // eax
    uint32_t bufferIndex; // [esp+0h] [ebp-4h]

    if (!scrVarPub.developer)
        MyAssertHandler(".\\script\\scr_parser.cpp", 1165, 0, "%s", "scrVarPub.developer");
    if (codePos)
    {
        if (codePos == &g_EndPos)
        {
            Com_PrintMessage(channel, "<removed thread>\n", 0);
        }
        else if (scrVarPub.programBuffer && Scr_IsInOpcodeMemory(codePos))
        {
            bufferIndex = Scr_GetSourceBuffer(codePos - 1);
            if (summary)
            {
                Scr_GetPrevSourcePos(codePos - 1, 0);
                Scr_PrintSourcePosSummary(channel, scrParserPub.sourceBufferLookup[bufferIndex].buf);
            }
            else
            {
                PrevSourcePos = Scr_GetPrevSourcePos(codePos - 1, 0);
                if (functionSummary)
                    Scr_PrintFunctionPosSpreadSheet(
                        channel,
                        scrParserPub.sourceBufferLookup[bufferIndex].buf,
                        scrParserPub.sourceBufferLookup[bufferIndex].sourceBuf,
                        PrevSourcePos);
                else
                    Scr_PrintSourcePosSpreadSheet(
                        channel,
                        scrParserPub.sourceBufferLookup[bufferIndex].buf,
                        scrParserPub.sourceBufferLookup[bufferIndex].sourceBuf,
                        PrevSourcePos);
            }
        }
        else
        {
            v5 = va("%s\n", codePos);
            Com_PrintMessage(channel, v5, 0);
        }
    }
    else
    {
        Com_PrintMessage(channel, "<frozen thread>\n", 0);
    }
}

void __cdecl Scr_PrintSourcePosSpreadSheet(int channel, const char *filename, const char *buf, uint32_t sourcePos)
{
    char *v4; // eax
    const char *v5; // [esp+0h] [ebp-410h]
    uint32_t lineNum; // [esp+4h] [ebp-40Ch]
    char line[1024]; // [esp+8h] [ebp-408h] BYREF
    int col; // [esp+40Ch] [ebp-4h] BYREF

    if (!filename)
        MyAssertHandler(".\\script\\scr_parser.cpp", 975, 0, "%s", "filename");
    lineNum = Scr_GetLineInfo(buf, sourcePos, &col, line);
    if (scrParserGlob.saveSourceBufferLookup)
        v5 = "(savegame)";
    else
        v5 = "";
    v4 = va("%s%s\t%d\t%s\t%d\n", filename, v5, lineNum + 1, line, col);
    Com_PrintMessage(channel, v4, 0);
}

void __cdecl Scr_PrintFunctionPosSpreadSheet(
    int channel,
    const char *filename,
    const char *buf,
    uint32_t sourcePos)
{
    char *v4; // eax
    const char *v5; // [esp+0h] [ebp-410h]
    uint32_t lineNum; // [esp+4h] [ebp-40Ch]
    char line[1028]; // [esp+8h] [ebp-408h] BYREF

    if (!filename)
        MyAssertHandler(".\\script\\scr_parser.cpp", 988, 0, "%s", "filename");
    lineNum = Scr_GetFunctionInfo(buf, sourcePos, line);
    if (scrParserGlob.saveSourceBufferLookup)
        v5 = "(savegame)";
    else
        v5 = "";
    v4 = va("%s%s\t%d\t%s\n", filename, v5, lineNum + 1, line);
    Com_PrintMessage(channel, v4, 0);
}

uint32_t __cdecl Scr_GetFunctionInfo(const char *buf, uint32_t sourcePos, char *line)
{
    const char *startLine; // [esp+0h] [ebp-8h] BYREF
    uint32_t lineNum; // [esp+4h] [ebp-4h]

    lineNum = Scr_GetFunctionLineNumInternal(buf, sourcePos, &startLine);
    Scr_CopyFormattedLine(line, startLine);
    return lineNum;
}

void __cdecl Scr_PrintSourcePosSummary(int channel, const char *filename)
{
    char *v2; // eax
    const char *v3; // [esp+0h] [ebp-4h]

    if (!filename)
        MyAssertHandler(".\\script\\scr_parser.cpp", 998, 0, "%s", "filename");
    if (scrParserGlob.saveSourceBufferLookup)
        v3 = "(savegame)";
    else
        v3 = "";
    v2 = va("%s%s\t\n", filename, v3);
    Com_PrintMessage(channel, v2, 0);
}

void __cdecl Scr_GetCodePos(const char *codePos, uint32_t index, char *outBuf, uint32_t outBufLen)
{
    Scr_SourcePos_t pos; // [esp+0h] [ebp-Ch] BYREF

    if (scrVarPub.developer)
    {
        Scr_GetSourcePosOfType(codePos, 4, &pos);
        Scr_GetSourcePos(pos.bufferIndex, pos.sourcePos, outBuf, outBufLen);
    }
    else
    {
        if (!Scr_IsInOpcodeMemory(codePos))
            MyAssertHandler(".\\script\\scr_parser.cpp", 1201, 0, "%s", "Scr_IsInOpcodeMemory( codePos )");
        Com_sprintf(outBuf, outBufLen, "@ %d", codePos - scrVarPub.programBuffer);
    }
}

void __cdecl Scr_GetFileAndLine(const char *codePos, char **filename, int *linenum)
{
    uint32_t bufferIndex; // [esp+0h] [ebp-Ch]
    OpcodeLookup *opcodeLookup; // [esp+4h] [ebp-8h]
    uint32_t sourcePos; // [esp+8h] [ebp-4h]

    if (!Scr_IsInOpcodeMemory(codePos))
        MyAssertHandler(".\\script\\scr_parser.cpp", 1216, 0, "%s", "Scr_IsInOpcodeMemory( codePos )");
    opcodeLookup = Scr_GetPrevSourcePosOpcodeLookup(codePos);
    if (opcodeLookup)
    {
        sourcePos = scrParserGlob.sourcePosLookup[opcodeLookup->sourcePosIndex].sourcePos;
        bufferIndex = Scr_GetSourceBuffer(codePos);
        *linenum = Scr_GetLineNum(bufferIndex, sourcePos) + 1;
        *filename = scrParserPub.sourceBufferLookup[bufferIndex].buf;
    }
    else
    {
        *linenum = 0;
        *filename = (char *)"";
    }
}

void __cdecl Scr_AddProfileTime(const char *codePos, int time, int builtInTime)
{
    uint32_t low; // [esp+0h] [ebp-Ch]
    uint32_t middle; // [esp+4h] [ebp-8h]
    uint32_t high; // [esp+8h] [ebp-4h]

    if (time < 0)
        MyAssertHandler(".\\script\\scr_parser.cpp", 1240, 0, "%s\n\t(time) = %i", "(time >= 0)", time);
    if (builtInTime > time)
        MyAssertHandler(".\\script\\scr_parser.cpp", 1241, 0, "builtInTime <= time\n\t%i, %i", builtInTime, time);
    if (!Scr_IsInOpcodeMemory(codePos))
        MyAssertHandler(".\\script\\scr_parser.cpp", 1242, 0, "%s", "Scr_IsInOpcodeMemory( codePos )");
    if (!scrParserGlob.opcodeLookup)
        MyAssertHandler(".\\script\\scr_parser.cpp", 1243, 0, "%s", "scrParserGlob.opcodeLookup");
    low = 0;
    high = scrParserGlob.opcodeLookupLen - 1;
    while (low <= high)
    {
        middle = (high + low) >> 1;
        if (codePos <= scrParserGlob.opcodeLookup[middle].codePos)
        {
            high = middle - 1;
        }
        else
        {
            low = middle + 1;
            if (middle + 1 >= scrParserGlob.opcodeLookupLen)
                MyAssertHandler(".\\script\\scr_parser.cpp", 1253, 0, "%s", "low < scrParserGlob.opcodeLookupLen");
            if (codePos <= scrParserGlob.opcodeLookup[low].codePos)
            {
                scrParserGlob.opcodeLookup[middle].profileTime += time;
                scrParserGlob.opcodeLookup[middle].profileBuiltInTime += builtInTime;
                ++scrParserGlob.opcodeLookup[middle].profileUsage;
                return;
            }
        }
    }
    if (!alwaysfails)
        MyAssertHandler(".\\script\\scr_parser.cpp", 1268, 0, "unreachable");
}

void __cdecl Scr_CalcScriptFileProfile()
{
    const char *codePos; // ecx
    SourceBufferInfo *v1; // [esp+10Ch] [ebp-101Ch]
    char *pos; // [esp+110h] [ebp-1018h]
    int profileTime; // [esp+114h] [ebp-1014h]
    int v4[1025]; // [esp+118h] [ebp-1010h] BYREF
    ProfileScript *Script; // [esp+111Ch] [ebp-Ch]
    uint32_t i; // [esp+1120h] [ebp-8h]
    int profileBuiltInTime; // [esp+1124h] [ebp-4h]

    v4[1024] = 1024;
    if (scrVarPub.developer)
    {
        Script = Profile_GetScript();
            Script->srcTotal = 0;
        for (i = 0; i < scrParserGlob.opcodeLookupLen; ++i)
        {
            if (scrParserGlob.opcodeLookup[i].profileUsage)
            {
                profileTime = scrParserGlob.opcodeLookup[i].profileTime;
                profileBuiltInTime = scrParserGlob.opcodeLookup[i].profileBuiltInTime;
                scrParserGlob.opcodeLookup[i].profileUsage = 0;
                scrParserGlob.opcodeLookup[i].profileTime = 0;
                scrParserGlob.opcodeLookup[i].profileBuiltInTime = 0;
                codePos = scrParserGlob.opcodeLookup[i].codePos;
                pos = (char *)(codePos + 1);
                if (codePos == (const char *)-1 || pos == &g_EndPos)
                    MyAssertHandler(".\\script\\scr_parser.cpp", 1313, 0, "%s", "codePos && codePos != &g_EndPos");
                if (!scrVarPub.programBuffer || !Scr_IsInOpcodeMemory(pos))
                    MyAssertHandler(
                        ".\\script\\scr_parser.cpp",
                        1314,
                        0,
                        "%s",
                        "scrVarPub.programBuffer && Scr_IsInOpcodeMemory( codePos )");
                v1 = &scrParserPub.sourceBufferLookup[Scr_GetSourceBuffer(pos - 1)];
                v1->time = profileTime;
                v1->avgTime = (profileTime + 4 * v1->avgTime) / 5;
                if (profileTime > v1->maxTime)
                    v1->maxTime = profileTime;
                v1->totalTime = (double)profileTime * *((float *)Sys_GetValue(0) + 20782) + v1->totalTime;
                v1->totalBuiltIn = (double)profileBuiltInTime * *((float *)Sys_GetValue(0) + 20782) + v1->totalBuiltIn;
                Script->srcTotal += profileTime;
            }
            else if (scrParserGlob.opcodeLookup[i].profileTime)
            {
                MyAssertHandler(".\\script\\scr_parser.cpp", 1302, 0, "%s", "!scrParserGlob.opcodeLookup[i].profileTime");
            }
        }
        Script->srcAvgTime = (Script->srcTotal + 4 * Script->srcAvgTime) / 5;
        if (Script->srcTotal > Script->srcMaxTime)
            Script->srcMaxTime = Script->srcTotal;
        if (scrParserPub.sourceBufferLookupLen >= 0x400)
            MyAssertHandler(
                ".\\script\\scr_parser.cpp",
                1334,
                0,
                "%s",
                "scrParserPub.sourceBufferLookupLen < MAX_SCRIPT_FILES");
        for (i = 0; i < scrParserPub.sourceBufferLookupLen; ++i)
            v4[i] = i;
        //std::_Sort<int *, int, bool(__cdecl *)(int, int)>(
        //    v4,
        //    &v4[scrParserPub.sourceBufferLookupLen],
        //    (signed int)(4 * scrParserPub.sourceBufferLookupLen) >> 2,
        //    (bool(__cdecl *)(const GfxStaticModelDrawInst *, const GfxStaticModelDrawInst *))Scr_CompareScriptSourceProfileTimes);
        std::sort(v4, v4 + scrParserPub.sourceBufferLookupLen, Scr_CompareScriptSourceProfileTimes);
        memcpy(Script->scriptSrcBufferIndex, v4, sizeof(Script->scriptSrcBufferIndex));
    }
}

bool __cdecl Scr_CompareScriptSourceProfileTimes(int index1, int index2)
{
    return scrParserPub.sourceBufferLookup[index2].totalTime < scrParserPub.sourceBufferLookup[index1].totalTime;
}

void __cdecl Scr_CalcAnimscriptProfile(int *total, int *totalNonBuiltIn)
{
    const char *v2; // edx
    SourceBufferInfo *srcBuffer; // [esp+4h] [ebp-14h]
    char *codePos; // [esp+8h] [ebp-10h]
    int profileTime; // [esp+Ch] [ebp-Ch]
    uint32_t i; // [esp+10h] [ebp-8h]
    int profileBuiltInTime; // [esp+14h] [ebp-4h]

    *total = 0;
    *totalNonBuiltIn = 0;
    if (scrVarPub.developer)
    {
        for (i = 0; i < scrParserGlob.opcodeLookupLen; ++i)
        {
            if (scrParserGlob.opcodeLookup[i].profileUsage)
            {
                profileTime = scrParserGlob.opcodeLookup[i].profileTime;
                profileBuiltInTime = scrParserGlob.opcodeLookup[i].profileBuiltInTime;
                scrParserGlob.opcodeLookup[i].profileUsage = 0;
                scrParserGlob.opcodeLookup[i].profileTime = 0;
                scrParserGlob.opcodeLookup[i].profileBuiltInTime = 0;
                v2 = scrParserGlob.opcodeLookup[i].codePos;
                codePos = (char *)(v2 + 1);
                if (v2 == (const char *)-1 || codePos == &g_EndPos)
                    MyAssertHandler(".\\script\\scr_parser.cpp", 1371, 0, "%s", "codePos && codePos != &g_EndPos");
                if (!scrVarPub.programBuffer || !Scr_IsInOpcodeMemory(codePos))
                    MyAssertHandler(
                        ".\\script\\scr_parser.cpp",
                        1372,
                        0,
                        "%s",
                        "scrVarPub.programBuffer && Scr_IsInOpcodeMemory( codePos )");
                srcBuffer = &scrParserPub.sourceBufferLookup[Scr_GetSourceBuffer(codePos - 1)];
                if (!strncmp(srcBuffer->buf, "animscript", 0xAu))
                {
                    *total += profileTime;
                    *totalNonBuiltIn += profileTime - profileBuiltInTime;
                }
            }
            else if (scrParserGlob.opcodeLookup[i].profileTime)
            {
                MyAssertHandler(".\\script\\scr_parser.cpp", 1360, 0, "%s", "!scrParserGlob.opcodeLookup[i].profileTime");
            }
        }
    }
}

char __cdecl Scr_PrintProfileTimes(float minTime)
{
    //OpcodeLookup *v2; // ecx
    //const char **v3; // edx
    int v4; // [esp+34h] [ebp-A0h]
    uint32_t v5; // [esp+38h] [ebp-9Ch]
    float v6; // [esp+3Ch] [ebp-98h]
    float v7; // [esp+44h] [ebp-90h]
    float v8; // [esp+4Ch] [ebp-88h]
    int profileCount; // [esp+ACh] [ebp-28h]
    OpcodeLookup *opcodeLookup; // [esp+B0h] [ebp-24h]
    ProfileScript *profile; // [esp+B4h] [ebp-20h]
    char *name; // [esp+B8h] [ebp-1Ch]
    int time; // [esp+BCh] [ebp-18h]
    uint32_t maxNameLength; // [esp+C0h] [ebp-14h]
    uint32_t i; // [esp+C8h] [ebp-Ch]
    uint32_t ia; // [esp+C8h] [ebp-Ch]
    uint32_t ib; // [esp+C8h] [ebp-Ch]
    uint32_t ic; // [esp+C8h] [ebp-Ch]
    OpcodeLookup *sortedOpcodeLookup; // [esp+CCh] [ebp-8h]
    int profileIndex; // [esp+D0h] [ebp-4h]
    int profileIndexa; // [esp+D0h] [ebp-4h]
    int profileIndexb; // [esp+D0h] [ebp-4h]
    int profileIndexc; // [esp+D0h] [ebp-4h]

    if (minTime <= 0.0)
        goto LABEL_10;
    time = 0;
    for (i = 0; i < scrParserGlob.opcodeLookupLen; time += scrParserGlob.opcodeLookup[i++].profileTime)
        ;
    if (minTime <= (double)time * *((float *)Sys_GetValue(0) + 20782))
    {
    LABEL_10:
        profileCount = 0;
        for (ib = 0; ib < scrParserGlob.opcodeLookupLen; ++ib)
        {
            if (scrParserGlob.opcodeLookup[ib].profileUsage)
            {
                ++profileCount;
            }
            else if (scrParserGlob.opcodeLookup[ib].profileTime)
            {
                MyAssertHandler(".\\script\\scr_parser.cpp", 1469, 0, "%s", "!scrParserGlob.opcodeLookup[i].profileTime");
            }
        }
        sortedOpcodeLookup = (OpcodeLookup*)Z_VirtualAlloc(sizeof(*sortedOpcodeLookup) * profileCount, "Scr_PrintProfileTimes", 0);
        profileIndex = 0;
        for (ic = 0; ic < scrParserGlob.opcodeLookupLen; ++ic)
        {
            if (scrParserGlob.opcodeLookup[ic].profileUsage)
            {
                sortedOpcodeLookup[profileIndex] = scrParserGlob.opcodeLookup[ic];
                ++profileIndex;
                scrParserGlob.opcodeLookup[ic].profileUsage = 0;
                scrParserGlob.opcodeLookup[ic].profileTime = 0;
                scrParserGlob.opcodeLookup[ic].profileBuiltInTime = 0;
            }
            else if (scrParserGlob.opcodeLookup[ic].profileTime)
            {
                MyAssertHandler(".\\script\\scr_parser.cpp", 1482, 0, "%s", "!scrParserGlob.opcodeLookup[i].profileTime");
            }
        }
        if (profileIndex != profileCount)
            MyAssertHandler(".\\script\\scr_parser.cpp", 1492, 0, "%s", "profileIndex == profileCount");
        //std::_Sort<MapProfileHotSpot *, int, bool(__cdecl *)(MapProfileHotSpot const &, MapProfileHotSpot const &)>(
        //    (MapProfileHotSpot *)sortedOpcodeLookup,
        //    (MapProfileHotSpot *)&sortedOpcodeLookup[24 * profileCount],
        //    24 * profileCount / 24,
        //    (bool(__cdecl *)(const MapProfileHotSpot *, const MapProfileHotSpot *))Scr_CompareProfileTimes);
        std::sort(sortedOpcodeLookup + 0, sortedOpcodeLookup + profileCount, Scr_CompareProfileTimes);
        Com_Printf(CON_CHANNEL_PARSERSCRIPT, "\n");
        profile = Profile_GetScript();
            maxNameLength = 0;
        for (profileIndexa = 0; profileIndexa < 40; ++profileIndexa)
        {
            const char *nameStart = profile->profileScriptNames[profileIndexa];
            const ptrdiff_t nameLength = strlen(nameStart);
            if (nameLength > maxNameLength)
                maxNameLength = static_cast<int>(nameLength);
        }
        for (profileIndexb = 0; profileIndexb < 40; ++profileIndexb)
        {
            name = profile->profileScriptNames[profileIndexb];
            if (*name)
            {
                strlen(name);
                v8 = *((float *)Sys_GetValue(0) + 20782);
                Com_Printf(CON_CHANNEL_PARSERSCRIPT, "%-*s %6.2f\n", maxNameLength, name, (double)profile->write[profileIndexb].totalTime * v8);
            }
        }
        Com_Printf(CON_CHANNEL_PARSERSCRIPT, "\n");
        for (profileIndexc = 0; profileIndexc < profileCount; ++profileIndexc)
        {
            opcodeLookup = (OpcodeLookup *)&sortedOpcodeLookup[24 * profileIndexc];
            v7 = *((float *)Sys_GetValue(0) + 20782);
            v6 = *((float *)Sys_GetValue(0) + 20782);
            Com_Printf(
                CON_CHANNEL_PARSERSCRIPT,
                "time: %f, builtin: %f, usage: %d\n",
                (double)opcodeLookup->profileTime * v6,
                (double)opcodeLookup->profileBuiltInTime * v7,
                opcodeLookup->profileUsage);
            Scr_PrintPrevCodePos(CON_CHANNEL_PARSERSCRIPT, (char *)opcodeLookup->codePos + 1, 1u);
        }
        Com_Printf(CON_CHANNEL_PARSERSCRIPT, "\n");
        Z_VirtualFree(sortedOpcodeLookup);
        return 1;
    }
    else
    {
        for (ia = 0; ia < scrParserGlob.opcodeLookupLen; ++ia)
        {
            scrParserGlob.opcodeLookup[ia].profileUsage = 0;
            scrParserGlob.opcodeLookup[ia].profileTime = 0;
            scrParserGlob.opcodeLookup[ia].profileBuiltInTime = 0;
        }
        return 0;
    }
}

bool __cdecl Scr_CompareProfileTimes(const OpcodeLookup& opcodeLookup1, const OpcodeLookup& opcodeLookup2)
{
    return opcodeLookup1.profileTime < opcodeLookup2.profileTime;
}

void CompileError(uint32_t sourcePos, const char *msg, ...)
{
    char line[1024]; // [esp+4h] [ebp-808h] BYREF
    char text[1024]; // [esp+404h] [ebp-408h] BYREF
    int col; // [esp+808h] [ebp-4h] BYREF
    va_list va; // [esp+81Ch] [ebp+10h] BYREF

    va_start(va, msg);
    _vsnprintf(text, 0x400u, msg, va);
    if (scrVarPub.evaluate)
    {
        if (!scrVarPub.error_message)
            scrVarPub.error_message = ::va("%s", text);
    }
    else
    {
        Scr_IgnoreLeaks();
        Scr_ShutdownAllocNode();
        Com_PrintError(CON_CHANNEL_PARSERSCRIPT, "\n");
        Com_PrintError(CON_CHANNEL_PARSERSCRIPT, "******* script compile error *******\n");
        if (scrVarPub.developer)
        {
            if (!scrParserPub.sourceBuf)
                MyAssertHandler(".\\script\\scr_parser.cpp", 1578, 0, "%s", "scrParserPub.sourceBuf");
            Com_PrintError(CON_CHANNEL_PARSERSCRIPT, "%s: ", text);
            Scr_PrintSourcePos(CON_CHANNEL_PARSERSCRIPT, scrParserPub.scriptfilename, scrParserPub.sourceBuf, sourcePos);
            Scr_GetLineInfo(scrParserPub.sourceBuf, sourcePos, &col, line);
        }
        else
        {
            Com_PrintError(CON_CHANNEL_PARSERSCRIPT, "%s\n", text);
            line[0] = 0;
        }
        Com_Printf(CON_CHANNEL_PARSERSCRIPT, "************************************\n");
        Com_Error(ERR_SCRIPT_DROP, "script compile error %s %s", text, line);
    }
}

scrStringDebugGlob_t *Scr_IgnoreLeaks()
{
    scrStringDebugGlob_t *result = NULL; // eax

    if (scrStringDebugGlob)
    {
        result = scrStringDebugGlob;
        scrStringDebugGlob->ignoreLeaks = 1;
    }
    scrVarDebugPub = 0;
    return result;
}

void CompileError2(char *codePos, const char *msg, ...)
{
    char line[1024]; // [esp+4h] [ebp-808h] BYREF
    char text[1028]; // [esp+404h] [ebp-408h] BYREF
    va_list va; // [esp+81Ch] [ebp+10h] BYREF

    va_start(va, msg);
    if (scrVarPub.evaluate)
        MyAssertHandler(".\\script\\scr_parser.cpp", 1595, 0, "%s", "!scrVarPub.evaluate");
    if (!Scr_IsInOpcodeMemory(codePos))
        MyAssertHandler(".\\script\\scr_parser.cpp", 1596, 0, "%s", "Scr_IsInOpcodeMemory( codePos )");
    Scr_IgnoreLeaks();
    Com_PrintError(CON_CHANNEL_PARSERSCRIPT, "\n");
    Com_PrintError(CON_CHANNEL_PARSERSCRIPT, "******* script compile error *******\n");
    _vsnprintf(text, 0x400u, msg, va);
    Com_PrintError(CON_CHANNEL_PARSERSCRIPT, "%s: ", text);
    Scr_PrintPrevCodePos(CON_CHANNEL_PARSERSCRIPT, codePos, 0);
    Com_Printf(CON_CHANNEL_PARSERSCRIPT, "************************************\n");
    Scr_GetTextSourcePos(scrParserPub.sourceBuf, codePos, line);
    Com_Error(ERR_SCRIPT_DROP, "script compile error %s %s", text, line);
}

void __cdecl Scr_GetTextSourcePos(const char *buf, char *codePos, char *line)
{
    uint32_t PrevSourcePos; // eax
    uint32_t bufferIndex; // [esp+0h] [ebp-8h]
    int col; // [esp+4h] [ebp-4h] BYREF

    if (scrVarPub.developer
        && codePos
        && codePos != &g_EndPos
        && scrVarPub.programBuffer
        && Scr_IsInOpcodeMemory(codePos))
    {
        bufferIndex = Scr_GetSourceBuffer(codePos - 1);
        PrevSourcePos = Scr_GetPrevSourcePos(codePos - 1, 0);
        Scr_GetLineInfo(scrParserPub.sourceBufferLookup[bufferIndex].sourceBuf, PrevSourcePos, &col, line);
    }
    else
    {
        *line = 0;
    }
}

void __cdecl RuntimeError(char *codePos, uint32_t index, const char *msg, const char *dialogMessage)
{
    const char *v4; // [esp+4h] [ebp-Ch]
    bool abort_on_error; // [esp+Fh] [ebp-1h]

    if (scrVarPub.developer)
        goto LABEL_5;

    iassert(Scr_IsInOpcodeMemory(codePos));

    if (scrVmPub.terminal_error)
    {
    LABEL_5:
        if (scrVmPub.debugCode)
        {
            Com_Printf(CON_CHANNEL_PARSERSCRIPT, "%s\n", msg);
            if (!scrVmPub.terminal_error)
                return;
            goto error;
        }

        abort_on_error = scrVmPub.abort_on_error || scrVmPub.terminal_error;
        if (Scr_IgnoreErrors())
            abort_on_error = 0;

        RuntimeErrorInternal(abort_on_error ? 23 : 6, codePos, index, msg);

        if (abort_on_error)
        {
        error:
            if (scrVmPub.terminal_error)
                Scr_IgnoreLeaks();
            if (dialogMessage)
                v4 = dialogMessage;
            else
                v4 = "";
            if (dialogMessage)
                Com_Error((errorParm_t)(scrVmPub.terminal_error + 4), "script runtime error (see console for details) %s%s%s", msg, "\n", v4);
            else
                Com_Error((errorParm_t)(scrVmPub.terminal_error + 4), "script runtime error (see console for details) %s%s%s", msg, "", v4);
        }
    }
}

void __cdecl RuntimeErrorInternal(int channel, char *codePos, uint32_t index, const char *msg)
{
    int i; // [esp+4h] [ebp-4h]

    if (!Scr_IsInOpcodeMemory(codePos))
        MyAssertHandler(".\\script\\scr_parser.cpp", 1622, 0, "%s", "Scr_IsInOpcodeMemory( codePos )");
    Com_PrintError(channel, "\n******* script runtime error *******\n%s: ", msg);
    Scr_PrintPrevCodePos(channel, codePos, index);
    if (scrVmPub.function_count)
    {
        for (i = scrVmPub.function_count - 1; i >= 1; --i)
        {
            Com_PrintError(channel, "called from:\n");
            Scr_PrintPrevCodePos(
                CON_CHANNEL_DONT_FILTER,
                (char *)scrVmPub.function_frame_start[i].fs.pos,
                scrVmPub.function_frame_start[i].fs.localId == 0);
        }
        Com_PrintError(channel, "started from:\n");
        Scr_PrintPrevCodePos(CON_CHANNEL_DONT_FILTER, (char *)scrVmPub.function_frame_start[0].fs.pos, 1u);
    }
    Com_PrintError(channel, "************************************\n");
}

