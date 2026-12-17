#pragma once

#include <database/db_t5_oat_provider.h>
#include <qcommon/jsg_session_ownership.h>
#include <memory>

class T5GameplayWorld;

namespace T5GameplaySession
{
    // World assets and gameplay rules are selected independently. This is a
    // candidate for IW3 multiplayer rules, not native T5 game execution.
    struct Descriptor
    {
        DBT5MapSessionConfig map;
        JsgOwnership::Session ownership{};
        // Support assets are candidates until a compatible level entry exists.
        const char *gameplayZone = "mp_crash";
        const char *levelScript = nullptr;
        const char *gameType = "war";
        bool requiresMapScripts = true;
        bool requiresAnimation = true;
    };

    bool Describe(const std::string &mapName,Descriptor &out,std::string &error);
    // Publish only after a complete native world load. The map lifecycle must
    // stop server/client readers before ending a session. Outstanding queries
    // retain the world until they finish.
    bool Begin(const std::string &mapName,std::string &error);
    void End();
    bool Active();
    std::shared_ptr<const T5GameplayWorld> Snapshot();
}
