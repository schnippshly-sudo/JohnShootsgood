#include <universal/q_shared.h>
#include "qcommon.h"

#ifdef KISAK_MP
#include <game_mp/iw3_campaign_coop.h>
#endif

#include "cmd.h"
#include "threads.h"
#include "../win32/win_local.h"
#ifdef KISAK_UNIFIED_RUNTIME
#include <unified/unified_runtime_internal.h>
#endif

#include <universal/com_memory.h>
#include <client/client.h>
#include <win32/win_net_debug.h>
#include <bgame/bg_local.h>
#include <script/scr_debugger.h>
#include "com_bsp.h"
#include "com_playerprofile.h"
#include <universal/com_files.h>
#include <stringed/stringed_hooks.h>
#include "files.h"
#include <gfx_d3d/r_rendercmds.h>
#include <script/scr_vm.h>
#include <gfx_d3d/r_init.h>
#include <EffectsCore/fx_system.h>
#include <database/database.h>
#include <universal/com_constantconfigstrings.h>
#include <universal/physicalmemory.h>
#include <win32/win_storage.h>
#include <buildnumber.h>
#include <win32/win_net.h>
#include <xanim/dobj.h>
#include <sound/snd_local.h>
#include <script/scr_animtree.h>
#include <gfx_d3d/r_scene.h>
#include <ragdoll/ragdoll.h>
#include <devgui/devgui.h>
#include <server/sv_game.h>
#include <gfx_d3d/r_workercmds.h>

// Set by Unified_Frontend_f for a bounded trace window so a stalled switch can
// be located inside the main frame without flooding normal gameplay logs.
volatile LONG g_unifiedFrontendTraceFrames = 0;
#include <universal/com_convexhull.h>
#include <gfx_d3d/r_dvars.h>
#include "mem_track.h"
#include <universal/profile.h>

#ifdef KISAK_UNIFIED_RUNTIME
#include <unified/unified_runtime_internal.h>
#endif

#include <setjmp.h>
#include <deque>
#include <mutex>
#include <chrono>
#include <fstream>
#include <cstdlib>
#if defined(KISAK_MP) && defined(KISAK_UNIFIED_T5_PROVIDER)
#include <qcommon/t5_world_dispatch.h>
#endif
#include "remote_log_buffer.h"


#ifdef KISAK_SP
#include <game/g_local.h>
#include <server/sv_public.h>
#include <universal/q_parse.h>
#include <ui/ui.h>
#include <client/cl_demo.h>
#include <client/cl_scrn.h>
#elif KISAK_MP
#include <game_mp/g_public_mp.h>
#include <client_mp/client_mp.h>
#include <server_mp/server_mp.h>
#include <database/db_t4_collision.h>
#include <database/db_t4_oat_adapter.h>
#endif

int marker_common;

int com_expectedHunkUsage;

int com_skelTimeStamp;
uint32_t com_errorPrintsCount;
float com_timescaleValue;
//00751450       struct _iobuf* debuglogfile 82f01450     common.obj
int com_fixedConsolePosition;
int com_errorEntered;
int com_frameNumber;
int com_consoleLogOpenFailed;
int com_missingAssetOpenFailed;
int com_frameTime;

namespace
{
struct RemoteLogLine
{
	uint64_t sequence;
	std::string text;
};
std::mutex g_remoteLogMutex;
std::deque<RemoteLogLine> g_remoteLogLines;
uint64_t g_remoteLogSequence = 0;
size_t g_remoteLogBytes = 0;
constexpr size_t kRemoteLogMaxLines = 2048;
constexpr size_t kRemoteLogMaxBytes = 512 * 1024;
constexpr size_t kRemoteLogMaxLineBytes = 8192;
}

void Com_RemoteLogAppend(const char *message)
{
	if (!message || !message[0])
		return;
	std::string line(message, (std::min)(std::strlen(message), kRemoteLogMaxLineBytes));
	std::lock_guard<std::mutex> lock(g_remoteLogMutex);
	g_remoteLogBytes += line.size();
	g_remoteLogLines.push_back({++g_remoteLogSequence, std::move(line)});
	while (g_remoteLogLines.size() > kRemoteLogMaxLines || g_remoteLogBytes > kRemoteLogMaxBytes)
	{
		g_remoteLogBytes -= g_remoteLogLines.front().text.size();
		g_remoteLogLines.pop_front();
	}
}

void Com_RemoteLogCopy(uint64_t afterSequence, uint32_t lineLimit, char *output, uint32_t outputCapacity,
	uint64_t *nextSequence, bool *truncated)
{
	if (output && outputCapacity)
		output[0] = '\0';
	if (nextSequence)
		*nextSequence = afterSequence;
	if (truncated)
		*truncated = false;
	if (!output || !outputCapacity)
		return;
	if (lineLimit < 1 || lineLimit > 200)
		lineLimit = 100;
	std::lock_guard<std::mutex> lock(g_remoteLogMutex);
	if (!g_remoteLogLines.empty() && afterSequence < g_remoteLogLines.front().sequence - 1 && truncated)
		*truncated = true;
	if (afterSequence == 0 && g_remoteLogLines.size() > lineLimit)
	{
		afterSequence = g_remoteLogLines[g_remoteLogLines.size() - lineLimit - 1].sequence;
		if (truncated)
			*truncated = true;
	}
	uint32_t lines = 0;
	size_t used = 0;
	for (const RemoteLogLine &entry : g_remoteLogLines)
	{
		if (entry.sequence <= afterSequence)
			continue;
		if (lines >= lineLimit)
			break;
		const size_t available = outputCapacity - used - 1;
		const size_t copyBytes = (std::min)(entry.text.size(), available);
		if (copyBytes)
		{
			std::memcpy(output + used, entry.text.data(), copyBytes);
			used += copyBytes;
		}
		if (nextSequence)
			*nextSequence = entry.sequence;
		++lines;
		if (copyBytes < entry.text.size() || used + 1 >= outputCapacity)
		{
			if (truncated)
				*truncated = true;
			break;
		}
	}
	output[used] = '\0';
}

#ifdef KISAK_MP
const dvar_t *com_dedicated;
#endif
const dvar_t *com_hiDef;
const dvar_t *com_animCheck;
const dvar_t *com_developer_script;
const dvar_t *com_developer_script_abort_on_error;
const dvar_t *dev_timescale;
const dvar_t *cl_useMapPreloading;
const dvar_t *com_maxfps;
const dvar_t *com_recommendedSet;
const dvar_t *sv_useMapPreloading;
const dvar_t *ui_errorMessage;
const dvar_t *com_introPlayed;
const dvar_t *com_wideScreen;
const dvar_t *ui_errorTitle;
const dvar_t *shortversion;
const dvar_t *com_attractmodeduration;
const dvar_t *com_attractmode;
const dvar_t *cl_paused_simple;
const dvar_t *sv_paused;
const dvar_t *com_fixedtime;
const dvar_t *fastfile_allowNoAuth;
const dvar_t *com_logfile;
const dvar_t *cl_paused;
const dvar_t *com_timescale;
const dvar_t *nextmap;
const dvar_t *version;
const dvar_t *com_sv_running;
const dvar_t *com_useConfig;
const dvar_t *com_maxFrameTime;
const dvar_t *com_statmon;
const dvar_t *com_filter_output;
const dvar_t *com_developer;

const dvar_t *sys_lockThreads;
const dvar_t *sys_smp_allowed;
#ifdef KISAK_MP
const dvar_t *com_masterServerName;
const dvar_t *com_authServerName;
const dvar_t *com_masterPort;
const dvar_t *com_authPort;
#endif

const dvar_t *useFastFile;

#define MAX_NUM_ARGVS	50

int		com_argc;
char *com_argv[MAX_NUM_ARGVS + 1];

static char* rd_buffer = NULL;
static void(QDECL* rd_flush)(char*) = NULL;
static uint32_t rd_buffersize = 0;

char com_errorMessage[4096];
#ifdef KISAK_UNIFIED_RUNTIME
static char s_campaignMapLoadErrorSummary[4096];
static char s_campaignMapLoadErrorMap[64];
static bool s_campaignMapLoadErrorSummaryPending;

static void Com_RememberCampaignMapLoadErrorSummary()
{
    const char *mapName = Dvar_GetString("mapname");
    const char *uiMessage = Dvar_GetString("com_errorMessage");

    s_campaignMapLoadErrorSummaryPending = false;
    s_campaignMapLoadErrorSummary[0] = '\0';
    s_campaignMapLoadErrorMap[0] = '\0';
    if (!DB_IsIW3CampaignSession() || !mapName || !*mapName || !uiMessage || !*uiMessage)
        return;

    I_strncpyz(s_campaignMapLoadErrorMap, mapName, sizeof(s_campaignMapLoadErrorMap));
    I_strncpyz(s_campaignMapLoadErrorSummary, uiMessage, sizeof(s_campaignMapLoadErrorSummary));
    s_campaignMapLoadErrorSummaryPending = true;
}

static void Com_ClearCampaignMapLoadErrorForFrontendRestore()
{
    if (!s_campaignMapLoadErrorSummaryPending)
        return;

    const char *uiMessage = Dvar_GetString("com_errorMessage");
    if (uiMessage && !strcmp(uiMessage, s_campaignMapLoadErrorSummary))
    {
        // This exact message was installed by ERR_MAPLOADERRORSUMMARY for the
        // campaign session being torn down. Clear only its UI-owned state so
        // the next frontend does not reopen that completed session's dialog.
        Dvar_SetStringByName("com_errorMessage", "");
        Dvar_SetStringByName("com_errorTitle", "");
        Dvar_SetBoolByName("com_isNotice", false);
        Com_Printf(CON_CHANNEL_SYSTEM,
            "Unified campaign disconnect: cleared the map-load summary owned by '%s'.\n",
            s_campaignMapLoadErrorMap);
    }
    else
    {
        Com_Printf(CON_CHANNEL_SYSTEM,
            "Unified campaign disconnect: preserved a newer or dismissed frontend error; prior summary belonged to '%s'.\n",
            s_campaignMapLoadErrorMap);
    }

    s_campaignMapLoadErrorSummaryPending = false;
    s_campaignMapLoadErrorSummary[0] = '\0';
    s_campaignMapLoadErrorMap[0] = '\0';
}
#endif

int com_lastFrameIndex;
#ifdef KISAK_MP
int com_lastFrameTime[1];
#elif KISAK_SP
int com_lastFrameTime[4];
#endif 
int com_fullyInitialized;
float com_codeTimeScale;
int timeClientFrame;

int logfile;

int com_numConsoleLines;
#ifdef KISAK_UNIFIED_RUNTIME
// The unified host supplies one startup command per shared setting.
char *com_consoleLines[128];
#else
char *com_consoleLines[32];
#endif

#define WEAPMEMSOURCE_NONE 0
int weaponInfoSource;

errorParm_t errorcode;
int lastErrorTime;
int errorCount;
int com_safemode;

int opening_qconsole;

const char *noticeErrors[10] =
{
  "EXE_SERVER_DISCONNECTED",
  "EXE_DISCONNECTED",
  "EXE_SERVERISFULL",
  "XBOXLIVE_SIGNEDOUTOFLIVE",
  "XBOXLIVE_CANTJOINSESSION",
  "XBOXLIVE_MPNOTALLOWED",
  "XBOXLIVE_MUSTLOGIN",
  "MENU_RESETCUSTOMCLASSES",
  "XBOXLIVE_NETCONNECTION",
  ""
}; // idb

#ifdef KISAK_MP
static const dvar_t *iw3_campaign_save_verbose;
static const dvar_t *iw3_campaign_save_failure_count;
static char s_iw3CampaignSaveFailureMap[64];
static int s_iw3CampaignSaveFailureReported;

static bool Com_FilterKnownIW3CampaignAutosaveFailure(const char **message)
{
    if (!message || !*message || !iw3_campaign_save_verbose)
        return false;

    const char *mapName = Dvar_GetString("mapname");
    if (!IsIW3CampaignMapName(mapName))
    {
        if (s_iw3CampaignSaveFailureMap[0])
        {
            s_iw3CampaignSaveFailureMap[0] = '\0';
            s_iw3CampaignSaveFailureReported = 0;
        }
        return false;
    }

    const char *line = *message;
    size_t length = strlen(line);
    while (length && (line[length - 1] == '\n' || line[length - 1] == '\r'))
        --length;
    static const char knownFailure[] = "autosave failed: save call was unsuccessful";
    if (length != sizeof(knownFailure) - 1 || memcmp(line, knownFailure, length) != 0)
        return false;

    if (strcmp(s_iw3CampaignSaveFailureMap, mapName) != 0)
    {
        I_strncpyz(s_iw3CampaignSaveFailureMap, mapName, sizeof(s_iw3CampaignSaveFailureMap));
        s_iw3CampaignSaveFailureReported = 0;
    }

    if (iw3_campaign_save_failure_count)
    {
        const int observedCount = iw3_campaign_save_failure_count->current.integer;
        Dvar_SetInt(iw3_campaign_save_failure_count, observedCount < INT_MAX ? observedCount + 1 : INT_MAX);
    }

    if (iw3_campaign_save_verbose->current.enabled)
        return false;

    if (!s_iw3CampaignSaveFailureReported)
    {
        *message = "Campaign autosave failed: the unified MP runtime has no campaign checkpoint backend; repeated identical failures are suppressed. Set iw3_campaign_save_verbose 1 to restore verbose logging.\n";
        s_iw3CampaignSaveFailureReported = 1;
    }
    else
    {
        *message = "";
    }
    return true;
}
#endif

void QDECL Com_PrintMessage(int channel, const char* msg, int error)
{
#ifdef KISAK_MP
    Com_FilterKnownIW3CampaignAutosaveFailure(&msg);
#endif
	if (!msg || !*msg)
		return;
	Com_RemoteLogAppend(msg);
	if (channel != CON_CHANNEL_CONSOLEONLY && com_logfile && com_logfile->current.integer)
		Com_LogPrintMessage(channel, msg);
	// LWSS: Punkbuster stuff
	//PbCaptureConsoleOutput(msg, 4096);

	if (rd_buffer)
	{
		// Redirected output still has to reach the live host console. In the
		// ordinary path Sys_Print below is the single console writer; writing
		// stderr unconditionally here duplicates every line because stdout and
		// stderr are both bound to CONOUT$ by the unified host.
		fputs(msg, stderr);
		fflush(stderr);
		if (channel != CON_CHANNEL_LOGFILEONLY)
		{
#ifdef KISAK_MP
			Sys_EnterCriticalSection(CRITSECT_RD_BUFFER);
			if (strlen(rd_buffer) + strlen(msg) > rd_buffersize - 1)
			{
				rd_flush(rd_buffer);
				*rd_buffer = 0;
			}
			I_strncat(rd_buffer, rd_buffersize, msg);
			Sys_LeaveCriticalSection(CRITSECT_RD_BUFFER);
#endif
		}
	}
	else
	{
		if (channel != CON_CHANNEL_LOGFILEONLY
#ifdef KISAK_MP
            && com_dedicated && !com_dedicated->current.integer
#endif
            )
		{
			//iassert( !Con_IsNotifyChannel( channel ) );
			CL_ConsolePrint(0, channel, msg, 0, 0, 32 * error);
		}
		if (*msg == 94 && msg[1])
			msg += 2;
		if (channel != CON_CHANNEL_LOGFILEONLY
			&& (!com_filter_output || !com_filter_output->current.enabled
				|| Con_IsChannelVisible(CON_DEST_CONSOLE, channel, 3)))
		{
			Sys_Print(msg);
		}
	}

}

int __cdecl Debug_EventLoop(int localClientNum)
{
    sysEvent_t result; // [esp+4h] [ebp-50h] BYREF
    sysEvent_t v3; // [esp+20h] [ebp-34h]
    int newEvent; // [esp+38h] [ebp-1Ch]
    sysEvent_t ev; // [esp+3Ch] [ebp-18h]

    for (newEvent = 0; ; newEvent = 1)
    {
        v3 = *Sys_GetEvent(&result);
        ev = v3;
        switch (v3.evType)
        {
        case SE_NONE:
            iassert(!ev.evPtr);
            return newEvent;
        case SE_KEY:
            iassert(!ev.evPtr);
            CL_KeyEvent(localClientNum, ev.evValue, ev.evValue2, ev.evTime);
            break;
        case SE_CHAR:
            iassert(!ev.evPtr);
            CL_CharEvent(localClientNum, ev.evValue);
            break;
        case SE_CONSOLE:
            iassert(ev.evPtr);
            Cbuf_AddText(localClientNum, (const char *)ev.evPtr);
            Com_FreeEvent((char *)ev.evPtr);
            Cbuf_AddText(localClientNum, "\n");
            break;
        default:
            iassert(!ev.evPtr);
            Com_Error(ERR_FATAL, "Com_EventLoop: bad event type %i", ev.evType);
            break;
        }
    }
}

void __cdecl Debug_Frame(int localClientNum)
{
    uint32_t v1; // edx
    int lastFrameIndex; // [esp+0h] [ebp-18h]
    int newEvent; // [esp+4h] [ebp-14h]
    int msec; // [esp+8h] [ebp-10h]
    int minMsec; // [esp+10h] [ebp-8h]
    int newEvent2; // [esp+14h] [ebp-4h]

    iassert(Sys_IsMainThread());

#ifdef KISAK_MP
    bgs_t *oldBgs = bgs;
    bgs = 0;
#endif
    IN_Frame();
    if (Sys_IsRemoteDebugClient())
    {
        minMsec = 33;
    }
    else
    {
        minMsec = 1;
        if (com_maxfps->current.integer > 0
#ifdef KISAK_MP
            && !com_dedicated->current.integer
#endif
            )
        {
            // This millisecond gate only paces the main loop coarsely. Campaign
            // output is capped at the requested rate by the high-resolution
            // completed-present limiter, so wake before its deadline instead
            // of rounding 60 FPS to a 17 ms (58.8 FPS) frame-loop ceiling.
            minMsec = DB_IsIW3CampaignSession()
                ? 1000 / com_maxfps->current.integer
                : (1000 + com_maxfps->current.integer - 1) / com_maxfps->current.integer;
            iassert( minMsec >= 0 );
            if (!minMsec)
                minMsec = 1;
        }
    }
    v1 = com_lastFrameIndex & 0x80000000;
    if (com_lastFrameIndex < 0)
        v1 = 0;
    lastFrameIndex = v1;
    ++com_lastFrameIndex;
    while (1)
    {
        newEvent = Scr_UpdateDebugSocket();
        newEvent2 = Debug_EventLoop(localClientNum);
        com_frameTime = Sys_Milliseconds();
        if (com_lastFrameTime[lastFrameIndex] > com_frameTime)
            com_lastFrameTime[lastFrameIndex] = com_frameTime;
        msec = com_frameTime - com_lastFrameTime[lastFrameIndex];
        if (newEvent || newEvent2 || msec >= minMsec)
            break;
        NET_Sleep(1);
    }
    com_lastFrameTime[lastFrameIndex] = com_frameTime;
    cls.realFrametime = Com_ModifyMsec(msec);
    cls.realtime += cls.frametime;
    CL_UpdateSound();
    if (Scr_CanDrawScript())
    {
        R_BeginDebugFrame();
        Scr_DrawScript();
        R_EndDebugFrame();
    }
#ifdef KISAK_MP
    iassert( (bgs == 0) );
    bgs = oldBgs;
#endif
}

void QDECL Com_Printf(int channel, const char* fmt, ...)
{
	char string[4100];
	va_list va;

	va_start(va, fmt);
	_vsnprintf(string, 0x1000u, fmt, va);
	string[4095] = 0;
	Com_PrintMessage(channel, string, 0);
}

typedef enum
{
	PRE_READ,									// prefetch assuming that buffer is used for reading only
	PRE_WRITE,									// prefetch assuming that buffer is used for writing only
	PRE_READ_WRITE								// prefetch assuming that buffer is used for both reading and writing
} e_prefetch;

#define EMMS_INSTRUCTION	__asm emms

void _copyDWord(uint32_t* dest, const uint32_t constant, const uint32_t count) 
{
    for (unsigned i = 0; i < count; i++)
        dest[i] = constant;
}

qboolean Com_Memcmp(const void* src0, const void* src1, const uint32_t count)
{
	uint32_t i;
	// MMX version anyone?

	if (count >= 16)
	{
		uint32_t* dw = (uint32_t*)(src0);
		uint32_t* sw = (uint32_t*)(src1);

		uint32_t nm2 = count / 16;
		for (i = 0; i < nm2; i += 4)
		{
			uint32_t tmp = (dw[i + 0] - sw[i + 0]) | (dw[i + 1] - sw[i + 1]) |
				(dw[i + 2] - sw[i + 2]) | (dw[i + 3] - sw[i + 3]);
			if (tmp)
				return qfalse;
		}
	}
	if (count & 15)
	{
		byte* d = (byte*)src0;
		byte* s = (byte*)src1;
		for (i = count & 0xfffffff0; i < count; i++)
			if (d[i] != s[i])
				return qfalse;
	}

	return qtrue;
}

void Com_Prefetch(const void* s, const uint32_t bytes, e_prefetch type)
{
	// write buffer prefetching is performed only if
	// the processor benefits from it. Read and read/write
	// prefetching is always performed.

	switch (type)
	{
	case PRE_WRITE: break;
	case PRE_READ:
	case PRE_READ_WRITE:
#ifdef _M_X686
		__asm
		{
			mov		ebx, s
			mov		ecx, bytes
			cmp		ecx, 4096				// clamp to 4kB
			jle		skipClamp
			mov		ecx, 4096
			skipClamp:
			add		ecx, 0x1f
			shr		ecx, 5					// number of cache lines
			jz		skip
			jmp		loopie

			align 16
			loopie:	test	byte ptr[ebx], al
			add		ebx, 32
			dec		ecx
			jnz		loopie
			skip :
		}
#else
        // DI: lol
        PreFetchCacheLine(PF_NON_TEMPORAL_LEVEL_ALL, s);
#endif

		break;
	}
}

void __cdecl Com_LogPrintMessage(int channel, const char* msg)
{
    Sys_EnterCriticalSection(CRITSECT_CONSOLE);
    if (FS_Initialized())
    {
        if (!logfile)
            Com_OpenLogFile();
        if (logfile)
        {
            FS_WriteLog(msg, strlen(msg), logfile);
            if (com_logfile->current.integer > 1)
                FS_Flush(logfile);
        }
    }
    Sys_LeaveCriticalSection(CRITSECT_CONSOLE);
}

void __cdecl Com_FlushLogFile(bool durable)
{
    if (!FS_Initialized())
        return;
    if (!logfile)
        Com_OpenLogFile();
    if (!logfile)
        return;

    Sys_EnterCriticalSection(CRITSECT_CONSOLE);
    if (durable)
        FS_FlushDurable(logfile);
    else
        FS_Flush(logfile);
    Sys_LeaveCriticalSection(CRITSECT_CONSOLE);
}

void Com_OpenLogFile()
{
    const char* BuildNumber; // eax
    const char* v1; // [esp-4h] [ebp-14h]
    __int64 aclock; // [esp+0h] [ebp-10h] BYREF
    tm* newtime; // [esp+Ch] [ebp-4h]

    if (Sys_IsMainThread() && !opening_qconsole)
    {
        opening_qconsole = 1;
        _time64(&aclock);
        newtime = _localtime64(&aclock);
#ifdef KISAK_MP
        logfile = FS_FOpenTextFileWrite("console_mp.log");
#elif KISAK_SP
        logfile = FS_FOpenTextFileWrite("console.log");
#endif
        com_consoleLogOpenFailed = logfile == 0;
        v1 = asctime(newtime);
        BuildNumber = getBuildNumber();
        Com_Printf(CON_CHANNEL_SYSTEM, "Build %s\nlogfile opened on %s\n", BuildNumber, v1);
        opening_qconsole = 0;
    }
}

void Com_DPrintf(int channel, const char* fmt, ...)
{
    char string[4100]; // [esp+4h] [ebp-1008h] BYREF
    va_list va; // [esp+101Ch] [ebp+10h] BYREF

    va_start(va, fmt);
    if (com_developer)
    {
        if (com_developer->current.integer)
        {
            _vsnprintf(string, 0x1000u, fmt, va);
            string[4095] = 0;
            Com_Printf(channel, "%s", string);
        }
    }
}

void Com_PrintError(int channel, const char *fmt, ...)
{
#if defined(KISAK_PURE)
    char dest[4096]; // [esp+14h] [ebp-1008h] BYREF
    int v3; // [esp+1018h] [ebp-4h]
    va_list va; // [esp+102Ch] [ebp+10h] BYREF

    va_start(va, fmt);
    if (I_stristr(fmt, "error"))
        I_strncpyz(dest, "^1", 4096);
    else
        I_strncpyz(dest, "^1Error: ", 4096);
    v3 = &dest[strlen(dest) + 1] - &dest[1];
    _vsnprintf(&dest[v3], 4096 - v3, fmt, va);
    dest[4095] = 0;
    ++com_errorPrintsCount;
    Com_PrintMessage(channel, dest, 3);
#else
    char msg[4096] = { 0 };
    va_list va;
    va_start(va, fmt);
    vsnprintf(msg, sizeof(msg), fmt, va);
    va_end(va);
    ++com_errorPrintsCount;
    Com_PrintMessage(channel, msg, 3);
#endif
}

void Com_PrintWarning(int channel, const char *fmt, ...)
{
    char dest[4096]; // [esp+14h] [ebp-1008h] BYREF
    int v3; // [esp+1018h] [ebp-4h]
    va_list va; // [esp+102Ch] [ebp+10h] BYREF

    va_start(va, fmt);
    I_strncpyz(dest, "^3", 4096);
    v3 = &dest[strlen(dest) + 1] - &dest[1];
    _vsnprintf(&dest[v3], 4096 - v3, fmt, va);
    dest[4095] = 0;
    Com_PrintMessage(channel, dest, 2);
}

void __cdecl Com_Shutdown(const char* finalmsg)
{
    Com_ShutdownInternal(finalmsg);
#ifdef KISAK_MP
    if (!com_dedicated->current.integer)
#endif
    {
        CL_InitRenderer();
        Com_AssetLoadUI();
    }
}

void __cdecl CL_ShutdownDemo()
{
#ifdef KISAK_MP
    clientConnection_t *clc; // [esp+0h] [ebp-4h]

    clc = CL_GetLocalClientConnection(0);
    if (clc->demofile)
    {
        FS_FCloseFile(clc->demofile);
        clc->demofile = 0;
        clc->demoplaying = 0;
        clc->demorecording = 0;
    }
#elif KISAK_SP
    int demofile; // r3
    void *demobuf; // r3

    demofile = cls.demofile;
    if (cls.demofile)
    {
        if (cls.demoplaying)
        {
            G_ClearDemoEntities();
            demofile = cls.demofile;
        }
        FS_FCloseFile(demofile);
        cls.demofile = 0;
        cls.demoplaying = 0;
        if (cls.demorecording)
        {
            cls.demorecording = 0;
            demobuf = cls.demobuf;
            if (!cls.demobuf)
            {
                MyAssertHandler("c:\\trees\\cod3\\cod3src\\src\\client\\cl_main.cpp", 417, 0, "%s", "cls.demobuf");
                demobuf = cls.demobuf;
            }
            Z_VirtualFree(demobuf);
            cls.demobuf = 0;
        }
    }
#endif
}

void __cdecl Com_ShutdownInternal(const char* finalmsg)
{
    int localClientNum; // [esp+0h] [ebp-4h]

    Com_Printf(CON_CHANNEL_SYSTEM, "Com_ShutdownInternal: reason=%s\n",
        finalmsg && *finalmsg ? finalmsg : "<unspecified>");
    Com_FlushLogFile(true);

    for (localClientNum = 0; localClientNum < 1; ++localClientNum)
        CL_Disconnect(localClientNum);
//    KISAK_NULLSUB();
    CL_ShutdownAll(false);
    CL_ShutdownDemo();
#ifdef KISAK_MP
    FakeLag_Shutdown();
#endif
    SV_Shutdown(finalmsg);
    Com_Restart();
}

void __cdecl Com_SetLocalizedErrorMessage(char* localizedErrorMessage, const char* titleToken)
{
    char* translation; // [esp+0h] [ebp-4h]

    ui_errorMessage = Dvar_RegisterString("com_errorMessage", (char*)"", DVAR_ROM, "Most recent error message");
    ui_errorTitle = Dvar_RegisterString(
        "com_errorTitle",
        (char*)"",
        DVAR_ROM,
        "Title of the most recent error message");
    translation = SEH_LocalizeTextMessage(titleToken, "error message", LOCMSG_NOERR);
    if (translation)
        Dvar_SetString((dvar_s*)ui_errorTitle, translation);
    else
        Dvar_SetString((dvar_s*)ui_errorTitle, (char*)"");
    Dvar_SetString((dvar_s*)ui_errorMessage, localizedErrorMessage);
    if (com_errorMessage != localizedErrorMessage) I_strncpyz(com_errorMessage, localizedErrorMessage, 4096);
}

void __cdecl Com_SetErrorMessage(char* errorMessage)
{
    char* translation; // [esp+0h] [ebp-8h]
    const char* title; // [esp+4h] [ebp-4h]

    iassert( errorMessage );
    iassert( errorMessage[0] );
#ifdef KISAK_UNIFIED_RUNTIME
    s_campaignMapLoadErrorSummaryPending = false;
#endif
    if (errorcode == ERR_SERVERDISCONNECT || Com_ErrorIsNotice(errorMessage))
        title = "MENU_NOTICE";
    else
        title = "MENU_ERROR";
    translation = SEH_LocalizeTextMessage(errorMessage, "error message", LOCMSG_NOERR);
    if (!translation)
        translation = errorMessage;
    Com_SetLocalizedErrorMessage(translation, title);
}

char __cdecl Com_ErrorIsNotice(const char* errorMessage)
{
    int i; // [esp+0h] [ebp-4h]

    for (i = 0; *noticeErrors[i]; ++i)
    {
        if (!I_stricmp(noticeErrors[i], errorMessage))
            return 1;
    }
    return 0;
}

void __cdecl Com_PrintStackTrace()
{
    // KISAKTODO
   //DoStackTrace(g_stackTrace, 1);
   //Com_Printf(CON_CHANNEL_SYSTEM, "STACKBEGIN -------------------------------------------------------------------\n");
   //Com_Printf(CON_CHANNEL_SYSTEM, g_stackTrace);
   //Com_Printf(CON_CHANNEL_SYSTEM, "STACKEND ---------------------------------------------------------------------\n");
}

void __cdecl  Com_ErrorAbort()
{
    Sys_Error("%s", com_errorMessage);
}

void Com_Error(errorParm_t code, const char* fmt, ...)
{
    jmp_buf * Value; // eax
    va_list va; // [esp+18h] [ebp+10h] BYREF

    va_start(va, fmt);
    Sys_EnterCriticalSection(CRITSECT_COM_ERROR);
    if ((uint32_t)code <= ERR_DROP)
        Com_PrintStackTrace();
    if (com_errorEntered)
        Sys_Error("recursive error after: %s", com_errorMessage);
    com_errorEntered = 1;
    _vsnprintf(com_errorMessage, 0x1000u, fmt, va);
    com_errorMessage[4095] = 0;
    iassert( com_errorMessage[0] );
    Com_Printf(CON_CHANNEL_ERROR, "Com_Error: code=%d message=%s\n", code, com_errorMessage);
    Com_FlushLogFile(true);
    if (code == ERR_SCRIPT || code == ERR_LOCALIZATION)
    {
        if (!com_fixedConsolePosition)
        {
            com_fixedConsolePosition = 1;
            CL_ConsoleFixPosition();
        }
        if (cls.uiStarted)
        {
            Com_SetErrorMessage(com_errorMessage);
            if (Sys_IsMainThread())
                UI_SetActiveMenu(0, UIMENU_MAIN);
        }
        if (cls.uiStarted)
        {
            com_errorEntered = 0;
            Sys_LeaveCriticalSection(CRITSECT_COM_ERROR);
            return;
        }
        code = ERR_DROP;
    ERR_JMP:
        iassert(com_errorEntered);
        errorcode = code;
        Sys_LeaveCriticalSection(CRITSECT_COM_ERROR);
        Value = (jmp_buf *)Sys_GetValue(2);
        longjmp(*Value, -1);
    }
    if (code == ERR_SCRIPT_DROP)
    {
        com_fixedConsolePosition = 1;
        CL_ConsoleFixPosition();
        code = ERR_DROP;
        goto ERR_JMP;
    }
    if (code != ERR_MAPLOADERRORSUMMARY)
    {
        com_fixedConsolePosition = 0;
        goto ERR_JMP;
    }
    com_fixedConsolePosition = 1;
    CL_ConsoleFixPosition();
    if (cls.uiStarted && Sys_IsMainThread())
    {
        Com_SetErrorMessage(com_errorMessage);
#ifdef KISAK_UNIFIED_RUNTIME
        Com_RememberCampaignMapLoadErrorSummary();
#endif
        UI_SetActiveMenu(0, UIMENU_PREGAME);
        com_errorEntered = 0;
        Sys_LeaveCriticalSection(CRITSECT_COM_ERROR);
    }
    else
    {
#ifdef KISAK_MP
        if (!com_dedicated->current.integer)
#endif
        {
            goto ERR_JMP;
        }
        Sys_Print((char*)"\n==========================\n");
        Sys_Print(com_errorMessage);
        Sys_Print((char*)"\n==========================\n");
        com_errorEntered = 0;
        Sys_LeaveCriticalSection(CRITSECT_COM_ERROR);
    }
}

void __cdecl  Com_Quit_f()
{
    int localClientNum; // [esp+0h] [ebp-4h]

    Com_Printf(CON_CHANNEL_DONT_FILTER, "quitting...\n");
    Com_FlushLogFile(true);
    R_PopRemoteScreenUpdate();
    Com_SyncThreads();
    Scr_Cleanup();
    Sys_EnterCriticalSection(CRITSECT_COM_ERROR);
    GScr_Shutdown();
    if (!com_errorEntered)
    {
        Com_ClearTempMemory();
        Sys_DestroySplashWindow();
        for (localClientNum = 0; localClientNum < 1; ++localClientNum)
            CL_Shutdown(localClientNum);
#ifdef KISAK_MP
        FakeLag_Shutdown();
#endif
        //LB_EndOngoingTasks();
        // KISAKTODO: could be missing more here for SP
        SV_Shutdown("EXE_SERVERQUIT");
        CL_ShutdownRef();
        Com_Close();
        Com_CloseLogfiles();
        FS_Shutdown();
        FS_ShutdownServerIwdNames();
        FS_ShutdownServerReferencedIwds();
        FS_ShutdownServerReferencedFFs();
    }
    Sys_Quit();
}

void Com_ClearTempMemory()
{
    Hunk_ClearTempMemory();
    Hunk_ClearTempMemoryHigh();
}

void __cdecl Com_ParseCommandLine(char* commandLine)
{
    iassert( commandLine );
    com_consoleLines[0] = commandLine;
    com_numConsoleLines = 1;
    while (*commandLine)
    {
        if (*commandLine == 43 || *commandLine == 10)
        {
            if (com_numConsoleLines == ARRAYSIZE(com_consoleLines))
            {
                *commandLine = 0;
                return;
            }
            com_consoleLines[com_numConsoleLines++] = commandLine + 1;
            *commandLine = 0;
        }
        ++commandLine;
    }
}

int __cdecl Com_SafeMode()
{
    const char* v0; // eax
    const char* v1; // eax
    bool v3; // [esp+0h] [ebp-Ch]
    int i; // [esp+8h] [ebp-4h]

    for (i = 0; i < com_numConsoleLines; ++i)
    {
        Cmd_TokenizeString(com_consoleLines[i]);
        v0 = Cmd_Argv(0);
        v3 = 1;
        if (I_stricmp(v0, "safe"))
        {
            v1 = Cmd_Argv(0);
            if (I_stricmp(v1, "dvar_restart"))
                v3 = 0;
        }
        Cmd_EndTokenizedString();
        if (v3)
        {
            *com_consoleLines[i] = 0;
            return 1;
        }
    }
    return com_safemode;
}

void __cdecl Com_ForceSafeMode()
{
    com_safemode = 1;
}

void __cdecl Com_StartupVariable(const char* match)
{
    const char* v1; // eax
    const char* v2; // eax
    int lineIndex; // [esp+14h] [ebp-4h]

    for (lineIndex = 0; lineIndex < com_numConsoleLines; ++lineIndex)
    {
        Cmd_TokenizeString(com_consoleLines[lineIndex]);
        const char *command = Cmd_Argv(0);
        const int argumentCount = Cmd_Argc();
        // Filesystem startup dvars are consumed by Com_InitFilesystem through
        // the matched pass. Replaying every +set later hits their intentional
        // DVAR_INIT protection and used to emit one warning per replay.
        if (!match && argumentCount >= 2
            && (!I_stricmp(command, "set") || !I_stricmp(command, "seta")))
        {
            const dvar_s *dvar = Dvar_FindVar(Cmd_Argv(1));
            if (dvar && (dvar->flags & DVAR_INIT))
            {
                Cmd_EndTokenizedString();
                continue;
            }
        }
        if (!match || !strcmp(Cmd_Argv(1), match))
        {
            v1 = command;
            if (I_stricmp(v1, "set"))
            {
                v2 = command;
                if (!I_stricmp(v2, "seta") && argumentCount >= 3)
                    Dvar_SetA_f();
            }
            else
            {
                if (argumentCount >= 3)
                    Dvar_Set_f();
            }
        }
        Cmd_EndTokenizedString();
    }
}

void __cdecl Info_Print(const char* s)
{
    uint8_t* o; // [esp+0h] [ebp-410h]
    char* oa; // [esp+0h] [ebp-410h]
    char key[512]; // [esp+8h] [ebp-408h] BYREF
    char value[516]; // [esp+208h] [ebp-208h] BYREF

    if (*s == 92)
        ++s;
    while (*s)
    {
        o = (uint8_t*)key;
        while (*s && *s != 92)
            *o++ = *s++;
        if (o - (uint8_t*)key >= 20)
        {
            *o = 0;
        }
        else
        {
            memset(o, 0x20u, 20 - (o - (uint8_t*)key));
            key[20] = 0;
        }
        Com_Printf(CON_CHANNEL_DONT_FILTER, "%s", key);
        if (!*s)
        {
            Com_Printf(CON_CHANNEL_SYSTEM, "MISSING VALUE\n");
            return;
        }
        oa = value;
        ++s;
        while (*s && *s != 92)
            *oa++ = *s++;
        *oa = 0;
        if (*s)
            ++s;
        Com_Printf(CON_CHANNEL_DONT_FILTER, "%s\n", value);
    }
}

uint32_t* __cdecl Com_AllocEvent(int size)
{
    return (uint32_t *)Z_Malloc(size, "Com_AllocEvent", 10);
}

#ifdef KISAK_MP
uint8_t clientCommonMsgBuf[0x20000];
void __cdecl Com_ClientPacketEvent()
{
    msg_t netmsg; // [esp+4Ch] [ebp-40h] BYREF
    netadr_t adr; // [esp+74h] [ebp-18h] BYREF

    iassert(Sys_IsMainThread());

    PROF_SCOPED("Com_ClientPacketEvent");

    MSG_Init(&netmsg, clientCommonMsgBuf, sizeof(clientCommonMsgBuf));
    Com_PacketEventLoop(NS_CLIENT1, &netmsg);
    for (int localClientNum = 1; localClientNum < CLIENT_OBSERVER_CONTEXT_COUNT; ++localClientNum)
    {
        const netsrc_t socket = NET_LocalClientSocket(localClientNum);
        while (NET_GetLoopPacket_Real(socket, &adr, &netmsg))
            CL_PacketEvent(localClientNum, adr, &netmsg, Sys_Milliseconds());
    }

    const dvar_s *campaignObserverProbe = Dvar_FindVar("iw3_campaign_splitScreenProbe");
    const bool observerProbeEnabled = campaignObserverProbe
        && campaignObserverProbe->type == DVAR_TYPE_BOOL && campaignObserverProbe->current.enabled;
    const dvar_s *campaignDiagnostics = Dvar_FindVar("iw3_campaign_splitScreenDiagnostics");
    const bool campaignDiagnosticsEnabled = campaignDiagnostics
        && campaignDiagnostics->type == DVAR_TYPE_BOOL && campaignDiagnostics->current.enabled;
    if (observerProbeEnabled || CL_IsCampaignSplitScreenEnabled())
    {
        static uint32_t observerPacketCount = 0;
        static int nextObserverNetchanLogTime = 0;
        while (NET_GetLoopPacket_Real(NS_PACKET, &adr, &netmsg))
        {
            ++observerPacketCount;
            const uint32_t sequence = netmsg.cursize >= 4 ? *(uint32_t *)netmsg.data : 0;
            const bool isNetchanPacket = sequence != 0xFFFFFFFFu;
            if (isNetchanPacket)
                CL_CampaignObserverProcessPacket(adr, &netmsg);
            if (campaignDiagnosticsEnabled
                && (observerPacketCount == 1 || (isNetchanPacket && Sys_Milliseconds() >= nextObserverNetchanLogTime)
                    || (observerPacketCount % 120) == 0))
            {
                if (isNetchanPacket)
                    nextObserverNetchanLogTime = Sys_Milliseconds() + 1000;
                Com_Printf(CON_CHANNEL_CLIENT,
                    "IW3 campaign split-screen transport probe: bot downlink packet=%u bytes=%d sequence=0x%08x type=%s source=%s\n",
                    observerPacketCount, netmsg.cursize, sequence,
                    isNetchanPacket ? "netchan" : "oob", NET_AdrToString(adr));
            }
        }
    }
    else
    {
        CL_CampaignObserverReset();
        while (NET_GetLoopPacket_Real(NS_PACKET, &adr, &netmsg))
        {
            // Discard stale bot packets while the observer is disabled.
        }
    }

    if (!com_sv_running->current.enabled)
    {
        while (NET_GetClientPacket(&adr, &netmsg))
            Com_DispatchClientPacketEvent(adr, &netmsg);
    }
}

void __cdecl Com_PacketEventLoop(netsrc_t client, msg_t* netmsg)
{
    netadr_t adr; // [esp+0h] [ebp-18h] BYREF

    while (NET_GetLoopPacket(client, &adr, netmsg))
    {
        CL_PacketEvent(client, adr, netmsg, Sys_Milliseconds());
    }
}

void __cdecl Com_DispatchClientPacketEvent(netadr_t adr, msg_t* netmsg)
{
    int localClientNum = 0;
    if (adr.type == NA_LOOPBACK && NET_IsSecondaryLocalSocket(static_cast<netsrc_t>(adr.port)))
        localClientNum = NET_LocalClientFromSocket(static_cast<netsrc_t>(adr.port));
    CL_PacketEvent(localClientNum, adr, netmsg, Sys_Milliseconds());
}

uint8_t serverCommonMsgBuf[0x20000];
void __cdecl Com_ServerPacketEvent()
{
    msg_t netmsg; // [esp+30h] [ebp-40h] BYREF
    netadr_t adr; // [esp+58h] [ebp-18h] BYREF

    PROF_SCOPED("Com_ServerPacketEvent");

    iassert(Sys_IsMainThread());

    MSG_Init(&netmsg, serverCommonMsgBuf, 0x20000);

    if (com_sv_running->current.enabled)
    {
        while (NET_GetServerPacket(&adr, &netmsg))
            SV_PacketEvent(adr, &netmsg);
    }
    while (NET_GetLoopPacket(NS_SERVER, &adr, &netmsg))
    {
        if (com_sv_running->current.enabled)
            SV_PacketEvent(adr, &netmsg);
    }
}
#endif

void __cdecl Com_EventLoop()
{
    sysEvent_t result; // [esp+4h] [ebp-48h] BYREF
    sysEvent_t ev; // [esp+34h] [ebp-18h]

    PROF_SCOPED("Com_EventLoop");

    while (1)
    {
        ev = *Sys_GetEvent(&result);

        switch (ev.evType)
        {
        case SE_NONE:
        {
            iassert(!ev.evPtr);
#ifdef KISAK_MP
            Com_ClientPacketEvent();
            Com_ServerPacketEvent();
#endif
            goto END;
        }
        case SE_KEY:
        {
            iassert(!ev.evPtr);
            CL_KeyEvent(0, ev.evValue, ev.evValue2, ev.evTime);
            break;
        }
        case SE_CHAR:
        {
            iassert(!ev.evPtr);
            CL_CharEvent(0, ev.evValue);
            break;
        }
        case SE_CONSOLE:
        {
            iassert(ev.evPtr);
            Cbuf_AddText(0, (const char *)ev.evPtr);
            Com_FreeEvent((char *)ev.evPtr);
            Cbuf_AddText(0, "\n");
            break;
        }

        default:
            iassert(!ev.evPtr);
            Com_Error(ERR_FATAL, "Com_EventLoop: bad event type %i", ev.evType);
            break;
        }
    }

END:
    return;
}

void __cdecl Com_SetScriptSettings()
{
    //Scr_Settings(
    //    (com_developer->current.integer || com_logfile->current.integer), 
    //    com_developer_script->current.integer,
    //    com_developer->current.integer
    //);

    Scr_Settings(
        (com_developer->current.integer || com_logfile->current.integer),
        com_developer_script->current.integer,
        com_developer_script_abort_on_error->current.integer
    );
}

void __cdecl Com_RunAutoExec(int localClientNum, int controllerIndex)
{
    Dvar_SetInAutoExec(1);
#ifdef KISAK_MP
    Cmd_ExecuteSingleCommand(localClientNum, controllerIndex, (char*)"exec autoexec_dev_mp.cfg");
#elif KISAK_SP
    Cmd_ExecuteSingleCommand(localClientNum, controllerIndex, (char*)"exec autoexec_dev.cfg");
#endif
    Dvar_SetInAutoExec(0);
}

void __cdecl Com_ExecStartupConfigs(int localClientNum, const char* configFile)
{
#ifdef KISAK_MP
    Cbuf_AddText(localClientNum, "exec default_mp.cfg\n");
#elif KISAK_SP
    Cbuf_AddText(localClientNum, "exec default.cfg\n");
#endif
    Cbuf_AddText(localClientNum, "exec language.cfg\n");

    if (configFile)
    {
        Cbuf_AddText(localClientNum, va("exec %s\n", configFile));
    }

    Cbuf_Execute(localClientNum, CL_ControllerIndexFromClientNum(localClientNum));
    Com_RunAutoExec(localClientNum, CL_ControllerIndexFromClientNum(localClientNum));

    if (Com_SafeMode())
#ifdef KISAK_MP
        Cbuf_AddText(localClientNum, "exec safemode_mp.cfg\n");
#elif KISAK_SP
        Cbuf_AddText(localClientNum, "exec safemode.cfg\n");
#endif

    Cbuf_Execute(localClientNum, CL_ControllerIndexFromClientNum(localClientNum));
}

static bool Com_StartupCommandsContainMapRequest()
{
    for (int lineIndex = 0; lineIndex < com_numConsoleLines; ++lineIndex)
    {
        if (!com_consoleLines[lineIndex] || !*com_consoleLines[lineIndex])
            continue;

        Cmd_TokenizeString(com_consoleLines[lineIndex]);
        const char *command = Cmd_Argv(0);
        const bool isMapRequest = !I_stricmp(command, "map")
            || !I_stricmp(command, "devmap")
            || !I_stricmp(command, "wawmap")
            || !I_stricmp(command, "wawpreview")
            || !I_stricmp(command, "wawhost");
        Cmd_EndTokenizedString();

        if (isMapRequest)
            return true;
    }
    return false;
}

void __cdecl Com_Init(char* commandLine)
{
    jmp_buf* Value; // eax
    jmp_buf * v3; // eax
    jmp_buf * v4; // eax
    bool deferStartupMapCommands;

    Value = (jmp_buf *)Sys_GetValue(2);

    if (setjmp(*Value))
    {
        Sys_Error(va("Error during initialization:\n%s\n", com_errorMessage));
    }
    Com_Init_Try_Block_Function(commandLine);
    deferStartupMapCommands = Com_StartupCommandsContainMapRequest();
    v3 = (jmp_buf *)Sys_GetValue(2);
    if (!setjmp(*v3))
    {
        if (!deferStartupMapCommands)
            Com_AddStartupCommands();
    }
    if (com_errorEntered)
        Com_ErrorCleanup();

    if (!com_sv_running->current.enabled)
    {
#ifdef KISAK_MP
        if (!com_dedicated->current.integer)
#endif
        {
            v4 = (jmp_buf *)Sys_GetValue(2);
            if (setjmp(*v4))
            {
                Sys_Error(va("Error during initialization:\n%s\n", com_errorMessage));
            }
            if (!cls.rendererStarted)
                CL_InitRenderer();
            R_BeginRemoteScreenUpdate();
            CL_StartHunkUsers();
            R_EndRemoteScreenUpdate();
        }
    }

    // Map commands use the synchronous server-command path, which waits for
    // client/server frame users. Keep normal startup ordering unchanged, but
    // run explicit startup map requests only after those users are initialized.
    if (deferStartupMapCommands)
    {
        Com_Printf(CON_CHANNEL_SYSTEM, "Executing startup map commands after client hunk users are initialized.\n");
        Com_AddStartupCommands();
    }
}

bool shouldQuitOnError;
void __cdecl RefreshQuitOnErrorCondition()
{
    bool v0; // [esp+0h] [ebp-4h]

    if (Dvar_IsSystemActive())
    {
        v0 = Dvar_GetBool("QuitOnError") || Dvar_GetInt("r_vc_compile") == 2;
        shouldQuitOnError = v0;
    }
}

bool __cdecl QuitOnError()
{
    RefreshQuitOnErrorCondition();
    return shouldQuitOnError;
}

void Com_ErrorCleanup()
{
    int MenuScreenForError; // eax
    char v1; // [esp+3h] [ebp-1021h]
    char* v2; // [esp+8h] [ebp-101Ch]
    char* v3; // [esp+Ch] [ebp-1018h]
    char* src; // [esp+14h] [ebp-1010h]
    uint32_t v5; // [esp+18h] [ebp-100Ch]
    char finalmsg[4100]; // [esp+1Ch] [ebp-1008h] BYREF

    iassert( Sys_IsMainThread() );
    LargeLocalReset();
    buf_cursor::ResetAll();
    XAnimResetLoadState();
    R_PopRemoteScreenUpdate();
    Com_SyncThreads();
#ifdef KISAK_MP
    if (!com_dedicated->current.enabled)
#endif
    {
        R_ComErrorCleanup();
    }
    Cmd_ComErrorCleanup();
    Dvar_SetInAutoExec(0);
    if (IsFastFileLoad())
        DB_Cleanup();
    Com_ClearTempMemory();
    if (!IsFastFileLoad())
        FX_UnregisterAll();
    if (ProfLoad_IsActive())
        ProfLoad_Deactivate();
    Dvar_SetIntByName("cl_paused", 0);
    FS_PureServerSetLoadedIwds((char*)"", (char*)"");
    SEH_UpdateLanguageInfo();
    v3 = com_errorMessage;
    v2 = finalmsg;
    do
    {
        v1 = *v3;
        *v2++ = *v3++;
    } while (v1);
    if (errorcode == ERR_DISCONNECT)
    {
        if (com_errorMessage[0])
        {
            src = SEH_LocalizeTextMessage(com_errorMessage, "error message", LOCMSG_NOERR);
            if (src)
                I_strncpyz(com_errorMessage, src, 4096);
        }
    }
    else
    {
        if (cls.uiStarted && errorcode != ERR_DROP)
        {
            MenuScreenForError = UI_GetMenuScreenForError();
            UI_SetActiveMenu(0, (uiMenuCommand_t)MenuScreenForError);
        }
        Com_SetErrorMessage(com_errorMessage);
    }
    if (fs_debug && fs_debug->current.integer == 2)
        Dvar_SetInt((dvar_s*)fs_debug, 0);
    SND_ErrorCleanup();
    Com_CleanupBsp();
    KISAK_NULLSUB();
    Com_ResetParseSessions();
    CL_FlushDebugServerData();
    CL_UpdateDebugServerData();
    FS_ResetFiles();
    if (errorcode == ERR_DROP)
        Cbuf_Init();
    v5 = Sys_Milliseconds();
    if ((int)(v5 - lastErrorTime) >= 100)
    {
        errorCount = 0;
    }
    else if (++errorCount > 3)
    {
        errorcode = ERR_FATAL;
    }
    lastErrorTime = v5;
    if (errorcode != ERR_SERVERDISCONNECT && errorcode != ERR_DROP && errorcode != ERR_DISCONNECT)
        Sys_Error("%s", com_errorMessage);
    updateScreenCalled = 0;
    if (errorcode == ERR_SERVERDISCONNECT)
    {
        Com_ShutdownInternal("EXE_DISCONNECTEDFROMOWNLISTENSERVER");
    }
    else
    {
        if (errorcode != ERR_DROP && errorcode != ERR_DISCONNECT)
            MyAssertHandler(
                ".\\qcommon\\common.cpp",
                1163,
                0,
                "%s\n\t(errorcode) = %i",
                "(errorcode == ERR_DROP || errorcode == ERR_DISCONNECT)",
                errorcode);
        if (errorcode == ERR_DROP)
        {
            Com_PrintError(CON_CHANNEL_SYSTEM, "********************\nERROR: %s\n********************\n", com_errorMessage);
            if (cls.uiStarted && !com_fixedConsolePosition)
                CL_ConsoleFixPosition();
        }
        else
        {
            Com_Printf(CON_CHANNEL_SYSTEM, "********************\nDisconnecting: %s\n********************\n", com_errorMessage);
        }
        Com_ShutdownInternal(finalmsg);
#ifdef KISAK_UNIFIED_RUNTIME
        // ERR_DISCONNECT tears down the local campaign server with a Com_Restart.
        // Queue frontend restoration only after that restart has finished; a
        // command queued by CL_DisconnectLocalClient is discarded with the old
        // session's command processing during this cleanup path.
        if (errorcode == ERR_DISCONNECT && CL_ConsumeCampaignFrontendRestoreRequest())
        {
            Com_ClearCampaignMapLoadErrorForFrontendRestore();
            Com_Printf(CON_CHANNEL_SYSTEM,
                "Unified campaign disconnect: restoring the CoD4 single-player frontend after shutdown.\n");
            Cbuf_AddText(0, "kisak_frontend sp\n");
        }
#endif
        if (errorcode == ERR_DROP && QuitOnError())
            Com_Quit_f();
    }
#ifdef KISAK_MP
    bgs = 0;
#endif
    com_fixedConsolePosition = 0;
    NET_RestartDebug();
    com_errorEntered = 0;
}

void Com_AddStartupCommands()
{
    int v0; // eax
    int i; // [esp+0h] [ebp-414h]
    char localBuffer[1036]; // [esp+4h] [ebp-410h] BYREF

    for (i = 0; i < com_numConsoleLines; ++i)
    {
        iassert( com_consoleLines[i] );
        if (*com_consoleLines[i])
        {
            Com_sprintf(localBuffer, 0x401u, "%s\n", com_consoleLines[i]);
            v0 = CL_ControllerIndexFromClientNum(0);
            Cbuf_ExecuteBuffer(0, v0, localBuffer);
        }
    }
}

cmd_function_s Com_Error_f_VAR;
cmd_function_s Com_Crash_f_VAR;
cmd_function_s Com_Freeze_f_VAR;
cmd_function_s Com_Assert_f_VAR;
cmd_function_s Com_Quit_f_VAR;
cmd_function_s Com_WriteConfig_f_VAR;
cmd_function_s Com_WriteDefaults_f_VAR;

static const char* comInitAllocName = "$init";
void __cdecl Com_Init_Try_Block_Function(char* commandLine)
{
    int v1; // eax
    char* s; // [esp+14h] [ebp-8h]
    uint32_t initStartTime; // [esp+18h] [ebp-4h]

    Com_Printf(CON_CHANNEL_SYSTEM, "%s %s build %s %s\n", "KisakCoD4", "1.0", CPUSTRING, __DATE__);
#ifdef KISAK_UNIFIED_RUNTIME
    UnifiedRuntime_ReportStartupStage("Com_Init: parsing startup command line");
#endif
    Com_ParseCommandLine(commandLine);
    SL_Init();
    Swap_Init();
    Cbuf_Init();
    Cmd_Init();
    Com_StartupVariable(0);
    Com_InitDvars();
#ifdef KISAK_UNIFIED_RUNTIME
    UnifiedRuntime_ReportStartupStage("Com_Init: core dvars initialized");
#endif
    CCS_InitConstantConfigStrings();
    initStartTime = 0;
    if (IsFastFileLoad())
    {
        PMem_Init();
        DB_SetInitializing(1);
        Com_Printf(CON_CHANNEL_CONSOLEONLY, "begin $init\n");
        initStartTime = Sys_Milliseconds();
        PMem_BeginAlloc(comInitAllocName, 1u);
    }
    if (IsFastFileLoad())
        Com_InitXAssets();
#ifdef KISAK_UNIFIED_RUNTIME
    UnifiedRuntime_ReportStartupStage("Com_Init: fastfile database thread initialized");
#endif
#ifdef KISAK_UNIFIED_RUNTIME
    UnifiedRuntime_ReportStartupStage("Com_Init: initializing client key commands");
#endif
    CL_InitKeyCommands();
#ifdef KISAK_UNIFIED_RUNTIME
    UnifiedRuntime_ReportStartupStage("Com_Init: client key commands initialized");
    UnifiedRuntime_ReportStartupStage("Com_Init: filesystem initialization entered");
#endif
    FS_InitFilesystem();
#ifdef KISAK_UNIFIED_RUNTIME
    UnifiedRuntime_ReportStartupStage("Com_Init: filesystem initialized");
#endif
    Con_InitChannels();
#ifdef KISAK_MP
    LiveStorage_Init();
#ifdef KISAK_UNIFIED_RUNTIME
    UnifiedRuntime_ReportStartupStage("Com_Init: live storage initialized");
#endif
#endif
    for (int localClientNum = 0; localClientNum < 1; ++localClientNum)
        Com_StartupConfigs(localClientNum);
    v1 = CL_ControllerIndexFromClientNum(0);
    Cbuf_Execute(0, v1);
#ifdef KISAK_UNIFIED_RUNTIME
    UnifiedRuntime_ReportStartupStage("Com_Init: startup configs executed");
#endif
    if ((dvar_modifiedFlags & 0x20) != 0)
        Com_InitDvars();
    com_recommendedSet = Dvar_RegisterBool("com_recommendedSet", 0, DVAR_ARCHIVE, "Use recommended settings");
#ifdef KISAK_UNIFIED_RUNTIME
    // Shared unified settings skip automatic hardware recommendations, but
    // rendering still consumes the real read-only system capability dvars.
    Sys_RegisterInfoDvars();
    Com_Printf(CON_CHANNEL_SYSTEM,
        "Skipping automatic hardware recommendations in the unified runtime; shared settings remain authoritative.\n");
#else
    Com_CheckSetRecommended(0);
#endif
    Com_StartupVariable(0);
    if (!IsFastFileLoad())
        SEH_UpdateLanguageInfo();
#ifdef KISAK_MP
    if (com_dedicated->current.integer)
        CL_InitDedicated();
#endif
    Com_InitHunkMemory();
#ifdef KISAK_UNIFIED_RUNTIME
    UnifiedRuntime_ReportStartupStage("Com_Init: hunk memory initialized");
#endif
    Hunk_InitDebugMemory();
#ifdef KISAK_UNIFIED_RUNTIME
    UnifiedRuntime_ReportStartupStage("Com_Init: hunk debug memory initialized");
#endif
    dvar_modifiedFlags &= ~1u;
    com_codeTimeScale = 1.0;
    // (SP)
    //com_attractmode = Dvar_RegisterBool("com_attractmode", 1, 1u, "Run attract mode");
    //com_attractmodeduration = Dvar_RegisterInt(
    //    "com_attractmodeduration",
    //    90,
    //    0,
    //    120,
    //    0,
    //    "Time when controller is unused before attract mode is enabled");
    //Live_Init();
    ProfLoad_Init();
#ifdef KISAK_UNIFIED_RUNTIME
    UnifiedRuntime_ReportStartupStage("Com_Init: profiler initialized");
#endif
    if (com_developer->current.integer)
    {
        Cmd_AddCommandInternal("error", Com_Error_f, &Com_Error_f_VAR);
        Cmd_AddCommandInternal("crash", Com_Crash_f, &Com_Crash_f_VAR);
        Cmd_AddCommandInternal("freeze", Com_Freeze_f, &Com_Freeze_f_VAR);
        Cmd_AddCommandInternal("assert", Com_Assert_f, &Com_Assert_f_VAR);
    }
    Cmd_AddCommandInternal("quit", Com_Quit_f, &Com_Quit_f_VAR);
    Cmd_AddCommandInternal("writeconfig", Com_WriteConfig_f, &Com_WriteConfig_f_VAR);
    Cmd_AddCommandInternal("writedefaults", Com_WriteDefaults_f, &Com_WriteDefaults_f_VAR);
#ifdef KISAK_MP
    s = va("%s %s build %s %s", "CoD4 MP", "1.0", getBuildNumber(), CPUSTRING);
#elif KISAK_SP
    s = va("%s %s build %s %s", "CoD4", "1.0", getBuildNumber(), CPUSTRING);
#endif
    version = Dvar_RegisterString("version", "", DVAR_ROM, "Game version");
    Dvar_SetString(version, s);
    shortversion = Dvar_RegisterString("shortversion", "1.0", DVAR_ROM | DVAR_SERVERINFO, "Short game version");
    Sys_Init();
#ifdef KISAK_UNIFIED_RUNTIME
    UnifiedRuntime_ReportStartupStage("Com_Init: system services initialized");
#endif
#ifdef KISAK_MP
    Netchan_Init(__rdtsc());
#endif
    Scr_InitVariables();
    Scr_Init();
    Com_SetScriptSettings();
#ifdef KISAK_UNIFIED_RUNTIME
    UnifiedRuntime_ReportStartupStage("Com_Init: script VM initialized");
#endif
    XAnimInit();
#ifdef KISAK_UNIFIED_RUNTIME
    UnifiedRuntime_ReportStartupStage("Com_Init: animation system initialized");
#endif
    DObjInit();
#ifdef KISAK_UNIFIED_RUNTIME
    UnifiedRuntime_ReportStartupStage("Com_Init: DObj system initialized");
#endif
    SV_Init();
#ifdef KISAK_UNIFIED_RUNTIME
    UnifiedRuntime_ReportStartupStage("Com_Init: server system initialized");
#endif
#ifdef KISAK_MP
    NET_Init();
#endif
#ifdef KISAK_XBOX
    ScrPlace_Init();
#endif

#ifdef KISAK_MP
    Dvar_ClearModified((dvar_s*)com_dedicated);
    if (!com_dedicated->current.integer)
    {
        KISAK_NULLSUB();
        CL_InitOnceForAllClients();
        for (int localClientNum = 0; localClientNum < 1; ++localClientNum)
            CL_Init(localClientNum);
    }
#elif KISAK_SP
    CL_InitOnceForAllClients();
    CL_Init(0);
#ifdef KISAK_UNIFIED_RUNTIME
        UnifiedRuntime_ReportStartupStage("Com_Init: client systems initialized");
#endif
#endif
    com_frameTime = Sys_Milliseconds();
    Com_StartupVariable(0);

#ifdef KISAK_MP
    if (!com_dedicated->current.integer)
#endif
    {
#ifdef KISAK_UNIFIED_RUNTIME
		const BOOL initializeAudioAtStartup = UnifiedRuntime_ShouldInitializeAudioAtStartup();
		const BOOL audioDriverInitialized = initializeAudioAtStartup && SND_InitDriver() ? TRUE : FALSE;
		UnifiedRuntime_RecordAudioDriverInitialization(audioDriverInitialized);
		UnifiedRuntime_ReportStartupStage("Com_Init: audio driver initialization returned");
#else
		SND_InitDriver();
#endif
        R_InitThreads();
#ifdef KISAK_UNIFIED_RUNTIME
        UnifiedRuntime_ReportStartupStage("Com_Init: render workers initialized");
#endif
        //KISAK_NULLSUB();
        CL_InitRenderer();
#ifdef KISAK_UNIFIED_RUNTIME
        UnifiedRuntime_ReportStartupStage("Com_Init: renderer initialized");
#endif
        //KISAK_NULLSUB();
        iassert(!cls.soundStarted);
        cls.soundStarted = 1;
#ifdef KISAK_UNIFIED_RUNTIME
		if (initializeAudioAtStartup)
		{
			SND_Init();
			UnifiedRuntime_RecordAudioCoreInitialization(TRUE);
			UnifiedRuntime_ReportStartupStage("Com_Init: audio core initialized");
		}
#else
        SND_Init();
#endif
    }

#ifdef KISAK_SP
    //Sys_LoadingKeepAlive();
    //Live_InitSigninState();
    SV_InitServerThread();
    //ui_skipMainLockout = Dvar_RegisterBool(
    //    "ui_skipMainLockout",
    //    0,
    //    0,
    //    "True if the page that restricts player control to a single controller is skipped");
    //v8 = Dvar_RegisterInt("ui_startupActiveController", 0, 0, 4, 0, "default active game pad on start up");
    //ui_startupActiveController = v8;
    //if ((g_launchData.activeController & 4) != 0)
    //{
    //    Dvar_SetBoolByName("ui_skipMainLockout", 1);
    //    cl_last_controller_input = g_launchData.activeController & 0xFB;
    //    Dvar_SetIntByName("ui_startupActiveController", cl_last_controller_input);
    //    g_launchData.activeController = 0;
    //    v8 = (const dvar_s *)XSetLaunchData(&g_launchData, 0x3D8u);
    //}
#endif

    COM_PlayIntroMovies();
    if (IsFastFileLoad())
    {
        PMem_EndAlloc(comInitAllocName, 1u);
        DB_SetInitializing(0);
        Com_Printf(CON_CHANNEL_SYSTEM, "end $init %d ms\n", Sys_Milliseconds() - initStartTime);
    }
    com_fullyInitialized = 1;
    Com_Printf(CON_CHANNEL_SYSTEM, "--- Common Initialization Complete ---\n");
    Com_DvarDump(CON_CHANNEL_LOGFILEONLY, 0);
}

void __cdecl Com_Error_f()
{
    if (Cmd_Argc() <= 1)
        Com_Error(ERR_FATAL, "Testing fatal error");
    else
        Com_Error(ERR_DROP, "Testing drop error");
}

void __cdecl Com_Freeze_f()
{
    const char* v0; // eax
    uint32_t start; // [esp+4h] [ebp-Ch]
    float s; // [esp+Ch] [ebp-4h]

    if (Cmd_Argc() == 2)
    {
        v0 = Cmd_Argv(1);
        s = atof(v0);
        start = Sys_Milliseconds();
        while (s >= (double)(int)(Sys_Milliseconds() - start) * 0.001)
            ;
    }
    else
    {
        Com_Printf(CON_CHANNEL_DONT_FILTER, "freeze <seconds>\n");
    }
}

void Com_BeginRedirect(char *buffer, int buffersize, void (*flush)(char *))
{
    if (!buffer || !buffersize || !flush)
        return;
    rd_buffer = buffer;
    rd_buffersize = buffersize;
    rd_flush = flush;

    *rd_buffer = 0;
}

void Com_EndRedirect(void)
{
    if (rd_flush) {
        rd_flush(rd_buffer);
    }

    rd_buffer = NULL;
    rd_buffersize = 0;
    rd_flush = NULL;
}


/*
=================
Com_Crash_f

A way to force a bus error for development reasons
=================
*/
void __cdecl Com_Crash_f()
{
    *(volatile int *)0 = 0x12345678;
}

void __cdecl Com_Assert_f()
{
    MyAssertHandler(".\\qcommon\\common.cpp", 2323, 0, "%s", "a");
}

void COM_PlayIntroMovies()
{
#ifdef KISAK_MP
    if (!com_dedicated->current.integer)
#endif
    {
        if (!com_introPlayed->current.enabled)
        {
            Cbuf_AddText(0, "cinematic IW_logo startup\n");
            Dvar_SetString((dvar_s *)nextmap, (char *)"cinematic atvi startup; set nextmap cinematic cod_intro startup");
            Dvar_SetBool((dvar_s *)com_introPlayed, 1);
        }
    }
}

const char *s_lockThreadNames[4] = { "none", "minimal", "all" };

void Com_InitDvars()
{
#ifdef KISAK_MP
#ifdef KISAK_UNIFIED_RUNTIME
    Dvar_RegisterBool(
        "kisak_runtimeDiagnostics",
        0,
        DVAR_NOFLAG,
        "Enable temporary unified-runtime engine investigation traces");
#endif
    Dvar_RegisterBool(
        "kisak_t4_bot_warfare",
        0,
        DVAR_NOFLAG,
        "Load the optional T4SP Bot Warfare scripts for T4 co-op maps");
    iw3_campaign_save_verbose = Dvar_RegisterBool(
        "iw3_campaign_save_verbose",
        0,
        DVAR_ARCHIVE,
        "Log every repeated known IW3 campaign autosave failure instead of suppressing duplicates");
    iw3_campaign_save_failure_count = Dvar_RegisterInt(
        "iw3_campaign_save_failure_count",
        0,
        0,
        INT_MAX,
        DVAR_ROM,
        "Number of known IW3 campaign autosave failures observed this process");
    #if !defined(DEDICATED) && !defined(KISAK_DEDICATED)
        com_dedicated = Dvar_RegisterEnum("dedicated", g_dedicatedEnumNames, 0, DVAR_LATCH, "True if this is a dedicated server");
    #else
        com_dedicated = Dvar_RegisterEnum("dedicated", g_dedicatedEnumNames, 2, DVAR_LATCH, "True if this is a dedicated server");
    #endif

    #if !defined(DEDICATED) && !defined(KISAK_DEDICATED)
        if (com_dedicated->current.integer)
            Dvar_RegisterEnum("dedicated", g_dedicatedEnumNames, 0, DVAR_ROM, "True if this is a dedicated server");
    #endif
#endif

#ifdef KISAK_MP
    com_maxfps = Dvar_RegisterInt("com_maxfps", 85, 0, 1000, DVAR_ARCHIVE, "Cap frames per second");
#elif KISAK_SP
    com_maxfps = Dvar_RegisterInt("com_maxfps", 0, 0, 1000, DVAR_ARCHIVE, "Cap frames per second");
#endif

    useFastFile = Dvar_RegisterBool(
        "useFastFile",
        1,
        DVAR_INIT,
        "Enables loading data from fast files. Only tools can run without fast files.");
    sys_lockThreads = Dvar_RegisterEnum(
        "sys_lockThreads",
        s_lockThreadNames,
        0,
        DVAR_NOFLAG,
        "Prevents specified threads from changing CPUs; improves profiling and may fix some bugs, but can hurt performance");

    sys_smp_allowed = Dvar_RegisterBool("sys_smp_allowed", Sys_GetCpuCount() > 1u, DVAR_INIT, "Allow multi-threading");
#ifdef KISAK_MP
    com_masterServerName = Dvar_RegisterString(
        "masterServerName",
        "cod4master.activision.com",
        DVAR_CHEAT,
        "Master server name for listing public inet games");
    com_authServerName = Dvar_RegisterString(
        "authServerName",
        "cod4master.activision.com",
        DVAR_CHEAT,
        "Authentication server name for listing public inet games");
    com_masterPort = Dvar_RegisterInt("masterPort", 20810, 0, 0xFFFF, DVAR_CHEAT, "Master server port");
    com_authPort = Dvar_RegisterInt("authPort", 20800, 0, 0xFFFF, DVAR_CHEAT, "Auth server port");
#endif
    com_developer = Dvar_RegisterInt("developer", 0, 0, 2, DVAR_NOFLAG, "Enable development options");
    com_developer_script = Dvar_RegisterBool("developer_script", 0, DVAR_NOFLAG, "Enable developer script comments");
    com_developer_script_abort_on_error = Dvar_RegisterBool("developer_script_abort_on_error", 0, DVAR_NOFLAG, "Halt Execution when an error is found in the scripts (Retail does not do this)"); // LWSS ADD
#ifdef KISAK_UNIFIED_RUNTIME
    constexpr int defaultLogfileMode = 2;
#else
    constexpr int defaultLogfileMode = 1;
#endif
    com_logfile = Dvar_RegisterInt(
        "logfile",
        defaultLogfileMode,
        0,
        2,
        DVAR_NOFLAG,
        "Write to log file - 0 = disabled, 1 = buffered file write, 2 = flush after every message");
    com_statmon = Dvar_RegisterBool("com_statmon", 0, 0, "Draw stats monitor");
#ifdef KISAK_MP
    com_timescale = Dvar_RegisterFloat("com_timescale", 1.0, 0.001f, 1000.0f, DVAR_SYSTEMINFO | DVAR_ROM | DVAR_CHEAT | DVAR_TEMP | DVAR_SAVED, "Scale time of each frame");
#elif KISAK_SP
    com_timescale = Dvar_RegisterFloat("com_timescale", 1.0, 0.001f, 1000.0f, DVAR_SAVED | DVAR_CHEAT | DVAR_ROM | DVAR_SYSTEMINFO, "Scale time of each frame");
#endif
    dev_timescale = Dvar_RegisterFloat("timescale", 1.0, 0.001f, 1000.0f, DVAR_CHEAT | DVAR_SYSTEMINFO, "Scale time of each frame");
    com_fixedtime = Dvar_RegisterInt("fixedtime", 0, 0, 1000, 0x80u, "Use a fixed time rate for each frame");
    com_maxFrameTime = Dvar_RegisterInt(
        "com_maxFrameTime",
        100,
        50,
        5000,
        DVAR_NOFLAG,
        "Time slows down if a frame takes longer than this many milliseconds");
    sv_paused = Dvar_RegisterInt("sv_paused", 0, 0, 2, DVAR_ROM, "Pause the server");
    cl_paused = Dvar_RegisterInt("cl_paused", 0, 0, 2, DVAR_ROM, "Pause the client");
    cl_paused_simple = Dvar_RegisterBool(
        "cl_paused_simple",
        0,
        DVAR_NOFLAG,
        "Toggling pause won't do any additional special processing if true.");
    com_sv_running = Dvar_RegisterBool("sv_running", 0, DVAR_ROM, "Server is running");
    com_filter_output = Dvar_RegisterBool("com_filter_output", 0, DVAR_NOFLAG, "Use console filters for filtering output.");
    com_introPlayed = Dvar_RegisterBool("com_introPlayed", 0, DVAR_ARCHIVE, "Intro movie has been played");
    com_animCheck = Dvar_RegisterBool("com_animCheck", 0, DVAR_NOFLAG, "Check anim tree");
    com_hiDef = Dvar_RegisterBool("hiDef", 1, DVAR_ROM, "True if the game video is running in high-def.");
    com_wideScreen = Dvar_RegisterBool(
        "wideScreen",
        1,
        DVAR_ROM,
        "True if the game video is running in 16x9 aspect, false if 4x3.");
}

bool __cdecl Com_IsRuntimeDiagnosticsEnabled()
{
    const dvar_s *diagnostics = Dvar_FindVar("kisak_runtimeDiagnostics");
    return diagnostics && diagnostics->type == DVAR_TYPE_BOOL && diagnostics->current.enabled;
}

void __cdecl Com_StartupConfigs(int localClientNum)
{
    Com_InitPlayerProfiles(localClientNum);
}

void Com_InitXAssets()
{
    DB_InitThread();
}

void __cdecl Com_WriteDefaultsToFile(char* filename)
{
    int file = FS_FOpenFileWrite(filename);
    if (file)
    {
        FS_Printf(file, "// generated by Call of Duty, do not modify\n");
        Dvar_WriteDefaults(file);
        FS_FCloseFile(file);
    }
    else
    {
        Com_Printf(CON_CHANNEL_SYSTEM, "Couldn't write %s.\n", filename);
    }
}

void __cdecl Com_WriteConfig_f()
{
    char* v0; // eax
    char filename[68]; // [esp+0h] [ebp-48h] BYREF

    if (Cmd_Argc() == 2)
    {
        v0 = (char*)Cmd_Argv(1);
        I_strncpyz(filename, v0, 64);
        Com_DefaultExtension(filename, 0x40u, ".cfg");
        Com_Printf(CON_CHANNEL_DONT_FILTER, "Writing %s.\n", filename);
        Com_WriteConfigToFile(0, filename);
    }
    else
    {
        Com_Printf(CON_CHANNEL_DONT_FILTER, "Usage: writeconfig <filename>\n");
    }
}

void __cdecl Com_WriteConfigToFile(int localClientNum, char* filename)
{
    int file = FS_FOpenFileWriteToDir(filename, (char*)"players");
    if (file)
    {
        FS_Printf(file, "// generated by Call of Duty, do not modify\n");
        FS_Printf(file, "unbindall\n");
        Key_WriteBindings(localClientNum, file);
        Dvar_WriteVariables(file);
        Con_WriteFilterConfigString(file);
        FS_FCloseFile(file);
    }
    else
    {
        Com_Printf(CON_CHANNEL_SYSTEM, "Couldn't write %s.\n", filename);
    }
}

void __cdecl Com_WriteDefaults_f()
{
    char* v0; // eax
    char filename[68]; // [esp+0h] [ebp-48h] BYREF

    if (Cmd_Argc() == 2)
    {
        v0 = (char*)Cmd_Argv(1);
        I_strncpyz(filename, v0, 64);
        Com_DefaultExtension(filename, 0x40u, ".cfg");
        Com_Printf(CON_CHANNEL_DONT_FILTER, "Writing %s.\n", filename);
        Com_WriteDefaultsToFile(filename);
    }
    else
    {
        Com_Printf(CON_CHANNEL_DONT_FILTER, "Usage: writedefaults <filename>\n");
    }
}

double __cdecl Com_GetTimescaleForSnd()
{
    if (com_fixedtime->current.integer)
        return (double)com_fixedtime->current.integer;
    return (float)(com_timescale->current.value * dev_timescale->current.value);
}

void __cdecl Com_AdjustMaxFPS(int* maxFPS)
{
    int maxUserCmdsPerSecond; // [esp+0h] [ebp-4h]

    if (com_timescaleValue < 1.0)
    {
        maxUserCmdsPerSecond = (int)(com_timescaleValue * 320.0);
        if (maxUserCmdsPerSecond < 1)
            maxUserCmdsPerSecond = 1;
        if (!*maxFPS || *maxFPS > maxUserCmdsPerSecond)
            *maxFPS = maxUserCmdsPerSecond;
    }
}

#ifdef KISAK_MP
void Com_DedicatedModified()
{
    int localClientNum; // [esp+0h] [ebp-4h]

    if ((com_dedicated->flags & 0x40) == 0)
    {
        iassert( com_dedicated->flags & DVAR_LATCH );
        if (com_dedicated->latched.integer != com_dedicated->current.integer)
        {
            com_dedicated = Dvar_RegisterEnum(
                "dedicated",
                g_dedicatedEnumNames,
                0,
                DVAR_LATCH,
                "True if this is a dedicated server");
            if (com_dedicated->current.integer)
                Dvar_RegisterEnum("dedicated", g_dedicatedEnumNames, 0, DVAR_ROM, "True if this is a dedicated server");
            if (!com_dedicated->current.integer)
                MyAssertHandler(
                    ".\\qcommon\\common.cpp",
                    3735,
                    0,
                    "%s\n\t(com_dedicated->current.integer) = %i",
                    "(com_dedicated->current.integer != 0)",
                    com_dedicated->current.integer);
            if ((com_dedicated->flags & 0x40) == 0)
                MyAssertHandler(
                    ".\\qcommon\\common.cpp",
                    3736,
                    0,
                    "%s\n\t(com_dedicated->flags) = %i",
                    "(com_dedicated->flags & (1 << 6))",
                    com_dedicated->flags);
            Dvar_ClearModified((dvar_s*)com_dedicated);
            for (localClientNum = 0; localClientNum < 1; ++localClientNum)
                CL_Shutdown(localClientNum);
            CL_ShutdownRef();
            CL_InitDedicated();
            SV_AddDedicatedCommands();
        }
    }
}
#elif KISAK_SP
static void Com_AttractMode(int localClientNum)
{
    // KISAKTODO
    //const char *TopActiveMenuName; // r3
    //const char *v3; // r11
    //const char *v4; // r9
    //const char *v5; // r10
    //int v6; // r7
    //const char *v7; // r9
    //const char *v8; // r10
    //int v9; // r7
    //const char *v10; // r10
    //int v11; // r8
    //int LastGamePadEventTime; // r3
    //
    //if (!Live_IsSystemUiActive()
    //    && com_attractmode->current.enabled
    //    && CL_GetLocalClientConnectionState(localClientNum) == CA_DISCONNECTED
    //    && !Con_IsActive(localClientNum))
    //{
    //    TopActiveMenuName = UI_GetTopActiveMenuName(localClientNum);
    //    v3 = TopActiveMenuName;
    //    if (TopActiveMenuName)
    //    {
    //        v4 = "main";
    //        v5 = TopActiveMenuName;
    //        do
    //        {
    //            v6 = *(uint8_t *)v5 - *(uint8_t *)v4;
    //            if (!*v5)
    //                break;
    //            ++v5;
    //            ++v4;
    //        } while (!v6);
    //        if (!v6)
    //            goto LABEL_18;
    //        v7 = "main_lockout";
    //        v8 = TopActiveMenuName;
    //        do
    //        {
    //            v9 = *(uint8_t *)v8 - *(uint8_t *)v7;
    //            if (!*v8)
    //                break;
    //            ++v8;
    //            ++v7;
    //        } while (!v9);
    //        if (!v9)
    //            goto LABEL_18;
    //        v10 = "main_text";
    //        do
    //        {
    //            v11 = *(uint8_t *)v3 - *(uint8_t *)v10;
    //            if (!*v3)
    //                break;
    //            ++v3;
    //            ++v10;
    //        } while (!v11);
    //        if (!v11)
    //        {
    //        LABEL_18:
    //            LastGamePadEventTime = CL_GetLastGamePadEventTime();
    //            if (LastGamePadEventTime > 0
    //                && com_frameTime > LastGamePadEventTime
    //                && com_frameTime - LastGamePadEventTime > 1000 * com_attractmodeduration->current.integer)
    //            {
    //                CL_ResetLastGamePadEventTime();
    //                CIN_PlayAttractModeMovie();
    //            }
    //        }
    //    }
    //}
}
#endif

void __cdecl Com_Frame_Try_Block_Function()
{
    float deltaTime; // [esp+4h] [ebp-78h]
    int lastFrameIndex; // [esp+68h] [ebp-14h]
    int msec; // [esp+6Ch] [ebp-10h]
    int minMsec; // [esp+74h] [ebp-8h]
    int maxFPS; // [esp+78h] [ebp-4h] BYREF
	const bool traceFrontendFrame = InterlockedCompareExchange(&g_unifiedFrontendTraceFrames, 0, 0) > 0;
	if (traceFrontendFrame)
		InterlockedDecrement(&g_unifiedFrontendTraceFrames);
	auto tracePhase = [traceFrontendFrame](const char *phase)
	{
		if (traceFrontendFrame)
			Com_Printf(CON_CHANNEL_SYSTEM, "Unified frame trace: frame=%d phase=%s thread=%lu\n",
				com_frameNumber, phase, GetCurrentThreadId());
	};
	tracePhase("begin");

    iassert(cmd_args.nesting == -1);

    Com_WriteConfiguration(0);
#ifdef KISAK_SP
    CL_CheckStartPlayingDemo();
#endif
    SetAnimCheck(com_animCheck->current.enabled);
    minMsec = 1;
    maxFPS = com_maxfps->current.integer;
    Com_AdjustMaxFPS(&maxFPS);
    if (maxFPS > 0)
    {
#ifdef KISAK_MP
        if (!com_dedicated->current.integer)
#endif
        {
            // Ceil the millisecond interval; floor division permits 60 FPS to
            // run at 62.5 FPS before scheduling variation.
            minMsec = (1000 + maxFPS - 1) / maxFPS;
            iassert(minMsec >= 0);
            if (!minMsec)
                minMsec = 1;
        }
    }
    Win_UpdateThreadLock();
    iassert(minMsec > 0);

    lastFrameIndex = com_lastFrameIndex & 0x80000000;
    if (com_lastFrameIndex < 0)
        lastFrameIndex = 0;

    ++com_lastFrameIndex;

#ifdef KISAK_MP
    if (com_dedicated->current.integer)
    {
        PROF_SCOPED("MaxFPSSpin");
        while (1)
        {
            Com_EventLoop();
            com_frameTime = Sys_Milliseconds();
            if (com_frameTime - com_lastFrameTime[lastFrameIndex] < 0)
                com_lastFrameTime[lastFrameIndex] = com_frameTime;
            msec = com_frameTime - com_lastFrameTime[lastFrameIndex];
            if (msec >= minMsec)
                break;
            NET_Sleep(1);
        }
        com_lastFrameTime[lastFrameIndex] = com_frameTime;
    }
    else
#endif
    {
        KISAK_NULLSUB();
        PROF_SCOPED("MaxFPSSpin");
        while (1)
        {
            Com_EventLoop();
            com_frameTime = Sys_Milliseconds();
            if (com_frameTime - com_lastFrameTime[lastFrameIndex] < 0)
                com_lastFrameTime[lastFrameIndex] = com_frameTime;
            if (com_frameTime - com_lastFrameTime[lastFrameIndex] > 0)
                break;
            NET_Sleep(1);
        }

        int v4;
        if (com_frameTime - com_lastFrameTime[lastFrameIndex] < minMsec)
            v4 = minMsec;
        else
            v4 = com_frameTime - com_lastFrameTime[lastFrameIndex];
        com_lastFrameTime[lastFrameIndex] += v4;
        msec = lastFrameIndex + v4;
        if (!(lastFrameIndex + v4))
            msec = 1;
    }

    Cbuf_Execute(0, CL_ControllerIndexFromClientNum(0));
	tracePhase("command-buffer-complete");
    iassert(msec > 0);
    msec = Com_ModifyMsec(msec);
    iassert(msec > 0);
    msec = SV_Frame(msec);
	tracePhase("server-frame-complete");

#ifdef KISAK_MP
    Com_DedicatedModified();

    if (!com_dedicated->current.integer)
#endif
    {
        R_SetEndTime(com_lastFrameTime[lastFrameIndex]);

        {
            PROF_SCOPED("pre frame");
            CL_RunOncePerClientFrame(0, msec);
			tracePhase("client-once-per-frame-complete");
            Com_EventLoop();
#ifdef KISAK_MP
            for (int localClientNum = 0; localClientNum < 1; ++localClientNum)
            {
                Cbuf_Execute(localClientNum, CL_ControllerIndexFromClientNum(localClientNum));
            }
#elif KISAK_SP
            Cbuf_Execute(0, CL_ControllerIndexFromClientNum(0));
            Com_AttractMode(0);
            //if (!cl_multi_gamepads_enabled) // KISAKTODO?
            //{
            //    v20 = 2;
            //    v21 = com_gamePadCheats;
            //    do
            //    {
            //        Com_UpdateGamePadCheat(0, v21);
            //        --v20;
            //        ++v21;
            //    } while (v20);
            //}
#endif
        }
		tracePhase("pre-client-frame-complete");

        {
            PROF_SCOPED("CL_Frame");
#ifdef KISAK_MP
            // The campaign bot view has its own client connection and time
            // delta. Run its ordinary client frame so CL_SetCGameTime can
            // advance that connection from its snapshots before CGame draws
            // it. The observer is only active for the opt-in campaign view;
            // ordinary multiplayer remains a single client frame here.
            for (int localClientNum = 0; localClientNum < CLIENT_OBSERVER_CONTEXT_COUNT; ++localClientNum)
            {
                if (localClientNum == 0
                    || CL_IsCampaignLocalHuman(localClientNum)
                    || (CL_IsCampaignSplitScreenEnabled() && clientUIActives[localClientNum].isRunning))
                {
                    CL_Frame(localClientNum);
                }
            }
#elif KISAK_SP
            CL_Frame(0, msec);
#endif
        }
		tracePhase("client-frame-complete");

#ifdef KISAK_MP
        dvar_modifiedFlags &= ~2u;
        Com_UpdateMenu();
		tracePhase("menu-update-complete");
#endif
        SCR_UpdateScreen();
		tracePhase("screen-update-complete");
        Ragdoll_Update(msec);
		tracePhase("ragdoll-update-complete");
        iassert(Sys_IsMainThread());
#ifdef KISAK_SP
        //SCR_UpdateRumble(); // KISAKTODO
#endif
        deltaTime = cls.frametime * EQUAL_EPSILON;
        DevGui_Update(0, deltaTime);
        Com_Statmon();
        R_WaitEndTime();
		tracePhase("frame-end-wait-complete");
    }

#ifdef KISAK_SP
    //if (g_launchData.startupText[0])
    //{
    //    I_strncpyz(v35, g_launchData.startupText, 2048);
    //    memset(g_launchData.startupText, 0, sizeof(g_launchData.startupText));
    //    XSetLaunchData(&g_launchData, 0x3D8u);
    //    Com_Error(ERR_DROP, v35);
    //}
#endif
}

void __cdecl Com_WriteConfiguration(int localClientNum)
{
    char configFile[68]; // [esp+0h] [ebp-48h] BYREF

    if (com_fullyInitialized && (dvar_modifiedFlags & 1) != 0)
    {
        dvar_modifiedFlags &= ~1u;
        if (Com_HasPlayerProfile())
        {
#ifdef KISAK_MP
            Com_BuildPlayerProfilePath(configFile, 64, "config_mp.cfg");
#elif KISAK_SP
            Com_BuildPlayerProfilePath(configFile, 64, "config.cfg");
#endif
            Com_WriteConfigToFile(localClientNum, configFile);
        }
    }
}

int __cdecl Com_ModifyMsec(int msec)
{
    int clampTime; // [esp+18h] [ebp-Ch]
    int originalMsec; // [esp+1Ch] [ebp-8h]
    bool useTimescale; // [esp+23h] [ebp-1h]

    originalMsec = msec;
    if (com_fixedtime->current.integer)
    {
        msec = com_fixedtime->current.integer;
        useTimescale = 1;
    }
    else if (com_timescale->current.value == 1.0 && com_codeTimeScale == 1.0 && dev_timescale->current.value == 1.0)
    {
        useTimescale = 0;
    }
    else
    {
        msec = SnapFloatToInt(dev_timescale->current.value * (com_codeTimeScale * (com_timescale->current.value * (double)msec)));        
        useTimescale = 1;
    }

    if (msec < 1)
        msec = 1;

#ifdef KISAK_MP
    if (com_dedicated->current.integer)
    {
        if (msec > 500 && msec < 500000)
            Com_PrintWarning(CON_CHANNEL_SYSTEM, "Hitch warning: %i msec frame time\n", msec);
        clampTime = 5000;
    }
    else if (com_sv_running->current.enabled)
#elif KISAK_SP
    if (com_sv_running->current.enabled)
#endif
    {
        clampTime = com_maxFrameTime->current.integer;
    }
    else
    {
        clampTime = 5000;
    }

    if (msec > clampTime)
        msec = clampTime;
    if (useTimescale && originalMsec)
        com_timescaleValue = (float)msec / (float)originalMsec;
    else
        com_timescaleValue = 1.0f;

    return msec;
}

void Com_Statmon()
{
    int timePrevFrame; // [esp+0h] [ebp-4h]

    if (com_statmon->current.enabled)
    {
        if (com_fileAccessed)
        {
            StatMon_Warning(1, 3000, "code_warning_file");
            com_fileAccessed = 0;
        }
        timePrevFrame = timeClientFrame;
        timeClientFrame = Sys_Milliseconds();
        if (com_statmon->current.enabled)
        {
            if (timeClientFrame - timePrevFrame > 33 && timePrevFrame)
                StatMon_Warning(0, 3000, "code_warning_fps");
            if (sv.serverFrameTimeMax > 50.0)
                StatMon_Warning(6, 3000, "code_warning_serverfps");
        }
    }
}

int Com_UpdateMenu()
{
    int result; // eax
    uiMenuCommand_t MenuScreen; // eax
    connstate_t clcState; // [esp+4h] [ebp-4h]

    clcState = clientUIActives[0].connectionState;
#ifdef KISAK_MP
    result = UI_IsFullscreen(0);
#elif KISAK_SP
    result = UI_IsFullscreen();
#endif
    if (!result && clcState == CA_DISCONNECTED)
    {
        MenuScreen = (uiMenuCommand_t)UI_GetMenuScreen();
        return UI_SetActiveMenu(0, MenuScreen);
    }
    return result;
}

void __cdecl Com_AssetLoadUI()
{
    XZoneInfo zoneInfo; // [esp+0h] [ebp-10h] BYREF

    if (IsFastFileLoad())
    {
#ifdef KISAK_UNIFIED_RUNTIME
        zoneInfo.name = "ui_mp";
        zoneInfo.allocFlags = DB_ZONE_UNIFIED_FRONTEND;
        zoneInfo.freeFlags = 0;

        // The MP bootstrap normally assigns ui_mp to DB_ZONE_GAME. Campaign
        // map replacement then unloads it, and Com_Restart tries to load it a
        // second time while the unified frontend zone is still resident.
        // Retire only transient game/load/developer zones, reuse the existing
        // frontend zone, and keep the normal MP menu as the restart baseline.
        DB_UnloadXAssetsByFlags(DB_ZONE_GAME | DB_ZONE_LOAD | DB_ZONE_DEV);
        if (DB_IsXAssetDefault(ASSET_TYPE_MENULIST, "ui_mp/menus.txt"))
            DB_LoadXAssets(&zoneInfo, 1u, 0);
        DB_SelectUnifiedFrontendMenuZone(zoneInfo.name);
#else
#ifdef KISAK_MP
        zoneInfo.name = "ui_mp";
#elif KISAK_SP
        zoneInfo.name = "ui";
#endif
        zoneInfo.allocFlags = DB_ZONE_GAME;
        zoneInfo.freeFlags = DB_ZONE_GAME | DB_ZONE_LOAD | DB_ZONE_DEV;
        DB_LoadXAssets(&zoneInfo, 1u, 0);
#endif
    }
#ifdef KISAK_MP
    UI_SetMap((char*)"", (char*)"");
#elif KISAK_SP
    UI_SetMap((char *)"");
#endif
    R_BeginRemoteScreenUpdate();
    CL_StartHunkUsers();
    R_EndRemoteScreenUpdate();
}

void __cdecl Com_CheckSyncFrame()
{
    iassert( Sys_IsMainThread() );
#ifdef KISAK_SP
    SV_WaitSaveGame();
#endif
    Scr_UpdateRemoteDebugger();
    DB_Update();
}

void __cdecl Com_Frame()
{
#if defined(KISAK_MP) && defined(KISAK_UNIFIED_T5_PROVIDER)
    static const char *framePath=std::getenv("JSG_T5_FRAME_CSV");
    const bool measure=framePath && *framePath && JSG_T5IsGameplayWorld();
    const auto frameStart=measure?std::chrono::steady_clock::now():std::chrono::steady_clock::time_point{};
    FILETIME create{},exit{},kernelStart{},userStart{};
    if(measure) GetProcessTimes(GetCurrentProcess(),&create,&exit,&kernelStart,&userStart);
#endif
#ifdef TRACY_ENABLE
    TracyCFrameMarkStart("Com_Frame");
#endif
    void* Value; // eax

    KISAK_NULLSUB();
    Value = Sys_GetValue(2);

    if (setjmp(*(jmp_buf *)Value))
    {
        Profile_Recover(1);
    }
    else
    {
        Profile_Guard(1);
        Com_CheckSyncFrame();
        {
            PROF_SCOPED("MainThread");
            Com_Frame_Try_Block_Function();
        }
        ++com_frameNumber;
        Profile_Unguard(1);
    }
    Sys_EnterCriticalSection(CRITSECT_COM_ERROR);
    if (com_errorEntered)
    {
        Com_ErrorCleanup();
        Sys_LeaveCriticalSection(CRITSECT_COM_ERROR);
#ifdef KISAK_MP
        if (!com_dedicated->current.integer)
#endif
        {
            CL_InitRenderer();
            Com_StartHunkUsers();
        }
    }
    else
    {
        Sys_LeaveCriticalSection(CRITSECT_COM_ERROR);
    }

#ifdef TRACY_ENABLE
    TracyCFrameMarkEnd("Com_Frame");
#endif
#if defined(KISAK_MP) && defined(KISAK_UNIFIED_T5_PROVIDER)
    if(measure)
    {
        FILETIME kernelEnd{},userEnd{};
        GetProcessTimes(GetCurrentProcess(),&create,&exit,&kernelEnd,&userEnd);
        auto ticks=[](FILETIME t) { return (uint64_t(t.dwHighDateTime)<<32)|t.dwLowDateTime; };
        const double cpuMs=double(ticks(kernelEnd)+ticks(userEnd)-ticks(kernelStart)-ticks(userStart))*0.0001;
        const double wallMs=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-frameStart).count();
        static std::ofstream out(framePath);
        static bool header=false;
        if(!header) { out<<"frame,wall_ms,process_cpu_ms\n"; header=true; }
        out<<com_frameNumber<<','<<wallMs<<','<<cpuMs<<'\n';
        if((com_frameNumber&63)==0) out.flush();
    }
#endif
}

void Com_StartHunkUsers()
{
    void* Value; // eax
    int MenuScreen; // eax

    Value = Sys_GetValue(2);

    if (setjmp(*(jmp_buf *)Value))
        Sys_Error("Error during initialization:\n%s\n", com_errorMessage);
    Com_AssetLoadUI();
    MenuScreen = UI_GetMenuScreen();
    UI_SetActiveMenu(0, (uiMenuCommand_t)MenuScreen);
    IN_Frame();
    Com_EventLoop();
}

void __cdecl Com_CloseLogfiles()
{
    if (logfile)
    {
        FS_FCloseLogFile(logfile);
        logfile = 0;
    }
}

bool __cdecl Com_LogFileOpen()
{
    return logfile != 0;
}

void __cdecl Com_Close()
{
    Com_ShutdownDObj();
    DObjShutdown();
    XAnimShutdown();
#ifdef KISAK_MP
    DB_T4OatClearRuntimeAssetCache();
    DB_IW4OatClearRuntimeAssetCache();
#endif
    Com_ShutdownWorld();
    CM_Shutdown();
#ifdef KISAK_MP
    DB_T4OatReleaseNativeCollision();
#endif
    SND_ShutdownChannels();
    Hunk_Clear();
    if (IsFastFileLoad())
        DB_ShutdownXAssets();
    Scr_Shutdown();
    NET_ShutdownDebug();
    Hunk_ShutdownDebugMemory();
}

void __cdecl Field_Clear(field_t* edit)
{
    memset((uint8_t*)edit->buffer, 0, sizeof(edit->buffer));
    edit->cursor = 0;
    edit->scroll = 0;
    edit->drawWidth = 256;
}

void __cdecl Com_Restart()
{
    CL_ShutdownHunkUsers();
    SV_ShutdownGameProgs();
    Com_ShutdownDObj();
    DObjShutdown();
    XAnimShutdown();
#ifdef KISAK_MP
    DB_T4OatClearRuntimeAssetCache();
    DB_IW4OatClearRuntimeAssetCache();
#endif
    Com_ShutdownWorld();
    CM_Shutdown();
    SND_ShutdownChannels();
    Hunk_Clear();
    Hunk_ResetDebugMem();
    if (IsFastFileLoad())
        DB_ReleaseXAssets();
    Com_SetScriptSettings();
    com_fixedConsolePosition = 0;
#ifdef KISAK_MP
    if (Sys_IsRemoteDebugClient())
        NET_RestartDebug();
    FakeLag_Init();
#endif
    XAnimInit();
    DObjInit();
    Com_InitDObj();
}

void __cdecl Com_SetWeaponInfoMemory(int source)
{
    if (source != 1 && source != 2)
        MyAssertHandler(
            ".\\qcommon\\common.cpp",
            4551,
            0,
            "%s",
            "(source == WEAPMEMSOURCE_SERVER) || (source == WEAPMEMSOURCE_CLIENT)");
    iassert( weaponInfoSource == WEAPMEMSOURCE_NONE );
    weaponInfoSource = source;
}

void __cdecl Com_FreeWeaponInfoMemory(int source)
{
    if (source != 1 && source != 2)
        MyAssertHandler(
            ".\\qcommon\\common.cpp",
            4560,
            0,
            "%s",
            "(source == WEAPMEMSOURCE_SERVER) || (source == WEAPMEMSOURCE_CLIENT)");
    if (source == weaponInfoSource)
    {
        weaponInfoSource = 0;
        BG_ShutdownWeaponDefFiles();
    }
}

int __cdecl Com_AddToString(const char* add, char* msg, int len, int maxlen, int mayAddQuotes)
{
    int addQuotes; // [esp+0h] [ebp-8h]
    int i; // [esp+4h] [ebp-4h]
    int ia; // [esp+4h] [ebp-4h]

    addQuotes = 0;
    if (mayAddQuotes)
    {
        if (*add)
        {
            for (i = 0; i < maxlen - len && add[i]; ++i)
            {
                if (add[i] <= 32)
                {
                    addQuotes = 1;
                    break;
                }
            }
        }
        else
        {
            addQuotes = 1;
        }
    }
    if (addQuotes && len < maxlen)
        msg[len++] = 34;
    for (ia = 0; len < maxlen && add[ia]; ++ia)
        msg[len++] = add[ia];
    if (addQuotes && len < maxlen)
        msg[len++] = 34;
    return len;
}

char __cdecl Com_GetDecimalDelimiter()
{
    int lang; // [esp+0h] [ebp-4h]

    lang = loc_language->current.integer;
    if (lang == 1 || lang == 2 || lang == 3 || lang == 4 || lang == 6 || lang == 7 || lang == 14)
        return 44;
    else
        return 46;
}

void __cdecl Com_LocalizedFloatToString(float f, char* buffer, uint32_t maxlen, uint32_t numDecimalPlaces)
{
    uint32_t charPos; // [esp+8h] [ebp-8h]
    char delimiter; // [esp+Fh] [ebp-1h]

    _snprintf(buffer, maxlen - 1, "%.*f", numDecimalPlaces, f);
    buffer[maxlen - 1] = 0;
    delimiter = Com_GetDecimalDelimiter();
    if (delimiter != 46)
    {
        for (charPos = 0; charPos < maxlen; ++charPos)
        {
            if (buffer[charPos] == 46)
            {
                buffer[charPos] = delimiter;
                return;
            }
        }
    }
}

void __cdecl Com_SyncThreads()
{
#ifndef KISAK_SP // called from Debug_Frame for script debugger
    iassert( Sys_IsMainThread() );
#endif
    R_SyncRenderThread();
#ifdef KISAK_SP
    if (com_sv_running->current.enabled)
        SV_WaitServer();
#endif
    R_WaitWorkerCmds();
}

void __cdecl Com_FreeEvent(char* ptr)
{
    Z_Free(ptr, 10);
}

void Com_CheckError()
{
    int v0; // r31
    //SETJMP_VECTOR4 *Value; // r3

    Sys_EnterCriticalSection(CRITSECT_COM_ERROR);
    //__lwsync();
    v0 = com_errorEntered;
    Sys_LeaveCriticalSection(CRITSECT_COM_ERROR);
    if (v0)
    {
        void * value = Sys_GetValue(2);
        longjmp(*(jmp_buf *)value, -1);
    }
}

#if defined(KISAK_SP) || defined(KISAK_MP)
#include <script/scr_memorytree.h>
#endif

#ifdef KISAK_SP

void Com_ResetFrametime()
{
    com_lastFrameTime[0] = Sys_Milliseconds();
    com_lastFrameTime[1] = com_lastFrameTime[0];
    com_lastFrameTime[2] = com_lastFrameTime[0];
}

bool Com_IsRunningMenuLevel()
{
    return com_sv_running->current.enabled && I_strnicmp(sv_mapname->current.string, "menu_", 5) == 0;
}

void Com_SetTimeScale(float timescale)
{
    iassert(timescale > 0);
    com_codeTimeScale = timescale;
}

#endif // KISAK_SP

#if defined(KISAK_SP) || defined(KISAK_MP)
void Com_XAnimFreeSmallTree(XAnimTree_s *animtree)
{
    XAnimFreeTree(animtree, MT_Free);
}

static void *MT_AllocAnimTree(int size)
{
    return MT_Alloc(size, MT_TYPE_SMALL_ANIM_TREE);
}

XAnimTree_s *Com_XAnimCreateSmallTree(XAnim_s *anims)
{
    return XAnimCreateTree(anims, MT_AllocAnimTree);
}
#endif
