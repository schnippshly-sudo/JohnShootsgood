#pragma once

#include <Windows.h>
#include <cstdint>

enum KisakUnifiedMode : int
{
	KISAK_UNIFIED_MODE_SP = 1,
	KISAK_UNIFIED_MODE_MP = 2
};

enum KisakUnifiedHostRequest : int
{
	KISAK_UNIFIED_REQUEST_SWITCH = 1,
	KISAK_UNIFIED_REQUEST_EXIT = 2,
	KISAK_UNIFIED_REQUEST_OPEN_MENU = 3,
	KISAK_UNIFIED_REQUEST_SAVE_SHARED_SETTINGS = 4
};

using KisakUnifiedHostCallback = void(__cdecl *)(int request, int mode, const char *mapName, BOOL devMap);

struct KisakUnifiedRuntimeApi
{
	uint32_t abiVersion;
	int mode;
	BOOL(__cdecl *initialize)(HINSTANCE hostInstance, const char *engineCommandLine,
		KisakUnifiedHostCallback callback, HWND sharedWindow, BOOL initializeAudio);
	void(__cdecl *frame)();
	void(__cdecl *setVisible)(BOOL visible);
	BOOL(__cdecl *setAudioActive)(BOOL active);
	void(__cdecl *setInputActive)(BOOL active);
	void(__cdecl *queueMap)(const char *mapName, BOOL devMap);
	BOOL(__cdecl *park)(BOOL preserveFrontendIfSafe);
	void(__cdecl *activateMainMenu)();
	HWND(__cdecl *getWindow)();
	WNDPROC(__cdecl *getWindowProc)();
	void(__cdecl *getDisplaySettings)(char *modeName, uint32_t modeNameCapacity, BOOL *fullscreen);
	const char *(__cdecl *getSharedSettings)();
	void(__cdecl *applySharedSettings)(const char *settings);
};

extern "C" __declspec(dllexport) const KisakUnifiedRuntimeApi *__cdecl KisakUnifiedGetRuntimeApi();
