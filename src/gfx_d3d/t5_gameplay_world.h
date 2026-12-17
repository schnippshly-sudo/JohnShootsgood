#pragma once

#include <memory>
#include <string>
#include <database/db_t5_oat_provider.h>

struct trace_t;
struct MapEnts;
struct clipMap_t;
class T5SpatialQuery;
class T5GameplayClipView;

// Owns native assets and world collision for a potential gameplay session.
// The caller must stop all readers before Close or destruction.
class T5GameplayWorld
{
public:
    T5GameplayWorld();
    ~T5GameplayWorld();
    T5GameplayWorld(const T5GameplayWorld &)=delete;
    T5GameplayWorld &operator=(const T5GameplayWorld &)=delete;

    bool Load(const std::string &mapName,std::string &error);
    void Close();
    const DBT5AssetView &Entities() const { return entities; }
    const DBT5AssetView &ClipAsset() const { return clip; }
    // IW3 view for G_SpawnEntitiesFromString. The text remains authored T5
    // data and is owned by this world. No entity classes are rewritten.
    const MapEnts *GameplayEntities() const { return gameplayEntities.get(); }
    const DBT5MapSessionConfig &Config() const { return *config; }
    DBT5OatAssetProvider &RenderProvider() const { return provider; }
    unsigned ModelCount() const;
    bool ModelBounds(unsigned model,float *mins,float *maxs) const;
    bool IsInlineBrush(unsigned model) const;
    bool HasDrawableBrush(unsigned model) const;
    void LogBrushMetadata(unsigned model) const;
    bool ReadScript(const std::string &path,std::string &source,std::string &error) const;
    int RegisterScriptEffect(const std::string &path,std::string &error) const;
    // Spatial metadata only. Native collision remains owned by the T5 query
    // provider. This view has no server PVS until a verified source is available.
    const clipMap_t *GameplayClipMap() const;
    bool ValidateGameplayStartup(std::string &error) const;

    // World geometry only. Linked game entities must be handled by the caller.
    bool Trace(trace_t &out,const float *start,const float *mins,const float *maxs,
               const float *end,int mask,unsigned model=0) const;
private:
    mutable DBT5OatAssetProvider provider;
    std::optional<DBT5MapSessionConfig> config;
    DBT5AssetView clip,entities,graphics,nativeFx;
    mutable std::vector<DBT5AssetView> scriptEffects;
    std::unique_ptr<T5SpatialQuery> spatial;
    std::unique_ptr<T5GameplayClipView> clipView;
    std::string entityName,entityText;
    std::unique_ptr<MapEnts> gameplayEntities;
};
