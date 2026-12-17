#pragma once

#include <string>

// This policy is enabled only by the server after checking the explicit
// development opt-in and local-client constraints. It never creates PVS data.
bool SV_T5LocalVisibilityActive();
bool SV_T5ConfigureLocalVisibility(std::string &error);
void SV_T5ClearLocalVisibility();

// Match the live snapshot's recipient filters while conservatively retaining
// linked entities. Broadcasts and the recipient's own entity take precedence.
inline bool T5LocalSnapshotIncludes(int entityNum,int clientNum,int svFlags,
                                    unsigned clientMask0,unsigned clientMask1,
                                    int broadcastTime,int serverTime)
{
    if(entityNum==clientNum) return true;
    if(broadcastTime && (broadcastTime<0 || broadcastTime>=serverTime)) return true;
    const unsigned clientMaskBit=clientNum>=0 && clientNum<32
        ? (clientMask0&(1u<<clientNum))
        : clientNum>=32 && clientNum<64 ? (clientMask1&(1u<<(clientNum-32))) : 0u;
    if((svFlags&1) || clientMaskBit) return false;
    return true;
}
