#pragma once
#include "t5_sweep_math.h"
#include <cstdint>
#include <functional>

// Diagnostic subset of the T5 movement state. This is not the network ABI.
namespace T5Player
{
    using T5Sweep::V;
    struct Command
    {
        int time=0;
        uint16_t yaw=0,pitch=0;
        int8_t forward=0,right=0;
        bool jump=false,crouch=false;
    };
    struct State
    {
        V origin{},velocity{},groundNormal{};
        float yaw=0,pitch=0,viewHeight=60,jumpOriginZ=0;
        int commandTime=0,pmType=0,pmFlags=0,pmTime=0,groundEntity=1023;
        int speed=190,gravity=800,jumpTime=0,viewHeightTarget=60;
        unsigned eventSequence=0;
        enum class Event { None,Jump,Land,Step } lastEvent=Event::None;
        bool jumpHeld=false,walking=false;
    };
    using Trace=std::function<bool(V,V,V,V,unsigned,T5Sweep::Hit&)>;
    struct Probe
    {
        const char *stage=nullptr;
        State before{},after{};
        V start{},end{};
        T5Sweep::Hit hit{};
        bool valid=false;
    };
    using Observer=std::function<void(const Probe&)>;
    constexpr unsigned ContentsMask=0x02818011u;
    constexpr int TickMs=8;
    bool Initialize(State &s,V origin,float yaw,float pitch,const Trace &trace);
    bool Step(State &s,const Command &cmd,const Trace &trace,const Observer &observer={});
    uint16_t AngleToShort(float degrees);
    float ShortToAngle(uint16_t angle);
}
