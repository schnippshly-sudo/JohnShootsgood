#include "unified_runtime_api.h"
#include "unified_shared_settings.h"
#include "../database/t4_retail_maps.h"

#include <shellapi.h>
#include <filesystem>
#include <fstream>
#include <cstdio>
#include <chrono>
#include <iomanip>
#include <map>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace fs = std::filesystem;

namespace
{
constexpr uint32_t kRuntimeAbiVersion = 6;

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

Runtime g_sp;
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
void Log(const std::string &message);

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
		commandLine += " +set " + name + " " + QuoteEngineValue(value);
	}
}

bool IsSupportedMap(const std::string &mapName, int *mode = nullptr)
{
	if (_stricmp(mapName.c_str(), "bog_a") == 0 || _stricmp(mapName.c_str(), "bog_b") == 0)
	{
		if (mode)
			*mode = KISAK_UNIFIED_MODE_SP;
		return true;
	}
	if (_stricmp(mapName.c_str(), "mp_crash") == 0)
	{
		if (mode)
			*mode = KISAK_UNIFIED_MODE_MP;
		return true;
	}
	const auto kind = T4ClassifyRetailMap(mapName);
	if (kind != T4RetailMapKind::Unknown)
	{
		if (mode)
			*mode = kind == T4RetailMapKind::Campaign ? KISAK_UNIFIED_MODE_SP : KISAK_UNIFIED_MODE_MP;
		return true;
	}
	return false;
}

void Log(const std::string &message)
{
	if (g_log)
	{
		g_log << message << "\n";
		g_log.flush();
	}
}

void __cdecl OnRuntimeRequest(int request, int mode, const char *mapName, BOOL devMap)
{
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
	return true;
}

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

bool ParseArguments(fs::path &basePath, fs::path &homeRoot, std::string &initialMap,
	bool &wawFrontend, fs::path &wawInstallPath, std::string &error)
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
	homeRoot = exeDir.parent_path().parent_path() / L"home";
	initialMap.clear();
	std::wstring requestedBase;
	std::wstring requestedHome;
	std::wstring requestedMap;
	std::wstring requestedWawPath;
	wawFrontend = false;

	for (int i = 1; i < argc; ++i)
	{
		const std::wstring arg = argv[i];
		if ((arg == L"--basepath" || arg == L"-basepath") && i + 1 < argc)
			requestedBase = argv[++i];
		else if ((arg == L"--homepath" || arg == L"-homepath") && i + 1 < argc)
			requestedHome = argv[++i];
		else if ((arg == L"--map" || arg == L"-map") && i + 1 < argc)
			requestedMap = argv[++i];
		else if (arg == L"-waw" || arg == L"--waw")
			wawFrontend = true;
		else if ((arg == L"--wawpath" || arg == L"-wawpath") && i + 1 < argc)
			requestedWawPath = argv[++i];
	}
	LocalFree(argv);

	if (!requestedHome.empty())
		homeRoot = fs::path(requestedHome);
	if (!requestedMap.empty())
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

	if (IsPathWithin(homeRoot, basePath) || IsPathWithin(homeRoot, wawInstallPath))
	{
		error = "The isolated runtime home must be outside both original game-content roots.";
		return false;
	}
	return true;
}

Runtime *RuntimeForMode(int mode)
{
	if (mode == KISAK_UNIFIED_MODE_SP)
		return &g_sp;
	if (mode == KISAK_UNIFIED_MODE_MP)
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

bool LoadRuntime(Runtime &runtime, int mode, const fs::path &exeDir)
{
	if (runtime.initialized)
		return true;

	const char *dllName = mode == KISAK_UNIFIED_MODE_SP ? "KisakCOD-SpRuntime.dll" : "KisakCOD-MpRuntime.dll";
	const fs::path dllPath = exeDir / dllName;
	runtime.module = LoadLibraryA(dllPath.string().c_str());
	if (!runtime.module)
	{
		Log("LoadLibrary failed for " + dllPath.string() + ", error=" + std::to_string(GetLastError()));
		return false;
	}

	using GetApiFn = const KisakUnifiedRuntimeApi *(__cdecl *)();
	auto getApi = reinterpret_cast<GetApiFn>(GetProcAddress(runtime.module, "KisakUnifiedGetRuntimeApi"));
	if (!getApi)
	{
		Log("KisakUnifiedGetRuntimeApi export is missing from " + dllPath.string());
		return false;
	}
	runtime.api = getApi();
	if (!runtime.api || runtime.api->abiVersion != kRuntimeAbiVersion || runtime.api->mode != mode)
	{
		Log("Runtime API version or mode mismatch in " + dllPath.string());
		return false;
	}
	runtime.mode = mode;
	return true;
}

bool InitializeRuntime(Runtime &runtime, int mode, const fs::path &basePath, const fs::path &homeRoot,
	const fs::path &exeDir, const fs::path &wawInstallPath, bool wawFrontend = false,
	HWND sharedWindow = nullptr, const std::string &sharedDisplayMode = {}, bool initializeAudio = true)
{
	const char *modeName = mode == KISAK_UNIFIED_MODE_SP ? "SP" : "MP";
	const auto totalStart = std::chrono::steady_clock::now();
	const auto loadStart = std::chrono::steady_clock::now();
	if (!LoadRuntime(runtime, mode, exeDir))
		return false;
	const double loadMilliseconds = MillisecondsSince(loadStart);

	const auto setupStart = std::chrono::steady_clock::now();
	const fs::path home = homeRoot / (mode == KISAK_UNIFIED_MODE_SP ? L"sp" : L"mp");
	std::error_code error;
	fs::create_directories(home, error);
	if (error)
	{
		Log("Could not create runtime home " + home.string() + ": " + error.message());
		return false;
	}

	std::string commandLine = "+set fs_cdpath \"\" +set fs_basepath " + QuoteEngineValue(basePath.string()) +
		" +set fs_homepath " + QuoteEngineValue(home.string());
	if (mode == KISAK_UNIFIED_MODE_MP)
		commandLine += " +set fs_game \"mods/iw3_bot_warfare_kisak\"";
	if (fs::is_directory(wawInstallPath))
		commandLine += " +set fs_wawpath " + QuoteEngineValue(wawInstallPath.string());
	if (mode == KISAK_UNIFIED_MODE_MP && wawFrontend)
		commandLine += " +set kisak_waw_frontend 1 +set logfile 2";
	AppendSharedSettings(commandLine);
	if (sharedWindow && !sharedDisplayMode.empty())
		commandLine += " +set r_fullscreen \"0\" +set r_mode " + QuoteEngineValue(sharedDisplayMode);
	const double setupMilliseconds = MillisecondsSince(setupStart);

	const auto engineStart = std::chrono::steady_clock::now();
	if (!runtime.api->initialize(GetModuleHandleA(nullptr), commandLine.c_str(), OnRuntimeRequest, sharedWindow,
		initializeAudio ? TRUE : FALSE))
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

void DestroyLoadedModules()
{
	// The game owns long-lived worker threads. Runtime DLLs stay loaded for the
	// process lifetime so those threads can never return into unmapped code.
}
}

int WINAPI WinMain(HINSTANCE, HINSTANCE, LPSTR, int)
{
	AllocConsole();
	SetConsoleTitleA("KisakCOD Unified");
	freopen("CONIN$", "r", stdin);
	freopen("CONOUT$", "w", stdout);
	freopen("CONOUT$", "w", stderr);

	const fs::path exeDir = ExecutableDirectory();
	fs::path basePath;
	fs::path homeRoot;
	fs::path wawInstallPath;
	std::string initialMap;
	std::string pathError;
	bool wawFrontend = false;
	if (exeDir.empty() || !ParseArguments(basePath, homeRoot, initialMap, wawFrontend, wawInstallPath, pathError))
	{
		MessageBoxA(nullptr,
			pathError.empty() ? "KisakCOD Unified could not resolve the configured game-content roots." : pathError.c_str(),
			"KisakCOD Unified", MB_OK | MB_ICONERROR);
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
		MessageBoxA(nullptr, "KisakCOD Unified could not prepare its isolated runtime folder.",
			"KisakCOD Unified", MB_OK | MB_ICONERROR);
		return 1;
	}

	g_log.open((homeRoot / L"unified_runtime.log").string(), std::ios::out | std::ios::app);
	Log(g_sharedSettings.empty()
		? "No shared settings were saved; runtime profile defaults will be used"
		: "Loaded unified shared settings from " + (homeRoot / L"shared_settings.cfg").string());
	Log("Install-path configuration: " + (exeDir / L"unified-install-paths.ini").string());
	Log("CoD4 game-content root: " + basePath.string());
	Log("World at War game-content root: " + wawInstallPath.string());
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
		MessageBoxA(nullptr, "The selected CoD4 root has no localization.txt file.",
			"KisakCOD Unified", MB_OK | MB_ICONERROR);
		return 1;
	}
	Log("CoD4 localization source: " + localizedSource.string());

	int initialMode = KISAK_UNIFIED_MODE_SP;
	if (wawFrontend)
		initialMode = KISAK_UNIFIED_MODE_MP;
	if (!initialMap.empty() && !IsSupportedMap(initialMap, &initialMode))
		return 1;
	Runtime *runtime = RuntimeForMode(initialMode);
	if (!runtime || !InitializeRuntime(*runtime, initialMode, basePath, homeRoot, exeDir,
		wawInstallPath, wawFrontend))
	{
		MessageBoxA(nullptr,
			"The selected KisakCOD runtime failed to start. See home\\unified_runtime.log for details.",
			"KisakCOD Unified", MB_OK | MB_ICONERROR);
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

	g_active = runtime;
	if (initialMap.empty() && !wawFrontend)
	{
		Runtime *menuPreload = RuntimeForMode(KISAK_UNIFIED_MODE_MP);
		char sharedMode[64]{};
		BOOL sharedFullscreen = FALSE;
		g_active->api->getDisplaySettings(sharedMode, sizeof(sharedMode), &sharedFullscreen);
		HWND sharedWindow = sharedFullscreen ? nullptr : g_active->api->getWindow();
		if (sharedFullscreen)
			Log("MP menu preload will use its own window because SP is configured fullscreen");

		const auto preloadStart = std::chrono::steady_clock::now();
		if (menuPreload && InitializeRuntime(*menuPreload, KISAK_UNIFIED_MODE_MP, basePath, homeRoot, exeDir,
			wawInstallPath, false, sharedWindow, sharedMode, false))
		{
			if (menuPreload->api->applySharedSettings)
				menuPreload->api->applySharedSettings(g_sharedSettings.c_str());
			LogSharedSettingsVerification(*menuPreload, "preloaded MP runtime");
			Log("Preloaded MP frontend in " + FormatMilliseconds(MillisecondsSince(preloadStart)) +
				" ms; shared-window=" + std::to_string(sharedWindow != nullptr));
		}
		else
		{
			Log("MP frontend preload failed; it will initialize on first use");
		}
	}
	if (!SetActiveWindowProcedure(*g_active))
		Log("Could not set the initial runtime window procedure");
	const auto initialAudioStart = std::chrono::steady_clock::now();
	const bool initialAudioReady = g_active->api->setAudioActive && g_active->api->setAudioActive(TRUE);
	Log(std::string("Initial ") + (initialMode == KISAK_UNIFIED_MODE_SP ? "SP" : "MP") +
		" audio activation=" + (initialAudioReady ? "ready" : "failed") + " in " +
		FormatMilliseconds(MillisecondsSince(initialAudioStart)) + " ms");
	if (!initialAudioReady)
		Log("Could not initialize Miles audio for the initial runtime");
	g_active->api->setVisible(TRUE);
	g_active->api->setInputActive(TRUE);
	if (!initialMap.empty())
		g_active->api->queueMap(initialMap.c_str(), FALSE);
	else if (wawFrontend)
		Log("Started directly in the World at War frontend runtime");
	else
		Log("Started in SP frontend without loading a map");

	bool running = true;
	while (running)
	{
		if (g_active && g_active->initialized)
		{
			g_active->api->frame();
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
			if (!menuRequest)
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
				wawInstallPath, false, sharedWindow, sharedMode, true);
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
		if (menuRequest && destination->api->activateMainMenu)
			destination->api->activateMainMenu();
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
		g_active = destination;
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

	if (g_active && g_active->api)
		g_active->api->setVisible(FALSE);
	Log("Unified host stopped");
	return 0;
}
