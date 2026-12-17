#pragma once
#include <xanim/xanim.h>
#include <bgame/bg_local.h>

#define MAX_XANIMTREE_NUM       0x80 // 128

// Keep the authoritative server lookup at index 1. Client view contexts need
// independent rows because BG_LoadAnim resets its user lookup on each load.
enum
{
    SCR_XANIM_CLIENT_0 = 0,
    SCR_XANIM_SERVER = 1,
    SCR_XANIM_CLIENT_1 = 2,
    SCR_XANIM_CLIENT_2 = 3,
    SCR_XANIM_CLIENT_3 = 4,
    SCR_XANIM_USER_COUNT = 5
};

struct scrAnimPub_t // sizeof=0xA28 with four clients and one server user
{                                       // ...
    uint32_t animtrees;             // ...
    uint32_t animtree_node;         // ...
    uint32_t animTreeNames;         // ...
    scr_animtree_t xanim_lookup[SCR_XANIM_USER_COUNT][MAX_XANIMTREE_NUM]; // ...
    uint32_t xanim_num[SCR_XANIM_USER_COUNT]; // ...
    uint32_t animTreeIndex;         // ...
    bool animtree_loading;              // ...
    // padding byte
    // padding byte
    // padding byte
};
static_assert(sizeof(scrAnimPub_t) == (sizeof(void *) == 8 ? 0x1430 : 0xA28));

struct scrAnimGlob_t // sizeof=0xA0C with four clients and one server user
{                                       // ...
    const char *start;                  // ...
    const char *pos;                    // ...
    uint32_t using_xanim_lookup[SCR_XANIM_USER_COUNT][MAX_XANIMTREE_NUM]; // 32-bit script variable IDs
    int bAnimCheck;                     // ...
};
static_assert(sizeof(scrAnimGlob_t) == (sizeof(void *) == 8 ? 0xA18 : 0xA0C));

void __cdecl TRACK_scr_animtree();
void __cdecl SetAnimCheck(int bAnimCheck);
#ifdef KISAK_MP
void Scr_ResetT4AnimTreeSources();
bool Scr_IsT4AnimTreeSource(const char *filename);
#endif
void Scr_ResetUnavailableCampaignAnimTreeAvailability(int user);
#ifdef KISAK_MP
void Scr_EnsureAnimTreeAvailable(uint32_t index, int user);
#endif
void __cdecl Scr_EmitAnimation(char *pos, uint32_t animName, uint32_t sourcePos);
void __cdecl Scr_EmitAnimationInternal(char *pos, uint32_t animName, uint32_t names);
int __cdecl Scr_GetAnimsIndex(const XAnim_s *anims);
XAnim_s *__cdecl Scr_GetAnims(uint32_t index);
void __cdecl Scr_UsingTree(const char *filename, uint32_t sourcePos);
uint32_t __cdecl Scr_UsingTreeInternal(const char *filename, uint32_t *index, int user);
void __cdecl Scr_LoadAnimTreeAtIndex(uint32_t index, void *(__cdecl *Alloc)(int), int user);
int __cdecl Scr_GetAnimTreeSize(uint32_t parentNode);
void __cdecl ConnectScriptToAnim(
    uint32_t names,
    uint16_t index,
    uint32_t filename,
    uint32_t name,
    uint16_t treeIndex);
int __cdecl Scr_CreateAnimationTree(
    uint32_t parentNode,
    uint32_t names,
    XAnim_s *anims,
    uint32_t childIndex,
    const char *parentName,
    uint32_t parentIndex,
    uint32_t filename,
    int treeIndex,
    uint16_t flags);
void __cdecl Scr_CheckAnimsDefined(uint32_t names, uint32_t filename);
bool __cdecl Scr_LoadAnimTreeInternal(const char *filename, uint32_t parentNode, uint32_t names);
void __cdecl Scr_AnimTreeParse(const char *pos, uint32_t parentNode, uint32_t names);
void __cdecl AnimTreeCompileError(const char *msg);
bool __cdecl AnimTreeParseInternal(
    uint32_t parentNode,
    uint32_t names,
    bool bIncludeParent,
    bool bLoop,
    bool bComplete);
int __cdecl GetAnimTreeParseProperties();
scr_animtree_t __cdecl Scr_FindAnimTree(const char *filename);
void __cdecl Scr_FindAnim(const char *filename, const char *animName, scr_anim_s *anim, int user);

extern scrAnimPub_t scrAnimPub;
