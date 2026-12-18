#pragma once

#include <array>
#include <string>
#include <sstream>
#include <qcommon/jsg_t5_appearance.h>

// The slot identifies the shared spawn side. The values belong to T5 gameplay.
struct JsgT5Faction
{
    std::string nameKey, faction, icon, voice, color, scoreColor;
    int Appearance() const
    {
        if (faction == "usa_cia") return JSG_T5_APPEARANCE_CIA;
        if (faction == "rus_spet") return JSG_T5_APPEARANCE_SPETSNAZ;
        return 0;
    }
};

struct JsgT5Factions
{
    // Index zero is TEAM_ALLIES, index one is TEAM_AXIS.
    std::array<JsgT5Faction, 2> sides;
    std::string Encode() const
    {
        std::ostringstream out;
        for (const auto &f : sides)
            for (const auto *value : {&f.nameKey, &f.faction, &f.icon, &f.voice, &f.color, &f.scoreColor})
                out << *value << '|';
        return out.str();
    }
    bool Decode(const char *input)
    {
        if (!input || !*input) return false;
        std::istringstream in(input);
        for (auto &f : sides)
            for (auto *value : {&f.nameKey, &f.faction, &f.icon, &f.voice, &f.color, &f.scoreColor})
                if (!std::getline(in, *value, '|')) return false;
        return !sides[0].faction.empty() && !sides[1].faction.empty();
    }
};

// The final unified extension slot is reserved for title-qualified faction data.
constexpr int CS_JSG_T5_FACTIONS = MAX_CONFIGSTRINGS - 1;
