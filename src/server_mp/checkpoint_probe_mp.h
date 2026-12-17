#pragma once

#include <cstdint>
#include <string>

void SV_CheckpointProbeFrame();
void SV_RegisterCheckpointProbeCommand();
bool SV_IsCheckpointSaveSuccessful();
bool SV_IsCheckpointRecentlyLoaded();

namespace svcheckpoint
{
    bool CommitPending(int32_t saveId);
    bool CommitWouldBeValid(int32_t saveId);
    int32_t RequestSave(bool commitOnCapture, const char *saveName = nullptr,
        bool suppressCheckpointNotify = false);
    void RequestRestore();
    bool QueuePersistedRestoreForMap(const char *mapName, const char *saveName,
        std::string &error);
    bool QueueContinueRestore(std::string &mapName, std::string &error);
}
