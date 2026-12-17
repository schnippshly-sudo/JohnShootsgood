#pragma once

#include <cstdint>

union XAnimIndices // sizeof=0x4
{                                       // ...
    unsigned __int8 *_1;
    uint16_t *_2;
    void *data;
};
static_assert(sizeof(XAnimIndices) == (sizeof(void *) == 8 ? 8 : 4));
struct XAnimNotifyInfo // sizeof=0x8
{
    uint16_t name;
    // padding byte
    // padding byte
    float time;
};
union XAnimDynamicIndices // sizeof=0x2
{                                       // ...
    unsigned __int8 _1[1];
    uint16_t _2[1];
};
struct XAnimDeltaPartQuatDataFrames // sizeof=0x8
{                                       // ...
    __int16 (*frames)[2];
    XAnimDynamicIndices indices;
    // padding byte
    // padding byte
};

union XAnimDynamicFrames // sizeof=0x4
{                                       // ...
    unsigned __int8 (*_1)[3];
    uint16_t (*_2)[3];
};
struct XAnimPartTransFrames // sizeof=0x20
{                                       // ...
    float mins[3];
    float size[3];
    XAnimDynamicFrames frames;
    XAnimDynamicIndices indices;
    // padding byte
    // padding byte
};

union XAnimPartTransData // sizeof=0x20
{                                       // ...
    XAnimPartTransFrames frames;
    float frame0[3];
};
struct XAnimPartTrans // sizeof=0x24
{
    uint16_t size;
    unsigned __int8 smallTrans;
    // padding byte
    XAnimPartTransData u;
};
union XAnimDeltaPartQuatData // sizeof=0x8
{                                       // ...
    XAnimDeltaPartQuatDataFrames frames;
    __int16 frame0[2];
};
union XAnimPartQuatFrames // sizeof=0x4
{                                       // ...
    __int16 (*frames)[4];
    __int16 (*frames2)[2];
};
struct XAnimPartQuatDataFrames // sizeof=0x8
{                                       // ...
    XAnimPartQuatFrames u;
    XAnimDynamicIndices indices;
    // padding byte
    // padding byte
};
union XAnimPartQuatData // sizeof=0x8
{                                       // ...
    XAnimPartQuatDataFrames frames;
    __int16 frame0[4];
    __int16 frame02[2];
};
struct XAnimPartQuat // sizeof=0xC
{
    uint16_t size;
    // padding byte
    // padding byte
    XAnimPartQuatData u;
};
struct XAnimPartQuatPtr // sizeof=0x8
{                                       // ...
    XAnimPartQuat *quat;                // ...
    unsigned __int8 partIndex;          // ...
    // padding byte
    // padding byte
    // padding byte
};
struct XAnimPartTransPtr // sizeof=0x8
{                                       // ...
    XAnimPartTrans *trans;              // ...
    unsigned __int8 partIndex;          // ...
    // padding byte
    // padding byte
    // padding byte
};

struct XAnimDeltaPartQuat // sizeof=0xC
{
    uint16_t size;
    // padding byte
    // padding byte
    XAnimDeltaPartQuatData u;
};
struct XAnimDeltaPart // sizeof=0x8
{
    XAnimPartTrans *trans;
    XAnimDeltaPartQuat *quat;
};
struct XAnimTime // sizeof=0xC
{                                       // ...
    float time;
    float frameFrac;
    int frameIndex;
};
struct XAnimParts // sizeof=0x58
{                                       // ...
    const char *name;
    uint16_t dataByteCount;
    uint16_t dataShortCount;
    uint16_t dataIntCount;
    uint16_t randomDataByteCount;
    uint16_t randomDataIntCount;
    uint16_t numframes;
    bool bLoop;
    bool bDelta;
    unsigned __int8 boneCount[10];
    unsigned __int8 notifyCount;
    unsigned __int8 assetType;
    bool isDefault;
    // padding byte
    uint32_t randomDataShortCount;
    uint32_t indexCount;
    float framerate;
    float frequency;
    uint16_t *names;
    unsigned __int8 *dataByte;
    __int16 *dataShort;
    int *dataInt;
    __int16 *randomDataShort;
    unsigned __int8 *randomDataByte;
    int *randomDataInt;
    XAnimIndices indices;
    XAnimNotifyInfo *notify;
    XAnimDeltaPart *deltaPart;
};
static_assert(sizeof(XAnimParts) == (sizeof(void *) == 8 ? 0x88 : 88));

// Runtime-only marker for a WaW tree entry whose clip is not in the retained
// map fastfiles. It must be rejected if queried or activated; it is not an
// animation and carries no playback data.
constexpr uint8_t XANIM_T4_UNAVAILABLE_ASSET_TYPE = UINT8_MAX;
