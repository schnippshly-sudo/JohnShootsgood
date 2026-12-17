#define NOMINMAX
#include "t5_native_draw.h"
#include "t5_world_runtime.h"
#include "t5_gameplay_world.h"
#include "t5_gameplay_session.h"
#include "t5_world_renderer.h"
#define XBlock T5OatZoneBlock
#include <Game/T5/T5.h>
#undef XBlock
#include <qcommon/cmd.h>
#include <qcommon/qcommon.h>
#include <atomic>
#include <cstdlib>
#include <mutex>
#include <optional>
#include <fstream>

#if defined(KISAK_UNIFIED_T5_PROVIDER)
namespace
{
    namespace fs = std::filesystem;
    using Microsoft::WRL::ComPtr;
    std::mutex requestMutex;
    struct Request { unsigned surface; std::string install; };
    std::optional<Request> pending;
    bool stopRequested = false;
    // Accessed on the render thread, or after the renderer has been synchronized
    // during device shutdown and reset.
    ComPtr<IDirect3DSurface9> displayed;
    IDirect3DDevice9 *displayDevice = nullptr;
    DBT5AssetHandle displayedWorld;
    std::optional<Request> active;
    // Accessed only on the render thread, or after render-thread synchronization.
    std::unique_ptr<T5WorldRenderer> gameplayRenderer;
    std::shared_ptr<const T5GameplayWorld> gameplayWorld;
    IDirect3DDevice9 *gameplayDevice=nullptr;
    unsigned gameplayFrame=0;
    unsigned gameplayGeneration=0;
    std::mutex brushMutex;
    std::vector<T5DynamicBrush> brushes;

    fs::path OutputRoot()
    {
        const char *configured = std::getenv("JSG_T5_DRAW_OUTPUT");
        return configured && *configured ? fs::path(configured) : fs::temp_directory_path() / "JohnShootsgood" / "T5Native";
    }
    void DrawCommand()
    {
        if (Cmd_Argc() != 2) { Com_Printf(CON_CHANNEL_SYSTEM, "Usage: jsg_t5_draw_surface 0|2|4\n"); return; }
        const std::string arg = Cmd_Argv(1);
        if (arg != "0" && arg != "2" && arg != "4")
        { Com_PrintWarning(CON_CHANNEL_SYSTEM, "T5 diagnostic supports surfaces 0, 2 and 4.\n"); return; }
        auto &provider = DB_T5OatProvider();
        std::string root, error;
        if (!provider.DiscoverInstallation(root, error))
        { Com_PrintWarning(CON_CHANNEL_SYSTEM, "T5 discovery failed: %s\n", error.c_str()); return; }
        if (provider.ListZones("nuketown").empty())
        {
            std::vector<DBT5ZoneRecord> loaded;
            if (!provider.LoadNuketownBaseline(root, "nuketown", loaded, error))
            { Com_PrintWarning(CON_CHANNEL_SYSTEM, "T5 load failed: %s\n", error.c_str()); return; }
        }
        R_T5WorldStop();
        R_T5NativeRequest(unsigned(std::atoi(arg.c_str())), root);
        Com_Printf(CON_CHANNEL_SYSTEM, "T5 native surface %s queued for the render thread.\n", arg.c_str());
    }
    void StopCommand() { R_T5NativeStop(); }
}

void R_T5NativeRegisterCommands()
{
    R_T5WorldRegisterCommands();
    static cmd_function_s drawCommand{}, stopCommand{};
    Cmd_AddCommandInternal("jsg_t5_draw_surface", DrawCommand, &drawCommand);
    Cmd_AddCommandInternal("jsg_t5_draw_stop", StopCommand, &stopCommand);
}
void R_T5NativeRequest(unsigned surface, const std::string &install)
{
    std::lock_guard<std::mutex> lock(requestMutex);
    pending = Request{surface, install}; stopRequested = false;
}
void R_T5NativeStop()
{
    std::lock_guard<std::mutex> lock(requestMutex);
    pending.reset(); stopRequested = true;
}
void R_T5ReleaseGameplay()
{
    gameplayRenderer.reset(); gameplayWorld.reset(); gameplayDevice=nullptr;
    R_T5BeginDynamicBrushes();
}
void R_T5BeginDynamicBrushes()
{
    std::lock_guard<std::mutex> lock(brushMutex);
    brushes.clear();
}
bool R_T5QueueDynamicBrush(const T5DynamicBrush &brush)
{
    const auto world=T5GameplaySession::Snapshot();
    if(!world || !world->HasDrawableBrush(brush.model)) return false;
    std::lock_guard<std::mutex> lock(brushMutex);
    if(brushes.size()>=4096) return false;
    brushes.push_back(brush);
    return true;
}
void R_T5NativeReleaseForReset()
{
    extern void R_ReleaseT5Characters();
    R_ReleaseT5Characters();
    R_T5ReleaseGameplay();
    R_T5WorldReleaseForReset();
    displayed.Reset(); displayDevice = nullptr; displayedWorld = {};
    // The next frame rebuilds the diagnostic after a device reset.
    if (active)
    {
        std::lock_guard<std::mutex> lock(requestMutex);
        if (!pending && !stopRequested) pending = active;
    }
    active.reset();
}
void R_T5RenderGameplay(IDirect3DDevice9 *device,const T5WorldCamera &camera)
{
    auto world=T5GameplaySession::Snapshot();
    if(!world || !camera.gameplayView || !device)
        Com_Error(ERR_FATAL,"T5 gameplay frame has no world, camera or device");
    if(world!=gameplayWorld || device!=gameplayDevice)
    {
        gameplayRenderer.reset(); gameplayWorld.reset(); gameplayDevice=nullptr;
        auto &provider=world->RenderProvider();
        std::string root,error;
        auto renderer=std::make_unique<T5WorldRenderer>();
        if(!provider.DiscoverInstallation(root,error) ||
           !renderer->Prepare(device,provider,world->Config(),root,OutputRoot()/"gameplay",error,true))
            Com_Error(ERR_FATAL,"T5 gameplay renderer preparation failed: %s",error.c_str());
        gameplayWorld=world; gameplayDevice=device; gameplayRenderer=std::move(renderer);
        gameplayFrame=0; ++gameplayGeneration;
        Com_Printf(CON_CHANNEL_GFX,"T5 gameplay renderer bound to %s.\n",world->Config().mapName.c_str());
    }
    std::string error;
    ++gameplayFrame;
    fs::path capture;
    const char *requested=std::getenv("JSG_T5_CAPTURE_FRAME");
    if(requested && std::strtoul(requested,nullptr,10)==gameplayFrame)
        capture=OutputRoot()/"gameplay"/("session_"+std::to_string(gameplayGeneration)+"_frame_"+std::to_string(gameplayFrame));
    {
        std::lock_guard<std::mutex> lock(brushMutex);
        gameplayRenderer->SetDynamicBrushes(brushes);
    }
    static const char *gpuPath=std::getenv("JSG_T5_GPU_CSV");
    const bool gpuProfile=gpuPath && *gpuPath;
    if(!gameplayRenderer->Render(device,nullptr,camera,true,false,false,0,capture,gpuProfile,error))
        Com_Error(ERR_FATAL,"T5 gameplay scene submission failed: %s",error.c_str());
    if(gpuProfile)
    {
        const auto &stats=gameplayRenderer->Stats();
        const bool exists=std::ifstream(gpuPath,std::ios::binary).good();
        std::ofstream out(gpuPath,std::ios::app);
        if(!exists) out<<"generation,render_frame,gpu_sample_frame,gpu_status,world_gpu_ms,world_cpu_ms\n";
        out<<gameplayGeneration<<','<<gameplayFrame<<','<<stats.gpuFrame<<','<<stats.gpuStatus<<','<<stats.gpuMs<<','<<stats.frameMs<<'\n';
    }
}

void R_T5NativeRenderPending(IDirect3DDevice9 *device, IDirect3DSwapChain9 *chain)
{
    // A diagnostic backbuffer overlay must never replace a gameplay frame.
    if (T5GameplaySession::Active()) return;
    if (R_T5WorldRender(device, chain)) return;
    std::optional<Request> request;
    bool stop;
    {
        std::lock_guard<std::mutex> lock(requestMutex);
        request.swap(pending); stop = stopRequested; stopRequested = false;
    }
    if (stop)
    {
        displayed.Reset(); active.reset(); displayedWorld = {}; displayDevice = nullptr;
        return;
    }
    auto &provider = DB_T5OatProvider();
    if (displayed && (displayDevice != device || !provider.IsCurrent(displayedWorld)))
    { displayed.Reset(); active.reset(); displayedWorld = {}; displayDevice = nullptr; }
    if (request && device && chain)
    {
        displayed.Reset(); active.reset(); displayedWorld = {}; displayDevice = nullptr;
        DBT5ResolutionContext context;
        DBT5AssetView world;
        std::string error;
        if (!provider.Resolve(context, T5::ASSET_TYPE_GFXWORLD, "maps/mp/mp_nuked.d3dbsp", world, error))
        { Com_PrintWarning(CON_CHANNEL_SYSTEM, "T5 world unavailable: %s\n", error.c_str()); return; }
        auto output = OutputRoot() / ("surface_" + std::to_string(request->surface));
        auto result = T5NativeDrawSurface(device, provider, request->install, request->surface, output);
        if (!result.success)
        { Com_PrintWarning(CON_CHANNEL_SYSTEM, "T5 native draw failed: %s\n", result.error.c_str()); return; }
        displayed = std::move(result.color); displayedWorld = world.handle;
        displayDevice = device; active = request;
        Com_Printf(CON_CHANNEL_SYSTEM, "T5 native surface %u rendered, %u changed pixels, output %s\n",
                   request->surface, result.changedPixels, output.string().c_str());
    }
    if (displayed && device && chain)
    {
        ComPtr<IDirect3DSurface9> backbuffer;
        HRESULT hr = chain->GetBackBuffer(0, D3DBACKBUFFER_TYPE_MONO, backbuffer.GetAddressOf());
        if (SUCCEEDED(hr)) hr = device->StretchRect(displayed.Get(), nullptr, backbuffer.Get(), nullptr, D3DTEXF_LINEAR);
        if (FAILED(hr))
        {
            Com_PrintWarning(CON_CHANNEL_SYSTEM, "T5 diagnostic presentation failed: 0x%08x\n", unsigned(hr));
            displayed.Reset(); active.reset(); displayedWorld = {}; displayDevice = nullptr;
        }
    }
}
#endif
