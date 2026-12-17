#pragma once

#include <cstdint>
#include <string>
#include <vector>

// Runtime-owned, layout-neutral lighting and sky metadata copied from an
// IW4MS GfxWorld. Texture indices address IW4OatMapView::renderTextures.
// Entries are keyed by the source IW4 surface index so renderer-side sorting
// and validation do not break the association.
struct IW4OatLightingSurface
{
    uint32_t sourceSurfaceIndex = 0;
    uint32_t primaryTextureIndex = 0xFFFFFFFFu;
    uint32_t secondaryTextureIndex = 0xFFFFFFFFu;
    uint8_t lightmapIndex = 0xFF;
    uint8_t primaryLightIndex = 0;
    uint32_t stateBits0 = 0;
    uint32_t stateBits1 = 0;
    bool usesLightmap = false;
    uint32_t materialIndex = UINT32_MAX;
    uint32_t reflectionTextureIndex = UINT32_MAX;
};

struct IW4OatWorldMaterial
{
    uint32_t normalTexture = UINT32_MAX;
    uint32_t detailTexture = UINT32_MAX;
    uint32_t specularTexture = UINT32_MAX;
    uint8_t normalSampler = 0;
    uint8_t detailSampler = 0;
    uint8_t specularSampler = 0;
    bool detailIsNormalMap = false;
    float detailScale[2]{};
    float envMapParms[4]{};
};

struct IW4OatSunLight
{
    float direction[3]{};
    float color[3]{};
    bool valid = false;
};

struct IW4OatSky
{
    uint32_t sourceSkyIndex = 0;
    uint32_t imageTextureIndex = 0xFFFFFFFFu;
    std::vector<uint32_t> sourceSurfaceIndices;
};

struct IW4OatRenderEnvironment
{
    std::vector<IW4OatLightingSurface> lightingSurfaces;
    std::vector<IW4OatSky> skies;
    std::vector<IW4OatSunLight> sunLights;
    std::vector<IW4OatWorldMaterial> worldMaterials;
};

// Layout-neutral gameplay values copied from an IW4 WeaponCompleteDef. The
// source zone owns all OAT pointers; callers receive owned strings/scalars so
// the shared CoD4 WeaponDef adapter never aliases a foreign 64-bit structure.
struct IW4OatWeaponGameplayData
{
    std::string sourceZone;
    std::string internalName;
    std::string displayName;
    std::string ammoName;
    std::string clipName;
    std::string sharedAmmoCapName;
    std::string altWeaponName;
    std::vector<std::string> animationNames;
    std::vector<std::string> viewModelNames;
    std::string handModelName;
    std::vector<std::string> worldModelNames;
    int weaponType = -1;
    int weaponClass = -1;
    int penetrateType = -1;
    int impactType = -1;
    int inventoryType = -1;
    int fireType = -1;
    int offhandClass = -1;
    int stance = -1;
    int ammoCounterClip = -1;
    int playerAnimType = 0;
    int startAmmo = 0;
    int maxAmmo = 0;
    int clipSize = 0;
    int shotCount = 0;
    int sharedAmmoCap = 0;
    int damage = 0;
    int playerDamage = 0;
    int meleeDamage = 0;
    int damageType = 0;
    int fireDelay = 0;
    int meleeDelay = 0;
    int meleeChargeDelay = 0;
    int detonateDelay = 0;
    int rechamberTime = 0;
    int rechamberBoltTime = 0;
    int holdFireTime = 0;
    int detonateTime = 0;
    int meleeTime = 0;
    int meleeChargeTime = 0;
    int fireTime = 0;
    int reloadTime = 0;
    int reloadEmptyTime = 0;
    int reloadAddTime = 0;
    int reloadStartTime = 0;
    int reloadStartAddTime = 0;
    int reloadEndTime = 0;
    int dropTime = 0;
    int raiseTime = 0;
    int altDropTime = 0;
    int altRaiseTime = 0;
    int quickDropTime = 0;
    int quickRaiseTime = 0;
    int firstRaiseTime = 0;
    int emptyRaiseTime = 0;
    int emptyDropTime = 0;
    int adsTransInTime = 0;
    int adsTransOutTime = 0;
    float adsZoomFov = 0.0f;
    float adsZoomInFrac = 0.0f;
    float adsZoomOutFrac = 0.0f;
    float autoAimRange = 0.0f;
    float aimAssistRange = 0.0f;
    float aimAssistRangeAds = 0.0f;
    float aimPadding = 0.0f;
    float enemyCrosshairRange = 0.0f;
    float moveSpeedScale = 1.0f;
    float adsMoveSpeedScale = 1.0f;
    float sprintDurationScale = 1.0f;
    float hipSpreadStandMin = 0.0f;
    float hipSpreadDuckedMin = 0.0f;
    float hipSpreadProneMin = 0.0f;
    float hipSpreadStandMax = 0.0f;
    float hipSpreadDuckedMax = 0.0f;
    float hipSpreadProneMax = 0.0f;
    float hipSpreadDecayRate = 0.0f;
    float hipSpreadFireAdd = 0.0f;
    float hipSpreadTurnAdd = 0.0f;
    float hipSpreadMoveAdd = 0.0f;
    float adsSpread = 0.0f;
    float adsAimPitch = 0.0f;
    float adsCrosshairInFrac = 0.0f;
    float adsCrosshairOutFrac = 0.0f;
    float minDamageRange = 0.0f;
    float maxDamageRange = 0.0f;
    float minDamage = 0.0f;
    float minPlayerDamage = 0.0f;
    std::vector<float> locationDamageMultipliers;
    bool rifleBullet = false;
    bool armorPiercing = false;
    bool boltAction = false;
    bool aimDownSight = false;
    bool rechamberWhileAds = false;
    bool noAdsWhenMagEmpty = false;
    bool avoidDropCleanup = false;
    bool cancelAutoHolsterWhenEmpty = false;
    bool suppressAmmoReserveDisplay = false;
    bool enhanced = false;
    bool noPartialReload = false;
    bool segmentedReload = false;
    bool blocksProne = false;
    bool silenced = false;
};

// Only values needed by IW4 precacheVehicle are copied here. The OAT-owned
// VehicleDef and its pointers remain inside their source zone.
struct IW4OatVehiclePrecacheData
{
    std::string sourceZone;
    std::string name;
    std::string turretWeaponName;
};

// Layout-neutral subset consumed by JSG's shared MP vehicle runtime. All
// strings and scalar values are copied while the OAT zone owns the VehicleDef;
// no IW4 pointers or struct layout escape the database adapter.
struct IW4OatVehicleRuntimeData
{
    std::string sourceZone;
    std::string name;
    std::string turretWeaponName;
    int type = -1;
    int quadBarrel = 0;
    int bulletDamage = 0;
    int armorPiercingDamage = 0;
    int grenadeDamage = 0;
    int projectileDamage = 0;
    int projectileSplashDamage = 0;
    int heavyExplosiveDamage = 0;
    float texScrollScale = 0.0f;
    float topSpeed = 0.0f;
    float accel = 0.0f;
    float rotRate = 0.0f;
    float rotAccel = 0.0f;
    float maxBodyPitch = 0.0f;
    float maxBodyRoll = 0.0f;
    float collisionDamage = 0.0f;
    float collisionSpeed = 0.0f;
    float suspensionTravel = 0.0f;
    float engineSndSpeed = 0.0f;
    float turretHorizSpanLeft = 0.0f;
    float turretHorizSpanRight = 0.0f;
    float turretVertSpanUp = 0.0f;
    float turretVertSpanDown = 0.0f;
    float turretRotRate = 0.0f;
};

// The returned view is adapter-owned and remains valid for the same lifetime
// as DB_IW4OatGetMapView(); both are replaced together on map activation or
// cleared together by DB_IW4OatShutdown().
const IW4OatRenderEnvironment *DB_IW4OatGetRenderEnvironment();
bool DB_IW4OatReadRawFile(const char *name, std::string &contents, const char *&source);
bool DB_IW4OatHasXModel(const char *name);
bool DB_IW4OatGetWeaponGameplayData(const char *name, IW4OatWeaponGameplayData &data, std::string &error);
bool DB_IW4OatGetVehiclePrecacheData(const char *name, IW4OatVehiclePrecacheData &data, std::string &error);
bool DB_IW4OatGetVehicleRuntimeData(const char *name, IW4OatVehicleRuntimeData &data, std::string &error);
