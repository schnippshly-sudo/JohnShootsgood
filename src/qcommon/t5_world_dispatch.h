#pragma once

#if defined(KISAK_MP) && defined(KISAK_UNIFIED_T5_PROVIDER)
struct trace_t;
bool JSG_T5IsGameplayWorld();
const void *JSG_T5GameplayWorldIdentity();

// Only the world model is dispatched here. Server and client callers retain
// their normal linked-entity filtering and collision passes.
bool JSG_T5TraceWorld(trace_t &result,const float *start,const float *end,
                      const float *mins,const float *maxs,unsigned model,int mask);
bool JSG_T5WorldPointContents(const float *point,unsigned model,int &contents);
#else
inline bool JSG_T5IsGameplayWorld() { return false; }
inline const void *JSG_T5GameplayWorldIdentity() { return nullptr; }
#endif
