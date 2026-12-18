#pragma once

#include <database/db_t5_oat_provider.h>
#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

struct T5BonePose
{
    std::array<float,4> rotation{0,0,0,1};
    std::array<float,3> translation{};
};
struct T5PoseNotify
{
    std::string name;
    float time;
};
using T5SkinnedPositions=std::vector<std::vector<std::array<float,3>>>;
// Matches the native packed model vertex layout used by the T5 material pass.
struct T5SkinnedVertex
{
    float position[3],binormalSign;
    uint32_t color,texCoord,normal,tangent;
};
static_assert(sizeof(T5SkinnedVertex)==32);
using T5SkinnedSurfaces=std::vector<std::vector<T5SkinnedVertex>>;

// Owns the native asset leases and the model-to-animation bone mapping.
class T5NativePose
{
public:
    T5NativePose();
    ~T5NativePose();
    bool Bind(DBT5OatAssetProvider &provider,const DBT5AssetView &model,const DBT5AssetView &animation,std::string &error);
    bool BindComponent(DBT5OatAssetProvider &provider,const DBT5AssetView &model,
                       const T5NativePose &parent,const std::string &attachment,std::string &error,bool rigid=false);
    bool ComponentPose(const T5NativePose &parent,const std::vector<T5BonePose> &parentWorld,
                       std::vector<T5BonePose> &world,std::string &error,
                       const std::vector<T5BonePose> *animatedLocal=nullptr) const;
    bool Sample(float normalizedTime,std::vector<T5BonePose> &local,std::string &error) const;
    // Blend only bones authored in this clip onto an existing pose.
    bool BlendTracks(const std::vector<T5BonePose> &base,const std::vector<T5BonePose> &layer,float weight,
                     std::vector<T5BonePose> &result) const;
    bool ModelSpace(const std::vector<T5BonePose> &local,std::vector<T5BonePose> &world,std::string &error) const;
    // Returns authored notifications crossed in the forward interval (from,to].
    bool Notifies(float from,float to,std::vector<T5PoseNotify> &events,std::string &error) const;
    bool BoneIndex(const std::string &name,size_t &index) const;
    bool SkinPositions(unsigned lod,const std::vector<T5BonePose> &modelSpace,
                       T5SkinnedPositions &surfaces,std::string &error) const;
    bool SkinVertices(unsigned lod,const std::vector<T5BonePose> &modelSpace,
                      T5SkinnedSurfaces &surfaces,std::string &error) const;
    static bool Blend(const std::vector<T5BonePose> &a,const std::vector<T5BonePose> &b,float weight,
                      std::vector<T5BonePose> &result);
    static void Transform(const T5BonePose &parent,std::vector<T5BonePose> &bones);
private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};

void T5RunNativePoseProbe(DBT5OatAssetProvider &provider,const DBT5ResolutionContext &context);
