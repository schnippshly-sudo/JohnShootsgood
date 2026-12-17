#include <universal/q_shared.h>
#include "database.h"
#if defined(_M_X64)
#include "db_stream.h"
#include "db_validation.h"
#include <script/scr_stringlist.h>
#endif


#if defined(_M_X64)
void __cdecl Load_Stream(bool atStreamStart, uint8_t *ptr, int32_t size)
{
    if (size < 0 || atStreamStart != (ptr == DB_GetStreamPos()))
    {
        Com_Error(ERR_DROP, "Invalid fast-file stream request (start %d, size %d)", atStreamStart, size);
        return;
    }
    if (atStreamStart && size)
    {
        if (!DB_IsStreamRangeValid(ptr, static_cast<uint32_t>(size)))
        {
            Com_Error(ERR_DROP, "Fast-file read of %d bytes exceeds stream block %u", size, g_streamPosIndex);
            return;
        }
        if (g_streamPosIndex - 1 < 3)
        {
            if (g_streamPosIndex == 1)
            {
                memset(ptr, 0, size);
                const db::relocation::Status materialized =
                    DB_MarkStreamRangeMaterialized(ptr, static_cast<uint32_t>(size));
                if (materialized != db::relocation::Status::Ok)
                {
                    Com_Error(
                        ERR_DROP,
                        "Cannot record zero-filled fast-file range: %s",
                        db::relocation::StatusName(materialized));
                    return;
                }
            }
            else
            {
                if (g_streamDelayIndex >= ARRAY_COUNT(g_streamDelayArray))
                {
                    Com_Error(ERR_DROP, "Fast-file delayed stream table overflow");
                    return;
                }
                g_streamDelayArray[g_streamDelayIndex].ptr = ptr;
                g_streamDelayArray[g_streamDelayIndex++].size = size;
            }
        }
        else
        {
            DB_LoadXFileData(ptr, size);
        }
        DB_IncStreamPos(size);
    }
}

void __cdecl Load_StreamArray(bool atStreamStart, uint8_t *ptr, int32_t count, uint32_t stride)
{
    int32_t byteCount = 0;
    if (!db::validation::CheckedArrayBytes(count, stride, &byteCount))
    {
        Com_Error(ERR_DROP, "Invalid fast-file array size (count %d, stride %u)", count, stride);
        return;
    }
    Load_Stream(atStreamStart, ptr, byteCount);
}

void __cdecl Load_DelayStream()
{
    uint32_t index; // [esp+4h] [ebp-8h]

    if (g_streamDelayIndex > ARRAY_COUNT(g_streamDelayArray))
    {
        Com_Error(ERR_DROP, "Invalid fast-file delayed stream count %u", g_streamDelayIndex);
        return;
    }

    for (index = 0; index < g_streamDelayIndex; ++index)
    {
        if (g_streamDelayArray[index].size < 0
            || !DB_IsZoneRangeValid(
                g_streamDelayArray[index].ptr,
                static_cast<uint32_t>(g_streamDelayArray[index].size)))
        {
            Com_Error(ERR_DROP, "Invalid fast-file delayed stream span %u", index);
            return;
        }
        DB_LoadXFileData((unsigned char*)g_streamDelayArray[index].ptr, g_streamDelayArray[index].size);
    }
    g_streamDelayIndex = 0;
}

#else
void __cdecl Load_Stream(bool atStreamStart, uint8_t *ptr, int32_t size)
{
    iassert(atStreamStart == (ptr == DB_GetStreamPos()));
    if (atStreamStart && size)
    {
        if (g_streamPosIndex - 1 < 3)
        {
            if (g_streamPosIndex == 1)
            {
                memset(ptr, 0, size);
            }
            else
            {
                bcassert(g_streamDelayIndex, ARRAY_COUNT(g_streamDelayArray));
                g_streamDelayArray[g_streamDelayIndex].ptr = ptr;
                g_streamDelayArray[g_streamDelayIndex++].size = size;
            }
        }
        else
        {
            DB_LoadXFileData(ptr, size);
        }
        DB_IncStreamPos(size);
    }
}

void __cdecl Load_DelayStream()
{
    uint32_t index; // [esp+4h] [ebp-8h]

    for (index = 0; index < g_streamDelayIndex; ++index)
        DB_LoadXFileData((unsigned char*)g_streamDelayArray[index].ptr, g_streamDelayArray[index].size);
}

#endif

void __cdecl DB_ConvertOffsetToAlias(uint32_t *data)
{
    uint32_t offset; // [esp+0h] [ebp-8h]

    offset = *data;
    iassert((offset && (offset != -1) && (offset != -2)));
    *data = *(uint32_t *)&g_streamZoneMem->blocks[(offset - 1) >> 28].data[(offset - 1) & 0xFFFFFFF];
}

void __cdecl DB_ConvertOffsetToPointer(void *data)
{
	uint32_t offset;
	void *resolvedPointer;
	// The stream token on disk remains 32-bit, while destination pointer slots
	// in the AMD64 runtime are pointer-sized. Read the token, then publish the
	// full native pointer into the destination slot.
	memcpy(&offset, data, sizeof(offset));
	resolvedPointer = &g_streamZoneMem->blocks[(offset - 1) >> 28].data[(offset - 1) & 0xFFFFFFF];
	memcpy(data, &resolvedPointer, sizeof(resolvedPointer));
}

#if defined(_M_X64)
uint32_t __cdecl Load_XStringCustom(char **str)
{
    uint8_t *pos; // [esp+0h] [ebp-8h]
    int32_t length = 0;

    if (!str || !*str)
    {
        Com_Error(ERR_DROP, "Invalid fast-file string pointer");
        return 0;
    }

    for (pos = reinterpret_cast<uint8_t *>(*str); ; ++pos)
    {
        if (length == (std::numeric_limits<int32_t>::max)() || !DB_IsStreamRangeValid(pos, 1))
        {
            Com_Error(ERR_DROP, "Unterminated fast-file string exceeds stream block");
            return 0;
        }
        DB_LoadXFileData(pos, 1u);
        ++length;
        if (!*pos)
            break;
    }
    DB_IncStreamPos(length);
    const db::relocation::Status registered = DB_RegisterStreamCString(
        *str,
        static_cast<uint32_t>(length));
    if (registered != db::relocation::Status::Ok)
    {
        Com_Error(
            ERR_DROP,
            "Cannot register fast-file string extent: %s",
            db::relocation::StatusName(registered));
        return 0;
    }
    return static_cast<uint32_t>(length);
}

static uint32_t DB_InternNativeScriptString(const char *text, uint32_t byteCount)
{
    if (!db::validation::CanInternString(byteCount))
        Com_Error(ERR_DROP, "Fast-file script string exceeds the runtime length limit");
    const uint32_t id = SL_GetString(text, 4u);
    if (id > UINT16_MAX)
        Com_Error(ERR_DROP, "Fast-file script string exceeds the runtime ID limit");
    return id;
}

void __cdecl Load_TempStringCustom(char **str)
{
    const uint32_t count = Load_XStringCustom(str);
    *str = reinterpret_cast<char *>(static_cast<uintptr_t>(DB_InternNativeScriptString(*str, count)));
}

void __cdecl DB_ConvertOffsetToTempString(uint32_t *data, db::relocation::BlockMask allowedBlocks)
{
    uintptr_t pointer = 0;
    uint32_t byteCount = 0;
    const auto status = DB_ResolveOffsetCString({*data}, allowedBlocks, &pointer, &byteCount);
    if (status != db::relocation::Status::Ok)
        Com_Error(ERR_DROP, "Invalid fast-file script-string offset: %s", db::relocation::StatusName(status));
    *data = DB_InternNativeScriptString(reinterpret_cast<const char *>(pointer), byteCount);
}
#else
void __cdecl Load_XStringCustom(char **str)
{
    uint8_t *pos; // [esp+0h] [ebp-8h]
    char *s; // [esp+4h] [ebp-4h]

    s = *str;
    for (pos = (uint8_t *)*str; ; ++pos)
    {
        DB_LoadXFileData(pos, 1u);
        if (!*pos)
            break;
    }
    DB_IncStreamPos(pos - (uint8_t *)s + 1);
}

void __cdecl Load_TempStringCustom(char **str)
{
    const char * string; // [esp+0h] [ebp-4h]

    Load_XStringCustom(str);
    if (*str)
        string = (const char*)SL_GetString(*str, 4u); // KISAKTODO: this seems way wrong but it's what the decomp is showing
    else
        string= 0;
    *str = (char *)string;
}


#endif
