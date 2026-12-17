#include <universal/q_shared.h>
#include "database.h"
#include "db_disk32.h"
#if defined(_M_X64)
#include "db_disk32_load.h"
#include "db_disk32_load_internal.h"
#include "db_stream.h"
#endif

#include <qcommon/threads.h>
#include <win32/win_local.h>
#include <universal/com_files.h>
#include <universal/physicalmemory.h>

#include <cstddef>
#include <cstdint>

#include <gfx_d3d/r_image.h>
#include <gfx_d3d/r_buffers.h>

//uint32_t volatile g_loadingAssets      828e3f3c     db_file_load.obj
//int32_t marker_db_file_load  828e3f40     db_file_load.obj

struct DB_LoadData // sizeof=0x68
{                                       // ...
    void* f;                            // ...
    const char* filename;               // ...
    XZoneMemory* zoneMem;               // ...
    int32_t outstandingReads;               // ...
    OVERLAPPED overlapped;             // ...
    z_stream_s stream;                  // ...
    uint8_t* compressBufferStart; // ...
    uint8_t* compressBufferEnd; // ...
    void(__cdecl* interrupt)();        // ...
    int32_t allocType;                      // ...
#if defined(_M_X64)
    DWORD readError;
    DWORD readBytes;
    bool readComplete;
    bool inflateStarted;
#endif
};

#ifdef KISAK_MP
bool g_minimumFastFileLoaded;
#elif KISAK_SP
bool g_anyFastFileLoaded;
#endif

DB_LoadData g_load;
LONG g_loadedSize;
LONG g_loadedExternalBytes;
volatile int32_t g_totalSize;
volatile int32_t g_totalExternalBytes;
int32_t g_trackLoadProgress;

#if defined(_M_X64)
uint8_t *__cdecl DB_AllocZoneNative(size_t size, size_t alignment)
{
    // Zone loads run inside PMem_BeginAlloc/PMem_EndAlloc. Allocating here
    // makes native-only mirrors and pointer arrays share the zone lifetime
    // without changing any serialized block sizes or stream offsets.
    if (!g_load.f || !g_load.zoneMem || !size || size > UINT32_MAX || !alignment || alignment > UINT32_MAX)
    {
        Com_PrintError(CON_CHANNEL_SYSTEM,
            "Native fastfile allocation rejected: zone=%s bytes=%zu alignment=%zu fileOpen=%d zoneActive=%d\n",
            g_load.filename ? g_load.filename : "<none>", size, alignment, g_load.f != nullptr, g_load.zoneMem != nullptr);
        return nullptr;
    }
    auto *storage = PMem_TryAlloc(
        static_cast<uint32_t>(size),
        static_cast<uint32_t>(alignment),
        4,
        static_cast<uint32_t>(g_load.allocType));
    if (!storage)
        Com_PrintError(CON_CHANNEL_SYSTEM,
            "Native fastfile PMem allocation failed: zone=%s bytes=%zu alignment=%zu free=%u allocType=%d\n",
            g_load.filename ? g_load.filename : "<none>", size, alignment, PMem_GetFreeAmount(), g_load.allocType);
    return storage;
}
#endif

XAssetList g_varXAssetList;

// --- file-local forward declarations (moved out of database.h) ---
static void __cdecl DB_CancelLoadXFile();
static int32_t DB_WaitXFileStage();
static void DB_ReadXFileStage();
static int32_t __cdecl DB_ReadData();
#if defined(_M_IX86)
static void Load_XAssetListCustom();
static void __cdecl Load_XAssetArrayCustom(int32_t count);
#endif

void __cdecl DB_CancelLoadXFile()
{
#if defined(_M_X64)
    if (g_load.f)
    {
        if (g_load.outstandingReads)
        {
            CancelIoEx(g_load.f, &g_load.overlapped);
            while (!g_load.readComplete)
                SleepEx(INFINITE, TRUE);
            g_load.outstandingReads = 0;
        }
        if (g_load.inflateStarted)
            DB_AuthLoad_InflateEnd(&g_load.stream);
        CloseHandle(g_load.f);
        g_load.f = nullptr;
        g_load.inflateStarted = false;
    }
#else
    if (g_load.compressBufferStart)
    {
        while (g_load.outstandingReads)
            DB_WaitXFileStage();
        DB_AuthLoad_InflateEnd(&g_load.stream);
        if (!g_load.f)
            MyAssertHandler(".\\database\\db_file_load.cpp", 165, 0, "%s", "g_load.f");
        CloseHandle(g_load.f);
    }
#endif
}

#if defined(_M_X64)
void DB_AbortNativeFileLoad()
{
    DB_CancelLoadXFile();
    DB_ClearNativeStreams();
    g_varXAssetList = {};
    varXAsset = nullptr;
}
#endif

int32_t DB_WaitXFileStage()
{
    int32_t result; // eax

    if (!g_load.f)
        MyAssertHandler(".\\database\\db_file_load.cpp", 278, 0, "%s", "g_load.f");
    if (g_load.outstandingReads <= 0)
        MyAssertHandler(".\\database\\db_file_load.cpp", 280, 0, "%s", "g_load.outstandingReads > 0");
#if defined(_M_X64)
    if (!g_load.outstandingReads)
        Com_Error(ERR_DROP, "Truncated fastfile '%s'", g_load.filename);
    while (!g_load.readComplete)
        SleepEx(INFINITE, TRUE);
    --g_load.outstandingReads;
    if (g_load.readError != ERROR_SUCCESS || !g_load.readBytes)
        Com_Error(ERR_DROP, "Cannot read fastfile '%s' (error %lu)", g_load.filename, g_load.readError);
    g_load.stream.avail_in += g_load.readBytes;
    return InterlockedIncrement(&g_loadedSize);
#else
    --g_load.outstandingReads;
    SleepEx(0xFFFFFFFF, 1);
    result = InterlockedIncrement(&g_loadedSize);
    g_load.stream.avail_in += 0x40000;
    return result;
#endif
}

void __cdecl DB_LoadedExternalData(int32_t size)
{
    InterlockedExchangeAdd(&g_loadedExternalBytes, size);
}

double __cdecl DB_GetLoadedFraction()
{
    double loadedBytesInternal; // [esp+14h] [ebp-20h]
    double totalBytesInternal; // [esp+1Ch] [ebp-18h]
    double loadedBytesExternal; // [esp+24h] [ebp-10h]
    double totalBytesExternal; // [esp+2Ch] [ebp-8h]

    if (!g_totalSize)
        return 0.0;
    totalBytesInternal = (double)g_totalSize * 262144.0;
    loadedBytesInternal = (double)g_loadedSize * 262144.0;
    if (loadedBytesInternal < 0.0)
        MyAssertHandler(".\\database\\db_file_load.cpp", 341, 0, "%s", "loadedBytesInternal >= 0");
    if (totalBytesInternal < loadedBytesInternal)
        loadedBytesInternal = totalBytesInternal;
    totalBytesExternal = (double)g_totalExternalBytes;
    loadedBytesExternal = (double)g_loadedExternalBytes;
    if (totalBytesExternal < loadedBytesExternal)
        loadedBytesExternal = totalBytesExternal;
    return (float)((loadedBytesInternal + loadedBytesExternal) / (totalBytesInternal + totalBytesExternal));
}

void __cdecl DB_LoadXFileData(uint8_t *pos, uint32_t size)
{
    const char *v2; // eax
    uint32_t err; // [esp+0h] [ebp-4h]

    iassert(size);
    iassert(g_load.f);
    iassert(!g_load.stream.avail_out);

#if defined(_M_X64)
    if (size == 12 && db::disk32_load::g_currentAssetIndex == 5566)
    {
        Com_Printf(CON_CHANNEL_SYSTEM,
            "Sound-list input probe before inflate: totalIn=%llu totalOut=%llu nextInOffset=%llu availIn=%u readOffset=%llu nextBytes=%02X%02X%02X%02X%02X%02X%02X%02X%02X%02X%02X%02X%02X%02X%02X%02X.\n",
            static_cast<unsigned long long>(g_load.stream.total_in),
            static_cast<unsigned long long>(g_load.stream.total_out),
            static_cast<unsigned long long>(g_load.stream.next_in - g_load.compressBufferStart),
            g_load.stream.avail_in,
            static_cast<unsigned long long>(g_load.overlapped.Offset),
            g_load.stream.next_in[0], g_load.stream.next_in[1], g_load.stream.next_in[2], g_load.stream.next_in[3],
            g_load.stream.next_in[4], g_load.stream.next_in[5], g_load.stream.next_in[6], g_load.stream.next_in[7],
            g_load.stream.next_in[8], g_load.stream.next_in[9], g_load.stream.next_in[10], g_load.stream.next_in[11],
            g_load.stream.next_in[12], g_load.stream.next_in[13], g_load.stream.next_in[14], g_load.stream.next_in[15]);
    }
#endif
    g_load.stream.next_out = pos;
    g_load.stream.avail_out = size;
    while (1)
    {
        if (!g_load.stream.avail_in)
            goto LABEL_19;
        err = DB_AuthLoad_Inflate(&g_load.stream, 2);
        if (err >= 2)
        {
            KISAK_NULLSUB();
            DB_CancelLoadXFile();
            Com_Error(ERR_DROP, "Fastfile for zone '%s' appears corrupt or unreadable (code %i.)", g_load.filename, err + 110);
        }
        if (g_load.f)
        {
            if ((uint32_t)(g_load.stream.next_in - g_load.compressBufferStart) > 0x80000)
                MyAssertHandler(
                    ".\\database\\db_file_load.cpp",
                    392,
                    0,
                    "%s",
                    "static_cast< unsigned >( g_load.stream.next_in - g_load.compressBufferStart ) <= FILE_BUFFER_SIZE * 2");
            if (g_load.stream.next_in == g_load.compressBufferEnd)
                g_load.stream.next_in = g_load.compressBufferStart;
        }
        if (!g_load.stream.avail_out)
            break;
        if (err)
        {
            v2 = va("Invalid fast file '%s' (%d != Z_OK)", g_load.filename, err);
            MyAssertHandler(".\\database\\db_file_load.cpp", 402, 0, "%s\n\t%s", "err == Z_OK", v2);
        }
    LABEL_19:
        DB_WaitXFileStage();
        DB_ReadXFileStage();
    }
#if defined(_M_X64)
    if (size == 12 && db::disk32_load::g_currentAssetIndex == 5566)
    {
        Com_Printf(CON_CHANNEL_SYSTEM,
            "Sound-list inflate probe: pos=%p streamPos=%p block0=%p stream=%u size=%u totalIn=%llu totalOut=%llu nextInOffset=%llu availIn=%u readOffset=%llu readComplete=%d readBytes=%lu bytes=%02X%02X%02X%02X%02X%02X%02X%02X%02X%02X%02X%02X nextBytes=%02X%02X%02X%02X%02X%02X%02X%02X%02X%02X%02X%02X%02X%02X%02X%02X.\n",
            pos, g_streamPos, g_streamZoneMem->blocks[0].data, g_streamPosIndex, size,
            static_cast<unsigned long long>(g_load.stream.total_in),
            static_cast<unsigned long long>(g_load.stream.total_out),
            static_cast<unsigned long long>(g_load.stream.next_in - g_load.compressBufferStart),
            g_load.stream.avail_in,
            static_cast<unsigned long long>(g_load.overlapped.Offset),
            g_load.readComplete ? 1 : 0, static_cast<unsigned long>(g_load.readBytes),
            pos[0], pos[1], pos[2], pos[3], pos[4], pos[5],
            pos[6], pos[7], pos[8], pos[9], pos[10], pos[11],
            g_load.stream.next_in[0], g_load.stream.next_in[1], g_load.stream.next_in[2], g_load.stream.next_in[3],
            g_load.stream.next_in[4], g_load.stream.next_in[5], g_load.stream.next_in[6], g_load.stream.next_in[7],
            g_load.stream.next_in[8], g_load.stream.next_in[9], g_load.stream.next_in[10], g_load.stream.next_in[11],
            g_load.stream.next_in[12], g_load.stream.next_in[13], g_load.stream.next_in[14], g_load.stream.next_in[15]);
    }
    // The header and root are read into locals outside the stream blocks.
    if (DB_IsZoneRangeValid(pos, size))
    {
        const auto status = DB_MarkStreamRangeMaterialized(pos, size);
        if (status != db::relocation::Status::Ok)
            Com_Error(ERR_DROP, "Cannot track fast-file read: %s", db::relocation::StatusName(status));
    }
#endif
}

uint64_t __cdecl DB_GetCurrentFastFileOutputByteCount()
{
    return static_cast<uint64_t>(g_load.stream.total_out);
}

uint64_t __cdecl DB_GetCurrentFastFileInputByteCount()
{
    return static_cast<uint64_t>(g_load.stream.total_in);
}

void DB_ReadXFileStage()
{
    if (g_load.f)
    {
        if (g_load.outstandingReads)
            MyAssertHandler(".\\database\\db_file_load.cpp", 254, 0, "%s", "!g_load.outstandingReads");
        if (!DB_ReadData() && GetLastError() != 38)
            Com_Error(ERR_DROP, "Read error of file '%s'", g_load.filename);
    }
}

int32_t __cdecl DB_ReadData()
{
    uint8_t *fileBuffer; // [esp+0h] [ebp-4h]

    if (!g_load.compressBufferStart)
        MyAssertHandler(".\\database\\db_file_load.cpp", 188, 0, "%s", "g_load.compressBufferStart");
    if (!g_load.f)
        MyAssertHandler(".\\database\\db_file_load.cpp", 189, 0, "%s", "g_load.f");
    if (g_load.interrupt)
        g_load.interrupt();
    fileBuffer = &g_load.compressBufferStart[g_load.overlapped.Offset % 0x80000];
    Sys_WaitDatabaseThread();
#if defined(_M_X64)
    g_load.readComplete = false;
#endif
    if (!ReadFileEx(g_load.f, fileBuffer, 0x40000u, &g_load.overlapped, DB_FileReadCompletion))
        return 0;
    ++g_load.outstandingReads;
    g_load.overlapped.Offset += 0x40000;
    return 1;
}

void __stdcall DB_FileReadCompletion(
    DWORD dwErrorCode,
    DWORD dwNumberOfBytesTransfered,
    _OVERLAPPED *lpOverlapped)
{
#if defined(_M_X64)
    if (lpOverlapped == &g_load.overlapped)
    {
        g_load.readError = dwErrorCode;
        g_load.readBytes = dwNumberOfBytesTransfered;
        g_load.readComplete = true;
    }
#endif
}

void __cdecl DB_LoadDelayedImages()
{
    uint32_t copyIter; // [esp+0h] [ebp-4h]

    DB_EnumXAssets(ASSET_TYPE_IMAGE, (void(__cdecl *)(XAssetHeader, void *))R_DelayLoadImage, 0, 0);
    for (copyIter = 0; copyIter < g_copyInfoCount; ++copyIter)
    {
        if (g_copyInfo[copyIter]->asset.type == ASSET_TYPE_IMAGE)
            R_DelayLoadImage(g_copyInfo[copyIter]->asset.header);
    }
}

void __cdecl DB_FinishGeometryBlocks(XZoneMemory *zoneMem)
{
    if (zoneMem->lockedVertexData)
    {
        R_FinishStaticVertexBuffer((IDirect3DVertexBuffer9*)zoneMem->vertexBuffer);
        zoneMem->lockedVertexData = 0;
    }
    if (zoneMem->lockedIndexData)
    {
        R_FinishStaticIndexBuffer((IDirect3DIndexBuffer9*)zoneMem->indexBuffer);
        zoneMem->lockedIndexData = 0;
    }
}

void __cdecl DB_LoadXFileInternal()
{
    int32_t err; // [esp+8h] [ebp-4Ch]
    bool fileIsSecure; // [esp+Fh] [ebp-45h]
    uint32_t version; // [esp+10h] [ebp-44h]
    db::iw3_envelope::XFile file;
    int32_t fileSize; // [esp+40h] [ebp-14h]
    const char *failureReason; // [esp+44h] [ebp-10h]
    char magic[8]; // [esp+48h] [ebp-Ch] BYREF

    iassert(g_load.f);
    DB_ReadXFileStage();
    if (!g_load.outstandingReads)
        Com_Error(ERR_DROP, "Fastfile for zone '%s' is empty.", g_load.filename);
    DB_WaitXFileStage();
    DB_ReadXFileStage();
#if defined(_M_X64)
    if (g_load.stream.avail_in < sizeof(magic) + sizeof(version))
        Com_Error(ERR_DROP, "Truncated fastfile header for '%s'", g_load.filename);
#endif
    if (g_load.stream.avail_in < 8)
        MyAssertHandler(".\\database\\db_file_load.cpp", 598, 0, "%s", "sizeof( magic ) <= g_load.stream.avail_in");
    *(uint32_t *)magic = *(uint32_t *)g_load.stream.next_in;
    *(uint32_t *)&magic[4] = *((uint32_t *)g_load.stream.next_in + 1);
    g_load.stream.next_in += 8;
    g_load.stream.avail_in -= 8;
    if (memcmp(magic, "IWff0100", 8u) && memcmp(magic, "IWffu100", 8u))
    {
        KISAK_NULLSUB();
        Com_Error(ERR_DROP, "Fastfile for zone '%s' is corrupt or unreadable.", g_load.filename);
    }
    iassert(sizeof(version) <= g_load.stream.avail_in);
    version = *(uint32_t *)g_load.stream.next_in;
    g_load.stream.next_in += 4;
    g_load.stream.avail_in -= 4;
    if (version != 5)
    {
        if (version >= 5)
            Com_Error(
                ERR_DROP,
                "Fastfile for zone '%s' is newer than client executable (version %d, expecting %d)",
                g_load.filename,
                version,
                5);
        else
            Com_Error(
                ERR_DROP,
                "Fastfile for zone '%s' is out of date (version %d, expecting %d)",
                g_load.filename,
                version,
                5);
    }
    fileIsSecure = memcmp(magic, "IWffu100", 8u) != 0;
#if defined(_M_X64)
    err = fileIsSecure ? Z_STREAM_ERROR : DB_AuthLoad_InflateInit(&g_load.stream, false);
    g_load.inflateStarted = err == Z_OK;
#else
    err = DB_AuthLoad_InflateInit(&g_load.stream, fileIsSecure);
#endif
    failureReason = fileIsSecure ? "authenticated file not supported" : (err ? "init failed" : nullptr);
    if (failureReason)
    {
        KISAK_NULLSUB();
        DB_CancelLoadXFile();
        Com_Error(ERR_DROP, "Fastfile for zone '%s' could not be loaded (%s)", g_load.filename, failureReason);
    }
    
    DB_LoadXFileData(reinterpret_cast<uint8_t *>(&file), sizeof(file));
    if (g_trackLoadProgress)
    {
        fileSize = GetFileSize(g_load.f, 0);
        if (file.externalSize + fileSize >= 0x100000)
        {
            g_totalSize = (fileSize + 0x3FFFF) / 0x40000 - g_loadedSize;
            g_loadedSize = 0;
            g_totalExternalBytes = file.externalSize - g_loadedExternalBytes;
            g_loadedExternalBytes = 0;
        }
    }
    DB_AllocXZoneMemory(file.blockSize, g_load.filename, g_load.zoneMem, g_load.allocType);
    DB_InitStreams(g_load.zoneMem);
#if defined(_M_X64)
    DB_LoadXAssetListDisk32(&g_varXAssetList);
#else
    Load_XAssetListCustom();
    DB_PushStreamPos(4);
    if (varXAssetList->assets)
    {
        varXAssetList->assets = AllocLoad_FxElemVisStateSample();
        varXAsset = varXAssetList->assets;
        Load_XAssetArrayCustom(varXAssetList->assetCount);
    }
    DB_PopStreamPos();
#endif
    DB_FinishGeometryBlocks(g_load.zoneMem);
    Load_DelayStream();
    DB_LoadDelayedImages();
    --g_loadingAssets;
    iassert(g_load.compressBufferStart);
    Com_Printf(CON_CHANNEL_FILES, "Loaded zone '%s'\n", g_load.filename);
#ifdef KISAK_MP
    if (!g_minimumFastFileLoaded)
        g_minimumFastFileLoaded = I_stricmp("localized_code_post_gfx_mp", g_load.filename) == 0;
#elif KISAK_SP
	g_anyFastFileLoaded = true;
#endif
    DB_CancelLoadXFile();
#if defined(_M_X64)
    DB_ClearNativeStreams();
#endif
}

bool __cdecl DB_IsMinimumFastFileLoaded()
{
#ifdef KISAK_MP
    return g_minimumFastFileLoaded;
#elif KISAK_SP
	return g_anyFastFileLoaded;
#endif
}

#if defined(_M_IX86)
void Load_XAssetListCustom()
{
    varXAssetList = &g_varXAssetList;
    
    DB_LoadXFileData((uint8_t *)&g_varXAssetList, sizeof(XAssetList));
    DB_PushStreamPos(4);
    varScriptStringList = &varXAssetList->stringList;
    Load_ScriptStringList(0);
    DB_PopStreamPos();
}

void __cdecl Load_XAssetArrayCustom(int32_t count)
{
    XAsset *var; // [esp+0h] [ebp-8h]
    int32_t i; // [esp+4h] [ebp-4h]

    Load_Stream(1, (uint8_t *)varXAsset, 8 * count);
    var = varXAsset;
    for (i = 0; i < count; ++i)
    {
        varXAsset = var;
        Load_XAsset(0);
        ++var;
    }
}

#endif

void __cdecl DB_ResetZoneSize(int32_t trackLoadProgress)
{
    g_totalSize = 0;
    g_loadedSize = 0;
    g_totalExternalBytes = 0;
    g_loadedExternalBytes = 0;
    g_trackLoadProgress = trackLoadProgress;
}

void __cdecl DB_LoadXFile(
    const char *path,
    void *f,
    const char *filename,
    XZoneMemory *zoneMem,
    void(__cdecl *interrupt)(),
    uint8_t *buf,
    int32_t allocType)
{
    if (((uintptr_t)buf & 3) != 0)
        MyAssertHandler(".\\database\\db_file_load.cpp", 749, 0, "%s", "!(reinterpret_cast< psize_int >( buf ) & 3)");
    memset((uint8_t *)&g_load, 0, sizeof(g_load));
    g_load.f = f;
    g_load.filename = filename;
    g_load.zoneMem = zoneMem;
    g_load.interrupt = interrupt;
    g_load.allocType = allocType;
    if (g_load.compressBufferStart)
        MyAssertHandler(".\\database\\db_file_load.cpp", 762, 0, "%s", "!g_load.compressBufferStart");
    if (!g_load.f)
        MyAssertHandler(".\\database\\db_file_load.cpp", 764, 0, "%s", "g_load.f");
    if (!buf)
        MyAssertHandler(".\\database\\db_file_load.cpp", 766, 0, "%s", "buf");
    g_load.compressBufferStart = buf;
    g_load.compressBufferEnd = buf + 0x80000;
    g_load.stream.next_in = buf;
    g_load.stream.avail_in = 0;
}

