#include "actor_dvars.h"

#include <qcommon/qcommon.h>

const dvar_t *ai_disableSpawn;
const dvar_t *ai_enableBadPlaces;
const dvar_t *ai_eventDistBadPlace;
const dvar_t *ai_eventDistBullet;
const dvar_t *ai_eventDistBulletRunning;
const dvar_t *ai_eventDistDeath;
const dvar_t *ai_eventDistExplosion;
const dvar_t *ai_eventDistFootstep;
const dvar_t *ai_eventDistFootstepLite;
const dvar_t *ai_eventDistGrenadePing;
const dvar_t *ai_eventDistGunShot;
const dvar_t *ai_eventDistNewEnemy;
const dvar_t *ai_eventDistPain;
const dvar_t *ai_eventDistProjImpact;
const dvar_t *ai_eventDistProjPing;
const dvar_t *ai_eventDistReact;
const dvar_t *ai_eventDistSilencedShot;
const dvar_t *ai_foliageIngoreDist;
const dvar_t *ai_angularYawAccelRate;
const dvar_t *ai_angularYawDecelFactor;
const dvar_t *ai_angularYawEnabled;
const dvar_t *ai_debugAnimDeltas;
const dvar_t *ai_debugMayMove;
const dvar_t *ai_meleeHeight;
const dvar_t *ai_meleeRange;
const dvar_t *ai_meleeWidth;
const dvar_t *ai_noDodge;
const dvar_t *ai_showDodge;
const dvar_t *ai_showPaths;
const dvar_t *ai_pathNegotiationOverlapCost;
const dvar_t *ai_useBetterLookahead;
const dvar_t *ai_corpseCount;
const dvar_t *phys_ai_collision_mode;
const dvar_t *zombiemode;
const dvar_t *g_dumpAIEvents;
const dvar_t *g_ai;
const dvar_t *ai_debugEntIndex;
const dvar_t *ai_debugThreatSelection;
const dvar_t *ai_maxAttackerCount;
const dvar_t *ai_noPathToEnemyGiveupTime;
const dvar_t *ai_pathMomentum;
const dvar_t *ai_playerFarAccuracy;
const dvar_t *ai_playerFarRange;
const dvar_t *ai_playerNearAccuracy;
const dvar_t *ai_playerNearRange;
const dvar_t *ai_showPotentialThreatDir;
const dvar_t *ai_showVolume;
const dvar_t *ai_threatUpdateInterval;
const dvar_t *g_entinfo_AItext;
const dvar_t *g_entinfo_maxdist;
const dvar_t *g_entinfo_scale;
const dvar_t *perk_dogsAttackGhost;
const dvar_t *g_spawnai;
const dvar_t *g_connectpaths;
const dvar_t *enable_moving_paths;
const dvar_t *ai_showNodes;
const dvar_t *ai_showNodesDist;
const dvar_t *ai_showNearestNode;
const dvar_t *ai_showFriendlyChains;
const dvar_t *ai_debugFindPath;
const dvar_t *ai_debugFindPathDirect;
const dvar_t *ai_debugFindPathLock;
const dvar_t *ai_debugFindPathWidth;
const dvar_t *ai_showVisData;
const dvar_t *ai_showVisDataDist;
const dvar_t *ai_debugClaimedNodes;
const dvar_t *ai_showBadPlaces;

static const char *s_actorEntInfoTextNames[] = { "all", "brief", "combat", "movement", "state", NULL };

void T4Actor_RegisterDvars()
{
    Dvar_RegisterBool("ai_traceCover", false, 0, "Log actor cover claims and sampled movement toward claimed nodes");
    Dvar_RegisterBool("ai_badPathSpam", false, 0, "Log bad paths while AI is suppressed");
    // Path/actor controls follow KisakCOD SP and BO1 MP registration defaults.
    // g_connectpaths remains off in the retail fastfile runtime.
    g_spawnai = Dvar_RegisterBool("g_spawnai", true, 0xA2u, "Enable AI spawning");
    g_connectpaths = Dvar_RegisterInt("g_connectpaths", 0, 0, 3, 0, "Connect paths");
    enable_moving_paths = Dvar_RegisterInt("enable_moving_paths", 1, 0, 1, 0, "Enable moving paths");
    ai_showNodes = Dvar_RegisterInt("ai_showNodes", 0, 0, 4, 0x80u,
        "Show AI navigation node debug information");
    ai_showNodesDist = Dvar_RegisterFloat("ai_showNodesDist", 384.0f, 0.0f, FLT_MAX, 0x80u, "");
    ai_showNearestNode = Dvar_RegisterInt("ai_showNearestNode", 0, 0, 64, 0x80u,
        "Show nodes closest to AI");
    ai_showFriendlyChains = Dvar_RegisterInt("ai_showFriendlyChains", 0, 0, 2, 0x80u,
        "Display debug information for friendly chains");
    ai_debugFindPath = Dvar_RegisterInt("ai_debugFindPath", 0, 0, 5, 0x80u,
        "Display AI find-path debugging information");
    ai_debugFindPathDirect = Dvar_RegisterBool("ai_debugFindPathDirect", false, 0x80u,
        "Display AI direct-path debugging information");
    ai_debugFindPathLock = Dvar_RegisterBool("ai_debugFindPathLock", false, 0x80u,
        "Lock AI find-path debugging information");
    ai_debugFindPathWidth = Dvar_RegisterFloat("ai_debugFindPathWidth", 0.0f, -FLT_MAX, FLT_MAX, 0x80u, "");
    ai_showVisData = Dvar_RegisterInt("ai_showVisData", 0, 0, 2, 0x80u,
        "Display path visibility data");
    ai_showVisDataDist = Dvar_RegisterFloat("ai_showVisDataDist", 1000.0f, 0.0f, FLT_MAX, 0x80u, "");
    ai_debugClaimedNodes = Dvar_RegisterInt("ai_debugClaimedNodes", 0, 0, 64, 0x80u,
        "Display claimed pathnodes");
    ai_showBadPlaces = Dvar_RegisterBool("ai_showBadPlaces", false, 0x80u,
        "Display AI bad places");
    g_ai = Dvar_RegisterBool("g_ai", true, 0x2080u, "Enable AI");
    ai_debugEntIndex = Dvar_RegisterInt("ai_debugEntIndex", -1, -1, ENTITYNUM_NONE, 0,
        "Entity index of an entity to debug");
    ai_debugThreatSelection = Dvar_RegisterBool("ai_debugThreatSelection", false, 0x81u,
        "Enable debugging information for threat selection");
    ai_maxAttackerCount = Dvar_RegisterInt("ai_maxAttackerCount", 2, 0, 1000, 0x80u,
        "Maximum number of AI attackers per player");
    ai_noPathToEnemyGiveupTime = Dvar_RegisterInt("ai_noPathToEnemyGiveupTime", 6000, 0, 60000, 0x80u,
        "Time AI continues attacking after losing path access to its target");
    ai_pathMomentum = Dvar_RegisterFloat("ai_pathMomentum", 0.78f, 0.0f, 0.9f, 0x82u,
        "Momentum factor for continuing motion in the previous direction");
    ai_playerNearAccuracy = Dvar_RegisterFloat("ai_playerNearAccuracy", 0.5f, 0.0f, 1.0f, 2u,
        "Accuracy for AI near a player");
    ai_playerNearRange = Dvar_RegisterFloat("ai_playerNearRange", 800.0f, 0.0f, FLT_MAX, 2u,
        "Maximum range for AI to use near accuracy");
    ai_playerFarAccuracy = Dvar_RegisterFloat("ai_playerFarAccuracy", 0.1f, 0.0f, 1.0f, 2u,
        "Accuracy for AI far from a player");
    ai_playerFarRange = Dvar_RegisterFloat("ai_playerFarRange", 2000.0f, 0.0f, FLT_MAX, 2u,
        "Minimum range for AI to use far accuracy");
    ai_showPotentialThreatDir = Dvar_RegisterBool("ai_showPotentialThreatDir", false, 0x80u,
        "Display AI potential threat direction");
    ai_showVolume = Dvar_RegisterInt("ai_showVolume", -1, -1, ENTITYNUM_NONE, 0x80u,
        "Draw an AI goal volume or safe volume");
    ai_threatUpdateInterval = Dvar_RegisterInt("ai_threatUpdateInterval", 500, 0, 0x7FFFFFFF, 0x82u,
        "AI target threat update interval in milliseconds");
    g_entinfo_AItext = Dvar_RegisterEnum("g_entinfo_AItext", s_actorEntInfoTextNames, 1, 0x80u,
        "Type of text information for AI entity info");
    g_entinfo_maxdist = Dvar_RegisterFloat("g_entinfo_maxdist", 2048.0f, 0.0f, FLT_MAX, 0x80u,
        "Maximum distance to show entity info");
    g_entinfo_scale = Dvar_RegisterFloat("g_entinfo_scale", 1.2f, 0.0f, 10.0f, 0x80u,
        "Scale for AI entity debug information");
    perk_dogsAttackGhost = Dvar_RegisterBool("perk_dogsAttackGhost", true, 0x80u,
        "Whether dog actors can target players with the untargeted perk");
    zombiemode = Dvar_FindVar("zombiemode");
    iassert(zombiemode);
    ai_corpseCount = Dvar_RegisterInt("ai_corpseCount", 5, 0, 8, 3u,
        "Maximum number of AI corpses");
    // BO1 registers this switch at 1; path-link authoring uses it to allow the
    // actor's real collision solver to deflect around minor obstructions.
    phys_ai_collision_mode = Dvar_RegisterInt("phys_ai_collision_mode", 1, 0, 1, 0,
        "Actor collision mode used by AI movement and path-link checks");
    ai_pathNegotiationOverlapCost = Dvar_RegisterFloat("ai_pathNegotiationOverlapCost", 300.0f, 0.0f, 1000.0f,
        0x82u, "The distance AI would travel around to avoid a negotiation being used");
    ai_useBetterLookahead = Dvar_RegisterBool("ai_useBetterLookahead", true, 0x80u,
        "Use the SP path lookahead growth behavior");
    // Match BO1's actor event and movement dvars. WaW Zombies uses 256 units
    // for projectile-impact awareness, the BO1 zombie-mode value.
    ai_enableBadPlaces = Dvar_RegisterBool("ai_enableBadPlaces", true, 0,
        "Toggle the AI bad-place system");
    g_dumpAIEvents = Dvar_RegisterInt("g_aiEventDump", -1, -1, 1023, 0x80u,
        "Print AI events happening for this entity");
    ai_eventDistFootstep = Dvar_RegisterFloat("ai_eventDistFootstep", 512.0f, 0.0f, 30000.0f, 0x3080u, "Distance used for AI event");
    ai_eventDistFootstepLite = Dvar_RegisterFloat("ai_eventDistFootstepLite", 256.0f, 0.0f, 30000.0f, 0x3080u, "Distance used for AI event");
    ai_eventDistNewEnemy = Dvar_RegisterFloat("ai_eventDistNewEnemy", 1024.0f, 0.0f, 30000.0f, 0x3080u, "Distance used for AI event");
    ai_eventDistReact = Dvar_RegisterFloat("ai_eventDistReact", 512.0f, 0.0f, FLT_MAX, 0x3080u, "Distance used for AI event");
    ai_eventDistPain = Dvar_RegisterFloat("ai_eventDistPain", 512.0f, 0.0f, 30000.0f, 0x3080u, "Distance used for AI event");
    ai_eventDistDeath = Dvar_RegisterFloat("ai_eventDistDeath", 1024.0f, 0.0f, 30000.0f, 0x3080u, "Distance used for AI event");
    ai_eventDistExplosion = Dvar_RegisterFloat("ai_eventDistExplosion", 1024.0f, 0.0f, 30000.0f, 0x3080u, "Distance used for AI event");
    ai_eventDistGrenadePing = Dvar_RegisterFloat("ai_eventDistGrenadePing", 512.0f, 0.0f, 30000.0f, 0x3080u, "Distance used for AI event");
    ai_eventDistProjPing = Dvar_RegisterFloat("ai_eventDistProjPing", 128.0f, 0.0f, 30000.0f, 0x3080u, "Distance used for AI event");
    ai_eventDistGunShot = Dvar_RegisterFloat("ai_eventDistGunShot", 2048.0f, 0.0f, 30000.0f, 0x3080u, "Distance used for AI event");
    ai_eventDistSilencedShot = Dvar_RegisterFloat("ai_eventDistSilencedShot", 128.0f, 0.0f, 30000.0f, 0x3080u, "Distance used for AI event");
    ai_eventDistBullet = Dvar_RegisterFloat("ai_eventDistBullet", 96.0f, 0.0f, 30000.0f, 0x3080u, "Distance used for AI event");
    ai_eventDistBulletRunning = Dvar_RegisterFloat("ai_eventDistBulletRunning", 200.0f, 0.0f, FLT_MAX, 0x3080u, "Distance used for AI event");
    ai_eventDistProjImpact = Dvar_RegisterFloat("ai_eventDistProjImpact", 256.0f, 0.0f, 30000.0f, 0x3080u, "Distance used for AI event");
    ai_eventDistBadPlace = Dvar_RegisterFloat("ai_eventDistBadPlace", 256.0f, 0.0f, 30000.0f, 0x3080u, "Distance used for AI event");
    ai_foliageIngoreDist = Dvar_RegisterFloat("ai_foliageSeeThroughDist", 128.0f, 0.0f, FLT_MAX, 0x3080u,
        "Maximum distance AI ignore foliage for sight trace to targets");
    ai_angularYawEnabled = Dvar_RegisterBool("ai_angularYawEnabled", false, 0x4080u,
        "Turn on velocity based body rotation");
    ai_angularYawAccelRate = Dvar_RegisterFloat("ai_angularYawAccelRate", 1200.0f, 0.0f, 5000.0f, 0x4080u,
        "Yaw acceleration rate");
    ai_angularYawDecelFactor = Dvar_RegisterFloat("ai_angularYawDecelFactor", 1.0f, 0.0f, 5.0f, 0x4080u,
        "Yaw deceleration factor");
    ai_debugAnimDeltas = Dvar_RegisterInt("ai_debugAnimDeltas", 0, 0, 1023, 0x80u,
        "Display animation delta debug information");
    ai_debugMayMove = Dvar_RegisterBool("ai_debugMayMove", false, 0x80u,
        "Display debug traces used by actor may-move checks");
    ai_showPaths = Dvar_RegisterInt("ai_showPaths", 0, 0, 2, 0x80u, "Show AI navigation paths");
    ai_noDodge = Dvar_RegisterBool("ai_noDodge", false, 0x2080u, "AI won't dodge to the side");
    ai_showDodge = Dvar_RegisterBool("ai_showDodge", false, 0x80u, "Display debug information for AI dodging");
    ai_disableSpawn = Dvar_RegisterBool("ai_disableSpawn", false, 0x2080u, "Do not spawn AI");
    ai_meleeRange = Dvar_RegisterFloat("ai_meleeRange", 64.0f, 0.0f, 1000.0f, 0x80u,
        "The maximum range of the AI's melee attack");
    ai_meleeWidth = Dvar_RegisterFloat("ai_meleeWidth", 20.0f, 0.0f, 1000.0f, 0x80u,
        "The width of the AI's melee attack");
    ai_meleeHeight = Dvar_RegisterFloat("ai_meleeHeight", 10.0f, 0.0f, 1000.0f, 0x80u,
        "The height of the AI's melee attack");
}
