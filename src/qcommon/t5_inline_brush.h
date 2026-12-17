#pragma once

#include <charconv>
#include <string_view>

namespace T5InlineBrush
{
    // The shared mover wire format reserves zero for the world and 4095 for
    // the temporary collision model. Other spellings require a typed adapter.
    inline bool Parse(std::string_view name,unsigned &index)
    {
        if(name.size()<2 || name.front()!='*') return false;
        unsigned value=0;
        const auto result=std::from_chars(name.data()+1,name.data()+name.size(),value);
        if(result.ec!=std::errc{} || result.ptr!=name.data()+name.size() || !value || value>=4095) return false;
        index=value;
        return true;
    }
}
