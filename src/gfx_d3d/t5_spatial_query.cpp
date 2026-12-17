#define NOMINMAX
#include <windows.h>
#include "t5_spatial_query.h"
#include "t5_capsule_math.h"
#include "t5_static_bvh.h"
#include "database/db_t5_oat_provider.h"
#define XBlock T5OatZoneBlock
#include <Game/T5/T5.h>
#undef XBlock
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <chrono>
#include <fstream>
#include <mutex>
#include <unordered_map>
#include <memory>
#include <vector>
#include <cstdlib>
#include <cstdio>
#include <atomic>
#include <iomanip>

namespace
{
    bool ReadableRange(const void *p,size_t n)
    {
        if(!p || !n) return false;
        auto a=reinterpret_cast<uintptr_t>(p);
        if(n>UINTPTR_MAX-a) return false;
        const auto end=a+n;
        while(a<end)
        {
            MEMORY_BASIC_INFORMATION m{};
            if(!VirtualQuery(reinterpret_cast<void*>(a),&m,sizeof(m)) || m.State!=MEM_COMMIT ||
               (m.Protect&(PAGE_NOACCESS|PAGE_GUARD))) return false;
            const auto next=reinterpret_cast<uintptr_t>(m.BaseAddress)+m.RegionSize;
            if(next<=a) return false;
            a=next;
        }
        return true;
    }
    template<class T> bool Array(const T *p,size_t count)
    {
        return !count || (count<=SIZE_MAX/sizeof(T) && ReadableRange(p,count*sizeof(T)));
    }
    template<class T> bool Contains(const T *base,size_t count,const T *p,size_t n=1)
    {
        const auto b=reinterpret_cast<uintptr_t>(base), q=reinterpret_cast<uintptr_t>(p);
        return base && p && q>=b && (q-b)%sizeof(T)==0 && (q-b)/sizeof(T)<=count &&
               n<=count-(q-b)/sizeof(T);
    }
    float Dot(const float *a,const float *b) { return a[0]*b[0]+a[1]*b[1]+a[2]*b[2]; }
    void Sub(const float *a,const float *b,float *r)
    { for(int i=0;i<3;++i) r[i]=a[i]-b[i]; }
    void Cross(const float *a,const float *b,float *r)
    { r[0]=a[1]*b[2]-a[2]*b[1]; r[1]=a[2]*b[0]-a[0]*b[2]; r[2]=a[0]*b[1]-a[1]*b[0]; }
    bool Bounds(const float *a,const float *b,const float *lo,const float *hi)
    {
        float enter=0,leave=1;
        for(int i=0;i<3;++i)
        {
            const float d=b[i]-a[i];
            if(d==0) { if(a[i]<lo[i] || a[i]>hi[i]) return false; continue; }
            float x=(lo[i]-a[i])/d,y=(hi[i]-a[i])/d;
            if(x>y) std::swap(x,y);
            enter=std::max(enter,x); leave=std::min(leave,y);
            if(enter>leave) return false;
        }
        return true;
    }
    // Clip a segment against an outward-facing plane.
    bool Clip(float a,float b,float &enter,float &leave,bool &inside)
    {
        if(!std::isfinite(a) || !std::isfinite(b)) return false;
        if(a>0) inside=false;
        if(a>0 && b>0) return false;
        if(a>0 && b<=0) enter=std::max(enter,a/(a-b));
        if(a<=0 && b>0) leave=std::min(leave,a/(a-b));
        return enter<leave;
    }
}

// Native static collision triangles are immutable for the lifetime of the
// retained clipmap. Cache their world transforms per instance and mask.
struct T5StaticTriangle
{
    T5Sweep::V p,q,r,normal;
    unsigned surface,contents;
};
struct T5StaticTriangles
{
    std::vector<T5StaticTriangle> triangles;
    unsigned surfaces=0,rejected=0;
};
struct T5StaticCache
{
    std::mutex mutex;
    std::unordered_map<uint64_t,std::shared_ptr<const T5StaticTriangles>> entries;
};

struct T5SpatialQuery::Impl
{
    DBT5AssetView view;
    mutable T5StaticCache staticCache;
    T5StaticBvh staticBvh;
    bool verifyStaticBvh=false;
    bool linearTraversal=false;
    std::vector<uint8_t> validLeafLists;
    bool validStaticList=false;
    const T5::clipMap_t *map=nullptr;

    bool Brush(unsigned index,const float *a,const float *b,unsigned mask,Result &r) const
    {
        if(index>=map->numBrushes) return false;
        const auto &brush=map->brushes[index];
        if(!(unsigned(brush.contents)&mask)) return true;
        float enter=0,leave=1;
        bool inside=true;
        for(int axis=0;axis<3;++axis)
        {
            if(!Clip(brush.mins[axis]-a[axis],brush.mins[axis]-b[axis],enter,leave,inside) ||
               !Clip(a[axis]-brush.maxs[axis],b[axis]-brush.maxs[axis],enter,leave,inside)) return true;
        }
        if(brush.numsides && !Contains(map->brushsides,map->numBrushSides,brush.sides,brush.numsides)) return false;
        for(unsigned i=0;i<brush.numsides;++i)
        {
            const auto *p=brush.sides[i].plane;
            if(!Contains(map->planes,size_t(map->planeCount),p)) return false;
            if(!Clip(Dot(a,p->normal.v)-p->dist,Dot(b,p->normal.v)-p->dist,enter,leave,inside)) return true;
        }
        if(enter<r.fraction)
        {
            r.hit=true; r.fraction=enter; r.startInside=inside;
            r.kind=Kind::Brush; r.index=index;
        }
        return true;
    }
    bool Terrain(unsigned index,const float *a,const float *b,unsigned mask,Result &r,unsigned depth) const
    {
        if(depth>128 || index>=unsigned(map->aabbTreeCount)) return false;
        const auto &tree=map->aabbTrees[index];
        if(tree.materialIndex>=map->numMaterials) return false;
        if(!(unsigned(map->materials[tree.materialIndex].contentFlags)&mask)) return true;
        float lo[3],hi[3];
        for(int j=0;j<3;++j) { lo[j]=tree.origin[j]-tree.halfSize[j]; hi[j]=tree.origin[j]+tree.halfSize[j]; }
        if(!Bounds(a,b,lo,hi)) return true;
        if(tree.childCount)
        {
            const int first=tree.u.firstChildIndex;
            if(first<0 || uint64_t(first)+tree.childCount>unsigned(map->aabbTreeCount)) return false;
            for(unsigned j=0;j<tree.childCount;++j)
                if(!Terrain(unsigned(first)+j,a,b,mask,r,depth+1)) return false;
            return true;
        }
        const int pi=tree.u.partitionIndex;
        if(pi<0 || pi>=map->partitionCount) return false;
        const auto &part=map->partitions[pi];
        const unsigned count=static_cast<unsigned char>(part.triCount);
        if(part.firstTri<0 || uint64_t(part.firstTri)+count>unsigned(map->triCount)) return false;
        float delta[3]; Sub(b,a,delta);
        for(unsigned t=0;t<count;++t)
        {
            const auto *idx=map->triIndices+3*(size_t(part.firstTri)+t);
            if(idx[0]>=map->vertCount || idx[1]>=map->vertCount || idx[2]>=map->vertCount) return false;
            const auto *v0=map->verts[idx[0]].v,*v1=map->verts[idx[1]].v,*v2=map->verts[idx[2]].v;
            float e1[3],e2[3],normal[3],from[3];
            Sub(v2,v0,e2); Sub(v1,v0,e1); Cross(e2,e1,normal); Sub(v0,a,from);
            const float denom=Dot(delta,normal);
            if(denom>=0) continue;
            const float tHit=Dot(from,normal)/denom;
            if(tHit<0 || tHit>=r.fraction) continue;
            float point[3],edge[3],rel[3],cross[3];
            for(int j=0;j<3;++j) point[j]=a[j]+delta[j]*tHit;
            const float *verts[3]={v0,v1,v2};
            bool in=true;
            for(int j=0;j<3;++j)
            {
                Sub(verts[(j+1)%3],verts[j],edge); Sub(point,verts[j],rel); Cross(edge,rel,cross);
                if(Dot(cross,normal)>0) { in=false; break; }
            }
            if(in) { r.hit=true; r.fraction=tHit; r.startInside=false; r.kind=Kind::Terrain; r.index=unsigned(part.firstTri)+t; }
        }
        return true;
    }
    bool Leaf(unsigned index,const float *a,const float *b,unsigned mask,Result &r) const
    {
        if(index>=map->numLeafs) return false;
        const auto &leaf=map->leafs[index];
        if((unsigned(leaf.brushContents)&mask) && Bounds(a,b,leaf.mins,leaf.maxs))
        {
            // Node offsets are relative to the current native leaf-brush node.
            std::array<unsigned,1024> stack{}; size_t n=0,steps=0;
            if(leaf.leafBrushNode<=0) return false;
            stack[n++]=unsigned(leaf.leafBrushNode);
            while(n)
            {
                if(++steps>map->leafbrushNodesCount*2ull || stack[n-1]>=map->leafbrushNodesCount) return false;
                const unsigned ni=stack[--n]; const auto &node=map->leafbrushNodes[ni];
                if(!(unsigned(node.contents)&mask)) continue;
                if(node.leafBrushCount>0)
                {
                    const auto *p=node.data.leaf.brushes;
                    if(!Contains(map->leafbrushes,map->numLeafBrushes,p,unsigned(node.leafBrushCount))) return false;
                    for(int j=0;j<node.leafBrushCount;++j) if(!Brush(p[j],a,b,mask,r)) return false;
                }
                else
                {
                    const unsigned axis=static_cast<unsigned char>(node.axis);
                    if(axis>=3 || n+3>stack.size()) return false;
                    const auto &c=node.data.children;
                    const float mn=std::min(a[axis],b[axis])-c.dist,mx=std::max(a[axis],b[axis])-c.dist;
                    if(node.leafBrushCount<0) stack[n++]=ni+1;
                    if(mn<=0.125f-c.range) stack[n++]=ni+c.childOffset[1];
                    if(mx>=c.range-0.125f) stack[n++]=ni+c.childOffset[0];
                }
            }
        }
        if(unsigned(leaf.terrainContents)&mask)
        {
            if(uint64_t(leaf.firstCollAabbIndex)+leaf.collAabbCount>unsigned(map->aabbTreeCount)) return false;
            for(unsigned j=0;j<leaf.collAabbCount;++j)
                if(!Terrain(leaf.firstCollAabbIndex+j,a,b,mask,r,0)) return false;
        }
        return true;
    }
};

T5SpatialQuery::T5SpatialQuery():impl(std::make_unique<Impl>()) {}
T5SpatialQuery::~T5SpatialQuery()=default;
bool T5SpatialQuery::Ready() const { return impl && impl->map && bool(impl->view); }
bool T5SpatialQuery::Prepare(const DBT5AssetView &view,std::string &error)
{
    impl=std::make_unique<Impl>();
    const auto *m=view.As<T5::clipMap_t>();
    if(!view || !ReadableRange(m,sizeof(*m)) || m->planeCount<=0 || m->triCount<0 ||
       m->partitionCount<0 || m->aabbTreeCount<0 || !m->numNodes || !m->numLeafs ||
       !Array(m->planes,m->planeCount) || !Array(m->nodes,m->numNodes) ||
       !Array(m->leafs,m->numLeafs) || !Array(m->leafbrushNodes,m->leafbrushNodesCount) ||
       !Array(m->leafbrushes,m->numLeafBrushes) || !Array(m->brushes,m->numBrushes) ||
       !Array(m->brushsides,m->numBrushSides) || !Array(m->materials,m->numMaterials) ||
       !Array(m->aabbTrees,m->aabbTreeCount) || !Array(m->partitions,m->partitionCount) ||
       !Array(m->verts,m->vertCount) || !Array(m->triIndices,size_t(m->triCount)*3) ||
       !Array(m->cmodels,m->numSubModels) || m->numSubModels>=4095)
    { error="Invalid native T5 clipmap arrays"; return false; }
    // The zone retains these arrays unchanged until the view is released.
    // Validate separately allocated leaf lists once, and retain failures so
    // an invalid list still fails if a trace actually visits it.
    impl->validLeafLists.resize(m->leafbrushNodesCount);
    for(unsigned i=0;i<m->leafbrushNodesCount;++i)
    {
        const auto &node=m->leafbrushNodes[i];
        if(node.leafBrushCount>0 && unsigned(node.leafBrushCount)<=m->numBrushes &&
           Array(node.data.leaf.brushes,unsigned(node.leafBrushCount)))
            impl->validLeafLists[i]=1;
    }
    impl->validStaticList=Array(m->staticModelList,m->numStaticModels);
    if(impl->validStaticList)
    {
        std::vector<T5StaticBvh::Bounds> bounds;
        bounds.reserve(m->numStaticModels);
        for(unsigned i=0;i<m->numStaticModels;++i)
        {
            T5StaticBvh::Bounds b;
            std::copy_n(m->staticModelList[i].absmin,3,b.lo.begin());
            std::copy_n(m->staticModelList[i].absmax,3,b.hi.begin());
            bounds.push_back(b);
        }
        // Invalid bounds retain the original linear traversal.
        impl->staticBvh.Build(bounds);
    }
    impl->verifyStaticBvh=std::getenv("JSG_T5_VERIFY_BVH")!=nullptr;
    const char *traversal=std::getenv("JSG_T5_STATIC_TRAVERSAL");
    impl->linearTraversal=traversal && std::string(traversal)=="linear";
    impl->view=view; impl->map=m; return true;
}
T5SpatialQuery::Result T5SpatialQuery::Sight(const float *a,const float *b,unsigned mask) const
{
    Result r;
    if(!impl->map || !a || !b) return r;
    for(int j=0;j<3;++j) if(!std::isfinite(a[j]) || !std::isfinite(b[j])) return r;
    const auto *m=impl->map;
    std::array<int,1024> stack{}; size_t n=0,steps=0; stack[n++]=0;
    while(n)
    {
        if(++steps>m->numNodes*2ull+1) return r;
        const int index=stack[--n];
        if(index<0)
        {
            if(!impl->Leaf(unsigned(-1ll-index),a,b,mask,r)) return Result{};
            continue;
        }
        if(unsigned(index)>=m->numNodes || n+2>stack.size()) return Result{};
        const auto &node=m->nodes[index];
        if(!Contains(m->planes,size_t(m->planeCount),node.plane)) return Result{};
        const float x=Dot(a,node.plane->normal.v)-node.plane->dist;
        const float y=Dot(b,node.plane->normal.v)-node.plane->dist;
        if(std::max(x,y)>=-0.125f) stack[n++]=node.children[0];
        if(std::min(x,y)<=0.125f) stack[n++]=node.children[1];
    }
    r.valid=true; return r;
}

namespace
{
    using namespace T5Sweep;
    bool Overlap(V a,V b,V e,const float *lo,const float *hi)
    {
        for(int i=0;i<3;++i)
            if(std::max(a[i],b[i])+e[i]<lo[i] || std::min(a[i],b[i])-e[i]>hi[i]) return false;
        return true;
    }
    V Axis(int i,float s) { return {i==0?s:0,i==1?s:0,i==2?s:0}; }
    bool TriangleRelevant(V a,V b,V ext,V p,V normal)
    {
        // Retain initial overlap tests, including stationary queries and
        // motion out of a surface. Reject crossings from the back.
        V n=Unit(normal);
        if(Length(n)<0.5f) return false;
        float d=T5Sweep::Dot(a-p,n),r=Radius(n,ext);
        if(d < -r) return false;
        return d<r || T5Sweep::Dot(b-a,n)<0;
    }
    bool SweepBrush(const T5::clipMap_t *m,unsigned index,V a,V b,V ext,unsigned mask,Hit &hit,bool capsule)
    {
        if(index>=m->numBrushes) return false;
        const auto &br=m->brushes[index];
        if(!(unsigned(br.contents)&mask) || !Overlap(a,b,ext,br.mins,br.maxs)) return true;
        Convex clip;
        for(int i=0;i<3;++i)
        {
            float support=capsule?CapsuleSupport(Axis(i,1),ext):ext[i];
            if(!clip.Plane(br.mins[i]-support-a[i],br.mins[i]-support-b[i],Axis(i,-1),unsigned(br.axial_sflags[0][i])) ||
               !clip.Plane(a[i]-br.maxs[i]-support,b[i]-br.maxs[i]-support,Axis(i,1),unsigned(br.axial_sflags[1][i]))) return true;
        }
        if(br.numsides && !Contains(m->brushsides,m->numBrushSides,br.sides,br.numsides)) return false;
        for(unsigned i=0;i<br.numsides;++i)
        {
            const auto &side=br.sides[i]; const auto *p=side.plane;
            if(!Contains(m->planes,size_t(m->planeCount),p)) return false;
            V n=Read(p->normal.v); float d=p->dist+(capsule?CapsuleSupport(n,ext):Radius(n,ext));
            if(!clip.Plane(T5Sweep::Dot(n,a)-d,T5Sweep::Dot(n,b)-d,n,unsigned(side.sflags))) return true;
        }
        clip.Finish(hit,unsigned(br.contents),index,Hit::Kind::Brush); return true;
    }
    bool SweepTree(const T5::clipMap_t *m,unsigned index,V a,V b,V ext,unsigned mask,Hit &hit,unsigned depth,T5SpatialQuery::SweepStats *stats,bool capsule)
    {
        if(stats) ++stats->terrainNodes;
        if(depth>128 || index>=unsigned(m->aabbTreeCount)) return false;
        const auto &tree=m->aabbTrees[index];
        if(tree.materialIndex>=m->numMaterials) return false;
        const auto &mat=m->materials[tree.materialIndex];
        if(!(unsigned(mat.contentFlags)&mask)) return true;
        for(int i=0;i<3;++i)
            if(std::min(a[i],b[i])-ext[i]>tree.origin[i]+tree.halfSize[i] ||
               std::max(a[i],b[i])+ext[i]<tree.origin[i]-tree.halfSize[i]) return true;
        if(tree.childCount)
        {
            int first=tree.u.firstChildIndex;
            if(first<0 || uint64_t(first)+tree.childCount>unsigned(m->aabbTreeCount)) return false;
            for(unsigned i=0;i<tree.childCount;++i)
                if(!SweepTree(m,unsigned(first)+i,a,b,ext,mask,hit,depth+1,stats,capsule)) return false;
            return true;
        }
        int pi=tree.u.partitionIndex;
        if(pi<0 || pi>=m->partitionCount) return false;
        const auto &part=m->partitions[pi]; unsigned count=static_cast<unsigned char>(part.triCount);
        if(part.firstTri<0 || uint64_t(part.firstTri)+count>unsigned(m->triCount)) return false;
        for(unsigned t=0;t<count;++t)
        {
            if(stats) ++stats->terrainTriangles;
            const auto *idx=m->triIndices+3*(size_t(part.firstTri)+t);
            if(idx[0]>=m->vertCount || idx[1]>=m->vertCount || idx[2]>=m->vertCount) return false;
            V p=Read(m->verts[idx[0]].v),q=Read(m->verts[idx[1]].v),r=Read(m->verts[idx[2]].v);
            // Native sight queries use this winding for the front face.
            V normal=Cross(r-p,q-p);
            if(!TriangleRelevant(a,b,ext,p,normal)) continue;
            if(capsule) CapsuleTriangle(a,b,ext,p,q,r,normal,hit,unsigned(mat.surfaceFlags),unsigned(mat.contentFlags),unsigned(part.firstTri)+t,Hit::Kind::Terrain);
            else Triangle(a,b,ext,p,q,r,hit,unsigned(mat.surfaceFlags),unsigned(mat.contentFlags),unsigned(part.firstTri)+t,Hit::Kind::Terrain);
        }
        return true;
    }
    bool SweepLeafData(const std::vector<uint8_t> &validLists,const T5::clipMap_t *m,const T5::cLeaf_s &leaf,V a,V b,V ext,unsigned mask,Hit &hit,T5SpatialQuery::SweepStats *stats,bool capsule)
    {
        if(!Overlap(a,b,ext,leaf.mins,leaf.maxs)) return true;
        if(unsigned(leaf.brushContents)&mask)
        {
            if(leaf.leafBrushNode<=0) return false;
            std::array<unsigned,1024> stack{}; size_t n=0,steps=0; stack[n++]=unsigned(leaf.leafBrushNode);
            while(n)
            {
                if(++steps>m->leafbrushNodesCount*2ull || stack[n-1]>=m->leafbrushNodesCount) return false;
                unsigned ni=stack[--n]; const auto &node=m->leafbrushNodes[ni];
                if(stats) ++stats->leafNodes;
                if(!(unsigned(node.contents)&mask)) continue;
                if(node.leafBrushCount>0)
                {
                    auto *p=node.data.leaf.brushes;
                    // Inline-model leaf lists may be separately allocated by
                    // the native zone reader. Validate the retained range and
                    // each brush index rather than requiring an offset into
                    // the world leafbrush array.
                    if(ni>=validLists.size() || !validLists[ni]) return false;
                    for(int j=0;j<node.leafBrushCount;++j)
                    {
                        auto start=stats?std::chrono::steady_clock::now():std::chrono::steady_clock::time_point{};
                        bool ok=SweepBrush(m,p[j],a,b,ext,mask,hit,capsule);
                        if(stats) { ++stats->brushes; stats->brushMs+=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count(); }
                        if(!ok) return false;
                    }
                }
                else
                {
                    unsigned axis=static_cast<unsigned char>(node.axis);
                    if(axis>=3 || n+3>stack.size()) return false;
                    const auto &c=node.data.children;
                    if(node.leafBrushCount<0) stack[n++]=ni+1;
                    if(std::min(a[axis],b[axis])-ext[axis]-c.dist<=0.125f-c.range) stack[n++]=ni+c.childOffset[1];
                    if(std::max(a[axis],b[axis])+ext[axis]-c.dist>=c.range-0.125f) stack[n++]=ni+c.childOffset[0];
                }
            }
        }
        if(unsigned(leaf.terrainContents)&mask)
        {
            if(uint64_t(leaf.firstCollAabbIndex)+leaf.collAabbCount>unsigned(m->aabbTreeCount)) return false;
            for(unsigned j=0;j<leaf.collAabbCount;++j)
            {
                auto start=stats?std::chrono::steady_clock::now():std::chrono::steady_clock::time_point{};
                bool ok=SweepTree(m,leaf.firstCollAabbIndex+j,a,b,ext,mask,hit,0,stats,capsule);
                if(stats) stats->terrainMs+=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();
                if(!ok) return false;
            }
        }
        return true;
    }
    bool SweepLeaf(const std::vector<uint8_t> &validLists,const T5::clipMap_t *m,unsigned index,V a,V b,V ext,unsigned mask,Hit &hit,T5SpatialQuery::SweepStats *stats,bool capsule)
    {
        return index<m->numLeafs && SweepLeafData(validLists,m,m->leafs[index],a,b,ext,mask,hit,stats,capsule);
    }
    std::shared_ptr<const T5StaticTriangles> StaticTriangles(T5StaticCache &cache,
        const T5::clipMap_t *m,unsigned index,unsigned mask,bool *cacheHit=nullptr)
    {
        const uint64_t key=(uint64_t(mask)<<32)|index;
        std::lock_guard<std::mutex> lock(cache.mutex);
        const auto found=cache.entries.find(key);
        if(found!=cache.entries.end()) { if(cacheHit) *cacheHit=true; return found->second; }
        if(cacheHit) *cacheHit=false;
        const auto &s=m->staticModelList[index];
        const auto *model=s.xmodel;
        if(!Array(model,1) || model->numCollSurfs<0 || !Array(model->collSurfs,size_t(model->numCollSurfs))) return {};
        if(!model->numCollSurfs && model->numCollmaps && (unsigned(model->contents)&mask)) return {};
        V u{s.invScaledAxis[0][0],s.invScaledAxis[1][0],s.invScaledAxis[2][0]};
        V v{s.invScaledAxis[0][1],s.invScaledAxis[1][1],s.invScaledAxis[2][1]};
        V w{s.invScaledAxis[0][2],s.invScaledAxis[1][2],s.invScaledAxis[2][2]};
        V test;
        if(!LocalToWorld({},Read(s.origin),u,v,w,test)) return {};
        auto result=std::make_shared<T5StaticTriangles>();
        for(int j=0;j<model->numCollSurfs;++j)
        {
            const auto &surf=model->collSurfs[j];
            if(!(unsigned(surf.contents)&mask)) continue;
            ++result->surfaces;
            if(surf.numCollTris<0 || !Array(surf.collTris,size_t(surf.numCollTris))) return {};
            for(int k=0;k<surf.numCollTris;++k)
            {
                const auto &t=surf.collTris[k]; V n=Read(t.plane),sv=Read(t.svec),tv=Read(t.tvec);
                float d=T5Sweep::Dot(n,Cross(sv,tv));
                if(std::abs(d)<0.000001f) { ++result->rejected; continue; }
                auto point=[&](float x,float y,V &out)
                {
                    V local=(Cross(sv,tv)*t.plane[3]+Cross(tv,n)*(t.svec[3]+x)+Cross(n,sv)*(t.tvec[3]+y))*(1/d);
                    return LocalToWorld(local,Read(s.origin),u,v,w,out);
                };
                V p,q,r;
                if(!point(0,0,p) || !point(1,0,q) || !point(0,1,r)) return {};
                V wn=Cross(q-p,r-p);
                V expected=u*n.x+v*n.y+w*n.z;
                if(T5Sweep::Dot(wn,expected)<0) wn=wn*(-1);
                result->triangles.push_back({p,q,r,wn,unsigned(surf.surfFlags),unsigned(surf.contents)});
            }
        }
        cache.entries.emplace(key,result);
        return result;
    }
    bool SweepStatics(T5StaticCache &cache,bool validStaticList,const T5::clipMap_t *m,V a,V b,V ext,unsigned mask,Hit &hit,T5SpatialQuery::SweepStats *stats,bool capsule,const T5StaticBvh *bvh)
    {
        if(!validStaticList) return false;
        std::vector<unsigned> candidates;
        if(bvh && bvh->Ready())
        {
            const auto generation=stats?std::chrono::steady_clock::now():std::chrono::steady_clock::time_point{};
            T5StaticBvh::Bounds query;
            for(unsigned j=0;j<3;++j)
            {
                query.lo[j]=std::min(a[j],b[j])-ext[j];
                query.hi[j]=std::max(a[j],b[j])+ext[j];
            }
            bool finite=true;
            for(unsigned j=0;j<3;++j) finite=finite && std::isfinite(query.lo[j]) && std::isfinite(query.hi[j]);
            if(finite) bvh->Query(query,candidates,stats?&stats->bvhNodes:nullptr);
            else bvh=nullptr;
            if(stats) stats->candidateGenerationMs+=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-generation).count();
        }
        else bvh=nullptr;
        const unsigned count=bvh?unsigned(candidates.size()):m->numStaticModels;
        for(unsigned cursor=0;cursor<count;++cursor)
        {
            const unsigned i=bvh?candidates[cursor]:cursor;
            if(stats) ++stats->staticEnumerated;
            const auto &s=m->staticModelList[i];
            if(!Overlap(a,b,ext,s.absmin,s.absmax)) continue;
            auto candidateStart=stats?std::chrono::steady_clock::now():std::chrono::steady_clock::time_point{};
            if(stats) ++stats->staticCandidates;
            bool cacheHit=false;
            const auto cacheStart=stats?std::chrono::steady_clock::now():std::chrono::steady_clock::time_point{};
            const auto triangles=StaticTriangles(cache,m,i,mask,&cacheHit);
            if(!triangles) return false;
            if(stats)
            {
                if(!cacheHit) stats->reconstructionMs+=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-cacheStart).count();
                if(cacheHit) ++stats->cacheHits; else ++stats->cacheMisses;
                stats->staticSurfaces+=triangles->surfaces;
                stats->staticRejected+=triangles->rejected;
                stats->staticTriangles+=unsigned(triangles->triangles.size())+triangles->rejected;
            }
            const auto triangleStart=stats?std::chrono::steady_clock::now():std::chrono::steady_clock::time_point{};
            for(const auto &t:triangles->triangles)
            {
                if(!TriangleRelevant(a,b,ext,t.p,t.normal)) { if(stats) ++stats->staticRejected; continue; }
                float previous=hit.fraction; bool wasSolid=hit.startSolid;
                if(capsule) CapsuleTriangle(a,b,ext,t.p,t.q,t.r,t.normal,hit,t.surface,t.contents,i,Hit::Kind::StaticModel);
                else Triangle(a,b,ext,t.p,t.q,t.r,hit,t.surface,t.contents,i,Hit::Kind::StaticModel);
                if(stats && (hit.fraction<previous || (!wasSolid && hit.startSolid))) ++stats->staticContacts;
            }
            if(stats)
            {
                stats->triangleMs+=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-triangleStart).count();
                stats->staticCandidateMs+=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-candidateStart).count();
            }
        }
        return true;
    }

    void BenchmarkStatics(const T5::clipMap_t *m,V a,V b,V ext,
                          unsigned mask,const Hit &initial,bool capsule,const T5StaticBvh &bvh,bool valid)
    {
        static const char *path=std::getenv("JSG_T5_BENCH_STATIC_CSV");
        if(!path || !*path || !valid || !bvh.Ready()) return;
        static std::atomic<unsigned> calls{0};
        const unsigned call=calls.fetch_add(1,std::memory_order_relaxed);
        if(call%256 || call/256>=24) return;
        using Clock=std::chrono::steady_clock;
        auto ms=[](Clock::time_point start) { return std::chrono::duration<double,std::milli>(Clock::now()-start).count(); };
        T5StaticBvh::Bounds query;
        for(unsigned j=0;j<3;++j) { query.lo[j]=std::min(a[j],b[j])-ext[j]; query.hi[j]=std::max(a[j],b[j])+ext[j]; }
        std::vector<unsigned> accelerated,linear;
        double bgen=0,lgen=0;
        auto generateB=[&] { auto t=Clock::now(); bvh.Query(query,accelerated); bgen=ms(t); };
        auto generateL=[&] { auto t=Clock::now();
            for(unsigned i=0;i<m->numStaticModels;++i)
                if(Overlap(a,b,ext,m->staticModelList[i].absmin,m->staticModelList[i].absmax)) linear.push_back(i);
            lgen=ms(t); };
        if((call/256)&1) { generateB(); generateL(); } else { generateL(); generateB(); }
        T5StaticCache bc,lc;
        for(unsigned phase=0;phase<3;++phase)
        {
            // Separate empty caches for the first pass, then alternate order
            // with identical input and independently warmed caches.
            const bool firstBvh=((call/256*1103515245u+phase*12345u)>>8)&1u;
            Hit bh=initial,lh=initial; bool bv=false,lv=false; double bm=0,lm=0;
            auto runB=[&] { auto t=Clock::now(); bv=SweepStatics(bc,valid,m,a,b,ext,mask,bh,nullptr,capsule,&bvh); bm=ms(t); };
            auto runL=[&] { auto t=Clock::now(); lv=SweepStatics(lc,valid,m,a,b,ext,mask,lh,nullptr,capsule,nullptr); lm=ms(t); };
            if(firstBvh) { runB(); runL(); } else { runL(); runB(); }
            const bool same=bv==lv && bh.fraction==lh.fraction && bh.normal.x==lh.normal.x &&
                bh.normal.y==lh.normal.y && bh.normal.z==lh.normal.z && bh.startSolid==lh.startSolid &&
                bh.allSolid==lh.allSolid && bh.surface==lh.surface && bh.contents==lh.contents &&
                bh.index==lh.index && bh.kind==lh.kind && accelerated==linear;
            T5SpatialQuery::SweepStats bs{},ls{}; Hit bx=initial,lx=initial;
            SweepStatics(bc,valid,m,a,b,ext,mask,bx,&bs,capsule,&bvh);
            SweepStatics(lc,valid,m,a,b,ext,mask,lx,&ls,capsule,nullptr);
            static std::mutex output;
            std::lock_guard<std::mutex> lock(output);
            const bool exists=std::ifstream(path,std::ios::binary).good();
            std::ofstream out(path,std::ios::app);
            if(!exists) out<<"sample,phase,first,mask,candidates,match,bvh_ms,linear_ms,bvh_generation_ms,linear_generation_ms,bvh_triangle_ms,linear_triangle_ms\n";
            out<<call/256<<','<<phase<<','<<(firstBvh?"bvh":"linear")<<','<<mask<<','<<linear.size()<<','<<same<<','
               <<bm<<','<<lm<<','<<bgen<<','<<lgen<<','<<bs.triangleMs<<','<<ls.triangleMs<<'\n';
        }
    }
}

bool T5SpatialQuery::Sweep(const float *start,const float *end,const float *mins,const float *maxs,
                           unsigned mask,T5Sweep::Hit &hit,SweepStats *stats,bool capsule) const
{
    using Clock=std::chrono::steady_clock;
    auto begin=stats?Clock::now():Clock::time_point{};
    if(stats) *stats={};
    hit={};
    if(!impl->map || !start || !end || !mins || !maxs) return false;
    for(int i=0;i<3;++i)
        if(!std::isfinite(start[i]) || !std::isfinite(end[i]) || !std::isfinite(mins[i]) ||
           !std::isfinite(maxs[i]) || mins[i]>maxs[i]) return false;
    using namespace T5Sweep;
    V center=(Read(mins)+Read(maxs))*0.5f,ext=(Read(maxs)-Read(mins))*0.5f;
    if(capsule) ext.y=std::max(ext.y,CapsuleRadius(ext)); // conservative traversal bounds
    V a=Read(start)+center,b=Read(end)+center;
    const auto *m=impl->map;
    std::array<int,1024> stack{}; size_t n=0,steps=0; stack[n++]=0;
    while(n)
    {
        if(++steps>m->numNodes*2ull+1) return false;
        int index=stack[--n];
        if(index<0) { if(!SweepLeaf(impl->validLeafLists,m,unsigned(-1ll-index),a,b,ext,mask,hit,stats,capsule)) return false; continue; }
        if(stats) ++stats->bspNodes;
        if(unsigned(index)>=m->numNodes || n+2>stack.size()) return false;
        const auto &node=m->nodes[index];
        if(!Contains(m->planes,size_t(m->planeCount),node.plane)) return false;
        V normal=Read(node.plane->normal.v); float radius=Radius(normal,ext)+0.125f;
        float x=T5Sweep::Dot(a,normal)-node.plane->dist,y=T5Sweep::Dot(b,normal)-node.plane->dist;
        if(std::max(x,y)>=-radius) stack[n++]=node.children[0];
        if(std::min(x,y)<=radius) stack[n++]=node.children[1];
    }
    auto phase=stats?Clock::now():Clock::time_point{};
    const T5Sweep::Hit beforeStatics=hit;
    bool valid=SweepStatics(impl->staticCache,impl->validStaticList,m,a,b,ext,mask,hit,stats,capsule,
                            impl->linearTraversal?nullptr:&impl->staticBvh);
    const auto acceleratedEnd=stats?Clock::now():Clock::time_point{};
    BenchmarkStatics(m,a,b,ext,mask,beforeStatics,capsule,impl->staticBvh,impl->validStaticList);
    if(impl->verifyStaticBvh && impl->staticBvh.Ready())
    {
        T5Sweep::Hit reference=beforeStatics;
        const auto referenceStart=Clock::now();
        const bool referenceValid=SweepStatics(impl->staticCache,impl->validStaticList,m,a,b,ext,mask,reference,nullptr,capsule,nullptr);
        if(stats && !stats->cacheMisses)
        {
            stats->referenceMeasured=true;
            stats->referenceStaticMs=std::chrono::duration<double,std::milli>(Clock::now()-referenceStart).count();
        }
        const auto &x=hit; const auto &y=reference;
        if(valid!=referenceValid || x.fraction!=y.fraction || x.normal.x!=y.normal.x ||
           x.normal.y!=y.normal.y || x.normal.z!=y.normal.z || x.startSolid!=y.startSolid ||
           x.allSolid!=y.allSolid || x.surface!=y.surface || x.contents!=y.contents ||
           x.index!=y.index || x.kind!=y.kind)
        {
            std::fprintf(stderr,"T5 static BVH differs from linear traversal\n");
            return false;
        }
    }
    if(stats)
    {
        auto now=acceleratedEnd;
        stats->totalMs=std::chrono::duration<double,std::milli>(now-begin).count();
        stats->staticMs=std::chrono::duration<double,std::milli>(now-phase).count();
    }
    return valid;
}

bool T5SpatialQuery::SweepModel(unsigned model,const float *start,const float *end,const float *mins,
                                const float *maxs,unsigned mask,T5Sweep::Hit &hit,bool capsule) const
{
    hit={};
    const auto *m=impl->map;
    if(!m || !model || model>=m->numSubModels || !Array(m->cmodels,m->numSubModels) ||
       !start || !end || !mins || !maxs) return false;
    for(int i=0;i<3;++i)
        if(!std::isfinite(start[i]) || !std::isfinite(end[i]) || !std::isfinite(mins[i]) ||
           !std::isfinite(maxs[i]) || mins[i]>maxs[i]) return false;
    using namespace T5Sweep;
    const V center=(Read(mins)+Read(maxs))*0.5f,ext=(Read(maxs)-Read(mins))*0.5f;
    V broad=ext;
    if(capsule) broad.y=std::max(broad.y,CapsuleRadius(ext));
    return SweepLeafData(impl->validLeafLists,m,m->cmodels[model].leaf,Read(start)+center,Read(end)+center,broad,mask,hit,nullptr,capsule);
}

bool T5SpatialQuery::SurveyStaticModels(const std::string &output,unsigned mask,unsigned maxModels,std::string &error) const
{
    if(!impl->map || !Array(impl->map->staticModelList,impl->map->numStaticModels))
    { error="Static model list unavailable"; return false; }
    std::ofstream out(output,std::ios::trunc);
    if(!out) { error="Cannot open static model survey"; return false; }
    out<<"model_index,model_name,model_contents,collision_surfaces,collision_maps,mins_x,mins_y,mins_z,maxs_x,maxs_y,maxs_z,axis,direction,start_x,start_y,start_z,end_x,end_y,end_z,valid,fraction,hit_kind,hit_index,nx,ny,nz,contents,surface,startsolid,allsolid,broad_candidates,surfaces_tested,triangles_tested,triangles_rejected,contacts\n";
    const float lo[3]={-1,-1,-1},hi[3]={1,1,1}; unsigned selected=0;
    for(unsigned i=0;i<impl->map->numStaticModels && selected<maxModels;++i)
    {
        const auto &s=impl->map->staticModelList[i]; auto *model=s.xmodel;
        if(!Array(model,1) || !model->numCollSurfs || model->numCollSurfs<0 || !(unsigned(model->contents)&mask)) continue;
        std::string name;
        if(model->name) for(size_t n=0;n<256 && ReadableRange(model->name+n,1) && model->name[n];++n)
        { char c=model->name[n]; name+=(c==',' || c=='\n' || c=='\r')?'_':c; }
        ++selected;
        for(int axis=0;axis<3;++axis) for(int direction:{-1,1})
        {
            float start[3],end[3];
            for(int j=0;j<3;++j) start[j]=end[j]=(s.absmin[j]+s.absmax[j])*0.5f;
            start[axis]=(direction<0?s.absmin[axis]-8:s.absmax[axis]+8);
            T5Sweep::Hit hit; SweepStats stats;
            bool ok=Sweep(start,end,lo,hi,mask,hit,&stats);
            out<<i<<','<<name<<','<<unsigned(model->contents)<<','<<model->numCollSurfs<<','<<unsigned(model->numCollmaps)<<','
               <<s.absmin[0]<<','<<s.absmin[1]<<','<<s.absmin[2]<<','<<s.absmax[0]<<','<<s.absmax[1]<<','<<s.absmax[2]<<','
               <<axis<<','<<direction<<','<<start[0]<<','<<start[1]<<','<<start[2]<<','<<end[0]<<','<<end[1]<<','<<end[2]<<','
               <<ok<<','<<hit.fraction<<','<<int(hit.kind)<<','<<hit.index<<','<<hit.normal.x<<','<<hit.normal.y<<','<<hit.normal.z<<','
               <<hit.contents<<','<<hit.surface<<','<<hit.startSolid<<','<<hit.allSolid<<','<<stats.staticCandidates<<','<<stats.staticSurfaces<<','
               <<stats.staticTriangles<<','<<stats.staticRejected<<','<<stats.staticContacts<<'\n';
        }
    }
    if(!out) { error="Static model survey write failed"; return false; }
    return true;
}
