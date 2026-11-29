#pragma once

#include <universal/q_shared.h>

// BO1/KisakCOD SP actor dvars required by the shared actor logic. These are
// registered only for the T4 co-op MP session so the ordinary CoD4 MP runtime
// keeps its existing dvar surface.
extern const dvar_t *ai_disableSpawn;
extern const dvar_t *ai_enableBadPlaces;
extern const dvar_t *ai_eventDistBadPlace;
extern const dvar_t *ai_eventDistBullet;
extern const dvar_t *ai_eventDistBulletRunning;
extern const dvar_t *ai_eventDistDeath;
extern const dvar_t *ai_eventDistExplosion;
extern const dvar_t *ai_eventDistFootstep;
extern const dvar_t *ai_eventDistFootstepLite;
extern const dvar_t *ai_eventDistGrenadePing;
extern const dvar_t *ai_eventDistGunShot;
extern const dvar_t *ai_eventDistNewEnemy;
extern const dvar_t *ai_eventDistPain;
extern const dvar_t *ai_eventDistProjImpact;
extern const dvar_t *ai_eventDistProjPing;
extern const dvar_t *ai_eventDistReact;
extern const dvar_t *ai_eventDistSilencedShot;
extern const dvar_t *ai_foliageIngoreDist;
extern const dvar_t *ai_angularYawAccelRate;
extern const dvar_t *ai_angularYawDecelFactor;
extern const dvar_t *ai_angularYawEnabled;
extern const dvar_t *ai_debugAnimDeltas;
extern const dvar_t *ai_debugMayMove;
extern const dvar_t *ai_meleeHeight;
extern const dvar_t *ai_meleeRange;
extern const dvar_t *ai_meleeWidth;
extern const dvar_t *ai_noDodge;
extern const dvar_t *ai_showDodge;
extern const dvar_t *ai_showPaths;
extern const dvar_t *ai_pathNegotiationOverlapCost;
extern const dvar_t *ai_useBetterLookahead;
extern const dvar_t *ai_corpseCount;
extern const dvar_t *phys_ai_collision_mode;
extern const dvar_t *zombiemode;
extern const dvar_t *g_dumpAIEvents;
extern const dvar_t *g_ai;
extern const dvar_t *ai_debugEntIndex;
extern const dvar_t *ai_debugThreatSelection;
extern const dvar_t *ai_maxAttackerCount;
extern const dvar_t *ai_noPathToEnemyGiveupTime;
extern const dvar_t *ai_pathMomentum;
extern const dvar_t *ai_playerFarAccuracy;
extern const dvar_t *ai_playerFarRange;
extern const dvar_t *ai_playerNearAccuracy;
extern const dvar_t *ai_playerNearRange;
extern const dvar_t *ai_showPotentialThreatDir;
extern const dvar_t *ai_showVolume;
extern const dvar_t *ai_threatUpdateInterval;
extern const dvar_t *g_entinfo_AItext;
extern const dvar_t *g_entinfo_maxdist;
extern const dvar_t *g_entinfo_scale;
extern const dvar_t *perk_dogsAttackGhost;
extern const dvar_t *g_spawnai;
extern const dvar_t *g_connectpaths;
extern const dvar_t *enable_moving_paths;
extern const dvar_t *ai_showNodes;
extern const dvar_t *ai_showNodesDist;
extern const dvar_t *ai_showNearestNode;
extern const dvar_t *ai_showFriendlyChains;
extern const dvar_t *ai_debugFindPath;
extern const dvar_t *ai_debugFindPathDirect;
extern const dvar_t *ai_debugFindPathLock;
extern const dvar_t *ai_debugFindPathWidth;
extern const dvar_t *ai_showVisData;
extern const dvar_t *ai_showVisDataDist;
extern const dvar_t *ai_debugClaimedNodes;
extern const dvar_t *ai_showBadPlaces;

void T4Actor_RegisterDvars();
