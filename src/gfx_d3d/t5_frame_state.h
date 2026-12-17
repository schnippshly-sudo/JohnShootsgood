#pragma once

#include <array>
#include <map>
#include <string>
#include <vector>

class DBT5OatAssetProvider;
struct DBT5ResolutionContext;
struct DBT5MapSessionConfig;
namespace T5 { struct GfxWorld; }

// T5 render inputs. A client can supply the same vision and exposure inputs
// without taking ownership of renderer resources.
struct T5VisionValue
{
    std::array<float, 4> data{};
    std::string source;
};
using T5VisionValues = std::map<std::string, T5VisionValue>;

struct T5FilmCurveConstants
{
    std::array<float, 4> control0{}, control1{}, control2{};
};
using T5PostFxControls = std::array<std::array<float,4>,18>;

struct T5ExposureFrame
{
    float value = 8, target = 8, feather = 50;
    float adaptationFactor = 0;
    int volume = -1;
    bool valid = false;
    std::array<float, 4> hdr{};
};

class T5FrameStateProvider
{
public:
    bool Initialize(DBT5OatAssetProvider &, const DBT5ResolutionContext &,
                    const DBT5MapSessionConfig &, const T5::GfxWorld &,
                    const std::string &inventoryPath);
    // Explicit render-only selection. A client can instead call SetVision.
    void SetVision(const T5VisionValues &, const std::string &identity);
    void TransitionTo(const T5VisionValues &, const std::string &identity,
                      float startMs, float durationMs, bool smooth);
    void Update(const T5::GfxWorld &, const float *position, float sceneTimeMs, bool adapt);
    const T5VisionValues &Vision() const { return current; }
    const T5ExposureFrame &Exposure() const { return exposure; }
    const std::string &VisionName() const { return selected; }
    static bool FilmCurve(const T5VisionValues &, T5FilmCurveConstants &);
    static bool BloomControls(const T5VisionValues &, T5PostFxControls &);
    static bool ColorControls(const T5VisionValues &, T5PostFxControls &);
    static bool BlurControls(float radius, float scale, T5PostFxControls &);
    static bool StreakControls(const T5VisionValues &, bool horizontal, unsigned height,
                               T5PostFxControls &remap, T5PostFxControls &filter, bool &enabled);
    static float Interpolate(float from, float to, float fraction, bool smooth);
private:
    T5VisionValues current, from, to;
    std::string selected;
    T5ExposureFrame exposure;
    std::array<float,256> indexedExposure{};
    bool indexedExposureValid = false;
    bool initialized = false, transitioning = false, smooth = true;
    float transitionStart = 0, transitionDuration = 0;
};
