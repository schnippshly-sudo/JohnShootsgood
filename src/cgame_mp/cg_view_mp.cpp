#ifndef KISAK_MP
#error This File is MultiPlayer Only
#endif

#include <universal/q_shared.h>
#include <vector>
#include "cg_local_mp.h"
#include "cg_public_mp.h"

#include <client_mp/client_mp.h>

#include <EffectsCore/fx_system.h>

#include <qcommon/mem_track.h>
#include <qcommon/cmd.h>

#include <script/scr_const.h>
#include <gfx_d3d/r_dpvs.h>
#include <qcommon/threads.h>
#include <client/client.h>
#include <aim_assist/aim_assist.h>
#include <gfx_d3d/r_workercmds_common.h>
#include <universal/profile.h>
#include <game_mp/g_main_mp.h>
#include <game_mp/g_utils_mp.h>
#include <database/db_t4_oat_adapter.h>
#include <gfx_d3d/r_t4_preview.h>
#include <xanim/xanim.h>
#include <xanim/dobj_utils.h>
#include <xanim/xmodel.h>
#include <cmath>
#include <cstdio>
#include <utility>
#include <cstring>

TestEffect s_testEffect[MAX_LOCAL_CLIENTS];
ClientViewParams clientViewParamsArray[1][MAX_LOCAL_CLIENTS];

const dvar_t *cg_heliKillCamDist;
const dvar_t *cg_heliKillCamFov;
const dvar_t *cg_heliKillCamZDist;
const dvar_t *cg_heliKillCamNearBlur;
const dvar_t *cg_heliKillCamFarBlur;
const dvar_t *cg_heliKillCamFarBlurStart;
const dvar_t *cg_heliKillCamFarBlurDist;
const dvar_t *cg_heliKillCamNearBlurStart;
const dvar_t *cg_heliKillCamNearBlurEnd;

struct T4ScriptBlurState
{
    float startRadius;
    float targetRadius;
    float currentRadius;
    int32_t startTime;
    int32_t endTime;
    int32_t priority;
    bool active;
};

struct T4ScriptDoubleVisionState
{
    float startAmount;
    float targetAmount;
    float currentAmount;
    int32_t startTime;
    int32_t endTime;
};

struct IW4ScriptWaterSheetingState
{
    int32_t setTime;
    int32_t durationMilliseconds;
    bool active;
};

static T4ScriptBlurState s_t4ScriptBlur[MAX_LOCAL_CLIENTS]{};
static T4ScriptDoubleVisionState s_t4ScriptDoubleVision[MAX_LOCAL_CLIENTS]{};
static IW4ScriptWaterSheetingState s_iw4ScriptWaterSheeting[MAX_LOCAL_CLIENTS]{};
struct T4ScriptCameraTweenState
{
    bool active{};
    bool captureStart{};
    bool previousViewValid{};
    int32_t startTime{};
    int32_t durationMilliseconds{};
    float previousOrigin[3]{};
    float previousAngles[3]{};
    float startOrigin[3]{};
    float startAngles[3]{};
};
static T4ScriptCameraTweenState s_t4ScriptCameraTween[MAX_LOCAL_CLIENTS]{};
static float s_thirdPersonCameraLateral[MAX_LOCAL_CLIENTS]{};
static int s_thirdPersonCameraPlayer[MAX_LOCAL_CLIENTS]{};
static bool s_thirdPersonCameraInitialized[MAX_LOCAL_CLIENTS]{};

static void CG_CargoAppendActiveAnimLeaves(const XAnimTree_s *tree, uint32_t infoIndex,
    char *description, size_t descriptionSize, unsigned depth, unsigned *leafCount);

static void CG_CargoWriteAnimation(FILE *trace, int entity, char owner, const DObj_s *obj)
{
    const auto *tree = obj ? DObjGetTree(obj) : nullptr;
    if (!tree)
        return;
    char description[512]{};
    unsigned leaves = 0;
    CG_CargoAppendActiveAnimLeaves(tree, tree->children, description, sizeof(description), 0, &leaves);
    std::fprintf(trace, "X %d %c %s\n", entity, owner, description);
}

static FILE *s_cargoRideTrace = nullptr;
static int s_cargoRideRenderTime = 0;
static int s_cargoRideHeli = 0;
static int s_cargoRideCamera = 0;
static bool s_cargoRideSubjects[MAX_GENTITIES]{};
struct CargoRideMount
{
    unsigned child;
    unsigned parent;
    unsigned tag;
};
static std::vector<CargoRideMount> s_cargoRideMounts;

struct CampaignLinkedCameraHistory
{
    bool valid = false;
    int playerNum = -1;
    int spawnCount = -1;
    int time = 0;
    float tagAxis[3][3]{};
    float tagOrigin[3]{};
};

struct CampaignLinkedCameraTrace
{
    int time = -1;
    bool valid = false;
    bool corrected = false;
    float viewBefore[3]{};
    float expectedView[3]{};
    float viewAfter[3]{};
    float tagAxis[3][3]{};
    float tagOrigin[3]{};
};

static CampaignLinkedCameraHistory s_campaignLinkedCameraHistory[MAX_LOCAL_CLIENTS]{};
static CampaignLinkedCameraTrace s_campaignLinkedCameraTrace[MAX_LOCAL_CLIENTS]{};

static void CG_CorrectCampaignLinkedCamera(cg_s *cgameGlob)
{
    // IW4 links publish the player-state origin and link angles for the SP camera path.
    if (DB_IsIW4CampaignSession())
        return;
    const int localClientNum = cgameGlob->localClientNum;
    CampaignLinkedCameraHistory &history = s_campaignLinkedCameraHistory[localClientNum];
    CampaignLinkedCameraTrace &trace = s_campaignLinkedCameraTrace[localClientNum];
    trace = {};
    trace.time = cgameGlob->time;

    const playerState_s &ps = cgameGlob->predictedPlayerState;
    const bool iw4CameraDiagnostics = DB_IsIW4CampaignSession()
        && Dvar_GetBool("iw4_campaignPlayerDiagnostics");
    static int nextIW4LinkedCameraDiagnosticTime = 0;
    static unsigned int iw4LinkedCameraDiagnosticSamples = 0;
    auto logIW4LinkedCameraState = [&](const char *reason, bool tagFound)
    {
        if (!iw4CameraDiagnostics || iw4LinkedCameraDiagnosticSamples >= 24
            || cgameGlob->time < nextIW4LinkedCameraDiagnosticTime)
            return;
        ++iw4LinkedCameraDiagnosticSamples;
        nextIW4LinkedCameraDiagnosticTime = cgameGlob->time + 500;
        const gentity_s *playerEnt = ps.clientNum >= 0 && ps.clientNum < MAX_CLIENTS
            ? &g_entities[ps.clientNum] : nullptr;
        const tagInfo_s *playerLink = playerEnt ? playerEnt->tagInfo : nullptr;
        const gentity_s *parent = playerLink ? playerLink->parent : nullptr;
        const DObj_s *obj = parent ? Com_GetClientDObj(parent->s.number, localClientNum) : nullptr;
        unsigned __int8 tagBoneIndex = 0xFF;
        const bool hasTagBone = obj && DObjGetBoneIndex(obj, scr_const.tag_player, &tagBoneIndex);
        XModel *firstModel = obj && obj->numModels ? DObjGetModel(obj, 0) : nullptr;
        Com_Printf(CON_CHANNEL_CLIENT,
            "IW4 campaign linked-camera resolution %u: reason='%s' tagFound=%d traceValid=%d time=%d pmType=%d player=%d snapshots=%d/%d serverRunning=%d playerEnt=%p playerClient=%p playerTagInfo=%p parent=%d parentClass='%s' parentModel='%s' tag='%s' DObj=%p models=%u bones=%u tagBone=%d tagIndex=%u playerOrigin=[%.2f %.2f %.2f] camera=[%.2f %.2f %.2f] viewBefore=[%.2f %.2f %.2f] tagOrigin=[%.2f %.2f %.2f] expectedView=[%.2f %.2f %.2f] axis0=[%.3f %.3f %.3f] axis1=[%.3f %.3f %.3f] axis2=[%.3f %.3f %.3f] axisLengths=[%.3f %.3f %.3f].\n",
            iw4LinkedCameraDiagnosticSamples, reason, tagFound, trace.valid, cgameGlob->time,
            ps.pm_type, ps.clientNum, cgameGlob->snap != nullptr, cgameGlob->nextSnap != nullptr,
            com_sv_running && com_sv_running->current.enabled, playerEnt,
            playerEnt ? playerEnt->client : nullptr, playerLink,
            parent ? parent->s.number : ENTITYNUM_NONE,
            parent && parent->classname ? SL_ConvertToString(parent->classname) : "<none>",
            firstModel && firstModel->name ? firstModel->name : "<none>",
            playerLink && playerLink->name ? SL_ConvertToString(playerLink->name) : "<none>",
            obj, obj ? obj->numModels : 0, obj ? obj->numBones : 0,
            hasTagBone, tagBoneIndex,
            ps.origin[0], ps.origin[1], ps.origin[2],
            cgameGlob->refdef.vieworg[0], cgameGlob->refdef.vieworg[1], cgameGlob->refdef.vieworg[2],
            trace.viewBefore[0], trace.viewBefore[1], trace.viewBefore[2],
            trace.tagOrigin[0], trace.tagOrigin[1], trace.tagOrigin[2],
            trace.expectedView[0], trace.expectedView[1], trace.expectedView[2],
            trace.tagAxis[0][0], trace.tagAxis[0][1], trace.tagAxis[0][2],
            trace.tagAxis[1][0], trace.tagAxis[1][1], trace.tagAxis[1][2],
            trace.tagAxis[2][0], trace.tagAxis[2][1], trace.tagAxis[2][2],
            Vec3Length(trace.tagAxis[0]), Vec3Length(trace.tagAxis[1]), Vec3Length(trace.tagAxis[2]));
    };
    const bool linkedPlayer = (DB_IsIW3CampaignSession() || DB_IsIW4CampaignSession())
        && (ps.pm_type == PM_NORMAL_LINKED || ps.pm_type == PM_DEAD_LINKED);
    if (!linkedPlayer || !cgameGlob->snap || !cgameGlob->nextSnap)
    {
        logIW4LinkedCameraState(!linkedPlayer ? "player pm type is not linked" : "snapshot bracket is incomplete", false);
        history.valid = false;
        return;
    }

    float tagAxis[3][3];
    float tagOrigin[3];
    if (!CG_CampaignGetLinkedPlayerViewTag(localClientNum, ps.clientNum, tagAxis, tagOrigin))
    {
        logIW4LinkedCameraState("server tag lookup returned false", false);
        history.valid = false;
        return;
    }

    trace.valid = true;
    Vec3Copy(cgameGlob->refdef.vieworg, trace.viewBefore);
    Vec3Copy(tagOrigin, trace.tagOrigin);
    std::memcpy(trace.tagAxis, tagAxis, sizeof(trace.tagAxis));

    for (int axis = 0; axis < 3; ++axis)
        trace.expectedView[axis] = tagOrigin[axis] + ps.viewHeightCurrent * tagAxis[2][axis];

    const int playerNum = ps.clientNum;
    const int spawnCount = ps.stats[STAT_SPAWN_COUNT];
    const int elapsed = cgameGlob->time - history.time;
    const bool noForwardSnapshot = cgameGlob->snap->serverTime == cgameGlob->nextSnap->serverTime
        && cgameGlob->time > cgameGlob->nextSnap->serverTime;
    const bool exactSingleSnapshot = cgameGlob->snap->serverTime == cgameGlob->nextSnap->serverTime
        && cgameGlob->nextSnap->serverTime == level.time
        && cgameGlob->time == cgameGlob->nextSnap->serverTime;
    const bool snapshotBracketMatchesServer = cgameGlob->nextSnap->serverTime == level.time
        && (cgameGlob->snap->serverTime == level.previousTime || exactSingleSnapshot);
    const bool historyMatches = history.valid && history.playerNum == playerNum
        && history.spawnCount == spawnCount && elapsed > 0 && elapsed <= 100
        && !cgameGlob->playerTeleported;

    // A stale client bracket can still contain a forward snapshot while its
    // linked player pose is ahead of the client-visible animated parent tag.
    // Keep the authored camera on that tag until the bracket catches up.
    if ((noForwardSnapshot || !snapshotBracketMatchesServer) && !cgameGlob->playerTeleported)
    {
        if (DB_IsIW4CampaignSession() && !historyMatches)
        {
            // The first linked frame can still carry the unlinked camera's
            // stale offset and angles. With no linked-camera history, use the
            // authoritative player eye and linked view angles for this frame.
            Vec3Copy(trace.expectedView, cgameGlob->refdef.vieworg);
            Vec3Copy(ps.viewangles, cgameGlob->refdefViewAngles);
            AnglesToAxis(cgameGlob->refdefViewAngles, cgameGlob->refdef.viewaxis);
        }
        else
        {
            float previousBase[3];
            Vec3Copy(ps.origin, previousBase);
            previousBase[2] += ps.viewHeightCurrent;
            float effectsOffset[3];
            Vec3Sub(cgameGlob->refdef.vieworg, previousBase, effectsOffset);
            Vec3Add(trace.expectedView, effectsOffset, cgameGlob->refdef.vieworg);
        }

        if (historyMatches)
        {
            float correctedAxis[3][3];
            for (int viewAxis = 0; viewAxis < 3; ++viewAxis)
            {
                float localAxis[3];
                for (int local = 0; local < 3; ++local)
                    localAxis[local] = Vec3Dot(cgameGlob->refdef.viewaxis[viewAxis], history.tagAxis[local]);
                for (int world = 0; world < 3; ++world)
                {
                    correctedAxis[viewAxis][world] = 0.0f;
                    for (int local = 0; local < 3; ++local)
                        correctedAxis[viewAxis][world] += localAxis[local] * tagAxis[local][world];
                }
            }
            std::memcpy(cgameGlob->refdef.viewaxis, correctedAxis, sizeof(correctedAxis));
            AxisToAngles(*(const mat3x3 *)correctedAxis, cgameGlob->refdefViewAngles);
        }
        trace.corrected = true;
    }

    Vec3Copy(cgameGlob->refdef.vieworg, trace.viewAfter);
    history.valid = true;
    history.playerNum = playerNum;
    history.spawnCount = spawnCount;
    history.time = cgameGlob->time;
    Vec3Copy(tagOrigin, history.tagOrigin);
    std::memcpy(history.tagAxis, tagAxis, sizeof(history.tagAxis));
    logIW4LinkedCameraState("server tag lookup succeeded", true);
}

// The authored player camera is linked to the helicopter for the opening ride.
static void CG_CaptureCargoRideFrame(const cg_s *cg)
{
    FILE *&trace = s_cargoRideTrace;
    static bool finished = false;
    static unsigned frame = 0;
    if (finished || !Dvar_GetBool("iw3_campaignRideTrace") || !cg->snap || !cg->nextSnap
        || !DB_IsIW3CampaignSession() || I_stricmp(Dvar_GetString("mapname"), "cargoship"))
        return;

    const auto *playerLink = g_entities[cg->nextSnap->ps.clientNum].tagInfo;
    const auto *cameraLink = playerLink ? playerLink->parent->tagInfo : nullptr;
    const auto *heli = cameraLink && cameraLink->name == scr_const.tag_detach ? cameraLink->parent : nullptr;
    if (!heli)
    {
        if (trace)
        {
            std::fclose(trace);
            trace = nullptr;
            finished = true;
        }
        return;
    }
    if (!trace)
    {
        char path[MAX_OSPATH];
        std::snprintf(path, sizeof(path), "%s/cargoship-ride-trace.txt", Dvar_GetString("fs_homepath"));
        trace = std::fopen(path, "w");
        if (!trace)
        {
            finished = true;
            return;
        }
        static char buffer[256 * 1024];
        std::setvbuf(trace, buffer, _IOFBF, sizeof(buffer));
        std::fprintf(trace, "# F frame wall render frame_ms server_previous server_current snap next vieworg viewaxis\n"
            "# E number type client_valid parent tag_index [link_matrix] server_origin server_angles [client_origin client_angles]\n"
            "# T number current_pos current_angles next_pos next_angles (type time duration base delta)\n");
    }
    const auto vec = [trace](const float *v) { std::fprintf(trace, " %.9g %.9g %.9g", v[0], v[1], v[2]); };
    const auto trajectory = [&](const trajectory_t &tr)
    {
        std::fprintf(trace, " %d %d %d", tr.trType, tr.trTime, tr.trDuration);
        vec(tr.trBase);
        vec(tr.trDelta);
    };
    std::fprintf(trace, "F %u %u %d %d %d %d %d %d", ++frame, Sys_MillisecondsRaw(), cg->time,
        cg->frametime, level.previousTime, level.time, cg->snap->serverTime, cg->nextSnap->serverTime);
    vec(cg->refdef.vieworg);
    for (const auto &axis : cg->refdef.viewaxis)
        vec(axis);
    std::fputc('\n', trace);

    const CampaignLinkedCameraTrace &cameraTrace = s_campaignLinkedCameraTrace[0];
    if (cameraTrace.time == cg->time && cameraTrace.valid)
    {
        std::fprintf(trace, "Q %d %d", cameraTrace.time, cameraTrace.corrected ? 1 : 0);
        vec(cameraTrace.viewBefore);
        vec(cameraTrace.expectedView);
        vec(cameraTrace.viewAfter);
        vec(cameraTrace.tagOrigin);
        for (const auto &axis : cameraTrace.tagAxis)
            vec(axis);
        std::fputc('\n', trace);
    }

    const auto playerState = [trace, &vec](const char *label, const playerState_s &ps)
    {
        std::fprintf(trace, "V %s %d %d %d %d %d", label, ps.clientNum, ps.pm_type,
            ps.stats[STAT_SPAWN_COUNT], ps.groundEntityNum, ps.viewlocked_entNum);
        vec(ps.origin);
        vec(ps.velocity);
        vec(ps.viewangles);
        std::fprintf(trace, " %.9g", ps.viewHeightCurrent);
        std::fputc('\n', trace);
    };
    playerState("previous", cg->snap->ps);
    playerState("next", cg->nextSnap->ps);
    playerState("predicted", cg->predictedPlayerState);

    s_cargoRideRenderTime = cg->time;
    s_cargoRideHeli = heli->s.number;
    s_cargoRideCamera = cameraLink ? playerLink->parent->s.number : 0;
    std::memset(s_cargoRideSubjects, 0, sizeof(s_cargoRideSubjects));
    s_cargoRideMounts.clear();
    for (int number = 0; number < level.num_entities; ++number)
    {
        const auto &server = g_entities[number];
        const auto *link = server.tagInfo;
        const bool pathCandidate = !link && server.r.inuse && number != heli->s.number
            && server.s.eType == ET_SCRIPTMOVER && (server.s.lerp.eFlags & 0x20)
            && server.s.index.brushmodel == heli->s.index.brushmodel;
        if (!server.r.inuse)
            continue;
        // Include the full linked assembly, including props on its actors.
        const gentity_s *ancestor = &server;
        for (unsigned depth = 0; ancestor != heli && ancestor->tagInfo && depth < 8; ++depth)
            ancestor = ancestor->tagInfo->parent;
        if (ancestor != heli && !pathCandidate)
            continue;
        CG_CargoWriteAnimation(trace, number, 'S', Com_GetServerDObj(number));
        if (&server == heli || pathCandidate || number == s_cargoRideCamera)
        {
            mat4x3 tag;
            const unsigned name = number == s_cargoRideCamera ? scr_const.tag_player : scr_const.tag_detach;
            if (G_DObjGetWorldTagMatrix(&g_entities[number], name, tag))
            {
                std::fprintf(trace, "S %d %d", number, name == scr_const.tag_player);
                for (const auto &row : tag)
                    vec(row);
                std::fputc('\n', trace);
            }
        }
        s_cargoRideSubjects[number] = true;
        const auto *client = CG_GetEntity(0, number);
        std::fprintf(trace, "E %d %d %d %d %d", number, server.s.eType, client->nextValid,
            link ? static_cast<int>(link->parent->s.number) : -1, link ? link->index : -1);
        if (link)
            for (const auto &row : link->axis)
                vec(row);
        vec(server.r.currentOrigin);
        vec(server.r.currentAngles);
        if (client->nextValid)
        {
            vec(client->pose.origin);
            vec(client->pose.angles);
        }
        std::fputc('\n', trace);
        if (link)
        {
            if (server.s.eType == ET_MG42 || server.s.eType == ET_SCRIPTMOVER)
                s_cargoRideMounts.push_back({static_cast<unsigned>(number),
                    static_cast<unsigned>(link->parent->s.number), link->name});
            mat4x3 parentTag;
            if (G_DObjGetWorldTagMatrix(link->parent, link->name, parentTag))
            {
                std::fprintf(trace, "L %d %u %s", number, link->parent->s.number,
                    SL_ConvertToString(link->name));
                for (const auto &row : parentTag)
                    vec(row);
                std::fputc('\n', trace);
            }
        }
        if (client->nextValid)
        {
            std::fprintf(trace, "T %d", number);
            trajectory(client->currentState.pos);
            trajectory(client->currentState.apos);
            trajectory(client->nextState.lerp.pos);
            trajectory(client->nextState.lerp.apos);
            std::fputc('\n', trace);
            if (server.s.eType == ET_MG42)
            {
                std::fprintf(trace, "U %d", number);
                vec(server.s.lerp.u.turret.gunAngles);
                vec(client->currentState.u.turret.gunAngles);
                vec(client->nextState.lerp.u.turret.gunAngles);
                std::fputc('\n', trace);
            }
        }
    }
}

void CG_CaptureCargoRideRenderer(const refdef_s *refdef, unsigned renderFrame)
{
    FILE *trace = s_cargoRideTrace;
    if (!trace || refdef->localClientNum != 0 || refdef->time != s_cargoRideRenderTime)
        return;

    std::fprintf(trace, "R %u %d %d %d %.9g %.9g %.9g %.9g %.9g\n", renderFrame, refdef->time, refdef->width,
        refdef->height, refdef->tanHalfFovX, refdef->tanHalfFovY, refdef->viewOffset[0],
        refdef->viewOffset[1], refdef->viewOffset[2]);
    for (unsigned index = 0; index < scene.sceneDObjCount; ++index)
    {
        const GfxSceneEntity &entity = scene.sceneDObj[index];
        if (entity.entnum >= MAX_GENTITIES || !s_cargoRideSubjects[entity.entnum] || !entity.obj)
            continue;
        CG_CargoWriteAnimation(trace, entity.entnum, 'C', entity.obj);
        const auto &placement = entity.placement.base;
        std::fprintf(trace, "P %u %u %.9g %.9g %.9g %.9g %.9g %.9g %.9g",
            entity.entnum, entity.cull.state, placement.origin[0], placement.origin[1],
            placement.origin[2], placement.quat[0], placement.quat[1], placement.quat[2], placement.quat[3]);
        for (unsigned model = 0; model < DObjGetNumModels(entity.obj); ++model)
            std::fprintf(trace, " %s", DObjGetModel(entity.obj, model)->name);
        std::fputc('\n', trace);
        if (!entity.cull.skinnedSurfs.firstSurf)
            continue;
        const DObjAnimMat *bones = DObjGetRotTransArray(entity.obj);
        if (!bones)
            continue;
        for (unsigned bone = 0; bone < entity.obj->numBones; ++bone)
        {
            if (!entity.obj->skel.partBits.skel.testBit(bone))
                continue;
            const char *name = DObjGetBoneName(entity.obj, bone);
            if (!name || (strncmp(name, "j_", 2) && strncmp(name, "tag_", 4)))
                continue;
            const DObjAnimMat &mat = bones[bone];
            std::fprintf(trace, "B %u %u %s %.9g %.9g %.9g %.9g %.9g %.9g %.9g %.9g\n",
                entity.entnum, bone, name, mat.trans[0], mat.trans[1], mat.trans[2],
                mat.quat[0], mat.quat[1], mat.quat[2], mat.quat[3], mat.transWeight);
        }
    }

    for (unsigned index = 0; index < scene.sceneModelCount; ++index)
    {
        const auto &entity = scene.sceneModel[index];
        if (entity.entnum >= MAX_GENTITIES || !s_cargoRideSubjects[entity.entnum] || !entity.model)
            continue;
        const auto &p = entity.placement.base;
        std::fprintf(trace, "M %u %.9g %.9g %.9g %.9g %.9g %.9g %.9g %s\n",
            entity.entnum, p.origin[0], p.origin[1], p.origin[2],
            p.quat[0], p.quat[1], p.quat[2], p.quat[3], entity.model->name);
    }

    // Query unskinned attachment tags with the submitted parent's placement.
    for (const auto &mount : s_cargoRideMounts)
    {
        for (unsigned index = 0; index < scene.sceneDObjCount; ++index)
        {
            const auto &parent = scene.sceneDObj[index];
            if (parent.entnum != mount.parent || !parent.obj)
                continue;
            auto pose = CG_GetEntity(0, mount.parent)->pose;
            const auto &placement = parent.placement.base;
            Vec3Copy(placement.origin, pose.origin);
            mat3x3 axis;
            QuatToAxis(placement.quat, axis);
            AxisToAngles(axis, pose.angles);
            float tagAxis[3][3], origin[3];
            DObj_s *obj = Com_GetClientDObj(mount.parent, 0);
            if (obj == parent.obj && CG_DObjGetWorldTagMatrix(&pose, obj, mount.tag, tagAxis, origin))
            {
                std::fprintf(trace, "J %u %u %.9g %.9g %.9g", mount.child, mount.parent,
                    origin[0], origin[1], origin[2]);
                for (const auto &row : tagAxis)
                    std::fprintf(trace, " %.9g %.9g %.9g", row[0], row[1], row[2]);
                std::fputc('\n', trace);
            }
            break;
        }
    }

    // Skinning only evaluates bones referenced by this frame's surfaces.
    // Query the two authored tags after skinning, without changing submission.
    for (const auto &target : {std::pair<int, unsigned>{s_cargoRideHeli, scr_const.tag_detach},
                               std::pair<int, unsigned>{s_cargoRideCamera, scr_const.tag_player}})
    {
        const auto *cent = CG_GetEntity(0, target.first);
        DObj_s *obj = cent->nextValid ? Com_GetClientDObj(target.first, 0) : nullptr;
        float axis[3][3], origin[3];
        if (!obj || !CG_DObjGetWorldTagMatrix(&cent->pose, obj, target.second, axis, origin))
            continue;
        std::fprintf(trace, "A %d %.9g %.9g %.9g", target.first, origin[0], origin[1], origin[2]);
        for (const auto &row : axis)
            std::fprintf(trace, " %.9g %.9g %.9g", row[0], row[1], row[2]);
        std::fputc('\n', trace);
    }
}

static void CG_CargoAppendActiveAnimLeaves(
    const XAnimTree_s *tree,
    uint32_t infoIndex,
    char *description,
    size_t descriptionSize,
    unsigned int depth,
    unsigned int *leafCount)
{
    if (!tree || !tree->anims || !infoIndex || infoIndex >= 4096 || depth >= 16 || *leafCount >= 4)
        return;

    XAnimInfo *info = GetAnimInfo(infoIndex);
    if (!info->inuse)
        return;
    if (info->children)
    {
        for (uint32_t childIndex = info->children; childIndex && *leafCount < 4;)
        {
            if (childIndex >= 4096)
                break;
            XAnimInfo *child = GetAnimInfo(childIndex);
            const uint32_t nextChildIndex = child->next;
            CG_CargoAppendActiveAnimLeaves(
                tree, childIndex, description, descriptionSize, depth + 1, leafCount);
            childIndex = nextChildIndex;
        }
        return;
    }

    if (info->state.weight <= 0.0001f || info->animIndex >= tree->anims->size)
        return;

    const char *animName = XAnimGetAnimName(tree->anims, info->animIndex);
    if (!animName)
        animName = "<unnamed>";
    bool additive = false;
    for (uint32_t parentIndex = info->parent; parentIndex && parentIndex < 4096;)
    {
        const XAnimInfo *parentInfo = GetAnimInfo(parentIndex);
        if (!parentInfo->inuse || parentInfo->animIndex >= tree->anims->size)
            break;
        if (IsNodeAdditive(&tree->anims->entries[parentInfo->animIndex]))
        {
            additive = true;
            break;
        }
        parentIndex = parentInfo->parent;
    }
    const size_t used = std::strlen(description);
    if (used < descriptionSize)
    {
        Com_sprintf(description + used, (int)(descriptionSize - used), "%s%s@%.8f(old=%.8f,w=%.6f,goal=%.6f,rate=%.6f,add=%u)",
            *leafCount ? "," : "", animName, info->state.currentAnimTime, info->state.oldTime,
            info->state.weight, info->state.goalWeight, info->state.rate, additive ? 1u : 0u);
        ++*leafCount;
    }
}

static bool CG_UsesScriptBlur()
{
    return DB_IsT4CoopSession() || DB_IsIW3CampaignSession();
}

void CG_ResetScriptBlur(int32_t localClientNum)
{
    iassert(localClientNum >= 0 && localClientNum < MAX_LOCAL_CLIENTS);
    s_t4ScriptBlur[localClientNum] = {};
    s_iw4ScriptWaterSheeting[localClientNum] = {};
}

void CG_SetScriptWaterSheeting(int32_t localClientNum, int32_t mode, int32_t durationMilliseconds)
{
    iassert(localClientNum >= 0 && localClientNum < MAX_LOCAL_CLIENTS);
    IW4ScriptWaterSheetingState &effect = s_iw4ScriptWaterSheeting[localClientNum];
    if (mode == 0)
    {
        effect = {};
        return;
    }

    effect.setTime = CG_GetLocalClientGlobals(localClientNum)->time;
    effect.durationMilliseconds = durationMilliseconds < 0 ? 3000 : durationMilliseconds;
    effect.active = true;
}

float CG_GetScriptWaterSheetingFade(int32_t localClientNum)
{
    iassert(localClientNum >= 0 && localClientNum < MAX_LOCAL_CLIENTS);
    IW4ScriptWaterSheetingState &effect = s_iw4ScriptWaterSheeting[localClientNum];
    if (!effect.active)
        return 0.0f;

    if (effect.durationMilliseconds == 0)
        return 0.0f;

    const int32_t elapsed = CG_GetLocalClientGlobals(localClientNum)->time - effect.setTime;
    if (elapsed < 0)
        return 0.0f;
    if (elapsed > effect.durationMilliseconds)
    {
        effect.active = false;
        return 0.0f;
    }

    return static_cast<float>(elapsed) / static_cast<float>(effect.durationMilliseconds);
}

float CG_GetScriptBlurRadius(int32_t localClientNum)
{
    iassert(localClientNum >= 0 && localClientNum < MAX_LOCAL_CLIENTS);
    if (!CG_UsesScriptBlur())
        return 0.0f;

    T4ScriptBlurState &blur = s_t4ScriptBlur[localClientNum];

    if (!blur.active)
        return blur.currentRadius;

    const int32_t time = CG_GetLocalClientGlobals(localClientNum)->time;
    if (time >= blur.endTime)
    {
        blur.currentRadius = blur.targetRadius;
        blur.active = false;
        blur.priority = 0;
        return blur.currentRadius;
    }

    if (time <= blur.startTime)
    {
        blur.currentRadius = blur.startRadius;
        return blur.currentRadius;
    }

    const float fraction = static_cast<float>(time - blur.startTime)
        / static_cast<float>(blur.endTime - blur.startTime);
    blur.currentRadius = blur.startRadius
        + (blur.targetRadius - blur.startRadius) * fraction;
    return blur.currentRadius;
}

void CG_SetScriptBlur(int32_t localClientNum, int32_t durationMilliseconds, float blurRadius, int32_t priority)
{
    iassert(localClientNum >= 0 && localClientNum < MAX_LOCAL_CLIENTS);
    if (!CG_UsesScriptBlur() || durationMilliseconds < 0 || !std::isfinite(blurRadius) || blurRadius < 0.0f
        || priority < 0 || priority > 2)
        return;

    T4ScriptBlurState &blur = s_t4ScriptBlur[localClientNum];
    const float currentRadius = CG_GetScriptBlurRadius(localClientNum);
    if (priority < blur.priority)
        return;

    cg_s *cgameGlob = CG_GetLocalClientGlobals(localClientNum);
    blur.startRadius = currentRadius;
    blur.targetRadius = blurRadius;
    blur.currentRadius = currentRadius;
    blur.startTime = cgameGlob->time;
    blur.endTime = cgameGlob->time + durationMilliseconds;
    blur.priority = priority;
    blur.active = durationMilliseconds > 0;
    if (!blur.active)
    {
        blur.currentRadius = blurRadius;
        blur.priority = 0;
    }
}

float CG_GetScriptDoubleVisionAmount(int32_t localClientNum)
{
    iassert(localClientNum >= 0 && localClientNum < MAX_LOCAL_CLIENTS);
    T4ScriptDoubleVisionState &effect = s_t4ScriptDoubleVision[localClientNum];
    if (effect.endTime <= effect.startTime)
        return effect.currentAmount = effect.targetAmount;

    const int32_t time = CG_GetLocalClientGlobals(localClientNum)->time;
    if (time <= effect.startTime)
        return effect.currentAmount = effect.startAmount;
    if (time >= effect.endTime)
    {
        effect.startAmount = effect.targetAmount;
        effect.currentAmount = effect.targetAmount;
        effect.startTime = effect.endTime;
        return effect.currentAmount;
    }

    const float fraction = static_cast<float>(time - effect.startTime)
        / static_cast<float>(effect.endTime - effect.startTime);
    effect.currentAmount = effect.startAmount
        + (effect.targetAmount - effect.startAmount) * fraction;
    return effect.currentAmount;
}

void CG_SetScriptDoubleVision(int32_t localClientNum, int32_t durationMilliseconds, float amount)
{
    iassert(localClientNum >= 0 && localClientNum < MAX_LOCAL_CLIENTS);
    if (!DB_IsT4CoopSession() || durationMilliseconds < 0 || !std::isfinite(amount) || amount < 0.0f)
        return;

    T4ScriptDoubleVisionState &effect = s_t4ScriptDoubleVision[localClientNum];
    const float currentAmount = CG_GetScriptDoubleVisionAmount(localClientNum);
    const int32_t time = CG_GetLocalClientGlobals(localClientNum)->time;
    effect.startAmount = currentAmount;
    effect.targetAmount = amount;
    effect.currentAmount = currentAmount;
    effect.startTime = time;
    effect.endTime = time + durationMilliseconds;
    if (!durationMilliseconds)
    {
        effect.startAmount = amount;
        effect.currentAmount = amount;
    }
}

static void CG_ApplyT4ScriptCameraTween(cg_s *cgameGlob, int32_t localClientNum)
{
    T4ScriptCameraTweenState &tween = s_t4ScriptCameraTween[localClientNum];
    if (!DB_IsT4CoopSession())
        return;

    if (tween.active)
    {
        if (tween.captureStart)
        {
            if (tween.previousViewValid)
            {
                Vec3Copy(tween.previousOrigin, tween.startOrigin);
                Vec3Copy(tween.previousAngles, tween.startAngles);
            }
            else
            {
                Vec3Copy(cgameGlob->refdef.vieworg, tween.startOrigin);
                Vec3Copy(cgameGlob->refdefViewAngles, tween.startAngles);
            }
            tween.startTime = cgameGlob->time;
            tween.captureStart = false;
        }

        const int32_t elapsed = cgameGlob->time - tween.startTime;
        if (elapsed >= tween.durationMilliseconds)
        {
            tween.active = false;
        }
        else if (elapsed >= 0)
        {
            const float fraction = static_cast<float>(elapsed)
                / static_cast<float>(tween.durationMilliseconds);
            for (int axis = 0; axis < 3; ++axis)
            {
                cgameGlob->refdef.vieworg[axis] = tween.startOrigin[axis]
                    + (cgameGlob->refdef.vieworg[axis] - tween.startOrigin[axis]) * fraction;

                float angleDelta = cgameGlob->refdefViewAngles[axis] - tween.startAngles[axis];
                angleDelta = std::fmod(angleDelta + 180.0f, 360.0f);
                if (angleDelta < 0.0f)
                    angleDelta += 360.0f;
                angleDelta -= 180.0f;
                cgameGlob->refdefViewAngles[axis] = tween.startAngles[axis] + angleDelta * fraction;
            }
            AnglesToAxis(cgameGlob->refdefViewAngles, cgameGlob->refdef.viewaxis);
        }
    }

    Vec3Copy(cgameGlob->refdef.vieworg, tween.previousOrigin);
    Vec3Copy(cgameGlob->refdefViewAngles, tween.previousAngles);
    tween.previousViewValid = true;
}

void CG_StartScriptCameraTween(int32_t localClientNum, int32_t durationMilliseconds)
{
    iassert(localClientNum >= 0 && localClientNum < MAX_LOCAL_CLIENTS);
    if (!DB_IsT4CoopSession() || durationMilliseconds < 0)
        return;

    T4ScriptCameraTweenState &tween = s_t4ScriptCameraTween[localClientNum];
    tween.active = durationMilliseconds > 0;
    tween.captureStart = durationMilliseconds > 0;
    tween.startTime = CG_GetLocalClientGlobals(localClientNum)->time;
    tween.durationMilliseconds = durationMilliseconds;
}

void __cdecl CG_SetDebugOrigin(const float *origin)
{
    if (cl_freemove && cl_freemove->current.integer)
        Vec3Copy(origin, cgArray[0].predictedPlayerState.origin);
}

void __cdecl CG_SetDebugAngles(const float *angles)
{
    if (!cl_freemove || !cl_freemove->current.integer)
        return;

    playerState_s *ps = &cgArray[0].predictedPlayerState;
    ps->delta_angles[0] += angles[0] - cgArray[0].refdefViewAngles[0];
    ps->delta_angles[1] += angles[1] - cgArray[0].refdefViewAngles[1];
    ps->delta_angles[2] += angles[2] - cgArray[0].refdefViewAngles[2];
}
const dvar_t *cg_airstrikeKillCamFov;
const dvar_t *cg_airstrikeKillCamDist;
const dvar_t *cg_airstrikeKillCamCloseXYDist;
const dvar_t *cg_airstrikeKillCamCloseZDist;
const dvar_t *cg_airstrikeKillCamNearBlur;
const dvar_t *cg_airstrikeKillCamFarBlur;
const dvar_t *cg_airstrikeKillCamFarBlurStart;
const dvar_t *cg_airstrikeKillCamFarBlurDist;
const dvar_t *cg_airstrikeKillCamNearBlurStart;
const dvar_t *cg_airstrikeKillCamNearBlurEnd;

void __cdecl TRACK_cg_view()
{
    track_static_alloc_internal(s_testEffect, sizeof(s_testEffect), "s_testEffect", 9);
    track_static_alloc_internal(clientViewParamsArray, sizeof(clientViewParamsArray), "clientViewParamsArray", 10);
}

static void CG_RefreshT4CoopMaterialsAndEffects(int localClientNum, int time)
{
    if (!DB_IsT4CoopSession() || !R_T4Preview_CanConvertT4Effects())
        return;

    // Queued original HUD textures can be registered during the loading-screen
    // render, when their upload must be deferred. Prepare them on the first
    // normal frame before the refresh throttle below, so HUD elements do not
    // draw the temporary 1x1 white placeholder for up to half a second.
    R_T4Preview_PrepareUiMaterials();

    static int nextRefreshTime = 0;
    if (time < nextRefreshTime)
        return;
    nextRefreshTime = time + 500;

    // Server materials can first arrive while the renderer is showing its
    // loading screen. Re-register only original T4 materials after that phase;
    // the first safe-frame preparation above uploads queued source textures.
    for (int configString = CS_SERVER_MATERIALS; configString <= CS_SERVER_MATERIALS_LAST; ++configString)
    {
        const char *materialName = CL_GetConfigString(localClientNum, configString);
        if (materialName && *materialName && DB_T4OatFindMaterial(materialName))
            CG_RegisterServerMaterial(localClientNum, configString);
    }
    // WaW MP still transports script FX through the shared effect-name
    // configstrings. Replace the loading-screen placeholder with the converted
    // original definition as soon as its T4 materials can be uploaded.
    cgs_t *cgs = CG_GetLocalClientStaticGlobals(localClientNum);
#if defined(KISAK_T4_ACTOR_RUNTIME)
    const int effectCount = DB_IsT4CoopSession() ? CS_EFFECT_INDEX_COUNT : CS_EFFECT_NAMES_COUNT;
#else
    const int effectCount = CS_EFFECT_NAMES_COUNT;
#endif
    for (int effectIndex = 1; effectIndex < effectCount; ++effectIndex)
    {
#if defined(KISAK_T4_ACTOR_RUNTIME)
        const int effectConfigString = DB_IsT4CoopSession()
            ? CS_EffectConfigString(effectIndex) : CS_EFFECT_NAMES + effectIndex;
#else
        const int effectConfigString = CS_EFFECT_NAMES + effectIndex;
#endif
        const char *effectName = CL_GetConfigString(localClientNum, effectConfigString);
        if (!effectName || !*effectName || !DB_T4OatFindEffect(effectName))
            continue;
        if (const FxEffectDef *effect = R_T4Preview_GetEffect(effectName))
            cgs->fxs[effectIndex] = effect;
    }
}

void __cdecl CG_FxSetTestPosition()
{
    const cg_s *cgameGlob;

    cgameGlob = CG_GetLocalClientGlobals(0);

    if (cgameGlob->nextSnap)
    {
        Vec3Mad(cgameGlob->refdef.vieworg, 100.0, cgameGlob->refdef.viewaxis[0], s_testEffect[0].pos);
        Com_Printf(
            CON_CHANNEL_FX,
            "\n\nFX Testing position set to: (%f, %f, %f)\n\n",
            s_testEffect[0].pos[0],
            s_testEffect[0].pos[1],
            s_testEffect[0].pos[2]);
    }
}

void __cdecl CG_FxTest()
{
    char *v0; // eax
    const char *v1; // eax

    const cg_s *cgameGlob;

    cgameGlob = CG_GetLocalClientGlobals(0);

    if (cgameGlob->nextSnap)
    {
        if (Cmd_Argc() < 2)
            Com_Printf(CON_CHANNEL_FX, "Must supply filename from base path.  Optional restart time.\n");
        v0 = (char *)Cmd_Argv(1);
        I_strncpyz(s_testEffect[0].name, v0, 64);
        if (I_strncmp(s_testEffect[0].name, "fx/", 3))
        {
            Com_Printf(CON_CHANNEL_FX, "Spawning Fx %s\n", s_testEffect[0].name);
            CG_PlayTestFx(0);
            if (Cmd_Argc() == 3)
            {
                v1 = Cmd_Argv(2);
                s_testEffect[0].respawnTime = (int)(atof(v1) * 1000.0);
            }
            else
            {
                s_testEffect[0].respawnTime = 0;
            }
        }
        else
        {
            Com_PrintError(CON_CHANNEL_ERROR, "Fx path [%s] must not inclue \"fx/\" \n", s_testEffect[0].name);
        }
    }
}

void __cdecl CG_PlayTestFx(int32_t localClientNum)
{
    TestEffect *testEffect; // [esp+8h] [ebp-30h]
    const FxEffectDef *fxDef; // [esp+Ch] [ebp-2Ch]
    int32_t time; // [esp+10h] [ebp-28h]
    float axis[3][3]; // [esp+14h] [ebp-24h] BYREF
    const cg_s *cgameGlob;


    testEffect = &s_testEffect[localClientNum];
    fxDef = FX_Register(testEffect->name);
    axis[0][0] = 0.0;
    axis[0][1] = 0.0;
    axis[0][2] = 1.0;
    axis[1][0] = 1.0;
    axis[1][1] = 0.0;
    axis[1][2] = 0.0;
    axis[2][0] = 0.0;
    axis[2][1] = 1.0;
    axis[2][2] = 0.0;

    cgameGlob = CG_GetLocalClientGlobals(localClientNum);

    time = cgameGlob->time;
    FX_PlayOrientedEffect(localClientNum, fxDef, cgameGlob->time, testEffect->pos, axis);
    testEffect->time = time;
}

double __cdecl CG_GetViewFov(int32_t localClientNum)
{
    float v3; // [esp+Ch] [ebp-2Ch]
    float value; // [esp+10h] [ebp-28h]
    float weaponFov; // [esp+18h] [ebp-20h]
    float posLerp; // [esp+1Ch] [ebp-1Ch]
    int32_t weapIndex; // [esp+24h] [ebp-14h]
    WeaponDef *weapDef; // [esp+2Ch] [ebp-Ch]
    float zoomFrac; // [esp+30h] [ebp-8h]
    float viewFov; // [esp+34h] [ebp-4h]
    float viewFova; // [esp+34h] [ebp-4h]
    const cg_s *cgameGlob;

    iassert(cg_fov);
    iassert(cg_fovScale);
    iassert(cg_fovMin);

    cgameGlob = CG_GetLocalClientGlobals(localClientNum);
    weapIndex = BG_GetViewmodelWeaponIndex(&cgameGlob->predictedPlayerState);
    weapDef = BG_GetWeaponDef(weapIndex);
    if (cgameGlob->predictedPlayerState.pm_type == PM_INTERMISSION)
    {
        viewFov = 90.0;
    }
    else
    {
        viewFov = cg_fov->current.value;
        if (viewFov < 1.0 || viewFov > 160.0)
            MyAssertHandler(
                ".\\cgame_mp\\cg_view_mp.cpp",
                539,
                1,
                "%s\n\t(viewFov) = %g",
                "(viewFov >= 1 && viewFov <= 160)",
                viewFov);
        if (BG_IsAimDownSightWeapon(weapIndex))
        {
            posLerp = cgameGlob->predictedPlayerState.fWeaponPosFrac;
            weaponFov = weapDef->fAdsZoomFov;
            if (posLerp == 1.0)
            {
                viewFov = weaponFov;
            }
            else if (posLerp != 0.0)
            {
                if (cgameGlob->playerEntity.bPositionToADS)
                {
                    zoomFrac = posLerp - (1.0 - weapDef->fAdsZoomInFrac);
                    if (zoomFrac > 0.0)
                        zoomFrac = zoomFrac / weapDef->fAdsZoomInFrac;
                }
                else
                {
                    zoomFrac = posLerp - (1.0 - weapDef->fAdsZoomOutFrac);
                    if (zoomFrac > 0.0)
                        zoomFrac = zoomFrac / weapDef->fAdsZoomOutFrac;
                }
                if (zoomFrac > 0.0)
                    viewFov = viewFov - (viewFov - weaponFov) * zoomFrac;
            }
        }
    }
    if ((cgameGlob->predictedPlayerState.eFlags & 0x300) != 0)
        viewFov = 55.0;
    if (DB_IsIW3CampaignSession()
        && CG_CampaignPrefersThirdPerson(localClientNum)
        && cgameGlob->renderingThirdPerson)
    {
        viewFov *= camera_thirdPersonFovScale->current.value;
    }
    viewFova = viewFov * cg_fovScale->current.value;
    value = cg_fovMin->current.value;
    v3 = value - viewFova;
    if (v3 < 0.0)
        return viewFova;
    else
        return value;
}

void __cdecl CG_ViewRegisterDvars()
{
    DvarLimits min; // [esp+4h] [ebp-10h]
    DvarLimits mina; // [esp+4h] [ebp-10h]
    DvarLimits minb; // [esp+4h] [ebp-10h]
    DvarLimits minc; // [esp+4h] [ebp-10h]
    DvarLimits mind; // [esp+4h] [ebp-10h]
    DvarLimits mine; // [esp+4h] [ebp-10h]
    DvarLimits minf; // [esp+4h] [ebp-10h]
    DvarLimits ming; // [esp+4h] [ebp-10h]
    DvarLimits minh; // [esp+4h] [ebp-10h]
    DvarLimits mini; // [esp+4h] [ebp-10h]
    DvarLimits minj; // [esp+4h] [ebp-10h]
    DvarLimits mink; // [esp+4h] [ebp-10h]
    DvarLimits minl; // [esp+4h] [ebp-10h]
    DvarLimits minm; // [esp+4h] [ebp-10h]
    DvarLimits minn; // [esp+4h] [ebp-10h]
    DvarLimits mino; // [esp+4h] [ebp-10h]
    DvarLimits minp; // [esp+4h] [ebp-10h]
    DvarLimits minq; // [esp+4h] [ebp-10h]
    DvarLimits minr; // [esp+4h] [ebp-10h]

    min.value.max = FLT_MAX;
    min.value.min = 0.0;
    cg_heliKillCamDist = Dvar_RegisterFloat(
        "cg_heliKillCamDist",
        1000.0,
        min,
        DVAR_CHEAT,
        "Helicopter kill camera distance from helicopter.");
    mina.value.max = 160.0f;
    mina.value.min = 0.1f;
    cg_heliKillCamFov = Dvar_RegisterFloat(
        "cg_heliKillCamFov",
        15.0f,
        mina,
        DVAR_CHEAT,
        "Helicopter kill camera field of view.");
    minb.value.max = FLT_MAX;
    minb.value.min = 0.0f;
    cg_heliKillCamZDist = Dvar_RegisterFloat(
        "cg_heliKillCamZDist",
        50.0f,
        minb,
        DVAR_CHEAT,
        "Helicopter kill camera distance above the helicopter.");
    minc.value.max = 10.0f;
    minc.value.min = 4.0f;
    cg_heliKillCamNearBlur = Dvar_RegisterFloat(
        "cg_heliKillCamNearBlur",
        4.0f,
        minc,
        DVAR_CHEAT,
        "Sets the radius of the gaussian blur used by depth of field, in pixels at 640x480");
    mind.value.max = 10.0f;
    mind.value.min = 0.0f;
    cg_heliKillCamFarBlur = Dvar_RegisterFloat(
        "cg_heliKillCamFarBlur",
        2.0f,
        mind,
        DVAR_CHEAT,
        "Sets the radius of the gaussian blur used by depth of field, in pixels at 640x480");
    mine.value.max = FLT_MAX;
    mine.value.min = 0.0f;
    cg_heliKillCamFarBlurStart = Dvar_RegisterFloat(
        "cg_heliKillCamFarBlurStart",
        100.0f,
        mine,
        DVAR_CHEAT,
        "Helicopter kill camera distance above the helicopter.");
    minf.value.max = FLT_MAX;
    minf.value.min = 0.0f;
    cg_heliKillCamFarBlurDist = Dvar_RegisterFloat(
        "cg_heliKillCamFarBlurDist",
        300.0f,
        minf,
        DVAR_CHEAT,
        "Helicopter kill camera distance above the helicopter.");
    ming.value.max = FLT_MAX;
    ming.value.min = 0.0f;
    cg_heliKillCamNearBlurStart = Dvar_RegisterFloat(
        "cg_heliKillCamNearBlurStart",
        0.0f,
        ming,
        DVAR_CHEAT,
        "Helicopter kill camera distance above the helicopter.");
    minh.value.max = 10000.0f;
    minh.value.min = 0.0f;
    cg_heliKillCamNearBlurEnd = Dvar_RegisterFloat(
        "cg_heliKillCamNearBlurEnd",
        100.0f,
        minh,
        DVAR_CHEAT,
        "Helicopter kill camera distance above the helicopter.");
    mini.value.max = 160.0f;
    mini.value.min = 0.1f;
    cg_airstrikeKillCamFov = Dvar_RegisterFloat(
        "cg_airstrikeKillCamFov",
        80.0f,
        mini,
        DVAR_CHEAT,
        "Airstrike kill camera field of view.");
    minj.value.max = FLT_MAX;
    minj.value.min = 0.0f;
    cg_airstrikeKillCamDist = Dvar_RegisterFloat(
        "cg_airstrikeKillCamDist",
        200.0f,
        minj,
        DVAR_CHEAT,
        "Airstrike kill camera distance.");
    mink.value.max = FLT_MAX;
    mink.value.min = 0.0f;
    cg_airstrikeKillCamCloseXYDist = Dvar_RegisterFloat(
        "cg_airstrikeKillCamCloseXYDist",
        24.0f,
        mink,
        DVAR_CHEAT,
        "Airstrike kill camera closest distance in front of the bomb.");
    minl.value.max = FLT_MAX;
    minl.value.min = 0.0f;
    cg_airstrikeKillCamCloseZDist = Dvar_RegisterFloat(
        "cg_airstrikeKillCamCloseZDist",
        24.0f,
        minl,
        DVAR_CHEAT,
        "Airstrike kill camera closest distance above the target.");
    minm.value.max = 10.0f;
    minm.value.min = 4.0f;
    cg_airstrikeKillCamNearBlur = Dvar_RegisterFloat(
        "cg_airstrikeKillCamNearBlur",
        4.0f,
        minm,
        DVAR_CHEAT,
        "Sets the radius of the gaussian blur used by depth of field, in pixels at 640x480");
    minn.value.max = 10.0f;
    minn.value.min = 0.0f;
    cg_airstrikeKillCamFarBlur = Dvar_RegisterFloat(
        "cg_airstrikeKillCamFarBlur",
        2.0f,
        minn,
        DVAR_CHEAT,
        "Sets the radius of the gaussian blur used by depth of field, in pixels at 640x480");
    mino.value.max = FLT_MAX;
    mino.value.min = 0.0f;
    cg_airstrikeKillCamFarBlurStart = Dvar_RegisterFloat(
        "cg_airstrikeKillCamFarBlurStart",
        100.0f,
        mino,
        DVAR_CHEAT,
        "Airstrike kill camera distance above the airplane.");
    minp.value.max = FLT_MAX;
    minp.value.min = 0.0f;
    cg_airstrikeKillCamFarBlurDist = Dvar_RegisterFloat(
        "cg_airstrikeKillCamFarBlurDist",
        300.0f,
        minp,
        DVAR_CHEAT,
        "Airstrike kill camera distance above the airplane.");
    minq.value.max = FLT_MAX;
    minq.value.min = 0.0f;
    cg_airstrikeKillCamNearBlurStart = Dvar_RegisterFloat(
        "cg_airstrikeKillCamNearBlurStart",
        0.0f,
        minq,
        DVAR_CHEAT,
        "Airstrike kill camera distance above the airplane.");
    minr.value.max = 10000.0f;
    minr.value.min = 0.0f;
    cg_airstrikeKillCamNearBlurEnd = Dvar_RegisterFloat(
        "cg_airstrikeKillCamNearBlurEnd",
        100.0f,
        minr,
        DVAR_CHEAT,
        "Airstrike kill camera distance above the airplane.");
}

void __cdecl CG_UpdateHelicopterKillCam(int32_t localClientNum)
{
    float scale; // [esp+0h] [ebp-70h]
    float *v2; // [esp+18h] [ebp-58h]
    float *v3; // [esp+1Ch] [ebp-54h]
    float delta[3]; // [esp+3Ch] [ebp-34h] BYREF
    float origin[3]; // [esp+48h] [ebp-28h] BYREF
    float right[3]; // [esp+58h] [ebp-18h] BYREF
    float distance; // [esp+64h] [ebp-Ch]
    centity_s *centHelicopter; // [esp+68h] [ebp-8h]
    centity_s *centTarget; // [esp+6Ch] [ebp-4h]
    cg_s *cgameGlob;

    cgameGlob = CG_GetLocalClientGlobals(localClientNum);

    iassert(cgameGlob->predictedPlayerState.killCamEntity != ENTITYNUM_NONE);
    iassert(cgameGlob->inKillCam);

    centHelicopter = CG_GetEntity(localClientNum, cgameGlob->predictedPlayerState.killCamEntity);
    if (!centHelicopter->nextValid)
        MyAssertHandler(".\\cgame_mp\\cg_view_mp.cpp", 945, 0, "%s", "centHelicopter->nextValid");
    if (centHelicopter->pose.eType != ET_HELICOPTER)
        MyAssertHandler(".\\cgame_mp\\cg_view_mp.cpp", 946, 0, "%s", "centHelicopter->pose.eType == ET_HELICOPTER");
    centTarget = CG_GetEntity(localClientNum, cgameGlob->clientNum);
    if (centTarget->pose.eType != ET_PLAYER)
        MyAssertHandler(".\\cgame_mp\\cg_view_mp.cpp", 949, 0, "%s", "centTarget->pose.eType == ET_PLAYER");
    origin[0] = centHelicopter->pose.origin[0];
    origin[1] = centHelicopter->pose.origin[1];
    origin[2] = centHelicopter->pose.origin[2];
    origin[2] = origin[2] + cg_heliKillCamZDist->current.value;
    Vec3Sub(centTarget->pose.origin, origin, delta);
    distance = Vec3Normalize(delta);
    if (distance <= 0.0)
        MyAssertHandler(".\\cgame_mp\\cg_view_mp.cpp", 955, 0, "%s", "distance > 0.0f");
    Vec3Cross(up, delta, right);
    Vec3Normalize(right);
    v3 = cgameGlob->refdef.viewaxis[1];
    cgameGlob->refdef.viewaxis[1][0] = right[0];
    v3[1] = right[1];
    v3[2] = right[2];
    v2 = cgameGlob->refdef.viewaxis[0];
    cgameGlob->refdef.viewaxis[0][0] = delta[0];
    v2[1] = delta[1];
    v2[2] = delta[2];
    Vec3Cross(cgameGlob->refdef.viewaxis[0], cgameGlob->refdef.viewaxis[1], cgameGlob->refdef.viewaxis[2]);
    Vec3Normalize(cgameGlob->refdef.viewaxis[2]);
    scale = -cg_heliKillCamDist->current.value;
    Vec3Mad(origin, scale, delta, origin);
    Vec3Copy(origin, cgameGlob->refdef.vieworg);
    CG_UpdateHelicopterKillCamDof(distance, &cgameGlob->refdef.dof);
    AxisToAngles(cgameGlob->refdef.viewaxis, cgameGlob->refdefViewAngles);
    CG_UpdateFov(localClientNum, cg_heliKillCamFov->current.value);
}

void __cdecl CG_UpdateFov(int32_t localClientNum, float fov_x)
{
    float dxDzAtDefaultAspectRatio; // [esp+0h] [ebp-1Ch]
    float dxDz; // [esp+8h] [ebp-14h]
    float dyDz; // [esp+18h] [ebp-4h]

    cg_s *cgameGlob;
    cgs_t *cgs;

    cgameGlob = CG_GetLocalClientGlobals(localClientNum);
    cgs = CG_GetLocalClientStaticGlobals(localClientNum);

    dxDzAtDefaultAspectRatio = tan(DEG2RAD(fov_x) * 0.5);
    dyDz = dxDzAtDefaultAspectRatio * 0.75;
    dxDz = dyDz * cgs->viewAspect;
    cgameGlob->refdef.tanHalfFovX = dxDz;
    cgameGlob->refdef.tanHalfFovY = dyDz;
    //cgameGlob->zoomSensitivity = dxDzAtDefaultAspectRatio / 0.6370702385902405;
    // LWSS: this was pre-computed for 65, but i'm changing it to match SP and other versions
    cgameGlob->zoomSensitivity = dxDzAtDefaultAspectRatio / tan(DEG2RAD(cg_fov->current.value) * 0.5f);
}

void __cdecl CG_UpdateHelicopterKillCamDof(float distance, GfxDepthOfField *dof)
{
    dof->nearBlur = cg_heliKillCamNearBlur->current.value;
    dof->farBlur = cg_heliKillCamFarBlur->current.value;
    dof->nearStart = cg_heliKillCamNearBlurStart->current.value;
    dof->nearEnd = cg_heliKillCamDist->current.value + distance - cg_heliKillCamNearBlurEnd->current.value;
    dof->farStart = cg_heliKillCamDist->current.value + distance + cg_heliKillCamFarBlurStart->current.value;
    dof->farEnd = cg_heliKillCamDist->current.value
        + distance
        + cg_heliKillCamFarBlurStart->current.value
        + cg_heliKillCamFarBlurDist->current.value;
}

void __cdecl CG_UpdateAirstrikeKillCam(int32_t localClientNum)
{
    float scale; // [esp+0h] [ebp-60h]
    centity_s* centBomb; // [esp+34h] [ebp-2Ch]
    float bombOrigin[3]; // [esp+38h] [ebp-28h] BYREF
    float delta[3]; // [esp+44h] [ebp-1Ch] BYREF
    cg_s* cgameGlob; // [esp+50h] [ebp-10h]
    float projectedDistance; // [esp+54h] [ebp-Ch]
    float distance; // [esp+58h] [ebp-8h]
    centity_s* centTarget; // [esp+5Ch] [ebp-4h]

    cgameGlob = CG_GetLocalClientGlobals(localClientNum);

    iassert(cgameGlob->predictedPlayerState.killCamEntity != ENTITYNUM_NONE);
    iassert(cgameGlob->inKillCam);
    centBomb = CG_GetEntity(localClientNum, cgameGlob->predictedPlayerState.killCamEntity);
    iassert(centBomb->nextValid);
    centTarget = CG_GetEntity(localClientNum, cgameGlob->clientNum);
    iassert(centTarget->pose.eType == ET_PLAYER);
    bombOrigin[0] = centBomb->pose.origin[0];
    bombOrigin[1] = centBomb->pose.origin[1];
    bombOrigin[2] = centBomb->pose.origin[2];
    AnglesToAxis(centBomb->pose.angles, cgameGlob->refdef.viewaxis);
    Vec3Sub(centTarget->pose.origin, bombOrigin, delta);
    if (bombOrigin[2] < centTarget->pose.origin[2] + cg_airstrikeKillCamCloseZDist->current.value)
        bombOrigin[2] = centTarget->pose.origin[2] + cg_airstrikeKillCamCloseZDist->current.value;
    Vec3Sub(centTarget->pose.origin, bombOrigin, delta);
    projectedDistance = Vec3Dot(delta, cgameGlob->refdef.viewaxis[0]);
    if (projectedDistance < 0.0)
    {
        delta[0] = 0.0;
        delta[1] = 0.0;
    }
    Vec3Normalize(delta);
    Vec3Cross(delta, cgameGlob->refdef.viewaxis[1], cgameGlob->refdef.viewaxis[2]);
    Vec3Normalize(cgameGlob->refdef.viewaxis[2]);
    Vec3Cross(cgameGlob->refdef.viewaxis[1], cgameGlob->refdef.viewaxis[2], cgameGlob->refdef.viewaxis[0]);
    Vec3Normalize(cgameGlob->refdef.viewaxis[0]);
    scale = -cg_airstrikeKillCamDist->current.value;
    Vec3Mad(bombOrigin, scale, cgameGlob->refdef.viewaxis[0], cgameGlob->refdef.vieworg);
    Vec3Sub(centTarget->pose.origin, cgameGlob->refdef.vieworg, delta);
    distance = Vec3Normalize(delta);
    CG_UpdateAirstrikeKillCamDof(distance, &cgameGlob->refdef.dof);
    AxisToAngles(*(const mat3x3*)cgameGlob->refdef.viewaxis, cgameGlob->refdefViewAngles);
    CG_ShakeCamera(localClientNum);
    CG_PerturbCamera(cgameGlob);
    CG_UpdateFov(localClientNum, cg_airstrikeKillCamFov->current.value);
}

void __cdecl CG_UpdateAirstrikeKillCamDof(float distance, GfxDepthOfField *dof)
{
    dof->nearBlur = cg_airstrikeKillCamNearBlur->current.value;
    dof->farBlur = cg_airstrikeKillCamFarBlur->current.value;
    dof->nearStart = cg_airstrikeKillCamNearBlurStart->current.value;
    dof->nearEnd = distance - cg_airstrikeKillCamNearBlurEnd->current.value;
    dof->farStart = distance + cg_airstrikeKillCamFarBlurStart->current.value;
    dof->farEnd = distance
        + cg_airstrikeKillCamFarBlurStart->current.value
        + cg_airstrikeKillCamFarBlurDist->current.value;
}

void __cdecl CG_InitView(int32_t localClientNum)
{
    float zfar; // [esp+0h] [ebp-8h]
    cg_s *cgameGlob;

    cgameGlob = CG_GetLocalClientGlobals(localClientNum);

    CG_UpdateThirdPerson(localClientNum);
    CG_UpdateViewOffset(localClientNum);
    CG_PredictPlayerState(localClientNum);
    CG_UpdateViewWeaponAnim(localClientNum);
    CG_CalcViewValues(localClientNum);
    FX_SetNextUpdateTime(localClientNum, cgameGlob->time);
    zfar = R_GetFarPlaneDist();
    FX_SetNextUpdateCamera(localClientNum, &cgameGlob->refdef, zfar);
}

void __cdecl CG_CalcViewValues(int32_t localClientNum)
{
    float f; // [esp+40h] [ebp-10h]
    float uiBlurRadius; // [esp+48h] [ebp-8h]
    cg_s *cgameGlob;

    cgameGlob = CG_GetLocalClientGlobals(localClientNum);

    cgameGlob->refdef.zNear = 0.0;
    cgameGlob->refdef.time = cgameGlob->time;
    cgameGlob->refdef.localClientNum = localClientNum;
    uiBlurRadius = CL_GetMenuBlurRadius(localClientNum);
    const float scriptBlurRadius = CG_GetScriptBlurRadius(localClientNum);
    cgameGlob->refdef.blurRadius = sqrt(uiBlurRadius * uiBlurRadius
        + cgDC[localClientNum].blurRadiusOut * cgDC[localClientNum].blurRadiusOut
        + scriptBlurRadius * scriptBlurRadius);
    CG_VisionSetApplyToRefdef(localClientNum);
    if (cgameGlob->cubemapShot)
    {
        CG_CalcCubemapViewValues(cgameGlob);
    }
    else
    {
        CG_CalcVrect(localClientNum);
        if (cgameGlob->predictedPlayerState.pm_type == PM_INTERMISSION)
        {
            cgameGlob->refdef.vieworg[0] = cgameGlob->predictedPlayerState.origin[0];
            cgameGlob->refdef.vieworg[1] = cgameGlob->predictedPlayerState.origin[1];
            cgameGlob->refdef.vieworg[2] = cgameGlob->predictedPlayerState.origin[2];
            cgameGlob->refdefViewAngles[0] = cgameGlob->predictedPlayerState.viewangles[0];
            cgameGlob->refdefViewAngles[1] = cgameGlob->predictedPlayerState.viewangles[1];
            cgameGlob->refdefViewAngles[2] = cgameGlob->predictedPlayerState.viewangles[2];
            AnglesToAxis(cgameGlob->refdefViewAngles, cgameGlob->refdef.viewaxis);
            CG_CalcFov(localClientNum);
        }
        else if (CG_VehLocalClientUsingVehicle(localClientNum))
        {
            CalcViewValuesVehicle(localClientNum);
        }
        else if (CG_HelicopterKillCamEnabled(localClientNum))
        {
            CG_UpdateHelicopterKillCam(localClientNum);
        }
        else if (CG_AirstrikeKillCamEnabled(localClientNum))
        {
            CG_UpdateAirstrikeKillCam(localClientNum);
        }
        else
        {
            cgameGlob->fBobCycle = BG_GetBobCycle(&cgameGlob->predictedPlayerState);
            cgameGlob->xyspeed = BG_GetSpeed(&cgameGlob->predictedPlayerState, cgameGlob->time);

            cgameGlob->refdef.vieworg[0] = cgameGlob->predictedPlayerState.origin[0];
            cgameGlob->refdef.vieworg[1] = cgameGlob->predictedPlayerState.origin[1];
            cgameGlob->refdef.vieworg[2] = cgameGlob->predictedPlayerState.origin[2];

            if (!cgameGlob->playerTeleported
                && (cgameGlob->nextSnap->ps.pm_type == PM_NORMAL
                    || cgameGlob->nextSnap->ps.pm_type == PM_NOCLIP
                    || cgameGlob->nextSnap->ps.pm_type == PM_UFO))
            {
                CG_SmoothCameraZ(cgameGlob);
            }

            cgameGlob->lastVieworg[0] = cgameGlob->refdef.vieworg[0];
            cgameGlob->lastVieworg[1] = cgameGlob->refdef.vieworg[1];
            cgameGlob->lastVieworg[2] = cgameGlob->refdef.vieworg[2];

            // Match CoD4 SP's linked view roll calculation using replicated link angles.
            if (DB_IsIW4CampaignSession()
                && cgameGlob->predictedPlayerState.pm_type == PM_NORMAL_LINKED
                && (cgameGlob->predictedPlayerState.eFlags & 0x20300) == 0
                && (cgameGlob->predictedPlayerState.pm_flags & 0x1000000) == 0)
            {
                float linkAxis[3][3], inverseLink[3][3], viewAxis[3][3], relative[3][3], angles[3];
                AnglesToAxis(cgameGlob->predictedPlayerState.campaignLinkAngles, linkAxis);
                MatrixTranspose(linkAxis, inverseLink);
                AnglesToAxis(cgameGlob->predictedPlayerState.viewangles, viewAxis);
                MatrixMultiply(viewAxis, inverseLink, relative);
                AxisToAngles(relative, angles);
                cgameGlob->predictedPlayerState.viewangles[2] = -angles[2];
            }
            cgameGlob->refdefViewAngles[0] = cgameGlob->predictedPlayerState.viewangles[0];
            cgameGlob->refdefViewAngles[1] = cgameGlob->predictedPlayerState.viewangles[1];
            cgameGlob->refdefViewAngles[2] = cgameGlob->predictedPlayerState.viewangles[2];

            // Native CoD4 SP does not apply prediction-error decay while the
            // player is linked. The linked origin already follows its
            // scripted parent; decaying a stale free-movement correction
            // here pulls the rendered camera away from that attachment.
            const bool campaignLinkedPlayer = (DB_IsIW3CampaignSession() || DB_IsIW4CampaignSession())
                && (cgameGlob->predictedPlayerState.pm_type == PM_NORMAL_LINKED
                    || cgameGlob->predictedPlayerState.pm_type == PM_DEAD_LINKED);
            if (!campaignLinkedPlayer && cg_errorDecay->current.value > 0.0)
            {
                f = (cg_errorDecay->current.value - (double)(cgameGlob->time - cgameGlob->predictedErrorTime))
                    / cg_errorDecay->current.value;
                if (f <= 0.0 || f >= 1.0)
                    cgameGlob->predictedErrorTime = 0;
                else
                    Vec3Mad(cgameGlob->refdef.vieworg, f, cgameGlob->predictedError, cgameGlob->refdef.vieworg);
            }
            CG_CalcTurretViewValues(localClientNum);

            if (!cgameGlob->renderingThirdPerson)
                CG_OffsetFirstPersonView(cgameGlob);

            CG_ShakeCamera(localClientNum);

            // WaW's SetDoubleVision client path ramps a scalar envelope and
            // derives two oscillating view components from it. Apply those
            // components after the authored view offset, before building the
            // view axis, so the cinematic effect follows first-person links.
            if (DB_IsT4CoopSession())
            {
                const float amount = CG_GetScriptDoubleVisionAmount(localClientNum);
                if (amount > 0.0f)
                {
                    const float phase = static_cast<float>(cgameGlob->time) * 0.001f * 1.7f;
                    const float amplitude = amount * 0.08f;
                    cgameGlob->refdefViewAngles[0] += sinf(phase) * amplitude;
                    cgameGlob->refdefViewAngles[1] += cosf(phase * 0.91f) * amplitude;
                }
            }

            AnglesToAxis(cgameGlob->refdefViewAngles, cgameGlob->refdef.viewaxis);
            CG_ApplyViewAnimation(localClientNum);

            if (cgameGlob->renderingThirdPerson)
                CG_OffsetThirdPersonView(cgameGlob);

            CG_PerturbCamera(cgameGlob);
            CG_CalcFov(localClientNum);
        }
    }
    CG_CorrectCampaignLinkedCamera(cgameGlob);
    CG_ApplyT4ScriptCameraTween(cgameGlob, localClientNum);
#if defined(KISAK_UNIFIED_T5_PROVIDER)
    if (localClientNum == 0 && CG_GetLocalClientStaticGlobals(0)->jsgT5Tdm)
    {
        const dvar_s *diagnostics = Dvar_FindVar("iw3_inputDiagnostics");
        static int nextSampleTime = 0;
        if (diagnostics && diagnostics->type == DVAR_TYPE_BOOL && diagnostics->current.enabled
            && cgameGlob->time >= nextSampleTime && cgameGlob->nextSnap)
        {
            nextSampleTime = cgameGlob->time + 250;
            const auto &server = cgameGlob->nextSnap->ps;
            const auto &pred = cgameGlob->predictedPlayerState;
            Com_Printf(CON_CHANNEL_CLIENT,
                "JSG T5 camera: time=%d pm=%d flags=%x controller=%d server=[%.2f %.2f %.2f] "
                "pred=[%.2f %.2f %.2f] eye=[%.2f %.2f %.2f] angles=[%.2f %.2f %.2f]\n",
                cgameGlob->time, server.pm_type, server.pm_flags, server.jsgController,
                server.origin[0], server.origin[1], server.origin[2],
                pred.origin[0], pred.origin[1], pred.origin[2],
                cgameGlob->refdef.vieworg[0], cgameGlob->refdef.vieworg[1], cgameGlob->refdef.vieworg[2],
                cgameGlob->refdefViewAngles[0], cgameGlob->refdefViewAngles[1], cgameGlob->refdefViewAngles[2]);
        }
    }
#endif
    if (localClientNum == 0 && DB_IsT4WorldSession())
    {
        R_T4Preview_SetPlayerCamera(
            cgameGlob->refdef.vieworg,
            cgameGlob->refdef.viewaxis,
            cgameGlob->refdef.tanHalfFovY);
    }
    if (localClientNum == 0 && DB_IsIW4CampaignSession())
    {
        const dvar_s *diagnostics = Dvar_FindVar("iw4_campaignPlayerDiagnostics");
        if (diagnostics && diagnostics->type == DVAR_TYPE_BOOL && diagnostics->current.enabled)
        {
            static int nextIW4CampaignCameraLogTime = 0;
            static unsigned int iw4CampaignCameraSamples = 0;
            if (cgameGlob->time >= nextIW4CampaignCameraLogTime && iw4CampaignCameraSamples < 120)
            {
                ++iw4CampaignCameraSamples;
                nextIW4CampaignCameraLogTime = cgameGlob->time + 500;
                const playerState_s &ps = cgameGlob->predictedPlayerState;
                const CampaignLinkedCameraTrace &linkTrace = s_campaignLinkedCameraTrace[localClientNum];
                Com_Printf(CON_CHANNEL_CLIENT,
                    "IW4 campaign rendered camera sample %u: clientTime=%d snap=%d..%d pmType=%d pmFlags=0x%x ground=%u player=[%.2f %.2f %.2f] velocity=[%.2f %.2f %.2f] psAngles=[%.2f %.2f %.2f] view=[%.2f %.2f %.2f] viewAngles=[%.2f %.2f %.2f] viewHeight=%.1f viewlocked=0x%x linkedTagValid=%d linkedTagCorrected=%d tagOrigin=[%.2f %.2f %.2f] expectedView=[%.2f %.2f %.2f].\n",
                    iw4CampaignCameraSamples, cgameGlob->time,
                    cgameGlob->snap ? cgameGlob->snap->serverTime : -1,
                    cgameGlob->nextSnap ? cgameGlob->nextSnap->serverTime : -1,
                    ps.pm_type, ps.pm_flags, ps.groundEntityNum,
                    ps.origin[0], ps.origin[1], ps.origin[2],
                    ps.velocity[0], ps.velocity[1], ps.velocity[2],
                    ps.viewangles[0], ps.viewangles[1], ps.viewangles[2],
                    cgameGlob->refdef.vieworg[0], cgameGlob->refdef.vieworg[1], cgameGlob->refdef.vieworg[2],
                    cgameGlob->refdefViewAngles[0], cgameGlob->refdefViewAngles[1], cgameGlob->refdefViewAngles[2],
                    ps.viewHeightCurrent, ps.viewlocked_entNum,
                    linkTrace.valid, linkTrace.corrected,
                    linkTrace.tagOrigin[0], linkTrace.tagOrigin[1], linkTrace.tagOrigin[2],
                    linkTrace.expectedView[0], linkTrace.expectedView[1], linkTrace.expectedView[2]);
            }
        }
    }
    if (localClientNum == 0 && DB_IsIW3CampaignSession()
        && Dvar_GetBool("iw3_campaignIntroDiagnostics"))
    {
        static int nextCampaignCameraLogTime = 0;
        if (cgameGlob->time >= nextCampaignCameraLogTime)
        {
            nextCampaignCameraLogTime = cgameGlob->time + 2500;
            centity_s *cameraEnt = CG_GetEntity(localClientNum, 2031);
            DObj_s *cameraObj = cameraEnt->nextValid
                ? Com_GetClientDObj(cameraEnt->nextState.number, localClientNum)
                : nullptr;
            float tagPlayerOrigin[3]{};
            const bool hasTagPlayer = cameraObj
                && CG_DObjGetWorldTagPos(&cameraEnt->pose, cameraObj, scr_const.tag_player, tagPlayerOrigin);
            Com_Printf(CON_CHANNEL_CLIENT,
                "Crew Expendable rendered camera: time %d pm_type %d player [%.1f %.1f %.1f] view [%.1f %.1f %.1f] angles [%.1f %.1f %.1f] viewlocked 0x%x entity %u; cameraEntity 2031 valid %u type %u model %u flags 0x%x pose [%.1f %.1f %.1f] DObj %s tag_player %s [%.1f %.1f %.1f].\n",
                cgameGlob->time, cgameGlob->predictedPlayerState.pm_type,
                cgameGlob->predictedPlayerState.origin[0], cgameGlob->predictedPlayerState.origin[1],
                cgameGlob->predictedPlayerState.origin[2], cgameGlob->refdef.vieworg[0],
                cgameGlob->refdef.vieworg[1], cgameGlob->refdef.vieworg[2],
                cgameGlob->refdefViewAngles[0], cgameGlob->refdefViewAngles[1],
                cgameGlob->refdefViewAngles[2], cgameGlob->predictedPlayerState.eFlags & 0x300,
                cgameGlob->predictedPlayerState.viewlocked_entNum, cameraEnt->nextValid ? 1u : 0u,
                cameraEnt->nextState.eType, cameraEnt->nextState.index.brushmodel,
                cameraEnt->nextState.lerp.eFlags,
                cameraEnt->pose.origin[0], cameraEnt->pose.origin[1], cameraEnt->pose.origin[2],
                cameraObj ? "present" : "missing", hasTagPlayer ? "present" : "missing",
                tagPlayerOrigin[0], tagPlayerOrigin[1], tagPlayerOrigin[2]);
        }
    }
    if (localClientNum == 0 && DB_IsIW3CampaignSession()
        && !I_stricmp(Dvar_GetString("mapname"), "cargoship")
        && Dvar_GetBool("iw3_campaignMotionDiagnostics"))
    {
        static int nextCargoMotionSampleTime = 0;
        if (cgameGlob->time >= nextCargoMotionSampleTime
            && cgameGlob->snap && cgameGlob->nextSnap)
        {
            nextCargoMotionSampleTime = cgameGlob->time + 1000;
            const int snapTime = cgameGlob->snap->serverTime;
            const int nextSnapTime = cgameGlob->nextSnap->serverTime;
            const int snapshotSpan = nextSnapTime - snapTime;
            const float interpolation = snapshotSpan > 0
                ? (float)(cgameGlob->time - snapTime) / (float)snapshotSpan
                : 0.0f;
            centity_s *cameraEnt = CG_GetEntity(localClientNum, 2031);
            DObj_s *cameraObj = cameraEnt->nextValid
                ? Com_GetClientDObj(cameraEnt->nextState.number, localClientNum)
                : nullptr;
            float tagPlayerOrigin[3]{};
            float playerCameraDelta[3]{};
            const bool hasTagPlayer = cameraObj
                && CG_DObjGetWorldTagPos(&cameraEnt->pose, cameraObj, scr_const.tag_player, tagPlayerOrigin);
            float playerCameraDistance = -1.0f;
            if (hasTagPlayer)
            {
                Vec3Sub(cgameGlob->predictedPlayerState.origin, tagPlayerOrigin, playerCameraDelta);
                playerCameraDistance = Vec3Length(playerCameraDelta);
            }
            centity_s *heliEnt = CG_GetEntity(localClientNum, 2030);
            Com_Printf(CON_CHANNEL_CLIENT,
                "Cargo motion t=%d snap=%d..%d span=%d interp=%.3f frameMs=%d psSnap=[%.1f %.1f %.1f] psNext=[%.1f %.1f %.1f] player=[%.1f %.1f %.1f] view=[%.1f %.1f %.1f] camera2031=%s tag_player=%s[%.1f %.1f %.1f] playerTagDist=%.2f heli2030=%s[%.1f %.1f %.1f].\n",
                cgameGlob->time, snapTime, nextSnapTime, snapshotSpan,
                interpolation, cgameGlob->frametime,
                cgameGlob->snap->ps.origin[0], cgameGlob->snap->ps.origin[1],
                cgameGlob->snap->ps.origin[2], cgameGlob->nextSnap->ps.origin[0],
                cgameGlob->nextSnap->ps.origin[1], cgameGlob->nextSnap->ps.origin[2],
                cgameGlob->predictedPlayerState.origin[0], cgameGlob->predictedPlayerState.origin[1],
                cgameGlob->predictedPlayerState.origin[2], cgameGlob->refdef.vieworg[0],
                cgameGlob->refdef.vieworg[1], cgameGlob->refdef.vieworg[2],
                cameraObj ? "present" : "missing", hasTagPlayer ? "present" : "missing",
                tagPlayerOrigin[0], tagPlayerOrigin[1], tagPlayerOrigin[2], playerCameraDistance,
                heliEnt->nextValid ? "present" : "missing", heliEnt->pose.origin[0],
                heliEnt->pose.origin[1], heliEnt->pose.origin[2]);

            for (unsigned int i = 0; i < 7; ++i)
            {
                const unsigned int entnum = 2021 + i;
                centity_s *crewEnt = CG_GetEntity(localClientNum, entnum);
                DObj_s *serverObj = com_sv_running && com_sv_running->current.enabled
                    ? Com_GetServerDObj(entnum)
                    : nullptr;
                DObj_s *clientObj = crewEnt->nextValid
                    ? Com_GetClientDObj(entnum, localClientNum)
                    : nullptr;
                XAnimTree_s *serverTree = serverObj ? DObjGetTree(serverObj) : nullptr;
                XAnimTree_s *clientTree = clientObj ? DObjGetTree(clientObj) : nullptr;
                char serverAnimNames[256]{};
                char clientAnimNames[256]{};
                unsigned int serverLeafCount = 0;
                unsigned int clientLeafCount = 0;
                if (serverTree)
                    CG_CargoAppendActiveAnimLeaves(serverTree, serverTree->children,
                        serverAnimNames, sizeof(serverAnimNames), 0, &serverLeafCount);
                if (clientTree)
                    CG_CargoAppendActiveAnimLeaves(clientTree, clientTree->children,
                        clientAnimNames, sizeof(clientAnimNames), 0, &clientLeafCount);
                Com_Printf(CON_CHANNEL_CLIENT,
                    "Cargo crew %u valid=%u type=%u posType=%u current=[%.1f %.1f %.1f] next=[%.1f %.1f %.1f] rendered=[%.1f %.1f %.1f] serverClips=%s clientClips=%s.\n",
                    entnum, crewEnt->nextValid ? 1u : 0u, crewEnt->nextState.eType,
                    crewEnt->nextState.lerp.pos.trType,
                    crewEnt->currentState.pos.trBase[0], crewEnt->currentState.pos.trBase[1],
                    crewEnt->currentState.pos.trBase[2], crewEnt->nextState.lerp.pos.trBase[0],
                    crewEnt->nextState.lerp.pos.trBase[1], crewEnt->nextState.lerp.pos.trBase[2],
                    crewEnt->pose.origin[0], crewEnt->pose.origin[1], crewEnt->pose.origin[2],
                    serverAnimNames[0] ? serverAnimNames : "<none>",
                    clientAnimNames[0] ? clientAnimNames : "<none>");
            }
        }
    }
}

void __cdecl CG_OffsetThirdPersonView(cg_s *cgameGlob)
{
    float scale; // [esp+0h] [ebp-80h]
    float thirdPersonAngle;
    float v2; // [esp+Ch] [ebp-74h]
    float v3; // [esp+10h] [ebp-70h]
    float v4; // [esp+18h] [ebp-68h]
    float right[3]; // [esp+28h] [ebp-58h] BYREF
    float view[3]; // [esp+34h] [ebp-4Ch] BYREF
    float forward[3]; // [esp+40h] [ebp-40h] BYREF
    float focusDist; // [esp+4Ch] [ebp-34h]
    float focusAngles[3]; // [esp+50h] [ebp-30h] BYREF
    float up[3]; // [esp+5Ch] [ebp-24h] BYREF
    float viewAngles[3]; // [esp+68h] [ebp-18h] BYREF
    float focusPoint[3]; // [esp+74h] [ebp-Ch] BYREF

    cgameGlob->refdef.vieworg[2] = cgameGlob->refdef.vieworg[2] + cgameGlob->predictedPlayerState.viewHeightCurrent;
    viewAngles[0] = cgameGlob->refdefViewAngles[0];
    viewAngles[1] = cgameGlob->refdefViewAngles[1];
    viewAngles[2] = cgameGlob->refdefViewAngles[2];
    focusAngles[0] = cgameGlob->refdefViewAngles[0];
    focusAngles[1] = cgameGlob->refdefViewAngles[1];
    focusAngles[2] = cgameGlob->refdefViewAngles[2];
    if (cgameGlob->predictedPlayerState.pm_type >= PM_DEAD)
    {
        focusAngles[1] = (float)cgameGlob->predictedPlayerState.stats[STAT_DEAD_YAW];
        viewAngles[1] = (float)cgameGlob->predictedPlayerState.stats[STAT_DEAD_YAW];
    }
    if (focusAngles[0] > 45.0)
        focusAngles[0] = 45.0;
    AngleVectors(focusAngles, forward, 0, 0);
    Vec3Mad(cgameGlob->refdef.vieworg, 512.0, forward, focusPoint);
    view[0] = cgameGlob->refdef.vieworg[0];
    view[1] = cgameGlob->refdef.vieworg[1];
    view[2] = cgameGlob->refdef.vieworg[2];
    view[2] = view[2] + 8.0;
    viewAngles[0] = viewAngles[0] * 0.5;
    thirdPersonAngle = cg_thirdPersonAngle->current.value;
    if (DB_IsIW3CampaignSession()
        && CG_CampaignPrefersThirdPerson(cgameGlob->localClientNum)
        && cgameGlob->predictedPlayerState.pm_type < PM_DEAD)
    {
        playerState_s *ps = &cgameGlob->predictedPlayerState;
        const int weaponIndex = BG_GetViewmodelWeaponIndex(ps);
        const WeaponDef *weapDef = BG_GetWeaponDef(weaponIndex);
        const bool turretAds = (ps->eFlags & 0x300) != 0;
        const float *adsOffset = turretAds
            ? camera_thirdPersonOffsetTurretAds->current.vector
            : camera_thirdPersonOffsetAds->current.vector;
        const float adsFraction = fmaxf(0.0f, fminf(1.0f, ps->fWeaponPosFrac));
        const int localClientNum = cgameGlob->localClientNum;
        const float targetLateralSign = (ps->pm_flags & PMF_THIRDPERSON_LEFT_SHOULDER) ? -1.0f : 1.0f;
        if (!s_thirdPersonCameraInitialized[localClientNum]
            || s_thirdPersonCameraPlayer[localClientNum] != ps->clientNum)
        {
            s_thirdPersonCameraInitialized[localClientNum] = true;
            s_thirdPersonCameraPlayer[localClientNum] = ps->clientNum;
            s_thirdPersonCameraLateral[localClientNum] = ps->thirdPersonShoulderLateral;
        }
        const float lateralBlend = fminf(1.0f, static_cast<float>(fmax(0, cgameGlob->frametime)) / 200.0f);
        s_thirdPersonCameraLateral[localClientNum] +=
            (targetLateralSign - s_thirdPersonCameraLateral[localClientNum]) * lateralBlend;
        const float lateralSign = s_thirdPersonCameraLateral[localClientNum];
        float offset[3];
        for (int i = 0; i < 3; ++i)
            offset[i] = camera_thirdPersonOffset->current.vector[i]
                + (adsOffset[i] - camera_thirdPersonOffset->current.vector[i]) * adsFraction;
        if (!turretAds)
            offset[1] *= lateralSign;

        // IW4 places the camera in the player's forward/right/world-up basis.
        // Trace the shoulder translation and rearward component independently so
        // walls shorten each leg instead of causing an angular orbit around ADS.
        AngleVectors(focusAngles, forward, right, up);
        float pivot[3] = {
            cgameGlob->refdef.vieworg[0], cgameGlob->refdef.vieworg[1], cgameGlob->refdef.vieworg[2] };
        float shoulder[3];
        float candidate[3];
        Vec3Mad(pivot, offset[1], right, shoulder);
        const float worldUp[3] = { 0.0f, 0.0f, 1.0f };
        Vec3Mad(shoulder, offset[2], worldUp, shoulder);
        ThirdPersonViewTrace(cgameGlob, pivot, shoulder, 2065, shoulder);
        Vec3Mad(shoulder, offset[0], forward, candidate);
        ThirdPersonViewTrace(cgameGlob, shoulder, candidate, 2065, cgameGlob->refdef.vieworg);
        AnglesToAxis(focusAngles, cgameGlob->refdef.viewaxis);

        return;
    }
    viewAngles[1] = viewAngles[1] - thirdPersonAngle;
    AngleVectors(viewAngles, forward, right, up);
    scale = -cg_thirdPersonRange->current.value;
    Vec3Mad(view, scale, forward, view);
    ThirdPersonViewTrace(cgameGlob, cgameGlob->refdef.vieworg, view, 2065, cgameGlob->refdef.vieworg);
    Vec3Sub(focusPoint, cgameGlob->refdef.vieworg, focusPoint);
    v4 = focusPoint[1] * focusPoint[1] + focusPoint[0] * focusPoint[0];
    v3 = sqrt(v4);
    focusDist = v3;
    if (v3 < 1.0)
        focusDist = 1.0;
    v2 = atan2(focusPoint[2], focusDist);
    viewAngles[0] = -RAD2DEG( v2 );
    AnglesToAxis(viewAngles, cgameGlob->refdef.viewaxis);
}

const float MYMINS[3] = { -4.0f, -4.0f, -4.0f };
const float MYMAXS[3] = { 4.0f, 4.0f, 4.0f };
void __cdecl ThirdPersonViewTrace(cg_s *cgameGlob, float *start, float *end, int32_t contentMask, float *result)
{
    float testEnd[3]; // [esp+8h] [ebp-38h] BYREF
    trace_t trace; // [esp+14h] [ebp-2Ch] BYREF

    CG_TraceCapsule(
        &trace,
        start,
        (float *)MYMINS,
        (float *)MYMAXS,
        end,
        cgameGlob->predictedPlayerState.clientNum,
        contentMask);
    if (trace.fraction == 1.0)
    {
        *result = *end;
        result[1] = end[1];
        result[2] = end[2];
    }
    else
    {
        Vec3Lerp(start, end, trace.fraction, testEnd);
        testEnd[2] = (1.0 - trace.fraction) * 32.0 + testEnd[2];
        CG_TraceCapsule(
            &trace,
            start,
            (float *)MYMINS,
            (float *)MYMAXS,
            testEnd,
            cgameGlob->predictedPlayerState.clientNum,
            contentMask);
        Vec3Lerp(start, testEnd, trace.fraction, result);
    }
}

void __cdecl CG_CalcVrect(int32_t localClientNum)
{
    cg_s *cgameGlob;
    const cgs_t *cgs;

    cgameGlob = CG_GetLocalClientGlobals(localClientNum);
    cgs = CG_GetLocalClientStaticGlobals(localClientNum);
    
    cgameGlob->refdef.x = cgs->viewX;
    cgameGlob->refdef.y = cgs->viewY;
    cgameGlob->refdef.width = cgs->viewWidth;
    cgameGlob->refdef.height = cgs->viewHeight;
    cgameGlob->refdef.useScissorViewport = 0;
}

void __cdecl CG_SmoothCameraZ(cg_s *cgameGlob)
{
    float diff; // [esp+0h] [ebp-14h]
    int32_t timeSinceStart; // [esp+4h] [ebp-10h]
    int32_t smoothingDuration; // [esp+Ch] [ebp-8h]
    float lerp; // [esp+10h] [ebp-4h]

    if (cgameGlob->stepViewChange != 0.0 && cgameGlob->time - cgameGlob->stepViewStart >= 0)
    {
        timeSinceStart = cgameGlob->time - cgameGlob->stepViewStart;
        smoothingDuration = (int)(cg_viewZSmoothingTime->current.value * 1000.0);
        if (timeSinceStart < smoothingDuration)
        {
            if (timeSinceStart >= 0)
                lerp = (double)timeSinceStart * 1.0 / (double)smoothingDuration;
            else
                lerp = 0.0;
        }
        else
        {
            lerp = 1.0;
        }
        diff = (1.0 - lerp) * cgameGlob->stepViewChange;
        cgameGlob->refdef.vieworg[2] = cgameGlob->refdef.vieworg[2] - diff;
    }
}

void __cdecl CG_OffsetFirstPersonView(cg_s *cgameGlob)
{
    int32_t v1; // [esp+14h] [ebp-54h]
    float delta; // [esp+1Ch] [ebp-4Ch]
    float vRight[3]; // [esp+24h] [ebp-44h] BYREF
    float angles[3]; // [esp+30h] [ebp-38h] BYREF
    float f; // [esp+3Ch] [ebp-2Ch]
    float deltaB; // [esp+40h] [ebp-28h]
    viewState_t vs; // [esp+44h] [ebp-24h] BYREF

    iassert(cgameGlob->nextSnap->ps.pm_type < PM_DEAD);

    if (cgameGlob->nextSnap->ps.pm_type != PM_INTERMISSION && (cgameGlob->predictedPlayerState.eFlags & 0x300) == 0)
    {
        vs.ps = &cgameGlob->predictedPlayerState;
        if (cgameGlob->damageTime)
            v1 = cgameGlob->damageTime - vs.ps->deltaTime;
        else
            v1 = 0;
        vs.damageTime = v1;
        vs.time = cgameGlob->time - vs.ps->deltaTime;
        vs.v_dmg_pitch = cgameGlob->v_dmg_pitch;
        vs.v_dmg_roll = cgameGlob->v_dmg_roll;
        vs.xyspeed = cgameGlob->xyspeed;
        vs.frametime = (double)cgameGlob->frametime * EQUAL_EPSILON;
        vs.fLastIdleFactor = cgameGlob->playerEntity.fLastIdleFactor;
        vs.weapIdleTime = &cgameGlob->weapIdleTime;
        BG_CalculateViewAngles(&vs, angles);
        Vec3Add(cgameGlob->refdefViewAngles, angles, cgameGlob->refdefViewAngles);
        cgameGlob->refdef.vieworg[2] = cgameGlob->refdef.vieworg[2] + cgameGlob->predictedPlayerState.viewHeightCurrent;

        delta = BG_GetVerticalBobFactor(
            &cgameGlob->predictedPlayerState,
            cgameGlob->fBobCycle,
            cgameGlob->xyspeed,
            bg_bobMax->current.value);

        cgameGlob->refdef.vieworg[2] += delta;

        deltaB = BG_GetHorizontalBobFactor(
            &cgameGlob->predictedPlayerState,
            cgameGlob->fBobCycle,
            cgameGlob->xyspeed,
            bg_bobMax->current.value);

        AngleVectors(cgameGlob->refdefViewAngles, 0, vRight, 0);
        Vec3Mad(cgameGlob->refdef.vieworg, deltaB, vRight, cgameGlob->refdef.vieworg);
        delta = (float)(cgameGlob->time - cgameGlob->landTime);
        if (delta <= 0.0 || delta >= 150.0)
        {
            if (delta > 0.0 && delta < 450.0)
            {
                delta = delta - 150.0;
                f = 1.0 - delta / 300.0;
                cgameGlob->refdef.vieworg[2] = cgameGlob->landChange * f + cgameGlob->refdef.vieworg[2];
            }
        }
        else
        {
            f = delta / 150.0;
            cgameGlob->refdef.vieworg[2] = cgameGlob->landChange * f + cgameGlob->refdef.vieworg[2];
        }
        AddLeanToPosition(
            cgameGlob->refdef.vieworg,
            cgameGlob->refdefViewAngles[1],
            cgameGlob->predictedPlayerState.leanf,
            16.0,
            20.0);
        const playerState_s &ps = cgameGlob->predictedPlayerState;
        if (ps.groundTiltAngles[0] != 0.0f || ps.groundTiltAngles[1] != 0.0f
            || ps.groundTiltAngles[2] != 0.0f)
        {
            mat3x3 groundAxis;
            mat3x3 viewAxis;
            mat3x3 tiltedAxis;
            AnglesToAxis(ps.groundTiltAngles, groundAxis);
            AnglesToAxis(cgameGlob->refdefViewAngles, viewAxis);
            MatrixMultiply(viewAxis, groundAxis, tiltedAxis);
            AxisToAngles(tiltedAxis, cgameGlob->refdefViewAngles);
        }
        if (cgameGlob->refdef.vieworg[2] < cgameGlob->predictedPlayerState.origin[2] + 8.0)
            cgameGlob->refdef.vieworg[2] = cgameGlob->predictedPlayerState.origin[2] + 8.0;
    }
}

void __cdecl CG_CalcFov(int32_t localClientNum)
{
    float fov_x; // [esp+4h] [ebp-4h]

    fov_x = CG_GetViewFov(localClientNum);
    CG_UpdateFov(localClientNum, fov_x);
}

void __cdecl CG_CalcCubemapViewValues(cg_s *cgameGlob) // KISAKTODO: de-dup? R_CalcCubeMapViewValues()
{
    cgameGlob->refdef.x = 0;
    cgameGlob->refdef.y = 0;
    cgameGlob->refdef.width = cgameGlob->cubemapSize + 2;
    cgameGlob->refdef.height = cgameGlob->cubemapSize + 2;
    cgameGlob->refdef.tanHalfFovX = (double)(cgameGlob->cubemapSize + 2) / (double)cgameGlob->cubemapSize;
    cgameGlob->refdef.tanHalfFovY = cgameGlob->refdef.tanHalfFovX;
    cgameGlob->refdef.vieworg[0] = cgameGlob->predictedPlayerState.origin[0];
    cgameGlob->refdef.vieworg[1] = cgameGlob->predictedPlayerState.origin[1];
    cgameGlob->refdef.vieworg[2] = cgameGlob->predictedPlayerState.origin[2];
    cgameGlob->refdef.vieworg[2] = cgameGlob->refdef.vieworg[2] + cgameGlob->predictedPlayerState.viewHeightCurrent;
    switch (cgameGlob->cubemapShot)
    {
    case CUBEMAPSHOT_RIGHT:
        cgameGlob->refdef.viewaxis[0][0] = 1.0;
        cgameGlob->refdef.viewaxis[0][1] = 0.0;
        cgameGlob->refdef.viewaxis[0][2] = 0.0;
        cgameGlob->refdef.viewaxis[1][0] = 0.0;
        cgameGlob->refdef.viewaxis[1][1] = 1.0;
        cgameGlob->refdef.viewaxis[1][2] = 0.0;
        cgameGlob->refdef.viewaxis[2][0] = 0.0;
        cgameGlob->refdef.viewaxis[2][1] = 0.0;
        cgameGlob->refdef.viewaxis[2][2] = 1.0;
        break;
    case CUBEMAPSHOT_LEFT:
        cgameGlob->refdef.viewaxis[0][0] = -1.0;
        cgameGlob->refdef.viewaxis[0][1] = 0.0;
        cgameGlob->refdef.viewaxis[0][2] = 0.0;
        cgameGlob->refdef.viewaxis[1][0] = 0.0;
        cgameGlob->refdef.viewaxis[1][1] = -1.0;
        cgameGlob->refdef.viewaxis[1][2] = 0.0;
        cgameGlob->refdef.viewaxis[2][0] = 0.0;
        cgameGlob->refdef.viewaxis[2][1] = 0.0;
        cgameGlob->refdef.viewaxis[2][2] = 1.0;
        break;
    case CUBEMAPSHOT_BACK:
        cgameGlob->refdef.viewaxis[0][0] = 0.0;
        cgameGlob->refdef.viewaxis[0][1] = 1.0;
        cgameGlob->refdef.viewaxis[0][2] = 0.0;
        cgameGlob->refdef.viewaxis[1][0] = -1.0;
        cgameGlob->refdef.viewaxis[1][1] = 0.0;
        cgameGlob->refdef.viewaxis[1][2] = 0.0;
        cgameGlob->refdef.viewaxis[2][0] = 0.0;
        cgameGlob->refdef.viewaxis[2][1] = 0.0;
        cgameGlob->refdef.viewaxis[2][2] = 1.0;
        break;
    case CUBEMAPSHOT_FRONT:
        cgameGlob->refdef.viewaxis[0][0] = 0.0;
        cgameGlob->refdef.viewaxis[0][1] = -1.0;
        cgameGlob->refdef.viewaxis[0][2] = 0.0;
        cgameGlob->refdef.viewaxis[1][0] = 1.0;
        cgameGlob->refdef.viewaxis[1][1] = 0.0;
        cgameGlob->refdef.viewaxis[1][2] = 0.0;
        cgameGlob->refdef.viewaxis[2][0] = 0.0;
        cgameGlob->refdef.viewaxis[2][1] = 0.0;
        cgameGlob->refdef.viewaxis[2][2] = 1.0;
        break;
    case CUBEMAPSHOT_UP:
        cgameGlob->refdef.viewaxis[0][0] = 0.0;
        cgameGlob->refdef.viewaxis[0][1] = 0.0;
        cgameGlob->refdef.viewaxis[0][2] = 1.0;
        cgameGlob->refdef.viewaxis[1][0] = 0.0;
        cgameGlob->refdef.viewaxis[1][1] = 1.0;
        cgameGlob->refdef.viewaxis[1][2] = 0.0;
        cgameGlob->refdef.viewaxis[2][0] = -1.0;
        cgameGlob->refdef.viewaxis[2][1] = 0.0;
        cgameGlob->refdef.viewaxis[2][2] = 0.0;
        break;
    case CUBEMAPSHOT_DOWN:
        cgameGlob->refdef.viewaxis[0][0] = 0.0;
        cgameGlob->refdef.viewaxis[0][1] = 0.0;
        cgameGlob->refdef.viewaxis[0][2] = -1.0;
        cgameGlob->refdef.viewaxis[1][0] = 0.0;
        cgameGlob->refdef.viewaxis[1][1] = 1.0;
        cgameGlob->refdef.viewaxis[1][2] = 0.0;
        cgameGlob->refdef.viewaxis[2][0] = 1.0;
        cgameGlob->refdef.viewaxis[2][1] = 0.0;
        cgameGlob->refdef.viewaxis[2][2] = 0.0;
        break;
    default:
        return;
    }
}

void __cdecl CG_CalcTurretViewValues(int32_t localClientNum)
{
    double v1; // [esp+0h] [ebp-20h]
    double v2; // [esp+8h] [ebp-18h]
    DObj_s *obj; // [esp+10h] [ebp-10h]
    centity_s *cent; // [esp+18h] [ebp-8h]
    cg_s *cgameGlob;

    cgameGlob = CG_GetLocalClientGlobals(localClientNum);
    
    if ((cgameGlob->predictedPlayerState.eFlags & 0x300) != 0)
    {
        const playerState_s *ps = &cgameGlob->predictedPlayerState;

        iassert(ps->viewlocked);
        iassert(ps->viewlocked_entNum != ENTITYNUM_NONE);

        cent = CG_GetEntity(localClientNum, cgameGlob->predictedPlayerState.viewlocked_entNum);
        obj = Com_GetClientDObj(cent->nextState.number, localClientNum);
        if (obj)
        {
            if (!CG_DObjGetWorldTagPos(&cent->pose, obj, scr_const.tag_player, cgameGlob->refdef.vieworg))
                Com_Error(ERR_DROP, "Turret has no bone: tag_player");
            if (cgameGlob->predictedPlayerState.viewlocked == PLAYERVIEWLOCK_WEAPONJITTER && !cgameGlob->renderingThirdPerson)
            {
                v2 = crandom();
                cgameGlob->refdefViewAngles[0] = BG_GetWeaponDef(cent->nextState.weapon)->vertViewJitter * v2
                    + cgameGlob->refdefViewAngles[0];
                v1 = crandom();
                cgameGlob->refdefViewAngles[1] = BG_GetWeaponDef(cent->nextState.weapon)->horizViewJitter * v1
                    + cgameGlob->refdefViewAngles[1];
            }
        }
    }
}

void __cdecl CG_ApplyViewAnimation(int32_t localClientNum)
{
    static bool blackoutHandsLogged[MAX_LOCAL_CLIENTS] = {};
    static bool blackoutHandsAnimationSecondSampled[MAX_LOCAL_CLIENTS] = {};
    static int blackoutHandsAnimationFirstSampleTime[MAX_LOCAL_CLIENTS] = {};
    weaponInfo_s* weapInfo; // [esp+20h] [ebp-10h]
    int32_t weaponIndex; // [esp+28h] [ebp-8h]
    cg_s *cgameGlob;

    cgameGlob = CG_GetLocalClientGlobals(localClientNum);

    if (cgameGlob->predictedPlayerState.pm_type != PM_SPECTATOR
        && cgameGlob->predictedPlayerState.pm_type != PM_INTERMISSION
        && (cgameGlob->predictedPlayerState.eFlags & 0x300) == 0
        && !cgameGlob->renderingThirdPerson)
    {
        weaponIndex = BG_GetViewmodelWeaponIndex(&cgameGlob->predictedPlayerState);
        if (weaponIndex > 0)
        {
            weapInfo = CG_GetLocalClientWeaponInfo(localClientNum, weaponIndex);

            if (weapInfo->viewModelDObj)
            {
                if (Dvar_GetBool("iw3_blackoutCharacterDiagnostics")
                    && !I_stricmp(Dvar_GetString("mapname"), "blackout")
                    && !cgameGlob->renderingThirdPerson
                    && localClientNum >= 0 && localClientNum < MAX_LOCAL_CLIENTS)
                {
                    if (!blackoutHandsLogged[localClientNum])
                    {
                        Com_Printf(CON_CHANNEL_CLIENT,
                            "Blackout first-person viewmodel DObj: local client %d, weapon %d, models %d, animation tree %s.\n",
                            localClientNum, weaponIndex, DObjGetNumModels(weapInfo->viewModelDObj),
                            DObjGetTree(weapInfo->viewModelDObj) ? "present" : "missing");
                        for (int modelIndex = 0; modelIndex < DObjGetNumModels(weapInfo->viewModelDObj); ++modelIndex)
                        {
                            XModel *model = DObjGetModel(weapInfo->viewModelDObj, modelIndex);
                            Com_Printf(CON_CHANNEL_CLIENT,
                                "Blackout first-person viewmodel model: local client %d, model %d '%s', bones %u.\n",
                                localClientNum, modelIndex, model ? XModelGetName(model) : "(none)",
                                model ? model->numBones : 0);
                        }
                        if (DObjGetTree(weapInfo->viewModelDObj))
                        {
                            char animBuffer[2048] = {};
                            DObjDisplayAnimToBuffer(weapInfo->viewModelDObj,
                                "Blackout first-person viewmodel animation sample 1:\n", animBuffer, sizeof(animBuffer));
                            Com_Printf(CON_CHANNEL_CLIENT, "%s\n", animBuffer);
                        }
                        blackoutHandsLogged[localClientNum] = true;
                        blackoutHandsAnimationFirstSampleTime[localClientNum] = cgameGlob->time;
                    }
                    else if (!blackoutHandsAnimationSecondSampled[localClientNum]
                        && cgameGlob->time - blackoutHandsAnimationFirstSampleTime[localClientNum] >= 1000
                        && DObjGetTree(weapInfo->viewModelDObj))
                    {
                        char animBuffer[2048] = {};
                        DObjDisplayAnimToBuffer(weapInfo->viewModelDObj,
                            "Blackout first-person viewmodel animation sample 2 (one second later):\n",
                            animBuffer, sizeof(animBuffer));
                        Com_Printf(CON_CHANNEL_CLIENT, "%s\n", animBuffer);
                        blackoutHandsAnimationSecondSampled[localClientNum] = true;
                    }
                }
                cgameGlob->viewModelAxis[0][0] = cgameGlob->refdef.viewaxis[0][0];
                cgameGlob->viewModelAxis[0][1] = cgameGlob->refdef.viewaxis[0][1];
                cgameGlob->viewModelAxis[0][2] = cgameGlob->refdef.viewaxis[0][2];
                cgameGlob->viewModelAxis[1][0] = cgameGlob->refdef.viewaxis[1][0];
                cgameGlob->viewModelAxis[1][1] = cgameGlob->refdef.viewaxis[1][1];
                cgameGlob->viewModelAxis[1][2] = cgameGlob->refdef.viewaxis[1][2];
                cgameGlob->viewModelAxis[2][0] = cgameGlob->refdef.viewaxis[2][0];
                cgameGlob->viewModelAxis[2][1] = cgameGlob->refdef.viewaxis[2][1];
                cgameGlob->viewModelAxis[2][2] = cgameGlob->refdef.viewaxis[2][2];
                cgameGlob->viewModelAxis[3][0] = cgameGlob->refdef.vieworg[0];
                cgameGlob->viewModelAxis[3][1] = cgameGlob->refdef.vieworg[1];
                cgameGlob->viewModelAxis[3][2] = cgameGlob->refdef.vieworg[2];
                CG_UpdateViewModelPose(weapInfo->viewModelDObj, localClientNum);
                float cameraTagAxis[3][3];
                float cameraTagOrigin[3];
                if (CG_DObjGetWorldTagMatrix(
                    &cgameGlob->viewModelPose,
                    weapInfo->viewModelDObj,
                    scr_const.tag_camera,
                    cameraTagAxis,
                    cameraTagOrigin))
                {
                    const playerState_s &ps = cgameGlob->predictedPlayerState;
                    const bool linkedIW4CampaignCamera = DB_IsIW4CampaignSession()
                        && (ps.pm_type == PM_NORMAL_LINKED || ps.pm_type == PM_DEAD_LINKED);
                    if (linkedIW4CampaignCamera)
                    {
                        static unsigned int linkedViewmodelCameraSamples = 0;
                        if (Dvar_GetBool("iw4_campaignPlayerDiagnostics")
                            && linkedViewmodelCameraSamples < 6)
                        {
                            ++linkedViewmodelCameraSamples;
                            Com_Printf(CON_CHANNEL_CLIENT,
                                "IW4 linked viewmodel camera sample %u: weapon=%d DObj=%p models=%u bones=%u playerView=[%.2f %.2f %.2f] tagCamera=[%.2f %.2f %.2f].\n",
                                linkedViewmodelCameraSamples, weaponIndex, weapInfo->viewModelDObj,
                                DObjGetNumModels(weapInfo->viewModelDObj),
                                weapInfo->viewModelDObj->numBones,
                                cgameGlob->refdef.vieworg[0], cgameGlob->refdef.vieworg[1], cgameGlob->refdef.vieworg[2],
                                cameraTagOrigin[0], cameraTagOrigin[1], cameraTagOrigin[2]);
                        }
                    }
                    else
                    {
                        std::memcpy(cgameGlob->refdef.viewaxis, cameraTagAxis, sizeof(cameraTagAxis));
                        Vec3Copy(cameraTagOrigin, cgameGlob->refdef.vieworg);
                        AxisToAngles(*(const mat3x3*)cgameGlob->refdef.viewaxis, cgameGlob->refdefViewAngles);
                    }
                }
            }
        }
    }
}

void __cdecl CalcViewValuesVehicle(int32_t localClientNum)
{
    int32_t slot; // [esp+4h] [ebp-4h]

    if (!CG_VehLocalClientUsingVehicle(localClientNum))
        MyAssertHandler(".\\cgame_mp\\cg_view_mp.cpp", 852, 0, "%s", "CG_VehLocalClientUsingVehicle( localClientNum )");
    slot = CG_VehLocalClientVehicleSlot(localClientNum);
    if (slot != VEHICLE_RIDESLOT_DRIVER)
    {
        if (slot == VEHICLE_RIDESLOT_PASSENGER)
        {
            CalcViewValuesVehiclePassenger(localClientNum);
        }
        else
        {
            iassert(slot == VEHICLE_RIDESLOT_GUNNER);
            CalcViewValuesVehicleGunner(localClientNum);
        }
    }
    else
    {
        CalcViewValuesVehicleDriver(localClientNum);
    }
}

const float TEMP_OFFSET[3] = { 0.0f, 0.0f, 55.0f };
void __cdecl CalcViewValuesVehicleDriver(int32_t localClientNum)
{
    float v1; // [esp+10h] [ebp-4Ch]
    float v2; // [esp+14h] [ebp-48h]
    float v3; // [esp+18h] [ebp-44h]
    float v4; // [esp+2Ch] [ebp-30h]
    clientActive_t *LocalClientGlobals; // [esp+34h] [ebp-28h]
    float tmpVect[3]; // [esp+3Ch] [ebp-20h] BYREF
    float pitch; // [esp+48h] [ebp-14h]
    playerState_s *ps; // [esp+4Ch] [ebp-10h]
    float focusPoint[3]; // [esp+50h] [ebp-Ch] BYREF
    cg_s *cgameGlob;

    cgameGlob = CG_GetLocalClientGlobals(localClientNum);

    LocalClientGlobals = CL_GetLocalClientGlobals(localClientNum);
    ps = &cgameGlob->predictedPlayerState;
    focusPoint[0] = cgameGlob->predictedPlayerState.origin[0];
    focusPoint[1] = cgameGlob->predictedPlayerState.origin[1];
    focusPoint[2] = cgameGlob->predictedPlayerState.origin[2];
    Vec3Add(focusPoint, TEMP_OFFSET, focusPoint);
    v4 = LocalClientGlobals->vehicleViewPitch * 0.002777777845039964;
    v3 = v4 + 0.5;
    v2 = floor(v3);
    pitch = (v4 - v2) * 360.0;
    v1 = I_fabs(pitch);
    pitch = v1;
    if (vehDriverViewHeightMax->current.value == 0.0)
        MyAssertHandler(".\\cgame_mp\\cg_view_mp.cpp", 791, 0, "%s", "vehDriverViewHeightMax->current.value != 0");
    focusPoint[2] = (vehDriverViewHeightMax->current.value - pitch)
        / vehDriverViewHeightMax->current.value
        * vehDriverViewFocusRange->current.value
        + focusPoint[2];
    if (vehDebugClient->current.enabled)
        CG_DebugStar(focusPoint, colorBlue, 0);
    CG_VehSphereCoordsToPos(
        vehDriverViewDist->current.value,
        LocalClientGlobals->vehicleViewYaw,
        LocalClientGlobals->vehicleViewPitch,
        tmpVect);
    Vec3Add(tmpVect, focusPoint, cgameGlob->refdef.vieworg);
    ThirdPersonViewTrace(cgameGlob, focusPoint, cgameGlob->refdef.vieworg, 2065, cgameGlob->refdef.vieworg);
    Vec3Sub(focusPoint, cgameGlob->refdef.vieworg, tmpVect);
    Vec3Normalize(tmpVect);
    vectoangles(tmpVect, cgameGlob->refdefViewAngles);
    AnglesToAxis(cgameGlob->refdefViewAngles, cgameGlob->refdef.viewaxis);
    CG_CalcFov(localClientNum);
}

void CalcViewValuesVehiclePassenger(int32_t localClientNum)
{
    cg_s *cgameGlob;

    cgameGlob = CG_GetLocalClientGlobals(localClientNum);

    CG_VehSeatOriginForLocalClient(localClientNum, cgameGlob->predictedPlayerState.origin);
    cgameGlob->refdef.vieworg[0] = cgameGlob->predictedPlayerState.origin[0];
    cgameGlob->refdef.vieworg[1] = cgameGlob->predictedPlayerState.origin[1];
    cgameGlob->refdef.vieworg[2] = cgameGlob->predictedPlayerState.origin[2];
    cgameGlob->refdefViewAngles[0] = cgameGlob->predictedPlayerState.viewangles[0];
    cgameGlob->refdefViewAngles[1] = cgameGlob->predictedPlayerState.viewangles[1];
    cgameGlob->refdefViewAngles[2] = cgameGlob->predictedPlayerState.viewangles[2];
    CG_OffsetFirstPersonView(cgameGlob);
    AnglesToAxis(cgameGlob->refdefViewAngles, cgameGlob->refdef.viewaxis);
    CG_ApplyViewAnimation(localClientNum);
    CG_PerturbCamera(cgameGlob);
    CG_CalcFov(localClientNum);
}

void CalcViewValuesVehicleGunner(int32_t localClientNum)
{
    cg_s *cgameGlob;

    cgameGlob = CG_GetLocalClientGlobals(localClientNum);

    CG_VehGunnerPOV(localClientNum, cgameGlob->refdef.vieworg, cgameGlob->refdefViewAngles);
    AnglesToAxis(cgameGlob->refdefViewAngles, cgameGlob->refdef.viewaxis);
    CG_ApplyViewAnimation(localClientNum);
    CG_PerturbCamera(cgameGlob);
    CG_CalcFov(localClientNum);
}

bool __cdecl CG_HelicopterKillCamEnabled(int32_t localClientNum)
{
    centity_s* cent; // [esp+4h] [ebp-4h]
    cg_s *cgameGlob;

    cgameGlob = CG_GetLocalClientGlobals(localClientNum);

    if (!cgameGlob->inKillCam)
        return 0;

    if (cgameGlob->predictedPlayerState.killCamEntity == ENTITYNUM_NONE)
        return 0;

    cent = CG_GetEntity(localClientNum, cgameGlob->predictedPlayerState.killCamEntity);

    return cent->nextValid && cent->pose.eType == ET_HELICOPTER;
}

bool __cdecl CG_AirstrikeKillCamEnabled(int32_t localClientNum)
{
    cg_s *cgameGlob;

    cgameGlob = CG_GetLocalClientGlobals(localClientNum);

    if (!cgameGlob->inKillCam)
        return 0;

    if (cgameGlob->predictedPlayerState.killCamEntity == ENTITYNUM_NONE)
        return 0;

    return CG_GetEntity(localClientNum, cgameGlob->predictedPlayerState.killCamEntity)->nextValid;
}

static bool campaignGuestThirdPerson[CLIENT_OBSERVER_CONTEXT_COUNT]{};

bool CG_CampaignPrefersThirdPerson(int localClientNum)
{
    if (localClientNum == 0)
        return iw3_campaign_thirdPerson->current.enabled;
    return CL_IsCampaignLocalHuman(localClientNum) && campaignGuestThirdPerson[localClientNum];
}

void CG_ToggleCampaignThirdPerson(int localClientNum)
{
    const bool enabled = !CG_CampaignPrefersThirdPerson(localClientNum);
    if (localClientNum == 0)
        Dvar_SetBool(iw3_campaign_thirdPerson, enabled);
    else if (CL_IsCampaignLocalHuman(localClientNum))
        campaignGuestThirdPerson[localClientNum] = enabled;
}

void __cdecl CG_UpdateThirdPerson(int32_t localClientNum)
{
    BOOL v1; // [esp+0h] [ebp-8h]
    cg_s *cgameGlob;

    cgameGlob = CG_GetLocalClientGlobals(localClientNum);

    const bool campaignSession = DB_IsIW3CampaignSession();
    v1 = (campaignSession
            ? CG_CampaignPrefersThirdPerson(localClientNum)
            : (cg_thirdPerson->current.enabled || camera_thirdPerson->current.enabled))
        || cgameGlob->nextSnap->ps.pm_type >= PM_DEAD;
    cgameGlob->renderingThirdPerson = v1;
    if (CG_VehLocalClientDriving(localClientNum))
        cgameGlob->renderingThirdPerson = 1;
    if (CG_KillCamEntityEnabled(localClientNum))
        cgameGlob->renderingThirdPerson = 1;

    if (campaignSession
        && CG_CampaignPrefersThirdPerson(localClientNum)
        && cgameGlob->nextSnap->ps.pm_type < PM_DEAD)
    {
        const playerState_s *ps = &cgameGlob->nextSnap->ps;
        const WeaponDef *weapDef = BG_GetWeaponDef(BG_GetViewmodelWeaponIndex(ps));
        if (weapDef->overlayReticle != WEAPOVERLAYRETICLE_NONE
            && ps->fWeaponPosFrac >= 1.0f)
        {
            // Stock IW4 leaves third person when an overlay weapon is fully
            // settled into ADS; ordinary iron sights remain over the shoulder.
            cgameGlob->renderingThirdPerson = 0;
        }
    }
}

bool __cdecl CG_KillCamEntityEnabled(int32_t localClientNum)
{
    cg_s *cgameGlob;

    cgameGlob = CG_GetLocalClientGlobals(localClientNum);

    if (!cgameGlob->inKillCam)
        return 0;

    if (cgameGlob->predictedPlayerState.killCamEntity == ENTITYNUM_NONE)
        return 0;

    return CG_GetEntity(localClientNum, cgameGlob->predictedPlayerState.killCamEntity)->nextValid;
}

const ClientViewParams *__cdecl CG_GetLocalClientViewParams(int32_t localClientNum)
{
    if (localClientNum < 0 || localClientNum >= MAX_LOCAL_CLIENTS)
        MyAssertHandler(
            ".\\cgame_mp\\cg_view_mp.cpp",
            1323,
            0,
            "localClientNum doesn't index client view parameters\n\t%i not in [0, %i)",
            localClientNum,
            MAX_LOCAL_CLIENTS);
    return &clientViewParamsArray[0][localClientNum];
}

void __cdecl CG_UpdateViewOffset(int32_t localClientNum)
{
    cg_s *cgameGlob;

    cgameGlob = CG_GetLocalClientGlobals(localClientNum);

    if (CG_KillCamEntityEnabled(localClientNum))
    {
        CG_UpdateKillCamEntityViewOffset(localClientNum);
    }
    else
    {
        Vec3Lerp(
            cgameGlob->snap->ps.origin,
            cgameGlob->nextSnap->ps.origin,
            cgameGlob->frameInterpolation,
            cgameGlob->refdef.viewOffset);
        cgameGlob->refdef.viewOffset[2] = cgameGlob->refdef.viewOffset[2] + cgameGlob->nextSnap->ps.viewHeightCurrent;
    }
    CL_ResetSkeletonCache(localClientNum);
}

void __cdecl CG_UpdateKillCamEntityViewOffset(int32_t localClientNum)
{
    centity_s* cent; // [esp+Ch] [ebp-4h]

    cg_s *cgameGlob;

    cgameGlob = CG_GetLocalClientGlobals(localClientNum);

    iassert(cgameGlob->predictedPlayerState.killCamEntity != ENTITYNUM_NONE);
    iassert(cgameGlob->inKillCam);

    cent = CG_GetEntity(localClientNum, cgameGlob->predictedPlayerState.killCamEntity);
    iassert(cent->nextValid);
    cgameGlob->refdef.viewOffset[0] = cent->pose.origin[0];
    cgameGlob->refdef.viewOffset[1] = cent->pose.origin[1];
    cgameGlob->refdef.viewOffset[2] = cent->pose.origin[2];
}

void __cdecl CL_SyncGpu(int(__cdecl *WorkCallback)(uint64_t))
{
    R_SyncGpu(WorkCallback);
}

int32_t __cdecl CG_DrawActiveFrame(
    int32_t localClientNum,
    int32_t serverTime,
    DemoType demoType,
    CubemapShot cubemapShot,
    int32_t cubemapSize,
    int32_t renderScreen)
{
    shellshock_parms_t* ShellshockParms; // eax
    uint32_t NumWeapons; // eax
    int32_t tanHalfFovX; // [esp+0h] [ebp-74h]
    int32_t zfar; // [esp+4h] [ebp-70h]
    float zfara; // [esp+4h] [ebp-70h]
    uint32_t weapIdx; // [esp+4Ch] [ebp-28h]
    int32_t i; // [esp+50h] [ebp-24h]
    DObj_s* obj; // [esp+54h] [ebp-20h]
    FxCmd fxUpdateCmd; // [esp+5Ch] [ebp-18h] BYREF
    int32_t viewlocked_entNum; // [esp+68h] [ebp-Ch]
    const cgs_t* cgs; // [esp+6Ch] [ebp-8h]
    int32_t prevState; // [esp+70h] [ebp-4h]
    cg_s *cgameGlob;

    prevState = 0;
    iassert(Sys_IsMainThread());
    iassert(localClientNum >= 0 && localClientNum < MAX_LOCAL_CLIENTS);
    cg_activeLocalClientNum = localClientNum;
    
    R_ClearScene(localClientNum);
    // FX simulation and its scratch pools are shared. Begin the mark/effect
    // frame once on the primary client; the bot CGame still builds its scene
    // from the shared effects at its own camera.
    if (!CL_IsCampaignBotViewActive(localClientNum))
        FX_BeginUpdate(localClientNum);
    CG_SetCollWorldLocalClientNum(localClientNum);

    cgameGlob = CG_GetLocalClientGlobals(localClientNum);

    cgameGlob->oldTime = cgameGlob->time;
    cgameGlob->time = serverTime;
    cgameGlob->bgs.time = cgameGlob->time;
    cgameGlob->demoType = demoType;
    cgameGlob->cubemapShot = cubemapShot;
    cgameGlob->cubemapSize = cubemapSize;
    cgameGlob->renderScreen = renderScreen;
    cgameGlob->frametime = cgameGlob->time - cgameGlob->oldTime;
    if (cgameGlob->frametime < 0)
    {
        if (!CL_IsCampaignBotViewActive(localClientNum))
            FX_RewindTo(localClientNum, cgameGlob->time);
        cgameGlob->frametime = 0;
        cgameGlob->oldTime = cgameGlob->time;
    }
    CG_AddLagometerFrameInfo(cgameGlob);
    cgameGlob->bgs.frametime = cgameGlob->frametime;
    if (bgs)
        MyAssertHandler(".\\cgame_mp\\cg_view_mp.cpp", 1703, 0, "%s\n\t(bgs) = %p", "(bgs == 0)", bgs);
    if (cgameGlob->isLoading)
        return 0;
    bgs = &cgameGlob->bgs;
    if (cgameGlob->snap)
        prevState = cgameGlob->snap->ps.pm_type;
    CG_ProcessSnapshots(localClientNum);
    if (cgameGlob->renderScreen)
    {
        if (cgameGlob->nextSnap && (cgameGlob->nextSnap->snapFlags & 2) == 0)
        {
            if (CL_IsServerLoadingMap())
            {
                if (bgs != &cgameGlob->bgs)
                    MyAssertHandler(".\\cgame_mp\\cg_view_mp.cpp", 1740, 0, "%s\n\t(bgs) = %p", "(bgs == &cgameGlob->bgs)", bgs);
                bgs = 0;
                return 0;
            }
            else
            {
                CL_SetWaitingOnServerToLoadMap(localClientNum, 0);
                if (bgs != &cgameGlob->bgs)
                    MyAssertHandler(".\\cgame_mp\\cg_view_mp.cpp", 1747, 0, "%s\n\t(bgs) = %p", "(bgs == &cgameGlob->bgs)", bgs);
                if (!cgameGlob->snap)
                    MyAssertHandler(".\\cgame_mp\\cg_view_mp.cpp", 1749, 0, "%s", "cgameGlob->snap");
                if (!cgameGlob->nextSnap)
                    MyAssertHandler(".\\cgame_mp\\cg_view_mp.cpp", 1750, 0, "%s", "cgameGlob->nextSnap");
                CG_VisionSetsUpdate(localClientNum);
                CG_UpdateViewOffset(localClientNum);
                cgameGlob->refdef.vieworg[0] = cgameGlob->refdef.viewOffset[0];
                cgameGlob->refdef.vieworg[1] = cgameGlob->refdef.viewOffset[1];
                cgameGlob->refdef.vieworg[2] = cgameGlob->refdef.viewOffset[2];
                cgameGlob->refdef.time = cgameGlob->time;
                R_SetLodOrigin(&cgameGlob->refdef);
                if (!CL_IsCampaignBotViewActive(localClientNum))
                    FX_SetNextUpdateTime(localClientNum, cgameGlob->time);
                R_T4Preview_UpdateEffects(localClientNum, cgameGlob->time);
                CG_RefreshT4CoopMaterialsAndEffects(localClientNum, cgameGlob->time);
                FX_FillUpdateCmd(localClientNum, &fxUpdateCmd);
                if (!CL_IsCampaignBotViewActive(localClientNum))
                    R_UpdateNonDependentEffects(&fxUpdateCmd);
                cgs = CG_GetLocalClientStaticGlobals(localClientNum);
                if (cgameGlob->snap->ps.shellshockIndex)
                {
                    zfar = cgameGlob->snap->ps.shellshockDuration;
                    tanHalfFovX = cgameGlob->snap->ps.shellshockTime;
                    ShellshockParms = BG_GetShellshockParms(cgameGlob->snap->ps.shellshockIndex);
                }
                else
                {
                    zfar = cgameGlob->testShock.duration;
                    tanHalfFovX = cgameGlob->testShock.time;
                    ShellshockParms = BG_GetShellshockParms(0);
                }
                CG_StartShellShock(cgameGlob, ShellshockParms, tanHalfFovX, zfar);
                CG_UpdateShellShock(
                    localClientNum,
                    cgameGlob->shellshock.parms,
                    cgameGlob->shellshock.startTime,
                    cgameGlob->shellshock.duration);
                CG_UpdateThirdPerson(localClientNum);
                CG_ClearHudGrenades();
                CG_UpdateEntInfo(localClientNum);
                AimTarget_ClearTargetList(localClientNum);
                if (CG_AddPacketEntities(localClientNum))
                    viewlocked_entNum = cgameGlob->predictedPlayerState.viewlocked_entNum;
                else
                    viewlocked_entNum = ENTITYNUM_NONE;
                if (!cgameGlob->predictedPlayerState.locationSelectionInfo
                    || (cgameGlob->predictedPlayerState.otherFlags & 2) != 0)
                {
                    if (Key_IsCatcherActive(localClientNum, KEYCATCH_LOCATION_SELECTION))
                        Key_RemoveCatcher(localClientNum, ~KEYCATCH_LOCATION_SELECTION);
                    cgameGlob->selectedLocation[0] = 0.5;
                    cgameGlob->selectedLocation[1] = 0.5;
                }
                else if (!Key_IsCatcherActive(localClientNum, KEYCATCH_LOCATION_SELECTION))
                {
                    Key_AddCatcher(localClientNum, KEYCATCH_LOCATION_SELECTION);
                    cgameGlob->selectedLocation[0] = 0.5;
                    cgameGlob->selectedLocation[1] = 0.5;
                }
                if ((cgameGlob->nextSnap->ps.otherFlags & 4) != 0)
                {
                    CG_KickAngles(cgameGlob);
                }
                else
                {
                    cgameGlob->kickAVel[0] = 0.0;
                    cgameGlob->kickAVel[1] = 0.0;
                    cgameGlob->kickAVel[2] = 0.0;
                    cgameGlob->kickAngles[0] = 0.0;
                    cgameGlob->kickAngles[1] = 0.0;
                    cgameGlob->kickAngles[2] = 0.0;
                }
                CL_SyncGpu(0);
                if (!CL_IsCampaignBotViewActive(localClientNum))
                    CL_Input(localClientNum);
                KISAK_NULLSUB();
                CG_PredictPlayerState(localClientNum);
                KISAK_NULLSUB();
                CG_UpdateViewWeaponAnim(localClientNum);
                KISAK_NULLSUB();
                CG_CalcViewValues(localClientNum);
                KISAK_NULLSUB();
                zfara = R_GetFarPlaneDist();
                FX_SetNextUpdateCamera(localClientNum, &cgameGlob->refdef, zfara);
                R_UpdateSpotLightEffect(&fxUpdateCmd);
                // The primary camera owns the shared campaign audio mix.
                if (localClientNum == 0)
                    SND_SetListener(
                        localClientNum,
                        cgameGlob->nextSnap->ps.clientNum,
                        cgameGlob->refdef.vieworg,
                        cgameGlob->refdef.viewaxis);
                extern bool g_t4ViewModelHidden;
                const bool skipTestCompanionWeapon = CL_IsCampaignBotViewActive(localClientNum)
                    && Dvar_GetBool("jsg_testSkipCompanionViewWeapon");
                if ((!DB_IsT4CoopSession() || !g_t4ViewModelHidden) && !skipTestCompanionWeapon)
                    CG_AddViewWeapon(localClientNum);
                CG_UpdateTestFX(localClientNum);
                if ((cgameGlob->nextSnap->ps.otherFlags & 6) != 0)
                {
                    obj = Com_GetClientDObj(cgameGlob->nextSnap->ps.clientNum, localClientNum);
                    if (obj)
                    {
                        CG_DObjUpdateInfo(cgameGlob, obj, 1);
                        CG_ProcessClientNoteTracks(cgameGlob, cgameGlob->nextSnap->ps.clientNum);
                    }
                    CG_CalcEntityLerpPositions(localClientNum, &cgameGlob->predictedPlayerEntity);
                    for (i = 0; i < 6; ++i)
                        cgameGlob->predictedPlayerEntity.pose.player.tag[i] = -2;
                    CG_ProcessEntity(localClientNum, &cgameGlob->predictedPlayerEntity);
                }
                if (viewlocked_entNum != ENTITYNUM_NONE)
                    CG_AddPacketEntity(localClientNum, viewlocked_entNum);
                if (localClientNum == 0)
                    CG_CaptureCargoRideFrame(cgameGlob);
                GetCeilingHeight(cgameGlob);
                if (!localClientNum)
                    DumpAnims(0);
                KISAK_NULLSUB();
                R_UpdateRemainingEffects(&fxUpdateCmd);
                KISAK_NULLSUB();
                AimTarget_UpdateClientTargets(localClientNum);
                AimAssist_UpdateScreenTargets(
                    localClientNum,
                    cgameGlob->refdef.vieworg,
                    cgameGlob->refdefViewAngles,
                    cgameGlob->refdef.tanHalfFovX,
                    cgameGlob->refdef.tanHalfFovY);
                CG_UpdateSceneDepthOfField(localClientNum);
                KISAK_NULLSUB();
                R_AddCmdProjectionSet2D();
                DrawShellshockBlend(localClientNum);
                CG_CompassIncreaseRadarTime(localClientNum);
                {
                    PROF_SCOPED("CG_Draw2D");
                    CG_Draw2D(localClientNum);
                }
                if (cgameGlob->weaponSelect >= BG_GetNumWeapons())
                {
                    NumWeapons = BG_GetNumWeapons();
                    Com_PrintWarning(
                        CON_CHANNEL_PLAYERWEAP,
                        "WARNING: Invalid weaponSelect setting %i (out of range 0 - %i)\n",
                        cgameGlob->weaponSelect,
                        NumWeapons - 1);
                    cgameGlob->weaponSelect = 0;
                    for (weapIdx = 1; weapIdx < BG_GetNumWeapons(); ++weapIdx)
                    {
                        if (Com_BitCheckAssert(cgameGlob->predictedPlayerState.weapons, weapIdx, 16))
                        {
                            cgameGlob->weaponSelect = weapIdx;
                            break;
                        }
                    }
                }
                CG_DrawActive(localClientNum);
                iassert(bgs == &cgameGlob->bgs);
                bgs = 0;
                return 1;
            }
        }
        else
        {
            iassert(bgs == &cgameGlob->bgs);
            bgs = 0;
            return 0;
        }
    }
    else
    {
        iassert(bgs == &cgameGlob->bgs);
        bgs = 0;
        return 0;
    }
}

void __cdecl CG_UpdateTestFX(int32_t localClientNum)
{
    if (s_testEffect[localClientNum].respawnTime >= 1)
    {
        if (CG_GetLocalClientGlobals(localClientNum)->time > s_testEffect[localClientNum].respawnTime + s_testEffect[localClientNum].time)
            CG_PlayTestFx(localClientNum);
    }
}

void __cdecl CG_KickAngles(cg_s *cgameGlob)
{
    double v1; // st7
    float v2; // [esp+0h] [ebp-38h]
    float v3; // [esp+4h] [ebp-34h]
    float v4; // [esp+8h] [ebp-30h]
    int32_t v5; // [esp+Ch] [ebp-2Ch]
    float kickChange; // [esp+14h] [ebp-24h]
    int32_t t; // [esp+18h] [ebp-20h]
    float idealCenterSpeed; // [esp+20h] [ebp-18h]
    int32_t weapIndex; // [esp+24h] [ebp-14h]
    int32_t i; // [esp+28h] [ebp-10h]
    WeaponDef *weapDef; // [esp+2Ch] [ebp-Ch]
    float ft; // [esp+34h] [ebp-4h]

    weapIndex = BG_GetViewmodelWeaponIndex(&cgameGlob->predictedPlayerState);
    weapDef = BG_GetWeaponDef(weapIndex);
    for (t = cgameGlob->frametime; t > 0; t -= 5)
    {
        if (t <= 5)
            v5 = t;
        else
            v5 = 5;
        ft = (double)v5 * EQUAL_EPSILON;
        for (i = 0; i < 3; ++i)
        {
            if (cgameGlob->kickAVel[i] != 0.0 || cgameGlob->kickAngles[i] != 0.0)
            {
                if (cgameGlob->kickAngles[i] != 0.0)
                {
                    v4 = cgameGlob->kickAngles[i] <= 0.0 ? 1.0 : -1.0;
                    if (v4 != 0.0)
                    {
                        if (weapIndex)
                        {
                            if (cgameGlob->predictedPlayerState.fWeaponPosFrac <= 0.5)
                                v1 = v4 * weapDef->fHipViewKickCenterSpeed;
                            else
                                v1 = v4 * weapDef->fAdsViewKickCenterSpeed;
                            idealCenterSpeed = v1;
                        }
                        else
                        {
                            idealCenterSpeed = v4 * (float)2400.0;
                        }
                        cgameGlob->kickAVel[i] = idealCenterSpeed * ft + cgameGlob->kickAVel[i];
                    }
                }
                kickChange = cgameGlob->kickAVel[i] * ft;
                if (cgameGlob->kickAngles[i] * kickChange < 0.0)
                    kickChange = kickChange * 0.05999999865889549;
                if ((cgameGlob->kickAngles[i] + kickChange) * cgameGlob->kickAngles[i] < 0.0)
                {
                    cgameGlob->kickAngles[i] = 0.0;
                    cgameGlob->kickAVel[i] = 0.0;
                }
                else
                {
                    cgameGlob->kickAngles[i] = cgameGlob->kickAngles[i] + kickChange;
                    if (cgameGlob->kickAngles[i] == 0.0)
                    {
                        cgameGlob->kickAVel[i] = 0.0;
                    }
                    else
                    {
                        v3 = I_fabs(cgameGlob->kickAngles[i]);
                        if (v3 > 10.0)
                        {
                            if (cgameGlob->kickAngles[i] <= 0.0)
                                v2 = -10.0;
                            else
                                v2 = 10.0;
                            cgameGlob->kickAngles[i] = v2;
                            cgameGlob->kickAVel[i] = 0.0;
                        }
                    }
                }
            }
        }
    }
}

void __cdecl CG_UpdateEntInfo(int32_t localClientNum)
{
    DObj_s* obj; // [esp+30h] [ebp-10h]
    centity_s *cent;
    int32_t num; // [esp+38h] [ebp-8h]
    uint32_t entnum; // [esp+3Ch] [ebp-4h]

    KISAK_NULLSUB();
    PROF_SCOPED("CG_UpdateEntInfo");

    cg_s *cgameGlob = CG_GetLocalClientGlobals(localClientNum);

    for (num = 0; num < cgameGlob->nextSnap->numEntities; ++num)
    {
        entnum = cgameGlob->nextSnap->entities[num].number;
        cent = CG_GetEntity(localClientNum, entnum);
        const bool actorAnimTransferred = CG_T4ActorSyncAnimTree(cgameGlob, cent);
        obj = Com_GetClientDObj(entnum, localClientNum);
        if (obj)
        {
            if (!actorAnimTransferred)
                CG_DObjUpdateInfo(cgameGlob, obj, 1);
            CG_ProcessClientNoteTracks(cgameGlob, entnum);
        }
    }
}

void __cdecl GetCeilingHeight(cg_s *cgameGlob)
{
    trace_t result; // [esp+Ch] [ebp-3Ch] BYREF
    float endPos[4]; // [esp+38h] [ebp-10h] BYREF

    endPos[3] = 1024.0;
    endPos[0] = cgameGlob->predictedPlayerState.origin[0];
    endPos[1] = cgameGlob->predictedPlayerState.origin[1];
    endPos[2] = cgameGlob->predictedPlayerState.origin[2];
    endPos[2] = endPos[2] + (float)1024.0;
    CG_TraceCapsule(
        &result,
        cgameGlob->predictedPlayerState.origin,
        (float *)playerMins,
        (float *)playerMaxs,
        endPos,
        ENTITYNUM_NONE,
        MASK_SOLID);
    if (result.fraction < 1.0)
    {
        Vec3Lerp(cgameGlob->predictedPlayerState.origin, endPos, result.fraction, endPos);
        cgameGlob->heightToCeiling = endPos[2] - cgameGlob->predictedPlayerState.origin[2];
    }
    else
    {
        cgameGlob->heightToCeiling = FLT_MAX;
    }
}

void __cdecl DumpAnims(int32_t localClientNum)
{
    const DObj_s *obj; // [esp+0h] [ebp-4h]

    if (cg_dumpAnims->current.integer < -1 || cg_dumpAnims->current.integer >= 1024)
        MyAssertHandler(
            ".\\cgame_mp\\cg_view_mp.cpp",
            1407,
            0,
            "%s\n\t(cg_dumpAnims->current.integer) = %i",
            "(cg_dumpAnims->current.integer >= -1 && cg_dumpAnims->current.integer < (1<<10))",
            cg_dumpAnims->current.integer);
    if (cg_dumpAnims->current.integer >= 0 && !cg_paused->current.integer)
    {
        obj = Com_GetClientDObj(cg_dumpAnims->current.unsignedInt, localClientNum);
        if (obj)
            DObjDisplayAnim(obj, "client:\n");
    }
}

void __cdecl DrawShellshockBlend(int32_t localClientNum)
{
    cg_s *cgameGlob = CG_GetLocalClientGlobals(localClientNum);

    if (cg_drawShellshock->current.enabled)
    {
        if (cgameGlob->shellshock.parms->screenBlend.type)
        {
            iassert(cgameGlob->shellshock.parms->screenBlend.type == SHELLSHOCK_VIEWTYPE_FLASHED);
            CG_DrawShellShockSavedScreenBlendFlashed(
                localClientNum,
                cgameGlob->shellshock.parms,
                cgameGlob->shellshock.startTime,
                cgameGlob->shellshock.duration);
        }
        else
        {
            CG_DrawShellShockSavedScreenBlendBlurred(
                localClientNum,
                cgameGlob->shellshock.parms,
                cgameGlob->shellshock.startTime,
                cgameGlob->shellshock.duration);
        }
    }
}

void __cdecl CG_UpdateSceneDepthOfField(int32_t localClientNum)
{
    playerState_s* ps; // [esp+Ch] [ebp-4h]

    cg_s *cgameGlob = CG_GetLocalClientGlobals(localClientNum);

    ps = &cgameGlob->snap->ps;
    if (!CG_KillCamEntityEnabled(localClientNum))
    {
        if (!G_ExitAfterConnectPaths()
            && ps->dofNearStart == 0.0
            && ps->dofNearEnd == 0.0
            && ps->dofFarStart == 0.0
            && ps->dofFarEnd == 0.0)
        {
            CG_UpdateAdsDof(localClientNum, &cgameGlob->refdef.dof);
            iassert(cgameGlob->refdef.dof.nearBlur >= 4.0f);
        }
        else
        {
            cgameGlob->refdef.dof.nearStart = ps->dofNearStart;
            cgameGlob->refdef.dof.nearEnd = ps->dofNearEnd;
            cgameGlob->refdef.dof.farStart = ps->dofFarStart;
            cgameGlob->refdef.dof.farEnd = ps->dofFarEnd;
            cgameGlob->refdef.dof.nearBlur = ps->dofNearBlur;
            cgameGlob->refdef.dof.farBlur = ps->dofFarBlur;
        }
    }
}

void __cdecl CG_UpdateAdsDof(int32_t localClientNum, GfxDepthOfField *dof)
{
    uint32_t ScreenTargetEntity; // eax
    float v[4]; // [esp+2Ch] [ebp-8Ch] BYREF
    float diff[3]; // [esp+3Ch] [ebp-7Ch] BYREF
    float nearStart; // [esp+48h] [ebp-70h]
    float dt; // [esp+4Ch] [ebp-6Ch]
    int32_t targetCount; // [esp+50h] [ebp-68h]
    cg_s *cgameGlob; // [esp+54h] [ebp-64h]
    float nearEnd; // [esp+58h] [ebp-60h]
    centity_s *cent; // [esp+5Ch] [ebp-5Ch]
    float nearBlur; // [esp+60h] [ebp-58h]
    float farStart; // [esp+64h] [ebp-54h]
    int32_t targetIndex; // [esp+68h] [ebp-50h]
    trace_t trace; // [esp+6Ch] [ebp-4Ch] BYREF
    float targetDist; // [esp+98h] [ebp-20h]
    float traceDist; // [esp+9Ch] [ebp-1Ch]
    float farBlur; // [esp+A0h] [ebp-18h]
    playerState_s *ps; // [esp+A4h] [ebp-14h]
    float traceEnd[3]; // [esp+A8h] [ebp-10h] BYREF
    float farEnd; // [esp+B4h] [ebp-4h]

    iassert(dof);
    cgameGlob = CG_GetLocalClientGlobals(localClientNum);

    ps = &cgameGlob->predictedPlayerState;
    if (cgameGlob->predictedPlayerState.fWeaponPosFrac == 0.0f && ps->pm_type < PM_DEAD)
    {
        dof->nearStart = 0.0f;
        dof->nearEnd = 0.0f;
        dof->farStart = 5000.0f;
        dof->farEnd = 5000.0f;
        dof->nearBlur = 6.0f;
        dof->farBlur = 0.0f;
    }
    else
    {
        nearEnd = 10000.0f;
        farStart = -1.0f;
        targetCount = AimAssist_GetScreenTargetCount(localClientNum);
        for (targetIndex = 0; targetIndex < targetCount; ++targetIndex)
        {
            ScreenTargetEntity = AimAssist_GetScreenTargetEntity(localClientNum, targetIndex);
            cent = CG_GetEntity(localClientNum, ScreenTargetEntity);
            Vec3Sub(ps->origin, cent->pose.origin, diff);
            targetDist = Vec3Length(diff);
            if (nearEnd > targetDist - 30.0f)
                nearEnd = targetDist - 30.0f;
            if (farStart < targetDist + 30.0f)
                farStart = targetDist + 30.0f;
        }
        if (farStart >= (float)nearEnd)
        {
            if (nearEnd >= 50.0f)
            {
                if (nearEnd > 512.0f)
                    nearEnd = 512.0f;
            }
            else
            {
                nearEnd = 50.0f;
            }
            if (farStart <= 2500.0f)
            {
                if (farStart < 1000.0f)
                    farStart = 1000.0f;
            }
            else
            {
                farStart = 2500.0f;
            }
        }
        else
        {
            nearEnd = 256.0f;
            farStart = 2500.0f;
        }
        Vec3Mad(cgameGlob->refdef.vieworg, 8192.0f, cgameGlob->refdef.viewaxis[0], traceEnd);
        CG_TraceCapsule(
            &trace,
            cgameGlob->refdef.vieworg,
            (float *)vec3_origin,
            (float *)vec3_origin,
            traceEnd,
            ps->clientNum,
            MASK_ADS_DOF_TRACE);
        Vec3Lerp(cgameGlob->refdef.vieworg, traceEnd, trace.fraction, traceEnd);
        Vec3Sub(traceEnd, cgameGlob->refdef.vieworg, v);
        traceDist = Vec3Length(v);
        if (traceDist < (float)nearEnd)
            nearEnd = traceDist - 30.0f;
        if (nearEnd < 1.0f)
            nearEnd = 1.0f;
        if (traceDist > (float)farStart)
            farStart = traceDist;
        nearStart = 1.0f;
        farEnd = farStart * 4.0f;
        nearBlur = 6.0f;
        farBlur = 0.0f;
        dt = (float)cgameGlob->frametime * EQUAL_EPSILON;
        if (ps->fWeaponPosFrac == 1.0 || ps->pm_type >= PM_DEAD)
        {
            dof->nearStart = CG_UpdateAdsDofValue(dof->nearStart, nearStart, 50.0f, dt);
            dof->nearEnd = CG_UpdateAdsDofValue(dof->nearEnd, nearEnd, 50.0f, dt);
            dof->farStart = CG_UpdateAdsDofValue(dof->farStart, farStart, 400.0f, dt);
            dof->farEnd = CG_UpdateAdsDofValue(dof->farEnd, farEnd, 400.0f, dt);
            dof->nearBlur = CG_UpdateAdsDofValue(dof->nearBlur, nearBlur, 0.1f, dt);
            dof->farBlur = CG_UpdateAdsDofValue(dof->farBlur, farBlur, 0.1f, dt);
        }
        else
        {
            dof->nearStart = ps->fWeaponPosFrac * nearStart + (1.0f - ps->fWeaponPosFrac) * 0.0f;
            dof->nearEnd = ps->fWeaponPosFrac * nearEnd + (1.0f - ps->fWeaponPosFrac) * 0.0f;
            dof->farStart = ps->fWeaponPosFrac * farStart + (1.0f - ps->fWeaponPosFrac) * 5000.0f;
            dof->farEnd = ps->fWeaponPosFrac * farEnd + (1.0f - ps->fWeaponPosFrac) * 5000.0f;
            dof->nearBlur = ps->fWeaponPosFrac * nearBlur + (1.0f - ps->fWeaponPosFrac) * 6.0f;
            dof->farBlur = ps->fWeaponPosFrac * farBlur + (1.0f - ps->fWeaponPosFrac) * 0.0f;
        }
    }
}

double __cdecl CG_UpdateAdsDofValue(float currentValue, float targetValue, float maxChange, float dt)
{
    float changeVal; // [esp+0h] [ebp-4h]
    float changeVala; // [esp+0h] [ebp-4h]
    float maxChangea; // [esp+14h] [ebp+10h]

    maxChangea = maxChange / 0.05000000074505806 * dt;
    if (targetValue >= (double)currentValue)
    {
        if (targetValue > (double)currentValue)
        {
            changeVala = (targetValue - currentValue) * 0.5;
            if (maxChangea >= (double)changeVala)
            {
                if (changeVala < 1.0)
                    changeVala = 1.0;
            }
            else
            {
                changeVala = maxChangea;
            }
            if (targetValue >= currentValue + changeVala)
                return (float)(currentValue + changeVala);
            else
                return targetValue;
        }
    }
    else
    {
        changeVal = (currentValue - targetValue) * 0.5;
        if (maxChangea >= (double)changeVal)
        {
            if (changeVal < 1.0)
                changeVal = 1.0;
        }
        else
        {
            changeVal = maxChangea;
        }
        if (targetValue <= currentValue - changeVal)
            return (float)(currentValue - changeVal);
        else
            return targetValue;
    }
    return currentValue;
}

