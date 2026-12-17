#pragma once

#include <stddef.h>
#include <stdio.h>

enum DevEventType : __int32
{                                       // ...
    EVENT_ACTIVATE = 0x0,
    EVENT_DEACTIVATE = 0x1,
    EVENT_ACCEPT = 0x2,
    EVENT_UPDATE = 0x3,
    EVENT_DRAW = 0x4,
    EVENT_SAVE = 0x5,
};

struct DevGraph // sizeof=0x20 on Win32, 0x38 on native x64
{                                       // ...
    float (*knots)[2];                  // ...
    int *knotCount;                     // ...
    int knotCountMax;                   // ...
    int selectedKnot;
    void(__cdecl *eventCallback)(const DevGraph *, DevEventType, int); // ...
    void(__cdecl *textCallback)(const DevGraph *, const float, const float, char *, const int);
    void *data;                         // ...
    bool disableEditingEndPoints;       // ...
    // padding byte
    // padding byte
    // padding byte
};
static_assert(sizeof(DevGraph) == (sizeof(void *) == 8 ? 0x38 : 0x20));
static_assert(offsetof(DevGraph, eventCallback) == (sizeof(void *) == 8 ? 0x18 : 0x10));
static_assert(offsetof(DevGraph, textCallback) == (sizeof(void *) == 8 ? 0x20 : 0x14));

struct GraphFloat // sizeof=0x168 on Win32, 0x180 on native x64
{                                       // ...
    char name[64];
    float knots[32][2];
    int knotCount;
    float scale;
    DevGraph devguiGraph;
};
static_assert(offsetof(GraphFloat, devguiGraph) == 0x148);
static_assert(sizeof(GraphFloat) == (sizeof(void *) == 8 ? 0x180 : 0x168));

inline void GraphFloat_FormatDevGuiText(
    const GraphFloat *owner,
    float inputX,
    float inputY,
    char *text,
    int textCapacity)
{
    snprintf(text, textCapacity, "Fraction: %.3f, Value: %.3f", inputX, inputY * owner->scale);
}

void __cdecl GraphFloat_Load(GraphFloat *graph, char *fileName, float scale);
void __cdecl GraphFloat_ParseBuffer(GraphFloat *graph, const char *buffer, char *fileName);
void __cdecl GraphFloat_CreateDevGui(GraphFloat *graph, const char *devguiPath);
void __cdecl GraphFloat_DevGuiCB_Event(const DevGraph *graph, DevEventType event, int localClientNum);
void __cdecl GraphFloat_SaveToFile(const GraphFloat *graph);
void __cdecl GraphFloat_DevGuiCB_Text(
    const DevGraph *devGuiGraph,
    float inputX,
    float inputY,
    char *text,
    int textCapacity);
