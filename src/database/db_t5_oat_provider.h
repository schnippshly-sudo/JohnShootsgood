#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace T5
{
struct ComWorld;
struct GfxImage;
struct GfxWorld;
struct Material;
struct MaterialTechniqueSet;
struct XModel;
}

enum class DBEngineGeneration : uint8_t
{
    IW3,
    T4,
    IW4,
    T5
};

// This number is meaningful only together with DBEngineGeneration. It is not
// an IW3 XAssetType and must not be passed to the IW3 database.
struct DBLogicalAssetIdentity
{
    DBEngineGeneration generation = DBEngineGeneration::T5;
    uint32_t generationAssetType = 0;
    std::string normalizedName;

    bool operator==(const DBLogicalAssetIdentity &other) const;
};

struct DBT5AssetHandle
{
    DBLogicalAssetIdentity identity;
    std::string nameSpace;
    uint64_t zoneId = 0;
    uint64_t ownerToken = 0;
    uint64_t lifetimeRevision = 0;

    bool operator==(const DBT5AssetHandle &other) const
    {
        return identity == other.identity && nameSpace == other.nameSpace && zoneId == other.zoneId &&
               ownerToken == other.ownerToken && lifetimeRevision == other.lifetimeRevision;
    }
};

struct DBT5AssetView
{
    DBT5AssetHandle handle;
    const void *nativeObject = nullptr;
    std::shared_ptr<const void> ownerLease;

    template<typename T> const T *As() const
    {
        return static_cast<const T *>(nativeObject);
    }

    explicit operator bool() const
    {
        return nativeObject != nullptr && ownerLease != nullptr;
    }
};

enum class DBT5OverridePolicy : uint8_t
{
    HighestPriorityThenNewest,
    RejectAmbiguous,
    ExactZone
};

struct DBT5ResolutionContext
{
    std::string nameSpace = "nuketown";
    DBT5OverridePolicy overridePolicy = DBT5OverridePolicy::HighestPriorityThenNewest;
    std::vector<uint64_t> allowedZoneIds;
    std::optional<uint64_t> exactZoneId;
};

struct DBT5ZoneRecord
{
    uint64_t zoneId = 0;
    uint64_t ownerToken = 0;
    uint64_t lifetimeRevision = 0;
    std::string nameSpace;
    std::string zoneName;
    std::string sourcePath;
    std::string sha256;
    uint32_t formatVersion = 0;
    int providerPriority = 0;
    uint64_t loadSequence = 0;
    uint64_t assetCount = 0;
    uint64_t referenceOnlyCount = 0;
    uint64_t directDependencyCount = 0;
    uint64_t indirectReferenceCount = 0;
    double loadMilliseconds = 0.0;
};

struct DBT5AssetRecord
{
    DBLogicalAssetIdentity identity;
    uint64_t zoneId = 0;
    uint64_t ownerToken = 0;
    std::string rawName;
    bool referenceOnly = false;
    bool rootReadable = false;
    uint64_t directDependencyCount = 0;
    uint64_t indirectReferenceCount = 0;
};

struct DBT5DependencyRecord
{
    uint64_t sourceZoneId = 0;
    uint32_t sourceType = 0;
    std::string sourceName;
    uint32_t targetType = 0;
    std::string targetName;
    std::string kind;
    std::string status;
    uint64_t resolvedZoneId = 0;
};

struct DBT5SurfaceRecord
{
    uint32_t surfaceIndex = 0;
    uint32_t firstVertex = 0;
    uint32_t vertexCount = 0;
    uint32_t baseIndex = 0;
    uint32_t triangleCount = 0;
    std::string materialName;
    bool geometryRangeValid = false;
    bool materialReadable = false;
    bool materialOwnedByLoadedZone = false;
};

struct DBT5WorldValidation
{
    std::string worldName;
    uint64_t sourceZoneId = 0;
    int declaredSurfaceCount = 0;
    uint32_t staticSurfaceCount = 0;
    uint32_t vertexCount = 0;
    int indexCount = 0;
    uint32_t surfacesReadable = 0;
    uint32_t invalidGeometryRanges = 0;
    uint32_t unreadableMaterials = 0;
    uint32_t materialsOutsideLoadedZones = 0;
    bool worldRootReadable = false;
    bool vertexArrayReadable = false;
    bool indexArrayReadable = false;
    bool surfaceArrayReadable = false;
    std::vector<DBT5SurfaceRecord> surfaceSamples;
    std::vector<std::string> notes;
};

// Native scene catalog entries with explicit zone names and world identities.
struct DBT5MapSessionConfig
{
    std::string mapName;
    std::string worldName;
    std::string nameSpace;
    std::string mode;
    std::string localizedMapZone;
    std::string commonMapZone;
    std::string optionalPatchZone;
};

class DBT5OatAssetProvider
{
public:
    DBT5OatAssetProvider();
    ~DBT5OatAssetProvider();
    DBT5OatAssetProvider(const DBT5OatAssetProvider &) = delete;
    DBT5OatAssetProvider &operator=(const DBT5OatAssetProvider &) = delete;

    static std::string NormalizeAssetName(std::string name);
    static const char *AssetTypeName(uint32_t type);

    bool DiscoverInstallation(std::string &installRoot, std::string &error) const;
    bool ValidateInstallation(const std::string &installRoot, std::string &error) const;

    bool LoadZone(const std::string &nameSpace,
                  const std::string &fastfilePath,
                  int providerPriority,
                  DBT5ZoneRecord &loaded,
                  std::string &error);
    bool LoadNuketownBaseline(const std::string &installRoot,
                              const std::string &nameSpace,
                              std::vector<DBT5ZoneRecord> &loaded,
                              std::string &error);
    static std::optional<DBT5MapSessionConfig> MapSessionConfig(const std::string &mapName);
    bool LoadMpMapBaseline(const std::string &installRoot, const DBT5MapSessionConfig &config,
                           std::vector<DBT5ZoneRecord> &loaded, std::string &error);
    bool LoadKinoSceneBaseline(const std::string &installRoot, const DBT5MapSessionConfig &config,
                               std::vector<DBT5ZoneRecord> &loaded, std::string &error);
    bool UnloadZone(const std::string &nameSpace, uint64_t zoneId, std::string &error);
    void UnloadNamespace(const std::string &nameSpace);

    std::vector<DBT5ZoneRecord> ListZones(const std::string &nameSpace) const;
    std::vector<DBT5AssetRecord> EnumerateAssets(uint64_t zoneId) const;
    std::vector<DBT5DependencyRecord> AuditDependencies(const std::string &nameSpace) const;
    std::vector<DBT5AssetRecord> FindDuplicateIdentities(const std::string &nameSpace) const;

    bool Resolve(const DBT5ResolutionContext &context,
                 uint32_t t5AssetType,
                 const std::string &name,
                 DBT5AssetView &result,
                 std::string &error) const;
    bool IsCurrent(const DBT5AssetHandle &handle) const;
    // Copies a native rawfile while its zone lease is retained.
    bool ReadRawFile(const DBT5AssetView &view, std::string &contents, std::string &error) const;
    bool ReadScriptString(const DBT5AssetView &view, uint16_t index, std::string &value, std::string &error) const;
    // Pin a namespace snapshot while a scene consumes linked native pointers.
    std::vector<std::shared_ptr<const void>> RetainNamespace(const std::string &nameSpace) const;

    bool ValidateGfxWorld(const DBT5ResolutionContext &context,
                          const std::string &worldName,
                          uint32_t maximumSurfaceSamples,
                          DBT5WorldValidation &result,
                          std::string &error) const;

private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
};

DBT5OatAssetProvider &DB_T5OatProvider();

#if defined(KISAK_UNIFIED_T5_PROVIDER)
void DB_T5OatRegisterCommands();
#endif
