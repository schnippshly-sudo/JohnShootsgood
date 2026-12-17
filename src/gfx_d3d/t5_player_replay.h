#pragma once
#include "t5_player.h"
#include <iomanip>
#include <limits>
#include <locale>
#include <sstream>
#include <string>

namespace T5Player
{
    // Stable text representation used for same-build replay verification.
    inline std::string StateText(const State &s)
    {
        std::ostringstream o;
        o.imbue(std::locale::classic());
        o<<std::setprecision(std::numeric_limits<float>::max_digits10)
         <<s.commandTime<<' '<<s.origin.x<<' '<<s.origin.y<<' '<<s.origin.z<<' '
         <<s.velocity.x<<' '<<s.velocity.y<<' '<<s.velocity.z<<' '<<s.yaw<<' '<<s.pitch<<' '
         <<s.viewHeight<<' '<<s.viewHeightTarget<<' '<<s.pmType<<' '<<s.pmFlags<<' '<<s.pmTime<<' '
         <<s.groundEntity<<' '<<s.speed<<' '<<s.gravity<<' '<<s.jumpTime<<' '<<s.jumpOriginZ<<' '
         <<s.jumpHeld<<' '<<s.walking<<' '<<s.eventSequence<<' '<<int(s.lastEvent)<<' '
         <<s.groundNormal.x<<' '<<s.groundNormal.y<<' '<<s.groundNormal.z;
        return o.str();
    }
    inline std::string CommandText(const Command &c)
    {
        std::ostringstream o;
        o<<c.time<<','<<c.yaw<<','<<c.pitch<<','<<int(c.forward)<<','<<int(c.right)<<','<<c.jump<<','<<c.crouch;
        return o.str();
    }
}
