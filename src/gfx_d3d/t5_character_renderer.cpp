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
#include <qcommon/jsg_t5_appearance.h>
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

struct Vertex { float x,y,z,nx,ny,nz,u,v,tx,ty,tz,sign; };
constexpr DWORD VertexFvf=D3DFVF_XYZ|D3DFVF_NORMAL|D3DFVF_TEX2|D3DFVF_TEXCOORDSIZE4(1);
struct Surface
{
    unsigned vertices=0,triangles=0;
    unsigned alphaTest=0, cull=T5::GFXS0_CULL_NONE;
    uint32_t state0=0, state1=T5::GFXS1_DEPTHWRITE;
    bool hidden=false;
    bool normalSwizzled=false;
    ComPtr<IDirect3DIndexBuffer9> indices;
    ComPtr<IDirect3DBaseTexture9> texture;
    ComPtr<IDirect3DBaseTexture9> normal;
    ComPtr<IDirect3DBaseTexture9> specular;
    T5::MaterialTextureDefSamplerState colorSampler{},normalSampler{},specularSampler{};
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
    std::string weaponName;
    std::vector<T5BonePose> weaponWorld;
    T5SkinnedSurfaces weaponSkin;
    std::vector<ComPtr<IDirect3DVertexBuffer9>> weaponVertices;
    std::vector<T5BonePose> headWorld;
    T5SkinnedSurfaces headSkin;
    std::vector<ComPtr<IDirect3DVertexBuffer9>> headVertices;
};
struct WeaponComponent
{
    T5NativeWeaponAssets assets;
    T5NativePose pose;
    std::vector<Surface> surfaces;
};
struct ViewClip
{
    DBT5AssetView asset;
    T5NativePose hands,gun;
    float frequency=1;
    size_t weaponTag=0;
};
struct ViewWeapon
{
    T5NativeWeaponAssets assets;
    std::vector<Surface> hands,gun;
    std::map<unsigned,std::unique_ptr<ViewClip>> clips;
    std::vector<ComPtr<IDirect3DVertexBuffer9>> handVertices,gunVertices;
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
    std::shared_ptr<T5NativeImages> images;
    ComPtr<IDirect3DVertexShader9> vertexShader;
    ComPtr<IDirect3DPixelShader9> pixelShader;
    std::vector<Surface> surfaces;
    DBT5AssetView headView;
    T5NativePose headPose;
    std::vector<Surface> headSurfaces;
    std::map<std::string,std::unique_ptr<Clip>> clips;
    std::map<std::string,std::unique_ptr<WeaponComponent>> weapons;
    std::map<std::string,std::unique_ptr<ViewWeapon>> viewWeapons;
    std::map<std::string,bool> viewLogged;
    struct ViewPlayback { std::string weapon; int anim=-1,start=0; };
    std::array<ViewPlayback,4> viewPlayback{};
    std::map<unsigned,Actor> actors;
    std::array<Clip*,5> selected{};
    Clip *alert[2]{},*aim[2]{};
    std::ofstream log;
    bool rasterDiagnosticDone=false;
    float footOffset=0,bindMinZ=0,bindMaxZ=0;


    void BuildSurfaces(const DBT5AssetView &modelView,std::vector<Surface> &surfaces,float &bindMinZ,float &bindMaxZ)
    {
        const auto *model=modelView.As<T5::XModel>();
        Require(model && model->numLods && model->surfs && model->materialHandles,"Invalid native model");
        std::string error;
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
            if(mat && mat->stateBitsTable)
            {
                const unsigned entry=static_cast<unsigned char>(mat->stateBitsEntry[T5::TECHNIQUE_LIT]);
                if(entry<mat->stateBitsCount)
                {
                    const auto state=mat->stateBitsTable[entry].loadBits.raw[0];
                    surf.state0=state;
                    surf.state1=mat->stateBitsTable[entry].loadBits.raw[1];
                    if(std::getenv("JSG_T5_CHARACTER_INVENTORY"))
                        log<<"material state="<<std::hex<<surf.state0<<","<<surf.state1<<std::dec<<" technique="<<entry<<'\n';
                    surf.alphaTest=(state&T5::GFXS0_ATEST_DISABLE)?0:state&T5::GFXS0_ATEST_MASK;
                    surf.cull=mat->stateBitsTable[entry].loadBits.raw[0]&T5::GFXS0_CULL_MASK;
                }
            }
            if(mat && mat->textureTable)
                for(unsigned t=0;t<mat->textureCount;++t)
                {
                    const auto &entry=mat->textureTable[t];
                    if(std::getenv("JSG_T5_CHARACTER_INVENTORY") &&
                       (entry.semantic==T5::TS_COLOR_MAP || entry.semantic==T5::TS_NORMAL_MAP || entry.semantic==T5::TS_SPECULAR_MAP) &&
                       entry.u.image && entry.u.image->name)
                        log<<"material texture="<<entry.u.image->name<<" semantic="<<unsigned(entry.semantic)<<'\n';
                    if((entry.semantic!=T5::TS_COLOR_MAP && entry.semantic!=T5::TS_NORMAL_MAP && entry.semantic!=T5::TS_SPECULAR_MAP) ||
                       !entry.u.image || !entry.u.image->name) continue;
                    // Character materials can contain additional color maps for
                    // face paint. The first color map is the base complexion.
                    if(entry.semantic==T5::TS_COLOR_MAP && surf.texture) continue;
                    std::string name=entry.u.image->name;
                    if(!name.empty() && name[0]==',') name.erase(0,1);
                    DBT5AssetView image;
                    if(assets->Resolve(T5::ASSET_TYPE_IMAGE,name,image,error))
                    {
                        try
                        {
                            const auto &uploaded=images->Upload(image);
                            if(entry.semantic==T5::TS_COLOR_MAP)
                            { surf.texture=uploaded.texture; surf.colorSampler=entry.samplerState; }
                            else if(entry.semantic==T5::TS_NORMAL_MAP)
                            { surf.normal=uploaded.texture; surf.normalSwizzled=uploaded.format==D3DFMT_DXT5; surf.normalSampler=entry.samplerState; }
                            else { surf.specular=uploaded.texture; surf.specularSampler=entry.samplerState; }
                        }
                        catch(const std::exception &e) { log<<"image "<<name<<" "<<e.what()<<'\n'; }
                    }
                    else log<<"image "<<name<<" "<<error<<'\n';
                }
            surfaces.push_back(std::move(surf));
        }
        images->FlushInventory();
    }
    Renderer(IDirect3DDevice9 *d,const char *bodyName,const char *headName,
             std::shared_ptr<T5NativeImages> sharedImages):device(d),images(std::move(sharedImages))
    {
        std::filesystem::create_directories(OutputDirectory());
        log.open(OutputDirectory()/"runtime.log",std::ios::app);
        // The native surface stream carries skinned normals and tangents.
        static const char shader[]=
            "row_major float4x4 mvp:register(c0);"
            "row_major float4x4 world:register(c4);"
            "struct V { float4 p:POSITION0; float3 n:NORMAL0; float2 uv:TEXCOORD0; float4 t:TEXCOORD1; };"
            "struct P { float4 p:POSITION0; float2 uv:TEXCOORD0; float3 n:TEXCOORD1; float4 t:TEXCOORD2; float3 wp:TEXCOORD3; };"
            "P vs(V v) { P o; o.p=mul(v.p,mvp); o.uv=v.uv;"
            "o.n=mul(float4(v.n,0),world).xyz; o.t=float4(mul(float4(v.t.xyz,0),world).xyz,v.t.w); o.wp=mul(v.p,world).xyz; return o; }"
            "sampler2D tex:register(s0); sampler2D normalTex:register(s1); sampler2D specTex:register(s2);"
            "float4 params:register(c0); float4 eye:register(c1);"
            "float4 ps(P p):COLOR0 { float4 c=tex2D(tex,p.uv); float4 m=tex2D(normalTex,p.uv);"
            "float3 n=normalize(p.n); float3 t=normalize(p.t.xyz-n*dot(n,p.t.xyz));"
            "float3 b=cross(n,t)*p.t.w; float2 xy=lerp(m.xy,m.wy,params.y)*2-1;"
            "float3 mapped=t*xy.x+b*xy.y+n*sqrt(saturate(1-dot(xy,xy)));"
            "n=normalize(lerp(n,mapped,params.x));"
            "float3 l=normalize(float3(-0.3,-0.4,0.85)); float light=0.35+0.65*saturate(dot(n,l));"
            "float4 s=tex2D(specTex,p.uv); float3 h=normalize(l+normalize(eye.xyz-p.wp));"
            "float spec=pow(saturate(dot(n,h)),16+64*s.a)*params.z;"
            "return float4(c.rgb*light+s.rgb*spec*0.3,c.a); }";
        auto compile=[&](const char *entry,const char *profile,ComPtr<ID3DXBuffer> &code) {
            ComPtr<ID3DXBuffer> errors;
            const HRESULT hr=D3DXCompileShader(shader,sizeof(shader)-1,nullptr,nullptr,entry,profile,
                D3DXSHADER_PACKMATRIX_ROWMAJOR,code.GetAddressOf(),errors.GetAddressOf(),nullptr);
            if(FAILED(hr))
                throw std::runtime_error(errors?static_cast<const char*>(errors->GetBufferPointer()):"Character shader compilation failed");
        };
        ComPtr<ID3DXBuffer> vs,ps;
        compile("vs","vs_3_0",vs); compile("ps","ps_3_0",ps);
        Require(SUCCEEDED(device->CreateVertexShader(static_cast<const DWORD*>(vs->GetBufferPointer()),
            vertexShader.GetAddressOf())),"Create character vertex shader");
        Require(SUCCEEDED(device->CreatePixelShader(static_cast<const DWORD*>(ps->GetBufferPointer()),
            pixelShader.GetAddressOf())),"Create character pixel shader");
        std::string error;
        assets=T5CharacterAssets::Acquire(error);
        if(!assets) throw std::runtime_error(error);
        Require(assets->Resolve(T5::ASSET_TYPE_XMODEL,bodyName,modelView,error),
                error.empty()?"Cannot resolve native character":error.c_str());
        model=modelView.As<T5::XModel>();
        Require(model && model->numLods && model->surfs && model->materialHandles,"Invalid native character model");
        Require(images!=nullptr,"Native image cache unavailable");
        BuildSurfaces(modelView,surfaces,bindMinZ,bindMaxZ);
        selected[0]=LoadClip("pb_hold_idle");
        selected[1]=LoadClip("pb_crouch_hold_idle");
        selected[2]=LoadClip("pb_combatrun_forward_loop");
        selected[3]=LoadClip("pb_crouch_run_forward");
        Require(selected[0] && selected[1],"Native character idle clips unavailable");
        if(!selected[2]) selected[2]=selected[0];
        if(!selected[3]) selected[3]=selected[1];
        alert[0]=LoadClip("pb_stand_alert"); alert[1]=LoadClip("pb_crouch_alert");
        aim[0]=LoadClip("pb_stand_ads"); aim[1]=LoadClip("pb_crouch_ads");
        Require(assets->Resolve(T5::ASSET_TYPE_XMODEL,headName,headView,error),
                error.empty()?"Cannot resolve native head":error.c_str());
        Require(headPose.BindComponent(assets->Provider(),headView,selected[0]->pose,"",error),
                error.empty()?"Cannot bind native head":error.c_str());
        float headMinZ=0,headMaxZ=0;
        BuildSurfaces(headView,headSurfaces,headMinZ,headMaxZ);
        if(std::getenv("JSG_T5_CHARACTER_INVENTORY"))
        {
            const auto *head=headView.As<T5::XModel>();
            unsigned mapped=0;
            log<<"head bone mapping=";
            for(unsigned i=0;i<head->numBones;++i)
            {
                std::string name;
                size_t parentIndex=0;
                if(assets->Provider().ReadScriptString(headView,head->boneNames[i],name,error) &&
                   selected[0]->pose.BoneIndex(name,parentIndex))
                {
                    log<<name<<"["<<i<<"->"<<parentIndex<<"],";
                    ++mapped;
                }
            }
            log<<" mapped="<<mapped<<"/"<<unsigned(head->numBones)<<'\n';
        }        log<<"head="<<headView.handle.identity.normalizedName<<" zone="<<headView.handle.zoneId
           <<" zoneName="<<assets->ZoneName(headView.handle.zoneId)
           <<" binding=shared_bones surfaces="<<headSurfaces.size()<<'\n';
        selected[4]=LoadClip("pb_runjump_takeoff");
        // Entity origins are at the feet. Some native models use a higher
        // local origin, so align the authored bind geometry to the floor.
        footOffset=bindMinZ < -1 ? -bindMinZ : 0;
        log<<"model="<<modelView.handle.identity.normalizedName<<" zone="<<modelView.handle.zoneId
           <<" zoneName="<<assets->ZoneName(modelView.handle.zoneId)
           <<" surfaces="<<surfaces.size()<<" clips="<<selected[0]->name<<","<<selected[1]->name<<","
           <<selected[2]->name<<","<<selected[3]->name<<" shading=normal_specular_alpha"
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
        { log<<"clip "<<name<<" "<<error<<'\n'; clips.emplace(name,nullptr); return nullptr; }
        const auto *parts=clip->asset.As<T5::XAnimParts>();
        clip->frequency=parts->frequency>0?parts->frequency:1.f;
        clip->name=name;
        auto *result=clip.get();
        clips.emplace(name,std::move(clip));
        return result;
    }
    unsigned DrawSurfaces(std::vector<Surface> &surfaces,const T5SkinnedSurfaces &skin,
        std::vector<ComPtr<IDirect3DVertexBuffer9>> &vertices)
    {
        unsigned draws=0;
        // Draw opaque surfaces before the native blended material passes.
        for(unsigned pass=0;pass<2;++pass)
        for(size_t k=0;k<surfaces.size() && k<skin.size();++k)
        {
            auto &surf=surfaces[k]; auto &vb=vertices[k];
            const unsigned blendOp=(surf.state0&T5::GFXS0_BLENDOP_RGB_MASK)>>T5::GFXS0_BLENDOP_RGB_SHIFT;
            if((blendOp!=T5::GFXS_BLENDOP_DISABLED)!=(pass==1)) continue;
            if(surf.hidden || skin[k].size()!=surf.vertices) continue;
            const UINT bytes=surf.vertices*sizeof(Vertex);
            if(!vb && FAILED(device->CreateVertexBuffer(bytes,D3DUSAGE_WRITEONLY,VertexFvf,D3DPOOL_MANAGED,vb.GetAddressOf(),nullptr))) continue;
            Vertex *out=nullptr;
            if(FAILED(vb->Lock(0,bytes,reinterpret_cast<void**>(&out),0))) continue;
            for(unsigned n=0;n<surf.vertices;++n)
            {
                const auto &v=skin[k][n]; auto &dst=out[n];
                dst.x=v.position[0]; dst.y=v.position[1]; dst.z=v.position[2];
                const float scale=float((v.normal>>24)+192)/32385.f;
                dst.nx=(float(v.normal&255)-127)*scale;
                dst.ny=(float((v.normal>>8)&255)-127)*scale;
                dst.nz=(float((v.normal>>16)&255)-127)*scale;
                const float tangentScale=float((v.tangent>>24)+192)/32385.f;
                dst.tx=(float(v.tangent&255)-127)*tangentScale;
                dst.ty=(float((v.tangent>>8)&255)-127)*tangentScale;
                dst.tz=(float((v.tangent>>16)&255)-127)*tangentScale;
                dst.sign=v.binormalSign<0?-1.f:1.f;
                float uv[2]; Vec2UnpackTexCoords(PackedTexCoords(v.texCoord),uv); dst.u=uv[0]; dst.v=uv[1];
            }
            vb->Unlock();
            const bool blends=blendOp!=T5::GFXS_BLENDOP_DISABLED;
            device->SetRenderState(D3DRS_ALPHABLENDENABLE,blends?TRUE:FALSE);
            device->SetRenderState(D3DRS_SEPARATEALPHABLENDENABLE,FALSE);
            if(blends)
            {
                auto factor=[](unsigned value) { return value?static_cast<D3DBLEND>(value):D3DBLEND_ZERO; };
                device->SetRenderState(D3DRS_BLENDOP,static_cast<D3DBLENDOP>(blendOp));
                device->SetRenderState(D3DRS_SRCBLEND,factor((surf.state0&T5::GFXS0_SRCBLEND_RGB_MASK)>>T5::GFXS0_SRCBLEND_RGB_SHIFT));
                device->SetRenderState(D3DRS_DESTBLEND,factor((surf.state0&T5::GFXS0_DSTBLEND_RGB_MASK)>>T5::GFXS0_DSTBLEND_RGB_SHIFT));
                const unsigned alphaOp=(surf.state0&T5::GFXS0_BLENDOP_ALPHA_MASK)>>T5::GFXS0_BLENDOP_ALPHA_SHIFT;
                if(alphaOp)
                {
                    device->SetRenderState(D3DRS_SEPARATEALPHABLENDENABLE,TRUE);
                    device->SetRenderState(D3DRS_BLENDOPALPHA,static_cast<D3DBLENDOP>(alphaOp));
                    device->SetRenderState(D3DRS_SRCBLENDALPHA,factor((surf.state0&T5::GFXS0_SRCBLEND_ALPHA_MASK)>>T5::GFXS0_SRCBLEND_ALPHA_SHIFT));
                    device->SetRenderState(D3DRS_DESTBLENDALPHA,factor((surf.state0&T5::GFXS0_DSTBLEND_ALPHA_MASK)>>T5::GFXS0_DSTBLEND_ALPHA_SHIFT));
                }
            }
            device->SetRenderState(D3DRS_ZWRITEENABLE,(surf.state1&T5::GFXS1_DEPTHWRITE)?TRUE:FALSE);
            const bool alpha=surf.alphaTest!=0;
            device->SetRenderState(D3DRS_CULLMODE,surf.cull==T5::GFXS0_CULL_NONE?D3DCULL_NONE:
                surf.cull==T5::GFXS0_CULL_FRONT?D3DCULL_CW:D3DCULL_CCW);
            device->SetRenderState(D3DRS_ALPHATESTENABLE,alpha?TRUE:FALSE);
            if(alpha)
            {
                device->SetRenderState(D3DRS_ALPHAFUNC,surf.alphaTest==T5::GFXS0_ATEST_GT_0?D3DCMP_GREATER:D3DCMP_GREATEREQUAL);
                device->SetRenderState(D3DRS_ALPHAREF,surf.alphaTest==T5::GFXS0_ATEST_GE_255?255:
                    surf.alphaTest==T5::GFXS0_ATEST_GE_128?128:0);
            }
            device->SetTextureStageState(0,D3DTSS_COLOROP,surf.texture?D3DTOP_MODULATE:D3DTOP_SELECTARG2);
            const float normalParams[4]={surf.normal?1.f:0.f,surf.normalSwizzled?1.f:0.f,surf.specular?1.f:0.f,0};
            device->SetPixelShaderConstantF(0,normalParams,1);
            auto sampler=[&](DWORD stage,const T5::MaterialTextureDefSamplerState &s) {
                const bool point=s.filter==T5::TEXTURE_FILTER_NEAREST;
                const bool aniso=s.filter==T5::TEXTURE_FILTER_ANISO2X || s.filter==T5::TEXTURE_FILTER_ANISO4X;
                device->SetSamplerState(stage,D3DSAMP_MINFILTER,point?D3DTEXF_POINT:aniso?D3DTEXF_ANISOTROPIC:D3DTEXF_LINEAR);
                device->SetSamplerState(stage,D3DSAMP_MAGFILTER,point?D3DTEXF_POINT:D3DTEXF_LINEAR);
                device->SetSamplerState(stage,D3DSAMP_MIPFILTER,s.mipMap==0?D3DTEXF_NONE:s.mipMap==1?D3DTEXF_POINT:D3DTEXF_LINEAR);
                device->SetSamplerState(stage,D3DSAMP_MAXANISOTROPY,s.filter==T5::TEXTURE_FILTER_ANISO4X?4:2);
                device->SetSamplerState(stage,D3DSAMP_ADDRESSU,s.clampU?D3DTADDRESS_CLAMP:D3DTADDRESS_WRAP);
                device->SetSamplerState(stage,D3DSAMP_ADDRESSV,s.clampV?D3DTADDRESS_CLAMP:D3DTADDRESS_WRAP);
            };
            sampler(0,surf.colorSampler); sampler(1,surf.normalSampler); sampler(2,surf.specularSampler);
            device->SetTexture(0,surf.texture.Get());
            device->SetTexture(1,surf.normal?surf.normal.Get():surf.texture.Get());
            device->SetTexture(2,surf.specular?surf.specular.Get():surf.texture.Get());
            device->SetStreamSource(0,vb.Get(),0,sizeof(Vertex));
            device->SetIndices(surf.indices.Get());
            if(SUCCEEDED(device->DrawIndexedPrimitive(D3DPT_TRIANGLELIST,0,0,surf.vertices,0,surf.triangles))) ++draws;
        }
        return draws;
    }
    WeaponComponent *LoadWeapon(const std::string &name)
    {
        auto found=weapons.find(name);
        if(found!=weapons.end()) return found->second.get();
        auto component=std::make_unique<WeaponComponent>();
        std::string error;
        if(!assets->ResolveWeapon(name,component->assets,error) ||
           !component->pose.BindComponent(assets->Provider(),component->assets.worldModel,
                                           selected[0]->pose,"tag_weapon_right",error,true))
        {
            log<<"weapon="<<name<<" attachment=tag_weapon_right failed="<<error<<'\n';
            weapons.emplace(name,nullptr);
            return nullptr;
        }
        float minZ=0,maxZ=0;
        BuildSurfaces(component->assets.worldModel,component->surfaces,minZ,maxZ);
        ApplyWeaponHideTags(component->assets,component->assets.worldModel,component->pose,component->surfaces);
        log<<"weapon="<<name<<" world="<<component->assets.worldModel.handle.identity.normalizedName
           <<" zone="<<component->assets.worldModel.handle.zoneId<<" variantZone="<<component->assets.variant.handle.zoneId
           <<" zoneName="<<assets->ZoneName(component->assets.worldModel.handle.zoneId)
           <<" attachment=tag_weapon_right surfaces="<<component->surfaces.size()<<'\n';
        auto *result=component.get();
        weapons.emplace(name,std::move(component));
        return result;
    }
    void ApplyWeaponHideTags(const T5NativeWeaponAssets &weapon,const DBT5AssetView &modelView,
                             const T5NativePose &pose,std::vector<Surface> &surfaces)
    {
        const auto *variant=weapon.variant.As<T5::WeaponVariantDef>();
        const auto *model=modelView.As<T5::XModel>();
        if(!variant || !variant->hideTags || !model || !model->numLods) return;
        std::array<uint32_t,5> hidden{};
        std::string error;
        for(unsigned i=0;i<32 && variant->hideTags[i];++i)
        {
            std::string name;
            size_t bone;
            if(assets->Provider().ReadScriptString(weapon.variant,variant->hideTags[i],name,error) &&
               pose.BoneIndex(name,bone) && bone<hidden.size()*32)
                hidden[bone>>5]|=0x80000000u>>(bone&31);
        }
        const auto &lod=model->lodInfo[0];
        for(size_t i=0;i<surfaces.size() && i<lod.numsurfs;++i)
            for(size_t word=0;word<hidden.size();++word)
                if(uint32_t(model->surfs[lod.surfIndex+i].partBits[word])&hidden[word])
                    surfaces[i].hidden=true;
    }
    ViewClip *LoadViewClip(ViewWeapon &weapon,unsigned index)
    {
        auto found=weapon.clips.find(index);
        if(found!=weapon.clips.end()) return found->second.get();
        auto clip=std::make_unique<ViewClip>();
        std::string error;
        if(index>=weapon.assets.animations.size() || weapon.assets.animations[index].empty() ||
           !assets->Resolve(T5::ASSET_TYPE_XANIMPARTS,weapon.assets.animations[index],clip->asset,error) ||
           !clip->hands.Bind(assets->Provider(),weapon.assets.hands,clip->asset,error) ||
           !clip->gun.BindComponent(assets->Provider(),weapon.assets.viewModel,clip->hands,"tag_weapon",error,true) ||
           !clip->hands.BoneIndex("tag_weapon",clip->weaponTag))
        {
            log<<"view clip="<<index<<" failed="<<error<<'\n';
            weapon.clips.emplace(index,nullptr); return nullptr;
        }
        const auto *parts=clip->asset.As<T5::XAnimParts>();
        ApplyWeaponHideTags(weapon.assets,weapon.assets.viewModel,clip->gun,weapon.gun);
        clip->frequency=parts->frequency>0?parts->frequency:1.f;
        if(std::getenv("JSG_T5_CHARACTER_INVENTORY"))
        {
            log<<"view animation="<<weapon.assets.animations[index]<<" bones=";
            for(unsigned i=0;i<parts->boneCount[T5::PART_TYPE_ALL];++i)
            {
                std::string bone;
                size_t mapped=0;
                if(assets->Provider().ReadScriptString(clip->asset,parts->names[i],bone,error))
                {
                    if(clip->hands.BoneIndex(bone,mapped)) log<<bone<<":hand,";
                    if(clip->gun.BoneIndex(bone,mapped)) log<<bone<<":gun,";
                }
            }
            log<<'\n'; log.flush();
        }
        auto *result=clip.get(); weapon.clips.emplace(index,std::move(clip)); return result;
    }
    ViewWeapon *LoadViewWeapon(const std::string &name,int appearance)
    {
        const auto key=name+"|"+std::to_string(appearance);
        auto found=viewWeapons.find(key);
        if(found!=viewWeapons.end()) return found->second.get();
        auto weapon=std::make_unique<ViewWeapon>(); std::string error;
        if(!assets->ResolveWeapon(name,weapon->assets,error))
        { log<<"view weapon="<<name<<" failed="<<error<<'\n'; viewWeapons.emplace(key,nullptr); return nullptr; }
        // standard_mp.gsc selects these arms by faction. They share the
        // weapon animation's tag_weapon attachment with the weapon viewmodel.
        const char *arms=appearance==JSG_T5_APPEARANCE_SPETSNAZ?
            "viewmodel_rus_spet_standard_arms":"viewmodel_usa_cia_standard_arms";
        DBT5AssetView factionHands;
        if(!assets->Resolve(T5::ASSET_TYPE_XMODEL,arms,factionHands,error))
        { log<<"view hands="<<arms<<" failed="<<error<<'\n'; viewWeapons.emplace(key,nullptr); return nullptr; }
        weapon->assets.hands=std::move(factionHands);
        float lo=0,hi=0;
        BuildSurfaces(weapon->assets.hands,weapon->hands,lo,hi);
        BuildSurfaces(weapon->assets.viewModel,weapon->gun,lo,hi);
        log<<"view weapon="<<name<<" hands="<<weapon->assets.hands.handle.identity.normalizedName
           <<" gun="<<weapon->assets.viewModel.handle.identity.normalizedName
           <<" zone="<<assets->ZoneName(weapon->assets.viewModel.handle.zoneId)
           <<" handsZone="<<assets->ZoneName(weapon->assets.hands.handle.zoneId)<<" attachment=tag_weapon\n";
        auto *result=weapon.get(); viewWeapons.emplace(key,std::move(weapon)); return result;
    }
    void DrawView(const T5WorldCamera &camera,const T5CharacterFrame &frame,unsigned client)
    {
        if(!camera.gameplayView || client>=viewPlayback.size() || !frame.weaponName[0]) return;
        auto *weapon=LoadViewWeapon(frame.weaponName,frame.appearance); if(!weapon) return;
        // Shared player animation numbers index a different sequence from
        // T5's weapon asset slots, particularly for reload and ADS.
        static const unsigned clips[]={
            T5::WEAP_ANIM_IDLE,T5::WEAP_ANIM_IDLE,T5::WEAP_ANIM_FIRE,T5::WEAP_ANIM_LASTSHOT,
            T5::WEAP_ANIM_RECHAMBER,T5::WEAP_ANIM_ADS_FIRE,T5::WEAP_ANIM_ADS_LASTSHOT,T5::WEAP_ANIM_ADS_RECHAMBER,
            T5::WEAP_ANIM_MELEE,T5::WEAP_ANIM_MELEE_CHARGE,T5::WEAP_ANIM_DROP,T5::WEAP_ANIM_RAISE,
            T5::WEAP_ANIM_FIRST_RAISE,T5::WEAP_ANIM_RELOAD,T5::WEAP_ANIM_RELOAD_EMPTY,T5::WEAP_ANIM_RELOAD_START,
            T5::WEAP_ANIM_RELOAD_END,T5::WEAP_ANIM_ALT_DROP,T5::WEAP_ANIM_ALT_RAISE,T5::WEAP_ANIM_QUICK_DROP,
            T5::WEAP_ANIM_QUICK_RAISE,T5::WEAP_ANIM_EMPTY_DROP,T5::WEAP_ANIM_EMPTY_RAISE,
            T5::WEAP_ANIM_SPRINT_IN,T5::WEAP_ANIM_SPRINT_LOOP,T5::WEAP_ANIM_SPRINT_OUT,
            T5::WEAP_ANIM_CONT_FIRE_LOOP,T5::WEAP_ANIM_DETONATE,T5::WEAP_ANIM_NIGHTVISION_WEAR,T5::WEAP_ANIM_NIGHTVISION_REMOVE};
        const unsigned anim=unsigned(frame.weaponAnim)&~0x200u;
        unsigned index=anim<sizeof(clips)/sizeof(clips[0])?clips[anim]:T5::WEAP_ANIM_IDLE;
        if(!index) index=T5::WEAP_ANIM_IDLE;
        auto *clip=LoadViewClip(*weapon,index);
        if(!clip && index!=T5::WEAP_ANIM_IDLE) clip=LoadViewClip(*weapon,T5::WEAP_ANIM_IDLE);
        if(!clip) return;
        auto &play=viewPlayback[client];
        if(play.weapon!=frame.weaponName || play.anim!=frame.weaponAnim || frame.time<play.start)
        {
            if(std::getenv("JSG_T5_CHARACTER_INVENTORY"))
                log<<"view state weapon="<<frame.weaponName<<" anim="<<frame.weaponAnim
                   <<" slot="<<index<<" weaponTime="<<frame.weaponTime<<" ads="<<frame.ads<<'\n';
            play.weapon=frame.weaponName; play.anim=frame.weaponAnim; play.start=frame.time;
        }
        const float phase=float(frame.time-play.start)*0.001f*clip->frequency;
        std::vector<T5BonePose> handLocal,gunLocal,handWorld,gunWorld;
        std::string error;
        if(!clip->hands.Sample(phase,handLocal,error) || !clip->gun.Sample(phase,gunLocal,error))
        { log<<"view sample "<<frame.weaponName<<" "<<error<<'\n'; return; }
        if(frame.ads>0)
        {
            // ADS-up is an overlay (often only tag_torso). Preserve the
            // idle, fire or reload tracks that the overlay does not author.
            if(auto *ads=LoadViewClip(*weapon,T5::WEAP_ANIM_ADS_UP))
            {
                std::vector<T5BonePose> h,g,blended;
                if(ads->hands.Sample(frame.ads,h,error) &&
                   ads->hands.BlendTracks(handLocal,h,frame.ads,blended)) handLocal=std::move(blended);
                if(ads->gun.Sample(frame.ads,g,error) &&
                   ads->gun.BlendTracks(gunLocal,g,frame.ads,blended)) gunLocal=std::move(blended);
            }
        }
        if(!clip->hands.ModelSpace(handLocal,handWorld,error) ||
           !clip->gun.ComponentPose(clip->hands,handWorld,gunWorld,error,&gunLocal) ||
           clip->weaponTag>=handWorld.size())
        { log<<"view pose "<<frame.weaponName<<" "<<error<<'\n'; return; }
        T5SkinnedSurfaces hands,gun;
        if(!clip->hands.SkinVertices(0,handWorld,hands,error) || !clip->gun.SkinVertices(0,gunWorld,gun,error))
        { log<<"view skin "<<frame.weaponName<<" "<<error<<'\n'; return; }
        const auto &ax=camera.viewAxis;
        D3DXVECTOR3 eye(camera.position[0],camera.position[1],camera.position[2]);
        D3DXVECTOR3 dir(ax[0][0],ax[0][1],ax[0][2]),right(-ax[1][0],-ax[1][1],-ax[1][2]),up(ax[2][0],ax[2][1],ax[2][2]);
        D3DXMATRIX view(right.x,up.x,dir.x,0,right.y,up.y,dir.y,0,right.z,up.z,dir.z,0,
            -D3DXVec3Dot(&eye,&right),-D3DXVec3Dot(&eye,&up),-D3DXVec3Dot(&eye,&dir),1),proj,world,mvp;
        D3DXQUATERNION q(frame.rotation[0],frame.rotation[1],frame.rotation[2],frame.rotation[3]);
        D3DXMatrixRotationQuaternion(&world,&q);
        world._41=frame.origin[0]; world._42=frame.origin[1]; world._43=frame.origin[2];
        D3DXMatrixPerspectiveLH(&proj,2*camera.nearClip*camera.tanHalfFovX,
            2*camera.nearClip*camera.tanHalfFovY,camera.nearClip,camera.farClip);
        D3DXMatrixMultiply(&mvp,&world,&view); D3DXMatrixMultiply(&mvp,&mvp,&proj);
        device->SetVertexShader(vertexShader.Get()); device->SetPixelShader(pixelShader.Get());
        device->SetVertexShaderConstantF(0,&mvp._11,4); device->SetVertexShaderConstantF(4,&world._11,4);
        const float eyePosition[4]={eye.x,eye.y,eye.z,1};
        device->SetPixelShaderConstantF(1,eyePosition,1);
        device->SetFVF(VertexFvf); device->SetStreamSourceFreq(0,1); device->SetStreamSourceFreq(1,1);
        device->SetRenderState(D3DRS_ZENABLE,TRUE); device->SetRenderState(D3DRS_ZWRITEENABLE,TRUE);
        device->SetRenderState(D3DRS_ZFUNC,D3DCMP_LESSEQUAL); device->SetRenderState(D3DRS_CULLMODE,D3DCULL_NONE);
        device->SetRenderState(D3DRS_ALPHABLENDENABLE,FALSE); device->SetRenderState(D3DRS_STENCILENABLE,FALSE);
        device->SetRenderState(D3DRS_SCISSORTESTENABLE,FALSE); device->SetRenderState(D3DRS_COLORWRITEENABLE,15);
        device->SetTextureStageState(0,D3DTSS_COLORARG1,D3DTA_TEXTURE);
        device->SetTextureStageState(0,D3DTSS_COLORARG2,D3DTA_DIFFUSE);
        D3DVIEWPORT9 viewport{};
        if(SUCCEEDED(device->GetViewport(&viewport)))
        {
            auto view=viewport; view.MinZ=0; view.MaxZ=0.1f; device->SetViewport(&view);
        }
        weapon->handVertices.resize(weapon->hands.size()); weapon->gunVertices.resize(weapon->gun.size());
        const auto handDraws=DrawSurfaces(weapon->hands,hands,weapon->handVertices);
        const auto gunDraws=DrawSurfaces(weapon->gun,gun,weapon->gunVertices);
        if(!viewLogged[frame.weaponName])
        {
            if(std::getenv("JSG_T5_CHARACTER_INVENTORY"))
            {
                for(const char *name:{"tag_origin","tag_weapon","j_gun","tag_clip","tag_flash"})
                {
                    size_t i;
                    auto report=[&](const char *label,const T5NativePose &pose,const std::vector<T5BonePose> &local,
                                    const std::vector<T5BonePose> &world) {
                        if(!pose.BoneIndex(name,i) || i>=local.size() || i>=world.size()) return;
                        const auto &l=local[i],&w=world[i];
                        log<<label<<" bone="<<name<<" local="<<l.translation[0]<<","<<l.translation[1]<<","<<l.translation[2]
                           <<" world="<<w.translation[0]<<","<<w.translation[1]<<","<<w.translation[2]<<'\n';
                    };
                    report("hands",clip->hands,handLocal,handWorld);
                    report("gun",clip->gun,gunLocal,gunWorld);
                }
                auto bounds=[&](const char *label,const T5SkinnedSurfaces &mesh) {
                    float lo[3]={1e9f,1e9f,1e9f},hi[3]={-1e9f,-1e9f,-1e9f};
                    for(const auto &s:mesh) for(const auto &v:s) for(unsigned j=0;j<3;++j)
                    { lo[j]=(std::min)(lo[j],v.position[j]); hi[j]=(std::max)(hi[j],v.position[j]); }
                    log<<label<<" bounds="<<lo[0]<<","<<lo[1]<<","<<lo[2]<<".."<<hi[0]<<","<<hi[1]<<","<<hi[2]<<'\n';
                };
                bounds("view hands",hands); bounds("view gun",gun);
            }
            size_t visible=0,total=0;
            for(const auto *mesh:{&hands,&gun}) for(const auto &surface:*mesh) for(const auto &v:surface)
            {
                D3DXVECTOR3 p(v.position); D3DXVECTOR4 q;
                D3DXVec3Transform(&q,&p,&mvp); ++total;
                if(q.w>0 && std::abs(q.x)<=q.w && std::abs(q.y)<=q.w && q.z>=0 && q.z<=q.w) ++visible;
            }
            log<<"view draw="<<frame.weaponName<<" hands="<<handDraws<<" gun="<<gunDraws
               <<" visibleVertices="<<visible<<"/"<<total<<" origin="<<frame.origin[0]<<","<<frame.origin[1]<<","<<frame.origin[2]
               <<" camera="<<camera.position[0]<<","<<camera.position[1]<<","<<camera.position[2]
               <<" tag="<<handWorld[clip->weaponTag].translation[0]<<","<<handWorld[clip->weaponTag].translation[1]<<","<<handWorld[clip->weaponTag].translation[2]<<'\n';
            log.flush(); viewLogged[frame.weaponName]=true;
        }
        device->SetViewport(&viewport);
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
        const unsigned stance=frame.crouched?1:0;
        Clip *clip=alert[stance]?alert[stance]:selected[stance];
        if(frame.aiming && aim[stance]) clip=aim[stance];
        if(speed>20 && elapsed>0)
        {
            const float yaw=frame.angles[1]*3.14159265358979323846f/180.f;
            const float dx=frame.origin[0]-a.origin[0],dy=frame.origin[1]-a.origin[1];
            const float forward=dx*std::cos(yaw)+dy*std::sin(yaw);
            const float left=-dx*std::sin(yaw)+dy*std::cos(yaw);
            const unsigned dir=std::abs(forward)>=std::abs(left)?(forward>=0?0:1):(left>=0?2:3);
            static const char *runNames[2][4]={
                {"pb_combatrun_forward_loop","pb_combatrun_back_loop","pb_combatrun_left_loop","pb_combatrun_right_loop"},
                {"pb_crouch_run_forward","pb_crouch_run_back","pb_crouch_run_left","pb_crouch_run_right"}};
            static const char *walkNames[]={"pb_stand_shoot_walk_forward","pb_stand_shoot_walk_back",
                "pb_stand_shoot_walk_left","pb_stand_shoot_walk_right"};
            Clip *moving=!stance && speed<200?LoadClip(walkNames[dir]):LoadClip(runNames[stance][dir]);
            clip=moving?moving:selected[stance+2];
        }
        if(frame.airborne && selected[4]) clip=selected[4];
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
        const float eyePosition[4]={eye.x,eye.y,eye.z,1};
        device->SetPixelShaderConstantF(1,eyePosition,1);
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
        const unsigned draws=DrawSurfaces(surfaces,a.skin,a.vertices);
        unsigned headDraws=0;
        if(headPose.ComponentPose(clip->pose,a.world,a.headWorld,error) &&
           headPose.SkinVertices(0,a.headWorld,a.headSkin,error))
        {
            a.headVertices.resize(headSurfaces.size());
            headDraws=DrawSurfaces(headSurfaces,a.headSkin,a.headVertices);
        }
        unsigned weaponDraws=0;
        if(frame.weaponName[0])
        {
            if(a.weaponName!=frame.weaponName)
            {
                a.weaponName=frame.weaponName;
                a.weaponVertices.clear();
            }
            if(auto *weapon=LoadWeapon(a.weaponName))
            {
                if(weapon->pose.ComponentPose(clip->pose,a.world,a.weaponWorld,error) &&
                   weapon->pose.SkinVertices(0,a.weaponWorld,a.weaponSkin,error))
                {
                    a.weaponVertices.resize(weapon->surfaces.size());
                    weaponDraws=DrawSurfaces(weapon->surfaces,a.weaponSkin,a.weaponVertices);
                }
            }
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
               <<" phase="<<a.phase<<" speed="<<speed<<" draws="<<draws<<" headDraws="<<headDraws
               <<" weaponDraws="<<weaponDraws<<" origin="
               <<frame.origin[0]<<","<<frame.origin[1]<<","<<frame.origin[2]
               <<" camera="<<camera.position[0]<<","<<camera.position[1]<<","<<camera.position[2];
            if(std::getenv("JSG_T5_CHARACTER_INVENTORY"))
            {
                size_t tag=0,hand=0;
                if(clip->pose.BoneIndex("tag_weapon_right",tag) && tag<a.world.size())
                {
                    const auto &p=a.world[tag].translation;
                    log<<" weaponTag="<<p[0]<<","<<p[1]<<","<<p[2];
                }
                if(clip->pose.BoneIndex("j_wrist_ri",hand) && hand<a.world.size())
                {
                    const auto &p=a.world[hand].translation;
                    log<<" rightWrist="<<p[0]<<","<<p[1]<<","<<p[2];
                }
            }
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
std::map<int,std::unique_ptr<Renderer>> renderers;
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
    if(!renderers.empty() && renderers.begin()->second->device!=device) renderers.clear();
    try
    {
        ComPtr<IDirect3DStateBlock9> state;
        if(FAILED(device->CreateStateBlock(D3DSBT_ALL,state.GetAddressOf())) || FAILED(state->Capture())) return;
        try
        {
            for(unsigned pass=0;pass<2;++pass)
            for(unsigned i=0;i<count && i<T5_CHARACTER_CAPACITY;++i)
            {
                if(frames[i].viewWeapon!=(pass==1)) continue;
                const int appearance=frames[i].appearance;
                if(!JSG_IsT5Appearance(appearance)) continue;
                auto &renderer=renderers[appearance];
                if(!renderer)
                {
                    const bool spets=appearance==JSG_T5_APPEARANCE_SPETSNAZ;
                    std::shared_ptr<T5NativeImages> images;
                    std::shared_ptr<T5CharacterAssets> assetOwner;
                    if(!renderers.empty())
                        for(const auto &entry:renderers) if(entry.second) { images=entry.second->images; break; }
                    if(!images)
                    {
                        std::string error;
                        assetOwner=T5CharacterAssets::Acquire(error);
                        if(!assetOwner) throw std::runtime_error(error);
                        images=std::make_shared<T5NativeImages>(device,assetOwner->Installation(),OutputDirectory());
                    }
                    renderer=std::make_unique<Renderer>(device,
                        spets?"c_rus_spet_mp_body_standard":"c_usa_cia_mp_body_standard",
                          spets?"c_rus_spet_mp_head_4":"c_usa_cia_mp_head_4",std::move(images));
                }
                if(frames[i].viewWeapon) renderer->DrawView(camera,frames[i],client);
                else renderer->Draw(camera,frames[i],client);
            }
        }
        catch(...) { state->Apply(); throw; }
        state->Apply();
    }
    catch(const std::exception &e)
    {
        std::ofstream log(OutputDirectory()/"runtime.log",std::ios::app);
        log<<"character renderer failed: "<<e.what()<<'\n';
        renderers.clear(); failedDevice=device;
    }
}
void R_ReleaseT5Characters()
{
    renderers.clear(); failedDevice=nullptr;
}
