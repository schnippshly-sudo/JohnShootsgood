#pragma once

#include <cstdint>

struct T4OatGfxWorldView;
struct IW4OatMapView;
struct GfxViewInfo;
struct GfxBackEndData;
struct GfxDrawSurfListArgs;
struct GfxSunShadowPartition;
struct Material;
struct FxElemDef;
struct FxEffectDef;
struct GfxImage;
struct snd_alias_list_t;
namespace T4 { struct Material; struct GfxLightDef; }

bool R_T4Preview_SetWorld(const T4OatGfxWorldView *worldView);
bool R_IW4Preview_SetWorld(const IW4OatMapView *worldView);
Material *R_T4Preview_GetHudImage(const char *imageName);
const GfxImage *R_T4Preview_GetIW4ModelImage(const char *imageName);
Material *R_T4Preview_GetFxMaterial(const T4::Material *source, bool forDecal = false);
Material *R_T4Preview_GetXModelMaterial(const T4::Material *source);
struct GfxLightDef;
GfxLightDef *R_T4Preview_GetLightDef(const T4::GfxLightDef *source);
Material *R_T4Preview_RegisterUiMaterial(const T4::Material *source);
bool R_T4Preview_PlayUiSoundAlias(unsigned int localClientNum, const char *aliasName);
snd_alias_list_t *R_T4Preview_GetUiSoundAliasList(const char *aliasName);
snd_alias_list_t *R_T4Preview_GetSoundAliasList(const char *aliasName);
void R_T4Preview_RestartUiMusicAfterRendererRestart();
void R_T4Preview_RefreshUiMusic();
struct Font_s;
Font_s *R_T4Preview_RegisterUiFont(const char *fontName);
void R_T4Preview_PrepareUiMaterials();
bool R_T4Preview_CanConvertT4Effects();
// Add converted T4 model/effect materials to the shared IW3 material-sort table.
unsigned int R_T4Preview_AppendNativeMaterials(Material **materials, unsigned int count, unsigned int capacity);
void R_T4Preview_PrepareEffects();
const FxEffectDef *R_T4Preview_GetEffect(const char *effectName);
void R_T4Preview_StartEffects(int localClientNum);
void R_T4Preview_UpdateEffects(int localClientNum, int time);
void R_T4Preview_TriggerExploder(int localClientNum, int time, int signedId);
void R_T4Preview_BeginDynamicModels();
bool R_T4Preview_QueueDynamicModel(const char *modelName, const float origin[3], const float angles[3]);
bool R_T4Preview_QueueDynamicModelAxis(const char *modelName, const float origin[3], const float axis[3][3]);
bool R_T4Preview_QueueDynamicBrushModel(uint32_t modelIndex, const float origin[3], const float axis[3][3]);
const char *R_T4Preview_GetDestroyedBarrelModelName();
bool R_T4Preview_PlayBarrelEffect(int localClientNum, unsigned int effectRole, const float origin[3], const float angles[3], int time);
void R_T4Preview_PlayBarrelSound(unsigned int effectRole, int barrelEntityNum, const float origin[3]);
void R_T4Preview_ClearSoundAliases();
struct SndT4Bus;
const SndT4Bus &R_T4Preview_GetSoundBus(unsigned int flags);
struct SndT4AliasPolicy;
const SndT4AliasPolicy *R_T4Preview_GetSoundAliasPolicy(const char *aliasName);
const GfxImage *R_T4Preview_GetOutdoorImage();
const GfxImage *R_T4Preview_GetReflectionProbeImage(uint32_t probeIndex);
uint32_t R_T4Preview_CalcReflectionProbeIndex(const float origin[3]);
const float (*R_T4Preview_GetOutdoorLookupMatrix())[4];
bool R_T4Preview_IsLineEffectElement(const FxElemDef *element);
float R_T4Preview_GetWindInfluence(const FxElemDef *element);
void R_T4Preview_SetCompassRange(float range);
void R_T4Preview_SetPlayerCamera(const float origin[3], const float axis[3][3], float tanHalfFovY);
void R_T4Preview_RegisterDvars();
void R_T4Preview_Draw();
void R_T4Preview_DrawGameScene(bool preserveSceneDepth = false, const GfxViewInfo *viewInfo = nullptr);
bool R_T4Scene_EmitSurfaces(const GfxViewInfo *viewInfo);
bool R_T4Scene_HasSubmitted(const GfxBackEndData *data);
bool R_T4Scene_NeedsFloatZ(const GfxBackEndData *data);
unsigned int R_T4Scene_DrawSurfaces(const GfxDrawSurfListArgs *args);
void R_T4Scene_DrawSunShadowCasters(const GfxViewInfo *viewInfo, const struct GfxSunShadowPartition *partition);
void R_T4Preview_ReleaseForDeviceReset();
void R_T4Preview_ReleaseDeviceResourcesPreserveWorld();
void R_T4Preview_Shutdown();
