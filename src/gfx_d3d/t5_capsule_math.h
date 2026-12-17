#pragma once
#include "t5_sweep_math.h"

namespace T5Sweep
{
    // JSG's upright capsule has a vertical segment and a spherical radius.
    inline float CapsuleRadius(V e) { return std::min(e.x,e.z); }
    inline float CapsuleSupport(V n,V e)
    {
        float r=CapsuleRadius(e);
        return r*Length(n)+(e.z-r)*std::abs(n.z);
    }
    inline V ClosestSegment(V p,V a,V b)
    {
        V d=b-a;
        float dd=Dot(d,d);
        return a+d*(dd>1e-12f?std::clamp(Dot(p-a,d)/dd,0.f,1.f):0.f);
    }
    // Closest points of two segments, including degenerate segments.
    inline void SegmentPair(V a,V b,V c,V d,V &p,V &q)
    {
        V u=b-a,v=d-c,w=a-c;
        float aa=Dot(u,u),bb=Dot(u,v),cc=Dot(v,v),dd=Dot(u,w),ee=Dot(v,w);
        float s=0,t=0;
        if(aa<=1e-12f) t=cc>1e-12f?std::clamp(ee/cc,0.f,1.f):0;
        else if(cc<=1e-12f) s=std::clamp(-dd/aa,0.f,1.f);
        else
        {
            float den=aa*cc-bb*bb;
            if(den>1e-12f) s=std::clamp((bb*ee-cc*dd)/den,0.f,1.f);
            t=(bb*s+ee)/cc;
            if(t<0) { t=0; s=std::clamp(-dd/aa,0.f,1.f); }
            else if(t>1) { t=1; s=std::clamp((bb-dd)/aa,0.f,1.f); }
        }
        p=a+u*s; q=c+v*t;
    }
    inline bool InTriangle(V p,V a,V b,V c,V n)
    {
        return Dot(Cross(b-a,p-a),n)>=-1e-5f && Dot(Cross(c-b,p-b),n)>=-1e-5f &&
               Dot(Cross(a-c,p-c),n)>=-1e-5f;
    }
    inline float SegmentTriangleDistance(V a,V b,V p,V q,V r,V &separation)
    {
        V n=Cross(q-p,r-p);
        float nn=Dot(n,n),best=1e30f;
        auto consider=[&](V x,V y)
        {
            V v=x-y; float d=Dot(v,v);
            if(d<best) { best=d; separation=v; }
        };
        if(nn>1e-12f)
        {
            float da=Dot(a-p,n),db=Dot(b-p,n);
            if(da!=db)
            {
                float t=da/(da-db);
                if(t>=0 && t<=1)
                {
                    V x=a+(b-a)*t;
                    if(InTriangle(x,p,q,r,n)) { separation={}; return 0; }
                }
            }
            for(V x:{a,b})
            {
                V y=x-n*(Dot(x-p,n)/nn);
                if(InTriangle(y,p,q,r,n)) consider(x,y);
            }
        }
        V v[]={p,q,r};
        for(int i=0;i<3;++i)
        {
            V x,y; SegmentPair(a,b,v[i],v[(i+1)%3],x,y); consider(x,y);
        }
        return best;
    }
    // Distance between translated convex sets is convex in time. Locate its
    // minimum, then bisect the first contact. The face normal fixes the front
    // side for authored one-sided triangles. Edge contacts use separation.
    inline void CapsuleTriangle(V a,V b,V e,V p,V q,V r,V face,Hit &hit,
                                unsigned surface,unsigned contents,unsigned index,Hit::Kind kind)
    {
        if(CapsuleRadius(e)<=0 && e.z<=0)
        { Triangle(a,b,e,p,q,r,hit,surface,contents,index,kind); return; }
        // Reject distant triangles before evaluating closest features.
        V verts[]={p,q,r};
        for(int i=0;i<3;++i)
            if(std::max(a[i],b[i])+e[i]<std::min({verts[0][i],verts[1][i],verts[2][i]}) ||
               std::min(a[i],b[i])-e[i]>std::max({verts[0][i],verts[1][i],verts[2][i]})) return;
        V n=Unit(face);
        if(Length(n)<0.5f) return;
        float radius=CapsuleRadius(e),half=e.z-radius;
        if(Dot(a-p,n)<-CapsuleSupport(n,e)) return;
        V delta=b-a,sep{};
        auto distance=[&](float t,V &s)
        {
            V c=a+delta*t,offset{0,0,half};
            return SegmentTriangleDistance(c-offset,c+offset,p,q,r,s);
        };
        float start=distance(0,sep),rr=radius*radius;
        if(start<rr-1e-5f)
        {
            hit.startSolid=true;
            if(distance(1,sep)<rr-1e-5f)
            {
                hit.allSolid=true; hit.fraction=0; hit.kind=kind; hit.index=index;
                hit.contents=contents; hit.surface=surface; hit.normal=n;
            }
            return;
        }
        float lo=0,hi=1;
        for(int i=0;i<32;++i)
        {
            float x=(2*lo+hi)/3,y=(lo+2*hi)/3;
            if(distance(x,sep)<=distance(y,sep)) hi=y; else lo=x;
        }
        float minimum=(lo+hi)*0.5f;
        float md=distance(minimum,sep);
        if(distance(1,sep)<md) { minimum=1; md=distance(1,sep); }
        if(md>rr || md>=start-1e-6f) return;
        lo=0; hi=minimum;
        for(int i=0;i<28;++i)
        {
            float t=(lo+hi)*0.5f;
            if(distance(t,sep)<=rr) hi=t; else lo=t;
        }
        if(hi>=hit.fraction) return;
        distance(hi,sep);
        V normal=Length(sep)>1e-5f?Unit(sep):n;
        if(Dot(normal,n)<-0.001f) return;
        // Match the shared trace's contact slop along the contact normal.
        float speed=-Dot(delta,normal);
        hit.fraction=std::max(0.f,hi-(speed>1e-5f?0.125f/speed:0.f));
        hit.normal=normal; hit.surface=surface; hit.contents=contents; hit.index=index; hit.kind=kind;
    }
}
