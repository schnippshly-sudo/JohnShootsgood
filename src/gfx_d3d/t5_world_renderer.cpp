#define NOMINMAX
#include "t5_world_renderer.h"
#include "t5_native_draw_shared.h"
#include "t5_model_lighting.h"
#include "t5_spatial_query.h"
#include "t5_native_images.h"
#include "t5_frame_state.h"
#include "t5_native_postfx.h"
#define XBlock T5OatZoneBlock
#include <Game/T5/T5.h>
#undef XBlock
#include <d3dx9.h>
#include <cstdlib>
#include <wrl/client.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <cfloat>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <map>
#include <set>
#include <sstream>
#include <stdexcept>
#include <tuple>
#include <vector>

namespace fs=std::filesystem;

namespace
{
    using Microsoft::WRL::ComPtr;
    using Clock=std::chrono::steady_clock;
    thread_local bool restorationFailed=false;
    double Ms(Clock::time_point t) { return std::chrono::duration<double,std::milli>(Clock::now()-t).count(); }
    void Need(bool v,const char *s) { if(!v) throw std::runtime_error(s); }
    void Check(HRESULT hr,const char *s) { if(FAILED(hr)) throw std::runtime_error(std::string(s)+" failed "+std::to_string(uint32_t(hr))); }
    bool ResolveImage(DBT5OatAssetProvider &provider,const DBT5ResolutionContext &context,
                      const char *name,DBT5AssetView &view,std::string &error)
    {
        // Serialized references use a leading comma. Resolve the referenced
        // identity through the scene's zone policy before uploading it.
        std::string key=name?name:"";
        if(!key.empty() && key.front()==',') key.erase(0,1);
        return provider.Resolve(context,T5::ASSET_TYPE_IMAGE,key,view,error);
    }
    bool Readable(const void *p,size_t n)
    {
        if(!p || !n || n>UINTPTR_MAX-reinterpret_cast<uintptr_t>(p)) return false;
        auto a=reinterpret_cast<uintptr_t>(p), end=a+n;
        while(a<end)
        {
            MEMORY_BASIC_INFORMATION m{};
            if(!VirtualQuery(reinterpret_cast<void*>(a),&m,sizeof(m)) || m.State!=MEM_COMMIT ||
               (m.Protect&(PAGE_NOACCESS|PAGE_GUARD))) return false;
            auto next=reinterpret_cast<uintptr_t>(m.BaseAddress)+m.RegionSize;
            if(next<=a) return false;
            a=next;
        }
        return true;
    }
    void InventoryPostFx(DBT5OatAssetProvider &db,const DBT5ResolutionContext &ctx,const fs::path &dir)
    {
        const char *names[]={"bloom_downsample_ldr","resample_final","bloom_downsample_convolution",
            "bloom_remap","bloom_blur_x","bloom_blur_y","bloom_remap_streak","bloom_streak_x",
            "bloom_streak_y","bloom_apply_streak","bloom_smooth_a","bloom_smooth_b","bloom_apply_ldr","postfx_color"};
        std::ofstream passes(dir/"native_postfx_passes.csv"),args(dir/"native_postfx_arguments.csv");
        passes<<"material,status,zone,technique,pass,vertex_shader,vertex_sha256,pixel_shader,pixel_sha256,state0,state1,streams\n";
        args<<"material,pass,group,type,destination,source,first_row,row_count\n";
        for(const auto *name:names)
        {
            DBT5AssetView view; std::string error;
            if(!db.Resolve(ctx,T5::ASSET_TYPE_MATERIAL,name,view,error))
            { passes<<name<<",unresolved,,,,,,,,,\n"; continue; }
            const auto *m=view.As<T5::Material>();
            if(!Readable(m,sizeof(*m)) || !Readable(m->techniqueSet,sizeof(*m->techniqueSet)))
            { passes<<name<<",invalid,"<<view.handle.zoneId<<",,,,,,,,\n"; continue; }
            DBT5AssetView setView;
            const auto *set=m->techniqueSet;
            if(set->name && db.Resolve(ctx,T5::ASSET_TYPE_TECHNIQUE_SET,set->name,setView,error))
                set=setView.As<T5::MaterialTechniqueSet>();
            const auto *tech=set->techniques[T5::TECHNIQUE_UNLIT];
            if(!Readable(tech,offsetof(T5::MaterialTechnique,passArray)) || !tech->passCount || tech->passCount>32)
            { passes<<name<<",no_unlit,"<<view.handle.zoneId<<",,,,,,,,\n"; continue; }
            const unsigned si=static_cast<unsigned char>(m->stateBitsEntry[T5::TECHNIQUE_UNLIT]);
            for(unsigned j=0;j<tech->passCount;++j)
            {
                const auto &p=tech->passArray[j];
                if(!Readable(p.vertexShader,sizeof(*p.vertexShader)) || !Readable(p.pixelShader,sizeof(*p.pixelShader))) continue;
                const auto &vs=p.vertexShader->prog.loadDef;
                const auto &ps=p.pixelShader->prog.loadDef;
                std::string vh="unavailable",ph="unavailable";
                if(vs.programSize && Readable(vs.program,size_t(vs.programSize)*4))
                    vh=T5NativeSha256(vs.program,size_t(vs.programSize)*4);
                if(ps.programSize && Readable(ps.program,size_t(ps.programSize)*4))
                    ph=T5NativeSha256(ps.program,size_t(ps.programSize)*4);
                unsigned s0=0,s1=0;
                if(si<m->stateBitsCount && Readable(m->stateBitsTable,size_t(m->stateBitsCount)*sizeof(T5::GfxStateBits)))
                { s0=m->stateBitsTable[si].loadBits.raw[0]; s1=m->stateBitsTable[si].loadBits.raw[1]; }
                const unsigned streams=Readable(p.vertexDecl,sizeof(*p.vertexDecl))?p.vertexDecl->streamCount:0;
                passes<<name<<",resolved,"<<view.handle.zoneId<<','<<std::quoted(tech->name?tech->name:"")<<','<<j<<','
                    <<std::quoted(p.vertexShader->name?p.vertexShader->name:"")<<','<<vh<<','
                    <<std::quoted(p.pixelShader->name?p.pixelShader->name:"")<<','<<ph<<','<<s0<<','<<s1<<','<<streams<<'\n';
                unsigned n=unsigned(p.perPrimArgCount)+p.perObjArgCount+p.stableArgCount;
                if(n>256 || (n && !Readable(p.args,n*sizeof(*p.args)))) continue;
                for(unsigned k=0;k<n;++k)
                {
                    const auto &a=p.args[k]; unsigned src=0,first=0,rows=0;
                    if(a.type==T5::MTL_ARG_CODE_VERTEX_CONST || a.type==T5::MTL_ARG_CODE_PIXEL_CONST)
                    { src=a.u.codeConst.index; first=a.u.codeConst.firstRow; rows=a.u.codeConst.rowCount; }
                    else if(a.type==T5::MTL_ARG_CODE_PIXEL_SAMPLER) src=a.u.codeSampler;
                    else src=a.u.nameHash;
                    args<<name<<','<<j<<','<<(k<p.perPrimArgCount?"per_prim":k<unsigned(p.perPrimArgCount)+p.perObjArgCount?"per_object":"stable")
                        <<','<<unsigned(a.type)<<','<<a.dest<<','<<src<<','<<first<<','<<rows<<'\n';
                }
            }
        }
    }
    struct StateGuard
    {
        IDirect3DDevice9 *d;
        ComPtr<IDirect3DStateBlock9> state;
        std::array<ComPtr<IDirect3DSurface9>,4> rt;
        ComPtr<IDirect3DSurface9> depth;
        D3DVIEWPORT9 vp{};
        unsigned count=1;
        bool scene=false;
        bool restored=false;
        explicit StateGuard(IDirect3DDevice9 *device,IDirect3DStateBlock9 *saved):d(device),state(saved)
        {
            Check(state->Capture(),"Capture state");
            D3DCAPS9 caps{}; Check(d->GetDeviceCaps(&caps),"Device caps");
            count=std::min(4u,unsigned(caps.NumSimultaneousRTs));
            for(unsigned i=0;i<count;++i) {
                auto hr=d->GetRenderTarget(i,rt[i].GetAddressOf());
                if(i==0 || hr!=D3DERR_NOTFOUND) Check(hr,"Get render target");
            }
            auto hr=d->GetDepthStencilSurface(depth.GetAddressOf());
            if(hr!=D3DERR_NOTFOUND) Check(hr,"Get depth");
            Check(d->GetViewport(&vp),"Get viewport");
        }
        void Target(IDirect3DSurface9 *color,IDirect3DSurface9 *z)
        {
            Check(d->SetDepthStencilSurface(nullptr),"Detach depth");
            for(unsigned i=1;i<count;++i) Check(d->SetRenderTarget(i,nullptr),"Detach target");
            Check(d->SetRenderTarget(0,color),"Set target");
            Check(d->SetDepthStencilSurface(z),"Set depth");
        }
        bool Restore()
        {
            if(restored) return true;
            restored=true;
            bool ok=true;
            auto check=[&](HRESULT hr){if(FAILED(hr)) ok=false;};
            if(scene) { check(d->EndScene()); scene=false; }
            check(d->SetDepthStencilSurface(nullptr));
            for(unsigned i=1;i<count;++i) check(d->SetRenderTarget(i,nullptr));
            check(d->SetRenderTarget(0,rt[0].Get()));
            for(unsigned i=1;i<count;++i) check(d->SetRenderTarget(i,rt[i].Get()));
            check(d->SetDepthStencilSurface(depth.Get())); check(state->Apply()); check(d->SetViewport(&vp));
            if(!ok) restorationFailed=true;
            return ok;
        }
        ~StateGuard()
        {
            if(!restored && !Restore()) OutputDebugStringA("T5 world: D3D state restoration failed.\n");
        }
    };
    // Readback is diagnostic only. Some D3D9 drivers disallow it inside a
    // scene; record the failure without interrupting the gameplay frame.
    void CaptureGameplayTarget(IDirect3DDevice9 *device,IDirect3DSurface9 *surface,
                               const fs::path &base,const char *stage)
    {
        auto status=base; status+=std::string(".")+stage+".txt";
        std::ofstream out(status);
        D3DSURFACE_DESC desc{};
        if(!surface || FAILED(surface->GetDesc(&desc))) { out<<"No surface\n"; return; }
        out<<"width="<<desc.Width<<" height="<<desc.Height<<" format="<<unsigned(desc.Format)<<'\n';
        ComPtr<IDirect3DSurface9> copy;
        HRESULT hr=device->CreateOffscreenPlainSurface(desc.Width,desc.Height,desc.Format,D3DPOOL_SYSTEMMEM,copy.GetAddressOf(),nullptr);
        if(SUCCEEDED(hr)) hr=device->GetRenderTargetData(surface,copy.Get());
        out<<"readback_hresult="<<uint32_t(hr)<<'\n';
        if(FAILED(hr)) return;
        auto image=base; image+=std::string(".")+stage+".png";
        hr=D3DXSaveSurfaceToFileW(image.c_str(),D3DXIFF_PNG,copy.Get(),nullptr,nullptr);
        out<<"save_hresult="<<uint32_t(hr)<<'\n';
        if(desc.Format!=D3DFMT_A16B16G16R16F) return;
        D3DLOCKED_RECT lock{};
        if(FAILED(copy->LockRect(&lock,nullptr,D3DLOCK_READONLY))) return;
        out<<"x,y,r,g,b\n";
        for(unsigned y=1;y<=7;++y) for(unsigned x=1;x<=9;++x)
        {
            const unsigned px=desc.Width*x/10,py=desc.Height*y/8;
            D3DXFLOAT16 half[3]; float rgb[3];
            std::memcpy(half,static_cast<const unsigned char*>(lock.pBits)+py*lock.Pitch+px*8,sizeof(half));
            D3DXFloat16To32Array(rgb,half,3);
            out<<px<<','<<py<<','<<rgb[0]<<','<<rgb[1]<<','<<rgb[2]<<'\n';
        }
        copy->UnlockRect();
    }
    void CaptureHdrSamples(IDirect3DDevice9 *device,IDirect3DSurface9 *hdr,IDirect3DSurface9 *back,const fs::path &capture)
    {
        D3DSURFACE_DESC hd{};
        Check(hdr->GetDesc(&hd),"HDR description");
        Need(hd.Format==D3DFMT_A16B16G16R16F,"Unsupported HDR readback format");
        ComPtr<IDirect3DSurface9> h,b;
        Check(device->CreateOffscreenPlainSurface(hd.Width,hd.Height,hd.Format,D3DPOOL_SYSTEMMEM,h.GetAddressOf(),nullptr),"HDR readback surface");
        Check(device->CreateOffscreenPlainSurface(hd.Width,hd.Height,D3DFMT_A8R8G8B8,D3DPOOL_SYSTEMMEM,b.GetAddressOf(),nullptr),"Display readback surface");
        Check(device->GetRenderTargetData(hdr,h.Get()),"Read HDR");
        // Read the saved display image so swap-chain format and multisampling
        // do not change the sampling contract.
        Check(D3DXLoadSurfaceFromFileW(b.Get(),nullptr,nullptr,capture.c_str(),nullptr,D3DX_FILTER_NONE,0,nullptr),"Read saved display");
        D3DLOCKED_RECT hr{},br{};
        Check(h->LockRect(&hr,nullptr,D3DLOCK_READONLY),"Lock HDR");
        if(FAILED(b->LockRect(&br,nullptr,D3DLOCK_READONLY))) { h->UnlockRect(); throw std::runtime_error("Lock display failed"); }
        auto path=capture; path+=L".hdr.csv";
        std::ofstream out(path); out << "x,y,hdr_r,hdr_g,hdr_b,luminance,display_r,display_g,display_b\n";
        for(unsigned y=1;y<=7;++y) for(unsigned x=1;x<=9;++x)
        {
            unsigned px=hd.Width*x/10,py=hd.Height*y/8;
            auto *p=static_cast<const unsigned char*>(hr.pBits)+py*hr.Pitch+px*8;
            D3DXFLOAT16 halves[3]; std::memcpy(halves,p,sizeof(halves));
            float rgb[3]; D3DXFloat16To32Array(rgb,halves,3);
            DWORD pixel; std::memcpy(&pixel,static_cast<const unsigned char*>(br.pBits)+py*br.Pitch+px*4,4);
            out << px << ',' << py << ',' << rgb[0] << ',' << rgb[1] << ',' << rgb[2] << ','
                << (0.2126f*rgb[0]+0.7152f*rgb[1]+0.0722f*rgb[2]) << ','
                << unsigned((pixel>>16)&255) << ',' << unsigned((pixel>>8)&255) << ',' << unsigned(pixel&255) << '\n';
        }
        b->UnlockRect(); h->UnlockRect();
        Need(bool(out),"Write HDR samples");
    }
    // Called outside a scene, before any world or model draws. Only aggregate
    // texture statistics and framebuffer samples are exported.
    void CaptureSkySamples(IDirect3DDevice9 *device,IDirect3DSurface9 *hdr,const fs::path &capture,
                           const std::array<float,4> &multiplier)
    {
        D3DSURFACE_DESC desc{}; Check(hdr->GetDesc(&desc),"Sky HDR description");
        Need(desc.Format==D3DFMT_A16B16G16R16F,"Sky probe requires floating point scene");
        ComPtr<IDirect3DSurface9> copy;
        Check(device->CreateOffscreenPlainSurface(desc.Width,desc.Height,desc.Format,D3DPOOL_SYSTEMMEM,
              copy.GetAddressOf(),nullptr),"Sky readback surface");
        Check(device->GetRenderTargetData(hdr,copy.Get()),"Read sky target");
        D3DLOCKED_RECT lock{}; Check(copy->LockRect(&lock,nullptr,D3DLOCK_READONLY),"Lock sky target");
        auto path=capture; path+=L".sky_hdr.csv";
        std::ofstream out(path); out<<"x,y,r,g,b,multiplier_r,multiplier_g,multiplier_b\n";
        for(unsigned y=1;y<=7;++y) for(unsigned x=1;x<=9;++x)
        {
            const unsigned px=desc.Width*x/10,py=desc.Height*y/8;
            D3DXFLOAT16 half[3]; float rgb[3];
            std::memcpy(half,static_cast<const unsigned char*>(lock.pBits)+py*lock.Pitch+px*8,sizeof(half));
            D3DXFloat16To32Array(rgb,half,3);
            out<<px<<','<<py<<','<<rgb[0]<<','<<rgb[1]<<','<<rgb[2]<<','
               <<multiplier[0]<<','<<multiplier[1]<<','<<multiplier[2]<<'\n';
        }
        copy->UnlockRect();
    }
    void CaptureSkyTexture(IDirect3DDevice9 *device,const T5NativeImage &image,const fs::path &capture,unsigned sampler,unsigned state)
    {
        auto path=capture; path+=L".sky_texture.csv";
        const bool exists=fs::exists(path);
        std::ofstream out(path,std::ios::app);
        if(!exists) out<<"image,zone,sampler,state,face,format,width,height,pixels,white_pixels,mean_r,mean_g,mean_b\n";
        ComPtr<IDirect3DTexture9> tex;
        ComPtr<IDirect3DCubeTexture9> cube;
        const bool isCube=SUCCEEDED(image.texture.As(&cube));
        if(!isCube) Check(image.texture.As(&tex),"Sky texture must be 2D or cube");
        for(unsigned face=0;face<(isCube?6u:1u);++face)
        {
        ComPtr<IDirect3DSurface9> src,copy;
        Check(isCube?cube->GetCubeMapSurface(D3DCUBEMAP_FACES(face),0,src.GetAddressOf()):
              tex->GetSurfaceLevel(0,src.GetAddressOf()),"Sky source level");
        D3DSURFACE_DESC desc{}; Check(src->GetDesc(&desc),"Sky source description");
        Check(device->CreateOffscreenPlainSurface(desc.Width,desc.Height,D3DFMT_A8R8G8B8,D3DPOOL_SYSTEMMEM,
              copy.GetAddressOf(),nullptr),"Sky texture readback surface");
        Check(D3DXLoadSurfaceFromSurface(copy.Get(),nullptr,nullptr,src.Get(),nullptr,nullptr,D3DX_FILTER_NONE,0),
              "Decode sky texture");
        D3DLOCKED_RECT lock{}; Check(copy->LockRect(&lock,nullptr,D3DLOCK_READONLY),"Lock sky texture");
        uint64_t red=0,green=0,blue=0,white=0;
        for(unsigned y=0;y<desc.Height;++y)
        {
            const auto *row=reinterpret_cast<const uint32_t*>(static_cast<const unsigned char*>(lock.pBits)+size_t(y)*lock.Pitch);
            for(unsigned x=0;x<desc.Width;++x)
            {
                unsigned r=(row[x]>>16)&255,g=(row[x]>>8)&255,b=row[x]&255;
                red+=r; green+=g; blue+=b; white+=r==255 && g==255 && b==255;
            }
        }
        copy->UnlockRect();
        const auto *native=image.owner.As<T5::GfxImage>();
        const uint64_t n=uint64_t(desc.Width)*desc.Height;
        out<<std::quoted(native && native->name?native->name:"unknown")<<','<<image.owner.handle.zoneId<<','
           <<sampler<<','<<state<<','<<(isCube?int(face):-1)<<','<<unsigned(desc.Format)<<','<<desc.Width<<','<<desc.Height<<','<<n<<','
           <<white<<','<<double(red)/n<<','<<double(green)/n<<','<<double(blue)/n<<'\n';
        }
    }
    struct Constant
    {
        bool vertex=false, code=false;
        unsigned dest=0, source=0, first=0, rows=1;
        std::array<float,4> literal{};
    };
    struct Texture
    {
        unsigned slot=0, state=0;
        const T5NativeImage *image=nullptr;
    };
    struct Material
    {
        const T5::Material *native=nullptr;
        ComPtr<IDirect3DVertexShader9> vs;
        ComPtr<IDirect3DPixelShader9> ps;
        ComPtr<IDirect3DVertexDeclaration9> decl;
        unsigned type=0, stride=0, state0=0,state1=0,custom=0;
        int modelLightingSlot=-1;
        std::vector<Constant> constants;
        std::vector<Texture> textures;
    };
    struct Surface
    {
        const T5::GfxSurface *native=nullptr;
        Material *material=nullptr;
        std::array<Texture,4> worldTextures{};
    };
    struct ModelMesh
    {
        ComPtr<IDirect3DVertexBuffer9> vertices;
        ComPtr<IDirect3DIndexBuffer9> indices;
        Material *material=nullptr;
        unsigned vertexCount=0,triangleCount=0;
    };
    struct ModelFailure
    {
        unsigned surface=0,triangles=0;
        std::string material,technique,reason;
    };
    struct ModelResource
    {
        std::vector<ModelMesh> meshes;
        std::vector<ModelFailure> failures;
    };
    struct ModelInstance
    {
        const T5::GfxStaticModelDrawInst *draw=nullptr;
        const T5::GfxStaticModelInst *bounds=nullptr;
        std::array<ModelResource*,4> lods{};
        unsigned lodCount=0;
        T5ModelLightBinding lighting;
        const T5NativeImage *probe=nullptr;
        unsigned index=0;
    };
    int RigidLod(const ModelInstance &instance,const T5WorldCamera &camera,float invFov,bool lod0,
                 float &base,float &adjusted)
    {
        const auto &p=instance.draw->placement;
        float distance=0;
        for(unsigned j=0;j<3;++j) { const float d=p.origin[j]-camera.position[j]; distance+=d*d; }
        distance=std::sqrt(distance);
        const float scale=std::max(1.0f,p.scale);
        base=distance/scale; adjusted=distance*invFov/scale;
        if(lod0) return instance.lodCount?0:-1;
        auto select=[&](float d) {
            for(unsigned i=0;i<instance.lodCount;++i)
            {
                const float limit=instance.draw->model->lodInfo[i].dist;
                if(std::isfinite(limit) && (limit==0 || limit>d)) return int(i);
            }
            return -1;
        };
        int result=select(adjusted);
        return result<0 && adjusted!=base?select(base):result;
    }
    bool Visible(const float (*bounds)[3],const D3DXMATRIX &vp)
    {
        unsigned outside[6]{};
        for(unsigned i=0;i<8;++i)
        {
            D3DXVECTOR3 p(bounds[(i>>0)&1][0],bounds[(i>>1)&1][1],bounds[(i>>2)&1][2]);
            D3DXVECTOR4 v; D3DXVec3Transform(&v,&p,&vp);
            outside[0]+=v.x < -v.w; outside[1]+=v.x > v.w;
            outside[2]+=v.y < -v.w; outside[3]+=v.y > v.w;
            outside[4]+=v.z < 0; outside[5]+=v.z > v.w;
        }
        return std::none_of(std::begin(outside),std::end(outside),[](unsigned n){return n==8;});
    }
    size_t ImageBytes(const T5::GfxImage &i,const T5NativeImage &gpu)
    {
        size_t n=0; unsigned w=i.width,h=i.height;
        for(unsigned l=0;l<gpu.levels;++l)
        {
            if(gpu.format==D3DFMT_DXT1 || gpu.format==D3DFMT_DXT3 || gpu.format==D3DFMT_DXT5)
                n+=size_t((w+3)/4)*((h+3)/4)*(gpu.format==D3DFMT_DXT1?8:16);
            else n+=size_t(w)*h*(gpu.format==D3DFMT_A16B16G16R16F?8:
                gpu.format==D3DFMT_R5G6B5 || gpu.format==D3DFMT_A8L8?2:
                gpu.format==D3DFMT_L8 || gpu.format==D3DFMT_A8?1:4);
            w=std::max(1u,w/2); h=std::max(1u,h/2);
        }
        return n*(i.mapType==T5::MAPTYPE_CUBE?6:1);
    }
    struct DisplayVertex { float x,y,z,rhw,u,v; };
    const char *DisplayShader=R"(
        sampler2D scene : register(s0);
        float4 main(float2 uv:TEXCOORD0):COLOR0 {
            float3 c=max(tex2D(scene,uv).rgb,0);
            c=c/(1+c);
            c=pow(c,1.0/2.2);
            return float4(c,1);
        })";
}

struct T5WorldRenderer::Impl
{
    struct GpuTimer
    {
        ComPtr<IDirect3DQuery9> begin,end,freq,disjoint;
        bool pending=false;
        unsigned frame=0;
    };
    std::array<GpuTimer,4> timers;
    unsigned timerIndex=0;
    unsigned gpuFrame=0;
    bool timerUnavailable=false;
    GpuTimer *BeginGpu(bool enabled)
    {
        stats.gpuMs=-1; stats.gpuStatus=0; stats.gpuFrame=0;
        if(!enabled || timerUnavailable) return nullptr;
        auto &t=timers[timerIndex++%timers.size()];
        const unsigned currentFrame=++gpuFrame;
        if(!t.begin)
        {
            if(FAILED(device->CreateQuery(D3DQUERYTYPE_TIMESTAMP,t.begin.GetAddressOf())) ||
               FAILED(device->CreateQuery(D3DQUERYTYPE_TIMESTAMP,t.end.GetAddressOf())) ||
               FAILED(device->CreateQuery(D3DQUERYTYPE_TIMESTAMPFREQ,t.freq.GetAddressOf())) ||
               FAILED(device->CreateQuery(D3DQUERYTYPE_TIMESTAMPDISJOINT,t.disjoint.GetAddressOf())))
            { timerUnavailable=true; return nullptr; }
        }
        if(t.pending)
        {
            UINT64 a=0,b=0,f=0; BOOL disjoint=TRUE;
            HRESULT h[]={t.begin->GetData(&a,sizeof(a),0),t.end->GetData(&b,sizeof(b),0),
                         t.freq->GetData(&f,sizeof(f),0),t.disjoint->GetData(&disjoint,sizeof(disjoint),0)};
            if(std::any_of(std::begin(h),std::end(h),[](HRESULT v){return FAILED(v);}))
            { timerUnavailable=true; return nullptr; }
            if(std::any_of(std::begin(h),std::end(h),[](HRESULT v){return v!=S_OK;}))
            { stats.gpuStatus=3; return nullptr; }
            t.pending=false;
            if(disjoint || !f || b<a) stats.gpuStatus=2;
            else { stats.gpuStatus=1; stats.gpuFrame=t.frame; stats.gpuMs=1000.0*double(b-a)/double(f); }
        }
        else stats.gpuStatus=3;
        if(FAILED(t.freq->Issue(D3DISSUE_END)) || FAILED(t.disjoint->Issue(D3DISSUE_BEGIN)) ||
           FAILED(t.begin->Issue(D3DISSUE_END))) { timerUnavailable=true; return nullptr; }
        t.frame=currentFrame;
        return &t;
    }
    void EndGpu(GpuTimer *t)
    {
        if(!t) return;
        if(FAILED(t->end->Issue(D3DISSUE_END)) || FAILED(t->disjoint->Issue(D3DISSUE_END))) timerUnavailable=true;
        else t->pending=true;
    }
    IDirect3DDevice9 *device=nullptr;
    DBT5AssetView worldView;
    DBT5ResolutionContext context;
    std::vector<std::shared_ptr<const void>> leases;
    std::unique_ptr<T5NativeImages> images;
    ComPtr<IDirect3DVertexBuffer9> vertices,layers;
    ComPtr<IDirect3DIndexBuffer9> indices;
    ComPtr<IDirect3DTexture9> hdr;
    ComPtr<IDirect3DSurface9> hdrSurface,depth;
    ComPtr<IDirect3DPixelShader9> displayShader;
    ComPtr<IDirect3DStateBlock9> stateBlock;
    ComPtr<IDirect3DVertexBuffer9> skyVertices;
    ComPtr<IDirect3DIndexBuffer9> skyIndices;
    std::unique_ptr<T5::Material> skyMaterial;
    Material *skyPass=nullptr;
    unsigned skyVertexCount=0,skyTriangleCount=0;
    T5::GfxSkyDynamicIntensity skyIntensity{};
    std::array<float,4> skyMultiplier{1,1,1,1};
    std::map<std::pair<const T5::XModel*,unsigned>,std::unique_ptr<ModelResource>> models;
    std::map<const T5::Material*,std::unique_ptr<T5::Material>> modelMaterials;
    std::set<const T5::Material*> replacementInspected;
    std::vector<ModelInstance> modelInstances;
    std::vector<T5DynamicBrush> dynamicBrushes;
    T5ModelLighting modelLighting;
    T5SpatialQuery spatial;
    bool spatialReady=false;
    float lodInvFov=0;
    bool forceLod0=false;
    bool initialWind=false;
    std::array<float,4> windDirection{1,0,0,0}, windSpring{}, canopy{};
    int modelProbe=-1;
    unsigned modelProbeMode=0;
    unsigned width=0,height=0;
    std::map<const void*,ComPtr<IDirect3DVertexShader9>> vertexShaders;
    std::map<const void*,ComPtr<IDirect3DPixelShader9>> pixelShaders;
    std::map<std::pair<const void*,unsigned>,ComPtr<IDirect3DVertexDeclaration9>> declarations;
    // The current executor selects LIT. Geometry layout and permitted inputs
    // differ between world, model and sky even for the same native material.
    using MaterialKey=std::tuple<const T5::Material*,bool,bool>;
    std::map<MaterialKey,std::unique_ptr<Material>> materials;
    std::map<MaterialKey,std::string> rejected;
    std::map<const T5::GfxImage*,const T5NativeImage*> uploaded;
    std::vector<Surface> surfaces;
    std::vector<unsigned> order;
    std::array<unsigned,2> pair{UINT_MAX,UINT_MAX};
    T5WorldStats stats;
    bool sourceExposure=false;
    float exposure=8.0f;
    bool nativeExposure=false;
    T5FrameStateProvider frameState;
    std::unique_ptr<T5BloomPrefix> bloomPrefix;
    std::unique_ptr<T5NativeDisplay> nativeDisplay;
    T5WorldFog fogSettings;
    float eyeZ=0;
    std::array<float,4> sunDir{0,0,1,0},sunColor{};
    Clock::time_point start=Clock::now();
    fs::path output;

    const T5NativeImage *Image(DBT5OatAssetProvider &provider,const T5::GfxImage *image)
    {
        Need(Readable(image,sizeof(*image)) && image->name && Readable(image->name,1),"Invalid image");
        auto found=uploaded.find(image); if(found!=uploaded.end()) return found->second;
        DBT5AssetView view; std::string error;
        Need(ResolveImage(provider,context,image->name,view,error),"Unresolved image identity");
        const auto *resolved=view.As<T5::GfxImage>();
        Need(Readable(resolved,sizeof(*resolved)),"Invalid resolved image");
        if(resolved!=image)
        {
            const auto path=output/"image_overrides.csv";
            const bool header=!fs::exists(path) || fs::file_size(path)==0;
            std::ofstream log(path,std::ios::app);
            if(header) log << "image,selected_zone,selected_owner\n";
            log << std::quoted(image->name) << ',' << view.handle.zoneId << ',' << view.handle.ownerToken << '\n';
        }
        const auto startImage=Clock::now();
        const auto &gpu=images->Upload(view);
        stats.imageMs+=Ms(startImage);
        uploaded.emplace(image,&gpu); stats.gpuBytes+=ImageBytes(*resolved,gpu); ++stats.images;
        return &gpu;
    }
    // Optional local investigation. Pixel copies stay outside the report directory.
    void ProbeReplacement(DBT5OatAssetProvider &provider,const T5::Material &material)
    {
        const char *directory=std::getenv("JSG_T5_PRIVATE_TEXTURE_PROBE");
        if(!directory || !*directory || !material.techniqueSet || !material.techniqueSet->name ||
           std::string(material.techniqueSet->name)!="mc_unlit_replace" ||
           !Readable(material.textureTable,sizeof(T5::MaterialTextureDef)*material.textureCount)) return;
        if(!replacementInspected.insert(&material).second) return;
        const fs::path privateDir(directory);
        fs::create_directories(privateDir);
        const auto logPath=output/"replacement_pixels.csv";
        const bool newLog=!fs::exists(logPath) || fs::file_size(logPath)==0;
        std::ofstream log(logPath,std::ios::app);
        if(newLog) log << "material,technique,image,zone,owner,width,height,pixels,magenta_pixels,mean_r,mean_g,mean_b,result\n";
        for(unsigned i=0;i<material.textureCount;++i)
        {
            const auto *image=material.textureTable[i].u.image;
            if(!Readable(image,sizeof(*image)) || !image->name) continue;
            try
            {
                DBT5AssetView view; std::string error;
                Need(provider.Resolve(context,T5::ASSET_TYPE_IMAGE,image->name,view,error),"Resolve image");
                const auto &gpu=images->Upload(view);
                ComPtr<IDirect3DTexture9> tex;
                Check(gpu.texture.As(&tex),"Probe 2D texture");
                ComPtr<IDirect3DSurface9> src,copy;
                Check(tex->GetSurfaceLevel(0,src.GetAddressOf()),"Probe source");
                D3DSURFACE_DESC desc{}; Check(src->GetDesc(&desc),"Probe dimensions");
                Check(device->CreateOffscreenPlainSurface(desc.Width,desc.Height,D3DFMT_A8R8G8B8,
                    D3DPOOL_SYSTEMMEM,copy.GetAddressOf(),nullptr),"Probe surface");
                Check(D3DXLoadSurfaceFromSurface(copy.Get(),nullptr,nullptr,src.Get(),nullptr,nullptr,
                    D3DX_FILTER_NONE,0),"Decode probe");
                D3DLOCKED_RECT lock{}; Check(copy->LockRect(&lock,nullptr,D3DLOCK_READONLY),"Lock probe");
                uint64_t r=0,g=0,b=0,magenta=0;
                for(unsigned y=0;y<desc.Height;++y)
                {
                    const auto *row=reinterpret_cast<const uint32_t*>(static_cast<const unsigned char*>(lock.pBits)+size_t(y)*lock.Pitch);
                    for(unsigned x=0;x<desc.Width;++x)
                    {
                        const unsigned rr=(row[x]>>16)&255,gg=(row[x]>>8)&255,bb=row[x]&255;
                        r+=rr; g+=gg; b+=bb; magenta+=(rr>=240 && gg<=15 && bb>=240);
                    }
                }
                copy->UnlockRect();
                const uint64_t n=uint64_t(desc.Width)*desc.Height;
                const auto path=privateDir/(std::to_string(view.handle.zoneId)+"_"+std::to_string(i)+"_"+std::to_string(reinterpret_cast<uintptr_t>(image))+".png");
                const HRESULT saved=D3DXSaveSurfaceToFileW(path.c_str(),D3DXIFF_PNG,copy.Get(),nullptr,nullptr);
                log << std::quoted(material.info.name) << ',' << std::quoted(material.techniqueSet->name) << ','
                    << std::quoted(image->name) << ',' << view.handle.zoneId << ',' << view.handle.ownerToken << ','
                    << desc.Width << ',' << desc.Height << ',' << n << ',' << magenta << ','
                    << double(r)/n << ',' << double(g)/n << ',' << double(b)/n << ',' << (SUCCEEDED(saved)?"decoded":"PNG save failed") << '\n';
            }
            catch(const std::exception &e)
            { log << std::quoted(material.info.name) << ",," << std::quoted(image->name) << ",,,,,,,,," << std::quoted(e.what()) << '\n'; }
        }
    }
    Material *PrepareMaterial(DBT5OatAssetProvider &provider,const T5::Material *native,bool sky=false,bool model=false)
    {
        const MaterialKey key{native,sky,model};
        auto cached=materials.find(key);
        if(cached!=materials.end()) { ++stats.materialHits; return cached->second.get(); }
        if(rejected.count(key)) { ++stats.materialHits; return nullptr; }
        ++stats.materialMisses;
        try
        {
            Need(Readable(native,sizeof(*native)) && Readable(native->techniqueSet,sizeof(*native->techniqueSet)),"Invalid material");
            const auto &set=*native->techniqueSet;
            auto *tech=set.techniques[T5::TECHNIQUE_LIT];
            Need(Readable(tech,offsetof(T5::MaterialTechnique,passArray)) && tech->passCount==1 &&
                 Readable(tech->passArray,sizeof(T5::MaterialPass)),"Unsupported lit passes");
            const auto &pass=tech->passArray[0];
            auto m=std::make_unique<Material>();
            m->native=native;
            unsigned si=static_cast<unsigned char>(native->stateBitsEntry[T5::TECHNIQUE_LIT]);
            Need(si<native->stateBitsCount && Readable(native->stateBitsTable,sizeof(T5::GfxStateBits)*native->stateBitsCount),"Invalid state");
            const auto &bits=native->stateBitsTable[si].loadBits;
            m->state0=bits.raw[0]; m->state1=bits.raw[1]; m->custom=pass.customSamplerFlags;
            // Validate state before allocating GPU resources.
            const bool canopyDepthRead=initialWind && model && set.name &&
                std::string(set.name).find("treecanopy")!=std::string::npos &&
                (m->state0&255u)==0x12u && ((m->state0>>11)&1u)==0;
            Need(((m->state0>>8)&7)==0 && ((m->state0>>24)&7)==0 && !(m->state0&0x80000000u) &&
                 !(m->state1&0xf2u) && ((m->state1&1) || canopyDepthRead) &&
                 ((m->state0>>14)&3)!=0 && !(m->custom&~15u),"Specialized state");
            if(model) Need(!(m->custom&~1u),"Unsupported model custom sampler");
            auto elements=model?T5BuildModelDeclaration(pass):T5BuildWorldDeclaration(set,*tech,pass,m->type);
            if(model) { m->type=10; m->stride=0; }
            else m->stride=T5WorldLayerStride(m->type);
            Need(Readable(pass.vertexShader,sizeof(*pass.vertexShader)) && Readable(pass.pixelShader,sizeof(*pass.pixelShader)),"Invalid shaders");
            const auto &vs=pass.vertexShader->prog.loadDef;
            const auto &ps=pass.pixelShader->prog.loadDef;
            Need(vs.programSize>1 && ps.programSize>1 && Readable(vs.program,vs.programSize*4u) &&
                 Readable(ps.program,ps.programSize*4u),"Invalid shader programs");
            auto &v=vertexShaders[pass.vertexShader];
            const auto startShader=Clock::now();
            if(!v) Check(device->CreateVertexShader(reinterpret_cast<const DWORD*>(vs.program),v.GetAddressOf()),"Create VS");
            auto &p=pixelShaders[pass.pixelShader];
            if(!p) Check(device->CreatePixelShader(reinterpret_cast<const DWORD*>(ps.program),p.GetAddressOf()),"Create PS");
            auto &d=declarations[{pass.vertexDecl,m->type}];
            if(!d) Check(device->CreateVertexDeclaration(elements.data(),d.GetAddressOf()),"Create declaration");
            stats.shaderMs+=Ms(startShader);
            m->vs=v; m->ps=p; m->decl=d;
            unsigned n=unsigned(pass.perPrimArgCount)+pass.perObjArgCount+pass.stableArgCount;
            Need(n<=256 && (!n || Readable(pass.args,n*sizeof(*pass.args))),"Invalid arguments");
            for(unsigned j=0;j<n;++j)
            {
                const auto &a=pass.args[j];
                if(a.type==T5::MTL_ARG_CODE_PIXEL_SAMPLER)
                {
                    Need(model && a.u.codeSampler==T5::TEXTURE_SRC_CODE_MODEL_LIGHTING &&
                         a.dest<16 && m->modelLightingSlot<0,"Unsupported code sampler");
                    m->modelLightingSlot=int(a.dest);
                    continue;
                }
                if(a.type==T5::MTL_ARG_MATERIAL_PIXEL_SAMPLER)
                {
                    Need(Readable(native->textureTable,sizeof(T5::MaterialTextureDef)*native->textureCount),"Invalid texture table");
                    bool found=false;
                    for(unsigned k=0;k<native->textureCount;++k)
                    {
                        const auto &t=native->textureTable[k];
                        if(t.nameHash!=a.u.nameHash) continue;
                        Need(t.semantic!=T5::TS_WATER_MAP && a.dest<12,"Unsupported texture");
                        unsigned char state=0; std::memcpy(&state,&t.samplerState,1);
                        const T5::GfxImage *image=t.u.image;
                        if(sky || model)
                        {
                            Need(Readable(image,sizeof(*image)) && image->name,"Invalid sky image");
                            DBT5AssetView view; std::string error;
                            Need(ResolveImage(provider,context,image->name,view,error),"Unresolved sky image");
                            image=view.As<T5::GfxImage>();
                        }
                        m->textures.push_back({a.dest,state,Image(provider,image)}); found=true; break;
                    }
                    Need(found,"Missing material texture"); continue;
                }
                Constant c; c.dest=a.dest;
                c.vertex=a.type==T5::MTL_ARG_MATERIAL_VERTEX_CONST || a.type==T5::MTL_ARG_LITERAL_VERTEX_CONST || a.type==T5::MTL_ARG_CODE_VERTEX_CONST;
                if(a.type==T5::MTL_ARG_CODE_VERTEX_CONST || a.type==T5::MTL_ARG_CODE_PIXEL_CONST)
                {
                    c.code=true; c.source=a.u.codeConst.index; c.first=a.u.codeConst.firstRow; c.rows=a.u.codeConst.rowCount;
                    bool matrix=c.source==199 || c.source==215 || c.source==219;
                    if(!(c.rows && c.first+c.rows<=(matrix?4u:1u) && (matrix || c.source==32 || c.source==50 ||
                         c.source==51 || (c.source>=56 && c.source<=61) || c.source==137 ||
                         (model && (c.source==78 || c.source==53 ||
                           (initialWind && (c.source==79 || (c.source>=98 && c.source<=113) || c.source==119)))) ||
                         (sky && (c.source==44 || c.source==45 || c.source==46 || c.source==68 || c.source==194)))))
                        throw std::runtime_error("Unsupported code constant "+std::to_string(c.source));
                }
                else if(a.type==T5::MTL_ARG_MATERIAL_VERTEX_CONST || a.type==T5::MTL_ARG_MATERIAL_PIXEL_CONST)
                {
                    Need(Readable(native->constantTable,sizeof(T5::MaterialConstantDef)*native->constantCount),"Invalid constant table");
                    bool found=false;
                    for(unsigned k=0;k<native->constantCount;++k) if(native->constantTable[k].nameHash==a.u.nameHash)
                    { std::copy_n(native->constantTable[k].literal.v,4,c.literal.begin()); found=true; break; }
                    Need(found,"Missing material constant");
                }
                else if(a.type==T5::MTL_ARG_LITERAL_VERTEX_CONST || a.type==T5::MTL_ARG_LITERAL_PIXEL_CONST)
                { Need(Readable(a.u.literalConst,16),"Invalid literal"); std::copy_n(*a.u.literalConst,4,c.literal.begin()); }
                else throw std::runtime_error("Unsupported shader argument");
                Need(c.dest+c.rows<=(c.vertex?256u:224u),"Invalid constant registers");
                m->constants.push_back(c);
            }
            auto *result=m.get(); materials.emplace(key,std::move(m)); return result;
        }
        catch(const std::exception &e) { rejected[key]=e.what(); return nullptr; }
    }
    void PrepareModels(DBT5OatAssetProvider &provider,const T5::GfxWorld &world)
    {
        const auto prepareStart=Clock::now();
        const unsigned count=world.dpvs.smodelCount;
        if(!count || !Readable(world.dpvs.smodelDrawInsts,count*sizeof(T5::GfxStaticModelDrawInst)) ||
           !Readable(world.dpvs.smodelInsts,count*sizeof(T5::GfxStaticModelInst))) return;
        std::string lightingError;
        DBT5AssetView collision,comWorld;
        spatialReady=provider.Resolve(context,T5::ASSET_TYPE_CLIPMAP_PVS,world.name,collision,lightingError) &&
            spatial.Prepare(collision,lightingError);
        const bool lightingReady=spatialReady &&
            provider.Resolve(context,T5::ASSET_TYPE_COMWORLD,world.name,comWorld,lightingError) &&
            modelLighting.Prepare(device,world,comWorld,spatial,lightingError);
        std::ofstream gridLog(output/"grid_corner_visibility.csv");
        gridLog<<"instance,corner,x,y,z,weight,populated,traced,visible,fraction,hit_kind,hit_index,color,primary,retained,final_weight,influenced,selected_primary,primary_weight\n";
        if(lightingReady)
        {
            std::string validationError;
            if(!modelLighting.ValidateVolumes(output.string(),validationError))
            {
                std::ofstream failure(output/"lighting_validation_error.txt"); failure<<validationError;
            }
            for(unsigned i=0;i<count;++i)
            {
                T5ModelLightBinding b;
                if(!modelLighting.Diagnostic(i,b)) continue;
                for(unsigned j=0;j<8;++j)
                {
                    const auto &c=b.corners[j];
                    gridLog<<i<<','<<j<<','<<c.position[0]<<','<<c.position[1]<<','<<c.position[2]<<','
                        <<c.weight<<','<<c.populated<<','<<c.traced<<','<<c.visible<<','<<c.fraction<<','
                        <<c.hitKind<<','<<c.hitIndex<<','<<c.color<<','<<c.primary<<','<<c.retained<<','
                        <<c.finalWeight<<','<<c.influenced<<','<<b.primary<<','<<b.primaryWeight<<'\n';
                }
            }
        }
        else
        {
            std::ofstream failure(output/"lighting_validation_error.txt"); failure<<lightingError;
        }
        std::ofstream rejects(output/"model_rejections.csv"),bindings(output/"model_lighting.csv");
        std::ofstream coverage(output/"model_lod_preparation.csv");
        coverage<<"instance,model,lod,authored_surfaces,prepared_surfaces,rejected_surfaces,prepared_triangles,complete\n";
        if(lightingReady)
        {
            const auto t=modelLighting.GetTimings();
            std::ofstream timing(output/"lighting_prepare.csv");
            timing<<"grid_ms,influence_ms,atlas_ms,upload_ms,traces,influence_tests\n"
                  <<t.gridMs<<','<<t.influenceMs<<','<<t.atlasMs<<','<<t.uploadMs<<','<<t.traces<<','<<t.influenceTests<<'\n';
        }
        rejects << "instance,model,lod,surface,material,technique,triangles,reason\n";
        bindings << "instance,model,bank,entry,primary,probe,color_count,texture,coord_x,coord_y,coord_z,scale_x,scale_y,scale_z,native_handle,ground_packed,origin_x,origin_y,origin_z,mean_r,mean_g,mean_b";
        for(unsigned j=0;j<8;++j) bindings << ",color_" << j << ",weight_" << j;
        bindings << '\n';
        auto resolve=[&](unsigned type,const char *name) {
            DBT5AssetView view; std::string error;
            Need(name && Readable(name,1),"Invalid model asset name");
            std::string key(name); if(key.front()==',') key.erase(0,1);
            Need(provider.Resolve(context,type,key,view,error),"Unresolved model asset"); return view;
        };
        for(unsigned i=0;i<count;++i)
        {
            const auto &draw=world.dpvs.smodelDrawInsts[i];
            if(!Readable(draw.model,sizeof(T5::XModel))) continue;
            const unsigned lodCount=std::min(4u,unsigned(draw.model->numLods));
            std::array<ModelResource*,4> lods{};
            for(unsigned lodIndex=0;lodIndex<lodCount;++lodIndex)
            {
            auto inserted=models.emplace(std::make_pair(draw.model,lodIndex),nullptr);
            if(inserted.second)
            {
                auto resource=std::make_unique<ModelResource>();
                try
                {
                    auto view=resolve(T5::ASSET_TYPE_XMODEL,draw.model->name);
                    const auto *model=view.As<T5::XModel>();
                    Need(Readable(model,sizeof(*model)) && model->numBones==1 && model->numLods>lodIndex &&
                         Readable(model->surfs,model->numsurfs*sizeof(T5::XSurface)) &&
                         Readable(model->materialHandles,model->numsurfs*sizeof(*model->materialHandles)),"Unsupported rigid model");
                    const auto &lod=model->lodInfo[lodIndex];
                    Need(lod.numsurfs && unsigned(lod.surfIndex)+lod.numsurfs<=model->numsurfs,"Invalid rigid LOD");
                    for(unsigned j=0;j<lod.numsurfs;++j)
                    {
                        const unsigned k=lod.surfIndex+j;
                        const auto &surf=model->surfs[k];
                        const auto *original=model->materialHandles[k];
                        const char *name=Readable(original,sizeof(*original))?original->info.name:"";
                        const char *techName="";
                        try
                        {
                            Need(!(surf.flags & (T5::XSURFACE_FLAG_SKINNED|T5::XSURFACE_FLAG_DEFORMED|T5::XSURFACE_FLAG_STREAMED)) &&
                                 surf.vertCount && surf.triCount && Readable(surf.verts0,surf.vertCount*sizeof(T5::GfxPackedVertex)) &&
                                 Readable(surf.triIndices,surf.triCount*sizeof(T5::XSurfaceTri16)),"Unsupported native geometry");
                            for(unsigned t=0;t<surf.triCount;++t) for(unsigned c=0;c<3;++c)
                                Need(surf.triIndices[t].i[c]<surf.vertCount,"Invalid rigid index");
                            auto it=modelMaterials.find(original);
                            if(it==modelMaterials.end())
                            {
                                Need(Readable(original,sizeof(*original)),"Invalid model material");
                                auto mv=resolve(T5::ASSET_TYPE_MATERIAL,original->info.name);
                                const auto *mat=mv.As<T5::Material>();
                                Need(Readable(mat,sizeof(*mat)) && Readable(mat->techniqueSet,sizeof(*mat->techniqueSet)),"Invalid model technique");
                                auto tv=resolve(T5::ASSET_TYPE_TECHNIQUE_SET,mat->techniqueSet->name);
                                auto copy=std::make_unique<T5::Material>(*mat);
                                copy->techniqueSet=const_cast<T5::MaterialTechniqueSet*>(tv.As<T5::MaterialTechniqueSet>());
                                it=modelMaterials.emplace(original,std::move(copy)).first;
                            }
                            techName=it->second->techniqueSet->name;
                            if(draw.model->name && std::string(draw.model->name)=="t5_vehicle_us_truck_m35_basic_static")
                                ProbeReplacement(provider,*it->second);
                            Need(initialWind || std::string(techName).find("treecanopy")==std::string::npos,
                                 "Vegetation pass requires wind inputs");
                            auto *mat=PrepareMaterial(provider,it->second.get(),false,true);
                            if(!mat) throw std::runtime_error(rejected[{it->second.get(),false,true}]);
                            bool coords=false,scale=false;
                            for(const auto &c:mat->constants) if(c.code) { coords|=c.source==78; scale|=c.source==53; }
                            Need(coords && scale && mat->modelLightingSlot>=0,"No native model-lighting contract");
                            ModelMesh mesh; mesh.material=mat; mesh.vertexCount=surf.vertCount; mesh.triangleCount=surf.triCount;
                            const UINT vb=surf.vertCount*sizeof(T5::GfxPackedVertex),ib=surf.triCount*sizeof(T5::XSurfaceTri16);
                            Check(device->CreateVertexBuffer(vb,0,0,D3DPOOL_MANAGED,mesh.vertices.GetAddressOf(),nullptr),"Create model vertices");
                            Check(device->CreateIndexBuffer(ib,0,D3DFMT_INDEX16,D3DPOOL_MANAGED,mesh.indices.GetAddressOf(),nullptr),"Create model indices");
                            auto upload=[](auto *buffer,const void *src,size_t bytes) {
                                void *dst=nullptr; Check(buffer->Lock(0,0,&dst,0),"Lock model buffer");
                                std::memcpy(dst,src,bytes); Check(buffer->Unlock(),"Unlock model buffer");
                            };
                            upload(mesh.vertices.Get(),surf.verts0,vb); upload(mesh.indices.Get(),surf.triIndices,ib);
                            resource->meshes.push_back(std::move(mesh));
                        }
                        catch(const std::exception &e)
                        {
                            resource->failures.push_back({k,surf.triCount,name?name:"",techName?techName:"",e.what()});
                        }
                    }
                }
                catch(const std::exception &e)
                { resource->failures.push_back({0,0,"","",e.what()}); }
                inserted.first->second=std::move(resource);
            }
            auto *resource=inserted.first->second.get();
            lods[lodIndex]=resource;
            const char *modelName=draw.model->name?draw.model->name:"";
            uint64_t triangles=0;
            for(const auto &mesh:resource->meshes) triangles+=mesh.triangleCount;
            const unsigned authored=draw.model->lodInfo[lodIndex].numsurfs;
            coverage<<i<<','<<std::quoted(modelName)<<','<<lodIndex<<','<<authored<<','<<resource->meshes.size()
                    <<','<<resource->failures.size()<<','<<triangles<<','
                    <<(resource->failures.empty() && resource->meshes.size()==authored)<<'\n';
            for(const auto &f:resource->failures)
                rejects << i << ',' << std::quoted(modelName) << ',' << lodIndex << ',' << f.surface << ',' << std::quoted(f.material)
                        << ',' << std::quoted(f.technique) << ',' << f.triangles << ',' << std::quoted(f.reason) << '\n';
            }
            auto hasMeshes=[](const ModelResource *r){return r && !r->meshes.empty();};
            if(std::none_of(lods.begin(),lods.end(),hasMeshes)) continue;
            const char *modelName=draw.model->name?draw.model->name:"";
            T5ModelLightBinding binding; std::string reason;
            if(!lightingReady || !modelLighting.Binding(i,binding,reason))
            {
                if(!lightingReady) reason=lightingError;
                rejects << i << ',' << std::quoted(modelName) << ",0,-1,\"\",\"\",0," << std::quoted(reason) << '\n';
                continue;
            }
            const T5NativeImage *probe=nullptr;
            try
            {
                bool needsProbe=false;
                for(const auto *resource:lods) if(resource)
                    for(const auto &mesh:resource->meshes) needsProbe|=(mesh.material->custom&1)!=0;
                if(needsProbe)
                {
                    const unsigned idx=(unsigned char)draw.reflectionProbeIndex;
                    Need(idx<world.draw.reflectionProbeCount && Readable(world.draw.reflectionProbes,
                        sizeof(T5::GfxReflectionProbe)*world.draw.reflectionProbeCount),"Missing model reflection probe");
                    probe=Image(provider,world.draw.reflectionProbes[idx].reflectionImage);
                }
            }
            catch(const std::exception &e)
            { rejects << i << ',' << std::quoted(modelName) << ",0,-1,\"\",\"\",0," << std::quoted(e.what()) << '\n'; continue; }
            modelInstances.push_back({&draw,&world.dpvs.smodelInsts[i],lods,lodCount,binding,probe,i});
            bindings << i << ',' << std::quoted(modelName) << ',' << binding.bank << ',' << binding.entry << ','
                     << binding.primary << ',' << unsigned((unsigned char)draw.reflectionProbeIndex) << ','
                     << binding.colorCount << ',' << binding.texture;
            for(unsigned j=0;j<3;++j) bindings << ',' << binding.coordinates[j];
            for(unsigned j=0;j<3;++j) bindings << ',' << binding.lookupScale[j];
            bindings << ',' << unsigned(draw.lightingHandle) << ',' << world.dpvs.smodelInsts[i].groundLighting.packed;
            for(float x:world.dpvs.smodelInsts[i].lightingOrigin) bindings << ',' << x;
            for(float x:binding.meanLinear) bindings << ',' << x;
            for(unsigned j=0;j<8;++j) bindings << ',' << binding.colorIndices[j] << ',' << binding.weights[j];
            bindings << '\n';
        }
        std::ofstream status(output/"model_status.csv");
        std::set<const T5::XModel*> preparedModels;
        for(const auto &m:models) if(m.second && !m.second->meshes.empty()) preparedModels.insert(m.first.first);
        status << "native_instances,prepared_instances,prepared_unique_models\n" << count << ',' << modelInstances.size() << ','
               << preparedModels.size() << '\n';
        stats.modelInstances=unsigned(modelInstances.size());
        std::ofstream elapsed(output/"model_prepare_time.csv");
        elapsed<<"model_prepare_including_lighting_ms\n"<<Ms(prepareStart)<<'\n';
    }
    void PrepareSky(DBT5OatAssetProvider &provider,const T5::GfxWorld &world)
    {
        auto resolve=[&](unsigned type,const char *name) {
            Need(name && Readable(name,1),"Invalid sky asset name");
            std::string key(name),error; if(!key.empty() && key.front()==',') key.erase(0,1);
            DBT5AssetView view; Need(provider.Resolve(context,type,key,view,error),"Unresolved sky asset");
            return view;
        };
        auto modelView=resolve(T5::ASSET_TYPE_XMODEL,world.skyBoxModel);
        const auto *model=modelView.As<T5::XModel>();
        Need(Readable(model,sizeof(*model)) && model->numLods && model->lodInfo[0].numsurfs==1 &&
             Readable(model->surfs,sizeof(T5::XSurface)*model->numsurfs) &&
             Readable(model->materialHandles,sizeof(*model->materialHandles)*model->numsurfs),"Unsupported sky model");
        unsigned index=model->lodInfo[0].surfIndex;
        Need(index<model->numsurfs,"Invalid sky surface");
        const auto &surface=model->surfs[index];
        Need(!(surface.flags & (T5::XSURFACE_FLAG_SKINNED|T5::XSURFACE_FLAG_DEFORMED|T5::XSURFACE_FLAG_STREAMED)) &&
             surface.vertCount && surface.triCount &&
             Readable(surface.verts0,sizeof(T5::GfxPackedVertex)*surface.vertCount) &&
             Readable(surface.triIndices,sizeof(T5::XSurfaceTri16)*surface.triCount),"Invalid sky geometry");
        for(unsigned i=0;i<surface.triCount;++i) for(unsigned j=0;j<3;++j)
            Need(surface.triIndices[i].i[j]<surface.vertCount,"Invalid sky index");
        const auto *material=model->materialHandles[index];
        Need(Readable(material,sizeof(*material)),"Invalid sky material");
        auto mv=resolve(T5::ASSET_TYPE_MATERIAL,material->info.name);
        material=mv.As<T5::Material>();
        Need(Readable(material,sizeof(*material)) && Readable(material->techniqueSet,sizeof(*material->techniqueSet)),"Invalid sky technique");
        auto tv=resolve(T5::ASSET_TYPE_TECHNIQUE_SET,material->techniqueSet->name);
        skyMaterial=std::make_unique<T5::Material>(*material);
        skyMaterial->techniqueSet=const_cast<T5::MaterialTechniqueSet*>(tv.As<T5::MaterialTechniqueSet>());
        const auto *tech=skyMaterial->techniqueSet->techniques[T5::TECHNIQUE_LIT];
        Need(Readable(tech,offsetof(T5::MaterialTechnique,passArray)) && tech->passCount==1 &&
             Readable(tech->passArray,sizeof(T5::MaterialPass)),"Unsupported sky pass");
        auto *decl=tech->passArray[0].vertexDecl;
        Need(Readable(decl,sizeof(*decl)) && decl->streamCount==1 &&
             decl->routing.data[0].source==0 && decl->routing.data[0].dest==0,"Unsupported sky vertex layout");
        skyPass=PrepareMaterial(provider,skyMaterial.get(),true);
        Need(skyPass!=nullptr,"Unsupported sky material contract");
        skyIntensity=world.skyDynIntensity;
        skyVertexCount=surface.vertCount; skyTriangleCount=surface.triCount;
        Check(device->CreateVertexBuffer(sizeof(T5::GfxPackedVertex)*skyVertexCount,0,0,D3DPOOL_MANAGED,skyVertices.GetAddressOf(),nullptr),"Create sky vertices");
        Check(device->CreateIndexBuffer(sizeof(T5::XSurfaceTri16)*skyTriangleCount,0,D3DFMT_INDEX16,D3DPOOL_MANAGED,skyIndices.GetAddressOf(),nullptr),"Create sky indices");
        auto upload=[](auto *buffer,const void *src,size_t bytes) {
            void *dst=nullptr; Check(buffer->Lock(0,0,&dst,0),"Lock sky buffer");
            std::memcpy(dst,src,bytes); Check(buffer->Unlock(),"Unlock sky buffer");
        };
        upload(skyVertices.Get(),surface.verts0,sizeof(T5::GfxPackedVertex)*skyVertexCount);
        upload(skyIndices.Get(),surface.triIndices,sizeof(T5::XSurfaceTri16)*skyTriangleCount);
    }
    void Targets(IDirect3DSurface9 *back)
    {
        D3DSURFACE_DESC desc{}; Check(back->GetDesc(&desc),"Backbuffer description");
        D3DSURFACE_DESC existing{};
        if(hdr && SUCCEEDED(hdr->GetLevelDesc(0,&existing)) &&
           existing.Width==desc.Width && existing.Height==desc.Height) return;
        hdr.Reset(); hdrSurface.Reset(); depth.Reset(); width=height=0;
        Check(device->CreateTexture(desc.Width,desc.Height,1,D3DUSAGE_RENDERTARGET,D3DFMT_A16B16G16R16F,D3DPOOL_DEFAULT,hdr.GetAddressOf(),nullptr),"Create HDR");
        Check(hdr->GetSurfaceLevel(0,hdrSurface.GetAddressOf()),"HDR surface");
        Check(device->CreateDepthStencilSurface(desc.Width,desc.Height,D3DFMT_D24S8,D3DMULTISAMPLE_NONE,0,TRUE,depth.GetAddressOf(),nullptr),"Create depth");
        width=desc.Width; height=desc.Height;
    }
    void FrameConstants(const Material &mat,const D3DXMATRIX &vp,float seconds,
                        const D3DXMATRIX *worldT=nullptr,const D3DXMATRIX *worldVpT=nullptr,
                        const T5ModelLightBinding *lighting=nullptr)
    {
        D3DXMATRIX identity; D3DXMatrixIdentity(&identity);
        float fog[4]{},fog2[4]{},fogColor[4]{},sunFogColor[4]{},skyTransition[4]{}, sunFog[4]{0,1,0,0}, sunFogDir[4]{0,0,1,0},
              hdrValue[4]{1,1,1,0}, time[4]{seconds,0,0,0};
        if(fogSettings.enabled)
        {
            // R_SetFrameFog encodes the interpolated client fog for shader use.
            const auto &s=fogSettings;
            constexpr float rad=3.14159265358979323846f/180,ln2=0.6931471805599453f;
            float start=std::cos(s.startAngle*rad),end=std::cos(s.endAngle*rad);
            float slope=start!=end?1/(start-end):1e7f;
            sunFog[0]=-end*slope; sunFog[1]=slope;
            std::copy_n(s.sunDirection,4,sunFogDir); std::copy_n(s.sunColor,4,sunFogColor);
            std::copy_n(s.color,4,fogColor);
            if(s.density>0)
            {
                float maxDensity=std::clamp(s.maxDensity,s.density,100*s.density);
                float v=std::log(s.density/maxDensity)-s.heightDensity*(eyeZ-s.baseHeight)*ln2;
                fog2[0]=v>=0?v+1:std::exp(v);
                fog[0]=v; fog[1]=-maxDensity*(s.heightDensity>0?ln2:1);
                fog[2]=s.density*s.start; fog[3]=-s.heightDensity*ln2;
            }
        }
        // R_SetExposure and R_SetHDRControlConstants use blackPoint[3] / 8
        // in the normal scene path. The caller supplies a diagnostic exposure
        // until the client vision producer is available.
        if(sourceExposure) { hdrValue[0]=exposure/8.0f; hdrValue[1]=hdrValue[2]=0; }
        for(const auto &c:mat.constants)
        {
            const float *v=c.literal.data();
            if(c.code)
            {
                switch(c.source)
                {
                case 199:v=worldT?&worldT->_11:&identity._11;break;
                case 215:v=&vp._11;break;
                case 219:v=worldVpT?&worldVpT->_11:&vp._11;break;
                case 32:v=time;break;
                case 44:case 45:case 46:v=&identity.m[c.source-44][0];break;
                case 50:v=sunDir.data();break; case 51:v=sunColor.data();break;
                case 53:Need(lighting!=nullptr,"Missing model lookup scale"); v=lighting->lookupScale.data();break;
                case 78:Need(lighting!=nullptr,"Missing model lighting coordinates"); v=lighting->coordinates.data();break;
                case 79:v=windDirection.data();break;
                case 98:case 99:case 100:case 101:case 102:case 103:case 104:case 105:
                case 106:case 107:case 108:case 109:case 110:case 111:case 112:case 113:
                    v=windSpring.data();break;
                case 119:v=canopy.data();break;
                case 56:v=fog;break; case 57:v=fog2;break; case 58:v=fogColor;break;
                case 59:v=sunFog;break; case 60:v=sunFogDir;break; case 61:v=sunFogColor;break;
                case 68:v=skyTransition;break;
                case 137:v=hdrValue;break;
                case 194:v=skyMultiplier.data();break;
                default:throw std::runtime_error("Unknown frame constant");
                }
                v+=4*c.first;
            }
            Check(c.vertex?device->SetVertexShaderConstantF(c.dest,v,c.rows):device->SetPixelShaderConstantF(c.dest,v,c.rows),"Set frame constants");
        }
    }
};

T5WorldRenderer::T5WorldRenderer():impl(std::make_unique<Impl>()) {}
T5WorldRenderer::~T5WorldRenderer()=default;
const T5WorldStats &T5WorldRenderer::Stats() const { return impl->stats; }
const T5SpatialQuery *T5WorldRenderer::Spatial() const { return impl->spatialReady?&impl->spatial:nullptr; }
const T5ExposureFrame &T5WorldRenderer::Exposure() const { return impl->frameState.Exposure(); }
const std::string &T5WorldRenderer::VisionName() const { return impl->frameState.VisionName(); }
void T5WorldRenderer::SetModelProbe(int instance,unsigned mode)
{
    impl->modelProbe=instance; impl->modelProbeMode=mode;
}
void T5WorldRenderer::SetLod0(bool enabled) { impl->forceLod0=enabled; }
void T5WorldRenderer::SetDynamicBrushes(const std::vector<T5DynamicBrush> &brushes)
{
    impl->dynamicBrushes=brushes;
}
void T5WorldRenderer::SetFrameInputs(bool sourceExposure,float exposure,bool nativeExposure)
{
    impl->sourceExposure=sourceExposure; impl->exposure=exposure; impl->nativeExposure=nativeExposure;
}
void T5WorldRenderer::SetFog(const T5WorldFog &fog) { impl->fogSettings=fog; }
bool T5WorldRenderer::StateRestorationFailed() { return restorationFailed; }
bool T5WorldRenderer::Current(DBT5OatAssetProvider &provider) const
{
    if(!impl->worldView || !provider.IsCurrent(impl->worldView.handle)) return false;
    const auto zones=provider.ListZones(impl->context.nameSpace);
    if(zones.size()!=impl->context.allowedZoneIds.size()) return false;
    for(const auto &z:zones)
        if(std::find(impl->context.allowedZoneIds.begin(),impl->context.allowedZoneIds.end(),z.zoneId)==impl->context.allowedZoneIds.end()) return false;
    return true;
}
bool T5WorldRenderer::Prepare(IDirect3DDevice9 *device, DBT5OatAssetProvider &provider,
    const DBT5MapSessionConfig &config,
    const fs::path &install, const fs::path &output, std::string &error, bool gameplay)
{
    impl=std::make_unique<Impl>();
    auto &s=*impl;
    try
    {
        Need(device!=nullptr,"Missing device"); s.device=device; s.output=output;
        fs::create_directories(output);
        s.context.nameSpace=config.nameSpace;
        const auto zones=provider.ListZones(s.context.nameSpace);
        for(const auto &z:zones) s.context.allowedZoneIds.push_back(z.zoneId);
        s.leases=provider.RetainNamespace(s.context.nameSpace);
        Need(!zones.empty() && !s.leases.empty(),"Missing world namespace");
        Need(provider.Resolve(s.context,T5::ASSET_TYPE_GFXWORLD,config.worldName,s.worldView,error),"World resolution failed");
        const auto *w=s.worldView.As<T5::GfxWorld>();
        Need(Readable(w,sizeof(*w)) && w->draw.vertexCount>0 && w->draw.indexCount>0 &&
             w->dpvs.staticSurfaceCount>0 && w->surfaceCount>0 && unsigned(w->surfaceCount)>=w->dpvs.staticSurfaceCount &&
             w->surfaceCount<=1000000,"Invalid world");
        // R_InitWind establishes this initial state before client wind updates.
        // Opt in to the frozen initial state while the client producer is absent.
        const char *windMode=std::getenv("JSG_T5_INITIAL_WIND");
        s.initialWind=windMode && std::strcmp(windMode,"1")==0;
        s.canopy={w->sunParse.treeScatterIntensity,w->sunParse.treeScatterAmount,0,0};
        const bool visionReady=s.frameState.Initialize(provider,s.context,config,*w,(output/"vision_state.csv").string());
        {
            std::ofstream inventory(output/("exposure_volumes_"+config.mapName+".csv"),std::ios::trunc);
            inventory<<"volume,plane_index,a,b,c,d,control,exposure,increase_scale,decrease_scale,feather_range,feather_adjust\n";
            if((!w->exposureVolumeCount || Readable(w->exposureVolumes,size_t(w->exposureVolumeCount)*sizeof(T5::GfxExposureVolume))) &&
               (!w->exposureVolumePlaneCount || Readable(w->exposureVolumePlanes,size_t(w->exposureVolumePlaneCount)*sizeof(T5::GfxVolumePlane))))
            {
                for(unsigned i=0;i<w->exposureVolumeCount;++i)
                {
                    const auto &v=w->exposureVolumes[i]; unsigned first=v.control&65535u,n=((v.control>>16)&255u)+1;
                    if(first>=w->exposureVolumePlaneCount || n>w->exposureVolumePlaneCount-first) continue;
                    for(unsigned j=0;j<n;++j)
                    {
                        const auto &p=w->exposureVolumePlanes[first+j].plane;
                        inventory<<i<<','<<first+j<<','<<p[0]<<','<<p[1]<<','<<p[2]<<','<<p[3]<<','<<v.control<<','
                                 <<v.exposure<<','<<v.luminanceIncreaseScale<<','<<v.luminanceDecreaseScale<<','
                                 <<v.featherRange<<','<<v.featherAdjust<<'\n';
                    }
                }
            }
        }
        InventoryPostFx(provider,s.context,output);
        const char *prefix=std::getenv("JSG_T5_POSTFX_PREFIX");
        const char *display=std::getenv("JSG_T5_DISPLAY");
        if(gameplay && visionReady)
        {
            s.nativeDisplay=std::make_unique<T5NativeDisplay>();
            if(!s.nativeDisplay->Initialize(device,provider,s.context,output)) s.nativeDisplay.reset();
        }
        else if(!gameplay && display && std::strcmp(display,"native")==0)
        {
            s.nativeDisplay=std::make_unique<T5NativeDisplay>();
            Need(s.nativeDisplay->Initialize(device,provider,s.context,output),"Native display initialization failed");
        }
        else if(prefix && std::strcmp(prefix,"1")==0)
        {
            s.bloomPrefix=std::make_unique<T5BloomPrefix>();
            if(!s.bloomPrefix->Initialize(device,provider,s.context,output)) s.bloomPrefix.reset();
        }
        Need(Readable(w->sunLight,sizeof(*w->sunLight)),"Missing world sun");
        std::copy_n(w->sunLight->dir,3,s.sunDir.begin());
        std::copy_n(w->sunLight->diffuseColor,3,s.sunColor.begin()); s.sunColor[3]=1;
        const size_t vb=sizeof(T5::GfxWorldVertex)*size_t(w->draw.vertexCount);
        const size_t ib=sizeof(uint16_t)*size_t(w->draw.indexCount);
        const size_t lb=w->draw.vertexLayerDataSize;
        Need(vb<=UINT_MAX && ib<=UINT_MAX && lb && Readable(w->draw.vd.vertices,vb) &&
             Readable(w->draw.indices,ib) && Readable(w->draw.vld.data,lb) &&
             Readable(w->dpvs.surfaces,sizeof(T5::GfxSurface)*size_t(w->surfaceCount)),"Invalid world arrays");
        const auto startBuffers=Clock::now();
        Check(device->CreateVertexBuffer(UINT(vb),0,0,D3DPOOL_MANAGED,s.vertices.GetAddressOf(),nullptr),"Create world VB");
        Check(device->CreateVertexBuffer(UINT(lb),0,0,D3DPOOL_MANAGED,s.layers.GetAddressOf(),nullptr),"Create layer VB");
        Check(device->CreateIndexBuffer(UINT(ib),0,D3DFMT_INDEX16,D3DPOOL_MANAGED,s.indices.GetAddressOf(),nullptr),"Create world IB");
        auto upload=[](auto *buffer,const void *src,size_t size) {
            void *dst=nullptr; Check(buffer->Lock(0,0,&dst,0),"Lock buffer");
            std::memcpy(dst,src,size); Check(buffer->Unlock(),"Unlock buffer");
        };
        upload(s.vertices.Get(),w->draw.vd.vertices,vb); upload(s.layers.Get(),w->draw.vld.data,lb);
        upload(s.indices.Get(),w->draw.indices,ib); s.stats.gpuBytes=vb+lb+ib;
        s.stats.bufferMs=Ms(startBuffers);
        s.images=std::make_unique<T5NativeImages>(device,install,output/"images");
        ComPtr<ID3DXBuffer> code,errors;
        HRESULT hr=D3DXCompileShader(DisplayShader,UINT(std::strlen(DisplayShader)),nullptr,nullptr,"main","ps_3_0",0,
            code.GetAddressOf(),errors.GetAddressOf(),nullptr);
        if(FAILED(hr)) throw std::runtime_error(errors?static_cast<const char*>(errors->GetBufferPointer()):"Display shader compilation failed");
        Check(device->CreatePixelShader(static_cast<const DWORD*>(code->GetBufferPointer()),s.displayShader.GetAddressOf()),"Create display shader");
        s.stats.total=w->dpvs.staticSurfaceCount; s.surfaces.resize(size_t(w->surfaceCount));
        std::ofstream rejected(output/"rejected_surfaces.csv"); rejected<<"surface,reason\n";
        for(unsigned i=0;i<s.surfaces.size();++i)
        {
            try
            {
                const auto &native=w->dpvs.surfaces[i]; const auto &t=native.tris;
                Need(i>=s.stats.total || (i>=w->dpvs.litSurfsBegin && i<w->dpvs.litSurfsEnd),"Outside lit region");
                Need(Readable(native.material,sizeof(*native.material)) && native.material->cameraRegion==0,"Special camera region");
                Need(t.firstVertex>=0 && t.vertexCount && t.triCount && t.baseIndex>=0 &&
                     uint64_t(t.firstVertex)+t.vertexCount<=unsigned(w->draw.vertexCount) &&
                     uint64_t(t.baseIndex)+3ull*t.triCount<=unsigned(w->draw.indexCount) &&
                     t.stream2ByteOffset<0,"Invalid geometry range or third stream");
                for(unsigned j=0;j<3u*t.triCount;++j)
                    Need(w->draw.indices[t.baseIndex+j]<t.vertexCount,"Invalid local index");
                auto *m=s.PrepareMaterial(provider,native.material);
                if(!m) throw std::runtime_error(s.rejected[{native.material,false,false}]);
                Need(!m->stride || (t.vertexLayerData>=0 &&
                     uint64_t(t.vertexLayerData)+uint64_t(t.vertexCount)*m->stride<=lb),"Invalid layer range");
                Surface prepared; prepared.native=&native; prepared.material=m;
                auto bind=[&](unsigned k,unsigned flag,unsigned slot,unsigned state,const T5::GfxImage *img) {
                    if(m->custom&flag) prepared.worldTextures[k]={slot,state,s.Image(provider,img)};
                };
                unsigned lm=static_cast<unsigned char>(native.lightmapIndex);
                unsigned probe=static_cast<unsigned char>(native.reflectionProbeIndex);
                if(m->custom&14)
                {
                    Need(lm<unsigned(w->draw.lightmapCount) && Readable(w->draw.lightmaps,sizeof(T5::GfxLightmapArray)*w->draw.lightmapCount),"Missing lightmap");
                    const auto &maps=w->draw.lightmaps[lm];
                    bind(1,2,12,0x62,maps.primary); bind(2,4,13,0x62,maps.secondary); bind(3,8,14,0x62,maps.secondaryB);
                }
                if(m->custom&1)
                {
                    Need(probe<w->draw.reflectionProbeCount && Readable(w->draw.reflectionProbes,sizeof(T5::GfxReflectionProbe)*w->draw.reflectionProbeCount),"Missing probe");
                    bind(0,1,15,0x72,w->draw.reflectionProbes[probe].reflectionImage);
                }
                s.surfaces[i]=prepared; if(i<s.stats.total) ++s.stats.prepared;
            }
            catch(const std::exception &e) { rejected<<i<<",\""<<e.what()<<"\"\n"; }
        }
        if(Readable(w->dpvs.sortedSurfIndex,s.stats.total*sizeof(uint16_t)))
        {
            std::vector<bool> seen(s.stats.total,false);
            for(unsigned i=0;i<s.stats.total;++i)
            {
                unsigned n=w->dpvs.sortedSurfIndex[i];
                if(n<s.stats.total && !seen[n]) { seen[n]=true; if(s.surfaces[n].native) s.order.push_back(n); }
            }
            Need(s.order.size()==s.stats.prepared,"Incomplete native surface sort");
        }
        else throw std::runtime_error("Missing native surface sort");
        Need(!s.order.empty(),"No compatible surfaces");
        try
        {
            s.PrepareSky(provider,*w);
            std::ofstream(output/"sky_status.txt") << "Native sky model prepared\n";
        }
        catch(const std::exception &e)
        {
            s.skyPass=nullptr;
            std::ofstream(output/"sky_status.txt") << "Sky unavailable: " << e.what() << '\n';
        }
        s.PrepareModels(provider,*w);
        s.stats.shaderObjects=std::count_if(s.vertexShaders.begin(),s.vertexShaders.end(),[](auto &v){return bool(v.second);})+
            std::count_if(s.pixelShaders.begin(),s.pixelShaders.end(),[](auto &v){return bool(v.second);});
        s.stats.declarations=std::count_if(s.declarations.begin(),s.declarations.end(),[](auto &v){return bool(v.second);});
        s.images->FlushInventory(); s.stats.prepareMs=Ms(s.start);
        return true;
    }
    catch(const std::exception &e) { error=e.what(); impl=std::make_unique<Impl>(); return false; }
}

bool T5WorldRenderer::SelectOcclusionPair(const T5WorldCamera &camera,std::string &description)
{
    auto &s=*impl;
    if(!s.worldView) return false;
    const auto *w=s.worldView.As<T5::GfxWorld>();
    constexpr float rad=3.14159265358979323846f/180;
    float y=camera.yaw*rad,p=camera.pitch*rad;
    D3DXVECTOR3 eye(camera.position[0],camera.position[1],camera.position[2]);
    D3DXVECTOR3 dir(std::cos(p)*std::cos(y),std::cos(p)*std::sin(y),-std::sin(p));
    std::vector<std::pair<float,unsigned>> hits;
    for(unsigned i:s.order)
    {
        const auto &surface=s.surfaces[i];
        if(!(surface.material->state0&0x800u)) continue;
        const auto &t=surface.native->tris; float best=FLT_MAX;
        for(unsigned j=0;j<t.triCount;++j)
        {
            D3DXVECTOR3 v[3];
            for(unsigned k=0;k<3;++k)
            {
                const auto &p0=w->draw.vd.vertices[t.firstVertex+w->draw.indices[t.baseIndex+3*j+k]];
                v[k]=D3DXVECTOR3(p0.xyz[0],p0.xyz[1],p0.xyz[2]);
            }
            D3DXVECTOR3 a=v[1]-v[0],b=v[2]-v[0],normal;
            D3DXVec3Cross(&normal,&a,&b);
            float facing=D3DXVec3Dot(&normal,&dir);
            unsigned cull=(surface.material->state0>>14)&3;
            if((cull==2 && facing<=0) || (cull==3 && facing>=0)) continue;
            float u,vv,d;
            if(D3DXIntersectTri(&v[0],&v[1],&v[2],&eye,&dir,&u,&vv,&d) && d>=camera.nearClip && d<best) best=d;
        }
        if(best<FLT_MAX) hits.emplace_back(best,i);
    }
    std::sort(hits.begin(),hits.end());
    if(hits.empty()) return false;
    for(size_t j=1;j<hits.size();++j)
    {
        if(hits[j].first-hits[0].first<16 || s.surfaces[hits[j].second].material==s.surfaces[hits[0].second].material) continue;
        s.pair={hits[0].second,hits[j].second};
        description="near="+std::to_string(s.pair[0])+" distance="+std::to_string(hits[0].first)+
            " far="+std::to_string(s.pair[1])+" distance="+std::to_string(hits[j].first);
        return true;
    }
    return false;
}

bool T5WorldRenderer::Render(IDirect3DDevice9 *device, IDirect3DSwapChain9 *chain, const T5WorldCamera &camera,
    bool frustum,bool reverse,bool opaqueOnly,unsigned pairMode,const fs::path &capture,bool profile,std::string &error)
{
    auto &s=*impl; const auto start=Clock::now();
    restorationFailed=false;
    try
    {
        const bool gameplay=camera.gameplayView;
        Need(device && device==s.device && (gameplay || chain) && s.worldView,"Invalid world device");
        const auto *frameWorld=s.worldView.As<T5::GfxWorld>();
        s.frameState.Update(*frameWorld,camera.position,
            std::chrono::duration<float,std::milli>(start-s.start).count(),
            gameplay || s.nativeExposure || bool(s.bloomPrefix) || bool(s.nativeDisplay));
        if(gameplay)
        {
            const auto &e=s.frameState.Exposure();
            if(e.valid) { s.exposure=e.value; s.sourceExposure=true; }
            else s.sourceExposure=false;
            if(!capture.empty())
            {
                fs::create_directories(capture.parent_path());
                auto path=capture; path+=L".exposure.csv";
                std::ofstream out(path);
                out<<"vision,volume,valid,adapted,target,hdr_multiplier,feather\n"
                   <<s.frameState.VisionName()<<','<<e.volume<<','<<e.valid<<','<<e.value<<','
                   <<e.target<<','<<e.hdr[0]<<','<<e.feather<<'\n';
            }
        }
        if(s.bloomPrefix || s.nativeDisplay)
        {
            const auto &e=s.frameState.Exposure();
            Need(e.valid,"Native bloom prefix exposure unresolved");
            s.exposure=e.value; s.sourceExposure=true;
        }
        if(s.nativeExposure)
        {
            const auto &e=s.frameState.Exposure();
            if(e.valid) s.exposure=e.value;
            else s.sourceExposure=false;
            if(!capture.empty())
            {
                auto path=capture; path+=L".exposure.csv";
                std::ofstream out(path);
                out<<"mode,volume,adapted_exposure,hdr_multiplier,unresolved,target,feather,vision\n"
                   <<"native_volume,"<<e.volume<<','<<e.value<<','<<e.hdr[0]<<','<<!e.valid<<','
                   <<e.target<<','<<e.feather<<','<<s.frameState.VisionName()<<'\n';
            }
        }
        auto *gpuTimer=s.BeginGpu(profile);
        ComPtr<IDirect3DSurface9> back;
        D3DVIEWPORT9 gameplayViewport{};
        if(gameplay)
        {
            Check(device->GetViewport(&gameplayViewport),"Get gameplay viewport");
            Need(gameplayViewport.Width && gameplayViewport.Height,"Invalid gameplay viewport");
            s.width=gameplayViewport.Width; s.height=gameplayViewport.Height;
        }
        else
        {
            Check(chain->GetBackBuffer(0,D3DBACKBUFFER_TYPE_MONO,back.GetAddressOf()),"Get backbuffer");
            s.Targets(back.Get());
        }
        if(!s.stateBlock) Check(device->CreateStateBlock(D3DSBT_ALL,s.stateBlock.GetAddressOf()),"Create state block");
        auto phase=Clock::now();
        StateGuard guard(device,s.stateBlock.Get());
        auto &st=s.stats;
        st.stateCaptureMs=Ms(phase);
        const bool native=s.nativeDisplay && s.nativeDisplay->Resize(s.width,s.height,gameplay);
        if(!gameplay && s.nativeDisplay) Need(native,"Native display targets unavailable");
        const bool prefix=!gameplay && s.bloomPrefix && s.bloomPrefix->Resize(s.width,s.height);
        if(!gameplay && s.bloomPrefix) Need(prefix,"Native bloom targets unavailable");
        D3DVIEWPORT9 viewport{0,0,s.width,s.height,0,1};
        bool gameplayOffscreen=false;
        if(gameplay && guard.rt[0] && guard.depth && !gameplayViewport.X && !gameplayViewport.Y)
        {
            D3DSURFACE_DESC color{},z{};
            Check(guard.rt[0]->GetDesc(&color),"Gameplay target description");
            Check(guard.depth->GetDesc(&z),"Gameplay depth description");
            // D3D9 requires matching multisample modes. Preserve the engine depth
            // buffer for the subsequent scene draws and leave unsupported modes alone.
            if(color.Width==s.width && color.Height==s.height &&
               z.Width>=s.width && z.Height>=s.height &&
               color.MultiSampleType==D3DMULTISAMPLE_NONE && z.MultiSampleType==D3DMULTISAMPLE_NONE)
            {
                if(!native) s.Targets(guard.rt[0].Get());
                guard.Target(native?s.nativeDisplay->SceneSurface():s.hdrSurface.Get(),guard.depth.Get());
                Check(device->SetViewport(&gameplayViewport),"Set gameplay HDR viewport");
                Check(device->Clear(0,nullptr,D3DCLEAR_TARGET,0,1,0),"Clear gameplay HDR color");
                back=guard.rt[0];
                gameplayOffscreen=true;
                if(!capture.empty())
                    CaptureGameplayTarget(device,native?s.nativeDisplay->SceneSurface():s.hdrSurface.Get(),capture,"world_clear");
            }
        }
        if(!gameplay)
        {
            guard.Target(native?s.nativeDisplay->SceneSurface():prefix?s.bloomPrefix->SceneSurface():s.hdrSurface.Get(),s.depth.Get());
            Check(device->SetViewport(&viewport),"Set viewport");
            Check(device->Clear(0,nullptr,D3DCLEAR_TARGET|D3DCLEAR_ZBUFFER|D3DCLEAR_STENCIL,D3DCOLOR_XRGB(32,40,48),1,0),"Clear scene");
            Check(device->BeginScene(),"Begin scene"); guard.scene=true;
        }
        // Gameplay remains inside the engine's scene. Only the private color
        // target is cleared; the engine owns depth, composition and presentation.
        constexpr float rad=3.14159265358979323846f/180;
        const float yaw=camera.yaw*rad,pitch=std::clamp(camera.pitch,-89.0f,89.0f)*rad;
        D3DXVECTOR3 eye(camera.position[0],camera.position[1],camera.position[2]);
        s.eyeZ=camera.position[2];
        D3DXVECTOR3 dir(std::cos(pitch)*std::cos(yaw),std::cos(pitch)*std::sin(yaw),-std::sin(pitch));
        D3DXVECTOR3 right(std::sin(yaw),-std::cos(yaw),0);
        D3DXVECTOR3 up(std::sin(pitch)*std::cos(yaw),std::sin(pitch)*std::sin(yaw),std::cos(pitch));
        if(camera.gameplayView)
        {
            dir=D3DXVECTOR3(camera.viewAxis[0][0],camera.viewAxis[0][1],camera.viewAxis[0][2]);
            right=D3DXVECTOR3(-camera.viewAxis[1][0],-camera.viewAxis[1][1],-camera.viewAxis[1][2]);
            up=D3DXVECTOR3(camera.viewAxis[2][0],camera.viewAxis[2][1],camera.viewAxis[2][2]);
        }
        D3DXMATRIX view,proj,vp,vpT;
        // MatrixForViewer uses -axis[1], axis[2], axis[0] for the view columns.
        view=D3DXMATRIX(right.x,up.x,dir.x,0, right.y,up.y,dir.y,0, right.z,up.z,dir.z,0,
            -D3DXVec3Dot(&eye,&right),-D3DXVec3Dot(&eye,&up),-D3DXVec3Dot(&eye,&dir),1);
        float fovY=std::clamp(camera.fov,20.0f,120.0f)*rad;
        // CG_CalcFov treats its horizontal setting as a 4:3 reference.
        if(camera.nativeFov) fovY=2.0f*std::atan(0.75f*std::tan(0.5f*fovY));
        if(camera.gameplayView) fovY=2.f*std::atan(camera.tanHalfFovY);
        const float invFov=std::tan(fovY*0.5f)*2.1186731f;
        if(invFov>=s.lodInvFov || s.lodInvFov/invFov>2.4f) s.lodInvFov=invFov;
        if(camera.gameplayView)
            D3DXMatrixPerspectiveLH(&proj,2*camera.nearClip*camera.tanHalfFovX,
                2*camera.nearClip*camera.tanHalfFovY,camera.nearClip,camera.farClip);
        else D3DXMatrixPerspectiveFovLH(&proj,fovY,float(s.width)/s.height,camera.nearClip,camera.farClip);
        D3DXMatrixMultiply(&vp,&view,&proj); D3DXMatrixTranspose(&vpT,&vp);
        st.candidates=st.culled=st.submitted=0;
        st.triangles=st.textureBinds=st.shaderChanges=st.materialChanges=0;
        float seconds=std::chrono::duration<float>(start-s.start).count();
        ComPtr<IDirect3DQuery9> skyQuery;
        if(s.skyPass)
        {
            // The native skybox model is placed at the eye. Its view matrix
            // therefore contains rotation only in this world-coordinate view.
            D3DXMATRIX skyView=view,skyProj=proj,skyVP,skyVPT;
            skyView._41=skyView._42=skyView._43=0;
            // The native scene uses InfinitePerspectiveMatrix. A finite far
            // plane can clip the authored sky model completely.
            skyProj._33=1; skyProj._34=1; skyProj._43=-camera.nearClip; skyProj._44=0;
            D3DXMatrixMultiply(&skyVP,&skyView,&skyProj); D3DXMatrixTranspose(&skyVPT,&skyVP);
            constexpr float deg=3.14159265358979323846f/180.0f;
            const auto &si=s.skyIntensity;
            float c0=std::cos((90.0f-si.angle0)*deg),c1=std::cos((90.0f-si.angle1)*deg);
            float t=std::abs(c1-c0)<=1e-4f?0.0f:std::clamp((dir.z-c0)/(c1-c0),0.0f,1.0f);
            t*=t; s.skyMultiplier.fill((1-t)*si.factor0+t*si.factor1);
            auto *m=s.skyPass;
            Check(device->SetVertexDeclaration(m->decl.Get()),"Sky declaration");
            Check(device->SetVertexShader(m->vs.Get()),"Sky VS"); Check(device->SetPixelShader(m->ps.Get()),"Sky PS");
            T5ApplyWorldState(device,m->state0,m->state1); s.FrameConstants(*m,skyVPT,seconds);
            for(const auto &tex:m->textures) T5BindNativeSampler(device,tex.slot,*tex.image,tex.state);
            Check(device->SetStreamSource(0,s.skyVertices.Get(),0,sizeof(T5::GfxPackedVertex)),"Sky vertices");
            Check(device->SetIndices(s.skyIndices.Get()),"Sky indices");
            if(!capture.empty() && SUCCEEDED(device->CreateQuery(D3DQUERYTYPE_OCCLUSION,skyQuery.GetAddressOf())))
                Check(skyQuery->Issue(D3DISSUE_BEGIN),"Begin sky query");
            Check(device->DrawIndexedPrimitive(D3DPT_TRIANGLELIST,0,0,s.skyVertexCount,0,s.skyTriangleCount),"Draw native sky");
            if(skyQuery) Check(skyQuery->Issue(D3DISSUE_END),"End sky query");
            if(!capture.empty() && !native && !prefix && std::getenv("JSG_T5_SKY_PROBE"))
            {
                Check(device->EndScene(),"End sky probe scene"); guard.scene=false;
                CaptureSkySamples(device,s.hdrSurface.Get(),capture,s.skyMultiplier);
                auto texturePath=capture; texturePath+=L".sky_texture.csv";
                std::error_code ec; fs::remove(texturePath,ec);
                for(const auto &tex:m->textures)
                    CaptureSkyTexture(device,*tex.image,capture,tex.slot,tex.state);
                Check(device->BeginScene(),"Resume world scene"); guard.scene=true;
            }
            // The background is composited first. World depth starts clean.
            if(!gameplay)
                Check(device->Clear(0,nullptr,D3DCLEAR_ZBUFFER|D3DCLEAR_STENCIL,0,1,0),"Clear sky depth");
        }
        Check(device->SetIndices(s.indices.Get()),"Set world indices");
        Material *last=nullptr;
        IDirect3DVertexShader9 *lastVs=nullptr;
        IDirect3DPixelShader9 *lastPs=nullptr;
        std::array<const T5NativeImage*,16> bound{};
        std::array<unsigned,16> states{};
        phase=Clock::now();
        std::vector<unsigned> visible;
        visible.reserve(s.order.size());
        for(size_t j=0;j<s.order.size();++j)
        {
            if(s.modelProbe>=0 && (s.modelProbeMode==1 || s.modelProbeMode>=5)) break;
            unsigned i=s.order[reverse?s.order.size()-1-j:j];
            const auto &surface=s.surfaces[i]; const auto &n=*surface.native; auto *m=surface.material;
            if(pairMode && (pairMode==1 ? i!=s.pair[0] && i!=s.pair[1] : i!=s.pair[pairMode-2])) continue;
            if(opaqueOnly && !(m->state0&0x800u)) continue;
            ++st.candidates;
            if(frustum && !Visible(n.bounds,vp)) { ++st.culled; continue; }
            visible.push_back(i);
        }
        st.visibilityMs=Ms(phase);
        std::ofstream bindings;
        if(!capture.empty())
        {
            fs::create_directories(capture.parent_path());
            auto path=capture; path+=L".bindings.csv"; bindings.open(path);
            bindings << "surface,custom_flags,lightmap_index,probe_index,slot,image,gpu_texture,previous_gpu_texture\n";
        }
        phase=Clock::now();
        for(unsigned i:visible)
        {
            const auto &surface=s.surfaces[i]; const auto &n=*surface.native; auto *m=surface.material;
            if(m!=last)
            {
                Check(device->SetVertexDeclaration(m->decl.Get()),"Set declaration");
                Check(device->SetVertexShader(m->vs.Get()),"Set VS"); Check(device->SetPixelShader(m->ps.Get()),"Set PS");
                T5ApplyWorldState(device,m->state0,m->state1); s.FrameConstants(*m,vpT,seconds);
                if(m->vs.Get()!=lastVs || m->ps.Get()!=lastPs)
                { ++st.shaderChanges; lastVs=m->vs.Get(); lastPs=m->ps.Get(); }
                ++st.materialChanges; last=m;
                for(const auto &t:m->textures)
                {
                    Need(t.slot<12,"Material sampler overlaps world slots");
                    if(bound[t.slot]!=t.image || states[t.slot]!=t.state)
                    { T5BindNativeSampler(device,t.slot,*t.image,t.state); bound[t.slot]=t.image; states[t.slot]=t.state; ++st.textureBinds; }
                }
            }
            for(const auto &t:surface.worldTextures) if(t.image && (bound[t.slot]!=t.image || states[t.slot]!=t.state))
            {
                if(bindings.is_open())
                    bindings << i << ',' << m->custom << ',' << unsigned((unsigned char)n.lightmapIndex) << ','
                             << unsigned((unsigned char)n.reflectionProbeIndex) << ',' << t.slot << ','
                             << '"' << static_cast<const T5::GfxImage*>(t.image->owner.nativeObject)->name << '"' << ',' << t.image->texture.Get() << ','
                             << (bound[t.slot]?bound[t.slot]->texture.Get():nullptr) << '\n';
                T5BindNativeSampler(device,t.slot,*t.image,t.state); bound[t.slot]=t.image; states[t.slot]=t.state; ++st.textureBinds;
            }
            const auto &t=n.tris;
            Check(device->SetStreamSource(0,s.vertices.Get(),UINT(t.firstVertex)*sizeof(T5::GfxWorldVertex),sizeof(T5::GfxWorldVertex)),"Set world stream");
            if(m->stride) Check(device->SetStreamSource(1,s.layers.Get(),t.vertexLayerData,m->stride),"Set layer stream");
            Check(device->DrawIndexedPrimitive(D3DPT_TRIANGLELIST,0,0,t.vertexCount,t.baseIndex,t.triCount),"Draw world surface");
            ++st.submitted; st.triangles+=t.triCount;
        }
        // Inline brush geometry uses the same native world streams and materials.
        // Snapshot transforms are applied independently of the world placement.
        const auto *brushWorld=s.worldView.As<T5::GfxWorld>();
        std::ofstream brushLog;
        if(!capture.empty())
        {
            auto path=capture; path+=L".brushes.csv"; brushLog.open(path);
            brushLog<<"entity,model,first_surface,surface_count,submitted,origin_x,origin_y,origin_z\n";
        }
        if(brushWorld && brushWorld->models && brushWorld->modelCount>0)
        for(const auto &brush:s.dynamicBrushes)
        {
            if(!brush.model || brush.model>=unsigned(brushWorld->modelCount)) continue;
            const auto &b=brushWorld->models[brush.model];
            if(uint64_t(b.startSurfIndex)+b.surfaceCount>s.surfaces.size()) continue;
            D3DXMATRIX world,worldT,worldVp,worldVpT;
            D3DXMatrixIdentity(&world);
            for(unsigned r=0;r<3;++r) for(unsigned c=0;c<3;++c) world.m[r][c]=brush.axis[r][c];
            for(unsigned c=0;c<3;++c) world.m[3][c]=brush.origin[c];
            D3DXMatrixTranspose(&worldT,&world);
            D3DXMatrixMultiply(&worldVp,&world,&vp); D3DXMatrixTranspose(&worldVpT,&worldVp);
            unsigned submitted=0;
            for(unsigned n=0;n<b.surfaceCount;++n)
            {
                const auto &surface=s.surfaces[b.startSurfIndex+n];
                if(!surface.native || !surface.material) continue;
                const auto &t=surface.native->tris; auto *m=surface.material;
                Check(device->SetVertexDeclaration(m->decl.Get()),"Brush declaration");
                Check(device->SetVertexShader(m->vs.Get()),"Brush VS");
                Check(device->SetPixelShader(m->ps.Get()),"Brush PS");
                T5ApplyWorldState(device,m->state0,m->state1);
                s.FrameConstants(*m,vpT,seconds,&worldT,&worldVpT);
                for(const auto &tex:m->textures) T5BindNativeSampler(device,tex.slot,*tex.image,tex.state);
                for(const auto &tex:surface.worldTextures) if(tex.image)
                    T5BindNativeSampler(device,tex.slot,*tex.image,tex.state);
                Check(device->SetStreamSource(0,s.vertices.Get(),UINT(t.firstVertex)*sizeof(T5::GfxWorldVertex),sizeof(T5::GfxWorldVertex)),"Brush stream");
                if(m->stride) Check(device->SetStreamSource(1,s.layers.Get(),t.vertexLayerData,m->stride),"Brush layer stream");
                Check(device->SetIndices(s.indices.Get()),"Brush indices");
                Check(device->DrawIndexedPrimitive(D3DPT_TRIANGLELIST,0,0,t.vertexCount,t.baseIndex,t.triCount),"Draw inline brush");
                ++submitted; st.triangles+=t.triCount;
            }
            if(brushLog) brushLog<<brush.entity<<','<<brush.model<<','<<b.startSurfIndex<<','<<b.surfaceCount<<','
                <<submitted<<','<<brush.origin[0]<<','<<brush.origin[1]<<','<<brush.origin[2]<<'\n';
        }
        std::ofstream modelBindings,modelMaterials,modelLightingLog,modelArguments,lodLog;
        std::set<const T5::Material*> loggedMaterials;
        if(!capture.empty())
        {
            auto path=capture; path+=L".models.csv"; modelBindings.open(path);
            modelBindings << "model,x,y,z,scale,axis00,axis01,axis02,axis10,axis11,axis12,axis20,axis21,axis22,surfaces\n";
            auto materialPath=capture; materialPath+=L".model_materials.csv"; modelMaterials.open(materialPath);
            modelMaterials << "model,mesh,material,techset,vs,ps,state0,state1,custom,primitive_args,object_args,stable_args,slot,image,gpu_texture\n";
            auto lightPath=capture; lightPath+=L".model_lighting.csv"; modelLightingLog.open(lightPath);
            modelLightingLog << "instance,model,bank,entry,lighting_texture,probe_index,probe_texture,coord_x,coord_y,coord_z,scale_x,scale_y,scale_z\n";
            auto argPath=capture; argPath+=L".model_arguments.csv"; modelArguments.open(argPath);
            modelArguments << "material,group,argument_type,destination,source,first_row,row_count\n";
            auto lodPath=capture; lodPath+=L".lod.csv"; lodLog.open(lodPath);
            lodLog << "instance,model,base_distance,adjusted_distance,selected_lod,forced_lod0,meshes,triangles\n";
        }
        st.visibleModels=st.modelSurfaces=0;
        int overlapSecond=-1;
        if(s.modelProbe>=0 && s.modelProbeMode>=5)
        {
            const T5::XModel *model=nullptr;
            for(const auto &instance:s.modelInstances)
                if(instance.index==unsigned(s.modelProbe)) { model=instance.draw->model; break; }
            if(model) for(const auto &instance:s.modelInstances)
                if(instance.index>unsigned(s.modelProbe) && instance.draw->model==model)
                { overlapSecond=int(instance.index); break; }
        }
        std::ofstream depthProbe;
        if(!capture.empty() && s.modelProbe>=0)
        {
            auto path=capture; path+=L".model_depth.csv"; depthProbe.open(path);
            depthProbe << "instance,mode,mesh,lighting_entry,lighting_texture,depth_enable,depth_write,depth_func,passed_samples\n";
        }
        for(size_t k=0;k<s.modelInstances.size();++k)
        {
            const bool reverseModels=reverse || s.modelProbeMode==6;
            const auto &instance=s.modelInstances[reverseModels?s.modelInstances.size()-1-k:k];
            if(s.modelProbe>=0 && ((unsigned(s.modelProbe)!=instance.index && int(instance.index)!=overlapSecond) || s.modelProbeMode==4)) continue;
            float bounds[2][3];
            std::copy_n(instance.bounds->mins,3,bounds[0]); std::copy_n(instance.bounds->maxs,3,bounds[1]);
            if(s.modelProbe<0 && frustum && !Visible(bounds,vp)) continue;
            const auto &p=instance.draw->placement;
            float baseDist=0,adjustedDist=0;
            const int lod=RigidLod(instance,camera,s.lodInvFov,s.forceLod0,baseDist,adjustedDist);
            const ModelResource *resource=lod>=0?instance.lods[unsigned(lod)]:nullptr;
            if(lodLog.is_open())
            {
                uint64_t triangles=0;
                if(resource) for(const auto &mesh:resource->meshes) triangles+=mesh.triangleCount;
                lodLog<<instance.index<<','<<std::quoted(instance.draw->model->name)<<','<<baseDist<<','<<adjustedDist<<','
                    <<lod<<','<<s.forceLod0<<','<<(resource?resource->meshes.size():0)<<','<<triangles<<'\n';
            }
            if(!resource || resource->meshes.empty()) continue;
            ++st.visibleModels;
            if(modelLightingLog.is_open())
            {
                modelLightingLog << instance.index << ',' << std::quoted(instance.draw->model->name) << ','
                    << instance.lighting.bank << ',' << instance.lighting.entry << ',' << instance.lighting.texture << ','
                    << unsigned((unsigned char)instance.draw->reflectionProbeIndex) << ','
                    << (instance.probe?instance.probe->texture.Get():nullptr);
                for(unsigned j=0;j<3;++j) modelLightingLog << ',' << instance.lighting.coordinates[j];
                for(unsigned j=0;j<3;++j) modelLightingLog << ',' << instance.lighting.lookupScale[j];
                modelLightingLog << '\n';
            }
            if(modelBindings.is_open())
            {
                modelBindings << '"' << instance.draw->model->name << '"' << ',' << p.origin[0] << ',' << p.origin[1] << ',' << p.origin[2] << ',' << p.scale;
                for(auto &axis:p.axis) for(float x:axis) modelBindings << ',' << x;
                modelBindings << ',' << resource->meshes.size() << '\n';
            }
            D3DXMATRIX world,worldT,worldVp,worldVpT;
            D3DXMatrixIdentity(&world);
            for(unsigned r=0;r<3;++r) for(unsigned c=0;c<3;++c) world.m[r][c]=p.axis[r][c]*p.scale;
            for(unsigned c=0;c<3;++c) world.m[3][c]=p.origin[c];
            if(s.modelProbe>=0 && (s.modelProbeMode==2 || s.modelProbeMode==3 || s.modelProbeMode>=5))
            {
                const float distance=s.modelProbeMode>=5?(int(instance.index)==overlapSecond?256.0f:128.0f):
                                     (s.modelProbeMode==2?64.0f:512.0f);
                for(unsigned c=0;c<3;++c)
                    world.m[3][c]+=camera.position[c]+dir[c]*distance-0.5f*(bounds[0][c]+bounds[1][c]);
            }
            D3DXMatrixTranspose(&worldT,&world); D3DXMatrixMultiply(&worldVp,&world,&vp); D3DXMatrixTranspose(&worldVpT,&worldVp);
            unsigned meshIndex=0;
            for(const auto &mesh:resource->meshes)
            {
                auto *m=mesh.material;
                if(modelMaterials.is_open())
                {
                    const auto *native=m->native;
                    const auto &pass=native->techniqueSet->techniques[T5::TECHNIQUE_LIT]->passArray[0];
                    if(loggedMaterials.insert(native).second)
                    {
                        const unsigned n=unsigned(pass.perPrimArgCount)+pass.perObjArgCount+pass.stableArgCount;
                        for(unsigned j=0;j<n;++j)
                        {
                            const auto &arg=pass.args[j];
                            const char *group=j<pass.perPrimArgCount?"primitive":
                                j<unsigned(pass.perPrimArgCount)+pass.perObjArgCount?"object":"stable";
                            modelArguments << std::quoted(native->info.name) << ',' << group << ',' << arg.type << ',' << arg.dest << ',';
                            if(arg.type==T5::MTL_ARG_CODE_VERTEX_CONST || arg.type==T5::MTL_ARG_CODE_PIXEL_CONST)
                                modelArguments << arg.u.codeConst.index << ',' << unsigned(arg.u.codeConst.firstRow) << ',' << unsigned(arg.u.codeConst.rowCount);
                            else if(arg.type==T5::MTL_ARG_CODE_PIXEL_SAMPLER) modelArguments << arg.u.codeSampler << ",,";
                            else if(arg.type==T5::MTL_ARG_MATERIAL_VERTEX_CONST || arg.type==T5::MTL_ARG_MATERIAL_PIXEL_CONST ||
                                    arg.type==T5::MTL_ARG_MATERIAL_PIXEL_SAMPLER) modelArguments << arg.u.nameHash << ",,";
                            else modelArguments << ",,";
                            modelArguments << '\n';
                        }
                    }
                    auto row=[&](int slot,const char *name,const void *texture) {
                        modelMaterials << std::quoted(instance.draw->model->name) << ',' << meshIndex << ','
                            << std::quoted(native->info.name) << ',' << std::quoted(native->techniqueSet->name) << ','
                            << std::quoted(pass.vertexShader->name) << ',' << std::quoted(pass.pixelShader->name) << ','
                            << m->state0 << ',' << m->state1 << ',' << m->custom << ','
                            << unsigned(pass.perPrimArgCount) << ',' << unsigned(pass.perObjArgCount) << ','
                            << unsigned(pass.stableArgCount) << ',' << slot << ',' << std::quoted(name) << ',' << texture << '\n';
                    };
                    if(m->textures.empty()) row(-1,"",nullptr);
                    for(const auto &tex:m->textures)
                    {
                        auto image=tex.image->owner.As<T5::GfxImage>();
                        row(int(tex.slot),image?image->name:"",tex.image->texture.Get());
                    }
                }
                Check(device->SetVertexDeclaration(m->decl.Get()),"Model declaration");
                Check(device->SetVertexShader(m->vs.Get()),"Model VS"); Check(device->SetPixelShader(m->ps.Get()),"Model PS");
                T5ApplyWorldState(device,m->state0,m->state1);
                s.FrameConstants(*m,vpT,seconds,&worldT,&worldVpT,&instance.lighting);
                for(const auto &tex:m->textures) T5BindNativeSampler(device,tex.slot,*tex.image,tex.state);
                const unsigned slot=unsigned(m->modelLightingSlot);
                Need(slot<16 && instance.lighting.texture,"Missing model-lighting binding");
                Check(device->SetTexture(slot,instance.lighting.texture),"Model-lighting volume");
                auto sampler=[&](D3DSAMPLERSTATETYPE key,DWORD value) {
                    Check(device->SetSamplerState(slot,key,value),"Model-lighting sampler");
                };
                sampler(D3DSAMP_ADDRESSU,D3DTADDRESS_CLAMP); sampler(D3DSAMP_ADDRESSV,D3DTADDRESS_CLAMP);
                sampler(D3DSAMP_ADDRESSW,D3DTADDRESS_CLAMP); sampler(D3DSAMP_MINFILTER,D3DTEXF_LINEAR);
                sampler(D3DSAMP_MAGFILTER,D3DTEXF_LINEAR); sampler(D3DSAMP_MIPFILTER,D3DTEXF_NONE);
                sampler(D3DSAMP_SRGBTEXTURE,FALSE);
                if(m->custom&1)
                {
                    Need(instance.probe!=nullptr,"Missing model reflection binding");
                    T5BindNativeSampler(device,15,*instance.probe,0x72);
                }
                Check(device->SetStreamSource(0,mesh.vertices.Get(),0,sizeof(T5::GfxPackedVertex)),"Model vertices");
                Check(device->SetIndices(mesh.indices.Get()),"Model indices");
                ComPtr<IDirect3DQuery9> query;
                if(depthProbe.is_open() && SUCCEEDED(device->CreateQuery(D3DQUERYTYPE_OCCLUSION,query.GetAddressOf())))
                    Check(query->Issue(D3DISSUE_BEGIN),"Begin model depth query");
                Check(device->DrawIndexedPrimitive(D3DPT_TRIANGLELIST,0,0,mesh.vertexCount,0,mesh.triangleCount),"Draw rigid model");
                if(query)
                {
                    Check(query->Issue(D3DISSUE_END),"End model depth query");
                    DWORD samples=0,z=0,write=0,func=0;
                    HRESULT hr=S_FALSE;
                    for(unsigned attempt=0;attempt<2000 && hr==S_FALSE;++attempt)
                    { hr=query->GetData(&samples,sizeof(samples),D3DGETDATA_FLUSH); if(hr==S_FALSE) Sleep(1); }
                    device->GetRenderState(D3DRS_ZENABLE,&z); device->GetRenderState(D3DRS_ZWRITEENABLE,&write);
                    device->GetRenderState(D3DRS_ZFUNC,&func);
                    depthProbe << instance.index << ',' << s.modelProbeMode << ',' << meshIndex << ',' << instance.lighting.entry
                        << ',' << instance.lighting.texture << ',' << z << ',' << write << ',' << func << ',';
                    if(hr==S_OK) depthProbe << samples; else depthProbe << "unavailable";
                    depthProbe << '\n';
                }
                ++st.modelSurfaces; ++meshIndex;
            }
        }
        st.submissionMs=Ms(phase);
        if(!gameplay) { Check(device->EndScene(),"End world scene"); guard.scene=false; }
        phase=Clock::now();
        if(gameplayOffscreen && !capture.empty())
            CaptureGameplayTarget(device,native?s.nativeDisplay->SceneSurface():s.hdrSurface.Get(),capture,"world_hdr");
        if(prefix) Need(s.bloomPrefix->Draw(capture,s.exposure),"Native bloom prefix failed");
        bool displayApplied=false;
        if(native && (!gameplay || gameplayOffscreen))
        {
            displayApplied=s.nativeDisplay->Draw(back.Get(),s.frameState,capture,gameplay);
            if(!gameplay) Need(displayApplied,"Native display failed");
        }
        if((!gameplay && !native) || (gameplayOffscreen && !displayApplied))
        {
        guard.Target(back.Get(),nullptr); Check(device->SetViewport(&viewport),"Display viewport");
        if(!gameplay) { Check(device->BeginScene(),"Begin display"); guard.scene=true; }
        auto rs=[&](D3DRENDERSTATETYPE key,DWORD value){Check(device->SetRenderState(key,value),"Display state");};
        rs(D3DRS_ZENABLE,FALSE); rs(D3DRS_ZWRITEENABLE,FALSE); rs(D3DRS_ALPHATESTENABLE,FALSE);
        rs(D3DRS_ALPHABLENDENABLE,FALSE); rs(D3DRS_STENCILENABLE,FALSE); rs(D3DRS_SCISSORTESTENABLE,FALSE);
        rs(D3DRS_CULLMODE,D3DCULL_NONE); rs(D3DRS_FILLMODE,D3DFILL_SOLID); rs(D3DRS_COLORWRITEENABLE,15);
        rs(D3DRS_SRGBWRITEENABLE,FALSE); rs(D3DRS_FOGENABLE,FALSE); rs(D3DRS_LIGHTING,FALSE);
        Check(device->SetVertexShader(nullptr),"Display VS"); Check(device->SetFVF(D3DFVF_XYZRHW|D3DFVF_TEX1),"Display FVF");
        Check(device->SetPixelShader(s.displayShader.Get()),"Display PS");
        Check(device->SetTexture(0,native && gameplay?s.nativeDisplay->SceneTexture():
              prefix?static_cast<IDirect3DBaseTexture9*>(s.bloomPrefix->Scene()):s.hdr.Get()),"Display texture");
        for(auto pair: {std::pair{D3DSAMP_MINFILTER,DWORD(D3DTEXF_LINEAR)}, {D3DSAMP_MAGFILTER,DWORD(D3DTEXF_LINEAR)},
                        {D3DSAMP_MIPFILTER,DWORD(D3DTEXF_NONE)}, {D3DSAMP_ADDRESSU,DWORD(D3DTADDRESS_CLAMP)},
                        {D3DSAMP_ADDRESSV,DWORD(D3DTADDRESS_CLAMP)}, {D3DSAMP_SRGBTEXTURE,DWORD(FALSE)}})
            Check(device->SetSamplerState(0,pair.first,pair.second),"Display sampler");
        float x=float(s.width)-0.5f,y=float(s.height)-0.5f;
        DisplayVertex quad[]={{-0.5f,-0.5f,0,1,0,0},{x,-0.5f,0,1,1,0},{-0.5f,y,0,1,0,1},{x,y,0,1,1,1}};
        Check(device->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP,2,quad,sizeof(DisplayVertex)),"Display quad");
        if(!gameplay) { Check(device->EndScene(),"End display"); guard.scene=false; }
        }
        if(gameplayOffscreen && !capture.empty())
            CaptureGameplayTarget(device,back.Get(),capture,"world_display");
        s.EndGpu(gpuTimer);
        st.displayMs=Ms(phase);
        phase=Clock::now();
        if(!gameplay && !capture.empty())
        {
            fs::create_directories(capture.parent_path());
            Check(D3DXSaveSurfaceToFileW(capture.c_str(),D3DXIFF_PNG,back.Get(),nullptr,nullptr),"Capture framebuffer");
            try { if(!prefix && !native) CaptureHdrSamples(device,s.hdrSurface.Get(),back.Get(),capture); }
            catch(const std::exception &e) { OutputDebugStringA(e.what()); }
            if(skyQuery)
            {
                DWORD pixels=0; HRESULT result=skyQuery->GetData(&pixels,sizeof(pixels),D3DGETDATA_FLUSH);
                auto path=capture; path+=L".sky_query.txt";
                std::ofstream(path) << "query_hresult=" << uint32_t(result) << " samples=" << (result==S_OK?std::to_string(pixels):"unavailable") << '\n';
            }
        }
        st.captureMs=Ms(phase);
        phase=Clock::now();
        if(!guard.Restore()) { error="D3D state restoration failed"; return false; }
        st.stateRestoreMs=Ms(phase);
        st.frameMs=Ms(start); return true;
    }
    catch(const std::exception &e) { error=e.what(); return false; }
}
