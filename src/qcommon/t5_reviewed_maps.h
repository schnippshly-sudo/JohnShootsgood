#pragma once

#include <string_view>

// Only maps with a reviewed JSG compatibility entry may start gameplay.
// Provider discovery alone does not imply a playable session.
namespace T5ReviewedMaps
{
    struct Entry { const char *map,*levelScript,*gameplayZone; };
    inline constexpr Entry entries[]={
        {"mp_nuked","maps/mp/jsg_t5_nuked","mp_crash"}
    };
    inline const Entry *Find(std::string_view map)
    {
        auto equal=[](std::string_view a,std::string_view b) {
            if(a.size()!=b.size()) return false;
            for(size_t i=0;i<a.size();++i)
            {
                auto lower=[](char c) { return c>='A' && c<='Z' ? char(c+('a'-'A')) : c; };
                if(lower(a[i])!=lower(b[i])) return false;
            }
            return true;
        };
        for(const auto &entry:entries) if(equal(map,entry.map)) return &entry;
        return nullptr;
    }
}
