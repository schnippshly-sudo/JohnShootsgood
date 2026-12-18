#define NOMINMAX
#include "t5_character_assets.h"
#include <filesystem>
#include <fstream>
#include <mutex>
#include <vector>
#include <windows.h>
#define XBlock T5OatZoneBlock
#include <Game/T5/T5.h>
#undef XBlock

namespace
{
    // Native objects can refer to assets in another loaded zone. Read the
    // referenced name and resolve it through the same namespace before use.
    template<typename T> bool ReadNative(const T *address,T &value)
    {
        SIZE_T read=0;
        return address && ReadProcessMemory(GetCurrentProcess(),address,&value,sizeof(T),&read) && read==sizeof(T);
    }

    bool NativeName(const char *address,std::string &name)
    {
        name.clear();
        for(size_t i=0;address && i<256;++i)
        {
            char c;
            if(!ReadNative(address+i,c)) return false;
            if(!c)
            {
                if(!name.empty() && name[0]==',') name.erase(0,1);
                return !name.empty();
            }
            name.push_back(c);
        }
        return false;
    }
}

std::shared_ptr<T5CharacterAssets> T5CharacterAssets::Acquire(std::string &error)
{
    static std::mutex mutex;
    static std::weak_ptr<T5CharacterAssets> cached;
    std::lock_guard lock(mutex);
    if(auto current=cached.lock()) { error.clear(); return current; }
    auto assets=std::shared_ptr<T5CharacterAssets>(new T5CharacterAssets);
    if(!assets->Open(error)) return {};
    if(const char *path=std::getenv("JSG_T5_CHARACTER_INVENTORY"); path && *path)
        assets->WriteInventory(path);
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

std::string T5CharacterAssets::ZoneName(uint64_t zoneId) const
{
    for(const auto &zone:provider.ListZones(context.nameSpace))
        if(zone.zoneId==zoneId) return zone.zoneName;
    return "<unknown>";
}

bool T5CharacterAssets::ResolveWeapon(const std::string &name,T5NativeWeaponAssets &weapon,std::string &error) const
{
    weapon={};
    T5NativeWeaponAssets result;
    if(!Resolve(T5::ASSET_TYPE_WEAPON,name,result.variant,error)) return false;
    T5::WeaponVariantDef variant{};
    T5::WeaponDef definition{};
    if(!ReadNative(result.variant.As<T5::WeaponVariantDef>(),variant) || !ReadNative(variant.weapDef,definition))
    { error="Invalid native T5 weapon definition: "+name; return false; }
    auto model=[&](const T5::XModel *pointer,DBT5AssetView &view) {
        T5::XModel native{};
        std::string modelName;
        if(!ReadNative(pointer,native) || !NativeName(native.name,modelName))
        { error="Invalid native T5 weapon model: "+name; return false; }
        return Resolve(T5::ASSET_TYPE_XMODEL,modelName,view,error);
    };
    T5::XModel *view=nullptr,*world=nullptr;
    if(!ReadNative(definition.gunXModel,view) || !ReadNative(definition.worldModel,world) ||
       !model(view,result.viewModel) || !model(world,result.worldModel) || !model(definition.handXModel,result.hands))
    {
        if(error.empty()) error="Incomplete native T5 weapon models: "+name;
        return false;
    }
    if(variant.szXAnims)
        for(unsigned i=0;i<T5::NUM_WEAP_ANIMS;++i)
        {
            const char *pointer=nullptr;
            std::string animation;
            if(ReadNative(variant.szXAnims+i,pointer) && NativeName(pointer,animation))
                result.animations.push_back(animation);
            else result.animations.emplace_back();
        }
    weapon=std::move(result);
    error.clear(); return true;
}

void T5CharacterAssets::WriteInventory(const std::string &path) const
{
    std::ofstream out(path);
    if(!out) return;
    const auto scripts=std::filesystem::path(path).parent_path()/"native-scripts";
    std::filesystem::create_directories(scripts);
    for(const auto &zone:provider.ListZones(context.nameSpace))
        for(const auto &record:provider.EnumerateAssets(zone.zoneId))
        {
            const auto type=record.identity.generationAssetType;
            const auto &name=record.identity.normalizedName;
            const bool characterModel=type==T5::ASSET_TYPE_XMODEL &&
                name.rfind("c_",0)==0 && name.find("_mp_")!=std::string::npos;
            const bool playerAnimation=type==T5::ASSET_TYPE_XANIMPARTS && name.rfind("pb_",0)==0 &&
                (name.find("reload")!=std::string::npos || name.find("fire")!=std::string::npos ||
                 name.find("shoot")!=std::string::npos || name.find("throw")!=std::string::npos);
            if(!characterModel && !playerAnimation && type!=T5::ASSET_TYPE_MPTYPE && type!=T5::ASSET_TYPE_MPBODY &&
               type!=T5::ASSET_TYPE_MPHEAD && type!=T5::ASSET_TYPE_CHARACTER &&
               type!=T5::ASSET_TYPE_XMODELALIAS && type!=T5::ASSET_TYPE_WEAPON &&
               type!=T5::ASSET_TYPE_RAWFILE && type!=T5::ASSET_TYPE_STRINGTABLE) continue;
            out<<zone.zoneName<<"\t"<<zone.zoneId<<"\t"<<DBT5OatAssetProvider::AssetTypeName(type)
               <<"\t"<<name<<"\tref="<<record.referenceOnly<<" readable="<<record.rootReadable;
            std::string error;
            if(type==T5::ASSET_TYPE_RAWFILE && !record.referenceOnly &&
               ((name.rfind("character/",0)==0 && name.find("_mp_")!=std::string::npos) ||
                name.rfind("mpbody/",0)==0 || name.rfind("mphead/",0)==0 ||
                name=="maps/mp/gametypes/_armor.gsc" ||
                name=="maps/mp/gametypes/_class.gsc" || name=="maps/mp/gametypes/_customclasses.gsc" ||
                name=="maps/mp/gametypes/_dev_class.gsc" || name.rfind("maps/mp/gametypes/_teamset_",0)==0))
            {
                DBT5AssetView raw;
                std::string source;
                if(Resolve(type,name,raw,error) && provider.ReadRawFile(raw,source,error) &&
                   source.find('\0')==std::string::npos)
                {
                    const auto file=scripts/std::filesystem::path(name).filename();
                    std::ofstream script(file,std::ios::binary);
                    script.write(source.data(),static_cast<std::streamsize>(source.size()));
                }
            }
            if(type==T5::ASSET_TYPE_STRINGTABLE && !record.referenceOnly &&
               (name=="mp/defaultstringtable.csv" || name=="mp/statstable.csv"))
            {
                DBT5AssetView tableView; T5::StringTable table{};
                if(Resolve(type,name,tableView,error) && ReadNative(tableView.As<T5::StringTable>(),table) &&
                   table.rowCount>0 && table.rowCount<=10000 && table.columnCount>0 && table.columnCount<=256)
                {
                    std::ofstream csv(scripts/std::filesystem::path(name).filename(),std::ios::binary);
                    for(int row=0;row<table.rowCount;++row)
                    {
                        for(int col=0;col<table.columnCount;++col)
                        {
                            if(col) csv<<',';
                            T5::StringTableCell cell{}; std::string value;
                            if(ReadNative(table.values+row*table.columnCount+col,cell)) NativeName(cell.string,value);
                            csv<<'\"'; for(char c:value) { if(c=='\"') csv<<'\"'; csv<<c; } csv<<'\"';
                        }
                        csv<<'\n';
                    }
                }
            }
            if(characterModel && !record.referenceOnly)
            {
                DBT5AssetView view;
                if(Resolve(type,name,view,error))
                {
                    T5::XModel model{};
                    if(ReadNative(view.As<T5::XModel>(),model))
                    {
                        out<<" bones="<<unsigned(model.numBones)<<" tags=";
                        for(unsigned i=0;i<model.numBones;++i)
                        {
                            std::string bone;
                            uint16_t scriptString=0;
                            if(ReadNative(model.boneNames+i,scriptString) &&
                               provider.ReadScriptString(view,scriptString,bone,error)) out<<bone<<",";
                        }
                    }
                }
            }
            if(type==T5::ASSET_TYPE_WEAPON && !record.referenceOnly &&
               (name=="m16_mp" || name=="mp5k_mp" || name=="ak47_mp" || name=="asp_mp" ||
                name=="frag_grenade_mp" || name=="flash_grenade_mp" || name=="claymore_mp"))
            {
                T5NativeWeaponAssets weapon;
                if(ResolveWeapon(name,weapon,error))
                {
                    const auto *variant=weapon.variant.As<T5::WeaponVariantDef>();
                    const auto *def=variant->weapDef;
                    if(def) out<<" type="<<int(def->weapType)<<" class="<<int(def->weapClass)
                               <<" inventory="<<int(def->inventoryType)<<" offhand="<<int(def->offhandClass);
                    out<<" world="<<weapon.worldModel.handle.identity.normalizedName<<":"<<weapon.worldModel.handle.zoneId
                       <<" view="<<weapon.viewModel.handle.identity.normalizedName<<":"<<weapon.viewModel.handle.zoneId
                       <<" hands="<<weapon.hands.handle.identity.normalizedName<<":"<<weapon.hands.handle.zoneId<<" anims=";
                    for(const auto &anim:weapon.animations) if(!anim.empty()) out<<anim<<",";
                }
                else out<<" weapon_error="<<error;
            }
            out<<"\n";
        }
}
