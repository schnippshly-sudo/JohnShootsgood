#include "actor_zombie_exposed.h"
#include "actor_animapi.h"
#include "actor_events.h"
#include "actor_navigation.h"
#include "actor_orientation.h"
#include "actor_senses.h"
#include "actor_state.h"
#include "actor_team_move.h"
#include "../game_mp/actor_mp.h"
#include <game_mp/g_main_mp.h>
#include <database/db_t4_oat_adapter.h>
#include <script/scr_const.h>
#include <script/scr_vm.h>

static int s_t4ZombieAiSampleTime[MAX_ACTORS]{};

bool __fastcall Actor_T4Exposed_Start(actor_s *self, ai_state_t)
{
    Actor_SetSubState(self, STATE_EXPOSED_COMBAT);
    return true;
}

void __fastcall Actor_T4Exposed_Finish(actor_s *, ai_state_t)
{
}

void __fastcall Actor_T4Exposed_Suspend(actor_s *, ai_state_t)
{
}

bool __fastcall Actor_T4Exposed_Resume(actor_s *, ai_state_t)
{
    return true;
}

void __fastcall Actor_T4Exposed_Touch(actor_s *self, gentity_s *other)
{
    if (other && other->sentient)
        Actor_GetPerfectInfo(self, other->sentient);
}

// BO1's FUN_007cf300 checks whether the actor's claimed node can see the
// target's nearest node. This lets a zombie retain a useful target through
// path visibility even when the direct sight trace is blocked.
static bool Actor_Zombie_TargetNodeVisible(actor_s *self)
{
    pathnode_t *claimedNode = self->sentient->pClaimedNode;
    sentient_s *enemy = Actor_GetTargetSentient(self);
    if (!claimedNode || !enemy)
        return false;

    pathnode_t *enemyNode = Sentient_NearestNode(enemy);
    return enemyNode && Path_ExpandedNodeVisible(claimedNode, enemyNode);
}

// BO1's FUN_0061c020 first checks expanded path-node visibility, then keeps
// an already-seen sentient target for the same 10 seconds as retail BO1.
// WaW's "human" script-facing type still selects WaW's human anim scripts.
static bool Actor_Zombie_CanSeeOrRememberEnemy(actor_s *self)
{
    if (!Actor_GetTargetEntity(self))
        return false;

    sentient_s *enemy = Actor_GetTargetSentient(self);
    if (!enemy)
        return Actor_CanSeeEnemy(self);

    if (Actor_Zombie_TargetNodeVisible(self))
        return true;
    if (!level.sentients)
        return false;

    const ptrdiff_t enemyIndex = enemy - level.sentients;
    if (enemyIndex < 0 || enemyIndex >= MAX_SENTIENTS)
        return false;

    const int lastSeen = self->sentientInfo[enemyIndex].VisCache.iLastVisTime;
    return lastSeen != 0 && level.time - lastSeen < 10000;
}

static void Actor_Zombie_DecideExposedSubState(actor_s *self)
{
    if (!Actor_GetTargetEntity(self))
    {
        Actor_SetSubState(self, STATE_EXPOSED_NONCOMBAT);
        return;
    }

    const ai_substate_t state = self->eSubState[self->stateLevel];
    if (state == STATE_EXPOSED_NONCOMBAT)
    {
        if (Actor_Zombie_CanSeeOrRememberEnemy(self))
            Actor_SetSubState(self, STATE_EXPOSED_COMBAT);
        return;
    }

    if (state == STATE_EXPOSED_REACQUIRE_MOVE)
    {
        if (!Actor_HasPath(self) || self->pPileUpActor || self->pCloseEnt.isDefined())
            Actor_SetSubState(self, STATE_EXPOSED_COMBAT);

        if (Actor_CanSeeEnemy(self))
        {
            Actor_SetSubState(self, STATE_EXPOSED_COMBAT);
            self->exposedStartTime = level.time;
        }
    }
}

// BO1's shared Actor_AnimCombat path selects the species' combat animscript.
// JSGActor_LoadAnimScripts binds the T4 WaW zombie combat entry here.
static void Actor_Zombie_AnimCombat(actor_s *self)
{
    Actor_CheckCollisions(self);
    Actor_ClearPileUp(self);
    self->bUseGoalWeight = false;

    const ai_animmode_t animMode = self->pCloseEnt.isDefined()
        ? AI_ANIM_MOVE_CODE
        : AI_ANIM_USE_BOTH_DELTAS;
    Actor_SetAnimScript(
        self,
        &g_animScriptTable[self->species]->combat,
        AI_MOVE_STOP,
        animMode,
        AI_ANIM_FUNCTION_COMBAT);
}

static void Actor_Zombie_UpdateGoalPath(actor_s *self)
{
    self->goalPosChanged = false;
    if (self->ent->tagInfo)
    {
        if (Actor_HasPath(self))
            Actor_ClearPath(self);
        return;
    }

    if (!Actor_HasPath(self) && level.time < self->iTeamMoveWaitTime)
        return;

    const float previousGoal[3] = { self->codeGoal.pos[0], self->codeGoal.pos[1], self->codeGoal.pos[2] };
    Actor_UpdateGoalPos(self);
    self->goalPosChanged = !Vec3Compare(self->codeGoal.pos, previousGoal);
    if (self->goalPosChanged)
        Scr_Notify(self->ent, scr_const.goal_changed, 0);

    Actor_FindPathToGoalDirect(self);
}

// BO1 SP FUN_007d30d0 keeps moving through the outer half of the goal radius,
// except when another actor blocks the approach.
static bool Actor_Zombie_ShouldStopForCombat(actor_s *self)
{
    if (self->pPileUpActor || self->pCloseEnt.isDefined())
        return true;
    if (!Actor_PointAtGoal(self->Path.vFinalGoal, &self->codeGoal))
        return false;

    const float *origin = self->ent->r.currentOrigin;
    const pathnode_t *claimedNode = self->sentient->pClaimedNode;
    if (claimedNode && !Actor_KeepClaimedNode(self))
        return Actor_PointAt(origin, claimedNode->constant.vOrigin);

    const float radius = self->codeGoal.radius;
    const float buffer = radius * 0.5f < 64.0f ? radius * 0.5f : 64.0f;
    const float remaining = radius - buffer;
    const float heightDelta = origin[2] - self->codeGoal.pos[2];
    return heightDelta * heightDelta <= self->codeGoal.height * self->codeGoal.height
        && Vec2DistanceSq(origin, self->codeGoal.pos) <= remaining * remaining;
}

static void Actor_Zombie_ThinkCombat(actor_s *self)
{
    Actor_Zombie_UpdateGoalPath(self);

    if (Actor_HasPath(self) && Actor_CanSeeEnemy(self) && Actor_Zombie_ShouldStopForCombat(self))
        Actor_ClearPath(self);

    if (Actor_HasPath(self) && self->safeToChangeScript)
    {
        Actor_ClearScriptOrient(self);
        Actor_SetOrientMode(self, AI_ORIENT_TO_MOTION);
        Actor_MoveAlongPathWithTeam(self, true, true, true);
        return;
    }

    Actor_Zombie_AnimCombat(self);
    Actor_SetOrientMode(self, AI_ORIENT_TO_ENEMY);
}

static void Actor_Zombie_ThinkNonCombat(actor_s *self)
{
    Actor_Zombie_UpdateGoalPath(self);
    if (Actor_HasPath(self))
    {
        const float dx = self->ent->r.currentOrigin[0] - self->Path.vFinalGoal[0];
        const float dy = self->ent->r.currentOrigin[1] - self->Path.vFinalGoal[1];
        const float dz = self->ent->r.currentOrigin[2] - self->Path.vFinalGoal[2];
        const float walkDistanceSq = self->fWalkDist * self->fWalkDist;
        const bool run = dx * dx + dy * dy + dz * dz >= walkDistanceSq;

        Actor_ClearScriptOrient(self);
        Actor_MoveAlongPathWithTeam(self, run, true, true);
        Actor_SetOrientMode(self, AI_ORIENT_TO_MOTION);
        return;
    }

    if (Actor_GetTargetEntity(self))
        Actor_Zombie_AnimCombat(self);
    else
        Actor_AnimStop(self, &g_animScriptTable[self->species]->stop);

    // WaW's barrier script supplies an attack yaw to SetGoalPos and waits for
    // orientdone. Apply BO1's arrived noncombat orientation contract.
    T4ActorScriptExtension *scriptExtension = T4Actor_GetScriptExtension(self);
    if (Actor_IsAtGoal(self) && !self->scriptGoalEnt.isDefined() && scriptExtension->hasScriptGoalAngles)
    {
        scriptExtension->hasScriptGoalAngles = false;
        self->bNotifyTurnDone = true;
        self->ScriptOrient.eMode = AI_ORIENT_DONT_CHANGE;
        Actor_SetDesiredAngles(&self->ScriptOrient, 0.0f, self->scriptGoal.ang[1]);
        self->scriptGoal.ang[1] = 0.0f;
        return;
    }

    Actor_SetOrientMode(self, AI_ORIENT_TO_ENEMY);
}

actor_think_result_t __fastcall Actor_Zombie_Exposed_Think(actor_s *self)
{
    iassert(self);
    iassert(self->ent);
    iassert(self->sentient);
    iassert(self->species == AI_SPECIES_ZOMBIE);

    self->pszDebugInfo = "zombie_exposed";
    Actor_PreThink(self);
    Actor_Zombie_DecideExposedSubState(self);

    switch (self->eSubState[self->stateLevel])
    {
    case STATE_EXPOSED_COMBAT:
        self->pszDebugInfo = "zombie_exposed_combat";
        Actor_Zombie_ThinkCombat(self);
        break;

    case STATE_EXPOSED_NONCOMBAT:
        Actor_Zombie_ThinkNonCombat(self);
        break;

    case STATE_EXPOSED_REACQUIRE_MOVE:
        self->pszDebugInfo = "zombie_exposed_reacquire_move";
        if (Actor_HasPath(self))
        {
            Actor_ClearScriptOrient(self);
            Actor_SetOrientMode(self, AI_ORIENT_TO_MOTION);
            Actor_MoveAlongPathWithTeam(self, true, false, true);
        }
        else
        {
            Actor_Zombie_ThinkCombat(self);
        }
        break;

    default:
        // Preserve the BO1 exposed-state contract: unsupported exposed
        // substates must be handled by their species state table, not treated
        // as a dog action or silently accepted as a completed think.
        Com_Error(ERR_DROP, "BO1 zombie exposed thinker received substate %d", self->eSubState[self->stateLevel]);
        break;
    }

    Actor_PostThink(self);
    if (DB_IsT4CoopSession())
    {
        const unsigned int actorIndex = G_GetActorIndex(self);
        if (actorIndex < MAX_ACTORS && level.time - s_t4ZombieAiSampleTime[actorIndex] >= 2000)
        {
            gentity_s *target = Actor_GetTargetEntity(self);
            const int targetTeam = target && target->sentient
                ? static_cast<int>(target->sentient->eTeam)
                : -1;
            const int pathFirstNode = self->Path.wPathLen > 0
                ? self->Path.pts[self->Path.wPathLen - 1].iNodeNum : -1;
            const int pathGoalNode = self->Path.wPathLen > 0
                ? self->Path.pts[0].iNodeNum : -1;
            Com_Printf(18,
                "T4 zombie AI sample: entity %d actor %u team %d target %d targetTeam %d origin [%.1f %.1f %.1f] goal [%.1f %.1f %.1f] goalYaw %.1f yaw %.1f turnNotify %d pathNodes %u negStart %d pathFirst %d pathGoal %d state %d substate %d animscript %u mode %d health %d.\n",
                self->ent->s.number, actorIndex,
                self->sentient->eTeam,
                target ? target->s.number : -1, targetTeam,
                self->ent->r.currentOrigin[0], self->ent->r.currentOrigin[1], self->ent->r.currentOrigin[2],
                self->codeGoal.pos[0], self->codeGoal.pos[1], self->codeGoal.pos[2],
                self->scriptGoal.ang[1], self->ent->r.currentAngles[1], self->bNotifyTurnDone,
                self->Path.wPathLen, self->Path.wNegotiationStartNode, pathFirstNode, pathGoalNode,
                self->eState[self->stateLevel], self->eSubState[self->stateLevel],
                self->pAnimScriptFunc ? self->pAnimScriptFunc->name : 0, self->eAnimMode,
                self->ent->health);
            s_t4ZombieAiSampleTime[actorIndex] = level.time;
        }
    }
    return ACTOR_THINK_DONE;
}
