#include "checkpoint_probe_mp.h"

#include "checkpoint_archive.h"
#include <game_mp/g_campaign_checkpoint_mp.h>
#include "server_mp.h"
#include <server/sv_game.h>

#include <qcommon/qcommon.h>
#include <universal/com_files.h>
#include <universal/timing.h>

#include <array>
#include <algorithm>
#include <cctype>
#include <cstring>
#include <sstream>
#include <string>
#include <vector>

namespace
{
    constexpr uint64_t CheckpointWorldEpoch = 1;
    constexpr char CheckpointDirectory[] = "players";

    checkpoint::Store checkpointStore;
    bool checkpointSystemInitialized = false;
    bool autoCommitPendingCapture = false;
    bool restorePending = false;
    uint32_t recentlyLoadedAt = 0;
    constexpr char LegacyCheckpointFile[] = "jsg_campaign_checkpoint.bin";
    constexpr char ContinueManifestFile[] = "jsg_campaign_checkpoint_continue.txt";
    constexpr char ContinueManifestTempFile[] = "jsg_campaign_checkpoint_continue.tmp";
    std::string pendingSaveName = "auto";
    std::string committedSaveName = "auto";
    bool pendingSuppressCheckpointNotify = false;
    std::vector<uint8_t> queuedRestoreArchive;
    checkpoint::Identity queuedRestoreIdentity;

    // Checkpoints are written under fs_homepath/players. The asset search path
    // adds a game directory and may reject loose files under pure settings.
    bool ReadCheckpointFile(const std::string &name, size_t limit, std::vector<uint8_t> &bytes)
    {
        const std::string path=std::string(CheckpointDirectory)+"/"+name;
        int handle=0;
        const int length=FS_SV_FOpenFileRead(path.c_str(),&handle);
        if(!handle) return false;
        if(length<=0 || static_cast<size_t>(length)>limit)
        { FS_FCloseFile(handle); return false; }
        std::vector<uint8_t> data(static_cast<size_t>(length));
        const bool complete=FS_Read(data.data(),static_cast<uint32_t>(data.size()),handle)==data.size();
        FS_FCloseFile(handle);
        if(!complete) return false;
        bytes.swap(data);
        return true;
    }

    bool NormalizeSaveName(const char *name, std::string &normalized)
    {
        if (!name || !*name)
        {
            normalized = "auto";
            return true;
        }
        const size_t length = std::strlen(name);
        if (length > 48)
            return false;
        for (size_t i = 0; i < length; ++i)
        {
            const unsigned char character = static_cast<unsigned char>(name[i]);
            if (!std::isalnum(character) && character != '_' && character != '-')
                return false;
        }
        normalized.assign(name, length);
        if (normalized.empty())
            normalized = "auto";
        return true;
    }

    std::string FileNameForIdentity(const checkpoint::Identity &identity, const std::string &saveName)
    {
        auto safe = [](const std::string &value)
        {
            std::string result;
            result.reserve(value.size());
            for (const unsigned char character : value)
                result.push_back(std::isalnum(character) || character == '_' || character == '-'
                    ? static_cast<char>(character) : '_');
            return result;
        };
        const std::string suffix = saveName == "auto" ? "" : "_" + safe(saveName);
        return "jsg_campaign_checkpoint_" + safe(identity.contentProfile)
            + "_" + safe(identity.mapName) + suffix + ".bin";
    }

    std::string CurrentCheckpointFileName(const std::string &saveName)
    {
        checkpoint::Identity identity;
        std::string error;
        if (!G_CampaignCheckpoint_GetIdentity(identity, error))
            return {};
        return FileNameForIdentity(identity, saveName);
    }

    bool WriteContinueManifest(const checkpoint::Identity &identity, const std::string &saveName)
    {
        std::string text = identity.contentProfile + "\n" + identity.mapName + "\n" + saveName + "\n";
        auto *data = text.data();
        char writeDirectory[] = "players";
        if (!FS_WriteFileToDir(ContinueManifestTempFile, writeDirectory, data,
                static_cast<uint32_t>(text.size())))
            return false;

        char directory[] = "players";
        char temp[] = "jsg_campaign_checkpoint_continue.tmp";
        char destination[] = "jsg_campaign_checkpoint_continue.txt";
        FS_Rename(temp, directory, destination, directory);
        std::vector<uint8_t> verifyData;
        return ReadCheckpointFile(ContinueManifestFile,256,verifyData) && verifyData.size()==text.size()
            && std::memcmp(verifyData.data(),text.data(),text.size())==0;
    }

    bool ReadContinueManifest(checkpoint::Identity &identity, std::string &saveName)
    {
        std::vector<uint8_t> fileData;
        if(!ReadCheckpointFile(ContinueManifestFile,256,fileData)) return false;
        std::string contents(fileData.begin(),fileData.end());
        std::istringstream lines(contents);
        std::string profile, mapName, rawSaveName, extra;
        if (!std::getline(lines, profile) || !std::getline(lines, mapName)
            || !std::getline(lines, rawSaveName) || std::getline(lines, extra))
            return false;

        std::string normalized;
        if (!NormalizeSaveName(rawSaveName.c_str(), normalized)
            || (profile != "iw3-campaign-mp" && profile != "iw4-campaign-mp" && profile != "t4-campaign-mp")
            || mapName.empty() || mapName.size() > 63
            || !std::all_of(mapName.begin(), mapName.end(), [](unsigned char c)
                { return std::isalnum(c) || c == '_' || c == '-'; }))
            return false;

        identity = {};
        identity.contentProfile = std::move(profile);
        identity.mapName = std::move(mapName);
        saveName = std::move(normalized);
        return true;
    }

    bool ReadArchiveFile(const std::string &fileName, std::vector<uint8_t> &archive,
        checkpoint::Identity &identity)
    {
        std::vector<uint8_t> loaded;
        if(!ReadCheckpointFile(fileName,checkpoint::MaxArchiveBytes,loaded)) return false;
        if (!checkpoint::ReadIdentity(loaded, identity))
            return false;
        archive.swap(loaded);
        return true;
    }

    bool PersistAndCommit(int32_t saveId)
    {
        const auto staged = checkpointStore.StagedBytes();
        if (staged.empty() || staged.size() > UINT32_MAX)
            return false;

        std::string fileName = CurrentCheckpointFileName(pendingSaveName);
        if (fileName.empty())
        {
            checkpointStore.FailCommit(CheckpointWorldEpoch, saveId);
            return false;
        }
        std::string tempFileName = fileName + ".tmp";

        auto *data = reinterpret_cast<char *>(const_cast<uint8_t *>(staged.data()));
        if (!FS_WriteFileToDir(tempFileName.c_str(), CheckpointDirectory, data,
                static_cast<uint32_t>(staged.size())))
        {
            checkpointStore.FailCommit(CheckpointWorldEpoch, saveId);
            Com_PrintError(CON_CHANNEL_FILES,
                "Campaign checkpoint %d could not be persisted; the previous committed checkpoint was retained.\n",
                saveId);
            return false;
        }

        char checkpointDirectory[] = "players";
        FS_Rename(tempFileName.data(), checkpointDirectory, fileName.data(), checkpointDirectory);
        std::vector<uint8_t> verifyData;
        const bool persisted=ReadCheckpointFile(fileName,checkpoint::MaxArchiveBytes,verifyData)
            && verifyData.size()==staged.size() && std::memcmp(verifyData.data(),staged.data(),staged.size())==0;
        if (!persisted)
        {
            checkpointStore.FailCommit(CheckpointWorldEpoch, saveId);
            Com_PrintError(CON_CHANNEL_FILES,
                "Campaign checkpoint %d failed durable read-back; the previous in-memory checkpoint was retained.\n",
                saveId);
            return false;
        }
        checkpoint::Identity identity;
        std::string identityError;
        if (!G_CampaignCheckpoint_GetIdentity(identity, identityError)
            || !WriteContinueManifest(identity, pendingSaveName))
        {
            checkpointStore.FailCommit(CheckpointWorldEpoch, saveId);
            Com_PrintError(CON_CHANNEL_FILES,
                "Campaign checkpoint %d was written but its continue-load manifest could not be committed.\n",
                saveId);
            return false;
        }
        if (!checkpointStore.Commit(CheckpointWorldEpoch, saveId))
        {
            Com_PrintError(CON_CHANNEL_FILES,
                "Campaign checkpoint %d was written but could not be committed in the active save queue.\n",
                saveId);
            return false;
        }
        committedSaveName = pendingSaveName;
        const bool notifyPlayers = !pendingSuppressCheckpointNotify;
        pendingSuppressCheckpointNotify = false;
        if (notifyPlayers)
            SV_GameSendServerCommand(-1, SV_CMD_RELIABLE, "reachedcheckpoint");
        Com_Printf(CON_CHANNEL_FILES, "Campaign checkpoint %d committed to %s/%s.\n",
            saveId, CheckpointDirectory, fileName.c_str());
        return true;
    }

    bool LoadPersistedArchive(const checkpoint::Identity &identity,
        const std::string &saveName, std::vector<uint8_t> &archive)
    {
        checkpoint::Identity loadedIdentity;
        const std::string fileName = FileNameForIdentity(identity, saveName);
        if (ReadArchiveFile(fileName, archive, loadedIdentity)
            && loadedIdentity.mapName == identity.mapName
            && loadedIdentity.contentProfile == identity.contentProfile)
            return true;

        if (saveName != "auto"
            || !ReadArchiveFile(LegacyCheckpointFile, archive, loadedIdentity))
            return false;
        return loadedIdentity.mapName == identity.mapName
            && loadedIdentity.contentProfile == identity.contentProfile;
    }

    bool RestoreArchive(std::span<const uint8_t> archive, std::string &error)
    {
        checkpoint::Identity expected;
        if (!G_CampaignCheckpoint_GetIdentity(expected, error))
            return false;

        checkpoint::Sections sections{};
        if (!checkpoint::Decode(archive, expected, sections))
        {
            error = "committed checkpoint belongs to a different map, provider, content set, or format";
            return false;
        }
        return G_CampaignCheckpoint_Restore(expected, sections, error);
    }
}

bool SV_IsCheckpointSaveSuccessful()
{
    const auto state = checkpointStore.State();
    return state == checkpoint::CaptureState::Staged
        || state == checkpoint::CaptureState::Committed;
}

bool SV_IsCheckpointRecentlyLoaded()
{
    return recentlyLoadedAt && Sys_Milliseconds() - recentlyLoadedAt < 2000u;
}

namespace svcheckpoint
{
    int32_t RequestSave(bool commitOnCapture, const char *saveName, bool suppressCheckpointNotify)
    {
        if (!checkpointSystemInitialized || sv.state != SS_GAME || !G_CampaignCheckpoint_IsSupported())
            return -1;
        std::string normalizedSaveName;
        if (!NormalizeSaveName(saveName, normalizedSaveName))
            return -3;
        const int32_t saveId = checkpointStore.Request(CheckpointWorldEpoch, checkpoint::SavePolicy::StageOnly);
        if (!saveId)
            return -2;
        autoCommitPendingCapture = commitOnCapture;
        pendingSaveName = std::move(normalizedSaveName);
        pendingSuppressCheckpointNotify = suppressCheckpointNotify;
        return saveId;
    }

    bool QueuePersistedRestoreForMap(const char *mapName, const char *saveName,
        std::string &error)
    {
        if (!checkpointSystemInitialized || !mapName || !*mapName || std::strlen(mapName) > 63)
        {
            error = "campaign load requires an initialized server and a valid map name";
            return false;
        }
        for (const unsigned char character : std::string(mapName))
            if (!std::isalnum(character) && character != '_' && character != '-')
            {
                error = "campaign load map names may contain only letters, digits, '_' and '-'";
                return false;
            }

        std::string normalizedSaveName;
        if (!NormalizeSaveName(saveName, normalizedSaveName))
        {
            error = "campaign save names may contain only letters, digits, '_' and '-' and be at most 48 characters";
            return false;
        }

        std::vector<uint8_t> loadedArchive;
        checkpoint::Identity loadedIdentity;
        if (sv.state == SS_GAME && G_CampaignCheckpoint_IsSupported())
        {
            checkpoint::Identity activeIdentity;
            std::string identityError;
            if (G_CampaignCheckpoint_GetIdentity(activeIdentity, identityError)
                && I_stricmp(activeIdentity.mapName.c_str(), mapName) == 0)
            {
                if (!LoadPersistedArchive(activeIdentity, normalizedSaveName, loadedArchive))
                {
                    error = "no committed campaign save exists for the requested map and save name";
                    return false;
                }
                loadedIdentity = activeIdentity;
            }
        }

        if (loadedArchive.empty())
        {
            static constexpr const char *Profiles[] =
            {
                "iw3-campaign-mp", "iw4-campaign-mp", "t4-campaign-mp"
            };
            for (const char *profile : Profiles)
            {
                checkpoint::Identity expected{};
                expected.mapName = mapName;
                expected.contentProfile = profile;
                if (ReadArchiveFile(FileNameForIdentity(expected, normalizedSaveName),
                        loadedArchive, loadedIdentity)
                    && I_stricmp(loadedIdentity.mapName.c_str(), mapName) == 0
                    && loadedIdentity.contentProfile == profile)
                    break;
                loadedArchive.clear();
            }
        }

        if (loadedArchive.empty())
        {
            error = "no committed campaign save exists for the requested map and save name";
            return false;
        }

        queuedRestoreArchive.swap(loadedArchive);
        queuedRestoreIdentity = std::move(loadedIdentity);
        restorePending = true;
        error.clear();
        return true;
    }

    bool QueueContinueRestore(std::string &mapName, std::string &error)
    {
        checkpoint::Identity savedIdentity;
        std::string saveName;
        if (!ReadContinueManifest(savedIdentity, saveName))
        {
            error = "no valid committed campaign continue-save manifest exists";
            return false;
        }

        if (!QueuePersistedRestoreForMap(savedIdentity.mapName.c_str(), saveName.c_str(), error))
            return false;
        if (queuedRestoreIdentity.contentProfile != savedIdentity.contentProfile)
        {
            queuedRestoreArchive.clear();
            restorePending = false;
            error = "continue-save manifest does not match its committed campaign archive";
            return false;
        }
        mapName = savedIdentity.mapName;
        return true;
    }

    bool CommitWouldBeValid(int32_t saveId)
    {
        if (!checkpointSystemInitialized || saveId <= 0)
            return false;

        const checkpoint::CaptureState state = checkpointStore.State();
        if (state == checkpoint::CaptureState::Pending)
            return saveId == checkpointStore.PendingId();
        if (state == checkpoint::CaptureState::Staged)
            return saveId == checkpointStore.StagedId();
        return false;
    }

    bool CommitPending(int32_t saveId)
    {
        if (!checkpointSystemInitialized || saveId <= 0)
            return false;
        if (checkpointStore.State() == checkpoint::CaptureState::Pending
            && saveId == checkpointStore.PendingId())
        {
            // The original script normally calls CommitSave immediately after
            // SaveGameNoCommit. Capture is deferred until the VM frame returns,
            // so record the commit intent and fulfill it after the snapshot is
            // staged instead of rejecting a valid in-frame save ID.
            autoCommitPendingCapture = true;
            return true;
        }
        if (checkpointStore.State() == checkpoint::CaptureState::Staged)
            return saveId == checkpointStore.StagedId() && PersistAndCommit(saveId);
        return false;
    }

    void RequestRestore()
    {
        if (checkpointSystemInitialized)
        {
            queuedRestoreArchive.clear();
            restorePending = true;
        }
    }
}

void SV_CheckpointProbeFrame()
{
    if (!checkpointSystemInitialized || sv.state != SS_GAME)
        return;

    const int32_t saveId = checkpointStore.PendingId();
    if (saveId)
    {
        checkpoint::Identity identity;
        CampaignCheckpointPayloads payloads;
        std::string error;
        checkpoint::Sections sections{};
        bool captured = G_CampaignCheckpoint_GetIdentity(identity, error)
            && G_CampaignCheckpoint_Capture(payloads, error);
        if (captured)
        {
            for (size_t i = 0; i < sections.size(); ++i)
            {
                if (payloads[i].empty())
                {
                    captured = false;
                    error = "campaign save subsystem returned an empty state section";
                    break;
                }
                sections[i] = { static_cast<checkpoint::Section>(i + 1), 1, payloads[i] };
            }
        }

        if (!captured || !checkpointStore.Capture(CheckpointWorldEpoch, saveId, identity, sections))
        {
            checkpointStore.FailCapture(CheckpointWorldEpoch, saveId);
            Com_PrintError(CON_CHANNEL_SERVER, "Campaign checkpoint %d capture failed: %s\n",
                saveId, error.empty() ? "archive encoding failed" : error.c_str());
        }
        else
        {
            Com_Printf(CON_CHANNEL_SERVER, "Campaign checkpoint %d staged (%u bytes).\n",
                saveId, static_cast<unsigned>(checkpointStore.StagedBytes().size()));
            if (autoCommitPendingCapture)
                PersistAndCommit(saveId);
        }
        autoCommitPendingCapture = false;
    }

    if (!restorePending)
        return;

    checkpoint::Identity activeIdentity;
    std::string error;
    if (!G_CampaignCheckpoint_GetIdentity(activeIdentity, error))
        return;

    if (!queuedRestoreArchive.empty()
        && (queuedRestoreIdentity.mapName != activeIdentity.mapName
            || queuedRestoreIdentity.contentProfile != activeIdentity.contentProfile))
        return;

    restorePending = false;

    bool restored = false;
    if (!queuedRestoreArchive.empty())
        restored = RestoreArchive(queuedRestoreArchive, error);
    else
    {
        const auto committed = checkpointStore.CommittedBytes();
        if (!committed.empty())
            restored = RestoreArchive(committed, error);
    }
    if (!restored)
    {
        std::vector<uint8_t> persisted;
        std::string saveName = committedSaveName;
        checkpoint::Identity manifestIdentity;
        std::string manifestSaveName;
        if (ReadContinueManifest(manifestIdentity, manifestSaveName)
            && manifestIdentity.mapName == activeIdentity.mapName
            && manifestIdentity.contentProfile == activeIdentity.contentProfile)
            saveName = std::move(manifestSaveName);
        if (LoadPersistedArchive(activeIdentity, saveName, persisted))
            restored = RestoreArchive(persisted, error);
    }

    if (restored)
    {
        recentlyLoadedAt = Sys_Milliseconds();
        queuedRestoreArchive.clear();
        queuedRestoreIdentity = {};
        Com_Printf(CON_CHANNEL_SERVER,
            "Campaign checkpoint restored in the active world; mission scripts and gameplay state resumed from the save image.\n");
    }
    else
    {
        Com_PrintError(CON_CHANNEL_SERVER,
            "Campaign checkpoint restore failed; no map restart or player-only teleport was substituted: %s\n",
            error.empty() ? "no committed checkpoint is available" : error.c_str());
        queuedRestoreArchive.clear();
        queuedRestoreIdentity = {};
    }
}

void SV_RegisterCheckpointProbeCommand()
{
    if (checkpointSystemInitialized)
        return;
    checkpointStore.BeginWorld(CheckpointWorldEpoch);
    checkpointSystemInitialized = true;
}
