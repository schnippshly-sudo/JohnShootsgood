#pragma once

#include <cstring>

#include "devgui.h"

namespace DevGuiNativeContracts
{
inline DevMenuItem *ReadFreeLink(const DevMenuItem *menu)
{
    DevMenuItem *next = nullptr;
    std::memcpy(&next, menu->label, sizeof(next));
    return next;
}

inline void WriteFreeLink(DevMenuItem *menu, DevMenuItem *next)
{
    std::memcpy(menu->label, &next, sizeof(next));
}

inline void CopyMenuLabel(DevMenuItem *menu, const char *label)
{
    char *destination = reinterpret_cast<char *>(menu);
    char value;
    do
    {
        value = *label;
        *destination++ = *label++;
    } while (value);
}

inline uint16_t MenuHandle(const DevMenuItem *menus, const DevMenuItem *menu)
{
    return static_cast<uint16_t>(menu - menus + 1);
}

inline bool IsEditableMenuItem(const DevMenuItem *menu)
{
    if (menu->childType == 3)
        return true;
    if (menu->childType != 1)
        return false;

    const dvar_s *dvar = menu->child.dvar;
    if (dvar->type == DVAR_TYPE_STRING)
        return false;
    return dvar->type != DVAR_TYPE_ENUM || dvar->domain.enumeration.strings;
}

inline bool DispatchGraphEvent(DevGraph *graph, DevEventType event, int localClientNum)
{
    if (!graph || !graph->eventCallback)
        return false;
    graph->eventCallback(graph, event, localClientNum);
    return true;
}

inline bool DispatchGraphText(
    const DevGraph *graph,
    float inputX,
    float inputY,
    char *text,
    int textCapacity)
{
    if (!graph || !graph->textCallback)
        return false;
    graph->textCallback(graph, inputX, inputY, text, textCapacity);
    return true;
}
} // namespace DevGuiNativeContracts
