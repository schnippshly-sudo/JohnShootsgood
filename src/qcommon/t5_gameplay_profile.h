#pragma once
#include <qcommon/t5_world_dispatch.h>
#include <qcommon/qcommon.h>
#include <chrono>
#include <cstdlib>
#include <algorithm>

#if defined(KISAK_MP) && defined(KISAK_UNIFIED_T5_PROVIDER)
unsigned long long JSG_T5ThreadTraceCount();
// Scoped timing of the existing server frame and client movement functions.
template<int Tag> class T5GameplayProfileScope
{
    using Clock=std::chrono::steady_clock;
    struct Totals
    {
        Clock::time_point since=Clock::now();
        unsigned long long calls=0,traces=0;
        double totalMs=0,worstMs=0;
    };
    bool enabled=false;
    unsigned long long firstTrace=0;
    Clock::time_point begin;
public:
    T5GameplayProfileScope()
    {
        static const bool requested=std::getenv("JSG_T5_PROFILE_COLLISION")!=nullptr;
        enabled=requested && JSG_T5IsGameplayWorld();
        if(enabled) { firstTrace=JSG_T5ThreadTraceCount(); begin=Clock::now(); }
    }
    ~T5GameplayProfileScope()
    {
        if(!enabled) return;
        static thread_local Totals t;
        const auto now=Clock::now();
        const double ms=std::chrono::duration<double,std::milli>(now-begin).count();
        ++t.calls; t.traces+=JSG_T5ThreadTraceCount()-firstTrace;
        t.totalMs+=ms; t.worstMs=std::max(t.worstMs,ms);
        const double seconds=std::chrono::duration<double>(now-t.since).count();
        if(seconds>=2)
        {
            Com_Printf(CON_CHANNEL_SERVER,
                "T5 %s profile interval=%.3fs calls=%llu traces=%llu total=%.3fms worst=%.3fms.\n",
                Tag==0?"server-frame":"client-think",seconds,t.calls,t.traces,t.totalMs,t.worstMs);
            t=Totals{};
        }
    }
};
#else
template<int Tag> class T5GameplayProfileScope {};
#endif

