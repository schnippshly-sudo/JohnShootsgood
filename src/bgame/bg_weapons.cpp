#if defined(KISAK_MP) && defined(KISAK_UNIFIED_T5_PROVIDER)
#define NOMINMAX
#include <windows.h>
#ifndef ARCH_x64
#define ARCH_x64
#endif
#define XBlock T5OatZoneBlock
#include <Game/T5/T5.h>
#undef XBlock
#endif
#include <universal/q_shared.h>
#include <algorithm>
#include "bg_public.h"
#include "bg_local.h"
#include <database/database.h>
#include <qcommon/mem_track.h>
#include <universal/surfaceflags.h>
#include <aim_assist/aim_assist.h>
#include <xanim/xanim.h>
#include <universal/com_files.h>
#include <database/db_t4_oat_adapter.h>
#include <database/db_iw4_render_view.h>
#if defined(KISAK_MP) && defined(KISAK_UNIFIED_T5_PROVIDER)
#include <gfx_d3d/t5_character_assets.h>
#endif

#ifdef KISAK_MP
#include <game_mp/g_main_mp.h>
#include <game_mp/iw3_campaign_coop.h>
#include <cgame_mp/cg_local_mp.h>
#elif KISAK_SP
#include <game/g_local.h>
#endif

void __cdecl InitWeaponDef(WeaponDef *weapDef);

//struct WeaponDef **bg_weaponDefs 82800908     bg_weapons.obj
//float (*)[29] penetrationDepthTable 82800f10     bg_weapons.obj
//uint32_t bg_lastParsedWeaponIndex 828010e4     bg_weapons.obj

int surfaceTypeSoundListCount;
WeaponDef *bg_weaponDefs[128];

const float MY_RELOADSTART_INTERUPT_IGNORE_FRAC = 0.4f;

WeaponDef *bg_weapAmmoTypes[128];
WeaponDef *bg_sharedAmmoCaps[128];
WeaponDef *bg_weapClips[128];
uint32_t bg_numAmmoTypes;
uint32_t bg_numSharedAmmoCaps;
uint32_t bg_numWeapClips;

bool penetrationDepthTableLoaded;
float penetrationDepthTable[4][29];

uint32_t bg_lastParsedWeaponIndex;

namespace
{
    bool bg_weaponDefStringRefsOwnedByFileLoader[ARRAY_COUNT(bg_weaponDefs)] = {};
    bool s_lastWeaponDefLoadOwnsFileStrings = false;

#ifdef KISAK_MP
    const char *BG_CopyIW4WeaponString(const std::string &value, const char *fallback, const char *allocationName)
    {
        const char *source = value.empty() ? fallback : value.c_str();
        const size_t length = std::strlen(source);
        char *copy = reinterpret_cast<char *>(Hunk_AllocLow(
            static_cast<uint32_t>(length + 1), allocationName, 9));
        Com_Memcpy(copy, source, length + 1);
        return copy;
    }

    WeaponDef *BG_BuildIW4CampaignWeaponDef(const IW4OatWeaponGameplayData &source)
    {
        weapType_t weaponType;
        switch (source.weaponType)
        {
        case 0: weaponType = WEAPTYPE_BULLET; break;
        case 1: weaponType = WEAPTYPE_GRENADE; break;
        case 2: weaponType = WEAPTYPE_PROJECTILE; break;
        default:
            Com_PrintError(CON_CHANNEL_PLAYERWEAP,
                "IW4 weapon '%s' uses weapon type %d, which has no IW3 runtime equivalent.\n",
                source.internalName.c_str(), source.weaponType);
            return nullptr;
        }

        weapClass_t weaponClass;
        switch (source.weaponClass)
        {
        case 0: weaponClass = WEAPCLASS_RIFLE; break;
        // IW3 has no sniper class. The IW4 sniper still carries its original
        // player animation type and animation clips below, so use the nearest
        // rifle class for shared IW3 dispatch without discarding its assets.
        case 1: weaponClass = WEAPCLASS_RIFLE; break;
        case 2: weaponClass = WEAPCLASS_MG; break;
        case 3: weaponClass = WEAPCLASS_SMG; break;
        case 4: weaponClass = WEAPCLASS_SPREAD; break;
        case 5: weaponClass = WEAPCLASS_PISTOL; break;
        case 6: weaponClass = WEAPCLASS_GRENADE; break;
        case 7: weaponClass = WEAPCLASS_ROCKETLAUNCHER; break;
        case 8: weaponClass = WEAPCLASS_TURRET; break;
        case 10: weaponClass = WEAPCLASS_NON_PLAYER; break;
        case 11: weaponClass = WEAPCLASS_ITEM; break;
        default:
            Com_PrintError(CON_CHANNEL_PLAYERWEAP,
                "IW4 weapon '%s' uses weapon class %d, which has no IW3 runtime equivalent.\n",
                source.internalName.c_str(), source.weaponClass);
            return nullptr;
        }

        ImpactType impactType;
        switch (source.impactType)
        {
        case 0: impactType = IMPACT_TYPE_NONE; break;
        case 1: impactType = IMPACT_TYPE_BULLET_SMALL; break;
        case 2: impactType = IMPACT_TYPE_BULLET_LARGE; break;
        case 3: impactType = IMPACT_TYPE_BULLET_AP; break;
        case 5: impactType = IMPACT_TYPE_SHOTGUN; break;
        case 7: impactType = IMPACT_TYPE_GRENADE_BOUNCE; break;
        case 8: impactType = IMPACT_TYPE_GRENADE_EXPLODE; break;
        case 9: impactType = IMPACT_TYPE_ROCKET_EXPLODE; break;
        case 10: impactType = IMPACT_TYPE_PROJECTILE_DUD; break;
        default:
            Com_PrintError(CON_CHANNEL_PLAYERWEAP,
                "IW4 weapon '%s' uses impact type %d, which has no faithful IW3 mapping.\n",
                source.internalName.c_str(), source.impactType);
            return nullptr;
        }

        if (source.penetrateType < PENETRATE_TYPE_NONE || source.penetrateType >= PENETRATE_TYPE_COUNT
            || source.inventoryType < WEAPINVENTORY_PRIMARY || source.inventoryType >= WEAPINVENTORYCOUNT
            || source.fireType < WEAPON_FIRETYPE_FULLAUTO || source.fireType >= WEAPON_FIRETYPECOUNT
            || source.offhandClass < OFFHAND_CLASS_NONE || source.offhandClass >= OFFHAND_CLASS_COUNT
            || source.stance < WEAPSTANCE_STAND || source.stance >= WEAPSTANCE_NUM
            || source.ammoCounterClip < AMMO_COUNTER_CLIP_NONE
            || source.ammoCounterClip >= AMMO_COUNTER_CLIP_COUNT
            || source.internalName.empty() || source.locationDamageMultipliers.size() < 19)
        {
            Com_PrintError(CON_CHANNEL_PLAYERWEAP,
                "IW4 weapon '%s' has an incompatible enum, name, or location-damage layout; refusing registration.\n",
                source.internalName.empty() ? "<unnamed>" : source.internalName.c_str());
            return nullptr;
        }

        WeaponDef *out = reinterpret_cast<WeaponDef *>(Hunk_AllocLow(sizeof(WeaponDef),
            "BG_BuildIW4CampaignWeaponDef", 9));
        std::memset(out, 0, sizeof(*out));
        // Match the shared load-object initialization contract so every
        // string field that later registration code probes is a valid empty
        // string rather than a null pointer.
        InitWeaponDef(out);
        static const char empty[] = "";
        out->szInternalName = BG_CopyIW4WeaponString(source.internalName, empty, "IW4 weapon name");
        out->szDisplayName = BG_CopyIW4WeaponString(source.displayName,
            source.internalName.c_str(), "IW4 weapon display name");
        out->szOverlayName = empty;
        out->szModeName = empty;
        out->szAmmoName = BG_CopyIW4WeaponString(source.ammoName, empty, "IW4 weapon ammo name");
        out->szClipName = BG_CopyIW4WeaponString(source.clipName, empty, "IW4 weapon clip name");
        out->szSharedAmmoCapName = BG_CopyIW4WeaponString(
            source.sharedAmmoCapName, empty, "IW4 weapon shared ammo cap name");
        out->szAltWeaponName = BG_CopyIW4WeaponString(source.altWeaponName, empty, "IW4 weapon alternate name");

        out->weapType = weaponType;
        out->weapClass = weaponClass;
        out->penetrateType = static_cast<PenetrateType>(source.penetrateType);
        out->impactType = impactType;
        out->inventoryType = static_cast<weapInventoryType_t>(source.inventoryType);
        out->fireType = static_cast<weapFireType_t>(source.fireType);
        out->offhandClass = static_cast<OffhandClass>(source.offhandClass);
        out->stance = static_cast<weapStance_t>(source.stance);
        out->ammoCounterClip = static_cast<ammoCounterClipType_t>(source.ammoCounterClip);
        out->playerAnimType = source.playerAnimType;
        out->iStartAmmo = source.startAmmo;
        out->iMaxAmmo = source.maxAmmo;
        out->iClipSize = source.clipSize;
        out->shotCount = source.shotCount;
        out->iSharedAmmoCap = source.sharedAmmoCap;
        out->damage = source.damage;
        out->playerDamage = source.playerDamage;
        out->iMeleeDamage = source.meleeDamage;
        out->iDamageType = source.damageType;
        out->iFireDelay = source.fireDelay;
        out->iMeleeDelay = source.meleeDelay;
        out->meleeChargeDelay = source.meleeChargeDelay;
        out->iDetonateDelay = source.detonateDelay;
        out->iFireTime = source.fireTime;
        out->iRechamberTime = source.rechamberTime;
        out->iRechamberBoltTime = source.rechamberBoltTime;
        out->iHoldFireTime = source.holdFireTime;
        out->iDetonateTime = source.detonateTime;
        out->iMeleeTime = source.meleeTime;
        out->meleeChargeTime = source.meleeChargeTime;
        out->iReloadTime = source.reloadTime;
        out->iReloadEmptyTime = source.reloadEmptyTime;
        out->iReloadAddTime = source.reloadAddTime;
        out->iReloadStartTime = source.reloadStartTime;
        out->iReloadStartAddTime = source.reloadStartAddTime;
        out->iReloadEndTime = source.reloadEndTime;
        out->iDropTime = source.dropTime;
        out->iRaiseTime = source.raiseTime;
        out->iAltDropTime = source.altDropTime;
        out->iAltRaiseTime = source.altRaiseTime;
        out->quickDropTime = source.quickDropTime;
        out->quickRaiseTime = source.quickRaiseTime;
        out->iFirstRaiseTime = source.firstRaiseTime;
        out->iEmptyRaiseTime = source.emptyRaiseTime;
        out->iEmptyDropTime = source.emptyDropTime;
        out->iAdsTransInTime = source.adsTransInTime;
        out->iAdsTransOutTime = source.adsTransOutTime;
        out->minDamage = static_cast<int>(source.minDamage);
        out->minPlayerDamage = static_cast<int>(source.minPlayerDamage);
        out->fMinDamageRange = source.minDamageRange;
        out->fMaxDamageRange = source.maxDamageRange;
        out->autoAimRange = source.autoAimRange;
        out->aimAssistRange = source.aimAssistRange;
        out->aimAssistRangeAds = source.aimAssistRangeAds;
        out->aimPadding = source.aimPadding;
        out->enemyCrosshairRange = source.enemyCrosshairRange;
        out->moveSpeedScale = source.moveSpeedScale;
        out->adsMoveSpeedScale = source.adsMoveSpeedScale;
        out->sprintDurationScale = source.sprintDurationScale;
        out->fAdsZoomFov = source.adsZoomFov;
        out->fAdsZoomInFrac = source.adsZoomInFrac;
        out->fAdsZoomOutFrac = source.adsZoomOutFrac;
        out->fHipSpreadStandMin = source.hipSpreadStandMin;
        out->fHipSpreadDuckedMin = source.hipSpreadDuckedMin;
        out->fHipSpreadProneMin = source.hipSpreadProneMin;
        out->hipSpreadStandMax = source.hipSpreadStandMax;
        out->hipSpreadDuckedMax = source.hipSpreadDuckedMax;
        out->hipSpreadProneMax = source.hipSpreadProneMax;
        out->fHipSpreadDecayRate = source.hipSpreadDecayRate;
        out->fHipSpreadFireAdd = source.hipSpreadFireAdd;
        out->fHipSpreadTurnAdd = source.hipSpreadTurnAdd;
        out->fHipSpreadMoveAdd = source.hipSpreadMoveAdd;
        out->fAdsSpread = source.adsSpread;
        out->fAdsAimPitch = source.adsAimPitch;
        out->fAdsCrosshairInFrac = source.adsCrosshairInFrac;
        out->fAdsCrosshairOutFrac = source.adsCrosshairOutFrac;
        out->bRifleBullet = source.rifleBullet;
        out->armorPiercing = source.armorPiercing;
        out->bBoltAction = source.boltAction;
        out->aimDownSight = source.aimDownSight;
        out->bRechamberWhileAds = source.rechamberWhileAds;
        out->noAdsWhenMagEmpty = source.noAdsWhenMagEmpty;
        out->avoidDropCleanup = source.avoidDropCleanup;
        out->cancelAutoHolsterWhenEmpty = source.cancelAutoHolsterWhenEmpty;
        out->suppressAmmoReserveDisplay = source.suppressAmmoReserveDisplay;
        out->enhanced = source.enhanced;
        out->bNoPartialReload = source.noPartialReload;
        out->bSegmentedReload = source.segmentedReload;
        out->blocksProne = source.blocksProne;
        out->silenced = source.silenced;
        std::copy_n(source.locationDamageMultipliers.begin(), ARRAY_COUNT(out->locationDamageMultipliers),
            std::begin(out->locationDamageMultipliers));
        out->fOOPosAnimLength[0] = 1.0f / static_cast<float>(out->iAdsTransInTime > 0 ? out->iAdsTransInTime : 300);
        out->fOOPosAnimLength[1] = 1.0f / static_cast<float>(out->iAdsTransOutTime > 0 ? out->iAdsTransOutTime : 500);

        std::fill(std::begin(out->szXAnims), std::end(out->szXAnims), empty);
        // IW4 inserts breach_raise before drop and three stunned animations
        // before detonate; these have no IW3 slots, so map by name position
        // instead of copying the 37-entry array into the 33-entry runtime.
        static constexpr int iw4ToIw3WeaponAnim[] = {
            0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14,
            -1, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24,
            -1, -1, -1, 25, 26, 27, 28, 29, 30, 31, 32
        };
        static_assert(ARRAY_COUNT(iw4ToIw3WeaponAnim) == 37);
        for (size_t sourceAnim = 0; sourceAnim < source.animationNames.size()
            && sourceAnim < ARRAY_COUNT(iw4ToIw3WeaponAnim); ++sourceAnim)
        {
            const int runtimeAnim = iw4ToIw3WeaponAnim[sourceAnim];
            if (runtimeAnim < 0 || source.animationNames[sourceAnim].empty())
                continue;
            out->szXAnims[runtimeAnim] = BG_CopyIW4WeaponString(
                source.animationNames[sourceAnim], empty, "IW4 weapon animation name");
        }

        for (size_t modelIndex = 0; modelIndex < source.viewModelNames.size()
            && modelIndex < ARRAY_COUNT(out->gunXModel); ++modelIndex)
        {
            const std::string &modelName = source.viewModelNames[modelIndex];
            if (modelName.empty())
                continue;
            std::string modelError;
            out->gunXModel[modelIndex] = DB_IW4OatAcquireSkeletalXModel(modelName.c_str(), modelError);
            if (!out->gunXModel[modelIndex])
            {
                Com_PrintError(CON_CHANNEL_PLAYERWEAP,
                    "IW4 weapon '%s' viewmodel '%s' could not enter the DObj skeleton path: %s\n",
                    out->szInternalName, modelName.c_str(), modelError.c_str());
                return nullptr;
            }
        }
        if (!source.handModelName.empty())
        {
            std::string modelError;
            out->handXModel = DB_IW4OatAcquireSkeletalXModel(source.handModelName.c_str(), modelError);
            if (!out->handXModel)
            {
                Com_PrintError(CON_CHANNEL_PLAYERWEAP,
                    "IW4 weapon '%s' hands model '%s' could not enter the DObj skeleton path: %s\n",
                    out->szInternalName, source.handModelName.c_str(), modelError.c_str());
                return nullptr;
            }
        }
        for (size_t modelIndex = 0; modelIndex < source.worldModelNames.size()
            && modelIndex < ARRAY_COUNT(out->worldModel); ++modelIndex)
        {
            const std::string &modelName = source.worldModelNames[modelIndex];
            if (modelName.empty())
                continue;
            std::string modelError;
            out->worldModel[modelIndex] = DB_IW4OatAcquireSkeletalXModel(modelName.c_str(), modelError);
            if (!out->worldModel[modelIndex])
            {
                Com_PrintError(CON_CHANNEL_PLAYERWEAP,
                    "IW4 weapon '%s' world model '%s' could not enter the DObj skeleton path: %s\n",
                    out->szInternalName, modelName.c_str(), modelError.c_str());
                return nullptr;
            }
        }
        return out;
    }

    WeaponDef *BG_LoadIW4CampaignWeaponDef(const char *name)
    {
        IW4OatWeaponGameplayData source;
        std::string error;
        if (!DB_IW4OatGetWeaponGameplayData(name, source, error))
        {
            Com_PrintError(CON_CHANNEL_PLAYERWEAP,
                "IW4 campaign weapon '%s' could not be resolved: %s\n", name, error.c_str());
            return nullptr;
        }
        return BG_BuildIW4CampaignWeaponDef(source);
    }

#if defined(KISAK_UNIFIED_T5_PROVIDER)
    // Project supported native definitions into the shared simulation. Models
    // and animation assets remain owned by T5.
    WeaponDef *BG_LoadT5NativeWeapon(const char *name)
    {
        std::string error;
        auto assets=T5CharacterAssets::Acquire(error);
        T5NativeWeaponAssets weapon;
        if(!assets || !assets->ResolveWeapon(name+3,weapon,error))
        {
            Com_PrintWarning(CON_CHANNEL_PLAYERWEAP,"T5 weapon %s: %s\n",name,error.c_str());
            return nullptr;
        }
        const auto *variant=weapon.variant.As<T5::WeaponVariantDef>();
        const auto *source=variant->weapDef;
        const bool bullet=source && source->weapType==T5::WEAPTYPE_BULLET &&
            source->inventoryType==T5::WEAPINVENTORY_PRIMARY &&
            (source->weapClass==T5::WEAPCLASS_RIFLE || source->weapClass==T5::WEAPCLASS_SMG ||
             source->weapClass==T5::WEAPCLASS_PISTOL);
        const bool grenade=source && source->weapType==T5::WEAPTYPE_GRENADE &&
            source->weapClass==T5::WEAPCLASS_GRENADE && source->inventoryType==T5::WEAPINVENTORY_OFFHAND &&
            (source->offhandClass==T5::OFFHAND_CLASS_FRAG_GRENADE ||
             source->offhandClass==T5::OFFHAND_CLASS_FLASH_GRENADE);
        if(!source || (!bullet && !grenade) ||
           source->fireType<0 || source->fireType>=T5::WEAPON_FIRETYPE_STACKED ||
           (bullet && (source->impactType<0 || source->impactType>T5::IMPACT_TYPE_BULLET_AP)) ||
           (grenade && source->impactType!=T5::IMPACT_TYPE_NONE && source->impactType!=T5::IMPACT_TYPE_GRENADE_BOUNCE &&
            source->impactType!=T5::IMPACT_TYPE_GRENADE_EXPLODE) ||
           (grenade && (source->stickiness!=T5::WEAPSTICKINESS_NONE ||
            source->projExplosion<0 || source->projExplosion>=T5::WEAPPROJEXP_NUM)) ||
           !variant->szAmmoName || !variant->szClipName || (bullet && !source->locationDamageMultipliers))
        {
            Com_PrintWarning(CON_CHANNEL_PLAYERWEAP,
                "Unsupported native T5 weapon %s: type=%d class=%d inventory=%d fire=%d impact=%d offhand=%d stickiness=%d explosion=%d ammo=%d clip=%d\n",
                name,source?int(source->weapType):-1,source?int(source->weapClass):-1,
                source?int(source->inventoryType):-1,source?int(source->fireType):-1,
                source?int(source->impactType):-1,source?int(source->offhandClass):-1,
                source?int(source->stickiness):-1,source?int(source->projExplosion):-1,
                variant->szAmmoName!=nullptr,variant->szClipName!=nullptr);
            return nullptr;
        }
        auto *out=reinterpret_cast<WeaponDef *>(Hunk_AllocLow(sizeof(WeaponDef),"T5 shared weapon simulation",9));
        std::memset(out,0,sizeof(*out));
        InitWeaponDef(out);
        static const char empty[]="";
        auto copy=[&](const char *value) {
            return BG_CopyIW4WeaponString(value?value:empty,empty,"T5 weapon string");
        };
        out->szInternalName=copy(name);
        out->szDisplayName=copy(variant->szDisplayName);
        out->szOverlayName=empty;
        out->szModeName=empty;
        // Empty native names cannot identify independent ammunition pools in
        // the shared registry. Keep those pools scoped to this T5 weapon.
        out->szAmmoName=copy(variant->szAmmoName && *variant->szAmmoName ? variant->szAmmoName : name);
        out->szClipName=copy(variant->szClipName && *variant->szClipName ? variant->szClipName : name);
        out->szSharedAmmoCapName=copy(source->szSharedAmmoCapName);
        out->szAltWeaponName=empty;
        std::fill(std::begin(out->szXAnims),std::end(out->szXAnims),empty);
        out->weapType=bullet?WEAPTYPE_BULLET:WEAPTYPE_GRENADE;
        out->weapClass=grenade?WEAPCLASS_GRENADE:source->weapClass==T5::WEAPCLASS_RIFLE?WEAPCLASS_RIFLE:
            source->weapClass==T5::WEAPCLASS_SMG?WEAPCLASS_SMG:WEAPCLASS_PISTOL;
        out->penetrateType=static_cast<PenetrateType>(source->penetrateType);
        out->impactType=grenade?(source->impactType==T5::IMPACT_TYPE_NONE?IMPACT_TYPE_NONE:
            source->impactType==T5::IMPACT_TYPE_GRENADE_BOUNCE?IMPACT_TYPE_GRENADE_BOUNCE:
            IMPACT_TYPE_GRENADE_EXPLODE):static_cast<ImpactType>(source->impactType);
        out->inventoryType=grenade?WEAPINVENTORY_OFFHAND:WEAPINVENTORY_PRIMARY;
        out->fireType=static_cast<weapFireType_t>(source->fireType);
        out->offhandClass=grenade?(source->offhandClass==T5::OFFHAND_CLASS_FRAG_GRENADE?
            OFFHAND_CLASS_FRAG_GRENADE:OFFHAND_CLASS_FLASH_GRENADE):OFFHAND_CLASS_NONE;
        out->stance=static_cast<weapStance_t>(source->stance);
        out->playerAnimType=source->playerAnimType;
        out->iClipSize=variant->iClipSize;
        // T5 can express ammunition counts in magazines. The shared player
        // simulation stores individual rounds.
        auto ammoRounds=[&](int count) {
            const int64_t rounds=static_cast<int64_t>(count) *
                (source->ammoCountClipRelative ? out->iClipSize : 1);
            return static_cast<int>(std::clamp<int64_t>(rounds,0,32767));
        };
        out->iStartAmmo=ammoRounds(source->iStartAmmo);
        out->iMaxAmmo=ammoRounds(source->iMaxAmmo);
        out->bClipOnly=source->bClipOnly;
        out->shotCount=source->shotCount;
        out->iSharedAmmoCap=source->iSharedAmmoCap;
        out->damage=source->damage;
        out->playerDamage=source->playerDamage;
        out->minDamage=source->minDamage;
        out->minPlayerDamage=source->minPlayerDamage;
        out->fMinDamageRange=source->fMinDamageRange;
        out->fMaxDamageRange=source->fMaxDamageRange;
        out->iMeleeDamage=source->iMeleeDamage;
        out->iDamageType=source->iDamageType;
        out->iFireDelay=source->iFireDelay;
        out->iFireTime=source->iFireTime;
        out->iRechamberTime=source->iRechamberTime;
        out->iRechamberBoltTime=source->iRechamberBoltTime;
        out->iHoldFireTime=source->iHoldFireTime;
        out->iMeleeTime=source->iMeleeTime;
        out->iMeleeDelay=source->iMeleeDelay;
        out->iReloadTime=variant->iReloadTime;
        out->iReloadEmptyTime=variant->iReloadEmptyTime;
        out->iReloadAddTime=source->iReloadAddTime;
        out->iReloadStartTime=source->iReloadStartTime;
        out->iReloadStartAddTime=source->iReloadStartAddTime;
        out->iReloadEndTime=source->iReloadEndTime;
        out->iDropTime=source->iDropTime;
        out->iRaiseTime=source->iRaiseTime;
        out->iFirstRaiseTime=source->iFirstRaiseTime;
        out->iAdsTransInTime=variant->iAdsTransInTime;
        out->iAdsTransOutTime=variant->iAdsTransOutTime;
        out->fAdsZoomFov=variant->fAdsZoomFov1;
        out->fAdsZoomInFrac=variant->fAdsZoomInFrac;
        out->fAdsZoomOutFrac=variant->fAdsZoomOutFrac;
        // The shared view-position calculation consumes these authored
        // channels. Leaving them zero makes the native model remain at the
        // camera origin during stance and movement transitions.
        std::copy_n(source->vStandMove,3,out->vStandMove);
        std::copy_n(source->vStandRot,3,out->vStandRot);
        std::copy_n(source->vDuckedOfs,3,out->vDuckedOfs);
        std::copy_n(source->vDuckedMove,3,out->vDuckedMove);
        std::copy_n(source->vDuckedRot,3,out->vDuckedRot);
        std::copy_n(source->vProneOfs,3,out->vProneOfs);
        std::copy_n(source->vProneMove,3,out->vProneMove);
        out->fPosMoveRate=source->fPosMoveRate;
        out->fPosProneMoveRate=source->fPosProneMoveRate;
        out->fStandMoveMinSpeed=source->fStandMoveMinSpeed;
        out->fDuckedMoveMinSpeed=source->fDuckedMoveMinSpeed;
        out->fProneMoveMinSpeed=source->fProneMoveMinSpeed;
        out->fPosRotRate=source->fPosRotRate;
        out->fPosProneRotRate=source->fPosProneRotRate;
        out->fStandRotMinSpeed=source->fStandRotMinSpeed;
        out->fDuckedRotMinSpeed=source->fDuckedRotMinSpeed;
        out->fProneRotMinSpeed=source->fProneRotMinSpeed;
        out->fOOPosAnimLength[0]=variant->fOOPosAnimLength[0];
        out->fOOPosAnimLength[1]=variant->fOOPosAnimLength[1];
        out->autoAimRange=source->autoAimRange;
        out->aimAssistRange=source->aimAssistRange;
        out->aimAssistRangeAds=variant->fAimAssistRangeAds;
        out->aimPadding=source->aimPadding;
        out->enemyCrosshairRange=source->enemyCrosshairRange;
        out->moveSpeedScale=source->moveSpeedScale;
        out->adsMoveSpeedScale=source->adsMoveSpeedScale;
        out->sprintDurationScale=source->sprintDurationScale;
        out->fHipSpreadStandMin=source->fHipSpreadStandMin;
        out->fHipSpreadDuckedMin=source->fHipSpreadDuckedMin;
        out->fHipSpreadProneMin=source->fHipSpreadProneMin;
        out->hipSpreadStandMax=source->hipSpreadStandMax;
        out->hipSpreadDuckedMax=source->hipSpreadDuckedMax;
        out->hipSpreadProneMax=source->hipSpreadProneMax;
        out->fHipSpreadDecayRate=source->fHipSpreadDecayRate;
        out->fHipSpreadFireAdd=source->fHipSpreadFireAdd;
        out->fHipSpreadTurnAdd=source->fHipSpreadTurnAdd;
        out->fHipSpreadMoveAdd=source->fHipSpreadMoveAdd;
        out->fAdsSpread=source->fAdsSpread;
        out->fAdsAimPitch=source->fAdsAimPitch;
        out->fAdsCrosshairInFrac=source->fAdsCrosshairInFrac;
        out->fAdsCrosshairOutFrac=source->fAdsCrosshairOutFrac;
        out->bRifleBullet=source->bRifleBullet;
        out->armorPiercing=source->armorPiercing;
        out->bBoltAction=source->bBoltAction;
        out->aimDownSight=source->aimDownSight;
        out->bRechamberWhileAds=source->bRechamberWhileAds;
        out->bNoPartialReload=source->bNoPartialReload;
        out->bSegmentedReload=source->bSegmentedReload;
        out->blocksProne=source->blocksProne;
        out->silenced=variant->bSilenced;
        if(source->locationDamageMultipliers)
            std::copy_n(source->locationDamageMultipliers,ARRAY_COUNT(out->locationDamageMultipliers),
                        std::begin(out->locationDamageMultipliers));
        if(grenade)
        {
            out->fuseTime=source->fuseTime;
            out->aiFuseTime=source->aiFuseTime;
            out->iExplosionRadius=source->iExplosionRadius;
            out->iExplosionRadiusMin=source->iExplosionRadiusMin;
            out->iExplosionInnerDamage=source->iExplosionInnerDamage;
            out->iExplosionOuterDamage=source->iExplosionOuterDamage;
            out->damageConeAngle=source->damageConeAngle;
            out->iProjectileSpeed=source->iProjectileSpeed;
            out->iProjectileSpeedUp=source->iProjectileSpeedUp;
            out->iProjectileSpeedForward=source->iProjectileSpeedForward;
            out->iProjectileActivateDist=source->iProjectileActivateDist;
            out->projLifetime=source->projLifetime;
            out->timeToAccelerate=source->timeToAccelerate;
            out->projectileCurvature=source->projectileCurvature;
            out->projExplosion=static_cast<weapProjExposion_t>(source->projExplosion);
            out->bProjImpactExplode=source->bProjImpactExplode;
            out->stickiness=WEAPSTICKINESS_NONE;
            out->hasDetonator=source->hasDetonator;
            out->timedDetonation=source->timedDetonation;
            out->rotate=source->rotate;
            out->holdButtonToThrow=source->holdButtonToThrow;
            out->freezeMovementWhenFiring=source->freezeMovementWhenFiring;
            if(source->parallelBounce) std::copy_n(source->parallelBounce,ARRAY_COUNT(out->parallelBounce),out->parallelBounce);
            if(source->perpendicularBounce) std::copy_n(source->perpendicularBounce,ARRAY_COUNT(out->perpendicularBounce),out->perpendicularBounce);
        }
        Com_Printf(CON_CHANNEL_PLAYERWEAP,"T5 weapon simulation %s variantZone=%llu world=%s clip=%d start=%d max=%d clipRelative=%d ammoName=%s clipName=%s\n",name,
            static_cast<unsigned long long>(weapon.variant.handle.zoneId),
            weapon.worldModel.handle.identity.normalizedName.c_str(),out->iClipSize,out->iStartAmmo,out->iMaxAmmo,
            source->ammoCountClipRelative,out->szAmmoName,out->szClipName);
        return out;
    }
#endif
#endif

    WeaponDef *BG_BuildT4GameplayWeaponDef(const char *requestedName)
    {
        T4OatWeaponGameplayData source;
        if (!DB_T4OatGetWeaponGameplayData(requestedName, source))
            return nullptr;

        weapType_t weaponType;
        if (!I_stricmp(source.script.weaponType.c_str(), "bullet")) weaponType = WEAPTYPE_BULLET;
        else if (!I_stricmp(source.script.weaponType.c_str(), "grenade")) weaponType = WEAPTYPE_GRENADE;
        else if (!I_stricmp(source.script.weaponType.c_str(), "projectile")) weaponType = WEAPTYPE_PROJECTILE;
        else if (!I_stricmp(source.script.weaponType.c_str(), "binoculars")) weaponType = WEAPTYPE_BINOCULARS;
        else if (!I_stricmp(source.script.weaponType.c_str(), "gas")) weaponType = WEAPTYPE_GAS;
        else if (!I_stricmp(source.script.weaponType.c_str(), "bomb")) weaponType = WEAPTYPE_BOMB;
        else if (!I_stricmp(source.script.weaponType.c_str(), "mine")) weaponType = WEAPTYPE_MINE;
        else
        {
            Com_PrintError(CON_CHANNEL_PLAYERWEAP,
                "T4 weapon '%s' uses unsupported IW3 weapon type '%s'; refusing registration.\n",
                requestedName, source.script.weaponType.c_str());
            return nullptr;
        }

        weapClass_t weaponClass;
        if (!I_stricmp(source.script.weaponClass.c_str(), "rifle")) weaponClass = WEAPCLASS_RIFLE;
        else if (!I_stricmp(source.script.weaponClass.c_str(), "mg")) weaponClass = WEAPCLASS_MG;
        else if (!I_stricmp(source.script.weaponClass.c_str(), "smg")) weaponClass = WEAPCLASS_SMG;
        else if (!I_stricmp(source.script.weaponClass.c_str(), "spread")) weaponClass = WEAPCLASS_SPREAD;
        else if (!I_stricmp(source.script.weaponClass.c_str(), "pistol")) weaponClass = WEAPCLASS_PISTOL;
        else if (!I_stricmp(source.script.weaponClass.c_str(), "grenade")) weaponClass = WEAPCLASS_GRENADE;
        else if (!I_stricmp(source.script.weaponClass.c_str(), "rocketlauncher")) weaponClass = WEAPCLASS_ROCKETLAUNCHER;
        else if (!I_stricmp(source.script.weaponClass.c_str(), "turret")) weaponClass = WEAPCLASS_TURRET;
        else if (!I_stricmp(source.script.weaponClass.c_str(), "non-player")) weaponClass = WEAPCLASS_NON_PLAYER;
        else if (!I_stricmp(source.script.weaponClass.c_str(), "item")) weaponClass = WEAPCLASS_ITEM;
        else if (!I_stricmp(source.script.weaponClass.c_str(), "gas")) weaponClass = WEAPCLASS_GAS;
        else
        {
            Com_PrintError(CON_CHANNEL_PLAYERWEAP,
                "T4 weapon '%s' uses unsupported IW3 weapon class '%s'; refusing registration.\n",
                requestedName, source.script.weaponClass.c_str());
            return nullptr;
        }

        weapInventoryType_t inventoryType;
        if (!I_stricmp(source.script.inventoryType.c_str(), "primary")) inventoryType = WEAPINVENTORY_PRIMARY;
        else if (!I_stricmp(source.script.inventoryType.c_str(), "offhand")) inventoryType = WEAPINVENTORY_OFFHAND;
        else if (!I_stricmp(source.script.inventoryType.c_str(), "item")) inventoryType = WEAPINVENTORY_ITEM;
        else if (!I_stricmp(source.script.inventoryType.c_str(), "altmode")) inventoryType = WEAPINVENTORY_ALTMODE;
        else return nullptr;

        weapFireType_t fireType;
        if (!I_stricmp(source.script.fireType.c_str(), "fullauto")) fireType = WEAPON_FIRETYPE_FULLAUTO;
        else if (!I_stricmp(source.script.fireType.c_str(), "singleshot")) fireType = WEAPON_FIRETYPE_SINGLESHOT;
        else if (!I_stricmp(source.script.fireType.c_str(), "burstfire2")) fireType = WEAPON_FIRETYPE_BURSTFIRE2;
        else if (!I_stricmp(source.script.fireType.c_str(), "burstfire3")) fireType = WEAPON_FIRETYPE_BURSTFIRE3;
        else if (!I_stricmp(source.script.fireType.c_str(), "burstfire4")) fireType = WEAPON_FIRETYPE_BURSTFIRE4;
        else return nullptr;

        ImpactType impactType;
        switch (source.impactType)
        {
        case 0: impactType = IMPACT_TYPE_NONE; break;
        case 1: impactType = IMPACT_TYPE_BULLET_SMALL; break;
        case 2: impactType = IMPACT_TYPE_BULLET_LARGE; break;
        case 3: impactType = IMPACT_TYPE_BULLET_AP; break;
        case 4: impactType = IMPACT_TYPE_SHOTGUN; break;
        case 5: impactType = IMPACT_TYPE_GRENADE_BOUNCE; break;
        case 6: impactType = IMPACT_TYPE_GRENADE_EXPLODE; break;
        // T4 distinguishes rifle-grenade impacts, while IW3 has only the
        // generic grenade-explosion impact profile. Keep the original T4
        // projectile/explosion data below; this maps only the surface-impact
        // category needed by the IW3 WeaponDef representation.
        case 7: impactType = IMPACT_TYPE_GRENADE_EXPLODE; break;
        case 8: impactType = IMPACT_TYPE_ROCKET_EXPLODE; break;
        case 9: impactType = IMPACT_TYPE_PROJECTILE_DUD; break;
        default:
            Com_PrintError(CON_CHANNEL_PLAYERWEAP,
                "T4 weapon '%s' impact type %d has no IW3 equivalent; refusing registration.\n",
                requestedName, source.impactType);
            return nullptr;
        }

        if (source.penetrateType < PENETRATE_TYPE_NONE || source.penetrateType >= PENETRATE_TYPE_COUNT
            || source.offhandClass < OFFHAND_CLASS_NONE || source.offhandClass >= OFFHAND_CLASS_COUNT
            || source.ammoCounterClip < AMMO_COUNTER_CLIP_NONE
            || source.ammoCounterClip >= AMMO_COUNTER_CLIP_COUNT
            || source.stance < WEAPSTANCE_STAND || source.stance >= WEAPSTANCE_NUM
            || source.locationDamageMultipliers.size()
                != sizeof(((WeaponDef *)nullptr)->locationDamageMultipliers) / sizeof(float))
        {
            Com_PrintError(CON_CHANNEL_PLAYERWEAP,
                "T4 weapon '%s' has an incompatible damage or stance layout; refusing registration.\n",
                requestedName);
            return nullptr;
        }

        WeaponDef *out = reinterpret_cast<WeaponDef *>(Hunk_AllocLow(sizeof(WeaponDef),
            "BG_BuildT4GameplayWeaponDef", 9));
        std::memset(out, 0, sizeof(*out));
        static const char empty[] = "";
        out->szInternalName = source.internalName;
        for (size_t graph = 0; graph < std::size(source.accuracyGraphs); ++graph)
        {
            const auto &knots = source.accuracyGraphs[graph];
            if (knots.empty())
                continue;
            const size_t bytes = knots.size() * sizeof(float[2]);
            auto *storage = reinterpret_cast<float (*)[2]>(Hunk_AllocLow(
                static_cast<uint32_t>(bytes * 2), "T4 weapon accuracy graphs", 9));
            out->accuracyGraphName[graph] = source.accuracyGraphNames[graph];
            out->accuracyGraphKnots[graph] = storage;
            out->originalAccuracyGraphKnots[graph] = storage + knots.size();
            out->accuracyGraphKnotCount[graph] = static_cast<int>(knots.size());
            out->originalAccuracyGraphKnotCount[graph] = static_cast<int>(knots.size());
            for (size_t i = 0; i < knots.size(); ++i)
            {
                storage[i][0] = storage[knots.size() + i][0] = knots[i][0];
                storage[i][1] = storage[knots.size() + i][1] = knots[i][1];
            }
        }
        out->szDisplayName = source.displayName ? source.displayName : source.internalName;
        out->szOverlayName = empty;
        out->szModeName = empty;
        out->szAmmoName = source.ammoName;
        out->szClipName = source.clipName;
        out->szSharedAmmoCapName = source.sharedAmmoCapName ? source.sharedAmmoCapName : empty;
        out->szAltWeaponName = source.altWeaponName ? source.altWeaponName : empty;
        out->szUseHintString = source.useHintString ? source.useHintString : empty;
        out->dropHintString = source.dropHintString ? source.dropHintString : empty;
        for (size_t modelIndex = 0; modelIndex < source.viewModelNames.size()
            && modelIndex < ARRAY_COUNT(out->gunXModel); ++modelIndex)
        {
            const char *modelName = source.viewModelNames[modelIndex];
            if (!modelName || !*modelName) continue;
            std::string modelError;
            out->gunXModel[modelIndex] = DB_T4OatAcquireSkeletalXModel(modelName, modelError);
            if (!out->gunXModel[modelIndex])
            {
                Com_PrintError(CON_CHANNEL_PLAYERWEAP,
                    "T4 weapon '%s' viewmodel '%s' could not enter the DObj skeleton path: %s\n",
                    requestedName, modelName, modelError.c_str());
                return nullptr;
            }
        }
        if (source.handModelName && *source.handModelName)
        {
            std::string modelError;
            out->handXModel = DB_T4OatAcquireSkeletalXModel(source.handModelName, modelError);
            if (!out->handXModel)
            {
                Com_PrintError(CON_CHANNEL_PLAYERWEAP,
                    "T4 weapon '%s' hands model '%s' could not enter the DObj skeleton path: %s\n",
                    requestedName, source.handModelName, modelError.c_str());
                return nullptr;
            }
        }
        for (size_t modelIndex = 0; modelIndex < source.worldModelNames.size()
            && modelIndex < ARRAY_COUNT(out->worldModel); ++modelIndex)
        {
            const char *modelName = source.worldModelNames[modelIndex];
            if (!modelName || !*modelName) continue;
            std::string modelError;
            out->worldModel[modelIndex] = DB_T4OatAcquireSkeletalXModel(modelName, modelError);
            if (!out->worldModel[modelIndex])
            {
                Com_PrintError(CON_CHANNEL_PLAYERWEAP,
                    "T4 weapon '%s' world model '%s' could not enter the DObj skeleton path: %s\n",
                    requestedName, modelName, modelError.c_str());
                return nullptr;
            }
        }
        out->weapType = weaponType;
        out->weapClass = weaponClass;
        out->penetrateType = static_cast<PenetrateType>(source.penetrateType);
        out->impactType = impactType;
        out->inventoryType = inventoryType;
        out->fireType = fireType;
        out->offhandClass = static_cast<OffhandClass>(source.offhandClass);
        out->ammoCounterClip = static_cast<ammoCounterClipType_t>(source.ammoCounterClip);
        out->stance = static_cast<weapStance_t>(source.stance);
        out->playerAnimType = source.playerAnimType;
        out->iStartAmmo = source.script.startAmmo;
        out->iMaxAmmo = source.script.maxAmmo;
        out->iClipSize = source.script.clipSize;
        out->shotCount = source.shotCount;
        out->iSharedAmmoCap = source.sharedAmmoCap;
        out->damage = source.damage;
        out->playerDamage = source.playerDamage;
        out->iMeleeDamage = source.meleeDamage;
        out->iDamageType = source.damageType;
        out->iFireDelay = source.fireDelay;
        out->iMeleeDelay = source.meleeDelay;
        out->meleeChargeDelay = source.meleeChargeDelay;
        out->iFireTime = source.fireTime;
        out->iRechamberTime = source.rechamberTime;
        out->iRechamberBoltTime = source.rechamberBoltTime;
        out->iMeleeTime = source.meleeTime;
        out->meleeChargeTime = source.meleeChargeTime;
        out->iReloadTime = source.reloadTime;
        out->iReloadEmptyTime = source.reloadEmptyTime;
        out->iReloadAddTime = source.reloadAddTime;
        out->iReloadStartTime = source.reloadStartTime;
        out->iReloadStartAddTime = source.reloadStartAddTime;
        out->iReloadEndTime = source.reloadEndTime;
        out->iDropTime = source.dropTime;
        out->iRaiseTime = source.raiseTime;
        out->iAltDropTime = source.altDropTime;
        out->iAltRaiseTime = source.altRaiseTime;
        out->quickDropTime = source.quickDropTime;
        out->quickRaiseTime = source.quickRaiseTime;
        out->iFirstRaiseTime = source.firstRaiseTime;
        out->iEmptyRaiseTime = source.emptyRaiseTime;
        out->iEmptyDropTime = source.emptyDropTime;
        out->iAdsTransInTime = source.adsTransInTime;
        out->iAdsTransOutTime = source.adsTransOutTime;
        out->iReloadAmmoAdd = source.reloadAmmoAdd;
        out->iReloadStartAdd = source.reloadStartAdd;
        out->iDropAmmoMin = source.dropAmmoMin;
        out->iDropAmmoMax = source.dropAmmoMax;
        out->minDamage = source.minDamage;
        out->minPlayerDamage = source.minPlayerDamage;
        out->fMaxDamageRange = source.maxDamageRange > 0.0f ? source.maxDamageRange : 999999.0f;
        out->fMinDamageRange = source.minDamageRange > 0.0f ? source.minDamageRange : 999999.12f;
        out->autoAimRange = source.autoAimRange;
        out->aimAssistRange = source.aimAssistRange;
        out->aimAssistRangeAds = source.aimAssistRangeAds;
        out->aimPadding = source.aimPadding;
        out->enemyCrosshairRange = source.enemyCrosshairRange;
        out->moveSpeedScale = source.moveSpeedScale;
        out->adsMoveSpeedScale = source.adsMoveSpeedScale;
        out->sprintDurationScale = source.sprintDurationScale;
        out->fAdsZoomFov = source.adsZoomFov;
        out->fAdsZoomInFrac = source.adsZoomInFrac;
        out->fAdsZoomOutFrac = source.adsZoomOutFrac;
        out->fHipSpreadStandMin = source.hipSpreadStandMin;
        out->fHipSpreadDuckedMin = source.hipSpreadDuckedMin;
        out->fHipSpreadProneMin = source.hipSpreadProneMin;
        out->hipSpreadStandMax = source.hipSpreadStandMax;
        out->hipSpreadDuckedMax = source.hipSpreadDuckedMax;
        out->hipSpreadProneMax = source.hipSpreadProneMax;
        out->fHipSpreadDecayRate = source.hipSpreadDecayRate;
        out->fHipSpreadFireAdd = source.hipSpreadFireAdd;
        out->fHipSpreadTurnAdd = source.hipSpreadTurnAdd;
        out->fHipSpreadMoveAdd = source.hipSpreadMoveAdd;
        out->fAdsSpread = source.adsSpread;
        out->fAdsAimPitch = source.adsAimPitch;
        out->fAdsCrosshairInFrac = source.adsCrosshairInFrac;
        out->fAdsCrosshairOutFrac = source.adsCrosshairOutFrac;
        out->bRifleBullet = source.rifleBullet;
        out->armorPiercing = source.armorPiercing;
        out->bBoltAction = source.boltAction;
        out->aimDownSight = source.aimDownSight;
        out->bRechamberWhileAds = source.rechamberWhileAds;
        out->noAdsWhenMagEmpty = source.noAdsWhenMagEmpty;
        out->avoidDropCleanup = source.avoidDropCleanup;
        out->cancelAutoHolsterWhenEmpty = source.cancelAutoHolsterWhenEmpty;
        out->suppressAmmoReserveDisplay = source.suppressAmmoReserveDisplay;
        out->enhanced = source.enhanced;
        out->bNoPartialReload = source.noPartialReload;
        out->bSegmentedReload = source.segmentedReload;
        out->blocksProne = source.blocksProne;
        out->silenced = source.silenced;
        std::fill(std::begin(out->szXAnims), std::end(out->szXAnims), empty);
        // WaW's viewmodel animation enum has two additional slots (deploy and
        // breakdown) inserted before detonate. Copying by array position only
        // works when the source and IW3 enum lengths happen to match; on a
        // mismatch it left every IW3 slot null and CG_CreateWeaponViewModelXAnim
        // dereferenced those nulls during the first client weapon registration.
        static constexpr int t4ToIw3WeaponAnim[] = {
            WEAP_ANIM_ROOT, WEAP_ANIM_IDLE, WEAP_ANIM_EMPTY_IDLE, WEAP_ANIM_FIRE,
            WEAP_ANIM_HOLD_FIRE, WEAP_ANIM_LASTSHOT, WEAP_ANIM_RECHAMBER,
            WEAP_ANIM_MELEE, WEAP_ANIM_MELEE_CHARGE, WEAP_ANIM_RELOAD,
            WEAP_ANIM_RELOAD_EMPTY, WEAP_ANIM_RELOAD_START, WEAP_ANIM_RELOAD_END,
            WEAP_ANIM_RAISE, WEAP_ANIM_FIRST_RAISE, WEAP_ANIM_DROP,
            WEAP_ANIM_ALT_RAISE, WEAP_ANIM_ALT_DROP, WEAP_ANIM_QUICK_RAISE,
            WEAP_ANIM_QUICK_DROP, WEAP_ANIM_EMPTY_RAISE, WEAP_ANIM_EMPTY_DROP,
            WEAP_ANIM_SPRINT_IN, WEAP_ANIM_SPRINT_LOOP, WEAP_ANIM_SPRINT_OUT,
            -1, -1, WEAP_ANIM_DETONATE, WEAP_ANIM_NIGHTVISION_WEAR,
            WEAP_ANIM_NIGHTVISION_REMOVE, WEAP_ANIM_ADS_FIRE,
            WEAP_ANIM_ADS_LASTSHOT, WEAP_ANIM_ADS_RECHAMBER, WEAP_ANIM_ADS_UP,
            WEAP_ANIM_ADS_DOWN
        };
        static_assert(ARRAY_COUNT(t4ToIw3WeaponAnim) == 35);
        for (size_t t4Anim = 0; t4Anim < source.animationNames.size()
            && t4Anim < ARRAY_COUNT(t4ToIw3WeaponAnim); ++t4Anim)
        {
            const int iw3Anim = t4ToIw3WeaponAnim[t4Anim];
            const char *animationName = source.animationNames[t4Anim];
            if (iw3Anim >= 0 && iw3Anim < NUM_WEAP_ANIMS && animationName && *animationName)
                out->szXAnims[iw3Anim] = animationName;
        }
        std::copy(source.locationDamageMultipliers.begin(), source.locationDamageMultipliers.end(),
            std::begin(out->locationDamageMultipliers));
        out->fOOPosAnimLength[0] = 1.0f / static_cast<float>(out->iAdsTransInTime > 0 ? out->iAdsTransInTime : 300);
        out->fOOPosAnimLength[1] = 1.0f / static_cast<float>(out->iAdsTransOutTime > 0 ? out->iAdsTransOutTime : 500);

        const char *viewModel = source.viewModelNames.empty() ? "" : source.viewModelNames[0];
        const char *idleAnim = source.animationNames.size() > WEAP_ANIM_IDLE && source.animationNames[WEAP_ANIM_IDLE]
            ? source.animationNames[WEAP_ANIM_IDLE] : "";
        Com_Printf(CON_CHANNEL_PLAYERWEAP,
            "T4 weapon '%s' gameplay and DObj models adapted from zone '%s' (damage %d, clip %d, max ammo %d); original refs viewmodel '%s', hands '%s', idle '%s', fire sound '%s', reload sound '%s', flash '%s'. WaW models use retained CPU skeleton data; T4 material rendering and animated pose transfer remain active work.\n",
            out->szInternalName, source.sourceZoneName.empty() ? "<unknown>" : source.sourceZoneName.c_str(),
            out->damage, out->iClipSize, out->iMaxAmmo, viewModel,
            source.handModelName ? source.handModelName : "", idleAnim,
            source.fireSoundPlayerName ? source.fireSoundPlayerName : "",
            source.reloadSoundPlayerName ? source.reloadSoundPlayerName : "",
            source.viewFlashEffectName ? source.viewFlashEffectName : "");
        return out;
    }
}



void __cdecl TRACK_bg_weapons()
{
    track_static_alloc_internal(bg_weapAmmoTypes, 512, "bg_weapAmmoTypes", 9);
    track_static_alloc_internal(bg_sharedAmmoCaps, 512, "bg_sharedAmmoCaps", 9);
    track_static_alloc_internal(bg_weapClips, 512, "bg_weapClips", 9);
}

void __cdecl BG_LoadPenetrationDepthTable()
{
    char *buffer; // [esp+0h] [ebp-200Ch]
    char loadBuffer[8196]; // [esp+4h] [ebp-2008h] BYREF

    if (!penetrationDepthTableLoaded)
    {
#ifdef KISAK_MP
        buffer = Com_LoadInfoString(
            (char*)"info/bullet_penetration_mp",
            "bullet penetration table",
            "BULLET_PEN_TABLE",
            loadBuffer);
#elif KISAK_SP
        buffer = Com_LoadInfoString(
            (char *)"info/bullet_penetration_sp",
            "bullet penetration table",
            "BULLET_PEN_TABLE",
            loadBuffer);
#endif
        Com_Memset((uint32_t *)penetrationDepthTable, 0, 464);
        BG_ParsePenetrationDepthTable("small", penetrationDepthTable[1], buffer);
        BG_ParsePenetrationDepthTable("medium", penetrationDepthTable[2], buffer);
        BG_ParsePenetrationDepthTable("large", penetrationDepthTable[3], buffer);
        penetrationDepthTableLoaded = 1;
    }
}

void __cdecl BG_ParsePenetrationDepthTable(const char *penetrateType, float *depthTable, char *buffer)
{
    const char *v3; // eax
    const char *v4; // eax
    int iTypeIndex; // [esp+0h] [ebp-1E6Ch]
    char dest[7428]; // [esp+4h] [ebp-1E68h] BYREF
    cspField_t pFieldList[29]; // [esp+1D0Ch] [ebp-160h] BYREF

    iassert(penetrateType);
    iassert(depthTable);
    iassert(buffer);

    for (iTypeIndex = 0; iTypeIndex < 29; ++iTypeIndex)
    {
        v3 = Com_SurfaceTypeToName(iTypeIndex);
        if (Com_sprintf(&dest[256 * iTypeIndex], 0x100u, "%s_%s", penetrateType, v3) < 0)
        {
            v4 = Com_SurfaceTypeToName(iTypeIndex);
            Com_Error(ERR_DROP, "Bullet penetration table param name [%s_%s] is to long.", penetrateType, v4);
        }
        pFieldList[iTypeIndex].szName = &dest[256 * iTypeIndex];
        pFieldList[iTypeIndex].iOffset = 4 * iTypeIndex;
        pFieldList[iTypeIndex].iFieldType = CSPFT_FLOAT;
    }
    if (!ParseConfigStringToStruct((uint8_t *)depthTable, pFieldList, 29, buffer, 0, 0, BG_StringCopy))
        Com_Error(ERR_DROP, "Error parsing bullet penetration table [%s].", penetrateType);
}

char __cdecl BG_AdvanceTrace(BulletFireParams *bp, BulletTraceResults *br, float dist)
{
    float offset; // [esp+14h] [ebp-8h]
    float offseta; // [esp+14h] [ebp-8h]
    float dot; // [esp+18h] [ebp-4h]

    iassert(bp);
    iassert(br);
    iassert(br->trace.hitType != TRACE_HITTYPE_NONE);

    bp->ignoreEntIndex = Trace_GetEntityHitId(&br->trace);
    if (bp->ignoreEntIndex == ENTITYNUM_WORLD && dist > 0.0)
    {
        dot = -Vec3Dot(br->trace.normal, bp->dir);
        if (dot < 0.125)
        {
            offset = dist / 0.125;
            Vec3Mad(br->hitPos, offset, bp->dir, bp->start);
            return 0;
        }
        offseta = dist / dot;
        Vec3Mad(br->hitPos, offseta, bp->dir, bp->start);
    }
    else
    {
        bp->start[0] = br->hitPos[0];
        bp->start[1] = br->hitPos[1];
        bp->start[2] = br->hitPos[2];
    }
    return 1;
}

double __cdecl BG_GetSurfacePenetrationDepth(const WeaponDef *weapDef, uint32_t surfaceType)
{
    iassert(weapDef);
    iassert(weapDef->penetrateType != PENETRATE_TYPE_NONE);
    bcassert(weapDef->penetrateType, PENETRATE_TYPE_COUNT);
    bcassert(surfaceType, SURF_TYPECOUNT);

    if (surfaceType)
        return penetrationDepthTable[weapDef->penetrateType][surfaceType];
    else
        return 0.0;
}

void __cdecl BG_ClearSurfaceTypeSounds()
{
    surfaceTypeSoundListCount = 0;
}

void __cdecl BG_FreeWeaponDefStrings()
{
    uint32_t j; // [esp+0h] [ebp-Ch]
    uint32_t ja; // [esp+0h] [ebp-Ch]
    uint32_t i; // [esp+4h] [ebp-8h]
    WeaponDef *weapDef; // [esp+8h] [ebp-4h]

    for (i = 1; i <= bg_lastParsedWeaponIndex; ++i)
    {
        if (!bg_weaponDefStringRefsOwnedByFileLoader[i])
            continue;

        weapDef = bg_weaponDefs[i];
        iassert(weapDef);

        for (j = 0; j < 8; ++j)
        {
            if (weapDef->hideTags[j])
                SL_RemoveRefToString(weapDef->hideTags[j]);
        }
        for (ja = 0; ja < 0x10; ++ja)
        {
            if (weapDef->notetrackSoundMapKeys[ja])
                SL_RemoveRefToString(weapDef->notetrackSoundMapKeys[ja]);
            if (weapDef->notetrackSoundMapValues[ja])
                SL_RemoveRefToString(weapDef->notetrackSoundMapValues[ja]);
        }
        bg_weaponDefStringRefsOwnedByFileLoader[i] = false;
    }
}

void __cdecl BG_ShutdownWeaponDefFiles()
{
    if (fs_gameDirVar->current.string[0])
    {
        BG_ClearSurfaceTypeSounds();
        BG_FreeWeaponDefStrings();
    }
    bg_lastParsedWeaponIndex = 0;
}

void __cdecl BG_ClearWeaponDef()
{
    int itemIdx; // [esp+0h] [ebp-4h]

    iassert(bg_lastParsedWeaponIndex == 0);
    memset(bg_weaponDefStringRefsOwnedByFileLoader, 0,
        sizeof(bg_weaponDefStringRefsOwnedByFileLoader));

    bg_weaponDefs[0] = BG_LoadDefaultWeaponDef();
    bg_weapAmmoTypes[0] = bg_weaponDefs[0];
    bg_numAmmoTypes = 1;
    bg_sharedAmmoCaps[0] = bg_weaponDefs[0];
    bg_numSharedAmmoCaps = 1;
    bg_weapClips[0] = bg_weaponDefs[0];
    bg_numWeapClips = 1;
    for (itemIdx = 1; itemIdx < 2048; ++itemIdx)
        bg_itemlist[itemIdx].giType = IT_BAD;
    BG_LoadPlayerAnimTypes();
#ifdef KISAK_MP
    BG_InitWeaponStrings();
#endif
}

void __cdecl BG_FillInAllWeaponItems()
{
    uint32_t weaponIndex; // [esp+0h] [ebp-8h]
    uint32_t weaponCount; // [esp+4h] [ebp-4h]

    weaponCount = BG_GetNumWeapons();
    for (weaponIndex = 1; weaponIndex < weaponCount; ++weaponIndex)
        BG_SetupWeaponIndex(weaponIndex);
}

void __cdecl BG_SetupWeaponIndex(uint32_t weapIndex)
{
    BG_SetupAmmoIndexes(weapIndex);
    BG_SetupSharedAmmoIndexes(weapIndex);
    BG_SetupClipIndexes(weapIndex);
    BG_FillInWeaponItems(weapIndex);
}

void __cdecl BG_FillInWeaponItems(uint32_t weapIndex)
{
    int32_t model; // [esp+0h] [ebp-8h]

    for (model = 0; model < 16; ++model)
        bg_itemlist[128 * model + weapIndex].giType = IT_WEAPON;
}

void __cdecl BG_SetupAmmoIndexes(uint32_t weapIndex)
{
    uint32_t index; // [esp+14h] [ebp-8h]
    WeaponDef *weapDef; // [esp+18h] [ebp-4h]

    weapDef = BG_GetWeaponDef(weapIndex);
    for (index = 0; index < bg_numAmmoTypes; ++index)
    {
        if (!strcmp(bg_weapAmmoTypes[index]->szAmmoName, weapDef->szAmmoName))
        {
            weapDef->iAmmoIndex = index;
            return;
        }
    }
    bg_weapAmmoTypes[index] = weapDef;
    weapDef->iAmmoIndex = index;
    ++bg_numAmmoTypes;
}

void __cdecl BG_SetupSharedAmmoIndexes(uint32_t weapIndex)
{
    uint32_t otherWeapIndex; // [esp+0h] [ebp-10h]
    WeaponDef *otherWeapDef; // [esp+4h] [ebp-Ch]
    uint32_t index; // [esp+8h] [ebp-8h]
    WeaponDef *weapDef; // [esp+Ch] [ebp-4h]

    weapDef = BG_GetWeaponDef(weapIndex);
    weapDef->iSharedAmmoCapIndex = -1;
    if (*weapDef->szSharedAmmoCapName)
    {
        Com_DPrintf(CON_CHANNEL_PLAYERWEAP, "%s: %s\n", weapDef->szInternalName, weapDef->szSharedAmmoCapName);
        for (index = 0; ; ++index)
        {
            if (index >= bg_numSharedAmmoCaps)
            {
                bg_sharedAmmoCaps[index] = weapDef;
                weapDef->iSharedAmmoCapIndex = index;
                ++bg_numSharedAmmoCaps;
                return;
            }
            if (!I_stricmp(bg_sharedAmmoCaps[index]->szSharedAmmoCapName, weapDef->szSharedAmmoCapName))
                break;
        }
        weapDef->iSharedAmmoCapIndex = index;
        if (bg_sharedAmmoCaps[index]->iSharedAmmoCap != weapDef->iSharedAmmoCap && index)
        {
            for (otherWeapIndex = 1; otherWeapIndex < weapIndex; ++otherWeapIndex)
            {
                otherWeapDef = bg_weaponDefs[otherWeapIndex];
                if (!I_stricmp(bg_sharedAmmoCaps[index]->szSharedAmmoCapName, otherWeapDef->szSharedAmmoCapName)
                    && otherWeapDef->iSharedAmmoCap == bg_sharedAmmoCaps[index]->iSharedAmmoCap)
                {
                    Com_Error(
                        ERR_DROP,
                        "Shared ammo cap mismatch for %s shared ammo cap: %s set it to %i, but '%s' already set it to %i.",
                        weapDef->szSharedAmmoCapName,
                        weapDef->szInternalName,
                        weapDef->iSharedAmmoCap,
                        otherWeapDef->szInternalName,
                        otherWeapDef->iSharedAmmoCap);
                }
            }
            if (!alwaysfails)
                MyAssertHandler(".\\bgame\\bg_weapons.cpp", 317, 0, "unreachable");
        }
    }
}

void __cdecl BG_SetupClipIndexes(uint32_t weapIndex)
{
    uint32_t index; // [esp+14h] [ebp-8h]
    WeaponDef *weapDef; // [esp+18h] [ebp-4h]

    weapDef = BG_GetWeaponDef(weapIndex);
    for (index = 0; index < bg_numWeapClips; ++index)
    {
        if (!strcmp(bg_weapClips[index]->szClipName, weapDef->szClipName))
        {
            weapDef->iClipIndex = index;
            return;
        }
    }
    bg_weapClips[index] = weapDef;
    weapDef->iClipIndex = index;
    ++bg_numWeapClips;
}

void __cdecl PM_StartWeaponAnim(playerState_s *ps, int32_t anim)
{
    if (ps->pm_type < PM_DEAD)
        ps->weapAnim = anim | ps->weapAnim & 0x200 ^ 0x200;
}

WeaponDef *__cdecl BG_GetWeaponDef(uint32_t weaponIndex)
{
    bcassert2(weaponIndex, bg_lastParsedWeaponIndex);

    return bg_weaponDefs[weaponIndex];
}

uint32_t __cdecl BG_GetWeaponIndex(const WeaponDef *weapDef)
{
    uint32_t weapIndex; // [esp+0h] [ebp-4h]

    iassert(weapDef);

    for (weapIndex = 0; weapIndex <= bg_lastParsedWeaponIndex; ++weapIndex)
    {
        if (weapDef == bg_weaponDefs[weapIndex])
            return weapIndex;
    }
    return 0;
}

uint32_t __cdecl BG_GetNumWeapons()
{
    return bg_lastParsedWeaponIndex + 1;
}

int32_t __cdecl BG_GetSharedAmmoCapSize(uint32_t capIndex)
{
    bcassert(capIndex, bg_numSharedAmmoCaps);

    return bg_sharedAmmoCaps[capIndex]->iSharedAmmoCap;
}

uint32_t __cdecl BG_FindWeaponIndexForName(const char *name)
{
    uint32_t weapIndex; // [esp+0h] [ebp-4h]

    if (!name)
        return 0;
    for (weapIndex = 1; weapIndex <= bg_lastParsedWeaponIndex; ++weapIndex)
    {
        if (!I_stricmp(name, bg_weaponDefs[weapIndex]->szInternalName))
            return weapIndex;
    }
    return 0;
}

uint32_t __cdecl BG_GetWeaponIndexForName(const char *name, void(__cdecl *regWeap)(uint32_t))
{
    uint32_t weapIndex; // [esp+8h] [ebp-8h]
    WeaponDef *weapDef; // [esp+Ch] [ebp-4h]

    if (!*name || !I_stricmp(name, "none"))
        return 0;
    weapIndex = BG_FindWeaponIndexForName(name);
    if (weapIndex)
        return weapIndex;
    weapDef = BG_LoadWeaponDef(name);
    if (weapDef)
    {
        const bool hasT4Weapon = DB_IsT4CoopSession() && DB_T4OatFindWeapon(name);
        // IW4 campaign weapon definitions are copied from OAT-owned zones
        // into this runtime's WeaponDef shape, so the IW3 XAsset default check
        // must not discard a successfully adapted IW4 definition.
        const bool hasIW4CampaignWeapon = DB_IsIW4CampaignSession();
        if (IsFastFileLoad() && !hasT4Weapon && !hasIW4CampaignWeapon
            && std::strncmp(name,"t5:",3)!=0
            && (DB_FindXAssetHeader(ASSET_TYPE_WEAPON, name), DB_IsXAssetDefault(ASSET_TYPE_WEAPON, name)))
        {
            return 0;
        }
        else
        {
            return BG_SetupWeaponDef(weapDef, regWeap);
        }
    }
    else
    {
        Com_DPrintf(CON_CHANNEL_PLAYERWEAP, "Couldn't find weapon \"%s\"\n", name);
        return 0;
    }
}

uint32_t __cdecl BG_SetupWeaponDef(WeaponDef *weapDef, void(__cdecl *regWeap)(uint32_t))
{
    uint32_t weapIndex; // [esp+0h] [ebp-4h]

    bg_lastParsedWeaponIndex++;

    bcassert(bg_lastParsedWeaponIndex, ARRAY_COUNT(bg_weaponDefs));

    weapIndex = bg_lastParsedWeaponIndex;
    bg_weaponDefs[bg_lastParsedWeaponIndex] = weapDef;
    bg_weaponDefStringRefsOwnedByFileLoader[weapIndex] = s_lastWeaponDefLoadOwnsFileStrings;
    BG_SetupWeaponIndex(weapIndex);
    BG_SetupWeaponAlts(weapIndex, regWeap);

    if (regWeap)
        regWeap(weapIndex);

    return weapIndex;
}

void __cdecl BG_SetupWeaponAlts(uint32_t weapIndex, void(__cdecl *regWeap)(uint32_t))
{
    int32_t altWeaponIndex; // [esp+0h] [ebp-8h]
    WeaponDef *weapDef; // [esp+4h] [ebp-4h]

    weapDef = BG_GetWeaponDef(weapIndex);
    weapDef->altWeaponIndex = 0;
    if (*weapDef->szAltWeaponName)
    {
        altWeaponIndex = BG_GetWeaponIndexForName(weapDef->szAltWeaponName, regWeap);
        if (!altWeaponIndex)
            Com_Error(ERR_DROP, "could not find altWeapon %s for weapon %s", weapDef->szAltWeaponName, weapDef->szInternalName);
        weapDef->altWeaponIndex = altWeaponIndex;
    }
}

uint32_t __cdecl BG_GetViewmodelWeaponIndex(const playerState_s *ps)
{
    int weapIndex; // [esp+0h] [ebp-4h]

    if ((ps->weapFlags & 2) == 0)
        return ps->weapon;
    weapIndex = ps->offHandIndex;

    iassert(weapIndex != WP_NONE);

    return weapIndex;
}

int32_t __cdecl BG_GetFirstAvailableOffhand(const playerState_s *ps, int32_t offhandClass)
{
    int32_t weapCount; // [esp+0h] [ebp-Ch]
    int32_t weapIndex; // [esp+4h] [ebp-8h]

    iassert(ps);

    weapCount = BG_GetNumWeapons();
    for (weapIndex = 1; weapIndex < weapCount; ++weapIndex)
    {
        if (BG_GetWeaponDef(weapIndex)->offhandClass == offhandClass)
        {
            iassert(ps);

            if (Com_BitCheckAssert(ps->weapons, weapIndex, 16)
                && (ps->throwBackGrenadeTimeLeft > 0 || BG_WeaponAmmo(ps, weapIndex) > 0))
            {
                BG_AssertOffhandIndexOrNone(weapIndex);
                return weapIndex;
            }
        }
    }
    return 0;
}

int32_t __cdecl BG_GetFirstEquippedOffhand(const playerState_s *ps, int32_t offhandClass)
{
    int32_t weapCount; // [esp+0h] [ebp-Ch]
    int32_t weapIndex; // [esp+4h] [ebp-8h]

    weapCount = BG_GetNumWeapons();
    for (weapIndex = 1; weapIndex < weapCount; ++weapIndex)
    {
        if (BG_GetWeaponDef(weapIndex)->offhandClass == offhandClass)
        {
            iassert(ps);

            if (Com_BitCheckAssert(ps->weapons, weapIndex, 16))
                return weapIndex;
        }
    }
    return 0;
}

int32_t __cdecl BG_IsAimDownSightWeapon(uint32_t weaponIndex)
{
    return BG_GetWeaponDef(weaponIndex)->aimDownSight;
}

bool __cdecl BG_CanPlayerHaveWeapon(uint32_t weaponIndex)
{
#if defined(KISAK_MP) && defined(KISAK_UNIFIED_T5_PROVIDER)
    if(weaponIndex && !std::strncmp(BG_GetWeaponDef(weaponIndex)->szInternalName,"t5:",3)) return true;
#endif
    return BG_GetWeaponDef(weaponIndex)->gunXModel != 0;
}

bool __cdecl BG_ValidateWeaponNumber(uint32_t weaponIndex)
{
    return weaponIndex < BG_GetNumWeapons();
}

bool __cdecl BG_IsWeaponValid(const playerState_s *ps, uint32_t weaponIndex)
{
    if (!BG_ValidateWeaponNumber(weaponIndex))
        return 0;
    
    iassert(ps);

    return Com_BitCheckAssert(ps->weapons, weaponIndex, 16);
}

bool __cdecl BG_WeaponBlocksProne(uint32_t weapIndex)
{
    return BG_GetWeaponDef(weapIndex)->blocksProne != 0;
}

int32_t __cdecl BG_TakePlayerWeapon(playerState_s *ps, uint32_t weaponIndex, int32_t takeAwayAmmo)
{
    int32_t v4; // esi
    uint32_t curWeaponIndex; // [esp+4h] [ebp-8h]
    WeaponDef *weapDef; // [esp+8h] [ebp-4h]

    iassert(ps);

    if (!Com_BitCheckAssert(ps->weapons, weaponIndex, 16))
        return 0;

    weapDef = BG_GetWeaponDef(weaponIndex);
    Com_BitClearAssert(ps->weapons, weaponIndex, 16);

    if (takeAwayAmmo)
    {
        v4 = AmmoAfterWeaponRemoved(ps, weaponIndex);
        ps->ammo[BG_AmmoForWeapon(weaponIndex)] = v4;
        ps->ammoclip[BG_ClipForWeapon(weaponIndex)] = 0;
    }
    for (curWeaponIndex = weapDef->altWeaponIndex;
        curWeaponIndex;
        curWeaponIndex = BG_GetWeaponDef(curWeaponIndex)->altWeaponIndex)
    {
        iassert(ps);

        if (!Com_BitCheckAssert(ps->weapons, curWeaponIndex, 16))
            break;

        if (takeAwayAmmo)
        {
            ps->ammo[BG_AmmoForWeapon(curWeaponIndex)] = 0;
            ps->ammoclip[BG_ClipForWeapon(curWeaponIndex)] = 0;
        }

        Com_BitClearAssert(ps->weapons, curWeaponIndex, 16);
    }

    if (weaponIndex == ps->weapon)
        ps->weapon = 0;

    return 1;
}

int32_t __cdecl AmmoAfterWeaponRemoved(const playerState_s *ps, uint32_t weaponIndex)
{
    int32_t result; // [esp+4h] [ebp-8h]
    int32_t maxAfterRemoval; // [esp+8h] [ebp-4h]

    maxAfterRemoval = BG_GetAmmoPlayerMax(ps, weaponIndex, weaponIndex);
    if (!maxAfterRemoval)
        return 0;
    result = ps->ammo[BG_AmmoForWeapon(weaponIndex)];
    if (result > maxAfterRemoval)
        return maxAfterRemoval;
    return result;
}

int32_t __cdecl BG_GetAmmoPlayerMax(const playerState_s *ps, uint32_t weaponIndex, uint32_t weaponIndexToSkip)
{
    WeaponDef *thisWeapDef; // [esp+0h] [ebp-10h]
    int32_t total; // [esp+4h] [ebp-Ch]
    uint32_t thisWeapIdx; // [esp+8h] [ebp-8h]
    WeaponDef *weapDef; // [esp+Ch] [ebp-4h]

    weapDef = BG_GetWeaponDef(weaponIndex);
    if (weapDef->iSharedAmmoCapIndex >= 0)
        return BG_GetSharedAmmoCapSize(weapDef->iSharedAmmoCapIndex);
    if (BG_WeaponIsClipOnly(weaponIndex))
        return weapDef->iClipSize;
    total = 0;
    for (thisWeapIdx = 0; thisWeapIdx <= bg_lastParsedWeaponIndex; ++thisWeapIdx)
    {
        if (thisWeapIdx != weaponIndexToSkip)
        {
            iassert(ps);

            if (Com_BitCheckAssert(ps->weapons, thisWeapIdx, 16))
            {
                thisWeapDef = BG_GetWeaponDef(thisWeapIdx);
                if (thisWeapDef->iAmmoIndex == weapDef->iAmmoIndex)
                {
                    if (thisWeapDef->iSharedAmmoCapIndex >= 0)
                        return BG_GetSharedAmmoCapSize(thisWeapDef->iSharedAmmoCapIndex);
                    total += thisWeapDef->iMaxAmmo;
                }
            }
        }
    }
    return total;
}

int32_t __cdecl BG_GetMaxPickupableAmmo(const playerState_s *ps, uint32_t weaponIndex)
{
    int32_t ammo; // [esp+4h] [ebp-418h]
    int32_t ammoIndex; // [esp+8h] [ebp-414h]
    int32_t clipCounted[128]; // [esp+Ch] [ebp-410h] BYREF
    int32_t clipIndex; // [esp+20Ch] [ebp-210h]
    WeaponDef *curWeapDef; // [esp+210h] [ebp-20Ch]
    uint32_t currWeap; // [esp+214h] [ebp-208h]
    WeaponDef *weapDef; // [esp+218h] [ebp-204h]
    int32_t ammoCounted[128]; // [esp+21Ch] [ebp-200h] BYREF

    memset((uint8_t *)ammoCounted, 0, sizeof(ammoCounted));
    memset((uint8_t *)clipCounted, 0, sizeof(clipCounted));
    weapDef = BG_GetWeaponDef(weaponIndex);
    ammoIndex = BG_AmmoForWeapon(weaponIndex);
    clipIndex = BG_ClipForWeapon(weaponIndex);
    if (weapDef->iSharedAmmoCapIndex >= 0)
    {
        ammo = BG_GetSharedAmmoCapSize(weapDef->iSharedAmmoCapIndex);
        for (currWeap = 1; currWeap <= bg_lastParsedWeaponIndex; ++currWeap)
        {
            iassert(ps);

            if (Com_BitCheckAssert(ps->weapons, currWeap, 16))
            {
                curWeapDef = BG_GetWeaponDef(currWeap);
                if (curWeapDef->iSharedAmmoCapIndex == weapDef->iSharedAmmoCapIndex)
                {
                    if (BG_WeaponIsClipOnly(currWeap))
                    {
                        if (!clipCounted[BG_ClipForWeapon(currWeap)])
                        {
                            clipCounted[BG_ClipForWeapon(currWeap)] = 1;
                            ammo -= ps->ammoclip[BG_ClipForWeapon(currWeap)];
                        }
                    }
                    else if (!ammoCounted[BG_AmmoForWeapon(currWeap)])
                    {
                        ammoCounted[BG_AmmoForWeapon(currWeap)] = 1;
                        ammo -= ps->ammo[BG_AmmoForWeapon(currWeap)];
                    }
                }
            }
        }
        return ammo;
    }
    else if (BG_WeaponIsClipOnly(weaponIndex))
    {
        return weapDef->iClipSize - ps->ammoclip[clipIndex];
    }
    else
    {
        return BG_GetAmmoPlayerMax(ps, weaponIndex, 0) - ps->ammo[ammoIndex];
    }
}

int32_t __cdecl BG_GetTotalAmmoReserve(const playerState_s *ps, uint32_t weaponIndex)
{
    int32_t ammo; // [esp+0h] [ebp-418h]
    int32_t ammoIndex; // [esp+4h] [ebp-414h]
    int32_t clipCounted[128]; // [esp+8h] [ebp-410h] BYREF
    int32_t clipIndex; // [esp+208h] [ebp-210h]
    WeaponDef *curWeapDef; // [esp+20Ch] [ebp-20Ch]
    uint32_t currWeap; // [esp+210h] [ebp-208h]
    WeaponDef *weapDef; // [esp+214h] [ebp-204h]
    int32_t ammoCounted[128]; // [esp+218h] [ebp-200h] BYREF

    ammo = 0;
    ammoIndex = BG_AmmoForWeapon(weaponIndex);
    clipIndex = BG_ClipForWeapon(weaponIndex);
    memset((uint8_t *)ammoCounted, 0, sizeof(ammoCounted));
    memset((uint8_t *)clipCounted, 0, sizeof(clipCounted));
    weapDef = BG_GetWeaponDef(weaponIndex);
    if (weapDef->iSharedAmmoCapIndex < 0)
    {
        if (BG_WeaponIsClipOnly(weaponIndex))
            return ps->ammoclip[clipIndex];
        else
            return ps->ammo[ammoIndex];
    }
    else
    {
        for (currWeap = 1; currWeap <= bg_lastParsedWeaponIndex; ++currWeap)
        {
            iassert(ps);

            if (Com_BitCheckAssert(ps->weapons, currWeap, 16))
            {
                curWeapDef = BG_GetWeaponDef(currWeap);
                if (curWeapDef->iSharedAmmoCapIndex == weapDef->iSharedAmmoCapIndex)
                {
                    if (BG_WeaponIsClipOnly(currWeap))
                    {
                        if (!clipCounted[BG_ClipForWeapon(currWeap)])
                        {
                            clipCounted[BG_ClipForWeapon(currWeap)] = 1;
                            ammo += ps->ammoclip[BG_ClipForWeapon(currWeap)];
                        }
                    }
                    else if (!ammoCounted[BG_AmmoForWeapon(currWeap)])
                    {
                        ammoCounted[BG_AmmoForWeapon(currWeap)] = 1;
                        ammo += ps->ammo[BG_AmmoForWeapon(currWeap)];
                    }
                }
            }
        }
    }
    return ammo;
}

void __cdecl BG_GetSpreadForWeapon(
    const playerState_s *ps,
    const WeaponDef *weapDef,
    float *minSpread,
    float *maxSpread)
{
    double v4; // st7
    float frac; // [esp+4h] [ebp-4h]
    float fraca; // [esp+4h] [ebp-4h]

    if (ps->spreadOverrideState == PSOS_ENABLED)
    {
        *minSpread = (float)ps->spreadOverride;
        *maxSpread = (float)ps->spreadOverride;
    }
    else
    {
        if (ps->viewHeightCurrent <= 40.0)
        {
            fraca = (ps->viewHeightCurrent - 11.0) / 29.0;
            *minSpread = (weapDef->fHipSpreadDuckedMin - weapDef->fHipSpreadProneMin) * fraca + weapDef->fHipSpreadProneMin;
            v4 = (weapDef->hipSpreadDuckedMax - weapDef->hipSpreadProneMax) * fraca + weapDef->hipSpreadProneMax;
        }
        else
        {
            frac = (ps->viewHeightCurrent - 40.0) / 20.0;
            *minSpread = (weapDef->fHipSpreadStandMin - weapDef->fHipSpreadDuckedMin) * frac + weapDef->fHipSpreadDuckedMin;
            v4 = (weapDef->hipSpreadStandMax - weapDef->hipSpreadDuckedMax) * frac + weapDef->hipSpreadDuckedMax;
        }
        *maxSpread = v4;
    }
    if (ps->spreadOverrideState == PSOS_RESETTING)
        *maxSpread = (float)ps->spreadOverride;

#ifdef KISAK_MP
    if ((ps->perks & 2) != 0)
    {
        *minSpread = *minSpread * perk_weapSpreadMultiplier->current.value;
        *maxSpread = *maxSpread * perk_weapSpreadMultiplier->current.value;
    }
#endif
}

void __cdecl PM_UpdateAimDownSightFlag(pmove_t *pm, pml_t *pml)
{
    bool adsRequested; // [esp+2h] [ebp-Eh]
    bool adsAllowed; // [esp+3h] [ebp-Dh]

    playerState_s* ps = pm->ps; // [esp+8h] [ebp-8h]
    iassert(ps);

#ifdef KISAK_MP
    int weapIndex = BG_GetViewmodelWeaponIndex(ps);
    WeaponDef *weapDef = BG_GetWeaponDef(weapIndex);
#endif
    ps->pm_flags &= ~PMF_SIGHT_AIMING;
    adsAllowed = PM_IsAdsAllowed(ps, pml);
    adsRequested = (pm->cmd.buttons & BUTTON_ADS) != 0;
#ifdef KISAK_MP
    if ((pm->cmd.buttons & BUTTON_SPRINT) != 0
#ifdef KISAK_UNIFIED_RUNTIME
        && (!DB_IsIW3CampaignSession()
            || (ps->pm_flags & PMF_THIRDPERSON_SHOULDER_SPRINT_CONSUMED) == 0)
#endif
        && (weapDef->overlayReticle == WEAPOVERLAYRETICLE_NONE || (pm->cmd.buttons & BUTTON_BREATH) == 0))
    {
        PM_ExitAimDownSight(ps);
        adsAllowed = 0;
    }
#endif
    if (adsRequested && adsAllowed)
    {
        if ((ps->pm_flags & PMF_PRONE) == 0 || BG_UsingSniperScope(ps))
        {
            ps->pm_flags |= PMF_SIGHT_AIMING;
#ifdef KISAK_MP
            iassert(ps->otherFlags & POF_PLAYER);
#endif
        }
        else if ((pm->oldcmd.buttons & BUTTON_ADS) == 0 || !pm->cmd.forwardmove && !pm->cmd.rightmove)
        {
            ps->pm_flags |= PMF_SIGHT_AIMING;
            ps->pm_flags |= PMF_PRONEMOVE_OVERRIDDEN;
#ifdef KISAK_MP
            iassert(ps->otherFlags & POF_PLAYER);
#endif
        }
    }
#ifdef KISAK_MP
    if ((ps->pm_flags & PMF_SIGHT_AIMING) != 0)
        BG_SetConditionValue(ps->clientNum, ANIM_COND_WEAPON_POSITION, ANIM_WP_ADS);
    else
        BG_SetConditionValue(ps->clientNum, ANIM_COND_WEAPON_POSITION, ANIM_WP_HIP);
#endif
}

#ifdef KISAK_MP
bool __cdecl PM_IsAdsAllowed(playerState_s *ps, pml_t *pml)
{
    bool result; // al
    int weapIndex; // [esp+8h] [ebp-8h]
    WeaponDef *weapDef; // [esp+Ch] [ebp-4h]

    iassert(ps);
    iassert(pml);

    switch (ps->pm_type)
    {
    case PM_NORMAL_LINKED:
        if (!pml->almostGroundPlane)
            goto LABEL_10;
        return false;
    case PM_NOCLIP:
    case PM_UFO:
    case PM_SPECTATOR:
    case PM_INTERMISSION:
    case PM_DEAD:
    case PM_DEAD_LINKED:
        result = 0;
        break;
    default:
    LABEL_10:
        if ((ps->otherFlags & POF_PLAYER) != 0)
        {
            weapIndex = BG_GetViewmodelWeaponIndex(ps);
            weapDef = BG_GetWeaponDef(weapIndex);
            if (weapDef->aimDownSight)
            {
                if (ps->weaponstate < WEAPON_OFFHAND_INIT || ps->weaponstate > WEAPON_OFFHAND_END)
                {
                    switch (ps->weaponstate)
                    {
                    case WEAPON_MELEE_INIT:
                    case WEAPON_MELEE_FIRE:
                    case WEAPON_MELEE_END:
                        result = 0;
                        break;
                    case WEAPON_RAISING:
                    case WEAPON_RAISING_ALTSWITCH:
                    case WEAPON_DROPPING:
                    case WEAPON_DROPPING_QUICK:
                        result = 0;
                        break;
                    case WEAPON_NIGHTVISION_WEAR:
                    case WEAPON_NIGHTVISION_REMOVE:
                        result = 0;
                        break;
                    default:
                        result = (ps->eFlags & 0x300) == 0
                            && (ps->weapFlags & 0x20) == 0
                            && (!weapDef->noAdsWhenMagEmpty || ps->ammoclip[BG_ClipForWeapon(ps->weapon)]);
                        break;
                    }
                }
                else
                {
                    result = 0;
                }
            }
            else
            {
                result = 0;
            }
        }
        else
        {
            result = 0;
        }
        break;
    }
    return result;
}
#elif KISAK_SP
bool __cdecl PM_IsAdsAllowed(playerState_s *ps, pml_t *pml)
{
    uint32_t viewmodelWeaponIndex; // r3
    WeaponDef *weapDef; // r3
    int weaponstate; // r11

    iassert(ps);
    iassert(pml);

    if (ps->pm_type == PM_NORMAL_LINKED)
    {
        if (pml->groundPlane)
            return false;
    }
    else if ((uint32_t)(ps->pm_type - PM_NOCLIP) <= (uint32_t)(PM_DEAD_LINKED - PM_NOCLIP))
    {
        return false;
    }

    viewmodelWeaponIndex = BG_GetViewmodelWeaponIndex(ps);
    weapDef = BG_GetWeaponDef(viewmodelWeaponIndex);
    if (!weapDef->aimDownSight)
        return false;

    weaponstate = ps->weaponstate;
    if (weaponstate >= WEAPON_OFFHAND_INIT && weaponstate <= WEAPON_OFFHAND_END)
        return false;

    return weaponstate != WEAPON_MELEE_INIT
        && weaponstate != WEAPON_MELEE_FIRE
        && weaponstate != WEAPON_MELEE_END
        && weaponstate != WEAPON_RAISING
        && weaponstate != WEAPON_RAISING_ALTSWITCH
        && weaponstate != WEAPON_DROPPING
        && weaponstate != WEAPON_DROPPING_QUICK
        && weaponstate != WEAPON_NIGHTVISION_WEAR
        && weaponstate != WEAPON_NIGHTVISION_REMOVE
        && (ps->eFlags & 0x300) == 0 // accurate flag
        && (ps->weapFlags & 0x20) == 0 // accurate flag
        && (!weapDef->noAdsWhenMagEmpty || ps->ammoclip[BG_ClipForWeapon(ps->weapon)]);
}
#endif

void __cdecl PM_ExitAimDownSight(playerState_s *ps)
{
    PM_AddEvent(ps, EV_RESET_ADS);
    ps->pm_flags &= ~PMF_SIGHT_AIMING;
}

void __cdecl PM_UpdateAimDownSightLerp(pmove_t *pm, pml_t *pml)
{
    double v2; // st7
    float v3; // [esp+0h] [ebp-2Ch]
    float v4; // [esp+4h] [ebp-28h]
    float v5; // [esp+8h] [ebp-24h]
    float fWeaponPosFrac; // [esp+10h] [ebp-1Ch]
    float v7; // [esp+14h] [ebp-18h]
    bool adsRequested; // [esp+1Bh] [ebp-11h]
    int weapIndex; // [esp+1Ch] [ebp-10h]
    WeaponDef *weapDef; // [esp+20h] [ebp-Ch]
    playerState_s *ps; // [esp+24h] [ebp-8h]

    ps = pm->ps;
    iassert(ps);

    weapIndex = BG_GetViewmodelWeaponIndex(ps);
    weapDef = BG_GetWeaponDef(weapIndex);
    if (player_scopeExitOnDamage->current.enabled && ps->damageCount && weapDef->overlayReticle)
    {
        PM_ExitAimDownSight(ps);
        ps->fWeaponPosFrac = 0.0;
        ps->adsDelayTime = 0;
    }
    else if (weapDef->aimDownSight && (ps->eFlags & 0x300) == 0)
    {
        adsRequested = 0;
        if (!weapDef->bSegmentedReload && ps->weaponstate == WEAPON_RELOADING
            && ps->weaponTime - weapDef->iPositionReloadTransTime > 0
            || weapDef->bSegmentedReload
            && (ps->weaponstate == WEAPON_RELOADING
                || ps->weaponstate == WEAPON_RELOADING_INTERUPT
                || ps->weaponstate == WEAPON_RELOAD_START
                || ps->weaponstate == WEAPON_RELOAD_START_INTERUPT
                || ps->weaponstate == WEAPON_RELOAD_END
                    && ps->weaponTime - weapDef->iPositionReloadTransTime > 0)
            || !weapDef->bRechamberWhileAds && ps->weaponstate == WEAPON_RECHAMBERING)
        {
            adsRequested = 0;
        }
        else if ((ps->pm_flags & PMF_SIGHT_AIMING) != 0)
        {
            adsRequested = 1;
        }
        if (weapDef->adsFireOnly && ps->weaponDelay && ps->weaponstate == WEAPON_FIRING)
            adsRequested = 1;
        if (ps->fWeaponPosFrac != 1.0 || adsRequested || player_adsExitDelay->current.integer <= 0)
        {
            ps->adsDelayTime = 0;
        }
        else
        {
            if (!ps->adsDelayTime)
                ps->adsDelayTime = player_adsExitDelay->current.integer + pm->cmd.serverTime;
            if (ps->adsDelayTime <= pm->cmd.serverTime)
                ps->adsDelayTime = 0;
            else
                adsRequested = 1;
        }
        if (adsRequested && ps->fWeaponPosFrac != 1.0 || !adsRequested && ps->fWeaponPosFrac != 0.0)
        {
            float transitionScale = 1.0f;
#ifdef KISAK_MP
            if (DB_IsIW3CampaignSession())
            {
                const dvar_s *thirdPerson = Dvar_FindVar("iw3_campaign_thirdPerson");
                const dvar_s *transitionDvar = Dvar_FindVar("camera_thirdPersonAdsTransScale");
                if ((thirdPerson && thirdPerson->current.enabled)
                    && transitionDvar)
                {
                    transitionScale = transitionDvar->current.value;
                }
            }
#endif
            if (adsRequested)
                v2 = (double)pml->msec * weapDef->fOOPosAnimLength[0] * transitionScale + ps->fWeaponPosFrac;
            else
                v2 = ps->fWeaponPosFrac - (double)pml->msec * weapDef->fOOPosAnimLength[1] * transitionScale;
            ps->fWeaponPosFrac = v2;
            fWeaponPosFrac = ps->fWeaponPosFrac;
            v5 = fWeaponPosFrac - 1.0;
            if (v5 < 0.0)
                v7 = fWeaponPosFrac;
            else
                v7 = 1.0;
            v4 = 0.0 - fWeaponPosFrac;
            if (v4 < 0.0)
                v3 = v7;
            else
                v3 = 0.0;
            ps->fWeaponPosFrac = v3;
        }
    }
    else
    {
        ps->fWeaponPosFrac = 0.0;
        ps->adsDelayTime = 0;
    }
}

bool __cdecl BG_UsingSniperScope(playerState_s *ps)
{
    return BG_GetWeaponDef(ps->weapon)->overlayReticle && ps->fWeaponPosFrac > 0.0;
}

int __cdecl PM_InteruptWeaponWithProneMove(playerState_s *ps)
{
    if (ps->weaponstate <= WEAPON_DROPPING_QUICK
        || ps->weaponstate == WEAPON_RELOADING
        || ps->weaponstate == WEAPON_RELOAD_START
        || ps->weaponstate == WEAPON_RELOAD_END
        || ps->weaponstate == WEAPON_RELOAD_START_INTERUPT
        || ps->weaponstate == WEAPON_RELOADING_INTERUPT
        || ps->weaponstate == WEAPON_RECHAMBERING)
    {
        return 1;
    }
    if (ps->weaponstate == WEAPON_FIRING
        || ps->weaponstate == WEAPON_MELEE_INIT
        || ps->weaponstate == WEAPON_MELEE_FIRE
        || ps->weaponstate == WEAPON_MELEE_END
        || ps->weaponstate >= WEAPON_OFFHAND_INIT && ps->weaponstate <= WEAPON_OFFHAND_END
        || ps->weaponstate == WEAPON_NIGHTVISION_WEAR
        || ps->weaponstate == WEAPON_NIGHTVISION_REMOVE)
    {
        return 0;
    }
    PM_Weapon_Idle(ps);
    return 1;
}

int32_t __cdecl BG_ClipForWeapon(uint32_t weapon)
{
    return BG_GetWeaponDef(weapon)->iClipIndex;
}

int32_t __cdecl BG_AmmoForWeapon(uint32_t weapon)
{
    return BG_GetWeaponDef(weapon)->iAmmoIndex;
}

int32_t __cdecl BG_WeaponIsClipOnly(uint32_t weapon)
{
    return BG_GetWeaponDef(weapon)->bClipOnly;
}

int32_t __cdecl BG_WeaponAmmo(const playerState_s *ps, uint32_t weapon)
{
    int32_t ammoIndex; // [esp+0h] [ebp-8h]

    ammoIndex = BG_AmmoForWeapon(weapon);
    return ps->ammoclip[BG_ClipForWeapon(weapon)] + ps->ammo[ammoIndex];
}

int __cdecl PM_WeaponAmmoAvailable(playerState_s *ps)
{
    return ps->ammoclip[BG_ClipForWeapon(ps->weapon)];
}

void __cdecl PM_AdjustAimSpreadScale(pmove_t *pm, pml_t *pml)
{
    double v2; // st7
    float v3; // [esp+8h] [ebp-58h]
    float v4; // [esp+Ch] [ebp-54h]
    float v5; // [esp+10h] [ebp-50h]
    float a1; // [esp+14h] [ebp-4Ch]
    float a2; // [esp+18h] [ebp-48h]
    float v8; // [esp+2Ch] [ebp-34h]
    float spreadOverrideScale; // [esp+34h] [ebp-2Ch]
    float wpnScale; // [esp+38h] [ebp-28h]
    int i; // [esp+44h] [ebp-1Ch]
    int ia; // [esp+44h] [ebp-1Ch]
    WeaponDef *weapDef; // [esp+48h] [ebp-18h]
    playerState_s *ps; // [esp+4Ch] [ebp-14h]
    float increase; // [esp+50h] [ebp-10h]
    float speedSquared; // [esp+54h] [ebp-Ch]
    float decrease; // [esp+58h] [ebp-8h]
    float viewchange; // [esp+5Ch] [ebp-4h]

    ps = pm->ps;
    iassert(ps);

    weapDef = BG_GetWeaponDef(ps->weapon);
    spreadOverrideScale = 1.0;
    wpnScale = weapDef->fHipSpreadDecayRate;
    if (wpnScale == 0.0)
    {
        increase = 0.0;
        decrease = 1.0;
    }
    else
    {
        spreadOverrideScale = ((double)ps->spreadOverride - weapDef->fHipSpreadStandMin)
            / (weapDef->hipSpreadStandMax - weapDef->fHipSpreadStandMin);
        if (ps->groundEntityNum != ENTITYNUM_NONE || ps->pm_type == PM_NORMAL_LINKED)
        {
            if ((ps->eFlags & 8) != 0)
            {
                wpnScale = wpnScale * weapDef->fHipSpreadProneDecay;
                spreadOverrideScale = ((double)ps->spreadOverride - weapDef->fHipSpreadProneMin)
                    / (weapDef->hipSpreadProneMax - weapDef->fHipSpreadProneMin);
            }
            else if ((ps->eFlags & 4) != 0)
            {
                wpnScale = wpnScale * weapDef->fHipSpreadDuckedDecay;
                spreadOverrideScale = ((double)ps->spreadOverride - weapDef->fHipSpreadDuckedMin)
                    / (weapDef->hipSpreadDuckedMax - weapDef->fHipSpreadDuckedMin);
            }
        }
        else
        {
            wpnScale = wpnScale * 0.5;
        }
        if (ps->spreadOverrideState == PSOS_RESETTING)
        {
            decrease = wpnScale * pml->frametime / spreadOverrideScale;
            increase = 0.0;
        }
        else
        {
            decrease = wpnScale * pml->frametime;
            if (ps->fWeaponPosFrac == 1.0)
            {
                increase = 0.0;
            }
            else
            {
                viewchange = 0.0;
                if (weapDef->fHipSpreadTurnAdd != 0.0)
                {
                    for (i = 0; i < 2; ++i)
                    {
                        a2 = (double)pm->oldcmd.angles[i] * 0.0054931640625;
                        a1 = (double)pm->cmd.angles[i] * 0.0054931640625;
                        v8 = AngleDelta(a1, a2);
                        v5 = I_fabs(v8);
                        viewchange = v5 * (float)0.0099999998 * weapDef->fHipSpreadTurnAdd / pml->frametime + viewchange;
                    }
                }
                if (weapDef->fHipSpreadMoveAdd != 0.0 && (pm->cmd.forwardmove || pm->cmd.rightmove))
                {
                    speedSquared = ps->velocity[1] * ps->velocity[1] + ps->velocity[0] * ps->velocity[0];
                    v4 = bg_aimSpreadMoveSpeedThreshold->current.value * bg_aimSpreadMoveSpeedThreshold->current.value;
                    if (v4 < (double)speedSquared)
                    {
                        v3 = sqrt(speedSquared);
                        viewchange = weapDef->fHipSpreadMoveAdd * v3 / (double)ps->speed + viewchange;
                    }
                }
                if (ps->groundEntityNum == ENTITYNUM_NONE && ps->pm_type != PM_NORMAL_LINKED)
                {
                    for (ia = 0; ia < 2; ++ia)
                        viewchange = (float)0.0099999998 * 128.0 + viewchange;
                }
                increase = viewchange * pml->frametime;
            }
        }
    }
    if (increase <= 0.0)
        v2 = ps->aimSpreadScale - decrease * 255.0;
    else
        v2 = increase * 255.0 + ps->aimSpreadScale;
    ps->aimSpreadScale = v2;
    if (ps->spreadOverrideState == PSOS_RESETTING && ps->aimSpreadScale * spreadOverrideScale < 255.0)
    {
        ps->spreadOverrideState = PSOS_DISABLED;
        ps->aimSpreadScale = ps->aimSpreadScale * spreadOverrideScale;
    }
    if (ps->aimSpreadScale >= 0.0)
    {
        if (ps->aimSpreadScale > 255.0)
            ps->aimSpreadScale = 255.0;
    }
    else
    {
        ps->aimSpreadScale = 0.0;
    }
}

bool __cdecl ShotLimitReached(playerState_s *ps, WeaponDef *weapDef)
{
    bool result; // al

    iassert(ps);
    iassert(weapDef);

    switch (weapDef->fireType)
    {
    case WEAPON_FIRETYPE_SINGLESHOT:
        if (!ps->weaponShotCount)
            goto LABEL_17;
        result = 1;
        break;
    case WEAPON_FIRETYPE_BURSTFIRE2:
        if (ps->weaponShotCount < 2)
            goto LABEL_17;
        result = 1;
        break;
    case WEAPON_FIRETYPE_BURSTFIRE3:
        if (ps->weaponShotCount < 3)
            goto LABEL_17;
        result = 1;
        break;
    case WEAPON_FIRETYPE_BURSTFIRE4:
        if (ps->weaponShotCount < 4)
            goto LABEL_17;
        result = 1;
        break;
    default:
    LABEL_17:
        result = 0;
        break;
    }
    return result;
}

int32_t __cdecl PM_GetWeaponFireButton(uint32_t weapon)
{
    WeaponDef* weapDef = BG_GetWeaponDef(weapon); // [esp+0h] [ebp-4h]
    iassert(weapDef);

    if (weapDef->weapType == WEAPTYPE_GRENADE && weapDef->hasDetonator)
        return 0x80000;
    else
        return 1;
}

void __cdecl PM_Weapon_Idle(playerState_s *ps)
{
#ifdef KISAK_MP
    ps->weapFlags &= ~2u;
    ps->pm_flags &= ~PMF_PRONEMOVE_OVERRIDDEN;
    if (G_IsServerGameSystem(ps->clientNum))
        Com_Printf(CON_CHANNEL_ANIM, "end weapon (idle)\n");
    ps->weaponTime = 0;
    ps->weaponDelay = 0;
    ps->weaponstate = WEAPON_READY;
    PM_StartWeaponAnim(ps, WEAP_IDLE);
#elif KISAK_SP
    uint32_t v1; // r10
    int pm_type; // r8
    uint32_t v3; // r9

    v1 = ps->weapFlags & 0xFFFFFFFD;
    pm_type = ps->pm_type;
    v3 = ps->pm_flags & 0xFFFFFDFF;
    ps->weaponTime = 0;
    ps->weaponDelay = 0;
    ps->weapFlags = v1;
    ps->pm_flags = v3;
    ps->weaponstate = WEAPON_READY;
    if (pm_type < PM_DEAD)
        ps->weapAnim = ~(uint16_t)ps->weapAnim & 0x200;
#endif
}

#if defined(KISAK_SP) || defined(KISAK_MP)
bool __cdecl ViewModelOverride(playerState_s *ps, pml_t *pml)
{
    WeaponDef *weapDef;

    iassert(ps);

    if ((ps->weapFlags & 0x400) == 0)
        return false;

    // Already playing the forced anim for the forced weapon: just tick it out.
    if (ps->weaponstate == ps->forcedViewAnimWeaponState && ps->weapon == ps->forcedViewAnimWeaponIdx)
    {
        ps->weaponTime -= pml->msec;
        if (ps->weaponTime <= 0)
        {
            ps->weapFlags &= ~0x400u;
            ps->weapon = ps->forcedViewAnimOriginalWeaponIdx;
            ps->weaponTime = 0;
            PM_StartWeaponAnim(ps, WEAP_IDLE);
        }
        return true;
    }

    weapDef = BG_GetWeaponDef(ps->forcedViewAnimWeaponIdx);
    iassert(weapDef);

    switch (ps->forcedViewAnimWeaponState)
    {
    case WEAPON_FIRING:
        PM_StartWeaponAnim(ps, WEAP_ATTACK);
        ps->weaponTime = weapDef->iFireTime;
        PM_AddEvent(ps, EV_FIRE_WEAPON);
        break;
    case WEAPON_RELOADING:
        PM_StartWeaponAnim(ps, WEAP_RELOAD);
        ps->weaponTime = weapDef->iReloadTime;
        PM_AddEvent(ps, EV_RELOAD);
        break;
    case WEAPON_NIGHTVISION_WEAR:            // "NVG_down"
        PM_StartWeaponAnim(ps, WEAP_NIGHTVISION_WEAR);
        ps->weaponTime = weapDef->nightVisionWearTime;
        PM_AddEvent(ps, EV_NIGHTVISION_WEAR);
        break;
    case WEAPON_NIGHTVISION_REMOVE:          // "NVG_up"
        PM_StartWeaponAnim(ps, WEAP_NIGHTVISION_REMOVE);
        ps->weaponTime = weapDef->nightVisionRemoveTime;
        PM_AddEvent(ps, EV_NIGHTVISION_REMOVE);
        break;
    default:
        if (DB_IsIW3CampaignSession() && Dvar_GetBool("iw3_campaignIntroDiagnostics"))
        {
            Com_PrintWarning(CON_CHANNEL_ANIM,
                "IW3 intro forced-viewmodel state trace: client %d pm_type %d flags 0x%08x current weapon %u/state %d/time %d; requested weapon %u/state %d original %u commandTime %d.\n",
                ps->clientNum, ps->pm_type, ps->weapFlags, ps->weapon, ps->weaponstate, ps->weaponTime,
                ps->forcedViewAnimWeaponIdx, ps->forcedViewAnimWeaponState,
                ps->forcedViewAnimOriginalWeaponIdx, ps->commandTime);
        }
        Com_PrintWarning(
            CON_CHANNEL_ANIM,
            "Trying to force viewmodel to play an animation not supported by code: %u.\n",
            ps->forcedViewAnimWeaponState);
        ps->weapFlags &= ~0x400u;
        return false;
    }

    ps->forcedViewAnimOriginalWeaponIdx = ps->weapon;
    ps->weapon = ps->forcedViewAnimWeaponIdx;
    ps->weaponstate = (weaponstate_t)ps->forcedViewAnimWeaponState;
    return true;
}
#endif

void __cdecl PM_Weapon(pmove_t *pm, pml_t *pml)
{
    const char *v2 = NULL; // eax
    int delayedAction = 0; // [esp+4h] [ebp-8h]

    playerState_s* ps = pm->ps; // [esp+8h] [ebp-4h]
    iassert(ps);

    if (ps->weaponstate != WEAPON_OFFHAND_PREPARE
        && ps->weaponstate != WEAPON_OFFHAND_START
        && ps->weaponstate != WEAPON_OFFHAND
        && ps->weaponstate != WEAPON_OFFHAND_HOLD
        && (ps->weapFlags & 2) != 0
        && !alwaysfails)
    {
        v2 = va("PWF_USING_OFFHAND set during non-offhand weapon state [%d]\n", ps->weaponstate);
        MyAssertHandler(".\\bgame\\bg_weapons.cpp", 3961, 0, v2);
    }
    if (ps->pm_type < PM_DEAD)
    {
        bool viewmodelOverridden = false;
#if defined(KISAK_SP) || defined(KISAK_MP)
        viewmodelOverridden = ViewModelOverride(ps, pml);
#endif
		
        if (!viewmodelOverridden && !G_ExitAfterConnectPaths() && (ps->pm_flags & PMF_RESPAWNED) == 0 && (ps->eFlags & 0x300) == 0)
        {
            PM_UpdateAimDownSightLerp(pm, pml);
            PM_UpdateHoldBreath(pm, pml);
            if (!PM_UpdateGrenadeThrow(ps, pml))
            {
                UpdatePendingTriggerPull(pm);
                delayedAction = PM_Weapon_WeaponTimeAdjust(pm, pml);
                if (!BurstFirePending(ps))
                {
                    PM_Weapon_CheckForNightVision(pm);
                    PM_Weapon_CheckForSprint(pm);
                    PM_Weapon_CheckForOffHand(pm);
                    PM_Weapon_CheckForChangeWeapon(pm);
                    PM_Weapon_CheckForReload(pm);
                    PM_Weapon_CheckForMelee(pm, delayedAction);
                    PM_Weapon_CheckForDetonation(pm);
                    PM_Weapon_CheckForGrenadeThrowCancel(pm);
                }
                if (!PM_Weapon_CheckForRechamber(ps, delayedAction))
                {
                    if ((ps->pm_flags & PMF_PRONE) != 0 && (pm->cmd.forwardmove || pm->cmd.rightmove) && ps->fWeaponPosFrac != 1.0
                        || ps->weaponstate == WEAPON_MELEE_INIT
                        || ps->weaponstate == WEAPON_MELEE_FIRE
                        || ps->weaponstate == WEAPON_MELEE_END)
                    {
                        ps->aimSpreadScale = 255.0;
                    }

                    iassert((ps->weaponTime >= 0) && (ps->weaponDelay >= 0));

                    if (delayedAction || !ps->weaponTime && !ps->weaponDelay)
                    {
                        switch (ps->weaponstate)
                        {
                        case WEAPON_RAISING:
                        case WEAPON_RAISING_ALTSWITCH:
                            PM_Weapon_FinishWeaponRaise(ps);
                            break;
                        case WEAPON_DROPPING:
                        case WEAPON_DROPPING_QUICK:
                            PM_Weapon_FinishWeaponChange(pm, ps->weaponstate == WEAPON_DROPPING_QUICK);
                            break;
                        case WEAPON_RELOADING:
                        case WEAPON_RELOADING_INTERUPT:
                            PM_Weapon_FinishReload(pm, delayedAction);
                            break;
                        case WEAPON_RELOAD_START:
                        case WEAPON_RELOAD_START_INTERUPT:
                            PM_Weapon_FinishReloadStart(pm, delayedAction);
                            break;
                        case WEAPON_RELOAD_END:
                            PM_Weapon_FinishReloadEnd(ps);
                            break;
                        case WEAPON_MELEE_INIT:
                            PM_Weapon_MeleeFire(ps);
                            break;
                        case WEAPON_MELEE_FIRE:
                            PM_Weapon_MeleeEnd(ps);
                            break;
                        case WEAPON_MELEE_END:
                        case WEAPON_OFFHAND_END:
                        case WEAPON_SPRINT_DROP:
                            PM_Weapon_Idle(ps);
                            break;
                        case WEAPON_OFFHAND_INIT:
                            PM_Weapon_OffHandPrepare(ps);
                            break;
                        case WEAPON_OFFHAND_PREPARE:
                            PM_Weapon_OffHandHold(ps);
                            break;
                        case WEAPON_OFFHAND_HOLD:
                            PM_Weapon_OffHand(pm);
                            break;
                        case WEAPON_OFFHAND_START:
                            PM_Weapon_OffHandStart(pm);
                            break;
                        case WEAPON_OFFHAND:
                            PM_Weapon_OffHandEnd(ps);
                            break;
                        case WEAPON_DETONATING:
                            PM_Detonate(ps, delayedAction);
                            break;
                        case WEAPON_SPRINT_RAISE:
                            Sprint_State_Loop(ps);
                            break;
                        case WEAPON_SPRINT_LOOP:
                            return;
                        case WEAPON_NIGHTVISION_WEAR:
                            PM_Weapon_FinishNightVisionWear(ps);
                            break;
                        case WEAPON_NIGHTVISION_REMOVE:
                            PM_Weapon_FinishNightVisionRemove(ps);
                            break;
                        default:
                            if (ps->weapon)
                            {
                                if (PM_Weapon_ShouldBeFiring(pm, delayedAction))
                                {
                                    if (!PM_Weapon_CheckGrenadeHold(pm, delayedAction) && (ps->pm_flags & PMF_FROZEN) == 0)
                                    {
                                        PM_Weapon_FireWeapon(ps, delayedAction);

                                        iassert((ps->weaponTime >= 0) && (ps->weaponDelay >= 0));

                                    }
                                }
                            }
                            break;
                        }
                    }
                }
            }
        }
    }
    else
    {
        ps->weapon = 0;
    }
}

void __cdecl PM_UpdateHoldBreath(pmove_t *pm, pml_t *pml)
{
    float lerp; // [esp+18h] [ebp-1Ch]
    float lerpa; // [esp+18h] [ebp-1Ch]
    int breathGaspTime; // [esp+1Ch] [ebp-18h]
    int weapIndex; // [esp+20h] [ebp-14h]
    float targetScale; // [esp+24h] [ebp-10h]
    float targetScalea; // [esp+24h] [ebp-10h]
    int breathHoldTime; // [esp+28h] [ebp-Ch]
    WeaponDef *weapDef; // [esp+2Ch] [ebp-8h]

    playerState_s* ps = pm->ps; // [esp+30h] [ebp-4h]
    iassert(ps);

    weapIndex = BG_GetViewmodelWeaponIndex(ps);
    weapDef = BG_GetWeaponDef(weapIndex);
    breathHoldTime = (int)(player_breath_hold_time->current.value * 1000.0);
    breathGaspTime = (int)(player_breath_gasp_time->current.value * 1000.0);
#ifdef KISAK_MP
    if ((ps->perks & 0x10) != 0)
        breathHoldTime += (int)(perk_extraBreath->current.value * 1000.0);
#endif
    if (breathHoldTime > 0)
    {
        if (ps->fWeaponPosFrac == 1.0
            && weapDef->overlayReticle
            && weapDef->weapClass != WEAPCLASS_ITEM
            && (pm->cmd.buttons & BUTTON_BREATH) != 0)
        {
            if (!ps->holdBreathTimer)
                PM_StartHoldBreath(ps);
        }
        else
        {
            PM_EndHoldBreath(ps);
        }
        if ((ps->weapFlags & 4) != 0)
            ps->holdBreathTimer += pml->msec;
        else
            ps->holdBreathTimer -= pml->msec;
        if (ps->holdBreathTimer < 0)
            ps->holdBreathTimer = 0;
        if ((ps->weapFlags & 4) != 0 && ps->holdBreathTimer > breathHoldTime)
        {
            ps->holdBreathTimer = breathGaspTime + breathHoldTime;
            PM_EndHoldBreath(ps);
        }
        if ((ps->weapFlags & 4) != 0)
        {
            targetScale = 0.0;
            lerp = player_breath_hold_lerp->current.value;
        }
        else
        {
            lerpa = (double)ps->holdBreathTimer / (double)(breathGaspTime + breathHoldTime);
            targetScale = (player_breath_gasp_scale->current.value - 1.0) * lerpa + 1.0;
            lerp = player_breath_gasp_lerp->current.value;
        }
        targetScalea = (targetScale - 1.0) * ps->fWeaponPosFrac + 1.0;
        ps->holdBreathScale = DiffTrack(targetScalea, ps->holdBreathScale, lerp, pml->frametime);
    }
    else
    {
        PM_EndHoldBreath(ps);
        ps->holdBreathScale = 1.0;
        ps->holdBreathTimer = 0;
    }
}

void __cdecl PM_StartHoldBreath(playerState_s *ps)
{
    ps->weapFlags |= 4u;
}

void __cdecl PM_EndHoldBreath(playerState_s *ps)
{
    ps->weapFlags &= ~4u;
}

int32_t __cdecl PM_Weapon_CheckForRechamber(playerState_s *ps, int32_t delayedAction)
{
    uint32_t bitNum; // [esp+0h] [ebp-8h]
    WeaponDef *weapDef; // [esp+4h] [ebp-4h]

    weapDef = BG_GetWeaponDef(ps->weapon);
    if (ps->weaponstate >= WEAPON_OFFHAND_INIT && ps->weaponstate <= WEAPON_OFFHAND_END)
        return 0;
    if (weapDef->bBoltAction)
    {
        bitNum = ps->weapon;
        iassert(ps);

        if (Com_BitCheckAssert(ps->weaponrechamber, bitNum, 16))
        {
            if (ps->weaponstate == WEAPON_RECHAMBERING)
            {
                if (delayedAction)
                {
                    Com_BitClearAssert(ps->weaponrechamber, ps->weapon, 16);
                    PM_AddEvent(ps, EV_EJECT_BRASS);
                    if (ps->weaponTime)
                        return 1;
                }
            }
            if (!ps->weaponTime
                || ps->weaponstate != WEAPON_FIRING
                && ps->weaponstate != WEAPON_RECHAMBERING
                && ps->weaponstate != WEAPON_MELEE_INIT
                && ps->weaponstate != WEAPON_MELEE_FIRE
                && ps->weaponstate != WEAPON_MELEE_END
                && !ps->weaponDelay)
            {
                if (ps->weaponstate == WEAPON_RECHAMBERING)
                {
                    PM_Weapon_FinishRechamber(ps);
                }
                else if (!ps->weaponstate)
                {
                    if (ps->fWeaponPosFrac <= 0.75)
                        PM_StartWeaponAnim(ps, WEAP_RECHAMBER);
                    else
                        PM_StartWeaponAnim(ps, WEAP_ADS_RECHAMBER);
                    ps->weaponstate = WEAPON_RECHAMBERING;
                    ps->weaponTime = weapDef->iRechamberTime;
                    if (weapDef->iRechamberBoltTime && weapDef->iRechamberBoltTime < weapDef->iRechamberTime)
                        ps->weaponDelay = weapDef->iRechamberBoltTime;
                    else
                        ps->weaponDelay = 1;
                    PM_AddEvent(ps, EV_RECHAMBER_WEAPON);
                }
            }
        }
    }
    return 0;
}

void __cdecl PM_Weapon_FinishRechamber(playerState_s *ps)
{
    PM_ContinueWeaponAnim(ps, WEAP_IDLE);
    ps->weaponstate = WEAPON_READY;
}

void __cdecl PM_ContinueWeaponAnim(playerState_s *ps, int32_t anim)
{
    if ((ps->weapAnim & 0xFFFFFDFF) != anim)
        PM_StartWeaponAnim(ps, anim);
}

void __cdecl PM_Weapon_FinishWeaponChange(pmove_t *pm, bool quick)
{
    bool v2; // [esp+8h] [ebp-34h]
    int weapon; // [esp+Ch] [ebp-30h]
    int bitNum; // [esp+10h] [ebp-2Ch]
    int altswitch; // [esp+18h] [ebp-24h]
    float aimspread; // [esp+1Ch] [ebp-20h]
    uint32_t oldweapon; // [esp+20h] [ebp-1Ch]
    uint32_t anim; // [esp+24h] [ebp-18h]
    uint32_t weapontime; // [esp+28h] [ebp-14h]
    const WeaponDef *weapDef; // [esp+2Ch] [ebp-10h]
    playerState_s *ps; // [esp+30h] [ebp-Ch]
    bool firstequip; // [esp+34h] [ebp-8h]
    uint32_t newweapon; // [esp+38h] [ebp-4h]

    ps = pm->ps;
    iassert(ps);
    iassert(WEAPONSTATE_DROPPING(ps->weaponstate));

    BG_GetWeaponDef(ps->weapon); // weird
    if (Mantle_IsWeaponInactive(ps))
    {
        newweapon = 0;
    }
    else
    {
        if ((ps->pm_flags & PMF_LADDER) != 0)
            goto LABEL_13;
        bitNum = pm->cmd.weapon;

        iassert(ps);

        if (Com_BitCheckAssert(ps->weapons, bitNum, 16))
        {
            if ((ps->weapFlags & 0x80) != 0)
            {
                newweapon = 0;
            }
            else
            {
                newweapon = pm->cmd.weapon;
                if (newweapon >= BG_GetNumWeapons())
                    newweapon = 0;
            }
        }
        else
        {
        LABEL_13:
            newweapon = 0;
        }
    }
    iassert(ps);

    if (!Com_BitCheckAssert(ps->weapons, newweapon, 16))
        newweapon = 0;
    oldweapon = ps->weapon;
    ps->weapon = (uint8_t)newweapon;

    iassert(ps->weapon == newweapon);

    weapDef = BG_GetWeaponDef(ps->weapon);
    if (oldweapon == newweapon)
    {
        ps->weaponstate = WEAPON_READY;
        PM_StartWeaponAnim(ps, WEAP_IDLE);
    }
    else
    {
        weapon = ps->weapon;
        iassert(ps);

        firstequip = !Com_BitCheckAssert(ps->weaponold, weapon, 16);
        Com_BitSetAssert(ps->weaponold, ps->weapon, 16);
        if ((ps->pm_flags & PMF_SPRINTING) == 0 && oldweapon)
        {
            v2 = newweapon && newweapon == BG_GetWeaponDef(oldweapon)->altWeaponIndex;
            altswitch = v2;
        }
        else
        {
            altswitch = 0;
        }
        if (altswitch)
        {
            weapontime = weapDef->iAltRaiseTime;
            if (ps->aimSpreadScale >= 128.0)
                aimspread = ps->aimSpreadScale;
            else
                aimspread = 128.0;
            anim = 18;
        }
        else
        {
            aimspread = 255.0;
            if (PM_WeaponClipEmpty(ps))
            {
                anim = 22;
                weapontime = weapDef->iEmptyRaiseTime;
            }
            else if (firstequip)
            {
                anim = 12;
                weapontime = weapDef->iFirstRaiseTime;
            }
            else if (quick)
            {
                anim = 20;
                weapontime = weapDef->quickRaiseTime;
            }
            else
            {
                anim = 11;
                weapontime = weapDef->iRaiseTime;
            }
            if (oldweapon)
            {
                if (firstequip)
                    PM_AddEvent(ps, EV_FIRST_RAISE_WEAPON);
                else
                    PM_AddEvent(ps, EV_RAISE_WEAPON);
#ifdef KISAK_MP
                BG_AnimScriptEvent(ps, ANIM_ET_RAISEWEAPON, 0, 0);
#endif
            }
        }
        PM_Weapon_BeginWeaponRaise(ps, anim, weapontime, aimspread, altswitch);
#ifdef KISAK_MP
        iassert(weapDef);
        BG_SetConditionBit(ps->clientNum, ANIM_COND_PLAYERANIMTYPE, weapDef->playerAnimType);
        BG_SetConditionBit(ps->clientNum, ANIM_COND_WEAPONCLASS, weapDef->weapClass);
#endif
        BG_TakeClipOnlyWeaponIfEmpty(ps, oldweapon);
    }
}

bool __cdecl PM_WeaponClipEmpty(playerState_s *ps)
{
    return ps->ammoclip[BG_ClipForWeapon(ps->weapon)] == 0;
}

void __cdecl PM_Weapon_BeginWeaponRaise(
    playerState_s *ps,
    uint32_t anim,
    uint32_t time,
    float aim,
    int32_t altSwitch)
{
    iassert(ps);
    iassert(aim >= 0);

    ps->weaponstate = (weaponstate_t)((altSwitch != 0) + 1);
    ps->weaponTime = time;
    ps->aimSpreadScale = aim;
    PM_SetProneMovementOverride(ps);
    PM_StartWeaponAnim(ps, anim);
}

void __cdecl BG_TakeClipOnlyWeaponIfEmpty(playerState_s *ps, int32_t weaponIndex)
{
    if (weaponIndex)
    {
        iassert(ps);

        if (Com_BitCheckAssert(ps->weapons, weaponIndex, 16)
            && BG_WeaponIsClipOnly(weaponIndex)
            && !ps->ammoclip[BG_ClipForWeapon(weaponIndex)]
            && !ps->ammo[BG_AmmoForWeapon(weaponIndex)]
                && !BG_GetWeaponDef(weaponIndex)->hasDetonator)
        {
            BG_TakePlayerWeapon(ps, weaponIndex, 0);
        }
    }
}

void __cdecl PM_Weapon_FinishWeaponRaise(playerState_s *ps)
{
    iassert(WEAPONSTATE_RAISING(ps->weaponstate));

    ps->weaponstate = WEAPON_READY;
    PM_StartWeaponAnim(ps, WEAP_IDLE);
}

void __cdecl PM_Weapon_FinishReloadStart(pmove_t *pm, int32_t delayedAction)
{
    WeaponDef *weapDef; // [esp+0h] [ebp-8h]
    playerState_s *ps; // [esp+4h] [ebp-4h]

    ps = pm->ps;
    iassert(ps);

    weapDef = BG_GetWeaponDef(ps->weapon);

    iassert((ps->weaponstate == WEAPON_RELOAD_START) || (ps->weaponstate == WEAPON_RELOAD_START_INTERUPT));

    if (delayedAction)
        PM_Weapon_ReloadDelayedAction(ps);
    if (!ps->weaponTime)
    {
        if (weapDef->bSegmentedReload && (pm->cmd.buttons & BUTTON_ATTACK) != 0)
            ps->weaponstate = WEAPON_RELOAD_START_INTERUPT;

        if (ps->weaponstate == WEAPON_RELOAD_START_INTERUPT && ps->ammoclip[BG_ClipForWeapon(ps->weapon)] || !PM_Weapon_AllowReload(ps))
        {
            Com_BitClearAssert(ps->weaponrechamber, ps->weapon, 16);
            if (weapDef->iReloadEndTime)
            {
                ps->weaponstate = WEAPON_RELOAD_END;
                PM_StartWeaponAnim(ps, WEAP_RELOAD_END);
                ps->weaponTime = weapDef->iReloadEndTime;
                PM_AddEvent(ps, EV_RELOAD_END);
            }
            else
            {
                ps->weaponstate = WEAPON_READY;
                PM_StartWeaponAnim(ps, WEAP_IDLE);
            }
        }
        else
        {
            PM_SetReloadingState(ps);
        }
    }
}

void __cdecl PM_SetReloadingState(playerState_s *ps)
{
    WeaponDef *weapDef; // [esp+4h] [ebp-4h]

    weapDef = BG_GetWeaponDef(ps->weapon);
    if (ps->ammoclip[BG_ClipForWeapon(ps->weapon)] || weapDef->weapType != WEAPTYPE_BULLET)
    {
        PM_StartWeaponAnim(ps, WEAP_RELOAD);
        ps->weaponTime = weapDef->iReloadTime;
        PM_AddEvent(ps, EV_RELOAD);
    }
    else
    {
        PM_StartWeaponAnim(ps, WEAP_RELOAD_EMPTY);
        ps->weaponTime = weapDef->iReloadEmptyTime;
        PM_AddEvent(ps, EV_RELOAD_FROM_EMPTY);
    }
    if (ps->weaponstate == WEAPON_RELOAD_START_INTERUPT)
        ps->weaponstate = WEAPON_RELOADING_INTERUPT;
    else
        ps->weaponstate = WEAPON_RELOADING;
    PM_SetWeaponReloadAddAmmoDelay(ps);
}

void __cdecl PM_SetWeaponReloadAddAmmoDelay(playerState_s *ps)
{
    uint32_t bitNum; // [esp+0h] [ebp-10h]
    int reloadTime; // [esp+8h] [ebp-8h]
    WeaponDef *weapDef; // [esp+Ch] [ebp-4h]

    weapDef = BG_GetWeaponDef(ps->weapon);
    if (ps->weaponstate == WEAPON_RELOAD_START || ps->weaponstate == WEAPON_RELOAD_START_INTERUPT)
    {
        if (weapDef->iReloadStartAddTime)
        {
            if (weapDef->iReloadStartAddTime >= weapDef->iReloadStartTime)
                reloadTime = weapDef->iReloadStartTime;
            else
                reloadTime = weapDef->iReloadStartAddTime;
        }
        else
        {
            reloadTime = 0;
        }
    }
    else
    {
        if (ps->ammoclip[BG_ClipForWeapon(ps->weapon)] || weapDef->weapType != WEAPTYPE_BULLET)
            reloadTime = weapDef->iReloadTime;
        else
            reloadTime = weapDef->iReloadEmptyTime;
        if (weapDef->iReloadAddTime && weapDef->iReloadAddTime < reloadTime)
            reloadTime = weapDef->iReloadAddTime;
    }
    if (!weapDef->bBoltAction)
        goto LABEL_26;
    bitNum = ps->weapon;
    
    iassert(ps);

    if (Com_BitCheckAssert(ps->weaponrechamber, bitNum, 16))
    {
        if (!reloadTime)
            reloadTime = ps->weaponTime;
        if (weapDef->iRechamberBoltTime < reloadTime)
            reloadTime = weapDef->iRechamberBoltTime;
        if (!reloadTime)
            reloadTime = 1;
        ps->weaponDelay = reloadTime;
    }
    else
    {
    LABEL_26:
        if (reloadTime)
            ps->weaponDelay = reloadTime;
    }
}

int __cdecl PM_Weapon_AllowReload(playerState_s *ps)
{
    int clipWeap; // [esp+0h] [ebp-Ch]
    WeaponDef *weapDef; // [esp+8h] [ebp-4h]

    weapDef = BG_GetWeaponDef(ps->weapon);
    clipWeap = BG_ClipForWeapon(ps->weapon);
    if (ps->ammo[BG_AmmoForWeapon(ps->weapon)] && ps->ammoclip[clipWeap] < weapDef->iClipSize)
    {
        if (!weapDef->bNoPartialReload)
            return 1;
        if (weapDef->iReloadAmmoAdd && weapDef->iReloadAmmoAdd < weapDef->iClipSize)
        {
            if (weapDef->iClipSize - ps->ammoclip[clipWeap] >= weapDef->iReloadAmmoAdd)
                return 1;
        }
        else if (!ps->ammoclip[clipWeap])
        {
            return 1;
        }
    }
    return 0;
}

void __cdecl PM_Weapon_ReloadDelayedAction(playerState_s *ps)
{
    uint32_t bitNum; // [esp+0h] [ebp-14h]
    int reloadTime; // [esp+8h] [ebp-Ch]
    int reloadTimea; // [esp+8h] [ebp-Ch]
    int rechamberTime; // [esp+Ch] [ebp-8h]
    WeaponDef *weapDef; // [esp+10h] [ebp-4h]

    weapDef = BG_GetWeaponDef(ps->weapon);
    if (!weapDef->bBoltAction)
        goto LABEL_28;

    bitNum = ps->weapon;
    
    iassert(ps);

    if (!Com_BitCheckAssert(ps->weaponrechamber, bitNum, 16))
    {
    LABEL_28:
        PM_ReloadClip(ps);
        return;
    }
    Com_BitClearAssert(ps->weaponrechamber, ps->weapon, 16);
    PM_AddEvent(ps, EV_EJECT_BRASS);
    if (ps->weaponstate != WEAPON_RELOAD_START && ps->weaponstate != WEAPON_RELOAD_START_INTERUPT
        || weapDef->iReloadStartAddTime)
    {
        if (ps->weaponTime)
        {
            if (ps->weaponstate == WEAPON_RELOAD_START || ps->weaponstate == WEAPON_RELOAD_START_INTERUPT)
            {
                iassert(weapDef->iReloadStartAddTime);

                reloadTime = weapDef->iReloadStartAddTime >= weapDef->iReloadStartTime
                    ? weapDef->iReloadStartTime
                    : weapDef->iReloadStartAddTime;
            }
            else
            {
                if (ps->ammoclip[BG_ClipForWeapon(ps->weapon)] || weapDef->weapType != WEAPTYPE_BULLET)
                    reloadTime = weapDef->iReloadTime;
                else
                    reloadTime = weapDef->iReloadEmptyTime;
                if (weapDef->iReloadAddTime && weapDef->iReloadAddTime < reloadTime)
                    reloadTime = weapDef->iReloadAddTime;
            }
            rechamberTime = weapDef->iRechamberBoltTime >= reloadTime ? 1 : weapDef->iRechamberBoltTime;
            reloadTimea = reloadTime - rechamberTime;
            if (reloadTimea >= 1)
            {
                ps->weaponDelay = reloadTimea;
                return;
            }
        }
        goto LABEL_28;
    }
}

void __cdecl PM_ReloadClip(playerState_s *ps)
{
    int clip; // [esp+0h] [ebp-18h]
    int ammo; // [esp+4h] [ebp-14h]
    int ammoAdd; // [esp+Ch] [ebp-Ch]
    WeaponDef *weapDef; // [esp+14h] [ebp-4h]

    weapDef = BG_GetWeaponDef(ps->weapon);
    if (ps->weaponstate != WEAPON_RELOAD_START && ps->weaponstate != WEAPON_RELOAD_START_INTERUPT
        || weapDef->iReloadStartAdd)
    {
        ammo = BG_AmmoForWeapon(ps->weapon);
        clip = BG_ClipForWeapon(ps->weapon);
        ammoAdd = weapDef->iClipSize - ps->ammoclip[clip];
        if (ammoAdd > ps->ammo[ammo])
            ammoAdd = ps->ammo[ammo];
        if (ps->weaponstate == WEAPON_RELOAD_START || ps->weaponstate == WEAPON_RELOAD_START_INTERUPT)
        {
            if (weapDef->iReloadStartAdd < weapDef->iClipSize && ammoAdd > weapDef->iReloadStartAdd)
                ammoAdd = weapDef->iReloadStartAdd;
        }
        else if (weapDef->iReloadAmmoAdd
            && weapDef->iReloadAmmoAdd < weapDef->iClipSize
            && ammoAdd > weapDef->iReloadAmmoAdd)
        {
            ammoAdd = weapDef->iReloadAmmoAdd;
        }
        if (ammoAdd)
        {
            ps->ammo[ammo] -= ammoAdd;
            ps->ammoclip[clip] += ammoAdd;
            PM_AddEvent(ps, EV_RELOAD_ADDAMMO);
        }
    }
}

void __cdecl PM_Weapon_FinishReload(pmove_t *pm, int32_t delayedAction)
{
    WeaponDef *weapDef; // [esp+0h] [ebp-8h]
    playerState_s *ps; // [esp+4h] [ebp-4h]

    ps = pm->ps;
    iassert(ps);
    iassert((ps->weaponstate == WEAPON_RELOADING) || (ps->weaponstate == WEAPON_RELOADING_INTERUPT));


    weapDef = BG_GetWeaponDef(ps->weapon);
    if (!delayedAction || (PM_Weapon_ReloadDelayedAction(ps), !ps->weaponTime))
    {
        if (!ps->weaponTime)
        {
            if (weapDef->bSegmentedReload && (pm->cmd.buttons & BUTTON_ATTACK) != 0)
                ps->weaponstate = WEAPON_RELOADING_INTERUPT;
            Com_BitClearAssert(ps->weaponrechamber, ps->weapon, 16);
            if (!weapDef->bSegmentedReload)
                goto LABEL_19;
            if (ps->weaponstate != WEAPON_RELOADING_INTERUPT && PM_Weapon_AllowReload(ps))
            {
                PM_SetReloadingState(ps);
                return;
            }
            if (weapDef->iReloadEndTime)
            {
                ps->weaponstate = WEAPON_RELOAD_END;
                PM_StartWeaponAnim(ps, WEAP_RELOAD_END);
                ps->weaponTime = weapDef->iReloadEndTime;
                PM_AddEvent(ps, EV_RELOAD_END);
            }
            else
            {
            LABEL_19:
                ps->weaponstate = WEAPON_READY;
                PM_StartWeaponAnim(ps, WEAP_IDLE);
            }
        }
    }
}

void __cdecl PM_Weapon_FinishReloadEnd(playerState_s *ps)
{
    iassert(ps->weaponstate == WEAPON_RELOAD_END);

    ps->weaponstate = WEAPON_READY;
    PM_StartWeaponAnim(ps, WEAP_IDLE);
}

void __cdecl PM_Weapon_CheckForReload(pmove_t *pm)
{
    float frac; // [esp+8h] [ebp-1Ch]
    int doReload; // [esp+Ch] [ebp-18h]
    int clipWeap; // [esp+10h] [ebp-14h]
    int ammoWeap; // [esp+14h] [ebp-10h]
    WeaponDef *weapDef; // [esp+18h] [ebp-Ch]
    playerState_s *ps; // [esp+1Ch] [ebp-8h]
    bool reloadRequested; // [esp+20h] [ebp-4h]

    doReload = 0;
    ps = pm->ps;
    iassert(ps);
    weapDef = BG_GetWeaponDef(ps->weapon);
    if ((ps->weaponstate < WEAPON_OFFHAND_INIT || ps->weaponstate > WEAPON_OFFHAND_END)
        && ps->weaponstate != WEAPON_MELEE_INIT
        && ps->weaponstate != WEAPON_MELEE_FIRE
        && ps->weaponstate != WEAPON_MELEE_END)
    {
        reloadRequested = (pm->cmd.buttons & BUTTON_RELOAD) != 0;
        if ((ps->weapFlags & 1) != 0)
        {
            ps->weapFlags &= ~1u;
            reloadRequested = 1;
        }
        if (weapDef->bSegmentedReload
            && (ps->weaponstate == WEAPON_RELOAD_START || ps->weaponstate == WEAPON_RELOADING)
            && (pm->cmd.buttons & BUTTON_ATTACK) != 0
            && (pm->oldcmd.buttons & BUTTON_ATTACK) == 0)
        {
            if (ps->weaponstate == WEAPON_RELOAD_START && weapDef->iReloadStartTime)
            {
                frac = (double)(weapDef->iReloadStartTime - ps->weaponTime) / (double)weapDef->iReloadStartTime;
                if (MY_RELOADSTART_INTERUPT_IGNORE_FRAC < (double)frac)
                    ps->weaponstate = WEAPON_RELOAD_START_INTERUPT;
            }
            else if (ps->weaponstate == WEAPON_RELOADING)
            {
                ps->weaponstate = WEAPON_RELOADING_INTERUPT;
            }
        }
        switch (ps->weaponstate)
        {
        case WEAPON_RAISING:
        case WEAPON_RAISING_ALTSWITCH:
        case WEAPON_DROPPING:
        case WEAPON_DROPPING_QUICK:
            return;
        case WEAPON_RELOADING:
        case WEAPON_RELOADING_INTERUPT:
        case WEAPON_RELOAD_START:
        case WEAPON_RELOAD_START_INTERUPT:
        case WEAPON_RELOAD_END:
#ifdef KISAK_MP
            if (pm->proneChange)
            {
                if (!BG_WeaponIsClipOnly(ps->weapon))
                    BG_AnimScriptEvent(ps, ANIM_ET_RELOAD, 0, 1);
            }
#endif
            break;
        default:
            clipWeap = BG_ClipForWeapon(ps->weapon);
            ammoWeap = BG_AmmoForWeapon(ps->weapon);
            if (reloadRequested && PM_Weapon_AllowReload(ps))
                doReload = 1;
            if (!ps->ammoclip[clipWeap]
                && ps->ammo[ammoWeap]
                    && ps->weaponstate != WEAPON_FIRING
                        && (ps->weaponstate < WEAPON_SPRINT_RAISE || ps->weaponstate > WEAPON_SPRINT_DROP))
            {
                doReload = 1;
            }
            if (doReload)
                PM_BeginWeaponReload(ps);
            break;
        }
    }
}

void __cdecl PM_BeginWeaponReload(playerState_s *ps)
{
    WeaponDef *weapDef; // [esp+0h] [ebp-4h]

    weapDef = BG_GetWeaponDef(ps->weapon);
    if ((!ps->weaponstate
        || ps->weaponstate == WEAPON_FIRING
        || ps->weaponstate == WEAPON_RECHAMBERING
        || ps->weaponstate >= WEAPON_SPRINT_RAISE && ps->weaponstate <= WEAPON_SPRINT_DROP)
        && ps->weapon
        && ps->weapon < BG_GetNumWeapons())
    {
#ifdef KISAK_MP
        if (!BG_WeaponIsClipOnly(ps->weapon))
            BG_AnimScriptEvent(ps, ANIM_ET_RELOAD, 0, 1);
#endif
        ps->weaponShotCount = 0;
        PM_AddEvent(ps, EV_RESET_ADS);
        PM_AddEvent(ps, EV_RELOAD_START_NOTIFY);
        if (weapDef->bSegmentedReload && weapDef->iReloadStartTime)
        {
            PM_StartWeaponAnim(ps, WEAP_RELOAD_START);
            ps->weaponTime = weapDef->iReloadStartTime;
            ps->weaponstate = WEAPON_RELOAD_START;
            PM_AddEvent(ps, EV_RELOAD_START);
            PM_SetWeaponReloadAddAmmoDelay(ps);
        }
        else
        {
            PM_SetReloadingState(ps);
        }
    }
}

bool __cdecl BurstFirePending(playerState_s *ps)
{
    iassert(ps);

    if (!ps->weapon)
        return 0;

    WeaponDef* weapDef = BG_GetWeaponDef(ps->weapon); // [esp+0h] [ebp-4h]

    if (weapDef->fireType == WEAPON_FIRETYPE_FULLAUTO)
        return 0;

    if (ps->weaponShotCount)
        return !ShotLimitReached(ps, weapDef);

    return 0;
}

void __cdecl UpdatePendingTriggerPull(pmove_t *pm)
{
    playerState_s* ps = pm->ps; // [esp+4h] [ebp-4h]
    iassert(ps);

    if (BG_GetWeaponDef(ps->weapon)->fireType >= (uint32_t)WEAPON_FIRETYPE_BURSTFIRE2
        && (pm->cmd.buttons & BUTTON_ATTACK) != 0
        && (pm->oldcmd.buttons & BUTTON_ATTACK) == 0)
    {
        ps->weapFlags |= 0x100u;
    }
}

int __cdecl PM_Weapon_WeaponTimeAdjust(pmove_t *pm, pml_t *pml)
{
    bool v3; // [esp+0h] [ebp-74h]
    bool v4; // [esp+4h] [ebp-70h]
    int weaponTime; // [esp+8h] [ebp-6Ch]
    int weaponDelay; // [esp+Ch] [ebp-68h]
    int weaponRestrictKickTime; // [esp+10h] [ebp-64h]
    int msec; // [esp+68h] [ebp-Ch]
    WeaponDef *weapDef; // [esp+6Ch] [ebp-8h]
    playerState_s *ps; // [esp+70h] [ebp-4h]

    ps = pm->ps;
    iassert(ps);

    weapDef = BG_GetWeaponDef(ps->weapon);
    if (ps->weaponRestrictKickTime > 0)
    {
        ps->weaponRestrictKickTime -= pml->msec;
        if (ps->weaponRestrictKickTime < 0)
            weaponRestrictKickTime = 0;
        else
            weaponRestrictKickTime = ps->weaponRestrictKickTime;
        ps->weaponRestrictKickTime = weaponRestrictKickTime;
    }
#ifdef KISAK_MP
    if ((ps->weaponstate == WEAPON_RELOADING
        || ps->weaponstate == WEAPON_RELOAD_START
        || ps->weaponstate == WEAPON_RELOAD_END
        || ps->weaponstate == WEAPON_RELOAD_START_INTERUPT
        || ps->weaponstate == WEAPON_RELOADING_INTERUPT)
        && (ps->perks & 4) != 0)
    {
        if (perk_weapReloadMultiplier->current.value == 0.0)
        {
            if (ps->weaponTime < ps->weaponDelay)
                weaponDelay = ps->weaponDelay;
            else
                weaponDelay = ps->weaponTime;
            msec = weaponDelay;
        }
        else
        {
            msec = SnapFloatToInt(pml->msec / perk_weapReloadMultiplier->current.value);
        }
    }
    else if ((ps->weaponstate == WEAPON_FIRING
        || ps->weaponstate == WEAPON_RECHAMBERING)
        && (ps->perks & 8) != 0)
    {
        if (perk_weapRateMultiplier->current.value == 0.0)
        {
            if (ps->weaponTime < ps->weaponDelay)
                weaponTime = ps->weaponDelay;
            else
                weaponTime = ps->weaponTime;
            msec = weaponTime;
        }
        else
        {
            msec = SnapFloatToInt(pml->msec / perk_weapRateMultiplier->current.value);
        }
    }
    else
#endif
    {
        msec = pml->msec;
    }
    if (ps->weaponTime)
    {
        ps->weaponTime -= msec;
        if (ps->weaponTime <= 0)
        {
            if (ps->weaponstate == WEAPON_FIRING && WeaponUsesBurstCooldown(ps->weapon) && !BurstFirePending(ps))
            {
                if (player_burstFireCooldown->current.value == 0.0)
                {
                    ps->weaponTime = 1;
                }
                else
                {
                    ps->weaponTime = SnapFloatToInt(player_burstFireCooldown->current.value * 1000.0f);
                }
                PM_ContinueWeaponAnim(ps, WEAP_IDLE);
                ps->weaponstate = WEAPON_READY;
                return 0;
            }
            v4 = (ps->weapFlags & 0x100) == 0 && ShotLimitReached(ps, weapDef);
            v3 = weapDef->weapType == WEAPTYPE_GRENADE && weapDef->holdButtonToThrow;
            if ((ps->weaponstate < WEAPON_OFFHAND_INIT || ps->weaponstate > WEAPON_OFFHAND_END)
                && (v4 || v3)
                && (pm->cmd.buttons & BUTTON_ATTACK) != 0
                && ps->weapon == pm->cmd.weapon
                && PM_WeaponAmmoAvailable(ps))
            {
                ps->weaponTime = 1;
                if (ps->weaponstate == WEAPON_RELOADING
                    || ps->weaponstate == WEAPON_RELOAD_START
                    || ps->weaponstate == WEAPON_RELOAD_END
                    || ps->weaponstate == WEAPON_RELOAD_START_INTERUPT
                    || ps->weaponstate == WEAPON_RELOADING_INTERUPT)
                {
#ifdef KISAK_MP 
                    if (G_IsServerGameSystem(ps->clientNum))
                        Com_Printf(CON_CHANNEL_ANIM, "end weapon (timeout)\n");
#endif
                    ps->weaponTime = 0;
                    ps->weaponShotCount = 0;
                }
                else if (ps->weaponstate == WEAPON_RECHAMBERING)
                {
                    PM_Weapon_FinishRechamber(ps);
                }
                else if (ps->weaponstate == WEAPON_FIRING
                    || ps->weaponstate == WEAPON_RECHAMBERING
                    || ps->weaponstate == WEAPON_MELEE_INIT
                    || ps->weaponstate == WEAPON_MELEE_FIRE
                    || ps->weaponstate == WEAPON_MELEE_END)
                {
                    PM_ContinueWeaponAnim(ps, WEAP_IDLE);
                    ps->weaponstate = WEAPON_READY;
                }
            }
            else
            {
#ifdef KISAK_MP
                if (G_IsServerGameSystem(ps->clientNum))
                    Com_Printf(CON_CHANNEL_ANIM, "end weapon (timeout)\n");
#endif
                if (((pm->cmd.buttons & BUTTON_ATTACK) == 0 || (ps->weapFlags & 0x100) != 0) && !BurstFirePending(ps))
                    ps->weaponShotCount = 0;
                ps->weaponTime = 0;
            }
        }
    }
    if (!ps->weaponDelay)
        return 0;
    ps->weaponDelay -= msec;
    if (ps->weaponDelay > 0)
        return 0;
    ps->weaponDelay = 0;
    return 1;
}

bool __cdecl WeaponUsesBurstCooldown(uint32_t weaponIdx)
{
    weapFireType_t fireType; // [esp+0h] [ebp-8h]

    if (!weaponIdx)
        return 0;
    fireType = BG_GetWeaponDef(weaponIdx)->fireType;
    return fireType >= WEAPON_FIRETYPE_BURSTFIRE2 && fireType <= WEAPON_FIRETYPE_BURSTFIRE4;
}

void __cdecl PM_Weapon_CheckForChangeWeapon(pmove_t *pm)
{
    int bitNum; // [esp+0h] [ebp-8h]
    playerState_s *ps; // [esp+4h] [ebp-4h]

    ps = pm->ps;
    iassert(ps);

    if (ps->weaponstate != WEAPON_MELEE_INIT
        && ps->weaponstate != WEAPON_MELEE_FIRE
        && ps->weaponstate != WEAPON_MELEE_END
        && (ps->weaponstate < WEAPON_OFFHAND_INIT || ps->weaponstate > WEAPON_OFFHAND_END)
        && ps->weaponstate != WEAPON_NIGHTVISION_WEAR
        && ps->weaponstate != WEAPON_NIGHTVISION_REMOVE
        && (!ps->weaponTime
            || ps->weaponstate == WEAPON_RELOADING
            || ps->weaponstate == WEAPON_RELOAD_START
            || ps->weaponstate == WEAPON_RELOAD_END
            || ps->weaponstate == WEAPON_RELOAD_START_INTERUPT
            || ps->weaponstate == WEAPON_RELOADING_INTERUPT
            || ps->weaponstate == WEAPON_RECHAMBERING
            || ps->weaponstate != WEAPON_FIRING
            && ps->weaponstate != WEAPON_RECHAMBERING
            && ps->weaponstate != WEAPON_MELEE_INIT
            && ps->weaponstate != WEAPON_MELEE_FIRE
            && ps->weaponstate != WEAPON_MELEE_END
            && !ps->weaponDelay))
    {
        if (Mantle_IsWeaponInactive(ps))
        {
            if (ps->weapon)
                PM_BeginWeaponChange(ps, 0, 1);
        }
        else if ((ps->pm_flags & PMF_LADDER) != 0)
        {
            if (ps->weapon)
                PM_BeginWeaponChange(ps, 0, 1);
        }
#ifdef KISAK_MP
        else if ((ps->weapFlags & 0x80) != 0)
#elif KISAK_SP
        else if ((ps->weapFlags & 0x80) != 0 || ((ps->eFlags & 0x20000) != 0 && (ps->eFlags & 0x80000) == 0))
#endif
        {
            if (ps->weapon)
                PM_BeginWeaponChange(ps, 0, 0);
        }
        else if (ps->weapon == pm->cmd.weapon
            || (ps->pm_flags & (PMF_RESPAWNED | PMF_FROZEN)) != 0 && ps->weapon
#ifdef KISAK_UNIFIED_RUNTIME
            || (ps->pm_flags & PMF_SCRIPT_NO_WEAPON_SWITCH) != 0 && ps->weapon != pm->cmd.weapon
#endif
            || pm->cmd.weapon && !BG_IsWeaponValid(ps, pm->cmd.weapon))
        {
            if (ps->weapon == pm->cmd.weapon
                && (ps->weaponstate == WEAPON_DROPPING || ps->weaponstate == WEAPON_DROPPING_QUICK))
            {
                PM_Weapon_Idle(ps);
                PM_StartWeaponAnim(ps, WEAP_FORCE_IDLE);
            }
            else if (ps->weapon)
            {
                bitNum = ps->weapon;
                iassert(ps);

                if (!Com_BitCheckAssert(ps->weapons, bitNum, 16))
                    PM_BeginWeaponChange(ps, 0, 0);
            }
        }
        else
        {
            PM_BeginWeaponChange(ps, pm->cmd.weapon, (ps->mantleState.flags & 0x10) != 0);
        }
    }
}

void __cdecl PM_BeginWeaponChange(playerState_s *ps, uint32_t newweapon, bool quick)
{
    int32_t quickDropTime; // edx
    bool v5; // [esp+0h] [ebp-14h]
    bool noammo; // [esp+4h] [ebp-10h]
    int32_t altswitch; // [esp+8h] [ebp-Ch]
    uint32_t oldweapon; // [esp+Ch] [ebp-8h]
    WeaponDef *weapDefOld; // [esp+10h] [ebp-4h]

    bcassert(newweapon, BG_GetNumWeapons());

    if (!newweapon)
        goto LABEL_8;

    iassert(ps);

    if (Com_BitCheckAssert(ps->weapons, newweapon, 16))
    {
    LABEL_8:
        if (ps->weaponstate != WEAPON_DROPPING && ps->weaponstate != WEAPON_DROPPING_QUICK)
        {
            if (newweapon && BG_GetWeaponDef(newweapon)->weapClass == WEAPCLASS_PISTOL)
                quick = 1;
            if (ps->weaponstate == WEAPON_RELOADING
                || ps->weaponstate == WEAPON_RELOAD_START
                || ps->weaponstate == WEAPON_RELOAD_END
                || ps->weaponstate == WEAPON_RELOAD_START_INTERUPT
                || ps->weaponstate == WEAPON_RELOADING_INTERUPT)
            {
                BG_AddPredictableEventToPlayerstate(EV_STOP_WEAPON_SOUND, ps->weaponstate, ps);
            }
            ps->weaponDelay = 0;
            oldweapon = ps->weapon;
            if (!oldweapon)
                goto LABEL_55;

            iassert(ps);

            if (Com_BitCheckAssert(ps->weapons, oldweapon, 16) && ps->grenadeTimeLeft <= 0)
            {
                weapDefOld = BG_GetWeaponDef(oldweapon);
                if ((ps->pm_flags & PMF_SPRINTING) != 0)
                {
                    altswitch = 0;
                }
                else
                {
                    v5 = newweapon && newweapon == weapDefOld->altWeaponIndex;
                    altswitch = v5;
                }
                noammo = PM_WeaponClipEmpty(ps);
                ps->grenadeTimeLeft = 0;
                if (altswitch)
                {
                    PM_AddEvent(ps, EV_WEAPON_ALT);
                    PM_StartWeaponAnim(ps, WEAP_ALTSWITCHFROM);
                }
                else
                {
                    PM_AddEvent(ps, EV_PUTAWAY_WEAPON);
                    if ((ps->pm_flags & PMF_SPRINTING) == 0)
                    {
                        if (noammo)
                        {
                            PM_StartWeaponAnim(ps, WEAP_EMPTY_DROP);
                        }
                        else if (quick)
                        {
                            PM_StartWeaponAnim(ps, WEAP_QUICK_DROP);
                        }
                        else
                        {
                            PM_StartWeaponAnim(ps, WEAP_DROP);
                        }
                    }
                }
#ifdef KISAK_MP
                if (!altswitch && (ps->pm_flags & PMF_MANTLE) == 0)
                    BG_AnimScriptEvent(ps, ANIM_ET_DROPWEAPON, 0, 1);
#endif
                ps->weaponstate = (weaponstate_t)(quick + 3);
                PM_SetProneMovementOverride(ps);
                if (altswitch)
                {
                    ps->weaponTime = weapDefOld->iAltDropTime;
                }
                else if (noammo)
                {
                    ps->weaponTime = weapDefOld->iEmptyDropTime;
                }
                else
                {
                    if (quick)
                        quickDropTime = weapDefOld->quickDropTime;
                    else
                        quickDropTime = weapDefOld->iDropTime;
                    ps->weaponTime = quickDropTime;
                }
            }
            else
            {
            LABEL_55:
#ifdef KISAK_MP 
                if (G_IsServerGameSystem(ps->clientNum))
                    Com_Printf(CON_CHANNEL_ANIM, "end weapon (begin weapon change)\n");
#endif
                ps->weaponTime = 0;
                ps->weaponstate = (weaponstate_t)(quick + 3);
                ps->grenadeTimeLeft = 0;
                PM_SetProneMovementOverride(ps);
            }
        }
    }
}

int32_t __cdecl PM_Weapon_ShouldBeFiring(pmove_t *pm, int32_t delayedAction)
{
    bool v3; // [esp+0h] [ebp-10h]
    bool shouldStartFiring; // [esp+7h] [ebp-9h]
    playerState_s *ps; // [esp+8h] [ebp-8h]
    WeaponDef *weapDef; // [esp+Ch] [ebp-4h]

    ps = pm->ps;
    iassert(ps);

    weapDef = BG_GetWeaponDef(ps->weapon);

    shouldStartFiring = (pm->cmd.buttons & PM_GetWeaponFireButton(ps->weapon)) != 0;
    if (weapDef->freezeMovementWhenFiring && ps->groundEntityNum == ENTITYNUM_NONE)
        shouldStartFiring = 0;

#ifdef KISAK_SP
	if ((ps->weapFlags & 8) != 0 || (ps->weapFlags & 0x80) != 0)// g_friendlyfireDist & disableweapons
		return 0;

	// Weapon lock for javelin and stinger.
    if (shouldStartFiring && weapDef->requireLockonToFire)// not WeaponLockFinalized & too close (0x10) or no clearance (0x20)
    {
		if ((ps->weapLockFlags & 2) == 0)
		{
			PM_AddEvent(ps, EV_LOCKON_REQUIRED_HINT);
			shouldStartFiring = 0;
		}
		if (ps->weapLockFlags & 0x10)
		{
			PM_AddEvent(ps, EV_TARGET_TOO_CLOSE_HINT);
			shouldStartFiring = 0;
		}
		if (ps->weapLockFlags & 0x20)
		{
			PM_AddEvent(ps, EV_TARGET_NOT_ENOUGH_CLEARANCE);
			shouldStartFiring = 0;
		}
    }
#elif defined(KISAK_MP)
    // CoD4 campaign Javelin/Stinger scripts author lock state through the
    // same player-state flags as SP. The unified MP snapshot carries these
    // appended fields so firing obeys the retail lock, distance, and clearance
    // checks in campaign sessions.
    if (DB_IsIW3CampaignSession() && shouldStartFiring && weapDef->requireLockonToFire)
    {
        if ((ps->weapLockFlags & 2) == 0)
        {
            PM_AddEvent(ps, EV_LOCKON_REQUIRED_HINT);
            shouldStartFiring = 0;
        }
        if (ps->weapLockFlags & 0x10)
        {
            PM_AddEvent(ps, EV_TARGET_TOO_CLOSE_HINT);
            shouldStartFiring = 0;
        }
        if (ps->weapLockFlags & 0x20)
        {
            PM_AddEvent(ps, EV_TARGET_NOT_ENOUGH_CLEARANCE);
            shouldStartFiring = 0;
        }
    }
#endif

    v3 = delayedAction || BurstFirePending(ps);

    if (shouldStartFiring || v3)
        return 1;

    if (ps->weaponstate == WEAPON_FIRING)
        PM_ContinueWeaponAnim(ps, WEAP_IDLE);

    ps->weaponstate = WEAPON_READY;

    return 0;
}

void __cdecl PM_Weapon_FireWeapon(playerState_s *ps, int32_t delayedAction)
{
    WeaponDef *weapDef; // [esp+0h] [ebp-4h]

    weapDef = BG_GetWeaponDef(ps->weapon);
    if (PM_Weapon_CheckFiringAmmo(ps))
    {
        PM_Weapon_StartFiring(ps, delayedAction);
        if (!ps->weaponDelay)
        {
            if (PM_WeaponAmmoAvailable(ps) != -1 && (ps->eFlags & 0x300) == 0)
            {
                PM_WeaponUseAmmo(ps, ps->weapon, 1);
            }
            if (weapDef->weapType == WEAPTYPE_GRENADE)
                ps->weaponTime = weapDef->iFireTime;
            PM_Weapon_SetFPSFireAnim(ps);
            if (PM_WeaponClipEmpty(ps))
                PM_AddEvent(ps, EV_FIRE_WEAPON_LASTSHOT);
            else
                PM_AddEvent(ps, EV_FIRE_WEAPON);
            PM_HoldBreathFire(ps);
            PM_Weapon_AddFiringAimSpreadScale(ps);
            BG_SwitchWeaponsIfEmpty(ps);
        }
    }
}

void __cdecl PM_HoldBreathFire(playerState_s *ps)
{
    int weapIndex; // [esp+4h] [ebp-Ch]
    int breathHoldTime; // [esp+8h] [ebp-8h]
    WeaponDef *weapDef; // [esp+Ch] [ebp-4h]

    weapIndex = BG_GetViewmodelWeaponIndex(ps);
    weapDef = BG_GetWeaponDef(weapIndex);
    if (ps->fWeaponPosFrac == 1.0 && weapDef->overlayReticle && weapDef->weapClass != WEAPCLASS_ITEM)
    {
        breathHoldTime = (int)(player_breath_hold_time->current.value * 1000.0);
        if (ps->holdBreathTimer < breathHoldTime)
        {
            ps->holdBreathTimer += (int)(player_breath_fire_delay->current.value * 1000.0);
            if (ps->holdBreathTimer > breathHoldTime)
                ps->holdBreathTimer = breathHoldTime;
        }
        PM_EndHoldBreath(ps);
    }
}

void __cdecl PM_WeaponUseAmmo(playerState_s *ps, uint32_t wp, int32_t amount)
{
    int32_t v3; // [esp+0h] [ebp-Ch]
    int32_t idx; // [esp+8h] [ebp-4h]

    // Retail T4 WeaponDef.unlimitedAmmo is independent of the ordinary
    // sustain-ammo cheat. Preserve it in both the T4 co-op route and the
    // unified IW3 gameplay route when predicting/processing a shot.
    if (DB_IsT4CoopSession() || DB_IsT4WorldWithIW3Gameplay())
    {
        const WeaponDef *weapDef = BG_GetWeaponDef(wp);
        if (weapDef && DB_T4OatWeaponHasUnlimitedAmmo(weapDef->szInternalName))
        {
            static unsigned int unlimitedAmmoTraceCount = 0;
            if (Dvar_GetInt("developer") != 0 && unlimitedAmmoTraceCount < 4)
            {
                ++unlimitedAmmoTraceCount;
                Com_Printf(CON_CHANNEL_PLAYERWEAP,
                    "T4 unlimited ammo preserved: weapon=%s clip=%d amount=%d.\n",
                    weapDef->szInternalName, ps->ammoclip[BG_ClipForWeapon(wp)], amount);
            }
            return;
        }
    }

#if KISAK_SP
    if (!player_sustainAmmo->current.enabled )// || !WeaponValidForSustainAmmoCheat(wp))
#else
    if (!player_sustainAmmo->current.enabled || !CG_ShouldPlaySoundOnLocalClient())
#endif
    {
        idx = BG_ClipForWeapon(wp);
        if (ps->ammoclip[idx] < amount)
            v3 = ps->ammoclip[idx];
        else
            v3 = amount;
        ps->ammoclip[idx] -= v3;
    }
}

void __cdecl BG_SwitchWeaponsIfEmpty(playerState_s *ps)
{
    if (!ps->ammoclip[BG_ClipForWeapon(ps->weapon)]
        && !ps->ammo[BG_AmmoForWeapon(ps->weapon)]
            && !BG_GetWeaponDef(ps->weapon)->hasDetonator)
    {
        PM_AddEvent(ps, EV_NOAMMO);
    }
}

void __cdecl PM_Weapon_StartFiring(playerState_s *ps, int32_t delayedAction)
{
    iassert(ps->weapon != WP_NONE);

    WeaponDef* weapDef = BG_GetWeaponDef(ps->weapon); // [esp+0h] [ebp-4h]
    if (weapDef->weapType != WEAPTYPE_GRENADE)
    {
        ps->weaponDelay = weapDef->iFireDelay;
        ps->weaponTime = weapDef->iFireTime;
        if (weapDef->adsFireOnly)
            ps->weaponDelay = (int)((1.0 - ps->fWeaponPosFrac) * (1.0 / weapDef->fOOPosAnimLength[0]));
        if (weapDef->bBoltAction)
            Com_BitSetAssert(ps->weaponrechamber, ps->weapon, 16);
        if (ps->weaponstate != WEAPON_FIRING)
        {
            if (ps->fWeaponPosFrac < 1.0)
                ps->weaponRestrictKickTime = weapDef->iFireDelay + weapDef->hipGunKickReducedKickBullets * weapDef->iFireTime;
            else
                ps->weaponRestrictKickTime = weapDef->iFireDelay + weapDef->adsGunKickReducedKickBullets * weapDef->iFireTime;
        }
        goto LABEL_19;
    }
    if (delayedAction)
    {
    LABEL_19:
#ifdef KISAK_MP
        BG_AnimScriptEvent(ps, ANIM_ET_FIREWEAPON, 0, 1);
#endif
        goto LABEL_20;
    }
    if (PM_WeaponAmmoAvailable(ps))
    {
        ps->grenadeTimeLeft = weapDef->fuseTime;
        PM_StartWeaponAnim(ps, WEAP_HOLD_FIRE);
        BG_AddPredictableEventToPlayerstate(EV_PULLBACK_WEAPON, ps->weapon, ps);
    }
    ps->weaponDelay = weapDef->iHoldFireTime;
    ps->weaponTime = 0;
#ifdef KISAK_MP
    if (G_IsServerGameSystem(ps->clientNum))
        Com_Printf(CON_CHANNEL_ANIM, "end weapon (start fire)\n");
#endif
LABEL_20:
    ps->weaponstate = WEAPON_FIRING;
    PM_SetProneMovementOverride(ps);
    if (weapDef->fireType)
    {
        if (!ps->weaponShotCount)
            ps->weapFlags &= ~0x100u;
        if (++ps->weaponShotCount > 4)
            ps->weaponShotCount = 4;
    }
}

int __cdecl PM_Weapon_CheckFiringAmmo(playerState_s *ps)
{
    int v1; // eax
    bool reloadingW; // [esp+4h] [ebp-10h]
    constexpr int ammoNeeded = 1;
    WeaponDef *weapDef; // [esp+Ch] [ebp-8h]

    iassert(ps->weapon != WP_NONE);

    weapDef = BG_GetWeaponDef(ps->weapon);

    if (ammoNeeded <= PM_WeaponAmmoAvailable(ps))
        return 1;

    v1 = BG_AmmoForWeapon(ps->weapon);

    reloadingW = ammoNeeded <= ps->ammo[v1];
    if (weapDef->weapType != WEAPTYPE_GRENADE && ammoNeeded > ps->ammo[v1])
        PM_AddEvent(ps, EV_NOAMMO);

    if (reloadingW)
    {
        PM_BeginWeaponReload(ps);
    }
    else
    {
        Com_BitClearAssert(ps->weaponrechamber, ps->weapon, 16);
        PM_ContinueWeaponAnim(ps, WEAP_IDLE);
        if (weapDef->weapType != WEAPTYPE_GRENADE)
            ps->weaponTime += 500;
    }
    return 0;
}

void __cdecl PM_Weapon_SetFPSFireAnim(playerState_s *ps)
{
    if (ps->fWeaponPosFrac <= 0.75)
    {
        if (PM_WeaponClipEmpty(ps))
            PM_StartWeaponAnim(ps, WEAP_ATTACK_LASTSHOT);
        else
            PM_StartWeaponAnim(ps, WEAP_ATTACK);
    }
    else if (PM_WeaponClipEmpty(ps))
    {
        PM_StartWeaponAnim(ps, WEAP_ADS_ATTACK_LASTSHOT);
    }
    else
    {
        PM_StartWeaponAnim(ps, WEAP_ADS_ATTACK);
    }
}

void __cdecl PM_Weapon_AddFiringAimSpreadScale(playerState_s *ps)
{
    WeaponDef *weapDef; // [esp+0h] [ebp-4h]

    weapDef = BG_GetWeaponDef(ps->weapon);
    if (ps->fWeaponPosFrac != 1.0)
    {
        ps->aimSpreadScale = weapDef->fHipSpreadFireAdd * 255.0 + ps->aimSpreadScale;
        if (ps->aimSpreadScale > 255.0)
            ps->aimSpreadScale = 255.0;
    }
}

void __cdecl PM_Weapon_MeleeEnd(playerState_s *ps)
{
    iassert(ps);

    WeaponDef* weapDef = BG_GetWeaponDef(ps->weapon); // [esp+0h] [ebp-4h]
    if (weapDef->knifeModel)
    {
        ps->weaponstate = WEAPON_MELEE_END;
        ps->weaponTime = weapDef->quickRaiseTime;
        ps->weaponDelay = 0;
        PM_StartWeaponAnim(ps, WEAP_QUICK_RAISE);
        PM_SetProneMovementOverride(ps);
    }
    else
    {
        PM_Weapon_Idle(ps);
    }
}

void __cdecl PM_Weapon_MeleeFire(playerState_s *ps)
{
    iassert(ps);

    BG_GetWeaponDef(ps->weapon);
    ps->weaponstate = WEAPON_MELEE_FIRE;
    PM_AddEvent(ps, EV_FIRE_MELEE);
    PM_SetProneMovementOverride(ps);
}

void __cdecl PM_Weapon_CheckForMelee(pmove_t *pm, int32_t delayedAction)
{
    weaponstate_t weaponstate; // [esp+0h] [ebp-Ch]
    WeaponDef *weapDef; // [esp+4h] [ebp-8h]
    playerState_s *ps; // [esp+8h] [ebp-4h]

    iassert(pm);

    ps = pm->ps;
    iassert(ps);

#ifdef KISAK_UNIFIED_RUNTIME
    // The campaign allowMelee script method must gate the same predicted and
    // authoritative input decision, so a blocked melee never starts its
    // charge or attack animation on either side.
    if ((ps->pm_flags & PMF_SCRIPT_NO_MELEE) != 0)
        return;
#endif

    weapDef = BG_GetWeaponDef(ps->weapon);

#ifdef KISAK_SP
    if ((ps->weapFlags & 8) != 0 || (ps->weapFlags & 0x80) != 0) // g_friendlyfireDist & disableweapons
        return;
#endif

    if (ps->weaponstate != WEAPON_MELEE_INIT
        && ps->weaponstate != WEAPON_MELEE_FIRE
        && ps->weaponstate != WEAPON_MELEE_END
        && (ps->weaponstate < WEAPON_OFFHAND_INIT || ps->weaponstate > WEAPON_OFFHAND_END)
        && ps->weaponstate != WEAPON_NIGHTVISION_WEAR
        && ps->weaponstate != WEAPON_NIGHTVISION_REMOVE
        && weapDef->iMeleeDamage
        && !delayedAction
        && (!ps->weaponDelay
            || ps->weaponstate == WEAPON_RELOADING
            || ps->weaponstate == WEAPON_RELOAD_START
            || ps->weaponstate == WEAPON_RELOAD_END
            || ps->weaponstate == WEAPON_RELOAD_START_INTERUPT
            || ps->weaponstate == WEAPON_RELOADING_INTERUPT)
        && (pm->cmd.buttons & BUTTON_MELEE) != 0
        && (pm->oldcmd.buttons & BUTTON_MELEE) == 0
        && (ps->fWeaponPosFrac <= 0.0 || weapDef->overlayReticle == WEAPOVERLAYRETICLE_NONE))
    {
        weaponstate = ps->weaponstate;
        if (weaponstate <= WEAPON_READY || weaponstate > WEAPON_DROPPING_QUICK)
        {
            PM_MeleeChargeStart(pm);
            PM_Weapon_MeleeInit(ps);
        }
    }
}

void __cdecl PM_Weapon_MeleeInit(playerState_s *ps)
{
    bool v1; // [esp+0h] [ebp-Ch]
    WeaponDef *weapDef; // [esp+4h] [ebp-8h]

    iassert(ps);

    weapDef = BG_GetWeaponDef(ps->weapon);
    v1 = (ps->pm_flags & PMF_MELEE_CHARGE) != 0 && PM_WeaponHasChargeMelee(ps);
    if (v1)
    {
        ps->weaponTime = weapDef->meleeChargeTime;
        ps->weaponDelay = weapDef->meleeChargeDelay;
        PM_StartWeaponAnim(ps, WEAP_MELEE_CHARGE);
    }
    else
    {
        ps->weaponTime = weapDef->iMeleeTime;
        ps->weaponDelay = weapDef->iMeleeDelay;
        PM_StartWeaponAnim(ps, WEAP_MELEE_ATTACK);
    }
#ifdef KISAK_MP
    if (weapDef->knifeModel && v1)
    {
        BG_AnimScriptEvent(ps, ANIM_ET_KNIFE_MELEE_CHARGE, 0, 1);
    }
    else if (weapDef->knifeModel)
    {
        BG_AnimScriptEvent(ps, ANIM_ET_KNIFE_MELEE, 0, 1);
    }
    else
    {
        BG_AnimScriptEvent(ps, ANIM_ET_MELEEATTACK, 0, 1);
    }
#endif
    ps->weaponstate = WEAPON_MELEE_INIT;
    PM_AddEvent(ps, EV_MELEE_SWIPE);
    PM_SetProneMovementOverride(ps);
}

bool __cdecl PM_WeaponHasChargeMelee(playerState_s *ps)
{
    iassert(ps);

    WeaponDef* weapDef = BG_GetWeaponDef(ps->weapon); // [esp+4h] [ebp-4h]
    return weapDef->szXAnims[WEAP_ANIM_MELEE_CHARGE] && *weapDef->szXAnims[WEAP_ANIM_MELEE_CHARGE] && weapDef->meleeChargeTime > 0;
}

void __cdecl PM_Weapon_OffHandPrepare(playerState_s *ps)
{
    iassert(ps);
    iassert(ps->offHandIndex != WP_NONE);

    WeaponDef* WeaponDef = BG_GetWeaponDef(ps->offHandIndex); // eax
    ps->weaponstate = WEAPON_OFFHAND_PREPARE;
    ps->weaponTime = WeaponDef->iHoldFireTime;
    ps->weaponDelay = 0;
    ps->weapFlags |= 2u;
    if (BG_ThrowingBackGrenade(ps))
    {
        PM_StartWeaponAnim(ps, WEAP_ALTSWITCHTO);
    }
    else
    {
        BG_AddPredictableEventToPlayerstate(EV_PREP_OFFHAND, ps->offHandIndex, ps);
        PM_StartWeaponAnim(ps, WEAP_HOLD_FIRE);
    }
    PM_SetProneMovementOverride(ps);
}

void __cdecl PM_Weapon_OffHandHold(playerState_s *ps)
{
    iassert(ps);
    iassert(ps->offHandIndex != WP_NONE);

    ps->weaponstate = WEAPON_OFFHAND_START;
    ps->weaponTime = 0;
    ps->weaponDelay = 0;
    ps->weapFlags |= 2u;

    if (!BG_ThrowingBackGrenade(ps))
        ps->grenadeTimeLeft = BG_GetWeaponDef(ps->offHandIndex)->fuseTime;

#ifdef KISAK_MP
    if (G_IsServerGameSystem(ps->clientNum))
        Com_Printf(CON_CHANNEL_ANIM, "end weapon (offhand hold)\n");
#endif
}

void __cdecl PM_Weapon_OffHandStart(pmove_t *pm)
{
    WeaponDef *weapDef; // [esp+0h] [ebp-8h]
    playerState_s *ps; // [esp+4h] [ebp-4h]

    iassert(pm);
    ps = pm->ps;
    iassert(ps);
    iassert(ps->offHandIndex != WP_NONE);
    weapDef = BG_GetWeaponDef(ps->offHandIndex);
    if (!weapDef->holdButtonToThrow && (pm->oldcmd.buttons & (BUTTON_FRAG | BUTTON_SMOKE)) != 0 && (pm->cmd.buttons & (BUTTON_FRAG | BUTTON_SMOKE)) != 0)
    {
        ps->weaponDelay = 1;
    }
    else
    {
        ps->weaponstate = WEAPON_OFFHAND_HOLD;
        ps->weaponTime = weapDef->iFireTime;
        ps->weaponDelay = weapDef->iFireDelay;
        ps->weapFlags |= 2u;
        PM_StartWeaponAnim(ps, WEAP_ATTACK);
#ifdef KISAK_MP
        BG_AnimScriptEvent(ps, ANIM_ET_FIREWEAPON, 0, 1);
#endif
    }
}

void __cdecl PM_Weapon_OffHand(pmove_t *pm)
{
    playerState_s *ps; // [esp+4h] [ebp-4h]

    iassert(pm);

    ps = pm->ps;
    iassert(ps);
    iassert(ps->offHandIndex != WP_NONE);

    BG_GetWeaponDef(ps->offHandIndex);
    BG_AddPredictableEventToPlayerstate(EV_USE_OFFHAND, ps->offHandIndex, ps);
    if (!BG_ThrowingBackGrenade(ps))
    {
        if (BG_WeaponAmmo(ps, ps->offHandIndex))
            PM_WeaponUseAmmo(ps, ps->offHandIndex, 1);
        else
            PM_AddEvent(ps, EV_EMPTY_OFFHAND);
    }
    ps->weaponstate = WEAPON_OFFHAND;
    ps->weapFlags |= 2u;
}

void __cdecl PM_Weapon_OffHandEnd(playerState_s *ps)
{
    iassert(ps);

    if (ps->weapon)
    {
        ps->weaponTime = BG_GetWeaponDef(ps->weapon)->quickRaiseTime;
        ps->weaponDelay = 0;
        PM_StartWeaponAnim(ps, WEAP_QUICK_RAISE);
    }
    else
    {
        ps->weaponTime = 0;
        ps->weaponDelay = 1;
#ifdef KISAK_MP
        if (G_IsServerGameSystem(ps->clientNum))
            Com_Printf(CON_CHANNEL_ANIM, "end weapon (offhand end)\n");
#endif
    }
    ps->throwBackGrenadeTimeLeft = 0;
    ps->throwBackGrenadeOwner = ENTITYNUM_NONE;
    ps->weaponstate = WEAPON_OFFHAND_END;
    ps->weapFlags &= ~2u;
    ps->pm_flags &= ~PMF_PRONEMOVE_OVERRIDDEN;
}

void __cdecl PM_Weapon_CheckForOffHand(pmove_t *pm)
{
    WeaponDef *pWeapDef; // eax
    const char *v2; // eax
    uint32_t FirstAvailableOffhand; // eax
    WeaponDef *pWeapDef3; // eax
    int bitNum; // [esp+0h] [ebp-14h]
    WeaponDef *pWeapDef4; // [esp+4h] [ebp-10h]
    playerState_s *ps; // [esp+8h] [ebp-Ch]
    uint32_t offHandIndex; // [esp+Ch] [ebp-8h]
    OffhandClass offhandClass; // [esp+10h] [ebp-4h]

    ps = pm->ps;
    iassert(ps);

    if ((ps->eFlags & 0x300) == 0
        && (ps->weapFlags & 0x80) == 0
#ifdef KISAK_MP
        && (ps->weapFlags & PWF_T4_OFFHAND_DISABLED) == 0
#endif
        && (ps->pm_flags & PMF_SPRINTING) == 0
        && !PM_Weapon_IsHoldingGrenade(pm)
        && (ps->weaponstate < WEAPON_OFFHAND_INIT || ps->weaponstate >= WEAPON_OFFHAND_END)
        && ps->weaponstate != WEAPON_NIGHTVISION_WEAR
        && ps->weaponstate != WEAPON_NIGHTVISION_REMOVE)
    {
        iassert(!(ps->weapFlags & PWF_USING_OFFHAND));

        bitNum = pm->cmd.offHandIndex;

        iassert(ps);

        if (Com_BitCheckAssert(ps->weapons, bitNum, 16))
        {
            ps->offHandIndex = pm->cmd.offHandIndex;

            iassert(ps->offHandIndex == WP_NONE || BG_GetWeaponDef(ps->offHandIndex)->offhandClass != OFFHAND_CLASS_NONE);

            if (ps->offHandIndex)
            {
                if (BG_GetWeaponDef(ps->offHandIndex)->offhandClass == OFFHAND_CLASS_NONE)
                {
                    pWeapDef = BG_GetWeaponDef(ps->offHandIndex);
                    v2 = va("ps->offHandIndex = %d (%s)\n", ps->offHandIndex, pWeapDef->szInternalName);
                    MyAssertHandler(
                        ".\\bgame\\bg_weapons.cpp",
                        3486,
                        0,
                        "%s\n\t%s",
                        "ps->offHandIndex == WP_NONE || BG_GetWeaponDef( ps->offHandIndex )->offhandClass != OFFHAND_CLASS_NONE",
                        v2);
                }
            }
        }
        if ((pm->cmd.buttons & BUTTON_FRAG) != 0)
        {
            offhandClass = OFFHAND_CLASS_FRAG_GRENADE;
            FirstAvailableOffhand = BG_GetFirstAvailableOffhand(ps, 1);
        }
        else
        {
            if ((pm->cmd.buttons & BUTTON_SMOKE) == 0)
                return;
            if (ps->offhandSecondary)
            {
                iassert(ps->offhandSecondary == PLAYER_OFFHAND_SECONDARY_FLASH);

                offhandClass = OFFHAND_CLASS_FLASH_GRENADE;
                FirstAvailableOffhand = BG_GetFirstAvailableOffhand(ps, 3);
            }
            else
            {
                offhandClass = OFFHAND_CLASS_SMOKE_GRENADE;
                FirstAvailableOffhand = BG_GetFirstAvailableOffhand(ps, 2);
            }
        }
        offHandIndex = FirstAvailableOffhand;

        iassert(offHandIndex == WP_NONE || BG_GetWeaponDef(offHandIndex)->offhandClass != OFFHAND_CLASS_NONE);

        if (offHandIndex)
        {
            BG_AddPredictableEventToPlayerstate(EV_SWITCH_OFFHAND, offHandIndex, ps);
            ps->offHandIndex = offHandIndex;
            pWeapDef3 = BG_GetWeaponDef(ps->offHandIndex);
            pWeapDef4 = pWeapDef3;
            if (pWeapDef3->weapType != WEAPTYPE_GRENADE)
                Com_Error(ERR_DROP, "[%s] Only grenades are currently supported for off hand use\n", pWeapDef3->szInternalName);
            if (pWeapDef4->offhandClass == OFFHAND_CLASS_NONE)
                Com_Error(ERR_DROP, "[%s] No offhand class set\n", pWeapDef4->szInternalName);
            if (ps->cursorHintEntIndex == ENTITYNUM_NONE && (!ps->weapon || ps->weaponstate == WEAPON_OFFHAND_END))
                PM_Weapon_OffHandPrepare(ps);
            else
                PM_Weapon_OffHandInit(ps);
        }
        else
        {
            PM_SendEmtpyOffhandEvent(ps, offhandClass);
        }
    }
}

void __cdecl PM_Weapon_OffHandInit(playerState_s *ps)
{
    iassert(ps);
    iassert(ps->offHandIndex != WP_NONE);

    ps->weaponstate = WEAPON_OFFHAND_INIT;
    ps->weaponDelay = 0;
    ps->weapFlags &= ~2u;
    ps->throwBackGrenadeOwner = ENTITYNUM_NONE;

    PM_ExitAimDownSight(ps);

    if (ps->weapon)
    {
        ps->weaponTime = BG_GetWeaponDef(ps->weapon)->quickDropTime;
        PM_StartWeaponAnim(ps, WEAP_QUICK_DROP);
    }
    else
    {
        ps->weaponTime = 100;
    }
}

void __cdecl PM_SendEmtpyOffhandEvent(playerState_s *ps, OffhandClass offhandClass)
{
    iassert(ps);

    PM_AddEvent(ps, EV_EMPTY_OFFHAND);
    
    if (BG_GetFirstEquippedOffhand(ps, offhandClass))
    {
        if (offhandClass == OFFHAND_CLASS_FRAG_GRENADE)
            PM_AddEvent(ps, EV_NO_FRAG_GRENADE_HINT);
        else
            PM_AddEvent(ps, EV_NO_SPECIAL_GRENADE_HINT);
    }
}

bool __cdecl PM_Weapon_IsHoldingGrenade(pmove_t *pm)
{
    iassert(pm);

    playerState_s* ps = pm->ps; // [esp+0h] [ebp-8h]

    if (!pm->ps->weapon)
        return 0;

    WeaponDef* weapDef = BG_GetWeaponDef(ps->weapon); // [esp+4h] [ebp-4h]
    iassert(weapDef);

    if (weapDef->weapType != WEAPTYPE_GRENADE)
        return 0;

    return !weapDef->holdButtonToThrow && (pm->cmd.buttons & PM_GetWeaponFireButton(ps->weapon)) != 0;
}

char __cdecl PM_UpdateGrenadeThrow(playerState_s *ps, pml_t *pml)
{
    int weapIndex = 0; // [esp+4h] [ebp-8h]

    if ((ps->weapFlags & 2) != 0)
    {
        weapIndex = ps->offHandIndex;
        iassert(weapIndex != WP_NONE);
    }
    else
    {
        weapIndex = ps->weapon;
        if (!weapIndex)
            return 0;
    }

    WeaponDef* weapDef = BG_GetWeaponDef(weapIndex); // [esp+8h] [ebp-4h]
    if (weapDef->weapType != WEAPTYPE_GRENADE)
        return 0;

    if (ps->grenadeTimeLeft <= 0)
        return 0;

    if (weapDef->bCookOffHold)
        ps->grenadeTimeLeft -= pml->msec;

    if (ps->grenadeTimeLeft > 0)
        return 0;

    ps->grenadeTimeLeft = -1;
    BG_AddPredictableEventToPlayerstate(EV_GRENADE_SUICIDE, ps->offHandIndex, ps);

    if (!BG_ThrowingBackGrenade(ps))
        PM_WeaponUseAmmo(ps, weapIndex, 1);

    return 1;
}

char __cdecl PM_Weapon_CheckGrenadeHold(pmove_t *pm, int32_t delayedAction)
{
    iassert(pm);

    if (!delayedAction)
        return 0;

    playerState_s* ps = pm->ps; // [esp+0h] [ebp-4h]
    iassert(ps->weapon != WP_NONE);

    if (!PM_Weapon_IsHoldingGrenade(pm))
        return 0;

    ps->weaponDelay = 1;

    return 1;
}

void __cdecl PM_Weapon_CheckForDetonation(pmove_t *pm)
{
    iassert(pm);

    playerState_s* ps = pm->ps; // [esp+0h] [ebp-8h]
    if (pm->ps->weapon)
    {
        WeaponDef* weapDef = BG_GetWeaponDef(ps->weapon); // [esp+4h] [ebp-4h]
        iassert(weapDef);
        if (weapDef->weapType == WEAPTYPE_GRENADE
            && weapDef->hasDetonator
            && ps->weaponstate != WEAPON_DETONATING
            && ps->weaponstate != WEAPON_RELOADING
            && ps->weaponstate != WEAPON_RELOAD_START
            && ps->weaponstate != WEAPON_RELOAD_END
            && ps->weaponstate != WEAPON_RELOAD_START_INTERUPT
            && ps->weaponstate != WEAPON_RELOADING_INTERUPT
            && ps->weaponstate != WEAPON_FIRING
            && ps->weaponstate != WEAPON_RECHAMBERING
            && ps->weaponstate != WEAPON_MELEE_INIT
            && ps->weaponstate != WEAPON_MELEE_FIRE
            && ps->weaponstate != WEAPON_MELEE_END
            && ps->weaponstate != WEAPON_MELEE_INIT
            && ps->weaponstate != WEAPON_MELEE_FIRE
            && ps->weaponstate != WEAPON_MELEE_END
            && ps->weaponstate != WEAPON_RAISING
            && ps->weaponstate != WEAPON_RAISING_ALTSWITCH
            && ps->weaponstate != WEAPON_DROPPING
            && ps->weaponstate != WEAPON_DROPPING_QUICK
            && (ps->weaponstate < WEAPON_OFFHAND_INIT || ps->weaponstate > WEAPON_OFFHAND_END)
            && ps->weaponstate != WEAPON_NIGHTVISION_WEAR
            && ps->weaponstate != WEAPON_NIGHTVISION_REMOVE
            && (pm->cmd.buttons & BUTTON_ATTACK) != 0)
        {
            ps->weaponstate = WEAPON_DETONATING;
            ps->weaponTime = weapDef->iDetonateTime;
            ps->weaponDelay = weapDef->iDetonateDelay;
            PM_StartWeaponAnim(ps, WEAP_DETONATE);
        }
    }
}

void __cdecl PM_Weapon_CheckForGrenadeThrowCancel(pmove_t *pm)
{
    iassert(pm);

    playerState_s* ps = pm->ps; // [esp+0h] [ebp-8h]
    if (pm->ps->weaponstate == WEAPON_OFFHAND_PREPARE)
    {
        WeaponDef* weapDef = BG_GetWeaponDef(ps->offHandIndex); // [esp+4h] [ebp-4h]
        iassert(weapDef);

        if (weapDef->holdButtonToThrow)
        {
            if ((pm->cmd.buttons & (BUTTON_FRAG | BUTTON_SMOKE)) == 0)
                PM_Weapon_OffHandEnd(ps);
        }
    }
    else if (ps->weapon)
    {
        WeaponDef* weapDefa = BG_GetWeaponDef(ps->weapon); // [esp+4h] [ebp-4h]
        iassert(weapDefa);

        if (weapDefa->weapType == WEAPTYPE_GRENADE
            && ps->weaponstate == WEAPON_FIRING
            && weapDefa->holdButtonToThrow
            && (pm->cmd.buttons & BUTTON_ATTACK) == 0)
        {
            PM_Weapon_Idle(ps);
            PM_StartWeaponAnim(ps, WEAP_FORCE_IDLE);
        }
    }
}

void __cdecl PM_Detonate(playerState_s *ps, int32_t delayedAction)
{
    iassert(ps);

    if (delayedAction && ps->weapon)
        PM_AddEvent(ps, EV_DETONATE);
    else
        PM_Weapon_Idle(ps);
}

void __cdecl PM_Weapon_CheckForNightVision(pmove_t *pm)
{
    playerState_s *ps; // [esp+8h] [ebp-8h]

    iassert(pm);

    ps = pm->ps;
    iassert(ps);

    BG_GetWeaponDef(ps->weapon);
    if ((pm->oldcmd.buttons & BUTTON_NIGHTVISION) == 0 && (pm->cmd.buttons & BUTTON_NIGHTVISION) != 0)
    {
#ifdef KISAK_SP
		WeaponDef *weapDef = BG_GetWeaponDef(ps->weapon);

		if (ps->weaponstate == WEAPON_NIGHTVISION_WEAR || ps->weaponstate == WEAPON_NIGHTVISION_REMOVE)
			return;
#endif
        if ((ps->weapFlags & 0x40) != 0)
        {
            ps->weapFlags &= ~0x40u;
			
#ifdef KISAK_SP
			if (weapDef->nightVisionRemoveTime > 0)
			{
				ps->weaponstate = WEAPON_NIGHTVISION_REMOVE;   // 0x1A
				ps->weaponTime  = weapDef->nightVisionRemoveTime;
				PM_StartWeaponAnim(ps, WEAP_NIGHTVISION_REMOVE);                    // NVG_up
			}
#endif
			
            PM_AddEvent(ps, EV_NIGHTVISION_REMOVE);
        }
        else
        {
            ps->weapFlags |= 0x40u;
			
#ifdef KISAK_SP
			if (weapDef->nightVisionWearTime > 0)
			{
				ps->weaponstate = WEAPON_NIGHTVISION_WEAR;     // 0x19
				ps->weaponTime  = weapDef->nightVisionWearTime;
				PM_StartWeaponAnim(ps, WEAP_NIGHTVISION_WEAR);                    // NVG_down
			}
#endif
			
            PM_AddEvent(ps, EV_NIGHTVISION_WEAR);
        }
    }
}

void __cdecl PM_Weapon_FinishNightVisionWear(playerState_s *ps)
{
    iassert(ps);
    iassert(ps->weaponstate == WEAPON_NIGHTVISION_WEAR);

    if (!ps->weaponTime)
    {
        ps->weaponstate = WEAPON_READY;
        PM_StartWeaponAnim(ps, WEAP_IDLE);
    }
}

void __cdecl PM_Weapon_FinishNightVisionRemove(playerState_s *ps)
{
    iassert(ps);
    iassert(ps->weaponstate == WEAPON_NIGHTVISION_REMOVE);

    if (!ps->weaponTime)
    {
        ps->weaponstate = WEAPON_READY;
        PM_StartWeaponAnim(ps, WEAP_IDLE);
    }
}

void __cdecl Sprint_State_Loop(playerState_s *ps)
{
    iassert(ps);

    ps->weaponstate = WEAPON_SPRINT_LOOP;
    ps->weaponTime = 0;
    ps->weaponDelay = 0;
    PM_StartWeaponAnim(ps, WEAP_SPRINT_LOOP);
}

void __cdecl PM_Weapon_CheckForSprint(pmove_t *pm)
{
    playerState_s *ps; // [esp+0h] [ebp-4h]

    iassert(pm);
    ps = pm->ps;
    iassert(ps);

    if (pm->cmd.weapon
        && ps->weaponstate != WEAPON_FIRING
        && ps->weaponstate != WEAPON_RECHAMBERING
        && ps->weaponstate != WEAPON_MELEE_INIT
        && ps->weaponstate != WEAPON_MELEE_FIRE
        && ps->weaponstate != WEAPON_MELEE_END
        && ps->weaponstate != WEAPON_MELEE_INIT
        && ps->weaponstate != WEAPON_MELEE_FIRE
        && ps->weaponstate != WEAPON_MELEE_END
        && ps->weaponstate != WEAPON_RAISING
        && ps->weaponstate != WEAPON_RAISING_ALTSWITCH
        && ps->weaponstate != WEAPON_DROPPING
        && ps->weaponstate != WEAPON_DROPPING_QUICK
        && (ps->weaponstate < WEAPON_OFFHAND_INIT || ps->weaponstate > WEAPON_OFFHAND_END)
        && ps->weaponstate != WEAPON_NIGHTVISION_WEAR
        && ps->weaponstate != WEAPON_NIGHTVISION_REMOVE)
    {
        if ((ps->pm_flags & PMF_SPRINTING) != 0
            && (ps->weaponstate < WEAPON_SPRINT_RAISE || ps->weaponstate > WEAPON_SPRINT_DROP))
        {
            Sprint_State_Raise(ps);
        }
        else if ((ps->pm_flags & PMF_SPRINTING) == 0
            && (ps->weaponstate == WEAPON_SPRINT_RAISE || ps->weaponstate == WEAPON_SPRINT_LOOP))
        {
            Sprint_State_Drop(ps);
        }
    }
}

void __cdecl Sprint_State_Raise(playerState_s *ps)
{
    WeaponDef *WeaponDef; // eax

    iassert(ps);

    WeaponDef = BG_GetWeaponDef(ps->weapon);
    ps->weaponstate = WEAPON_SPRINT_RAISE;
    ps->weaponTime = WeaponDef->sprintInTime;
    ps->weaponDelay = 0;
    PM_StartWeaponAnim(ps, WEAP_SPRINT_IN);
}

void __cdecl Sprint_State_Drop(playerState_s *ps)
{
    WeaponDef *WeaponDef; // eax

    iassert(ps);

    WeaponDef = BG_GetWeaponDef(ps->weapon);
    ps->weaponstate = WEAPON_SPRINT_DROP;
    ps->weaponTime = WeaponDef->sprintOutTime;
    ps->weaponDelay = 0;
    PM_StartWeaponAnim(ps, WEAP_SPRINT_OUT);
}

void __cdecl PM_ResetWeaponState(playerState_s *ps)
{
    PM_Weapon_Idle(ps);
}

void __cdecl BG_WeaponFireRecoil(const playerState_s *ps, float *vGunSpeed, float *kickAVel)
{
    float fReducePercent; // [esp+40h] [ebp-18h]
    float fYawKick; // [esp+44h] [ebp-14h]
    float fPitchKick; // [esp+48h] [ebp-10h]
    int weapIndex; // [esp+4Ch] [ebp-Ch]
    float fPosLerp; // [esp+50h] [ebp-8h]
    WeaponDef *weapDef; // [esp+54h] [ebp-4h]

    weapIndex = BG_GetViewmodelWeaponIndex(ps);
    weapDef = BG_GetWeaponDef(weapIndex);
    fPosLerp = ps->fWeaponPosFrac;

    fReducePercent = 1.0;
    if (ps->weaponRestrictKickTime > 0)
    {
        if (fPosLerp == 1.0)
            fReducePercent = weapDef->adsGunKickReducedKickPercent * 0.01f;
        else
            fReducePercent = weapDef->hipGunKickReducedKickPercent * 0.01f;
    }

    if (fPosLerp == 1.0)
    {
        fPitchKick = random() * (weapDef->fAdsViewKickPitchMax - weapDef->fAdsViewKickPitchMin) + weapDef->fAdsViewKickPitchMin;
        fYawKick = random() * (weapDef->fAdsViewKickYawMax - weapDef->fAdsViewKickYawMin) + weapDef->fAdsViewKickYawMin;
    }
    else
    {
        fPitchKick = random() * (weapDef->fHipViewKickPitchMax - weapDef->fHipViewKickPitchMin) + weapDef->fHipViewKickPitchMin;
        fYawKick = random() * (weapDef->fHipViewKickYawMax - weapDef->fHipViewKickYawMin) + weapDef->fHipViewKickYawMin;
    }

    fPitchKick *= fReducePercent;
    fYawKick *= fReducePercent;

    kickAVel[0] = -fPitchKick;
    kickAVel[1] = fYawKick;
    kickAVel[2] = kickAVel[1] * -0.5;

    if (fPosLerp <= 0.0)
    {
        fPitchKick = random() * (weapDef->fHipGunKickPitchMax - weapDef->fHipGunKickPitchMin) + weapDef->fHipGunKickPitchMin;
        fYawKick = random() * (weapDef->fHipGunKickYawMax - weapDef->fHipGunKickYawMin) + weapDef->fHipGunKickYawMin;
    }
    else
    {
        fPitchKick = random() * (weapDef->fAdsGunKickPitchMax - weapDef->fAdsGunKickPitchMin) + weapDef->fAdsGunKickPitchMin;
        fYawKick = random() * (weapDef->fAdsGunKickYawMax - weapDef->fAdsGunKickYawMin) + weapDef->fAdsGunKickYawMin;
    }

    fPitchKick *= fReducePercent;
    fYawKick *= fReducePercent;
    vGunSpeed[0] += fPitchKick;
    vGunSpeed[1] += fYawKick;
}

float __cdecl BG_GetBobCycle(const playerState_s *ps)
{
    return ((float)(uint8_t)ps->bobCycle / 255.0 * M_PI 
        + (float)(uint8_t)ps->bobCycle / 255.0 * M_PI + (2.0 * M_PI));
}

float __cdecl BG_GetVerticalBobFactor(const playerState_s *ps, float cycle, float speed, float maxAmp)
{
    float amplitude; // [esp+18h] [ebp-4h]

    if (ps->viewHeightTarget == 11)
    {
        amplitude = speed * bg_bobAmplitudeProne->current.vector[1];
    }
    else if (ps->viewHeightTarget == 40)
    {
        amplitude = speed * bg_bobAmplitudeDucked->current.vector[1];
    }
    else
    {
        if ((ps->pm_flags & PMF_SPRINTING) != 0)
            amplitude = speed * bg_bobAmplitudeSprinting->current.vector[1];
        else
            amplitude = speed * bg_bobAmplitudeStanding->current.vector[1];
    }
    if (maxAmp < amplitude)
        amplitude = maxAmp;

    return ((sinf(cycle * 4.0f + M_PI_HALF) * 0.2f + sinf(cycle + cycle)) * 0.75f * amplitude);
}

float __cdecl BG_GetHorizontalBobFactor(const playerState_s *ps, float cycle, float speed, float maxAmp)
{
    float amplitude; // [esp+8h] [ebp-4h]

    if (ps->viewHeightTarget == 11)
    {
        amplitude = speed * bg_bobAmplitudeProne->current.value;
    }
    else if (ps->viewHeightTarget == 40)
    {
        amplitude = speed * bg_bobAmplitudeDucked->current.value;
    }
    else
    {
        if ((ps->pm_flags & PMF_SPRINTING) != 0)
            amplitude = speed * bg_bobAmplitudeSprinting->current.value;
        else
            amplitude = speed * bg_bobAmplitudeStanding->current.value;
    }

    if (maxAmp < amplitude)
        amplitude = maxAmp;

    return (sinf(cycle) * amplitude);
}

void __cdecl BG_CalculateWeaponAngles(weaponState_t *ws, float *angles)
{
    float fLean; // [esp+10h] [ebp-8h]
    const playerState_s *ps; // [esp+14h] [ebp-4h]

    ps = ws->ps;
    *angles = 0.0;
    angles[1] = 0.0;
    angles[2] = 0.0;
    if (ps->leanf != 0.0)
    {
        fLean = GetLeanFraction(ps->leanf);
        angles[2] = angles[2] - (fLean + fLean);
    }
    BG_CalculateWeaponPosition_BaseAngles(ws, angles);
    BG_CalculateWeaponPosition_IdleAngles(ws, angles);
    BG_CalculateWeaponPosition_BobOffset(ws, angles);
    BG_CalculateWeaponPosition_DamageKick(ws, angles);
    BG_CalculateWeaponPosition_GunRecoil(ws, angles);
    *angles = AngleDelta(*angles, ws->swayAngles[0]);
    angles[1] = AngleDelta(angles[1], ws->swayAngles[1]);
}

void __cdecl BG_CalculateWeaponPosition_BaseAngles(weaponState_t *ws, float *angles)
{
    int weapIndex; // [esp+0h] [ebp-Ch]
    const playerState_s *ps; // [esp+4h] [ebp-8h]
    WeaponDef *weapDef; // [esp+8h] [ebp-4h]

    ps = ws->ps;
    weapIndex = BG_GetViewmodelWeaponIndex(ws->ps);
    weapDef = BG_GetWeaponDef(weapIndex);
    if (BG_IsAimDownSightWeapon(weapIndex))
        *angles = ps->fWeaponPosFrac * weapDef->fAdsAimPitch + *angles;
    BG_CalculateWeaponPosition_BasePosition_angles(ws, angles);
}

void __cdecl BG_CalculateWeaponPosition_BasePosition_angles(weaponState_t *ws, float *angles)
{
    double v2; // st7
    float scale; // [esp+Ch] [ebp-38h]
    float v4; // [esp+10h] [ebp-34h]
    float v5; // [esp+14h] [ebp-30h]
    float v6; // [esp+18h] [ebp-2Ch]
    float fMinSpeed; // [esp+1Ch] [ebp-28h]
    float fFrac; // [esp+20h] [ebp-24h]
    float fDeltaa; // [esp+24h] [ebp-20h]
    float fDelta; // [esp+24h] [ebp-20h]
    float fDeltab; // [esp+24h] [ebp-20h]
    int weapIndex; // [esp+28h] [ebp-1Ch]
    int i; // [esp+2Ch] [ebp-18h]
    const playerState_s *ps; // [esp+30h] [ebp-14h]
    WeaponDef *weapDef; // [esp+34h] [ebp-10h]
    float vTargetAng[3]; // [esp+38h] [ebp-Ch] BYREF

    ps = ws->ps;
    weapIndex = BG_GetViewmodelWeaponIndex(ws->ps);
    weapDef = BG_GetWeaponDef(weapIndex);
    if ((ps->eFlags & 8) != 0)
    {
        fMinSpeed = weapDef->fProneRotMinSpeed;
    }
    else if ((ps->eFlags & 4) != 0)
    {
        fMinSpeed = weapDef->fDuckedRotMinSpeed;
    }
    else
    {
        fMinSpeed = weapDef->fStandRotMinSpeed;
    }
    if (fMinSpeed >= (double)ws->xyspeed || ps->weaponstate == WEAPON_RELOADING)
    {
        vTargetAng[0] = 0.0;
        vTargetAng[1] = 0.0;
        vTargetAng[2] = 0.0;
    }
    else
    {
        fFrac = (ws->xyspeed - fMinSpeed) / ((double)ps->speed - fMinSpeed);
        v5 = 0.0 - fFrac;
        if (v5 < 0.0)
            v6 = (ws->xyspeed - fMinSpeed) / ((double)ps->speed - fMinSpeed);
        else
            v6 = 0.0;
        v4 = v6 - 1.0;
        if (v4 < 0.0)
            scale = v6;
        else
            scale = 1.0;
        if ((ps->eFlags & 8) != 0)
        {
            Vec3Scale(weapDef->vProneRot, scale, vTargetAng);
        }
        else if ((ps->eFlags & 4) != 0)
        {
            Vec3Scale(weapDef->vDuckedRot, scale, vTargetAng);
        }
        else
        {
            Vec3Scale(weapDef->vStandRot, scale, vTargetAng);
        }
    }
    if (ps->fWeaponPosFrac != 0.0)
    {
        fDeltaa = 1.0 - ps->fWeaponPosFrac;
        Vec3Scale(vTargetAng, fDeltaa, vTargetAng);
    }
    for (i = 0; i < 3; ++i)
    {
        if (vTargetAng[i] != ws->vLastMoveAng[i])
        {
            if (ps->viewHeightCurrent == 11.0)
                v2 = (vTargetAng[i] - ws->vLastMoveAng[i]) * ws->frametime * weapDef->fPosProneRotRate;
            else
                v2 = (vTargetAng[i] - ws->vLastMoveAng[i]) * ws->frametime * weapDef->fPosRotRate;
            fDelta = v2;
            if (vTargetAng[i] <= (double)ws->vLastMoveAng[i])
            {
                if (fDelta > ws->frametime * -0.1000000014901161)
                    fDelta = ws->frametime * -0.1000000014901161;
                ws->vLastMoveAng[i] = ws->vLastMoveAng[i] + fDelta;
                if (vTargetAng[i] > (double)ws->vLastMoveAng[i])
                    ws->vLastMoveAng[i] = vTargetAng[i];
            }
            else
            {
                if (fDelta < ws->frametime * 0.1000000014901161)
                    fDelta = ws->frametime * 0.1000000014901161;
                ws->vLastMoveAng[i] = ws->vLastMoveAng[i] + fDelta;
                if (vTargetAng[i] < (double)ws->vLastMoveAng[i])
                    ws->vLastMoveAng[i] = vTargetAng[i];
            }
        }
    }
    if (ps->fWeaponPosFrac == 0.0)
    {
        Vec3Add(angles, ws->vLastMoveAng, angles);
    }
    else if (ps->fWeaponPosFrac < 0.5)
    {
        fDeltab = 1.0 - (ps->fWeaponPosFrac + ps->fWeaponPosFrac);
        Vec3Mad(angles, fDeltab, ws->vLastMoveAng, angles);
    }
}

void __cdecl BG_CalculateWeaponPosition_IdleAngles(weaponState_t *ws, float *angles)
{
    float v2; // [esp+4h] [ebp-38h]
    float v3; // [esp+8h] [ebp-34h]
    float v4; // [esp+Ch] [ebp-30h]
    float v5; // [esp+10h] [ebp-2Ch]
    float v6; // [esp+14h] [ebp-28h]
    float v7; // [esp+18h] [ebp-24h]
    float fTargScale; // [esp+1Ch] [ebp-20h]
    float fTargScalea; // [esp+1Ch] [ebp-20h]
    float fTargFactor; // [esp+24h] [ebp-18h]
    float fFactorSpeed; // [esp+28h] [ebp-14h]
    float idleSpeed; // [esp+2Ch] [ebp-10h]
    int weapIndex; // [esp+30h] [ebp-Ch]
    WeaponDef *weapDef; // [esp+34h] [ebp-8h]
    const playerState_s *ps; // [esp+38h] [ebp-4h]

    fFactorSpeed = 0.5;
    ps = ws->ps;
    weapIndex = BG_GetViewmodelWeaponIndex(ws->ps);
    weapDef = BG_GetWeaponDef(weapIndex);
    if (BG_IsAimDownSightWeapon(weapIndex))
    {
        fTargScale = (weapDef->fAdsIdleAmount - weapDef->fHipIdleAmount) * ps->fWeaponPosFrac + weapDef->fHipIdleAmount;
        idleSpeed = (weapDef->adsIdleSpeed - weapDef->hipIdleSpeed) * ps->fWeaponPosFrac + weapDef->hipIdleSpeed;
    }
    else if (weapDef->fHipIdleAmount == 0.0)
    {
        fTargScale = 80.0;
        idleSpeed = 1.0;
    }
    else
    {
        fTargScale = weapDef->fHipIdleAmount;
        idleSpeed = weapDef->hipIdleSpeed;
    }
    if ((ps->eFlags & 8) != 0)
    {
        fTargFactor = weapDef->fIdleProneFactor;
    }
    else if ((ps->eFlags & 4) != 0)
    {
        fTargFactor = weapDef->fIdleCrouchFactor;
    }
    else
    {
        fTargFactor = 1.0;
    }
    if ((weapDef->overlayReticle == WEAPOVERLAYRETICLE_NONE || ps->fWeaponPosFrac == 0.0)
        && ws->fLastIdleFactor != fTargFactor)
    {
        if (ws->fLastIdleFactor >= (double)fTargFactor)
        {
            ws->fLastIdleFactor = ws->fLastIdleFactor - ws->frametime * fFactorSpeed;
            if (fTargFactor > (double)ws->fLastIdleFactor)
                ws->fLastIdleFactor = fTargFactor;
        }
        else
        {
            ws->fLastIdleFactor = ws->frametime * fFactorSpeed + ws->fLastIdleFactor;
            if (fTargFactor < (double)ws->fLastIdleFactor)
                ws->fLastIdleFactor = fTargFactor;
        }
    }
    fTargScalea = fTargScale * ws->fLastIdleFactor;
    if (weapDef->overlayReticle)
        fTargScalea = (1.0 - ps->fWeaponPosFrac) * fTargScalea;
    *ws->weapIdleTime += (int)(ws->frametime * 1000.0 * idleSpeed);
    v7 = (double)*ws->weapIdleTime * 0.0005000000237487257;
    v4 = sin(v7);
    angles[2] = fTargScalea * v4 * 0.009999999776482582 + angles[2];
    v6 = (double)*ws->weapIdleTime * 0.000699999975040555;
    v3 = sin(v6);
    angles[1] = fTargScalea * v3 * 0.009999999776482582 + angles[1];
    v5 = (double)*ws->weapIdleTime * EQUAL_EPSILON;
    v2 = sin(v5);
    *angles = fTargScalea * v2 * 0.009999999776482582 + *angles;
}

void __cdecl BG_CalculateWeaponPosition_BobOffset(weaponState_t *ws, float *angles)
{
    float scale; // [esp+Ch] [ebp-3Ch]
    float v3; // [esp+10h] [ebp-38h]
    float v4; // [esp+14h] [ebp-34h]
    float HorizontalBobFactor; // [esp+1Ch] [ebp-2Ch]
    float vAngOfs[3]; // [esp+20h] [ebp-28h] BYREF
    float fBobCycle; // [esp+2Ch] [ebp-1Ch]
    float cycle; // [esp+30h] [ebp-18h]
    float speed; // [esp+34h] [ebp-14h]
    int weapIndex; // [esp+38h] [ebp-10h]
    float fPositionLerp; // [esp+3Ch] [ebp-Ch]
    const playerState_s *ps; // [esp+40h] [ebp-8h]
    WeaponDef *weapDef; // [esp+44h] [ebp-4h]

    ps = ws->ps;
    weapIndex = BG_GetViewmodelWeaponIndex(ps);
    weapDef = BG_GetWeaponDef(weapIndex);
    fBobCycle = (double)(uint8_t)ps->bobCycle / 255.0 * M_PI
        + (double)(uint8_t)ps->bobCycle / 255.0 * M_PI
        + 6.283185482025146;
    cycle = fBobCycle + 0.7853981852531433 + 6.283185482025146;
    speed = ws->xyspeed * 0.1599999964237213;
    vAngOfs[0] = BG_GetVerticalBobFactor(ps, cycle, speed, 10.0) * -1.0;
    vAngOfs[1] = BG_GetHorizontalBobFactor(ps, cycle, speed, 10.0) * -1.0;
    cycle = cycle - 0.4712389409542084;
    speed = speed * 1.5;
    HorizontalBobFactor = BG_GetHorizontalBobFactor(ps, cycle, speed, 10.0);
    v4 = 0.0 - HorizontalBobFactor;
    if (v4 < 0.0)
        v3 = 0.0;
    else
        v3 = HorizontalBobFactor;
    vAngOfs[2] = v3;
    fPositionLerp = ps->fWeaponPosFrac;
    if (fPositionLerp != 0.0)
    {
        speed = 1.0 - (1.0 - weapDef->fAdsBobFactor) * fPositionLerp;
        vAngOfs[0] = vAngOfs[0] * speed;
        vAngOfs[1] = vAngOfs[1] * speed;
        vAngOfs[2] = vAngOfs[2] * speed;
    }
    if (weapDef->overlayReticle)
    {
        scale = 1.0 - fPositionLerp;
        Vec3Scale(vAngOfs, scale, vAngOfs);
    }
    Vec3Add(angles, vAngOfs, angles);
}

void __cdecl BG_CalculateWeaponPosition_DamageKick(weaponState_t *ws, float *angles)
{
    float fFrac; // [esp+4h] [ebp-24h]
    float fReturnTime; // [esp+Ch] [ebp-1Ch]
    float fDeflectTime; // [esp+10h] [ebp-18h]
    float fRatio; // [esp+14h] [ebp-14h]
    float fRatiob; // [esp+14h] [ebp-14h]
    float fRatioc; // [esp+14h] [ebp-14h]
    float fRatiod; // [esp+14h] [ebp-14h]
    float fRatioa; // [esp+14h] [ebp-14h]
    float fRatioe; // [esp+14h] [ebp-14h]
    float fRatiof; // [esp+14h] [ebp-14h]
    int weapIndex; // [esp+18h] [ebp-10h]
    float fFactor; // [esp+1Ch] [ebp-Ch]
    const playerState_s *ps; // [esp+20h] [ebp-8h]
    WeaponDef *weapDef; // [esp+24h] [ebp-4h]

    if (ws->damageTime)
    {
        ps = ws->ps;
        weapIndex = BG_GetViewmodelWeaponIndex(ws->ps);
        weapDef = BG_GetWeaponDef(weapIndex);
        fFactor = ps->fWeaponPosFrac * 0.5 + 0.5;
        fDeflectTime = fFactor * 100.0;
        fReturnTime = fFactor * 400.0;
        if (ps->fWeaponPosFrac != 0.0 && weapDef->overlayReticle)
            fFactor = (1.0 - ps->fWeaponPosFrac * 0.75) * fFactor;
        fRatio = (float)(ws->time - ws->damageTime);
        if (fDeflectTime <= (double)fRatio)
        {
            fRatioa = 1.0 - (fRatio - fDeflectTime) / fReturnTime;
            if (fRatioa > 0.0)
            {
                fFrac = 1.0 - fRatioa;
                fRatioe = 1.0 - GetLeanFraction(fFrac);
                fRatiof = fRatioe * fFactor;
                *angles = fRatiof * ws->v_dmg_pitch * 0.5 + *angles;
                angles[1] = angles[1] - fRatiof * ws->v_dmg_roll;
                angles[2] = fRatiof * ws->v_dmg_roll * 0.5 + angles[2];
            }
        }
        else
        {
            fRatiob = fRatio / fDeflectTime;
            fRatioc = GetLeanFraction(fRatiob);
            fRatiod = fRatioc * fFactor;
            *angles = fRatiod * ws->v_dmg_pitch * 0.5 + *angles;
            angles[1] = angles[1] - fRatiod * ws->v_dmg_roll;
            angles[2] = fRatiod * ws->v_dmg_roll * 0.5 + angles[2];
        }
    }
}

void __cdecl BG_CalculateWeaponPosition_GunRecoil(weaponState_t *ws, float *angles)
{
    int v2; // eax
    float fTimeStep; // [esp+18h] [ebp-2Ch]
    float fGunKickAccel; // [esp+1Ch] [ebp-28h]
    float fGunKickSpeedDecay; // [esp+20h] [ebp-24h]
    float fGunKickStaticDecay; // [esp+24h] [ebp-20h]
    float fTotalTime; // [esp+28h] [ebp-1Ch]
    float fGunKickSpeedMax; // [esp+2Ch] [ebp-18h]
    int bCanStop; // [esp+30h] [ebp-14h]
    int weapIndex; // [esp+34h] [ebp-10h]
    float fPosLerp; // [esp+38h] [ebp-Ch]
    const playerState_s *ps; // [esp+3Ch] [ebp-8h]
    WeaponDef *weapDef; // [esp+40h] [ebp-4h]

    ps = ws->ps;
    weapIndex = BG_GetViewmodelWeaponIndex(ws->ps);
    weapDef = BG_GetWeaponDef(weapIndex);
    if (BG_IsAimDownSightWeapon(weapIndex))
    {
        fPosLerp = ps->fWeaponPosFrac;
        fGunKickAccel = (weapDef->fAdsGunKickAccel - weapDef->fHipGunKickAccel) * fPosLerp + weapDef->fHipGunKickAccel;
        fGunKickSpeedMax = (weapDef->fAdsGunKickSpeedMax - weapDef->fHipGunKickSpeedMax) * fPosLerp
            + weapDef->fHipGunKickSpeedMax;
        fGunKickSpeedDecay = (weapDef->fAdsGunKickSpeedDecay - weapDef->fHipGunKickSpeedDecay) * fPosLerp
            + weapDef->fHipGunKickSpeedDecay;
        fGunKickStaticDecay = (weapDef->fAdsGunKickStaticDecay - weapDef->fHipGunKickStaticDecay) * fPosLerp
            + weapDef->fHipGunKickStaticDecay;
        fTotalTime = ws->frametime;
        while (fTotalTime > 0.0f)
        {
            if (fTotalTime <= 0.004999999888241291f)
            {
                fTimeStep = fTotalTime;
                fTotalTime = 0.0f;
                v2 = BG_CalculateWeaponPosition_GunRecoil_SingleAngle(
                    ws->vGunOffset,
                    ws->vGunSpeed,
                    fTimeStep,
                    weapDef->fGunMaxPitch,
                    fGunKickAccel,
                    fGunKickSpeedMax,
                    fGunKickSpeedDecay,
                    fGunKickStaticDecay);
            }
            else
            {
                fTimeStep = 0.0049999999f;
                fTotalTime = fTotalTime - 0.004999999888241291f;
                v2 = BG_CalculateWeaponPosition_GunRecoil_SingleAngle(
                    ws->vGunOffset,
                    ws->vGunSpeed,
                    0.0049999999f,
                    weapDef->fGunMaxPitch,
                    fGunKickAccel,
                    fGunKickSpeedMax,
                    fGunKickSpeedDecay,
                    fGunKickStaticDecay);
            }
            bCanStop = v2;
            if (BG_CalculateWeaponPosition_GunRecoil_SingleAngle(
                &ws->vGunOffset[1],
                &ws->vGunSpeed[1],
                fTimeStep,
                weapDef->fGunMaxYaw,
                fGunKickAccel,
                fGunKickSpeedMax,
                fGunKickSpeedDecay,
                fGunKickStaticDecay))
            {
                if (bCanStop)
                    break;
            }
        }
        Vec3Add(angles, ws->vGunOffset, angles);
    }
}

int __cdecl BG_CalculateWeaponPosition_GunRecoil_SingleAngle(
    float *fOffset,
    float *speed,
    float fTimeStep,
    float fOfsCap,
    float fGunKickAccel,
    float fGunKickSpeedMax,
    float fGunKickSpeedDecay,
    float fGunKickStaticDecay)
{
    float v9; // [esp+0h] [ebp-14h]
    float v10; // [esp+4h] [ebp-10h]
    int bCanStop; // [esp+10h] [ebp-4h]

    bCanStop = 0;
    v10 = I_fabs(*fOffset);
    if (v10 >= 0.25 || (v9 = I_fabs(*speed), v9 >= 1.0))
    {
        *fOffset = *speed * fTimeStep + *fOffset;
        if (fOfsCap >= (double)*fOffset)
        {
            if (*fOffset < -fOfsCap)
            {
                *fOffset = -fOfsCap;
                if (*speed < 0.0)
                    *speed = 0.0;
            }
        }
        else
        {
            *fOffset = fOfsCap;
            if (*speed > 0.0)
                *speed = 0.0;
        }
        if (*fOffset <= 0.0)
        {
            if (*fOffset < 0.0)
                *speed = fGunKickAccel * fTimeStep + *speed;
        }
        else
        {
            *speed = *speed - fGunKickAccel * fTimeStep;
        }
        *speed = *speed - *speed * fGunKickSpeedDecay * fTimeStep;
        if (*speed <= 0.0)
        {
            *speed = fGunKickStaticDecay * fTimeStep + *speed;
            if (*speed > 0.0)
                *speed = 0.0;
        }
        else
        {
            *speed = *speed - fGunKickStaticDecay * fTimeStep;
            if (*speed < 0.0)
                *speed = 0.0;
        }
        if (fGunKickSpeedMax >= (double)*speed)
        {
            if (*speed < -fGunKickSpeedMax)
                *speed = -fGunKickSpeedMax;
        }
        else
        {
            *speed = fGunKickSpeedMax;
        }
    }
    else
    {
        *fOffset = 0.0;
        *speed = 0.0;
        return 1;
    }
    return bCanStop;
}

void __cdecl BG_CalculateViewAngles(viewState_t *vs, float *angles)
{
    *angles = 0.0;
    angles[1] = 0.0;
    angles[2] = 0.0;
    BG_CalculateView_DamageKick(vs, angles);
    BG_CalculateView_IdleAngles(vs, angles);
    BG_CalculateView_BobAngles(vs, angles);
    BG_CalculateView_Velocity(vs, angles);
}

void __cdecl BG_CalculateView_DamageKick(viewState_t *vs, float *angles)
{
    float fFrac; // [esp+4h] [ebp-1Ch]
    float fRatio; // [esp+Ch] [ebp-14h]
    float fRatiob; // [esp+Ch] [ebp-14h]
    float fRatioc; // [esp+Ch] [ebp-14h]
    float fRatiod; // [esp+Ch] [ebp-14h]
    float fRatioa; // [esp+Ch] [ebp-14h]
    float fRatioe; // [esp+Ch] [ebp-14h]
    float fRatiof; // [esp+Ch] [ebp-14h]
    int weapIndex; // [esp+10h] [ebp-10h]
    float fFactor; // [esp+14h] [ebp-Ch]
    playerState_s *ps; // [esp+18h] [ebp-8h]
    WeaponDef *weapDef; // [esp+1Ch] [ebp-4h]

    if (vs->damageTime)
    {
        ps = vs->ps;
        weapIndex = BG_GetViewmodelWeaponIndex(vs->ps);
        weapDef = BG_GetWeaponDef(weapIndex);
        fFactor = 1.0 - ps->fWeaponPosFrac * 0.5;
        if (ps->fWeaponPosFrac != 0.0 && weapDef->overlayReticle)
            fFactor = (ps->fWeaponPosFrac * 0.5 + 1.0) * fFactor;
        fRatio = (float)(vs->time - vs->damageTime);
        if (fRatio >= 100.0)
        {
            fRatioa = 1.0 - (fRatio - 100.0) / 400.0;
            if (fRatioa > 0.0)
            {
                fFrac = 1.0 - fRatioa;
                fRatioe = 1.0 - GetLeanFraction(fFrac);
                fRatiof = fRatioe * fFactor;
                *angles = fRatiof * vs->v_dmg_pitch + *angles;
                angles[2] = fRatiof * vs->v_dmg_roll + angles[2];
            }
        }
        else
        {
            fRatiob = fRatio / 100.0;
            fRatioc = GetLeanFraction(fRatiob);
            fRatiod = fRatioc * fFactor;
            *angles = fRatiod * vs->v_dmg_pitch + *angles;
            angles[2] = fRatiod * vs->v_dmg_roll + angles[2];
        }
    }
}

void __cdecl BG_CalculateView_IdleAngles(viewState_t *vs, float *angles)
{
    float v2; // [esp+4h] [ebp-30h]
    float v3; // [esp+8h] [ebp-2Ch]
    float v4; // [esp+Ch] [ebp-28h]
    float v5; // [esp+10h] [ebp-24h]
    float fTargScale; // [esp+14h] [ebp-20h]
    float fTargScalea; // [esp+14h] [ebp-20h]
    float fTargScaleb; // [esp+14h] [ebp-20h]
    float fTargScalec; // [esp+14h] [ebp-20h]
    float fTargFactor; // [esp+1Ch] [ebp-18h]
    float fFactorSpeed; // [esp+20h] [ebp-14h]
    float idleSpeed; // [esp+24h] [ebp-10h]
    int weapIndex; // [esp+28h] [ebp-Ch]
    WeaponDef *weapDef; // [esp+2Ch] [ebp-8h]
    playerState_s *ps; // [esp+30h] [ebp-4h]

    fFactorSpeed = 0.5;
    ps = vs->ps;
    weapIndex = BG_GetViewmodelWeaponIndex(vs->ps);
    weapDef = BG_GetWeaponDef(weapIndex);
    if (weapDef->overlayReticle)
    {
        if (BG_IsAimDownSightWeapon(weapIndex))
        {
            fTargScale = (weapDef->fAdsIdleAmount - weapDef->fHipIdleAmount) * ps->fWeaponPosFrac + weapDef->fHipIdleAmount;
            idleSpeed = (weapDef->adsIdleSpeed - weapDef->hipIdleSpeed) * ps->fWeaponPosFrac + weapDef->hipIdleSpeed;
        }
        else if (weapDef->fHipIdleAmount == 0.0)
        {
            fTargScale = 80.0;
            idleSpeed = 1.0;
        }
        else
        {
            fTargScale = weapDef->fHipIdleAmount;
            idleSpeed = weapDef->hipIdleSpeed;
        }
        if ((ps->eFlags & 8) != 0)
        {
            fTargFactor = weapDef->fIdleProneFactor;
        }
        else if ((ps->eFlags & 4) != 0)
        {
            fTargFactor = weapDef->fIdleCrouchFactor;
        }
        else
        {
            fTargFactor = 1.0;
        }
        if (weapDef->overlayReticle && ps->fWeaponPosFrac != 0.0 && vs->fLastIdleFactor != fTargFactor)
        {
            if (vs->fLastIdleFactor >= (double)fTargFactor)
            {
                vs->fLastIdleFactor = vs->fLastIdleFactor - vs->frametime * fFactorSpeed;
                if (fTargFactor > (double)vs->fLastIdleFactor)
                    vs->fLastIdleFactor = fTargFactor;
            }
            else
            {
                vs->fLastIdleFactor = vs->frametime * fFactorSpeed + vs->fLastIdleFactor;
                if (fTargFactor < (double)vs->fLastIdleFactor)
                    vs->fLastIdleFactor = fTargFactor;
            }
        }
        fTargScalea = fTargScale * vs->fLastIdleFactor;
        fTargScaleb = fTargScalea * ps->fWeaponPosFrac;
        fTargScalec = fTargScaleb * ps->holdBreathScale;
        *vs->weapIdleTime += (int)(ps->holdBreathScale * vs->frametime * 1000.0 * idleSpeed);
        v5 = (double)*vs->weapIdleTime * 0.000699999975040555;
        v3 = sin(v5);
        angles[1] = fTargScalec * v3 * 0.009999999776482582 + angles[1];
        v4 = (double)*vs->weapIdleTime * EQUAL_EPSILON;
        v2 = sin(v4);
        *angles = fTargScalec * v2 * 0.009999999776482582 + *angles;
    }
}

void __cdecl BG_CalculateView_BobAngles(viewState_t *vs, float *angles)
{
    float v2; // [esp+Ch] [ebp-38h]
    float v3; // [esp+10h] [ebp-34h]
    float HorizontalBobFactor; // [esp+18h] [ebp-2Ch]
    float vAngOfs[3]; // [esp+1Ch] [ebp-28h] BYREF
    float fBobCycle; // [esp+28h] [ebp-1Ch]
    float cycle; // [esp+2Ch] [ebp-18h]
    float speed; // [esp+30h] [ebp-14h]
    int weapIndex; // [esp+34h] [ebp-10h]
    float fPositionLerp; // [esp+38h] [ebp-Ch]
    playerState_s *ps; // [esp+3Ch] [ebp-8h]
    WeaponDef *weapDef; // [esp+40h] [ebp-4h]

    ps = vs->ps;
    weapIndex = BG_GetViewmodelWeaponIndex(ps);
    weapDef = BG_GetWeaponDef(weapIndex);
    if (weapDef->overlayReticle)
    {
        fBobCycle = (double)(uint8_t)ps->bobCycle / 255.0 * 3.141592741012573
            + (double)(uint8_t)ps->bobCycle / 255.0 * 3.141592741012573
            + 6.283185482025146;
        cycle = fBobCycle + 0.7853981852531433 + 6.283185482025146;
        speed = vs->xyspeed * 0.1599999964237213;
        vAngOfs[0] = BG_GetVerticalBobFactor(ps, cycle, speed, 10.0) * -1.0;
        vAngOfs[1] = BG_GetHorizontalBobFactor(ps, cycle, speed, 10.0) * -1.0;
        cycle = cycle - 0.4712389409542084;
        speed = speed * 1.5;
        HorizontalBobFactor = BG_GetHorizontalBobFactor(ps, cycle, speed, 10.0);
        v3 = 0.0 - HorizontalBobFactor;
        if (v3 < 0.0)
            v2 = 0.0;
        else
            v2 = HorizontalBobFactor;
        vAngOfs[2] = v2;
        fPositionLerp = ps->fWeaponPosFrac;
        if (fPositionLerp != 0.0)
        {
            speed = 1.0 - (1.0 - weapDef->fAdsBobFactor) * fPositionLerp;
            vAngOfs[0] = vAngOfs[0] * speed;
            vAngOfs[1] = vAngOfs[1] * speed;
            vAngOfs[2] = vAngOfs[2] * speed;
        }
        Vec3Scale(vAngOfs, fPositionLerp, vAngOfs);
        Vec3Add(angles, vAngOfs, angles);
    }
}

void __cdecl BG_CalculateView_Velocity(viewState_t *vs, float *angles)
{
    float delta; // [esp+10h] [ebp-18h]
    float deltaa; // [esp+10h] [ebp-18h]
    float fBobCycle; // [esp+14h] [ebp-14h]
    float deltaB; // [esp+18h] [ebp-10h]
    float deltaBa; // [esp+18h] [ebp-10h]
    int weapIndex; // [esp+1Ch] [ebp-Ch]
    playerState_s *ps; // [esp+20h] [ebp-8h]
    WeaponDef *weapDef; // [esp+24h] [ebp-4h]

    ps = vs->ps;
    weapIndex = BG_GetViewmodelWeaponIndex(vs->ps);
    weapDef = BG_GetWeaponDef(weapIndex);
    if ((ps->eFlags & 0x300) == 0 && ps->fWeaponPosFrac != 0.0 && weapDef->fAdsViewBobMult != 0.0)
    {
        fBobCycle = (double)(uint8_t)ps->bobCycle / 255.0 * 3.141592741012573
            + (double)(uint8_t)ps->bobCycle / 255.0 * 3.141592741012573
            + 6.283185482025146;
        delta = BG_GetVerticalBobFactor(ps, fBobCycle, vs->xyspeed, 45.0);
        deltaa = ps->fWeaponPosFrac * weapDef->fAdsViewBobMult * delta;
        *angles = *angles - deltaa;
        deltaB = BG_GetHorizontalBobFactor(ps, fBobCycle, vs->xyspeed, 45.0);
        deltaBa = ps->fWeaponPosFrac * weapDef->fAdsViewBobMult * deltaB;
        angles[1] = angles[1] - deltaBa;
    }
}

void __cdecl BG_CalculateWeaponPosition_Sway(
    const playerState_s *ps,
    float *swayViewAngles,
    float *swayOffset,
    float *swayAngles,
    float ssSwayScale,
    int32_t frametime)
{
    float v6; // [esp+10h] [ebp-70h]
    float v7; // [esp+14h] [ebp-6Ch]
    float v8; // [esp+18h] [ebp-68h]
    float v9; // [esp+1Ch] [ebp-64h]
    float v10; // [esp+20h] [ebp-60h]
    float v11; // [esp+24h] [ebp-5Ch]
    float scale; // [esp+28h] [ebp-58h]
    float v13; // [esp+30h] [ebp-50h]
    float v14; // [esp+34h] [ebp-4Ch]
    float v15; // [esp+38h] [ebp-48h]
    float v16; // [esp+3Ch] [ebp-44h]
    float deltaOffset_4; // [esp+44h] [ebp-3Ch]
    float deltaOffset_8; // [esp+48h] [ebp-38h]
    float swayPitchScale; // [esp+4Ch] [ebp-34h]
    float swayPitchScalea; // [esp+4Ch] [ebp-34h]
    float dt; // [esp+50h] [ebp-30h]
    float swayVertScale; // [esp+54h] [ebp-2Ch]
    float swayVertScalea; // [esp+54h] [ebp-2Ch]
    float swayLerpSpeed; // [esp+58h] [ebp-28h]
    float swayHorizScale; // [esp+5Ch] [ebp-24h]
    float swayHorizScalea; // [esp+5Ch] [ebp-24h]
    float deltaAngles[3]; // [esp+60h] [ebp-20h] BYREF
    float swayYawScale; // [esp+6Ch] [ebp-14h]
    float f; // [esp+70h] [ebp-10h]
    int32_t weapIndex; // [esp+74h] [ebp-Ch]
    float swayMaxAngle; // [esp+78h] [ebp-8h]
    WeaponDef *weapDef; // [esp+7Ch] [ebp-4h]

    f = ps->fWeaponPosFrac;
    if (frametime)
    {
        weapIndex = BG_GetViewmodelWeaponIndex(ps);
        weapDef = BG_GetWeaponDef(weapIndex);
        dt = (double)frametime * EQUAL_EPSILON;
        if (BG_IsAimDownSightWeapon(weapIndex))
        {
            if (f > 0.0 && weapDef->overlayReticle)
                return;
            swayMaxAngle = (weapDef->adsSwayMaxAngle - weapDef->swayMaxAngle) * f + weapDef->swayMaxAngle;
            swayLerpSpeed = (weapDef->adsSwayLerpSpeed - weapDef->swayLerpSpeed) * f + weapDef->swayLerpSpeed;
            swayPitchScale = (weapDef->adsSwayPitchScale - weapDef->swayPitchScale) * f + weapDef->swayPitchScale;
            swayYawScale = (weapDef->adsSwayYawScale - weapDef->swayYawScale) * f + weapDef->swayYawScale;
            swayHorizScale = (weapDef->adsSwayHorizScale - weapDef->swayHorizScale) * f + weapDef->swayHorizScale;
            swayVertScale = (weapDef->adsSwayVertScale - weapDef->swayVertScale) * f + weapDef->swayVertScale;
        }
        else
        {
            swayMaxAngle = weapDef->swayMaxAngle;
            swayLerpSpeed = weapDef->swayLerpSpeed;
            swayPitchScale = weapDef->swayPitchScale;
            swayYawScale = weapDef->swayYawScale;
            swayHorizScale = weapDef->swayHorizScale;
            swayVertScale = weapDef->swayVertScale;
        }
        swayPitchScalea = swayPitchScale * ssSwayScale;
        swayYawScale = swayYawScale * ssSwayScale;
        swayHorizScalea = swayHorizScale * ssSwayScale;
        swayVertScalea = swayVertScale * ssSwayScale;
        AnglesSubtract((float*)ps->viewangles, swayViewAngles, deltaAngles);

        iassert(dt);

        scale = 1.0 / (dt * 60.0);
        Vec3Scale(deltaAngles, scale, deltaAngles);
        v11 = deltaAngles[0] - swayMaxAngle;
        if (v11 < 0.0)
            v16 = deltaAngles[0];
        else
            v16 = swayMaxAngle;
        v15 = -swayMaxAngle;
        v10 = v15 - deltaAngles[0];
        if (v10 < 0.0)
            v9 = v16;
        else
            v9 = -swayMaxAngle;
        deltaAngles[0] = v9;
        v8 = deltaAngles[1] - swayMaxAngle;
        if (v8 < 0.0)
            v14 = deltaAngles[1];
        else
            v14 = swayMaxAngle;
        v13 = -swayMaxAngle;
        v7 = v13 - deltaAngles[1];
        if (v7 < 0.0)
            v6 = v14;
        else
            v6 = -swayMaxAngle;
        deltaAngles[1] = v6;
        deltaOffset_4 = v6 * swayHorizScalea;
        deltaOffset_8 = deltaAngles[0] * swayVertScalea;
        swayOffset[1] = DiffTrack(deltaOffset_4, swayOffset[1], swayLerpSpeed, dt);
        swayOffset[2] = DiffTrack(deltaOffset_8, swayOffset[2], swayLerpSpeed, dt);
        deltaAngles[0] = deltaAngles[0] * swayPitchScalea;
        deltaAngles[1] = deltaAngles[1] * swayYawScale;
        *swayAngles = DiffTrackAngle(deltaAngles[0], *swayAngles, swayLerpSpeed, dt);
        swayAngles[1] = DiffTrackAngle(deltaAngles[1], swayAngles[1], swayLerpSpeed, dt);
        *swayViewAngles = ps->viewangles[0];
        swayViewAngles[1] = ps->viewangles[1];
        swayViewAngles[2] = ps->viewangles[2];
    }
}

int __cdecl BG_PlayerWeaponCountPrimaryTypes(const playerState_s *ps)
{
    int weapCount; // [esp+0h] [ebp-10h]
    int weapIndex; // [esp+4h] [ebp-Ch]
    int resultCount; // [esp+Ch] [ebp-4h]

    iassert(ps);

    weapCount = BG_GetNumWeapons();
    resultCount = 0;
    for (weapIndex = 1; weapIndex < weapCount; ++weapIndex)
    {
        if (BG_GetWeaponDef(weapIndex)->inventoryType == WEAPINVENTORY_PRIMARY)
        {
            iassert(ps);

            if (Com_BitCheckAssert(ps->weapons, weapIndex, 16))
                ++resultCount;
        }
    }
    return resultCount;
}

bool __cdecl BG_PlayerWeaponsFull_Primaries(const playerState_s *ps)
{
    iassert(ps);

    return BG_PlayerWeaponCountPrimaryTypes(ps) >= 2;
}

char __cdecl BG_PlayerHasCompatibleWeapon(const playerState_s *ps, uint32_t weaponIndex)
{
    int32_t ammoIndex; // [esp+4h] [ebp-Ch]
    int32_t weapCount; // [esp+8h] [ebp-8h]
    int32_t idx; // [esp+Ch] [ebp-4h]

    iassert(ps);

    ammoIndex = BG_GetWeaponDef(weaponIndex)->iAmmoIndex;
    weapCount = BG_GetNumWeapons();
    for (idx = 1; idx < weapCount; ++idx)
    {
        if (BG_GetWeaponDef(idx)->iAmmoIndex == ammoIndex)
        {
            iassert(ps);

            if (Com_BitCheckAssert(ps->weapons, idx, 16))
                return 1;
        }
    }
    return 0;
}

bool __cdecl BG_ThrowingBackGrenade(const playerState_s *ps)
{
    iassert(ps);

    return ps->throwBackGrenadeOwner != ENTITYNUM_NONE;
}

WeaponDef *__cdecl BG_LoadWeaponDef(const char *name)
{
    s_lastWeaponDefLoadOwnsFileStrings = false;

#if defined(KISAK_MP) && defined(KISAK_UNIFIED_T5_PROVIDER)
    if(name && !std::strncmp(name,"t5:",3)) return BG_LoadT5NativeWeapon(name);
#endif
#ifdef KISAK_MP
    // MW2 campaign assets are owned by the IW4 OAT zones, not the IW3 XAsset
    // database or the CoD4 load-object path. Translate their layout-neutral
    // gameplay data before any fallback can substitute a default weapon.
    if (DB_IsIW4CampaignSession())
        return BG_LoadIW4CampaignWeaponDef(name);
#endif

    // WaW co-op is hosted by the MP executable, whose ordinary load-object
    // path only searches CoD4 weapons/mp. Prefer the retained native T4 asset
    // and adapt its real gameplay values before either engine loader can
    // substitute its default weapon.
    if (DB_IsT4CoopSession() && DB_T4OatFindWeapon(name))
        return BG_BuildT4GameplayWeaponDef(name);

#ifdef KISAK_MP
    // IW3 campaign weapons are supplied by retail fastfiles. The campaign
    // mod directory holds support zones, so its presence must not select the
    // load-object path, which falls back to defaultweapon_mp for these assets.
    if (IsFastFileLoad() && Com_IsIW3CampaignCoopMap(Dvar_GetString("mapname")))
        return BG_LoadWeaponDef_FastFile(name);
#endif

#ifndef DEDICATED
    if (fs_gameDirVar->current.string[0] || !IsFastFileLoad())
    {
        s_lastWeaponDefLoadOwnsFileStrings = true;
        return BG_LoadWeaponDef_LoadObj(name);
    }
    else
        return BG_LoadWeaponDef_FastFile(name);
#else
    return BG_LoadWeaponDef_FastFile(name);
#endif
}

WeaponDef *__cdecl BG_LoadWeaponDef_FastFile(const char *name)
{
    if (!*name)
        return 0;
#ifdef KISAK_MP
    if (DB_IsIW4CampaignSession())
        return BG_LoadIW4CampaignWeaponDef(name);
#endif
    if (DB_IsT4CoopSession() && DB_T4OatFindWeapon(name))
        return BG_BuildT4GameplayWeaponDef(name);
    return DB_FindXAssetHeader(ASSET_TYPE_WEAPON, name).weapon;
}

void __cdecl BG_AssertOffhandIndexOrNone(uint32_t offHandIndex)
{
    WeaponDef *WeaponDef; // eax
    const char *v2; // eax

    if (offHandIndex && BG_GetWeaponDef(offHandIndex)->offhandClass == OFFHAND_CLASS_NONE && !alwaysfails)
    {
        WeaponDef = BG_GetWeaponDef(offHandIndex);
        v2 = va(
            "Weapon #%d (%s) expected to be offhand weapon or no weapon at all, but is not.",
            offHandIndex,
            WeaponDef->szInternalName);
        MyAssertHandler(".\\bgame\\bg_weapons.cpp", 5118, 0, v2);
    }
}

void __cdecl BG_StringCopy(uint8_t *member, const char *keyValue)
{
    char v2; // al

    do
    {
        v2 = *keyValue;
        *member++ = *keyValue++;
    } while (v2);
}

int BG_ValidateWeaponNumberOffhand(uint32_t weaponIndex)
{
    int result; // r3
    OffhandClass offhandClass; // r11

    if (weaponIndex >= bg_lastParsedWeaponIndex + 1)
        return 0;

    if (!weaponIndex)
        return 1;

    if (BG_GetWeaponDef(weaponIndex)->offhandClass == OFFHAND_CLASS_NONE)
        return 0;

    offhandClass = BG_GetWeaponDef(weaponIndex)->offhandClass;
    result = 0;

    if (offhandClass < OFFHAND_CLASS_COUNT)
        return 1;

    return result;
}
