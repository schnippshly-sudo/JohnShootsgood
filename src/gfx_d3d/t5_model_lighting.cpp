#define NOMINMAX
#include "t5_model_lighting.h"
#include "t5_spatial_query.h"
#include "database/db_t5_oat_provider.h"
#define XBlock T5OatZoneBlock
#include <Game/T5/T5.h>
#undef XBlock
#include <wrl/client.h>
#include <d3dx9.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <filesystem>
#include <fstream>
#include <chrono>
#include <vector>

namespace
{
    using Clock=std::chrono::steady_clock;
    double Elapsed(Clock::time_point t) { return std::chrono::duration<double,std::milli>(Clock::now()-t).count(); }
    using Microsoft::WRL::ComPtr;
    constexpr unsigned entriesPerVolume=4096;
    using Rgb=std::array<float,3>;
    using Colors=std::array<Rgb,56>;

    bool Accessible(const void *p,size_t size)
    {
        if(!p || !size) return false;
        auto pos=reinterpret_cast<uintptr_t>(p);
        if(size>UINTPTR_MAX-pos) return false;
        const auto end=pos+size;
        while(pos<end)
        {
            MEMORY_BASIC_INFORMATION info{};
            if(!VirtualQuery(reinterpret_cast<void*>(pos),&info,sizeof(info)) || info.State!=MEM_COMMIT ||
               (info.Protect&(PAGE_NOACCESS|PAGE_GUARD))) return false;
            auto next=reinterpret_cast<uintptr_t>(info.BaseAddress)+info.RegionSize;
            if(next<=pos) return false;
            pos=next;
        }
        return true;
    }

    uint16_t Word(const unsigned char *p)
    {
        uint16_t v; std::memcpy(&v,p,sizeof(v)); return v;
    }
    uint32_t Dword(const unsigned char *p)
    {
        uint32_t v; std::memcpy(&v,p,sizeof(v)); return v;
    }

    // Decode a single cell of the native row-run representation. The index
    // stream advances by the run's column count times its vertical extent.
    const T5::GfxLightGridEntry *GridEntry(const T5::GfxLightGrid &g,
        unsigned row,unsigned col,unsigned z)
    {
        if(row<g.mins[g.rowAxis] || row>g.maxs[g.rowAxis]) return nullptr;
        const unsigned start=g.rowDataStart[row-g.mins[g.rowAxis]];
        if(start==0xffff || size_t(start)*4+12>g.rawRowDataSize) return nullptr;
        const auto *bytes=reinterpret_cast<const unsigned char*>(g.rawRowData);
        const size_t offset=size_t(start)*4;
        const unsigned colStart=Word(bytes+offset),colCount=Word(bytes+offset+2);
        const unsigned zStart=Word(bytes+offset+4),zCount=Word(bytes+offset+6);
        size_t entry=Dword(bytes+offset+8),cursor=offset+12;
        if(col<colStart || col-colStart>=colCount || z<zStart || z-zStart>=zCount) return nullptr;
        unsigned localCol=col-colStart;
        while(cursor+2<=g.rawRowDataSize)
        {
            const unsigned run=bytes[cursor],height=bytes[cursor+1];
            if(!run) return nullptr;
            const size_t length=height?size_t(3+(zCount>255)):2;
            if(length>g.rawRowDataSize-cursor) return nullptr;
            if(localCol<run)
            {
                if(!height) return nullptr;
                const unsigned firstZ=bytes[cursor+2]+(zCount>255?unsigned(bytes[cursor+3])<<8:0);
                const unsigned localZ=z-zStart;
                if(localZ<firstZ || localZ-firstZ>=height) return nullptr;
                entry+=size_t(localCol)*height+(localZ-firstZ);
                return entry<g.entryCount?g.entries+entry:nullptr;
            }
            localCol-=run;
            entry+=size_t(run)*height;
            if(entry>g.entryCount) return nullptr;
            cursor+=length;
        }
        return nullptr;
    }

    void UpdateDefaultGrid(const T5::GfxLightGrid &g,unsigned row,unsigned col,unsigned z,unsigned &fallback)
    {
        if(row<g.mins[g.rowAxis] || row>g.maxs[g.rowAxis]) return;
        const unsigned start=g.rowDataStart[row-g.mins[g.rowAxis]];
        if(start==0xffff || size_t(start)*4+12>g.rawRowDataSize) return;
        const auto *bytes=reinterpret_cast<const unsigned char*>(g.rawRowData);
        size_t cursor=size_t(start)*4;
        const unsigned colStart=Word(bytes+cursor),colCount=Word(bytes+cursor+2);
        const unsigned zStart=Word(bytes+cursor+4),zCount=Word(bytes+cursor+6);
        if(z<zStart) { fallback=0; return; }
        if(z-zStart>=zCount || col+1<colStart || col>=colStart+colCount) return;
        unsigned local=col<colStart?0:col-colStart;
        cursor+=12;
        while(cursor+2<=g.rawRowDataSize)
        {
            const unsigned run=bytes[cursor],height=bytes[cursor+1];
            if(!run) return;
            if(local<run)
            {
                if(height)
                {
                    if(cursor+3+(zCount>255)>g.rawRowDataSize) return;
                    const unsigned first=bytes[cursor+2]+(zCount>255?unsigned(bytes[cursor+3])<<8:0);
                    if(z-zStart<first) fallback=0;
                }
                else if(cursor+5+(zCount>255)<=g.rawRowDataSize)
                {
                    const unsigned nextHeight=bytes[cursor+3];
                    const unsigned first=bytes[cursor+4]+(zCount>255?unsigned(bytes[cursor+5])<<8:0);
                    if(nextHeight && z-zStart<first+nextHeight) fallback=0;
                }
                return;
            }
            local-=run;
            cursor+=height?size_t(3+(zCount>255)):2;
        }
    }

    void Accumulate(Colors &out,const T5::GfxCompressedLightGridColors &packed,float weight)
    {
        constexpr float scale=31.875f/(4095.0f*4095.0f);
        for(unsigned i=0;i<out.size();++i)
        {
            const auto *p=reinterpret_cast<const unsigned char*>(packed.rgb[i]);
            const unsigned bits=unsigned(p[0])|(unsigned(p[1])<<8)|(unsigned(p[2])<<16);
            const float y=float((bits>>12)&4095),u=float((bits>>6)&63),v=float(bits&63);
            const float luminance=y*y*scale*weight;
            out[i][0]+=u*(4.0f/63.0f)*luminance;
            out[i][1]+=(63.0f-u-v)*(2.0f/63.0f)*luminance;
            out[i][2]+=v*(4.0f/63.0f)*luminance;
        }
    }

    uint32_t Encode(const Rgb &rgb,unsigned alpha)
    {
        auto channel=[](float x) {
            return unsigned(std::sqrt(std::clamp(x/31.875f,0.0f,1.0f))*255.0f);
        };
        return (alpha<<24)|(channel(rgb[0])<<16)|(channel(rgb[1])<<8)|channel(rgb[2]);
    }

    struct Sample
    {
        std::array<uint16_t,8> color{};
        std::array<float,8> weight{};
        unsigned count=0,primary=0;
        float primaryWeight=0;
        std::array<T5GridCorner,8> corners{};
        const char *error=nullptr;
    };

    // Independent double-precision reconstruction for the readback audit.
    std::array<uint32_t,64> ReferenceBlock(const T5::GfxLightGrid &grid,const Sample &sample,uint32_t ground)
    {
        double rgb[56][3]{},mean[3]{};
        for(unsigned n=0;n<sample.count;++n)
            for(unsigned j=0;j<56;++j)
            {
                const auto *v=reinterpret_cast<const unsigned char*>(grid.colors[sample.color[n]].rgb[j]);
                const unsigned packed=unsigned(v[0])+256u*v[1]+65536u*v[2];
                const double y=double(packed/4096),u=double((packed/64)%64),w=double(packed%64);
                const double l=y*y*31.875/(4095.0*4095.0)*sample.weight[n];
                rgb[j][0]+=l*4*u/63; rgb[j][1]+=l*2*(63-u-w)/63; rgb[j][2]+=l*4*w/63;
            }
        for(unsigned j=0;j<56;++j) for(unsigned c=0;c<3;++c) mean[c]+=rgb[j][c]/56;
        std::array<uint32_t,64> out{};
        const unsigned alpha=unsigned(std::clamp(sample.primaryWeight,0.0f,1.0f)*255.0f);
        unsigned direction=0;
        for(unsigned i=0;i<64;++i)
        {
            if(ground) { out[i]=ground; continue; }
            const unsigned x=i%4,y=(i/4)%4,z=i/16;
            const bool interior=x>=1 && x<=2 && y>=1 && y<=2 && z>=1 && z<=2;
            const double *p=interior?mean:rgb[direction++];
            uint32_t pixel=alpha<<24;
            for(unsigned c=0;c<3;++c)
                pixel|=unsigned(std::sqrt(std::clamp(p[c]/31.875,0.0,1.0))*255.0)<<(16-8*c);
            out[i]=pixel;
        }
        return out;
    }

    bool Influences(const T5::ComPrimaryLight &light,const float *p)
    {
        const unsigned type=static_cast<unsigned char>(light.type);
        if(type==0) return false;
        if(type==1) return true;
        if(type!=2 && type!=3) return false;
        float d[3],d2=0,dot=0;
        for(int i=0;i<3;++i) { d[i]=light.origin[i]-p[i]; d2+=d[i]*d[i]; dot+=d[i]*light.dir[i]; }
        const float radius=type==2?light.radius/light.cosHalfFovOuter:light.radius;
        if(d2>=radius*radius) return false;
        if(type==3 || -light.cosHalfFovOuter>=light.rotationLimit) return true;
        float cone=light.cosHalfFovOuter;
        if(light.rotationLimit!=1)
        {
            cone=cone*light.rotationLimit-std::sqrt(std::max(0.0f,1-cone*cone)*
                std::max(0.0f,1-light.rotationLimit*light.rotationLimit));
            if(cone<=0) return cone*light.radius>=dot;
        }
        return dot>0 && cone*cone*d2<=dot*dot;
    }

    Sample SampleGrid(const T5::GfxLightGrid &g,const T5::GfxStaticModelInst &inst,
                      const T5::GfxStaticModelDrawInst &draw,const T5::ComWorld &com,
                      const T5SpatialQuery &spatial,T5ModelLighting::Timings &timings)
    {
        Sample s;
        const auto *p=inst.lightingOrigin;
        unsigned base[3]{};
        float fraction[3]{};
        for(unsigned a=0;a<3;++a)
        {
            if(!std::isfinite(p[a]) || p[a]<-131072.0f || p[a]>=131072.0f)
            { s.error="lighting origin outside grid coordinate range"; return s; }
            const float grid=(p[a]+131072.0f)/(a==2?64.0f:32.0f);
            base[a]=unsigned(std::floor(grid)); fraction[a]=grid-float(base[a]);
        }
        const T5::GfxLightGridEntry *corners[8]{};
        float weights[8]{};
        float best=0;
        unsigned selected=0;
        bool honorVisibility=false;
        for(unsigned i=0;i<8;++i)
        {
            const unsigned r=(i>>2)&1,c=(i>>1)&1,z=i&1;
            const float w=(r?fraction[g.rowAxis]:1-fraction[g.rowAxis])*
                          (c?fraction[g.colAxis]:1-fraction[g.colAxis])*
                          (z?fraction[2]:1-fraction[2]);
            auto &diag=s.corners[i];
            diag.weight=w;
            for(unsigned a=0;a<3;++a) diag.position[a]=float(base[a])*(a==2?64.0f:32.0f)-131072.0f;
            diag.position[g.rowAxis]+=r*32.0f; diag.position[g.colAxis]+=c*32.0f; diag.position[2]+=z*64.0f;
            if(w<0.001f) continue;
            const auto *e=GridEntry(g,base[g.rowAxis]+r,base[g.colAxis]+c,base[2]+z);
            if(!e) continue;
            if(e->colorsIndex>=g.colorCount)
            { s.error="light-grid color index out of range"; return s; }
            diag.populated=true; diag.color=e->colorsIndex; diag.primary=(unsigned char)e->primaryLightIndex;
            float end[3],direction[3],length=0;
            for(int a=0;a<3;++a) { direction[a]=p[a]-diag.position[a]; length+=direction[a]*direction[a]; }
            length=std::sqrt(length);
            for(int a=0;a<3;++a) end[a]=diag.position[a]+(length>0?0.01f*direction[a]/length:0);
            const auto trace=spatial.Sight(p,end,8193);
            ++timings.traces;
            if(!trace.valid) { s.error="invalid native sight query"; return s; }
            diag.traced=true; diag.visible=!trace.hit; diag.fraction=trace.fraction;
            diag.hitKind=unsigned(trace.kind); diag.hitIndex=trace.index;
            if(!diag.visible && honorVisibility) continue;
            if(diag.visible && !honorVisibility)
            {
                honorVisibility=true; best=w; selected=diag.primary;
                for(unsigned j=0;j<i;++j) { corners[j]=nullptr; s.corners[j].retained=false; }
                corners[i]=e; weights[i]=w; diag.retained=true;
                continue;
            }
            corners[i]=e; weights[i]=w;
            diag.retained=true;
            const unsigned candidate=(unsigned char)e->primaryLightIndex;
            if(!selected || (candidate && (selected==255 || (candidate!=255 && w>best))))
            { selected=candidate; best=w; }
        }
        if(selected==255) selected=g.sunPrimaryLightIndex;
        else if(g.hasLightRegions && selected!=g.sunPrimaryLightIndex)
            selected=(unsigned char)draw.primaryLightIndex;
        if(selected>=com.primaryLightCount)
        { s.error="primary-light index out of range"; return s; }
        float total=0,visible=0,occluded=0;
        for(unsigned i=0;i<8;++i) if(corners[i])
        {
            const auto &e=*corners[i]; const float w=weights[i];
            const unsigned light=(unsigned char)e.primaryLightIndex;
            if(light==selected) visible+=w;
            else if((light==0 || light==255) && selected)
            {
                const auto start=Clock::now();
                const bool affects=Influences(com.primaryLights[selected],s.corners[i].position.data());
                timings.influenceMs+=Elapsed(start); ++timings.influenceTests;
                if(affects)
                { occluded+=w; s.corners[i].influenced=true; }
            }
            total+=w;
            unsigned j=0;
            while(j<s.count && s.color[j]!=e.colorsIndex) ++j;
            if(j==s.count) { s.color[j]=e.colorsIndex; ++s.count; }
            s.weight[j]+=w;
        }
        if(!s.count || total<=0)
        {
            // Native extrapolation begins with defaultGridEntry=1. A row below
            // its lowest represented Z can set that value to zero.
            unsigned fallback=1;
            for(unsigned row=0;row<2;++row)
                UpdateDefaultGrid(g,base[g.rowAxis]+row,base[g.colAxis],base[2],fallback);
            if(fallback>=g.colorCount) { fallback=g.colorCount-1; s.primary=0; }
            else s.primary=g.sunPrimaryLightIndex;
            s.count=1; s.color[0]=uint16_t(fallback); s.weight[0]=1; s.primaryWeight=1;
            return s;
        }
        for(unsigned i=0;i<s.count;++i) s.weight[i]/=total;
        for(unsigned i=0;i<8;++i) if(corners[i]) { s.corners[i].finalWeight=weights[i]/total; s.corners[i].retained=true; }
        s.primary=selected;
        s.primaryWeight=selected?(occluded>0?visible/(visible+occluded):(visible>0?1.0f:0.0f)):0;
        return s;
    }

    struct Volume
    {
        unsigned height=0,used=0;
        std::vector<uint32_t> texels;
        ComPtr<IDirect3DVolumeTexture9> texture;
    };

    // Sample every volume slice through the device into a linear 8-bit target.
    // Managed LockBox alone only verifies the system-memory backing.
    bool ReadVolumeOnDevice(IDirect3DVolumeTexture9 *texture,unsigned height,
                            std::vector<uint32_t> &pixels)
    {
        ComPtr<IDirect3DDevice9> device;
        ComPtr<IDirect3DStateBlock9> state;
        ComPtr<IDirect3DSurface9> oldTarget,oldDepth,target,staging;
        std::array<ComPtr<IDirect3DSurface9>,4> extraTargets;
        ComPtr<IDirect3DPixelShader9> shader;
        ComPtr<ID3DXBuffer> bytecode,errors;
        D3DVIEWPORT9 oldViewport{};
        D3DCAPS9 caps{};
        if(!texture || FAILED(texture->GetDevice(device.GetAddressOf())) ||
           FAILED(device->CreateStateBlock(D3DSBT_ALL,state.GetAddressOf())) ||
           FAILED(state->Capture()) || FAILED(device->GetRenderTarget(0,oldTarget.GetAddressOf())) ||
           FAILED(device->GetViewport(&oldViewport)) || FAILED(device->GetDeviceCaps(&caps))) return false;
        const unsigned targetCount=std::min<unsigned>(4,caps.NumSimultaneousRTs);
        for(unsigned i=1;i<targetCount;++i)
        {
            const HRESULT hr=device->GetRenderTarget(i,extraTargets[i].GetAddressOf());
            if(FAILED(hr) && hr!=D3DERR_NOTFOUND) return false;
        }
        const HRESULT depthResult=device->GetDepthStencilSurface(oldDepth.GetAddressOf());
        if(FAILED(depthResult) && depthResult!=D3DERR_NOTFOUND) return false;
        const char *source=R"(
            sampler3D volume : register(s0);
            float4 slice : register(c0);
            float4 main(float2 uv:TEXCOORD0):COLOR0
            {
                return tex3D(volume,float3(uv,slice.x));
            })";
        if(FAILED(D3DXCompileShader(source,UINT(std::strlen(source)),nullptr,nullptr,"main","ps_2_0",0,
                  bytecode.GetAddressOf(),errors.GetAddressOf(),nullptr)) ||
           FAILED(device->CreatePixelShader(static_cast<const DWORD*>(bytecode->GetBufferPointer()),shader.GetAddressOf())) ||
           FAILED(device->CreateRenderTarget(256,height,D3DFMT_A8R8G8B8,D3DMULTISAMPLE_NONE,0,FALSE,
                  target.GetAddressOf(),nullptr)) ||
           FAILED(device->CreateOffscreenPlainSurface(256,height,D3DFMT_A8R8G8B8,D3DPOOL_SYSTEMMEM,
                  staging.GetAddressOf(),nullptr))) return false;
        struct Restore
        {
            IDirect3DDevice9 *device;
            IDirect3DStateBlock9 *state;
            IDirect3DSurface9 *target,*depth;
            const std::array<ComPtr<IDirect3DSurface9>,4> &extra;
            unsigned targetCount;
            D3DVIEWPORT9 viewport;
            bool scene=false,done=false;
            bool Finish()
            {
                if(done) return true;
                bool ok=true;
                if(scene) { ok=SUCCEEDED(device->EndScene()) && ok; scene=false; }
                ok=SUCCEEDED(device->SetTexture(0,nullptr)) && ok;
                ok=SUCCEEDED(device->SetDepthStencilSurface(nullptr)) && ok;
                for(unsigned i=1;i<targetCount;++i)
                    if(extra[i]) ok=SUCCEEDED(device->SetRenderTarget(i,nullptr)) && ok;
                ok=SUCCEEDED(device->SetRenderTarget(0,target)) && ok;
                for(unsigned i=1;i<targetCount;++i)
                    if(extra[i]) ok=SUCCEEDED(device->SetRenderTarget(i,extra[i].Get())) && ok;
                ok=SUCCEEDED(device->SetDepthStencilSurface(depth)) && ok;
                ok=SUCCEEDED(state->Apply()) && ok;
                ok=SUCCEEDED(device->SetViewport(&viewport)) && ok;
                done=true;
                return ok;
            }
            ~Restore() { if(!done) Finish(); }
        } restore{device.Get(),state.Get(),oldTarget.Get(),oldDepth.Get(),extraTargets,targetCount,oldViewport};
        auto check=[](HRESULT hr){return SUCCEEDED(hr);};
        if(!check(device->SetDepthStencilSurface(nullptr))) return false;
        for(unsigned i=1;i<targetCount;++i)
            if(extraTargets[i] && !check(device->SetRenderTarget(i,nullptr))) return false;
        if(!check(device->SetRenderTarget(0,target.Get()))) return false;
        D3DVIEWPORT9 viewport{0,0,256,height,0,1};
        if(!check(device->SetViewport(&viewport)) || !check(device->SetVertexShader(nullptr)) ||
           !check(device->SetFVF(D3DFVF_XYZRHW|D3DFVF_TEX1)) || !check(device->SetPixelShader(shader.Get())) ||
           !check(device->SetTexture(0,texture)) ||
           !check(device->SetTextureStageState(0,D3DTSS_TEXCOORDINDEX,0)) ||
           !check(device->SetTextureStageState(0,D3DTSS_TEXTURETRANSFORMFLAGS,D3DTTFF_DISABLE))) return false;
        const std::pair<D3DRENDERSTATETYPE,DWORD> states[]={
            {D3DRS_ZENABLE,FALSE},{D3DRS_ZWRITEENABLE,FALSE},{D3DRS_ALPHATESTENABLE,FALSE},
            {D3DRS_ALPHABLENDENABLE,FALSE},{D3DRS_STENCILENABLE,FALSE},{D3DRS_SCISSORTESTENABLE,FALSE},
            {D3DRS_FOGENABLE,FALSE},{D3DRS_LIGHTING,FALSE},{D3DRS_CULLMODE,D3DCULL_NONE},
            {D3DRS_COLORWRITEENABLE,15},{D3DRS_SRGBWRITEENABLE,FALSE},{D3DRS_DITHERENABLE,FALSE},
            {D3DRS_CLIPPLANEENABLE,0}
        };
        for(const auto &s:states) if(!check(device->SetRenderState(s.first,s.second))) return false;
        const std::pair<D3DSAMPLERSTATETYPE,DWORD> sampler[]={
            {D3DSAMP_MINFILTER,D3DTEXF_POINT},{D3DSAMP_MAGFILTER,D3DTEXF_POINT},
            {D3DSAMP_MIPFILTER,D3DTEXF_NONE},{D3DSAMP_ADDRESSU,D3DTADDRESS_CLAMP},
            {D3DSAMP_ADDRESSV,D3DTADDRESS_CLAMP},{D3DSAMP_ADDRESSW,D3DTADDRESS_CLAMP},
            {D3DSAMP_SRGBTEXTURE,FALSE}
        };
        for(const auto &s:sampler) if(!check(device->SetSamplerState(0,s.first,s.second))) return false;
        struct Vertex { float x,y,z,w,u,v; };
        const Vertex quad[]={
            {-0.5f,-0.5f,0,1,0,0},{255.5f,-0.5f,0,1,1,0},
            {-0.5f,float(height)-0.5f,0,1,0,1},{255.5f,float(height)-0.5f,0,1,1,1}
        };
        pixels.resize(size_t(256)*height*4);
        for(unsigned z=0;z<4;++z)
        {
            const float slice[4]={float(z+0.5f)/4.0f,0,0,0};
            if(!check(device->SetPixelShaderConstantF(0,slice,1)) || !check(device->BeginScene())) return false;
            restore.scene=true;
            if(!check(device->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP,2,quad,sizeof(Vertex)))) return false;
            const HRESULT end=device->EndScene(); restore.scene=false;
            if(!check(end) || !check(device->GetRenderTargetData(target.Get(),staging.Get()))) return false;
            D3DLOCKED_RECT rect{};
            if(!check(staging->LockRect(&rect,nullptr,D3DLOCK_READONLY))) return false;
            for(unsigned y=0;y<height;++y)
                std::memcpy(pixels.data()+(size_t(z)*height+y)*256,
                    static_cast<const unsigned char*>(rect.pBits)+size_t(y)*rect.Pitch,256*sizeof(uint32_t));
            if(!check(staging->UnlockRect())) return false;
        }
        return restore.Finish();
    }
}

struct T5ModelLighting::Impl
{
    struct Record
    {
        T5ModelLightBinding binding;
        const char *error=nullptr;
        bool audit=false;
        std::array<uint32_t,64> reference{};
    };
    std::vector<Record> records;
    std::vector<Volume> volumes;
    DBT5AssetView comWorld;
    Timings timings;
};

T5ModelLighting::T5ModelLighting():impl(std::make_unique<Impl>()) {}
T5ModelLighting::~T5ModelLighting()=default;

bool T5ModelLighting::Prepare(IDirect3DDevice9 *device,const T5::GfxWorld &world,
                             const DBT5AssetView &comWorld,const T5SpatialQuery &spatial,std::string &error)
{
    impl=std::make_unique<Impl>();
    auto &s=*impl;
    const auto &g=world.lightGrid;
    const auto *com=comWorld.As<T5::ComWorld>();
    const unsigned count=world.dpvs.smodelCount;
    if(!device || !comWorld || !Accessible(com,sizeof(*com)) || !com->primaryLightCount ||
       !Accessible(com->primaryLights,size_t(com->primaryLightCount)*sizeof(*com->primaryLights)) ||
       !count || !g.colorCount || !g.entryCount || g.rowAxis>1 || g.colAxis>1 ||
       g.rowAxis==g.colAxis || g.maxs[g.rowAxis]<g.mins[g.rowAxis] ||
       !Accessible(g.rowDataStart,(size_t(g.maxs[g.rowAxis])-g.mins[g.rowAxis]+1)*sizeof(uint16_t)) ||
       !Accessible(g.rawRowData,g.rawRowDataSize) ||
       !Accessible(g.entries,size_t(g.entryCount)*sizeof(*g.entries)) ||
       !Accessible(g.colors,size_t(g.colorCount)*sizeof(*g.colors)) ||
       !Accessible(world.dpvs.smodelInsts,size_t(count)*sizeof(*world.dpvs.smodelInsts)) ||
       !Accessible(world.dpvs.smodelDrawInsts,size_t(count)*sizeof(*world.dpvs.smodelDrawInsts)))
    { error="invalid native light-grid arrays"; return false; }
    s.comWorld=comWorld;
    s.records.resize(count);
    unsigned auditedLocal=0,auditedMixed=0;
    for(unsigned i=0;i<count;++i)
    {
        auto &record=s.records[i];
        const auto &inst=world.dpvs.smodelInsts[i];
        const auto &draw=world.dpvs.smodelDrawInsts[i];
        Sample sample;
        if(!inst.groundLighting.packed)
        {
            const auto start=Clock::now();
            sample=SampleGrid(g,inst,draw,*com,spatial,s.timings);
            s.timings.gridMs+=Elapsed(start);
            if(sample.error) { record.error=sample.error; continue; }
        }
        const auto atlasStart=Clock::now();
        auto &b=record.binding;
        if(s.volumes.empty() || s.volumes.back().used==entriesPerVolume)
        {
            Volume volume;
            const unsigned remaining=std::min(entriesPerVolume,count-i);
            volume.height=4;
            while(volume.height*64/4<remaining) volume.height*=2;
            volume.texels.resize(size_t(256)*volume.height*4);
            s.volumes.push_back(std::move(volume));
        }
        auto &volume=s.volumes.back();
        b.bank=unsigned(s.volumes.size()-1); b.entry=volume.used++;
        const bool local=sample.primary && sample.primary!=g.sunPrimaryLightIndex;
        bool mixed=false,visibleCorner=false,blockedCorner=false;
        for(const auto &corner:sample.corners) if(corner.traced)
        { visibleCorner|=corner.visible; blockedCorner|=!corner.visible; }
        mixed=visibleCorner && blockedCorner;
        record.audit=b.entry%257==0 || b.entry==4095 || i==count-1 ||
            (local && auditedLocal<12) || (mixed && auditedMixed<12);
        if(record.audit && local) ++auditedLocal;
        if(record.audit && mixed) ++auditedMixed;
        if(record.audit) record.reference=ReferenceBlock(g,sample,inst.groundLighting.packed);
        b.primary=sample.primary; b.colorCount=sample.count;
        b.corners=sample.corners; b.primaryWeight=sample.primaryWeight;
        const unsigned x0=(b.entry&63)*4,y0=(b.entry>>6)*4;
        b.coordinates={float(x0+2)/256.0f,float(y0+2)/float(volume.height),0.5f,1};
        b.lookupScale={1.5f/256.0f,1.5f/float(volume.height),0.375f,0};
        Colors colors{};
        for(unsigned j=0;j<sample.count;++j)
            Accumulate(colors,g.colors[unsigned(uint16_t(sample.color[j]))],sample.weight[j]);
        Rgb ambient{};
        for(const auto &rgb:colors) for(unsigned c=0;c<3;++c) ambient[c]+=rgb[c]/56.0f;
        b.meanLinear=ambient;
        for(unsigned j=0;j<sample.count;++j)
        { b.colorIndices[j]=sample.color[j]; b.weights[j]=sample.weight[j]; }
        const unsigned alpha=unsigned(std::clamp(sample.primaryWeight,0.0f,1.0f)*255.0f);
        unsigned source=0;
        for(unsigned z=0;z<4;++z) for(unsigned y=0;y<4;++y) for(unsigned x=0;x<4;++x)
        {
            uint32_t pixel;
            if(inst.groundLighting.packed) pixel=inst.groundLighting.packed;
            else if((z==1 || z==2) && (y==1 || y==2) && (x==1 || x==2))
                pixel=Encode(ambient,alpha);
            else pixel=Encode(colors[source++],alpha);
            volume.texels[(size_t(z)*volume.height+y0+y)*256+x0+x]=pixel;
        }
        s.timings.atlasMs+=Elapsed(atlasStart);
    }
    const auto uploadStart=Clock::now();
    for(auto &v:s.volumes)
    {
        if(FAILED(device->CreateVolumeTexture(256,v.height,4,1,0,D3DFMT_A8R8G8B8,
            D3DPOOL_MANAGED,v.texture.GetAddressOf(),nullptr)))
        { error="native model-lighting volume creation failed"; impl=std::make_unique<Impl>(); return false; }
        D3DLOCKED_BOX box{};
        if(FAILED(v.texture->LockBox(0,&box,nullptr,0)))
        { error="native model-lighting volume lock failed"; impl=std::make_unique<Impl>(); return false; }
        for(unsigned z=0;z<4;++z) for(unsigned y=0;y<v.height;++y)
            std::memcpy(static_cast<unsigned char*>(box.pBits)+size_t(z)*box.SlicePitch+size_t(y)*box.RowPitch,
                v.texels.data()+(size_t(z)*v.height+y)*256,256*sizeof(uint32_t));
        if(FAILED(v.texture->UnlockBox(0)))
        { error="native model-lighting volume upload failed"; impl=std::make_unique<Impl>(); return false; }
        // Retain the upload image for the scene's explicit readback audit.
    }
    for(auto &r:s.records) if(!r.error) r.binding.texture=s.volumes[r.binding.bank].texture.Get();
    s.timings.uploadMs=Elapsed(uploadStart);
    s.timings.gridMs-=s.timings.influenceMs;
    return true;
}

T5ModelLighting::Timings T5ModelLighting::GetTimings() const { return impl->timings; }

bool T5ModelLighting::Diagnostic(unsigned instance,T5ModelLightBinding &out) const
{
    if(instance>=impl->records.size() || impl->records[instance].error) return false;
    out=impl->records[instance].binding; return out.texture!=nullptr;
}

bool T5ModelLighting::ValidateVolumes(const std::string &directory,std::string &error) const
{
    std::ofstream log(std::filesystem::path(directory)/"lighting_atlas_readback.csv");
    std::ofstream texels(std::filesystem::path(directory)/"lighting_atlas_texels.csv");
    if(!log || !texels) { error="Cannot open lighting readback report"; return false; }
    log<<"bank,entry,texels_checked,upload_mismatches,reference_mismatches,device_mismatches,coord_x,coord_y,coord_z,scale_x,scale_y,scale_z\n";
    texels<<"bank,entry,x,y,z,gpu_argb,managed_argb,reference_argb\n";
    bool ok=true;
    for(unsigned bank=0;bank<impl->volumes.size();++bank)
    {
        const auto &v=impl->volumes[bank]; D3DLOCKED_BOX box{};
        std::vector<uint32_t> devicePixels;
        if(!ReadVolumeOnDevice(v.texture.Get(),v.height,devicePixels))
        { error="Lighting volume device sampling failed"; return false; }
        if(FAILED(v.texture->LockBox(0,&box,nullptr,D3DLOCK_READONLY)))
        { error="Lighting volume readback lock failed"; return false; }
        for(const auto &record:impl->records)
        {
            if(!record.audit || record.error || record.binding.bank!=bank) continue;
            const unsigned entry=record.binding.entry;
            const unsigned x0=(entry&63)*4,y0=(entry>>6)*4;
            unsigned mismatches=0,referenceMismatches=0,deviceMismatches=0;
            for(unsigned z=0;z<4;++z) for(unsigned y=0;y<4;++y) for(unsigned x=0;x<4;++x)
            {
                uint32_t actual;
                std::memcpy(&actual,static_cast<const unsigned char*>(box.pBits)+size_t(z)*box.SlicePitch+
                    size_t(y0+y)*box.RowPitch+size_t(x0+x)*4,4);
                if(actual!=v.texels[(size_t(z)*v.height+y0+y)*256+x0+x]) ++mismatches;
                const uint32_t expected=record.reference[z*16+y*4+x];
                const uint32_t sampled=devicePixels[(size_t(z)*v.height+y0+y)*256+x0+x];
                if(sampled!=actual) ++deviceMismatches;
                texels<<bank<<','<<entry<<','<<x<<','<<y<<','<<z<<','<<sampled<<','<<actual<<','<<expected<<'\n';
                bool differs=(actual>>24)!=(expected>>24);
                for(unsigned c=0;c<3;++c)
                {
                    const int a=int((actual>>(8*c))&255),e=int((expected>>(8*c))&255);
                    differs|=std::abs(a-e)>1;
                }
                referenceMismatches+=differs;
            }
            log<<bank<<','<<entry<<",64,"<<mismatches<<','<<referenceMismatches<<','<<deviceMismatches<<','<<float(x0+2)/256<<','<<float(y0+2)/v.height
               <<",0.5,"<<1.5f/256<<','<<1.5f/v.height<<",0.375\n";
            if(deviceMismatches) ok=false;
            if(mismatches || referenceMismatches) ok=false;
        }
        if(FAILED(v.texture->UnlockBox(0))) { error="Lighting volume readback unlock failed"; return false; }
    }
    if(!ok) error="Lighting volume readback mismatch";
    return ok;
}

bool T5ModelLighting::Binding(unsigned instance,T5ModelLightBinding &out,std::string &error) const
{
    if(instance>=impl->records.size()) { error="missing model-lighting record"; return false; }
    const auto &r=impl->records[instance];
    if(r.error) { error=r.error; return false; }
    if(!r.binding.texture) { error="missing model-lighting volume"; return false; }
    out=r.binding;
    return true;
}
