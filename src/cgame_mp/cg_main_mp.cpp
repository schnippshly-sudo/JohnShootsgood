#ifndef KISAK_MP
#error This File is MultiPlayer Only
#endif

#include <universal/q_shared.h>
#include <qcommon/t5_world_dispatch.h>
#if defined(KISAK_UNIFIED_T5_PROVIDER)
#include <database/db_t5_frontend_ui.h>
void CG_ApplyT5FactionPresentation(int client);
#endif
#include <win32/win_local.h>
#include "cg_local_mp.h"
#include "cg_public_mp.h"
#include <universal/surfaceflags.h>
#include <ui_mp/ui_mp.h>
#include <qcommon/mem_track.h>
#include <DynEntity/DynEntity_client.h>
#include <ragdoll/ragdoll.h>
#include <client/client.h>
#include <universal/com_sndalias.h>
#include <universal/com_memory.h>
#include <EffectsCore/fx_system.h>
#include <gfx_d3d/r_rendercmds.h>
#include <aim_assist/aim_assist.h>
#include <script/scr_const.h>
#include <script/scr_animtree.h>
#include <universal/com_files.h>
#include <qcommon/threads.h>
#include <stringed/stringed_hooks.h>
#include <database/database.h>
#include <database/db_t4_oat_adapter.h>
#include <bgame/bg_public.h>
#include <gfx_d3d/r_bsp.h>
#include <gfx_d3d/r_dpvs.h>
#include <gfx_d3d/r_primarylights.h>
#include <gfx_d3d/r_model.h>
#include <script/scr_vm.h>
#include <game_mp/g_main_mp.h>
#include <physics/phys_local.h>
#include <cgame/cg_phys_obj_id.h>

extern const dvar_t *mantle_enable;

bool g_mapLoaded;
bool g_ambientStarted;
static bool s_cgameContextInitialized[MAX_LOCAL_CLIENTS] = {};

static void CG_LogCampaignSecondCGameOwnership(const char *phase, int localClientNum)
{
    const dvar_s *probe = Dvar_FindVar("iw3_campaign_splitScreenDiagnostics");
    if (localClientNum == 0 || !probe || probe->type != DVAR_TYPE_BOOL || !probe->current.enabled)
        return;

    Com_Printf(CON_CHANNEL_CLIENT,
        "IW3 second-CGame init ownership: phase=%s mantleGlobal=%p mantleLookup=%p visionDvars=%p/%p/%p visionLookup=%p bgs=%p activeClient=%d.\n",
        phase, mantle_enable, Dvar_FindVar("mantle_enable"),
        nightVisionFadeInOutTime, nightVisionPowerOnTime, nightVisionDisableEffects,
        Dvar_FindVar("nightVisionDisableEffects"), bgs, cg_activeLocalClientNum);
    Com_FlushLogFile(true);
}

static XModel *s_t4PlayerWorldWeaponModels[128][16] = {};
static bool s_t4PlayerWorldWeaponResolved[128][16] = {};

static void CG_ResetT4PlayerWorldWeaponModels()
{
    memset(s_t4PlayerWorldWeaponModels, 0, sizeof(s_t4PlayerWorldWeaponModels));
    memset(s_t4PlayerWorldWeaponResolved, 0, sizeof(s_t4PlayerWorldWeaponResolved));
}

int cg_activeLocalClientNum = 0;
float cg_entityOriginStorage[MAX_LOCAL_CLIENTS][MAX_GENTITIES][3];
weaponInfo_s cg_weaponsStorage[MAX_LOCAL_CLIENTS][128];
cgMedia_t cgMedia;
centity_s cg_entitiesStorage[MAX_LOCAL_CLIENTS][MAX_GENTITIES];
cg_s cgArrayStorage[MAX_LOCAL_CLIENTS];
cgs_t cgsArrayStorage[MAX_LOCAL_CLIENTS];
UiContext cgDC[MAX_LOCAL_CLIENTS];

const dvar_t * cg_hudGrenadeIconEnabledFlash;
const dvar_t *cg_hudGrenadePointerPulseMax;
const dvar_t *cg_laserLight;
const dvar_t *cg_drawVersionY;
const dvar_t *cg_drawVersion;
const dvar_t *cg_drawPerformanceWarnings;
const dvar_t *cg_gun_y  ;
const dvar_t *cg_hudSayPosition;
const dvar_t *cg_enemyNameFadeOut;
const dvar_t *cg_fovMin ;
const dvar_t *cg_drawBreathHint;
const dvar_t *cg_enemyNameFadeIn;
const dvar_t *cg_hudGrenadeIconMaxRangeFrag;
const dvar_t *cg_drawFPS;
const dvar_t *cg_drawVersionX;
const dvar_t *cg_thirdPerson;
const dvar_t *iw3_campaign_thirdPerson;
const dvar_t *nameAboveHead;
const dvar_t *camera_thirdPerson;
const dvar_t *camera_thirdPersonOffset;
const dvar_t *camera_thirdPersonOffsetAds;
const dvar_t *camera_thirdPersonOffsetTurretAds;
const dvar_t *camera_thirdPersonFovScale;
const dvar_t *camera_thirdPersonAdsTransScale;
const dvar_t *camera_thirdPersonCrosshairOffset;
const dvar_t *cg_drawThirdPersonAimTrace;
const dvar_t *cg_overheadNamesNearDist;
const dvar_t *cg_drawHealth;
const dvar_t *cg_brass  ;
const dvar_t *cg_weaponHintsCoD1Style;
const dvar_t *debugOverlay;
const dvar_t *cg_viewZSmoothingMax;
const dvar_t *cg_marks_ents_player_only;
const dvar_t *cg_drawCrosshair;
const dvar_t *cg_friendlyNameFadeOut;
const dvar_t *cg_packetAnalysisEntTextScale;
const dvar_t *cg_hudSplitscreenCompassScale;
const dvar_t *cg_laserRadius;
const dvar_t *cg_invalidCmdHintDuration;
const dvar_t *cg_mapLocationSelectionCursorSpeed;
const dvar_t *cg_hudSplitscreenStanceScale;
const dvar_t *cg_hudGrenadeIconWidth;
const dvar_t *cg_gun_z  ;
const dvar_t *cg_hudDamageIconOffset;
const dvar_t *overrideNVGModelWithKnife;
const dvar_t *cg_voiceIconSize;
const dvar_t *cg_viewZSmoothingMin;
const dvar_t *cg_drawTurretCrosshair;
const dvar_t *cg_hudDamageIconHeight;
const dvar_t *cg_drawSnapshot;
const dvar_t *cg_hudChatPosition;
const dvar_t *cg_weaponrightbone;
const dvar_t *cg_drawShellshock;
const dvar_t *cg_overheadNamesMaxDist;
const dvar_t *cg_gun_move_minspeed;
const dvar_t *cg_gun_ofs_u;
const dvar_t *cg_subtitles;
const dvar_t *cg_packetAnalysisTextY;
const dvar_t *cg_hudStanceHintPrints;
const dvar_t *cg_youInKillCamSize;
const dvar_t *cg_hudDamageIconWidth;
const dvar_t *cg_overheadNamesFarScale;
const dvar_t *cg_hudProneY;
const dvar_t *cg_draw2D ;
const dvar_t *hud_drawhud;
const dvar_t *cg_gun_x  ;
const dvar_t *cg_crosshairAlpha;
const dvar_t *cg_friendlyNameFadeIn;
const dvar_t *cg_laserLightRadius;
const dvar_t *cg_overheadNamesFarDist;
const dvar_t *cg_packetAnalysisClient;
const dvar_t *cg_debugPosition;
const dvar_t *cg_drawThroughWalls;
const dvar_t *cg_drawGun;
const dvar_t *cg_hudGrenadeIconOffset;
const dvar_t *cg_hudSplitscreenScoreboardScale;
const dvar_t *cg_overheadNamesSize;
const dvar_t *cg_centertime;
const dvar_t *cg_chatHeight;
const dvar_t *cg_hudGrenadePointerPulseFreq;
const dvar_t *cg_minicon;
const dvar_t *cg_drawCrosshairNamesPosX;
const dvar_t *cg_overheadNamesFont;
const dvar_t *cg_gun_move_rate;
const dvar_t *cg_tracerSpeed;
const dvar_t *cg_laserFlarePct;
const dvar_t *cg_invalidCmdHintBlinkInterval;
const dvar_t *cg_overheadRankSize;
const dvar_t *cg_hudGrenadePointerPivot;
const dvar_t *cg_crosshairAlphaMin;
const dvar_t *cg_laserLightEndOffset;
const dvar_t *cg_tracerChance;
const dvar_t *cg_hudGrenadeIconInScope;
const dvar_t *cg_hudSplitscreenBannerScoreboardScale;
const dvar_t *cg_fovScale;
const dvar_t *cg_crosshairEnemyColor;
const dvar_t *cg_drawRumbleDebug;
const dvar_t *cg_laserRangePlayer;
const dvar_t *cg_tracerScale;
const dvar_t *cg_weaponCycleDelay;
const dvar_t *cg_laserRange;
const dvar_t *cg_laserForceOn;
const dvar_t *cg_gameMessageWidth;
const dvar_t *cg_thirdPersonRange;
const dvar_t *cg_gun_ofs_r;
const dvar_t *cg_hudGrenadeIconMaxHeight;
const dvar_t *cg_debugEvents;
const dvar_t *cg_hudGrenadeIconMaxRangeFlash;
const dvar_t *cg_deadHearAllLiving;
const dvar_t *cg_hudStanceFlash;
const dvar_t *cg_overheadNamesGlow;
const dvar_t *cg_drawScriptUsage;
const dvar_t *cg_crosshairDynamic;
const dvar_t *cg_hudDamageIconInScope;
const dvar_t *cg_drawFriendlyNames;
const dvar_t *cg_drawCrosshairNames;
const dvar_t *friendlyNameFontObjective;
const dvar_t *friendlyNameFontSize;
const dvar_t *friendlyNameFontColor;
const dvar_t *friendlyNameFontGlowColor;
const dvar_t *cg_gun_move_r;
const dvar_t *cg_constantSizeHeadIcons;
const dvar_t *cg_viewZSmoothingTime;
const dvar_t *cg_footsteps;
const dvar_t *cg_gun_move_f;
const dvar_t *cg_hudGrenadeIconHeight;
const dvar_t *cg_hudGrenadePointerWidth;
const dvar_t *cg_drawWVisDebug;
const dvar_t *cg_nopredict;
const dvar_t *cg_drawMaterial;
const dvar_t *cg_deadChatWithTeam;
const dvar_t *cg_firstPersonTracerChance;
const dvar_t *cg_synchronousClients;
const dvar_t *snd_drawInfo;
const dvar_t *cg_debug_overlay_viewport;
const dvar_t *cg_packetAnalysisEntTextY;
const dvar_t *cg_connectionIconSize;
const dvar_t *cg_dumpAnims;
const dvar_t *cg_errorDecay;
const dvar_t *cg_subtitleWidthStandard;
const dvar_t *cg_hudGrenadePointerPulseMin;
const dvar_t *cg_tracerScaleMinDist;
const dvar_t *cg_laserEndOffset;
const dvar_t *cg_drawMantleHint;
const dvar_t *cg_gameBoldMessageWidth;
const dvar_t *cg_tracerWidth;
const dvar_t *cg_drawSpectatorMessages;
const dvar_t *cg_everyoneHearsEveryone;
const dvar_t *cg_laserLightBodyTweak;
const dvar_t *cg_packetAnalysisTextScale;
const dvar_t *cg_drawCrosshairNamesPosY;
const dvar_t *cg_headIconMinScreenRadius;
const dvar_t *cg_chatTime;
const dvar_t *cg_drawFPSLabels;
const dvar_t *cg_drawpaused;
const dvar_t *cg_splitscreenSpectatorScaleIncrease;
const dvar_t *cg_hudDamageIconTime;
const dvar_t *cg_debugInfoCornerOffset;
const dvar_t *cg_blood  ;
const dvar_t *cg_teamChatsOnly;
const dvar_t *cg_weaponleftbone;
const dvar_t *cg_scriptIconSize;
const dvar_t *cg_showmiss;
const dvar_t *cg_predictItems;
const dvar_t *cg_deadChatWithDead;
const dvar_t *cg_descriptiveText;
const dvar_t *cg_fov    ;
const dvar_t *cg_hudSplitscreenCompassElementScale;
const dvar_t *cg_subtitleWidthWidescreen;
const dvar_t *cg_drawLagometer;
const dvar_t *cg_developer;
const dvar_t *cg_tracerScrewRadius;
const dvar_t *cg_hudGrenadePointerHeight;
const dvar_t *cg_gun_move_u;
const dvar_t *cg_hintFadeTime;
const dvar_t *cg_subtitleMinTime;
const dvar_t *cg_tracerScaleDistRange;
const dvar_t *cg_deadHearTeamLiving;
const dvar_t *cg_paused ;
const dvar_t *cg_cursorHints;
const dvar_t *cg_thirdPersonAngle;
const dvar_t *cg_gun_ofs_f;
const dvar_t *cg_laserLightBeginOffset;
const dvar_t *cg_overheadIconSize;
const dvar_t *cg_tracerScrewDist;
const dvar_t *cg_tracerLength;
const dvar_t *cg_hudChatIntermissionPosition;
const dvar_t *cg_hudVotePosition;
const dvar_t *cg_fs_debug;
//const dvar_t *g_compassShowEnemies;

const char *debugOverlayNames[4] = { "Off", "ViewmodelInfo", "FontTest", NULL }; // idb

const char *cg_drawFpsNames[5] =
{
    "Off",
    "Simple",
    "SimpleRanges",
    "Verbose",
    NULL
};

const char *snd_drawInfoStrings[5] =
{
    "None",
    "3D",
    "Stream",
    "2D",
    NULL
};

const char *cg_drawMaterialNames[5] =
{
    "Off",
    "CONTENTS_SOLID",
    "MASK_SHOT",
    "MASK_PLAYERSOLID",
    NULL
};

bool __cdecl CG_IsRagdollTrajectory(const trajectory_t *trajectory)
{
    if (!trajectory)
        MyAssertHandler(".\\cgame_mp\\cg_main_mp.cpp", 367, 0, "%s", "trajectory");
    if (!ragdoll_enable)
        MyAssertHandler(".\\cgame_mp\\cg_main_mp.cpp", 368, 0, "%s", "ragdoll_enable");
    return ragdoll_enable->current.enabled
        && trajectory->trType >= TR_FIRST_RAGDOLL
        && trajectory->trType <= TR_RAGDOLL_INTERPOLATE;
}

void __cdecl CG_RegisterDvars()
{
    Dvar_RegisterBool("cg_debugCrosshairColorDiagnostics", 0, DVAR_NOFLAG,
        "Print throttled crosshair identification diagnostics.");
    Dvar_RegisterBool("iw3_campaignHudDiagnostics", false, DVAR_NOFLAG,
        "Rate-limit per-viewport campaign HUD dispatch and offhand inventory diagnostics.");
    cg_drawPerformanceWarnings = Dvar_RegisterBool(
        "cg_drawPerformanceWarnings", 1, DVAR_CHEAT,
        "Draw various debug performance warning overlays.");
    // CL_Init calls this before the first map selects the campaign database,
    // so the campaign-session predicate is not reliable at registration time.
    // Register the real SP dvar unconditionally; its MP consumer is campaign-gated.
    Dvar_RegisterBool("cg_cinematicFullscreen", 1, DVAR_SAVED,
        "Draw in-game cinematics full screen.");
    if (DB_IsIW3CampaignSession())
    {
        Dvar_RegisterBool("hud_gasMaskOverlay", 0, DVAR_SAVED,
            "Signals the original FacemaskOverlay HUD menu to draw, controlled by campaign script.");
    }

    DvarLimits min; // [esp+8h] [ebp-10h]
    DvarLimits mina; // [esp+8h] [ebp-10h]
    DvarLimits minb; // [esp+8h] [ebp-10h]
    DvarLimits minc; // [esp+8h] [ebp-10h]
    DvarLimits mind; // [esp+8h] [ebp-10h]
    DvarLimits mine; // [esp+8h] [ebp-10h]
    DvarLimits minf; // [esp+8h] [ebp-10h]
    DvarLimits ming; // [esp+8h] [ebp-10h]
    DvarLimits minh; // [esp+8h] [ebp-10h]
    DvarLimits mini; // [esp+8h] [ebp-10h]
    DvarLimits minj; // [esp+8h] [ebp-10h]
    DvarLimits mink; // [esp+8h] [ebp-10h]
    DvarLimits minl; // [esp+8h] [ebp-10h]
    DvarLimits minm; // [esp+8h] [ebp-10h]
    DvarLimits minn; // [esp+8h] [ebp-10h]
    DvarLimits mino; // [esp+8h] [ebp-10h]
    DvarLimits minp; // [esp+8h] [ebp-10h]
    DvarLimits minq; // [esp+8h] [ebp-10h]
    DvarLimits minr; // [esp+8h] [ebp-10h]
    DvarLimits mins; // [esp+8h] [ebp-10h]
    DvarLimits mint; // [esp+8h] [ebp-10h]
    DvarLimits minu; // [esp+8h] [ebp-10h]
    DvarLimits minv; // [esp+8h] [ebp-10h]
    DvarLimits minw; // [esp+8h] [ebp-10h]
    DvarLimits minx; // [esp+8h] [ebp-10h]
    DvarLimits miny; // [esp+8h] [ebp-10h]
    DvarLimits minz; // [esp+8h] [ebp-10h]
    DvarLimits minba; // [esp+8h] [ebp-10h]
    DvarLimits minbb; // [esp+8h] [ebp-10h]
    DvarLimits minbc; // [esp+8h] [ebp-10h]
    DvarLimits minbd; // [esp+8h] [ebp-10h]
    DvarLimits minbe; // [esp+8h] [ebp-10h]
    DvarLimits minbf; // [esp+8h] [ebp-10h]
    DvarLimits minbg; // [esp+8h] [ebp-10h]
    DvarLimits minbh; // [esp+8h] [ebp-10h]
    DvarLimits minbi; // [esp+8h] [ebp-10h]
    DvarLimits minbj; // [esp+8h] [ebp-10h]
    DvarLimits minbk; // [esp+8h] [ebp-10h]
    DvarLimits minbl; // [esp+8h] [ebp-10h]
    DvarLimits minbm; // [esp+8h] [ebp-10h]
    DvarLimits minbn; // [esp+8h] [ebp-10h]
    DvarLimits minbo; // [esp+8h] [ebp-10h]
    DvarLimits minbp; // [esp+8h] [ebp-10h]
    DvarLimits minbq; // [esp+8h] [ebp-10h]
    DvarLimits minbr; // [esp+8h] [ebp-10h]
    DvarLimits minbs; // [esp+8h] [ebp-10h]
    DvarLimits minbt; // [esp+8h] [ebp-10h]
    DvarLimits minbu; // [esp+8h] [ebp-10h]
    DvarLimits minbv; // [esp+8h] [ebp-10h]
    DvarLimits minbw; // [esp+8h] [ebp-10h]
    DvarLimits minbx; // [esp+8h] [ebp-10h]
    DvarLimits minby; // [esp+8h] [ebp-10h]
    DvarLimits minbz; // [esp+8h] [ebp-10h]
    DvarLimits minca; // [esp+8h] [ebp-10h]
    DvarLimits mincb; // [esp+8h] [ebp-10h]
    DvarLimits mincc; // [esp+8h] [ebp-10h]
    DvarLimits mincd; // [esp+8h] [ebp-10h]
    DvarLimits mince; // [esp+8h] [ebp-10h]
    DvarLimits mincf; // [esp+8h] [ebp-10h]
    DvarLimits mincg; // [esp+8h] [ebp-10h]
    DvarLimits minch; // [esp+8h] [ebp-10h]
    DvarLimits minci; // [esp+8h] [ebp-10h]
    DvarLimits mincj; // [esp+8h] [ebp-10h]
    DvarLimits minck; // [esp+8h] [ebp-10h]
    DvarLimits mincl; // [esp+8h] [ebp-10h]
    DvarLimits mincm; // [esp+8h] [ebp-10h]
    DvarLimits mincn; // [esp+8h] [ebp-10h]
    DvarLimits minco; // [esp+8h] [ebp-10h]
    DvarLimits mincp; // [esp+8h] [ebp-10h]
    DvarLimits mincq; // [esp+8h] [ebp-10h]
    DvarLimits mincr; // [esp+8h] [ebp-10h]
    DvarLimits mincs; // [esp+8h] [ebp-10h]
    DvarLimits minct; // [esp+8h] [ebp-10h]
    DvarLimits mincu; // [esp+8h] [ebp-10h]
    DvarLimits mincv; // [esp+8h] [ebp-10h]
    DvarLimits mincw; // [esp+8h] [ebp-10h]
    DvarLimits mincx; // [esp+8h] [ebp-10h]
    DvarLimits mincy; // [esp+8h] [ebp-10h]
    DvarLimits mincz; // [esp+8h] [ebp-10h]
    DvarLimits minda; // [esp+8h] [ebp-10h]
    DvarLimits mindb; // [esp+8h] [ebp-10h]

    cg_drawGun = Dvar_RegisterBool("cg_drawGun", 1, DVAR_CHEAT, "Draw the view model");
    cg_cursorHints = Dvar_RegisterInt(
        "cg_cursorHints",
        4,
        (DvarLimits)0x400000000LL,
        DVAR_ARCHIVE,
        "Draw cursor hints where:\n"
        " 0: no hints\n"
        "\t1:\tsin size pulse\n"
        "\t2:\tone way size pulse\n"
        "\t3:\talpha pulse\n"
        "\t4:\tstatic image");
    cg_weaponHintsCoD1Style = Dvar_RegisterBool(
        "cg_weaponHintsCoD1Style",
        1,
        DVAR_SAVED,
        "Draw weapon hints in CoD1 style: with the weapon name, and with the icon below");
    cg_hintFadeTime = Dvar_RegisterInt(
        "cg_hintFadeTime",
        100,
        (DvarLimits)0x7FFFFFFF00000000LL,
        DVAR_ARCHIVE,
        "Time in milliseconds for the cursor hint to fade");
    min.value.max = DB_IsIW3CampaignSession() ? 160.0f : 120.0f;
    min.value.min = DB_IsIW3CampaignSession() ? 1.0f : 65.0f;
    cg_fov = Dvar_RegisterFloat("cg_fov", 65.0f, min, DVAR_ARCHIVE, "The field of view angle in degrees");
    mina.value.max = 2.0f;
    mina.value.min = 0.2f;
    cg_fovScale = Dvar_RegisterFloat("cg_fovScale", 1.0f, mina, DVAR_CHEAT, "Scale applied to the field of view");
    minb.value.max = 160.0f;
    minb.value.min = 1.0f;
    cg_fovMin = Dvar_RegisterFloat("cg_fovMin", 10.0f, minb, DVAR_CHEAT, "The minimum possible field of view");
    cg_draw2D = Dvar_RegisterBool("cg_draw2D", 1, DVAR_CHEAT, "Draw 2D screen elements");
    hud_drawhud = Dvar_RegisterBool("hud_drawhud", 1, DVAR_NOFLAG,
        "Draw the script-controlled HUD layer");
    cg_drawHealth = Dvar_RegisterBool("cg_drawHealth", 0, DVAR_CHEAT, "Draw health bar");
    cg_drawBreathHint = Dvar_RegisterBool("cg_drawBreathHint", 1, DVAR_ARCHIVE, "Draw a 'hold breath to steady' hint");
    cg_drawMantleHint = Dvar_RegisterBool("cg_drawMantleHint", 1, DVAR_ARCHIVE, "Draw a 'press key to mantle' hint");
    cg_drawFPS = Dvar_RegisterEnum("cg_drawFPS", cg_drawFpsNames, 1, DVAR_ARCHIVE, "Draw frames per second");
    cg_drawFPSLabels = Dvar_RegisterBool("cg_drawFPSLabels", 1, DVAR_ARCHIVE, "Draw FPS Info Labels");
    minc.value.max = 640.0f;
    minc.value.min = -200.0f;
    cg_debugInfoCornerOffset = Dvar_RegisterVec2(
        "cg_debugInfoCornerOffset",
        5.0f,
        -5.0f,
        minc,
        DVAR_ARCHIVE,
        "Offset from top-right corner, for cg_drawFPS, etc");
    cg_drawVersion = Dvar_RegisterBool("cg_drawVersion", 1, DVAR_NOFLAG, "Draw the game version");
    mind.value.max = 512.0f;
    mind.value.min = 0.0f;
    cg_drawVersionX = Dvar_RegisterFloat("cg_drawVersionX", 50.0f, mind, DVAR_NOFLAG, "X offset for the version string");
    mine.value.max = 512.0f;
    mine.value.min = 0.0f;
    cg_drawVersionY = Dvar_RegisterFloat("cg_drawVersionY", 18.0f, mine, DVAR_NOFLAG, "Y offset for the version string");
    snd_drawInfo = Dvar_RegisterEnum("snd_drawInfo", snd_drawInfoStrings, 0, DVAR_NOFLAG, "Draw debugging information for sounds");
    cg_drawScriptUsage = Dvar_RegisterBool("cg_drawScriptUsage", 0, DVAR_NOFLAG, "Draw debugging information for scripts");
    cg_drawMaterial = Dvar_RegisterEnum(
        "cg_drawMaterial",
        cg_drawMaterialNames,
        0,
        DVAR_CHEAT,
        "Draw debugging information for materials");
    cg_drawSnapshot = Dvar_RegisterBool("cg_drawSnapshot", 0, DVAR_ARCHIVE, "Draw debugging information for snapshots");
    cg_drawCrosshair = Dvar_RegisterBool("cg_drawCrosshair", 1, DVAR_CHEAT | DVAR_ARCHIVE, "Turn on weapon crosshair");
    cg_drawTurretCrosshair = Dvar_RegisterBool("cg_drawTurretCrosshair", 1, DVAR_ARCHIVE, "Draw a cross hair when using a turret");
    cg_drawCrosshairNames = Dvar_RegisterBool(
        "cg_drawCrosshairNames",
        1,
        DVAR_CHEAT | DVAR_ARCHIVE,
        "Draw the name of an enemy under the crosshair");
    nameAboveHead = Dvar_RegisterInt(
        "nameAboveHead", 1, 0, 2, DVAR_ARCHIVE,
        "Campaign friendly NPC name presentation: 0 hidden, 1 vanilla HUD, 2 above head");
    friendlyNameFontObjective = Dvar_RegisterBool(
        "friendlyNameFontObjective", 1, DVAR_NOFLAG,
        "Use the objective font for campaign friendly names");
    friendlyNameFontSize = Dvar_RegisterFloat(
        "friendlyNameFontSize", 0.30000001f, 0.0099999998f, 100.0f, DVAR_NOFLAG,
        "Font size of popup friendly names");
    friendlyNameFontColor = Dvar_RegisterVec4(
        "friendlyNameFontColor", 0.9f, 1.0f, 0.9f, 0.7f, 0.0f, 1.0f, DVAR_NOFLAG,
        "Campaign friendly name color");
    friendlyNameFontGlowColor = Dvar_RegisterVec4(
        "friendlyNameFontGlowColor", 0.0f, 0.3f, 0.0f, 1.0f, 0.0f, 1.0f, DVAR_NOFLAG,
        "Campaign friendly name glow color");
    cg_drawCrosshairNamesPosX = Dvar_RegisterInt(
        "cg_drawCrosshairNamesPosX",
        300,
        (DvarLimits)0x28000000000LL,
        DVAR_NOFLAG,
        "Virtual screen space position of the crosshair name");
    cg_drawCrosshairNamesPosY = Dvar_RegisterInt(
        "cg_drawCrosshairNamesPosY",
        180,
        (DvarLimits)0x1E000000000LL,
        DVAR_NOFLAG,
        "Virtual screen space position of the crosshair name");
    cg_drawShellshock = Dvar_RegisterBool("cg_drawShellshock", 1, DVAR_CHEAT, "Draw shellshock & flashbang screen effects.");
    cg_drawSpectatorMessages = Dvar_RegisterBool(
        "cg_drawSpectatorMessages",
        1,
        DVAR_NOFLAG,
        "Enables drawing of spectator HUD messages.");
    cg_hudStanceFlash = Dvar_RegisterColor(
        "cg_hudStanceFlash",
        1.0f,
        1.0f,
        1.0f,
        1.0f,
        DVAR_NOFLAG,
        "The background color of the flash when the stance changes");
    cg_hudStanceHintPrints = Dvar_RegisterBool(
        "cg_hudStanceHintPrints",
        0,
        DVAR_ARCHIVE,
        "Draw helpful text to say how to change stances");
    minf.value.max = 512.0f;
    minf.value.min = 0.0f;
    cg_hudDamageIconWidth = Dvar_RegisterFloat("cg_hudDamageIconWidth", 128.0f, minf, DVAR_ARCHIVE, "The width of the damage icon");
    ming.value.max = 512.0f;
    ming.value.min = 0.0f;
    cg_hudDamageIconHeight = Dvar_RegisterFloat("cg_hudDamageIconHeight", 64.0f, ming, DVAR_ARCHIVE, "The height of the damage icon");
    minh.value.max = 512.0f;
    minh.value.min = 0.0f;
    cg_hudDamageIconOffset = Dvar_RegisterFloat(
        "cg_hudDamageIconOffset",
        128.0f,
        minh,
        DVAR_ARCHIVE,
        "The offset from the center of the damage icon");
    cg_hudDamageIconTime = Dvar_RegisterInt(
        "cg_hudDamageIconTime",
        2000,
        (DvarLimits)0x7FFFFFFF00000000LL,
        DVAR_ARCHIVE,
        "The amount of time for the damage icon to stay on screen after damage is taken");
    cg_hudDamageIconInScope = Dvar_RegisterBool(
        "cg_hudDamageIconInScope",
        0,
        DVAR_ARCHIVE,
        "Draw damage icons when aiming down the sight of a scoped weapon");
    mini.value.max = 1000.0f;
    mini.value.min = 0.0f;
    cg_hudGrenadeIconMaxRangeFrag = Dvar_RegisterFloat(
        "cg_hudGrenadeIconMaxRangeFrag",
        250.0f,
        mini,
        DVAR_CHEAT | DVAR_SAVED,
        "The minimum distance that a grenade has to be from a player in order to be shown on "
        "the grenade indicator");
    minj.value.max = 2000.0f;
    minj.value.min = 0.0f;
    cg_hudGrenadeIconMaxRangeFlash = Dvar_RegisterFloat(
        "cg_hudGrenadeIconMaxRangeFlash",
        500.0f,
        minj,
        DVAR_CHEAT | DVAR_SAVED,
        "The minimum distance that a flashbang has to be from a player in order to be shown "
        "on the grenade indicator");
    mink.value.max = 1000.0f;
    mink.value.min = 0.0f;
    cg_hudGrenadeIconMaxHeight = Dvar_RegisterFloat(
        "cg_hudGrenadeIconMaxHeight",
        104.0f,
        mink,
        DVAR_ARCHIVE,
        "The minimum height difference between a player and a grenade for the grenade to be show"
        "n on the grenade indicator");
    cg_hudGrenadeIconInScope = Dvar_RegisterBool(
        "cg_hudGrenadeIconInScope",
        0,
        DVAR_ARCHIVE,
        "Show the grenade indicator when aiming down the sight of a scoped weapon");
    minl.value.max = 512.0f;
    minl.value.min = 0.0f;
    cg_hudGrenadeIconOffset = Dvar_RegisterFloat(
        "cg_hudGrenadeIconOffset",
        50.0f,
        minl,
        DVAR_ARCHIVE,
        "The offset from the center of the screen for a grenade icon");
    minm.value.max = 512.0f;
    minm.value.min = 0.0f;
    cg_hudGrenadeIconHeight = Dvar_RegisterFloat(
        "cg_hudGrenadeIconHeight",
        25.0,
        minm,
        DVAR_ARCHIVE,
        "The height of the grenade indicator icon");
    minn.value.max = 512.0f;
    minn.value.min = 0.0f;
    cg_hudGrenadeIconWidth = Dvar_RegisterFloat(
        "cg_hudGrenadeIconWidth",
        25.0f,
        minn,
        DVAR_ARCHIVE,
        "The width of the grenade indicator icon");
    cg_hudGrenadeIconEnabledFlash = Dvar_RegisterBool(
        "cg_hudGrenadeIconEnabledFlash",
        0,
        DVAR_ARCHIVE,
        "Show the grenade indicator for flash grenades");
    mino.value.max = 512.0f;
    mino.value.min = 0.0f;
    cg_hudGrenadePointerHeight = Dvar_RegisterFloat(
        "cg_hudGrenadePointerHeight",
        12.0f,
        mino,
        DVAR_ARCHIVE,
        "The height of the grenade indicator pointer");
    minp.value.max = 512.0f;
    minp.value.min = 0.0f;
    cg_hudGrenadePointerWidth = Dvar_RegisterFloat(
        "cg_hudGrenadePointerWidth",
        25.0f,
        minp,
        DVAR_ARCHIVE,
        "The width of the grenade indicator pointer");
    minq.value.max = 512.0f;
    minq.value.min = 0.0f;
    cg_hudGrenadePointerPivot = Dvar_RegisterVec2(
        "cg_hudGrenadePointerPivot",
        12.0f,
        27.0f,
        minq,
        DVAR_ARCHIVE,
        "The pivot point of th grenade indicator pointer");
    minr.value.max = 50.0f;
    minr.value.min = 0.1f;
    cg_hudGrenadePointerPulseFreq = Dvar_RegisterFloat(
        "cg_hudGrenadePointerPulseFreq",
        1.7f,
        minr,
        DVAR_NOFLAG,
        "The number of times per second that the grenade indicator flashes in Hertz");
    mins.value.max = 3.0f;
    mins.value.min = 0.0f;
    cg_hudGrenadePointerPulseMax = Dvar_RegisterFloat(
        "cg_hudGrenadePointerPulseMax",
        1.85f,
        mins,
        DVAR_NOFLAG,
        "The maximum alpha of the grenade indicator pulse. Values higher than 1 will cause the"
        " indicator to remain at full brightness for longer");
    mint.value.max = 1.0f;
    mint.value.min = -3.0f;
    cg_hudGrenadePointerPulseMin = Dvar_RegisterFloat(
        "cg_hudGrenadePointerPulseMin",
        0.30000001f,
        mint,
        DVAR_NOFLAG,
        "The minimum alpha of the grenade indicator pulse. Values lower than 0 will cause the "
        "indicator to remain at full transparency for longer");
    minu.value.max = 640.0f;
    minu.value.min = 0.0f;
    cg_hudChatPosition = Dvar_RegisterVec2("cg_hudChatPosition", 5.0f, 204.0f, minu, DVAR_ARCHIVE, "Position of the HUD chat box");
    minv.value.max = 640.0f;
    minv.value.min = 0.0f;
    cg_hudChatIntermissionPosition = Dvar_RegisterVec2(
        "cg_hudChatIntermissionPosition",
        5.0f,
        110.0f,
        minv,
        DVAR_ARCHIVE,
        "Position of the HUD chat box during intermission");
    minw.value.max = 640.0f;
    minw.value.min = 0.0f;
    cg_hudSayPosition = Dvar_RegisterVec2("cg_hudSayPosition", 5.0f, 180.0f, minw, DVAR_ARCHIVE, "Position of the HUD say box");
    minx.value.max = 640.0f;
    minx.value.min = 0.0f;
    cg_hudVotePosition = Dvar_RegisterVec2("cg_hudVotePosition", 5.0f, 220.0f, minx, DVAR_ARCHIVE, "Position of the HUD vote box");
    cg_drawLagometer = Dvar_RegisterBool("cg_drawLagometer", 0, DVAR_ARCHIVE, "Enable the 'lagometer'");
    miny.value.max = 10000.0f;
    miny.value.min = -10000.0f;
    cg_hudProneY = Dvar_RegisterFloat(
        "cg_hudProneY",
        -160.0f,
        miny,
        DVAR_ARCHIVE,
        "Virtual screen y coordinate of the prone blocked message");
    minz.value.max = 1.0f;
    minz.value.min = 0.001f;
    cg_mapLocationSelectionCursorSpeed = Dvar_RegisterFloat(
        "cg_mapLocationSelectionCursorSpeed",
        0.60000002f,
        minz,
        DVAR_ARCHIVE,
        "Speed of the cursor when selecting a location on the map");
    cg_packetAnalysisClient = Dvar_RegisterInt(
        "cg_packetAnalysisClient",
        0,
        (DvarLimits)0x40FFFFFFFFLL,
        DVAR_NOFLAG,
        "The client num to get the packet analysis done");
    minba.value.max = 1.0f;
    minba.value.min = 0.0f;
    cg_packetAnalysisTextScale = Dvar_RegisterFloat(
        "cg_packetAnalysisTextScale",
        0.2f,
        minba,
        DVAR_NOFLAG,
        "The text scale of the packet analysis debug prints");
    minbb.value.max = 1.0f;
    minbb.value.min = 0.0f;
    cg_packetAnalysisEntTextScale = Dvar_RegisterFloat(
        "cg_packetAnalysisEntTextScale",
        0.23f,
        minbb,
        DVAR_NOFLAG,
        "The text scale of the packet analysis entity debug prints");
    cg_packetAnalysisTextY = Dvar_RegisterInt(
        "cg_packetAnalysisTextY",
        15,
        (DvarLimits)0x400FFFFFFF6LL,
        DVAR_NOFLAG,
        "The y coordinate of the packet analysis debug prints");
    cg_packetAnalysisEntTextY = Dvar_RegisterInt(
        "cg_packetAnalysisEntTextY",
        -5,
        (DvarLimits)0x400FFFFFFF6LL,
        DVAR_NOFLAG,
        "The y coordinate of the packet analysis entity debug prints");
    cg_weaponCycleDelay = Dvar_RegisterInt(
        "cg_weaponCycleDelay",
        0,
        (DvarLimits)0x7FFFFFFF00000000LL,
        DVAR_ARCHIVE,
        "The delay after cycling to a new weapon to prevent holding down the cycle weapon button from cycling too fast");
    minbc.value.max = 1.0f;
    minbc.value.min = 0.0f;
    cg_crosshairAlpha = Dvar_RegisterFloat("cg_crosshairAlpha", 1.0f, minbc, DVAR_CHEAT | DVAR_ARCHIVE, "The alpha value of the crosshair");
    minbd.value.max = 1.0f;
    minbd.value.min = 0.0f;
    cg_crosshairAlphaMin = Dvar_RegisterFloat(
        "cg_crosshairAlphaMin",
        0.5f,
        minbd,
        DVAR_CHEAT | DVAR_ARCHIVE,
        "The minimum alpha value of the crosshair when it fades in");
    cg_crosshairDynamic = Dvar_RegisterBool("cg_crosshairDynamic", 0, DVAR_CHEAT | DVAR_ARCHIVE, "Crosshair is Dynamic");
    cg_crosshairEnemyColor = Dvar_RegisterBool(
        "cg_crosshairEnemyColor",
        1,
        DVAR_CHEAT | DVAR_ARCHIVE,
        "The crosshair color when over an enemy");
    cg_brass = Dvar_RegisterBool("cg_brass", 1, 1u, "Weapons eject brass");
    minbe.value.max = FLT_MAX;
    minbe.value.min = -FLT_MAX;
    cg_gun_x = Dvar_RegisterFloat("cg_gun_x", 0.0, minbe, DVAR_CHEAT, "x position of the viewmodel");
    minbf.value.max = FLT_MAX;
    minbf.value.min = -FLT_MAX;
    cg_gun_y = Dvar_RegisterFloat("cg_gun_y", 0.0, minbf, DVAR_CHEAT, "y position of the viewmodel");
    minbg.value.max = FLT_MAX;
    minbg.value.min = -FLT_MAX;
    cg_gun_z = Dvar_RegisterFloat("cg_gun_z", 0.0, minbg, DVAR_CHEAT, "z position of the viewmodel");
    minbh.value.max = FLT_MAX;
    minbh.value.min = -FLT_MAX;
    cg_gun_move_f = Dvar_RegisterFloat(
        "cg_gun_move_f",
        0.0f,
        minbh,
        DVAR_CHEAT,
        "Weapon movement forward due to player movement");
    minbi.value.max = FLT_MAX;
    minbi.value.min = -FLT_MAX;
    cg_gun_move_r = Dvar_RegisterFloat("cg_gun_move_r", 0.0f, minbi, DVAR_CHEAT, "Weapon movement right due to player movement");
    minbj.value.max = FLT_MAX;
    minbj.value.min = -FLT_MAX;
    cg_gun_move_u = Dvar_RegisterFloat("cg_gun_move_u", 0.0f, minbj, DVAR_CHEAT, "Weapon movement up due to player movement");
    minbk.value.max = FLT_MAX;
    minbk.value.min = -FLT_MAX;
    cg_gun_ofs_f = Dvar_RegisterFloat("cg_gun_ofs_f", 0.0f, minbk, DVAR_CHEAT, "Forward weapon offset when prone/ducked");
    minbl.value.max = FLT_MAX;
    minbl.value.min = -FLT_MAX;
    cg_gun_ofs_r = Dvar_RegisterFloat("cg_gun_ofs_r", 0.0f, minbl, DVAR_CHEAT, "Right weapon offset when prone/ducked");
    minbm.value.max = FLT_MAX;
    minbm.value.min = -FLT_MAX;
    cg_gun_ofs_u = Dvar_RegisterFloat("cg_gun_ofs_u", 0.0f, minbm, DVAR_CHEAT, "Up weapon offset when prone/ducked");
    minbn.value.max = FLT_MAX;
    minbn.value.min = -FLT_MAX;
    cg_gun_move_rate = Dvar_RegisterFloat("cg_gun_move_rate", 0.0f, minbn, DVAR_CHEAT, "The base weapon movement rate");
    minbo.value.max = FLT_MAX;
    minbo.value.min = -FLT_MAX;
    cg_gun_move_minspeed = Dvar_RegisterFloat(
        "cg_gun_move_minspeed",
        0.0f,
        minbo,
        DVAR_CHEAT,
        "The minimum weapon movement rate");
    minbp.value.max = FLT_MAX;
    minbp.value.min = 0.0f;
    cg_centertime = Dvar_RegisterFloat(
        "cg_centertime",
        5.0f,
        minbp,
        DVAR_CHEAT,
        "The time for a center printed message to fade");
    cg_debugPosition = Dvar_RegisterBool("cg_debugposition", 0, DVAR_CHEAT, "Output position debugging information");
    cg_debugEvents = Dvar_RegisterBool("cg_debugevents", 0, DVAR_CHEAT, "Output event debug information");
    minbq.value.max = FLT_MAX;
    minbq.value.min = 0.0f;
    cg_errorDecay = Dvar_RegisterFloat("cg_errordecay", 100.0f, minbq, DVAR_NOFLAG, "Decay for predicted error");
    cg_nopredict = Dvar_RegisterBool("cg_nopredict", 0, DVAR_NOFLAG, "Don't do client side prediction");
    cg_showmiss = Dvar_RegisterInt("cg_showmiss", 0, (DvarLimits)0x200000000LL, DVAR_NOFLAG, "Show prediction errors");
    cg_footsteps = Dvar_RegisterBool("cg_footsteps", 1, DVAR_CHEAT, "Play footstep sounds");
    minbr.value.max = 1.0f;
    minbr.value.min = 0.0f;
    cg_firstPersonTracerChance = Dvar_RegisterFloat(
        "cg_firstPersonTracerChance",
        0.5f,
        minbr,
        DVAR_CHEAT,
        "The probability that a bullet is a tracer round for your bullets");
    cg_laserForceOn = Dvar_RegisterBool(
        "cg_laserForceOn",
        0,
        DVAR_CHEAT,
        "Force laser sights on in all possible places (for debug purposes).");
    minbs.value.max = FLT_MAX;
    minbs.value.min = 1.0f;
    cg_laserRange = Dvar_RegisterFloat("cg_laserRange", 1500.0f, minbs, DVAR_CHEAT, "The maximum range of a laser beam");
    minbt.value.max = FLT_MAX;
    minbt.value.min = 1.0f;
    cg_laserRangePlayer = Dvar_RegisterFloat(
        "cg_laserRangePlayer",
        1500.0f,
        minbt,
        DVAR_CHEAT,
        "The maximum range of the player's laser beam");
    minbu.value.max = FLT_MAX;
    minbu.value.min = 0.001f;
    cg_laserRadius = Dvar_RegisterFloat("cg_laserRadius", 0.80000001f, minbu, DVAR_CHEAT, "The size (radius) of a laser beam");
    cg_laserLight = Dvar_RegisterBool(
        "cg_laserLight",
        1,
        DVAR_ARCHIVE,
        "Whether to draw the light emitted from a laser (not the laser itself)");
    minbv.value.max = FLT_MAX;
    minbv.value.min = -FLT_MAX;
    cg_laserLightBodyTweak = Dvar_RegisterFloat(
        "cg_laserLightBodyTweak",
        15.0f,
        minbv,
        DVAR_CHEAT,
        "Amount to add to length of beam for light when laser hits a body (for hitboxes).");
    minbw.value.max = FLT_MAX;
    minbw.value.min = 0.001f;
    cg_laserLightRadius = Dvar_RegisterFloat(
        "cg_laserLightRadius",
        3.0f,
        minbw,
        DVAR_CHEAT,
        "The radius of the light at the far end of a laser beam");
    minbx.value.max = FLT_MAX;
    minbx.value.min = -FLT_MAX;
    cg_laserLightBeginOffset = Dvar_RegisterFloat(
        "cg_laserLightBeginOffset",
        13.0f,
        minbx,
        DVAR_CHEAT,
        "How far from the true beginning of the beam the light at the beginning is.");
    minby.value.max = FLT_MAX;
    minby.value.min = -FLT_MAX;
    cg_laserLightEndOffset = Dvar_RegisterFloat(
        "cg_laserLightEndOffset",
        -3.0f,
        minby,
        DVAR_CHEAT,
        "How far from the true end of the beam the light at the end is.");
    minbz.value.max = FLT_MAX;
    minbz.value.min = -FLT_MAX;
    cg_laserEndOffset = Dvar_RegisterFloat(
        "cg_laserEndOffset",
        0.5f,
        minbz,
        DVAR_CHEAT,
        "How far from the point of collision the end of the beam is.");
    minca.value.max = FLT_MAX;
    minca.value.min = 0.0f;
    cg_laserFlarePct = Dvar_RegisterFloat(
        "cg_laserFlarePct",
        0.2f,
        minca,
        DVAR_CHEAT,
        "Percentage laser widens over distance from viewer.");
    cg_marks_ents_player_only = Dvar_RegisterBool(
        "cg_marks_ents_player_only",
        0,
        DVAR_ARCHIVE,
        "Marks on entities from players' bullets only.");
    mincb.value.max = 1.0f;
    mincb.value.min = 0.0f;
    cg_tracerChance = Dvar_RegisterFloat(
        "cg_tracerchance",
        0.2f,
        mincb,
        DVAR_CHEAT,
        "The probability that a bullet is a tracer round");
    mincc.value.max = FLT_MAX;
    mincc.value.min = 0.0f;
    cg_tracerWidth = Dvar_RegisterFloat("cg_tracerwidth", 4.0, mincc, DVAR_CHEAT, "The width of the tracer round");
    mincd.value.max = FLT_MAX;
    mincd.value.min = 0.0f;
    cg_tracerSpeed = Dvar_RegisterFloat(
        "cg_tracerSpeed",
        7500.0f,
        mincd,
        DVAR_CHEAT,
        "The speed of a tracer round in units per second");
    mince.value.max = FLT_MAX;
    mince.value.min = 0.0f;
    cg_tracerLength = Dvar_RegisterFloat("cg_tracerlength", 160.0, mince, DVAR_CHEAT, "The length of a tracer round");
    mincf.value.max = FLT_MAX;
    mincf.value.min = 1.0f;
    cg_tracerScale = Dvar_RegisterFloat(
        "cg_tracerScale",
        1.0f,
        mincf,
        DVAR_CHEAT,
        "Scale the tracer at a distance, so it's still visible");
    mincg.value.max = FLT_MAX;
    mincg.value.min = 0.0f;
    cg_tracerScaleMinDist = Dvar_RegisterFloat(
        "cg_tracerScaleMinDist",
        5000.0f,
        mincg,
        DVAR_CHEAT,
        "The minimum distance to scale a tracer");
    minch.value.max = FLT_MAX;
    minch.value.min = 0.0f;
    cg_tracerScaleDistRange = Dvar_RegisterFloat(
        "cg_tracerScaleDistRange",
        25000.0f,
        minch,
        DVAR_CHEAT,
        "The range at which a tracer is scaled to its maximum amount");
    minci.value.max = FLT_MAX;
    minci.value.min = 0.0f;
    cg_tracerScrewDist = Dvar_RegisterFloat(
        "cg_tracerScrewDist",
        100.0f,
        minci,
        DVAR_CHEAT,
        "The length a tracer goes as it completes a full corkscrew revolution");
    mincj.value.max = FLT_MAX;
    mincj.value.min = 0.0f;
    cg_tracerScrewRadius = Dvar_RegisterFloat(
        "cg_tracerScrewRadius",
        0.5f,
        mincj,
        DVAR_CHEAT,
        "The radius of a tracer's corkscrew motion");
    minck.value.max = 1024.0f;
    minck.value.min = 0.0f;
    cg_thirdPersonRange = Dvar_RegisterFloat(
        "cg_thirdPersonRange",
        120.0f,
        minck,
        DVAR_CHEAT,
        "The range of the camera from the player in third person view");
    mincl.value.max = 360.0f;
    mincl.value.min = -180.0f;
    cg_thirdPersonAngle = Dvar_RegisterFloat(
        "cg_thirdPersonAngle",
        0.0f,
        mincl,
        DVAR_CHEAT,
        "The angle of the camera from the player in third person view");
    cg_thirdPerson = Dvar_RegisterBool("cg_thirdPerson", 0, DVAR_CHEAT, "Use third person view");
    camera_thirdPerson = Dvar_RegisterBool("camera_thirdPerson", 0, DVAR_ARCHIVE, "Use third person view globally");
    camera_thirdPersonOffset = Dvar_RegisterVec3(
        "camera_thirdPersonOffset", -120.0f, 0.0f, 14.0f, -FLT_MAX, FLT_MAX, DVAR_ARCHIVE,
        "The offset of the camera from the player in global third person view");
    camera_thirdPersonOffsetAds = Dvar_RegisterVec3(
        "camera_thirdPersonOffsetAds", -60.0f, -20.0f, 4.0f, -FLT_MAX, FLT_MAX, DVAR_ARCHIVE,
        "The ADS offset of the camera from the player in global third person view");
    camera_thirdPersonOffsetTurretAds = Dvar_RegisterVec3(
        "camera_thirdPersonOffsetTurretAds", -80.0f, 0.0f, 14.0f, -FLT_MAX, FLT_MAX, DVAR_ARCHIVE,
        "The ADS offset of the camera from the player when on a turret in global third person view");
    camera_thirdPersonFovScale = Dvar_RegisterFloat(
        "camera_thirdPersonFovScale", 0.9f, 0.2f, 2.0f, DVAR_ARCHIVE,
        "Scale applied to the field of view when in global third person view");
    camera_thirdPersonAdsTransScale = Dvar_RegisterFloat(
        "camera_thirdPersonAdsTransScale", 2.0f, 0.1f, 10.0f, DVAR_ARCHIVE,
        "Scale applied to ADS transition time when in third person mode");
    camera_thirdPersonCrosshairOffset = Dvar_RegisterFloat(
        "camera_thirdPersonCrosshairOffset", 0.35f, -1.0f, 1.0f, DVAR_ARCHIVE,
        "Amount to vertically offset the crosshair from the center when in third person mode");
    cg_drawThirdPersonAimTrace = Dvar_RegisterBool(
        "cg_drawThirdPersonAimTrace", false, DVAR_ARCHIVE,
        "Draw the experimental third-person aim trace indicator");
    iw3_campaign_thirdPerson = Dvar_RegisterBool(
        "iw3_campaign_thirdPerson", 0, DVAR_ARCHIVE,
        "Use the native third-person camera in the unified CoD4 campaign runtime");
    cg_chatTime = Dvar_RegisterInt(
        "cg_chatTime",
        12000,
        (DvarLimits)0xEA6000000000LL,
        DVAR_ARCHIVE,
        "The amount of time that a chat message is visible");
    cg_chatHeight = Dvar_RegisterInt(
        "cg_chatHeight",
        8,
        (DvarLimits)0x800000000LL,
        DVAR_ARCHIVE,
        "The font height of a chat message");
    cg_predictItems = Dvar_RegisterBool("cg_predictItems", 1, DVAR_ARCHIVE | DVAR_USERINFO, "Turn on client side prediction for item pickup");
    cg_teamChatsOnly = Dvar_RegisterBool("cg_teamChatsOnly", 0, DVAR_ARCHIVE, "Allow chatting only on the same team");
    cg_paused = Dvar_RegisterInt("cl_paused", 0, (DvarLimits)0x200000000LL, DVAR_ROM, "Pause the game");
    cg_drawpaused = Dvar_RegisterBool("cg_drawpaused", 1, DVAR_NOFLAG, "Draw paused screen");
    cg_synchronousClients = Dvar_RegisterBool(
        "g_synchronousClients",
        0,
        DVAR_SYSTEMINFO,
        "Client is synchronized to the server - allows smooth demos");
    cg_debug_overlay_viewport = Dvar_RegisterBool(
        "cg_debug_overlay_viewport",
        0,
        DVAR_CHEAT,
        "Remove the sniper overlay so you can check that the scissor window is correct.");
    cg_fs_debug = Dvar_RegisterInt(
        "fs_debug",
        0,
        (DvarLimits)0x200000000LL,
        DVAR_NOFLAG,
        "Output debugging information for the file system");
    cg_dumpAnims = Dvar_RegisterInt(
        "cg_dumpAnims",
        -1,
        (DvarLimits)0x3FFFFFFFFFFLL,
        DVAR_CHEAT,
        "Output animation info for the given entity id");
    cg_developer = Dvar_RegisterInt("developer", 0, (DvarLimits)0x200000000LL, DVAR_NOFLAG, "Enable development options");
    cg_minicon = Dvar_RegisterBool("con_minicon", 0, DVAR_ARCHIVE, "Display the mini console on screen");
    cg_subtitles = Dvar_RegisterBool("cg_subtitles", 1, DVAR_ARCHIVE, "Show subtitles");
    mincm.value.max = FLT_MAX;
    mincm.value.min = 0.0f;
    cg_subtitleMinTime = Dvar_RegisterFloat(
        "cg_subtitleMinTime",
        3.0f,
        mincm,
        DVAR_ARCHIVE,
        "The minimum time that the subtitles are displayed on screen in seconds");
    cg_subtitleWidthStandard = Dvar_RegisterInt(
        "cg_subtitleWidthStandard",
        520,
        (DvarLimits)0x68000000082LL,
        DVAR_ARCHIVE,
        "The width of the subtitles in non wide-screen");
    cg_subtitleWidthWidescreen = Dvar_RegisterInt(
        "cg_subtitleWidthWidescreen",
        520,
        (DvarLimits)0x68000000082LL,
        DVAR_ARCHIVE,
        "The width of the subtitles in wide-screen ");
    cg_gameMessageWidth = Dvar_RegisterInt(
        "cg_gameMessageWidth",
        455,
        (DvarLimits)0x68000000082LL,
        DVAR_ARCHIVE,
        "The maximum character width of the game messages");
    cg_gameBoldMessageWidth = Dvar_RegisterInt(
        "cg_gameBoldMessageWidth",
        390,
        (DvarLimits)0x68000000082LL,
        DVAR_ARCHIVE,
        "The maximum character width of the bold game messages");
    cg_descriptiveText = Dvar_RegisterBool("cg_descriptiveText", 1, DVAR_ARCHIVE, "Draw descriptive spectator messages");
    mincn.value.max = 100.0f;
    mincn.value.min = 0.0f;
    cg_youInKillCamSize = Dvar_RegisterFloat(
        "cg_youInKillCamSize",
        6.0f,
        mincn,
        DVAR_ARCHIVE,
        "Size of the 'you' Icon in the kill cam");
    minco.value.max = 100.0f;
    minco.value.min = 0.0f;
    cg_scriptIconSize = Dvar_RegisterFloat("cg_scriptIconSize", 0.0f, minco, DVAR_ARCHIVE, "Size of Icons defined by script");
    mincp.value.max = 100.0f;
    mincp.value.min = 0.0f;
    cg_connectionIconSize = Dvar_RegisterFloat("cg_connectionIconSize", 0.0f, mincp, DVAR_ARCHIVE, "Size of the connection icon");
    mincq.value.max = 100.0f;
    mincq.value.min = 0.0f;
    cg_voiceIconSize = Dvar_RegisterFloat("cg_voiceIconSize", 0.0f, mincq, DVAR_ARCHIVE, "Size of the 'voice' icon");
    cg_constantSizeHeadIcons = Dvar_RegisterBool(
        "cg_constantSizeHeadIcons",
        0,
        DVAR_CHEAT,
        "Head icons are the same size regardless of distance from the player");
    mincr.value.max = 1.0f;
    mincr.value.min = 0.0f;
    cg_headIconMinScreenRadius = Dvar_RegisterFloat(
        "cg_headIconMinScreenRadius",
        0.02f,
        mincr,
        DVAR_ARCHIVE,
        "The minumum radius of a head icon on the screen");
    mincs.value.max = FLT_MAX;
    mincs.value.min = 0.0f;
    cg_overheadNamesMaxDist = Dvar_RegisterFloat(
        "cg_overheadNamesMaxDist",
        10000.0f,
        mincs,
        DVAR_CHEAT,
        "The maximum distance for showing friendly player names");
    minct.value.max = FLT_MAX;
    minct.value.min = 0.0f;
    cg_overheadNamesNearDist = Dvar_RegisterFloat(
        "cg_overheadNamesNearDist",
        256.0f,
        minct,
        DVAR_CHEAT,
        "The near distance at which names are full size");
    mincu.value.max = FLT_MAX;
    mincu.value.min = 0.0f;
    cg_overheadNamesFarDist = Dvar_RegisterFloat(
        "cg_overheadNamesFarDist",
        1024.0f,
        mincu,
        DVAR_CHEAT,
        "The far distance at which name sizes are scaled by cg_overheadNamesFarScale");
    mincv.value.max = FLT_MAX;
    mincv.value.min = 0.0f;
    cg_overheadNamesFarScale = Dvar_RegisterFloat(
        "cg_overheadNamesFarScale",
        0.60000002f,
        mincv,
        DVAR_CHEAT,
        "The amount to scale overhead name sizes at cg_overheadNamesFarDist");
    mincw.value.max = 100.0f;
    mincw.value.min = 0.0f;
    cg_overheadNamesSize = Dvar_RegisterFloat(
        "cg_overheadNamesSize",
        0.5f,
        mincw,
        DVAR_CHEAT,
        "The maximum size to show overhead names");
    mincx.value.max = 100.0f;
    mincx.value.min = 0.0f;
    cg_overheadIconSize = Dvar_RegisterFloat(
        "cg_overheadIconSize",
        0.69999999f,
        mincx,
        DVAR_CHEAT,
        "The maximum size to show overhead icons like 'rank'");
    mincy.value.max = FLT_MAX;
    mincy.value.min = 0.0f;
    cg_overheadRankSize = Dvar_RegisterFloat("cg_overheadRankSize", 0.5, mincy, DVAR_CHEAT, "The size to show rank text");
    cg_overheadNamesGlow = Dvar_RegisterColor(
        "cg_overheadNamesGlow",
        0.0f,
        0.0f,
        0.0f,
        1.0f,
        DVAR_CHEAT,
        "Glow color for overhead names");
    cg_overheadNamesFont = Dvar_RegisterInt(
        "cg_overheadNamesFont",
        2,
        (DvarLimits)0x600000000LL,
        DVAR_CHEAT,
        "Font for overhead names ( see menudefinition.h )");
    cg_drawFriendlyNames = Dvar_RegisterBool("cg_drawFriendlyNames", 1, DVAR_CHEAT, "Whether to show friendly names in game");
    cg_enemyNameFadeIn = Dvar_RegisterInt(
        "cg_enemyNameFadeIn",
        250,
        (DvarLimits)0x7FFFFFFF00000000LL,
        DVAR_CHEAT,
        "Time in milliseconds to fade in enemy names");
    cg_friendlyNameFadeIn = Dvar_RegisterInt(
        "cg_friendlyNameFadeIn",
        0,
        (DvarLimits)0x7FFFFFFF00000000LL,
        DVAR_CHEAT,
        "Time in milliseconds to fade in friendly names");
    cg_enemyNameFadeOut = Dvar_RegisterInt(
        "cg_enemyNameFadeOut",
        250,
        (DvarLimits)0x7FFFFFFF00000000LL,
        DVAR_CHEAT,
        "Time in milliseconds to fade out enemy names");
    cg_friendlyNameFadeOut = Dvar_RegisterInt(
        "cg_friendlyNameFadeOut",
        1500,
        (DvarLimits)0x7FFFFFFF00000000LL,
        DVAR_CHEAT,
        "Time in milliseconds to fade out friendly names");
    cg_drawThroughWalls = Dvar_RegisterBool(
        "cg_drawThroughWalls",
        0,
        DVAR_CHEAT,
        "Whether to draw friendly names through walls or not");
    cg_blood = Dvar_RegisterBool("cg_blood", 1, DVAR_ARCHIVE, "Show Blood");
    cg_weaponleftbone = Dvar_RegisterString("cg_weaponleftbone", "tag_weapon_left", DVAR_NOFLAG, "Left hand weapon bone name");
    cg_weaponrightbone = Dvar_RegisterString("cg_weaponrightbone", "tag_weapon_right", DVAR_NOFLAG, "Right handed weapon bone name");
    cg_invalidCmdHintDuration = Dvar_RegisterInt(
        "cg_invalidCmdHintDuration",
        1800,
        (DvarLimits)0x7FFFFFFF00000000LL,
        DVAR_ARCHIVE,
        "Duration of an invalid command hint");
    cg_invalidCmdHintBlinkInterval = Dvar_RegisterInt(
        "cg_invalidCmdHintBlinkInterval",
        600,
        (DvarLimits)0x7FFFFFFF00000001LL,
        DVAR_ARCHIVE,
        "Blink rate of an invalid command hint");
    mincz.value.max = FLT_MAX;
    mincz.value.min = 0.0f;
    cg_viewZSmoothingMin = Dvar_RegisterFloat(
        "cg_viewZSmoothingMin",
        1.0f,
        mincz,
        DVAR_ARCHIVE,
        "Threshhold for the minimum smoothing distance it must move to smooth");
    minda.value.max = FLT_MAX;
    minda.value.min = 0.0f;
    cg_viewZSmoothingMax = Dvar_RegisterFloat(
        "cg_viewZSmoothingMax",
        16.0f,
        minda,
        DVAR_ARCHIVE,
        "Threshhold for the maximum smoothing distance we'll do");
    mindb.value.max = FLT_MAX;
    mindb.value.min = 0.0f;
    cg_viewZSmoothingTime = Dvar_RegisterFloat(
        "cg_viewZSmoothingTime",
        0.1f,
        mindb,
        DVAR_ARCHIVE,
        "Amount of time to spread the smoothing over");
    overrideNVGModelWithKnife = Dvar_RegisterBool(
        "overrideNVGModelWithKnife",
        0,
        DVAR_SAVED,
        "When true, nightvision animations will attach the weapDef's knife model instead of the n"
        "ight vision goggles.");
    CG_ViewRegisterDvars();
    DynEntCl_RegisterDvars();
    CG_OffhandRegisterDvars();
    CG_CompassRegisterDvars();
    CG_AmmoCounterRegisterDvars();
    CG_RegisterVisionSetsDvars();
    CG_RegisterScoreboardDvars();
    CG_HudElemRegisterDvars();
    CG_ClientSideEffectsRegisterDvars();
    CG_VehRegisterDvars();
    g_compassShowEnemies = Dvar_RegisterBool(
        "g_compassShowEnemies",
        0,
        DVAR_SERVERINFO | DVAR_CHEAT,
        "Whether enemies are visible on the compass at all times");
    BG_RegisterDvars();
    cg_drawWVisDebug = Dvar_RegisterBool("cg_drawWVisDebug", 0, 0, "Display weapon visibility debug info");
    debugOverlay = Dvar_RegisterEnum(
        "debugOverlay",
        debugOverlayNames,
        0,
        DVAR_NOFLAG,
        "Toggles the display of various debug info.");
}

void __cdecl TRACK_cg_main()
{
    track_static_alloc_internal(cgDC, sizeof(cgDC), "cgDC", 34);
    track_static_alloc_internal(cgArrayStorage, sizeof(cgArrayStorage), "cgArray", 9);
    track_static_alloc_internal(cgsArrayStorage, sizeof(cgsArrayStorage), "cgsArray", 9);
    track_static_alloc_internal(cg_entitiesStorage, sizeof(cg_entitiesStorage), "cg_entitiesArray", 9);
    track_static_alloc_internal(cg_weaponsStorage, sizeof(cg_weaponsStorage), "cg_weaponsArray", 9);
    track_static_alloc_internal(cg_entityOriginStorage, sizeof(cg_entityOriginStorage), "cg_entityOriginArray", 9);
}

void __cdecl CG_GetDObjOrientation(int32_t localClientNum, int32_t dobjHandle, mat3x3 &axis, float *origin)
{
    centity_s *cent; // [esp+Ch] [ebp-4h]
    const cg_s *cgameGlob;

    iassert(dobjHandle >= 0 && dobjHandle < CLIENT_DOBJ_HANDLE_MAX);
    iassert(axis);
    iassert(origin);

    if (dobjHandle >= MAX_GENTITIES)
    {
        iassert(dobjHandle - MAX_GENTITIES < 128);

        cgameGlob = CG_GetLocalClientGlobals(localClientNum);

        AxisCopy((mat3x3&)cgameGlob->viewModelAxis, axis);
        origin[0] = cgameGlob->viewModelAxis[3][0];
        origin[1] = cgameGlob->viewModelAxis[3][1];
        origin[2] = cgameGlob->viewModelAxis[3][2];
    }
    else
    {
        cent = CG_GetEntity(localClientNum, dobjHandle);
        AnglesToAxis(cent->pose.angles, axis);
        origin[0] = cent->pose.origin[0];
        origin[1] = cent->pose.origin[1];
        origin[2] = cent->pose.origin[2];
    }
}

void __cdecl CG_GetSoundEntityOrientation(SndEntHandle sndEnt, float *origin_out, float (*axis_out)[3])
{
    if (sndEnt.handle < MAX_GENTITIES)
        CG_CopyEntityOrientation(0, sndEnt.handle, origin_out, axis_out);
    else
        CG_CopyClientSideSoundEntityOrientation(sndEnt.field.entIndex - MAX_GENTITIES, origin_out, axis_out);
}

void __cdecl CG_CopyEntityOrientation(int32_t localClientNum, int32_t entIndex, float *origin_out, float (*axis_out)[3])
{
    centity_s *Entity; // eax

    iassert(origin_out);
    iassert(axis_out);

    Entity = CG_GetEntity(localClientNum, entIndex);
    origin_out[0] = Entity->pose.origin[0];
    origin_out[1] = Entity->pose.origin[1];
    origin_out[2] = Entity->pose.origin[2];

    AnglesToAxis(Entity->pose.angles, axis_out);
}

const playerState_s *__cdecl CG_GetPredictedPlayerState(int32_t localClientNum)
{
    return &CG_GetLocalClientGlobals(localClientNum)->predictedPlayerState;
}

void __cdecl CG_GameMessage(int32_t localClientNum, const char *msg)
{
    CL_ConsolePrint(localClientNum, 2, msg, 0, cg_gameMessageWidth->current.integer, 0);
}

void __cdecl CG_BoldGameMessage(int32_t localClientNum, const char *msg)
{
    CL_ConsolePrint(localClientNum, 3, msg, 0, cg_gameBoldMessageWidth->current.integer, 0);
}

void __cdecl CG_RegisterSounds()
{
    cgMedia.landDmgSound = Com_FindSoundAlias("land_damage");
    CG_RegisterSurfaceTypeSounds("grenade_explode", cgMedia.grenadeExplodeSound);
    CG_RegisterSurfaceTypeSounds("rocket_explode", cgMedia.rocketExplodeSound);
    CG_RegisterSurfaceTypeSounds("bullet_small", cgMedia.bulletHitSmallSound);
    CG_RegisterSurfaceTypeSounds("bullet_large", cgMedia.bulletHitLargeSound);
    CG_RegisterSurfaceTypeSounds("bullet_ap", cgMedia.bulletHitAPSound);
    CG_RegisterSurfaceTypeSounds("bulletspray_small", cgMedia.shotgunHitSound);
    CG_RegisterSurfaceTypeSounds("bullet_small_exit", cgMedia.bulletExitSmallSound);
    CG_RegisterSurfaceTypeSounds("bullet_large_exit", cgMedia.bulletExitLargeSound);
    CG_RegisterSurfaceTypeSounds("bullet_ap_exit", cgMedia.bulletExitAPSound);
    CG_RegisterSurfaceTypeSounds("bulletspray_small_exit", cgMedia.shotgunExitSound);
    CG_RegisterSurfaceTypeSounds("step_sprint", cgMedia.stepSprintSound);
    CG_RegisterSurfaceTypeSounds("step_sprint_plr", cgMedia.stepSprintSoundPlayer);
    CG_RegisterSurfaceTypeSounds("step_run", cgMedia.stepRunSound);
    CG_RegisterSurfaceTypeSounds("step_run_plr", cgMedia.stepRunSoundPlayer);
    CG_RegisterSurfaceTypeSounds("step_walk", cgMedia.stepWalkSound);
    CG_RegisterSurfaceTypeSounds("step_walk_plr", cgMedia.stepWalkSoundPlayer);
    CG_RegisterSurfaceTypeSounds("step_prone", cgMedia.stepProneSound);
    CG_RegisterSurfaceTypeSounds("step_prone_plr", cgMedia.stepProneSoundPlayer);
    CG_RegisterSurfaceTypeSounds("land", cgMedia.landSound);
    CG_RegisterSurfaceTypeSounds("land_plr", cgMedia.landSoundPlayer);
    CG_RegisterPhysicsSounds();
    cgMedia.sprintingEquipmentSound = Com_FindSoundAlias("gear_rattle_sprint");
    cgMedia.sprintingEquipmentSoundPlayer = Com_FindSoundAlias("gear_rattle_plr_sprint");
    cgMedia.runningEquipmentSound = Com_FindSoundAlias("gear_rattle_run");
    cgMedia.runningEquipmentSoundPlayer = Com_FindSoundAlias("gear_rattle_plr_run");
    cgMedia.walkingEquipmentSound = Com_FindSoundAlias("gear_rattle_walk");
    cgMedia.walkingEquipmentSoundPlayer = Com_FindSoundAlias("gear_rattle_plr_walk");
    CG_RegisterSurfaceTypeSounds("qstep_sprint", &cgMedia.stepSprintSound[29]);
    CG_RegisterSurfaceTypeSounds("qstep_sprint_plr", &cgMedia.stepSprintSoundPlayer[29]);
    CG_RegisterSurfaceTypeSounds("qstep_run", &cgMedia.stepRunSound[29]);
    CG_RegisterSurfaceTypeSounds("qstep_run_plr", &cgMedia.stepRunSoundPlayer[29]);
    CG_RegisterSurfaceTypeSounds("qstep_walk", &cgMedia.stepWalkSound[29]);
    CG_RegisterSurfaceTypeSounds("qstep_walk_plr", &cgMedia.stepWalkSoundPlayer[29]);
    CG_RegisterSurfaceTypeSounds("qstep_prone", &cgMedia.stepProneSound[29]);
    CG_RegisterSurfaceTypeSounds("qstep_prone_plr", &cgMedia.stepProneSoundPlayer[29]);
    CG_RegisterSurfaceTypeSounds("qland", &cgMedia.landSound[29]);
    CG_RegisterSurfaceTypeSounds("qland_plr", &cgMedia.landSoundPlayer[29]);
    cgMedia.qsprintingEquipmentSound = Com_FindSoundAlias("qgear_rattle_sprint");
    cgMedia.qsprintingEquipmentSoundPlayer = Com_FindSoundAlias("qgear_rattle_plr_sprint");
    cgMedia.qrunningEquipmentSound = Com_FindSoundAlias("qgear_rattle_run");
    cgMedia.qrunningEquipmentSoundPlayer = Com_FindSoundAlias("qgear_rattle_plr_run");
    cgMedia.qwalkingEquipmentSound = Com_FindSoundAlias("qgear_rattle_walk");
    cgMedia.qwalkingEquipmentSoundPlayer = Com_FindSoundAlias("qgear_rattle_plr_walk");
    cgMedia.playerSprintGasp = Com_FindSoundAlias("sprint_gasp");
    cgMedia.foliageMovement = Com_FindSoundAlias("movement_foliage");
    cgMedia.bulletWhizby = Com_FindSoundAlias("whizby");
    cgMedia.meleeHit = Com_FindSoundAlias("melee_hit");
    cgMedia.meleeHitOther = Com_FindSoundAlias("melee_hit_other");
    cgMedia.meleeKnifeHit = Com_FindSoundAlias("melee_knife_hit_body");
    cgMedia.meleeKnifeHitOther = Com_FindSoundAlias("melee_knife_hit_other");
    cgMedia.nightVisionOn = Com_FindSoundAlias("item_nightvision_on");
    cgMedia.nightVisionOff = Com_FindSoundAlias("item_nightvision_off");
    cgMedia.playerHeartBeatSound = Com_FindSoundAlias("weap_sniper_heartbeat");
    cgMedia.playerBreathInSound = Com_FindSoundAlias("weap_sniper_breathin");
    cgMedia.playerBreathOutSound = Com_FindSoundAlias("weap_sniper_breathout");
    cgMedia.playerBreathGaspSound = Com_FindSoundAlias("weap_sniper_breathgasp");
    cgMedia.playerSwapOffhand = Com_FindSoundAlias("weap_offhand_select");
}

void __cdecl CG_RegisterSurfaceTypeSounds(const char *pszType, snd_alias_list_t **sound)
{
    snd_alias_list_t *defaultAliasList; // [esp+0h] [ebp-110h]
    char szAliasName[260]; // [esp+8h] [ebp-108h] BYREF

    iassert(pszType);

    if (*pszType)
    {
        snprintf(szAliasName, ARRAYSIZE(szAliasName), "%s_default", pszType);
        defaultAliasList = Com_FindSoundAlias(szAliasName);
        for (int i = 0; i < 29; ++i)
        {
            snprintf(szAliasName, ARRAYSIZE(szAliasName), "%s_%s", pszType, Com_SurfaceTypeToName(i));
            sound[i] = Com_FindSoundAliasNoErrors(szAliasName);
            if (!sound[i])
                sound[i] = defaultAliasList;
        }
    }
    else
    {
        Com_DPrintf(CON_CHANNEL_SOUND, "WARNING: no alias prefix defined, using default\n");
        defaultAliasList = Com_FindSoundAliasNoErrors("collision_default");
        for (int i = 0; i < 29; ++i)
            sound[i] = defaultAliasList;
    }
}

void CG_RegisterPhysicsSounds_LoadObj()
{
    char classes[50][64]; // [esp+0h] [ebp-C98h] BYREF
    PhysPreset *physPreset; // [esp+C84h] [ebp-14h]
    int32_t nclasses; // [esp+C88h] [ebp-10h] BYREF
    const char **physicsFiles; // [esp+C8Ch] [ebp-Ch]
    int32_t i; // [esp+C90h] [ebp-8h]
    int32_t physPresetCount; // [esp+C94h] [ebp-4h] BYREF

    nclasses = 0;
    physicsFiles = FS_ListFilesInLocation("physic", "", FS_LIST_PURE_ONLY, &physPresetCount, 59);
    if (physPresetCount <= 50)
    {
        for (i = 0; i < physPresetCount; ++i)
        {
            if (physicsFiles[i])
            {
                physPreset = PhysPresetPrecache(physicsFiles[i], (void *(__cdecl *)(int))Hunk_AllocPhysPresetPrecache);
                CG_AddAudioPhysicsClass(physPreset, classes, &nclasses);
            }
        }
        FS_FreeFileList(physicsFiles);
    }
    else
    {
        Com_PrintError(CON_CHANNEL_PHYS, "ERROR: exceeded 'audio class' max %d > %d\n", physPresetCount, 50);
    }
}

void CG_RegisterPhysicsSounds()
{
    if (IsFastFileLoad())
        CG_RegisterPhysicsSounds_FastFile();
    else
        CG_RegisterPhysicsSounds_LoadObj();
}

void CG_RegisterPhysicsSounds_FastFile()
{
    char classes[50][64]; // [esp+0h] [ebp-D60h] BYREF
    XAssetHeader assets[50]; // [esp+C98h] [ebp-C8h] BYREF

    int nclasses = 0;
    int physPresetCount = DB_GetAllXAssetOfType(ASSET_TYPE_PHYSPRESET, assets, 50);
    for (int i = 0; i < physPresetCount; ++i)
    {
        PhysPreset *physPreset = assets[i].physPreset;
        CG_AddAudioPhysicsClass(physPreset, classes, &nclasses);
    }
}

void __cdecl CG_AddAudioPhysicsClass(PhysPreset *physPreset, char (*classes)[64], int32_t *nclasses)
{
    iassert(physPreset);
    iassert(physPreset->sndAliasPrefix);
    iassert(nclasses);
    iassert(classes);

    for (int i = 0; i < *nclasses; ++i)
    {
        if (!I_stricmp(physPreset->sndAliasPrefix, &(*classes)[64 * i]))
        {
            physPreset->type = i;
            return;
        }
    }

    physPreset->type = *nclasses;
    CG_RegisterSurfaceTypeSounds(physPreset->sndAliasPrefix, cgMedia.physCollisionSound[physPreset->type]);
    I_strncpyz(&(*classes)[64 * *nclasses], (char *)physPreset->sndAliasPrefix, 64);
    ++*nclasses;
}

void __cdecl CG_StartAmbient(int32_t localClientNum)
{
    int32_t fadetime; // [esp+10h] [ebp-18h]
    const char *pszInfoString; // [esp+14h] [ebp-14h]
    const char *pszFadeTime; // [esp+18h] [ebp-10h]
    const char *pszVolumeScale;
    const char *aliasName; // [esp+1Ch] [ebp-Ch]
    float volumeScale;
    int32_t time; // [esp+20h] [ebp-8h]
    snd_alias_t *alias; // [esp+24h] [ebp-4h]
    const cg_s *cgameGlob;

    pszInfoString = CL_GetConfigString(localClientNum, CS_AMBIENT);
    aliasName = Info_ValueForKey(pszInfoString, "n");
    pszFadeTime = Info_ValueForKey(pszInfoString, "t");
    pszVolumeScale = Info_ValueForKey(pszInfoString, "v");
    volumeScale = *pszVolumeScale ? static_cast<float>(atof(pszVolumeScale)) : 1.0f;
    cgameGlob = CG_GetLocalClientGlobals(localClientNum);
    time = cgameGlob->time;
    fadetime = atoi(pszFadeTime) - time;
    if (fadetime < 0 || !time)
        fadetime = 0;
    if (strlen(aliasName))
    {
        alias = CL_PickSoundAlias(aliasName);
        SND_PlayAmbientAlias(localClientNum, alias, fadetime, volumeScale, SASYS_CGAME);
    }
    else
    {
        SND_StopAmbient(localClientNum, fadetime);
    }
}

int32_t __cdecl CG_PlayClientSoundAlias(int32_t localClientNum, snd_alias_list_t *aliasList)
{
    const cg_s *cgameGlob;
    cgameGlob = CG_GetLocalClientGlobals(localClientNum);

    return CG_PlaySoundAlias(localClientNum, cgameGlob->nextSnap->ps.clientNum, cgameGlob->nextSnap->ps.origin, aliasList);
}

int32_t __cdecl CG_PlayClientSoundAliasByName(int32_t localClientNum, const char *aliasname)
{
    const cg_s *cgameGlob;
    cgameGlob = CG_GetLocalClientGlobals(localClientNum);

    return CG_PlaySoundAliasByName(
        localClientNum,
        cgameGlob->nextSnap->ps.clientNum,
        cgameGlob->nextSnap->ps.origin,
        aliasname);
}

int32_t __cdecl CG_PlayEntitySoundAlias(int32_t localClientNum, int32_t entitynum, snd_alias_list_t *aliasList)
{
    centity_s *Entity; // eax

    Entity = CG_GetEntity(localClientNum, entitynum);
    return CG_PlaySoundAlias(localClientNum, entitynum, Entity->nextState.lerp.pos.trBase, aliasList);
}

void __cdecl CG_StopSoundAlias(int32_t localClientNum, int32_t entitynum, snd_alias_list_t *aliasList)
{
    if (aliasList)
    {
        if (aliasList->aliasName)
            SND_StopSoundAliasOnEnt((SndEntHandle)entitynum, aliasList->aliasName);
    }
}

void __cdecl CG_StopSoundsOnEnt(int32_t localClientNum, int32_t entitynum)
{
    SND_StopSoundsOnEnt((SndEntHandle)entitynum);
}

void __cdecl CG_StopSoundAliasByName(int32_t localClientNum, int32_t entityNum, const char *aliasName)
{
    SND_StopSoundAliasOnEnt((SndEntHandle)entityNum, aliasName);
}

void __cdecl CG_StopClientSoundAliasByName(int32_t localClientNum, const char *aliasName)
{
    CG_StopSoundAliasByName(localClientNum, CG_GetLocalClientGlobals(localClientNum)->nextSnap->ps.clientNum, aliasName);
}

void __cdecl CG_SubtitleSndLengthNotify(int32_t msec, const snd_alias_t *lengthNotifyData)
{
    if (DB_IsIW3CampaignSession()
        && Dvar_GetBool("iw3_campaignDialogueDiagnostics")
        && lengthNotifyData && lengthNotifyData->aliasName
        && lengthNotifyData->subtitle && lengthNotifyData->subtitle[0])
    {
        Com_Printf(CON_CHANNEL_CLIENT,
            "IW3 dialogue subtitle notify: alias='%s' duration=%d subtitle='%s' enabled=%d.\n",
            lengthNotifyData->aliasName, msec,
            lengthNotifyData->subtitle ? lengthNotifyData->subtitle : "<none>",
            cg_subtitles->current.enabled);
        Com_FlushLogFile(true);
    }
    CG_SubtitlePrint(msec, lengthNotifyData);
}

void __cdecl CG_ScriptNotifySndLengthNotify(int32_t msec, void *lengthNotifyData)
{
    CL_AddReliableCommand(0, va("sl %i %i", static_cast<int>(reinterpret_cast<intptr_t>(lengthNotifyData)), msec));
}

void __cdecl CG_SubtitlePrint(int32_t msec, const snd_alias_t *alias)
{
    int32_t integer; // [esp+4h] [ebp-20h]
    int32_t v3; // [esp+8h] [ebp-1Ch]

    iassert(alias);
    iassert(cg_subtitleWidthStandard);
    iassert(cg_subtitleWidthWidescreen);
    iassert(cg_subtitleMinTime);

    if (cg_subtitles->current.enabled && msec && alias->subtitle)
    {
        if (CG_GetLocalClientStaticGlobals(0)->viewAspect <= 1.333333373069763)
            integer = cg_subtitleWidthStandard->current.integer;
        else
            integer = cg_subtitleWidthWidescreen->current.integer;

        v3 = SnapFloatToInt(cg_subtitleMinTime->current.value * 1000.0f); 

        if (v3 < msec)
            CL_SubtitlePrint(0, alias->subtitle, msec, integer);
        else
            CL_SubtitlePrint(0, alias->subtitle, v3, integer);
    }
}

void __cdecl CG_AddFXSoundAlias(int32_t localClientNum, const float *origin, snd_alias_list_t *aliasList)
{
    snd_alias_t *alias; // [esp+Ch] [ebp-4h]

    alias = Com_PickSoundAliasFromList(aliasList);
    if (alias)
    {
        Snd_AssertAliasValid(alias);
        SND_AddPlayFXSoundAlias(alias, (SndEntHandle)ENTITYNUM_WORLD, origin);
    }
}

int32_t __cdecl CG_PlaySoundAlias(int32_t localClientNum, int32_t entitynum, const float *origin, snd_alias_list_t *aliasList)
{
    int32_t playbackId; // [esp+8h] [ebp-Ch]
    snd_alias_t *alias; // [esp+10h] [ebp-4h]

    if (!aliasList || !aliasList->aliasName || !CG_ShouldPlaySoundOnLocalClient())
        return -1;
    alias = Com_PickSoundAliasFromList(aliasList);
    if (!alias)
        return -1;
    playbackId = SND_PlaySoundAlias(alias, (SndEntHandle)entitynum, origin, 0, SASYS_CGAME);
    SND_AddLengthNotify(playbackId, alias, SndLengthNotify_Subtitle);
    return playbackId;
}

int32_t __cdecl CG_PlaySoundAliasByName(int32_t localClientNum, int32_t entitynum, const float *origin, const char *aliasname)
{
    int32_t playbackId; // [esp+8h] [ebp-Ch]
    snd_alias_t *alias; // [esp+10h] [ebp-4h]

    // An empty string has no sound name to resolve. Keep real named-alias
    // failures visible through the normal lookup path.
    if (!aliasname || !aliasname[0] || !CG_ShouldPlaySoundOnLocalClient())
        return -1;
    alias = CL_PickSoundAlias(aliasname);
    if (!alias)
        return -1;
    playbackId = SND_PlaySoundAlias(alias, (SndEntHandle)entitynum, origin, 0, SASYS_CGAME);
    SND_AddLengthNotify(playbackId, alias, SndLengthNotify_Subtitle);
    return playbackId;
}

int32_t __cdecl CG_PlaySoundAliasAsMasterByName(
    int32_t localClientNum,
    int32_t entitynum,
    const float *origin,
    const char *aliasname)
{
    int32_t playbackId; // [esp+8h] [ebp-Ch]
    snd_alias_t *alias; // [esp+10h] [ebp-4h]

    if (!aliasname || !CG_ShouldPlaySoundOnLocalClient())
        return -1;
    alias = CL_PickSoundAlias(aliasname);
    if (!alias)
        return -1;
    playbackId = SND_PlaySoundAliasAsMaster(alias, (SndEntHandle)entitynum, origin, 0, SASYS_CGAME);
    SND_AddLengthNotify(playbackId, alias, SndLengthNotify_Subtitle);
    return playbackId;
}

void __cdecl CG_RestartSmokeGrenades(int32_t localClientNum)
{
    float axis[3][3]; // [esp+30h] [ebp-24h] BYREF

    const cgs_t *cgs = CG_GetLocalClientStaticGlobals(localClientNum);
    const cg_s *cgameGlob = CG_GetLocalClientGlobals(localClientNum);

    if (cgs->smokeGrenadeFx)
    {
        Com_Printf(CON_CHANNEL_CLIENT, "Playing smoke grenades at time %i\n", cgameGlob->time);
        FX_KillEffectDef(localClientNum, cgs->smokeGrenadeFx);
        FX_RewindTo(localClientNum, cgameGlob->time);
        snapshot_s *nextSnap = cgameGlob->nextSnap;
        for (int i = 0; i < nextSnap->numEntities; ++i)
        {
            if ((nextSnap->entities[i].lerp.eFlags & 0x10000) != 0
                && nextSnap->entities[i].time2 >= cgameGlob->time
                && nextSnap->entities[i].lerp.u.customExplode.startTime <= cgameGlob->time)
            {
                entityState_s *es = &nextSnap->entities[i];
                iassert(es->eType == ET_GENERAL);
                int eventIndex = ((uint8_t)nextSnap->entities[i].eventSequence - 1) & 3;
                rangeassert(es->events[eventIndex], EV_GRENADE_EXPLODE, EV_CUSTOM_EXPLODE_NOMARKS);

                ByteToDir(es->eventParms[eventIndex], axis[0]);
                Vec3Basis_RightHanded(axis[0], axis[1], axis[2]);
                Com_Printf(
                    CON_CHANNEL_CLIENT,
                    "Restarting smoke grenade at time %i at ( %f, %f, %f )\n",
                    nextSnap->entities[i].lerp.u.customExplode.startTime,
                    nextSnap->entities[i].lerp.pos.trBase[0],
                    nextSnap->entities[i].lerp.pos.trBase[1],
                    nextSnap->entities[i].lerp.pos.trBase[2]);
                FX_PlayOrientedEffect(
                    localClientNum,
                    cgs->smokeGrenadeFx,
                    nextSnap->entities[i].lerp.u.customExplode.startTime,
                    nextSnap->entities[i].lerp.pos.trBase,
                    axis);
            }
        }
    }
}

void __cdecl CG_InitVote(int32_t localClientNum)
{
    const char *ConfigString; // eax
    clientActive_t *LocalClientGlobals; // [esp+0h] [ebp-10h]
    int32_t time; // [esp+8h] [ebp-8h] BYREF
    int32_t serverId; // [esp+Ch] [ebp-4h] BYREF
    cgs_t *cgs;

    LocalClientGlobals = CL_GetLocalClientGlobals(localClientNum);
    cgs = CG_GetLocalClientStaticGlobals(localClientNum);
    cgs->voteTime = 0;
    ConfigString = CL_GetConfigString(localClientNum, CS_VOTE_TIME);
    if (sscanf(ConfigString, "%d %d", &time, &serverId) == 2 && serverId == LocalClientGlobals->serverId)
        cgs->voteTime = time;
    cgs->voteYes = atoi(CL_GetConfigString(localClientNum, CS_VOTE_YES));
    cgs->voteNo = atoi(CL_GetConfigString(localClientNum, CS_VOTE_NO));
    I_strncpyz(
        cgs->voteString,
        SEH_LocalizeTextMessage(CL_GetConfigString(localClientNum, CS_VOTE_STRING), "vote string", LOCMSG_SAFE),
        256);
}

uint16_t __cdecl CG_GetWeaponAttachBone(clientInfo_t *ci, weapType_t weapType)
{
    if (weapType == WEAPTYPE_GRENADE)
        return scr_const.tag_inhand;
    if (ci->leftHandGun)
        return SL_FindString(cg_weaponleftbone->current.string);
    return SL_FindString(cg_weaponrightbone->current.string);
}

XModel *__cdecl CG_GetPlayerWeaponWorldModel(clientInfo_t *ci)
{
    if (!ci || ci->iDObjWeapon <= 0 || ci->iDObjWeapon >= ARRAY_COUNT(s_t4PlayerWorldWeaponModels))
        return nullptr;

    WeaponDef *weapDef = BG_GetWeaponDef(ci->iDObjWeapon);
    if (!weapDef)
        return nullptr;

    const uint8_t weaponModel = ci->weaponModel;
    if (DB_IsT4CoopSession() && weaponModel < ARRAY_COUNT(s_t4PlayerWorldWeaponModels[0]))
    {
        XModel *&cachedModel = s_t4PlayerWorldWeaponModels[ci->iDObjWeapon][weaponModel];
        bool &resolved = s_t4PlayerWorldWeaponResolved[ci->iDObjWeapon][weaponModel];
        if (!resolved)
        {
            resolved = true;
            T4OatWeaponGameplayData source;
            if (DB_T4OatGetWeaponGameplayData(weapDef->szInternalName, source)
                && weaponModel < source.worldModelNames.size())
            {
                const char *sourceModelName = source.worldModelNames[weaponModel];
                if (sourceModelName && *sourceModelName)
                {
                    std::string error;
                    XModel *sourceModel = DB_T4OatAcquireSkeletalXModel(sourceModelName, error);
                    if (sourceModel && DB_T4OatPrepareSkeletalXModelMaterials(sourceModel, error))
                    {
                        cachedModel = sourceModel;
                        Com_Printf(CON_CHANNEL_PLAYERWEAP,
                            "T4 co-op world weapon '%s' uses original WaW model '%s'.\n",
                            weapDef->szInternalName, sourceModelName);
                    }
                    else
                    {
                        Com_PrintWarning(CON_CHANNEL_PLAYERWEAP,
                            "T4 co-op world weapon '%s' could not prepare original WaW model '%s': %s.\n",
                            weapDef->szInternalName, sourceModelName,
                            error.empty() ? "model conversion failed" : error.c_str());
                    }
                }
            }
        }
        if (cachedModel)
            return cachedModel;
    }

    return ci->weaponModel < ARRAY_COUNT(weapDef->worldModel) ? weapDef->worldModel[ci->weaponModel] : nullptr;
}

int32_t __cdecl CG_GetClientNum(int32_t localClientNum)
{
    return CG_GetLocalClientGlobals(localClientNum)->clientNum;
}

void __cdecl CL_LoadSoundAliases(const char *loadspec)
{
    // Use the original IW3 SP alias scope for unified campaign gameplay.
    // Ordinary MP and T4 sessions retain their existing all_mp selection.
    const char *loadspecCurGame = DB_IsIW3CampaignSession() ? "all_sp" : "all_mp";
    Com_LoadSoundAliases(loadspec, loadspecCurGame, SASYS_CGAME);
    if (DB_IsIW3CampaignSession())
        Com_Printf(CON_CHANNEL_SOUND, "IW3 campaign client sound aliases loaded with %s scope.\n", loadspecCurGame);
}

float g_t4ObjectivePositions[MAX_OBJECTIVES][8][3];

void __cdecl CG_Init(int32_t localClientNum, int32_t serverMessageNum, int32_t serverCommandSequence, int32_t clientNum)
{
    iassert(localClientNum >= 0 && localClientNum < MAX_LOCAL_CLIENTS);
    // The game-control campaign settings arrive before DB_IsIW3CampaignSession
    // becomes true, so the earlier UI dvar write can be replaced when the MP
    // cgame dvars are registered. Apply this after the campaign map has selected
    // its database, once the cheat-protected warning dvar is registered.
    if (localClientNum == 0 && DB_IsIW3CampaignSession())
        Dvar_SetBool(cg_drawPerformanceWarnings, false);
    cg_activeLocalClientNum = localClientNum;
    CG_LogCampaignSecondCGameOwnership("entry", localClientNum);
    bool firstCGameContext = true;
    for (int context = 0; context < MAX_LOCAL_CLIENTS; ++context)
        firstCGameContext = firstCGameContext && !s_cgameContextInitialized[context];
    if (firstCGameContext)
    {
        memset(g_t4ObjectivePositions, 0, sizeof(g_t4ObjectivePositions));
        CG_T4ResetLastStandVision();
        CG_ResetT4PlayerWorldWeaponModels();
        extern bool g_t4ViewModelHidden;
        g_t4ViewModelHidden = false;
        Ragdoll_Init();
        Phys_Init();
        CG_InitConsoleCommands();
        CG_AntiBurnInHUD_RegisterDvars();
    }
    const char *s; // [esp+24h] [ebp-4Ch]
    char mapname[68]; // [esp+28h] [ebp-48h] BYREF

    iassert(Sys_IsMainThread());

    cg_s *cgameGlob = CG_GetLocalClientGlobals(localClientNum);
    cgs_t *cgs = CG_GetLocalClientStaticGlobals(localClientNum);
    CL_GetLocalClientConnection(localClientNum);
    memset(cgs, 0, sizeof(cgs_t));
    memset(cgameGlob, 0, sizeof(cg_s));
#if defined(KISAK_UNIFIED_T5_PROVIDER)
    DB_T5ResetUi();
#endif
    memset(&cgDC[localClientNum], 0, sizeof(UiContext));
    memset(cg_entitiesStorage[localClientNum], 0, sizeof(cg_entitiesStorage[localClientNum]));
    memset(cg_weaponsStorage[localClientNum], 0, sizeof(weaponInfo_s[128]));
    CG_ResetCampaignEntityAnimSync(localClientNum);
    CG_ResetScriptBlur(localClientNum);

    cgDC[localClientNum].localClientNum = localClientNum;
    CG_ClearCompassPingData(localClientNum);
    CG_Veh_Init(localClientNum);
    CG_ClearOverheadFade(localClientNum);
    CG_InitDof(&cgameGlob->refdef.dof);
    cgameGlob->localClientNum = localClientNum;
    cgameGlob->viewModelPose.eType = ET_EVENTS;
    cgameGlob->viewModelPose.localClientNum = localClientNum;
    iassert(cgameGlob->viewModelPose.localClientNum == localClientNum);
    CL_SetStance(localClientNum, CL_STANCE_STAND);
    CL_SetADS(localClientNum, 0);
    cgameGlob->objectiveText[0] = 0;
    cgameGlob->bgs.animScriptData.soundAlias = Com_FindSoundAlias;
    cgameGlob->bgs.animScriptData.playSoundAlias = CG_PlayAnimScriptSoundAlias;
    cgameGlob->bgs.GetXModel = FX_RegisterModel;
    cgameGlob->bgs.CreateDObj = (void(__cdecl *)(DObjModel_s *, uint16_t, XAnimTree_s *, int, int, clientInfo_t *))CG_CreateDObj;
    cgameGlob->bgs.AttachWeapon = CG_AttachWeapon;
    cgameGlob->bgs.GetDObj = CG_GetDObj;
    cgameGlob->bgs.SafeDObjFree = Com_SafeClientDObjFree;
    cgameGlob->bgs.AllocXAnim = Hunk_AllocXAnimClient;
    cgameGlob->bgs.anim_user = localClientNum == 0
        ? SCR_XANIM_CLIENT_0 : SCR_XANIM_CLIENT_1 + localClientNum - 1;
    cgameGlob->clientNum = clientNum;
    cgameGlob->drawHud = 1;
    cgameGlob->lastHealthLerpDelay = 1;
    cgs->processedSnapshotNum = serverMessageNum;
    cgs->serverCommandSequence = serverCommandSequence;
    CG_LogCampaignSecondCGameOwnership("client-storage-ready", localClientNum);
    CG_ParseServerInfo(localClientNum);
    CG_ParseCodInfo(localClientNum);
    const bool externalWorldMap = DB_IsT4WorldSession(cgs->mapname) || DB_IsIW4WorldSession(cgs->mapname) || JSG_T5IsGameplayWorld();
    R_BeginRemoteScreenUpdate();
    UI_LoadIngameMenus(localClientNum);
    SCR_UpdateLoadScreen();
    cgMedia.whiteMaterial = Material_RegisterHandle("white", IMAGE_TRACK_HUD);
    cgMedia.smallDevFont = CL_RegisterFont("fonts/smallDevFont", IMAGE_TRACK_DEBUG);
    cgMedia.bigDevFont = CL_RegisterFont("fonts/bigDevFont", IMAGE_TRACK_DEBUG);
    Material_RegisterHandle("net_disconnect", IMAGE_TRACK_HUD);
    cgMedia.nightVisionOverlay = Material_RegisterHandle("nightvision_overlay_goggles", IMAGE_TRACK_HUD);
    cgMedia.hudIconNVG = Material_RegisterHandle("hud_icon_nvg", IMAGE_TRACK_HUD);
    cgMedia.hudDpadArrow = Material_RegisterHandle("hud_dpad_arrow", IMAGE_TRACK_HUD);
    cgMedia.ammoCounterBullet = Material_RegisterHandle("ammo_counter_bullet", IMAGE_TRACK_HUD);
    cgMedia.ammoCounterBeltBullet = Material_RegisterHandle("ammo_counter_beltbullet", IMAGE_TRACK_HUD);
    cgMedia.ammoCounterRifleBullet = Material_RegisterHandle("ammo_counter_riflebullet", IMAGE_TRACK_HUD);
    cgMedia.ammoCounterRocket = Material_RegisterHandle("ammo_counter_rocket", IMAGE_TRACK_HUD);
    cgMedia.ammoCounterShotgunShell = Material_RegisterHandle("ammo_counter_shotgunshell", IMAGE_TRACK_HUD);
    cgMedia.textDecodeCharacters = Material_RegisterHandle("decode_characters", IMAGE_TRACK_HUD);
    cgMedia.textDecodeCharactersGlow = Material_RegisterHandle("decode_characters_glow", IMAGE_TRACK_HUD);
    Material_RegisterHandle("code_warning_soundcpu", IMAGE_TRACK_HUD);
    Material_RegisterHandle("code_warning_snapshotents", IMAGE_TRACK_HUD);
    Material_RegisterHandle("code_warning_maxeffects", IMAGE_TRACK_HUD);
    Material_RegisterHandle("code_warning_models", IMAGE_TRACK_HUD);
    Material_RegisterHandle("code_warning_file", IMAGE_TRACK_HUD);
    Material_RegisterHandle("code_warning_fps", IMAGE_TRACK_HUD);
    Material_RegisterHandle("code_warning_serverfps", IMAGE_TRACK_HUD);
    Material_RegisterHandle("killicondied", IMAGE_TRACK_HUD);
    Material_RegisterHandle("killiconcrush", IMAGE_TRACK_HUD);
    Material_RegisterHandle("killiconfalling", IMAGE_TRACK_HUD);
    Material_RegisterHandle("killiconsuicide", IMAGE_TRACK_HUD);
    Material_RegisterHandle("killiconheadshot", IMAGE_TRACK_HUD);
    Material_RegisterHandle("killiconmelee", IMAGE_TRACK_HUD);

    if (cg_fs_debug->current.integer == 2)
        Dvar_SetInt(cg_fs_debug, 0);

    CG_InitViewDimensions(localClientNum);
    s = CL_GetConfigString(localClientNum, CS_GAME_VERSION);
    R_SetCullDist(static_cast<float>(atof(CL_GetConfigString(localClientNum, CS_CULLDIST))));
    if (strcmp(s, "cod"))
        Com_Error(ERR_DROP, "Client/Server game mismatch: %s/%s", "cod", s);
    SCR_UpdateLoadScreen();
    iassert(com_sv_running);
    if (!com_sv_running->current.enabled)
        Mantle_CreateAnims((void *(__cdecl *)(int))Hunk_AllocXAnimClient);
    cgs->localServer = com_sv_running->current.color[0];
    if (!bg_lastParsedWeaponIndex)
    {
        Com_SetWeaponInfoMemory(2);
        BG_ClearWeaponDef();
    }
    if (!g_mapLoaded && !IsFastFileLoad())
    {
        CG_LoadingString(localClientNum, "sound aliases");
        CL_LoadSoundAliases(cgs->mapname);
    }
    CG_SetupWeaponDef(localClientNum);
    CG_LogCampaignSecondCGameOwnership("weapon-defs-ready", localClientNum);
    iassert(bgs == 0);
    bgs = &cgameGlob->bgs;
    // Each CGame owns a client animation-tree lookup. The shared server keeps
    // its existing row, so loading Player 2 cannot reset Player 1's trees.
    CGScr_LoadAnimTrees(localClientNum);
    BG_LoadAnim();
    CG_LogCampaignSecondCGameOwnership("BG_LoadAnim-returned", localClientNum);
    CG_LoadAnimTreeInstances(localClientNum);
    CG_LogCampaignSecondCGameOwnership("anim-instances-ready", localClientNum);
    if (!cgs->localServer)
    {
        GScr_LoadConsts();
        BG_LoadPenetrationDepthTable();
    }
    CG_LoadingString(localClientNum, "collision map");
    if (firstCGameContext)
        CL_CM_LoadMap(cgs->mapname);
    Menu_Setup(&cgDC[localClientNum]);
    CG_LoadingString(localClientNum, "graphics");
    if (externalWorldMap)
    {
        // The local client shares its selected external provider's adapted
        // clipMap. Neither T4 nor IW4 supplies an IW3 GfxMap for this session;
        // the provider renderer follows the CoD4 cgame camera instead.
        g_mapLoaded = true;
        Com_Printf(CON_CHANNEL_CLIENT, "%s IW3 cgame: skipped IW3 GfxMap load; external world renderer remains active.\n",
            JSG_T5IsGameplayWorld() ? "T5" : DB_IsIW4WorldSession(cgs->mapname) ? "IW4" : "T4");
    }
    else if (!g_mapLoaded)
    {
        CG_LoadingString(localClientNum, cgs->mapname);
        LoadWorld(cgs->mapname);
        g_mapLoaded = 1;
    }
    CG_LoadingString(localClientNum, "game media");

    iassert(!I_strnicmp(cgs->mapname, "maps/", 5));
    Com_StripExtension(&cgs->mapname[5], mapname);

    ProfLoad_Begin("Init effects system");
    // FX pools and impact-mark chains are engine-wide single-client storage.
    // Reinitializing them from the observer CGame clears the primary player's
    // live mark chains, so initialize this shared simulation only once.
    if (firstCGameContext)
        FX_InitSystem(0);
    if (firstCGameContext)
        FX_RegisterDefaultEffect();
    ProfLoad_End();
    CG_LogCampaignSecondCGameOwnership("effects-ready", localClientNum);

    SCR_UpdateLoadScreen();

    if (externalWorldMap)
        Com_Printf(CON_CHANNEL_CLIENT, "%s IW3 cgame: registering CoD4 multiplayer graphics and effects.\n",
            JSG_T5IsGameplayWorld() ? "T5" : DB_IsIW4WorldSession(cgs->mapname) ? "IW4" : "T4");
    CG_RegisterGraphics(localClientNum, mapname);
    if (externalWorldMap)
        Com_Printf(CON_CHANNEL_CLIENT, "%s IW3 cgame: graphics registration complete; loading the selected game HUD.\n",
            JSG_T5IsGameplayWorld() ? "T5" : DB_IsIW4WorldSession(cgs->mapname) ? "IW4" : "T4");
    CG_LoadingString(localClientNum, "clients");
#if defined(KISAK_UNIFIED_T5_PROVIDER)
    const bool t5NativeMenus = CG_GetLocalClientStaticGlobals(localClientNum)->jsgT5Tdm;
    if (!t5NativeMenus)
#endif
        CG_LoadHudMenu(localClientNum);
    if (externalWorldMap)
        Com_Printf(CON_CHANNEL_CLIENT, "%s IW3 cgame: HUD load complete; initializing client entities.\n",
            JSG_T5IsGameplayWorld() ? "T5" : DB_IsIW4WorldSession(cgs->mapname) ? "IW4" : "T4");
    CG_InitEntities(localClientNum);
    CG_LogCampaignSecondCGameOwnership("entities-ready", localClientNum);
    if (externalWorldMap)
        Com_Printf(CON_CHANNEL_CLIENT, "%s IW3 cgame: client entities initialized.\n",
            JSG_T5IsGameplayWorld() ? "T5" : DB_IsIW4WorldSession(cgs->mapname) ? "IW4" : "T4");
    CG_InitLocalEntities(localClientNum);
    CG_LogCampaignSecondCGameOwnership("local-entities-ready", localClientNum);
    DynEntCl_InitEntities(localClientNum);
    CG_LogCampaignSecondCGameOwnership("dynents-ready", localClientNum);
    cgameGlob->isLoading = 0;
    CG_SetConfigValues(localClientNum);
    CG_LogCampaignSecondCGameOwnership("config-values-ready", localClientNum);
    CG_LoadingString(localClientNum, "");
    CG_NorthDirectionChanged(localClientNum);
    if (externalWorldMap)
        Com_Printf(CON_CHANNEL_CLIENT, "%s IW3 cgame: config values initialized; starting primary lights and client effects.\n",
            JSG_T5IsGameplayWorld() ? "T5" : DB_IsIW4WorldSession(cgs->mapname) ? "IW4" : "T4");
    if (!g_mapLoaded)
        SND_StopSounds(SND_STOP_ALL);
    CG_ParseFog(cgameGlob->time);
    CG_LogCampaignSecondCGameOwnership("fog-ready", localClientNum);
    if (externalWorldMap)
    {
        // There is no IW3 GfxWorld/ComWorld for these sessions, so no IW3
        // primary-light table can be copied here. The provider renderer draws
        // its own world while CoD4 cgame continues with zero primary lights.
        memset(cgameGlob->refdef.primaryLights, 0, sizeof(cgameGlob->refdef.primaryLights));
        Com_Printf(CON_CHANNEL_CLIENT, "%s IW3 cgame: initialized with no IW3 primary-light table.\n",
            JSG_T5IsGameplayWorld() ? "T5" : DB_IsIW4WorldSession(cgs->mapname) ? "IW4" : "T4");
    }
    else
    {
        R_InitPrimaryLights(cgameGlob->refdef.primaryLights);
    }
    R_ClearShadowedPrimaryLightHistory(localClientNum);
    CG_LogCampaignSecondCGameOwnership("shadow-history-ready", localClientNum);
    if (!g_ambientStarted)
    {
        CG_StartAmbient(localClientNum);
        g_ambientStarted = 1;
    }
    CG_LogCampaignSecondCGameOwnership("ambient-ready", localClientNum);
    CL_SetADS(localClientNum, 0);
    AimTarget_Init(localClientNum);
    AimAssist_Init(localClientNum);
    CG_LogCampaignSecondCGameOwnership("aim-assist-ready", localClientNum);
    CG_InitVote(localClientNum);
    CG_StartClientSideEffects(localClientNum);
    CG_LogCampaignSecondCGameOwnership("client-effects-ready", localClientNum);
    if (DB_IsT4WorldSession(cgs->mapname))
        Com_Printf(CON_CHANNEL_CLIENT, "T4 IW3 cgame: client gameplay initialization complete.\n");
    iassert(bgs == &cgameGlob->bgs);
    bgs = 0;
    s_cgameContextInitialized[localClientNum] = true;
    CG_LogCampaignSecondCGameOwnership("complete", localClientNum);
    R_EndRemoteScreenUpdate();
#if defined(KISAK_UNIFIED_T5_PROVIDER)
    // Native UI uploads use the D3D device after the loading screen releases
    // the render thread.
    if (t5NativeMenus)
    {
        // Apply after the game and UI have registered their presentation dvars.
        CG_ApplyT5FactionPresentation(localClientNum);
        CG_LoadHudMenu(localClientNum);
        CG_T5ResetTeamMenu(localClientNum, true);
    }
#endif
}

clientConnection_t *__cdecl CL_GetLocalClientConnection(int32_t localClientNum)
{
    if (!clientConnections)
        MyAssertHandler("c:\\trees\\cod3\\src\\cgame_mp\\../client_mp/client_mp.h", 1095, 0, "%s", "clientConnections");
    if (localClientNum < 0 || localClientNum >= CLIENT_OBSERVER_CONTEXT_COUNT)
        MyAssertHandler(
            "c:\\trees\\cod3\\src\\cgame_mp\\../client_mp/client_mp.h",
            1100,
            0,
            "%s\n\t(localClientNum) = %i",
            "localClientNum indexes the supported client contexts",
            localClientNum);
    return &clientConnections[localClientNum];
}

void __cdecl CG_RegisterGraphics(int32_t localClientNum, const char *mapname)
{
    shellshock_parms_t *ShellshockParms; // eax
    const char *shellshock; // [esp+0h] [ebp-14h]
    const char *effectname; // [esp+4h] [ebp-10h]
    const char *modelName; // [esp+8h] [ebp-Ch]
    int32_t i; // [esp+10h] [ebp-4h]
    int32_t ib; // [esp+10h] [ebp-4h]
    cgs_t *cgs;

    SCR_UpdateLoadScreen();
    CG_LoadingString(localClientNum, " - textures");
    cgMedia.lagometerMaterial = Material_RegisterHandle("lagometer", IMAGE_TRACK_HUD);
    cgMedia.connectionMaterial = Material_RegisterHandle("headicondisconnected", IMAGE_TRACK_HUD);
    cgMedia.youInKillCamMaterial = Material_RegisterHandle("headiconyouinkillcam", IMAGE_TRACK_HUD);
    Material_RegisterHandle("killiconmelee", IMAGE_TRACK_HUD);
    Material_RegisterHandle("killiconsuicide", IMAGE_TRACK_HUD);
    Material_RegisterHandle("killiconfalling", IMAGE_TRACK_HUD);
    Material_RegisterHandle("killiconcrush", IMAGE_TRACK_HUD);
    Material_RegisterHandle("killicondied", IMAGE_TRACK_HUD);
    cgMedia.tracerMaterial = Material_RegisterHandle("gfx_tracer", IMAGE_TRACK_FX);
    cgMedia.laserMaterial = Material_RegisterHandle("gfx_laser", IMAGE_TRACK_FX);
    cgMedia.laserLightMaterial = Material_RegisterHandle("gfx_laser_light", IMAGE_TRACK_FX);
    cgMedia.hintMaterials[HINT_ACTIVATE] = Material_RegisterHandle("hint_usable", IMAGE_TRACK_HUD);
    cgMedia.hintMaterials[HINT_HEALTH] = Material_RegisterHandle("hint_health", IMAGE_TRACK_HUD);
    cgMedia.hintMaterials[HINT_FRIENDLY] = Material_RegisterHandle("hint_friendly", IMAGE_TRACK_HUD);
    cgMedia.stanceMaterials[0] = Material_RegisterHandle("stance_stand", IMAGE_TRACK_HUD);
    cgMedia.stanceMaterials[1] = Material_RegisterHandle("stance_crouch", IMAGE_TRACK_HUD);
    cgMedia.stanceMaterials[2] = Material_RegisterHandle("stance_prone", IMAGE_TRACK_HUD);
    cgMedia.stanceMaterials[3] = Material_RegisterHandle("stance_flash", IMAGE_TRACK_HUD);
    cgMedia.objectiveMaterials[0] = Material_RegisterHandle("objective", IMAGE_TRACK_HUD);
    cgMedia.friendMaterials[0] = Material_RegisterHandle("compassping_friendly_mp", IMAGE_TRACK_HUD);
    cgMedia.friendMaterials[1] = Material_RegisterHandle("objective_friendly_chat", IMAGE_TRACK_HUD);
    cgMedia.damageMaterial = Material_RegisterHandle("hit_direction", IMAGE_TRACK_HUD);
    cgMedia.mantleHint = Material_RegisterHandle("hint_mantle", IMAGE_TRACK_HUD);
    cgMedia.compassping_friendlyfiring = Material_RegisterHandle("compassping_friendlyfiring_mp", IMAGE_TRACK_HUD);
    cgMedia.compassping_friendlyyelling = Material_RegisterHandle("compassping_friendlyyelling_mp", IMAGE_TRACK_HUD);
    cgMedia.compassping_enemy = Material_RegisterHandle("compassping_enemy", IMAGE_TRACK_HUD);
    cgMedia.compassping_enemyfiring = Material_RegisterHandle("compassping_enemyfiring", IMAGE_TRACK_HUD);
    cgMedia.compassping_enemyyelling = Material_RegisterHandle("compassping_enemyyelling", IMAGE_TRACK_HUD);
    cgMedia.compassping_grenade = Material_RegisterHandle("compassping_grenade", IMAGE_TRACK_HUD);
    cgMedia.compassping_explosion = Material_RegisterHandle("compassping_explosion", IMAGE_TRACK_HUD);
    cgMedia.compass_radarline = Material_RegisterHandle("compass_radarline", IMAGE_TRACK_HUD);
    cgMedia.compass_helicopter_enemy = Material_RegisterHandle("compass_objpoint_helicopter_busy", IMAGE_TRACK_HUD);
    cgMedia.compass_helicopter_friendly = Material_RegisterHandle("compass_objpoint_helicopter_friendly", IMAGE_TRACK_HUD);
    cgMedia.compass_plane_enemy = Material_RegisterHandle("compass_objpoint_airstrike_busy", IMAGE_TRACK_HUD);
    cgMedia.compass_plane_friendly = Material_RegisterHandle("compass_objpoint_airstrike_friendly", IMAGE_TRACK_HUD);
    cgMedia.grenadeIconFrag = Material_RegisterHandle("hud_grenadeicon", IMAGE_TRACK_HUD);
    cgMedia.grenadeIconFlash = Material_RegisterHandle("hud_flashbangicon", IMAGE_TRACK_HUD);
    cgMedia.grenadeIconThrowBack = Material_RegisterHandle("hud_grenadethrowback", IMAGE_TRACK_HUD);
    cgMedia.grenadePointer = Material_RegisterHandle("hud_grenadepointer", IMAGE_TRACK_HUD);
    cgMedia.offscreenObjectivePointer = Material_RegisterHandle("hud_offscreenobjectivepointer", IMAGE_TRACK_HUD);
    cgMedia.teamStatusBar = Material_RegisterHandle("hudcolorbar", IMAGE_TRACK_HUD);
    CG_LoadingString(localClientNum, " - models");
    cgMedia.balloonMaterial = Material_RegisterHandle("headicontalkballoon", IMAGE_TRACK_HUD);
    CG_RegisterScoreboardGraphics();
    CG_LoadingString(localClientNum, " - items");
    CG_RegisterItems(localClientNum);
    CG_LoadingString(localClientNum, " - inline models");

    cgs = CG_GetLocalClientStaticGlobals(localClientNum);
    
    CG_LoadingString(localClientNum, " - server models");
    for (i = 1; i < CS_MODELS_COUNT; ++i)
    {
        modelName = CL_GetConfigString(localClientNum, i + CS_MODELS);
        if (*modelName)
        {
            SCR_UpdateLoadScreen();
            cgs->gameModels[i] = R_RegisterModel(modelName);
        }
    }
#if defined(KISAK_T4_ACTOR_RUNTIME)
    const bool campaignEffects = DB_IsIW3CampaignSession()
        || DB_IsIW4CampaignSession() || DB_IsT4CoopSession();
    const int effectCount = campaignEffects ? CS_EFFECT_INDEX_COUNT : CS_EFFECT_NAMES_COUNT;
#else
    const int effectCount = CS_EFFECT_NAMES_COUNT;
#endif
    for (i = 1; i < effectCount; ++i)
    {
#if defined(KISAK_T4_ACTOR_RUNTIME)
        const int effectConfigString = campaignEffects
            ? CS_EffectConfigString(i) : i + CS_EFFECT_NAMES;
#else
        const int effectConfigString = i + CS_EFFECT_NAMES;
#endif
        effectname = CL_GetConfigString(localClientNum, effectConfigString);
        if (*effectname)
        {
            cgs->fxs[i] = FX_Register(effectname);
            iassert(cgs->fxs[i]);
        }
    }
    cgs->smokeGrenadeFx = FX_Register("props/american_smoke_grenade_mp");
    iassert(cgs->smokeGrenadeFx);
    for (ib = 1; ib < CS_SHELLSHOCKS_COUNT; ++ib)
    {
        shellshock = CL_GetConfigString(localClientNum, ib + CS_SHELLSHOCKS);
        if (*shellshock)
        {
            if (!BG_LoadShellShockDvars(shellshock))
                Com_Error(ERR_DROP, "couldn't register shell shock %s -- see console", shellshock);
            ShellshockParms = BG_GetShellshockParms(ib);
            BG_SetShellShockParmsFromDvars(ShellshockParms);
        }
    }
    if (!BG_LoadShellShockDvars("hold_breath"))
        Com_Error(ERR_DROP, "Couldn't find shock file [hold_breath.shock]\n");
    BG_SetShellShockParmsFromDvars(&cgs->holdBreathParams);
    cgMedia.fx = CG_RegisterImpactEffects(mapname);
    if (!cgMedia.fx)
        Com_Error(ERR_DROP, "Error reading CSV files in the fx directory to identify impact effects");
    cgMedia.fxNoBloodFleshHit = FX_Register("impacts/flesh_hit_noblood");
    cgMedia.fxKnifeBlood = FX_Register("impacts/flesh_hit_knife");
    cgMedia.fxKnifeNoBlood = FX_Register("impacts/flesh_hit_knife_noblood");
    cgMedia.fxVehicleTireDust = FX_Register("dust/dust_vehicle_tires");
    cgMedia.heliDustEffect = FX_Register("treadfx/heli_dust_default");
    cgMedia.heliWaterEffect = FX_Register("treadfx/heli_water");
    cgMedia.helicopterLightSmoke = FX_Register("smoke/smoke_trail_white_heli");
    cgMedia.helicopterHeavySmoke = FX_Register("smoke/smoke_trail_black_heli");
    cgMedia.helicopterOnFire = FX_Register("fire/fire_smoke_trail_L");
    cgMedia.jetAfterburner = FX_Register("fire/jet_afterburner");
    CG_LoadingString(localClientNum, " - game media done");
}

int32_t __cdecl CG_PlayAnimScriptSoundAlias(int32_t clientIndex, snd_alias_list_t *aliasList)
{
    const int playbackId = CG_PlayClientSoundAlias(clientIndex, aliasList);
    if (aliasList && aliasList->aliasName && aliasList->head
        && aliasList->head->subtitle && aliasList->head->subtitle[0]
        && DB_IsIW3CampaignSession()
        && Dvar_GetBool("iw3_campaignDialogueDiagnostics"))
    {
        Com_Printf(CON_CHANNEL_CLIENT,
            "IW3 dialogue animation sound playback: alias='%s' entity=%d playback=%d.\n",
            aliasList->aliasName, clientIndex, playbackId);
        Com_FlushLogFile(true);
    }
    return playbackId;
}

void __cdecl CG_LoadHudMenu(int32_t localClientNum)
{
    menuDef_t *menu; // [esp+4h] [ebp-Ch]
    MenuList *menuList; // [esp+8h] [ebp-8h]
    cgs_t *cgs;

#if defined(KISAK_UNIFIED_T5_PROVIDER)
    if (CG_GetLocalClientStaticGlobals(localClientNum)->jsgT5Tdm)
    {
        menuList = DB_T5BuildIngameMenus();
        if (menuList) UI_AddMenuList(&cgDC[localClientNum], menuList);
        if (auto *compass = Menus_FindByName(&cgDC[localClientNum],
                CL_GetLocalClientActiveCount() == 1 ? "Compass" : "Compass_mp"))
        {
            auto *cgs = CG_GetLocalClientStaticGlobals(localClientNum);
            cgs->compassWidth = compass->window.rect.w;
            cgs->compassHeight = compass->window.rect.h;
            cgs->compassY = compass->window.rect.y;
        }
        return;
    }
#endif
    if (DB_IsT4CoopSession() && DB_HasGameplayCapability(MAP_CAPABILITY_HUMAN_ACTORS))
    {
        if (!DB_T4OatFrontendLoaded())
        {
            const char *wawPath = Dvar_GetString("fs_wawpath");
            std::string error;
            if (!DB_T4OatLoadFrontend(wawPath ? wawPath : "", error))
            {
                Com_Error(ERR_DROP, "Could not load the World at War campaign HUD assets: %s", error.c_str());
                return;
            }
        }
        menuList = DB_T4OatBuildFrontendMenuList("ui/hud.txt");
        if (!menuList)
        {
            Com_PrintWarning(CON_CHANNEL_CLIENT, "World at War campaign HUD menu list ui/hud.txt was not found.\n");
            return;
        }
    }
    else if (DB_IsT4CoopSession())
    {
        if (!DB_T4OatFindFrontendMenuList("ui_mp/hud.txt"))
        {
            const char *wawPath = Dvar_GetString("fs_wawpath");
            std::string error;
            if (!DB_T4OatLoadMultiplayerHudAssets(wawPath ? wawPath : "", error))
            {
                Com_Error(ERR_DROP, "Could not load the World at War HUD assets: %s", error.c_str());
                return;
            }
        }

        menuList = DB_T4OatBuildFrontendMenuList("ui_mp/hud.txt");
        if (!menuList)
        {
            Com_PrintWarning(CON_CHANNEL_CLIENT,
                "World at War ui_mp.ff has no ui_mp/hud.txt menu list; continuing with script-created Zombies HUD elements.\n");
            return;
        }
        Com_Printf(CON_CHANNEL_CLIENT, "T4 Zombies HUD configuration loaded from retail WaW ui_mp.ff.\n");
    }
    else if (DB_IsIW3CampaignSession())
    {
        // CoD4 SP's ui/hud.txt loads ui/hud.menu, which contains the authored
        // FacemaskOverlay menu and its gasmask_overlay material.
        menuList = UI_LoadMenus((char*)"ui/hud.txt", 7);
    }
    else
    {
        menuList = UI_LoadMenus((char*)"ui_mp/hud.txt", 7);
    }
    UI_AddMenuList(&cgDC[localClientNum], menuList);
    if (CL_GetLocalClientActiveCount() == 1)
        menu = Menus_FindByName(&cgDC[localClientNum], "Compass");
    else
        menu = Menus_FindByName(&cgDC[localClientNum], "Compass_mp");
    if (menu)
    {
        cgs = CG_GetLocalClientStaticGlobals(localClientNum);
        cgs->compassWidth = menu->window.rect.w;
        cgs->compassHeight = menu->window.rect.h;
        cgs->compassY = menu->window.rect.y;
    }
}

uint16_t __cdecl CG_AttachWeapon(DObjModel_s *dobjModels, uint16_t numModels, clientInfo_t *ci)
{
    uint8_t weaponModel; // [esp+7h] [ebp-5h]
    WeaponDef *weapDef; // [esp+8h] [ebp-4h]

    if (ci->iDObjWeapon)
    {
        weapDef = BG_GetWeaponDef(ci->iDObjWeapon);
        weaponModel = ci->weaponModel;
        XModel *worldModel = CG_GetPlayerWeaponWorldModel(ci);
        if (worldModel && !ci->hideWeapon)
        {
            if (numModels >= 0x20u)
                MyAssertHandler(".\\cgame_mp\\cg_main_mp.cpp", 1698, 0, "%s", "numModels < DOBJ_MAX_SUBMODELS");
            dobjModels[numModels].model = worldModel;
            dobjModels[numModels].boneName = CG_GetWeaponAttachBone(ci, weapDef->weapType);
            dobjModels[numModels++].ignoreCollision = 0;
        }
        if (weapDef->worldKnifeModel && ci->usingKnife)
        {
            if (numModels >= 0x20u)
                MyAssertHandler(".\\cgame_mp\\cg_main_mp.cpp", 1709, 0, "%s", "numModels < DOBJ_MAX_SUBMODELS");
            dobjModels[numModels].model = weapDef->worldKnifeModel;
            dobjModels[numModels].boneName = scr_const.tag_inhand;
            dobjModels[numModels++].ignoreCollision = 0;
        }
    }
    return numModels;
}

void __cdecl CG_CreateDObj(
    DObjModel_s *dobjModels,
    uint16_t numModels,
    XAnimTree_s *tree,
    uint32_t handle,
    int32_t localClientNum,
    clientInfo_t *ci)
{
    float *v6; // eax

    Com_ClientDObjCreate(dobjModels, numModels, tree, handle, localClientNum);
    v6 = cg_entityOriginStorage[localClientNum][ci->clientNum];
    v6[0] = 131072.0;
    v6[1] = 131072.0;
    v6[2] = 131072.0;
}

DObj_s *__cdecl CG_GetDObj(uint32_t handle, int32_t localClientNum)
{
    return Com_GetClientDObj(handle, localClientNum);
}

void __cdecl CG_LoadAnimTreeInstances(int32_t localClientNum)
{
    XAnim_s *generic_human; // [esp+0h] [ebp-10h]
    cg_s *cgameGlob;
    cgs_t *cgs;

    cgameGlob = CG_GetLocalClientGlobals(localClientNum);
    generic_human = cgameGlob->bgs.generic_human.tree.anims;

    for (int i = 0; i < 64; ++i)
        cgameGlob->bgs.clientinfo[i].pXAnimTree = XAnimCreateTree(generic_human, Hunk_AllocXAnimClient);

    cgs = CG_GetLocalClientStaticGlobals(localClientNum);
    
    for (int i = 0; i < 8; ++i)
        cgs->corpseinfo[i].pXAnimTree = XAnimCreateTree(generic_human, Hunk_AllocXAnimClient);
}

void __cdecl CG_InitEntities(int32_t localClientNum)
{
    int32_t entityIndex; // [esp+0h] [ebp-Ch]
    centity_s *cent; // [esp+8h] [ebp-4h]

    for (entityIndex = 0; entityIndex < MAX_GENTITIES; ++entityIndex)
    {
        cent = CG_GetEntity(localClientNum, entityIndex);
        iassert(cent);
        cent->pose.localClientNum = localClientNum;
    }

    CG_GetLocalClientGlobals(localClientNum)->predictedPlayerEntity.pose.localClientNum = localClientNum;
}

void __cdecl CG_InitViewDimensions(int32_t localClientNum)
{
    cgs_t *cgs;

    cgs = CG_GetLocalClientStaticGlobals(localClientNum);
    
    cgs->viewX = 0;
    CL_GetScreenDimensions(&cgs->viewWidth, &cgs->viewHeight, &cgs->viewAspect);

    iassert(cgs->viewWidth > 0);
    iassert(cgs->viewHeight > 0);
    iassert(cgs->viewAspect > 0);
}

void __cdecl CG_InitDof(GfxDepthOfField *dof)
{
    dof->nearStart = 0.0;
    dof->nearEnd = 0.0;
    dof->farStart = 5000.0;
    dof->farEnd = 5000.0;
    dof->nearBlur = 6.0;
    dof->farBlur = 0.0;
}

void __cdecl CG_FreeWeapons(int32_t localClientNum)
{
    uint32_t v1; // eax
    weaponInfo_s *weapInfo; // [esp+0h] [ebp-8h]
    uint32_t weapIndex; // [esp+4h] [ebp-4h]

    iassert(localClientNum >= 0 && localClientNum < MAX_LOCAL_CLIENTS);
    cg_activeLocalClientNum = localClientNum;

    for (weapIndex = 1; weapIndex < BG_GetNumWeapons(); ++weapIndex)
    {
        v1 = CG_WeaponDObjHandle(weapIndex);
        Com_SafeClientDObjFree(v1, localClientNum);
        weapInfo = &cg_weaponsStorage[localClientNum][weapIndex];
        if (weapInfo->tree)
        {
            XAnimFreeTree(weapInfo->tree, 0);
            weapInfo->tree = 0;
        }
    }
    memset((uint8_t *)cg_weaponsStorage[localClientNum], 0, sizeof(weaponInfo_s[128]));
}

void __cdecl CG_Shutdown(int32_t localClientNum)
{
#if defined(KISAK_UNIFIED_T5_PROVIDER)
    CG_T5ResetTeamMenu(localClientNum, false);
#endif
    centity_s *cent; // [esp+Ch] [ebp-Ch]
    int32_t entnum; // [esp+14h] [ebp-4h]

    iassert(localClientNum >= 0 && localClientNum < MAX_LOCAL_CLIENTS);
    cg_activeLocalClientNum = localClientNum;
    bool lastCGameContext = true;
    for (int context = 0; context < MAX_LOCAL_CLIENTS; ++context)
    {
        if (context != localClientNum && s_cgameContextInitialized[context])
        {
            lastCGameContext = false;
            break;
        }
    }
    s_cgameContextInitialized[localClientNum] = false;
    cg_s *cgameGlob = CG_GetLocalClientGlobals(localClientNum);

    // Client-render worker commands can still be reading CGame and the shared
    // FX pools after this context's main-thread update. Drain the backend
    // before releasing any per-view objects or the engine-wide effect system.
    R_SyncRenderThread();

    if (lastCGameContext)
    {
        R_TrackStatistics(0);
        SND_FadeAllSounds(1.0, 0);
    }
    for (entnum = 0; entnum < MAX_GENTITIES; ++entnum)
    {
        cent = CG_GetEntity(localClientNum, entnum);
        if (cent->pose.ragdollHandle && cent->pose.ragdollHandle != -1)
        {
            Ragdoll_Remove(cent->pose.ragdollHandle);
            cent->pose.ragdollHandle = 0;
        }
        if (cent->pose.physObjId)
        {
            if (cent->pose.physObjId != -1)
            {
                Sys_EnterCriticalSection(CRITSECT_PHYSICS);
                dxBody *physObjId = CG_CPosePhysObjId_TakeBody(localClientNum, cent);
                Sys_LeaveCriticalSection(CRITSECT_PHYSICS);
                if (physObjId)
                    Phys_ObjDestroy(PHYS_WORLD_FX, physObjId);
            }
        }
    }
    if (lastCGameContext)
    {
        Ragdoll_Shutdown();
        g_ambientStarted = 0;
        g_mapLoaded = 0;
        Mantle_ShutdownAnims();
    }
    if (!IsFastFileLoad())
        Menus_FreeAllMemory(&cgDC[localClientNum]);
    CG_FreeWeapons(localClientNum);
    CG_FreeClientDObjInfo(localClientNum);
    CG_FreeEntityDObjInfo(localClientNum);
    if (lastCGameContext)
        Com_FreeWeaponInfoMemory(2);
    if (lastCGameContext)
    {
        FX_KillAllEffects(0);
        FX_ShutdownSystem(0);
    }
    DynEntCl_Shutdown(localClientNum);
    CG_FreeAnimTreeInstances(localClientNum);

    if (lastCGameContext && !CG_GetLocalClientStaticGlobals(localClientNum)->localServer)
        Scr_ShutdownGameStrings();

    cgameGlob->nextSnap = 0;
    memset(cgameGlob, 0, sizeof(cg_s));
    iassert(!cgameGlob->nextSnap);

    CG_ClearCompassPingData(localClientNum);
    CG_ClearOverheadFade(localClientNum);
    if (lastCGameContext)
        CG_ShutdownConsoleCommands();
}

void __cdecl CG_FreeAnimTreeInstances(int32_t localClientNum)
{
    int32_t i; // [esp+8h] [ebp-4h]
    int32_t ia; // [esp+8h] [ebp-4h]
    cg_s *cgameGlob;
    cgs_t *cgs;

    cgameGlob = CG_GetLocalClientGlobals(localClientNum);
    for (i = 0; i < 64; ++i)
    {
        if (cgameGlob->bgs.clientinfo[i].pXAnimTree)
        {
            XAnimFreeTree(cgameGlob->bgs.clientinfo[i].pXAnimTree, 0);
            cgameGlob->bgs.clientinfo[i].pXAnimTree = 0;
        }
    }

    cgs = CG_GetLocalClientStaticGlobals(localClientNum);
    for (ia = 0; ia < 8; ++ia)
    {
        if (cgs->corpseinfo[ia].pXAnimTree)
        {
            XAnimFreeTree(cgs->corpseinfo[ia].pXAnimTree, 0);
            cgs->corpseinfo[ia].pXAnimTree = 0;
        }
    }
}

void *__cdecl Hunk_AllocXAnimClient(int32_t size)
{
    return Hunk_Alloc(size, "Hunk_AllocXAnimClient", 11);
}

uint8_t __cdecl CG_ShouldPlaySoundOnLocalClient()
{
    return 1;
}

