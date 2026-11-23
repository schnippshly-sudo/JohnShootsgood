#pragma once

// Retail CoD4 campaign map roots that have a playable map fastfile and authored
// map script in the installed retail/mod-tools manifest. Campaign bootstrapping
// uses the same IW3 profile for every root; this is a route classifier, not a
// claim that every mission's scripts and gameplay are complete in the MP host.
#include <cstddef>
#include <iterator>
#include <string_view>

inline bool IsIW3MapNameInList(const char *mapName, const std::string_view *mapNames, std::size_t mapCount)
{
    if (!mapName || !*mapName)
        return false;
    const std::string_view requested(mapName);
    for (std::size_t mapIndex = 0; mapIndex < mapCount; ++mapIndex)
    {
        const std::string_view candidate = mapNames[mapIndex];
        if (requested.size() != candidate.size())
            continue;
        bool equal = true;
        for (std::size_t i = 0; i < requested.size(); ++i)
        {
            char c = requested[i];
            if (c >= 'A' && c <= 'Z')
                c += 'a' - 'A';
            if (c != candidate[i])
            {
                equal = false;
                break;
            }
        }
        if (equal)
            return true;
    }
    return false;
}

inline bool IsIW3CampaignMapName(const char *mapName)
{
    // Playable CoD4 campaign map roots with installed retail fastfiles.
    constexpr std::string_view campaignMaps[] = {
        "ac130", "aftermath", "airlift", "airplane", "ambush", "armada",
        "blackout", "bog_a", "bog_b", "cargoship", "coup", "hunted",
        "icbm", "jeepride", "killhouse", "launchfacility_a", "launchfacility_b",
        "scoutsniper", "sniperescape", "village_assault", "village_defend",
    };
    return IsIW3MapNameInList(mapName, campaignMaps, std::size(campaignMaps));
}

inline bool IsIW3MultiplayerMapName(const char *mapName)
{
    // CoD4 MP fastfiles present in the installed retail zone/english directory.
    constexpr std::string_view multiplayerMaps[] = {
        "mp_backlot", "mp_bloc", "mp_bog", "mp_broadcast", "mp_carentan",
        "mp_cargoship", "mp_citystreets", "mp_convoy", "mp_countdown", "mp_crash",
        "mp_crash_snow", "mp_creek", "mp_crossfire", "mp_farm", "mp_killhouse",
        "mp_overgrown", "mp_pipeline", "mp_shipment", "mp_showdown", "mp_strike",
        "mp_test", "mp_vacant",
    };
    return IsIW3MapNameInList(mapName, multiplayerMaps, std::size(multiplayerMaps));
}

bool Com_IsIW3CampaignCoopMap(const char *mapname);

// While a campaign map is active, g_gametype advertises the dedicated co-op
// mode. T4 session selection uses this accessor to retain the user's previous
// ordinary IW3 mode when the two routes transition directly.
const char *SV_GetIW3CampaignCoopRestoreGametype();
