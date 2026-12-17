#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "r_t4_preview.h"

#include <Game/T4/T4.h>
#include <d3dx9tex.h>
#include <d3dx9shader.h>
#include <database/db_t4.h>
#include <database/db_t4_oat_adapter.h>
#include <database/db_iw4_render_view.h>
#include <database/db_validation.h>
#include "r_init.h"
#include "r_image.h"
#include "r_scene.h"
#include "r_rendercmds.h"
#include "rb_backend.h"
#include "rb_light.h"
#include "r_dvars.h"
#include "r_drawsurf.h"
#include "r_state.h"
#include "r_material.h"
#include "r_water.h"
#include <qcommon/com_pack.h>
#include <qcommon/qcommon.h>
#include <qcommon/unzip.h>
#include <EffectsCore/fx_system.h>
#include <sound/snd_public.h>
#include <sound/snd_local.h>
#include <universal/com_sndalias.h>
#include <Image/IwiLoader.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <sstream>
#include <numeric>
#include <string>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace
{
    struct PreviewVertex
    {
        float xyz[3];
        uint32_t color;
        float texCoord[2];
        float lightmapCoord[2];
        float normalCoord[3];
        float iw4Tangent[4];
    };

    enum class T4BakedLightingMode : uint8_t
    {
        None,
        Lit,
        LitSun,
        LitNormalDetail,
        LitSunNormalDetail,
        SceneRefractive,
    };

    bool IsT4SunLighting(T4BakedLightingMode mode)
    {
        return mode == T4BakedLightingMode::LitSun || mode == T4BakedLightingMode::LitSunNormalDetail;
    }

    bool IsT4OriginalNormalDetail(T4BakedLightingMode mode)
    {
        return mode == T4BakedLightingMode::LitNormalDetail || mode == T4BakedLightingMode::LitSunNormalDetail
            || mode == T4BakedLightingMode::SceneRefractive;
    }

    struct PreviewSurface
    {
        uint32_t firstIndex;
        uint32_t indexCount;
        uint32_t textureIndex;
        uint8_t samplerState;
        uint32_t stateBits0;
        uint32_t stateBits1;
        uint32_t lightmapPrimaryTexture;
        uint32_t lightmapSecondaryTexture;
        T4BakedLightingMode lightingMode;
        bool skyPortal;
        uint32_t originalMaterialIndex = UINT32_MAX;
        uint32_t reflectionTexture = UINT32_MAX;
        uint32_t fallbackStateBits0 = 0, fallbackStateBits1 = 0;
        bool sunLit = false;
        bool cameraVisible = true;
        bool castsSunShadow = false;
        uint32_t shadowStateBits0 = T4::GFXS0_ATEST_DISABLE;
        uint32_t shadowStateBits1 = T4::GFXS1_DEPTHWRITE | T4::GFXS1_DEPTHTEST_LESS;
        bool hasShadowBuildTechnique = false;
        uint32_t sourceSurfaceIndex = UINT32_MAX;
        uint8_t cameraRegion = T4::CAMERA_REGION_LIT;
        uint8_t sortKey = 0;
        uint32_t floatZMaterialIndex = UINT32_MAX;
        uint8_t iw4PrimaryLightIndex = 0;
        bool usesVertexLighting = false;
        uint32_t iw4WorldMaterialIndex = UINT32_MAX;
    };

    enum class TextureSourceResult
    {
        Ready,
        MissingData,
        Unsupported,
    };

    struct PreviewWater
    {
        water_t simulation{};
        GfxImage image{};
        std::vector<complex_s> amplitudes;
        std::vector<float> frequencies;
    };

    struct PreviewTexture
    {
        std::string name;
        uint32_t width;
        uint32_t height;
        uint32_t mipCount;
        int sourceFormat;
        int sourceMapType;
        uint32_t sourceResourceSize;
        D3DFORMAT format;
        TextureSourceResult sourceResult;
        const T4::GfxImage *sourceImage;
        uint32_t sourceByteCount;
        bool sourceExternalIwi;
        std::vector<uint8_t> sourceData;
        IDirect3DTexture9 *gpuTexture;
        IDirect3DCubeTexture9 *gpuCube = nullptr;
        bool iw4EmbeddedCube = false;
        std::shared_ptr<PreviewWater> water;
    };

    struct PreviewLightmap
    {
        uint32_t primaryTexture = UINT32_MAX;
        uint32_t secondaryTexture = UINT32_MAX;
    };

    struct PreviewLayerVertex
    {
        float texCoords[4]{};
        float additionalTexCoords[4]{};
        uint8_t normalTransform0[4]{};
        uint8_t normalTransform1[4]{};
    };

    struct PreviewOriginalMaterial
    {
        const T4::MaterialPass *pass = nullptr;
        uint32_t textures[16];
        uint8_t samplers[16]{};
        float constants[32][4]{};
        float vertexConstants[32][4]{};
        uint32_t constantMask = 0;
        uint32_t vertexConstantMask = 0;
        uint16_t textureMask = 0;
        uint16_t inactiveScorchMask = 0;
        uint8_t modelLightingSampler = UINT8_MAX;
        bool isModel = false;
        bool hasScorchStream = false;
        bool sceneRefractive = false;
        uint8_t floatZSampler = UINT8_MAX, sceneSampler = UINT8_MAX;
        uint8_t worldFormat = 0;
        uint8_t customSamplers = 0;
        PreviewOriginalMaterial() { std::fill(std::begin(textures), std::end(textures), UINT32_MAX); }
    };

    struct PreviewFloatZMaterial
    {
        const T4::MaterialPass *pass = nullptr;
        uint32_t stateBits0 = T4::GFXS0_ATEST_DISABLE;
        uint32_t stateBits1 = T4::GFXS1_DEPTHWRITE | T4::GFXS1_DEPTHTEST_LESS;
        uint8_t worldFormat = 0;
        uint16_t unusedCodeArgumentMask = 0;
    };

    struct PreviewBatch
    {
        uint32_t textureIndex;
        uint8_t samplerState;
        uint32_t stateBits0;
        uint32_t stateBits1;
        uint32_t firstIndex;
        uint32_t indexCount;
        uint32_t surfaceCount;
        uint32_t lightmapPrimaryTexture;
        uint32_t lightmapSecondaryTexture;
        T4BakedLightingMode lightingMode;
        uint32_t originalMaterialIndex = UINT32_MAX;
        uint32_t reflectionTexture = UINT32_MAX;
        uint32_t fallbackStateBits0 = 0, fallbackStateBits1 = 0;
        bool sunLit = false;
        bool cameraVisible = true;
        bool castsSunShadow = false;
        uint32_t shadowStateBits0 = T4::GFXS0_ATEST_DISABLE;
        uint32_t shadowStateBits1 = T4::GFXS1_DEPTHWRITE | T4::GFXS1_DEPTHTEST_LESS;
        bool hasShadowBuildTechnique = false;
        uint8_t cameraRegion = T4::CAMERA_REGION_LIT;
        uint8_t sortKey = 0;
        uint32_t floatZMaterialIndex = UINT32_MAX;
        uint8_t iw4PrimaryLightIndex = 0;
        bool usesVertexLighting = false;
        uint32_t iw4WorldMaterialIndex = UINT32_MAX;
        bool skyPortal = false;
    };

    struct PreviewModelBatch
    {
        uint32_t textureIndex;
        uint8_t samplerState;
        uint8_t lod;
        uint32_t stateBits0;
        uint32_t stateBits1;
        uint32_t firstIndex;
        uint32_t indexCount;
        uint32_t surfaceCount;
        uint32_t originalMaterialIndex = UINT32_MAX;
        uint32_t fallbackStateBits0 = 0, fallbackStateBits1 = 0;
        bool sunLit = false;
        bool cameraVisible = true;
        bool castsSunShadow = false;
        uint32_t shadowStateBits0 = T4::GFXS0_ATEST_DISABLE;
        uint32_t shadowStateBits1 = T4::GFXS1_DEPTHWRITE | T4::GFXS1_DEPTHTEST_LESS;
        bool hasShadowBuildTechnique = false;
        uint8_t cameraRegion = T4::CAMERA_REGION_LIT;
        uint8_t sortKey = 0;
    };

    struct PreviewStaticModel
    {
        std::string name;
        float radius;
        float mins[3]{};
        float maxs[3]{};
        float lodDistance[4];
        uint16_t lodSurfaceCount[4];
        uint8_t lodCount;
        std::vector<PreviewModelBatch> batches;
    };

    struct PreviewStaticModelInstance
    {
        uint32_t modelIndex;
        float axis[3][3];
        float origin[3];
        float scale;
        float cullDistance;
        float mins[3];
        float maxs[3];
        uint32_t reflectionTexture = UINT32_MAX;
        uint32_t lightingPixels[64]{};
        float lightingOrigin[3]{};
        uint32_t groundLighting = 0;
        uint8_t primaryLight = 0;
        bool lightingValid = false;
        bool dynamicOnly = false;
        bool castsSunShadow = true;
    };

    struct DynamicModelRequest
    {
        uint32_t modelIndex = UINT32_MAX;
        float origin[3]{};
        float angles[3]{};
        float axis[3][3]{};
        bool hasAxis = false;
    };

    struct DynamicBrushModelRequest
    {
        uint32_t modelIndex = UINT32_MAX;
        float origin[3]{};
        float axis[3][3]{};
    };

    struct PendingMapDynamicModel
    {
        std::string modelName;
        float origin[3]{};
        float angles[3]{};
        float axis[3][3]{};
        bool hasAxis = false;
    };

    constexpr int T4WaterTileSide = 16;
    constexpr int T4WaterMeshSide = T4WaterTileSide + 1;
    constexpr int T4WaterSimulationSide = 256;
    constexpr int T4WaterSimulationMask = T4WaterSimulationSide - 1;
    constexpr float T4WaterSimulationStepSeconds = 1.0f / 60.0f;
    constexpr float T4WaterSampleSpacing = 25.0f;
    struct T4WaterPackedVertex
    {
        uint8_t position[4];
        uint8_t normal[4];
        uint8_t color[4];
        uint8_t texCoord[4];
    };
    static_assert(sizeof(T4WaterPackedVertex) == 16);

    struct T4WaterSample
    {
        float height = -32768.0f;
        int8_t floorOffset = 0;
        uint8_t shoreDistance = 0;
        uint8_t color[4] = { 255, 255, 255, 255 };
    };

    struct PreviewWaterShaderArgument
    {
        uint32_t type = 0;
        uint32_t dest = 0;
        uint32_t code = 0;
        uint32_t firstRow = 0;
        uint32_t rowCount = 0;
        uint32_t textureIndex = UINT32_MAX;
        uint8_t samplerState = 0;
        float literal[4]{};
        std::string semantic;
    };

    struct T4WaterTileDraw
    {
        int tileX = 0;
        int tileY = 0;
        uint32_t baseVertex = 0;
        bool farLod = false;
    };
    constexpr size_t T4WaterVerticesPerTile = T4WaterMeshSide * T4WaterMeshSide;

    struct T4WaterSimulationCell
    {
        T4WaterSample authored{};
        float state[2][4]{};
        bool wet = false;
    };

    struct T4WaterSimulation
    {
        std::array<T4WaterSimulationCell,
            T4WaterSimulationSide * T4WaterSimulationSide> cells{};
        const T4::ComWaterCell *worldCells = nullptr;
        int originX = 0;
        int originY = 0;
        int ringX = 0;
        int ringY = 0;
        uint32_t randomSeed = 0x6D2B79F5u;
        unsigned currentSnapshot = 0;
        float accumulator = 0.0f;
        float seedCountdown = 1.0f;
        float interpolation = 0.0f;
        float smoothedWaterHeight = -32768.0f;
        float waterDistanceScale = 1.0f;
        float waterParameters[4] = { 0.0f, 0.0f, 0.0f, 100000.0f };
        float previousCameraOrigin[3]{};
        bool havePreviousCameraOrigin = false;
        bool hasCameraWaterHeight = false;
        std::chrono::steady_clock::time_point lastFrameTick{};
        bool initialized = false;
    };

    constexpr auto T4WaterNearIndices = [] {
        std::array<uint16_t, T4WaterTileSide * T4WaterTileSide * 6> indices{};
        size_t cursor = 0;
        for (int y = 0; y < T4WaterTileSide; ++y)
        {
            for (int x = 0; x < T4WaterTileSide; ++x)
            {
                const auto top = static_cast<uint16_t>(y * T4WaterMeshSide + x);
                const auto bottom = static_cast<uint16_t>(top + T4WaterMeshSide);
                indices[cursor++] = top;
                indices[cursor++] = bottom;
                indices[cursor++] = top + 1;
                indices[cursor++] = top + 1;
                indices[cursor++] = bottom;
                indices[cursor++] = bottom + 1;
            }
        }
        return indices;
    }();
    static_assert(T4WaterNearIndices.size() / 3 == 512);
    static_assert(T4WaterNearIndices.back() == T4WaterMeshSide * T4WaterMeshSide - 1);

    // PC MP 006C3EA0 builds the far-water 2x2-cell topology from these
    // boundary patterns. Each row is an ordered triangle-index stream into a
    // 3x3 vertex block; the block's four tile-edge predicates select its row.
    constexpr std::array<std::array<uint8_t, 24>, 16> T4WaterFarPatterns = {{
        {{0,3,1, 1,3,4, 1,4,2, 2,4,5, 3,6,4, 4,6,7, 4,7,5, 5,7,8}},
        {{0,3,1, 1,3,4, 1,4,2, 2,4,5, 3,6,4, 4,5,8, 4,8,5}},
        {{0,3,4, 0,4,2, 2,4,5, 3,6,4, 4,6,7, 4,7,5, 5,7,8}},
        {{0,3,2, 2,3,5, 3,6,5, 5,6,8}},
        {{0,3,1, 1,3,4, 1,4,2, 2,4,8, 3,6,4, 4,6,7, 4,7,8}},
        {{0,3,1, 1,3,8, 1,8,2, 3,6,8}},
        {{0,3,2, 3,7,2, 3,6,7, 2,7,8}},
        {{0,3,2, 2,3,8, 3,6,8}},
        {{0,6,4, 0,4,1, 1,4,2, 2,4,5, 4,6,7, 4,7,5, 5,7,8}},
        {{0,6,1, 1,5,2, 1,6,5, 5,6,8}},
        {{0,5,2, 0,7,5, 0,6,7, 5,7,8}},
        {{0,5,2, 0,6,5, 5,6,8}},
        {{0,6,1, 1,6,7, 1,7,2, 2,7,8}},
        {{0,6,1, 1,6,8, 1,8,2}},
        {{0,7,2, 0,6,7, 2,7,8}},
        {{0,6,2, 2,6,8}},
    }};
    constexpr std::array<uint8_t, 16> T4WaterFarPatternLengths = {
        24, 21, 21, 12, 21, 12, 12, 9, 21, 12, 12, 9, 12, 9, 9, 6
    };
    struct T4WaterFarIndexData
    {
        std::array<uint16_t, 16 * 16 * 6> indices{};
        size_t count = 0;
    };
    constexpr T4WaterFarIndexData T4WaterFarMesh = [] {
        T4WaterFarIndexData mesh{};
        for (int y = 0; y < T4WaterTileSide; y += 2)
        {
            for (int x = 0; x < T4WaterTileSide; x += 2)
            {
                const unsigned edgePattern = (x != T4WaterTileSide - 2 ? 4u : 0u)
                    | (x != 0 ? 8u : 0u)
                    | (y != 0 ? 2u : 0u)
                    | (y != T4WaterTileSide - 2 ? 1u : 0u);
                const uint16_t base = static_cast<uint16_t>(y * T4WaterMeshSide + x);
                const std::array<uint16_t, 9> localVertices = {
                    base, static_cast<uint16_t>(base + 1), static_cast<uint16_t>(base + 2),
                    static_cast<uint16_t>(base + T4WaterMeshSide),
                    static_cast<uint16_t>(base + T4WaterMeshSide + 1),
                    static_cast<uint16_t>(base + T4WaterMeshSide + 2),
                    static_cast<uint16_t>(base + 2 * T4WaterMeshSide),
                    static_cast<uint16_t>(base + 2 * T4WaterMeshSide + 1),
                    static_cast<uint16_t>(base + 2 * T4WaterMeshSide + 2)
                };
                for (unsigned i = 0; i < T4WaterFarPatternLengths[edgePattern]; ++i)
                    mesh.indices[mesh.count++] = localVertices[T4WaterFarPatterns[edgePattern][i]];
            }
        }
        return mesh;
    }();
    static_assert(T4WaterFarMesh.count <= T4WaterFarMesh.indices.size());

    struct PreviewWorld
    {
        std::vector<PreviewVertex> vertices;
        std::vector<T4::GfxWorldVertex> originalVertices;
        std::vector<T4::GfxPackedVertex> originalModelVertices;
        std::vector<PreviewLayerVertex> layerVertices;
        std::vector<uint32_t> indices;
        std::vector<PreviewSurface> surfaces;
        std::vector<T4::GfxWorldLodChain> worldLodChains;
        std::vector<T4::GfxWorldLodInfo> worldLodInfos;
        std::vector<uint32_t> worldLodSurfaces;
        std::vector<uint16_t> sortedSurfaceIndices;
        std::vector<uint32_t> sourceSurfaceLookup;
        std::vector<PreviewTexture> textures;
        std::vector<uint32_t> reflectionProbeTextureIndices;
        std::vector<float> reflectionProbeOrigins;
        std::vector<GfxImage> reflectionProbeImages;
        std::vector<PreviewOriginalMaterial> originalMaterials;
        std::vector<PreviewFloatZMaterial> floatZMaterials;
        std::vector<T4::ComWaterCell> waterCells;
        int32_t waterMinX = 0;
        int32_t waterMinY = 0;
        uint32_t waterWidth = 0;
        uint32_t waterHeight = 0;
        const T4::Material *waterMaterial = nullptr;
        const T4::Material *waterFarMaterial = nullptr;
        const T4::MaterialPass *waterNearPass = nullptr;
        const T4::MaterialPass *waterFarPass = nullptr;
        uint32_t waterNearTechniqueIndex = T4::TECHNIQUE_LIT;
        uint32_t waterFarTechniqueIndex = T4::TECHNIQUE_LIT;
        std::vector<PreviewWaterShaderArgument> waterArguments;
        std::vector<PreviewWaterShaderArgument> waterFarArguments;
        float waterDirection = 0.0f;
        std::vector<PreviewBatch> batches;
        std::vector<PreviewModelBatch> skyBatches;
        float skyScale = 1.0f;
        std::vector<PreviewStaticModel> staticModels;
        std::unordered_map<std::string, uint32_t> staticModelIndicesByName;
        std::vector<PreviewStaticModelInstance> staticModelInstances;
        std::vector<PreviewStaticModelInstance> mapDynamicModels;
        T4::GfxLightGrid lightGrid{};
        bool modelVisibilitySamplesResolved = false;
        // IW4 GfxWorld faces use the opposite screen-space winding from the
        // T4/IW3 material-state decoder when drawn through the preview path.
        // Keep this source convention on the world so all IW4 material draws,
        // including future model batches attached to this world, use it.
        bool reverseCullFaces = false;
        bool isIw4 = false;
        std::vector<IW4OatSunLight> iw4SunLights;
        std::vector<IW4OatWorldMaterial> iw4WorldMaterials;
        bool reportedIw4Lighting = false;
        float sunColor[3]{};
        float sunDirection[3]{};
        bool hasSun = false;
        bool hasAuthoredWater = false;
        std::vector<DWORD> waterNearVertexProgram;
        std::vector<DWORD> waterNearPixelProgram;
        std::vector<DWORD> waterFarVertexProgram;
        std::vector<DWORD> waterFarPixelProgram;
        uint32_t worldIndexCount;
        float mins[3];
        float maxs[3];
        uint32_t uniqueMaterialCount;
        uint32_t resolvedMaterialCount;
        uint32_t unresolvedMaterialCount;
        uint32_t unsupportedMaterialCount;
        uint32_t unresolvedImageCount;
        uint32_t unsupportedImageCount;
        uint32_t skippedSurfaceCount;
        uint32_t texturedSurfaceCount;
        uint32_t missingTextureSurfaceCount;
        uint32_t unsupportedTextureSurfaceCount;
        uint32_t nonFiniteVertexCount;
        uint16_t minReferencedIndexValue;
        uint16_t maxReferencedIndexValue;
        uint32_t minReferencedVertexIndex;
        uint32_t maxReferencedVertexIndex;
        uint64_t invalidIndexReferenceCount;
        uint64_t degenerateTriangleCount;
        uint32_t surfaceBoundsOutlierCount;
        bool textureUploadAttempted;
        uint32_t textureUploadFailureCount = 0;
    };

    std::mutex s_payloadMutex;
    std::shared_ptr<PreviewWorld> s_pendingWorld;
    std::mutex s_dynamicModelMutex;
    std::vector<DynamicModelRequest> s_dynamicModelRequests;
    std::vector<DynamicBrushModelRequest> s_dynamicBrushModelRequests;
    const FxEffectDef *s_t4BarrelEffects[3]{};
    uint8_t s_t4BarrelEffectRuntimeStatus[3]{};
    std::string s_t4DestroyedBarrelModelName;
    struct ProviderRecord
    {
        uint32_t firstIndex, indexCount, textureIndex, stateBits0, stateBits1;
        uint32_t instanceIndex; // UINT32_MAX for world-space geometry
        uint8_t samplerState;
        uint32_t lightmapPrimaryTexture = UINT32_MAX;
        uint32_t lightmapSecondaryTexture = UINT32_MAX;
        T4BakedLightingMode lightingMode = T4BakedLightingMode::None;
        uint32_t originalMaterialIndex = UINT32_MAX;
        uint32_t reflectionTexture = UINT32_MAX;
        uint32_t fallbackStateBits0 = 0, fallbackStateBits1 = 0;
        uint32_t surfaceCount = 0;
        bool sunLit = false;
        uint8_t cameraRegion = T4::CAMERA_REGION_LIT;
        uint8_t sortKey = 0;
        uint32_t floatZMaterialIndex = UINT32_MAX;
        uint16_t waterTileIndex = UINT16_MAX;
        uint8_t iw4PrimaryLightIndex = 0;
        bool usesVertexLighting = false;
        uint32_t iw4WorldMaterialIndex = UINT32_MAX;
        bool skyPortal = false;
    };
    struct ProviderFrame
    {
        std::shared_ptr<PreviewWorld> world;
        std::vector<ProviderRecord> records;
        std::vector<PreviewStaticModelInstance> dynamicInstances;
        std::vector<DynamicModelRequest> dynamicRequests;
        std::vector<GfxDrawSurf> opaqueSurfaces;
        std::vector<GfxDrawSurf> blendedSurfaces;
        std::vector<T4WaterTileDraw> waterTiles;
        std::vector<T4WaterPackedVertex> waterVertices[2];
        uint32_t frameCount = 0;
        bool submitted = false;
    };
    ProviderFrame s_providerFrames[2];
    std::array<uint32_t, 12> s_colorTraceSurfaceIndices{};
    unsigned s_colorTraceSurfaceCount = 0;
    unsigned s_colorTraceDrawCount = 0;
    uint32_t s_colorTraceSurfaceFrame = UINT32_MAX;
    struct ModelReceiverProbe
    {
        uint32_t firstIndex = UINT32_MAX, instanceIndex = UINT32_MAX;
        IDirect3DQuery9 *normal = nullptr, *offset = nullptr, *shadowed = nullptr;
        uint32_t lastFrame = 0;
        bool selected = false;
    };
    ModelReceiverProbe s_modelReceiverProbe;

    const PreviewStaticModelInstance *ProviderModelInstance(const ProviderFrame &frame, uint32_t index)
    {
        if (!frame.world) return nullptr;
        if (index < frame.world->staticModelInstances.size())
            return &frame.world->staticModelInstances[index];
        size_t dynamicIndex = static_cast<size_t>(index) - frame.world->staticModelInstances.size();
        if (dynamicIndex < frame.world->mapDynamicModels.size())
            return &frame.world->mapDynamicModels[dynamicIndex];
        dynamicIndex -= frame.world->mapDynamicModels.size();
        return dynamicIndex < frame.dynamicInstances.size() ? &frame.dynamicInstances[dynamicIndex] : nullptr;
    }
    bool s_playerCameraValid = false;
    float s_playerCameraOrigin[3]{};
    float s_playerCameraAxis[3][3]{};
    float s_playerCameraTanHalfFovY = 0.0f;

    // These D3D resources are created, replaced, and used only on the renderer thread.
    std::shared_ptr<PreviewWorld> s_uploadedWorld;
    IDirect3DDevice9 *s_uploadedDevice = nullptr;
    IDirect3DVertexBuffer9 *s_vertexBuffer;
    IDirect3DVertexBuffer9 *s_originalVertexBuffer;
    IDirect3DVertexBuffer9 *s_layerVertexBuffer;
    IDirect3DVertexBuffer9 *s_emptyScorchVertexBuffer;
    IDirect3DVertexBuffer9 *s_originalModelVertexBuffer;
    IDirect3DVolumeTexture9 *s_staticModelLighting = nullptr;
    uint32_t s_staticModelLightingWidth = 0, s_staticModelLightingHeight = 0;
    IDirect3DIndexBuffer9 *s_indexBuffer;
    IDirect3DIndexBuffer9 *s_waterNearIndexBuffer;
    IDirect3DIndexBuffer9 *s_waterFarIndexBuffer;
    IDirect3DVertexBuffer9 *s_waterSnapshotBuffers[2]{};
    IDirect3DVertexShader9 *s_waterNearVertexShader;
    IDirect3DPixelShader9 *s_waterNearPixelShader;
    IDirect3DVertexShader9 *s_waterFarVertexShader = nullptr;
    IDirect3DPixelShader9 *s_waterFarPixelShader = nullptr;
    IDirect3DVertexDeclaration9 *s_waterNearDeclaration;
    IDirect3DVertexDeclaration9 *s_waterFarDeclaration = nullptr;
    bool s_waterSnapshotAllocationAttempted;
    T4WaterSimulation s_waterSimulation;
    IDirect3DStateBlock9 *s_stateBlock;
    IDirect3DDevice9 *s_stateBlockDevice;
    IDirect3DPixelShader9 *s_t4BakedLightingShader = nullptr;
    IDirect3DPixelShader9 *s_iw4BakedLightingShader = nullptr;
    IDirect3DVertexShader9 *s_iw4BakedLightingVertexShader = nullptr;
    IDirect3DVertexShader9 *s_t4BakedLightingVertexShader = nullptr;
    IDirect3DVertexShader9 *s_t4ShadowReceiverVertexShader = nullptr;
    IDirect3DVertexShader9 *s_t4ShadowReceiverOriginalWorldVertexShader = nullptr;
    IDirect3DPixelShader9 *s_t4ShadowReceiverPixelShader = nullptr;
    IDirect3DPixelShader9 *s_t4ShadowReceiverProbePixelShader = nullptr;
    IDirect3DVertexShader9 *s_t4FloatZVertexShader = nullptr;
    IDirect3DPixelShader9 *s_t4FloatZPixelShader = nullptr;
    uint32_t s_t4FloatZFrame = UINT32_MAX;
    IDirect3DDevice9 *s_t4BakedLightingShaderDevice = nullptr;
    struct T4OriginalGpuPass
    {
        IDirect3DVertexShader9 *vertexShader = nullptr;
        IDirect3DPixelShader9 *pixelShader = nullptr;
        IDirect3DVertexDeclaration9 *declaration = nullptr;
    };
    std::map<std::pair<const T4::MaterialPass *, uint8_t>, T4OriginalGpuPass> s_t4OriginalGpuPasses;
    const PreviewWorld *s_failedUploadWorld;
    bool s_drawLogged;
    int s_lastLoggedView = -1;
    int s_lastLoggedWireframe = -1;
    int s_lastLoggedTextureMode = -1;
    int s_lastLoggedModels = -1;
    uint64_t s_successfulDrawCount;
    std::chrono::steady_clock::time_point s_lastProgressLogTime{};
    bool s_progressLogStarted;

    constexpr DWORD T4_PREVIEW_FVF = D3DFVF_XYZ | D3DFVF_DIFFUSE | D3DFVF_TEX3 | D3DFVF_TEXCOORDSIZE3(2);
    constexpr DWORD IW4_PREVIEW_FVF = D3DFVF_XYZ | D3DFVF_DIFFUSE | D3DFVF_TEX4
        | D3DFVF_TEXCOORDSIZE3(2) | D3DFVF_TEXCOORDSIZE4(3);
    constexpr float T4_PREVIEW_FOV_Y = 1.0471975512f;
    constexpr uint32_t T4_PREVIEW_NO_TEXTURE = std::numeric_limits<uint32_t>::max();
    constexpr size_t T4_PREVIEW_MAX_ONE_IMAGE_BYTES = 128u * 1024u * 1024u;
    constexpr size_t T4_PREVIEW_MAX_TOTAL_IMAGE_BYTES = 512u * 1024u * 1024u;

    static std::string LowerAscii(std::string value)
    {
        std::transform(value.begin(), value.end(), value.begin(), [](unsigned char character)
        {
            return static_cast<char>(std::tolower(character));
        });
        return value;
    }

    struct T4IwdArchiveFingerprint
    {
        std::string normalizedPath;
        uintmax_t size = 0;
        int64_t writeTime = 0;
        bool metadataValid = false;

        bool operator==(const T4IwdArchiveFingerprint &other) const
        {
            return normalizedPath == other.normalizedPath && size == other.size
                && writeTime == other.writeTime && metadataValid == other.metadataValid;
        }
    };

    struct T4IwdArchiveFile
    {
        std::string path;
        T4IwdArchiveFingerprint fingerprint;
    };

    struct T4IwdArchiveEntry
    {
        std::string archivePath;
        unsigned long filePosition;
        uint32_t uncompressedSize;
    };

    struct T4IwdArchiveIndex
    {
        std::string normalizedMainPath;
        std::vector<T4IwdArchiveFingerprint> inventory;
        std::unordered_map<std::string, T4IwdArchiveEntry> images;
        std::unordered_map<std::string, T4IwdArchiveEntry> streamedSounds;
        uint32_t archivesScanned = 0;
        uint64_t entryVisits = 0;
        uint64_t duplicateImageKeys = 0;
        double buildMilliseconds = 0.0;
    };

    struct T4IwdArchiveIndexCounters
    {
        std::atomic<uint64_t> builds{ 0 };
        std::atomic<uint64_t> reuses{ 0 };
        std::atomic<uint64_t> entryVisits{ 0 };
        std::atomic<uint64_t> imageLookups{ 0 };
        std::atomic<uint64_t> imageHits{ 0 };
        std::atomic<uint64_t> imageMisses{ 0 };
    };

    std::mutex s_t4IwdArchiveIndexMutex;
    std::shared_ptr<const T4IwdArchiveIndex> s_t4IwdArchiveIndex;
    T4IwdArchiveIndexCounters s_t4IwdArchiveIndexCounters;

    static std::string NormalizeT4IwdPath(const std::filesystem::path &path)
    {
        std::error_code error;
        std::filesystem::path normalized = std::filesystem::weakly_canonical(path, error);
        if (error)
        {
            error.clear();
            normalized = std::filesystem::absolute(path, error);
            if (error)
                normalized = path;
        }
        return LowerAscii(normalized.lexically_normal().string());
    }

    static std::vector<T4IwdArchiveFile> EnumerateT4IwdArchives(
        const std::filesystem::path &mainPath, bool &cacheable)
    {
        std::vector<T4IwdArchiveFile> files;
        std::error_code error;
        for (std::filesystem::directory_iterator it(mainPath, error), end; !error && it != end; it.increment(error))
        {
            if (!it->is_regular_file(error))
                continue;
            if (LowerAscii(it->path().extension().string()) != ".iwd")
                continue;

            T4IwdArchiveFile file{};
            file.path = it->path().string();
            file.fingerprint.normalizedPath = LowerAscii(it->path().lexically_normal().string());
            std::error_code sizeError;
            file.fingerprint.size = std::filesystem::file_size(it->path(), sizeError);
            std::error_code timeError;
            const auto writeTime = std::filesystem::last_write_time(it->path(), timeError);
            file.fingerprint.metadataValid = !sizeError && !timeError;
            if (file.fingerprint.metadataValid)
                file.fingerprint.writeTime = static_cast<int64_t>(writeTime.time_since_epoch().count());
            else
                cacheable = false;
            files.push_back(std::move(file));
        }
        if (error)
            cacheable = false;
        std::sort(files.begin(), files.end(), [](const auto &a, const auto &b) { return a.path < b.path; });
        return files;
    }

    static std::shared_ptr<T4IwdArchiveIndex> BuildT4IwdArchiveIndex(
        const std::string &normalizedMainPath, const std::vector<T4IwdArchiveFile> &archives)
    {
        auto index = std::make_shared<T4IwdArchiveIndex>();
        index->normalizedMainPath = normalizedMainPath;
        index->inventory.reserve(archives.size());
        for (const auto &archive : archives)
            index->inventory.push_back(archive.fingerprint);

        const auto buildStart = std::chrono::steady_clock::now();
        for (const auto &archiveFile : archives)
        {
            unzFile archive = unzOpen(archiveFile.path.c_str());
            if (!archive)
                continue;
            unz_global_info globalInfo{};
            if (unzGetGlobalInfo(archive, &globalInfo) == UNZ_OK && globalInfo.number_entry
                && unzGoToFirstFile(archive) == UNZ_OK)
            {
                for (unsigned long entryIndex = 0; entryIndex < globalInfo.number_entry; ++entryIndex)
                {
                    ++index->entryVisits;
                    unz_file_info fileInfo{};
                    char entryName[512]{};
                    if (unzGetCurrentFileInfo(archive, &fileInfo, entryName, sizeof(entryName), nullptr, 0, nullptr, 0) == UNZ_OK
                        && fileInfo.uncompressed_size <= T4_PREVIEW_MAX_ONE_IMAGE_BYTES)
                    {
                        const std::string normalizedName = LowerAscii(entryName);
                        if (normalizedName.starts_with("images/") && normalizedName.ends_with(".iwi"))
                        {
                            const std::string imageName = normalizedName.substr(7, normalizedName.size() - 11);
                            unsigned long filePosition = 0;
                            if (!imageName.empty() && unzGetCurrentFileInfoPosition(archive, &filePosition) == UNZ_OK)
                            {
                                const auto inserted = index->images.emplace(imageName, T4IwdArchiveEntry{
                                    archiveFile.path, filePosition, static_cast<uint32_t>(fileInfo.uncompressed_size) });
                                if (!inserted.second)
                                    ++index->duplicateImageKeys;
                            }
                        }
                        else if (normalizedName.starts_with("sound/") && normalizedName.ends_with(".wav"))
                        {
                            unsigned long filePosition = 0;
                            if (unzGetCurrentFileInfoPosition(archive, &filePosition) == UNZ_OK)
                                index->streamedSounds.emplace(normalizedName, T4IwdArchiveEntry{
                                    archiveFile.path, filePosition, static_cast<uint32_t>(fileInfo.uncompressed_size) });
                        }
                    }
                    if (entryIndex + 1 < globalInfo.number_entry && unzGoToNextFile(archive) != UNZ_OK)
                        break;
                }
            }
            unzClose(archive);
            ++index->archivesScanned;
        }
        index->buildMilliseconds = std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - buildStart).count();
        return index;
    }

    class T4IwdTextureReader
    {
    public:
        explicit T4IwdTextureReader(const std::string &installPathOverride = {})
        {
            std::string installPath = installPathOverride;
            std::string pathError;
            if (installPath.empty() && !DB_T4_ResolveInstallPath(installPath, pathError))
            {
                Com_PrintError(CON_CHANNEL_GFX, "T4 original textures unavailable: %s\n", pathError.c_str());
                return;
            }
            const std::filesystem::path mainPath = std::filesystem::path(installPath) / "main";
            std::error_code error;
            if (!std::filesystem::is_directory(mainPath, error))
            {
                Com_PrintError(CON_CHANNEL_GFX, "T4 original texture archives are missing: %s\\main\n", installPath.c_str());
                return;
            }

            bool cacheable = true;
            const std::vector<T4IwdArchiveFile> archives = EnumerateT4IwdArchives(mainPath, cacheable);
            const std::string normalizedMainPath = NormalizeT4IwdPath(mainPath);
            std::vector<T4IwdArchiveFingerprint> inventory;
            for (const auto &archive : archives)
                inventory.push_back(archive.fingerprint);

            {
                std::lock_guard<std::mutex> lock(s_t4IwdArchiveIndexMutex);
                if (cacheable && s_t4IwdArchiveIndex
                    && s_t4IwdArchiveIndex->normalizedMainPath == normalizedMainPath
                    && s_t4IwdArchiveIndex->inventory == inventory)
                {
                    m_index = s_t4IwdArchiveIndex;
                    s_t4IwdArchiveIndexCounters.reuses.fetch_add(1, std::memory_order_relaxed);
                }
                else
                {
                    const auto mutableIndex = BuildT4IwdArchiveIndex(normalizedMainPath, archives);
                    m_index = mutableIndex;
                    s_t4IwdArchiveIndexCounters.builds.fetch_add(1, std::memory_order_relaxed);
                    s_t4IwdArchiveIndexCounters.entryVisits.fetch_add(mutableIndex->entryVisits, std::memory_order_relaxed);
                    if (cacheable)
                        s_t4IwdArchiveIndex = m_index;
                    else
                        s_t4IwdArchiveIndex.reset();
                    Com_Printf(CON_CHANNEL_SYSTEM,
                        "T4 WaW IWD index: scanned %u archives, visited %llu entries, indexed %zu .iwi images and %zu streamed sounds (%llu duplicate image keys) in %.2f ms from '%s\\main'%s.\n",
                        mutableIndex->archivesScanned, static_cast<unsigned long long>(mutableIndex->entryVisits),
                        mutableIndex->images.size(), mutableIndex->streamedSounds.size(),
                        static_cast<unsigned long long>(mutableIndex->duplicateImageKeys),
                        mutableIndex->buildMilliseconds, installPath.c_str(), cacheable ? "" : " (inventory metadata unavailable; not cached)");
                }
            }
        }

        ~T4IwdTextureReader()
        {
            for (const auto &entry : m_openArchives)
                unzClose(entry.second);
        }

        bool ReadImage(const char *imageName, std::vector<uint8_t> &data)
        {
            if (!imageName || !imageName[0] || !m_index)
                return false;
            // A leading comma denotes an external asset reference in the T4 zone.
            if (imageName[0] == ',') ++imageName;
            s_t4IwdArchiveIndexCounters.imageLookups.fetch_add(1, std::memory_order_relaxed);
            const auto indexEntry = m_index->images.find(LowerAscii(imageName));
            if (indexEntry == m_index->images.end())
            {
                s_t4IwdArchiveIndexCounters.imageMisses.fetch_add(1, std::memory_order_relaxed);
                if (Dvar_GetInt("t4preview_materialdiagnostics")) Com_Printf(CON_CHANNEL_SYSTEM, "T4 IWI probe: %s absent from index.\n", imageName);
                return false;
            }
            s_t4IwdArchiveIndexCounters.imageHits.fetch_add(1, std::memory_order_relaxed);

            const T4IwdArchiveEntry &archiveEntry = indexEntry->second;
            unzFile archive = nullptr;
            auto openEntry = m_openArchives.find(archiveEntry.archivePath);
            if (openEntry == m_openArchives.end())
            {
                archive = unzOpen(archiveEntry.archivePath.c_str());
                if (!archive)
                    return false;
                m_openArchives.emplace(archiveEntry.archivePath, archive);
            }
            else
            {
                archive = openEntry->second;
            }

            const int seekStatus = unzSetCurrentFileInfoPosition(archive, archiveEntry.filePosition);
            const int openStatus = seekStatus == UNZ_OK ? unzOpenCurrentFile(archive) : seekStatus;
            if (seekStatus != UNZ_OK || openStatus != UNZ_OK)
            {
                if (Dvar_GetInt("t4preview_materialdiagnostics")) Com_Printf(CON_CHANNEL_SYSTEM, "T4 IWI probe: %s in %s seek %d open %d.\n", imageName, archiveEntry.archivePath.c_str(), seekStatus, openStatus);
                return false;
            }

            data.resize(archiveEntry.uncompressedSize);
            size_t readOffset = 0;
            bool readSucceeded = true;
            while (readOffset < data.size())
            {
                const unsigned int chunkSize = static_cast<unsigned int>(std::min<size_t>(data.size() - readOffset, 1u << 20));
                const int bytesRead = unzReadCurrentFile(archive, data.data() + readOffset, chunkSize);
                if (bytesRead <= 0)
                {
                    readSucceeded = false;
                    break;
                }
                readOffset += static_cast<size_t>(bytesRead);
            }
            const int closeResult = unzCloseCurrentFile(archive);
            if (!readSucceeded || readOffset != data.size() || closeResult != UNZ_OK)
            {
                if (Dvar_GetInt("t4preview_materialdiagnostics")) Com_Printf(CON_CHANNEL_SYSTEM, "T4 IWI probe: %s read %zu/%zu close %d.\n", imageName, readOffset, data.size(), closeResult);
                data.clear();
                return false;
            }
            ++m_imagesRead;
            return true;
        }

        bool ReadStreamedSound(const char *directory, const char *soundName, std::vector<uint8_t> &data)
        {
            if (!soundName || !*soundName || !m_index)
                return false;
            std::string path = "sound/";
            if (directory && *directory)
            {
                std::string normalizedDirectory = directory;
                std::replace(normalizedDirectory.begin(), normalizedDirectory.end(), '\\', '/');
                if (LowerAscii(normalizedDirectory).starts_with("sound/"))
                    path = normalizedDirectory;
                else
                    path += normalizedDirectory;
                if (path.back() != '/') path.push_back('/');
            }
            std::string normalizedName = soundName;
            std::replace(normalizedName.begin(), normalizedName.end(), '\\', '/');
            path += normalizedName;
            const std::string key = LowerAscii(path);
            const auto indexEntry = m_index->streamedSounds.find(key);
            if (indexEntry == m_index->streamedSounds.end())
            {
                if (Dvar_GetInt("t4preview_materialdiagnostics"))
                    Com_Printf(CON_CHANNEL_SOUND, "T4 streamed sound probe: %s absent from the WaW IWD index.\n", key.c_str());
                return false;
            }

            const T4IwdArchiveEntry &archiveEntry = indexEntry->second;
            unzFile archive = nullptr;
            auto openEntry = m_openArchives.find(archiveEntry.archivePath);
            if (openEntry == m_openArchives.end())
            {
                archive = unzOpen(archiveEntry.archivePath.c_str());
                if (!archive)
                    return false;
                m_openArchives.emplace(archiveEntry.archivePath, archive);
            }
            else
                archive = openEntry->second;

            const int seekStatus = unzSetCurrentFileInfoPosition(archive, archiveEntry.filePosition);
            const int openStatus = seekStatus == UNZ_OK ? unzOpenCurrentFile(archive) : seekStatus;
            if (seekStatus != UNZ_OK || openStatus != UNZ_OK)
                return false;

            data.resize(archiveEntry.uncompressedSize);
            size_t readOffset = 0;
            bool readSucceeded = true;
            while (readOffset < data.size())
            {
                const unsigned int chunkSize = static_cast<unsigned int>(std::min<size_t>(data.size() - readOffset, 1u << 20));
                const int bytesRead = unzReadCurrentFile(archive, data.data() + readOffset, chunkSize);
                if (bytesRead <= 0)
                {
                    readSucceeded = false;
                    break;
                }
                readOffset += static_cast<size_t>(bytesRead);
            }
            const int closeResult = unzCloseCurrentFile(archive);
            if (!readSucceeded || readOffset != data.size() || closeResult != UNZ_OK)
            {
                data.clear();
                return false;
            }
            return true;
        }

        uint32_t ImagesRead() const { return m_imagesRead; }

    private:
        std::shared_ptr<const T4IwdArchiveIndex> m_index;
        std::unordered_map<std::string, unzFile> m_openArchives;
        uint32_t m_imagesRead = 0;
    };

    static void LogT4IwdArchiveIndexCounters(const char *stage)
    {
        Com_Printf(CON_CHANNEL_SYSTEM,
            "T4 IWD index metrics after %s: %llu index builds, %llu shared-index reuses, %llu metadata entry visits; %llu image lookups (%llu indexed, %llu absent).\n",
            stage,
            static_cast<unsigned long long>(s_t4IwdArchiveIndexCounters.builds.load(std::memory_order_relaxed)),
            static_cast<unsigned long long>(s_t4IwdArchiveIndexCounters.reuses.load(std::memory_order_relaxed)),
            static_cast<unsigned long long>(s_t4IwdArchiveIndexCounters.entryVisits.load(std::memory_order_relaxed)),
            static_cast<unsigned long long>(s_t4IwdArchiveIndexCounters.imageLookups.load(std::memory_order_relaxed)),
            static_cast<unsigned long long>(s_t4IwdArchiveIndexCounters.imageHits.load(std::memory_order_relaxed)),
            static_cast<unsigned long long>(s_t4IwdArchiveIndexCounters.imageMisses.load(std::memory_order_relaxed)));
    }

    uint32_t HeightDebugColor(float normalizedHeight)
    {
        const float height = std::clamp(normalizedHeight, 0.0f, 1.0f);
        struct ColorStop
        {
            float height;
            float r, g, b;
        };
        constexpr ColorStop stops[] = {
            { 0.00f, 36.0f, 76.0f, 176.0f },
            { 0.28f, 42.0f, 148.0f, 112.0f },
            { 0.56f, 168.0f, 178.0f, 74.0f },
            { 0.80f, 190.0f, 120.0f, 68.0f },
            { 1.00f, 220.0f, 210.0f, 180.0f },
        };
        constexpr size_t stopCount = sizeof(stops) / sizeof(stops[0]);
        size_t stop = 1;
        while (stop < stopCount - 1 && height > stops[stop].height)
            ++stop;
        const ColorStop &a = stops[stop - 1];
        const ColorStop &b = stops[stop];
        const float t = (height - a.height) / (b.height - a.height);
        const int r = static_cast<int>(a.r + (b.r - a.r) * t);
        const int g = static_cast<int>(a.g + (b.g - a.g) * t);
        const int blue = static_cast<int>(a.b + (b.b - a.b) * t);
        return D3DCOLOR_XRGB(r, g, blue);
    }

    float Dot(const float a[3], const float b[3])
    {
        return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
    }

    void Cross(const float a[3], const float b[3], float out[3])
    {
        out[0] = a[1] * b[2] - a[2] * b[1];
        out[1] = a[2] * b[0] - a[0] * b[2];
        out[2] = a[0] * b[1] - a[1] * b[0];
    }

    bool Normalize(float value[3])
    {
        const float length = std::sqrt(Dot(value, value));
        if (!std::isfinite(length) || length < 0.0001f)
            return false;
        value[0] /= length;
        value[1] /= length;
        value[2] /= length;
        return true;
    }

    bool BuildPreviewMatrices(
        const PreviewWorld &world,
        float aspect,
        int viewIndex,
        D3DMATRIX &view,
        D3DMATRIX &projection,
        float eyeOut[3],
        float targetOut[3],
        float &distanceOut,
        float &radiusOut)
    {
        const float center[3] = {
            (world.mins[0] + world.maxs[0]) * 0.5f,
            (world.mins[1] + world.maxs[1]) * 0.5f,
            (world.mins[2] + world.maxs[2]) * 0.5f,
        };
        const float extent[3] = {
            world.maxs[0] - world.mins[0],
            world.maxs[1] - world.mins[1],
            world.maxs[2] - world.mins[2],
        };
        const float radius = std::max(0.5f * std::sqrt(Dot(extent, extent)), 1.0f);
        float direction[3]{};
        float worldUp[3] = { 0.0f, 0.0f, 1.0f };
        if (viewIndex == 1)
        {
            direction[0] = -0.82f;
            direction[1] = 0.39f;
            direction[2] = -0.28f;
        }
        else if (viewIndex == 2)
        {
            direction[2] = 1.0f;
            worldUp[1] = 1.0f;
            worldUp[2] = 0.0f;
        }
        else
        {
            // Default diagnostic camera starts at the center of decoded world bounds.
            direction[0] = 0.82f;
            direction[1] = -0.39f;
            direction[2] = 0.28f;
        }
        if (!Normalize(direction))
            return false;

        const float halfFovY = T4_PREVIEW_FOV_Y * 0.5f;
        float distance = 0.0f;
        float eye[3]{};
        float forward[3]{};
        if (viewIndex < 2)
        {
            std::memcpy(eye, center, sizeof(eye));
            std::memcpy(forward, direction, sizeof(forward));
            // Some SP/co-op maps author their initial player positions as
            // script structs. Use the original first position for the default
            // development view instead of the center of the skybox bounds.
            const T4OatMapProviderView *map = DB_T4OatGetMapProviderView();
            if (viewIndex == 0 && map && map->hasSelectedSpawnPoint
                && map->selectedSpawnIndex < map->spawnPoints.size())
            {
                const T4OatSpawnPoint &spawn = map->spawnPoints[map->selectedSpawnIndex];
                if (spawn.className == "script_struct")
                {
                    std::memcpy(eye, spawn.origin, sizeof(eye));
                    eye[2] += 60.0f;
                    const float yaw = spawn.angles[1] * 0.01745329252f;
                    const float pitch = spawn.angles[0] * 0.01745329252f;
                    forward[0] = std::cos(pitch) * std::cos(yaw);
                    forward[1] = std::cos(pitch) * std::sin(yaw);
                    forward[2] = -std::sin(pitch);
                }
            }
            for (int axis = 0; axis < 3; ++axis)
                targetOut[axis] = eye[axis] + forward[axis] * radius;
        }
        else
        {
            const float halfFovX = std::atan(std::tan(halfFovY) * std::max(aspect, 0.1f));
            const float halfFov = std::min(halfFovX, halfFovY);
            distance = radius / std::sin(halfFov) * 1.08f;
            for (int axis = 0; axis < 3; ++axis)
            {
                eye[axis] = center[axis] + direction[axis] * distance;
                forward[axis] = center[axis] - eye[axis];
                targetOut[axis] = center[axis];
            }
        }
        float right[3];
        float up[3];
        if (!Normalize(forward))
            return false;
        Cross(worldUp, forward, right);
        if (!Normalize(right))
            return false;
        Cross(forward, right, up);
        if (!Normalize(up))
            return false;

        std::memset(&view, 0, sizeof(view));
        view._11 = right[0]; view._12 = up[0]; view._13 = forward[0];
        view._21 = right[1]; view._22 = up[1]; view._23 = forward[1];
        view._31 = right[2]; view._32 = up[2]; view._33 = forward[2];
        view._41 = -Dot(right, eye);
        view._42 = -Dot(up, eye);
        view._43 = -Dot(forward, eye);
        view._44 = 1.0f;

        const float yScale = 1.0f / std::tan(halfFovY);
        const float nearClip = viewIndex == 0 ? 0.05f : std::max(0.05f, distance - radius * 1.1f);
        const float farClip = viewIndex == 0 ? radius * 1.1f : distance + radius * 1.1f;
        std::memset(&projection, 0, sizeof(projection));
        projection._11 = yScale / std::max(aspect, 0.1f);
        projection._22 = yScale;
        projection._33 = farClip / (farClip - nearClip);
        projection._34 = 1.0f;
        projection._43 = -(nearClip * farClip) / (farClip - nearClip);
        std::memcpy(eyeOut, eye, sizeof(eye));
        distanceOut = distance;
        radiusOut = radius;
        return true;
    }

    bool BuildPlayerMatrices(
        const float origin[3],
        const float axis[3][3],
        float tanHalfFovY,
        float aspect,
        D3DMATRIX &view,
        D3DMATRIX &projection,
        float eyeOut[3],
        float targetOut[3],
        float &distanceOut,
        float &radiusOut)
    {
        float forward[3] = { axis[0][0], axis[0][1], axis[0][2] };
        // MatrixForViewer uses the negated CoD right axis for screen-right.
        // Keep the direct-D3D Castle view in the same handedness as IW3.
        float right[3] = { -axis[1][0], -axis[1][1], -axis[1][2] };
        float up[3] = { axis[2][0], axis[2][1], axis[2][2] };
        if (!Normalize(forward) || !Normalize(right) || !Normalize(up)
            || !std::isfinite(tanHalfFovY) || tanHalfFovY <= 0.001f)
            return false;

        std::memset(&view, 0, sizeof(view));
        view._11 = right[0]; view._12 = up[0]; view._13 = forward[0];
        view._21 = right[1]; view._22 = up[1]; view._23 = forward[1];
        view._31 = right[2]; view._32 = up[2]; view._33 = forward[2];
        view._41 = -Dot(right, origin);
        view._42 = -Dot(up, origin);
        view._43 = -Dot(forward, origin);
        view._44 = 1.0f;

        constexpr float nearClip = 0.05f;
        constexpr float farClip = 32768.0f;
        std::memset(&projection, 0, sizeof(projection));
        projection._11 = 1.0f / (tanHalfFovY * std::max(aspect, 0.1f));
        projection._22 = 1.0f / tanHalfFovY;
        projection._33 = farClip / (farClip - nearClip);
        projection._34 = 1.0f;
        projection._43 = -(nearClip * farClip) / (farClip - nearClip);
        std::memcpy(eyeOut, origin, sizeof(float) * 3);
        for (int axisIndex = 0; axisIndex < 3; ++axisIndex)
            targetOut[axisIndex] = origin[axisIndex] + forward[axisIndex] * 512.0f;
        distanceOut = 0.0f;
        radiusOut = farClip;
        return true;
    }

    void TransformStaticModelPoint(const float point[3], const T4::GfxPackedPlacement &placement, float out[3])
    {
        const float scaled[3] = { point[0] * placement.scale, point[1] * placement.scale, point[2] * placement.scale };
        out[0] = scaled[0] * placement.axis[0][0] + scaled[1] * placement.axis[1][0]
            + scaled[2] * placement.axis[2][0] + placement.origin[0];
        out[1] = scaled[0] * placement.axis[0][1] + scaled[1] * placement.axis[1][1]
            + scaled[2] * placement.axis[2][1] + placement.origin[1];
        out[2] = scaled[0] * placement.axis[0][2] + scaled[1] * placement.axis[1][2]
            + scaled[2] * placement.axis[2][2] + placement.origin[2];
    }

    void BuildStaticModelWorldMatrix(const PreviewStaticModelInstance &instance, D3DMATRIX &matrix)
    {
        std::memset(&matrix, 0, sizeof(matrix));
        matrix._11 = instance.axis[0][0] * instance.scale;
        matrix._12 = instance.axis[0][1] * instance.scale;
        matrix._13 = instance.axis[0][2] * instance.scale;
        matrix._21 = instance.axis[1][0] * instance.scale;
        matrix._22 = instance.axis[1][1] * instance.scale;
        matrix._23 = instance.axis[1][2] * instance.scale;
        matrix._31 = instance.axis[2][0] * instance.scale;
        matrix._32 = instance.axis[2][1] * instance.scale;
        matrix._33 = instance.axis[2][2] * instance.scale;
        matrix._41 = instance.origin[0];
        matrix._42 = instance.origin[1];
        matrix._43 = instance.origin[2];
        matrix._44 = 1.0f;
    }

    D3DBLEND PreviewDecodeBlendFactor(uint32_t factor)
    {
        return factor == 0 ? D3DBLEND_ZERO : static_cast<D3DBLEND>(factor);
    }

    D3DBLENDOP PreviewDecodeBlendOperation(uint32_t operation)
    {
        return operation <= T4::GFXS_BLENDOP_MAX ? static_cast<D3DBLENDOP>(operation) : D3DBLENDOP_ADD;
    }

    D3DCULL PreviewDecodeCullMode(uint32_t stateBits0, bool reverseCullFaces = false)
    {
        const uint32_t cull = stateBits0 & T4::GFXS0_CULL_MASK;
        if (cull == T4::GFXS0_CULL_NONE)
            return D3DCULL_NONE;
        const bool cullFrontFaces = (cull == T4::GFXS0_CULL_FRONT) != reverseCullFaces;
        if (cullFrontFaces)
            return D3DCULL_CW;
        return D3DCULL_CCW;
    }

    uint32_t EnsureT4DecalPolygonOffset(uint32_t stateBits1, bool isDecal)
    {
        if (!isDecal)
            return stateBits1;

        const uint32_t polygonOffset = stateBits1 & T4::GFXS1_POLYGON_OFFSET_MASK;
        if (polygonOffset < T4::GFXS1_POLYGON_OFFSET_1)
            stateBits1 = (stateBits1 & ~T4::GFXS1_POLYGON_OFFSET_MASK) | T4::GFXS1_POLYGON_OFFSET_1;
        return stateBits1;
    }

    void ApplyPreviewMaterialState(IDirect3DDevice9 *device, uint32_t stateBits0, uint32_t stateBits1,
        bool reverseCullFaces = false)
    {
        const uint32_t alphaTestMode = stateBits0 & T4::GFXS0_ATEST_MASK;
        const bool alphaTestEnabled = (stateBits0 & T4::GFXS0_ATEST_DISABLE) == 0 && alphaTestMode != 0;
        device->SetRenderState(D3DRS_ALPHATESTENABLE, alphaTestEnabled ? TRUE : FALSE);
        device->SetRenderState(D3DRS_CULLMODE, PreviewDecodeCullMode(stateBits0, reverseCullFaces));
        const DWORD colorWriteMask = ((stateBits0 & T4::GFXS0_COLORWRITE_RGB) ? 0x07u : 0u)
            | ((stateBits0 & T4::GFXS0_COLORWRITE_ALPHA) ? 0x08u : 0u);
        device->SetRenderState(D3DRS_COLORWRITEENABLE, colorWriteMask);
        if (alphaTestEnabled)
        {
            DWORD comparison = D3DCMP_GREATEREQUAL;
            DWORD reference = 128;
            if (alphaTestMode == T4::GFXS0_ATEST_GT_0)
            {
                comparison = D3DCMP_GREATER;
                reference = 0;
            }
            else if (alphaTestMode == T4::GFXS0_ATEST_LT_128)
            {
                comparison = D3DCMP_LESS;
                reference = 128;
            }
            device->SetRenderState(D3DRS_ALPHAFUNC, comparison);
            device->SetRenderState(D3DRS_ALPHAREF, reference);
        }

        const uint32_t rgbBlendOperation = (stateBits0 & T4::GFXS0_BLENDOP_RGB_MASK) >> T4::GFXS0_BLENDOP_RGB_SHIFT;
        const bool blendEnabled = rgbBlendOperation != T4::GFXS_BLENDOP_DISABLED;
        device->SetRenderState(D3DRS_ALPHABLENDENABLE, blendEnabled ? TRUE : FALSE);
        if (blendEnabled)
        {
            const uint32_t rgbSource = (stateBits0 & T4::GFXS0_SRCBLEND_RGB_MASK) >> T4::GFXS0_SRCBLEND_RGB_SHIFT;
            const uint32_t rgbDestination = (stateBits0 & T4::GFXS0_DSTBLEND_RGB_MASK) >> T4::GFXS0_DSTBLEND_RGB_SHIFT;
            device->SetRenderState(D3DRS_BLENDOP, PreviewDecodeBlendOperation(rgbBlendOperation));
            device->SetRenderState(D3DRS_SRCBLEND, PreviewDecodeBlendFactor(rgbSource));
            device->SetRenderState(D3DRS_DESTBLEND, PreviewDecodeBlendFactor(rgbDestination));
            const uint32_t alphaBlendOperation = (stateBits0 & T4::GFXS0_BLENDOP_ALPHA_MASK) >> T4::GFXS0_BLENDOP_ALPHA_SHIFT;
            if (alphaBlendOperation != T4::GFXS_BLENDOP_DISABLED)
            {
                const uint32_t alphaSource = (stateBits0 & T4::GFXS0_SRCBLEND_ALPHA_MASK) >> T4::GFXS0_SRCBLEND_ALPHA_SHIFT;
                const uint32_t alphaDestination = (stateBits0 & T4::GFXS0_DSTBLEND_ALPHA_MASK) >> T4::GFXS0_DSTBLEND_ALPHA_SHIFT;
                device->SetRenderState(D3DRS_SEPARATEALPHABLENDENABLE, TRUE);
                device->SetRenderState(D3DRS_BLENDOPALPHA, PreviewDecodeBlendOperation(alphaBlendOperation));
                device->SetRenderState(D3DRS_SRCBLENDALPHA, PreviewDecodeBlendFactor(alphaSource));
                device->SetRenderState(D3DRS_DESTBLENDALPHA, PreviewDecodeBlendFactor(alphaDestination));
            }
            else
            {
                device->SetRenderState(D3DRS_SEPARATEALPHABLENDENABLE, FALSE);
            }
        }
        else
        {
            device->SetRenderState(D3DRS_SEPARATEALPHABLENDENABLE, FALSE);
        }

        const bool depthTestEnabled = (stateBits1 & T4::GFXS1_DEPTHTEST_DISABLE) == 0;
        const uint32_t depthTest = (stateBits1 & T4::GFXS1_DEPTHTEST_MASK) >> T4::GFXS1_DEPTHTEST_SHIFT;
        static constexpr DWORD depthFunctions[] = { D3DCMP_ALWAYS, D3DCMP_LESS, D3DCMP_EQUAL, D3DCMP_LESSEQUAL };
        device->SetRenderState(D3DRS_ZENABLE, depthTestEnabled ? D3DZB_TRUE : D3DZB_FALSE);
        device->SetRenderState(D3DRS_ZWRITEENABLE, (stateBits1 & T4::GFXS1_DEPTHWRITE) ? TRUE : FALSE);
        device->SetRenderState(D3DRS_ZFUNC, depthFunctions[std::min<uint32_t>(depthTest, 3)]);
        // T4 and IW3 use the same polygon-offset state encoding. Apply it on
        // every material, including offset zero, to prevent state leaking into
        // subsequent draws. Several original decal layers rely on offset 1.
        R_ForceSetPolygonOffset(device, static_cast<char>(stateBits1));
    }

    T4BakedLightingMode GetT4BakedLightingMode(const T4::Material *material, bool worldHasSun)
    {
        if (!material || !material->techniqueSet || !material->textureTable) return T4BakedLightingMode::None;
        const auto *set = DB_T4OatResolveTechniqueSet(material->techniqueSet);
        if (!set) return T4BakedLightingMode::None;
        const auto *sceneTechnique = set->techniques[T4::TECHNIQUE_LIT_SUN];
        if (sceneTechnique && sceneTechnique->passCount == 1
            && (sceneTechnique->flags & MTL_TECHFLAG_NEEDS_RESOLVED_POST_SUN))
        {
            const auto &pass = sceneTechnique->passArray[0];
            bool floatZ = false, sceneColor = false;
            const unsigned count = pass.perPrimArgCount + pass.perObjArgCount + pass.stableArgCount;
            for (unsigned i=0; pass.args && i<count; ++i)
                if (pass.args[i].type == T4::MTL_ARG_CODE_PIXEL_SAMPLER)
                {
                    floatZ |= pass.args[i].u.codeSampler == T4::TEXTURE_SRC_CODE_RAW_FLOATZ;
                    sceneColor |= pass.args[i].u.codeSampler == T4::TEXTURE_SRC_CODE_RESOLVED_POST_SUN;
                }
            if (floatZ && sceneColor) return T4BakedLightingMode::SceneRefractive;
        }
        const auto compatible = [](const T4::MaterialTechnique *tech, bool sun)
        {
            if (!tech || tech->passCount != 1 || !tech->passArray[0].pixelShader || !tech->passArray[0].vertexShader) return false;
            const unsigned flags = tech->passArray[0].customSamplerFlags;
            return (flags & (1u << T4::CUSTOM_SAMPLER_LIGHTMAP_SECONDARY))
                && (!sun || (flags & (1u << T4::CUSTOM_SAMPLER_LIGHTMAP_PRIMARY)));
        };
        if (worldHasSun && compatible(set->techniques[T4::TECHNIQUE_LIT_SUN], true)) return T4BakedLightingMode::LitSunNormalDetail;
        if (compatible(set->techniques[T4::TECHNIQUE_LIT], false)) return T4BakedLightingMode::LitNormalDetail;
        return T4BakedLightingMode::None;
    }

    void GetT4MaterialStateBits(const T4::Material *material, uint32_t &stateBits0, uint32_t &stateBits1,
        uint32_t preferredTechnique = T4::TECHNIQUE_LIT, bool applyDecalOffset = true)
    {
        stateBits0 = T4::GFXS0_ATEST_DISABLE;
        stateBits1 = T4::GFXS1_DEPTHWRITE | T4::GFXS1_DEPTHTEST_LESS;
        const auto applyGlobalDecalOffset = [&]()
        {
            stateBits1 = EnsureT4DecalPolygonOffset(stateBits1,
                applyDecalOffset && material && material->cameraRegion == T4::CAMERA_REGION_DECAL);
        };
        if (!material || !material->stateBitsTable || !material->stateBitsCount)
        {
            applyGlobalDecalOffset();
            return;
        }

        const uint32_t preferredTechniques[] = { preferredTechnique, T4::TECHNIQUE_LIT, T4::TECHNIQUE_UNLIT };
        for (const uint32_t technique : preferredTechniques)
        {
            const uint32_t entry = static_cast<unsigned char>(material->stateBitsEntry[technique]);
            if (entry >= material->stateBitsCount)
                continue;
            stateBits0 = material->stateBitsTable[entry].loadBits.raw[0];
            stateBits1 = material->stateBitsTable[entry].loadBits.raw[1];
            applyGlobalDecalOffset();
            return;
        }
        applyGlobalDecalOffset();
    }

    bool IsT4OpaqueDepthWritingState(uint32_t stateBits0, uint32_t stateBits1)
    {
        const uint32_t blendOperation = (stateBits0 & T4::GFXS0_BLENDOP_RGB_MASK) >> T4::GFXS0_BLENDOP_RGB_SHIFT;
        return (stateBits1 & T4::GFXS1_DEPTHWRITE) != 0
            && (stateBits1 & T4::GFXS1_POLYGON_OFFSET_MASK) == 0
            && blendOperation == T4::GFXS_BLENDOP_DISABLED;
    }

    bool T4VertexShaderHasFloat4ConstantAt(
        const T4::MaterialVertexShader *shader, uint16_t registerIndex, const char *constantName)
    {
        if (!shader || !shader->prog.loadDef.program || !constantName)
            return false;

        ID3DXConstantTable *table = nullptr;
        if (FAILED(D3DXGetShaderConstantTable(
                reinterpret_cast<const DWORD *>(shader->prog.loadDef.program), &table)) || !table)
            return false;

        D3DXHANDLE handle = table->GetConstantByName(nullptr, constantName);
        D3DXCONSTANT_DESC desc{};
        UINT count = 1;
        const bool matches = handle && SUCCEEDED(table->GetConstantDesc(handle, &desc, &count))
            && desc.RegisterSet == D3DXRS_FLOAT4 && desc.RegisterIndex == registerIndex;
        table->Release();
        return matches;
    }

    int TranslateT4FloatZCodeConstant(
        uint32_t t4Constant, const T4::MaterialVertexShader *shader, uint16_t destination)
    {
        // In WaW's authored floatz_build shader, c20 is named depthFromClip
        // and computes clip depth with dp4. Some T4 build-float-Z material
        // records label the same c20 argument CODE_MESH_ARG_1. The BO1 depth
        // prepass initializes depthFromClip to (0,0,0,1) before its authored
        // float-Z material draws. Resolve this T4 material/shader contract by
        // reflected name instead of binding an unrelated FX code-mesh value.
        if (t4Constant == T4::CONST_SRC_CODE_CODE_MESH_ARG_1
            && T4VertexShaderHasFloat4ConstantAt(shader, destination, "depthFromClip"))
            return CONST_SRC_CODE_DEPTH_FROM_CLIP;

        switch (t4Constant)
        {
        case 0x6b: return CONST_SRC_CODE_TRANSPOSE_WORLD_MATRIX;
        case 0x7b: return CONST_SRC_CODE_TRANSPOSE_VIEW_PROJECTION_MATRIX;
        case 0x2a: return CONST_SRC_CODE_FOG;
        case 0x2b: return CONST_SRC_CODE_FOG_COLOR;
        case 0x35: return CONST_SRC_CODE_CLIP_SPACE_LOOKUP_SCALE;
        case 0x36: return CONST_SRC_CODE_CLIP_SPACE_LOOKUP_OFFSET;
        default:
            if (t4Constant < CONST_SRC_TOTAL_COUNT) return static_cast<int>(t4Constant);
            if (t4Constant >= CONST_SRC_FIRST_CODE_MATRIX + 47
                && t4Constant < CONST_SRC_TOTAL_COUNT + 47)
                return static_cast<int>(t4Constant - 47);
            return -1;
        }
    }

    bool T4VertexShaderUsesFloat4Register(const T4::MaterialVertexShader *shader, uint16_t registerIndex)
    {
        if (!shader || !shader->prog.loadDef.program) return true;

        ID3DXBuffer *disassembly = nullptr;
        const HRESULT disassemblyResult = D3DXDisassembleShader(
            reinterpret_cast<const DWORD *>(shader->prog.loadDef.program), FALSE, nullptr, &disassembly);
        if (FAILED(disassemblyResult) || !disassembly)
        {
            static unsigned loggedDisassemblyFailures = 0;
            if (loggedDisassemblyFailures < 2)
            {
                Com_PrintWarning(CON_CHANNEL_GFX,
                    "T4 float-Z cannot inspect shader %s for c%u (D3DX 0x%08X).\n",
                    shader->name ? shader->name : "<unnamed>", registerIndex, static_cast<unsigned>(disassemblyResult));
                ++loggedDisassemblyFailures;
            }
            return true;
        }

        // The constant table lists declared constants even when the compiler
        // emitted no instruction that reads them. T4 float-Z techniques can
        // therefore carry a stale codeMeshArg1 binding at c20. Treating that
        // declaration as a live input made the provider reject every authored
        // pass because it has no per-mesh argument for the depth-only shader.
        // Inspect executable assembly operands instead; retain the safe
        // fallback when disassembly is unavailable.
        bool referenced = false;
        const char *text = static_cast<const char *>(disassembly->GetBufferPointer());
        const size_t length = disassembly->GetBufferSize();
        size_t lineStart = 0;
        while (!referenced && lineStart < length)
        {
            size_t lineEnd = lineStart;
            while (lineEnd < length && text[lineEnd] != '\n' && text[lineEnd] != '\r')
                ++lineEnd;
            size_t instructionEnd = lineStart;
            while (instructionEnd < lineEnd
                && !(text[instructionEnd] == '/' && instructionEnd + 1 < lineEnd && text[instructionEnd + 1] == '/'))
                ++instructionEnd;

            size_t first = lineStart;
            while (first < instructionEnd && std::isspace(static_cast<unsigned char>(text[first])))
                ++first;
            const bool constantDefinition = instructionEnd - first >= 3
                && text[first] == 'd' && text[first + 1] == 'e' && text[first + 2] == 'f'
                && (first + 3 == instructionEnd || std::isspace(static_cast<unsigned char>(text[first + 3])));

            if (!constantDefinition)
            {
                for (size_t i = first; i < instructionEnd; ++i)
                {
                    if (text[i] != 'c' || (i > first && (std::isalnum(static_cast<unsigned char>(text[i - 1])) || text[i - 1] == '_')))
                        continue;
                    size_t digitEnd = i + 1;
                    unsigned operandRegister = 0;
                    while (digitEnd < instructionEnd && std::isdigit(static_cast<unsigned char>(text[digitEnd])))
                    {
                        operandRegister = operandRegister * 10 + static_cast<unsigned>(text[digitEnd] - '0');
                        ++digitEnd;
                    }
                    if (digitEnd == i + 1
                        || (digitEnd < instructionEnd && (std::isalnum(static_cast<unsigned char>(text[digitEnd])) || text[digitEnd] == '_')))
                        continue;
                    if (operandRegister == registerIndex)
                    {
                        referenced = true;
                        break;
                    }
                }
            }

            lineStart = lineEnd;
            while (lineStart < length && (text[lineStart] == '\n' || text[lineStart] == '\r'))
                ++lineStart;
        }
        disassembly->Release();
        return referenced;
    }

    uint32_t T4ShadowBuildTechniqueType()
    {
        return gfxMetrics.shadowmapBuildTechType == TECHNIQUE_BUILD_SHADOWMAP_COLOR
            ? T4::TECHNIQUE_BUILD_SHADOWMAP_COLOR : T4::TECHNIQUE_BUILD_SHADOWMAP_DEPTH;
    }

    bool T4HasShadowBuildTechnique(const T4::Material *material)
    {
        if (!material || !material->stateBitsTable)
            return false;
        const uint32_t type = T4ShadowBuildTechniqueType();
        if (static_cast<uint8_t>(material->stateBitsEntry[type]) >= material->stateBitsCount)
            return false;
        const auto *techniqueSet = DB_T4OatResolveTechniqueSet(material->techniqueSet);
        const auto *technique = techniqueSet ? techniqueSet->techniques[type] : nullptr;
        return technique && technique->passCount > 0;
    }

    bool IsStaticModelBoundsVisible(
        const PreviewStaticModelInstance &instance,
        const D3DMATRIX &view,
        float aspect,
        int viewIndex,
        float boundsRadius)
    {
        float center[3];
        for (int axis = 0; axis < 3; ++axis)
            center[axis] = (instance.mins[axis] + instance.maxs[axis]) * 0.5f;
        const float halfExtent[3] = {
            (instance.maxs[0] - instance.mins[0]) * 0.5f,
            (instance.maxs[1] - instance.mins[1]) * 0.5f,
            (instance.maxs[2] - instance.mins[2]) * 0.5f,
        };
        const float radius = std::sqrt(Dot(halfExtent, halfExtent));
        if (!std::isfinite(radius) || radius <= 0.0f)
            return false;

        const float viewX = center[0] * view._11 + center[1] * view._21 + center[2] * view._31 + view._41;
        const float viewY = center[0] * view._12 + center[1] * view._22 + center[2] * view._32 + view._42;
        const float viewZ = center[0] * view._13 + center[1] * view._23 + center[2] * view._33 + view._43;
        const float halfFovY = T4_PREVIEW_FOV_Y * 0.5f;
        const float verticalSlope = std::tan(halfFovY);
        const float horizontalSlope = verticalSlope * std::max(aspect, 0.1f);
        float nearClip = 0.05f;
        float farClip = boundsRadius * 1.1f;
        if (viewIndex >= 2)
        {
            const float halfFovX = std::atan(horizontalSlope);
            const float halfFov = std::min(halfFovX, halfFovY);
            const float fitDistance = boundsRadius / std::sin(halfFov) * 1.08f;
            nearClip = std::max(0.05f, fitDistance - boundsRadius * 1.1f);
            farClip = fitDistance + boundsRadius * 1.1f;
        }
        return viewZ + radius >= nearClip && viewZ - radius <= farClip
            && std::fabs(viewX) <= std::max(viewZ, 0.0f) * horizontalSlope + radius
            && std::fabs(viewY) <= std::max(viewZ, 0.0f) * verticalSlope + radius;
    }

    void ReleaseWaterSnapshotBuffers()
    {
        for (IDirect3DVertexBuffer9 *&buffer : s_waterSnapshotBuffers)
        {
            if (buffer)
            {
                buffer->Release();
                buffer = nullptr;
            }
        }
        s_waterSnapshotAllocationAttempted = false;
    }

    void EnsureWaterSnapshotBuffer(IDirect3DDevice9 *device)
    {
        if (!s_waterNearIndexBuffer || !s_waterFarIndexBuffer || s_waterSnapshotAllocationAttempted)
            return;
        s_waterSnapshotAllocationAttempted = true;
        constexpr UINT snapshotSlots = 800;
        constexpr UINT vertexStride = 16;
        constexpr UINT bufferBytes = snapshotSlots * T4WaterMeshSide * T4WaterMeshSide * vertexStride;
        for (unsigned snapshot = 0; snapshot < 2; ++snapshot)
        {
            const HRESULT result = device->CreateVertexBuffer(bufferBytes,
                D3DUSAGE_DYNAMIC | D3DUSAGE_WRITEONLY, 0, D3DPOOL_DEFAULT,
                &s_waterSnapshotBuffers[snapshot], nullptr);
            if (FAILED(result))
            {
                Com_PrintWarning(CON_CHANNEL_GFX,
                    "T4 water snapshot %u buffer allocation failed (0x%08lx).\n", snapshot, result);
                ReleaseWaterSnapshotBuffers();
                s_waterSnapshotAllocationAttempted = true;
                return;
            }
        }
        Com_Printf(CON_CHANNEL_GFX, "T4 water snapshot buffers allocated (%u bytes each).\n", bufferBytes);
    }

    void ReleasePreviewBuffers()
    {
        ReleaseWaterSnapshotBuffers();
        if (s_waterNearDeclaration)
        {
            s_waterNearDeclaration->Release();
            s_waterNearDeclaration = nullptr;
        }
        if (s_waterFarDeclaration)
        {
            s_waterFarDeclaration->Release();
            s_waterFarDeclaration = nullptr;
        }
        if (s_waterNearVertexShader)
        {
            s_waterNearVertexShader->Release();
            s_waterNearVertexShader = nullptr;
        }
        if (s_waterNearPixelShader)
        {
            s_waterNearPixelShader->Release();
            s_waterNearPixelShader = nullptr;
        }
        if (s_waterFarVertexShader)
        {
            s_waterFarVertexShader->Release();
            s_waterFarVertexShader = nullptr;
        }
        if (s_waterFarPixelShader)
        {
            s_waterFarPixelShader->Release();
            s_waterFarPixelShader = nullptr;
        }
        if (s_waterNearIndexBuffer)
        {
            s_waterNearIndexBuffer->Release();
            s_waterNearIndexBuffer = nullptr;
        }
        if (s_waterFarIndexBuffer)
        {
            s_waterFarIndexBuffer->Release();
            s_waterFarIndexBuffer = nullptr;
        }
        s_uploadedDevice = nullptr;
        if (s_staticModelLighting) {s_staticModelLighting->Release();s_staticModelLighting=nullptr;s_staticModelLightingWidth=s_staticModelLightingHeight=0;}
        if (s_originalModelVertexBuffer) {s_originalModelVertexBuffer->Release();s_originalModelVertexBuffer=nullptr;}
        if (s_emptyScorchVertexBuffer) { s_emptyScorchVertexBuffer->Release(); s_emptyScorchVertexBuffer = nullptr; }
        if (s_layerVertexBuffer) { s_layerVertexBuffer->Release(); s_layerVertexBuffer = nullptr; }
        if (s_originalVertexBuffer)
        {
            s_originalVertexBuffer->Release();
            s_originalVertexBuffer = nullptr;
        }
        if (s_indexBuffer)
        {
            s_indexBuffer->Release();
            s_indexBuffer = nullptr;
        }
        if (s_vertexBuffer)
        {
            s_vertexBuffer->Release();
            s_vertexBuffer = nullptr;
        }
    }

    void ReleasePreviewTextures(PreviewWorld *world)
    {
        if (!world)
            return;
        for (PreviewTexture &texture : world->textures)
        {
            if (texture.gpuTexture)
            {
                texture.gpuTexture->Release();
                texture.gpuTexture = nullptr;
                if (texture.water)
                    texture.water->image.texture.map = nullptr;
            }
            if (texture.gpuCube)
            {
                texture.gpuCube->Release();
                texture.gpuCube = nullptr;
            }
        }
        world->textureUploadAttempted = false;
        world->textureUploadFailureCount = 0;
    }

    bool GetMipLayout(D3DFORMAT format, uint32_t width, uint32_t height, size_t &rowBytes, size_t &rowCount)
    {
        if (format == D3DFMT_DXT1 || format == D3DFMT_DXT3 || format == D3DFMT_DXT5)
        {
            const size_t blockBytes = format == D3DFMT_DXT1 ? 8u : 16u;
            rowBytes = std::max<size_t>(1u, (static_cast<size_t>(width) + 3u) / 4u) * blockBytes;
            rowCount = std::max<size_t>(1u, (static_cast<size_t>(height) + 3u) / 4u);
            return true;
        }
        if (format == D3DFMT_A8R8G8B8 || format == D3DFMT_X8R8G8B8)
        {
            rowBytes = static_cast<size_t>(width) * 4u;
            rowCount = height;
            return true;
        }
        if (format == D3DFMT_A8L8)
        {
            rowBytes = static_cast<size_t>(width) * 2u;
            rowCount = height;
            return true;
        }
        if (format == D3DFMT_L8 || format == D3DFMT_A8)
        {
            rowBytes = width;
            rowCount = height;
            return true;
        }
        return false;
    }

    bool IsSupportedTextureFormat(D3DFORMAT format)
    {
        return format == D3DFMT_DXT1 || format == D3DFMT_DXT3 || format == D3DFMT_DXT5
            || format == D3DFMT_A8R8G8B8 || format == D3DFMT_X8R8G8B8
            || format == D3DFMT_A8L8 || format == D3DFMT_L8 || format == D3DFMT_A8;
    }

    uint16_t ReadLittleEndian16(const uint8_t *bytes)
    {
        return static_cast<uint16_t>(bytes[0] | (static_cast<uint16_t>(bytes[1]) << 8));
    }

    uint32_t ReadLittleEndian32(const uint8_t *bytes)
    {
        return static_cast<uint32_t>(bytes[0])
            | (static_cast<uint32_t>(bytes[1]) << 8)
            | (static_cast<uint32_t>(bytes[2]) << 16)
            | (static_cast<uint32_t>(bytes[3]) << 24);
    }

    TextureSourceResult CopyExternalIwi(const T4::GfxImage *image, T4IwdTextureReader &iwdReader,
        size_t &totalTextureBytes, PreviewTexture &texture)
    {
        if (!image || (image->mapType != T4::MAPTYPE_2D
                && !(image->mapType == T4::MAPTYPE_NONE && image->name && image->name[0] == ','))
            || image->width > 16384 || image->height > 16384)
            return TextureSourceResult::Unsupported;

        std::vector<uint8_t> iwiBytes;
        if (!iwdReader.ReadImage(image->name, iwiBytes))
            return TextureSourceResult::MissingData;
        if (iwiBytes.size() < 28 || iwiBytes[0] != 'I' || iwiBytes[1] != 'W' || iwiBytes[2] != 'i' || iwiBytes[3] != 6)
            return TextureSourceResult::Unsupported;

        const uint8_t iwiFormat = iwiBytes[4];
        const uint8_t imageFlags = iwiBytes[5];
        const uint32_t width = ReadLittleEndian16(&iwiBytes[6]);
        const uint32_t height = ReadLittleEndian16(&iwiBytes[8]);
        const uint32_t depth = ReadLittleEndian16(&iwiBytes[10]);
        const uint32_t declaredFileSize = ReadLittleEndian32(&iwiBytes[12]);
        D3DFORMAT format = D3DFMT_UNKNOWN;
        uint32_t inputBytesPerPixel = 0;
        bool wavelet = false;
        switch (iwiFormat)
        {
        case 0x01: format = D3DFMT_A8R8G8B8; inputBytesPerPixel = 4; break;
        case 0x02: format = D3DFMT_X8R8G8B8; inputBytesPerPixel = 3; break;
        case 0x03: format = D3DFMT_A8L8; inputBytesPerPixel = 2; break;
        case 0x04: format = D3DFMT_L8; inputBytesPerPixel = 1; break;
        case 0x05: format = D3DFMT_A8; inputBytesPerPixel = 1; break;
        case 0x06: format = D3DFMT_A8R8G8B8; inputBytesPerPixel = 4; wavelet = true; break;
        case 0x07: format = D3DFMT_X8R8G8B8; inputBytesPerPixel = 3; wavelet = true; break;
        case 0x08: format = D3DFMT_A8L8; inputBytesPerPixel = 2; wavelet = true; break;
        case 0x09: format = D3DFMT_L8; inputBytesPerPixel = 1; wavelet = true; break;
        case 0x0A: format = D3DFMT_A8; inputBytesPerPixel = 1; wavelet = true; break;
        case 0x0B: format = D3DFMT_DXT1; break;
        case 0x0C: format = D3DFMT_DXT3; break;
        case 0x0D: format = D3DFMT_DXT5; break;
        default: return TextureSourceResult::Unsupported;
        }
        if (declaredFileSize != iwiBytes.size() || !width || !height || width > 16384 || height > 16384
            || (image->width && width != image->width) || (image->height && height != image->height)
            || depth != 1 || (image->mapType == T4::MAPTYPE_2D && image->texture.loadDef
                && image->texture.loadDef->format && image->texture.loadDef->format != static_cast<int>(format)))
            return TextureSourceResult::Unsupported;

        uint32_t mipCount = 1;
        if ((imageFlags & 0x2) == 0)
        {
            uint32_t largestDimension = std::max(width, height);
            while (largestDimension > 1 && mipCount < 16)
            {
                largestDimension >>= 1;
                ++mipCount;
            }
        }

        std::vector<size_t> mipSizes;
        std::vector<size_t> inputMipSizes;
        mipSizes.reserve(mipCount);
        inputMipSizes.reserve(mipCount);
        size_t requiredBytes = 0;
        size_t requiredInputBytes = 0;
        uint32_t mipWidth = width;
        uint32_t mipHeight = height;
        for (uint32_t mip = 0; mip < mipCount; ++mip)
        {
            size_t rowBytes = 0;
            size_t rowCount = 0;
            if (!GetMipLayout(format, mipWidth, mipHeight, rowBytes, rowCount)
                || rowBytes > std::numeric_limits<size_t>::max() / rowCount
                || requiredBytes > std::numeric_limits<size_t>::max() - rowBytes * rowCount)
                return TextureSourceResult::Unsupported;
            mipSizes.push_back(rowBytes * rowCount);
            requiredBytes += rowBytes * rowCount;
            size_t inputMipBytes = rowBytes * rowCount;
            if (inputBytesPerPixel)
            {
                if (static_cast<size_t>(mipWidth) > std::numeric_limits<size_t>::max() / mipHeight
                    || static_cast<size_t>(mipWidth) * mipHeight > std::numeric_limits<size_t>::max() / inputBytesPerPixel)
                    return TextureSourceResult::Unsupported;
                inputMipBytes = static_cast<size_t>(mipWidth) * mipHeight * inputBytesPerPixel;
            }
            inputMipSizes.push_back(inputMipBytes);
            if (requiredInputBytes > std::numeric_limits<size_t>::max() - inputMipBytes)
                return TextureSourceResult::Unsupported;
            requiredInputBytes += inputMipBytes;
            mipWidth = std::max(1u, mipWidth >> 1);
            mipHeight = std::max(1u, mipHeight >> 1);
        }

        const size_t payloadBytes = iwiBytes.size() - 28;
        if ((!wavelet && requiredInputBytes != payloadBytes) || (wavelet && !payloadBytes)
            || requiredBytes > T4_PREVIEW_MAX_ONE_IMAGE_BYTES
            || requiredBytes > T4_PREVIEW_MAX_TOTAL_IMAGE_BYTES - std::min(totalTextureBytes, T4_PREVIEW_MAX_TOTAL_IMAGE_BYTES))
            return TextureSourceResult::Unsupported;

        texture.name = image->name ? image->name : "<unnamed T4 image>";
        texture.width = width;
        texture.height = height;
        texture.mipCount = mipCount;
        texture.sourceFormat = static_cast<int>(format);
        texture.sourceMapType = T4::MAPTYPE_2D;
        texture.sourceResourceSize = static_cast<uint32_t>(requiredBytes);
        texture.format = format;
        texture.sourceResult = TextureSourceResult::Ready;
        texture.sourceImage = image;
        texture.sourceByteCount = static_cast<uint32_t>(requiredBytes);
        texture.sourceExternalIwi = true;
        texture.sourceData.resize(requiredBytes);

        if (wavelet)
        {
            const uint32_t channels = inputBytesPerPixel;
            const uint32_t bytesPerPixel = channels == 3 ? 4u : channels;
            if (static_cast<size_t>(width) > std::numeric_limits<size_t>::max() / height
                || static_cast<size_t>(width) * height > std::numeric_limits<size_t>::max() / bytesPerPixel)
                return TextureSourceResult::Unsupported;
            const size_t scratchBytes = static_cast<size_t>(width) * height * bytesPerPixel;
            std::vector<uint8_t> decoded(scratchBytes);
            std::vector<uint8_t> waveletData(iwiBytes.begin() + 28, iwiBytes.end());
            waveletData.resize(waveletData.size() + 4, 0);

            WaveletDecode decode{};
            decode.width = static_cast<int>(width);
            decode.height = static_cast<int>(height);
            decode.mipLevel = static_cast<int>(mipCount) - 1;
            decode.channels = static_cast<int>(channels);
            decode.bpp = static_cast<int>(bytesPerPixel);
            decode.data = waveletData.data();
            uint8_t *previousLevel = nullptr;
            while (decode.mipLevel >= 0)
            {
                const uint32_t currentWidth = std::max(1u, width >> decode.mipLevel);
                const uint32_t currentHeight = std::max(1u, height >> decode.mipLevel);
                const size_t currentBytes = static_cast<size_t>(currentWidth) * currentHeight * bytesPerPixel;
                uint8_t *currentLevel = decoded.data() + scratchBytes - currentBytes;
                Wavelet_DecompressLevel(previousLevel, currentLevel, &decode);

                size_t destinationOffset = 0;
                for (int mip = 0; mip < decode.mipLevel; ++mip)
                    destinationOffset += mipSizes[static_cast<size_t>(mip)];
                std::memcpy(texture.sourceData.data() + destinationOffset, currentLevel, currentBytes);
                previousLevel = currentLevel;
                --decode.mipLevel;
            }
        }
        else
        {
            size_t sourceOffset = 28 + requiredInputBytes;
            size_t destinationOffset = 0;
            for (uint32_t mip = 0; mip < mipCount; ++mip)
            {
                const size_t inputMipBytes = inputMipSizes[mip];
                const size_t outputMipBytes = mipSizes[mip];
                sourceOffset -= inputMipBytes;
                uint8_t *destination = texture.sourceData.data() + destinationOffset;
                if (inputBytesPerPixel == 3)
                {
                    const uint32_t mipPixelCount = std::max(1u, width >> mip) * std::max(1u, height >> mip);
                    Image_ExpandBgr(iwiBytes.data() + sourceOffset, mipPixelCount, destination);
                }
                else
                {
                    if (inputMipBytes != outputMipBytes)
                        return TextureSourceResult::Unsupported;
                    std::memcpy(destination, iwiBytes.data() + sourceOffset, inputMipBytes);
                }
                destinationOffset += outputMipBytes;
            }
        }
        totalTextureBytes += requiredBytes;
        return TextureSourceResult::Ready;
    }

    TextureSourceResult CopyExternalIw4Iwi(const IW4OatRenderTexture &textureImage, T4IwdTextureReader &iwdReader,
        size_t &totalTextureBytes, PreviewTexture &texture)
    {
        std::vector<uint8_t> iwiBytes;
        if (textureImage.name.empty() || !iwdReader.ReadImage(textureImage.name.c_str(), iwiBytes) || iwiBytes.empty())
            return TextureSourceResult::MissingData;
        std::string bytes(reinterpret_cast<const char *>(iwiBytes.data()), iwiBytes.size());
        std::istringstream stream(bytes, std::ios::binary);
        auto loaded = image::LoadIwi(stream);
        if (!loaded || loaded->m_version != image::IwiVersion::IWI_8 || !loaded->m_texture
            || (loaded->m_texture->GetTextureType() != image::TextureType::T_2D
                && loaded->m_texture->GetTextureType() != image::TextureType::T_CUBE))
            return TextureSourceResult::Unsupported;

        image::Texture &source = *loaded->m_texture;
        const int faces = source.GetTextureType() == image::TextureType::T_CUBE ? 6 : 1;
        const uint32_t width = source.GetWidth();
        const uint32_t height = source.GetHeight();
        const uint32_t mipCount = source.HasMipMaps()
            ? static_cast<uint32_t>(source.GetMipMapCount()) : 1u;
        const D3DFORMAT format = static_cast<D3DFORMAT>(source.GetFormat()->GetD3DFormat());
        if (!width || !height || width > 16384 || height > 16384 || !mipCount || mipCount > 16
            || (textureImage.width && textureImage.width != width) || (textureImage.height && textureImage.height != height)
            || (textureImage.format && textureImage.format != static_cast<int>(format)) || !IsSupportedTextureFormat(format))
            return TextureSourceResult::Unsupported;

        size_t requiredBytes = 0;
        for (uint32_t mip = 0; mip < mipCount; ++mip)
        {
            const size_t mipBytes = source.GetSizeOfMipLevel(static_cast<int>(mip));
            if (!mipBytes || mipBytes > T4_PREVIEW_MAX_TOTAL_IMAGE_BYTES
                || requiredBytes > T4_PREVIEW_MAX_TOTAL_IMAGE_BYTES - mipBytes)
                return TextureSourceResult::Unsupported;
            requiredBytes += mipBytes;
        }
        if (requiredBytes > T4_PREVIEW_MAX_ONE_IMAGE_BYTES
            || requiredBytes > T4_PREVIEW_MAX_TOTAL_IMAGE_BYTES - std::min(totalTextureBytes, T4_PREVIEW_MAX_TOTAL_IMAGE_BYTES))
            return TextureSourceResult::Unsupported;

        if (requiredBytes > T4_PREVIEW_MAX_ONE_IMAGE_BYTES / faces) return TextureSourceResult::Unsupported;
        requiredBytes *= faces;
        if (requiredBytes > T4_PREVIEW_MAX_TOTAL_IMAGE_BYTES - std::min(totalTextureBytes, T4_PREVIEW_MAX_TOTAL_IMAGE_BYTES))
            return TextureSourceResult::Unsupported;
        texture.name = textureImage.name;
        texture.width = width;
        texture.height = height;
        texture.mipCount = mipCount;
        texture.sourceFormat = static_cast<int>(format);
        texture.sourceMapType = faces == 6 ? T4::MAPTYPE_CUBE : textureImage.mapType;
        texture.sourceResourceSize = static_cast<uint32_t>(requiredBytes);
        texture.format = format;
        texture.sourceResult = TextureSourceResult::Ready;
        texture.sourceImage = nullptr;
        texture.sourceByteCount = static_cast<uint32_t>(requiredBytes);
        texture.sourceExternalIwi = true;
        texture.sourceData.resize(requiredBytes);
        size_t offset = 0;
        for (int face = 0; face < faces; ++face)
        for (uint32_t mip = 0; mip < mipCount; ++mip)
        {
            const size_t mipBytes = source.GetSizeOfMipLevel(static_cast<int>(mip));
            std::memcpy(texture.sourceData.data() + offset, source.GetBufferForMipLevel(static_cast<int>(mip), face), mipBytes);
            offset += mipBytes;
        }
        totalTextureBytes += requiredBytes;
        return TextureSourceResult::Ready;
    }

    TextureSourceResult CopyTextureSource(const T4::GfxImage *image, T4IwdTextureReader &iwdReader,
        size_t &totalTextureBytes, PreviewTexture &texture)
    {
        texture.sourceImage = image;
        if (!image)
            return TextureSourceResult::MissingData;

        texture.width = image->width;
        texture.height = image->height;
        texture.sourceMapType = static_cast<int>(image->mapType);
        texture.name = image->name ? image->name : "<unnamed T4 image>";
        if (!image->width || !image->height)
            return CopyExternalIwi(image, iwdReader, totalTextureBytes, texture);

        if (image->mapType == T4::MAPTYPE_CUBE)
        {
            const auto *def = image->texture.loadDef;
            if (!def || !def->resourceSize || image->width != image->height) return TextureSourceResult::MissingData;
            const D3DFORMAT format = static_cast<D3DFORMAT>(def->format);
            if (!IsSupportedTextureFormat(format) || def->resourceSize > T4_PREVIEW_MAX_ONE_IMAGE_BYTES
                || def->resourceSize > T4_PREVIEW_MAX_TOTAL_IMAGE_BYTES - std::min(totalTextureBytes, T4_PREVIEW_MAX_TOTAL_IMAGE_BYTES))
                return TextureSourceResult::Unsupported;
            // Embedded cubemaps can have levelCount zero; the image flags define their complete mip chain.
            uint32_t mipCount = 1;
            if (!(def->flags & 2)) for (uint32_t size = image->width; size > 1; size >>= 1) ++mipCount;
            size_t faceBytes = 0; uint32_t w = image->width, h = image->height;
            for (uint32_t mip = 0; mip < mipCount; ++mip)
            {
                size_t rowBytes = 0, rows = 0;
                if (!GetMipLayout(format, w, h, rowBytes, rows)) return TextureSourceResult::Unsupported;
                faceBytes += rowBytes * rows; w = std::max(1u, w >> 1); h = std::max(1u, h >> 1);
            }
            if (faceBytes * 6 > def->resourceSize) return TextureSourceResult::MissingData;
            texture.mipCount = mipCount; texture.format = format; texture.sourceFormat = def->format;
            texture.sourceResourceSize = texture.sourceByteCount = def->resourceSize;
            texture.sourceResult = TextureSourceResult::Ready; texture.sourceExternalIwi = false;
            texture.sourceData.assign(reinterpret_cast<const uint8_t *>(def->data), reinterpret_cast<const uint8_t *>(def->data) + def->resourceSize);
            totalTextureBytes += texture.sourceData.size();
            return TextureSourceResult::Ready;
        }

        if (!image->texture.loadDef || !image->texture.loadDef->resourceSize || !image->texture.loadDef->levelCount)
            return CopyExternalIwi(image, iwdReader, totalTextureBytes, texture);

        const T4::GfxImageLoadDef &loadDef = *image->texture.loadDef;
        texture.sourceFormat = loadDef.format;
        texture.mipCount = static_cast<uint8_t>(loadDef.levelCount);
        texture.sourceResourceSize = loadDef.resourceSize;
        const D3DFORMAT format = static_cast<D3DFORMAT>(loadDef.format);
        const uint32_t mipCount = static_cast<uint8_t>(loadDef.levelCount);
        if (image->mapType != T4::MAPTYPE_2D || !mipCount || mipCount > 16
            || image->width > 16384 || image->height > 16384
            || !IsSupportedTextureFormat(format)
            || loadDef.resourceSize > T4_PREVIEW_MAX_ONE_IMAGE_BYTES
            || loadDef.resourceSize > T4_PREVIEW_MAX_TOTAL_IMAGE_BYTES - std::min(totalTextureBytes, T4_PREVIEW_MAX_TOTAL_IMAGE_BYTES))
            return TextureSourceResult::Unsupported;

        size_t requiredBytes = 0;
        uint32_t mipWidth = image->width;
        uint32_t mipHeight = image->height;
        for (uint32_t mip = 0; mip < mipCount; ++mip)
        {
            size_t rowBytes = 0;
            size_t rowCount = 0;
            if (!GetMipLayout(format, mipWidth, mipHeight, rowBytes, rowCount)
                || rowBytes > std::numeric_limits<size_t>::max() / rowCount
                || requiredBytes > std::numeric_limits<size_t>::max() - rowBytes * rowCount)
                return TextureSourceResult::Unsupported;
            requiredBytes += rowBytes * rowCount;
            mipWidth = std::max(1u, mipWidth >> 1);
            mipHeight = std::max(1u, mipHeight >> 1);
        }
        if (requiredBytes > loadDef.resourceSize)
            return TextureSourceResult::MissingData;

        texture.mipCount = mipCount;
        texture.format = format;
        texture.sourceResult = TextureSourceResult::Ready;
        texture.sourceExternalIwi = false;
        texture.sourceByteCount = loadDef.resourceSize;
        texture.sourceData.assign(
            reinterpret_cast<const uint8_t *>(loadDef.data),
            reinterpret_cast<const uint8_t *>(loadDef.data) + loadDef.resourceSize);
        texture.gpuTexture = nullptr;
        totalTextureBytes += texture.sourceData.size();
        return TextureSourceResult::Ready;
    }

    bool UploadOneTexture(PreviewTexture &texture, HRESULT &failure)
    {
        if (texture.sourceMapType == T4::MAPTYPE_CUBE)
        {
            std::array<size_t, 16> mipOffsets{};
            if (texture.iw4EmbeddedCube)
            {
                if (texture.mipCount > mipOffsets.size()) { failure = D3DERR_INVALIDCALL; return false; }
                size_t offset = 0;
                uint32_t w = texture.width, h = texture.height;
                for (unsigned mip = 0; mip < texture.mipCount; ++mip)
                {
                    size_t rowBytes = 0, rows = 0;
                    if (!GetMipLayout(texture.format, w, h, rowBytes, rows)) { failure = D3DERR_INVALIDCALL; return false; }
                    mipOffsets[mip] = offset;
                    offset += 6 * rowBytes * rows;
                    w = std::max(1u, w >> 1); h = std::max(1u, h >> 1);
                }
                if (offset > texture.sourceData.size()) { failure = D3DERR_INVALIDCALL; return false; }
            }
            IDirect3DCubeTexture9 *cube = nullptr;
            HRESULT hr = dx.device->CreateCubeTexture(texture.width, texture.mipCount, 0, texture.format, D3DPOOL_MANAGED, &cube, nullptr);
            if (FAILED(hr) || !cube) { failure = hr; return false; }
            size_t offset = 0;
            for (unsigned face = 0; face < 6; ++face)
            {
                uint32_t w = texture.width, h = texture.height;
                for (unsigned mip = 0; mip < texture.mipCount; ++mip)
                {
                    size_t rowBytes = 0, rows = 0; D3DLOCKED_RECT lock{};
                    const bool validLayout = GetMipLayout(texture.format, w, h, rowBytes, rows);
                    // IW4 embedded data stores all six faces of each mip
                    // together. External IWI and T4 buffers are face-major here.
                    if (texture.iw4EmbeddedCube) offset = mipOffsets[mip] + face * rowBytes * rows;
                    hr = cube->LockRect(static_cast<D3DCUBEMAP_FACES>(face), mip, &lock, nullptr, 0);
                    if (FAILED(hr) || !validLayout || lock.Pitch <= 0
                        || static_cast<size_t>(lock.Pitch) < rowBytes || offset > texture.sourceData.size()
                        || rowBytes * rows > texture.sourceData.size() - offset)
                    {
                        if (SUCCEEDED(hr)) cube->UnlockRect(static_cast<D3DCUBEMAP_FACES>(face), mip);
                        cube->Release(); failure = FAILED(hr) ? hr : D3DERR_INVALIDCALL; return false;
                    }
                    for (size_t row = 0; row < rows; ++row)
                        std::memcpy(static_cast<uint8_t *>(lock.pBits) + row * lock.Pitch, texture.sourceData.data() + offset + row * rowBytes, rowBytes);
                    cube->UnlockRect(static_cast<D3DCUBEMAP_FACES>(face), mip);
                    offset += rowBytes * rows; w = std::max(1u, w >> 1); h = std::max(1u, h >> 1);
                }
            }
            texture.gpuCube = cube; failure = S_OK; return true;
        }
        IDirect3DTexture9 *gpuTexture = nullptr;
        HRESULT hr = dx.device->CreateTexture(
            texture.width, texture.height, texture.mipCount, 0, texture.format,
            D3DPOOL_MANAGED, &gpuTexture, nullptr);
        if (FAILED(hr) || !gpuTexture)
        {
            failure = hr;
            return false;
        }

        size_t sourceOffset = 0;
        uint32_t mipWidth = texture.width;
        uint32_t mipHeight = texture.height;
        for (uint32_t mip = 0; mip < texture.mipCount; ++mip)
        {
            size_t rowBytes = 0;
            size_t rowCount = 0;
            D3DLOCKED_RECT locked{};
            hr = gpuTexture->LockRect(mip, &locked, nullptr, 0);
            if (FAILED(hr) || !GetMipLayout(texture.format, mipWidth, mipHeight, rowBytes, rowCount)
                || locked.Pitch <= 0 || static_cast<size_t>(locked.Pitch) < rowBytes
                || sourceOffset > texture.sourceData.size()
                || rowBytes * rowCount > texture.sourceData.size() - sourceOffset)
            {
                if (SUCCEEDED(hr))
                    gpuTexture->UnlockRect(mip);
                gpuTexture->Release();
                failure = FAILED(hr) ? hr : D3DERR_INVALIDCALL;
                return false;
            }

            auto *destination = static_cast<uint8_t *>(locked.pBits);
            const uint8_t *source = texture.sourceData.data() + sourceOffset;
            for (size_t row = 0; row < rowCount; ++row)
                std::memcpy(destination + row * static_cast<size_t>(locked.Pitch), source + row * rowBytes, rowBytes);
            gpuTexture->UnlockRect(mip);
            sourceOffset += rowBytes * rowCount;
            mipWidth = std::max(1u, mipWidth >> 1);
            mipHeight = std::max(1u, mipHeight >> 1);
        }

        texture.gpuTexture = gpuTexture;
        failure = S_OK;
        return true;
    }

    Material s_t4HudMaterial{};
    GfxImage s_t4HudImage{};
    std::vector<MaterialTextureDef> s_t4HudBindings;
    IDirect3DTexture9 *s_t4HudTexture = nullptr;
    std::string s_t4HudImageName;
    struct T4UiMaterial
    {
        Material material{};
        GfxImage image{};
        MaterialTextureDef binding{};
        GfxStateBits stateBits{};
        IDirect3DTexture9 *texture = nullptr;
        std::string name;
        bool pendingUpload = false;
        bool failed = false;
        ~T4UiMaterial() { if (texture) texture->Release(); }
    };
    std::unordered_map<const T4::Material *, std::unique_ptr<T4UiMaterial>> s_t4UiMaterials;
    struct IW4ModelImage
    {
        GfxImage image{};
        std::string name;
        IDirect3DTexture9 *texture = nullptr;
        ~IW4ModelImage() { if (texture) texture->Release(); }
    };
    std::unordered_map<std::string, std::unique_ptr<IW4ModelImage>> s_iw4ModelImages;
    size_t s_iw4ModelImageBytes = 0;
    struct T4UiFont
    {
        Font_s font{};
        std::vector<Glyph> glyphs;
    };
    std::unordered_map<const T4::Font_s *, std::unique_ptr<T4UiFont>> s_t4UiFonts;
    GfxImage s_t4OutdoorImage{};
    IDirect3DTexture9 *s_t4OutdoorTexture = nullptr;

    // Effect sprites must be ordinary sorted native materials: the native FX
    // code mesh stores a material sort index, not a provider draw callback.
    struct T4NativeTechnique
    {
        std::string vertexShaderName, pixelShaderName, techniqueName;
        MaterialTechnique technique{};
        MaterialVertexDeclaration declaration{};
        MaterialVertexShader vertexShader{};
        MaterialPixelShader pixelShader{};
        std::vector<MaterialShaderArgument> arguments;
        std::vector<std::array<float, 4>> literalArguments;

        ~T4NativeTechnique()
        {
            for (auto *decl : declaration.routing.decl) if (decl) decl->Release();
            if (vertexShader.prog.vs) vertexShader.prog.vs->Release();
            if (pixelShader.prog.ps) pixelShader.prog.ps->Release();
        }
    };
    struct T4NativeMaterial
    {
        const T4::Material *source = nullptr;
        bool forDecal = false;
        bool forModel = false;
        std::string name;
        std::string vertexShaderName, pixelShaderName, techniqueName, techniqueSetName;
        Material material{};
        MaterialTechniqueSet techniqueSet{};
        MaterialTechnique technique{};
        MaterialVertexDeclaration declaration{};
        MaterialVertexShader vertexShader{};
        MaterialPixelShader pixelShader{};
        std::array<GfxStateBits, TECHNIQUE_COUNT + 1> states{};
        std::array<uint8_t, TECHNIQUE_COUNT> stateBitsByTechnique{};
        std::array<std::unique_ptr<T4NativeTechnique>, TECHNIQUE_COUNT> additionalTechniques{};
        uint8_t stateBitsCount = 1;
        float defaultDestructibleParms[4]{};
        float defaultCharacterCharredAmount[4]{};
        float framebufferRead[4]{0.0f, 0.0f, 1.0f, 1.0f};
        std::vector<MaterialShaderArgument> arguments;
        std::vector<std::array<float, 4>> literalArguments;
        std::vector<MaterialTextureDef> bindings;
        std::vector<MaterialConstantDef> constants;
        std::vector<GfxImage> images;
        std::vector<IDirect3DTexture9 *> textures;

        ~T4NativeMaterial()
        {
            for (auto *texture : textures) if (texture) texture->Release();
            for (auto *decl : declaration.routing.decl) if (decl) decl->Release();
            if (vertexShader.prog.vs) vertexShader.prog.vs->Release();
            if (pixelShader.prog.ps) pixelShader.prog.ps->Release();
        }
    };
    std::vector<std::unique_ptr<T4NativeMaterial>> s_t4NativeMaterials;
    struct T4NativeLightDef
    {
        const T4::GfxLightDef *source = nullptr;
        std::string name;
        GfxLightDef definition{};
        GfxImage attenuationImage{};
        IDirect3DTexture9 *texture = nullptr;

        ~T4NativeLightDef()
        {
            if (texture) texture->Release();
        }
    };
    std::unordered_map<const T4::GfxLightDef *, std::unique_ptr<T4NativeLightDef>> s_t4NativeLightDefs;
    struct T4NativeEffect
    {
        FxEffectDef def{};
        std::unique_ptr<FxElemDef[]> elements;
        std::vector<std::unique_ptr<FxElemVelStateSample[]>> velocities;
        std::vector<std::unique_ptr<FxElemVisStateSample[]>> visualStates;
        std::vector<std::unique_ptr<FxElemVisuals[]>> visuals;
        std::vector<std::unique_ptr<FxElemMarkVisuals[]>> markVisuals;
        std::vector<float> windInfluences;
    };
    struct T4RunningPlacement
    {
        T4OatEffectPlacement source;
        const FxEffectDef *def = nullptr;
        FxEffect *effect = nullptr;
        int nextTime = 0;
        bool started = false;
    };
    std::vector<std::unique_ptr<T4NativeEffect>> s_t4NativeEffects;
    std::unordered_map<const T4::FxEffectDef *, const FxEffectDef *> s_t4ConvertedEffects;
    std::unordered_set<std::string> s_t4FailedEffectConversions;
    std::vector<const T4::FxEffectDef *> s_t4EffectConversionStack;
    std::unordered_set<const FxElemDef *> s_t4LineEffectElements;
    std::unordered_map<const FxElemDef *, float> s_t4WindInfluences;
    std::vector<T4RunningPlacement> s_t4RunningPlacements;
    bool s_t4EffectsArmed = false;
    unsigned s_t4EffectsInstantiated = 0;
    int s_t4NextEffectsReport = 0;
    bool s_t4SavedCompassRange = false;
    float s_t4PreviousCompassRange = 0.0f;

    void ReleaseT4HudImage()
    {
        if (s_t4HudTexture) s_t4HudTexture->Release();
        s_t4HudTexture = nullptr;
        s_t4HudImage.texture.basemap = nullptr;
        s_t4HudImageName.clear();
        s_t4HudBindings.clear();
        s_t4HudMaterial = {};
    }

    void InitializeT4UiMaterial(const T4::Material *source, T4UiMaterial &cached)
    {
        cached.image = *rgp.whiteImage;
        cached.image.name = cached.name.c_str();
        cached.material = *rgp.whiteMaterial;
        cached.material.info.name = cached.name.c_str();
        uint32_t stateBits0 = 0;
        uint32_t stateBits1 = 0;
        GetT4MaterialStateBits(source, stateBits0, stateBits1, T4::TECHNIQUE_UNLIT, false);
        cached.stateBits.loadBits[0] = stateBits0;
        cached.stateBits.loadBits[1] = stateBits1;
        cached.material.stateBitsCount = 1;
        cached.material.stateBitsTable = &cached.stateBits;
        std::fill_n(cached.material.stateBitsEntry, TECHNIQUE_COUNT, 0);
        cached.binding = rgp.whiteMaterial->textureTable[0];
        cached.binding.u.image = &cached.image;
        cached.material.textureTable = &cached.binding;
        cached.material.textureCount = 1;
    }

    bool UploadT4UiMaterial(const T4::Material *source, T4UiMaterial &cached)
    {
        if (!source || !source->textureTable || !source->textureCount || !dx.device
            || !rgp.whiteMaterial || !rgp.whiteImage || !rgp.whiteMaterial->textureTable
            || !rgp.whiteMaterial->textureCount || r_glob.remoteScreenUpdateNesting != 0)
            return false;
        const auto &binding = source->textureTable[0];
        if (binding.semantic == T4::TS_WATER_MAP)
            return false;
        const T4::GfxImage *sourceImage = DB_T4OatResolveImage(binding.u.image);
        if (!sourceImage && !DB_IsT4CoopSession())
            sourceImage = DB_T4OatFindFrontendImage(source->info.name);
        if (!sourceImage)
        {
            Com_PrintWarning(CON_CHANNEL_GFX,
                "T4 UI material '%s' has no first texture image (semantic=%u, texture name offsets=%d..%d).\n",
                source->info.name ? source->info.name : "<unnamed>", source->textureTable[0].semantic,
                source->textureTable[0].nameStart, source->textureTable[0].nameEnd);
            return false;
        }

        T4IwdTextureReader reader;
        PreviewTexture texture{};
        size_t textureBytes = 0;
        const TextureSourceResult sourceResult = CopyTextureSource(sourceImage, reader, textureBytes, texture);
        if (sourceResult != TextureSourceResult::Ready || texture.sourceMapType != T4::MAPTYPE_2D)
        {
            Com_PrintWarning(CON_CHANNEL_GFX,
                "T4 UI material '%s' image '%s' could not be read (result=%u, map=%d, %ux%u, loadDef=%s).\n",
                source->info.name ? source->info.name : "<unnamed>", sourceImage->name ? sourceImage->name : "<unnamed>",
                static_cast<unsigned>(sourceResult), texture.sourceMapType, texture.width, texture.height,
                sourceImage->texture.loadDef ? "yes" : "no");
            return false;
        }
        R_SyncRenderThread();
        HRESULT failure = S_OK;
        if (!UploadOneTexture(texture, failure))
        {
            Com_PrintWarning(CON_CHANNEL_GFX, "T4 UI material '%s' texture upload failed (0x%08x).\n",
                source->info.name ? source->info.name : "<unnamed>", static_cast<unsigned>(failure));
            return false;
        }
        cached.texture = texture.gpuTexture;
        cached.image.texture.map = cached.texture;
        cached.image.width = static_cast<uint16_t>(texture.width);
        cached.image.height = static_cast<uint16_t>(texture.height);
        cached.binding.u.image = &cached.image;
        Com_Printf(CON_CHANNEL_SYSTEM, "T4 UI material '%s' uploaded at %ux%u.\n",
            source->info.name ? source->info.name : "<unnamed>", texture.width, texture.height);
        return true;
    }

    void UploadPreviewTextures(PreviewWorld &world)
    {
        if (world.textureUploadAttempted || !dx.device)
            return;
        const auto uploadStart = std::chrono::steady_clock::now();
        world.textureUploadAttempted = true;
        uint32_t uploaded = 0;
        uint32_t failed = 0;
        uint64_t uploadedSourceBytes = 0;
        std::unique_ptr<T4IwdTextureReader> externalReader;
        std::unique_ptr<T4IwdTextureReader> iw4Reader;
        size_t restoredExternalBytes = 0;
        for (PreviewTexture &texture : world.textures)
        {
            if (texture.water)
            {
                auto &water = *texture.water;
                const HRESULT hr = dx.device->CreateTexture(texture.width, texture.height, 0, 0,
                    D3DFMT_L8, D3DPOOL_MANAGED, &texture.gpuTexture, nullptr);
                if (FAILED(hr))
                {
                    ++failed;
                    continue;
                }
                texture.mipCount = texture.gpuTexture->GetLevelCount();
                water.image.texture.map = texture.gpuTexture;
                water.simulation.writable.floatTime = -std::numeric_limits<float>::max();
                ++uploaded;
                continue;
            }
            // IW4 archive images have no T4 sourceImage pointer. Reopen the
            // original IWI when a renderer restart releases the managed texture.
            if (world.isIw4 && texture.sourceData.empty() && texture.sourceResult == TextureSourceResult::Ready
                && texture.sourceExternalIwi)
            {
                if (!iw4Reader) iw4Reader = std::make_unique<T4IwdTextureReader>(Dvar_GetString("fs_iw4path"));
                IW4OatRenderTexture source{};
                source.name = texture.name;
                source.width = texture.width;
                source.height = texture.height;
                source.mipCount = texture.mipCount;
                source.format = texture.sourceFormat;
                source.mapType = static_cast<uint8_t>(texture.sourceMapType);
                if (CopyExternalIw4Iwi(source, *iw4Reader, restoredExternalBytes, texture) != TextureSourceResult::Ready)
                {
                    ++failed;
                    Com_PrintWarning(CON_CHANNEL_GFX, "IW4 preview could not reload original image '%s'.\n", texture.name.c_str());
                    continue;
                }
            }
            if (texture.sourceData.empty() && texture.sourceResult == TextureSourceResult::Ready
                && texture.sourceExternalIwi && texture.sourceImage)
            {
                if (!externalReader) externalReader = std::make_unique<T4IwdTextureReader>();
                if (CopyExternalIwi(texture.sourceImage, *externalReader, restoredExternalBytes, texture) != TextureSourceResult::Ready)
                {
                    ++failed;
                    Com_PrintWarning(CON_CHANNEL_GFX, "T4 preview could not reload original image '%s' after device recreation.\n", texture.name.c_str());
                    continue;
                }
            }
            if (texture.sourceData.empty() && texture.sourceResult == TextureSourceResult::Ready
                && texture.sourceImage && texture.sourceImage->texture.loadDef
                && texture.sourceImage->texture.loadDef->resourceSize == texture.sourceByteCount)
            {
                const T4::GfxImageLoadDef &loadDef = *texture.sourceImage->texture.loadDef;
                texture.sourceData.assign(
                    reinterpret_cast<const uint8_t *>(loadDef.data),
                    reinterpret_cast<const uint8_t *>(loadDef.data) + loadDef.resourceSize);
            }
            if (texture.sourceData.empty())
                continue;
            HRESULT hr = S_OK;
            if (UploadOneTexture(texture, hr))
            {
                ++uploaded;
                uploadedSourceBytes += texture.sourceData.size();
            }
            else
            {
                ++failed;
                if (failed <= 4)
                    Com_PrintError(CON_CHANNEL_GFX, "T4 preview image upload failed for '%s' (0x%08x).\n",
                        texture.name.c_str(), static_cast<unsigned>(hr));
            }
            // Embedded IW4 images have no archive entry to reload. Keep their
            // original bytes for a later resource rebuild. Archive-backed
            // images can be recovered from their respective installations.
            if (!world.isIw4 || texture.sourceExternalIwi)
                std::vector<uint8_t>().swap(texture.sourceData);
        }
        Com_Printf(CON_CHANNEL_SYSTEM,
            "T4 preview texture GPU upload: %u/%zu unique original images created, %u failures, %llu source bytes in %.2f ms; managed D3D9 textures cached once per image.\n",
            uploaded, world.textures.size(), failed, static_cast<unsigned long long>(uploadedSourceBytes),
            std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - uploadStart).count());
        world.textureUploadFailureCount = failed;
    }

    // Point-sample the uploaded top mip for the opt-in pixel diagnostic.
    // The actual draw may use filtered samples and lower mip levels.
    bool ProbePreviewTexture(IDirect3DTexture9 *texture, float u, float v, uint32_t &rgba)
    {
        if (!texture || !std::isfinite(u) || !std::isfinite(v)) return false;
        D3DSURFACE_DESC desc{};
        if (FAILED(texture->GetLevelDesc(0, &desc)) || !desc.Width || !desc.Height) return false;
        if (desc.Format != D3DFMT_DXT1 && desc.Format != D3DFMT_DXT3 && desc.Format != D3DFMT_DXT5) return false;
        const unsigned x = std::min(desc.Width - 1, static_cast<unsigned>((u - std::floor(u)) * desc.Width));
        const unsigned y = std::min(desc.Height - 1, static_cast<unsigned>((v - std::floor(v)) * desc.Height));
        D3DLOCKED_RECT locked{};
        if (FAILED(texture->LockRect(0, &locked, nullptr, D3DLOCK_READONLY))) return false;
        const unsigned blockBytes = desc.Format == D3DFMT_DXT1 ? 8u : 16u;
        const auto *block = static_cast<const uint8_t *>(locked.pBits) + (y / 4) * locked.Pitch + (x / 4) * blockBytes;
        const unsigned pixel = (y % 4) * 4 + x % 4;
        const uint8_t *color = block + (blockBytes - 8);
        const unsigned c0 = color[0] | (color[1] << 8), c1 = color[2] | (color[3] << 8);
        auto unpack = [](unsigned c, unsigned *out) { out[0] = ((c >> 11) & 31) * 255 / 31;
            out[1] = ((c >> 5) & 63) * 255 / 63; out[2] = (c & 31) * 255 / 31; };
        unsigned colors[4][3]{};
        unpack(c0, colors[0]); unpack(c1, colors[1]);
        const bool four = desc.Format != D3DFMT_DXT1 || c0 > c1;
        for (unsigned k = 0; k < 3; ++k)
        {
            colors[2][k] = four ? (2 * colors[0][k] + colors[1][k]) / 3 : (colors[0][k] + colors[1][k]) / 2;
            colors[3][k] = four ? (colors[0][k] + 2 * colors[1][k]) / 3 : 0;
        }
        uint32_t indices = 0;
        std::memcpy(&indices, color + 4, sizeof(indices));
        const unsigned ci = (indices >> (2 * pixel)) & 3;
        unsigned alpha = !four && ci == 3 ? 0u : 255u;
        if (desc.Format == D3DFMT_DXT3) alpha = ((block[pixel / 2] >> (4 * (pixel % 2))) & 15) * 17;
        if (desc.Format == D3DFMT_DXT5)
        {
            uint64_t bits = 0;
            for (unsigned k = 0; k < 6; ++k) bits |= uint64_t(block[k + 2]) << (8 * k);
            const unsigned ai = static_cast<unsigned>((bits >> (3 * pixel)) & 7), a0 = block[0], a1 = block[1];
            alpha = ai == 0 ? a0 : ai == 1 ? a1 : a0 > a1 ? ((8 - ai) * a0 + (ai - 1) * a1) / 7
                : ai == 6 ? 0 : ai == 7 ? 255 : ((6 - ai) * a0 + (ai - 1) * a1) / 5;
        }
        rgba = (alpha << 24) | (colors[ci][0] << 16) | (colors[ci][1] << 8) | colors[ci][2];
        texture->UnlockRect(0);
        return true;
    }

    void SetTextureSampler(IDirect3DDevice9 *device, uint8_t samplerState, uint32_t mipCount, DWORD sampler = 0)
    {
        const uint8_t filter = samplerState & T4::SAMPLER_FILTER_MASK;
        const uint8_t mipFilter = (samplerState & T4::SAMPLER_MIPMAP_MASK) >> T4::SAMPLER_MIPMAP_SHIFT;
        const DWORD minMagFilter = filter == T4::SAMPLER_FILTER_NEAREST ? D3DTEXF_POINT : D3DTEXF_LINEAR;
        const DWORD mipSamplerFilter = mipCount <= 1 || mipFilter == T4::SAMPLER_MIPMAP_DISABLED
            ? D3DTEXF_NONE
            : (mipFilter == T4::SAMPLER_MIPMAP_NEAREST ? D3DTEXF_POINT : D3DTEXF_LINEAR);
        device->SetSamplerState(sampler, D3DSAMP_MINFILTER, minMagFilter);
        device->SetSamplerState(sampler, D3DSAMP_MAGFILTER, minMagFilter);
        device->SetSamplerState(sampler, D3DSAMP_MIPFILTER, mipSamplerFilter);
        device->SetSamplerState(sampler, D3DSAMP_ADDRESSU,
            samplerState & T4::SAMPLER_CLAMP_U ? D3DTADDRESS_CLAMP : D3DTADDRESS_WRAP);
        device->SetSamplerState(sampler, D3DSAMP_ADDRESSV,
            samplerState & T4::SAMPLER_CLAMP_V ? D3DTADDRESS_CLAMP : D3DTADDRESS_WRAP);
    }

    void ReleaseT4BakedLightingShader()
    {
        if (s_t4ShadowReceiverProbePixelShader) { s_t4ShadowReceiverProbePixelShader->Release(); s_t4ShadowReceiverProbePixelShader = nullptr; }
        if (s_t4FloatZVertexShader) { s_t4FloatZVertexShader->Release(); s_t4FloatZVertexShader = nullptr; }
        if (s_t4FloatZPixelShader) { s_t4FloatZPixelShader->Release(); s_t4FloatZPixelShader = nullptr; }
        if (s_t4ShadowReceiverVertexShader) { s_t4ShadowReceiverVertexShader->Release(); s_t4ShadowReceiverVertexShader = nullptr; }
        if (s_t4ShadowReceiverOriginalWorldVertexShader) { s_t4ShadowReceiverOriginalWorldVertexShader->Release(); s_t4ShadowReceiverOriginalWorldVertexShader = nullptr; }
        if (s_t4ShadowReceiverPixelShader) { s_t4ShadowReceiverPixelShader->Release(); s_t4ShadowReceiverPixelShader = nullptr; }
        for (auto &entry : s_t4OriginalGpuPasses)
        {
            if (entry.second.vertexShader) entry.second.vertexShader->Release();
            if (entry.second.pixelShader) entry.second.pixelShader->Release();
            if (entry.second.declaration) entry.second.declaration->Release();
        }
        s_t4OriginalGpuPasses.clear();
        if (s_t4BakedLightingShader)
        {
            s_t4BakedLightingShader->Release();
            s_t4BakedLightingShader = nullptr;
        }
        if (s_iw4BakedLightingShader)
        {
            s_iw4BakedLightingShader->Release();
            s_iw4BakedLightingShader = nullptr;
        }
        if (s_iw4BakedLightingVertexShader)
        {
            s_iw4BakedLightingVertexShader->Release();
            s_iw4BakedLightingVertexShader = nullptr;
        }
        if (s_t4BakedLightingVertexShader)
        {
            s_t4BakedLightingVertexShader->Release();
            s_t4BakedLightingVertexShader = nullptr;
        }
        s_t4BakedLightingShaderDevice = nullptr;
    }

    bool BuildT4StaticModelLighting(const T4::GfxLightGrid &source, const float *samplePos,
        uint8_t modelPrimaryLight, uint32_t groundLighting, uint32_t *pixels, bool allowTraces)
    {
        if (groundLighting) {std::fill(pixels,pixels+64,groundLighting);return true;}
        static_assert(sizeof(T4::GfxLightGrid)==sizeof(GfxLightGrid), "T4 light grid layout differs");
        static_assert(sizeof(T4::GfxLightGridEntry)==sizeof(GfxLightGridEntry), "T4 light grid entry differs");
        static_assert(sizeof(T4::GfxLightGridColors)==sizeof(GfxLightGridColors), "T4 light grid colors differ");
        static_assert(offsetof(T4::GfxLightGrid, rawRowData)==offsetof(GfxLightGrid, rawRowData), "T4 grid row layout differs");
        GfxLightGrid grid{}; std::memcpy(&grid,&source,sizeof(grid));
        if (!grid.entries || !grid.colors || !grid.rowDataStart || !grid.rawRowData || !grid.entryCount || !grid.colorCount
            || !((grid.rowAxis==0 && grid.colAxis==1)||(grid.rowAxis==1 && grid.colAxis==0))) return false;
        uint32_t pos[3]; for(int axis=0;axis<3;++axis)
        {if(!std::isfinite(samplePos[axis]) || samplePos[axis]<-131072 || samplePos[axis]>131071)return false;
         pos[axis]=static_cast<uint32_t>((static_cast<int>(std::floor(samplePos[axis]))+0x20000) >> (axis==2?6:5));}
        const float x=(samplePos[grid.rowAxis]+131072.0f)/32.0f-pos[grid.rowAxis];
        const float y=(samplePos[grid.colAxis]+131072.0f)/32.0f-pos[grid.colAxis];
        const float z=(samplePos[2]+131072.0f)/64.0f-pos[2];
        float weights[8]={(1-x)*(1-y)*(1-z),(1-x)*(1-y)*z,(1-x)*y*(1-z),(1-x)*y*z,
                          x*(1-y)*(1-z),x*(1-y)*z,x*y*(1-z),x*y*z};
        const GfxLightGridEntry *corners[8]{}; uint32_t defaultEntry=1;
        R_GetLightGridSampleEntryQuad(&grid,pos,corners,&defaultEntry);++pos[grid.rowAxis];
        R_GetLightGridSampleEntryQuad(&grid,pos,corners+4,&defaultEntry);--pos[grid.rowAxis];
        uint8_t primary=0; float best=0; bool any=false, honorSuppression=false;
        for(unsigned i=0;i<8;++i)
        {
            const auto *e=corners[i]; if(!e)continue;
            if(weights[i]<0.0001f){corners[i]=nullptr;continue;}
            if(e < grid.entries || e >= grid.entries+grid.entryCount || e->colorsIndex >= grid.colorCount) return false;
            const bool needsTrace=(e->needsTrace & (1u<<i))!=0;
            if(needsTrace && !allowTraces)return false;
            const bool suppressed=needsTrace && !R_IsValidLightGridSample(&grid,e,static_cast<char>(i),pos,samplePos);
            if(suppressed && honorSuppression){corners[i]=nullptr;continue;}
            if(!suppressed && !honorSuppression)
            {honorSuppression=true;best=weights[i];primary=e->primaryLightIndex;for(unsigned j=0;j<i;++j)corners[j]=nullptr;any=true;continue;}
            const uint8_t candidate=e->primaryLightIndex;
            if(!any || (!primary && candidate) || (primary && candidate && (primary==255 || (candidate!=255 && weights[i]>best))))
            {primary=candidate;best=weights[i];} any=true;
        }
        // Match the native model-light extrapolation when the grid has no nearby corners.
        GfxLightGridEntry fallbackEntry{};
        if(!any)
        {
            const bool hasDefaultColor = defaultEntry < grid.colorCount;
            const uint32_t fallback = hasDefaultColor ? defaultEntry : grid.colorCount - 1;
            if(fallback>UINT16_MAX)return false;
            fallbackEntry.colorsIndex = static_cast<uint16_t>(fallback);
            fallbackEntry.primaryLightIndex = hasDefaultColor ? static_cast<uint8_t>(grid.sunPrimaryLightIndex) : 0;
            std::fill(std::begin(corners),std::end(corners),nullptr);corners[0]=&fallbackEntry;
            std::fill(std::begin(weights),std::end(weights),0.0f);weights[0]=1.0f;primary=fallbackEntry.primaryLightIndex;
        }
        const uint8_t sun=static_cast<uint8_t>(grid.sunPrimaryLightIndex);
        if(primary==255) primary=sun; else if(grid.hasLightRegions && primary!=sun) primary=modelPrimaryLight;
        // The baked grid still supplies valid ambient lighting under local
        // primary lights. Only the direct-light term here is sun-specific.
        if (primary != sun) primary = 0;
        uint16_t indices[8]{};float usedWeights[8]{};unsigned count=0;float sum=0,visible=0,occluded=0;
        for(unsigned i=0;i<8;++i) if(corners[i] && weights[i]>=0.0001f)
        {const auto *e=corners[i];indices[count]=e->colorsIndex;usedWeights[count++]=weights[i];sum+=weights[i];
         if(e->primaryLightIndex==primary)visible+=weights[i];else if(primary && (e->primaryLightIndex==0 || e->primaryLightIndex==255))occluded+=weights[i];}
        if(!count || sum<=0)return false;
        float sunWeight=0; if(primary){if(occluded==0) sunWeight=visible!=0?1.0f:0.0f;else sunWeight=visible/(visible+occluded);}
        GfxLightGridColors colors{};
        if(count==1) colors=grid.colors[indices[0]];
        else {uint16_t fixed[8]{};R_GetLightGridColorsFixedPointBlendWeights(usedWeights,count,1.0f/sum,fixed);R_FixedPointBlendLightGridColors(&grid,indices,fixed,count,&colors);}
        static constexpr uint8_t map[64]={
            0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,
            16,17,18,19,20,0,3,21,22,12,15,23,24,25,26,27,
            28,29,30,31,32,40,43,33,34,52,55,35,36,37,38,39,
            40,41,42,43,44,45,46,47,48,49,50,51,52,53,54,55};
        const uint32_t alpha=static_cast<uint32_t>(std::clamp(sunWeight,0.0f,1.0f)*255.0f+0.5f);
        for(unsigned i=0;i<64;++i){const auto *c=colors.rgb[map[i]];pixels[i]=(alpha<<24)|(c[0]<<16)|(c[1]<<8)|c[2];}
        return true;
    }

    bool EnsureT4BakedLightingShader(IDirect3DDevice9 *device)
    {
        if (!device)
            return false;
        if (s_t4BakedLightingShader && s_t4BakedLightingVertexShader && s_t4BakedLightingShaderDevice == device)
            return true;
        ReleaseT4BakedLightingShader();

        static constexpr char vertexSource[] = R"(
            row_major float4x4 worldViewProjection : register(c0);
            struct VertexInput {
                float4 position : POSITION0;
                float4 color : COLOR0;
                float2 diffuseCoord : TEXCOORD0;
                float2 lightmapCoord : TEXCOORD1;
                float3 worldNormal : TEXCOORD2;
            };
            struct VertexOutput {
                float4 position : POSITION0;
                float4 color : COLOR0;
                float2 diffuseCoord : TEXCOORD0;
                float2 lightmapCoord : TEXCOORD1;
                float3 worldNormal : TEXCOORD2;
            };
            VertexOutput main(VertexInput input) {
                VertexOutput output;
                output.position = mul(input.position, worldViewProjection);
                output.color = input.color;
                output.diffuseCoord = input.diffuseCoord;
                output.lightmapCoord = input.lightmapCoord;
                output.worldNormal = input.worldNormal;
                return output;
            }
        )";
        ID3DXBuffer *vertexCode = nullptr, *vertexErrors = nullptr;
        const HRESULT vertexCompileHr = D3DXCompileShader(vertexSource, sizeof(vertexSource) - 1, nullptr, nullptr,
            "main", "vs_3_0", D3DXSHADER_OPTIMIZATION_LEVEL3, &vertexCode, &vertexErrors, nullptr);
        if (FAILED(vertexCompileHr) || !vertexCode)
        {
            Com_PrintError(CON_CHANNEL_GFX, "T4 baked-light vertex shader compilation failed (0x%08x): %s\n",
                static_cast<unsigned>(vertexCompileHr), vertexErrors ? static_cast<const char *>(vertexErrors->GetBufferPointer()) : "no compiler details");
            if (vertexErrors) vertexErrors->Release();
            if (vertexCode) vertexCode->Release();
            return false;
        }
        if (vertexErrors) vertexErrors->Release();
        const HRESULT vertexCreateHr = device->CreateVertexShader(
            static_cast<const DWORD *>(vertexCode->GetBufferPointer()), &s_t4BakedLightingVertexShader);
        vertexCode->Release();
        if (FAILED(vertexCreateHr) || !s_t4BakedLightingVertexShader)
        {
            Com_PrintError(CON_CHANNEL_GFX, "T4 baked-light vertex shader creation failed (0x%08x).\n", static_cast<unsigned>(vertexCreateHr));
            ReleaseT4BakedLightingShader();
            return false;
        }

        static constexpr char shaderSource[] = R"(
            sampler2D diffuseTexture : register(s0);
            sampler2D lightmapPrimary : register(s2);
            sampler2D lightmapSecondary : register(s3);
            float4 sunDirection : register(c0);
            float4 sunDiffuse : register(c1);
            float4 lightingMode : register(c2);

            struct T4PixelInput
            {
                float4 color : COLOR0;
                float2 diffuseCoord : TEXCOORD0;
                float2 lightmapCoord : TEXCOORD1;
                float3 worldNormal : TEXCOORD2;
            };

            float4 main(T4PixelInput input) : COLOR0
            {
                float4 diffuse = tex2D(diffuseTexture, input.diffuseCoord);
                float2 lightmapDirection = input.lightmapCoord * float2(1.0, 0.5);
                float4 hemisphereA = tex2D(lightmapSecondary, lightmapDirection);
                float4 hemisphereB = tex2D(lightmapSecondary, lightmapDirection + float2(0.0, 0.5));
                float2 encodedDirection = float2(hemisphereA.a, hemisphereB.a)
                    * float2(4.08, 4.064516) + float2(-2.08, -2.064516);
                float ambientFactor = saturate(exp2(-dot(encodedDirection, encodedDirection)) * 0.6 + 0.4);
                float3 illumination = hemisphereA.rgb + hemisphereB.rgb * ambientFactor;
                // BuildT4StaticModelLighting packs the selected primary-light
                // visibility weight into the A8R8G8B8 alpha byte. The red
                // channel is baked ambient color and must not scale direct sun.
                float primaryLight = tex2D(lightmapPrimary, input.lightmapCoord).a;
                float directFactor = lightingMode.x * primaryLight
                    * saturate(dot(normalize(input.worldNormal), normalize(sunDirection.xyz)));
                illumination += sunDiffuse.rgb * directFactor;
                return float4(diffuse.rgb * input.color.rgb * illumination, 1.0);
            }
        )";

        ID3DXBuffer *bytecode = nullptr;
        ID3DXBuffer *errors = nullptr;
        const HRESULT compileHr = D3DXCompileShader(shaderSource, sizeof(shaderSource) - 1, nullptr, nullptr,
            "main", "ps_3_0", D3DXSHADER_OPTIMIZATION_LEVEL3, &bytecode, &errors, nullptr);
        if (FAILED(compileHr) || !bytecode)
        {
            Com_PrintError(CON_CHANNEL_GFX, "T4 baked-light pixel shader compilation failed (0x%08x): %s\n",
                static_cast<unsigned>(compileHr), errors ? static_cast<const char *>(errors->GetBufferPointer()) : "no compiler details");
            if (errors) errors->Release();
            if (bytecode) bytecode->Release();
            ReleaseT4BakedLightingShader();
            return false;
        }
        if (errors) errors->Release();
        const HRESULT createHr = device->CreatePixelShader(
            static_cast<const DWORD *>(bytecode->GetBufferPointer()), &s_t4BakedLightingShader);
        bytecode->Release();
        if (FAILED(createHr) || !s_t4BakedLightingShader)
        {
            Com_PrintError(CON_CHANNEL_GFX, "T4 baked-light pixel shader creation failed (0x%08x).\n",
                static_cast<unsigned>(createHr));
            s_t4BakedLightingShader = nullptr;
            ReleaseT4BakedLightingShader();
            return false;
        }
        s_t4BakedLightingShaderDevice = device;
        return true;
    }

    bool EnsureIw4BakedLightingShader(IDirect3DDevice9 *device)
    {
        if (!EnsureT4BakedLightingShader(device)) return false;
        if (s_iw4BakedLightingShader && s_iw4BakedLightingVertexShader) return true;

        static constexpr char vertexSource[] = R"(
            row_major float4x4 viewProjection : register(c0);
            float4 viewOrigin : register(c4);
            struct WorldVertex {
                float4 position : POSITION0;
                float4 color : COLOR0;
                float2 uv : TEXCOORD0;
                float2 lightmapUv : TEXCOORD1;
                float3 normal : TEXCOORD2;
                float4 tangent : TEXCOORD3;
            };
            struct WorldPixel {
                float4 position : POSITION0;
                float4 color : COLOR0;
                float2 uv : TEXCOORD0;
                float2 lightmapUv : TEXCOORD1;
                float3 normal : TEXCOORD2;
                float3 tangent : TEXCOORD3;
                float3 bitangent : TEXCOORD4;
                float3 viewRay : TEXCOORD5;
            };
            WorldPixel main(WorldVertex source) {
                WorldPixel output;
                output.position = mul(source.position, viewProjection);
                output.color = source.color;
                output.uv = source.uv;
                output.lightmapUv = source.lightmapUv;
                output.normal = source.normal;
                output.tangent = source.tangent.xyz;
                output.bitangent = cross(source.normal, source.tangent.xyz) * source.tangent.w;
                output.viewRay = source.position.xyz - viewOrigin.xyz;
                return output;
            }
        )";
        if (!s_iw4BakedLightingVertexShader)
        {
            ID3DXBuffer *code = nullptr, *errors = nullptr;
            const HRESULT compile = D3DXCompileShader(vertexSource, sizeof(vertexSource) - 1, nullptr, nullptr,
                "main", "vs_3_0", D3DXSHADER_OPTIMIZATION_LEVEL3, &code, &errors, nullptr);
            if (FAILED(compile) || !code)
            {
                Com_PrintError(CON_CHANNEL_GFX, "IW4 baked-light vertex shader compile failed (0x%08x): %s\n",
                    static_cast<unsigned>(compile), errors ? static_cast<const char *>(errors->GetBufferPointer()) : "no compiler details");
                if (errors) errors->Release();
                if (code) code->Release();
                return false;
            }
            if (errors) errors->Release();
            const HRESULT create = device->CreateVertexShader(static_cast<const DWORD *>(code->GetBufferPointer()),
                &s_iw4BakedLightingVertexShader);
            code->Release();
            if (FAILED(create) || !s_iw4BakedLightingVertexShader)
            {
                Com_PrintError(CON_CHANNEL_GFX, "IW4 baked-light vertex shader creation failed (0x%08x).\n", static_cast<unsigned>(create));
                return false;
            }
        }

        static constexpr char source[] = R"(
            sampler2D diffuseTexture : register(s0);
            samplerCUBE reflectionProbe : register(s1);
            sampler2D lightmapPrimary : register(s2);
            sampler2D lightmapSecondary : register(s3);
            sampler2D normalTexture : register(s4);
            sampler2D specularTexture : register(s5);
            sampler2D detailTexture : register(s6);
            float4 sunDirection : register(c0);
            float4 sunColor : register(c1);
            float4 materialState : register(c2);
            float4 detailParams : register(c3);
            float4 envMapParms : register(c4);

            float2 decodeDirection(float2 encoded)
            {
                return encoded * float2(4.08, 4.064516) - float2(2.08, 2.064516);
            }

            float4 main(float4 color : COLOR0, float2 uv : TEXCOORD0,
                float2 lightmapUv : TEXCOORD1, float3 normal : TEXCOORD2,
                float3 tangent : TEXCOORD3, float3 bitangent : TEXCOORD4, float3 viewRay : TEXCOORD5) : COLOR0
            {
                float4 albedo = tex2D(diffuseTexture, uv);
                // Shader Model 3 requires gradients to be computed before
                // branching over material textures with transformed UVs.
                float2 uvDx = ddx(uv);
                float2 uvDy = ddy(uv);
                float2 tangentNormal = float2(0.0, 0.0);
                [branch] if (materialState.z > 0.5)
                    tangentNormal = decodeDirection(tex2Dgrad(normalTexture, uv, uvDx, uvDy).ag);
                [branch] if (materialState.w > 0.5 || detailParams.z > 0.5)
                {
                    float2 scale = detailParams.xy;
                    float4 detail = tex2Dgrad(detailTexture, uv * scale, uvDx * scale, uvDy * scale);
                    tangentNormal += decodeDirection(detail.ag) * materialState.w;
                    albedo.rgb += (detail.rgb - 0.5) * detailParams.z;
                }
                albedo *= color;
                tangentNormal *= lerp(1.0, albedo.a, materialState.y);
                float normalScale = rsqrt(1.0 + dot(tangentNormal, tangentNormal));
                float3 litNormal = normalize(normal + tangent * tangentNormal.x + bitangent * tangentNormal.y);
                float2 secondaryUv = lightmapUv * float2(1.0, 0.5);
                float4 ambient = tex2D(lightmapSecondary, secondaryUv);
                float4 directional = tex2D(lightmapSecondary, secondaryUv + float2(0.0, 0.5));
                float2 bakedDirection = decodeDirection(float2(ambient.a, directional.a));
                float lightScale = rsqrt(1.0 + dot(bakedDirection, bakedDirection));
                float lightCosine = saturate((1.0 + dot(bakedDirection, tangentNormal)) * lightScale * normalScale);
                float3 bakedLight = ambient.rgb * normalScale + directional.rgb * lightCosine;
                float sunVisibility = tex2D(lightmapPrimary, lightmapUv).r;
                float sunCosine = saturate(dot(litNormal, sunDirection.xyz));
                float3 illumination = bakedLight * bakedLight + sunVisibility * sunCosine * sunColor.rgb;
                float3 diffuse = albedo.rgb * albedo.rgb * illumination;
                [branch] if (detailParams.w > 0.5)
                {
                    float4 specular = tex2Dgrad(specularTexture, uv, uvDx, uvDy);
                    float3 ray = normalize(viewRay);
                    float3 reflection = reflect(ray, litNormal);
                    float3 environment = texCUBElod(reflectionProbe, float4(reflection, 6.0 - 8.0 * specular.a)).rgb;
                    float fresnel = pow(saturate(1.0 - abs(dot(ray, litNormal))), envMapParms.z);
                    float reflectance = lerp(envMapParms.x, envMapParms.y, fresnel);
                    float shine = exp((dot(reflection, sunDirection.xyz) - 0.99925)
                        * (exp2(9.3775177 * specular.a) + 7.0));
                    diffuse += (pow(environment, envMapParms.w) + sunColor.rgb * sunVisibility * saturate(shine))
                        * specular.rgb * specular.rgb * reflectance;
                }
                diffuse *= lerp(1.0, albedo.a, materialState.y);
                return float4(diffuse, lerp(1.0, albedo.a, materialState.x));
            }
        )";
        ID3DXBuffer *bytecode = nullptr, *errors = nullptr;
        const HRESULT compile = D3DXCompileShader(source, sizeof(source) - 1, nullptr, nullptr,
            "main", "ps_3_0", D3DXSHADER_OPTIMIZATION_LEVEL3, &bytecode, &errors, nullptr);
        if (FAILED(compile) || !bytecode)
        {
            Com_PrintError(CON_CHANNEL_GFX, "IW4 baked-light shader compile failed (0x%08x): %s\n",
                static_cast<unsigned>(compile), errors ? static_cast<const char *>(errors->GetBufferPointer()) : "no compiler details");
            if (bytecode) bytecode->Release();
            if (errors) errors->Release();
            return false;
        }
        if (errors) errors->Release();
        const HRESULT create = device->CreatePixelShader(static_cast<const DWORD *>(bytecode->GetBufferPointer()),
            &s_iw4BakedLightingShader);
        bytecode->Release();
        if (FAILED(create))
            Com_PrintError(CON_CHANNEL_GFX, "IW4 baked-light shader creation failed (0x%08x).\n", static_cast<unsigned>(create));
        return SUCCEEDED(create) && s_iw4BakedLightingShader;
    }

    void BindIw4BakedLighting(IDirect3DDevice9 *device, const PreviewWorld &world, uint32_t stateBits0,
        uint8_t lightIndex, uint32_t materialIndex, uint32_t reflectionTexture, const float *eye,
        IDirect3DTexture9 *primary, IDirect3DTexture9 *secondary)
    {
        static constexpr uint32_t gammaWrite = 0x40000000u; // IW4 GFXS0_GAMMAWRITE
        const bool testsAlpha = !(stateBits0 & T4::GFXS0_ATEST_DISABLE) && (stateBits0 & T4::GFXS0_ATEST_MASK);
        const bool blends = (stateBits0 & T4::GFXS0_BLENDOP_RGB_MASK) != 0;
        const bool premultiply = blends && ((stateBits0 & T4::GFXS0_SRCBLEND_RGB_MASK) >> T4::GFXS0_SRCBLEND_RGB_SHIFT)
            == T4::GFXS_BLEND_ONE;
        float materialState[4] = { testsAlpha || blends ? 1.0f : 0.0f, premultiply ? 1.0f : 0.0f };
        float detailParams[4]{};
        float envMapParms[4]{};
        IDirect3DCubeTexture9 *reflection = nullptr;
        const auto bindMap = [&](DWORD slot, uint32_t index, uint8_t sampler) {
            const auto *texture = index < world.textures.size() ? &world.textures[index] : nullptr;
            const bool ready = texture && texture->gpuTexture;
            device->SetTexture(slot, ready ? texture->gpuTexture : nullptr);
            if (ready)
            {
                SetTextureSampler(device, sampler, texture->mipCount, slot);
                device->SetSamplerState(slot, D3DSAMP_SRGBTEXTURE, FALSE);
            }
            return ready;
        };
        const IW4OatWorldMaterial emptyMaterial{};
        const auto &material = materialIndex < world.iw4WorldMaterials.size() && Dvar_GetBool("iw4preview_materialeffects")
            ? world.iw4WorldMaterials[materialIndex] : emptyMaterial;
        if (reflectionTexture < world.textures.size())
            reflection = world.textures[reflectionTexture].gpuCube;
        materialState[2] = bindMap(4, material.normalTexture, material.normalSampler) ? 1.0f : 0.0f;
        const bool hasDetail = bindMap(6, material.detailTexture, material.detailSampler);
        const bool hasSpecular = bindMap(5, material.specularTexture, material.specularSampler);
        materialState[3] = hasDetail && material.detailIsNormalMap ? 1.0f : 0.0f;
        detailParams[0] = material.detailScale[0];
        detailParams[1] = material.detailScale[1];
        detailParams[2] = hasDetail && !material.detailIsNormalMap ? 1.0f : 0.0f;
        detailParams[3] = hasSpecular && reflection && material.envMapParms[3] > 0.0f ? 1.0f : 0.0f;
        if (detailParams[3])
        {
            std::copy_n(material.envMapParms, 4, envMapParms);
            SetTextureSampler(device, 0xEB, world.textures[reflectionTexture].mipCount, 1);
            device->SetSamplerState(1, D3DSAMP_ADDRESSW, D3DTADDRESS_CLAMP);
            device->SetSamplerState(1, D3DSAMP_SRGBTEXTURE, FALSE);
        }
        const float cameraOrigin[4] = { eye[0], eye[1], eye[2], 0.0f };
        // The zero-color light handles ambient-only surfaces with the same
        // shader and avoids sampling an unbound primary texture.
        float direction[4] = { 0.0f, 0.0f, 1.0f, 0.0f };
        float color[4]{};
        if (primary && lightIndex < world.iw4SunLights.size() && world.iw4SunLights[lightIndex].valid)
        {
            const auto &sun = world.iw4SunLights[lightIndex];
            std::copy_n(sun.direction, 3, direction);
            std::copy_n(sun.color, 3, color);
        }
        device->SetFVF(IW4_PREVIEW_FVF);
        device->SetVertexShader(s_iw4BakedLightingVertexShader);
        device->SetVertexShaderConstantF(4, cameraOrigin, 1);
        device->SetPixelShader(s_iw4BakedLightingShader);
        device->SetPixelShaderConstantF(0, direction, 1);
        device->SetPixelShaderConstantF(1, color, 1);
        device->SetPixelShaderConstantF(2, materialState, 1);
        device->SetPixelShaderConstantF(3, detailParams, 1);
        device->SetPixelShaderConstantF(4, envMapParms, 1);
        device->SetTexture(1, detailParams[3] ? reflection : nullptr);
        device->SetTexture(2, primary ? primary : secondary);
        device->SetTexture(3, secondary);
        device->SetSamplerState(0, D3DSAMP_SRGBTEXTURE, FALSE);
        for (DWORD sampler = 2; sampler <= 3; ++sampler)
        {
            device->SetSamplerState(sampler, D3DSAMP_MINFILTER, D3DTEXF_LINEAR);
            device->SetSamplerState(sampler, D3DSAMP_MAGFILTER, D3DTEXF_LINEAR);
            device->SetSamplerState(sampler, D3DSAMP_MIPFILTER, D3DTEXF_NONE);
            device->SetSamplerState(sampler, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP);
            device->SetSamplerState(sampler, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);
            device->SetSamplerState(sampler, D3DSAMP_SRGBTEXTURE, FALSE);
        }
        device->SetRenderState(D3DRS_SRGBWRITEENABLE, (stateBits0 & gammaWrite) != 0);
    }

    bool EnsureT4ShadowReceiverShaders(IDirect3DDevice9 *device)
    {
        if (!device) return false;
        if (s_t4ShadowReceiverVertexShader && s_t4ShadowReceiverOriginalWorldVertexShader && s_t4ShadowReceiverPixelShader)
            return true;
        if (s_t4ShadowReceiverVertexShader) { s_t4ShadowReceiverVertexShader->Release(); s_t4ShadowReceiverVertexShader = nullptr; }
        if (s_t4ShadowReceiverOriginalWorldVertexShader) { s_t4ShadowReceiverOriginalWorldVertexShader->Release(); s_t4ShadowReceiverOriginalWorldVertexShader = nullptr; }
        if (s_t4ShadowReceiverPixelShader) { s_t4ShadowReceiverPixelShader->Release(); s_t4ShadowReceiverPixelShader = nullptr; }

        static constexpr char vertexSource[] = R"(
            row_major float4x4 cameraWvp : register(c0);
            row_major float4x4 shadowLookupWvp : register(c12);
            struct VertexInput { float4 position : POSITION0; float4 color : COLOR0; float2 texCoord : TEXCOORD0; };
            struct VertexOutput
            {
                float4 position : POSITION0;
                float4 color : COLOR0;
                float2 texCoord : TEXCOORD0;
                float4 shadowLookup : TEXCOORD1;
            };
            VertexOutput main(VertexInput input)
            {
                VertexOutput output;
                output.position = mul(input.position, cameraWvp);
                output.color = input.color;
                output.texCoord = input.texCoord;
                output.shadowLookup = mul(input.position, shadowLookupWvp);
                return output;
            }
        )";
        static constexpr char pixelSource[] = R"(
            sampler2D baseMap : register(s0);
            sampler2D sunShadowMap : register(s15);
            float4 receiverSettings : register(c0); // shadow opacity, comparison bias, alpha-test mode, hardware shadow map
            float4 nearRect : register(c1); // atlas min U, max U, min V, max V
            float4 farRect : register(c2);
            float4 shadowTexel : register(c3); // atlas texel U/V
            float4 shadowmapSwitchPartition : register(c4);
            float4 shadowmapScale : register(c5);

            bool CascadeCovers(float2 uv, float4 tileRect)
            {
                return uv.x >= tileRect.x && uv.x <= tileRect.y
                    && uv.y >= tileRect.z && uv.y <= tileRect.w;
            }

            float SampleCascade(float2 uv, float depth, float4 tileRect)
            {
                if (!CascadeCovers(uv, tileRect) || depth < 0.0f || depth > 1.0f)
                    return 0.0f;
                float occlusion = 0.0f;
                [unroll] for (int y = -1; y <= 1; ++y)
                {
                    [unroll] for (int x = -1; x <= 1; ++x)
                    {
                        const float2 tapUv = uv + float2(x * shadowTexel.x, y * shadowTexel.y);
                        if (CascadeCovers(tapUv, tileRect))
                        {
#ifdef T4_HARDWARE_SHADOW
                                // D3D9 hardware depth textures return the
                                // comparison result, not the stored depth.
                                // Supply the receiver depth as the projected
                                // reference and convert visibility to shadow.
                                const float visibility = tex2Dproj(sunShadowMap,
                                    float4(tapUv, depth - receiverSettings.y, 1.0f)).r;
                                occlusion += 1.0f - visibility;
#else
                                const float storedDepth = tex2D(sunShadowMap, tapUv).r;
                                occlusion += depth - receiverSettings.y > storedDepth ? 1.0f : 0.0f;
#endif
                        }
                        // The viewport rectangle is the region actually written
                        // for this cascade. Outside it is clear depth (lit); a
                        // tap must never borrow depth from another cascade or
                        // from the unwritten part of this tile.
                    }
                }
                return occlusion / 9.0f;
            }

            float4 main(float2 texCoord : TEXCOORD0, float4 shadowLookup : TEXCOORD1) : COLOR0
            {
                // The material alpha test applies to the base texture, not to
                // the much smaller shadow-overlay alpha emitted below.
                if (receiverSettings.z > 0.5f)
                {
                    const float materialAlpha = tex2D(baseMap, texCoord).a;
                    if (receiverSettings.z < 1.5f) clip(materialAlpha - (0.5f / 255.0f));
                    else if (receiverSettings.z < 2.5f) clip((127.5f / 255.0f) - materialAlpha);
                    else clip(materialAlpha - (127.5f / 255.0f));
                }
                const float partitionFraction = shadowLookup.w;
                const float2 nearUv = shadowLookup.xy;
                const float nearDepth = shadowLookup.z;
                const float2 farUv = nearUv * shadowmapSwitchPartition.w + shadowmapSwitchPartition.xy;
                float occlusion = 0.0f;
                const bool depthValid = nearDepth >= 0.0f && nearDepth <= 1.0f;
                const bool nearCovered = depthValid && CascadeCovers(nearUv, nearRect);
                const bool farCovered = depthValid && CascadeCovers(farUv, farRect);
                if (partitionFraction >= 0.0f && partitionFraction <= 0.75f)
                {
                    // Near is authoritative in this range. If its dynamic
                    // write viewport does not cover this receiver point, use
                    // the overlapping far cascade instead of sampling clear
                    // atlas memory as if it were a valid near map.
                    if (nearCovered)
                        occlusion = SampleCascade(nearUv, nearDepth, nearRect);
                    else if (farCovered)
                        occlusion = SampleCascade(farUv, nearDepth, farRect);
                }
                else if (partitionFraction <= 1.0f)
                {
                    const float nearOcclusion = nearCovered ? SampleCascade(nearUv, nearDepth, nearRect) : 0.0f;
                    float farOcclusion = farCovered ? SampleCascade(farUv, nearDepth, farRect) : 0.0f;
                    const float farEdgeDistance = max(abs(farUv.x - 0.5f) * shadowmapScale.x,
                        abs(farUv.y - 0.75f) * shadowmapScale.y);
                    farOcclusion *= saturate(8.0f - farEdgeDistance);
                    const float farWeight = saturate(partitionFraction * 4.0f - 3.0f);
                    if (nearCovered && farCovered)
                        occlusion = lerp(nearOcclusion, farOcclusion, farWeight);
                    else if (nearCovered)
                        occlusion = nearOcclusion;
                    else if (farCovered)
                        occlusion = farOcclusion;
                }
                else if (partitionFraction > 1.0f)
                {
                    if (farCovered)
                        occlusion = SampleCascade(farUv, nearDepth, farRect);
                    else if (nearCovered)
                        occlusion = SampleCascade(nearUv, nearDepth, nearRect);
                }
#ifdef T4_SHADOW_PROBE
                clip(occlusion - 0.1f);
#endif
                float alpha = occlusion * receiverSettings.x;
                return float4(0, 0, 0, alpha);
            }
        )";

        auto compile = [&](const char *source, const char *profile, ID3DXBuffer **code, const D3DXMACRO *macros = nullptr)
        {
            ID3DXBuffer *errors = nullptr;
            const HRESULT hr = D3DXCompileShader(source, static_cast<UINT>(std::strlen(source)), macros, nullptr,
                "main", profile, D3DXSHADER_OPTIMIZATION_LEVEL3, code, &errors, nullptr);
            if (FAILED(hr) || !*code)
            {
                Com_PrintWarning(CON_CHANNEL_GFX, "T4 sun-shadow receiver %s compile failed (0x%08x): %s\n",
                    profile, static_cast<unsigned>(hr), errors ? static_cast<const char *>(errors->GetBufferPointer()) : "no compiler details");
                if (errors) errors->Release();
                return false;
            }
            if (errors) errors->Release();
            return true;
        };
        ID3DXBuffer *code = nullptr;
        if (!compile(vertexSource, "vs_3_0", &code)) return false;
        HRESULT hr = device->CreateVertexShader(static_cast<const DWORD *>(code->GetBufferPointer()), &s_t4ShadowReceiverVertexShader);
        code->Release();
        if (FAILED(hr))
        {
            Com_PrintWarning(CON_CHANNEL_GFX, "T4 sun-shadow receiver vertex-shader creation failed (0x%08x).\n", static_cast<unsigned>(hr));
            return false;
        }
        // The original T4 world shaders transform positions through the
        // camera-relative world and view-projection matrices with explicit
        // dp4 instructions. A mathematically equivalent, precombined matrix
        // does not produce identical raster depths on D3D9. Preserve the
        // original operation sequence so the coplanar receiver passes the
        // depth test consistently as the camera moves.
        static constexpr char originalWorldVertexSource[] = R"(
            vs_3_0
            def c9, 1, 0, 0.01, 0.000001
            dcl_position v0
            dcl_texcoord v1
            dcl_position o0
            dcl_texcoord o1
            dcl_texcoord1 o2
            mad r1, v0.xyzx, c9.xxxy, c9.yyyx
            dp4 r0.w, r1, c7
            dp4 r0.x, r1, c4
            dp4 r0.y, r1, c5
            dp4 r0.z, r1, c6
            dp4 o0.x, r0, c0
            dp4 o0.y, r0, c1
            dp4 o0.z, r0, c2
            dp4 o0.w, r0, c3
            mov o1.xy, v1
            dp4 o2.x, r1, c12
            dp4 o2.y, r1, c13
            dp4 o2.z, r1, c14
            dp4 o2.w, r1, c15
        )";
        ID3DXBuffer *assemblyErrors = nullptr;
        hr = D3DXAssembleShader(originalWorldVertexSource, sizeof(originalWorldVertexSource) - 1,
            nullptr, nullptr, 0, &code, &assemblyErrors);
        if (FAILED(hr) || !code)
        {
            Com_PrintWarning(CON_CHANNEL_GFX, "T4 shadow receiver world vertex assembly failed (0x%08x): %s\n",
                static_cast<unsigned>(hr), assemblyErrors ? static_cast<const char *>(assemblyErrors->GetBufferPointer()) : "no details");
            if (assemblyErrors) assemblyErrors->Release();
            s_t4ShadowReceiverVertexShader->Release(); s_t4ShadowReceiverVertexShader = nullptr;
            return false;
        }
        if (assemblyErrors) assemblyErrors->Release();
        hr = device->CreateVertexShader(static_cast<const DWORD *>(code->GetBufferPointer()), &s_t4ShadowReceiverOriginalWorldVertexShader);
        code->Release(); code = nullptr;
        if (FAILED(hr))
        {
            s_t4ShadowReceiverVertexShader->Release(); s_t4ShadowReceiverVertexShader = nullptr;
            return false;
        }
        const D3DXMACRO hardwareShadowMacros[] = { { "T4_HARDWARE_SHADOW", "1" }, { nullptr, nullptr } };
        if (!compile(pixelSource, "ps_3_0", &code, gfxMetrics.hasHardwareShadowmap ? hardwareShadowMacros : nullptr))
        {
            s_t4ShadowReceiverVertexShader->Release(); s_t4ShadowReceiverVertexShader = nullptr;
            s_t4ShadowReceiverOriginalWorldVertexShader->Release(); s_t4ShadowReceiverOriginalWorldVertexShader = nullptr;
            return false;
        }
        hr = device->CreatePixelShader(static_cast<const DWORD *>(code->GetBufferPointer()), &s_t4ShadowReceiverPixelShader);
        code->Release();
        if (FAILED(hr))
        {
            Com_PrintWarning(CON_CHANNEL_GFX, "T4 sun-shadow receiver pixel-shader creation failed (0x%08x).\n", static_cast<unsigned>(hr));
            s_t4ShadowReceiverVertexShader->Release(); s_t4ShadowReceiverVertexShader = nullptr;
            s_t4ShadowReceiverOriginalWorldVertexShader->Release(); s_t4ShadowReceiverOriginalWorldVertexShader = nullptr;
            return false;
        }
        const D3DXMACRO probeHardwareMacros[] = { { "T4_HARDWARE_SHADOW", "1" }, { "T4_SHADOW_PROBE", "1" }, { nullptr, nullptr } };
        const D3DXMACRO probeSoftwareMacros[] = { { "T4_SHADOW_PROBE", "1" }, { nullptr, nullptr } };
        code = nullptr;
        if (compile(pixelSource, "ps_3_0", &code, gfxMetrics.hasHardwareShadowmap ? probeHardwareMacros : probeSoftwareMacros))
        {
            device->CreatePixelShader(static_cast<const DWORD *>(code->GetBufferPointer()), &s_t4ShadowReceiverProbePixelShader);
            code->Release();
        }
        return true;
    }

    struct T4ShadowReceiverPixelConstantCache
    {
        std::array<std::array<float, 4>, 6> values{};
        std::array<bool, 6> valid{};
        bool collectCounts = false;
        uint64_t sets = 0;
        uint64_t skips = 0;
        double drawCallMs = 0.0;

        void InvalidateAll()
        {
            valid.fill(false);
        }

        void Invalidate(unsigned slot)
        {
            if (slot < valid.size())
                valid[slot] = false;
        }

        void Set(IDirect3DDevice9 *device, unsigned slot, const float value[4])
        {
            if (slot >= valid.size())
                return;
            if (valid[slot] && std::memcmp(values[slot].data(), value, sizeof(values[slot])) == 0)
            {
                if (collectCounts) ++skips;
                return;
            }
            device->SetPixelShaderConstantF(slot, value, 1);
            std::memcpy(values[slot].data(), value, sizeof(values[slot]));
            valid[slot] = true;
            if (collectCounts) ++sets;
        }
    };

    bool DrawT4SunShadowReceiver(IDirect3DDevice9 *device, const PreviewWorld &world,
        const ProviderRecord &record, const D3DMATRIX &view, const D3DMATRIX &projection,
        const D3DMATRIX &placement, const GfxViewInfo *viewInfo,
        T4ShadowReceiverPixelConstantCache &pixelConstantCache, bool originalWorldDepth)
    {
        const bool fallbackModelMaterial = record.instanceIndex != UINT32_MAX && !originalWorldDepth;
        const uint32_t receiverStateBits0 = fallbackModelMaterial ? record.fallbackStateBits0 : record.stateBits0;
        const uint32_t receiverStateBits1 = fallbackModelMaterial ? record.fallbackStateBits1 : record.stateBits1;
        if (!device || Dvar_GetInt("t4preview_shadowreceivers") == 0
            || !viewInfo || viewInfo->dynamicShadowType != SHADOW_MAP || !record.sunLit
            || (record.instanceIndex != UINT32_MAX && Dvar_GetInt("t4preview_modelshadowreceivers") == 0)
            || record.instanceIndex == UINT32_MAX - 1 || record.lightingMode == T4BakedLightingMode::SceneRefractive
            || !IsT4OpaqueDepthWritingState(receiverStateBits0, receiverStateBits1)
            || !record.indexCount || !gfxRenderTargets[R_RENDERTARGET_SHADOWMAP_SUN].image
            || !EnsureT4ShadowReceiverShaders(device))
            return false;

        const bool alphaTest = (receiverStateBits0 & T4::GFXS0_ATEST_DISABLE) == 0
            && (receiverStateBits0 & T4::GFXS0_ATEST_MASK) != 0;
        IDirect3DBaseTexture9 *baseTexture = record.textureIndex < world.textures.size()
            ? world.textures[record.textureIndex].gpuTexture : nullptr;
        if (alphaTest && !baseTexture) return false;
        if (!baseTexture && rgp.whiteImage)
            baseTexture = rgp.whiteImage->texture.basemap;

        const GfxRenderTarget &shadowTarget = gfxRenderTargets[R_RENDERTARGET_SHADOWMAP_SUN];
        if (!shadowTarget.width || !shadowTarget.height) return false;
        D3DXMATRIX cameraViewProjection{}, cameraWvp{};
        D3DXMatrixMultiply(&cameraViewProjection, reinterpret_cast<const D3DXMATRIX *>(&view),
            reinterpret_cast<const D3DXMATRIX *>(&projection));
        if (!originalWorldDepth && record.instanceIndex != UINT32_MAX)
        {
            // The fixed-function base model uses world*view followed by
            // projection. Preserve that multiplication order for its
            // coplanar receiver; changing the grouping changes depth bits.
            D3DXMATRIX worldView{};
            D3DXMatrixMultiply(&worldView, reinterpret_cast<const D3DXMATRIX *>(&placement),
                reinterpret_cast<const D3DXMATRIX *>(&view));
            D3DXMatrixMultiply(&cameraWvp, &worldView, reinterpret_cast<const D3DXMATRIX *>(&projection));
        }
        else
            D3DXMatrixMultiply(&cameraWvp, reinterpret_cast<const D3DXMATRIX *>(&placement), &cameraViewProjection);
        if (originalWorldDepth)
        {
            const float *eye = viewInfo->viewParms.origin;
            D3DXMATRIX eyeTranslation{}, eyeViewProjection{}, transposedViewProjection{}, relativeWorld{}, transposedWorld{};
            D3DXMatrixTranslation(&eyeTranslation, eye[0], eye[1], eye[2]);
            D3DXMatrixMultiply(&eyeViewProjection, &eyeTranslation, &cameraViewProjection);
            D3DXMatrixTranspose(&transposedViewProjection, &eyeViewProjection);
            std::memcpy(&relativeWorld, &placement, sizeof(relativeWorld));
            relativeWorld._41 -= eye[0]; relativeWorld._42 -= eye[1]; relativeWorld._43 -= eye[2];
            D3DXMatrixTranspose(&transposedWorld, &relativeWorld);
            device->SetVertexShaderConstantF(0, &transposedViewProjection._11, 4);
            device->SetVertexShaderConstantF(4, &transposedWorld._11, 4);
        }
        else device->SetVertexShaderConstantF(0, &cameraWvp._11, 4);

        D3DXMATRIX shadowWvps[2];
        float rects[2][4]{};
        for (unsigned cascade = 0; cascade < 2; ++cascade)
        {
            const GfxSunShadowPartition &partition = viewInfo->sunShadow.partition[cascade];
            D3DXMATRIX shadowViewProjection{}, atlasBias{}, objectShadowWvp{};
            std::memcpy(&shadowViewProjection, partition.shadowViewParms.viewProjectionMatrix.m, sizeof(shadowViewProjection));
            D3DXMatrixIdentity(&atlasBias);
            // CoD4 keeps a full 1024x1024 D3D viewport for each cascade. The
            // partition viewport is only the scissor rectangle used to limit
            // caster writes; it must not scale the shadow projection again.
            const float viewportWidth = static_cast<float>(shadowTarget.width);
            const float viewportHeight = static_cast<float>(shadowTarget.height / 2u);
            const float mapWidth = static_cast<float>(shadowTarget.width);
            const float mapHeight = static_cast<float>(shadowTarget.height);
            const float tileY = static_cast<float>(cascade) * viewportHeight;
            atlasBias._11 = viewportWidth / (2.0f * mapWidth);
            atlasBias._22 = -viewportHeight / (2.0f * mapHeight);
            atlasBias._41 = (viewportWidth * 0.5f + 0.5f) / mapWidth;
            atlasBias._42 = (tileY + viewportHeight * 0.5f + 0.5f) / mapHeight;
            D3DXMatrixMultiply(&objectShadowWvp, reinterpret_cast<const D3DXMATRIX *>(&placement), &shadowViewProjection);
            D3DXMatrixMultiply(&shadowWvps[cascade], &objectShadowWvp, &atlasBias);
            rects[cascade][0] = (static_cast<float>(partition.viewport.x) + 0.5f) / mapWidth;
            rects[cascade][1] = (static_cast<float>(partition.viewport.x + partition.viewport.width) - 0.5f) / mapWidth;
            rects[cascade][2] = (tileY + static_cast<float>(partition.viewport.y) + 0.5f) / mapHeight;
            rects[cascade][3] = (tileY + static_cast<float>(partition.viewport.y + partition.viewport.height) - 0.5f) / mapHeight;
        }
        D3DXMATRIX shadowLookupMatrix{}, shadowLookupWvp{};
        std::memcpy(&shadowLookupMatrix, viewInfo->sunShadow.lookupMatrix.m, sizeof(shadowLookupMatrix));
        D3DXMatrixMultiply(&shadowLookupWvp, reinterpret_cast<const D3DXMATRIX *>(&placement), &shadowLookupMatrix);
        if (originalWorldDepth)
        {
            D3DXMATRIX transposedLookup{};
            D3DXMatrixTranspose(&transposedLookup, &shadowLookupWvp);
            device->SetVertexShaderConstantF(12, &transposedLookup._11, 4);
        }
        else device->SetVertexShaderConstantF(12, &shadowLookupWvp._11, 4);

        // Focused projection telemetry: capture one camera-visible provider
        // surface point, then follow that immutable world coordinate through
        // both CoD4 cascades. This is opt-in and emits no diagnostic pixels.
        static uint32_t lastShadowDiagnosticFrame = UINT32_MAX;
        static bool hasTrackedShadowPoint = false;
        static float trackedShadowPoint[3]{};
        const GfxBackEndData *backendData = static_cast<const GfxBackEndData *>(viewInfo->input.data);
        if (backendData && Dvar_GetInt("t4preview_shadowdiagnostics")
            && (lastShadowDiagnosticFrame == UINT32_MAX
                || backendData->frameCount - lastShadowDiagnosticFrame >= 30))
        {
            if (!hasTrackedShadowPoint && record.firstIndex < world.indices.size())
            {
                const uint32_t end = std::min<uint32_t>(record.indexCount, 4096);
                for (uint32_t offset = 0; offset + 2 < end; offset += 3)
                {
                    const uint32_t ia = world.indices[record.firstIndex + offset + 0];
                    const uint32_t ib = world.indices[record.firstIndex + offset + 1];
                    const uint32_t ic = world.indices[record.firstIndex + offset + 2];
                    if (ia >= world.vertices.size() || ib >= world.vertices.size() || ic >= world.vertices.size())
                        continue;
                    D3DXVECTOR4 local(
                        (world.vertices[ia].xyz[0] + world.vertices[ib].xyz[0] + world.vertices[ic].xyz[0]) / 3.0f,
                        (world.vertices[ia].xyz[1] + world.vertices[ib].xyz[1] + world.vertices[ic].xyz[1]) / 3.0f,
                        (world.vertices[ia].xyz[2] + world.vertices[ib].xyz[2] + world.vertices[ic].xyz[2]) / 3.0f,
                        1.0f), worldPosition{}, cameraClip{};
                    D3DXVec4Transform(&worldPosition, &local, reinterpret_cast<const D3DXMATRIX *>(&placement));
                    D3DXVec4Transform(&cameraClip, &worldPosition,
                        reinterpret_cast<const D3DXMATRIX *>(&cameraViewProjection));
                    if (cameraClip.w < 128.0f || cameraClip.w > 700.0f || std::fabs(cameraClip.x) > cameraClip.w
                        || std::fabs(cameraClip.y) > cameraClip.w || cameraClip.z < 0.0f
                        || cameraClip.z > cameraClip.w)
                        continue;
                    trackedShadowPoint[0] = worldPosition.x;
                    trackedShadowPoint[1] = worldPosition.y;
                    trackedShadowPoint[2] = worldPosition.z;
                    hasTrackedShadowPoint = true;
                    break;
                }
            }
            if (hasTrackedShadowPoint)
            {
                const D3DXVECTOR4 tracked(trackedShadowPoint[0], trackedShadowPoint[1], trackedShadowPoint[2], 1.0f);
                D3DXVECTOR4 trackedCameraClip{};
                D3DXVec4Transform(&trackedCameraClip, &tracked,
                    reinterpret_cast<const D3DXMATRIX *>(&cameraViewProjection));
                D3DXVECTOR4 trackedShadowLookup{};
                D3DXVec4Transform(&trackedShadowLookup, &tracked, &shadowLookupWvp);
                float projected[2][4]{};
                for (unsigned cascade = 0; cascade < 2; ++cascade)
                {
                    D3DXVECTOR4 clip{};
                    D3DXVec4Transform(&clip, &tracked,
                        reinterpret_cast<const D3DXMATRIX *>(&shadowWvps[cascade]));
                    const float inverseW = std::fabs(clip.w) > 1.0e-6f ? 1.0f / clip.w : 0.0f;
                    projected[cascade][0] = clip.x * inverseW;
                    projected[cascade][1] = clip.y * inverseW;
                    projected[cascade][2] = clip.z * inverseW;
                    projected[cascade][3] = clip.w;
                }
                const float nearRect[4] = { rects[0][0], rects[0][1], rects[0][2], rects[0][3] };
                const float farRect[4] = { rects[1][0], rects[1][1], rects[1][2], rects[1][3] };
                const bool nearInside = projected[0][3] > 1.0e-6f
                    && projected[0][0] >= nearRect[0] && projected[0][0] <= nearRect[1]
                    && projected[0][1] >= nearRect[2] && projected[0][1] <= nearRect[3]
                    && projected[0][2] >= 0.0f && projected[0][2] <= 1.0f;
                const bool farInside = projected[1][3] > 1.0e-6f
                    && projected[1][0] >= farRect[0] && projected[1][0] <= farRect[1]
                    && projected[1][1] >= farRect[2] && projected[1][1] <= farRect[3]
                    && projected[1][2] >= 0.0f && projected[1][2] <= 1.0f;
                Com_Printf(CON_CHANNEL_GFX,
                    "T4 shadow track frame %u: camera depth %.1f, split fraction %.3f, point [%.2f %.2f %.2f], camera [%.2f %.2f %.2f] axis [%.3f %.3f %.3f], "
                    "near %u uvz [%.5f %.5f %.5f] w %.3f rect [%.5f %.5f %.5f %.5f], "
                    "far %u uvz [%.5f %.5f %.5f] w %.3f rect [%.5f %.5f %.5f %.5f].\n",
                    backendData->frameCount, trackedCameraClip.w, trackedShadowLookup.w, tracked.x, tracked.y, tracked.z,
                    viewInfo->viewParms.origin[0], viewInfo->viewParms.origin[1], viewInfo->viewParms.origin[2],
                    viewInfo->viewParms.axis[0][0], viewInfo->viewParms.axis[0][1], viewInfo->viewParms.axis[0][2],
                    nearInside ? 1u : 0u, projected[0][0], projected[0][1], projected[0][2], projected[0][3],
                    nearRect[0], nearRect[1], nearRect[2], nearRect[3],
                    farInside ? 1u : 0u, projected[1][0], projected[1][1], projected[1][2], projected[1][3],
                    farRect[0], farRect[1], farRect[2], farRect[3]);
                lastShadowDiagnosticFrame = backendData->frameCount;
            }
        }

        const float alphaTestMode = alphaTest ? static_cast<float>((receiverStateBits0 & T4::GFXS0_ATEST_MASK) >> 12) : 0.0f;
        const float settings[4] = { 0.32f, 0.0f, alphaTestMode, gfxMetrics.hasHardwareShadowmap ? 1.0f : 0.0f };
        const float nearRect[4] = { rects[0][0], rects[0][1], rects[0][2], rects[0][3] };
        const float farRect[4] = { rects[1][0], rects[1][1], rects[1][2], rects[1][3] };
        const float texel[4] = { 1.0f / shadowTarget.width, 1.0f / shadowTarget.height, 0.0f, 0.0f };
        const float switchPartition[4] = {
            viewInfo->sunShadow.sunProj.switchPartition[0], viewInfo->sunShadow.sunProj.switchPartition[1],
            viewInfo->sunShadow.sunProj.switchPartition[2], viewInfo->sunShadow.sunProj.switchPartition[3]
        };
        const float shadowScale[4] = {
            viewInfo->sunShadow.sunProj.shadowmapScale[0], viewInfo->sunShadow.sunProj.shadowmapScale[1],
            viewInfo->sunShadow.sunProj.shadowmapScale[2], viewInfo->sunShadow.sunProj.shadowmapScale[3]
        };
        pixelConstantCache.Set(device, 0, settings);
        pixelConstantCache.Set(device, 1, nearRect);
        pixelConstantCache.Set(device, 2, farRect);
        pixelConstantCache.Set(device, 3, texel);
        pixelConstantCache.Set(device, 4, switchPartition);
        pixelConstantCache.Set(device, 5, shadowScale);

        // The receiver is a fixed overlay pass; every blend, depth, and
        // polygon-offset state below overrides the source material state.
        // Keep the source bits above for eligibility and alpha-test mode,
        // without submitting the material state twice per receiver.
        device->SetRenderState(D3DRS_ALPHATESTENABLE, FALSE); // tested against base texture in the pixel shader
        device->SetRenderState(D3DRS_ZENABLE, D3DZB_TRUE);
        device->SetRenderState(D3DRS_ZWRITEENABLE, FALSE);
        device->SetRenderState(D3DRS_ZFUNC, D3DCMP_LESSEQUAL);
        device->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
        device->SetRenderState(D3DRS_SEPARATEALPHABLENDENABLE, FALSE);
        device->SetRenderState(D3DRS_BLENDOP, D3DBLENDOP_ADD);
        device->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
        device->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
        device->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
        device->SetRenderState(D3DRS_FOGENABLE, FALSE);
        device->SetRenderState(D3DRS_COLORWRITEENABLE, 0x0F);
        R_ForceSetPolygonOffset(device, 0);
        device->SetTexture(0, baseTexture);
        if (record.textureIndex < world.textures.size())
            SetTextureSampler(device, record.samplerState, world.textures[record.textureIndex].mipCount);
        device->SetTexture(15, shadowTarget.image->texture.basemap);
        device->SetSamplerState(15, D3DSAMP_MINFILTER, D3DTEXF_POINT);
        device->SetSamplerState(15, D3DSAMP_MAGFILTER, D3DTEXF_POINT);
        device->SetSamplerState(15, D3DSAMP_MIPFILTER, D3DTEXF_NONE);
        device->SetSamplerState(15, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP);
        device->SetSamplerState(15, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);
        device->SetSamplerState(15, D3DSAMP_SRGBTEXTURE, FALSE);
        device->SetVertexShader(originalWorldDepth ? s_t4ShadowReceiverOriginalWorldVertexShader : s_t4ShadowReceiverVertexShader);
        device->SetPixelShader(s_t4ShadowReceiverPixelShader);
        device->SetFVF(T4_PREVIEW_FVF);
        device->SetStreamSource(0, s_vertexBuffer, 0, sizeof(PreviewVertex));
        device->SetIndices(s_indexBuffer);
        const GfxBackEndData *probeData = static_cast<const GfxBackEndData *>(viewInfo->input.data);
        const bool probeTarget = Dvar_GetInt("t4preview_modelreceiverprobe") && probeData
            && s_modelReceiverProbe.firstIndex == record.firstIndex
            && s_modelReceiverProbe.instanceIndex == record.instanceIndex;
        if (probeTarget && s_modelReceiverProbe.normal && s_modelReceiverProbe.offset && s_modelReceiverProbe.shadowed)
        {
            DWORD normal = 0, offset = 0, shadowed = 0;
            if (s_modelReceiverProbe.normal->GetData(&normal,sizeof(normal),0)==S_OK
                && s_modelReceiverProbe.offset->GetData(&offset,sizeof(offset),0)==S_OK
                && s_modelReceiverProbe.shadowed->GetData(&shadowed,sizeof(shadowed),0)==S_OK)
            {
                Com_Printf(CON_CHANNEL_SYSTEM,"T4 model receiver probe frame %u: normal depth-passing samples %lu, offset samples %lu, shadowed samples %lu, original transform %u; eye [%.2f %.2f %.2f] axis [%.3f %.3f %.3f].\n",
                    s_modelReceiverProbe.lastFrame,normal,offset,shadowed,originalWorldDepth ? 1u : 0u,
                    viewInfo->viewParms.origin[0],viewInfo->viewParms.origin[1],viewInfo->viewParms.origin[2],
                    viewInfo->viewParms.axis[0][0],viewInfo->viewParms.axis[0][1],viewInfo->viewParms.axis[0][2]);
                s_modelReceiverProbe.normal->Release();s_modelReceiverProbe.normal=nullptr;
                s_modelReceiverProbe.offset->Release();s_modelReceiverProbe.offset=nullptr;
                s_modelReceiverProbe.shadowed->Release();s_modelReceiverProbe.shadowed=nullptr;
            }
        }
        bool queryStarted = false;
        if (probeTarget && s_t4ShadowReceiverProbePixelShader && !s_modelReceiverProbe.normal && !s_modelReceiverProbe.offset && !s_modelReceiverProbe.shadowed
            && (s_modelReceiverProbe.lastFrame == 0 || probeData->frameCount - s_modelReceiverProbe.lastFrame >= 15))
        {
            if (SUCCEEDED(device->CreateQuery(D3DQUERYTYPE_OCCLUSION,&s_modelReceiverProbe.normal))
                && SUCCEEDED(device->CreateQuery(D3DQUERYTYPE_OCCLUSION,&s_modelReceiverProbe.offset))
                && SUCCEEDED(device->CreateQuery(D3DQUERYTYPE_OCCLUSION,&s_modelReceiverProbe.shadowed)))
            {s_modelReceiverProbe.lastFrame=probeData->frameCount;s_modelReceiverProbe.normal->Issue(D3DISSUE_BEGIN);queryStarted=true;}
            else
            {
                if(s_modelReceiverProbe.normal)s_modelReceiverProbe.normal->Release();
                if(s_modelReceiverProbe.offset)s_modelReceiverProbe.offset->Release();
                if(s_modelReceiverProbe.shadowed)s_modelReceiverProbe.shadowed->Release();
                s_modelReceiverProbe.normal=s_modelReceiverProbe.offset=s_modelReceiverProbe.shadowed=nullptr;
            }
        }
        const auto drawCallStart = pixelConstantCache.collectCounts
            ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
        const HRESULT hr = device->DrawIndexedPrimitive(D3DPT_TRIANGLELIST, 0, 0,
            static_cast<UINT>(world.vertices.size()), record.firstIndex, record.indexCount / 3);
        if (pixelConstantCache.collectCounts)
            pixelConstantCache.drawCallMs += std::chrono::duration<double, std::milli>(
                std::chrono::steady_clock::now() - drawCallStart).count();
        if (queryStarted)
        {
            s_modelReceiverProbe.normal->Issue(D3DISSUE_END);
            device->SetRenderState(D3DRS_COLORWRITEENABLE,0);
            float bias=-0.000001f; DWORD biasBits; std::memcpy(&biasBits,&bias,sizeof(biasBits));
            device->SetRenderState(D3DRS_DEPTHBIAS,biasBits);
            s_modelReceiverProbe.offset->Issue(D3DISSUE_BEGIN);
            device->DrawIndexedPrimitive(D3DPT_TRIANGLELIST,0,0,static_cast<UINT>(world.vertices.size()),record.firstIndex,record.indexCount/3);
            s_modelReceiverProbe.offset->Issue(D3DISSUE_END);
            device->SetRenderState(D3DRS_DEPTHBIAS,0);
            device->SetPixelShader(s_t4ShadowReceiverProbePixelShader);
            s_modelReceiverProbe.shadowed->Issue(D3DISSUE_BEGIN);
            device->DrawIndexedPrimitive(D3DPT_TRIANGLELIST,0,0,static_cast<UINT>(world.vertices.size()),record.firstIndex,record.indexCount/3);
            s_modelReceiverProbe.shadowed->Issue(D3DISSUE_END);
            device->SetPixelShader(s_t4ShadowReceiverPixelShader);
            device->SetRenderState(D3DRS_COLORWRITEENABLE,0x0F);
        }
        if (FAILED(hr))
        {
            Com_PrintWarning(CON_CHANNEL_GFX, "T4 sun-shadow receiver draw failed (0x%08x).\n", static_cast<unsigned>(hr));
            return false;
        }
        return true;
    }

    bool EnsureT4FloatZShaders(IDirect3DDevice9 *device)
    {
        if (s_t4FloatZVertexShader && s_t4FloatZPixelShader) return true;
        static constexpr char vs[] = R"(
            row_major float4x4 wvp : register(c0);
            struct V { float4 p:POSITION0; float2 uv:TEXCOORD0; };
            struct O { float4 p:POSITION0; float2 uv:TEXCOORD0; float depth:TEXCOORD1; };
            O main(V v) { O o; o.p=mul(v.p,wvp); o.uv=v.uv; o.depth=o.p.w; return o; }
        )";
        static constexpr char ps[] = R"(
            sampler2D colorMap:register(s0);
            float4 main(float2 uv:TEXCOORD0, float depth:TEXCOORD1):COLOR0
            { return float4(depth,0,0,tex2D(colorMap,uv).a); }
        )";
        ID3DXBuffer *code=nullptr, *errors=nullptr;
        HRESULT hr=D3DXCompileShader(vs,sizeof(vs)-1,nullptr,nullptr,"main","vs_3_0",0,&code,&errors,nullptr);
        if (errors) errors->Release();
        if (FAILED(hr) || !code) { if(code)code->Release(); return false; }
        hr=device->CreateVertexShader(static_cast<const DWORD *>(code->GetBufferPointer()),&s_t4FloatZVertexShader);
        code->Release(); code=nullptr; errors=nullptr;
        if (FAILED(hr)) return false;
        hr=D3DXCompileShader(ps,sizeof(ps)-1,nullptr,nullptr,"main","ps_3_0",0,&code,&errors,nullptr);
        if (errors) errors->Release();
        if (FAILED(hr) || !code) { if(code)code->Release(); s_t4FloatZVertexShader->Release(); s_t4FloatZVertexShader=nullptr; return false; }
        hr=device->CreatePixelShader(static_cast<const DWORD *>(code->GetBufferPointer()),&s_t4FloatZPixelShader);
        code->Release();
        if (FAILED(hr)) { s_t4FloatZVertexShader->Release(); s_t4FloatZVertexShader=nullptr; return false; }
        return true;
    }

    T4OriginalGpuPass *GetT4OriginalGpuPass(IDirect3DDevice9 *device, const T4::MaterialPass *pass, uint8_t worldFormat)
    {
        if (!pass || !pass->vertexDecl || !pass->vertexShader || !pass->pixelShader
            || !pass->vertexShader->prog.loadDef.program || !pass->pixelShader->prog.loadDef.program)
            return nullptr;
        auto insertion = s_t4OriginalGpuPasses.emplace(std::make_pair(pass, worldFormat), T4OriginalGpuPass{});
        T4OriginalGpuPass &gpu = insertion.first->second;
        if (!insertion.second)
            return gpu.vertexShader && gpu.pixelShader && gpu.declaration ? &gpu : nullptr;
        const uint8_t sourceOffset[] = { 0, 16, 20, 36, 40 };
        const uint8_t sourceType[] = { D3DDECLTYPE_FLOAT4, D3DDECLTYPE_D3DCOLOR, D3DDECLTYPE_FLOAT4, D3DDECLTYPE_UBYTE4, D3DDECLTYPE_UBYTE4 };
        D3DVERTEXELEMENT9 elements[17]{};
        const unsigned count = pass->vertexDecl->streamCount;
        bool valid = count > 0 && count <= 16;
        for (unsigned i = 0; valid && i < count; ++i)
        {
            const auto &route = pass->vertexDecl->routing.data[i];
            // Castle material routing reserves destination 4; texture coordinates start at 5.
            if ((route.source > 8 || route.dest >= 13) && !(route.source == 9 && route.dest == 13)) { valid=false; break; }
            if (route.dest == 4) {valid=false;break;}
            D3DVERTEXELEMENT9 &element = elements[i];
            if (route.source < 5) {
                static const uint8_t modelOffset[]={0,16,20,24,28};
                static const uint8_t modelType[]={D3DDECLTYPE_FLOAT4,D3DDECLTYPE_D3DCOLOR,D3DDECLTYPE_UBYTE4,D3DDECLTYPE_UBYTE4,D3DDECLTYPE_UBYTE4};
                element.Stream=0; element.Offset=worldFormat==128?modelOffset[route.source]:sourceOffset[route.source]; element.Type=worldFormat==128?modelType[route.source]:sourceType[route.source];}
            else if (route.source == 5 && worldFormat >= 1 && worldFormat <= 11) {element.Stream=1; element.Offset=0; element.Type=worldFormat <= 2 ? D3DDECLTYPE_FLOAT2 : D3DDECLTYPE_FLOAT4;}
            else if (route.source == 6 && worldFormat >= 6 && worldFormat <= 11) {element.Stream=1; element.Offset=16; element.Type=worldFormat <= 8 ? D3DDECLTYPE_FLOAT2 : D3DDECLTYPE_FLOAT4;}
            else if (route.source == 7 && (worldFormat == 2 || worldFormat == 4 || worldFormat == 5 || worldFormat == 7 || worldFormat == 8 || worldFormat == 10 || worldFormat == 11)) {element.Stream=1; element.Offset=32; element.Type=D3DDECLTYPE_UBYTE4N;}
            else if (route.source == 8 && (worldFormat == 5 || worldFormat == 8 || worldFormat == 11)) {element.Stream=1; element.Offset=36; element.Type=D3DDECLTYPE_UBYTE4N;}
            else if (route.source == 9 && route.dest == 13) {element.Stream=2; element.Offset=0; element.Type=D3DDECLTYPE_FLOAT2;}
            else {valid=false;break;}
            element.Method = D3DDECLMETHOD_DEFAULT;
            if (route.dest == 13) { element.Usage = D3DDECLUSAGE_BLENDWEIGHT; element.UsageIndex = 0; }
            else if (route.dest == 0) { element.Usage = D3DDECLUSAGE_POSITION; element.UsageIndex = 0; }
            else if (route.dest == 1) { element.Usage = D3DDECLUSAGE_NORMAL; element.UsageIndex = 0; }
            else if (route.dest <= 3) { element.Usage = D3DDECLUSAGE_COLOR; element.UsageIndex = route.dest - 2; }
            else { element.Usage = D3DDECLUSAGE_TEXCOORD; element.UsageIndex = route.dest - 5; }
        }
        if (valid)
        {
            std::sort(elements, elements + count, [](const D3DVERTEXELEMENT9 &a, const D3DVERTEXELEMENT9 &b) { return a.Stream != b.Stream ? a.Stream < b.Stream : a.Offset < b.Offset; });
            const D3DVERTEXELEMENT9 end = D3DDECL_END();
            elements[count] = end;
            valid = SUCCEEDED(device->CreateVertexDeclaration(elements, &gpu.declaration))
                && SUCCEEDED(device->CreateVertexShader(reinterpret_cast<const DWORD *>(pass->vertexShader->prog.loadDef.program), &gpu.vertexShader))
                && SUCCEEDED(device->CreatePixelShader(reinterpret_cast<const DWORD *>(pass->pixelShader->prog.loadDef.program), &gpu.pixelShader));
        }
        if (!valid)
        {
            if (gpu.declaration) { gpu.declaration->Release(); gpu.declaration = nullptr; }
            if (gpu.vertexShader) { gpu.vertexShader->Release(); gpu.vertexShader = nullptr; }
            if (gpu.pixelShader) { gpu.pixelShader->Release(); gpu.pixelShader = nullptr; }
            Com_PrintWarning(CON_CHANNEL_GFX, "T4 original normal/detail shader unavailable; material uses diffuse baseline.\n");
            return nullptr;
        }
        return &gpu;
    }

    bool DrawT4OriginalNormalDetail(IDirect3DDevice9 *device, const PreviewWorld &world, const ProviderRecord &record,
        const D3DMATRIX &view, const D3DMATRIX &projection, const D3DMATRIX &placement, const float *eye,
        const GfxCmdBufSourceState *source, const GfxViewport &viewport, uint32_t frameNumber,
        unsigned drawSurfIndex, unsigned recordIndex, unsigned baseTechType)
    {
        if (record.originalMaterialIndex >= world.originalMaterials.size()) return false;
        const PreviewOriginalMaterial &material = world.originalMaterials[record.originalMaterialIndex];
        if (material.isModel) {if (!s_originalModelVertexBuffer || !s_staticModelLighting || !s_staticModelLightingHeight || record.instanceIndex >= world.staticModelInstances.size() || !world.staticModelInstances[record.instanceIndex].lightingValid) return false;}
        else if (!s_originalVertexBuffer || (!material.sceneRefractive && record.lightmapSecondaryTexture >= world.textures.size())) return false;
        if (material.sceneRefractive && (!R_HaveFloatZ() || !gfxRenderTargets[R_RENDERTARGET_FLOAT_Z].image
            || !gfxRenderTargets[R_RENDERTARGET_RESOLVED_POST_SUN].image)) return false;
        if ((!material.isModel && material.worldFormat && !s_layerVertexBuffer) || (material.hasScorchStream && !s_emptyScorchVertexBuffer)
            || (material.inactiveScorchMask && (!rgp.blackImage || !rgp.blackImage->texture.basemap))) return false;
        IDirect3DTexture9 *secondary = record.lightmapSecondaryTexture < world.textures.size() ? world.textures[record.lightmapSecondaryTexture].gpuTexture : nullptr;
        IDirect3DTexture9 *primary = record.lightmapPrimaryTexture < world.textures.size() ? world.textures[record.lightmapPrimaryTexture].gpuTexture : nullptr;
        const bool needsReflection = (material.customSamplers & (1u << T4::CUSTOM_SAMPLER_REFLECTION_PROBE)) != 0;
        IDirect3DCubeTexture9 *reflection = record.reflectionTexture < world.textures.size() ? world.textures[record.reflectionTexture].gpuCube : nullptr;
        if ((!material.isModel && !material.sceneRefractive && (!secondary || (IsT4SunLighting(record.lightingMode) && !primary))) || (needsReflection && !reflection)) return false;
        for (unsigned slot=0;slot<16;++slot) if (material.textureMask & (1u << slot))
            if (material.textures[slot] >= world.textures.size() || !world.textures[material.textures[slot]].gpuTexture) return false;
        T4OriginalGpuPass *gpu = GetT4OriginalGpuPass(device, material.pass, material.worldFormat);
        if (!gpu) return false;
        device->SetVertexDeclaration(gpu->declaration);
        device->SetStreamSource(0, material.isModel ? s_originalModelVertexBuffer : s_originalVertexBuffer, 0,
            material.isModel ? sizeof(T4::GfxPackedVertex) : sizeof(T4::GfxWorldVertex));
        if (!material.isModel && material.worldFormat) device->SetStreamSource(1, s_layerVertexBuffer, 0, sizeof(PreviewLayerVertex));
        if (material.hasScorchStream) device->SetStreamSource(2, s_emptyScorchVertexBuffer, 0, 2 * sizeof(float));
        device->SetVertexShader(gpu->vertexShader);
        device->SetPixelShader(gpu->pixelShader);
        D3DXMATRIX viewMatrix, projectionMatrix, viewProjection, transposed, worldMatrix, eyeTranslation;
        std::memcpy(&viewMatrix, &view, sizeof(view));
        std::memcpy(&projectionMatrix, &projection, sizeof(projection));
        D3DXMatrixMultiply(&viewProjection, &viewMatrix, &projectionMatrix);
        // The original shader uses worldMatrix output as the eye-to-surface vector.
        D3DXMatrixTranslation(&eyeTranslation, eye[0], eye[1], eye[2]);
        D3DXMatrixMultiply(&viewProjection, &eyeTranslation, &viewProjection);
        D3DXMatrixTranspose(&transposed, &viewProjection);
        std::memcpy(&worldMatrix,&placement,sizeof(placement));
        worldMatrix._41-=eye[0];worldMatrix._42-=eye[1];worldMatrix._43-=eye[2];
        D3DXMatrixTranspose(&worldMatrix, &worldMatrix);
        const float zero[4] = {0,0,0,0};
        const float sunDirection[4] = {world.sunDirection[0], world.sunDirection[1], world.sunDirection[2], 0};
        const float sunColor[4] = {world.sunColor[0], world.sunColor[1], world.sunColor[2], 0};
        const float specularScale = Dvar_GetFloat("r_specularColorScale");
        const float sunSpecular[4] = {sunColor[0] * specularScale, sunColor[1] * specularScale, sunColor[2] * specularScale, 0};
        device->SetVertexShaderConstantF(0, &transposed._11, 4);
        device->SetVertexShaderConstantF(4, &worldMatrix._11, 4);
        for (unsigned c=0;c<32;++c) if (material.vertexConstantMask & (1u<<c)) device->SetVertexShaderConstantF(c,material.vertexConstants[c],1);
        // WaW's original world/model vertex shaders read frame fog at c21.
        // Apply it after authored constants so a material literal cannot
        // replace the live view value.
        device->SetVertexShaderConstantF(21, source->input.consts[CONST_SRC_CODE_FOG], 1);
        if (material.sceneRefractive)
        {
            const float invW=1.0f/gfxRenderTargets[R_RENDERTARGET_SCENE].width, invH=1.0f/gfxRenderTargets[R_RENDERTARGET_SCENE].height;
            const float sx=0.5f*viewport.width*invW, sy=0.5f*viewport.height*invH;
            const float scale[4]={sx,-sy,0,1};
            const float offset[4]={sx+(viewport.x+0.5f)*invW,sy+(viewport.y+0.5f)*invH,0,0};
            device->SetVertexShaderConstantF(17,scale,1);
            device->SetVertexShaderConstantF(18,offset,1);
            device->SetPixelShaderConstantF(5,source->input.consts[CONST_SRC_CODE_GAMETIME],1);
        }
        if (material.hasScorchStream) device->SetVertexShaderConstantF(22, zero, 1);
        if (material.isModel)
        {
            const uint32_t n=record.instanceIndex, columns=s_staticModelLightingWidth/4; const float coords[4]={(4.0f*(n%columns)+2.0f)/s_staticModelLightingWidth,(4.0f*(n/columns)+2.0f)/s_staticModelLightingHeight,0.5f,1.0f};
            device->SetVertexShaderConstantF(8,coords,1); device->SetVertexShaderConstantF(62,zero,1);
        }
        device->SetPixelShaderConstantF(0, zero, 1);
        for (unsigned c=0;c<32;++c) if (material.constantMask & (1u << c)) device->SetPixelShaderConstantF(c, material.constants[c], 1);
        device->SetPixelShaderConstantF(17, sunDirection, 1);
        device->SetPixelShaderConstantF(18, sunColor, 1);
        device->SetPixelShaderConstantF(19, sunSpecular, 1);
        // Retail T4 shader argument 0x2b is the live fog color. This direct
        // D3D path bypasses IW3's material argument binder, so bind the view
        // color at each original shader's declared destination register.
        if (material.pass && material.pass->args)
        {
            const unsigned argCount = material.pass->perPrimArgCount
                + material.pass->perObjArgCount + material.pass->stableArgCount;
            for (unsigned argIndex = 0; argIndex < argCount; ++argIndex)
            {
                const auto &arg = material.pass->args[argIndex];
                if (arg.type == T4::MTL_ARG_CODE_PIXEL_CONST && arg.u.codeConst.index == 0x2b)
                    device->SetPixelShaderConstantF(arg.dest,
                        source->input.consts[CONST_SRC_CODE_FOG_COLOR], 1);
                if (!material.isModel
                    && (arg.type == T4::MTL_ARG_CODE_PIXEL_CONST || arg.type == T4::MTL_ARG_CODE_VERTEX_CONST)
                    && arg.u.codeConst.index == T4::CONST_SRC_CODE_GAMETIME)
                {
                    if (arg.type == T4::MTL_ARG_CODE_PIXEL_CONST)
                        device->SetPixelShaderConstantF(arg.dest, source->input.consts[CONST_SRC_CODE_GAMETIME], 1);
                    else if (arg.type == T4::MTL_ARG_CODE_VERTEX_CONST)
                        device->SetVertexShaderConstantF(arg.dest, source->input.consts[CONST_SRC_CODE_GAMETIME], 1);
                }
            }
        }
        if (material.isModel) {const float lookup[4]={1.5f/s_staticModelLightingWidth,1.5f/s_staticModelLightingHeight,0.375f,0};device->SetPixelShaderConstantF(5,lookup,1);}
        for (unsigned slot=0;slot<16;++slot)
        {
            if (material.textureMask & (1u << slot))
            {
                const auto &texture=world.textures[material.textures[slot]];
                if (texture.water)
                    R_UploadWaterTexture(&texture.water->simulation,
                        r_drawWater->current.enabled ? source->sceneDef.floatTime : rg.waterFloatTime);
                device->SetTexture(slot,texture.gpuTexture); SetTextureSampler(device, material.samplers[slot], texture.mipCount, slot);
                // T4 image semantics distinguish authored color maps from
                // linear data maps. Match the native material path's color
                // decode instead of treating diffuse RGB as linear samples.
                const bool srgbTexture = texture.sourceImage
                    && texture.sourceImage->semantic == T4::TS_COLOR_MAP;
                device->SetSamplerState(slot, D3DSAMP_SRGBTEXTURE, srgbTexture ? TRUE : FALSE);
            }
            else if (material.inactiveScorchMask & (1u << slot))
            {
                device->SetTexture(slot, rgp.blackImage->texture.basemap);
                device->SetSamplerState(slot,D3DSAMP_MINFILTER,D3DTEXF_LINEAR);device->SetSamplerState(slot,D3DSAMP_MAGFILTER,D3DTEXF_LINEAR);
                device->SetSamplerState(slot,D3DSAMP_MIPFILTER,D3DTEXF_NONE);device->SetSamplerState(slot,D3DSAMP_SRGBTEXTURE,FALSE);
            }
            else device->SetTexture(slot,nullptr);
        }
        if (needsReflection)
        {
            device->SetTexture(1,reflection);
            device->SetSamplerState(1,D3DSAMP_MINFILTER,D3DTEXF_LINEAR);device->SetSamplerState(1,D3DSAMP_MAGFILTER,D3DTEXF_LINEAR);device->SetSamplerState(1,D3DSAMP_MIPFILTER,D3DTEXF_LINEAR);
            device->SetSamplerState(1,D3DSAMP_ADDRESSU,D3DTADDRESS_CLAMP);device->SetSamplerState(1,D3DSAMP_ADDRESSV,D3DTADDRESS_CLAMP);device->SetSamplerState(1,D3DSAMP_ADDRESSW,D3DTADDRESS_CLAMP);
            device->SetSamplerState(1,D3DSAMP_SRGBTEXTURE,FALSE);
        }
        if (material.isModel)
        {
            const DWORD slot=material.modelLightingSampler;device->SetTexture(slot,s_staticModelLighting);
            device->SetSamplerState(slot,D3DSAMP_MINFILTER,D3DTEXF_LINEAR);device->SetSamplerState(slot,D3DSAMP_MAGFILTER,D3DTEXF_LINEAR);device->SetSamplerState(slot,D3DSAMP_MIPFILTER,D3DTEXF_NONE);
            device->SetSamplerState(slot,D3DSAMP_ADDRESSU,D3DTADDRESS_CLAMP);device->SetSamplerState(slot,D3DSAMP_ADDRESSV,D3DTADDRESS_CLAMP);device->SetSamplerState(slot,D3DSAMP_ADDRESSW,D3DTADDRESS_CLAMP);device->SetSamplerState(slot,D3DSAMP_SRGBTEXTURE,FALSE);
        }
        else if (!material.sceneRefractive) {if (primary) device->SetTexture(2,primary);device->SetTexture(3,secondary);}
        if (material.sceneRefractive)
        {
            device->SetTexture(material.floatZSampler,gfxRenderTargets[R_RENDERTARGET_FLOAT_Z].image->texture.basemap);
            device->SetTexture(material.sceneSampler,gfxRenderTargets[R_RENDERTARGET_RESOLVED_POST_SUN].image->texture.basemap);
            for (DWORD sampler : {static_cast<DWORD>(material.floatZSampler),static_cast<DWORD>(material.sceneSampler)})
            {
                device->SetSamplerState(sampler,D3DSAMP_MINFILTER,sampler==material.floatZSampler?D3DTEXF_POINT:D3DTEXF_LINEAR);
                device->SetSamplerState(sampler,D3DSAMP_MAGFILTER,sampler==material.floatZSampler?D3DTEXF_POINT:D3DTEXF_LINEAR);
                device->SetSamplerState(sampler,D3DSAMP_MIPFILTER,D3DTEXF_NONE);
                device->SetSamplerState(sampler,D3DSAMP_ADDRESSU,D3DTADDRESS_CLAMP);
                device->SetSamplerState(sampler,D3DSAMP_ADDRESSV,D3DTADDRESS_CLAMP);
                device->SetSamplerState(sampler,D3DSAMP_SRGBTEXTURE,FALSE);
            }
        }
        if (!material.isModel && !material.sceneRefractive) for (DWORD sampler : {2u,3u})
        {
            device->SetSamplerState(sampler,D3DSAMP_MINFILTER,D3DTEXF_LINEAR);device->SetSamplerState(sampler,D3DSAMP_MAGFILTER,D3DTEXF_LINEAR);device->SetSamplerState(sampler,D3DSAMP_MIPFILTER,D3DTEXF_NONE);
            device->SetSamplerState(sampler,D3DSAMP_ADDRESSU,D3DTADDRESS_CLAMP);device->SetSamplerState(sampler,D3DSAMP_ADDRESSV,D3DTADDRESS_CLAMP);device->SetSamplerState(sampler,D3DSAMP_SRGBTEXTURE,FALSE);
        }
        const HRESULT hr = device->DrawIndexedPrimitive(D3DPT_TRIANGLELIST, 0, 0,
            static_cast<UINT>(material.isModel ? world.originalModelVertices.size() : world.originalVertices.size()), record.firstIndex, record.indexCount / 3);
        if (FAILED(hr)) Com_Error(ERR_DROP, "T4 original normal/detail surface draw failed (0x%08x).\n", static_cast<unsigned>(hr));
        if (!material.isModel && frameNumber == s_colorTraceSurfaceFrame && s_colorTraceDrawCount < 96)
        {
            const uint64_t recordEnd = static_cast<uint64_t>(record.firstIndex) + record.indexCount;
            for (unsigned targetIndex = 0; targetIndex < s_colorTraceSurfaceCount; ++targetIndex)
            {
                const uint32_t sourceSurfaceIndex = s_colorTraceSurfaceIndices[targetIndex];
                const auto surface = std::find_if(world.surfaces.begin(), world.surfaces.end(),
                    [sourceSurfaceIndex, &record, recordEnd](const PreviewSurface &candidate)
                    {
                        const uint64_t surfaceEnd = static_cast<uint64_t>(candidate.firstIndex) + candidate.indexCount;
                        return candidate.sourceSurfaceIndex == sourceSurfaceIndex
                            && candidate.firstIndex >= record.firstIndex && surfaceEnd <= recordEnd;
                    });
                if (surface == world.surfaces.end())
                    continue;

                DWORD zEnable = 0, zWrite = 0, zFunction = 0, colorWrite = 0, alphaBlend = 0, cullMode = 0;
                DWORD stencilEnable = 0, scissorEnable = 0, alphaTestEnable = 0, srgbWrite = 0;
                DWORD depthBias = 0, slopeScaleDepthBias = 0;
                RECT scissorRect{};
                D3DVIEWPORT9 activeViewport{};
                device->GetRenderState(D3DRS_ZENABLE, &zEnable);
                device->GetRenderState(D3DRS_ZWRITEENABLE, &zWrite);
                device->GetRenderState(D3DRS_ZFUNC, &zFunction);
                device->GetRenderState(D3DRS_COLORWRITEENABLE, &colorWrite);
                device->GetRenderState(D3DRS_ALPHABLENDENABLE, &alphaBlend);
                device->GetRenderState(D3DRS_CULLMODE, &cullMode);
                device->GetRenderState(D3DRS_STENCILENABLE, &stencilEnable);
                device->GetRenderState(D3DRS_SCISSORTESTENABLE, &scissorEnable);
                device->GetRenderState(D3DRS_ALPHATESTENABLE, &alphaTestEnable);
                device->GetRenderState(D3DRS_SRGBWRITEENABLE, &srgbWrite);
                device->GetRenderState(D3DRS_DEPTHBIAS, &depthBias);
                device->GetRenderState(D3DRS_SLOPESCALEDEPTHBIAS, &slopeScaleDepthBias);
                device->GetScissorRect(&scissorRect);
                device->GetViewport(&activeViewport);
                IDirect3DBaseTexture9 *boundTextures[4]{};
                for (DWORD sampler = 0; sampler < 4; ++sampler)
                    device->GetTexture(sampler, &boundTextures[sampler]);
                const char *vertexShader = material.pass && material.pass->vertexShader && material.pass->vertexShader->name
                    ? material.pass->vertexShader->name : "<unnamed>";
                const char *pixelShader = material.pass && material.pass->pixelShader && material.pass->pixelShader->name
                    ? material.pass->pixelShader->name : "<unnamed>";
                Com_Printf(CON_CHANNEL_GFX,
                    "T4 BSP D3D9 trace frame %u pass original-color/%u listIndex %u record %u sourceSurface %u sourceIndices %u+%u recordIndices %u+%u triangles %u hr 0x%08x state Z %u/%u/%u color 0x%x blend %u cull %u stencil %u scissor %u alphaTest %u sRGBWrite %u depthBias 0x%x slopeBias 0x%x scissorRect %ld,%ld-%ld,%ld viewport %u,%u %ux%u textures %p/%p/%p/%p shaders '%s'/'%s'.\n",
                    frameNumber, baseTechType, drawSurfIndex, recordIndex, sourceSurfaceIndex,
                    surface->firstIndex, surface->indexCount, record.firstIndex, record.indexCount,
                    record.indexCount / 3, static_cast<unsigned>(hr), zEnable, zWrite, zFunction,
                    colorWrite, alphaBlend, cullMode, stencilEnable, scissorEnable, alphaTestEnable, srgbWrite,
                    depthBias, slopeScaleDepthBias, scissorRect.left, scissorRect.top, scissorRect.right,
                    scissorRect.bottom, activeViewport.X, activeViewport.Y, activeViewport.Width, activeViewport.Height,
                    static_cast<void *>(boundTextures[0]), static_cast<void *>(boundTextures[1]),
                    static_cast<void *>(boundTextures[2]), static_cast<void *>(boundTextures[3]), vertexShader, pixelShader);
                for (IDirect3DBaseTexture9 *boundTexture : boundTextures)
                    if (boundTexture) boundTexture->Release();
                ++s_colorTraceDrawCount;
            }
        }
        return true;
    }

    void RefreshT4ModelLightingVolume(const PreviewWorld &world)
    {
        if (world.staticModelInstances.empty()) return;
        D3DCAPS9 caps{}; if(FAILED(dx.device->GetDeviceCaps(&caps)))return;
        uint32_t width=256;
        while(width<caps.MaxVolumeExtent && world.staticModelInstances.size()>static_cast<size_t>(width/4)*(caps.MaxVolumeExtent/4))width*=2;
        const uint32_t columns=width/4;uint32_t height=4;const uint32_t required=static_cast<uint32_t>((world.staticModelInstances.size()+columns-1)/columns)*4;
        while(height<required)height*=2;
        if(width>caps.MaxVolumeExtent || height>caps.MaxVolumeExtent)return;
        if(s_staticModelLighting && (width!=s_staticModelLightingWidth || height!=s_staticModelLightingHeight))
        {s_staticModelLighting->Release();s_staticModelLighting=nullptr;s_staticModelLightingWidth=s_staticModelLightingHeight=0;}
        if(!s_staticModelLighting && FAILED(dx.device->CreateVolumeTexture(width,height,4,1,0,D3DFMT_A8R8G8B8,D3DPOOL_MANAGED,&s_staticModelLighting,nullptr)))return;
        D3DLOCKED_BOX box{};if(FAILED(s_staticModelLighting->LockBox(0,&box,nullptr,0)))return;
        for(unsigned z=0;z<4;++z)for(unsigned y=0;y<height;++y)std::memset(static_cast<uint8_t*>(box.pBits)+z*box.SlicePitch+y*box.RowPitch,0,width*4);
        for(size_t n=0;n<world.staticModelInstances.size();++n)
        {
            const auto &instance=world.staticModelInstances[n];if(!instance.lightingValid)continue;
            const unsigned x0=static_cast<unsigned>(n%columns)*4,y0=static_cast<unsigned>(n/columns)*4;
            for(unsigned z=0;z<4;++z)for(unsigned y=0;y<4;++y)
                std::memcpy(static_cast<uint8_t*>(box.pBits)+z*box.SlicePitch+(y0+y)*box.RowPitch+x0*4,instance.lightingPixels+(z*4+y)*4,16);
        }
        s_staticModelLighting->UnlockBox(0);s_staticModelLightingWidth=width;s_staticModelLightingHeight=height;
    }

    bool UploadPreviewBuffers(const std::shared_ptr<PreviewWorld> &world)
    {
        if (world->vertices.empty() || world->indices.empty() || world->indices.size() % 3 != 0)
            return false;
        const auto uploadStart = std::chrono::steady_clock::now();

        const size_t vertexBytes = world->vertices.size() * sizeof(PreviewVertex);
        const size_t indexBytes = world->indices.size() * sizeof(uint32_t);
        if (vertexBytes > 0x7FFFFFFFu || indexBytes > 0x7FFFFFFFu)
            return false;

        HRESULT hr = dx.device->CreateVertexBuffer(
            static_cast<UINT>(vertexBytes), D3DUSAGE_WRITEONLY, world->isIw4 ? IW4_PREVIEW_FVF : T4_PREVIEW_FVF, D3DPOOL_MANAGED,
            &s_vertexBuffer, nullptr);
        if (FAILED(hr))
            return false;

        void *vertexData = nullptr;
        hr = s_vertexBuffer->Lock(0, static_cast<UINT>(vertexBytes), &vertexData, 0);
        if (FAILED(hr))
        {
            ReleasePreviewBuffers();
            return false;
        }
        std::memcpy(vertexData, world->vertices.data(), vertexBytes);
        s_vertexBuffer->Unlock();

        if (!world->originalVertices.empty())
        {
            const size_t originalBytes = world->originalVertices.size() * sizeof(T4::GfxWorldVertex);
            if (originalBytes <= 0x7FFFFFFFu && SUCCEEDED(dx.device->CreateVertexBuffer(static_cast<UINT>(originalBytes),
                    D3DUSAGE_WRITEONLY, 0, D3DPOOL_MANAGED, &s_originalVertexBuffer, nullptr)))
            {
                void *originalData = nullptr;
                if (SUCCEEDED(s_originalVertexBuffer->Lock(0, static_cast<UINT>(originalBytes), &originalData, 0)))
                {
                    std::memcpy(originalData, world->originalVertices.data(), originalBytes);
                    s_originalVertexBuffer->Unlock();
                }
                else { s_originalVertexBuffer->Release(); s_originalVertexBuffer = nullptr; }
            }
            if (!s_originalVertexBuffer)
                Com_PrintWarning(CON_CHANNEL_GFX, "T4 original vertex buffer unavailable; normal/detail materials use the diffuse baseline.\n");
        }

        if (!world->layerVertices.empty())
        {
            const size_t bytes = world->layerVertices.size() * sizeof(PreviewLayerVertex);
            if (bytes <= 0x7FFFFFFFu && SUCCEEDED(dx.device->CreateVertexBuffer(static_cast<UINT>(bytes), D3DUSAGE_WRITEONLY, 0, D3DPOOL_MANAGED, &s_layerVertexBuffer, nullptr)))
            {
                void *data=nullptr;
                if (SUCCEEDED(s_layerVertexBuffer->Lock(0, static_cast<UINT>(bytes), &data, 0)))
                {std::memcpy(data, world->layerVertices.data(), bytes); s_layerVertexBuffer->Unlock();}
                else {s_layerVertexBuffer->Release();s_layerVertexBuffer=nullptr;}
            }
            if (!s_layerVertexBuffer) Com_PrintWarning(CON_CHANNEL_GFX, "T4 layer vertex buffer unavailable; layered materials use their compatibility path.\n");
        }

        // No scorch marks exist at map start; this stream supplies the original zero-weight state.
        if (!world->originalVertices.empty())
        {
            const size_t bytes=world->originalVertices.size() * 2 * sizeof(float);
            if (bytes <= 0x7FFFFFFFu && SUCCEEDED(dx.device->CreateVertexBuffer(static_cast<UINT>(bytes),D3DUSAGE_WRITEONLY,0,D3DPOOL_MANAGED,&s_emptyScorchVertexBuffer,nullptr)))
            {
                void *data=nullptr; if(SUCCEEDED(s_emptyScorchVertexBuffer->Lock(0,static_cast<UINT>(bytes),&data,0)))
                {std::memset(data,0,bytes);s_emptyScorchVertexBuffer->Unlock();}
                else {s_emptyScorchVertexBuffer->Release();s_emptyScorchVertexBuffer=nullptr;}
            }
        }

        if (world->originalModelVertices.size() == world->vertices.size() && !world->originalModelVertices.empty())
        {
            const size_t bytes=world->originalModelVertices.size()*sizeof(T4::GfxPackedVertex);
            if(bytes<=0x7FFFFFFFu && SUCCEEDED(dx.device->CreateVertexBuffer(static_cast<UINT>(bytes),D3DUSAGE_WRITEONLY,0,D3DPOOL_MANAGED,&s_originalModelVertexBuffer,nullptr)))
            {void *data=nullptr;if(SUCCEEDED(s_originalModelVertexBuffer->Lock(0,static_cast<UINT>(bytes),&data,0)))
                {std::memcpy(data,world->originalModelVertices.data(),bytes);s_originalModelVertexBuffer->Unlock();}
             else {s_originalModelVertexBuffer->Release();s_originalModelVertexBuffer=nullptr;}}
        }
        RefreshT4ModelLightingVolume(*world);

        hr = dx.device->CreateIndexBuffer(
            static_cast<UINT>(indexBytes), D3DUSAGE_WRITEONLY, D3DFMT_INDEX32, D3DPOOL_MANAGED,
            &s_indexBuffer, nullptr);
        if (FAILED(hr))
        {
            ReleasePreviewBuffers();
            return false;
        }

        void *indexData = nullptr;
        hr = s_indexBuffer->Lock(0, static_cast<UINT>(indexBytes), &indexData, 0);
        if (FAILED(hr))
        {
            ReleasePreviewBuffers();
            return false;
        }
        std::memcpy(indexData, world->indices.data(), indexBytes);
        s_indexBuffer->Unlock();
        if (world->hasAuthoredWater)
        {
            constexpr UINT bytes = static_cast<UINT>(T4WaterNearIndices.size() * sizeof(uint16_t));
            HRESULT waterResult = dx.device->CreateIndexBuffer(bytes, D3DUSAGE_WRITEONLY,
                D3DFMT_INDEX16, D3DPOOL_MANAGED, &s_waterNearIndexBuffer, nullptr);
            if (SUCCEEDED(waterResult))
            {
                void *waterIndices = nullptr;
                waterResult = s_waterNearIndexBuffer->Lock(0, bytes, &waterIndices, 0);
                if (SUCCEEDED(waterResult))
                {
                    std::memcpy(waterIndices, T4WaterNearIndices.data(), bytes);
                    waterResult = s_waterNearIndexBuffer->Unlock();
                }
                if (FAILED(waterResult))
                {
                    s_waterNearIndexBuffer->Release();
                    s_waterNearIndexBuffer = nullptr;
                }
            }
            if (FAILED(waterResult))
                Com_PrintWarning(CON_CHANNEL_GFX, "T4 water index upload failed (0x%08lx).\n", waterResult);
            else
                Com_Printf(CON_CHANNEL_GFX, "T4 near water index buffer uploaded (%u bytes).\n", bytes);
            constexpr UINT farBytes = static_cast<UINT>(T4WaterFarMesh.indices.size() * sizeof(uint16_t));
            HRESULT farResult = dx.device->CreateIndexBuffer(farBytes, D3DUSAGE_WRITEONLY,
                D3DFMT_INDEX16, D3DPOOL_MANAGED, &s_waterFarIndexBuffer, nullptr);
            if (SUCCEEDED(farResult))
            {
                void *farIndices = nullptr;
                farResult = s_waterFarIndexBuffer->Lock(0, farBytes, &farIndices, 0);
                if (SUCCEEDED(farResult))
                {
                    std::memset(farIndices, 0, farBytes);
                    std::memcpy(farIndices, T4WaterFarMesh.indices.data(),
                        T4WaterFarMesh.count * sizeof(uint16_t));
                    farResult = s_waterFarIndexBuffer->Unlock();
                }
                if (FAILED(farResult))
                {
                    s_waterFarIndexBuffer->Release();
                    s_waterFarIndexBuffer = nullptr;
                }
            }
            if (FAILED(farResult))
                Com_PrintWarning(CON_CHANNEL_GFX, "T4 far water index upload failed (0x%08lx).\n", farResult);
            else
                Com_Printf(CON_CHANNEL_GFX, "T4 far water index buffer uploaded (%zu indices, %zu triangles).\n",
                    T4WaterFarMesh.count, T4WaterFarMesh.count / 3);
            EnsureWaterSnapshotBuffer(dx.device);
            if (!world->waterNearVertexProgram.empty() && !world->waterNearPixelProgram.empty())
            {
                // The water declaration routes the first snapshot's color and grid
                // coordinates plus the position and normal of both snapshots.
                const D3DVERTEXELEMENT9 elements[] = {
                    {0, 0, D3DDECLTYPE_UBYTE4, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_POSITION, 0},
                    {0, 4, D3DDECLTYPE_UBYTE4, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_NORMAL, 0},
                    {0, 8, D3DDECLTYPE_D3DCOLOR, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_COLOR, 0},
                    {0, 12, D3DDECLTYPE_UBYTE4, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_TEXCOORD, 0},
                    {1, 0, D3DDECLTYPE_UBYTE4, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_TEXCOORD, 1},
                    {1, 4, D3DDECLTYPE_UBYTE4, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_TEXCOORD, 2},
                    D3DDECL_END()
                };
                const HRESULT declResult = dx.device->CreateVertexDeclaration(elements, &s_waterNearDeclaration);
                const HRESULT vsResult = dx.device->CreateVertexShader(
                    world->waterNearVertexProgram.data(), &s_waterNearVertexShader);
                const HRESULT psResult = dx.device->CreatePixelShader(
                    world->waterNearPixelProgram.data(), &s_waterNearPixelShader);
                if (FAILED(declResult) || FAILED(vsResult) || FAILED(psResult))
                    Com_PrintWarning(CON_CHANNEL_GFX,
                        "T4 near water shader setup failed (decl 0x%08lx, VS 0x%08lx, PS 0x%08lx).\n",
                        declResult, vsResult, psResult);
                else
                    Com_Printf(CON_CHANNEL_GFX, "T4 authored near water shaders and two-stream declaration created.\n");
            }
            if (!world->waterFarVertexProgram.empty() && !world->waterFarPixelProgram.empty())
            {
                const HRESULT vsResult = dx.device->CreateVertexShader(
                    world->waterFarVertexProgram.data(), &s_waterFarVertexShader);
                const HRESULT psResult = dx.device->CreatePixelShader(
                    world->waterFarPixelProgram.data(), &s_waterFarPixelShader);
                // Both authored water passes consume the same 16-byte native
                // generated-grid vertex. Far uses position/color/normal/UV1;
                // near additionally binds the next snapshot through UV1/UV2.
                const D3DVERTEXELEMENT9 farElements[] = {
                    {0, 0, D3DDECLTYPE_UBYTE4, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_POSITION, 0},
                    {0, 4, D3DDECLTYPE_UBYTE4, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_NORMAL, 0},
                    {0, 8, D3DDECLTYPE_D3DCOLOR, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_COLOR, 0},
                    {0, 12, D3DDECLTYPE_UBYTE4, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_TEXCOORD, 1},
                    D3DDECL_END()
                };
                const HRESULT farDeclResult = dx.device->CreateVertexDeclaration(
                    farElements, &s_waterFarDeclaration);
                if (FAILED(vsResult) || FAILED(psResult) || FAILED(farDeclResult))
                    Com_PrintWarning(CON_CHANNEL_GFX,
                        "T4 far water shader setup failed (decl 0x%08lx, VS 0x%08lx, PS 0x%08lx).\n",
                        farDeclResult, vsResult, psResult);
                else
                    Com_Printf(CON_CHANNEL_GFX,
                        "T4 authored far water shaders and native packed-grid declaration created.\n");
            }
        }
        Com_Printf(CON_CHANNEL_SYSTEM,
            "T4 preview geometry GPU upload: %zu vertices, %zu indices, %llu bytes in %.2f ms.\n",
            world->vertices.size(), world->indices.size(),
            static_cast<unsigned long long>(vertexBytes + indexBytes),
            std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - uploadStart).count());
        return true;
    }

}

void R_T4Preview_RegisterDvars()
{
    Dvar_RegisterBool("iw4preview_captureStages", false, DVAR_NOFLAG,
        "Capture one IW4 scene frame at rendering boundaries into the session home");
    Dvar_RegisterBool("iw4preview_probePixel", false, DVAR_NOFLAG, "Trace one IW4 world pixel through scene triangles");
    Dvar_RegisterBool("iw4preview_recreateTextures", false, DVAR_NOFLAG,
        "Recreate IW4 preview textures once when enabled");
    Dvar_RegisterInt("iw4preview_probeX", 1080, 0, 1279, DVAR_NOFLAG, "IW4 probe horizontal coordinate at 1280 width");
    Dvar_RegisterInt("iw4preview_probeY", 80, 0, 719, DVAR_NOFLAG, "IW4 probe vertical coordinate at 720 height");
    Dvar_RegisterInt("iw4preview_drawGameplayWorld", 1, 0, 1, DVAR_NOFLAG,
        "Draw the adapted IW4 world in the native gameplay scene; diagnostic A/B switch");


    Dvar_RegisterInt("iw4preview_cullMode", 0, 0, 2, DVAR_NOFLAG, "IW4 native world culling: 0 authored, 1 reversed, 2 two-sided");
    Dvar_RegisterBool("iw4preview_lightmaps", true, DVAR_NOFLAG,
        "Enable authored IW4 world lightmaps");
    Dvar_RegisterBool("iw4preview_materialeffects", true, DVAR_NOFLAG,
        "Enable authored IW4 normal, detail and specular world textures");
    Dvar_RegisterInt("t4preview_view", 0, 0, 2, DVAR_NOFLAG, "T4 debug view: bounds-center interior, oblique exterior, or top-down");
    Dvar_RegisterInt("t4preview_wireframe", 0, 0, 1, DVAR_NOFLAG, "Render T4 world geometry as wireframe");
    Dvar_RegisterInt("t4preview_textures", 1, 0, 1, DVAR_NOFLAG, "Render original T4 diffuse textures; disable for height diagnostic colors");
    Dvar_RegisterInt("t4preview_models", 1, 0, 1, DVAR_NOFLAG, "Render original rigid T4 static XModels at their Castle placements");
    Dvar_RegisterInt("t4preview_bakedlighting", 1, 0, 1, DVAR_NOFLAG, "Use original T4 baked lighting and supported material techniques for WaW maps");
    Dvar_RegisterInt("t4preview_shadowreceivers", 1, 0, 1, DVAR_NOFLAG, "Enable T4 provider sun-shadow receiver overlays for world and model surfaces");
    Dvar_RegisterInt("t4preview_modelshadowreceivers", 1, 0, 1, DVAR_NOFLAG, "Enable T4 model sun-shadow receivers; disable briefly to diagnose model flicker");
    Dvar_RegisterInt("t4preview_modelreceiverprobe", 0, 0, 1, DVAR_NOFLAG, "Measure receiver depth coverage on the T4 model under the crosshair");
    Dvar_RegisterInt("t4preview_capturecoverage", 0, 0, 1, DVAR_NOFLAG, "Log one rendered T4 scene frame's actual material coverage");
    Dvar_RegisterInt("t4preview_materialdiagnostics", 0, 0, 1, DVAR_NOFLAG, "Log representative offset and missing-material diagnostics when a T4 map loads");
    Dvar_RegisterInt("t4preview_performancediagnostics", 0, 0, 1, DVAR_NOFLAG, "Summarize T4 scene and sun-shadow CPU preparation time");
    Dvar_RegisterInt("t4preview_shadowdiagnostics", 0, 0, 1, DVAR_NOFLAG, "Log one fixed world point through both Castle sun-shadow cascades");
    Dvar_RegisterInt("t4preview_shadowsurfaceprobe", 0, 0, 1, DVAR_NOFLAG, "Identify the T4 world surface under the crosshair");
    Dvar_RegisterInt("t4preview_shadowmapdiagnostics", 0, 0, 1, DVAR_NOFLAG, "Log hidden T4 shadow casters, source mask data, shadow-geometry membership, and caster submission");
    Dvar_RegisterInt("t4preview_shadowdataindex", -1, -1, 0x7FFFFFFF, DVAR_NOFLAG, "Source T4 BSP surface index tracked by shadow-map diagnostics");
}

Material *R_T4Preview_GetHudImage(const char *imageName)
{
    const bool iw4 = DB_IsIW4WorldSession();
    if (!imageName || !*imageName || (!iw4 && !DB_IsT4WorldWithIW3Gameplay())) return nullptr;
    if (s_t4HudTexture && s_t4HudImageName == imageName) return &s_t4HudMaterial;
    // The loading-screen render thread cannot surrender ownership while the
    // main thread is inside client initialization. Leave the normal fallback
    // available if preparation failed, rather than deadlocking map startup.
    if (r_glob.remoteScreenUpdateNesting != 0) return nullptr;
    const T4::GfxImage *source = iw4 ? nullptr : DB_T4OatFindImage(imageName);
    if ((!iw4 && !source) || !dx.device || !rgp.whiteMaterial || !rgp.whiteImage
        || !rgp.whiteMaterial->textureTable || !rgp.whiteMaterial->textureCount) return nullptr;
    T4IwdTextureReader reader(iw4 ? Dvar_GetString("fs_iw4path") : "");
    PreviewTexture texture{};
    size_t totalBytes = 0;
    IW4OatRenderTexture hud{};
    hud.name = imageName;
    const auto result = iw4 ? CopyExternalIw4Iwi(hud, reader, totalBytes, texture)
        : CopyTextureSource(source, reader, totalBytes, texture);
    if (result != TextureSourceResult::Ready
        || texture.sourceMapType == T4::MAPTYPE_CUBE) return nullptr;
    R_SyncRenderThread();
    HRESULT failure = S_OK;
    if (!UploadOneTexture(texture, failure))
    {
        Com_PrintWarning(CON_CHANNEL_GFX, "T4 HUD image '%s' upload failed (0x%08x).\n", imageName, static_cast<unsigned>(failure));
        return nullptr;
    }
    ReleaseT4HudImage();
    s_t4HudTexture = texture.gpuTexture;
    s_t4HudImageName = imageName;
    s_t4HudImage = *rgp.whiteImage;
    s_t4HudImage.texture.map = s_t4HudTexture;
    s_t4HudImage.width = static_cast<uint16_t>(texture.width);
    s_t4HudImage.height = static_cast<uint16_t>(texture.height);
    s_t4HudImage.name = s_t4HudImageName.c_str();
    s_t4HudMaterial = *rgp.whiteMaterial;
    s_t4HudBindings.assign(rgp.whiteMaterial->textureTable, rgp.whiteMaterial->textureTable + rgp.whiteMaterial->textureCount);
    bool replaced = false;
    for (auto &binding : s_t4HudBindings)
        if (binding.u.image == rgp.whiteImage) { binding.u.image = &s_t4HudImage; replaced = true; }
    if (!replaced) s_t4HudBindings[0].u.image = &s_t4HudImage;
    s_t4HudMaterial.textureTable = s_t4HudBindings.data();
    Com_Printf(CON_CHANNEL_SYSTEM, "T4 HUD image '%s' uploaded at %ux%u using the native UI material.\n", imageName, texture.width, texture.height);
    return &s_t4HudMaterial;
}

const GfxImage *R_T4Preview_GetIW4ModelImage(const char *imageName)
{
    if (!imageName || !*imageName || !DB_IsIW4WorldSession()
        || r_glob.remoteScreenUpdateNesting != 0 || !dx.device || !rgp.whiteImage)
        return nullptr;

    std::string key = imageName;
    if (!key.empty() && key.front() == ',')
        key.erase(key.begin());
    if (key.empty())
        return nullptr;
    key = LowerAscii(key);
    if (const auto found = s_iw4ModelImages.find(key); found != s_iw4ModelImages.end())
        return &found->second->image;

    T4IwdTextureReader reader(Dvar_GetString("fs_iw4path"));
    IW4OatRenderTexture source{};
    source.name = key;
    PreviewTexture texture{};
    const TextureSourceResult sourceResult = CopyExternalIw4Iwi(source, reader, s_iw4ModelImageBytes, texture);
    if (sourceResult != TextureSourceResult::Ready || texture.sourceMapType == T4::MAPTYPE_CUBE)
    {
        static unsigned int missingTextureWarnings = 0;
        if (missingTextureWarnings++ < 24)
            Com_PrintWarning(CON_CHANNEL_GFX,
                "IW4 XModel texture '%s' is unavailable from the configured IWI archives (status %u).\n",
                key.c_str(), static_cast<unsigned int>(sourceResult));
        return nullptr;
    }

    R_SyncRenderThread();
    HRESULT failure = S_OK;
    if (!UploadOneTexture(texture, failure))
    {
        Com_PrintWarning(CON_CHANNEL_GFX,
            "IW4 XModel texture '%s' upload failed (0x%08x).\n", key.c_str(), static_cast<unsigned int>(failure));
        return nullptr;
    }

    auto owned = std::make_unique<IW4ModelImage>();
    owned->name = key;
    owned->image = *rgp.whiteImage;
    owned->image.mapType = MAPTYPE_2D;
    owned->image.texture.map = texture.gpuTexture;
    owned->image.width = static_cast<uint16_t>(texture.width);
    owned->image.height = static_cast<uint16_t>(texture.height);
    owned->image.depth = 1;
    owned->image.category = IMG_CATEGORY_LOAD_FROM_FILE;
    owned->image.delayLoadPixels = false;
    owned->image.name = owned->name.c_str();
    owned->texture = texture.gpuTexture;
    texture.gpuTexture = nullptr;
    auto [stored, inserted] = s_iw4ModelImages.emplace(key, std::move(owned));
    if (!inserted)
        return &stored->second->image;
    Com_Printf(CON_CHANNEL_SYSTEM, "IW4 XModel texture '%s' loaded at %ux%u from an IWI archive.\n",
        key.c_str(), texture.width, texture.height);
    return &stored->second->image;
}

Material *R_T4Preview_RegisterUiMaterial(const T4::Material *source)
{
    const bool t4RuntimeLoaded = DB_IsT4CoopSession();
    if ((!DB_T4OatFrontendLoaded() && !t4RuntimeLoaded) || !source || !source->info.name || !source->textureTable
        || !source->textureCount || !dx.device || !rgp.whiteMaterial || !rgp.whiteImage
        || !rgp.whiteMaterial->textureTable || !rgp.whiteMaterial->textureCount
        )
    {
        if ((DB_T4OatFrontendLoaded() || t4RuntimeLoaded) && source)
            Com_PrintWarning(CON_CHANNEL_GFX,
                "T4 UI material '%s' unavailable (textures=%u, table=%s, device=%s, white=%s, remote=%d).\n",
                source->info.name ? source->info.name : "<unnamed>", source->textureCount,
                source->textureTable ? "yes" : "no", dx.device ? "yes" : "no",
                rgp.whiteMaterial && rgp.whiteImage ? "yes" : "no", r_glob.remoteScreenUpdateNesting);
        return nullptr;
    }
    if (const auto found = s_t4UiMaterials.find(source); found != s_t4UiMaterials.end())
    {
        if (found->second->failed)
            return nullptr;
        return &found->second->material;
    }

    auto cached = std::make_unique<T4UiMaterial>();
    cached->name = source->info.name;
    InitializeT4UiMaterial(source, *cached);
    cached->pendingUpload = r_glob.remoteScreenUpdateNesting != 0;
    Material *result = &cached->material;
    T4UiMaterial *entry = cached.get();
    s_t4UiMaterials.emplace(source, std::move(cached));
    if (!entry->pendingUpload && !UploadT4UiMaterial(source, *entry))
        entry->failed = true;
    if (entry->failed)
        return nullptr;
    return result;
}

void R_T4Preview_PrepareUiMaterials()
{
    if ((!DB_T4OatFrontendLoaded() && !DB_IsT4CoopSession()) || r_glob.remoteScreenUpdateNesting != 0)
        return;
    unsigned attempts = 0;
    unsigned uploaded = 0;
    for (auto &entry : s_t4UiMaterials)
    {
        T4UiMaterial &cached = *entry.second;
        if (!cached.pendingUpload || attempts >= 8)
            continue;
        ++attempts;
        cached.pendingUpload = false;
        if (UploadT4UiMaterial(entry.first, cached))
            ++uploaded;
        else
            cached.failed = true;
    }
    if (uploaded)
        Com_Printf(CON_CHANNEL_SYSTEM, "Prepared %u queued World at War UI textures.\n", uploaded);
}

Font_s *R_T4Preview_RegisterUiFont(const char *fontName)
{
    if (!DB_T4OatFrontendLoaded() || !fontName || !*fontName)
        return nullptr;
    const T4::Font_s *source = DB_T4OatFindFrontendFont(fontName);
    if (!source || source->glyphCount <= 0 || source->glyphCount > 4096 || !source->glyphs)
        return nullptr;
    if (const auto found = s_t4UiFonts.find(source); found != s_t4UiFonts.end())
        return &found->second->font;
    static_assert(sizeof(T4::Glyph) == sizeof(Glyph));
    auto cached = std::make_unique<T4UiFont>();
    cached->font.fontName = source->fontName;
    cached->font.pixelHeight = source->pixelHeight;
    cached->font.glyphCount = source->glyphCount;
    cached->font.material = R_T4Preview_RegisterUiMaterial(source->material);
    if (!cached->font.material)
    {
        Com_PrintWarning(CON_CHANNEL_GFX, "T4 UI font '%s' has no usable atlas material; falling back to the native font asset.\n", fontName);
        return nullptr;
    }
    cached->font.glowMaterial = R_T4Preview_RegisterUiMaterial(source->glowMaterial);
    if (!cached->font.glowMaterial)
        cached->font.glowMaterial = cached->font.material;
    cached->glyphs.resize(static_cast<size_t>(source->glyphCount));
    std::memcpy(cached->glyphs.data(), source->glyphs, cached->glyphs.size() * sizeof(Glyph));
    cached->font.glyphs = cached->glyphs.data();
    Font_s *result = &cached->font;
    s_t4UiFonts.emplace(source, std::move(cached));
    return result;
}

static Material *R_T4Preview_GetNativeMaterial(const T4::Material *input, bool forDecal, bool forModel)
{
    auto fail = [&](const char *reason) -> Material *
    {
        Com_PrintWarning(CON_CHANNEL_GFX, "T4 %s material %s: %s.\n", forModel ? "XModel" : "FX",
            input && input->info.name ? input->info.name : "<missing>", reason);
        return nullptr;
    };
    if (!DB_IsT4WorldSession())
        return fail("material conversion is unavailable for this map session");
    if (!dx.device || !rgp.whiteImage
        || r_glob.remoteScreenUpdateNesting != 0) return fail("renderer unavailable or remote loading is active");
    const T4::Material *source = DB_T4OatResolveMaterial(input);
    if (!source) return fail("source material could not be resolved from loaded T4 zones");
    if (!source->info.name) return fail("source material name is missing");
    if (!source->techniqueSet || !source->stateBitsTable)
    {
        Com_PrintWarning(CON_CHANNEL_GFX,
            "T4 FX material %s metadata: techniqueSet %s, stateBitsTable %s, stateBitsCount %u, textureTable %s, constantTable %s.\n",
            source->info.name, source->techniqueSet ? "present" : "missing",
            source->stateBitsTable ? "present" : "missing", source->stateBitsCount,
            source->textureTable ? "present" : "missing", source->constantTable ? "present" : "missing");
        return fail("source material has incomplete technique or state metadata");
    }
    // Bit 2 identifies a lightmapped material. The IW3 mark path explicitly
    // consumes it when projecting world decals, so it is valid for decal FX.
    if (!forDecal && !forModel && (source->info.gameFlags & 2)) return fail("lightmapped material is not supported for an effect sprite");
    if (source->info.sortKey >= 64)
    {
        Com_PrintWarning(CON_CHANNEL_GFX,
            "T4 FX material %s has source sort key %u outside the IW3 6-bit sort range (game flags 0x%02X).\n",
            source->info.name, source->info.sortKey, source->info.gameFlags);
        return fail("source sort key has no proven IW3 category mapping");
    }
    for (const auto &entry : s_t4NativeMaterials)
        if (entry->source == source && entry->forDecal == forDecal && entry->forModel == forModel) return &entry->material;
    const auto sourceTechniqueType = (forDecal || forModel) ? T4::TECHNIQUE_LIT : T4::TECHNIQUE_EMISSIVE;
    const auto nativeTechniqueType = (forDecal || forModel) ? TECHNIQUE_LIT_BEGIN : TECHNIQUE_EMISSIVE;
    const unsigned stateIndex = static_cast<uint8_t>(source->stateBitsEntry[sourceTechniqueType]);
    const auto *techniqueSet = DB_T4OatResolveTechniqueSet(source->techniqueSet);
    const auto *technique = techniqueSet ? techniqueSet->techniques[sourceTechniqueType] : nullptr;
    if (stateIndex >= source->stateBitsCount || !technique || technique->passCount != 1)
        return fail(forDecal ? "original lit decal technique or render state unavailable" : "original emissive technique or render state unavailable");
    const T4::MaterialPass &pass = technique->passArray[0];
    if (!I_stricmp(source->info.name, "gfx_fxt_debris_fine_clump"))
    {
        const auto &state = source->stateBitsTable[stateIndex].loadBits.raw;
        Com_Printf(CON_CHANNEL_GFX,
            "T4 ember-clump material state: technique %s stateIndex %u bits %08X/%08X textures %u constants %u args %u/%u/%u.\n",
            technique->name ? technique->name : "<unnamed>", stateIndex, state[0], state[1],
            source->textureCount, source->constantCount, pass.perPrimArgCount, pass.perObjArgCount, pass.stableArgCount);
        for (unsigned stream = 0; pass.vertexDecl && stream < pass.vertexDecl->streamCount; ++stream)
        {
            const auto &route = pass.vertexDecl->routing.data[stream];
            Com_Printf(CON_CHANNEL_GFX, "T4 ember-clump vertex route %u source %u destination %u.\n",
                stream, route.source, route.dest);
        }
        for (unsigned constant = 0; source->constantTable && constant < source->constantCount; ++constant)
        {
            const auto &entry = source->constantTable[constant];
            Com_Printf(CON_CHANNEL_GFX, "T4 ember-clump material constant %u name '%s' literal %g %g %g %g.\n",
                constant, entry.name, entry.literal.v[0], entry.literal.v[1], entry.literal.v[2], entry.literal.v[3]);
        }
        for (unsigned argument = 0; pass.args && argument < pass.perPrimArgCount + pass.perObjArgCount + pass.stableArgCount; ++argument)
        {
            const auto &arg = pass.args[argument];
            if (arg.type == T4::MTL_ARG_CODE_VERTEX_CONST || arg.type == T4::MTL_ARG_CODE_PIXEL_CONST)
                Com_Printf(CON_CHANNEL_GFX, "T4 ember-clump arg %u type %u dest %u codeConst %u firstRow %u rows %u.\n",
                    argument, arg.type, arg.dest, arg.u.codeConst.index, arg.u.codeConst.firstRow, arg.u.codeConst.rowCount);
            else if (arg.type == T4::MTL_ARG_LITERAL_VERTEX_CONST || arg.type == T4::MTL_ARG_LITERAL_PIXEL_CONST)
                Com_Printf(CON_CHANNEL_GFX, "T4 ember-clump arg %u type %u dest %u literal %g %g %g %g.\n",
                    argument, arg.type, arg.dest, arg.u.literalConst[0], arg.u.literalConst[1],
                    arg.u.literalConst[2], arg.u.literalConst[3]);
            else if (arg.type == T4::MTL_ARG_MATERIAL_VERTEX_CONST || arg.type == T4::MTL_ARG_MATERIAL_PIXEL_CONST)
                Com_Printf(CON_CHANNEL_GFX, "T4 ember-clump arg %u type %u dest %u materialConstantHash %08X.\n",
                    argument, arg.type, arg.dest, arg.u.nameHash);
            else if (arg.type == T4::MTL_ARG_CODE_PIXEL_SAMPLER)
                Com_Printf(CON_CHANNEL_GFX, "T4 ember-clump arg %u type %u dest %u codeSampler %u.\n",
                    argument, arg.type, arg.dest, arg.u.codeSampler);
            else
                Com_Printf(CON_CHANNEL_GFX, "T4 ember-clump arg %u type %u dest %u.\n", argument, arg.type, arg.dest);
        }
        auto saveShaderDisassembly = [](const auto *shader, const char *path)
        {
            if (!shader || !shader->prog.loadDef.program) return;
            ID3DXBuffer *disassembly = nullptr;
            if (FAILED(D3DXDisassembleShader(
                    reinterpret_cast<const DWORD *>(shader->prog.loadDef.program), FALSE, nullptr, &disassembly))
                || !disassembly)
                return;
            if (std::FILE *file = std::fopen(path, "wb"))
            {
                std::fwrite(disassembly->GetBufferPointer(), 1, disassembly->GetBufferSize(), file);
                std::fclose(file);
            }
            disassembly->Release();
        };
        saveShaderDisassembly(pass.vertexShader,
            "C:\\CODmashup\\Build\\JohnShootsgood\\zfeather-ember-vertex-shader.txt");
        saveShaderDisassembly(pass.pixelShader,
            "C:\\CODmashup\\Build\\JohnShootsgood\\zfeather-ember-pixel-shader.txt");
    }
    if (!pass.vertexDecl || !pass.vertexShader || !pass.pixelShader
        || !pass.vertexShader->prog.loadDef.program || !pass.pixelShader->prog.loadDef.program
        || pass.vertexDecl->streamCount > 16 || (source->textureCount && !source->textureTable)
        || (source->constantCount && !source->constantTable)) return fail("shader program or material table unavailable");
    for (unsigned i = 0; i < pass.vertexDecl->streamCount; ++i)
        if (pass.vertexDecl->routing.data[i].source >= STREAM_SRC_COUNT
            || pass.vertexDecl->routing.data[i].dest == 4 || pass.vertexDecl->routing.data[i].dest > 12)
            return fail("vertex routing is unsupported");
    const unsigned argCount = pass.perPrimArgCount + pass.perObjArgCount + pass.stableArgCount;
    if (argCount && !pass.args) return fail("shader arguments unavailable");
    auto translateConstant = [](unsigned t4) -> int
    {
        // The retail T4 shader argument IDs are not the IW3 IDs exposed by
        // the older OAT enum. These values were identified from the original
        // shader's named registers and the existing T4 world shader path.
        switch (t4)
        {
        case 0x6b: return CONST_SRC_CODE_TRANSPOSE_WORLD_MATRIX;
        // T4 applies worldMatrix first; its viewProjectionMatrix then takes
        // the eye-relative position. IW3's view-projection constant includes
        // the compensating eye translation. World-view-projection would apply
        // the object placement again and displace particle geometry.
        case 0x7b: return CONST_SRC_CODE_TRANSPOSE_VIEW_PROJECTION_MATRIX;
        case 0x2a: return CONST_SRC_CODE_FOG;
        case 0x2b: return CONST_SRC_CODE_FOG_COLOR;
        case 0x35: return CONST_SRC_CODE_CLIP_SPACE_LOOKUP_SCALE;
        case 0x36: return CONST_SRC_CODE_CLIP_SPACE_LOOKUP_OFFSET;
        default:
            // T4's ordinary code-constant IDs in the generated T4 schema
            // match IW3's values. Its retail shader compiler encodes matrix
            // sources in an extended range offset by 47; translate those
            // back to the shared matrix IDs (for example 0x77 -> transpose
            // world-view and 0x87 -> transpose world-outdoor-lookup).
            if (t4 < CONST_SRC_TOTAL_COUNT) return static_cast<int>(t4);
            if (t4 >= CONST_SRC_FIRST_CODE_MATRIX + 47 && t4 < CONST_SRC_TOTAL_COUNT + 47)
                return static_cast<int>(t4 - 47);
            return -1;
        }
    };
    // T4's compiled view-model shader names c8/c5 inputs whose source IDs
    // overlap unrelated IW3 entries. Resolve these model-light parameters by
    // shader metadata so the shared draw path receives the intended inputs.
    auto translateShaderConstant = [&](const T4::MaterialPass &sourcePass,
        const T4::MaterialShaderArgument &arg) -> int
    {
        const int fallback = translateConstant(arg.u.codeConst.index);
        const auto *program = arg.type == T4::MTL_ARG_CODE_VERTEX_CONST
            ? sourcePass.vertexShader->prog.loadDef.program : sourcePass.pixelShader->prog.loadDef.program;
        ID3DXConstantTable *table = nullptr;
        if (FAILED(D3DXGetShaderConstantTable(reinterpret_cast<const DWORD *>(program), &table)) || !table)
            return fallback;

        int translated = fallback;
        D3DXCONSTANTTABLE_DESC tableDesc{};
        if (SUCCEEDED(table->GetDesc(&tableDesc)))
        {
            for (unsigned constantIndex = 0; constantIndex < tableDesc.Constants; ++constantIndex)
            {
                D3DXCONSTANT_DESC desc{};
                UINT descCount = 1;
                D3DXHANDLE handle = table->GetConstant(nullptr, constantIndex);
                if (!handle || FAILED(table->GetConstantDesc(handle, &desc, &descCount))
                    || desc.RegisterSet != D3DXRS_FLOAT4 || !desc.Name
                    || arg.dest < desc.RegisterIndex || arg.dest >= desc.RegisterIndex + desc.RegisterCount)
                    continue;

                if (!I_stricmp(desc.Name, "baseLightingCoords"))
                    translated = CONST_SRC_CODE_BASE_LIGHTING_COORDS;
                else if (!I_stricmp(desc.Name, "lightingLookupScale"))
                    translated = CONST_SRC_CODE_LIGHTING_LOOKUP_SCALE;
                else if (!I_stricmp(desc.Name, "modelWorldToObjectMatrix"))
                    // T4 foliage shaders use the upper three rows of the
                    // inverse model transform to rotate world wind into model
                    // space. The shared object matrix state already provides
                    // this exact transform; T4's shader-input ID is different.
                    translated = CONST_SRC_CODE_INVERSE_WORLD_MATRIX;
                break;
            }
        }
        table->Release();
        return translated;
    };
    bool outdoorSampler[16]{};
    ID3DXConstantTable *samplerTable = nullptr;
    if (SUCCEEDED(D3DXGetShaderConstantTable(reinterpret_cast<const DWORD *>(pass.pixelShader->prog.loadDef.program), &samplerTable)) && samplerTable)
    {
        D3DXCONSTANTTABLE_DESC tableDesc{};
        if (SUCCEEDED(samplerTable->GetDesc(&tableDesc)))
            for (unsigned i = 0; i < tableDesc.Constants; ++i)
            {
                D3DXCONSTANT_DESC desc{}; UINT count = 1;
                if (SUCCEEDED(samplerTable->GetConstantDesc(samplerTable->GetConstant(nullptr, i), &desc, &count))
                    && desc.RegisterSet == D3DXRS_SAMPLER && desc.RegisterIndex < 16 && desc.Name
                    && !I_stricmp(desc.Name, "outdoorMapSampler")) outdoorSampler[desc.RegisterIndex] = true;
            }
        samplerTable->Release();
    }
    bool unsupportedArgument = false;
    for (unsigned i = 0; i < argCount; ++i)
    {
        const auto &arg = pass.args[i];
        if (arg.type == T4::MTL_ARG_CODE_PIXEL_SAMPLER)
        {
            Com_Printf(CON_CHANNEL_GFX, "T4 native material %s shader %s: code sampler %u at register %u.\n",
                source->info.name, pass.pixelShader->name ? pass.pixelShader->name : "<unnamed>", arg.u.codeSampler, arg.dest);
            if (arg.dest < 16 && outdoorSampler[arg.dest] && !s_t4OutdoorTexture)
                return fail("original outdoor image is unavailable");
        }
        const bool defaultDestructibleParms = (forDecal || forModel) && arg.type == T4::MTL_ARG_CODE_VERTEX_CONST
            && arg.u.codeConst.index == 94 && arg.u.codeConst.firstRow == 0 && arg.u.codeConst.rowCount == 1;
        const bool defaultCharacterCharredAmount = forModel && arg.type == T4::MTL_ARG_CODE_VERTEX_CONST
            && arg.u.codeConst.index == 98 && arg.u.codeConst.firstRow == 0 && arg.u.codeConst.rowCount == 1;
        if (arg.type >= T4::MTL_ARG_COUNT
            || ((arg.type == T4::MTL_ARG_CODE_VERTEX_CONST || arg.type == T4::MTL_ARG_CODE_PIXEL_CONST)
                && translateShaderConstant(pass, arg) < 0 && !defaultDestructibleParms && !defaultCharacterCharredAmount)
            || (arg.type == T4::MTL_ARG_CODE_PIXEL_SAMPLER && arg.u.codeSampler >= TEXTURE_SRC_CODE_COUNT))
        {
            Com_PrintWarning(CON_CHANNEL_GFX, "T4 native material shader argument %u: type %u destination %u code constant %u first row %u row count %u code sampler %u.\n",
                i, arg.type, arg.dest, arg.u.codeConst.index, arg.u.codeConst.firstRow,
                arg.u.codeConst.rowCount, arg.u.codeSampler);
            if (arg.type == T4::MTL_ARG_CODE_VERTEX_CONST || arg.type == T4::MTL_ARG_CODE_PIXEL_CONST)
            {
                const auto *program = arg.type == T4::MTL_ARG_CODE_VERTEX_CONST
                    ? pass.vertexShader->prog.loadDef.program : pass.pixelShader->prog.loadDef.program;
                ID3DXConstantTable *table = nullptr;
                if (SUCCEEDED(D3DXGetShaderConstantTable(reinterpret_cast<const DWORD *>(program), &table)) && table)
                {
                    D3DXCONSTANTTABLE_DESC tableDesc{};
                    if (SUCCEEDED(table->GetDesc(&tableDesc)))
                        for (unsigned constantIndex = 0; constantIndex < tableDesc.Constants; ++constantIndex)
                        {
                            D3DXCONSTANT_DESC desc{};
                            UINT descCount = 1;
                            D3DXHANDLE handle = table->GetConstant(nullptr, constantIndex);
                            if (handle && SUCCEEDED(table->GetConstantDesc(handle, &desc, &descCount))
                                && desc.RegisterSet == D3DXRS_FLOAT4 && arg.dest >= desc.RegisterIndex
                                && arg.dest < desc.RegisterIndex + desc.RegisterCount)
                                Com_PrintWarning(CON_CHANNEL_GFX, "T4 native material shader argument %u maps to shader constant '%s'.\n",
                                    i, desc.Name ? desc.Name : "<unnamed>");
                        }
                    table->Release();
                }
            }
            unsupportedArgument = true;
        }
    }
    if (unsupportedArgument) return fail("shader code input is unsupported");
    auto result = std::make_unique<T4NativeMaterial>();
    result->source = source;
    result->forDecal = forDecal;
    result->forModel = forModel;
    result->name = std::string(forModel ? "$t4model/" : "$t4fx/") + source->info.name;
    static_assert(sizeof(MaterialShaderArgument) == sizeof(T4::MaterialShaderArgument));
    std::vector<MaterialShaderArgument> primArgs, objectArgs, stableArgs;
    result->literalArguments.reserve(argCount);
    for (unsigned index = 0; index < argCount; ++index)
    {
        MaterialShaderArgument arg{};
        std::memcpy(&arg, &pass.args[index], sizeof(arg));
        if (arg.type == MTL_ARG_LITERAL_VERTEX_CONST || arg.type == MTL_ARG_LITERAL_PIXEL_CONST)
        {
            if (!arg.u.literalConst) return fail("shader literal input is missing");
            // The converted material must not borrow literal storage from a
            // source zone whose lifetime can end during a map transition.
            std::array<float, 4> literal{};
            std::memcpy(literal.data(), arg.u.literalConst, sizeof(literal));
            result->literalArguments.push_back(literal);
            arg.u.literalConst = result->literalArguments.back().data();
        }
        if ((forDecal || forModel) && arg.type == MTL_ARG_CODE_VERTEX_CONST
            && arg.u.codeConst.index == 94 && arg.u.codeConst.firstRow == 0 && arg.u.codeConst.rowCount == 1)
        {
            // T4's destructibleParms source has no IW3 code-constant equivalent.
            // These converted FX marks and DObj model submissions carry no T4
            // destructible instance, so use the zero ordinary-surface value.
            // IW3's per-primitive and per-object handlers accept code constants
            // only; promote this value to the stable literal group.
            arg.type = MTL_ARG_LITERAL_VERTEX_CONST;
            arg.u.literalConst = result->defaultDestructibleParms;
            stableArgs.push_back(arg);
            continue;
        }
        if (forModel && arg.type == MTL_ARG_CODE_VERTEX_CONST
            && arg.u.codeConst.index == 98 && arg.u.codeConst.firstRow == 0 && arg.u.codeConst.rowCount == 1)
        {
            // WaW's character shader reads __characterCharredAmount here.
            // The co-op actor bridge does not expose T4's per-character burn
            // state yet; use the authored uncharred value so the real XModel
            // and material remain renderable instead of dropping the DObj.
            arg.type = MTL_ARG_LITERAL_VERTEX_CONST;
            arg.u.literalConst = result->defaultCharacterCharredAmount;
            stableArgs.push_back(arg);
            continue;
        }
        bool framebufferRead = false;
        if (arg.type == MTL_ARG_CODE_VERTEX_CONST && arg.u.codeConst.index == 77
            && arg.u.codeConst.firstRow == 0 && arg.u.codeConst.rowCount == 1)
        {
            ID3DXConstantTable *table = nullptr;
            if (SUCCEEDED(D3DXGetShaderConstantTable(reinterpret_cast<const DWORD *>(pass.vertexShader->prog.loadDef.program), &table)) && table)
            {
                D3DXHANDLE handle = table->GetConstantByName(nullptr, "framebufferRead");
                D3DXCONSTANT_DESC desc{};
                UINT count = 1;
                if (handle && SUCCEEDED(table->GetConstantDesc(handle, &desc, &count)))
                {
                    framebufferRead = desc.RegisterSet == D3DXRS_FLOAT4 && desc.RegisterIndex == arg.dest;
                }
                table->Release();
            }

        }
        if (framebufferRead)
        {
            // The retail T4 shader names source 77 framebufferRead, not the
            // IW3 matrix at that index. Treyarch's emissive pass initializes
            // its full-frame framebuffer read rectangle to (0,0,1,1).
            arg.type = MTL_ARG_LITERAL_VERTEX_CONST;
            arg.u.literalConst = result->framebufferRead;
            stableArgs.push_back(arg);
            continue;
        }
        if (arg.type == MTL_ARG_CODE_VERTEX_CONST || arg.type == MTL_ARG_CODE_PIXEL_CONST)
            arg.u.codeConst.index = static_cast<uint16_t>(translateShaderConstant(pass, pass.args[index]));
        else if (arg.type == MTL_ARG_CODE_PIXEL_SAMPLER && arg.dest < 16 && outdoorSampler[arg.dest])
            arg.u.codeSampler = TEXTURE_SRC_CODE_OUTDOOR;
        else if (arg.type == MTL_ARG_CODE_PIXEL_SAMPLER && arg.u.codeSampler == T4::TEXTURE_SRC_CODE_RAW_FLOATZ)
            // The T4 shader requests rawFloatZ; IW3 publishes the same D3D9
            // scene depth texture through its floatZ code-image slot.
            arg.u.codeSampler = TEXTURE_SRC_CODE_FLOATZ;
        if (index < pass.perPrimArgCount) primArgs.push_back(arg);
        else if (index < pass.perPrimArgCount + pass.perObjArgCount) objectArgs.push_back(arg);
        else stableArgs.push_back(arg);
    }
    std::stable_sort(stableArgs.begin(), stableArgs.end(), [](const auto &a, const auto &b) { return a.type < b.type; });
    result->arguments.reserve(argCount);
    result->arguments.insert(result->arguments.end(), primArgs.begin(), primArgs.end());
    result->arguments.insert(result->arguments.end(), objectArgs.begin(), objectArgs.end());
    result->arguments.insert(result->arguments.end(), stableArgs.begin(), stableArgs.end());
    result->bindings.resize(source->textureCount);
    result->images.reserve(source->textureCount);
    result->textures.reserve(source->textureCount);
    T4IwdTextureReader reader;
    size_t totalBytes = 0;
    R_SyncRenderThread();
    for (unsigned i = 0; i < source->textureCount; ++i)
    {
        const auto &binding = source->textureTable[i];
        if (binding.semantic == T4::TS_WATER_MAP)
            return fail("water texture requires a native simulation binding");
        const T4::GfxImage *image = DB_T4OatResolveImage(binding.u.image);
        if (!image) return fail("texture reference unavailable");
        PreviewTexture texture{};
        HRESULT failure = S_OK;
        if (CopyTextureSource(image, reader, totalBytes, texture) != TextureSourceResult::Ready
            || texture.sourceMapType != T4::MAPTYPE_2D || !UploadOneTexture(texture, failure)) return fail("original texture could not be uploaded");
        if (!I_stricmp(source->info.name, "gfx_fxt_debris_fine_clump"))
        {
            static bool dumpedEmberClumpTexture = false;
            if (!dumpedEmberClumpTexture)
            {
                const HRESULT saveResult = D3DXSaveTextureToFileA(
                    "C:\\CODmashup\\Build\\JohnShootsgood\\fx-debris-fine-clump-original.png",
                    D3DXIFF_PNG, texture.gpuTexture, nullptr);
                Com_Printf(CON_CHANNEL_GFX,
                    "T4 ember-clump image '%s' %ux%u mips %u format %u mapType %u sampler %u save HRESULT 0x%08X.\n",
                    image->name ? image->name : "<unnamed>", texture.width, texture.height, texture.mipCount,
                    static_cast<unsigned>(texture.format), texture.sourceMapType,
                    static_cast<unsigned>(binding.samplerState.filter), static_cast<unsigned>(saveResult));
                dumpedEmberClumpTexture = SUCCEEDED(saveResult);
            }
        }
        result->textures.push_back(texture.gpuTexture);
        result->images.push_back(*rgp.whiteImage);
        GfxImage &nativeImage = result->images.back();
        nativeImage.texture.map = texture.gpuTexture;
        nativeImage.width = static_cast<uint16_t>(texture.width);
        nativeImage.height = static_cast<uint16_t>(texture.height);
        nativeImage.name = image->name;
        auto &nativeBinding = result->bindings[i];
        nativeBinding.nameHash = binding.nameHash;
        nativeBinding.nameStart = binding.nameStart;
        nativeBinding.nameEnd = binding.nameEnd;
        nativeBinding.samplerState = static_cast<uint8_t>(binding.samplerState.filter)
            | (static_cast<uint8_t>(binding.samplerState.mipMap) << T4::SAMPLER_MIPMAP_SHIFT)
            | (static_cast<uint8_t>(binding.samplerState.clampU) << T4::SAMPLER_CLAMP_U_SHIFT)
            | (static_cast<uint8_t>(binding.samplerState.clampV) << T4::SAMPLER_CLAMP_V_SHIFT)
            | (static_cast<uint8_t>(binding.samplerState.clampW) << T4::SAMPLER_CLAMP_W_SHIFT);
        nativeBinding.semantic = binding.semantic;
        nativeBinding.u.image = &nativeImage;
    }
    result->constants.resize(source->constantCount);
    for (unsigned i = 0; i < source->constantCount; ++i)
    {
        const auto &in = source->constantTable[i]; auto &out = result->constants[i];
        out.nameHash = in.nameHash;
        std::memcpy(out.name, in.name, sizeof(out.name));
        std::memcpy(out.literal, in.literal.v, sizeof(out.literal));
    }
    result->declaration.streamCount = pass.vertexDecl->streamCount;
    result->declaration.hasOptionalSource = pass.vertexDecl->hasOptionalSource;
    std::memcpy(result->declaration.routing.data, pass.vertexDecl->routing.data, sizeof(result->declaration.routing.data));
    // Retail T4 inserts a destination before TEXCOORD0. The shader retains
    // the original T4 semantics, but the native IW3 declaration builder's
    // TEXCOORD destinations start one slot earlier.
    for (unsigned i = 0; i < result->declaration.streamCount; ++i)
        if (result->declaration.routing.data[i].dest >= 5)
            --result->declaration.routing.data[i].dest;
    MaterialVertexDeclaration *decl = &result->declaration;
    Load_BuildVertexDecl(&decl);
    if(!pass.vertexShader->name || !pass.pixelShader->name || !technique->name || !techniqueSet->name)
        return fail("source technique names are missing");
    // Sorting retains these converted materials across frames. Own the names
    // along with the converted structures when source zone storage changes.
    result->vertexShaderName=pass.vertexShader->name;
    result->pixelShaderName=pass.pixelShader->name;
    result->techniqueName=technique->name;
    result->techniqueSetName=techniqueSet->name;
    result->vertexShader.name = result->vertexShaderName.c_str();
    result->pixelShader.name = result->pixelShaderName.c_str();
    if (FAILED(dx.device->CreateVertexShader(reinterpret_cast<const DWORD *>(pass.vertexShader->prog.loadDef.program), &result->vertexShader.prog.vs))
        || FAILED(dx.device->CreatePixelShader(reinterpret_cast<const DWORD *>(pass.pixelShader->prog.loadDef.program), &result->pixelShader.prog.ps))) return fail("Direct3D shader creation failed");
    result->technique.name = result->techniqueName.c_str();
    result->technique.flags = technique->flags;
    if (!I_stricmp(source->info.name, "gfx_fxt_fx_distortion_heat"))
        Com_Printf(CON_CHANNEL_GFX, "T4 FX distortion technique flags before code-image scan: 0x%08X.\n",
            result->technique.flags);
    // Treat the shader's code-image bindings as the source of truth for native
    // render dependencies. T4 FX distortion passes need the resolved scene
    // copy, and IW3 skips that pass when r_distortion is disabled. Some T4
    // techniques omit the matching flag, which otherwise lets the shader run
    // against an unbound scene sampler and produce colored square artifacts.
    for (unsigned i = 0; i < argCount; ++i)
    {
        if (pass.args[i].type != T4::MTL_ARG_CODE_PIXEL_SAMPLER)
            continue;
        if (pass.args[i].u.codeSampler == T4::TEXTURE_SRC_CODE_RESOLVED_POST_SUN)
            result->technique.flags |= MTL_TECHFLAG_NEEDS_RESOLVED_POST_SUN;
        else if (pass.args[i].u.codeSampler == T4::TEXTURE_SRC_CODE_RAW_FLOATZ
            || pass.args[i].u.codeSampler == T4::TEXTURE_SRC_CODE_FLOATZ)
            result->technique.flags |= 0x20;
    }
    if (!I_stricmp(source->info.name, "gfx_fxt_fx_distortion_heat"))
        Com_Printf(CON_CHANNEL_GFX, "T4 FX distortion technique flags after code-image scan: 0x%08X.\n",
            result->technique.flags);
    result->technique.passCount = 1;
    MaterialPass &nativePass = result->technique.passArray[0];
    nativePass.vertexDecl = &result->declaration;
    nativePass.vertexShader = &result->vertexShader;
    nativePass.pixelShader = &result->pixelShader;
    nativePass.perPrimArgCount = static_cast<uint8_t>(primArgs.size());
    nativePass.perObjArgCount = static_cast<uint8_t>(objectArgs.size());
    nativePass.stableArgCount = static_cast<uint8_t>(stableArgs.size());
    nativePass.customSamplerFlags = pass.customSamplerFlags;
    nativePass.args = result->arguments.empty() ? nullptr : result->arguments.data();

    result->techniqueSet.name = result->techniqueSetName.c_str();
    result->techniqueSet.remappedTechniqueSet = &result->techniqueSet;
    auto buildAdditionalTechnique = [&](uint32_t sourceType, uint32_t nativeType) -> bool
    {
        if (sourceType >= T4::TECHNIQUE_COUNT || nativeType >= TECHNIQUE_COUNT)
            return false;
        const unsigned sourceStateIndex = static_cast<uint8_t>(source->stateBitsEntry[sourceType]);
        const T4::MaterialTechnique *sourceTechnique = techniqueSet->techniques[sourceType];
        if (sourceStateIndex >= source->stateBitsCount || !sourceTechnique
            || sourceTechnique->passCount != 1 || !sourceTechnique->passArray
            || result->stateBitsCount >= result->states.size())
            return false;

        const T4::MaterialPass &sourcePass = sourceTechnique->passArray[0];
        const unsigned argCount = sourcePass.perPrimArgCount + sourcePass.perObjArgCount + sourcePass.stableArgCount;
        if (!sourcePass.vertexDecl || !sourcePass.vertexShader || !sourcePass.pixelShader
            || !sourcePass.vertexShader->prog.loadDef.program || !sourcePass.pixelShader->prog.loadDef.program
            || sourcePass.vertexDecl->streamCount > 16 || (argCount && !sourcePass.args))
            return false;
        for (unsigned i = 0; i < sourcePass.vertexDecl->streamCount; ++i)
        {
            const auto &route = sourcePass.vertexDecl->routing.data[i];
            if (route.source >= STREAM_SRC_COUNT || route.dest == 4 || route.dest > 12)
                return false;
        }

        bool outdoorSampler[16]{};
        ID3DXConstantTable *samplerTable = nullptr;
        if (SUCCEEDED(D3DXGetShaderConstantTable(
                reinterpret_cast<const DWORD *>(sourcePass.pixelShader->prog.loadDef.program), &samplerTable))
            && samplerTable)
        {
            D3DXCONSTANTTABLE_DESC tableDesc{};
            if (SUCCEEDED(samplerTable->GetDesc(&tableDesc)))
                for (unsigned i = 0; i < tableDesc.Constants; ++i)
                {
                    D3DXCONSTANT_DESC desc{};
                    UINT count = 1;
                    const auto handle = samplerTable->GetConstant(nullptr, i);
                    if (handle && SUCCEEDED(samplerTable->GetConstantDesc(handle, &desc, &count))
                        && desc.RegisterSet == D3DXRS_SAMPLER && desc.RegisterIndex < 16 && desc.Name
                        && !I_stricmp(desc.Name, "outdoorMapSampler"))
                        outdoorSampler[desc.RegisterIndex] = true;
                }
            samplerTable->Release();
        }

        for (unsigned i = 0; i < argCount; ++i)
        {
            const auto &arg = sourcePass.args[i];
            const bool defaultDestructible = arg.type == T4::MTL_ARG_CODE_VERTEX_CONST
                && arg.u.codeConst.index == 94 && arg.u.codeConst.firstRow == 0 && arg.u.codeConst.rowCount == 1;
            const bool defaultCharred = arg.type == T4::MTL_ARG_CODE_VERTEX_CONST
                && arg.u.codeConst.index == 98 && arg.u.codeConst.firstRow == 0 && arg.u.codeConst.rowCount == 1;
            if (arg.type >= T4::MTL_ARG_COUNT
                || ((arg.type == T4::MTL_ARG_CODE_VERTEX_CONST || arg.type == T4::MTL_ARG_CODE_PIXEL_CONST)
                    && translateShaderConstant(sourcePass, arg) < 0 && !defaultDestructible && !defaultCharred)
                || (arg.type == T4::MTL_ARG_CODE_PIXEL_SAMPLER
                    && arg.u.codeSampler >= T4::TEXTURE_SRC_CODE_COUNT)
                || (arg.type == T4::MTL_ARG_CODE_PIXEL_SAMPLER && arg.dest < 16 && outdoorSampler[arg.dest]
                    && !s_t4OutdoorTexture))
                return false;
        }

        auto converted = std::make_unique<T4NativeTechnique>();
        if(!sourcePass.vertexShader->name || !sourcePass.pixelShader->name || !sourceTechnique->name)
            return false;
        converted->vertexShaderName=sourcePass.vertexShader->name;
        converted->pixelShaderName=sourcePass.pixelShader->name;
        converted->techniqueName=sourceTechnique->name;
        std::vector<MaterialShaderArgument> primArgs, objectArgs, stableArgs;
        converted->literalArguments.reserve(argCount);
        for (unsigned index = 0; index < argCount; ++index)
        {
            MaterialShaderArgument arg{};
            std::memcpy(&arg, &sourcePass.args[index], sizeof(arg));
            if (arg.type == MTL_ARG_LITERAL_VERTEX_CONST || arg.type == MTL_ARG_LITERAL_PIXEL_CONST)
            {
                if (!arg.u.literalConst)
                    return false;
                std::array<float, 4> literal{};
                std::memcpy(literal.data(), arg.u.literalConst, sizeof(literal));
                converted->literalArguments.push_back(literal);
                arg.u.literalConst = converted->literalArguments.back().data();
            }
            else if (arg.type == MTL_ARG_CODE_VERTEX_CONST && arg.u.codeConst.index == 94
                && arg.u.codeConst.firstRow == 0 && arg.u.codeConst.rowCount == 1)
            {
                arg.type = MTL_ARG_LITERAL_VERTEX_CONST;
                arg.u.literalConst = result->defaultDestructibleParms;
                stableArgs.push_back(arg);
                continue;
            }
            else if (arg.type == MTL_ARG_CODE_VERTEX_CONST && arg.u.codeConst.index == 98
                && arg.u.codeConst.firstRow == 0 && arg.u.codeConst.rowCount == 1)
            {
                arg.type = MTL_ARG_LITERAL_VERTEX_CONST;
                arg.u.literalConst = result->defaultCharacterCharredAmount;
                stableArgs.push_back(arg);
                continue;
            }
            if (arg.type == MTL_ARG_CODE_VERTEX_CONST || arg.type == MTL_ARG_CODE_PIXEL_CONST)
                arg.u.codeConst.index = static_cast<uint16_t>(translateShaderConstant(sourcePass, sourcePass.args[index]));
            else if (arg.type == MTL_ARG_CODE_PIXEL_SAMPLER && arg.dest < 16 && outdoorSampler[arg.dest])
                arg.u.codeSampler = TEXTURE_SRC_CODE_OUTDOOR;
            else if (arg.type == MTL_ARG_CODE_PIXEL_SAMPLER
                && arg.u.codeSampler == T4::TEXTURE_SRC_CODE_RAW_FLOATZ)
                arg.u.codeSampler = TEXTURE_SRC_CODE_FLOATZ;
            if (index < sourcePass.perPrimArgCount)
                primArgs.push_back(arg);
            else if (index < sourcePass.perPrimArgCount + sourcePass.perObjArgCount)
                objectArgs.push_back(arg);
            else
                stableArgs.push_back(arg);
        }
        if (primArgs.size() > UINT8_MAX || objectArgs.size() > UINT8_MAX || stableArgs.size() > UINT8_MAX)
            return false;
        std::stable_sort(stableArgs.begin(), stableArgs.end(),
            [](const auto &a, const auto &b) { return a.type < b.type; });
        converted->arguments.reserve(argCount);
        converted->arguments.insert(converted->arguments.end(), primArgs.begin(), primArgs.end());
        converted->arguments.insert(converted->arguments.end(), objectArgs.begin(), objectArgs.end());
        converted->arguments.insert(converted->arguments.end(), stableArgs.begin(), stableArgs.end());

        converted->declaration.streamCount = sourcePass.vertexDecl->streamCount;
        converted->declaration.hasOptionalSource = sourcePass.vertexDecl->hasOptionalSource;
        std::memcpy(converted->declaration.routing.data, sourcePass.vertexDecl->routing.data,
            sizeof(converted->declaration.routing.data));
        for (unsigned i = 0; i < converted->declaration.streamCount; ++i)
            if (converted->declaration.routing.data[i].dest >= 5)
                --converted->declaration.routing.data[i].dest;
        MaterialVertexDeclaration *nativeDecl = &converted->declaration;
        Load_BuildVertexDecl(&nativeDecl);
        converted->vertexShader.name = converted->vertexShaderName.c_str();
        converted->pixelShader.name = converted->pixelShaderName.c_str();
        if (FAILED(dx.device->CreateVertexShader(
                reinterpret_cast<const DWORD *>(sourcePass.vertexShader->prog.loadDef.program),
                &converted->vertexShader.prog.vs))
            || FAILED(dx.device->CreatePixelShader(
                reinterpret_cast<const DWORD *>(sourcePass.pixelShader->prog.loadDef.program),
                &converted->pixelShader.prog.ps)))
            return false;

        converted->technique.name = converted->techniqueName.c_str();
        converted->technique.flags = sourceTechnique->flags;
        for (unsigned i = 0; i < argCount; ++i)
        {
            if (sourcePass.args[i].type != T4::MTL_ARG_CODE_PIXEL_SAMPLER)
                continue;
            if (sourcePass.args[i].u.codeSampler == T4::TEXTURE_SRC_CODE_RESOLVED_POST_SUN)
                converted->technique.flags |= MTL_TECHFLAG_NEEDS_RESOLVED_POST_SUN;
            else if (sourcePass.args[i].u.codeSampler == T4::TEXTURE_SRC_CODE_RAW_FLOATZ
                || sourcePass.args[i].u.codeSampler == T4::TEXTURE_SRC_CODE_FLOATZ)
                converted->technique.flags |= 0x20;
        }
        converted->technique.passCount = 1;
        auto &nativePass = converted->technique.passArray[0];
        nativePass.vertexDecl = &converted->declaration;
        nativePass.vertexShader = &converted->vertexShader;
        nativePass.pixelShader = &converted->pixelShader;
        nativePass.perPrimArgCount = static_cast<uint8_t>(primArgs.size());
        nativePass.perObjArgCount = static_cast<uint8_t>(objectArgs.size());
        nativePass.stableArgCount = static_cast<uint8_t>(stableArgs.size());
        nativePass.customSamplerFlags = sourcePass.customSamplerFlags;
        nativePass.args = converted->arguments.empty() ? nullptr : converted->arguments.data();

        const uint8_t stateSlot = result->stateBitsCount;
        std::memcpy(result->states[stateSlot].loadBits,
            source->stateBitsTable[sourceStateIndex].loadBits.raw, sizeof(result->states[stateSlot].loadBits));
        result->stateBitsByTechnique[nativeType] = stateSlot;
        result->additionalTechniques[nativeType] = std::move(converted);
        result->techniqueSet.techniques[nativeType] = &result->additionalTechniques[nativeType]->technique;
        ++result->stateBitsCount;
        return true;
    };

    bool hasNativeShadowTechnique = false;
    if (forModel)
    {
        const uint32_t shadowType = T4ShadowBuildTechniqueType();
        hasNativeShadowTechnique = buildAdditionalTechnique(shadowType, shadowType);
        if (!hasNativeShadowTechnique && T4HasShadowBuildTechnique(source))
            Com_PrintWarning(CON_CHANNEL_GFX,
                "T4 XModel material '%s' has no compatible native shadow-build pass.\n", source->info.name);

        struct T4TechniqueMapping { uint32_t source; MaterialTechniqueType native; };
        constexpr T4TechniqueMapping lightTechniques[] = {
            { T4::TECHNIQUE_LIT_SUN, TECHNIQUE_LIT_SUN },
            { T4::TECHNIQUE_LIT_SUN_SHADOW, TECHNIQUE_LIT_SUN_SHADOW },
            { T4::TECHNIQUE_LIT_SPOT, TECHNIQUE_LIT_SPOT },
            { T4::TECHNIQUE_LIT_SPOT_SHADOW, TECHNIQUE_LIT_SPOT_SHADOW },
            { T4::TECHNIQUE_LIT_OMNI, TECHNIQUE_LIT_OMNI },
            { T4::TECHNIQUE_LIT_OMNI_SHADOW, TECHNIQUE_LIT_OMNI_SHADOW },
        };
        for (const auto &mapping : lightTechniques)
        {
            const auto *authored = techniqueSet->techniques[mapping.source];
            if (!authored)
                continue;
            if (!buildAdditionalTechnique(mapping.source, mapping.native))
                Com_PrintWarning(CON_CHANNEL_GFX,
                    "T4 XModel material '%s' light technique %u was not translated.\n",
                    source->info.name, mapping.source);
        }
    }
    if (forModel)
    {
        for (MaterialTechniqueType type = TECHNIQUE_LIT_BEGIN; type < TECHNIQUE_LIT_END; ++type)
            if (!result->additionalTechniques[type])
                result->techniqueSet.techniques[type] = &result->technique;
    }
    else
    {
        result->techniqueSet.techniques[nativeTechniqueType] = &result->technique;
    }
    result->states[0].loadBits[0] = source->stateBitsTable[stateIndex].loadBits.raw[0];
    result->states[0].loadBits[1] = EnsureT4DecalPolygonOffset(
        source->stateBitsTable[stateIndex].loadBits.raw[1], forDecal);
    if (forDecal && (source->stateBitsTable[stateIndex].loadBits.raw[1] & T4::GFXS1_POLYGON_OFFSET_MASK)
        < T4::GFXS1_POLYGON_OFFSET_1)
    {
        Com_Printf(CON_CHANNEL_SYSTEM,
            "T4 FX decal depth bias: material '%s' raised to polygon-offset level 1 for mark rendering.\n",
            source->info.name);
    }
    Material &material = result->material;
    material.info.name = result->name.c_str();
    material.info.gameFlags = source->info.gameFlags;
    material.info.sortKey = source->info.sortKey;
    material.info.textureAtlasRowCount = source->info.textureAtlasRowCount;
    material.info.textureAtlasColumnCount = source->info.textureAtlasColumnCount;
    std::fill(std::begin(material.stateBitsEntry), std::end(material.stateBitsEntry), 0xFF);
    if (forModel)
    {
        for (MaterialTechniqueType type = TECHNIQUE_LIT_BEGIN; type < TECHNIQUE_LIT_END; ++type)
            material.stateBitsEntry[type] = result->additionalTechniques[type]
                ? result->stateBitsByTechnique[type] : 0;
        for (MaterialTechniqueType type = TECHNIQUE_DEPTH_PREPASS; type < TECHNIQUE_COUNT; ++type)
            if (result->additionalTechniques[type])
                material.stateBitsEntry[type] = result->stateBitsByTechnique[type];
    }
    else
    {
        material.stateBitsEntry[nativeTechniqueType] = 0;
    }
    material.textureCount = source->textureCount;
    material.constantCount = source->constantCount;
    material.stateBitsCount = result->stateBitsCount;
    material.stateFlags = source->stateFlags;
    material.cameraRegion = source->cameraRegion;
    material.techniqueSet = &result->techniqueSet;
    material.textureTable = result->bindings.empty() ? nullptr : result->bindings.data();
    material.constantTable = result->constants.empty() ? nullptr : result->constants.data();
    material.stateBitsTable = result->states.data();
    if (forModel && source->info.name
        && (std::strstr(source->info.name, "mtl_viewmodel_marine")
            || std::strstr(source->info.name, "mtl_weapon_colt45")))
    {
        for (unsigned i = 0; i < result->bindings.size(); ++i)
        {
            const GfxImage *image = result->bindings[i].u.image;
            Com_Printf(CON_CHANNEL_GFX,
                "T4 DObj material texture: material '%s' slot %u semantic %u image '%s' %ux%u gpu=%p.\n",
                source->info.name, i, static_cast<unsigned>(result->bindings[i].semantic),
                image && image->name ? image->name : "<missing>",
                image ? image->width : 0, image ? image->height : 0,
                image ? static_cast<void *>(image->texture.map) : nullptr);
        }
    }
    Material *created = &result->material;
    s_t4NativeMaterials.push_back(std::move(result));
    Material_DirtySort();
    return created;
}

Material *R_T4Preview_GetFxMaterial(const T4::Material *source, bool forDecal)
{
    return R_T4Preview_GetNativeMaterial(source, forDecal, false);
}

Material *R_T4Preview_GetXModelMaterial(const T4::Material *source)
{
    return R_T4Preview_GetNativeMaterial(source, false, true);
}

GfxLightDef *R_T4Preview_GetLightDef(const T4::GfxLightDef *source)
{
    if (!source || !source->name || !source->attenuation.image || !dx.device || !rgp.whiteImage
        || r_glob.remoteScreenUpdateNesting != 0)
        return nullptr;
    if (const auto found = s_t4NativeLightDefs.find(source); found != s_t4NativeLightDefs.end())
        return &found->second->definition;

    const T4::GfxImage *sourceImage = DB_T4OatResolveImage(source->attenuation.image);
    if (!sourceImage)
        return nullptr;

    auto converted = std::make_unique<T4NativeLightDef>();
    converted->source = source;
    converted->name = source->name;
    T4IwdTextureReader reader;
    PreviewTexture texture{};
    size_t totalTextureBytes = 0;
    HRESULT failure = S_OK;
    R_SyncRenderThread();
    if (CopyTextureSource(sourceImage, reader, totalTextureBytes, texture) != TextureSourceResult::Ready
        || texture.sourceMapType != T4::MAPTYPE_2D || !UploadOneTexture(texture, failure))
    {
        Com_PrintWarning(CON_CHANNEL_GFX,
            "T4 light definition '%s' attenuation image '%s' could not be uploaded; native light fallback will be used.\n",
            source->name, sourceImage->name ? sourceImage->name : "<unnamed>");
        return nullptr;
    }

    converted->texture = texture.gpuTexture;
    converted->attenuationImage = *rgp.whiteImage;
    converted->attenuationImage.texture.map = converted->texture;
    converted->attenuationImage.width = static_cast<uint16_t>(texture.width);
    converted->attenuationImage.height = static_cast<uint16_t>(texture.height);
    converted->attenuationImage.name = sourceImage->name;
    converted->definition.name = converted->name.c_str();
    converted->definition.attenuation.image = &converted->attenuationImage;
    converted->definition.attenuation.samplerState = source->attenuation.samplerState;
    converted->definition.lmapLookupStart = source->lmapLookupStart;

    T4NativeLightDef *result = converted.get();
    s_t4NativeLightDefs.emplace(source, std::move(converted));
    Com_Printf(CON_CHANNEL_GFX,
        "T4 light definition '%s' adapted with original attenuation image '%s' (%ux%u).\n",
        source->name, sourceImage->name ? sourceImage->name : "<unnamed>", texture.width, texture.height);
    return &result->definition;
}

unsigned int R_T4Preview_AppendNativeMaterials(Material **materials, unsigned int count, unsigned int capacity)
{
    if (!DB_IsT4WorldSession()) return count;
    for (const auto &material : s_t4NativeMaterials)
    {
        if (count >= capacity) { Com_PrintError(CON_CHANNEL_GFX, "T4 FX material limit reached.\n"); break; }
        materials[count++] = &material->material;
    }
    return count;
}

static const FxEffectDef *R_T4Preview_ConvertEffect(const T4::FxEffectDef *source)
{
    if (!source || !source->name || !source->elemDefs)
    {
        Com_PrintWarning(CON_CHANNEL_GFX, "T4 FX conversion: missing definition or element array.\n");
        return nullptr;
    }
    const int count = source->elemDefCountLooping + source->elemDefCountOneShot + source->elemDefCountEmission;
    if (source->elemDefCountLooping < 0 || source->elemDefCountOneShot < 0
        || source->elemDefCountEmission < 0 || count <= 0 || count > 128) return nullptr;
    const auto cached = s_t4ConvertedEffects.find(source);
    if (cached != s_t4ConvertedEffects.end()) return cached->second;
    if (std::find(s_t4EffectConversionStack.begin(), s_t4EffectConversionStack.end(), source)
        != s_t4EffectConversionStack.end())
    {
        Com_PrintWarning(CON_CHANNEL_GFX, "T4 FX %s has a cyclic child-effect reference.\n", source->name);
        return nullptr;
    }
    s_t4EffectConversionStack.push_back(source);
    struct ConversionStackGuard
    {
        std::vector<const T4::FxEffectDef *> &stack;
        ~ConversionStackGuard() { stack.pop_back(); }
    } conversionStackGuard{ s_t4EffectConversionStack };
    // Preserve the original elements and sampled animation. T4 windInfluence
    // overlaps IW3 elemType storage, so retain it in a side table for the FX
    // update path instead of copying it into the incompatible IW3 layout.
    bool needsWind = false;
    for (int i = 0; i < count; ++i)
    {
        const auto &elem = source->elemDefs[i];
        const unsigned type = static_cast<uint8_t>(elem.elemType);
        const unsigned visuals = static_cast<uint8_t>(elem.visualCount);
        needsWind |= elem.windInfluence != 0.0f;
        const bool lightType = type == T4::FX_ELEM_TYPE_OMNI_LIGHT
            || type == T4::FX_ELEM_TYPE_SPOT_LIGHT;
        const bool runnerType = type == T4::FX_ELEM_TYPE_RUNNER;
        const bool hasChildEffect = elem.effectOnImpact.handle || elem.effectOnDeath.handle
            || elem.effectEmitted.handle;
        const bool supportedType = type <= T4::FX_ELEM_TYPE_LINE
            || type == T4::FX_ELEM_TYPE_CLOUD || type == T4::FX_ELEM_TYPE_MODEL || type == T4::FX_ELEM_TYPE_OMNI_LIGHT
            || type == T4::FX_ELEM_TYPE_SPOT_LIGHT || type == T4::FX_ELEM_TYPE_DECAL
            || runnerType;
        // Light elements use their sampled color and radius; unlike sprite,
        // cloud, and model elements, the renderer does not dereference a
        // material visual for them. T4 keeps a visual-count marker on these
        // elements but its visuals union is not an IW3 material binding.
        // Some T4 emitter/event elements have no drawn visual at all. They
        // still need to survive conversion when their child-effect reference
        // is what gives them behavior; IW3's update path supports that shape.
        const bool missingVisuals = lightType ? !visuals
            : runnerType ? (!visuals || (visuals > 1 && !elem.visuals.array))
            : type == T4::FX_ELEM_TYPE_DECAL ? (!visuals || !elem.visuals.markArray)
            : visuals == 0 ? !hasChildEffect : (visuals > 1 && !elem.visuals.array);
        if (!supportedType
            || elem.trailDef || missingVisuals
            || (!runnerType && (!elem.velSamples || !elem.visSamples)))
        {
            Com_PrintWarning(CON_CHANNEL_GFX,
                "T4 FX %s element %i unsupported: type=%u wind=%g visuals=%u velocity=%p visualState=%p impact=%p death=%p emitted=%p trail=%p.\n",
                source->name, i, type, elem.windInfluence, visuals, elem.velSamples, elem.visSamples,
                elem.effectOnImpact.handle, elem.effectOnDeath.handle, elem.effectEmitted.handle, elem.trailDef);
            return nullptr;
        }
    }
    auto converted = std::make_unique<T4NativeEffect>();
    converted->elements = std::make_unique<FxElemDef[]>(count);
    converted->windInfluences.reserve(count);
    converted->def.name = source->name;
    converted->def.flags = source->flags;
    converted->def.totalSize = source->totalSize;
    converted->def.msecLoopingLife = source->msecLoopingLife;
    converted->def.elemDefCountLooping = source->elemDefCountLooping;
    converted->def.elemDefCountOneShot = source->elemDefCountOneShot;
    converted->def.elemDefCountEmission = source->elemDefCountEmission;
    converted->def.elemDefs = converted->elements.get();
    static_assert(offsetof(T4::FxElemDef, windInfluence) == offsetof(FxElemDef, elemType));
    static_assert(sizeof(T4::FxElemVelStateSample) == sizeof(FxElemVelStateSample));
    static_assert(sizeof(T4::FxElemVisStateSample) == sizeof(FxElemVisStateSample));
    std::vector<const FxElemDef *> lineElements;
    unsigned int infiniteLoopCounts = 0;
    bool mappedInfiniteLoopLife = false;
    for (int i = 0; i < count; ++i)
    {
        const auto &in = source->elemDefs[i];
        auto &out = converted->elements[i];

        converted->windInfluences.push_back(in.windInfluence);
        std::memcpy(&out, &in, offsetof(FxElemDef, elemType));
        // On AMD64 the pointer fields can share an aligned offset even
        // though T4 inserts windInfluence before the element type.
        out.elemType = static_cast<uint8_t>(in.elemType);
        out.visualCount = static_cast<uint8_t>(in.visualCount);
        out.velIntervalCount = static_cast<uint8_t>(in.velIntervalCount);
        out.visStateIntervalCount = static_cast<uint8_t>(in.visStateIntervalCount);
        std::copy_n(in.collMins, 3, out.collMins);
        std::copy_n(in.collMaxs, 3, out.collMaxs);
        out.emitDist = {in.emitDist.base, in.emitDist.amplitude};
        out.emitDistVariance = {in.emitDistVariance.base, in.emitDistVariance.amplitude};
        out.sortOrder = static_cast<uint8_t>(in.sortOrder);
        out.lightingFrac = static_cast<uint8_t>(in.lightingFrac);
        out.useItemClip = static_cast<uint8_t>(in.useItemClip);
        // IW3 stores an infinite looping-emitter count as INT_MAX. Its FX
        // editor converts a looping element authored with count 0 to that
        // sentinel (see FX_ConvertElemDef); T4's runtime asset keeps the
        // authored zero. Copying it unchanged makes IW3 spawn only the initial
        // particle, which turns sustained effects such as fire into periodic
        // flashes instead of continuous emitters.
        if (i < source->elemDefCountLooping && out.spawn.looping.count == 0)
        {
            out.spawn.looping.count = INT_MAX;
            ++infiniteLoopCounts;
            mappedInfiniteLoopLife = true;
        }
        const unsigned sourceType = static_cast<uint8_t>(in.elemType);
        if (sourceType == T4::FX_ELEM_TYPE_LINE)
        {
            // IW3 tail elements share the sprite update and storage path;
            // the draw path uses the recorded T4 line geometry below.
            out.elemType = FX_ELEM_TYPE_TAIL;
            lineElements.push_back(&out);
        }
        else if (sourceType >= T4::FX_ELEM_TYPE_TRAIL)
        {
            // T4 inserted LINE before TRAIL, shifting later FX types by one.
            // Cloud and decal share the corresponding IW3 runtime layouts.
            out.elemType = static_cast<uint8_t>(sourceType - 1);
        }
        const size_t velCount = static_cast<uint8_t>(in.velIntervalCount) + 1u;
        const size_t visCount = static_cast<uint8_t>(in.visStateIntervalCount) + 1u;
        auto velocity = std::make_unique<FxElemVelStateSample[]>(velCount);
        auto visual = std::make_unique<FxElemVisStateSample[]>(visCount);
        if (in.velSamples)
            std::memcpy(velocity.get(), in.velSamples, velCount * sizeof(FxElemVelStateSample));
        if (in.visSamples)
            std::memcpy(visual.get(), in.visSamples, visCount * sizeof(FxElemVisStateSample));
        out.velSamples = velocity.get(); out.visSamples = visual.get();
        converted->velocities.push_back(std::move(velocity));
        converted->visualStates.push_back(std::move(visual));
        auto convertChildEffect = [&](const char *childName, const char *role) -> const FxEffectDef *
        {
            if (!childName || !*childName) return nullptr;
            // T4's fastfile schema stores FxEffectDefRef as an asset name;
            // the handle member is a runtime union interpretation, not an
            // FxEffectDef pointer in the OAT-loaded source data.
            const T4::FxEffectDef *child = DB_T4OatFindEffect(childName);
            if (!child)
            {
                Com_PrintWarning(CON_CHANNEL_GFX, "T4 FX %s element %i child %s effect '%s' was not found.\n",
                    source->name, i, role, childName);
                return nullptr;
            }
            const FxEffectDef *nativeChild = R_T4Preview_ConvertEffect(child);
            if (!nativeChild)
                Com_PrintWarning(CON_CHANNEL_GFX, "T4 FX %s element %i child %s effect '%s' was not converted.\n",
                    source->name, i, role, childName);
            return nativeChild;
        };
        if (in.effectOnImpact.name)
        {
            out.effectOnImpact.handle = convertChildEffect(in.effectOnImpact.name, "impact");
            if (!out.effectOnImpact.handle) return nullptr;
        }
        if (in.effectOnDeath.name)
        {
            out.effectOnDeath.handle = convertChildEffect(in.effectOnDeath.name, "death");
            if (!out.effectOnDeath.handle) return nullptr;
        }
        if (in.effectEmitted.name)
        {
            out.effectEmitted.handle = convertChildEffect(in.effectEmitted.name, "emitted");
            if (!out.effectEmitted.handle) return nullptr;
        }
        const unsigned visualCount = static_cast<uint8_t>(in.visualCount);
        if (sourceType == T4::FX_ELEM_TYPE_RUNNER)
        {
            if (visualCount == 1)
            {
                out.visuals.instance.effectDef.handle = convertChildEffect(in.visuals.instance.effectDef.name, "runner");
                if (!out.visuals.instance.effectDef.handle) return nullptr;
            }
            else
            {
                auto bindings = std::make_unique<FxElemVisuals[]>(visualCount);
                for (unsigned n = 0; n < visualCount; ++n)
                {
                    bindings[n].effectDef.handle = convertChildEffect(in.visuals.array[n].effectDef.name, "runner");
                    if (!bindings[n].effectDef.handle) return nullptr;
                }
                out.visuals.array = bindings.get();
                converted->visuals.push_back(std::move(bindings));
            }
        }
        else if (sourceType == T4::FX_ELEM_TYPE_MODEL)
        {
            auto convertModel = [&](const T4::XModel *sourceModel) -> XModel *
            {
                if (!sourceModel || !sourceModel->name || !*sourceModel->name)
                {
                    Com_PrintWarning(CON_CHANNEL_GFX, "T4 FX %s element %i has a missing model reference.\n", source->name, i);
                    return nullptr;
                }
                std::string error;
                XModel *model = DB_T4OatAcquireSkeletalXModel(sourceModel->name, error);
                if (!model || !DB_T4OatPrepareSkeletalXModelMaterials(model, error))
                {
                    Com_PrintWarning(CON_CHANNEL_GFX, "T4 FX %s element %i model '%s' could not be converted: %s.\n",
                        source->name, i, sourceModel->name, error.c_str());
                    return nullptr;
                }
                return model;
            };
            if (visualCount == 1)
            {
                out.visuals.instance.model = convertModel(in.visuals.instance.model);
                if (!out.visuals.instance.model) return nullptr;
            }
            else
            {
                auto bindings = std::make_unique<FxElemVisuals[]>(visualCount);
                for (unsigned n = 0; n < visualCount; ++n)
                {
                    bindings[n].model = convertModel(in.visuals.array[n].model);
                    if (!bindings[n].model) return nullptr;
                }
                out.visuals.array = bindings.get();
                converted->visuals.push_back(std::move(bindings));
            }
        }
        else if (sourceType == T4::FX_ELEM_TYPE_OMNI_LIGHT || sourceType == T4::FX_ELEM_TYPE_SPOT_LIGHT)
        {
            // The native IW3 light draw handlers consume only the sampled
            // visual state. Do not reinterpret T4's light visuals union as a
            // Material pointer.
            out.visuals.instance.material = nullptr;
        }
        else if (sourceType == T4::FX_ELEM_TYPE_DECAL)
        {
            auto marks = std::make_unique<FxElemMarkVisuals[]>(visualCount);
            for (unsigned n = 0; n < visualCount; ++n)
            {
                for (unsigned materialIndex = 0; materialIndex < 2; ++materialIndex)
                {
                    const T4::Material *material = in.visuals.markArray[n].materials[materialIndex];
                    marks[n].materials[materialIndex] = material ? R_T4Preview_GetFxMaterial(material, true) : nullptr;
                    if (material && !marks[n].materials[materialIndex])
                    {
                        Com_PrintWarning(CON_CHANNEL_GFX, "T4 FX %s element %i decal material '%s' was not converted.\n",
                            source->name, i, material->info.name ? material->info.name : "<unnamed>");
                        return nullptr;
                    }
                }
            }
            out.visuals.markArray = marks.get();
            converted->markVisuals.push_back(std::move(marks));
        }
        else if (visualCount == 1)
        {
            out.visuals.instance.material = R_T4Preview_GetFxMaterial(in.visuals.instance.material);
            if (source->name && strstr(source->name, "fire"))
                Com_Printf(CON_CHANNEL_GFX, "T4 atlas source effect %s element %d count %u bits %u/%u source %s native %s.\n",
                    source->name, i, unsigned(in.atlas.entryCount), unsigned(in.atlas.colIndexBits), unsigned(in.atlas.rowIndexBits),
                    in.visuals.instance.material && in.visuals.instance.material->info.name ? in.visuals.instance.material->info.name : "<missing>",
                    out.visuals.instance.material ? out.visuals.instance.material->info.name : "<missing>");
            if (!out.visuals.instance.material)
            {
                const auto *material = in.visuals.instance.material;
                Com_PrintWarning(CON_CHANNEL_GFX, "T4 FX %s element %i material '%s' was not converted.\n",
                    source->name, i, material && material->info.name ? material->info.name : "<missing>");
                return nullptr;
            }
        }
        else
        {
            auto bindings = std::make_unique<FxElemVisuals[]>(visualCount);
            for (unsigned n = 0; n < visualCount; ++n)
            {
                bindings[n].material = R_T4Preview_GetFxMaterial(in.visuals.array[n].material);
                if (!bindings[n].material) return nullptr;
            }
            out.visuals.array = bindings.get();
            converted->visuals.push_back(std::move(bindings));
        }
    }
    // WaW uses a zero effect-level looping life for definitions whose looping
    // emitters are unbounded. In the shared IW3 FX runtime, zero means the
    // effect has no pending loop elements and it is stopped immediately after
    // its initial spawn. Preserve the WaW meaning when we already identified
    // its zero-count looping-emitter sentinel above.
    if (mappedInfiniteLoopLife && source->msecLoopingLife == 0)
        converted->def.msecLoopingLife = INT_MAX;
    const FxEffectDef *result = &converted->def;
    if (infiniteLoopCounts)
        Com_Printf(CON_CHANNEL_GFX, "T4 FX %s: mapped %u zero-count looping emitters%s to the IW3 infinite-loop sentinels.\n",
            source->name, infiniteLoopCounts, mappedInfiniteLoopLife && source->msecLoopingLife == 0
                ? " and zero-msec effect loop life" : "");
    if (needsWind)
        for (int i = 0; i < count; ++i)
            if (converted->windInfluences[i] != 0.0f)
                s_t4WindInfluences.emplace(&converted->elements[i], converted->windInfluences[i]);
    s_t4NativeEffects.push_back(std::move(converted));
    s_t4ConvertedEffects.emplace(source, result);
    s_t4LineEffectElements.insert(lineElements.begin(), lineElements.end());
    return result;
}

// Outdoor-aware particle shaders need the original lookup image in
// both multiplayer and co-op, including deferred co-op registration.
static void R_T4Preview_PrepareOutdoorImage()
{
    // Castle's original outdoor map is embedded in its GfxWorld, and is
    // sampled by original outdoor-aware particle shaders.
    const auto *worldView = DB_T4OatGetWorldView();
    const auto *originalOutdoor = worldView && worldView->world ? worldView->world->outdoorImage : nullptr;
    if (!s_t4OutdoorTexture && originalOutdoor && originalOutdoor->texture.loadDef && dx.device && rgp.whiteImage)
    {
        const auto *def = originalOutdoor->texture.loadDef;
        const size_t bytes = static_cast<size_t>(originalOutdoor->width) * originalOutdoor->height;
        if (originalOutdoor->mapType == T4::MAPTYPE_2D && def->format == D3DFMT_L8 && bytes && def->resourceSize >= bytes)
        {
            PreviewTexture tex{};
            tex.width = originalOutdoor->width; tex.height = originalOutdoor->height;
            tex.mipCount = 1; tex.sourceMapType = T4::MAPTYPE_2D; tex.format = D3DFMT_L8;
            const auto *pixels = reinterpret_cast<const uint8_t *>(def->data);
            tex.sourceData.assign(pixels, pixels + bytes);
            HRESULT failure = S_OK;
            R_SyncRenderThread();
            if (UploadOneTexture(tex, failure))
            {
                s_t4OutdoorTexture = tex.gpuTexture;
                s_t4OutdoorImage = *rgp.whiteImage;
                s_t4OutdoorImage.texture.map = s_t4OutdoorTexture;
                s_t4OutdoorImage.width = static_cast<uint16_t>(tex.width);
                s_t4OutdoorImage.height = static_cast<uint16_t>(tex.height);
                s_t4OutdoorImage.name = "$t4_outdoor";
                Com_Printf(CON_CHANNEL_GFX, "T4 original outdoor map uploaded: %ux%u L8.\n", tex.width, tex.height);
            }
            else Com_PrintWarning(CON_CHANNEL_GFX, "T4 original outdoor map upload failed (0x%08X).\n", static_cast<unsigned>(failure));
        }
    }
}

const FxEffectDef *R_T4Preview_GetEffect(const char *effectName)
{
    if (!effectName || !*effectName)
        return nullptr;

    // GSC effect names are indexed before the renderer has finished its load
    // screen. Leave that transient miss retryable so the MP client can replace
    // its placeholder configstring entries once the device is ready.
    if (!R_T4Preview_CanConvertT4Effects())
        return nullptr;

    R_T4Preview_PrepareOutdoorImage();

    if (s_t4FailedEffectConversions.find(effectName) != s_t4FailedEffectConversions.end())
        return nullptr;

    const T4::FxEffectDef *source = DB_T4OatFindEffect(effectName);
    if (!source)
    {
        Com_PrintWarning(CON_CHANNEL_GFX, "T4 FX asset '%s' was not found in the active fastfiles.\n", effectName);
        s_t4FailedEffectConversions.emplace(effectName);
        return nullptr;
    }

    const FxEffectDef *converted = R_T4Preview_ConvertEffect(source);
    if (!converted)
        s_t4FailedEffectConversions.emplace(effectName);
    return converted;
}

bool R_T4Preview_CanConvertT4Effects()
{
    return dx.device != nullptr && r_glob.remoteScreenUpdateNesting == 0;
}

bool R_T4Preview_IsLineEffectElement(const FxElemDef *element)
{
    return element && s_t4LineEffectElements.find(element) != s_t4LineEffectElements.end();
}

float R_T4Preview_GetWindInfluence(const FxElemDef *element)
{
    if (!element || s_t4WindInfluences.empty())
        return 0.0f;
    const auto it = s_t4WindInfluences.find(element);
    return it == s_t4WindInfluences.end() ? 0.0f : it->second;
}

void R_T4Preview_PrepareEffects()
{
    // This is called from fastfile/world loading, which can still be on the
    // remote loading screen. Defer all conversions until the D3D device and
    // renderer state are ready; otherwise transient missing materials become
    // permanently failed effect conversions.
    if (!R_T4Preview_CanConvertT4Effects())
        return;

    const auto preparationStart = std::chrono::steady_clock::now();
    R_T4Preview_PrepareOutdoorImage();
    std::vector<T4OatEffectPlacement> placements;
    std::string error;
    T4OatExplodableBarrelAssets barrelAssets{};
    std::string barrelAssetError;
    s_t4RunningPlacements.clear();
    s_t4LineEffectElements.clear();
    s_t4WindInfluences.clear();
    // Native particles retain pointers into these converted definitions.
    // Retire them while their element and material storage is still alive.
    if (FX_GetSystem(0)->isInitialized)
        for (const auto &effect : s_t4NativeEffects)
            FX_KillEffectDef(0, &effect->def);
    s_t4NativeEffects.clear();
    s_t4ConvertedEffects.clear();
    s_t4FailedEffectConversions.clear();
    s_t4EffectConversionStack.clear();
    s_t4EffectsArmed = false;
    std::fill(std::begin(s_t4BarrelEffects), std::end(s_t4BarrelEffects), nullptr);
    std::fill(std::begin(s_t4BarrelEffectRuntimeStatus), std::end(s_t4BarrelEffectRuntimeStatus), 0);
    s_t4DestroyedBarrelModelName.clear();
    const bool haveBarrelAssets = DB_T4OatGetExplodableBarrelAssets(barrelAssets, barrelAssetError);
    if (haveBarrelAssets)
        s_t4DestroyedBarrelModelName = barrelAssets.destroyedModelName;
    const bool havePlacements = DB_T4OatReadEffectPlacements(placements, error);
    if (!havePlacements)
    {
        Com_PrintWarning(CON_CHANNEL_SYSTEM, "T4 CreateFX scripts unavailable after %.2f ms: %s.\n",
            std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - preparationStart).count(),
            error.c_str());
    }
    for (const auto &placement : placements)
    {
        const auto *effect = R_T4Preview_GetEffect(placement.assetName.c_str());
        if (!effect) continue;
        T4RunningPlacement running{};
        running.source = placement;
        running.def = effect;
        s_t4RunningPlacements.push_back(std::move(running));
    }

    if (haveBarrelAssets)
    {
        for (size_t i = 0; i < std::min<size_t>(3, barrelAssets.effectNames.size()); ++i)
        {
            const std::string &effectName = barrelAssets.effectNames[i];
            s_t4BarrelEffects[i] = R_T4Preview_GetEffect(effectName.c_str());
            Com_Printf(CON_CHANNEL_GFX, "T4 barrel FX role %u '%s': %s.\n",
                static_cast<unsigned>(i + 1), effectName.c_str(), s_t4BarrelEffects[i] ? "original effect converted" : "original effect conversion failed");
        }
        if (barrelAssets.effectNames.size() < 3)
            Com_PrintWarning(CON_CHANNEL_GFX, "T4 barrel FX bridge found %zu of 3 original barrel effects.\n", barrelAssets.effectNames.size());
    }
    else
    {
        Com_PrintWarning(CON_CHANNEL_GFX, "T4 barrel FX preparation unavailable: %s.\n", barrelAssetError.c_str());
    }
    if (havePlacements)
        Com_Printf(CON_CHANNEL_SYSTEM, "T4 CreateFX prepared %zu of %zu original placements in %.2f ms; %zu require unsupported features or materials.\n",
            s_t4RunningPlacements.size(), placements.size(),
            std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - preparationStart).count(),
            placements.size() - s_t4RunningPlacements.size());
    LogT4IwdArchiveIndexCounters("effect preparation");
}

const GfxImage *R_T4Preview_GetOutdoorImage()
{
    return s_t4OutdoorTexture ? &s_t4OutdoorImage : nullptr;
}

const float (*R_T4Preview_GetOutdoorLookupMatrix())[4]
{
    const auto *view = DB_T4OatGetWorldView();
    return view && view->world ? view->world->outdoorLookupMatrix : nullptr;
}

const char *R_T4Preview_GetDestroyedBarrelModelName()
{
    if (!DB_IsT4WorldWithIW3Gameplay() || s_t4DestroyedBarrelModelName.empty()) return nullptr;
    return s_t4DestroyedBarrelModelName.c_str();
}

void R_T4Preview_StartEffects(int localClientNum)
{
    if (!DB_IsT4WorldSession()) return;
    for (const auto &effect : s_t4NativeEffects)
        FX_KillEffectDef(localClientNum, &effect->def);
    for (auto &placement : s_t4RunningPlacements)
    {
        placement.started = false;
        placement.effect = nullptr;
    }
    s_t4EffectsInstantiated = 0;
    s_t4NextEffectsReport = 0;
    Material_DirtySort();
    s_t4EffectsArmed = true;
}

void R_T4Preview_TriggerExploder(int localClientNum, int time, int signedId)
{
    if (!s_t4EffectsArmed || !DB_IsT4CoopSession() || signedId == 0 || signedId == INT_MIN)
        return;
    const int id = std::abs(signedId);
    for (auto &placement : s_t4RunningPlacements)
    {
        if (placement.source.exploderId != id)
            continue;
        if (placement.effect)
        {
            auto *system = FX_GetSystem(localClientNum);
            FX_StopEffect(system, placement.effect);
            FX_DelRefToEffect(system, placement.effect);
            placement.effect = nullptr;
        }
        placement.started = signedId > 0;
        if (placement.started)
            placement.nextTime = time + static_cast<int>(std::clamp(placement.source.delay, 0.0f, 3600.0f) * 1000.0f);
    }
}

void R_T4Preview_UpdateEffects(int localClientNum, int time)
{
    if (!s_t4EffectsArmed || !DB_IsT4WorldSession()) return;
    for (auto &placement : s_t4RunningPlacements)
    {
        if (placement.source.exploderId)
        {
            if (!placement.started || time < placement.nextTime)
                continue;
            placement.started = false;
            float axis[3][3];
            AnglesToAxis(placement.source.angles, axis);
            placement.effect = FX_SpawnOrientedEffect(localClientNum, placement.def,
                placement.nextTime, placement.source.origin, axis, ENTITYNUM_NONE);
            if (placement.effect)
                ++s_t4EffectsInstantiated;
            continue;
        }
        if (!placement.started)
        {
            if (placement.source.loop)
            {
                float axis[3][3];
                AnglesToAxis(placement.source.angles, axis);
                placement.effect = FX_SpawnOrientedEffect(localClientNum, placement.def, time, placement.source.origin, axis, ENTITYNUM_NONE);
                if (!placement.effect) continue;
                ++s_t4EffectsInstantiated;
                placement.nextTime = time + std::max(1, static_cast<int>(placement.source.delay * 1000.0f));
            }
            else
                placement.nextTime = time + static_cast<int>(std::max(0.0f, placement.source.delay) * 1000.0f);
            placement.started = true;
        }
        if (time < placement.nextTime) continue;
        if (placement.source.loop)
        {
            const int period = std::max(1, static_cast<int>(placement.source.delay * 1000.0f));
            while (time >= placement.nextTime)
            {
                FX_RetriggerEffect(localClientNum, placement.effect, placement.nextTime);
                placement.nextTime += period;
            }
        }
        else
        {
            float axis[3][3];
            AnglesToAxis(placement.source.angles, axis);
            const int begin = time + (placement.source.delay < 0.0f ? static_cast<int>(placement.source.delay * 1000.0f) : 0);
            FxEffect *effect = FX_SpawnOrientedEffect(localClientNum, placement.def, begin, placement.source.origin, axis, ENTITYNUM_NONE);
            if (effect)
            {
                ++s_t4EffectsInstantiated;
                FX_DelRefToEffect(FX_GetSystem(localClientNum), effect);
            }
            placement.nextTime = INT_MAX;
        }
    }
    if (time >= s_t4NextEffectsReport)
    {
        FxSystem *system = FX_GetSystem(localClientNum);
        unsigned active = 0, activeParticles = 0;
        FX_BeginIteratingOverEffects_Cooperative(system);
        for (int index = system->firstActiveEffect; index != system->firstNewEffect; ++index)
        {
            const FxEffect *effect = FX_EffectFromHandle(system, system->allEffectHandles[index & 0x3ff]);
            if (!(static_cast<uint16_t>(effect->status))) continue;
            for (const auto &definition : s_t4NativeEffects)
                if (effect->def == &definition->def)
                {
                    ++active;
                    unsigned elementCounts[32]{};

                    for (unsigned elemClass = 0; elemClass < 3; ++elemClass)
                        for (uint16_t handle = effect->firstElemHandle[elemClass]; handle != 0xffff; )
                        {
                            const auto *elem = FX_PoolFromHandle_Generic<FxElem, 2048>(system->elems, handle);
                            if (elem->item.msecBegin <= system->msecNow)
                            {
                                ++activeParticles;
                                if (elem->item.defIndex < 32) ++elementCounts[elem->item.defIndex];

                            }
                            handle = elem->item.nextElemHandleInEffect;
                        }
                    if (effect->def->name && strstr(effect->def->name, "fx_static_fire_sm_ndlight"))
                        Com_Printf(CON_CHANNEL_GFX, "T4 barrel particles origin %g %g %g time %d effectBegin %d counts %u %u %u %u %u %u %u %u %u.\n",
                            effect->frameAtSpawn.origin[0], effect->frameAtSpawn.origin[1], effect->frameAtSpawn.origin[2],
                            system->msecNow, effect->msecBegin, elementCounts[0], elementCounts[1], elementCounts[2],
                            elementCounts[3], elementCounts[4], elementCounts[5], elementCounts[6], elementCounts[7], elementCounts[8]);
                    break;
                }
        }
        if (!InterlockedDecrement(&system->iteratorCount) && system->needsGarbageCollection)
            FX_RunGarbageCollection(system);
        Com_Printf(CON_CHANNEL_SYSTEM, "T4 CreateFX runtime: %u instantiated, %u active native effects, %u live particles, %zu supported placements.\n",
            s_t4EffectsInstantiated, active, activeParticles, s_t4RunningPlacements.size());

        s_t4NextEffectsReport = time + 10000;
    }
}

void R_T4Preview_BeginDynamicModels()
{
    std::lock_guard<std::mutex> lock(s_dynamicModelMutex);
    s_dynamicModelRequests.clear();
    s_dynamicBrushModelRequests.clear();
}

bool R_T4Preview_QueueDynamicModel(const char *modelName, const float origin[3], const float angles[3])
{
    if (!modelName || !*modelName || !origin || !angles) return false;
    float axis[3][3];
    AnglesToAxis(angles, axis);
    return R_T4Preview_QueueDynamicModelAxis(modelName, origin, axis);
}

bool R_T4Preview_QueueDynamicModelAxis(const char *modelName, const float origin[3], const float orientationAxis[3][3])
{
    if (!modelName || !*modelName || !origin || !orientationAxis || !DB_IsT4WorldSession()) return false;
    std::shared_ptr<PreviewWorld> world;
    {
        std::lock_guard<std::mutex> lock(s_payloadMutex);
        world = s_pendingWorld;
    }
    if (!world)
        return false;
    const auto modelIndex = world->staticModelIndicesByName.find(modelName);
    if (modelIndex == world->staticModelIndicesByName.end()) return false;
    DynamicModelRequest request{};
    request.modelIndex = modelIndex->second;
    for (int axis = 0; axis < 3; ++axis)
    {
        if (!std::isfinite(origin[axis])) return false;
        request.origin[axis] = origin[axis];
        for (int basis = 0; basis < 3; ++basis)
        {
            if (!std::isfinite(orientationAxis[axis][basis])) return false;
            request.axis[axis][basis] = orientationAxis[axis][basis];
        }
    }
    request.hasAxis = true;
    std::lock_guard<std::mutex> lock(s_dynamicModelMutex);
    s_dynamicModelRequests.push_back(std::move(request));
    return true;
}

bool R_T4Preview_QueueDynamicBrushModel(uint32_t modelIndex, const float origin[3], const float orientationAxis[3][3])
{
    if (!origin || !orientationAxis || !DB_IsT4WorldSession())
        return false;
    const T4OatGfxWorldView *worldView = DB_T4OatGetWorldView();
    if (!worldView || !worldView->world || !worldView->world->models || modelIndex >= static_cast<uint32_t>(worldView->world->modelCount))
        return false;
    const T4::GfxBrushModel &model = worldView->world->models[modelIndex];
    if (!model.surfaceCount || static_cast<uint64_t>(model.startSurfIndex) + model.surfaceCount > worldView->surfaceCount)
        return false;

    DynamicBrushModelRequest request{};
    request.modelIndex = modelIndex;
    for (int axis = 0; axis < 3; ++axis)
    {
        if (!std::isfinite(origin[axis]))
            return false;
        request.origin[axis] = origin[axis];
        for (int basis = 0; basis < 3; ++basis)
        {
            if (!std::isfinite(orientationAxis[axis][basis]))
                return false;
            request.axis[axis][basis] = orientationAxis[axis][basis];
        }
    }
    std::lock_guard<std::mutex> lock(s_dynamicModelMutex);
    if (s_dynamicBrushModelRequests.size() >= 512)
        return false;
    s_dynamicBrushModelRequests.push_back(std::move(request));
    return true;
}

bool R_T4Preview_PlayBarrelEffect(int localClientNum, unsigned int effectRole, const float origin[3], const float angles[3], int time)
{
    if (!DB_IsT4WorldWithIW3Gameplay() || effectRole < 1 || effectRole > 3 || !origin || !angles) return false;
    const FxEffectDef *definition = s_t4BarrelEffects[effectRole - 1];
    uint8_t &reported = s_t4BarrelEffectRuntimeStatus[effectRole - 1];
    if (!definition)
    {
        if (!reported)
        {
            Com_PrintWarning(CON_CHANNEL_GFX, "T4 barrel FX role %u has no converted original definition.\n", effectRole);
            reported = 1;
        }
        return false;
    }
    float axis[3][3];
    AnglesToAxis(angles, axis);
    FxEffect *effect = FX_SpawnOrientedEffect(localClientNum, definition, time, origin, axis, ENTITYNUM_NONE);
    if (!effect)
    {
        if (reported != 1)
        {
            Com_PrintWarning(CON_CHANNEL_GFX, "T4 barrel FX role %u converted but FX_SpawnOrientedEffect rejected it.\n", effectRole);
            reported = 1;
        }
        return false;
    }
    FX_DelRefToEffect(FX_GetSystem(localClientNum), effect);
    if (reported != 2)
    {
        Com_Printf(CON_CHANNEL_GFX, "T4 barrel FX role %u spawned the original converted effect.\n", effectRole);
        reported = 2;
    }
    return true;
}

struct NativeT4Alias
{
    snd_alias_list_t list{};
    bool isMusic = false;
    std::vector<snd_alias_t> aliases;
    // Barrel one-shot aliases keep their per-alias file records; ordinary
    // campaign sound aliases use s_t4SharedSoundFiles for blend identity.
    std::vector<SoundFile> files;
    std::vector<SndCurve> curves;
    std::vector<std::string> secondaryNames;
    std::vector<std::unique_ptr<char[]>> strings;
};
struct NativeT4SoundCurve
{
    std::string name;
    SndCurve curve{};
};
static std::unordered_map<std::string, std::unique_ptr<NativeT4Alias>> s_t4SoundAliases;
// T4 aliases may reference distinct disk32 SoundFile records that name and
// contain the same retail sample. IW3 blend validation compares SoundFile*
// identity, so keep one stable native wrapper per source path and byte stream.
static std::unordered_map<std::string, std::unique_ptr<SoundFile>> s_t4SharedSoundFiles;
// Likewise, shellshock aliases that reference the same T4 curve index must
// share one native curve object: IW3's blend validator compares pointer identity.
static std::unordered_map<std::string, std::unique_ptr<NativeT4SoundCurve>>
    s_t4SharedSoundCurves;
static std::string s_t4UiMusicAliasName;
static SndT4Bus s_t4SoundBuses[64];
static const T4::SndDriverGlobals *s_t4SoundDriver;
static std::unordered_map<const char *, SndT4AliasPolicy> s_t4SoundAliasPolicies;

const SndT4Bus &R_T4Preview_GetSoundBus(unsigned int flags)
{
    return s_t4SoundBuses[(flags >> SND_ALIAS_T4_BUS_SHIFT) & 63];
}

const SndT4AliasPolicy *R_T4Preview_GetSoundAliasPolicy(const char *aliasName)
{
    const auto it = s_t4SoundAliasPolicies.find(aliasName);
    return it == s_t4SoundAliasPolicies.end() ? nullptr : &it->second;
}

static void R_T4Preview_SetSoundAliasPolicy(const snd_alias_t &alias, const T4::snd_alias_t &source)
{
    // PC playback reads the counts at 0x98/0xA0 and the policies at
    // 0x9C/0xA4. The legacy OAT labels for the first two words differ.
    s_t4SoundAliasPolicies.emplace(alias.aliasName, SndT4AliasPolicy{
        source.minPriority, source.maxPriority, source.minPriorityThreshold,
        source.maxPriorityThreshold, static_cast<unsigned int>(source.limitType),
        source.gap5, source.entityLimitCount, source.gap6 });
}

static unsigned int R_T4Preview_ConvertSoundFlags(
    unsigned int flags, unsigned int nativeType, unsigned int channel,
    unsigned int busIndex, const T4::snd_bus_info_t &bus)
{
    unsigned int nativeFlags = (flags & 0x3F) | (nativeType << 6) | (channel << 8)
        | SND_ALIAS_T4_BUS | (busIndex << SND_ALIAS_T4_BUS_SHIFT)
        | (((flags >> 15) & 127) << SND_ALIAS_T4_PRIORITY_SHIFT);
    if (bus.restricted)
        nativeFlags |= SND_ALIAS_T4_RESTRICTED;
    if (flags & (1u << 6))
        nativeFlags |= SND_ALIAS_T4_SPATIAL;
    return nativeFlags;
}

static std::string R_T4Preview_GetSoundFileIdentity(const char *name, const void *data, size_t size)
{
    uint64_t hash = 14695981039346656037ull;
    const auto *bytes = static_cast<const uint8_t *>(data);
    for (size_t i = 0; i < size; ++i)
    {
        hash ^= bytes[i];
        hash *= 1099511628211ull;
    }
    std::string identity = name ? name : "";
    std::transform(identity.begin(), identity.end(), identity.begin(),
        [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    identity.push_back('#');
    identity += std::to_string(size);
    identity.push_back(':');
    identity += std::to_string(hash);
    return identity;
}

static int R_T4Preview_GetNativeSoundChannel(const char *t4BusName, unsigned int t4Flags)
{
    if (!t4BusName || !*t4BusName)
        return SND_PLAYBACKID_NOTPLAYED;

    const char *nativeChannelName = t4BusName;
    if (!I_stricmp(t4BusName, "pis_1st"))
        nativeChannelName = "weapon2d";
    else if (!I_stricmp(t4BusName, "pis_3rd") || !I_stricmp(t4BusName, "smg_3rd"))
        nativeChannelName = "weapon";
    else if (!I_stricmp(t4BusName, "ambience"))
    {
        // T4 uses one bus for both positional emitters and background beds.
        // Its playback dispatcher tests alias flag bit 6 for spatial sound.
        constexpr unsigned int t4SpatialFlag = 1u << 6;
        nativeChannelName = (t4Flags & t4SpatialFlag) ? "auto2" : "ambient";
    }
    else if (!I_stricmp(t4BusName, "character"))
        nativeChannelName = "body";
    else if (!I_stricmp(t4BusName, "full_vol") || !I_stricmp(t4BusName, "ui"))
        nativeChannelName = "local";
    else if (!I_stricmp(t4BusName, "explosion"))
        nativeChannelName = "auto";
    else if (!I_stricmp(t4BusName, "projectile"))
        // IW3 routes its corresponding bullet-impact aliases to this 3D
        // channel. Keep the original T4 samples and attenuation curves.
        nativeChannelName = "bulletimpact";

    const int channel = SND_GetEntChannelFromName(nativeChannelName);
    if (channel >= 0)
        return channel;
    // This channel only supplies legacy gain controls. T4 alias flags and
    // driver globals supply spatial class, capacity and replacement policy.
    return SND_GetEntChannelFromName((t4Flags & (1u << 6)) ? "auto2" : "local");
}

static void R_T4Preview_InitSoundBuses(const T4::SndDriverGlobals *driver)
{
    if (DB_IsT4WorldSession())
    {
        // WaW PC MP keeps 16 sample voices for non-spatial playback, 44 for
        // spatial playback, and 10 stream records (60 total samples + 10 streams).
        g_snd.max_2D_channels = 16;
        g_snd.max_3D_channels = 44;
        g_snd.max_stream_channels = 10;
    }
    else
    {
        g_snd.max_2D_channels = 8;
        g_snd.max_3D_channels = 32;
        g_snd.max_stream_channels = 13;
    }
    g_snd.first_stream_channel = g_snd.max_2D_channels + g_snd.max_3D_channels;

    if (s_t4SoundDriver == driver)
        return;
    s_t4SoundDriver = driver;
    if (DB_IsT4WorldSession())
        Com_Printf(CON_CHANNEL_SOUND, "T4 native voice pool: 2D [0,%d), spatial [%d,%d), streams [%d,%d).\n",
            g_snd.max_2D_channels, g_snd.max_2D_channels,
            g_snd.max_2D_channels + g_snd.max_3D_channels,
            g_snd.first_stream_channel, g_snd.first_stream_channel + g_snd.max_stream_channels);
    for (unsigned int i = 0; i < std::size(s_t4SoundBuses); ++i)
    {
        const auto &bus = driver->buses[i];
        s_t4SoundBuses[i] = { bus.volumeMod, bus.maxVoices, bus.voiceLimitType,
            bus.pausable != 0, bus.stopOnDeath != 0 };
        if (bus.name[0])
            Com_Printf(CON_CHANNEL_SOUND,
                "T4 sound bus %u '%s': gain %.4f capacity %d limit %d restricted %d pause %d stopOnDeath %d\n",
                i, bus.name, bus.volumeMod, bus.maxVoices, bus.voiceLimitType,
                bus.restricted, bus.pausable, bus.stopOnDeath);
    }
}

static const char *T4CopySoundString(NativeT4Alias &storage, const char *value)
{
    if (!value) return nullptr;
    const size_t length = std::strlen(value);
    auto copy = std::make_unique<char[]>(length + 1);
    std::memcpy(copy.get(), value, length + 1);
    const char *result = copy.get();
    storage.strings.push_back(std::move(copy));
    return result;
}

static snd_alias_list_t *R_T4Preview_GetNativeSoundAlias(const char *aliasName)
{
    if (!aliasName || !*aliasName || (!DB_IsT4WorldSession() && !DB_T4OatFrontendLoaded()))
        return nullptr;

    auto &aliases = s_t4SoundAliases;
    if (const auto cached = aliases.find(aliasName); cached != aliases.end())
        return cached->second ? &cached->second->list : nullptr;

    const T4::snd_alias_list_t *source = DB_T4OatFindSoundAlias(aliasName);
    if (!source || !source->aliasName || !source->head || source->count <= 0 || source->count > 256)
        return nullptr;

    const T4::SndDriverGlobals *driver = DB_T4OatGetSoundDriverGlobals();
    if (!driver)
    {
        Com_PrintWarning(CON_CHANNEL_SOUND,
                "T4 sound alias '%s' has no loaded sound-driver globals.\n", aliasName);
        return nullptr;
    }
    R_T4Preview_InitSoundBuses(driver);

    auto native = std::make_unique<NativeT4Alias>();
    native->aliases.reserve(source->count);
    native->secondaryNames.reserve(source->count);

    for (int index = 0; index < source->count; ++index)
    {
        const T4::snd_alias_t &input = source->head[index];
        const unsigned int busIndex = (static_cast<unsigned int>(input.flags) >> 22) & 63;
        const char *busName = driver->buses[busIndex].name;
        const int channel = R_T4Preview_GetNativeSoundChannel(busName, input.flags);
        if (channel < 0)
        {
            Com_PrintWarning(CON_CHANNEL_SOUND,
                    "T4 sound alias '%s' entry %d uses unsupported bus '%s'.\n",
                aliasName, index, busName ? busName : "<unnamed>");
            continue;
        }
        if (busName && !I_stricmp(busName, "music"))
            native->isMusic = true;

        unsigned int nativeType = SAT_LOADED;
        const void *waveData = nullptr;
        int waveSize = 0;
        std::vector<uint8_t> streamedBytes;
        const char *waveName = input.aliasName ? input.aliasName : source->aliasName;
        if (input.soundFile && input.soundFile->type == T4::SAT_LOADED && input.soundFile->u.loadSnd)
        {
            waveData = input.soundFile->u.loadSnd->sound.data;
            waveSize = input.soundFile->u.loadSnd->sound.data_size;
            if (input.soundFile->u.loadSnd->name) waveName = input.soundFile->u.loadSnd->name;
        }
        else if (input.soundFile && (input.soundFile->type == T4::SAT_STREAMED
            || input.soundFile->type == T4::SAT_PRIMED))
        {
            // A primed asset embeds the lead-in for a stream. Decode the
            // complete retail file so speech and its duration stay intact.
            const T4::StreamFileName &filename = input.soundFile->u.streamSnd.filename;
            if (!filename.name || !*filename.name)
            {
                Com_PrintWarning(CON_CHANNEL_SOUND,
                    "T4 sound alias '%s' entry %d has no streamed filename.\n", aliasName, index);
                continue;
            }
            T4IwdTextureReader iwdReader;
            if (!iwdReader.ReadStreamedSound(filename.dir, filename.name, streamedBytes))
            {
                Com_PrintWarning(CON_CHANNEL_SOUND,
                    "T4 streamed sound alias '%s' entry %d could not read '%s\\%s' from the original WaW IWDs.\n",
                    aliasName, index, filename.dir ? filename.dir : "", filename.name);
                continue;
            }
            waveData = streamedBytes.data();
            waveSize = static_cast<int>(std::min<size_t>(streamedBytes.size(), INT_MAX));
            waveName = filename.name;
            Com_Printf(CON_CHANNEL_SOUND,
                    "T4 streamed sound alias '%s' loaded %d original bytes from WaW IWD audio '%s\\%s'.\n",
                aliasName, waveSize, filename.dir ? filename.dir : "", filename.name);
        }
        else
        {
            Com_PrintWarning(CON_CHANNEL_SOUND,
                "T4 sound alias '%s' entry %d uses unsupported sound type %u.\n",
                aliasName, index, input.soundFile ? input.soundFile->type : 0);
            continue;
        }

        SoundFile *nativeFile = nullptr;
        if (nativeType == SAT_LOADED)
        {
            if (!waveData || waveSize <= 0)
            {
                Com_PrintWarning(CON_CHANNEL_SOUND,
                    "T4 sound alias '%s' entry %d has no decoded audio data.\n", aliasName, index);
                continue;
            }
            const std::string identity = R_T4Preview_GetSoundFileIdentity(waveName, waveData,
                static_cast<size_t>(waveSize));
            auto shared = s_t4SharedSoundFiles.find(identity);
            const bool reusedSoundFile = shared != s_t4SharedSoundFiles.end();
            if (reusedSoundFile)
                nativeFile = shared->second.get();
            else
            {
                LoadedSound *loaded = SND_LoadT4SoundBuffer(waveData, static_cast<uint32_t>(waveSize),
                    T4CopySoundString(*native, waveName ? waveName : aliasName));
                if (!loaded)
                {
                    Com_PrintWarning(CON_CHANNEL_SOUND,
                        "T4 sound alias '%s' entry %d could not decode its original audio data.\n", aliasName, index);
                    continue;
                }
                auto file = std::make_unique<SoundFile>();
                std::memset(file.get(), 0, sizeof(*file));
                file->type = SAT_LOADED;
                file->exists = 1;
                file->u.loadSnd = loaded;
                nativeFile = file.get();
                s_t4SharedSoundFiles.emplace(identity, std::move(file));
            }
            if (!I_stricmp(aliasName, "player_shellshock_loop")
                || !I_stricmp(aliasName, "player_shellshock_silent"))
            {
                Com_Printf(CON_CHANNEL_SOUND,
                    "T4 shellshock sound identity: alias=%s source=%s sharedFile=%u.\n",
                    aliasName, waveName ? waveName : "<unnamed>", reusedSoundFile ? 1u : 0u);
            }
        }

        snd_alias_t alias{};
        alias.aliasName = T4CopySoundString(*native, input.aliasName ? input.aliasName : source->aliasName);
        alias.subtitle = T4CopySoundString(*native, input.subtitle);
        alias.secondaryAliasName = T4CopySoundString(*native, input.secondaryAliasName);
        alias.chainAliasName = T4CopySoundString(*native, input.chainAliasName);
        alias.soundFile = nativeFile;
        alias.sequence = static_cast<int>(input.sequence);
        alias.volMin = input.volMin;
        alias.volMax = input.volMax;
        alias.pitchMin = input.pitchMin;
        alias.pitchMax = input.pitchMax;
        alias.distMin = input.distMin;
        alias.distMax = input.distMax;
        alias.flags = R_T4Preview_ConvertSoundFlags(input.flags, nativeType, channel, busIndex, driver->buses[busIndex]);
        alias.slavePercentage = input.slavePercentage;
        alias.probability = input.probability;
        alias.lfePercentage = input.lfePercentage;
        alias.centerPercentage = input.centerPercentage;
        alias.startDelay = static_cast<int>(std::min<unsigned int>(input.startDelay, INT_MAX));
        alias.envelopMin = input.envelopMin;
        alias.envelopMax = input.envelopMax;
        alias.envelopPercentage = input.envelopPercentage;
        alias.speakerMap = &g_sa.speakerMaps[0].speakerMap;

        const bool validCurve = input.volumeFalloffCurve < 32
            && driver->curves[input.volumeFalloffCurve].pointCount >= 2
            && driver->curves[input.volumeFalloffCurve].pointCount <= 8;
        if (validCurve)
        {
            const auto &sourceCurve = driver->curves[input.volumeFalloffCurve];
            const std::string curveKey = std::to_string(input.volumeFalloffCurve)
                + ":" + (sourceCurve.name ? sourceCurve.name : "");
            auto sharedCurve = s_t4SharedSoundCurves.find(curveKey);
            if (sharedCurve == s_t4SharedSoundCurves.end())
            {
                auto curve = std::make_unique<NativeT4SoundCurve>();
                curve->name = sourceCurve.name ? sourceCurve.name : curveKey;
                curve->curve.filename = curve->name.c_str();
                curve->curve.knotCount = sourceCurve.pointCount;
                std::memcpy(
                    curve->curve.knots,
                    sourceCurve.points,
                    sizeof(curve->curve.knots));
                sharedCurve = s_t4SharedSoundCurves.emplace(
                    curveKey,
                    std::move(curve)).first;
            }
            alias.volumeFalloffCurve = &sharedCurve->second->curve;
        }
        else
            alias.volumeFalloffCurve = &g_sa.volumeFalloffCurves[0];

        native->secondaryNames.emplace_back(input.secondaryAliasName ? input.secondaryAliasName : "");
        R_T4Preview_SetSoundAliasPolicy(alias, input);
        native->aliases.push_back(alias);

    }

    if (native->aliases.empty())
    {
        Com_PrintWarning(CON_CHANNEL_SOUND, "T4 sound alias '%s' has no playable original entries.\n", aliasName);
        aliases.emplace(aliasName, nullptr);
        return nullptr;
    }

    native->list.aliasName = T4CopySoundString(*native, source->aliasName);
    native->list.head = native->aliases.data();
    native->list.count = static_cast<int>(native->aliases.size());
    Com_Printf(CON_CHANNEL_SOUND,
        "T4 sound alias '%s' adapted from %d original entry/entries.\n",
        aliasName, native->list.count);
    NativeT4Alias *result = native.get();
    aliases.emplace(aliasName, std::move(native));
    return &result->list;
}

void R_T4Preview_ClearSoundAliases()
{
    // Called only after the sound engine stops its channels and before hunk reset.
    s_t4SoundAliasPolicies.clear();
    s_t4SoundAliases.clear();
    std::fill(std::begin(s_t4SoundBuses), std::end(s_t4SoundBuses), SndT4Bus{});
    s_t4SoundDriver = nullptr;
    s_t4SharedSoundFiles.clear();
    s_t4SharedSoundCurves.clear();
    s_t4UiMusicAliasName.clear();
    g_snd.max_2D_channels = 8;
    g_snd.max_3D_channels = 32;
    g_snd.max_stream_channels = 13;
    g_snd.first_stream_channel = g_snd.max_2D_channels + g_snd.max_3D_channels;
}

bool R_T4Preview_PlayUiSoundAlias(unsigned int localClientNum, const char *aliasName)
{
    if (!aliasName || !*aliasName || !DB_T4OatFrontendLoaded())
        return false;
    const T4::snd_alias_list_t *source = DB_T4OatFindSoundAlias(aliasName);
    if (!source)
        return false;

    snd_alias_list_t *list = R_T4Preview_GetNativeSoundAlias(aliasName);
    if (!list)
        return true;
    snd_alias_t *alias = Com_PickSoundAliasFromList(list);
    if (!alias)
        return true;

    const auto cached = s_t4SoundAliases.find(aliasName);
    const bool isMenuMusic = cached != s_t4SoundAliases.end() && cached->second && cached->second->isMusic;
    if (isMenuMusic)
    {
        if (s_t4UiMusicAliasName == aliasName)
        {
            // T4 menu music is a looped local alias. The sound engine stops
            // loop aliases that were not submitted during the current audio
            // frame, so re-submit the current track to continue its channel.
            SND_PlayLocalSoundAlias(localClientNum, alias, SASYS_UI);
            return true;
        }
        SND_StopMusic(0);
        const int musicChannel = SND_GetEntChannelFromName("music");
        if (musicChannel >= 0)
        {
            // CoD4 starts its frontend track as a local alias on the music
            // entity channel, so stopping only the dedicated background
            // stream leaves that track playing underneath WaW's music.
            SND_StopEntityChannel(SndEntHandle(0), musicChannel);
            Com_Printf(CON_CHANNEL_SOUND,
                "Stopped the previous frontend track on local music channel %d.\n", musicChannel);
        }
        else
            Com_PrintWarning(CON_CHANNEL_SOUND,
                "Could not resolve the local music channel while switching to World at War menu music.\n");
        SND_StopSounds(static_cast<snd_stopsounds_arg_t>(SND_STOP_STREAMED | SND_KEEP_CHANNEL_VOLUMES));
        Com_Printf(CON_CHANNEL_SOUND, "Starting original World at War menu music alias '%s'.\n", aliasName);
    }

    const int playbackId = SND_PlayLocalSoundAlias(localClientNum, alias, SASYS_UI);
    if (isMenuMusic)
    {
        s_t4UiMusicAliasName = aliasName;
        if (playbackId == SND_PLAYBACKID_NOTPLAYED)
            Com_PrintWarning(CON_CHANNEL_SOUND,
                "World at War menu music alias '%s' was resolved but could not start playback.\n", aliasName);
        else
            Com_Printf(CON_CHANNEL_SOUND,
                "World at War menu music alias '%s' started on playback %d.\n", aliasName, playbackId);
    }
    return true;
}

snd_alias_list_t *R_T4Preview_GetUiSoundAliasList(const char *aliasName)
{
    return R_T4Preview_GetNativeSoundAlias(aliasName);
}

snd_alias_list_t *R_T4Preview_GetSoundAliasList(const char *aliasName)
{
    return R_T4Preview_GetNativeSoundAlias(aliasName);
}

void R_T4Preview_RestartUiMusicAfterRendererRestart()
{
    if (!DB_T4OatFrontendLoaded())
        return;

    // vid_restart stops all active sound channels. Invalidate the remembered
    // alias so the normal WaW UI adapter starts the theme on the fresh sound
    // state rather than treating the stopped track as still active.
    s_t4UiMusicAliasName.clear();
    if (!R_T4Preview_PlayUiSoundAlias(0, "music_mainmenu"))
        Com_PrintWarning(CON_CHANNEL_SOUND,
            "Could not resume World at War menu music after the renderer restart.\n");
}

void R_T4Preview_RefreshUiMusic()
{
    if (!DB_T4OatFrontendLoaded() || s_t4UiMusicAliasName.empty())
        return;

    R_T4Preview_PlayUiSoundAlias(0, s_t4UiMusicAliasName.c_str());
}

void R_T4Preview_PlayBarrelSound(unsigned int effectRole, int barrelEntityNum, const float origin[3])
{
    if (!DB_IsT4WorldWithIW3Gameplay() || !origin || (effectRole != 1 && effectRole != 3)) return;
    auto &aliases = s_t4SoundAliases;
    const T4::SndDriverGlobals *driver = DB_T4OatGetSoundDriverGlobals();
    if (driver)
        R_T4Preview_InitSoundBuses(driver);

    auto copyString = [](NativeT4Alias &storage, const char *value) -> const char *
    {
        if (!value) return nullptr;
        const size_t length = std::strlen(value);
        auto copy = std::make_unique<char[]>(length + 1);
        std::memcpy(copy.get(), value, length + 1);
        const char *result = copy.get();
        storage.strings.push_back(std::move(copy));
        return result;
    };
    auto getAlias = [&](const std::string &name) -> snd_alias_list_t *
    {
        if (name.empty()) return nullptr;
        const auto cached = aliases.find(name);
        if (cached != aliases.end()) return cached->second ? &cached->second->list : nullptr;

        const T4::snd_alias_list_t *source = DB_T4OatFindSoundAlias(name.c_str());
        if (!source || !source->head || source->count <= 0)
        {
            Com_PrintWarning(CON_CHANNEL_SOUND, "T4 barrel sound alias '%s' was not found or has no entries.\n", name.c_str());
            aliases.emplace(name, nullptr);
            return nullptr;
        }

        auto native = std::make_unique<NativeT4Alias>();
        native->aliases.reserve(source->count);
        native->files.reserve(source->count);
        native->curves.reserve(source->count);
        native->secondaryNames.reserve(source->count);
        for (int i = 0; i < source->count; ++i)
        {
            const T4::snd_alias_t &in = source->head[i];
            const unsigned int busIndex = (static_cast<unsigned int>(in.flags) >> 22) & 63;
            const char *busName = driver ? driver->buses[busIndex].name : "";
            const int channel = R_T4Preview_GetNativeSoundChannel(busName, in.flags);
            if (!driver || channel < 0 || in.volumeFalloffCurve >= 32 ||
                driver->curves[in.volumeFalloffCurve].pointCount < 2 || driver->curves[in.volumeFalloffCurve].pointCount > 8)
            {
                Com_PrintWarning(CON_CHANNEL_SOUND, "T4 sound '%s' entry %d: unsupported bus '%s' or invalid original curve %u.\n",
                    name.c_str(), i, busName, in.volumeFalloffCurve);
                continue;
            }
            const void *waveData = nullptr;
            int waveSize = 0;
            std::vector<uint8_t> streamedBytes;
            const char *waveName = in.aliasName ? in.aliasName : source->aliasName;
            if (in.soundFile && in.soundFile->type == T4::SAT_LOADED && in.soundFile->u.loadSnd)
            {
                waveData = in.soundFile->u.loadSnd->sound.data;
                waveSize = in.soundFile->u.loadSnd->sound.data_size;
                if (in.soundFile->u.loadSnd->name) waveName = in.soundFile->u.loadSnd->name;
            }
            else if (in.soundFile && in.soundFile->type == T4::SAT_PRIMED && in.soundFile->u.streamSnd.primeSnd)
            {
                waveData = in.soundFile->u.streamSnd.primeSnd->buffer;
                waveSize = static_cast<int>(std::min<unsigned>(in.soundFile->u.streamSnd.primeSnd->size, INT_MAX));
                if (in.soundFile->u.streamSnd.primeSnd->name) waveName = in.soundFile->u.streamSnd.primeSnd->name;
            }
            else if (in.soundFile && in.soundFile->type == T4::SAT_STREAMED)
            {
                const auto &filename = in.soundFile->u.streamSnd.filename;
                T4IwdTextureReader reader;
                if (!filename.name || !*filename.name
                    || !reader.ReadStreamedSound(filename.dir, filename.name, streamedBytes))
                {
                    Com_PrintWarning(CON_CHANNEL_SOUND,
                        "T4 sound alias '%s' entry %d could not read original streamed audio '%s/%s'.\n",
                        name.c_str(), i, filename.dir ? filename.dir : "", filename.name ? filename.name : "");
                    continue;
                }
                waveData = streamedBytes.data();
                waveSize = static_cast<int>(std::min<size_t>(streamedBytes.size(), INT_MAX));
                waveName = filename.name;
            }
            if (!waveData || waveSize <= 0)
            {
                Com_PrintWarning(CON_CHANNEL_SOUND,
                    "T4 barrel sound alias '%s' entry %d uses unsupported sound type %u or has no source data.\n",
                    name.c_str(), i, in.soundFile ? in.soundFile->type : 0);
                continue;
            }

            std::string dataPrefix;
            const auto *waveBytes = static_cast<const uint8_t *>(waveData);
            for (int byteIndex = 0; byteIndex < std::min(waveSize, 48); ++byteIndex)
            {
                char hexByte[4];
                std::snprintf(hexByte, sizeof(hexByte), "%s%02X", byteIndex ? " " : "", waveBytes[byteIndex]);
                dataPrefix += hexByte;
            }
            Com_Printf(CON_CHANNEL_SOUND, "T4 barrel sound alias '%s' entry %d file '%s': %d source bytes, prefix [%s], flags 0x%08X, distance %.1f..%.1f.\n",
                name.c_str(), i, waveName ? waveName : "<unnamed>", waveSize, dataPrefix.c_str(), in.flags, in.distMin, in.distMax);

            const char *ownedWaveName = copyString(*native, waveName ? waveName : name.c_str());
            LoadedSound *loaded = SND_LoadT4SoundBuffer(waveData, static_cast<uint32_t>(waveSize), ownedWaveName);
            if (!loaded)
            {
                Com_PrintWarning(CON_CHANNEL_SOUND,
                    "T4 barrel sound alias '%s' entry %d could not decode its original audio data.\n", name.c_str(), i);
                continue;
            }

            SoundFile file{};
            file.type = SAT_LOADED;
            file.exists = 1;
            file.u.loadSnd = loaded;
            native->files.push_back(file);

            snd_alias_t alias{};
            alias.aliasName = copyString(*native, in.aliasName ? in.aliasName : source->aliasName);
            alias.subtitle = copyString(*native, in.subtitle);
            // T4 alias names live in a separate database; play secondary links below.
            alias.secondaryAliasName = nullptr;
            alias.chainAliasName = nullptr;
            alias.soundFile = &native->files.back();
            alias.sequence = static_cast<int>(in.sequence);
            alias.volMin = in.volMin;
            alias.volMax = in.volMax;
            alias.pitchMin = in.pitchMin;
            alias.pitchMax = in.pitchMax;
            alias.distMin = in.distMin;
            alias.distMax = in.distMax;
            alias.flags = R_T4Preview_ConvertSoundFlags(in.flags, SAT_LOADED, channel, busIndex, driver->buses[busIndex]);
            alias.slavePercentage = in.slavePercentage;
            alias.probability = in.probability;
            alias.lfePercentage = in.lfePercentage;
            alias.centerPercentage = in.centerPercentage;
            alias.startDelay = static_cast<int>(std::min<unsigned>(in.startDelay, INT_MAX));
            alias.envelopMin = in.envelopMin;
            alias.envelopMax = in.envelopMax;
            alias.envelopPercentage = in.envelopPercentage;
            const auto &sourceCurve = driver->curves[in.volumeFalloffCurve];
            SndCurve curve{};
            curve.filename = copyString(*native, sourceCurve.name);
            curve.knotCount = sourceCurve.pointCount;
            std::memcpy(curve.knots, sourceCurve.points, sizeof(curve.knots));
            native->curves.push_back(curve);
            alias.volumeFalloffCurve = &native->curves.back();
            alias.speakerMap = &g_sa.speakerMaps[0].speakerMap;
            native->secondaryNames.emplace_back(in.secondaryAliasName ? in.secondaryAliasName : "");
            if (in.chainAliasName && *in.chainAliasName)
                Com_PrintWarning(CON_CHANNEL_SOUND, "T4 sound '%s': chained playback '%s' is not implemented.\n", name.c_str(), in.chainAliasName);
            R_T4Preview_SetSoundAliasPolicy(alias, in);
            native->aliases.push_back(alias);
        }

        if (native->aliases.empty())
        {
            Com_PrintWarning(CON_CHANNEL_SOUND, "T4 barrel sound alias '%s' has no entry the IW3 sound driver can play.\n", name.c_str());
            aliases.emplace(name, nullptr);
            return nullptr;
        }
        native->list.aliasName = copyString(*native, source->aliasName ? source->aliasName : name.c_str());
        native->list.head = native->aliases.data();
        native->list.count = static_cast<int>(native->aliases.size());
        Com_Printf(CON_CHANNEL_SOUND, "T4 barrel sound alias '%s' converted %d of %d original entries to native loaded sounds.\n",
            name.c_str(), native->list.count, source->count);
        NativeT4Alias *result = native.get();
        aliases.emplace(name, std::move(native));
        return &result->list;
    };

    auto playSequence = [&](const std::string &initial, SndEntHandle entity)
    {
        std::string current = initial;
        std::vector<std::string> seen;
        for (unsigned depth = 0; !current.empty() && depth < 10; ++depth)
        {
            if (std::find(seen.begin(), seen.end(), current) != seen.end())
            {
                Com_PrintWarning(CON_CHANNEL_SOUND, "T4 sound secondary alias cycle at '%s'.\n", current.c_str());
                break;
            }
            seen.push_back(current);
            snd_alias_list_t *list = getAlias(current);
            if (!list) break;
            snd_alias_t *picked = Com_PickSoundAliasFromList(list);
            if (!picked) break;
            const size_t index = static_cast<size_t>(picked - list->head);
            const auto it = aliases.find(current);
            if (it == aliases.end() || !it->second || index >= it->second->secondaryNames.size()) break;
            const std::string next = it->second->secondaryNames[index];
            const int playbackId = SND_PlaySoundAlias(picked, entity, origin, 0, SASYS_CGAME);
            Com_Printf(CON_CHANNEL_SOUND, "T4 sound '%s' playback id %d; secondary '%s'.\n", current.c_str(), playbackId, next.c_str());
            current = next;
        }
    };

    T4OatExplodableBarrelAssets barrelAssets{};
    std::string error;
    if (!DB_T4OatGetExplodableBarrelAssets(barrelAssets, error))
    {
        Com_PrintWarning(CON_CHANNEL_SOUND, "T4 barrel sound metadata unavailable: %s.\n", error.c_str());
        return;
    }

    if (effectRole == 1)
    {
        playSequence(barrelAssets.ignitionSoundAlias, SndEntHandle(ENTITYNUM_WORLD));
        if (snd_alias_list_t *fuse = getAlias(barrelAssets.fuseSoundAlias))
        {
            snd_alias_t *picked = Com_PickSoundAliasFromList(fuse);
            if (picked)
            {
                const int playbackId = SND_PlaySoundAlias(picked, SndEntHandle(barrelEntityNum), origin, 0, SASYS_CGAME);
                Com_Printf(CON_CHANNEL_SOUND, "T4 barrel fuse sound '%s' on entity %d playback id %d.\n",
                    fuse->aliasName, barrelEntityNum, playbackId);
            }
        }
    }
    else
    {
        if (snd_alias_list_t *fuse = getAlias(barrelAssets.fuseSoundAlias))
            SND_StopSoundAliasOnEnt(SndEntHandle(barrelEntityNum), fuse->aliasName);
        playSequence(barrelAssets.explosionSoundAlias, SndEntHandle(ENTITYNUM_WORLD));
    }
}

void R_T4Preview_SetCompassRange(float range)
{
    if (!std::isfinite(range) || range <= 0.0f) return;
    const dvar_s *current = Dvar_FindVar("compassMaxRange");
    if (!current) return;
    if (!s_t4SavedCompassRange)
    {
        s_t4PreviousCompassRange = current->current.value;
        s_t4SavedCompassRange = true;
    }
    Dvar_SetFloatByName("compassMaxRange", range);
}

const GfxImage *R_T4Preview_GetReflectionProbeImage(uint32_t probeIndex)
{
    // Called by the shared backend sampler on the renderer thread. The uploaded
    // world owns both the cube texture and a stable GfxImage wrapper for it.
    if (!s_uploadedWorld || probeIndex >= s_uploadedWorld->reflectionProbeTextureIndices.size())
        return nullptr;

    const uint32_t textureIndex = s_uploadedWorld->reflectionProbeTextureIndices[probeIndex];
    if (textureIndex >= s_uploadedWorld->textures.size())
        return nullptr;

    const PreviewTexture &texture = s_uploadedWorld->textures[textureIndex];
    if (!texture.gpuCube)
        return nullptr;

    GfxImage &image = s_uploadedWorld->reflectionProbeImages[probeIndex];
    if (rgp.blackImageCube)
        image = *rgp.blackImageCube;
    image.mapType = MAPTYPE_CUBE;
    image.texture.cubemap = texture.gpuCube;
    image.width = static_cast<uint16_t>(texture.width);
    image.height = static_cast<uint16_t>(texture.height);
    image.depth = 1;
    image.name = texture.name.c_str();
    return &image;
}

uint32_t R_T4Preview_CalcReflectionProbeIndex(const float origin[3])
{
    if (!origin)
        return 0;

    std::shared_ptr<PreviewWorld> world;
    {
        std::lock_guard<std::mutex> lock(s_payloadMutex);
        world = s_pendingWorld;
    }
    if (!world || world->reflectionProbeTextureIndices.empty())
        return 0;

    // Match IW3's R_FindNearestReflectionProbe behavior: probe 0 is the
    // authored default and spatial selection considers the remaining probes.
    uint32_t bestProbe = 0;
    double bestDistance = std::numeric_limits<double>::max();
    for (uint32_t probeIndex = 1; probeIndex < world->reflectionProbeTextureIndices.size(); ++probeIndex)
    {
        const size_t offset = static_cast<size_t>(probeIndex) * 3u;
        const float dx = origin[0] - world->reflectionProbeOrigins[offset + 0];
        const float dy = origin[1] - world->reflectionProbeOrigins[offset + 1];
        const float dz = origin[2] - world->reflectionProbeOrigins[offset + 2];
        const double distance = static_cast<double>(dx) * dx
            + static_cast<double>(dy) * dy + static_cast<double>(dz) * dz;
        if (std::isfinite(distance) && distance < bestDistance)
        {
            bestDistance = distance;
            bestProbe = probeIndex;
        }
    }
    return bestProbe;
}

namespace
{
    bool R_T4SampleAuthoredWater(const PreviewWorld &world, int sampleX, int sampleY,
        T4WaterSample &sample)
    {
        constexpr int samplesPerCell = 16;
        if (world.waterCells.empty() || !world.waterWidth || !world.waterHeight)
            return false;
        const int64_t localX = int64_t(sampleX) - int64_t(world.waterMinX) * samplesPerCell;
        const int64_t localY = int64_t(sampleY) - int64_t(world.waterMinY) * samplesPerCell;
        if (localX < 0 || localY < 0)
            return false;
        const uint32_t cellX = static_cast<uint32_t>(localX / samplesPerCell);
        const uint32_t cellY = static_cast<uint32_t>(localY / samplesPerCell);
        if (cellX >= world.waterWidth || cellY >= world.waterHeight)
            return false;

        const uint32_t fracX = static_cast<uint32_t>(localX % samplesPerCell);
        const uint32_t fracY = static_cast<uint32_t>(localY % samplesPerCell);
        const uint32_t east = cellX + 1 < world.waterWidth ? 1u : 0u;
        const uint32_t north = cellY + 1 < world.waterHeight ? world.waterWidth : 0u;
        const size_t index = size_t(cellY) * world.waterWidth + cellX;
        const T4::ComWaterCell *corners[4] = {
            &world.waterCells[index], &world.waterCells[index + east],
            &world.waterCells[index + north],
            &world.waterCells[index + north + (east && north ? east : 0u)],
        };
        const auto bilinear = [fracX, fracY](int a, int b, int c, int d)
        {
            const int64_t x0 = samplesPerCell - fracX;
            const int64_t y0 = samplesPerCell - fracY;
            return static_cast<int>((int64_t(a) * x0 * y0 + int64_t(b) * fracX * y0
                + int64_t(c) * x0 * fracY + int64_t(d) * fracX * fracY) / (samplesPerCell * samplesPerCell));
        };
        sample.height = static_cast<float>(bilinear(corners[0]->waterheight, corners[1]->waterheight,
            corners[2]->waterheight, corners[3]->waterheight));
        const auto floor = [](const T4::ComWaterCell *cell) { return static_cast<int8_t>(cell->flooroffset); };
        sample.floorOffset = static_cast<int8_t>(bilinear(floor(corners[0]), floor(corners[1]),
            floor(corners[2]), floor(corners[3])));
        sample.shoreDistance = static_cast<uint8_t>(std::clamp(bilinear(corners[0]->shoredist,
            corners[1]->shoredist, corners[2]->shoredist, corners[3]->shoredist), 0, 255));
        for (int channel = 0; channel < 4; ++channel)
            sample.color[channel] = static_cast<uint8_t>(std::clamp(bilinear(corners[0]->color[channel],
                corners[1]->color[channel], corners[2]->color[channel], corners[3]->color[channel]), 0, 255));
        return true;
    }

    bool R_T4SampleAuthoredWaterTile(const PreviewWorld &world, int originX, int originY,
        T4WaterSample (&tile)[T4WaterMeshSide][T4WaterMeshSide])
    {
        bool anyWet = false;
        for (int y = 0; y < T4WaterMeshSide; ++y)
            for (int x = 0; x < T4WaterMeshSide; ++x)
            {
                auto &sample = tile[y][x];
                const bool found = R_T4SampleAuthoredWater(world, originX + x, originY + y, sample);
                anyWet |= found && sample.height != -32768.0f;
            }
        return anyWet;
    }

    T4WaterSimulationCell *R_T4WaterSimulationCellAt(T4WaterSimulation &simulation,
        int sampleX, int sampleY)
    {
        const int x = (sampleX - simulation.originX + simulation.ringX) & T4WaterSimulationMask;
        const int y = (sampleY - simulation.originY + simulation.ringY) & T4WaterSimulationMask;
        return &simulation.cells[size_t(y) * T4WaterSimulationSide + x];
    }

    void R_T4InitializeWaterSimulationCell(const PreviewWorld &world,
        T4WaterSimulation &simulation, int sampleX, int sampleY)
    {
        T4WaterSimulationCell &cell = *R_T4WaterSimulationCellAt(simulation, sampleX, sampleY);
        cell = {};
        cell.wet = R_T4SampleAuthoredWater(world, sampleX, sampleY, cell.authored)
            && cell.authored.height != -32768.0f;
    }

    void R_T4InitializeWaterSimulationWindow(const PreviewWorld &world,
        T4WaterSimulation &simulation, int originX, int originY)
    {
        simulation.originX = originX;
        simulation.originY = originY;
        simulation.ringX = 0;
        simulation.ringY = 0;
        for (int y = 0; y < T4WaterSimulationSide; ++y)
            for (int x = 0; x < T4WaterSimulationSide; ++x)
                R_T4InitializeWaterSimulationCell(world, simulation, originX + x, originY + y);
        simulation.currentSnapshot = 0;
        simulation.accumulator = 0.0f;
        simulation.smoothedWaterHeight = -32768.0f;
        simulation.waterDistanceScale = 1.0f;
        simulation.waterParameters[0] = 0.0f;
        simulation.waterParameters[1] = 0.0f;
        simulation.waterParameters[2] = 0.0f;
        simulation.waterParameters[3] = 100000.0f;
        simulation.havePreviousCameraOrigin = false;
        simulation.hasCameraWaterHeight = false;
        simulation.seedCountdown = std::max(T4WaterSimulationStepSeconds,
            static_cast<float>(Dvar_GetFloat("r_watersim_waveSeedDelay")) * 0.001f);
        simulation.lastFrameTick = std::chrono::steady_clock::now();
        simulation.initialized = true;
    }

    void R_T4ShiftWaterSimulationWindow(const PreviewWorld &world,
        T4WaterSimulation &simulation, int newOriginX, int newOriginY)
    {
        const int deltaX = newOriginX - simulation.originX;
        const int deltaY = newOriginY - simulation.originY;
        if (!deltaX && !deltaY)
            return;
        if (std::abs(deltaX) >= T4WaterSimulationSide
            || std::abs(deltaY) >= T4WaterSimulationSide)
        {
            R_T4InitializeWaterSimulationWindow(world, simulation, newOriginX, newOriginY);
            return;
        }

        const int oldOriginX = simulation.originX;
        const int oldOriginY = simulation.originY;
        simulation.originX = newOriginX;
        simulation.originY = newOriginY;
        simulation.ringX = (simulation.ringX + deltaX) & T4WaterSimulationMask;
        simulation.ringY = (simulation.ringY + deltaY) & T4WaterSimulationMask;

        if (deltaX > 0)
        {
            for (int y = newOriginY; y < newOriginY + T4WaterSimulationSide; ++y)
                for (int x = oldOriginX + T4WaterSimulationSide;
                    x < oldOriginX + T4WaterSimulationSide + deltaX; ++x)
                    R_T4InitializeWaterSimulationCell(world, simulation, x, y);
        }
        else if (deltaX < 0)
        {
            for (int y = newOriginY; y < newOriginY + T4WaterSimulationSide; ++y)
                for (int x = newOriginX; x < oldOriginX; ++x)
                    R_T4InitializeWaterSimulationCell(world, simulation, x, y);
        }
        if (deltaY > 0)
        {
            for (int y = oldOriginY + T4WaterSimulationSide;
                y < oldOriginY + T4WaterSimulationSide + deltaY; ++y)
                for (int x = newOriginX; x < newOriginX + T4WaterSimulationSide; ++x)
                    if (x < oldOriginX || x >= oldOriginX + T4WaterSimulationSide)
                        R_T4InitializeWaterSimulationCell(world, simulation, x, y);
        }
        else if (deltaY < 0)
        {
            for (int y = newOriginY; y < oldOriginY; ++y)
                for (int x = newOriginX; x < newOriginX + T4WaterSimulationSide; ++x)
                    if (x < oldOriginX || x >= oldOriginX + T4WaterSimulationSide)
                        R_T4InitializeWaterSimulationCell(world, simulation, x, y);
        }
    }

    void R_T4ApplyWaterWaveSeed(T4WaterSimulation &simulation, int centerX, int centerY)
    {
        // PC MP 006C4620 adds the seed to float4 component 1 over a circular
        // footprint. Its authored constants are a 125-unit radius and a
        // -25-unit impulse; the field uses 25-unit sample scale.
        constexpr int radiusSamples = 5;
        constexpr int halfRadius = radiusSamples / 2;
        constexpr float amplitudeSamples = -1.0f;
        const unsigned current = simulation.currentSnapshot;
        for (int offsetY = -halfRadius; offsetY <= halfRadius; ++offsetY)
        {
            for (int offsetX = -halfRadius; offsetX <= halfRadius; ++offsetX)
            {
                const float distance = std::sqrt(static_cast<float>(offsetX * offsetX + offsetY * offsetY));
                const float falloff = std::max(1.0f - distance / static_cast<float>(radiusSamples), 0.0f);
                if (falloff <= 0.0f)
                    continue;

                T4WaterSimulationCell &cell = *R_T4WaterSimulationCellAt(simulation,
                    centerX + offsetX, centerY + offsetY);
                if (!cell.wet || cell.authored.height <= -10.0f
                    || cell.authored.height >= static_cast<float>(radiusSamples) * T4WaterSampleSpacing)
                    continue;
                cell.state[current][1] += falloff * falloff * amplitudeSamples;
            }
        }
    }

    void R_T4WaterSimulationStep(T4WaterSimulation &simulation, float windX, float windY,
        float windAmount, float windMaximum, float curlMaximum, float curlReduce,
        float foamAppear, float foamDisappear, float minimumShoreHeight, bool flatten)
    {
        const unsigned current = simulation.currentSnapshot;
        const unsigned next = current ^ 1u;
        const float damping = flatten ? 0.0f : (1.0f - 1.0f / 64.0f);
        const auto cellAt = [&](int x, int y) -> const T4WaterSimulationCell &
        {
            return *R_T4WaterSimulationCellAt(simulation, x, y);
        };
        for (int y = simulation.originY + 1; y < simulation.originY + T4WaterSimulationSide - 1; ++y)
        {
            for (int x = simulation.originX + 1; x < simulation.originX + T4WaterSimulationSide - 1; ++x)
            {
                T4WaterSimulationCell &cell = *R_T4WaterSimulationCellAt(simulation, x, y);
                if (!cell.wet)
                {
                    std::fill_n(cell.state[next], 4, 0.0f);
                    continue;
                }

                const T4WaterSimulationCell &west = cellAt(x - 1, y);
                const T4WaterSimulationCell &east = cellAt(x + 1, y);
                const T4WaterSimulationCell &south = cellAt(x, y - 1);
                const T4WaterSimulationCell &north = cellAt(x, y + 1);
                const T4WaterSimulationCell &previous = cellAt(x, y);
                float displacement[3]{};
                for (int axis = 0; axis < 3; ++axis)
                {
                    displacement[axis] = ((west.state[current][axis] + east.state[current][axis]
                        + south.state[current][axis] + north.state[current][axis]) * 0.5f
                        - previous.state[next][axis]) * damping;
                }

                // PC MP 006C0C70 limits the curl-like residual, not the raw
                // displacement: subtract the four-neighbor average from the
                // newly damped vector before applying curlMax/curlReduce.
                const float curlX = displacement[0]
                    - (west.state[current][0] + east.state[current][0]
                        + south.state[current][0] + north.state[current][0]) * 0.25f;
                const float curlY = displacement[1]
                    - (west.state[current][1] + east.state[current][1]
                        + south.state[current][1] + north.state[current][1]) * 0.25f;
                const float curlZ = displacement[2]
                    - (west.state[current][2] + east.state[current][2]
                        + south.state[current][2] + north.state[current][2]) * 0.25f;
                const float curlMagnitudeSquared = curlX * curlX
                    + curlY * curlY + curlZ * curlZ;
                if (curlMagnitudeSquared > curlMaximum)
                {
                    displacement[0] *= curlReduce;
                    displacement[1] *= curlReduce;
                    displacement[2] *= curlReduce;
                }

                const float windDot = displacement[0] * windX + displacement[1] * windY;
                if (std::fabs(windDot) < windMaximum && cell.authored.shoreDistance > 0)
                {
                    displacement[0] -= windX * windDot * windAmount;
                    displacement[1] -= windY * windDot * windAmount;
                }

                const float currentWaterHeight = cell.authored.height / T4WaterSampleSpacing
                    + displacement[2];
                if (currentWaterHeight < minimumShoreHeight)
                    displacement[0] = displacement[1] = displacement[2] = 0.0f;

                const float foamDelta = std::fabs(displacement[0]) + std::fabs(displacement[1])
                    + std::fabs(displacement[2]);
                const float foam = std::clamp((foamDelta * foamAppear + cell.state[current][3])
                    * (1.0f - foamDisappear), 0.0f, 1.0f);
                cell.state[next][0] = displacement[0];
                cell.state[next][1] = displacement[1];
                cell.state[next][2] = displacement[2];
                cell.state[next][3] = foam;
            }
        }
        simulation.currentSnapshot = next;
    }

    bool R_T4SampleWaterSurfaceHeight(const PreviewWorld &world, float worldX, float worldY,
        float &height)
    {
        const float sampleX = worldX / T4WaterSampleSpacing;
        const float sampleY = worldY / T4WaterSampleSpacing;
        const int x0 = static_cast<int>(std::floor(sampleX));
        const int y0 = static_cast<int>(std::floor(sampleY));
        const float fx = sampleX - static_cast<float>(x0);
        const float fy = sampleY - static_cast<float>(y0);
        float corners[2][2]{};
        for (int y = 0; y < 2; ++y)
            for (int x = 0; x < 2; ++x)
            {
                T4WaterSample authored{};
                if (!R_T4SampleAuthoredWater(world, x0 + x, y0 + y, authored)
                    || authored.height == -32768.0f)
                    return false;
                const T4WaterSimulationCell &cell = *R_T4WaterSimulationCellAt(
                    s_waterSimulation, x0 + x, y0 + y);
                corners[y][x] = authored.height + (cell.wet
                    ? cell.state[s_waterSimulation.currentSnapshot][2] * T4WaterSampleSpacing : 0.0f);
            }
        const float south = corners[0][0] * (1.0f - fx) + corners[0][1] * fx;
        const float north = corners[1][0] * (1.0f - fx) + corners[1][1] * fx;
        height = south * (1.0f - fy) + north * fy;
        return std::isfinite(height);
    }

    void R_T4UpdateWaterSimulation(const PreviewWorld &world, int cameraTileX, int cameraTileY,
        const float cameraOrigin[3])
    {
        T4WaterSimulation &simulation = s_waterSimulation;
        if (world.waterCells.empty() || !world.waterWidth || !world.waterHeight)
        {
            simulation.initialized = false;
            simulation.worldCells = nullptr;
            simulation.hasCameraWaterHeight = false;
            simulation.waterParameters[1] = 0.0f;
            simulation.waterParameters[2] = 0.0f;
            simulation.waterParameters[3] = 100000.0f;
            return;
        }

        constexpr int halfExtent = T4WaterSimulationSide / 2;
        const int originX = cameraTileX * T4WaterTileSide - halfExtent;
        const int originY = cameraTileY * T4WaterTileSide - halfExtent;
        if (!simulation.initialized || simulation.worldCells != world.waterCells.data())
        {
            simulation.worldCells = world.waterCells.data();
            R_T4InitializeWaterSimulationWindow(world, simulation, originX, originY);
        }
        else
            R_T4ShiftWaterSimulationWindow(world, simulation, originX, originY);

        if (!Dvar_GetBool("r_watersim_enabled"))
        {
            simulation.lastFrameTick = std::chrono::steady_clock::now();
            simulation.interpolation = 0.0f;
            simulation.waterParameters[1] = 0.0f;
            simulation.waterParameters[2] = 0.0f;
            simulation.waterParameters[3] = 100000.0f;
            return;
        }

        const float direction = static_cast<float>(Dvar_GetFloat("r_watersim_windDir"))
            + world.waterDirection;
        constexpr float DegreesToRadians = 0.017453292519943295f;
        const float windRadians = direction * DegreesToRadians;
        const float windX = std::cos(windRadians);
        const float windY = std::sin(windRadians);
        const float windAmount = static_cast<float>(Dvar_GetFloat("r_watersim_windAmount"));
        const float windMaximum = std::max(0.0f,
            static_cast<float>(Dvar_GetFloat("r_watersim_windMax")));
        const float curlMaximum = static_cast<float>(Dvar_GetFloat("r_watersim_curlMax"));
        const float curlReduce = static_cast<float>(Dvar_GetFloat("r_watersim_curlReduce"));
        const float foamAppear = static_cast<float>(Dvar_GetFloat("r_watersim_foamAppear"));
        const float foamDisappear = static_cast<float>(Dvar_GetFloat("r_watersim_foamDisappear"));
        const float minimumShoreHeight = static_cast<float>(Dvar_GetFloat("r_watersim_minShoreHeight"));

        const auto now = std::chrono::steady_clock::now();
        const float frameSeconds = simulation.lastFrameTick.time_since_epoch().count() == 0
            ? 0.0f
            : std::chrono::duration<float>(now - simulation.lastFrameTick).count();
        simulation.lastFrameTick = now;
        simulation.accumulator = std::min(simulation.accumulator
            + std::clamp(frameSeconds, 0.0f, 0.25f), 0.3f);
        const float seedDelay = std::max(T4WaterSimulationStepSeconds,
            static_cast<float>(Dvar_GetFloat("r_watersim_waveSeedDelay")) * 0.001f);
        unsigned steps = 0;
        while (simulation.accumulator >= T4WaterSimulationStepSeconds && steps < 18)
        {
            simulation.seedCountdown -= T4WaterSimulationStepSeconds;
            if (simulation.seedCountdown <= 0.0f)
            {
                int offsetX = 0;
                int offsetY = 0;
                for (int attempt = 0; attempt < 100; ++attempt)
                {
                    simulation.randomSeed = simulation.randomSeed * 0x343FDu + 0x269EC3u;
                    offsetX = static_cast<int>((simulation.randomSeed >> 16) & 0xffu) - 128;
                    simulation.randomSeed = simulation.randomSeed * 0x343FDu + 0x269EC3u;
                    offsetY = static_cast<int>((simulation.randomSeed >> 16) & 0xffu) - 128;
                    if (offsetX * offsetX + offsetY * offsetY >= 0x4000)
                        break;
                }
                const int seedX = cameraTileX * T4WaterTileSide + offsetX;
                const int seedY = cameraTileY * T4WaterTileSide + offsetY;
                R_T4ApplyWaterWaveSeed(simulation, seedX, seedY);
                simulation.seedCountdown += seedDelay;
            }
            R_T4WaterSimulationStep(simulation, windX, windY, windAmount, windMaximum,
                curlMaximum, curlReduce, foamAppear, foamDisappear, minimumShoreHeight,
                Dvar_GetBool("r_watersim_flatten"));
            simulation.accumulator -= T4WaterSimulationStepSeconds;
            steps++;
        }
        simulation.interpolation = simulation.accumulator / T4WaterSimulationStepSeconds;

        if (cameraOrigin)
        {
            if (simulation.havePreviousCameraOrigin)
            {
                const float dx = cameraOrigin[0] - simulation.previousCameraOrigin[0];
                const float dy = cameraOrigin[1] - simulation.previousCameraOrigin[1];
                const float dz = cameraOrigin[2] - simulation.previousCameraOrigin[2];
                const float movement = std::sqrt(dx * dx + dy * dy + dz * dz)
                    / T4WaterSampleSpacing;
                const float movementBlend = 1.0f - std::clamp(movement, 0.0f, 1.0f);
                simulation.waterDistanceScale = movementBlend * 0.03125f
                    + simulation.waterDistanceScale * 0.96875f;
            }
            std::copy(cameraOrigin, cameraOrigin + 3, simulation.previousCameraOrigin);
            simulation.havePreviousCameraOrigin = true;

            float surfaceHeight = 0.0f;
            const bool previousCameraWaterHeight = simulation.hasCameraWaterHeight;
            simulation.hasCameraWaterHeight = R_T4SampleWaterSurfaceHeight(world,
                cameraOrigin[0], cameraOrigin[1], surfaceHeight);
            if (simulation.hasCameraWaterHeight)
                simulation.smoothedWaterHeight = previousCameraWaterHeight
                    ? surfaceHeight * 0.125f + simulation.smoothedWaterHeight * 0.875f
                    : surfaceHeight;

            simulation.waterParameters[0] = 0.0f;
            simulation.waterParameters[1] = simulation.interpolation;
            simulation.waterParameters[2] = simulation.hasCameraWaterHeight
                ? simulation.smoothedWaterHeight - cameraOrigin[2] : 0.0f;
            // Native 006C3790 derives this near/far distance gate from the
            // live simulation scale. A dry shoreline sample only disables
            // the eye-to-water height offset; it does not disable the gate.
            simulation.waterParameters[3] = simulation.waterDistanceScale > 0.0f
                ? 1.0f / (T4WaterSampleSpacing * simulation.waterDistanceScale * 111.36f)
                : 100000.0f;

            static int lastWaterLogTileX = std::numeric_limits<int>::min();
            static int lastWaterLogTileY = std::numeric_limits<int>::min();
            if (cameraTileX != lastWaterLogTileX || cameraTileY != lastWaterLogTileY)
            {
                T4WaterSample authoredCameraSample{};
                const bool hasAuthoredCameraSample = R_T4SampleAuthoredWater(world,
                    static_cast<int>(std::floor(cameraOrigin[0] / T4WaterSampleSpacing)),
                    static_cast<int>(std::floor(cameraOrigin[1] / T4WaterSampleSpacing)), authoredCameraSample);
                Com_Printf(CON_CHANNEL_SYSTEM,
                    "T4 water camera tile (%d,%d) origin [%.1f %.1f %.1f]: authored=%u height=%.1f floor=%d shore=%u color=[%u %u %u %u], cameraHeight=%u surface=%.1f scale=%.5f waterParmW=%.6f.\n",
                    cameraTileX, cameraTileY, cameraOrigin[0], cameraOrigin[1], cameraOrigin[2],
                    hasAuthoredCameraSample ? 1u : 0u,
                    hasAuthoredCameraSample ? authoredCameraSample.height : 0.0f,
                    hasAuthoredCameraSample ? authoredCameraSample.floorOffset : 0,
                    hasAuthoredCameraSample ? authoredCameraSample.shoreDistance : 0,
                    hasAuthoredCameraSample ? authoredCameraSample.color[0] : 0,
                    hasAuthoredCameraSample ? authoredCameraSample.color[1] : 0,
                    hasAuthoredCameraSample ? authoredCameraSample.color[2] : 0,
                    hasAuthoredCameraSample ? authoredCameraSample.color[3] : 0,
                    simulation.hasCameraWaterHeight ? 1u : 0u, surfaceHeight,
                    simulation.waterDistanceScale, simulation.waterParameters[3]);
                lastWaterLogTileX = cameraTileX;
                lastWaterLogTileY = cameraTileY;
            }
        }
    }

    bool R_T4BuildAuthoredWaterSnapshotTile(const PreviewWorld &world, int tileX, int tileY,
        unsigned snapshot, T4WaterPackedVertex *vertices)
    {
        if (!vertices)
            return false;
        T4WaterSample samples[T4WaterMeshSide][T4WaterMeshSide]{};
        const int originX = tileX * T4WaterTileSide;
        const int originY = tileY * T4WaterTileSide;
        if (!R_T4SampleAuthoredWaterTile(world, originX, originY, samples))
            return false;

        // This bounded trace follows the saved mp_makin wall tile through
        // authored samples, both simulation snapshots, byte packing and the
        // native water vertex shader's world-space Z reconstruction.
        const bool traceWallTile = tileX == -27 && tileY == -49;
        static bool tracedWallSnapshot[2]{};
        float traceHeightMin = std::numeric_limits<float>::max();
        float traceHeightMax = std::numeric_limits<float>::lowest();
        float traceFloorMin = std::numeric_limits<float>::max();
        float traceFloorMax = std::numeric_limits<float>::lowest();
        float traceSimulationMin = std::numeric_limits<float>::max();
        float traceSimulationMax = std::numeric_limits<float>::lowest();
        float tracePackedInputMin = std::numeric_limits<float>::max();
        float tracePackedInputMax = std::numeric_limits<float>::lowest();
        float traceWorldZMin = std::numeric_limits<float>::max();
        float traceWorldZMax = std::numeric_limits<float>::lowest();
        unsigned traceWetCount = 0;
        unsigned traceDryCount = 0;

        for (int y = 0; y < T4WaterMeshSide; ++y)
        {
            for (int x = 0; x < T4WaterMeshSide; ++x)
            {
                const T4WaterSample &sample = samples[y][x];
                auto &vertex = vertices[y * T4WaterMeshSide + x];
                const auto pack = [](float value)
                {
                    return static_cast<uint8_t>(std::clamp(static_cast<int>(std::floor(value + 0.5f)), 0, 255));
                };

                // Position bytes carry the 16-sample tile origin, simulated
                // horizontal flow, and authored surface height/displacement.
                const T4WaterSimulationCell &simulationCell = *R_T4WaterSimulationCellAt(
                    s_waterSimulation, originX + x, originY + y);
                const float *state = simulationCell.state[snapshot & 1u];
                vertex.position[0] = pack((x + state[0]) * 8.0f + 64.0f);
                vertex.position[1] = pack((y + state[1]) * 8.0f + 64.0f);
                // Native 006C0750 first converts signed ComWater flooroffset
                // from world units to sample units and clamps that byte
                // channel to [0,255]. Native 006C49B0 then subtracts the
                // normalized channel while packing the simulated surface.
                const float packedFloorOffset = std::clamp(
                    static_cast<float>(sample.floorOffset) / T4WaterSampleSpacing, 0.0f, 255.0f);
                const float packedZInput = (state[2]
                    + (sample.height / T4WaterSampleSpacing - packedFloorOffset)) * 8.0f + 64.0f;
                vertex.position[2] = pack(packedZInput);
                if (traceWallTile)
                {
                    if (sample.height <= -32768.0f)
                        ++traceDryCount;
                    else
                    {
                        ++traceWetCount;
                        traceHeightMin = std::min(traceHeightMin, sample.height);
                        traceHeightMax = std::max(traceHeightMax, sample.height);
                        traceFloorMin = std::min(traceFloorMin, static_cast<float>(sample.floorOffset));
                        traceFloorMax = std::max(traceFloorMax, static_cast<float>(sample.floorOffset));
                        traceSimulationMin = std::min(traceSimulationMin, state[2]);
                        traceSimulationMax = std::max(traceSimulationMax, state[2]);
                        tracePackedInputMin = std::min(tracePackedInputMin, packedZInput);
                        tracePackedInputMax = std::max(tracePackedInputMax, packedZInput);
                        const float reconstructedWorldZ = (static_cast<float>(vertex.position[2])
                            - 64.0f) * 3.128125f;
                        traceWorldZMin = std::min(traceWorldZMin, reconstructedWorldZ);
                        traceWorldZMax = std::max(traceWorldZMax, reconstructedWorldZ);
                    }
                }
                const float shoreline = std::clamp(sample.shoreDistance * 63.0f, 0.0f, 62.0f);
                // These two high bits are reserved for crossing the wrapped
                // 256-sample simulation window. Native 006C49B0 sets them
                // only on the tile's last row/column when the global sample
                // coordinate wraps to zero; ordinary 16-sample tile seams
                // must retain the shoreline distance in the low six bits.
                const bool wrapsX = x == T4WaterTileSide
                    && ((originX + x) & T4WaterSimulationMask) == 0;
                const bool wrapsY = y == T4WaterTileSide
                    && ((originY + y) & T4WaterSimulationMask) == 0;
                const float edgeMask = (wrapsY ? 128.0f : 0.0f)
                    + (wrapsX ? 64.0f : 0.0f);
                vertex.position[3] = pack(shoreline + edgeMask);

                const int sampleLeftX = std::max(originX + x - 1, s_waterSimulation.originX);
                const int sampleRightX = std::min(originX + x + 1,
                    s_waterSimulation.originX + T4WaterSimulationSide - 1);
                const int sampleDownY = std::max(originY + y - 1, s_waterSimulation.originY);
                const int sampleUpY = std::min(originY + y + 1,
                    s_waterSimulation.originY + T4WaterSimulationSide - 1);
                const T4WaterSimulationCell &left = *R_T4WaterSimulationCellAt(
                    s_waterSimulation, sampleLeftX, originY + y);
                const T4WaterSimulationCell &right = *R_T4WaterSimulationCellAt(
                    s_waterSimulation, sampleRightX, originY + y);
                const T4WaterSimulationCell &down = *R_T4WaterSimulationCellAt(
                    s_waterSimulation, originX + x, sampleDownY);
                const T4WaterSimulationCell &up = *R_T4WaterSimulationCellAt(
                    s_waterSimulation, originX + x, sampleUpY);
                const float dzdx = (right.state[snapshot & 1u][2] - left.state[snapshot & 1u][2]) * 0.5f;
                const float dzdy = (up.state[snapshot & 1u][2] - down.state[snapshot & 1u][2]) * 0.5f;
                const float normalLength = std::sqrt(dzdx * dzdx + dzdy * dzdy + 1.0f);
                vertex.normal[0] = pack((-dzdx / normalLength) * 127.0f + 128.0f);
                vertex.normal[1] = pack((-dzdy / normalLength) * 127.0f + 128.0f);
                vertex.normal[2] = pack((1.0f / normalLength) * 127.0f + 128.0f);
                vertex.normal[3] = pack(state[3] * 127.0f + 128.0f);
                std::memcpy(vertex.color, sample.color, sizeof(vertex.color));
                vertex.texCoord[0] = static_cast<uint8_t>((originX + x) & 0xff);
                vertex.texCoord[1] = static_cast<uint8_t>((originY + y) & 0xff);
                // The native vertex stores the signed authored floor offset
                // here; shore distance is already encoded in position.w.
                vertex.texCoord[2] = static_cast<uint8_t>(std::clamp<int>(
                    static_cast<int>(sample.floorOffset) + 128, 0, 255));
                vertex.texCoord[3] = pack(y * 2.0f + 112.0f);
            }
        }
        if (traceWallTile && !tracedWallSnapshot[snapshot & 1u])
        {
            Com_Printf(CON_CHANNEL_SYSTEM,
                "T4 water vertex trace tile (%d,%d) snapshot %u: wet=%u dry=%u authoredHeight=[%.2f,%.2f] floorRawSigned=[%.0f,%.0f] floorPackedSamples=[%.3f,%.3f] simZSamples=[%.5f,%.5f] packedZInput=[%.3f,%.3f] packedZByte reconstructs worldZ=[%.3f,%.3f] (tileZ=0, shaderScale=3.128125).\n",
                tileX, tileY, snapshot & 1u, traceWetCount, traceDryCount,
                traceWetCount ? traceHeightMin : 0.0f, traceWetCount ? traceHeightMax : 0.0f,
                traceWetCount ? traceFloorMin : 0.0f, traceWetCount ? traceFloorMax : 0.0f,
                traceWetCount ? std::clamp(traceFloorMin / T4WaterSampleSpacing, 0.0f, 255.0f) : 0.0f,
                traceWetCount ? std::clamp(traceFloorMax / T4WaterSampleSpacing, 0.0f, 255.0f) : 0.0f,
                traceWetCount ? traceSimulationMin : 0.0f, traceWetCount ? traceSimulationMax : 0.0f,
                traceWetCount ? tracePackedInputMin : 0.0f, traceWetCount ? tracePackedInputMax : 0.0f,
                traceWetCount ? traceWorldZMin : 0.0f, traceWetCount ? traceWorldZMax : 0.0f);
            tracedWallSnapshot[snapshot & 1u] = true;
        }
        // Native T4 keeps partial ComWorld tiles and lets the authored missing
        // height sentinel collapse those vertices during packing. Rejecting a
        // tile because any edge sample is dry removes the shoreline transition.
        return true;
    }
}

bool R_IW4Preview_SetWorld(const IW4OatMapView *worldView)
{
    if (!worldView || worldView->renderVertices.empty() || worldView->renderIndices.empty()
        || worldView->renderSurfaces.empty() || worldView->renderVertices.size() > UINT32_MAX
        || worldView->renderIndices.size() > UINT32_MAX)
        return false;

    auto preview = std::make_shared<PreviewWorld>();
    preview->isIw4 = true;
    preview->reverseCullFaces = true;
    const auto *environment = DB_IW4OatGetRenderEnvironment();
    std::vector<const IW4OatLightingSurface *> lightingBySurface(worldView->surfaceCount, nullptr);
    if (environment)
    {
        preview->iw4SunLights = environment->sunLights;
        preview->iw4WorldMaterials = environment->worldMaterials;
        for (const IW4OatLightingSurface &surface : environment->lightingSurfaces)
            if (surface.sourceSurfaceIndex < lightingBySurface.size())
                lightingBySurface[surface.sourceSurfaceIndex] = &surface;
    }
    preview->vertices.resize(worldView->renderVertices.size());
    preview->mins[0] = preview->mins[1] = preview->mins[2] = std::numeric_limits<float>::max();
    preview->maxs[0] = preview->maxs[1] = preview->maxs[2] = std::numeric_limits<float>::lowest();
    for (size_t vertexIndex = 0; vertexIndex < worldView->renderVertices.size(); ++vertexIndex)
    {
        const IW4OatRenderVertex &source = worldView->renderVertices[vertexIndex];
        PreviewVertex &target = preview->vertices[vertexIndex];
        for (size_t axis = 0; axis < 3; ++axis)
        {
            target.xyz[axis] = source.xyz[axis];
            preview->mins[axis] = std::min(preview->mins[axis], source.xyz[axis]);
            preview->maxs[axis] = std::max(preview->maxs[axis], source.xyz[axis]);
            target.normalCoord[axis] = source.normal[axis];
        }
        target.color = source.color;
        std::copy_n(source.tangent, 4, target.iw4Tangent);
        std::copy(source.texCoord, source.texCoord + 2, target.texCoord);
        std::copy(source.lightmapCoord, source.lightmapCoord + 2, target.lightmapCoord);
    }
    float geometryMins[3], geometryMaxs[3];
    std::copy(std::begin(preview->mins), std::end(preview->mins), geometryMins);
    std::copy(std::begin(preview->maxs), std::end(preview->maxs), geometryMaxs);
    float spawnMins[3] = { std::numeric_limits<float>::max(), std::numeric_limits<float>::max(), std::numeric_limits<float>::max() };
    float spawnMaxs[3] = { std::numeric_limits<float>::lowest(), std::numeric_limits<float>::lowest(), std::numeric_limits<float>::lowest() };
    uint32_t tdmFocusSpawnCount = 0;
    for (const T4OatSpawnPoint &spawn : worldView->spawnPoints)
    {
        std::string className = spawn.className;
        std::transform(className.begin(), className.end(), className.begin(),
            [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        if (className != "mp_tdm_spawn" && className != "mp_tdm_spawn_allies_start"
            && className != "mp_tdm_spawn_axis_start" && className != "mp_global_intermission")
            continue;
        bool finite = true;
        for (size_t axis = 0; axis < 3; ++axis)
            finite &= std::isfinite(spawn.origin[axis]);
        if (!finite)
            continue;
        ++tdmFocusSpawnCount;
        for (size_t axis = 0; axis < 3; ++axis)
        {
            spawnMins[axis] = std::min(spawnMins[axis], spawn.origin[axis]);
            spawnMaxs[axis] = std::max(spawnMaxs[axis], spawn.origin[axis]);
        }
    }
    if (tdmFocusSpawnCount)
    {
        constexpr float spawnCameraMargin = 256.0f;
        for (size_t axis = 0; axis < 3; ++axis)
        {
            preview->mins[axis] = spawnMins[axis] - spawnCameraMargin;
            preview->maxs[axis] = spawnMaxs[axis] + spawnCameraMargin;
        }
    }
    preview->textures.reserve(worldView->renderTextures.size());
    std::unique_ptr<T4IwdTextureReader> iw4ImageReader;
    size_t copiedIw4IwiBytes = 0;
    uint32_t copiedIw4IwiCount = 0;
    uint32_t missingIw4IwiCount = 0;
    for (const IW4OatRenderTexture &source : worldView->renderTextures)
    {
        PreviewTexture externalTexture{};
        const PreviewTexture *textureSource = nullptr;
        if (source.data.empty())
        {
            if (!iw4ImageReader)
                iw4ImageReader = std::make_unique<T4IwdTextureReader>(Dvar_GetString("fs_iw4path"));
            if (CopyExternalIw4Iwi(source, *iw4ImageReader, copiedIw4IwiBytes, externalTexture) == TextureSourceResult::Ready)
            {
                textureSource = &externalTexture;
                ++copiedIw4IwiCount;
            }
            else
                ++missingIw4IwiCount;
        }
        PreviewTexture texture{};
        if (textureSource)
            texture = std::move(externalTexture);
        else
        {
            texture.name = source.name;
            texture.width = source.width;
            texture.height = source.height;
            texture.mipCount = source.mipCount;
            texture.sourceFormat = source.format;
            texture.sourceMapType = source.mapType;
            texture.sourceResourceSize = static_cast<uint32_t>(std::min<size_t>(source.data.size(), UINT32_MAX));
            texture.format = static_cast<D3DFORMAT>(source.format);
            texture.sourceResult = source.width && source.height && source.mipCount && !source.data.empty()
                && IsSupportedTextureFormat(texture.format) ? TextureSourceResult::Ready : TextureSourceResult::Unsupported;
            texture.sourceImage = nullptr;
            texture.sourceByteCount = static_cast<uint32_t>(std::min<size_t>(source.data.size(), UINT32_MAX));
            texture.sourceExternalIwi = false;
            texture.sourceData = source.data;
            texture.gpuTexture = nullptr;
            texture.iw4EmbeddedCube = source.mapType == T4::MAPTYPE_CUBE;
        }
        preview->textures.push_back(std::move(texture));
    }

    struct OrderedSurface
    {
        PreviewSurface surface;
        std::vector<uint32_t> indices;
    };
    std::vector<OrderedSurface> orderedSurfaces;
    orderedSurfaces.reserve(worldView->renderSurfaces.size());
    const auto textureReady = [&](uint32_t index) {
        return index < preview->textures.size() && preview->textures[index].sourceResult == TextureSourceResult::Ready;
    };
    unsigned lightmappedSurfaces = 0, sunlitSurfaces = 0;
    for (const IW4OatRenderSurface &source : worldView->renderSurfaces)
    {
        if (!source.indexCount || source.firstIndex > worldView->renderIndices.size()
            || source.indexCount > worldView->renderIndices.size() - source.firstIndex
            || source.indexCount % 3 != 0)
            return false;
        OrderedSurface ordered{};
        PreviewSurface &surface = ordered.surface;
        surface.indexCount = source.indexCount;
        surface.textureIndex = textureReady(source.textureIndex) ? source.textureIndex : UINT32_MAX;
        surface.samplerState = source.samplerState;
        surface.stateBits0 = source.stateBits0;
        surface.stateBits1 = source.stateBits1;
        surface.fallbackStateBits0 = source.fallbackStateBits0;
        surface.fallbackStateBits1 = source.fallbackStateBits1;
        surface.lightmapPrimaryTexture = UINT32_MAX;
        surface.lightmapSecondaryTexture = UINT32_MAX;
        surface.lightingMode = T4BakedLightingMode::None;
        surface.skyPortal = environment && std::any_of(environment->skies.begin(), environment->skies.end(),
            [&](const IW4OatSky &sky) { return std::find(sky.sourceSurfaceIndices.begin(), sky.sourceSurfaceIndices.end(),
                source.sourceSurfaceIndex) != sky.sourceSurfaceIndices.end(); });
        surface.cameraVisible = !source.shadowOnly;
        surface.cameraRegion = source.isDecal ? T4::CAMERA_REGION_DECAL : T4::CAMERA_REGION_LIT;
        surface.castsSunShadow = source.hasShadowBuildTechnique && !surface.skyPortal;
        surface.hasShadowBuildTechnique = source.hasShadowBuildTechnique;
        surface.shadowStateBits0 = source.shadowStateBits0;
        surface.shadowStateBits1 = source.shadowStateBits1;
        surface.sourceSurfaceIndex = source.sourceSurfaceIndex;
        surface.sortKey = source.sortKey;
        surface.usesVertexLighting = source.usesVertexLighting;
        const auto *lighting = source.sourceSurfaceIndex < lightingBySurface.size()
            ? lightingBySurface[source.sourceSurfaceIndex] : nullptr;
        if (lighting && lighting->usesLightmap && textureReady(lighting->secondaryTextureIndex))
        {
            ++lightmappedSurfaces;
            surface.stateBits0 = lighting->stateBits0;
            surface.stateBits1 = lighting->stateBits1;
            surface.lightmapSecondaryTexture = lighting->secondaryTextureIndex;
            surface.lightingMode = T4BakedLightingMode::Lit;
            surface.iw4WorldMaterialIndex = lighting->materialIndex;
            surface.reflectionTexture = textureReady(lighting->reflectionTextureIndex) ? lighting->reflectionTextureIndex : UINT32_MAX;
            if (lighting->primaryLightIndex && textureReady(lighting->primaryTextureIndex))
            {
                ++sunlitSurfaces;
                surface.lightmapPrimaryTexture = lighting->primaryTextureIndex;
                surface.iw4PrimaryLightIndex = lighting->primaryLightIndex;
                surface.lightingMode = T4BakedLightingMode::LitSun;
            }
        }
        ordered.indices.assign(worldView->renderIndices.begin() + source.firstIndex,
            worldView->renderIndices.begin() + source.firstIndex + source.indexCount);
        orderedSurfaces.push_back(std::move(ordered));
    }
    const auto materialKey = [](const auto &surface) {
        return std::tie(surface.sortKey, surface.textureIndex, surface.samplerState, surface.stateBits0,
            surface.stateBits1, surface.fallbackStateBits0, surface.fallbackStateBits1, surface.lightmapPrimaryTexture,
            surface.lightmapSecondaryTexture, surface.iw4PrimaryLightIndex, surface.lightingMode, surface.usesVertexLighting,
            surface.iw4WorldMaterialIndex, surface.reflectionTexture, surface.skyPortal, surface.cameraVisible,
            surface.cameraRegion, surface.castsSunShadow, surface.hasShadowBuildTechnique,
            surface.shadowStateBits0, surface.shadowStateBits1);
    };
    std::stable_sort(orderedSurfaces.begin(), orderedSurfaces.end(), [&](const OrderedSurface &a, const OrderedSurface &b) {
        return materialKey(a.surface) < materialKey(b.surface);
    });
    preview->surfaces.reserve(orderedSurfaces.size());
    preview->indices.reserve(worldView->renderIndices.size());
    for (const OrderedSurface &ordered : orderedSurfaces)
    {
        PreviewSurface surface = ordered.surface;
        surface.firstIndex = static_cast<uint32_t>(preview->indices.size());
        preview->indices.insert(preview->indices.end(), ordered.indices.begin(), ordered.indices.end());
        if (preview->batches.empty() || materialKey(preview->batches.back()) != materialKey(surface))
        {
            PreviewBatch batch{};
            batch.textureIndex = surface.textureIndex;
            batch.samplerState = surface.samplerState;
            batch.stateBits0 = surface.stateBits0;
            batch.stateBits1 = surface.stateBits1;
            batch.fallbackStateBits0 = surface.fallbackStateBits0;
            batch.fallbackStateBits1 = surface.fallbackStateBits1;
            batch.firstIndex = surface.firstIndex;
            batch.lightmapPrimaryTexture = surface.lightmapPrimaryTexture;
            batch.lightmapSecondaryTexture = surface.lightmapSecondaryTexture;
            batch.lightingMode = surface.lightingMode;
            batch.iw4PrimaryLightIndex = surface.iw4PrimaryLightIndex;
            batch.usesVertexLighting = surface.usesVertexLighting;
            batch.sortKey = surface.sortKey;
            batch.iw4WorldMaterialIndex = surface.iw4WorldMaterialIndex;
            batch.skyPortal = surface.skyPortal;
            batch.reflectionTexture = surface.reflectionTexture;
            batch.cameraVisible = surface.cameraVisible;
            batch.cameraRegion = surface.cameraRegion;
            batch.castsSunShadow = surface.castsSunShadow;
            batch.hasShadowBuildTechnique = surface.hasShadowBuildTechnique;
            batch.shadowStateBits0 = surface.shadowStateBits0;
            batch.shadowStateBits1 = surface.shadowStateBits1;
            preview->batches.push_back(batch);
        }
        PreviewBatch &batch = preview->batches.back();
        batch.indexCount += surface.indexCount;
        ++batch.surfaceCount;
        preview->surfaces.push_back(surface);
    }
    unsigned iw4DepthModes[4]{};
    unsigned iw4DepthWrites = 0, iw4SkyBatches = 0;
    for (const PreviewBatch &batch : preview->batches)
    {
        ++iw4DepthModes[(batch.stateBits1 & T4::GFXS1_DEPTHTEST_MASK) >> T4::GFXS1_DEPTHTEST_SHIFT];
        iw4DepthWrites += (batch.stateBits1 & T4::GFXS1_DEPTHWRITE) != 0;
        iw4SkyBatches += batch.skyPortal;
    }
    Com_Printf(CON_CHANNEL_GFX, "IW4 world batch depth modes always/less/equal/lequal=[%u %u %u %u], writes=%u, sky=%u.\n",
        iw4DepthModes[0], iw4DepthModes[1], iw4DepthModes[2], iw4DepthModes[3], iw4DepthWrites, iw4SkyBatches);
    preview->worldIndexCount = static_cast<uint32_t>(preview->indices.size());
    preview->sourceSurfaceLookup.assign(worldView->surfaceCount, UINT32_MAX);
    for (size_t i = 0; i < preview->surfaces.size(); ++i)
    {
        const uint32_t sourceIndex = preview->surfaces[i].sourceSurfaceIndex;
        if (sourceIndex < preview->sourceSurfaceLookup.size())
            preview->sourceSurfaceLookup[sourceIndex] = static_cast<uint32_t>(i);
    }

    Com_Printf(CON_CHANNEL_SYSTEM,
        "IW4 preview geometry prepared from typed render view: %zu vertices, %zu indices, %zu images (%u external IWI payloads, %u missing), %zu material batches, %u lightmapped surfaces (%u directional primary light); camera focus uses %u TDM spawn/intermission points. Geometry bounds [%.1f %.1f %.1f]..[%.1f %.1f %.1f], focus bounds [%.1f %.1f %.1f]..[%.1f %.1f %.1f].\n",
        worldView->renderVertices.size(), preview->indices.size(), preview->textures.size(),
        copiedIw4IwiCount, missingIw4IwiCount, preview->batches.size(),
        lightmappedSurfaces, sunlitSurfaces, tdmFocusSpawnCount,
        geometryMins[0], geometryMins[1], geometryMins[2], geometryMaxs[0], geometryMaxs[1], geometryMaxs[2],
        preview->mins[0], preview->mins[1], preview->mins[2], preview->maxs[0], preview->maxs[1], preview->maxs[2]);
    {
        std::lock_guard<std::mutex> lock(s_payloadMutex);
        s_pendingWorld = std::move(preview);
    }
    return true;
}

bool R_T4Preview_SetWorld(const T4OatGfxWorldView *worldView)
{
    if (!worldView || !worldView->world || !worldView->vertices || !worldView->indices || !worldView->surfaces
        || !worldView->vertexCount || !worldView->indexCount || !worldView->surfaceCount)
    {
        return false;
    }
    const auto preparationStart = std::chrono::steady_clock::now();
    auto preview = std::make_shared<PreviewWorld>();
    static_assert(sizeof(T4::GfxWorldVertex) == 44, "Unexpected T4 world vertex size");
    preview->originalVertices.assign(worldView->vertices, worldView->vertices + worldView->vertexCount);
    preview->originalModelVertices.resize(worldView->vertexCount);
    preview->layerVertices.resize(worldView->vertexCount);
    std::vector<uint8_t> layerVertexAssigned(worldView->vertexCount, 0);
    preview->lightGrid = worldView->world->lightGrid;
    preview->hasSun = DB_T4OatGetSun(preview->sunColor, preview->sunDirection);
    if (preview->hasSun)
        Com_Printf(CON_CHANNEL_GFX, "T4 baked-light sun: color [%.3f %.3f %.3f], direction [%.3f %.3f %.3f].\n",
            preview->sunColor[0], preview->sunColor[1], preview->sunColor[2],
            preview->sunDirection[0], preview->sunDirection[1], preview->sunDirection[2]);
    preview->vertices.resize(worldView->vertexCount);
    preview->indices.reserve(worldView->indexCount);
    preview->surfaces.reserve(worldView->surfaceCount);
    const T4::GfxWorld &sourceWorld = *worldView->world;
    preview->hasAuthoredWater = worldView->waterCells && sourceWorld.waterMaterial;
    preview->waterMaterial = worldView->waterCells ? sourceWorld.waterMaterial : nullptr;
    preview->waterDirection = sourceWorld.waterDirection;
    if (preview->hasAuthoredWater && worldView->waterWidth
        && size_t(worldView->waterWidth) * worldView->waterHeight <= 1u << 22)
    {
        preview->waterCells.assign(worldView->waterCells,
            worldView->waterCells + size_t(worldView->waterWidth) * worldView->waterHeight);
        preview->waterMinX = worldView->waterMinX;
        preview->waterMinY = worldView->waterMinY;
        preview->waterWidth = worldView->waterWidth;
        preview->waterHeight = worldView->waterHeight;
    }
    const auto &waterBuffer0 = sourceWorld.waterBuffers[0];
    const auto &waterBuffer1 = sourceWorld.waterBuffers[1];
    if (worldView->waterCells)
    {
        Com_Printf(CON_CHANNEL_SYSTEM, "T4 renderer water grid: %u x %u cells, %zu triangles per near tile.\n",
            worldView->waterWidth, worldView->waterHeight, T4WaterNearIndices.size() / 3);
        Com_Printf(CON_CHANNEL_SYSTEM,
            "T4 renderer water cells copied into provider world (%zu cells, bounds %d..%d x %d..%d).\n",
            preview->waterCells.size(), preview->waterMinX,
            preview->waterMinX + static_cast<int>(preview->waterWidth), preview->waterMinY,
            preview->waterMinY + static_cast<int>(preview->waterHeight));
    }
    const auto describeWaterBuffer = [](const T4::GfxWaterBuffer &buffer, float sample[4])
    {
        std::fill(sample, sample + 4, 0.0f);
        if (buffer.buffer && buffer.bufferSize >= sizeof(float) * 4
            && (buffer.bufferSize % (sizeof(float) * 4)) == 0
            && buffer.bufferSize <= 64u * 1024u * 1024u)
        {
            const float *components = reinterpret_cast<const float *>(buffer.buffer);
            for (unsigned component = 0; component < 4; ++component)
                sample[component] = components[component];
        }
    };
    float waterSample0[4]{};
    float waterSample1[4]{};
    describeWaterBuffer(waterBuffer0, waterSample0);
    describeWaterBuffer(waterBuffer1, waterSample1);
    Com_Printf(CON_CHANNEL_GFX,
        "T4 world water source: direction=%.6f buffer0=%u bytes/%s [%g %g %g %g] buffer1=%u bytes/%s [%g %g %g %g] material=%s.\n",
        sourceWorld.waterDirection, waterBuffer0.bufferSize, waterBuffer0.buffer ? "present" : "null",
        waterSample0[0], waterSample0[1], waterSample0[2], waterSample0[3],
        waterBuffer1.bufferSize, waterBuffer1.buffer ? "present" : "null",
        waterSample1[0], waterSample1[1], waterSample1[2], waterSample1[3],
        sourceWorld.waterMaterial && sourceWorld.waterMaterial->info.name
            ? sourceWorld.waterMaterial->info.name : "<null>");
    const T4::Material *worldWaterMaterial = DB_T4OatResolveMaterial(sourceWorld.waterMaterial);
    const T4::MaterialTechniqueSet *worldWaterTechniqueSet = worldWaterMaterial
        ? DB_T4OatResolveTechniqueSet(worldWaterMaterial->techniqueSet) : nullptr;
    if (worldWaterMaterial)
    {
        Com_Printf(CON_CHANNEL_GFX,
            "T4 world water material: '%s' techniqueSet='%s' worldVertFormat=%u textures=%u constants=%u.\n",
            worldWaterMaterial->info.name ? worldWaterMaterial->info.name : "<unnamed>",
            worldWaterTechniqueSet && worldWaterTechniqueSet->name ? worldWaterTechniqueSet->name : "<null>",
            worldWaterTechniqueSet ? static_cast<unsigned char>(worldWaterTechniqueSet->worldVertFormat) : 0,
            worldWaterMaterial->textureCount, worldWaterMaterial->constantCount);
        if (worldWaterTechniqueSet)
        {
            for (unsigned techniqueIndex = 0; techniqueIndex < 59; ++techniqueIndex)
            {
                const T4::MaterialTechnique *technique = worldWaterTechniqueSet->techniques[techniqueIndex];
                if (!technique)
                    continue;
                const T4::MaterialPass *pass = technique->passCount ? &technique->passArray[0] : nullptr;
                Com_Printf(CON_CHANNEL_GFX,
                    "T4 world water technique[%u] '%s': passes=%u VS='%s' PS='%s' streams=%u args=%u.\n",
                    techniqueIndex, technique->name ? technique->name : "<unnamed>", technique->passCount,
                    pass && pass->vertexShader && pass->vertexShader->name ? pass->vertexShader->name : "<null>",
                    pass && pass->pixelShader && pass->pixelShader->name ? pass->pixelShader->name : "<null>",
                    pass && pass->vertexDecl ? pass->vertexDecl->streamCount : 0,
                    pass ? static_cast<unsigned>(pass->perPrimArgCount) + pass->perObjArgCount + pass->stableArgCount : 0);
                if (!pass || !technique->name || std::strcmp(technique->name, "water_dynamic_near") != 0)
                    continue;
                preview->waterNearPass = technique->passCount == 1 ? pass : nullptr;
                preview->waterNearTechniqueIndex = techniqueIndex;
                if (technique->passCount == 1 && pass->vertexShader && pass->pixelShader
                    && preview->waterNearVertexProgram.empty())
                {
                    const auto &vs = pass->vertexShader->prog.loadDef;
                    const auto &ps = pass->pixelShader->prog.loadDef;
                    if (vs.program && vs.programSize && ps.program && ps.programSize)
                    {
                        preview->waterNearVertexProgram.assign(vs.program, vs.program + vs.programSize);
                        preview->waterNearPixelProgram.assign(ps.program, ps.program + ps.programSize);
                        auto saveWaterDisassembly = [](const DWORD *program, const char *path)
                        {
                            if (!program) return;
                            ID3DXBuffer *disassembly = nullptr;
                            if (FAILED(D3DXDisassembleShader(program, FALSE, nullptr, &disassembly))
                                || !disassembly)
                                return;
                            if (std::FILE *file = std::fopen(path, "wb"))
                            {
                                std::fwrite(disassembly->GetBufferPointer(), 1,
                                    disassembly->GetBufferSize(), file);
                                std::fclose(file);
                            }
                            disassembly->Release();
                        };
                        saveWaterDisassembly(reinterpret_cast<const DWORD *>(vs.program),
                            "C:\\CODmashup\\Research\\T4WaterSubsystem\\water-near-vertex.asm");
                        saveWaterDisassembly(reinterpret_cast<const DWORD *>(ps.program),
                            "C:\\CODmashup\\Research\\T4WaterSubsystem\\water-near-pixel.asm");
                    }
                }
                if (pass->vertexDecl && pass->vertexDecl->streamCount <= 16)
                {
                    for (unsigned i = 0; i < pass->vertexDecl->streamCount; ++i)
                    {
                        const auto &route = pass->vertexDecl->routing.data[i];
                        Com_Printf(CON_CHANNEL_GFX, "T4 water vertex route %u: source=%u dest=%u.\n",
                            i, route.source, route.dest);
                    }
                }
                const unsigned argCount = pass->perPrimArgCount + pass->perObjArgCount + pass->stableArgCount;
                for (unsigned i = 0; pass->args && i < argCount; ++i)
                {
                    const auto &arg = pass->args[i];
                    if (arg.type == T4::MTL_ARG_CODE_VERTEX_CONST || arg.type == T4::MTL_ARG_CODE_PIXEL_CONST)
                        Com_Printf(CON_CHANNEL_GFX, "T4 water code constant: type=%u dest=%u code=%u row=%u count=%u.\n",
                            arg.type, arg.dest, arg.u.codeConst.index, arg.u.codeConst.firstRow, arg.u.codeConst.rowCount);
                    else if (arg.type == T4::MTL_ARG_CODE_PIXEL_SAMPLER)
                        Com_Printf(CON_CHANNEL_GFX, "T4 water code sampler: dest=%u code=%u.\n",
                            arg.dest, arg.u.codeSampler);
                }
            }
        }
    }
    // The GfxWorld water material supplies the generated near grid. The
    // authored wc/water_dynamic_makin surface material owns the native far
    // shader family used once those same generated tiles pass the 1,500-unit
    // cutoff in PC MP R_T4WaterSubmit (006C3520).
    const T4::Material *worldWaterFarMaterial = DB_T4OatFindMaterial("wc/water_dynamic_makin");
    const T4::MaterialTechniqueSet *worldWaterFarTechniqueSet = worldWaterFarMaterial
        ? DB_T4OatResolveTechniqueSet(worldWaterFarMaterial->techniqueSet) : nullptr;
    if (worldWaterFarMaterial && worldWaterFarTechniqueSet)
    {
        for (unsigned techniqueIndex = 0; techniqueIndex < 59; ++techniqueIndex)
        {
            const T4::MaterialTechnique *technique = worldWaterFarTechniqueSet->techniques[techniqueIndex];
            if (!technique || !technique->name || std::strcmp(technique->name, "water_dynamic_far") != 0
                || technique->passCount != 1)
                continue;
            preview->waterFarMaterial = worldWaterFarMaterial;
            preview->waterFarPass = &technique->passArray[0];
            preview->waterFarTechniqueIndex = techniqueIndex;
            const T4::MaterialPass &farPass = *preview->waterFarPass;
            Com_Printf(CON_CHANNEL_GFX,
                "T4 generated-water far shader VS='%s' PS='%s' streams=%u.\n",
                farPass.vertexShader && farPass.vertexShader->name ? farPass.vertexShader->name : "<null>",
                farPass.pixelShader && farPass.pixelShader->name ? farPass.pixelShader->name : "<null>",
                farPass.vertexDecl ? farPass.vertexDecl->streamCount : 0);
            if (farPass.vertexDecl && farPass.vertexDecl->streamCount <= 16)
                for (unsigned routeIndex = 0; routeIndex < farPass.vertexDecl->streamCount; ++routeIndex)
                {
                    const auto &route = farPass.vertexDecl->routing.data[routeIndex];
                    Com_Printf(CON_CHANNEL_GFX,
                        "T4 generated-water far vertex route %u: source=%u dest=%u.\n",
                        routeIndex, route.source, route.dest);
                }
            if (farPass.vertexShader && farPass.pixelShader)
            {
                const auto &vs = farPass.vertexShader->prog.loadDef;
                const auto &ps = farPass.pixelShader->prog.loadDef;
                if (vs.program && vs.programSize && ps.program && ps.programSize)
                {
                    preview->waterFarVertexProgram.assign(vs.program, vs.program + vs.programSize);
                    preview->waterFarPixelProgram.assign(ps.program, ps.program + ps.programSize);
                    auto saveWaterDisassembly = [](const DWORD *program, const char *path)
                    {
                        if (!program) return;
                        ID3DXBuffer *disassembly = nullptr;
                        if (FAILED(D3DXDisassembleShader(program, FALSE, nullptr, &disassembly))
                            || !disassembly)
                            return;
                        if (std::FILE *file = std::fopen(path, "wb"))
                        {
                            std::fwrite(disassembly->GetBufferPointer(), 1,
                                disassembly->GetBufferSize(), file);
                            std::fclose(file);
                        }
                        disassembly->Release();
                    };
                    saveWaterDisassembly(reinterpret_cast<const DWORD *>(vs.program),
                        "C:\\CODmashup\\Research\\T4WaterSubsystem\\water-far-vertex.asm");
                    saveWaterDisassembly(reinterpret_cast<const DWORD *>(ps.program),
                        "C:\\CODmashup\\Research\\T4WaterSubsystem\\water-far-pixel.asm");
                }
            }
            break;
        }
        Com_Printf(CON_CHANNEL_GFX,
            "T4 generated-water far material '%s' techniqueSet='%s' techniqueIndex=%u pass=%s.\n",
            worldWaterFarMaterial->info.name ? worldWaterFarMaterial->info.name : "<unnamed>",
            worldWaterFarTechniqueSet->name ? worldWaterFarTechniqueSet->name : "<unnamed>",
            preview->waterFarTechniqueIndex,
            preview->waterFarPass ? "water_dynamic_far" : "<missing water_dynamic_far>");
    }
    else
        Com_PrintWarning(CON_CHANNEL_GFX,
            "T4 generated-water far material wc/water_dynamic_makin or its technique set is unavailable.\n");
    if (sourceWorld.worldLodChainCount <= 4096
        && sourceWorld.worldLodInfoCount <= 65536
        && sourceWorld.worldLodSurfaceCount <= (1u << 20)
        && (!sourceWorld.worldLodChainCount || sourceWorld.worldLodChains)
        && (!sourceWorld.worldLodInfoCount || sourceWorld.worldLodInfos)
        && (!sourceWorld.worldLodSurfaceCount || sourceWorld.worldLodSurfaces)
        && sourceWorld.dpvs.sortedSurfIndex)
    {
        preview->worldLodChains.assign(sourceWorld.worldLodChains,
            sourceWorld.worldLodChains + sourceWorld.worldLodChainCount);
        preview->worldLodInfos.assign(sourceWorld.worldLodInfos,
            sourceWorld.worldLodInfos + sourceWorld.worldLodInfoCount);
        preview->worldLodSurfaces.assign(sourceWorld.worldLodSurfaces,
            sourceWorld.worldLodSurfaces + sourceWorld.worldLodSurfaceCount);
        preview->sortedSurfaceIndices.assign(sourceWorld.dpvs.sortedSurfIndex,
            sourceWorld.dpvs.sortedSurfIndex + worldView->surfaceCount);
    }
    else if (sourceWorld.worldLodChainCount || sourceWorld.worldLodInfoCount || sourceWorld.worldLodSurfaceCount)
    {
        Com_PrintWarning(CON_CHANNEL_GFX,
            "T4 world LOD data is incomplete or exceeds validated limits; authored distant surface chains are disabled.\n");
    }
    preview->uniqueMaterialCount = 0;
    preview->resolvedMaterialCount = 0;
    preview->unresolvedMaterialCount = 0;
    preview->unsupportedMaterialCount = 0;
    preview->unresolvedImageCount = 0;
    preview->unsupportedImageCount = 0;
    preview->skippedSurfaceCount = 0;
    preview->texturedSurfaceCount = 0;
    preview->missingTextureSurfaceCount = 0;
    preview->unsupportedTextureSurfaceCount = 0;
    preview->nonFiniteVertexCount = 0;
    preview->minReferencedIndexValue = std::numeric_limits<uint16_t>::max();
    preview->maxReferencedIndexValue = 0;
    preview->minReferencedVertexIndex = std::numeric_limits<uint32_t>::max();
    preview->maxReferencedVertexIndex = 0;
    preview->invalidIndexReferenceCount = 0;
    preview->degenerateTriangleCount = 0;
    preview->surfaceBoundsOutlierCount = 0;
    preview->textureUploadAttempted = false;
    uint32_t nonFiniteVertexCount = 0;
    for (int axis = 0; axis < 3; ++axis)
    {
        preview->mins[axis] = std::numeric_limits<float>::max();
        preview->maxs[axis] = std::numeric_limits<float>::lowest();
    }

    for (uint32_t vertexIndex = 0; vertexIndex < worldView->vertexCount; ++vertexIndex)
    {
        const T4::GfxWorldVertex &source = worldView->vertices[vertexIndex];
        PreviewVertex &target = preview->vertices[vertexIndex];
        for (int axis = 0; axis < 3; ++axis)
        {
            const float value = source.xyz[axis];
            if (!std::isfinite(value))
            {
                ++nonFiniteVertexCount;
                target.xyz[axis] = 0.0f;
                continue;
            }
            target.xyz[axis] = value;
            preview->mins[axis] = std::min(preview->mins[axis], value);
            preview->maxs[axis] = std::max(preview->maxs[axis], value);
        }
        for (int axis = 0; axis < 2; ++axis)
        {
            const float texCoord = source.texCoord[axis];
            target.texCoord[axis] = std::isfinite(texCoord) ? texCoord : 0.0f;
            target.lightmapCoord[axis] = std::isfinite(source.lmapCoord[axis]) ? source.lmapCoord[axis] : 0.0f;
        }
        target.color = source.color.packed;
        for (int axis = 0; axis < 3; ++axis)
            target.normalCoord[axis] = static_cast<float>(source.normal.array[axis]) * (1.0f / 127.0f) - 1.0f;
    }

    if (nonFiniteVertexCount)
    {
        Com_PrintError(CON_CHANNEL_ERROR, "T4 renderer validation: %u of %u vertices contain nonfinite coordinates; preview rejected.\n",
            nonFiniteVertexCount, worldView->vertexCount);
        return false;
    }
    preview->nonFiniteVertexCount = nonFiniteVertexCount;

    struct MaterialBinding
    {
        uint32_t textureIndex = T4_PREVIEW_NO_TEXTURE;
        uint8_t samplerState = 0;
        uint32_t stateBits0 = T4::GFXS0_ATEST_DISABLE;
        uint32_t stateBits1 = T4::GFXS1_DEPTHWRITE | T4::GFXS1_DEPTHTEST_LESS;
        uint32_t fallbackStateBits0 = T4::GFXS0_ATEST_DISABLE;
        uint32_t fallbackStateBits1 = T4::GFXS1_DEPTHWRITE | T4::GFXS1_DEPTHTEST_LESS;
        uint32_t shadowStateBits0 = T4::GFXS0_ATEST_DISABLE;
        uint32_t shadowStateBits1 = T4::GFXS1_DEPTHWRITE | T4::GFXS1_DEPTHTEST_LESS;
        T4BakedLightingMode lightingMode = T4BakedLightingMode::None;
        uint32_t originalMaterialIndex = UINT32_MAX;
        uint32_t floatZMaterialIndex = UINT32_MAX;
        uint32_t modelOriginalMaterialIndex = UINT32_MAX;
        bool sunLit = false;
        bool castsSunShadow = false;
        bool hasShadowBuildTechnique = false;
        uint8_t cameraRegion = T4::CAMERA_REGION_LIT;
        uint8_t sortKey = 0;
        enum class Result { Resolved, Unresolved, Unsupported } result = Result::Unresolved;
    };
    std::unordered_set<std::string> materialNames;
    std::unordered_set<const T4::Material *> visitedMaterials;
    std::unordered_map<const T4::Material *, MaterialBinding> materialBindings;
    std::unordered_set<const T4::Material *> loggedOffsetMaterials;
    std::unordered_map<const T4::GfxImage *, uint32_t> textureIndices;
    unsigned floatZTechniqueCount = 0;
    unsigned floatZSinglePassCount = 0;
    unsigned floatZCodeOnlyPassCount = 0;
    unsigned floatZArgumentSampleCount = 0;
    size_t copiedTextureBytes = 0;
    uint32_t loggedUnsupportedImageSamples = 0;
    T4IwdTextureReader iwiReader;
    auto cacheMaterialImage = [&](const T4::GfxImage *image) -> uint32_t
    {
        if (!image) return T4_PREVIEW_NO_TEXTURE;
        const auto existing = textureIndices.find(image);
        if (existing != textureIndices.end())
            return preview->textures[existing->second].sourceResult == TextureSourceResult::Ready ? existing->second : T4_PREVIEW_NO_TEXTURE;
        PreviewTexture texture{};
        texture.sourceResult = CopyTextureSource(image, iwiReader, copiedTextureBytes, texture);
        const uint32_t index = static_cast<uint32_t>(preview->textures.size());
        textureIndices.emplace(image, index);
        preview->textures.push_back(std::move(texture));
        return preview->textures[index].sourceResult == TextureSourceResult::Ready ? index : T4_PREVIEW_NO_TEXTURE;
    };

    if (worldView->world->reflectionProbeCount && worldView->world->reflectionProbes)
    {
        const uint32_t probeCount = std::min<uint32_t>(worldView->world->reflectionProbeCount, UINT8_MAX + 1u);
        preview->reflectionProbeTextureIndices.assign(probeCount, T4_PREVIEW_NO_TEXTURE);
        preview->reflectionProbeOrigins.resize(static_cast<size_t>(probeCount) * 3u);
        preview->reflectionProbeImages.resize(probeCount);
        for (uint32_t probeIndex = 0; probeIndex < probeCount; ++probeIndex)
        {
            const T4::GfxReflectionProbe &probe = worldView->world->reflectionProbes[probeIndex];
            for (unsigned axis = 0; axis < 3; ++axis)
                preview->reflectionProbeOrigins[static_cast<size_t>(probeIndex) * 3u + axis] = probe.origin[axis];

            const uint32_t textureIndex = cacheMaterialImage(probe.reflectionImage);
            if (textureIndex < preview->textures.size()
                && preview->textures[textureIndex].sourceMapType == T4::MAPTYPE_CUBE)
            {
                preview->reflectionProbeTextureIndices[probeIndex] = textureIndex;
            }
            else if (probe.reflectionImage)
            {
                Com_PrintWarning(CON_CHANNEL_GFX,
                    "T4 reflection probe %u image '%s' is unavailable or not a cube texture; native draws will use the black fallback.\n",
                    probeIndex, probe.reflectionImage->name ? probe.reflectionImage->name : "<unnamed>");
            }
        }
    }

    std::unordered_map<const T4::water_t *, uint32_t> waterIndices;
    auto cacheMaterialWater = [&](const T4::water_t *water) -> uint32_t
    {
        if (!water || !water->image || !water->H0 || !water->wTerm
            || !db::validation::WaterGridValid(water->M, water->N))
            return T4_PREVIEW_NO_TEXTURE;
        if (const auto existing = waterIndices.find(water); existing != waterIndices.end())
            return existing->second;

        auto native = std::make_shared<PreviewWater>();
        const int count = water->M * water->N;
        native->amplitudes.reserve(count);
        native->frequencies.reserve(count);
        for (int i = 0; i < count; ++i)
        {
            const auto &amplitude = water->H0[i];
            const float frequency = water->wTerm[i];
            if (!std::isfinite(amplitude.real) || !std::isfinite(amplitude.imag)
                || !std::isfinite(frequency) || frequency < 0.0f)
                return T4_PREVIEW_NO_TEXTURE;
            native->amplitudes.push_back({amplitude.real, amplitude.imag});
            native->frequencies.push_back(frequency);
        }
        native->simulation.H0 = native->amplitudes.data();
        native->simulation.wTerm = native->frequencies.data();
        native->simulation.M = water->M;
        native->simulation.N = water->N;
        native->simulation.image = &native->image;
        native->image.mapType = MAPTYPE_2D;
        native->image.width = static_cast<uint16_t>(water->M);
        native->image.height = static_cast<uint16_t>(water->N);

        PreviewTexture texture{};
        texture.name = water->image->name ? water->image->name : "<water>";
        texture.width = native->image.width;
        texture.height = native->image.height;
        texture.sourceMapType = T4::MAPTYPE_2D;
        texture.format = D3DFMT_L8;
        texture.sourceResult = TextureSourceResult::Ready;
        texture.water = std::move(native);
        const uint32_t index = static_cast<uint32_t>(preview->textures.size());
        preview->textures.push_back(std::move(texture));
        waterIndices.emplace(water, index);
        return index;
    };

    auto shaderConstantName = [](const DWORD *program, uint32_t destination)
    {
        std::string name;
        ID3DXConstantTable *table = nullptr;
        if (!program || FAILED(D3DXGetShaderConstantTable(program, &table)) || !table)
            return name;
        D3DXCONSTANTTABLE_DESC tableDesc{};
        if (SUCCEEDED(table->GetDesc(&tableDesc)))
        {
            for (unsigned i = 0; i < tableDesc.Constants; ++i)
            {
                D3DXCONSTANT_DESC desc{};
                UINT descCount = 1;
                D3DXHANDLE handle = table->GetConstant(nullptr, i);
                if (handle && SUCCEEDED(table->GetConstantDesc(handle, &desc, &descCount))
                    && desc.RegisterSet == D3DXRS_FLOAT4 && desc.Name
                    && destination >= desc.RegisterIndex
                    && destination < desc.RegisterIndex + desc.RegisterCount)
                {
                    name = desc.Name;
                    break;
                }
            }
        }
        table->Release();
        return name;
    };
    auto captureWaterArguments = [&](const T4::Material *argumentMaterial, const T4::MaterialPass *pass,
        std::vector<PreviewWaterShaderArgument> &arguments, const char *passLabel)
    {
        arguments.clear();
        if (!argumentMaterial || !pass || !pass->args || !pass->vertexShader || !pass->pixelShader)
            return false;
        const unsigned argCount = pass->perPrimArgCount + pass->perObjArgCount + pass->stableArgCount;
        arguments.reserve(argCount);
        bool bindingsReady = true;
        for (unsigned i = 0; i < argCount; ++i)
        {
            const T4::MaterialShaderArgument &source = pass->args[i];
            PreviewWaterShaderArgument argument{};
            argument.type = source.type;
            argument.dest = source.dest;
            if (source.type == T4::MTL_ARG_CODE_VERTEX_CONST
                || source.type == T4::MTL_ARG_CODE_PIXEL_CONST)
            {
                argument.code = source.u.codeConst.index;
                argument.firstRow = source.u.codeConst.firstRow;
                argument.rowCount = source.u.codeConst.rowCount;
                const DWORD *program = source.type == T4::MTL_ARG_CODE_VERTEX_CONST
                    ? reinterpret_cast<const DWORD *>(pass->vertexShader->prog.loadDef.program)
                    : reinterpret_cast<const DWORD *>(pass->pixelShader->prog.loadDef.program);
                argument.semantic = shaderConstantName(program, argument.dest);
            }
            else if (source.type == T4::MTL_ARG_CODE_PIXEL_SAMPLER)
                argument.code = source.u.codeSampler;
            else if (source.type == T4::MTL_ARG_MATERIAL_PIXEL_SAMPLER)
            {
                const T4::MaterialTextureDef *textureDef = nullptr;
                for (unsigned n = 0; argumentMaterial->textureTable && n < argumentMaterial->textureCount; ++n)
                    if (argumentMaterial->textureTable[n].nameHash == source.u.nameHash)
                    {
                        textureDef = &argumentMaterial->textureTable[n];
                        break;
                    }
                if (!textureDef || source.dest >= 16)
                    bindingsReady = false;
                else
                {
                    argument.textureIndex = textureDef->semantic == T4::TS_WATER_MAP
                        ? cacheMaterialWater(textureDef->u.water) : cacheMaterialImage(textureDef->u.image);
                    argument.samplerState = static_cast<uint8_t>(textureDef->samplerState.filter)
                        | (static_cast<uint8_t>(textureDef->samplerState.mipMap) << T4::SAMPLER_MIPMAP_SHIFT)
                        | (static_cast<uint8_t>(textureDef->samplerState.clampU) << T4::SAMPLER_CLAMP_U_SHIFT)
                        | (static_cast<uint8_t>(textureDef->samplerState.clampV) << T4::SAMPLER_CLAMP_V_SHIFT);
                    if (argument.textureIndex >= preview->textures.size())
                        bindingsReady = false;
                }
            }
            else if (source.type == T4::MTL_ARG_MATERIAL_PIXEL_CONST
                || source.type == T4::MTL_ARG_MATERIAL_VERTEX_CONST)
            {
                const T4::MaterialConstantDef *constant = nullptr;
                for (unsigned n = 0; argumentMaterial->constantTable && n < argumentMaterial->constantCount; ++n)
                    if (argumentMaterial->constantTable[n].nameHash == source.u.nameHash)
                    {
                        constant = &argumentMaterial->constantTable[n];
                        break;
                    }
                if (!constant)
                    bindingsReady = false;
                else
                    std::memcpy(argument.literal, constant->literal.v, sizeof(argument.literal));
            }
            else if (source.type == T4::MTL_ARG_LITERAL_PIXEL_CONST
                || source.type == T4::MTL_ARG_LITERAL_VERTEX_CONST)
            {
                if (!source.u.literalConst)
                    bindingsReady = false;
                else
                    std::memcpy(argument.literal, source.u.literalConst, sizeof(argument.literal));
            }
            else
                bindingsReady = false;
            arguments.push_back(std::move(argument));
        }
        if (!bindingsReady)
        {
            arguments.clear();
            Com_PrintWarning(CON_CHANNEL_GFX,
                "T4 native water %s pass has arguments that are not yet representable by the provider.\n", passLabel);
        }
        else
        {
            Com_Printf(CON_CHANNEL_GFX, "T4 native water %s pass captured %zu authored arguments and sampler bindings.\n",
                passLabel, arguments.size());
            for (const PreviewWaterShaderArgument &argument : arguments)
                if (argument.type == T4::MTL_ARG_CODE_VERTEX_CONST
                    || argument.type == T4::MTL_ARG_CODE_PIXEL_CONST)
                    Com_Printf(CON_CHANNEL_GFX,
                        "T4 water %s code binding: type=%u dest=%u code=%u semantic='%s' rows=%u.\n",
                        passLabel, argument.type, argument.dest, argument.code,
                        argument.semantic.c_str(), argument.rowCount);
        }
        return bindingsReady;
    };
    if (worldWaterMaterial && preview->waterNearPass)
        captureWaterArguments(worldWaterMaterial, preview->waterNearPass, preview->waterArguments, "near");
    if (preview->waterFarMaterial && preview->waterFarPass)
        captureWaterArguments(preview->waterFarMaterial, preview->waterFarPass, preview->waterFarArguments, "far");
    std::vector<PreviewLightmap> lightmaps;
    auto addLightmapTexture = [&](const T4::GfxImage *image, int lightmapIndex, const char *slot)
    {
        if (!image)
            return T4_PREVIEW_NO_TEXTURE;
        const auto existing = textureIndices.find(image);
        if (existing != textureIndices.end())
            return existing->second;

        PreviewTexture texture{};
        texture.sourceResult = CopyTextureSource(image, iwiReader, copiedTextureBytes, texture);
        if (texture.sourceResult != TextureSourceResult::Ready)
        {
            Com_PrintWarning(CON_CHANNEL_GFX,
                "T4 lightmap %d %s '%s' unavailable or unsupported (type %d, %ux%u, format %d, result %d).\n",
                lightmapIndex, slot, image->name ? image->name : "<unnamed>", texture.sourceMapType,
                texture.width, texture.height, texture.sourceFormat, static_cast<int>(texture.sourceResult));
            return T4_PREVIEW_NO_TEXTURE;
        }
        const uint32_t textureIndex = static_cast<uint32_t>(preview->textures.size());
        textureIndices.emplace(image, textureIndex);
        preview->textures.push_back(std::move(texture));
        return textureIndex;
    };
    if (worldView->world->lightmaps && worldView->world->lightmapCount > 0
        && worldView->world->lightmapCount <= 256)
    {
        lightmaps.resize(worldView->world->lightmapCount);
        for (int i = 0; i < worldView->world->lightmapCount; ++i)
        {
            lightmaps[i].primaryTexture = addLightmapTexture(worldView->world->lightmaps[i].primary, i, "primary");
            lightmaps[i].secondaryTexture = addLightmapTexture(worldView->world->lightmaps[i].secondary, i, "secondary");
        }
    }
    Com_Printf(CON_CHANNEL_SYSTEM, "T4 lightmaps: %d entries, %zu primary and %zu secondary images decoded.\n",
        worldView->world->lightmapCount,
        std::count_if(lightmaps.begin(), lightmaps.end(), [](const PreviewLightmap &l) { return l.primaryTexture != T4_PREVIEW_NO_TEXTURE; }),
        std::count_if(lightmaps.begin(), lightmaps.end(), [](const PreviewLightmap &l) { return l.secondaryTexture != T4_PREVIEW_NO_TEXTURE; }));
    uint32_t nonzeroFirstVertexSurfaces = 0;
    uint32_t nonzeroFirstVertexLocalRanges = 0;
    uint32_t nonzeroFirstVertexGlobalRanges = 0;
    uint32_t nonCameraWorldSurfaces = 0;
    uint32_t nonCameraShadowSurfaces = 0;
    uint32_t shadowCastSurfaceCount = 0;
    uint32_t shadowMaskMismatches = 0;
    uint32_t shadowMaterialWithoutTechnique = 0;
    const bool shadowMapDiagnostics = Dvar_GetInt("t4preview_shadowmapdiagnostics") != 0;
    const int shadowDataSurfaceIndex = Dvar_GetInt("t4preview_shadowdataindex");
    std::vector<uint32_t> cameraHiddenShadowSurfaceIndices;
    const auto *surfaceShadowMask = worldView->world->dpvs.surfaceCastsSunShadow;
    const uint32_t surfaceShadowMaskWordsNeeded = static_cast<uint32_t>((static_cast<uint64_t>(worldView->surfaceCount) + 31u) / 32u);
    const bool surfaceShadowMaskValid = surfaceShadowMask
        && worldView->world->dpvs.surfaceVisDataCount >= surfaceShadowMaskWordsNeeded;
    std::vector<uint8_t> inlineBrushSurfaceMask(worldView->surfaceCount, 0);
    if (worldView->world->models && worldView->world->modelCount > 0)
    {
        for (int modelIndex = 0; modelIndex < worldView->world->modelCount; ++modelIndex)
        {
            const T4::GfxBrushModel &model = worldView->world->models[modelIndex];
            const uint64_t endSurface = static_cast<uint64_t>(model.startSurfIndex) + model.surfaceCount;
            if (!model.surfaceCount || endSurface > worldView->surfaceCount)
                continue;
            std::fill(inlineBrushSurfaceMask.begin() + model.startSurfIndex,
                inlineBrushSurfaceMask.begin() + static_cast<size_t>(endSurface), 1);
        }
    }
    const uint32_t inlineBrushSourceSurfaceCount = static_cast<uint32_t>(
        std::count(inlineBrushSurfaceMask.begin(), inlineBrushSurfaceMask.end(), static_cast<uint8_t>(1)));
    Com_Printf(CON_CHANNEL_SYSTEM,
        "T4 inline brush surface ranges: retained source table coverage for %u/%u surfaces across %d brush models.\n",
        inlineBrushSourceSurfaceCount, worldView->surfaceCount, worldView->world->modelCount);
    uint32_t worldWaterSurfaceCount = 0;
    for (uint32_t surfaceIndex = 0; surfaceIndex < worldView->surfaceCount; ++surfaceIndex)
    {
        const T4::GfxSurface &surface = worldView->surfaces[surfaceIndex];
        const T4::Material *resolvedMaterial = DB_T4OatResolveMaterial(surface.material);
        if (resolvedMaterial && resolvedMaterial == worldWaterMaterial)
            ++worldWaterSurfaceCount;
        const bool cameraVisible = !resolvedMaterial || resolvedMaterial->cameraRegion != T4::CAMERA_REGION_NONE;
        const bool inlineBrushSurface = inlineBrushSurfaceMask[surfaceIndex] != 0;
        const bool sourceSurfaceCastFlag = (static_cast<uint8_t>(surface.flags) & 1u) != 0;
        const bool materialCastFlag = resolvedMaterial
            && (resolvedMaterial->info.gameFlags & T4::MTL_GAMEFLAG_CASTS_SHADOW) != 0;
        const bool hasShadowBuildTechnique = T4HasShadowBuildTechnique(resolvedMaterial);
        const bool materialCanCast = sourceSurfaceCastFlag && materialCastFlag && hasShadowBuildTechnique;
        bool castsSunShadow = materialCanCast;
        if (materialCastFlag && !hasShadowBuildTechnique)
            ++shadowMaterialWithoutTechnique;
        if (surfaceShadowMaskValid)
        {
            const bool storedMaskCast = (surfaceShadowMask[surfaceIndex >> 5] & (1u << (surfaceIndex & 31))) != 0;
            if (storedMaskCast != materialCanCast)
                ++shadowMaskMismatches;
            else
                castsSunShadow = storedMaskCast;
        }
        if (castsSunShadow)
            ++shadowCastSurfaceCount;
        if (!cameraVisible)
        {
            ++nonCameraWorldSurfaces;
            if (!castsSunShadow && !inlineBrushSurface)
                continue;
            if (castsSunShadow)
            {
                ++nonCameraShadowSurfaces;
                if (shadowMapDiagnostics)
                    cameraHiddenShadowSurfaceIndices.push_back(surfaceIndex);
            }
        }
        const T4::srfTriangles_t &triangles = surface.tris;
        const uint64_t triangleIndexCount = static_cast<uint64_t>(triangles.triCount) * 3;
        const uint64_t firstIndex = static_cast<uint32_t>(triangles.baseIndex);
        const uint64_t firstVertex = static_cast<uint32_t>(triangles.firstVertex);
        if (!triangles.triCount || !triangles.vertexCount || triangles.baseIndex < 0 || triangles.firstVertex < 0
            || firstIndex + triangleIndexCount > worldView->indexCount
            || firstVertex + triangles.vertexCount > worldView->vertexCount)
        {
            ++preview->skippedSurfaceCount;
            continue;
        }

        const size_t oldIndexCount = preview->indices.size();
        bool valid = true;
        bool allLocalIndices = true;
        bool allGlobalIndices = true;
        const float *surfaceMins = surface.bounds[0];
        const float *surfaceMaxs = surface.bounds[1];
        bool surfaceBoundsOutlier = false;
        for (uint64_t indexOffset = 0; indexOffset < triangleIndexCount; ++indexOffset)
        {
            const uint16_t localIndex = worldView->indices[firstIndex + indexOffset];
            preview->minReferencedIndexValue = std::min(preview->minReferencedIndexValue, localIndex);
            preview->maxReferencedIndexValue = std::max(preview->maxReferencedIndexValue, localIndex);
            if (localIndex >= triangles.vertexCount)
            {
                valid = false;
                ++preview->invalidIndexReferenceCount;
                allLocalIndices = false;
                continue;
            }
            if (localIndex < firstVertex || localIndex >= firstVertex + triangles.vertexCount)
                allGlobalIndices = false;

            const float *position = preview->vertices[firstVertex + localIndex].xyz;
            preview->minReferencedVertexIndex = std::min(preview->minReferencedVertexIndex,
                static_cast<uint32_t>(firstVertex + localIndex));
            preview->maxReferencedVertexIndex = std::max(preview->maxReferencedVertexIndex,
                static_cast<uint32_t>(firstVertex + localIndex));
            for (int axis = 0; axis < 3; ++axis)
            {
                if (std::isfinite(surfaceMins[axis]) && std::isfinite(surfaceMaxs[axis])
                    && (position[axis] < surfaceMins[axis] - 0.25f || position[axis] > surfaceMaxs[axis] + 0.25f))
                    surfaceBoundsOutlier = true;
            }
            preview->indices.push_back(static_cast<uint32_t>(firstVertex + localIndex));
        }
        if (!valid)
        {
            preview->indices.resize(oldIndexCount);
            ++preview->skippedSurfaceCount;
            continue;
        }

        if (firstVertex > 0)
        {
            ++nonzeroFirstVertexSurfaces;
            nonzeroFirstVertexLocalRanges += allLocalIndices;
            nonzeroFirstVertexGlobalRanges += allGlobalIndices;
        }
        preview->surfaceBoundsOutlierCount += surfaceBoundsOutlier;

        for (uint64_t indexOffset = 0; indexOffset < triangleIndexCount; indexOffset += 3)
        {
            const float *a = preview->vertices[preview->indices[oldIndexCount + indexOffset + 0]].xyz;
            const float *b = preview->vertices[preview->indices[oldIndexCount + indexOffset + 1]].xyz;
            const float *c = preview->vertices[preview->indices[oldIndexCount + indexOffset + 2]].xyz;
            const float ab[3] = { b[0] - a[0], b[1] - a[1], b[2] - a[2] };
            const float ac[3] = { c[0] - a[0], c[1] - a[1], c[2] - a[2] };
            float normal[3];
            Cross(ab, ac, normal);
            if (Dot(normal, normal) <= 1.0e-12f)
                ++preview->degenerateTriangleCount;
        }

        uint32_t textureIndex = T4_PREVIEW_NO_TEXTURE;
        uint8_t samplerState = 0;
        uint32_t stateBits0 = T4::GFXS0_ATEST_DISABLE;
        uint32_t stateBits1 = T4::GFXS1_DEPTHWRITE | T4::GFXS1_DEPTHTEST_LESS;
        MaterialBinding::Result materialResult = MaterialBinding::Result::Unresolved;
        if (resolvedMaterial)
        {
            if (resolvedMaterial->info.name && resolvedMaterial->info.name[0])
                materialNames.insert(resolvedMaterial->info.name);
            if (visitedMaterials.insert(resolvedMaterial).second)
            {
                MaterialBinding binding{};
                const auto *techniqueSet = DB_T4OatResolveTechniqueSet(resolvedMaterial->techniqueSet);
                binding.cameraRegion = resolvedMaterial->cameraRegion;
                binding.sortKey = resolvedMaterial->info.sortKey;
                binding.lightingMode = GetT4BakedLightingMode(resolvedMaterial, preview->hasSun);
                binding.sunLit = preview->hasSun && techniqueSet && techniqueSet->techniques[T4::TECHNIQUE_LIT_SUN];
                const uint32_t stateTechnique = IsT4SunLighting(binding.lightingMode) || binding.lightingMode == T4BakedLightingMode::SceneRefractive
                    ? T4::TECHNIQUE_LIT_SUN : T4::TECHNIQUE_LIT;
                GetT4MaterialStateBits(resolvedMaterial, binding.stateBits0, binding.stateBits1, stateTechnique);
                GetT4MaterialStateBits(resolvedMaterial, binding.fallbackStateBits0, binding.fallbackStateBits1, T4::TECHNIQUE_UNLIT);
                binding.hasShadowBuildTechnique = T4HasShadowBuildTechnique(resolvedMaterial);
                binding.castsSunShadow = binding.hasShadowBuildTechnique
                    && (resolvedMaterial->info.gameFlags & T4::MTL_GAMEFLAG_CASTS_SHADOW) != 0;
                if (binding.hasShadowBuildTechnique)
                    GetT4MaterialStateBits(resolvedMaterial, binding.shadowStateBits0, binding.shadowStateBits1,
                        T4ShadowBuildTechniqueType(), false);
                const T4::MaterialTechnique *floatZTechnique = techniqueSet
                    ? techniqueSet->techniques[T4::TECHNIQUE_BUILD_FLOAT_Z] : nullptr;
                if (floatZTechnique) ++floatZTechniqueCount;
                const T4::MaterialPass *floatZPass = floatZTechnique && floatZTechnique->passCount == 1
                    ? &floatZTechnique->passArray[0] : nullptr;
                if (floatZPass && floatZPass->vertexDecl && floatZPass->vertexShader && floatZPass->pixelShader
                    && floatZPass->vertexShader->prog.loadDef.program && floatZPass->pixelShader->prog.loadDef.program
                    && techniqueSet->worldVertFormat <= T4::MTL_WORLDVERT_TEX_5_NRM_3)
                {
                    ++floatZSinglePassCount;
                    const unsigned floatZArgCount = floatZPass->perPrimArgCount + floatZPass->perObjArgCount + floatZPass->stableArgCount;
                    bool supportsNativeFloatZ = floatZArgCount <= 16 && (!floatZArgCount || floatZPass->args);
                    for (unsigned argumentIndex = 0; supportsNativeFloatZ && argumentIndex < floatZArgCount; ++argumentIndex)
                    {
                        const auto &arg = floatZPass->args[argumentIndex];
                        const int sourceIndex = TranslateT4FloatZCodeConstant(
                            arg.u.codeConst.index, floatZPass->vertexShader, arg.dest);
                        const bool validCodeRows = sourceIndex >= CONST_SRC_FIRST_CODE_MATRIX
                            ? arg.u.codeConst.firstRow <= 3
                                && arg.u.codeConst.rowCount <= 4 - arg.u.codeConst.firstRow
                            : arg.u.codeConst.firstRow == 0 && arg.u.codeConst.rowCount == 1;
                        supportsNativeFloatZ = arg.type == T4::MTL_ARG_CODE_VERTEX_CONST
                            && arg.dest < 256 && arg.u.codeConst.rowCount > 0 && arg.u.codeConst.rowCount <= 4
                            && sourceIndex >= 0 && validCodeRows;
                    }
                    if (supportsNativeFloatZ)
                    {
                        ++floatZCodeOnlyPassCount;
                        if (floatZCodeOnlyPassCount <= 2)
                        {
                            Com_Printf(CON_CHANNEL_GFX, "T4 float-Z code arguments for %s (%u):\n",
                                resolvedMaterial->info.name ? resolvedMaterial->info.name : "<unnamed>", floatZArgCount);
                            for (unsigned argumentIndex = 0; argumentIndex < floatZArgCount; ++argumentIndex)
                            {
                                const auto &arg = floatZPass->args[argumentIndex];
                                Com_Printf(CON_CHANNEL_GFX,
                                    "  arg %u type %u dest %u T4 code %u first row %u rows %u.\n",
                                    argumentIndex, static_cast<unsigned>(arg.type), arg.dest, arg.u.codeConst.index,
                                    arg.u.codeConst.firstRow, arg.u.codeConst.rowCount);
                            }
                        }
                        PreviewFloatZMaterial nativeFloatZ{};
                        nativeFloatZ.pass = floatZPass;
                        nativeFloatZ.worldFormat = static_cast<uint8_t>(techniqueSet->worldVertFormat);
                        for (unsigned argumentIndex = 0; argumentIndex < floatZArgCount; ++argumentIndex)
                        {
                            const auto &arg = floatZPass->args[argumentIndex];
                            if (arg.type == T4::MTL_ARG_CODE_VERTEX_CONST
                                && arg.u.codeConst.index == T4::CONST_SRC_CODE_CODE_MESH_ARG_1
                                && !T4VertexShaderUsesFloat4Register(floatZPass->vertexShader, arg.dest))
                            {
                                nativeFloatZ.unusedCodeArgumentMask |= static_cast<uint16_t>(1u << argumentIndex);
                                static unsigned loggedUnusedFloatZArguments = 0;
                                if (loggedUnusedFloatZArguments < 2)
                                {
                                    Com_Printf(CON_CHANNEL_GFX,
                                        "T4 float-Z skips unread codeMeshArg1 at c%u for vertex shader %s (compiled instruction scan).\n",
                                        arg.dest, floatZPass->vertexShader->name ? floatZPass->vertexShader->name : "<unnamed>");
                                    ++loggedUnusedFloatZArguments;
                                }
                            }
                        }
                        GetT4MaterialStateBits(resolvedMaterial, nativeFloatZ.stateBits0, nativeFloatZ.stateBits1,
                            T4::TECHNIQUE_BUILD_FLOAT_Z, false);
                        binding.floatZMaterialIndex = static_cast<uint32_t>(preview->floatZMaterials.size());
                        preview->floatZMaterials.push_back(nativeFloatZ);
                    }
                    else if (floatZPass->args && floatZArgumentSampleCount < 6)
                    {
                        ++floatZArgumentSampleCount;
                        Com_Printf(CON_CHANNEL_GFX,
                            "T4 float-Z material sample %s: %u args, first type %u dest %u T4 code %u rows %u.\n",
                            resolvedMaterial->info.name ? resolvedMaterial->info.name : "<unnamed>", floatZArgCount,
                            static_cast<unsigned>(floatZPass->args[0].type), floatZPass->args[0].dest,
                            floatZPass->args[0].u.codeConst.index, floatZPass->args[0].u.codeConst.rowCount);
                    }
                }
                const T4::MaterialTextureDef *diffuseTexture = nullptr;
                const T4::MaterialTextureDef *genericTexture = nullptr;
                if (resolvedMaterial->textureTable)
                {
                    for (uint32_t textureDefIndex = 0; textureDefIndex < resolvedMaterial->textureCount; ++textureDefIndex)
                    {
                        const T4::MaterialTextureDef &textureDef = resolvedMaterial->textureTable[textureDefIndex];
                        if (textureDef.semantic == T4::TS_WATER_MAP || !textureDef.u.image)
                            continue;
                        if (textureDef.semantic == T4::TS_COLOR_MAP)
                        {
                            diffuseTexture = &textureDef;
                            break;
                        }
                        if (!genericTexture && textureDef.semantic == T4::TS_2D)
                            genericTexture = &textureDef;
                    }
                }
                if (!diffuseTexture)
                    diffuseTexture = genericTexture;

                if (diffuseTexture && diffuseTexture->u.image)
                {
                    const T4::GfxImage *image = diffuseTexture->u.image;
                    binding.samplerState = static_cast<uint8_t>(diffuseTexture->samplerState.filter)
                        | (static_cast<uint8_t>(diffuseTexture->samplerState.mipMap) << T4::SAMPLER_MIPMAP_SHIFT)
                        | (static_cast<uint8_t>(diffuseTexture->samplerState.clampU) << T4::SAMPLER_CLAMP_U_SHIFT)
                        | (static_cast<uint8_t>(diffuseTexture->samplerState.clampV) << T4::SAMPLER_CLAMP_V_SHIFT)
                        | (static_cast<uint8_t>(diffuseTexture->samplerState.clampW) << T4::SAMPLER_CLAMP_W_SHIFT);

                    auto imageEntry = textureIndices.find(image);
                    if (imageEntry == textureIndices.end())
                    {
                        PreviewTexture texture{};
                        texture.name = image->name ? image->name : "<unnamed T4 image>";
                        const TextureSourceResult sourceResult = CopyTextureSource(image, iwiReader, copiedTextureBytes, texture);
                        texture.sourceResult = sourceResult;
                        if (sourceResult != TextureSourceResult::Ready && loggedUnsupportedImageSamples < 8)
                        {
                            ++loggedUnsupportedImageSamples;
                            Com_Printf(CON_CHANNEL_SYSTEM,
                                "T4 diffuse image sample: '%s', mapType %d, D3D format %d, %ux%u, mips %u, payload %u bytes, result %d.\n",
                                texture.name.c_str(), texture.sourceMapType, texture.sourceFormat,
                                texture.width, texture.height, texture.mipCount, texture.sourceResourceSize,
                                static_cast<int>(sourceResult));
                        }
                        const uint32_t newTextureIndex = static_cast<uint32_t>(preview->textures.size());
                        preview->textures.push_back(std::move(texture));
                        textureIndices.emplace(image, newTextureIndex);
                        imageEntry = textureIndices.find(image);
                        if (sourceResult == TextureSourceResult::MissingData)
                            ++preview->unresolvedImageCount;
                        else if (sourceResult == TextureSourceResult::Unsupported)
                            ++preview->unsupportedImageCount;
                    }
                    const PreviewTexture &texture = preview->textures[imageEntry->second];
                    if (!texture.sourceData.empty())
                    {
                        binding.textureIndex = imageEntry->second;
                        binding.result = MaterialBinding::Result::Resolved;
                    }
                    else if (texture.sourceResult == TextureSourceResult::MissingData)
                        binding.result = MaterialBinding::Result::Unresolved;
                    else
                    {
                        binding.result = MaterialBinding::Result::Unsupported;
                    }
                }

                if (IsT4OriginalNormalDetail(binding.lightingMode))
                {
                    const T4::MaterialTechnique *technique = techniqueSet->techniques[stateTechnique];
                    const T4::MaterialPass *pass = technique && technique->passCount == 1 ? &technique->passArray[0] : nullptr;
                    PreviewOriginalMaterial original{};
                    original.pass = pass;
                    original.sceneRefractive = binding.lightingMode == T4BakedLightingMode::SceneRefractive;
                    original.worldFormat = static_cast<uint8_t>(techniqueSet->worldVertFormat);
                    original.customSamplers = pass ? pass->customSamplerFlags : 0;
                    bool usable = pass && pass->vertexDecl && pass->vertexShader && pass->pixelShader
                        && pass->vertexShader->prog.loadDef.program && pass->pixelShader->prog.loadDef.program
                        && original.worldFormat <= T4::MTL_WORLDVERT_TEX_5_NRM_3
                        && binding.result == MaterialBinding::Result::Resolved;
                    if (usable)
                    {
                        for (unsigned r=0; r<pass->vertexDecl->streamCount; ++r)
                        {
                            const auto &route=pass->vertexDecl->routing.data[r];
                            if (route.source == 9 && route.dest == 13) {original.hasScorchStream=true;continue;}
                            if (route.dest == 4 || route.dest >= 13 || route.source > 8
                                || (route.source == 5 && original.worldFormat < 1)
                                || (route.source == 6 && original.worldFormat < 6)
                                || (route.source == 7 && original.worldFormat != 2 && original.worldFormat != 4 && original.worldFormat != 5 && original.worldFormat != 7 && original.worldFormat != 8 && original.worldFormat != 10 && original.worldFormat != 11)
                                || (route.source == 8 && original.worldFormat != 5 && original.worldFormat != 8 && original.worldFormat != 11)) { usable=false; break; }
                        }
                    }
                    const unsigned argCount = pass ? pass->perPrimArgCount + pass->perObjArgCount + pass->stableArgCount : 0;
                    if (argCount && !pass->args) usable=false;
                    for (unsigned a = 0; usable && a < argCount; ++a)
                    {
                        const auto &arg = pass->args[a];
                        if (arg.type == T4::MTL_ARG_MATERIAL_PIXEL_SAMPLER)
                        {
                            const bool usesReflectionSlot = (original.customSamplers & (1u << T4::CUSTOM_SAMPLER_REFLECTION_PROBE)) != 0;
                            if (arg.dest >= 16 || (arg.dest == 1 && usesReflectionSlot)
                                || (!original.sceneRefractive && (arg.dest == 2 || arg.dest == 3))) { usable=false; break; }
                            const T4::MaterialTextureDef *tex = nullptr;
                            for (unsigned t=0; t<resolvedMaterial->textureCount; ++t)
                                if (resolvedMaterial->textureTable[t].nameHash == arg.u.nameHash) { tex=&resolvedMaterial->textureTable[t]; break; }
                            if (!tex) { usable=false; break; }
                            const uint32_t index = tex->semantic == T4::TS_WATER_MAP
                                ? cacheMaterialWater(tex->u.water) : cacheMaterialImage(tex->u.image);
                            if (index == T4_PREVIEW_NO_TEXTURE || preview->textures[index].sourceMapType != T4::MAPTYPE_2D) { usable=false; break; }
                            original.textures[arg.dest]=index; original.textureMask |= static_cast<uint16_t>(1u << arg.dest);
                            original.samplers[arg.dest]=static_cast<uint8_t>(tex->samplerState.filter)
                                | (static_cast<uint8_t>(tex->samplerState.mipMap) << T4::SAMPLER_MIPMAP_SHIFT)
                                | (static_cast<uint8_t>(tex->samplerState.clampU) << T4::SAMPLER_CLAMP_U_SHIFT)
                                | (static_cast<uint8_t>(tex->samplerState.clampV) << T4::SAMPLER_CLAMP_V_SHIFT);
                        }
                        else if (arg.type == T4::MTL_ARG_MATERIAL_VERTEX_CONST && original.sceneRefractive)
                        {
                            if (arg.dest >= 32) { usable=false; break; }
                            const T4::MaterialConstantDef *constant=nullptr;
                            for (unsigned c=0; resolvedMaterial->constantTable && c<resolvedMaterial->constantCount; ++c)
                                if (resolvedMaterial->constantTable[c].nameHash==arg.u.nameHash) { constant=&resolvedMaterial->constantTable[c]; break; }
                            if (!constant) { usable=false; break; }
                            std::memcpy(original.vertexConstants[arg.dest], constant->literal.v, sizeof(original.vertexConstants[arg.dest]));
                            original.vertexConstantMask |= 1u << arg.dest;
                        }
                        else if (arg.type == T4::MTL_ARG_MATERIAL_PIXEL_CONST)
                        {
                            if (arg.dest >= 32) { usable=false; break; }
                            const T4::MaterialConstantDef *constant=nullptr;
                            for (unsigned c=0; resolvedMaterial->constantTable && c<resolvedMaterial->constantCount; ++c)
                                if (resolvedMaterial->constantTable[c].nameHash==arg.u.nameHash) { constant=&resolvedMaterial->constantTable[c]; break; }
                            if (!constant) { usable=false; break; }
                            std::memcpy(original.constants[arg.dest], constant->literal.v, sizeof(original.constants[arg.dest]));
                            original.constantMask |= 1u << arg.dest;
                        }
                        else if (arg.type == T4::MTL_ARG_LITERAL_PIXEL_CONST)
                        {
                            if (arg.dest >= 32 || !arg.u.literalConst) { usable=false; break; }
                            std::memcpy(original.constants[arg.dest], *arg.u.literalConst, sizeof(original.constants[arg.dest]));
                            original.constantMask |= 1u << arg.dest;
                        }
                        else if (arg.type == T4::MTL_ARG_CODE_VERTEX_CONST)
                        {
                            if (arg.u.codeConst.index == T4::CONST_SRC_CODE_GAMETIME)
                            {
                                usable = arg.dest < 256 && arg.u.codeConst.firstRow == 0 && arg.u.codeConst.rowCount == 1;
                                continue;
                            }
                            if (arg.dest != 0 && arg.dest != 4 && arg.dest != 21 && arg.dest != 22
                                && !(original.sceneRefractive && (arg.dest == 17 || arg.dest == 18))) usable=false;
                        }
                        else if (arg.type == T4::MTL_ARG_CODE_PIXEL_SAMPLER)
                        {
                            // T4 scorch textures are irrelevant when the per-vertex scorch weight is zero.
                            if (original.sceneRefractive && arg.dest < 16 && arg.u.codeSampler == T4::TEXTURE_SRC_CODE_RAW_FLOATZ)
                                original.floatZSampler = static_cast<uint8_t>(arg.dest);
                            else if (original.sceneRefractive && arg.dest < 16 && arg.u.codeSampler == T4::TEXTURE_SRC_CODE_RESOLVED_POST_SUN)
                                original.sceneSampler = static_cast<uint8_t>(arg.dest);
                            else if (arg.dest >= 16 || arg.u.codeSampler < 31 || arg.u.codeSampler > 33 || !original.hasScorchStream) usable=false;
                            else original.inactiveScorchMask |= static_cast<uint16_t>(1u << arg.dest);
                        }
                        else if (arg.type == T4::MTL_ARG_CODE_PIXEL_CONST)
                        {
                            if (arg.u.codeConst.index == T4::CONST_SRC_CODE_GAMETIME)
                            {
                                usable = arg.dest < 224 && arg.u.codeConst.firstRow == 0 && arg.u.codeConst.rowCount == 1;
                                continue;
                            }
                            if (arg.dest != 0 && arg.dest != 17 && arg.dest != 18 && arg.dest != 19
                                && !(original.sceneRefractive && arg.dest == 5)) usable=false;
                        }
                        else usable=false;
                    }
                    if (original.sceneRefractive)
                    {
                        if (original.floatZSampler == UINT8_MAX || original.sceneSampler == UINT8_MAX
                            || original.floatZSampler == original.sceneSampler)
                            usable = false;
                        else if (original.textureMask & ((1u << original.floatZSampler) | (1u << original.sceneSampler)))
                            usable = false;
                    }
                    if (usable)
                    {
                        binding.originalMaterialIndex = static_cast<uint32_t>(preview->originalMaterials.size());
                        preview->originalMaterials.push_back(original);
                    }
                    else binding.lightingMode = T4BakedLightingMode::None;
                }

                switch (binding.result)
                {
                case MaterialBinding::Result::Resolved: ++preview->resolvedMaterialCount; break;
                case MaterialBinding::Result::Unsupported: ++preview->unsupportedMaterialCount; break;
                case MaterialBinding::Result::Unresolved: ++preview->unresolvedMaterialCount; break;
                }
                materialBindings.emplace(resolvedMaterial, binding);
            }

            const MaterialBinding &binding = materialBindings.at(resolvedMaterial);
            textureIndex = binding.textureIndex;
            samplerState = binding.samplerState;
            stateBits0 = binding.stateBits0;
            stateBits1 = binding.stateBits1;
            materialResult = binding.result;
            if (Dvar_GetInt("t4preview_materialdiagnostics") && (stateBits1 & T4::GFXS1_POLYGON_OFFSET_MASK)
                && loggedOffsetMaterials.emplace(resolvedMaterial).second)
                Com_Printf(CON_CHANNEL_SYSTEM, "T4 offset material %s at %.0f %.0f %.0f, state %08x.\n",
                    resolvedMaterial->info.name, (surface.bounds[0][0] + surface.bounds[1][0]) * 0.5f,
                    (surface.bounds[0][1] + surface.bounds[1][1]) * 0.5f,
                    (surface.bounds[0][2] + surface.bounds[1][2]) * 0.5f, stateBits1);
        }
        if (textureIndex != T4_PREVIEW_NO_TEXTURE)
            ++preview->texturedSurfaceCount;
        else if (materialResult == MaterialBinding::Result::Unsupported)
            ++preview->unsupportedTextureSurfaceCount;
        else
            ++preview->missingTextureSurfaceCount;
        bool skyPortal = false;
        if (worldView->world->skyStartSurfs && worldView->world->skySurfCount > 0
            && worldView->world->skySurfCount <= static_cast<int>(worldView->surfaceCount))
            for (int sky = 0; sky < worldView->world->skySurfCount; ++sky)
                skyPortal |= worldView->world->skyStartSurfs[sky] == static_cast<int>(surfaceIndex);
        const uint32_t lightmapIndex = static_cast<uint8_t>(surface.lightmapIndex);
        const PreviewLightmap lightmap = lightmapIndex < lightmaps.size() ? lightmaps[lightmapIndex] : PreviewLightmap{};
        T4BakedLightingMode lightingMode = T4BakedLightingMode::None;
        const auto materialBinding = resolvedMaterial ? materialBindings.find(resolvedMaterial) : materialBindings.end();
        if (materialBinding != materialBindings.end()
            && (lightmap.secondaryTexture != T4_PREVIEW_NO_TEXTURE || materialBinding->second.lightingMode == T4BakedLightingMode::SceneRefractive))
        {
            lightingMode = materialBinding->second.lightingMode;
            if (IsT4SunLighting(lightingMode) && lightmap.primaryTexture == T4_PREVIEW_NO_TEXTURE)
                lightingMode = T4BakedLightingMode::None;
        }
        if (IsT4SunLighting(lightingMode)
            && (lightmap.primaryTexture == T4_PREVIEW_NO_TEXTURE || !preview->hasSun))
            lightingMode = T4BakedLightingMode::None;
        if (lightmap.secondaryTexture == T4_PREVIEW_NO_TEXTURE && lightingMode != T4BakedLightingMode::SceneRefractive)
            lightingMode = T4BakedLightingMode::None;
        if (DB_IsT4CoopSession() && resolvedMaterial && resolvedMaterial->cameraRegion == T4::CAMERA_REGION_DECAL)
        {
            const auto *sourceSet = resolvedMaterial->techniqueSet;
            const auto *resolvedSet = DB_T4OatResolveTechniqueSet(sourceSet);
            const auto *lit = resolvedSet ? resolvedSet->techniques[T4::TECHNIQUE_LIT] : nullptr;
            const auto *sun = resolvedSet ? resolvedSet->techniques[T4::TECHNIQUE_LIT_SUN] : nullptr;
            Com_Printf(CON_CHANNEL_GFX, "T4 co-op decal: surface %u material '%s' technique '%s' resolved '%s' lit '%s' sun '%s' lightmap %u primary %u secondary %u selected %u.\n",
                surfaceIndex, resolvedMaterial->info.name ? resolvedMaterial->info.name : "<unnamed>",
                sourceSet && sourceSet->name ? sourceSet->name : "<missing>", resolvedSet && resolvedSet->name ? resolvedSet->name : "<missing>",
                lit && lit->name ? lit->name : "<missing>", sun && sun->name ? sun->name : "<missing>", lightmapIndex,
                lightmap.primaryTexture, lightmap.secondaryTexture, static_cast<unsigned>(lightingMode));
        }
        if (IsT4OriginalNormalDetail(lightingMode))
        {
            const auto &original = preview->originalMaterials[materialBinding->second.originalMaterialIndex];
            const unsigned format = original.worldFormat;
            if (format > 0)
            {
                static const unsigned stride[] = {0,8,12,16,20,24,24,28,32,32,36,40};
                const auto *data = reinterpret_cast<const uint8_t *>(worldView->world->vld.data);
                const int offset = triangles.vertexLayerData;
                bool layersOk = data && format < 12 && offset >= 0
                    && static_cast<uint64_t>(offset) + static_cast<uint64_t>(stride[format]) * triangles.vertexCount <= worldView->world->vertexLayerDataSize;
                std::vector<PreviewLayerVertex> incoming;
                if (layersOk)
                {
                    incoming.resize(triangles.vertexCount);
                    for (unsigned n=0; n<triangles.vertexCount; ++n)
                    {
                        const uint8_t *src=data + offset + stride[format]*n; auto &layer=incoming[n];
                        std::memcpy(layer.texCoords, src, format <= 2 ? 8 : 16);
                        if (format >= 6) std::memcpy(layer.additionalTexCoords, src+16, format <= 8 ? 8 : 16);
                        const unsigned transformOffset = format == 2 ? 8 : (format == 4 || format == 5) ? 16 : (format == 7 || format == 8) ? 24 : (format == 10 || format == 11) ? 32 : 0;
                        if (transformOffset) std::memcpy(layer.normalTransform0, src+transformOffset, 4);
                        if (format == 5 || format == 8 || format == 11) std::memcpy(layer.normalTransform1, src+transformOffset+4, 4);
                        const size_t vertex=firstVertex+n;
                        if (layerVertexAssigned[vertex] && std::memcmp(&preview->layerVertices[vertex], &layer, sizeof(layer)) != 0) {layersOk=false;break;}
                    }
                }
                if (layersOk)
                    for (unsigned n=0; n<triangles.vertexCount; ++n) {const size_t vertex=firstVertex+n; preview->layerVertices[vertex]=incoming[n];layerVertexAssigned[vertex]=1;}
                else lightingMode=T4BakedLightingMode::None;
            }
        }
        uint32_t reflectionTexture = T4_PREVIEW_NO_TEXTURE;
        const uint32_t reflectionIndex = static_cast<uint8_t>(surface.reflectionProbeIndex);
        if (IsT4OriginalNormalDetail(lightingMode)
            && (preview->originalMaterials[materialBinding->second.originalMaterialIndex].customSamplers & (1u << T4::CUSTOM_SAMPLER_REFLECTION_PROBE))
            && worldView->world->reflectionProbes && reflectionIndex < worldView->world->reflectionProbeCount)
            reflectionTexture = cacheMaterialImage(worldView->world->reflectionProbes[reflectionIndex].reflectionImage);
        if (IsT4OriginalNormalDetail(lightingMode)
            && (preview->originalMaterials[materialBinding->second.originalMaterialIndex].customSamplers & (1u << T4::CUSTOM_SAMPLER_REFLECTION_PROBE))
            && reflectionTexture == T4_PREVIEW_NO_TEXTURE)
            lightingMode = T4BakedLightingMode::None;
        uint32_t fallbackState1 = materialBinding != materialBindings.end() ? materialBinding->second.fallbackStateBits1 : stateBits1;
        // Some authored wall overlays are ordinary unlit blended world
        // surfaces, rather than CAMERA_REGION_DECAL surfaces. When such a
        // planar surface lies exactly on an opaque planar receiver, it needs
        // the same small depth bias as a decal. Use the actual geometry and
        // render state, never the asset name, and preserve stronger offsets.
        if (resolvedMaterial && lightingMode == T4BakedLightingMode::None
            && (stateBits0 & T4::GFXS0_BLENDOP_RGB_MASK) != 0
            && !(stateBits1 & T4::GFXS1_DEPTHWRITE)
            && !(stateBits1 & T4::GFXS1_POLYGON_OFFSET_MASK))
        {
            for (int axis = 0; axis < 3; ++axis)
            {
                if (std::fabs(surface.bounds[1][axis] - surface.bounds[0][axis]) > 0.001f) continue;
                for (uint32_t j = 0; j < worldView->surfaceCount; ++j)
                {
                    if (j == surfaceIndex) continue;
                    const auto &receiver = worldView->surfaces[j];
                    if (std::fabs(receiver.bounds[1][axis] - receiver.bounds[0][axis]) > 0.001f
                        || std::fabs(receiver.bounds[0][axis] - surface.bounds[0][axis]) > 0.001f) continue;
                    bool contains = true;
                    for (int other = 0; other < 3; ++other)
                        if (other != axis)
                            contains &= receiver.bounds[0][other] <= surface.bounds[0][other]
                                && receiver.bounds[1][other] >= surface.bounds[1][other];
                    if (!contains) continue;
                    const auto *receiverMaterial = DB_T4OatResolveMaterial(receiver.material);
                    if (!receiverMaterial) continue;
                    uint32_t receiverState0 = 0, receiverState1 = 0;
                    GetT4MaterialStateBits(receiverMaterial, receiverState0, receiverState1);
                    if (!IsT4OpaqueDepthWritingState(receiverState0, receiverState1)) continue;
                    stateBits1 = EnsureT4DecalPolygonOffset(stateBits1, true);
                    fallbackState1 = EnsureT4DecalPolygonOffset(fallbackState1, true);
                    break;
                }
                if (stateBits1 & T4::GFXS1_POLYGON_OFFSET_MASK) break;
            }
        }
        preview->surfaces.push_back({ static_cast<uint32_t>(oldIndexCount), static_cast<uint32_t>(triangleIndexCount),
            textureIndex, samplerState, stateBits0, stateBits1, lightmap.primaryTexture, lightmap.secondaryTexture,
            lightingMode, skyPortal, IsT4OriginalNormalDetail(lightingMode) ? materialBinding->second.originalMaterialIndex : UINT32_MAX, reflectionTexture,
            materialBinding != materialBindings.end() ? materialBinding->second.fallbackStateBits0 : stateBits0,
            fallbackState1,
            materialBinding != materialBindings.end() && materialBinding->second.sunLit,
            cameraVisible, castsSunShadow,
            materialBinding != materialBindings.end() ? materialBinding->second.shadowStateBits0 : stateBits0,
            materialBinding != materialBindings.end() ? materialBinding->second.shadowStateBits1 : stateBits1,
            materialBinding != materialBindings.end() && materialBinding->second.hasShadowBuildTechnique,
            UINT32_MAX,
            static_cast<uint8_t>(materialBinding != materialBindings.end()
                ? materialBinding->second.cameraRegion : T4::CAMERA_REGION_LIT),
            static_cast<uint8_t>(materialBinding != materialBindings.end() ? materialBinding->second.sortKey : 0),
            materialBinding != materialBindings.end() ? materialBinding->second.floatZMaterialIndex : UINT32_MAX });
        preview->surfaces.back().sourceSurfaceIndex = surfaceIndex;
    }
    preview->worldIndexCount = static_cast<uint32_t>(preview->indices.size());
    Com_Printf(CON_CHANNEL_SYSTEM,
        "T4 shadow eligibility: %u/%u world surfaces cast (surface flag + material CASTS_SHADOW + build technique); "
        "%u camera-hidden casters retained; DPVS mask %s, %u mask mismatches, %u casting materials lack the selected build technique.\n",
        shadowCastSurfaceCount, worldView->surfaceCount, nonCameraShadowSurfaces,
        surfaceShadowMaskValid ? "validated" : "unavailable; source flags used", shadowMaskMismatches,
        shadowMaterialWithoutTechnique);
    if (shadowMapDiagnostics)
    {
        const T4::GfxWorld &sourceWorld = *worldView->world;
        Com_Printf(CON_CHANNEL_SYSTEM,
            "T4 shadow-map source: world '%s', %u surfaces (%u static), mask pointer %s/count %u (element size %zu), sun light %u/%u, shadowGeom %s.\n",
            sourceWorld.name ? sourceWorld.name : "<unnamed>", worldView->surfaceCount,
            sourceWorld.dpvs.staticSurfaceCount, surfaceShadowMask ? "present" : "null",
            sourceWorld.dpvs.surfaceVisDataCount, sizeof(T4::raw_uint128), sourceWorld.sunPrimaryLightIndex,
            sourceWorld.primaryLightCount, sourceWorld.shadowGeom ? "present" : "null");
        for (uint32_t hiddenIndex : cameraHiddenShadowSurfaceIndices)
        {
            const T4::GfxSurface &surface = worldView->surfaces[hiddenIndex];
            const T4::Material *material = DB_T4OatResolveMaterial(surface.material);
            const bool storedMaskCast = surfaceShadowMaskValid
                && (surfaceShadowMask[hiddenIndex >> 5] & (1u << (hiddenIndex & 31))) != 0;
            Com_Printf(CON_CHANNEL_SYSTEM,
                "  T4 camera-hidden caster surface %u material '%s', flags 0x%x/gameFlags 0x%x, mask bit %u, primary light %u, %u triangles, bounds [%.1f %.1f %.1f]-[%.1f %.1f %.1f].\n",
                hiddenIndex, material && material->info.name ? material->info.name : "<missing>",
                static_cast<unsigned>(static_cast<uint8_t>(surface.flags)), material ? material->info.gameFlags : 0,
                storedMaskCast ? 1u : 0u, static_cast<unsigned>(static_cast<uint8_t>(surface.primaryLightIndex)),
                surface.tris.triCount, surface.bounds[0][0], surface.bounds[0][1], surface.bounds[0][2],
                surface.bounds[1][0], surface.bounds[1][1], surface.bounds[1][2]);
        }
        if (shadowDataSurfaceIndex >= 0 && static_cast<uint32_t>(shadowDataSurfaceIndex) < worldView->surfaceCount)
        {
            const uint32_t targetIndex = static_cast<uint32_t>(shadowDataSurfaceIndex);
            const T4::GfxSurface &surface = worldView->surfaces[targetIndex];
            const T4::Material *material = DB_T4OatResolveMaterial(surface.material);
            const bool storedMaskCast = surfaceShadowMaskValid
                && (surfaceShadowMask[targetIndex >> 5] & (1u << (targetIndex & 31))) != 0;
            const auto previewSurface = std::find_if(preview->surfaces.begin(), preview->surfaces.end(),
                [targetIndex](const PreviewSurface &candidate) { return candidate.sourceSurfaceIndex == targetIndex; });
            Com_Printf(CON_CHANNEL_SYSTEM,
                "T4 shadow-map target surface %u '%s': flags 0x%x/gameFlags 0x%x, cameraRegion %u, mask bit %u, triangles %u, preview %s.\n",
                targetIndex, material && material->info.name ? material->info.name : "<missing>",
                static_cast<unsigned>(static_cast<uint8_t>(surface.flags)), material ? material->info.gameFlags : 0,
                material ? static_cast<unsigned>(material->cameraRegion) : 0u, storedMaskCast ? 1u : 0u,
                surface.tris.triCount, previewSurface != preview->surfaces.end() ? "retained" : "omitted");
            if (sourceWorld.shadowGeom && sourceWorld.primaryLightCount <= 256)
            {
                for (uint32_t lightIndex = 0; lightIndex < sourceWorld.primaryLightCount; ++lightIndex)
                {
                    const T4::GfxShadowGeometry &geometry = sourceWorld.shadowGeom[lightIndex];
                    bool listed = false;
                    if (geometry.sortedSurfIndex)
                    {
                        for (uint32_t i = 0; i < geometry.surfaceCount; ++i)
                        {
                            if (geometry.sortedSurfIndex[i] == targetIndex)
                            {
                                listed = true;
                                break;
                            }
                        }
                    }
                    Com_Printf(CON_CHANNEL_SYSTEM,
                        "  T4 shadowGeom light %u: %u BSP surface indices, %u model indices; target membership %s.\n",
                        lightIndex, geometry.surfaceCount, geometry.smodelCount,
                        listed ? "yes" : "no");
                }
            }
            else
            {
                Com_Printf(CON_CHANNEL_SYSTEM, "  T4 shadowGeom target membership unavailable (null or excessive light count).\n");
            }
        }
        else if (shadowDataSurfaceIndex >= 0)
        {
            Com_Printf(CON_CHANNEL_SYSTEM, "T4 shadow-map target surface %d is outside surface count %u.\n",
                shadowDataSurfaceIndex, worldView->surfaceCount);
        }
    }
    Com_Printf(CON_CHANNEL_SYSTEM, "T4 camera visibility: %u world surfaces have no original camera region and are excluded from the color pass.\n", nonCameraWorldSurfaces);
    const size_t litSurfaceCount = std::count_if(preview->surfaces.begin(), preview->surfaces.end(),
        [](const PreviewSurface &surface) { return surface.lightingMode == T4BakedLightingMode::Lit || surface.lightingMode == T4BakedLightingMode::LitNormalDetail; });
    const size_t sunLitSurfaceCount = std::count_if(preview->surfaces.begin(), preview->surfaces.end(),
        [](const PreviewSurface &surface) { return IsT4SunLighting(surface.lightingMode); });
    Com_Printf(CON_CHANNEL_SYSTEM,
        "T4 baked-light selection: %zu secondary-only LIT surfaces, %zu primary-plus-secondary LIT_SUN surfaces, %zu diffuse-only compatibility surfaces.\n",
        litSurfaceCount, sunLitSurfaceCount, preview->surfaces.size() - litSurfaceCount - sunLitSurfaceCount);
    const size_t decalSurfaceCount = std::count_if(preview->surfaces.begin(), preview->surfaces.end(),
        [](const PreviewSurface &surface) { return surface.cameraRegion == T4::CAMERA_REGION_DECAL; });
    Com_Printf(CON_CHANNEL_SYSTEM,
        "T4 decal layers: %zu camera-region decal surfaces retained; layered after opaque surfaces and ordered by source material sort key with authored depth/blend state.\n",
        decalSurfaceCount);
    Com_Printf(CON_CHANNEL_SYSTEM,
        "T4 decal depth bias: polygon-offset level 1 is the minimum for all camera-region decal materials and converted FX decal marks; stronger authored offsets are preserved.\n");

    std::unordered_map<const T4::Material *, MaterialBinding> modelMaterialBindings;
    auto GetModelMaterialBinding = [&](const T4::Material *material) -> MaterialBinding
    {
        material = DB_T4OatResolveMaterial(material);
        if (!material)
            return {};
        const auto existingBinding = modelMaterialBindings.find(material);
        if (existingBinding != modelMaterialBindings.end())
            return existingBinding->second;

        if (material->info.name && material->info.name[0])
            materialNames.emplace(material->info.name);
        visitedMaterials.emplace(material);
        MaterialBinding binding{};
        binding.cameraRegion = material->cameraRegion;
        binding.sortKey = material->info.sortKey;
        // XModel materials without the original LIT_SUN technique still need
        // the shared sun-shadow receiver overlay. The model's base color pass
        // can remain UNLIT; its opaque, depth-writing fallback state is used
        // for the receiver eligibility and depth-matched draw.
        GetT4MaterialStateBits(material, binding.stateBits0, binding.stateBits1, T4::TECHNIQUE_LIT_SUN);
        GetT4MaterialStateBits(material, binding.fallbackStateBits0, binding.fallbackStateBits1, T4::TECHNIQUE_UNLIT);
        binding.sunLit = preview->hasSun
            && IsT4OpaqueDepthWritingState(binding.fallbackStateBits0, binding.fallbackStateBits1);
        binding.hasShadowBuildTechnique = T4HasShadowBuildTechnique(material);
        binding.castsSunShadow = binding.hasShadowBuildTechnique
            && (material->info.gameFlags & T4::MTL_GAMEFLAG_CASTS_SHADOW) != 0;
        if (binding.hasShadowBuildTechnique)
            GetT4MaterialStateBits(material, binding.shadowStateBits0, binding.shadowStateBits1,
                T4ShadowBuildTechniqueType(), false);
        const T4::MaterialTextureDef *diffuseTexture = nullptr;
        const T4::MaterialTextureDef *genericTexture = nullptr;
        if (material->textureTable)
        {
            for (uint32_t textureDefIndex = 0; textureDefIndex < material->textureCount; ++textureDefIndex)
            {
                const T4::MaterialTextureDef &textureDef = material->textureTable[textureDefIndex];
                if (textureDef.semantic == T4::TS_WATER_MAP || !textureDef.u.image)
                    continue;
                if (textureDef.semantic == T4::TS_COLOR_MAP)
                {
                    diffuseTexture = &textureDef;
                    break;
                }
                if (!genericTexture && textureDef.semantic == T4::TS_2D)
                    genericTexture = &textureDef;
            }
        }
        if (!diffuseTexture)
            diffuseTexture = genericTexture;

        if (diffuseTexture && diffuseTexture->u.image)
        {
            const T4::GfxImage *image = diffuseTexture->u.image;
            binding.samplerState = static_cast<uint8_t>(diffuseTexture->samplerState.filter)
                | (static_cast<uint8_t>(diffuseTexture->samplerState.mipMap) << T4::SAMPLER_MIPMAP_SHIFT)
                | (static_cast<uint8_t>(diffuseTexture->samplerState.clampU) << T4::SAMPLER_CLAMP_U_SHIFT)
                | (static_cast<uint8_t>(diffuseTexture->samplerState.clampV) << T4::SAMPLER_CLAMP_V_SHIFT)
                | (static_cast<uint8_t>(diffuseTexture->samplerState.clampW) << T4::SAMPLER_CLAMP_W_SHIFT);

            auto imageEntry = textureIndices.find(image);
            if (imageEntry == textureIndices.end())
            {
                PreviewTexture texture{};
                texture.name = image->name ? image->name : "<unnamed T4 image>";
                const TextureSourceResult sourceResult = CopyTextureSource(image, iwiReader, copiedTextureBytes, texture);
                texture.sourceResult = sourceResult;
                if (sourceResult != TextureSourceResult::Ready && loggedUnsupportedImageSamples < 8)
                {
                    ++loggedUnsupportedImageSamples;
                    Com_Printf(CON_CHANNEL_SYSTEM,
                        "T4 XModel diffuse image sample: '%s', mapType %d, D3D format %d, %ux%u, mips %u, payload %u bytes, result %d.\n",
                        texture.name.c_str(), texture.sourceMapType, texture.sourceFormat,
                        texture.width, texture.height, texture.mipCount, texture.sourceResourceSize,
                        static_cast<int>(sourceResult));
                }
                const uint32_t newTextureIndex = static_cast<uint32_t>(preview->textures.size());
                preview->textures.push_back(std::move(texture));
                textureIndices.emplace(image, newTextureIndex);
                imageEntry = textureIndices.find(image);
                if (sourceResult == TextureSourceResult::MissingData)
                    ++preview->unresolvedImageCount;
                else if (sourceResult == TextureSourceResult::Unsupported)
                    ++preview->unsupportedImageCount;
            }

            const PreviewTexture &texture = preview->textures[imageEntry->second];
            if (!texture.sourceData.empty())
            {
                binding.textureIndex = imageEntry->second;
                binding.result = MaterialBinding::Result::Resolved;
            }
            else if (texture.sourceResult == TextureSourceResult::Unsupported)
            {
                binding.result = MaterialBinding::Result::Unsupported;
            }
        }

        if (material->techniqueSet && binding.result == MaterialBinding::Result::Resolved)
        {
            const auto *technique=material->techniqueSet->techniques[T4::TECHNIQUE_LIT_SUN];
            const auto *pass=technique && technique->passCount == 1 ? &technique->passArray[0] : nullptr;
            PreviewOriginalMaterial original{}; original.pass=pass; original.isModel=true; original.worldFormat=128;
            original.customSamplers=pass ? pass->customSamplerFlags : 0;
            bool usable=pass && pass->vertexDecl && pass->vertexShader && pass->pixelShader
                && pass->vertexShader->prog.loadDef.program && pass->pixelShader->prog.loadDef.program;
            if(usable) for(unsigned r=0;r<pass->vertexDecl->streamCount;++r)
            {const auto &route=pass->vertexDecl->routing.data[r]; if(route.source>=5 || route.dest==4 || route.dest>=13){usable=false;break;}}
            const unsigned count=pass?pass->perPrimArgCount+pass->perObjArgCount+pass->stableArgCount:0;
            if(count && !pass->args) usable=false;
            for(unsigned a=0;usable && a<count;++a)
            {
                const auto &arg=pass->args[a];
                if(arg.type==T4::MTL_ARG_MATERIAL_PIXEL_SAMPLER)
                {
                    if(arg.dest>=16 || arg.dest==1){usable=false;break;}
                    const T4::MaterialTextureDef *tex=nullptr;
                    for(unsigned t=0;t<material->textureCount;++t)if(material->textureTable[t].nameHash==arg.u.nameHash){tex=&material->textureTable[t];break;}
                    if(!tex || tex->semantic==T4::TS_WATER_MAP){usable=false;break;}
                    const uint32_t texture=cacheMaterialImage(tex->u.image);
                    if(texture==T4_PREVIEW_NO_TEXTURE || preview->textures[texture].sourceMapType!=T4::MAPTYPE_2D){usable=false;break;}
                    original.textures[arg.dest]=texture;original.textureMask|=static_cast<uint16_t>(1u<<arg.dest);
                    original.samplers[arg.dest]=static_cast<uint8_t>(tex->samplerState.filter)
                        | (static_cast<uint8_t>(tex->samplerState.mipMap)<<T4::SAMPLER_MIPMAP_SHIFT)
                        | (static_cast<uint8_t>(tex->samplerState.clampU)<<T4::SAMPLER_CLAMP_U_SHIFT)
                        | (static_cast<uint8_t>(tex->samplerState.clampV)<<T4::SAMPLER_CLAMP_V_SHIFT);
                }
                else if(arg.type==T4::MTL_ARG_MATERIAL_PIXEL_CONST)
                {
                    if(arg.dest>=32){usable=false;break;} const T4::MaterialConstantDef *constant=nullptr;
                    for(unsigned c=0;material->constantTable && c<material->constantCount;++c)if(material->constantTable[c].nameHash==arg.u.nameHash){constant=&material->constantTable[c];break;}
                    if(!constant){usable=false;break;} std::memcpy(original.constants[arg.dest],constant->literal.v,sizeof(original.constants[arg.dest]));original.constantMask|=1u<<arg.dest;
                }
                else if(arg.type==T4::MTL_ARG_LITERAL_PIXEL_CONST)
                {if(arg.dest>=32 || !arg.u.literalConst){usable=false;break;}std::memcpy(original.constants[arg.dest],*arg.u.literalConst,sizeof(original.constants[arg.dest]));original.constantMask|=1u<<arg.dest;}
                else if(arg.type==T4::MTL_ARG_CODE_VERTEX_CONST)
                {if(arg.dest!=0 && arg.dest!=4 && arg.dest!=8 && arg.dest!=21 && arg.dest!=62)usable=false;}
                else if(arg.type==T4::MTL_ARG_CODE_PIXEL_CONST)
                {if(arg.dest!=0 && arg.dest!=5 && arg.dest!=17 && arg.dest!=18 && arg.dest!=19)usable=false;}
                else if(arg.type==T4::MTL_ARG_CODE_PIXEL_SAMPLER)
                {if(arg.u.codeSampler!=3 || arg.dest>=16 || original.modelLightingSampler!=UINT8_MAX)usable=false;else original.modelLightingSampler=static_cast<uint8_t>(arg.dest);}
                else usable=false;
            }
            if(original.modelLightingSampler==UINT8_MAX || (original.textureMask & (1u<<original.modelLightingSampler))) usable=false;
            if(usable){binding.modelOriginalMaterialIndex=static_cast<uint32_t>(preview->originalMaterials.size());preview->originalMaterials.push_back(original);}
        }

        switch (binding.result)
        {
        case MaterialBinding::Result::Resolved: ++preview->resolvedMaterialCount; break;
        case MaterialBinding::Result::Unsupported: ++preview->unsupportedMaterialCount; break;
        case MaterialBinding::Result::Unresolved: ++preview->unresolvedMaterialCount; break;
        }
        modelMaterialBindings.emplace(material, binding);
        return binding;
    };

    struct TempModelSurface
    {
        uint32_t textureIndex;
        uint8_t samplerState;
        uint32_t stateBits0;
        uint32_t stateBits1;
        uint32_t firstIndex;
        uint32_t indexCount;
        uint32_t originalMaterialIndex;
        uint32_t fallbackStateBits0, fallbackStateBits1;
        bool sunLit;
        bool cameraVisible;
        bool castsSunShadow;
        uint32_t shadowStateBits0, shadowStateBits1;
        bool hasShadowBuildTechnique;
        uint8_t cameraRegion;
        uint8_t sortKey;
    };
    const T4::GfxWorld &t4World = *worldView->world;
    std::unordered_map<const T4::XModel *, uint32_t> staticModelIndices;
    std::unordered_set<const T4::XModel *> unsupportedModels;
    std::unordered_set<std::string> staticModelNames;
    std::vector<uint32_t> modelIndexStream;
    uint32_t modelLightingValidCount = 0, modelGroundLightingCount = 0;
    uint32_t modelInstancesWithNames = 0;
    uint32_t modelInstancesWithGeometry = 0;
    uint32_t unsupportedModelReferences = 0;
    uint32_t namelessModelReferences = 0;
    uint32_t modelSurfaceCount = 0;
    uint32_t modelVertexCount = 0;
    uint64_t modelTriangleCount = 0;
    uint32_t modelTexturedSurfaceCount = 0;
    uint32_t modelFallbackSurfaceCount = 0;
    uint32_t placementBoundsChecked = 0;
    uint32_t placementBoundsMatched = 0;
    uint32_t placementBoundsMismatched = 0;
    float maximumPlacementBoundsError = 0.0f;

    // The world names an original T4 skybox XModel. Translate its first LOD
    // into the same provider geometry and texture cache as the map, retaining
    // its individual material layers. The camera-relative placement is set
    // by the native view when its records are drawn.
    const T4::XModel *skyModel = DB_T4OatFindXModel(t4World.skyBoxModel);
    if (skyModel && skyModel->surfs && skyModel->numLods && skyModel->materialHandles)
    {
        const auto &lod = skyModel->lodInfo[0];
        const uint32_t end = static_cast<uint32_t>(lod.surfIndex) + lod.numsurfs;
        if (end <= skyModel->numsurfs)
        {
            for (uint32_t s = lod.surfIndex; s < end; ++s)
            {
                const T4::XSurface &surface = skyModel->surfs[s];
                if (surface.deformed || !surface.vertCount || !surface.triCount || !surface.verts0 || !surface.triIndices)
                    continue;
                const MaterialBinding binding = GetModelMaterialBinding(skyModel->materialHandles[s]);
                if (binding.textureIndex == T4_PREVIEW_NO_TEXTURE)
                    continue;
                bool valid = true;
                for (uint32_t v = 0; v < surface.vertCount && valid; ++v)
                    for (int axis = 0; axis < 3; ++axis)
                        valid = valid && std::isfinite(surface.verts0[v].xyz.v[axis]);
                for (uint32_t t = 0; t < surface.triCount && valid; ++t)
                    for (int corner = 0; corner < 3; ++corner)
                        valid = valid && surface.triIndices[t].i[corner] < surface.vertCount;
                if (!valid) continue;
                const uint32_t firstVertex = static_cast<uint32_t>(preview->vertices.size());
                for (uint32_t v = 0; v < surface.vertCount; ++v)
                {
                    PreviewVertex target{};
                    for (int axis = 0; axis < 3; ++axis) target.xyz[axis] = surface.verts0[v].xyz.v[axis];
                    PackedTexCoords uv{};
                    uv.packed = surface.verts0[v].texCoord.packed;
                    Vec2UnpackTexCoords(uv, target.texCoord);
                    target.color = 0xFFFFFFFF;
                    preview->vertices.push_back(target);
                    preview->originalModelVertices.push_back(surface.verts0[v]);
                }
                const uint32_t firstIndex = static_cast<uint32_t>(modelIndexStream.size());
                for (uint32_t t = 0; t < surface.triCount; ++t)
                    for (int corner = 0; corner < 3; ++corner)
                        modelIndexStream.push_back(firstVertex + surface.triIndices[t].i[corner]);
                preview->skyBatches.push_back({ binding.textureIndex, binding.samplerState, 0,
                    binding.stateBits0, binding.stateBits1, firstIndex,
                    static_cast<uint32_t>(surface.triCount) * 3, 1 });
                preview->skyBatches.back().cameraRegion = binding.cameraRegion;
                preview->skyBatches.back().sortKey = binding.sortKey;
            }
        }
        if (!preview->skyBatches.empty() && std::isfinite(skyModel->radius) && skyModel->radius > 0.001f)
            preview->skyScale = 8192.0f / skyModel->radius;
    }
    Com_Printf(CON_CHANNEL_SYSTEM, "T4 world sky: model '%s', %zu textured layers, sky image '%s', %d portal surfaces.\n",
        t4World.skyBoxModel ? t4World.skyBoxModel : "<none>", preview->skyBatches.size(),
        t4World.skyImage && t4World.skyImage->name ? t4World.skyImage->name : "<none>", t4World.skySurfCount);

    T4OatExplodableBarrelAssets barrelAssets{};
    std::string barrelAssetError;
    std::vector<T4::GfxStaticModelDrawInst> compatibilityModelDrawInsts;
    std::vector<T4::GfxStaticModelInst> compatibilityModelInsts;
    std::unordered_set<std::string> preparedModelNames;
    unsigned unresolvedEntityModels = 0;
    auto prepareEntityModel = [&](const char *name) -> const T4::XModel *
    {
        const T4::XModel *model = DB_T4OatFindXModel(name);
        if (!model || !model->name || !model->surfs || !model->numsurfs || !model->numLods)
        {
            ++unresolvedEntityModels;
            return nullptr;
        }
        if (preparedModelNames.insert(model->name).second)
        {
            T4::GfxStaticModelDrawInst drawInst{};
            drawInst.model = const_cast<T4::XModel *>(model);
            drawInst.placement.scale = 1.0f;
            drawInst.placement.axis[0][0] = 1.0f;
            drawInst.placement.axis[1][1] = 1.0f;
            drawInst.placement.axis[2][2] = 1.0f;
            T4::GfxStaticModelInst bounds{};
            for (int axis = 0; axis < 3; ++axis)
            {
                bounds.mins[axis] = model->mins.v[axis];
                bounds.maxs[axis] = model->maxs.v[axis];
            }
            compatibilityModelDrawInsts.push_back(drawInst);
            compatibilityModelInsts.push_back(bounds);
        }
        return model;
    };
    std::vector<std::string> entityModelNames;
    DB_T4OatCollectEntityModelNames(entityModelNames);
    for (const auto &name : entityModelNames) prepareEntityModel(name.c_str());
    if (DB_T4OatGetExplodableBarrelAssets(barrelAssets, barrelAssetError))
        for (const auto &name : barrelAssets.modelNames) prepareEntityModel(name.c_str());

    const T4OatMapProviderView *mapProvider = DB_T4OatGetMapProviderView();
    const T4::clipMap_t *clipMap = mapProvider ? mapProvider->clipMap : nullptr;
    unsigned invalidDynamicPlacements = 0;
    std::vector<PendingMapDynamicModel> pendingMapDynamicModels;
    if (clipMap && clipMap->dynEntDefList[0])
    {
        for (unsigned i = 0; i < clipMap->dynEntCount[0]; ++i)
        {
            const auto &source = clipMap->dynEntDefList[0][i];
            if ((source.type != T4::DYNENT_TYPE_CLUTTER && source.type != T4::DYNENT_TYPE_DESTRUCT)
                || !source.xModel || !source.xModel->name) continue;
            const T4::XModel *model = prepareEntityModel(source.xModel->name);
            if (!model) continue;
            float quat[4], lengthSquared = 0.0f;
            bool valid = true;
            for (int j = 0; j < 4; ++j) { quat[j] = source.pose.quat[j]; valid &= std::isfinite(quat[j]); lengthSquared += quat[j] * quat[j]; }
            for (int j = 0; j < 3; ++j) valid &= std::isfinite(source.pose.origin[j]);
            if (!valid || !std::isfinite(lengthSquared) || lengthSquared < 1.0e-8f) { ++invalidDynamicPlacements; continue; }
            const float inverseLength = 1.0f / std::sqrt(lengthSquared);
            for (float &component : quat) component *= inverseLength;
            PendingMapDynamicModel request{};
            request.modelName = model->name;
            for (int j = 0; j < 3; ++j) request.origin[j] = source.pose.origin[j];
            UnitQuatToAxis(quat, request.axis);
            request.hasAxis = true;
            pendingMapDynamicModels.push_back(std::move(request));
        }
    }
    Com_Printf(CON_CHANNEL_SYSTEM, "T4 model preparation: %zu unique entity models, %zu original dynamic-entity visual placements pending model geometry, %u unresolved models, %u invalid placements; dynamic physics is not connected.\n",
        compatibilityModelDrawInsts.size(), pendingMapDynamicModels.size(), unresolvedEntityModels, invalidDynamicPlacements);

    if (t4World.dpvs.smodelCount > 100000
        || (t4World.dpvs.smodelCount && (!t4World.dpvs.smodelDrawInsts || !t4World.dpvs.smodelInsts)))
    {
        Com_PrintError(CON_CHANNEL_ERROR, "T4 XModel adapter: invalid GfxWorld static-model arrays; model rendering skipped.\n");
    }
    else
    {
        const uint32_t worldStaticModelCount = t4World.dpvs.smodelCount;
        const uint32_t combinedModelCount = worldStaticModelCount + static_cast<uint32_t>(compatibilityModelDrawInsts.size());
        for (uint32_t instanceIndex = 0; instanceIndex < combinedModelCount; ++instanceIndex)
        {
            const bool dynamicOnlyModel = instanceIndex >= worldStaticModelCount;
            const T4::GfxStaticModelDrawInst &sourceInstance = dynamicOnlyModel
                ? compatibilityModelDrawInsts[instanceIndex - worldStaticModelCount]
                : t4World.dpvs.smodelDrawInsts[instanceIndex];
            const T4::XModel *sourceModel = sourceInstance.model;
            if (!sourceModel || !sourceModel->name || !sourceModel->name[0])
            {
                ++namelessModelReferences;
                continue;
            }
            ++modelInstancesWithNames;
            staticModelNames.emplace(sourceModel->name);

            auto modelIndexEntry = staticModelIndices.find(sourceModel);
            if (modelIndexEntry == staticModelIndices.end() && unsupportedModels.find(sourceModel) == unsupportedModels.end())
            {
                PreviewStaticModel model{};
                model.name = sourceModel->name;
                model.radius = sourceModel->radius;
                model.lodCount = static_cast<uint8_t>(std::min<uint16_t>(sourceModel->numLods, 4));
                bool modelGeometryValid = sourceModel->lodRampType == T4::XMODEL_LOD_RAMP_RIGID
                    && model.lodCount > 0 && sourceModel->surfs && sourceModel->numsurfs > 0;

                for (uint32_t lodIndex = 0; modelGeometryValid && lodIndex < model.lodCount; ++lodIndex)
                {
                    const T4::XModelLodInfo &lod = sourceModel->lodInfo[lodIndex];
                    model.lodDistance[lodIndex] = lod.dist;
                    model.lodSurfaceCount[lodIndex] = lod.numsurfs;
                    const uint32_t firstSurface = lod.surfIndex;
                    const uint32_t endSurface = firstSurface + lod.numsurfs;
                    if (!lod.numsurfs || endSurface > sourceModel->numsurfs)
                        continue;

                    std::vector<uint32_t> lodIndices;
                    std::vector<TempModelSurface> lodSurfaces;
                    for (uint32_t modelSurfaceIndex = firstSurface; modelSurfaceIndex < endSurface; ++modelSurfaceIndex)
                    {
                        const T4::XSurface &surface = sourceModel->surfs[modelSurfaceIndex];
                        const T4::Material *sourceMaterial = sourceModel->materialHandles
                            ? DB_T4OatResolveMaterial(sourceModel->materialHandles[modelSurfaceIndex]) : nullptr;
                        const bool cameraVisible = !sourceMaterial || sourceMaterial->cameraRegion != T4::CAMERA_REGION_NONE;
                        const bool castsSunShadow = sourceMaterial && T4HasShadowBuildTechnique(sourceMaterial)
                            && (sourceMaterial->info.gameFlags & T4::MTL_GAMEFLAG_CASTS_SHADOW) != 0;
                        if (!cameraVisible && !castsSunShadow)
                            continue;
                        const uint64_t surfaceIndexCount = static_cast<uint64_t>(surface.triCount) * 3;
                        if (surface.deformed || !surface.vertCount || !surface.triCount || !surface.verts0 || !surface.triIndices
                            || surfaceIndexCount > std::numeric_limits<uint32_t>::max()
                            || preview->vertices.size() + surface.vertCount > std::numeric_limits<uint32_t>::max())
                            continue;

                        bool validSurface = true;
                        float surfaceMins[3] = { std::numeric_limits<float>::max(), std::numeric_limits<float>::max(), std::numeric_limits<float>::max() };
                        float surfaceMaxs[3] = { std::numeric_limits<float>::lowest(), std::numeric_limits<float>::lowest(), std::numeric_limits<float>::lowest() };
                        for (uint32_t vertexIndex = 0; vertexIndex < surface.vertCount; ++vertexIndex)
                        {
                            for (int axis = 0; axis < 3; ++axis)
                            {
                                const float value = surface.verts0[vertexIndex].xyz.v[axis];
                                validSurface = validSurface && std::isfinite(value);
                                surfaceMins[axis] = std::min(surfaceMins[axis], value);
                                surfaceMaxs[axis] = std::max(surfaceMaxs[axis], value);
                            }
                        }
                        for (uint32_t triangleIndex = 0; validSurface && triangleIndex < surface.triCount; ++triangleIndex)
                        {
                            for (uint32_t corner = 0; corner < 3; ++corner)
                                validSurface = validSurface && surface.triIndices[triangleIndex].i[corner] < surface.vertCount;
                        }
                        if (!validSurface)
                            continue;

                        const uint32_t firstVertex = static_cast<uint32_t>(preview->vertices.size());
                        const float zExtent = surfaceMaxs[2] - surfaceMins[2];
                        for (uint32_t vertexIndex = 0; vertexIndex < surface.vertCount; ++vertexIndex)
                        {
                            const T4::GfxPackedVertex &sourceVertex = surface.verts0[vertexIndex];
                            PreviewVertex targetVertex{};
                            for (int axis = 0; axis < 3; ++axis)
                                targetVertex.xyz[axis] = sourceVertex.xyz.v[axis];
                            PackedTexCoords packedTexCoords{};
                            packedTexCoords.packed = sourceVertex.texCoord.packed;
                            Vec2UnpackTexCoords(packedTexCoords, targetVertex.texCoord);
                            const float height = zExtent > 0.0001f
                                ? (targetVertex.xyz[2] - surfaceMins[2]) / zExtent : 0.5f;
                            targetVertex.color = HeightDebugColor(height);
                            preview->vertices.push_back(targetVertex);
                            preview->originalModelVertices.push_back(sourceVertex);
                        }

                        const uint32_t firstIndex = static_cast<uint32_t>(lodIndices.size());
                        for (uint32_t triangleIndex = 0; triangleIndex < surface.triCount; ++triangleIndex)
                        {
                            for (uint32_t corner = 0; corner < 3; ++corner)
                                lodIndices.push_back(firstVertex + surface.triIndices[triangleIndex].i[corner]);
                        }

                        const T4::Material *material = sourceMaterial;
                        const MaterialBinding binding = GetModelMaterialBinding(material);
                        if (sourceModel->name && std::strstr(sourceModel->name, "barrel"))
                            Com_Printf(CON_CHANNEL_SYSTEM,
                                "T4 barrel model material: model '%s' LOD %u surface %u material '%s' gameFlags 0x%x LIT_SUN %u receiverEligible %u fallbackState %08x/%08x texture '%s'.\n",
                                sourceModel->name, lodIndex, modelSurfaceIndex,
                                material && material->info.name ? material->info.name : "<missing>",
                                material ? material->info.gameFlags : 0,
                                material && material->techniqueSet && material->techniqueSet->techniques[T4::TECHNIQUE_LIT_SUN] ? 1u : 0u,
                                binding.sunLit ? 1u : 0u, binding.fallbackStateBits0, binding.fallbackStateBits1,
                                binding.textureIndex < preview->textures.size() ? preview->textures[binding.textureIndex].name.c_str() : "<none>");
                        if (binding.textureIndex != T4_PREVIEW_NO_TEXTURE)
                            ++modelTexturedSurfaceCount;
                        else
                        {
                            ++modelFallbackSurfaceCount;
                            if (Dvar_GetInt("t4preview_materialdiagnostics"))
                                Com_Printf(CON_CHANNEL_SYSTEM, "T4 missing model texture: %s, material %s, LOD %u.\n",
                                    sourceModel->name, material && material->info.name ? material->info.name : "<none>", lodIndex);
                        }
                        lodSurfaces.push_back({ binding.textureIndex, binding.samplerState,
                            binding.stateBits0, binding.stateBits1, firstIndex,
                            static_cast<uint32_t>(surfaceIndexCount), binding.modelOriginalMaterialIndex,
                            binding.fallbackStateBits0, binding.fallbackStateBits1, binding.sunLit, cameraVisible,
                            binding.castsSunShadow, binding.shadowStateBits0, binding.shadowStateBits1,
                            binding.hasShadowBuildTechnique, binding.cameraRegion, binding.sortKey });
                        ++modelSurfaceCount;
                        modelTriangleCount += surface.triCount;
                        modelVertexCount += surface.vertCount;
                    }

                    std::stable_sort(lodSurfaces.begin(), lodSurfaces.end(), [](const TempModelSurface &a, const TempModelSurface &b)
                    {
                        const bool aBlended = (a.stateBits0 & T4::GFXS0_BLENDOP_RGB_MASK) != 0;
                        const bool bBlended = (b.stateBits0 & T4::GFXS0_BLENDOP_RGB_MASK) != 0;
                        const bool aLayered = aBlended || a.cameraRegion == T4::CAMERA_REGION_DECAL;
                        const bool bLayered = bBlended || b.cameraRegion == T4::CAMERA_REGION_DECAL;
                        if (aLayered != bLayered)
                            return !aLayered;
                        if (a.sortKey != b.sortKey)
                            return a.sortKey < b.sortKey;
                        if (a.cameraRegion != b.cameraRegion)
                            return a.cameraRegion < b.cameraRegion;
                        if (a.textureIndex != b.textureIndex)
                            return a.textureIndex < b.textureIndex;
                        if (a.samplerState != b.samplerState)
                            return a.samplerState < b.samplerState;
                        if (a.stateBits0 != b.stateBits0)
                            return a.stateBits0 < b.stateBits0;
                        if (a.sunLit != b.sunLit)
                            return a.sunLit < b.sunLit;
                        if (a.cameraVisible != b.cameraVisible)
                            return a.cameraVisible < b.cameraVisible;
                        if (a.castsSunShadow != b.castsSunShadow)
                            return a.castsSunShadow < b.castsSunShadow;
                        if (a.hasShadowBuildTechnique != b.hasShadowBuildTechnique)
                            return a.hasShadowBuildTechnique < b.hasShadowBuildTechnique;
                        if (a.shadowStateBits0 != b.shadowStateBits0)
                            return a.shadowStateBits0 < b.shadowStateBits0;
                        if (a.shadowStateBits1 != b.shadowStateBits1)
                            return a.shadowStateBits1 < b.shadowStateBits1;
                        return a.stateBits1 < b.stateBits1;
                    });
                    for (const TempModelSurface &surface : lodSurfaces)
                    {
                        const uint32_t firstIndex = static_cast<uint32_t>(modelIndexStream.size());
                        modelIndexStream.insert(modelIndexStream.end(), lodIndices.begin() + surface.firstIndex,
                            lodIndices.begin() + surface.firstIndex + surface.indexCount);
                        if (model.batches.empty() || model.batches.back().lod != lodIndex
                            || model.batches.back().textureIndex != surface.textureIndex
                            || model.batches.back().samplerState != surface.samplerState
                            || model.batches.back().stateBits0 != surface.stateBits0
                            || model.batches.back().stateBits1 != surface.stateBits1
                            || model.batches.back().originalMaterialIndex != surface.originalMaterialIndex
                            || model.batches.back().sunLit != surface.sunLit
                            || model.batches.back().cameraVisible != surface.cameraVisible
                            || model.batches.back().castsSunShadow != surface.castsSunShadow
                            || model.batches.back().hasShadowBuildTechnique != surface.hasShadowBuildTechnique
                            || model.batches.back().shadowStateBits0 != surface.shadowStateBits0
                            || model.batches.back().shadowStateBits1 != surface.shadowStateBits1
                            || model.batches.back().fallbackStateBits0 != surface.fallbackStateBits0
                            || model.batches.back().fallbackStateBits1 != surface.fallbackStateBits1
                            || model.batches.back().cameraRegion != surface.cameraRegion
                            || model.batches.back().sortKey != surface.sortKey)
                        {
                            model.batches.push_back({ surface.textureIndex, surface.samplerState,
                                static_cast<uint8_t>(lodIndex), surface.stateBits0, surface.stateBits1,
                                firstIndex, surface.indexCount, 1, surface.originalMaterialIndex,
                                surface.fallbackStateBits0, surface.fallbackStateBits1, surface.sunLit, surface.cameraVisible,
                                surface.castsSunShadow, surface.shadowStateBits0, surface.shadowStateBits1,
                                surface.hasShadowBuildTechnique, surface.cameraRegion, surface.sortKey });
                        }
                        else
                        {
                            model.batches.back().indexCount += surface.indexCount;
                            ++model.batches.back().surfaceCount;
                        }
                    }
                }

                if (!modelGeometryValid || model.batches.empty())
                {
                    unsupportedModels.emplace(sourceModel);
                    ++unsupportedModelReferences;
                }
                else
                {
                    const uint32_t newModelIndex = static_cast<uint32_t>(preview->staticModels.size());
                    preview->staticModels.push_back(std::move(model));
                    preview->staticModelIndicesByName.try_emplace(
                        preview->staticModels.back().name, newModelIndex);
                    modelIndexEntry = staticModelIndices.emplace(sourceModel, newModelIndex).first;
                }
            }

            if (modelIndexEntry == staticModelIndices.end())
                continue;

            const T4::GfxStaticModelInst &sourceBounds = dynamicOnlyModel
                ? compatibilityModelInsts[instanceIndex - worldStaticModelCount]
                : t4World.dpvs.smodelInsts[instanceIndex];
            PreviewStaticModelInstance instance{};
            instance.modelIndex = modelIndexEntry->second;
            instance.dynamicOnly = dynamicOnlyModel;
            instance.castsSunShadow = dynamicOnlyModel || (sourceInstance.flags & 1) == 0;
            instance.scale = sourceInstance.placement.scale;
            instance.cullDistance = sourceInstance.cullDist;
            bool validPlacement = std::isfinite(instance.scale) && std::fabs(instance.scale) > 1.0e-6f;
            for (int axis = 0; axis < 3; ++axis)
            {
                instance.origin[axis] = sourceInstance.placement.origin[axis];
                validPlacement = validPlacement && std::isfinite(instance.origin[axis]);
                for (int basis = 0; basis < 3; ++basis)
                {
                    instance.axis[basis][axis] = sourceInstance.placement.axis[basis][axis];
                    validPlacement = validPlacement && std::isfinite(instance.axis[basis][axis]);
                }
            }
            if (!validPlacement)
            {
                ++unsupportedModelReferences;
                continue;
            }

            const T4::XModel &model = *sourceModel;
            for (int axis = 0; axis < 3; ++axis)
            {
                preview->staticModels[instance.modelIndex].mins[axis] = model.mins.v[axis];
                preview->staticModels[instance.modelIndex].maxs[axis] = model.maxs.v[axis];
            }
            float expectedMins[3] = { std::numeric_limits<float>::max(), std::numeric_limits<float>::max(), std::numeric_limits<float>::max() };
            float expectedMaxs[3] = { std::numeric_limits<float>::lowest(), std::numeric_limits<float>::lowest(), std::numeric_limits<float>::lowest() };
            bool validModelBounds = true;
            for (int axis = 0; axis < 3; ++axis)
                validModelBounds = validModelBounds && std::isfinite(model.mins.v[axis]) && std::isfinite(model.maxs.v[axis])
                    && model.mins.v[axis] <= model.maxs.v[axis];
            if (validModelBounds)
            {
                for (uint32_t corner = 0; corner < 8; ++corner)
                {
                    const float point[3] = {
                        corner & 1 ? model.maxs.v[0] : model.mins.v[0],
                        corner & 2 ? model.maxs.v[1] : model.mins.v[1],
                        corner & 4 ? model.maxs.v[2] : model.mins.v[2],
                    };
                    float transformed[3];
                    TransformStaticModelPoint(point, sourceInstance.placement, transformed);
                    for (int axis = 0; axis < 3; ++axis)
                    {
                        expectedMins[axis] = std::min(expectedMins[axis], transformed[axis]);
                        expectedMaxs[axis] = std::max(expectedMaxs[axis], transformed[axis]);
                    }
                }
                if (std::isfinite(sourceBounds.mins[0]) && std::isfinite(sourceBounds.maxs[0]))
                {
                    float boundsError = 0.0f;
                    for (int axis = 0; axis < 3; ++axis)
                    {
                        boundsError = std::max(boundsError, std::fabs(expectedMins[axis] - sourceBounds.mins[axis]));
                        boundsError = std::max(boundsError, std::fabs(expectedMaxs[axis] - sourceBounds.maxs[axis]));
                    }
                    maximumPlacementBoundsError = std::max(maximumPlacementBoundsError, boundsError);
                    ++placementBoundsChecked;
                    if (boundsError <= 1.0f)
                        ++placementBoundsMatched;
                    else
                        ++placementBoundsMismatched;
                }
            }
            for (int axis = 0; axis < 3; ++axis)
            {
                const bool validWorldBounds = std::isfinite(sourceBounds.mins[axis]) && std::isfinite(sourceBounds.maxs[axis])
                    && sourceBounds.mins[axis] <= sourceBounds.maxs[axis];
                instance.mins[axis] = validWorldBounds ? sourceBounds.mins[axis] : expectedMins[axis];
                instance.maxs[axis] = validWorldBounds ? sourceBounds.maxs[axis] : expectedMaxs[axis];
                if (!std::isfinite(instance.mins[axis]) || !std::isfinite(instance.maxs[axis])
                    || instance.mins[axis] > instance.maxs[axis])
                {
                    validPlacement = false;
                    break;
                }
            }
            if (!validPlacement)
            {
                ++unsupportedModelReferences;
                continue;
            }
            const uint32_t reflectionIndex=sourceInstance.reflectionProbeIndex;
            if (t4World.reflectionProbes && reflectionIndex<t4World.reflectionProbeCount)
                instance.reflectionTexture=cacheMaterialImage(t4World.reflectionProbes[reflectionIndex].reflectionImage);
            // Sample at the center of the validated world bounds used by the
            // renderer, including when the source bounds required a fallback.
            Vec3Avg(instance.mins, instance.maxs, instance.lightingOrigin);
            instance.primaryLight=sourceInstance.primaryLightIndex;instance.groundLighting=sourceBounds.groundLighting.packed;
            instance.lightingValid=BuildT4StaticModelLighting(t4World.lightGrid,instance.lightingOrigin,instance.primaryLight,instance.groundLighting,instance.lightingPixels,false);
            if(instance.lightingValid)++modelLightingValidCount;
            if(sourceBounds.groundLighting.packed)++modelGroundLightingCount;
            preview->staticModelInstances.push_back(instance);
            ++modelInstancesWithGeometry;
        }
    }

    const auto mapDynamicPrepareStart = std::chrono::steady_clock::now();
    preview->mapDynamicModels.reserve(pendingMapDynamicModels.size());
    uint32_t mapDynamicModelLookupMisses = 0;
    uint32_t mapDynamicLightingValid = 0;
    for (const PendingMapDynamicModel &request : pendingMapDynamicModels)
    {
        const auto modelIndexIt = preview->staticModelIndicesByName.find(request.modelName);
        if (modelIndexIt == preview->staticModelIndicesByName.end())
        {
            ++mapDynamicModelLookupMisses;
            continue;
        }
        const PreviewStaticModel &model = preview->staticModels[modelIndexIt->second];
        PreviewStaticModelInstance instance{};
        instance.modelIndex = modelIndexIt->second;
        instance.scale = 1.0f;
        instance.cullDistance = 0.0f;
        instance.reflectionTexture = UINT32_MAX;
        for (int axis = 0; axis < 3; ++axis)
        {
            instance.origin[axis] = request.origin[axis];
            instance.lightingOrigin[axis] = request.origin[axis];
            instance.mins[axis] = std::numeric_limits<float>::max();
            instance.maxs[axis] = std::numeric_limits<float>::lowest();
        }
        if (request.hasAxis) std::memcpy(instance.axis, request.axis, sizeof(instance.axis));
        else AnglesToAxis(request.angles, instance.axis);
        for (uint32_t corner = 0; corner < 8; ++corner)
        {
            const float point[3] = {
                corner & 1 ? model.maxs[0] : model.mins[0],
                corner & 2 ? model.maxs[1] : model.mins[1],
                corner & 4 ? model.maxs[2] : model.mins[2],
            };
            for (int axis = 0; axis < 3; ++axis)
            {
                const float value = request.origin[axis]
                    + point[0] * instance.axis[0][axis]
                    + point[1] * instance.axis[1][axis]
                    + point[2] * instance.axis[2][axis];
                instance.mins[axis] = std::min(instance.mins[axis], value);
                instance.maxs[axis] = std::max(instance.maxs[axis], value);
            }
        }
        instance.lightingValid = BuildT4StaticModelLighting(preview->lightGrid, instance.lightingOrigin,
            instance.primaryLight, instance.groundLighting, instance.lightingPixels, false);
        mapDynamicLightingValid += instance.lightingValid;
        preview->mapDynamicModels.push_back(instance);
    }
    Com_Printf(CON_CHANNEL_SYSTEM,
        "T4 map dynamic placements prepared once: %zu/%zu cached, %u model lookup misses, %u initial light-grid samples valid, %.2f ms.\n",
        preview->mapDynamicModels.size(), pendingMapDynamicModels.size(), mapDynamicModelLookupMisses,
        mapDynamicLightingValid,
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - mapDynamicPrepareStart).count());

    uint32_t alphaTestMaterialCount = 0;
    uint32_t alphaBlendMaterialCount = 0;
    uint32_t alphaMaterialSamples = 0;
    for (const auto &materialEntry : materialBindings)
    {
        const uint32_t stateBits0 = materialEntry.second.stateBits0;
        const bool alphaTest = (stateBits0 & T4::GFXS0_ATEST_DISABLE) == 0
            && (stateBits0 & T4::GFXS0_ATEST_MASK) != 0;
        const bool alphaBlend = (stateBits0 & T4::GFXS0_BLENDOP_RGB_MASK) != 0;
        alphaTestMaterialCount += alphaTest;
        alphaBlendMaterialCount += alphaBlend;
        if ((alphaTest || alphaBlend) && alphaMaterialSamples < 8)
        {
            ++alphaMaterialSamples;
            const T4::Material *material = materialEntry.first;
            Com_Printf(CON_CHANNEL_SYSTEM,
                "T4 material alpha sample: '%s' stateBits %08x/%08x, alpha-test %d, alpha-blend %d.\n",
                material && material->info.name ? material->info.name : "<unnamed>",
                stateBits0, materialEntry.second.stateBits1, alphaTest, alphaBlend);
        }
    }

    const size_t originalModelMaterials = std::count_if(preview->originalMaterials.begin(),preview->originalMaterials.end(),[](const PreviewOriginalMaterial &m){return m.isModel;});
    size_t originalModelBatches=0;for(const auto &m:preview->staticModels)for(const auto &b:m.batches)if(b.originalMaterialIndex!=UINT32_MAX)++originalModelBatches;
    Com_Printf(CON_CHANNEL_GFX, "T4 world water material is referenced by %u of %u ordinary world surfaces.\n",
        worldWaterSurfaceCount, worldView->surfaceCount);
    Com_Printf(CON_CHANNEL_SYSTEM,"T4 static-model lighting: %u/%zu placements have original light-grid or ground-lighting samples (%u ground-lit); %zu original materials and %zu model/LOD batches are compatible.\n",modelLightingValidCount,preview->staticModelInstances.size(),modelGroundLightingCount,originalModelMaterials,originalModelBatches);
    preview->uniqueMaterialCount = static_cast<uint32_t>(materialNames.size());
    if (preview->indices.empty() || preview->surfaces.empty())
        return false;

    Com_Printf(
        CON_CHANNEL_SYSTEM,
        "T4 renderer adapter: %zu/%u surfaces, %u/%u vertices, %zu/%u triangle indices, %u unique material names, %u invalid surfaces skipped.\n",
        preview->surfaces.size(), worldView->surfaceCount,
        worldView->vertexCount, worldView->vertexCount,
        preview->indices.size(), worldView->indexCount,
        preview->uniqueMaterialCount, preview->skippedSurfaceCount);
    Com_Printf(
        CON_CHANNEL_SYSTEM,
        "T4 geometry validation: vertex bounds [%.1f %.1f %.1f]..[%.1f %.1f %.1f], source index values %u..%u, referenced vertices %u..%u, nonfinite vertices %u, bad index refs %llu, zero-area triangles %llu, surface-bound outliers %u; nonzero-firstVertex surfaces %u (local ranges %u, global ranges %u).\n",
        preview->mins[0], preview->mins[1], preview->mins[2],
        preview->maxs[0], preview->maxs[1], preview->maxs[2],
        preview->minReferencedIndexValue == std::numeric_limits<uint16_t>::max() ? 0u : preview->minReferencedIndexValue,
        preview->maxReferencedIndexValue,
        preview->minReferencedVertexIndex == std::numeric_limits<uint32_t>::max() ? 0u : preview->minReferencedVertexIndex,
        preview->maxReferencedVertexIndex, preview->nonFiniteVertexCount,
        static_cast<unsigned long long>(preview->invalidIndexReferenceCount),
        static_cast<unsigned long long>(preview->degenerateTriangleCount),
        preview->surfaceBoundsOutlierCount,
        nonzeroFirstVertexSurfaces, nonzeroFirstVertexLocalRanges, nonzeroFirstVertexGlobalRanges);
    Com_Printf(CON_CHANNEL_SYSTEM,
        "T4 world components: %u static-model placements, %zu distinct referenced XModel names, %u static surfaces, %d brush models, %d sky surfaces; world bounds [%.1f %.1f %.1f]..[%.1f %.1f %.1f].\n",
        t4World.dpvs.smodelCount, staticModelNames.size(), t4World.dpvs.staticSurfaceCount,
        t4World.modelCount, t4World.skySurfCount,
        t4World.mins[0], t4World.mins[1], t4World.mins[2], t4World.maxs[0], t4World.maxs[1], t4World.maxs[2]);
    Com_Printf(CON_CHANNEL_SYSTEM,
        "T4 XModel adapter: %u/%u named placements with copied rigid geometry; %zu distinct rigid models with %u supported LOD surfaces, %u copied vertices, %llu triangles; %u named references lack supported geometry, %u references are nameless.\n",
        modelInstancesWithGeometry, modelInstancesWithNames, preview->staticModels.size(), modelSurfaceCount, modelVertexCount,
        static_cast<unsigned long long>(modelTriangleCount), unsupportedModelReferences, namelessModelReferences);
    Com_Printf(CON_CHANNEL_SYSTEM,
        "T4 XModel placement bounds: %u transformed model bounds checked against GfxStaticModelInst, %u within 1 unit, %u mismatches; maximum axis error %.3f.\n",
        placementBoundsChecked, placementBoundsMatched, placementBoundsMismatched, maximumPlacementBoundsError);
    Com_Printf(CON_CHANNEL_SYSTEM,
        "T4 XModel diffuse materials: %u model-LOD surfaces with original images, %u diagnostic fallback surfaces; image data shares the existing T4 texture cache.\n",
        modelTexturedSurfaceCount, modelFallbackSurfaceCount);
    Com_Printf(CON_CHANNEL_SYSTEM,
        "T4 material transparency state: %u unique material alpha-test states, %u alpha-blend states, selected from the T4 LIT/UNLIT state tables.\n",
        alphaTestMaterialCount, alphaBlendMaterialCount);
    Com_Printf(
        CON_CHANNEL_SYSTEM,
        "T4 material validation: %u unique names, %u resolved diffuse materials, %u unresolved, %u unsupported; %zu unique color images, %zu with resolved image data, %u unresolved, %u unsupported.\n",
        preview->uniqueMaterialCount, preview->resolvedMaterialCount, preview->unresolvedMaterialCount,
        preview->unsupportedMaterialCount, preview->textures.size(),
        preview->textures.size() - preview->unresolvedImageCount - preview->unsupportedImageCount,
        preview->unresolvedImageCount, preview->unsupportedImageCount);
    Com_Printf(CON_CHANNEL_SYSTEM,
        "T4 external IWI resolution: loaded %u image files directly from WaW IWD archives into memory; no assets extracted.\n",
        iwiReader.ImagesRead());
    Com_Printf(CON_CHANNEL_GFX,
        "T4 authored float-Z material scan: %u technique sets, %u one-pass shader techniques, %u code-only passes, %u complex pass samples.\n",
        floatZTechniqueCount, floatZSinglePassCount, floatZCodeOnlyPassCount, floatZArgumentSampleCount);

    std::vector<uint32_t> originalIndices = std::move(preview->indices);
    if (!preview->skyBatches.empty())
        preview->surfaces.erase(std::remove_if(preview->surfaces.begin(), preview->surfaces.end(),
            [](const PreviewSurface &surface) { return surface.skyPortal; }), preview->surfaces.end());
    std::stable_sort(preview->surfaces.begin(), preview->surfaces.end(), [](const PreviewSurface &a, const PreviewSurface &b)
    {
        const bool aBlended = (a.stateBits0 & T4::GFXS0_BLENDOP_RGB_MASK) != 0;
        const bool bBlended = (b.stateBits0 & T4::GFXS0_BLENDOP_RGB_MASK) != 0;
        const bool aLayered = aBlended || a.cameraRegion == T4::CAMERA_REGION_DECAL;
        const bool bLayered = bBlended || b.cameraRegion == T4::CAMERA_REGION_DECAL;
        if (aLayered != bLayered)
            return !aLayered;
        if (a.sortKey != b.sortKey)
            return a.sortKey < b.sortKey;
        if (a.cameraRegion != b.cameraRegion)
            return a.cameraRegion < b.cameraRegion;
        if (a.textureIndex != b.textureIndex)
            return a.textureIndex < b.textureIndex;
        if (a.lightmapPrimaryTexture != b.lightmapPrimaryTexture)
            return a.lightmapPrimaryTexture < b.lightmapPrimaryTexture;
        if (a.lightmapSecondaryTexture != b.lightmapSecondaryTexture)
            return a.lightmapSecondaryTexture < b.lightmapSecondaryTexture;
        if (a.lightingMode != b.lightingMode)
            return a.lightingMode < b.lightingMode;
        if (a.originalMaterialIndex != b.originalMaterialIndex)
            return a.originalMaterialIndex < b.originalMaterialIndex;
        if (a.floatZMaterialIndex != b.floatZMaterialIndex)
            return a.floatZMaterialIndex < b.floatZMaterialIndex;
        if (a.sunLit != b.sunLit)
            return a.sunLit < b.sunLit;
        if (a.reflectionTexture != b.reflectionTexture)
            return a.reflectionTexture < b.reflectionTexture;
        if (a.samplerState != b.samplerState)
            return a.samplerState < b.samplerState;
        if (a.stateBits0 != b.stateBits0)
            return a.stateBits0 < b.stateBits0;
        if (a.stateBits1 != b.stateBits1)
            return a.stateBits1 < b.stateBits1;
        if (a.cameraVisible != b.cameraVisible)
            return a.cameraVisible < b.cameraVisible;
        if (a.castsSunShadow != b.castsSunShadow)
            return a.castsSunShadow < b.castsSunShadow;
        if (a.hasShadowBuildTechnique != b.hasShadowBuildTechnique)
            return a.hasShadowBuildTechnique < b.hasShadowBuildTechnique;
        if (a.shadowStateBits0 != b.shadowStateBits0)
            return a.shadowStateBits0 < b.shadowStateBits0;
        return a.shadowStateBits1 < b.shadowStateBits1;
    });
    preview->sourceSurfaceLookup.assign(worldView->surfaceCount, UINT32_MAX);
    for (uint32_t retainedIndex = 0; retainedIndex < preview->surfaces.size(); ++retainedIndex)
    {
        const uint32_t sourceIndex = preview->surfaces[retainedIndex].sourceSurfaceIndex;
        if (sourceIndex < preview->sourceSurfaceLookup.size())
            preview->sourceSurfaceLookup[sourceIndex] = retainedIndex;
    }
    preview->indices.reserve(originalIndices.size());
    for (PreviewSurface &surface : preview->surfaces)
    {
        const uint32_t firstIndex = static_cast<uint32_t>(preview->indices.size());
        preview->indices.insert(preview->indices.end(), originalIndices.begin() + surface.firstIndex,
            originalIndices.begin() + surface.firstIndex + surface.indexCount);
        // The reordered index stream is the retained stream. Keep each surface's
        // range relative to it, so future per-surface submission can use it safely.
        surface.firstIndex = firstIndex;
        if (preview->batches.empty() || preview->batches.back().textureIndex != surface.textureIndex
            || preview->batches.back().samplerState != surface.samplerState
            || preview->batches.back().stateBits0 != surface.stateBits0
            || preview->batches.back().stateBits1 != surface.stateBits1
            || preview->batches.back().lightmapPrimaryTexture != surface.lightmapPrimaryTexture
            || preview->batches.back().lightmapSecondaryTexture != surface.lightmapSecondaryTexture
            || preview->batches.back().lightingMode != surface.lightingMode
            || preview->batches.back().sunLit != surface.sunLit
            || preview->batches.back().originalMaterialIndex != surface.originalMaterialIndex
            || preview->batches.back().floatZMaterialIndex != surface.floatZMaterialIndex
            || preview->batches.back().reflectionTexture != surface.reflectionTexture
            || preview->batches.back().fallbackStateBits0 != surface.fallbackStateBits0
            || preview->batches.back().fallbackStateBits1 != surface.fallbackStateBits1
            || preview->batches.back().cameraVisible != surface.cameraVisible
            || preview->batches.back().castsSunShadow != surface.castsSunShadow
            || preview->batches.back().hasShadowBuildTechnique != surface.hasShadowBuildTechnique
            || preview->batches.back().shadowStateBits0 != surface.shadowStateBits0
            || preview->batches.back().shadowStateBits1 != surface.shadowStateBits1
            || preview->batches.back().cameraRegion != surface.cameraRegion
            || preview->batches.back().sortKey != surface.sortKey)
        {
            preview->batches.push_back({ surface.textureIndex, surface.samplerState,
                surface.stateBits0, surface.stateBits1, firstIndex, surface.indexCount, 1,
                surface.lightmapPrimaryTexture, surface.lightmapSecondaryTexture, surface.lightingMode, surface.originalMaterialIndex, surface.reflectionTexture,
                surface.fallbackStateBits0, surface.fallbackStateBits1, surface.sunLit,
                surface.cameraVisible, surface.castsSunShadow, surface.shadowStateBits0,
                surface.shadowStateBits1, surface.hasShadowBuildTechnique, surface.cameraRegion, surface.sortKey,
                surface.floatZMaterialIndex });
        }
        else
        {
            preview->batches.back().indexCount += surface.indexCount;
            ++preview->batches.back().surfaceCount;
        }
    }
    const uint32_t firstModelIndex = static_cast<uint32_t>(preview->indices.size());
    preview->indices.insert(preview->indices.end(), modelIndexStream.begin(), modelIndexStream.end());
    for (PreviewModelBatch &batch : preview->skyBatches)
        batch.firstIndex += firstModelIndex;
    for (PreviewStaticModel &model : preview->staticModels)
    {
        for (PreviewModelBatch &batch : model.batches)
            batch.firstIndex += firstModelIndex;
    }
    if (shadowMapDiagnostics && shadowDataSurfaceIndex >= 0
        && static_cast<uint32_t>(shadowDataSurfaceIndex) < worldView->surfaceCount)
    {
        const uint32_t targetIndex = static_cast<uint32_t>(shadowDataSurfaceIndex);
        const auto targetSurface = std::find_if(preview->surfaces.begin(), preview->surfaces.end(),
            [targetIndex](const PreviewSurface &candidate) { return candidate.sourceSurfaceIndex == targetIndex; });
        if (targetSurface != preview->surfaces.end())
        {
            const uint32_t targetEnd = targetSurface->firstIndex + targetSurface->indexCount;
            const auto targetBatch = std::find_if(preview->batches.begin(), preview->batches.end(),
                [targetSurface, targetEnd](const PreviewBatch &batch)
                {
                    return targetSurface->firstIndex >= batch.firstIndex
                        && targetEnd <= batch.firstIndex + batch.indexCount;
                });
            if (targetBatch != preview->batches.end())
            {
                Com_Printf(CON_CHANNEL_SYSTEM,
                    "T4 shadow-map target batch: surface %u maps to indices [%u,%u), batch [%u,%u), casts %u, build technique %u, shadow state %08x/%08x.\n",
                    targetIndex, targetSurface->firstIndex, targetEnd, targetBatch->firstIndex,
                    targetBatch->firstIndex + targetBatch->indexCount, targetBatch->castsSunShadow ? 1u : 0u,
                    targetBatch->hasShadowBuildTechnique ? 1u : 0u,
                    targetBatch->shadowStateBits0, targetBatch->shadowStateBits1);
            }
            else
            {
                Com_Printf(CON_CHANNEL_SYSTEM, "T4 shadow-map target surface %u has no containing material batch.\n", targetIndex);
            }
        }
    }
    Com_Printf(CON_CHANNEL_SYSTEM,
        "T4 preview surface batches: %u textured, %u missing-image fallback, %u unsupported-image fallback; %zu material/sampler batches.\n",
        preview->texturedSurfaceCount, preview->missingTextureSurfaceCount,
        preview->unsupportedTextureSurfaceCount, preview->batches.size());
    uint32_t modelBatchCount = 0;
    for (const PreviewStaticModel &model : preview->staticModels)
        modelBatchCount += static_cast<uint32_t>(model.batches.size());
    Com_Printf(CON_CHANNEL_SYSTEM,
        "T4 XModel GPU payload: %zu vertices, %zu triangle indices, %u material/LOD batches across %zu unique models.\n",
        preview->vertices.size() - worldView->vertexCount, modelIndexStream.size(), modelBatchCount,
        preview->staticModels.size());
    Com_Printf(CON_CHANNEL_SYSTEM, "T4 shared world render-data preparation completed in %.2f ms (consumed by the native provider).\n",
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - preparationStart).count());

    {
        std::lock_guard<std::mutex> lock(s_payloadMutex);
        s_pendingWorld = std::move(preview);
    }
    return true;
}

static int R_T4Scene_FrameIndex(const GfxBackEndData *data)
{
    if (data == &s_backEndData[0]) return 0;
    if (data == &s_backEndData[1]) return 1;
    return -1;
}

struct T4SceneAssemblyProfileSample
{
    double totalMs = 0.0;
    double worldBatchMs = 0.0;
    double staticModelMs = 0.0;
    double dynamicCopyMs = 0.0;
    double dynamicLookupMs = 0.0;
    double dynamicBoundsMs = 0.0;
    double dynamicLightingMs = 0.0;
    double dynamicVisibilityMs = 0.0;
    double drawListSortMs = 0.0;
    size_t recordCount = 0;
    size_t staticVisited = 0;
    size_t staticFrustumCulled = 0;
    size_t staticDistanceCulled = 0;
    size_t staticNoVisibleLod = 0;
    size_t staticVisible = 0;
    size_t mapDynamicRequests = 0;
    size_t runtimeDynamicRequests = 0;
    size_t dynamicLookupHits = 0;
    size_t dynamicLookupMisses = 0;
    size_t dynamicBoundsBuilt = 0;
    size_t dynamicLightingCalls = 0;
    size_t dynamicFrustumCulled = 0;
    size_t dynamicDistanceCulled = 0;
    size_t dynamicNoVisibleLod = 0;
    size_t dynamicVisible = 0;
    size_t dynamicNameBytesCopied = 0;
    uint64_t vectorGrowthEvents = 0;
    uint64_t vectorGrowthBytes = 0;
};

static void R_T4Scene_RecordAssemblyTime(const T4SceneAssemblyProfileSample &sample)
{
    static std::mutex profileMutex;
    static std::vector<T4SceneAssemblyProfileSample> samples;
    static auto intervalStart = std::chrono::steady_clock::now();
    std::lock_guard<std::mutex> lock(profileMutex);
    if (samples.empty())
        intervalStart = std::chrono::steady_clock::now();
    samples.push_back(sample);
    if (std::chrono::steady_clock::now() - intervalStart < std::chrono::seconds(5))
        return;

    auto timing = [&](const char *name, auto select)
    {
        std::vector<double> values;
        values.reserve(samples.size());
        double total = 0.0;
        for (const auto &entry : samples)
        {
            const double value = select(entry);
            values.push_back(value);
            total += value;
        }
        std::sort(values.begin(), values.end());
        const size_t p50 = (values.size() - 1) / 2;
        const size_t p95 = std::min(values.size() - 1,
            static_cast<size_t>(std::ceil(values.size() * 0.95)) - 1);
        Com_Printf(CON_CHANNEL_SYSTEM, "  %-22s mean %.3f ms, p50 %.3f ms, p95 %.3f ms.\n",
            name, total / values.size(), values[p50], values[p95]);
    };
    auto meanAndMax = [&](const char *name, auto select)
    {
        uint64_t total = 0, maximum = 0;
        for (const auto &entry : samples)
        {
            const uint64_t value = static_cast<uint64_t>(select(entry));
            total += value;
            maximum = std::max(maximum, value);
        }
        Com_Printf(CON_CHANNEL_SYSTEM, "  %-22s mean %.1f, peak %llu per view.\n",
            name, static_cast<double>(total) / samples.size(), static_cast<unsigned long long>(maximum));
    };
    double totalMilliseconds = 0.0;
    double maximumMilliseconds = 0.0;
    size_t maximumRecords = 0;
    for (const auto &entry : samples)
    {
        totalMilliseconds += entry.totalMs;
        maximumMilliseconds = std::max(maximumMilliseconds, entry.totalMs);
        maximumRecords = std::max(maximumRecords, entry.recordCount);
    }
    Com_Printf(CON_CHANNEL_SYSTEM,
        "T4 scene assembly CPU (5 s): %zu views, mean %.3f ms, max %.3f ms, peak %zu records.\n",
        samples.size(), totalMilliseconds / samples.size(), maximumMilliseconds, maximumRecords);
    timing("total", [](const auto &entry) { return entry.totalMs; });
    timing("world batch emit", [](const auto &entry) { return entry.worldBatchMs; });
    timing("static enumerate/cull/LOD", [](const auto &entry) { return entry.staticModelMs; });
    timing("dynamic request copy", [](const auto &entry) { return entry.dynamicCopyMs; });
    timing("dynamic model index", [](const auto &entry) { return entry.dynamicLookupMs; });
    timing("dynamic bounds", [](const auto &entry) { return entry.dynamicBoundsMs; });
    timing("dynamic light grid", [](const auto &entry) { return entry.dynamicLightingMs; });
    timing("dynamic cull/LOD/list", [](const auto &entry) { return entry.dynamicVisibilityMs; });
    timing("native draw-list sort", [](const auto &entry) { return entry.drawListSortMs; });
    meanAndMax("static placements", [](const auto &entry) { return entry.staticVisited; });
    meanAndMax("static frustum culled", [](const auto &entry) { return entry.staticFrustumCulled; });
    meanAndMax("static distance culled", [](const auto &entry) { return entry.staticDistanceCulled; });
    meanAndMax("static no visible LOD", [](const auto &entry) { return entry.staticNoVisibleLod; });
    meanAndMax("static visible", [](const auto &entry) { return entry.staticVisible; });
    meanAndMax("map dynamic requests", [](const auto &entry) { return entry.mapDynamicRequests; });
    meanAndMax("runtime dynamic requests", [](const auto &entry) { return entry.runtimeDynamicRequests; });
    meanAndMax("dynamic index hits", [](const auto &entry) { return entry.dynamicLookupHits; });
    meanAndMax("dynamic index misses", [](const auto &entry) { return entry.dynamicLookupMisses; });
    meanAndMax("dynamic bounds builds", [](const auto &entry) { return entry.dynamicBoundsBuilt; });
    meanAndMax("dynamic light-grid calls", [](const auto &entry) { return entry.dynamicLightingCalls; });
    meanAndMax("dynamic frustum culled", [](const auto &entry) { return entry.dynamicFrustumCulled; });
    meanAndMax("dynamic distance culled", [](const auto &entry) { return entry.dynamicDistanceCulled; });
    meanAndMax("dynamic no visible LOD", [](const auto &entry) { return entry.dynamicNoVisibleLod; });
    meanAndMax("dynamic visible", [](const auto &entry) { return entry.dynamicVisible; });
    uint64_t nameBytes = 0, growthEvents = 0, growthBytes = 0;
    for (const auto &entry : samples)
    {
        nameBytes += entry.dynamicNameBytesCopied;
        growthEvents += entry.vectorGrowthEvents;
        growthBytes += entry.vectorGrowthBytes;
    }
    Com_Printf(CON_CHANNEL_SYSTEM,
        "  temporary vectors: %llu capacity-growth events, %llu estimated backing-buffer bytes; dynamic request names copied: %llu bytes across %zu views.\n",
        static_cast<unsigned long long>(growthEvents), static_cast<unsigned long long>(growthBytes),
        static_cast<unsigned long long>(nameBytes), samples.size());
    samples.clear();
    intervalStart = std::chrono::steady_clock::now();
}

struct T4SceneDrawProfileSample
{
    double cpuMs = 0.0;
    double shadowReceiverMs = 0.0;
    double shadowReceiverDrawCallMs = 0.0;
    uint64_t receiverPixelConstantSets = 0;
    uint64_t receiverPixelConstantSkips = 0;
    uint64_t frame = 0;
    uint64_t records = 0;
    uint64_t drawCalls = 0;
    uint64_t receiverDrawCalls = 0;
    uint64_t triangles = 0;
};

static void R_T4Scene_RecordDrawTime(unsigned technique, const T4SceneDrawProfileSample &sample)
{
    if (technique >= TECHNIQUE_COUNT)
        return;
    static std::mutex profileMutex;
    static std::array<std::vector<T4SceneDrawProfileSample>, TECHNIQUE_COUNT> samples;
    static std::array<uint64_t, TECHNIQUE_COUNT> previousFrame{};
    static std::array<uint64_t, TECHNIQUE_COUNT> frameCounts{};
    static std::array<bool, TECHNIQUE_COUNT> havePreviousFrame{};
    static std::array<uint64_t, TECHNIQUE_COUNT> records{}, drawCalls{}, receiverDrawCalls{}, triangles{};
    static std::array<uint64_t, TECHNIQUE_COUNT> receiverPixelConstantSets{}, receiverPixelConstantSkips{};
    static auto intervalStart = std::chrono::steady_clock::now();
    std::lock_guard<std::mutex> lock(profileMutex);
    bool hasSamples = false;
    for (const auto &techniqueSamples : samples)
        hasSamples |= !techniqueSamples.empty();
    if (!hasSamples)
        intervalStart = std::chrono::steady_clock::now();
    auto &techniqueSamples = samples[technique];
    techniqueSamples.push_back(sample);
    if (!havePreviousFrame[technique] || previousFrame[technique] != sample.frame)
    {
        ++frameCounts[technique];
        previousFrame[technique] = sample.frame;
        havePreviousFrame[technique] = true;
    }
    records[technique] += sample.records;
    drawCalls[technique] += sample.drawCalls;
    receiverDrawCalls[technique] += sample.receiverDrawCalls;
    triangles[technique] += sample.triangles;
    receiverPixelConstantSets[technique] += sample.receiverPixelConstantSets;
    receiverPixelConstantSkips[technique] += sample.receiverPixelConstantSkips;
    if (std::chrono::steady_clock::now() - intervalStart < std::chrono::seconds(5))
        return;

    for (unsigned i = 0; i < TECHNIQUE_COUNT; ++i)
    {
        auto &entries = samples[i];
        if (entries.empty())
            continue;
        std::vector<double> times;
        std::vector<double> receiverTimes;
        std::vector<double> receiverDrawCallTimes;
        times.reserve(entries.size());
        receiverTimes.reserve(entries.size());
        receiverDrawCallTimes.reserve(entries.size());
        double totalMs = 0.0;
        double totalReceiverMs = 0.0;
        double totalReceiverDrawCallMs = 0.0;
        for (const auto &entry : entries)
        {
            times.push_back(entry.cpuMs);
            receiverTimes.push_back(entry.shadowReceiverMs);
            receiverDrawCallTimes.push_back(entry.shadowReceiverDrawCallMs);
            totalMs += entry.cpuMs;
            totalReceiverMs += entry.shadowReceiverMs;
            totalReceiverDrawCallMs += entry.shadowReceiverDrawCallMs;
        }
        std::sort(times.begin(), times.end());
        std::sort(receiverTimes.begin(), receiverTimes.end());
        std::sort(receiverDrawCallTimes.begin(), receiverDrawCallTimes.end());
        const size_t p50 = (times.size() - 1) / 2;
        const size_t p95 = std::min(times.size() - 1,
            static_cast<size_t>(std::ceil(times.size() * 0.95)) - 1);
        const size_t receiverP50 = (receiverTimes.size() - 1) / 2;
        const size_t receiverP95 = std::min(receiverTimes.size() - 1,
            static_cast<size_t>(std::ceil(receiverTimes.size() * 0.95)) - 1);
        const size_t receiverDrawCallP50 = (receiverDrawCallTimes.size() - 1) / 2;
        const size_t receiverDrawCallP95 = std::min(receiverDrawCallTimes.size() - 1,
            static_cast<size_t>(std::ceil(receiverDrawCallTimes.size() * 0.95)) - 1);
        Com_Printf(CON_CHANNEL_SYSTEM,
            "T4 native draw submission CPU (5 s), technique %u: %zu callbacks across %llu frames, mean %.3f ms, p50 %.3f ms, p95 %.3f ms; mean %.1f provider records, %.1f D3D9 calls (%.1f shadow receivers), %.0f triangles per callback.\n",
            i, entries.size(), static_cast<unsigned long long>(frameCounts[i]), totalMs / entries.size(),
            times[p50], times[p95], static_cast<double>(records[i]) / entries.size(),
            static_cast<double>(drawCalls[i]) / entries.size(),
            static_cast<double>(receiverDrawCalls[i]) / entries.size(),
            static_cast<double>(triangles[i]) / entries.size());
        Com_Printf(CON_CHANNEL_SYSTEM,
            "  shadow receiver helper CPU, technique %u: mean %.3f ms, p50 %.3f ms, p95 %.3f ms per callback (includes ineligible-record checks).\n",
            i, totalReceiverMs / entries.size(), receiverTimes[receiverP50], receiverTimes[receiverP95]);
        Com_Printf(CON_CHANNEL_SYSTEM,
            "  receiver DrawIndexedPrimitive CPU, technique %u: mean %.3f ms, p50 %.3f ms, p95 %.3f ms per callback.\n",
            i, totalReceiverDrawCallMs / entries.size(),
            receiverDrawCallTimes[receiverDrawCallP50], receiverDrawCallTimes[receiverDrawCallP95]);
        Com_Printf(CON_CHANNEL_SYSTEM,
            "  shadow receiver pixel constants, technique %u: %.1f writes and %.1f identical assignments skipped per callback.\n",
            i, static_cast<double>(receiverPixelConstantSets[i]) / entries.size(),
            static_cast<double>(receiverPixelConstantSkips[i]) / entries.size());
        entries.clear();
        frameCounts[i] = 0;
        records[i] = drawCalls[i] = receiverDrawCalls[i] = triangles[i] = 0;
        receiverPixelConstantSets[i] = receiverPixelConstantSkips[i] = 0;
        havePreviousFrame[i] = false;
    }
    intervalStart = std::chrono::steady_clock::now();
}

static constexpr unsigned T4_GPU_PROFILE_SHADOW0 = TECHNIQUE_COUNT;
static constexpr unsigned T4_GPU_PROFILE_SHADOW1 = TECHNIQUE_COUNT + 1;
static constexpr size_t T4_GPU_QUERY_RING_SIZE = 8;

struct T4GpuQuerySlot
{
    IDirect3DQuery9 *begin = nullptr;
    IDirect3DQuery9 *end = nullptr;
    IDirect3DQuery9 *frequency = nullptr;
    IDirect3DQuery9 *disjoint = nullptr;
    unsigned tag = 0;
    uint32_t frame = 0;
    bool pending = false;
};

struct T4GpuQueryRecorder
{
    IDirect3DDevice9 *device = nullptr;
    std::array<T4GpuQuerySlot, T4_GPU_QUERY_RING_SIZE> slots{};
    int activeSlot = -1;
    bool unavailable = false;
    bool reportedUnavailable = false;
};

static T4GpuQueryRecorder s_t4GpuQueryRecorder;

static void R_T4Scene_RecordGpuTime(unsigned tag, double milliseconds)
{
    static std::mutex profileMutex;
    static std::array<std::vector<double>, TECHNIQUE_COUNT + 2> samples;
    static auto intervalStart = std::chrono::steady_clock::now();
    if (tag >= samples.size())
        return;
    std::lock_guard<std::mutex> lock(profileMutex);
    bool hasSamples = false;
    for (const auto &tagSamples : samples)
        hasSamples |= !tagSamples.empty();
    if (!hasSamples)
        intervalStart = std::chrono::steady_clock::now();
    samples[tag].push_back(milliseconds);
    if (std::chrono::steady_clock::now() - intervalStart < std::chrono::seconds(5))
        return;
    for (unsigned i = 0; i < samples.size(); ++i)
    {
        auto &tagSamples = samples[i];
        if (tagSamples.empty())
            continue;
        std::sort(tagSamples.begin(), tagSamples.end());
        const size_t p50 = (tagSamples.size() - 1) / 2;
        const size_t p95 = std::min(tagSamples.size() - 1,
            static_cast<size_t>(std::ceil(tagSamples.size() * 0.95)) - 1);
        if (i == T4_GPU_PROFILE_SHADOW0 || i == T4_GPU_PROFILE_SHADOW1)
            Com_Printf(CON_CHANNEL_SYSTEM, "T4 GPU timestamp (5 s), shadow cascade %u: %zu samples, mean %.3f ms, p50 %.3f ms, p95 %.3f ms.\n",
                i - T4_GPU_PROFILE_SHADOW0, tagSamples.size(),
                std::accumulate(tagSamples.begin(), tagSamples.end(), 0.0) / tagSamples.size(),
                tagSamples[p50], tagSamples[p95]);
        else
            Com_Printf(CON_CHANNEL_SYSTEM, "T4 GPU timestamp (5 s), technique %u: %zu samples, mean %.3f ms, p50 %.3f ms, p95 %.3f ms.\n",
                i, tagSamples.size(),
                std::accumulate(tagSamples.begin(), tagSamples.end(), 0.0) / tagSamples.size(),
                tagSamples[p50], tagSamples[p95]);
        tagSamples.clear();
    }
    intervalStart = std::chrono::steady_clock::now();
}

static void R_T4Scene_ReleaseGpuQueries()
{
    T4GpuQueryRecorder &recorder = s_t4GpuQueryRecorder;
    for (T4GpuQuerySlot &slot : recorder.slots)
    {
        if (slot.begin) slot.begin->Release();
        if (slot.end) slot.end->Release();
        if (slot.frequency) slot.frequency->Release();
        if (slot.disjoint) slot.disjoint->Release();
        slot = {};
    }
    recorder.device = nullptr;
    recorder.activeSlot = -1;
    recorder.unavailable = false;
}

static bool R_T4Scene_EnsureGpuQuerySlot(IDirect3DDevice9 *device, T4GpuQuerySlot &slot)
{
    if (slot.begin && slot.end && slot.frequency && slot.disjoint)
        return true;
    auto releaseSlot = [&]()
    {
        if (slot.begin) slot.begin->Release();
        if (slot.end) slot.end->Release();
        if (slot.frequency) slot.frequency->Release();
        if (slot.disjoint) slot.disjoint->Release();
        slot = {};
    };
    if (FAILED(device->CreateQuery(D3DQUERYTYPE_TIMESTAMP, &slot.begin))
        || FAILED(device->CreateQuery(D3DQUERYTYPE_TIMESTAMP, &slot.end))
        || FAILED(device->CreateQuery(D3DQUERYTYPE_TIMESTAMPFREQ, &slot.frequency))
        || FAILED(device->CreateQuery(D3DQUERYTYPE_TIMESTAMPDISJOINT, &slot.disjoint)))
    {
        releaseSlot();
        return false;
    }
    return true;
}

static void R_T4Scene_PollGpuQueries(T4GpuQueryRecorder &recorder)
{
    for (T4GpuQuerySlot &slot : recorder.slots)
    {
        if (!slot.pending)
            continue;
        UINT64 beginTicks = 0, endTicks = 0, frequency = 0;
        BOOL disjoint = TRUE;
        const HRESULT beginHr = slot.begin->GetData(&beginTicks, sizeof(beginTicks), 0);
        const HRESULT endHr = slot.end->GetData(&endTicks, sizeof(endTicks), 0);
        const HRESULT frequencyHr = slot.frequency->GetData(&frequency, sizeof(frequency), 0);
        const HRESULT disjointHr = slot.disjoint->GetData(&disjoint, sizeof(disjoint), 0);
        if (beginHr == S_FALSE || endHr == S_FALSE || frequencyHr == S_FALSE || disjointHr == S_FALSE)
            continue;
        slot.pending = false;
        if (FAILED(beginHr) || FAILED(endHr) || FAILED(frequencyHr) || FAILED(disjointHr)
            || disjoint || !frequency || endTicks < beginTicks)
            continue;
        R_T4Scene_RecordGpuTime(slot.tag,
            (static_cast<double>(endTicks - beginTicks) / static_cast<double>(frequency)) * 1000.0);
    }
}

static int R_T4Scene_BeginGpuQuery(IDirect3DDevice9 *device, unsigned tag, uint32_t frame)
{
    if (!device || s_t4GpuQueryRecorder.activeSlot >= 0)
        return -1;
    T4GpuQueryRecorder &recorder = s_t4GpuQueryRecorder;
    if (recorder.device != device)
    {
        R_T4Scene_ReleaseGpuQueries();
        recorder.device = device;
    }
    if (recorder.unavailable)
        return -1;
    R_T4Scene_PollGpuQueries(recorder);
    for (size_t i = 0; i < recorder.slots.size(); ++i)
    {
        T4GpuQuerySlot &slot = recorder.slots[i];
        if (slot.pending)
            continue;
        if (!R_T4Scene_EnsureGpuQuerySlot(device, slot))
        {
            recorder.unavailable = true;
            if (!recorder.reportedUnavailable)
            {
                Com_Printf(CON_CHANNEL_SYSTEM, "T4 GPU timestamp profiling unsupported by the active D3D9 device; CPU diagnostics remain available.\n");
                recorder.reportedUnavailable = true;
            }
            R_T4Scene_ReleaseGpuQueries();
            recorder.device = device;
            recorder.unavailable = true;
            recorder.reportedUnavailable = true;
            return -1;
        }
        const HRESULT disjointBeginHr = slot.disjoint->Issue(D3DISSUE_BEGIN);
        const HRESULT timestampBeginHr = SUCCEEDED(disjointBeginHr) ? slot.begin->Issue(D3DISSUE_END) : E_FAIL;
        if (FAILED(disjointBeginHr) || FAILED(timestampBeginHr))
        {
            if (SUCCEEDED(disjointBeginHr))
                slot.disjoint->Issue(D3DISSUE_END);
            recorder.unavailable = true;
            if (!recorder.reportedUnavailable)
            {
                Com_Printf(CON_CHANNEL_SYSTEM, "T4 GPU timestamp profiling could not issue D3D9 queries; CPU diagnostics remain available.\n");
                recorder.reportedUnavailable = true;
            }
            R_T4Scene_ReleaseGpuQueries();
            recorder.device = device;
            recorder.unavailable = true;
            recorder.reportedUnavailable = true;
            return -1;
        }
        slot.tag = tag;
        slot.frame = frame;
        recorder.activeSlot = static_cast<int>(i);
        return recorder.activeSlot;
    }
    return -1;
}

static void R_T4Scene_EndGpuQuery(int slotIndex)
{
    T4GpuQueryRecorder &recorder = s_t4GpuQueryRecorder;
    if (slotIndex < 0 || slotIndex >= static_cast<int>(recorder.slots.size())
        || recorder.activeSlot != slotIndex)
        return;
    T4GpuQuerySlot &slot = recorder.slots[slotIndex];
    const HRESULT endHr = slot.end->Issue(D3DISSUE_END);
    const HRESULT frequencyHr = slot.frequency->Issue(D3DISSUE_END);
    const HRESULT disjointHr = slot.disjoint->Issue(D3DISSUE_END);
    slot.pending = SUCCEEDED(endHr) && SUCCEEDED(frequencyHr) && SUCCEEDED(disjointHr);
    recorder.activeSlot = -1;
}

static void R_T4Scene_RecordShadowTime(
    unsigned partitionIndex, double milliseconds, unsigned worldDrawCalls, unsigned modelDrawCalls)
{
    if (partitionIndex >= 4)
        return;
    static std::mutex profileMutex;
    static std::array<std::vector<double>, 4> samples;
    static std::array<uint64_t, 4> worldCalls{};
    static std::array<uint64_t, 4> modelCalls{};
    static auto intervalStart = std::chrono::steady_clock::now();
    std::lock_guard<std::mutex> lock(profileMutex);
    if (std::all_of(samples.begin(), samples.end(), [](const auto &partitionSamples) { return partitionSamples.empty(); }))
        intervalStart = std::chrono::steady_clock::now();
    samples[partitionIndex].push_back(milliseconds);
    worldCalls[partitionIndex] += worldDrawCalls;
    modelCalls[partitionIndex] += modelDrawCalls;
    if (std::chrono::steady_clock::now() - intervalStart < std::chrono::seconds(5))
        return;
    for (unsigned i = 0; i < samples.size(); ++i)
    {
        auto &partitionSamples = samples[i];
        if (partitionSamples.empty())
            continue;
        std::sort(partitionSamples.begin(), partitionSamples.end());
        const size_t p50 = (partitionSamples.size() - 1) / 2;
        const size_t p95 = std::min(partitionSamples.size() - 1,
            static_cast<size_t>(std::ceil(partitionSamples.size() * 0.95)) - 1);
        Com_Printf(CON_CHANNEL_SYSTEM, "T4 sun-shadow caster CPU (5 s), cascade %u: %zu calls, p50 %.3f ms, p95 %.3f ms, max %.3f ms, mean draws %llu world/%llu model.\n",
            i, partitionSamples.size(), partitionSamples[p50], partitionSamples[p95], partitionSamples.back(),
            static_cast<unsigned long long>(worldCalls[i] / partitionSamples.size()),
            static_cast<unsigned long long>(modelCalls[i] / partitionSamples.size()));
        partitionSamples.clear();
        worldCalls[i] = 0;
        modelCalls[i] = 0;
    }
    intervalStart = std::chrono::steady_clock::now();
}

bool R_T4Scene_HasSubmitted(const GfxBackEndData *data)
{
    const int slot = R_T4Scene_FrameIndex(data);
    return slot >= 0 && s_providerFrames[slot].submitted
        && s_providerFrames[slot].frameCount == data->frameCount;
}

bool R_T4Scene_NeedsFloatZ(const GfxBackEndData *data)
{
    if (!R_T4Scene_HasSubmitted(data) || !R_HaveFloatZ()) return false;
    const ProviderFrame &frame = s_providerFrames[R_T4Scene_FrameIndex(data)];
    return !frame.waterTiles.empty()
        || std::any_of(frame.records.begin(), frame.records.end(), [](const ProviderRecord &r)
        { return r.lightingMode == T4BakedLightingMode::SceneRefractive; });
}

bool R_T4Scene_EmitSurfaces(const GfxViewInfo *viewInfo)
{
    const int slot = R_T4Scene_FrameIndex(frontEndDataOut);
    if (slot < 0 || !viewInfo) return false;
    const bool profileAssembly = Dvar_GetInt("t4preview_performancediagnostics") != 0;
    const auto assemblyStart = profileAssembly ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
    T4SceneAssemblyProfileSample profile{};
    ProviderFrame &frame = s_providerFrames[slot];
    frame.submitted = false;
    frame.frameCount = frontEndDataOut->frameCount;
    {
        std::lock_guard<std::mutex> lock(s_payloadMutex);
        frame.world = s_pendingWorld;
    }
    frame.records.clear();
    frame.dynamicInstances.clear();
    frame.dynamicRequests.clear();
    frame.opaqueSurfaces.clear();
    frame.blendedSurfaces.clear();
    frame.waterTiles.clear();
    for (auto &snapshot : frame.waterVertices)
        snapshot.clear();
    if (!frame.world) return false;
    const auto &world = *frame.world;
    auto &opaque = frame.opaqueSurfaces;
    auto &blended = frame.blendedSurfaces;
    auto add = [&](const ProviderRecord &record)
    {
        if (frame.records.size() >= 65536)
        {
            Com_PrintWarning(CON_CHANNEL_GFX, "T4 provider record limit exceeded; using temporary scene fallback.\n");
            return false;
        }
        const bool sky = record.instanceIndex == UINT32_MAX - 1;
        const bool decal = record.cameraRegion == T4::CAMERA_REGION_DECAL;
        const bool blend = sky || record.skyPortal || decal || record.waterTileIndex != UINT16_MAX
            || record.lightingMode == T4BakedLightingMode::SceneRefractive
            || (record.stateBits0 & T4::GFXS0_BLENDOP_RGB_MASK) != 0;
        auto &list = blend ? blended : opaque;
        const unsigned stage = blend ? 9 : 0;
        if (list.size() + scene.drawSurfCount[stage] >= scene.maxDrawSurfCount[stage])
        {
            Com_PrintWarning(CON_CHANNEL_GFX, "T4 provider stage %u capacity exceeded; using temporary scene fallback.\n", stage);
            return false;
        }
        GfxDrawSurf key{};
        key.fields.objectId = static_cast<uint32_t>(frame.records.size());
        key.fields.surfType = SF_SCENE_PROVIDER;
        key.fields.primarySortKey = blend ? std::min<unsigned>(record.sortKey, 63u) : 0;
        key.fields.materialSortedIndex = sky ? 0 : (record.textureIndex < 2048 ? record.textureIndex : 2047);
        const size_t recordsCapacity = frame.records.capacity();
        const size_t listCapacity = list.capacity();
        frame.records.push_back(record);
        list.push_back(key);
        if (profileAssembly)
        {
            if (frame.records.capacity() != recordsCapacity)
            {
                ++profile.vectorGrowthEvents;
                profile.vectorGrowthBytes += static_cast<uint64_t>(frame.records.capacity() - recordsCapacity) * sizeof(ProviderRecord);
            }
            if (list.capacity() != listCapacity)
            {
                ++profile.vectorGrowthEvents;
                profile.vectorGrowthBytes += static_cast<uint64_t>(list.capacity() - listCapacity) * sizeof(GfxDrawSurf);
            }
        }
        return true;
    };
    const auto worldBatchStart = profileAssembly ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
    for (const PreviewModelBatch &batch : world.skyBatches)
        if (!add({ batch.firstIndex, batch.indexCount, batch.textureIndex, batch.stateBits0,
            batch.stateBits1, UINT32_MAX - 1, batch.samplerState, UINT32_MAX, UINT32_MAX,
            T4BakedLightingMode::None, UINT32_MAX, UINT32_MAX, 0, 0, 1, false,
            T4::CAMERA_REGION_LIT, 0 })) return false;
    for (const PreviewBatch &batch : world.batches)
    {
        if (!batch.cameraVisible) continue;
        ProviderRecord record{ batch.firstIndex, batch.indexCount, batch.textureIndex, batch.stateBits0,
            batch.stateBits1, UINT32_MAX, batch.samplerState, batch.lightmapPrimaryTexture,
            batch.lightmapSecondaryTexture, batch.lightingMode, batch.originalMaterialIndex, batch.reflectionTexture,
            batch.fallbackStateBits0, batch.fallbackStateBits1, batch.surfaceCount, batch.sunLit,
            batch.cameraRegion, batch.sortKey, batch.floatZMaterialIndex };
        record.iw4PrimaryLightIndex = batch.iw4PrimaryLightIndex;
        record.usesVertexLighting = batch.usesVertexLighting;
        record.iw4WorldMaterialIndex = batch.iw4WorldMaterialIndex;
        record.skyPortal = batch.skyPortal;
        if (!add(record)) return false;
    }

    // Keep a native-sized wrapped simulation window around the camera. Only
    // newly exposed strips are reseeded from ComWorld when the window moves.
    if (world.hasAuthoredWater && world.waterCells.size() == size_t(world.waterWidth) * world.waterHeight)
    {
        constexpr int tilesPerAxis = 16;
        constexpr int maxWaterTiles = 800;
        constexpr float tileWorldSize = 25.0f * T4WaterTileSide;
        // C++ integer conversion truncates toward zero, which chooses the
        // wrong ComWorld tile for negative coordinates. T4's sample grid is
        // floor-aligned across both sides of the world origin.
        const int cameraTileX = static_cast<int>(std::floor(viewInfo->viewParms.origin[0] / tileWorldSize));
        const int cameraTileY = static_cast<int>(std::floor(viewInfo->viewParms.origin[1] / tileWorldSize));
        R_T4UpdateWaterSimulation(world, cameraTileX, cameraTileY,
            viewInfo->viewParms.origin);
        const unsigned currentSnapshot = s_waterSimulation.currentSnapshot;
        const unsigned previousSnapshot = currentSnapshot ^ 1u;
        for (int y = 0; y < tilesPerAxis; ++y)
        {
            for (int x = 0; x < tilesPerAxis; ++x)
            {
                if (frame.waterTiles.size() >= maxWaterTiles)
                    break;
                const int tileX = cameraTileX - tilesPerAxis / 2 + x;
                const int tileY = cameraTileY - tilesPerAxis / 2 + y;
                constexpr float tileWorldSize = 25.0f * T4WaterTileSide;
                const float tileCenterX = static_cast<float>(tileX) * tileWorldSize + tileWorldSize * 0.5f;
                const float tileCenterY = static_cast<float>(tileY) * tileWorldSize + tileWorldSize * 0.5f;
                T4WaterSample centerSample{};
                const bool centerWet = R_T4SampleAuthoredWater(world,
                    tileX * T4WaterTileSide + T4WaterTileSide / 2,
                    tileY * T4WaterTileSide + T4WaterTileSide / 2, centerSample);
                const float tileCenterZ = centerWet ? centerSample.height : 0.0f;
                const float deltaX = tileCenterX - viewInfo->viewParms.origin[0];
                const float deltaY = tileCenterY - viewInfo->viewParms.origin[1];
                const float deltaZ = tileCenterZ - viewInfo->viewParms.origin[2];
                constexpr float farWaterDistanceSquared = 1500.0f * 1500.0f;
                const bool farLod = deltaX * deltaX + deltaY * deltaY + deltaZ * deltaZ
                    >= farWaterDistanceSquared;
                const uint32_t baseVertex = static_cast<uint32_t>(frame.waterVertices[0].size());
                for (auto &snapshot : frame.waterVertices)
                    snapshot.resize(snapshot.size() + T4WaterVerticesPerTile);
                if (!R_T4BuildAuthoredWaterSnapshotTile(world, tileX, tileY, previousSnapshot,
                        frame.waterVertices[0].data() + baseVertex)
                    || !R_T4BuildAuthoredWaterSnapshotTile(world, tileX, tileY, currentSnapshot,
                        frame.waterVertices[1].data() + baseVertex))
                {
                    for (auto &snapshot : frame.waterVertices)
                        snapshot.resize(baseVertex);
                    continue;
                }
                const uint16_t waterTileIndex = static_cast<uint16_t>(frame.waterTiles.size());
                frame.waterTiles.push_back({ tileX, tileY, baseVertex, farLod });
                ProviderRecord waterRecord{};
                waterRecord.indexCount = static_cast<uint32_t>(farLod
                    ? T4WaterFarMesh.count : T4WaterNearIndices.size());
                waterRecord.instanceIndex = UINT32_MAX - 2;
                waterRecord.sortKey = 63;
                waterRecord.waterTileIndex = waterTileIndex;
                if (!add(waterRecord))
                    return false;
            }
        }
    }
    if (profileAssembly)
        profile.worldBatchMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - worldBatchStart).count();

    if (Dvar_GetInt("t4preview_models"))
    {
        const auto staticModelsStart = profileAssembly ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
        for (uint32_t i = 0; i < world.staticModelInstances.size(); ++i)
        {
            const auto &instance = world.staticModelInstances[i];
            if (instance.dynamicOnly) continue;
            if (instance.modelIndex >= world.staticModels.size()) continue;
            if (profileAssembly) ++profile.staticVisited;
            bool outside = false;
            for (int p = 0; p < 4 && !outside; ++p)
            {
                const float *plane = viewInfo->frustumPlanes[p];
                float d = plane[3];
                for (int axis = 0; axis < 3; ++axis)
                    d += plane[axis] * (plane[axis] >= 0 ? instance.maxs[axis] : instance.mins[axis]);
                outside = d <= 0.0f;
            }
            if (outside)
            {
                if (profileAssembly) ++profile.staticFrustumCulled;
                continue;
            }
            float delta[3];
            for (int axis = 0; axis < 3; ++axis)
                delta[axis] = instance.origin[axis] - viewInfo->viewParms.origin[axis];
            const float distance = std::sqrt(Dot(delta, delta));
            if (!std::isfinite(distance) || (instance.cullDistance > 0 && distance >= instance.cullDistance))
            {
                if (profileAssembly) ++profile.staticDistanceCulled;
                continue;
            }
            const auto &model = world.staticModels[instance.modelIndex];
            const float lodDistance = distance / std::max(std::fabs(instance.scale), 0.0001f);
            uint8_t lod = 0xFF;
            for (uint8_t n = 0; n < model.lodCount; ++n)
                if ((!std::isfinite(model.lodDistance[n]) || model.lodDistance[n] == 0 || model.lodDistance[n] > lodDistance)
                    && std::any_of(model.batches.begin(), model.batches.end(), [n](const PreviewModelBatch &b) { return b.lod == n && b.cameraVisible; }))
                { lod = n; break; }
            if (lod == 0xFF)
            {
                if (profileAssembly) ++profile.staticNoVisibleLod;
                continue;
            }
            if (profileAssembly) ++profile.staticVisible;
            for (const auto &batch : model.batches)
                if (batch.lod == lod && batch.cameraVisible && !add({ batch.firstIndex, batch.indexCount, batch.textureIndex,
                    batch.stateBits0, batch.stateBits1, i, batch.samplerState, UINT32_MAX, UINT32_MAX, T4BakedLightingMode::None, batch.originalMaterialIndex, instance.reflectionTexture,
                    batch.fallbackStateBits0, batch.fallbackStateBits1, batch.surfaceCount, batch.sunLit,
                    batch.cameraRegion, batch.sortKey })) return false;
        }
        if (profileAssembly)
            profile.staticModelMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - staticModelsStart).count();

        auto emitDynamicInstance = [&](const PreviewStaticModelInstance &instance, uint32_t instanceIndex)
        {
            const PreviewStaticModel &model = world.staticModels[instance.modelIndex];
            const auto visibilityStart = profileAssembly ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
            const float delta[3] = {
                instance.origin[0] - viewInfo->viewParms.origin[0],
                instance.origin[1] - viewInfo->viewParms.origin[1],
                instance.origin[2] - viewInfo->viewParms.origin[2],
            };
            const float distance = std::sqrt(Dot(delta, delta));
            const bool distanceOutside = !std::isfinite(distance) || (model.radius > 0.0f && distance > model.radius + 4096.0f);
            bool outside = distanceOutside;
            for (int p = 0; p < 4 && !outside; ++p)
            {
                const float *plane = viewInfo->frustumPlanes[p];
                float d = plane[3];
                for (int axis = 0; axis < 3; ++axis)
                        d += plane[axis] * (plane[axis] >= 0 ? instance.maxs[axis] : instance.mins[axis]);
                outside = d <= 0.0f;
            }
            if (outside)
            {
                if (profileAssembly)
                {
                    if (distanceOutside) ++profile.dynamicDistanceCulled;
                    else ++profile.dynamicFrustumCulled;
                    profile.dynamicVisibilityMs += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - visibilityStart).count();
                }
                return true;
            }
            const float lodDistance = distance;
            uint8_t lod = 0xFF;
            for (uint8_t n = 0; n < model.lodCount; ++n)
                if ((!std::isfinite(model.lodDistance[n]) || model.lodDistance[n] == 0 || model.lodDistance[n] > lodDistance)
                    && std::any_of(model.batches.begin(), model.batches.end(), [n](const PreviewModelBatch &b) { return b.lod == n && b.cameraVisible; }))
                { lod = n; break; }
            if (lod == 0xFF)
            {
                if (profileAssembly)
                {
                    ++profile.dynamicNoVisibleLod;
                    profile.dynamicVisibilityMs += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - visibilityStart).count();
                }
                return true;
            }
            if (profileAssembly) ++profile.dynamicVisible;
            for (const auto &batch : model.batches)
                if (batch.lod == lod && batch.cameraVisible && !add({ batch.firstIndex, batch.indexCount, batch.textureIndex,
                    batch.stateBits0, batch.stateBits1, instanceIndex, batch.samplerState, UINT32_MAX, UINT32_MAX,
                    T4BakedLightingMode::None, batch.originalMaterialIndex, UINT32_MAX,
                    batch.fallbackStateBits0, batch.fallbackStateBits1, batch.surfaceCount, batch.sunLit,
                    batch.cameraRegion, batch.sortKey })) return false;
            if (profileAssembly)
                profile.dynamicVisibilityMs += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - visibilityStart).count();
            return true;
        };

        profile.mapDynamicRequests = world.mapDynamicModels.size();
        for (size_t i = 0; i < world.mapDynamicModels.size(); ++i)
        {
            const uint32_t instanceIndex = static_cast<uint32_t>(world.staticModelInstances.size() + i);
            if (!emitDynamicInstance(world.mapDynamicModels[i], instanceIndex)) return false;
        }

        auto &dynamicRequests = frame.dynamicRequests;
        const auto dynamicCopyStart = profileAssembly ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
        const size_t dynamicRequestCapacity = dynamicRequests.capacity();
        {
            std::lock_guard<std::mutex> lock(s_dynamicModelMutex);
            profile.runtimeDynamicRequests = s_dynamicModelRequests.size();
            dynamicRequests.insert(dynamicRequests.end(), s_dynamicModelRequests.begin(), s_dynamicModelRequests.end());
        }
        if (profileAssembly)
        {
            profile.dynamicCopyMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - dynamicCopyStart).count();
            if (dynamicRequests.capacity() != dynamicRequestCapacity)
            {
                ++profile.vectorGrowthEvents;
                profile.vectorGrowthBytes += static_cast<uint64_t>(dynamicRequests.capacity() - dynamicRequestCapacity) * sizeof(DynamicModelRequest);
            }
        }
        for (const DynamicModelRequest &request : dynamicRequests)
        {
            const auto lookupStart = profileAssembly ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
            const bool validModelIndex = request.modelIndex < world.staticModels.size();
            if (profileAssembly)
                profile.dynamicLookupMs += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - lookupStart).count();
            if (!validModelIndex)
            {
                if (profileAssembly) ++profile.dynamicLookupMisses;
                continue;
            }
            if (profileAssembly) ++profile.dynamicLookupHits;
            const PreviewStaticModel &model = world.staticModels[request.modelIndex];
            PreviewStaticModelInstance instance{};
            instance.modelIndex = request.modelIndex;
            instance.scale = 1.0f;
            instance.cullDistance = 0.0f;
            instance.reflectionTexture = UINT32_MAX;
            for (int axis = 0; axis < 3; ++axis)
                instance.origin[axis] = request.origin[axis];
            if (request.hasAxis) std::memcpy(instance.axis, request.axis, sizeof(instance.axis));
            else AnglesToAxis(request.angles, instance.axis);
            const auto boundsStart = profileAssembly ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
            for (int axis = 0; axis < 3; ++axis)
            {
                instance.mins[axis] = std::numeric_limits<float>::max();
                instance.maxs[axis] = std::numeric_limits<float>::lowest();
            }
            for (uint32_t corner = 0; corner < 8; ++corner)
            {
                const float point[3] = {
                    corner & 1 ? model.maxs[0] : model.mins[0],
                    corner & 2 ? model.maxs[1] : model.mins[1],
                    corner & 4 ? model.maxs[2] : model.mins[2],
                };
                for (int axis = 0; axis < 3; ++axis)
                {
                    const float value = request.origin[axis]
                        + point[0] * instance.axis[0][axis]
                        + point[1] * instance.axis[1][axis]
                        + point[2] * instance.axis[2][axis];
                    instance.mins[axis] = std::min(instance.mins[axis], value);
                    instance.maxs[axis] = std::max(instance.maxs[axis], value);
                }
            }
            if (profileAssembly)
            {
                profile.dynamicBoundsMs += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - boundsStart).count();
                ++profile.dynamicBoundsBuilt;
            }
            for (int axis = 0; axis < 3; ++axis)
                instance.lightingOrigin[axis] = request.origin[axis];
            const auto lightingStart = profileAssembly ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
            instance.lightingValid = BuildT4StaticModelLighting(world.lightGrid, instance.lightingOrigin,
                instance.primaryLight, instance.groundLighting, instance.lightingPixels, false);
            if (profileAssembly)
            {
                profile.dynamicLightingMs += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - lightingStart).count();
                ++profile.dynamicLightingCalls;
            }
            const uint32_t instanceIndex = static_cast<uint32_t>(world.staticModelInstances.size()
                + world.mapDynamicModels.size() + frame.dynamicInstances.size());
            const size_t dynamicInstanceCapacity = frame.dynamicInstances.capacity();
            frame.dynamicInstances.push_back(instance);
            if (profileAssembly && frame.dynamicInstances.capacity() != dynamicInstanceCapacity)
            {
                ++profile.vectorGrowthEvents;
                profile.vectorGrowthBytes += static_cast<uint64_t>(frame.dynamicInstances.capacity() - dynamicInstanceCapacity)
                    * sizeof(PreviewStaticModelInstance);
            }
            if (!emitDynamicInstance(frame.dynamicInstances.back(), instanceIndex)) return false;
        }
    }
    std::vector<DynamicBrushModelRequest> dynamicBrushRequests;
    {
        std::lock_guard<std::mutex> lock(s_dynamicModelMutex);
        dynamicBrushRequests = s_dynamicBrushModelRequests;
    }
    const T4OatGfxWorldView *brushWorldView = DB_T4OatGetWorldView();
    if (brushWorldView && brushWorldView->world && brushWorldView->world->models
        && brushWorldView->surfaces && brushWorldView->surfaceCount)
    {
        for (const DynamicBrushModelRequest &request : dynamicBrushRequests)
        {
            if (request.modelIndex >= static_cast<uint32_t>(brushWorldView->world->modelCount))
                continue;
            const T4::GfxBrushModel &brush = brushWorldView->world->models[request.modelIndex];
            const uint64_t endSurface = static_cast<uint64_t>(brush.startSurfIndex) + brush.surfaceCount;
            if (!brush.surfaceCount || endSurface > brushWorldView->surfaceCount)
                continue;

            PreviewStaticModelInstance instance{};
            instance.modelIndex = UINT32_MAX;
            instance.scale = 1.0f;
            instance.cullDistance = 0.0f;
            instance.reflectionTexture = UINT32_MAX;
            for (int axis = 0; axis < 3; ++axis)
            {
                instance.origin[axis] = request.origin[axis];
                for (int basis = 0; basis < 3; ++basis)
                    instance.axis[axis][basis] = request.axis[axis][basis];
            }
            const uint32_t instanceIndex = static_cast<uint32_t>(world.staticModelInstances.size()
                + world.mapDynamicModels.size() + frame.dynamicInstances.size());
            frame.dynamicInstances.push_back(instance);

            unsigned matchedSurfaces = 0;
            unsigned addedSurfaces = 0;
            for (uint32_t sourceIndex = brush.startSurfIndex; sourceIndex < endSurface; ++sourceIndex)
            {
                if (sourceIndex >= world.sourceSurfaceLookup.size())
                    continue;
                const uint32_t retainedIndex = world.sourceSurfaceLookup[sourceIndex];
                if (retainedIndex >= world.surfaces.size())
                    continue;
                const PreviewSurface *surface = &world.surfaces[retainedIndex];
                ++matchedSurfaces;
                // cameraVisible is the map's static-world visibility decision.
                // An inline brush can move out of that source location, so its
                // dynamic copy must be culled using the entity transform instead.
                if (surface->skyPortal || surface->indexCount < 3)
                    continue;

                ProviderRecord record{};
                record.firstIndex = surface->firstIndex;
                record.indexCount = surface->indexCount;
                record.textureIndex = surface->textureIndex;
                record.stateBits0 = surface->stateBits0;
                record.stateBits1 = surface->stateBits1;
                record.instanceIndex = instanceIndex;
                record.samplerState = surface->samplerState;
                record.fallbackStateBits0 = surface->fallbackStateBits0;
                record.fallbackStateBits1 = surface->fallbackStateBits1;
                record.surfaceCount = 1;
                record.cameraRegion = surface->cameraRegion;
                record.sortKey = surface->sortKey;
                if (!add(record))
                    return false;
                ++addedSurfaces;
            }
            static std::array<bool, 512> reportedBrushModels{};
            if (developer && developer->current.integer != 0
                && request.modelIndex < reportedBrushModels.size() && !reportedBrushModels[request.modelIndex])
            {
                reportedBrushModels[request.modelIndex] = true;
                Com_Printf(CON_CHANNEL_GFX,
                    "T4 dynamic brush draw: model %u surfaces %u+%u matched %u submitted %u origin [%.1f %.1f %.1f].\n",
                    request.modelIndex, brush.startSurfIndex, brush.surfaceCount, matchedSurfaces, addedSurfaces,
                    request.origin[0], request.origin[1], request.origin[2]);
            }
        }
    }

    const auto sortingStart = profileAssembly ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
    for (const auto &key : opaque) scene.drawSurfs[0][scene.drawSurfCount[0]++] = key;
    for (const auto &key : blended) scene.drawSurfs[9][scene.drawSurfCount[9]++] = key;
    R_SortDrawSurfs(scene.drawSurfs[0], scene.drawSurfCount[0]);
    R_SortDrawSurfs(scene.drawSurfs[9], scene.drawSurfCount[9]);
    if (profileAssembly)
    {
        profile.drawListSortMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - sortingStart).count();
        profile.totalMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - assemblyStart).count();
        profile.recordCount = frame.records.size();
    }
    frame.submitted = true;
    if (profileAssembly)
        R_T4Scene_RecordAssemblyTime(profile);
    static bool logged = false;
    if (!logged) { Com_Printf(CON_CHANNEL_SYSTEM, "T4 provider submitted %zu opaque and %zu blended records into native lists.\n", opaque.size(), blended.size()); logged = true; }
    return true;
}

unsigned int R_T4Scene_DrawSurfaces(const GfxDrawSurfListArgs *args)
{
    const auto *data = args->context.source->input.data;
    const auto *info = args->info;
    const unsigned first = args->firstDrawSurfIndex;
    unsigned count = 0;
    while (first + count < info->drawSurfCount
        && info->drawSurfs[first + count].fields.surfType == SF_SCENE_PROVIDER)
        ++count;
    if (!count) return 1;
    if (DB_IsIW4WorldSession() && !Dvar_GetInt("iw4preview_drawGameplayWorld"))
        return count;
    static unsigned callbackTraceCount = 0;
    if (developer && developer->current.integer != 0 && callbackTraceCount < 24)
    {
        Com_Printf(CON_CHANNEL_GFX,
            "T4 BSP callback %u frame %u technique %u list %u/%u.\n",
            callbackTraceCount++, data->frameCount, static_cast<unsigned>(info->baseTechType),
            first, info->drawSurfCount);
    }
    if (!R_T4Scene_HasSubmitted(data))
        Com_Error(ERR_DROP, "T4 provider draw list references a missing or stale frame snapshot.\n");
    const bool floatZPass = info->baseTechType == TECHNIQUE_BUILD_FLOAT_Z;
    if (info->baseTechType == TECHNIQUE_DEPTH_PREPASS) return count;
    const bool profileDraw = Dvar_GetInt("t4preview_performancediagnostics") != 0;
    const auto drawStart = profileDraw ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
    T4SceneDrawProfileSample drawProfile{};
    drawProfile.frame = data->frameCount;
    drawProfile.records = count;
    ProviderFrame &frame = s_providerFrames[R_T4Scene_FrameIndex(data)];
    // The overhead IW4 preview builds screen-right as up × forward.
    // MatrixForViewer uses the opposite axis, reversing screen winding.
    // Decode the original material cull mode in the native camera basis.
    const int iw4CullMode = frame.world && frame.world->isIw4 ? Dvar_GetInt("iw4preview_cullMode") : 0;
    const bool reverseCullFacesForNativeView = iw4CullMode == 1;
    struct CoverageCapture
    {
        uint32_t frameNumber = UINT32_MAX;
        unsigned worldOriginal = 0, worldFallback = 0, modelOriginal = 0, modelFallback = 0;
        unsigned worldOriginalSurfaces = 0, worldFallbackSurfaces = 0;
        std::unordered_set<uint32_t> originalPlacements, fallbackPlacements, originalBatches, fallbackBatches;
        bool reported = false, warmup = true;
    };
    static CoverageCapture coverage;
    const bool captureCoverage = Dvar_GetInt("t4preview_capturecoverage") != 0;
    if (!captureCoverage)
        coverage = {};
    else if (!coverage.reported && coverage.frameNumber != data->frameCount)
    {
        if (coverage.frameNumber != UINT32_MAX && coverage.warmup)
        {
            coverage = {};
            coverage.frameNumber = data->frameCount;
            coverage.warmup = false;
        }
        else if (coverage.frameNumber != UINT32_MAX && coverage.worldOriginal + coverage.worldFallback + coverage.modelOriginal + coverage.modelFallback)
        {
            Com_Printf(CON_CHANNEL_SYSTEM,
                "T4 rendered coverage frame %u: world original %u records/%u surfaces, fallback %u records/%u surfaces; "
                "model original %u records/%zu placements/%zu distinct LOD batches, fallback %u records/%zu placements/%zu distinct LOD batches. "
                "A placement can appear in both paths.\n", coverage.frameNumber, coverage.worldOriginal, coverage.worldOriginalSurfaces,
                coverage.worldFallback, coverage.worldFallbackSurfaces, coverage.modelOriginal, coverage.originalPlacements.size(),
                coverage.originalBatches.size(), coverage.modelFallback, coverage.fallbackPlacements.size(), coverage.fallbackBatches.size());
            coverage.reported = true;
        }
        else
            coverage.frameNumber = data->frameCount;
    }
    auto world = frame.world;
    IDirect3DDevice9 *device = dx.device;
    if (dx.deviceLost) return count;
    if (!world || !device)
        Com_Error(ERR_DROP, "T4 provider world or device is unavailable for submitted scene records.\n");
    static bool iw4PixelProbeDone = false;
    const bool probePixel = world->isIw4 && Dvar_GetBool("iw4preview_probePixel");
    if (!probePixel) iw4PixelProbeDone = false;
    if (probePixel && !iw4PixelProbeDone)
    {
        iw4PixelProbeDone = true;
        const GfxViewInfo *viewInfo = info->viewInfo;
        const GfxViewport &v = viewInfo->sceneViewport;
        const D3DVIEWPORT9 viewport{ static_cast<DWORD>(v.x), static_cast<DWORD>(v.y),
            static_cast<DWORD>(v.width), static_cast<DWORD>(v.height), 0.0f, 1.0f };
        D3DXMATRIX view, projection, identity;
        std::memcpy(&view, viewInfo->viewParms.viewMatrix.m, sizeof(view));
        std::memcpy(&projection, viewInfo->viewParms.projectionMatrix.m, sizeof(projection));
        D3DXMatrixIdentity(&identity);
        const int pixelX = Dvar_GetInt("iw4preview_probeX"), pixelY = Dvar_GetInt("iw4preview_probeY");
        D3DXVECTOR3 screen(v.x + v.width * (pixelX + 0.5f) / 1280.0f,
            v.y + v.height * (pixelY + 0.5f) / 720.0f, 0.5f), point;
        D3DXVec3Unproject(&point, &screen, &viewport, &projection, &view, &identity);
        const float *eye = viewInfo->viewParms.origin;
        float ray[3] = { point.x - eye[0], point.y - eye[1], point.z - eye[2] };
        const float length = std::sqrt(Dot(ray, ray));
        if (length > 0.0f && std::isfinite(length))
        {
            for (float &component : ray) component /= length;
            struct Hit { float distance; const PreviewSurface *surface; uint32_t vertex[3]; float u, w; };
            std::vector<Hit> hits;
            for (const PreviewSurface &surface : world->surfaces)
            {
                if (!surface.cameraVisible || surface.skyPortal) continue;
                if (surface.firstIndex > world->indices.size() ||
                    surface.indexCount > world->indices.size() - surface.firstIndex) continue;
                float nearest = std::numeric_limits<float>::max();
                Hit hit{};
                for (uint32_t k = 0; k + 2 < surface.indexCount; k += 3)
                {
                    const uint32_t ia = world->indices[surface.firstIndex + k];
                    const uint32_t ib = world->indices[surface.firstIndex + k + 1];
                    const uint32_t ic = world->indices[surface.firstIndex + k + 2];
                    if (ia >= world->vertices.size() || ib >= world->vertices.size() || ic >= world->vertices.size()) continue;
                    const float *a = world->vertices[ia].xyz, *b = world->vertices[ib].xyz, *c = world->vertices[ic].xyz;
                    float e1[3], e2[3], p[3], t[3], q[3];
                    for (int j = 0; j < 3; ++j) { e1[j] = b[j] - a[j]; e2[j] = c[j] - a[j]; t[j] = eye[j] - a[j]; }
                    Cross(ray, e2, p);
                    const float det = Dot(e1, p);
                    if (std::fabs(det) < 1.0e-7f) continue;
                    const float inv = 1.0f / det, u = Dot(t, p) * inv;
                    if (u < 0.0f || u > 1.0f) continue;
                    Cross(t, e1, q);
                    const float w = Dot(ray, q) * inv, distance = Dot(e2, q) * inv;
                    if (w >= 0.0f && u + w <= 1.0f && distance > 0.0f && distance < nearest)
                    { nearest = distance; hit = { distance, &surface, { ia, ib, ic }, u, w }; }
                }
                if (hit.surface) hits.push_back(hit);
            }
            std::sort(hits.begin(), hits.end(), [](const Hit &a, const Hit &b) { return a.distance < b.distance; });
            s_colorTraceSurfaceCount = static_cast<unsigned>(std::min(hits.size(), s_colorTraceSurfaceIndices.size()));
            s_colorTraceSurfaceFrame = data->frameCount;
            s_colorTraceDrawCount = 0;
            for (unsigned i = 0; i < s_colorTraceSurfaceCount; ++i)
                s_colorTraceSurfaceIndices[i] = hits[i].surface->sourceSurfaceIndex;
            Com_Printf(CON_CHANNEL_GFX, "IW4 pixel probe frame %u pixel %d,%d eye [%.1f %.1f %.1f], %zu intersected surfaces.\n",
                data->frameCount, pixelX, pixelY, eye[0], eye[1], eye[2], hits.size());
            for (size_t h = 0; h < std::min<size_t>(hits.size(), 12); ++h)
            {
                const auto &hit = hits[h];
                const auto &s = *hit.surface;
                const char *texture = s.textureIndex < world->textures.size() ? world->textures[s.textureIndex].name.c_str() : "<none>";
                Com_Printf(CON_CHANNEL_GFX,
                    "IW4 pixel hit %zu distance %.2f source %u texture '%s' indices %u+%u state %08x/%08x sort %u lighting %u vertexColor %08x.\n",
                    h, hit.distance, s.sourceSurfaceIndex, texture, s.firstIndex, s.indexCount, s.stateBits0, s.stateBits1,
                    static_cast<unsigned>(s.sortKey), s.usesVertexLighting ? 1u : 0u, world->vertices[hit.vertex[0]].color);
                float uv[2]{};
                const float weights[3] = { 1.0f - hit.u - hit.w, hit.u, hit.w };
                float vertexAlpha = 0.0f;
                for (unsigned vtx = 0; vtx < 3; ++vtx)
                {
                    vertexAlpha += weights[vtx] * static_cast<float>(world->vertices[hit.vertex[vtx]].color >> 24) / 255.0f;
                    for (unsigned axis = 0; axis < 2; ++axis)
                        uv[axis] += weights[vtx] * world->vertices[hit.vertex[vtx]].texCoord[axis];
                }
                Com_Printf(CON_CHANNEL_GFX,
                    "IW4 pixel interpolation %zu vertexAlpha %.4f barycentric %.4f/%.4f/%.4f fallback %08x/%08x.\n",
                    h, vertexAlpha, weights[0], weights[1], weights[2], s.fallbackStateBits0, s.fallbackStateBits1);
                uint32_t sample = 0;
                if (s.textureIndex < world->textures.size() && ProbePreviewTexture(world->textures[s.textureIndex].gpuTexture, uv[0], uv[1], sample))
                    Com_Printf(CON_CHANNEL_GFX, "IW4 pixel texture sample %zu uv %.4f %.4f top-mip ARGB %08x.\n", h, uv[0], uv[1], sample);
            }
        }
    }
    if (!Dvar_GetInt("t4preview_modelreceiverprobe"))
    {
        if (s_modelReceiverProbe.normal) s_modelReceiverProbe.normal->Release();
        if (s_modelReceiverProbe.offset) s_modelReceiverProbe.offset->Release();
        if (s_modelReceiverProbe.shadowed) s_modelReceiverProbe.shadowed->Release();
        s_modelReceiverProbe = {};
    }
    else if (!s_modelReceiverProbe.selected)
    {
        s_modelReceiverProbe.selected = true;
        const float *eye = info->viewInfo->viewParms.origin;
        const float *forward = info->viewInfo->viewParms.axis[0];
        const D3DXVECTOR3 origin(eye[0], eye[1], eye[2]), direction(forward[0], forward[1], forward[2]);
        float nearest = std::numeric_limits<float>::max();
        const ProviderRecord *hit = nullptr;
        for (const ProviderRecord &candidate : frame.records)
        {
            if (candidate.instanceIndex >= UINT32_MAX - 1 || !candidate.sunLit) continue;
            const PreviewStaticModelInstance *instance = ProviderModelInstance(frame, candidate.instanceIndex);
            if (!instance) continue;
            D3DXMATRIX placement, inverse;
            BuildStaticModelWorldMatrix(*instance, placement);
            if (!D3DXMatrixInverse(&inverse, nullptr, &placement)) continue;
            D3DXVECTOR3 localOrigin, localDirection;
            D3DXVec3TransformCoord(&localOrigin, &origin, &inverse);
            D3DXVec3TransformNormal(&localDirection, &direction, &inverse);
            for (uint32_t k = 0; k + 2 < candidate.indexCount; k += 3)
            {
                const uint32_t ia = world->indices[candidate.firstIndex+k], ib = world->indices[candidate.firstIndex+k+1], ic = world->indices[candidate.firstIndex+k+2];
                if (ia >= world->vertices.size() || ib >= world->vertices.size() || ic >= world->vertices.size()) continue;
                const float *a=world->vertices[ia].xyz, *b=world->vertices[ib].xyz, *c=world->vertices[ic].xyz;
                float e1[3],e2[3],p[3],t[3],q[3];
                const float ray[3]={localDirection.x,localDirection.y,localDirection.z};
                for(int j=0;j<3;++j){e1[j]=b[j]-a[j];e2[j]=c[j]-a[j];t[j]=(&localOrigin.x)[j]-a[j];}
                Cross(ray,e2,p); const float det=Dot(e1,p); if(std::fabs(det)<1e-7f)continue;
                const float inv=1.0f/det,u=Dot(t,p)*inv; if(u<0 || u>1)continue;
                Cross(t,e1,q);const float v=Dot(ray,q)*inv;if(v<0 || u+v>1)continue;
                const float distance=Dot(e2,q)*inv;
                if(distance>0 && distance<nearest){nearest=distance;hit=&candidate;}
            }
        }
        if (hit)
        {
            s_modelReceiverProbe.firstIndex=hit->firstIndex; s_modelReceiverProbe.instanceIndex=hit->instanceIndex;
            const auto *instance=ProviderModelInstance(frame,hit->instanceIndex);
            const char *name=instance && instance->modelIndex<world->staticModels.size() ? world->staticModels[instance->modelIndex].name.c_str() : "<unknown>";
            Com_Printf(CON_CHANNEL_SYSTEM,"T4 model receiver probe selected '%s' instance %u index %u original pass %u at distance %.1f.\n",
                name,hit->instanceIndex,hit->firstIndex,hit->originalMaterialIndex!=UINT32_MAX ? 1u : 0u,nearest);
        }
        else Com_Printf(CON_CHANNEL_SYSTEM,"T4 model receiver probe: no sun-lit model under crosshair.\n");
    }
    // A one-shot source-data probe for the world surface under the crosshair.
    // Run only on demand so normal gameplay does no extra CPU tracing.
    static bool shadowSurfaceProbeDone = false;
    const float *probeOrigin = info->viewInfo->viewParms.origin;
    if (!shadowSurfaceProbeDone && scene.sceneDObjCount > 0 && data->frameCount >= 432
        && probeOrigin[1] > 100.0f && probeOrigin[2] > 30.0f)
    {
        shadowSurfaceProbeDone = true;
        const float *origin = probeOrigin;
        const float *direction = info->viewInfo->viewParms.axis[0];
        struct SurfaceHit { float distance; const PreviewSurface *surface; };
        std::unordered_map<uint32_t, SurfaceHit> nearestBySourceSurface;
        for (const PreviewSurface &surface : world->surfaces)
        {
            if (!surface.cameraVisible || surface.skyPortal) continue;
            for (uint32_t k = 0; k + 2 < surface.indexCount; k += 3)
            {
                const float *a = world->vertices[world->indices[surface.firstIndex + k]].xyz;
                const float *b = world->vertices[world->indices[surface.firstIndex + k + 1]].xyz;
                const float *c = world->vertices[world->indices[surface.firstIndex + k + 2]].xyz;
                float e1[3], e2[3], p[3], t[3], q[3];
                for (int i = 0; i < 3; ++i) { e1[i] = b[i] - a[i]; e2[i] = c[i] - a[i]; t[i] = origin[i] - a[i]; }
                Cross(direction, e2, p);
                const float det = Dot(e1, p);
                if (std::fabs(det) < 1.0e-7f) continue;
                const float inv = 1.0f / det;
                const float u = Dot(t, p) * inv;
                if (u < 0.0f || u > 1.0f) continue;
                Cross(t, e1, q);
                const float v = Dot(direction, q) * inv;
                if (v < 0.0f || u + v > 1.0f) continue;
                const float distance = Dot(e2, q) * inv;
                if (distance > 0.0f)
                {
                    auto found = nearestBySourceSurface.find(surface.sourceSurfaceIndex);
                    if (found == nearestBySourceSurface.end() || distance < found->second.distance)
                        nearestBySourceSurface[surface.sourceSurfaceIndex] = { distance, &surface };
                }
            }
        }
        std::vector<SurfaceHit> orderedHits;
        orderedHits.reserve(nearestBySourceSurface.size());
        for (const auto &entry : nearestBySourceSurface) orderedHits.push_back(entry.second);
        std::sort(orderedHits.begin(), orderedHits.end(), [](const SurfaceHit &a, const SurfaceHit &b)
            { return a.distance < b.distance; });
        const T4OatGfxWorldView *source = DB_T4OatGetWorldView();
        if (!orderedHits.empty() && source)
        {
            s_colorTraceSurfaceCount = static_cast<unsigned>(std::min<size_t>(
                orderedHits.size(), s_colorTraceSurfaceIndices.size()));
            s_colorTraceSurfaceFrame = data->frameCount;
            s_colorTraceDrawCount = 0;
            for (unsigned i = 0; i < s_colorTraceSurfaceCount; ++i)
                s_colorTraceSurfaceIndices[i] = orderedHits[i].surface->sourceSurfaceIndex;
            Com_Printf(CON_CHANNEL_SYSTEM,
                "T4 shadow surface probe frame %u: eye [%.2f %.2f %.2f], axis [%.3f %.3f %.3f], %zu intersected source surfaces:\n",
                data->frameCount, origin[0], origin[1], origin[2], direction[0], direction[1], direction[2], orderedHits.size());
            for (size_t i = 0; i < std::min<size_t>(orderedHits.size(), 12); ++i)
            {
                const PreviewSurface &hit = *orderedHits[i].surface;
                if (hit.sourceSurfaceIndex >= source->surfaceCount) continue;
                const T4::GfxSurface &original = source->surfaces[hit.sourceSurfaceIndex];
                const T4::Material *material = DB_T4OatResolveMaterial(original.material);
                const char *textureName = hit.textureIndex < world->textures.size()
                    ? world->textures[hit.textureIndex].name.c_str() : "<none>";
                const PreviewTexture *texture = hit.textureIndex < world->textures.size()
                    ? &world->textures[hit.textureIndex] : nullptr;
                Com_Printf(CON_CHANNEL_SYSTEM,
                    "  #%u distance %.5f hit [%.2f %.2f %.2f] surface %u material '%s' texture '%s' sourceFormat %d gpuFormat %d mips %u sourceResult %u flags 0x%x gameFlags 0x%x cameraRegion %u sortKey %u colorState %08x/%08x casts %u buildTechnique %u shadowState %08x/%08x triangles %u.\n",
                    static_cast<unsigned>(i), orderedHits[i].distance,
                    origin[0] + direction[0] * orderedHits[i].distance,
                    origin[1] + direction[1] * orderedHits[i].distance,
                    origin[2] + direction[2] * orderedHits[i].distance,
                    hit.sourceSurfaceIndex, material && material->info.name ? material->info.name : "<missing>", textureName,
                    texture ? texture->sourceFormat : -1, texture ? static_cast<int>(texture->format) : -1,
                    texture ? texture->mipCount : 0, texture ? static_cast<unsigned>(texture->sourceResult) : 0,
                    static_cast<unsigned>(static_cast<uint8_t>(original.flags)), material ? material->info.gameFlags : 0,
                    static_cast<unsigned>(hit.cameraRegion), static_cast<unsigned>(hit.sortKey), hit.stateBits0, hit.stateBits1,
                    hit.castsSunShadow ? 1u : 0u, hit.hasShadowBuildTechnique ? 1u : 0u,
                    hit.shadowStateBits0, hit.shadowStateBits1, hit.indexCount / 3);
            }
        }
        else Com_Printf(CON_CHANNEL_SYSTEM, "T4 shadow surface probe frame %u: no world triangle under crosshair.\n", data->frameCount);
    }
    auto traceT4WorldDraw = [&](const ProviderRecord &record, unsigned drawSurfIndex,
        unsigned recordIndex, HRESULT result, const char *passName)
    {
        if (std::strcmp(passName, "color") != 0 || !s_colorTraceSurfaceCount
            || (world->isIw4 && data->frameCount != s_colorTraceSurfaceFrame)
            || s_colorTraceDrawCount >= 96 || record.instanceIndex != UINT32_MAX)
            return;
        const uint64_t recordEnd = static_cast<uint64_t>(record.firstIndex) + record.indexCount;
        for (unsigned targetIndex = 0; targetIndex < s_colorTraceSurfaceCount; ++targetIndex)
        {
            const uint32_t sourceSurfaceIndex = s_colorTraceSurfaceIndices[targetIndex];
            const auto surface = std::find_if(world->surfaces.begin(), world->surfaces.end(),
                [sourceSurfaceIndex, &record, recordEnd](const PreviewSurface &candidate)
                {
                    const uint64_t surfaceEnd = static_cast<uint64_t>(candidate.firstIndex) + candidate.indexCount;
                    return candidate.sourceSurfaceIndex == sourceSurfaceIndex
                        && candidate.firstIndex >= record.firstIndex && surfaceEnd <= recordEnd;
                });
            if (surface == world->surfaces.end())
                continue;

            DWORD zEnable = 0, zWrite = 0, zFunction = 0, colorWrite = 0, alphaBlend = 0;
            device->GetRenderState(D3DRS_ZENABLE, &zEnable);
            device->GetRenderState(D3DRS_ZWRITEENABLE, &zWrite);
            device->GetRenderState(D3DRS_ZFUNC, &zFunction);
            device->GetRenderState(D3DRS_COLORWRITEENABLE, &colorWrite);
            device->GetRenderState(D3DRS_ALPHABLENDENABLE, &alphaBlend);
            if (world->isIw4)
            {
                DWORD bias = 0, slope = 0, alphaTest = 0, alphaFunc = 0, alphaRef = 0, cull = 0;
                DWORD srcBlend = 0, dstBlend = 0, srgb = 0;
                device->GetRenderState(D3DRS_DEPTHBIAS, &bias);
                device->GetRenderState(D3DRS_SLOPESCALEDEPTHBIAS, &slope);
                device->GetRenderState(D3DRS_ALPHATESTENABLE, &alphaTest);
                device->GetRenderState(D3DRS_ALPHAFUNC, &alphaFunc);
                device->GetRenderState(D3DRS_ALPHAREF, &alphaRef);
                device->GetRenderState(D3DRS_CULLMODE, &cull);
                device->GetRenderState(D3DRS_SRCBLEND, &srcBlend);
                device->GetRenderState(D3DRS_DESTBLEND, &dstBlend);
                device->GetRenderState(D3DRS_SRGBWRITEENABLE, &srgb);
                const char *texture = record.textureIndex < world->textures.size()
                    ? world->textures[record.textureIndex].name.c_str() : "<none>";
                Com_Printf(CON_CHANNEL_GFX,
                    "IW4 D3D9 draw source %u texture '%s' indices %u+%u Z %u/%u/%u bias %08x/%08x alphaTest %u/%u/%u blend %u/%u/%u cull %u color %x sRGB %u.\n",
                    sourceSurfaceIndex, texture, record.firstIndex, record.indexCount, zEnable, zWrite, zFunction,
                    bias, slope, alphaTest, alphaFunc, alphaRef, alphaBlend, srcBlend, dstBlend, cull, colorWrite, srgb);
            }
            const GfxDrawSurf &key = info->drawSurfs[drawSurfIndex];
            const GfxDrawSurf *previous = drawSurfIndex ? &info->drawSurfs[drawSurfIndex - 1] : nullptr;
            const GfxDrawSurf *next = drawSurfIndex + 1 < info->drawSurfCount
                ? &info->drawSurfs[drawSurfIndex + 1] : nullptr;
            Com_Printf(CON_CHANNEL_GFX,
                "T4 BSP D3D9 trace frame %u pass %s/%u list %u/%u record %u sourceSurface %u indices %u+%u triangles %u hr 0x%08x state Z %u/%u/%u color 0x%x blend %u sort %u/%u neighbors %u:%u/%u %u:%u/%u.\n",
                data->frameCount, passName, static_cast<unsigned>(info->baseTechType),
                drawSurfIndex, info->drawSurfCount, recordIndex, sourceSurfaceIndex,
                record.firstIndex, record.indexCount, record.indexCount / 3,
                static_cast<unsigned>(result), zEnable, zWrite, zFunction, colorWrite, alphaBlend,
                static_cast<unsigned>(key.fields.primarySortKey),
                static_cast<unsigned>(key.fields.materialSortedIndex),
                previous ? static_cast<unsigned>(previous->fields.surfType) : UINT32_MAX,
                previous ? static_cast<unsigned>(previous->fields.primarySortKey) : UINT32_MAX,
                previous ? static_cast<unsigned>(previous->fields.materialSortedIndex) : UINT32_MAX,
                next ? static_cast<unsigned>(next->fields.surfType) : UINT32_MAX,
                next ? static_cast<unsigned>(next->fields.primarySortKey) : UINT32_MAX,
                next ? static_cast<unsigned>(next->fields.materialSortedIndex) : UINT32_MAX);
            ++s_colorTraceDrawCount;
        }
    };
    if (s_uploadedWorld != world || s_uploadedDevice != device)
    {
        ReleasePreviewTextures(s_uploadedWorld.get());
        ReleasePreviewBuffers();
        s_uploadedWorld = world;
        s_uploadedDevice = device;
        s_failedUploadWorld = nullptr;
        if (!UploadPreviewBuffers(world))
        {
            s_failedUploadWorld = world.get();
            Com_Error(ERR_DROP, "T4 provider geometry upload failed; submitted scene records cannot be drawn.\n");
        }
    }
    if (s_failedUploadWorld == world.get() || !s_vertexBuffer || !s_indexBuffer)
        Com_Error(ERR_DROP, "T4 provider geometry buffers are unavailable for submitted scene records.\n");
    // Exercise the same release and upload path used when the device or world
    // changes. Latch the diagnostic so it cannot repeatedly reload archives.
    static bool iw4TextureRecreationRequested = false;
    const bool recreateIw4Textures = world->isIw4 && Dvar_GetBool("iw4preview_recreateTextures");
    if (!recreateIw4Textures) iw4TextureRecreationRequested = false;
    if (recreateIw4Textures && !iw4TextureRecreationRequested)
    {
        iw4TextureRecreationRequested = true;
        ReleasePreviewTextures(world.get());
        UploadPreviewTextures(*world);
        Com_Printf(CON_CHANNEL_GFX, "IW4 preview texture recreation completed with %u upload failures.\n",
            world->textureUploadFailureCount);
    }
    EnsureWaterSnapshotBuffer(device);
    if (floatZPass)
    {
        if (!EnsureT4FloatZShaders(device))
        {
            Com_PrintWarning(CON_CHANNEL_GFX, "T4 float-Z shader unavailable; refraction cannot use scene depth.\n");
            return count;
        }
        UploadPreviewTextures(*world);
        IDirect3DStateBlock9 *saved = nullptr;
        if (FAILED(device->CreateStateBlock(D3DSBT_ALL, &saved)) || !saved || FAILED(saved->Capture()))
        { if (saved) saved->Release(); return count; }
        const auto &vp = info->viewInfo->sceneViewport;
        D3DVIEWPORT9 viewport{static_cast<DWORD>(vp.x),static_cast<DWORD>(vp.y),static_cast<DWORD>(vp.width),static_cast<DWORD>(vp.height),0.015625f,1.0f};
        device->SetViewport(&viewport);
        device->SetFVF(T4_PREVIEW_FVF);
        device->SetStreamSource(0,s_vertexBuffer,0,sizeof(PreviewVertex));
        device->SetIndices(s_indexBuffer);
        device->SetVertexShader(s_t4FloatZVertexShader);
        device->SetPixelShader(s_t4FloatZPixelShader);
        D3DXMATRIX view, projection;
        std::memcpy(&view,info->viewInfo->viewParms.viewMatrix.m,sizeof(view));
        std::memcpy(&projection,info->viewInfo->viewParms.projectionMatrix.m,sizeof(projection));
        const int gpuQuerySlot = profileDraw
            ? R_T4Scene_BeginGpuQuery(device, info->baseTechType, data->frameCount) : -1;
        unsigned nativeFloatZDraws = 0;
        unsigned nativeFloatZRecords = 0;
        unsigned nativeFloatZGpuPasses = 0;
        unsigned nativeFloatZStreams = 0;
        unsigned nativeFloatZConstants = 0;
        unsigned genericFloatZDraws = 0;
        for (unsigned n=0; n<count; ++n)
        {
            const unsigned index=info->drawSurfs[first+n].fields.objectId;
            if(index>=frame.records.size()) continue;
            const ProviderRecord &record=frame.records[index];
            if(record.instanceIndex==UINT32_MAX-1 || record.lightingMode==T4BakedLightingMode::SceneRefractive
                || (record.stateBits0 & T4::GFXS0_BLENDOP_RGB_MASK)) continue;
            D3DMATRIX placement{};
            D3DXMatrixIdentity(reinterpret_cast<D3DXMATRIX *>(&placement));
            if(record.instanceIndex!=UINT32_MAX)
            {
                const PreviewStaticModelInstance *modelInstance = ProviderModelInstance(frame, record.instanceIndex);
                if (!modelInstance) continue;
                BuildStaticModelWorldMatrix(*modelInstance,placement);
            }
            D3DXMATRIX worldView,wvp;
            D3DXMatrixMultiply(&worldView,reinterpret_cast<const D3DXMATRIX *>(&placement),&view);
            D3DXMatrixMultiply(&wvp,&worldView,&projection);
            if (record.floatZMaterialIndex < world->floatZMaterials.size())
            {
                ++nativeFloatZRecords;
                const PreviewFloatZMaterial &material = world->floatZMaterials[record.floatZMaterialIndex];
                T4OriginalGpuPass *nativePass = GetT4OriginalGpuPass(device, material.pass, material.worldFormat);
                if (nativePass) ++nativeFloatZGpuPasses;
                if (nativePass && record.instanceIndex == UINT32_MAX && s_originalVertexBuffer
                    && (!material.worldFormat || s_layerVertexBuffer))
                {
                    ++nativeFloatZStreams;
                    device->SetVertexDeclaration(nativePass->declaration);
                    device->SetStreamSource(0, s_originalVertexBuffer, 0, sizeof(T4::GfxWorldVertex));
                    if (material.worldFormat)
                        device->SetStreamSource(1, s_layerVertexBuffer, 0, sizeof(PreviewLayerVertex));
                    device->SetIndices(s_indexBuffer);
                    device->SetVertexShader(nativePass->vertexShader);
                    device->SetPixelShader(nativePass->pixelShader);
                    GfxCmdBufSourceState *codeSource = args->context.source;
                    bool codeConstantsReady = codeSource != nullptr;
                    static bool loggedFloatZCodeBindingFailure = false;
                    if (!codeSource && !loggedFloatZCodeBindingFailure)
                    {
                        Com_PrintWarning(CON_CHANNEL_GFX, "T4 float-Z authored pass skipped: renderer code-constant source is unavailable.\n");
                        loggedFloatZCodeBindingFailure = true;
                    }
                    const unsigned passArgumentCount = material.pass->perPrimArgCount
                        + material.pass->perObjArgCount + material.pass->stableArgCount;
                    for (unsigned argumentIndex = 0; codeConstantsReady && argumentIndex < passArgumentCount; ++argumentIndex)
                    {
                        if (argumentIndex < 16 && (material.unusedCodeArgumentMask & (1u << argumentIndex)))
                            continue;
                        const T4::MaterialShaderArgument &argument = material.pass->args[argumentIndex];
                        const int sourceIndex = TranslateT4FloatZCodeConstant(
                            argument.u.codeConst.index, material.pass->vertexShader, argument.dest);
                        const float *constantData = nullptr;
                        if (sourceIndex < 0 || sourceIndex >= CONST_SRC_TOTAL_COUNT)
                        {
                            codeConstantsReady = false;
                            if (!loggedFloatZCodeBindingFailure)
                            {
                                Com_PrintWarning(CON_CHANNEL_GFX,
                                    "T4 float-Z authored pass skipped: T4 code %u translated to invalid source %d.\n",
                                    argument.u.codeConst.index, sourceIndex);
                                loggedFloatZCodeBindingFailure = true;
                            }
                            break;
                        }
                        if (sourceIndex < CONST_SRC_FIRST_CODE_MATRIX)
                        {
                            if (argument.u.codeConst.firstRow != 0 || argument.u.codeConst.rowCount != 1
                                || !codeSource->constVersions[sourceIndex])
                            {
                                codeConstantsReady = false;
                                if (!loggedFloatZCodeBindingFailure)
                                {
                                    Com_PrintWarning(CON_CHANNEL_GFX,
                                        "T4 float-Z authored pass skipped: T4 code %u source %d has scalar version %u, first row %u, rows %u.\n",
                                        argument.u.codeConst.index, sourceIndex, codeSource->constVersions[sourceIndex],
                                        argument.u.codeConst.firstRow, argument.u.codeConst.rowCount);
                                    loggedFloatZCodeBindingFailure = true;
                                }
                                break;
                            }
                            constantData = codeSource->input.consts[sourceIndex];
                        }
                        else
                        {
                            if (!codeSource->matrixVersions[(sourceIndex - CONST_SRC_FIRST_CODE_MATRIX) >> 2])
                            {
                                codeConstantsReady = false;
                                if (!loggedFloatZCodeBindingFailure)
                                {
                                    Com_PrintWarning(CON_CHANNEL_GFX,
                                        "T4 float-Z authored pass skipped: T4 matrix code %u source %d lacks matrix version.\n",
                                        argument.u.codeConst.index, sourceIndex);
                                    loggedFloatZCodeBindingFailure = true;
                                }
                                break;
                            }
                            constantData = reinterpret_cast<const float *>(R_GetCodeMatrix(codeSource,
                                static_cast<uint32_t>(sourceIndex), argument.u.codeConst.firstRow));
                        }
                        if (FAILED(device->SetVertexShaderConstantF(argument.dest, constantData,
                            argument.u.codeConst.rowCount)))
                        {
                            codeConstantsReady = false;
                            if (!loggedFloatZCodeBindingFailure)
                            {
                                Com_PrintWarning(CON_CHANNEL_GFX,
                                    "T4 float-Z authored pass skipped: D3D rejected constant destination %u (T4 code %u).\n",
                                    argument.dest, argument.u.codeConst.index);
                                loggedFloatZCodeBindingFailure = true;
                            }
                        }
                    }
                    if (codeConstantsReady)
                    {
                        ++nativeFloatZConstants;
                        ApplyPreviewMaterialState(device, material.stateBits0, material.stateBits1);
                        device->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE);
                        device->SetRenderState(D3DRS_ZENABLE, D3DZB_TRUE);
                        device->SetRenderState(D3DRS_ZWRITEENABLE, TRUE);
                        device->SetRenderState(D3DRS_ZFUNC, D3DCMP_LESSEQUAL);
                        const HRESULT nativeHr = device->DrawIndexedPrimitive(D3DPT_TRIANGLELIST, 0, 0,
                            static_cast<UINT>(world->vertices.size()), record.firstIndex, record.indexCount / 3);
                        traceT4WorldDraw(record, first + n, index, nativeHr, "native T4 float-Z");
                        if (FAILED(nativeHr))
                        {
                            saved->Apply(); saved->Release();
                            Com_Error(ERR_DROP, "T4 native float-Z draw failed (0x%08x).\n", static_cast<unsigned>(nativeHr));
                        }
                        if (profileDraw)
                        {
                            ++drawProfile.drawCalls;
                            drawProfile.triangles += record.indexCount / 3;
                        }
                        ++nativeFloatZDraws;
                        continue;
                    }
                }
            }
            device->SetFVF(T4_PREVIEW_FVF);
            device->SetStreamSource(0, s_vertexBuffer, 0, sizeof(PreviewVertex));
            device->SetStreamSource(1, nullptr, 0, 0);
            device->SetVertexShader(s_t4FloatZVertexShader);
            device->SetPixelShader(s_t4FloatZPixelShader);
            device->SetIndices(s_indexBuffer);
            device->SetVertexShaderConstantF(0,&wvp._11,4);
            const uint32_t floatZStateBits0 = record.floatZMaterialIndex < world->floatZMaterials.size()
                ? world->floatZMaterials[record.floatZMaterialIndex].stateBits0 : record.stateBits0;
            const uint32_t floatZStateBits1 = record.floatZMaterialIndex < world->floatZMaterials.size()
                ? world->floatZMaterials[record.floatZMaterialIndex].stateBits1 : record.stateBits1;
            ApplyPreviewMaterialState(device, floatZStateBits0, floatZStateBits1, reverseCullFacesForNativeView);
            device->SetRenderState(D3DRS_ALPHABLENDENABLE,FALSE);
            device->SetRenderState(D3DRS_ZENABLE,D3DZB_TRUE);
            device->SetRenderState(D3DRS_ZWRITEENABLE,TRUE);
            device->SetRenderState(D3DRS_ZFUNC,D3DCMP_LESSEQUAL);
            IDirect3DBaseTexture9 *texture=record.textureIndex<world->textures.size() ? world->textures[record.textureIndex].gpuTexture : nullptr;
            if(!texture && rgp.whiteImage) texture=rgp.whiteImage->texture.basemap;
            device->SetTexture(0,texture);
            if(record.textureIndex<world->textures.size()) SetTextureSampler(device,record.samplerState,world->textures[record.textureIndex].mipCount);
            const HRESULT hr=device->DrawIndexedPrimitive(D3DPT_TRIANGLELIST,0,0,static_cast<UINT>(world->vertices.size()),record.firstIndex,record.indexCount/3);
            traceT4WorldDraw(record, first + n, index, hr, "float-Z");
            if(FAILED(hr)) {saved->Apply();saved->Release();Com_Error(ERR_DROP,"T4 float-Z draw failed (0x%08x).\n",static_cast<unsigned>(hr));}
            if (profileDraw)
            {
                ++drawProfile.drawCalls;
                drawProfile.triangles += record.indexCount / 3;
            }
            ++genericFloatZDraws;
        }
        static bool loggedFloatZCoverage = false;
        if (developer && developer->current.integer != 0
            && !loggedFloatZCoverage && nativeFloatZDraws + genericFloatZDraws)
        {
            Com_Printf(CON_CHANNEL_GFX,
                "T4 float-Z provider coverage: %u material records, %u mapped passes, %u usable streams, %u bound code-constant sets, %u authored draws, %u generic fallback draws.\n",
                nativeFloatZRecords, nativeFloatZGpuPasses, nativeFloatZStreams, nativeFloatZConstants,
                nativeFloatZDraws, genericFloatZDraws);
            loggedFloatZCoverage = true;
        }
        R_T4Scene_EndGpuQuery(gpuQuerySlot);
        saved->Apply(); saved->Release();
        s_t4FloatZFrame = data->frameCount;
        if (profileDraw)
        {
            drawProfile.cpuMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - drawStart).count();
            R_T4Scene_RecordDrawTime(info->baseTechType, drawProfile);
        }
        return count;
    }
    if (!world->isIw4 && !world->modelVisibilitySamplesResolved && Dvar_GetInt("t4preview_bakedlighting") == 1)
    {
        world->modelVisibilitySamplesResolved=true;unsigned recovered=0,valid=0;
        for(auto &instance:world->staticModelInstances)
        {
            if(!instance.lightingValid && BuildT4StaticModelLighting(world->lightGrid,instance.lightingOrigin,instance.primaryLight,instance.groundLighting,instance.lightingPixels,true))
            {instance.lightingValid=true;++recovered;}
            if(instance.lightingValid)++valid;
        }
        if(recovered)RefreshT4ModelLightingVolume(*world);
        if (developer && developer->current.integer != 0)
            Com_Printf(CON_CHANNEL_SYSTEM,"T4 static-model light visibility: %u additional placements resolved; %u/%zu have original samples.\n",recovered,valid,world->staticModelInstances.size());
    }
    if (s_stateBlockDevice != device)
    {
        if (s_stateBlock) s_stateBlock->Release();
        s_stateBlock = nullptr;
        const HRESULT createHr = device->CreateStateBlock(D3DSBT_ALL, &s_stateBlock);
        if (FAILED(createHr) || !s_stateBlock)
            Com_Error(ERR_DROP, "T4 provider state-block creation failed (0x%08x).\n", static_cast<unsigned>(createHr));
        s_stateBlockDevice = device;
    }
    const HRESULT captureHr = s_stateBlock->Capture();
    if (FAILED(captureHr))
        Com_Error(ERR_DROP, "T4 provider state capture failed (0x%08x).\n", static_cast<unsigned>(captureHr));
    static bool loggedDispatch = false;
    if (!loggedDispatch)
    {
        Com_Printf(CON_CHANNEL_GFX, "T4 provider backend dispatch: %u records in native draw list, scene target and native camera.\n", count);
        loggedDispatch = true;
    }
    const bool textures = Dvar_GetInt("t4preview_textures") != 0;
    if (textures) UploadPreviewTextures(*world);
    const bool hasBakedLightingRecords = std::any_of(frame.records.begin(), frame.records.end(), [](const ProviderRecord &record)
    {
        return record.instanceIndex == UINT32_MAX && record.lightingMode != T4BakedLightingMode::None;
    });
    const int lightingModeSelection = Dvar_GetInt("t4preview_bakedlighting");
    const bool bakedLightingShaderAvailable = textures && hasBakedLightingRecords
        && (world->isIw4 ? Dvar_GetBool("iw4preview_lightmaps") && EnsureIw4BakedLightingShader(device)
            : lightingModeSelection == 1 && EnsureT4BakedLightingShader(device));
    D3DMATRIX identity{};
    identity._11 = identity._22 = identity._33 = identity._44 = 1.0f;
    D3DMATRIX view{}, projection{};
    memcpy(&view, info->viewInfo->viewParms.viewMatrix.m, sizeof(view));
    memcpy(&projection, info->viewInfo->viewParms.projectionMatrix.m, sizeof(projection));
    const GfxViewport &v = info->viewInfo->sceneViewport;
    D3DVIEWPORT9 viewport{ static_cast<DWORD>(v.x), static_cast<DWORD>(v.y),
        static_cast<DWORD>(v.width), static_cast<DWORD>(v.height), 0.015625f, 1.0f };
    device->SetViewport(&viewport);
    device->SetTransform(D3DTS_WORLD, &identity);
    device->SetTransform(D3DTS_VIEW, &view);
    device->SetTransform(D3DTS_PROJECTION, &projection);
    device->SetVertexShader(nullptr);
    device->SetPixelShader(nullptr);
    device->SetFVF(T4_PREVIEW_FVF);
    device->SetStreamSource(0, s_vertexBuffer, 0, sizeof(PreviewVertex));
    device->SetIndices(s_indexBuffer);
    device->SetRenderState(D3DRS_LIGHTING, FALSE);
    device->SetRenderState(D3DRS_ZENABLE, D3DZB_TRUE);
    device->SetRenderState(D3DRS_ZWRITEENABLE, TRUE);
    device->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
    device->SetRenderState(D3DRS_FOGENABLE, FALSE);
    device->SetRenderState(D3DRS_FILLMODE, D3DFILL_SOLID);
    device->SetRenderState(D3DRS_DIFFUSEMATERIALSOURCE, D3DMCS_COLOR1);
    device->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
    device->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
    device->SetTextureStageState(1, D3DTSS_TEXCOORDINDEX, 1);
    device->SetTextureStageState(2, D3DTSS_COLOROP, D3DTOP_DISABLE);
    device->SetTextureStageState(3, D3DTSS_COLOROP, D3DTOP_DISABLE);
    if (bakedLightingShaderAvailable && !world->isIw4)
    {
        const float sunDirection[4] = { world->sunDirection[0], world->sunDirection[1], world->sunDirection[2], 0.0f };
        const float sunColor[4] = { world->sunColor[0], world->sunColor[1], world->sunColor[2], 0.0f };
        device->SetPixelShaderConstantF(0, sunDirection, 1);
        device->SetPixelShaderConstantF(1, sunColor, 1);
    }
    unsigned bakedLitRecordCount = 0;
    unsigned bakedSunRecordCount = 0;
    unsigned originalNormalDetailCount = 0;
    unsigned originalModelCount = 0;
    unsigned shadowWorldReceiverBatches = 0;
    unsigned shadowModelReceiverBatches = 0;
    uint64_t shadowReceiverTriangles = 0;
    T4ShadowReceiverPixelConstantCache shadowReceiverPixelConstants{};
    shadowReceiverPixelConstants.collectCounts = profileDraw;
    auto drawShadowReceiver = [&](const ProviderRecord &record, const D3DMATRIX &placement, bool originalWorldDepth)
    {
        const auto receiverStart = profileDraw ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
        const bool drawn = DrawT4SunShadowReceiver(device, *world, record, view, projection,
            placement, info->viewInfo, shadowReceiverPixelConstants, originalWorldDepth);
        if (profileDraw)
            drawProfile.shadowReceiverMs += std::chrono::duration<double, std::milli>(
                std::chrono::steady_clock::now() - receiverStart).count();
        return drawn;
    };
    auto drawOriginalNormalDetail = [&](const ProviderRecord &record, const D3DMATRIX &placement,
        unsigned drawSurfIndex, unsigned recordIndex)
    {
        const bool drawn = DrawT4OriginalNormalDetail(device, *world, record, view, projection, placement,
            info->viewInfo->viewParms.origin, args->context.source, info->viewInfo->sceneViewport,
            data->frameCount, drawSurfIndex, recordIndex, static_cast<unsigned>(info->baseTechType));
        shadowReceiverPixelConstants.InvalidateAll();
        return drawn;
    };
    const int gpuQuerySlot = profileDraw
        ? R_T4Scene_BeginGpuQuery(device, info->baseTechType, data->frameCount) : -1;
    bool waterSnapshotUploaded = false;
    if (!frame.waterTiles.empty() && !frame.waterVertices[0].empty()
        && frame.waterVertices[0].size() == frame.waterVertices[1].size()
        && s_waterSnapshotBuffers[0] && s_waterSnapshotBuffers[1]
        && s_waterFarDeclaration
        && s_waterNearIndexBuffer && s_waterFarIndexBuffer
        && s_waterNearDeclaration && s_waterNearVertexShader && s_waterNearPixelShader)
    {
        waterSnapshotUploaded = true;
        for (unsigned snapshot = 0; snapshot < 2; ++snapshot)
        {
            const size_t byteCount = frame.waterVertices[snapshot].size() * sizeof(T4WaterPackedVertex);
            void *locked = nullptr;
            const HRESULT lockResult = s_waterSnapshotBuffers[snapshot]->Lock(0,
                static_cast<UINT>(byteCount), &locked, D3DLOCK_DISCARD);
            if (FAILED(lockResult) || !locked)
            {
                Com_PrintWarning(CON_CHANNEL_GFX,
                    "T4 authored water snapshot %u lock failed (0x%08lx).\n", snapshot, lockResult);
                waterSnapshotUploaded = false;
                break;
            }
            std::memcpy(locked, frame.waterVertices[snapshot].data(), byteCount);
            const HRESULT unlockResult = s_waterSnapshotBuffers[snapshot]->Unlock();
            if (FAILED(unlockResult))
            {
                Com_PrintWarning(CON_CHANNEL_GFX,
                    "T4 authored water snapshot %u unlock failed (0x%08lx).\n", snapshot, unlockResult);
                waterSnapshotUploaded = false;
                break;
            }
        }
    }
    for (unsigned n = 0; n < count; ++n)
    {
        const unsigned index = info->drawSurfs[first + n].fields.objectId;
        if (index >= frame.records.size()) continue;
        const ProviderRecord &record = frame.records[index];
        if (record.waterTileIndex != UINT16_MAX)
        {
            if (info->baseTechType == TECHNIQUE_DEPTH_PREPASS || !waterSnapshotUploaded
                || record.waterTileIndex >= frame.waterTiles.size() || !args->context.source)
                continue;

            const T4WaterTileDraw &tile = frame.waterTiles[record.waterTileIndex];
            const T4::MaterialPass *waterPass = tile.farLod ? world->waterFarPass : world->waterNearPass;
            const std::vector<PreviewWaterShaderArgument> &waterArguments = tile.farLod
                ? world->waterFarArguments : world->waterArguments;
            const T4::Material *waterStateMaterial = tile.farLod ? world->waterFarMaterial : world->waterMaterial;
            const uint32_t waterStateTechniqueIndex = tile.farLod
                ? world->waterFarTechniqueIndex : world->waterNearTechniqueIndex;
            if (!waterPass || waterArguments.empty() || !waterStateMaterial
                || (tile.farLod && (!s_waterFarVertexShader || !s_waterFarPixelShader
                    || !s_waterFarDeclaration)))
                continue;
            GfxCmdBufSourceState *codeSource = args->context.source;
            const float *eye = info->viewInfo->viewParms.origin;
            D3DXMATRIX tileWorld{}, viewMatrix{}, projectionMatrix{}, viewProjection{}, eyeTranslation{};
            D3DXMatrixIdentity(&tileWorld);
            tileWorld._41 = static_cast<float>(tile.tileX) * 400.0f - eye[0];
            tileWorld._42 = static_cast<float>(tile.tileY) * 400.0f - eye[1];
            tileWorld._43 = -eye[2];
            std::memcpy(&viewMatrix, info->viewInfo->viewParms.viewMatrix.m, sizeof(viewMatrix));
            std::memcpy(&projectionMatrix, info->viewInfo->viewParms.projectionMatrix.m, sizeof(projectionMatrix));
            D3DXMatrixMultiply(&viewProjection, &viewMatrix, &projectionMatrix);
            D3DXMatrixTranslation(&eyeTranslation, eye[0], eye[1], eye[2]);
            D3DXMatrixMultiply(&viewProjection, &eyeTranslation, &viewProjection);
            D3DXMATRIX transposedViewProjection{}, transposedTileWorld{};
            D3DXMatrixTranspose(&transposedViewProjection, &viewProjection);
            D3DXMatrixTranspose(&transposedTileWorld, &tileWorld);

            if (tile.farLod)
            {
                device->SetVertexDeclaration(s_waterFarDeclaration);
                device->SetStreamSource(0, s_waterSnapshotBuffers[1], 0, sizeof(T4WaterPackedVertex));
            }
            else
            {
                device->SetVertexDeclaration(s_waterNearDeclaration);
                device->SetStreamSource(0, s_waterSnapshotBuffers[0], 0, sizeof(T4WaterPackedVertex));
                device->SetStreamSource(1, s_waterSnapshotBuffers[1], 0, sizeof(T4WaterPackedVertex));
            }
            device->SetIndices(tile.farLod ? s_waterFarIndexBuffer : s_waterNearIndexBuffer);
            device->SetVertexShader(tile.farLod ? s_waterFarVertexShader : s_waterNearVertexShader);
            device->SetPixelShader(tile.farLod ? s_waterFarPixelShader : s_waterNearPixelShader);
            const dvar_s *waterScrollDvar = Dvar_FindVar("r_watersim_scroll");
            const float waterScroll[4] = { waterScrollDvar ? waterScrollDvar->current.vector[0] : 0.0f,
                waterScrollDvar ? waterScrollDvar->current.vector[1] : 0.0f, 0.0f, 0.0f };
            bool waterArgumentsReady = true;
            for (const PreviewWaterShaderArgument &argument : waterArguments)
            {
                if (argument.type == T4::MTL_ARG_LITERAL_PIXEL_CONST
                    || argument.type == T4::MTL_ARG_LITERAL_VERTEX_CONST
                    || argument.type == T4::MTL_ARG_MATERIAL_PIXEL_CONST
                    || argument.type == T4::MTL_ARG_MATERIAL_VERTEX_CONST)
                {
                    const bool vertex = argument.type == T4::MTL_ARG_LITERAL_VERTEX_CONST
                        || argument.type == T4::MTL_ARG_MATERIAL_VERTEX_CONST;
                    const HRESULT hr = vertex
                        ? device->SetVertexShaderConstantF(argument.dest, argument.literal, 1)
                        : device->SetPixelShaderConstantF(argument.dest, argument.literal, 1);
                    waterArgumentsReady &= SUCCEEDED(hr);
                }
                else if (argument.type == T4::MTL_ARG_CODE_VERTEX_CONST
                    || argument.type == T4::MTL_ARG_CODE_PIXEL_CONST)
                {
                    const bool vertex = argument.type == T4::MTL_ARG_CODE_VERTEX_CONST;
                    const bool waterParameter = argument.code == 0x3d
                        || argument.semantic.find("waterParm") != std::string::npos
                        || argument.semantic.find("waterSimulation") != std::string::npos;
                    const bool scrollParameter = argument.semantic.find("waterScroll") != std::string::npos;
                    const float *values = nullptr;
                    if (waterParameter)
                        values = s_waterSimulation.waterParameters;
                    else if (scrollParameter)
                        values = waterScroll;
                    else
                    {
                        const int sourceIndex = TranslateT4FloatZCodeConstant(argument.code,
                            vertex ? waterPass->vertexShader : nullptr, argument.dest);
                        if (sourceIndex >= 0 && sourceIndex < CONST_SRC_FIRST_CODE_MATRIX
                            && codeSource->constVersions[sourceIndex])
                            values = codeSource->input.consts[sourceIndex];
                        else if (sourceIndex >= CONST_SRC_FIRST_CODE_MATRIX
                            && sourceIndex < CONST_SRC_TOTAL_COUNT
                            && codeSource->matrixVersions[(sourceIndex - CONST_SRC_FIRST_CODE_MATRIX) >> 2])
                            values = reinterpret_cast<const float *>(R_GetCodeMatrix(codeSource,
                                static_cast<uint32_t>(sourceIndex), argument.firstRow));
                    }
                    if (!values || !argument.rowCount)
                    {
                        waterArgumentsReady = false;
                        continue;
                    }
                    const HRESULT hr = vertex
                        ? device->SetVertexShaderConstantF(argument.dest, values, argument.rowCount)
                        : device->SetPixelShaderConstantF(argument.dest, values, argument.rowCount);
                    waterArgumentsReady &= SUCCEEDED(hr);
                }
                else if (argument.type == T4::MTL_ARG_MATERIAL_PIXEL_SAMPLER)
                {
                    IDirect3DBaseTexture9 *texture = argument.textureIndex < world->textures.size()
                        ? world->textures[argument.textureIndex].gpuTexture : nullptr;
                    if (argument.dest >= 16 || !texture)
                    {
                        waterArgumentsReady = false;
                        continue;
                    }
                    device->SetTexture(argument.dest, texture);
                    SetTextureSampler(device, argument.samplerState,
                        world->textures[argument.textureIndex].mipCount, argument.dest);
                    const bool srgb = world->textures[argument.textureIndex].sourceImage
                        && world->textures[argument.textureIndex].sourceImage->semantic == T4::TS_COLOR_MAP;
                    device->SetSamplerState(argument.dest, D3DSAMP_SRGBTEXTURE, srgb ? TRUE : FALSE);
                }
                else if (argument.type == T4::MTL_ARG_CODE_PIXEL_SAMPLER)
                {
                    IDirect3DBaseTexture9 *texture = nullptr;
                    switch (argument.code)
                    {
                    case T4::TEXTURE_SRC_CODE_RAW_FLOATZ:
                        if (gfxRenderTargets[R_RENDERTARGET_FLOAT_Z].image)
                            texture = gfxRenderTargets[R_RENDERTARGET_FLOAT_Z].image->texture.basemap;
                        break;
                    case T4::TEXTURE_SRC_CODE_POST_EFFECT_0:
                        if (gfxRenderTargets[R_RENDERTARGET_POST_EFFECT_0].image)
                            texture = gfxRenderTargets[R_RENDERTARGET_POST_EFFECT_0].image->texture.basemap;
                        break;
                    case T4::TEXTURE_SRC_CODE_RESOLVED_POST_SUN:
                        if (gfxRenderTargets[R_RENDERTARGET_RESOLVED_POST_SUN].image)
                            texture = gfxRenderTargets[R_RENDERTARGET_RESOLVED_POST_SUN].image->texture.basemap;
                        break;
                    default:
                        break;
                    }
                    if (argument.dest >= 16 || !texture)
                    {
                        waterArgumentsReady = false;
                        continue;
                    }
                    device->SetTexture(argument.dest, texture);
                    device->SetSamplerState(argument.dest, D3DSAMP_MINFILTER,
                        argument.code == T4::TEXTURE_SRC_CODE_RAW_FLOATZ ? D3DTEXF_POINT : D3DTEXF_LINEAR);
                    device->SetSamplerState(argument.dest, D3DSAMP_MAGFILTER,
                        argument.code == T4::TEXTURE_SRC_CODE_RAW_FLOATZ ? D3DTEXF_POINT : D3DTEXF_LINEAR);
                    device->SetSamplerState(argument.dest, D3DSAMP_MIPFILTER, D3DTEXF_NONE);
                    device->SetSamplerState(argument.dest, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP);
                    device->SetSamplerState(argument.dest, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);
                    device->SetSamplerState(argument.dest, D3DSAMP_SRGBTEXTURE, FALSE);
                }
                else
                    waterArgumentsReady = false;
            }

            // The authored pass declares generic T4 view-projection and world
            // matrix code arguments at c0 and c4. Restore the per-tile pair
            // after binding those material arguments: every generated water
            // tile has its own eye-relative world transform, while the
            // pass's clip transform has the eye translation removed.
            device->SetVertexShaderConstantF(0, &transposedViewProjection._11, 4);
            device->SetVertexShaderConstantF(4, &transposedTileWorld._11, 4);
            if (!waterArgumentsReady)
            {
                static bool reportedWaterBindingFailure = false;
                if (!reportedWaterBindingFailure)
                {
                    Com_PrintWarning(CON_CHANNEL_GFX,
                        "T4 authored water draw skipped: one or more original shader arguments lack a provider binding.\n");
                    reportedWaterBindingFailure = true;
                }
                continue;
            }

            const GfxViewport &waterViewport = info->viewInfo->sceneViewport;
            const D3DVIEWPORT9 waterD3dViewport{ static_cast<DWORD>(waterViewport.x),
                static_cast<DWORD>(waterViewport.y), static_cast<DWORD>(waterViewport.width),
                static_cast<DWORD>(waterViewport.height), 0.015625f, 1.0f };
            device->SetViewport(&waterD3dViewport);
            device->SetRenderState(D3DRS_LIGHTING, FALSE);
            uint32_t waterStateBits0 = 0;
            uint32_t waterStateBits1 = 0;
            GetT4MaterialStateBits(waterStateMaterial, waterStateBits0, waterStateBits1,
                waterStateTechniqueIndex, false);
            ApplyPreviewMaterialState(device, waterStateBits0, waterStateBits1);
            device->SetRenderState(D3DRS_FOGENABLE, FALSE);
            const HRESULT waterHr = device->DrawIndexedPrimitive(D3DPT_TRIANGLELIST,
                tile.baseVertex, 0, static_cast<UINT>(T4WaterVerticesPerTile), 0,
                record.indexCount / 3);
            if (FAILED(waterHr))
            {
                s_stateBlock->Apply();
                Com_Error(ERR_DROP, "T4 authored water tile draw failed (0x%08x).\n", static_cast<unsigned>(waterHr));
            }
            if (profileDraw)
            {
                ++drawProfile.drawCalls;
                drawProfile.triangles += record.indexCount / 3;
            }
            static bool loggedWaterDraw = false;
            if (!loggedWaterDraw)
            {
                Com_Printf(CON_CHANNEL_GFX,
                    "T4 authored near/far water submitted from %zu ComWorld-seeded tiles; initial wave snapshots are equal.\n",
                    frame.waterTiles.size());
                loggedWaterDraw = true;
            }
            continue;
        }
        D3DMATRIX placement = identity;
        const bool sky = record.instanceIndex == UINT32_MAX - 1 || record.skyPortal;
        if (record.instanceIndex == UINT32_MAX - 1)
        {
            placement._11 = placement._22 = placement._33 = world->skyScale;
            placement._41 = info->viewInfo->viewParms.origin[0];
            placement._42 = info->viewInfo->viewParms.origin[1];
            placement._43 = info->viewInfo->viewParms.origin[2];
        }
        else if (record.instanceIndex != UINT32_MAX)
        {
            const PreviewStaticModelInstance *modelInstance = ProviderModelInstance(frame, record.instanceIndex);
            if (!modelInstance) continue;
            BuildStaticModelWorldMatrix(*modelInstance, placement);
        }
        device->SetTransform(D3DTS_WORLD, &placement);
        ApplyPreviewMaterialState(device, record.stateBits0, record.stateBits1, reverseCullFacesForNativeView);
        if (iw4CullMode == 2 && !sky) device->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
        if (sky)
        {
            // Draw at the far plane after opaque geometry, using the scene's
            // existing depth to keep the original sky behind world surfaces.
            D3DMATRIX skyProjection = projection;
            skyProjection._33 = 1.0f;
            skyProjection._43 = 0.0f;
            device->SetTransform(D3DTS_PROJECTION, &skyProjection);
            device->SetRenderState(D3DRS_ZENABLE, D3DZB_TRUE);
            device->SetRenderState(D3DRS_ZFUNC, D3DCMP_LESSEQUAL);
            device->SetRenderState(D3DRS_ZWRITEENABLE, FALSE);
        }
        else
            device->SetTransform(D3DTS_PROJECTION, &projection);
        IDirect3DTexture9 *texture = textures && record.textureIndex < world->textures.size()
            ? world->textures[record.textureIndex].gpuTexture : nullptr;
        IDirect3DTexture9 *lightmapPrimary = record.lightmapPrimaryTexture < world->textures.size()
            ? world->textures[record.lightmapPrimaryTexture].gpuTexture : nullptr;
        IDirect3DTexture9 *lightmapSecondary = record.lightmapSecondaryTexture < world->textures.size()
            ? world->textures[record.lightmapSecondaryTexture].gpuTexture : nullptr;
        const bool originalWorld = record.instanceIndex == UINT32_MAX && IsT4OriginalNormalDetail(record.lightingMode);
        const bool originalModel = !sky && record.instanceIndex != UINT32_MAX && record.originalMaterialIndex != UINT32_MAX;
        const bool refractive = record.lightingMode == T4BakedLightingMode::SceneRefractive;
        bool sceneReady = true;
        if (refractive)
        {
            sceneReady = R_HaveFloatZ() && s_t4FloatZFrame == data->frameCount
                && args->context.state->renderTargetId == R_RENDERTARGET_SCENE
                && gfxRenderTargets[R_RENDERTARGET_RESOLVED_POST_SUN].image;
            static uint32_t resolvedFrame = UINT32_MAX;
            if (sceneReady && resolvedFrame != data->frameCount)
            {
                R_Resolve(args->context, gfxRenderTargets[R_RENDERTARGET_RESOLVED_POST_SUN].image);
                resolvedFrame = data->frameCount;
            }
        }
        if ((lightingModeSelection == 1 || refractive) && textures && sceneReady && (originalWorld || originalModel)
            && drawOriginalNormalDetail(record, placement, first + n, index))
        {
            if (DB_IsT4CoopSession() && record.cameraRegion == T4::CAMERA_REGION_DECAL)
            {
                static std::unordered_set<unsigned> logged;
                if (logged.insert(record.originalMaterialIndex).second)
                    Com_Printf(CON_CHANNEL_GFX, "T4 co-op decal draw: original shader material %u, primary %s, secondary %s.\n",
                        record.originalMaterialIndex, lightmapPrimary ? "ready" : "missing", lightmapSecondary ? "ready" : "missing");
            }
            if (profileDraw)
            {
                ++drawProfile.drawCalls;
                drawProfile.triangles += record.indexCount / 3;
            }
            if (refractive)
            {
                static bool loggedRefraction = false;
                if (!loggedRefraction)
                {
                    Com_Printf(CON_CHANNEL_SYSTEM, "T4 scene-refraction shader drawn using original material constants, scene color and float depth (%u surfaces in this batch).\n", record.surfaceCount);
                    loggedRefraction = true;
                }
            }
            if (captureCoverage && !coverage.reported)
            {
                if (originalWorld) { ++coverage.worldOriginal; coverage.worldOriginalSurfaces += record.surfaceCount; }
                else { ++coverage.modelOriginal; coverage.originalPlacements.insert(record.instanceIndex); coverage.originalBatches.insert(record.firstIndex); }
            }
            if (originalWorld) ++originalNormalDetailCount; else {++originalModelCount;static bool loggedModelDraw=false;if(!loggedModelDraw){Com_Printf(CON_CHANNEL_SYSTEM,"T4 original static-model lighting drawn: placement %u, material %u.\n",record.instanceIndex,record.originalMaterialIndex);loggedModelDraw=true;}}
            device->SetVertexShader(nullptr);
            device->SetPixelShader(nullptr);
            device->SetFVF(T4_PREVIEW_FVF);
            device->SetStreamSource(0, s_vertexBuffer, 0, sizeof(PreviewVertex));
            // Both supported original world and rigid-model shaders compute
            // clip position through the camera-relative world matrix followed
            // by view-projection. Match that sequence for the coplanar shadow
            // receiver so its depth test does not depend on camera rounding.
            if (drawShadowReceiver(record, placement, originalWorld || originalModel))
            {
                if (profileDraw)
                {
                    ++drawProfile.drawCalls;
                    ++drawProfile.receiverDrawCalls;
                    drawProfile.triangles += record.indexCount / 3;
                }
                if (record.instanceIndex == UINT32_MAX) ++shadowWorldReceiverBatches;
                else ++shadowModelReceiverBatches;
                shadowReceiverTriangles += record.indexCount / 3;
            }
            device->SetVertexShader(nullptr);
            device->SetPixelShader(nullptr);
            device->SetFVF(T4_PREVIEW_FVF);
            device->SetStreamSource(0, s_vertexBuffer, 0, sizeof(PreviewVertex));
            continue;
        }
        if (DB_IsT4CoopSession() && record.cameraRegion == T4::CAMERA_REGION_DECAL)
        {
            static std::unordered_set<unsigned> logged;
            if (logged.insert(index).second)
                Com_PrintWarning(CON_CHANNEL_GFX, "T4 co-op decal draw: fallback record %u, mode %u, material %u.\n",
                    index, static_cast<unsigned>(record.lightingMode), record.originalMaterialIndex);
        }
        const bool bakedLighting = bakedLightingShaderAvailable && !sky && record.instanceIndex == UINT32_MAX
            && texture && lightmapSecondary && record.lightingMode != T4BakedLightingMode::None
            && !IsT4OriginalNormalDetail(record.lightingMode)
            && (world->isIw4 || !IsT4SunLighting(record.lightingMode) || (lightmapPrimary && world->hasSun));
        // The fixed-function compatibility pass consumes straight texture
        // color and alpha. Its blend/depth state must therefore come from the
        // original UNLIT technique rather than a lit pass that may output
        // premultiplied color (notably alpha-blended decals and glass).
        if (!sky && !bakedLighting)
            ApplyPreviewMaterialState(device, record.fallbackStateBits0, record.fallbackStateBits1,
                reverseCullFacesForNativeView);
        device->SetPixelShader(bakedLighting && !world->isIw4 ? s_t4BakedLightingShader : nullptr);
        device->SetVertexShader(bakedLighting && !world->isIw4 ? s_t4BakedLightingVertexShader : nullptr);
        if (world->isIw4 && !bakedLighting) device->SetFVF(T4_PREVIEW_FVF);
        if (bakedLighting)
        {
            D3DXMATRIX worldViewProjection;
            D3DXMatrixMultiply(&worldViewProjection, reinterpret_cast<const D3DXMATRIX *>(&view),
                reinterpret_cast<const D3DXMATRIX *>(&projection));
            device->SetVertexShaderConstantF(0, &worldViewProjection._11, 4);
        }
        const bool modulateVertexLighting = texture && record.usesVertexLighting;
        // IW4 world layers use interpolated vertex alpha to blend terrain
        // surfaces over the base. Their diffuse textures can be opaque.
        // Keep RGB sampling unchanged while applying that weight to alpha.
        const uint32_t blendState = record.fallbackStateBits0;
        const bool vertexLayerAlpha = world->isIw4 && !sky && !bakedLighting && texture
            && record.instanceIndex == UINT32_MAX
            && (blendState & T4::GFXS0_BLENDOP_RGB_MASK) != 0
            && PreviewDecodeBlendFactor((blendState & T4::GFXS0_SRCBLEND_RGB_MASK)
                >> T4::GFXS0_SRCBLEND_RGB_SHIFT) == D3DBLEND_SRCALPHA
            && PreviewDecodeBlendFactor((blendState & T4::GFXS0_DSTBLEND_RGB_MASK)
                >> T4::GFXS0_DSTBLEND_RGB_SHIFT) == D3DBLEND_INVSRCALPHA;
        device->SetRenderState(D3DRS_COLORVERTEX,
            bakedLighting || !texture || modulateVertexLighting || vertexLayerAlpha ? TRUE : FALSE);
        device->SetTextureStageState(0, D3DTSS_COLOROP, modulateVertexLighting ? D3DTOP_MODULATE2X : D3DTOP_SELECTARG1);
        device->SetTextureStageState(0, D3DTSS_COLORARG1, texture ? D3DTA_TEXTURE : D3DTA_DIFFUSE);
        if (modulateVertexLighting) device->SetTextureStageState(0, D3DTSS_COLORARG2, D3DTA_DIFFUSE);
        device->SetTextureStageState(0, D3DTSS_ALPHAARG1, texture ? D3DTA_TEXTURE : D3DTA_DIFFUSE);
        device->SetTextureStageState(0, D3DTSS_ALPHAOP, vertexLayerAlpha ? D3DTOP_MODULATE : D3DTOP_SELECTARG1);
        if (vertexLayerAlpha) device->SetTextureStageState(0, D3DTSS_ALPHAARG2, D3DTA_DIFFUSE);
        device->SetTexture(0, texture);
        if (texture) SetTextureSampler(device, record.samplerState, world->textures[record.textureIndex].mipCount);
        device->SetTexture(1, nullptr);
        device->SetTextureStageState(1, D3DTSS_COLOROP, D3DTOP_DISABLE);
        if (world->isIw4 && bakedLighting)
        {
            BindIw4BakedLighting(device, *world, record.stateBits0, record.iw4PrimaryLightIndex,
                record.iw4WorldMaterialIndex, record.reflectionTexture, info->viewInfo->viewParms.origin,
                lightmapPrimary, lightmapSecondary);
            if (lightmapPrimary) ++bakedSunRecordCount;
            else ++bakedLitRecordCount;
        }
        else if (bakedLighting)
        {
            device->SetTexture(2, IsT4SunLighting(record.lightingMode) ? lightmapPrimary : nullptr);
            device->SetTexture(3, lightmapSecondary);
            for (DWORD sampler = 2; sampler <= 3; ++sampler)
            {
                device->SetSamplerState(sampler, D3DSAMP_MINFILTER, D3DTEXF_LINEAR);
                device->SetSamplerState(sampler, D3DSAMP_MAGFILTER, D3DTEXF_LINEAR);
                device->SetSamplerState(sampler, D3DSAMP_MIPFILTER, D3DTEXF_NONE);
                device->SetSamplerState(sampler, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP);
                device->SetSamplerState(sampler, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);
            }
            const float lightingMode[4] = {
                IsT4SunLighting(record.lightingMode) ? 1.0f : 0.0f, 0.0f, 0.0f, 0.0f
            };
            device->SetPixelShaderConstantF(2, lightingMode, 1);
            shadowReceiverPixelConstants.Invalidate(2);
            if (IsT4SunLighting(record.lightingMode))
                ++bakedSunRecordCount;
            else
                ++bakedLitRecordCount;
        }
        else
        {
            device->SetTexture(2, nullptr);
            device->SetTexture(3, nullptr);
            if (world->isIw4)
            {
                device->SetSamplerState(0, D3DSAMP_SRGBTEXTURE, FALSE);
                device->SetRenderState(D3DRS_SRGBWRITEENABLE, FALSE);
            }
        }
        // Textured model fallback surfaces normally use D3D9 fixed-function
        // transforms. Its raster depth can differ from the programmable
        // receiver even for mathematically equivalent matrices. Draw both
        // passes with the same vertex shader and constants so that the
        // receiver tests against the depth produced by its own geometry.
        const bool sharedModelReceiverVertex = !sky && !bakedLighting && texture
            && record.instanceIndex != UINT32_MAX && record.sunLit
            && info->viewInfo->dynamicShadowType == SHADOW_MAP
            && Dvar_GetInt("t4preview_modelshadowreceivers") != 0
            && record.lightingMode != T4BakedLightingMode::SceneRefractive
            && IsT4OpaqueDepthWritingState(record.fallbackStateBits0, record.fallbackStateBits1)
            && gfxRenderTargets[R_RENDERTARGET_SHADOWMAP_SUN].image
            && EnsureT4ShadowReceiverShaders(device);
        if (sharedModelReceiverVertex)
        {
            D3DXMATRIX worldView{}, cameraWvp{};
            D3DXMatrixMultiply(&worldView, reinterpret_cast<const D3DXMATRIX *>(&placement),
                reinterpret_cast<const D3DXMATRIX *>(&view));
            D3DXMatrixMultiply(&cameraWvp, &worldView, reinterpret_cast<const D3DXMATRIX *>(&projection));
            device->SetVertexShader(s_t4ShadowReceiverVertexShader);
            device->SetVertexShaderConstantF(0, &cameraWvp._11, 4);
        }
        // IW4 sky portals carry a directional cubemap. Convert camera-space
        // position back to a world ray without translating the camera.
        auto *skyCube = record.textureIndex < world->textures.size()
            ? world->textures[record.textureIndex].gpuCube : nullptr;
        if (skyCube && DB_IsIW4WorldSession())
        {
            D3DXMATRIX rotation;
            D3DXMatrixTranspose(&rotation, reinterpret_cast<const D3DXMATRIX *>(&view));
            rotation._14 = rotation._24 = rotation._34 = 0;
            device->SetTexture(0, skyCube);
            device->SetTransform(D3DTS_TEXTURE0, &rotation);
            device->SetTextureStageState(0, D3DTSS_TEXCOORDINDEX, D3DTSS_TCI_CAMERASPACEPOSITION);
            device->SetTextureStageState(0, D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_COUNT3);
            device->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
            device->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
        }
        const HRESULT hr = device->DrawIndexedPrimitive(D3DPT_TRIANGLELIST, 0, 0,
            static_cast<UINT>(world->vertices.size()), record.firstIndex, record.indexCount / 3);
        if (skyCube && DB_IsIW4WorldSession())
        {
            device->SetTextureStageState(0, D3DTSS_TEXCOORDINDEX, 0);
            device->SetTextureStageState(0, D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_DISABLE);
        }
        traceT4WorldDraw(record, first + n, index, hr, "color");
        if (FAILED(hr))
        {
            s_stateBlock->Apply();
            Com_Error(ERR_DROP, "T4 provider surface draw failed (0x%08x).\n", static_cast<unsigned>(hr));
        }
        if (profileDraw)
        {
            ++drawProfile.drawCalls;
            drawProfile.triangles += record.indexCount / 3;
        }
        if (drawShadowReceiver(record, placement, false))
        {
            if (profileDraw)
            {
                ++drawProfile.drawCalls;
                ++drawProfile.receiverDrawCalls;
                drawProfile.triangles += record.indexCount / 3;
            }
            if (record.instanceIndex == UINT32_MAX) ++shadowWorldReceiverBatches;
            else ++shadowModelReceiverBatches;
            shadowReceiverTriangles += record.indexCount / 3;
        }
        if (captureCoverage && !coverage.reported && !sky)
        {
            if (record.instanceIndex == UINT32_MAX) { ++coverage.worldFallback; coverage.worldFallbackSurfaces += record.surfaceCount; }
            else { ++coverage.modelFallback; coverage.fallbackPlacements.insert(record.instanceIndex); coverage.fallbackBatches.insert(record.firstIndex); }
        }
    }
    R_T4Scene_EndGpuQuery(gpuQuerySlot);
    const HRESULT restored = s_stateBlock->Apply();
    if (FAILED(restored))
        Com_Error(ERR_DROP, "T4 provider D3D state restore failed (0x%08x).\n", static_cast<unsigned>(restored));
    static bool loggedBakedLighting = false;
    if (world->isIw4 && !world->reportedIw4Lighting && (bakedLitRecordCount || bakedSunRecordCount))
    {
        Com_Printf(CON_CHANNEL_GFX, "IW4 baked lighting drawn: %u ambient and %u directional batches in the native color pass.\n",
            bakedLitRecordCount, bakedSunRecordCount);
        world->reportedIw4Lighting = true;
    }
    if (!world->isIw4 && !loggedBakedLighting && bakedLightingShaderAvailable)
    {
        Com_Printf(CON_CHANNEL_GFX, "T4 native baked lighting: %u plain LIT, %u plain LIT_SUN, %u original world records, %u original model records.\n",
            bakedLitRecordCount, bakedSunRecordCount, originalNormalDetailCount, originalModelCount);
        loggedBakedLighting = true;
    }
    static bool loggedShadowReceivers = false;
    if (!loggedShadowReceivers && info->viewInfo->dynamicShadowType == SHADOW_MAP)
    {
        Com_Printf(CON_CHANNEL_SYSTEM,
            "T4 sun-shadow receivers submitted: %u world batches, %u static-model batches, %llu triangles; original LIT_SUN techniques, %s shadow-map target.\n",
            shadowWorldReceiverBatches, shadowModelReceiverBatches,
            static_cast<unsigned long long>(shadowReceiverTriangles),
            gfxMetrics.hasHardwareShadowmap ? "sampleable depth" : "R32F color-depth");
        loggedShadowReceivers = true;
    }
    if (profileDraw)
    {
        drawProfile.cpuMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - drawStart).count();
        drawProfile.shadowReceiverDrawCallMs = shadowReceiverPixelConstants.drawCallMs;
        drawProfile.receiverPixelConstantSets = shadowReceiverPixelConstants.sets;
        drawProfile.receiverPixelConstantSkips = shadowReceiverPixelConstants.skips;
        R_T4Scene_RecordDrawTime(info->baseTechType, drawProfile);
    }
    return count;
}

void R_T4Scene_DrawSunShadowCasters(const GfxViewInfo *viewInfo, const GfxSunShadowPartition *partition)
{
    if (!viewInfo || !partition || (!DB_IsT4WorldSession() && !DB_IsIW4WorldSession())) return;
    const auto *data = static_cast<const GfxBackEndData *>(viewInfo->input.data);
    const int slot = R_T4Scene_FrameIndex(data);
    if (slot < 0 || !R_T4Scene_HasSubmitted(data)) return;
    ProviderFrame &frame = s_providerFrames[slot];
    const std::shared_ptr<PreviewWorld> &world = frame.world;
    IDirect3DDevice9 *device = dx.device;
    if (!world || !device || dx.deviceLost) return;
    const bool profileShadow = Dvar_GetInt("t4preview_performancediagnostics") != 0;
    const auto shadowStart = profileShadow ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};

    if (s_uploadedWorld != world || s_uploadedDevice != device)
    {
        ReleasePreviewTextures(s_uploadedWorld.get());
        ReleasePreviewBuffers();
        s_uploadedWorld = world;
        s_uploadedDevice = device;
        s_failedUploadWorld = nullptr;
        if (!UploadPreviewBuffers(world))
        {
            s_failedUploadWorld = world.get();
            Com_PrintWarning(CON_CHANNEL_GFX, "T4 shadow pass skipped: original provider geometry upload failed.\n");
            return;
        }
    }
    if (s_failedUploadWorld == world.get() || !s_vertexBuffer || !s_indexBuffer) return;
    UploadPreviewTextures(*world);

    if (s_stateBlockDevice != device)
    {
        if (s_stateBlock) s_stateBlock->Release();
        s_stateBlock = nullptr;
        const HRESULT createHr = device->CreateStateBlock(D3DSBT_ALL, &s_stateBlock);
        if (FAILED(createHr) || !s_stateBlock)
        {
            s_stateBlock = nullptr;
            s_stateBlockDevice = nullptr;
            Com_PrintWarning(CON_CHANNEL_GFX, "T4 shadow pass skipped: D3D9 state block failed (0x%08x).\n",
                static_cast<unsigned>(createHr));
            return;
        }
        s_stateBlockDevice = device;
    }
    const HRESULT captureHr = s_stateBlock->Capture();
    if (FAILED(captureHr))
    {
        Com_PrintWarning(CON_CHANNEL_GFX, "T4 shadow pass skipped: D3D9 state capture failed (0x%08x).\n",
            static_cast<unsigned>(captureHr));
        return;
    }

    const GfxViewParms &shadowView = partition->shadowViewParms;
    D3DXMATRIX view{}, projection{}, identity{};
    std::memcpy(&view, shadowView.viewMatrix.m, sizeof(view));
    std::memcpy(&projection, shadowView.projectionMatrix.m, sizeof(projection));
    // D3DXMATRIX's default constructor leaves every element uninitialized.
    // World BSP vertices are already in world space, so initialize all 16
    // elements before submitting them to the fixed-function shadow pass.
    D3DXMatrixIdentity(&identity);
    device->SetTransform(D3DTS_VIEW, &view);
    device->SetTransform(D3DTS_PROJECTION, &projection);
    device->SetVertexShader(nullptr);
    device->SetPixelShader(nullptr);
    device->SetFVF(T4_PREVIEW_FVF);
    device->SetStreamSource(0, s_vertexBuffer, 0, sizeof(PreviewVertex));
    device->SetIndices(s_indexBuffer);
    device->SetRenderState(D3DRS_LIGHTING, FALSE);
    device->SetRenderState(D3DRS_ZENABLE, D3DZB_TRUE);
    device->SetRenderState(D3DRS_ZWRITEENABLE, TRUE);
    device->SetRenderState(D3DRS_ZFUNC, D3DCMP_LESSEQUAL);
    device->SetRenderState(D3DRS_COLORWRITEENABLE, gfxMetrics.hasHardwareShadowmap ? 0 : 0x0F);
    device->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE);
    device->SetRenderState(D3DRS_SEPARATEALPHABLENDENABLE, FALSE);
    device->SetRenderState(D3DRS_FOGENABLE, FALSE);
    device->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
    device->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
    device->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
    device->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_TEXTURE);
    device->SetTextureStageState(1, D3DTSS_COLOROP, D3DTOP_DISABLE);
    device->SetTextureStageState(2, D3DTSS_COLOROP, D3DTOP_DISABLE);
    device->SetTextureStageState(3, D3DTSS_COLOROP, D3DTOP_DISABLE);

    const bool shadowMapDiagnostics = Dvar_GetInt("t4preview_shadowmapdiagnostics") != 0;
    const int shadowDataSurfaceIndex = shadowMapDiagnostics ? Dvar_GetInt("t4preview_shadowdataindex") : -1;
    const PreviewSurface *diagnosticTargetSurface = nullptr;
    if (shadowDataSurfaceIndex >= 0)
    {
        const uint32_t targetIndex = static_cast<uint32_t>(shadowDataSurfaceIndex);
        const auto target = std::find_if(world->surfaces.begin(), world->surfaces.end(),
            [targetIndex](const PreviewSurface &surface) { return surface.sourceSurfaceIndex == targetIndex; });
        if (target != world->surfaces.end()) diagnosticTargetSurface = &*target;
    }
    bool diagnosticTargetBatchFound = false;
    bool diagnosticTargetBatchEligible = false;
    bool diagnosticTargetBatchSubmitted = false;
    DWORD diagnosticTargetZWrite = 0;
    uint32_t worldDrawCalls = 0, modelDrawCalls = 0, modelInstances = 0;
    uint64_t worldTriangles = 0, modelTriangles = 0;
    const unsigned gpuTag = partition->partitionIndex == 1 ? T4_GPU_PROFILE_SHADOW1 : T4_GPU_PROFILE_SHADOW0;
    const int gpuQuerySlot = profileShadow && partition->partitionIndex < 2
        ? R_T4Scene_BeginGpuQuery(device, gpuTag, data->frameCount) : -1;
    auto setShadowCasterBias = [&](uint32_t stateBits1)
    {
        const uint32_t offset = stateBits1 & 0x30u;
        float materialBias = 0.0f;
        float materialScale = 0.0f;
        if (offset == 0x30u)
        {
            materialBias = sm_polygonOffsetBias->current.value * (1.0f / 65536.0f);
            materialScale = sm_polygonOffsetScale->current.value;
        }
        else if (offset != 0)
        {
            const float factor = static_cast<float>(offset >> 4);
            materialBias = factor * r_polygonOffsetBias->current.value * (1.0f / 65536.0f);
            materialScale = factor * r_polygonOffsetScale->current.value;
        }

        const float projectionDepthScale = projection._33;
        float shadowPassBias;
        float shadowPassScale;
        if (r_rendererInUse->current.integer || gfxMetrics.shadowmapBuildTechType != TECHNIQUE_BUILD_SHADOWMAP_COLOR)
        {
            shadowPassBias = sm_polygonOffsetBias->current.value * 0.25f * projectionDepthScale;
            shadowPassScale = sm_polygonOffsetScale->current.value;
        }
        else
        {
            shadowPassBias = sm_polygonOffsetBias->current.value * 4.0f * projectionDepthScale;
            shadowPassScale = 0.0f;
        }
        // The native build-shadow technique applies this pass offset in its
        // shader. The T4 fixed-function caster adds the same pass term to the
        // material's D3D polygon offset; account for the legacy no-slope-scale
        // branch, where R_HW_SetPolygonOffset doubles the depth bias.
        const float combinedBias = materialBias + (gfxMetrics.slopeScaleDepthBias
            ? shadowPassBias : shadowPassBias * 0.5f);
        R_HW_SetPolygonOffset(device, materialScale + shadowPassScale, combinedBias);
    };
    auto setMaterialState = [&](uint32_t stateBits0, uint32_t stateBits1, uint32_t textureIndex, uint8_t samplerState)
    {
        if (((stateBits0 & T4::GFXS0_BLENDOP_RGB_MASK) >> T4::GFXS0_BLENDOP_RGB_SHIFT) != T4::GFXS_BLENDOP_DISABLED)
            return false; // Blended glass, water, and FX are not opaque sun casters.
        const uint32_t alphaTestMode = stateBits0 & T4::GFXS0_ATEST_MASK;
        const bool alphaTest = (stateBits0 & T4::GFXS0_ATEST_DISABLE) == 0 && alphaTestMode != 0;
        IDirect3DTexture9 *texture = textureIndex < world->textures.size()
            ? world->textures[textureIndex].gpuTexture : nullptr;
        if (alphaTest && !texture) return false;
        ApplyPreviewMaterialState(device, stateBits0, stateBits1);
        device->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE);
        device->SetRenderState(D3DRS_SEPARATEALPHABLENDENABLE, FALSE);
        device->SetRenderState(D3DRS_CULLMODE, PreviewDecodeCullMode(stateBits0));
        device->SetRenderState(D3DRS_COLORVERTEX, FALSE);
        device->SetTexture(0, alphaTest ? texture : nullptr);
        // Each caster batch must select its own alpha input. Opaque batches
        // use diffuse alpha; a later cutout batch must switch back to the
        // material texture before its alpha test runs.
        device->SetTextureStageState(0, D3DTSS_ALPHAARG1, alphaTest ? D3DTA_TEXTURE : D3DTA_DIFFUSE);
        if (alphaTest)
            SetTextureSampler(device, samplerState, world->textures[textureIndex].mipCount);
        setShadowCasterBias(stateBits1);
        return true;
    };
    auto drawBatch = [&](uint32_t firstIndex, uint32_t indexCount, uint32_t stateBits0,
        uint32_t stateBits1, uint32_t textureIndex, uint8_t samplerState, const D3DXMATRIX &placement)
    {
        if (!indexCount || !setMaterialState(stateBits0, stateBits1, textureIndex, samplerState)) return false;
        device->SetTransform(D3DTS_WORLD, &placement);
        const HRESULT hr = device->DrawIndexedPrimitive(D3DPT_TRIANGLELIST, 0, 0,
            static_cast<UINT>(world->vertices.size()), firstIndex, indexCount / 3);
        if (FAILED(hr))
        {
            Com_PrintWarning(CON_CHANNEL_GFX, "T4 shadow caster draw failed (0x%08x).\n", static_cast<unsigned>(hr));
            return false;
        }
        return true;
    };

    for (const PreviewBatch &batch : world->batches)
    {
        const bool containsDiagnosticTarget = diagnosticTargetSurface
            && diagnosticTargetSurface->firstIndex >= batch.firstIndex
            && diagnosticTargetSurface->firstIndex + diagnosticTargetSurface->indexCount <= batch.firstIndex + batch.indexCount;
        if (containsDiagnosticTarget)
        {
            diagnosticTargetBatchFound = true;
            diagnosticTargetBatchEligible = batch.castsSunShadow && batch.hasShadowBuildTechnique;
        }
        if (!batch.castsSunShadow || !batch.hasShadowBuildTechnique) continue;
        const bool drawSucceeded = drawBatch(batch.firstIndex, batch.indexCount, batch.shadowStateBits0, batch.shadowStateBits1,
            batch.textureIndex, batch.samplerState, identity);
        if (containsDiagnosticTarget)
        {
            diagnosticTargetBatchSubmitted = drawSucceeded;
            device->GetRenderState(D3DRS_ZWRITEENABLE, &diagnosticTargetZWrite);
        }
        if (drawSucceeded)
        {
            ++worldDrawCalls;
            worldTriangles += batch.indexCount / 3;
        }
    }

    static bool loggedShadowTargetCascade[4] = {};
    if (shadowMapDiagnostics && shadowDataSurfaceIndex >= 0 && partition->partitionIndex < 4
        && !loggedShadowTargetCascade[partition->partitionIndex])
    {
        bool targetBoundsIntersect = false;
        const T4OatGfxWorldView *sourceView = DB_T4OatGetWorldView();
        if (sourceView && static_cast<uint32_t>(shadowDataSurfaceIndex) < sourceView->surfaceCount)
        {
            const T4::GfxSurface &sourceSurface = sourceView->surfaces[shadowDataSurfaceIndex];
            D3DXMATRIX viewProjection{};
            D3DXMatrixMultiply(&viewProjection, &view, &projection);
            bool outside[6] = { true, true, true, true, true, true };
            bool finiteCorner = false;
            for (unsigned corner = 0; corner < 8; ++corner)
            {
                const D3DXVECTOR3 position(corner & 1 ? sourceSurface.bounds[1][0] : sourceSurface.bounds[0][0],
                    corner & 2 ? sourceSurface.bounds[1][1] : sourceSurface.bounds[0][1],
                    corner & 4 ? sourceSurface.bounds[1][2] : sourceSurface.bounds[0][2]);
                D3DXVECTOR4 clip{};
                D3DXVec3Transform(&clip, &position, &viewProjection);
                if (!std::isfinite(clip.x) || !std::isfinite(clip.y) || !std::isfinite(clip.z) || !std::isfinite(clip.w))
                    continue;
                finiteCorner = true;
                outside[0] &= clip.x < -clip.w; outside[1] &= clip.x > clip.w;
                outside[2] &= clip.y < -clip.w; outside[3] &= clip.y > clip.w;
                outside[4] &= clip.z < 0.0f;   outside[5] &= clip.z > clip.w;
            }
            targetBoundsIntersect = finiteCorner
                && !outside[0] && !outside[1] && !outside[2] && !outside[3] && !outside[4] && !outside[5];
        }
        Com_Printf(CON_CHANNEL_SYSTEM,
            "T4 shadow-map target cascade %u: surface %d, batch %s, eligible %u, DrawIndexedPrimitive succeeded %u, depth write state %u, bounds intersect cascade %u.\n",
            partition->partitionIndex, shadowDataSurfaceIndex, diagnosticTargetBatchFound ? "found" : "not found",
            diagnosticTargetBatchEligible ? 1u : 0u, diagnosticTargetBatchSubmitted ? 1u : 0u,
            diagnosticTargetZWrite ? 1u : 0u, targetBoundsIntersect ? 1u : 0u);
        loggedShadowTargetCascade[partition->partitionIndex] = true;
    }

    D3DXMATRIX worldViewProjection{};
    D3DXMatrixMultiply(&worldViewProjection, &view, &projection);
    auto boundsVisible = [](const D3DXMATRIX &objectToClip, const float mins[3], const float maxs[3])
    {
        // The maximum signed distance of an AABB from a clip plane comes from
        // its support corner. This is equivalent to transforming all eight
        // corners, while avoiding repeated matrix-vector transforms.
        const float planes[6][4] = {
            { objectToClip._11 + objectToClip._14, objectToClip._21 + objectToClip._24,
                objectToClip._31 + objectToClip._34, objectToClip._41 + objectToClip._44 },
            { objectToClip._14 - objectToClip._11, objectToClip._24 - objectToClip._21,
                objectToClip._34 - objectToClip._31, objectToClip._44 - objectToClip._41 },
            { objectToClip._12 + objectToClip._14, objectToClip._22 + objectToClip._24,
                objectToClip._32 + objectToClip._34, objectToClip._42 + objectToClip._44 },
            { objectToClip._14 - objectToClip._12, objectToClip._24 - objectToClip._22,
                objectToClip._34 - objectToClip._32, objectToClip._44 - objectToClip._42 },
            { objectToClip._13, objectToClip._23, objectToClip._33, objectToClip._43 },
            { objectToClip._14 - objectToClip._13, objectToClip._24 - objectToClip._23,
                objectToClip._34 - objectToClip._33, objectToClip._44 - objectToClip._43 },
        };
        for (const auto &plane : planes)
        {
            if (!std::isfinite(plane[0]) || !std::isfinite(plane[1])
                || !std::isfinite(plane[2]) || !std::isfinite(plane[3]))
                return true;
            const float x = plane[0] >= 0.0f ? maxs[0] : mins[0];
            const float y = plane[1] >= 0.0f ? maxs[1] : mins[1];
            const float z = plane[2] >= 0.0f ? maxs[2] : mins[2];
            const float maximumDistance = plane[0] * x + plane[1] * y + plane[2] * z + plane[3];
            if (std::isfinite(maximumDistance) && maximumDistance < 0.0f)
                return false;
        }
        return true;
    };
    auto boundsVisibleForModel = [&](const PreviewStaticModelInstance &instance, const PreviewStaticModel &model)
    {
        D3DXMATRIX placement{}, modelToClip{};
        BuildStaticModelWorldMatrix(instance, placement);
        D3DXMatrixMultiply(&modelToClip, &placement, &worldViewProjection);
        if (boundsVisible(modelToClip, model.mins, model.maxs))
            return true;
        // Preserve the original placement-bounds check as a second
        // conservative test at cascade edges.
        return boundsVisible(worldViewProjection, instance.mins, instance.maxs);
    };
    auto drawModels = [&](const std::vector<PreviewStaticModelInstance> &instances)
    {
        for (const PreviewStaticModelInstance &instance : instances)
        {
            // Dynamic-only entries in the static-model table describe model
            // assets, not placed casters. Their live placements are submitted
            // separately through frame.dynamicInstances.
            if (instance.dynamicOnly) continue;
            if (!instance.castsSunShadow) continue;
            if (instance.modelIndex >= world->staticModels.size()) continue;
            const PreviewStaticModel &model = world->staticModels[instance.modelIndex];
            if (!boundsVisibleForModel(instance, model)) continue;
            float delta[3];
            for (int axis = 0; axis < 3; ++axis) delta[axis] = instance.origin[axis] - viewInfo->viewParms.origin[axis];
            const float distance = std::sqrt(Dot(delta, delta)) / std::max(std::fabs(instance.scale), 0.0001f);
            uint8_t lod = 0xFF;
            for (uint8_t n = 0; n < model.lodCount; ++n)
                if ((!std::isfinite(model.lodDistance[n]) || model.lodDistance[n] == 0.0f || model.lodDistance[n] > distance)
                    && std::any_of(model.batches.begin(), model.batches.end(), [n](const PreviewModelBatch &b) { return b.lod == n; }))
                { lod = n; break; }
            if (lod == 0xFF) continue;
            D3DXMATRIX placement{};
            BuildStaticModelWorldMatrix(instance, placement);
            bool drewInstance = false;
            for (const PreviewModelBatch &batch : model.batches)
            {
                if (batch.lod != lod || !batch.castsSunShadow || !batch.hasShadowBuildTechnique) continue;
                if (drawBatch(batch.firstIndex, batch.indexCount, batch.shadowStateBits0, batch.shadowStateBits1,
                    batch.textureIndex, batch.samplerState, placement))
                {
                    ++modelDrawCalls;
                    modelTriangles += batch.indexCount / 3;
                    drewInstance = true;
                }
            }
            modelInstances += drewInstance;
        }
    };
    if (Dvar_GetInt("t4preview_models"))
    {
        drawModels(world->staticModelInstances);
        drawModels(world->mapDynamicModels);
        drawModels(frame.dynamicInstances);
    }

    R_T4Scene_EndGpuQuery(gpuQuerySlot);
    const HRESULT restored = s_stateBlock->Apply();
    if (FAILED(restored))
        Com_Error(ERR_DROP, "T4 shadow-pass D3D9 state restore failed (0x%08x).\n", static_cast<unsigned>(restored));
    static bool loggedCasterCoverage = false;
    if (!loggedCasterCoverage)
    {
        Com_Printf(CON_CHANNEL_SYSTEM,
            "T4 sun-shadow casters submitted: cascade %u, %u world material batches/%llu triangles, %u model placements/%u batches/%llu triangles.\n",
            partition->partitionIndex, worldDrawCalls, static_cast<unsigned long long>(worldTriangles),
            modelInstances, modelDrawCalls, static_cast<unsigned long long>(modelTriangles));
        loggedCasterCoverage = true;
    }
    if (profileShadow)
        R_T4Scene_RecordShadowTime(partition->partitionIndex,
            std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - shadowStart).count(),
            worldDrawCalls, modelDrawCalls);
}

static void R_T4Preview_DrawInternal(bool drawIntoActiveScene, bool preserveSceneDepth, const GfxViewInfo *viewInfo)
{
    const bool t4WorldSession = DB_IsT4WorldSession();
    if (!drawIntoActiveScene && t4WorldSession)
    {
        static bool loggedStandaloneSuppression = false;
        if (!loggedStandaloneSuppression)
        {
            Com_Printf(CON_CHANNEL_GFX,
                "T4 standalone preview suppressed during gameplay; the active T4 scene owns the presented world.\n");
            loggedStandaloneSuppression = true;
        }
        return;
    }

    if (drawIntoActiveScene && t4WorldSession)
    {
        const GfxBackEndData *drawData = viewInfo
            ? static_cast<const GfxBackEndData *>(viewInfo->input.data)
            : backEndData;
        if (drawData && R_T4Scene_HasSubmitted(drawData))
        {
            static bool loggedNativeSuppression = false;
            if (!loggedNativeSuppression)
            {
                Com_Printf(CON_CHANNEL_GFX,
                    "T4 game-scene preview fallback suppressed; the native T4 provider already submitted this frame.\n");
                loggedNativeSuppression = true;
            }
            return;
        }
    }

    if (!dx.device || dx.inScene != drawIntoActiveScene
        || dx.targetWindowIndex < 0 || dx.targetWindowIndex >= dx.windowCount)
        return;

    std::shared_ptr<PreviewWorld> world;
    bool playerCameraValid = false;
    float playerCameraOrigin[3]{};
    float playerCameraAxis[3][3]{};
    float playerCameraTanHalfFovY = 0.0f;
    {
        std::lock_guard<std::mutex> lock(s_payloadMutex);
        world = s_pendingWorld;
        playerCameraValid = s_playerCameraValid;
        if (playerCameraValid)
        {
            std::memcpy(playerCameraOrigin, s_playerCameraOrigin, sizeof(playerCameraOrigin));
            std::memcpy(playerCameraAxis, s_playerCameraAxis, sizeof(playerCameraAxis));
            playerCameraTanHalfFovY = s_playerCameraTanHalfFovY;
        }
    }
    if (!world)
        return;


    if (world != s_uploadedWorld || s_uploadedDevice != dx.device)
    {
        ReleasePreviewTextures(s_uploadedWorld.get());
        ReleasePreviewBuffers();
        s_uploadedWorld = world;
        s_uploadedDevice = dx.device;
        s_failedUploadWorld = nullptr;
        s_drawLogged = false;
        s_lastLoggedTextureMode = -1;
        s_successfulDrawCount = 0;
        s_progressLogStarted = false;
        if (!UploadPreviewBuffers(world))
        {
            s_failedUploadWorld = world.get();
            Com_PrintError(CON_CHANNEL_ERROR, "T4 preview: D3D9 vertex/index buffer upload failed.\n");
            return;
        }
        Com_Printf(
            CON_CHANNEL_SYSTEM,
            "T4 preview GPU upload: %zu vertices, %zu material-batched indices, %zu surfaces, two managed D3D9 geometry buffers.\n",
            world->vertices.size(), world->indices.size(), world->surfaces.size());
    }
    if (s_failedUploadWorld == world.get() || !s_vertexBuffer || !s_indexBuffer)
        return;

    IDirect3DDevice9 *device = dx.device;
    if (dx.deviceLost)
    {
        if (s_stateBlock)
        {
            s_stateBlock->Release();
            s_stateBlock = nullptr;
            s_stateBlockDevice = nullptr;
        }
        return;
    }
    if (s_stateBlockDevice != device)
    {
        if (s_stateBlock)
            s_stateBlock->Release();
        s_stateBlock = nullptr;
        s_stateBlockDevice = nullptr;
        HRESULT createHr = device->CreateStateBlock(D3DSBT_ALL, &s_stateBlock);
        if (FAILED(createHr) || !s_stateBlock)
        {
            s_stateBlock = nullptr;
            Com_PrintError(CON_CHANNEL_GFX, "T4 preview: D3D9 state-block initialization failed (0x%08x).\n",
                static_cast<unsigned>(createHr));
            return;
        }
        s_stateBlockDevice = device;
    }
    HRESULT hr = s_stateBlock->Capture();
    if (FAILED(hr))
    {
        Com_PrintError(CON_CHANNEL_GFX, "T4 preview: D3D9 state capture failed (0x%08x).\n", static_cast<unsigned>(hr));
        return;
    }

    if (!drawIntoActiveScene)
    {
        hr = device->BeginScene();
        if (FAILED(hr))
        {
            s_stateBlock->Apply();
            return;
        }
    }

    const GfxWindowTarget &window = dx.windows[dx.targetWindowIndex];
    D3DVIEWPORT9 viewport{};
    viewport.X = 0;
    viewport.Y = 0;
    viewport.Width = static_cast<DWORD>(std::max(window.width, 1));
    viewport.Height = static_cast<DWORD>(std::max(window.height, 1));
    viewport.MinZ = 0.0f;
    viewport.MaxZ = 1.0f;
    if (viewInfo)
    {
        // Match the native scene viewport and ordinary world depth range.
        // The separate native viewmodel range remains reserved for weapons.
        viewport.X = viewInfo->sceneViewport.x;
        viewport.Y = viewInfo->sceneViewport.y;
        viewport.Width = viewInfo->sceneViewport.width;
        viewport.Height = viewInfo->sceneViewport.height;
        viewport.MinZ = 0.015625f;
    }

    D3DMATRIX worldMatrix{};
    worldMatrix._11 = worldMatrix._22 = worldMatrix._33 = worldMatrix._44 = 1.0f;
    D3DMATRIX viewMatrix{};
    D3DMATRIX projectionMatrix{};
    const float aspect = static_cast<float>(viewport.Width) / static_cast<float>(viewport.Height);
    const int viewIndex = playerCameraValid ? -1 : std::clamp(Dvar_GetInt("t4preview_view"), 0, 2);
    const int wireframe = Dvar_GetInt("t4preview_wireframe") != 0;
    const int textureMode = Dvar_GetInt("t4preview_textures") != 0;
    const int modelsEnabled = Dvar_GetInt("t4preview_models") != 0;
    const bool textureModeChanged = s_lastLoggedTextureMode != textureMode;
    const bool modelsModeChanged = s_lastLoggedModels != modelsEnabled;
    uint32_t texturedDrawSurfaceCount = 0;
    uint32_t fallbackDrawSurfaceCount = 0;
    uint32_t drawCallCount = 0;
    uint32_t visibleModelInstanceCount = 0;
    uint32_t modelDrawCallCount = 0;
    uint32_t modelSurfaceDrawCount = 0;
    uint64_t modelDrawTriangleCount = 0;
    uint32_t modelTexturedDrawSurfaceCount = 0;
    uint32_t modelFallbackDrawSurfaceCount = 0;
    if (textureMode && !wireframe)
        UploadPreviewTextures(*world);
    float cameraEye[3]{};
    float cameraTarget[3]{};
    float cameraDistance = 0.0f;
    float boundsRadius = 0.0f;
    bool matricesValid = playerCameraValid
        ? BuildPlayerMatrices(playerCameraOrigin, playerCameraAxis, playerCameraTanHalfFovY, aspect,
            viewMatrix, projectionMatrix, cameraEye, cameraTarget, cameraDistance, boundsRadius)
        : BuildPreviewMatrices(*world, aspect, viewIndex, viewMatrix, projectionMatrix,
            cameraEye, cameraTarget, cameraDistance, boundsRadius);
    if (viewInfo)
    {
        // Use exactly the same view and projection as native scene surfaces.
        // This interim draw still owns its material batches and is not a
        // replacement for provider surfaces in the native draw lists.
        std::memcpy(&viewMatrix, viewInfo->viewParms.viewMatrix.m, sizeof(viewMatrix));
        std::memcpy(&projectionMatrix, viewInfo->viewParms.projectionMatrix.m, sizeof(projectionMatrix));
        std::memcpy(cameraEye, viewInfo->viewParms.origin, sizeof(cameraEye));
        for (int i = 0; i < 3; ++i)
            cameraTarget[i] = cameraEye[i] + viewInfo->viewParms.axis[0][i] * 512.0f;
        matricesValid = true;
    }

    if (matricesValid)
    {
        device->SetViewport(&viewport);
        const DWORD clearFlags = drawIntoActiveScene
            ? (preserveSceneDepth ? 0 : D3DCLEAR_ZBUFFER)
            : D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER;
        if (clearFlags)
            device->Clear(0, nullptr, clearFlags, D3DCOLOR_XRGB(28, 35, 42), 1.0f, 0);
        device->SetTransform(D3DTS_WORLD, &worldMatrix);
        device->SetTransform(D3DTS_VIEW, &viewMatrix);
        device->SetTransform(D3DTS_PROJECTION, &projectionMatrix);
        device->SetVertexShader(nullptr);
        device->SetPixelShader(nullptr);
        device->SetFVF(T4_PREVIEW_FVF);
        device->SetStreamSource(0, s_vertexBuffer, 0, sizeof(PreviewVertex));
        device->SetIndices(s_indexBuffer);
        device->SetRenderState(D3DRS_LIGHTING, FALSE);
        device->SetRenderState(D3DRS_ZENABLE, D3DZB_TRUE);
        device->SetRenderState(D3DRS_ZWRITEENABLE, TRUE);
        device->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
        device->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE);
        device->SetRenderState(D3DRS_ALPHATESTENABLE, FALSE);
        device->SetRenderState(D3DRS_FOGENABLE, FALSE);
        device->SetRenderState(D3DRS_FILLMODE, wireframe ? D3DFILL_WIREFRAME : D3DFILL_SOLID);
        device->SetRenderState(D3DRS_DIFFUSEMATERIALSOURCE, D3DMCS_COLOR1);
        device->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
        device->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);

        if (textureMode && !wireframe)
        {
            const bool iw4Baked = world->isIw4 && Dvar_GetBool("iw4preview_lightmaps")
                && EnsureIw4BakedLightingShader(device);
            D3DXMATRIX viewProjection{};
            if (iw4Baked)
                D3DXMatrixMultiply(&viewProjection, reinterpret_cast<const D3DXMATRIX *>(&viewMatrix),
                    reinterpret_cast<const D3DXMATRIX *>(&projectionMatrix));
            for (const PreviewBatch &batch : world->batches)
            {
                if (!batch.cameraVisible) continue;
                IDirect3DTexture9 *texture = batch.textureIndex < world->textures.size()
                    ? world->textures[batch.textureIndex].gpuTexture : nullptr;
                IDirect3DTexture9 *secondary = iw4Baked && batch.lightmapSecondaryTexture < world->textures.size()
                    ? world->textures[batch.lightmapSecondaryTexture].gpuTexture : nullptr;
                const bool baked = texture && secondary;
                const bool fallback = world->isIw4 && !baked;
                ApplyPreviewMaterialState(device, fallback ? batch.fallbackStateBits0 : batch.stateBits0,
                    fallback ? batch.fallbackStateBits1 : batch.stateBits1, world->reverseCullFaces);
                if (world->isIw4)
                {
                    device->SetVertexShader(nullptr);
                    device->SetPixelShader(nullptr);
                    if (!baked) device->SetFVF(T4_PREVIEW_FVF);
                    device->SetRenderState(D3DRS_SRGBWRITEENABLE, FALSE);
                    device->SetSamplerState(0, D3DSAMP_SRGBTEXTURE, FALSE);
                    device->SetTexture(2, nullptr);
                    device->SetTexture(3, nullptr);
                }
                if (texture)
                {
                    device->SetRenderState(D3DRS_COLORVERTEX, baked || batch.usesVertexLighting ? TRUE : FALSE);
                    if (batch.usesVertexLighting)
                        device->SetTextureStageState(0, D3DTSS_COLORARG2, D3DTA_DIFFUSE);
                    device->SetTextureStageState(0, D3DTSS_COLOROP,
                        batch.usesVertexLighting ? D3DTOP_MODULATE2X : D3DTOP_SELECTARG1);
                    device->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
                    device->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_TEXTURE);
                    device->SetTexture(0, texture);
                    SetTextureSampler(device, batch.samplerState, world->textures[batch.textureIndex].mipCount);
                    texturedDrawSurfaceCount += batch.surfaceCount;
                }
                else
                {
                    device->SetRenderState(D3DRS_COLORVERTEX, TRUE);
                    device->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
                    device->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_DIFFUSE);
                    device->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_DIFFUSE);
                    device->SetTexture(0, nullptr);
                    fallbackDrawSurfaceCount += batch.surfaceCount;
                }
                if (baked)
                {
                    IDirect3DTexture9 *primary = batch.lightmapPrimaryTexture < world->textures.size()
                        ? world->textures[batch.lightmapPrimaryTexture].gpuTexture : nullptr;
                    device->SetVertexShaderConstantF(0, &viewProjection._11, 4);
                    BindIw4BakedLighting(device, *world, batch.stateBits0, batch.iw4PrimaryLightIndex,
                        batch.iw4WorldMaterialIndex, batch.reflectionTexture, cameraEye, primary, secondary);
                }
                hr = device->DrawIndexedPrimitive(
                    D3DPT_TRIANGLELIST, 0, 0, static_cast<UINT>(world->vertices.size()),
                    batch.firstIndex, batch.indexCount / 3);
                ++drawCallCount;
                if (FAILED(hr))
                    break;
            }
        }
        else
        {
            device->SetRenderState(D3DRS_COLORVERTEX, TRUE);
            device->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_DIFFUSE);
            device->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_DIFFUSE);
            device->SetTexture(0, nullptr);
            device->SetSamplerState(0, D3DSAMP_MINFILTER, D3DTEXF_POINT);
            device->SetSamplerState(0, D3DSAMP_MAGFILTER, D3DTEXF_POINT);
            device->SetSamplerState(0, D3DSAMP_MIPFILTER, D3DTEXF_NONE);
            hr = device->DrawIndexedPrimitive(
                D3DPT_TRIANGLELIST, 0, 0, static_cast<UINT>(world->vertices.size()), 0,
                world->worldIndexCount / 3);
            drawCallCount = 1;
            fallbackDrawSurfaceCount = static_cast<uint32_t>(world->surfaces.size());
        }

        if (SUCCEEDED(hr) && modelsEnabled && !world->staticModels.empty())
        {
            for (const PreviewStaticModelInstance &instance : world->staticModelInstances)
            {
                if (instance.modelIndex >= world->staticModels.size()
                    || !IsStaticModelBoundsVisible(instance, viewMatrix, aspect, viewIndex, boundsRadius))
                    continue;

                const PreviewStaticModel &model = world->staticModels[instance.modelIndex];
                const float delta[3] = {
                    instance.origin[0] - cameraEye[0],
                    instance.origin[1] - cameraEye[1],
                    instance.origin[2] - cameraEye[2],
                };
                const float worldDistance = std::sqrt(Dot(delta, delta));
                if (!std::isfinite(worldDistance)
                    || (instance.cullDistance > 0.0f && worldDistance >= instance.cullDistance))
                    continue;
                const float lodDistance = worldDistance / std::max(std::fabs(instance.scale), 0.0001f);
                uint8_t selectedLod = 0xFF;
                for (uint8_t lodIndex = 0; lodIndex < model.lodCount; ++lodIndex)
                {
                    const float lodLimit = model.lodDistance[lodIndex];
                    const bool withinLod = !std::isfinite(lodLimit) || lodLimit == 0.0f || lodLimit > lodDistance;
                    const bool lodHasGeometry = std::any_of(model.batches.begin(), model.batches.end(),
                        [lodIndex](const PreviewModelBatch &batch) { return batch.lod == lodIndex && batch.cameraVisible; });
                    if (withinLod && lodHasGeometry)
                    {
                        selectedLod = lodIndex;
                        break;
                    }
                }
                if (selectedLod == 0xFF)
                    continue;

                D3DMATRIX staticModelMatrix{};
                BuildStaticModelWorldMatrix(instance, staticModelMatrix);
                device->SetTransform(D3DTS_WORLD, &staticModelMatrix);
                ++visibleModelInstanceCount;
                for (const PreviewModelBatch &batch : model.batches)
                {
                    if (batch.lod != selectedLod || !batch.cameraVisible)
                        continue;
                    ApplyPreviewMaterialState(device, batch.stateBits0, batch.stateBits1, world->reverseCullFaces);
                    IDirect3DTexture9 *texture = textureMode && !wireframe && batch.textureIndex < world->textures.size()
                        ? world->textures[batch.textureIndex].gpuTexture : nullptr;
                    if (texture)
                    {
                        device->SetRenderState(D3DRS_COLORVERTEX, FALSE);
                        device->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
                        device->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_TEXTURE);
                        device->SetTexture(0, texture);
                        SetTextureSampler(device, batch.samplerState, world->textures[batch.textureIndex].mipCount);
                        modelTexturedDrawSurfaceCount += batch.surfaceCount;
                    }
                    else
                    {
                        device->SetRenderState(D3DRS_COLORVERTEX, TRUE);
                        device->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_DIFFUSE);
                        device->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_DIFFUSE);
                        device->SetTexture(0, nullptr);
                        modelFallbackDrawSurfaceCount += batch.surfaceCount;
                    }
                    hr = device->DrawIndexedPrimitive(
                        D3DPT_TRIANGLELIST, 0, 0, static_cast<UINT>(world->vertices.size()),
                        batch.firstIndex, batch.indexCount / 3);
                    ++modelDrawCallCount;
                    modelSurfaceDrawCount += batch.surfaceCount;
                    modelDrawTriangleCount += batch.indexCount / 3;
                    if (FAILED(hr))
                        break;
                }
                if (FAILED(hr))
                    break;
            }
            device->SetTransform(D3DTS_WORLD, &worldMatrix);
        }
    }

    if (!drawIntoActiveScene)
        device->EndScene();
    const HRESULT restoreHr = s_stateBlock->Apply();

    if (!matricesValid)
    {
        Com_PrintError(CON_CHANNEL_ERROR, "T4 preview: could not build a valid camera from Castle vertex bounds.\n");
        return;
    }
    if (FAILED(hr))
    {
        Com_PrintError(CON_CHANNEL_ERROR, "T4 preview: D3D9 indexed geometry draw failed (0x%08x).\n", static_cast<unsigned>(hr));
        return;
    }
    if (FAILED(restoreHr))
    {
        Com_PrintError(CON_CHANNEL_GFX, "T4 preview: D3D9 state restore failed (0x%08x).\n", static_cast<unsigned>(restoreHr));
        return;
    }
    if (!s_drawLogged || textureModeChanged || modelsModeChanged)
    {
        s_drawLogged = true;
        s_lastLoggedModels = modelsEnabled;
        Com_Printf(
            CON_CHANNEL_SYSTEM,
            "T4 preview draw submitted: world %u textured and %u fallback surfaces in %u D3D9 calls (%u triangles); static models %u visible placements, %u textured and %u fallback surfaces in %u D3D9 calls (%llu triangles); textures %d, models %d.\n",
            texturedDrawSurfaceCount, fallbackDrawSurfaceCount, drawCallCount, world->worldIndexCount / 3,
            visibleModelInstanceCount, modelTexturedDrawSurfaceCount, modelFallbackDrawSurfaceCount,
            modelDrawCallCount, static_cast<unsigned long long>(modelDrawTriangleCount), textureMode, modelsEnabled);
    }
    if (s_lastLoggedView != viewIndex || s_lastLoggedWireframe != wireframe || s_lastLoggedTextureMode != textureMode)
    {
        s_lastLoggedView = viewIndex;
        s_lastLoggedWireframe = wireframe;
        s_lastLoggedTextureMode = textureMode;
        Com_Printf(CON_CHANNEL_SYSTEM,
            "T4 preview camera: view %d, eye [%.1f %.1f %.1f], target [%.1f %.1f %.1f], bounds radius %.1f, fit distance %.1f, wireframe %d, textures %d.\n",
            viewIndex, cameraEye[0], cameraEye[1], cameraEye[2],
            cameraTarget[0], cameraTarget[1], cameraTarget[2],
            boundsRadius, cameraDistance, wireframe, textureMode);
    }

    ++s_successfulDrawCount;
    const auto now = std::chrono::steady_clock::now();
    if (!s_progressLogStarted)
    {
        s_progressLogStarted = true;
        s_lastProgressLogTime = now;
    }
    else if (now - s_lastProgressLogTime >= std::chrono::seconds(5))
    {
        const double elapsedSeconds = std::chrono::duration<double>(now - s_lastProgressLogTime).count();
        Com_Printf(CON_CHANNEL_SYSTEM,
            "T4 preview frame progression: %llu successful indexed draws in %.2f seconds; renderer and geometry payload remained active.\n",
            static_cast<unsigned long long>(s_successfulDrawCount), elapsedSeconds);
        s_lastProgressLogTime = now;
    }
}

void R_T4Preview_Draw()
{
    R_T4Preview_DrawInternal(false, false, nullptr);
}

void R_T4Preview_DrawGameScene(bool preserveSceneDepth, const GfxViewInfo *viewInfo)
{
    if (DB_IsIW4WorldSession() && !Dvar_GetInt("iw4preview_drawGameplayWorld"))
    {
        static bool loggedSuppressedIw4World = false;
        if (!loggedSuppressedIw4World)
        {
            Com_Printf(CON_CHANNEL_GFX,
                "IW4 gameplay-world draw suppressed by iw4preview_drawGameplayWorld; server, client, collision, and UI remain active.\n");
            loggedSuppressedIw4World = true;
        }
        return;
    }
    R_T4Preview_DrawInternal(true, preserveSceneDepth, viewInfo);
}

void R_T4Preview_Shutdown()
{
    R_T4Scene_ReleaseGpuQueries();
    s_t4EffectsArmed = false;
    if (FX_GetSystem(0)->isInitialized)
        for (const auto &effect : s_t4NativeEffects)
            FX_KillEffectDef(0, &effect->def);
    s_t4RunningPlacements.clear();
    s_t4LineEffectElements.clear();
    s_t4WindInfluences.clear();
    s_t4NativeEffects.clear();
    s_t4NativeLightDefs.clear();
    s_t4NativeMaterials.clear();
    s_t4UiFonts.clear();
    s_t4UiMaterials.clear();
    Material_DirtySort();
    ReleaseT4HudImage();
    if (s_t4OutdoorTexture) s_t4OutdoorTexture->Release();
    s_t4OutdoorTexture = nullptr;
    s_t4OutdoorImage = {};
    if (s_t4SavedCompassRange)
    {
        Dvar_SetFloatByName("compassMaxRange", s_t4PreviousCompassRange);
        s_t4SavedCompassRange = false;
    }
    std::shared_ptr<PreviewWorld> pendingWorld;
    {
        std::lock_guard<std::mutex> lock(s_payloadMutex);
        pendingWorld = std::move(s_pendingWorld);
        s_playerCameraValid = false;
    }
    ReleasePreviewTextures(s_uploadedWorld.get());
    if (pendingWorld && pendingWorld != s_uploadedWorld)
        ReleasePreviewTextures(pendingWorld.get());
    ReleasePreviewBuffers();
    if (s_stateBlock)
    {
        s_stateBlock->Release();
        s_stateBlock = nullptr;
        s_stateBlockDevice = nullptr;
    }
    ReleaseT4BakedLightingShader();
    s_uploadedWorld.reset();
    // All callers synchronize the renderer before shutdown. The two frame
    // snapshots may therefore release their CPU worlds and stale draw IDs.
    for (ProviderFrame &frame : s_providerFrames)
    {
        frame.submitted = false;
        frame.records.clear();
        frame.world.reset();
    }
    s_failedUploadWorld = nullptr;
    s_drawLogged = false;
    s_progressLogStarted = false;
}

void R_T4Preview_ReleaseDeviceResourcesPreserveWorld()
{
    R_T4Scene_ReleaseGpuQueries();
    // This path restarts renderer registration while retaining the D3D
    // device. Managed preview textures and buffers are still valid on that
    // device, so keep the completed upload across the server's renderer
    // registration restart. Full shutdown and device replacement still
    // release them through their normal paths.
    const bool keepUploadedResources = dx.device && s_uploadedWorld
        && s_uploadedDevice == dx.device && !s_failedUploadWorld
        && s_vertexBuffer && s_indexBuffer
        && (!s_uploadedWorld->textureUploadAttempted || s_uploadedWorld->textureUploadFailureCount == 0);
    if (keepUploadedResources)
    {
        Com_Printf(CON_CHANNEL_SYSTEM, "T4 preview retained managed world resources across renderer registration restart.\n");
    }
    else
    {
        ReleasePreviewTextures(s_uploadedWorld.get());
        ReleasePreviewBuffers();
        s_uploadedWorld.reset();
        s_failedUploadWorld = nullptr;
    }
    if (s_stateBlock)
    {
        s_stateBlock->Release();
        s_stateBlock = nullptr;
        s_stateBlockDevice = nullptr;
    }
    ReleaseT4BakedLightingShader();
    s_drawLogged = false;
    s_progressLogStarted = false;
}

void R_T4Preview_SetPlayerCamera(const float origin[3], const float axis[3][3], float tanHalfFovY)
{
    if (!origin || !axis || !std::isfinite(tanHalfFovY) || tanHalfFovY <= 0.001f)
        return;
    std::lock_guard<std::mutex> lock(s_payloadMutex);
    std::memcpy(s_playerCameraOrigin, origin, sizeof(s_playerCameraOrigin));
    std::memcpy(s_playerCameraAxis, axis, sizeof(s_playerCameraAxis));
    s_playerCameraTanHalfFovY = tanHalfFovY;
    s_playerCameraValid = true;
}

void R_T4Preview_ReleaseForDeviceReset()
{
    R_T4Scene_ReleaseGpuQueries();
    ReleasePreviewTextures(s_uploadedWorld.get());
    ReleasePreviewBuffers();
    s_uploadedWorld.reset();
    s_uploadedDevice = nullptr;
    s_failedUploadWorld = nullptr;
    ReleaseT4BakedLightingShader();
    if (s_stateBlock)
    {
        s_stateBlock->Release();
        s_stateBlock = nullptr;
        s_stateBlockDevice = nullptr;
    }
}
