#pragma once

#if defined(KISAK_MP) && defined(KISAK_UNIFIED_T5_PROVIDER)
namespace JsgTraceOrigin
{
    struct Site { const char *file,*function; int line; };
    inline thread_local const Site *current=nullptr;
    class Scope
    {
        Site site;
        const Site *previous;
    public:
        Scope(const char *file,const char *function,int line):site{file,function,line},previous(current) { current=&site; }
        ~Scope() { current=previous; }
    };
}
#define JSG_TRACE_SITE(...) ([&](const char *function) -> decltype(auto) { JsgTraceOrigin::Scope site(__FILE__,function,__LINE__); return (__VA_ARGS__); }(__func__))
#else
#define JSG_TRACE_SITE(...) (__VA_ARGS__)
#endif
