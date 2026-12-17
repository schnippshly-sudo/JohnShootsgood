#pragma once

#include <Windows.h>
#include <cstddef>
#include <cstdint>

inline constexpr uint32_t KISAK_UNIFIED_RUNTIME_ABI_VERSION = 14;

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
	KISAK_UNIFIED_REQUEST_SAVE_SHARED_SETTINGS = 4,
	KISAK_UNIFIED_REQUEST_STARTUP_STAGE = 5
};

using KisakUnifiedHostCallback = void(__cdecl *)(int request, int mode, const char *mapName, BOOL devMap);

struct KisakUnifiedRuntimeApi
{
	uint32_t abiVersion;
	int mode;
	BOOL(__cdecl *initialize)(HINSTANCE hostInstance, const char *engineCommandLine,
		KisakUnifiedHostCallback callback, HWND sharedWindow, BOOL initializeAudio, BOOL backgroundAutomation,
		BOOL localDevelopmentSession);
	void(__cdecl *frame)();
	void(__cdecl *setVisible)(BOOL visible);
	BOOL(__cdecl *setAudioActive)(BOOL active);
	void(__cdecl *setInputActive)(BOOL active);
	void(__cdecl *queueMap)(const char *mapName, BOOL devMap);
	BOOL(__cdecl *park)(BOOL preserveFrontendIfSafe);
	void(__cdecl *activateFrontend)(int mode);
	HWND(__cdecl *getWindow)();
	WNDPROC(__cdecl *getWindowProc)();
	void(__cdecl *getDisplaySettings)(char *modeName, uint32_t modeNameCapacity, BOOL *fullscreen);
	const char *(__cdecl *getSharedSettings)();
	void(__cdecl *applySharedSettings)(const char *settings);
	BOOL(__cdecl *queueConsoleCommand)(uint64_t commandId, const char *command);
	void(__cdecl *getRemoteState)(uint32_t *mode, uint32_t *frameNumber, uint64_t *lastCompletedCommandId,
		BOOL *serverRunning, BOOL *clientActive, BOOL *d3dDeviceAvailable, uint32_t *d3dDeviceType,
		char *mapName, uint32_t mapNameCapacity);
	void(__cdecl *getRemoteLogs)(uint64_t afterSequence, uint32_t lineLimit, uint64_t *nextSequence,
		BOOL *truncated, char *output, uint32_t outputCapacity);
	BOOL(__cdecl *requestFrameCapture)(uint64_t requestId);
	BOOL(__cdecl *getFrameCapture)(uint64_t requestId, uint8_t *pixels, uint32_t pixelCapacity,
		uint32_t *requiredBytes, uint32_t *width, uint32_t *height, uint32_t *frameNumber, BOOL *succeeded,
		BOOL *presentSucceeded, BOOL *frontBufferCaptured, int32_t *presentResult);
};

// The first two members are read before the function table is accepted.
static_assert(sizeof(BOOL) == 4);
static_assert(offsetof(KisakUnifiedRuntimeApi, abiVersion) == 0);
static_assert(offsetof(KisakUnifiedRuntimeApi, mode) == 4);
static_assert(offsetof(KisakUnifiedRuntimeApi, initialize) == 8);
static_assert(offsetof(KisakUnifiedRuntimeApi, getFrameCapture) == (sizeof(void *) == 8 ? 144 : 76));
static_assert(sizeof(KisakUnifiedRuntimeApi) == (sizeof(void *) == 8 ? 152 : 80));

#if defined(KISAK_UNIFIED_RUNTIME)
#define KISAK_UNIFIED_RUNTIME_EXPORT __declspec(dllexport)
#else
#define KISAK_UNIFIED_RUNTIME_EXPORT
#endif
extern "C" KISAK_UNIFIED_RUNTIME_EXPORT const KisakUnifiedRuntimeApi *__cdecl KisakUnifiedGetRuntimeApi();
#undef KISAK_UNIFIED_RUNTIME_EXPORT
