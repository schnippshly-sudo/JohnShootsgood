#pragma once
#include "xanim.h"
#include "dobj.h"
#include <qcommon/bitarray.h>

struct XAnimCalcAnimInfo
{
    // IW4 uses six scratch pose buffers for a 192-bone composite DObj.
    DObjAnimMat rotTransArray[6 * DOBJ_MAX_PARTS];
    bitarray<DOBJ_MAX_PARTS> animPartBits;
    // 255 is reserved as an unmapped animation-bone index. Keeping the ignore
    // map wide enough for that sentinel lets the authored 0-191 DObj range stay
    // fully usable without aliasing an actual bone.
    bitarray<256> ignorePartBits;
};

struct XAnimToXModel
{                                       // ...
    bitarray<DOBJ_MAX_PARTS> partBits;   // ...
    unsigned __int8 boneCount;          // ...
    // IW4 animations can track the full 192-part composite DObj, even though
    // an individual XModel remains limited to 128 bones. 255 is unmapped.
    unsigned __int8 boneIndex[XANIM_MAX_TRACKS];
    // padding byte
    // padding byte
    // padding byte
};

void __cdecl XAnimCalc(
    const DObj_s *obj,
    XAnimInfo *info,
    float weightScale,
    bool bClear,
    bool bNormQuat,
    XAnimCalcAnimInfo *animInfo,
    int rotTransArrayIndex,
    DObjAnimMat *rotTransArray);
bool __cdecl IsInfoAdditive(const XAnimInfo *info);
void __cdecl XAnimClearRotTransArray(const DObj_s *obj, DObjAnimMat *rotTransArray, XAnimCalcAnimInfo *info);
void __cdecl XAnimCalcLeaf(XAnimInfo *info, float weightScale, DObjAnimMat *rotTransArray, XAnimCalcAnimInfo *animInfo);
// Samples a validated, non-streamed clip into a caller-owned local pose.
void XAnim_SampleParts(const XAnimParts *parts,const unsigned char *animToModel,float time,
                       DObjAnimMat *pose,const bitarray<256> &ignore);
void __cdecl XAnimCalcNonLoopEnd(
    const XAnimParts *parts,
    const unsigned __int8 *animToModel,
    float weightScale,
    DObjAnimMat *rotTransArray,
    const bitarray<256> *ignorePartBits);
DObjAnimMat *__cdecl XAnimGetCalcBuffer(XAnimCalcAnimInfo *info, const DObj_s *obj, int *rotTransArrayIndex);
void __cdecl XAnimScaleRotTransArray(int numBones, const XAnimCalcAnimInfo *info, DObjAnimMat *rotTransArray);
void __cdecl XAnimNormalizeRotScaleTransArray(
    int numBones,
    const XAnimCalcAnimInfo *info,
    float weightScale,
    DObjAnimMat *rotTransArray);
void __cdecl XAnimMadRotTransArray(
    int numBones,
    const XAnimCalcAnimInfo *info,
    float weightScale,
    const DObjAnimMat *rotTrans,
    DObjAnimMat *totalRotTrans);
void __cdecl XAnimApplyAdditives(
    DObjAnimMat *rotTransArray,
    DObjAnimMat *additiveArray,
    float weight,
    int boneCount,
    XAnimCalcAnimInfo *info);
void __cdecl XAnim_CalcRotDeltaEntire(const XAnimDeltaPart *animDelta, float *rotDelta);
void __cdecl XAnimWeightedAccumLerpedTrans(
    float4 fromVec,
    float4 toVec,
    float keyFrameLerpFrac,
    float weightScale,
    const float *dataInt,
    DObjAnimMat *totalRotTrans);
void __cdecl XAnimWeightedAccumTrans(float weightScale, int *dataInt, DObjAnimMat *totalRotTrans);

void DObjCalcAnim(const struct DObj_s *obj, int *partBits);
void __cdecl XAnim_CalcDeltaForTime(const XAnimParts *anim, float time, float *rotDelta, float4 *posDelta);
