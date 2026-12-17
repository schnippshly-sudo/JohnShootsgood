#define NOMINMAX
#include "t5_character_assets.h"
#include <filesystem>
#include <mutex>
#include <vector>

std::shared_ptr<T5CharacterAssets> T5CharacterAssets::Acquire(std::string &error)
{
    static std::mutex mutex;
    static std::weak_ptr<T5CharacterAssets> cached;
    std::lock_guard lock(mutex);
    if(auto current=cached.lock()) { error.clear(); return current; }
    auto assets=std::shared_ptr<T5CharacterAssets>(new T5CharacterAssets);
    if(!assets->Open(error)) return {};
    cached=assets;
    return assets;
}

bool T5CharacterAssets::Open(std::string &error)
{
    if(!provider.DiscoverInstallation(installation,error)) return false;
    context.nameSpace="jsg_character_assets";
    const auto root=std::filesystem::path(installation)/"zone";
    struct Archive { const char *path; int priority; bool required; };
    // The character is authored in mp_nuked.ff. Read its archive for the
    // model and dependencies without resolving or activating its BSP.
    const Archive archives[]={
        {"Common/code_pre_gfx_mp.ff",51,true},{"english/en_code_pre_gfx_mp.ff",1,true},
        {"Common/common_mp.ff",61,true},{"english/en_common_mp.ff",11,true},
        {"Common/code_post_gfx_mp.ff",51,true},{"english/en_code_post_gfx_mp.ff",1,true},
        {"Common/patch_mp.ff",59,true},{"english/en_patch_mp.ff",9,true},
        {"Common/mp_nuked.ff",55,true},{"english/en_mp_nuked.ff",5,true},
        {"Common/mp_nuked_patch.ff",57,false}};
    for(const auto &archive:archives)
    {
        const auto path=root/archive.path;
        if(!archive.required && !std::filesystem::is_regular_file(path)) continue;
        DBT5ZoneRecord record;
        if(!provider.LoadZone(context.nameSpace,path.string(),archive.priority,record,error))
        {
            provider.UnloadNamespace(context.nameSpace);
            return false;
        }
        context.allowedZoneIds.push_back(record.zoneId);
    }
    error.clear();
    return true;
}

bool T5CharacterAssets::Resolve(uint32_t type,const std::string &name,DBT5AssetView &view,std::string &error) const
{
    return provider.Resolve(context,type,name,view,error);
}
