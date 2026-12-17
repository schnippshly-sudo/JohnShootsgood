#pragma once

#include "../database/db_t5_oat_provider.h"
#include <d3d9.h>
#include <wrl/client.h>
#include <filesystem>
#include <array>
#include <vector>
#include <memory>

class T5FrameStateProvider;

// The first RB_BloomLDR operation. Owns its native shader objects and targets
// for one device and one scene. The caller owns the surrounding state guard.
class T5BloomPrefix
{
public:
    bool Initialize(IDirect3DDevice9 *, DBT5OatAssetProvider &, const DBT5ResolutionContext &,
                    const std::filesystem::path &output);
    bool Resize(unsigned width, unsigned height);
    bool Draw(const std::filesystem::path &capture, float exposure);
    bool Ready() const { return ready; }
    IDirect3DTexture9 *Scene() const { return scene.Get(); }
    IDirect3DSurface9 *SceneSurface() const { return sceneSurface.Get(); }
private:
    struct Arg { unsigned type, dest, source, first, rows; std::array<float,4> literal{}; };
    IDirect3DDevice9 *device=nullptr;
    DBT5AssetView material, technique;
    std::vector<Arg> args;
    Microsoft::WRL::ComPtr<IDirect3DVertexShader9> vs;
    Microsoft::WRL::ComPtr<IDirect3DPixelShader9> ps;
    Microsoft::WRL::ComPtr<IDirect3DVertexDeclaration9> decl;
    Microsoft::WRL::ComPtr<IDirect3DTexture9> scene, mip;
    Microsoft::WRL::ComPtr<IDirect3DSurface9> sceneSurface, mipSurface;
    std::filesystem::path output;
    unsigned width=0,height=0,mipWidth=0,mipHeight=0,state0=0,state1=0;
    bool ready=false;
};

// Full-screen RB_BloomLDR route for visions with no authored streaks.
class T5NativeDisplay
{
public:
    T5NativeDisplay();
    ~T5NativeDisplay();
    bool Initialize(IDirect3DDevice9 *, DBT5OatAssetProvider &, const DBT5ResolutionContext &,
                    const std::filesystem::path &);
    bool Resize(unsigned, unsigned, bool hdrScene=false);
    IDirect3DSurface9 *SceneSurface() const;
    IDirect3DTexture9 *SceneTexture() const;
    bool Draw(IDirect3DSurface9 *back, const T5FrameStateProvider &, const std::filesystem::path &capture,
              bool insideScene=false);
private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};
