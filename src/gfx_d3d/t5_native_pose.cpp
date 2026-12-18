#define NOMINMAX
#include <windows.h>
#define XBlock T5OatZoneBlock
#include <Game/T5/T5.h>
#undef XBlock
#include <universal/q_shared.h>
#include <xanim/xanim_calc.h>
#include "t5_native_pose.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <limits>
#include <unordered_map>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <cstdlib>

namespace
{
    bool Readable(const void *p,size_t n)
    {
        if(!n) return true;
        if(!p || n>UINTPTR_MAX-reinterpret_cast<uintptr_t>(p)) return false;
        uintptr_t at=reinterpret_cast<uintptr_t>(p),end=at+n;
        while(at<end)
        {
            MEMORY_BASIC_INFORMATION m{};
            if(!VirtualQuery(reinterpret_cast<void*>(at),&m,sizeof(m)) || m.State!=MEM_COMMIT ||
               (m.Protect&(PAGE_NOACCESS|PAGE_GUARD))) return false;
            const auto next=reinterpret_cast<uintptr_t>(m.BaseAddress)+m.RegionSize;
            if(next<=at) return false;
            at=next;
        }
        return true;
    }
    using Q=std::array<float,4>;
    using V=std::array<float,3>;
    Q Normalize(Q q)
    {
        double length=0; for(float v:q) length+=double(v)*v;
        if(!std::isfinite(length) || length<1e-12) return {0,0,0,1};
        const float scale=float(1/std::sqrt(length)); for(float &v:q) v*=scale;
        return q;
    }
    Q Multiply(const Q &a,const Q &b)
    {
        return {a[3]*b[0]+a[0]*b[3]+a[1]*b[2]-a[2]*b[1],
                a[3]*b[1]-a[0]*b[2]+a[1]*b[3]+a[2]*b[0],
                a[3]*b[2]+a[0]*b[1]-a[1]*b[0]+a[2]*b[3],
                a[3]*b[3]-a[0]*b[0]-a[1]*b[1]-a[2]*b[2]};
    }
    Q Inverse(const Q &q) { return {-q[0],-q[1],-q[2],q[3]}; }
    V Rotate(const Q &q,const V &v)
    {
        const Q r=Multiply(Multiply(q,{v[0],v[1],v[2],0}),Inverse(q));
        return {r[0],r[1],r[2]};
    }
    V Add(const V &a,const V &b) { return {a[0]+b[0],a[1]+b[1],a[2]+b[2]}; }
    V Sub(const V &a,const V &b) { return {a[0]-b[0],a[1]-b[1],a[2]-b[2]}; }
    std::string Lower(std::string s)
    {
        for(char &c:s) c=static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return s;
    }

    // The shared decoder walks several independent packed streams. Check every
    // cursor first, including frame tables, before letting it read native data.
    bool ValidateStreams(const T5::XAnimParts &p,std::string &error)
    {
        auto fail=[&](const char *why) { error=why; return false; };
        // Root-motion delta data is sampled separately by the shared runtime.
        // The skeletal channels remain valid for a delta-bearing clip.
        if(!p.numframes) return fail("Zero-frame T5 animation is unsupported");
        if(!p.boneCount[T5::PART_TYPE_ALL]) return fail("T5 animation has no skeletal tracks");
        unsigned rotations=0,translations=0;
        for(unsigned i=0;i<5;++i) rotations+=p.boneCount[i];
        for(unsigned i=5;i<9;++i) translations+=p.boneCount[i];
        const unsigned names=p.boneCount[T5::PART_TYPE_ALL];
        if(rotations!=names || translations!=names ||
           !Readable(p.names,names*sizeof(uint16_t)) || !Readable(p.dataByte,p.dataByteCount) ||
           !Readable(p.dataShort,size_t(p.dataShortCount)*2) || !Readable(p.dataInt,size_t(p.dataIntCount)*4) ||
           !Readable(p.randomDataShort,size_t(p.randomDataShortCount)*2) ||
           !Readable(p.randomDataByte,p.randomDataByteCount))
            return fail("Invalid T5 animation streams or track counts");
        size_t b=0,s=0,i=0,rs=0,rb=0,ix=0;
        auto invalid=[&](const char *reason) { error=reason; return false; };
        auto validIndices=[&](const auto *indices,unsigned count) {
            if(indices[0]!=0 || indices[count-1]!=p.numframes) return false;
            for(unsigned n=1;n<count;++n) if(indices[n]<=indices[n-1] || indices[n]>p.numframes) return false;
            return true;
        };
        auto dynamic=[&](unsigned components,bool byteFrames) {
            if(s>=p.dataShortCount) return invalid("T5 frame table header exceeds short stream");
            const unsigned keys=static_cast<uint16_t>(p.dataShort[s++]);
            if(!keys) return invalid("T5 animated track has no frame intervals");
            const size_t count=size_t(keys)+1;
            if(p.numframes>=256 && keys>=64)
            {
                const size_t coarse=((keys-1)>>8)+2;
                if(s+coarse>p.dataShortCount || ix+count>p.indexCount ||
                   !Readable(p.indices._2,size_t(p.indexCount)*2)) return invalid("Invalid T5 indexed frame table");
                const auto *indices=p.indices._2+ix;
                if(!validIndices(indices,unsigned(count))) return invalid("Invalid T5 indexed frame order");
                for(size_t n=0;n<coarse;++n)
                    if(static_cast<uint16_t>(p.dataShort[s+n])!=indices[std::min(n*256,count-1)])
                        return invalid("Invalid T5 frame table index");
                s+=coarse; ix+=count;
            }
            else if(p.numframes>=256)
            {
                if(s+count>p.dataShortCount ||
                   !validIndices(reinterpret_cast<const uint16_t *>(p.dataShort+s),unsigned(count)))
                    return invalid("Invalid T5 short frame table");
                s+=count;
            }
            else
            {
                if(b+count>p.dataByteCount || !validIndices(p.dataByte+b,unsigned(count)))
                    return invalid("Invalid T5 byte frame table");
                b+=count;
            }
            if(byteFrames) { rb+=components*count; return rb<=p.randomDataByteCount || invalid("T5 byte frames exceed stream"); }
            rs+=components*count; return rs<=p.randomDataShortCount || invalid("T5 short frames exceed stream");
        };
        for(unsigned n=0;n<p.boneCount[1];++n) if(!dynamic(2,false)) return false;
        for(unsigned n=0;n<p.boneCount[2];++n) if(!dynamic(4,false)) return false;
        s+=size_t(p.boneCount[3])*2+size_t(p.boneCount[4])*4;
        if(s>p.dataShortCount) return fail("Invalid constant quaternion stream");
        auto bone=[&]() {
            if(b>=p.dataByteCount || p.dataByte[b]>=names) return false;
            ++b; return true;
        };
        for(unsigned n=0;n<p.boneCount[5];++n)
        { if(!bone()) return fail("Invalid small translation index"); if(!dynamic(3,true)) return false; i+=6; }
        for(unsigned n=0;n<p.boneCount[6];++n)
        { if(!bone()) return fail("Invalid translation index"); if(!dynamic(3,false)) return false; i+=6; }
        for(unsigned n=0;n<p.boneCount[7];++n)
        { if(!bone()) return fail("Invalid constant translation index"); i+=3; }
        for(unsigned n=0;n<p.boneCount[8];++n)
            if(!bone()) return fail("Invalid identity translation index");
        if(i>p.dataIntCount) return fail("Invalid translation parameter stream");
        error.clear(); return true;
    }
}

struct T5NativePose::Impl
{
    DBT5AssetView model,animation;
    XAnimParts parts{};
    std::array<unsigned char,256> mapping{};
    std::vector<int> parents;
    std::vector<T5BonePose> bindLocal;
    std::vector<T5BonePose> bindAbsolute;
    std::unordered_map<std::string,unsigned char> bones;
    std::vector<T5PoseNotify> notifies;
    std::vector<int> componentBones;
    int attachment=-1;
    std::vector<T5BonePose> parentBind;
    DBT5AssetHandle parentHandle;
    bool ready=false;
};

T5NativePose::T5NativePose() : impl(std::make_unique<Impl>()) {}
T5NativePose::~T5NativePose()=default;

bool T5NativePose::Bind(DBT5OatAssetProvider &provider,const DBT5AssetView &modelView,
                        const DBT5AssetView &animView,std::string &error)
{
    impl=std::make_unique<Impl>();
    if(!modelView || !animView || !provider.IsCurrent(modelView.handle) || !provider.IsCurrent(animView.handle) ||
       modelView.handle.identity.generationAssetType!=T5::ASSET_TYPE_XMODEL ||
       animView.handle.identity.generationAssetType!=T5::ASSET_TYPE_XANIMPARTS)
    { error="Invalid T5 pose asset handles"; return false; }
    const auto *m=modelView.As<T5::XModel>(); const auto *a=animView.As<T5::XAnimParts>();
    if(!Readable(m,sizeof(*m)) || !Readable(a,sizeof(*a)) || !m->numBones ||
       m->numRootBones>m->numBones || !Readable(m->boneNames,size_t(m->numBones)*2) ||
       !Readable(m->baseMat,size_t(m->numBones)*sizeof(T5::DObjAnimMat)) ||
       !Readable(m->parentList,m->numBones-m->numRootBones) ||
       !Readable(m->quats,size_t(m->numBones-m->numRootBones)*sizeof(T5::XModelQuat)) ||
       !Readable(m->trans,size_t(m->numBones-m->numRootBones)*3*sizeof(float)))
    { error="Invalid native T5 model skeleton"; return false; }
    if(!ValidateStreams(*a,error)) return false;
    if(!Readable(a->notify,size_t(a->notifyCount)*sizeof(T5::XAnimNotifyInfo)))
    { error="Invalid T5 animation notifications"; return false; }
    for(unsigned n=0;n<a->notifyCount;++n)
    {
        T5PoseNotify notify;
        notify.time=a->notify[n].time;
        if(!std::isfinite(notify.time) || notify.time<0 || notify.time>1 ||
           !provider.ReadScriptString(animView,a->notify[n].name,notify.name,error))
        { error="Invalid T5 animation notification"; return false; }
        impl->notifies.push_back(std::move(notify));
    }
    std::stable_sort(impl->notifies.begin(),impl->notifies.end(),
                     [](const auto &a,const auto &b) { return a.time<b.time; });
    std::unordered_map<std::string,unsigned char> bones;
    std::vector<T5BonePose> absolute(m->numBones);
    impl->parents.resize(m->numBones,-1); impl->bindLocal.resize(m->numBones);
    for(unsigned n=0;n<m->numBones;++n)
    {
        std::string name;
        if(!provider.ReadScriptString(modelView,m->boneNames[n],name,error)) return false;
        if(!bones.emplace(Lower(name),static_cast<unsigned char>(n)).second)
        { error="Duplicate T5 model bone name"; return false; }
        std::copy_n(m->baseMat[n].quat.v,4,absolute[n].rotation.begin());
        absolute[n].rotation=Normalize(absolute[n].rotation);
        std::copy_n(m->baseMat[n].trans.v,3,absolute[n].translation.begin());
        if(n>=m->numRootBones)
        {
            const unsigned offset=m->parentList[n-m->numRootBones];
            if(!offset || offset>n) { error="Invalid T5 bone parent"; return false; }
            impl->parents[n]=int(n-offset);
        }
        const int parent=impl->parents[n];
        if(parent<0) impl->bindLocal[n]={};
        else
        {
            // DObjCalcBaseAnim and CalcSkelNonRootBones use the model's
            // local channels. The inverse-skinning base matrices can differ
            // from these channels on first-person arm models.
            const unsigned k=n-m->numRootBones;
            static_assert(sizeof(T5::XModelQuat)==8);
            const auto *packed=reinterpret_cast<const int16_t *>(m->quats+k);
            for(unsigned j=0;j<4;++j) impl->bindLocal[n].rotation[j]=float(packed[j])/32767.f;
            impl->bindLocal[n].rotation=Normalize(impl->bindLocal[n].rotation);
            for(unsigned j=0;j<3;++j) impl->bindLocal[n].translation[j]=m->trans[3*k+j];
        }
    }
    if(const char *dir=std::getenv("JSG_T5_CHARACTER_OUTPUT"); dir && *dir && m->quats && m->trans &&
       std::getenv("JSG_T5_CHARACTER_INVENTORY"))
    {
        float maxRotation=0,maxTranslation=0;
        std::vector<T5BonePose> reconstructed(m->numBones);
        for(unsigned n=0;n<m->numBones;++n)
        {
            const int p=impl->parents[n];
            reconstructed[n]=impl->bindLocal[n];
            if(p>=0)
            {
                reconstructed[n].rotation=Normalize(Multiply(reconstructed[p].rotation,impl->bindLocal[n].rotation));
                reconstructed[n].translation=Add(reconstructed[p].translation,Rotate(reconstructed[p].rotation,impl->bindLocal[n].translation));
            }
            float dot=0,delta=0;
            for(unsigned j=0;j<4;++j) dot+=absolute[n].rotation[j]*reconstructed[n].rotation[j];
            for(unsigned j=0;j<3;++j) delta+=std::abs(absolute[n].translation[j]-reconstructed[n].translation[j]);
            maxRotation=(std::max)(maxRotation,1.f-std::abs(dot));
            maxTranslation=(std::max)(maxTranslation,delta);
        }
        std::ofstream(std::filesystem::path(dir)/"bind-validation.log",std::ios::app)
            <<m->name<<" animation="<<a->name<<" rotationError="<<maxRotation
            <<" translationError="<<maxTranslation<<'\n';
    }
    impl->mapping.fill(255);
    for(unsigned n=0;n<a->boneCount[T5::PART_TYPE_ALL];++n)
    {
        std::string name;
        if(!provider.ReadScriptString(animView,a->names[n],name,error)) return false;
        const auto found=bones.find(Lower(name));
        if(found!=bones.end()) impl->mapping[n]=found->second;
    }
    impl->bindAbsolute=std::move(absolute);
    impl->bones=std::move(bones);
    auto &p=impl->parts;
    p.name=a->name; p.dataByteCount=a->dataByteCount; p.dataShortCount=a->dataShortCount;
    p.dataIntCount=a->dataIntCount; p.randomDataByteCount=a->randomDataByteCount;
    p.randomDataIntCount=a->randomDataIntCount; p.numframes=a->numframes; p.bLoop=a->bLoop; p.bDelta=a->bDelta;
    std::copy_n(a->boneCount,9,p.boneCount); p.boneCount[9]=a->boneCount[9];
    p.randomDataShortCount=a->randomDataShortCount; p.indexCount=a->indexCount;
    p.framerate=a->framerate; p.frequency=a->frequency; p.names=a->names;
    p.dataByte=a->dataByte; p.dataShort=a->dataShort; p.dataInt=a->dataInt;
    p.randomDataByte=a->randomDataByte; p.randomDataShort=a->randomDataShort; p.randomDataInt=a->randomDataInt;
    p.indices.data=a->indices.data;
    impl->model=modelView; impl->animation=animView; impl->ready=true;
    error.clear(); return true;
}

bool T5NativePose::BindComponent(DBT5OatAssetProvider &provider,const DBT5AssetView &model,
                                const T5NativePose &parent,const std::string &attachment,std::string &error,bool rigid)
{
    if(!parent.impl->ready) { error="T5 component parent is not bound"; return false; }
    if(!Bind(provider,model,parent.impl->animation,error)) return false;
    impl->componentBones.assign(impl->parents.size(),-1);
    for(const auto &entry:impl->bones)
    {
        if(rigid) break;
        const auto found=parent.impl->bones.find(entry.first);
        if(found!=parent.impl->bones.end()) impl->componentBones[entry.second]=found->second;
    }
    if(!attachment.empty())
    {
        size_t index;
        if(!parent.BoneIndex(attachment,index))
        { error="T5 attachment tag is missing: "+attachment; impl->ready=false; return false; }
        impl->attachment=int(index);
    }
    bool mapped=false;
    for(int index:impl->componentBones) mapped|=index>=0;
    if(!mapped && impl->attachment<0)
    { error="T5 component has no shared bones or attachment tag"; impl->ready=false; return false; }
    for(size_t i=0;i<impl->parents.size();++i)
        if(impl->parents[i]<0 && impl->componentBones[i]<0 && impl->attachment<0)
        { error="T5 component root requires an attachment tag"; impl->ready=false; return false; }
    impl->parentBind=parent.impl->bindAbsolute;
    impl->parentHandle=parent.impl->model.handle;
    error.clear(); return true;
}

bool T5NativePose::ComponentPose(const T5NativePose &parent,const std::vector<T5BonePose> &parentWorld,
                                 std::vector<T5BonePose> &world,std::string &error,
                                 const std::vector<T5BonePose> *animatedLocal) const
{
    world.clear();
    if(!impl->ready || !parent.impl->ready || !(impl->parentHandle==parent.impl->model.handle) ||
       parentWorld.size()!=impl->parentBind.size() || impl->componentBones.size()!=impl->parents.size() ||
       (animatedLocal && animatedLocal->size()!=impl->parents.size()))
    { error="Invalid T5 component pose"; return false; }
    world.resize(impl->parents.size());
    auto compose=[](const T5BonePose &a,const T5BonePose &b) {
        T5BonePose result;
        result.rotation=Normalize(Multiply(a.rotation,b.rotation));
        result.translation=Add(a.translation,Rotate(a.rotation,b.translation));
        return result;
    };
    for(size_t i=0;i<world.size();++i)
    {
        const int shared=impl->componentBones[i],p=impl->parents[i];
        if(shared>=0)
        {
            // Native DObj assemblies merge duplicate bone names into the
            // parent skeleton. Each model retains its own inverse bind.
            world[i]=parentWorld[shared];
        }
        else if(p>=0) world[i]=compose(world[p],animatedLocal?(*animatedLocal)[i]:impl->bindLocal[i]);
        else world[i]=compose(parentWorld[impl->attachment],animatedLocal?(*animatedLocal)[i]:impl->bindLocal[i]);
    }
    error.clear(); return true;
}

bool T5NativePose::Sample(float time,std::vector<T5BonePose> &local,std::string &error) const
{
    local.clear();
    if(!impl->ready || !std::isfinite(time)) { error="T5 pose is not bound or time is invalid"; return false; }
    if(impl->parts.bLoop) { time=std::fmod(time,1.0f); if(time<0) time+=1; }
    else time=std::clamp(time,0.0f,std::nextafter(1.0f,0.0f));
    std::array<DObjAnimMat,256> sampled{};
    bitarray<256> ignore; ignore.setBit(255);
    XAnim_SampleParts(&impl->parts,impl->mapping.data(),time,sampled.data(),ignore);
    local=impl->bindLocal;
    for(size_t n=0;n<local.size();++n)
    {
        const auto &s=sampled[n];
        float length=0; for(float v:s.quat) length+=v*v;
        if(length>1e-8f) { std::copy_n(s.quat,4,local[n].rotation.begin()); local[n].rotation=Normalize(local[n].rotation); }
        // Native animation translations are offsets from the model's local
        // translation. CalcSkelNonRootBones adds model->trans before the
        // parent transform. Identity tracks therefore retain the bind offset.
        if(s.transWeight>0) for(unsigned j=0;j<3;++j) local[n].translation[j]+=s.trans[j]/s.transWeight;
    }
    error.clear(); return true;
}

bool T5NativePose::BlendTracks(const std::vector<T5BonePose> &base,const std::vector<T5BonePose> &layer,
                               float weight,std::vector<T5BonePose> &result) const
{
    if(!impl->ready || base.size()!=impl->parents.size()) return false;
    std::vector<T5BonePose> blended;
    if(!Blend(base,layer,weight,blended)) return false;
    result=base;
    for(unsigned n=0;n<impl->parts.boneCount[T5::PART_TYPE_ALL];++n)
    {
        const unsigned bone=impl->mapping[n];
        if(bone<result.size()) result[bone]=blended[bone];
    }
    return true;
}

bool T5NativePose::ModelSpace(const std::vector<T5BonePose> &local,std::vector<T5BonePose> &world,std::string &error) const
{
    world.clear();
    if(!impl->ready || local.size()!=impl->parents.size()) { error="Invalid T5 local pose"; return false; }
    world.resize(local.size());
    for(size_t n=0;n<local.size();++n)
    {
        const int p=impl->parents[n];
        if(p<0) world[n]=local[n];
        else
        {
            world[n].rotation=Normalize(Multiply(world[p].rotation,local[n].rotation));
            world[n].translation=Add(world[p].translation,Rotate(world[p].rotation,local[n].translation));
        }
    }
    error.clear(); return true;
}

bool T5NativePose::Notifies(float from,float to,std::vector<T5PoseNotify> &events,std::string &error) const
{
    events.clear();
    if(!impl->ready || !std::isfinite(from) || !std::isfinite(to) || from<0 || to<from ||
       to>1000000 || to-from>1024)
    { error="Invalid T5 notification interval"; return false; }
    const int first=impl->parts.bLoop?int(std::floor(from)):0;
    const int last=impl->parts.bLoop?int(std::floor(to)):0;
    for(int cycle=first;cycle<=last;++cycle)
        for(const auto &event:impl->notifies)
        {
            const float at=float(cycle)+event.time;
            if(at>from && at<=to) events.push_back({event.name,at});
        }
    error.clear(); return true;
}

bool T5NativePose::BoneIndex(const std::string &name,size_t &index) const
{
    if(!impl->ready) return false;
    const auto it=impl->bones.find(Lower(name));
    if(it==impl->bones.end()) return false;
    index=it->second; return true;
}

bool T5NativePose::SkinPositions(unsigned lod,const std::vector<T5BonePose> &world,
                                T5SkinnedPositions &surfaces,std::string &error) const
{
    T5SkinnedSurfaces vertices;
    if(!SkinVertices(lod,world,vertices,error)) { surfaces.clear(); return false; }
    surfaces.resize(vertices.size());
    for(size_t s=0;s<vertices.size();++s)
    {
        surfaces[s].resize(vertices[s].size());
        for(size_t n=0;n<vertices[s].size();++n)
            std::copy_n(vertices[s][n].position,3,surfaces[s][n].begin());
    }
    return true;
}

bool T5NativePose::SkinVertices(unsigned lod,const std::vector<T5BonePose> &world,
                               T5SkinnedSurfaces &surfaces,std::string &error) const
{
    surfaces.clear();
    auto fail=[&](const char *reason) { surfaces.clear(); error=reason; return false; };
    if(!impl->ready || world.size()!=impl->bindAbsolute.size()) return fail("Invalid T5 skin pose");
    const auto *model=impl->model.As<T5::XModel>();
    if(lod>=model->numLods || lod>=4 || !Readable(model->surfs,size_t(model->numsurfs)*sizeof(T5::XSurface)))
        return fail("Invalid T5 model LOD");
    const auto &level=model->lodInfo[lod];
    if(!level.numsurfs || unsigned(level.surfIndex)+level.numsurfs>model->numsurfs)
        return fail("Invalid T5 surface range");
    static_assert(sizeof(T5::DObjSkelMat)==64);
    auto boneIndex=[&](uint16_t offset,size_t &index) {
        index=offset/sizeof(T5::DObjSkelMat);
        return offset%sizeof(T5::DObjSkelMat)==0 && index<world.size();
    };
    auto transform=[&](size_t bone,const V &point) {
        const auto &bind=impl->bindAbsolute[bone];
        const V local=Rotate(Inverse(bind.rotation),Sub(point,bind.translation));
        return Add(world[bone].translation,Rotate(world[bone].rotation,local));
    };
    auto direction=[&](size_t bone,const V &v) {
        return Rotate(world[bone].rotation,Rotate(Inverse(impl->bindAbsolute[bone].rotation),v));
    };
    auto unpack=[](uint32_t p) -> V {
        const float scale=float((p>>24)+192)/32385.0f;
        return {(float(p&255)-127.f)*scale,(float((p>>8)&255)-127.f)*scale,
                (float((p>>16)&255)-127.f)*scale};
    };
    auto scale=[](V v,float w) {
        for(float &x:v) x*=w;
        return v;
    };
    auto pack=[](V v) -> uint32_t {
        const float length=std::sqrt(v[0]*v[0]+v[1]*v[1]+v[2]*v[2]);
        if(length>1e-8f) for(float &x:v) x/=length;
        auto byte=[](float x) { return uint32_t(std::clamp(int(x*127.f+127.5f),0,254)); };
        return byte(v[0])|(byte(v[1])<<8)|(byte(v[2])<<16)|(63u<<24);
    };
    surfaces.resize(level.numsurfs);
    for(unsigned k=0;k<level.numsurfs;++k)
    {
        const auto &surf=model->surfs[level.surfIndex+k];
        if((surf.flags&T5::XSURFACE_FLAG_STREAMED) || !surf.vertCount ||
           !Readable(surf.verts0,size_t(surf.vertCount)*sizeof(T5::GfxPackedVertex)))
            return fail("Invalid or streamed T5 surface vertices");
        auto &out=surfaces[k]; out.resize(surf.vertCount);
        size_t vertex=0;
        auto write=[&](size_t n,const size_t *bones,const float *weights,unsigned count) {
            const auto &src=surf.verts0[n];
            const V p{src.xyz.x,src.xyz.y,src.xyz.z}, normal=unpack(src.normal.packed), tangent=unpack(src.tangent.packed);
            V pos{},norm{},tan{};
            for(unsigned i=0;i<count;++i)
            {
                pos=Add(pos,scale(transform(bones[i],p),weights[i]));
                norm=Add(norm,scale(direction(bones[i],normal),weights[i]));
                tan=Add(tan,scale(direction(bones[i],tangent),weights[i]));
            }
            auto &dst=out[n];
            std::copy_n(pos.begin(),3,dst.position);
            dst.binormalSign=src.binormalSign; dst.color=src.color.packed; dst.texCoord=src.texCoord.packed;
            dst.normal=pack(norm); dst.tangent=pack(tan);
        };
        if(surf.flags&T5::XSURFACE_FLAG_DEFORMED)
        {
            size_t words=0,total=0;
            for(unsigned c=0;c<4;++c)
            {
                const int count=surf.vertInfo.vertCount[c];
                if(count<0) return fail("Invalid T5 skin vertex count");
                total+=size_t(count); words+=size_t(count)*(2*c+1);
            }
            if(total!=surf.vertCount || !Readable(surf.vertInfo.vertsBlend,words*sizeof(uint16_t)))
                return fail("Invalid T5 skin weight stream");
            const uint16_t *blend=surf.vertInfo.vertsBlend;
            for(unsigned c=0;c<4;++c)
                for(int n=0;n<surf.vertInfo.vertCount[c];++n,++vertex,blend+=2*c+1)
                {
                    size_t bone=0;
                    if(!boneIndex(blend[0],bone)) return fail("Invalid T5 skin bone");
                    size_t bones[4]={bone}; float weights[4]={1,0,0,0}; float remaining=1;
                    for(unsigned influence=1;influence<=c;++influence)
                    {
                        if(!boneIndex(blend[2*influence-1],bones[influence])) return fail("Invalid T5 skin influence");
                        const float weight=float(blend[2*influence])/65536.0f;
                        remaining-=weight; weights[influence]=weight;
                    }
                    if(remaining<0) return fail("Invalid T5 skin weights");
                    weights[0]=remaining; write(vertex,bones,weights,c+1);
                }
        }
        else
        {
            if(!surf.vertListCount || !Readable(surf.vertList,size_t(surf.vertListCount)*sizeof(T5::XRigidVertList)))
                return fail("Invalid T5 rigid vertex list");
            for(unsigned n=0;n<surf.vertListCount;++n)
            {
                const auto &list=surf.vertList[n]; size_t bone=0;
                if(!boneIndex(list.boneOffset,bone) || vertex+list.vertCount>surf.vertCount)
                    return fail("Invalid T5 rigid skin bone");
                const float weight=1;
                for(unsigned j=0;j<list.vertCount;++j,++vertex) write(vertex,&bone,&weight,1);
            }
        }
        if(vertex!=surf.vertCount) return fail("Incomplete T5 skin surface");
    }
    error.clear(); return true;
}

bool T5NativePose::Blend(const std::vector<T5BonePose> &a,const std::vector<T5BonePose> &b,float weight,
                         std::vector<T5BonePose> &result)
{
    if(a.size()!=b.size() || !std::isfinite(weight)) return false;
    weight=std::clamp(weight,0.0f,1.0f); result.resize(a.size());
    for(size_t n=0;n<a.size();++n)
    {
        float dot=0; for(unsigned j=0;j<4;++j) dot+=a[n].rotation[j]*b[n].rotation[j];
        const float sign=dot<0?-1.0f:1.0f;
        for(unsigned j=0;j<4;++j) result[n].rotation[j]=(1-weight)*a[n].rotation[j]+weight*sign*b[n].rotation[j];
        result[n].rotation=Normalize(result[n].rotation);
        for(unsigned j=0;j<3;++j) result[n].translation[j]=(1-weight)*a[n].translation[j]+weight*b[n].translation[j];
    }
    return true;
}

void T5NativePose::Transform(const T5BonePose &parent,std::vector<T5BonePose> &bones)
{
    for(auto &bone:bones)
    {
        bone.translation=Add(parent.translation,Rotate(parent.rotation,bone.translation));
        bone.rotation=Normalize(Multiply(parent.rotation,bone.rotation));
    }
}

void T5RunNativePoseProbe(DBT5OatAssetProvider &provider,const DBT5ResolutionContext &context)
{
    const char *directory=std::getenv("JSG_T5_POSE_PROBE_DIR");
    if(!directory || !*directory) return;
    std::error_code ec; std::filesystem::create_directories(directory,ec);
    if(ec) return;
    const std::filesystem::path root(directory);
    const char *modelName=std::getenv("JSG_T5_POSE_MODEL");
    const char *animName=std::getenv("JSG_T5_POSE_ANIM");
    if(!modelName || !animName) return;
    std::string error;
    DBT5AssetView model,anim;
    T5NativePose pose;
    if(!provider.Resolve(context,T5::ASSET_TYPE_XMODEL,modelName,model,error) ||
       !provider.Resolve(context,T5::ASSET_TYPE_XANIMPARTS,animName,anim,error) ||
       !pose.Bind(provider,model,anim,error))
    {
        std::ofstream(root/"pose-result.txt")<<"FAIL "<<error<<'\n';
        return;
    }
    std::vector<T5BonePose> a,b,blended,world,worldA,worldB;
    std::vector<T5PoseNotify> events;
    T5SkinnedPositions skinA,skinB;
    if(!pose.Sample(0.15f,a,error) || !pose.Sample(0.55f,b,error) ||
       !T5NativePose::Blend(a,b,0.5f,blended) || !pose.ModelSpace(blended,world,error) ||
       !pose.ModelSpace(a,worldA,error) || !pose.ModelSpace(b,worldB,error) ||
       !pose.Notifies(0.15f,0.55f,events,error) ||
       !pose.SkinPositions(0,worldA,skinA,error) || !pose.SkinPositions(0,worldB,skinB,error))
    {
        std::ofstream(root/"pose-result.txt")<<"FAIL "<<error<<'\n';
        return;
    }
    std::ofstream samples(root/"pose-samples.csv");
    samples<<"bone,frame_a_x,frame_a_y,frame_a_z,frame_b_x,frame_b_y,frame_b_z,world_x,world_y,world_z\n";
    unsigned changed=0;
    for(size_t n=0;n<a.size();++n)
    {
        float difference=0;
        for(unsigned j=0;j<3;++j) difference+=std::abs(a[n].translation[j]-b[n].translation[j]);
        for(unsigned j=0;j<4;++j) difference+=std::abs(a[n].rotation[j]-b[n].rotation[j]);
        if(difference>0.0001f) ++changed;
        samples<<n;
        for(float v:a[n].translation) samples<<','<<v;
        for(float v:b[n].translation) samples<<','<<v;
        for(float v:world[n].translation) samples<<','<<v;
        samples<<'\n';
    }
    size_t vertices=0,changedVertices=0;
    for(size_t s=0;s<skinA.size();++s)
        for(size_t n=0;n<skinA[s].size();++n)
        {
            ++vertices;
            const V delta=Sub(skinA[s][n],skinB[s][n]);
            if(std::abs(delta[0])+std::abs(delta[1])+std::abs(delta[2])>0.0001f) ++changedVertices;
        }
    std::ofstream(root/"pose-result.txt")<<"PASS model="<<modelName<<" animation="<<animName
        <<" bones="<<a.size()<<" changed="<<changed
        <<" vertices="<<vertices<<" changed_vertices="<<changedVertices<<" notifications="<<events.size()
        <<" model_zone="<<model.handle.zoneId<<" animation_zone="<<anim.handle.zoneId<<'\n';
}
