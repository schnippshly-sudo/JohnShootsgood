#pragma once

#if defined(KISAK_MP) && defined(KISAK_UNIFIED_T5_PROVIDER)
struct trace_t;

// A scoped override for exercising a native world through the shared movement
// handlers. The caller owns the query and must keep it alive for the scope.
// It affects only the calling thread. Ordinary game traces retain their path.
namespace JsgWorldTrace
{
    using Function = void (*)(void *, trace_t *, const float *, const float *,
                              const float *, const float *, int, int);
    struct Binding { void *context; Function trace; };
    inline thread_local const Binding *current = nullptr;
    // The stock client shrinks decoded player bounds by one unit. T5 movement
    // uses the server's packed bounds when predicting against another player.
    inline thread_local bool exactPlayerBounds=false;
    class ExactPlayerBoundsScope
    {
        const bool previous;
    public:
        ExactPlayerBoundsScope() : previous(exactPlayerBounds) { exactPlayerBounds=true; }
        ~ExactPlayerBoundsScope() { exactPlayerBounds=previous; }
        ExactPlayerBoundsScope(const ExactPlayerBoundsScope&)=delete;
        ExactPlayerBoundsScope& operator=(const ExactPlayerBoundsScope&)=delete;
    };

    class Scope
    {
        const Binding binding;
        const Binding *previous;
    public:
        Scope(void *context, Function trace) : binding{context,trace}, previous(current)
        { current=&binding; }
        ~Scope() { current=previous; }
        Scope(const Scope&)=delete;
        Scope& operator=(const Scope&)=delete;
    };

    inline bool Try(trace_t *out,const float *start,const float *mins,const float *maxs,
                    const float *end,int pass,int mask)
    {
        if(!current || !current->trace) return false;
        current->trace(current->context,out,start,mins,maxs,end,pass,mask);
        return true;
    }
}
#endif
