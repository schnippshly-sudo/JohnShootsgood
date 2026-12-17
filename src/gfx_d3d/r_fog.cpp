#include <universal/q_shared.h>
#include "r_fog.h"
#include "r_init.h"

#include <universal/memfile.h>

namespace
{
    float s_t4VolumetricFog[9]{};
    bool s_t4VolumetricFogActive = false;
}

void __cdecl R_ClearFogs()
{
    memset(rg.fogSettings, 0, sizeof(rg.fogSettings));
    rg.fogIndex = 0;
    R_ClearT4VolumetricFog();
}

void __cdecl R_ClearT4VolumetricFog()
{
    memset(s_t4VolumetricFog, 0, sizeof(s_t4VolumetricFog));
    s_t4VolumetricFogActive = false;
}

void __cdecl R_SetFogFromServer(float start, uint8_t r, uint8_t g, uint8_t b, float density, uint8_t maxOpacity)
{
    rg.fogSettings[FOG_SERVER].color.packed = (r << 16) | (g << 8) | b | (static_cast<uint32_t>(maxOpacity) << 24);
    rg.fogSettings[FOG_SERVER].fogStart = start;
    rg.fogSettings[FOG_SERVER].density = density;
}

void __cdecl R_SetT4VolumetricFog(float start, float density, float heightDensity, float baseHeight,
    float red, float green, float blue, float colorScale, float maxOpacity)
{
    s_t4VolumetricFog[0] = start;
    s_t4VolumetricFog[1] = density;
    s_t4VolumetricFog[2] = heightDensity;
    s_t4VolumetricFog[3] = baseHeight;
    s_t4VolumetricFog[4] = red;
    s_t4VolumetricFog[5] = green;
    s_t4VolumetricFog[6] = blue;
    s_t4VolumetricFog[7] = colorScale;
    s_t4VolumetricFog[8] = maxOpacity;
    s_t4VolumetricFogActive = density > 0.0f;
}

bool __cdecl R_GetT4VolumetricFog(float *settings)
{
    if (!settings || !s_t4VolumetricFogActive)
        return false;
    memcpy(settings, s_t4VolumetricFog, sizeof(s_t4VolumetricFog));
    return true;
}

void __cdecl R_SwitchFog(uint32_t fogvar, int startTime, int transitionTime)
{
    iassert( (fogvar >= FOG_NONE && fogvar < FOG_COUNT) );
    rg.fogIndex = fogvar;
    if (rg.fogSettings[FOG_CURRENT].density == 0.0)
    {
        rg.fogSettings[FOG_LAST] = rg.fogSettings[rg.fogIndex];
        transitionTime = 0;
    }
    else
    {
        rg.fogSettings[FOG_LAST] = rg.fogSettings[2];
    }
    rg.fogSettings[FOG_TARGET] = rg.fogSettings[rg.fogIndex];
    if (transitionTime)
    {
        rg.fogSettings[FOG_TARGET].startTime = startTime;
        rg.fogSettings[FOG_TARGET].finishTime = transitionTime + startTime;
    }
    else
    {
        rg.fogSettings[FOG_TARGET].startTime = 0;
        rg.fogSettings[FOG_TARGET].finishTime = 0;
    }
}

void __cdecl R_ArchiveFogState(MemoryFile *memFile)
{
    static_assert(sizeof(GfxFog) * FOG_COUNT == 100);

    MemFile_ArchiveData(memFile, sizeof(GfxFog) * FOG_COUNT, rg.fogSettings);
    MemFile_ArchiveData(memFile, sizeof(int), &rg.fogIndex);
}

