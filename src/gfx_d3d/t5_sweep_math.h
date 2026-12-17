#pragma once
#include <algorithm>
#include <cmath>

// Geometry for native clipmap queries. Coordinates are world-space box centers.
namespace T5Sweep
{
    struct V
    {
        float x=0,y=0,z=0;
        float operator[](int i) const { return i==0?x:i==1?y:z; }
    };
    inline V operator+(V a,V b) { return {a.x+b.x,a.y+b.y,a.z+b.z}; }
    inline V operator-(V a,V b) { return {a.x-b.x,a.y-b.y,a.z-b.z}; }
    inline V operator*(V a,float s) { return {a.x*s,a.y*s,a.z*s}; }
    inline float Dot(V a,V b) { return a.x*b.x+a.y*b.y+a.z*b.z; }
    inline V Cross(V a,V b) { return {a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x}; }
    inline V Read(const float *p) { return {p[0],p[1],p[2]}; }
    inline float Radius(V n,V e) { return std::abs(n.x)*e.x+std::abs(n.y)*e.y+std::abs(n.z)*e.z; }
    inline float Length(V v) { return std::sqrt(Dot(v,v)); }
    inline V Unit(V v) { float l=Length(v); return l>0?v*(1/l):V{}; }
    // Rows map world offsets to local coordinates.
    inline bool LocalToWorld(V local,V origin,V u,V v,V w,V &world)
    {
        float det=Dot(u,Cross(v,w));
        if(!std::isfinite(det) || std::abs(det)<0.000001f) return false;
        world=origin+(Cross(v,w)*local.x+Cross(w,u)*local.y+Cross(u,v)*local.z)*(1/det);
        return std::isfinite(world.x) && std::isfinite(world.y) && std::isfinite(world.z);
    }
    struct Hit
    {
        float fraction=1;
        V normal{};
        bool startSolid=false,allSolid=false;
        unsigned surface=0,contents=0,index=0;
        enum class Kind { None,Brush,Terrain,StaticModel } kind=Kind::None;
    };
    // Intersect the motion interval with the inside of a convex set of planes.
    struct Convex
    {
        float enter=-1,leave=1;
        bool startOutside=false,endOutside=false;
        V normal{};
        unsigned surface=0;
        bool Plane(float start,float end,V n,unsigned flags)
        {
            // A point on a plane is touching, not penetrating. A parallel
            // trajectory on that plane never enters the convex interior.
            startOutside |= start>=0;
            endOutside |= end>=0;
            if(start>=0 && end>=start) return false;
            if(start<0 && end<0) return true;
            if(start>end)
            {
                float t=(std::max)(0.f,(start-0.125f)/(start-end));
                if(t>enter) { enter=t; normal=n; surface=flags; }
            }
            else leave=(std::min)(leave,(start+0.125f)/(start-end));
            return true;
        }
        void Finish(Hit &hit,unsigned contents,unsigned index,Hit::Kind kind) const
        {
            if(!startOutside)
            {
                hit.startSolid=true;
                if(!endOutside) { hit.allSolid=true; hit.fraction=0; hit.kind=kind; hit.index=index; hit.contents=contents; }
                return;
            }
            if(enter<leave && enter>=-1 && (std::max)(0.f,enter)<hit.fraction)
            {
                hit.fraction=(std::max)(0.f,enter); hit.normal=normal; hit.surface=surface;
                hit.contents=contents; hit.index=index; hit.kind=kind;
            }
        }
    };
    // Separating axes for a translating AABB and a triangle. Degenerate axes are ignored.
    inline bool Triangle(V a,V b,V extent,V p,V q,V r,Hit &hit,unsigned surface,
                         unsigned contents,unsigned index,Hit::Kind kind)
    {
        const V edges[]={q-p,r-q,p-r};
        const V basis[]={{1,0,0},{0,1,0},{0,0,1}};
        Convex clip;
        auto axis=[&](V n)
        {
            float len=Length(n);
            if(len<0.00001f) return true;
            n=n*(1/len);
            float lo=(std::min)({Dot(n,p),Dot(n,q),Dot(n,r)})-Radius(n,extent);
            float hi=(std::max)({Dot(n,p),Dot(n,q),Dot(n,r)})+Radius(n,extent);
            return clip.Plane(Dot(n,a)-hi,Dot(n,b)-hi,n,surface) &&
                   clip.Plane(lo-Dot(n,a),lo-Dot(n,b),n*(-1),surface);
        };
        if(!axis(Cross(edges[0],edges[1]))) return false;
        for(V n:basis) if(!axis(n)) return false;
        for(V e:edges) for(V n:basis) if(!axis(Cross(e,n))) return false;
        clip.Finish(hit,contents,index,kind);
        return true;
    }
}
