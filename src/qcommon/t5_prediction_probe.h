#pragma once

#include <qcommon/t5_world_dispatch.h>
#if defined(KISAK_MP) && defined(KISAK_UNIFIED_T5_PROVIDER)
#include <array>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <mutex>
#include <atomic>
#include <iomanip>
#include <limits>

namespace T5PredictionProbe
{
    inline const char *Path()
    {
        static const char *path=std::getenv("JSG_T5_PREDICTION_CSV");
        return path;
    }
    inline bool Enabled() { return Path() && *Path() && JSG_T5IsGameplayWorld(); }
    struct TraceDigest
    {
        bool active=false; unsigned count=0;
        uint64_t input=1469598103934665603ull,result=1469598103934665603ull;
    };
    inline thread_local TraceDigest digest;
    inline thread_local int caller=0;
    inline thread_local int commandTime=0;
    inline thread_local uint64_t passId=0;
    inline thread_local unsigned traceOrder=0;
    inline const char *PassPath() { static const char *p=std::getenv("JSG_T5_PREDICTION_PASSES"); return p; }
    template<class Hit>
    inline void NativeTrace(const float *start,const float *end,const float *lo,const float *hi,
                            unsigned mask,unsigned model,const Hit &hit)
    {
        static const char *path=std::getenv("JSG_T5_TRACE_CSV");
        if(!path || !*path || !caller) return;
        static std::mutex mutex;
        static unsigned long long count=0;
        std::lock_guard<std::mutex> lock(mutex);
        if(count>=200000) return;
        const bool first=count++==0;
        std::ofstream out(path,std::ios::app);
        out<<std::setprecision(std::numeric_limits<float>::max_digits10);
        if(first) out<<"caller,command_time,pass_id,trace_order,model,mask,start_x,start_y,start_z,end_x,end_y,end_z,min_x,min_y,min_z,max_x,max_y,max_z,fraction,nx,ny,nz,kind,index,surface,contents,startsolid,allsolid\n";
        out<<caller<<','<<commandTime<<','<<passId<<','<<traceOrder++<<','<<model<<','<<mask;
        for(const float *p:{start,end,lo,hi}) for(unsigned j=0;j<3;++j) out<<','<<p[j];
        out<<','<<hit.fraction<<','<<hit.normal.x<<','<<hit.normal.y<<','<<hit.normal.z<<','<<unsigned(hit.kind)
           <<','<<hit.index<<','<<hit.surface<<','<<hit.contents<<','<<hit.startSolid<<','<<hit.allSolid<<'\n';
    }
    inline void Mix(uint64_t &hash,const void *p,size_t n)
    {
        const auto *bytes=static_cast<const unsigned char*>(p);
        for(size_t i=0;i<n;++i) { hash^=bytes[i]; hash*=1099511628211ull; }
    }
    template<class Trace>
    inline void WorldTrace(const float *a,const float *b,const float *lo,const float *hi,unsigned model,int mask,const Trace &t)
    {
        if(!digest.active || !a || !b || !lo || !hi) return;
        ++digest.count;
        auto &i=digest.input,&r=digest.result;
        Mix(i,a,3*sizeof(float)); Mix(i,b,3*sizeof(float)); Mix(i,lo,3*sizeof(float)); Mix(i,hi,3*sizeof(float));
        Mix(i,&model,sizeof(model)); Mix(i,&mask,sizeof(mask)); Mix(r,&t.fraction,sizeof(t.fraction));
        Mix(r,t.normal,3*sizeof(float)); Mix(r,&t.startsolid,sizeof(t.startsolid));
        Mix(r,&t.allsolid,sizeof(t.allsolid)); Mix(r,&t.contents,sizeof(t.contents));
        Mix(r,&t.surfaceFlags,sizeof(t.surfaceFlags)); Mix(r,&t.hitId,sizeof(t.hitId));
    }
    struct Sample
    {
        bool present=false;
        int time=0,client=0,ground=0,stance=0,forward=0,right=0,buttons=0,command=0;
        std::array<float,3> origin{},velocity{};
        unsigned traces=0;
        uint64_t inputHash=0,resultHash=0;
        std::array<int,3> angles{};
        bool operator==(const Sample &o) const
        {
            return present==o.present && time==o.time && client==o.client && ground==o.ground &&
                stance==o.stance && forward==o.forward && right==o.right && buttons==o.buttons &&
                command==o.command && origin==o.origin && velocity==o.velocity && traces==o.traces &&
                inputHash==o.inputHash && resultHash==o.resultHash && angles==o.angles;
        }
    };
    struct Pair { Sample server,client,lastServer,lastClient; };
    struct Store
    {
        std::mutex mutex;
        std::array<Pair,2048> pairs{};
        const void *world=nullptr;
        int lastServerTime=-1;
    };
    inline Store &Data() { static Store s; return s; }
    inline float Difference(const std::array<float,3> &a,const std::array<float,3> &b)
    {
        float sum=0; for(unsigned i=0;i<3;++i) sum+=(a[i]-b[i])*(a[i]-b[i]);
        return std::sqrt(sum);
    }
    template<class State,class Command>
    inline void Record(bool server,const State &ps,const Command &cmd)
    {
        Sample s; s.present=true; s.time=ps.commandTime; s.client=ps.clientNum; s.ground=ps.groundEntityNum;
        s.stance=ps.viewHeightTarget; s.command=cmd.serverTime;
        s.forward=cmd.forwardmove; s.right=cmd.rightmove; s.buttons=cmd.buttons;
        std::copy_n(ps.origin,3,s.origin.begin()); std::copy_n(ps.velocity,3,s.velocity.begin());
        s.traces=digest.count; s.inputHash=digest.input; s.resultHash=digest.result;
        std::copy_n(cmd.angles,3,s.angles.begin());
        auto &store=Data(); std::lock_guard<std::mutex> lock(store.mutex);
        const void *world=JSG_T5GameplayWorldIdentity();
        if(store.world!=world || (server && store.lastServerTime>=0 && s.time<store.lastServerTime))
        {
            store.pairs={}; store.world=world; store.lastServerTime=-1;
        }
        if(server) store.lastServerTime=s.time;
        auto &p=store.pairs[(unsigned(s.time)*2654435761u+unsigned(s.client))%store.pairs.size()];
        if((p.server.present && (p.server.time!=s.time || p.server.client!=s.client)) ||
           (p.client.present && (p.client.time!=s.time || p.client.client!=s.client))) p={};
        (server?p.server:p.client)=s;
        if(!p.server.present || !p.client.present || (p.server==p.lastServer && p.client==p.lastClient)) return;
        const bool exists=std::ifstream(Path(),std::ios::binary).good();
        std::ofstream out(Path(),std::ios::app);
        if(!exists) out<<"command_time,client,server_cmd,client_cmd,server_forward,server_right,server_buttons,client_forward,client_right,client_buttons,position_delta,velocity_delta,ground_mismatch,stance_mismatch,world_trace_count_server,world_trace_count_client,world_trace_input_mismatch,server_x,server_y,server_z,client_x,client_y,client_z,server_vx,server_vy,server_vz,client_vx,client_vy,client_vz,server_ground,client_ground,server_stance,client_stance,world_trace_result_mismatch,server_angle0,server_angle1,server_angle2,client_angle0,client_angle1,client_angle2\n";
        const auto &a=p.server,&b=p.client;
        out<<a.time<<','<<a.client<<','<<a.command<<','<<b.command<<','<<a.forward<<','<<a.right<<','<<a.buttons<<','
           <<b.forward<<','<<b.right<<','<<b.buttons<<','<<Difference(a.origin,b.origin)<<','<<Difference(a.velocity,b.velocity)
           <<','<<(a.ground!=b.ground)<<','<<(a.stance!=b.stance)<<','<<a.traces<<','<<b.traces<<','
           <<(a.inputHash!=b.inputHash || a.traces!=b.traces);
        for(const auto &v:{a.origin,b.origin,a.velocity,b.velocity}) for(float x:v) out<<','<<x;
        out<<','<<a.ground<<','<<b.ground<<','<<a.stance<<','<<b.stance<<','
           <<(a.resultHash!=b.resultHash || a.traces!=b.traces);
        for(const auto &v:{a.angles,b.angles}) for(int x:v) out<<','<<x;
        out<<'\n';
        p.lastServer=a; p.lastClient=b;
    }
    class Scope
    {
        bool active,server,passes;
        int previous,previousTime;
        uint64_t previousPass,preHash=0,commandHash=0,moveHash=0;
        uint64_t motionHash=0,flagsHash=0;
        std::array<float,3> preOrigin{},preVelocity{};
        unsigned previousOrder;
        TraceDigest previousDigest;
        template<class State> static uint64_t StateHash(const State &s)
        {
            // Explicit movement fields avoid padding and unrelated HUD state.
            uint64_t h=1469598103934665603ull;
            auto add=[&](const auto &v) { Mix(h,&v,sizeof(v)); };
            add(s.commandTime); add(s.pm_type); add(s.pm_flags); add(s.pm_time);
            add(s.origin); add(s.velocity); add(s.oldVelocity); add(s.gravity); add(s.speed);
            add(s.delta_angles); add(s.groundEntityNum); add(s.vLadderVec); add(s.jumpTime);
            add(s.jumpOriginZ); add(s.viewHeightTarget); add(s.viewHeightCurrent); add(s.leanf);
            add(s.eFlags); add(s.movementDir); add(s.clientNum); add(s.stats); add(s.viewangles);
            return h;
        }
    public:
        explicit Scope(bool isServer,int time):active(Enabled()),server(isServer),passes(PassPath() && *PassPath()),
            previous(caller),previousTime(commandTime),previousPass(passId),previousOrder(traceOrder),previousDigest(digest)
        {
            static std::atomic<uint64_t> next{1};
            caller=server?1:2; commandTime=time; traceOrder=0;
            static const char *tracePath=std::getenv("JSG_T5_TRACE_CSV");
            passId=passes || active || (tracePath && *tracePath) ? next.fetch_add(1,std::memory_order_relaxed) : 0;
            if(active || passes) { digest={}; digest.active=true; }
        }
        template<class Move> void Begin(const Move &m)
        {
            if(!passes) return;
            preHash=StateHash(*m.ps);
            std::copy_n(m.ps->origin,3,preOrigin.begin());
            std::copy_n(m.ps->velocity,3,preVelocity.begin());
            motionHash=1469598103934665603ull;
            Mix(motionHash,m.ps->origin,sizeof(m.ps->origin));
            Mix(motionHash,m.ps->velocity,sizeof(m.ps->velocity));
            Mix(motionHash,m.ps->oldVelocity,sizeof(m.ps->oldVelocity));
            flagsHash=1469598103934665603ull;
            Mix(flagsHash,&m.ps->pm_type,sizeof(m.ps->pm_type));
            Mix(flagsHash,&m.ps->pm_flags,sizeof(m.ps->pm_flags));
            Mix(flagsHash,&m.ps->groundEntityNum,sizeof(m.ps->groundEntityNum));
            Mix(flagsHash,&m.ps->viewHeightTarget,sizeof(m.ps->viewHeightTarget));
            commandHash=1469598103934665603ull;
            auto add=[&](const auto &v) { Mix(commandHash,&v,sizeof(v)); };
            add(m.cmd.serverTime); add(m.cmd.buttons); add(m.cmd.angles); add(m.cmd.weapon);
            add(m.cmd.offHandIndex); add(m.cmd.forwardmove); add(m.cmd.rightmove);
            add(m.oldcmd.serverTime); add(m.oldcmd.buttons); add(m.oldcmd.angles);
            moveHash=1469598103934665603ull;
            // Bounds are Pmove outputs and may be uninitialized before the call.
            Mix(moveHash,&m.tracemask,sizeof(m.tracemask));
        }
        ~Scope() { digest=previousDigest; caller=previous; commandTime=previousTime; passId=previousPass; traceOrder=previousOrder; }
        template<class State,class Command> void Finish(const State &ps,const Command &cmd)
        {
            if(active) Record(server,ps,cmd);
            if(passes)
            {
                static std::mutex mutex;
                std::lock_guard<std::mutex> lock(mutex);
                const bool exists=std::ifstream(PassPath(),std::ios::binary).good();
                std::ofstream out(PassPath(),std::ios::app);
                if(!exists) out<<"pass_id,side,command_time,controller,pre_state_hash,command_hash,move_hash,post_state_hash,trace_count,trace_input_hash,trace_result_hash,pre_motion_hash,pre_flags_hash,pre_x,pre_y,pre_z,pre_vx,pre_vy,pre_vz\n";
                out<<std::setprecision(std::numeric_limits<float>::max_digits10);
                out<<passId<<','<<(server?"server":"client")<<','<<cmd.serverTime<<",IW3,"<<preHash<<','<<commandHash
                   <<','<<moveHash<<','<<StateHash(ps)<<','<<digest.count<<','<<digest.input<<','<<digest.result
                   <<','<<motionHash<<','<<flagsHash;
                for(float x:preOrigin) out<<','<<x;
                for(float x:preVelocity) out<<','<<x;
                out<<'\n';
            }
        }
    };
    inline void Correction(int time,float magnitude)
    {
        if(!Enabled()) return;
        std::lock_guard<std::mutex> lock(Data().mutex);
        const std::string path=std::string(Path())+".corrections.csv";
        const bool exists=std::ifstream(path,std::ios::binary).good();
        std::ofstream out(path,std::ios::app);
        if(!exists) out<<"command_time,magnitude\n";
        out<<time<<','<<magnitude<<'\n';
    }
}
#else
namespace T5PredictionProbe
{
    inline thread_local int caller=0;
    class Scope
    {
    public:
        explicit Scope(bool,int) {}
        template<class Move> void Begin(const Move &) {}
        template<class State,class Command> void Finish(const State &,const Command &) {}
    };
    inline void Correction(int,float) {}
}
#endif
