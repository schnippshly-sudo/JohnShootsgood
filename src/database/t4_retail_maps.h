#pragma once

#include <string_view>

enum class T4RetailMapKind { Unknown, Campaign, Multiplayer, Zombies };

inline T4RetailMapKind T4ClassifyRetailMap(std::string_view name)
{
    constexpr std::string_view campaign[] = {
        "mak", "pel1", "pel2", "sniper", "see1", "pel1a", "pel1b", "see2",
        "ber1", "ber2", "pby_fly", "oki2", "oki3", "ber3", "ber3b",
    };
    constexpr std::string_view multiplayer[] = {
        "mp_airfield", "mp_asylum", "mp_castle", "mp_shrine", "mp_courtyard",
        "mp_dome", "mp_downfall", "mp_hangar", "mp_makin", "mp_outskirts",
        "mp_roundhouse", "mp_seelow", "mp_suburban", "mp_makin_day", "mp_kneedeep",
        "mp_nachtfeuer", "mp_subway", "mp_kwai", "mp_stalingrad", "mp_docks",
        "mp_drum", "mp_bgate", "mp_vodka",
    };
    constexpr std::string_view zombies[] = {
        "nazi_zombie_prototype", "nazi_zombie_asylum", "nazi_zombie_sumpf", "nazi_zombie_factory",
    };
    const auto matches = [name](std::string_view candidate)
    {
        if (name.size() != candidate.size()) return false;
        for (size_t i = 0; i < name.size(); ++i)
        {
            const char c = name[i];
            if ((c >= 'A' && c <= 'Z' ? c + ('a' - 'A') : c) != candidate[i])
                return false;
        }
        return true;
    };
    for (auto candidate : campaign) if (matches(candidate)) return T4RetailMapKind::Campaign;
    for (auto candidate : multiplayer) if (matches(candidate)) return T4RetailMapKind::Multiplayer;
    for (auto candidate : zombies) if (matches(candidate)) return T4RetailMapKind::Zombies;
    return T4RetailMapKind::Unknown;
}
