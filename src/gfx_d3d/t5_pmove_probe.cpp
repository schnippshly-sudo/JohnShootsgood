#define NOMINMAX
#ifndef ARCH_x64
#define ARCH_x64
#endif
#define XBlock T5OatZoneBlock
#include <Game/T5/T5.h>
#undef XBlock
#include <universal/q_shared.h>
#include <universal/surfaceflags.h>
#include <qcommon/jsg_world_trace_scope.h>
#include <qcommon/cmd.h>
#include <qcommon/qcommon.h>
#include <game/game_public.h>
#include <game_mp/g_main_mp.h>
#include <game_mp/g_utils_mp.h>
#include <server/sv_world.h>
#include <xanim/xanim.h>
#include <cgame_mp/cg_local_mp.h>
#include <server_mp/server_mp.h>
#include <database/db_t5_oat_provider.h>
#include "t5_spatial_query.h"
#include "t5_gameplay_world.h"
#include "t5_gameplay_session.h"
#include "t5_entities.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <Windows.h>
#include <DbgHelp.h>
#pragma comment(lib, "dbghelp.lib")

#if defined(KISAK_MP) && defined(KISAK_UNIFIED_T5_PROVIDER)
namespace
{
    class ProbeBgsScope
    {
        bgs_t *previous_;
        bgs_t *context_;
        int client_;
        clientInfo_t saved_;
    public:
        ProbeBgsScope(bgs_t *context,int client)
            : previous_(bgs),context_(context),client_(client),saved_(context->clientinfo[client]) { bgs=context; }
        ~ProbeBgsScope() { context_->clientinfo[client_]=saved_; bgs=previous_; }
    };

    int RecordProbeException(EXCEPTION_POINTERS *exception, std::ofstream *progress)
    {
        if(exception->ExceptionRecord->ExceptionCode!=EXCEPTION_ACCESS_VIOLATION)
            return EXCEPTION_CONTINUE_SEARCH;
        HANDLE process=GetCurrentProcess();
        SymInitialize(process,nullptr,TRUE);
        CONTEXT context=*exception->ContextRecord;
        STACKFRAME64 frame{};
        frame.AddrPC.Offset=context.Rip; frame.AddrPC.Mode=AddrModeFlat;
        frame.AddrFrame.Offset=context.Rbp; frame.AddrFrame.Mode=AddrModeFlat;
        frame.AddrStack.Offset=context.Rsp; frame.AddrStack.Mode=AddrModeFlat;
        for(int i=0;i<24 && frame.AddrPC.Offset;++i)
        {
            alignas(SYMBOL_INFO) char buffer[sizeof(SYMBOL_INFO)+MAX_SYM_NAME]{};
            auto *symbol=reinterpret_cast<SYMBOL_INFO *>(buffer);
            symbol->SizeOfStruct=sizeof(SYMBOL_INFO); symbol->MaxNameLen=MAX_SYM_NAME;
            DWORD64 displacement=0;
            *progress<<"frame "<<i<<" 0x"<<std::hex<<frame.AddrPC.Offset;
            if(SymFromAddr(process,frame.AddrPC.Offset,&displacement,symbol))
                *progress<<" "<<symbol->Name<<" + 0x"<<displacement;
            *progress<<std::dec<<"\n"<<std::flush;
            if(!StackWalk64(IMAGE_FILE_MACHINE_AMD64,process,GetCurrentThread(),&frame,&context,
                            nullptr,SymFunctionTableAccess64,SymGetModuleBase64,nullptr)) break;
        }
        return EXCEPTION_EXECUTE_HANDLER;
    }

    bool ProbePmove(pmove_t *pm,std::ofstream *progress)
    {
        __try { Pmove(pm); return true; }
        __except(RecordProbeException(GetExceptionInformation(),progress)) { return false; }
    }

    struct QueryContext
    {
        const T5GameplayWorld *world;
        unsigned calls=0, hits=0, invalid=0;
    };

    void TraceNative(void *opaque,trace_t *out,const float *start,const float *mins,
                     const float *maxs,const float *end,int, int mask)
    {
        auto &ctx=*static_cast<QueryContext *>(opaque);
        ++ctx.calls;
        if(!ctx.world->Trace(*out,start,mins,maxs,end,mask)) { ++ctx.invalid; return; }
        if(out->hitType!=TRACE_HITTYPE_NONE) ++ctx.hits;
    }

    bool Spawn(const T5::MapEnts &ents,float *origin,float &yaw)
    {
        if(!ents.entityString || ents.numEntityChars<=0 || ents.numEntityChars>16000000) return false;
        T5Entities::Map map; std::string error;
        if(!T5Entities::Parse(std::string_view(ents.entityString,size_t(ents.numEntityChars)),map,error)) return false;
        for(const auto &def:map.definitions)
        {
            const auto *cls=def.Find("classname"),*pos=def.Find("origin");
            if(!cls || !pos) continue;
            bool player=*cls=="info_player_start" || *cls=="info_player_deathmatch" ||
                (cls->find("mp_")==0 && cls->size()>6 && cls->compare(cls->size()-6,6,"_spawn")==0 &&
                 cls->find("spectator")==std::string::npos);
            if(!player || !(std::istringstream(*pos)>>origin[0]>>origin[1]>>origin[2])) continue;
            yaw=0;
            if(const auto *angles=def.Find("angles"))
            {
                float pitch=0; std::istringstream a(*angles);
                if(!(a>>pitch>>yaw)) { a.clear(); a.str(*angles); a>>yaw; }
            }
            else if(const auto *angle=def.Find("angle")) std::istringstream(*angle)>>yaw;
            if(std::isfinite(origin[0]) && std::isfinite(origin[1]) && std::isfinite(origin[2]) && std::isfinite(yaw)) return true;
        }
        return false;
    }

    void SessionCollisionTest()
    {
        if(Cmd_Argc()!=2) { Com_Printf(CON_CHANNEL_SYSTEM,"Usage: jsg_t5_session_collision_test map\n"); return; }
        // This test temporarily binds the shared world dispatcher. Never run
        // it against a live game or a world already owned by a session.
        if((com_sv_running && com_sv_running->current.enabled) || T5GameplaySession::Active())
        { Com_PrintWarning(CON_CHANNEL_SYSTEM,"T5 session collision test requires an idle server.\n"); return; }
        Com_SyncThreads();
        const std::string map=Cmd_Argv(1);
        std::string error;
        if(!T5GameplaySession::Begin(map,error))
        { Com_PrintWarning(CON_CHANNEL_SYSTEM,"T5 session test: %s\n",error.c_str()); return; }
        struct EndSession { ~EndSession() { T5GameplaySession::End(); } } endSession;
        auto world=T5GameplaySession::Snapshot();
        const auto *ents=world->Entities().As<T5::MapEnts>();
        float origin[3]{},yaw=0;
        if(!ents || !Spawn(*ents,origin,yaw))
        { Com_PrintWarning(CON_CHANNEL_SYSTEM,"T5 session test: no authored spawn.\n"); return; }
        const float mins[3]={-15,-15,0},maxs[3]={15,15,70};
        const float zero[3]{};
        unsigned checks=0,failures=0;
        const MapEnts *gameplayEnts=world->GameplayEntities();
        ++checks;
        if(!gameplayEnts || gameplayEnts->numEntityChars!=ents->numEntityChars ||
           std::memcmp(gameplayEnts->entityString,ents->entityString,size_t(ents->numEntityChars))) ++failures;
        // Exercise the actual shared clipmap binding while the server is idle.
        // Compare leaf traversal against the original native node graph.
        {
            struct RestoreClipMap { clipMap_t saved=cm; ~RestoreClipMap() { cm=saved; } } restore;
            CM_LoadMapData_FastFile(world->Config().worldName.c_str());
            const auto *native=world->ClipAsset().As<T5::clipMap_t>();
            ++checks;
            if(!native || !cm.nodes || cm.numNodes!=native->numNodes || cm.numLeafs!=native->numLeafs ||
               cm.numSubModels!=native->numSubModels || cm.mapEnts!=gameplayEnts || cm.visibility) ++failures;
            else for(int sample=0;sample<4;++sample)
            {
                float point[3]={origin[0],origin[1],origin[2]+float(sample*16)};
                int node=0;
                unsigned steps=0;
                while(node>=0 && unsigned(node)<native->numNodes && steps++<=native->numNodes)
                {
                    const auto &n=native->nodes[node];
                    const auto &p=*n.plane;
                    const float distance=point[0]*p.normal.v[0]+point[1]*p.normal.v[1]+point[2]*p.normal.v[2]-p.dist;
                    node=n.children[distance>=0 ? 0 : 1];
                }
                const int expected=-1-node;
                ++checks;
                if(node>=0 || expected<0 || unsigned(expected)>=native->numLeafs ||
                   CM_PointLeafnum(point)!=expected || CM_LeafCluster(expected)!=native->leafs[expected].cluster) ++failures;
            }
        }
        for(int i=0;i<4;++i)
        {
            float start[3]={origin[0],origin[1],origin[2]+float(i*16)};
            float finish[3]={start[0],start[1],start[2]-128};
            for(int mask : {0, int(0xFFFFFFFFu)})
            {
                trace_t expected{},actual{};
                bool valid=world->Trace(expected,start,mins,maxs,finish,mask);
                CM_BoxTrace(&actual,start,finish,mins,maxs,0,mask);
                ++checks;
                if(!valid || actual.fraction!=expected.fraction || actual.startsolid!=expected.startsolid ||
                   actual.allsolid!=expected.allsolid || actual.contents!=expected.contents ||
                   actual.surfaceFlags!=expected.surfaceFlags) ++failures;
            }
            trace_t point{};
            bool valid=world->Trace(point,start,zero,zero,start,-1);
            int contents=CM_PointContents(start,0);
            ++checks;
            if(!valid || contents!=((point.startsolid || point.allsolid)?point.contents:0)) ++failures;
        }
        for(unsigned model=1;model<world->ModelCount() && model<=32;++model)
        {
            float lo[3]{},hi[3]{};
            if(!world->ModelBounds(model,lo,hi)) { ++failures; continue; }
            float start[3],end[3];
            for(int axis=0;axis<3;++axis) start[axis]=end[axis]=(lo[axis]+hi[axis])*0.5f;
            start[2]=hi[2]+32; end[2]=lo[2]-32;
            trace_t expected{},actual{};
            bool valid=world->Trace(expected,start,mins,maxs,end,-1,model);
            CM_BoxTrace(&actual,start,end,mins,maxs,model,-1);
            ++checks;
            if(!valid || actual.fraction!=expected.fraction || actual.startsolid!=expected.startsolid ||
               actual.allsolid!=expected.allsolid || actual.contents!=expected.contents)
            {
                if(model<=8) Com_Printf(CON_CHANNEL_SYSTEM,
                    "T5 model check %u valid=%d expected=(%.4f,%d,%d,0x%x) actual=(%.4f,%d,%d,0x%x)\n",
                    model,valid,expected.fraction,expected.startsolid,expected.allsolid,expected.contents,
                    actual.fraction,actual.startsolid,actual.allsolid,actual.contents);
                ++failures;
            }
        }
        std::string duplicateError;
        ++checks;
        if(T5GameplaySession::Begin(map,duplicateError)) ++failures;
        T5GameplaySession::End();
        ++checks;
        if(T5GameplaySession::Active() || !world) ++failures;
        Com_Printf(CON_CHANNEL_SYSTEM,"T5 session collision test %s: checks=%u failures=%u map=%s\n",
                   failures?"FAIL":"PASS",checks,failures,map.c_str());
    }

    void LinkedCollisionTest()
    {
        if(Cmd_Argc()!=2 || !SV_Loaded() || !g_entities[0].r.inuse || T5GameplaySession::Active())
        { Com_PrintWarning(CON_CHANNEL_SYSTEM,"Linked test requires an active local host and a map argument.\n"); return; }
        Com_SyncThreads();
        std::string error;
        if(!T5GameplaySession::Begin(Cmd_Argv(1),error))
        { Com_PrintWarning(CON_CHANNEL_SYSTEM,"Linked test: %s\n",error.c_str()); return; }
        struct EndSession { ~EndSession() { T5GameplaySession::End(); } } endSession;
        auto world=T5GameplaySession::Snapshot();
        float spawn[3]{},yaw=0;
        const auto *ents=world->Entities().As<T5::MapEnts>();
        if(!ents || !Spawn(*ents,spawn,yaw)) { Com_PrintWarning(CON_CHANNEL_SYSTEM,"No authored spawn.\n"); return; }
        gentity_s *fixture=G_Spawn();
        struct FreeFixture { gentity_s *ent; ~FreeFixture() { G_FreeEntity(ent); } } freeFixture{fixture};
        float center[3]={spawn[0],spawn[1],spawn[2]+64};
        G_SetOrigin(fixture,center);
        fixture->r.svFlags=1; // No client visibility is needed for this test fixture.
        fixture->r.contents=CONTENTS_PLAYER;
        for(int i=0;i<3;++i) { fixture->r.mins[i]=-8; fixture->r.maxs[i]=8; }
        SV_LinkEntity(fixture);
        float start[3]={spawn[0],spawn[1],spawn[2]+128},end[3]={spawn[0],spawn[1],spawn[2]-128};
        const float mins[3]={-2,-2,-2},maxs[3]={2,2,2};
        trace_t entity{},ignored{},native{},combined{};
        G_TraceCapsule(&entity,start,mins,maxs,end,ENTITYNUM_NONE,CONTENTS_PLAYER);
        G_TraceCapsule(&ignored,start,mins,maxs,end,fixture->s.number,CONTENTS_PLAYER);
        G_TraceCapsule(&native,start,mins,maxs,end,fixture->s.number,CONTENTS_SOLID);
        G_TraceCapsule(&combined,start,mins,maxs,end,ENTITYNUM_NONE,CONTENTS_PLAYER|CONTENTS_SOLID);
        int point=SV_PointContents(center,ENTITYNUM_NONE,CONTENTS_PLAYER);
        int pointIgnored=SV_PointContents(center,fixture->s.number,CONTENTS_PLAYER);
        bool pass=fixture->r.linked && entity.hitType==TRACE_HITTYPE_ENTITY && entity.hitId==fixture->s.number &&
            ignored.fraction==1 && native.fraction<1 && combined.hitId==fixture->s.number &&
            combined.fraction<=native.fraction && point==CONTENTS_PLAYER && pointIgnored==0;
        Com_Printf(CON_CHANNEL_SYSTEM,"T5 linked collision test %s: linked=%d entity=(%d,%.4f) ignored=%.4f world=%.4f combined=(%d,%.4f) point=%x ignoredPoint=%x\n",
            pass?"PASS":"FAIL",fixture->r.linked,entity.hitId,entity.fraction,ignored.fraction,native.fraction,
            combined.hitId,combined.fraction,point,pointIgnored);
    }

    void Probe()
    {
        if(Cmd_Argc()!=2) { Com_Printf(CON_CHANNEL_SYSTEM,"Usage: jsg_t5_pmove_probe map\n"); return; }
        if(!SV_Loaded() || !g_entities[0].r.inuse || !g_entities[0].client ||
           g_entities[0].client->sess.connected!=CON_CONNECTED)
        { Com_PrintWarning(CON_CHANNEL_SYSTEM,"T5 Pmove probe requires an active local gameplay player.\n"); return; }
        Com_SyncThreads();
        T5GameplayWorld world; std::string error;
        if(!world.Load(Cmd_Argv(1),error))
        { Com_PrintWarning(CON_CHANNEL_SYSTEM,"T5 probe: %s\n",error.c_str()); return; }
        const auto &config=world.Config();
        const auto *ents=world.Entities().As<T5::MapEnts>();
        float spawn[3]{},yaw=0;
        if(!ents || !Spawn(*ents,spawn,yaw))
        { Com_PrintWarning(CON_CHANNEL_SYSTEM,"T5 probe has no valid authored spawn.\n"); return; }
        const char *output=std::getenv("JSG_T5_WORLD_OUTPUT");
        auto dir=output && *output ? std::filesystem::path(output) : std::filesystem::temp_directory_path()/"JohnShootsgood"/"T5World";
        std::error_code ec; std::filesystem::create_directories(dir,ec);
        std::ofstream log(dir/("pmove_probe_"+config.mapName+".csv"),std::ios::trunc);
        if(!log) { Com_PrintWarning(CON_CHANNEL_SYSTEM,"T5 probe cannot open output.\n"); return; }
        std::ofstream progress(dir/("pmove_probe_"+config.mapName+".progress"),std::ios::trunc);
        progress<<"world prepared and output opened\n"<<std::flush;
        log<<std::setprecision(9)<<"handler,tick,command_time,x,y,z,vx,vy,vz,ground,flags,events,queries,hits,invalid\n";
        log<<std::flush;
        QueryContext ctx{&world};
        for(int handler=0;handler<2;++handler)
        {
            playerState_s ps=g_entities[0].client->ps;
            if(ps.clientNum<0 || ps.clientNum>=64) { progress<<"invalid client index\n"<<std::flush; return; }
            bgs_t *context=handler ? &level_bgs : &CG_GetLocalClientGlobals(0)->bgs;
            ProbeBgsScope bgsScope(context,ps.clientNum);
            ps.pm_type=PM_NORMAL; ps.pm_flags=0; ps.pm_time=0; ps.commandTime=0;
            // ClientThink_real supplies the movement speed immediately before Pmove.
            if(!g_speed || g_speed->current.integer<=0) { progress<<"invalid movement speed\n"<<std::flush; return; }
            ps.speed=g_speed->current.integer;
            ps.groundEntityNum=ENTITYNUM_NONE;
            std::copy_n(spawn,3,ps.origin);
            std::fill_n(ps.velocity,3,0.f);
            std::fill_n(ps.delta_angles,3,0.f);
            ps.eventSequence=ps.oldEventSequence=ps.entityEventSequence=0;
            pmove_t pm{}; pm.ps=&ps; pm.handler=uint8_t(handler); pm.tracemask=MASK_PLAYERSOLID;
            ctx.calls=ctx.hits=ctx.invalid=0;
            JsgWorldTrace::Scope scope(&ctx,TraceNative);
            progress<<"handler "<<handler<<" initialized\n"<<std::flush;
            for(int tick=1;tick<=250;++tick)
            {
                pm.cmd.serverTime=tick*8;
                pm.cmd.angles[1]=(int)(yaw * (65536.0f / 360.0f)) & 65535;
                pm.cmd.forwardmove=127;
                if(tick>=80 && tick<85) pm.cmd.buttons=BUTTON_JUMP;
                else if(tick>=150 && tick<200) pm.cmd.buttons=BUTTON_CROUCH;
                else pm.cmd.buttons=0;
                if(tick==1) progress<<"entering Pmove\n"<<std::flush;
                if(!ProbePmove(&pm,&progress)) { progress<<"Pmove access violation\n"<<std::flush; return; }
                if(tick==1) progress<<"returned from Pmove\n"<<std::flush;
                log<<handler<<','<<tick<<','<<ps.commandTime<<','<<ps.origin[0]<<','<<ps.origin[1]<<','<<ps.origin[2]<<','
                   <<ps.velocity[0]<<','<<ps.velocity[1]<<','<<ps.velocity[2]<<','<<ps.groundEntityNum<<','
                   <<ps.pm_flags<<','<<ps.eventSequence<<','<<ctx.calls<<','<<ctx.hits<<','<<ctx.invalid<<'\n';
                if(ctx.invalid) break;
            }
            log<<std::flush;
            progress<<"handler "<<handler<<" complete\n"<<std::flush;
        }
        log.close();
        Com_Printf(CON_CHANNEL_SYSTEM,"T5 shared Pmove probe completed for %s.\n",config.mapName.c_str());
    }
}
void JSG_T5PmoveProbeRegister()
{
    static cmd_function_s command{},sessionCommand{},linkedCommand{};
    Cmd_AddCommandInternal("jsg_t5_pmove_probe",Probe,&command);
    Cmd_AddCommandInternal("jsg_t5_session_collision_test",SessionCollisionTest,&sessionCommand);
    Cmd_AddCommandInternal("jsg_t5_linked_collision_test",LinkedCollisionTest,&linkedCommand);
}
#endif





