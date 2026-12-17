#pragma once

#include <optional>
#include <string>

// Describes implementations that are actually available to the unified runtime.
namespace JsgOwnership
{
    enum class Title { IW3, T4, T5 };
    enum class Support { Native, Compatibility, Blocked };
    struct Owner
    {
        Title title;
        Support support;
        const char *implementation;
    };
    struct Request
    {
        Title world=Title::IW3;
        std::optional<Title> controller;
        std::optional<Title> weapon;
    };
    struct Session
    {
        Owner world,rules,controller,weapon,script,renderer,audio,network;
    };
    inline const char *Name(Title t)
    {
        switch(t) { case Title::IW3:return "IW3"; case Title::T4:return "T4"; default:return "T5"; }
    }
    inline const char *Name(Support s)
    {
        switch(s) { case Support::Native:return "native"; case Support::Compatibility:return "compatibility";
                    default:return "blocked"; }
    }
    // Resolve independently requested actor and equipment owners. Reject unavailable
    // implementations before a session or entity can acquire simulation ownership.
    inline bool Resolve(const Request &request,Session &out,std::string &error)
    {
        const Title actor=request.controller.value_or(request.world);
        const Title weapon=request.weapon.value_or(request.world);
        if(actor!=Title::IW3 || weapon!=Title::IW3)
        {
            error="Requested controller or equipment implementation is unavailable";
            return false;
        }
        const bool iw3=request.world==Title::IW3;
        out={{request.world,Support::Native,"world provider"},
             {Title::IW3,iw3?Support::Native:Support::Compatibility,"MP rules"},
             {actor,iw3?Support::Native:Support::Compatibility,"shared Pmove"},
             {weapon,iw3?Support::Native:Support::Compatibility,"MP equipment"},
             {Title::IW3,iw3?Support::Native:Support::Compatibility,"MP script VM"},
             {request.world,Support::Native,"world renderer"},
             {Title::IW3,iw3?Support::Native:Support::Compatibility,"shared audio dispatch"},
             {Title::IW3,iw3?Support::Native:Support::Compatibility,"local MP snapshots"}};
        error.clear();
        return true;
    }
    inline std::string Describe(const Session &s)
    {
        const struct { const char *name; const Owner *owner; } domains[]={
            {"world",&s.world},{"rules",&s.rules},{"controller",&s.controller},{"weapon",&s.weapon},
            {"script",&s.script},{"renderer",&s.renderer},{"audio",&s.audio},{"network",&s.network}};
        std::string result;
        for(const auto &d:domains)
        {
            if(!result.empty()) result+=", ";
            result+=std::string(d.name)+"="+Name(d.owner->title)+"/"+Name(d.owner->support)+" ("+d.owner->implementation+")";
        }
        return result;
    }
}
