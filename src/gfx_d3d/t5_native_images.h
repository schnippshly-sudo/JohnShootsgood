#pragma once

#include <database/db_t5_oat_provider.h>
#include <d3d9.h>
#include <wrl/client.h>
#include <filesystem>
#include <memory>
#include <string>

namespace T5 { struct GfxImage; }
std::string T5NativeSha256(const void *data, size_t size);

// One diagnostic session owns its resources. No global cache is shared with
// the IW3 renderer, and no serialized texture handle is used as a COM object.
struct T5NativeImage
{
    DBT5AssetView owner;
    Microsoft::WRL::ComPtr<IDirect3DBaseTexture9> texture;
    D3DFORMAT format = D3DFMT_UNKNOWN;
    unsigned levels = 0;
};

class T5NativeImages
{
public:
    T5NativeImages(IDirect3DDevice9 *device, const std::filesystem::path &install,
                   const std::filesystem::path &output);
    ~T5NativeImages();
    T5NativeImages(const T5NativeImages &) = delete;
    T5NativeImages &operator=(const T5NativeImages &) = delete;
    const T5NativeImage &Upload(const DBT5AssetView &view);
    void FlushInventory();
private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};
