#include "../game_mp/actor_mp.h"

#include <game_mp/g_main_mp.h>
#include <game_mp/g_utils_mp.h>
#include <game/game_public.h>
#include <game/g_bsp.h>
#include <script/scr_vm.h>
#include <script/scr_stringlist.h>
#include <universal/q_shared.h>
#include <universal/com_math.h>
#include <game_mp/t4_path_data.h>
#include "actor_events.h"
#include <algorithm>
#include <cfloat>
#include <climits>
#include "pathnode.h"

static pathnode_t *IW3Campaign_ChooseSubsequentChainNode_r(
    int depthMin, int depthMax, pathnode_t *parent, actor_s *claimer);
static pathnode_t *IW3Campaign_ChooseAnyChainNodeIfDeadEnd(
    int depthMin, int depthMax, pathnode_t *chainPos, actor_s *claimer);
static pathnode_t *IW3Campaign_ChoosePreviousChainNode(
    int depthMin, int depthMax, pathnode_t *chainPos, actor_s *claimer);
static pathnode_t *IW3Campaign_ChooseDesperationChainNode(
    int depthMin, int depthMax, pathnode_t *root, actor_s *claimer, bool requireFree);
static pathnode_t *IW3Campaign_ChooseChainPos(
    pathnode_t *refPos, int followMin, int followMax, actor_s *claimer, int chainFallback);

static pathnode_t *IW3Campaign_ChainNodeAt(unsigned int chainIndex)
{
    if (!gameWorldCurrent || !gameWorldCurrent->path.nodes
        || !gameWorldCurrent->path.nodeForChainNode
        || chainIndex >= gameWorldCurrent->path.chainNodeCount)
        return nullptr;
    const unsigned int nodeIndex = gameWorldCurrent->path.nodeForChainNode[chainIndex];
    if (nodeIndex >= gameWorldCurrent->path.nodeCount)
        return nullptr;
    return &gameWorldCurrent->path.nodes[nodeIndex];
}

static pathnode_t *IW3Campaign_FindChainPos(const float *origin, pathnode_t *previous)
{
    if (!origin || !gameWorldCurrent || !gameWorldCurrent->path.chainNodeForNode)
        return nullptr;
    const int chainId = previous ? previous->constant.wChainId : 0;
    pathnode_t *best = nullptr;
    float bestDistanceSq = FLT_MAX;
    const auto &path = gameWorldCurrent->path;
    for (unsigned int i = 0; i < path.chainNodeCount; ++i)
    {
        pathnode_t *node = IW3Campaign_ChainNodeAt(i);
        if (!node || node->constant.wChainId != chainId)
            continue;
        const float distanceSq = Vec3DistanceSq(origin, node->constant.vOrigin);
        if (distanceSq < bestDistanceSq)
        {
            best = node;
            bestDistanceSq = distanceSq;
        }
    }
    return best;
}

static void IW3Campaign_UpdateActualChainPos(sentient_s *sentient)
{
    if (!sentient || sentient->iActualChainPosTime == level.time)
        return;
    sentient->iActualChainPosTime = level.time;
    float origin[3];
    Sentient_GetOrigin(sentient, origin);
    if (pathnode_t *node = IW3Campaign_FindChainPos(origin, sentient->pActualChainPos))
        sentient->pActualChainPos = node;
}

static void IW3Campaign_UpdateBestChainNode(pathnode_t *node, pathnode_t **best, unsigned int *count)
{
    if (!*best || node->constant.wChainDepth > (*best)->constant.wChainDepth)
    {
        *best = node;
        *count = 1;
        return;
    }
    if (node->constant.wChainDepth == (*best)->constant.wChainDepth)
    {
        ++*count;
        if (static_cast<unsigned int>(G_rand()) * *count <= 0x7FFF)
            *best = node;
    }
}

static bool IW3Campaign_CanSetDesiredChainPos(actor_s *claimer, const pathnode_t *node)
{
    if (!claimer || !claimer->sentient || !node)
        return false;
    const int teamFlags = ~(1 << Sentient_EnemyTeam(claimer->sentient->eTeam));
    for (actor_s *other = Actor_FirstActor(teamFlags); other; other = Actor_NextActor(other, teamFlags))
    {
        if (other != claimer && IW3Campaign_GetDesiredChainPos(other) == node)
            return false;
    }
    return true;
}

static pathnode_t *IW3Campaign_ChooseSubsequentChainNode_r(
    int depthMin, int depthMax, pathnode_t *parent, actor_s *claimer)
{
    if (!parent || !claimer || depthMin > depthMax || !gameWorldCurrent
        || !gameWorldCurrent->path.chainNodeForNode)
        return nullptr;
    const int parentIndex = static_cast<int>(parent - gameWorldCurrent->path.nodes);
    if (parentIndex < 0 || static_cast<unsigned int>(parentIndex) >= gameWorldCurrent->path.nodeCount
        || parent->constant.wChainDepth >= depthMax)
        return nullptr;
    const int lastDepth = (std::min)(depthMax, parent->constant.wChainDepth + 1);
    const int chainId = parent->constant.wChainId;
    pathnode_t *best = nullptr;
    unsigned int count = 0;
    const unsigned int first = gameWorldCurrent->path.chainNodeForNode[parentIndex] + 1;
    for (unsigned int i = first; i < gameWorldCurrent->path.chainNodeCount; ++i)
    {
        pathnode_t *node = IW3Campaign_ChainNodeAt(i);
        if (!node || node->constant.wChainId != chainId || node->constant.wChainDepth > lastDepth)
            break;
        if (node->constant.wChainParent != parentIndex)
            continue;
        if (node->constant.wChainDepth < depthMax)
        {
            if (pathnode_t *descendant = IW3Campaign_ChooseSubsequentChainNode_r(
                    depthMin, depthMax, node, claimer))
                IW3Campaign_UpdateBestChainNode(descendant, &best, &count);
        }
        if ((node->constant.wChainDepth == depthMax
                || (!best && node->constant.wChainDepth >= depthMin))
            && Path_CanClaimNode(node, claimer->sentient)
            && IW3Campaign_CanSetDesiredChainPos(claimer, node))
            IW3Campaign_UpdateBestChainNode(node, &best, &count);
    }
    return best;
}

static pathnode_t *IW3Campaign_ChooseAnyChainNodeIfDeadEnd(
    int depthMin, int depthMax, pathnode_t *chainPos, actor_s *claimer)
{
    if (!chainPos || !claimer || depthMin > depthMax || !gameWorldCurrent
        || !gameWorldCurrent->path.chainNodeForNode)
        return nullptr;
    const int index = static_cast<int>(chainPos - gameWorldCurrent->path.nodes);
    if (index < 0 || static_cast<unsigned int>(index) >= gameWorldCurrent->path.nodeCount)
        return nullptr;
    const int chainId = chainPos->constant.wChainId;
    pathnode_t *best = nullptr;
    unsigned int count = 0;
    const unsigned int first = gameWorldCurrent->path.chainNodeForNode[index] + 1;
    for (unsigned int i = first; i < gameWorldCurrent->path.chainNodeCount; ++i)
    {
        pathnode_t *node = IW3Campaign_ChainNodeAt(i);
        if (!node || node->constant.wChainId != chainId || node->constant.wChainDepth > depthMax)
            break;
        if (node->constant.wChainParent == index)
            return nullptr;
        if (node->constant.wChainDepth >= depthMin && Path_CanClaimNode(node, claimer->sentient)
            && IW3Campaign_CanSetDesiredChainPos(claimer, node))
            IW3Campaign_UpdateBestChainNode(node, &best, &count);
    }
    return best;
}

static pathnode_t *IW3Campaign_ChoosePreviousChainNode(
    int depthMin, int depthMax, pathnode_t *chainPos, actor_s *claimer)
{
    if (!chainPos || !claimer || depthMin > depthMax)
        return nullptr;
    while (chainPos->constant.wChainDepth > depthMax)
    {
        const int parent = chainPos->constant.wChainParent;
        if (parent < 0 || static_cast<unsigned int>(parent) >= gameWorldCurrent->path.nodeCount)
            return nullptr;
        chainPos = &gameWorldCurrent->path.nodes[parent];
    }
    if (chainPos->constant.wChainDepth < depthMin)
        return nullptr;
    while (!Path_CanClaimNode(chainPos, claimer->sentient)
        || !IW3Campaign_CanSetDesiredChainPos(claimer, chainPos))
    {
        const int parent = chainPos->constant.wChainParent;
        if (parent < 0 || static_cast<unsigned int>(parent) >= gameWorldCurrent->path.nodeCount)
            return nullptr;
        chainPos = &gameWorldCurrent->path.nodes[parent];
        if (chainPos->constant.wChainDepth < depthMin)
            return nullptr;
    }
    return chainPos;
}

static pathnode_t *IW3Campaign_ChooseDesperationChainNode(
    int depthMin, int depthMax, pathnode_t *root, actor_s *claimer, bool requireFree)
{
    if (!root || !claimer || depthMin > depthMax || !gameWorldCurrent
        || !gameWorldCurrent->path.chainNodeForNode)
        return nullptr;
    const int rootIndex = static_cast<int>(root - gameWorldCurrent->path.nodes);
    if (rootIndex < 0 || static_cast<unsigned int>(rootIndex) >= gameWorldCurrent->path.nodeCount
        || root->constant.wChainParent != -1)
        return nullptr;
    pathnode_t *best = nullptr;
    int bestError = INT_MAX;
    const unsigned int first = gameWorldCurrent->path.chainNodeForNode[rootIndex];
    for (unsigned int i = first; i < gameWorldCurrent->path.chainNodeCount; ++i)
    {
        pathnode_t *node = IW3Campaign_ChainNodeAt(i);
        if (!node || node->constant.wChainId != root->constant.wChainId)
            break;
        if (requireFree && level.time > node->dynamic.iFreeTime)
            continue;
        const int depth = node->constant.wChainDepth;
        const int error = depth < depthMin ? depthMin - depth : depth > depthMax ? depth - depthMax : 0;
        if (error <= bestError && Path_CanClaimNode(node, claimer->sentient)
            && IW3Campaign_CanSetDesiredChainPos(claimer, node))
        {
            best = node;
            bestError = error;
            if (depth > depthMax)
                return best;
        }
    }
    return best;
}

static pathnode_t *IW3Campaign_ChooseChainPos(
    pathnode_t *refPos, int followMin, int followMax, actor_s *claimer, int chainFallback)
{
    if (!refPos || !claimer || followMin > followMax || !gameWorldCurrent
        || !gameWorldCurrent->path.chainNodeForNode)
        return nullptr;
    const int index = static_cast<int>(refPos - gameWorldCurrent->path.nodes);
    if (index < 0 || static_cast<unsigned int>(index) >= gameWorldCurrent->path.nodeCount
        || gameWorldCurrent->path.chainNodeForNode[index] >= gameWorldCurrent->path.chainNodeCount)
        return nullptr;
    pathnode_t *desired = IW3Campaign_GetDesiredChainPos(claimer);
    const int chainId = refPos->constant.wChainId;
    const int minDepth = refPos->constant.wChainDepth + followMin;
    const int maxDepth = refPos->constant.wChainDepth + followMax;
    if (desired && desired->constant.wChainId == chainId)
    {
        const int depth = desired->constant.wChainDepth;
        if (depth == maxDepth)
            return desired;
        if (depth <= maxDepth)
        {
            if (pathnode_t *next = IW3Campaign_ChooseSubsequentChainNode_r(
                    minDepth, maxDepth, desired, claimer))
                return next;
            if (pathnode_t *deadEnd = IW3Campaign_ChooseAnyChainNodeIfDeadEnd(
                    minDepth, maxDepth, desired, claimer))
                return deadEnd;
            if (depth >= minDepth)
                return desired;
        }
        if (!chainFallback)
            return desired;
        if (depth >= minDepth)
            if (pathnode_t *previous = IW3Campaign_ChoosePreviousChainNode(
                    minDepth, maxDepth, desired, claimer))
                return previous;
    }
    else if (chainFallback && desired && desired->constant.wChainId == chainId)
        return desired;

    if (followMax > 0)
        if (pathnode_t *next = IW3Campaign_ChooseSubsequentChainNode_r(
                minDepth, maxDepth, refPos, claimer))
            return next;
    if (followMin <= 0)
        if (pathnode_t *previous = IW3Campaign_ChoosePreviousChainNode(
                minDepth, maxDepth, refPos, claimer))
            return previous;

    pathnode_t *root = refPos;
    while (root->constant.wChainParent >= 0
        && static_cast<unsigned int>(root->constant.wChainParent) < gameWorldCurrent->path.nodeCount)
        root = &gameWorldCurrent->path.nodes[root->constant.wChainParent];
    if (root->constant.wChainDepth < maxDepth)
        if (pathnode_t *next = IW3Campaign_ChooseSubsequentChainNode_r(
                minDepth, maxDepth, root, claimer))
            return next;
    if (desired && desired->constant.wChainId == chainId)
        return desired;
    pathnode_t *desperation = IW3Campaign_ChooseDesperationChainNode(
        minDepth, maxDepth, root, claimer, false);
    if (!desperation && !desired)
        desperation = IW3Campaign_ChooseDesperationChainNode(minDepth, maxDepth, root, claimer, true);
    return desperation;
}

pathnode_t *IW3Campaign_GetDesiredChainPos(const actor_s *actor)
{
    if (!actor || !actor->inuse)
        return nullptr;
    return T4Actor_GetScriptExtension(const_cast<actor_s *>(actor))->desiredChainPos;
}

void IW3Campaign_SetFollowMin(actor_s *actor, int value)
{
    if (actor && actor->inuse)
        T4Actor_GetScriptExtension(actor)->followMin = value;
}

void IW3Campaign_SetFollowMax(actor_s *actor, int value)
{
    if (actor && actor->inuse)
        T4Actor_GetScriptExtension(actor)->followMax = value;
}

void IW3Campaign_SetChainFallback(actor_s *actor, int value)
{
    if (actor && actor->inuse)
        T4Actor_GetScriptExtension(actor)->chainFallback = value;
}

void IW3Campaign_UpdateDesiredChainPos(actor_s *actor)
{
    if (!actor || !actor->inuse || !actor->sentient)
        return;
    T4ActorScriptExtension &extension = *T4Actor_GetScriptExtension(actor);
    if (!actor->scriptGoalEnt.isDefined() || extension.followMin > extension.followMax)
    {
        extension.desiredChainPos = nullptr;
        return;
    }
    gentity_s *goalEnt = actor->scriptGoalEnt.ent();
    if (!goalEnt || !goalEnt->r.inuse || !goalEnt->sentient
        || goalEnt->sentient->eTeam == Sentient_EnemyTeam(actor->sentient->eTeam))
    {
        extension.desiredChainPos = nullptr;
        if (goalEnt && goalEnt->sentient && goalEnt->sentient->eTeam == Sentient_EnemyTeam(actor->sentient->eTeam))
            Actor_GetPerfectInfo(actor, goalEnt->sentient);
        return;
    }

    pathnode_t *desired = extension.desiredChainPos;
    if (desired && !actor->sentient->pClaimedNode && !Path_CanClaimNode(desired, actor->sentient))
        extension.desiredChainPos = desired = nullptr;
    IW3Campaign_UpdateActualChainPos(goalEnt->sentient);
    pathnode_t *actual = goalEnt->sentient->pActualChainPos;
    if (!actual)
    {
        Com_Error(ERR_DROP,
            "Sentient %s at (%.0f %.0f %.0f) is following %s at (%.0f %.0f %.0f) that is not on a friendly chain",
            SL_ConvertToString(actor->ent->classname), actor->ent->r.currentOrigin[0],
            actor->ent->r.currentOrigin[1], actor->ent->r.currentOrigin[2],
            SL_ConvertToString(goalEnt->classname), goalEnt->r.currentOrigin[0],
            goalEnt->r.currentOrigin[1], goalEnt->r.currentOrigin[2]);
        return;
    }

    const float *origin = actor->ent->r.currentOrigin;
    if (!desired || desired->constant.wChainId != actual->constant.wChainId
        || desired->constant.wChainDepth - actual->constant.wChainDepth < extension.followMin
        || desired->constant.wChainDepth - actual->constant.wChainDepth > extension.followMax
        || Vec3DistanceSq(origin, desired->constant.vOrigin) > 4096.0f)
        extension.desiredChainPos = IW3Campaign_ChooseChainPos(
            actual, extension.followMin, extension.followMax, actor, extension.chainFallback);
    desired = extension.desiredChainPos;
    if (desired && !actor->sentient->pClaimedNode && Path_CanClaimNode(desired, actor->sentient))
        Sentient_ClaimNode(actor->sentient, desired);
}
