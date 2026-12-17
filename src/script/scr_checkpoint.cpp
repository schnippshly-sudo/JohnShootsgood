#include "scr_checkpoint.h"

#include "scr_main.h"
#include "scr_readwrite.h"
#include "scr_vm.h"
#include <universal/memfile.h>

#include "scr_main.h"
#include "scr_memorytree.h"
#include "scr_stringlist.h"
#include "scr_vm.h"
#include "scr_variable.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstring>
#include <limits>
#include <unordered_map>

namespace
{
    constexpr uint32_t kMagic = 0x314D5653; // SVM1
    constexpr uint16_t kVersion = 1;
    constexpr size_t kMaxSectionBytes = 16 * 1024 * 1024;
    constexpr uint32_t kMaxObjects = 200000;
    constexpr uint32_t kMaxValues = 1000000;
    constexpr uint32_t kMaxStackDepth = 32;

    class Encoder
    {
    public:
        bool WriteU8(uint8_t value) { return WriteBytes(&value, sizeof(value)); }
        bool WriteU16(uint16_t value) { return WriteBytes(&value, sizeof(value)); }
        bool WriteU32(uint32_t value) { return WriteBytes(&value, sizeof(value)); }
        bool WriteI32(int32_t value) { return WriteBytes(&value, sizeof(value)); }

        bool WriteBytes(const void *source, size_t size)
        {
            if (size > kMaxSectionBytes || data.size() > kMaxSectionBytes - size)
                return SetError("script VM section exceeds the 16 MiB bound");
            const auto *first = static_cast<const uint8_t *>(source);
            data.insert(data.end(), first, first + size);
            return true;
        }

        bool WriteText(const char *text, size_t size)
        {
            if (size > UINT32_MAX || !WriteU32(static_cast<uint32_t>(size)))
                return false;
            return WriteBytes(text, size);
        }

        bool SetError(const char *message)
        {
            if (error.empty())
                error = message;
            return false;
        }

        std::vector<uint8_t> data;
        std::string error;
    };

    class GraphEncoder
    {
    public:
        bool Run(const std::vector<uint32_t> &nativeRoots,
                 Encoder &out,
                 scrcheckpoint::CaptureStats &stats)
        {
            if (!Scr_IsCheckpointQuiescent())
                return out.SetError("script VM is not quiescent at a checkpoint boundary");

            if (!out.WriteU32(kMagic) || !out.WriteU16(kVersion) || !out.WriteU16(0))
                return false;

            std::vector<std::pair<uint16_t, uint32_t>> roots;
            AddRoot(1, scrVarPub.levelId, roots, out);
            AddRoot(2, scrVarPub.animId, roots, out);
            AddRoot(3, scrVarPub.timeArrayId, roots, out);
            AddRoot(4, scrVarPub.pauseArrayId, roots, out);
            AddRoot(5, scrVarPub.freeEntList, roots, out);

            // gameId is a child-list ID, not a parent object ID.
            const uint32_t gameChild = scrVarPub.gameId;
            if (!IsLiveChild(gameChild))
                return out.SetError("script game root is not a live child value");
            const auto &gameValue = scrVarGlob.variableList[VARIABLELIST_CHILD_BEGIN + gameChild];
            if ((gameValue.w.status & VAR_MASK) != VAR_POINTER)
                return out.SetError("script game root is not an object reference");
            AddRoot(6, gameValue.u.u.pointerValue, roots, out);

            for (uint16_t classNum = 0; classNum < CLASS_NUM_COUNT; ++classNum)
                AddRoot(static_cast<uint16_t>(16 + classNum), g_classMap[classNum].entArrayId, roots, out);

            if (nativeRoots.size() > UINT16_MAX)
                return out.SetError("too many native VM roots");
            for (size_t i = 0; i < nativeRoots.size(); ++i)
                AddRoot(static_cast<uint16_t>(32 + i), nativeRoots[i], roots, out);
            if (!out.error.empty())
                return false;

            if (!out.WriteU16(static_cast<uint16_t>(roots.size())))
                return false;
            for (const auto &[kind, objectId] : roots)
            {
                if (!out.WriteU16(kind) || !out.WriteU32(objectId))
                    return false;
            }

            const size_t objectCountOffset = out.data.size();
            if (!out.WriteU32(0))
                return false;
            for (size_t i = 0; i < objectIds.size(); ++i)
                if (!WriteObject(objectIds[i], out))
                    return false;
            if (objectIds.size() > kMaxObjects)
                return out.SetError("script VM object graph exceeds its object bound");

            const uint32_t objectCount = static_cast<uint32_t>(objectIds.size());
            std::memcpy(out.data.data() + objectCountOffset, &objectCount, sizeof(objectCount));
            stats.objectCount = objectCount;
            stats.valueCount = valueCount;
            stats.threadCount = threadCount;
            return true;
        }

    private:
        static bool IsLiveChild(uint32_t id)
        {
            return id > 0 && id < VARIABLELIST_CHILD_SIZE
                && (scrVarGlob.variableList[VARIABLELIST_CHILD_BEGIN + id].w.status & VAR_STAT_MASK)
                    == VAR_STAT_EXTERNAL;
        }

        static bool IsLiveObject(uint32_t id)
        {
            return id > 0 && id < VARIABLELIST_PARENT_SIZE
                && (scrVarGlob.variableList[VARIABLELIST_PARENT_BEGIN + id].w.status & VAR_STAT_MASK)
                    == VAR_STAT_EXTERNAL;
        }

        void AddRoot(uint16_t kind, uint32_t objectId,
                     std::vector<std::pair<uint16_t, uint32_t>> &roots, Encoder &out)
        {
            if (!objectId)
                return;
            if (!IsLiveObject(objectId))
            {
                out.SetError("checkpoint root references a non-live script object");
                return;
            }
            uint32_t archiveId;
            if (!AddObject(objectId, archiveId, out))
                return;
            roots.emplace_back(kind, archiveId);
        }

        bool AddObject(uint32_t runtimeId, uint32_t &archiveId, Encoder &out)
        {
            if (!IsLiveObject(runtimeId))
                return out.SetError("script object reference is outside the live object pool");
            const auto found = objectMap.find(runtimeId);
            if (found != objectMap.end())
            {
                archiveId = found->second;
                return true;
            }
            if (objectIds.size() >= kMaxObjects)
                return out.SetError("script VM object graph exceeds its object bound");
            archiveId = static_cast<uint32_t>(objectIds.size() + 1);
            objectMap.emplace(runtimeId, archiveId);
            objectIds.push_back(runtimeId);
            return true;
        }

        bool WriteString(uint32_t stringId, Encoder &out)
        {
            if (!stringId || stringId >= SL_MAX_STRING_INDEX)
                return out.SetError("VM string handle is invalid");
            RefString *ref = GetRefString(stringId);
            const size_t capacity = MT_GetAllocationCapacity(ref, MT_TYPE_SCRIPT_STRING);
            if (capacity < offsetof(RefString, str) + 1 || !ref->refCount)
                return out.SetError("VM string allocation is unavailable");
            size_t length = static_cast<uint8_t>(ref->byteLen - 1);
            while (length < capacity - offsetof(RefString, str)
                   && ref->str[length] != '\0')
                length += 256;
            const size_t maxLength = capacity - offsetof(RefString, str);
            if (length >= maxLength || ref->str[length] != '\0')
                return out.SetError("VM string length exceeds its live allocation");
            return out.WriteText(ref->str, length);
        }

        bool WriteCodePos(const char *position, Encoder &out)
        {
            int32_t offset;
            if (!Scr_TryEncodeCodePos(position, offset))
                return out.SetError("VM code position is outside the loaded script program");
            return out.WriteI32(offset);
        }

        bool WriteValue(Vartype_t type, const VariableUnion &value, Encoder &out,
                        uint32_t stackDepth = 0)
        {
            if (++valueCount > kMaxValues)
                return out.SetError("script VM values exceed their traversal bound");
            if (!out.WriteU8(static_cast<uint8_t>(type)))
                return false;
            switch (type)
            {
            case VAR_UNDEFINED:
            case VAR_PRECODEPOS:
                return true;
            case VAR_POINTER:
            {
                uint32_t archiveId;
                return AddObject(value.pointerValue, archiveId, out) && out.WriteU32(archiveId);
            }
            case VAR_STRING:
            case VAR_ISTRING:
                return WriteString(value.stringValue, out);
            case VAR_VECTOR:
            {
                if (!value.vectorValue)
                    return out.SetError("VM vector reference is null");
                const auto *vectorBytes = reinterpret_cast<const uint8_t *>(value.vectorValue);
                const auto *vector = reinterpret_cast<const RefVector *>(vectorBytes - offsetof(RefVector, vec));
                const size_t capacity = MT_GetAllocationCapacity(vector, MT_TYPE_VECTOR);
                if (!vector || capacity < offsetof(RefVector, vec) + sizeof(float) * 3
                    || !vector->refCount)
                    return out.SetError("VM vector allocation is unavailable");
                return out.WriteBytes(vector->vec, sizeof(float) * 3);
            }
            case VAR_FLOAT:
            case VAR_INTEGER:
            case VAR_ANIMATION:
                return out.WriteU32(static_cast<uint32_t>(value.intValue));
            case VAR_CODEPOS:
            case VAR_FUNCTION:
                return WriteCodePos(value.codePosValue, out);
            case VAR_STACK:
                return WriteStack(value.stackValue, out, stackDepth + 1);
            default:
                return out.SetError("unsupported script VM value type in checkpoint graph");
            }
        }

        bool WriteStack(const VariableStackBuffer *stack, Encoder &out, uint32_t depth)
        {
            if (!stack || depth > kMaxStackDepth)
                return out.SetError("VM stack is missing or nested too deeply");
            const size_t capacity = MT_GetAllocationCapacity(stack, MT_TYPE_THREAD);
            const size_t headerBytes = offsetof(VariableStackBuffer, buf);
            const size_t neededBytes = headerBytes
                + size_t(stack->size) * SCR_VARIABLE_STACK_RECORD_SIZE;
            if (capacity < headerBytes || stack->bufLen < neededBytes || neededBytes > capacity)
                return out.SetError("VM stack size exceeds its live allocation");
            uint32_t localId;
            if (!AddObject(stack->localId, localId, out))
                return false;
            if (!WriteCodePos(stack->pos, out) || !out.WriteU32(localId)
                || !out.WriteU8(stack->time) || !out.WriteU16(stack->size))
                return false;
            for (uint16_t i = 0; i < stack->size; ++i)
            {
                Vartype_t type;
                VariableUnion value;
                Scr_ReadVariableStackRecord(stack, i, type, value);
                if (!WriteValue(type, value, out, depth))
                    return false;
            }
            return true;
        }

        bool WriteParentPayload(uint32_t runtimeId, uint32_t type, Encoder &out)
        {
            const auto &entry = scrVarGlob.variableList[VARIABLELIST_PARENT_BEGIN + runtimeId];
            switch (type)
            {
            case VAR_THREAD:
            case VAR_NOTIFY_THREAD:
            case VAR_TIME_THREAD:
            case VAR_CHILD_THREAD:
            case VAR_DEAD_THREAD:
            {
                uint32_t selfId;
                if (!AddObject(entry.u.o.u.self, selfId, out) || !out.WriteU32(selfId))
                    return false;
                if (type == VAR_NOTIFY_THREAD)
                {
                    const uint32_t notifyName = (entry.w.status >> VAR_NAME_BITS) & 0xFFFF;
                    if (notifyName && !WriteString(notifyName, out))
                        return false;
                    if (!notifyName && !out.WriteU32(UINT32_MAX))
                        return false;
                }
                if (type == VAR_TIME_THREAD && !out.WriteU32(entry.w.waitTime & 0xFFFFFF))
                    return false;
                if (type == VAR_CHILD_THREAD)
                {
                    uint32_t parentId;
                    if (!AddObject(entry.w.parentLocalId, parentId, out) || !out.WriteU32(parentId))
                        return false;
                }
                if (type == VAR_DEAD_THREAD && !out.WriteU32(entry.u.o.u.nextEntId))
                    return false;
                ++threadCount;
                return true;
            }
            case VAR_DEAD_ENTITY:
            {
                uint32_t nextId = 0;
                if (entry.u.o.u.nextEntId && !AddObject(entry.u.o.u.nextEntId, nextId, out))
                    return false;
                return out.WriteU32(nextId);
            }
            case VAR_ENTITY:
                return out.WriteU32(entry.w.classnum >> VAR_NAME_BITS)
                    && out.WriteU32(entry.u.o.u.entnum);
            case VAR_OBJECT:
            case VAR_ARRAY:
                return true;
            default:
                return out.SetError("unsupported script VM object type in checkpoint graph");
            }
        }

        bool WriteChildValue(const VariableValueInternal &entry, Encoder &out)
        {
            const uint32_t type = entry.w.status & VAR_MASK;
            VariableUnion value;
            value.intValue = entry.u.u.intValue;
            if (type >= VAR_THREAD)
            {
                uint32_t archiveId;
                if (!AddObject(entry.u.u.pointerValue, archiveId, out)
                    || !out.WriteU8(static_cast<uint8_t>(VAR_POINTER)) || !out.WriteU32(archiveId))
                    return false;
                return true;
            }
            return WriteValue(static_cast<Vartype_t>(type), value, out);
        }

        bool WriteObject(uint32_t runtimeId, Encoder &out)
        {
            const auto &object = scrVarGlob.variableList[VARIABLELIST_PARENT_BEGIN + runtimeId];
            const uint32_t type = object.w.status & VAR_MASK;
            if (type < VAR_THREAD || type > VAR_ENDON_LIST)
                return out.SetError("script object has an invalid runtime type");
            if (!out.WriteU32(objectMap[runtimeId]) || !out.WriteU8(static_cast<uint8_t>(type))
                || !WriteParentPayload(runtimeId, type, out))
                return false;

            const size_t childCountOffset = out.data.size();
            if (!out.WriteU32(0))
                return false;
            uint32_t childCount = 0;
            uint32_t childId = object.nextSibling;
            uint32_t visited = 0;
            while (childId)
            {
                if (++visited > kMaxValues || !IsLiveChild(childId))
                    return out.SetError("script object child chain is invalid or cyclic");
                const auto &child = scrVarGlob.variableList[VARIABLELIST_CHILD_BEGIN + childId];
                const uint32_t name = child.w.status >> VAR_NAME_BITS;
                VariableValue key = Scr_GetArrayIndexValue(name);
                if (!out.WriteU8(static_cast<uint8_t>(key.type)))
                    return false;
                if (key.type == VAR_STRING)
                {
                    if (!WriteString(key.u.stringValue, out))
                        return false;
                }
                else if (key.type == VAR_POINTER)
                {
                    uint32_t keyObject;
                    if (!AddObject(key.u.pointerValue, keyObject, out) || !out.WriteU32(keyObject))
                        return false;
                }
                else if (!out.WriteU32(static_cast<uint32_t>(key.u.intValue)))
                    return false;
                if (!WriteChildValue(child, out))
                    return false;
                ++childCount;

                const uint32_t hashIndex = child.nextSibling;
                if (!hashIndex)
                    childId = 0;
                else
                {
                    if (hashIndex >= VARIABLELIST_CHILD_SIZE)
                        return out.SetError("script object sibling hash index is invalid");
                    childId = scrVarGlob.variableList[VARIABLELIST_CHILD_BEGIN + hashIndex].hash.id;
                }
            }
            std::memcpy(out.data.data() + childCountOffset, &childCount, sizeof(childCount));
            return true;
        }

        std::unordered_map<uint32_t, uint32_t> objectMap;
        std::vector<uint32_t> objectIds;
        uint32_t valueCount = 0;
        uint32_t threadCount = 0;
    };
}

namespace scrcheckpoint
{
    namespace
    {
        constexpr std::array<uint8_t, 4> GameSystemMagic = {'S', 'V', 'M', '2'};
        constexpr uint16_t GameSystemVersion = 1;
        constexpr size_t GameSystemHeaderSize = 8;
        constexpr size_t GameSystemBufferSize = 32u * 1024u * 1024u;

        void WriteU16(std::vector<uint8_t> &out, uint16_t value)
        {
            out.push_back(static_cast<uint8_t>(value));
            out.push_back(static_cast<uint8_t>(value >> 8));
        }
    }

    bool Capture(const std::vector<uint32_t> &nativeRoots,
                 std::vector<uint8_t> &section,
                 CaptureStats &stats,
                 std::string &error)
    {
        Encoder encoder;
        GraphEncoder graph;
        CaptureStats captured;
        if (!graph.Run(nativeRoots, encoder, captured))
        {
            error = encoder.error.empty() ? "script VM capture failed" : encoder.error;
            return false;
        }
        section.swap(encoder.data);
        stats = captured;
        error.clear();
        return true;
    }

    bool CaptureGameSystem(std::vector<uint8_t> &section, std::string &error,
        const std::function<bool(std::string &)> &captureNativeState)
    {
        if (!Scr_IsCheckpointQuiescent())
        {
            error = "script VM is not quiescent at a save boundary";
            return false;
        }

        std::vector<uint8_t> buffer(GameSystemBufferSize);
        MemoryFile memFile{};
        MemFile_InitForWriting(&memFile, static_cast<int>(buffer.size()), buffer.data(), false, false);

        bool savePreActive = false;
        Scr_SaveSource(&memFile);
        Scr_SavePre(1);
        savePreActive = true;
        if (captureNativeState && !captureNativeState(error))
        {
            Scr_SaveShutdown(false);
            MemFile_Shutdown(&memFile);
            if (error.empty()) error = "native campaign save augmentation failed";
            return false;
        }
        Scr_SavePost(&memFile);
        Scr_SaveShutdown(true);
        savePreActive = false;

        const int used = MemFile_GetUsedSize(&memFile);
        const bool overflow = memFile.memoryOverflow || used <= 0
            || static_cast<size_t>(used) > buffer.size();
        MemFile_Shutdown(&memFile);
        if (savePreActive)
            Scr_SaveShutdown(false);
        if (overflow)
        {
            error = "script VM save exceeded the 32 MiB checkpoint section limit";
            return false;
        }

        std::vector<uint8_t> encoded;
        encoded.reserve(GameSystemHeaderSize + static_cast<size_t>(used));
        encoded.insert(encoded.end(), GameSystemMagic.begin(), GameSystemMagic.end());
        WriteU16(encoded, GameSystemVersion);
        WriteU16(encoded, static_cast<uint16_t>(sizeof(void *) * 8));
        encoded.insert(encoded.end(), buffer.begin(), buffer.begin() + used);
        section.swap(encoded);
        error.clear();
        return true;
    }

    bool RestoreGameSystem(std::span<const uint8_t> section, std::string &error,
        const std::function<bool(std::string &)> &prepareNativeRestore,
        const std::function<bool(std::string &)> &restoreNativeFixups)
    {
        if (section.size() <= GameSystemHeaderSize || section.size() > GameSystemBufferSize + GameSystemHeaderSize
            || !std::equal(GameSystemMagic.begin(), GameSystemMagic.end(), section.begin()))
        {
            error = "script VM checkpoint section has an invalid header or size";
            return false;
        }

        const uint16_t version = static_cast<uint16_t>(section[4] | (uint16_t(section[5]) << 8));
        const uint16_t pointerBits = static_cast<uint16_t>(section[6] | (uint16_t(section[7]) << 8));
        if (version != GameSystemVersion || pointerBits != sizeof(void *) * 8)
        {
            error = "script VM checkpoint format does not match this runtime";
            return false;
        }

        const size_t payloadSize = section.size() - GameSystemHeaderSize;
        auto *payload = const_cast<uint8_t *>(section.data() + GameSystemHeaderSize);
        MemoryFile memFile{};
        MemFile_InitForReading(&memFile, static_cast<int>(payloadSize), payload, false);

        // The SP loader tears down native entity fields while the old string
        // table is still live, then shuts down the old VM before rebuilding it.
        if (prepareNativeRestore && !prepareNativeRestore(error))
        {
            error = error.empty() ? "native campaign pre-restore failed" : error;
            return false;
        }
        // This follows G_LoadMainState: discard the old game VM, then rebuild
        // its object IDs, code positions and suspended stacks from the image.
        Scr_ShutdownSystem(1, 1);
        uint8_t developer = 0;
        uint8_t developerScript = 0;
        MemFile_ReadData(&memFile, 1, &developer);
        MemFile_ReadData(&memFile, 1, &developerScript);
        if (memFile.memoryOverflow || developer > 1 || developerScript > 1)
        {
            MemFile_Shutdown(&memFile);
            error = "script VM checkpoint flags are invalid";
            return false;
        }

        scrVarPub.developer = developer;
        scrVarPub.developer_script = developerScript;
        Scr_LoadPre(1, &memFile);
        if (!memFile.memoryOverflow && restoreNativeFixups && !restoreNativeFixups(error))
        {
            MemFile_Shutdown(&memFile);
            if (error.empty()) error = "native campaign load fixups failed";
            return false;
        }
        if (memFile.memoryOverflow || MemFile_GetUsedSize(&memFile) != static_cast<int>(payloadSize))
        {
            MemFile_Shutdown(&memFile);
            error = "script VM checkpoint payload was truncated or not fully consumed";
            return false;
        }
        Scr_LoadShutdown();
        MemFile_Shutdown(&memFile);
        error.clear();
        return true;
    }
}
