#define NOMINMAX
#include "t5_world_runtime.h"
#include "t5_world_renderer.h"
#include "t5_native_draw.h"
#include "t5_player.h"
#include "t5_player_replay.h"
#include "t5_spatial_query.h"
#include "t5_entities.h"
#define XBlock T5OatZoneBlock
#include <Game/T5/T5.h>
#undef XBlock
#include <qcommon/cmd.h>
#include <qcommon/qcommon.h>
#include <windows.h>
#include <wincrypt.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <deque>
#include <fstream>
#include <mutex>
#include <regex>
#include <sstream>
#include <iomanip>

#if defined(KISAK_UNIFIED_T5_PROVIDER)
void JSG_T5PmoveProbeRegister();
namespace
{
    namespace fs=std::filesystem;
    using Clock=std::chrono::steady_clock;
    struct Event { std::string action; std::vector<std::string> args; };
    std::mutex mutex;
    std::deque<Event> events;
    std::unique_ptr<T5WorldRenderer> renderer;
    std::string install;
    std::optional<DBT5MapSessionConfig> sceneConfig;
    T5WorldCamera camera;
    bool active=false,frustum=true,reverse=false,opaqueOnly=false;
    bool sourceExposure=false,nativeExposure=false;
    float exposure=8;
    T5WorldFog fog;
    unsigned pairMode=0;
    bool firstFrame=false;
    fs::path capture;
    Clock::time_point lastFrame;
    unsigned profileRemaining=0;
    bool profileReady=false,havePresent=false;
    Clock::time_point limitBegin,presentBegin,lastPresent;
    double limitMs=0;
    std::ostringstream profileCsv;
    POINT mouse{}; bool mouseHeld=false;
    struct Preset { float x,y,z,yaw,pitch; };
    // Origins are native mp_nuked spawn locations, with a 60-unit eye offset.
    constexpr Preset nuketownPresets[]={{-990.3f,84.6f,40,25,0},{-1952.4f,534,36,0,0},
        {2070.6f,168.3f,32,175.8f,0},{1022,406,180,260,0},{-946,435.3f,180,347.4f,0}};
    std::vector<Preset> presets;
    struct Spawn { T5Player::V origin; float yaw,pitch; std::string classname,zoneName; size_t entityIndex=0; uint64_t zone=0; };
    std::vector<Spawn> playerSpawns;
    std::shared_ptr<const T5Entities::Map> entityDefinitions;
    std::unique_ptr<T5Entities::Registry> entityRegistry;
    T5Entities::Handle playerEntity;
    T5Player::State player;
    bool playing=false,playerStart=false,recording=false,replaying=false,replayDone=false,driving=false;
    unsigned spawnChoice=0;
    double accumulator=0;
    float inputYaw=0,inputPitch=0;
    size_t replayIndex=0;
    std::vector<T5Player::Command> replayCommands;
    std::ofstream commandLog,telemetry;
    std::ofstream comparison,performance,groundTrace,frameTrace;
    struct TraceMetrics
    {
        unsigned count=0,candidates=0,enumerated=0,surfaces=0,triangles=0,rejected=0,contacts=0,bspNodes=0,leafNodes=0,brushes=0,terrainNodes=0,terrainTriangles=0;
        double ms=0,staticMs=0,terrainMs=0,brushMs=0,candidateMs=0,reconstructionMs=0;
    };
    TraceMetrics traceMetrics;
    std::string replayHeader;
    std::vector<std::string> replayStates;
    void Record(const std::string &message);
    fs::path Output();
    std::string Csv(const std::string &value)
    {
        std::string out="\"";
        for(char c:value) { if(c=='\"') out+='\"'; out+=c; }
        return out+'\"';
    }
    bool LoadEntities(DBT5OatAssetProvider &provider,const DBT5MapSessionConfig &config,std::string &error)
    {
        DBT5ResolutionContext ctx; ctx.nameSpace=config.nameSpace;
        const auto zones=provider.ListZones(config.nameSpace);
        for(const auto &z:zones) ctx.allowedZoneIds.push_back(z.zoneId);
        DBT5AssetView view;
        if(!provider.Resolve(ctx,T5::ASSET_TYPE_MAP_ENTS,config.worldName,view,error)) return false;
        const auto *ents=view.As<T5::MapEnts>();
        if(!ents || !ents->entityString || ents->numEntityChars<=0 || ents->numEntityChars>16000000)
        { error="Invalid native map entity text"; return false; }
        auto data=std::make_shared<T5Entities::Map>(); data->name=config.mapName;
        for(const auto &z:zones) if(z.zoneId==view.handle.zoneId) { data->zone=z.zoneName; data->zoneHash=z.sha256; }
        fs::create_directories(Output());
        std::ofstream scriptAssets(Output()/("script_assets_"+config.mapName+".csv"),std::ios::trunc);
        if(scriptAssets)
        {
            scriptAssets<<"map,zone,zone_sha256,type,name,reference_only\n";
            for(const auto &z:zones) for(const auto &a:provider.EnumerateAssets(z.zoneId))
            {
                auto name=a.rawName;
                std::transform(name.begin(),name.end(),name.begin(),[](unsigned char c){return char(std::tolower(c));});
                if(name.find(".gsc")==std::string::npos && name.find(".csc")==std::string::npos &&
                   name.find("scripts/")==std::string::npos && name.find("scripts\\")==std::string::npos) continue;
                scriptAssets<<Csv(config.mapName)<<','<<Csv(z.zoneName)<<','<<z.sha256<<','
                            <<Csv(DBT5OatAssetProvider::AssetTypeName(a.identity.generationAssetType))<<','<<Csv(a.rawName)<<','<<a.referenceOnly<<'\n';
            }
        }
        if(!T5Entities::Parse(std::string_view(ents->entityString,size_t(ents->numEntityChars)),*data,error)) return false;
        auto registry=std::make_unique<T5Entities::Registry>(data);
        for(size_t i=0;i<data->definitions.size();++i)
            if(!registry->Allocate(i).session) { error="Entity registry allocation failed"; return false; }
        fs::create_directories(Output());
        std::ofstream out(Output()/("entities_"+config.mapName+".csv"),std::ios::trunc);
        if(!out) { error="Could not write entity inventory"; return false; }
        out<<"generation,map,zone,zone_sha256,entity_index,stable_identity,classification,field_index,key,value\n";
        for(const auto &e:data->definitions)
        {
            auto *cls=e.Find("classname");
            const auto classification=T5Entities::ClassificationName(T5Entities::Classify(cls?*cls:""));
            if(e.fields.empty())
                out<<"T5,"<<Csv(data->name)<<','<<Csv(data->zone)<<','<<data->zoneHash<<','<<e.index<<','
                   <<Csv("T5/"+data->name+"/"+data->zoneHash+"/"+std::to_string(e.index))<<','<<classification<<",,,\n";
            for(size_t i=0;i<e.fields.size();++i)
                out<<"T5,"<<Csv(data->name)<<','<<Csv(data->zone)<<','<<data->zoneHash<<','<<e.index<<','
                   <<Csv("T5/"+data->name+"/"+data->zoneHash+"/"+std::to_string(e.index))<<','<<classification<<','
                   <<i<<','<<Csv(e.fields[i].key)<<','<<Csv(e.fields[i].value)<<'\n';
        }
        if(!out) { error="Entity inventory write failed"; return false; }
        entityDefinitions=std::move(data); entityRegistry=std::move(registry);
        Record("Entity registry map="+config.mapName+" definitions="+std::to_string(entityRegistry->Size()));
        return true;
    }
    std::string RuntimeHash()
    {
        static const std::string hash=[]() -> std::string
        {
            HMODULE module=nullptr; wchar_t path[32768]{};
            if(!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                   reinterpret_cast<LPCWSTR>(&RuntimeHash),&module) ||
               !GetModuleFileNameW(module,path,32768)) return {};
            std::ifstream in(fs::path(path),std::ios::binary);
            HCRYPTPROV provider=0; HCRYPTHASH h=0;
            if(!in || !CryptAcquireContextW(&provider,nullptr,nullptr,PROV_RSA_AES,CRYPT_VERIFYCONTEXT)) return {};
            bool ok=CryptCreateHash(provider,CALG_SHA_256,0,0,&h)!=FALSE;
            std::array<BYTE,65536> buf{};
            while(ok && in)
            {
                in.read(reinterpret_cast<char*>(buf.data()),buf.size());
                if(in.gcount()) ok=CryptHashData(h,buf.data(),DWORD(in.gcount()),0)!=FALSE;
            }
            ok=ok && in.eof();
            std::array<BYTE,32> bytes{}; DWORD size=DWORD(bytes.size());
            if(ok) ok=CryptGetHashParam(h,HP_HASHVAL,bytes.data(),&size,0)!=FALSE && size==bytes.size();
            if(h) CryptDestroyHash(h);
            CryptReleaseContext(provider,0);
            if(!ok) return {};
            std::ostringstream out; out<<std::hex<<std::setfill('0');
            for(auto b:bytes) out<<std::setw(2)<<unsigned(b);
            return out.str();
        }();
        return hash;
    }
    std::string ReplayIdentity()
    {
        if(!sceneConfig || RuntimeHash().empty() || spawnChoice>=playerSpawns.size()) return {};
        const auto &sp=playerSpawns[spawnChoice];
        auto zones=DB_T5OatProvider().ListZones(sceneConfig->nameSpace);
        std::sort(zones.begin(),zones.end(),[](const auto &a,const auto &b){return a.zoneName<b.zoneName;});
        std::ostringstream out;
        out<<"JSG_T5_REPLAY 2\nmap "<<sceneConfig->mapName<<"\nbinary "<<RuntimeHash()
           <<"\nconfig tick="<<T5Player::TickMs<<" mask="<<T5Player::ContentsMask<<" speed="<<player.speed
           <<" gravity="<<player.gravity<<"\nspawn "<<spawnChoice<<" "<<sp.entityIndex<<" "<<sp.classname<<" "<<sp.zoneName<<"\n";
        for(const auto &z:zones) out<<"zone "<<z.zoneName<<" "<<z.sha256<<"\n";
        out<<"state "<<T5Player::StateText(player)<<"\ncommands\n";
        return out.str();
    }
    bool PlayerSpawns(DBT5OatAssetProvider &provider,const DBT5MapSessionConfig &config,std::string &error)
    {
        playerSpawns.clear();
        DBT5ResolutionContext ctx; ctx.nameSpace=config.nameSpace;
        for(const auto &z:provider.ListZones(config.nameSpace)) ctx.allowedZoneIds.push_back(z.zoneId);
        DBT5AssetView view;
        if(!provider.Resolve(ctx,T5::ASSET_TYPE_MAP_ENTS,config.worldName,view,error)) return false;
        auto *ents=view.As<T5::MapEnts>();
        if(!ents || !ents->entityString || ents->numEntityChars<=0 || ents->numEntityChars>16000000) return false;
        std::string contents(ents->entityString,ents->numEntityChars);
        const std::regex block(R"(\{[^{}]*\})"),field("\"([^\"]+)\"[\\s]*\"([^\"]*)\"");
        size_t entityIndex=0;
        for(std::sregex_iterator it(contents.begin(),contents.end(),block),end;it!=end;++it,++entityIndex)
        {
            std::string part=it->str(),cls,origin,angles;
            for(std::sregex_iterator f(part.begin(),part.end(),field),fe;f!=fe;++f)
            {
                if((*f)[1]=="classname") cls=(*f)[2];
                if((*f)[1]=="origin") origin=(*f)[2];
                if((*f)[1]=="angles" || (*f)[1]=="angle") angles=(*f)[2];
            }
            bool mp=cls.size()>9 && cls.compare(0,3,"mp_")==0 &&
                cls.compare(cls.size()-6,6,"_spawn")==0 && cls.find("spectator")==std::string::npos;
            if(!mp && cls!="info_player_start" && cls!="info_player_deathmatch") continue;
            Spawn sp{}; sp.classname=cls; sp.entityIndex=entityIndex; sp.zone=view.handle.zoneId;
            for(const auto &zone:provider.ListZones(config.nameSpace))
                if(zone.zoneId==sp.zone) sp.zoneName=zone.zoneName;
            if(!(std::istringstream(origin)>>sp.origin.x>>sp.origin.y>>sp.origin.z)) continue;
            std::istringstream a(angles);
            if(!(a>>sp.pitch>>sp.yaw)) { sp.pitch=0; a.clear(); a.str(angles); a>>sp.yaw; }
            if(std::isfinite(sp.origin.x)&&std::isfinite(sp.origin.y)&&std::isfinite(sp.origin.z)&&
               std::isfinite(sp.yaw)&&std::isfinite(sp.pitch)) playerSpawns.push_back(sp);
        }
        return true;
    }
    void StopPlayer()
    {
        if(entityRegistry && playerEntity.session) entityRegistry->Remove(playerEntity);
        playerEntity={};
        playing=playerStart=recording=replaying=replayDone=driving=false; accumulator=0; replayIndex=0;
        replayCommands.clear(); replayStates.clear(); replayHeader.clear();
        commandLog.close(); telemetry.close(); comparison.close(); performance.close(); groundTrace.close(); frameTrace.close(); mouseHeld=false;
    }
    T5Player::Trace PlayerTrace(const T5SpatialQuery *spatial)
    {
        return [spatial](T5Player::V a,T5Player::V b,T5Player::V mins,T5Player::V maxs,unsigned mask,T5Sweep::Hit &hit)
        {
            float av[]={a.x,a.y,a.z},bv[]={b.x,b.y,b.z},lo[]={mins.x,mins.y,mins.z},hi[]={maxs.x,maxs.y,maxs.z};
            T5SpatialQuery::SweepStats stats;
            bool valid=spatial && spatial->Sweep(av,bv,lo,hi,mask,hit,&stats);
            ++traceMetrics.count; traceMetrics.candidates+=stats.staticCandidates;
            traceMetrics.ms+=stats.totalMs; traceMetrics.staticMs+=stats.staticMs;
            traceMetrics.enumerated+=stats.staticEnumerated; traceMetrics.surfaces+=stats.staticSurfaces;
            traceMetrics.triangles+=stats.staticTriangles; traceMetrics.rejected+=stats.staticRejected;
            traceMetrics.contacts+=stats.staticContacts; traceMetrics.bspNodes+=stats.bspNodes;
            traceMetrics.leafNodes+=stats.leafNodes; traceMetrics.brushes+=stats.brushes;
            traceMetrics.terrainNodes+=stats.terrainNodes; traceMetrics.terrainTriangles+=stats.terrainTriangles;
            traceMetrics.terrainMs+=stats.terrainMs; traceMetrics.brushMs+=stats.brushMs;
            traceMetrics.candidateMs+=stats.staticCandidateMs; traceMetrics.reconstructionMs+=stats.reconstructionMs;
            return valid;
        };
    }
    bool StartPlayer(const T5SpatialQuery *spatial)
    {
        if(!spatial || playerSpawns.empty()) { Record("Player start blocked by missing clipmap or authored spawn"); return false; }
        auto trace=PlayerTrace(spatial);
        std::ofstream audit(Output()/"spawn_audit.csv",std::ios::app);
        if(audit.tellp()==0) audit<<"map,candidate,entity,class,zone,x,y,z,yaw,pitch,mask,clear_valid,startsolid,allsolid,ground_valid,ground_fraction,nx,ny,nz,contents,surface,reason\n";
        if(replaying && spawnChoice>=playerSpawns.size()) return false;
        for(size_t n=0;n<(replaying?1:playerSpawns.size());++n)
        {
            size_t i=(spawnChoice+n)%playerSpawns.size(); const auto &sp=playerSpawns[i];
            T5Sweep::Hit clear,ground;
            T5Player::V lo{-15,-15,0},hi{15,15,70},origin=sp.origin;
            bool valid=trace(origin,origin,lo,hi,T5Player::ContentsMask,clear);
            bool gv=false;
            const char *reason="clearance_query_invalid";
            if(valid)
            {
                reason="penetrating";
                if(!clear.startSolid && !clear.allSolid)
                {
                    // Only a downward sweep can adjust an authored origin.
                    auto end=origin-T5Player::V{0,0,64};
                    gv=trace(origin,end,lo,hi,T5Player::ContentsMask,ground);
                    reason=!gv?"ground_query_invalid":ground.fraction>=1?"no_ground_within_64":
                        ground.normal.z<0.7f?"non_walkable_ground":"accepted";
                    if(gv && ground.fraction<1 && ground.normal.z>=0.7f && !ground.allSolid)
                    {
                        origin=origin+(end-origin)*ground.fraction;
                        if(!T5Player::Initialize(player,origin,sp.yaw,sp.pitch,trace) || !player.walking)
                            reason="resolved_origin_invalid";
                    }
                    else if(std::string(reason)=="accepted") reason="ground_startsolid";
                }
            }
            audit<<sceneConfig->mapName<<','<<i<<','<<sp.entityIndex<<','<<sp.classname<<','<<sp.zoneName<<','
                 <<sp.origin.x<<','<<sp.origin.y<<','<<sp.origin.z<<','<<sp.yaw<<','<<sp.pitch<<','
                 <<T5Player::ContentsMask<<','<<valid<<','<<clear.startSolid<<','<<clear.allSolid<<','
                 <<gv<<','<<ground.fraction<<','<<ground.normal.x<<','<<ground.normal.y<<','<<ground.normal.z<<','
                 <<ground.contents<<','<<ground.surface<<','<<reason<<'\n';
            if(std::string(reason)!="accepted") continue;
            spawnChoice=unsigned(i); inputYaw=sp.yaw; inputPitch=sp.pitch;
            if(entityRegistry)
            {
                if(playerEntity.session) entityRegistry->Remove(playerEntity);
                playerEntity=entityRegistry->Allocate(sp.entityIndex);
                if(!playerEntity.session) { Record("Player entity adapter allocation failed"); return false; }
            }
            accumulator=0; playing=true; playerStart=false; lastFrame=Clock::now();
            if(recording)
            {
                auto identity=ReplayIdentity();
                if(identity.empty()) { playing=false; return false; }
                commandLog<<identity;
            }
            if(replaying && (replayHeader.empty() || ReplayIdentity()!=replayHeader))
            { Record("Replay identity or initial state mismatch"); playing=false; return false; }
            Record("Player spawned "+sp.classname+" index="+std::to_string(i)); return true;
        }
        Record("Player start blocked by solid or unsupported spawn"); return false;
    }
    bool ReadReplay(const std::string &path)
    {
        std::ifstream f(path); std::string line; std::vector<T5Player::Command> list;
        if(!std::getline(f,line) || line!="JSG_T5_REPLAY 2") return false;
        std::ostringstream header; header<<line<<'\n'; bool commands=false,haveSpawn=false;
        while(std::getline(f,line))
        {
            header<<line<<'\n';
            if(line=="commands") { commands=true; break; }
            if(line.compare(0,6,"spawn ")==0)
            {
                std::istringstream in(line.substr(6)); size_t index;
                if(!(in>>index) || index>=playerSpawns.size()) return false;
                spawnChoice=unsigned(index); haveSpawn=true;
            }
        }
        if(!commands || !haveSpawn) return false;
        std::vector<std::string> states;
        while(std::getline(f,line))
        {
            auto split=line.find('|');
            if(split==std::string::npos || split+1==line.size()) return false;
            states.push_back(line.substr(split+1)); line.resize(split);
            std::replace(line.begin(),line.end(),',',' '); std::istringstream in(line);
            int time,y,p,fw,rt,j,c; std::string extra;
            if(!(in>>time>>y>>p>>fw>>rt>>j>>c) || in>>extra || time!=int(list.size()+1)*T5Player::TickMs ||
               y<0 || y>65535 || p<0 || p>65535 || std::abs(fw)>127 || std::abs(rt)>127 ||
               (j!=0 && j!=1) || (c!=0 && c!=1) || list.size()>=1000000) return false;
            list.push_back({time,uint16_t(y),uint16_t(p),int8_t(fw),int8_t(rt),j!=0,c!=0});
        }
        if(list.empty()) return false;
        replayHeader=header.str(); replayStates=std::move(states);
        replayCommands=std::move(list); replayIndex=0; return true;
    }
    bool PlayerFrame(const T5SpatialQuery *spatial,double elapsed)
    {
        auto trace=PlayerTrace(spatial);
        HWND fg=GetForegroundWindow(); DWORD pid=0; if(fg) GetWindowThreadProcessId(fg,&pid);
        auto key=[](int k){return (GetAsyncKeyState(k)&0x8000)!=0;};
        if(replayDone || (!replaying && !driving && pid!=GetCurrentProcessId())) { accumulator=0; mouseHeld=false; return true; }
        if(!replaying && !driving)
        {
            POINT pos{}; GetCursorPos(&pos); bool held=key(VK_RBUTTON);
            if(held && mouseHeld)
            {
                inputYaw+=(pos.x-mouse.x)*0.15f;
                inputPitch=std::clamp(inputPitch+(pos.y-mouse.y)*0.15f,-89.f,89.f);
                SetCursorPos(mouse.x,mouse.y);
            }
            if(!held || !mouseHeld) mouse=pos;
            mouseHeld=held;
        }
        accumulator+=std::clamp(elapsed,0.0,0.25);
        while(accumulator>=T5Player::TickMs/1000.0)
        {
            accumulator-=T5Player::TickMs/1000.0;
            T5Player::Command cmd;
            if(replaying)
            {
                if(replayIndex>=replayCommands.size())
                { replayDone=true; accumulator=0; comparison.close(); Record("Player replay completed"); break; }
                cmd=replayCommands[replayIndex++];
            }
            else if(driving)
            {
                int t=player.commandTime;
                cmd.time=t+T5Player::TickMs;
                float yaw=inputYaw;
                if(t>=1600 && t<3200) yaw+=float(t-1600)*0.04f;
                if(t>=3200) yaw+=64;
                if(t>=5000 && t<6600) yaw-=float(t-5000)*0.06f;
                if(t>=6600) yaw-=96;
                cmd.yaw=T5Player::AngleToShort(yaw); cmd.pitch=T5Player::AngleToShort(inputPitch);
                cmd.forward=(t<1600 || (t>=3200 && t<5000) || t>=6600)?127:0;
                cmd.right=(t>=1600 && t<3200)?127:0;
                cmd.jump=(t>=3600 && t<3640) || (t>=7600 && t<7640);
                cmd.crouch=t>=6800 && t<7400;
            }
            else
            {
                cmd.time=player.commandTime+T5Player::TickMs;
                cmd.yaw=T5Player::AngleToShort(inputYaw); cmd.pitch=T5Player::AngleToShort(inputPitch);
                cmd.forward=int8_t(127*(int(key('W'))-int(key('S'))));
                cmd.right=int8_t(127*(int(key('D'))-int(key('A'))));
                cmd.jump=key(VK_SPACE); cmd.crouch=key(VK_CONTROL);
            }
            traceMetrics={}; auto begin=Clock::now();
            T5Player::Observer observer;
            if(groundTrace)
                observer=[](const T5Player::Probe &p)
                {
                    groundTrace<<std::setprecision(9)<<p.before.commandTime<<','<<p.stage<<','<<p.valid<<','
                      <<p.before.walking<<','<<p.after.walking<<','<<p.before.origin.x<<','<<p.before.origin.y<<','<<p.before.origin.z<<','
                      <<p.after.origin.z<<','<<p.before.velocity.x<<','<<p.before.velocity.y<<','<<p.before.velocity.z<<','
                      <<p.hit.fraction<<','<<p.hit.normal.x<<','<<p.hit.normal.y<<','<<p.hit.normal.z<<','
                      <<p.start.z-p.end.z<<','<<int(p.hit.kind)<<','<<p.hit.index<<','<<p.hit.surface<<','<<p.hit.contents<<','
                      <<p.hit.startSolid<<','<<p.hit.allSolid<<','<<p.before.pmFlags<<','<<p.after.pmFlags<<','
                      <<int(p.after.lastEvent)<<','<<p.after.eventSequence<<'\n';
                };
            if(!T5Player::Step(player,cmd,trace,observer)) return false;
            double simMs=std::chrono::duration<double,std::milli>(Clock::now()-begin).count();
            if(recording && performance)
                performance<<cmd.time<<','<<simMs<<','<<traceMetrics.count<<','<<traceMetrics.ms<<','
                           <<traceMetrics.staticMs<<','<<traceMetrics.candidates<<','<<traceMetrics.terrainMs<<','
                           <<traceMetrics.brushMs<<','<<traceMetrics.candidateMs<<','<<traceMetrics.reconstructionMs<<','
                           <<traceMetrics.bspNodes<<','<<traceMetrics.leafNodes<<','<<traceMetrics.brushes<<','
                           <<traceMetrics.terrainNodes<<','<<traceMetrics.terrainTriangles<<','<<traceMetrics.enumerated<<','
                           <<traceMetrics.surfaces<<','<<traceMetrics.triangles<<','<<traceMetrics.rejected<<','<<traceMetrics.contacts<<'\n';
            auto stateText=T5Player::StateText(player);
            if(recording && commandLog)
                commandLog<<T5Player::CommandText(cmd)<<'|'<<stateText<<'\n';
            if(replaying)
            {
                bool match=replayIndex<=replayStates.size() && stateText==replayStates[replayIndex-1];
                if(comparison) comparison<<cmd.time<<','<<match<<",\""<<stateText<<"\",\""
                                         <<(replayIndex<=replayStates.size()?replayStates[replayIndex-1]:"missing")<<"\"\n";
                if(!match) { replayDone=true; comparison.close(); Record("Player replay mismatch at "+std::to_string(cmd.time)); break; }
            }
            if(recording && telemetry)
                telemetry<<player.commandTime<<','<<player.origin.x<<','<<player.origin.y<<','<<player.origin.z<<','
                         <<player.velocity.x<<','<<player.velocity.y<<','<<player.velocity.z<<','<<player.walking<<','
                         <<player.pmFlags<<','<<int(player.lastEvent)<<','<<player.eventSequence<<','<<player.groundEntity<<'\n';
            if(driving && cmd.time>=10000)
            {
                driving=recording=false; replayDone=true; commandLog.close(); telemetry.close(); performance.close(); groundTrace.close(); frameTrace.close();
                Record("Diagnostic command drive completed"); break;
            }
        }
        camera.position[0]=player.origin.x; camera.position[1]=player.origin.y;
        camera.position[2]=player.origin.z+player.viewHeight; camera.yaw=player.yaw; camera.pitch=player.pitch;
        return true;
    }
    bool ScenePresets(DBT5OatAssetProvider &provider,const DBT5MapSessionConfig &config,std::string &error)
    {
        presets.clear();
        if(config.mapName=="mp_nuked")
        {
            presets.assign(std::begin(nuketownPresets),std::end(nuketownPresets)); return true;
        }
        DBT5ResolutionContext ctx; ctx.nameSpace=config.nameSpace;
        for(const auto &z:provider.ListZones(config.nameSpace)) ctx.allowedZoneIds.push_back(z.zoneId);
        DBT5AssetView view;
        if(!provider.Resolve(ctx,T5::ASSET_TYPE_MAP_ENTS,config.worldName,view,error)) return false;
        auto *ents=view.As<T5::MapEnts>();
        if(!ents || !ents->entityString || ents->numEntityChars<=0 || ents->numEntityChars>16000000)
        { error="Invalid native map entities."; return false; }
        std::string contents(ents->entityString,ents->numEntityChars);
        const std::regex block(R"(\{[^{}]*\})"), field("\"([^\"]+)\"[\\s]*\"([^\"]*)\"");
        for(std::sregex_iterator it(contents.begin(),contents.end(),block),end;it!=end && presets.size()<5;++it)
        {
            std::string part=it->str(), cls,origin,angles;
            for(std::sregex_iterator f(part.begin(),part.end(),field),fe;f!=fe;++f)
            {
                if((*f)[1]=="classname") cls=(*f)[2];
                if((*f)[1]=="origin") origin=(*f)[2];
                if((*f)[1]=="angles" || (*f)[1]=="angle") angles=(*f)[2];
            }
            if(cls.find("spawn")==std::string::npos &&
               !(config.mode=="zombies_sp" && cls=="info_player_start")) continue;
            Preset p{};
            if(!(std::istringstream(origin)>>p.x>>p.y>>p.z)) continue;
            float pitch=0,yaw=0;
            std::istringstream a(angles);
            if(!(a>>pitch>>yaw)) { a.clear(); a.str(angles); a>>yaw; }
            p.z+=60; p.yaw=yaw; p.pitch=pitch;
            if(std::isfinite(p.x)&&std::isfinite(p.y)&&std::isfinite(p.z)&&std::isfinite(p.yaw)&&std::isfinite(p.pitch))
                presets.push_back(p);
        }
        if(presets.empty()) { error="No usable native spawn positions for camera initialization."; return false; }
        return true;
    }
    fs::path Output()
    {
        const char *p=std::getenv("JSG_T5_WORLD_OUTPUT");
        return p && *p ? fs::path(p) : fs::temp_directory_path()/"JohnShootsgood"/"T5World";
    }
    void Record(const std::string &message)
    {
        std::error_code ec; fs::create_directories(Output(),ec);
        std::ofstream out(Output()/"session_events.log",std::ios::app); out<<message<<'\n';
    }
    void Queue(const char *action)
    {
        Event e{action,{}};
        for(int i=1;i<Cmd_Argc();++i) e.args.emplace_back(Cmd_Argv(i));
        std::lock_guard<std::mutex> lock(mutex); events.push_back(std::move(e));
    }
    void Load() { if(Cmd_Argc()!=2 || !DBT5OatAssetProvider::MapSessionConfig(Cmd_Argv(1)))
        { Com_PrintWarning(CON_CHANNEL_SYSTEM,"Usage: jsg_t5_world_load mp_nuked|mp_firingrange|mp_array|zombie_theater\n"); return; } Queue("load"); }
    void Stop() { Queue("stop"); }
    void Camera() { Queue("camera"); }
    void SetCamera() { if(Cmd_Argc()<6 || Cmd_Argc()>8)
        { Com_PrintWarning(CON_CHANNEL_SYSTEM,"Usage: jsg_t5_world_camera_set x y z yaw pitch [fov] [speed]\n"); return; } Queue("set"); }
    void PresetCommand() { if(Cmd_Argc()!=2) { Com_PrintWarning(CON_CHANNEL_SYSTEM,"Usage: jsg_t5_world_preset index\n"); return; } Queue("preset"); }
    void Mode() { if(Cmd_Argc()!=2) { Com_PrintWarning(CON_CHANNEL_SYSTEM,"Usage: jsg_t5_world_mode frustum|all|reverse|opaque|opaque_reverse|pair|pair_reverse|pair_near|pair_far\n"); return; } Queue("mode"); }
    void Clip() { if(Cmd_Argc()!=3) { Com_PrintWarning(CON_CHANNEL_SYSTEM,"Usage: jsg_t5_world_clip near far\n"); return; } Queue("clip"); }
    void Stats() { Queue("stats"); }
    void Capture() { Queue("capture"); }
    void ModelProbe()
    {
        if(Cmd_Argc()!=3)
        { Com_PrintWarning(CON_CHANNEL_SYSTEM,"Usage: jsg_t5_world_model_probe index|-1 normal|isolated|front|behind|world\n"); return; }
        Queue("model_probe");
    }
    void Projection()
    {
        if(Cmd_Argc()!=2)
        { Com_PrintWarning(CON_CHANNEL_SYSTEM,"Usage: jsg_t5_world_projection legacy|native\n"); return; }
        Queue("projection");
    }
    void LodMode()
    {
        if(Cmd_Argc()!=2) { Com_PrintWarning(CON_CHANNEL_SYSTEM,"Usage: jsg_t5_world_lod native|lod0\n"); return; }
        Queue("lod");
    }
    void Profile() { if(Cmd_Argc()!=2) { Com_PrintWarning(CON_CHANNEL_SYSTEM,"Usage: jsg_t5_world_profile 30..3000\n"); return; } Queue("profile"); }
    void FrameInputs()
    {
        if(Cmd_Argc()<2 || Cmd_Argc()>3) { Com_PrintWarning(CON_CHANNEL_SYSTEM,"Usage: jsg_t5_world_frame_inputs legacy|source [exposure]\n"); return; }
        Queue("frame_inputs");
    }
    void FogInputs()
    {
        if(Cmd_Argc()!=2 && Cmd_Argc()!=20)
        { Com_PrintWarning(CON_CHANNEL_SYSTEM,"Usage: jsg_t5_world_fog off|density maxDensity heightDensity baseHeight start startAngle endAngle colorRGBA sunDirRGBA sunColorRGBA\n"); return; }
        Queue("fog");
    }
    bool Number(const std::string &s,float &v)
    {
        char *end=nullptr; v=std::strtof(s.c_str(),&end); return end && *end==0 && end!=s.c_str() && std::isfinite(v);
    }
    void SetPreset(unsigned n)
    {
        const auto &p=presets[n]; camera.position[0]=p.x; camera.position[1]=p.y; camera.position[2]=p.z;
        camera.yaw=p.yaw; camera.pitch=p.pitch;
    }
    void PrintCamera()
    {
        Com_Printf(CON_CHANNEL_SYSTEM,"T5 camera %.3f %.3f %.3f yaw %.3f pitch %.3f fov %.2f speed %.2f clips %.1f %.1f\n",
            camera.position[0],camera.position[1],camera.position[2],camera.yaw,camera.pitch,camera.fov,camera.speed,camera.nearClip,camera.farClip);
    }
    void SaveStats()
    {
        if(!renderer) { Com_PrintWarning(CON_CHANNEL_SYSTEM,"T5 world is not ready.\n"); return; }
        const auto &s=renderer->Stats();
        Com_Printf(CON_CHANNEL_SYSTEM,"T5 world total %u prepared %u culled %u submitted %u triangles %llu frame %.3f ms prepare %.3f ms\n",
            s.total,s.prepared,s.culled,s.submitted,s.triangles,s.frameMs,s.prepareMs);
        fs::create_directories(Output()); std::ofstream f(Output()/"frame_stats.csv",std::ios::app);
        if(f.tellp()==0) f<<"x,y,z,yaw,pitch,fov,total,prepared,culled,submitted,triangles,texture_binds,shader_changes,material_changes,frame_ms,prepare_ms,material_hits,material_misses,shader_objects,declarations,images,estimated_gpu_bytes,buffer_ms,image_ms,shader_ms,state_capture_ms,visibility_ms,submission_ms,display_ms,state_restore_ms,capture_ms\n";
        f<<camera.position[0]<<','<<camera.position[1]<<','<<camera.position[2]<<','<<camera.yaw<<','<<camera.pitch<<','<<camera.fov<<','
         <<s.total<<','<<s.prepared<<','<<s.culled<<','<<s.submitted<<','<<s.triangles<<','<<s.textureBinds<<','<<s.shaderChanges<<','
         <<s.materialChanges<<','<<s.frameMs<<','<<s.prepareMs<<','<<s.materialHits<<','<<s.materialMisses<<','
         <<s.shaderObjects<<','<<s.declarations<<','<<s.images<<','<<s.gpuBytes<<','<<s.bufferMs<<','<<s.imageMs<<','<<s.shaderMs<<','
         <<s.stateCaptureMs<<','<<s.visibilityMs<<','<<s.submissionMs<<','<<s.displayMs<<','<<s.stateRestoreMs<<','<<s.captureMs<<'\n';
    }
    void Movement(float dt)
    {
        HWND fg=GetForegroundWindow(); DWORD pid=0; if(fg) GetWindowThreadProcessId(fg,&pid);
        if(pid!=GetCurrentProcessId()) { mouseHeld=false; return; }
        auto key=[](int k){return (GetAsyncKeyState(k)&0x8000)!=0;};
        constexpr float rad=3.14159265358979323846f/180;
        POINT pos{}; GetCursorPos(&pos); bool held=key(VK_RBUTTON);
        if(held && mouseHeld) { camera.yaw+=(pos.x-mouse.x)*0.15f; camera.pitch=std::clamp(camera.pitch+(pos.y-mouse.y)*0.15f,-89.f,89.f); }
        mouse=pos; mouseHeld=held;
        float y=camera.yaw*rad,p=camera.pitch*rad;
        float f=float(key('W'))-float(key('S')),r=float(key('D'))-float(key('A')),z=float(key('E'))-float(key('Q'));
        float len=std::sqrt(f*f+r*r+z*z); if(len<1) return;
        float v=camera.speed*dt/len*(key(VK_SHIFT)?3.f:1.f);
        camera.position[0]+=v*(f*std::cos(p)*std::cos(y)+r*std::sin(y));
        camera.position[1]+=v*(f*std::cos(p)*std::sin(y)-r*std::cos(y));
        camera.position[2]+=v*(-f*std::sin(p)+z);
    }
    void StopScene()
    {
        StopPlayer(); playerSpawns.clear();
        entityRegistry.reset(); entityDefinitions.reset();
        profileRemaining=0; profileReady=false; havePresent=false; fog={};
        renderer.reset(); active=false; firstFrame=false; capture.clear();
        if(sceneConfig) DB_T5OatProvider().UnloadNamespace(sceneConfig->nameSpace);
        sceneConfig.reset(); presets.clear(); install.clear();
    }
}
void R_T5WorldRegisterCommands()
{
    JSG_T5PmoveProbeRegister();
    static cmd_function_s cmds[18]{};
    Cmd_AddCommandInternal("jsg_t5_world_load",Load,&cmds[0]);
    Cmd_AddCommandInternal("jsg_t5_world_stop",Stop,&cmds[1]);
    Cmd_AddCommandInternal("jsg_t5_world_camera",Camera,&cmds[2]);
    Cmd_AddCommandInternal("jsg_t5_world_camera_set",SetCamera,&cmds[3]);
    Cmd_AddCommandInternal("jsg_t5_world_preset",PresetCommand,&cmds[4]);
    Cmd_AddCommandInternal("jsg_t5_world_mode",Mode,&cmds[5]);
    Cmd_AddCommandInternal("jsg_t5_world_stats",Stats,&cmds[6]);
    Cmd_AddCommandInternal("jsg_t5_world_capture",Capture,&cmds[7]);
    Cmd_AddCommandInternal("jsg_t5_world_clip",Clip,&cmds[8]);
    Cmd_AddCommandInternal("jsg_t5_world_frame_inputs",FrameInputs,&cmds[9]);
    Cmd_AddCommandInternal("jsg_t5_world_profile",Profile,&cmds[10]);
    Cmd_AddCommandInternal("jsg_t5_world_fog",FogInputs,&cmds[11]);
    Cmd_AddCommandInternal("jsg_t5_world_model_probe",ModelProbe,&cmds[12]);
    Cmd_AddCommandInternal("jsg_t5_world_projection",Projection,&cmds[13]);
    Cmd_AddCommandInternal("jsg_t5_world_lod",LodMode,&cmds[14]);
    Cmd_AddCommandInternal("jsg_t5_player",[]()
    {
        if(Cmd_Argc()<2 || Cmd_Argc()>3) { Com_PrintWarning(CON_CHANNEL_SYSTEM,"Usage: jsg_t5_player start [spawn]|stop|reset|record|end_record|replay path\n"); return; }
        Queue("player");
    },&cmds[15]);
    Cmd_AddCommandInternal("jsg_t5_entities",[]() { Queue("entities"); },&cmds[16]);
    Cmd_AddCommandInternal("jsg_t5_static_survey",[]() { Queue("static_survey"); },&cmds[17]);
}
void R_T5WorldStop() { std::lock_guard<std::mutex> lock(mutex); events.push_back({"stop",{}}); }
void R_T5WorldReleaseForReset() { renderer.reset(); pairMode=0; profileRemaining=0; profileReady=false; havePresent=false; accumulator=0; mouseHeld=false; }
void R_T5WorldPresentLimitBegin() { if(profileReady) limitBegin=Clock::now(); }
void R_T5WorldPresentBegin()
{
    if(profileReady) { presentBegin=Clock::now(); limitMs=std::chrono::duration<double,std::milli>(presentBegin-limitBegin).count(); }
}
void R_T5WorldPresentEnd(HRESULT result)
{
    if(!profileReady || !renderer) return;
    auto now=Clock::now(); const auto &s=renderer->Stats();
    double interval=havePresent?std::chrono::duration<double,std::milli>(now-lastPresent).count():-1;
    lastPresent=now; havePresent=true; profileReady=false;
    profileCsv<<interval<<','<<std::chrono::duration<double,std::milli>(now-presentBegin).count()<<','<<limitMs<<','
              <<uint32_t(result)<<','<<s.frameMs<<','<<s.stateCaptureMs<<','<<s.visibilityMs<<','<<s.submissionMs<<','
              <<s.displayMs<<','<<s.stateRestoreMs<<','<<s.captureMs<<','<<s.gpuMs<<','<<s.gpuStatus<<'\n';
    if(!--profileRemaining)
    {
        try { fs::create_directories(Output()); std::ofstream f(Output()/"frame_profile.csv"); f<<profileCsv.str(); }
        catch(const std::exception &e) { Com_PrintWarning(CON_CHANNEL_SYSTEM,"T5 profile write failed: %s\n",e.what()); }
    }
}
bool R_T5WorldRender(IDirect3DDevice9 *device,IDirect3DSwapChain9 *chain)
{
    std::deque<Event> work;
    { std::lock_guard<std::mutex> lock(mutex); work.swap(events); }
    auto &provider=DB_T5OatProvider();
    for(const auto &e:work)
    {
        try
        {
            if(e.action=="stop") { StopScene(); continue; }
            if(e.action=="load" && e.args.size()==1)
            {
                auto config=DBT5OatAssetProvider::MapSessionConfig(e.args[0]);
                if(!config) throw std::runtime_error("Unknown T5 scene");
                if(active && sceneConfig && sceneConfig->mapName==config->mapName) continue;
                StopScene(); R_T5NativeStop(); std::string error;
                if(!provider.DiscoverInstallation(install,error)) throw std::runtime_error(error);
                sceneConfig=config;
                std::vector<DBT5ZoneRecord> zones; auto start=Clock::now();
                bool loaded=sceneConfig->mode=="zombies_sp"
                    ? provider.LoadKinoSceneBaseline(install,*sceneConfig,zones,error)
                    : provider.LoadMpMapBaseline(install,*sceneConfig,zones,error);
                if(!loaded) throw std::runtime_error(error);
                if(!ScenePresets(provider,*sceneConfig,error)) throw std::runtime_error(error);
                if(!LoadEntities(provider,*sceneConfig,error)) throw std::runtime_error("Entity ingestion: "+error);
                if(!PlayerSpawns(provider,*sceneConfig,error)) Record("Player spawn data unavailable: "+error);
                active=true; firstFrame=false; camera={}; SetPreset(0); frustum=true; reverse=false; opaqueOnly=false; pairMode=0; lastFrame=Clock::now();
                sourceExposure=false; nativeExposure=false; exposure=8;
                Com_Printf(CON_CHANNEL_SYSTEM,"T5 world zones loaded in %.1f ms\n",std::chrono::duration<double,std::milli>(Clock::now()-start).count());
                continue;
            }
            if(e.action=="static_survey")
            {
                std::string error;
                if(!renderer || !renderer->Spatial() || !sceneConfig ||
                   !renderer->Spatial()->SurveyStaticModels((Output()/("static_survey_"+sceneConfig->mapName+".csv")).string(),T5Player::ContentsMask,50,error))
                    Record("Static survey failed: "+error);
                else Record("Static survey completed "+sceneConfig->mapName);
                continue;
            }
            if(e.action=="entities")
            {
                if(!entityRegistry || !entityDefinitions || entityDefinitions->definitions.empty())
                { Record("Entity registry unavailable"); continue; }
                auto before=entityRegistry->Size(); auto h=entityRegistry->Allocate(0);
                bool scheduled=entityRegistry->Schedule(h,1);
                size_t updated=entityRegistry->Update(1,{});
                bool removed=entityRegistry->Remove(h),invalid=!entityRegistry->Lookup(h);
                auto next=entityRegistry->Allocate(0);
                bool reuseSafe=next.session && !entityRegistry->Lookup(h) && entityRegistry->Lookup(next);
                bool clean=entityRegistry->Remove(next) && entityRegistry->Size()==before;
                Record("Entity lifecycle " + std::string(scheduled && updated==1 && removed && invalid && reuseSafe && clean?"PASS":"FAIL") +
                       " active="+std::to_string(before));
                continue;
            }
            if(e.action=="player" && !e.args.empty())
            {
                const auto &op=e.args[0];
                if(op=="stop" && e.args.size()==1) { StopPlayer(); continue; }
                if(op=="end_record" && e.args.size()==1) { recording=driving=false; commandLog.close(); telemetry.close(); performance.close(); groundTrace.close(); frameTrace.close(); continue; }
                if(!active) { Com_PrintWarning(CON_CHANNEL_SYSTEM,"Load a T5 world before starting a player.\n"); continue; }
                if((op=="start" || op=="reset") && e.args.size()<=2)
                {
                    if(op=="start")
                    {
                        spawnChoice=0;
                        if(e.args.size()==2)
                        {
                            float n; if(!Number(e.args[1],n) || n<0 || n!=std::floor(n) || n>100000) continue;
                            spawnChoice=unsigned(n);
                        }
                    }
                    StopPlayer(); playerStart=true; continue;
                }
                if((op=="record" || op=="drive") && e.args.size()==1 && playing)
                {
                    commandLog.clear(); telemetry.clear();
                    // A replay starts at time zero, so recording begins with a fresh spawn.
                    commandLog.open(Output()/"player_commands.csv",std::ios::trunc);
                    telemetry.open(Output()/"player_telemetry.csv",std::ios::trunc);
                    performance.clear(); performance.open(Output()/"player_performance.csv",std::ios::trunc);
                    groundTrace.clear(); groundTrace.open(Output()/"player_ground_trace.csv",std::ios::trunc);
                    frameTrace.clear(); frameTrace.open(Output()/"player_frame_trace.csv",std::ios::trunc);
                    if(commandLog && telemetry && performance && groundTrace && frameTrace)
                    {
                        telemetry<<std::setprecision(9)<<"time,x,y,z,vx,vy,vz,walking,flags,event,event_sequence,ground_entity\n";
                        performance<<"time,simulation_ms,queries,query_ms,static_ms,static_candidates,terrain_ms,brush_ms,static_candidate_ms,reconstruction_ms,bsp_nodes,leaf_nodes,brushes,terrain_nodes,terrain_triangles,static_enumerated,static_surfaces,static_triangles,static_rejected,static_contacts\n";
                        groundTrace<<"time,stage,valid,walking_before,walking_after,x,y,z_before,z_after,vx,vy,vz,fraction,nx,ny,nz,query_distance,kind,index,surface,contents,startsolid,allsolid,flags_before,flags_after,event,event_sequence\n";
                        frameTrace<<"time,player_x,player_y,player_z,view_x,view_y,view_z,volume,valid,target,adapted,feather,adaptation_factor,vision,render_cpu_ms,gpu_ms,gpu_status,prepare_ms\n";
                        recording=true; driving=op=="drive"; replayDone=false; playerStart=true; playing=false;
                    }
                    else { commandLog.close(); telemetry.close(); performance.close(); Com_PrintWarning(CON_CHANNEL_SYSTEM,"Could not open T5 player logs.\n"); }
                    continue;
                }
                if(op=="replay" && e.args.size()==2)
                {
                    StopPlayer();
                    if(!ReadReplay(e.args[1])) { Com_PrintWarning(CON_CHANNEL_SYSTEM,"Invalid T5 replay file.\n"); continue; }
                    comparison.open(Output()/"player_replay_comparison.csv",std::ios::trunc);
                    if(!comparison) { StopPlayer(); Com_PrintWarning(CON_CHANNEL_SYSTEM,"Cannot open replay comparison log.\n"); continue; }
                    comparison<<"time,match,actual_state,recorded_state\n";
                    replaying=true; playerStart=true; continue;
                }
                Com_PrintWarning(CON_CHANNEL_SYSTEM,"Invalid T5 player operation.\n"); continue;
            }
            if(e.action=="camera") { PrintCamera(); continue; }
            if(e.action=="stats") { SaveStats(); continue; }
            if(e.action=="frame_inputs" && !e.args.empty())
            {
                float value=8;
                if((e.args[0]!="legacy" && e.args[0]!="source" && e.args[0]!="native") ||
                   (e.args[0]=="native" && e.args.size()!=1) ||
                   (e.args.size()>1 && (!Number(e.args[1],value) || value<=0 || value>64)))
                    throw std::runtime_error("Invalid frame inputs");
                nativeExposure=e.args[0]=="native"; sourceExposure=e.args[0]!="legacy"; exposure=value; continue;
            }
            if(e.action=="capture") { profileRemaining=0; profileReady=false; capture=Output()/"capture.png"; continue; }
            if(e.action=="projection" && e.args.size()==1)
            {
                if(e.args[0]!="legacy" && e.args[0]!="native") throw std::runtime_error("Invalid projection");
                camera.nativeFov=e.args[0]=="native"; continue;
            }
            if(e.action=="lod" && e.args.size()==1)
            {
                if(e.args[0]!="native" && e.args[0]!="lod0") throw std::runtime_error("Invalid LOD mode");
                if(renderer) renderer->SetLod0(e.args[0]=="lod0");
                continue;
            }
            if(e.action=="model_probe" && e.args.size()==2)
            {
                float index=0;
                const std::array<std::string,7> modes={"normal","isolated","front","behind","world","overlap","overlap_reverse"};
                auto mode=std::find(modes.begin(),modes.end(),e.args[1]);
                if(!renderer || !Number(e.args[0],index) || index< -1 || index>65534 || index!=std::floor(index) || mode==modes.end())
                    throw std::runtime_error("Invalid model probe");
                renderer->SetModelProbe(e.args[1]=="normal"?-1:int(index),unsigned(mode-modes.begin()));
                continue;
            }
            if(e.action=="fog")
            {
                if(e.args.size()==1 && e.args[0]=="off") { fog={}; continue; }
                float v[19]{}; bool valid=e.args.size()==19;
                for(size_t i=0;valid && i<19;++i) valid=Number(e.args[i],v[i]) && std::abs(v[i])<=1000000;
                if(!valid || v[0]<0 || v[1]<0 || v[5]<0 || v[5]>180 || v[6]<0 || v[6]>180)
                { Com_PrintWarning(CON_CHANNEL_SYSTEM,"Invalid T5 fog parameters.\n"); continue; }
                fog={}; fog.enabled=true; fog.density=v[0]; fog.maxDensity=v[1]; fog.heightDensity=v[2];
                fog.baseHeight=v[3]; fog.start=v[4]; fog.startAngle=v[5]; fog.endAngle=v[6];
                std::copy_n(v+7,4,fog.color); std::copy_n(v+11,4,fog.sunDirection); std::copy_n(v+15,4,fog.sunColor);
                continue;
            }
            if(e.action=="profile" && e.args.size()==1)
            {
                float n=0;
                if(active && Number(e.args[0],n) && n>=30 && n<=3000 && n==std::floor(n) && capture.empty())
                {
                    profileRemaining=unsigned(n); profileReady=false; havePresent=false;
                    profileCsv.str(""); profileCsv.clear();
                    profileCsv<<"present_interval_ms,present_call_ms,limit_call_ms,present_hresult,render_cpu_ms,state_capture_ms,visibility_ms,submission_ms,display_ms,state_restore_ms,capture_ms,gpu_ms_delayed,gpu_status\n";
                }
                continue;
            }
            if(e.action=="clip" && e.args.size()==2)
            {
                float n,f;
                if(Number(e.args[0],n) && Number(e.args[1],f) && n>0 && f>n)
                { camera.nearClip=n; camera.farClip=f; PrintCamera(); }
                else Com_PrintWarning(CON_CHANNEL_SYSTEM,"Invalid T5 clip distances.\n");
                continue;
            }
            if(e.action=="preset" && e.args.size()==1)
            { float n; if(Number(e.args[0],n) && n>=0 && n<presets.size() && n==std::floor(n)) { SetPreset(unsigned(n)); PrintCamera(); } continue; }
            if(e.action=="mode" && e.args.size()==1)
            {
                if(e.args[0]=="pair" || e.args[0]=="pair_reverse" || e.args[0]=="pair_near" || e.args[0]=="pair_far")
                {
                    std::string description;
                    if(!renderer || (!pairMode && !renderer->SelectOcclusionPair(camera,description)))
                    { Com_PrintWarning(CON_CHANNEL_SYSTEM,"No suitable T5 occlusion pair at camera center.\n"); continue; }
                    if(!description.empty()) Record("Occlusion pair "+description);
                    frustum=false; opaqueOnly=true; reverse=e.args[0]=="pair_reverse";
                    pairMode=e.args[0]=="pair_near"?2:e.args[0]=="pair_far"?3:1;
                    continue;
                }
                pairMode=0;
                if(e.args[0]=="frustum") { frustum=true; reverse=false; opaqueOnly=false; }
                else if(e.args[0]=="all") { frustum=false; reverse=false; opaqueOnly=false; }
                else if(e.args[0]=="reverse") { frustum=false; reverse=true; opaqueOnly=false; }
                else if(e.args[0]=="opaque") { frustum=false; reverse=false; opaqueOnly=true; }
                else if(e.args[0]=="opaque_reverse") { frustum=false; reverse=true; opaqueOnly=true; }
                else Com_PrintWarning(CON_CHANNEL_SYSTEM,"Unknown T5 world mode.\n");
                continue;
            }
            if(e.action=="set" && e.args.size()>=5 && e.args.size()<=7)
            {
                float v[7]={0,0,0,0,0,camera.fov,camera.speed}; bool valid=true;
                for(size_t i=0;i<e.args.size();++i) valid=Number(e.args[i],v[i]) && valid;
                if(valid && v[5]>=20 && v[5]<=120 && v[6]>0)
                { std::copy_n(v,3,camera.position); camera.yaw=v[3]; camera.pitch=std::clamp(v[4],-89.f,89.f); camera.fov=v[5]; camera.speed=v[6]; PrintCamera(); }
                else Com_PrintWarning(CON_CHANNEL_SYSTEM,"Invalid T5 camera values.\n");
            }
        }
        catch(const std::exception &ex) { Com_PrintWarning(CON_CHANNEL_SYSTEM,"T5 world command failed: %s\n",ex.what()); if(e.action=="load") StopScene(); }
    }
    if(!active || !device || !chain) return false;
    try
    {
        if(!renderer)
        {
            renderer=std::make_unique<T5WorldRenderer>(); std::string error;
            if(!sceneConfig || !renderer->Prepare(device,provider,*sceneConfig,install,Output(),error)) throw std::runtime_error(error);
            Record("Prepared surfaces="+std::to_string(renderer->Stats().prepared)+" ms="+std::to_string(renderer->Stats().prepareMs));
            Com_Printf(CON_CHANNEL_SYSTEM,"T5 world prepared %u surfaces in %.1f ms\n",renderer->Stats().prepared,renderer->Stats().prepareMs);
        }
        if(!renderer->Current(provider)) throw std::runtime_error("World namespace changed");
        renderer->SetFrameInputs(sourceExposure,exposure,nativeExposure);
        renderer->SetFog(fog);
        auto now=Clock::now(); double elapsed=std::chrono::duration<double>(now-lastFrame).count(); lastFrame=now;
        if(playerStart)
        {
            if(!StartPlayer(renderer->Spatial())) { StopPlayer(); Com_PrintWarning(CON_CHANNEL_SYSTEM,"T5 player spawn failed. See session log.\n"); }
            else { camera.nativeFov=true; nativeExposure=true; sourceExposure=true; renderer->SetFrameInputs(true,exposure,true); elapsed=0; }
        }
        if(playing)
        {
            if(!PlayerFrame(renderer->Spatial(),elapsed))
            { StopPlayer(); Com_PrintWarning(CON_CHANNEL_SYSTEM,"T5 player stopped on invalid collision data.\n"); }
        }
        else Movement(float(std::clamp(elapsed,0.0,0.05)));
        std::string error;
        if(!renderer->Render(device,chain,camera,frustum,reverse,opaqueOnly,pairMode,capture,profileRemaining>0 || recording,error))
        {
            if(T5WorldRenderer::StateRestorationFailed())
            {
                HRESULT hr=device->TestCooperativeLevel();
                if(hr!=D3DERR_DEVICELOST && hr!=D3DERR_DEVICENOTRESET)
                    Com_Error(ERR_FATAL,"T5 world could not restore D3D state: %s\n",error.c_str());
            }
            throw std::runtime_error(error);
        }
        if(recording && frameTrace)
        {
            const auto &e=renderer->Exposure(); const auto &s=renderer->Stats();
            frameTrace<<std::setprecision(9)<<player.commandTime<<','<<player.origin.x<<','<<player.origin.y<<','<<player.origin.z<<','
                      <<camera.position[0]<<','<<camera.position[1]<<','<<camera.position[2]<<','<<e.volume<<','<<e.valid<<','
                      <<e.target<<','<<e.value<<','<<e.feather<<','<<e.adaptationFactor<<','<<Csv(renderer->VisionName())<<','
                      <<s.frameMs<<','<<s.gpuMs<<','<<s.gpuStatus<<','<<s.prepareMs<<'\n';
        }
        if(!firstFrame)
        {
            firstFrame=true; const auto &s=renderer->Stats();
            Record("First frame submitted="+std::to_string(s.submitted)+" triangles="+std::to_string(s.triangles));
        }
        profileReady=profileRemaining>0 && capture.empty();
        if(!capture.empty()) { Com_Printf(CON_CHANNEL_SYSTEM,"T5 capture %s\n",capture.string().c_str()); capture.clear(); }
        return true;
    }
    catch(const std::exception &ex) { Record(std::string("Stopped on error: ")+ex.what()); Com_PrintWarning(CON_CHANNEL_SYSTEM,"T5 world stopped: %s\n",ex.what()); StopScene(); return false; }
}
#endif
