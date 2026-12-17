#pragma once

#include <database/db_t5_oat_provider.h>
#include <d3d9.h>
#include <wrl/client.h>
#include <filesystem>
#include <string>
#include "t5_dynamic_brush.h"

struct T5NativeDrawResult
{
    bool success = false;
    unsigned changedPixels = 0;
    std::string error;
    Microsoft::WRL::ComPtr<IDirect3DSurface9> color;
};

// Call outside an active D3D scene on the thread that owns the device.
T5NativeDrawResult T5NativeDrawSurface(IDirect3DDevice9 *device, DBT5OatAssetProvider &provider,
    const std::filesystem::path &install, unsigned surfaceIndex, const std::filesystem::path &output);

#if defined(KISAK_UNIFIED_T5_PROVIDER)
void R_T5NativeRequest(unsigned surface, const std::string &install);
void R_T5BeginDynamicBrushes();
bool R_T5QueueDynamicBrush(const T5DynamicBrush &brush);
void R_T5NativeStop();
void R_T5NativeRenderPending(IDirect3DDevice9 *device, IDirect3DSwapChain9 *chain);
struct T5WorldCamera;
void R_T5RenderGameplay(IDirect3DDevice9 *device,const T5WorldCamera &camera);
void R_T5ReleaseGameplay();
void R_T5NativeReleaseForReset();
void R_T5NativeRegisterCommands();
#endif
