#include <universal/q_shared.h>
#include "physicalmemory.h"

#include <Windows.h>
#include "assertive.h"
#include <qcommon/mem_track.h>
#include "q_shared.h"
#include <qcommon/qcommon.h>
#include <win32/win_local.h>

PhysicalMemory g_mem;
int g_overAllocatedSize;

namespace
{
uint32_t g_pmemArenaSize;
uint32_t g_pmemPeakUsedBytes;

const char *PMem_PoolName(uint32_t allocType)
{
    return allocType ? "high" : "low";
}

uint32_t PMem_CurrentFreeBytes()
{
    const uint32_t lowPos = g_mem.prim[0].pos;
    const uint32_t highPos = g_mem.prim[1].pos;
    return highPos >= lowPos ? highPos - lowPos : 0;
}

uint32_t PMem_CurrentUsedBytes()
{
    const uint32_t lowUsed = g_mem.prim[0].pos;
    const uint32_t highUsed = g_pmemArenaSize >= g_mem.prim[1].pos
        ? g_pmemArenaSize - g_mem.prim[1].pos
        : 0;
    return lowUsed + highUsed;
}

uint32_t PMem_AllocationBytes(const PhysicalMemoryPrim *prim, uint32_t allocType, uint32_t index)
{
    if (!prim || index >= prim->allocListCount)
        return 0;

    const uint32_t start = prim->allocList[index].pos;
    const uint32_t end = index + 1 < prim->allocListCount
        ? prim->allocList[index + 1].pos
        : prim->pos;
    if (allocType)
        return start >= end ? start - end : 0;
    return end >= start ? end - start : 0;
}

uint32_t PMem_AllocationBytes(const PhysicalMemoryPrim *prim, uint32_t allocType, const char *name)
{
    if (!prim || !name)
        return 0;

    for (uint32_t index = 0; index < prim->allocListCount; ++index)
    {
        if (prim->allocList[index].name == name)
            return PMem_AllocationBytes(prim, allocType, index);
    }
    return 0;
}

uint32_t PMem_QueryCommittedBytes()
{
    if (!g_mem.buf || !g_pmemArenaSize)
        return 0;

    const uintptr_t arenaStart = reinterpret_cast<uintptr_t>(g_mem.buf);
    const uintptr_t arenaEnd = arenaStart + g_pmemArenaSize;
    uintptr_t cursor = arenaStart;
    uint64_t committedBytes = 0;
    while (cursor < arenaEnd)
    {
        MEMORY_BASIC_INFORMATION info{};
        if (!VirtualQuery(reinterpret_cast<const void *>(cursor), &info, sizeof(info)))
            break;

        const uintptr_t regionStart = reinterpret_cast<uintptr_t>(info.BaseAddress);
        const uintptr_t regionEnd = regionStart + info.RegionSize;
        const uintptr_t overlapStart = regionStart > arenaStart ? regionStart : arenaStart;
        const uintptr_t overlapEnd = regionEnd < arenaEnd ? regionEnd : arenaEnd;
        if (info.State == MEM_COMMIT && overlapEnd > overlapStart)
            committedBytes += overlapEnd - overlapStart;
        if (regionEnd <= cursor)
            break;
        cursor = regionEnd;
    }
    return static_cast<uint32_t>(committedBytes);
}

void PMem_LogAllocOwners()
{
    for (uint32_t allocType = 0; allocType < 2; ++allocType)
    {
        const PhysicalMemoryPrim *const prim = &g_mem.prim[allocType];
        for (uint32_t index = 0; index < prim->allocListCount; ++index)
        {
            const PhysicalMemoryAllocation *const allocation = &prim->allocList[index];
            Com_Printf(
                CON_CHANNEL_SYSTEM,
                "[PMem] owner pool=%s slot=%u name=%s state=%s offset=0x%08X span=%u\n",
                PMem_PoolName(allocType),
                index,
                allocation->name ? allocation->name : "<freed-hole>",
                allocation->name ? "live" : "hole",
                allocation->pos,
                PMem_AllocationBytes(prim, allocType, index));
        }
    }
}

void PMem_LogBoundary(const char *event, const char *name, uint32_t allocType, uint32_t releasedBytes)
{
    const uint32_t usedBytes = PMem_CurrentUsedBytes();
    if (usedBytes > g_pmemPeakUsedBytes)
        g_pmemPeakUsedBytes = usedBytes;

    Com_Printf(
        CON_CHANNEL_SYSTEM,
        "[PMem] %s pool=%s zone=%s arena=%u reserved=%u committed=%u lowUsed=%u highUsed=%u used=%u free=%u peak=%u released=%u\n",
        event,
        PMem_PoolName(allocType),
        name ? name : "<none>",
        g_pmemArenaSize,
        g_pmemArenaSize,
        PMem_QueryCommittedBytes(),
        g_mem.prim[0].pos,
        g_pmemArenaSize >= g_mem.prim[1].pos ? g_pmemArenaSize - g_mem.prim[1].pos : 0,
        usedBytes,
        PMem_CurrentFreeBytes(),
        g_pmemPeakUsedBytes,
        releasedBytes);
}

void PMem_LogAllocationFailure(
    uint32_t size,
    uint32_t alignment,
    uint32_t type,
    uint32_t allocType,
    uint32_t alignedPos,
    uint32_t missingBytes)
{
    const PhysicalMemoryPrim *const prim = &g_mem.prim[allocType];
    Com_PrintError(
        CON_CHANNEL_SYSTEM,
        "[PMem] OOM owner=%s pool=%s blockType=%u request=%u alignment=%u arena=%u reserved=%u committed=%u lowCursor=%u alignedLow=%u highCursor=%u used=%u free=%u missing=%u peak=%u\n",
        prim->allocName ? prim->allocName : "<none>",
        PMem_PoolName(allocType),
        type,
        size,
        alignment,
        g_pmemArenaSize,
        g_pmemArenaSize,
        PMem_QueryCommittedBytes(),
        g_mem.prim[0].pos,
        alignedPos,
        g_mem.prim[1].pos,
        PMem_CurrentUsedBytes(),
        PMem_CurrentFreeBytes(),
        missingBytes,
        g_pmemPeakUsedBytes);
    PMem_LogAllocOwners();
}
}

void __cdecl PMem_Init()
{
#if defined(KISAK_MP) && defined(KISAK_UNIFIED_RUNTIME)
    // The retained IW3 MP common zones plus War Pig's retail campaign zone need
    // additional temporary asset memory while the native MP server loads it.
    constexpr uint32_t arenaSize = 256 * 1024 * 1024;
#else
    constexpr uint32_t arenaSize = 128 * 1024 * 1024;
#endif
    g_pmemArenaSize = arenaSize;
    g_pmemPeakUsedBytes = 0;
    auto *memory = static_cast<uint8_t *>(VirtualAlloc(nullptr, arenaSize, MEM_COMMIT, PAGE_READWRITE));
    PMem_InitPhysicalMemory(&g_mem, memory, arenaSize);
    Dvar_RegisterBool("pmem_diagnostics", false, DVAR_NOFLAG, "Log physical-memory zone allocation and unload boundaries");
}

void __cdecl PMem_DumpMemStats()
{
    double v0; // st7
    int FreeAmount; // eax
    double v2; // st7
    double v3; // st7
    signed int j; // [esp+8h] [ebp-14h]
    uint32_t i; // [esp+Ch] [ebp-10h]
    uint32_t top; // [esp+14h] [ebp-8h]
    uint32_t bottom; // [esp+18h] [ebp-4h]

    for (i = 0; i < g_mem.prim[1].allocListCount; ++i)
    {
        if (i == g_mem.prim[1].allocListCount - 1)
            bottom = g_mem.prim[1].pos;
        else
            bottom = g_mem.prim[1].allocList[i + 1].pos;
        v0 = ConvertToMB(g_mem.prim[1].allocList[i].pos - bottom);
        Com_Printf(CON_CHANNEL_SYSTEM, "%-18.18s %5.1f\n", g_mem.prim[1].allocList[i].name, v0);
    }
    FreeAmount = PMem_GetFreeAmount();
    v2 = ConvertToMB(FreeAmount);
    Com_Printf(CON_CHANNEL_SYSTEM, "free physical      %5.1f\n", v2);
    top = g_mem.prim[0].pos;
    for (j = g_mem.prim[0].allocListCount - 1; j >= 0; --j)
    {
        v3 = ConvertToMB(top - g_mem.prim[0].allocList[j].pos);
        Com_Printf(CON_CHANNEL_SYSTEM, "%-18.18s %5.1f\n", g_mem.prim[0].allocList[j].name, v3);
        top = g_mem.prim[0].allocList[j].pos;
    }
    Com_Printf(CON_CHANNEL_SYSTEM, "------------------------\n");
}

void __cdecl PMem_InitPhysicalMemory(PhysicalMemory *pmem, uint8_t *memory, uint32_t memorySize)
{
    if (!pmem)
        MyAssertHandler(".\\universal\\physicalmemory.cpp", 277, 0, "%s", "pmem");
    if (!memory)
        MyAssertHandler(".\\universal\\physicalmemory.cpp", 278, 0, "%s", "memory");
    memset((uint8_t *)pmem, 0, sizeof(PhysicalMemory));
    pmem->buf = memory;
    pmem->prim[1].pos = memorySize;
}

void __cdecl PMem_BeginAlloc(const char *name, uint32_t allocType)
{
    if (allocType >= 2)
        MyAssertHandler(
            ".\\universal\\physicalmemory.cpp",
            350,
            0,
            "allocType doesn't index PHYS_ALLOC_COUNT\n\t%i not in [0, %i)",
            allocType,
            2);
    PMem_BeginAllocInPrim(&g_mem.prim[allocType], name);
    if (Dvar_GetBool("pmem_diagnostics"))
        PMem_LogBoundary("begin", name, allocType, 0);
}

void __cdecl PMem_BeginAllocInPrim(PhysicalMemoryPrim *prim, const char *name)
{
    PhysicalMemoryAllocation *allocEntry; // [esp+0h] [ebp-4h]

    if (prim->allocName)
        MyAssertHandler(".\\universal\\physicalmemory.cpp", 332, 0, "%s", "!prim->allocName");
    if (prim->allocListCount >= 0x20)
        MyAssertHandler(".\\universal\\physicalmemory.cpp", 333, 0, "%s", "prim->allocListCount < MAX_PHYSICAL_ALLOCATIONS");
    prim->allocName = name;
    allocEntry = &prim->allocList[prim->allocListCount++];
    allocEntry->name = name;
    allocEntry->pos = prim->pos;
}

void __cdecl PMem_EndAlloc(const char *name, uint32_t allocType)
{
    if (allocType >= 2)
        MyAssertHandler(
            ".\\universal\\physicalmemory.cpp",
            378,
            0,
            "allocType doesn't index PHYS_ALLOC_COUNT\n\t%i not in [0, %i)",
            allocType,
            2);
    PMem_EndAllocInPrim(&g_mem.prim[allocType], name);
    if (Dvar_GetBool("pmem_diagnostics"))
        PMem_LogBoundary("end", name, allocType, 0);
}

void __cdecl PMem_EndAllocInPrim(PhysicalMemoryPrim *prim, const char *name)
{
    __int64 v2; // rax

    if (prim->allocName != name)
        MyAssertHandler(".\\universal\\physicalmemory.cpp", 364, 0, "%s", "prim->allocName == name");
    prim->allocName = 0;
    if (!prim->allocListCount)
        MyAssertHandler(".\\universal\\physicalmemory.cpp", 368, 0, "%s", "prim->allocListCount > 0");
    v2 = prim->pos - *(&prim->pos + 2 * prim->allocListCount);
    //track_physical_alloc((HIunsigned int(v2) ^ v2) - HIunsigned int(v2), name, 10);
}

void __cdecl PMem_Free(const char *name, uint32_t allocType)
{
    if (allocType >= 2)
        MyAssertHandler(
            ".\\universal\\physicalmemory.cpp",
            454,
            0,
            "allocType doesn't index PHYS_ALLOC_COUNT\n\t%i not in [0, %i)",
            allocType,
            2);
    const uint32_t beforeFree = PMem_CurrentFreeBytes();
    const bool foundAllocation = PMem_AllocationBytes(&g_mem.prim[allocType], allocType, name) != 0;
    PMem_FreeInPrim(&g_mem.prim[allocType], name);
    if (Dvar_GetBool("pmem_diagnostics"))
    {
        const uint32_t afterFree = PMem_CurrentFreeBytes();
        PMem_LogBoundary(
            foundAllocation ? "free" : "free-missing",
            name,
            allocType,
            afterFree >= beforeFree ? afterFree - beforeFree : 0);
        if (foundAllocation && afterFree == beforeFree)
            PMem_LogAllocOwners();
    }
}

void __cdecl PMem_FreeInPrim(PhysicalMemoryPrim *prim, const char *name)
{
    uint32_t allocIndex; // [esp+0h] [ebp-8h]

    for (allocIndex = 0; allocIndex < prim->allocListCount; ++allocIndex)
    {
        if (prim->allocList[allocIndex].name == name)
        {
            PMem_FreeIndex(prim, allocIndex);
            return;
        }
    }
}

void __cdecl PMem_FreeIndex(PhysicalMemoryPrim *prim, uint32_t allocIndex)
{
    __int64 v2; // rax
    const char *v3; // eax
    __int64 v4; // rax
    PhysicalMemoryAllocation *allocEntry; // [esp+0h] [ebp-Ch]
    const char *name; // [esp+4h] [ebp-8h]

    if (prim->allocName)
        MyAssertHandler(".\\universal\\physicalmemory.cpp", 394, 0, "%s", "!prim->allocName");
    allocEntry = &prim->allocList[allocIndex];
    name = allocEntry->name;
    if (!allocEntry->name)
        MyAssertHandler(".\\universal\\physicalmemory.cpp", 400, 0, "%s", "name");
    allocEntry->name = 0;
    if (allocIndex == prim->allocListCount - 1)
    {
        v4 = prim->pos - prim->allocList[allocIndex].pos;
        //track_physical_alloc(HIunsigned int(v4) - (HIunsigned int(v4) ^ v4), name, 10);
        do
        {
            prim->pos = allocEntry->pos;
            if (!prim->allocListCount)
                MyAssertHandler(".\\universal\\physicalmemory.cpp", 424, 0, "%s", "prim->allocListCount");
            if (!--prim->allocListCount)
                break;
            allocEntry = &prim->allocList[prim->allocListCount - 1];
        } while (!allocEntry->name);
    }
    else
    {
        if (allocIndex + 1 >= prim->allocListCount)
            MyAssertHandler(".\\universal\\physicalmemory.cpp", 408, 0, "%s", "allocIndex + 1 < prim->allocListCount");
        v2 = prim->allocList[allocIndex + 1].pos - prim->allocList[allocIndex].pos;
        //track_physical_alloc(HIunsigned int(v2) - (HIunsigned int(v2) ^ v2), name, 10);
        if (!alwaysfails)
        {
            v3 = va("freeing '%s' caused a memory hole\n", name);
            MyAssertHandler(".\\universal\\physicalmemory.cpp", 411, 0, v3);
        }
    }
}

int __cdecl PMem_GetOverAllocatedSize()
{
    return g_overAllocatedSize;
}

uint8_t *__cdecl PMem_Alloc(
    uint32_t size,
    uint32_t alignment,
    uint32_t type,
    uint32_t allocType)
{
    PhysicalMemoryPrim *prim; // [esp+10h] [ebp-Ch]
    uint32_t lowPos; // [esp+14h] [ebp-8h]
    uint32_t alignmenta; // [esp+28h] [ebp+Ch]

    prim = &g_mem.prim[allocType];
    if (!prim->allocName)
        MyAssertHandler(".\\universal\\physicalmemory.cpp", 536, 0, "%s", "prim->allocName");
    if (!size)
        MyAssertHandler(".\\universal\\physicalmemory.cpp", 537, 0, "%s", "size");
    if (!alignment)
        MyAssertHandler(".\\universal\\physicalmemory.cpp", 539, 0, "%s", "alignment");
    alignmenta = alignment - 1;
    if (allocType)
    {
        if (allocType != 1)
            MyAssertHandler(".\\universal\\physicalmemory.cpp", 633, 0, "%s", "allocType == PHYS_ALLOC_HIGH");
        lowPos = ~alignmenta & (g_mem.prim[allocType].pos - size);
        g_overAllocatedSize = g_mem.prim[0].pos - lowPos;
        if (g_overAllocatedSize > 0)
            Sys_OutOfMemErrorInternal(".\\universal\\physicalmemory.cpp", 641);
        g_mem.prim[allocType].pos = lowPos;
    }
    else
    {
        lowPos = ~alignmenta & (alignmenta + prim->pos);
        g_overAllocatedSize = size + lowPos - g_mem.prim[1].pos;
        if (g_overAllocatedSize > 0)
        {
            Com_PrintError(CON_CHANNEL_SYSTEM, "Need %i more bytes of ram for alloc to succeed\n", g_overAllocatedSize);
            PMem_LogAllocationFailure(size, alignment, type, allocType, lowPos, static_cast<uint32_t>(g_overAllocatedSize));
            Sys_OutOfMemErrorInternal(".\\universal\\physicalmemory.cpp", 608);
        }
        g_mem.prim[allocType].pos = size + lowPos;
    }
    const uint32_t usedBytes = PMem_CurrentUsedBytes();
    if (usedBytes > g_pmemPeakUsedBytes)
        g_pmemPeakUsedBytes = usedBytes;
    return &g_mem.buf[lowPos];
}

uint8_t *__cdecl PMem_TryAlloc(
    uint32_t size,
    uint32_t alignment,
    uint32_t type,
    uint32_t allocType)
{
    (void)type;
    if (!g_mem.buf || allocType > 1 || !size || !alignment || (alignment & (alignment - 1)))
        return nullptr;

    PhysicalMemoryPrim *const prim = &g_mem.prim[allocType];
    if (!prim->allocName)
        return nullptr;

    uint32_t lowPos;
    if (allocType)
    {
        if (prim->pos < size)
            return nullptr;
        lowPos = ~(alignment - 1) & (prim->pos - size);
        if (lowPos < g_mem.prim[0].pos)
            return nullptr;
        prim->pos = lowPos;
    }
    else
    {
        if (prim->pos > UINT32_MAX - (alignment - 1))
            return nullptr;
        lowPos = ~(alignment - 1) & (prim->pos + (alignment - 1));
        const uint32_t highPos = g_mem.prim[1].pos;
        if (lowPos > highPos || size > highPos - lowPos)
            return nullptr;
        prim->pos = lowPos + size;
    }

    return &g_mem.buf[lowPos];
}

uint32_t __cdecl PMem_GetFreeAmount()
{
    return g_mem.prim[1].pos - g_mem.prim[0].pos;
}

