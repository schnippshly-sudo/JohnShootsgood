#pragma once

#include <database/db_t5_oat_provider.h>
#include <d3d9.h>
#include <filesystem>
#include <memory>
#include <string>
#include <algorithm>
#include <cmath>
#include "t5_frame_state.h"
#include "t5_dynamic_brush.h"
#include <vector>
class T5SpatialQuery;

#include "t5_gameplay_camera.h"
struct T5WorldFog
{
    bool enabled=false;
    float density=0,maxDensity=0,heightDensity=0,baseHeight=0,start=0,startAngle=0,endAngle=0;
    float color[4]{},sunDirection[4]{},sunColor[4]{};
};
struct T5WorldStats
{
    unsigned total = 0, prepared = 0, candidates = 0, culled = 0, submitted = 0;
    unsigned modelInstances = 0, visibleModels = 0, modelSurfaces = 0;
    uint64_t triangles = 0, textureBinds = 0, shaderChanges = 0, materialChanges = 0;
    uint64_t materialHits = 0, materialMisses = 0, shaderObjects = 0, declarations = 0, images = 0, gpuBytes = 0;
    double prepareMs = 0, frameMs = 0, bufferMs = 0, imageMs = 0, shaderMs = 0;
    double stateCaptureMs = 0, visibilityMs = 0, submissionMs = 0, displayMs = 0, stateRestoreMs = 0, captureMs = 0;
    double gpuMs = -1;
    unsigned gpuStatus = 0; // 0 unavailable, 1 valid, 2 disjoint, 3 pending
    unsigned gpuFrame = 0;
};
class T5WorldRenderer
{
public:
    T5WorldRenderer();
    ~T5WorldRenderer();
    bool Prepare(IDirect3DDevice9 *device, DBT5OatAssetProvider &provider,
                 const DBT5MapSessionConfig &config,
                 const std::filesystem::path &install, const std::filesystem::path &output, std::string &error,
                 bool gameplay=false);
    bool Render(IDirect3DDevice9 *device, IDirect3DSwapChain9 *chain, const T5WorldCamera &camera,
                bool frustum, bool reverse, bool opaqueOnly, unsigned pairMode, const std::filesystem::path &capture, bool profile, std::string &error);
    bool SelectOcclusionPair(const T5WorldCamera &camera, std::string &description);
    bool Current(DBT5OatAssetProvider &provider) const;
    const T5WorldStats &Stats() const;
    const T5SpatialQuery *Spatial() const;
    const T5ExposureFrame &Exposure() const;
    const std::string &VisionName() const;
    void SetFrameInputs(bool sourceExposure, float exposure, bool nativeExposure = false);
    void SetFog(const T5WorldFog &fog);
    void SetModelProbe(int instance, unsigned mode);
    void SetLod0(bool enabled);
    void SetDynamicBrushes(const std::vector<T5DynamicBrush> &brushes);
    static bool StateRestorationFailed();
private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};
