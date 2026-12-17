#include "ui_campaign_lobby.h"

#include <client/client.h>
#include <client_mp/client_mp.h>
#include <client_mp/cl_gamepad.h>
#include <database/db_t4_oat_adapter.h>
#include <qcommon/cmd.h>
#include <qcommon/session_roster.h>
#include <ui/ui_shared.h>
#include <unified/unified_runtime_internal.h>
#include "ui_mp.h"

extern uiInfo_s uiInfoArray;

namespace
{
    constexpr char LobbyName[] = "jsg_campaign_lobby";
    constexpr int WindowVisible = 4;
    constexpr int Decoration = 0x100000;
    constexpr int Button = 1;
    constexpr int Filled = 1;

    struct Mission
    {
        const char *map;
        const char *label;
    };

    // The native Mission Select menu uses these indices as the progress thresholds.
    constexpr Mission Missions[] = {
        {"killhouse", "@MENU_SP_KILLHOUSE"}, {"cargoship", "@MENU_SP_CARGOSHIP"},
        {"coup", "@MENU_SP_COUP"}, {"blackout", "@MENU_SP_BLACKOUT"},
        {"armada", "@MENU_SP_ARMADA"}, {"bog_a", "@MENU_SP_BOG_A"},
        {"hunted", "@MENU_SP_HUNTED"}, {"ac130", "@MENU_SP_AC130"},
        {"bog_b", "@MENU_SP_BOG_B"}, {"airlift", "@MENU_SP_AIRLIFT"},
        {"aftermath", "@MENU_SP_AFTERMATH"}, {"village_assault", "@MENU_SP_VILLAGE_ASSAULT"},
        {"scoutsniper", "@MENU_SP_SCOUTSNIPER"}, {"sniperescape", "@MENU_SP_SNIPERESCAPE"},
        {"village_defend", "@MENU_SP_VILLAGE_DEFEND"}, {"ambush", "@MENU_SP_AMBUSH"},
        {"icbm", "@MENU_SP_ICBM"}, {"launchfacility_a", "@MENU_SP_LAUNCHFACILITY_A"},
        {"launchfacility_b", "@MENU_SP_LAUNCHFACILITY_B"}, {"jeepride", "@MENU_SP_JEEPRIDE"},
        {"airplane", "@MENU_SP_AIRPLANE"},
    };
    constexpr const char *DifficultyLabels[] = {"Recruit", "Regular", "Hardened", "Veteran"};

    enum Row
    {
        Title, Start, MissionSelect, Difficulty, AddCompanion, RemoveCompanion,
        BotViews, Options, Back, PartyTitle, Host, Slot2, Slot3, Slot4, Summary, RowCount
    };
    menuDef_t lobby;
    menuDef_t campaignMain;
    itemDef_s rows[RowCount];
    itemDef_s *lobbyItems[RowCount];
    itemDef_s *mainItems[512];
    itemDef_s campaignMainRows[ARRAYSIZE(mainItems)];
    cmd_function_s campaignConfigureCommand;
    int missionIndex;
    int difficultyIndex = 1;
    bool showCompanionViews;
    bool returnToLobby;
    char rosterSummary[96];
    char missionLabel[96];
    char difficultyLabel[64];
    constexpr const char *GuestLabels[] = {
        "Player 2  (Controller)", "Player 3  (Controller)", "Player 4  (Controller)"
    };
    cmd_function_s lobbyTestCommand;
    bool AddLocalHuman(int local, int requestedPad = -1);
    void Refresh();
    void Launch(bool allowMissionLockedForDiagnostics = false);
    void JoinSecondaryForTest(int local)
    {
        if (!UnifiedRuntime_IsBackgroundAutomation() || !Menus_MenuIsInStack(&uiInfoArray.uiDC, &lobby))
            return;
        AddLocalHuman(local);
        showCompanionViews = true;
        Refresh();
    }

    bool MissionAvailable(int index)
    {
        return Dvar_GetBool("mis_cheat") || Dvar_GetInt("mis_01") >= index;
    }

    bool EnsureHost()
    {
        session::SessionRoster &roster = session::GetSessionRoster();
        const session::LocalControllerId primary{0};
        session::Participant host{};
        if (roster.FindByLocalController(primary, &host))
            return host.partyRole == session::PartyRole::LocalHuman;

        session::ParticipantId id;
        if (!roster.RegisterPartyMember(session::PartyRole::LocalHuman, &id))
            return false;
        if (roster.BindLocalController(id, primary) && roster.BindView(id, session::ViewId{0})
            && roster.AssignInputDevice(session::KeyboardMouse, {}, id))
            return true;
        roster.RemoveParticipant(id);
        return false;
    }

    bool AddLocalHuman(int local, int requestedPad)
    {
        if (local < 1 || local > 3)
            return false;
        session::SessionRoster &roster = session::GetSessionRoster();
        session::Participant existing{};
        if (roster.FindByLocalController(session::LocalControllerId{local}, &existing))
            return existing.partyRole == session::PartyRole::LocalHuman;
        session::ParticipantId id;
        if (!roster.RegisterPartyMember(session::PartyRole::LocalHuman, &id))
            return false;
        if (!roster.BindLocalController(id, session::LocalControllerId{local})
            || !roster.BindView(id, session::ViewId{local})
            || (!CL_GamepadAssignAvailableTo(local, requestedPad)
                && (requestedPad >= 0 || !UnifiedRuntime_IsBackgroundAutomation())))
        {
            roster.RemoveParticipant(id);
            return false;
        }
        return true;
    }

    bool RemoveLocalHuman(int local)
    {
        if (local < 1 || local > 3)
            return false;
        session::SessionRoster &roster = session::GetSessionRoster();
        session::Participant member{};
        if (!roster.FindByLocalController(session::LocalControllerId{local}, &member)
            || member.partyRole != session::PartyRole::LocalHuman || member.hasServerSlot)
            return false;
        session::Participant host{};
        if (roster.FindByLocalController(session::LocalControllerId{0}, &host))
            roster.AssignInputDevice({0x100}, member.id, host.id);
        return roster.RemoveParticipant(member.id);
    }

    bool RemoveLastCompanion()
    {
        session::SessionRoster &roster = session::GetSessionRoster();
        for (int i = roster.ActiveCount() - 1; i >= 0; --i)
        {
            session::Participant member{};
            if (roster.GetActiveAt(i, &member) && member.partyRole == session::PartyRole::Companion
                && !member.hasServerSlot)
                return roster.RemoveParticipant(member.id);
        }
        return false;
    }

    void Refresh()
    {
        if (!MissionAvailable(missionIndex))
            missionIndex = 0;
        Com_sprintf(missionLabel, sizeof(missionLabel), "Mission: %s",
            UI_SafeTranslateString(Missions[missionIndex].label + 1));
        Com_sprintf(difficultyLabel, sizeof(difficultyLabel), "Difficulty: %s",
            DifficultyLabels[difficultyIndex]);
        rows[BotViews].text = showCompanionViews ? "Companion views: on" : "Companion views: off";
        const session::SessionRoster &roster = session::GetSessionRoster();
        const int companions = roster.PartyMemberCount(session::PartyRole::Companion);
        const int humans = roster.PartyMemberCount(session::PartyRole::LocalHuman);
        int companionsToDisplay = companions;
        for (int i = 0; i < 3; ++i)
        {
            session::Participant player{};
            const bool human = roster.FindByLocalController(session::LocalControllerId{i + 1}, &player)
                && player.partyRole == session::PartyRole::LocalHuman;
            if (human)
                rows[Slot2 + i].text = GuestLabels[i];
            else if (companionsToDisplay > 0)
            {
                rows[Slot2 + i].text = "AI Companion";
                --companionsToDisplay;
            }
            else
                rows[Slot2 + i].text = "Open slot  (Join: A)";
            rows[Slot2 + i].action = human
                ? (i == 0 ? "uiScript campaignLobby leave2 ;" : i == 1 ? "uiScript campaignLobby leave3 ;" : "uiScript campaignLobby leave4 ;")
                : (i == 0 ? "uiScript campaignLobby join2 ;" : i == 1 ? "uiScript campaignLobby join3 ;" : "uiScript campaignLobby join4 ;");
            rows[Slot2 + i].type = Button;
        }
        const int players = humans + companions;
        const int views = humans + (showCompanionViews ? companions : 0);
        Com_sprintf(rosterSummary, sizeof(rosterSummary), "%d / 4 players     %d local %s",
            players, views, views == 1 ? "view" : "views");
        rows[Host].text = "Player 1  (Host, Keyboard / Controller)";
    }

    void CreateRow(Row row, const char *name, const char *text, float x, float y, float width,
        const char *action = nullptr)
    {
        itemDef_s &item = rows[row];
        item = {};
        item.parent = &lobby;
        item.window.name = name;
        item.window.rectClient = {x, y, width, 28.0f, 0, 0};
        item.window.dynamicFlags[0] = WindowVisible;
        item.window.foreColor[0] = 0.90f;
        item.window.foreColor[1] = 0.92f;
        item.window.foreColor[2] = 0.83f;
        item.window.foreColor[3] = 1.0f;
        item.text = text;
        item.textalignx = 8.0f;
        item.textaligny = 20.0f;
        item.textscale = row == Title ? 0.44f : 0.30f;
        item.action = action;
        if (action)
        {
            item.type = Button;
            item.window.style = Filled;
            item.window.backColor[0] = 0.15f;
            item.window.backColor[1] = 0.19f;
            item.window.backColor[2] = 0.13f;
            item.window.backColor[3] = 0.90f;
        }
        else
            item.window.staticFlags = Decoration;
        lobbyItems[row] = &item;
    }

    void Open(UiContext *dc)
    {
        if (!EnsureHost())
        {
            Com_PrintWarning(CON_CHANNEL_UI, "Cannot reserve a campaign lobby host.\n");
            return;
        }
        Refresh();
        Key_SetCatcher(dc->localClientNum, KEYCATCH_UI);
        Menus_OpenByName(dc, LobbyName);
    }

    void TestLobby()
    {
        if (!UnifiedRuntime_IsBackgroundAutomation())
            return;

        UiContext *dc = &uiInfoArray.uiDC;
        menuDef_t *focused = Menu_GetFocused(dc);
        Com_Printf(CON_CHANNEL_SYSTEM, "Campaign lobby UI: started=%d catcher=%d focus=%s connected=%d.\n",
            cls.uiStarted, clientUIActives[0].keyCatchers,
            focused ? focused->window.name : "<none>", CL_GetLocalClientConnectionState(0));
        if (!I_stricmp(Cmd_Argv(1), "open"))
        {
            UI_InstallCampaignLobby(dc);
            Open(dc);
        }
        else if (!I_stricmp(Cmd_Argv(1), "add"))
        {
            UI_InstallCampaignLobby(dc);
            if (!Menus_MenuIsInStack(dc, &lobby)) Open(dc);
            Item_Action(dc, &rows[AddCompanion]);
        }
        else if (!I_stricmp(Cmd_Argv(1), "views"))
        {
            UI_InstallCampaignLobby(dc);
            if (!Menus_MenuIsInStack(dc, &lobby)) Open(dc);
            Item_Action(dc, &rows[BotViews]);
        }
        else if (!I_stricmp(Cmd_Argv(1), "launch"))
        {
            UI_InstallCampaignLobby(dc);
            if (!Menus_MenuIsInStack(dc, &lobby)) Open(dc);
            Launch();
        }
        else if (!I_stricmp(Cmd_Argv(1), "join2"))
            JoinSecondaryForTest(1);
        else if (!I_stricmp(Cmd_Argv(1), "join3"))
            JoinSecondaryForTest(2);
        else if (!I_stricmp(Cmd_Argv(1), "join4"))
            JoinSecondaryForTest(3);
        else if (!I_stricmp(Cmd_Argv(1), "add") && Menus_MenuIsInStack(dc, &lobby))
            Item_Action(dc, &rows[AddCompanion]);
        else if (!I_stricmp(Cmd_Argv(1), "views") && Menus_MenuIsInStack(dc, &lobby))
            Item_Action(dc, &rows[BotViews]);
        else if (!I_stricmp(Cmd_Argv(1), "launch") && Menus_MenuIsInStack(dc, &lobby))
            Item_Action(dc, &rows[Start]);
    }

    void Launch(bool allowMissionLockedForDiagnostics)
    {
        if ((!allowMissionLockedForDiagnostics && !MissionAvailable(missionIndex)) || !EnsureHost())
            return;
        const int companions = session::GetSessionRoster().PartyMemberCount(session::PartyRole::Companion);
        const dvar_t *skill = Dvar_RegisterInt("g_gameskill", 1, 0, 3,
            DVAR_SAVED | DVAR_SERVERINFO | DVAR_LATCH, "Campaign difficulty");
        Dvar_SetInt(const_cast<dvar_t *>(skill), difficultyIndex);
        if (!Dvar_FindVar("iw3_campaign_bot_warfare_count"))
            Dvar_RegisterInt("iw3_campaign_bot_warfare_count", 0, 0, 3, DVAR_NOFLAG,
                "Number of Bot Warfare campaign companions");
        Dvar_SetIntByName("iw3_campaign_bot_warfare_count", companions);
        const int humans = session::GetSessionRoster().PartyMemberCount(session::PartyRole::LocalHuman);
        const int views = humans + (showCompanionViews ? companions : 0);
        Dvar_SetBoolByName("iw3_campaign_splitScreen", views > 1);
        returnToLobby = true;
        Com_Printf(CON_CHANNEL_SYSTEM, "Campaign lobby launch: %s, difficulty %d, %d companions, %d views.\n",
            Missions[missionIndex].map, difficultyIndex, companions, views);
        Cbuf_AddText(0, va("coopmap %s 0 lobby\n", Missions[missionIndex].map));
    }

    void ConfigureCampaignFromGameControl()
    {
        // jsg_campaign_configure <map> <fps> <resolution> <windowed|fullscreen>
        //   <four-bit-view-mask> <human:km|human:xN|ai> x4
        if (Cmd_Argc() != 10)
        {
            Com_PrintWarning(CON_CHANNEL_UI, "Usage: jsg_campaign_configure <map> <fps> <WIDTHxHEIGHT> <windowed|fullscreen> <viewmask> <P1> <P2> <P3> <P4>.\n");
            return;
        }
        if (DB_IsIW3CampaignSession())
        {
            Com_PrintWarning(CON_CHANNEL_UI, "Campaign configuration must run before loading a campaign mission.\n");
            return;
        }

        int requestedMission = -1;
        for (int i = 0; i < ARRAYSIZE(Missions); ++i)
            if (!I_stricmp(Cmd_Argv(1), Missions[i].map)) requestedMission = i;
        int fps = atoi(Cmd_Argv(2));
        int width = 0, height = 0;
        char trailing = 0;
        // Game Control's bounded diagnostics launch may select its explicit
        // requested campaign map without changing the retail mission-progress
        // gates used by the in-game mission menu. This command still accepts
        // only maps from the supported campaign mission table above.
        if (requestedMission < 0 || fps < 30 || fps > 360
            || sscanf(Cmd_Argv(3), "%dx%d%c", &width, &height, &trailing) != 2
            || width < 640 || height < 480 || width > 7680 || height > 4320
            || (I_stricmp(Cmd_Argv(4), "windowed") && I_stricmp(Cmd_Argv(4), "fullscreen"))
            || strlen(Cmd_Argv(5)) != 4)
        {
            Com_PrintWarning(CON_CHANNEL_UI, "Campaign configuration rejected: invalid map, display setting, FPS cap, or viewport mask.\n");
            return;
        }

        int viewCount = 0;
        int controllerForSlot[4] = {-1, -1, -1, -1};
        bool companionForSlot[4] = {};
        bool emptySlot[4] = {};
        for (int slot = 0; slot < 4; ++slot)
        {
            const char *assignment = Cmd_Argv(6 + slot);
            if (Cmd_Argv(5)[slot] == '1') ++viewCount;
            else if (Cmd_Argv(5)[slot] != '0')
            {
                Com_PrintWarning(CON_CHANNEL_UI, "Campaign configuration rejected: viewport mask must contain four 0/1 digits.\n");
                return;
            }
            if (!I_stricmp(assignment, "ai")) companionForSlot[slot] = true;
            else if (slot > 0 && !I_stricmp(assignment, "empty"))
            {
                if (Cmd_Argv(5)[slot] != '0')
                {
                    Com_PrintWarning(CON_CHANNEL_UI, "Campaign configuration rejected: empty slots cannot own a viewport.\n");
                    return;
                }
                emptySlot[slot] = true;
            }
            else if (!strncmp(assignment, "human:", 6))
            {
                const char *device = assignment + 6;
                if (slot == 0 && !I_stricmp(device, "km")) controllerForSlot[slot] = -2;
                else if (slot > 0 && device[0] == 'x' && device[1] >= '0' && device[1] <= '3' && !device[2])
                    controllerForSlot[slot] = device[1] - '0';
                else
                {
                    Com_PrintWarning(CON_CHANNEL_UI, "Campaign configuration rejected: P1 requires km; secondary humans require x0-x3.\n");
                    return;
                }
            }
            else
            {
                Com_PrintWarning(CON_CHANNEL_UI, "Campaign configuration rejected: each slot must be human:<device> or ai.\n");
                return;
            }
        }
        if (controllerForSlot[0] != -2 || Cmd_Argv(5)[0] != '1'
            || viewCount < 1 || viewCount > 4)
        {
            Com_PrintWarning(CON_CHANNEL_UI, "Campaign configuration rejected: P1 keyboard/mouse and a supported viewport layout are required.\n");
            return;
        }
        for (int a = 1; a < 4; ++a)
            for (int b = a + 1; b < 4; ++b)
                if (controllerForSlot[a] >= 0 && controllerForSlot[a] == controllerForSlot[b])
                {
                    Com_PrintWarning(CON_CHANNEL_UI, "Campaign configuration rejected: a physical controller cannot belong to two participants.\n");
                    return;
                }
        int humanCount = 0, companionCount = 0;
        bool allCompanionViews = true, noCompanionViews = true;
        for (int slot = 0; slot < 4; ++slot)
        {
            if (emptySlot[slot])
                continue;
            if (companionForSlot[slot])
            {
                ++companionCount;
                allCompanionViews &= Cmd_Argv(5)[slot] == '1';
                noCompanionViews &= Cmd_Argv(5)[slot] == '0';
            }
            else
            {
                ++humanCount;
                if (Cmd_Argv(5)[slot] != '1')
                {
                    Com_PrintWarning(CON_CHANNEL_UI, "Campaign configuration rejected: each human must have an enabled viewport.\n");
                    return;
                }
            }
        }
        if (companionCount && !allCompanionViews && !noCompanionViews)
        {
            Com_PrintWarning(CON_CHANNEL_UI, "Campaign configuration rejected: companion viewports are enabled as a group by this renderer.\n");
            return;
        }

        UiContext *dc = &uiInfoArray.uiDC;
        UI_InstallCampaignLobby(dc);
        if (!EnsureHost())
        {
            Com_PrintWarning(CON_CHANNEL_UI, "Campaign F.N.G. setup could not reserve Player 1.\n");
            return;
        }

        session::SessionRoster &roster = session::GetSessionRoster();
        for (int local = 1; local < 4; ++local)
        {
            session::Participant member{};
            if (roster.FindByLocalController(session::LocalControllerId{local}, &member)
                && !RemoveLocalHuman(local))
            {
                Com_PrintWarning(CON_CHANNEL_UI, "Campaign F.N.G. setup found a connected secondary human.\n");
                return;
            }
        }
        for (int i = roster.ActiveCount() - 1; i >= 0; --i)
        {
            session::Participant member{};
            if (roster.GetActiveAt(i, &member) && member.partyRole == session::PartyRole::Companion
                && !member.hasServerSlot)
                roster.RemoveParticipant(member.id);
        }

        session::Participant host{};
        if (!roster.FindByLocalController(session::LocalControllerId{0}, &host))
        {
            Com_PrintWarning(CON_CHANNEL_UI, "Campaign F.N.G. setup could not find Player 1.\n");
            return;
        }
        const session::ParticipantId keyboardOwner = roster.GetInputDeviceOwner(session::KeyboardMouse);
        if (keyboardOwner != host.id
            && !roster.AssignInputDevice(session::KeyboardMouse, keyboardOwner, host.id))
        {
            Com_PrintWarning(CON_CHANNEL_UI, "Campaign F.N.G. setup could not assign keyboard and mouse to Player 1.\n");
            return;
        }
        for (int pad = 0; pad < 4; ++pad)
        {
            const session::InputDeviceId device{static_cast<uint32_t>(2 + pad)};
            if (roster.GetInputDeviceOwner(device) == host.id)
                roster.AssignInputDevice(device, host.id, {});
        }

        for (int slot = 1; slot < 4; ++slot)
        {
            if (emptySlot[slot])
                continue;
            if (companionForSlot[slot])
            {
                session::ParticipantId companion;
                if (!roster.RegisterPartyMember(session::PartyRole::Companion, &companion))
                {
                    Com_PrintWarning(CON_CHANNEL_UI, "Campaign configuration could not reserve companion slots.\n");
                    return;
                }
            }
            else if (!AddLocalHuman(slot, controllerForSlot[slot]))
            {
                Com_PrintWarning(CON_CHANNEL_UI, "Campaign configuration could not assign a requested connected controller.\n");
                return;
            }
        }

        missionIndex = requestedMission;
        difficultyIndex = 1;
        showCompanionViews = viewCount > roster.PartyMemberCount(session::PartyRole::LocalHuman);
        const session::ParticipantId mouseOwner = roster.GetInputDeviceOwner(session::KeyboardMouse);
        bool devicesCorrect = mouseOwner == host.id;
        for (int slot = 1; slot < 4; ++slot)
        {
            if (companionForSlot[slot] || emptySlot[slot]) continue;
            session::Participant human{};
            devicesCorrect &= roster.FindByLocalController(session::LocalControllerId{slot}, &human)
                && roster.GetInputDeviceOwner(session::InputDeviceId{static_cast<uint32_t>(2 + controllerForSlot[slot])}) == human.id;
        }
        if (!devicesCorrect || roster.PartyMemberCount(session::PartyRole::LocalHuman) != humanCount
            || roster.PartyMemberCount(session::PartyRole::Companion) != companionCount
            || roster.PartyMemberCount() != humanCount + companionCount)
        {
            Com_PrintWarning(CON_CHANNEL_UI, "Campaign configuration could not verify its participant and input assignments.\n");
            return;
        }
        if (!Dvar_FindVar("iw3_campaign_bot_warfare_count"))
            Dvar_RegisterInt("iw3_campaign_bot_warfare_count", 0, 0, 3, DVAR_NOFLAG,
                "Number of Bot Warfare campaign companions");
        Dvar_SetIntByName("iw3_campaign_bot_warfare_count", roster.PartyMemberCount(session::PartyRole::Companion));
        if (!Dvar_FindVar("iw3_campaign_expected_humans"))
            Dvar_RegisterInt("iw3_campaign_expected_humans", 1, 1, 4, DVAR_NOFLAG,
                "Number of configured human campaign participants");
        Dvar_SetIntByName("iw3_campaign_expected_humans", humanCount);
        Dvar_SetBoolByName("iw3_campaign_splitScreen", viewCount > 1);
        Dvar_SetIntByName("com_maxfps", fps);
        if (!Dvar_FindVar("iw3_campaign_fng_quick_training"))
            Dvar_RegisterBool("iw3_campaign_fng_quick_training", false, DVAR_NOFLAG,
                "Development-only Killhouse training shortcut; preserves physical weapon pickups and melee.");
        Dvar_SetBoolByName("iw3_campaign_fng_quick_training", !I_stricmp(Cmd_Argv(1), "killhouse"));
        Dvar_SetBoolByName("cg_thirdPerson", false);
        Dvar_SetBoolByName("iw3_campaign_thirdPerson", false);
        Dvar_SetBoolByName("iw3_inputDiagnostics", false);
        Dvar_SetBoolByName("iw3_campaign_splitScreenDiagnostics", false);
        Dvar_SetIntByName("cg_drawFPS", 0);
        Dvar_SetBoolByName("cg_drawFPSLabels", false);
        Dvar_SetBoolByName("cg_drawVersion", false);
        Dvar_SetBoolByName("cg_drawPerformanceWarnings", false);
        Dvar_SetIntByName("debugOverlay", 0);
        Dvar_SetBoolByName("con_minicon", false);
        Dvar_SetBoolByName("cg_drawScriptUsage", false);
        Dvar_SetBoolByName("cg_drawSnapshot", false);
        Dvar_SetBoolByName("phys_drawDebugInfo", false);
        Dvar_SetBoolByName("xanim_debug", false);
        Dvar_SetBoolByName("anim_debugSpeeds", false);
        Dvar_SetBoolByName("r_fullscreen", !I_stricmp(Cmd_Argv(4), "fullscreen"));
        Dvar_SetStringByName("r_customMode", Cmd_Argv(3));
        if (!I_stricmp(Cmd_Argv(4), "fullscreen"))
        {
            const dvar_s *mode = Dvar_FindVar("r_mode");
            if (mode && mode->type == DVAR_TYPE_ENUM && mode->domain.enumeration.strings)
            {
                for (int index = 0; index < mode->domain.enumeration.stringCount; ++index)
                {
                    if (!I_stricmp(mode->domain.enumeration.strings[index], Cmd_Argv(3)))
                    {
                        Dvar_SetIntByName("r_mode", index);
                        break;
                    }
                }
            }
        }

        Com_Printf(CON_CHANNEL_SYSTEM, "Campaign roster configured: humans=%d companions=%d enabledViews=%d fps=%d resolution=%s.\n",
            humanCount, companionCount, viewCount, fps, Cmd_Argv(3));
        Launch(true);
    }
}

bool UI_CampaignLobbyJoinFromPad(int padIndex)
{
    UiContext *dc = &uiInfoArray.uiDC;
    if (Menu_GetFocused(dc) != &lobby || !EnsureHost())
        return false;

    const auto &roster = session::GetSessionRoster();
    for (int local = 1; local < 4; ++local)
    {
        session::Participant member{};
        if (roster.FindByLocalController(session::LocalControllerId{local}, &member))
            continue;
        if (!AddLocalHuman(local, padIndex))
            return false;
        Refresh();
        return true;
    }
    return false;
}

void UI_OpenCampaignLobbyFromConsole()
{
    if (!UnifiedRuntime_IsBackgroundAutomation())
        return;
    UI_InstallCampaignLobby(&uiInfoArray.uiDC);
    Open(&uiInfoArray.uiDC);
}

void UI_InstallCampaignLobby(UiContext *dc)
{
    if (dc->menuCount >= static_cast<int>(ARRAYSIZE(dc->Menus)))
        return;
    if (Cmd_FindCommand("jsg_campaign_configure") != &campaignConfigureCommand)
        Cmd_AddCommandInternal("jsg_campaign_configure", ConfigureCampaignFromGameControl, &campaignConfigureCommand);
    if (Menus_FindByName(dc, LobbyName))
        return;

    lobby = {};
    lobby.window.name = LobbyName;
    lobby.window.rect = {0, 0, 640, 480, 0, 0};
    lobby.window.style = Filled;
    lobby.window.backColor[0] = 0.055f;
    lobby.window.backColor[1] = 0.073f;
    lobby.window.backColor[2] = 0.048f;
    lobby.window.backColor[3] = 0.97f;
    lobby.focusColor[0] = 1.0f;
    lobby.focusColor[1] = 0.93f;
    lobby.focusColor[2] = 0.59f;
    lobby.focusColor[3] = 1.0f;
    lobby.fullScreen = 1;
    lobby.itemCount = RowCount;
    lobby.items = lobbyItems;
    lobby.cursorItem[0] = -1;
    lobby.onOpen = "setfocus start ;";
    lobby.onESC = "close self ;";
    CreateRow(Title, "campaign_title", "CAMPAIGN", 40, 58, 280);
    CreateRow(Start, "start", "Start Game", 40, 112, 260, "play mouse_click ; uiScript campaignLobby launch ;");
    CreateRow(MissionSelect, "mission", missionLabel, 40, 150, 260, "play mouse_click ; uiScript campaignLobby mission ;");
    CreateRow(Difficulty, "difficulty", difficultyLabel, 40, 186, 260, "play mouse_click ; uiScript campaignLobby difficulty ;");
    CreateRow(AddCompanion, "add_companion", "Add AI Companion", 40, 222, 260, "uiScript campaignLobby add ;");
    CreateRow(RemoveCompanion, "remove_companion", "Remove AI Companion", 40, 258, 260, "uiScript campaignLobby remove ;");
    CreateRow(BotViews, "companion_views", "", 40, 294, 260, "uiScript campaignLobby views ;");
    CreateRow(Options, "options", "Options", 40, 330, 260, "open main_options ;");
    CreateRow(Back, "back", "Back", 40, 366, 260, "close self ;");
    CreateRow(PartyTitle, "party_title", "PRIVATE PARTY", 355, 112, 230);
    CreateRow(Host, "host", "Player 1  (Host)", 355, 150, 230);
    CreateRow(Slot2, "slot2", "", 355, 186, 230, "uiScript campaignLobby join2 ;");
    CreateRow(Slot3, "slot3", "", 355, 222, 230, "uiScript campaignLobby join3 ;");
    CreateRow(Slot4, "slot4", "", 355, 258, 230, "uiScript campaignLobby join4 ;");
    CreateRow(Summary, "summary", rosterSummary, 355, 312, 250);
    Refresh();
    Menu_UpdatePosition(dc->localClientNum, &lobby);
    // This process-owned menu has the same lifetime as the UI context's resident menu pointers.
    dc->Menus[dc->menuCount++] = &lobby;
    if (UnifiedRuntime_IsBackgroundAutomation() && Cmd_FindCommand("jsg_lobby") != &lobbyTestCommand)
        Cmd_AddCommandInternal("jsg_lobby", TestLobby, &lobbyTestCommand);

    if (!DB_T4OatFrontendLoaded())
    {
        for (int i = 0; i < dc->menuCount; ++i)
        {
            menuDef_t *main = dc->Menus[i];
            if (!main || !main->window.name || I_stricmp(main->window.name, "main_text")
                || main->itemCount > ARRAYSIZE(mainItems))
                continue;
            for (int j = 0; j < main->itemCount; ++j)
            {
                const itemDef_s *item = main->items[j];
                if (item && item->action && strstr(item->action, "single_popmenu"))
                {
                    campaignMain = *main;
                    for (int k = 0; k < main->itemCount; ++k)
                    {
                        mainItems[k] = nullptr;
                        if (main->items[k])
                        {
                            campaignMainRows[k] = *main->items[k];
                            campaignMainRows[k].parent = &campaignMain;
                            mainItems[k] = &campaignMainRows[k];
                        }
                    }
                    itemDef_s &campaignEntry = campaignMainRows[j];
                    campaignEntry.text = "CAMPAIGN";
                    campaignEntry.action = "uiScript campaignLobby open ;";
                    campaignEntry.onAccept = nullptr;
                    campaignMain.items = mainItems;
                    dc->Menus[i] = &campaignMain;
                    return;
                }
            }
        }
    }

    // The stock T4 frontend is an optional overlay and can replace the CoD4
    // frontend during runtime initialization. Preserve a direct campaign
    // entry for the unified MP-hosted CoD4 campaign in both UI environments.
    cmd_function_s *command = Cmd_FindCommand("jsg_lobby");
    if (command && command->function != TestLobby)
        Cmd_RemoveCommand("jsg_lobby");
    if (Cmd_FindCommand("jsg_lobby") != &lobbyTestCommand)
        Cmd_AddCommandInternal("jsg_lobby", TestLobby, &lobbyTestCommand);
}

void UI_RunCampaignLobbyAction(UiContext *dc, const char **args)
{
    char action[64];
    if (!String_Parse(args, action, sizeof(action)))
        return;
    if (!I_stricmp(action, "open"))
        Open(dc);
    else if (!Menus_MenuIsInStack(dc, &lobby))
        return;
    else if (!I_stricmp(action, "launch"))
        Launch();
    else if (!I_stricmp(action, "mission"))
        missionIndex = missionIndex + 1 < ARRAYSIZE(Missions) && MissionAvailable(missionIndex + 1) ? missionIndex + 1 : 0;
    else if (!I_stricmp(action, "difficulty"))
        difficultyIndex = (difficultyIndex + 1) % ARRAYSIZE(DifficultyLabels);
    else if (!I_stricmp(action, "join2"))
    {
        AddLocalHuman(1);
        showCompanionViews = true;
    }
    else if (!I_stricmp(action, "join3"))
    {
        AddLocalHuman(2);
        showCompanionViews = true;
    }
    else if (!I_stricmp(action, "join4"))
    {
        AddLocalHuman(3);
        showCompanionViews = true;
    }
    else if (!I_stricmp(action, "leave2"))
        RemoveLocalHuman(1);
    else if (!I_stricmp(action, "leave3"))
        RemoveLocalHuman(2);
    else if (!I_stricmp(action, "leave4"))
        RemoveLocalHuman(3);
    else if (!I_stricmp(action, "add") && EnsureHost())
    {
        session::ParticipantId companion;
        session::GetSessionRoster().RegisterPartyMember(session::PartyRole::Companion, &companion);
    }
    else if (!I_stricmp(action, "remove"))
        RemoveLastCompanion();
    else if (!I_stricmp(action, "views"))
        showCompanionViews = !showCompanionViews;
    Refresh();
}

void UI_RestoreCampaignLobby()
{
    UiContext *dc = &uiInfoArray.uiDC;
    UI_InstallCampaignLobby(dc);
    returnToLobby = true;
    if (returnToLobby && Menus_FindByName(dc, LobbyName))
    {
        returnToLobby = false;
        session::GetSessionRoster().SetPartyAdmissionsEnabled(false);
        Open(dc);
    }
}
