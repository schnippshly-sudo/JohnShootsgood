#define NOMINMAX
#include "t5_native_images.h"
#define XBlock T5OatZoneBlock
#include <Game/T5/T5.h>
#undef XBlock
#include <Image/IwiLoader.h>
#include <SearchPath/IWD.h>
#include <Windows.h>
#include <Wincrypt.h>
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <map>
#include <sstream>
#include <stdexcept>
#include <vector>

namespace
{
    namespace fs = std::filesystem;
    using Microsoft::WRL::ComPtr;
    void Require(bool ok, const std::string &message)
    {
        if (!ok) throw std::runtime_error(message);
    }
    void Check(HRESULT hr, const char *operation)
    {
        if (FAILED(hr))
        {
            std::ostringstream s;
            s << operation << " failed, HRESULT 0x" << std::hex << static_cast<uint32_t>(hr);
            throw std::runtime_error(s.str());
        }
    }
    bool Readable(const void *p, size_t bytes)
    {
        if (!p || !bytes) return false;
        auto at = reinterpret_cast<uintptr_t>(p);
        if (bytes > UINTPTR_MAX - at) return false;
        const auto end = at + bytes;
        while (at < end)
        {
            MEMORY_BASIC_INFORMATION m{};
            if (!VirtualQuery(reinterpret_cast<void *>(at), &m, sizeof(m)) ||
                m.State != MEM_COMMIT || (m.Protect & (PAGE_NOACCESS | PAGE_GUARD))) return false;
            const auto next = reinterpret_cast<uintptr_t>(m.BaseAddress) + m.RegionSize;
            if (next <= at) return false;
            at = next;
        }
        return true;
    }
    std::string Hash(const void *data, size_t size)
    {
        HCRYPTPROV provider = 0;
        HCRYPTHASH hash = 0;
        Require(CryptAcquireContextW(&provider, nullptr, nullptr, PROV_RSA_AES, CRYPT_VERIFYCONTEXT) != 0, "CryptAcquireContext");
        if (!CryptCreateHash(provider, CALG_SHA_256, 0, 0, &hash))
        {
            CryptReleaseContext(provider, 0);
            throw std::runtime_error("CryptCreateHash");
        }
        std::array<BYTE, 32> result{};
        DWORD length = static_cast<DWORD>(result.size());
        bool ok = CryptHashData(hash, static_cast<const BYTE *>(data), static_cast<DWORD>(size), 0) &&
                  CryptGetHashParam(hash, HP_HASHVAL, result.data(), &length, 0);
        CryptDestroyHash(hash);
        CryptReleaseContext(provider, 0);
        Require(ok, "SHA256 failed");
        std::ostringstream s;
        for (BYTE b : result) s << std::hex << std::setw(2) << std::setfill('0') << unsigned(b);
        return s.str();
    }
    unsigned Mips(unsigned w, unsigned h, unsigned d, bool noMips)
    {
        unsigned n = 1;
        while (!noMips && (w > 1 || h > 1 || d > 1))
        {
            w = std::max(1u, w >> 1); h = std::max(1u, h >> 1); d = std::max(1u, d >> 1); ++n;
        }
        return n;
    }
    struct Layout { size_t row; unsigned rows; };
    Layout GetLayout(D3DFORMAT format, unsigned w, unsigned h)
    {
        if (format == D3DFMT_DXT1 || format == D3DFMT_DXT3 || format == D3DFMT_DXT5)
            return { size_t((w + 3) / 4) * (format == D3DFMT_DXT1 ? 8 : 16), (h + 3) / 4 };
        unsigned bytes = 0;
        switch (format)
        {
        case D3DFMT_A8R8G8B8: case D3DFMT_X8R8G8B8: case D3DFMT_G16R16: bytes = 4; break;
        case D3DFMT_R8G8B8: bytes = 3; break;
        case D3DFMT_R5G6B5: case D3DFMT_A8L8: bytes = 2; break;
        case D3DFMT_L8: case D3DFMT_A8: bytes = 1; break;
        case D3DFMT_A16B16G16R16F: bytes = 8; break;
        default: throw std::runtime_error("Unsupported native image format");
        }
        return { size_t(w) * bytes, h };
    }
    std::string Csv(const std::string &s)
    {
        std::string out = "\"";
        for (char c : s) { if (c == '"') out += '"'; out += c; }
        return out + '"';
    }
    uint16_t U16(const unsigned char *p) { uint16_t v; std::memcpy(&v, p, 2); return v; }
    uint32_t U32(const unsigned char *p) { uint32_t v; std::memcpy(&v, p, 4); return v; }
    // Validate sizes before handing the stream to OAT, which allocates from
    // the dimensions in the header before passing supported formats to OAT.
    void ValidateIwi(const std::string &data)
    {
        const auto *p = reinterpret_cast<const unsigned char *>(data.data());
        Require(data.size() >= 48 && !std::memcmp(p, "IWi", 3) && p[3] == 13, "Expected IWI v13");
        Require((p[4] >= 1 && p[4] <= 5) || (p[4] >= 11 && p[4] <= 13), "Unsupported IWI format");
        const unsigned w = U16(p + 6), h = U16(p + 8), d = U16(p + 10);
        Require(w && h && w <= 8192 && h <= 8192 && d == 1 && !(p[5] & 8), "Unsupported IWI dimensions");
        const bool cube = (p[5] & 4) != 0;
        Require(!cube || w == h, "Invalid cube dimensions");
        unsigned levels = Mips(w, h, d, (p[5] & 2) != 0);
        size_t size = 48;
        for (int l = int(levels) - 1; l >= 0; --l)
        {
            const D3DFORMAT formats[] = {D3DFMT_UNKNOWN, D3DFMT_A8R8G8B8, D3DFMT_R8G8B8,
                D3DFMT_A8L8, D3DFMT_L8, D3DFMT_A8};
            const D3DFORMAT format = p[4] <= 5 ? formats[p[4]] :
                p[4] == 11 ? D3DFMT_DXT1 : p[4] == 12 ? D3DFMT_DXT3 : D3DFMT_DXT5;
            auto layout = GetLayout(format, std::max(1u, w >> l), std::max(1u, h >> l));
            size += layout.row * layout.rows * (cube ? 6 : 1);
            if (l < 8) Require(size == U32(p + 16 + 4 * l), "Invalid IWI mip size table");
        }
        Require(size == data.size(), "Invalid IWI payload size");
    }
}

std::string T5NativeSha256(const void *data, size_t size) { return Hash(data, size); }

struct T5NativeImages::Impl
{
    IDirect3DDevice9 *device;
    fs::path root, output;
    struct Archive { std::string path; std::unique_ptr<ISearchPath> reader; };
    std::vector<Archive> archives;
    // The key includes the concrete zone identity and lifetime. This object
    // is scoped to one device and is destroyed before a reset.
    std::map<std::string, T5NativeImage> images;
    std::ofstream inventory, subresources;
    bool opened = false;

    Impl(IDirect3DDevice9 *d, fs::path r, fs::path out) : device(d), root(std::move(r)), output(std::move(out))
    {
        Require(device != nullptr, "No D3D9 device");
        fs::create_directories(output);
        inventory.open(output / "Texture_Upload_Inventory.csv");
        subresources.open(output / "Texture_Subresource_Validation.csv");
        Require(inventory && subresources, "Cannot open texture evidence");
        inventory << "name,zone_id,owner_token,source,archive,entry,sha256,iwi_version,native_format,loaddef_flags,iwi_flags,gpu_format,width,height,levels,faces,create_hr,upload_hr,device,residency\n";
        subresources << "name,face,level,width,height,source_row_bytes,rows,source_bytes,gpu_pitch,upload_hr,readback_match\n";
    }
    void OpenArchives()
    {
        if (opened) return;
        opened = true;
        std::vector<fs::path> paths;
        for (const auto &entry : fs::directory_iterator(root / "main"))
            if (entry.is_regular_file() && entry.path().extension() == ".iwd") paths.push_back(entry.path());
        // Retail main archives use zero-padded iw_NN names. Later archives
        // take precedence. The chosen archive is recorded for each image.
        std::sort(paths.rbegin(), paths.rend());
        for (const auto &path : paths)
        {
            auto reader = iwd::LoadFromFile(path.string());
            if (reader) archives.push_back({path.string(), std::move(reader)});
        }
    }
    const T5NativeImage &Upload(const DBT5AssetView &view)
    {
        const auto &h = view.handle;
        const std::string key = std::to_string(h.zoneId) + ":" + std::to_string(h.ownerToken) + ":" +
                                std::to_string(h.lifetimeRevision) + ":" + h.identity.normalizedName;
        auto found = images.find(key);
        if (found != images.end()) return found->second;
        const auto *image = view.As<T5::GfxImage>();
        Require(view && Readable(image, sizeof(*image)), "Invalid native image");
        Require(h.identity.generationAssetType == T5::ASSET_TYPE_IMAGE, "Expected T5 image");
        const auto *def = image->texture.loadDef;
        Require(Readable(def, offsetof(T5::GfxImageLoadDef, data)), "Invalid T5 load definition");
        const unsigned w = image->width, height = image->height, depth = std::max(1u, unsigned(image->depth));
        const unsigned faces = image->mapType == T5::MAPTYPE_CUBE ? 6u : 1u;
        Require((image->mapType == T5::MAPTYPE_2D || faces == 6) && w && height && depth == 1 &&
                w <= 8192 && height <= 8192 && (faces == 1 || w == height), "Unsupported native image dimensions");
        const auto flags = static_cast<unsigned char>(def->flags);
        D3DFORMAT format = static_cast<D3DFORMAT>(def->format);
        unsigned levels = Mips(w, height, depth, (flags & 2) != 0);
        std::string archive, entry, payload, sha;
        std::optional<image::IwiLoaderResult> iwi;
        int version = 0;
        const bool embedded = def->resourceSize > 0;
        if (embedded)
        {
            Require(def->resourceSize <= 128 * 1024 * 1024 &&
                    Readable(def->data, def->resourceSize), "Invalid embedded payload");
            sha = Hash(def->data, def->resourceSize);
        }
        else
        {
            OpenArchives();
            entry = "images/" + h.identity.normalizedName + ".iwi";
            for (auto &candidate : archives)
            {
                auto file = candidate.reader->Open(entry);
                if (!file.IsOpen()) continue;
                Require(file.m_length >= 48 && file.m_length <= 128 * 1024 * 1024, "Invalid IWI length");
                payload.resize(static_cast<size_t>(file.m_length));
                file.m_stream->read(payload.data(), file.m_length);
                Require(file.m_stream->gcount() == file.m_length, "Truncated IWI archive entry");
                archive = candidate.path;
                break;
            }
            Require(!archive.empty(), "Missing original IWI: " + entry);
            ValidateIwi(payload);
            sha = Hash(payload.data(), payload.size());
            std::istringstream stream(payload, std::ios::binary);
            iwi = image::LoadIwi(stream);
            Require(iwi && iwi->m_texture, "OAT failed to decode IWI");
            version = 13;
            const auto &texture = *iwi->m_texture;
            Require(texture.GetWidth() == w && texture.GetHeight() == height &&
                    unsigned(texture.GetFaceCount()) == faces, "IWI and native image dimensions disagree");
            const auto decodedFormat = static_cast<D3DFORMAT>(texture.GetFormat()->GetD3DFormat());
            // IWI storage may differ from the load definition's GPU format.
            // Upload the validated IWI subresources using their decoded format.
            format = decodedFormat;
            levels = texture.HasMipMaps() ? unsigned(texture.GetMipMapCount()) : 1;
        }
        size_t total = 0;
        for (unsigned l = 0; l < levels; ++l)
        {
            auto layout = GetLayout(format, std::max(1u, w >> l), std::max(1u, height >> l));
            total += layout.row * layout.rows * faces;
        }
        if (embedded) Require(total == size_t(def->resourceSize), "Embedded payload size disagrees with native layout");
        T5NativeImage result;
        result.owner = view; result.format = format; result.levels = levels;
        ComPtr<IDirect3DTexture9> tex;
        ComPtr<IDirect3DCubeTexture9> cube;
        HRESULT create = faces == 6
            ? device->CreateCubeTexture(w, levels, 0, format, D3DPOOL_MANAGED, cube.GetAddressOf(), nullptr)
            : device->CreateTexture(w, height, levels, 0, format, D3DPOOL_MANAGED, tex.GetAddressOf(), nullptr);
        Check(create, "CreateTexture");
        if (faces == 6) Check(cube.As(&result.texture), "Query cube texture");
        else Check(tex.As(&result.texture), "Query 2D texture");
        // Embedded load definitions use face-major, largest mip first. OAT
        // exposes IWI data by face and level after reading its mip-major file.
        size_t offset = 0;
        for (unsigned face = 0; face < faces; ++face)
            for (unsigned l = 0; l < levels; ++l)
            {
                unsigned mw = std::max(1u, w >> l), mh = std::max(1u, height >> l);
                auto layout = GetLayout(format, mw, mh);
                size_t size = layout.row * layout.rows;
                const void *src = embedded ? static_cast<const void *>(def->data + offset)
                    : static_cast<const void *>(iwi->m_texture->GetBufferForMipLevel(l, face));
                Require(src != nullptr, "Missing texture subresource");
                if (!embedded) Require(iwi->m_texture->GetSizeOfMipLevel(l) == size, "OAT subresource size mismatch");
                D3DLOCKED_RECT lock{};
                auto lockSub = [&]() { return faces == 6 ? cube->LockRect(static_cast<D3DCUBEMAP_FACES>(face), l, &lock, nullptr, 0) : tex->LockRect(l, &lock, nullptr, 0); };
                auto unlockSub = [&]() { return faces == 6 ? cube->UnlockRect(static_cast<D3DCUBEMAP_FACES>(face), l) : tex->UnlockRect(l); };
                HRESULT upload = lockSub();
                Check(upload, "LockRect");
                if (lock.Pitch < 0 || size_t(lock.Pitch) < layout.row)
                {
                    unlockSub();
                    throw std::runtime_error("GPU row pitch is too small");
                }
                for (unsigned row = 0; row < layout.rows; ++row)
                    std::memcpy(static_cast<char *>(lock.pBits) + size_t(row) * lock.Pitch,
                                static_cast<const char *>(src) + size_t(row) * layout.row, layout.row);
                const int pitch = lock.Pitch;
                upload = unlockSub();
                Check(upload, "UnlockRect");
                lock = {};
                Check(lockSub(), "Readback LockRect");
                bool match = lock.Pitch >= 0 && size_t(lock.Pitch) >= layout.row;
                for (unsigned row = 0; match && row < layout.rows; ++row)
                    match = !std::memcmp(static_cast<const char *>(lock.pBits) + size_t(row) * lock.Pitch,
                                         static_cast<const char *>(src) + size_t(row) * layout.row, layout.row);
                Check(unlockSub(), "Readback UnlockRect");
                Require(match, "Texture upload readback mismatch");
                subresources << Csv(h.identity.normalizedName) << ',' << face << ',' << l << ',' << mw << ',' << mh << ','
                    << layout.row << ',' << layout.rows << ',' << size << ',' << pitch << ",0,1\n";
                offset += size;
            }
        D3DDEVICE_CREATION_PARAMETERS params{};
        Check(device->GetCreationParameters(&params), "GetCreationParameters");
        inventory << Csv(h.identity.normalizedName) << ',' << h.zoneId << ',' << h.ownerToken << ','
            << (embedded ? "embedded" : "iwi") << ',' << Csv(archive) << ',' << Csv(entry) << ',' << sha << ','
            << version << ',' << unsigned(static_cast<uint32_t>(def->format)) << ',' << unsigned(flags) << ','
            << (embedded ? -1 : int(static_cast<unsigned char>(payload[5]))) << ','
            << unsigned(format) << ',' << w << ',' << height << ',' << levels << ',' << faces
            << ",0,0," << static_cast<const void *>(device) << ",resident\n";
        return images.emplace(key, std::move(result)).first->second;
    }
};

T5NativeImages::T5NativeImages(IDirect3DDevice9 *device, const fs::path &install, const fs::path &output)
    : impl(std::make_unique<Impl>(device, install, output)) {}
T5NativeImages::~T5NativeImages() = default;
const T5NativeImage &T5NativeImages::Upload(const DBT5AssetView &view) { return impl->Upload(view); }
void T5NativeImages::FlushInventory() { impl->inventory.flush(); impl->subresources.flush(); }
