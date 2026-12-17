#pragma once

#ifndef KISAK_MP
#error This file requires the unified MP campaign runtime
#endif

#include <server_mp/checkpoint_archive.h>

#include <array>
#include <string>
#include <vector>

bool G_CampaignCheckpoint_IsSupported();
bool G_CampaignCheckpoint_GetIdentity(checkpoint::Identity &identity, std::string &error);
using CampaignCheckpointPayloads = std::array<std::vector<uint8_t>, checkpoint::SectionCount>;
bool G_CampaignCheckpoint_Capture(CampaignCheckpointPayloads &payloads, std::string &error);
bool G_CampaignCheckpoint_Restore(const checkpoint::Identity &identity,
    const checkpoint::Sections &sections, std::string &error);
bool G_CampaignCheckpoint_CaptureProviderRuntime(std::vector<uint8_t> &bytes, std::string &error);
bool G_CampaignCheckpoint_RestoreProviderRuntime(std::span<const uint8_t> bytes, std::string &error);
