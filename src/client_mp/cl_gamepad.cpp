#include "cl_gamepad.h"

#include <client/client.h>
#include <client_mp/client_mp.h>
#include <cgame/cg_local.h>
#include <database/db_t4_oat_adapter.h>
#include <qcommon/cmd.h>
#include <qcommon/session_roster.h>
#include <ui_mp/ui_mp.h>
#include <ui_mp/ui_campaign_lobby.h>
#include <unified/unified_runtime_internal.h>
#include <win32/win_local.h>
#include <Xinput.h>
#include <algorithm>
#include <cmath>

namespace
{
    using GetState = DWORD (WINAPI *)(DWORD, XINPUT_STATE *);

    GetState FindGetState()
    {
        HMODULE module = LoadLibraryExW(L"xinput1_4.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (!module)
            module = LoadLibraryExW(L"xinput9_1_0.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        return module ? reinterpret_cast<GetState>(GetProcAddress(module, "XInputGetState")) : nullptr;
    }

    struct MenuInput
    {
        DWORD user = XUSER_MAX_COUNT;
        WORD buttons = 0;
        int direction = 0;
        unsigned nextRepeat = 0;
        bool armed = false;
    };

    MenuInput input;
    bool joinArmed[XUSER_MAX_COUNT]{};
    const dvar_t *stickDeadzone;
    const dvar_t *lookSensitivity;
    const dvar_t *adsSensitivity;
    const dvar_t *invertPitch;
    const dvar_t *tacticalLayout;
    struct GameplayPad
    {
        bool armed;
        WORD buttons;
        int stanceHoldStart;
        bool stanceHeld;
    };
    GameplayPad gameplayPads[CLIENT_OBSERVER_CONTEXT_COUNT]{};
    struct TestPad
    {
        XINPUT_GAMEPAD state;
        bool connected;
        unsigned updatedAt;
    };
    TestPad testPads[XUSER_MAX_COUNT]{};
    cmd_function_s testPadCommand;

    void SetTestPad()
    {
        if (!UnifiedRuntime_IsBackgroundAutomation())
            return;
        const bool indexed = Cmd_Argc() == 9 || Cmd_Argc() == 3;
        const int index = indexed ? atoi(Cmd_Argv(1)) : 0;
        if (index < 0 || index >= XUSER_MAX_COUNT)
            return;
        auto &pad = testPads[index];
        const int first = indexed ? 2 : 1;
        if (Cmd_Argc() == first + 1 && !I_stricmp(Cmd_Argv(first), "disconnect"))
        {
            pad.connected = false;
            return;
        }
        if (Cmd_Argc() != first + 7)
        {
            Com_Printf(CON_CHANNEL_CLIENT, "Usage: jsg_testpad [index] <buttons> <LX> <LY> <RX> <RY> <LT> <RT> or jsg_testpad [index] disconnect\n");
            return;
        }

        pad.state.wButtons = static_cast<WORD>(std::clamp(atoi(Cmd_Argv(first)), 0, 65535));
        pad.state.sThumbLX = static_cast<SHORT>(std::clamp(atoi(Cmd_Argv(first + 1)), -32768, 32767));
        pad.state.sThumbLY = static_cast<SHORT>(std::clamp(atoi(Cmd_Argv(first + 2)), -32768, 32767));
        pad.state.sThumbRX = static_cast<SHORT>(std::clamp(atoi(Cmd_Argv(first + 3)), -32768, 32767));
        pad.state.sThumbRY = static_cast<SHORT>(std::clamp(atoi(Cmd_Argv(first + 4)), -32768, 32767));
        pad.state.bLeftTrigger = static_cast<BYTE>(std::clamp(atoi(Cmd_Argv(first + 5)), 0, 255));
        pad.state.bRightTrigger = static_cast<BYTE>(std::clamp(atoi(Cmd_Argv(first + 6)), 0, 255));
        pad.updatedAt = Sys_Milliseconds();
        pad.connected = true;
        Com_Printf(CON_CHANNEL_CLIENT, "Simulated pad %d updated: LX=%d LY=%d RX=%d RY=%d.\n",
            index, pad.state.sThumbLX, pad.state.sThumbLY, pad.state.sThumbRX, pad.state.sThumbRY);
    }

    bool ReadPad(DWORD user, XINPUT_STATE &state)
    {
        if (UnifiedRuntime_IsBackgroundAutomation())
        {
            // A short lease prevents a stopped test from leaving an action held.
            const auto &pad = testPads[user];
            state.Gamepad = {};
            if (pad.connected && static_cast<unsigned>(Sys_Milliseconds()) - pad.updatedAt < 300)
                state.Gamepad = pad.state;
            return pad.connected;
        }
        static const GetState getState = FindGetState();
        return getState && g_wv.activeApp && getState(user, &state) == ERROR_SUCCESS;
    }

    bool ReadPrimaryPad(XINPUT_STATE &state)
    {
        if (input.user != XUSER_MAX_COUNT)
            return ReadPad(input.user, state);
        for (DWORD user = 0; user < XUSER_MAX_COUNT; ++user)
        {
            if (ReadPad(user, state))
            {
                input.user = user;
                return true;
            }
        }
        return false;
    }

    session::InputDeviceId PadId(DWORD user)
    {
        return user < XUSER_MAX_COUNT
            ? session::InputDeviceId{(UnifiedRuntime_IsBackgroundAutomation() ? 0x100u : 2u) + user}
            : session::InputDeviceId{};
    }

    void AssignDefaultPad()
    {
        session::SessionRoster &roster = session::GetSessionRoster();
        session::Participant host{};
        const session::InputDeviceId device = PadId(input.user);
        if (device && !roster.GetInputDeviceOwner(device)
            && roster.FindByLocalController(session::LocalControllerId{0}, &host)
            && host.partyRole == session::PartyRole::LocalHuman)
            roster.AssignInputDevice(device, {}, host.id);
    }

    bool ReadGameplayPad(int localClientNum, XINPUT_STATE &state)
    {
        session::SessionRoster &roster = session::GetSessionRoster();
        if (!roster.PartyAdmissionsEnabled())
            return localClientNum == 0 && ReadPrimaryPad(state);
        session::Participant player{};
        const int serverSlot = CL_GetLocalClientGlobals(localClientNum)->snap.ps.clientNum;
        if (!roster.FindByServerSlot(session::ServerSlotId{serverSlot}, &player))
            return false;
        XINPUT_STATE primaryState{};
        if (ReadPrimaryPad(primaryState))
        {
            AssignDefaultPad();
            if (player.id == roster.GetInputDeviceOwner(PadId(input.user)))
            {
                state = primaryState;
                return true;
            }
        }
        for (DWORD user = 0; user < XUSER_MAX_COUNT; ++user)
        {
            if (user != input.user && player.id == roster.GetInputDeviceOwner(PadId(user))
                && ReadPad(user, state))
                return true;
        }
        return false;
    }

    void ShapeStick(SHORT rawX, SHORT rawY, float &x, float &y)
    {
        x = rawX / 32768.0f;
        y = rawY / 32768.0f;
        const float length = std::sqrt(x * x + y * y);
        const float deadzone = stickDeadzone->current.value;
        if (length <= deadzone)
        {
            x = y = 0;
            return;
        }
        const float scale = ((std::min)(length, 1.0f) - deadzone) / ((1.0f - deadzone) * length);
        x *= scale;
        y *= scale;
    }

    int MenuDirection(const XINPUT_GAMEPAD &pad)
    {
        if (pad.wButtons & XINPUT_GAMEPAD_DPAD_UP) return K_UPARROW;
        if (pad.wButtons & XINPUT_GAMEPAD_DPAD_DOWN) return K_DOWNARROW;
        if (pad.wButtons & XINPUT_GAMEPAD_DPAD_LEFT) return K_LEFTARROW;
        if (pad.wButtons & XINPUT_GAMEPAD_DPAD_RIGHT) return K_RIGHTARROW;
        constexpr int threshold = 18000;
        if (abs(pad.sThumbLY) >= abs(pad.sThumbLX))
        {
            if (pad.sThumbLY > threshold) return K_UPARROW;
            if (pad.sThumbLY < -threshold) return K_DOWNARROW;
        }
        else
        {
            if (pad.sThumbLX > threshold) return K_RIGHTARROW;
            if (pad.sThumbLX < -threshold) return K_LEFTARROW;
        }
        return 0;
    }

    void SendMenuKey(int localClientNum, int key)
    {
        UI_KeyEvent(localClientNum, key, 1);
        if (Key_IsCatcherActive(localClientNum, KEYCATCH_UI))
            UI_KeyEvent(localClientNum, key, 0);
    }
}

void CL_InitGamepad()
{
    stickDeadzone = Dvar_RegisterFloat("gpad_deadzone", 0.20f, 0.0f, 0.85f, DVAR_ARCHIVE, "Radial stick deadzone");
    lookSensitivity = Dvar_RegisterFloat("gpad_sensitivity", 1.0f, 0.1f, 5.0f, DVAR_ARCHIVE, "Controller look sensitivity");
    adsSensitivity = Dvar_RegisterFloat("gpad_adsSensitivity", 0.65f, 0.1f, 2.0f, DVAR_ARCHIVE, "Controller ADS look multiplier");
    invertPitch = Dvar_RegisterBool("gpad_invertPitch", false, DVAR_ARCHIVE, "Invert controller vertical look");
    tacticalLayout = Dvar_RegisterBool("gpad_tactical", false, DVAR_ARCHIVE, "Swap melee and stance controls");
    if (UnifiedRuntime_IsBackgroundAutomation() && Cmd_FindCommand("jsg_testpad") != &testPadCommand)
        Cmd_AddCommandInternal("jsg_testpad", SetTestPad, &testPadCommand);
}

void CL_GamepadFrontendFrame()
{
    const connstate_t connection = CL_GetLocalClientConnectionState(0);
    const bool startupMovie = connection == CA_LOGO || connection == CA_CINEMATIC;
    const bool campaignPause = connection == CA_ACTIVE && DB_IsIW3CampaignSession()
        && UI_CampaignPauseOwner() >= 0;
    const int menuClientNum = campaignPause ? UI_CampaignPauseOwner() : 0;
    if ((!startupMovie && !Key_IsCatcherActive(menuClientNum, KEYCATCH_UI))
        || Key_IsCatcherActive(menuClientNum, KEYCATCH_CONSOLE))
    {
        input.armed = false;
        for (bool &armed : joinArmed)
            armed = false;
        return;
    }

    XINPUT_STATE state{};
    if (campaignPause ? !ReadGameplayPad(UI_CampaignPauseOwner(), state) : !ReadPrimaryPad(state))
    {
        input.armed = false;
        return;
    }
    AssignDefaultPad();
    const auto &roster = session::GetSessionRoster();
    for (DWORD user = 0; !campaignPause && user < XUSER_MAX_COUNT; ++user)
    {
        if (user == input.user)
            continue;
        XINPUT_STATE guestState{};
        if (!ReadPad(user, guestState) || roster.GetInputDeviceOwner(PadId(user)))
        {
            joinArmed[user] = false;
            continue;
        }
        const bool joinPressed = (guestState.Gamepad.wButtons & XINPUT_GAMEPAD_A) != 0;
        if (joinPressed && joinArmed[user])
            UI_CampaignLobbyJoinFromPad(static_cast<int>(user));
        joinArmed[user] = !joinPressed;
    }
    const int direction = MenuDirection(state.Gamepad);
    const WORD buttons = state.Gamepad.wButtons & (XINPUT_GAMEPAD_A | XINPUT_GAMEPAD_B | XINPUT_GAMEPAD_START);
    if (!input.armed)
    {
        input.armed = !buttons && !direction;
        input.buttons = 0;
        input.direction = 0;
        return;
    }

    const WORD pressed = buttons & ~input.buttons;
    input.buttons = buttons;
    if (startupMovie)
    {
        if (pressed)
        {
            input.armed = false;
            CL_StopLogoOrCinematic(0);
        }
        return;
    }
    const unsigned now = Sys_Milliseconds();
    const bool changed = direction != input.direction;
    input.direction = direction;
    if (pressed & (XINPUT_GAMEPAD_B | XINPUT_GAMEPAD_START))
        SendMenuKey(menuClientNum, K_ESCAPE);
    else if (pressed & XINPUT_GAMEPAD_A)
        SendMenuKey(menuClientNum, K_ENTER);
    else if (direction && (changed || static_cast<int>(now - input.nextRepeat) >= 0))
    {
        input.nextRepeat = now + (changed ? 300 : 100);
        SendMenuKey(menuClientNum, direction);
    }
    if (pressed)
        input.nextRepeat = now + 300;
}

void CL_GamepadMove(int localClientNum, usercmd_s *cmd)
{
    if (localClientNum != 0 && !CL_IsCampaignLocalHuman(localClientNum))
        return;

    GameplayPad &gameplay = gameplayPads[localClientNum];
    XINPUT_STATE state{};
    if (!stickDeadzone || !DB_IsIW3CampaignSession() || CL_GetLocalClientConnectionState(localClientNum) != CA_ACTIVE
        || Key_IsCatcherActive(0, -1) || !ReadGameplayPad(localClientNum, state))
    {
        gameplay = {};
        return;
    }
    const XINPUT_GAMEPAD &pad = state.Gamepad;
    float moveX, moveY, lookX, lookY;
    ShapeStick(pad.sThumbLX, pad.sThumbLY, moveX, moveY);
    ShapeStick(pad.sThumbRX, pad.sThumbRY, lookX, lookY);
    const bool ads = pad.bLeftTrigger >= XINPUT_GAMEPAD_TRIGGER_THRESHOLD;
    const bool fire = pad.bRightTrigger >= XINPUT_GAMEPAD_TRIGGER_THRESHOLD;
    if (!gameplay.armed)
    {
        gameplay.armed = !pad.wButtons && !ads && !fire && !moveX && !moveY && !lookX && !lookY;
        gameplay.buttons = 0;
        return;
    }

    const WORD pressed = pad.wButtons & ~gameplay.buttons;
    gameplay.buttons = pad.wButtons;
    if (pressed & XINPUT_GAMEPAD_START)
    {
        gameplay = {};
        UI_OpenCampaignPause(localClientNum);
        return;
    }

    clientActive_t *client = CL_GetLocalClientGlobals(localClientNum);
    if (client->snap.ps.pm_flags & PMF_FROZEN)
    {
        gameplay.stanceHeld = false;
        return;
    }

    cmd->rightmove = static_cast<signed char>(std::clamp(static_cast<int>(cmd->rightmove + moveX * 127.0f), -127, 127));
    cmd->forwardmove = static_cast<signed char>(std::clamp(static_cast<int>(cmd->forwardmove + moveY * 127.0f), -127, 127));
    const float rate = 180.0f * lookSensitivity->current.value * ((ads || (cmd->buttons & BUTTON_ADS)) ? adsSensitivity->current.value : 1.0f);
    const float seconds = std::clamp(cls.frametime, 0, 100) * 0.001f;
    float yawRate = lookX * rate;
    float pitchRate = lookY * rate;
    if (client->cgameMaxYawSpeed > 0.0f)
        yawRate = std::clamp(yawRate, -client->cgameMaxYawSpeed, client->cgameMaxYawSpeed);
    if (client->cgameMaxPitchSpeed > 0.0f)
        pitchRate = std::clamp(pitchRate, -client->cgameMaxPitchSpeed, client->cgameMaxPitchSpeed);
    client->viewangles[1] -= yawRate * seconds;
    client->viewangles[0] += pitchRate * seconds * (invertPitch->current.enabled ? 1.0f : -1.0f);

    if (fire) cmd->buttons |= BUTTON_ATTACK;
    if (ads) cmd->buttons |= BUTTON_ADS;
    if (pad.wButtons & XINPUT_GAMEPAD_A) cmd->buttons |= BUTTON_JUMP;
    if (pad.wButtons & XINPUT_GAMEPAD_X) cmd->buttons |= BUTTON_USE_RELOAD;
    if (pad.wButtons & XINPUT_GAMEPAD_LEFT_THUMB) cmd->buttons |= BUTTON_SPRINT | BUTTON_BREATH;
    if (pad.wButtons & XINPUT_GAMEPAD_RIGHT_SHOULDER) cmd->buttons |= BUTTON_FRAG;
    if (pad.wButtons & XINPUT_GAMEPAD_LEFT_SHOULDER) cmd->buttons |= BUTTON_SMOKE;
    if (pressed & XINPUT_GAMEPAD_Y) CG_NextWeaponForLocalClient(localClientNum);

    const bool tactical = tacticalLayout->current.enabled;
    const WORD melee = tactical ? XINPUT_GAMEPAD_B : XINPUT_GAMEPAD_RIGHT_THUMB;
    const WORD stance = tactical ? XINPUT_GAMEPAD_RIGHT_THUMB : XINPUT_GAMEPAD_B;
    if (pad.wButtons & melee) cmd->buttons |= BUTTON_MELEE;
    if (pressed & stance)
    {
        gameplay.stanceHoldStart = Sys_Milliseconds();
        gameplay.stanceHeld = true;
        CL_SetStance(localClientNum, client->stance == CL_STANCE_STAND ? CL_STANCE_CROUCH : CL_STANCE_STAND);
        CL_AddCurrentStanceToCmd(localClientNum, cmd);
    }
    if (!(pad.wButtons & stance))
        gameplay.stanceHeld = false;
    if (gameplay.stanceHeld && Sys_Milliseconds() - gameplay.stanceHoldStart >= Dvar_GetInt("cl_stanceHoldTime"))
    {
        gameplay.stanceHeld = false;
        CL_SetStance(localClientNum, CL_STANCE_PRONE);
        CL_AddCurrentStanceToCmd(localClientNum, cmd);
    }
}

bool CL_GamepadAssignAvailableTo(int localClientNum, int requestedPad)
{
    session::SessionRoster &roster = session::GetSessionRoster();
    XINPUT_STATE state{};
    session::Participant member{};
    if (!roster.FindByLocalController(session::LocalControllerId{localClientNum}, &member)
        || member.partyRole != session::PartyRole::LocalHuman)
        return false;
    const bool primaryConnected = ReadPrimaryPad(state);
    session::InputDeviceId device{};
    if (requestedPad >= 0)
    {
        const auto requested = PadId(static_cast<DWORD>(requestedPad));
        if (!requested || !ReadPad(requestedPad, state))
            return false;
        const auto owner = roster.GetInputDeviceOwner(requested);
        if (owner)
        {
            session::Participant host{};
            if (!roster.FindByLocalController(session::LocalControllerId{0}, &host)
                || host.partyRole != session::PartyRole::LocalHuman || host.id != owner)
                return false;
        }
        device = requested;
    }
    for (DWORD user = 0; !device && user < XUSER_MAX_COUNT; ++user)
    {
        const auto candidate = PadId(user);
        if (!roster.GetInputDeviceOwner(candidate) && ReadPad(user, state))
        {
            device = candidate;
            break;
        }
    }
    if (!device && primaryConnected)
    {
        const auto primary = PadId(input.user);
        const auto owner = roster.GetInputDeviceOwner(primary);
        session::Participant host{};
        if (!owner || (roster.FindByLocalController(session::LocalControllerId{0}, &host) && owner == host.id))
            device = primary;
    }
    if (!device || !roster.AssignInputDevice(device, roster.GetInputDeviceOwner(device), member.id))
        return false;
    if (UnifiedRuntime_IsBackgroundAutomation())
        Com_Printf(CON_CHANNEL_CLIENT, "Assigned simulated pad device %u to local client %d.\n", device.value, localClientNum);
    for (GameplayPad &gameplay : gameplayPads)
        gameplay = {};
    return true;
}
