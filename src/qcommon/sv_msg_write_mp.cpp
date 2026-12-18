#include <universal/q_shared.h>
#include "sv_msg_write_mp.h"

#include "qcommon.h"
#include "mem_track.h"
#include "huffman.h"

#include "net_chan_mp.h"
#include <database/db_t4_oat_adapter.h>
#include <server_mp/server_mp.h>
#include <universal/profile.h>
#include <cgame/cg_local.h>
#include <universal/com_files.h>
#include <game_mp/iw3_campaign_coop.h>
#include <array>

netFieldOrderInfo_t orderInfo;

huffman_t msgHuff;

static bool MSG_IsSessionEntityNumberField(const NetField *field)
{
    const char *name = field->name;
    if (!strcmp(name, "groundEntityNum") && field->bits == -96)
        return false; // entity-state ground links use the dedicated variable-width codec
    return !strcmp(name, "groundEntityNum") || !strcmp(name, "otherEntityNum")
        || !strcmp(name, "attackerEntityNum") || !strcmp(name, "killCamEntity")
        || !strcmp(name, "throwBackGrenadeOwner") || !strcmp(name, "targetEntNum")
        || !strcmp(name, "entNum")
        || !strcmp(name, "clientNum") || !strcmp(name, "s.clientNum")
        || !strcmp(name, "s.groundEntityNum") || !strcmp(name, "s.otherEntityNum")
        || !strcmp(name, "s.attackerEntityNum");
}

#define	NETF(s) NETF_BASE(entityState_s, s)

const NetField eventEntityStateFields[59] =
{
  { NETF(eType), 8, 0u },
  { NETF(lerp.pos.trBase[0]), -92, 0u },
  { NETF(lerp.pos.trBase[1]), -91, 0u },
  { NETF(lerp.pos.trBase[2]), -90, 0u },
  { NETF(eventParm), -93, 0u },
  { NETF(surfType), 8, 0u },
  { NETF(otherEntityNum), 10, 0u },
  { NETF(un1), 8, 0u },
  { NETF(lerp.u.anonymous.data[0]), 32, 0u },
  { NETF(lerp.u.anonymous.data[1]), 32, 0u },
  { NETF(attackerEntityNum), 10, 0u },
  { NETF(lerp.apos.trBase[0]), -100, 0u },
  { NETF(clientNum), 7, 0u },
  { NETF(weapon), 7, 0u },
  { NETF(weaponModel), 4, 0u },
  { NETF(lerp.u.anonymous.data[2]), 32, 0u },
  { NETF(index), 10, 0u },
  { NETF(solid), 24, 0u },
  { NETF(lerp.apos.trBase[1]), -100, 0u },
  { NETF(lerp.apos.trBase[2]), -100, 0u },
  { NETF(groundEntityNum), -96, 0u },
  { NETF(lerp.u.anonymous.data[4]), 32, 0u },
  { NETF(lerp.u.anonymous.data[5]), 32, 0u },
  { NETF(iHeadIcon), 4, 0u },
  { NETF(iHeadIconTeam), 2, 0u },
  { NETF(events[0]), -94, 0u },
  { NETF(eventParms[0]), -93, 0u },
  { NETF(lerp.pos.trType), 8, 0u },
  { NETF(lerp.apos.trType), 8, 0u },
  { NETF(lerp.apos.trTime), 32, 0u },
  { NETF(lerp.apos.trDelta[0]), 0, 0u },
  { NETF(lerp.apos.trDelta[2]), 0, 0u },
  { NETF(lerp.pos.trDelta[0]), 0, 0u },
  { NETF(lerp.pos.trDelta[1]), 0, 0u },
  { NETF(lerp.pos.trDelta[2]), 0, 0u },
  { NETF(eventSequence), 8, 0u },
  { NETF(lerp.pos.trTime), -97, 0u },
  { NETF(events[1]), -94, 0u },
  { NETF(events[2]), -94, 0u },
  { NETF(eventParms[1]), -93, 0u },
  { NETF(eventParms[2]), -93, 0u },
  { NETF(events[3]), -94, 0u },
  { NETF(eventParms[3]), -93, 0u },
  { NETF(lerp.eFlags), -98, 0u },
  { NETF(lerp.pos.trDuration), 32, 0u },
  { NETF(lerp.apos.trDelta[1]), 0, 0u },
  { NETF(time2), -97, 0u },
  { NETF(loopSound), 8, 0u },
  { NETF(un2), 32, 0u },
  { NETF(torsoAnim), 10, 1u },
  { NETF(legsAnim), 10, 1u },
  { NETF(fWaistPitch), 0, 1u },
  { NETF(fTorsoPitch), 0, 1u },
  { NETF(lerp.u.anonymous.data[3]), 32, 1u },
  { NETF(lerp.apos.trDuration), 32, 1u },
  { NETF(partBits[0]), 32, 1u },
  { NETF(partBits[1]), 32, 1u },
  { NETF(partBits[2]), 32, 1u },
  { NETF(partBits[3]), 32, 1u }
}; // idb

const NetField playerEntityStateFields[59] =
{
  { NETF(eType), 8, 0u },
  { NETF(lerp.pos.trBase[0]), -92, 2u },
  { NETF(lerp.pos.trBase[1]), -91, 2u },
  { NETF(lerp.u.player.movementDir), -8, 0u },
  { NETF(lerp.apos.trBase[1]), -100, 0u },
  { NETF(lerp.pos.trBase[2]), -90, 0u },
  { NETF(eventSequence), 8, 0u },
  { NETF(lerp.apos.trBase[0]), -100, 0u },
  { NETF(legsAnim), 10, 0u },
  { NETF(torsoAnim), 10, 0u },
  { NETF(lerp.eFlags), -98, 0u },
  { NETF(events[0]), -94, 0u },
  { NETF(events[1]), -94, 0u },
  { NETF(events[2]), -94, 0u },
  { NETF(events[3]), -94, 0u },
  { NETF(eventParms[1]), -93, 0u },
  { NETF(eventParms[0]), -93, 0u },
  { NETF(eventParms[2]), -93, 0u },
  { NETF(eventParms[3]), -93, 0u },
  { NETF(groundEntityNum), -96, 0u },
  { NETF(fTorsoPitch), 0, 0u },
  { NETF(fWaistPitch), 0, 0u },
  { NETF(solid), 24, 0u },
  { NETF(weapon), 7, 0u },
  { NETF(eventParm), -93, 0u },
  { NETF(lerp.pos.trType), 8, 0u },
  { NETF(lerp.apos.trType), 8, 0u },
  { NETF(lerp.apos.trBase[2]), -100, 0u },
  { NETF(clientNum), 7, 0u },
  { NETF(otherEntityNum), 10, 0u },
  { NETF(weaponModel), 4, 0u },
  { NETF(iHeadIcon), 4, 0u },
  { NETF(iHeadIconTeam), 2, 0u },
  { NETF(lerp.u.player.leanf), 0, 0u },
  { NETF(lerp.pos.trDelta[1]), 0, 1u },
  { NETF(lerp.pos.trDelta[0]), 0, 1u },
  { NETF(lerp.pos.trDuration), 32, 1u },
  { NETF(lerp.pos.trTime), -97, 1u },
  { NETF(lerp.pos.trDelta[2]), 0, 1u },
  { NETF(surfType), 8, 1u },
  { NETF(un1), 8, 1u },
  { NETF(index), 10, 1u },
  { NETF(lerp.apos.trDelta[0]), 0, 1u },
  { NETF(lerp.apos.trDelta[1]), 0, 1u },
  { NETF(lerp.apos.trDelta[2]), 0, 1u },
  { NETF(time2), -97, 1u },
  { NETF(loopSound), 8, 1u },
  { NETF(attackerEntityNum), 10, 1u },
  { NETF(lerp.apos.trTime), 32, 1u },
  { NETF(lerp.apos.trDuration), 32, 1u },
#ifdef KISAK_UNIFIED_RUNTIME
  { NETF(lerp.u.player.jsgCharacter), 2, 0u },
#else
  { NETF(lerp.u.anonymous.data[2]), 32, 1u },
#endif
  { NETF(lerp.u.anonymous.data[3]), 32, 1u },
  { NETF(lerp.u.anonymous.data[4]), 32, 1u },
  { NETF(lerp.u.anonymous.data[5]), 32, 1u },
  { NETF(un2), 32, 1u },
  { NETF(partBits[0]), 32, 1u },
  { NETF(partBits[1]), 32, 1u },
  { NETF(partBits[2]), 32, 1u },
  { NETF(partBits[3]), 32, 1u }
}; // idb

const NetField corpseEntityStateFields[59] =
{
  { NETF(eType), 8, 0u },
  { NETF(lerp.eFlags), -98, 0u },
  { NETF(lerp.pos.trTime), -97, 0u },
  { NETF(lerp.pos.trBase[0]), -92, 0u },
  { NETF(lerp.pos.trBase[1]), -91, 0u },
  { NETF(lerp.pos.trBase[2]), -90, 0u },
  { NETF(lerp.pos.trType), 8, 0u },
  { NETF(lerp.apos.trType), 8, 0u },
  { NETF(lerp.apos.trBase[1]), -100, 0u },
  { NETF(clientNum), 7, 0u },
  { NETF(legsAnim), 10, 0u },
  { NETF(lerp.apos.trBase[0]), -100, 0u },
  { NETF(lerp.apos.trBase[2]), -100, 0u },
  { NETF(torsoAnim), 10, 0u },
  { NETF(groundEntityNum), -96, 0u },
  { NETF(lerp.pos.trDelta[0]), 0, 0u },
  { NETF(lerp.pos.trDelta[1]), 0, 0u },
  { NETF(lerp.pos.trDelta[2]), 0, 0u },
  { NETF(lerp.u.player.movementDir), -8, 1u },
  { NETF(eventSequence), 8, 1u },
  { NETF(events[0]), -94, 1u },
  { NETF(events[1]), -94, 1u },
  { NETF(events[2]), -94, 1u },
  { NETF(events[3]), -94, 1u },
  { NETF(fTorsoPitch), 0, 1u },
  { NETF(eventParms[1]), -93, 1u },
  { NETF(eventParms[0]), -93, 1u },
  { NETF(eventParms[2]), -93, 1u },
  { NETF(weapon), 7, 1u },
  { NETF(weaponModel), 4, 1u },
  { NETF(eventParms[3]), -93, 1u },
  // A recycled corpse slot may carry a different packed collision solid.
  { NETF(solid), 24, 0u },
  { NETF(lerp.pos.trDuration), 32, 1u },
  { NETF(fWaistPitch), 0, 1u },
  { NETF(eventParm), -93, 1u },
  { NETF(iHeadIcon), 4, 1u },
  { NETF(iHeadIconTeam), 2, 1u },
  { NETF(surfType), 8, 1u },
  { NETF(un1), 8, 1u },
  { NETF(otherEntityNum), 10, 1u },
  { NETF(index), 10, 1u },
  { NETF(lerp.apos.trDelta[0]), 0, 1u },
  { NETF(lerp.apos.trDelta[1]), 0, 1u },
  { NETF(lerp.apos.trDelta[2]), 0, 1u },
  { NETF(time2), -97, 1u },
  { NETF(loopSound), 8, 1u },
  { NETF(attackerEntityNum), 10, 1u },
  { NETF(lerp.apos.trTime), 32, 1u },
  { NETF(lerp.u.player.leanf), 0, 1u },
  { NETF(lerp.apos.trDuration), 32, 1u },
  { NETF(un2), 32, 1u },
  { NETF(lerp.u.anonymous.data[2]), 32, 1u },
  { NETF(lerp.u.anonymous.data[3]), 32, 1u },
  { NETF(lerp.u.anonymous.data[4]), 32, 1u },
  { NETF(lerp.u.anonymous.data[5]), 32, 1u },
  { NETF(partBits[0]), 32, 1u },
  { NETF(partBits[1]), 32, 1u },
  { NETF(partBits[2]), 32, 1u },
  { NETF(partBits[3]), 32, 1u }
}; // idb
const NetField itemEntityStateFields[59] =
{
  { NETF(eType), 8, 0u },
  { NETF(lerp.pos.trBase[2]), -90, 0u },
  { NETF(lerp.pos.trBase[1]), -91, 0u },
  { NETF(lerp.pos.trBase[0]), -92, 0u },
  { NETF(lerp.pos.trTime), -97, 0u },
  { NETF(lerp.pos.trType), 8, 2u },
  { NETF(lerp.pos.trDelta[2]), 0, 2u },
  { NETF(lerp.pos.trDelta[0]), 0, 2u },
  { NETF(lerp.pos.trDelta[1]), 0, 0u },
  { NETF(clientNum), 7, 2u },
  { NETF(lerp.apos.trBase[1]), -100, 0u },
  { NETF(lerp.apos.trType), 8, 2u },
  { NETF(lerp.apos.trTime), -97, 2u },
  { NETF(lerp.apos.trDelta[0]), 0, 2u },
  { NETF(lerp.apos.trDelta[1]), 0, 2u },
  { NETF(lerp.apos.trDelta[2]), 0, 0u },
  { NETF(index), 10, 0u },
  { NETF(lerp.apos.trBase[2]), -100, 0u },
  { NETF(groundEntityNum), -96, 0u },
  { NETF(lerp.pos.trDuration), 32, 0u },
  { NETF(lerp.apos.trBase[0]), -100, 0u },
  { NETF(solid), 24, 0u },
  { NETF(eventParm), -93, 0u },
  { NETF(lerp.eFlags), -98, 0u },
  { NETF(eventSequence), 8, 0u },
  { NETF(events[0]), -94, 0u },
  { NETF(eventParms[0]), -93, 0u },
  { NETF(weapon), 7, 0u },
  { NETF(weaponModel), 4, 0u },
  { NETF(surfType), 8, 0u },
  { NETF(otherEntityNum), 10, 0u },
  { NETF(lerp.u.anonymous.data[0]), 32, 0u },
  { NETF(lerp.u.anonymous.data[1]), 32, 0u },
  { NETF(lerp.u.anonymous.data[2]), 32, 0u },
  { NETF(eventParms[1]), -93, 0u },
  { NETF(eventParms[2]), -93, 0u },
  { NETF(eventParms[3]), -93, 0u },
  { NETF(events[1]), -94, 0u },
  { NETF(events[2]), -94, 0u },
  { NETF(events[3]), -94, 0u },
  { NETF(attackerEntityNum), 10, 0u },
  { NETF(un1), 8, 0u },
  { NETF(time2), -97, 0u },
  { NETF(loopSound), 8, 0u },
  { NETF(un2), 32, 0u },
  { NETF(legsAnim), 10, 1u },
  { NETF(torsoAnim), 10, 1u },
  { NETF(fTorsoPitch), 0, 1u },
  { NETF(fWaistPitch), 0, 1u },
  { NETF(iHeadIcon), 4, 1u },
  { NETF(iHeadIconTeam), 2, 1u },
  { NETF(lerp.apos.trDuration), 32, 1u },
  { NETF(lerp.u.anonymous.data[3]), 32, 1u },
  { NETF(lerp.u.anonymous.data[4]), 32, 1u },
  { NETF(lerp.u.anonymous.data[5]), 32, 1u },
  { NETF(partBits[0]), 32, 1u },
  { NETF(partBits[1]), 32, 1u },
  { NETF(partBits[2]), 32, 1u },
  { NETF(partBits[3]), 32, 1u }
}; // idb
const NetField soundBlendEntityStateFields[59] =
{
  { NETF(eType), 8, 0u },
  { NETF(lerp.pos.trTime), -97, 0u },
  { NETF(lerp.pos.trBase[0]), -92, 0u },
  { NETF(lerp.pos.trBase[1]), -91, 0u },
  { NETF(lerp.pos.trDelta[0]), 0, 0u },
  { NETF(lerp.pos.trDelta[1]), 0, 0u },
  { NETF(lerp.apos.trBase[1]), -100, 0u },
  { NETF(lerp.pos.trBase[2]), -90, 0u },
  { NETF(lerp.pos.trDelta[2]), 0, 0u },
  { NETF(lerp.apos.trBase[0]), -100, 0u },
  { NETF(eventSequence), 8, 0u },
  { NETF(legsAnim), 10, 0u },
  { NETF(surfType), 8, 0u },
  { NETF(otherEntityNum), 10, 0u },
  { NETF(un1), 8, 0u },
  { NETF(lerp.eFlags), -98, 0u },
  { NETF(groundEntityNum), -96, 0u },
  { NETF(clientNum), 7, 0u },
  { NETF(events[0]), -94, 0u },
  { NETF(events[1]), -94, 0u },
  { NETF(events[2]), -94, 0u },
  { NETF(weapon), 7, 0u },
  { NETF(weaponModel), 4, 0u },
  { NETF(eventParms[1]), -93, 0u },
  { NETF(eventParms[0]), -93, 0u },
  { NETF(eventParms[2]), -93, 0u },
  { NETF(index), 10, 0u },
  { NETF(lerp.pos.trType), 8, 0u },
  { NETF(lerp.apos.trType), 8, 0u },
  { NETF(events[3]), -94, 0u },
  { NETF(lerp.apos.trBase[2]), -100, 0u },
  { NETF(lerp.apos.trTime), 32, 0u },
  { NETF(lerp.apos.trDelta[0]), 0, 0u },
  { NETF(lerp.apos.trDelta[2]), 0, 0u },
  { NETF(torsoAnim), 10, 0u },
  { NETF(eventParms[3]), -93, 0u },
  { NETF(solid), 24, 0u },
  { NETF(lerp.pos.trDuration), 32, 0u },
  { NETF(lerp.apos.trDelta[1]), 0, 0u },
  { NETF(un2), 32, 0u },
  { NETF(time2), -97, 0u },
  { NETF(loopSound), 8, 0u },
  { NETF(attackerEntityNum), 10, 0u },
  { NETF(fWaistPitch), 0, 0u },
  { NETF(fTorsoPitch), 0, 0u },
  { NETF(iHeadIcon), 4, 0u },
  { NETF(iHeadIconTeam), 2, 0u },
  { NETF(eventParm), -93, 0u },
  { NETF(lerp.u.soundBlend.lerp), 0, 0u },
  { NETF(lerp.apos.trDuration), 32, 0u },
  { NETF(lerp.u.anonymous.data[1]), 32, 1u },
  { NETF(lerp.u.anonymous.data[2]), 32, 1u },
  { NETF(lerp.u.anonymous.data[3]), 32, 1u },
  { NETF(lerp.u.anonymous.data[4]), 32, 1u },
  { NETF(lerp.u.anonymous.data[5]), 32, 1u },
  { NETF(partBits[0]), 32, 1u },
  { NETF(partBits[1]), 32, 1u },
  { NETF(partBits[2]), 32, 1u },
  { NETF(partBits[3]), 32, 1u }
};
const NetField scriptMoverStateFields[60] =
{
  { NETF(eType), 8, 0u },
  { NETF(lerp.pos.trBase[0]), -92, 0u },
  { NETF(lerp.pos.trBase[1]), -91, 0u },
  { NETF(lerp.pos.trBase[2]), -90, 0u },
  { NETF(eventSequence), 8, 0u },
  { NETF(lerp.pos.trTime), -97, 0u },
  { NETF(index), 10, 0u },
  { NETF(lerp.pos.trDuration), 32, 0u },
  { NETF(lerp.pos.trType), 8, 0u },
  { NETF(lerp.apos.trBase[1]), -100, 0u },
  { NETF(lerp.pos.trDelta[2]), 0, 0u },
  { NETF(lerp.apos.trDelta[0]), 0, 0u },
  { NETF(lerp.apos.trType), 8, 0u },
  { NETF(lerp.pos.trDelta[0]), 0, 0u },
  { NETF(lerp.pos.trDelta[1]), 0, 0u },
  { NETF(lerp.apos.trDelta[1]), 0, 0u },
  { NETF(lerp.apos.trDelta[2]), 0, 0u },
  { NETF(lerp.apos.trBase[2]), -100, 0u },
  { NETF(lerp.apos.trBase[0]), -100, 0u },
  { NETF(eventParms[0]), -93, 0u },
  { NETF(partBits[0]), 32, 0u },
  { NETF(events[0]), -94, 0u },
  { NETF(lerp.apos.trTime), 32, 0u },
  { NETF(partBits[1]), 32, 0u },
  { NETF(events[1]), -94, 0u },
  { NETF(eventParms[1]), -93, 0u },
  { NETF(eventParms[2]), -93, 0u },
  { NETF(events[2]), -94, 0u },
  { NETF(lerp.apos.trDuration), 32, 0u },
  { NETF(eventParms[3]), -93, 0u },
  { NETF(events[3]), -94, 0u },
  { NETF(loopSound), 8, 0u },
  { NETF(solid), 24, 0u },
  { NETF(lerp.eFlags), -98, 0u },
  { NETF(groundEntityNum), -96, 0u },
  { NETF(clientNum), 7, 0u },
  { NETF(eventParm), -93, 0u },
  { NETF(weapon), 7, 0u },
  { NETF(surfType), 8, 0u },
  { NETF(otherEntityNum), 10, 0u },
  { NETF(lerp.u.anonymous.data[0]), 32, 0u },
  { NETF(lerp.u.anonymous.data[1]), 32, 0u },
  { NETF(lerp.u.anonymous.data[2]), 32, 0u },
  { NETF(weaponModel), 4, 0u },
  { NETF(time2), -97, 0u },
  { NETF(un2), 32, 0u },
  { NETF(un1), 8, 0u },
  { NETF(attackerEntityNum), 10, 0u },
  { NETF(fWaistPitch), 0, 0u },
  { NETF(fTorsoPitch), 0, 0u },
  { NETF(iHeadIcon), 4, 0u },
  { NETF(iHeadIconTeam), 2, 0u },
  { NETF(torsoAnim), 10, 0u },
  { NETF(legsAnim), 10, 0u },
  { NETF(lerp.u.anonymous.data[3]), 32, 0u },
  { NETF(lerp.u.anonymous.data[4]), 32, 0u },
  { NETF(lerp.u.anonymous.data[5]), 32, 0u },
  { NETF(partBits[2]), 32, 0u },
  { NETF(partBits[3]), 32, 0u },
  { NETF(lerp.u.anonymous.data[6]), 32, 0u }
}; // idb
const NetField loopFxEntityStateFields[59] =
{
  { NETF(eType), 8, 0u },
  { NETF(lerp.pos.trTime), -97, 0u },
  { NETF(lerp.pos.trBase[0]), -92, 0u },
  { NETF(lerp.pos.trBase[1]), -91, 0u },
  { NETF(lerp.pos.trDelta[0]), 0, 0u },
  { NETF(lerp.pos.trDelta[1]), 0, 0u },
  { NETF(lerp.apos.trBase[1]), -100, 0u },
  { NETF(lerp.pos.trBase[2]), -90, 0u },
  { NETF(lerp.pos.trDelta[2]), 0, 0u },
  { NETF(lerp.apos.trBase[0]), -100, 0u },
  { NETF(lerp.u.loopFx.cullDist), 0, 0u },
  { NETF(lerp.u.loopFx.period), 32, 0u },
  { NETF(eventSequence), 8, 0u },
  { NETF(legsAnim), 10, 0u },
  { NETF(surfType), 8, 0u },
  { NETF(otherEntityNum), 10, 0u },
  { NETF(un1), 8, 0u },
  { NETF(lerp.eFlags), -98, 0u },
  { NETF(groundEntityNum), -96, 0u },
  { NETF(clientNum), 7, 0u },
  { NETF(events[0]), -94, 0u },
  { NETF(events[1]), -94, 0u },
  { NETF(events[2]), -94, 0u },
  { NETF(weapon), 7, 0u },
  { NETF(weaponModel), 4, 0u },
  { NETF(eventParms[1]), -93, 0u },
  { NETF(eventParms[0]), -93, 0u },
  { NETF(eventParms[2]), -93, 0u },
  { NETF(index), 10, 0u },
  { NETF(lerp.pos.trType), 8, 0u },
  { NETF(lerp.apos.trType), 8, 0u },
  { NETF(events[3]), -94, 0u },
  { NETF(lerp.apos.trBase[2]), -100, 0u },
  { NETF(lerp.apos.trTime), 32, 0u },
  { NETF(lerp.apos.trDelta[0]), 0, 0u },
  { NETF(lerp.apos.trDelta[2]), 0, 0u },
  { NETF(torsoAnim), 10, 0u },
  { NETF(eventParms[3]), -93, 0u },
  { NETF(solid), 24, 0u },
  { NETF(lerp.pos.trDuration), 32, 0u },
  { NETF(lerp.apos.trDelta[1]), 0, 0u },
  { NETF(un2), 32, 0u },
  { NETF(time2), -97, 0u },
  { NETF(loopSound), 8, 0u },
  { NETF(attackerEntityNum), 10, 0u },
  { NETF(fWaistPitch), 0, 0u },
  { NETF(fTorsoPitch), 0, 0u },
  { NETF(iHeadIcon), 4, 0u },
  { NETF(iHeadIconTeam), 2, 0u },
  { NETF(eventParm), -93, 0u },
  { NETF(lerp.apos.trDuration), 32, 0u },
  { NETF(lerp.u.anonymous.data[2]), 32, 1u },
  { NETF(lerp.u.anonymous.data[3]), 32, 1u },
  { NETF(lerp.u.anonymous.data[4]), 32, 1u },
  { NETF(lerp.u.anonymous.data[5]), 32, 1u },
  { NETF(partBits[0]), 32, 1u },
  { NETF(partBits[1]), 32, 1u },
  { NETF(partBits[2]), 32, 1u },
  { NETF(partBits[3]), 32, 1u }
};

const NetField fxStateFields[59] =
{
  { NETF(eType), 8, 0u },
  { NETF(time2), -97, 0u },
  { NETF(lerp.apos.trBase[0]), -100, 0u },
  { NETF(lerp.pos.trBase[0]), -92, 0u },
  { NETF(lerp.pos.trBase[1]), -91, 0u },
  { NETF(un1), 8, 0u },
  { NETF(lerp.pos.trBase[2]), -90, 0u },
  { NETF(lerp.apos.trBase[2]), -100, 0u },
  { NETF(lerp.apos.trBase[1]), -100, 0u },
  { NETF(lerp.pos.trTime), -97, 0u },
  { NETF(lerp.pos.trType), 8, 0u },
  { NETF(lerp.pos.trDelta[2]), 0, 0u },
  { NETF(lerp.pos.trDelta[0]), 0, 0u },
  { NETF(lerp.pos.trDelta[1]), 0, 0u },
  { NETF(clientNum), 7, 0u },
  { NETF(lerp.apos.trType), 8, 0u },
  { NETF(lerp.apos.trTime), -97, 0u },
  { NETF(lerp.apos.trDelta[0]), 0, 0u },
  { NETF(lerp.apos.trDelta[1]), 0, 0u },
  { NETF(lerp.apos.trDelta[2]), 0, 0u },
  { NETF(index), 10, 0u },
  { NETF(groundEntityNum), -96, 0u },
  { NETF(lerp.pos.trDuration), 32, 0u },
  { NETF(solid), 24, 0u },
  { NETF(eventParm), -93, 0u },
  { NETF(lerp.eFlags), -98, 0u },
  { NETF(eventSequence), 8, 0u },
  { NETF(events[0]), -94, 0u },
  { NETF(eventParms[0]), -93, 0u },
  { NETF(weapon), 7, 0u },
  { NETF(weaponModel), 4, 0u },
  { NETF(surfType), 8, 0u },
  { NETF(otherEntityNum), 10, 0u },
  { NETF(lerp.u.anonymous.data[0]), 32, 0u },
  { NETF(lerp.u.anonymous.data[1]), 32, 0u },
  { NETF(lerp.u.anonymous.data[2]), 32, 0u },
  { NETF(eventParms[1]), -93, 0u },
  { NETF(eventParms[2]), -93, 0u },
  { NETF(eventParms[3]), -93, 0u },
  { NETF(events[1]), -94, 0u },
  { NETF(events[2]), -94, 0u },
  { NETF(events[3]), -94, 0u },
  { NETF(attackerEntityNum), 10, 0u },
  { NETF(loopSound), 8, 0u },
  { NETF(un2), 32, 0u },
  { NETF(legsAnim), 10, 1u },
  { NETF(torsoAnim), 10, 1u },
  { NETF(fTorsoPitch), 0, 1u },
  { NETF(fWaistPitch), 0, 1u },
  { NETF(iHeadIcon), 4, 1u },
  { NETF(iHeadIconTeam), 2, 1u },
  { NETF(lerp.apos.trDuration), 32, 1u },
  { NETF(lerp.u.anonymous.data[3]), 32, 1u },
  { NETF(lerp.u.anonymous.data[4]), 32, 1u },
  { NETF(lerp.u.anonymous.data[5]), 32, 1u },
  { NETF(partBits[0]), 32, 1u },
  { NETF(partBits[1]), 32, 1u },
  { NETF(partBits[2]), 32, 1u },
  { NETF(partBits[3]), 32, 1u }
}; // idb
const NetField missileEntityStateFields[59] =
{
  { NETF(eType), 8, 0u },
  { NETF(lerp.pos.trBase[1]), -91, 0u },
  { NETF(lerp.pos.trBase[0]), -92, 0u },
  { NETF(lerp.pos.trDelta[0]), 0, 0u },
  { NETF(lerp.pos.trDelta[1]), 0, 0u },
  { NETF(lerp.pos.trDelta[2]), 0, 0u },
  { NETF(lerp.apos.trBase[2]), -100, 0u },
  { NETF(lerp.apos.trBase[0]), -100, 0u },
  { NETF(lerp.pos.trBase[2]), -90, 0u },
  { NETF(lerp.pos.trTime), -97, 0u },
  { NETF(lerp.apos.trTime), -97, 0u },
  { NETF(lerp.apos.trDelta[0]), 0, 0u },
  { NETF(eventSequence), 8, 0u },
  { NETF(groundEntityNum), -96, 0u },
  { NETF(lerp.apos.trBase[1]), -100, 0u },
  { NETF(lerp.pos.trType), 8, 0u },
  { NETF(lerp.apos.trType), 8, 0u },
  { NETF(lerp.eFlags), -98, 0u },
  { NETF(surfType), 8, 0u },
  { NETF(lerp.apos.trDelta[2]), 0, 0u },
  { NETF(lerp.u.missile.launchTime), -97, 0u },
  { NETF(weapon), 7, 0u },
  { NETF(eventParms[0]), -93, 0u },
  { NETF(events[0]), -94, 0u },
  { NETF(events[1]), -94, 0u },
  { NETF(index), 10, 0u },
  { NETF(clientNum), 7, 0u },
  { NETF(eventParms[1]), -93, 0u },
  { NETF(events[2]), -94, 0u },
  { NETF(eventParms[2]), -93, 0u },
  { NETF(un2), 1, 0u },
  { NETF(events[3]), -94, 0u },
  { NETF(eventParms[3]), -93, 0u },
  { NETF(weaponModel), 4, 0u },
  { NETF(eventParm), -93, 0u },
  { NETF(un1), 8, 0u },
  { NETF(otherEntityNum), 10, 0u },
  { NETF(lerp.apos.trDelta[1]), 0, 0u },
  { NETF(attackerEntityNum), 10, 0u },
  { NETF(lerp.pos.trDuration), 32, 0u },
  { NETF(loopSound), 8, 0u },
  { NETF(lerp.u.anonymous.data[1]), 32, 0u },
  { NETF(lerp.u.anonymous.data[2]), 32, 0u },
  { NETF(solid), 24, 0u },
  { NETF(time2), -97, 0u },
  { NETF(legsAnim), 10, 1u },
  { NETF(torsoAnim), 10, 1u },
  { NETF(fTorsoPitch), 0, 1u },
  { NETF(fWaistPitch), 0, 1u },
  { NETF(iHeadIcon), 4, 1u },
  { NETF(iHeadIconTeam), 2, 1u },
  { NETF(lerp.apos.trDuration), 32, 1u },
  { NETF(lerp.u.anonymous.data[3]), 32, 1u },
  { NETF(lerp.u.anonymous.data[4]), 32, 1u },
  { NETF(lerp.u.anonymous.data[5]), 32, 1u },
  { NETF(partBits[0]), 32, 1u },
  { NETF(partBits[1]), 32, 1u },
  { NETF(partBits[2]), 32, 1u },
  { NETF(partBits[3]), 32, 1u }
}; // idb

#define NETF_OBJ(x) NETF_BASE(objective_t, x)

static const NetField objectiveFields[6] =
{
  { NETF_OBJ(origin[0]), 0, 0u },
  { NETF_OBJ(origin[1]), 0, 0u },
  { NETF_OBJ(origin[2]), 0, 0u },
  { NETF_OBJ(icon), 12, 0u },
  { NETF_OBJ(entNum), 10, 0u },
  { NETF_OBJ(teamNum), 4, 0u }
}; // idb

const int msg_hData[256] =
{
  274054,
  68777,
  40460,
  40266,
  48059,
  39006,
  48630,
  27692,
  17712,
  15439,
  12386,
  10758,
  9420,
  9979,
  9346,
  15256,
  13184,
  14319,
  7750,
  7221,
  6095,
  5666,
  12606,
  7263,
  7322,
  5807,
  11628,
  6199,
  7826,
  6349,
  7698,
  9656,
  28968,
  5164,
  13629,
  6058,
  4745,
  4519,
  5199,
  4807,
  5323,
  3433,
  3455,
  3563,
  6979,
  5229,
  5002,
  4423,
  14108,
  13631,
  11908,
  11801,
  10261,
  7635,
  7215,
  7218,
  9353,
  6161,
  5689,
  4649,
  5026,
  5866,
  8002,
  10534,
  15381,
  8874,
  11798,
  7199,
  12814,
  6103,
  4982,
  5972,
  6779,
  4929,
  5333,
  3503,
  4345,
  6098,
  14117,
  16440,
  6446,
  3062,
  4695,
  3085,
  4198,
  4013,
  3878,
  3414,
  5514,
  4092,
  3261,
  4740,
  4544,
  3127,
  3385,
  7688,
  11126,
  6417,
  5297,
  4529,
  6333,
  4210,
  7056,
  4658,
  6190,
  3512,
  2843,
  3479,
  9369,
  5203,
  4980,
  5881,
  7509,
  4292,
  6097,
  5492,
  4648,
  2996,
  4988,
  4163,
  6534,
  4001,
  4342,
  4488,
  6039,
  4827,
  7112,
  8654,
  26712,
  8688,
  9677,
  9368,
  7209,
  3399,
  4473,
  4677,
  11087,
  4094,
  3404,
  4176,
  6733,
  3702,
  11420,
  4867,
  5968,
  3475,
  3722,
  3560,
  4571,
  2720,
  3189,
  3099,
  4595,
  4044,
  4402,
  3889,
  4989,
  3186,
  3153,
  5387,
  8020,
  3322,
  3775,
  2886,
  4191,
  2879,
  3110,
  2576,
  3693,
  2436,
  4935,
  3017,
  3538,
  5688,
  3444,
  3410,
  9170,
  4708,
  3425,
  3273,
  3684,
  4564,
  6957,
  4817,
  5224,
  3285,
  3143,
  4227,
  5630,
  6053,
  5851,
  6507,
  13692,
  8270,
  8260,
  5583,
  7568,
  4082,
  3984,
  4574,
  6440,
  3533,
  2992,
  2708,
  5190,
  3889,
  3799,
  4582,
  6020,
  3464,
  4431,
  3495,
  2906,
  2243,
  3856,
  3321,
  8759,
  3928,
  2905,
  3875,
  4382,
  3885,
  5869,
  6235,
  10685,
  4433,
  4639,
  4305,
  4683,
  2849,
  3379,
  4683,
  5477,
  4127,
  3853,
  3515,
  4913,
  3601,
  5237,
  6617,
  9019,
  4857,
  4112,
  5180,
  5998,
  4925,
  4986,
  6365,
  7930,
  5948,
  8085,
  7732,
  8643,
  8901,
  9653,
  32647
}; // idb

// LWSS: check SV_GetAnalyzeEntityFields() if you change this (> 64)
const NetFieldList s_netFieldList[18] =
{
  { &entityStateFields[0], 59u},
  { &playerEntityStateFields[0], 59u },
  { &corpseEntityStateFields[0], 59u },
  { &itemEntityStateFields[0], 59u },
  { &missileEntityStateFields[0], 59u },
  { &entityStateFields[0], 59u },
  { &scriptMoverStateFields[0], 60u },
  { &soundBlendEntityStateFields[0], 59u },
  { &fxStateFields[0], 59u },
  { &loopFxEntityStateFields[0], 59u },
  { &entityStateFields[0], 59u },
  { &entityStateFields[0], 59u },
  { &helicopterEntityStateFields[0], 58u },
  { &planeStateFields[0], 60u },
  { &vehicleEntityStateFields[0], 60u },
  { &entityStateFields[0], 59u },
  { &entityStateFields[0], 59u },
  { &eventEntityStateFields[0], 59u }
};

void __cdecl TRACK_msg()
{
    track_static_alloc_internal(&msgHuff, 19476, "msgHuff", 9);
    //track_static_alloc_internal(kbitmask, 132, "kbitmask", 9);
    track_static_alloc_internal((void *)entityStateFields, 944, "entityStateFields", 9);
    track_static_alloc_internal((void *)eventEntityStateFields, 944, "eventEntityStateFields", 9);
    track_static_alloc_internal((void *)playerEntityStateFields, 944, "playerEntityStateFields", 9);
    track_static_alloc_internal((void *)corpseEntityStateFields, 944, "corpseEntityStateFields", 9);
    track_static_alloc_internal((void *)missileEntityStateFields, 944, "missileEntityStateFields", 9);
    track_static_alloc_internal((void *)itemEntityStateFields, 944, "itemEntityStateFields", 9);
    track_static_alloc_internal((void *)playerStateFields, 2256, "playerStateFields", 9);
    track_static_alloc_internal((void *)fxStateFields, 944, "fxStateFields", 9);
    track_static_alloc_internal((void *)scriptMoverStateFields, 960, "scriptMoverStateFields", 9);
    track_static_alloc_internal((void *)msg_hData, 1024, "msg_hData", 9);
}

const NetFieldList *__cdecl MSG_GetStateFieldListForEntityType(int eType)
{
    int v2; // [esp+0h] [ebp-4h]

    // IW3 and MP temporary events reuse the same anonymous union fields for
    // different event payloads. In particular, a slot can transition from a
    // physics-jolt payload (whose data[3] is the Z impulse) to EV_PLAY_FX
    // (whose data[3] is zero). MP marks this word NEVER_CHANGES because its
    // stock event set does not use it; that hint is false for campaign events.
    // Keep normal equality comparison and delta serialization, changing only
    // the metadata for data[3] on actual campaign temp events.
    if (DB_IsIW3CampaignSession() && eType > ET_EVENTS && eType < ET_EVENTS + EV_MAX_EVENTS)
    {
        static const std::array<NetField, 59> campaignEventFields = []
        {
            std::array<NetField, 59> fields{};
            std::copy(std::begin(eventEntityStateFields), std::end(eventEntityStateFields), fields.begin());
            for (NetField &field : fields)
            {
                if (!strcmp(field.name, "lerp.u.anonymous.data[3]"))
                {
                    field.changeHints = 0;
                    break;
                }
            }
            return fields;
        }();
        static const NetFieldList campaignEventList{
            campaignEventFields.data(), static_cast<uint32_t>(campaignEventFields.size()) };
        return &campaignEventList;
    }

    if (eType == ET_MG42 && DB_IsIW3CampaignSession())
    {
        static const auto fields = []
        {
            std::array<NetField, std::size(entityStateFields) + 1> result{};
            std::copy(std::begin(entityStateFields), std::end(entityStateFields), result.begin());
            result.back() = { NETF(lerp.u.anonymous.data[6]), 32, 0u };
            return result;
        }();
        static const NetFieldList list{ fields.data(), static_cast<uint32_t>(fields.size()) };
        return &list;
    }
    if (eType == ET_MG42 && DB_IsIW4CampaignSession())
    {
        static const auto fields = []
        {
            std::array<NetField, std::size(entityStateFields) + 1> result{};
            std::copy(std::begin(entityStateFields), std::end(entityStateFields), result.begin());
            result.back() = { NETF(lerp.u.turret.barrelSpinAngle), 0, 0u };
            return result;
        }();
        static const NetFieldList list{ fields.data(), static_cast<uint32_t>(fields.size()) };
        return &list;
    }
    if (eType == ET_T4_ACTOR && DB_IsIW3CampaignSession())
    {
        static const auto fields = []
        {
            std::array<NetField, std::size(entityStateFields) + 1> result{};
            std::copy(std::begin(entityStateFields), std::end(entityStateFields), result.begin());
            result.back() = { NETF(lerp.u.actor.campaignLinkTag), 32, 0u };
            return result;
        }();
        static const NetFieldList list{ fields.data(), static_cast<uint32_t>(fields.size()) };
        return &list;
    }
    if (eType == ET_T4_ACTOR && DB_IsT4CoopSession())
    {
        static const auto fields = []
        {
            std::array<NetField, std::size(entityStateFields) + 4> result{};
            std::copy(std::begin(entityStateFields), std::end(entityStateFields), result.begin());
            // Only the copied engine fields are initialized here. The four
            // T4 animation fields are appended below; ranging over `result`
            // also visits their zero-initialized names and crashes strcmp
            // during the first actor snapshot.
            for (size_t i = 0; i < std::size(entityStateFields); ++i)
            {
                NetField &field = result[i];
                if (!strcmp(field.name, "lerp.u.anonymous.data[6]"))
                {
                    field = { NETF(lerp.u.actor.aimAnimState), 32, 0u };
                    break;
                }
            }
            result[std::size(entityStateFields) + 0] = { NETF(lerp.u.actor.aimAnimIndicesPacked[0]), 32, 0u };
            result[std::size(entityStateFields) + 1] = { NETF(lerp.u.actor.aimAnimIndicesPacked[1]), 32, 0u };
            result[std::size(entityStateFields) + 2] = { NETF(lerp.u.actor.aimAnimIndicesPacked[2]), 32, 0u };
            result[std::size(entityStateFields) + 3] = { NETF(lerp.u.actor.aimPitch), 0, 0u };
            return result;
        }();
        static const NetFieldList list{ fields.data(), static_cast<uint32_t>(fields.size()) };
        return &list;
    }

    if (BG_IsT4ActorEntityType(eType))
        v2 = ET_GENERAL;
    else if (eType > ET_EVENTS)
        v2 = ET_EVENTS;
    else
        v2 = eType;
    return &s_netFieldList[v2];
}

const NetField *__cdecl MSG_GetArchivedEntityFieldList(bool t4Coop, uint32_t *numFields)
{
    iassert(numFields);
    if (!t4Coop)
    {
        *numFields = static_cast<uint32_t>(std::size(archivedEntityFields));
        return archivedEntityFields;
    }

    static const std::array<NetField, std::size(archivedEntityFields) + 4> fields = []
    {
        std::array<NetField, std::size(archivedEntityFields) + 4> result{};
        std::copy(std::begin(archivedEntityFields), std::end(archivedEntityFields), result.begin());
        result[std::size(archivedEntityFields) + 0] = {
            NETF_BASE(archivedEntity_s, s.lerp.u.actor.aimAnimIndicesPacked[0]), 32, 0u };
        result[std::size(archivedEntityFields) + 1] = {
            NETF_BASE(archivedEntity_s, s.lerp.u.actor.aimAnimIndicesPacked[1]), 32, 0u };
        result[std::size(archivedEntityFields) + 2] = {
            NETF_BASE(archivedEntity_s, s.lerp.u.actor.aimAnimIndicesPacked[2]), 32, 0u };
        result[std::size(archivedEntityFields) + 3] = {
            NETF_BASE(archivedEntity_s, s.lerp.u.actor.aimPitch), 0, 0u };
        return result;
    }();
    *numFields = static_cast<uint32_t>(fields.size());
    return fields.data();
}

void __cdecl MSG_WriteReliableCommandToBuffer(const char *pszCommand, char *pszBuffer, int iBufferSize)
{
    signed int v3; // ecx
    char *v4; // [esp+10h] [ebp-Ch]
    int iCommandLength; // [esp+14h] [ebp-8h]
    int i; // [esp+18h] [ebp-4h]

    v3 = strlen(pszCommand);
    iCommandLength = v3;
    if (v3 >= iBufferSize)
        Com_PrintWarning(
            CON_CHANNEL_SYSTEM,
            "WARNING: Reliable command is too long (%i/%i) and will be truncated: '%s'\n",
            v3,
            iBufferSize,
            pszCommand);
    if (!iCommandLength)
        Com_PrintWarning(CON_CHANNEL_SYSTEM, "WARNING: Empty reliable command\n");
    v4 = pszBuffer;
    for (i = 0; i < iBufferSize && pszCommand[i]; ++i)
    {
        *v4 = I_CleanChar(pszCommand[i]);
        if (*v4 == 37)
            *v4 = 46;
        ++v4;
    }
    if (i >= iBufferSize)
        pszBuffer[iBufferSize - 1] = 0;
    else
        pszBuffer[i] = 0;
}

void __cdecl MSG_WriteEntityIndex(SnapshotInfo_s *snapInfo, msg_t *msg, int index, int indexBits)
{
    iassert( !msg->readOnly );
    if (indexBits == 10 || indexBits == 12)
    {
        indexBits = Com_CurrentEntityIndexBits();
        index = Com_EntityNumberToWire(index);
    }

    if (msg_printEntityNums->current.enabled && SV_IsPacketDataNetworkData())
        Com_Printf(CON_CHANNEL_SERVER, "Writing entity num %i\n", index);

    iassert(index - msg->lastEntityRef > 0);

    if (index - msg->lastEntityRef == 1)
    {
        if (msg_printEntityNums->current.enabled && SV_IsPacketDataNetworkData())
            Com_Printf(CON_CHANNEL_SYSTEM, "Wrote entity num: 1 bit (inc)\n");
        MSG_WriteBit1(msg);
    }
    else
    {
        MSG_WriteBit0(msg);
        if (indexBits == 10 && index - msg->lastEntityRef < 16)
        {
            if (msg_printEntityNums->current.enabled && SV_IsPacketDataNetworkData())
                Com_Printf(CON_CHANNEL_SYSTEM, "Wrote entity num: %i bits (delta)\n", 6);
            
            iassert(index - msg->lastEntityRef > 0);

            MSG_WriteBit0(msg);
            MSG_WriteBits(msg, index - msg->lastEntityRef, 4u);
        }
        else
        {
            if (msg_printEntityNums->current.enabled && SV_IsPacketDataNetworkData())
                Com_Printf(CON_CHANNEL_SYSTEM, "Wrote entity num: %i bits (full)\n", indexBits + 2);

            if (indexBits == 10)
                MSG_WriteBit1(msg);

            MSG_WriteBits(msg, index, indexBits);
        }
    }
    msg->lastEntityRef = index;
}

static bool MSG_OriginDeltaFitsLegacyWindow(float value, float oldValue, int axis)
{
    const int roundedValue = SnapFloatToInt(value);
    const int roundedOldValue = SnapFloatToInt(oldValue);
    const int roundedCenter = svsHeader.mapCenter[axis] + 0.5f;
    const uint32_t packedOriginDelta =
        (roundedOldValue + 0x8000 - roundedCenter) ^ (roundedValue - roundedCenter + 0x8000);
    return GetMinBitCountForNum(packedOriginDelta) <= 16;
}

static void MSG_WriteFullPrecisionOrigin(msg_t *msg, float value)
{
    uint32_t valueBits;
    memcpy(&valueBits, &value, sizeof(valueBits));
    MSG_WriteBits(msg, valueBits, 32u);
}

void __cdecl MSG_WriteOriginFloat(const int clientNum, msg_t *msg, int bits, float value, float oldValue)
{
    int v5; // eax
    int MinBitCountForNum; // [esp+58h] [ebp-20h]
    int roundedValue; // [esp+60h] [ebp-18h]
    uint32_t roundedValuea; // [esp+60h] [ebp-18h]
    int truncDelta; // [esp+64h] [ebp-14h]
    int roundedOldValue; // [esp+68h] [ebp-10h]
    int roundedCenter; // [esp+6Ch] [ebp-Ch]
    int roundedCentera; // [esp+6Ch] [ebp-Ch]
    int index; // [esp+70h] [ebp-8h]
    int indexa; // [esp+70h] [ebp-8h]

    iassert( !msg->readOnly );
    roundedValue = SnapFloatToInt(value);    roundedOldValue = SnapFloatToInt(oldValue);
    truncDelta = roundedValue - roundedOldValue;
    SV_PacketDataIsOverhead(clientNum, msg);
    if (DB_IsIW3CampaignSession())
    {
        const int axis = bits == -92 ? 0 : 1;
        const bool fullPrecision = !MSG_OriginDeltaFitsLegacyWindow(value, oldValue, axis);
        if (fullPrecision)
        {
            MSG_WriteBit1(msg);
            SV_PacketDataIsOrigin(clientNum, msg);
            SV_TrackOriginFullBits(32);
            MSG_WriteFullPrecisionOrigin(msg, value);
            return;
        }
        MSG_WriteBit0(msg);
    }
    if ((uint32_t)(roundedValue - roundedOldValue + 64) >= 0x80)
    {
        MSG_WriteBit1(msg);
        if (bits == -92)
        {
            indexa = 0;
        }
        else
        {
            iassert( bits == MSG_FIELD_ORIGINY );
            indexa = 1;
        }
        iassert( svsHeaderValid );
        roundedCentera = (svsHeader.mapCenter[indexa] + 0.5);
        roundedValuea = (roundedOldValue + 0x8000 - roundedCentera) ^ (roundedValue - roundedCentera + 0x8000);
        SV_PacketDataIsOrigin(clientNum, msg);
        MinBitCountForNum = GetMinBitCountForNum(roundedValuea);
        if (MinBitCountForNum > 16)
        {
            if (indexa)
                Com_Error(
                    ERR_DROP,
                    "Entity with %s coordinate of %f is too far outside the playable area of the map.  The playable area goes from "
                    "( %f, %f, %f ) to ( %f, %f, %f )\n",
                    "Y",
                    value,
                    svsHeader.mapCenter[0] - 32768.0,
                    svsHeader.mapCenter[1] - 32768.0,
                    svsHeader.mapCenter[2] - 32768.0,
                    svsHeader.mapCenter[0] + 32768.0 - 1.0,
                    svsHeader.mapCenter[1] + 32768.0 - 1.0,
                    svsHeader.mapCenter[2] + 32768.0 - 1.0);
            else
                Com_Error(
                    ERR_DROP,
                    "Entity with %s coordinate of %f is too far outside the playable area of the map.  The playable area goes from "
                    "( %f, %f, %f ) to ( %f, %f, %f )\n",
                    "X",
                    value,
                    svsHeader.mapCenter[0] - 32768.0,
                    svsHeader.mapCenter[1] - 32768.0,
                    svsHeader.mapCenter[2] - 32768.0,
                    svsHeader.mapCenter[0] + 32768.0 - 1.0,
                    svsHeader.mapCenter[1] + 32768.0 - 1.0,
                    svsHeader.mapCenter[2] + 32768.0 - 1.0);
        }
        SV_TrackOriginFullBits(MinBitCountForNum);
        MSG_WriteBits(msg, roundedValuea, 0x10u);
    }
    else
    {
        MSG_WriteBit0(msg);
        SV_PacketDataIsOriginDelta(clientNum, msg);
        v5 = GetMinBitCountForNum(truncDelta + 64);
        SV_TrackOriginDeltaBits(v5);
        MSG_WriteBits(msg, truncDelta + 64, 7u);
        if (bits == -92)
        {
            index = 0;
        }
        else
        {
            iassert( bits == MSG_FIELD_ORIGINY );
            index = 1;
        }
        iassert( svsHeaderValid );
        roundedCenter = (svsHeader.mapCenter[index] + 0.5);
        if (GetMinBitCountForNum((roundedOldValue + 0x8000 - roundedCenter) ^ (roundedValue - roundedCenter + 0x8000)) > 16)
        {
            if (index)
                Com_Error(
                    ERR_DROP,
                    "Entity with %s coordinate of %f is too far outside the playable area of the map.  The playable area goes from "
                    "( %f, %f, %f ) to ( %f, %f, %f )\n",
                    "Y",
                    value,
                    svsHeader.mapCenter[0] - 32768.0,
                    svsHeader.mapCenter[1] - 32768.0,
                    svsHeader.mapCenter[2] - 32768.0,
                    svsHeader.mapCenter[0] + 32768.0 - 1.0,
                    svsHeader.mapCenter[1] + 32768.0 - 1.0,
                    svsHeader.mapCenter[2] + 32768.0 - 1.0);
            else
                Com_Error(
                    ERR_DROP,
                    "Entity with %s coordinate of %f is too far outside the playable area of the map.  The playable area goes from "
                    "( %f, %f, %f ) to ( %f, %f, %f )\n",
                    "X",
                    value,
                    svsHeader.mapCenter[0] - 32768.0,
                    svsHeader.mapCenter[1] - 32768.0,
                    svsHeader.mapCenter[2] - 32768.0,
                    svsHeader.mapCenter[0] + 32768.0 - 1.0,
                    svsHeader.mapCenter[1] + 32768.0 - 1.0,
                    svsHeader.mapCenter[2] + 32768.0 - 1.0);
        }
    }
}

void __cdecl MSG_WriteOriginZFloat(const int clientNum, msg_t *msg, float value, float oldValue)
{
    int v4; // eax
    int MinBitCountForNum; // eax
    int roundedValue; // [esp+58h] [ebp-14h]
    uint32_t roundedValuea; // [esp+58h] [ebp-14h]
    int truncDelta; // [esp+5Ch] [ebp-10h]
    int roundedOldValue; // [esp+60h] [ebp-Ch]
    int roundedCenter; // [esp+64h] [ebp-8h]
    int roundedCentera; // [esp+64h] [ebp-8h]

    iassert( !msg->readOnly );
    roundedValue = SnapFloatToInt(value);    roundedOldValue = SnapFloatToInt(oldValue);
    truncDelta = roundedValue - roundedOldValue;
    SV_PacketDataIsOverhead(clientNum, msg);
    if (DB_IsIW3CampaignSession())
    {
        const bool fullPrecision = !MSG_OriginDeltaFitsLegacyWindow(value, oldValue, 2);
        if (fullPrecision)
        {
            MSG_WriteBit1(msg);
            SV_PacketDataIsOrigin(clientNum, msg);
            SV_TrackOriginZFullBits(32);
            MSG_WriteFullPrecisionOrigin(msg, value);
            return;
        }
        MSG_WriteBit0(msg);
    }
    if ((uint32_t)(roundedValue - roundedOldValue + 64) >= 0x80)
    {
        MSG_WriteBit1(msg);
        iassert( svsHeaderValid );
        roundedCentera = (svsHeader.mapCenter[2] + 0.5);
        roundedValuea = (roundedOldValue + 0x8000 - roundedCentera) ^ (roundedValue - roundedCentera + 0x8000);
        SV_PacketDataIsOrigin(clientNum, msg);
        if (GetMinBitCountForNum(roundedValuea) > 16)
            Com_Error(
                ERR_DROP,
                "Entity with Z coordinate of %f is too far outside the playable area of the map.  The playable area goes from ( %"
                "f, %f, %f ) to ( %f, %f, %f )\n",
                value,
                svsHeader.mapCenter[0] - 32768.0,
                svsHeader.mapCenter[1] - 32768.0,
                svsHeader.mapCenter[2] - 32768.0,
                svsHeader.mapCenter[0] + 32768.0 - 1.0,
                svsHeader.mapCenter[1] + 32768.0 - 1.0,
                svsHeader.mapCenter[2] + 32768.0 - 1.0);
        MinBitCountForNum = GetMinBitCountForNum(roundedValuea);
        SV_TrackOriginZFullBits(MinBitCountForNum);
        MSG_WriteBits(msg, roundedValuea, 0x10u);
    }
    else
    {
        MSG_WriteBit0(msg);
        SV_PacketDataIsOriginDelta(clientNum, msg);
        iassert( svsHeaderValid );
        roundedCenter = (svsHeader.mapCenter[2] + 0.5);
        if (GetMinBitCountForNum((roundedOldValue + 0x8000 - roundedCenter) ^ (roundedValue - roundedCenter + 0x8000)) > 16)
            Com_Error(
                ERR_DROP,
                "Entity with Z coordinate of %f is too far outside the playable area of the map.  The playable area goes from ( %"
                "f, %f, %f ) to ( %f, %f, %f )\n",
                value,
                svsHeader.mapCenter[0] - 32768.0,
                svsHeader.mapCenter[1] - 32768.0,
                svsHeader.mapCenter[2] - 32768.0,
                svsHeader.mapCenter[0] + 32768.0 - 1.0,
                svsHeader.mapCenter[1] + 32768.0 - 1.0,
                svsHeader.mapCenter[2] + 32768.0 - 1.0);
        v4 = GetMinBitCountForNum(truncDelta + 64);
        SV_TrackOriginZDeltaBits(v4);
        MSG_WriteBits(msg, truncDelta + 64, 7u);
    }
}

bool __cdecl MSG_ValuesAreEqual(const SnapshotInfo_s *snapInfo, int bits, const int *fromF, const int *toF)
{
    bool result; // al

    if (*fromF == *toF)
        return 1;
    if (bits == -86 && DB_IsT4CoopSession())
    {
        // WaW/BO1 sends round((fontScale - 1) * 10) in six bits.
        result = SnapFloatToInt((*(const float *)fromF - 1.0f) * 10.0f)
            == SnapFloatToInt((*(const float *)toF - 1.0f) * 10.0f);
        return result;
    }
    switch (bits)
    {
    case -100:
    case -87:
        result = (uint16_t)(int)(*(float *)fromF * 182.0444488525391) == (uint16_t)(int)(*(float *)toF * 182.0444488525391);
        break;
    case -95:
        result = *fromF / 100 == *toF / 100;
        break;
    case -92:
    case -91:
    case -90:
        result = SnapFloatToInt(*(float *)fromF) == SnapFloatToInt(*(float *)toF);       
        break;
    default:
        result = 0;
        break;
    }
    return result;
}

void __cdecl MSG_WriteLastChangedField(msg_t *msg, int lastChangedFieldNum, uint32_t numFields)
{
    uint32_t idealBits; // [esp+0h] [ebp-4h]

    iassert( !msg->readOnly );
    iassert(lastChangedFieldNum <= numFields); // add from blops
    idealBits = GetMinBitCountForNum(numFields);
    MSG_WriteBits(msg, lastChangedFieldNum, idealBits);
}

void __cdecl MSG_WriteEventNum(int clientNum, msg_t *msg, uint8_t eventNum)
{
    iassert( !msg->readOnly );
    SV_PacketDataIsData(clientNum, msg);
    MSG_WriteByte(msg, eventNum);
    SV_PacketDataIsUnknown(clientNum, msg);
}

void __cdecl MSG_WriteEventParam(int clientNum, msg_t *msg, uint32_t eventParam)
{
    iassert( !msg->readOnly );
    SV_PacketDataIsData(clientNum, msg);
    if (DB_IsIW4CampaignSession())
        MSG_WriteBits(msg, eventParam & 0x1FFu, 9);
    else
        MSG_WriteByte(msg, eventParam);
    SV_PacketDataIsUnknown(clientNum, msg);
}

PacketEntityType __cdecl MSG_GetPacketEntityTypeForEType(int eType)
{
    PacketEntityType result; // eax

    switch (eType)
    {
    case ET_GENERAL:
        result = ANALYZE_DATATYPE_ENTITYTYPE_GENERALENTITY;
        break;
    case ET_PLAYER:
        result = ANALYZE_DATATYPE_ENTITYTYPE_PLAYERENTITY;
        break;
    case ET_PLAYER_CORPSE:
        result = ANALYZE_DATATYPE_ENTITYTYPE_PLAYERCORPSEENTITY;
        break;
    case ET_ITEM:
        result = ANALYZE_DATATYPE_ENTITYTYPE_ITEMENTITY;
        break;
    case ET_MISSILE:
        result = ANALYZE_DATATYPE_ENTITYTYPE_MISSILEENTITY;
        break;
    case ET_INVISIBLE:
        result = ANALYZE_DATATYPE_ENTITYTYPE_INVISIBLEENTITY;
        break;
    case ET_SCRIPTMOVER:
        result = ANALYZE_DATATYPE_ENTITYTYPE_SCRIPTMOVERENTITY;
        break;
    case ET_SOUND_BLEND:
        result = ANALYZE_DATATYPE_ENTITYTYPE_SOUNDBLENDENTITY;
        break;
    case ET_FX:
        result = ANALYZE_DATATYPE_ENTITYTYPE_FXENTITY;
        break;
    case ET_LOOP_FX:
        result = ANALYZE_DATATYPE_ENTITYTYPE_LOOPFXENTITY;
        break;
    case ET_PRIMARY_LIGHT:
        result = ANALYZE_DATATYPE_ENTITYTYPE_PRIMARYLIGHTENTITY;
        break;
    case ET_MG42:
        result = ANALYZE_DATATYPE_ENTITYTYPE_MG42ENTITY;
        break;
    case ET_HELICOPTER:
        result = ANALYZE_DATATYPE_ENTITYTYPE_HELICOPTER;
        break;
    case ET_PLANE:
        result = ANALYZE_DATATYPE_ENTITYTYPE_PLANE;
        break;
    case ET_VEHICLE:
        result = ANALYZE_DATATYPE_ENTITYTYPE_VEHICLE;
        break;
    case ET_VEHICLE_COLLMAP:
        result = ANALYZE_DATATYPE_ENTITYTYPE_VEHICLE_COLLMAP;
        break;
    case ET_VEHICLE_CORPSE:
        result = ANALYZE_DATATYPE_ENTITYTYPE_VEHICLE_CORPSE;
        break;
    default:
        result = ANALYZE_DATATYPE_ENTITYTYPE_TEMPENTITY;
        break;
    }
    return result;
}

uint32_t __cdecl MSG_GetBitCount(int bits, bool *estimate, int from, int to)
{
    const char *v5; // eax

    if (bits)
    {
        switch (bits)
        {
        case -89:
            *estimate = 1;
            return 33;
        case -88:
            *estimate = 0;
            return 32;
        case -99:
            *estimate = 1;
            return 33;
        case -100:
            *estimate = 0;
            return 17;
        case -87:
            *estimate = 0;
            return 16;
        case -86:
            if (DB_IsT4CoopSession())
            {
                *estimate = 0;
                return 6;
            }
            *estimate = 0;
            return 5;
        case -85:
            *estimate = 0;
            if ((from & 0xFFFFFF00) == (to & 0xFFFFFF00))
            {
                if (((_BYTE)from || (uint8_t)to != 255) && ((uint8_t)from != 255 || (_BYTE)to))
                    return 7;
                else
                    return 2;
            }
            else
            {
                return 34;
            }
        case -97:
            *estimate = 1;
            return 9;
        case -98:
            *estimate = 0;
            return 6;
        case -96:
            *estimate = 1;
            return 3;
        case -94:
            *estimate = 0;
            return 8;
        case -93:
            *estimate = 0;
            return 8;
        case -92:
        case -91:
            *estimate = 1;
            return 17;
        case -90:
            *estimate = 1;
            return 17;
        case -95:
            *estimate = 0;
            return 7;
        default:
            if (bits < -50 && !alwaysfails)
            {
                v5 = va("Missed a MSG_ case in MSG_WriteDeltaField - value is %i", bits);
                MyAssertHandler(".\\qcommon\\sv_msg_write_mp.cpp", 844, 0, v5);
            }
            *estimate = 0;
            return abs(bits) + 1;
        }
    }
    else
    {
        *estimate = 1;
        return 33;
    }
}

void __cdecl MSG_WriteEntity(
    SnapshotInfo_s *snapInfo,
    msg_t *msg,
    int time,
    const entityState_s *from,
    const entityState_s *to,
    int force)
{
    char *EntityTypeName; // eax
    int eType; // [esp+4Ch] [ebp-4h]

    PROF_SCOPED("WriteEntity");
    iassert(!msg->readOnly);
    iassert(from->eventParm <= 0xff);

    if (to)
    {
        eType = to->eType;
        snapInfo->packetEntityType = MSG_GetPacketEntityTypeForEType(eType);
        MSG_WriteEntityDeltaForEType(snapInfo, msg, time, eType, from, to, force);
    }
    else
    {
        iassert( from );
        if (sv_debugPacketContents->current.enabled)
        {
            EntityTypeName = BG_GetEntityTypeName(from->eType);
            Com_Printf(CON_CHANNEL_SERVER, "Removing entity %i - object is type %i (%s)\n", from->number, from->eType, EntityTypeName);
        }
        snapInfo->packetEntityType = MSG_GetPacketEntityTypeForEType(from->eType);
        MSG_WriteEntityRemoval(snapInfo, msg, (const uint8_t *)from, Com_CurrentEntityIndexBits(), 0);
    }
}

void __cdecl MSG_WriteEntityRemoval(
    SnapshotInfo_s *snapInfo,
    msg_t *msg,
    const uint8_t *from,
    int indexBits,
    bool changeBit)
{
    iassert( from );
    iassert( !msg->readOnly );
    if (cl_shownet && (cl_shownet->current.integer >= 2 || cl_shownet->current.integer == -1))
        Com_Printf(CON_CHANNEL_SYSTEM, "W|%3i: #%-3i remove\n", msg->cursize, *(uint32_t *)from);
    if (sv_debugPacketContents->current.enabled)
        Com_Printf(CON_CHANNEL_SYSTEM, "Entity was removed\n");
    SV_PacketDataIsOverhead(snapInfo->clientNum, msg);
    if (changeBit)
        MSG_WriteBit1(msg);
    SV_PacketDataIsEntityNum(snapInfo->clientNum, msg);
    MSG_WriteEntityIndex(snapInfo, msg, *(uint32_t *)from, indexBits);
    SV_PacketDataIsOverhead(snapInfo->clientNum, msg);
    MSG_WriteBit1(msg);
    SV_PacketDataIsUnknown(snapInfo->clientNum, msg);
}

void __cdecl MSG_WriteEntityDeltaForEType(
    SnapshotInfo_s *snapInfo,
    msg_t *msg,
    int time,
    int eType,
    const entityState_s *from,
    const entityState_s *to,
    int force)
{
    char *EntityTypeName; // eax
    int bits; // [esp+0h] [ebp-8h]
    const NetFieldList *fieldList; // [esp+4h] [ebp-4h]

    iassert( !msg->readOnly );
    fieldList = MSG_GetStateFieldListForEntityType(eType);
    snapInfo->fieldChanges = (int *)&orderInfo;
    bits = MSG_WriteEntityDelta(
        snapInfo,
        msg,
        time,
        (const uint8_t *)from,
        (const uint8_t *)to,
        force,
        fieldList->count,
        Com_CurrentEntityIndexBits(),
        fieldList->array);
    if (DB_IsIW3CampaignSession() && Dvar_GetBool("iw3_campaignIntroDiagnostics")
        && to->number < MAX_GENTITIES
        && (to->number == 2021 || to->number == 2022 || to->number == 2023 || to->number == 2024
            || to->number == 2025 || to->number == 2026 || to->number == 2027
            || to->number == 2029 || to->number == 2030 || to->number == 2031 || to->number == 2814))
    {
        static bool loggedCrewWireState[MAX_GENTITIES]{};
        if (!loggedCrewWireState[to->number] && bits)
        {
            loggedCrewWireState[to->number] = true;
            Com_Printf(CON_CHANNEL_SERVER,
                "Crew Expendable entity wire: time %d entity %u idBits %d type %u model %u flags 0x%x solid 0x%x origin [%.1f %.1f %.1f] trajectory %u deltaBits %d.\n",
                time, to->number, Com_CurrentEntityIndexBits(), to->eType, to->index.xmodel,
                to->lerp.eFlags, to->solid, to->lerp.pos.trBase[0], to->lerp.pos.trBase[1],
                to->lerp.pos.trBase[2], to->lerp.pos.trType, bits);
        }
    }
    if (DB_IsIW3CampaignSession() && to->number == 1568 && to->eType == ET_FX && to->un1.scale == 61)
    {
        static bool loggedLightningSnapshot = false;
        if (!loggedLightningSnapshot && bits)
        {
            loggedLightningSnapshot = true;
            Com_Printf(CON_CHANNEL_SERVER,
                "IW3 FX snapshot trace: entity %u fxId %u origin %.9g %.9g %.9g baseline %.9g %.9g %.9g deltaBits %d\n",
                to->number, to->un1.scale,
                to->lerp.pos.trBase[0], to->lerp.pos.trBase[1], to->lerp.pos.trBase[2],
                from->lerp.pos.trBase[0], from->lerp.pos.trBase[1], from->lerp.pos.trBase[2], bits);
        }
    }
    SV_TrackETypeBytes(eType, bits);
    if (bits)
    {
        if (sv_debugPacketContents->current.enabled)
        {
            EntityTypeName = BG_GetEntityTypeName(to->eType);
            Com_Printf(
                CON_CHANNEL_SERVER,
                "^^ Entity delta entnum %i - object is type %i (%s) - took %i bits\n",
                to->number,
                to->eType,
                EntityTypeName,
                bits);
        }
    }
}

int __cdecl MSG_WriteEntityDelta(
    SnapshotInfo_s *snapInfo,
    msg_t *msg,
    int time,
    const uint8_t *from,
    const uint8_t *to,
    int force,
    int numFields,
    int indexBits,
    const NetField *stateFields)
{
    const char *v9; // eax
    int startBits; // [esp+0h] [ebp-18h]
    const NetField *field; // [esp+4h] [ebp-14h]
    const NetField *fielda; // [esp+4h] [ebp-14h]
    int lc; // [esp+8h] [ebp-10h]
    int *toF; // [esp+Ch] [ebp-Ch]
    int *fromF; // [esp+10h] [ebp-8h]
    signed int i; // [esp+14h] [ebp-4h]
    int ia; // [esp+14h] [ebp-4h]

    startBits = MSG_GetUsedBitCount(msg);
    iassert( !msg->readOnly );
    iassert( to );
    if (*(uint32_t *)to >= (uint32_t)(1 << indexBits))
    {
        v9 = va("to = %i, bits = %i", *(uint32_t *)to, indexBits);
        MyAssertHandler(
            ".\\qcommon\\sv_msg_write_mp.cpp",
            1449,
            0,
            "%s\n\t%s",
            "*reinterpret_cast< const uint * >( to ) < (1u << indexBits)",
            v9);
    }
    lc = 0;
    i = 0;
    field = stateFields;
    while (i < numFields)
    {
        fromF = (int *)&from[field->offset];
        toF = (int *)&to[field->offset];
        if (!MSG_ValuesAreEqual(snapInfo, field->bits, fromF, toF))
        {
            iassert( *fromF != *toF );
            SV_TrackFieldChange(snapInfo->clientNum, snapInfo->packetEntityType, i);
            lc = i + 1;
        }
        ++i;
        ++field;
    }
    iassert( (lc >= 0 && lc <= numFields) );
    if (lc)
    {
        if (sv_debugPacketContents->current.enabled)
            Com_Printf(CON_CHANNEL_SYSTEM, "Entity had a delta\n");
        if (sv_debugPacketContents->current.enabled)
            Com_Printf(CON_CHANNEL_SYSTEM, "Writing index number %i\n", *(uint32_t *)to);
        SV_PacketDataIsEntityNum(snapInfo->clientNum, msg);
        MSG_WriteEntityIndex(snapInfo, msg, *(uint32_t *)to, indexBits);
        if (sv_debugPacketContents->current.enabled)
            Com_Printf(CON_CHANNEL_SYSTEM, "Writing 0,1 to say it's not removed and we have a delta\n");
        SV_PacketDataIsOverhead(snapInfo->clientNum, msg);
        MSG_WriteBit0(msg);
        MSG_WriteBit1(msg);
        if (sv_debugPacketContents->current.enabled)
            Com_Printf(CON_CHANNEL_SYSTEM, "Writing byte for how many fields changed (%i)\n", lc);
        SV_PacketDataIsLastFieldChanged(snapInfo->clientNum, msg);
        MSG_WriteLastChangedField(msg, lc, DB_IsT4CoopSession() ? 64u : numFields);
        ia = 0;
        fielda = stateFields;
        while (ia < lc)
        {
            SV_PacketDataIsUnknown(snapInfo->clientNum, msg);
            if (sv_debugPacketContents->current.enabled)
                Com_Printf(CON_CHANNEL_SYSTEM, "Writing delta for field %i (%s)\n", ia, fielda->name);
            MSG_WriteDeltaField(snapInfo, msg, time, from, to, fielda++, ia++, 0);
        }
        SV_PacketDataIsUnknown(snapInfo->clientNum, msg);
        return MSG_GetUsedBitCount(msg) - startBits;
    }
    else if (force)
    {
        if (sv_debugPacketContents->current.enabled)
            Com_Printf(CON_CHANNEL_SYSTEM, "Entity did not change, but we're forcing a send to say this\n");
        SV_PacketDataIsEntityNum(snapInfo->clientNum, msg);
        MSG_WriteEntityIndex(snapInfo, msg, *(uint32_t *)to, indexBits);
        SV_PacketDataIsOverhead(snapInfo->clientNum, msg);
        MSG_WriteBit0(msg);
        MSG_WriteBit0(msg);
        SV_PacketDataIsUnknown(snapInfo->clientNum, msg);
        return MSG_GetUsedBitCount(msg) - startBits;
    }
    else
    {
        SV_PacketDataIsUnknown(snapInfo->clientNum, msg);
        return 0;
    }
}

void __cdecl MSG_WriteDeltaField(
    SnapshotInfo_s *snapInfo,
    msg_t *msg,
    int time,
    const uint8_t *from,
    const uint8_t *to,
    const NetField *field,
    int fieldNum,
    bool forceSend)
{
    const char *EntityTypeString; // eax
    int v9; // eax
    int v10; // eax
    int v11; // eax
    const char *v12; // eax
    float v16; // [esp+20h] [ebp-5Ch]
    const hudelem_color_t *fromColor; // [esp+44h] [ebp-38h]
    const hudelem_color_t *toColor; // [esp+48h] [ebp-34h]
    int zeroVal; // [esp+4Ch] [ebp-30h] BYREF
    int trunc; // [esp+50h] [ebp-2Ch]
    int oldTrunc; // [esp+54h] [ebp-28h]
    const int *toF; // [esp+58h] [ebp-24h]
    uint8_t *b; // [esp+5Ch] [ebp-20h]
    float oldFloat; // [esp+60h] [ebp-1Ch]
    int bits; // [esp+64h] [ebp-18h]
    const int *fromF; // [esp+68h] [ebp-14h]
    float fullFloat; // [esp+6Ch] [ebp-10h]
    float oldValue; // [esp+70h] [ebp-Ch]
    int partialBits; // [esp+74h] [ebp-8h]
    int value; // [esp+78h] [ebp-4h] BYREF
    int entityWireFrom;
    int entityWireTo;
    bool entityNumberField;
    NetField adjustedField;

    iassert( !msg->readOnly );
    entityNumberField = MSG_IsSessionEntityNumberField(field);
    const bool extendedLoopSound = DB_IsIW4CampaignSession() && field->bits == 8
        && (!strcmp(field->name, "loopSound") || !strcmp(field->name, "s.loopSound"));
    if (entityNumberField || extendedLoopSound || (DB_IsIW3CampaignSession() && !strcmp(field->name, "weapFlags")))
    {
        adjustedField = *field;
        if (extendedLoopSound)
            adjustedField.bits = 9;
        else if (!strcmp(field->name, "weapFlags"))
            adjustedField.bits = 12; // IW3 SP player-state wire width
        else if (Com_CurrentEntityIndexBits() == 12)
            adjustedField.bits = 12;
        field = &adjustedField;
    }
    fromF = (const int *)&from[field->offset];
    toF = (const int *)&to[field->offset];
    if (forceSend)
    {
        zeroVal = 0;
        fromF = &zeroVal;
    }
    if (entityNumberField && Com_CurrentEntityIndexBits() != 12)
    {
        entityWireFrom = Com_EntityNumberToWire(*fromF);
        entityWireTo = Com_EntityNumberToWire(*toF);
        fromF = &entityWireFrom;
        toF = &entityWireTo;
    }
    if (field->changeHints != 2)
    {
        if (!forceSend && MSG_ValuesAreEqual(snapInfo, field->bits, fromF, toF))
        {
            SV_PacketDataIsOverhead(snapInfo->clientNum, msg);
            MSG_WriteBit0(msg);
            SV_PacketDataIsUnknown(snapInfo->clientNum, msg);
            return;
        }
        iassert( forceSend || *fromF != *toF );
        if (field->changeHints == 1 && (!snapInfo->fromBaseline || fieldNum))
        {
            EntityTypeString = SV_GetEntityTypeString(snapInfo->packetEntityType);
            if (snapInfo->packetEntityType == ANALYZE_DATATYPE_ENTITYTYPE_TEMPENTITY)
            {
                const entityState_s *entity = reinterpret_cast<const entityState_s *>(to);
                Com_PrintError(
                    CON_CHANNEL_SERVER,
                    "Field %s changed for eType %s when we thought it never would (entityStateType=%d event=%d entity=%d eventParm=%d data3=0x%08x before=0x%08x after=0x%08x)\n",
                    field->name,
                    EntityTypeString,
                    entity->eType,
                    entity->eType - ET_EVENTS,
                    entity->number,
                    entity->eventParm,
                    entity->lerp.u.anonymous.data[3],
                    static_cast<uint32_t>(*fromF), static_cast<uint32_t>(*toF));
            }
            else
            {
                Com_PrintError(
                    CON_CHANNEL_SERVER,
                    "Field %s changed for eType %s when we thought it never would\n",
                    field->name,
                    EntityTypeString);
            }
        }
        SV_PacketDataIsOverhead(snapInfo->clientNum, msg);
        MSG_WriteBit1(msg);
    }
    ++snapInfo->fieldChanges[fieldNum];
    if (field->bits)
    {
        switch (field->bits)
        {
        case 0xFFFFFFA7:
            fullFloat = *(float *)toF;
            trunc = (int)fullFloat;
            oldFloat = *(float *)fromF;
            oldTrunc = (int)oldFloat;
            SV_PacketDataIsOverhead(snapInfo->clientNum, msg);
            if (fullFloat != (double)trunc || LODWORD(fullFloat) == 0x80000000 || (uint32_t)(trunc + 4096) >= 0x2000)
            {
                MSG_WriteBit1(msg);
                SV_PacketDataIsLargeFloat(snapInfo->clientNum, msg);
                MSG_WriteLong(msg, *fromF ^ *toF);
            }
            else
            {
                MSG_WriteBit0(msg);
                SV_PacketDataIsSmallFloat(snapInfo->clientNum, msg);
                trunc += 4096;
                trunc ^= oldTrunc + 4096;
                MSG_WriteBits(msg, trunc, 5u);
                MSG_WriteByte(msg, trunc >> 5);
            }
            goto LABEL_103;
        case 0xFFFFFFA8:
            SV_PacketDataIsLargeFloat(snapInfo->clientNum, msg);
            MSG_WriteLong(msg, *fromF ^ *toF);
            goto LABEL_103;
        case 0xFFFFFF9D:
            fullFloat = *(float *)toF;
            trunc = (int)fullFloat;
            oldFloat = *(float *)fromF;
            oldTrunc = (int)oldFloat;
            if (fullFloat != 0.0 || LODWORD(fullFloat) == 0x80000000)
            {
                SV_PacketDataIsOverhead(snapInfo->clientNum, msg);
                MSG_WriteBit1(msg);
                if (LODWORD(fullFloat) == 0x80000000 || fullFloat != (double)trunc || (uint32_t)(trunc + 2048) >= 0x1000)
                {
                    SV_PacketDataIsOverhead(snapInfo->clientNum, msg);
                    MSG_WriteBit1(msg);
                    SV_PacketDataIsLargeFloat(snapInfo->clientNum, msg);
                    MSG_WriteLong(msg, *fromF ^ *toF);
                }
                else
                {
                    MSG_WriteBit0(msg);
                    SV_PacketDataIsSmallFloat(snapInfo->clientNum, msg);
                    trunc += 2048;
                    trunc ^= oldTrunc + 2048;
                    MSG_WriteBits(msg, trunc, 4u);
                    MSG_WriteByte(msg, trunc >> 4);
                }
            }
            else
            {
                SV_PacketDataIsZeroFloat(snapInfo->clientNum, msg);
                MSG_WriteBit0(msg);
            }
            if ((uint32_t)(__int64)(*(float *)toF + 2048.0) >= 0x1000)
                MyAssertHandler(
                    ".\\qcommon\\sv_msg_write_mp.cpp",
                    1068,
                    0,
                    "*(float *)toF + HUDELEM_COORD_BIAS doesn't index 1 << HUDELEM_COORD_BITS\n\t%i not in [0, %i)",
                    (int)(*(float *)toF + 2048.0),
                    4096);
            goto LABEL_103;
        case 0xFFFFFF9C:
            if (*toF)
            {
                SV_PacketDataIsOverhead(snapInfo->clientNum, msg);
                MSG_WriteBit1(msg);
                fullFloat = *(float *)toF;
                SV_PacketDataIsSmallAngle(snapInfo->clientNum, msg);
                MSG_WriteAngle16(msg, fullFloat);
            }
            else
            {
                SV_PacketDataIsZeroAngle(snapInfo->clientNum, msg);
                MSG_WriteBit0(msg);
            }
            goto LABEL_103;
        case 0xFFFFFFA9:
            SV_PacketDataIsOverhead(snapInfo->clientNum, msg);
            fullFloat = *(float *)toF;
            SV_PacketDataIsSmallAngle(snapInfo->clientNum, msg);
            MSG_WriteAngle16(msg, fullFloat);
            goto LABEL_103;
        case 0xFFFFFFAA:
            fullFloat = *(float *)toF;
            if (DB_IsT4CoopSession())
            {
                // Match the BO1/WaW snapshot codec. Six-bit truncation is part
                // of the retail wire format for these larger scripted scales.
                trunc = SnapFloatToInt((fullFloat - 1.0f) * 10.0f);
                MSG_WriteBits(msg, trunc, 6u);
            }
            else
            {
                v16 = (fullFloat - 1.399999976158142) * 10.0f;
                trunc = SnapFloatToInt(v16);
                if (!MSG_CheckWritingEnoughBits(trunc, 5u))
                {
                    Com_PrintError(CON_CHANNEL_SERVER,
                        "CoD4 fontScale %.6g quantizes to %d, outside its 5-bit representation.\n",
                        static_cast<double>(fullFloat), trunc);
                }
                MSG_WriteBits(msg, trunc, 5u);
            }
            goto LABEL_103;
        }
        if (field->bits != -85)
        {
            switch (field->bits)
            {
            case 0xFFFFFF9F:
                MSG_WriteDeltaTime(snapInfo->clientNum, msg, time, *toF);
                break;
            case 0xFFFFFF9E:
                MSG_Write24BitFlag(snapInfo->clientNum, msg, *fromF, *toF);
                break;
            case 0xFFFFFFA0:
                MSG_WriteGroundEntityNum(snapInfo->clientNum, msg, *toF);
                break;
            case 0xFFFFFFA2:
                MSG_WriteEventNum(snapInfo->clientNum, msg, *toF);
                break;
            case 0xFFFFFFA3:
                MSG_WriteEventParam(snapInfo->clientNum, msg, *toF);
                break;
            case 0xFFFFFFA4:
            case 0xFFFFFFA5:
                fullFloat = *(float *)toF;
                oldValue = *(float *)fromF;
                //HIDWORD(v13) = msg;
                //LODWORD(v13) = snapInfo->clientNum;
                //MSG_WriteOriginFloat(v13, field->bits, fullFloat, oldValue);
                MSG_WriteOriginFloat(snapInfo->clientNum, msg, field->bits, fullFloat, oldValue);
                break;
            case 0xFFFFFFA6:
                fullFloat = *(float *)toF;
                oldValue = *(float *)fromF;
                if (!DB_IsIW3CampaignSession() && (fullFloat < -32768.0f || fullFloat > 32767.0f))
                {
                    Com_PrintError(CON_CHANNEL_SERVER,
                        "Snapshot origin Z outside network bounds: T4 co-op %d, packet type %d, object field %u, field '%s', client %d, value %.3f, old value %.3f, baseline %d.\n",
                        DB_IsT4CoopSession(),
                        static_cast<int>(snapInfo->packetEntityType), *reinterpret_cast<const uint32_t *>(to),
                        field->name, snapInfo->clientNum, fullFloat, oldValue, snapInfo->fromBaseline);
                }
                //HIDWORD(v14) = msg;
                //LODWORD(v14) = snapInfo->clientNum;
                //MSG_WriteOriginZFloat(v14, fullFloat, oldValue);
                MSG_WriteOriginZFloat(snapInfo->clientNum, msg, fullFloat, oldValue);
                break;
            case 0xFFFFFFA1:
                value = *toF;
                if (sv_debugPacketContents->current.enabled)
                    Com_Printf(CON_CHANNEL_SYSTEM, "Sending %i as playerstate timer value (%ims granularity)\n", value, 100);
                MSG_WriteBits(msg, value / 100, 7u);
                break;
            default:
                if (field->bits < -50 && !alwaysfails)
                {
                    v12 = va("Missed a MSG_ case in MSG_WriteDeltaField - value is %i", field->bits);
                    MyAssertHandler(".\\qcommon\\sv_msg_write_mp.cpp", 1190, 0, v12);
                }
                if (*toF)
                {
                    SV_PacketDataIsOverhead(snapInfo->clientNum, msg);
                    MSG_WriteBit1(msg);
                    bits = abs(field->bits);
                    value = *toF;
                    value ^= *fromF;
                    if (!MSG_CheckWritingEnoughBits(value, bits))
                    {
                        if (snapInfo->packetEntityType == ANALYZE_DATATYPE_ENTITYTYPE_ARCHIVEDENTITY)
                        {
                            const auto *archived = reinterpret_cast<const archivedEntity_s *>(
                                reinterpret_cast<const uint8_t *>(toF) - field->offset);
                            Com_PrintError(CON_CHANNEL_ERROR,
                                "Not enough bits written: %d for %s (%d), archived entity %d eType %d old %d new %d\n",
                                value, field->name, bits, archived->s.number, archived->s.eType, *fromF, *toF);
                        }
                        else
                        {
                            Com_PrintError(CON_CHANNEL_ERROR,
                                "Not enough bits written: %d for %s (%d), packet type %s old %d new %d\n",
                                value, field->name, bits, SV_GetEntityTypeString(snapInfo->packetEntityType),
                                *fromF, *toF);
                        }
                    }
                    partialBits = bits & 7;
                    SV_PacketDataIsData(snapInfo->clientNum, msg);
                    if (partialBits)
                    {
                        MSG_WriteBits(msg, value, partialBits);
                        bits -= partialBits;
                        value >>= partialBits;
                    }
                    while (bits)
                    {
                        MSG_WriteByte(msg, value);
                        value >>= 8;
                        bits -= 8;
                    }
                }
                else
                {
                    SV_PacketDataIsZeroInt(snapInfo->clientNum, msg);
                    MSG_WriteBit0(msg);
                }
                break;
            }
            goto LABEL_103;
        }
        toColor = (const hudelem_color_t *)toF;
        fromColor = (const hudelem_color_t *)fromF;
        if ((*((uint8_t *)fromF + 3) != 255 || *((_BYTE *)toF + 3))
            && (*((_BYTE *)fromF + 3) || *((uint8_t *)toF + 3) != 255)
            || memcmp(fromF, toF, 3u))
        {
            MSG_WriteBit0(msg);
            if (fromColor->r == toColor->r && fromColor->g == toColor->g && fromColor->b == toColor->b)
            {
                MSG_WriteBit1(msg);
            }
            else
            {
                MSG_WriteBit0(msg);
                MSG_WriteByte(msg, toColor->r);
                MSG_WriteByte(msg, toColor->g);
                MSG_WriteByte(msg, toColor->b);
            }
            MSG_WriteBits(msg, (int)toColor->a >> 3, 5u);
            goto LABEL_103;
        }
    }
    else
    {
        fullFloat = *(float *)toF;
        trunc = (int)fullFloat;
        oldFloat = *(float *)fromF;
        oldTrunc = (int)oldFloat;
        if (fullFloat != 0.0)
        {
            SV_PacketDataIsOverhead(snapInfo->clientNum, msg);
            MSG_WriteBit1(msg);
            if (LODWORD(fullFloat) == 0x80000000
                || fullFloat != (double)trunc
                || (uint32_t)(trunc + 4096) >= 0x2000
                || (uint32_t)(oldTrunc + 4096) >= 0x2000)
            {
                MSG_WriteBit1(msg);
                SV_PacketDataIsLargeFloat(snapInfo->clientNum, msg);
                value = *fromF ^ *toF;
                MSG_WriteLong(msg, value);
                b = (uint8_t *)&value;
                bits = Huff_bitCount(&msgHuff.compressDecompress, (uint8_t)value);
                v9 = Huff_bitCount(&msgHuff.compressDecompress, b[1]);
                bits += v9;
                v10 = Huff_bitCount(&msgHuff.compressDecompress, b[2]);
                bits += v10;
                v11 = Huff_bitCount(&msgHuff.compressDecompress, b[3]);
                bits += v11;
                SV_TrackFloatCompressedBits(bits);
            }
            else
            {
                MSG_WriteBit0(msg);
                SV_PacketDataIsSmallFloat(snapInfo->clientNum, msg);
                trunc += 4096;
                trunc ^= oldTrunc + 4096;
                if ((uint32_t)trunc >= 0x2000)
                    MyAssertHandler(
                        ".\\qcommon\\sv_msg_write_mp.cpp",
                        953,
                        0,
                        "trunc not in [0, (1 << FLOAT_INT_BITS) - 1]\n\t%i not in [%i, %i]",
                        trunc,
                        0,
                        0x1FFF);
                MSG_WriteBits(msg, trunc, 5u);
                MSG_WriteByte(msg, trunc >> 5);
            }
            goto LABEL_103;
        }
        SV_PacketDataIsZeroFloat(snapInfo->clientNum, msg);
        MSG_WriteBit0(msg);
        if (LODWORD(fullFloat) != 0x80000000)
        {
            MSG_WriteBit0(msg);
            goto LABEL_103;
        }
    }
    MSG_WriteBit1(msg);
LABEL_103:
    SV_PacketDataIsUnknown(snapInfo->clientNum, msg);
}

void __cdecl MSG_WriteDeltaTime(int clientNum, msg_t *msg, int timeBase, int time)
{
    iassert( !msg->readOnly );
    if (time - timeBase > 0 || time - timeBase <= -256)
    {
        SV_PacketDataIsOverhead(clientNum, msg);
        MSG_WriteBit1(msg);
        SV_PacketDataIsTime(clientNum, msg);
        MSG_WriteLong(msg, time);
        SV_PacketDataIsUnknown(clientNum, msg);
    }
    else
    {
        SV_PacketDataIsOverhead(clientNum, msg);
        MSG_WriteBit0(msg);
        SV_PacketDataIsTimeDelta(clientNum, msg);
        MSG_WriteBits(msg, timeBase - time, 8u);
        SV_PacketDataIsUnknown(clientNum, msg);
    }
}

void __cdecl MSG_Write24BitFlag(int clientNum, msg_t *msg, int oldFlags, int newFlags)
{
    int bits; // [esp+0h] [ebp-10h]
    uint32_t changedBitIndex; // [esp+4h] [ebp-Ch]
    int flagDiff; // [esp+8h] [ebp-8h]
    int value; // [esp+Ch] [ebp-4h]

    iassert( !msg->readOnly );
    flagDiff = newFlags ^ oldFlags;
    iassert( flagDiff );
    if ((flagDiff & (flagDiff - 1)) != 0)
    {
        SV_PacketDataIsOverhead(clientNum, msg);
        MSG_WriteBit1(msg);
        value = newFlags;
        bits = 24;
        SV_PacketDataIsData(clientNum, msg);
        while (bits)
        {
            MSG_WriteByte(msg, value);
            value >>= 8;
            bits -= 8;
        }
    }
    else
    {
        changedBitIndex = 0;
        while ((flagDiff & 1) == 0)
        {
            ++changedBitIndex;
            flagDiff >>= 1;
        }
        if (changedBitIndex > 0x18)
            MyAssertHandler(
                ".\\qcommon\\sv_msg_write_mp.cpp",
                567,
                0,
                "%s\n\t(changedBitIndex) = %i",
                "(changedBitIndex >= 0 && changedBitIndex <= 24)",
                changedBitIndex);
        if ((1 << changedBitIndex) ^ newFlags ^ oldFlags)
            MyAssertHandler(
                ".\\qcommon\\sv_msg_write_mp.cpp",
                568,
                0,
                "%s",
                "( ( oldFlags ^ newFlags ) ^ ( 1 << changedBitIndex ) ) == 0");
        SV_PacketDataIsOverhead(clientNum, msg);
        MSG_WriteBit0(msg);
        SV_PacketDataIs24BitFlagIndex(clientNum, msg);
        MSG_WriteBits(msg, changedBitIndex, 5u);
        iassert( !msg->overflowed );
    }
    SV_PacketDataIsUnknown(clientNum, msg);
}

void __cdecl MSG_WriteGroundEntityNum(int clientNum, msg_t *msg, int groundEntityNum)
{
    int bits;
    int shift;
    int chunk;
    int value;

    iassert( !msg->readOnly );
    if (groundEntityNum == ENTITYNUM_WORLD || (SV_PacketDataIsOverhead(clientNum, msg), MSG_WriteBit0(msg), !groundEntityNum))
    {
        SV_PacketDataIsGroundEntity(clientNum, msg);
        MSG_WriteBit1(msg);
    }
    else
    {
        MSG_WriteBit0(msg);
        SV_PacketDataIsGroundEntity(clientNum, msg);
        bits = Com_CurrentEntityIndexBits();
        value = Com_EntityNumberToWire(groundEntityNum);
        MSG_WriteBits(msg, value, 2u);
        for (shift = 2; shift < bits; shift += chunk)
        {
            chunk = bits - shift;
            if (chunk > 8)
                chunk = 8;
            MSG_WriteBits(msg, value >> shift, chunk);
        }
    }
    SV_PacketDataIsUnknown(clientNum, msg);
}

bool __cdecl MSG_CheckWritingEnoughBits(int value, uint32_t bits)
{
    DWORD v3; // eax
    uint32_t checkBits; // [esp+4h] [ebp-8h]
    uint32_t checkValue; // [esp+8h] [ebp-4h]

    if (value < 0)
    {
        checkValue = -value - 1;
        checkBits = bits - 1;
    }
    else
    {
        checkValue = value;
        checkBits = bits;
    }
    if (!_BitScanReverse(&v3, checkValue))
        v3 = 63; // `CountLeadingZeros'::`2': : notFound;
    return checkBits >= 32 - (v3 ^ 0x1Fu);
}

void __cdecl MSG_WriteDeltaArchivedEntity(
    SnapshotInfo_s *snapInfo,
    msg_t *msg,
    int time,
    const archivedEntity_s *from,
    const archivedEntity_s *to,
    int force)
{
    uint32_t fieldCount;
    const NetField *fields = MSG_GetArchivedEntityFieldList(DB_IsT4CoopSession(), &fieldCount);
    iassert( !msg->readOnly );
    snapInfo->packetEntityType = ANALYZE_DATATYPE_ENTITYTYPE_ARCHIVEDENTITY;
    snapInfo->fieldChanges = orderInfo.arcEntState;
    MSG_WriteDeltaStruct(
        snapInfo,
        msg,
        time,
        (const uint8_t *)from,
        (const uint8_t *)to,
        force,
        static_cast<int>(fieldCount),
        Com_CurrentEntityIndexBits(),
        fields,
        0);
}

int __cdecl MSG_WriteDeltaStruct(
    SnapshotInfo_s *snapInfo,
    msg_t *msg,
    int time,
    const uint8_t *from,
    const uint8_t *to,
    int force,
    int numFields,
    int indexBits,
    const NetField *stateFields,
    int bChangeBit)
{
    const char *v10; // eax
    int startBits; // [esp+0h] [ebp-18h]
    const NetField *field; // [esp+4h] [ebp-14h]
    const NetField *fielda; // [esp+4h] [ebp-14h]
    int lc; // [esp+8h] [ebp-10h]
    signed int i; // [esp+14h] [ebp-4h]
    int ia; // [esp+14h] [ebp-4h]

    startBits = MSG_GetUsedBitCount(msg);
    iassert( !msg->readOnly );
    iassert( to );
    if (*(uint32_t *)to >= (uint32_t)(1 << indexBits))
    {
        v10 = va("to = %i, bits = %i", *(uint32_t *)to, indexBits);
        MyAssertHandler(
            ".\\qcommon\\sv_msg_write_mp.cpp",
            1316,
            0,
            "%s\n\t%s",
            "*reinterpret_cast< unsigned * >( to ) < (1u << indexBits)",
            v10);
    }
    lc = 0;
    i = 0;
    field = stateFields;
    while (i < numFields)
    {
        if (!MSG_ValuesAreEqual(snapInfo, field->bits, (const int *)&from[field->offset], (const int *)&to[field->offset]))
        {
            SV_TrackFieldChange(snapInfo->clientNum, snapInfo->packetEntityType, i);
            lc = i + 1;
        }
        ++i;
        ++field;
    }
    iassert( (lc >= 0 && lc <= numFields) );
    if (lc)
    {
        SV_PacketDataIsOverhead(snapInfo->clientNum, msg);
        if (sv_debugPacketContents->current.enabled)
            Com_Printf(CON_CHANNEL_SYSTEM, "Entity had a delta\n");
        if (bChangeBit)
        {
            if (sv_debugPacketContents->current.enabled)
                Com_Printf(CON_CHANNEL_SYSTEM, "Writing 1 for bChangeBit\n");
            MSG_WriteBit1(msg);
        }
        if (sv_debugPacketContents->current.enabled)
            Com_Printf(CON_CHANNEL_SYSTEM, "Writing index number %i\n", *(uint32_t *)to);
        SV_PacketDataIsEntityNum(snapInfo->clientNum, msg);
        MSG_WriteEntityIndex(snapInfo, msg, *(uint32_t *)to, indexBits);
        if (sv_debugPacketContents->current.enabled)
            Com_Printf(CON_CHANNEL_SYSTEM, "Writing 0,1 to say it's not removed and we have a delta\n");
        SV_PacketDataIsOverhead(snapInfo->clientNum, msg);
        MSG_WriteBit0(msg);
        MSG_WriteBit1(msg);
        if (sv_debugPacketContents->current.enabled)
            Com_Printf(CON_CHANNEL_SYSTEM, "Writing byte for how many fields changed (%i)\n", lc);
        SV_PacketDataIsLastFieldChanged(snapInfo->clientNum, msg);
        MSG_WriteLastChangedField(msg, lc, numFields);
        ia = 0;
        fielda = stateFields;
        while (ia < lc)
        {
            SV_PacketDataIsUnknown(snapInfo->clientNum, msg);
            if (sv_debugPacketContents->current.enabled)
                Com_Printf(CON_CHANNEL_SYSTEM, "Writing delta for field %i (%s)\n", ia, fielda->name);
            MSG_WriteDeltaField(snapInfo, msg, time, from, to, fielda++, ia++, 0);
        }
        SV_PacketDataIsUnknown(snapInfo->clientNum, msg);
        return MSG_GetUsedBitCount(msg) - startBits;
    }
    else if (force)
    {
        if (sv_debugPacketContents->current.enabled)
            Com_Printf(CON_CHANNEL_SYSTEM, "Entity %u did not change, but we're forcing a send to say this\n", *(uint32_t *)to);
        SV_PacketDataIsOverhead(snapInfo->clientNum, msg);
        if (bChangeBit)
            MSG_WriteBit1(msg);
        SV_PacketDataIsEntityNum(snapInfo->clientNum, msg);
        MSG_WriteEntityIndex(snapInfo, msg, *(uint32_t *)to, indexBits);
        SV_PacketDataIsOverhead(snapInfo->clientNum, msg);
        MSG_WriteBit0(msg);
        MSG_WriteBit0(msg);
        SV_PacketDataIsUnknown(snapInfo->clientNum, msg);
        return MSG_GetUsedBitCount(msg) - startBits;
    }
    else
    {
        SV_PacketDataIsUnknown(snapInfo->clientNum, msg);
        return 0;
    }
}

void __cdecl MSG_WriteDeltaClient(
    SnapshotInfo_s *snapInfo,
    msg_t *msg,
    int time,
    const clientState_s *from,
    const clientState_s *to,
    int force)
{
    int bits; // [esp+70h] [ebp-4h]

    iassert( !msg->readOnly );

    static constexpr clientState_s dummy{};
    if (!from)
    {
        from = &dummy;
    }
    if (to)
    {
        clientState_s wireFrom = *from;
        clientState_s wireTo = *to;
        wireFrom.attachedVehEntNum = Com_EntityNumberToWire(wireFrom.attachedVehEntNum);
        wireTo.attachedVehEntNum = Com_EntityNumberToWire(wireTo.attachedVehEntNum);

        NetField wireFields[24];
        memcpy(wireFields, clientStateFields, sizeof(wireFields));
        wireFields[5].bits = Com_CurrentEntityIndexBits();

        snapInfo->packetEntityType = ANALYZE_DATATYPE_ENTITYTYPE_CLIENTSTATE;
        snapInfo->fieldChanges = orderInfo.clientState;
        bits = MSG_WriteDeltaStruct(
            snapInfo,
            msg,
            time,
            (const uint8_t *)&wireFrom,
            (const uint8_t *)&wireTo,
            force,
            24,
            6,
            wireFields,
            1);
        if (bits)
        {
            if (sv_debugPacketContents->current.enabled)
                Com_Printf(CON_CHANNEL_SERVER, "^^ client state delta for client %i - %i bits\n", to->clientIndex, bits);
        }
    }
    else
    {
        snapInfo->packetEntityType = ANALYZE_DATATYPE_ENTITYTYPE_CLIENTSTATE;
        MSG_WriteEntityRemoval(snapInfo, msg, (const uint8_t *)from, 6, 1);
    }
}

void __cdecl MSG_WriteDeltaPlayerstate(
    SnapshotInfo_s *snapInfo,
    msg_t *msg,
    int time,
    const playerState_s *from,
    const playerState_s *to)
{
    int v5; // eax
    int v6; // eax
    float diff[8]; // [esp+2Ch] [ebp-2FD8h] BYREF
    int i; // [esp+4Ch] [ebp-2FB8h]
    int v9; // [esp+50h] [ebp-2FB4h]
    int v10; // [esp+54h] [ebp-2FB0h]
    int numFields; // [esp+58h] [ebp-2FACh]
    NetField *field; // [esp+5Ch] [ebp-2FA8h]
    float v13; // [esp+60h] [ebp-2FA4h]
    int lastChangedFieldNum; // [esp+64h] [ebp-2FA0h]
    int v15; // [esp+68h] [ebp-2F9Ch]
    int value; // [esp+2FD8h] [ebp-2Ch]
    int c[4]; // [esp+2FDCh] [ebp-28h]
    int v19; // [esp+2FECh] [ebp-18h]
    int fieldNum; // [esp+2FF0h] [ebp-14h]
    int v21; // [esp+2FF4h] [ebp-10h]
    int v22; // [esp+2FF8h] [ebp-Ch]
    bool v23; // [esp+2FFFh] [ebp-5h]
    int UsedBitCount; // [esp+3000h] [ebp-4h]

    iassert(!msg->readOnly);

    static bool campaignSnapshotSummaryLogged[MAX_CLIENTS]{};
    const char *campaignMapName = Dvar_GetString("mapname");
    if (to && !snapInfo->archived && Com_IsIW3CampaignCoopMap(campaignMapName)
        && snapInfo->clientNum >= 0 && snapInfo->clientNum < MAX_CLIENTS
        && !campaignSnapshotSummaryLogged[snapInfo->clientNum])
    {
        campaignSnapshotSummaryLogged[snapInfo->clientNum] = true;
        uint32_t nonzeroWeaponModelCount = 0;
        for (uint32_t modelIndex = 0; modelIndex < ARRAY_COUNT(to->weaponmodels); ++modelIndex)
        {
            if (to->weaponmodels[modelIndex])
                ++nonzeroWeaponModelCount;
        }

        Com_Printf(CON_CHANNEL_SERVER,
            "CoD4 campaign outgoing playerstate: map '%s', client %i, pm_type %i, weapon %i, nonzero weaponmodels %u.\n",
            campaignMapName ? campaignMapName : "<unknown>", snapInfo->clientNum,
            to->pm_type, to->weapon, nonzeroWeaponModelCount);
        for (uint32_t modelIndex = 0; modelIndex < ARRAY_COUNT(to->weaponmodels); ++modelIndex)
        {
            const uint8_t weaponModel = to->weaponmodels[modelIndex];
            if (weaponModel)
            {
                Com_Printf(CON_CHANNEL_SERVER, "  weaponmodels[%u]=%u%s\n", modelIndex,
                    weaponModel, weaponModel >= 16 ? " (outside gunXModel[16])" : "");
            }
        }
    }

    PROF_SCOPED("WriteDeltaPlayerstate");

    UsedBitCount = MSG_GetUsedBitCount(msg);
    if (sv_debugPacketContents->current.enabled)
        Com_Printf(CON_CHANNEL_SYSTEM, "Writing playerstate for client #%i\n", snapInfo->clientNum);
    snapInfo->packetEntityType = ANALYZE_DATATYPE_ENTITYTYPE_PLAYERSTATE;

    static constexpr playerState_s dummy{};
    if (!from)
    {
        from = &dummy;
    }
    if (snapInfo->archived)
    {
        v23 = 1;
        MSG_WriteBit1(msg);
    }
    else
    {
        Vec3Sub(to->origin, snapInfo->client->predictedOrigin, diff);
        v13 = Vec3LengthSq(diff);
        iassert( svsHeaderValid );
        if (from
            && svsHeader.clientArchive
            && v13 <= 0.009999999776482582
            && snapInfo->client->predictedOriginServerTime == to->commandTime)
        {
            v23 = 0;
            MSG_WriteBit0(msg);
        }
        else
        {
            if (v13 <= 0.009999999776482582)
            {
                if (svs.clients[snapInfo->clientNum].header.predictedOriginServerTime != to->commandTime)
                    ++originsSentDueToServerTimeMismatch;
            }
            else
            {
                ++originsSentDueToPredicitonError;
            }
            v23 = 1;
            MSG_WriteBit1(msg);
        }
    }
    // Keep the retail MP wire shape unchanged. IW3 campaign appends six
    // playerstate fields to playerStateFields; the client decoder uses the
    // same campaign-specific count.
#ifdef KISAK_UNIFIED_RUNTIME
    numFields = 154;
#else
    numFields = DB_IsIW3CampaignSession() ? 147 : 141;
#endif
    static bool campaignForcedAnimationSnapshotLogged[MAX_CLIENTS]{};
    if (DB_IsIW3CampaignSession() && Dvar_GetBool("iw3_campaignIntroDiagnostics")
        && snapInfo->clientNum >= 0 && snapInfo->clientNum < MAX_CLIENTS
        && !campaignForcedAnimationSnapshotLogged[snapInfo->clientNum]
        && (to->weapFlags & 0x400))
    {
        campaignForcedAnimationSnapshotLogged[snapInfo->clientNum] = true;
        Com_Printf(CON_CHANNEL_SERVER,
            "IW3 intro snapshot writer: fields %d, client %d flags 0x%08x forced weapon %u/state %d/original %u; current %u/state %d.\n",
            numFields, snapInfo->clientNum, to->weapFlags, to->forcedViewAnimWeaponIdx,
            to->forcedViewAnimWeaponState, to->forcedViewAnimOriginalWeaponIdx,
            to->weapon, to->weaponstate);
    }
    lastChangedFieldNum = 0;
    fieldNum = 0;
    field = (NetField *)playerStateFields;
    while (fieldNum < numFields)
    {
        if (MSG_ShouldSendPSField(snapInfo, v23, to, from, field))
        {
            SV_TrackFieldChange(snapInfo->clientNum, 20, fieldNum);
            if (sv_debugPlayerstate->current.enabled && !snapInfo->archived)
            {
                if (I_strcmp(field->name, "commandTime"))
                    Com_Printf(CON_CHANNEL_SYSTEM, "PS field %s changed\n", field->name);
            }
            lastChangedFieldNum = fieldNum + 1;
        }
        ++fieldNum;
        ++field;
    }
    snapInfo->fieldChanges = orderInfo.playerState;
    SV_PacketDataIsOverhead(snapInfo->clientNum, msg);
    if (sv_debugPacketContents->current.enabled)
        Com_Printf(CON_CHANNEL_SYSTEM, "Writing byte for number of fields changed (%i)\n", lastChangedFieldNum);
    MSG_WriteLastChangedField(msg, lastChangedFieldNum, numFields);
    fieldNum = 0;
    field = (NetField *)playerStateFields;
    while (fieldNum < lastChangedFieldNum)
    {
        if (field->changeHints == 2 || MSG_ShouldSendPSField(snapInfo, v23, to, from, field))
        {
            NetField extendedEntityField;
            const NetField *wireField = field;
            if (Com_CurrentEntityIndexBits() > 10
                && !strcmp(field->name, "cursorHintEntIndex"))
            {
                extendedEntityField = *field;
                extendedEntityField.bits = 12;
                wireField = &extendedEntityField;
            }

            if (snapInfo->archived || field->changeHints != 3)
                MSG_WriteDeltaField(
                    snapInfo,
                    msg,
                    time,
                    (const uint8_t *)from,
                    (const uint8_t *)to,
                    wireField,
                    fieldNum,
                    0);
            else
                MSG_WriteDeltaField(
                    snapInfo,
                    msg,
                    time,
                    (const uint8_t *)from,
                    (const uint8_t *)to,
                    wireField,
                    fieldNum,
                    1);
        }
        else
        {
            SV_PacketDataIsOverhead(snapInfo->clientNum, msg);
            MSG_WriteBit0(msg);
            SV_PacketDataIsUnknown(snapInfo->clientNum, msg);
        }
        ++fieldNum;
        ++field;
    }
    v9 = MSG_GetUsedBitCount(msg);
    SV_TrackPSFieldDeltasBits(v9 - UsedBitCount);
    value = 0;
    for (fieldNum = 0; fieldNum < MAX_STATS; ++fieldNum)
    {
        if (to->stats[fieldNum] != from->stats[fieldNum])
            value |= 1 << fieldNum;
    }
    SV_PacketDataIsOverhead(snapInfo->clientNum, msg);
    if (value)
    {
        if (sv_debugPacketContents->current.enabled)
            Com_Printf(CON_CHANNEL_SYSTEM, "Sending player stats changes - bit 1 to say it changed, %i bits for which changed\n", MAX_STATS);
        MSG_WriteBit1(msg);
        MSG_WriteBits(msg, value, MAX_STATS);
        SV_PacketDataIsData(snapInfo->clientNum, msg);
        if ((value & (1 << STAT_HEALTH)) != 0)
        {
            if (sv_debugPacketContents->current.enabled)
                Com_Printf(CON_CHANNEL_SYSTEM, "Sending player health stat (value is %i)\n", to->stats[STAT_HEALTH]);
            MSG_WriteShort(msg, to->stats[STAT_HEALTH]);
        }
        if ((value & (1 << STAT_DEAD_YAW)) != 0)
        {
            if (sv_debugPacketContents->current.enabled)
                Com_Printf(CON_CHANNEL_SYSTEM, "Sending player dead yaw stat (value is %i)\n", to->stats[STAT_DEAD_YAW]);
            MSG_WriteShort(msg, to->stats[STAT_DEAD_YAW]);
        }
        if ((value & (1 << STAT_MAX_HEALTH)) != 0)
        {
            if (sv_debugPacketContents->current.enabled)
                Com_Printf(CON_CHANNEL_SYSTEM, "Sending player maximum health stat (value is %i)\n", to->stats[STAT_MAX_HEALTH]);
            MSG_WriteShort(msg, to->stats[STAT_MAX_HEALTH]);
        }
        if ((value & (1 << STAT_IDENT_CLIENT_NUM)) != 0)
        {
            if (sv_debugPacketContents->current.enabled)
                Com_Printf(CON_CHANNEL_SYSTEM, "Sending player crosshair client stat (value is %i)\n", to->stats[STAT_IDENT_CLIENT_NUM]);
            MSG_WriteBits(msg, to->stats[STAT_IDENT_CLIENT_NUM], 6u);
        }
        if ((value & (1 << STAT_SPAWN_COUNT)) != 0)
        {
            if (sv_debugPacketContents->current.enabled)
                Com_Printf(CON_CHANNEL_SYSTEM, "Sending player spawn count stat (value is %i)\n", to->stats[STAT_SPAWN_COUNT]);
            MSG_WriteByte(msg, to->stats[STAT_SPAWN_COUNT]);
        }
    }
    else
    {
        if (sv_debugPacketContents->current.enabled)
            Com_Printf(CON_CHANNEL_SYSTEM, "Writing 0 to say no player stats changed\n");
        MSG_WriteBit0(msg);
    }
    v10 = MSG_GetUsedBitCount(msg);
    SV_TrackPSStatsBits(v10 - v9);
    for (i = 0; i < 4; ++i)
    {
        c[i] = 0;
        for (fieldNum = 0; fieldNum < 16; ++fieldNum)
        {
            if (to->ammo[16 * i + fieldNum] != from->ammo[16 * i + fieldNum])
                c[i] |= 1 << fieldNum;
        }
    }
    if (c[0] || c[1] || c[2] || c[3])
    {
        SV_PacketDataIsOverhead(snapInfo->clientNum, msg);
        if (sv_debugPacketContents->current.enabled)
            Com_Printf(CON_CHANNEL_SYSTEM, "Player ammo bits changed\n");
        MSG_WriteBit1(msg);
        for (i = 0; i < 4; ++i)
        {
            if (c[i])
            {
                MSG_WriteBit1(msg);
                SV_PacketDataIsData(snapInfo->clientNum, msg);
                if (sv_debugPacketContents->current.enabled)
                    Com_Printf(
                        CON_CHANNEL_SYSTEM,
                        "ammobits[%i] changed, sending bits as short (value is %i) followed by the ammo values as shorts\n",
                        i,
                        c[i]);
                MSG_WriteShort(msg, c[i]);
                for (fieldNum = 0; fieldNum < 16; ++fieldNum)
                {
                    if ((c[i] & (1 << fieldNum)) != 0)
                        MSG_WriteShort(msg, to->ammo[16 * i + fieldNum]);
                }
            }
            else
            {
                SV_PacketDataIsOverhead(snapInfo->clientNum, msg);
                if (sv_debugPacketContents->current.enabled)
                    Com_Printf(CON_CHANNEL_SYSTEM, "ammobits[%i] did not change\n", i);
                MSG_WriteBit0(msg);
            }
        }
    }
    else
    {
        SV_PacketDataIsOverhead(snapInfo->clientNum, msg);
        if (sv_debugPacketContents->current.enabled)
            Com_Printf(CON_CHANNEL_SYSTEM, "ammobits did not change\n", i);
        MSG_WriteBit0(msg);
    }
    for (i = 0; i < 8; ++i)
    {
        v19 = 0;
        for (fieldNum = 0; fieldNum < 16; ++fieldNum)
        {
            if (to->ammoclip[16 * i + fieldNum] != from->ammoclip[16 * i + fieldNum])
                v19 |= 1 << fieldNum;
        }
        if (v19)
        {
            SV_PacketDataIsOverhead(snapInfo->clientNum, msg);
            if (sv_debugPacketContents->current.enabled)
                Com_Printf(CON_CHANNEL_SYSTEM, "sending clip ammo\n", i);
            MSG_WriteBit1(msg);
            SV_PacketDataIsData(snapInfo->clientNum, msg);
            MSG_WriteShort(msg, v19);
            for (fieldNum = 0; fieldNum < 16; ++fieldNum)
            {
                if ((v19 & (1 << fieldNum)) != 0)
                    MSG_WriteShort(msg, to->ammoclip[16 * i + fieldNum]);
            }
        }
        else
        {
            SV_PacketDataIsOverhead(snapInfo->clientNum, msg);
            if (sv_debugPacketContents->current.enabled)
                Com_Printf(CON_CHANNEL_SYSTEM, "clip ammo did not change\n", i);
            MSG_WriteBit0(msg);
        }
    }
    v21 = MSG_GetUsedBitCount(msg);
    SV_TrackPSAmmoBits(v21 - v10);
    SV_PacketDataIsOverhead(snapInfo->clientNum, msg);
    if (sv_debugPacketContents->current.enabled)
        Com_Printf(CON_CHANNEL_SYSTEM, "sending objectives\n", i);
    if (!memcmp(from->objective, to->objective, sizeof(playerState_s::objective)))
    {
        MSG_WriteBit0(msg);
    }
    else
    {
        MSG_WriteBit1(msg);
        for (fieldNum = 0; fieldNum < MAX_OBJECTIVES; ++fieldNum)
        {
            SV_PacketDataIsOverhead(snapInfo->clientNum, msg);
            if (sv_debugPacketContents->current.enabled)
                Com_Printf(CON_CHANNEL_SYSTEM, "sending objective %i\n", fieldNum);
            MSG_WriteBits(msg, to->objective[fieldNum].state, 3u);
            snapInfo->fieldChanges = orderInfo.objective;
            MSG_WriteDeltaFields(
                snapInfo,
                msg,
                time,
                (uint8_t *)&from->objective[fieldNum],
                (uint8_t *)&to->objective[fieldNum],
                0,
                6,
                objectiveFields);
        }
    }
    v15 = MSG_GetUsedBitCount(msg);
    SV_TrackPSObjectivesBits(v15 - v21);
    SV_PacketDataIsOverhead(snapInfo->clientNum, msg);
    if (!memcmp(&from->hud, &to->hud, sizeof(playerState_s_hud)))
    {
        if (sv_debugPacketContents->current.enabled)
            Com_Printf(CON_CHANNEL_SYSTEM, "no hudelems changed\n");
        MSG_WriteBit0(msg);
    }
    else
    {
        if (sv_debugPacketContents->current.enabled)
            Com_Printf(CON_CHANNEL_SYSTEM, "hudelems changed\n");
        MSG_WriteBit1(msg);
        SV_PacketDataIsUnknown(snapInfo->clientNum, msg);
        if (sv_debugPacketContents->current.enabled)
            Com_Printf(CON_CHANNEL_SYSTEM, "sending archived hudelems\n");
        MSG_WriteDeltaHudElems(snapInfo, msg, time, from->hud.archival, to->hud.archival, 0x1Fu);
        SV_PacketDataIsUnknown(snapInfo->clientNum, msg);
        if (sv_debugPacketContents->current.enabled)
            Com_Printf(CON_CHANNEL_SYSTEM, "sending current hudelems\n");
        MSG_WriteDeltaHudElems(snapInfo, msg, time, from->hud.current, to->hud.current, 0x1Fu);
        SV_PacketDataIsUnknown(snapInfo->clientNum, msg);
    }
    v22 = MSG_GetUsedBitCount(msg);
    SV_TrackPSHudelemBits(v22 - v15);
    if (!memcmp(from->weaponmodels, to->weaponmodels, sizeof(playerState_s::weaponmodels)))
    {
        MSG_WriteBit0(msg);
        if (sv_debugPacketContents->current.enabled)
            Com_Printf(CON_CHANNEL_SYSTEM, "no weaponmodels changed\n");
    }
    else
    {
        MSG_WriteBit1(msg);
        SV_PacketDataIsUnknown(snapInfo->clientNum, msg);
        if (sv_debugPacketContents->current.enabled)
            Com_Printf(CON_CHANNEL_SYSTEM, "%s", "sending weaponmodels\n");
        for (fieldNum = 0; fieldNum < 128; ++fieldNum)
            MSG_WriteByte(msg, to->weaponmodels[fieldNum]);
    }
    v5 = MSG_GetUsedBitCount(msg);
    SV_TrackPSWeaponModelBits(v5 - v22);
    SV_TrackFieldsChanged(lastChangedFieldNum);
    v6 = MSG_GetUsedBitCount(msg);
    SV_TrackPSBits(v6 - UsedBitCount);
}

bool __cdecl MSG_ShouldSendPSField(
    const SnapshotInfo_s *snapInfo,
    bool sendOriginAndVel,
    const playerState_s *ps,
    const playerState_s *oldPs,
    const NetField *field)
{
    if (field->bits == -87)
    {
        if (snapInfo->archived)
        {
            return 1;
        }
        else if ((ps->otherFlags & 2) != 0)
        {
            return 1;
        }
        else
        {
            return ((oldPs->eFlags ^ ps->eFlags) & 2) != 0 || ps->viewlocked_entNum != ENTITYNUM_NONE || ps->pm_type == PM_INTERMISSION;
        }
    }
    else if (field->changeHints != 3 || snapInfo->archived)
    {
        return !MSG_ValuesAreEqual(
            snapInfo,
            field->bits,
            (const int *)((char *)&oldPs->commandTime + field->offset),
            (const int *)((char *)&ps->commandTime + field->offset));
    }
    else
    {
        return sendOriginAndVel;
    }
}

void __cdecl MSG_WriteDeltaFields(
    SnapshotInfo_s *snapInfo,
    msg_t *msg,
    int time,
    const uint8_t *from,
    const uint8_t *to,
    int force,
    int numFields,
    const NetField *stateFields)
{
    int i; // [esp+Ch] [ebp-4h]
    int ia; // [esp+Ch] [ebp-4h]

    iassert( !msg->readOnly );
    if (force)
    {
    any_different:
        SV_PacketDataIsOverhead(snapInfo->clientNum, msg);
        MSG_WriteBit1(msg);
        for (ia = 0; ia < numFields; ++ia)
        {
            SV_PacketDataIsUnknown(snapInfo->clientNum, msg);
            MSG_WriteDeltaField(snapInfo, msg, time, from, to, &stateFields[ia], ia, 0);
        }
        SV_PacketDataIsUnknown(snapInfo->clientNum, msg);
    }
    else
    {
        for (i = 0; i < numFields; ++i)
        {
            if (!MSG_ValuesAreEqual(
                snapInfo,
                stateFields[i].bits,
                (const int *)&from[stateFields[i].offset],
                (const int *)&to[stateFields[i].offset]))
                goto any_different;
        }
        SV_PacketDataIsOverhead(snapInfo->clientNum, msg);
        MSG_WriteBit0(msg);
    }
}

void __cdecl MSG_WriteDeltaHudElems(
    SnapshotInfo_s *snapInfo,
    msg_t *msg,
    int time,
    const hudelem_s *from,
    const hudelem_s *to,
    uint32_t count)
{
    uint32_t bits; // [esp+4h] [ebp-28h]
    bool est; // [esp+Bh] [ebp-21h] BYREF
    int alignY; // [esp+Ch] [ebp-20h]
    int alignX; // [esp+10h] [ebp-1Ch]
    uint32_t j; // [esp+14h] [ebp-18h]
    uint32_t lc; // [esp+18h] [ebp-14h]
    int *toF; // [esp+1Ch] [ebp-10h]
    int *fromF; // [esp+20h] [ebp-Ch]
    uint32_t i; // [esp+24h] [ebp-8h]
    uint32_t inuse; // [esp+28h] [ebp-4h]

    iassert( !msg->readOnly );
    if (count != 31)
        MyAssertHandler(
            ".\\qcommon\\sv_msg_write_mp.cpp",
            1774,
            0,
            "%s",
            "count == MAX_HUDELEMS_ARCHIVAL || count == MAX_HUDELEMS_CURRENT");
    for (inuse = 0; inuse < count && to[inuse].type; ++inuse)
        ;
    SV_PacketDataIsOverhead(snapInfo->clientNum, msg);
    MSG_WriteBits(msg, inuse, 5u);
    for (i = 0; i < inuse; ++i)
    {
        if ((from[i].alignOrg & 0xFFFFFFF0) != 0)
            MyAssertHandler(
                ".\\qcommon\\sv_msg_write_mp.cpp",
                1792,
                0,
                "%s\n\t(from[i].alignOrg) = %i",
                "(!(from[i].alignOrg & ~15))",
                from[i].alignOrg);
        if ((to[i].alignOrg & 0xFFFFFFF0) != 0)
            MyAssertHandler(
                ".\\qcommon\\sv_msg_write_mp.cpp",
                1793,
                0,
                "%s\n\t(from[i].alignOrg) = %i",
                "(!(to[i].alignOrg & ~15))",
                from[i].alignOrg);
        alignX = (from[i].alignOrg >> 2) & 3;
        if ((uint32_t)alignX > 2)
            MyAssertHandler(
                ".\\qcommon\\sv_msg_write_mp.cpp",
                1796,
                0,
                "%s\n\t(from[i].alignOrg) = %i",
                "(alignX == 0 || alignX == 1 || alignX == 2)",
                from[i].alignOrg);
        alignY = from[i].alignOrg & 3;
        if ((uint32_t)alignY > 2)
            MyAssertHandler(
                ".\\qcommon\\sv_msg_write_mp.cpp",
                1799,
                0,
                "%s\n\t(from[i].alignOrg) = %i",
                "(alignY == 0 || alignY == 1 || alignY == 2)",
                from[i].alignOrg);
        alignX = (to[i].alignOrg >> 2) & 3;
        if ((uint32_t)alignX > 2)
            MyAssertHandler(
                ".\\qcommon\\sv_msg_write_mp.cpp",
                1802,
                0,
                "%s\n\t(to[i].alignOrg) = %i",
                "(alignX == 0 || alignX == 1 || alignX == 2)",
                to[i].alignOrg);
        alignY = to[i].alignOrg & 3;
        if ((uint32_t)alignY > 2)
            MyAssertHandler(
                ".\\qcommon\\sv_msg_write_mp.cpp",
                1805,
                0,
                "%s\n\t(to[i].alignOrg) = %i",
                "(alignY == 0 || alignY == 1 || alignY == 2)",
                to[i].alignOrg);
        lc = 0;
        for (j = 0; j < 0x28; ++j)
        {
            fromF = (int*)((char*)&from[i] + hudElemFields[j].offset);
            toF = (int*)((char*)&to[i] + hudElemFields[j].offset);
            if (!MSG_ValuesAreEqual(snapInfo, hudElemFields[j].bits, fromF, toF))
            {
                iassert( *fromF != *toF );
                if (!snapInfo->archived && msg_hudelemspew->current.enabled)
                {
                    bits = MSG_GetBitCount(hudElemFields[j].bits, &est, *fromF, *toF);
                    if (est)
                        Com_Printf(
                            CON_CHANNEL_SERVER,
                            "Hudelem #%i field '%s' changed from %i to %i, which will take %i bits%s\n",
                            i,
                            hudElemFields[j].name,
                            *fromF,
                            *toF,
                            bits,
                            "(est)");
                    else
                        Com_Printf(
                            CON_CHANNEL_SERVER,
                            "Hudelem #%i field '%s' changed from %i to %i, which will take %i bits%s\n",
                            i,
                            hudElemFields[j].name,
                            *fromF,
                            *toF,
                            bits,
                            "");
                }
                SV_TrackFieldChange(snapInfo->clientNum, 21, j);
                lc = j;
            }
        }
        if (lc >= 0x28)
            MyAssertHandler(
                ".\\qcommon\\sv_msg_write_mp.cpp",
                1830,
                0,
                "%s\n\t(lc) = %i",
                "(lc >= 0 && lc < (sizeof( hudElemFields ) / (sizeof( hudElemFields[0] ) * (sizeof( hudElemFields ) != 4 || sizeo"
                "f( hudElemFields[0] ) <= 4))))",
                lc);
        SV_PacketDataIsOverhead(snapInfo->clientNum, msg);
        MSG_WriteBits(msg, lc, 6u);
        for (j = 0; j <= lc; ++j)
        {
            snapInfo->fieldChanges = orderInfo.hudElem;
            MSG_WriteDeltaField(
                snapInfo,
                msg,
                time,
                (const uint8_t *)&from[i],
                (const uint8_t *)&to[i],
                &hudElemFields[j],
                j,
                0);
        }
    }
}

