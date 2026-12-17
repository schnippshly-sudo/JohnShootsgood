#pragma once

#include "unified_runtime_api.h"

BOOL Win_InitializeUnifiedRuntime(HINSTANCE hostInstance, const char *engineCommandLine);
void Win_SetUnifiedSharedWindow(HWND window);
HWND Win_GetUnifiedSharedWindow();
void Win_AdoptUnifiedWindow(HWND window);
BOOL UnifiedRuntime_ShouldReportAudioInitializationFailure();
BOOL UnifiedRuntime_ShouldInitializeAudioAtStartup();
BOOL UnifiedRuntime_IsWindowVisible();
BOOL UnifiedRuntime_IsBackgroundAutomation();
BOOL UnifiedRuntime_IsLocalDevelopmentSession();
void UnifiedRuntime_ReportStartupStage(const char *stage);
BOOL UnifiedRuntime_CaptureFrameIfRequested();
void UnifiedRuntime_CompleteFrameCapture(int32_t presentResult);
void UnifiedRuntime_RecordAudioDriverInitialization(BOOL initialized);
void UnifiedRuntime_RecordAudioCoreInitialization(BOOL initialized);
void __cdecl Unified_RuntimeRequestExit();
void __cdecl Unified_RuntimeReassertMapCommands();
void __cdecl Unified_RequestMenuSwitch(int mode);
