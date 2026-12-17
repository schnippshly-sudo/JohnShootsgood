#define NOMINMAX
#include "t5_native_postfx.h"
#include "t5_native_images.h"
#include "t5_frame_state.h"
#define XBlock T5OatZoneBlock
#include <Game/T5/T5.h>
#undef XBlock
#include <windows.h>
#include <d3dx9.h>
#include <algorithm>
#include <cstring>
#include <fstream>
#include <map>
#include <stdexcept>

namespace
{
    void Need(bool v,const char *message) { if(!v) throw std::runtime_error(message); }
    void Check(HRESULT hr,const char *message) { Need(SUCCEEDED(hr),message); }
    bool Readable(const void *p,size_t n)
    {
        if(!p || !n || n>UINTPTR_MAX-reinterpret_cast<uintptr_t>(p)) return false;
        auto a=reinterpret_cast<uintptr_t>(p),end=a+n;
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
    struct QuadVertex { float x,y,z,w; DWORD color; float u,v; DWORD normal; };
}

bool T5BloomPrefix::Initialize(IDirect3DDevice9 *d,DBT5OatAssetProvider &db,
    const DBT5ResolutionContext &ctx,const std::filesystem::path &dir)
{
    device=d; output=dir; ready=false;
    try
    {
        std::string error;
        Need(device && db.Resolve(ctx,T5::ASSET_TYPE_MATERIAL,"bloom_downsample_ldr",material,error),
             "Native bloom_downsample_ldr material unavailable");
        const auto *m=material.As<T5::Material>();
        Need(Readable(m,sizeof(*m)) && Readable(m->techniqueSet,sizeof(*m->techniqueSet)) &&
             m->techniqueSet->name,"Invalid native bloom material");
        Need(db.Resolve(ctx,T5::ASSET_TYPE_TECHNIQUE_SET,m->techniqueSet->name,technique,error),
             "Native bloom technique unavailable");
        const auto *set=technique.As<T5::MaterialTechniqueSet>();
        Need(Readable(set,sizeof(*set)),"Invalid native bloom technique set");
        const auto *t=set->techniques[T5::TECHNIQUE_UNLIT];
        Need(Readable(t,offsetof(T5::MaterialTechnique,passArray)) && t->passCount==1 &&
             Readable(t->passArray,sizeof(T5::MaterialPass)),"Unsupported bloom pass count");
        const auto &p=t->passArray[0];
        const unsigned si=static_cast<unsigned char>(m->stateBitsEntry[T5::TECHNIQUE_UNLIT]);
        Need(si<m->stateBitsCount && Readable(m->stateBitsTable,size_t(m->stateBitsCount)*sizeof(T5::GfxStateBits)),
             "Missing bloom state");
        state0=m->stateBitsTable[si].loadBits.raw[0]; state1=m->stateBitsTable[si].loadBits.raw[1];
        Need((state0&255)==0x12 && (state0&0x800) && !((state0>>8)&7) &&
             !((state0>>24)&7) && !(state0&0x80000000u) && (state1&2) && !(state1&0xf1),
             "Bloom state requires unsupported blending or depth");
        Need(Readable(p.vertexShader,sizeof(*p.vertexShader)) && Readable(p.pixelShader,sizeof(*p.pixelShader)) &&
             Readable(p.vertexDecl,sizeof(*p.vertexDecl)),"Invalid bloom shaders or declaration");
        const auto &v=p.vertexShader->prog.loadDef;
        const auto &q=p.pixelShader->prog.loadDef;
        Need(v.programSize>1 && q.programSize>1 && Readable(v.program,size_t(v.programSize)*4) &&
             Readable(q.program,size_t(q.programSize)*4),"Invalid bloom bytecode");
        const auto &routes=*p.vertexDecl;
        Need(routes.streamCount && routes.streamCount<=16,"Invalid bloom vertex routes");
        std::vector<D3DVERTEXELEMENT9> elements;
        for(unsigned i=0;i<routes.streamCount;++i)
        {
            const auto route=routes.routing.data[i];
            Need(route.dest<19 && route.source<3,"Unsupported bloom vertex input");
            const WORD offset=route.source==0?0:route.source==1?16:20;
            const BYTE type=route.source==0?D3DDECLTYPE_FLOAT4:route.source==1?D3DDECLTYPE_D3DCOLOR:D3DDECLTYPE_FLOAT2;
            const BYTE usage=route.dest==0?D3DDECLUSAGE_POSITION:route.dest==1?D3DDECLUSAGE_NORMAL:
                route.dest<=3?D3DDECLUSAGE_COLOR:route.dest==4?D3DDECLUSAGE_DEPTH:D3DDECLUSAGE_TEXCOORD;
            const BYTE index=route.dest==3?1:route.dest>=5?BYTE(route.dest-5):0;
            elements.push_back({0,offset,type,D3DDECLMETHOD_DEFAULT,usage,index});
        }
        elements.push_back(D3DDECL_END());
        const unsigned count=unsigned(p.perPrimArgCount)+p.perObjArgCount+p.stableArgCount;
        Need(count<=256 && (!count || Readable(p.args,size_t(count)*sizeof(*p.args))),"Invalid bloom arguments");
        args.clear();
        bool sceneSampler=false;
        for(unsigned i=0;i<count;++i)
        {
            const auto &a=p.args[i]; Arg arg{unsigned(a.type),a.dest,0,0,1};
            if(a.type==T5::MTL_ARG_CODE_PIXEL_SAMPLER)
            {
                arg.source=a.u.codeSampler;
                Need(arg.source==T5::TEXTURE_SRC_CODE_TEXTURE_0 && arg.dest<16,"Unsupported bloom sampler");
                sceneSampler=true;
            }
            else if(a.type==T5::MTL_ARG_CODE_VERTEX_CONST || a.type==T5::MTL_ARG_CODE_PIXEL_CONST)
            {
                arg.source=a.u.codeConst.index; arg.first=a.u.codeConst.firstRow; arg.rows=a.u.codeConst.rowCount;
                const bool matrix=arg.source==215 || arg.source==219 || arg.source==203 ||
                                  arg.source==207 || arg.source==211;
                Need(arg.rows && arg.first+arg.rows<=(matrix?4u:1u) &&
                     (matrix || arg.source==121 || arg.source==137),"Unsupported bloom constant");
            }
            else if(a.type==T5::MTL_ARG_LITERAL_VERTEX_CONST || a.type==T5::MTL_ARG_LITERAL_PIXEL_CONST)
            {
                Need(Readable(a.u.literalConst,16),"Invalid bloom literal");
                std::copy_n(*a.u.literalConst,4,arg.literal.begin());
            }
            else if(a.type==T5::MTL_ARG_MATERIAL_VERTEX_CONST || a.type==T5::MTL_ARG_MATERIAL_PIXEL_CONST)
            {
                Need(Readable(m->constantTable,size_t(m->constantCount)*sizeof(T5::MaterialConstantDef)),
                     "Invalid bloom material constants");
                bool found=false;
                for(unsigned j=0;j<m->constantCount;++j) if(m->constantTable[j].nameHash==a.u.nameHash)
                { std::copy_n(m->constantTable[j].literal.v,4,arg.literal.begin()); found=true; break; }
                Need(found,"Missing bloom material constant");
            }
            else Need(false,"Unsupported bloom argument type");
            if(a.type!=T5::MTL_ARG_CODE_PIXEL_SAMPLER)
                Need(arg.dest+arg.rows<=(a.type==T5::MTL_ARG_CODE_VERTEX_CONST ||
                     a.type==T5::MTL_ARG_LITERAL_VERTEX_CONST || a.type==T5::MTL_ARG_MATERIAL_VERTEX_CONST?256u:224u),
                     "Invalid bloom register");
            args.push_back(arg);
        }
        Need(sceneSampler,"Missing bloom scene sampler");
        Check(d->CreateVertexShader(reinterpret_cast<const DWORD*>(v.program),vs.GetAddressOf()),"Create native bloom VS");
        Check(d->CreatePixelShader(reinterpret_cast<const DWORD*>(q.program),ps.GetAddressOf()),"Create native bloom PS");
        Check(d->CreateVertexDeclaration(elements.data(),decl.GetAddressOf()),"Create native bloom declaration");
        ready=true;
    }
    catch(const std::exception &e)
    {
        std::ofstream log(output/"native_prefix_status.txt");
        log<<"unavailable "<<e.what()<<'\n';
    }
    return ready;
}

bool T5BloomPrefix::Resize(unsigned w,unsigned h)
{
    if(!ready || !w || !h) return false;
    if(width==w && height==h && scene && mip) return true;
    sceneSurface.Reset(); mipSurface.Reset(); scene.Reset(); mip.Reset(); width=height=0;
    mipWidth=std::max(1u,w>>1); mipHeight=std::max(1u,h>>1);
    if(FAILED(device->CreateTexture(w,h,1,D3DUSAGE_RENDERTARGET,D3DFMT_A8R8G8B8,D3DPOOL_DEFAULT,scene.GetAddressOf(),nullptr)) ||
       FAILED(scene->GetSurfaceLevel(0,sceneSurface.GetAddressOf())) ||
       FAILED(device->CreateTexture(mipWidth,mipHeight,1,D3DUSAGE_RENDERTARGET,D3DFMT_A16B16G16R16,
                                    D3DPOOL_DEFAULT,mip.GetAddressOf(),nullptr)) ||
       FAILED(mip->GetSurfaceLevel(0,mipSurface.GetAddressOf()))) return false;
    width=w; height=h; return true;
}

bool T5BloomPrefix::Draw(const std::filesystem::path &capture,float exposure)
{
    if(!ready || !scene || !mip) return false;
    bool begun=false;
    try
    {
        auto *d=device;
        for(unsigned i=0;i<16;++i) Check(d->SetTexture(i,nullptr),"Unbind bloom samplers");
        Check(d->SetDepthStencilSurface(nullptr),"Unbind bloom depth");
        Check(d->SetRenderTarget(0,mipSurface.Get()),"Set bloom target");
        D3DVIEWPORT9 vp{0,0,mipWidth,mipHeight,0,1};
        Check(d->SetViewport(&vp),"Set bloom viewport");
        auto rs=[&](D3DRENDERSTATETYPE s,DWORD v){Check(d->SetRenderState(s,v),"Set bloom state");};
        rs(D3DRS_ZENABLE,FALSE); rs(D3DRS_ZWRITEENABLE,FALSE); rs(D3DRS_STENCILENABLE,FALSE);
        rs(D3DRS_ALPHATESTENABLE,FALSE); rs(D3DRS_ALPHABLENDENABLE,FALSE);
        rs(D3DRS_SEPARATEALPHABLENDENABLE,FALSE); rs(D3DRS_CULLMODE,D3DCULL_NONE);
        rs(D3DRS_FILLMODE,D3DFILL_SOLID); rs(D3DRS_SCISSORTESTENABLE,FALSE);
        rs(D3DRS_SRGBWRITEENABLE,FALSE); rs(D3DRS_FOGENABLE,FALSE);
        rs(D3DRS_COLORWRITEENABLE,((state0&0x08000000u)?7:0)|((state0&0x10000000u)?8:0));
        Check(d->SetVertexDeclaration(decl.Get()),"Set bloom declaration");
        Check(d->SetVertexShader(vs.Get()),"Set bloom VS"); Check(d->SetPixelShader(ps.Get()),"Set bloom PS");
        // R_CmdBufSet2D uses the destination viewport and a half-pixel offset.
        D3DXMATRIX proj(2.0f/mipWidth,0,0,0, 0,-2.0f/mipHeight,0,0, 0,0,0,0,
                        -1.0f-1.0f/mipWidth,1.0f+1.0f/mipHeight,1,1), trans;
        D3DXMatrixTranspose(&trans,&proj);
        D3DXMATRIX identity; D3DXMatrixIdentity(&identity);
        float control[4]={-2.0f/width,-2.0f/height,2.0f/width,2.0f/height};
        const float hdr[4]={exposure/8.0f,0,0,0};
        for(const auto &a:args)
        {
            if(a.type==T5::MTL_ARG_CODE_PIXEL_SAMPLER)
            {
                Check(d->SetTexture(a.dest,scene.Get()),"Bind bloom scene");
                auto ss=[&](D3DSAMPLERSTATETYPE s,DWORD v){Check(d->SetSamplerState(a.dest,s,v),"Set bloom sampler");};
                // RB_InitCodeImages assigns TEXTURE_0 state 0x62.
                ss(D3DSAMP_MINFILTER,D3DTEXF_LINEAR); ss(D3DSAMP_MAGFILTER,D3DTEXF_LINEAR);
                ss(D3DSAMP_MIPFILTER,D3DTEXF_NONE); ss(D3DSAMP_ADDRESSU,D3DTADDRESS_CLAMP);
                ss(D3DSAMP_ADDRESSV,D3DTADDRESS_CLAMP); ss(D3DSAMP_SRGBTEXTURE,FALSE);
                continue;
            }
            const float *value=a.literal.data();
            if(a.type==T5::MTL_ARG_CODE_VERTEX_CONST || a.type==T5::MTL_ARG_CODE_PIXEL_CONST)
            {
                value=a.source==121?control:a.source==137?hdr:
                      (a.source==207 || a.source==215 || a.source==219)?&trans._11:&identity._11;
                value+=4*a.first;
            }
            const bool vertex=a.type==T5::MTL_ARG_CODE_VERTEX_CONST ||
                a.type==T5::MTL_ARG_LITERAL_VERTEX_CONST || a.type==T5::MTL_ARG_MATERIAL_VERTEX_CONST;
            Check(vertex?d->SetVertexShaderConstantF(a.dest,value,a.rows):d->SetPixelShaderConstantF(a.dest,value,a.rows),
                  "Set bloom constant");
        }
        const float w=float(mipWidth),h=float(mipHeight);
        QuadVertex quad[]={{0,0,0,1,0xffffffff,0,0,1073643391},{w,0,0,1,0xffffffff,1,0,1073643391},
                           {0,h,0,1,0xffffffff,0,1,1073643391},{w,h,0,1,0xffffffff,1,1,1073643391}};
        Check(d->BeginScene(),"Begin bloom"); begun=true;
        Check(d->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP,2,quad,sizeof(QuadVertex)),"Draw native bloom downsample");
        Check(d->EndScene(),"End bloom"); begun=false;
        for(unsigned i=0;i<16;++i) Check(d->SetTexture(i,nullptr),"Unbind bloom input");
        if(!capture.empty())
        {
            auto path=capture; path+=L".bloom_mip1.png";
            Check(D3DXSaveSurfaceToFileW(path.c_str(),D3DXIFF_PNG,mipSurface.Get(),nullptr,nullptr),"Capture bloom mip");
            path=capture; path+=L".native_scene.png";
            Check(D3DXSaveSurfaceToFileW(path.c_str(),D3DXIFF_PNG,sceneSurface.Get(),nullptr,nullptr),"Capture native scene");
        }
        return true;
    }
    catch(const std::exception &e)
    {
        if(begun) device->EndScene();
        std::ofstream log(output/"native_prefix_status.txt");
        log<<"draw_failed "<<e.what()<<'\n';
        return false;
    }
}

struct T5NativeDisplay::Impl
{
    template<typename T> using ComPtr=Microsoft::WRL::ComPtr<T>;
    struct Arg { unsigned type,dest,source,first,rows; };
    struct Pass
    {
        DBT5AssetView material,technique;
        ComPtr<IDirect3DVertexShader9> vs;
        ComPtr<IDirect3DPixelShader9> ps;
        ComPtr<IDirect3DVertexDeclaration9> decl;
        std::vector<Arg> args;
    };
    struct Target
    {
        ComPtr<IDirect3DTexture9> texture;
        ComPtr<IDirect3DSurface9> surface;
        unsigned w=0,h=0;
    };
    IDirect3DDevice9 *device=nullptr;
    std::filesystem::path output;
    std::array<Pass,12> passes;
    std::array<Target,8> targets;
    std::map<const void*,ComPtr<IDirect3DVertexShader9>> vertexShaders;
    std::map<const void*,ComPtr<IDirect3DPixelShader9>> pixelShaders;
    std::map<const void*,ComPtr<IDirect3DVertexDeclaration9>> declarations;
    unsigned width=0,height=0;
    bool ready=false, hdrScene=false;
    void Failure(const char *message)
    {
        std::ofstream f(output/"native_display_status.txt"); f<<message<<'\n';
    }
    void LoadPass(Pass &out,DBT5OatAssetProvider &db,const DBT5ResolutionContext &ctx,const char *name)
    {
        std::string error;
        Need(db.Resolve(ctx,T5::ASSET_TYPE_MATERIAL,name,out.material,error),"Missing native display material");
        const auto *m=out.material.As<T5::Material>();
        Need(Readable(m,sizeof(*m)) && Readable(m->techniqueSet,sizeof(*m->techniqueSet)) &&
             m->techniqueSet->name,"Invalid native display material");
        Need(db.Resolve(ctx,T5::ASSET_TYPE_TECHNIQUE_SET,m->techniqueSet->name,out.technique,error),
             "Missing native display technique");
        const auto *set=out.technique.As<T5::MaterialTechniqueSet>();
        Need(Readable(set,sizeof(*set)),"Invalid native display technique");
        const auto *t=set->techniques[T5::TECHNIQUE_UNLIT];
        Need(Readable(t,offsetof(T5::MaterialTechnique,passArray)) && t->passCount==1 &&
             Readable(t->passArray,sizeof(T5::MaterialPass)),"Unsupported native display passes");
        const unsigned si=static_cast<unsigned char>(m->stateBitsEntry[T5::TECHNIQUE_UNLIT]);
        Need(si<m->stateBitsCount && Readable(m->stateBitsTable,size_t(m->stateBitsCount)*sizeof(T5::GfxStateBits)),
             "Invalid native display state");
        const auto &bits=m->stateBitsTable[si].loadBits;
        Need(bits.raw[0]==0x18128812u && bits.raw[1]==0xe00e0002u,"Unsupported native display state");
        const auto &p=t->passArray[0];
        Need(Readable(p.vertexShader,sizeof(*p.vertexShader)) && Readable(p.pixelShader,sizeof(*p.pixelShader)) &&
             Readable(p.vertexDecl,sizeof(*p.vertexDecl)),"Invalid native display shaders");
        const auto &v=p.vertexShader->prog.loadDef;
        const auto &q=p.pixelShader->prog.loadDef;
        Need(v.programSize>1 && q.programSize>1 && Readable(v.program,size_t(v.programSize)*4) &&
             Readable(q.program,size_t(q.programSize)*4),"Invalid native display bytecode");
        auto &vs=vertexShaders[p.vertexShader];
        if(!vs) Check(device->CreateVertexShader(reinterpret_cast<const DWORD*>(v.program),vs.GetAddressOf()),"Create display VS");
        auto &ps=pixelShaders[p.pixelShader];
        if(!ps) Check(device->CreatePixelShader(reinterpret_cast<const DWORD*>(q.program),ps.GetAddressOf()),"Create display PS");
        auto &decl=declarations[p.vertexDecl];
        if(!decl)
        {
            const auto &r=*p.vertexDecl;
            Need(r.streamCount && r.streamCount<=16,"Invalid native display routes");
            std::vector<D3DVERTEXELEMENT9> elements;
            for(unsigned i=0;i<r.streamCount;++i)
            {
                const auto x=r.routing.data[i];
                Need((x.source==0 || x.source==2) && (x.dest==0 || x.dest==5),"Unsupported native display vertex route");
                elements.push_back({0,WORD(x.source==0?0:20),BYTE(x.source==0?D3DDECLTYPE_FLOAT4:D3DDECLTYPE_FLOAT2),
                    D3DDECLMETHOD_DEFAULT,BYTE(x.dest==0?D3DDECLUSAGE_POSITION:D3DDECLUSAGE_TEXCOORD),0});
            }
            elements.push_back(D3DDECL_END());
            Check(device->CreateVertexDeclaration(elements.data(),decl.GetAddressOf()),"Create display declaration");
        }
        out.vs=vs; out.ps=ps; out.decl=decl;
        const unsigned n=unsigned(p.perPrimArgCount)+p.perObjArgCount+p.stableArgCount;
        Need(n<=256 && (!n || Readable(p.args,size_t(n)*sizeof(*p.args))),"Invalid native display arguments");
        for(unsigned i=0;i<n;++i)
        {
            const auto &a=p.args[i]; Arg x{unsigned(a.type),a.dest,0,0,1};
            if(a.type==T5::MTL_ARG_CODE_PIXEL_SAMPLER)
            {
                x.source=a.u.codeSampler;
                Need((x.source==10 || x.source==34 || x.source==35) && x.dest<16,"Unsupported native display sampler");
            }
            else if(a.type==T5::MTL_ARG_CODE_VERTEX_CONST || a.type==T5::MTL_ARG_CODE_PIXEL_CONST)
            {
                x.source=a.u.codeConst.index; x.first=a.u.codeConst.firstRow; x.rows=a.u.codeConst.rowCount;
                Need(x.rows && ((x.source==219 && x.first+x.rows<=4) ||
                     (x.source>=121 && x.source<=138 && x.first==0 && x.rows==1)),
                     "Unsupported native display constant");
                Need(x.dest+x.rows<=(a.type==T5::MTL_ARG_CODE_VERTEX_CONST?256u:224u),"Invalid display register");
            }
            else Need(false,"Unsupported native display argument type");
            out.args.push_back(x);
        }
    }
    void PassDraw(unsigned index,unsigned destination,const std::array<int,3> &inputs,
                  const T5PostFxControls &controls,IDirect3DSurface9 *back)
    {
        auto *d=device;
        auto &p=passes[index];
        for(unsigned s=0;s<16;++s) Check(d->SetTexture(s,nullptr),"Unbind display textures");
        Check(d->SetDepthStencilSurface(nullptr),"Unbind display depth");
        auto *surface=destination==8?back:targets[destination].surface.Get();
        const unsigned w=destination==8?width:targets[destination].w;
        const unsigned h=destination==8?height:targets[destination].h;
        Check(d->SetRenderTarget(0,surface),"Set native display target");
        D3DVIEWPORT9 vp{0,0,w,h,0,1}; Check(d->SetViewport(&vp),"Set native display viewport");
        auto rs=[&](D3DRENDERSTATETYPE key,DWORD value){Check(d->SetRenderState(key,value),"Set native display state");};
        rs(D3DRS_ZENABLE,FALSE); rs(D3DRS_ZWRITEENABLE,FALSE); rs(D3DRS_STENCILENABLE,FALSE);
        rs(D3DRS_ALPHATESTENABLE,FALSE); rs(D3DRS_ALPHABLENDENABLE,FALSE); rs(D3DRS_SEPARATEALPHABLENDENABLE,FALSE);
        rs(D3DRS_CULLMODE,D3DCULL_CCW); rs(D3DRS_FILLMODE,D3DFILL_SOLID); rs(D3DRS_COLORWRITEENABLE,15);
        rs(D3DRS_SCISSORTESTENABLE,FALSE); rs(D3DRS_SRGBWRITEENABLE,FALSE); rs(D3DRS_FOGENABLE,FALSE);
        rs(D3DRS_DEPTHBIAS,0); rs(D3DRS_SLOPESCALEDEPTHBIAS,0);
        Check(d->SetVertexDeclaration(p.decl.Get()),"Set native display declaration");
        Check(d->SetVertexShader(p.vs.Get()),"Set native display VS");
        Check(d->SetPixelShader(p.ps.Get()),"Set native display PS");
        D3DXMATRIX projection(2.0f/w,0,0,0, 0,-2.0f/h,0,0, 0,0,0,0,
                               -1.0f-1.0f/w,1.0f+1.0f/h,1,1),transpose;
        D3DXMatrixTranspose(&transpose,&projection);
        for(const auto &a:p.args)
        {
            if(a.type==T5::MTL_ARG_CODE_PIXEL_SAMPLER)
            {
                const unsigned slot=a.source==10?2:a.source==34?0:1;
                const int target=inputs[slot];
                Need(target>=0 && unsigned(target)<targets.size() && unsigned(target)!=destination,"Missing native display input");
                Check(d->SetTexture(a.dest,targets[target].texture.Get()),"Bind native display texture");
                auto ss=[&](D3DSAMPLERSTATETYPE key,DWORD value){Check(d->SetSamplerState(a.dest,key,value),"Set native display sampler");};
                ss(D3DSAMP_MINFILTER,D3DTEXF_LINEAR); ss(D3DSAMP_MAGFILTER,D3DTEXF_LINEAR);
                ss(D3DSAMP_MIPFILTER,D3DTEXF_NONE); ss(D3DSAMP_ADDRESSU,D3DTADDRESS_CLAMP);
                ss(D3DSAMP_ADDRESSV,D3DTADDRESS_CLAMP); ss(D3DSAMP_SRGBTEXTURE,FALSE);
            }
            else
            {
                const float *value=a.source==219?&transpose._11+4*a.first:controls[a.source-121].data();
                Check(a.type==T5::MTL_ARG_CODE_VERTEX_CONST?
                    d->SetVertexShaderConstantF(a.dest,value,a.rows):d->SetPixelShaderConstantF(a.dest,value,a.rows),
                    "Set native display constant");
            }
        }
        const float fw=float(w),fh=float(h);
        QuadVertex quad[]={{0,0,0,1,0xffffffff,0,0,1073643391},{fw,0,0,1,0xffffffff,1,0,1073643391},
                           {0,fh,0,1,0xffffffff,0,1,1073643391},{fw,fh,0,1,0xffffffff,1,1,1073643391}};
        Check(d->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP,2,quad,sizeof(QuadVertex)),"Draw native display pass");
    }
};

T5NativeDisplay::T5NativeDisplay():impl(std::make_unique<Impl>()) {}
T5NativeDisplay::~T5NativeDisplay()=default;
bool T5NativeDisplay::Initialize(IDirect3DDevice9 *device,DBT5OatAssetProvider &db,
    const DBT5ResolutionContext &ctx,const std::filesystem::path &output)
{
    auto &s=*impl; s.device=device; s.output=output;
    try
    {
        const char *names[]={"bloom_downsample_ldr","resample_final","bloom_downsample_convolution",
            "bloom_remap","bloom_blur_x","bloom_blur_y","bloom_smooth_a","bloom_apply_ldr","postfx_color",
            "bloom_remap_streak","bloom_streak_x","bloom_streak_y"};
        for(unsigned i=0;i<12;++i) s.LoadPass(s.passes[i],db,ctx,names[i]);
        s.ready=true; return true;
    }
    catch(const std::exception &e) { s.Failure(e.what()); return false; }
}
bool T5NativeDisplay::Resize(unsigned w,unsigned h,bool hdrScene)
{
    auto &s=*impl;
    if(!s.ready || !w || !h) return false;
    if(s.width==w && s.height==h && s.hdrScene==hdrScene) return true;
    s.width=s.height=0;
    for(auto &t:s.targets) { t.surface.Reset(); t.texture.Reset(); t.w=t.h=0; }
    for(unsigned i=0;i<s.targets.size();++i)
    {
        auto &t=s.targets[i]; const unsigned shift=i==1?1:i==2?2:(i>=3 && i<=5)?3:0;
        t.w=std::max(1u,w>>shift); t.h=std::max(1u,h>>shift);
        const auto format=(i==0 && hdrScene)?D3DFMT_A16B16G16R16F:
            (i==0 || i==6 || i==7)?D3DFMT_A8R8G8B8:D3DFMT_A16B16G16R16;
        if(i==7) { t.w=std::max(1u,w>>3); t.h=std::max(1u,h>>3); }
        if(FAILED(s.device->CreateTexture(t.w,t.h,1,D3DUSAGE_RENDERTARGET,format,D3DPOOL_DEFAULT,t.texture.GetAddressOf(),nullptr)) ||
           FAILED(t.texture->GetSurfaceLevel(0,t.surface.GetAddressOf()))) { s.Failure("Native display target allocation failed"); return false; }
    }
    s.width=w; s.height=h; s.hdrScene=hdrScene; return true;
}
IDirect3DSurface9 *T5NativeDisplay::SceneSurface() const { return impl->targets[0].surface.Get(); }
IDirect3DTexture9 *T5NativeDisplay::SceneTexture() const { return impl->targets[0].texture.Get(); }
bool T5NativeDisplay::Draw(IDirect3DSurface9 *back,const T5FrameStateProvider &frame,const std::filesystem::path &capture,bool insideScene)
{
    auto &s=*impl; bool begun=false;
    try
    {
        const auto &vision=frame.Vision();
        auto value=[&](const char *name,unsigned component)->float {
            auto i=vision.find(name); Need(i!=vision.end(),"Missing native vision field"); return i->second.data[component];
        };
        T5PostFxControls bloom{},color{},control{},blur{};
        T5FilmCurveConstants film;
        Need(T5FrameStateProvider::BloomControls(vision,bloom) && T5FrameStateProvider::ColorControls(vision,color) &&
             T5FrameStateProvider::FilmCurve(vision,film),"Native display vision constants unresolved");
        const float radius=value("r_bloomBlurRadius",0);
        Need(back!=nullptr,"Invalid native display destination");
        if(!insideScene) { Check(s.device->BeginScene(),"Begin native display"); begun=true; }
        auto input=[](int a,int b=-1,int c=-1){return std::array<int,3>{a,b,c};};
        auto offset=[](unsigned w,unsigned h) { return std::array<float,4>{-2.0f/w,-2.0f/h,2.0f/w,2.0f/h}; };
        auto snapshot=[&](unsigned target,const char *name)
        {
            if(capture.empty()) return;
            if(insideScene)
            {
                const auto &t=s.targets[target];
                Microsoft::WRL::ComPtr<IDirect3DSurface9> copy;
                D3DSURFACE_DESC desc{};
                HRESULT hr=t.surface->GetDesc(&desc);
                if(SUCCEEDED(hr)) hr=s.device->CreateOffscreenPlainSurface(desc.Width,desc.Height,desc.Format,
                    D3DPOOL_SYSTEMMEM,copy.GetAddressOf(),nullptr);
                if(SUCCEEDED(hr)) hr=s.device->GetRenderTargetData(t.surface.Get(),copy.Get());
                if(SUCCEEDED(hr))
                {
                    auto path=capture; path+=std::string(".pass_")+name+".png";
                    hr=D3DXSaveSurfaceToFileW(path.c_str(),D3DXIFF_PNG,copy.Get(),nullptr,nullptr);
                }
                if(FAILED(hr))
                {
                    auto path=capture; path+=std::string(".pass_")+name+".txt";
                    std::ofstream(path)<<"Readback failed: "<<uint32_t(hr)<<'\n';
                }
                return;
            }
            Check(s.device->EndScene(),"End display snapshot scene"); begun=false;
            auto path=capture; path+=std::string(".pass_")+name+".png";
            Check(D3DXSaveSurfaceToFileW(path.c_str(),D3DXIFF_PNG,s.targets[target].surface.Get(),nullptr,nullptr),
                  "Capture display pass");
            Check(s.device->BeginScene(),"Resume display snapshot scene"); begun=true;
        };
        control[0]=offset(s.width,s.height); s.PassDraw(0,1,input(0),control,back); snapshot(1,"00_downsample");
        control={}; s.PassDraw(1,2,input(1),control,back); snapshot(2,"01_resample");
        control[0]=offset(s.targets[2].w,s.targets[2].h); s.PassDraw(2,3,input(2),control,back); snapshot(3,"02_convolution");
        s.PassDraw(3,4,input(3,3),bloom,back); snapshot(4,"03_remap");
        Need(T5FrameStateProvider::BlurControls(radius,1.0f/s.targets[3].w,blur),"Invalid native blur");
        s.PassDraw(4,5,input(4),blur,back); snapshot(5,"04_blur_x");
        Need(T5FrameStateProvider::BlurControls(radius,1.0f/s.targets[3].h,blur),"Invalid native blur");
        blur[14]=bloom[14]; blur[15]=bloom[15];
        s.PassDraw(5,4,input(5),blur,back); snapshot(4,"05_blur_y");
        unsigned src=4,dst=5;
        for(unsigned axis=0;axis<2;++axis)
        {
            T5PostFxControls remap{},filter{}; bool enabled=false;
            Need(T5FrameStateProvider::StreakControls(vision,axis==0,s.targets[7].h,remap,filter,enabled),
                 "Native streak constants unresolved");
            if(!enabled) continue;
            s.PassDraw(9,7,input(3),remap,back); snapshot(7,axis?"07_streak_y_remap":"06_streak_x_remap");
            s.PassDraw(10+axis,dst,input(7,int(src)),filter,back); snapshot(dst,axis?"09_streak_y":"08_streak_x");
            std::swap(src,dst);
        }
        control={};
        const float iw=1.0f/s.targets[3].w,ih=1.0f/s.targets[3].h;
        control[0]={1.5f*iw,0.5f*ih,0.5f*iw,-1.5f*ih};
        control[1]={-1.5f*iw,-0.5f*ih,-0.5f*iw,1.5f*ih};
        s.PassDraw(6,dst,input(int(src)),control,back); snapshot(dst,"10_smooth");
        control={}; control[0]=film.control0; control[1]=film.control1; control[2]=film.control2;
        s.PassDraw(7,6,input(0,int(dst)),control,back); snapshot(6,"11_apply");
        s.PassDraw(8,8,input(-1,-1,6),color,back);
        if(!insideScene) { Check(s.device->EndScene(),"End native display"); begun=false; }
        for(unsigned i=0;i<16;++i) Check(s.device->SetTexture(i,nullptr),"Unbind native display inputs");
        if(!capture.empty())
        {
            const char *names[]={"scene","mip1","mip2","mip3","ping","pong","applied","streak"};
            for(unsigned i=0;i<s.targets.size();++i)
            {
                auto path=capture; path+=std::string(".")+names[i]+".png";
                Check(D3DXSaveSurfaceToFileW(path.c_str(),D3DXIFF_PNG,s.targets[i].surface.Get(),nullptr,nullptr),"Capture native display target");
            }
        }
        return true;
    }
    catch(const std::exception &e)
    {
        if(begun) s.device->EndScene();
        s.Failure(e.what()); return false;
    }
}
