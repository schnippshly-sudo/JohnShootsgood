#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

class Zone;
class ZoneAssetPools;
struct XAnimParts;
struct XModel;
struct GfxLightGrid;
struct snd_alias_list_t;

namespace T4
{
    struct ComWaterCell;
    struct GfxWorld;
    struct GfxWorldVertex;
    struct GfxSurface;
    struct GfxLightDef;
    struct cplane_s;
    struct clipMap_t;
    struct MapEnts;
    struct PathData;
    struct XModel;
    struct WeaponDef;
    struct Material;
    struct GfxImage;
    struct Font_s;
    struct MenuList;
    struct LocalizeEntry;
    struct FxEffectDef;
    struct MaterialTechniqueSet;
    struct snd_alias_list_t;
    struct SndDriverGlobals;
    struct FlameTable;
}

namespace IW4MS
{
    struct GfxWorld;
    struct clipMap_t;
    struct MapEnts;
    struct GameWorldSp;
}

struct T4OatEffectPlacement
{
    std::string assetName;
    float origin[3]{};
    float angles[3]{};
    float delay = 0.0f;
    bool loop = false;
    int exploderId = 0;
};

struct T4OatExplodableBarrelAssets
{
    std::vector<std::string> modelNames;
    std::vector<std::string> effectNames;
    std::vector<std::string> soundAliasNames;
    std::string destroyedModelName;
    std::string ignitionSoundAlias;
    std::string explosionSoundAlias;
    std::string fuseSoundAlias;
};

struct T4OatSpawnPoint
{
    std::string className;
    std::string targetName;
    std::string team;
    std::string gameType;
    size_t sourceEntityIndex = 0;
    float origin[3]{};
    float angles[3]{};
};

struct T4OatWeaponScriptMetadata
{
    std::string weaponType;
    std::string weaponClass;
    std::string inventoryType;
    std::string fireType;
    int clipType = 0;
    int clipSize = 0;
    int startAmmo = 0;
    int maxAmmo = 0;
    bool semiAuto = false;
    bool boltAction = false;
};

// Layout-neutral flame-table view. The original T4 table remains owned by
// the retained OAT zone; only the fields the native stream simulation needs
// are copied here. Material and sound names retain their T4 asset identity.
struct T4OatFlameTableData
{
    const T4::FlameTable *source = nullptr;
    const char *name = nullptr;
    const char *materials[8]{};
    const T4::Material *materialAssets[8]{};
    const char *sounds[4]{};
    float streamChunkMaxSize = 0.0f;
    float streamChunkSpeed = 0.0f;
    float streamChunkDuration = 0.0f;
    float streamFuelLength = 0.0f;
    float streamFuelNumSegments = 0.0f;
    float streamFuelSizeStart = 0.0f;
    float streamFuelSizeEnd = 0.0f;
    float streamFuelAnimLoopTime = 0.0f;
    float streamFlameLength = 0.0f;
    float streamFlameNumSegments = 0.0f;
    float streamFlameSizeStart = 0.0f;
    float streamFlameSizeEnd = 0.0f;
    float streamFlameAnimLoopTime = 0.0f;
    float collisionSpeedScale = 0.0f;
    float collisionVolumeScale = 0.0f;
};

// Layout-neutral gameplay values copied from a retained original T4 WeaponDef.
// Asset-name pointers remain valid while the T4 map zones are retained. T4
// model, material, sound and effect references remain in the T4 asset domain.
struct T4OatWeaponGameplayData
{
    T4OatWeaponScriptMetadata script;
    const char *accuracyGraphNames[2]{};
    std::vector<std::array<float, 2>> accuracyGraphs[2];
    std::string sourceZoneName;
    const char *internalName = nullptr;
    const char *displayName = nullptr;
    const char *ammoName = nullptr;
    const char *clipName = nullptr;
    const char *sharedAmmoCapName = nullptr;
    const char *altWeaponName = nullptr;
    const char *useHintString = nullptr;
    const char *dropHintString = nullptr;
    std::vector<const char *> viewModelNames;
    const char *handModelName = nullptr;
    std::vector<const char *> worldModelNames;
    const char *viewFlashEffectName = nullptr;
    const char *worldFlashEffectName = nullptr;
    const char *viewShellEjectEffectName = nullptr;
    const char *worldShellEjectEffectName = nullptr;
    const char *viewLastShotEjectEffectName = nullptr;
    const char *worldLastShotEjectEffectName = nullptr;
    const char *fireSoundName = nullptr;
    const char *fireSoundPlayerName = nullptr;
    const char *lastShotSoundName = nullptr;
    const char *lastShotSoundPlayerName = nullptr;
    const char *emptyFireSoundName = nullptr;
    const char *emptyFireSoundPlayerName = nullptr;
    const char *reloadSoundName = nullptr;
    const char *reloadSoundPlayerName = nullptr;
    const char *reloadEmptySoundName = nullptr;
    const char *reloadEmptySoundPlayerName = nullptr;
    const char *reloadStartSoundName = nullptr;
    const char *reloadStartSoundPlayerName = nullptr;
    const char *reloadEndSoundName = nullptr;
    const char *reloadEndSoundPlayerName = nullptr;
    const char *raiseSoundName = nullptr;
    const char *raiseSoundPlayerName = nullptr;
    const char *firstRaiseSoundName = nullptr;
    const char *firstRaiseSoundPlayerName = nullptr;
    const char *putawaySoundName = nullptr;
    const char *putawaySoundPlayerName = nullptr;
    const char *meleeSwipeSoundName = nullptr;
    const char *meleeSwipeSoundPlayerName = nullptr;
    const char *meleeHitSoundName = nullptr;
    const char *pickupSoundName = nullptr;
    const char *pickupSoundPlayerName = nullptr;
    const char *ammoPickupSoundName = nullptr;
    const char *ammoPickupSoundPlayerName = nullptr;
    const char *reticleCenterMaterialName = nullptr;
    const char *reticleSideMaterialName = nullptr;
    std::vector<const char *> animationNames;
    std::vector<float> locationDamageMultipliers;
    T4OatFlameTableData flameTableFirstPerson;
    T4OatFlameTableData flameTableThirdPerson;
    int playerAnimType = 0;
    int penetrateType = 0;
    int impactType = 0;
    int offhandClass = 0;
    int stance = 0;
    int sharedAmmoCap = 0;
    int ammoCounterClip = 0;
    int shotCount = 0;
    int damage = 0;
    bool unlimitedAmmo = false;
    int playerDamage = 0;
    int meleeDamage = 0;
    int damageType = 0;
    int damageDuration = 0;
    int damageInterval = 0;
    int fireDelay = 0;
    int meleeDelay = 0;
    int meleeChargeDelay = 0;
    int fireTime = 0;
    int rechamberTime = 0;
    int rechamberBoltTime = 0;
    int meleeTime = 0;
    int meleeChargeTime = 0;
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
    int reloadAmmoAdd = 0;
    int reloadStartAdd = 0;
    int dropAmmoMin = 0;
    int dropAmmoMax = 0;
    int minDamage = 0;
    int minPlayerDamage = 0;
    float maxDamageRange = 0.0f;
    float minDamageRange = 0.0f;
    float autoAimRange = 0.0f;
    float aimAssistRange = 0.0f;
    float aimAssistRangeAds = 0.0f;
    float aimPadding = 0.0f;
    float enemyCrosshairRange = 0.0f;
    float moveSpeedScale = 0.0f;
    float adsMoveSpeedScale = 0.0f;
    float sprintDurationScale = 0.0f;
    float adsZoomFov = 0.0f;
    float adsZoomInFrac = 0.0f;
    float adsZoomOutFrac = 0.0f;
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

// A layout-neutral copy of a WaW primary-light record. WaW ComPrimaryLight
// is larger than the CoD4 structure and has different field offsets, so code
// shared with the IW3 game must read this view instead of casting the asset.
struct T4OatPrimaryLight
{
    uint8_t type = 0;
    uint8_t canUseShadowMap = 0;
    uint8_t exponent = 0;
    float color[3]{};
    float dir[3]{};
    float origin[3]{};
    float radius = 0.0f;
    float cosHalfFovOuter = 0.0f;
    float cosHalfFovInner = 0.0f;
    float cosHalfFovExpanded = 0.0f;
    float rotationLimit = 1.0f;
    float translationLimit = 0.0f;
    std::string defName;
};

enum class T4OatPrimaryLightStatus : uint8_t
{
    NOT_FOUND,
    VALID,
    INVALID
};

enum class T4OatWeaponScriptMetadataStatus : uint8_t
{
    NOT_FOUND,
    VALID,
    INVALID
};

struct T4OatMapProviderView
{
    const T4::clipMap_t *clipMap = nullptr;
    const T4::MapEnts *mapEnts = nullptr;
    const void *pathNodes = nullptr;
    const T4::PathData *pathData = nullptr;
    const Zone *pathNodeScriptStringZone = nullptr;
    std::string clipMapAssetName;
    std::string mapEntsAssetName;
    std::string gameWorldSpAssetName;
    uint32_t pathNodeCount = 0;
    uint32_t planeCount = 0;
    uint32_t staticModelCount = 0;
    uint32_t materialCount = 0;
    uint32_t brushSideCount = 0;
    uint32_t brushEdgeCount = 0;
    uint32_t nodeCount = 0;
    uint32_t leafCount = 0;
    uint32_t leafBrushNodeCount = 0;
    uint32_t leafBrushCount = 0;
    uint32_t vertexCount = 0;
    uint32_t brushVertexCount = 0;
    uint32_t triangleIndexCount = 0;
    uint32_t triangleCount = 0;
    uint32_t borderCount = 0;
    uint32_t partitionCount = 0;
    uint32_t aabbTreeCount = 0;
    uint32_t subModelCount = 0;
    uint32_t brushCount = 0;
    uint32_t entityTextLength = 0;
    uint32_t selectedSpawnIndex = 0;
    bool hasSelectedSpawnPoint = false;
    bool hasWorldBounds = false;
    bool selectedSpawnInsideWorldBounds = false;
    float worldMins[3]{};
    float worldMaxs[3]{};
    std::vector<T4OatSpawnPoint> spawnPoints;
};

enum class MapWorldProvider : uint8_t
{
    IW3,
    T4,
    IW2,
    IW4,
};

enum class MapGameplayProvider : uint8_t
{
    None,
    IW3,
    T4Coop,
};

// Session policy is deliberately separate from the asset and gameplay
// providers above. Castle, for example, uses T4 world data with IW3 MP rules.
enum class MapRuleSet : uint8_t
{
    IW3Multiplayer,
    IW3Campaign,
    T4Multiplayer,
    T4Zombies,
    T4Campaign,
    IW4Campaign,
};

enum class MapScriptDialect : uint8_t
{
    IW3Multiplayer,
    IW3Campaign,
    T4Multiplayer,
    T4Coop,
    IW4Campaign,
};

enum class MapWireProfile : uint8_t
{
    StockIW3,
    ExtendedEntityIds,
};

enum MapGameplayCapability : uint32_t
{
    MAP_CAPABILITY_NONE = 0,
    MAP_CAPABILITY_MULTIPLAYER = 1u << 0,
    MAP_CAPABILITY_CAMPAIGN = 1u << 1,
    MAP_CAPABILITY_HUMAN_ACTORS = 1u << 2,
    MAP_CAPABILITY_ZOMBIE_ACTORS = 1u << 3,
    MAP_CAPABILITY_VEHICLES = 1u << 4,
    MAP_CAPABILITY_HELICOPTERS = 1u << 5,
    MAP_CAPABILITY_TURRETS = 1u << 6,
};

enum MapInitializationResource : uint32_t
{
    MAP_INIT_NONE = 0,
    MAP_INIT_WORLD_ASSETS = 1u << 0,
    MAP_INIT_GAMEPLAY_ASSETS = 1u << 1,
    MAP_INIT_MAP_SCRIPTS = 1u << 2,
    MAP_INIT_ANIMATION = 1u << 3,
    MAP_INIT_NAVIGATION = 1u << 4,
    MAP_INIT_CAMPAIGN_STATE = 1u << 5,
};

struct MapSessionDescriptor
{
    bool active = false;
    MapWorldProvider worldProvider = MapWorldProvider::IW3;
    MapGameplayProvider gameplayProvider = MapGameplayProvider::None;
    MapRuleSet ruleSet = MapRuleSet::IW3Multiplayer;
    MapScriptDialect scriptDialect = MapScriptDialect::IW3Multiplayer;
    MapWireProfile wireProfile = MapWireProfile::StockIW3;
    uint32_t gameplayCapabilities = MAP_CAPABILITY_NONE;
    uint32_t requiredInitializationResources = MAP_INIT_NONE;
    std::string contentProfile;
    std::string mapName;
    std::string gameplayAssetZone;
    std::string savedGameplayGametype;
};

struct IW4OatClipMapCounts
{
    uint32_t planes = 0;
    uint32_t staticModels = 0;
    uint32_t materials = 0;
    uint32_t brushSides = 0;
    uint32_t brushEdges = 0;
    uint32_t nodes = 0;
    uint32_t leafs = 0;
    uint32_t leafBrushNodes = 0;
    uint32_t leafBrushes = 0;
    uint32_t leafSurfaces = 0;
    uint32_t vertices = 0;
    uint32_t triangles = 0;
    uint32_t borders = 0;
    uint32_t partitions = 0;
    uint32_t aabbTrees = 0;
    uint32_t subModels = 0;
    uint32_t brushes = 0;
    uint32_t staticModelNodes = 0;
    uint32_t dynamicEntities[2]{};
};

struct IW4OatRenderVertex
{
    float xyz[3]{};
    uint32_t color = 0xFFFFFFFF;
    float texCoord[2]{};
    float lightmapCoord[2]{};
    float normal[3]{};
    float tangent[4]{};
};

struct IW4OatRenderSurface
{
    uint32_t firstIndex = 0;
    uint32_t indexCount = 0;
    uint32_t sourceSurfaceIndex = 0;
    uint32_t textureIndex = 0xFFFFFFFFu;
    // IW4 and IW3/T4 use the same two 32-bit D3D9 state-bit layout. These are
    // copied values, not an IW4 Material pointer, so renderer lifetime remains
    // independent of the source Zone's internal asset structs.
    uint32_t stateBits0 = 0;
    uint32_t stateBits1 = 0;
    uint8_t samplerState = 0;
    uint8_t sortKey = 0;
    bool usesVertexLighting = false;
    // Shadow proxies remain in the geometry stream even when excluded from
    // scene color. Shadow state is taken from the authored build technique.
    bool shadowOnly = false;
    bool hasShadowBuildTechnique = false;
    uint32_t shadowStateBits0 = 0;
    uint32_t shadowStateBits1 = 0;
    uint32_t fallbackStateBits0 = 0;
    uint32_t fallbackStateBits1 = 0;
    bool isDecal = false;
    uint8_t cameraRegion = 0;
};

struct IW4OatRenderTexture
{
    std::string name;
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t mipCount = 0;
    int format = 0;
    uint8_t mapType = 0;
    std::vector<uint8_t> data;
};

// IW4MS data stays in its own OAT Zone. This validated metadata view is
// intentionally distinct from T4OatGfxWorldView and IW3 XAsset layouts.
struct IW4OatMapView
{
    float minimapCorners[2][2]{};
    unsigned minimapCornerCount = 0;
    const Zone *zone = nullptr;
    const ZoneAssetPools *assetRegistry = nullptr;
    const IW4MS::GfxWorld *world = nullptr;
    const IW4MS::clipMap_t *clipMap = nullptr;
    const IW4MS::MapEnts *mapEnts = nullptr;
    const IW4MS::GameWorldSp *gameWorldSp = nullptr;
    std::string worldAssetName;
    std::string clipMapAssetName;
    std::string mapEntsAssetName;
    uint32_t vertexCount = 0;
    uint32_t indexCount = 0;
    uint32_t surfaceCount = 0;
    uint32_t entityStringSize = 0;
    IW4OatClipMapCounts collisionCounts{};
    std::vector<T4OatSpawnPoint> spawnPoints;
    std::string iw3TdmEntityText;
    std::string iw4CampaignEntityText;
    std::vector<IW4OatRenderVertex> renderVertices;
    std::vector<uint32_t> renderIndices;
    std::vector<IW4OatRenderSurface> renderSurfaces;
    std::vector<IW4OatRenderTexture> renderTextures;
    uint32_t skippedRenderSurfaceCount = 0;
    uint32_t unresolvedRenderTextureSurfaceCount = 0;
    size_t assetCount = 0;
};

// This view points into the active OpenAssetTools Zone. The Zone owner is held
// by the adapter and the view remains valid until another T4 Zone is loaded or
// the adapter is explicitly shut down. T4 assets are not cast to or registered
// as IW3 assets.
struct T4OatGfxWorldView
{
    const Zone *zone;
    const ZoneAssetPools *assetRegistry;
    const T4::GfxWorld *world;
    const T4::GfxWorldVertex *vertices;
    const uint16_t *indices;
    const T4::GfxSurface *surfaces;
    const T4::cplane_s *planes;
    const uint16_t *nodes;
    uint32_t vertexCount;
    uint32_t indexCount;
    uint32_t surfaceCount;
    uint32_t planeCount;
    uint32_t nodeCount;
    size_t assetCount;
    const T4::ComWaterCell *waterCells;
    int32_t waterMinX;
    int32_t waterMinY;
    uint32_t waterWidth;
    uint32_t waterHeight;

    // Coordinates are simulation grid samples, with 16 samples per authored cell.
    bool GetWaterCellNeighbors(int sampleX, int sampleY,
        const T4::ComWaterCell *(&cells)[4]) const;
};

bool DB_T4OatLoadZone(const std::string &fastfilePath, const std::string &worldAssetName, std::string &error);
bool DB_IW4OatLoadZone(const std::string &fastfilePath, const std::string &worldAssetName, std::string &error);
const IW4OatMapView *DB_IW4OatGetMapView();
bool DB_IW4OatGetGlassPieces(const char *name, std::vector<uint32_t> &pieceIndices, std::string &error);
bool DB_IW4OatGetGlassPieceCount(uint32_t &pieceCount, std::string &error);
bool DB_IW4OatDestroyGlassPiece(uint32_t pieceIndex, int32_t atTime, const float direction[3], std::string &error);
bool DB_IW4OatIsGlassPieceDestroyed(uint32_t pieceIndex, bool &destroyed, std::string &error);
bool DB_IW4OatCaptureGlassRuntime(std::vector<uint8_t> &state, std::string &error);
bool DB_IW4OatRestoreGlassRuntime(std::span<const uint8_t> state, std::string &error);
// Returns an IW3-layout copy with IW4 zone script strings remapped. Full IW4
// delta quaternions are rejected until their semantics can be represented.
XAnimParts *DB_IW4OatAcquireXAnim(const char *name, std::string &error);
bool DB_IW4OatHasXModel(const char *name);
bool DB_IW4OatHasSoundAlias(const char *name);
snd_alias_list_t *DB_IW4OatAcquireSoundAlias(const char *name, std::string &error);
// Runtime-owned IW3-layout XModel with remapped bone strings, copied LOD
// surfaces, collision data, bind pose, and bounds from an IW4MS model asset.
XModel *DB_IW4OatAcquireSkeletalXModel(const char *name, std::string &error);
bool DB_IW4OatIsSkeletalXModel(const XModel *model);
bool DB_IW4OatPrepareSkeletalXModelMaterials(const XModel *model, std::string &error);
unsigned int DB_IW4OatAppendRuntimeMaterials(struct Material **materials,
    unsigned int count, unsigned int capacity);
void DB_IW4OatClearRuntimeAssetCache();
bool DB_IW4OatWeaponHasThermalScope(const char *name, bool &hasThermalScope, std::string &error);
struct IW4OatTurretBarrelSpinSettings
{
    bool enabled = false;
    float turnsPerSecond = 0.0f;
    float upSeconds = 0.0f;
    float downSeconds = 0.0f;
};
bool DB_IW4OatGetTurretBarrelSpinSettings(const char *name,
    IW4OatTurretBarrelSpinSettings &settings, std::string &error);
void DB_IW4OatShutdown();
bool DB_T4OatLoadFrontend(const std::string &wawInstallPath, std::string &error);
bool DB_T4OatLoadMultiplayerHudAssets(const std::string &wawInstallPath, std::string &error);
bool DB_T4OatFrontendLoaded();
const T4::MenuList *DB_T4OatFindFrontendMenuList(const char *name);
struct MenuList;
void DB_T4OatResetFrontendUi();
MenuList *DB_T4OatBuildFrontendMenuList(const char *name);
const T4::Font_s *DB_T4OatFindFrontendFont(const char *name);
const char *DB_T4OatFindFrontendLocalizeValue(const char *name);
const T4::Material *DB_T4OatFindFrontendMaterial(const char *name);
const T4::GfxImage *DB_T4OatFindFrontendImage(const char *name);
const void *DB_T4OatFindFrontendRawFile(const char *name, size_t *length);
const T4OatGfxWorldView *DB_T4OatGetWorldView();
// Copy the layout-compatible T4 light-grid header without casting the T4
// asset. Its arrays remain owned by the retained active Zone.
bool DB_T4OatCopyLightGrid(GfxLightGrid *lightGrid);
// Select the authored T4 local primary light that can influence a model's
// bounds, using the retained T4 ComWorld and GfxWorld light regions.
uint8_t DB_T4OatFindPrimaryLightForBox(const float *boxMidPoint, const float *boxHalfSize);
uint8_t DB_T4OatFindPrimaryLightForSphere(const float *origin, float radius);
const T4::XModel *DB_T4OatFindXModel(const char *name);
const T4::WeaponDef *DB_T4OatFindWeapon(const char *name);
bool DB_T4OatGetWeaponImpactType(const char *name, int *impactType);
bool DB_T4OatGetImpactEffectName(uint32_t row, uint32_t surfaceType, uint32_t fleshType,
    const char **effectName);
T4OatWeaponScriptMetadataStatus DB_T4OatGetWeaponScriptMetadata(
    const char *name, T4OatWeaponScriptMetadata &metadata);
bool DB_T4OatGetWeaponGameplayData(const char *name, T4OatWeaponGameplayData &data);
bool DB_T4OatWeaponHasUnlimitedAmmo(const char *name);
T4OatPrimaryLightStatus DB_T4OatGetPrimaryLight(uint32_t index, T4OatPrimaryLight &light,
    uint32_t *primaryLightCount = nullptr);
const T4::GfxLightDef *DB_T4OatFindLightDef(const char *name);
void DB_T4OatCollectEntityModelNames(std::vector<std::string> &modelNames);
bool DB_T4OatGetXModelBounds(const char *name, float mins[3], float maxs[3]);
bool DB_T4OatGetXModelCollisionSurfaceFlags(const char *name, uint32_t *surfaceFlags);
const T4::GfxImage *DB_T4OatFindImage(const char *name);
const T4::Material *DB_T4OatFindMaterial(const char *name);
bool DB_T4OatGetMinimap(std::string &imageName, float corners[2][2], float &range);
bool DB_T4OatReadRawFile(const char *name, std::string &contents, std::string &source);
bool DB_T4OatLookupStringTable(const char *name, int comparisonColumn, const char *searchValue,
    int returnColumn, std::string &result);
// Reads the first matching MW2 campaign string table from the retained IW4
// fastfiles. These assets are owned by the OAT zones and are not in the MP DB.
bool DB_IW4OatLookupStringTable(const char *name, int comparisonColumn, const char *searchValue,
    int returnColumn, std::string &result);
// Returns a runtime-owned, string-remapped animation clip from the currently
// retained WaW zones. Missing or malformed clips are reported through error.
XAnimParts *DB_T4OatAcquireXAnim(const char *name, std::string &error);
// Runtime-owned IW3-layout skeleton/mesh data used by DObj. This does not
// create native renderer materials or GPU surface buffers.
XModel *DB_T4OatAcquireSkeletalXModel(const char *name, std::string &error);
bool DB_T4OatIsSkeletalXModel(const XModel *model);
bool DB_T4OatPrepareSkeletalXModelMaterials(const XModel *model, std::string &error);
// Call after all server and client DObjs/anim trees using adapted assets are freed.
void DB_T4OatClearRuntimeAssetCache();
const T4::FxEffectDef *DB_T4OatFindEffect(const char *name);
const T4::snd_alias_list_t *DB_T4OatFindSoundAlias(const char *name);
const T4::SndDriverGlobals *DB_T4OatGetSoundDriverGlobals();
bool DB_T4OatReadEffectPlacements(std::vector<T4OatEffectPlacement> &placements, std::string &error);
bool DB_T4OatGetExplodableBarrelAssets(T4OatExplodableBarrelAssets &assets, std::string &error);
const T4::Material *DB_T4OatResolveMaterial(const T4::Material *material);
const T4::GfxImage *DB_T4OatResolveImage(const T4::GfxImage *image);
const T4::MaterialTechniqueSet *DB_T4OatResolveTechniqueSet(const T4::MaterialTechniqueSet *techniqueSet);
bool DB_T4OatGetSun(float color[3], float direction[3]);
const T4OatMapProviderView *DB_T4OatGetMapProviderView();
// The returned graph belongs to the active retained map zone and becomes
// invalid when that map is replaced or released.
const T4::PathData *DB_T4OatGetPathData();
bool DB_T4OatGetPathNodeScriptString(uint16_t sourceString, const char **value);
bool DB_IW4OatGetPathNodeScriptString(uint16_t sourceString, const char **value);
bool DB_T4OatBuildIW3GameplayEntityText(const T4OatSpawnPoint *selectedDmSpawn, const T4OatSpawnPoint *selectedIntermissionSpawn,
    const std::vector<T4OatSpawnPoint> *validatedTdmSpawns,
    std::string &entityText, std::string &diagnostics, std::string &error);
void DB_SelectIW3GameplaySession(const std::string &mapName, bool campaign, const std::string &savedGametype);
bool DB_T4OatSelectIW3GameplaySession(const std::string &mapName, const std::string &savedGametype, std::string &error);
bool DB_IW4OatSelectIW3GameplaySession(const std::string &mapName, const std::string &savedGametype, std::string &error);
bool DB_T4OatSelectCoopGameplaySession(const std::string &mapName, const std::string &savedGametype, bool campaignMap, std::string &error);
const MapSessionDescriptor &DB_GetMapSessionDescriptor();
bool DB_IsIW3CampaignSession(const char *mapName = nullptr);
bool DB_HasGameplayCapability(uint32_t capability, const char *mapName = nullptr);
bool DB_IsT4WorldSession(const char *mapName = nullptr);
bool DB_IsIW2WorldSession(const char *mapName = nullptr);
bool DB_IsIW4CampaignMap(const char *mapName);
bool DB_IsIW4CampaignSession(const char *mapName = nullptr);
bool DB_IsIW4WorldSession(const char *mapName = nullptr);
bool DB_IsT4WorldWithIW3Gameplay(const char *mapName = nullptr);
bool DB_IsT4CoopSession(const char *mapName = nullptr);
bool DB_IsT4CampaignSession(const char *mapName = nullptr);
void DB_ClearMapSessionDescriptor();
void DB_T4OatShutdown();
