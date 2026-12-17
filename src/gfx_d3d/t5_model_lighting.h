#pragma once

#include <windows.h>
#include <d3d9.h>
#include <array>
#include <cstdint>
#include <memory>
#include <string>

namespace T5 { struct GfxWorld; }
struct DBT5AssetView;
class T5SpatialQuery;
namespace std { namespace filesystem { class path; } }

struct T5GridCorner
{
    std::array<float,3> position{};
    float weight=0, finalWeight=0, fraction=1;
    unsigned color=0, primary=0, hitIndex=0;
    bool populated=false, traced=false, visible=false, retained=false, influenced=false;
    unsigned hitKind=0;
};

// The scene owns the volume textures. Bindings are valid only for its lifetime.
struct T5ModelLightBinding
{
    IDirect3DVolumeTexture9 *texture=nullptr;
    std::array<float,4> coordinates{}, lookupScale{};
    std::array<float,3> meanLinear{};
    std::array<unsigned,8> colorIndices{};
    std::array<float,8> weights{};
    std::array<T5GridCorner,8> corners{};
    float primaryWeight=0;
    unsigned bank=0, entry=0, primary=0, colorCount=0;
};

class T5ModelLighting
{
public:
    struct Timings
    {
        double gridMs=0,influenceMs=0,atlasMs=0,uploadMs=0;
        uint64_t traces=0,influenceTests=0;
    };
    T5ModelLighting();
    ~T5ModelLighting();
    bool Prepare(IDirect3DDevice9 *device,const T5::GfxWorld &world,
                 const DBT5AssetView &comWorld,const T5SpatialQuery &spatial,std::string &error);
    bool Binding(unsigned instance,T5ModelLightBinding &out,std::string &error) const;
    bool Diagnostic(unsigned instance,T5ModelLightBinding &out) const;
    bool ValidateVolumes(const std::string &directory,std::string &error) const;
    Timings GetTimings() const;
private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};
