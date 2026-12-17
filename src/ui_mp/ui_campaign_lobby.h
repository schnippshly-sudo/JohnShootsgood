#pragma once

struct UiContext;

void UI_InstallCampaignLobby(UiContext *dc);
void UI_RunCampaignLobbyAction(UiContext *dc, const char **args);
void UI_RestoreCampaignLobby();
bool UI_CampaignLobbyJoinFromPad(int padIndex);
void UI_OpenCampaignLobbyFromConsole();
