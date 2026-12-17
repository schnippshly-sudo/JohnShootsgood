#pragma once

#include <universal/q_shared.h>


#ifdef KISAK_MP
enum entityType_t : __int32
{                                       // ...
    ET_GENERAL = 0x0,
    ET_PLAYER = 0x1,
    ET_PLAYER_CORPSE = 0x2,
    ET_ITEM = 0x3,
    ET_MISSILE = 0x4,
    ET_INVISIBLE = 0x5,
    ET_SCRIPTMOVER = 0x6,
    ET_SOUND_BLEND = 0x7,
    ET_FX = 0x8,
    ET_LOOP_FX = 0x9,
    ET_PRIMARY_LIGHT = 0xA,
    ET_MG42 = 0xB,
    ET_HELICOPTER = 0xC,
    ET_PLANE = 0xD,
    ET_VEHICLE = 0xE,
    ET_VEHICLE_COLLMAP = 0xF,
    ET_VEHICLE_CORPSE = 0x10,
    ET_EVENTS = 0x11,
    // The original T4 actor values are inside the IW3 MP temporary-event range.
    // These adapter values fit the existing 8-bit network entity type.
    ET_T4_ACTOR = 0xFC,
    ET_T4_ACTOR_SPAWNER = 0xFD,
    ET_T4_ACTOR_CORPSE = 0xFE,
};

constexpr bool BG_IsT4ActorEntityType(int eType)
{
    return eType == ET_T4_ACTOR || eType == ET_T4_ACTOR_CORPSE;
}
#elif KISAK_SP
enum entityType_t : __int32
{
    ET_GENERAL = 0x0,
    ET_PLAYER = 0x1,
    ET_ITEM = 0x2,
    ET_MISSILE = 0x3,
    ET_INVISIBLE = 0x4,
    ET_SCRIPTMOVER = 0x5,
    ET_SOUND_BLEND = 0x6,
    ET_FX = 0x7,
    ET_LOOP_FX = 0x8,
    ET_PRIMARY_LIGHT = 0x9,
    ET_MG42 = 0xA,
    ET_VEHICLE = 0xB,
    ET_VEHICLE_COLLMAP = 0xC,
    ET_VEHICLE_CORPSE = 0xD,
    ET_ACTOR = 0xE,
    ET_ACTOR_SPAWNER = 0xF,
    ET_ACTOR_CORPSE = 0x10,
    ET_EVENTS = 0x11,
};
#endif

struct LerpEntityStateTurret // sizeof=0xC
{                                       // XREF: LerpEntityStateTypeUnion/r
    float gunAngles[3];
#ifdef KISAK_MP
    // IW4 campaign turret barrel rotation. MP lerp state already reserves
    // enough union storage for this field without changing entityState size.
    float barrelSpinAngle;
#endif
};
struct LerpEntityStateLoopFx // sizeof=0x8
{                                       // XREF: LerpEntityStateTypeUnion/r
    float cullDist;
    int period;
};
#ifdef KISAK_SP
struct __declspec(align(4)) LerpEntityStateActor
{
    float visionFov;
    float visionDist;
    uint8_t species;
};
#elif defined(KISAK_MP) && defined(KISAK_T4_ACTOR_RUNTIME)
// The T4 actor payload extends the MP anonymous lerp-state for authored aim
// animation replication. Both ends of the MP protocol use this same layout.
struct __declspec(align(4)) LerpEntityStateT4Actor
{
    union
    {
        int32_t actorNum;
        int32_t corpseNum;
    };
    int32_t species;
    int32_t team;
    int32_t enemy;
    int16_t bodyPitch;
    int16_t padding;
    // Actor lean amount is replicated here for client pose setup.
    float leanAmount;
    // IW3 campaign links and T4 actor aim state use this word in disjoint
    // session profiles.
    union
    {
        uint32_t campaignLinkTag;
        uint32_t aimAnimState;
    };
    // Six 16-bit XAnim indices, packed in pairs for the actor snapshot.
    uint32_t aimAnimIndicesPacked[3];
    // Normalized vertical aim component, matching WaW's aimatpos blend.
    float aimPitch;
};
static_assert(sizeof(LerpEntityStateT4Actor) == 0x2C);
constexpr uint32_t IW3_CAMPAIGN_ACTOR_LINK = 1u << 20;
#endif
struct LerpEntityStatePrimaryLight // sizeof=0x14
{                                       // XREF: LerpEntityStateTypeUnion/r
    uint8_t colorAndExp[4];
    float intensity;
    float radius;
    float cosHalfFovOuter;
    float cosHalfFovInner;
};
struct LerpEntityStatePlayer // sizeof=0x8
{                                       // XREF: LerpEntityStateTypeUnion/r
    float leanf;
#ifdef KISAK_MP
    int movementDir;
#ifdef KISAK_UNIFIED_RUNTIME
    int jsgCharacter;
#endif
#endif
};
struct LerpEntityStateVehicle // sizeof=0x1C
{                                       // XREF: LerpEntityStateTypeUnion/r
    float bodyPitch;
    float bodyRoll;
    float steerYaw;
    int materialTime;
    float gunPitch;
    float gunYaw;
#ifdef KISAK_MP
    int teamAndOwnerIndex;
#endif
};
struct LerpEntityStateMissile // sizeof=0x4
{                                       // XREF: LerpEntityStateTypeUnion/r
    int launchTime;
};
struct LerpEntityStateSoundBlend // sizeof=0x4
{                                       // XREF: LerpEntityStateTypeUnion/r
    float lerp;
#ifdef KISAK_SP
    float volumeScale;
#endif
};
#ifdef KISAK_SP
struct LerpEntityStateBulletTracer
{
    float end[3];
};
#endif
struct LerpEntityStateBulletHit // sizeof=0xC
{                                       // XREF: LerpEntityStateTypeUnion/r
    float start[3];
};
struct LerpEntityStateEarthquake // sizeof=0xC
{                                       // XREF: LerpEntityStateTypeUnion/r
    float scale;
    float radius;
    int duration;
};
struct LerpEntityStateCustomExplode // sizeof=0x4
{                                       // XREF: LerpEntityStateTypeUnion/r
    int startTime;
};
struct LerpEntityStateExplosion // sizeof=0x8
{                                       // XREF: LerpEntityStateTypeUnion/r
    float innerRadius;
    float magnitude;
};
struct LerpEntityStateExplosionJolt // sizeof=0x10
{                                       // XREF: LerpEntityStateTypeUnion/r
    float innerRadius;
    float impulse[3];
};
struct LerpEntityStatePhysicsJitter // sizeof=0xC
{                                       // XREF: LerpEntityStateTypeUnion/r
    float innerRadius;
    float minDisplacement;
    float maxDisplacement;
};
#ifdef KISAK_MP
struct LerpEntityStateAnonymous // sizeof=0x1C
{                                       // XREF: LerpEntityStateTypeUnion/r
    int data[7];
};
#if defined(KISAK_T4_ACTOR_RUNTIME)
struct LerpEntityStateScriptMover
{
    int exploderIndex;
};
#endif
constexpr uint32_t IW3_CAMPAIGN_LINK_TAG_SIGNATURE_MASK = 0xFFF80000u;
constexpr uint32_t IW3_CAMPAIGN_LINK_TAG_SIGNATURE = 0xA5B80000u;
#endif
union LerpEntityStateTypeUnion
{                                       // XREF: LerpEntityState/r
    LerpEntityStateTurret turret;
    LerpEntityStateLoopFx loopFx;
#ifdef KISAK_SP
    LerpEntityStateActor actor;
#elif defined(KISAK_MP) && defined(KISAK_T4_ACTOR_RUNTIME)
    LerpEntityStateT4Actor actor;
#endif
    LerpEntityStatePrimaryLight primaryLight;
    LerpEntityStatePlayer player;
    LerpEntityStateVehicle vehicle;
    LerpEntityStateMissile missile;
    LerpEntityStateSoundBlend soundBlend;
#ifdef KISAK_SP
    LerpEntityStateBulletTracer bulletTracer;
#endif
    LerpEntityStateBulletHit bulletHit;
    LerpEntityStateEarthquake earthquake;
    LerpEntityStateCustomExplode customExplode;
    LerpEntityStateExplosion explosion;
    LerpEntityStateExplosionJolt explosionJolt;
    LerpEntityStatePhysicsJitter physicsJitter;
#ifdef KISAK_MP
    LerpEntityStateAnonymous anonymous;
#endif
#if defined(KISAK_T4_ACTOR_RUNTIME)
    LerpEntityStateScriptMover scriptMover;
#endif
};

#define EF_DEAD 0x20000

struct LerpEntityState
{                                       // XREF: entityState_s/r
    int eFlags;                         // XREF: ClientEndFrame(gentity_s *)+5D9/r
    trajectory_t pos;                   // XREF: Mantle_FindMantleSurface+244/o
    trajectory_t apos;                  // XREF: CountBitsEnabled(uint)+1B/o
    LerpEntityStateTypeUnion u;
#ifdef KISAK_SP
    int useCount;
#endif
};


#if defined(KISAK_MP) || defined(KISAK_RADIANT) // radiant for entityState_s
union entityState_s_type_index // sizeof=0x4
{                                       // XREF: PM_UpdateLean(playerState_s *,float,usercmd_s *,void (*)(trace_t *,float const * const,float const * const,float const * const,float const * const,int,int))+2AC/o
    int brushmodel;
    int item;
    int xmodel;
    int primaryLight;
};
union entityState_s_un1 // sizeof=0x4
{                                       // XREF: IsValidArrayIndex(uint)+B/o
                                        // entityState_s/r
    operator int()
    {
        return scale;
    }
    int scale;
    int eventParm2;
    int helicopterStage;
};
union entityState_s_un2 // sizeof=0x4
{                                       // XREF: entityState_s/r
    int hintString;
    int vehicleXModel;
};

struct entityState_s // (KISAKTODO: should be in q_shared?)
{                                       // XREF: ?SV_SendClientGameState@@YAXPAUclient_t@@@Z/r
    int number;
    int eType;                          // XREF: BounceMissile+1ED/r
    LerpEntityState lerp;               // XREF: Mantle_FindMantleSurface+244/o
    int time2;
    int otherEntityNum;                 // XREF: CG_CompassUpdateActors(int)+540/o
    int attackerEntityNum;
    int groundEntityNum;
    int loopSound;
    int surfType;
    entityState_s_type_index index;
    int clientNum;
    int iHeadIcon;
    int iHeadIconTeam;                  // XREF: G_InitGrenadeEntity(gentity_s *,gentity_s *)+218/o
    int solid;
    uint32_t eventParm;
    int eventSequence;
    int events[4];                      // XREF: G_MoverPush+3FE/o
    int eventParms[4];
    int weapon;
    int weaponModel;
    int legsAnim;
    int torsoAnim;
    entityState_s_un1 un1;
    entityState_s_un2 un2;
    float fTorsoPitch;
    float fWaistPitch;
    uint32_t partBits[4];           // XREF: Fire_Lead:loc_5189EC/o
};
#if defined(KISAK_MP) && defined(KISAK_T4_ACTOR_RUNTIME)
static_assert(sizeof(entityState_s) == 0x104);
#endif
struct archivedEntityShared_t // sizeof=0x24
{                                       // ...
    int svFlags;                        // ...
    int clientMask[2];                  // ...
    float absmin[3];                    // ...
    float absmax[3];                    // ...
};

struct archivedEntity_s
{                                       // ...
    entityState_s s;                    // ...
    archivedEntityShared_t r;           // ...
};
#endif

#ifdef KISAK_SP

union entityState_s_tag
{
    uint8_t scale;
    uint8_t eventParm2;
    uint8_t vehicleCompassType;
};

union entityState_s_type_index
{
    uint16_t brushmodel;
    uint16_t item;
    uint16_t xmodel;
    uint16_t primaryLight;
};

struct entityState_s
{
    entityType_t eType; // entityType_t
    uint8_t surfType;
    uint8_t weapon;
    uint8_t weaponModel;
    entityState_s_tag un1;
    LerpEntityState lerp;
    uint32_t eventParm;
    uint16_t loopSound;
    uint16_t number;
    uint16_t otherEntityNum;
    uint16_t groundEntityNum;
    //_BYTE index[2];
    entityState_s_type_index index;
    int time2;
    int solid;
    int eventSequence;
    uint8_t events[4];
    uint32_t eventParms[4];
    _BYTE un2[4];
};
#endif
