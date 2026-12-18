#include "unified_runtime_internal.h"
#include "unified_shared_settings.h"
#include "../database/db_t4_oat_adapter.h"
#include "../database/db_t4_collision.h"
#include "../database/t4_retail_maps.h"
#if defined(KISAK_UNIFIED_T5_PROVIDER)
#include "../database/db_t5_oat_provider.h"
#include "../gfx_d3d/t5_native_draw.h"
#endif

#include <client/client.h>
#include <database/database.h>
#ifndef KISAK_SP
#include <client_mp/client_mp.h>
#include <game_mp/iw3_campaign_coop.h>
#include <server_mp/checkpoint_probe_mp.h>
#include <server_mp/server_mp.h>
#endif
#include <qcommon/cmd.h>
#include <qcommon/qcommon.h>
#include <qcommon/remote_log_buffer.h>
#include <gfx_d3d/r_init.h>
#include <gfx_d3d/r_t4_preview.h>
#include <gfx_d3d/r_screenshot.h>
#include <sound/snd_local.h>
#include <sound/snd_public.h>
#ifndef KISAK_SP
#include <ui_mp/ui_campaign_lobby.h>
#include <qcommon/session_roster.h>
#endif
#include <ui/ui_shared.h>
#include <win32/win_local.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <cstring>
#include <mutex>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

#ifndef KISAK_SP
void __cdecl Unified_Frontend_f();
#endif

namespace
{

#ifdef KISAK_SP
constexpr int kRuntimeMode = KISAK_UNIFIED_MODE_SP;
#else
constexpr int kRuntimeMode = KISAK_UNIFIED_MODE_MP;
#endif

KisakUnifiedHostCallback g_hostCallback = nullptr;
HWND g_sharedWindow = nullptr;
bool g_initialized = false;
bool g_initializeAudioAtStartup = false;
bool g_audioActivationAttempt = false;
bool g_audioActive = false;
bool g_audioCoreInitialized = false;
bool g_windowVisible = false;
bool g_backgroundAutomation = false;
bool g_localDevelopmentSession = false;
std::string g_lastSharedSettings;
cmd_function_s unifiedMapCommand;
cmd_function_s unifiedDevMapCommand;
#ifndef KISAK_SP
cmd_function_s unifiedCoopMapCommand;
cmd_function_s unifiedSpMapCommand;
cmd_function_s unifiedSpDevMapCommand;
cmd_function_s unifiedLoadGameCommand;
cmd_function_s unifiedLoadGameContinueCommand;
#endif
cmd_function_s unifiedMcpCompleteCommand;
#ifndef KISAK_SP
cmd_function_s unifiedFrontendCommand;
cmd_function_s unifiedLocalTransportTestCommand;
#endif
struct RemoteCommand
{
	uint64_t id = 0;
	char text[1025]{};
};
constexpr size_t kRemoteCommandCapacity = 32;
std::mutex g_remoteCommandMutex;
std::array<RemoteCommand, kRemoteCommandCapacity> g_remoteCommands{};
size_t g_remoteCommandHead = 0;
size_t g_remoteCommandCount = 0;
std::unordered_set<std::string> g_remoteRegisteredCommandNames;
std::atomic<uint64_t> g_lastCompletedRemoteCommand{0};
std::mutex g_frameCaptureMutex;
uint64_t g_pendingFrameCapture = 0;
uint64_t g_completedFrameCapture = 0;
uint64_t g_frameCaptureReadbackId = 0;
bool g_frameCaptureAwaitingPresent = false;
bool g_frameCaptureSucceeded = false;
bool g_frameCapturePresentSucceeded = false;
bool g_frameCaptureFrontBufferCaptured = false;
int32_t g_frameCapturePresentResult = 0;
uint32_t g_frameCaptureWidth = 0;
uint32_t g_frameCaptureHeight = 0;
uint32_t g_frameCaptureNumber = 0;
std::vector<uint8_t> g_frameCapturePixels;

BOOL __cdecl RequestFrameCapture(uint64_t requestId)
{
	if (!g_initialized || !requestId)
		return FALSE;
	std::lock_guard<std::mutex> lock(g_frameCaptureMutex);
	if (g_pendingFrameCapture || g_frameCaptureAwaitingPresent || g_completedFrameCapture)
		return FALSE;
	g_pendingFrameCapture = requestId;
	return TRUE;
}

BOOL __cdecl GetFrameCapture(uint64_t requestId, uint8_t *pixels, uint32_t pixelCapacity,
	uint32_t *requiredBytes, uint32_t *width, uint32_t *height, uint32_t *frameNumber, BOOL *succeeded,
	BOOL *presentSucceeded, BOOL *frontBufferCaptured, int32_t *presentResult)
{
	std::lock_guard<std::mutex> lock(g_frameCaptureMutex);
	if (!requestId || g_completedFrameCapture != requestId)
		return FALSE;
	if (requiredBytes)
		*requiredBytes = static_cast<uint32_t>(g_frameCapturePixels.size());
	if (width)
		*width = g_frameCaptureWidth;
	if (height)
		*height = g_frameCaptureHeight;
	if (frameNumber)
		*frameNumber = g_frameCaptureNumber;
	if (succeeded)
		*succeeded = g_frameCaptureSucceeded ? TRUE : FALSE;
	if (presentSucceeded)
		*presentSucceeded = g_frameCapturePresentSucceeded ? TRUE : FALSE;
	if (frontBufferCaptured)
		*frontBufferCaptured = g_frameCaptureFrontBufferCaptured ? TRUE : FALSE;
	if (presentResult)
		*presentResult = g_frameCapturePresentResult;
	if (!g_frameCaptureSucceeded)
	{
		if (!pixels)
			g_completedFrameCapture = 0;
		return TRUE;
	}
	if (!pixels)
		return TRUE;
	if (pixelCapacity < g_frameCapturePixels.size())
		return FALSE;
	memcpy(pixels, g_frameCapturePixels.data(), g_frameCapturePixels.size());
	g_frameCapturePixels.clear();
	g_completedFrameCapture = 0;
	return TRUE;
}

std::string NormalizeRemoteCommandName(const char *name)
{
	std::string normalized = name ? name : "";
	std::transform(normalized.begin(), normalized.end(), normalized.begin(), [](unsigned char character)
	{
		return static_cast<char>(std::tolower(character));
	});
	return normalized;
}

void __cdecl CacheRemoteCommandName(const char *name)
{
	if (name && name[0])
		g_remoteRegisteredCommandNames.insert(NormalizeRemoteCommandName(name));
}

bool IsSafeRemoteCommand(const char *command)
{
	if (!command || !command[0] || std::strlen(command) > 1024)
		return false;
	bool hasToken = false;
	for (const unsigned char character : std::string(command))
	{
		if (character < 32 || character > 126 || character == ';' || character == '"' || character == '\'')
			return false;
		if (!std::isspace(character))
			hasToken = true;
	}
	return hasToken;
}

bool IsRemoteCommandAllowed(const std::string &command)
{
	const size_t separator = command.find_first_of(" \t");
	const std::string name = command.substr(0, separator);
	if (!_stricmp(name.c_str(), "team") && (command == "team" || command.find("team ui ") == 0))
		return g_localDevelopmentSession || g_backgroundAutomation;
	if (name.size() >= 7 && !_strnicmp(name.c_str(), "jsg_t5_", 7))
		return g_backgroundAutomation || g_localDevelopmentSession;
	// This command is registered later with the client input handlers, after the
	// startup command-name snapshot. Permit it only when its diagnostic gate is
	// explicitly enabled so Game Control can exercise the normal SE_KEY path.
	if (!_stricmp(name.c_str(), "jsg_nativekey") || !_stricmp(name.c_str(), "jsg_nativekeypulse"))
	{
		const dvar_s *diagnostics = Dvar_FindVar("iw3_inputDiagnostics");
		return diagnostics && diagnostics->type == DVAR_TYPE_BOOL && diagnostics->current.enabled;
	}
	// Game Control runs only when the host explicitly enables background
	// automation. Permit the user-requested session transitions there while
	// keeping quit/disconnect unavailable to ordinary remote command clients.
	if (!_stricmp(name.c_str(), "quit") || !_stricmp(name.c_str(), "disconnect"))
		return g_backgroundAutomation;
	if (!_stricmp(name.c_str(), "jsg_lobby"))
		return g_backgroundAutomation;
	if (!_stricmp(name.c_str(), "jsg_input") || !_stricmp(name.c_str(), "jsg_controller")
		|| !_stricmp(name.c_str(), "jsg_character") || !_stricmp(name.c_str(), "jsg_actor_add")
		|| !_stricmp(name.c_str(), "jsg_actor_move") || !_stricmp(name.c_str(), "jsg_actor_remove"))
		return g_backgroundAutomation || g_localDevelopmentSession;
	if (!_stricmp(name.c_str(), "jsg_campaign_configure"))
		return true;
	if (!_stricmp(name.c_str(), "ai_spawnreport"))
		return true;
	// Campaign actor and render probes are registered after the host captures
	// its startup command-name snapshot. Keep those late-bound diagnostics
	// available only to explicitly opted-in local development sessions.
	if (!_stricmp(name.c_str(), "jsg_actor_dump")
		|| !_stricmp(name.c_str(), "jsg_client_actor_anim_list")
		|| !_stricmp(name.c_str(), "jsg_client_actor_anim_dump")
		|| !_stricmp(name.c_str(), "splitcap_mark")
		|| !_stricmp(name.c_str(), "splitcap_dump"))
		return g_backgroundAutomation || g_localDevelopmentSession;
	// The actor spawner remains background-automation-only. Local development
	// sessions may use the server-side positioning diagnostic on private T4 MP
	// maps; the named pipe is owner/SYSTEM-only and the game command separately
	// checks developer mode and the active T4 world session.
	if (!_stricmp(name.c_str(), "jsg_campaign_actor_spawner_test"))
		return g_backgroundAutomation;
	if (!_stricmp(name.c_str(), "jsg_campaign_teleport"))
		return g_backgroundAutomation || g_localDevelopmentSession;
	if (!_stricmp(name.c_str(), "jsg_campaign_bot_snapshot"))
		return g_backgroundAutomation || g_localDevelopmentSession;
	if (!_stricmp(name.c_str(), "jsg_campaign_bot_mode"))
		return g_backgroundAutomation || g_localDevelopmentSession;
	if (!_stricmp(name.c_str(), "jsg_campaign_invincible"))
		return g_backgroundAutomation || g_localDevelopmentSession;
	if (!_stricmp(name.c_str(), "jsg_vehicle_dump"))
		return g_backgroundAutomation || g_localDevelopmentSession;
	if (!_stricmp(name.c_str(), "vid_restart"))
		return g_backgroundAutomation;
	static const char *blocked[] = {"exec", "exit", "writeconfig", "writeconsole", "connect",
		"openurl", "start", "killserver"};
	for (const char *blockedName : blocked)
		if (_stricmp(name.c_str(), blockedName) == 0)
			return false;
	// Client shutdown can invalidate the command list while the unified host is
	// still draining requests. Dvars remain queryable; command names are checked
	// against the copy captured during startup instead of traversing that list.
	return Dvar_FindVar(name.c_str()) != nullptr
		|| g_remoteRegisteredCommandNames.count(NormalizeRemoteCommandName(name.c_str())) != 0;
}

void __cdecl Unified_McpCommandComplete_f()
{
	if (Cmd_Argc() != 2)
		return;
	const uint64_t commandId = _strtoui64(Cmd_Argv(1), nullptr, 10);
	uint64_t previous = g_lastCompletedRemoteCommand.load(std::memory_order_relaxed);
	while (commandId > previous && !g_lastCompletedRemoteCommand.compare_exchange_weak(
		previous, commandId, std::memory_order_release, std::memory_order_relaxed))
	{
	}
}

void DrainRemoteConsoleCommands()
{
	for (;;)
	{
		RemoteCommand remote{};
		{
			std::lock_guard<std::mutex> lock(g_remoteCommandMutex);
			if (!g_remoteCommandCount)
				break;
			remote = g_remoteCommands[g_remoteCommandHead];
			g_remoteCommands[g_remoteCommandHead] = {};
			g_remoteCommandHead = (g_remoteCommandHead + 1) % kRemoteCommandCapacity;
			--g_remoteCommandCount;
		}
		const std::string commandText(remote.text);
		const bool inputDiagnostics = Dvar_FindVar("iw3_inputDiagnostics")
			&& Dvar_FindVar("iw3_inputDiagnostics")->type == DVAR_TYPE_BOOL
			&& Dvar_FindVar("iw3_inputDiagnostics")->current.enabled;
		const bool allowed = IsRemoteCommandAllowed(commandText);
		if (inputDiagnostics)
			Com_Printf(CON_CHANNEL_SYSTEM, "IW3 inputdiag remote dequeue: id=%llu allowed=%d text=%s\n",
				static_cast<unsigned long long>(remote.id), allowed ? 1 : 0, remote.text);
		if (!allowed)
		{
			Com_PrintWarning(CON_CHANNEL_SYSTEM, "MCP command rejected: command is unknown or blocked.\n");
			continue;
		}
		char queued[1200]{};
		_snprintf_s(queued, sizeof(queued), _TRUNCATE, "%s\n__jsg_mcp_complete %llu\n",
			remote.text, static_cast<unsigned long long>(remote.id));
		Cbuf_AddText(0, queued);
		if (inputDiagnostics)
			Com_Printf(CON_CHANNEL_SYSTEM, "IW3 inputdiag remote appended: id=%llu local=0 bytes=%u\n",
				static_cast<unsigned long long>(remote.id), static_cast<unsigned>(std::strlen(queued)));
	}
}

BOOL __cdecl QueueConsoleCommand(uint64_t commandId, const char *command)
{
	if (!g_initialized || !commandId || !IsSafeRemoteCommand(command))
		return FALSE;
	const size_t commandLength = std::strlen(command);
	std::lock_guard<std::mutex> lock(g_remoteCommandMutex);
	if (g_remoteCommandCount >= kRemoteCommandCapacity)
		return FALSE;
	const size_t tail = (g_remoteCommandHead + g_remoteCommandCount) % kRemoteCommandCapacity;
	RemoteCommand &queued = g_remoteCommands[tail];
	queued.id = commandId;
	memcpy(queued.text, command, commandLength + 1);
	++g_remoteCommandCount;
	return TRUE;
}

void __cdecl GetRemoteState(uint32_t *mode, uint32_t *frameNumber, uint64_t *lastCompletedCommandId,
	BOOL *serverRunning, BOOL *clientActive, BOOL *d3dDeviceAvailable, uint32_t *d3dDeviceType,
	char *mapName, uint32_t mapNameCapacity)
{
	if (mode)
		*mode = static_cast<uint32_t>(kRuntimeMode);
	if (frameNumber)
		*frameNumber = static_cast<uint32_t>(com_frameNumber);
	if (lastCompletedCommandId)
		*lastCompletedCommandId = g_lastCompletedRemoteCommand.load(std::memory_order_acquire);
	if (serverRunning)
		*serverRunning = com_sv_running && com_sv_running->current.enabled ? TRUE : FALSE;
	if (clientActive)
		*clientActive = CL_GetLocalClientConnectionState(0) == CA_ACTIVE ? TRUE : FALSE;
	if (d3dDeviceAvailable)
		*d3dDeviceAvailable = dx.device != nullptr ? TRUE : FALSE;
	if (d3dDeviceType)
	{
		*d3dDeviceType = 0;
		if (dx.device)
		{
			D3DDEVICE_CREATION_PARAMETERS creationParameters{};
			if (dx.device->GetCreationParameters(&creationParameters) >= 0)
				*d3dDeviceType = static_cast<uint32_t>(creationParameters.DeviceType);
		}
	}
	if (mapName && mapNameCapacity)
	{
		const char *currentMap = Dvar_GetString("sv_mapname");
		if (!currentMap || !currentMap[0])
			currentMap = Dvar_GetString("mapname");
		strncpy_s(mapName, mapNameCapacity, currentMap ? currentMap : "", _TRUNCATE);
	}
}

void __cdecl GetRemoteLogs(uint64_t afterSequence, uint32_t lineLimit, uint64_t *nextSequence,
	BOOL *truncated, char *output, uint32_t outputCapacity)
{
	bool didTruncate = false;
	Com_RemoteLogCopy(afterSequence, lineLimit, output, outputCapacity, nextSequence, &didTruncate);
	if (truncated)
		*truncated = didTruncate ? TRUE : FALSE;
}

std::string CaptureSharedSettings()
{
	std::string settings;
	for (const char *name : KisakUnified::SharedDvars)
	{
		const dvar_s *dvar = Dvar_FindVar(name);
		if (!dvar)
			continue;
		// Shared settings preserve user intent when a renderer dvar is latched
		// for the next device creation (for example resolution and VSync).
		const char *value = Dvar_HasLatchedValue(dvar)
			? Dvar_DisplayableLatchedValue(dvar)
			: Dvar_DisplayableValue(dvar);
		if (!value)
			continue;
		settings.append(name).push_back('=');
		settings.append(value).push_back('\n');
	}
	for (const char *name : KisakUnified::WaWOnlyDvars)
	{
		const dvar_s *dvar = Dvar_FindVar(name);
		if (!dvar)
			continue;
		const char *value = Dvar_DisplayableValue(dvar);
		if (!value)
			continue;
		settings.append("waw.").append(name).push_back('=');
		settings.append(value).push_back('\n');
	}
	for (const char *action : KisakUnified::SharedBindingActions)
	{
		std::string boundKeys;
		unsigned int boundKeyCount = 0;
		for (int keynum = 0; keynum < 256 && boundKeyCount < 2; ++keynum)
		{
			const char *binding = Key_GetBinding(0, static_cast<uint32_t>(keynum));
			if (!binding || _stricmp(binding, action) != 0)
				continue;

			const char *keyName = Key_KeynumToString(keynum, 0);
			if (!keyName || !keyName[0] || std::strchr(keyName, ',') || std::strchr(keyName, '='))
				continue;
			if (!boundKeys.empty())
				boundKeys.push_back(',');
			boundKeys.append(keyName);
			++boundKeyCount;
		}
		settings.append("bind.action.").append(action).push_back('=');
		settings.append(boundKeys.empty() ? "-" : boundKeys).push_back('\n');
	}
	return settings;
}

bool IsSafeSharedSettingValue(const std::string &value)
{
	if (value.empty() || value.size() > 128)
		return false;
	for (const unsigned char character : value)
	{
		if (character < 32 || character > 126 || character == ';' || character == '"' || character == '\\')
			return false;
	}
	return true;
}

bool ResolveSharedSettingName(const std::string &name, std::string &dvarName)
{
	for (const char *candidate : KisakUnified::SharedDvars)
	{
		if (_stricmp(name.c_str(), candidate) == 0)
		{
			dvarName = candidate;
			return true;
		}
	}

	constexpr char wawPrefix[] = "waw.";
	if (_strnicmp(name.c_str(), wawPrefix, sizeof(wawPrefix) - 1) != 0)
		return false;
	const std::string wawName = name.substr(sizeof(wawPrefix) - 1);
	for (const char *candidate : KisakUnified::WaWOnlyDvars)
	{
		if (_stricmp(wawName.c_str(), candidate) == 0)
		{
			dvarName = candidate;
			return true;
		}
	}
	return false;
}

bool IsSharedBindingAction(const char *binding)
{
	if (!binding || !binding[0])
		return false;
	for (const char *action : KisakUnified::SharedBindingActions)
	{
		if (_stricmp(binding, action) == 0)
			return true;
	}
	return false;
}

bool ResolveSharedBindingName(const std::string &name, std::string &action)
{
	constexpr char prefix[] = "bind.action.";
	if (_strnicmp(name.c_str(), prefix, sizeof(prefix) - 1) != 0)
		return false;
	const std::string requestedAction = name.substr(sizeof(prefix) - 1);
	for (const char *candidate : KisakUnified::SharedBindingActions)
	{
		if (_stricmp(requestedAction.c_str(), candidate) == 0)
		{
			action = candidate;
			return true;
		}
	}
	return false;
}

const char *__cdecl GetSharedSettings()
{
	g_lastSharedSettings = CaptureSharedSettings();
	return g_lastSharedSettings.c_str();
}

void __cdecl ApplySharedSettings(const char *settings)
{
	if (!g_initialized || !settings)
		return;

	unsigned int appliedDvarCount = 0;
	std::vector<std::pair<std::string, std::string>> bindingSettings;
	const char *lineStart = settings;
	while (*lineStart)
	{
		const char *lineEnd = std::strchr(lineStart, '\n');
		const size_t lineLength = lineEnd ? static_cast<size_t>(lineEnd - lineStart) : std::strlen(lineStart);
		if (lineLength > 0 && lineLength <= 256)
		{
			const std::string line(lineStart, lineLength);
			const size_t separator = line.find('=');
			if (separator != std::string::npos && line.find('=', separator + 1) == std::string::npos)
			{
				const std::string name = line.substr(0, separator);
				const std::string value = line.substr(separator + 1);
				if (IsSafeSharedSettingValue(value))
				{
					std::string dvarName;
					std::string action;
					const dvar_s *dvar = ResolveSharedSettingName(name, dvarName)
						? Dvar_FindVar(dvarName.c_str())
						: nullptr;
					if (dvar && dvar->type == DVAR_TYPE_ENUM
						&& Dvar_StringToEnum(&dvar->domain, value.c_str()) == -1337)
					{
						Com_Printf(CON_CHANNEL_SYSTEM,
							"Unified runtime skipped out-of-domain shared enum %s=%s; retained the current value.\n",
							dvarName.c_str(), value.c_str());
					}
					else if (dvar)
					{
						Dvar_SetFromStringByNameFromSource(dvarName.c_str(), value.c_str(), DVAR_SOURCE_EXTERNAL);
						++appliedDvarCount;
					}
					else if (ResolveSharedBindingName(name, action))
						bindingSettings.emplace_back(std::move(action), value);
				}
			}
		}
		if (!lineEnd)
			break;
		lineStart = lineEnd + 1;
	}

	if (!bindingSettings.empty())
	{
		std::vector<std::string> actionsToApply;
		for (const auto &entry : bindingSettings)
		{
			if (std::find(actionsToApply.begin(), actionsToApply.end(), entry.first) == actionsToApply.end())
				actionsToApply.push_back(entry.first);
		}

		char emptyBinding[] = "";
		for (int keynum = 0; keynum < 256; ++keynum)
		{
			const char *currentBinding = Key_GetBinding(0, static_cast<uint32_t>(keynum));
			if (IsSharedBindingAction(currentBinding)
				&& std::find(actionsToApply.begin(), actionsToApply.end(), currentBinding) != actionsToApply.end())
				Key_SetBinding(0, keynum, emptyBinding);
		}

		bool assignedKeys[256]{};
		unsigned int appliedBindingCount = 0;
		for (const auto &entry : bindingSettings)
		{
			if (entry.second == "-")
				continue;
			const char *keyStart = entry.second.c_str();
			while (*keyStart)
			{
				const char *keyEnd = std::strchr(keyStart, ',');
				const size_t keyLength = keyEnd ? static_cast<size_t>(keyEnd - keyStart) : std::strlen(keyStart);
				if (keyLength > 0 && keyLength < 64)
				{
					const std::string keyName(keyStart, keyLength);
					const int keynum = Key_StringToKeynum(keyName.c_str());
					if (keynum >= 0 && keynum < 256 && !assignedKeys[keynum])
					{
						const char *currentBinding = Key_GetBinding(0, static_cast<uint32_t>(keynum));
						if (!currentBinding || !currentBinding[0] || IsSharedBindingAction(currentBinding))
						{
							std::string binding = entry.first;
							Key_SetBinding(0, keynum, binding.data());
							assignedKeys[keynum] = true;
							++appliedBindingCount;
						}
						else
							Com_PrintWarning(CON_CHANNEL_SYSTEM,
								"Unified control sync left '%s' bound to game-specific command '%s'.\n",
								keyName.c_str(), currentBinding);
					}
				}
				if (!keyEnd)
					break;
				keyStart = keyEnd + 1;
			}
		}
		Com_Printf(CON_CHANNEL_SYSTEM, "Unified runtime synchronized %u shared control bindings.\n",
			appliedBindingCount);
	}

	g_lastSharedSettings = CaptureSharedSettings();
	Com_Printf(CON_CHANNEL_SYSTEM, "Unified runtime synchronized %u shared dvars.\n", appliedDvarCount);
}

void NotifyHostOfSharedSettingsChange()
{
	if (!g_hostCallback)
		return;
	std::string current = CaptureSharedSettings();
	if (current == g_lastSharedSettings)
		return;
	g_lastSharedSettings = current;
	g_hostCallback(KISAK_UNIFIED_REQUEST_SAVE_SHARED_SETTINGS, kRuntimeMode,
		current.c_str(), FALSE);
}

bool IsSafeMapName(const char *mapName)
{
	if (!mapName || !*mapName)
		return false;
	for (const unsigned char *cursor = reinterpret_cast<const unsigned char *>(mapName); *cursor; ++cursor)
	{
		if (!std::isalnum(*cursor) && *cursor != '_')
			return false;
	}
	return true;
}

int ModeForMap(const char *mapName)
{
#ifndef KISAK_SP
	if (DB_IsIW3CampaignSession(mapName))
		return KISAK_UNIFIED_MODE_MP;
#endif
	if (IsIW3CampaignMapName(mapName) || IsIW3MultiplayerMapName(mapName))
		return KISAK_UNIFIED_MODE_MP;
	const auto kind = T4ClassifyRetailMap(mapName);
	if (kind != T4RetailMapKind::Unknown)
		return KISAK_UNIFIED_MODE_MP;
	// IW4 worlds use CoD4 multiplayer gameplay through the unified MP runtime.
	if (!I_stricmp(mapName, "roadkill") || !I_stricmp(mapName, "mp_rust") || !I_stricmp(mapName, "mp_highrise"))
		return KISAK_UNIFIED_MODE_MP;
	return 0;
}

bool IsSafeNativeMapName(const char *mapName)
{
	if (!mapName || !*mapName)
		return true;
	for (const unsigned char *cursor = reinterpret_cast<const unsigned char *>(mapName); *cursor; ++cursor)
	{
		if (!std::isalnum(*cursor) && *cursor != '_' && *cursor != '-' && *cursor != '.' && *cursor != '/')
			return false;
	}
	return true;
}

void ExecuteServerMapCommand(bool devMap, const char *mapName)
{
	if (!IsSafeNativeMapName(mapName))
	{
		Com_PrintError(CON_CHANNEL_ERROR, "Unified runtime rejected an invalid map name.\n");
		return;
	}

	char command[160]{};
	_snprintf_s(command, sizeof(command), _TRUNCATE, "%s%s%s",
		devMap ? "devmap" : "map", mapName && *mapName ? " " : "", mapName ? mapName : "");
	// map/devmap's normal client-side registration is only a dispatch stub. The
	// authoritative native handler is in the server-command table, so dispatch
	// there directly after the unified wrapper has selected the runtime.
	Cmd_ExecuteServerString(command);
}

void QueueSinglePlayerMapCommand(const char *mapName, bool devMap)
{
	char command[96]{};
	_snprintf_s(command, sizeof(command), _TRUNCATE, "coopmap %s %d\n", mapName, devMap ? 1 : 0);
	Cbuf_AddText(0, command);
}

void QueueT4MapCommand(const char *mapName)
{
	char command[96]{};
	_snprintf_s(command, sizeof(command), _TRUNCATE, "wawmap %s\n", mapName);
	Cbuf_AddText(0, command);
}

void QueueIW4MapCommand(const char *mapName)
{
	char command[96]{};
	_snprintf_s(command, sizeof(command), _TRUNCATE, "iw4map %s\n", mapName);
	Cbuf_AddText(0, command);
}

void RouteMap(const char *mapName, bool devMap)
{
	const int destinationMode = IsSafeMapName(mapName) ? ModeForMap(mapName) : 0;
	if (!destinationMode)
	{
		ExecuteServerMapCommand(devMap, mapName);
		return;
	}

#ifdef KISAK_SP
	constexpr int currentMode = KISAK_UNIFIED_MODE_SP;
#else
	constexpr int currentMode = KISAK_UNIFIED_MODE_MP;
#endif

	if (destinationMode == currentMode)
	{
		if (T4ClassifyRetailMap(mapName) != T4RetailMapKind::Unknown)
		{
			QueueT4MapCommand(mapName);
			return;
		}
		if (!I_stricmp(mapName, "roadkill") || !I_stricmp(mapName, "mp_rust") || !I_stricmp(mapName, "mp_highrise"))
		{
			QueueIW4MapCommand(mapName);
			return;
		}
		if (IsIW3CampaignMapName(mapName))
		{
			QueueSinglePlayerMapCommand(mapName, devMap);
			return;
		}
		ExecuteServerMapCommand(devMap, mapName);
		return;
	}

	if (g_hostCallback)
		g_hostCallback(KISAK_UNIFIED_REQUEST_SWITCH, destinationMode, mapName, devMap ? TRUE : FALSE);
}

void __cdecl Unified_Map_f()
{
	if (Cmd_Argc() < 2)
	{
		ExecuteServerMapCommand(false, nullptr);
		return;
	}
	RouteMap(Cmd_Argv(1), false);
}

void __cdecl Unified_DevMap_f()
{
	if (Cmd_Argc() < 2)
	{
		ExecuteServerMapCommand(true, nullptr);
		return;
	}
	RouteMap(Cmd_Argv(1), true);
}

#ifndef KISAK_SP
void __cdecl Unified_CoopMap_f();

void __cdecl Unified_SpMap_f()
{
	if (Cmd_Argc() != 2)
	{
		Com_Printf(CON_CHANNEL_SYSTEM, "Usage: spmap <campaign-map>\n");
		return;
	}
	if (!IsIW3CampaignMapName(Cmd_Argv(1)) && !DB_IsIW3CampaignSession())
	{
		Com_Printf(CON_CHANNEL_ERROR,
			"The requested map is not an installed CoD4 campaign mission; no SP runtime fallback is available.\n");
		return;
	}
	Unified_CoopMap_f();
}

void __cdecl Unified_SpDevMap_f()
{
	Unified_SpMap_f();
}

void Unified_ReportLoadGameError(const char *commandName, const std::string &error)
{
	Com_PrintError(CON_CHANNEL_ERROR, "%s: %s\n", commandName,
		error.empty() ? "campaign save could not be loaded" : error.c_str());
}

void __cdecl Unified_LoadGame_f()
{
	const int argumentCount = Cmd_Argc();
	if (argumentCount > 3)
	{
		Com_Printf(CON_CHANNEL_SYSTEM, "Usage: loadgame [campaign-map] [save-name]\n");
		return;
	}

	SV_RegisterCheckpointProbeCommand();
	std::string error;
	std::string targetMap;
	if (argumentCount >= 2)
	{
		const char *mapName = Cmd_Argv(1);
		if (!IsSafeMapName(mapName))
		{
			Com_PrintError(CON_CHANNEL_ERROR, "loadgame rejected an invalid campaign map name.\n");
			return;
		}
		const char *saveName = argumentCount == 3 ? Cmd_Argv(2) : nullptr;
		if (!svcheckpoint::QueuePersistedRestoreForMap(mapName, saveName, error))
		{
			Unified_ReportLoadGameError("loadgame", error);
			return;
		}
		targetMap = mapName;
	}
	else if (sv.state == SS_GAME)
	{
		const char *currentMap = Dvar_GetString("sv_mapname");
		if (!currentMap || !*currentMap)
			currentMap = Dvar_GetString("mapname");
		if (!IsSafeMapName(currentMap)
			|| !svcheckpoint::QueuePersistedRestoreForMap(currentMap, nullptr, error))
		{
			Unified_ReportLoadGameError("loadgame", error);
			return;
		}
		return;
	}
	else
	{
		if (!svcheckpoint::QueueContinueRestore(targetMap, error))
		{
			Unified_ReportLoadGameError("loadgame", error);
			return;
		}
	}

	const char *currentMap = sv.state == SS_GAME ? Dvar_GetString("sv_mapname") : nullptr;
	if (sv.state != SS_GAME || !currentMap || I_stricmp(currentMap, targetMap.c_str()))
		RouteMap(targetMap.c_str(), false);
}

void __cdecl Unified_LoadGameContinue_f()
{
	if (Cmd_Argc() != 1)
	{
		Com_Printf(CON_CHANNEL_SYSTEM, "Usage: loadgame_continue\n");
		return;
	}

	SV_RegisterCheckpointProbeCommand();
	std::string targetMap;
	std::string error;
	if (!svcheckpoint::QueueContinueRestore(targetMap, error))
	{
		Unified_ReportLoadGameError("loadgame_continue", error);
		return;
	}

	const char *currentMap = sv.state == SS_GAME ? Dvar_GetString("sv_mapname") : nullptr;
	if (sv.state != SS_GAME || !currentMap || I_stricmp(currentMap, targetMap.c_str()))
		RouteMap(targetMap.c_str(), false);
}

void __cdecl Unified_CoopMap_f()
{
	const bool lobbyLaunch = Cmd_Argc() == 4 && !I_stricmp(Cmd_Argv(3), "lobby");
	if (Cmd_Argc() < 2 || (Cmd_Argc() > 3 && !lobbyLaunch))
	{
		Com_Printf(CON_CHANNEL_SYSTEM, "Usage: coopmap <campaign-map> [developer-map] (experimental CoD4 campaign hosting)\n");
		return;
	}

	const char *mapName = Cmd_Argv(1);
	const bool devMap = Cmd_Argc() >= 3 && atoi(Cmd_Argv(2)) != 0;
	const MapSessionDescriptor &currentSession = DB_GetMapSessionDescriptor();
	const bool continuingCampaign = DB_IsIW3CampaignSession();
	if (!IsIW3CampaignMapName(mapName))
	{
		Com_Printf(CON_CHANNEL_SYSTEM,
			"CoD4 campaign hosting requires an installed CoD4 campaign map; requested '%s' is not a campaign mission.\n",
			mapName);
		return;
	}
	if (DB_IsT4WorldSession())
	{
		Com_Printf(CON_CHANNEL_SYSTEM,
			"CoD4 campaign co-op: leaving T4 world '%s' before loading IW3 campaign map %s.\n",
			currentSession.mapName.c_str(), mapName);
		Com_ShutdownInternal("EXE_SERVERQUIT");
		R_SyncRenderThread();
		R_T4Preview_Shutdown();
		DB_T4OatReleaseNativeCollision();
		DB_T4OatShutdown();
	}
	const std::string savedGametype = continuingCampaign && !currentSession.savedGameplayGametype.empty()
		? currentSession.savedGameplayGametype : (Dvar_GetString("g_gametype") ? Dvar_GetString("g_gametype") : "war");
	session::SessionRoster &roster = session::GetSessionRoster();
	roster.SetPartyAdmissionsEnabled(lobbyLaunch || (continuingCampaign && roster.PartyAdmissionsEnabled()));
	DB_SelectIW3GameplaySession(mapName, true, savedGametype);
	Com_Printf(CON_CHANNEL_SYSTEM, "CoD4 campaign co-op: requesting %s through the native MP server.\n", mapName);
	ExecuteServerMapCommand(devMap, mapName);
}

void TestLocalCampaignTransport()
{
	if (!g_backgroundAutomation || (com_sv_running && com_sv_running->current.enabled))
		return;

	netadr_t server{};
	server.type = NA_LOOPBACK;
	server.port = NS_CLIENT1;
	constexpr int firstQport = 24000;
	char outgoing[16]{};
	char fragments[16]{};
	uint8_t messageData[16384]{};
	msg_t message{};
	netadr_t source{};
	MSG_Init(&message, messageData, sizeof(messageData));
	bool passed = true;
	for (int local = 1; local <= 3; ++local)
	{
		const netsrc_t socket = NET_LocalClientSocket(local);
		netadr_t endpoint = server;
		endpoint.port = static_cast<uint16_t>(socket);
		netchan_t channel{};
		Netchan_Setup(socket, &channel, server, firstQport + local,
			outgoing, sizeof(outgoing), fragments, sizeof(fragments));
		char payload = static_cast<char>(local);
		passed &= !NET_CompareAdr(server, endpoint);
		passed &= Netchan_Transmit(&channel, 1, &payload);
		const bool received = NET_GetLoopPacket_Real(NS_SERVER, &source, &message) != 0;
		if (received)
		{
			MSG_BeginReading(&message);
			const int sequence = MSG_ReadLong(&message);
			const int qport = MSG_ReadShort(&message);
			const int receivedPayload = MSG_ReadByte(&message);
			passed &= source.type == NA_LOOPBACK && source.port == endpoint.port
				&& sequence == 1 && qport == firstQport + local && receivedPayload == local;
		}
		else
			passed = false;
		uint8_t reply = static_cast<uint8_t>(local + 10);
		passed &= NET_SendPacket(NS_SERVER, 1, &reply, endpoint) != 0;
	}
	for (int local = 3; local >= 1; --local)
	{
		const bool received = NET_GetLoopPacket_Real(NET_LocalClientSocket(local), &source, &message) != 0;
		passed &= received && source.type == NA_LOOPBACK && source.port == NS_CLIENT1
			&& message.cursize == 1 && message.data[0] == local + 10;
	}
	Com_Printf(CON_CHANNEL_SYSTEM, "Campaign local transport: %s (three secondary queues and qports).\n",
		passed ? "PASS" : "FAIL");
}
#endif

void RegisterUnifiedMapCommands()
{
	cmd_function_s *mapCommand = Cmd_FindCommand("map");
	if (!mapCommand || mapCommand->function != Unified_Map_f)
	{
		Cmd_RemoveCommand("map");
		Cmd_AddCommandInternal("map", Unified_Map_f, &unifiedMapCommand);
		Cmd_SetAutoComplete("map", "maps", "d3dbsp");
	}

	cmd_function_s *devMapCommand = Cmd_FindCommand("devmap");
	if (!devMapCommand || devMapCommand->function != Unified_DevMap_f)
	{
		Cmd_RemoveCommand("devmap");
		Cmd_AddCommandInternal("devmap", Unified_DevMap_f, &unifiedDevMapCommand);
		Cmd_SetAutoComplete("devmap", "maps", "d3dbsp");
	}

#ifndef KISAK_SP
	if (g_backgroundAutomation && Cmd_FindCommand("jsg_local_transport_test") != &unifiedLocalTransportTestCommand)
		Cmd_AddCommandInternal("jsg_local_transport_test", TestLocalCampaignTransport, &unifiedLocalTransportTestCommand);
	Cmd_RemoveCommand("spmap");
	Cmd_AddCommandInternal("spmap", Unified_SpMap_f, &unifiedSpMapCommand);
	Cmd_RemoveCommand("spdevmap");
	Cmd_AddCommandInternal("spdevmap", Unified_SpDevMap_f, &unifiedSpDevMapCommand);
	Cmd_RemoveCommand("loadgame");
	Cmd_AddCommandInternal("loadgame", Unified_LoadGame_f, &unifiedLoadGameCommand);
	Cmd_RemoveCommand("loadgame_continue");
	Cmd_AddCommandInternal("loadgame_continue", Unified_LoadGameContinue_f, &unifiedLoadGameContinueCommand);
#endif
}

BOOL __cdecl Initialize(HINSTANCE hostInstance, const char *engineCommandLine,
	KisakUnifiedHostCallback callback, HWND sharedWindow, BOOL initializeAudio, BOOL backgroundAutomation,
	BOOL localDevelopmentSession)
{
	if (g_initialized)
		return TRUE;
	if (!hostInstance || !engineCommandLine || !callback)
		return FALSE;

	g_hostCallback = callback;
	g_sharedWindow = sharedWindow;
	g_initializeAudioAtStartup = initializeAudio != FALSE;
	g_audioActive = false;
	g_audioCoreInitialized = false;
	g_windowVisible = false;
	g_backgroundAutomation = backgroundAutomation != FALSE;
	g_localDevelopmentSession = localDevelopmentSession != FALSE;
	if (!Sys_BindUnifiedConsoleStreams())
	{
		UnifiedRuntime_ReportStartupStage("interactive console stream binding failed");
		return FALSE;
	}
	UnifiedRuntime_ReportStartupStage("runtime initialize entered");
	Win_SetUnifiedSharedWindow(sharedWindow);
	UnifiedRuntime_ReportStartupStage("calling Win_InitializeUnifiedRuntime");
	if (!Win_InitializeUnifiedRuntime(hostInstance, engineCommandLine))
		return FALSE;
	UnifiedRuntime_ReportStartupStage("Win_InitializeUnifiedRuntime returned");
#if defined(KISAK_UNIFIED_T5_PROVIDER)
	DB_T5OatRegisterCommands();
	R_T5NativeRegisterCommands();
#endif
	g_lastSharedSettings = CaptureSharedSettings();

	if (!Cmd_FindCommand("map") || !Cmd_FindCommand("devmap"))
	{
		Com_PrintError(CON_CHANNEL_ERROR,
			"Unified runtime could not find the native map/devmap commands during startup.\n");
		return FALSE;
	}
	RegisterUnifiedMapCommands();
#ifndef KISAK_SP
	Dvar_RegisterBool("kisak_unified_frontend_force_menus", 0, DVAR_NOFLAG,
		"Load the selected front-end menu set during an explicit unified frontend switch");
	Cmd_AddCommandInternal("coopmap", Unified_CoopMap_f, &unifiedCoopMapCommand);
	Cmd_AddCommandInternal("kisak_frontend", Unified_Frontend_f, &unifiedFrontendCommand);
#endif
	Cmd_AddCommandInternal("__jsg_mcp_complete", Unified_McpCommandComplete_f, &unifiedMcpCompleteCommand);
	g_remoteRegisteredCommandNames.clear();
	Cmd_ForEach(CacheRemoteCommandName);
	if (g_wv.hWnd != g_sharedWindow)
		ShowWindow(g_wv.hWnd, SW_HIDE);
	g_initialized = true;
	UnifiedRuntime_ReportStartupStage("runtime initialize completed");
	return TRUE;
}

void __cdecl Frame()
{
	if (!g_initialized)
		return;
	if (g_wv.isMinimized)
		Sleep(5);
	DrainRemoteConsoleCommands();
	Com_Frame();
	NotifyHostOfSharedSettingsChange();
}

void __cdecl SetVisible(BOOL visible)
{
	if (!g_initialized || !g_wv.hWnd)
		return;
	g_windowVisible = visible != FALSE;
	if (g_backgroundAutomation)
	{
		if (visible)
		{
			LONG_PTR exStyle = GetWindowLongPtr(g_wv.hWnd, GWL_EXSTYLE);
			if ((exStyle & WS_EX_NOACTIVATE) == 0)
				SetWindowLongPtr(g_wv.hWnd, GWL_EXSTYLE, exStyle | WS_EX_NOACTIVATE);
			ShowWindow(g_wv.hWnd, SW_SHOWNOACTIVATE);
			SetWindowPos(g_wv.hWnd, HWND_BOTTOM, 0, 0, 0, 0,
				SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
		}
		else
			ShowWindow(g_wv.hWnd, SW_HIDE);
		return;
	}
	ShowWindow(g_wv.hWnd, visible ? SW_SHOW : SW_HIDE);
	if (visible)
	{
		SetForegroundWindow(g_wv.hWnd);
		SetFocus(g_wv.hWnd);
	}
}

BOOL __cdecl SetAudioActive(BOOL active)
{
	if (!g_initialized)
		return FALSE;

	if (!active)
	{
		if (g_audioActive)
		{
			SND_Shutdown();
			g_audioCoreInitialized = false;
		}
		g_audioActive = false;
		return TRUE;
	}

	if (g_audioActive)
		return TRUE;

	g_audioActivationAttempt = true;
	const bool audioDriverInitialized = SND_InitDriver() != FALSE;
	g_audioActivationAttempt = false;
	if (!audioDriverInitialized)
		return FALSE;
	if (!g_audioCoreInitialized)
	{
		SND_Init();
		g_audioCoreInitialized = true;
	}
	g_audioActive = true;
	return TRUE;
}

void __cdecl SetInputActive(BOOL active)
{
	if (!g_initialized)
		return;
	g_wv.activeApp = !g_backgroundAutomation && active ? TRUE : FALSE;
	if (!g_backgroundAutomation)
		IN_Activate(g_wv.activeApp ? qtrue : qfalse);
}

void __cdecl QueueMap(const char *mapName, BOOL devMap)
{
	if (g_initialized && IsSafeMapName(mapName) && ModeForMap(mapName))
	{
		char command[96]{};
		_snprintf_s(command, sizeof(command), _TRUNCATE, "%s %s\n", devMap ? "devmap" : "map", mapName);
		Cbuf_AddText(0, command);
	}
}

bool IsSafeFrontendToPreserve()
{
	return g_initialized && com_sv_running && !com_sv_running->current.enabled &&
		CL_GetLocalClientConnectionState(0) == CA_DISCONNECTED && UI_GetActiveMenu(0) == UIMENU_MAIN;
}

BOOL __cdecl Park(BOOL preserveFrontendIfSafe)
{
	if (!g_initialized)
		return FALSE;

	const bool frontendPreserved = preserveFrontendIfSafe && IsSafeFrontendToPreserve();
	if (!frontendPreserved)
		Com_Shutdown("Unified mode switch");
	SetAudioActive(FALSE);
	return frontendPreserved ? TRUE : FALSE;
}

void __cdecl ActivateMainMenu()
{
	if (g_initialized)
		Cbuf_AddText(0, "kisak_frontend mp\n");
}

void __cdecl ActivateFrontend(int mode)
{
	if (!g_initialized)
		return;
	if (mode == KISAK_UNIFIED_MODE_SP)
		Cbuf_AddText(0, "kisak_frontend sp\n");
	else if (mode == KISAK_UNIFIED_MODE_MP)
		Cbuf_AddText(0, "kisak_frontend mp\n");
}

HWND __cdecl GetWindow()
{
	return g_initialized ? g_wv.hWnd : nullptr;
}

WNDPROC __cdecl GetWindowProc()
{
	return MainWndProc;
}

void __cdecl GetDisplaySettings(char *modeName, uint32_t modeNameCapacity, BOOL *fullscreen)
{
	if (modeName && modeNameCapacity)
	{
		const char *currentMode = Dvar_GetString("r_mode");
		strncpy_s(modeName, modeNameCapacity, currentMode ? currentMode : "", _TRUNCATE);
	}
	if (fullscreen)
		*fullscreen = Dvar_GetBool("r_fullscreen") ? TRUE : FALSE;
}

const KisakUnifiedRuntimeApi runtimeApi = {
	KISAK_UNIFIED_RUNTIME_ABI_VERSION,
	kRuntimeMode,
	Initialize,
	Frame,
	SetVisible,
	SetAudioActive,
	SetInputActive,
	QueueMap,
	Park,
	ActivateFrontend,
	GetWindow,
	GetWindowProc,
	GetDisplaySettings,
	GetSharedSettings,
	ApplySharedSettings,
	QueueConsoleCommand,
	GetRemoteState,
	GetRemoteLogs,
	RequestFrameCapture,
	GetFrameCapture
};
}

BOOL UnifiedRuntime_ShouldReportAudioInitializationFailure()
{
	return (g_initializeAudioAtStartup || g_audioActivationAttempt) ? TRUE : FALSE;
}

BOOL UnifiedRuntime_ShouldInitializeAudioAtStartup()
{
	return g_initializeAudioAtStartup ? TRUE : FALSE;
}

BOOL UnifiedRuntime_IsWindowVisible()
{
	return g_windowVisible ? TRUE : FALSE;
}

BOOL UnifiedRuntime_IsBackgroundAutomation()
{
	return g_backgroundAutomation ? TRUE : FALSE;
}

BOOL UnifiedRuntime_IsLocalDevelopmentSession()
{
	return g_localDevelopmentSession ? TRUE : FALSE;
}

void UnifiedRuntime_ReportStartupStage(const char *stage)
{
	if (g_backgroundAutomation && g_hostCallback && stage)
		g_hostCallback(KISAK_UNIFIED_REQUEST_STARTUP_STAGE, kRuntimeMode, stage, FALSE);
}

BOOL UnifiedRuntime_CaptureFrameIfRequested()
{
	uint64_t requestId = 0;
	{
		std::lock_guard<std::mutex> lock(g_frameCaptureMutex);
		requestId = g_pendingFrameCapture;
		if (!requestId)
			return FALSE;
		g_pendingFrameCapture = 0;
	}

	const int width = vidConfig.displayWidth;
	const int height = vidConfig.displayHeight;
	std::vector<uint8_t> pixels;
	bool succeeded = width > 0 && height > 0 && width <= 1920 && height <= 1080;
	char captureStage[128]{};
	_snprintf_s(captureStage, sizeof(captureStage), _TRUNCATE,
		"frame capture %llu: backbuffer readback begin %dx%d", static_cast<unsigned long long>(requestId), width, height);
	UnifiedRuntime_ReportStartupStage(captureStage);
	if (succeeded)
	{
		pixels.resize(static_cast<size_t>(width) * static_cast<size_t>(height) * 4);
		succeeded = R_GetBackBufferData(0, 0, width, height, 4, pixels.data()) != 0;
	}
	_snprintf_s(captureStage, sizeof(captureStage), _TRUNCATE,
		"frame capture %llu: backbuffer readback complete success=%d", static_cast<unsigned long long>(requestId), succeeded ? 1 : 0);
	UnifiedRuntime_ReportStartupStage(captureStage);
	{
		std::lock_guard<std::mutex> lock(g_frameCaptureMutex);
		g_frameCaptureSucceeded = succeeded;
		g_frameCaptureWidth = succeeded ? static_cast<uint32_t>(width) : 0;
		g_frameCaptureHeight = succeeded ? static_cast<uint32_t>(height) : 0;
		g_frameCaptureNumber = static_cast<uint32_t>(com_frameNumber);
		g_frameCapturePixels = std::move(pixels);
		g_frameCaptureReadbackId = requestId;
		g_frameCaptureAwaitingPresent = true;
	}
	return TRUE;
}

void UnifiedRuntime_CompleteFrameCapture(int32_t presentResult)
{
	uint64_t requestId = 0;
	uint32_t width = 0;
	uint32_t height = 0;
	bool backBufferSucceeded = false;
	{
		std::lock_guard<std::mutex> lock(g_frameCaptureMutex);
		if (!g_frameCaptureAwaitingPresent || !g_frameCaptureReadbackId)
			return;
		requestId = g_frameCaptureReadbackId;
		width = g_frameCaptureWidth;
		height = g_frameCaptureHeight;
		backBufferSucceeded = g_frameCaptureSucceeded;
	}

	const bool presentSucceeded = presentResult >= 0;
	bool frontBufferCaptured = false;
	std::vector<uint8_t> presentedPixels;
	if (presentSucceeded && backBufferSucceeded && !g_backgroundAutomation && g_sharedWindow &&
		GetForegroundWindow() == g_sharedWindow)
	{
		presentedPixels.resize(static_cast<size_t>(width) * static_cast<size_t>(height) * 4);
		frontBufferCaptured = R_GetFrontBufferData(0, 0, static_cast<int>(width), static_cast<int>(height), 4,
			presentedPixels.data()) != 0;
	}

	{
		std::lock_guard<std::mutex> lock(g_frameCaptureMutex);
		if (g_frameCaptureAwaitingPresent && g_frameCaptureReadbackId == requestId)
		{
			if (frontBufferCaptured)
				g_frameCapturePixels = std::move(presentedPixels);
			g_frameCapturePresentSucceeded = presentSucceeded;
			g_frameCaptureFrontBufferCaptured = frontBufferCaptured;
			g_frameCapturePresentResult = presentResult;
			g_frameCaptureAwaitingPresent = false;
			g_frameCaptureReadbackId = 0;
			g_completedFrameCapture = requestId;
		}
	}

	const std::string captureSource = frontBufferCaptured ? "post-present frontbuffer" : "pre-present backbuffer";
	Com_Printf(CON_CHANNEL_SYSTEM, "Game Control capture %llu: source=%s presentResult=0x%08x presentSucceeded=%d\n",
		static_cast<unsigned long long>(requestId), captureSource.c_str(), static_cast<unsigned int>(presentResult),
		presentSucceeded ? 1 : 0);
}

void UnifiedRuntime_RecordAudioDriverInitialization(BOOL initialized)
{
	g_audioActive = initialized != FALSE;
}

void UnifiedRuntime_RecordAudioCoreInitialization(BOOL initialized)
{
	g_audioCoreInitialized = initialized != FALSE;
}

void __cdecl Unified_RuntimeRequestExit()
{
	if (g_hostCallback)
		g_hostCallback(KISAK_UNIFIED_REQUEST_EXIT, 0, nullptr, FALSE);
}

#ifndef KISAK_SP
void __cdecl Unified_Frontend_f()
{
	const char *requestedMode = Cmd_Argv(1);
	const bool singleplayer = !I_stricmp(requestedMode, "sp");
	Com_Printf(CON_CHANNEL_SYSTEM, "Unified frontend switch: requested mode '%s', selected=%d.\n", requestedMode, singleplayer);
	if (I_stricmp(requestedMode, "sp") && I_stricmp(requestedMode, "mp"))
	{
		Com_Printf(CON_CHANNEL_SYSTEM, "Usage: kisak_frontend <sp|mp>\n");
		return;
	}

	if (com_sv_running && com_sv_running->current.enabled)
	{
		Com_Printf(CON_CHANNEL_SYSTEM, "Unified frontend switch: shutting down running local server.\n");
		SV_Shutdown("EXE_DISCONNECTED");
	}
	else if (CL_GetLocalClientConnectionState(0) != CA_DISCONNECTED)
	{
		Com_Printf(CON_CHANNEL_SYSTEM, "Unified frontend switch: disconnecting local client.\n");
		CL_Disconnect(0);
	}

	Com_Printf(CON_CHANNEL_SYSTEM, "Unified frontend switch: target=%s, uiStarted=%d.\n",
		singleplayer ? "sp" : "mp", cls.uiStarted);
	if (cls.uiStarted)
		CL_ShutdownUI();
	Com_Printf(CON_CHANNEL_SYSTEM, "Unified frontend switch: prior UI shutdown complete.\n");
	// Closing the previous frontend may run its menu scripts. Apply the target
	// identity only after that cleanup so the outgoing UI cannot overwrite it.
	Dvar_SetBoolByName("kisak_cod4_sp_frontend", singleplayer);
	Dvar_SetBoolByName("kisak_unified_frontend_force_menus", true);

	XZoneInfo uiZone{};
	uiZone.name = singleplayer ? "ui" : "ui_mp";
	uiZone.allocFlags = DB_ZONE_UNIFIED_FRONTEND;
	uiZone.freeFlags = 0;
	const char *menuListName = singleplayer ? "ui/menus.txt" : "ui_mp/menus.txt";
	if (DB_IsXAssetDefault(ASSET_TYPE_MENULIST, menuListName))
	{
		DB_LoadXAssets(&uiZone, 1, 0);
		Com_Printf(CON_CHANNEL_SYSTEM, "Unified frontend switch: loaded %s zone in the resident frontend slot.\n", uiZone.name);
		DB_SyncXAssets();
		DB_UpdateDebugZone();
	}
	else
		Com_Printf(CON_CHANNEL_SYSTEM, "Unified frontend switch: reusing loaded %s menu zone.\n", uiZone.name);
	const int selectedMenuAssets = DB_SelectUnifiedFrontendMenuZone(uiZone.name);
	Com_Printf(CON_CHANNEL_SYSTEM, "Unified frontend switch: selected %d menu assets from %s.\n",
		selectedMenuAssets, uiZone.name);
	Com_Printf(CON_CHANNEL_SYSTEM, "Unified frontend switch: assets synchronized.\n");
	CL_InitUI();
	Com_Printf(CON_CHANNEL_SYSTEM, "Unified frontend switch: UI initialization complete.\n");
	Com_Printf(CON_CHANNEL_SYSTEM, "Unified frontend switch: opening main menu.\n");
	UI_SetActiveMenu(0, UIMENU_MAIN);
	Com_Printf(CON_CHANNEL_SYSTEM, "Unified frontend switch: main menu opened.\n");
	if (singleplayer)
	{
		UI_RestoreCampaignLobby();
		Com_Printf(CON_CHANNEL_SYSTEM, "Unified campaign lobby restore completed after main menu activation.\n");
	}
	Dvar_SetBoolByName("kisak_unified_frontend_force_menus", false);
	Com_Printf(CON_CHANNEL_SYSTEM,
		"Unified frontend activated CoD4 %s menus in KisakCOD-MpRuntime.dll.\n",
		singleplayer ? "single-player" : "multiplayer");
}
#endif

void __cdecl Unified_RequestMenuSwitch(int mode)
{
	if (g_hostCallback && (mode == KISAK_UNIFIED_MODE_SP || mode == KISAK_UNIFIED_MODE_MP))
		g_hostCallback(KISAK_UNIFIED_REQUEST_OPEN_MENU, mode, nullptr, FALSE);
}

void __cdecl Unified_RuntimeReassertMapCommands()
{
	if (!g_initialized)
		return;

	// Server startup registers native client-side map stubs again. Keep the unified
	// command router installed after that registration so commands remain mode-aware.
	RegisterUnifiedMapCommands();
}

extern "C" __declspec(dllexport) const KisakUnifiedRuntimeApi *__cdecl KisakUnifiedGetRuntimeApi()
{
	return &runtimeApi;
}
