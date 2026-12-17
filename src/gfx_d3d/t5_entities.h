#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

// Diagnostic ownership only. These types do not describe the retail entity ABI.
namespace T5Entities
{
    struct Field { std::string key,value; };
    struct Definition
    {
        size_t index=0;
        std::vector<Field> fields;
        const std::string *Find(std::string_view key) const;
    };
    struct Map
    {
        std::string name,zone,zoneHash;
        std::vector<Definition> definitions;
    };
    bool Parse(std::string_view text,Map &map,std::string &error);
    enum class Classification { KnownSpawn,KnownWorld,Partial,Unknown };
    Classification Classify(std::string_view classname);
    const char *ClassificationName(Classification value);

    struct Handle { uint64_t session=0; uint32_t slot=0,generation=0; };
    struct Instance
    {
        size_t definitionIndex=0;
        uint64_t nextUpdate=0,updateCount=0;
        bool scheduled=false;
    };
    class Registry
    {
    public:
        explicit Registry(std::shared_ptr<const Map> map);
        Registry(const Registry&)=delete;
        Registry& operator=(const Registry&)=delete;
        Handle Allocate(size_t definitionIndex);
        const Instance *Lookup(Handle handle) const;
        bool Remove(Handle handle);
        bool Schedule(Handle handle,uint64_t time);
        size_t Update(uint64_t time,const std::function<void(Handle,const Instance&)> &visit);
        size_t Size() const { return active_; }
        const Map &Definitions() const { return *map_; }
        uint64_t Session() const { return session_; }
    private:
        struct Slot { Instance value{}; uint32_t generation=1; bool active=false; };
        Slot *Find(Handle handle);
        std::shared_ptr<const Map> map_;
        std::vector<Slot> slots_;
        uint64_t session_=0;
        size_t active_=0;
    };
}
