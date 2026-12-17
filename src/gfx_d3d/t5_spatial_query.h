#pragma once

#include <memory>
#include <string>
#include "t5_sweep_math.h"

struct DBT5AssetView;
namespace T5 { struct clipMap_t; }

// World-only, point-sized sight queries. The scene retains the native asset.
class T5SpatialQuery
{
public:
    enum class Kind { None, Brush, Terrain };
    struct Result
    {
        bool valid=false, hit=false, startInside=false;
        float fraction=1;
        Kind kind=Kind::None;
        unsigned index=0;
    };
    T5SpatialQuery();
    ~T5SpatialQuery();
    bool Prepare(const DBT5AssetView &view,std::string &error);
    bool Ready() const;
    Result Sight(const float *start,const float *end,unsigned contents) const;
    struct SweepStats
    {
        double totalMs=0,staticMs=0,terrainMs=0,brushMs=0,staticCandidateMs=0,reconstructionMs=0;
        double candidateGenerationMs=0,triangleMs=0;
        unsigned bspNodes=0,leafNodes=0,brushes=0,terrainNodes=0,terrainTriangles=0;
        unsigned staticEnumerated=0,staticCandidates=0,staticSurfaces=0,staticTriangles=0,staticRejected=0,staticContacts=0;
        unsigned bvhNodes=0,cacheHits=0,cacheMisses=0;
        double referenceStaticMs=0;
        bool referenceMeasured=false;
    };
    // Bounds are relative to the player origin. Invalid native data fails the query.
    bool Sweep(const float *start,const float *end,const float *mins,const float *maxs,
               unsigned contents,T5Sweep::Hit &hit,SweepStats *stats=nullptr,bool capsule=false) const;
    // Native inline brush models use their own leaf in model-local space.
    bool SweepModel(unsigned model,const float *start,const float *end,const float *mins,
                    const float *maxs,unsigned contents,T5Sweep::Hit &hit,bool capsule=false) const;
    bool SurveyStaticModels(const std::string &output,unsigned mask,unsigned maxModels,std::string &error) const;
private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};
