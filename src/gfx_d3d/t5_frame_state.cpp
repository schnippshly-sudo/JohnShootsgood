#define NOMINMAX
#include "t5_frame_state.h"
#include "t5_native_images.h"
#include "../database/db_t5_oat_provider.h"
#define XBlock T5OatZoneBlock
#include <Game/T5/T5.h>
#undef XBlock
#include <windows.h>
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <filesystem>
#include <iomanip>
#include <sstream>

namespace
{
    struct Field { const char *name; unsigned components; bool discrete; };
    // BO1 visionDefFields supplies the shared field names and types.
    constexpr Field fields[]={
        {"r_filmEnable",1,true},{"r_filmContrast",3,false},{"r_filmColorTemp",3,false},
        {"r_filmHue",3,false},{"r_filmSaturation",3,false},{"r_filmDarkTint",3,false},
        {"r_filmMidTint",3,false},{"r_filmLightTint",3,false},{"r_filmMidStart",1,false},
        {"r_filmMidEnd",1,false},{"r_filmDarkFeather",1,false},{"r_filmLightFeather",1,false},
        {"r_filmBleach",3,false},{"r_sCurveEnable",1,true},{"r_sCurveShoulderStrength",1,false},
        {"r_sCurveLinearStrength",1,false},{"r_sCurveLinearAngle",1,false},
        {"r_sCurveToeStrength",1,false},{"r_sCurveToeNumerator",1,false},
        {"r_sCurveToeDenominator",1,false},{"r_postEmissiveBrightening",1,false},
        {"r_bloomBlurRadius",1,false},{"r_bloomTintWeights",4,false},{"r_bloomColorScale",4,false},
        {"r_bloomTintScale",4,false},{"r_bloomCurveBreakpoint",4,false},
        {"r_bloomCurveLoBlack",4,false},{"r_bloomCurveLoGamma",4,false},
        {"r_bloomCurveLoWhite",4,false},{"r_bloomCurveLoRemapBlack",4,false},
        {"r_bloomCurveLoRemapWhite",4,false},{"r_bloomCurveHiBlack",4,false},
        {"r_bloomCurveHiGamma",4,false},{"r_bloomCurveHiWhite",4,false},
        {"r_bloomCurveHiRemapBlack",4,false},{"r_bloomCurveHiRemapWhite",4,false},
        {"r_bloomExpansionControl",4,false},{"r_bloomExpansionWeights",4,false},
        {"r_bloomExpansionSource",1,true},{"r_bloomPersistence",1,false},
        {"r_bloomStreakXLevels0",4,false},{"r_bloomStreakXLevels1",4,false},
        {"r_bloomStreakXInnerTint",3,false},{"r_bloomStreakXOuterTint",3,false},
        {"r_bloomStreakXTintControl",4,false},{"r_bloomStreakXTint",3,false},
        {"r_bloomStreakYLevels0",4,false},{"r_bloomStreakYLevels1",4,false},
        {"r_bloomStreakYInnerTint",3,false},{"r_bloomStreakYOuterTint",3,false},
        {"r_bloomStreakYTintControl",4,false},{"r_bloomStreakYTint",3,false}
    };
    std::string Lower(std::string s)
    {
        for(char &c:s) if(c>='A' && c<='Z') c=char(c-'A'+'a');
        return s;
    }
    const Field *Find(const std::string &name)
    {
        const auto key=Lower(name);
        for(const auto &f:fields) if(Lower(f.name)==key) return &f;
        return nullptr;
    }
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
    // Com_Parse accepts quoted strings, whitespace and line comments.
    std::string Token(const std::string &s,size_t &p)
    {
        while(p<s.size())
        {
            if(static_cast<unsigned char>(s[p])<=32) { ++p; continue; }
            if(s[p]=='/' && p+1<s.size() && s[p+1]=='/') {
                while(p<s.size() && s[p]!='\n') ++p;
                continue;
            }
            break;
        }
        if(p==s.size()) return {};
        if(s[p]=='"') {
            const auto begin=++p;
            while(p<s.size() && s[p]!='"') ++p;
            const auto result=s.substr(begin,p-begin);
            if(p<s.size()) ++p;
            return result;
        }
        const auto begin=p;
        while(p<s.size() && static_cast<unsigned char>(s[p])>32) ++p;
        return s.substr(begin,p-begin);
    }
    bool Load(DBT5OatAssetProvider &db,const DBT5ResolutionContext &ctx,const std::string &name,
              T5VisionValues &values)
    {
        DBT5AssetView view; std::string error;
        if(!db.Resolve(ctx,T5::ASSET_TYPE_RAWFILE,"vision/"+name+".vision",view,error)) return false;
        const auto *raw=view.As<T5::RawFile>();
        if(!Readable(raw,sizeof(*raw)) || raw->len<=0 || raw->len>1000000 ||
           !Readable(raw->buffer,raw->len)) return false;
        const std::string s(raw->buffer,raw->len);
        std::map<std::string,bool> read;
        size_t p=0;
        while(p<s.size())
        {
            const auto key=Token(s,p);
            if(key.empty()) break;
            // ParseOnLine does not consume a value on the following line.
            while(p<s.size() && (s[p]==' ' || s[p]=='\t' || s[p]=='\r')) ++p;
            std::string value;
            if(p<s.size() && s[p]!='\n') value=Token(s,p);
            while(p<s.size() && s[p]!='\n') ++p;
            const auto *field=Find(key);
            if(!field || read[field->name] || value.empty()) continue;
            T5VisionValue v;
            std::istringstream in(value);
            bool valid=true;
            for(unsigned i=0;i<field->components;++i)
                if(!(in>>v.data[i]) || !std::isfinite(v.data[i])) { valid=false; break; }
            if(!valid) continue;
            if(field->discrete) v.data[0]=v.data[0]!=0?1.0f:0.0f;
            v.source="vision/"+name+".vision zone "+std::to_string(view.handle.zoneId);
            values[field->name]=v; read[field->name]=true;
        }
        return true;
    }
    float Value(const T5VisionValues &v,const char *name)
    {
        const auto i=v.find(name);
        return i==v.end()?NAN:i->second.data[0];
    }
}

bool T5FrameStateProvider::Initialize(DBT5OatAssetProvider &db,const DBT5ResolutionContext &ctx,
    const DBT5MapSessionConfig &config,const T5::GfxWorld &world,const std::string &path)
{
    current.clear(); from.clear(); to.clear(); exposure={}; initialized=false; transitioning=false;
    // CG_InitExposure resets the 256-entry table before loading the map XPO.
    // R_DefaultExposureValue sets blackPoint[3] to 8 in each 0xB0-byte entry.
    indexedExposure.fill(8.0f); indexedExposureValid=true;
    std::string baseName=config.mapName;
    const auto geo=baseName.find("_geo");
    if(geo!=std::string::npos) baseName.resize(geo);
    {
        // Inventory native raw files without executing or exporting their contents.
        std::ofstream fx(std::filesystem::path(path).parent_path()/"native_fx_resolution.txt");
        for(const auto &name:{std::string("maps/mp/")+baseName+"_fx.gsc",
                              std::string("maps/createfx/")+baseName+"_fx.gsc"})
        {
            DBT5AssetView view; std::string error;
            const bool found=db.Resolve(ctx,T5::ASSET_TYPE_RAWFILE,name,view,error);
            fx<<name<<" resolved="<<found;
            if(found) fx<<" zone="<<view.handle.zoneId;
            fx<<'\n';
        }
        fx<<"Execution remains under the existing compatibility script runtime.\n";
    }
    DBT5AssetView xpo; std::string xpoError;
    if(db.Resolve(ctx,T5::ASSET_TYPE_RAWFILE,"exposure/"+baseName+".xpo",xpo,xpoError))
    {
        const auto *raw=xpo.As<T5::RawFile>();
        constexpr size_t header=0x10,stride=0xB0,total=header+256*stride;
        if(!Readable(raw,sizeof(*raw)) || raw->len<int(total) || !Readable(raw->buffer,total))
            indexedExposureValid=false;
        else
        {
            for(unsigned i=0;i<256;++i)
            {
                std::memcpy(&indexedExposure[i],raw->buffer+header+i*stride+3*sizeof(float),sizeof(float));
                if(!std::isfinite(indexedExposure[i])) indexedExposureValid=false;
            }
        }
    }
    const char *requested=std::getenv("JSG_T5_VISION");
    selected=requested && *requested?requested:baseName;
    if(selected=="map") selected=config.mapName; // Explicit render-only choice.
    // Restrict explicit names to the native raw-file namespace.
    if(selected.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-")!=std::string::npos)
        selected="default";
    const bool base=Load(db,ctx,"default",current);
    const std::string attempted=selected;
    const bool selectedLoaded=selected=="default"?base:Load(db,ctx,selected,current);
    if(!selectedLoaded) selected="default";
    {
        std::ofstream selection(std::filesystem::path(path).parent_path()/"vision_selection.txt");
        selection<<"requested="<<attempted<<" resolved="<<selected<<" default_loaded="<<base
                 <<" requested_loaded="<<selectedLoaded<<'\n';
    }
    std::ofstream out(path);
    out<<"map,selection,field,components,values,provenance\n";
    for(const auto &f:fields)
    {
        const auto it=current.find(f.name);
        out<<config.mapName<<','<<selected<<','<<f.name<<','<<f.components<<',';
        if(it==current.end()) { out<<",unresolved\n"; continue; }
        std::ostringstream values;
        for(unsigned i=0;i<f.components;++i) { if(i) values<<' '; values<<it->second.data[i]; }
        out<<std::quoted(values.str())<<','<<std::quoted(it->second.source)<<'\n';
    }
    const float sun=world.sunParse.sunSettings[0].exposure;
    exposure.value=exposure.target=std::isfinite(sun)?sun:8.0f;
    exposure.valid=std::isfinite(sun);
    exposure.hdr={exposure.value/8.0f,0,0,0};
    T5FilmCurveConstants curve;
    std::ofstream constants(std::filesystem::path(path).parent_path()/"native_film_constants.csv");
    constants<<"source,component0,component1,component2,component3\n";
    if(FilmCurve(current,curve))
    {
        auto row=[&](unsigned source,const std::array<float,4> &v) {
            constants<<source; for(float x:v) constants<<','<<x; constants<<'\n';
        };
        row(121,curve.control0); row(122,curve.control1); row(123,curve.control2);
    }
    initialized=true;
    return base;
}

void T5FrameStateProvider::SetVision(const T5VisionValues &v,const std::string &identity)
{
    current=v; selected=identity; transitioning=false;
}
void T5FrameStateProvider::TransitionTo(const T5VisionValues &v,const std::string &identity,
    float startMs,float durationMs,bool useSmooth)
{
    if(durationMs<=0) { SetVision(v,identity); return; }
    from=current; to=v; selected=identity; transitionStart=startMs;
    transitionDuration=durationMs; smooth=useSmooth; transitioning=true;
}
float T5FrameStateProvider::Interpolate(float a,float b,float fraction,bool useSmooth)
{
    float f=std::clamp(fraction,0.0f,1.0f);
    if(useSmooth) f=std::sin(f*1.5707963267948966f);
    return (b-a)*f+a;
}
void T5FrameStateProvider::Update(const T5::GfxWorld &world,const float *p,float timeMs,bool adapt)
{
    if(transitioning)
    {
        const float f=std::clamp((timeMs-transitionStart)/transitionDuration,0.0f,1.0f);
        current=to;
        for(auto &entry:current)
        {
            auto old=from.find(entry.first);
            const auto *field=Find(entry.first);
            if(old==from.end() || !field || field->discrete) continue;
            for(unsigned i=0;i<field->components;++i)
                entry.second.data[i]=Interpolate(old->second.data[i],entry.second.data[i],f,smooth);
        }
        if(f>=1) transitioning=false;
    }
    if(!initialized || !adapt) return;
    exposure.volume=-1; exposure.feather=50; exposure.valid=false;
    float target=world.sunParse.sunSettings[0].exposure, up=15, down=20;
    if(world.exposureVolumeCount &&
       (!Readable(world.exposureVolumes,size_t(world.exposureVolumeCount)*sizeof(T5::GfxExposureVolume)) ||
        !Readable(world.exposureVolumePlanes,size_t(world.exposureVolumePlaneCount)*sizeof(T5::GfxVolumePlane)))) return;
    for(unsigned i=0;i<world.exposureVolumeCount;++i)
    {
        const auto &v=world.exposureVolumes[i];
        const unsigned first=v.control&65535u,n=((v.control>>16)&255u)+1;
        if(first>=world.exposureVolumePlaneCount || n>world.exposureVolumePlaneCount-first) return;
        bool inside=true;
        for(unsigned j=0;j<n;++j)
        {
            const auto &plane=world.exposureVolumePlanes[first+j].plane;
            const float d=plane[0]*p[0]+plane[1]*p[1]+plane[2]*p[2]+plane[3];
            if(!std::isfinite(d)) return;
            if(d<0) { inside=false; break; }
            exposure.feather=std::min(exposure.feather,d);
        }
        if(!inside) continue;
        exposure.volume=int(i);
        if(v.exposure==-1.0f && !indexedExposureValid) return;
        const float base=v.exposure==-1.0f?indexedExposure[(v.control>>24)&255u]:v.exposure;
        target=base+v.featherAdjust*std::min(exposure.feather*v.featherRange,1.0f);
        up=std::max(1.0f,15*v.luminanceIncreaseScale);
        down=std::max(1.0f,20*v.luminanceDecreaseScale);
        break;
    }
    if(!std::isfinite(target) || !std::isfinite(up) || !std::isfinite(down)) return;
    const float speed=std::max(1.0f,exposure.value<=target?down:up);
    exposure.adaptationFactor=speed;
    exposure.target=target;
    exposure.value=((speed-1)*exposure.value+target)/speed;
    exposure.hdr={exposure.value/8,0,0,0};
    exposure.valid=true;
}
bool T5FrameStateProvider::FilmCurve(const T5VisionValues &v,T5FilmCurveConstants &out)
{
    const float a=Value(v,"r_sCurveShoulderStrength"),b=Value(v,"r_sCurveLinearStrength"),
        c=Value(v,"r_sCurveLinearAngle"),d=Value(v,"r_sCurveToeStrength"),
        e=Value(v,"r_sCurveToeNumerator"),f=Value(v,"r_sCurveToeDenominator");
    const float denom=(a*8+b)*8+d*f;
    if(!std::isfinite(denom) || !std::isfinite(f) || f==0 || denom==0) return false;
    const float norm=(((a*8+c*b)*8+d*e)/denom)-e/f;
    if(!std::isfinite(norm) || norm==0) return false;
    out.control0={a,b,d*f,0}; out.control1={a,c*b,d*e,0};
    out.control2={-e/f,1/norm,0,0};
    return std::isfinite(out.control2[1]);
}

bool T5FrameStateProvider::BloomControls(const T5VisionValues &v,T5PostFxControls &out)
{
    auto get=[&](const char *name)->const std::array<float,4>* {
        auto i=v.find(name); return i==v.end()?nullptr:&i->second.data;
    };
    const auto *weights=get("r_bloomTintWeights"),*color=get("r_bloomColorScale"),
        *tint=get("r_bloomTintScale"),*bp=get("r_bloomCurveBreakpoint"),
        *lo=get("r_bloomCurveLoGamma"),*hi=get("r_bloomCurveHiGamma");
    if(!weights || !color || !tint || !bp || !lo || !hi) return false;
    out={}; out[0]=*weights;
    const float black=std::min((*color)[3]*4,32.0f);
    float white=std::min((*tint)[3]*4,32.0f);
    if(white<=black) white=black+0.000030517578f;
    const float inv=32/(white-black);
    out[1]={inv,-black/32*inv,0.25f,0.5f};
    out[14]={(*color)[0],(*color)[1],(*color)[2],0};
    out[15]={(*tint)[0],(*tint)[1],(*tint)[2],0.03125f};
    for(unsigned i=0;i<4;++i)
    {
        const float point=std::clamp((*bp)[i]*4,0.000030517578f,32.0f);
        const float high=(32-point)/32;
        if(high==0) return false;
        const float lowGamma=(*lo)[0]==0?0.1f:(*lo)[i];
        const float highGamma=(*hi)[0]==0?0.1f:(*hi)[i];
        if(lowGamma==0 || highGamma==0) return false;
        out[2][i]=32/point; out[3][i]=1/high; out[4][i]=-(point/32)/high;
        out[5][i]=1/lowGamma; out[6][i]=1/highGamma;
        out[7][i]=point/32; out[8][i]=high;
    }
    return true;
}

bool T5FrameStateProvider::BlurControls(float radius,float scale,T5PostFxControls &out)
{
    if(!std::isfinite(radius) || !std::isfinite(scale)) return false;
    out={};
    const float sigma=std::clamp(radius,1.0f,3.0f);
    float weights[12],total=0;
    for(unsigned i=0;i<12;++i)
    {
        const float x=float(i)+0.5f;
        weights[i]=std::exp(-x*x/(2*sigma*sigma)); total+=2*weights[i];
    }
    for(float &w:weights) w/=total;
    for(unsigned i=0;i<6;++i)
    {
        const float sum=weights[2*i]+weights[2*i+1];
        out[i/3][i%3]=(2*i+weights[2*i+1]/sum)*scale;
        out[2+i/4][i%4]=sum;
    }
    return true;
}

bool T5FrameStateProvider::StreakControls(const T5VisionValues &v,bool horizontal,unsigned height,
    T5PostFxControls &remap,T5PostFxControls &filter,bool &enabled)
{
    const std::string p=horizontal?"r_bloomStreakX":"r_bloomStreakY";
    auto get=[&](const char *suffix)->const std::array<float,4>* {
        auto i=v.find(p+suffix); return i==v.end()?nullptr:&i->second.data;
    };
    const auto *tint=get("Tint"),*control=get("TintControl"),*inner=get("InnerTint"),
        *outer=get("OuterTint"),*l0=get("Levels0"),*l1=get("Levels1");
    if(!tint || !control || !inner || !outer || !l0 || !l1 || !height) return false;
    enabled=(*tint)[0]+(*tint)[1]+(*tint)[2]!=0;
    remap={}; filter={};
    if(!enabled) return true;
    const float top=(*l1)[1]>(*l1)[0]?(*l1)[1]:(*l1)[0]+0.00048828125f;
    const float inv=1/(top-(*l1)[0]);
    remap[0]={inv*(*l0)[0],inv*(*l0)[1],inv*(*l0)[2],1/(*l0)[3]};
    remap[1]={-(*l1)[0]*inv,(*l1)[3]-(*l1)[2],(*l1)[2],0};
    for(unsigned i=0;i<16;++i)
    {
        const float a=std::pow(0.9f,float(2*i)),b=a*0.9f,weight=a+b;
        const float t=float(2*i)+b/weight;
        auto &row=filter[i];
        for(unsigned j=0;j<3;++j) row[j]=((*inner)[j]+float(i)*((*outer)[j]-(*inner)[j])/16)*weight;
        row[3]=t/height;
    }
    filter[16]=*control;
    filter[17]={(*tint)[0]/8,(*tint)[1]/8,(*tint)[2]/8,1};
    for(const auto &row:remap) for(float x:row) if(!std::isfinite(x)) return false;
    return true;
}

namespace
{
    struct Matrix3 { float m[3][3]; };
    Matrix3 Multiply(const Matrix3 &a,const Matrix3 &b)
    {
        Matrix3 c{};
        for(unsigned i=0;i<3;++i) for(unsigned j=0;j<3;++j)
            for(unsigned k=0;k<3;++k) c.m[i][j]+=a.m[i][k]*b.m[k][j];
        return c;
    }
    std::array<float,3> Transform(const std::array<float,3> &v,const Matrix3 &m)
    {
        std::array<float,3> r{};
        for(unsigned j=0;j<3;++j) for(unsigned i=0;i<3;++i) r[j]+=v[i]*m.m[i][j];
        return r;
    }
    // Chromaticity and Bradford adaptation follow the shared Treyarch math
    // reference. Matrices use row vectors and are quantized to 1/1024.
    std::array<float,3> Chromaticity(float kelvin)
    {
        const double t=std::clamp(double(kelvin),1650.0,25000.0),t2=t*t,t3=t2*t;
        const double x=t>=7000?(-2006400000.0/t3+1901800.0/t2+247.48/t+0.23704):
            t>=4000?(-4607000000.0/t3+2967800.0/t2+99.11/t+0.244063):
                     (-266123900.0/t3-234358.0/t2+877.6956/t+0.17991);
        const double y=t>=4000?(-3*x*x+2.87*x-0.275):
            (x>0.50338 || t<=2222)?(-1.1063814*x*x*x-1.3481102*x*x+2.18555832*x-0.20219683):
                                  (-0.9549476*x*x*x-1.37418593*x*x+2.09137015*x-0.16748867);
        return {float(x),float(y),float(1-x-y)};
    }
    Matrix3 Quantize(Matrix3 a)
    {
        for(auto &row:a.m) for(float &x:row) x=std::floor((x+1.0f/2048)*1024)/1024;
        return a;
    }
    Matrix3 Temperature(float kelvin)
    {
        const Matrix3 xyz={{{0.41240001f,0.21259999f,0.019300001f},{0.3576f,0.71520001f,0.1192f},{0.1805f,0.0722f,0.95050001f}}};
        const Matrix3 brad={{{0.8951f,-0.75019997f,0.038899999f},{0.26640001f,1.7135f,-0.068499997f},{-0.16140001f,0.036699999f,1.0296f}}};
        const Matrix3 inv={{{0.98699301f,0.43230501f,-0.008529f},{-0.147054f,0.51836002f,0.040043f},{0.159963f,0.049291f,0.96848702f}}};
        const Matrix3 rgb={{{3.24071f,-0.96925801f,0.055635199f},{-1.5372601f,1.87599f,-0.203996f},{-0.49857101f,0.041555699f,1.05707f}}};
        auto base=Transform(Chromaticity(6500),brad),target=Transform(Chromaticity(kelvin),brad);
        Matrix3 scale{};
        for(unsigned i=0;i<3;++i) scale.m[i][i]=target[i]/base[i];
        return Quantize(Multiply(Multiply(Multiply(Multiply(xyz,brad),scale),inv),rgb));
    }
    Matrix3 Hue(float degrees)
    {
        const Matrix3 a={{{0.81649655f,0,0.53451085f},{-0.40824828f,0.70710665f,1.0555116f},{-0.40824828f,-0.70710677f,0.14204822f}}};
        const Matrix3 b={{{0.84678853f,-0.37795621f,-0.37795624f},{-0.37292805f,0.33417869f,-1.0800347f},{0.5773502f,0.5773502f,0.5773502f}}};
        const float t=degrees*0.0174532925199433f,c=std::cos(t),s=std::sin(t);
        const Matrix3 rot={{{1,0,0},{0,c,-s},{0,s,c}}};
        return Quantize(Multiply(Multiply(a,rot),b));
    }
    Matrix3 Saturation(float s)
    {
        const float r=(1-s)*0.25f,g=(1-s)*0.5f;
        return {{{r+s,r,r},{g,g+s,g},{r,r,r+s}}};
    }
}
bool T5FrameStateProvider::ColorControls(const T5VisionValues &v,T5PostFxControls &out)
{
    auto get=[&](const char *name)->const std::array<float,4>* {
        auto i=v.find(name); return i==v.end()?nullptr:&i->second.data;
    };
    const auto *temp=get("r_filmColorTemp"),*hue=get("r_filmHue"),*sat=get("r_filmSaturation"),
        *contrast=get("r_filmContrast"),*dark=get("r_filmDarkTint"),*mid=get("r_filmMidTint"),
        *light=get("r_filmLightTint"),*bleach=get("r_filmBleach");
    const float start=Value(v,"r_filmMidStart"),end=Value(v,"r_filmMidEnd"),
        df=Value(v,"r_filmDarkFeather"),lf=Value(v,"r_filmLightFeather");
    if(!temp || !hue || !sat || !contrast || !dark || !mid || !light || !bleach ||
       !std::isfinite(start+end+df+lf)) return false;
    out={};
    const std::array<float,4>* tints[]={dark,mid,light};
    for(unsigned region=0;region<3;++region)
    {
        auto matrix=Multiply(Multiply(Temperature((*temp)[region]),Hue((*hue)[region])),Saturation((*sat)[region]));
        for(unsigned col=0;col<3;++col)
        {
            auto &row=out[region*3+col];
            for(unsigned k=0;k<3;++k) row[k]=matrix.m[k][col]*(*tints[region])[col]*(*contrast)[region];
            row[3]=(1-(*contrast)[region])*0.5f;
        }
    }
    out[9]={(*bleach)[0],(*bleach)[1],(*bleach)[2],1};
    const float midEnd=std::max(start,end);
    float darkEnd=start-start*df,lightEnd=(1-midEnd)*lf+midEnd;
    if(darkEnd==start) darkEnd-=0.000061035156f;
    if(lightEnd==midEnd) lightEnd+=0.000061035156f;
    const float dm=1/(start-darkEnd),lm=1/(lightEnd-midEnd);
    out[10]={dm,-darkEnd*dm,lm,-midEnd*lm};
    for(const auto &row:out) for(float x:row) if(!std::isfinite(x)) return false;
    return true;
}
