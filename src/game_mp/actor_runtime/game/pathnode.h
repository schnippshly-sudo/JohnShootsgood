#pragma once
#include <cstddef>
#include <qcommon/qcommon.h>
#include <game/game_public.h>
#include "../../../game/pathnode.h"
#include "actor_badplace.h"
#include <script/scr_vm.h>
#include "enthandle.h"
#include "sentient_fields.h"
#include "script_instance_mp.h"
#include "../qcommon/radiant_remote.h"
#include "../physics/phys_local.h"
#include <universal/com_math.h>
enum ai_stance_e : __int32
{                                       // XREF: actor_s/r
                                        // ai_stance_t/r ...
    STANCE_BAD    = 0x0,
    STANCE_STAND  = 0x1,
    STANCE_CROUCH = 0x2,
    STANCE_PRONE  = 0x4,
    STANCE_ANY    = 0x7,
};
inline ai_stance_e operator|(ai_stance_e lhs, ai_stance_e rhs)
{
    return static_cast<ai_stance_e>(
        static_cast<std::underlying_type<ai_stance_e>::type>(lhs) |
        static_cast<std::underlying_type<ai_stance_e>::type>(rhs)
        );
}
// Enable |= operator
inline ai_stance_e &operator|=(ai_stance_e &lhs, ai_stance_e rhs)
{
    lhs = lhs | rhs;
    return lhs;
}
inline ai_stance_e &operator|=(ai_stance_e &lhs, int rhs)
{
    lhs = static_cast<ai_stance_e>(static_cast<int32_t>(lhs) | rhs);
    return lhs;
}

struct pathnode_parent_t // sizeof=0x18
{                                       // XREF: .data:node_parent_world/r
    float origin_loc[3];                // XREF: get_pathnode_parent(pathnode_t const *)+17/w
                                        // get_pathnode_parent(pathnode_t const *)+27/w ...
    int entnum;                         // XREF: get_pathnode_parent(pathnode_t const *)+3F/w
    pathnode_t *m_node;                 // XREF: get_pathnode_parent(pathnode_t const *)+49/w
    pathnode_parent_t *m_next;          // XREF: get_pathnode_parent(pathnode_t const *)+53/w
};
static_assert(sizeof(pathnode_parent_t) == (sizeof(void *) == 8 ? 0x20 : 0x18));
static_assert(offsetof(pathnode_parent_t, m_node) == 0x10);
static_assert(offsetof(pathnode_parent_t, m_next) == (sizeof(void *) == 8 ? 0x18 : 0x14));

struct path_trim_t // sizeof=0x8
{                                       // XREF: actor_s/r
    int iIndex;
    int iDelta;
};

struct pathpoint_t // sizeof=0x1C
{                                       // XREF: path_t/r
    float vOrigPoint[3];
    float fDir2D[2];
    float fOrigLength;
    int iNodeNum;
};

struct path_t // sizeof=0x3E8
{                                       // XREF: .data:pathBackup/r
    pathpoint_t pts[32];
    __int16 wPathLen;
    __int16 wOrigPathLen;
    __int16 wDodgeCount;
    __int16 wNegotiationStartNode;
    __int16 lookaheadNextNode;
    __int16 wDodgeEntity;
    float vFinalGoal[3];
    float lookaheadDir[3];
    float forwardLookaheadDir2D[2];
    float fLookaheadDist;
    float fLookaheadAmount;
    float fLookaheadDistToNextNode;
    int minLookAheadNodes;
    int flags;
    int iPathTime;
    team_t eTeam;
    float fCurrLength;
    float vCurrPoint[3];
    int iPathEndTime;
    float pathEndAnimDistSq;
    int pathEndAnimNotified;
    __int16 numIncreases;
    __int16 numReductions;
};

struct node_field_t // sizeof=0x14
{                                       // XREF: .data:fields_3/r
    const char *name;                   // XREF: Path_ReadOnly+B/r
    int ofs;
    int size[1];
    fieldtype_t type;
    void (__cdecl *getter)(pathnode_t *, int);
};

struct pathstatic_t // sizeof=0xC
{                                       // XREF: .data:pathstatic/r
    pathlink_s *pathLinks;              // XREF: Path_CreateNodes(void)+5/w
    unsigned __int16 *indirectNodes;    // XREF: Path_CreateNodes(void)+A/w
    unsigned __int8 *pathbuf;           // XREF: Path_CreateNodes(void)+F/w
};

// The retail actor runtime stores this 32-bit sentient handle in the low word
// of pOwner. The remaining word is padding on x64 and is not a native pointer.
static_assert(sizeof(SentientHandle) == sizeof(uint32_t));
inline SentientHandle &PathNodeOwner(pathnode_dynamic_t *dynamic)
{
    return *reinterpret_cast<SentientHandle *>(&dynamic->pOwner);
}
inline const SentientHandle &PathNodeOwner(const pathnode_dynamic_t *dynamic)
{
    return *reinterpret_cast<const SentientHandle *>(&dynamic->pOwner);
}
void __cdecl Path_GetType(pathnode_t *node, int);
void __cdecl Scr_SetPathnodeField(unsigned int entnum, unsigned int offset);
void __cdecl Path_ReadOnly(int offset);
void __cdecl Scr_GetPathnodeField(unsigned int entnum, unsigned int offset);
void __cdecl Path_CallFunctionForNodes(scriptInstance_t inst, void (__cdecl *function)(scriptInstance_t, pathnode_t *));
void __cdecl GScr_SetDynamicPathnodeField(pathnode_t *node, unsigned int index);
void    parented_pathnode_list_update(gentity_s *gent, const phys_mat44 *mat);
const pathnode_parent_t *__cdecl get_pathnode_parent(const pathnode_t *node);
void __cdecl G_UpdateTrackExtraNodes();
void __cdecl G_DropPathNodeToFloor(unsigned int nodeIndex);
// local variable allocation has failed, the output may be wrong!
void    node_droptofloor(pathnode_t *node);
void __cdecl setup_pathnode_parent(pathnode_t *node, int entnum, const float *origin_loc);
bool __cdecl is_moving_entity(gentity_s *gent);
void __cdecl G_InitPathBaseNode(pathbasenode_t *pbnode, const pathnode_t *pnode);
void __cdecl G_DropPathnodesToFloor();
void __cdecl G_SpawnPathnodeDynamic(SpawnVar *spawnVar);
void __cdecl G_ParsePathnodeScriptFields(pathnode_t *node, SpawnVar *spawnVar);
void __cdecl G_ParsePathnodeScriptField(const char *key, char *value, pathnode_t *node);
void __cdecl G_SetPathnodeScriptVariable(const char *key, char *value, pathnode_t *ent);
void __cdecl PathNode_UpdateStringField(
                const char *destKey,
                unsigned __int16 *destScrString,
                const char *key,
                char *value);
void __cdecl PathNode_UpdateFloatField(const char *destKey, float *destFloat, const char *key, const char *value);
void __cdecl PathNode_OriginMatches(const char *value, const float *nodeOrigin);
void __cdecl GScr_AddFieldsForPathnode();
void __cdecl Scr_FreePathnode(pathnode_t *node);
void __cdecl Scr_AddPathnode(pathnode_t *node);
void __cdecl Scr_GetNode();
void __cdecl Scr_GetNodeArray();
void __cdecl Scr_GetAllNodes();
pathnode_t *__cdecl Scr_GetPathnode(unsigned int index, scriptInstance_t inst);
bool __cdecl Path_CompareNodesIncreasing(const pathsort_t &ps1, const pathsort_t &ps2);
unsigned int __cdecl Path_ConvertNodeToIndex(const pathnode_t *node);
pathnode_t *__cdecl Path_ConvertIndexToNode(unsigned int index);
void __cdecl Path_Init(int restart);
void __cdecl Path_Shutdown();
void __cdecl PathNode_ClearStringField(unsigned __int16 *destScrString);
void __cdecl Path_NodesInCylinder_process(pathnode_t *pnode);
void __cdecl Path_MovingNodesInCylinder();
int __cdecl Path_NodesInCylinder(
                const float *origin,
                float maxDist,
                float maxHeight,
                pathsort_t *nodes,
                int maxNodes,
                int typeFlags);
void __cdecl Path_NodesInCylinder_r(pathnode_tree_t *tree);
int __cdecl Path_NodesInRadius(const float *origin, float maxDist, pathsort_t *nodes, int maxNodes, int typeFlags);
int __cdecl Path_IsDynamicBlockingEntity(gentity_s *ent);
bool __cdecl Path_IsBadPlaceLink(unsigned int nodeNumFrom, unsigned int nodeNumTo, team_t eTeam);
void __cdecl Path_AutoDisconnectPaths();
void __cdecl Path_PreSpawnInitPaths();
unsigned int Path_InitLinkCounts();
unsigned int Path_InitNodesDynamic();
void __cdecl Path_InitNodeDynamic(pathnode_t *loadNode);
void __cdecl Path_InitPaths();
int Path_InitLinkInfoArray();
void __cdecl Path_CheckSpawnExitNodesConnectivity();
void __cdecl Path_DrawDebugNoLinks(const pathnode_t *node, const float (*color)[4], int duration);
void __cdecl Path_DrawDebugNode(const float *cameraPos, const pathnode_t *node);
double __cdecl Path_GetDebugStringScale(const float *cameraPos, const float *origin);
void __cdecl Path_DrawDebugNodeBox(const pathnode_t *node);
void __cdecl Path_DrawDebugNearestNode(const float *vOrigin);
void __cdecl Path_DrawDebugFindPath(const float *vOrigin);
void __cdecl Path_DrawVisData();
void __cdecl Path_Update();
void __cdecl Path_DrawDebug();
void __cdecl Path_DrawDebugLink(const pathnode_t *node, int i, bool bShowAll);
void __cdecl Path_DrawDebugClaimedNodes(const float *origin, int numNodes);
bool __cdecl Path_NodesVisible(const pathnode_t *node0, const pathnode_t *node1);
int __cdecl NodeVisCacheEntry(int i, int j);
bool __cdecl Path_ExpandedNodeVisible(const pathnode_t *node0, const pathnode_t *node1);
int __cdecl ExpandedNodeVisCacheEntry(int i, int j);
pathnode_t *__cdecl Path_NearestNode(
                const float *vOrigin,
                pathsort_t *nodes,
                int typeFlags,
                float fMaxDist,
                int *returnCount,
                int maxNodes,
                nearestNodeHeightCheck heightCheck);
pathnode_t *__cdecl Path_NearestNodeNotCrossPlanes(
                const float *vOrigin,
                pathsort_t *nodes,
                int typeFlags,
                float fMaxDist,
                float (*vNormal)[2],
                float *fDist,
                int iPlaneCount,
                int *returnCount,
                int maxNodes,
                nearestNodeHeightCheck heightCheck);
bool __cdecl Path_CanClaimNode(const pathnode_t *node, sentient_s *claimer);
sentient_s *__cdecl Path_GetNodeOwner(pathnode_t *node);
bool __cdecl Path_CanStealPriorityNode(pathnode_t *node, sentient_s *claimer);
bool __cdecl Path_CanStealNode(pathnode_t *node, sentient_s *claimer);
void __cdecl Path_ClaimNode(pathnode_t *node, sentient_s *claimer);
void __cdecl Path_ClaimNodeInternal(pathnode_t *node, sentient_s *claimer);
void __cdecl Path_MarkNodeOverlap(pathnode_t *node);
void __cdecl Path_RevokeClaim(pathnode_t *node, sentient_s *pNewClaimer);
void __cdecl Path_ForceClaimNode(pathnode_t *node, sentient_s *claimer);
void __cdecl Path_RelinquishNodeNow(sentient_s *claimer);
void __cdecl Path_RelinquishNodeSoon(sentient_s *claimer);
void __cdecl Path_RelinquishNode(sentient_s *claimer, int timeUntilRelinquished);
void __cdecl Path_MarkNodeInvalid(pathnode_t *node, team_t eTeam);
ai_stance_e __cdecl Path_AllowedStancesForNode(pathnode_t *node);
void __cdecl Path_ValidateNode(pathnode_t *node);
void __cdecl Path_ValidateAllNodes();
void __cdecl Path_CheckLinkLeaks();
void __cdecl Path_CheckUserCountLeaks();
void __cdecl Path_ConnectPathsForEntity(gentity_s *ent);
void __cdecl Path_ConnectPath(pathnode_t *node, int toNodeNum);
void __cdecl Path_DisconnectPathsForEntity(gentity_s *ent);
void __cdecl Path_DisconnectPath(gentity_s *ent, pathnode_t *node, pathlink_s *link);
void    Path_UpdateArcBadPlaceCount(badplace_arc_t *arc, int teamflags, int delta);
void __cdecl Path_UpdateBadPlaceCountForLink(pathlink_s *link, int teamflags, int delta);
void __cdecl Path_CheckForInwardLinks(
                pathnode_t *node,
                int currDepth,
                int maxDepth,
                float fRadiusSqrd,
                float fHeightSqrd,
                float fMaxRadiusSqrd,
                float fMaxHeightSqrd,
                float *centroid,
                badplace_arc_t *arc,
                float *side0,
                float *side1,
                int teamflags,
                int delta);
void    Path_UpdateLimitedDepthArcBadPlaceCount(
                badplace_arc_t *arc,
                int teamflags,
                int delta,
                int depth);
void __cdecl Path_UpdateBrushBadPlaceCount(gentity_s *brushEnt, int teamflags, int delta);
int __cdecl Path_IsNodeInArc(
                pathnode_t *pNode,
                const float *origin,
                float radius,
                float angle0,
                float angle1,
                float halfHeight);
bool __cdecl IsNodeEnabled(const pathnode_t *pNode);
pathnode_t *__cdecl G_FindPathNode(SpawnVar *spawnVar, nodeType type, int gameId);
void __cdecl G_ProcessPathnodeCommand(const RadiantCommand *command, SpawnVar *spawnVar);
void __cdecl G_ClearSelectedPathNode();


extern pathlocal_t g_path;
extern pathstatic_t pathstatic;
extern GameWorldSp *gameWorldCurrent;
extern const char *g_pathsError;
extern pathlink_s g_tempPathNodeLinks[2048];
extern int g_tempPathNodeLinksCount;
extern void *g_oldContents;
extern const char *nodeStringTable[21];
