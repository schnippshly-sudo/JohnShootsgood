#include "gfx_d3d/r_material_native_contracts.h"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace
{
int g_failures = 0;

void Check(bool condition, const char *description)
{
    if (condition)
        return;
    std::fprintf(stderr, "FAIL: %s\n", description);
    ++g_failures;
}

struct TestArena
{
    void *blocks[8]{};
    size_t count = 0;

    void *operator()(uint32_t bytes)
    {
        if (count == sizeof(blocks) / sizeof(blocks[0]))
            return nullptr;
        void *block = std::malloc(bytes ? bytes : 1);
        if (block)
            blocks[count++] = block;
        return block;
    }

    ~TestArena()
    {
        while (count)
            std::free(blocks[--count]);
    }
};

uintptr_t PointerMarker(uintptr_t lowBits)
{
#if UINTPTR_MAX > UINT32_MAX
    return (static_cast<uintptr_t>(1) << 40) | lowBits;
#else
    return static_cast<uintptr_t>(0x12340000u) | (lowBits & 0xFFFFu);
#endif
}

bool TestDuplicateMaterial()
{
    Material source{};
    source.info.name = "source_material";
    source.techniqueSet = reinterpret_cast<MaterialTechniqueSet *>(PointerMarker(0x1234));
    source.stateBitsCount = 2;
    source.textureCount = 1;
    source.constantCount = 1;

    GfxStateBits stateBits[2]{};
    std::memset(stateBits, 0x35, sizeof(stateBits));
    source.stateBitsTable = stateBits;

    MaterialTextureDef texture{};
    texture.nameHash = 0xAABBCCDDu;
    texture.u.image = reinterpret_cast<GfxImage *>(PointerMarker(0x5678));
    source.textureTable = &texture;

    MaterialConstantDef constant{};
    constant.nameHash = 0x10203040u;
    constant.literal[0] = 1.25f;
    constant.literal[1] = -3.5f;
    source.constantTable = &constant;

    TestArena arena;
    Material *copy = MaterialNativeContracts::DuplicateMaterial(
        &source,
        "duplicated_material",
        [&arena](uint32_t bytes) { return arena(bytes); });

    Check(copy != nullptr, "material duplication allocates the native record");
    if (!copy)
        return false;

    Check(std::strcmp(copy->info.name, "duplicated_material") == 0, "material name is stored after sizeof(Material)");
    Check(reinterpret_cast<uintptr_t>(copy->info.name) == reinterpret_cast<uintptr_t>(copy + 1),
          "material name pointer uses the native Material stride");
    Check(copy->techniqueSet == source.techniqueSet, "high-address technique-set pointer survives the struct copy");
    Check(copy->stateBitsTable != source.stateBitsTable, "state bits are deep copied");
    Check(std::memcmp(copy->stateBitsTable, stateBits, sizeof(stateBits)) == 0, "state bits preserve their native bytes");
    Check(copy->textureTable != source.textureTable, "texture table is deep copied");
    Check(copy->textureTable[0].u.image == texture.u.image, "high-address image pointer survives table copy");
    Check(copy->constantTable != source.constantTable, "constant table is deep copied");
    Check(std::memcmp(copy->constantTable, &constant, sizeof(constant)) == 0, "constant table preserves its native bytes");

#if UINTPTR_MAX > UINT32_MAX
    Check(reinterpret_cast<uintptr_t>(copy->info.name) > UINT32_MAX, "material name allocation is above 4 GiB");
    Check(reinterpret_cast<uintptr_t>(copy->textureTable) > UINT32_MAX, "texture table allocation is above 4 GiB");
#endif
    return true;
}

bool TestTechniqueLayoutAndCopies()
{
    using namespace MaterialNativeContracts;

    TechniqueStorageLayout layout{};
    Check(CalculateTechniqueStorageLayout(2, sizeof("zprepass"), &layout), "two-pass technique layout is representable");
    Check(layout.passArrayBytes == sizeof(MaterialPass) * 2, "pass array uses native MaterialPass stride");
    Check(layout.stateMapsOffset == offsetof(MaterialTechnique, passArray) + sizeof(MaterialPass) * 2,
          "state maps follow the full native pass array");
    Check(layout.nameOffset == layout.stateMapsOffset + sizeof(MaterialStateMap *) * 2,
          "technique name follows native state-map pointers");
    Check(!CalculateTechniqueStorageLayout(0, 1, &layout), "zero-pass technique layout is rejected");
    Check(!CalculateTechniqueStorageLayout(1, SIZE_MAX, &layout), "overflowing technique allocation is rejected");

    MaterialPass passes[2]{};
    passes[0].vertexDecl = reinterpret_cast<MaterialVertexDeclaration *>(PointerMarker(0x100));
    passes[0].vertexShader = reinterpret_cast<MaterialVertexShader *>(PointerMarker(0x200));
    passes[0].pixelShader = reinterpret_cast<MaterialPixelShader *>(PointerMarker(0x300));
    passes[0].args = reinterpret_cast<MaterialShaderArgument *>(PointerMarker(0x400));
    passes[0].perPrimArgCount = 2;
    passes[1].vertexDecl = reinterpret_cast<MaterialVertexDeclaration *>(PointerMarker(0x500));
    passes[1].vertexShader = reinterpret_cast<MaterialVertexShader *>(PointerMarker(0x600));
    passes[1].pixelShader = reinterpret_cast<MaterialPixelShader *>(PointerMarker(0x700));
    passes[1].args = reinterpret_cast<MaterialShaderArgument *>(PointerMarker(0x800));
    passes[1].stableArgCount = 3;

    MaterialStateMap *stateMaps[2] = {
        reinterpret_cast<MaterialStateMap *>(PointerMarker(0x900)),
        reinterpret_cast<MaterialStateMap *>(PointerMarker(0xA00))};
    TestArena arena;
    MaterialTechnique *technique = CreateTechnique(
        "zprepass",
        0x20,
        2,
        passes,
        stateMaps,
        true,
        [&arena](uint32_t bytes) { return arena(bytes); });

    Check(technique != nullptr, "technique allocation succeeds");
    if (!technique)
        return false;

    Check(technique->passCount == 2, "technique pass count is written by field");
    Check(technique->flags == 0x2Cu, "zprepass and optional-source flags preserve semantics");
    Check(std::strcmp(technique->name, "zprepass") == 0, "technique name pointer addresses trailing name bytes");
    Check(std::memcmp(technique->passArray, passes, sizeof(passes)) == 0, "pass records preserve native pointer fields and stride");
    const auto *actualMaps = GetTechniqueStateMaps(technique);
    Check(actualMaps[0] == stateMaps[0] && actualMaps[1] == stateMaps[1], "state-map pointers preserve native values");
#if UINTPTR_MAX > UINT32_MAX
    Check(reinterpret_cast<uintptr_t>(technique->name) > UINT32_MAX, "technique name pointer is above 4 GiB");
    Check(reinterpret_cast<uintptr_t>(technique->passArray[0].args) > UINT32_MAX, "pass argument pointer is above 4 GiB");
    Check(reinterpret_cast<uintptr_t>(actualMaps[1]) > UINT32_MAX, "state-map pointer is above 4 GiB");
#endif
    return g_failures == 0;
}

bool TestRawMaterialStorageContracts()
{
    using namespace MaterialNativeContracts;
    TestArena arena;
    constexpr char name[] = "record_name";

    uint32_t stateMapBytes = 0;
    Check(CalculateRecordWithTailBytes<MaterialStateMap>(sizeof(name), &stateMapBytes),
          "state-map tail allocation size is representable");
    Check(stateMapBytes == sizeof(MaterialStateMap) + sizeof(name),
          "state-map allocation uses its native record size");
    MaterialStateMap *stateMap = AllocateRecordWithTail<MaterialStateMap>(
        sizeof(name), [&arena](uint32_t bytes) { return arena(bytes); });
    Check(stateMap != nullptr, "native state-map record allocates");
    if (stateMap)
    {
        stateMap->name = reinterpret_cast<const char *>(stateMap + 1);
        std::memcpy(const_cast<char *>(stateMap->name), name, sizeof(name));
        Check(std::strcmp(stateMap->name, name) == 0, "state-map trailing name follows native pointer table");
    }

    uint32_t techniqueSetBytes = 0;
    Check(CalculateRecordWithTailBytes<MaterialTechniqueSet>(sizeof(name), &techniqueSetBytes),
          "technique-set tail allocation size is representable");
    Check(techniqueSetBytes == sizeof(MaterialTechniqueSet) + sizeof(name),
          "technique-set allocation uses its native record size");
    MaterialTechniqueSet *techniqueSet = AllocateRecordWithTail<MaterialTechniqueSet>(
        sizeof(name), [&arena](uint32_t bytes) { return arena(bytes); });
    Check(techniqueSet != nullptr, "native technique-set record allocates");
    if (techniqueSet)
    {
        techniqueSet->name = reinterpret_cast<const char *>(techniqueSet + 1);
        std::memcpy(const_cast<char *>(techniqueSet->name), name, sizeof(name));
        techniqueSet->remappedTechniqueSet = reinterpret_cast<MaterialTechniqueSet *>(PointerMarker(0x1234));
        Check(std::strcmp(techniqueSet->name, name) == 0, "technique-set name follows native pointer array");
        Check(techniqueSet->remappedTechniqueSet == reinterpret_cast<MaterialTechniqueSet *>(PointerMarker(0x1234)),
              "technique-set pointer retains native width");
    }

    uint32_t textureBytes = 0;
    Check(CalculateArrayStorageBytes<MaterialTextureDef>(2, &textureBytes), "texture array size is representable");
    Check(textureBytes == sizeof(MaterialTextureDef) * 2, "texture stride uses the native pointer-bearing type");
    MaterialTextureDef *textures = AllocateArray<MaterialTextureDef>(
        2, [&arena](uint32_t bytes) { return arena(bytes); });
    Check(textures != nullptr, "native texture table allocates");
    if (textures)
    {
        textures[0].u.image = reinterpret_cast<GfxImage *>(PointerMarker(0x5678));
        Check(textures[0].u.image == reinterpret_cast<GfxImage *>(PointerMarker(0x5678)),
              "texture image pointer survives its native-width table slot");
    }

    LayeredMaterialStorageLayout layout{};
    Check(CalculateLayeredMaterialStorageLayout(2, 3, sizeof(name), &layout),
          "layered material storage is representable");
    Check(layout.textureOffset == sizeof(Material), "layered textures follow the native Material record");
    Check(layout.textureBytes == sizeof(MaterialTextureDef) * 2, "layered texture storage uses native stride");
    Check(layout.constantOffset == layout.textureOffset + layout.textureBytes,
          "layered constants follow all texture records");
    Check(layout.constantBytes == sizeof(MaterialConstantDef) * 3, "layered constant storage uses declared stride");
    Check(layout.nameOffset == layout.constantOffset + layout.constantBytes,
          "layered name follows both native tables");
    Check(layout.totalBytes == layout.nameOffset + sizeof(name), "layered allocation covers all records and name bytes");
    Check(!CalculateLayeredMaterialStorageLayout(SIZE_MAX, 1, sizeof(name), &layout),
          "overflowing layered material allocation is rejected");
#if UINTPTR_MAX > UINT32_MAX
    if (textures)
        Check(reinterpret_cast<uintptr_t>(textures) > UINT32_MAX, "raw material texture allocation is above 4 GiB");
#endif
    return g_failures == 0;
}
} // namespace

int main()
{
    TestDuplicateMaterial();
    TestTechniqueLayoutAndCopies();
    TestRawMaterialStorageContracts();
    if (!g_failures)
        std::puts("Material native contracts: all checks passed");
    return g_failures ? 1 : 0;
}
