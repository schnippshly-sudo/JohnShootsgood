#define NOMINMAX
#include <windows.h>
#define XBlock T5OatZoneBlock
#include <Game/T5/T5.h>
#undef XBlock
namespace
{
    // Capture the native enum before the IW3 surface flag macros are defined.
    constexpr unsigned T5FleshType=T5::SURF_TYPE_FLESH;
    constexpr unsigned T5FoliageType=T5::SURF_TYPE_FOLIAGE;
    constexpr unsigned T5PlayerType=T5::SURF_TYPE_PLAYER;
    constexpr unsigned T5TallGrassType=T5::SURF_TYPE_TALL_GRASS;
}
#include <universal/q_shared.h>
#include <universal/surfaceflags.h>
#include <qcommon/qcommon.h>
#include <xanim/xanim.h>
#include "t5_gameplay_world.h"
#include "t5_gameplay_session.h"
#include "t5_spatial_query.h"
#include "t5_native_pose.h"
#include <qcommon/t5_world_dispatch.h>
#include <qcommon/t5_reviewed_maps.h>
#include <qcommon/t5_prediction_probe.h>
#include <qcommon/jsg_trace_origin.h>
#include <fstream>
#include <filesystem>
#include <iomanip>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <algorithm>
#include <cmath>
#include <mutex>
#include <vector>
#include <array>

namespace
{
    // Fixed-size logarithmic buckets bound profiler memory over long sessions.
    struct CollisionDistribution
    {
        using Clock=std::chrono::steady_clock;
        Clock::time_point since=Clock::now();
        std::array<unsigned long long,128> bins{};
        unsigned long long count=0,nodes=0,brushes=0,terrain=0,candidates=0,triangles=0,hits=0,misses=0;
        std::array<unsigned long long,4> kinds{};
        double total=0,maximum=0,warmBvhMs=0,warmLinearMs=0;
        unsigned long long compared=0;
        static const std::array<double,128> &Limits()
        {
            static const auto limits=[] {
                std::array<double,128> a{}; a[0]=0.0001;
                for(size_t i=1;i<a.size();++i) a[i]=a[i-1]*1.15;
                return a;
            }();
            return limits;
        }
        void Add(const T5SpatialQuery::SweepStats &s,const T5Sweep::Hit &hit)
        {
            const auto &limits=Limits();
            const auto i=std::lower_bound(limits.begin(),limits.end(),s.totalMs)-limits.begin();
            ++bins[std::min(size_t(i),bins.size()-1)]; ++count;
            total+=s.totalMs; maximum=std::max(maximum,s.totalMs);
            nodes+=s.bvhNodes; brushes+=s.brushes; terrain+=s.terrainTriangles;
            candidates+=s.staticCandidates; triangles+=s.staticTriangles;
            hits+=s.cacheHits; misses+=s.cacheMisses;
            if(s.referenceMeasured) { ++compared; warmBvhMs+=s.staticMs; warmLinearMs+=s.referenceStaticMs; }
            const unsigned k=unsigned(hit.kind); if(k<kinds.size()) ++kinds[k];
        }
        double Percentile(double p) const
        {
            const auto target=static_cast<unsigned long long>(std::ceil(count*p));
            unsigned long long n=0;
            for(size_t i=0;i<bins.size();++i) if((n+=bins[i])>=target) return Limits()[i];
            return maximum;
        }
    };
}

// The native collision provider owns geometry. This view supplies the spatial
// metadata used by entity linking and model bounds without reinterpreting T5
// structures as IW3 structures. No visibility data is synthesized here.
class T5GameplayClipView
{
public:
    clipMap_t map{};
    std::string name;
    cbrush_t boxBrush{};
    std::vector<cplane_s> planes;
    std::vector<cNode_t> nodes;
    std::vector<cLeaf_t> leaves;
    std::vector<cmodel_t> models;

    bool Build(const T5::clipMap_t &source, const std::string &worldName, MapEnts *entities, std::string &error)
    {
        if(source.planeCount<=0 || !source.planes || !source.nodes || !source.numNodes || source.numNodes>32768 ||
           !source.leafs || !source.numLeafs || source.numLeafs>65536 || !source.cmodels ||
           !source.numSubModels || source.numSubModels>=4095)
        {
            error="Invalid native T5 spatial metadata counts";
            return false;
        }
        name=worldName;
        planes.resize(source.planeCount);
        nodes.resize(source.numNodes);
        leaves.resize(source.numLeafs);
        models.resize(source.numSubModels);
        for(size_t i=0;i<planes.size();++i)
        {
            const auto &in=source.planes[i];
            auto &out=planes[i];
            for(int j=0;j<3;++j)
            {
                if(!std::isfinite(in.normal.v[j])) { error="Nonfinite T5 plane"; return false; }
                out.normal[j]=in.normal.v[j];
            }
            if(!std::isfinite(in.dist) || unsigned(static_cast<unsigned char>(in.type))>5)
            { error="Invalid T5 plane metadata"; return false; }
            out.dist=in.dist;
            out.type=static_cast<uint8_t>(in.type);
            out.signbits=static_cast<uint8_t>(in.signbits);
        }
        const uintptr_t planeBase=reinterpret_cast<uintptr_t>(source.planes);
        for(size_t i=0;i<nodes.size();++i)
        {
            const auto &in=source.nodes[i];
            const uintptr_t ptr=reinterpret_cast<uintptr_t>(in.plane);
            if(ptr<planeBase || (ptr-planeBase)%sizeof(T5::cplane_s) ||
               (ptr-planeBase)/sizeof(T5::cplane_s)>=planes.size())
            { error="T5 BSP node references an invalid plane"; return false; }
            nodes[i].plane=&planes[(ptr-planeBase)/sizeof(T5::cplane_s)];
            for(int j=0;j<2;++j)
            {
                const int child=in.children[j];
                if((child>=0 && size_t(child)>=nodes.size()) || (child<0 && size_t(-1-child)>=leaves.size()))
                { error="T5 BSP node references an invalid child"; return false; }
                nodes[i].children[j]=in.children[j];
            }
        }
        // Validate the entire graph before exposing it to the recursive box
        // traversal used by SV_LinkEntity.
        std::vector<uint8_t> colors(nodes.size());
        std::vector<std::pair<size_t,int>> stack;
        for(size_t root=0;root<nodes.size();++root)
        {
            if(colors[root]) continue;
            colors[root]=1;
            stack.emplace_back(root,0);
            while(!stack.empty())
            {
                auto &frame=stack.back();
                if(frame.second==2) { colors[frame.first]=2; stack.pop_back(); continue; }
                const int child=nodes[frame.first].children[frame.second++];
                if(child<0 || colors[child]==2) continue;
                if(colors[child]==1) { error="T5 BSP node graph contains a cycle"; return false; }
                colors[child]=1;
                stack.emplace_back(size_t(child),0);
            }
        }
        auto copyLeaf=[&](const T5::cLeaf_s &in,cLeaf_t &out)
        {
            for(int j=0;j<3;++j)
            {
                if(!std::isfinite(in.mins[j]) || !std::isfinite(in.maxs[j]) || in.mins[j]>in.maxs[j]) return false;
                out.mins[j]=in.mins[j]; out.maxs[j]=in.maxs[j];
            }
            out.firstCollAabbIndex=in.firstCollAabbIndex; out.collAabbCount=in.collAabbCount;
            out.brushContents=in.brushContents; out.terrainContents=in.terrainContents;
            out.leafBrushNode=in.leafBrushNode; out.cluster=in.cluster;
            return true;
        };
        for(size_t i=0;i<leaves.size();++i)
            if(!copyLeaf(source.leafs[i],leaves[i])) { error="Invalid T5 leaf bounds"; return false; }
        for(size_t i=0;i<models.size();++i)
        {
            const auto &in=source.cmodels[i]; auto &out=models[i];
            if(!copyLeaf(in.leaf,out.leaf) || !std::isfinite(in.radius) || in.radius<0)
            { error="Invalid T5 inline model metadata"; return false; }
            for(int j=0;j<3;++j)
            {
                if(!std::isfinite(in.mins[j]) || !std::isfinite(in.maxs[j]) || in.mins[j]>in.maxs[j])
                { error="Invalid T5 inline model bounds"; return false; }
                out.mins[j]=in.mins[j]; out.maxs[j]=in.maxs[j];
            }
            out.radius=in.radius;
        }
        map.name=name.c_str(); map.isInUse=1;
        map.planeCount=source.planeCount; map.planes=planes.data();
        map.numNodes=source.numNodes; map.nodes=nodes.data();
        map.numLeafs=source.numLeafs; map.leafs=leaves.data();
        map.numSubModels=source.numSubModels; map.cmodels=models.data();
        map.mapEnts=entities; map.checksum=source.checksum;
        map.box_brush=&boxBrush; map.box_model.leaf.brushContents=-1;
        // T5 clipMap_t has no IW3 server visibility table. Native leaf cluster
        // IDs are preserved, but cannot be used to index a nonexistent PVS.
        return true;
    }
};

T5GameplayWorld::T5GameplayWorld()=default;
T5GameplayWorld::~T5GameplayWorld() { Close(); }

void T5GameplayWorld::Close()
{
    clipView.reset();
    gameplayEntities.reset();
    entityText.clear(); entityName.clear();
    spatial.reset();
    scriptEffects.clear();
    clip={}; entities={}; graphics={}; nativeFx={};
    if(config) provider.UnloadNamespace(config->nameSpace);
    config.reset();
}

int T5GameplayWorld::RegisterScriptEffect(const std::string &path,std::string &error) const
{
    // Script effects are registered on the server script thread. Negative IDs
    // cannot alias an IW3 effect index and retain the native zone lease.
    const auto key=DBT5OatAssetProvider::NormalizeAssetName(path);
    for(size_t i=0;i<scriptEffects.size();++i)
        if(scriptEffects[i].handle.identity.normalizedName==key) return -1-static_cast<int>(i);
    if(!config || key.empty() || scriptEffects.size()>=65535) { error="Invalid T5 effect request"; return 0; }
    DBT5ResolutionContext context; context.nameSpace=config->nameSpace;
    for(const auto &zone:provider.ListZones(context.nameSpace)) context.allowedZoneIds.push_back(zone.zoneId);
    DBT5AssetView effect;
    if(!provider.Resolve(context,T5::ASSET_TYPE_FX,key,effect,error)) return 0;
    scriptEffects.push_back(std::move(effect));
    Com_Printf(CON_CHANNEL_PARSERSCRIPT,"T5 native script effect %s zone=%llu id=%d.\n",key.c_str(),
        static_cast<unsigned long long>(scriptEffects.back().handle.zoneId),-static_cast<int>(scriptEffects.size()));
    return -static_cast<int>(scriptEffects.size());
}

bool T5GameplayWorld::ReadScript(const std::string &path,std::string &source,std::string &error) const
{
    source.clear();
    if(!config || path.empty() || path.find("..")!=std::string::npos || path.front()=='/' || path.front()=='\\')
    { error="Invalid T5 script path"; return false; }
    DBT5ResolutionContext context; context.nameSpace=config->nameSpace;
    for(const auto &zone:provider.ListZones(context.nameSpace)) context.allowedZoneIds.push_back(zone.zoneId);
    DBT5AssetView asset;
    if(!provider.Resolve(context,T5::ASSET_TYPE_RAWFILE,path,asset,error) || !provider.ReadRawFile(asset,source,error)) return false;
    while(!source.empty() && source.back()=='\0') source.pop_back();
    if(source.empty() || source.find('\0')!=std::string::npos)
    { source.clear(); error="T5 script is not a text rawfile: "+path; return false; }
    Com_Printf(CON_CHANNEL_PARSERSCRIPT,"T5 native script source %s zone=%llu bytes=%llu.\n",path.c_str(),
        static_cast<unsigned long long>(asset.handle.zoneId),static_cast<unsigned long long>(source.size()));
    return true;
}

bool T5GameplayWorld::Load(const std::string &mapName,std::string &error)
{
    Close();
    config=DBT5OatAssetProvider::MapSessionConfig(mapName);
    if(!config) { error="Unknown native T5 map"; return false; }
    std::string root;
    std::vector<DBT5ZoneRecord> zones;
    if(!provider.DiscoverInstallation(root,error)) { Close(); return false; }
    const bool loaded=config->mode=="zombies_sp" ? provider.LoadKinoSceneBaseline(root,*config,zones,error)
                                               : provider.LoadMpMapBaseline(root,*config,zones,error);
    if(!loaded) { Close(); return false; }
    DBT5ResolutionContext context;
    context.nameSpace=config->nameSpace;
    for(const auto &zone:zones) context.allowedZoneIds.push_back(zone.zoneId);
    spatial=std::make_unique<T5SpatialQuery>();
    if(!provider.Resolve(context,T5::ASSET_TYPE_CLIPMAP_PVS,config->worldName,clip,error) ||
       !spatial->Prepare(clip,error) ||
       !provider.Resolve(context,T5::ASSET_TYPE_MAP_ENTS,config->worldName,entities,error) ||
       !provider.Resolve(context,T5::ASSET_TYPE_GFXWORLD,config->worldName,graphics,error))
    { Close(); return false; }
    const auto *native=entities.As<T5::MapEnts>();
    if(!native || !native->entityString || native->numEntityChars<=0 || native->numEntityChars>16000000)
    { error="Invalid native T5 entity text"; Close(); return false; }
    entityName=config->worldName;
    entityText.assign(native->entityString,size_t(native->numEntityChars));
    gameplayEntities=std::make_unique<MapEnts>();
    gameplayEntities->name=entityName.c_str();
    gameplayEntities->entityString=entityText.data();
    gameplayEntities->numEntityChars=native->numEntityChars;
    clipView=std::make_unique<T5GameplayClipView>();
    if(!clipView->Build(*clip.As<T5::clipMap_t>(),config->worldName,gameplayEntities.get(),error))
    { Close(); return false; }
    if(config->mode=="multiplayer")
    {
        T5RunNativePoseProbe(provider,context);
        const std::string fx="maps/mp/"+config->mapName+"_fx.gsc";
        std::string detail;
        const bool found=provider.Resolve(context,T5::ASSET_TYPE_RAWFILE,fx,nativeFx,detail);
        Com_Printf(CON_CHANNEL_SERVER,
            "T5 script source raw=%s found=%u zone=%llu; gameplay title selects the entry path independently of the bound world. %s\n",
            fx.c_str(),found?1u:0u,static_cast<unsigned long long>(nativeFx.handle.zoneId),detail.c_str());
        // Opt-in private inspection. Never publish extracted retail script contents.
        if(const char *directory=std::getenv("JSG_T5_SCRIPT_AUDIT_DIR"); directory && *directory)
        {
            std::error_code ec;
            std::filesystem::create_directories(directory,ec);
            if(!ec)
            {
                const std::string names[]={"maps/mp/"+config->mapName+".gsc",fx,
                    "maps/createfx/"+config->mapName+"_fx.gsc","maps/mp/gametypes/war.gsc",
                    "maps/mp/gametypes/_globallogic.gsc","maps/mp/_utility.gsc","maps/_utility.gsc",
                    "maps/mp/createfx/"+config->mapName+"_fx.gsc","common_scripts/utility.gsc",
                    "maps/mp/_createfx.gsc", "maps/mp/gametypes/_teamset_urbanspecops.gsc",
                    "maps/mp/gametypes/_teams.gsc", "character/standard_mp.gsc"};
                for(size_t i=0;i<std::size(names);++i)
                {
                    DBT5AssetView script; std::string bytes,reason;
                    const bool resolved=provider.Resolve(context,T5::ASSET_TYPE_RAWFILE,names[i],script,reason);
                    const bool readable=resolved && provider.ReadRawFile(script,bytes,reason);
                    if(readable)
                    {
                        std::ofstream out(std::filesystem::path(directory)/(std::to_string(i)+".private"),std::ios::binary);
                        out.write(bytes.data(),std::streamsize(bytes.size()));
                    }
                    Com_Printf(CON_CHANNEL_SERVER,"T5 script audit path=%s resolved=%d readable=%d bytes=%llu zone=%llu.\n",
                        names[i].c_str(),resolved,readable,static_cast<unsigned long long>(bytes.size()),
                        static_cast<unsigned long long>(script.handle.zoneId));
                }
            }
        }
    }
    return true;
}

const clipMap_t *T5GameplayWorld::GameplayClipMap() const
{
    return clipView ? &clipView->map : nullptr;
}

bool T5GameplayWorld::ValidateGameplayStartup(std::string &error) const
{
    error.clear();
    auto require=[&](bool ready,const char *reason)
    {
        if(!ready) { if(!error.empty()) error+="; "; error+=reason; }
    };
    require(bool(clip) && spatial && spatial->Ready(),"native collision asset or query owner is unavailable");
    require(clipView && clipView->map.isInUse && clipView->map.nodes && clipView->map.planes &&
            clipView->map.leafs && clipView->map.cmodels && clipView->map.numNodes &&
            clipView->map.numLeafs && clipView->map.numSubModels,"validated BSP and model metadata is unavailable");
    require(bool(entities) && gameplayEntities && gameplayEntities->entityString &&
            gameplayEntities->numEntityChars>0,"authored entity text is unavailable");
    require(config.has_value(),"native map configuration is unavailable");
    if(config)
    {
        T5GameplaySession::Descriptor profile;
        std::string detail;
        require(T5GameplaySession::Describe(config->mapName,profile,detail),"gameplay profile is unavailable");
        require(profile.levelScript && *profile.levelScript,"compatible level initialization script is missing");
    }
    return error.empty();
}

bool T5GameplayWorld::Trace(trace_t &out,const float *start,const float *mins,const float *maxs,
                            const float *end,int mask,unsigned model) const
{
    out=trace_t{};
    T5Sweep::Hit hit;
    // Opt-in profiling of real world queries in local T5 sessions.
    static const bool profile=std::getenv("JSG_T5_PROFILE_COLLISION")!=nullptr;
    static const char *otherPath=std::getenv("JSG_T5_OTHER_TRACE_CSV");
    static thread_local unsigned otherSample=0;
    const bool sampleOther=otherPath && *otherPath && !T5PredictionProbe::caller && ((otherSample++ & 63u)==0);
    T5SpatialQuery::SweepStats stats{};
    if(!spatial || !(model ? spatial->SweepModel(model,start,end,mins,maxs,unsigned(mask),hit,true)
                                               : spatial->Sweep(start,end,mins,maxs,unsigned(mask),hit,(profile || sampleOther) ? &stats : nullptr,true)))
    {
        out.fraction=0; out.startsolid=out.allsolid=true;
        out.hitType=TRACE_HITTYPE_ENTITY; out.hitId=ENTITYNUM_WORLD;
        return false;
    }
    T5PredictionProbe::NativeTrace(start,end,mins,maxs,unsigned(mask),model,hit);
    if(profile && !model)
    {
        using Clock=CollisionDistribution::Clock;
        static thread_local std::array<CollisionDistribution,3> totals;
        const unsigned caller=unsigned(T5PredictionProbe::caller);
        auto &t=totals[caller<totals.size()?caller:0];
        t.Add(stats,hit);
        const auto now=Clock::now();
        const double elapsed=std::chrono::duration<double>(now-t.since).count();
        if(elapsed>=2.0)
        {
            Com_Printf(CON_CHANNEL_SERVER,
                "T5 collision profile caller=%d interval=%.3fs queries=%llu total=%.3fms "
                "p50<=%.5f p95<=%.5f p99<=%.5f max=%.5fms bvhNodes=%llu brushes=%llu "
                "terrainTriangles=%llu staticCandidates=%llu staticTriangles=%llu cacheHit=%llu miss=%llu "
                "kinds=%llu/%llu/%llu/%llu comparedWarm=%llu bvhWarm=%.3fms linearWarm=%.3fms.\n",
                caller,elapsed,t.count,t.total,t.Percentile(.50),t.Percentile(.95),t.Percentile(.99),t.maximum,
                t.nodes,t.brushes,t.terrain,t.candidates,t.triangles,t.hits,t.misses,
                t.kinds[0],t.kinds[1],t.kinds[2],t.kinds[3],t.compared,t.warmBvhMs,t.warmLinearMs);
            t=CollisionDistribution{};
        }
    }
    // Bounded sampling keeps unclassified world queries visible without logging
    // every collision operation. The source is the immediate instrumented caller.
    if(sampleOther)
    {
        {
            static std::mutex outputMutex;
            std::lock_guard<std::mutex> lock(outputMutex);
            const bool exists=std::ifstream(otherPath,std::ios::binary).good();
            std::ofstream out(otherPath,std::ios::app);
            if(!exists) out<<"file,function,line,model,mask,stationary,point,extent_x,extent_y,extent_z,range,kind,fraction,candidates,triangles,cache_hits,cache_misses,generation_ms,reconstruction_ms,triangle_ms,total_ms\n";
            const auto *site=JsgTraceOrigin::current;
            float range=0; bool point=true,stationary=true;
            for(int j=0;j<3;++j)
            {
                const float d=end[j]-start[j]; range+=d*d;
                point &= mins[j]==maxs[j]; stationary &= d==0;
            }
            out<<std::quoted(site?site->file:"unclassified")<<','<<std::quoted(site?site->function:"unclassified")
               <<','<<(site?site->line:0)<<','<<model<<','<<mask<<','<<stationary<<','<<point;
            for(int j=0;j<3;++j) out<<','<<(maxs[j]-mins[j])*0.5f;
            out<<','<<std::sqrt(range)<<','<<unsigned(hit.kind)<<','<<hit.fraction<<','<<stats.staticCandidates
               <<','<<stats.staticTriangles<<','<<stats.cacheHits<<','<<stats.cacheMisses<<','<<stats.candidateGenerationMs
               <<','<<stats.reconstructionMs<<','<<stats.triangleMs<<','<<stats.totalMs<<'\n';
        }
    }
    out.fraction=hit.fraction;
    out.normal[0]=hit.normal.x; out.normal[1]=hit.normal.y; out.normal[2]=hit.normal.z;
    // T5's two additional surface types have no IW3 equivalents. Follow the
    // existing T4 adapter's flesh and foliage mappings at the boundary.
    unsigned surface=hit.surface;
    const unsigned type=(surface&SURF_TYPE_MASK)>>SURF_TYPE_SHIFT;
    if(hit.kind!=T5Sweep::Hit::Kind::None)
    {
        unsigned mapped=type;
        if(type==T5PlayerType) mapped=T5FleshType;
        else if(type==T5TallGrassType) mapped=T5FoliageType;
        else if(type>=SURF_TYPECOUNT)
        {
            out.fraction=0; out.startsolid=out.allsolid=true;
            out.hitType=TRACE_HITTYPE_ENTITY; out.hitId=ENTITYNUM_WORLD;
            return false;
        }
        surface=(surface&~unsigned(SURF_TYPE_MASK))|(mapped<<SURF_TYPE_SHIFT);
    }
    out.surfaceFlags=int(surface); out.contents=int(hit.contents);
    out.startsolid=hit.startSolid; out.allsolid=hit.allSolid;
    out.walkable=hit.normal.z>=0.7f;
    if(hit.kind!=T5Sweep::Hit::Kind::None)
    { out.hitType=TRACE_HITTYPE_ENTITY; out.hitId=ENTITYNUM_WORLD; }
    return true;
}

unsigned T5GameplayWorld::ModelCount() const
{
    const auto *map=clip.As<T5::clipMap_t>();
    return map && map->cmodels && map->numSubModels<4095 ? map->numSubModels : 0;
}

bool T5GameplayWorld::IsInlineBrush(unsigned model) const
{
    const auto *clipMap=clip.As<T5::clipMap_t>();
    const auto *w=graphics.As<T5::GfxWorld>();
    if(!model || model>=ModelCount() || !clipMap || !w || !w->models || w->modelCount<=0 ||
       model>=unsigned(w->modelCount)) return false;
    // Native clip bounds include a small padding around the graphics bounds.
    // Require agreement before sharing an index across the two native tables.
    const auto &c=clipMap->cmodels[model];
    const auto &b=w->models[model];
    for(int i=0;i<3;++i)
        if(!std::isfinite(b.bounds[0][i]) || !std::isfinite(b.bounds[1][i]) ||
           std::fabs(c.mins[i]-b.bounds[0][i])>2 || std::fabs(c.maxs[i]-b.bounds[1][i])>2) return false;
    return true;
}

bool T5GameplayWorld::HasDrawableBrush(unsigned model) const
{
    const auto *w=graphics.As<T5::GfxWorld>();
    if(!IsInlineBrush(model)) return false;
    const auto &b=w->models[model];
    return w->surfaceCount>0 && b.surfaceCount && uint64_t(b.startSurfIndex)+b.surfaceCount<=unsigned(w->surfaceCount);
}

void T5GameplayWorld::LogBrushMetadata(unsigned model) const
{
    const auto *clipMap=clip.As<T5::clipMap_t>();
    const auto *w=graphics.As<T5::GfxWorld>();
    if(!clipMap || !clipMap->cmodels || model>=clipMap->numSubModels) return;
    const auto &c=clipMap->cmodels[model];
    const bool hasGraphics=w && w->models && w->modelCount>0 && model<unsigned(w->modelCount);
    const unsigned surfaces=hasGraphics ? w->models[model].surfaceCount : 0;
    const unsigned contents=unsigned(c.leaf.brushContents|c.leaf.terrainContents);
    float start[3],end[3],zero[3]{};
    for(int i=0;i<3;++i) start[i]=end[i]=(c.mins[i]+c.maxs[i])*0.5f;
    start[0]=c.mins[0]-8; end[0]=c.maxs[0]+8;
    trace_t hit{};
    const bool tested=contents && Trace(hit,start,zero,zero,end,int(contents),model);
    Com_Printf(CON_CHANNEL_SERVER,
        "T5 brush metadata model=%u clipCount=%u graphicsCount=%d surfaces=%u contents=0x%08x "
        "clipBounds=[%.1f %.1f %.1f]-[%.1f %.1f %.1f] "
        "graphicsBounds=[%.1f %.1f %.1f]-[%.1f %.1f %.1f].\n",
        model,clipMap->numSubModels,w?w->modelCount:0,surfaces,
        unsigned(c.leaf.brushContents|c.leaf.terrainContents),
        c.mins[0],c.mins[1],c.mins[2],c.maxs[0],c.maxs[1],c.maxs[2],
        hasGraphics?w->models[model].bounds[0][0]:0,hasGraphics?w->models[model].bounds[0][1]:0,
        hasGraphics?w->models[model].bounds[0][2]:0,hasGraphics?w->models[model].bounds[1][0]:0,
        hasGraphics?w->models[model].bounds[1][1]:0,hasGraphics?w->models[model].bounds[1][2]:0);
    Com_Printf(CON_CHANNEL_SERVER,"T5 brush probe model=%u aligned=%d tested=%d fraction=%.6f startsolid=%d contents=0x%08x.\n",
               model,IsInlineBrush(model),tested,hit.fraction,hit.startsolid,unsigned(hit.contents));
}

bool T5GameplayWorld::ModelBounds(unsigned model,float *mins,float *maxs) const
{
    const auto *map=clip.As<T5::clipMap_t>();
    if(!map || !mins || !maxs || model>=ModelCount()) return false;
    for(int i=0;i<3;++i)
    {
        mins[i]=map->cmodels[model].mins[i];
        maxs[i]=map->cmodels[model].maxs[i];
    }
    return true;
}

namespace
{
    // Publishing a fully loaded owner makes the same world available to both
    // trace paths. A query retains its snapshot across a concurrent End().
    std::shared_ptr<T5GameplayWorld> sessionWorld;
    std::mutex sessionMutex;
}

bool T5GameplaySession::Describe(const std::string &mapName,Descriptor &out,std::string &error)
{
    const auto config=DBT5OatAssetProvider::MapSessionConfig(mapName);
    const auto *entry=T5ReviewedMaps::Find(mapName);
    if(!config || config->mode!="multiplayer" || !entry)
    {
        error="No IW3 multiplayer compatibility profile for this T5 map";
        return false;
    }
    out=Descriptor{};
    out.map=*config;
    out.levelScript=entry->levelScript;
    out.gameplayZone=entry->gameplayZone;
    JsgOwnership::Request request;
    request.world=JsgOwnership::Title::T5;
    // The implemented compatibility profile owns these domains explicitly.
    request.controller=JsgOwnership::Title::IW3;
    request.weapon=JsgOwnership::Title::IW3;
    if(!JsgOwnership::Resolve(request,out.ownership,error)) return false;
    error.clear();
    return true;
}

bool T5GameplaySession::Begin(const std::string &mapName,std::string &error)
{
    std::lock_guard<std::mutex> lock(sessionMutex);
    if(std::atomic_load(&sessionWorld)) { error="A T5 world is already bound"; return false; }
    Descriptor descriptor;
    if(!Describe(mapName,descriptor,error)) return false;
    auto world=std::make_shared<T5GameplayWorld>();
    if(!world->Load(descriptor.map.mapName,error)) return false;
    std::atomic_store(&sessionWorld,std::move(world));
    Com_Printf(CON_CHANNEL_SERVER,"JSG world %s: %s. Gameplay rules and equipment resolve independently from the selected world.\n",
              descriptor.map.mapName.c_str(),JsgOwnership::Describe(descriptor.ownership).c_str());
    return true;
}

void T5GameplaySession::End()
{
    std::lock_guard<std::mutex> lock(sessionMutex);
    const auto world=std::atomic_load(&sessionWorld);
    if(world && world->GameplayClipMap() && cm.nodes==world->GameplayClipMap()->nodes)
        cm={}; // The caller has stopped map readers before ending the session.
    std::atomic_store(&sessionWorld,std::shared_ptr<T5GameplayWorld>{});
}

bool T5GameplaySession::Active() { return bool(std::atomic_load(&sessionWorld)); }

bool JSG_T5IsGameplayWorld() { return T5GameplaySession::Active(); }
const void *JSG_T5GameplayWorldIdentity() { return std::atomic_load(&sessionWorld).get(); }

std::shared_ptr<const T5GameplayWorld> T5GameplaySession::Snapshot()
{
    return std::atomic_load(&sessionWorld);
}

static thread_local unsigned long long t5ThreadTraceCount=0;
unsigned long long JSG_T5ThreadTraceCount() { return t5ThreadTraceCount; }

bool JSG_T5TraceWorld(trace_t &result,const float *start,const float *end,
                      const float *mins,const float *maxs,unsigned model,int mask)
{
    // The temporary capsule remains with the existing trace code. Native
    // inline models are queried in the local space supplied by the caller.
    if(model==4095) return false;
    const auto world=std::atomic_load(&sessionWorld);
    if(!world) return false;
    ++t5ThreadTraceCount;
    trace_t hit{};
    if(!world->Trace(hit,start,mins,maxs,end,mask,model))
    {
        // A malformed native query must never become an unobstructed trace.
        result=hit;
        return true;
    }
    const bool startSolid=result.startsolid || hit.startsolid;
    const bool allSolid=result.allsolid || hit.allsolid;
    if(hit.fraction<result.fraction) result=hit;
    result.startsolid=startSolid;
    result.allsolid=allSolid;
    T5PredictionProbe::WorldTrace(start,end,mins,maxs,model,mask,result);
    return true;
}

bool JSG_T5WorldPointContents(const float *point,unsigned model,int &contents)
{
    const auto world=std::atomic_load(&sessionWorld);
    if(!world) return false;
    const float zero[3]{};
    if(model==4095)
    {
        // The temporary capsule has no leaf-brush node. Test it through the
        // existing capsule position path and recover its linked contents.
        trace_t trace{};
        CM_BoxTrace(&trace,point,point,zero,zero,model,-1);
        cbrush_t *brush=nullptr;
        cmodel_t *box=nullptr;
        CM_GetBox(&brush,&box);
        contents=trace.startsolid ? brush->contents : 0;
        return true;
    }
    trace_t hit{};
    if(!world->Trace(hit,point,zero,zero,point,-1,model))
        Com_Error(ERR_DROP,"Invalid native T5 point contents query");
    contents=hit.startsolid || hit.allsolid ? hit.contents : 0;
    return true;
}
