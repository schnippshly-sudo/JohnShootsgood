#ifndef KISAK_MP
#error This File is MultiPlayer Only
#endif

#include <universal/q_shared.h>
#include "client_mp.h"
#include "cl_gamepad.h"
#include <qcommon/mem_track.h>
#include <universal/com_memory.h>
#include <client/client.h>
#include <aim_assist/aim_assist.h>
#include <win32/win_local.h>
#include <qcommon/cmd.h>
#include <cgame_mp/cg_local_mp.h>
#include <devgui/devgui.h>
#include <game_mp/iw3_campaign_coop.h>
#include <database/db_t4_oat_adapter.h>
#include <unified/unified_runtime_internal.h>


const dvar_t *cl_stanceHoldTime;
const dvar_t *cl_analog_attack_threshold;
const dvar_t *cl_yawspeed;
const dvar_t *cl_upspeed;
const dvar_t *cl_sidespeed;
const dvar_t *cl_bypassMouseInput;
const dvar_t *cl_pitchspeed;
const dvar_t *cl_forwardspeed;
const dvar_t *cl_anglespeedkey;

#define KEY_LEFT 0
#define KEY_RIGHT 1
#define KEY_FORWARD 2
#define KEY_BACK 3
#define KEY_LOOKUP 4
#define KEY_LOOKDOWN 5
#define KEY_MOVELEFT 6
#define KEY_MOVERIGHT 7
#define KEY_STRAFE 8
#define KEY_SPEED 9 // in_speed
#define KEY_MOVEUP 10 // jump
#define KEY_DOWN 11 // stance-down
#define KEY_UP 12 // stance-up
#define KEY_MLOOK 13
#define KEY_ATTACK 14
#define KEY_BREATH 15
#define KEY_FRAG 16
#define KEY_SMOKE 17
#define KEY_MELEE 18
#define KEY_ACTIVATE 19
#define KEY_RELOAD 20
#define KEY_USERELOAD 21
#define KEY_LEANLEFT 22
#define KEY_LEANRIGHT 23
#define KEY_PRONE 24

#define KEY_THROW 26
#define KEY_SPRINT 27

#define KEY_TALK 29

// Each observer context can build a connection usercmd before its snapshot
// stream becomes active. Keep its button bookkeeping in a real per-client row
// so those setup commands cannot overwrite adjacent shared input state.
static kbutton_t playersKb[CLIENT_OBSERVER_CONTEXT_COUNT][30];

// Bounded automation is mixed into the local player's normal usercmd. It is
// available only to the explicitly opted-in local background session.
static int s_jsgInputUntil;
static int s_jsgForward;
static int s_jsgRight;
static int s_jsgButtons;
static cmd_function_s s_jsgInputCommand;
static cmd_function_s s_jsgNativeKeyCommand;
static cmd_function_s s_jsgNativeKeyPulseCommand;
static cmd_function_s s_jsgNativeMousePulseCommand;
static bool s_mpInputHandlersInitialized;

struct JSGNativeKeyPulse
{
    bool keyDownSent;
    bool keyUpSent;
    int key;
    int downAt;
    int releaseAt;
};

static constexpr int JSG_MAX_NATIVE_KEY_PULSES = 16;
static JSGNativeKeyPulse s_jsgNativeKeyPulses[JSG_MAX_NATIVE_KEY_PULSES]{};
static int s_jsgNativeKeyPulseCount;
static int s_jsgNativeMouseDelta[2];
static int s_jsgNativeMouseAt;
static bool s_jsgNativeMousePending;
static int s_jsgInputDiagnosticsDisableAt;
static bool s_jsgNativeKeyPulseServiceLogged;

static bool JSG_InputDiagnosticsEnabled()
{
    const dvar_s *dvar = Dvar_FindVar("iw3_inputDiagnostics");
    return dvar && dvar->type == DVAR_TYPE_BOOL && dvar->current.enabled;
}

static void JSG_NativeKeyEvent_f()
{
    if (!JSG_InputDiagnosticsEnabled())
    {
        Com_PrintWarning(CON_CHANNEL_SYSTEM, "jsg_nativekey requires iw3_inputDiagnostics 1.\n");
        return;
    }
    if (Cmd_Argc() != 3)
    {
        Com_Printf(CON_CHANNEL_SYSTEM, "Usage: jsg_nativekey <key> <0|1>\n");
        return;
    }

    const int key = Key_StringToKeynum(Cmd_Argv(1));
    const int down = atoi(Cmd_Argv(2));
    if (key < 0 || key >= 256 || (down != 0 && down != 1))
    {
        Com_PrintWarning(CON_CHANNEL_SYSTEM, "jsg_nativekey rejected key/state: %s %s\n", Cmd_Argv(1), Cmd_Argv(2));
        return;
    }

    Com_Printf(CON_CHANNEL_SYSTEM,
        "IW3 inputdiag enqueue native key: key=%s keynum=%d down=%d via=Sys_QueEvent(SE_KEY)\n",
        Cmd_Argv(1), key, down);
    Sys_QueEvent(0, SE_KEY, key, down, 0, nullptr);
}

static bool JSG_TimeReached(int now, int target)
{
    return (int32_t)(now - target) >= 0;
}

static void JSG_ReleaseActiveNativeKeyPulses()
{
    for (int pulseIndex = 0; pulseIndex < s_jsgNativeKeyPulseCount;)
    {
        JSGNativeKeyPulse *pulse = &s_jsgNativeKeyPulses[pulseIndex];
        if (!pulse->keyDownSent || pulse->keyUpSent)
        {
            ++pulseIndex;
            continue;
        }

        Com_Printf(CON_CHANNEL_SYSTEM,
            "IW3 inputdiag pulse release on key clear: key=%d via=Sys_QueEvent(SE_KEY)\n", pulse->key);
        Sys_QueEvent(0, SE_KEY, pulse->key, 0, 0, nullptr);
        memmove(pulse, pulse + 1, sizeof(*pulse) * (s_jsgNativeKeyPulseCount - pulseIndex - 1));
        --s_jsgNativeKeyPulseCount;
    }
}

static void JSG_ClearNativeKeyPulses(bool enqueueRelease)
{
    if (enqueueRelease)
        JSG_ReleaseActiveNativeKeyPulses();
    s_jsgNativeKeyPulseCount = 0;
    s_jsgNativeMouseDelta[0] = 0;
    s_jsgNativeMouseDelta[1] = 0;
    s_jsgNativeMousePending = false;
    s_jsgNativeMouseAt = 0;
    s_jsgInputDiagnosticsDisableAt = 0;
    s_jsgNativeKeyPulseServiceLogged = false;
}

static void JSG_NativeKeyPulse_f()
{
    if (!JSG_InputDiagnosticsEnabled())
    {
        Com_PrintWarning(CON_CHANNEL_SYSTEM, "jsg_nativekeypulse requires iw3_inputDiagnostics 1.\n");
        return;
    }
    if (Cmd_Argc() < 4 || (Cmd_Argc() - 1) % 3 != 0
        || (Cmd_Argc() - 1) / 3 > JSG_MAX_NATIVE_KEY_PULSES)
    {
        Com_Printf(CON_CHANNEL_SYSTEM,
            "Usage: jsg_nativekeypulse <key> <delay_ms> <hold_ms> [<key> <delay_ms> <hold_ms> ...] (max %d)\n",
            JSG_MAX_NATIVE_KEY_PULSES);
        return;
    }

    const int count = (Cmd_Argc() - 1) / 3;
    JSGNativeKeyPulse pending[JSG_MAX_NATIVE_KEY_PULSES]{};
    int latestReleaseOffset = 0;
    for (int index = 0; index < count; ++index)
    {
        const int argIndex = 1 + index * 3;
        const int key = Key_StringToKeynum(Cmd_Argv(argIndex));
        const int delay = atoi(Cmd_Argv(argIndex + 1));
        const int hold = atoi(Cmd_Argv(argIndex + 2));
        if (key < 0 || key >= 256 || delay < 1 || delay > 60000 || hold < 1 || hold > 10000)
        {
            Com_PrintWarning(CON_CHANNEL_SYSTEM, "jsg_nativekeypulse rejected key/delay/hold: %s %s %s\n",
                Cmd_Argv(argIndex), Cmd_Argv(argIndex + 1), Cmd_Argv(argIndex + 2));
            return;
        }
        pending[index].key = key;
        pending[index].downAt = delay;
        pending[index].releaseAt = delay + hold;
        if (pending[index].releaseAt > latestReleaseOffset)
            latestReleaseOffset = pending[index].releaseAt;
    }

    JSG_ClearNativeKeyPulses(true);
    const int now = Sys_Milliseconds();
    s_jsgNativeKeyPulseCount = count;
    for (int index = 0; index < count; ++index)
    {
        s_jsgNativeKeyPulses[index] = pending[index];
        s_jsgNativeKeyPulses[index].downAt += now;
        s_jsgNativeKeyPulses[index].releaseAt += now;
        Com_Printf(CON_CHANNEL_SYSTEM,
            "IW3 inputdiag pulse scheduled: key=%s keynum=%d delay=%d hold=%d\n",
            Cmd_Argv(1 + index * 3), pending[index].key, pending[index].downAt,
            pending[index].releaseAt - pending[index].downAt);
    }
    s_jsgInputDiagnosticsDisableAt = now + latestReleaseOffset + 5000;
    Com_Printf(CON_CHANNEL_SYSTEM,
        "IW3 inputdiag pulse sequence armed: count=%d service=active CL_Input; diagnostics auto-disable in %d ms\n",
        count, latestReleaseOffset + 5000);
}

static void JSG_NativeMousePulse_f()
{
    if (!JSG_InputDiagnosticsEnabled())
    {
        Com_PrintWarning(CON_CHANNEL_SYSTEM, "jsg_nativemouse requires iw3_inputDiagnostics 1.\n");
        return;
    }
    if (Cmd_Argc() != 4)
    {
        Com_Printf(CON_CHANNEL_SYSTEM, "Usage: jsg_nativemouse <delay_ms> <dx> <dy>\n");
        return;
    }

    const int delay = atoi(Cmd_Argv(1));
    const int dx = atoi(Cmd_Argv(2));
    const int dy = atoi(Cmd_Argv(3));
    if (delay < 1 || delay > 60000 || dx < -512 || dx > 512 || dy < -512 || dy > 512
        || (!dx && !dy))
    {
        Com_PrintWarning(CON_CHANNEL_SYSTEM,
            "jsg_nativemouse rejected delay/delta: %s %s %s\n",
            Cmd_Argv(1), Cmd_Argv(2), Cmd_Argv(3));
        return;
    }

    const int now = Sys_Milliseconds();
    s_jsgNativeMouseDelta[0] = dx;
    s_jsgNativeMouseDelta[1] = dy;
    s_jsgNativeMouseAt = now + delay;
    s_jsgNativeMousePending = true;
    const int diagnosticsDisableAt = now + delay + 5000;
    if (!s_jsgInputDiagnosticsDisableAt
        || JSG_TimeReached(diagnosticsDisableAt, s_jsgInputDiagnosticsDisableAt))
        s_jsgInputDiagnosticsDisableAt = diagnosticsDisableAt;
    Com_Printf(CON_CHANNEL_SYSTEM,
        "IW3 inputdiag mouse delta scheduled: delay=%d dx=%d dy=%d via=CL_MouseEvent(local=0)\n",
        delay, dx, dy);
}

static void JSG_ServiceNativeKeyPulse(int localClientNum)
{
    if (localClientNum != 0
        || (!s_jsgNativeKeyPulseCount && !s_jsgNativeMousePending && !s_jsgInputDiagnosticsDisableAt))
        return;

    if (!s_jsgNativeKeyPulseServiceLogged)
    {
        s_jsgNativeKeyPulseServiceLogged = true;
        Com_Printf(CON_CHANNEL_SYSTEM,
            "IW3 inputdiag pulse service reached: local=0 conn=%d\n",
            CL_GetLocalClientConnectionState(0));
    }

    if (!JSG_InputDiagnosticsEnabled())
    {
        JSG_ClearNativeKeyPulses(true);
        return;
    }

    const int now = Sys_Milliseconds();
    for (int pulseIndex = 0; pulseIndex < s_jsgNativeKeyPulseCount;)
    {
        JSGNativeKeyPulse *pulse = &s_jsgNativeKeyPulses[pulseIndex];
        if (!pulse->keyDownSent && JSG_TimeReached(now, pulse->downAt))
        {
            pulse->keyDownSent = true;
            Com_Printf(CON_CHANNEL_SYSTEM,
                "IW3 inputdiag pulse key down: key=%d via=Sys_QueEvent(SE_KEY)\n", pulse->key);
            Sys_QueEvent(0, SE_KEY, pulse->key, 1, 0, nullptr);
        }
        if (pulse->keyDownSent && !pulse->keyUpSent && JSG_TimeReached(now, pulse->releaseAt))
        {
            pulse->keyUpSent = true;
            Com_Printf(CON_CHANNEL_SYSTEM,
                "IW3 inputdiag pulse key up: key=%d via=Sys_QueEvent(SE_KEY)\n", pulse->key);
            Sys_QueEvent(0, SE_KEY, pulse->key, 0, 0, nullptr);
        }
        if (pulse->keyUpSent)
        {
            memmove(pulse, pulse + 1, sizeof(*pulse) * (s_jsgNativeKeyPulseCount - pulseIndex - 1));
            --s_jsgNativeKeyPulseCount;
        }
        else
        {
            ++pulseIndex;
        }
    }

    if (s_jsgNativeMousePending && JSG_TimeReached(now, s_jsgNativeMouseAt))
    {
        const int dx = s_jsgNativeMouseDelta[0];
        const int dy = s_jsgNativeMouseDelta[1];
        s_jsgNativeMousePending = false;
        s_jsgNativeMouseDelta[0] = 0;
        s_jsgNativeMouseDelta[1] = 0;
        Com_Printf(CON_CHANNEL_SYSTEM,
            "IW3 inputdiag mouse delta dispatch: dx=%d dy=%d via=CL_MouseEvent(local=0)\n", dx, dy);
        CL_MouseEvent(0, 0, dx, dy);
    }

    if (!s_jsgNativeKeyPulseCount && !s_jsgNativeMousePending && s_jsgInputDiagnosticsDisableAt
        && JSG_TimeReached(now, s_jsgInputDiagnosticsDisableAt))
    {
        Dvar_SetBoolByName("iw3_inputDiagnostics", false);
        s_jsgInputDiagnosticsDisableAt = 0;
        Com_Printf(CON_CHANNEL_SYSTEM, "IW3 inputdiag automatically disabled after pulse sequence.\n");
    }
}

static void JSG_BackgroundInput_f()
{
	if (!UnifiedRuntime_IsBackgroundAutomation() && !UnifiedRuntime_IsLocalDevelopmentSession())
        return;
    if (Cmd_Argc() == 2 && !I_stricmp(Cmd_Argv(1), "state"))
    {
        clientActive_t *cl = CL_GetLocalClientGlobals(0);
        Com_Printf(CON_CHANNEL_SYSTEM, "JSG player snapshot: origin [%.2f %.2f %.2f] view [%.2f %.2f %.2f] serverTime %d\n",
            cl->snap.ps.origin[0], cl->snap.ps.origin[1], cl->snap.ps.origin[2],
            cl->viewangles[0], cl->viewangles[1], cl->viewangles[2], cl->snap.serverTime);
        cg_s *cg=CG_GetLocalClientGlobals(0);
        if (cl->snap.valid && cg && cg->snap)
        {
            const playerState_s &ps=cl->snap.ps;
            const playerState_s &pred=cg->predictedPlayerState;
            Com_Printf(CON_CHANNEL_SYSTEM,
                "JSG movement: velocity=[%.2f %.2f %.2f] pm_type=%d flags=0x%X height=%.2f "
                "predicted=[%.2f %.2f %.2f] predVelocity=[%.2f %.2f %.2f] commandTime=%d "
                "refdef=[%.2f %.2f %.2f]\n",
                ps.velocity[0],ps.velocity[1],ps.velocity[2],ps.pm_type,ps.pm_flags,ps.viewHeightCurrent,
                pred.origin[0],pred.origin[1],pred.origin[2],pred.velocity[0],pred.velocity[1],pred.velocity[2],
                pred.commandTime,cg->refdef.vieworg[0],cg->refdef.vieworg[1],cg->refdef.vieworg[2]);
            Com_Printf(CON_CHANNEL_SYSTEM,
                "JSG view angles: server=[%.2f %.2f %.2f] predicted=[%.2f %.2f %.2f] refdef=[%.2f %.2f %.2f]\n",
                ps.viewangles[0],ps.viewangles[1],ps.viewangles[2],
                pred.viewangles[0],pred.viewangles[1],pred.viewangles[2],
                cg->refdefViewAngles[0],cg->refdefViewAngles[1],cg->refdefViewAngles[2]);
        }
        return;
    }
    if (Cmd_Argc() == 4 && !I_stricmp(Cmd_Argv(1), "view"))
    {
        clientActive_t *cl = CL_GetLocalClientGlobals(0);
        cl->viewangles[0] = (float)atof(Cmd_Argv(3));
        cl->viewangles[1] = (float)atof(Cmd_Argv(2));
        return;
    }
    s_jsgInputUntil = s_jsgForward = s_jsgRight = s_jsgButtons = 0;
    if (Cmd_Argc() == 2 && !I_stricmp(Cmd_Argv(1), "stop"))
        return;
    if (Cmd_Argc() != 3)
    {
        Com_Printf(CON_CHANNEL_SYSTEM, "Usage: jsg_input <forward|back|left|right|jump|sprint|crouch|prone|attack|aim|reload|use> <milliseconds>, or jsg_input stop\n");
        return;
    }
    const int duration = atoi(Cmd_Argv(2));
    if (duration < 1 || duration > 10000)
        return;
    const char *action = Cmd_Argv(1);
    if (!I_stricmp(action, "forward")) s_jsgForward = 127;
    else if (!I_stricmp(action, "back")) s_jsgForward = -127;
    else if (!I_stricmp(action, "left")) s_jsgRight = -127;
    else if (!I_stricmp(action, "right")) s_jsgRight = 127;
    else if (!I_stricmp(action, "jump")) s_jsgButtons = BUTTON_JUMP;
    else if (!I_stricmp(action, "sprint")) { s_jsgForward = 127; s_jsgButtons = BUTTON_SPRINT; }
    else if (!I_stricmp(action, "crouch")) s_jsgButtons = BUTTON_CROUCH;
    else if (!I_stricmp(action, "prone")) s_jsgButtons = BUTTON_PRONE;
    else if (!I_stricmp(action, "attack")) s_jsgButtons = BUTTON_ATTACK;
    else if (!I_stricmp(action, "aim")) s_jsgButtons = BUTTON_ADS;
    else if (!I_stricmp(action, "reload")) s_jsgButtons = BUTTON_RELOAD;
    else if (!I_stricmp(action, "use")) s_jsgButtons = BUTTON_USE;
    else return;
    s_jsgInputUntil = Sys_Milliseconds() + duration;
    Com_Printf(CON_CHANNEL_SYSTEM,"JSG local input action=%s duration=%d buttons=0x%08x.\n",action,duration,s_jsgButtons);
}

void __cdecl TRACK_cl_input()
{
    track_static_alloc_internal(playersKb, 600, "playersKb", 10);
}

void __cdecl CL_ShowSystemCursor(BOOL show)
{
    IN_ShowSystemCursor(show);
}

void __cdecl Scr_MouseEvent(int x, int y)
{
    UI_Component::MouseEvent(x, y);
}

int __cdecl CL_MouseEvent(int x, int y, int dx, int dy)
{
    clientActive_t *LocalClientGlobals; // [esp+0h] [ebp-8h]

    if (JSG_InputDiagnosticsEnabled() && (dx || dy))
        Com_Printf(CON_CHANNEL_SYSTEM, "JSG mouse event x=%d y=%d dx=%d dy=%d catcher=0x%x\n",
            x, y, dx, dy, clientUIActives[0].keyCatchers);
    if (DevGui_IsActive())
    {
        DevGui_MouseEvent(dx, dy);
        return 1;
    }
    else if (Key_IsCatcherActive(0, KEYCATCH_SCRIPT))
    {
        Scr_MouseEvent(x, y);
        CL_ShowSystemCursor(1);
        return 0;
    }
    else
    {
#if defined(KISAK_UNIFIED_T5_PROVIDER)
        if (CG_T5TeamMenuMouseEvent(0, x, y)) return 0;
#endif
        LocalClientGlobals = CL_GetLocalClientGlobals(0);
        if ((clientUIActives[0].keyCatchers & KEYCATCH_UI) == 0
            || UI_GetActiveMenu(0) == UIMENU_SCOREBOARD
            || cl_bypassMouseInput->current.enabled)
        {
            CL_ShowSystemCursor(0);
            LocalClientGlobals->mouseDx[LocalClientGlobals->mouseIndex] += dx;
            LocalClientGlobals->mouseDy[LocalClientGlobals->mouseIndex] += dy;
            return 1;
        }
        else
        {
            UI_MouseEvent(0, x, y);
            return 0;
        }
    }
}

void __cdecl CL_SetStance(int localClientNum, StanceState stance)
{
    if (!playersKb[localClientNum][KEY_PRONE].active && !playersKb[localClientNum][KEY_DOWN].active)
        CL_GetLocalClientGlobals(localClientNum)->stance = stance;
}

void __cdecl IN_CenterView()
{
    clientActive_t *LocalClientGlobals; // edx

    if (clientUIActives[0].connectionState >= CA_CONNECTED)
    {
        LocalClientGlobals = CL_GetLocalClientGlobals(0);
        LocalClientGlobals->viewangles[0] = -LocalClientGlobals->snap.ps.delta_angles[0];
    }
}

bool __cdecl IN_IsTalkKeyHeld()
{
    return playersKb[0][KEY_TALK].active;
}

void __cdecl CL_UpdateCmdButton(int localClientNum, int *cmdButtons, int kbButton, int buttonFlag)
{
    kbutton_t *kb; // [esp+0h] [ebp-4h]

    kb = playersKb[localClientNum];
    if (kb[kbButton].active || kb[kbButton].wasPressed)
        *cmdButtons |= buttonFlag;
    kb[kbButton].wasPressed = 0;
}

void __cdecl CL_WritePacket(int localClientNum)
{
    int v1; // eax
    int v2; // eax
    uint8_t *v3; // ecx
    uint8_t *v4; // edx
    const char *v5; // eax
    int v6; // [esp-Ch] [ebp-8C0h]
    char *v7; // [esp+8h] [ebp-8ACh]
    const char *v8; // [esp+Ch] [ebp-8A8h]
    usercmd_s nullcmd; // [esp+2Ch] [ebp-888h] BYREF
    clientActive_t *LocalClientGlobals; // [esp+4Ch] [ebp-868h]
    usercmd_s *oldcmd; // [esp+58h] [ebp-85Ch]
    int compressedSize; // [esp+5Ch] [ebp-858h]
    connstate_t connstate; // [esp+60h] [ebp-854h]
    uint8_t data[2052]; // [esp+64h] [ebp-850h] BYREF
    uint8_t (*compressedBuf)[2048]; // [esp+86Ch] [ebp-48h]
    msg_t buf; // [esp+870h] [ebp-44h] BYREF
    int oldPacketNum; // [esp+898h] [ebp-1Ch]
    clientConnection_t *clc; // [esp+89Ch] [ebp-18h]
    int key; // [esp+8A0h] [ebp-14h]
    int i; // [esp+8A4h] [ebp-10h]
    usercmd_s *cmd; // [esp+8A8h] [ebp-Ch]
    int count; // [esp+8ACh] [ebp-8h]
    int packetNum; // [esp+8B0h] [ebp-4h]

    LargeLocal compressedBuf_large_local(2048);

    //compressedBuf = (uint8_t (*)[2048])LargeLocal::GetBuf(&compressedBuf_large_local);
    compressedBuf = (uint8_t (*)[2048])compressedBuf_large_local.GetBuf();
    clc = CL_GetLocalClientConnection(localClientNum);

    connstate = CL_GetLocalClientConnectionState(localClientNum);
    if (clc->demoplaying || connstate == CA_CINEMATIC || connstate == CA_LOGO || connstate == CA_SENDINGSTATS)
    {
        //LargeLocal::~LargeLocal(&compressedBuf_large_local);
        return;
    }
    else
    {
        LocalClientGlobals = CL_GetLocalClientGlobals(localClientNum);
        MSG_SetDefaultUserCmd(&LocalClientGlobals->snap.ps, &nullcmd);
        oldcmd = &nullcmd;
        cmd = &nullcmd;
        memset(&buf, 0, sizeof(buf));
        MSG_Init(&buf, data, 2048);
        if (Dvar_GetBool("sv_iw3CampaignProtocolVerbose")
            && Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname"))
            && LocalClientGlobals->serverId != Dvar_GetInt("sv_serverid"))
        {
            static int lastMismatchLogTime = -1000;
            const int now = Sys_Milliseconds();
            if (now - lastMismatchLogTime >= 1000)
            {
                Com_Printf(CON_CHANNEL_CLIENT,
                    "IW3 campaign client packet mismatch: clientId=%d serverDvar=%d serverMsg=%d netchan(in/out)=%d/%d reliable=%d connstate=%d\n",
                    LocalClientGlobals->serverId, Dvar_GetInt("sv_serverid"),
                    clc->serverMessageSequence, clc->netchan.incomingSequence,
                    clc->netchan.outgoingSequence, clc->serverCommandSequence, connstate);
                Com_FlushLogFile(true);
                lastMismatchLogTime = now;
            }
        }
        MSG_WriteByte(&buf, LocalClientGlobals->serverId);
        MSG_WriteLong(&buf, clc->serverMessageSequence);
        MSG_WriteLong(&buf, clc->serverCommandSequence);
        for (i = clc->reliableAcknowledge + 1; i <= clc->reliableSequence; ++i)
        {
            MSG_WriteBits(&buf, 2, 3u);
            MSG_WriteLong(&buf, i);
            MSG_WriteString(&buf, clc->reliableCommands[i & 0x7F]);
        }
        oldPacketNum = (clc->netchan.outgoingSequence - 1 - cl_packetdup->current.integer) & 0x1F;
        count = LocalClientGlobals->cmdNumber - LocalClientGlobals->outPackets[oldPacketNum].p_cmdNumber;
        if (count > 0 && JSG_InputDiagnosticsEnabled())
        {
            const usercmd_s *latestCmd = &LocalClientGlobals->cmds[LocalClientGlobals->cmdNumber & 0x7F];
            Com_Printf(CON_CHANNEL_CLIENT,
                "IW3 inputdiag client packet: local=%d serverClient=%d cmdNumber=%d packetCmds=%d serverTime=%d fwd=%d side=%d buttons=0x%08x angles=[%u,%u,%u]\n",
                localClientNum, clc->clientNum, LocalClientGlobals->cmdNumber, count,
                latestCmd->serverTime, latestCmd->forwardmove, latestCmd->rightmove,
                latestCmd->buttons, latestCmd->angles[0], latestCmd->angles[1], latestCmd->angles[2]);
        }
        if (count > 32)
        {
            count = 32;
            Com_Printf(CON_CHANNEL_CLIENT, "MAX_PACKET_USERCMDS\n");
        }
        if (count >= 1)
        {
            if (cl_showSend->current.enabled)
                Com_Printf(CON_CHANNEL_CLIENT, "(%i)", count);
            if (!clc->demowaiting
                && !cl_nodelta->current.enabled
                && LocalClientGlobals->snap.valid
                && clc->serverMessageSequence == LocalClientGlobals->snap.messageNum)
            {
                MSG_WriteBits(&buf, 0, 3u);
            }
            else
            {
                MSG_WriteBits(&buf, 1, 3u);
            }
            MSG_WriteByte(&buf, count);
            key = clc->checksumFeed;
            key ^= clc->serverMessageSequence;
            v1 = Com_HashKey(clc->serverCommands[clc->serverCommandSequence & clientConnection_t::SERVER_COMMAND_HISTORY_MASK], 32);
            key ^= v1;
            if (cl_debugMessageKey->current.enabled)
            {
                v7 = &clc->serverCommands[clc->serverCommandSequence & clientConnection_t::SERVER_COMMAND_HISTORY_MASK][1];
                v8 = clc->serverCommands[clc->serverCommandSequence & clientConnection_t::SERVER_COMMAND_HISTORY_MASK];
                v6 = clc->serverCommandSequence & 0x7F;
                v2 = Com_HashKey(v8, 32);
                Com_Printf(
                    CON_CHANNEL_CLIENT,
                    "key:%i, checksumFeed:%i, messageAcknowledge:%i, Com_HashKey:%i, servercommand(%i):'%s', len:%i\n",
                    key,
                    clc->checksumFeed,
                    clc->serverMessageSequence,
                    v2,
                    v6,
                    v8,
                    &v8[strlen(v8) + 1] - v7);
            }
            // The co-resident campaign server can consume the original stick magnitudes.
            const bool analogMove = clc->netchan.remoteAddress.type == NA_LOOPBACK && DB_IsIW3CampaignSession();
            for (i = 0; i < count; ++i)
            {
                cmd = &LocalClientGlobals->cmds[((uint8_t)LocalClientGlobals->cmdNumber - (_BYTE)count + (_BYTE)i + 1)
                    & 0x7F];
                MSG_WriteDeltaUsercmdKey(&buf, key, oldcmd, cmd, analogMove);
                oldcmd = cmd;
            }
            MSG_WriteLong(&buf, LODWORD(LocalClientGlobals->cgameOrigin[0]));
            MSG_WriteLong(&buf, LODWORD(LocalClientGlobals->cgameOrigin[1]));
            MSG_WriteLong(&buf, LODWORD(LocalClientGlobals->cgameOrigin[2]));
            iassert(!IS_NAN((LocalClientGlobals->cgameVelocity)[0]) && !IS_NAN((LocalClientGlobals->cgameVelocity)[1]) && !IS_NAN((LocalClientGlobals->cgameVelocity)[2]));

            MSG_WriteLong(&buf, LocalClientGlobals->cgamePredictedDataServerTime);
            CL_SavePredictedOriginForServerTime(
                LocalClientGlobals,
                LocalClientGlobals->cgamePredictedDataServerTime,
                LocalClientGlobals->cgameOrigin,
                LocalClientGlobals->cgameVelocity,
                LocalClientGlobals->cgameViewangles,
                LocalClientGlobals->cgameBobCycle,
                LocalClientGlobals->cgameMovementDir);
        }
        MSG_WriteBits(&buf, 3, 3u);
        if (buf.cursize < 9)
            MyAssertHandler(".\\client_mp\\cl_input.cpp", 2063, 0, "%s", "buf.cursize >= CL_ENCODE_START");
        v3 = buf.data;

        // Copy the 9-byte uncompressed message header (CL_ENCODE_START) verbatim
        // before the compressed bit stream begins. Bytes 0-3 + 4-7 as ints, byte 8 raw.
        v4 = (uint8_t *)compressedBuf;
        *(uint32_t *)compressedBuf = *(uint32_t *)buf.data;
        *((uint32_t *)v4 + 1) = *((uint32_t *)v3 + 1);
        v4[8] = v3[8];
        if (buf.cursize > 0x800u)
            Com_Error(ERR_DROP, "Overflow compressed msg buf in CL_WritePacket()");
        compressedSize = MSG_WriteBitsCompress(
            0,
            (const uint8_t *)buf.data + 9,
            &(*compressedBuf)[9],
            buf.cursize - 9,
            sizeof(*compressedBuf) - 9)
            + 9;
        if (compressedSize < 9)
            Com_Error(ERR_DROP, "Overflow compressed msg buf in CL_WritePacket()");
        packetNum = clc->netchan.outgoingSequence & 0x1F;
        LocalClientGlobals->outPackets[packetNum].p_realtime = cls.realtime;
        LocalClientGlobals->outPackets[packetNum].p_serverTime = oldcmd->serverTime;
        LocalClientGlobals->outPackets[packetNum].p_cmdNumber = LocalClientGlobals->cmdNumber;
        clc->lastPacketSentTime = cls.realtime;
        if (cl_showSend->current.enabled)
        {
            v5 = NET_AdrToString(clc->netchan.remoteAddress);
            Com_Printf(CON_CHANNEL_CLIENT, "%i to %s\n", compressedSize, v5);
        }
        CL_Netchan_Transmit(&clc->netchan, (uint8_t *)compressedBuf, compressedSize);
        while (clc->netchan.unsentFragments)
            CL_Netchan_TransmitNextFragment(&clc->netchan);
        if (Dvar_GetBool("sv_iw3CampaignProtocolVerbose")
            && Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname")))
        {
            static int lastCampaignPacketSampleTime[CLIENT_OBSERVER_CONTEXT_COUNT] = {};
            int &lastSample = lastCampaignPacketSampleTime[localClientNum];
            const int now = Sys_Milliseconds();
            if (now - lastSample >= 1000)
            {
                Com_Printf(CON_CHANNEL_CLIENT,
                    "IW3 campaign client packet sample: local=%d state=%d serverId=%d serverDvar=%d serverMsgAck=%d reliable(server/ack)=%d/%d netchan(in/out)=%d/%d snapshot=%d valid=%d cmd=%d predictedTime=%d\n",
                    localClientNum, CL_GetLocalClientConnectionState(localClientNum), LocalClientGlobals->serverId,
                    Dvar_GetInt("sv_serverid"), clc->serverMessageSequence,
                    clc->serverCommandSequence, clc->reliableAcknowledge,
                    clc->netchan.incomingSequence, clc->netchan.outgoingSequence,
                    LocalClientGlobals->snap.messageNum, LocalClientGlobals->snap.valid,
                    LocalClientGlobals->cmdNumber, LocalClientGlobals->cgamePredictedDataServerTime);
                Com_FlushLogFile(true);
                lastSample = now;
            }
        }
        //LargeLocal::~LargeLocal(&compressedBuf_large_local);
    }
}

void __cdecl CL_SendCmd(int localClientNum)
{
    if (CL_ReadyToSendPacket(localClientNum))
        CL_WritePacket(localClientNum);
}

bool __cdecl Sys_IsLANAddress(netadr_t adr);
bool __cdecl CL_ReadyToSendPacket(int localClientNum)
{
    int oldPacketNum; // [esp+Ch] [ebp-8h]
    clientConnection_t *clc; // [esp+10h] [ebp-4h]

    clc = CL_GetLocalClientConnection(localClientNum);
    if (clc->demoplaying)
        return 0;
    
    connstate_t connstate = CL_GetLocalClientConnectionState(localClientNum);
    if (connstate == CA_CINEMATIC || connstate == CA_LOGO)
        return 0;
    if (cls.downloadTempName[0] && cls.realtime - clc->lastPacketSentTime < 50)
        return 0;
    if (connstate != CA_ACTIVE
        && connstate != CA_PRIMED
        && !cls.downloadTempName[0]
        && cls.realtime - clc->lastPacketSentTime < 1000)
    {
        return 0;
    }
    if (clc->netchan.remoteAddress.type == NA_LOOPBACK)
        return 1;
    if (Sys_IsLANAddress(clc->netchan.remoteAddress))
        return 1;
    oldPacketNum = ((uint8_t)clc->netchan.outgoingSequence - 1) & 0x1F;
    return cls.realtime - CL_GetLocalClientGlobals(localClientNum)->outPackets[oldPacketNum].p_realtime >= 1000 / cl_maxpackets->current.integer;
}

void __cdecl CL_CreateCmdsDuringConnection(int localClientNum)
{
    connstate_t connstate = CL_GetLocalClientConnectionState(localClientNum);
    if (connstate >= CA_CONNECTED && connstate != CA_ACTIVE)
        CL_CreateNewCommands(localClientNum);
}

void __cdecl CL_CreateNewCommands(int localClientNum)
{
    usercmd_s result; // [esp+8h] [ebp-48h] BYREF
    _BYTE v2[32]; // [esp+28h] [ebp-28h] BYREF
    clientActive_t *LocalClientGlobals; // [esp+48h] [ebp-8h]
    int cmdNum; // [esp+4Ch] [ebp-4h]

    if (CL_GetLocalClientConnectionState(localClientNum) >= CA_PRIMED)
    {
        LocalClientGlobals = CL_GetLocalClientGlobals(localClientNum);
        cmdNum = ++LocalClientGlobals->cmdNumber & 0x7F;
        memcpy(v2, CL_CreateCmd(&result, localClientNum), sizeof(v2));
        memcpy(&LocalClientGlobals->cmds[cmdNum], v2, sizeof(LocalClientGlobals->cmds[cmdNum]));
        if (JSG_InputDiagnosticsEnabled())
        {
            static int lastLogTime[CLIENT_OBSERVER_CONTEXT_COUNT] = {};
            const int now = Sys_Milliseconds();
            if (localClientNum >= 0 && localClientNum < CLIENT_OBSERVER_CONTEXT_COUNT
                && now - lastLogTime[localClientNum] >= 250)
            {
                const int inputRowOffset = localClientNum * (int)sizeof(playersKb[0]);
                Com_Printf(CON_CHANNEL_CLIENT,
                    "IW3 inputdiag usercmd: local=%d serverClient=%d conn=%d sequence=%d rowOffset=%d rowBytes=%u fwd=%d side=%d buttons=0x%08x view=[%.2f,%.2f,%.2f]\n",
                    localClientNum, LocalClientGlobals->snap.ps.clientNum,
                    CL_GetLocalClientConnectionState(localClientNum), LocalClientGlobals->cmdNumber,
                    inputRowOffset, (unsigned)sizeof(playersKb[0]), result.forwardmove,
                    result.rightmove, result.buttons, LocalClientGlobals->viewangles[0],
                    LocalClientGlobals->viewangles[1], LocalClientGlobals->viewangles[2]);
                lastLogTime[localClientNum] = now;
            }
        }
    }
}

usercmd_s *__cdecl CL_CreateCmd(usercmd_s *result, int localClientNum)
{
    clientActive_t *LocalClientGlobals; // [esp+Ch] [ebp-34h]
    float oldAngles; // [esp+10h] [ebp-30h]
    usercmd_s cmd; // [esp+1Ch] [ebp-24h] BYREF

    LocalClientGlobals = CL_GetLocalClientGlobals(localClientNum);
    oldAngles = LocalClientGlobals->viewangles[0];
    memset(&cmd, 0, sizeof(cmd));
    // Bot Mode moves the existing campaign player through server-generated
    // usercmds. Do not let the local keyboard/gamepad create a competing cmd.
    if (CL_IsCampaignPlayerBotModeActive(localClientNum))
    {
        memcpy(result, &cmd, sizeof(usercmd_s));
        return result;
    }
    CL_AdjustAngles(localClientNum);
    if (CL_IsCampaignLocalHuman(localClientNum))
    {
        CL_AddCurrentStanceToCmd(localClientNum, &cmd);
        CL_GamepadMove(localClientNum, &cmd);
        CL_FinishMove(localClientNum, &cmd);
        memcpy(result, &cmd, sizeof(usercmd_s));
        return result;
    }
    if (!Key_IsCatcherActive(localClientNum, KEYCATCH_LOCATION_SELECTION) || !CG_HandleLocationSelectionInput(localClientNum, &cmd))
    {
        CL_CmdButtons(localClientNum, &cmd);
        CL_KeyMove(localClientNum, &cmd);
        CL_MouseMove(localClientNum, &cmd);
        CL_GamepadMove(localClientNum, &cmd);
        if (LocalClientGlobals->viewangles[0] - oldAngles <= 90.0)
        {
            if (oldAngles - LocalClientGlobals->viewangles[0] > 90.0)
                LocalClientGlobals->viewangles[0] = oldAngles - 90.0;
        }
        else
        {
            LocalClientGlobals->viewangles[0] = oldAngles + 90.0;
        }
        if (CG_VehLocalClientDriving(localClientNum))
        {
            cmd.buttons &= ~BUTTON_ATTACK;
            cmd.buttons &= ~BUTTON_ADS;
            cmd.buttons &= ~(BUTTON_FRAG | BUTTON_SMOKE);
            cmd.buttons &= ~BUTTON_SMOKE;
        }
    }
    CL_FinishMove(localClientNum, &cmd);
    if (localClientNum == 0 && (UnifiedRuntime_IsBackgroundAutomation() || UnifiedRuntime_IsLocalDevelopmentSession()) && s_jsgInputUntil)
    {
        if (CL_GetLocalClientConnectionState(0) != CA_ACTIVE || Sys_Milliseconds() >= s_jsgInputUntil)
            s_jsgInputUntil = s_jsgForward = s_jsgRight = s_jsgButtons = 0;
        else
        {
            static int lastJsgInputTrace=0;
            if(lastJsgInputTrace!=s_jsgInputUntil)
            {
                Com_Printf(CON_CHANNEL_SYSTEM,"JSG local input applied buttons=0x%08x.\n",s_jsgButtons);
                lastJsgInputTrace=s_jsgInputUntil;
            }
            if (s_jsgForward) cmd.forwardmove = s_jsgForward;
            if (s_jsgRight) cmd.rightmove = s_jsgRight;
            cmd.buttons |= s_jsgButtons;
        }
    }
    memcpy(result, &cmd, sizeof(usercmd_s));
    return result;
}

void __cdecl CL_AdjustAngles(int localClientNum)
{
    clientActive_t *client; // [esp+40h] [ebp-14h]
    float max; // [esp+44h] [ebp-10h]
    kbutton_t *kb; // [esp+48h] [ebp-Ch]
    float speed; // [esp+50h] [ebp-4h]

    kb = playersKb[localClientNum];
    client = CL_GetLocalClientGlobals(localClientNum);
    if ((client->snap.ps.pm_flags & PMF_FROZEN) != 0)
    {
        return;
    }

    if (kb[KEY_SPEED].active)
        speed = 0.001 * cls.frametime * cl_anglespeedkey->current.value;
    else
        speed = 0.001 * cls.frametime;

    if (!kb[KEY_STRAFE].active)
    {
        if (client->cgameMaxYawSpeed <= 0.0)
        {
            max = cl_yawspeed->current.value;
        }
        else
        {
            if ((client->cgameMaxYawSpeed - cl_yawspeed->current.value) < 0.0)
                max = client->cgameMaxYawSpeed;
            else
                max = cl_yawspeed->current.value;
        }

        client->viewangles[YAW] -= CL_KeyState(&kb[KEY_RIGHT]) * (speed * max);
        client->viewangles[YAW] += CL_KeyState(&kb[KEY_LEFT]) * (speed * max);
    }

    if (client->cgameMaxPitchSpeed <= 0.0)
    {
        max = cl_pitchspeed->current.value;
    }
    else
    {
        if ((client->cgameMaxPitchSpeed - cl_pitchspeed->current.value)< 0.0)
            max = client->cgameMaxPitchSpeed;
        else
            max = cl_pitchspeed->current.value;
    }

    client->viewangles[PITCH] -= CL_KeyState(&kb[KEY_LOOKUP]) * (speed * max);
    client->viewangles[PITCH] += CL_KeyState(&kb[KEY_LOOKDOWN]) * (speed * max);
}

float __cdecl CL_KeyState(kbutton_t *key)
{
    signed int msec; // [esp+Ch] [ebp-4h]

    msec = key->msec;
    key->msec = 0;
    if (key->active)
    {
        if (key->downtime)
            msec += com_frameTime - key->downtime;
        else
            msec = com_frameTime;
        key->downtime = com_frameTime;
    }

    if (msec <= 0)
        return 0.0f;

    if (msec >= frame_msec)
        return 1.0f;

    iassert(frame_msec);

    return (float)((float)msec / (float)frame_msec);
}

void __cdecl CL_KeyMove(int localClientNum, usercmd_s *cmd)
{
    int side; // [esp+3Ch] [ebp-10h]
    kbutton_t *kb; // [esp+44h] [ebp-8h]
    int forward; // [esp+48h] [ebp-4h]

    //CL_GetLocalClientGlobals(localClientNum); // unused call
    if (playersKb[localClientNum][KEY_PRONE].active || playersKb[localClientNum][KEY_DOWN].active)
    {
        if (playersKb[localClientNum][KEY_PRONE].active)
        {
            cmd->buttons |= BUTTON_PRONE;
            cmd->buttons = cmd->buttons & ~BUTTON_CROUCH;
        }
        else
        {
            cmd->buttons |= BUTTON_CROUCH;
            cmd->buttons = cmd->buttons & ~BUTTON_PRONE;
        }
        cmd->buttons |= BUTTON_TEMP_STANCE;
    }
    else
    {
        CL_StanceButtonUpdate(localClientNum);
        CL_AddCurrentStanceToCmd(localClientNum, cmd);
    }

    kb = playersKb[localClientNum];

    if (kb[KEY_SPEED].active == !CL_GetLocalClientGlobals(localClientNum)->usingAds)
        cmd->buttons = cmd->buttons | BUTTON_ADS;
    else
        cmd->buttons = cmd->buttons & ~BUTTON_ADS;

    forward = 0;
    side = 0;
    //up = 0;

    side += (int)(CL_KeyState(&kb[KEY_MOVERIGHT]) * 127.0f);
    side -= (int)(CL_KeyState(&kb[KEY_MOVELEFT]) * 127.0f);
    forward += (int)(CL_KeyState(&kb[KEY_FORWARD]) * 127.0f);
    forward -= (int)(CL_KeyState(&kb[KEY_BACK]) * 127.0f);

    if (!kb[KEY_BACK].active)
    {
        if (kb[KEY_SPRINT].active || kb[KEY_SPRINT].wasPressed)
        {
            cmd->buttons |= BUTTON_SPRINT;
            kb[KEY_SPRINT].wasPressed = 0;
        }
        else
        {
            cmd->buttons &= ~BUTTON_SPRINT;
        }
    }

    if (kb[KEY_STRAFE].active && (cmd->buttons & BUTTON_SPRINT) == 0)
    {
        side += (int)(CL_KeyState(&kb[KEY_RIGHT]) * (double)127);
        side -= (int)(CL_KeyState(&kb[KEY_LEFT]) * (double)127);
    }
    cmd->forwardmove = ClampChar(forward);
    cmd->rightmove = ClampChar(side);
    //cmd->upmove = ClampChar(up);
}

int __cdecl IN_IsTempStanceKeyActive(int localClientNum)
{
    return playersKb[localClientNum][KEY_PRONE].active || playersKb[localClientNum][KEY_DOWN].active;
}

void __cdecl CL_StanceButtonUpdate(int localClientNum)
{
    clientActive_t *LocalClientGlobals; // [esp+4h] [ebp-4h]

    iassert(!IN_IsTempStanceKeyActive(localClientNum));

    LocalClientGlobals = CL_GetLocalClientGlobals(localClientNum);
    if (LocalClientGlobals->stanceHeld
        && com_frameTime - LocalClientGlobals->stanceTime >= cl_stanceHoldTime->current.integer)
    {
        if (LocalClientGlobals->stancePosition == CL_STANCE_PRONE)
            LocalClientGlobals->stance = CL_STANCE_STAND;
        else
            LocalClientGlobals->stance = CL_STANCE_PRONE;
        LocalClientGlobals->stanceHeld = 0;
    }
}

void __cdecl CL_AddCurrentStanceToCmd(int localClientNum, usercmd_s *cmd)
{
    StanceState stance; // [esp+0h] [ebp-8h]
    clientActive_t *cl; // [esp+4h] [ebp-4h]

    cl = CL_GetLocalClientGlobals(localClientNum);
    stance = cl->stance;
    if (stance == CL_STANCE_CROUCH)
    {
        cmd->buttons |= BUTTON_CROUCH;
        cmd->buttons &= ~BUTTON_PRONE;
    }
    else if (stance == CL_STANCE_PRONE)
    {
        cmd->buttons |= BUTTON_PRONE;
        cmd->buttons &= ~BUTTON_CROUCH;
    }
    else
    {
        iassert(cl->stance == CL_STANCE_STAND);
        cmd->buttons &= ~BUTTON_PRONE;
        cmd->buttons &= ~BUTTON_CROUCH;
    }
    cmd->buttons &= ~BUTTON_TEMP_STANCE;
}

void __cdecl CL_MouseMove(int localClientNum, usercmd_s *cmd)
{
    float v2; // [esp+10h] [ebp-D4h]
    float v3; // [esp+14h] [ebp-D0h]
    float v4; // [esp+18h] [ebp-CCh]
    float v5; // [esp+24h] [ebp-C0h]
    float v6; // [esp+28h] [ebp-BCh]
    float v7; // [esp+2Ch] [ebp-B8h]
    float v8; // [esp+40h] [ebp-A4h]
    float v10; // [esp+58h] [ebp-8Ch]
    float v11; // [esp+5Ch] [ebp-88h]
    float v12; // [esp+60h] [ebp-84h]
    float v13; // [esp+64h] [ebp-80h]
    float v15; // [esp+80h] [ebp-64h]
    clientActive_t *LocalClientGlobals; // [esp+84h] [ebp-60h]
    float rate; // [esp+88h] [ebp-5Ch]
    float delta; // [esp+8Ch] [ebp-58h]
    float deltaa; // [esp+8Ch] [ebp-58h]
    AimInput aimInput; // [esp+90h] [ebp-54h] BYREF
    kbutton_t *kb; // [esp+C0h] [ebp-24h]
    float mx; // [esp+C4h] [ebp-20h] BYREF
    float my; // [esp+C8h] [ebp-1Ch] BYREF
    AimOutput aimOutput; // [esp+CCh] [ebp-18h] BYREF
    float cap; // [esp+DCh] [ebp-8h]
    float accelSensitivity; // [esp+E0h] [ebp-4h]

    LocalClientGlobals = CL_GetLocalClientGlobals(localClientNum);
    CL_GetMouseMovement(LocalClientGlobals, &mx, &my);
    if (frame_msec)
    {
        v15 = my * my + mx * mx;
        v8 = sqrt(v15);
        rate = v8 / (double)frame_msec;
        accelSensitivity = rate * cl_mouseAccel->current.value + cl_sensitivity->current.value;
        accelSensitivity = accelSensitivity * LocalClientGlobals->cgameFOVSensitivityScale;
        if (rate != 0.0 && cl_showMouseRate->current.enabled)
            Com_Printf(CON_CHANNEL_CLIENT, "%f : %f\n", rate, accelSensitivity);
        if ((LocalClientGlobals->snap.ps.pm_flags & PMF_FROZEN) == 0)
        {
            mx = mx * accelSensitivity;
            my = my * accelSensitivity;
            if (mx != 0.0 || my != 0.0)
            {
                kb = playersKb[localClientNum];
                if (kb[KEY_STRAFE].active)
                {
                    cmd->rightmove = ClampChar(SnapFloatToInt(mx * m_side->current.value) + cmd->rightmove);
                }
                else
                {
                    delta = m_yaw->current.value * mx;
                    if (LocalClientGlobals->cgameMaxYawSpeed > 0.0)
                    {
                        cap = (double)frame_msec * LocalClientGlobals->cgameMaxYawSpeed * EQUAL_EPSILON;
                        v7 = delta - cap;
                        if (v7 < 0.0)
                            v13 = delta;
                        else
                            v13 = cap;
                        v12 = -cap;
                        v6 = v12 - v13;
                        if (v6 < 0.0)
                            v5 = v13;
                        else
                            v5 = -cap;
                        delta = v5;
                    }
                    LocalClientGlobals->viewangles[1] = LocalClientGlobals->viewangles[1] - delta;
                }
                if ((kb[KEY_MLOOK].active || cl_freelook->current.enabled) && !kb[KEY_STRAFE].active)
                {
                    deltaa = m_pitch->current.value * my;
                    if (LocalClientGlobals->cgameMaxPitchSpeed > 0.0)
                    {
                        cap = (double)frame_msec * LocalClientGlobals->cgameMaxPitchSpeed * EQUAL_EPSILON;
                        v4 = deltaa - cap;
                        if (v4 < 0.0)
                            v11 = deltaa;
                        else
                            v11 = cap;
                        v10 = -cap;
                        v3 = v10 - v11;
                        if (v3 < 0.0)
                            v2 = v11;
                        else
                            v2 = -cap;
                        deltaa = v2;
                    }
                    LocalClientGlobals->viewangles[0] = LocalClientGlobals->viewangles[0] + deltaa;
                }
                else
                {
                    cmd->forwardmove = ClampChar(cmd->forwardmove - SnapFloatToInt(my * m_forward->current.value));
                }
            }
            aimInput.deltaTime = (double)cls.frametime * EQUAL_EPSILON;
            aimInput.pitch = LocalClientGlobals->viewangles[0];
            aimInput.pitchAxis = 0.0;
            aimInput.pitchMax = 0.0;
            aimInput.yaw = LocalClientGlobals->viewangles[1];
            aimInput.yawAxis = 0.0;
            aimInput.yawMax = 0.0;
            aimInput.forwardAxis = 0.0;
            aimInput.rightAxis = 0.0;
            aimInput.buttons = cmd->buttons;
            aimInput.localClientNum = 0;
            aimInput.ps = CG_GetPredictedPlayerState(0);
            AimAssist_UpdateMouseInput(&aimInput, &aimOutput);
            LocalClientGlobals->viewangles[0] = aimOutput.pitch;
            LocalClientGlobals->viewangles[1] = aimOutput.yaw;
            cmd->meleeChargeYaw = aimOutput.meleeChargeYaw;
            cmd->meleeChargeDist = aimOutput.meleeChargeDist;
        }
    }
}

void __cdecl CL_GetMouseMovement(clientActive_t *cl, float *mx, float *my)
{
    iassert(mx);
    iassert(my);

    if (m_filter->current.enabled)
    {
        *mx = (double)(cl->mouseDx[1] + cl->mouseDx[0]) * 0.5f;
        *my = (double)(cl->mouseDy[1] + cl->mouseDy[0]) * 0.5f;
    }
    else
    {
        *mx = (float)cl->mouseDx[cl->mouseIndex];
        *my = (double)cl->mouseDy[cl->mouseIndex];
    }

    cl->mouseIndex ^= 1u;
    cl->mouseDx[cl->mouseIndex] = 0;
    cl->mouseDy[cl->mouseIndex] = 0;
}

void __cdecl CL_CmdButtons(int localClientNum, usercmd_s *cmd)
{
    clientActive_t *LocalClientGlobals; // [esp+8h] [ebp-Ch]

    CL_UpdateCmdButton(localClientNum, &cmd->buttons, 14, BUTTON_ATTACK);
    CL_UpdateCmdButton(localClientNum, &cmd->buttons, 15, BUTTON_BREATH);
    CL_UpdateCmdButton(localClientNum, &cmd->buttons, 16, BUTTON_FRAG);
    CL_UpdateCmdButton(localClientNum, &cmd->buttons, 17, BUTTON_SMOKE);
    CL_UpdateCmdButton(localClientNum, &cmd->buttons, 18, BUTTON_MELEE);
    CL_UpdateCmdButton(localClientNum, &cmd->buttons, 19, BUTTON_USE);
    CL_UpdateCmdButton(localClientNum, &cmd->buttons, 20, BUTTON_RELOAD);
    CL_UpdateCmdButton(localClientNum, &cmd->buttons, 21, BUTTON_USE_RELOAD);
    CL_UpdateCmdButton(localClientNum, &cmd->buttons, 22, BUTTON_LEAN_LEFT);
    CL_UpdateCmdButton(localClientNum, &cmd->buttons, 23, BUTTON_LEAN_RIGHT);
    CL_UpdateCmdButton(localClientNum, &cmd->buttons, 24, BUTTON_PRONE);
    CL_UpdateCmdButton(localClientNum, &cmd->buttons, 25, BUTTON_CROUCH);
    CL_UpdateCmdButton(localClientNum, &cmd->buttons, 10, BUTTON_JUMP);
    CL_UpdateCmdButton(localClientNum, &cmd->buttons, 26, BUTTON_THROW);

    Key_IsCatcherActive(localClientNum, -1);

    if (clientUIActives[0].keyCatchers && !cl_bypassMouseInput->current.enabled && UI_GetActiveMenu(localClientNum) != UIMENU_SCOREBOARD)
        cmd->buttons |= BUTTON_LOC_SELECTING;

    if (CL_GetLocalClientConnectionState(localClientNum) > CA_CONNECTED)
    {
        LocalClientGlobals = CL_GetLocalClientGlobals(localClientNum);
        if (LocalClientGlobals->snap.ps.pm_type == PM_NOCLIP
            || LocalClientGlobals->snap.ps.pm_type == PM_UFO
            || LocalClientGlobals->snap.ps.pm_type == PM_SPECTATOR)
        {
            CL_UpdateCmdButton(localClientNum, &cmd->buttons, 12, BUTTON_JUMP);
        }
    }
    iassert(cmd->buttons < (1 << BUTTON_BIT_COUNT));
}

void __cdecl CL_FinishMove(int localClientNum, usercmd_s *cmd)
{
    int serverTime; // [esp+0h] [ebp-Ch]
    clientActive_t *LocalClientGlobals; // [esp+4h] [ebp-8h]
    int i; // [esp+8h] [ebp-4h]

    LocalClientGlobals = CL_GetLocalClientGlobals(localClientNum);
    cmd->weapon = LocalClientGlobals->cgameUserCmdWeapon;
    cmd->offHandIndex = LocalClientGlobals->cgameUserCmdOffHandIndex;
    if (LocalClientGlobals->serverTime - LocalClientGlobals->snap.serverTime > 5000)
        serverTime = LocalClientGlobals->snap.serverTime + 5000;
    else
        serverTime = LocalClientGlobals->serverTime;
    cmd->serverTime = serverTime;
    for (i = 0; i < 3; ++i)
        cmd->angles[i] = (uint16_t)(int)((LocalClientGlobals->viewangles[i] + LocalClientGlobals->cgameKickAngles[i])
            * 182.0444488525391);
    cmd->buttons |= LocalClientGlobals->cgameExtraButtons;
    LocalClientGlobals->cgameExtraButtons = 0;
    if (CG_VehLocalClientDriving(localClientNum))
    {
        cmd->angles[1] = (uint16_t)(int)(LocalClientGlobals->vehicleViewYaw * 182.0444488525391);
        cmd->angles[0] = (uint16_t)(int)(LocalClientGlobals->vehicleViewPitch * 182.0444488525391);
        cmd->angles[2] = 0;
    }
}

char __cdecl CG_HandleLocationSelectionInput(int localClientNum, usercmd_s *cmd)
{
    float v5; // [esp+28h] [ebp-30h]
    float v6; // [esp+2Ch] [ebp-2Ch]
    float v7; // [esp+30h] [ebp-28h]
    float v8; // [esp+34h] [ebp-24h]
    clientActive_t *LocalClientGlobals; // [esp+38h] [ebp-20h]
    float mapAspectRatio; // [esp+40h] [ebp-18h]
    float mx; // [esp+48h] [ebp-10h] BYREF
    float my; // [esp+4Ch] [ebp-Ch] BYREF
    float frametime; // [esp+50h] [ebp-8h]
    LocSelInputState locSelInputState; // [esp+54h] [ebp-4h]

    cg_s *cgameGlob = CG_GetLocalClientGlobals(localClientNum);

    if (cgameGlob->predictedPlayerState.locationSelectionInfo)
    {
        CL_AddCurrentStanceToCmd(localClientNum, cmd);
        cmd->buttons |= BUTTON_LOC_SELECTING;
        frametime = (double)cgameGlob->frametime * EQUAL_EPSILON;
        mapAspectRatio = cgameGlob->compassMapWorldSize[0] / cgameGlob->compassMapWorldSize[1];
        LocalClientGlobals = CL_GetLocalClientGlobals(localClientNum);
        CL_GetMouseMovement(LocalClientGlobals, &mx, &my);
        cgameGlob->selectedLocation[0] = mx * cg_mapLocationSelectionCursorSpeed->current.value * frametime * (float)0.1
            + cgameGlob->selectedLocation[0];
        cgameGlob->selectedLocation[1] = my
            * mapAspectRatio
            * cg_mapLocationSelectionCursorSpeed->current.value
            * frametime
            * (float)0.1
            + cgameGlob->selectedLocation[1];
        v8 = cgameGlob->selectedLocation[0];
        if (0.0 >= 1.0)
            MyAssertHandler("c:\\trees\\cod3\\src\\universal\\com_math.h", 533, 0, "%s", "min < max");
        if (v8 >= 0.0)
        {
            if (v8 <= 1.0)
                v7 = v8;
            else
                v7 = 1.0;
        }
        else
        {
            v7 = 0.0;
        }
        cgameGlob->selectedLocation[0] = v7;
        v6 = cgameGlob->selectedLocation[1];
        if (0.0 >= 1.0)
            MyAssertHandler("c:\\trees\\cod3\\src\\universal\\com_math.h", 533, 0, "%s", "min < max");
        if (v6 >= 0.0)
        {
            if (v6 <= 1.0)
                v5 = v6;
            else
                v5 = 1.0;
        }
        else
        {
            v5 = 0.0;
        }
        cgameGlob->selectedLocation[1] = v5;
        locSelInputState = playerKeys[localClientNum].locSelInputState;
        if (locSelInputState == LOC_SEL_INPUT_CONFIRM)
        {
            cmd->buttons |= BUTTON_LOC_CONFIRM;
            cmd->selectedLocation[0] = SnapFloatToInt(cgameGlob->selectedLocation[0] * 255.0f) + 0x80;
            cmd->selectedLocation[1] = SnapFloatToInt(cgameGlob->selectedLocation[1] * 255.0f) + 0x80;
        }
        else if (locSelInputState == LOC_SEL_INPUT_CANCEL)
        {
            cmd->buttons |= BUTTON_LOC_CANCEL;
        }
        return 1;
    }
    else
    {
        Key_RemoveCatcher(localClientNum, ~KEYCATCH_LOCATION_SELECTION);
        return 0;
    }
}

void __cdecl CL_Input(int localClientNum)
{
    if (CL_GetLocalClientConnectionState(localClientNum) == CA_ACTIVE)
    {
        JSG_ServiceNativeKeyPulse(localClientNum);
        IN_Frame();
        CL_CreateNewCommands(localClientNum);
    }
}

void __cdecl IN_TalkDown()
{
    IN_KeyDown(&playersKb[0][KEY_TALK]);
}

void __cdecl IN_TalkUp()
{
    IN_KeyUp(&playersKb[0][KEY_TALK]);
}

cmd_function_s IN_CenterView_VAR;
cmd_function_s IN_UpDown_VAR;
cmd_function_s IN_UpUp_VAR;
cmd_function_s IN_DownDown_VAR;
cmd_function_s IN_DownUp_VAR;
cmd_function_s IN_LeftDown_VAR;
cmd_function_s IN_LeftUp_VAR;
cmd_function_s IN_RightDown_VAR;
cmd_function_s IN_RightUp_VAR;
cmd_function_s IN_ForwardDown_VAR;
cmd_function_s IN_ForwardUp_VAR;
cmd_function_s IN_BackDown_VAR;
cmd_function_s IN_BackUp_VAR;
cmd_function_s IN_LookupDown_VAR;
cmd_function_s IN_LookupUp_VAR;
cmd_function_s IN_LookdownDown_VAR;
cmd_function_s IN_LookdownUp_VAR;
cmd_function_s IN_StrafeDown_VAR;
cmd_function_s IN_StrafeUp_VAR;
cmd_function_s IN_MoveleftDown_VAR;
cmd_function_s IN_MoveleftUp_VAR;
cmd_function_s IN_MoverightDown_VAR;
cmd_function_s IN_MoverightUp_VAR;
cmd_function_s IN_SpeedDown_VAR;
cmd_function_s IN_SpeedUp_VAR;
cmd_function_s IN_Attack_Down_VAR;
cmd_function_s IN_Attack_Up_VAR;
cmd_function_s IN_Melee_Down_VAR;
cmd_function_s IN_Melee_Up_VAR;
cmd_function_s IN_Breath_Down_VAR;
cmd_function_s IN_Breath_Up_VAR;
cmd_function_s IN_MeleeBreath_Down_VAR;
cmd_function_s IN_MeleeBreath_Up_VAR;
cmd_function_s IN_Frag_Down_VAR;
cmd_function_s IN_Frag_Up_VAR;
cmd_function_s IN_Smoke_Down_VAR;
cmd_function_s IN_Smoke_Up_VAR;
cmd_function_s IN_BreathSprint_Down_VAR;
cmd_function_s IN_BreathSprint_Up_VAR;
cmd_function_s IN_Activate_Down_VAR;
cmd_function_s IN_Activate_Up_VAR;
cmd_function_s IN_Reload_Down_VAR;
cmd_function_s IN_Reload_Up_VAR;
cmd_function_s IN_UseReload_Down_VAR;
cmd_function_s IN_UseReload_Up_VAR;
cmd_function_s IN_LeanLeft_Down_VAR;
cmd_function_s IN_LeanLeft_Up_VAR;
cmd_function_s IN_LeanRight_Down_VAR;
cmd_function_s IN_LeanRight_Up_VAR;
cmd_function_s IN_Prone_Down_VAR;
cmd_function_s IN_Prone_Up_VAR;
cmd_function_s IN_Stance_Down_VAR;
cmd_function_s IN_Stance_Up_VAR;
cmd_function_s IN_MLookDown_VAR;
cmd_function_s IN_MLookUp_VAR;
cmd_function_s IN_ToggleADS_VAR;
cmd_function_s IN_LeaveADS_VAR;
cmd_function_s IN_Throw_Down_VAR;
cmd_function_s IN_Throw_Up_VAR;
cmd_function_s IN_Speed_Throw_Down_VAR;
cmd_function_s IN_Speed_Throw_Up_VAR;
cmd_function_s IN_ToggleADS_Throw_Down_VAR;
cmd_function_s IN_ToggleADS_Throw_Up_VAR;
cmd_function_s IN_LowerStance_VAR;
cmd_function_s IN_RaiseStance_VAR;
cmd_function_s IN_ToggleCrouch_VAR;
cmd_function_s IN_ToggleProne_VAR;
cmd_function_s IN_GoProne_VAR;
cmd_function_s IN_GoCrouch_VAR;
cmd_function_s IN_GoStandDown_VAR;
cmd_function_s IN_GoStandUp_VAR;
cmd_function_s IN_TalkDown_VAR;
cmd_function_s IN_TalkUp_VAR;
cmd_function_s IN_SprintDown_VAR;
cmd_function_s IN_SprintUp_VAR;

// The MP input lifecycle owns this process-wide set of command nodes.
static const struct
{
    const char *name;
    void (__cdecl *handler)();
    cmd_function_s *node;
} gameplayInputCommands[] =
{
    { "jsg_nativekey", JSG_NativeKeyEvent_f, &s_jsgNativeKeyCommand },
    { "jsg_nativekeypulse", JSG_NativeKeyPulse_f, &s_jsgNativeKeyPulseCommand },
    { "jsg_nativemouse", JSG_NativeMousePulse_f, &s_jsgNativeMousePulseCommand },
    { "jsg_input", JSG_BackgroundInput_f, &s_jsgInputCommand },
    { "centerview", IN_CenterView, &IN_CenterView_VAR },
    { "+moveup", IN_UpDown, &IN_UpDown_VAR },
    { "-moveup", IN_UpUp, &IN_UpUp_VAR },
    { "+movedown", IN_DownDown, &IN_DownDown_VAR },
    { "-movedown", IN_DownUp, &IN_DownUp_VAR },
    { "+left", IN_LeftDown, &IN_LeftDown_VAR },
    { "-left", IN_LeftUp, &IN_LeftUp_VAR },
    { "+right", IN_RightDown, &IN_RightDown_VAR },
    { "-right", IN_RightUp, &IN_RightUp_VAR },
    { "+forward", IN_ForwardDown, &IN_ForwardDown_VAR },
    { "-forward", IN_ForwardUp, &IN_ForwardUp_VAR },
    { "+back", IN_BackDown, &IN_BackDown_VAR },
    { "-back", IN_BackUp, &IN_BackUp_VAR },
    { "+lookup", IN_LookupDown, &IN_LookupDown_VAR },
    { "-lookup", IN_LookupUp, &IN_LookupUp_VAR },
    { "+lookdown", IN_LookdownDown, &IN_LookdownDown_VAR },
    { "-lookdown", IN_LookdownUp, &IN_LookdownUp_VAR },
    { "+strafe", IN_StrafeDown, &IN_StrafeDown_VAR },
    { "-strafe", IN_StrafeUp, &IN_StrafeUp_VAR },
    { "+moveleft", IN_MoveleftDown, &IN_MoveleftDown_VAR },
    { "-moveleft", IN_MoveleftUp, &IN_MoveleftUp_VAR },
    { "+moveright", IN_MoverightDown, &IN_MoverightDown_VAR },
    { "-moveright", IN_MoverightUp, &IN_MoverightUp_VAR },
    { "+speed", IN_SpeedDown, &IN_SpeedDown_VAR },
    { "-speed", IN_SpeedUp, &IN_SpeedUp_VAR },
    { "+attack", IN_Attack_Down, &IN_Attack_Down_VAR },
    { "-attack", IN_Attack_Up, &IN_Attack_Up_VAR },
    { "+melee", IN_Melee_Down, &IN_Melee_Down_VAR },
    { "-melee", IN_Melee_Up, &IN_Melee_Up_VAR },
    { "+holdbreath", IN_Breath_Down, &IN_Breath_Down_VAR },
    { "-holdbreath", IN_Breath_Up, &IN_Breath_Up_VAR },
    { "+melee_breath", IN_MeleeBreath_Down, &IN_MeleeBreath_Down_VAR },
    { "-melee_breath", IN_MeleeBreath_Up, &IN_MeleeBreath_Up_VAR },
    { "+frag", IN_Frag_Down, &IN_Frag_Down_VAR },
    { "-frag", IN_Frag_Up, &IN_Frag_Up_VAR },
    { "+smoke", IN_Smoke_Down, &IN_Smoke_Down_VAR },
    { "-smoke", IN_Smoke_Up, &IN_Smoke_Up_VAR },
    { "+breath_sprint", IN_BreathSprint_Down, &IN_BreathSprint_Down_VAR },
    { "-breath_sprint", IN_BreathSprint_Up, &IN_BreathSprint_Up_VAR },
    { "+activate", IN_Activate_Down, &IN_Activate_Down_VAR },
    { "-activate", IN_Activate_Up, &IN_Activate_Up_VAR },
    { "+reload", IN_Reload_Down, &IN_Reload_Down_VAR },
    { "-reload", IN_Reload_Up, &IN_Reload_Up_VAR },
    { "+usereload", IN_UseReload_Down, &IN_UseReload_Down_VAR },
    { "-usereload", IN_UseReload_Up, &IN_UseReload_Up_VAR },
    { "+leanleft", IN_LeanLeft_Down, &IN_LeanLeft_Down_VAR },
    { "-leanleft", IN_LeanLeft_Up, &IN_LeanLeft_Up_VAR },
    { "+leanright", IN_LeanRight_Down, &IN_LeanRight_Down_VAR },
    { "-leanright", IN_LeanRight_Up, &IN_LeanRight_Up_VAR },
    { "+prone", IN_Prone_Down, &IN_Prone_Down_VAR },
    { "-prone", IN_Prone_Up, &IN_Prone_Up_VAR },
    { "+stance", IN_Stance_Down, &IN_Stance_Down_VAR },
    { "-stance", IN_Stance_Up, &IN_Stance_Up_VAR },
    { "+mlook", IN_MLookDown, &IN_MLookDown_VAR },
    { "-mlook", IN_MLookUp, &IN_MLookUp_VAR },
    { "toggleads", IN_ToggleADS, &IN_ToggleADS_VAR },
    { "leaveads", IN_LeaveADS, &IN_LeaveADS_VAR },
    { "+throw", IN_Throw_Down, &IN_Throw_Down_VAR },
    { "-throw", IN_Throw_Up, &IN_Throw_Up_VAR },
    { "+speed_throw", IN_Speed_Throw_Down, &IN_Speed_Throw_Down_VAR },
    { "-speed_throw", IN_Speed_Throw_Up, &IN_Speed_Throw_Up_VAR },
    { "+toggleads_throw", IN_ToggleADS_Throw_Down, &IN_ToggleADS_Throw_Down_VAR },
    { "-toggleads_throw", IN_ToggleADS_Throw_Up, &IN_ToggleADS_Throw_Up_VAR },
    { "lowerstance", IN_LowerStance, &IN_LowerStance_VAR },
    { "raisestance", IN_RaiseStance, &IN_RaiseStance_VAR },
    { "togglecrouch", IN_ToggleCrouch, &IN_ToggleCrouch_VAR },
    { "toggleprone", IN_ToggleProne, &IN_ToggleProne_VAR },
    { "goprone", IN_GoProne, &IN_GoProne_VAR },
    { "gocrouch", IN_GoCrouch, &IN_GoCrouch_VAR },
    { "+gostand", IN_GoStandDown, &IN_GoStandDown_VAR },
    { "-gostand", IN_GoStandUp, &IN_GoStandUp_VAR },
    { "+talk", IN_TalkDown, &IN_TalkDown_VAR },
    { "-talk", IN_TalkUp, &IN_TalkUp_VAR },
    { "+sprint", IN_SprintDown, &IN_SprintDown_VAR },
    { "-sprint", IN_SprintUp, &IN_SprintUp_VAR },
};

void __cdecl CL_InitInput()
{
    if (s_mpInputHandlersInitialized)
        return;

    CL_InitGamepad();
    DvarLimits min;
    Dvar_RegisterBool("iw3_inputDiagnostics", false, DVAR_NOFLAG,
        "Enable bounded campaign input tracing and native SE_KEY diagnostic events");
    for (const auto &command : gameplayInputCommands)
        Cmd_AddCommandInternal(command.name, command.handler, command.node);
    min.value.max = 1.0f;
    min.value.min = 0.000099999997f;
    cl_analog_attack_threshold = Dvar_RegisterFloat(
        "cl_analog_attack_threshold",
        0.80000001f,
        min,
        DVAR_NOFLAG,
        "The threshold before firing");
    cl_stanceHoldTime = Dvar_RegisterInt(
        "cl_stanceHoldTime",
        300,
        (DvarLimits)0x3E800000000LL,
        DVAR_NOFLAG,
        "The time to hold the stance button before the player goes prone");
    cl_nodelta = Dvar_RegisterBool("cl_nodelta", false, DVAR_NOFLAG, "The server does not send snapshot deltas");
    s_mpInputHandlersInitialized = true;
    if (JSG_InputDiagnosticsEnabled())
        Com_Printf(CON_CHANNEL_SYSTEM,
            "IW3 inputdiag registration complete: +forward=%d +attack=%d +moveup=%d +reload=%d +activate=%d +prone=%d +gostand=%d +sprint=%d.\n",
            Cmd_FindCommand("+forward") == &IN_ForwardDown_VAR,
            Cmd_FindCommand("+attack") == &IN_Attack_Down_VAR,
            Cmd_FindCommand("+moveup") == &IN_UpDown_VAR,
            Cmd_FindCommand("+reload") == &IN_Reload_Down_VAR,
            Cmd_FindCommand("+activate") == &IN_Activate_Down_VAR,
            Cmd_FindCommand("+prone") == &IN_Prone_Down_VAR,
            Cmd_FindCommand("+gostand") == &IN_GoStandDown_VAR,
            Cmd_FindCommand("+sprint") == &IN_SprintDown_VAR);
}

void __cdecl IN_MLookDown()
{
    playersKb[0][KEY_MLOOK].active = 1;
}

void __cdecl IN_MLookUp()
{
    if (clientUIActives[0].connectionState >= CA_CONNECTED)
    {
        playersKb[0][KEY_MLOOK].active = 0;
        if (!cl_freelook->current.enabled)
            IN_CenterView();
    }
}

void __cdecl IN_UpDown()
{
    StanceState stance; // [esp+0h] [ebp-10h]
    bool v1; // [esp+4h] [ebp-Ch]
    clientActive_t *LocalClientGlobals; // [esp+8h] [ebp-8h]

    IN_KeyDown(&playersKb[0][KEY_UP]);
    v1 = playersKb[0][KEY_PRONE].active || playersKb[0][KEY_DOWN].active;
    if (!v1 && clientUIActives[0].connectionState >= CA_CONNECTED)
    {
        LocalClientGlobals = CL_GetLocalClientGlobals(0);
        stance = LocalClientGlobals->stance;
        if (stance == CL_STANCE_CROUCH)
        {
            LocalClientGlobals->stance = CL_STANCE_STAND;
        }
        else if (stance == CL_STANCE_PRONE)
        {
            LocalClientGlobals->stance = CL_STANCE_CROUCH;
        }
        else
        {
            if (LocalClientGlobals->stance)
                MyAssertHandler(".\\client_mp\\cl_input.cpp", 324, 1, "%s", "cl->stance == CL_STANCE_STAND");
            IN_KeyDown(&playersKb[0][KEY_MOVEUP]);
        }
    }
}

void __cdecl IN_KeyDown(kbutton_t *b)
{
    const char *c; // [esp+0h] [ebp-8h]
    const char *ca; // [esp+0h] [ebp-8h]
    int k; // [esp+4h] [ebp-4h]

    c = Cmd_Argv(1);
    if (*c)
        k = atoi(c);
    else
        k = -1;
    if (k != b->down[0] && k != b->down[1])
    {
        if (b->down[0])
        {
            if (b->down[1])
            {
                Com_Printf(CON_CHANNEL_CLIENT, "Three keys down for a button!\n");
                return;
            }
            b->down[1] = k;
        }
        else
        {
            b->down[0] = k;
        }
        if (!b->active)
        {
            ca = Cmd_Argv(2);
            b->downtime = atoi(ca);
            b->active = 1;
            b->wasPressed = 1;
        }
    }

    if (JSG_InputDiagnosticsEnabled())
        Com_Printf(CON_CHANNEL_SYSTEM,
            "IW3 inputdiag button down: command=%s keynum=%d buttonIndex=%d active=%d wasPressed=%d\n",
            Cmd_Argv(0), k, (int)(b - &playersKb[0][0]), b->active, b->wasPressed);
}

void __cdecl IN_UpUp()
{
    IN_KeyUp(&playersKb[0][KEY_UP]);
    IN_KeyUp(&playersKb[0][KEY_MOVEUP]);
}

void __cdecl IN_KeyUp(kbutton_t *b)
{
    uint32_t v1; // edx
    const char *c; // [esp+0h] [ebp-Ch]
    const char *ca; // [esp+0h] [ebp-Ch]
    uint32_t uptime; // [esp+4h] [ebp-8h]
    int k; // [esp+8h] [ebp-4h]

    c = Cmd_Argv(1);
    if (!*c)
    {
        b->down[1] = 0;
        b->down[0] = 0;
        b->active = 0;
        return;
    }
    k = atoi(c);
    if (b->down[0] == k)
    {
        b->down[0] = 0;
    }
    else
    {
        if (b->down[1] != k)
            return;
        b->down[1] = 0;
    }
    if (!b->down[0] && !b->down[1])
    {
        b->active = 0;
        ca = Cmd_Argv(2);
        uptime = atoi(ca);
        if (uptime)
            v1 = b->msec + uptime - b->downtime;
        else
            v1 = b->msec + (frame_msec >> 1);
        b->msec = v1;
        b->active = 0;
    }
}

void __cdecl IN_DownDown()
{
    IN_KeyDown(&playersKb[0][KEY_DOWN]);
}

void __cdecl IN_DownUp()
{
    IN_KeyUp(&playersKb[0][KEY_DOWN]);
}

void __cdecl IN_LeftDown()
{
    IN_KeyDown(&playersKb[0][KEY_LEFT]);
}

void __cdecl IN_LeftUp()
{
    IN_KeyUp(&playersKb[0][KEY_LEFT]);
}

void __cdecl IN_RightDown()
{
    IN_KeyDown(&playersKb[0][KEY_RIGHT]);
}

void __cdecl IN_RightUp()
{
    IN_KeyUp(&playersKb[0][KEY_RIGHT]);
}

void __cdecl IN_ForwardDown()
{
    IN_KeyDown(&playersKb[0][KEY_FORWARD]);
}

void __cdecl IN_ForwardUp()
{
    IN_KeyUp(&playersKb[0][KEY_FORWARD]);
}

void __cdecl IN_BackDown()
{
    IN_KeyDown(&playersKb[0][KEY_BACK]);
}

void __cdecl IN_BackUp()
{
    IN_KeyUp(&playersKb[0][KEY_BACK]);
}

void __cdecl IN_LookupDown()
{
    IN_KeyDown(&playersKb[0][KEY_LOOKUP]);
}

void __cdecl IN_LookupUp()
{
    IN_KeyUp(&playersKb[0][KEY_LOOKUP]);
}

void __cdecl IN_LookdownDown()
{
    IN_KeyDown(&playersKb[0][KEY_LOOKDOWN]);
}

void __cdecl IN_LookdownUp()
{
    IN_KeyUp(&playersKb[0][KEY_LOOKDOWN]);
}

void __cdecl IN_MoveleftDown()
{
    IN_KeyDown(&playersKb[0][KEY_MOVELEFT]);
}

void __cdecl IN_MoveleftUp()
{
    IN_KeyUp(&playersKb[0][KEY_MOVELEFT]);
}

void __cdecl IN_MoverightDown()
{
    IN_KeyDown(&playersKb[0][KEY_MOVERIGHT]);
}

void __cdecl IN_MoverightUp()
{
    IN_KeyUp(&playersKb[0][KEY_MOVERIGHT]);
}

void __cdecl IN_SpeedDown()
{
    if (clientUIActives[0].connectionState >= CA_CONNECTED)
    {
        CL_GetLocalClientGlobals(0)->usingAds = 0;
        IN_KeyDown(&playersKb[0][KEY_SPEED]);
    }
}

void __cdecl IN_SpeedUp()
{
    if (clientUIActives[0].connectionState >= CA_CONNECTED)
    {
        CL_GetLocalClientGlobals(0)->usingAds = 0;
        IN_KeyUp(&playersKb[0][KEY_SPEED]);
    }
}

void __cdecl IN_StrafeDown()
{
    IN_KeyDown(&playersKb[0][KEY_STRAFE]);
}

void __cdecl IN_StrafeUp()
{
    IN_KeyUp(&playersKb[0][KEY_STRAFE]);
}

void __cdecl IN_Attack_Down()
{
    IN_KeyDown(&playersKb[0][KEY_ATTACK]);
}

void __cdecl IN_Attack_Up()
{
    IN_KeyUp(&playersKb[0][KEY_ATTACK]);
}

void __cdecl IN_Breath_Down()
{
    IN_KeyDown(&playersKb[0][KEY_BREATH]);
}

void __cdecl IN_Breath_Up()
{
    IN_KeyUp(&playersKb[0][KEY_BREATH]);
}

void __cdecl IN_MeleeBreath_Down()
{
    IN_KeyDown(&playersKb[0][KEY_MELEE]);
    IN_KeyDown(&playersKb[0][KEY_BREATH]);
}

void __cdecl IN_MeleeBreath_Up()
{
    IN_KeyUp(&playersKb[0][KEY_MELEE]);
    IN_KeyUp(&playersKb[0][KEY_BREATH]);
}

void __cdecl IN_Frag_Down()
{
    IN_KeyDown(&playersKb[0][KEY_FRAG]);
}

void __cdecl IN_Frag_Up()
{
    IN_KeyUp(&playersKb[0][KEY_FRAG]);
}

void __cdecl IN_Smoke_Down()
{
    IN_KeyDown(&playersKb[0][KEY_SMOKE]);
}

void __cdecl IN_Smoke_Up()
{
    IN_KeyUp(&playersKb[0][KEY_SMOKE]);
}

void __cdecl IN_BreathSprint_Down()
{
    IN_KeyDown(&playersKb[0][KEY_BREATH]);
    IN_KeyDown(&playersKb[0][KEY_SPRINT]);
}

void __cdecl IN_BreathSprint_Up()
{
    IN_KeyUp(&playersKb[0][KEY_BREATH]);
    IN_KeyUp(&playersKb[0][KEY_SPRINT]);
}

void __cdecl IN_Melee_Down()
{
    IN_KeyDown(&playersKb[0][KEY_MELEE]);
}

void __cdecl IN_Melee_Up()
{
    IN_KeyUp(&playersKb[0][KEY_MELEE]);
}

void __cdecl IN_Activate_Down()
{
    IN_KeyDown(&playersKb[0][KEY_ACTIVATE]);
}

void __cdecl IN_Activate_Up()
{
    IN_KeyUp(&playersKb[0][KEY_ACTIVATE]);
}

void __cdecl IN_Reload_Down()
{
    IN_KeyDown(&playersKb[0][KEY_RELOAD]);
}

void __cdecl IN_Reload_Up()
{
    IN_KeyUp(&playersKb[0][KEY_RELOAD]);
}

void __cdecl IN_UseReload_Down()
{
    IN_KeyDown(&playersKb[0][KEY_USERELOAD]);
}

void __cdecl IN_UseReload_Up()
{
    IN_KeyUp(&playersKb[0][KEY_USERELOAD]);
}

void __cdecl IN_LeanLeft_Down()
{
    IN_KeyDown(&playersKb[0][KEY_LEANLEFT]);
}

void __cdecl IN_LeanLeft_Up()
{
    IN_KeyUp(&playersKb[0][KEY_LEANLEFT]);
}

void __cdecl IN_LeanRight_Down()
{
    IN_KeyDown(&playersKb[0][KEY_LEANRIGHT]);
}

void __cdecl IN_LeanRight_Up()
{
    IN_KeyUp(&playersKb[0][KEY_LEANRIGHT]);
}

void __cdecl IN_Prone_Down()
{
    IN_KeyDown(&playersKb[0][KEY_PRONE]);
}

void __cdecl IN_Prone_Up()
{
    IN_KeyUp(&playersKb[0][KEY_PRONE]);
}

void __cdecl IN_Stance_Down()
{
    bool v0; // [esp+0h] [ebp-Ch]
    clientActive_t *LocalClientGlobals; // [esp+4h] [ebp-8h]

    v0 = playersKb[0][KEY_PRONE].active || playersKb[0][KEY_DOWN].active;
    if (!v0 && clientUIActives[0].connectionState >= CA_CONNECTED)
    {
        LocalClientGlobals = CL_GetLocalClientGlobals(0);
        LocalClientGlobals->stanceHeld = 1;
        LocalClientGlobals->stancePosition = LocalClientGlobals->stance;
        LocalClientGlobals->stanceTime = com_frameTime;
        if (LocalClientGlobals->stancePosition != CL_STANCE_CROUCH)
            LocalClientGlobals->stance = CL_STANCE_CROUCH;
    }
}

void __cdecl IN_Stance_Up()
{
    bool v0; // [esp+0h] [ebp-Ch]
    clientActive_t *LocalClientGlobals; // [esp+4h] [ebp-8h]

    v0 = playersKb[0][KEY_PRONE].active || playersKb[0][KEY_DOWN].active;
    if (!v0 && clientUIActives[0].connectionState >= CA_CONNECTED)
    {
        LocalClientGlobals = CL_GetLocalClientGlobals(0);
        if (LocalClientGlobals->stanceHeld && LocalClientGlobals->stancePosition == CL_STANCE_CROUCH)
            LocalClientGlobals->stance = CL_STANCE_STAND;
        LocalClientGlobals->stanceHeld = 0;
    }
}

void __cdecl IN_ToggleADS()
{
    clientActive_t *LocalClientGlobals; // edx

    if (clientUIActives[0].connectionState >= CA_CONNECTED)
    {
        LocalClientGlobals = CL_GetLocalClientGlobals(0);
        LocalClientGlobals->usingAds = !LocalClientGlobals->usingAds;
    }
}

void __cdecl IN_LeaveADS()
{
    if (clientUIActives[0].connectionState >= CA_CONNECTED)
        CL_GetLocalClientGlobals(0)->usingAds = 0;
}

void __cdecl IN_Throw_Down()
{
    IN_KeyDown(&playersKb[0][KEY_THROW]);
}

void __cdecl IN_Throw_Up()
{
    IN_KeyUp(&playersKb[0][KEY_THROW]);
}

void __cdecl IN_ToggleADS_Throw_Down()
{
    IN_ToggleADS();
    IN_Throw_Down();
}

void __cdecl IN_ToggleADS_Throw_Up()
{
    IN_Throw_Up();
}

void __cdecl IN_Speed_Throw_Down()
{
    IN_SpeedDown();
    IN_Throw_Down();
}

void __cdecl IN_Speed_Throw_Up()
{
    IN_SpeedUp();
    IN_Throw_Up();
}

void __cdecl IN_LowerStance()
{
    StanceState stance; // [esp+0h] [ebp-10h]
    clientActive_t *LocalClientGlobals; // [esp+8h] [ebp-8h]

    if (clientUIActives[0].connectionState >= CA_CONNECTED && !playersKb[0][KEY_PRONE].active && !playersKb[0][KEY_DOWN].active)
    {
        LocalClientGlobals = CL_GetLocalClientGlobals(0);
        stance = LocalClientGlobals->stance;
        if (stance)
        {
            if (stance == CL_STANCE_CROUCH)
            {
                LocalClientGlobals->stance = CL_STANCE_PRONE;
            }
            else if (LocalClientGlobals->stance != CL_STANCE_PRONE)
            {
                MyAssertHandler(".\\client_mp\\cl_input.cpp", 881, 1, "%s", "cl->stance == CL_STANCE_PRONE");
            }
        }
        else
        {
            LocalClientGlobals->stance = CL_STANCE_CROUCH;
        }
    }
}

void __cdecl IN_RaiseStance()
{
    StanceState stance; // [esp+0h] [ebp-10h]
    clientActive_t *LocalClientGlobals; // [esp+8h] [ebp-8h]

    if (clientUIActives[0].connectionState >= CA_CONNECTED && !playersKb[0][KEY_PRONE].active && !playersKb[0][KEY_DOWN].active)
    {
        LocalClientGlobals = CL_GetLocalClientGlobals(0);
        stance = LocalClientGlobals->stance;
        if (stance == CL_STANCE_CROUCH)
        {
            LocalClientGlobals->stance = CL_STANCE_STAND;
        }
        else if (stance == CL_STANCE_PRONE)
        {
            LocalClientGlobals->stance = CL_STANCE_CROUCH;
        }
        else if (LocalClientGlobals->stance)
        {
            MyAssertHandler(".\\client_mp\\cl_input.cpp", 910, 1, "%s", "cl->stance == CL_STANCE_STAND");
        }
    }
}

void __cdecl IN_ToggleCrouch()
{
    CL_ToggleStance(0, CL_STANCE_CROUCH);
}

void __cdecl CL_ToggleStance(int localClientNum, StanceState preferredStance)
{
    clientActive_t *LocalClientGlobals; // edx

    if (!playersKb[localClientNum][KEY_PRONE].active && !playersKb[localClientNum][KEY_DOWN].active)
    {
        LocalClientGlobals = CL_GetLocalClientGlobals(localClientNum);
        LocalClientGlobals->stance = preferredStance != LocalClientGlobals->stance ? preferredStance : CL_STANCE_STAND;
    }
}

void __cdecl IN_ToggleProne()
{
    CL_ToggleStance(0, CL_STANCE_PRONE);
}

void __cdecl IN_GoProne()
{
    CL_SetStance(0, CL_STANCE_PRONE);
}

void __cdecl IN_GoCrouch()
{
    CL_SetStance(0, CL_STANCE_CROUCH);
}

void __cdecl IN_GoStandDown()
{
    if (clientUIActives[0].connectionState >= CA_CONNECTED)
    {
        IN_KeyDown(&playersKb[0][KEY_UP]);
        if (CL_GetLocalClientGlobals(0)->stance)
            CL_SetStance(0, CL_STANCE_STAND);
        else
            IN_KeyDown(&playersKb[0][KEY_MOVEUP]);
    }
}

void __cdecl IN_GoStandUp()
{
    if (clientUIActives[0].connectionState >= CA_CONNECTED)
    {
        IN_KeyUp(&playersKb[0][KEY_UP]);
        IN_KeyUp(&playersKb[0][KEY_MOVEUP]);
    }
}

void __cdecl IN_SprintDown()
{
    IN_KeyDown(&playersKb[0][KEY_SPRINT]);
}

void __cdecl IN_SprintUp()
{
    IN_KeyUp(&playersKb[0][KEY_SPRINT]);
}

void __cdecl CL_ShutdownInput()
{
    if (JSG_InputDiagnosticsEnabled())
        Com_Printf(CON_CHANNEL_SYSTEM,
            "IW3 inputdiag input shutdown: +forward=%d +attack=%d initialized=%d.\n",
            Cmd_FindCommand("+forward") == &IN_ForwardDown_VAR,
            Cmd_FindCommand("+attack") == &IN_Attack_Down_VAR,
            s_mpInputHandlersInitialized ? 1 : 0);
    s_mpInputHandlersInitialized = false;
    s_jsgInputUntil = s_jsgForward = s_jsgRight = s_jsgButtons = 0;
    JSG_ClearNativeKeyPulses(true);
    for (const auto &command : gameplayInputCommands)
        Cmd_RemoveCommand(command.name);
}

void __cdecl CL_ClearKeys(int localClientNum)
{
    if (localClientNum == 0)
    {
        s_jsgInputUntil = s_jsgForward = s_jsgRight = s_jsgButtons = 0;
        JSG_ReleaseActiveNativeKeyPulses();
    }
    memset((uint8_t *)playersKb[localClientNum], 0, sizeof(kbutton_t[30]));
}

