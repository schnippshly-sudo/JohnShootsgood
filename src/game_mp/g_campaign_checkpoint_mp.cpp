#include "../universal/q_shared.h"
static_assert(sizeof(trajectory_t) == 0x24, "campaign checkpoints require the native MP trajectory layout");
#include <qcommon/ent.h>

#include "g_campaign_checkpoint_mp.h"

#include "g_main_mp.h"
#include "g_utils_mp.h"
#include "g_public_mp.h"
#include "g_animscripted_mp.h"
#include <bgame/bg_local.h>
#include "actor_runtime/game/actor.h"
#include "actor_runtime/game/actor_animapi.h"
#include "actor_runtime/game/actor_event_listeners.h"
#include "actor_runtime/game/actor_corpse.h"
#include "actor_runtime/game/actor_badplace.h"
#include "actor_runtime/game/actor_threat.h"
#include "actor_runtime/game/pathnode.h"
#include "actor_runtime/game_mp/actor_mp.h"
#include <game/g_bsp.h>
#include <game/sentient.h>
#include <game/enthandle.h>
#include <script/scr_checkpoint.h>
#include <script/scr_memorytree.h>
#include <script/scr_stringlist.h>
#include <script/scr_readwrite.h>
#include <qcommon/cmd.h>
#include <DynEntity/DynEntity_client.h>
#include <universal/memfile.h>
#include <server/sv_game.h>
#include <server/sv_world.h>
#include <database/database.h>
#include <database/db_t4_oat_adapter.h>
#include <physics/phys_local.h>
#include <universal/com_files.h>
#include <qcommon/mem_track.h>
#include <xanim/dobj.h>
#include <xanim/dobj_utils.h>
#include <xanim/xanim_readwrite.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <limits>
#include <span>
#include <type_traits>
#include <vector>

extern turretInfo_s turretInfo[32];
extern badplace_t g_badplaces[256];
extern int g_listenerCount;
extern AIEventListener g_AIEVlisteners[128];
extern unsigned int array[256];
extern uint32_t __cdecl G_GetWeaponIndexForName(const char *name);
extern const char *__cdecl G_GetVehicleInfoName(int16_t index);
extern int __cdecl G_GetVehicleInfoIndex(const char *name);
extern bool Com_IsIW3CampaignCoopMap(const char *mapname);

namespace
{
    // Version 11 preserves the IW4 campaign actor-side animscript state.
    constexpr uint16_t SaveVersion = 11;
    constexpr uint32_t NullIndex = UINT32_MAX;
    constexpr size_t MaxSectionBytes = checkpoint::MaxArchiveBytes;
    constexpr size_t MaxVmBytes = 32u * 1024u * 1024u;
    constexpr size_t VehicleCount = 64;
    constexpr size_t TurretCount = 32;

    class Writer
    {
    public:
        explicit Writer(const char (&magic)[5])
        {
            Bytes(std::span<const uint8_t>(reinterpret_cast<const uint8_t *>(magic), 4));
            Pod(SaveVersion);
            Pod(static_cast<uint16_t>(sizeof(void *) * 8));
        }

        template <typename T> bool Pod(const T &value)
        {
            static_assert(std::is_trivially_copyable_v<T>);
            if (data.size() > MaxSectionBytes - sizeof(T))
                return SetError("checkpoint subsystem section exceeded its size bound");
            const auto *first = reinterpret_cast<const uint8_t *>(&value);
            data.insert(data.end(), first, first + sizeof(T));
            return true;
        }

        bool Bytes(std::span<const uint8_t> bytes)
        {
            if (bytes.size() > MaxSectionBytes - data.size())
                return SetError("checkpoint subsystem section exceeded its size bound");
            data.insert(data.end(), bytes.begin(), bytes.end());
            return true;
        }

        bool Text(const char *value)
        {
            if (!value) value = "";
            const size_t size = (std::min<size_t>)(strlen(value), size_t(1023));
            if (!Pod(static_cast<uint16_t>(size))) return false;
            return Bytes(std::span<const uint8_t>(reinterpret_cast<const uint8_t *>(value), size));
        }

        bool StringId(uint16_t id) { return Text(id ? SL_ConvertToString(id) : ""); }

        bool SetError(const char *message)
        {
            if (error.empty()) error = message;
            return false;
        }

        std::vector<uint8_t> data;
        std::string error;
    };

    class Reader
    {
    public:
        explicit Reader(std::span<const uint8_t> data) : bytes(data) {}

        template <typename T> bool Pod(T &value)
        {
            static_assert(std::is_trivially_copyable_v<T>);
            if (sizeof(T) > bytes.size()) return false;
            std::memcpy(&value, bytes.data(), sizeof(T));
            bytes = bytes.subspan(sizeof(T));
            return true;
        }

        bool Text(std::string &value)
        {
            uint16_t size = 0;
            if (!Pod(size) || size > 1023 || size > bytes.size()) return false;
            value.assign(reinterpret_cast<const char *>(bytes.data()), size);
            bytes = bytes.subspan(size);
            return true;
        }

        bool Bytes(std::span<uint8_t> output)
        {
            if (output.size() > bytes.size()) return false;
            if (!output.empty()) std::memcpy(output.data(), bytes.data(), output.size());
            bytes = bytes.subspan(output.size());
            return true;
        }

        bool Header(const char (&magic)[5])
        {
            if (bytes.size() < 8 || std::memcmp(bytes.data(), magic, 4)) return false;
            bytes = bytes.subspan(4);
            uint16_t version = 0, pointerBits = 0;
            return Pod(version) && Pod(pointerBits) && version == SaveVersion
                && pointerBits == sizeof(void *) * 8;
        }

        bool Done() const { return bytes.empty(); }

    private:
        std::span<const uint8_t> bytes;
    };

    template <typename T> int32_t PointerIndex(const T *pointer, const T *base, size_t count)
    {
        if (!pointer) return -1;
        const uintptr_t p = reinterpret_cast<uintptr_t>(pointer);
        const uintptr_t b = reinterpret_cast<uintptr_t>(base);
        const uintptr_t end = b + count * sizeof(T);
        if (p < b || p >= end || (p - b) % sizeof(T)) return -2;
        return static_cast<int32_t>((p - b) / sizeof(T));
    }

    int32_t EntityIndex(const gentity_s *entity)
    {
        return PointerIndex(entity, g_entities, MAX_GENTITIES);
    }

    int32_t ActorIndex(const actor_s *actor)
    {
        return level.actors ? PointerIndex(actor, level.actors, MAX_ACTORS) : (actor ? -2 : -1);
    }

    int32_t SentientIndex(const sentient_s *sentient)
    {
        return level.sentients ? PointerIndex(sentient, level.sentients, MAX_SENTIENTS) : (sentient ? -2 : -1);
    }

    int32_t VehicleIndex(const scr_vehicle_s *vehicle)
    {
        return level.vehicles ? PointerIndex(vehicle, level.vehicles, VehicleCount) : (vehicle ? -2 : -1);
    }

    int32_t TurretIndex(const turretInfo_s *turret)
    {
        return PointerIndex(turret, turretInfo, TurretCount);
    }

    int32_t HandleEntityIndex(const EntHandle &source);

    int32_t NodeIndex(const pathnode_t *node, Writer &writer)
    {
        if (!node) return -1;
        if (!gameWorldCurrent || !gameWorldCurrent->path.nodes || g_path.actualNodeCount > 0x2000)
        {
            writer.SetError("actor references a path node without an active navigation graph");
            return -2;
        }
        const int32_t index = PointerIndex(node, gameWorldCurrent->path.nodes, g_path.actualNodeCount);
        if (index < 0)
            writer.SetError("actor references a path node outside the active navigation graph");
        return index;
    }

    bool WriteEntityIndex(Writer &writer, const gentity_s *entity)
    {
        const int32_t index = EntityIndex(entity);
        if (index < -1) return writer.SetError("entity pointer does not identify a live entity slot");
        return writer.Pod(index);
    }

    bool WriteHandle(Writer &writer, const EntHandle &handle)
    {
        const int32_t index = HandleEntityIndex(handle);
        if (index < -1 || index >= MAX_GENTITIES)
            return writer.SetError("entity handle is outside the live entity range");
        return writer.Pod(index);
    }

    bool ReadHandle(Reader &reader, EntHandle &handle)
    {
        int32_t index = -1;
        if (!reader.Pod(index) || index < -1 || index >= MAX_GENTITIES) return false;
        handle.setEnt(index >= 0 ? &g_entities[index] : nullptr);
        return true;
    }

    int32_t HandleEntityIndex(const EntHandle &source)
    {
        EntHandle handle = source;
        return handle.isDefined() ? handle.entnum() : -1;
    }

    int32_t SentientHandleIndex(const SentientHandle &source)
    {
        SentientHandle handle = source;
        return handle.isDefined() ? PointerIndex(handle.sentient(), level.sentients, MAX_SENTIENTS) : -1;
    }

    bool ReadEntityIndex(Reader &reader, int32_t &index)
    {
        return reader.Pod(index) && index >= -1 && index < MAX_GENTITIES;
    }

    void ReleaseEntityStrings(gentity_s &ent)
    {
        Scr_SetString(&ent.classname, 0);
        Scr_SetString(&ent.target, 0);
        Scr_SetString(&ent.targetname, 0);
        for (uint16_t &tag : ent.attachTagNames) Scr_SetString(&tag, 0);
        Scr_SetString(&ent.snd_wait.notifyString, 0);
        Scr_SetString(&ent.lookAtText0, 0);
        Scr_SetString(&ent.lookAtText1, 0);
    }

    bool WriteModelName(Writer &writer, uint16_t modelIndex)
    {
        if (!modelIndex) return writer.Text("");
        XModel *model = G_GetModel(modelIndex);
        if (!model) return writer.SetError("entity references an unresolved model index");
        return writer.Text(XModelGetName(model));
    }

    bool ReadModelName(Reader &reader, uint16_t &modelIndex)
    {
        std::string name;
        if (!reader.Text(name)) return false;
        modelIndex = name.empty() ? 0 : static_cast<uint16_t>(G_ModelIndex(name.c_str()));
        return name.empty() || modelIndex != 0;
    }

    bool WriteWeaponName(Writer &writer, uint32_t weaponIndex)
    {
        if (!weaponIndex) return writer.Text("");
        WeaponDef *definition = BG_GetWeaponDef(weaponIndex);
        if (!definition || !definition->szInternalName)
            return writer.SetError("entity references an unresolved weapon index");
        return writer.Text(definition->szInternalName);
    }

    bool ReadWeaponName(Reader &reader, uint32_t &weaponIndex)
    {
        std::string name;
        if (!reader.Text(name)) return false;
        weaponIndex = name.empty() ? 0 : G_GetWeaponIndexForName(name.c_str());
        return name.empty() || weaponIndex != 0;
    }

    struct SavedEntityRefs
    {
        int32_t client = -1;
        int32_t turret = -1;
        int32_t vehicle = -1;
        int32_t chain = -1;
        int32_t tagChildren = -1;
        int32_t actor = -1;
        int32_t sentient = -1;
        int32_t activator = -1;
        int32_t parentHandle = -1;
        int32_t ownerHandle = -1;
        int32_t missileHandle = -1;
    };

    struct SavedEntity
    {
        int32_t number = -1;
        gentity_s value{};
        SavedEntityRefs refs{};
        bool hasTagInfo = false;
        tagInfo_s tagInfo{};
        int32_t tagParent = -1;
        int32_t tagNext = -1;
        std::string tagName;
        bool hasScripted = false;
        animscripted_s scripted{};
        std::array<std::string, 37> strings;
        std::array<std::string, 32> models;
        std::string weapon;
    };

    bool CaptureEntity(Writer &writer, const gentity_s &source)
    {
        SavedEntity saved;
        saved.number = source.s.number;
        if (saved.number < 0 || saved.number >= MAX_GENTITIES)
            return writer.SetError("live entity has an invalid entity number");
        std::memcpy(&saved.value, &source, sizeof(source));

        saved.refs.client = PointerIndex(source.client, level.clients, static_cast<size_t>(level.maxclients));
        saved.refs.turret = TurretIndex(source.pTurretInfo);
        saved.refs.vehicle = VehicleIndex(source.scr_vehicle);
        saved.refs.chain = EntityIndex(source.chain);
        saved.refs.tagChildren = EntityIndex(source.tagChildren);
        saved.refs.actor = ActorIndex(source.actor);
        saved.refs.sentient = SentientIndex(source.sentient);
        saved.refs.activator = EntityIndex(source.activator);
        if (saved.refs.client < -1 || saved.refs.turret < -1 || saved.refs.vehicle < -1
            || saved.refs.chain < -1 || saved.refs.tagChildren < -1 || saved.refs.actor < -1
            || saved.refs.sentient < -1 || saved.refs.activator < -1)
            return writer.SetError("entity contains a pointer outside a typed campaign pool");
        saved.refs.parentHandle = HandleEntityIndex(source.parent);
        saved.refs.ownerHandle = HandleEntityIndex(source.r.ownerNum);
        saved.refs.missileHandle = HandleEntityIndex(source.missileTargetEnt);

        saved.hasTagInfo = source.tagInfo != nullptr;
        if (saved.hasTagInfo)
        {
            std::memcpy(&saved.tagInfo, source.tagInfo, sizeof(tagInfo_s));
            saved.tagParent = EntityIndex(source.tagInfo->parent);
            saved.tagNext = EntityIndex(source.tagInfo->next);
            if (saved.tagParent < -1 || saved.tagNext < -1)
                return writer.SetError("tag attachment references an invalid entity slot");
            saved.tagName = source.tagInfo->name ? SL_ConvertToString(source.tagInfo->name) : "";
        }
        saved.hasScripted = source.scripted != nullptr;
        if (saved.hasScripted)
            std::memcpy(&saved.scripted, source.scripted, sizeof(animscripted_s));

        size_t stringAt = 0;
        saved.strings[stringAt++] = source.classname ? SL_ConvertToString(source.classname) : "";
        saved.strings[stringAt++] = source.target ? SL_ConvertToString(source.target) : "";
        saved.strings[stringAt++] = source.targetname ? SL_ConvertToString(source.targetname) : "";
        for (uint16_t tag : source.attachTagNames)
            saved.strings[stringAt++] = tag ? SL_ConvertToString(tag) : "";
        saved.strings[stringAt++] = source.snd_wait.notifyString ? SL_ConvertToString(source.snd_wait.notifyString) : "";
        saved.strings[stringAt++] = source.lookAtText0 ? SL_ConvertToString(source.lookAtText0) : "";
        saved.strings[stringAt++] = source.lookAtText1 ? SL_ConvertToString(source.lookAtText1) : "";
        if (stringAt != saved.strings.size())
            return writer.SetError("entity string-field table does not match this MP layout");

        saved.value.client = nullptr;
        saved.value.pTurretInfo = nullptr;
        saved.value.scr_vehicle = nullptr;
        saved.value.chain = nullptr;
        saved.value.tagInfo = nullptr;
        saved.value.tagChildren = nullptr;
        saved.value.nextFree = nullptr;
        saved.value.pAnimTree = nullptr;
        saved.value.actor = nullptr;
        saved.value.sentient = nullptr;
        saved.value.scripted = nullptr;
        saved.value.activator = nullptr;
        saved.value.model = 0;
        std::fill(std::begin(saved.value.attachModelNames), std::end(saved.value.attachModelNames), 0);
        saved.value.s.weapon = 0;
        saved.value.parent = {};
        saved.value.r.ownerNum = {};
        saved.value.missileTargetEnt = {};
        saved.value.classname = 0;
        saved.value.target = saved.value.targetname = 0;
        std::fill(std::begin(saved.value.attachTagNames), std::end(saved.value.attachTagNames), 0);
        saved.value.snd_wait.notifyString = 0;
        saved.value.lookAtText0 = saved.value.lookAtText1 = 0;
        if (saved.hasTagInfo)
        {
            saved.tagInfo.parent = nullptr;
            saved.tagInfo.next = nullptr;
            saved.tagInfo.name = 0;
        }

        return writer.Pod(saved.number) && writer.Pod(saved.value)
            && writer.Pod(saved.refs) && writer.Pod(saved.hasTagInfo)
            && (!saved.hasTagInfo || (writer.Pod(saved.tagInfo) && writer.Pod(saved.tagParent)
                && writer.Pod(saved.tagNext) && writer.Text(saved.tagName.c_str())))
            && writer.Pod(saved.hasScripted)
            && (!saved.hasScripted || writer.Pod(saved.scripted))
            && WriteModelName(writer, source.model)
            && [&]()
            {
                for (uint16_t model : source.attachModelNames)
                    if (!WriteModelName(writer, model)) return false;
                return true;
            }()
            && WriteWeaponName(writer, source.s.weapon)
            && [&]()
            {
                for (const auto &text : saved.strings)
                    if (!writer.Text(text.c_str())) return false;
                return true;
            }();
    }

    bool ReadSavedEntity(Reader &reader, SavedEntity &saved)
    {
        if (!reader.Pod(saved.number) || saved.number < 0 || saved.number >= MAX_GENTITIES
            || !reader.Pod(saved.value) || !reader.Pod(saved.refs)
            || !reader.Pod(saved.hasTagInfo)) return false;
        if (saved.hasTagInfo && (!reader.Pod(saved.tagInfo) || !reader.Pod(saved.tagParent)
            || !reader.Pod(saved.tagNext) || !reader.Text(saved.tagName))) return false;
        if (!reader.Pod(saved.hasScripted) || (saved.hasScripted && !reader.Pod(saved.scripted))) return false;
        if (!ReadModelName(reader, saved.value.model)) return false;
        for (uint16_t &model : saved.value.attachModelNames)
            if (!ReadModelName(reader, model)) return false;
        uint32_t weaponIndex = 0;
        if (!ReadWeaponName(reader, weaponIndex)) return false;
        saved.value.s.weapon = static_cast<decltype(saved.value.s.weapon)>(weaponIndex);
        for (auto &text : saved.strings)
            if (!reader.Text(text)) return false;
        return true;
    }

    bool SetEntityStrings(gentity_s &entity, const std::array<std::string, 37> &strings)
    {
        size_t at = 0;
        auto set = [](uint16_t *field, const std::string &text)
        {
            const uint16_t id = text.empty() ? 0 : SL_GetString(text.c_str(), 0);
            Scr_SetString(field, id);
        };
        set(&entity.classname, strings[at++]);
        set(&entity.target, strings[at++]);
        set(&entity.targetname, strings[at++]);
        for (uint16_t &tag : entity.attachTagNames) set(&tag, strings[at++]);
        set(&entity.snd_wait.notifyString, strings[at++]);
        set(&entity.lookAtText0, strings[at++]);
        set(&entity.lookAtText1, strings[at++]);
        return at == strings.size();
    }

    struct SavedPlayer
    {
        int32_t clientNum = -1;
        gclient_s value{};
        int32_t powerupEntity = -1;
        int32_t useHoldEntity = -1;
    };

    constexpr size_t ActorStringCount = 10;
    constexpr size_t ActorPathRefCount = 10 + MAX_SENTIENTS + 3 + 1000;
    constexpr size_t MaxActorPathCoverNodes = 1000;
    constexpr size_t ActorReacquireNodeBase = 0;
    constexpr size_t ActorKnownNodeBase = 10;
    constexpr size_t ActorGoalNodeBase = ActorKnownNodeBase + MAX_SENTIENTS;
    constexpr size_t ActorCoverNodeBase = ActorGoalNodeBase + 3;

    struct AnimScriptRef
    {
        int32_t kind = 0; // 0=null, 1=global table entry, 2=actor-specific record
        int32_t species = -1;
        uint32_t byteOffset = 0;
    };

    struct SavedActor
    {
        int32_t slot = -1;
        actor_s value{};
        int32_t entityRefs[5]{}; // ent, pile-up entity, goal volumes, turret
        int32_t actorRef = -1;
        int32_t sentientRefs[2]{}; // sentient, favorite enemy
        int32_t handleRefs[4]{}; // grenade, script goal, fixed safe volume, close entity
        int32_t pathRefs[ActorPathRefCount]{};
        int32_t savedAnimThread = 0;
        AnimScriptRef animRef{};
        uint8_t iw4CombatMode = 0;
        float iw4CombatTime = 0.0f;
        float iw4SuppressedTime = 0.0f;
        bool iw4ForceRagdollImmediate = false;
    };

    struct SavedSentient
    {
        int32_t slot = -1;
        sentient_s value{};
        int32_t entity = -1;
        int32_t pathNodes[4]{};
        int32_t handleRefs[5]{};
    };

    struct SavedPathNode
    {
        pathnode_dynamic_t dynamic{};
        int32_t owner = -1;
        std::vector<uint32_t> dynamicLinkOrder;
    };

    struct SavedSentientRecord
    {
        SavedSentient value{};
        std::string scriptTargetTag;
    };

    struct SavedActorRecord
    {
        SavedActor value{};
        std::array<std::string, ActorStringCount> strings;
    };

    struct SavedAIState
    {
        std::vector<SavedPathNode> pathNodes;
        std::vector<SavedSentientRecord> sentients;
        std::vector<SavedActorRecord> actors;
        int32_t actorCorpseCount = 0;
        struct Corpse
        {
            int32_t entnum = -1;
            int32_t time = 0;
            bool falling = false;
        };
        std::array<Corpse, 8> corpses{};
        struct BadPlace
        {
            int32_t slot = -1;
            badplace_t value{};
            int32_t volumeEntity = -1;
            std::string name;
        };
        std::array<BadPlace, 256> badPlaces{};
        int32_t threatGroupCount = 0;
        int32_t threatTable[16][16]{};
        std::array<std::string, 16> threatGroupNames;
        std::vector<AIEventListener> listeners;
        std::vector<std::array<uint32_t, 2>> listenerMasks;
    };

    struct SavedEngineState
    {
        std::vector<uint8_t> dvars;
        std::vector<uint8_t> dynamicEntities;
        std::vector<uint8_t> missileAttractors;
        std::vector<uint8_t> commandNotifications;
        std::vector<uint8_t> physicsWorld;
        std::vector<uint8_t> providerRuntime;
        std::array<int32_t, 32> droppedWeaponCue{};
    };

    bool EncodeAnimScript(const actor_s &actor, const scr_animscript_t *script,
        AnimScriptRef &encoded, Writer &writer)
    {
        if (!script) { encoded = {}; return true; }
        if (script == &actor.AnimScriptSpecific)
        {
            encoded.kind = 2;
            encoded.species = -1;
            encoded.byteOffset = 0;
            return true;
        }
        for (int species = 0; species < MAX_AI_SPECIES; ++species)
        {
            const AnimScriptList *list = g_animScriptTable[species];
            if (!list) continue;
            const uintptr_t ptr = reinterpret_cast<uintptr_t>(script);
            const uintptr_t base = reinterpret_cast<uintptr_t>(list);
            const uintptr_t end = base + sizeof(*list);
            if (ptr >= base && ptr + sizeof(*script) <= end
                && (ptr - base) % sizeof(*script) == 0)
            {
                encoded.kind = 1;
                encoded.species = species;
                encoded.byteOffset = static_cast<uint32_t>(ptr - base);
                return true;
            }
        }
        return writer.SetError("actor animation callback does not reference a registered script table");
    }

    scr_animscript_t *DecodeAnimScript(const AnimScriptRef &encoded, actor_s &actor)
    {
        if (encoded.kind == 0) return nullptr;
        if (encoded.kind == 2) return &actor.AnimScriptSpecific;
        if (encoded.kind != 1 || encoded.species < 0 || encoded.species >= MAX_AI_SPECIES)
            return nullptr;
        AnimScriptList *list = g_animScriptTable[encoded.species];
        if (!list || encoded.byteOffset > sizeof(*list) - sizeof(scr_animscript_t)
            || encoded.byteOffset % sizeof(scr_animscript_t))
            return nullptr;
        return reinterpret_cast<scr_animscript_t *>(
            reinterpret_cast<uint8_t *>(list) + encoded.byteOffset);
    }

    const std::array<uint16_t, ActorStringCount> ActorStringIds(const actor_s &actor)
    {
        return { actor.weaponName, actor.damageHitLoc, actor.damageWeapon, actor.damageMod,
            actor.AnimScriptSpecific.name, actor.GrenadeTossMethod, actor.scriptState,
            actor.lastScriptState, actor.stateChangeReason,
            T4Actor_GetScriptExtension(const_cast<actor_s *>(&actor))->previousAnimScript };
    }

    void ReleaseActorStrings(actor_s &actor)
    {
        Scr_SetString(&actor.weaponName, 0);
        Scr_SetString(&actor.damageHitLoc, 0);
        Scr_SetString(&actor.damageWeapon, 0);
        Scr_SetString(&actor.damageMod, 0);
        Scr_SetString(&actor.AnimScriptSpecific.name, 0);
        Scr_SetString(&actor.GrenadeTossMethod, 0);
        Scr_SetString(&actor.scriptState, 0);
        Scr_SetString(&actor.lastScriptState, 0);
        Scr_SetString(&actor.stateChangeReason, 0);
        Scr_SetString(&T4Actor_GetScriptExtension(&actor)->previousAnimScript, 0, SCRIPTINSTANCE_SERVER);
    }

    bool CapturePathAndAI(CampaignCheckpointPayloads &payloads, std::string &error)
    {
        const bool hasActorPools = level.actors && level.sentients;
        if (!!level.actors != !!level.sentients
            || g_path.actualNodeCount > 0x2000
            || (g_path.actualNodeCount && (!gameWorldCurrent || !gameWorldCurrent->path.nodes)))
        {
            error = "campaign AI pools or path-node graph are only partially initialized";
            return false;
        }

        Writer writer("JSGA");
        const uint32_t nodeCount = g_path.actualNodeCount;
        uint32_t sentientCount = 0;
        uint32_t actorCount = 0;
        if (!writer.Pod(nodeCount)) goto failed;
        for (uint32_t nodeIndex = 0; nodeIndex < nodeCount; ++nodeIndex)
        {
            pathnode_t &node = gameWorldCurrent->path.nodes[nodeIndex];
            pathnode_dynamic_t dynamic = node.dynamic;
            const int32_t owner = SentientHandleIndex(PathNodeOwner(&node.dynamic));
            if (owner < -1 || owner >= MAX_SENTIENTS || dynamic.wLinkCount < 0
                || dynamic.wLinkCount > node.constant.totalLinkCount)
            {
                writer.SetError("path-node dynamic owner or link count is invalid");
                goto failed;
            }
            dynamic.pOwner = nullptr;
            if (!writer.Pod(dynamic) || !writer.Pod(owner)
                || !writer.Pod(static_cast<uint32_t>(dynamic.wLinkCount))) goto failed;
            for (int link = 0; link < dynamic.wLinkCount; ++link)
            {
                const pathlink_s &pathLink = node.constant.Links[link];
                const uint32_t target = pathLink.nodeNum;
                if (target >= nodeCount)
                {
                    writer.SetError("path node has a dynamic link outside the active graph");
                    goto failed;
                }
                if (!writer.Pod(pathLink)) goto failed;
            }
        }

        if (hasActorPools)
            for (int i = 0; i < MAX_SENTIENTS; ++i) sentientCount += level.sentients[i].inuse != 0;
        if (!writer.Pod(sentientCount)) goto failed;
        for (int i = 0; hasActorPools && i < MAX_SENTIENTS; ++i)
        {
            const sentient_s &source = level.sentients[i];
            if (!source.inuse) continue;
            SavedSentient saved{};
            saved.slot = i;
            std::memcpy(&saved.value, &source, sizeof(source));
            saved.entity = EntityIndex(source.ent);
            saved.pathNodes[0] = NodeIndex(source.pClaimedNode, writer);
            saved.pathNodes[1] = NodeIndex(source.pPrevClaimedNode, writer);
            saved.pathNodes[2] = NodeIndex(source.pActualChainPos, writer);
            saved.pathNodes[3] = NodeIndex(source.pNearestNode, writer);
            saved.handleRefs[0] = HandleEntityIndex(source.scriptOwner);
            saved.handleRefs[1] = HandleEntityIndex(source.lastAttacker);
            saved.handleRefs[2] = HandleEntityIndex(source.syncedMeleeEnt);
            saved.handleRefs[3] = HandleEntityIndex(source.targetEnt);
            saved.handleRefs[4] = HandleEntityIndex(source.scriptTargetEnt);
            if (saved.entity < -1 || saved.entity >= MAX_GENTITIES
                || std::any_of(std::begin(saved.pathNodes), std::end(saved.pathNodes),
                    [](int32_t index) { return index < -1; })
                || std::any_of(std::begin(saved.handleRefs), std::end(saved.handleRefs),
                    [](int32_t index) { return index < -1 || index >= MAX_GENTITIES; }))
            {
                writer.SetError("sentient contains an invalid entity or path-node reference");
                goto failed;
            }
            saved.value.ent = nullptr;
            saved.value.pClaimedNode = saved.value.pPrevClaimedNode = nullptr;
            saved.value.pActualChainPos = saved.value.pNearestNode = nullptr;
            saved.value.scriptOwner.setEnt(nullptr);
            saved.value.lastAttacker.setEnt(nullptr);
            saved.value.syncedMeleeEnt.setEnt(nullptr);
            saved.value.targetEnt.setEnt(nullptr);
            saved.value.scriptTargetEnt.setEnt(nullptr);
            saved.value.scriptTargetTag = 0;
            if (!writer.Pod(saved) || !writer.StringId(source.scriptTargetTag)) goto failed;
        }

        if (hasActorPools)
            for (int i = 0; i < MAX_ACTORS; ++i) actorCount += level.actors[i].inuse != 0;
        if (!writer.Pod(actorCount)) goto failed;
        for (int i = 0; hasActorPools && i < MAX_ACTORS; ++i)
        {
            const actor_s &source = level.actors[i];
            if (!source.inuse) continue;
            SavedActor saved{};
            saved.slot = i;
            std::memcpy(&saved.value, &source, sizeof(source));
            saved.entityRefs[0] = EntityIndex(source.ent);
            saved.entityRefs[1] = EntityIndex(source.pPileUpEnt);
            saved.entityRefs[2] = EntityIndex(source.codeGoal.volume);
            saved.entityRefs[3] = EntityIndex(source.scriptGoal.volume);
            saved.entityRefs[4] = EntityIndex(source.pTurret);
            saved.actorRef = ActorIndex(source.pPileUpActor);
            saved.sentientRefs[0] = SentientIndex(source.sentient);
            saved.sentientRefs[1] = SentientHandleIndex(source.pFavoriteEnemy);
            saved.handleRefs[0] = HandleEntityIndex(source.pGrenade);
            saved.handleRefs[1] = HandleEntityIndex(source.scriptGoalEnt);
            saved.handleRefs[2] = HandleEntityIndex(source.fixedNodeSafeVolume);
            saved.handleRefs[3] = HandleEntityIndex(source.pCloseEnt);
            for (size_t p = 0; p < 10; ++p)
                saved.pathRefs[ActorReacquireNodeBase + p] = NodeIndex(source.pPotentialReacquireNode[p], writer);
            for (size_t p = 0; p < MAX_SENTIENTS; ++p)
                saved.pathRefs[ActorKnownNodeBase + p] = NodeIndex(source.sentientInfo[p].pLastKnownNode, writer);
            saved.pathRefs[ActorGoalNodeBase + 0] = NodeIndex(source.codeGoal.node, writer);
            saved.pathRefs[ActorGoalNodeBase + 1] = NodeIndex(source.scriptGoal.node, writer);
            saved.pathRefs[ActorGoalNodeBase + 2] = NodeIndex(source.faceLikelyEnemyPathNode, writer);
            if (source.iPotentialCoverNodeCount < 0
                || source.iPotentialCoverNodeCount > static_cast<int>(MaxActorPathCoverNodes)
                || source.iPotentialReacquireNodeCount < 0 || source.iPotentialReacquireNodeCount > 10)
            {
                writer.SetError("actor path-node reference count exceeds the MP actor layout");
                goto failed;
            }
            for (int p = 0; p < source.iPotentialCoverNodeCount; ++p)
                saved.pathRefs[ActorCoverNodeBase + p] = NodeIndex(source.pPotentialCoverNode[p], writer);
            saved.savedAnimThread = Scr_ConvertThreadToSave(source.AnimScriptHandle);
            if (!EncodeAnimScript(source, source.pAnimScriptFunc, saved.animRef, writer))
                goto failed;
            const T4ActorScriptExtension &iw4Extension =
                *T4Actor_GetScriptExtension(const_cast<actor_s *>(&source));
            saved.iw4CombatMode = static_cast<uint8_t>(iw4Extension.iw4CombatMode);
            saved.iw4CombatTime = iw4Extension.iw4CombatTime;
            saved.iw4SuppressedTime = iw4Extension.iw4SuppressedTime;
            saved.iw4ForceRagdollImmediate = iw4Extension.iw4ForceRagdollImmediate;

            if (std::any_of(std::begin(saved.entityRefs), std::end(saved.entityRefs),
                    [](int32_t index) { return index < -1 || index >= MAX_GENTITIES; })
                || saved.actorRef < -1 || saved.actorRef >= MAX_ACTORS
                || saved.sentientRefs[0] < -1 || saved.sentientRefs[0] >= MAX_SENTIENTS
                || saved.sentientRefs[1] < -1 || saved.sentientRefs[1] >= MAX_SENTIENTS
                || std::any_of(std::begin(saved.handleRefs), std::end(saved.handleRefs),
                    [](int32_t index) { return index < -1 || index >= MAX_GENTITIES; })
                || std::any_of(std::begin(saved.pathRefs), std::end(saved.pathRefs),
                    [](int32_t index) { return index < -1; }))
            {
                writer.SetError("actor contains a reference outside its live campaign pool");
                goto failed;
            }

            saved.value.ent = nullptr;
            saved.value.sentient = nullptr;
            saved.value.pAnimScriptFunc = nullptr;
            saved.value.pPileUpActor = nullptr;
            saved.value.pPileUpEnt = nullptr;
            saved.value.codeGoal.node = nullptr;
            saved.value.codeGoal.volume = nullptr;
            saved.value.scriptGoal.node = nullptr;
            saved.value.scriptGoal.volume = nullptr;
            saved.value.faceLikelyEnemyPathNode = nullptr;
            std::fill(std::begin(saved.value.pPotentialReacquireNode),
                std::end(saved.value.pPotentialReacquireNode), nullptr);
            std::fill(std::begin(saved.value.pPotentialCoverNode),
                std::end(saved.value.pPotentialCoverNode), nullptr);
            for (auto &info : saved.value.sentientInfo)
                info.pLastKnownNode = nullptr;
            saved.value.pFavoriteEnemy.setSentient(nullptr);
            saved.value.pGrenade.setEnt(nullptr);
            saved.value.scriptGoalEnt.setEnt(nullptr);
            saved.value.fixedNodeSafeVolume.setEnt(nullptr);
            saved.value.pCloseEnt.setEnt(nullptr);
            saved.value.AnimScriptHandle = 0;
            saved.value.weaponName = saved.value.damageHitLoc = saved.value.damageWeapon = 0;
            saved.value.damageMod = saved.value.AnimScriptSpecific.name = 0;
            saved.value.GrenadeTossMethod = saved.value.scriptState = 0;
            saved.value.lastScriptState = saved.value.stateChangeReason = 0;
            saved.value.pszDebugInfo = nullptr;
            if (!writer.Pod(saved)) goto failed;
            for (uint16_t stringId : ActorStringIds(source))
                if (!writer.StringId(stringId)) goto failed;
        }

        if (level.actorCorpseCount < 0 || level.actorCorpseCount > ARRAY_COUNT(g_actorCorpseInfo)
            || !writer.Pod(level.actorCorpseCount))
        {
            writer.SetError("campaign actor-corpse count is outside the provider pool");
            goto failed;
        }
        for (const actorCorpseInfo_t &corpse : g_actorCorpseInfo)
        {
            if ((corpse.entnum < -1 || corpse.entnum >= MAX_GENTITIES)
                || !writer.Pod(corpse.entnum) || !writer.Pod(corpse.time) || !writer.Pod(corpse.falling))
            {
                writer.SetError("campaign actor-corpse record contains an invalid entity slot");
                goto failed;
            }
        }

        for (size_t i = 0; i < ARRAY_COUNT(g_badplaces); ++i)
        {
            const badplace_t &source = g_badplaces[i];
            badplace_t value = source;
            int32_t volumeEntity = -1;
            value.name = 0;
            std::memset(&value.parms, 0, sizeof(value.parms));
            if (source.type == 2)
            {
                volumeEntity = EntityIndex(source.parms.brush.volume);
                value.parms.brush.radius = source.parms.brush.radius;
                if (volumeEntity < 0)
                {
                    writer.SetError("active brush bad-place has no stable entity reference");
                    goto failed;
                }
            }
            else if (source.type)
            {
                std::memcpy(&value.parms.arc, &source.parms.arc, sizeof(source.parms.arc));
            }
            if (source.type > 3 || !writer.Pod(static_cast<int32_t>(i)) || !writer.Pod(value)
                || !writer.Pod(volumeEntity) || !writer.StringId(source.name))
            {
                writer.SetError("campaign bad-place record could not be encoded");
                goto failed;
            }
        }

        if (g_threatBias.threatGroupCount < 0 || g_threatBias.threatGroupCount > 16
            || !writer.Pod(g_threatBias.threatGroupCount)
            || !writer.Pod(g_threatBias.threatTable))
        {
            writer.SetError("campaign threat-bias group count or table is invalid");
            goto failed;
        }
        for (uint16_t groupName : g_threatBias.groupName)
            if (!writer.StringId(groupName)) goto failed;

        if (g_listenerCount < 0 || g_listenerCount > ARRAY_COUNT(g_AIEVlisteners)
            || !writer.Pod(g_listenerCount))
        {
            writer.SetError("campaign AI-event listener count is invalid");
            goto failed;
        }
        for (int i = 0; i < g_listenerCount; ++i)
        {
            if (g_AIEVlisteners[i].entIndex < 0 || g_AIEVlisteners[i].entIndex >= MAX_GENTITIES)
            {
                writer.SetError("campaign AI-event listener references an invalid entity");
                goto failed;
            }
            if (!writer.Pod(g_AIEVlisteners[i]) || !writer.Pod(array[2 * i])
                || !writer.Pod(array[2 * i + 1])) goto failed;
        }

        payloads[static_cast<size_t>(checkpoint::Section::Actors) - 1] = std::move(writer.data);
        error.clear();
        return true;
    failed:
        error = writer.error.empty() ? "actor, sentient, or path-node capture failed" : writer.error;
        return false;
    }

    bool ParsePathAndAI(std::span<const uint8_t> bytes, SavedAIState &state, std::string &error)
    {
        Reader reader(bytes);
        uint32_t count = 0;
        if (!reader.Header("JSGA") || !reader.Pod(count) || count > 0x2000
            || count != g_path.actualNodeCount
            || (count && (!gameWorldCurrent || !gameWorldCurrent->path.nodes)))
        {
            error = "campaign path and AI section does not match the active navigation graph";
            return false;
        }
        state.pathNodes.resize(count);
        for (uint32_t i = 0; i < count; ++i)
        {
            SavedPathNode &node = state.pathNodes[i];
            uint32_t linkCount = 0;
            if (!reader.Pod(node.dynamic) || !reader.Pod(node.owner) || !reader.Pod(linkCount)
                || node.owner < -1 || node.owner >= MAX_SENTIENTS
                || node.dynamic.wLinkCount < 0
                || node.dynamic.wLinkCount != static_cast<int16_t>(linkCount)
                || linkCount > gameWorldCurrent->path.nodes[i].constant.totalLinkCount)
            {
                error = "campaign path-node dynamic record is invalid";
                return false;
            }
            node.dynamic.pOwner = nullptr;
            node.dynamicLinkOrder.resize(linkCount);
            for (uint32_t &target : node.dynamicLinkOrder)
            {
                pathlink_s pathLink{};
                if (!reader.Pod(pathLink) || pathLink.nodeNum >= count)
                {
                    error = "campaign path-node link order is invalid";
                    return false;
                }
                target = pathLink.nodeNum;
            }
        }

        if (!reader.Pod(count) || count > MAX_SENTIENTS)
        {
            error = "campaign sentient count is invalid";
            return false;
        }
        if (count && !level.sentients)
        {
            error = "campaign sentient records require an active provider sentient pool";
            return false;
        }
        state.sentients.resize(count);
        std::vector<uint8_t> sentientSlots(MAX_SENTIENTS, 0);
        for (SavedSentientRecord &record : state.sentients)
        {
            SavedSentient &saved = record.value;
            if (!reader.Pod(saved) || saved.slot < 0 || saved.slot >= MAX_SENTIENTS
                || sentientSlots[saved.slot] || !saved.value.inuse
                || saved.entity < -1 || saved.entity >= MAX_GENTITIES
                || std::any_of(std::begin(saved.pathNodes), std::end(saved.pathNodes),
                    [count = state.pathNodes.size()](int32_t node) { return node < -1 || node >= static_cast<int32_t>(count); })
                || std::any_of(std::begin(saved.handleRefs), std::end(saved.handleRefs),
                    [](int32_t ent) { return ent < -1 || ent >= MAX_GENTITIES; })
                || !reader.Text(record.scriptTargetTag))
            {
                error = "campaign sentient record is invalid";
                return false;
            }
            sentientSlots[saved.slot] = 1;
        }

        if (!reader.Pod(count) || count > MAX_ACTORS)
        {
            error = "campaign actor count is invalid";
            return false;
        }
        if (count && !level.actors)
        {
            error = "campaign actor records require an active provider actor pool";
            return false;
        }
        state.actors.resize(count);
        std::vector<uint8_t> actorSlots(MAX_ACTORS, 0);
        for (SavedActorRecord &record : state.actors)
        {
            SavedActor &saved = record.value;
            if (!reader.Pod(saved) || saved.slot < 0 || saved.slot >= MAX_ACTORS
                || actorSlots[saved.slot] || !saved.value.inuse
                || std::any_of(std::begin(saved.entityRefs), std::end(saved.entityRefs),
                    [](int32_t ent) { return ent < -1 || ent >= MAX_GENTITIES; })
                || saved.actorRef < -1 || saved.actorRef >= MAX_ACTORS
                || std::any_of(std::begin(saved.sentientRefs), std::end(saved.sentientRefs),
                    [](int32_t sentient) { return sentient < -1 || sentient >= MAX_SENTIENTS; })
                || std::any_of(std::begin(saved.handleRefs), std::end(saved.handleRefs),
                    [](int32_t ent) { return ent < -1 || ent >= MAX_GENTITIES; })
                || std::any_of(std::begin(saved.pathRefs), std::end(saved.pathRefs),
                    [count = state.pathNodes.size()](int32_t node) { return node < -1 || node >= static_cast<int32_t>(count); }))
            {
                error = "campaign actor record is invalid";
                return false;
            }
            actorSlots[saved.slot] = 1;
            for (std::string &text : record.strings)
                if (!reader.Text(text))
                {
                    error = "campaign actor script-string table is truncated";
                    return false;
                }
            const AnimScriptRef &anim = saved.animRef;
            {
                if (anim.kind < 0 || anim.kind > 2
                    || (anim.kind == 1 && (anim.species < 0 || anim.species >= MAX_AI_SPECIES
                        || anim.byteOffset % sizeof(scr_animscript_t)
                        || anim.byteOffset > sizeof(AnimScriptList) - sizeof(scr_animscript_t))))
                {
                    error = "campaign actor animation-script reference is invalid";
                    return false;
                }
            }
        }
        if (!reader.Pod(state.actorCorpseCount)
            || state.actorCorpseCount < 0 || state.actorCorpseCount > ARRAY_COUNT(g_actorCorpseInfo))
        {
            error = "campaign actor-corpse count is invalid";
            return false;
        }
        for (SavedAIState::Corpse &corpse : state.corpses)
        {
            if (!reader.Pod(corpse.entnum) || !reader.Pod(corpse.time) || !reader.Pod(corpse.falling)
                || corpse.entnum < -1 || corpse.entnum >= MAX_GENTITIES)
            {
                error = "campaign actor-corpse record is invalid";
                return false;
            }
        }
        for (size_t i = 0; i < state.badPlaces.size(); ++i)
        {
            SavedAIState::BadPlace &badPlace = state.badPlaces[i];
            if (!reader.Pod(badPlace.slot) || badPlace.slot != static_cast<int32_t>(i)
                || !reader.Pod(badPlace.value) || !reader.Pod(badPlace.volumeEntity)
                || !reader.Text(badPlace.name) || badPlace.value.type > 3
                || badPlace.volumeEntity < -1 || badPlace.volumeEntity >= MAX_GENTITIES
                || (badPlace.value.type == 2 && badPlace.volumeEntity < 0))
            {
                error = "campaign bad-place record is invalid";
                return false;
            }
            badPlace.value.name = 0;
            if (badPlace.value.type == 2)
                badPlace.value.parms.brush.volume = nullptr;
            if (badPlace.value.type && (!gameWorldCurrent || !gameWorldCurrent->path.nodes))
            {
                error = "campaign bad-place state requires an active path-node graph";
                return false;
            }
        }
        if (!reader.Pod(state.threatGroupCount) || state.threatGroupCount < 0
            || state.threatGroupCount > 16 || !reader.Pod(state.threatTable))
        {
            error = "campaign threat-bias table is invalid";
            return false;
        }
        for (std::string &name : state.threatGroupNames)
            if (!reader.Text(name))
            {
                error = "campaign threat-bias string table is truncated";
                return false;
            }
        uint32_t listenerCount = 0;
        if (!reader.Pod(listenerCount) || listenerCount > ARRAY_COUNT(g_AIEVlisteners))
        {
            error = "campaign AI-event listener count is invalid";
            return false;
        }
        state.listeners.resize(listenerCount);
        state.listenerMasks.resize(listenerCount);
        for (size_t i = 0; i < state.listeners.size(); ++i)
        {
            if (!reader.Pod(state.listeners[i]) || state.listeners[i].entIndex < 0
                || state.listeners[i].entIndex >= MAX_GENTITIES
                || !reader.Pod(state.listenerMasks[i]))
            {
                error = "campaign AI-event listener record is invalid";
                return false;
            }
        }
        if (!reader.Done())
        {
            error = "campaign path and AI section has trailing data";
            return false;
        }
        error.clear();
        return true;
    }

    void SetScriptString(uint16_t *field, const std::string &text)
    {
        const uint16_t id = text.empty() ? 0 : SL_GetString(text.c_str(), 0);
        Scr_SetString(field, id);
    }

    bool RestorePathAndAI(const SavedAIState &state, std::string &error)
    {
        const bool hasActorPools = level.actors && level.sentients;
        if (!!level.actors != !!level.sentients
            || (state.pathNodes.size() && (!gameWorldCurrent || !gameWorldCurrent->path.nodes))
            || state.pathNodes.size() != g_path.actualNodeCount
            || ((!hasActorPools) && (!state.actors.empty() || !state.sentients.empty())))
        {
            error = "campaign AI pools or navigation graph changed during checkpoint restore";
            return false;
        }
        for (size_t i = 0; i < state.pathNodes.size(); ++i)
        {
            const SavedPathNode &saved = state.pathNodes[i];
            pathnode_t &node = gameWorldCurrent->path.nodes[i];
            if (saved.dynamicLinkOrder.size() > node.constant.totalLinkCount)
            {
                error = "campaign path-node link count exceeds the live graph";
                return false;
            }
            node.dynamic = saved.dynamic;
            PathNodeOwner(&node.dynamic).setSentient(saved.owner >= 0 ? &level.sentients[saved.owner] : nullptr);
            for (size_t link = 0; link < saved.dynamicLinkOrder.size(); ++link)
            {
                const uint16_t target = static_cast<uint16_t>(saved.dynamicLinkOrder[link]);
                size_t source = node.constant.totalLinkCount;
                while (source > 0 && node.constant.Links[source - 1].nodeNum != target) --source;
                if (!source)
                {
                    error = "saved path-node order references a link absent from the active map";
                    return false;
                }
                --source;
                if (source != link)
                    std::swap(node.constant.Links[source], node.constant.Links[link]);
            }
        }

        if (hasActorPools)
            std::memset(level.sentients, 0, sizeof(sentient_s) * MAX_SENTIENTS);
        for (const SavedSentientRecord &record : state.sentients)
        {
            const SavedSentient &saved = record.value;
            sentient_s &destination = level.sentients[saved.slot];
            std::memcpy(&destination, &saved.value, sizeof(destination));
            destination.ent = saved.entity >= 0 ? &g_entities[saved.entity] : nullptr;
            destination.pClaimedNode = saved.pathNodes[0] >= 0 ? &gameWorldCurrent->path.nodes[saved.pathNodes[0]] : nullptr;
            destination.pPrevClaimedNode = saved.pathNodes[1] >= 0 ? &gameWorldCurrent->path.nodes[saved.pathNodes[1]] : nullptr;
            destination.pActualChainPos = saved.pathNodes[2] >= 0 ? &gameWorldCurrent->path.nodes[saved.pathNodes[2]] : nullptr;
            destination.pNearestNode = saved.pathNodes[3] >= 0 ? &gameWorldCurrent->path.nodes[saved.pathNodes[3]] : nullptr;
            destination.scriptOwner.setEnt(saved.handleRefs[0] >= 0 ? &g_entities[saved.handleRefs[0]] : nullptr);
            destination.lastAttacker.setEnt(saved.handleRefs[1] >= 0 ? &g_entities[saved.handleRefs[1]] : nullptr);
            destination.syncedMeleeEnt.setEnt(saved.handleRefs[2] >= 0 ? &g_entities[saved.handleRefs[2]] : nullptr);
            destination.targetEnt.setEnt(saved.handleRefs[3] >= 0 ? &g_entities[saved.handleRefs[3]] : nullptr);
            destination.scriptTargetEnt.setEnt(saved.handleRefs[4] >= 0 ? &g_entities[saved.handleRefs[4]] : nullptr);
            SetScriptString(&destination.scriptTargetTag, record.scriptTargetTag);
        }

        if (hasActorPools)
            std::memset(level.actors, 0, sizeof(actor_s) * MAX_ACTORS);
        for (const SavedActorRecord &record : state.actors)
        {
            const SavedActor &saved = record.value;
            actor_s &destination = level.actors[saved.slot];
            std::memcpy(&destination, &saved.value, sizeof(destination));
            destination.ent = saved.entityRefs[0] >= 0 ? &g_entities[saved.entityRefs[0]] : nullptr;
            destination.pPileUpEnt = saved.entityRefs[1] >= 0 ? &g_entities[saved.entityRefs[1]] : nullptr;
            destination.codeGoal.volume = saved.entityRefs[2] >= 0 ? &g_entities[saved.entityRefs[2]] : nullptr;
            destination.scriptGoal.volume = saved.entityRefs[3] >= 0 ? &g_entities[saved.entityRefs[3]] : nullptr;
            destination.pTurret = saved.entityRefs[4] >= 0 ? &g_entities[saved.entityRefs[4]] : nullptr;
            destination.pPileUpActor = saved.actorRef >= 0 ? &level.actors[saved.actorRef] : nullptr;
            destination.sentient = saved.sentientRefs[0] >= 0 ? &level.sentients[saved.sentientRefs[0]] : nullptr;
            destination.pFavoriteEnemy.setSentient(saved.sentientRefs[1] >= 0 ? &level.sentients[saved.sentientRefs[1]] : nullptr);
            destination.pGrenade.setEnt(saved.handleRefs[0] >= 0 ? &g_entities[saved.handleRefs[0]] : nullptr);
            destination.scriptGoalEnt.setEnt(saved.handleRefs[1] >= 0 ? &g_entities[saved.handleRefs[1]] : nullptr);
            destination.fixedNodeSafeVolume.setEnt(saved.handleRefs[2] >= 0 ? &g_entities[saved.handleRefs[2]] : nullptr);
            destination.pCloseEnt.setEnt(saved.handleRefs[3] >= 0 ? &g_entities[saved.handleRefs[3]] : nullptr);
            for (size_t i = 0; i < 10; ++i)
                destination.pPotentialReacquireNode[i] = saved.pathRefs[ActorReacquireNodeBase + i] >= 0
                    ? &gameWorldCurrent->path.nodes[saved.pathRefs[ActorReacquireNodeBase + i]] : nullptr;
            for (size_t i = 0; i < MAX_SENTIENTS; ++i)
            {
                destination.sentientInfo[i].pLastKnownNode = saved.pathRefs[ActorKnownNodeBase + i] >= 0
                    ? &gameWorldCurrent->path.nodes[saved.pathRefs[ActorKnownNodeBase + i]] : nullptr;
            }
            destination.codeGoal.node = saved.pathRefs[ActorGoalNodeBase] >= 0
                ? &gameWorldCurrent->path.nodes[saved.pathRefs[ActorGoalNodeBase]] : nullptr;
            destination.scriptGoal.node = saved.pathRefs[ActorGoalNodeBase + 1] >= 0
                ? &gameWorldCurrent->path.nodes[saved.pathRefs[ActorGoalNodeBase + 1]] : nullptr;
            destination.faceLikelyEnemyPathNode = saved.pathRefs[ActorGoalNodeBase + 2] >= 0
                ? &gameWorldCurrent->path.nodes[saved.pathRefs[ActorGoalNodeBase + 2]] : nullptr;
            for (int i = 0; i < destination.iPotentialCoverNodeCount; ++i)
                destination.pPotentialCoverNode[i] = saved.pathRefs[ActorCoverNodeBase + i] >= 0
                    ? &gameWorldCurrent->path.nodes[saved.pathRefs[ActorCoverNodeBase + i]] : nullptr;
            destination.AnimScriptHandle = static_cast<uint16_t>(Scr_ConvertThreadFromLoad(
                static_cast<uint16_t>(saved.savedAnimThread)));
            destination.pAnimScriptFunc = DecodeAnimScript(saved.animRef, destination);
            if (saved.animRef.kind && !destination.pAnimScriptFunc)
            {
                error = "campaign actor animation-script table changed since capture";
                return false;
            }
            if (saved.iw4CombatMode > static_cast<uint8_t>(IW4CampaignCombatMode::AmbushNodesOnly))
            {
                error = "campaign actor has an invalid IW4 combat mode";
                return false;
            }
            T4ActorScriptExtension *iw4Extension = T4Actor_GetScriptExtension(&destination);
            iw4Extension->iw4CombatMode = static_cast<IW4CampaignCombatMode>(saved.iw4CombatMode);
            iw4Extension->iw4CombatTime = saved.iw4CombatTime;
            iw4Extension->iw4SuppressedTime = saved.iw4SuppressedTime;
            iw4Extension->iw4ForceRagdollImmediate = saved.iw4ForceRagdollImmediate;
            SetScriptString(&destination.weaponName, record.strings[0]);
            SetScriptString(&destination.damageHitLoc, record.strings[1]);
            SetScriptString(&destination.damageWeapon, record.strings[2]);
            SetScriptString(&destination.damageMod, record.strings[3]);
            SetScriptString(&destination.AnimScriptSpecific.name, record.strings[4]);
            SetScriptString(&destination.GrenadeTossMethod, record.strings[5]);
            SetScriptString(&destination.scriptState, record.strings[6]);
            SetScriptString(&destination.lastScriptState, record.strings[7]);
            SetScriptString(&destination.stateChangeReason, record.strings[8]);
            SetScriptString(&T4Actor_GetScriptExtension(&destination)->previousAnimScript, record.strings[9]);
            destination.pszDebugInfo = "";
        }
        level.actorCorpseCount = state.actorCorpseCount;
        for (size_t i = 0; i < state.corpses.size(); ++i)
        {
            g_actorCorpseInfo[i].entnum = state.corpses[i].entnum;
            g_actorCorpseInfo[i].time = state.corpses[i].time;
            g_actorCorpseInfo[i].falling = state.corpses[i].falling;
        }
        for (size_t i = 0; i < state.badPlaces.size(); ++i)
        {
            const SavedAIState::BadPlace &saved = state.badPlaces[i];
            badplace_t &destination = g_badplaces[i];
            destination = saved.value;
            SetScriptString(&destination.name, saved.name);
            if (destination.type == 2)
                destination.parms.brush.volume = saved.volumeEntity >= 0
                    ? &g_entities[saved.volumeEntity] : nullptr;
            if (destination.type)
                Path_UpdateBadPlaceCount(&destination, 1);
        }
        g_threatBias.threatGroupCount = state.threatGroupCount;
        std::memcpy(g_threatBias.threatTable, state.threatTable, sizeof(state.threatTable));
        for (size_t i = 0; i < state.threatGroupNames.size(); ++i)
            SetScriptString(&g_threatBias.groupName[i], state.threatGroupNames[i]);
        g_listenerCount = static_cast<int>(state.listeners.size());
        std::memset(g_AIEVlisteners, 0, sizeof(g_AIEVlisteners));
        std::fill(std::begin(array), std::end(array), 0);
        for (size_t i = 0; i < state.listeners.size(); ++i)
        {
            g_AIEVlisteners[i] = state.listeners[i];
            array[2 * i] = state.listenerMasks[i][0];
            array[2 * i + 1] = state.listenerMasks[i][1];
        }
        error.clear();
        return true;
    }

    std::array<uint16_t, 10> VehicleStringIds(const scr_vehicle_s &vehicle)
    {
        return {
            vehicle.pathPos.switchNode[0].name, vehicle.pathPos.switchNode[0].target,
            vehicle.pathPos.switchNode[0].script_linkname, vehicle.pathPos.switchNode[0].script_noteworthy,
            vehicle.pathPos.switchNode[1].name, vehicle.pathPos.switchNode[1].target,
            vehicle.pathPos.switchNode[1].script_linkname, vehicle.pathPos.switchNode[1].script_noteworthy,
            vehicle.lookAtText0, vehicle.lookAtText1
        };
    }

    bool CaptureVehiclesAndTurrets(CampaignCheckpointPayloads &payloads, std::string &error)
    {
        Writer writer("JSGV");
        uint32_t activeVehicles = 0;
        uint32_t turretCount = TurretCount;
        for (size_t i = 0; level.vehicles && i < VehicleCount; ++i)
            activeVehicles += level.vehicles[i].entNum != ENTITYNUM_NONE;
        if (!writer.Pod(activeVehicles)) goto failed;
        for (size_t i = 0; level.vehicles && i < VehicleCount; ++i)
        {
            const scr_vehicle_s &source = level.vehicles[i];
            if (source.entNum == ENTITYNUM_NONE) continue;
            if (source.entNum < 0 || source.entNum >= MAX_GENTITIES || source.infoIdx < 0)
            {
                writer.SetError("active vehicle has an invalid entity or vehicle-definition index");
                goto failed;
            }
            const char *infoName = G_GetVehicleInfoName(source.infoIdx);
            if (!infoName || !*infoName)
            {
                writer.SetError("active vehicle references an unresolved vehicle definition");
                goto failed;
            }

            scr_vehicle_s value = source;
            const int32_t lookAt = HandleEntityIndex(source.lookAtEnt);
            const int32_t idleSound = HandleEntityIndex(source.idleSndEnt);
            const int32_t engineSound = HandleEntityIndex(source.engineSndEnt);
            if (lookAt < -1 || idleSound < -1 || engineSound < -1)
            {
                writer.SetError("vehicle contains an entity handle outside the live entity pool");
                goto failed;
            }
            value.lookAtEnt.setEnt(nullptr);
            value.idleSndEnt.setEnt(nullptr);
            value.engineSndEnt.setEnt(nullptr);
            value.targetEnt = -1;
            value.infoIdx = -1;
            value.lookAtText0 = value.lookAtText1 = 0;
            for (auto &node : value.pathPos.switchNode)
            {
                node.name = node.target = node.script_linkname = node.script_noteworthy = 0;
            }

            if (!writer.Pod(static_cast<uint32_t>(i)) || !writer.Pod(value)
                || !writer.Pod(lookAt) || !writer.Pod(idleSound) || !writer.Pod(engineSound)
                || !writer.Pod(source.targetEnt) || !writer.Text(infoName)) goto failed;
            for (uint16_t stringId : VehicleStringIds(source))
                if (!writer.StringId(stringId)) goto failed;
        }

        if (!writer.Pod(turretCount)) goto failed;
        for (size_t i = 0; i < TurretCount; ++i)
        {
            const turretInfo_s &source = turretInfo[i];
            const bool inuse = source.inuse != 0;
            if (!writer.Pod(inuse)) goto failed;
            if (!inuse) continue;
            turretInfo_s value = source;
#if defined(KISAK_T4_ACTOR_RUNTIME)
            const int32_t detachEntity = HandleEntityIndex(source.detachSentient);
            if (detachEntity < -1 || detachEntity >= MAX_GENTITIES)
            {
                writer.SetError("turret detach owner is outside the entity pool");
                goto failed;
            }
            value.detachSentient.setEnt(nullptr);
            if (!writer.Pod(value) || !writer.Pod(detachEntity)) goto failed;
#else
            if (!writer.Pod(value)) goto failed;
#endif
        }
        payloads[static_cast<size_t>(checkpoint::Section::VehiclesAndTurrets) - 1] = std::move(writer.data);
        error.clear();
        return true;
    failed:
        error = writer.error.empty() ? "vehicle or turret capture failed" : writer.error;
        return false;
    }

    struct SavedVehicleRecord
    {
        uint32_t slot = 0;
        scr_vehicle_s value{};
        int32_t lookAt = -1;
        int32_t idleSound = -1;
        int32_t engineSound = -1;
        int32_t targetEntity = -1;
        std::string infoName;
        std::array<std::string, 10> strings;
    };

    struct SavedTurretRecord
    {
        size_t slot = 0;
        turretInfo_s value{};
        int32_t detachEntity = -1;
    };

    struct SavedVehicleAndTurretState
    {
        std::vector<SavedVehicleRecord> vehicles;
        std::vector<SavedTurretRecord> turrets;
    };

    bool ParseVehiclesAndTurrets(std::span<const uint8_t> bytes,
        SavedVehicleAndTurretState &state, std::string &error)
    {
        Reader reader(bytes);
        uint32_t count = 0;
        if (!reader.Header("JSGV") || !reader.Pod(count) || count > VehicleCount)
        {
            error = "campaign vehicle section header or count is invalid";
            return false;
        }
        state.vehicles.resize(count);
        std::vector<uint8_t> vehicleSlots(VehicleCount, 0);
        for (SavedVehicleRecord &saved : state.vehicles)
        {
            if (!reader.Pod(saved.slot) || saved.slot >= VehicleCount || vehicleSlots[saved.slot]
                || !reader.Pod(saved.value) || !reader.Pod(saved.lookAt)
                || !reader.Pod(saved.idleSound) || !reader.Pod(saved.engineSound)
                || !reader.Pod(saved.targetEntity) || !reader.Text(saved.infoName)
                || saved.value.entNum < 0 || saved.value.entNum >= MAX_GENTITIES
                || saved.lookAt < -1 || saved.lookAt >= MAX_GENTITIES
                || saved.idleSound < -1 || saved.idleSound >= MAX_GENTITIES
                || saved.engineSound < -1 || saved.engineSound >= MAX_GENTITIES
                || saved.targetEntity < -1 || saved.targetEntity >= MAX_GENTITIES
                || saved.infoName.empty())
            {
                error = "campaign vehicle record is invalid";
                return false;
            }
            vehicleSlots[saved.slot] = 1;
            for (std::string &text : saved.strings)
                if (!reader.Text(text))
                {
                    error = "campaign vehicle string table is truncated";
                    return false;
                }
        }

        if (!reader.Pod(count) || count != TurretCount)
        {
            error = "campaign turret count does not match the MP runtime";
            return false;
        }
        for (size_t i = 0; i < TurretCount; ++i)
        {
            bool inuse = false;
            if (!reader.Pod(inuse))
            {
                error = "campaign turret presence table is truncated";
                return false;
            }
            if (!inuse) continue;
            SavedTurretRecord saved;
            saved.slot = i;
            if (!reader.Pod(saved.value))
            {
                error = "campaign turret record is truncated";
                return false;
            }
#if defined(KISAK_T4_ACTOR_RUNTIME)
            if (!reader.Pod(saved.detachEntity) || saved.detachEntity < -1
                || saved.detachEntity >= MAX_GENTITIES)
            {
                error = "campaign turret detach handle is invalid";
                return false;
            }
#endif
            if (!saved.value.inuse)
            {
                error = "campaign turret presence flag disagrees with its record";
                return false;
            }
            state.turrets.push_back(saved);
        }
        if (!reader.Done())
        {
            error = "campaign vehicle section has trailing data";
            return false;
        }
        error.clear();
        return true;
    }

    int ResolveVehicleInfo(const std::string &name)
    {
        for (int i = 0; i < 32; ++i)
        {
            const char *candidate = s_vehicleInfos[i].name;
            if (candidate && *candidate && name == candidate) return i;
        }
        return -1;
    }

    bool RestoreVehiclesAndTurrets(const SavedVehicleAndTurretState &state, std::string &error)
    {
        if (!level.vehicles && !state.vehicles.empty())
        {
            error = "campaign vehicle pool disappeared during checkpoint restore";
            return false;
        }
        for (size_t i = 0; level.vehicles && i < VehicleCount; ++i)
        {
            std::memset(&level.vehicles[i], 0, sizeof(level.vehicles[i]));
            level.vehicles[i].entNum = ENTITYNUM_NONE;
        }
        for (const SavedVehicleRecord &saved : state.vehicles)
        {
            const int infoIndex = ResolveVehicleInfo(saved.infoName);
            if (infoIndex < 0)
            {
                error = "saved campaign vehicle definition is not registered in the active provider";
                return false;
            }
            scr_vehicle_s &destination = level.vehicles[saved.slot];
            std::memcpy(&destination, &saved.value, sizeof(destination));
            destination.infoIdx = static_cast<int16_t>(infoIndex);
            destination.targetEnt = saved.targetEntity;
            destination.lookAtEnt.setEnt(saved.lookAt >= 0 ? &g_entities[saved.lookAt] : nullptr);
            destination.idleSndEnt.setEnt(saved.idleSound >= 0 ? &g_entities[saved.idleSound] : nullptr);
            destination.engineSndEnt.setEnt(saved.engineSound >= 0 ? &g_entities[saved.engineSound] : nullptr);
            SetScriptString(&destination.pathPos.switchNode[0].name, saved.strings[0]);
            SetScriptString(&destination.pathPos.switchNode[0].target, saved.strings[1]);
            SetScriptString(&destination.pathPos.switchNode[0].script_linkname, saved.strings[2]);
            SetScriptString(&destination.pathPos.switchNode[0].script_noteworthy, saved.strings[3]);
            SetScriptString(&destination.pathPos.switchNode[1].name, saved.strings[4]);
            SetScriptString(&destination.pathPos.switchNode[1].target, saved.strings[5]);
            SetScriptString(&destination.pathPos.switchNode[1].script_linkname, saved.strings[6]);
            SetScriptString(&destination.pathPos.switchNode[1].script_noteworthy, saved.strings[7]);
            SetScriptString(&destination.lookAtText0, saved.strings[8]);
            SetScriptString(&destination.lookAtText1, saved.strings[9]);
        }

        std::memset(turretInfo, 0, sizeof(turretInfo_s) * TurretCount);
        for (const SavedTurretRecord &saved : state.turrets)
        {
            turretInfo[saved.slot] = saved.value;
#if defined(KISAK_T4_ACTOR_RUNTIME)
            turretInfo[saved.slot].detachSentient.setEnt(
                saved.detachEntity >= 0 ? &g_entities[saved.detachEntity] : nullptr);
#endif
        }
        error.clear();
        return true;
    }

    struct SavedPresentationRecord
    {
        int32_t entityNum = -1;
        bool hasTree = false;
        std::vector<uint8_t> animation;
        uint32_t hidePartBits[DOBJ_MAX_PART_BITS]{};
    };

    struct SavedCampaignConfigstring
    {
        uint32_t index = UINT32_MAX;
        std::string value;
    };

    struct SavedCampaignObjectiveUi
    {
        std::array<std::string, MAX_OBJECTIVES> iw3Text;
        std::array<std::string, MAX_OBJECTIVES> t4Text;
        std::array<std::array<std::array<float, 3>, 8>, MAX_OBJECTIVES> t4Positions{};
        std::array<uint32_t, MAX_OBJECTIVES> positionMasks{};
        std::array<bool, MAX_OBJECTIVES> iw3Rings{};
        std::array<std::string, MAX_OBJECTIVES> iw4PointerText;
        std::array<std::array<std::string, 4>, MAX_CLIENTS> iw4WeaponIconOverrides;
    };

    std::vector<uint32_t> CampaignConfigstringIndices()
    {
        std::vector<uint32_t> indices;
        indices.reserve(CS_USE_TRIG_STRINGS_COUNT + CS_LOCALIZED_STRINGS_COUNT + 32);
        for (int i = 0; i < CS_USE_TRIG_STRINGS_COUNT; ++i)
            indices.push_back(CS_USE_TRIG_STRINGS + i);
        for (int i = 0; i < CS_LOCALIZED_STRINGS_COUNT; ++i)
            indices.push_back(CS_LOCALIZED_STRINGS + i);
        constexpr std::array<int, 11> presentationConfigstrings = {
            CS_CULLDIST, CS_SUNLIGHT, CS_SUNDIR, CS_AMBIENT, CS_NORTHYAW,
            CS_MINIMAP, CS_VISIONSET_NAKED, CS_VISIONSET_NIGHT, CS_NIGHTVISION,
            CS_IW4_VISIONSET_PAIN, CS_IW4_VISIONSET_THERMAL
        };
        for (const int index : presentationConfigstrings)
            indices.push_back(static_cast<uint32_t>(index));
#if defined(KISAK_T4_ACTOR_RUNTIME)
        for (int i = 0; i < CS_IW3_CAMPAIGN_LOCALIZED_STRINGS_COUNT; ++i)
            indices.push_back(CS_IW3_CAMPAIGN_LOCALIZED_STRINGS_BASE + i);
        for (int i = 0; i <= CS_IW3_TARGETS_LAST - CS_IW3_TARGETS_BASE; ++i)
            indices.push_back(CS_IW3_TARGETS_BASE + i);
        indices.push_back(CS_IW3_FRIEND_OVERLAY);
        indices.push_back(CS_IW3_FRIEND_OVERLAY_LAST);
#endif
        return indices;
    }

    bool CapturePresentation(CampaignCheckpointPayloads &payloads, std::string &error)
    {
        constexpr size_t AnimationBufferBytes = 8u * 1024u * 1024u;
        std::vector<uint8_t> animationBuffer(AnimationBufferBytes);
        Writer writer("JSGD");
        const uint32_t hudCount = MAX_HUDELEMS_TOTAL;
        const std::vector<uint32_t> configstringIndices = CampaignConfigstringIndices();
        campaign_checkpoint_objective_ui_t objectiveSnapshot{};
        uint32_t count = 0;
        for (int i = 0; i < MAX_GENTITIES; ++i)
            count += g_entities[i].r.inuse && Com_GetServerDObj(i) != nullptr;
        if (!writer.Pod(count)) goto failed;

        for (int i = 0; i < MAX_GENTITIES; ++i)
        {
            if (!g_entities[i].r.inuse) continue;
            const DObj_s *obj = Com_GetServerDObj(i);
            if (!obj) continue;

            std::fill(animationBuffer.begin(), animationBuffer.end(), 0);
            MemoryFile memFile{};
            MemFile_InitForWriting(&memFile, static_cast<int>(animationBuffer.size()),
                animationBuffer.data(), false, false);
            const bool hasTree = obj->tree != nullptr;
            if (hasTree) XAnimSaveAnimTree(obj, &memFile);
            const int used = MemFile_GetUsedSize(&memFile);
            const bool overflow = memFile.memoryOverflow || used < 0
                || static_cast<size_t>(used) > animationBuffer.size();
            MemFile_Shutdown(&memFile);
            if (overflow)
            {
                writer.SetError("entity animation tree exceeded the 8 MiB save bound");
                goto failed;
            }
        uint32_t hidePartBits[DOBJ_MAX_PART_BITS]{};
            DObjGetHidePartBitsWide(obj, hidePartBits);
            if (!writer.Pod(i) || !writer.Pod(hasTree) || !writer.Pod(static_cast<uint32_t>(used))
                || !writer.Bytes(std::span<const uint8_t>(animationBuffer.data(), static_cast<size_t>(used)))
                || !writer.Pod(hidePartBits)) goto failed;
        }

        if (!writer.Pod(hudCount)) goto failed;
        static_assert(std::is_trivially_copyable_v<game_hudelem_s>);
        for (const game_hudelem_s &hud : g_hudelems)
            if (!writer.Pod(hud)) goto failed;

        if (!writer.Pod(static_cast<uint32_t>(configstringIndices.size()))) goto failed;
        for (const uint32_t index : configstringIndices)
        {
            char value[1024]{};
            SV_GetConfigstring(index, value, sizeof(value));
            if (!writer.Pod(index) || !writer.Text(value)) goto failed;
        }

        G_CampaignCheckpoint_GetObjectiveUiState(objectiveSnapshot);
        for (int i = 0; i < MAX_OBJECTIVES; ++i)
        {
            if (!writer.Text(objectiveSnapshot.iw3Text[i]) || !writer.Text(objectiveSnapshot.t4Text[i])
                || !writer.Text(objectiveSnapshot.iw4PointerText[i])
                || !writer.Pod(objectiveSnapshot.positionMasks[i]) || !writer.Pod(objectiveSnapshot.iw3Rings[i]))
                goto failed;
            for (int position = 0; position < 8; ++position)
                if (!writer.Pod(objectiveSnapshot.t4Positions[i][position])) goto failed;
        }
        for (int clientNum = 0; clientNum < MAX_CLIENTS; ++clientNum)
            for (int slot = 0; slot < 4; ++slot)
                if (!writer.Text(objectiveSnapshot.iw4WeaponIconOverrides[clientNum][slot])) goto failed;

        payloads[static_cast<size_t>(checkpoint::Section::Presentation) - 1] = std::move(writer.data);
        error.clear();
        return true;
    failed:
        error = writer.error.empty() ? "entity animation-state capture failed" : writer.error;
        return false;
    }

    bool ParsePresentation(std::span<const uint8_t> bytes,
        std::vector<SavedPresentationRecord> &state, std::vector<game_hudelem_s> &hudState,
        std::vector<SavedCampaignConfigstring> &configstrings, SavedCampaignObjectiveUi &objectiveUi,
        std::string &error)
    {
        constexpr size_t MaxAnimationBytes = 8u * 1024u * 1024u;
        Reader reader(bytes);
        uint32_t count = 0;
        if (!reader.Header("JSGD") || !reader.Pod(count) || count > MAX_GENTITIES)
        {
            error = "campaign animation section header or count is invalid";
            return false;
        }
        state.resize(count);
        std::vector<uint8_t> entitySlots(MAX_GENTITIES, 0);
        for (SavedPresentationRecord &saved : state)
        {
            uint32_t animationBytes = 0;
            if (!reader.Pod(saved.entityNum) || !reader.Pod(saved.hasTree)
                || !reader.Pod(animationBytes) || saved.entityNum < 0 || saved.entityNum >= MAX_GENTITIES
                || entitySlots[saved.entityNum] || animationBytes > MaxAnimationBytes
                || (!saved.hasTree && animationBytes != 0))
            {
                error = "campaign entity animation record is invalid";
                return false;
            }
            entitySlots[saved.entityNum] = 1;
            saved.animation.resize(animationBytes);
            if (!saved.animation.empty()
                && !reader.Bytes(std::span<uint8_t>(saved.animation.data(), saved.animation.size())))
            {
                error = "campaign entity animation blob is truncated";
                return false;
            }
            if (!reader.Pod(saved.hidePartBits))
            {
                error = "campaign entity hide-part record is truncated";
                return false;
            }
        }
        uint32_t hudCount = 0;
        if (!reader.Pod(hudCount) || hudCount != MAX_HUDELEMS_TOTAL)
        {
            error = "campaign HUD element count does not match the active MP layout";
            return false;
        }
        hudState.resize(hudCount);
        for (game_hudelem_s &hud : hudState)
            if (!reader.Pod(hud))
            {
                error = "campaign HUD element state is truncated";
                return false;
            }

        uint32_t configstringCount = 0;
        const std::vector<uint32_t> expectedConfigstrings = CampaignConfigstringIndices();
        if (!reader.Pod(configstringCount) || configstringCount != expectedConfigstrings.size())
        {
            error = "campaign configstring count does not match this runtime provider layout";
            return false;
        }
        configstrings.resize(configstringCount);
        std::vector<uint8_t> configstringSlots(MAX_CONFIGSTRINGS, 0);
        for (size_t i = 0; i < configstrings.size(); ++i)
        {
            SavedCampaignConfigstring &saved = configstrings[i];
            if (!reader.Pod(saved.index) || saved.index >= MAX_CONFIGSTRINGS
                || configstringSlots[saved.index] || saved.index != expectedConfigstrings[i]
                || !reader.Text(saved.value))
            {
                error = "campaign configstring record is invalid";
                return false;
            }
            configstringSlots[saved.index] = 1;
        }

        for (int i = 0; i < MAX_OBJECTIVES; ++i)
            if (!reader.Text(objectiveUi.iw3Text[i]) || !reader.Text(objectiveUi.t4Text[i])
                || !reader.Text(objectiveUi.iw4PointerText[i])
                || !reader.Pod(objectiveUi.positionMasks[i]) || !reader.Pod(objectiveUi.iw3Rings[i]))
            {
                error = "campaign objective presentation state is truncated";
                return false;
            }
            else
                for (int position = 0; position < 8; ++position)
                    if (!reader.Pod(objectiveUi.t4Positions[i][position]))
                    {
                        error = "campaign objective position state is truncated";
                        return false;
                    }
        for (auto &clientOverrides : objectiveUi.iw4WeaponIconOverrides)
            for (std::string &overrideName : clientOverrides)
                if (!reader.Text(overrideName))
                {
                    error = "campaign weapon HUD icon state is truncated";
                    return false;
                }
        if (!reader.Done())
        {
            error = "campaign animation section has trailing data";
            return false;
        }
        error.clear();
        return true;
    }

    bool RestorePresentation(const std::vector<SavedPresentationRecord> &state,
        const std::vector<game_hudelem_s> &hudState,
        const std::vector<SavedCampaignConfigstring> &configstrings,
        const SavedCampaignObjectiveUi &objectiveUi, std::string &error)
    {
        for (const SavedCampaignConfigstring &saved : configstrings)
            SV_SetConfigstring(saved.index, saved.value.c_str());

        if (hudState.size() != MAX_HUDELEMS_TOTAL)
        {
            error = "campaign HUD element state has the wrong MP element count";
            return false;
        }
        std::memcpy(g_hudelems, hudState.data(), sizeof(g_hudelems));

        campaign_checkpoint_objective_ui_t objectiveSnapshot{};
        for (int i = 0; i < MAX_OBJECTIVES; ++i)
        {
            I_strncpyz(objectiveSnapshot.iw3Text[i], objectiveUi.iw3Text[i].c_str(),
                sizeof(objectiveSnapshot.iw3Text[i]));
            I_strncpyz(objectiveSnapshot.t4Text[i], objectiveUi.t4Text[i].c_str(),
                sizeof(objectiveSnapshot.t4Text[i]));
            I_strncpyz(objectiveSnapshot.iw4PointerText[i], objectiveUi.iw4PointerText[i].c_str(),
                sizeof(objectiveSnapshot.iw4PointerText[i]));
            objectiveSnapshot.positionMasks[i] = objectiveUi.positionMasks[i];
            objectiveSnapshot.iw3Rings[i] = objectiveUi.iw3Rings[i];
            std::memcpy(objectiveSnapshot.t4Positions[i], objectiveUi.t4Positions[i].data(),
                sizeof(objectiveSnapshot.t4Positions[i]));
        }
        for (int clientNum = 0; clientNum < MAX_CLIENTS; ++clientNum)
            for (int slot = 0; slot < 4; ++slot)
                I_strncpyz(objectiveSnapshot.iw4WeaponIconOverrides[clientNum][slot],
                    objectiveUi.iw4WeaponIconOverrides[clientNum][slot].c_str(),
                    sizeof(objectiveSnapshot.iw4WeaponIconOverrides[clientNum][slot]));
        G_CampaignCheckpoint_SetObjectiveUiState(objectiveSnapshot);

        for (const SavedPresentationRecord &saved : state)
        {
            if (!g_entities[saved.entityNum].r.inuse)
            {
                error = "saved animation entity is not present in the restored world";
                return false;
            }
            G_DObjUpdate(&g_entities[saved.entityNum]);
            DObj_s *obj = Com_GetServerDObj(saved.entityNum);
            if (!obj || (saved.hasTree && !obj->tree))
            {
                error = "saved entity animation tree could not be rebuilt from its model";
                return false;
            }
            if (saved.hasTree)
            {
                MemoryFile memFile{};
                MemFile_InitForReading(&memFile, static_cast<int>(saved.animation.size()),
                    const_cast<uint8_t *>(saved.animation.data()), false);
                XAnimLoadAnimTree(obj, &memFile);
                const int consumed = MemFile_GetUsedSize(&memFile);
                const bool bad = memFile.memoryOverflow || consumed != static_cast<int>(saved.animation.size());
                MemFile_Shutdown(&memFile);
                if (bad)
                {
                    error = "saved entity animation tree did not restore completely";
                    return false;
                }
            }
            DObjSetHidePartBitsWide(obj, saved.hidePartBits);
        }
        error.clear();
        return true;
    }

    template <typename SaveFn>
    bool CaptureMemFileBlob(SaveFn save, std::vector<uint8_t> &blob,
        const char *subsystem, std::string &error)
    {
        constexpr size_t MaxSubsystemBytes = 16u * 1024u * 1024u;
        std::vector<uint8_t> storage(MaxSubsystemBytes);
        MemoryFile memFile{};
        MemFile_InitForWriting(&memFile, static_cast<int>(storage.size()), storage.data(), false, false);
        save(&memFile);
        const int used = MemFile_GetUsedSize(&memFile);
        const bool bad = memFile.memoryOverflow || used < 0
            || static_cast<size_t>(used) > storage.size();
        MemFile_Shutdown(&memFile);
        if (bad)
        {
            error = std::string("campaign ") + subsystem + " state exceeded the bounded serializer buffer";
            return false;
        }
        blob.assign(storage.begin(), storage.begin() + used);
        return true;
    }

    bool CaptureEngineState(std::vector<uint8_t> &section, std::string &error)
    {
        SavedEngineState state;
        if (!CaptureMemFileBlob([](MemoryFile *file) { Dvar_SaveDvars(file, 0x1000u); },
                state.dvars, "dvar", error)
            || !CaptureMemFileBlob([](MemoryFile *file) { DynEnt_SaveEntities(file); },
                state.dynamicEntities, "dynamic-entity", error)
            || !CaptureMemFileBlob([](MemoryFile *file) { Missile_SaveAttractors(file); },
                state.missileAttractors, "missile-attractor", error)
            || !CaptureMemFileBlob([](MemoryFile *file) { Cmd_SaveNotifications(file); },
                state.commandNotifications, "command-notification", error)
            || !CaptureMemFileBlob([](MemoryFile *file) { Phys_ArchiveCampaignState(file); },
                state.physicsWorld, "physics-world", error)
            || !G_CampaignCheckpoint_CaptureProviderRuntime(state.providerRuntime, error))
            return false;

        Writer writer("JSGE");
        for (const std::vector<uint8_t> *blob : { &state.dvars, &state.dynamicEntities,
                &state.missileAttractors, &state.commandNotifications, &state.physicsWorld,
                &state.providerRuntime })
        {
            if (blob->size() > UINT32_MAX || !writer.Pod(static_cast<uint32_t>(blob->size()))
                || !writer.Bytes(std::span<const uint8_t>(blob->data(), blob->size())))
            {
                error = writer.error.empty() ? "campaign engine subsystem record is too large" : writer.error;
                return false;
            }
        }
        section = std::move(writer.data);
        error.clear();
        return true;
    }

    bool ParseEngineState(std::span<const uint8_t> bytes, SavedEngineState &state, std::string &error)
    {
        constexpr size_t MaxSubsystemBytes = 16u * 1024u * 1024u;
        Reader reader(bytes);
        std::array<std::vector<uint8_t> *, 6> destinations = {
            &state.dvars, &state.dynamicEntities, &state.missileAttractors,
            &state.commandNotifications, &state.physicsWorld, &state.providerRuntime };
        if (!reader.Header("JSGE"))
        {
            error = "campaign engine-state section header is invalid";
            return false;
        }
        for (std::vector<uint8_t> *destination : destinations)
        {
            uint32_t size = 0;
            if (!reader.Pod(size) || size > MaxSubsystemBytes)
            {
                error = "campaign engine subsystem size is invalid";
                return false;
            }
            destination->resize(size);
            if (size && !reader.Bytes(std::span<uint8_t>(destination->data(), destination->size())))
            {
                error = "campaign engine subsystem payload is truncated";
                return false;
            }
        }
        if (!reader.Done())
        {
            error = "campaign engine-state section has trailing data";
            return false;
        }
        error.clear();
        return true;
    }

    template <typename LoadFn>
    bool RestoreMemFileBlob(const std::vector<uint8_t> &blob, LoadFn load,
        const char *subsystem, std::string &error)
    {
        if (blob.empty()) return true;
        MemoryFile memFile{};
        MemFile_InitForReading(&memFile, static_cast<int>(blob.size()),
            const_cast<uint8_t *>(blob.data()), false);
        load(&memFile);
        const int consumed = MemFile_GetUsedSize(&memFile);
        const bool bad = memFile.memoryOverflow || consumed != static_cast<int>(blob.size());
        MemFile_Shutdown(&memFile);
        if (bad)
        {
            error = std::string("campaign ") + subsystem + " state did not restore completely";
            return false;
        }
        return true;
    }

    bool RestoreEngineState(const SavedEngineState &state, std::string &error)
    {
        if (!RestoreMemFileBlob(state.dvars,
                [](MemoryFile *file) { Dvar_LoadDvars(file); }, "dvar", error)
            || !RestoreMemFileBlob(state.dynamicEntities,
                [](MemoryFile *file) { DynEnt_LoadEntities(file); }, "dynamic-entity", error)
            || !RestoreMemFileBlob(state.missileAttractors,
                [](MemoryFile *file) { Missile_LoadAttractors(file); }, "missile-attractor", error)
            || !RestoreMemFileBlob(state.commandNotifications,
                [](MemoryFile *file) { Cmd_LoadNotifications(file); }, "command-notification", error)
            || !G_CampaignCheckpoint_RestoreProviderRuntime(state.providerRuntime, error))
            return false;
        error.clear();
        return true;
    }

    bool CaptureWorld(CampaignCheckpointPayloads &payloads, std::string &error)
    {
        Writer writer("JSGW");
        uint32_t count = 0;
        if (!writer.Pod(level.time) || !writer.Pod(level.previousTime) || !writer.Pod(level.frametime)
            || !writer.Pod(level.startTime) || !writer.Pod(level.framenum) || !writer.Pod(level.num_entities)
            || !writer.Pod(level.finished) || !writer.Pod(level.savepersist)
            || !writer.Pod(level.scriptPrintChannel) || !writer.Pod(level.teamScores)
            || !writer.Pod(level.lastTeammateHealthTime) || !writer.Pod(level.bUpdateScoresForIntermission)
            || !writer.Pod(level.teamHasRadar) || !writer.Pod(level.fFogOpaqueDist)
            || !writer.Pod(level.fFogOpaqueDistSqrd) || !writer.Pod(level.bPlayerIgnoreRadiusDamageLatched)
            || !writer.Pod(level.compassMapUpperLeft) || !writer.Pod(level.compassMapWorldSize)
            || !writer.Pod(level.compassNorth)
            || !writer.Pod(level.objectives) || !writer.Pod(level.pendingTriggerListSize))
            goto failed;
        if (level.pendingTriggerListSize < 0 || level.pendingTriggerListSize > ARRAY_COUNT(level.pendingTriggerList))
        {
            writer.SetError("level pending-trigger count is outside its fixed array");
            goto failed;
        }
        for (int i = 0; i < level.pendingTriggerListSize; ++i)
            if (!writer.Pod(level.pendingTriggerList[i])) goto failed;

        for (int i = 0; i < level.num_entities; ++i)
            count += g_entities[i].r.inuse != 0;
        if (!writer.Pod(count)) goto failed;
        for (int i = 0; i < level.num_entities; ++i)
            if (g_entities[i].r.inuse && !CaptureEntity(writer, g_entities[i])) goto failed;
        {
            std::vector<uint8_t> engineState;
            if (!CaptureEngineState(engineState, error)) return false;
            if (engineState.size() > UINT32_MAX || !writer.Pod(static_cast<uint32_t>(engineState.size()))
                || !writer.Bytes(std::span<const uint8_t>(engineState.data(), engineState.size()))) goto failed;
        }
        for (const EntHandle &cue : level.droppedWeaponCue)
            if (!WriteHandle(writer, cue)) goto failed;
        payloads[static_cast<size_t>(checkpoint::Section::World) - 1] = std::move(writer.data);
        return true;
    failed:
        error = writer.error.empty() ? "world-state capture failed" : writer.error;
        return false;
    }

    bool CaptureParticipants(CampaignCheckpointPayloads &payloads, std::string &error)
    {
        static_assert(std::is_trivially_copyable_v<gclient_s>);
        Writer writer("JSGP");
        uint32_t count = 0;
        for (int i = 0; i < level.maxclients; ++i)
            count += g_entities[i].r.inuse && g_entities[i].client;
        if (!writer.Pod(count)) goto failed;
        for (int i = 0; i < level.maxclients; ++i)
        {
            if (!g_entities[i].r.inuse || !g_entities[i].client) continue;
            const gclient_s &client = level.clients[i];
            SavedPlayer saved{};
            saved.clientNum = i;
            std::memcpy(&saved.value, &client, sizeof(saved.value));
            saved.powerupEntity = EntityIndex(client.persistantPowerup);
            saved.useHoldEntity = HandleEntityIndex(client.useHoldEntity);
            if (saved.powerupEntity < -1 || saved.useHoldEntity < -1)
            {
                writer.SetError("player state references an entity outside the entity pool");
                goto failed;
            }

            // gclient_s is the AMD64 MP client layout, not the retail SP
            // layout. Preserve its field state, but encode both entity
            // references as slot IDs rather than retaining native pointers or
            // EntHandle's live-list index in the archive.
            saved.value.persistantPowerup = nullptr;
            saved.value.useHoldEntity = {};
            for (int event = 0; event < 4; ++event)
            {
                saved.value.ps.events[event] = 0;
                saved.value.ps.eventParms[event] = 0;
            }
            saved.value.ps.eventSequence = 0;
            saved.value.ps.oldEventSequence = 0;
            saved.value.ps.entityEventSequence = 0;
            if (!writer.Pod(saved)) goto failed;
        }
        payloads[static_cast<size_t>(checkpoint::Section::Participants) - 1] = std::move(writer.data);
        return true;
    failed:
        error = writer.error.empty() ? "participant capture failed" : writer.error;
        return false;
    }

    bool CaptureScriptVm(CampaignCheckpointPayloads &payloads, std::string &error)
    {
        std::vector<uint8_t> vm;
        const bool captured = scrcheckpoint::CaptureGameSystem(vm, error,
            [&](std::string &nativeError)
            {
                if (!CaptureWorld(payloads, nativeError)
                    || !CaptureParticipants(payloads, nativeError)
                    || !CapturePathAndAI(payloads, nativeError)
                    || !CaptureVehiclesAndTurrets(payloads, nativeError)
                    || !CapturePresentation(payloads, nativeError))
                    return false;
                return true;
            });
        if (!captured) return false;
        payloads[static_cast<size_t>(checkpoint::Section::ScriptVm) - 1] = std::move(vm);
        return true;
    }
}

bool G_CampaignCheckpoint_IsSupported()
{
    const char *map = Dvar_GetString("mapname");
    return Com_IsIW3CampaignCoopMap(map) || DB_IsIW4CampaignSession()
        || DB_IsT4CampaignSession() || DB_IsT4CoopSession();
}

bool G_CampaignCheckpoint_GetIdentity(checkpoint::Identity &identity, std::string &error)
{
    if (!G_CampaignCheckpoint_IsSupported())
    {
        error = "the active gameplay provider does not use the shared campaign checkpoint contract";
        return false;
    }
    identity = {};
    identity.mapName = Dvar_GetString("mapname");
    if (DB_IsIW4CampaignSession()) identity.contentProfile = "iw4-campaign-mp";
    else if (DB_IsT4CampaignSession() || DB_IsT4CoopSession()) identity.contentProfile = "t4-campaign-mp";
    else identity.contentProfile = "iw3-campaign-mp";
    if (identity.mapName.empty() || identity.mapName.size() > 63)
    {
        error = "active campaign map name is invalid for checkpoint identity";
        return false;
    }
    if (const dvar_t *mapCrc = Dvar_FindVar("sv_mapcrc"))
        identity.collisionChecksum = static_cast<uint32_t>(mapCrc->current.integer);
    Scr_GetChecksum(identity.scriptChecksum.data());
    error.clear();
    return true;
}

bool G_CampaignCheckpoint_Capture(CampaignCheckpointPayloads &payloads, std::string &error)
{
    if (!G_CampaignCheckpoint_IsSupported() || !Scr_IsCheckpointQuiescent())
    {
        error = "campaign checkpoint capture requires a supported provider and a quiescent VM frame boundary";
        return false;
    }
    payloads = {};
    if (!CaptureScriptVm(payloads, error))
        return false;
    error.clear();
    return true;
}

bool G_CampaignCheckpoint_Restore(const checkpoint::Identity &identity,
    const checkpoint::Sections &sections, std::string &error)
{
    checkpoint::Identity current;
    if (!G_CampaignCheckpoint_GetIdentity(current, error) || current != identity)
        return false;

    const auto &worldSection = sections[static_cast<size_t>(checkpoint::Section::World) - 1];
    const auto &playerSection = sections[static_cast<size_t>(checkpoint::Section::Participants) - 1];
    const auto &vmSection = sections[static_cast<size_t>(checkpoint::Section::ScriptVm) - 1];
    const auto &actorSection = sections[static_cast<size_t>(checkpoint::Section::Actors) - 1];
    const auto &vehicleSection = sections[static_cast<size_t>(checkpoint::Section::VehiclesAndTurrets) - 1];
    const auto &presentationSection = sections[static_cast<size_t>(checkpoint::Section::Presentation) - 1];
    Reader worldReader(worldSection.payload);
    Reader playerReader(playerSection.payload);
    if (!worldReader.Header("JSGW") || !playerReader.Header("JSGP"))
    {
        error = "campaign world or participant section header is invalid";
        return false;
    }

    int32_t savedTime = 0, savedPreviousTime = 0, savedFrameTime = 0, savedStartTime = 0;
    int32_t savedFrameNum = 0, savedNumEntities = 0, savedFinished = 0, savedPersist = 0;
    int32_t savedScriptPrintChannel = 0;
    int32_t savedTeamScores[TEAM_NUM_TEAMS]{};
    int32_t savedLastTeammateHealthTime = 0;
    int32_t savedUpdateScoresForIntermission = 0;
    bool savedTeamHasRadar[TEAM_NUM_TEAMS]{};
    float savedFogOpaqueDist = 0.0f, savedFogOpaqueDistSqrd = 0.0f;
    int32_t savedIgnoreRadiusDamageLatched = 0;
    float savedCompassUpperLeft[2]{}, savedCompassWorldSize[2]{}, savedCompassNorth[2]{};
    objective_t savedObjectives[MAX_OBJECTIVES]{};
    int32_t pendingTriggerCount = 0;
    if (!worldReader.Pod(savedTime) || !worldReader.Pod(savedPreviousTime) || !worldReader.Pod(savedFrameTime)
        || !worldReader.Pod(savedStartTime) || !worldReader.Pod(savedFrameNum) || !worldReader.Pod(savedNumEntities)
        || !worldReader.Pod(savedFinished) || !worldReader.Pod(savedPersist)
        || !worldReader.Pod(savedScriptPrintChannel) || !worldReader.Pod(savedTeamScores)
        || !worldReader.Pod(savedLastTeammateHealthTime) || !worldReader.Pod(savedUpdateScoresForIntermission)
        || !worldReader.Pod(savedTeamHasRadar) || !worldReader.Pod(savedFogOpaqueDist)
        || !worldReader.Pod(savedFogOpaqueDistSqrd) || !worldReader.Pod(savedIgnoreRadiusDamageLatched)
        || !worldReader.Pod(savedCompassUpperLeft) || !worldReader.Pod(savedCompassWorldSize)
        || !worldReader.Pod(savedCompassNorth) || !worldReader.Pod(savedObjectives)
        || !worldReader.Pod(pendingTriggerCount) || savedNumEntities < 0 || savedNumEntities > MAX_GENTITIES
        || pendingTriggerCount < 0 || pendingTriggerCount > ARRAY_COUNT(level.pendingTriggerList))
    {
        error = "campaign world header fields are invalid";
        return false;
    }
    std::vector<trigger_info_t> savedTriggers(static_cast<size_t>(pendingTriggerCount));
    for (auto &trigger : savedTriggers)
        if (!worldReader.Pod(trigger)) { error = "campaign trigger queue is truncated"; return false; }
    uint32_t savedEntityCount = 0;
    if (!worldReader.Pod(savedEntityCount) || savedEntityCount > MAX_GENTITIES)
    {
        error = "campaign entity count is invalid";
        return false;
    }
    std::vector<SavedEntity> entities(savedEntityCount);
    std::vector<uint8_t> entityPresent(MAX_GENTITIES, 0);
    for (auto &entity : entities)
    {
        if (!ReadSavedEntity(worldReader, entity) || entityPresent[entity.number])
        {
            error = "campaign entity record is invalid or duplicated";
            return false;
        }
        entityPresent[entity.number] = 1;
    }
    uint32_t engineSectionBytes = 0;
    if (!worldReader.Pod(engineSectionBytes) || engineSectionBytes > MaxSectionBytes
        || engineSectionBytes > worldSection.payload.size())
    {
        error = "campaign native-engine section size is invalid";
        return false;
    }
    std::vector<uint8_t> engineSection(engineSectionBytes);
    if (!worldReader.Bytes(std::span<uint8_t>(engineSection.data(), engineSection.size())))
    {
        error = "campaign native-engine section is truncated";
        return false;
    }
    SavedEngineState engineState;
    if (!ParseEngineState(engineSection, engineState, error))
        return false;
    for (int32_t &cue : engineState.droppedWeaponCue)
        if (!worldReader.Pod(cue) || cue < -1 || cue >= MAX_GENTITIES)
        {
            error = "campaign dropped-weapon cue references an invalid entity";
            return false;
        }
    if (!worldReader.Done()) { error = "campaign world section has trailing data"; return false; }

    uint32_t playerCount = 0;
    if (!playerReader.Pod(playerCount) || playerCount > MAX_CLIENTS)
    {
        error = "campaign player count is invalid";
        return false;
    }
    std::vector<SavedPlayer> players(playerCount);
    std::vector<uint8_t> playerPresent(MAX_CLIENTS, 0);
    for (auto &player : players)
    {
        if (!playerReader.Pod(player) || player.clientNum < 0 || player.clientNum >= level.maxclients
            || playerPresent[player.clientNum] || player.powerupEntity < -1
            || player.powerupEntity >= MAX_GENTITIES || player.useHoldEntity < -1
            || player.useHoldEntity >= MAX_GENTITIES || player.value.persistantPowerup
            || player.value.useHoldEntity.number != 0
            || player.value.useHoldEntity.infoIndex != 0)
        {
            error = "campaign player record is invalid or duplicated";
            return false;
        }
        if (!g_entities[player.clientNum].r.inuse
            || g_entities[player.clientNum].client != &level.clients[player.clientNum]
            || player.value.sess.connected != CON_CONNECTED)
        {
            error = "campaign checkpoint participant roster does not match the active clients";
            return false;
        }
        playerPresent[player.clientNum] = 1;
    }
    if (!playerReader.Done()) { error = "campaign player section has trailing data"; return false; }

    SavedAIState aiState;
    SavedVehicleAndTurretState vehicleState;
    std::vector<SavedPresentationRecord> presentationState;
    std::vector<game_hudelem_s> hudState;
    std::vector<SavedCampaignConfigstring> campaignConfigstrings;
    SavedCampaignObjectiveUi objectiveUi;
    if (!ParsePathAndAI(actorSection.payload, aiState, error)
        || !ParseVehiclesAndTurrets(vehicleSection.payload, vehicleState, error)
        || !ParsePresentation(presentationSection.payload, presentationState, hudState,
            campaignConfigstrings, objectiveUi, error))
        return false;

    // Release script-string ownership and native extension allocations while
    // the old VM/string tables are still live. Scr_ShutdownSystem follows this
    // callback inside RestoreGameSystem.
    auto prepareNativeRestore = [&](std::string &prepareError)
    {
        HudElem_DestroyAll();
        if (gameWorldCurrent && gameWorldCurrent->path.nodes)
        {
            for (badplace_t &place : g_badplaces)
                if (place.type)
                    Path_UpdateBadPlaceCount(&place, -1);
        }
        Path_ShutdownBadPlaces();
        for (auto &groupName : g_threatBias.groupName)
            Scr_SetString(&groupName, 0);
        std::memset(g_threatBias.threatTable, 0, sizeof(g_threatBias.threatTable));
        g_threatBias.threatGroupCount = 1;
        Cmd_UnregisterAllNotifications();
        g_listenerCount = 0;
        std::memset(g_AIEVlisteners, 0, sizeof(g_AIEVlisteners));
        std::fill(std::begin(array), std::end(array), 0);
        for (int i = 0; i < MAX_GENTITIES; ++i)
        {
            gentity_s &entity = g_entities[i];
            ReleaseEntityStrings(entity);
            if (entity.tagInfo)
            {
                Scr_SetString(&entity.tagInfo->name, 0);
                MT_Free(entity.tagInfo, sizeof(tagInfo_s));
                entity.tagInfo = nullptr;
            }
            if (entity.scripted)
            {
                MT_Free(entity.scripted, sizeof(animscripted_s));
                entity.scripted = nullptr;
            }
        }
        if (level.sentients)
            for (int i = 0; i < MAX_SENTIENTS; ++i)
                Scr_SetString(&level.sentients[i].scriptTargetTag, 0);
        if (level.actors)
        {
            for (int i = 0; i < MAX_ACTORS; ++i)
                ReleaseActorStrings(level.actors[i]);
        }
        if (level.vehicles)
        {
            for (size_t i = 0; i < VehicleCount; ++i)
            {
                scr_vehicle_s &vehicle = level.vehicles[i];
                for (auto &node : vehicle.pathPos.switchNode)
                {
                    Scr_SetString(&node.name, 0);
                    Scr_SetString(&node.target, 0);
                    Scr_SetString(&node.script_linkname, 0);
                    Scr_SetString(&node.script_noteworthy, 0);
                }
                Scr_SetString(&vehicle.lookAtText0, 0);
                Scr_SetString(&vehicle.lookAtText1, 0);
            }
        }
        prepareError.clear();
        return true;
    };

    auto restoreNativeFixups = [&](std::string &restoreError)
    {

    // Apply stable entity-slot records. All direct pointers and string/model
    // handles were removed from the archive and are rebound against the live
    // AMD64 pools below.
    for (const SavedEntity &saved : entities)
    {
        if ((saved.refs.client >= 0 && saved.refs.client >= level.maxclients)
            || (saved.refs.turret >= 0 && saved.refs.turret >= static_cast<int32_t>(TurretCount))
            || (saved.refs.vehicle >= 0 && saved.refs.vehicle >= static_cast<int32_t>(VehicleCount))
            || (saved.refs.actor >= 0 && saved.refs.actor >= MAX_ACTORS)
            || (saved.refs.sentient >= 0 && saved.refs.sentient >= MAX_SENTIENTS))
        {
            restoreError = "campaign entity reference exceeds its typed pool";
            return false;
        }
    }

    for (const SavedEntity &saved : entities)
    {
        gentity_s &destination = g_entities[saved.number];
        ReleaseEntityStrings(destination);
        std::memcpy(&destination, &saved.value, sizeof(destination));
        destination.client = saved.refs.client >= 0 ? &level.clients[saved.refs.client] : nullptr;
        destination.pTurretInfo = saved.refs.turret >= 0 ? &turretInfo[saved.refs.turret] : nullptr;
        destination.scr_vehicle = saved.refs.vehicle >= 0 ? &level.vehicles[saved.refs.vehicle] : nullptr;
        destination.chain = saved.refs.chain >= 0 ? &g_entities[saved.refs.chain] : nullptr;
        destination.tagChildren = saved.refs.tagChildren >= 0 ? &g_entities[saved.refs.tagChildren] : nullptr;
        destination.actor = saved.refs.actor >= 0 && level.actors ? &level.actors[saved.refs.actor] : nullptr;
        destination.sentient = saved.refs.sentient >= 0 && level.sentients ? &level.sentients[saved.refs.sentient] : nullptr;
        destination.activator = saved.refs.activator >= 0 ? &g_entities[saved.refs.activator] : nullptr;
        destination.parent.setEnt(saved.refs.parentHandle >= 0 ? &g_entities[saved.refs.parentHandle] : nullptr);
        destination.r.ownerNum.setEnt(saved.refs.ownerHandle >= 0 ? &g_entities[saved.refs.ownerHandle] : nullptr);
        destination.missileTargetEnt.setEnt(saved.refs.missileHandle >= 0 ? &g_entities[saved.refs.missileHandle] : nullptr);
        SetEntityStrings(destination, saved.strings);
        if (saved.hasTagInfo)
        {
            auto *tag = static_cast<tagInfo_s *>(MT_Alloc(sizeof(tagInfo_s), MT_TYPE_TAG_INFO));
            std::memcpy(tag, &saved.tagInfo, sizeof(*tag));
            tag->parent = saved.tagParent >= 0 ? &g_entities[saved.tagParent] : nullptr;
            tag->next = saved.tagNext >= 0 ? &g_entities[saved.tagNext] : nullptr;
            tag->name = saved.tagName.empty() ? 0 : SL_GetString(saved.tagName.c_str(), 0);
            destination.tagInfo = tag;
        }
        if (saved.hasScripted)
        {
            auto *scripted = static_cast<animscripted_s *>(MT_Alloc(sizeof(animscripted_s), MT_TYPE_TAG_INFO));
            std::memcpy(scripted, &saved.scripted, sizeof(*scripted));
            destination.scripted = scripted;
        }
    }

    for (int i = 0; i < savedNumEntities; ++i)
        if (!entityPresent[i] && g_entities[i].r.inuse && !g_entities[i].client)
            G_FreeEntity(&g_entities[i]);
    level.time = savedTime;
    level.previousTime = savedPreviousTime;
    level.frametime = savedFrameTime;
    level.startTime = savedStartTime;
    level.framenum = savedFrameNum;
    level.num_entities = savedNumEntities;
    level.finished = savedFinished;
    level.savepersist = savedPersist;
    level.scriptPrintChannel = savedScriptPrintChannel;
    std::memcpy(level.teamScores, savedTeamScores, sizeof(savedTeamScores));
    level.lastTeammateHealthTime = savedLastTeammateHealthTime;
    level.bUpdateScoresForIntermission = savedUpdateScoresForIntermission;
    std::memcpy(level.teamHasRadar, savedTeamHasRadar, sizeof(savedTeamHasRadar));
    level.fFogOpaqueDist = savedFogOpaqueDist;
    level.fFogOpaqueDistSqrd = savedFogOpaqueDistSqrd;
    level.bPlayerIgnoreRadiusDamage = 0;
    level.bPlayerIgnoreRadiusDamageLatched = savedIgnoreRadiusDamageLatched;
    std::memcpy(level.compassMapUpperLeft, savedCompassUpperLeft, sizeof(savedCompassUpperLeft));
    std::memcpy(level.compassMapWorldSize, savedCompassWorldSize, sizeof(savedCompassWorldSize));
    std::memcpy(level.compassNorth, savedCompassNorth, sizeof(savedCompassNorth));
    std::memcpy(level.objectives, savedObjectives, sizeof(savedObjectives));
    std::memcpy(level.pendingTriggerList, savedTriggers.data(), savedTriggers.size() * sizeof(trigger_info_t));
    level.pendingTriggerListSize = pendingTriggerCount;
    level.currentTriggerListSize = 0;

    for (const SavedPlayer &saved : players)
    {
        gclient_s &client = level.clients[saved.clientNum];
        const clientConnected_t connected = client.sess.connected;
        const int32_t localClient = client.sess.localClient;
        const uint16_t scriptPersId = client.sess.scriptPersId;
        const int32_t clientIndex = client.sess.cs.clientIndex;
        char netName[sizeof(client.sess.newnetname)];
        char stateName[sizeof(client.sess.cs.name)];
        std::memcpy(netName, client.sess.newnetname, sizeof(netName));
        std::memcpy(stateName, client.sess.cs.name, sizeof(stateName));

        // Detach the live handle before replacing the client block. The saved
        // handle was deliberately cleared and is rebound from its entity slot
        // only after the value snapshot has been copied back.
        client.useHoldEntity.setEnt(nullptr);
        std::memcpy(&client, &saved.value, sizeof(client));
        client.sess.connected = connected;
        client.sess.localClient = localClient;
        client.sess.scriptPersId = scriptPersId;
        client.sess.cs.clientIndex = clientIndex;
        std::memcpy(client.sess.newnetname, netName, sizeof(netName));
        std::memcpy(client.sess.cs.name, stateName, sizeof(stateName));
        client.persistantPowerup = saved.powerupEntity >= 0 ? &g_entities[saved.powerupEntity] : nullptr;
        client.useHoldEntity.setEnt(saved.useHoldEntity >= 0
            ? &g_entities[saved.useHoldEntity] : nullptr);
    }

    // Restore native AI, script vehicles, and view/animation state only after
    // Scr_LoadPre has rebuilt script objects and their string table.
    if (!RestorePathAndAI(aiState, restoreError)
        || !RestoreVehiclesAndTurrets(vehicleState, restoreError)
        || !RestoreEngineState(engineState, restoreError)
        || !RestorePresentation(presentationState, hudState, campaignConfigstrings,
            objectiveUi, restoreError)
        || !RestoreMemFileBlob(engineState.physicsWorld,
            [](MemoryFile *file) { Phys_ArchiveCampaignState(file); }, "physics-world", restoreError))
        return false;
    for (size_t cueIndex = 0; cueIndex < engineState.droppedWeaponCue.size(); ++cueIndex)
        level.droppedWeaponCue[cueIndex].setEnt(engineState.droppedWeaponCue[cueIndex] >= 0
            ? &g_entities[engineState.droppedWeaponCue[cueIndex]] : nullptr);
    restoreError.clear();
    return true;
    };

    // Follow the retail SP phase order: tear down native string ownership,
    // rebuild the VM graph, then reconnect native references against that VM.
    if (!scrcheckpoint::RestoreGameSystem(vmSection.payload, error,
        prepareNativeRestore, restoreNativeFixups))
        return false;

    // Rebuild the MP free list and relink saved world entities.
    level.firstFreeEnt = nullptr;
    level.lastFreeEnt = nullptr;
    for (int i = 0; i < level.num_entities; ++i)
    {
        gentity_s &entity = g_entities[i];
        if (entity.r.inuse)
        {
            entity.nextFree = nullptr;
            if (entity.r.linked)
                SV_LinkEntity(&entity);
            continue;
        }
        entity.nextFree = nullptr;
        if (!level.firstFreeEnt) level.firstFreeEnt = &entity;
        else level.lastFreeEnt->nextFree = &entity;
        level.lastFreeEnt = &entity;
    }
    if (level.lastFreeEnt) level.lastFreeEnt->nextFree = nullptr;
    SV_LocateGameData(g_entities, level.num_entities, sizeof(gentity_s), &level.clients->ps, sizeof(gclient_s));
    error.clear();
    return true;
}
