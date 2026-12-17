// Exercise shared production adapters for native DevGui and graph contracts.
#include <cstdio>
#include <cstring>
#include <new>

#include <Windows.h>

#include <universal/q_shared.h>
#include <devgui/devgui_native_contracts.h>

namespace
{
int failures = 0;
int graphEvents = 0;
DevEventType graphEvent = EVENT_ACTIVATE;
int graphClient = -1;
float textX = 0.0f;
float textY = 0.0f;
int textCapacity = 0;

void Check(bool condition, const char *name)
{
    if (!condition)
    {
        ++failures;
        std::fprintf(stderr, "FAIL %s\n", name);
    }
}

char *HighPage()
{
    constexpr SIZE_T pageSize = 1u << 16;
    constexpr uintptr_t candidates[] = {
        0x0000000100000000ull,
        0x0000001000000000ull,
        0x0000010000000000ull,
        0x0000100000000000ull,
    };
    for (const uintptr_t address : candidates)
    {
        void *const page = VirtualAlloc(
            reinterpret_cast<void *>(address),
            pageSize,
            MEM_RESERVE | MEM_COMMIT,
            PAGE_READWRITE);
        if (page && reinterpret_cast<uintptr_t>(page) > 0xFFFFFFFFu)
            return static_cast<char *>(page);
        if (page)
            VirtualFree(page, 0, MEM_RELEASE);
    }
    return nullptr;
}

void __cdecl OnGraphEvent(const DevGraph *, DevEventType event, int localClientNum)
{
    ++graphEvents;
    graphEvent = event;
    graphClient = localClientNum;
}

void __cdecl OnGraphText(const DevGraph *, float x, float y, char *, int capacity)
{
    textX = x;
    textY = y;
    textCapacity = capacity;
}
} // namespace

int main()
{
    // The production free-link helpers store and recover full native pointers.
    DevMenuItem menus[600]{};
    Check(reinterpret_cast<uintptr_t>(&menus[0]) > 0xFFFFFFFFu, "menu table is above 4 GiB");
    for (int index = 0; index < 599; ++index)
        DevGuiNativeContracts::WriteFreeLink(&menus[index], &menus[index + 1]);
    DevGuiNativeContracts::WriteFreeLink(&menus[599], nullptr);
    for (int index = 0; index < 600; ++index)
    {
        const DevMenuItem *expected = index == 599 ? nullptr : &menus[index + 1];
        Check(DevGuiNativeContracts::ReadFreeLink(&menus[index]) == expected, "native-width free-chain link");
        Check(DevGuiNativeContracts::MenuHandle(menus, &menus[index]) == index + 1, "native menu handle stride");
    }
    DevGuiNativeContracts::CopyMenuLabel(&menus[0], "byte-safe-label");
    Check(std::strcmp(menus[0].label, "byte-safe-label") == 0, "menu label byte copy");

    // Exercise dvar ownership above 4 GiB and the declared enum/string fields.
    char *const highPage = HighPage();
    Check(highPage != nullptr, "reserve dvar record above 4 GiB");
    if (highPage)
    {
        auto *const dvar = ::new (highPage) dvar_s{};
        auto **const names = reinterpret_cast<const char **>(highPage + 0x100);
        names[0] = "first";
        dvar->type = DVAR_TYPE_ENUM;
        dvar->domain.enumeration.stringCount = 1;
        dvar->domain.enumeration.strings = names;
        DevMenuItem row{};
        row.childType = 1;
        row.child.dvar = dvar;
        Check(DevGuiNativeContracts::IsEditableMenuItem(&row), "enum dvar with native string table is editable");
        dvar->domain.enumeration.strings = nullptr;
        Check(!DevGuiNativeContracts::IsEditableMenuItem(&row), "enum dvar without string table is disabled");
        dvar->type = DVAR_TYPE_STRING;
        Check(!DevGuiNativeContracts::IsEditableMenuItem(&row), "string dvar is not editable");
        dvar->type = DVAR_TYPE_FLOAT;
        Check(DevGuiNativeContracts::IsEditableMenuItem(&row), "scalar dvar remains editable");
        VirtualFree(highPage, 0, MEM_RELEASE);
    }

    // The production dispatch helpers preserve native callback signatures,
    // including float arguments in the graph text callback.
    DevGraph graph{};
    graph.eventCallback = OnGraphEvent;
    graph.textCallback = OnGraphText;
    Check(DevGuiNativeContracts::DispatchGraphEvent(&graph, EVENT_ACTIVATE, 3), "graph event dispatched");
    Check(graphEvents == 1 && graphEvent == EVENT_ACTIVATE && graphClient == 3, "graph event and client preserved");
    char text[256]{};
    Check(DevGuiNativeContracts::DispatchGraphText(&graph, 0.25f, 4.5f, text, sizeof(text)), "graph text dispatched");
    Check(textX == 0.25f && textY == 4.5f && textCapacity == sizeof(text), "graph float arguments and capacity preserved");
    Check(!DevGuiNativeContracts::DispatchGraphEvent(nullptr, EVENT_ACCEPT, 3), "null graph event rejected");

    GraphFloat owner{};
    owner.scale = 2.5f;
    char formatted[64]{};
    GraphFloat_FormatDevGuiText(&owner, 0.25f, 4.0f, formatted, sizeof(formatted));
    Check(std::strcmp(formatted, "Fraction: 0.250, Value: 10.000") == 0, "GraphFloat text uses typed scale and bounded format");

    if (failures == 0)
        std::puts("DevGui native contracts: all checks passed");
    return failures == 0 ? 0 : 1;
}
