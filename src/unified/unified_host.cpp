#include "unified_runtime_api.h"
#include "unified_shared_settings.h"
#include "../database/t4_retail_maps.h"
#include "../game_mp/iw3_campaign_coop.h"
#include "../qcommon/t5_reviewed_maps.h"

#include <shellapi.h>
#include <filesystem>
#include <fstream>
#include <cstdio>
#include <chrono>
#include <atomic>
#include <mutex>
#include <condition_variable>
#include <thread>
#include <iomanip>
#include <memory>
#include <cstdlib>
#include <cstring>
#include <algorithm>
#include <cctype>
#include <map>
#include <sstream>
#include <string>
#include <utility>
#include <vector>
#include <sddl.h>
#include <aclapi.h>
#include <delayimp.h>
#include <dbghelp.h>
#include <tlhelp32.h>

// NVIDIA Optimus and AMD PowerXpress inspect the process executable's export
// table when selecting a high-performance adapter. These flags were previously
// exported only by the runtime DLL, which is loaded after the driver chooses
// the process GPU.
extern "C" __declspec(dllexport) DWORD NvOptimusEnablement = 1;
extern "C" __declspec(dllexport) DWORD AmdPowerXpressRequestHighPerformance = 1;

#pragma comment(lib, "Advapi32.lib")
#pragma comment(lib, "Dbghelp.lib")

namespace fs = std::filesystem;

namespace
{
struct Runtime
{
	HMODULE module = nullptr;
	const KisakUnifiedRuntimeApi *api = nullptr;
	int mode = 0;
	bool initialized = false;
};

struct HostRequest
{
	int request = 0;
	int mode = 0;
	std::string mapName;
	BOOL devMap = FALSE;
	std::chrono::steady_clock::time_point requestedAt{};
};

Runtime g_mp;
Runtime *g_active = nullptr;
HostRequest g_pending;
bool g_hasPendingRequest = false;
bool g_menuAwaitingFirstFrame = false;
std::string g_menuTransitionDirection;
std::chrono::steady_clock::time_point g_menuTransitionStart{};
std::ofstream g_log;
std::string g_sharedSettings;
std::string g_pendingSharedSettings;
bool g_hasPendingSharedSettings = false;
struct BridgeState
{
	uint32_t mode = 0;
	uint32_t frameNumber = 0;
	uint64_t lastCompletedCommandId = 0;
	bool serverRunning = false;
	bool clientActive = false;
	bool d3dDeviceAvailable = false;
	uint32_t d3dDeviceType = 0;
	std::string mapName;
};
struct BridgeCommand
{
	uint64_t id = 0;
	std::string text;
};
struct BridgeCaptureResult
{
	bool ready = false;
	bool succeeded = false;
	bool presentSucceeded = false;
	bool frontBufferCaptured = false;
	int32_t presentResult = 0;
	uint32_t width = 0;
	uint32_t height = 0;
	uint32_t frameNumber = 0;
	std::string mapName;
	std::vector<uint8_t> pixels;
};
std::mutex g_bridgeStateMutex;
std::mutex g_logMutex;
BridgeState g_bridgeState;
std::mutex g_bridgeCommandMutex;
std::vector<BridgeCommand> g_bridgeCommands;
std::mutex g_bridgeCaptureMutex;
std::condition_variable g_bridgeCaptureChanged;
std::vector<uint64_t> g_pendingBridgeCaptures;
std::vector<uint64_t> g_activeBridgeCaptures;
std::map<uint64_t, BridgeCaptureResult> g_bridgeCaptureResults;
std::atomic<uint64_t> g_nextBridgeCommandId{1};
std::atomic<uint64_t> g_nextBridgeCaptureId{1};
std::atomic<bool> g_bridgeStopping{false};
HANDLE g_bridgeThread = nullptr;
HANDLE g_bridgeStopEvent = nullptr;
std::wstring g_bridgePipeName;
fs::path g_bridgeHomeRoot;
fs::path g_bridgeExePath;
bool g_backgroundAutomation = false;
bool g_localDevelopmentSession = false;
bool g_consoleAttached = false;
std::string g_mcpSessionToken;
bool g_skipIntroMovies = false;
std::atomic<bool> g_bridgeShutdownRequested{false};
void Log(const std::string &message);

void ReportStartupFailure(const std::string &message)
{
	OutputDebugStringA((message + "\n").c_str());
	if (!g_backgroundAutomation)
		MessageBoxA(nullptr, message.c_str(), "KisakCOD Unified", MB_OK | MB_ICONERROR);
}

std::string Narrow(const std::wstring &value)
{
	if (value.empty())
		return {};
	const int size = WideCharToMultiByte(CP_ACP, 0, value.c_str(), -1, nullptr, 0, nullptr, nullptr);
	if (size <= 1)
		return {};
	std::string result(static_cast<size_t>(size), '\0');
	WideCharToMultiByte(CP_ACP, 0, value.c_str(), -1, result.data(), size, nullptr, nullptr);
	result.pop_back();
	return result;
}

std::string QuoteEngineValue(const std::string &value)
{
	std::string result = "\"";
	for (char ch : value)
	{
		if (ch == '"')
			result.push_back('\\');
		result.push_back(ch);
	}
	result.push_back('"');
	return result;
}

bool IsSharedDvar(const std::string &name)
{
	for (const char *candidate : KisakUnified::SharedDvars)
	{
		if (_stricmp(name.c_str(), candidate) == 0)
			return true;
	}
	return false;
}

bool IsSharedWaWSetting(const std::string &name)
{
	constexpr const char *prefix = "waw.";
	if (name.rfind(prefix, 0) != 0)
		return false;
	const std::string dvarName = name.substr(4);
	for (const char *candidate : KisakUnified::WaWOnlyDvars)
	{
		if (_stricmp(dvarName.c_str(), candidate) == 0)
			return true;
	}
	return false;
}

bool IsSharedSettingName(const std::string &name)
{
	if (IsSharedDvar(name) || IsSharedWaWSetting(name))
		return true;
	constexpr char prefix[] = "bind.action.";
	if (_strnicmp(name.c_str(), prefix, sizeof(prefix) - 1) != 0)
		return false;
	const std::string action = name.substr(sizeof(prefix) - 1);
	for (const char *candidate : KisakUnified::SharedBindingActions)
	{
		if (_stricmp(action.c_str(), candidate) == 0)
			return true;
	}
	return false;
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

std::map<std::string, std::string> ParseSharedSettings(const std::string &settings)
{
	std::istringstream input(settings);
	std::string line;
	std::map<std::string, std::string> parsed;
	while (std::getline(input, line))
	{
		const size_t separator = line.find('=');
		if (separator == std::string::npos || line.find('=', separator + 1) != std::string::npos)
			continue;
		const std::string name = line.substr(0, separator);
		const std::string value = line.substr(separator + 1);
		if (!IsSharedSettingName(name) || !IsSafeSharedSettingValue(value))
			continue;
		parsed[name] = value;
	}
	return parsed;
}

std::string SerializeSharedSettings(const std::map<std::string, std::string> &settings)
{
	std::string normalized;
	for (const auto &entry : settings)
	{
		normalized.append(entry.first).push_back('=');
		normalized.append(entry.second).push_back('\n');
	}
	return normalized;
}

std::string NormalizeSharedSettings(const std::string &settings)
{
	return SerializeSharedSettings(ParseSharedSettings(settings));
}

void LogSharedSettingsVerification(const Runtime &runtime, const char *phase)
{
	if (!runtime.api || !runtime.api->getSharedSettings)
		return;

	const char *runtimeText = runtime.api->getSharedSettings();
	const auto expected = ParseSharedSettings(g_sharedSettings);
	const auto actual = ParseSharedSettings(runtimeText ? runtimeText : "");
	size_t matched = 0;
	size_t missing = 0;
	size_t mismatched = 0;
	std::vector<std::string> examples;
	for (const auto &entry : expected)
	{
		if (IsSharedWaWSetting(entry.first))
			continue;
		const auto found = actual.find(entry.first);
		if (found == actual.end())
		{
			++missing;
			if (examples.size() < 5)
				examples.push_back(entry.first + " (missing)");
		}
		else if (found->second == entry.second)
			++matched;
		else
		{
			++mismatched;
			if (examples.size() < 5)
				examples.push_back(entry.first + " (expected " + entry.second + ", got " + found->second + ")");
		}
	}
	Log(std::string("Shared settings verification ") + (phase ? phase : "") + ": matched=" +
		std::to_string(matched) + ", missing=" + std::to_string(missing) + ", mismatched=" +
		std::to_string(mismatched));
	for (const std::string &example : examples)
		Log("Shared settings verification detail: " + example);
}

std::string MergeSharedSettings(const std::string &current, const std::string &updates)
{
	auto merged = ParseSharedSettings(current);
	for (const auto &entry : ParseSharedSettings(updates))
		merged[entry.first] = entry.second;
	return SerializeSharedSettings(merged);
}

std::string LoadSharedSettings(const fs::path &homeRoot, bool *migratedLegacy)
{
	const fs::path currentPath = homeRoot / L"shared_settings.cfg";
	std::ifstream input(currentPath, std::ios::in);
	if (!input)
	{
		input.clear();
		input.open(homeRoot / L"shared_graphics.cfg", std::ios::in);
		if (!input)
			return {};
		if (migratedLegacy)
			*migratedLegacy = true;
	}
	std::ostringstream contents;
	contents << input.rdbuf();
	return NormalizeSharedSettings(contents.str());
}

void SaveSharedSettings(const fs::path &homeRoot, const std::string &settings)
{
	const std::string normalized = NormalizeSharedSettings(settings);
	if (normalized.empty())
		return;
	std::ofstream output(homeRoot / L"shared_settings.cfg", std::ios::out | std::ios::trunc);
	if (!output)
	{
		Log("Could not write shared graphics settings");
		return;
	}
	output << normalized;
	output.flush();
	if (!output)
		Log("Failed while writing shared graphics settings");
}

void AppendSharedSettings(std::string &commandLine)
{
	std::istringstream input(g_sharedSettings);
	std::string line;
	while (std::getline(input, line))
	{
		const size_t separator = line.find('=');
		if (separator == std::string::npos)
			continue;
		const std::string name = line.substr(0, separator);
		const std::string value = line.substr(separator + 1);
	// WaW-only compatibility dvars are loaded after the WaW assets and their
	// typed placeholders are registered; never inject them into CoD4 startup.
		if (!IsSharedDvar(name) || !IsSafeSharedSettingValue(value))
			continue;
		// r_displayRefresh's domain is created from the active adapter during
		// renderer initialization. Injecting a saved value here registers it as
		// an untyped command-line string first; the later enum registration then
		// rejects valid-but-unavailable saved rates (for example 60 Hz on a
		// 144 Hz-only display) before ApplySharedSettings can validate it.
		if (_stricmp(name.c_str(), "r_displayRefresh") == 0)
			continue;
		commandLine += " +set " + name + " " + QuoteEngineValue(value);
	}
}

bool IsSupportedMap(const std::string &mapName, int *mode = nullptr)
{
	// Native Nuketown is restricted to the existing local development route.
	if (g_localDevelopmentSession && T5ReviewedMaps::Find(mapName))
	{
		if (mode) *mode = KISAK_UNIFIED_MODE_MP;
		return true;
	}
	if (_stricmp(mapName.c_str(), "mp_toujane") == 0
		|| IsIW3CampaignMapName(mapName.c_str()) || IsIW3MultiplayerMapName(mapName.c_str()))
	{
		if (mode)
			*mode = KISAK_UNIFIED_MODE_MP;
		return true;
	}
	const auto kind = T4ClassifyRetailMap(mapName);
	if (kind != T4RetailMapKind::Unknown)
	{
		if (mode)
			// Campaign T4 worlds use the existing network-capable MP runtime's
			// T4 script/entity bootstrap. The SP frontend must not intercept them.
			*mode = KISAK_UNIFIED_MODE_MP;
		return true;
	}
	return false;
}

void Log(const std::string &message)
{
	std::lock_guard<std::mutex> lock(g_logMutex);
	if (g_log)
	{
		g_log << message << "\n";
		g_log.flush();
	}
	if (g_consoleAttached)
	{
		HANDLE output = GetStdHandle(STD_OUTPUT_HANDLE);
		if (output && output != INVALID_HANDLE_VALUE)
		{
			std::string line = message + "\r\n";
			size_t writtenTotal = 0;
			while (writtenTotal < line.size())
			{
				DWORD written = 0;
				const DWORD remaining = static_cast<DWORD>(std::min<size_t>(line.size() - writtenTotal, 0x7fffffff));
				if (!WriteFile(output, line.data() + writtenTotal, remaining, &written, nullptr) || !written)
					break;
				writtenTotal += written;
			}
		}
	}
}

bool InitializeInteractiveConsole(std::string &error)
{
	if (!GetConsoleWindow() && !AllocConsole())
	{
		error = "AllocConsole failed with Win32 error " + std::to_string(GetLastError());
		return false;
	}
	if (!SetConsoleTitleA("KisakCOD Unified"))
	{
		error = "SetConsoleTitle failed with Win32 error " + std::to_string(GetLastError());
		return false;
	}
	// Background automation must not take focus, but the live console remains
	// visible and available for selecting/copying diagnostics.
	if (HWND consoleWindow = GetConsoleWindow())
		ShowWindow(consoleWindow, SW_SHOWNOACTIVATE);

	HANDLE input = CreateFileW(L"CONIN$", GENERIC_READ | GENERIC_WRITE,
		FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
	HANDLE output = CreateFileW(L"CONOUT$", GENERIC_READ | GENERIC_WRITE,
		FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
	if (input == INVALID_HANDLE_VALUE || output == INVALID_HANDLE_VALUE ||
		!SetStdHandle(STD_INPUT_HANDLE, input) || !SetStdHandle(STD_OUTPUT_HANDLE, output) ||
		!SetStdHandle(STD_ERROR_HANDLE, output))
	{
		error = "Could not bind process standard handles to the unified console; Win32 error " +
			std::to_string(GetLastError());
		return false;
	}

	FILE *consoleInput = nullptr;
	FILE *consoleOutput = nullptr;
	FILE *consoleError = nullptr;
	if (freopen_s(&consoleInput, "CONIN$", "r", stdin) != 0 || !consoleInput ||
		freopen_s(&consoleOutput, "CONOUT$", "w", stdout) != 0 || !consoleOutput ||
		freopen_s(&consoleError, "CONOUT$", "w", stderr) != 0 || !consoleError)
	{
		error = "Could not bind the unified host CRT streams to CONIN$/CONOUT$";
		return false;
	}
	setvbuf(stderr, nullptr, _IONBF, 0);
	SetConsoleMode(output, ENABLE_PROCESSED_OUTPUT | ENABLE_WRAP_AT_EOL_OUTPUT |
		ENABLE_VIRTUAL_TERMINAL_PROCESSING | ENABLE_LVB_GRID_WORLDWIDE);
	SetConsoleMode(input, ENABLE_PROCESSED_INPUT | ENABLE_EXTENDED_FLAGS | ENABLE_QUICK_EDIT_MODE);
	g_consoleAttached = true;
	return true;
}

LONG CALLBACK DelayLoadFailureProbe(EXCEPTION_POINTERS *exception)
{
	if (exception && exception->ExceptionRecord && exception->ExceptionRecord->ExceptionCode == 0xC06D007F &&
		exception->ExceptionRecord->NumberParameters > 0)
	{
		const auto *loadInfo = reinterpret_cast<const DelayLoadInfo *>(
			exception->ExceptionRecord->ExceptionInformation[0]);
		if (loadInfo && loadInfo->cb >= sizeof(DelayLoadInfo))
		{
			char message[512]{};
			if (loadInfo->dlp.fImportByName)
				_snprintf_s(message, sizeof(message), _TRUNCATE, "Delay-load procedure not found: %s!%s",
					loadInfo->szDll ? loadInfo->szDll : "(unknown dll)",
					loadInfo->dlp.szProcName ? loadInfo->dlp.szProcName : "(unknown procedure)");
			else
				_snprintf_s(message, sizeof(message), _TRUNCATE, "Delay-load ordinal not found: %s!%u",
					loadInfo->szDll ? loadInfo->szDll : "(unknown dll)", loadInfo->dlp.dwOrdinal);
			OutputDebugStringA((std::string(message) + "\n").c_str());
			Log(message);
		}
	}
	return EXCEPTION_CONTINUE_SEARCH;
}

void __cdecl OnRuntimeRequest(int request, int mode, const char *mapName, BOOL devMap)
{
	if (request == KISAK_UNIFIED_REQUEST_STARTUP_STAGE)
	{
		Log(std::string("Runtime startup stage [") + (mode == KISAK_UNIFIED_MODE_SP ? "SP" : "MP") + "]: " +
			(mapName ? mapName : "(unknown)"));
		return;
	}
	if (request == KISAK_UNIFIED_REQUEST_SAVE_SHARED_SETTINGS)
	{
		g_pendingSharedSettings = mapName ? mapName : "";
		g_hasPendingSharedSettings = true;
		return;
	}
	g_pending.request = request;
	g_pending.mode = mode;
	g_pending.mapName = mapName ? mapName : "";
	g_pending.devMap = devMap;
	g_pending.requestedAt = std::chrono::steady_clock::now();
	g_hasPendingRequest = true;
}

double MillisecondsSince(std::chrono::steady_clock::time_point start)
{
	return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
}

std::string FormatMilliseconds(double milliseconds)
{
	std::ostringstream value;
	value << std::fixed << std::setprecision(3) << milliseconds;
	return value.str();
}

fs::path ExecutableDirectory()
{
	char path[MAX_PATH]{};
	const DWORD length = GetModuleFileNameA(nullptr, path, MAX_PATH);
	if (length == 0 || length >= MAX_PATH)
		return {};
	return fs::path(path).parent_path();
}

std::wstring ReadInstallPathConfigValue(const fs::path &configPath, const wchar_t *key)
{
	wchar_t value[32768]{};
	GetPrivateProfileStringW(L"GamePaths", key, L"", value,
		static_cast<DWORD>(sizeof(value) / sizeof(value[0])), configPath.c_str());
	return value;
}

bool IsRegularFile(const fs::path &path)
{
	std::error_code error;
	return fs::is_regular_file(path, error) && !error;
}

bool HasIwdArchive(const fs::path &gameRoot)
{
	std::error_code error;
	const fs::path mainPath = gameRoot / L"main";
	if (!fs::is_directory(mainPath, error) || error)
		return false;

	fs::directory_iterator entry(mainPath, error), end;
	for (; !error && entry != end; entry.increment(error))
	{
		std::error_code fileError;
		if (entry->is_regular_file(fileError) && !fileError && _wcsicmp(entry->path().extension().c_str(), L".iwd") == 0)
			return true;
	}
	return false;
}

bool ValidateCoD4InstallPath(const fs::path &gameRoot, std::string &error)
{
	std::error_code filesystemError;
	if (!fs::is_directory(gameRoot, filesystemError) || filesystemError)
	{
		error = "CoD4 game-content root is missing or unreadable: " + gameRoot.string();
		return false;
	}

	const fs::path requiredFiles[] = {
		gameRoot / L"localization.txt",
		gameRoot / L"zone" / L"english" / L"common.ff",
		gameRoot / L"zone" / L"english" / L"common_mp.ff",
		gameRoot / L"zone" / L"english" / L"bog_a.ff",
		gameRoot / L"zone" / L"english" / L"mp_crash.ff"
	};
	for (const fs::path &required : requiredFiles)
	{
		if (!IsRegularFile(required))
		{
			error = "CoD4 game-content root '" + gameRoot.string() + "' is missing required file '" + required.string() + "'";
			return false;
		}
	}
	if (!HasIwdArchive(gameRoot))
	{
		error = "CoD4 game-content root '" + gameRoot.string() + "' has no .iwd archives in its main folder";
		return false;
	}
	return true;
}

bool ValidateWaWInstallPath(const fs::path &gameRoot, const std::string &mapName, std::string &error)
{
	std::error_code filesystemError;
	if (!fs::is_directory(gameRoot, filesystemError) || filesystemError)
	{
		error = "World at War game-content root is missing or unreadable: " + gameRoot.string();
		return false;
	}

	const fs::path requiredFiles[] = {
		gameRoot / L"zone" / L"english" / L"ui.ff",
		gameRoot / L"zone" / L"english" / L"common.ff",
		gameRoot / L"zone" / L"english" / L"code_post_gfx_mp.ff"
	};
	for (const fs::path &required : requiredFiles)
	{
		if (!IsRegularFile(required))
		{
			error = "World at War game-content root '" + gameRoot.string() + "' is missing required file '" + required.string() + "'";
			return false;
		}
	}
	if (!HasIwdArchive(gameRoot))
	{
		error = "World at War game-content root '" + gameRoot.string() + "' has no .iwd archives in its main folder";
		return false;
	}
	if (_stricmp(mapName.c_str(), "nazi_zombie_prototype") == 0)
	{
		const fs::path mapFastfile = gameRoot / L"zone" / L"english" / L"nazi_zombie_prototype.ff";
		if (!IsRegularFile(mapFastfile))
		{
			error = "World at War Nacht fastfile is missing or unreadable: " + mapFastfile.string();
			return false;
		}
	}
	if (_stricmp(mapName.c_str(), "pel1a") == 0)
	{
		const fs::path mapFastfile = gameRoot / L"zone" / L"english" / L"pel1a.ff";
		if (!IsRegularFile(mapFastfile))
		{
			error = "World at War pel1a fastfile is missing or unreadable: " + mapFastfile.string();
			return false;
		}
	}
	return true;
}

bool ValidateCoD2InstallPath(const fs::path &gameRoot, std::string &error)
{
	std::error_code filesystemError;
	if (!fs::is_directory(gameRoot, filesystemError) || filesystemError
		|| !IsRegularFile(gameRoot / L"main" / L"iw_04.iwd"))
	{
		error = "CoD2 game-content root is missing or has no retail main/iw_04.iwd archive: " + gameRoot.string();
		return false;
	}
	return true;
}

bool IsSafeBridgeCommand(const std::string &command);

bool IsPathWithin(const fs::path &childPath, const fs::path &parentPath)
{
	std::error_code error;
	const fs::path child = fs::weakly_canonical(childPath, error);
	if (error)
		return false;
	const fs::path parent = fs::weakly_canonical(parentPath, error);
	if (error)
		return false;

	auto childPart = child.begin();
	for (auto parentPart = parent.begin(); parentPart != parent.end(); ++parentPart, ++childPart)
	{
		if (childPart == child.end() || _wcsicmp(childPart->c_str(), parentPart->c_str()) != 0)
			return false;
	}
	return true;
}

bool ParseArguments(fs::path &basePath, fs::path &homeRoot, std::string &initialMap, bool &campaignCoop,
	std::string &initialCampaignCommand,
	bool &wawFrontend, fs::path &wawInstallPath, fs::path &iw2InstallPath, bool &backgroundAutomation,
	std::string &mcpSessionToken, std::string &renderResolution, bool &localDevelopmentSession, std::string &error)
{
	int argc = 0;
	LPWSTR *argv = CommandLineToArgvW(GetCommandLineW(), &argc);
	if (!argv)
	{
		error = "Could not parse the KisakCOD Unified command line.";
		return false;
	}

	const fs::path exeDir = ExecutableDirectory();
	const fs::path installConfigPath = exeDir / L"unified-install-paths.ini";
	const std::wstring configuredBase = ReadInstallPathConfigValue(installConfigPath, L"CoD4Root");
	const std::wstring configuredWawPath = ReadInstallPathConfigValue(installConfigPath, L"WaWRoot");
	const std::wstring configuredIw2Path = ReadInstallPathConfigValue(installConfigPath, L"CoD2Root");
	homeRoot = exeDir.parent_path().parent_path() / L"home";
	initialMap.clear();
	std::wstring requestedBase;
	std::wstring requestedHome;
	std::wstring requestedMap;
	std::wstring requestedCoopMap;
	std::wstring requestedCampaignCommand;
	std::wstring requestedWawPath;
	std::wstring requestedIw2Path;
	std::wstring requestedResolution;
	wawFrontend = false;
	backgroundAutomation = false;
	localDevelopmentSession = false;

	for (int i = 1; i < argc; ++i)
	{
		const std::wstring arg = argv[i];
		if ((arg == L"--basepath" || arg == L"-basepath") && i + 1 < argc)
			requestedBase = argv[++i];
		else if ((arg == L"--homepath" || arg == L"-homepath") && i + 1 < argc)
			requestedHome = argv[++i];
		else if ((arg == L"--map" || arg == L"-map") && i + 1 < argc)
			requestedMap = argv[++i];
		else if (arg == L"--coopmap")
		{
			campaignCoop = true;
			if (i + 1 < argc)
				requestedCoopMap = argv[++i];
		}
		else if (arg == L"--campaign-config" && i + 1 < argc)
			requestedCampaignCommand = argv[++i];
		else if (arg == L"-waw" || arg == L"--waw")
			wawFrontend = true;
		else if ((arg == L"--wawpath" || arg == L"-wawpath") && i + 1 < argc)
			requestedWawPath = argv[++i];
		else if ((arg == L"--iw2path" || arg == L"-iw2path") && i + 1 < argc)
			requestedIw2Path = argv[++i];
		else if (arg == L"--background-automation")
			backgroundAutomation = true;
		else if (arg == L"--local-dev-control")
			localDevelopmentSession = true;
		else if (arg == L"--mcp-session" && i + 1 < argc)
			mcpSessionToken = Narrow(argv[++i]);
		else if (arg == L"--resolution" && i + 1 < argc)
			requestedResolution = argv[++i];
	}
	LocalFree(argv);
	if (backgroundAutomation != !mcpSessionToken.empty())
	{
		error = "Background automation requires an MCP session token, and session tokens are valid only in background automation mode.";
		return false;
	}
	if (backgroundAutomation && (mcpSessionToken.size() != 36 ||
		!std::all_of(mcpSessionToken.begin(), mcpSessionToken.end(), [](unsigned char c)
		{
			return std::isxdigit(c) || c == '-';
		})))
	{
		error = "The MCP session token must be a GUID string.";
		return false;
	}
	if (!requestedResolution.empty())
	{
		renderResolution = Narrow(requestedResolution);
		if (renderResolution.size() > 16 || renderResolution.find('x') == std::string::npos ||
			!std::all_of(renderResolution.begin(), renderResolution.end(), [](unsigned char c)
			{
				return std::isdigit(c) || c == 'x';
			}))
		{
			error = "The requested resolution must use the form WIDTHxHEIGHT.";
			return false;
		}
	}

	if (!requestedHome.empty())
		homeRoot = fs::path(requestedHome);
	if (campaignCoop)
	{
		initialMap = Narrow(requestedCoopMap);
		if (!requestedMap.empty() || !IsIW3CampaignMapName(initialMap.c_str()))
		{
			error = "Use --coopmap <installed CoD4 campaign map> without --map.";
			return false;
		}
		if (!requestedCampaignCommand.empty())
		{
			initialCampaignCommand = Narrow(requestedCampaignCommand);
			const std::string expectedPrefix = "jsg_campaign_configure " + initialMap + " ";
			if (initialCampaignCommand.rfind(expectedPrefix, 0) != 0
				|| !IsSafeBridgeCommand(initialCampaignCommand))
			{
				error = "The startup campaign configuration must be one safe jsg_campaign_configure command.";
				return false;
			}
		}
	}
	else if (!requestedCampaignCommand.empty())
	{
		error = "--campaign-config requires --coopmap.";
		return false;
	}
	else if (!requestedMap.empty())
		initialMap = Narrow(requestedMap);
	if (!initialMap.empty() && !IsSupportedMap(initialMap))
	{
		error = "The requested map is not supported: " + initialMap;
		return false;
	}
	if (wawFrontend && !initialMap.empty())
	{
		error = "The WaW frontend cannot start with a gameplay map already selected.";
		return false;
	}

	const std::wstring selectedBase = requestedBase.empty() ? configuredBase : requestedBase;
	if (selectedBase.empty())
	{
		error = "CoD4 game-content root is not configured. Set [GamePaths] CoD4Root in '" +
			installConfigPath.string() + "' or pass --basepath \"<CoD4 install folder>\".";
		return false;
	}
	basePath = fs::path(selectedBase);
	if (basePath.is_relative())
		basePath = exeDir / basePath;

	std::error_code filesystemError;
	basePath = fs::absolute(basePath, filesystemError).lexically_normal();
	if (filesystemError || !ValidateCoD4InstallPath(basePath, error))
		return false;

	if (homeRoot.is_relative())
		homeRoot = exeDir / homeRoot;
	homeRoot = fs::absolute(homeRoot, filesystemError).lexically_normal();
	if (filesystemError)
	{
		error = "Could not resolve the isolated runtime home path.";
		return false;
	}

	const std::wstring selectedWawPath = requestedWawPath.empty() ? configuredWawPath : requestedWawPath;
	if (selectedWawPath.empty())
	{
		error = "World at War game-content root is not configured. Set [GamePaths] WaWRoot in '" +
			installConfigPath.string() + "' or pass --wawpath \"<WaW install folder>\".";
		return false;
	}
	wawInstallPath = fs::path(selectedWawPath);
	if (wawInstallPath.is_relative())
		wawInstallPath = exeDir / wawInstallPath;
	wawInstallPath = fs::absolute(wawInstallPath, filesystemError).lexically_normal();
	if (filesystemError || !ValidateWaWInstallPath(wawInstallPath, initialMap, error))
		return false;

	std::wstring selectedIw2Path = requestedIw2Path.empty() ? configuredIw2Path : requestedIw2Path;
	if (selectedIw2Path.empty())
	{
		const fs::path sameLibraryCandidate = basePath.parent_path() / L"Call of Duty 2";
		if (IsRegularFile(sameLibraryCandidate / L"main" / L"iw_04.iwd"))
			selectedIw2Path = sameLibraryCandidate.wstring();
	}
	if (!selectedIw2Path.empty())
	{
		iw2InstallPath = fs::path(selectedIw2Path);
		if (iw2InstallPath.is_relative())
			iw2InstallPath = exeDir / iw2InstallPath;
		iw2InstallPath = fs::absolute(iw2InstallPath, filesystemError).lexically_normal();
		if (filesystemError || !ValidateCoD2InstallPath(iw2InstallPath, error))
			return false;
	}
	if (_stricmp(initialMap.c_str(), "mp_toujane") == 0 && iw2InstallPath.empty())
	{
		error = "CoD2 Toujane requires CoD2Root in unified-install-paths.ini or --iw2path <CoD2 install folder>.";
		return false;
	}

	if (IsPathWithin(homeRoot, basePath) || IsPathWithin(homeRoot, wawInstallPath)
		|| (!iw2InstallPath.empty() && IsPathWithin(homeRoot, iw2InstallPath)))
	{
		error = "The isolated runtime home must be outside both original game-content roots.";
		return false;
	}
	return true;
}

Runtime *RuntimeForMode(int mode)
{
	if (mode == KISAK_UNIFIED_MODE_SP || mode == KISAK_UNIFIED_MODE_MP)
		return &g_mp;
	return nullptr;
}

void CopyRuntimeDependencyIfMissing(const fs::path &basePath, const fs::path &exeDir, const char *name)
{
	const fs::path destination = exeDir / name;
	if (fs::exists(destination))
		return;
	const fs::path source = basePath / name;
	if (fs::exists(source) && CopyFileA(source.string().c_str(), destination.string().c_str(), TRUE))
		Log("Copied runtime dependency " + std::string(name) + " into the isolated output folder");
}

void CopyRuntimeDirectoryIfMissing(const fs::path &basePath, const fs::path &exeDir, const wchar_t *name)
{
	const fs::path destination = exeDir / name;
	if (fs::exists(destination))
		return;

	const fs::path source = basePath / name;
	if (!fs::is_directory(source))
	{
		Log("Runtime dependency folder is missing: " + source.string());
		return;
	}

	std::error_code error;
	fs::copy(source, destination, fs::copy_options::recursive, error);
	if (error)
		Log("Could not copy runtime dependency folder " + source.string() + ": " + error.message());
	else
		Log("Copied runtime dependency folder " + source.string() + " into the isolated output folder");
}

void StageIW3CampaignSupportZone(const fs::path &home, const fs::path &exeDir)
{
	const fs::path destinationDirectory = home / L"mods" / L"iw3_campaign_coop";
	const fs::path sourceDirectory = exeDir.parent_path() / L"zone" / L"english";
	std::error_code error;
	fs::create_directories(destinationDirectory, error);
	if (error)
	{
		Log("Could not create isolated campaign mod zone directory: " + error.message());
		return;
	}
	for (const wchar_t *zoneName : {
		L"iw3_campaign_mp_models.ff",
		L"iw3_campaign_sp_actor_models.ff",
		L"iw3_campaign_sp_russian_loyalist_d.ff",
		L"iw3_campaign_mp_models_shocks.ff",
		L"iw3_campaign_dog_reactions.ff",
		L"iw3_xmodel_compatibility.ff",
		L"iw3_campaign_sp_cargoship_mark.ff",
		L"iw3_campaign_sp_cargoship_boris.ff",
		L"iw3_killhouse_sas_player_models.ff",
		L"iw3_bog_b_usmc_players.ff",
		L"iw3_blackout_char_sas_hugh.ff",
		L"iw3_blackout_char_sas_mac.ff",
		L"iw3_blackout_char_sas_peter.ff",
		L"iw3_blackout_char_sas_todd.ff",
		L"iw3_blackout_char_sas_zied.ff",
		L"iw3_blackout_char_russian_loyalist_a.ff",
		L"iw3_blackout_char_russian_loyalist_b.ff",
		L"iw3_blackout_char_russian_loyalist_c.ff",
		L"iw3_hands_sas_woodland.ff",
		L"iw3_hands_sas_black_kit.ff"})
	{
		const fs::path source = sourceDirectory / zoneName;
		const fs::path destination = destinationDirectory / zoneName;
		if (!fs::is_regular_file(source))
		{
			Log("Campaign support zone is missing from the isolated build output: " + source.string());
			continue;
		}
		error.clear();
		fs::copy_file(source, destination, fs::copy_options::overwrite_existing, error);
		if (error)
			Log("Could not stage campaign support zone into isolated home: " + error.message());
		else
			Log("Staged campaign support zone into isolated home: " + destination.string());
	}
}

void StageIW3CampaignBotWarfareScript(const fs::path &home, const fs::path &exeDir)
{
	const fs::path sourceDirectory = exeDir.parent_path() / L"campaign_scripts";
	const fs::path destinationDirectory = home / L"mods" / L"iw3_campaign_coop" / L"scripts" / L"sp";
	std::error_code error;
	fs::create_directories(destinationDirectory, error);
	if (error)
	{
		Log("Could not create isolated campaign Bot Warfare script directory: " + error.message());
		return;
	}
	for (const wchar_t *name : { L"iw3_campaign_bot_warfare.gsc", L"iw3_campaign_bot_internal.gsc" })
	{
		const fs::path source = sourceDirectory / name;
		const fs::path destination = destinationDirectory / name;
		if (!fs::is_regular_file(source))
		{
			Log("Campaign Bot Warfare script is missing from the unified output: " + source.string());
			continue;
		}
		error.clear();
		fs::copy_file(source, destination, fs::copy_options::overwrite_existing, error);
		if (error)
			Log("Could not stage campaign Bot Warfare script into isolated home: " + error.message());
		else
			Log("Staged isolated IW3 campaign Bot Warfare GSC into home: " + destination.string());
	}
	const fs::path upstreamSource = sourceDirectory / L"iw3_bot_warfare";
	const fs::path upstreamDestination = home / L"mods" / L"iw3_campaign_coop";
	if (!fs::is_directory(upstreamSource))
	{
		Log("Upstream IW3 Bot Warfare module directory is missing from the unified output: " + upstreamSource.string());
		return;
	}
	error.clear();
	fs::copy(upstreamSource, upstreamDestination,
		fs::copy_options::recursive | fs::copy_options::overwrite_existing, error);
	if (error)
		Log("Could not stage upstream IW3 Bot Warfare modules into isolated home: " + error.message());
	else
		Log("Staged upstream IW3 Bot Warfare modules into campaign home: " + upstreamDestination.string());
}

void StageIW3MultiplayerBotWarfareScript(const fs::path &home, const fs::path &exeDir)
{
	const fs::path outputDirectory = exeDir.parent_path();
	const fs::path modDirectory = home / L"mods" / L"iw3_bot_warfare_kisak";
	// Stage only JSG's own compatibility entry in the isolated mod directory.
	{
		const auto source = exeDir.parent_path() / L"mp_scripts" / L"jsg_t5_nuked.gsc";
		const auto destination = modDirectory / L"maps" / L"mp" / L"jsg_t5_nuked.gsc";
		std::error_code error;
		fs::create_directories(destination.parent_path(), error);
		if (!error)
			fs::copy_file(source, destination, fs::copy_options::overwrite_existing, error);
		if (error)
			Log("Could not stage T5 compatibility entry: " + error.message());
	}

	const fs::path campaignHelperSource = outputDirectory / L"campaign_scripts";
	const fs::path campaignHelperDestination = modDirectory / L"scripts" / L"sp";
	const fs::path source = outputDirectory / L"mp_scripts" / L"iw3_multiplayer_bot_warfare.gsc";
	const fs::path destination = modDirectory / L"scripts" / L"mp" / L"iw3_multiplayer_bot_warfare.gsc";
	std::error_code error;
	fs::create_directories(destination.parent_path(), error);
	if (error)
	{
		Log("Could not create isolated multiplayer Bot Warfare script directory: " + error.message());
		return;
	}
	if (!fs::is_regular_file(source))
	{
		Log("Multiplayer Bot Warfare bridge script is missing from the unified output: " + source.string());
		return;
	}
	error.clear();
	fs::copy_file(source, destination, fs::copy_options::overwrite_existing, error);
	if (error)
		Log("Could not stage multiplayer Bot Warfare bridge into isolated home: " + error.message());
	else
		Log("Staged shared IW3 multiplayer Bot Warfare bridge into isolated home: " + destination.string());
	const fs::path botNamesSource = outputDirectory / L"mp_scripts" / L"scriptdata" / L"botnames.txt";
	const fs::path botNamesDestination = modDirectory / L"scriptdata" / L"botnames.txt";
	error.clear();
	fs::create_directories(botNamesDestination.parent_path(), error);
	if (error)
		Log("Could not create isolated Bot Warfare scriptdata directory: " + error.message());
	else if (!fs::is_regular_file(botNamesSource))
		Log("Bot Warfare botnames resource is missing from the unified output: " + botNamesSource.string());
	else
	{
		error.clear();
		fs::copy_file(botNamesSource, botNamesDestination, fs::copy_options::overwrite_existing, error);
		if (error)
			Log("Could not stage Bot Warfare botnames resource into isolated home: " + error.message());
		else
			Log("Staged authentic Bot Warfare botnames resource into isolated home: " + botNamesDestination.string());
	}
	const fs::path hudUtilSource = outputDirectory / L"mp_scripts" / L"maps" / L"mp" / L"gametypes" / L"_hud_util.gsc";
	const fs::path hudUtilDestination = modDirectory / L"maps" / L"mp" / L"gametypes" / L"_hud_util.gsc";
	error.clear();
	fs::create_directories(hudUtilDestination.parent_path(), error);
	if (error)
		Log("Could not create multiplayer gametype script override directory: " + error.message());
	else if (!fs::is_regular_file(hudUtilSource))
		Log("Retail-backed multiplayer HUD utility override is missing from the unified output: " + hudUtilSource.string());
	else
	{
		error.clear();
		fs::copy_file(hudUtilSource, hudUtilDestination, fs::copy_options::overwrite_existing, error);
		if (error)
			Log("Could not stage multiplayer HUD utility override into isolated home: " + error.message());
		else
			Log("Staged multiplayer HUD utility override into isolated home: " + hudUtilDestination.string());
	}
	const fs::path mpUtilitySource = outputDirectory / L"mp_scripts" / L"maps" / L"mp" / L"_utility.gsc";
	const fs::path mpUtilityDestination = modDirectory / L"maps" / L"mp" / L"_utility.gsc";
	error.clear();
	fs::create_directories(mpUtilityDestination.parent_path(), error);
	if (error)
		Log("Could not create multiplayer utility script override directory: " + error.message());
	else if (!fs::is_regular_file(mpUtilitySource))
		Log("Retail-backed multiplayer utility override is missing from the unified output: " + mpUtilitySource.string());
	else
	{
		error.clear();
		fs::copy_file(mpUtilitySource, mpUtilityDestination, fs::copy_options::overwrite_existing, error);
		if (error)
			Log("Could not stage multiplayer utility override into isolated home: " + error.message());
		else
			Log("Staged multiplayer utility override into isolated home: " + mpUtilityDestination.string());
	}
	const fs::path globalLogicSource = outputDirectory / L"mp_scripts" / L"maps" / L"mp" / L"gametypes" / L"_globallogic.gsc";
	const fs::path globalLogicDestination = modDirectory / L"maps" / L"mp" / L"gametypes" / L"_globallogic.gsc";
	error.clear();
	fs::create_directories(globalLogicDestination.parent_path(), error);
	if (error)
		Log("Could not create multiplayer gametype script override directory: " + error.message());
	else if (!fs::is_regular_file(globalLogicSource))
		Log("Retail-backed multiplayer gametype override is missing from the unified output: " + globalLogicSource.string());
	else
	{
		error.clear();
		fs::copy_file(globalLogicSource, globalLogicDestination, fs::copy_options::overwrite_existing, error);
		if (error)
			Log("Could not stage multiplayer gametype script override into isolated home: " + error.message());
		else
			Log("Staged multiplayer gametype script override into isolated home: " + globalLogicDestination.string());
	}
	const fs::path hudMessageSource = outputDirectory / L"mp_scripts" / L"maps" / L"mp" / L"gametypes" / L"_hud_message.gsc";
	const fs::path hudMessageDestination = modDirectory / L"maps" / L"mp" / L"gametypes" / L"_hud_message.gsc";
	error.clear();
	fs::create_directories(hudMessageDestination.parent_path(), error);
	if (error)
		Log("Could not create multiplayer HUD message override directory: " + error.message());
	else if (!fs::is_regular_file(hudMessageSource))
		Log("Retail-backed multiplayer HUD message override is missing from the unified output: " + hudMessageSource.string());
	else
	{
		error.clear();
		fs::copy_file(hudMessageSource, hudMessageDestination, fs::copy_options::overwrite_existing, error);
		if (error)
			Log("Could not stage multiplayer HUD message override into isolated home: " + error.message());
		else
			Log("Staged multiplayer HUD message override into isolated home: " + hudMessageDestination.string());
	}
	const fs::path damageFeedbackSource = outputDirectory / L"mp_scripts" / L"maps" / L"mp" / L"gametypes" / L"_damagefeedback.gsc";
	const fs::path damageFeedbackDestination = modDirectory / L"maps" / L"mp" / L"gametypes" / L"_damagefeedback.gsc";
	error.clear();
	fs::create_directories(damageFeedbackDestination.parent_path(), error);
	if (error)
		Log("Could not create multiplayer damage feedback override directory: " + error.message());
	else if (!fs::is_regular_file(damageFeedbackSource))
		Log("Retail-backed multiplayer damage feedback override is missing from the unified output: " + damageFeedbackSource.string());
	else
	{
		error.clear();
		fs::copy_file(damageFeedbackSource, damageFeedbackDestination, fs::copy_options::overwrite_existing, error);
		if (error)
			Log("Could not stage multiplayer damage feedback override into isolated home: " + error.message());
		else
			Log("Staged multiplayer damage feedback override into isolated home: " + damageFeedbackDestination.string());
	}
	const fs::path rankSource = outputDirectory / L"mp_scripts" / L"maps" / L"mp" / L"gametypes" / L"_rank.gsc";
	const fs::path rankDestination = modDirectory / L"maps" / L"mp" / L"gametypes" / L"_rank.gsc";
	error.clear();
	fs::create_directories(rankDestination.parent_path(), error);
	if (error)
		Log("Could not create multiplayer rank script override directory: " + error.message());
	else if (!fs::is_regular_file(rankSource))
		Log("Retail-backed multiplayer rank override is missing from the unified output: " + rankSource.string());
	else
	{
		error.clear();
		fs::copy_file(rankSource, rankDestination, fs::copy_options::overwrite_existing, error);
		if (error)
			Log("Could not stage multiplayer rank override into isolated home: " + error.message());
		else
			Log("Staged multiplayer rank override into isolated home: " + rankDestination.string());
	}
	const fs::path classSource = outputDirectory / L"mp_scripts" / L"maps" / L"mp" / L"gametypes" / L"_class.gsc";
	const fs::path classDestination = modDirectory / L"maps" / L"mp" / L"gametypes" / L"_class.gsc";
	error.clear();
	fs::create_directories(classDestination.parent_path(), error);
	if (error)
		Log("Could not create multiplayer class script override directory: " + error.message());
	else if (!fs::is_regular_file(classSource))
		Log("Retail-backed multiplayer class override is missing from the unified output: " + classSource.string());
	else
	{
		error.clear();
		fs::copy_file(classSource, classDestination, fs::copy_options::overwrite_existing, error);
		if (error)
			Log("Could not stage multiplayer class override into isolated home: " + error.message());
		else
			Log("Staged multiplayer class override into isolated home: " + classDestination.string());
	}
	error.clear();
	fs::create_directories(campaignHelperDestination, error);
	if (!error)
	{
		for (const wchar_t *name : { L"iw3_campaign_bot_warfare.gsc", L"iw3_campaign_bot_internal.gsc" })
		{
			error.clear();
			fs::copy_file(campaignHelperSource / name, campaignHelperDestination / name,
				fs::copy_options::overwrite_existing, error);
			if (error)
				Log("Could not stage shared Bot Warfare campaign helper definition " + fs::path(name).string()
					+ ": " + error.message());
		}
	}
	else
		Log("Could not create Bot Warfare shared helper script directory: " + error.message());
	const fs::path botSource = outputDirectory / L"campaign_scripts" / L"iw3_bot_warfare" / L"maps" / L"mp" / L"bots";
	const fs::path botDestination = modDirectory / L"maps" / L"mp" / L"bots";
	if (fs::is_directory(botSource))
	{
		error.clear();
		fs::create_directories(botDestination.parent_path(), error);
		if (!error)
			fs::copy(botSource, botDestination,
				fs::copy_options::recursive | fs::copy_options::overwrite_existing, error);
		if (error)
			Log("Could not stage upstream IW3 Bot Warfare multiplayer modules: " + error.message());
		else
			Log("Staged upstream IW3 Bot Warfare multiplayer modules into isolated home: " + botDestination.string());
	}
	else
		Log("Upstream IW3 Bot Warfare multiplayer modules are missing from the unified output: " + botSource.string());
	const fs::path waypointSource = outputDirectory / L"mp_scripts" / L"scriptdata" / L"waypoints";
	const fs::path waypointDestination = modDirectory / L"scriptdata" / L"waypoints";
	if (!fs::is_directory(waypointSource))
	{
		Log("Original IW3 Bot Warfare waypoint directory is missing from the unified output: "
			+ waypointSource.string());
	}
	else
	{
		error.clear();
		fs::create_directories(waypointDestination.parent_path(), error);
		if (!error)
			fs::copy(waypointSource, waypointDestination,
				fs::copy_options::recursive | fs::copy_options::overwrite_existing, error);
		if (error)
			Log("Could not stage original IW3 Bot Warfare waypoints into isolated home: " + error.message());
		else
			Log("Staged original IW3 Bot Warfare waypoint graphs into isolated home: "
				+ waypointDestination.string());
	}

	const fs::path iw2WaypointSource = outputDirectory / L"mp_scripts" / L"scriptdata" / L"mp_toujane_tdm.wp";
	const fs::path iw2WaypointDestination = modDirectory / L"scriptdata" / L"mp_toujane_tdm.wp";
	if (!fs::is_regular_file(iw2WaypointSource))
	{
		Log("IW2 Toujane Bot Warfare graph is not staged; the bot system will use its normal waypoint fallback.");
		return;
	}
	error.clear();
	fs::create_directories(iw2WaypointDestination.parent_path(), error);
	if (!error)
		fs::copy_file(iw2WaypointSource, iw2WaypointDestination, fs::copy_options::overwrite_existing, error);
	if (error)
		Log("Could not stage IW2 Toujane Bot Warfare graph into isolated home: " + error.message());
	else
		Log("Staged authored IW2 Toujane Bot Warfare graph into isolated home: " + iw2WaypointDestination.string());
}

bool LoadRuntime(Runtime &runtime, int mode, const fs::path &exeDir)
{
	if (runtime.initialized)
		return true;

	// The host has one gameplay runtime. SP is retained as a frontend/session
	// identity only; it never selects or loads a second engine module.
	mode = KISAK_UNIFIED_MODE_MP;
	const char *dllName = "KisakCOD-MpRuntime.dll";
	const fs::path dllPath = exeDir / dllName;
	HMODULE module = LoadLibraryW(dllPath.c_str());
	if (!module)
	{
		const DWORD error = GetLastError();
		Log("LoadLibrary failed for " + dllPath.string() + ", error=" + std::to_string(error));
		return false;
	}

	const auto getApi = reinterpret_cast<decltype(&KisakUnifiedGetRuntimeApi)>(
		GetProcAddress(module, "KisakUnifiedGetRuntimeApi"));
	if (!getApi)
	{
		Log("KisakUnifiedGetRuntimeApi export is missing from " + dllPath.string());
		FreeLibrary(module);
		return false;
	}
	const KisakUnifiedRuntimeApi *api = getApi();
	if (!api || api->abiVersion != KISAK_UNIFIED_RUNTIME_ABI_VERSION || api->mode != mode)
	{
		Log("Runtime API version or mode mismatch in " + dllPath.string());
		FreeLibrary(module);
		return false;
	}
	runtime.module = module;
	runtime.api = api;
	runtime.mode = mode;
	return true;
}

bool InitializeRuntime(Runtime &runtime, int mode, const fs::path &basePath, const fs::path &homeRoot,
	const fs::path &exeDir, const fs::path &wawInstallPath, const fs::path &iw2InstallPath, bool wawFrontend = false,
	HWND sharedWindow = nullptr, const std::string &sharedDisplayMode = {}, bool initializeAudio = true,
	bool backgroundAutomation = false, const std::string &renderResolution = {})
{
	mode = KISAK_UNIFIED_MODE_MP;
	const char *modeName = "MP";
	const auto totalStart = std::chrono::steady_clock::now();
	const auto loadStart = std::chrono::steady_clock::now();
	if (!LoadRuntime(runtime, mode, exeDir))
		return false;
	const double loadMilliseconds = MillisecondsSince(loadStart);

	const auto setupStart = std::chrono::steady_clock::now();
	const fs::path home = homeRoot / L"mp";
	std::error_code error;
	fs::create_directories(home, error);
	if (error)
	{
		Log("Could not create runtime home " + home.string() + ": " + error.message());
		return false;
	}
	StageIW3CampaignSupportZone(home, exeDir);
	StageIW3CampaignBotWarfareScript(home, exeDir);
	StageIW3MultiplayerBotWarfareScript(home, exeDir);

	std::string commandLine = "+set fs_basepath " + QuoteEngineValue(basePath.string()) +
		" +set fs_homepath " + QuoteEngineValue(home.string());
	commandLine += " +set fs_game \"mods/iw3_bot_warfare_kisak\"";
	if (fs::is_directory(wawInstallPath))
		commandLine += " +set fs_wawpath " + QuoteEngineValue(wawInstallPath.string());
	if (fs::is_directory(iw2InstallPath))
		commandLine += " +set fs_iw2path " + QuoteEngineValue(iw2InstallPath.string());
	// IW4 assets are a separate read-only installation. Resolve the local
	// installation before engine startup so the first map request uses it.
	const std::wstring configuredIw4Path = ReadInstallPathConfigValue(
		exeDir / L"unified-install-paths.ini", L"IW4Root");
	if (!configuredIw4Path.empty())
	{
		const fs::path iw4Path(configuredIw4Path);
		std::error_code iw4Error;
		if (iw4Path.is_absolute() && fs::is_regular_file(iw4Path / L"zone" / L"english" / L"common.ff", iw4Error))
			commandLine += " +set fs_iw4path " + QuoteEngineValue(iw4Path.string());
		else
			Log("Configured IW4 root is unavailable: " + iw4Path.string());
	}
	if (wawFrontend)
		commandLine += " +set kisak_waw_frontend 1 +set logfile 2";
	if (g_skipIntroMovies)
		commandLine += " +set com_introPlayed 1 +set logfile 2";
	AppendSharedSettings(commandLine);
	if (sharedWindow && !sharedDisplayMode.empty())
		commandLine += " +set r_fullscreen \"0\" +set r_mode " + QuoteEngineValue(sharedDisplayMode);
	if (backgroundAutomation)
		commandLine += " +set r_fullscreen \"0\"";
	if (!renderResolution.empty())
		Log("Unified renderer startup resolution requested: " + renderResolution);
	const double setupMilliseconds = MillisecondsSince(setupStart);

	const auto engineStart = std::chrono::steady_clock::now();
	if (!runtime.api->initialize(GetModuleHandleA(nullptr), commandLine.c_str(), OnRuntimeRequest, sharedWindow,
		initializeAudio ? TRUE : FALSE, backgroundAutomation ? TRUE : FALSE, g_localDevelopmentSession ? TRUE : FALSE))
	{
		Log("Runtime initialization failed for mode " + std::to_string(mode));
		return false;
	}
	const double engineMilliseconds = MillisecondsSince(engineStart);
	runtime.initialized = true;
	if (wawFrontend && runtime.api->getWindow)
		SetWindowTextA(runtime.api->getWindow(), "Call of Duty: World at War");
	Log(std::string("Initialized ") + modeName + " runtime with home " + home.string() +
		" (dll-load=" + FormatMilliseconds(loadMilliseconds) + " ms, setup=" +
		FormatMilliseconds(setupMilliseconds) + " ms, engine-init=" + FormatMilliseconds(engineMilliseconds) +
		" ms, total=" + FormatMilliseconds(MillisecondsSince(totalStart)) + " ms)");
	return true;
}

bool SetActiveWindowProcedure(Runtime &runtime)
{
	if (!runtime.api || !runtime.api->getWindow || !runtime.api->getWindowProc)
		return false;

	HWND window = runtime.api->getWindow();
	WNDPROC procedure = runtime.api->getWindowProc();
	if (!window || !procedure || !IsWindow(window))
		return false;

	SetLastError(ERROR_SUCCESS);
	const LONG_PTR previous = SetWindowLongPtrA(window, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(procedure));
	if (!previous && GetLastError() != ERROR_SUCCESS)
	{
		Log("Could not activate the destination runtime's window procedure; error=" +
			std::to_string(GetLastError()));
		return false;
	}
	return true;
}

std::string JsonEscape(const std::string &value)
{
	std::string escaped;
	escaped.reserve(value.size() + 16);
	for (const unsigned char character : value)
	{
		switch (character)
		{
		case '"': escaped += "\\\""; break;
		case '\\': escaped += "\\\\"; break;
	case '\n': escaped += "\\n"; break;
		case '\r': escaped += "\\r"; break;
		case '\t': escaped += "\\t"; break;
		default:
			if (character >= 32)
				escaped.push_back(static_cast<char>(character));
			break;
		}
	}
	return escaped;
}

std::vector<std::string> SplitTabs(const std::string &request)
{
	std::vector<std::string> fields;
	size_t start = 0;
	while (true)
	{
		const size_t separator = request.find('\t', start);
		fields.push_back(request.substr(start, separator == std::string::npos ? separator : separator - start));
		if (separator == std::string::npos)
			break;
		start = separator + 1;
	}
	return fields;
}

bool IsSafeBridgeCommand(const std::string &command)
{
	if (command.empty() || command.size() > 1024)
		return false;
	for (const unsigned char character : command)
		if (character < 32 || character > 126 || character == ';' || character == '"' || character == '\'')
			return false;
	return true;
}

std::string ReadBridgeLogs(uint64_t cursor, uint32_t lineLimit, uint64_t *nextCursor, bool *didTruncate)
{
	if (didTruncate)
		*didTruncate = false;
	if (lineLimit < 1 || lineLimit > 200)
		lineLimit = 100;
	Runtime *runtime = nullptr;
	{
		std::lock_guard<std::mutex> lock(g_bridgeStateMutex);
		runtime = g_active;
	}
	if (!runtime || !runtime->api || !runtime->api->getRemoteLogs)
	{
		if (nextCursor)
			*nextCursor = cursor;
		return {};
	}
	std::string data(32768, '\0');
	BOOL truncated = FALSE;
	runtime->api->getRemoteLogs(cursor, lineLimit, nextCursor, &truncated, data.data(),
		static_cast<uint32_t>(data.size()));
	data.resize(std::strlen(data.c_str()));
	if (didTruncate)
		*didTruncate = truncated != FALSE;
	return data;
}

std::string HandleBridgeRequest(const std::string &request)
{
	const std::vector<std::string> fields = SplitTabs(request);
	if (fields.empty())
		return "{\"error\":\"empty request\"}";
	BridgeState state;
	{
		std::lock_guard<std::mutex> lock(g_bridgeStateMutex);
		state = g_bridgeState;
	}
	const DWORD processId = GetCurrentProcessId();
	if (fields[0] == "status" || fields[0] == "info")
	{
		std::ostringstream response;
		response << "{\"online\":true,\"processId\":" << processId
			<< ",\"mode\":\"" << (state.mode == KISAK_UNIFIED_MODE_SP ? "SP" : "MP")
			<< "\",\"frameNumber\":" << state.frameNumber
			<< ",\"lastCompletedCommandId\":" << state.lastCompletedCommandId
			<< ",\"serverRunning\":" << (state.serverRunning ? "true" : "false")
			<< ",\"clientActive\":" << (state.clientActive ? "true" : "false")
			<< ",\"d3dDeviceAvailable\":" << (state.d3dDeviceAvailable ? "true" : "false")
			<< ",\"d3dDeviceType\":" << state.d3dDeviceType
			<< ",\"mapName\":\"" << JsonEscape(state.mapName) << "\"";
		if (fields[0] == "info")
			response << ",\"executablePath\":\"" << JsonEscape(g_bridgeExePath.string())
				<< "\",\"homePath\":\"" << JsonEscape(g_bridgeHomeRoot.string())
				<< "\",\"pipeName\":\"" << JsonEscape(Narrow(g_bridgePipeName)) << "\"";
		response << '}';
		return response.str();
	}
	if (fields[0] == "command" && fields.size() == 2)
	{
		if (!IsSafeBridgeCommand(fields[1]))
			return "{\"accepted\":false,\"error\":\"command contains unsupported characters or is too long\"}";
		std::lock_guard<std::mutex> lock(g_bridgeCommandMutex);
		if (g_bridgeCommands.size() >= 32)
			return "{\"accepted\":false,\"error\":\"command queue is full\"}";
		const uint64_t id = g_nextBridgeCommandId.fetch_add(1, std::memory_order_relaxed);
		g_bridgeCommands.push_back({id, fields[1]});
		return "{\"accepted\":true,\"commandId\":" + std::to_string(id) + "}";
	}
	if (fields[0] == "capture" && fields.size() == 1)
	{
		const uint64_t id = g_nextBridgeCaptureId.fetch_add(1, std::memory_order_relaxed);
		{
			std::lock_guard<std::mutex> lock(g_bridgeCaptureMutex);
			if (g_bridgeCaptureResults.size() >= 4)
				return "{\"captureSucceeded\":false,\"error\":\"capture queue is full\"}\n";
			g_bridgeCaptureResults.emplace(id, BridgeCaptureResult{});
			g_pendingBridgeCaptures.push_back(id);
		}
		g_bridgeCaptureChanged.notify_all();

		BridgeCaptureResult result;
		{
			std::unique_lock<std::mutex> lock(g_bridgeCaptureMutex);
			const bool completed = g_bridgeCaptureChanged.wait_for(lock, std::chrono::seconds(15), [&]()
			{
				auto found = g_bridgeCaptureResults.find(id);
				return found == g_bridgeCaptureResults.end() || found->second.ready;
			});
			auto found = g_bridgeCaptureResults.find(id);
			if (!completed || found == g_bridgeCaptureResults.end() || !found->second.ready)
			{
				if (found != g_bridgeCaptureResults.end())
					g_bridgeCaptureResults.erase(found);
				return "{\"captureSucceeded\":false,\"error\":\"renderer capture timed out\"}\n";
			}
			result = std::move(found->second);
			g_bridgeCaptureResults.erase(found);
		}
		std::ostringstream header;
		std::ostringstream renderStage;
		renderStage << (result.frontBufferCaptured ? "post-present-frontbuffer" : "pre-present-backbuffer")
			<< "-present-0x" << std::hex << std::setw(8) << std::setfill('0') <<
			static_cast<uint32_t>(result.presentResult);
		header << "{\"captureId\":" << id << ",\"captureSucceeded\":" << (result.succeeded ? "true" : "false")
			<< ",\"width\":" << result.width << ",\"height\":" << result.height
			<< ",\"frameNumber\":" << result.frameNumber << ",\"byteLength\":" << result.pixels.size()
			<< ",\"mapName\":\"" << JsonEscape(result.mapName) << "\",\"renderStage\":\""
			<< renderStage.str()
			<< "\",\"presentSucceeded\":" << (result.presentSucceeded ? "true" : "false")
			<< ",\"frontBufferCaptured\":" << (result.frontBufferCaptured ? "true" : "false")
			<< ",\"presentResult\":" << result.presentResult << ",\"format\":\"BGRA32\"}\n";
		std::string response = header.str();
		if (result.succeeded && !result.pixels.empty())
			response.append(reinterpret_cast<const char *>(result.pixels.data()), result.pixels.size());
		return response;
	}
	if (fields[0] == "shutdown" && fields.size() == 2)
	{
		if (!g_backgroundAutomation || g_mcpSessionToken.empty() || fields[1] != g_mcpSessionToken)
			return "{\"accepted\":false,\"error\":\"shutdown is restricted to the owning background test session\"}";
		g_bridgeShutdownRequested.store(true, std::memory_order_release);
		return "{\"accepted\":true,\"message\":\"graceful shutdown requested\"}";
	}
	if (fields[0] == "logs")
	{
		const uint64_t cursor = fields.size() > 1 ? std::strtoull(fields[1].c_str(), nullptr, 10) : 0;
		const uint32_t limit = fields.size() > 2 ? static_cast<uint32_t>(std::strtoul(fields[2].c_str(), nullptr, 10)) : 100;
		uint64_t nextCursor = cursor;
		bool truncated = false;
		const std::string logs = ReadBridgeLogs(cursor, limit, &nextCursor, &truncated);
		return "{\"cursor\":" + std::to_string(nextCursor) + ",\"truncated\":" +
			(truncated ? "true" : "false") + ",\"text\":\"" + JsonEscape(logs) + "\"}";
	}
	return "{\"error\":\"unknown request\"}";
}

DWORD WINAPI BridgeThreadMain(LPVOID)
{
	HANDLE token = nullptr;
	TOKEN_USER *tokenUser = nullptr;
	DWORD tokenUserSize = 0;
	PSID userSid = nullptr;
	PSECURITY_DESCRIPTOR securityDescriptor = nullptr;
	if (OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token))
	{
		GetTokenInformation(token, TokenUser, nullptr, 0, &tokenUserSize);
		tokenUser = reinterpret_cast<TOKEN_USER *>(HeapAlloc(GetProcessHeap(), 0, tokenUserSize));
		if (tokenUser && GetTokenInformation(token, TokenUser, tokenUser, tokenUserSize, &tokenUserSize))
			userSid = tokenUser->User.Sid;
	}
	LPWSTR sidText = nullptr;
	std::wstring sddl = L"D:P(A;;GA;;;SY)";
	if (userSid && ConvertSidToStringSidW(userSid, &sidText))
	{
		sddl += L"(A;;GA;;;";
		sddl += sidText;
		sddl += L")";
		LocalFree(sidText);
	}
	ConvertStringSecurityDescriptorToSecurityDescriptorW(sddl.c_str(), SDDL_REVISION_1,
		&securityDescriptor, nullptr);
	SECURITY_ATTRIBUTES securityAttributes{};
	securityAttributes.nLength = sizeof(securityAttributes);
	securityAttributes.lpSecurityDescriptor = securityDescriptor;
	securityAttributes.bInheritHandle = FALSE;

	while (!g_bridgeStopping.load(std::memory_order_acquire))
	{
		HANDLE pipe = CreateNamedPipeW(g_bridgePipeName.c_str(), PIPE_ACCESS_DUPLEX,
			PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS,
			PIPE_UNLIMITED_INSTANCES, 8192, 8192, 1000, securityDescriptor ? &securityAttributes : nullptr);
		if (pipe == INVALID_HANDLE_VALUE)
		{
			Sleep(100);
			continue;
		}
		const BOOL connected = ConnectNamedPipe(pipe, nullptr) ? TRUE : (GetLastError() == ERROR_PIPE_CONNECTED);
		if (connected)
		{
			std::string request;
			char character = 0;
			DWORD bytesRead = 0;
			while (request.size() <= 4096 && ReadFile(pipe, &character, 1, &bytesRead, nullptr) && bytesRead == 1)
			{
				if (character == '\n')
					break;
				if (character != '\r')
					request.push_back(character);
			}
			const std::string response = request.size() <= 4096
				? HandleBridgeRequest(request) : "{\"error\":\"request too long\"}";
			const bool binaryCapture = request == "capture";
			const std::string output = binaryCapture ? response : response + "\n";
			DWORD totalWritten = 0;
			while (totalWritten < output.size())
			{
				DWORD bytesWritten = 0;
				if (!WriteFile(pipe, output.data() + totalWritten,
					static_cast<DWORD>(std::min<size_t>(65536, output.size() - totalWritten)), &bytesWritten, nullptr) || !bytesWritten)
					break;
				totalWritten += bytesWritten;
			}
			FlushFileBuffers(pipe);
		}
		DisconnectNamedPipe(pipe);
		CloseHandle(pipe);
	}
	if (securityDescriptor)
		LocalFree(securityDescriptor);
	if (tokenUser)
		HeapFree(GetProcessHeap(), 0, tokenUser);
	if (token)
		CloseHandle(token);
	return 0;
}

void PublishBridgeState()
{
	if (!g_active || !g_active->api || !g_active->api->getRemoteState)
		return;
	BridgeState state;
	uint32_t mode = 0;
	uint32_t frameNumber = 0;
	uint64_t completed = 0;
	BOOL serverRunning = FALSE;
	BOOL clientActive = FALSE;
	BOOL d3dDeviceAvailable = FALSE;
	uint32_t d3dDeviceType = 0;
	char mapName[128]{};
	g_active->api->getRemoteState(&mode, &frameNumber, &completed, &serverRunning, &clientActive,
		&d3dDeviceAvailable, &d3dDeviceType, mapName, sizeof(mapName));
	state.mode = mode;
	state.frameNumber = frameNumber;
	state.lastCompletedCommandId = completed;
	state.serverRunning = serverRunning != FALSE;
	state.clientActive = clientActive != FALSE;
	state.d3dDeviceAvailable = d3dDeviceAvailable != FALSE;
	state.d3dDeviceType = d3dDeviceType;
	state.mapName = mapName;
	{
		std::lock_guard<std::mutex> lock(g_bridgeStateMutex);
		g_bridgeState = std::move(state);
	}
}

void DrainBridgeCommands()
{
	std::vector<BridgeCommand> commands;
	{
		std::lock_guard<std::mutex> lock(g_bridgeCommandMutex);
		commands.swap(g_bridgeCommands);
	}
	for (const BridgeCommand &command : commands)
	{
		if (!g_active || !g_active->api || !g_active->api->queueConsoleCommand ||
			!g_active->api->queueConsoleCommand(command.id, command.text.c_str()))
			Log("MCP command " + std::to_string(command.id) + " rejected by the active runtime");
	}
}

void DrainBridgeCaptureRequests()
{
	std::vector<uint64_t> requests;
	{
		std::lock_guard<std::mutex> lock(g_bridgeCaptureMutex);
		requests.swap(g_pendingBridgeCaptures);
	}
	for (const uint64_t requestId : requests)
	{
		const bool accepted = g_active && g_active->initialized && g_active->api &&
			g_active->api->requestFrameCapture && g_active->api->requestFrameCapture(requestId);
		if (accepted)
		{
			g_activeBridgeCaptures.push_back(requestId);
			continue;
		}
		{
			std::lock_guard<std::mutex> lock(g_bridgeCaptureMutex);
			auto found = g_bridgeCaptureResults.find(requestId);
			if (found != g_bridgeCaptureResults.end())
			{
				found->second.ready = true;
				found->second.succeeded = false;
			}
		}
		g_bridgeCaptureChanged.notify_all();
	}

	for (auto capture = g_activeBridgeCaptures.begin(); capture != g_activeBridgeCaptures.end();)
	{
		uint32_t requiredBytes = 0;
		uint32_t width = 0;
		uint32_t height = 0;
		uint32_t frameNumber = 0;
		BOOL succeeded = FALSE;
		BOOL presentSucceeded = FALSE;
		BOOL frontBufferCaptured = FALSE;
		int32_t presentResult = 0;
		if (!g_active || !g_active->api || !g_active->api->getFrameCapture ||
			!g_active->api->getFrameCapture(*capture, nullptr, 0, &requiredBytes, &width, &height, &frameNumber,
				&succeeded, &presentSucceeded, &frontBufferCaptured, &presentResult))
		{
			++capture;
			continue;
		}

		BridgeCaptureResult result;
		result.ready = true;
		result.presentSucceeded = presentSucceeded != FALSE;
		result.frontBufferCaptured = frontBufferCaptured != FALSE;
		result.succeeded = succeeded != FALSE && requiredBytes > 0 && requiredBytes <= 8u * 1024u * 1024u &&
			width > 0 && height > 0 && static_cast<uint64_t>(width) * height * 4 == requiredBytes;
		result.width = result.succeeded ? width : 0;
		result.height = result.succeeded ? height : 0;
		result.frameNumber = frameNumber;
		result.presentResult = presentResult;
		{
			std::lock_guard<std::mutex> lock(g_bridgeStateMutex);
			result.mapName = g_bridgeState.mapName;
		}
		if (result.succeeded)
		{
			result.pixels.resize(requiredBytes);
			result.succeeded = g_active->api->getFrameCapture(*capture, result.pixels.data(), requiredBytes,
				&requiredBytes, &width, &height, &frameNumber, &succeeded, nullptr, nullptr, nullptr) && succeeded != FALSE;
			if (!result.succeeded)
				result.pixels.clear();
		}
		{
			std::lock_guard<std::mutex> lock(g_bridgeCaptureMutex);
			auto found = g_bridgeCaptureResults.find(*capture);
			if (found != g_bridgeCaptureResults.end())
				found->second = std::move(result);
		}
		g_bridgeCaptureChanged.notify_all();
		capture = g_activeBridgeCaptures.erase(capture);
	}
}

bool StartBridgeServer()
{
	g_bridgePipeName = L"\\\\.\\pipe\\JohnShootsgood.GameControl." + std::to_wstring(GetCurrentProcessId());
	g_bridgeStopEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
	if (!g_bridgeStopEvent)
		return false;
	g_bridgeThread = CreateThread(nullptr, 0, BridgeThreadMain, nullptr, 0, nullptr);
	return g_bridgeThread != nullptr;
}

void StopBridgeServer()
{
	g_bridgeStopping.store(true, std::memory_order_release);
	if (g_bridgeStopEvent)
		SetEvent(g_bridgeStopEvent);
	if (g_bridgeThread)
	{
		CancelSynchronousIo(g_bridgeThread);
		WaitForSingleObject(g_bridgeThread, 5000);
		CloseHandle(g_bridgeThread);
		g_bridgeThread = nullptr;
	}
	if (g_bridgeStopEvent)
	{
		CloseHandle(g_bridgeStopEvent);
		g_bridgeStopEvent = nullptr;
	}
}

void DestroyLoadedModules()
{
	// The game owns long-lived worker threads. Runtime DLLs stay loaded for the
	// process lifetime so those threads can never return into unmapped code.
}

fs::path CrashArtifactDirectory()
{
	wchar_t configured[32768]{};
	const DWORD configuredLength = GetEnvironmentVariableW(L"KISAK_CRASH_DIRECTORY", configured,
		static_cast<DWORD>(std::size(configured)));
	if (configuredLength > 0 && configuredLength < std::size(configured))
		return fs::path(configured);
	wchar_t localAppData[32768]{};
	const DWORD localLength = GetEnvironmentVariableW(L"LOCALAPPDATA", localAppData,
		static_cast<DWORD>(std::size(localAppData)));
	if (localLength > 0 && localLength < std::size(localAppData))
		return fs::path(localAppData) / L"JohnShootsgood" / L"crashes";
	return fs::temp_directory_path() / L"JohnShootsgood" / L"crashes";
}

std::string ModulePathForAddress(const DWORD64 address)
{
	MEMORY_BASIC_INFORMATION memory{};
	if (!VirtualQuery(reinterpret_cast<const void *>(static_cast<uintptr_t>(address)), &memory, sizeof(memory))
		|| !memory.AllocationBase)
		return {};
	wchar_t path[32768]{};
	const DWORD length = GetModuleFileNameW(static_cast<HMODULE>(memory.AllocationBase), path,
		static_cast<DWORD>(std::size(path)));
	return length ? fs::path(path).string() : std::string{};
}

std::vector<std::string> LoadedModuleDescriptions()
{
	std::vector<std::string> modules;
	HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, GetCurrentProcessId());
	if (snapshot == INVALID_HANDLE_VALUE)
		return modules;
	MODULEENTRY32W entry{};
	entry.dwSize = sizeof(entry);
	if (Module32FirstW(snapshot, &entry))
	{
		do
		{
			std::ostringstream line;
			line << "0x" << std::hex << reinterpret_cast<uintptr_t>(entry.modBaseAddr)
				<< "-0x" << (reinterpret_cast<uintptr_t>(entry.modBaseAddr) + entry.modBaseSize)
				<< " " << fs::path(entry.szExePath).string();
			modules.push_back(line.str());
		} while (Module32NextW(snapshot, &entry));
	}
	CloseHandle(snapshot);
	return modules;
}

std::vector<std::string> SymbolizedExceptionStack(EXCEPTION_POINTERS *exception)
{
	std::vector<std::string> frames;
	if (!exception || !exception->ContextRecord)
		return frames;
	const std::string symbolPath = ExecutableDirectory().string();
	HANDLE process = GetCurrentProcess();
	SymSetOptions(SYMOPT_LOAD_LINES | SYMOPT_UNDNAME | SYMOPT_DEFERRED_LOADS | SYMOPT_FAIL_CRITICAL_ERRORS);
	if (!SymInitialize(process, symbolPath.c_str(), TRUE))
		return frames;
	SymRefreshModuleList(process);
	CONTEXT context = *exception->ContextRecord;
	STACKFRAME64 frame{};
	#if defined(_M_X64)
	constexpr DWORD machineType = IMAGE_FILE_MACHINE_AMD64;
	frame.AddrPC.Offset = context.Rip;
	frame.AddrFrame.Offset = context.Rsp;
	frame.AddrStack.Offset = context.Rsp;
#elif defined(_M_IX86)
	constexpr DWORD machineType = IMAGE_FILE_MACHINE_I386;
	frame.AddrPC.Offset = context.Eip;
	frame.AddrFrame.Offset = context.Ebp;
	frame.AddrStack.Offset = context.Esp;
#else
#error Unsupported unified crash unwind architecture
#endif
	frame.AddrPC.Mode = AddrModeFlat;
	frame.AddrFrame.Mode = AddrModeFlat;
	frame.AddrStack.Mode = AddrModeFlat;
	for (unsigned int index = 0; index < 96; ++index)
	{
		if (!StackWalk64(machineType, process, GetCurrentThread(), &frame, &context,
			nullptr, SymFunctionTableAccess64, SymGetModuleBase64, nullptr) || !frame.AddrPC.Offset)
			break;
		std::ostringstream line;
		line << "#" << std::dec << index << " 0x" << std::hex << frame.AddrPC.Offset;
		alignas(SYMBOL_INFO) char symbolStorage[sizeof(SYMBOL_INFO) + MAX_SYM_NAME]{};
		auto *symbol = reinterpret_cast<SYMBOL_INFO *>(symbolStorage);
		symbol->SizeOfStruct = sizeof(SYMBOL_INFO);
		symbol->MaxNameLen = MAX_SYM_NAME;
		DWORD64 displacement = 0;
		if (SymFromAddr(process, frame.AddrPC.Offset, &displacement, symbol))
			line << " " << symbol->Name << "+0x" << std::hex << displacement;
		IMAGEHLP_LINE64 sourceLine{};
		sourceLine.SizeOfStruct = sizeof(sourceLine);
		DWORD sourceDisplacement = 0;
		if (SymGetLineFromAddr64(process, frame.AddrPC.Offset, &sourceDisplacement, &sourceLine))
			line << " " << sourceLine.FileName << ":" << std::dec << sourceLine.LineNumber;
		const std::string module = ModulePathForAddress(frame.AddrPC.Offset);
		if (!module.empty())
			line << " [" << module << "]";
		frames.push_back(line.str());
	}
	SymCleanup(process);
	return frames;
}

bool WriteDurableCrashArtifact(const fs::path &path, const std::string &contents)
{
	HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS,
		FILE_ATTRIBUTE_NORMAL | FILE_FLAG_WRITE_THROUGH, nullptr);
	if (file == INVALID_HANDLE_VALUE)
		return false;

	size_t offset = 0;
	bool succeeded = true;
	while (offset < contents.size())
	{
		const DWORD chunk = static_cast<DWORD>(std::min<size_t>(contents.size() - offset, 0x7fffffff));
		DWORD written = 0;
		if (!WriteFile(file, contents.data() + offset, chunk, &written, nullptr) || !written)
		{
			succeeded = false;
			break;
		}
		offset += written;
	}
	if (!FlushFileBuffers(file))
		succeeded = false;
	CloseHandle(file);
	return succeeded;
}

LONG WINAPI CaptureUnhandledException(EXCEPTION_POINTERS *exception)
{
	try
	{
		const fs::path directory = CrashArtifactDirectory();
		std::error_code error;
		fs::create_directories(directory, error);
		if (error)
			return EXCEPTION_EXECUTE_HANDLER;
		SYSTEMTIME now{};
		GetSystemTime(&now);
		wchar_t stem[96]{};
		_snwprintf_s(stem, std::size(stem), _TRUNCATE, L"crash-%lu-%04u%02u%02u-%02u%02u%02u-%03u",
			GetCurrentProcessId(), now.wYear, now.wMonth, now.wDay, now.wHour, now.wMinute, now.wSecond, now.wMilliseconds);
		const fs::path dumpPath = directory / (std::wstring(stem) + L".dmp");
		const fs::path reportPath = directory / (std::wstring(stem) + L".json");
		const fs::path stackPath = directory / (std::wstring(stem) + L".stack.txt");
		const DWORD code = exception && exception->ExceptionRecord ? exception->ExceptionRecord->ExceptionCode : 0;
		const DWORD faultingThreadId = GetCurrentThreadId();
		const DWORD64 address = exception && exception->ExceptionRecord
			? reinterpret_cast<DWORD64>(exception->ExceptionRecord->ExceptionAddress) : 0;
		const std::string faultModule = ModulePathForAddress(address);
		std::ostringstream initialReport;
		initialReport << "{\"processId\":" << GetCurrentProcessId() << ",\"exceptionCode\":\"0x"
			<< std::hex << code << "\",\"faultingThreadId\":" << std::dec << faultingThreadId
			<< ",\"faultAddress\":\"0x" << std::hex << address << "\",\"faultingModule\":\""
			<< JsonEscape(faultModule) << "\",\"minidumpPath\":\"" << JsonEscape(dumpPath.string())
			<< "\",\"minidumpWritten\":false,\"stackPath\":\"" << JsonEscape(stackPath.string())
			<< "\",\"stack\":[],\"modules\":[]}";
		WriteDurableCrashArtifact(reportPath, initialReport.str());
		MINIDUMP_EXCEPTION_INFORMATION dumpException{};
		dumpException.ThreadId = faultingThreadId;
		dumpException.ExceptionPointers = exception;
		dumpException.ClientPointers = FALSE;
		HANDLE dump = CreateFileW(dumpPath.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS,
			FILE_ATTRIBUTE_NORMAL, nullptr);
		BOOL dumpWritten = FALSE;
		if (dump != INVALID_HANDLE_VALUE)
		{
			const MINIDUMP_TYPE dumpType = static_cast<MINIDUMP_TYPE>(MiniDumpWithDataSegs | MiniDumpWithHandleData |
				MiniDumpWithThreadInfo | MiniDumpWithUnloadedModules | MiniDumpWithIndirectlyReferencedMemory |
				MiniDumpWithFullMemoryInfo);
			dumpWritten = MiniDumpWriteDump(GetCurrentProcess(), GetCurrentProcessId(), dump, dumpType,
				exception ? &dumpException : nullptr, nullptr, nullptr);
			FlushFileBuffers(dump);
			CloseHandle(dump);
		}
		const auto modules = LoadedModuleDescriptions();
		const auto frames = SymbolizedExceptionStack(exception);
		std::ostringstream stack;
		stack << "Exception code: 0x" << std::hex << code << "\nFaulting thread ID: " << std::dec << faultingThreadId
			<< "\nFault address: 0x" << std::hex << address
			<< "\nFaulting module: " << faultModule << "\nMinidump: " << dumpPath.string()
			<< "\nMinidump written: " << (dumpWritten ? "true" : "false") << "\n\nModules:\n";
		for (const auto &module : modules)
			stack << module << "\n";
		stack << "\nSymbolized exception stack:\n";
		for (const auto &frame : frames)
			stack << frame << "\n";
		WriteDurableCrashArtifact(stackPath, stack.str());
		std::ostringstream report;
		report << "{\"processId\":" << GetCurrentProcessId() << ",\"exceptionCode\":\"0x"
			<< std::hex << code << "\",\"faultingThreadId\":" << std::dec << faultingThreadId
			<< ",\"faultAddress\":\"0x" << std::hex << address << "\",\"faultingModule\":\""
			<< JsonEscape(faultModule) << "\",\"minidumpPath\":\"" << JsonEscape(dumpPath.string())
			<< "\",\"minidumpWritten\":" << (dumpWritten ? "true" : "false")
			<< ",\"stackPath\":\"" << JsonEscape(stackPath.string()) << "\",\"stack\":[";
		for (size_t i = 0; i < frames.size(); ++i)
		{
			if (i)
				report << ',';
			report << '"' << JsonEscape(frames[i]) << '"';
		}
		report << "],\"modules\":[";
		for (size_t i = 0; i < modules.size(); ++i)
		{
			if (i)
				report << ',';
			report << '"' << JsonEscape(modules[i]) << '"';
		}
		report << "]}";
		WriteDurableCrashArtifact(reportPath, report.str());
	}
	catch (...)
	{
		OutputDebugStringW(L"KisakCOD: failed to persist native crash artifacts.\n");
	}
	return EXCEPTION_EXECUTE_HANDLER;
}
}

int WINAPI WinMain(HINSTANCE, HINSTANCE, LPSTR, int)
{
	SetUnhandledExceptionFilter(CaptureUnhandledException);
	AddVectoredExceptionHandler(1, DelayLoadFailureProbe);
	const char *crashTestEnabled = std::getenv("KISAK_CRASH_CAPTURE_SELF_TEST");
	if (crashTestEnabled && std::strcmp(crashTestEnabled, "1") == 0 &&
		std::strstr(GetCommandLineA(), "--test-native-crash") != nullptr)
	{
		RaiseException(0xE0424A53, EXCEPTION_NONCONTINUABLE, 0, nullptr);
		return 0;
	}
	const fs::path exeDir = ExecutableDirectory();
	fs::path basePath;
	fs::path homeRoot;
	fs::path wawInstallPath;
	fs::path iw2InstallPath;
	std::string initialMap;
	std::string initialCampaignCommand;
	std::string pathError;
	std::string renderResolution;
	bool wawFrontend = false;
	bool campaignCoop = false;
	if (exeDir.empty() || !ParseArguments(basePath, homeRoot, initialMap, campaignCoop, initialCampaignCommand, wawFrontend, wawInstallPath, iw2InstallPath,
		g_backgroundAutomation, g_mcpSessionToken, renderResolution, g_localDevelopmentSession, pathError))
	{
		ReportStartupFailure(pathError.empty() ? "KisakCOD Unified could not resolve the configured game-content roots." : pathError);
		return 1;
	}
	if (!g_mcpSessionToken.empty())
	{
		const fs::path sessionCrashDirectory = homeRoot.parent_path() / L"logs";
		SetEnvironmentVariableW(L"KISAK_CRASH_DIRECTORY", sessionCrashDirectory.c_str());
	}
	g_skipIntroMovies = campaignCoop || _stricmp(initialMap.c_str(), "pel1a") == 0;
	// Background automation means the game window must not take focus; it does
	// not mean the diagnostic console should be hidden. Initialization shows
	// the attached console with SW_SHOWNOACTIVATE and enables text selection.
	std::string consoleError;
	if (!InitializeInteractiveConsole(consoleError))
	{
		ReportStartupFailure("KisakCOD Unified could not attach its live console: " + consoleError);
		return 1;
	}

	std::error_code error;
	fs::create_directories(homeRoot, error);
	bool migratedLegacySettings = false;
	g_sharedSettings = LoadSharedSettings(homeRoot, &migratedLegacySettings);
	if (migratedLegacySettings)
		SaveSharedSettings(homeRoot, g_sharedSettings);
	// Cinematic playback resolves main/video/*.bik relative to the game data
	// directory through Sys_Cwd(), rather than through the virtual filesystem.
	// The unified executable lives in a separate output folder, so keep the
	// process working directory on the selected game install/base path.
	const fs::path workingDirectory = wawFrontend ? wawInstallPath : basePath;
	if (error || !SetCurrentDirectoryW(workingDirectory.c_str()))
	{
		ReportStartupFailure("KisakCOD Unified could not prepare its isolated runtime folder.");
		return 1;
	}

	g_log.open((homeRoot / L"unified_runtime.log").string(), std::ios::out | std::ios::app);
	g_bridgeHomeRoot = homeRoot;
	g_bridgeExePath = exeDir / L"KisakCOD-Unified.exe";
	Log(g_sharedSettings.empty()
		? "No shared settings were saved; runtime profile defaults will be used"
		: "Loaded unified shared settings from " + (homeRoot / L"shared_settings.cfg").string());
	Log("Install-path configuration: " + (exeDir / L"unified-install-paths.ini").string());
	Log("CoD4 game-content root: " + basePath.string());
	Log("World at War game-content root: " + wawInstallPath.string());
	if (!iw2InstallPath.empty())
		Log("CoD2 game-content root: " + iw2InstallPath.string());
	Log("Isolated runtime write root: " + homeRoot.string());
	Log("Starting unified host" +
		(wawFrontend ? std::string(", frontend=WaW") : std::string(", frontend=CoD4")));
	Log("Process working directory set to " + workingDirectory.string() + " for cinematic and loose-file lookup");
	SetDllDirectoryA(basePath.string().c_str());
	CopyRuntimeDependencyIfMissing(basePath, exeDir, "binkw32.dll");
	CopyRuntimeDependencyIfMissing(basePath, exeDir, "d3dx9_43.dll");
	CopyRuntimeDependencyIfMissing(basePath, exeDir, "d3dx9d_43.dll");
	CopyRuntimeDirectoryIfMissing(basePath, exeDir, L"miles");

	const fs::path localizedSource = basePath / L"localization.txt";
	if (!IsRegularFile(localizedSource))
	{
		ReportStartupFailure("The selected CoD4 root has no localization.txt file.");
		return 1;
	}
	Log("CoD4 localization source: " + localizedSource.string());

	int initialMode = KISAK_UNIFIED_MODE_MP;
	if (!campaignCoop && !initialMap.empty() && !IsSupportedMap(initialMap, &initialMode))
		return 1;
	Runtime *runtime = RuntimeForMode(initialMode);
	if (!runtime || !InitializeRuntime(*runtime, initialMode, basePath, homeRoot, exeDir,
		wawInstallPath, iw2InstallPath, wawFrontend, nullptr, {}, true, g_backgroundAutomation, renderResolution))
	{
		ReportStartupFailure("The selected KisakCOD runtime failed to start. See home\\unified_runtime.log for details.");
		DestroyLoadedModules();
		return 1;
	}
	if (runtime->api->getSharedSettings)
	{
		const char *runtimeSettings = runtime->api->getSharedSettings();
		g_sharedSettings = MergeSharedSettings(runtimeSettings ? runtimeSettings : "", g_sharedSettings);
		SaveSharedSettings(homeRoot, g_sharedSettings);
	}
	if (runtime->api->applySharedSettings)
		runtime->api->applySharedSettings(g_sharedSettings.c_str());
	LogSharedSettingsVerification(*runtime, "initial runtime");

	{
		std::lock_guard<std::mutex> lock(g_bridgeStateMutex);
		g_active = runtime;
	}
	if (!SetActiveWindowProcedure(*g_active))
		Log("Could not set the initial runtime window procedure");
	const auto initialAudioStart = std::chrono::steady_clock::now();
	const bool initialAudioReady = g_active->api->setAudioActive && g_active->api->setAudioActive(TRUE);
	Log(std::string("Initial MP runtime audio activation=") + (initialAudioReady ? "ready" : "failed") + " in " +
		FormatMilliseconds(MillisecondsSince(initialAudioStart)) + " ms");
	if (!initialAudioReady)
		Log("Could not initialize Miles audio for the initial runtime");
	g_active->api->setVisible(TRUE);
	g_active->api->setInputActive(g_backgroundAutomation ? FALSE : TRUE);
	if (campaignCoop)
	{
		const std::string command = initialCampaignCommand.empty()
			? "coopmap " + initialMap
			: initialCampaignCommand;
		const uint64_t commandId = g_nextBridgeCommandId.fetch_add(1, std::memory_order_relaxed);
		if (!g_active->api->queueConsoleCommand(commandId, command.c_str()))
		{
			ReportStartupFailure("Could not queue the MP campaign map: " + initialMap);
			return 1;
		}
		Log("Queued " + command + " before the first campaign gameplay map on the MP runtime");
	}
	else if (g_localDevelopmentSession && T5ReviewedMaps::Find(initialMap))
	{
		const auto *entry=T5ReviewedMaps::Find(initialMap);
		const std::string commands[]={"developer 1","set sv_maxclients 4",
			"set jsg_game_title t5","set g_gametype tdm",
			"set jsg_t5_local_visibility 1",std::string("map ")+entry->map};
		for(const auto &command:commands)
		{
			const uint64_t commandId = g_nextBridgeCommandId.fetch_add(1, std::memory_order_relaxed);
			if (!g_active->api->queueConsoleCommand(commandId,command.c_str()))
			{
				ReportStartupFailure("Could not queue the local T5 compatibility session.");
				return 1;
			}
		}
		Log("Queued local T5 Team Deathmatch: "+initialMap);
	}
	else if (!initialMap.empty())
		g_active->api->queueMap(initialMap.c_str(), FALSE);
	else if (wawFrontend)
		Log("Started directly in the World at War frontend runtime");
	else
		Log("Started in MP-hosted unified frontend without loading a map");
	PublishBridgeState();
	if (StartBridgeServer())
		Log("Local game-control pipe listening at " + Narrow(g_bridgePipeName));
	else
		Log("Could not start the local game-control pipe server");

	bool running = true;
	auto lastBridgePublish = std::chrono::steady_clock::now();
	while (running)
	{
		if (g_bridgeShutdownRequested.exchange(false, std::memory_order_acq_rel))
		{
			Log("Received MCP-owned background-session shutdown request");
			running = false;
			continue;
		}
		if (g_active && g_active->initialized)
		{
			DrainBridgeCommands();
			DrainBridgeCaptureRequests();
			g_active->api->frame();
			if (std::chrono::steady_clock::now() - lastBridgePublish >= std::chrono::milliseconds(100))
			{
				PublishBridgeState();
				lastBridgePublish = std::chrono::steady_clock::now();
			}
			if (g_menuAwaitingFirstFrame)
			{
				Log("Menu switch " + g_menuTransitionDirection + " dispatch-to-first-destination-frame=" +
					FormatMilliseconds(MillisecondsSince(g_menuTransitionStart)) + " ms");
				g_menuAwaitingFirstFrame = false;
			}
		}
		if (g_hasPendingSharedSettings)
		{
			g_sharedSettings = MergeSharedSettings(g_sharedSettings, g_pendingSharedSettings);
			SaveSharedSettings(homeRoot, g_sharedSettings);
			g_pendingSharedSettings.clear();
			g_hasPendingSharedSettings = false;
		}

		if (!g_hasPendingRequest)
			continue;

		HostRequest request = std::move(g_pending);
		g_pending = {};
		g_hasPendingRequest = false;

		if (request.request == KISAK_UNIFIED_REQUEST_EXIT)
		{
			Log("Received exit request");
			running = false;
			continue;
		}

		const bool menuRequest = request.request == KISAK_UNIFIED_REQUEST_OPEN_MENU;
		int destinationMode = request.mode;
		if (menuRequest)
		{
			if (destinationMode != KISAK_UNIFIED_MODE_SP && destinationMode != KISAK_UNIFIED_MODE_MP)
			{
				Log("Ignored invalid menu switch request");
				continue;
			}
		}
		else if (request.request != KISAK_UNIFIED_REQUEST_SWITCH ||
			!IsSupportedMap(request.mapName, &destinationMode) || destinationMode != request.mode)
		{
			Log("Ignored invalid runtime switch request");
			continue;
		}

		Runtime *destination = RuntimeForMode(destinationMode);
		if (!destination || !g_active)
			continue;

		if (destination == g_active)
		{
			if (menuRequest)
			{
				if (g_active->api->activateFrontend)
					g_active->api->activateFrontend(destinationMode);
				Log(std::string("Frontend request ") +
					(request.mode == KISAK_UNIFIED_MODE_SP ? "Singleplayer" : "Multiplayer") +
					" stayed on KisakCOD-MpRuntime.dll");
			}
			else
				g_active->api->queueMap(request.mapName.c_str(), request.devMap);
			continue;
		}

		Runtime *previous = g_active;
		const auto transitionStart = request.requestedAt;
		const auto parkStart = std::chrono::steady_clock::now();
		const BOOL frontendPreserved = previous->api->park(menuRequest ? TRUE : FALSE);
		const double parkMilliseconds = MillisecondsSince(parkStart);
		const auto inputDeactivateStart = std::chrono::steady_clock::now();
		previous->api->setInputActive(FALSE);
		const double inputDeactivateMilliseconds = MillisecondsSince(inputDeactivateStart);

		double initializeMilliseconds = 0.0;
		if (!destination->initialized)
		{
			const auto initializeStart = std::chrono::steady_clock::now();
			char sharedMode[64]{};
			BOOL sharedFullscreen = FALSE;
			previous->api->getDisplaySettings(sharedMode, sizeof(sharedMode), &sharedFullscreen);
			HWND sharedWindow = sharedFullscreen ? nullptr : previous->api->getWindow();
			const bool initialized = InitializeRuntime(*destination, destinationMode, basePath, homeRoot, exeDir,
				wawInstallPath, iw2InstallPath, false, sharedWindow, sharedMode, true, g_backgroundAutomation, renderResolution);
			initializeMilliseconds = MillisecondsSince(initializeStart);
			if (!initialized)
			{
				Log("Destination runtime failed; returning to previous mode");
				if (!menuRequest)
					previous->api->queueMap(previous->mode == KISAK_UNIFIED_MODE_SP ? "bog_a" : "mp_crash", FALSE);
				continue;
			}
		}
		else if (!destination->api)
		{
			Log("Destination runtime has no API");
			continue;
		}
		if (destination->api->applySharedSettings)
			destination->api->applySharedSettings(g_sharedSettings.c_str());
		LogSharedSettingsVerification(*destination, "destination runtime");

		const auto audioActivateStart = std::chrono::steady_clock::now();
		const bool destinationAudioReady = destination->api->setAudioActive &&
			destination->api->setAudioActive(TRUE);
		const double audioActivateMilliseconds = MillisecondsSince(audioActivateStart);
		if (!destinationAudioReady)
			Log("Could not initialize Miles audio for the destination runtime");
		const auto menuActivateStart = std::chrono::steady_clock::now();
		if (menuRequest && destination->api->activateFrontend)
			destination->api->activateFrontend(destinationMode);
		const double menuActivateMilliseconds = MillisecondsSince(menuActivateStart);

		const auto windowProcStart = std::chrono::steady_clock::now();
		if (!SetActiveWindowProcedure(*destination))
		{
			Log("Could not activate the destination runtime's window procedure");
			continue;
		}
		const double windowProcMilliseconds = MillisecondsSince(windowProcStart);
		const HWND previousWindow = previous->api->getWindow();
		const HWND destinationWindow = destination->api->getWindow();
		if (previousWindow != destinationWindow)
			previous->api->setVisible(FALSE);
		{
			std::lock_guard<std::mutex> lock(g_bridgeStateMutex);
			g_active = destination;
		}
		const auto showInputStart = std::chrono::steady_clock::now();
		g_active->api->setVisible(TRUE);
		g_active->api->setInputActive(TRUE);
		const double showInputMilliseconds = MillisecondsSince(showInputStart);
		const auto queueMapStart = std::chrono::steady_clock::now();
		if (!menuRequest)
			g_active->api->queueMap(request.mapName.c_str(), request.devMap);
		const double queueMapMilliseconds = MillisecondsSince(queueMapStart);

		const std::string destinationName = destinationMode == KISAK_UNIFIED_MODE_SP ? "SP" : "MP";
		if (menuRequest)
		{
			g_menuTransitionDirection =
				std::string(previous->mode == KISAK_UNIFIED_MODE_SP ? "SP" : "MP") + "->" + destinationName;
			g_menuTransitionStart = transitionStart;
			g_menuAwaitingFirstFrame = true;
			Log("Menu switch " + std::string(previous->mode == KISAK_UNIFIED_MODE_SP ? "SP" : "MP") + "->" +
				destinationName + " dispatch-to-visible=" + FormatMilliseconds(MillisecondsSince(transitionStart)) +
				" ms (park=" + FormatMilliseconds(parkMilliseconds) + " ms, input-off=" +
				FormatMilliseconds(inputDeactivateMilliseconds) + " ms, init=" +
				FormatMilliseconds(initializeMilliseconds) + " ms, audio-on=" +
				FormatMilliseconds(audioActivateMilliseconds) + " ms, menu=" +
				FormatMilliseconds(menuActivateMilliseconds) + " ms, wndproc=" +
				FormatMilliseconds(windowProcMilliseconds) + " ms, show-input=" +
				FormatMilliseconds(showInputMilliseconds) + " ms, map-queue=" +
				FormatMilliseconds(queueMapMilliseconds) + " ms, frontend-kept=" +
				(frontendPreserved ? "1" : "0") + ", window=" +
				std::to_string(reinterpret_cast<uintptr_t>(g_active->api->getWindow())) + ")");
		}
		else
		{
			Log(std::string("Switched active window to ") + destinationName + " " + request.mapName);
		}
	}

	StopBridgeServer();
	if (g_active && g_active->api)
		g_active->api->setVisible(FALSE);
	Log("Unified host stopped");
	return 0;
}
