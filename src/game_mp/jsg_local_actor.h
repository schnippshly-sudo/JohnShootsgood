#pragma once

#if defined(KISAK_UNIFIED_T5_PROVIDER) && defined(KISAK_UNIFIED_RUNTIME)
// Local developer actors use the real player simulation without joining an
// unrelated MP game type's scripted team and class lifecycle.
extern bool g_jsgLocalActorConnecting;
extern bool g_jsgLocalActorSlots[MAX_CLIENTS];
#endif
