#include <database/db_t4_oat_adapter.h>
#include <gfx_d3d/r_t4_preview.h>

// The shared renderer exposes T4 provider branches, but the unified SP runtime
// deliberately remains IW3-only. These stubs keep those renderer seams inert.
bool DB_IsT4WorldSession(const char *)
{
	return false;
}

bool DB_IsT4WorldWithIW3Gameplay(const char *)
{
	return false;
}

bool DB_T4OatGetSun(float[3], float[3])
{
	return false;
}

const T4OatMapProviderView *DB_T4OatGetMapProviderView()
{
	return nullptr;
}

bool R_T4Preview_PlayBarrelEffect(int, unsigned int, const float[3], const float[3], int)
{
	return false;
}

void R_T4Preview_PlayBarrelSound(unsigned int, int, const float[3])
{
}

void R_T4Preview_Draw()
{
}

void R_T4Preview_DrawGameScene(bool, const GfxViewInfo *)
{
}

Material *R_T4Preview_GetXModelMaterial(const T4::Material *)
{
	return nullptr;
}

bool R_T4Scene_EmitSurfaces(const GfxViewInfo *)
{
	return false;
}

bool R_T4Scene_HasSubmitted(const GfxBackEndData *)
{
	return false;
}

bool R_T4Scene_NeedsFloatZ(const GfxBackEndData *)
{
	return false;
}

unsigned int R_T4Scene_DrawSurfaces(const GfxDrawSurfListArgs *)
{
	return 0;
}

void R_T4Scene_DrawSunShadowCasters(const GfxViewInfo *, const GfxSunShadowPartition *)
{
}
