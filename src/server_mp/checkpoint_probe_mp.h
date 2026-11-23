#pragma once

#include <cstdint>

void SV_CheckpointProbeFrame();
void SV_RegisterCheckpointProbeCommand();
bool SV_IsCheckpointSaveSuccessful();

namespace svcheckpoint
{
    bool CommitPending(int32_t saveId);
}
