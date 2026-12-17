#include "db_t5_oat_provider.h"

// OAT and the engine both declare a global XBlock. Keep OAT's spelling local.
#define XBlock T5OatZoneBlock
#include "Game/IGame.h"
#include "Game/T5/T5.h"
#include "Pool/XAssetInfo.h"
#include "Zone/Zone.h"
#include "Zone/ZoneRegistry.h"
#include "ZoneLoading.h"
#undef XBlock

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>
#include <Wincrypt.h>

#if defined(KISAK_UNIFIED_T5_PROVIDER)
#include <gfx_d3d/r_init.h>
#include <qcommon/cmd.h>
#include <qcommon/qcommon.h>
#endif

#include <algorithm>
#include <array>
#include <chrono>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <limits>
#include <map>
#include <mutex>
#include <set>
#include <sstream>
#include <shared_mutex>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include <zlib/zlib.h>

namespace
{
    using Clock = std::chrono::steady_clock;
    namespace fs = std::filesystem;
    constexpr uint32_t kT5FastfileVersion = 473;
    constexpr uint64_t kMaximumValidatedElements = 64ull * 1024ull * 1024ull;

    bool IsReadableRange(const void *pointer, const size_t bytes)
    {
        if (bytes == 0)
            return true;
        if (!pointer)
            return false;
        const auto begin = reinterpret_cast<uintptr_t>(pointer);
        if (bytes > std::numeric_limits<uintptr_t>::max() - begin)
            return false;
        const auto end = begin + bytes;
        auto current = begin;
        while (current < end)
        {
            MEMORY_BASIC_INFORMATION memory{};
            if (VirtualQuery(reinterpret_cast<const void *>(current), &memory, sizeof(memory)) != sizeof(memory))
                return false;
            if (memory.State != MEM_COMMIT || (memory.Protect & (PAGE_NOACCESS | PAGE_GUARD)) != 0)
                return false;
            const DWORD protection = memory.Protect & 0xff;
            const bool readable = protection == PAGE_READONLY || protection == PAGE_READWRITE ||
                                  protection == PAGE_WRITECOPY || protection == PAGE_EXECUTE_READ ||
                                  protection == PAGE_EXECUTE_READWRITE || protection == PAGE_EXECUTE_WRITECOPY;
            if (!readable)
                return false;
            const auto regionBegin = reinterpret_cast<uintptr_t>(memory.BaseAddress);
            if (memory.RegionSize > std::numeric_limits<uintptr_t>::max() - regionBegin)
                return false;
            const auto regionEnd = regionBegin + memory.RegionSize;
            if (regionEnd <= current)
                return false;
            current = std::min(end, regionEnd);
        }
        return true;
    }

    bool IsReadableArray(const void *pointer, const uint64_t count, const size_t elementSize)
    {
        if (count == 0)
            return true;
        if (count > kMaximumValidatedElements || elementSize == 0 ||
            count > std::numeric_limits<size_t>::max() / elementSize)
            return false;
        return IsReadableRange(pointer, static_cast<size_t>(count) * elementSize);
    }

    bool ReadCString(const char *pointer, std::string &value, const size_t maxLength = 4096)
    {
        value.clear();
        if (!pointer)
            return false;
        for (size_t i = 0; i < maxLength; ++i)
        {
            if (!IsReadableRange(pointer + i, 1))
                return false;
            if (pointer[i] == '\0')
                return true;
            value.push_back(pointer[i]);
        }
        return false;
    }

    std::string FormatPath(const fs::path &path)
    {
        return path.lexically_normal().string();
    }

    bool HashFileSha256(const std::string &path, std::string &hash, std::string &error)
    {
        HCRYPTPROV provider = 0;
        HCRYPTHASH cryptoHash = 0;
        if (!CryptAcquireContextA(&provider, nullptr, nullptr, PROV_RSA_AES, CRYPT_VERIFYCONTEXT))
        {
            error = "CryptAcquireContext failed with Win32 error " + std::to_string(GetLastError());
            return false;
        }
        if (!CryptCreateHash(provider, CALG_SHA_256, 0, 0, &cryptoHash))
        {
            error = "CryptCreateHash(SHA-256) failed with Win32 error " + std::to_string(GetLastError());
            CryptReleaseContext(provider, 0);
            return false;
        }
        std::ifstream input(path, std::ios::binary);
        if (!input)
        {
            error = "Could not open fastfile for hashing: " + path;
            CryptDestroyHash(cryptoHash);
            CryptReleaseContext(provider, 0);
            return false;
        }
        std::array<char, 1 << 16> buffer{};
        while (input)
        {
            input.read(buffer.data(), static_cast<std::streamsize>(buffer.size()));
            const auto readBytes = input.gcount();
            if (readBytes > 0 && !CryptHashData(cryptoHash,
                                                reinterpret_cast<const BYTE *>(buffer.data()),
                                                static_cast<DWORD>(readBytes),
                                                0))
            {
                error = "CryptHashData failed with Win32 error " + std::to_string(GetLastError());
                input.close();
                CryptDestroyHash(cryptoHash);
                CryptReleaseContext(provider, 0);
                return false;
            }
        }
        if (!input.eof())
        {
            error = "Read failed while hashing fastfile: " + path;
            input.close();
            CryptDestroyHash(cryptoHash);
            CryptReleaseContext(provider, 0);
            return false;
        }
        std::array<BYTE, 32> digest{};
        DWORD digestBytes = static_cast<DWORD>(digest.size());
        const bool gotDigest = CryptGetHashParam(cryptoHash, HP_HASHVAL, digest.data(), &digestBytes, 0) != FALSE;
        CryptDestroyHash(cryptoHash);
        CryptReleaseContext(provider, 0);
        if (!gotDigest || digestBytes != digest.size())
        {
            error = "Could not read the SHA-256 digest for " + path;
            return false;
        }
        std::ostringstream output;
        output << std::uppercase << std::hex << std::setfill('0');
        for (const BYTE byte : digest)
            output << std::setw(2) << static_cast<unsigned>(byte);
        hash = output.str();
        return true;
    }

    bool ReadFastfileHeader(const std::string &path, std::string &magic, uint32_t &version, std::string &error)
    {
        std::ifstream input(path, std::ios::binary);
        std::array<uint8_t, 12> header{};
        if (!input.is_open() || !input.read(reinterpret_cast<char *>(header.data()),
                                            static_cast<std::streamsize>(header.size())))
        {
            error = "Could not read the 12-byte fastfile header from " + path;
            return false;
        }
        magic.assign(reinterpret_cast<const char *>(header.data()), 8);
        version = static_cast<uint32_t>(header[8]) |
                  (static_cast<uint32_t>(header[9]) << 8) |
                  (static_cast<uint32_t>(header[10]) << 16) |
                  (static_cast<uint32_t>(header[11]) << 24);
        return true;
    }

    std::string NormalizeNamespace(std::string value)
    {
        const auto first = value.find_first_not_of(" \t\r\n");
        if (first == std::string::npos)
            return {};
        const auto last = value.find_last_not_of(" \t\r\n");
        value = value.substr(first, last - first + 1);
        std::ranges::transform(value, value.begin(), [](const unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return value;
    }

    std::vector<fs::path> SteamLibraryRoots()
    {
        std::vector<fs::path> roots;
        char steamPath[MAX_PATH]{};
        DWORD steamPathLength = sizeof(steamPath);
        const auto status = RegGetValueA(HKEY_CURRENT_USER,
                                         "Software\\Valve\\Steam",
                                         "SteamPath",
                                         RRF_RT_REG_SZ,
                                         nullptr,
                                         steamPath,
                                         &steamPathLength);
        if (status == ERROR_SUCCESS && steamPath[0] != '\0')
        {
            std::string root(steamPath);
            std::ranges::replace(root, '/', '\\');
            roots.emplace_back(root);
            std::ifstream libraries(fs::path(root) / "steamapps" / "libraryfolders.vdf");
            std::string line;
            while (std::getline(libraries, line))
            {
                const auto key = line.find("\"path\"");
                if (key == std::string::npos)
                    continue;
                const auto start = line.find('"', key + 6);
                if (start == std::string::npos)
                    continue;
                const auto end = line.find('"', start + 1);
                if (end == std::string::npos)
                    continue;
                std::string library = line.substr(start + 1, end - start - 1);
                std::string unescaped;
                unescaped.reserve(library.size());
                for (size_t i = 0; i < library.size(); ++i)
                {
                    if (library[i] == '\\' && i + 1 < library.size() && library[i + 1] == '\\')
                        ++i;
                    unescaped.push_back(library[i]);
                }
                roots.emplace_back(unescaped);
            }
        }
        char programFiles[MAX_PATH]{};
        DWORD length = GetEnvironmentVariableA("ProgramFiles(x86)", programFiles, MAX_PATH);
        if (length > 0 && length < MAX_PATH)
            roots.emplace_back(fs::path(programFiles) / "Steam");
        length = GetEnvironmentVariableA("ProgramFiles", programFiles, MAX_PATH);
        if (length > 0 && length < MAX_PATH)
            roots.emplace_back(fs::path(programFiles) / "Steam");

        std::vector<fs::path> unique;
        for (const auto &root : roots)
        {
            const auto formatted = FormatPath(root);
            if (std::ranges::none_of(unique, [&formatted](const fs::path &other)
                                     { return _stricmp(FormatPath(other).c_str(), formatted.c_str()) == 0; }))
                unique.push_back(root);
        }
        return unique;
    }

    struct OwnedZone
    {
        std::shared_ptr<Zone> zone;
        DBT5ZoneRecord record;
    };

    struct LoadedCandidate
    {
        std::shared_ptr<Zone> zone;
        DBT5ZoneRecord record;
    };

    bool IsZoneAssetsReadable(const Zone &zone)
    {
        for (auto it = zone.m_pools.begin(); it != zone.m_pools.end(); ++it)
        {
            if (!IsReadableRange(*it, sizeof(XAssetInfoGeneric)))
                return false;
        }
        return true;
    }
}

bool DBLogicalAssetIdentity::operator==(const DBLogicalAssetIdentity &other) const
{
    return generation == other.generation &&
           generationAssetType == other.generationAssetType &&
           normalizedName == other.normalizedName;
}

struct DBT5OatAssetProvider::Impl
{
    struct ZoneSet
    {
        std::vector<std::shared_ptr<OwnedZone>> zones;
    };

    mutable std::shared_mutex mutex;
    std::unordered_map<std::string, ZoneSet> nameSpaces;
    uint64_t nextZoneId = 1;
    uint64_t nextOwnerToken = 1;
    uint64_t nextLoadSequence = 1;

    bool ReadZone(const std::string &nameSpace,
                  const std::string &path,
                  const int priority,
                  LoadedCandidate &loaded,
                  std::string &error)
    {
        std::string magic;
        uint32_t diskVersion = 0;
        if (!ReadFastfileHeader(path, magic, diskVersion, error))
            return false;
        if (magic != "IWffu100")
        {
            error = "Unsupported fastfile magic in " + path + ". Expected the retail PC IWffu100 header.";
            return false;
        }
        if (diskVersion != kT5FastfileVersion)
        {
            error = "Unsupported T5 fastfile header version " + std::to_string(diskVersion) + " in " + path +
                    ". This provider accepts original unsigned PC v473 zones only.";
            return false;
        }
        std::string hash;
        if (!HashFileSha256(path, hash, error))
            return false;
        const auto start = Clock::now();
        auto result = ZoneLoading::LoadZone(path, std::nullopt);
        if (!result)
        {
            error = result.error();
            return false;
        }
        auto zone = std::move(*result);
        if (!zone)
        {
            error = "OpenAssetTools returned an empty zone for " + path;
            return false;
        }
        if (zone->m_game_id != GameId::T5)
        {
            error = "Unsupported game generation in fastfile " + path + ". The provider accepts T5 only.";
            return false;
        }
        if (!IsZoneAssetsReadable(*zone))
        {
            error = "OAT returned an unreadable asset-info record in " + path;
            return false;
        }

        loaded.zone = std::shared_ptr<Zone>(std::move(zone));
        loaded.record.nameSpace = nameSpace;
        loaded.record.zoneName = loaded.zone->m_name;
        loaded.record.sourcePath = FormatPath(fs::path(path));
        loaded.record.sha256 = std::move(hash);
        // The active OAT T5 ZoneLoader does not populate Zone::m_version. The
        // validated little-endian version comes from the retail disk header.
        loaded.record.formatVersion = diskVersion;
        loaded.record.providerPriority = priority;
        loaded.record.assetCount = loaded.zone->m_pools.GetTotalAssetCount();
        loaded.record.loadMilliseconds = std::chrono::duration<double, std::milli>(Clock::now() - start).count();
        for (auto it = loaded.zone->m_pools.begin(); it != loaded.zone->m_pools.end(); ++it)
        {
            const auto *asset = *it;
            if (asset->IsReference())
                ++loaded.record.referenceOnlyCount;
            loaded.record.directDependencyCount += asset->m_dependencies.size();
            loaded.record.indirectReferenceCount += asset->m_indirect_asset_references.size();
        }
        error.clear();
        return true;
    }

    std::shared_ptr<OwnedZone> MakeOwner(LoadedCandidate &&candidate)
    {
        auto owner = std::make_shared<OwnedZone>();
        owner->zone = std::move(candidate.zone);
        owner->record = std::move(candidate.record);
        owner->record.zoneId = nextZoneId++;
        owner->record.ownerToken = nextOwnerToken++;
        owner->record.lifetimeRevision = owner->record.ownerToken;
        owner->record.loadSequence = nextLoadSequence++;
        return owner;
    }

    void CommitCandidates(const std::string &nameSpace, std::vector<LoadedCandidate> &candidates)
    {
        std::unique_lock lock(mutex);
        auto &set = nameSpaces[nameSpace];
        for (auto &candidate : candidates)
        {
            auto owner = MakeOwner(std::move(candidate));
            owner->record.nameSpace = nameSpace;
            set.zones.emplace_back(std::move(owner));
        }
    }

    std::shared_ptr<OwnedZone> FindZoneById(const uint64_t zoneId) const
    {
        std::shared_lock lock(mutex);
        for (const auto &[nameSpace, set] : nameSpaces)
        {
            (void)nameSpace;
            for (const auto &zone : set.zones)
            {
                if (zone->record.zoneId == zoneId)
                    return zone;
            }
        }
        return nullptr;
    }

    std::vector<std::shared_ptr<OwnedZone>> ZonesForNamespace(const std::string &nameSpace) const
    {
        const auto normalized = NormalizeNamespace(nameSpace);
        std::shared_lock lock(mutex);
        const auto found = nameSpaces.find(normalized);
        return found == nameSpaces.end() ? std::vector<std::shared_ptr<OwnedZone>>{} : found->second.zones;
    }
};

DBT5OatAssetProvider::DBT5OatAssetProvider()
    : m_impl(std::make_unique<Impl>())
{
}

DBT5OatAssetProvider::~DBT5OatAssetProvider() = default;

std::string DBT5OatAssetProvider::NormalizeAssetName(std::string name)
{
    const auto first = name.find_first_not_of(" \t\r\n");
    if (first == std::string::npos)
        return {};
    const auto last = name.find_last_not_of(" \t\r\n");
    name = name.substr(first, last - first + 1);
    std::ranges::transform(name, name.begin(), [](const unsigned char c) { return static_cast<char>(std::tolower(c)); });
    std::ranges::replace(name, '\\', '/');
    return name;
}

const char *DBT5OatAssetProvider::AssetTypeName(const uint32_t type)
{
    if (type >= static_cast<uint32_t>(T5::ASSET_TYPE_COUNT))
        return "unknown_t5_type";
    switch (static_cast<T5::XAssetType>(type))
    {
    case T5::ASSET_TYPE_XMODELPIECES: return "xmodelpieces";
    case T5::ASSET_TYPE_PHYSPRESET: return "physpreset";
    case T5::ASSET_TYPE_PHYSCONSTRAINTS: return "physconstraints";
    case T5::ASSET_TYPE_DESTRUCTIBLEDEF: return "destructibledef";
    case T5::ASSET_TYPE_XANIMPARTS: return "xanimparts";
    case T5::ASSET_TYPE_XMODEL: return "xmodel";
    case T5::ASSET_TYPE_MATERIAL: return "material";
    case T5::ASSET_TYPE_TECHNIQUE_SET: return "materialtechniqueset";
    case T5::ASSET_TYPE_IMAGE: return "gfximage";
    case T5::ASSET_TYPE_SOUND: return "sound";
    case T5::ASSET_TYPE_SOUND_PATCH: return "sound_patch";
    case T5::ASSET_TYPE_CLIPMAP: return "clipmap";
    case T5::ASSET_TYPE_CLIPMAP_PVS: return "clipmap_pvs";
    case T5::ASSET_TYPE_COMWORLD: return "comworld";
    case T5::ASSET_TYPE_GAMEWORLD_SP: return "gameworld_sp";
    case T5::ASSET_TYPE_GAMEWORLD_MP: return "gameworld_mp";
    case T5::ASSET_TYPE_MAP_ENTS: return "mapents";
    case T5::ASSET_TYPE_GFXWORLD: return "gfxworld";
    case T5::ASSET_TYPE_LIGHT_DEF: return "lightdef";
    case T5::ASSET_TYPE_UI_MAP: return "ui_map";
    case T5::ASSET_TYPE_FONT: return "font";
    case T5::ASSET_TYPE_MENULIST: return "menulist";
    case T5::ASSET_TYPE_MENU: return "menu";
    case T5::ASSET_TYPE_LOCALIZE_ENTRY: return "localize";
    case T5::ASSET_TYPE_WEAPON: return "weapon";
    case T5::ASSET_TYPE_WEAPONDEF: return "weapondef";
    case T5::ASSET_TYPE_WEAPON_VARIANT: return "weapon_variant";
    case T5::ASSET_TYPE_SNDDRIVER_GLOBALS: return "snddriver_globals";
    case T5::ASSET_TYPE_FX: return "fx";
    case T5::ASSET_TYPE_IMPACT_FX: return "impact_fx";
    case T5::ASSET_TYPE_AITYPE: return "aitype";
    case T5::ASSET_TYPE_MPTYPE: return "mptype";
    case T5::ASSET_TYPE_MPBODY: return "mpbody";
    case T5::ASSET_TYPE_MPHEAD: return "mphead";
    case T5::ASSET_TYPE_CHARACTER: return "character";
    case T5::ASSET_TYPE_XMODELALIAS: return "xmodelalias";
    case T5::ASSET_TYPE_RAWFILE: return "rawfile";
    case T5::ASSET_TYPE_STRINGTABLE: return "stringtable";
    case T5::ASSET_TYPE_PACK_INDEX: return "pack_index";
    case T5::ASSET_TYPE_XGLOBALS: return "xglobals";
    case T5::ASSET_TYPE_DDL: return "ddl";
    case T5::ASSET_TYPE_GLASSES: return "glasses";
    case T5::ASSET_TYPE_EMBLEMSET: return "emblemset";
    default: return "unknown_t5_type";
    }
}

bool DBT5OatAssetProvider::ValidateInstallation(const std::string &installRoot, std::string &error) const
{
    std::error_code ec;
    const fs::path root = fs::weakly_canonical(fs::path(installRoot), ec);
    if (ec || !fs::is_directory(root, ec))
    {
        error = "BO1 install directory does not exist: " + installRoot;
        return false;
    }
    const fs::path common = root / "zone" / "Common";
    for (const auto *required : {"common_mp.ff", "code_pre_gfx_mp.ff",
                                 "code_post_gfx_mp.ff", "patch_mp.ff"})
    {
        if (!fs::is_regular_file(common / required, ec))
        {
            error = "BO1 installation is missing " + FormatPath(common / required);
            return false;
        }
    }
    error.clear();
    return true;
}

bool DBT5OatAssetProvider::DiscoverInstallation(std::string &installRoot, std::string &error) const
{
    const char *configured = std::getenv("JSG_T5_INSTALL_PATH");
    if (configured && *configured)
    {
        if (ValidateInstallation(configured, error))
        {
            installRoot = FormatPath(fs::path(configured));
            return true;
        }
    }
    for (const auto &steamRoot : SteamLibraryRoots())
    {
        const fs::path candidate = steamRoot / "steamapps" / "common" / "Call of Duty Black Ops";
        if (ValidateInstallation(FormatPath(candidate), error))
        {
            installRoot = FormatPath(candidate);
            return true;
        }
    }
    error = "No configured Steam library contains the BO1 Nuketown and common MP fastfiles.";
    return false;
}

bool DBT5OatAssetProvider::LoadZone(const std::string &nameSpace,
                                    const std::string &fastfilePath,
                                    const int providerPriority,
                                    DBT5ZoneRecord &loaded,
                                    std::string &error)
{
    const auto normalizedNamespace = NormalizeNamespace(nameSpace);
    if (normalizedNamespace.empty())
    {
        error = "A non-empty T5 provider namespace is required.";
        return false;
    }
    if (!fs::is_regular_file(fs::path(fastfilePath)))
    {
        error = "T5 fastfile does not exist: " + fastfilePath;
        return false;
    }

    LoadedCandidate candidate;
    if (!m_impl->ReadZone(normalizedNamespace, fastfilePath, providerPriority, candidate, error))
        return false;
    std::vector<LoadedCandidate> candidates;
    candidates.emplace_back(std::move(candidate));
    m_impl->CommitCandidates(normalizedNamespace, candidates);

    const auto zones = m_impl->ZonesForNamespace(normalizedNamespace);
    if (zones.empty())
    {
        error = "T5 zone load completed without an active owner record.";
        return false;
    }
    loaded = zones.back()->record;
    error.clear();
    return true;
}

std::optional<DBT5MapSessionConfig> DBT5OatAssetProvider::MapSessionConfig(const std::string &mapName)
{
    if (mapName == "mp_nuked")
        return DBT5MapSessionConfig{"mp_nuked", "maps/mp/mp_nuked.d3dbsp", "t5_scene_mp_nuked",
            "multiplayer", "en_mp_nuked.ff", "mp_nuked.ff", "mp_nuked_patch.ff"};
    if (mapName == "mp_firingrange")
        return DBT5MapSessionConfig{"mp_firingrange", "maps/mp/mp_firingrange.d3dbsp", "t5_scene_mp_firingrange",
            "multiplayer", "en_mp_firingrange.ff", "mp_firingrange.ff", "mp_firingrange_patch.ff"};
    if (mapName == "mp_array")
        return DBT5MapSessionConfig{"mp_array", "maps/mp/mp_array.d3dbsp", "t5_scene_mp_array",
            "multiplayer", "en_mp_array.ff", "mp_array.ff", "mp_array_patch.ff"};
    if (mapName == "zombie_theater")
        return DBT5MapSessionConfig{"zombie_theater", "maps/zombie_theater.d3dbsp", "t5_scene_zombie_theater",
            "zombies_sp", "en_zombie_theater.ff", "zombie_theater.ff", "zombie_theater_patch.ff"};
    return std::nullopt;
}

bool DBT5OatAssetProvider::LoadNuketownBaseline(const std::string &installRoot,
                                                const std::string &nameSpace,
                                                std::vector<DBT5ZoneRecord> &loaded,
                                                std::string &error)
{
    auto config = *MapSessionConfig("mp_nuked");
    config.nameSpace = nameSpace;
    return LoadMpMapBaseline(installRoot, config, loaded, error);
}

bool DBT5OatAssetProvider::LoadMpMapBaseline(const std::string &installRoot,
                                              const DBT5MapSessionConfig &requested,
                                              std::vector<DBT5ZoneRecord> &loaded,
                                              std::string &error)
{
    const auto entry = MapSessionConfig(requested.mapName);
    if (!entry || entry->mode != "multiplayer" || requested.worldName != entry->worldName || requested.mode != entry->mode ||
        requested.commonMapZone != entry->commonMapZone || requested.localizedMapZone != entry->localizedMapZone ||
        requested.optionalPatchZone != entry->optionalPatchZone)
    {
        error = "Unknown or altered T5 MP scene configuration.";
        return false;
    }
    const auto &nameSpace = requested.nameSpace;
    const auto normalizedNamespace = NormalizeNamespace(nameSpace);
    if (normalizedNamespace.empty())
    {
        error = "A non-empty T5 provider namespace is required.";
        return false;
    }
    if (!ValidateInstallation(installRoot, error))
        return false;
    {
        std::shared_lock lock(m_impl->mutex);
        const auto existing = m_impl->nameSpaces.find(normalizedNamespace);
        if (existing != m_impl->nameSpaces.end() && !existing->second.zones.empty())
        {
            error = "Namespace '" + normalizedNamespace + "' already owns zones. Unload it before a baseline reload.";
            return false;
        }
    }

    const fs::path common = fs::path(installRoot) / "zone" / "Common";
    const fs::path english = fs::path(installRoot) / "zone" / "english";
    struct ZoneSpec
    {
        fs::path path;
        const char *name;
        int priority;
    };
    // Priority values follow BO1 DB_GetZonePriority for the PC MP load classes.
    std::vector<ZoneSpec> specs{
        {common / "code_pre_gfx_mp.ff", "code_pre_gfx_mp", 51},
        {english / "en_code_pre_gfx_mp.ff", "en_code_pre_gfx_mp", 1},
        {common / "common_mp.ff", "common_mp", 61},
        {english / "en_common_mp.ff", "en_common_mp", 11},
        {common / "code_post_gfx_mp.ff", "code_post_gfx_mp", 51},
        {english / "en_code_post_gfx_mp.ff", "en_code_post_gfx_mp", 1},
        {common / "patch_mp.ff", "patch_mp", 59},
        {english / "en_patch_mp.ff", "en_patch_mp", 9},
        {common / "ui_mp.ff", "ui_mp", 61},
        {english / "en_ui_mp.ff", "en_ui_mp", 11},
        {common / "patch_ui_mp.ff", "patch_ui_mp", 69},
        {common / entry->commonMapZone, entry->mapName.c_str(), 55},
        {english / entry->localizedMapZone, "localized_map", 5},
    };
    std::error_code ec;
    if (fs::is_regular_file(common / entry->optionalPatchZone, ec))
        specs.emplace_back(ZoneSpec{common / entry->optionalPatchZone, "map_patch", 57});
    else if (fs::is_regular_file(english / ("en_" + entry->optionalPatchZone), ec))
        specs.emplace_back(ZoneSpec{english / ("en_" + entry->optionalPatchZone), "localized_map_patch", 7});

    std::vector<LoadedCandidate> candidates;
    candidates.reserve(specs.size());
    for (const auto &spec : specs)
    {
        LoadedCandidate candidate;
        if (!fs::is_regular_file(spec.path, ec))
        {
            error = "BO1 MP scene is missing required zone " + FormatPath(spec.path);
            candidates.clear();
            return false;
        }
        if (!m_impl->ReadZone(normalizedNamespace, FormatPath(spec.path), spec.priority, candidate, error))
        {
            candidates.clear();
            return false;
        }
        candidates.emplace_back(std::move(candidate));
    }

    m_impl->CommitCandidates(normalizedNamespace, candidates);
    loaded = ListZones(normalizedNamespace);
    error.clear();
    return true;
}

bool DBT5OatAssetProvider::LoadKinoSceneBaseline(const std::string &installRoot,
    const DBT5MapSessionConfig &requested,std::vector<DBT5ZoneRecord> &loaded,std::string &error)
{
    const auto entry=MapSessionConfig("zombie_theater");
    const auto ns=NormalizeNamespace(requested.nameSpace);
    if(!entry || ns.empty() || requested.mapName!=entry->mapName || requested.worldName!=entry->worldName ||
       requested.mode!=entry->mode || requested.commonMapZone!=entry->commonMapZone ||
       requested.localizedMapZone!=entry->localizedMapZone || requested.optionalPatchZone!=entry->optionalPatchZone ||
       !ListZones(ns).empty())
    { error="Invalid or occupied Kino scene namespace."; return false; }
    const auto common=fs::path(installRoot)/"zone"/"Common";
    const auto english=fs::path(installRoot)/"zone"/"english";
    struct Spec { fs::path path; int priority; };
    // SP and Zombies zones follow the separately inspected native identities.
    std::vector<Spec> specs={
        {common/"code_pre_gfx.ff",51},{english/"en_code_pre_gfx.ff",1},
        {common/"code_post_gfx.ff",51},{english/"en_code_post_gfx.ff",1},
        {common/"common_zombie.ff",52},{english/"en_common_zombie.ff",2},
        {common/"common_zombie_patch.ff",60},{common/entry->commonMapZone,55},
        {english/entry->localizedMapZone,5},{common/entry->optionalPatchZone,57}};
    std::vector<LoadedCandidate> candidates;
    for(const auto &spec:specs)
    {
        if(!fs::is_regular_file(spec.path)) { error="Missing Kino scene zone "+FormatPath(spec.path); return false; }
        LoadedCandidate candidate;
        if(!m_impl->ReadZone(ns,FormatPath(spec.path),spec.priority,candidate,error)) return false;
        candidates.emplace_back(std::move(candidate));
    }
    m_impl->CommitCandidates(ns,candidates);
    loaded=ListZones(ns); error.clear(); return true;
}

bool DBT5OatAssetProvider::UnloadZone(const std::string &nameSpace, const uint64_t zoneId, std::string &error)
{
    const auto normalizedNamespace = NormalizeNamespace(nameSpace);
    std::unique_lock lock(m_impl->mutex);
    const auto found = m_impl->nameSpaces.find(normalizedNamespace);
    if (found == m_impl->nameSpaces.end())
    {
        error = "T5 namespace is not loaded: " + normalizedNamespace;
        return false;
    }
    const auto oldSize = found->second.zones.size();
    std::erase_if(found->second.zones, [zoneId](const auto &zone) { return zone->record.zoneId == zoneId; });
    if (found->second.zones.size() == oldSize)
    {
        error = "T5 zone id is not owned by namespace '" + normalizedNamespace + "': " + std::to_string(zoneId);
        return false;
    }
    if (found->second.zones.empty())
        m_impl->nameSpaces.erase(found);
    error.clear();
    return true;
}

void DBT5OatAssetProvider::UnloadNamespace(const std::string &nameSpace)
{
    std::unique_lock lock(m_impl->mutex);
    m_impl->nameSpaces.erase(NormalizeNamespace(nameSpace));
}

std::vector<DBT5ZoneRecord> DBT5OatAssetProvider::ListZones(const std::string &nameSpace) const
{
    const auto zones = m_impl->ZonesForNamespace(nameSpace);
    std::vector<DBT5ZoneRecord> result;
    result.reserve(zones.size());
    for (const auto &zone : zones)
        result.push_back(zone->record);
    return result;
}

std::vector<DBT5AssetRecord> DBT5OatAssetProvider::EnumerateAssets(const uint64_t zoneId) const
{
    const auto owner = m_impl->FindZoneById(zoneId);
    if (!owner || !owner->zone)
        return {};
    std::vector<DBT5AssetRecord> result;
    result.reserve(owner->zone->m_pools.GetTotalAssetCount());
    for (auto it = owner->zone->m_pools.begin(); it != owner->zone->m_pools.end(); ++it)
    {
        const auto *asset = *it;
        if (!IsReadableRange(asset, sizeof(XAssetInfoGeneric)))
            continue;
        DBT5AssetRecord record;
        record.identity.generation = DBEngineGeneration::T5;
        record.identity.generationAssetType = static_cast<uint32_t>(asset->m_type);
        record.rawName = asset->m_name;
        record.identity.normalizedName = NormalizeAssetName(asset->m_name);
        record.zoneId = owner->record.zoneId;
        record.ownerToken = owner->record.ownerToken;
        record.referenceOnly = asset->IsReference();
        record.rootReadable = record.referenceOnly || IsReadableRange(asset->m_ptr, 1);
        record.directDependencyCount = asset->m_dependencies.size();
        record.indirectReferenceCount = asset->m_indirect_asset_references.size();
        result.emplace_back(std::move(record));
    }
    return result;
}

bool DBT5OatAssetProvider::Resolve(const DBT5ResolutionContext &context,
                                  const uint32_t t5AssetType,
                                  const std::string &name,
                                  DBT5AssetView &result,
                                  std::string &error) const
{
    result = {};
    if (t5AssetType >= static_cast<uint32_t>(T5::ASSET_TYPE_COUNT))
    {
        error = "Unsupported T5 asset type: " + std::to_string(t5AssetType) + ".";
        return false;
    }
    const auto normalizedNamespace = NormalizeNamespace(context.nameSpace);
    const auto normalizedName = NormalizeAssetName(name);
    if (normalizedNamespace.empty() || normalizedName.empty())
    {
        error = "T5 lookup requires a namespace and a non-empty normalized asset name.";
        return false;
    }
    if (context.overridePolicy == DBT5OverridePolicy::ExactZone && !context.exactZoneId)
    {
        error = "ExactZone resolution requires an exact zone id.";
        return false;
    }

    auto zones = m_impl->ZonesForNamespace(normalizedNamespace);
    if (zones.empty())
    {
        error = "No T5 zones are loaded in namespace '" + normalizedNamespace + "'.";
        return false;
    }
    if (context.overridePolicy == DBT5OverridePolicy::ExactZone && !context.allowedZoneIds.empty() &&
        std::find(context.allowedZoneIds.begin(),context.allowedZoneIds.end(),*context.exactZoneId)==context.allowedZoneIds.end())
    {
        error="Exact T5 zone is outside the session's allowed zones.";
        return false;
    }
    if (context.overridePolicy == DBT5OverridePolicy::ExactZone)
        std::erase_if(zones, [&context](const auto &zone) { return zone->record.zoneId != *context.exactZoneId; });
    else if (!context.allowedZoneIds.empty())
    {
        const std::unordered_set<uint64_t> allowed(context.allowedZoneIds.begin(), context.allowedZoneIds.end());
        std::erase_if(zones, [&allowed](const auto &zone) { return !allowed.contains(zone->record.zoneId); });
    }
    std::ranges::sort(zones, [](const auto &left, const auto &right)
                      {
                          if (left->record.providerPriority != right->record.providerPriority)
                              return left->record.providerPriority > right->record.providerPriority;
                          if(left->record.loadSequence != right->record.loadSequence)
                              return left->record.loadSequence > right->record.loadSequence;
                          return left->record.zoneId > right->record.zoneId;
                      });

    struct Match
    {
        std::shared_ptr<OwnedZone> zone;
        XAssetInfoGeneric *asset = nullptr;
    };
    std::vector<Match> matches;
    bool sawReference = false;
    for (const auto &zone : zones)
    {
        auto *asset = zone->zone->m_pools.GetAssetOrAssetReference(static_cast<asset_type_t>(t5AssetType), normalizedName);
        if (!asset)
            continue;
        if (asset->IsReference())
        {
            sawReference = true;
            continue;
        }
        matches.push_back({zone, asset});
        if (context.overridePolicy == DBT5OverridePolicy::HighestPriorityThenNewest ||
            context.overridePolicy == DBT5OverridePolicy::ExactZone)
            break;
    }
    if (matches.empty())
    {
        error = sawReference ? "Only unresolved T5 reference entries matched '" + normalizedName + "'."
                             : "No T5 asset matched type " + std::to_string(t5AssetType) +
                                   " and name '" + normalizedName + "'.";
        return false;
    }
    if (context.overridePolicy == DBT5OverridePolicy::RejectAmbiguous)
    {
        for (const auto &zone : zones)
        {
            if (zone->record.zoneId == matches.front().zone->record.zoneId)
                continue;
            auto *asset = zone->zone->m_pools.GetAssetOrAssetReference(static_cast<asset_type_t>(t5AssetType), normalizedName);
            if (asset && !asset->IsReference())
            {
                error = "Ambiguous T5 asset '"+normalizedNamespace+"/"+normalizedName+"' type "+
                    std::to_string(t5AssetType)+" in zones "+std::to_string(matches.front().zone->record.zoneId)+
                    " and "+std::to_string(zone->record.zoneId)+" (RejectAmbiguous).";
                return false;
            }
        }
    }
    const auto &match = matches.front();
    if (!IsReadableRange(match.asset, sizeof(XAssetInfoGeneric)) || !IsReadableRange(match.asset->m_ptr, 1))
    {
        error = "The selected T5 asset root is not in a readable committed range.";
        return false;
    }
    result.handle.identity.generation = DBEngineGeneration::T5;
    result.handle.identity.generationAssetType = t5AssetType;
    result.handle.identity.normalizedName = normalizedName;
    result.handle.nameSpace = normalizedNamespace;
    result.handle.zoneId = match.zone->record.zoneId;
    result.handle.ownerToken = match.zone->record.ownerToken;
    result.handle.lifetimeRevision = match.zone->record.lifetimeRevision;
    result.nativeObject = match.asset->m_ptr;
    result.ownerLease = std::static_pointer_cast<const void>(match.zone->zone);
    error.clear();
    return true;
}

std::vector<std::shared_ptr<const void>> DBT5OatAssetProvider::RetainNamespace(const std::string &nameSpace) const
{
    std::vector<std::shared_ptr<const void>> leases;
    for (const auto &zone : m_impl->ZonesForNamespace(nameSpace)) leases.push_back(zone);
    return leases;
}

bool DBT5OatAssetProvider::ReadRawFile(const DBT5AssetView &view,std::string &contents,std::string &error) const
{
    contents.clear();
    if(!view || view.handle.identity.generation!=DBEngineGeneration::T5 ||
       view.handle.identity.generationAssetType!=T5::ASSET_TYPE_RAWFILE || !IsCurrent(view.handle))
    { error="T5 rawfile handle is invalid or stale"; return false; }
    const auto *raw=view.As<T5::RawFile>();
    constexpr int maximumBytes=16*1024*1024;
    if(!IsReadableRange(raw,sizeof(*raw)) || raw->len<0 || raw->len>maximumBytes ||
       (raw->len && !IsReadableRange(raw->buffer,size_t(raw->len))))
    { error="T5 rawfile has an invalid buffer or length"; return false; }
    // T5 PC rawfiles can contain an eight-byte uncompressed/compressed
    // length header followed by a zlib stream. Validate both lengths before
    // decoding, since the OAT T5 RawFile exposes this as an opaque buffer.
    if(raw->len>=10)
    {
        uint32_t sizes[2]; std::memcpy(sizes,raw->buffer,sizeof(sizes));
        const auto *data=reinterpret_cast<const unsigned char *>(raw->buffer);
        if(data[8]==0x78 && (unsigned(data[8])*256+data[9])%31==0)
        {
            if(!sizes[0] || sizes[0]>maximumBytes || sizes[1]!=unsigned(raw->len-8))
            { error="T5 compressed rawfile has invalid lengths"; return false; }
            contents.resize(sizes[0]);
            uLongf size=sizes[0];
            if(uncompress(reinterpret_cast<Bytef *>(contents.data()),&size,data+8,sizes[1])!=Z_OK || size!=sizes[0])
            { contents.clear(); error="T5 rawfile decompression failed"; return false; }
        }
    }
    if(contents.empty() && raw->len) contents.assign(raw->buffer,size_t(raw->len));
    while(!contents.empty() && contents.back()=='\0') contents.pop_back();
    error.clear();
    return true;
}

bool DBT5OatAssetProvider::ReadScriptString(const DBT5AssetView &view,uint16_t index,std::string &value,std::string &error) const
{
    value.clear();
    if(!view || !IsCurrent(view.handle)) { error="T5 script string owner is stale"; return false; }
    const auto owner=m_impl->FindZoneById(view.handle.zoneId);
    if(!owner || !owner->zone || index>=owner->zone->m_script_strings.Count())
    { error="T5 script string index is out of range"; return false; }
    const char *text=owner->zone->m_script_strings.CValue(index);
    if(!text) { error="T5 script string is null"; return false; }
    value=text;
    error.clear();
    return true;
}

bool DBT5OatAssetProvider::IsCurrent(const DBT5AssetHandle &handle) const
{
    if (handle.identity.generation != DBEngineGeneration::T5 || handle.zoneId == 0 || handle.ownerToken == 0 ||
        handle.identity.generationAssetType >= static_cast<uint32_t>(T5::ASSET_TYPE_COUNT))
        return false;
    const auto zones = m_impl->ZonesForNamespace(handle.nameSpace);
    const auto owner = std::ranges::find_if(zones, [&handle](const auto &zone)
                                            {
                                                return zone->record.zoneId == handle.zoneId &&
                                                       zone->record.ownerToken == handle.ownerToken &&
                                                       zone->record.lifetimeRevision == handle.lifetimeRevision;
                                            });
    if (owner == zones.end() || !(*owner)->zone)
        return false;
    auto *asset = (*owner)->zone->m_pools.GetAssetOrAssetReference(
        static_cast<asset_type_t>(handle.identity.generationAssetType), handle.identity.normalizedName);
    return asset && !asset->IsReference() && IsReadableRange(asset, sizeof(XAssetInfoGeneric)) &&
           asset->m_ptr && IsReadableRange(asset->m_ptr, 1);
}

std::vector<DBT5AssetRecord> DBT5OatAssetProvider::FindDuplicateIdentities(const std::string &nameSpace) const
{
    std::map<std::pair<uint32_t, std::string>, std::vector<DBT5AssetRecord>> identities;
    for (const auto &zone : ListZones(nameSpace))
    {
        for (auto &asset : EnumerateAssets(zone.zoneId))
        {
            if (!asset.referenceOnly)
                identities[{asset.identity.generationAssetType, asset.identity.normalizedName}].push_back(std::move(asset));
        }
    }
    std::vector<DBT5AssetRecord> result;
    for (auto &[key, assets] : identities)
    {
        (void)key;
        if (assets.size() > 1)
            result.insert(result.end(), assets.begin(), assets.end());
    }
    return result;
}

std::vector<DBT5DependencyRecord> DBT5OatAssetProvider::AuditDependencies(const std::string &nameSpace) const
{
    const auto zones = m_impl->ZonesForNamespace(nameSpace);
    std::unordered_map<const XAssetInfoGeneric *, std::shared_ptr<OwnedZone>> assetOwners;
    for (const auto &zone : zones)
    {
        for (auto it = zone->zone->m_pools.begin(); it != zone->zone->m_pools.end(); ++it)
        {
            const auto *asset = *it;
            if (IsReadableRange(asset, sizeof(XAssetInfoGeneric)))
                assetOwners.emplace(asset, zone);
        }
    }

    DBT5ResolutionContext context;
    context.nameSpace = NormalizeNamespace(nameSpace);
    std::vector<DBT5DependencyRecord> result;
    for (const auto &zone : zones)
    {
        for (auto it = zone->zone->m_pools.begin(); it != zone->zone->m_pools.end(); ++it)
        {
            auto *source = *it;
            if (!IsReadableRange(source, sizeof(XAssetInfoGeneric)))
                continue;
            const auto sourceName = NormalizeAssetName(source->m_name);

            if (source->IsReference())
            {
                DBT5DependencyRecord record;
                record.sourceZoneId = zone->record.zoneId;
                record.sourceType = static_cast<uint32_t>(source->m_type);
                record.sourceName = sourceName;
                record.targetType = static_cast<uint32_t>(source->m_type);
                record.targetName = NormalizeAssetName(source->ReferencedAssetName());
                record.kind = "asset-reference-entry";
                DBT5AssetView view;
                std::string lookupError;
                if (Resolve(context, record.targetType, record.targetName, view, lookupError))
                {
                    record.status = "resolved";
                    record.resolvedZoneId = view.handle.zoneId;
                }
                else
                    record.status = "unresolved";
                result.emplace_back(std::move(record));
            }

            if (!IsReadableArray(source->m_dependencies.data(),
                                 source->m_dependencies.size(),
                                 sizeof(XAssetInfoGeneric *)))
            {
                DBT5DependencyRecord record;
                record.sourceZoneId = zone->record.zoneId;
                record.sourceType = static_cast<uint32_t>(source->m_type);
                record.sourceName = sourceName;
                record.kind = "direct";
                record.status = "invalid-dependency-array";
                result.emplace_back(std::move(record));
            }
            else
            {
                for (const auto *dependency : source->m_dependencies)
                {
                    DBT5DependencyRecord record;
                    record.sourceZoneId = zone->record.zoneId;
                    record.sourceType = static_cast<uint32_t>(source->m_type);
                    record.sourceName = sourceName;
                    record.kind = "direct";
                    const auto owner = assetOwners.find(dependency);
                    if (!dependency || !IsReadableRange(dependency, sizeof(XAssetInfoGeneric)))
                        record.status = "invalid-dependency-pointer";
                    else if (owner == assetOwners.end())
                        record.status = "owner-outside-loaded-namespace";
                    else
                    {
                        record.targetType = static_cast<uint32_t>(dependency->m_type);
                        if (dependency->IsReference())
                        {
                            // A pointer to an OAT reference entry is not a concrete asset.
                            record.kind = "direct-reference";
                            record.targetName = NormalizeAssetName(dependency->ReferencedAssetName());
                            DBT5AssetView view;
                            std::string lookupError;
                            if (Resolve(context, record.targetType, record.targetName, view, lookupError))
                            {
                                record.status = "resolved";
                                record.resolvedZoneId = view.handle.zoneId;
                            }
                            else
                                record.status = "unresolved";
                        }
                        else
                        {
                            record.targetName = NormalizeAssetName(dependency->m_name);
                            record.resolvedZoneId = owner->second->record.zoneId;
                            record.status = "resolved";
                        }
                    }
                    result.emplace_back(std::move(record));
                }
            }

            if (!IsReadableArray(source->m_indirect_asset_references.data(),
                                 source->m_indirect_asset_references.size(),
                                 sizeof(IndirectAssetReference)))
            {
                DBT5DependencyRecord record;
                record.sourceZoneId = zone->record.zoneId;
                record.sourceType = static_cast<uint32_t>(source->m_type);
                record.sourceName = sourceName;
                record.kind = "indirect";
                record.status = "invalid-indirect-reference-array";
                result.emplace_back(std::move(record));
            }
            else
            {
                for (const auto &reference : source->m_indirect_asset_references)
                {
                    DBT5DependencyRecord record;
                    record.sourceZoneId = zone->record.zoneId;
                    record.sourceType = static_cast<uint32_t>(source->m_type);
                    record.sourceName = sourceName;
                    record.targetType = static_cast<uint32_t>(reference.m_type);
                    record.targetName = NormalizeAssetName(reference.m_name);
                    record.kind = "indirect";
                    DBT5AssetView view;
                    std::string lookupError;
                    if (Resolve(context, record.targetType, record.targetName, view, lookupError))
                    {
                        record.status = "resolved";
                        record.resolvedZoneId = view.handle.zoneId;
                    }
                    else
                        record.status = "unresolved";
                    result.emplace_back(std::move(record));
                }
            }
        }
    }
    return result;
}

bool DBT5OatAssetProvider::ValidateGfxWorld(const DBT5ResolutionContext &context,
                                           const std::string &worldName,
                                           const uint32_t maximumSurfaceSamples,
                                           DBT5WorldValidation &result,
                                           std::string &error) const
{
    result = {};
    DBT5AssetView view;
    if (!Resolve(context, static_cast<uint32_t>(T5::ASSET_TYPE_GFXWORLD), worldName, view, error))
        return false;
    const auto *world = view.As<T5::GfxWorld>();
    result.sourceZoneId = view.handle.zoneId;
    result.worldRootReadable = IsReadableRange(world, sizeof(T5::GfxWorld));
    if (!result.worldRootReadable)
    {
        error = "The selected T5 GfxWorld root does not span a readable committed range.";
        return false;
    }
    if (!ReadCString(world->name, result.worldName))
    {
        result.notes.emplace_back("GfxWorld.name is null, unreadable or unterminated within the validation limit.");
        result.worldName = "<unreadable>";
    }

    result.declaredSurfaceCount = world->surfaceCount;
    result.staticSurfaceCount = world->dpvs.staticSurfaceCount;
    result.vertexCount = world->draw.vertexCount;
    result.indexCount = world->draw.indexCount;
    const bool saneSurfaceCounts = world->surfaceCount >= 0 &&
                                   static_cast<uint64_t>(world->surfaceCount) <= kMaximumValidatedElements &&
                                   result.staticSurfaceCount <= kMaximumValidatedElements;
    if (!saneSurfaceCounts)
        result.notes.emplace_back("GfxWorld surface count is outside the validation bound.");
    result.surfaceArrayReadable = saneSurfaceCounts &&
                                  IsReadableArray(world->dpvs.surfaces, result.staticSurfaceCount, sizeof(T5::GfxSurface));
    result.vertexArrayReadable = IsReadableArray(world->draw.vd.vertices, world->draw.vertexCount, sizeof(T5::GfxWorldVertex));
    result.indexArrayReadable = world->draw.indexCount >= 0 &&
                                IsReadableArray(world->draw.indices,
                                                static_cast<uint64_t>(world->draw.indexCount),
                                                sizeof(uint16_t));
    if (!result.surfaceArrayReadable)
        result.notes.emplace_back("GfxWorld.dpvs.surfaces failed its count and readable-range check.");
    if (!result.vertexArrayReadable)
        result.notes.emplace_back("GfxWorld.draw.vd.vertices failed its count and readable-range check.");
    if (!result.indexArrayReadable)
        result.notes.emplace_back("GfxWorld.draw.indices failed its count and readable-range check.");

    if (world->draw.vertexLayerDataSize > 0 &&
        !IsReadableRange(world->draw.vld.data, world->draw.vertexLayerDataSize))
        result.notes.emplace_back("GfxWorld vertex layer payload failed its byte-range check.");
    if (world->draw.lightmapCount < 0 ||
        !IsReadableArray(world->draw.lightmaps,
                         static_cast<uint64_t>(std::max(world->draw.lightmapCount, 0)),
                         sizeof(T5::GfxLightmapArray)))
        result.notes.emplace_back("GfxWorld lightmap array failed its count and pointer check.");
    if (!IsReadableArray(world->draw.reflectionProbes,
                         world->draw.reflectionProbeCount,
                         sizeof(T5::GfxReflectionProbe)))
        result.notes.emplace_back("GfxWorld reflection probe array failed its count and pointer check.");
    if (world->dpvsPlanes.cellCount < 0 ||
        !IsReadableArray(world->cells,
                         static_cast<uint64_t>(std::max(world->dpvsPlanes.cellCount, 0)),
                         sizeof(T5::GfxCell)))
        result.notes.emplace_back("GfxWorld cell array failed its count and pointer check.");

    std::unordered_set<const void *> loadedMaterialPointers;
    for (const auto &zone : m_impl->ZonesForNamespace(context.nameSpace))
    {
        for (auto it = zone->zone->m_pools.begin(); it != zone->zone->m_pools.end(); ++it)
        {
            const auto *asset = *it;
            if (asset->m_type == T5::ASSET_TYPE_MATERIAL && !asset->IsReference() && asset->m_ptr)
                loadedMaterialPointers.emplace(asset->m_ptr);
        }
    }

    const uint32_t sampleLimit = std::min(maximumSurfaceSamples, 256u);
    if (result.surfaceArrayReadable)
    {
        result.surfacesReadable = result.staticSurfaceCount;
        for (uint32_t i = 0; i < result.staticSurfaceCount; ++i)
        {
            const auto &surface = world->dpvs.surfaces[i];
            const bool vertexRangeValid =
                surface.tris.firstVertex >= 0 && surface.tris.vertexCount > 0 &&
                static_cast<uint64_t>(surface.tris.firstVertex) <= world->draw.vertexCount &&
                surface.tris.vertexCount <= world->draw.vertexCount - static_cast<uint32_t>(surface.tris.firstVertex);
            const bool indexRangeValid =
                surface.tris.baseIndex >= 0 && surface.tris.triCount > 0 &&
                surface.tris.baseIndex <= world->draw.indexCount &&
                static_cast<uint64_t>(surface.tris.triCount) * 3 <=
                    static_cast<uint64_t>(world->draw.indexCount - surface.tris.baseIndex);
            const bool geometryValid = vertexRangeValid && indexRangeValid &&
                                       result.vertexArrayReadable && result.indexArrayReadable;
            if (!geometryValid)
                ++result.invalidGeometryRanges;

            const bool materialReadable = surface.material && IsReadableRange(surface.material, sizeof(T5::Material));
            if (!materialReadable)
                ++result.unreadableMaterials;
            std::string materialName;
            if (materialReadable && !ReadCString(surface.material->info.name, materialName))
                materialName = "<unreadable-name>";
            const bool materialOwned = materialReadable && loadedMaterialPointers.contains(surface.material);
            if (materialReadable && !materialOwned)
                ++result.materialsOutsideLoadedZones;

            if (i < sampleLimit)
            {
                DBT5SurfaceRecord sample;
                sample.surfaceIndex = i;
                sample.firstVertex = surface.tris.firstVertex < 0 ? 0u : static_cast<uint32_t>(surface.tris.firstVertex);
                sample.vertexCount = surface.tris.vertexCount;
                sample.baseIndex = surface.tris.baseIndex < 0 ? 0u : static_cast<uint32_t>(surface.tris.baseIndex);
                sample.triangleCount = surface.tris.triCount;
                sample.materialName = materialName;
                sample.geometryRangeValid = geometryValid;
                sample.materialReadable = materialReadable;
                sample.materialOwnedByLoadedZone = materialOwned;
                result.surfaceSamples.emplace_back(std::move(sample));
            }
        }
    }
    if (result.declaredSurfaceCount >= 0 &&
        static_cast<uint32_t>(result.declaredSurfaceCount) != result.staticSurfaceCount)
        result.notes.emplace_back("GfxWorld.surfaceCount differs from GfxWorld.dpvs.staticSurfaceCount.");

    error.clear();
    return true;
}

DBT5OatAssetProvider &DB_T5OatProvider()
{
    static DBT5OatAssetProvider provider;
    return provider;
}

#if defined(KISAK_UNIFIED_T5_PROVIDER)
namespace
{
    cmd_function_s jsgT5DiscoverCommand;
    cmd_function_s jsgT5LoadNuketownCommand;
    cmd_function_s jsgT5ListCommand;
    cmd_function_s jsgT5AssetsCommand;
    cmd_function_s jsgT5DependenciesCommand;
    cmd_function_s jsgT5WorldCommand;
    cmd_function_s jsgT5MaterialCommand;
    cmd_function_s jsgT5ImageCommand;
    cmd_function_s jsgT5UnloadCommand;
    cmd_function_s jsgT5UnloadAllCommand;
    cmd_function_s jsgT5SelfTestCommand;

    bool HashMemorySha256(const void *data, const size_t byteCount, std::string &hash)
    {
        if (!data || byteCount == 0 || byteCount > std::numeric_limits<DWORD>::max() ||
            !IsReadableRange(data, byteCount))
            return false;
        HCRYPTPROV provider = 0;
        HCRYPTHASH cryptoHash = 0;
        if (!CryptAcquireContextA(&provider, nullptr, nullptr, PROV_RSA_AES, CRYPT_VERIFYCONTEXT))
            return false;
        if (!CryptCreateHash(provider, CALG_SHA_256, 0, 0, &cryptoHash))
        {
            CryptReleaseContext(provider, 0);
            return false;
        }
        const bool hashed = CryptHashData(cryptoHash, static_cast<const BYTE *>(data),
                                          static_cast<DWORD>(byteCount), 0) != FALSE;
        std::array<BYTE, 32> digest{};
        DWORD digestBytes = static_cast<DWORD>(digest.size());
        const bool gotDigest = hashed && CryptGetHashParam(cryptoHash, HP_HASHVAL, digest.data(), &digestBytes, 0);
        CryptDestroyHash(cryptoHash);
        CryptReleaseContext(provider, 0);
        if (!gotDigest || digestBytes != digest.size())
            return false;
        std::ostringstream output;
        output << std::uppercase << std::hex << std::setfill('0');
        for (const BYTE byte : digest)
            output << std::setw(2) << static_cast<unsigned>(byte);
        hash = output.str();
        return true;
    }

    std::string T5ShaderProfile(const uint32_t token)
    {
        const uint32_t shaderKind = token >> 16;
        const unsigned major = (token >> 8) & 0xff;
        const unsigned minor = token & 0xff;
        const char *prefix = shaderKind == 0xfffe ? "vs" : shaderKind == 0xffff ? "ps" : "unknown";
        return std::string(prefix) + "_" + std::to_string(major) + "_" + std::to_string(minor);
    }

    bool LoadShaderBytecode(const char *kind,
                            const char *shaderName,
                            const uint32_t *program,
                            const uint16_t programWords,
                            const bool attemptCreate)
    {
        if (!program || programWords == 0 || programWords > 65535 ||
            !IsReadableArray(program, programWords, sizeof(uint32_t)))
        {
            Com_Printf(CON_CHANNEL_SYSTEM,
                       "JSG T5 shader %s name=%s bytecode=unavailable words=%u\n",
                       kind, shaderName ? shaderName : "<unnamed>", static_cast<unsigned>(programWords));
            return false;
        }
        const size_t byteCount = static_cast<size_t>(programWords) * sizeof(uint32_t);
        const uint32_t token = program[0];
        std::string hash;
        const bool hashed = HashMemorySha256(program, byteCount, hash);
        HRESULT createResult = E_PENDING;
        bool created = false;
        if (attemptCreate)
        {
            if (!dx.device)
                createResult = D3DERR_INVALIDCALL;
            else if (!_stricmp(kind, "vertex"))
            {
                IDirect3DVertexShader9 *shader = nullptr;
                createResult = dx.device->CreateVertexShader(reinterpret_cast<const DWORD *>(program), &shader);
                created = SUCCEEDED(createResult) && shader;
                if (shader)
                    shader->Release();
            }
            else
            {
                IDirect3DPixelShader9 *shader = nullptr;
                createResult = dx.device->CreatePixelShader(reinterpret_cast<const DWORD *>(program), &shader);
                created = SUCCEEDED(createResult) && shader;
                if (shader)
                    shader->Release();
            }
        }
        Com_Printf(CON_CHANNEL_SYSTEM,
                   "JSG T5 shader %s name=%s profile=%s token=0x%08X words=%u bytes=%llu sha256=%s create=%s hr=0x%08X\n",
                   kind, shaderName ? shaderName : "<unnamed>", T5ShaderProfile(token).c_str(), token,
                   static_cast<unsigned>(programWords), static_cast<unsigned long long>(byteCount),
                   hashed ? hash.c_str() : "unavailable", attemptCreate ? (created ? "success" : "failed") : "not-requested",
                   static_cast<unsigned>(createResult));
        return hashed;
    }

    const char *T5ArgumentTypeName(const uint16_t type)
    {
        switch (type)
        {
        case T5::MTL_ARG_MATERIAL_VERTEX_CONST: return "material_vertex_constant";
        case T5::MTL_ARG_LITERAL_VERTEX_CONST: return "literal_vertex_constant";
        case T5::MTL_ARG_MATERIAL_PIXEL_SAMPLER: return "material_pixel_sampler";
        case T5::MTL_ARG_CODE_VERTEX_CONST: return "code_vertex_constant";
        case T5::MTL_ARG_CODE_PIXEL_SAMPLER: return "code_pixel_sampler";
        case T5::MTL_ARG_CODE_PIXEL_CONST: return "code_pixel_constant";
        case T5::MTL_ARG_MATERIAL_PIXEL_CONST: return "material_pixel_constant";
        case T5::MTL_ARG_LITERAL_PIXEL_CONST: return "literal_pixel_constant";
        default: return "unknown";
        }
    }

    std::string BoundedMaterialConstantName(const T5::MaterialConstantDef &constant)
    {
        const auto length = std::find(constant.name, constant.name + sizeof(constant.name), '\0') - constant.name;
        return std::string(constant.name, static_cast<size_t>(length));
    }

    void PrintMaterial(const std::string &name, const bool attemptShaderCreate)
    {
        auto &provider = DB_T5OatProvider();
        DBT5ResolutionContext context;
        DBT5AssetView view;
        std::string error;
        if (!provider.Resolve(context, T5::ASSET_TYPE_MATERIAL, name, view, error))
        {
            Com_PrintWarning(CON_CHANNEL_SYSTEM, "JSG T5 material lookup failed: %s\n", error.c_str());
            return;
        }
        const auto *material = view.As<T5::Material>();
        if (!IsReadableRange(material, sizeof(T5::Material)))
        {
            Com_PrintWarning(CON_CHANNEL_SYSTEM, "JSG T5 material root failed its readable-range check.\n");
            return;
        }
        const auto *materialName = material->info.name;
        std::string checkedName;
        if (!ReadCString(materialName, checkedName))
            checkedName = "<unreadable>";
        Com_Printf(CON_CHANNEL_SYSTEM,
                   "JSG T5 material name=%s zone=%llu type=%u sort=%u surfaceTypeBits=0x%08X textureCount=%u constantCount=%u stateBitsCount=%u techniqueSet=%s\n",
                   checkedName.c_str(), static_cast<unsigned long long>(view.handle.zoneId),
                   view.handle.identity.generationAssetType, static_cast<unsigned>(material->info.sortKey),
                   material->info.surfaceTypeBits, static_cast<unsigned>(material->textureCount),
                   static_cast<unsigned>(material->constantCount), static_cast<unsigned>(material->stateBitsCount),
                   material->techniqueSet ? "present" : "null");

        if (!IsReadableArray(material->textureTable, material->textureCount, sizeof(T5::MaterialTextureDef)))
            Com_Printf(CON_CHANNEL_SYSTEM, "JSG T5 material textureTable invalid.\n");
        else
        {
            for (unsigned i = 0; i < material->textureCount; ++i)
            {
                const auto &texture = material->textureTable[i];
                auto *image = static_cast<T5::GfxImage *>(nullptr);
                if (texture.semantic == T5::TS_WATER_MAP)
                {
                    auto *water = texture.u.water;
                    if (water && IsReadableRange(water, sizeof(T5::water_t)))
                        image = water->image;
                }
                else
                    image = texture.u.image;
                std::string imageName = "<unresolved>";
                bool imageReadable = image && IsReadableRange(image, sizeof(T5::GfxImage));
                bool payloadAvailable = false;
                uint32_t resourceSize = 0;
                if (imageReadable)
                {
                    if (!ReadCString(image->name, imageName))
                        imageName = "<unreadable-name>";
                    if (image->texture.loadDef && IsReadableRange(image->texture.loadDef, offsetof(T5::GfxImageLoadDef, data)))
                    {
                        const auto *loadDef = image->texture.loadDef;
                        resourceSize = loadDef->resourceSize > 0 ? static_cast<uint32_t>(loadDef->resourceSize) : 0;
                        payloadAvailable = resourceSize > 0 &&
                            IsReadableRange(loadDef, offsetof(T5::GfxImageLoadDef, data) + resourceSize);
                    }
                    if (!payloadAvailable && image->pixels && image->loadedSize > 0)
                        payloadAvailable = IsReadableRange(image->pixels, image->loadedSize);
                }
                DBT5AssetView imageView;
                std::string imageResolveError;
                const bool imageRegistered = imageReadable &&
                    provider.Resolve(context, T5::ASSET_TYPE_IMAGE, imageName, imageView, imageResolveError);
                const bool sameRegisteredObject = imageRegistered && imageView.nativeObject == image;
                Com_Printf(CON_CHANNEL_SYSTEM,
                           "JSG T5 texture material=%s slot=%u nameHash=0x%08X semantic=%u filter=%u mip=%u clamp=%u%u%u image=%s imageReadable=%u registered=%u exactObject=%u category=%d mapType=%d size=%ux%ux%u mips=%d streaming=%d delayLoad=%u loadDefBytes=%u loadedBytes=%u payloadReadable=%u\n",
                           checkedName.c_str(), i, texture.nameHash, static_cast<unsigned>(texture.semantic),
                           static_cast<unsigned>(texture.samplerState.filter), static_cast<unsigned>(texture.samplerState.mipMap),
                           static_cast<unsigned>(texture.samplerState.clampU), static_cast<unsigned>(texture.samplerState.clampV),
                           static_cast<unsigned>(texture.samplerState.clampW), imageName.c_str(), imageReadable ? 1 : 0,
                           imageRegistered ? 1 : 0, sameRegisteredObject ? 1 : 0,
                           imageReadable ? static_cast<int>(image->category) : -1,
                           imageReadable ? static_cast<int>(image->mapType) : -1,
                           imageReadable ? image->width : 0, imageReadable ? image->height : 0,
                           imageReadable ? image->depth : 0, imageReadable ? static_cast<int>(image->levelCount) : 0,
                           imageReadable ? static_cast<int>(image->streaming) : 0,
                           imageReadable && image->delayLoadPixels ? 1 : 0, resourceSize,
                           imageReadable ? image->loadedSize : 0, payloadAvailable ? 1 : 0);
            }
        }

        if (!IsReadableArray(material->constantTable, material->constantCount, sizeof(T5::MaterialConstantDef)))
            Com_Printf(CON_CHANNEL_SYSTEM, "JSG T5 material constantTable invalid.\n");
        else
        {
            for (unsigned i = 0; i < material->constantCount; ++i)
            {
                const auto &constant = material->constantTable[i];
                Com_Printf(CON_CHANNEL_SYSTEM,
                           "JSG T5 material constant material=%s slot=%u name=%s nameHash=0x%08X value=(%.6g,%.6g,%.6g,%.6g)\n",
                           checkedName.c_str(), i, BoundedMaterialConstantName(constant).c_str(), constant.nameHash,
                           constant.literal.v[0], constant.literal.v[1], constant.literal.v[2], constant.literal.v[3]);
            }
        }

        if (!IsReadableRange(material->techniqueSet, sizeof(T5::MaterialTechniqueSet)))
        {
            Com_Printf(CON_CHANNEL_SYSTEM, "JSG T5 material techniqueSet invalid.\n");
            return;
        }
        std::string techsetName;
        if (!ReadCString(material->techniqueSet->name, techsetName))
            techsetName = "<unreadable-name>";
        Com_Printf(CON_CHANNEL_SYSTEM, "JSG T5 techniqueSet name=%s worldVertFormat=%u flags=0x%04X\n",
                   techsetName.c_str(), static_cast<unsigned>(material->techniqueSet->worldVertFormat),
                   material->techniqueSet->techsetFlags);

        D3DCAPS9 caps{};
        const HRESULT capsResult = dx.device ? dx.device->GetDeviceCaps(&caps) : D3DERR_INVALIDCALL;
        Com_Printf(CON_CHANNEL_SYSTEM,
                   "JSG T5 shader-device device=%p capsHr=0x%08X vertexShaderVersion=0x%08X pixelShaderVersion=0x%08X maxVertexShaderConst=%u\n",
                   dx.device, static_cast<unsigned>(capsResult), static_cast<unsigned>(caps.VertexShaderVersion),
                   static_cast<unsigned>(caps.PixelShaderVersion), caps.MaxVertexShaderConst);

        for (unsigned techIndex = 0; techIndex < T5::TECHNIQUE_COUNT; ++techIndex)
        {
            auto *technique = material->techniqueSet->techniques[techIndex];
            if (!technique)
                continue;
            if (!IsReadableRange(technique, offsetof(T5::MaterialTechnique, passArray)))
            {
                Com_PrintWarning(CON_CHANNEL_SYSTEM, "JSG T5 technique header invalid index=%u.\n", techIndex);
                continue;
            }
            std::string techniqueName;
            if (!ReadCString(technique->name, techniqueName))
                techniqueName = "<unreadable-name>";
            const size_t techniqueBytes = offsetof(T5::MaterialTechnique, passArray) +
                static_cast<size_t>(technique->passCount) * sizeof(T5::MaterialPass);
            if (!IsReadableRange(technique, techniqueBytes) || technique->passCount > 64)
            {
                Com_PrintWarning(CON_CHANNEL_SYSTEM,
                                 "JSG T5 technique invalid index=%u name=%s passCount=%u\n",
                                 techIndex, techniqueName.c_str(), static_cast<unsigned>(technique->passCount));
                continue;
            }
            Com_Printf(CON_CHANNEL_SYSTEM,
                       "JSG T5 technique index=%u name=%s flags=0x%04X passCount=%u\n",
                       techIndex, techniqueName.c_str(), technique->flags, static_cast<unsigned>(technique->passCount));
            for (unsigned passIndex = 0; passIndex < technique->passCount; ++passIndex)
            {
                const auto &pass = technique->passArray[passIndex];
                Com_Printf(CON_CHANNEL_SYSTEM,
                           "JSG T5 pass material=%s technique=%u pass=%u vertexDecl=%s vertexShader=%s pixelShader=%s perPrim=%u perObj=%u stable=%u customSamplers=0x%02X\n",
                           checkedName.c_str(), techIndex, passIndex,
                           pass.vertexDecl && IsReadableRange(pass.vertexDecl, sizeof(T5::MaterialVertexDeclaration)) ? "present" : "invalid",
                           pass.vertexShader && IsReadableRange(pass.vertexShader, sizeof(T5::MaterialVertexShader)) ? "present" : "invalid",
                           pass.pixelShader && IsReadableRange(pass.pixelShader, sizeof(T5::MaterialPixelShader)) ? "present" : "invalid",
                           static_cast<unsigned>(pass.perPrimArgCount), static_cast<unsigned>(pass.perObjArgCount),
                           static_cast<unsigned>(pass.stableArgCount), static_cast<unsigned>(pass.customSamplerFlags));
                const unsigned argumentCount = static_cast<unsigned>(pass.perPrimArgCount) +
                    static_cast<unsigned>(pass.perObjArgCount) + static_cast<unsigned>(pass.stableArgCount);
                if (argumentCount > 256 || !IsReadableArray(pass.args, argumentCount, sizeof(T5::MaterialShaderArgument)))
                    Com_PrintWarning(CON_CHANNEL_SYSTEM, "JSG T5 pass argument table failed validation count=%u.\n", argumentCount);
                else
                {
                    for (unsigned argumentIndex = 0; argumentIndex < argumentCount; ++argumentIndex)
                    {
                        const auto &argument = pass.args[argumentIndex];
                        Com_Printf(CON_CHANNEL_SYSTEM, "JSG T5 argument material=%s technique=%u pass=%u index=%u section=%s type=%u(%s) dest=%u",
                                   checkedName.c_str(), techIndex, passIndex, argumentIndex,
                                   argumentIndex < pass.perPrimArgCount ? "per_primitive" :
                                       argumentIndex < static_cast<unsigned>(pass.perPrimArgCount) + pass.perObjArgCount ? "per_object" : "stable",
                                   argument.type, T5ArgumentTypeName(argument.type), argument.dest);
                        if (argument.type == T5::MTL_ARG_MATERIAL_VERTEX_CONST ||
                            argument.type == T5::MTL_ARG_MATERIAL_PIXEL_SAMPLER ||
                            argument.type == T5::MTL_ARG_MATERIAL_PIXEL_CONST)
                            Com_Printf(CON_CHANNEL_SYSTEM, " nameHash=0x%08X", argument.u.nameHash);
                        else if (argument.type == T5::MTL_ARG_CODE_VERTEX_CONST || argument.type == T5::MTL_ARG_CODE_PIXEL_CONST)
                            Com_Printf(CON_CHANNEL_SYSTEM, " codeIndex=%u firstRow=%u rowCount=%u",
                                       argument.u.codeConst.index, argument.u.codeConst.firstRow, argument.u.codeConst.rowCount);
                        else if (argument.type == T5::MTL_ARG_CODE_PIXEL_SAMPLER)
                            Com_Printf(CON_CHANNEL_SYSTEM, " codeSampler=%u", argument.u.codeSampler);
                        else if (argument.type == T5::MTL_ARG_LITERAL_VERTEX_CONST || argument.type == T5::MTL_ARG_LITERAL_PIXEL_CONST)
                        {
                            if (argument.u.literalConst && IsReadableRange(argument.u.literalConst, sizeof(float) * 4))
                                Com_Printf(CON_CHANNEL_SYSTEM, " literal=(%.6g,%.6g,%.6g,%.6g)",
                                           (*argument.u.literalConst)[0], (*argument.u.literalConst)[1],
                                           (*argument.u.literalConst)[2], (*argument.u.literalConst)[3]);
                            else
                                Com_Printf(CON_CHANNEL_SYSTEM, " literal=unreadable");
                        }
                        Com_Printf(CON_CHANNEL_SYSTEM, "\n");
                    }
                }
                if (pass.vertexDecl && IsReadableRange(pass.vertexDecl, sizeof(T5::MaterialVertexDeclaration)))
                {
                    const auto *decl = pass.vertexDecl;
                    if (decl->streamCount <= std::size(decl->routing.data))
                    {
                        for (unsigned stream = 0; stream < decl->streamCount; ++stream)
                            Com_Printf(CON_CHANNEL_SYSTEM,
                                       "JSG T5 vertex-route material=%s technique=%u pass=%u stream=%u source=%u destination=%u optional=%u\n",
                                       checkedName.c_str(), techIndex, passIndex, stream,
                                       static_cast<unsigned>(decl->routing.data[stream].source),
                                       static_cast<unsigned>(decl->routing.data[stream].dest),
                                       decl->hasOptionalSource ? 1 : 0);
                    }
                    else
                        Com_PrintWarning(CON_CHANNEL_SYSTEM, "JSG T5 vertex declaration streamCount=%u exceeds routing capacity.\n",
                                         static_cast<unsigned>(decl->streamCount));
                }
                if (pass.vertexShader && IsReadableRange(pass.vertexShader, sizeof(T5::MaterialVertexShader)))
                    LoadShaderBytecode("vertex", pass.vertexShader->name, pass.vertexShader->prog.loadDef.program,
                                       pass.vertexShader->prog.loadDef.programSize, attemptShaderCreate);
                if (pass.pixelShader && IsReadableRange(pass.pixelShader, sizeof(T5::MaterialPixelShader)))
                    LoadShaderBytecode("pixel", pass.pixelShader->name, pass.pixelShader->prog.loadDef.program,
                                       pass.pixelShader->prog.loadDef.programSize, attemptShaderCreate);
                if (material->stateBitsTable && IsReadableArray(material->stateBitsTable, material->stateBitsCount, sizeof(T5::GfxStateBits)) &&
                    IsReadableArray(material->stateBitsEntry, T5::TECHNIQUE_COUNT, sizeof(material->stateBitsEntry[0])))
                {
                    const unsigned stateIndex = static_cast<unsigned char>(material->stateBitsEntry[techIndex]);
                    if (stateIndex < material->stateBitsCount)
                        Com_Printf(CON_CHANNEL_SYSTEM,
                                   "JSG T5 state-bits material=%s technique=%u entry=%u raw0=0x%08X raw1=0x%08X\n",
                                   checkedName.c_str(), techIndex, stateIndex,
                                   material->stateBitsTable[stateIndex].loadBits.raw[0],
                                   material->stateBitsTable[stateIndex].loadBits.raw[1]);
                    else
                        Com_PrintWarning(CON_CHANNEL_SYSTEM, "JSG T5 state-bits index %u exceeds count %u.\n",
                                         stateIndex, static_cast<unsigned>(material->stateBitsCount));
                }
            }
        }
    }

    void __cdecl JSG_T5Discover_f()
    {
        std::string root;
        std::string error;
        if (DB_T5OatProvider().DiscoverInstallation(root, error))
            Com_Printf(CON_CHANNEL_SYSTEM, "JSG T5 BO1 installation=%s validation=passed\n", root.c_str());
        else
            Com_PrintWarning(CON_CHANNEL_SYSTEM, "JSG T5 installation discovery failed: %s\n", error.c_str());
    }

    void __cdecl JSG_T5LoadNuketown_f()
    {
        if (Cmd_Argc() > 2)
        {
            Com_Printf(CON_CHANNEL_SYSTEM, "Usage: jsg_t5_load_nuketown [namespace]\n");
            return;
        }
        std::string root;
        std::string error;
        if (!DB_T5OatProvider().DiscoverInstallation(root, error))
        {
            Com_PrintWarning(CON_CHANNEL_SYSTEM, "JSG T5 load blocked: %s\n", error.c_str());
            return;
        }
        const std::string nameSpace = Cmd_Argc() == 2 ? Cmd_Argv(1) : "nuketown";
        std::vector<DBT5ZoneRecord> zones;
        if (!DB_T5OatProvider().LoadNuketownBaseline(root, nameSpace, zones, error))
        {
            Com_PrintWarning(CON_CHANNEL_SYSTEM, "JSG T5 Nuketown transaction rolled back: %s\n", error.c_str());
            return;
        }
        for (const auto &zone : zones)
            Com_Printf(CON_CHANNEL_SYSTEM,
                       "JSG T5 zone loaded namespace=%s id=%llu owner=%llu lifetime=%llu name=%s version=%u priority=%d loadSequence=%llu assets=%llu references=%llu directDependencies=%llu indirectReferences=%llu loadMs=%.3f sha256=%s path=%s\n",
                       zone.nameSpace.c_str(), static_cast<unsigned long long>(zone.zoneId),
                       static_cast<unsigned long long>(zone.ownerToken),
                       static_cast<unsigned long long>(zone.lifetimeRevision), zone.zoneName.c_str(),
                       zone.formatVersion, zone.providerPriority, static_cast<unsigned long long>(zone.loadSequence),
                       static_cast<unsigned long long>(zone.assetCount), static_cast<unsigned long long>(zone.referenceOnlyCount),
                       static_cast<unsigned long long>(zone.directDependencyCount),
                       static_cast<unsigned long long>(zone.indirectReferenceCount), zone.loadMilliseconds,
                       zone.sha256.c_str(), zone.sourcePath.c_str());
        Com_Printf(CON_CHANNEL_SYSTEM, "JSG T5 Nuketown baseline committed zones=%llu namespace=%s; no IW3 gameplay map was started.\n",
                   static_cast<unsigned long long>(zones.size()), nameSpace.c_str());
    }

    void __cdecl JSG_T5List_f()
    {
        const std::string nameSpace = Cmd_Argc() > 1 ? Cmd_Argv(1) : "nuketown";
        const auto zones = DB_T5OatProvider().ListZones(nameSpace);
        Com_Printf(CON_CHANNEL_SYSTEM, "JSG T5 zone list namespace=%s count=%llu\n", nameSpace.c_str(),
                   static_cast<unsigned long long>(zones.size()));
        for (const auto &zone : zones)
            Com_Printf(CON_CHANNEL_SYSTEM, "JSG T5 zone id=%llu name=%s priority=%d assets=%llu references=%llu owner=%llu lifetime=%llu sha256=%s path=%s\n",
                       static_cast<unsigned long long>(zone.zoneId), zone.zoneName.c_str(), zone.providerPriority,
                       static_cast<unsigned long long>(zone.assetCount), static_cast<unsigned long long>(zone.referenceOnlyCount),
                       static_cast<unsigned long long>(zone.ownerToken), static_cast<unsigned long long>(zone.lifetimeRevision),
                       zone.sha256.c_str(), zone.sourcePath.c_str());
    }

    void __cdecl JSG_T5Assets_f()
    {
        if (Cmd_Argc() < 2 || Cmd_Argc() > 3)
        {
            Com_Printf(CON_CHANNEL_SYSTEM, "Usage: jsg_t5_assets <zone-id> [numeric-type]\n");
            return;
        }
        const auto zoneId = _strtoui64(Cmd_Argv(1), nullptr, 10);
        const uint32_t filter = Cmd_Argc() == 3 ? static_cast<uint32_t>(std::strtoul(Cmd_Argv(2), nullptr, 10)) : UINT32_MAX;
        auto assets = DB_T5OatProvider().EnumerateAssets(zoneId);
        size_t printed = 0;
        for (const auto &asset : assets)
        {
            if (filter != UINT32_MAX && asset.identity.generationAssetType != filter)
                continue;
            if (printed++ >= 200)
                break;
            Com_Printf(CON_CHANNEL_SYSTEM,
                       "JSG T5 asset zone=%llu type=%u typeName=%s rawName=%s normalizedName=%s referenceOnly=%u rootReadable=%u direct=%llu indirect=%llu owner=%llu\n",
                       static_cast<unsigned long long>(asset.zoneId), asset.identity.generationAssetType,
                       DBT5OatAssetProvider::AssetTypeName(asset.identity.generationAssetType), asset.rawName.c_str(),
                       asset.identity.normalizedName.c_str(), asset.referenceOnly ? 1 : 0, asset.rootReadable ? 1 : 0,
                       static_cast<unsigned long long>(asset.directDependencyCount),
                       static_cast<unsigned long long>(asset.indirectReferenceCount),
                       static_cast<unsigned long long>(asset.ownerToken));
        }
        Com_Printf(CON_CHANNEL_SYSTEM, "JSG T5 asset enumeration zone=%llu matching=%llu printed=%llu limit=200\n",
                   static_cast<unsigned long long>(zoneId), static_cast<unsigned long long>(assets.size()),
                   static_cast<unsigned long long>(std::min(printed, size_t{200})));
    }

    void __cdecl JSG_T5Dependencies_f()
    {
        const std::string nameSpace = Cmd_Argc() > 1 ? Cmd_Argv(1) : "nuketown";
        const auto records = DB_T5OatProvider().AuditDependencies(nameSpace);
        std::map<std::string, size_t> counts;
        size_t printedUnresolved = 0;
        for (const auto &record : records)
        {
            ++counts[record.kind + ":" + record.status];
            if ((record.status == "unresolved" || record.status == "owner-outside-loaded-namespace" ||
                 record.status == "invalid-dependency-pointer" || record.status == "invalid-dependency-array" ||
                 record.status == "invalid-indirect-reference-array") && printedUnresolved++ < 200)
                Com_Printf(CON_CHANNEL_SYSTEM,
                           "JSG T5 dependency namespace=%s sourceZone=%llu sourceType=%u source=%s kind=%s targetType=%u target=%s status=%s resolvedZone=%llu\n",
                           nameSpace.c_str(), static_cast<unsigned long long>(record.sourceZoneId), record.sourceType,
                           record.sourceName.c_str(), record.kind.c_str(), record.targetType, record.targetName.c_str(),
                           record.status.c_str(), static_cast<unsigned long long>(record.resolvedZoneId));
        }
        Com_Printf(CON_CHANNEL_SYSTEM, "JSG T5 dependency audit namespace=%s total=%llu unresolvedPrinted=%llu\n",
                   nameSpace.c_str(), static_cast<unsigned long long>(records.size()),
                   static_cast<unsigned long long>(std::min(printedUnresolved, size_t{200})));
        for (const auto &[key, value] : counts)
            Com_Printf(CON_CHANNEL_SYSTEM, "JSG T5 dependency class=%s count=%llu\n", key.c_str(),
                       static_cast<unsigned long long>(value));
    }

    void __cdecl JSG_T5World_f()
    {
        if (Cmd_Argc() > 3)
        {
            Com_Printf(CON_CHANNEL_SYSTEM, "Usage: jsg_t5_world [world-name] [surface-sample-count]\n");
            return;
        }
        const std::string worldName = Cmd_Argc() > 1 ? Cmd_Argv(1) : "mp_nuked";
        const uint32_t sampleCount = Cmd_Argc() > 2 ? static_cast<uint32_t>(std::strtoul(Cmd_Argv(2), nullptr, 10)) : 32;
        DBT5WorldValidation validation;
        std::string error;
        if (!DB_T5OatProvider().ValidateGfxWorld(DBT5ResolutionContext{}, worldName, sampleCount, validation, error))
        {
            Com_PrintWarning(CON_CHANNEL_SYSTEM, "JSG T5 world validation failed: %s\n", error.c_str());
            return;
        }
        Com_Printf(CON_CHANNEL_SYSTEM,
                   "JSG T5 world validated name=%s zone=%llu declaredSurfaces=%d staticSurfaces=%u readableSurfaces=%u vertices=%u vertexArray=%u indices=%d indexArray=%u invalidGeometry=%u unreadableMaterials=%u materialsOutsideLoadedZones=%u\n",
                   validation.worldName.c_str(), static_cast<unsigned long long>(validation.sourceZoneId),
                   validation.declaredSurfaceCount, validation.staticSurfaceCount, validation.surfacesReadable,
                   validation.vertexCount, validation.vertexArrayReadable ? 1 : 0, validation.indexCount,
                   validation.indexArrayReadable ? 1 : 0, validation.invalidGeometryRanges,
                   validation.unreadableMaterials, validation.materialsOutsideLoadedZones);
        for (const auto &note : validation.notes)
            Com_PrintWarning(CON_CHANNEL_SYSTEM, "JSG T5 world validation note: %s\n", note.c_str());
        for (const auto &surface : validation.surfaceSamples)
            Com_Printf(CON_CHANNEL_SYSTEM,
                       "JSG T5 surface world=%s index=%u firstVertex=%u vertexCount=%u baseIndex=%u triangles=%u material=%s geometryValid=%u materialReadable=%u materialOwned=%u\n",
                       validation.worldName.c_str(), surface.surfaceIndex, surface.firstVertex, surface.vertexCount,
                       surface.baseIndex, surface.triangleCount, surface.materialName.c_str(),
                       surface.geometryRangeValid ? 1 : 0, surface.materialReadable ? 1 : 0,
                       surface.materialOwnedByLoadedZone ? 1 : 0);
    }

    void __cdecl JSG_T5Material_f()
    {
        if (Cmd_Argc() < 2 || Cmd_Argc() > 3)
        {
            Com_Printf(CON_CHANNEL_SYSTEM, "Usage: jsg_t5_material <material-name> [create-shaders]\n");
            return;
        }
        const bool createShaders = Cmd_Argc() == 3 && std::atoi(Cmd_Argv(2)) != 0;
        PrintMaterial(Cmd_Argv(1), createShaders);
    }

    void __cdecl JSG_T5Image_f()
    {
        if (Cmd_Argc() != 2)
        {
            Com_Printf(CON_CHANNEL_SYSTEM, "Usage: jsg_t5_image <image-name>\n");
            return;
        }
        DBT5ResolutionContext context;
        DBT5AssetView view;
        std::string error;
        if (!DB_T5OatProvider().Resolve(context, T5::ASSET_TYPE_IMAGE, Cmd_Argv(1), view, error))
        {
            Com_PrintWarning(CON_CHANNEL_SYSTEM, "JSG T5 image lookup failed: %s\n", error.c_str());
            return;
        }
        const auto *image = view.As<T5::GfxImage>();
        if (!IsReadableRange(image, sizeof(T5::GfxImage)))
        {
            Com_PrintWarning(CON_CHANNEL_SYSTEM, "JSG T5 image root failed its readable-range check.\n");
            return;
        }
        std::string imageName;
        if (!ReadCString(image->name, imageName))
            imageName = "<unreadable-name>";
        size_t loadDefBytes = 0;
        bool loadDefReadable = false;
        if (image->texture.loadDef && IsReadableRange(image->texture.loadDef, offsetof(T5::GfxImageLoadDef, data)) &&
            image->texture.loadDef->resourceSize > 0 && image->texture.loadDef->resourceSize <= 128 * 1024 * 1024)
        {
            loadDefBytes = offsetof(T5::GfxImageLoadDef, data) + static_cast<size_t>(image->texture.loadDef->resourceSize);
            loadDefReadable = IsReadableRange(image->texture.loadDef, loadDefBytes);
        }
        const bool pixelsReadable = image->pixels && image->loadedSize > 0 && IsReadableRange(image->pixels, image->loadedSize);
        Com_Printf(CON_CHANNEL_SYSTEM,
                   "JSG T5 image name=%s zone=%llu size=%ux%ux%u mapType=%d semantic=%d category=%d mipCount=%d skippedMips=%d streaming=%d delayLoadPixels=%u baseSize=%u loadedSize=%u loadDefPresent=%u loadDefFormat=%d loadDefResourceBytes=%d loadDefReadable=%u pixelsReadable=%u\n",
                   imageName.c_str(), static_cast<unsigned long long>(view.handle.zoneId), image->width, image->height,
                   image->depth, static_cast<int>(image->mapType), static_cast<int>(image->semantic),
                   static_cast<int>(image->category), static_cast<int>(image->levelCount),
                   static_cast<int>(image->skippedMipLevels), static_cast<int>(image->streaming),
                   image->delayLoadPixels ? 1 : 0, image->baseSize, image->loadedSize,
                   image->texture.loadDef ? 1 : 0,
                   image->texture.loadDef && IsReadableRange(image->texture.loadDef, offsetof(T5::GfxImageLoadDef, data)) ? image->texture.loadDef->format : -1,
                   image->texture.loadDef && IsReadableRange(image->texture.loadDef, offsetof(T5::GfxImageLoadDef, data)) ? image->texture.loadDef->resourceSize : -1,
                   loadDefReadable ? 1 : 0, pixelsReadable ? 1 : 0);
    }

    void __cdecl JSG_T5Unload_f()
    {
        if (Cmd_Argc() < 2 || Cmd_Argc() > 3)
        {
            Com_Printf(CON_CHANNEL_SYSTEM, "Usage: jsg_t5_unload [namespace] <zone-id>\n");
            return;
        }
        const std::string nameSpace = Cmd_Argc() == 3 ? Cmd_Argv(1) : "nuketown";
        const char *zoneArg = Cmd_Argc() == 3 ? Cmd_Argv(2) : Cmd_Argv(1);
        std::string error;
        if (!DB_T5OatProvider().UnloadZone(nameSpace, _strtoui64(zoneArg, nullptr, 10), error))
            Com_PrintWarning(CON_CHANNEL_SYSTEM, "JSG T5 zone unload failed: %s\n", error.c_str());
        else
            Com_Printf(CON_CHANNEL_SYSTEM, "JSG T5 zone detached from namespace %s; outstanding asset views retain their OAT Zone lease.\n", nameSpace.c_str());
    }

    void __cdecl JSG_T5UnloadAll_f()
    {
        const std::string nameSpace = Cmd_Argc() > 1 ? Cmd_Argv(1) : "nuketown";
        DB_T5OatProvider().UnloadNamespace(nameSpace);
        Com_Printf(CON_CHANNEL_SYSTEM, "JSG T5 namespace unloaded name=%s; outstanding asset views retain their OAT Zone leases.\n",
                   nameSpace.c_str());
    }

    void __cdecl JSG_T5SelfTest_f()
    {
        if (Cmd_Argc() > 2)
        {
            Com_Printf(CON_CHANNEL_SYSTEM, "Usage: jsg_t5_selftest [cycles]\n");
            return;
        }
        const unsigned cycles = std::clamp(Cmd_Argc() > 1 ? static_cast<unsigned>(std::strtoul(Cmd_Argv(1), nullptr, 10)) : 2u, 1u, 5u);
        auto &provider = DB_T5OatProvider();
        const bool generationQualified = !(DBLogicalAssetIdentity{DBEngineGeneration::IW3, 6u, "same"} ==
                                            DBLogicalAssetIdentity{DBEngineGeneration::T5, T5::ASSET_TYPE_MATERIAL, "same"});
        const bool normalized = DBT5OatAssetProvider::NormalizeAssetName("\\Material\\TEST ") == "/material/test";
        std::string root;
        std::string error;
        if (!provider.DiscoverInstallation(root, error))
        {
            Com_PrintWarning(CON_CHANNEL_SYSTEM, "JSG T5 selftest blocked: %s\n", error.c_str());
            return;
        }
        provider.UnloadNamespace("jsg_t5_selftest");
        const auto zonePath = FormatPath(fs::path(root) / "zone" / "Common" / "mp_nuked.ff");
        const size_t baseZones = provider.ListZones("jsg_t5_selftest").size();
        DBT5ZoneRecord lower;
        DBT5ZoneRecord higher;
        const bool loadedLower = provider.LoadZone("jsg_t5_selftest", zonePath, 55, lower, error);
        const bool loadedHigher = loadedLower && provider.LoadZone("jsg_t5_selftest", zonePath, 57, higher, error);
        const bool failureRejected = !provider.LoadZone("jsg_t5_selftest", zonePath + ".missing", 99, higher, error) &&
                                     provider.ListZones("jsg_t5_selftest").size() == baseZones + (loadedLower ? 1 : 0) + (loadedHigher ? 1 : 0);
        bool duplicateIdentity = false;
        bool prioritySelected = false;
        bool exactZoneSelected = false;
        bool ambiguousRejected = false;
        bool staleDetected = false;
        bool reloadFreshId = false;
        uint32_t testType = UINT32_MAX;
        std::string testName;
        DBT5AssetHandle staleHandle;
        if (loadedHigher)
        {
            const auto lowerAssets = provider.EnumerateAssets(lower.zoneId);
            const auto first = std::ranges::find_if(lowerAssets, [](const DBT5AssetRecord &asset)
                                                    { return !asset.referenceOnly && asset.rootReadable; });
            if (first != lowerAssets.end())
            {
                testType = first->identity.generationAssetType;
                testName = first->identity.normalizedName;
                const auto higherAssets = provider.EnumerateAssets(higher.zoneId);
                duplicateIdentity = std::ranges::any_of(higherAssets, [&first](const DBT5AssetRecord &asset)
                                                        { return !asset.referenceOnly && asset.identity == first->identity; });
                DBT5ResolutionContext normal;
                normal.nameSpace = "jsg_t5_selftest";
                DBT5AssetView normalView;
                prioritySelected = provider.Resolve(normal, testType, testName, normalView, error) &&
                                   normalView.handle.zoneId == higher.zoneId;
                DBT5ResolutionContext exact = normal;
                exact.overridePolicy = DBT5OverridePolicy::ExactZone;
                exact.exactZoneId = lower.zoneId;
                DBT5AssetView exactView;
                exactZoneSelected = provider.Resolve(exact, testType, testName, exactView, error) &&
                                    exactView.handle.zoneId == lower.zoneId;
                DBT5ResolutionContext reject = normal;
                reject.overridePolicy = DBT5OverridePolicy::RejectAmbiguous;
                DBT5AssetView rejectView;
                ambiguousRejected = !provider.Resolve(reject, testType, testName, rejectView, error);
                DBT5AssetView staleView;
                if (provider.Resolve(normal, testType, testName, staleView, error))
                {
                    staleHandle = staleView.handle;
                    std::string unloadError;
                    if (provider.UnloadZone("jsg_t5_selftest", higher.zoneId, unloadError))
                    {
                        staleDetected = !provider.IsCurrent(staleHandle);
                        DBT5ZoneRecord reloaded;
                        if (provider.LoadZone("jsg_t5_selftest", zonePath, 58, reloaded, error))
                            reloadFreshId = reloaded.zoneId != higher.zoneId && !provider.IsCurrent(staleHandle);
                    }
                }
            }
        }
        bool cyclesPassed = loadedLower && loadedHigher;
        for (unsigned cycle = 0; cycle < cycles && cyclesPassed; ++cycle)
        {
            DBT5ZoneRecord repeated;
            if (!provider.LoadZone("jsg_t5_selftest", zonePath, static_cast<int>(60 + cycle), repeated, error))
            {
                cyclesPassed = false;
                break;
            }
            DBT5AssetView cycleView;
            DBT5ResolutionContext context;
            context.nameSpace = "jsg_t5_selftest";
            context.overridePolicy = DBT5OverridePolicy::ExactZone;
            context.exactZoneId = repeated.zoneId;
            if (testType != UINT32_MAX && !provider.Resolve(context, testType, testName, cycleView, error))
                cyclesPassed = false;
            std::string unloadError;
            if (!provider.UnloadZone("jsg_t5_selftest", repeated.zoneId, unloadError))
                cyclesPassed = false;
            if (testType != UINT32_MAX && cycleView && provider.IsCurrent(cycleView.handle))
                cyclesPassed = false;
        }
        const bool allPassed = generationQualified && normalized && loadedLower && loadedHigher && failureRejected &&
                               duplicateIdentity && prioritySelected && exactZoneSelected && ambiguousRejected &&
                               staleDetected && reloadFreshId && cyclesPassed;
        Com_Printf(CON_CHANNEL_SYSTEM,
                   "JSG T5 selftest result=%s generationIdentity=%u nameNormalization=%u failedLoadRollback=%u sameIdentityAcrossZones=%u priorityOverride=%u exactZone=%u rejectAmbiguous=%u staleHandle=%u reloadFreshZoneId=%u repeatedLoadUnloadCycles=%u cycleCount=%u testType=%u testName=%s\n",
                   allPassed ? "passed" : "failed", generationQualified ? 1 : 0, normalized ? 1 : 0,
                   failureRejected ? 1 : 0, duplicateIdentity ? 1 : 0, prioritySelected ? 1 : 0,
                   exactZoneSelected ? 1 : 0, ambiguousRejected ? 1 : 0, staleDetected ? 1 : 0,
                   reloadFreshId ? 1 : 0, cyclesPassed ? 1 : 0, cycles, testType,
                   testName.empty() ? "<none>" : testName.c_str());
        provider.UnloadNamespace("jsg_t5_selftest");
    }
}

void DB_T5OatRegisterCommands()
{
    Cmd_AddCommandInternal("jsg_t5_discover", JSG_T5Discover_f, &jsgT5DiscoverCommand);
    Cmd_AddCommandInternal("jsg_t5_load_nuketown", JSG_T5LoadNuketown_f, &jsgT5LoadNuketownCommand);
    Cmd_AddCommandInternal("jsg_t5_list", JSG_T5List_f, &jsgT5ListCommand);
    Cmd_AddCommandInternal("jsg_t5_assets", JSG_T5Assets_f, &jsgT5AssetsCommand);
    Cmd_AddCommandInternal("jsg_t5_dependencies", JSG_T5Dependencies_f, &jsgT5DependenciesCommand);
    Cmd_AddCommandInternal("jsg_t5_world", JSG_T5World_f, &jsgT5WorldCommand);
    Cmd_AddCommandInternal("jsg_t5_material", JSG_T5Material_f, &jsgT5MaterialCommand);
    Cmd_AddCommandInternal("jsg_t5_image", JSG_T5Image_f, &jsgT5ImageCommand);
    Cmd_AddCommandInternal("jsg_t5_unload", JSG_T5Unload_f, &jsgT5UnloadCommand);
    Cmd_AddCommandInternal("jsg_t5_unload_all", JSG_T5UnloadAll_f, &jsgT5UnloadAllCommand);
    Cmd_AddCommandInternal("jsg_t5_selftest", JSG_T5SelfTest_f, &jsgT5SelfTestCommand);
}
#endif
