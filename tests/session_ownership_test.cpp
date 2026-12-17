#include <qcommon/jsg_session_ownership.h>
#include <qcommon/t5_reviewed_maps.h>
#include <qcommon/t5_inline_brush.h>
#include <cassert>
#include <iostream>

int main()
{
    using namespace JsgOwnership;
    Session s{};
    std::string error;
    Request r;
    assert(Resolve(r,s,error) && s.controller.support==Support::Native);
    r.world=Title::T5;
    assert(!Resolve(r,s,error));
    r.controller=Title::IW3; r.weapon=Title::IW3;
    assert(Resolve(r,s,error) && s.world.title==Title::T5 && s.controller.title==Title::IW3 &&
           s.weapon.support==Support::Compatibility);
    r.world=Title::IW3; r.controller=Title::T5; r.weapon=Title::T5;
    assert(!Resolve(r,s,error));
    r.world=Title::T5; r.controller=Title::IW3; r.weapon=Title::T5;
    assert(!Resolve(r,s,error));
    assert(T5ReviewedMaps::Find("MP_NUKED") && !T5ReviewedMaps::Find("mp_array"));
    unsigned index=0;
    assert(T5InlineBrush::Parse("*17",index) && index==17);
    for(const auto *bad:{"","*","*0","*4095","*1x","?-1","*-1","*4294967296"})
        assert(!T5InlineBrush::Parse(bad,index));
    std::cout<<"Ownership, reviewed maps and inline brush parsing passed\n";
}
