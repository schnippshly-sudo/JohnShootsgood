#pragma once

#include <cstdint>

struct GfxPackedVertex;

struct XSurfaceCollisionAabb // sizeof=0xC
{                                       // ...
    uint16_t mins[3];
    uint16_t maxs[3];
};

struct XSurfaceCollisionNode // sizeof=0x10
{
    XSurfaceCollisionAabb aabb;
    uint16_t childBeginIndex;
    uint16_t childCount;
};

struct XSurfaceCollisionLeaf // sizeof=0x2
{
    uint16_t triangleBeginIndex;
};

struct XSurfaceCollisionTree // sizeof=0x28
{
    float trans[3];
    float scale[3];
    uint32_t nodeCount;
    XSurfaceCollisionNode *nodes;
    uint32_t leafCount;
    XSurfaceCollisionLeaf *leafs;
};
static_assert(sizeof(XSurfaceCollisionTree) == (sizeof(void *) == 8 ? 56 : 40));
struct XRigidVertList // sizeof=0xC
{                                       // ...
    uint16_t boneOffset;        // ...
    uint16_t vertCount;         // ...
    uint16_t triOffset;         // ...
    uint16_t triCount;          // ...
    XSurfaceCollisionTree *collisionTree;
};
static_assert(sizeof(XRigidVertList) == (sizeof(void *) == 8 ? 16 : 12));

struct XSurfaceVertexInfo // sizeof=0xC
{                                       // ...
    __int16 vertCount[4];
    uint16_t *vertsBlend;
};
static_assert(sizeof(XSurfaceVertexInfo) == (sizeof(void *) == 8 ? 16 : 12));

// Runtime-converted surfaces keep their geometry in CPU-owned memory rather
// than in a loaded DB zone's GPU buffers.
constexpr uint8_t XSURFACE_RUNTIME_CPU_ZONE_HANDLE = 0xFF;

struct XSurface // sizeof=0x38
{
    unsigned __int8 tileMode;
    bool deformed;
    uint16_t vertCount;
    uint16_t triCount;
    unsigned __int8 zoneHandle;
    // padding byte
    uint16_t baseTriIndex;
    uint16_t baseVertIndex;
    uint16_t *triIndices;
    XSurfaceVertexInfo vertInfo;
    GfxPackedVertex *verts0;
    uint32_t vertListCount;
    XRigidVertList *vertList;
    int partBits[4];
};
static_assert(sizeof(XSurface) == (sizeof(void *) == 8 ? 80 : 56));
