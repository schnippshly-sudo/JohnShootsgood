#include "t5_entities.h"
#include <atomic>
#include <limits>

namespace T5Entities
{
    const std::string *Definition::Find(std::string_view key) const
    {
        for(const auto &f:fields) if(f.key==key) return &f.value;
        return nullptr;
    }
    bool Parse(std::string_view text,Map &map,std::string &error)
    {
        std::vector<Definition> parsed;
        size_t i=0;
        auto space=[&]()
        {
            for(;;)
            {
                while(i<text.size() && (text[i]==' ' || text[i]=='\t' || text[i]=='\r' || text[i]=='\n')) ++i;
                if(i+1<text.size() && text[i]=='/' && text[i+1]=='/')
                { i+=2; while(i<text.size() && text[i]!='\n') ++i; continue; }
                break;
            }
        };
        auto token=[&](std::string &out) -> bool
        {
            space();
            if(i>=text.size() || text[i++]!='"') return false;
            size_t start=i;
            while(i<text.size() && text[i]!='"' && text[i]!='\0') ++i;
            if(i>=text.size() || text[i]!='"') return false;
            out.assign(text.data()+start,i-start); ++i;
            return true;
        };
        for(;;)
        {
            space();
            if(i==text.size() || (text[i]=='\0' && i+1==text.size())) break;
            if(text[i++]!='{') { error="Expected entity opening brace at byte "+std::to_string(i-1); return false; }
            if(parsed.size()>=1000000) { error="Entity limit exceeded"; return false; }
            Definition entity; entity.index=parsed.size();
            for(;;)
            {
                space();
                if(i<text.size() && text[i]=='}') { ++i; break; }
                if(entity.fields.size()>=65536) { error="Entity field limit exceeded"; return false; }
                Field f;
                if(!token(f.key) || !token(f.value))
                { error="Invalid key/value at byte "+std::to_string(i); return false; }
                entity.fields.push_back(std::move(f));
            }
            parsed.push_back(std::move(entity));
        }
        map.definitions=std::move(parsed); error.clear(); return true;
    }
    Classification Classify(std::string_view name)
    {
        if(name=="worldspawn") return Classification::KnownWorld;
        if(name=="info_player_start" || name=="info_player_deathmatch" ||
           (name.size()>9 && name.substr(0,3)=="mp_" && name.substr(name.size()-6)=="_spawn"))
            return Classification::KnownSpawn;
        if(name.substr(0,8)=="trigger_" || name.substr(0,5)=="func_" || name.substr(0,5)=="info_" ||
           name.substr(0,7)=="script_") return Classification::Partial;
        return Classification::Unknown;
    }
    const char *ClassificationName(Classification c)
    {
        switch(c) { case Classification::KnownSpawn:return "known_spawn"; case Classification::KnownWorld:return "known_world";
        case Classification::Partial:return "partial"; default:return "unknown"; }
    }
    Registry::Registry(std::shared_ptr<const Map> map):map_(std::move(map))
    {
        static std::atomic<uint64_t> next{1};
        session_=next.fetch_add(1,std::memory_order_relaxed);
    }
    Registry::Slot *Registry::Find(Handle h)
    {
        if(h.session!=session_ || h.slot>=slots_.size()) return nullptr;
        Slot &s=slots_[h.slot];
        return s.active && s.generation==h.generation?&s:nullptr;
    }
    Handle Registry::Allocate(size_t index)
    {
        if(!map_ || index>=map_->definitions.size() || slots_.size()>=std::numeric_limits<uint32_t>::max()) return {};
        for(uint32_t i=0;i<slots_.size();++i)
            if(!slots_[i].active && slots_[i].generation)
            {
                auto &s=slots_[i]; s.active=true; s.value={}; s.value.definitionIndex=index; ++active_;
                return {session_,i,s.generation};
            }
        Slot s; s.active=true; s.value.definitionIndex=index; slots_.push_back(s); ++active_;
        return {session_,uint32_t(slots_.size()-1),s.generation};
    }
    const Instance *Registry::Lookup(Handle h) const
    { return const_cast<Registry*>(this)->Find(h)?&slots_[h.slot].value:nullptr; }
    bool Registry::Remove(Handle h)
    {
        auto *s=Find(h); if(!s) return false;
        s->active=false; ++s->generation; --active_; return true;
    }
    bool Registry::Schedule(Handle h,uint64_t time)
    { auto *s=Find(h); if(!s) return false; s->value.scheduled=true; s->value.nextUpdate=time; return true; }
    size_t Registry::Update(uint64_t time,const std::function<void(Handle,const Instance&)> &visit)
    {
        // Snapshot handles so callbacks may remove or allocate slots safely.
        std::vector<Handle> due;
        for(uint32_t i=0;i<slots_.size();++i)
            if(slots_[i].active && slots_[i].value.scheduled && slots_[i].value.nextUpdate<=time)
                due.push_back({session_,i,slots_[i].generation});
        size_t count=0;
        for(auto h:due)
            if(auto *s=Find(h))
            {
                s->value.scheduled=false; ++s->value.updateCount;
                Instance snapshot=s->value; ++count;
                if(visit) visit(h,snapshot);
            }
        return count;
    }
}
