#include "t5_player.h"
#include <algorithm>
#include <cmath>

namespace T5Player
{
    using namespace T5Sweep;
    namespace
    {
        constexpr float Pi=3.14159265358979323846f;
        constexpr float StepHeight=18,JumpHeight=39,WalkNormal=0.7f;
        constexpr int DuckFlag=2,JumpFlag=0x4000;
        constexpr V Mins{-15,-15,0};
        V Maxs(const State &s) { return {15,15,(s.pmFlags&DuckFlag)?50.f:70.f}; }
        void Event(State &s,State::Event e) { s.lastEvent=e; ++s.eventSequence; }
        V ClipVelocity(V v,V n)
        {
            float d=Dot(v,n); return v-n*(d-std::abs(d)*0.001f);
        }
        bool Cast(const State &s,V a,V b,const Trace &trace,Hit &h)
        { return trace(a,b,Mins,Maxs(s),ContentsMask,h); }
        bool Ground(State &s,const Trace &trace,const Observer &observer={},const char *stage="initial")
        {
            Hit h;
            State before=s;
            V start=s.origin+V{0,0,0.25f},end=s.origin-V{0,0,0.25f};
            bool valid=Cast(s,start,end,trace,h);
            if(!valid) { if(observer) observer({stage,before,s,start,end,h,false}); return false; }
            bool was=s.walking;
            // Horizontal velocity on a slope can project away from the
            // normal after the grounded vertical velocity was cleared. T5's
            // ground check also accepts a non-positive vertical velocity.
            s.walking=!h.allSolid && h.fraction<1 && h.normal.z>=WalkNormal &&
                (s.velocity.z<=0 || Dot(s.velocity,h.normal)<=10);
            s.groundNormal=s.walking?h.normal:V{};
            s.groundEntity=s.walking?1022:1023;
            if(s.walking)
            {
                if(!was && (s.velocity.z<=0 || (s.pmFlags&JumpFlag)))
                { Event(s,State::Event::Land); s.pmFlags&=~JumpFlag; }
                s.velocity.z=std::max(0.f,s.velocity.z);
            }
            if(observer) observer({stage,before,s,start,end,h,true});
            return true;
        }
        bool Slide(State &s,float dt,bool gravity,const Trace &trace)
        {
            V endVelocity=s.velocity;
            if(gravity)
            {
                endVelocity.z-=s.gravity*dt;
                s.velocity.z=(s.velocity.z+endVelocity.z)*0.5f;
            }
            float remaining=dt;
            V planes[5]{}; int count=0;
            for(int bump=0;bump<4 && remaining>0;++bump)
            {
                Hit h; V target=s.origin+s.velocity*remaining;
                if(!Cast(s,s.origin,target,trace,h)) return false;
                if(h.allSolid) { s.velocity.z=0; return true; }
                if(h.fraction>0) s.origin=s.origin+(target-s.origin)*h.fraction;
                if(h.fraction>=1) break;
                remaining*=1-h.fraction;
                if(count==5 || Length(h.normal)<0.5f) { s.velocity={}; return true; }
                planes[count++]=h.normal;
                V candidate=s.velocity;
                for(int i=0;i<count;++i)
                {
                    if(Dot(candidate,planes[i])>=0) continue;
                    candidate=ClipVelocity(candidate,planes[i]);
                    for(int j=0;j<i;++j)
                    {
                        if(Dot(candidate,planes[j])>=0) continue;
                        V crease=Unit(Cross(planes[i],planes[j]));
                        candidate=crease*Dot(s.velocity,crease);
                        for(int k=0;k<count;++k)
                            if(Dot(candidate,planes[k])< -0.01f) candidate={};
                    }
                }
                s.velocity=candidate;
                if(gravity) for(int i=0;i<count;++i) if(Dot(endVelocity,planes[i])<0)
                    endVelocity=ClipVelocity(endVelocity,planes[i]);
            }
            if(gravity) s.velocity=endVelocity;
            return true;
        }
        bool StepSlide(State &s,float dt,bool gravity,const Trace &trace)
        {
            State base=s,flat=s;
            if(!Slide(flat,dt,gravity,trace)) return false;
            Hit up;
            if(!Cast(base,base.origin,base.origin+V{0,0,StepHeight},trace,up)) return false;
            if(up.allSolid || up.fraction==0) { s=flat; return true; }
            State raised=base;
            raised.origin.z+=StepHeight*up.fraction;
            if(!Slide(raised,dt,gravity,trace)) return false;
            Hit down; V target=raised.origin-V{0,0,StepHeight*up.fraction};
            if(!Cast(raised,raised.origin,target,trace,down)) return false;
            if(down.allSolid || down.normal.z<WalkNormal) { s=flat; return true; }
            raised.origin=raised.origin+(target-raised.origin)*down.fraction;
            raised.velocity=ClipVelocity(raised.velocity,down.normal);
            auto dist=[&](V p) { V d=p-base.origin; return d.x*d.x+d.y*d.y; };
            if(dist(raised.origin)>dist(flat.origin))
            { s=raised; if(s.origin.z>base.origin.z+1) Event(s,State::Event::Step); }
            else s=flat;
            return true;
        }
    }
    uint16_t AngleToShort(float d) { return uint16_t(int(std::fmod(d,360.f)*65536.f/360.f)); }
    float ShortToAngle(uint16_t a) { return float(a)*(360.f/65536.f); }
    bool Initialize(State &s,V origin,float yaw,float pitch,const Trace &trace)
    {
        State fresh; fresh.origin=origin; fresh.yaw=yaw; fresh.pitch=pitch;
        Hit h;
        if(!Cast(fresh,origin,origin,trace,h) || h.startSolid || h.allSolid) return false;
        if(!Ground(fresh,trace)) return false;
        s=fresh; return true;
    }
    static bool StepInternal(State &s,const Command &cmd,const Trace &trace,const Observer &observer)
    {
        if(cmd.time<=s.commandTime || cmd.time-s.commandTime>66) return false;
        float dt=float(cmd.time-s.commandTime)*0.001f;
        s.commandTime=cmd.time; s.lastEvent=State::Event::None;
        s.yaw=ShortToAngle(cmd.yaw); s.pitch=ShortToAngle(cmd.pitch);
        if(s.pitch>180) s.pitch-=360;
        s.pitch=std::clamp(s.pitch,-89.f,89.f);
        if(cmd.crouch) { s.pmFlags|=DuckFlag; s.viewHeightTarget=40; }
        else if(s.pmFlags&DuckFlag)
        {
            State stand=s; stand.pmFlags&=~DuckFlag; Hit h;
            if(!Cast(stand,s.origin,s.origin,trace,h)) return false;
            if(!h.startSolid && !h.allSolid) { s.pmFlags&=~DuckFlag; s.viewHeightTarget=60; }
        }
        // View height is kept separate from the collision origin.
        float dh=float(s.viewHeightTarget)-s.viewHeight;
        s.viewHeight+=std::clamp(dh,-dt*100.f,dt*100.f);
        if(!Ground(s,trace,observer,"before_move")) return false;
        bool jumped=cmd.jump && !s.jumpHeld && s.walking && !(s.pmFlags&JumpFlag);
        s.jumpHeld=cmd.jump;
        if(jumped)
        {
            s.walking=false; s.groundEntity=1023; s.pmFlags|=JumpFlag;
            s.jumpTime=cmd.time; s.jumpOriginZ=s.origin.z;
            s.velocity.z=std::sqrt(2*JumpHeight*s.gravity); Event(s,State::Event::Jump);
        }
        if(s.walking)
        {
            float speed=std::sqrt(s.velocity.x*s.velocity.x+s.velocity.y*s.velocity.y);
            if(speed<1) { s.velocity.x=0; s.velocity.y=0; }
            else
            {
                float scale=std::max(0.f,speed-std::max(speed,100.f)*5.5f*dt)/speed;
                s.velocity=s.velocity*scale;
            }
        }
        float f=float(cmd.forward),r=float(cmd.right),m=std::max(std::abs(f),std::abs(r));
        float yaw=s.yaw*Pi/180;
        V wish{f*std::cos(yaw)+r*std::sin(yaw),f*std::sin(yaw)-r*std::cos(yaw),0};
        float len=Length(wish);
        if(len>0)
        {
            V dir=wish*(1/len);
            float speed=s.speed*m/127.f;
            if(s.walking)
            {
                if(f<0) speed*=0.7f;
                if(f==0) speed*=0.8f;
                if(s.pmFlags&DuckFlag) speed*=0.65f;
            }
            float add=speed-Dot(s.velocity,dir);
            if(add>0) s.velocity=s.velocity+dir*std::min(add,(s.walking?9.f:1.f)*dt*speed);
        }
        if(s.walking && !len && std::abs(s.velocity.x)+std::abs(s.velocity.y)<1)
            s.velocity.x=s.velocity.y=0;
        bool wasWalking=s.walking;
        if(s.walking && s.groundNormal.z>0.7f)
        {
            float z=-(s.velocity.x*s.groundNormal.x+s.velocity.y*s.groundNormal.y)/s.groundNormal.z;
            s.velocity.z=z;
        }
        if(!StepSlide(s,dt,!s.walking,trace)) return false;
        if(wasWalking)
        {
            Hit down; V end=s.origin-V{0,0,StepHeight};
            State before=s; V start=s.origin;
            bool valid=Cast(s,start,end,trace,down);
            if(!valid) { if(observer) observer({"step_down",before,s,start,end,down,false}); return false; }
            if(!down.allSolid && down.fraction<1 && down.normal.z>=WalkNormal)
                s.origin=s.origin+(end-s.origin)*down.fraction;
            if(observer) observer({"step_down",before,s,start,end,down,true});
        }
        return Ground(s,trace,observer,"after_move");
    }
    bool Step(State &s,const Command &cmd,const Trace &trace,const Observer &observer)
    {
        State next=s;
        if(!StepInternal(next,cmd,trace,observer)) return false;
        s=next; return true;
    }
}
