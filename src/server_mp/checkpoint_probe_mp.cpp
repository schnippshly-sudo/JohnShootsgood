#include "checkpoint_probe_mp.h"

#include <universal/q_shared.h>
#include "server_mp.h"

#include <qcommon/cmd.h>
#include <qcommon/qcommon.h>
#include "checkpoint_archive.h"
#include <script/scr_checkpoint.h>

namespace
{
    bool probePending = false;
    checkpoint::Store checkpointStore;

    void __cdecl SV_CheckpointProbe_f()
    {
        if (Cmd_Argc() != 1)
        {
            Com_Printf(CON_CHANNEL_SERVER, "Usage: jsg_checkpoint_probe\n");
            return;
        }
        probePending = true;
        Com_Printf(CON_CHANNEL_SERVER, "Script VM checkpoint probe queued for the next server frame.\n");
    }

    cmd_function_s checkpointProbeCommand;
}

bool SV_IsCheckpointSaveSuccessful()
{
    const auto state = checkpointStore.State();
    return state == checkpoint::CaptureState::Staged
        || state == checkpoint::CaptureState::Committed;
}

namespace svcheckpoint
{
    bool CommitPending(int32_t saveId)
    {
        return saveId > 0 && checkpointStore.Commit(1, saveId);
    }
}

void SV_CheckpointProbeFrame()
{
    if (!probePending)
        return;
    probePending = false;

    if (sv.state != SS_GAME)
    {
        Com_Printf(CON_CHANNEL_SERVER, "Script VM checkpoint probe refused: server is not in SS_GAME.\n");
        return;
    }

    std::vector<uint8_t> bytes;
    scrcheckpoint::CaptureStats stats;
    std::string error;
    if (!scrcheckpoint::Capture({}, bytes, stats, error))
    {
        Com_Printf(CON_CHANNEL_SERVER, "Script VM checkpoint probe refused: %s\n", error.c_str());
        return;
    }

    Com_Printf(CON_CHANNEL_SERVER,
        "Script VM checkpoint probe captured %u objects, %u values, %u threads (%u bytes).\n",
        stats.objectCount, stats.valueCount, stats.threadCount, static_cast<unsigned>(bytes.size()));
}

void SV_RegisterCheckpointProbeCommand()
{
    Cmd_AddCommandInternal("jsg_checkpoint_probe", SV_CheckpointProbe_f, &checkpointProbeCommand);
}
