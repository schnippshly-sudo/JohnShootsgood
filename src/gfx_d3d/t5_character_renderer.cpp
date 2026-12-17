#define NOMINMAX
#include "t5_character_scene.h"
#include "t5_character_assets.h"
#include "t5_native_pose.h"
#include "t5_native_images.h"
#define XBlock T5OatZoneBlock
#include <Game/T5/T5.h>
#undef XBlock
#include <d3dx9.h>
#include <qcommon/com_pack.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace
{
using Microsoft::WRL::ComPtr;
using Frames=std::array<T5CharacterFrame,T5_CHARACTER_CAPACITY>;
std::array<Frames,4> queued{};
std::array<unsigned,4> queuedCount{};

struct Vertex { float x,y,z,nx,ny,nz,u,v; };
constexpr DWORD VertexFvf=D3DFVF_XYZ|D3DFVF_NORMAL|D3DFVF_TEX1;
struct Surface
{
    unsigned vertices=0,triangles=0;
    ComPtr<IDirect3DIndexBuffer9> indices;
    ComPtr<IDirect3DBaseTexture9> texture;
    DBT5AssetView material;
};
struct Clip
{
    DBT5AssetView asset;
    T5NativePose pose;
    float frequency=1;
    std::string name;
};
struct Actor
{
    int lastTime=-1, transitionTime=0, firstTime=-1;
    int lastLogged=-1;
    bool queriedVisible=false;
    float phase=0;
    float origin[3]{};
    Clip *clip=nullptr;
    std::vector<T5BonePose> previous,local,world,blended;
    T5SkinnedSurfaces skin;
    std::vector<ComPtr<IDirect3DVertexBuffer9>> vertices;
};
void Require(bool condition,const char *message)
{
    if(!condition) throw std::runtime_error(message);
}
std::filesystem::path OutputDirectory()
{
    if(const char *out=std::getenv("JSG_T5_CHARACTER_OUTPUT"); out && *out)
        return std::filesystem::path(out);
    const char *base=std::getenv("LOCALAPPDATA");
    return (base?std::filesystem::path(base):std::filesystem::temp_directory_path())/
           "CODmashup"/"JSG"/"T5Characters";
}
struct Renderer
{
    IDirect3DDevice9 *device;
    std::shared_ptr<T5CharacterAssets> assets;
    DBT5AssetView modelView;
    const T5::XModel *model=nullptr;
    std::unique_ptr<T5NativeImages> images;
    ComPtr<IDirect3DVertexShader9> vertexShader;
    ComPtr<IDirect3DPixelShader9> pixelShader;
    std::vector<Surface> surfaces;
    std::map<std::string,std::unique_ptr<Clip>> clips;
    std::map<unsigned,Actor> actors;
    std::array<Clip*,5> selected{};
    std::ofstream log;
    bool rasterDiagnosticDone=false;
    float footOffset=0,bindMinZ=0,bindMaxZ=0;

    explicit Renderer(IDirect3DDevice9 *d):device(d)
    {
        std::filesystem::create_directories(OutputDirectory());
        log.open(OutputDirectory()/"runtime.log",std::ios::app);
        // The common scene uses programmable D3D9 rendering. Supply a small
        // shader for the shared CPU-skinned vertex stream.
        static const char shader[]=
            "row_major float4x4 mvp:register(c0);"
            "row_major float4x4 world:register(c4);"
            "struct V { float4 p:POSITION0; float3 n:NORMAL0; float2 uv:TEXCOORD0; };"
            "struct P { float4 p:POSITION0; float2 uv:TEXCOORD0; float light:TEXCOORD1; };"
            "P vs(V v) { P o; o.p=mul(v.p,mvp); o.uv=v.uv;"
            "float3 n=normalize(mul(float4(v.n,0),world).xyz);"
            "o.light=0.35+0.65*saturate(dot(n,normalize(float3(-0.3,-0.4,0.85)))); return o; }"
            "sampler2D tex:register(s0); float4 ps(P p):COLOR0 {"
            "return float4(tex2D(tex,p.uv).rgb*p.light,1); }";
        auto compile=[&](const char *entry,const char *profile,ComPtr<ID3DXBuffer> &code) {
            ComPtr<ID3DXBuffer> errors;
            const HRESULT hr=D3DXCompileShader(shader,sizeof(shader)-1,nullptr,nullptr,entry,profile,
                D3DXSHADER_PACKMATRIX_ROWMAJOR,code.GetAddressOf(),errors.GetAddressOf(),nullptr);
            if(FAILED(hr))
                throw std::runtime_error(errors?static_cast<const char*>(errors->GetBufferPointer()):"Character shader compilation failed");
        };
        ComPtr<ID3DXBuffer> vs,ps;
        compile("vs","vs_2_0",vs); compile("ps","ps_2_0",ps);
        Require(SUCCEEDED(device->CreateVertexShader(static_cast<const DWORD*>(vs->GetBufferPointer()),
            vertexShader.GetAddressOf())),"Create character vertex shader");
        Require(SUCCEEDED(device->CreatePixelShader(static_cast<const DWORD*>(ps->GetBufferPointer()),
            pixelShader.GetAddressOf())),"Create character pixel shader");
        std::string error;
        assets=T5CharacterAssets::Acquire(error);
        if(!assets) throw std::runtime_error(error);
        Require(assets->Resolve(T5::ASSET_TYPE_XMODEL,"c_usa_cia_mp_body_standard",modelView,error),
                error.empty()?"Cannot resolve native character":error.c_str());
        model=modelView.As<T5::XModel>();
        Require(model && model->numLods && model->surfs && model->materialHandles,"Invalid native character model");
        images=std::make_unique<T5NativeImages>(device,assets->Installation(),OutputDirectory());
        const auto &lod=model->lodInfo[0];
        Require(lod.numsurfs && unsigned(lod.surfIndex)+lod.numsurfs<=model->numsurfs,"Invalid character LOD");
        for(unsigned k=0;k<lod.numsurfs;++k)
        {
            const unsigned index=lod.surfIndex+k;
            const auto &src=model->surfs[index];
            Surface surf;
            surf.vertices=src.vertCount; surf.triangles=src.triCount;
            Require(surf.vertices && surf.triangles && src.triIndices,"Invalid character surface");
            unsigned maxIndex=0,nondegenerate=0;
            for(unsigned t=0;t<surf.triangles;++t)
            {
                const auto &tri=src.triIndices[t];
                for(unsigned c=0;c<3;++c) maxIndex=(std::max)(maxIndex,unsigned(tri.i[c]));
                if(tri.i[0]!=tri.i[1] && tri.i[1]!=tri.i[2] && tri.i[0]!=tri.i[2]) ++nondegenerate;
            }
            Require(maxIndex<surf.vertices,"Invalid character triangle index");
            log<<"indices surface="<<k<<" stride="<<sizeof(T5::XSurfaceTri16)<<" max="<<maxIndex
               <<" triangles="<<surf.triangles<<" nondegenerate="<<nondegenerate<<'\n';
            if(src.verts0)
                for(unsigned v=0;v<surf.vertices;++v)
                {
                    const float z=src.verts0[v].xyz.z;
                    bindMinZ=(std::min)(bindMinZ,z); bindMaxZ=(std::max)(bindMaxZ,z);
                }
            const UINT bytes=surf.triangles*sizeof(T5::XSurfaceTri16);
            Require(SUCCEEDED(device->CreateIndexBuffer(bytes,D3DUSAGE_WRITEONLY,D3DFMT_INDEX16,D3DPOOL_MANAGED,
                    surf.indices.GetAddressOf(),nullptr)),"Create character indices");
            void *dst=nullptr;
            Require(SUCCEEDED(surf.indices->Lock(0,bytes,&dst,0)),"Lock character indices");
            std::memcpy(dst,src.triIndices,bytes);
            surf.indices->Unlock();
            const auto *reference=model->materialHandles[index];
            const T5::Material *mat=nullptr;
            if(reference && reference->info.name)
            {
                std::string name=reference->info.name;
                if(!name.empty() && name[0]==',') name.erase(0,1);
                if(assets->Resolve(T5::ASSET_TYPE_MATERIAL,name,surf.material,error))
                    mat=surf.material.As<T5::Material>();
                else log<<"material "<<name<<" "<<error<<'\n';
            }
            log<<"surface="<<k<<" material="<<(mat && mat->info.name?mat->info.name:"<unresolved>")
               <<" textures="<<(mat?unsigned(mat->textureCount):0)<<'\n';
            if(mat && mat->textureTable)
                for(unsigned t=0;t<mat->textureCount;++t)
                {
                    const auto &entry=mat->textureTable[t];
                    if(entry.semantic!=T5::TS_COLOR_MAP || !entry.u.image || !entry.u.image->name) continue;
                    std::string name=entry.u.image->name;
                    if(!name.empty() && name[0]==',') name.erase(0,1);
                    DBT5AssetView image;
                    if(assets->Resolve(T5::ASSET_TYPE_IMAGE,name,image,error))
                    {
                        try { surf.texture=images->Upload(image).texture; }
                        catch(const std::exception &e) { log<<"image "<<name<<" "<<e.what()<<'\n'; }
                    }
                    else log<<"image "<<name<<" "<<error<<'\n';
                    break;
                }
            surfaces.push_back(std::move(surf));
        }
        images->FlushInventory();
        selected[0]=LoadClip("pb_hold_idle");
        selected[1]=LoadClip("pb_crouch_hold_idle");
        Require(selected[0] && selected[1],"Native character idle clips unavailable");
        // Select general locomotion clips from the native archive.
        std::vector<std::string> candidates,airborne;
        for(const auto &zone:assets->Provider().ListZones("jsg_character_assets"))
            for(const auto &record:assets->Provider().EnumerateAssets(zone.zoneId))
            {
                if(record.identity.generationAssetType==T5::ASSET_TYPE_XANIMPARTS && !record.referenceOnly &&
                   record.rootReadable && (record.rawName.rfind("pb_jump_",0)==0 ||
                   record.rawName.rfind("pb_runjump_",0)==0)) airborne.push_back(record.rawName);
                if(record.identity.generationAssetType==T5::ASSET_TYPE_XANIMPARTS && !record.referenceOnly &&
                   record.rootReadable && record.rawName.rfind("pb_",0)==0 &&
                   (record.rawName.rfind("pb_run_",0)==0 || record.rawName.rfind("pb_walk_",0)==0 ||
                    record.rawName.rfind("pb_crouch_run_",0)==0 || record.rawName.rfind("pb_crouch_walk_",0)==0 ||
                    record.rawName.rfind("pb_combatrun_",0)==0 || record.rawName.rfind("pb_crouch_combatrun_",0)==0 ||
                    record.rawName.find("unarmed")!=std::string::npos) &&
                   record.rawName.find("forward")!=std::string::npos &&
                   (record.rawName.find("run")!=std::string::npos || record.rawName.find("walk")!=std::string::npos))
                    candidates.push_back(record.rawName);
            }
        std::sort(candidates.begin(),candidates.end());
        bool authoredNotify[2]={false,false};
        unsigned examined[2]={0,0};
        for(const auto &name:candidates)
        {
            const unsigned slot=name.find("crouch")!=std::string::npos?3:2;
            const unsigned group=slot-2;
            if(authoredNotify[group] || examined[group]>=24) continue;
            ++examined[group];
            DBT5AssetView view; std::string error;
            if(!assets->Resolve(T5::ASSET_TYPE_XANIMPARTS,name,view,error)) continue;
            const auto *parts=view.As<T5::XAnimParts>();
            bool hasNotify=false;
            if(parts && parts->bLoop && parts->notify)
                for(unsigned i=0;i<parts->notifyCount;++i)
                {
                    std::string event;
                    if(assets->Provider().ReadScriptString(view,parts->notify[i].name,event,error) && event!="end")
                    { hasNotify=true; break; }
                }
            if((hasNotify || !selected[slot]) && LoadClip(name))
            {
                Clip *candidate=LoadClip(name);
                if(!selected[slot]) selected[slot]=candidate;
                if(hasNotify)
                {
                    selected[slot]=candidate; authoredNotify[group]=true;
                    std::vector<T5PoseNotify> events;
                    if(candidate->pose.Notifies(0,1,events,error))
                        for(const auto &event:events) if(event.name!="end")
                            log<<"locomotion notification clip="<<name<<" event="<<event.name<<" phase="<<event.time<<'\n';
                    if(candidate->pose.Notifies(0.7f,1.3f,events,error))
                        for(const auto &event:events)
                            log<<"notification loop interval clip="<<name<<" event="<<event.name<<" phase="<<event.time<<'\n';
                }
            }
            if(authoredNotify[0] && authoredNotify[1]) break;
        }
        if(!selected[2]) selected[2]=selected[0];
        if(!selected[3]) selected[3]=selected[1];
        std::sort(airborne.begin(),airborne.end());
        for(const auto &name:airborne) if((selected[4]=LoadClip(name))) break;
        // Entity origins are at the feet. Some native models use a higher
        // local origin, so align the authored bind geometry to the floor.
        footOffset=bindMinZ < -1 ? -bindMinZ : 0;
        log<<"model="<<modelView.handle.identity.normalizedName<<" zone="<<modelView.handle.zoneId
           <<" surfaces="<<surfaces.size()<<" clips="<<selected[0]->name<<","<<selected[1]->name<<","
           <<selected[2]->name<<","<<selected[3]->name<<" shading=diffuse_shader"
           <<" bindZ="<<bindMinZ<<","<<bindMaxZ<<" footOffset="<<footOffset<<"\n";
        log.flush();
    }
    Clip *LoadClip(const std::string &name)
    {
        auto found=clips.find(name);
        if(found!=clips.end()) return found->second.get();
        auto clip=std::make_unique<Clip>(); std::string error;
        if(!assets->Resolve(T5::ASSET_TYPE_XANIMPARTS,name,clip->asset,error) ||
           !clip->pose.Bind(assets->Provider(),modelView,clip->asset,error))
        { log<<"clip "<<name<<" "<<error<<'\n'; return nullptr; }
        const auto *parts=clip->asset.As<T5::XAnimParts>();
        clip->frequency=parts->frequency>0?parts->frequency:1.f;
        clip->name=name;
        auto *result=clip.get();
        clips.emplace(name,std::move(clip));
        return result;
    }
    void Draw(const T5WorldCamera &camera,const T5CharacterFrame &frame,unsigned client)
    {
        if(frame.entity<0 || frame.entity>=int(T5_CHARACTER_CAPACITY) || !camera.gameplayView) return;
        Actor &a=actors[client*T5_CHARACTER_CAPACITY+unsigned(frame.entity)];
        const int elapsed=a.lastTime<0?0:frame.time-a.lastTime;
        const bool reset=a.lastTime<0 || elapsed<0 || elapsed>2000;
        if(reset) a.firstTime=frame.time;
        float speed=0;
        if(!reset && elapsed>0)
        {
            const float x=frame.origin[0]-a.origin[0],y=frame.origin[1]-a.origin[1];
            speed=std::sqrt(x*x+y*y)*1000.f/elapsed;
        }
        Clip *clip=frame.airborne && selected[4]?selected[4]:selected[(frame.crouched?1:0)+(speed>20?2:0)];
        if(reset) { a.phase=0; a.clip=nullptr; a.previous.clear(); }
        if(a.clip!=clip)
        {
            a.previous=a.local; a.transitionTime=frame.time; a.phase=0; a.clip=clip;
        }
        const float oldPhase=a.phase;
        if(!reset) a.phase+=float(elapsed)*0.001f*clip->frequency;
        std::string error;
        if(!clip->pose.Sample(a.phase,a.local,error)) return;
        const float blend=std::clamp(float(frame.time-a.transitionTime)/150.f,0.f,1.f);
        const auto *local=&a.local;
        if(blend<1 && T5NativePose::Blend(a.previous,a.local,blend,a.blended)) local=&a.blended;
        if(!clip->pose.ModelSpace(*local,a.world,error) || !clip->pose.SkinVertices(0,a.world,a.skin,error))
        { log<<"skin "<<error<<'\n'; return; }
        if(!reset && a.phase>oldPhase)
        {
            std::vector<T5PoseNotify> events;
            if(clip->pose.Notifies(oldPhase,a.phase,events,error))
                for(const auto &event:events) log<<"notify entity="<<frame.entity<<" "<<event.name<<" phase="<<event.time<<'\n';
        }
        a.lastTime=frame.time; std::copy_n(frame.origin,3,a.origin);
        if(a.vertices.size()!=surfaces.size()) a.vertices.resize(surfaces.size());

        constexpr float rad=3.14159265358979323846f/180.f;
        const float yaw=frame.angles[1]*rad,c=std::cos(yaw),s=std::sin(yaw);
        D3DXMATRIX world(c,s,0,0,-s,c,0,0,0,0,1,0,frame.origin[0],frame.origin[1],frame.origin[2]+footOffset,1);
        const auto &ax=camera.viewAxis;
        D3DXVECTOR3 eye(camera.position[0],camera.position[1],camera.position[2]);
        D3DXVECTOR3 dir(ax[0][0],ax[0][1],ax[0][2]),right(-ax[1][0],-ax[1][1],-ax[1][2]),up(ax[2][0],ax[2][1],ax[2][2]);
        D3DXMATRIX view(right.x,up.x,dir.x,0,right.y,up.y,dir.y,0,right.z,up.z,dir.z,0,
            -D3DXVec3Dot(&eye,&right),-D3DXVec3Dot(&eye,&up),-D3DXVec3Dot(&eye,&dir),1),proj;
        D3DXMatrixPerspectiveLH(&proj,2*camera.nearClip*camera.tanHalfFovX,
            2*camera.nearClip*camera.tanHalfFovY,camera.nearClip,camera.farClip);
        D3DXMATRIX mvp;
        D3DXMatrixMultiply(&mvp,&world,&view); D3DXMatrixMultiply(&mvp,&mvp,&proj);
        if(!rasterDiagnosticDone && std::getenv("JSG_T5_RASTER_DIAGNOSTIC"))
        {
            rasterDiagnosticDone=true;
            D3DVIEWPORT9 vp{}; device->GetViewport(&vp);
            ComPtr<IDirect3DStateBlock9> saved;
            ComPtr<IDirect3DQuery9> q;
            if(SUCCEEDED(device->CreateStateBlock(D3DSBT_ALL,saved.GetAddressOf())) && SUCCEEDED(saved->Capture()) &&
               SUCCEEDED(device->CreateQuery(D3DQUERYTYPE_OCCLUSION,q.GetAddressOf())))
            {
                struct ScreenVertex { float x,y,z,rhw; DWORD color; };
                const ScreenVertex tri[]={{float(vp.X+20),float(vp.Y+20),0.5f,1,0xffff00ff},
                    {float(vp.X+120),float(vp.Y+20),0.5f,1,0xffff00ff},
                    {float(vp.X+20),float(vp.Y+120),0.5f,1,0xffff00ff}};
                device->SetVertexShader(nullptr); device->SetPixelShader(nullptr);
                device->SetFVF(D3DFVF_XYZRHW|D3DFVF_DIFFUSE);
                device->SetTexture(0,nullptr);
                device->SetTextureStageState(0,D3DTSS_COLOROP,D3DTOP_SELECTARG1);
                device->SetTextureStageState(0,D3DTSS_COLORARG1,D3DTA_DIFFUSE);
                device->SetTextureStageState(1,D3DTSS_COLOROP,D3DTOP_DISABLE);
                device->SetRenderState(D3DRS_LIGHTING,FALSE); device->SetRenderState(D3DRS_ZENABLE,FALSE);
                device->SetRenderState(D3DRS_CULLMODE,D3DCULL_NONE);
                device->SetRenderState(D3DRS_COLORWRITEENABLE,15);
                device->SetRenderState(D3DRS_STENCILENABLE,FALSE);
                device->SetRenderState(D3DRS_SCISSORTESTENABLE,FALSE);
                device->SetRenderState(D3DRS_ALPHATESTENABLE,FALSE);
                device->SetRenderState(D3DRS_ALPHABLENDENABLE,FALSE);
                q->Issue(D3DISSUE_BEGIN);
                HRESULT draw=device->DrawPrimitiveUP(D3DPT_TRIANGLELIST,1,tri,sizeof(ScreenVertex));
                q->Issue(D3DISSUE_END);
                DWORD pixels=0; HRESULT result; const auto deadline=std::chrono::steady_clock::now()+std::chrono::milliseconds(100);
                do { result=q->GetData(&pixels,sizeof(pixels),D3DGETDATA_FLUSH); }
                while(result==S_FALSE && std::chrono::steady_clock::now()<deadline);
                log<<"screen diagnostic viewport="<<vp.X<<","<<vp.Y<<","<<vp.Width<<","<<vp.Height
                   <<" draw="<<uint32_t(draw)<<" query="<<uint32_t(result)<<" pixels="<<pixels<<'\n';
                saved->Apply();
            }
            size_t inView=0,total=0,insideX=0,insideY=0,insideZ=0; float minW=1e30f,maxW=-1e30f;
            float lo[3]={1e30f,1e30f,1e30f},hi[3]={-1e30f,-1e30f,-1e30f};
            for(const auto &surface:a.skin) for(const auto &vertex:surface)
            {
                D3DXVECTOR3 p(vertex.position); D3DXVECTOR4 clip;
                D3DXVec3Transform(&clip,&p,&mvp); ++total;
                for(unsigned j=0;j<3;++j) { lo[j]=(std::min)(lo[j],vertex.position[j]); hi[j]=(std::max)(hi[j],vertex.position[j]); }
                minW=(std::min)(minW,clip.w); maxW=(std::max)(maxW,clip.w);
                if(std::abs(clip.x)<=clip.w) ++insideX;
                if(std::abs(clip.y)<=clip.w) ++insideY;
                if(clip.z>=0 && clip.z<=clip.w) ++insideZ;
                if(clip.w>0 && std::abs(clip.x)<=clip.w && std::abs(clip.y)<=clip.w && clip.z>=0 && clip.z<=clip.w) ++inView;
            }
            log<<"clip diagnostic inView="<<inView<<" total="<<total<<" w="<<minW<<","<<maxW
               <<" xyz="<<lo[0]<<","<<lo[1]<<","<<lo[2]<<".."<<hi[0]<<","<<hi[1]<<","<<hi[2]
               <<" insideXYZ="<<insideX<<","<<insideY<<","<<insideZ<<'\n';
        }
        Require(SUCCEEDED(device->SetVertexShader(vertexShader.Get())) &&
            SUCCEEDED(device->SetPixelShader(pixelShader.Get())) &&
            SUCCEEDED(device->SetVertexShaderConstantF(0,&mvp._11,4)) &&
            SUCCEEDED(device->SetVertexShaderConstantF(4,&world._11,4)) &&
            SUCCEEDED(device->SetFVF(VertexFvf)),"Bind character shader");
        device->SetStreamSourceFreq(0,1); device->SetStreamSourceFreq(1,1);
        device->SetRenderState(D3DRS_CLIPPING,TRUE);
        const bool noDepth=std::getenv("JSG_T5_CHARACTER_NO_DEPTH")!=nullptr;
        device->SetRenderState(D3DRS_ZENABLE,noDepth?FALSE:TRUE); device->SetRenderState(D3DRS_ZWRITEENABLE,TRUE);
        device->SetRenderState(D3DRS_ZFUNC,D3DCMP_LESSEQUAL);
        device->SetRenderState(D3DRS_COLORWRITEENABLE,15);
        device->SetRenderState(D3DRS_STENCILENABLE,FALSE); device->SetRenderState(D3DRS_SCISSORTESTENABLE,FALSE);
        device->SetRenderState(D3DRS_FOGENABLE,FALSE);
        device->SetRenderState(D3DRS_VERTEXBLEND,D3DVBF_DISABLE);
        device->SetRenderState(D3DRS_INDEXEDVERTEXBLENDENABLE,FALSE);
        device->SetRenderState(D3DRS_CLIPPLANEENABLE,0);
        device->SetRenderState(D3DRS_FILLMODE,D3DFILL_SOLID);
        device->SetRenderState(D3DRS_MULTISAMPLEMASK,0xffffffff);
        device->SetRenderState(D3DRS_ALPHABLENDENABLE,FALSE); device->SetRenderState(D3DRS_ALPHATESTENABLE,FALSE);
        device->SetRenderState(D3DRS_CULLMODE,D3DCULL_NONE); device->SetRenderState(D3DRS_LIGHTING,TRUE);
        D3DMATERIAL9 material{}; material.Diffuse={1,1,1,1}; material.Ambient={1,1,1,1}; device->SetMaterial(&material);
        D3DLIGHT9 light{}; light.Type=D3DLIGHT_DIRECTIONAL; light.Direction={0.3f,0.4f,-0.85f};
        light.Diffuse={0.75f,0.75f,0.75f,1}; device->SetLight(0,&light); device->LightEnable(0,TRUE);
        device->SetRenderState(D3DRS_AMBIENT,0x00505050);
        device->SetTextureStageState(0,D3DTSS_COLORARG1,D3DTA_TEXTURE);
        device->SetTextureStageState(0,D3DTSS_COLORARG2,D3DTA_DIFFUSE);
        device->SetTextureStageState(1,D3DTSS_COLOROP,D3DTOP_DISABLE);
        ComPtr<IDirect3DQuery9> query;
        const float dx=frame.origin[0]-camera.position[0],dy=frame.origin[1]-camera.position[1],dz=frame.origin[2]-camera.position[2];
        const float distanceSquared=dx*dx+dy*dy+dz*dz;
        if(!a.queriedVisible && frame.time-a.firstTime>3000 && distanceSquared>80*80 && distanceSquared<200*200 &&
           std::getenv("JSG_T5_CHARACTER_OUTPUT") &&
           SUCCEEDED(device->CreateQuery(D3DQUERYTYPE_OCCLUSION,query.GetAddressOf())))
        { query->Issue(D3DISSUE_BEGIN); a.queriedVisible=true; }
        unsigned draws=0;
        for(size_t k=0;k<surfaces.size() && k<a.skin.size();++k)
        {
            auto &surf=surfaces[k]; auto &vb=a.vertices[k];
            if(a.skin[k].size()!=surf.vertices) continue;
            const UINT bytes=surf.vertices*sizeof(Vertex);
            if(!vb && FAILED(device->CreateVertexBuffer(bytes,D3DUSAGE_WRITEONLY,VertexFvf,D3DPOOL_MANAGED,vb.GetAddressOf(),nullptr))) continue;
            Vertex *out=nullptr;
            if(FAILED(vb->Lock(0,bytes,reinterpret_cast<void**>(&out),0))) continue;
            for(unsigned n=0;n<surf.vertices;++n)
            {
                const auto &v=a.skin[k][n]; auto &dst=out[n];
                dst.x=v.position[0]; dst.y=v.position[1]; dst.z=v.position[2];
                const float scale=float((v.normal>>24)+192)/32385.f;
                dst.nx=(float(v.normal&255)-127)*scale;
                dst.ny=(float((v.normal>>8)&255)-127)*scale;
                dst.nz=(float((v.normal>>16)&255)-127)*scale;
                float uv[2]; Vec2UnpackTexCoords(PackedTexCoords(v.texCoord),uv); dst.u=uv[0]; dst.v=uv[1];
            }
            vb->Unlock();
            device->SetTextureStageState(0,D3DTSS_COLOROP,surf.texture?D3DTOP_MODULATE:D3DTOP_SELECTARG2);
            device->SetTexture(0,surf.texture.Get()); device->SetStreamSource(0,vb.Get(),0,sizeof(Vertex));
            device->SetIndices(surf.indices.Get());
            if(SUCCEEDED(device->DrawIndexedPrimitive(D3DPT_TRIANGLELIST,0,0,surf.vertices,0,surf.triangles))) ++draws;
        }
        if(query)
        {
            query->Issue(D3DISSUE_END);
            DWORD pixels=0;
            const auto deadline=std::chrono::steady_clock::now()+std::chrono::milliseconds(100);
            HRESULT result;
            do { result=query->GetData(&pixels,sizeof(pixels),D3DGETDATA_FLUSH); }
            while(result==S_FALSE && std::chrono::steady_clock::now()<deadline);
            log<<"occlusion entity="<<frame.entity<<" speed="<<speed<<" noDepth="<<noDepth
               <<" result="<<uint32_t(result)<<" pixels="<<pixels<<'\n';
        }
        if(a.lastLogged<0 || frame.time<a.lastLogged || frame.time-a.lastLogged>=1000)
        {
            log<<"entity="<<frame.entity<<" client="<<client<<" time="<<frame.time<<" clip="<<clip->name
               <<" phase="<<a.phase<<" speed="<<speed<<" draws="<<draws<<" origin="
               <<frame.origin[0]<<","<<frame.origin[1]<<","<<frame.origin[2]
               <<" camera="<<camera.position[0]<<","<<camera.position[1]<<","<<camera.position[2];
            if(!a.skin.empty() && !a.skin[0].empty())
                log<<" vertex0="<<a.skin[0][0].position[0]<<","<<a.skin[0][0].position[1]<<","<<a.skin[0][0].position[2];
            D3DVIEWPORT9 viewport{};
            if(SUCCEEDED(device->GetViewport(&viewport)))
            {
                const D3DXVECTOR3 center(0,0,35);
                D3DXVECTOR3 projected;
                D3DXVec3Project(&projected,&center,&viewport,&proj,&view,&world);
                log<<" projected="<<projected.x<<","<<projected.y<<","<<projected.z;
            }
            log<<'\n';
            log.flush(); a.lastLogged=frame.time;
        }
    }
};
std::unique_ptr<Renderer> renderer;
IDirect3DDevice9 *failedDevice=nullptr;
}

void R_ClearT5Characters(unsigned client)
{
    if(client<queuedCount.size()) queuedCount[client]=0;
}
void R_QueueT5Character(unsigned client,const T5CharacterFrame &frame)
{
    if(client<queuedCount.size() && queuedCount[client]<T5_CHARACTER_CAPACITY)
        queued[client][queuedCount[client]++]=frame;
}
unsigned R_CopyT5Characters(unsigned client,T5CharacterFrame *frames)
{
    if(client>=queuedCount.size() || !frames) return 0;
    std::copy_n(queued[client].begin(),queuedCount[client],frames);
    return queuedCount[client];
}
void R_DrawT5Characters(IDirect3DDevice9 *device,const T5WorldCamera &camera,
                        const T5CharacterFrame *frames,unsigned count,unsigned client)
{
    if(!device || !frames || !count || device==failedDevice) return;
    if(renderer && renderer->device!=device) renderer.reset();
    try
    {
        if(!renderer) renderer=std::make_unique<Renderer>(device);
        ComPtr<IDirect3DStateBlock9> state;
        if(FAILED(device->CreateStateBlock(D3DSBT_ALL,state.GetAddressOf())) || FAILED(state->Capture())) return;
        try { for(unsigned i=0;i<count && i<T5_CHARACTER_CAPACITY;++i) renderer->Draw(camera,frames[i],client); }
        catch(...) { state->Apply(); throw; }
        state->Apply();
    }
    catch(const std::exception &e)
    {
        std::ofstream log(OutputDirectory()/"runtime.log",std::ios::app);
        log<<"character renderer failed: "<<e.what()<<'\n';
        renderer.reset(); failedDevice=device;
    }
}
void R_ReleaseT5Characters()
{
    renderer.reset(); failedDevice=nullptr;
}
